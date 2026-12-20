# Shim audit round 2 — cache / EL2-x29 / overlaps / block placement / DAIF / spin

Read-only. Only artifact: this file. Base state verified on disk:
HEAD `3fa0308` (Phase C.8). `boot/shim_main.c` untouched since C.5
(`f868665`, 14-line diff: entry/span preflight `:425-431` + x29/x30
zeroing `:516-517`); C.8 touched `boot/README.md` only; `git diff boot/`
empty in worktree. **Agent21 DTB-copy is NOT on disk** — no copy code,
no scratch placement in `boot/` (grep: only host-side untracked
`tools/merge_taimen_dtb.sh`, which merges base+DTBO offline and never
runs in the shim). §1 therefore audits current in-place behaviour and
states the atomic requirements for when DTB-copy lands.

Severities are device-relevant (taimen/ABL), not QEMU-fixture.

| # | Sev | Finding |
|---|---|---|
| F1 | **HIGH** | VA block placement vs `/memory`+reserved: nominal ABL map puts 64 MiB block tail 10–12 MiB inside `removed_regions` no-map carveout; used span clear (§4) |
| F2 | **HIGH** | Watchdog never petted/disabled: if ABL arms it (~16 s class), even a successful handoff reset-loops (no wdt driver in TAIMEN/TAIMENRD); die-spins reset at bark (§6) |
| F3 | MED | Physical-path phdr/header clobber latent (A4-R2, still verbatim); dst-dst overlap unchecked; later-source loop reads unvalidated fields (§3) |
| F4 | MED (latent) | Mixed VA/physical tag class still silently misloads (A4-R3/P4 open, §3) |
| F5 | MED, conditional | DTB-copy (agent21) not landed: current in-place clean PASSes; copy landing without the §1 checklist reintroduces cache/overlap bugs |
| F6 | MED-LOW | `_start` never masks DAIF; relies purely on ABL Linux-protocol masked entry (§5) |
| F7 | LOW | EL2 x29 fix verified present + fixture-proven; protection is manual-script only, stale comment in `tests/el2_taimenrd_run.sh:47-50` (C.8-L4) (§2) |
| F8 | LOW | `wfi` die-spin: EL2 WFI-trap (HCR_EL2.TE) behaviour unknown; error banner prints once (§6) |
| F9 | LOW | Theoretical wraps (`hi_end+1MiB`, `dtb_pa+totalsize`); entry-in-BSS passes preflight; CTR>7 fallback (§3,§1) |

PASS (no action): per-segment `dc civac` over memsz incl. BSS +
DTB civac + `dsb/ic ialluis/dsb/isb` sequence (§1); jump-asm DAIF
mask + x29/x30 zero order (§2,§5); entry/span asserts (A4-P1 landed);
dest-vs-DTB die; dest wrap die `:381-382`.

---

## 1. Cache maintenance completeness

Current (`boot/shim_main.c:96-115,481-488`):

- `clean_dcache(dst,dst+memsz)` after each segment's memcpy+memset
  (`:481`) — covers BSS, a superset of efiboot's flush range.
- `clean_dcache(dtb_pa,dtb_end)` (`:484`) after all copies — covers
  the in-place bootargs patch (`:300-308`, done long before; dirty
  lines cleaned once, here). Correct: kernel enters D-cache-off
  (locore contract) and reads DTB from PoC.
- `dsb sy; ic ialluis; dsb sy; isb` (`:485-488`) — the ARM-recommended
  sequence for I-cache invalidation of freshly written code. Covers
  stale I-lines from ABL decompression of the prior kernel. Executed
  at EL1 or EL2 (inner-shareable invalidate acts on the physical
  I-cache either way). No TLB maintenance needed: MMU-off entry, no
  translations established by shim.
- CTR_EL0 parse (`:102-107`): DminLine ≤7 → `4<<n` bytes (covers
  16–512 B); >7 (reserved encoding) → 64 B fallback. MSM8998 Kryo
  uses 64 B. Residual: a 128 B-line part encoding n=4 is handled;
  >7 cannot occur on an ARMv8 implementation that sets the field
  legally. INFO only.
- Line rounding (`:109-110`) aligns down and rounds count up —
  partial-line civac at both ends, including past `totalsize` for
  DTB. Fine (VA mode never splits a line at a segment boundary in a
  harmful way).
- Inter-segment gaps / block head (`[block,block+0x200000)`) and the
  2 MiB hole are not cleaned — efiboot parity, never executed. The
  ramdisk source range is not cleaned — kernel copies are complete
  before jump and it ignores `linux,initrd-*` (embedded rd image is
  inside the copied bsd.rd). PASS.
- UART state print (`:490-499`) runs after the cache sequence but
  only touches MMIO/stack — no kernel/DTB lines dirtied. The
  `ldr x9,[&entry_pa]` in the jump reads a stack slot through the
  D-cache coherently. Fine.

**DTB-copy requirements (F5 — apply atomically with agent21's patch,
not after):**

1. Clean the **copy** after the last patch to it:
   `clean_dcache(copy,copy+totalsize)` replacing/augmenting `:484`.
   If bootargs patch moves to the copy, cleaning the original is
   useless; if patch stays on the original, clean both (original
   for nothing — kernel gets copy — so: patch copy only, clean copy).
2. `x2` must be the copy PA (`:514,520`), and overlap exclusion must
   treat copy as the DTB (`:386-387`): block choice
   `hi_end=max(initrd_end,dtb_end)` (`:350-351`) must include
   `copy_end`, else the kernel image copy in Pass 2 can overwrite
   the DTB copy *after* it is cleaned (silent, cache-clean-looking
   corruption — worst kind). Also original-vs-copy source overlap
   during the DTB memcpy itself (byte-forward copy is safe iff
   copy ≥ orig_end or copy+size ≤ orig — enforce or place copy
   above `max(initrd_end,orig_end)` by construction).
3. Copy placement inherits F1: pick copy in validated RAM, disjoint
   from block64, carveouts, shim (candidate-search placement, §4).
   DTB is data-only: civac to PoC suffices, no I-cache work.
4. `dsb sy` already follows all cleans (`:485`) — one global barrier
   covers the copy too if its clean precedes it. Keep that order.

## 2. EL2 x29 fix — regression check: PASS, no regression

- Fix present verbatim since C.5: `mov x29,xzr; mov x30,xzr` between
  arg loads and `br x9`, both in clobber list (`:515-522`). C.6–C.8
  did not touch `shim_main.c` (git log §header), so no regression
  surface since.
- Why it mattered: shim C code leaves x29 = its frame pointer
  (`stack_top−0xc0 ≈ 0x40011840` QEMU). OpenBSD `drop_to_el1`
  computes `VBAR_EL2 = hyp_vectors_PA − x29`; garbage x29 → EL2
  vectors in nowhere → Prefetch-Abort loop on first EL2 trap
  (`tests/el2_run.sh:36-46` documents the measured failure).
  x29=0 is correct at handoff: running identity-mapped, MMU off,
  so virt-delta = 0 and VBAR_EL2 = hyp_vectors_PA.
- Register-allocation check: asm inputs loaded (`ldr x9` first,
  then `mov x0/x2`) *before* the zeroing, and x29/x30 are clobbers,
  so the compiler cannot park a live input in x29 across the asm.
  Order-safe.
- Evidence: `tests/fixtures/obsd-qemu-el2.log:12` (EL=2) and
  `taimenrd-qemu-el2.log` both boot to installer through the shim.
- Residual (F7, test hygiene only): EL2 coverage lives in manual
  mireo scripts (`tests/el2_run.sh`, `tests/el2_taimenrd_run.sh`),
  not the 33-test host suite, and both carry the stale "NOT worked
  around" comment. Proposed fix for lead: add a disassembly grep
  (`mov x29, xzr` before `br` in `shim.elf`) to the regression
  suite — catches removal without a QEMU EL2 run — and fix the two
  stale comments.
- `sp` at jump is shim stack: kernel `__start` establishes its own
  before C use; EL1 fixtures prove it. Not part of the x29 issue.

## 3. Overlap rules

Pass 1 (`:386-411`): dest-vs-DTB die; dest-vs-ramdisk die iff
`dest0 < src1` (own source) or dest hits a **later** LOAD's file
range. VA mode: destinations are `≥ block_base+0x200000 > initrd_end`
by construction — all checks redundant-but-harmless (A4-R1 proof
stands). Gaps, all physical/mixed-path (F3/F4):

1. **Phdr/header clobber (A4-R2, unchanged).** Later-source protection
   covers only PT_LOAD *file ranges*. Phdr table + ELF header
   (`[initrd_start, initrd_start+phoff+phnum*phentsize)`) are read
   again every Pass-2 iteration (`:460-470`). A physical dest
   covering the phdr area (but past its own src1 and clear of later
   sources — passes Pass 1) corrupts subsequent segment decode →
   wild memcpy/memset/civac. VA payloads unreachable (dsts in block).
2. **dst–dst overlap unchecked.** Two LOADs writing the same range
   silently produce a franken-image (entry bytes from whichever
   copied last). Real OpenBSD LOADs are disjoint; synthetic/mixed
   ELFs are not checked. Cheap fix: O(n²) dst-range disjoint check
   in Pass 1 (n ≤ 256, but real n=4).
3. **Later-source loop uses unvalidated fields** (`:396-403`): reads
   `p_offset/p_filesz` of segment j before j itself is validated in
   the outer loop. Wrap guard exists (`jsrc1>jsrc0`, `:404`) so it
   can over-die (false OVERLAP) but not silently miss via wrap.
   Harden: validate all segments' sources first, then overlap pass.
4. **Mixed-tag (A4-R3/P4, unchanged).** Block mode from `e_entry>>48`
   (`:349`), translation per-segment from `p_paddr>>48` (`:124`).
   VA-entry + physical LOAD → verbatim dst checked only vs DTB/
   ramdisk (not shim, RAM-top, carveouts). Physical-entry + VA LOAD
   → `block_base=0`, dst = `p_paddr&mask` (e.g. `0x200000`, low
   memory), span preflight skipped (`block_base!=0` guard `:425`),
   and entry-in-LOAD preflight (`:443`) compares raw VAs so it can
   pass while `entry_pa` lands elsewhere. Proposed fix (one pass):
   die unless every PT_LOAD and entry share the same `>>48` class.
5. **Shim self-overlap never checked** (either mode): no
   `SHIM_BASE..stack_top` range exists as a symbol (`boot/shim.ld`
   exports only `stack_top:57`). VA mode makes collision
   implausible today (shim is the low kernel-field image, block is
   above rd_end); physical mode could overwrite running text/stack.
   Proposed fix with F1: export `__shim_lo/__shim_hi` from shim.ld,
   exclude in placement/dest checks.
6. Entry-in-BSS passes preflight (`:443` uses memsz): entry pointed
   at zero-filled tail → executes zeros. Require `entry < pa+filesz`
   for the entry segment. LOW, real kernels unaffected. (F9)
7. Wraps: `align_up(hi_end+0x100000,2MiB)` (`:352`) and
   `dtb_end=dtb_pa+totalsize` (`:321`) have no overflow check —
   reachable only from a crafted FDT (totalsize ≤16 MiB checked,
   but a `dtb_pa` near 2^64 wraps `dtb_end` below `dtb_pa` and the
   max() silently picks rd_end). Crafted-input only. LOW. (F9)

## 4. VA block placement vs `/memory` + reserved (F1, HIGH)

Shim parses only `/chosen` (`:213,245-262`); block =
`align_up(max(initrd_end,dtb_end)+1MiB, 2MiB)` (`:352`) blind to RAM
top, carveouts, shim. QEMU passes by arithmetic (A4 §2: 298 MiB
slack). Taimen numbers below assume the standing hypothesis
(`docs/boot-shim.md:28`): ABL initrd at DRAM+`0x1000000`
= `0x81000000`, DTB below rd_end. Merged (base+DTBO-idx12) `no-map`
carveouts from `research/taimen-dtb.md:74-90,172-192`; kernel
subtracts first-reg of each `no-map` child, then removes/re-adds
the whole 64 MiB block (`research/openbsd80-abi.md:206-214`).

Nominal (recomputed from ELF spans; TAIMENRD span `0x14af778` from
`taimenrd-qemu-el2.log` esym−block, stock `0x16bf500`):

| Payload | rd_end | block | block64 end | used_end | vs `removed_regions@0x85800000/0x3700000` |
|---|---|---|---|---|---|
| TAIMENRD 15,854,272 B | `0x81f1f000` | `0x82200000` | `0x86200000` | `0x836af778` | used: clear by `0x2150000` (33.3 MiB); **block64 tail overlaps 0xa00000 (10 MiB)** |
| stock bsd.rd 19,851,545 B | `0x822ef000` | `0x82400000` | `0x86400000` | `0x838bf500` | used: clear by `0x1e40b00` (30.3 MiB); **block64 tail overlaps 0xc00000 (12 MiB)** |

Consequence of tail-only overlap: `locore` identity-maps the full
64 MiB (harmless), but `pmap_bootstrap` sets `memend=block+64MiB`
and the steal pool is the block remainder past esym
(`openbsd80-abi.md:159-163,188-193`) — early allocations (incl. the
FDT relocation copy) *can* be stolen from the carveout-overlap
tail, and initarm's remove/re-add of the block hands those pages
to UVM regardless of the no-map subtraction. Practical exposure is
small (steal usage is KBs–low MBs from esym upward, used span ends
>30 MiB below the carveout nominally) but it is unprovable either
way until (a) ABL PAs are captured and (b) steal direction/bounds
are confirmed in kernel source. Do not call this PASS.

Sensitivity (TAIMENRD, sweep recomputed): block64 hits *some*
no-map for every rd_start in `0x81000000..0x8f…` — removed_regions
first, then spss/pil_adsp, then modem (`0x8cc00000/0x7800000`
merged). Clean block64 needs `block ≤ 0x81800000`, i.e.
`rd_start ≤ 0x807e1540` — ~9 MiB below the nominal hypothesis.
Used-span hits removed_regions once `block > 0x84350000`
(first at rd_start `0x83200000`); entry itself lands inside a
carveout once block ≥ `0x85800000` (rd_start ≳ `0x84100000`).
DTB-above-rd_end pushes block up identically via `max()`
(`dtb_end=0x87f00000` ⇒ block `0x88000000`, hits three carveouts).

Also note: shipped `/memory/reg` is `0/0` (`taimen-dtb.md:53-56`) —
placement validation must parse the **ABL-patched runtime DTB**
(the one in x0; check it is non-zero before trusting), never a
host-merged DTB. Non-`no-map` fixed reserved (`splash_region`,
`easel_mem`, `crash_fb_mem`) are not subtracted by the kernel but
are still firmware-owned — exclude them too.

**Proposed fix (lead):** parse `/memory` ranges + all fixed-reg
`/reserved-memory` children from the runtime DTB; candidate-search
block placement: start at current `align_up(hi+1MiB,2MiB)`, step
+2 MiB until `[block,block+64MiB)` ⊆ RAM ∧ disjoint from every
reserved range ∧ disjoint from DTB(orig+copy)/shim/stack; die if
none below RAM top. Same candidate logic places an agent21 DTB
copy (§1). Until ABL PAs are probed this cannot be proven — but
nominal-hypothesis arithmetic already fails the block64 test, so
placement search should land before first device boot attempt,
not after.

## 5. DAIF handling

- Jump: `msr daifset,#0xf` immediately before `br x9` (`:515`),
  after arg moves (x0/x1/x2 loads first — masking cannot clobber
  args). Superset of efiboot's firmware-inherited state; kernel
  unmasks via splraise. At EL2 it sets EL2 DAIF; kernel's
  `drop_to_el1` writes its own SPSR_EL2, so no EL1 leakage. EL2
  fixtures pass. PASS. (No `isb` needed after DAIF msr for the
  `br` — PSTATE write is not a context-changing op; proven by logs
  showing `DAIF=0x3c0` pre-mask → kernel boots masked.)
- Gap (F6): `_start` (`boot/entry.S:18-34`) never masks. It relies
  on the Linux stub protocol "entered DAIF masked". If ABL entered
  unmasked at EL1, any IRQ during the (seconds-long, §6) shim run
  vectors to whatever VBAR_EL1 ABL left. One-instruction fix:
  `msr daifset, #0xf` first in `_start`. Also covers die-paths
  (spin then truly never wakes, §6).

## 6. Error-path spin + watchdog interplay (F2 HIGH, F8 LOW)

- `die()`/`die_overlap()` print once, then `spin()`: `wfi` loop
  (`:69-84`); unreachable tail also `wfi` (`:527-528`). With DAIF
  masked (QEMU/ABL protocol + F6 fix) `wfi` never wakes — a true
  stall. The print itself can hang first: UARTDM polls are
  unbounded (`boot/uart.c:141-161`, PL011 `:181-182` likewise) —
  wrong clock/base on taimen ⇒ die never reaches spin. Either way
  nothing pets anything.
- Taimen watchdog: `qcom,wdt@17817000`, merged DTBO
  `qcom,bark-time=<0x3e80>` = 16000 (base `0x2af8`=11000; ms per
  `qcom,msm-watchdog` convention; pet-time 10000). `/tmp` decompile
  `base.dts:4919-4932`, `dtbo12.dts:4310` (value not yet in repo —
  worth recording). Whether ABL arms it before jumping, and with
  what timeout, is **unknown/probe-gated** — ABL may use the same
  TCSR wdt with its own bark value.
- Interplay, both directions:
  - *Error path:* if armed, die-spin (or hung print) resets the
    device at bark (16 s class, minus ABL+shim elapsed) and ABL
    retries the same slot → reset loop whose only evidence is the
    one-shot serial banner. If disarmed: silent hang, power-cycle
    only. Both survivable for debugging *iff* serial is captured;
    neither is diagnosable from the device alone (F8: reprint the
    banner periodically in the spin loop so each reset cycle
    self-documents; busy delay, no timer assumed).
  - *Success path (worse):* shim never pets or disables the wdt,
    and TAIMEN/TAIMENRD configs contain **no watchdog driver**
    (grep: no `watchdog/wdt` in `kernel/TAIMEN*`). If ABL leaves
    it armed, a perfectly successful handoff still resets ~bark
    seconds after ABL arm — kernel reaches `root on rd0a`, then
    dies silently mid-boot. Shim runtime itself (byte memcpy of
    ~20 MiB + civac loops + UART prints at 115200) is seconds at
    most, so shim won't trip it alone; kernel early boot must
    survive on whatever margin ABL left.
- Proposed fixes (lead, in order): (1) **probe first** — dummy
  payload that spins printing timestamps measures ABL arm state +
  effective bark; do not poke TCSR wdt registers blind (clock/reset
  sequencing is C.9 GCC work, unverified). (2) If armed: shim
  disables wdt at entry (verified TCSR sequence) *or* kernel gains
  a minimal pet-only driver — decision needs the probe data.
  (3) Independent of (1): F8 banner-reprint loop in `die()`.

## 7. Consolidated lead fix list (priority order)

1. **F1** Block candidate-search vs runtime `/memory`+reserved+shim
   (§4); export shim extent symbols from `shim.ld`. Gates device boot.
2. **F2** Watchdog probe (dummy payload), then disable-in-shim or
   pet-in-kernel decision (§6). Gates device boot if ABL arms.
3. **F5** Agent21 DTB-copy must land atomically with §1 checklist
   (clean copy, x2=copy, `hi_end` incl. copy, placement via F1 search).
4. **F3/F4** Pass-1 hardening: uniform tag class die; dst–dst
   disjoint; validate-before-overlap; protect phdr range in
   physical mode (or die on physical dest overlapping
   `[initrd_start, initrd_start+phdr_end)`).
5. **F6** `msr daifset,#0xf` in `_start`.
6. **F7/F8/F9** EL2 disasm regression grep + stale-comment fixes;
   die banner reprint; entry<filesz check; wrap checks on
   `hi_end+1MiB`/`dtb_end`.

Nothing above affects QEMU EL1/EL2 results (all PASS today); F1/F2
are exactly the two device-only unknowns, and F1's nominal-map
arithmetic already fails — treat F1+F2 probe/placement work as the
pre-device critical path, ahead of any DTB-copy feature.
