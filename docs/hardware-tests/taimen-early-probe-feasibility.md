# Early probe feasibility audit — serial-free ARM64 mini-probe (host-only, 2026-12-20)

Status: **feasible with conditions** (design below). This is an
architecture audit only: no code was written, nothing was built,
no device was contacted, no gate/§7 field was filled. Starting
HEAD `f4cc2fd`. Classifications per claim: **STATIC-CONFIRMED**
(factory merged DTB), **RUNTIME-CONFIRMED** (read on the real
device during the Android characterization; DT *values* there
were denied, so this mostly means existence/topology),
**HW-UNPROVEN** (behavior of our code on real hardware — nothing
currently qualifies), **UNKNOWN** (not established anywhere).

## 1. Current architecture (what exists today)

Files: `boot/entry.S` (37 lines), `boot/shim_main.c`,
`boot/uart.{c,h}`, `boot/image_header.S`, `boot/shim.ld`,
`boot/Makefile`; probe builder `tools/make_probes.py`.
No built shim binaries exist in the repo worktree (cleaned);
on mireo: `repo/boot/shim-image.bin` 9,968 B
SHA-256 `ce700312…91d0` (2026-12-20 13:46 build, current-source
era) and the frozen kernel `bsd.rd.taimen`
(15,860,376 B, `0b2690ae…746458`, unchanged — re-hashed read-only
for this audit).

| | As-built P1 stub (in probes) | Current shim source (repo) | Current mireo shim-image |
|---|---|---|---|
| Size / SHA-256 | 7,424 B / `7ad07e76…` | — (source only) | 9,968 B / `ce700312…` |
| UART backend | UARTDM `0xc1b0000` (disassembly-proven) | selectable; ABL build = UARTDM | UARTDM (presumably; not rebuilt here) |
| Entry snapshot | x0 only (`mov x19,x0`) | x0 only (`entry.S:27`) | = source |
| Prints | banner, dtb_pa, FDT totalsize/version, initrd bounds, bootargs, PT_LOAD lines, EL/SCTLR/DAIF before jump | same + block/mem/resv counts, GCC poke line, ramoops/FB0 lines | = source |
| `/memory` + reserved parsing | **none** (pre-C.11 placement; PT_LOAD-vs-DTB overlap checks only) | full walker: memory ranges, reserved children (reg/no-map/ramoops/splash by name) | = source |
| Ramoops record | **none** (no such code/strings) | late record post-validation (`shim_main.c:828-845`) | = source |
| FB0 dots | **none** | late dots post-validation (`:855-862`) | = source |
| Donor DTB in probe | base.dtb only (not merged) | n/a (kernel boot would append merged) | n/a |

`die()` today (current source, `boot/shim_main.c:109-120`):
prints `ERROR: shim: <reason>` on UART, then `wfi` spin
forever. No marker is persisted on any die path. The first
output of `shim_main` is the UART banner (`:203`) — **before**
any validation — through `uart_putc` whose UARTDM polls are
unbounded spins (`boot/uart.c:143-160`: SR TX_EMPTY/TX_READY
loops with no timeout, predicated on firmware-left clocks).

## 2. Early ramoops diagnostics — feasible, with a validated-region gate

Questions from the task, answered:

- **Is the ramoops address known early?** Not in code today:
  `ramoops_addr` is discovered mid-walk from reserved-memory
  child names containing `ramoops` + a `reg` (`:293-322`).
  No hard-coded probe address exists in current source.
  STATIC-CONFIRMED candidate region: merged tree
  `ramoops_region@b0000000 reg=<0xb0000000 0x200000>`,
  `no-map`, adjacent `ramoops_meta_region@affff000/0x1000`
  (DT contract audit §5). RUNTIME-CONFIRMED: node/device
  existence only (`soc:ramoops`, region names — values denied).
  **Design rule (binding for any implementation): no fixed
  address may be written to on static evidence alone.** The
  region must be re-derived from the *handed-over* DTB at
  probe runtime and validated before the first write.
- **Must it come from the handed-over DTB?** Yes — the probe
  must use the same tree ABL passes in x0 (that is the tree
  whose `/memory` + `/chosen` patching it is measuring).
  A corrupt/unexpected tree must be able to veto the write.
- **Can a damaged FDT prevent safe discovery?** Yes, and the
  design must let it: header bounds checks first (magic,
  totalsize sanities, struct/strings bounds — reuse the
  existing validation block `:207-248`), then a *bounded
  token walk* that only records (memory ranges,
  reserved-memory children with reg/no-map, chosen initrd
  props) and dies without writing anywhere on truncation.
- **Validation before write (SAFE path):** write the record
  only if all of: region size ≥ record size; region 8-byte
  aligned; region fully inside one parsed `/memory` range;
  region disjoint from probe image span, DTB span
  `[x0, x0+totalsize)`, and initrd span (when present).
  Current late-record guard (`:834-836`) is a subset of this
  (size/align/memory-containment) — the mini-probe adds the
  overlap checks. If `/memory` parses as `0/0` (ABL did not
  patch), containment fails and **no ramoops write happens**
  — correct safe behavior, and itself a measurable result
  via the other channels (FB0 is under the same gate).
- **Cache / ordering:** entry state is assumed MMU-off direct
  physical (entry contract `entry.S:3-6`; ABL handoff actually
  UNKNOWN, Gate 4). Writes to DRAM are then coherent enough,
  but a warm reset can lose dirty cache lines: the existing
  `clean_dcache` helper (CTR_EL0 line-size walk,
  `shim_main.c:131+`) must run over the record followed by
  `dsb sy` before spinning. 64-bit fields avoid torn reads.
- **Warm-reset recognition:** record format (see §4) carries
  magic + format version + stage + checksum-last semantics:
  fields are written first, `dsb`, checksum word written
  last, `dsb` + cache clean; a reader validates magic →
  version → checksum before trusting any field. An absent/
  zero/torn record (checksum mismatch) reads as "no valid
  probe record", never as data.
- **Readback risk (the weak point, UNKNOWN):** the stock
  region is an Android pstore ramoops zone. Android's ramoops
  driver owns that memory after reboot (dmesg buffer layout,
  meta region at `0xaffff000`); a custom record at offset 0
  may be partially overwritten or reinterpreted before any
  host read, and pstore files are normally root-only under
  Android. Readback paths in decreasing fidelity:
  (a) a second probe stage re-entering warm (probe reads its
      own record and reports via UART/FB0) — complex;
  (b) Android pstore after reboot to stock — permission and
      layout survival both UNVERIFIED;
  (c) treat ramoops as write-only evidence unless (a)/(b) is
      demonstrated. **The feasibility verdict therefore does
      not depend on ramoops readback succeeding**: FB0 (visual)
      + UARTDM (tapped) are the primary channels, ramoops is
      the persistent bonus whose readback must be proven in
      the QEMU warm-reset test (§5) as far as QEMU allows and
      labeled HW-UNPROVEN until a real warm reset demonstrates it.

## 3. FB0 as diagnostic channel — OPTIONAL (memory-safe, format UNKNOWN)

Static/runtime facts: `splash_region@9d600000` size `0x2400000`,
status `disabled` in the static tree (name+reg runtime-confirmed,
values denied); Android framebuffer is 1440×2880 with stride
1472 px (SurfaceFlinger, characterization A18); **bpp is
UNKNOWN** (fb attributes denied, A16) and UBWC usage in the
splash buffer is UNKNOWN (count-only UBWC tokens, A18).

Feasibility: writing the first 256 bytes after the same
validated-region gate as §2 is memory-safe (inside a parsed,
contained region; display registers are never touched — ABL
either keeps scanning the splash buffer during fastboot, in
which case dots appear, or the panel is dark, in which case
they don't: either way no state is disturbed). Format caveat
carried over from the contract audit: at 32bpp 256 B = 64 px of
row 0; at 24bpp the same bytes cycle channels (still non-black,
lane pattern shifts). A format-robust early marker writes
**all-0xFF bytes** (white under RGB/BGR at 24 or 32 bpp) over
the first 256 B instead of 32-bit pixel words. UBWC-tiled
storage would scramble any linear pattern — visual result
UNKNOWN until hardware. Classification: **OPTIONAL channel,
HW-UNPROVEN**; never the sole diagnostic.

## 4. Options compared

| | A: instrument current shim early | B: dedicated mini-probe (recommended) | C: as-built P1 unchanged |
|---|---|---|---|
| Idea | entry snapshot globals; flush record after walker; die() writes stage record when validated; reorder banner after first flush or bound UART polls | new ~2–4 KB freestanding stub: asm entry snapshot → minimal bounded FDT walk (memory/reserved/chosen only) → validated ramoops/FB0 flush → UART print → spin; **no ELF parser, no jump-out instruction at all** | codec accept/reject only |
| Size/complexity | medium diff in frozen shim; touches proven path; full QEMU regression re-run owed | small new code; reuses walker *logic* by copying the bounded subset; own linker script pattern (`shim.ld`), image header reused for ABL acceptance | zero work |
| Safety | die-path ordering is the risk: most die() sites run before ramoops discovery; needs a validated-flag discipline everywhere | safest by construction: no kernel entry exists to reach; writes only behind the §2 gate; UART bounded or after markers | safest image (proven die-before-jump), but see diagnostic column |
| Diagnostic quality | highest (full shim log + early markers) if it works | exactly the Gate-4 measurements (PC/EL/SCTLR/DAIF/x0–x3, DTB magic/totalsize, memory ranges, initrd bounds/absent, stage+die code, checksum) | codec only (host accept/reject) |
| Artifact impact | changes frozen shim → new shim-image + rebuilt probes + QEMU revalidation | new files only; frozen shim/kernel untouched | none |
| Main risk | subtle ordering bugs in a boot-critical path | ramoops readback uncertainty (§2) applies equally; FB0 format UNKNOWN | measures almost nothing (P1 audit §7) |

Recommended concept (**B**, with C kept as the zero-work codec
pre-step if the owner wants it): a mini-probe whose *only* exits
are `spin` (after UART print) — there is no branch-to-payload
instruction in the binary, so "never starts OpenBSD" is a
structural property, not a validation property. Record format
(must fit the validated 40-byte-minimum guard; propose 128 B):

```
offset 0x00  magic "TAIM" (0x5441494d)
offset 0x08  format_version (u32) = 1
offset 0x0c  stage_reached (u32 enum: 1=entry snapshot, 2=fdt-ok,
             3=memory-ok, 4=initrd-seen|absent, 5=die)
offset 0x10  die_code (u32, 0 = none; enumerated)
offset 0x18  entry_pc          offset 0x20  el_sctlr_daif_packed
offset 0x28  x0 (dtb_pa)       offset 0x30  x1
offset 0x38  x2                offset 0x40  x3
offset 0x48  fdt_magic         offset 0x4c  fdt_totalsize
offset 0x50  mem_range0_addr   offset 0x58  mem_range0_size
offset 0x60  initrd_start      offset 0x68  initrd_end (0/0 = absent)
offset 0x70  checksum32 (xor of all preceding u32 words, written LAST)
offset 0x78  uart_bytes_emitted (u32, diagnostic completeness)
```

Sequence: (0) asm entry captures PC/EL/SCTLR/DAIF/x0–x3 into
globals before any MMIO; (1) FDT header validation, no writes;
(2) bounded walk collecting memory/reserved/chosen; (3) region
validation gate (§2) → FB0 256×0xFF + record flush + cache
clean; (4) bounded UART print (poll cap, drop-on-timeout);
(5) spin. Any failure before (3) leaves memory untouched and
is visible only via UART — by design.

## 5. QEMU / host test plan (required before any implementation)

All in QEMU virt with the existing harness pattern
(`tools/qemu_harness.sh` + synthetic DTB fixtures; x0 = fixture
DTB via TEST_HARNESS-style entry). The probe must never jump:
pass = timeout-spin with expected marker state, *absence* of
any payload-alive equivalent.

| # | Fixture DTB / condition | Expected probe behavior |
|---|---|---|
| T1 | valid minimal FDT (memory 1 range, reserved ramoops+splash, chosen initrd present) | stage 4 record valid checksum; FB0 region first 256 B = 0xFF; UART log complete |
| T2 | bad FDT magic | die code MAGIC; **no** ramoops/FB0 writes (canary check) |
| T3 | truncated totalsize / struct overrun | die code TRUNC; no writes |
| T4 | `/memory reg = 0/0` | memory result = ABSENT/EMPTY; no ramoops write (containment gate); UART reports it |
| T5 | reserved-memory missing ramoops child | no ramoops write; FB0 only if splash validated |
| T6 | ramoops reg misaligned / size < record / overlapping DTB span | no write; die code REGION |
| T7 | initrd props missing / inverted (end<start) | stage records ABSENT/INVALID distinctly; no jump (nothing to jump to) |
| T8 | splash missing or size < 256 | FB0 skipped, record still flushed |
| T9 | warm reset: run to spin, QEMU `system_reset`, second-stage reader stub (or harness memory dump) reads record | magic+checksum valid after reset; torn/absent treated as no-record |
| T10 | killed mid-flush (host timeout during record write) | checksum invalid/absent → reader reports INCOMPLETE, never garbage fields |

Host-side complements: `tools/check_taimen_fdt.py`-style
validator extended to the record format; unit tests for the
record checksum/encoder in Python mirroring the C layout;
existing suites (`unittest discover`, QEMU cases 3+4) must stay
green — they exercise the untouched shim, proving no
regression was introduced by adding new files.

## 6. Decision inputs still needed (owner, before any build)

1. Option A/B/C choice (this audit recommends B; C remains the
   no-new-code codec pre-step).
2. Gate 3/4/5 + ABL/EDL decisions (`docs/gate345-risk-audit.md`,
   still unsigned) — a mini-probe boot is still a
   `fastboot boot` after unlock, with the same wedge states.
3. §7 GO + renewed consent (still unsigned) before any
   execution-phase command.
4. Ramoops readback acceptance: proceed with FB0+UART as primary
   channels and ramoops readback as best-effort (recommended),
   or require a demonstrated readback path first (may be
   impossible pre-unlock → would block B's persistence claim).
5. Donor DTB for the probe image: merged tree (recommended —
   representative of the kernel boot) vs base (current P1
   choice, less representative).

## Closing confirmation

Architecture/feasibility audit only. No device command, no
build, no artifact created or overwritten, no kernel/shim/
driver change, no gate or §7 field filled. Existing kernel and
shim artifacts verified unchanged (`bsd.rd.taimen`
`0b2690ae…746458` on mireo; repo tree clean apart from this
document). Unlock remains NO-GO; P1 and any mini-probe boot
remain BLOCKED pending the decisions in §6.
