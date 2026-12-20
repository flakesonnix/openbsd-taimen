# C.12 shim diagnostics verification (G7) — READ-ONLY

Status: **verification only, no code edited.** Owns only this file.
Repo: `/home/lucy/Documents/recreational/openbsd-ports/google/pixel/2xl`,
HEAD `7b706fe`. Audited `boot/shim_main.c` sha256
`36d1b8b35c93894fcd550756e739c011a0418ce3e63e6a9c1457e380bebff394`
(worktree = HEAD + ramoops-diag hunks only; placement/GCC code is C.11,
commit `4c11582`). Line numbers are the current worktree file (844 lines).

Method: full code read of `boot/shim_main.c`, cross-checked against
`research/c10-shim-audit.md`, `research/c10-gcc-audit.md`,
`research/c9-hw-data.md` §1, `research/taimen-dtb.md` §7a,
`research/c10-dtbo12.md` §5, `kernel/qc8998gcc.c`; plus mireo QEMU runs
(§5). The mireo mirror `~/taimen-c3/repo/boot/shim_main.c` was already
byte-identical (same sha256), so no sync was needed before rebuilding.

## 1. Ramoops diag-record write — guards (task item 1)

Capture path:

- `/reserved-memory` container tracked at depth 1 (`boot/shim_main.c:276`),
  children at `container_depth+1` reset per-child state (`:278-285`).
  `cur_resv_ramoops` is a **substring** test on the node name:
  `bytes_contain(name, bounded_len(name, …), "ramoops")` (`:282-284`).
  The name scan itself is bounded (name NUL already proven at `:258`,
  scan capped at `struct_end_rel`), so the match cannot read OOB.
- `reg` capture uses the **first** entry only (`:373-394`, first
  `addr_cells`/`size_cells` pair), as does the placement list. No
  `size > 0` or `addr != 0` requirement at capture time.
- Latch at child `END_NODE` (`:299-302`):
  `cur_resv_ramoops && cur_resv_reg && ramoops_addr == 0` →
  `ramoops_addr = cur_resv_addr`. First matching child wins; a first
  match with addr 0 does not latch, so a later match can still claim it.
- Write site (`:803-812`), after segment load + cache clean, before the
  jump: five `unsigned long` stores (`"TAIM"`, `block_base`, `esym`,
  `kernel_dtb_pa`, `load_dst(entry)`) = **40 bytes** at `ramoops_addr`,
  then the serial line. Gated only on `ramoops_addr != 0`.

Guards that are **absent** (comment at `:800-801` claims "never written
outside the validated reserved range" — that overclaims):

| check | present? |
|---|---|
| range within a parsed `/memory` range (`mem_addr/mem_size`, collected `:381-389`) | **No** — memory map is never consulted at the write site, unlike placement (§3) which enforces it in VA mode |
| `size >= 40` for the record | **No** — `cur_resv_size` is stored (`:392`) but discarded for ramoops; no `ramoops_size` variable exists. A `reg` with size 0–39 still gets the full 40-byte write |
| `no-map` required | No — placement list requires it (`:303`), ramoops latch does not. A non-`no-map` ramoops-named child writes into RAM the kernel may hand out |
| disjoint from kernel load block / DTB / initrd / shim image | No explicit check. Stock VA placement (§3) indirectly keeps the block out of `no-map` ranges (ramoops_region is `no-map`), and the write happens after Pass-2 copies, so a colliding address would corrupt already-loaded kernel bytes with no re-validation |
| alignment of `ramoops_addr` for `unsigned long*` stores | No. Stock addrs (`0xb0000000`, `0xaffff000`) are 8-aligned; a crafted 4-mod-8 addr hits the same alignment-fault class proven for GCC in §5.3 (the shim's own header comment `:19-20` warns SCTLR.A state is unknown) |
| cache maintenance after the write | **No** `clean_dcache`/`dsb` after `:806-810` (the `dsb sy` at `:762` precedes it). The record's stated purpose is surviving warm reset (`:799`); dirty-cacheline survival across reset is SoC-dependent and unverified — Low |

**Substring shadowing (proven in QEMU, §5.2):** `ramoops_meta_region@…`
and `alt_ramoops_region@…` also contain `"ramoops"`. Which region gets
the record is pure DTB node order. On stock taimen the frag-95 additions
are listed `ramoops_region` first (`research/taimen-dtb.md` §7a,
`research/c10-dtbo12.md` §5), so stock order likely targets the main
2 MiB region `0xb0000000/0x200000` — by ordering accident, not by any
semantic match (exact name, unit-address, compatible, or the `ramoops`
consumer's memory-region phandles are never consulted). If the meta
region (0x1000, still >40 B, so no overflow on stock sizes) won, the
record would land in firmware-consumed metadata instead of the log
buffer — wrong place, silently.

**Risk assessment.** The DTB here is ABL-supplied trusted firmware
input (stock, signed boot chain assumed); the shim already dereferences
DTB-chosen PAs for initrd/ELF/destinations, so a *crafted* DTB
compromises the shim regardless — ramoops adds no new attacker class.
The realistic risk is **accidental** corruption from a buggy future
DTBO/ABL change (renamed/reordered node, shrunken region, moved paste
point), where 40 bytes land at an unchecked PA or overflow a small
region, plus the meta-shadowing correctness bug. Stock sizes
(0x200000 / 0x1000, both ≫ 40, both inside DRAM, both `no-map`) make
stock execution safe. **Severity: Medium-latent / Low-stock.**
Cheap hardening (report only): retain size, require `size >= 40`,
require the range inside a parsed `/memory` range and disjoint from
block/DTB/initrd, match the exact intended node, then `clean_dcache`
+ `dsb sy` after writing.

## 2. GCC poke bounds (task item 2)

Capture: compatible containing `qcom,gcc-8998-v2` or
`qcom,gcc-msm8998` sets `gcc_cand_depth` (`:400-403`); at that node's
`END_NODE`, first-`reg` is latched into `gcc_base/gcc_size`
(`:313-316`, **last** matching node wins). Poke (`:786-795`), after the
EL/SCTLR print:

```c
if (gcc_base != 0 && gcc_size > 0x29010ul) {
    *(volatile unsigned long *)(gcc_base + 0x29004ul) |= 1ul;        // UART2 apps enable
    *(volatile unsigned long *)(gcc_base + 0x52004ul) |= (1ul << 15); // BLSP2 AHB vote
    *(volatile unsigned long *)(gcc_base + 0x2900cul) |= (1ul << 1);  // RCG ROOT_EN
}
```

Three distinct defects, currently masking each other:

**(a) Threshold does not cover the largest offset.** `> 0x29010`
(≥ 0x29011) exactly covers the two `0x290xx` registers under 32-bit
semantics (`0x2900c+4`), but the middle poke at `+0x52004` needs
`gcc_size >= 0x52008` (32-bit) — the value the kernel driver already
uses: `QCGCC8998_MIN_SIZE 0x52008 /* covers vote reg 0x52004 */`
(`kernel/qc8998gcc.c:150`, audited in `research/c10-gcc-audit.md`).
Under the shim's own 64-bit RMW semantics the requirement is even
larger (`>= 0x5200c`). For any `gcc_size ∈ (0x29010, 0x52008)` the
second poke writes **outside the declared GCC window** into whatever
PA follows it. Stock taimen size is `0xb0000`
(`research/c9-hw-data.md` §1: reg `<0x00100000 0x000b0000>`), which
satisfies every threshold, so this is latent on stock — but the gate
as written is simply the wrong constant for its own poke list.

**(b) 64-bit RMW at 4-mod-8 offsets faults when triggered (proven).**
All three targets are 32-bit MMIO registers at `…04/…0c` offsets;
`volatile unsigned long *` makes 64-bit accesses at 4(mod 8) addresses
spanning two adjacent registers. QEMU spot run (§5.3): with a
root-encoded GCC node the shim takes a Data Abort on the **first**
poke — `FAR 0x4e029004` (= base+0x29004), ESR DFSC=0x21 (alignment) —
then spins in the null vector forever; no "GCC poked" line, no jump.
On real hardware these are Device-memory registers, where unaligned
accesses are architecturally faulting regardless of SCTLR.A. So the
poke cannot complete even its first write on any target where it
fires, unless the platform tolerates unaligned device accesses
(it should not be assumed to).

**(c) Unreachable on stock DTB due to cell-count parsing.** The walker
tracks `#address-cells`/`#size-cells` **only at depth 0 (root)**
(`:361-372`) and requires `len >= (addr+size)*4` before accepting any
`reg` (`:374-375`). Stock root is 2/2 (`research/taimen-dtb.md:45`),
but the GCC node lives under `/soc` (1/1, `ranges` identity,
`research/c9-hw-data.md:30`) with an 8-byte reg `<0x100000 0xb0000>`.
8 < 16 ⇒ the reg is ignored, `cur_reg_seen` stays 0, `gcc_base` stays
0, poke never fires. (Reserved-memory parsing works stock only
because that node carries its own 2/2 cells matching root,
`research/c10-effective-dtb.md:101`.) Net stock behaviour is therefore
a silent no-op — harmless today because the kernel `qc8998gcc` driver
enables the same clocks at attach, but it means fixing (c) alone
would immediately expose (a)+(b) as a hang/out-of-window write.
The epilogue also never re-checks `gcc_size` per poke, and a child
node inside a candidate would reset the candidate (`:287-289`) —
GCC is a leaf on stock, so that is Info only.

**Severity: High-latent (code as intended), Low-current-stock**
(the poke is dead code on the stock DTB; QEMU virt has no GCC node).
Fix direction if the poke is kept: parse `reg` with the parent's cell
counts (or accept the 1/1 encoding), gate on `>= 0x52008`, and use
32-bit accesses (`volatile unsigned int *` / byte-wise RMW like the
rest of the shim). Alternatively drop the shim poke entirely — the
kernel driver already owns these clocks.

## 3. Placement search termination (task item 3) — PASS with caveats

VA-mode only (`:570`). `blk` starts at
`align_up(max(initrd_end, dtb_end, kernel_dtb_end)+1MiB, 2MiB)`
(`:571-579`); `guard_limit = hi_end + 512MiB` (`:580`). Loop
`iter < 128` (`:584`):

- reserved hit ⇒ `jump = max(align_up(rend, 2MiB))` over overlapping
  `no-map` ranges (`:588-599`, zero/wrapped `rend == addr` skipped);
- else memory-containment miss (only when `mem_count > 0`, `:600-612`)
  ⇒ `jump = blk + 2MiB`;
- advance `blk = jump` with `jump <= blk` forced to `blk + 2MiB`
  (`:615-617`), then `blk > guard_limit` ⇒ die (`:618-619`); exhausting
  128 iterations ⇒ die (`:621-622`).

**Termination proof:** every non-breaking iteration strictly increases
`blk` (reserved jump: overlap implies `rend > blk`, so
`align_up(rend) > blk`; memory jump is `+2MiB`), and the iteration
count is hard-capped, with an additional 512 MiB guard die. No path
loops unbounded, wraps into acceptance, or falls through with a bad
block — failure is always the loud `die()`/spin. Negative spot run
(§5.4) confirms: impossible containment dies with
`placement search did not converge` instead of hanging.

Caveats (all fail-safe, none hangs):

- **Iter-cap binds before guard in the memory-step case.** Pure
  2 MiB steps advance at most 128×2MiB = 256 MiB, so a first valid
  memory window starting >256 MiB past `hi_end` (but inside the
  512 MiB guard) is unreachable and dies "did not converge". Spot
  §5.4 exercised exactly this branch. Reserved jumps can advance
  further per iteration, where the guard becomes the binding limit.
- Caps are silent truncations: first 8 `/memory` ranges, first 32
  `no-map` ranges (`:382,304`). Stock counts (1 memory range as
  parsed; ~12 merged `no-map` regions) are well under both caps.
- `mem_count == 0` skips containment entirely (`:600`) — deliberate
  fallback, but then only reserved-avoidance applies.
- Theoretical wrap cases (crafted near-2⁶⁴ `hi_end`/sizes):
  `align_up` (`:61-63`) and `guard_limit` can wrap, and
  `ranges_overlap` assumes unwrapped ends (`:126` comment). The
  memory check has a partial wrap guard (`:604`); reserved overlap
  does not. Reachable only via a corrupt DTB whose PAs would fault
  on the earlier ELF reads anyway. Info/Low.

**Severity: PASS (termination), Low (256 MiB step ceiling, silent caps).**

## 4. Physical-mode unchanged behaviour (task item 4) — PASS

Versus HEAD, the worktree shim diff is ramoops-only (§1); against
pre-C.11 the physical invariants still hold in current code:

- DTB scratch copy is VA-only (`(entry >> 48) != 0`, `:492-506`);
  physical mode keeps `kernel_dtb_pa = dtb_pa` (`:489`), patches
  `bootargs` in place on the original (`:544-563`), and does **not**
  touch `stdout-path` (copy-only patch `:518-539` — pre-existing since
  the DTB copy landed, verified in `4c11582^`; a physical-mode DTB
  keeps its original `stdout-path`, by design).
- Placement search is VA-only (`:570`); physical `block_base = 0` and
  `load_dst` returns `p_paddr` verbatim (`:156-162`).
- Jump contract unchanged: `x0=esym, x1=0, x2=kernel_dtb_pa` (`:822-837`).

Two mode-agnostic additions/reachability notes (not physical-specific,
but they are the only ways physical behaviour *can* differ now):
the GCC poke (§2) and ramoops write (§1) are **not** gated on VA mode,
despite the C.11 commit message describing the poke as "in VA mode".
On a physical ELF + node-carrying DTB both would execute; on the QEMU
fixtures neither node exists, so both are inert. Case 3 (§5.1) proves
fixture-visible physical behaviour is byte-for-byte the expected
pre-C.12 behaviour: no copy line, `dst` verbatim, `x2=0x44000000`
(original DTB), `PAYLOAD-ALIVE`.

## 5. Mireo QEMU evidence

Host: mireo (`ssh mireo`), repo mirror `~/taimen-c3/repo`, QEMU 11.1.2,
shim rebuilt `TEST_HARNESS=1 PL011` from the current `boot/` (sha above;
mirror already identical, no rsync needed). Harness rc=124 timeout-kill
is expected (payload spins); markers checked in serial logs.

### 5.1 Regression cases 3+4 — PASS

`RUN_CASES="2 3 4" bash tests/run_qemu_regression.sh` → 3/3 PASS (34 s):

- Case 3 (physical): `PT_LOAD … dst=0x50000000` verbatim,
  `x2=0x44000000`, `PAYLOAD-ALIVE`, no DTB-copy/GCC/ramoops lines.
- Case 4 (VA-tagged): `DTB copied to scratch=0x48011000`,
  `block_base=0x48200000 mem_ranges=1 resv_ranges=0`,
  `dst=0x48400000` (= block+0x200000, harness-checked),
  `x2=0x48011000` (scratch), `PAYLOAD-ALIVE`. Placement positive path
  (single-range containment) exercised.

### 5.2 Ramoops ordering spot — substring shadowing proven

Synthetic DTBs (physical payload variant that prints the first u64 at
both candidate regions; regions `…meta@0x4eff0000/0x1000` and
`…main@0x4f000000/0x200000`, both `no-map`):

- meta node first ⇒ `meta=0x000000005441494d` ("TAIM"), `main=0x0`
- main node first ⇒ `main=0x000000005441494d`, `meta=0x0`

Both print `shim: diag record -> ramoops` + `PAYLOAD-ALIVE`. First
substring match wins, exactly as §1 predicts.

### 5.3 GCC poke spot — alignment abort on first poke

Synthetic DTBs with a root-level GCC node (`qcom,gcc-8998-v2` at
`0x4e000000` in QEMU RAM, 2/2-cell reg so the shim parses it):

- `size=0xb0000` (stock-like) and `size=0x30000` (>0x29010, <0x52008):
  serial stops after `shim: state EL=…`; manual re-run with
  `-d int` shows first exception **Data Abort, FAR=0x4e029004,
  ESR DFSC=0x21 (alignment), ELR in the poke**, then an undefined-
  instruction loop at PC 0x200. No poke line, no jump. (Traces
  cleaned from mireo temp after capture.)
- `size=0x29010` exactly: no poke (strict `>`), `jumping to kernel` +
  `PAYLOAD-ALIVE` — confirms the edge semantics of §2(a).

Note both failing sizes fault on the *first* poke, so in QEMU the
out-of-window second poke (§2a) is never even reached — defect (b)
masks (a) at runtime just as (c) masks both on stock.

### 5.4 Placement termination spot — bounded die

VA payload with `/memory` truncated to `0x40000000/0x8000000` (block
can never fit): serial ends with
`ERROR: shim: placement search did not converge`, no `block_base`
line, no payload. The 128-iteration cap fires (256 MiB of 2 MiB steps
from `0x48200000`, well short of the 512 MiB guard) — termination
proven live, dead-zone quantified in §3.

## 6. Findings summary

| # | Sev | Finding |
|---|---|---|
| G7-1 | High-latent / Low-stock | GCC poke: stock-unreachable (root-cells parse vs /soc 1/1 reg, §2c); when reachable, first 64-bit RMW at 4-mod-8 faults (§2b, QEMU-proven Data Abort FAR=base+0x29004); threshold `>0x29010` also fails to cover `+0x52004` poke, needs `>=0x52008` (§2a). Fixing reachability alone would hang the boot |
| G7-2 | Med-latent / Low-stock | Ramoops record: no size≥40, no `/memory` containment, no `no-map`, no disjointness, no alignment checks (`:803-812`); substring name match makes target order-dependent — meta-region shadowing QEMU-proven (§5.2). Stock values happen to be safe |
| G7-3 | Low | No cache clean/`dsb` after ramoops stores; warm-reset survival of the diag record unverified |
| G7-4 | PASS / Low | Placement search terminates on all paths (strict progress + iter cap 128 + 512 MiB guard, §3/§5.4); caveats: 256 MiB ceiling for pure memory-step search, silent 8/32 range caps, theoretical near-2⁶⁴ wraps |
| G7-5 | PASS | Physical mode unchanged vs HEAD and fixture-proven (§4/§5.1): original DTB in `x2`, in-place bootargs, verbatim destinations; only caveat is the mode-agnostic poke/ramoops writes on node-carrying DTBs |
| G7-6 | Info | GCC candidate is last-match-wins and child-reset (`:287-289,313-316`); ramoops addr-0 first match falls through to later matches (`:301`) — benign on stock shapes |

Bottom line: cases 3+4 regression PASS on mireo with the current shim,
placement termination and physical-mode behaviour verify clean, but the
two C.11/C.12 hardware touches need fixes before they can be trusted on
device — the GCC poke as written is dead-on-stock and would hang if
made reachable, and the ramoops record writes to an unchecked,
order-decided address. Neither affects the QEMU-verified boot paths
today because the kernel driver owns the GCC clocks and the fixtures
carry no ramoops node.
