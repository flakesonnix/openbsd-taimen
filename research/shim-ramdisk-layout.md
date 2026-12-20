# Shim ramdisk layout analysis — ~19–20 MiB `bsd.rd` payload (Task A4, Phase C.8)

Read-only analysis. This file is the only artifact of this task; no code,
fixture, or doc was changed. Base: HEAD `6c59c01` (Phase C.7) plus the
untracked C.8 sibling files noted in §6 (`kernel/TAIMENRD`,
`tests/fixtures/taimenrd-layout.json`, `tests/run_taimenrd_boot.sh`,
`tools/check_kernel_elf.py`, `research/c8-docs-draft.md` — all read, none
edited here).

**Question:** for a raw uncompressed OpenBSD ELF in the ramdisk field
(stock `bsd.rd` 19,851,545 B, and a placeholder TAIMENRD ~20.5 MiB), where
does `boot/shim_main.c` put the kernel load block, does block+span fit
the 512 MiB QEMU RAM and the 64 MiB kernel block, does anything overlap,
and is "destination after source" safe for the segment copies? Also: what
would the naive ABL map (DRAM `0x80000000` + stock header addresses) look
like, and which collisions are real vs hypothesis artefacts?

**Declared placeholders (TAIMENRD has no verified binary in-repo yet** —
`research/c8-docs-draft.md:8-16` still lists size/SHA as `[FILL FROM A5]`):

- `S_T = 20.5 MiB = 21,495,808 B = 0x1480000` (exact binary MiB, chosen so
  every derived address below is exact). The sibling fixture uses
  `0x13a0000 = 20,578,304 B` (19.625 MiB); §2 shows it lands in the same
  2 MiB block bin, so no conclusion depends on the choice.
- `span_T ≈ 20.8 MiB`, represented below as `0x14d0000` (20.8125 MiB,
  span-from-block-base). Sensitivity: measured TAIMEN (non-rd) span is
  `0x14b0000` (20.6875 MiB, §2) and any span ≤ 21 MiB gives the same
  verdicts; used-end addresses for TAIMENRD are therefore marked `≈`.
  Exact span must be recomputed from the built ELF
  (`max((p_paddr & 0x7fffffffff) + p_memsz)`, cf.
  `tools/check_kernel_elf.py:226-235` check 5) once it exists.

## 0. Inputs (all verified in-repo)

| Fact | Source |
|---|---|
| QEMU map: shim `0x40000000`, DTB `0x44000000`, payload `0x48000000`, RAM 512 MiB `0x40000000..0x60000000` | `tools/qemu_harness.sh:7-12,35-38,133` |
| Harness file-size preflight: shim <64 MiB (to DTB slot), DTB <64 MiB, payload ≤ `RAM_END-0x48000000` = 384 MiB | `tools/qemu_harness.sh:90-92` |
| VA block choice `block_base = align_up(max(initrd_end,dtb_end)+1MiB, 2MiB)` | `boot/shim_main.c:349-352` |
| DST translation `block_base + (p_paddr & 0x7fffffffff)` if `p_paddr>>48`, else verbatim | `boot/shim_main.c:120-126` |
| Span assert (entry mask `==0x200000`, `esym_max-block_base ≤ 64MiB`) — **now present** | `boot/shim_main.c:423-431` |
| Pass-1 overlap dies: dest vs DTB; dest vs ramdisk source (own + later) | `boot/shim_main.c:386-411` |
| Pass-2 copies in phdr order, byte-wise forward `shim_memcpy` + BSS memset | `boot/shim_main.c:58-63,459-483` |
| Stock `bsd.rd`: 19,851,545 B (`0x12ee919`, 18.932 MiB), LOAD masks `0x200000/0x800000/0xa00000`, span-from-block `0x16bf500` (22.747 MiB) | `research/openbsd80-abi.md:31-38,68-75` |
| Stock QEMU run: DTB totalsize `0x1eb5`, `initrd_end=0x492ef000`, `block_base=0x49400000`, dsts `0x49600000/0x49c00000/0x49e00000`, `esym=0x4aabf500` | `tests/fixtures/obsd-qemu-boot.log:4-11`, `docs/boot-shim.md:104-118` |
| Fixtures page-round `initrd_end = align_up(0x48000000+size, 0x1000)` | `tests/run_qemu_regression.sh:101,270`, `tests/run_taimenrd_boot.sh:227` |
| TAIMEN (non-rd) QEMU run: masks `0x200000/0x600000/0x800000`, `esym=0x4a8b0000` ⇒ span-from-block `0x14b0000` | `tests/fixtures/taimen-qemu-boot.log:7-11` |
| ABL header addrs (base-rel): kernel `0x8000`, ramdisk `0x1000000`, tags `0x100`; DRAM base `0x80000000` added by ABL is **hypothesis** | `docs/boot-shim.md:28,52-57`, `tools/mkbootimg_v0.py:82-85` |
| Stock Linux Image: `text_offset 0x80000`, `image_size 0x2688000`, decompressed 36,369,408 B; appended DTB 392,041 B (`0x5fb69`) | `docs/boot-shim.md:25,29`, `research/bootloader-analysis.md:327-329` |
| Shim taimen link example `SHIM_BASE=0x80008000`; ABL image = 64 B header + flat shim (code shifted +64) | `boot/shim.ld:10-11`, `boot/Makefile:40-51`, `boot/image_header.S:33-47` |

Arithmetic below was recomputed with scripts and cross-checked against
the serial logs above (stock row matches the log to the byte).

## 1. Formula, bins, thresholds (QEMU harness)

```
hi_end     = max(initrd_end, dtb_end)                     shim_main.c:350-351
block_base = align_up(hi_end + 0x100000, 0x200000)        shim_main.c:352
block64    = [block_base, block_base + 0x4000000)         locore contract
entry_pa   = block_base + 0x200000                        (asserted, :426-427)
used_end   = block_base + span                            span = max(mask+memsz)
esym       = align_up(used_end, 8)                        shim_main.c:452
```

- **Gap:** `block_base - hi_end = align_up(hi+1MiB,2MiB) - hi ∈ [1 MiB, 3 MiB)`
  (the align-up adds `[0,2MiB)` to `hi+1MiB`). Block is *strictly* after
  both DTB end and ramdisk end, by ≥1 MiB.
- **2 MiB bins:** `block_base = B` (2 MiB-aligned) iff
  `hi_end ∈ (B-3MiB, B-1MiB]`. With DTB at `0x44000000` (end ≪ ramdisk end
  in every fixture), `hi_end = initrd_end` and, page-rounded:
  block `0x49400000` ⇔ `S ∈ (17 MiB, 19 MiB]`; next bin block
  `0x49600000` ⇔ `S ∈ (19 MiB, 21 MiB]`. A ±1 MiB payload-size error
  therefore does **not** move the block for either payload here.
- **RAM-fit threshold:** `block64_end ≤ 0x60000000` ⇔ `block_base ≤ 0x5c000000`
  ⇔ `hi_end ≤ 0x5bf00000` ⇔ `S_page ≤ 0x13f00000` = 334,495,744 B (319 MiB).
  Note the harness payload preflight (384 MiB, §0) is *looser* than this:
  a 319–384 MiB payload would pass `qemu_harness.sh` but its 64 MiB block
  would exit RAM — and the shim does not check RAM top (§5, R4). At
  ~20 MiB the margin to the threshold is ~15×.
- **Block-fit:** shim dies unless `span ≤ 64 MiB` (`shim_main.c:428-430`)
  and entry mask `== 0x200000` (`:426-427`). (This supersedes the
  "no span check" latent note in `research/openbsd80-abi.md:227,303-310`;
  the A4-P1 assert has landed.)

## 2. QEMU exact addresses — stock vs TAIMENRD placeholder

RAM `[0x40000000, 0x60000000)`. DTB fixture totalsize `0x1eb5` (7,605 B)
from the C.4 log ⇒ `dtb = [0x44000000, 0x44001eb5)`. Synthetic-DTB builds
differ in totalsize but `dtb_end` stays at `0x4400xxxx` ≪ `rd_end`, so
`hi_end = rd_end` regardless.

| Region | Stock `bsd.rd` S=`0x12ee919` (verified vs log) | TAIMENRD placeholder S_T=`0x1480000` (20.5 MiB) |
|---|---|---|
| shim | `[0x40000000, +size)` linked at RAM base; harness bound <64 MiB to DTB slot | same |
| dtb | `[0x44000000, 0x44001eb5)` | same fixture |
| ramdisk source (raw) | `[0x48000000, 0x492ee919)` | `[0x48000000, 0x49480000)` |
| `initrd_end` (page-rounded, fixture) | `0x492ef000` (log line 5) | `0x49480000` (already aligned; raw = page) |
| `hi_end` | `0x492ef000` | `0x49480000` |
| **block_base** | **`0x49400000`** (log line 7 ✓) | **`0x49600000`** |
| gap `block_base-hi_end` | `0x111000` (1.066 MiB) | `0x180000` (1.500 MiB) |
| entry PA (`block+0x200000`) | `0x49600000` | `0x49800000` |
| PT_LOAD dsts | `0x49600000` (+`0x4001a8`), `0x49c00000` (+`0x14f400`), `0x49e00000` (+memsz `0xcbf500`) | entry dst only known until ELF exists: `0x49800000`; others `block+mask` per ELF |
| used_end / esym | `0x4aabf500` / `0x4aabf500` (log line 11 ✓) | `≈0x4aad0000` (block+`0x14d0000`) |
| span-from-block | `0x16bf500` = 23,852,288 B (22.747 MiB) | `≈0x14d0000` (20.8125 MiB) |
| headroom in 64 MiB block | `0x2940b00` (41.253 MiB) | `≈0x2b30000` (43.188 MiB) |
| block64 end | `0x4d400000` | `0x4d600000` |
| slack block64_end → RAM end `0x60000000` | `0x12c00000` = **300 MiB exactly** | `0x12a00000` = **298 MiB** |
| slack used_end → RAM end | `0x15540b00` (341.253 MiB) | `≈0x15530000` (341.188 MiB) |

Sensitivity rows (same formulas):

- Sibling-fixture size S=`0x13a0000` (19.625 MiB): rd_end `0x493a0000`,
  **block_base still `0x49600000`**, gap `0x260000`. Only rd_end/gap move.
- TAIMEN-measured span `0x14b0000` instead of `0x14d0000`: TAIMENRD
  used_end `0x4aab0000`, headroom `0x2b50000`. Span anywhere in
  `[0x14b0000, 0x1500000]` ⇒ used_end ∈ `[0x4aab0000, 0x4ab00000]` — all
  verdicts unchanged.

**Verdict (QEMU): PASS with large margins.** Block+64 MiB ends at
`0x4d400000` (stock) / `0x4d600000` (TAIMENRD-ph), 300/298 MiB below RAM
top; used span ends ~341 MiB below RAM top and ~41–43 MiB below block
top. No overlap: shim (<`0x44000000`) < DTB (`0x44001eb5`) < ramdisk
source (`…0x492ef000`/`…0x49480000`) < gap < block64. §3 proves it with
`tools/memcheck.py`.

(File-budget footnote, separate from RAM: raw TAIMENRD-ph 21,495,808 B in
the 41,943,040 B (40 MiB) boot partition leaves 20,447,232 B for header
page + kernel field; stock leaves 22,091,495 B. Both fit trivially.)

## 3. memcheck example (QEMU, TAIMENRD placeholder) — verified

`tools/memcheck.py` takes a flat `{"regions":[{"name","start","size"}]}`
list (hex strings OK) and flags **any** intersecting pair
(`tools/memcheck.py:9-15,89-106`). The used span is *inside* the 64 MiB
block, so — following the sibling fixture's partition trick — the block
is encoded as three adjacent regions head/used-span/tail summing to
`0x4000000`. Example only (not a repo file; verified from a temp copy,
exit 0, no `OVERLAP` lines):

```json
{"regions": [
  {"name": "shim", "start": "0x40000000", "size": "0x20000"},
  {"name": "dtb", "start": "0x44000000", "size": "0x1eb5"},
  {"name": "ramdisk-source", "start": "0x48000000", "size": "0x1480000"},
  {"name": "kernel-block-head", "start": "0x49600000", "size": "0x200000"},
  {"name": "kernel-used-span", "start": "0x49800000", "size": "0x12d0000"},
  {"name": "kernel-block-tail", "start": "0x4aad0000", "size": "0x2b30000"}
]}
```

Output (exit 0):

```text
0x40000000..0x40020000 (0x20000) shim
0x44000000..0x44001eb5 (0x1eb5) dtb
0x48000000..0x49480000 (0x1480000) ramdisk-source
0x49600000..0x49800000 (0x200000) kernel-block-head
0x49800000..0x4aad0000 (0x12d0000) kernel-used-span
0x4aad0000..0x4d600000 (0x2b30000) kernel-block-tail
```

Notes: shim `0x20000` is a reservation convention (128 KiB incl. the
64 KiB `.stack`, `boot/shim.ld:54-58`), **not** a measured `shim.bin`
size — replace with `wc -c` at build time (any value <64 MiB passes the
harness bound and stays disjoint here). DTB size `0x1eb5` is the C.4
fixture totalsize. `kernel-used-span` size `0x12d0000` =
span-from-entry (`0x14d0000-0x200000`); head+span+tail = `0x4000000`.

## 4. ABL-side hypothetical map (DRAM `0x80000000` + header rel addrs)

Hypothesis only (`docs/boot-shim.md:28,52-57`): ABL adds DRAM base
`0x80000000` to base-relative header addrs kernel `0x8000` / ramdisk
`0x1000000` / tags `0x100` (`tools/mkbootimg_v0.py:82-85`). Naive regions:

| Region (naive) | Addresses |
|---|---|
| tags/DTB scratch | `[0x80000100, 0x8005fc69)` (stock DTB 392,041 B) |
| kernel field dest | `0x80008000`; stock Image span `[0x80008000, 0x82690000)` (`+0x2688000`) |
| ramdisk dest (stock S) | `[0x81000000, 0x822ef000)` (page end) |
| ramdisk dest (TAIMENRD-ph) | `[0x81000000, 0x82480000)` |
| shim-derived block (stock S, `dtb_end<rd_end` assumed) | block `0x82400000`, entry `0x82600000`, used_end `0x83abf500`, block64_end `0x86400000` |
| shim-derived block (TAIMENRD-ph) | block `0x82600000`, entry `0x82800000`, used_end `≈0x83ad0000`, block64_end `0x86600000` |

Collision table (pair → verdict under the naive hypothesis):

| Pair | Verdict | Detail |
|---|---|---|
| tags-DTB vs kernel-field | **OVERLAP** | `[0x80008000,0x8005fc69)` — DTB at `tags+base` would cover the kernel-field start; ABL must relocate the DTB (final PA unknown, probe-gated) |
| ramdisk vs stock Image span | **OVERLAP (whole ramdisk)** | stock: `[0x81000000,0x822ef000)` ⊂ `[0x80008000,0x82690000)`; TAIMENRD-ph likewise. Naive base+rel cannot simultaneously describe the stock decompressed span and the ramdisk — ABL relocates one/both, or `image_size` span ≠ occupied RAM. Unknown. |
| shim footprint vs ramdisk | DISJOINT (expected) | shim at `0x80008000` (+64 B header, `boot/Makefile:59-60`); gap to `0x81000000` is `0xff8000` (15.969 MiB). Fits iff image+stack footprint < that — true by >100× for a tens-of-KiB shim; **verify** with built `shim.bin+shim-image.bin` size + 64 KiB stack |
| shim footprint vs tags-DTB | **OVERLAP if DTB at tags+base** | same row as tags-vs-kernel: our shim *is* the kernel field |
| ramdisk source vs shim-derived block | DISJOINT by construction | block after `rd_end`+≥1 MiB gap (`0x111000` stock / `0x180000` TAIMENRD-ph); holds for any `dtb_end≤rd_end`; if `dtb_end>rd_end`, `max()` pushes block above DTB instead (still disjoint, §5 R4/R5) |
| block64 vs stock Image span (counterfactual) | OVERLAP (tail) | stock block `[0x82400000,0x82690000)` 0x290000 (2.563 MiB); TAIMENRD-ph `[0x82600000,0x82690000)` 0x90000 (0.563 MiB). Irrelevant to our payload (kernel field = small shim, not stock Image) but shows the block lands inside where the stock span would have been |
| block64 vs DRAM top (4 GiB from `0x80000000` ⇒ `0x180000000`) | DISJOINT / far inside | block64_end `0x86400000`/`0x86600000`, ~3.9 GiB below top. **But** `/reserved-memory` `no-map` carveouts inside the low window are unknown until the ABL-patched DTB is captured — cannot PASS this row from host data (cf. `docs/hardware.md:25`, `research/openbsd80-abi.md:206-214`) |

Naive-map memcheck (temp copy, exit 1 — the two hypothesis collisions):

```json
{"regions": [
  {"name": "tags-dtb-naive", "start": "0x80000100", "size": "0x5fb69"},
  {"name": "kernel-field-naive", "start": "0x80008000", "size": "0x2688000"},
  {"name": "ramdisk-naive", "start": "0x81000000", "size": "0x1480000"}
]}
```
```text
OVERLAP tags-dtb-naive kernel-field-naive 0x80008000..0x8005fc69
OVERLAP kernel-field-naive ramdisk-naive 0x81000000..0x82480000
```

**Verdict (ABL):** the naive map is internally inconsistent for stock
exactly as already flagged (`research/bootloader-analysis.md:351-356`),
so ABL PAs (decompressed-kernel dest, DTB scratch, ramdisk dest, entry
EL) remain probe-gated dummy-payload measurements. What *does* transfer:
the shim's block formula is identical on device, so **if** ABL hands the
shim `initrd=[0x81000000, rd_end)` with `dtb_end ≤ rd_end`, the block
lands at `0x82400000` (stock-size) / `0x82600000` (TAIMENRD-ph) with the
same ≥1 MiB source gap and ~43 MiB in-block headroom. Do not reuse QEMU
addresses on device.

## 5. `shim_main.c` placement-risk audit

**R1 — Dest-after-source: SAFE for VA-tagged payloads (the bsd.rd /
TAIMENRD case).** Proof: VA entry ⇒ `block_base > initrd_end`
(`shim_main.c:349-352`, gap ≥1 MiB, §1). Every real LOAD is uniformly
VA-tagged (`p_paddr>>48≠0`, verified stock `research/openbsd80-abi.md:27`,
TAIMEN log), so each `dst = block_base + mask ≥ block_base+0x200000 >
initrd_end ≥ src1` for all segments (sources validated inside ramdisk,
`shim_main.c:375-377`). Hence Pass-2 destinations are disjoint from
**every** source — own, earlier, later, and the ELF header/phdr area the
loop re-reads per segment (`:460-470`) — forward byte `shim_memcpy`
(`:58-63`) cannot clobber unread bytes in any order, BSS memset
(`:478-480`) is likewise in-block, and Pass-1's dest-vs-source dies
(`:390-411`) are redundant belt-and-braces here. After the jump the
kernel may reuse the source range as ordinary RAM (it ignores
`linux,initrd-*`, `research/openbsd80-abi.md:237`); irrelevant — copying
is complete and caches are cleaned (`:484-488`) before `br` (`:518`).

**R2 — Physical (non-VA) path latent edge.** `block_base=0`, `dst=p_paddr`
verbatim (`:124-125`); Pass 1 permits dest overlapping the ramdisk only
past the segment's own source end and clear of *later PT_LOAD sources*
(`:390-411`), but phdr/header bytes (file offsets `< first LOAD offset`,
e.g. `<0x10000`) are not a PT_LOAD source range — an early physical dest
covering them would corrupt later Pass-2 phdr re-reads. Not exercised by
VA bsd.rd/TAIMENRD; only QEMU synthetic physical payloads use this path.

**R3 — Mixed-tag latent.** Block mode is decided from `e_entry` alone
(`:349`), translation per segment (`:124`). A verbatim-PA LOAD inside a
VA-entry ELF would bypass the block; Pass 1 catches dest-vs-DTB and
dest-vs-source but not dest-vs-shim/stack, RAM top, or carveouts. Real
kernels are uniform; consider requiring uniform tag class (already
noted `research/openbsd80-abi.md:336-341` P4).

**R4 — No RAM-top / `/memory` / `/reserved-memory` / shim-self check
(main remaining gap).** The shim walks only `/chosen` (`:213,245-262`);
it never parses `/memory` or `no-map` ranges and never consults its own
image/stack extent (linker symbols unused for this). Consequences if the
heuristic block landed badly: beyond RAM top → silent corruption (no
die); over a `no-map` carveout → kernel re-adds the block to UVM anyway
(`research/openbsd80-abi.md:206-214,230`); over the shim/stack → corrupts
the running loader. QEMU: PASS by arithmetic (298–300 MiB slack, fixture
`/memory` covers the block, shim at `0x40000000` ≪ block). ABL: RAM-top
fine (§4), carveouts unknown. Fix direction (not in this read-only task):
parse `/memory`+`no-map`, require `[block,block+64MiB)` inside RAM,
disjoint from carveouts and shim range — i.e. P2 in
`research/openbsd80-abi.md:312-321`.

**R5 — DTB-end influence.** `max(rd_end, dtb_end)` (`:350-351`) plus
per-segment dest-vs-DTB die (`:386-387`) keep the DTB outside the block
(the kernel steal-pool hazard, `research/openbsd80-abi.md:188-193`).
QEMU `dtb_end=0x44001eb5` ≪ rd_end, no effect. On ABL, an exotic DTB
scratch PA above rd_end would push the block up in 2 MiB steps — safe
vs DTB/source, but into unchecked territory per R4. Also theoretical:
no wrap check on `hi_end+0x100000` for crafted u64 FDT bounds; real
bounds are validated (`initrd_end>start`, `:280-281`) and sizes here are
far from any edge.

## 6. Sibling fixture discrepancy (flagged, not edited — owned elsewhere)

`tests/fixtures/taimenrd-layout.json` (untracked in this worktree) is
internally consistent as a memcheck input (verified: exit 0), but its
coordinates encode the **stock-size bin**, not its own placeholder size:

- Its ramdisk `size 0x13a0000` ⇒ rd_end `0x493a0000` ⇒ shim computes
  block **`0x49600000`** (§1 bins: S=19.625 MiB ∈ (19,21] MiB), yet the
  fixture places `kernel-block` at `0x49400000` (the ≤19 MiB stock bin,
  "0x60000 below kernel block base" per its note) — one 2 MiB step low
  vs runtime. The runtime shim derives block dynamically (`:352`), so
  booting is unaffected; the fixture's block/head/span/tail partitions
  would need recomputing for the real TAIMENRD size.
- Its `kernel-span` size `0x16c0000` from entry ⇒ span-from-block
  `0x18c0000` (24.75 MiB), which matches neither the ~20.8 MiB TAIMENRD
  estimate nor the measured TAIMEN span-from-block `0x14b0000`
  (span-from-entry `0x12b0000`); the note conflates the first LOAD dst
  (`0x49600000`) with a span size.

Recommendation for its owner: regenerate partitions from the built
TAIMENRD ELF (recipe in Appendix) and re-run memcheck; keep the
partition trick itself (validated in §3).

## 7. Verdict summary

1. **QEMU stock (verified end-to-end in logs):** block `0x49400000`,
   block64_end `0x4d400000`, 300 MiB slack to RAM top, span headroom
   41.253 MiB, zero overlaps (memcheck-form §3 with stock numbers).
2. **QEMU TAIMENRD placeholder (20.5 MiB / span ~20.8 MiB):** block
   `0x49600000`, block64_end `0x4d600000`, 298 MiB slack, headroom
   ~43.2 MiB, zero overlaps (memcheck exit 0, §3). Block choice is
   insensitive to ±1 MiB size error (2 MiB bins, §1).
3. **Dest-after-source copies: SAFE** for VA-tagged bsd.rd/TAIMENRD
   (R1 proof); physical-path and mixed-tag edges are latent only (R2/R3).
4. **ABL naive map: two hypothesis collisions** (tags-DTB vs kernel
   field; ramdisk vs stock Image span) prove ABL relocates something;
   device PAs remain probe-gated. Under the stated assumptions the
   on-device block would be `0x82400000`/`0x82600000` with identical
   gaps/headroom (§4).
5. **Open shim risks before device trust:** R4 (no `/memory`/
   reserved/shim-self/RAM-top validation of block placement) is the
   load-bearing one; R2/R3 are latent-path hardening. None affects the
   QEMU results above.

## Appendix — recompute recipe for the real TAIMENRD binary

```text
S        = wc -c < bsd.rd.taimen
rd_end   = align_up(0x48000000 + S, 0x1000)          # fixture convention
hi_end   = max(rd_end, 0x44000000 + dtb_totalsize)   # dtb_totalsize from log line "FDT totalsize="
block    = align_up(hi_end + 0x100000, 0x200000)     # check vs log "block_base="
span     = max((p_paddr & 0x7fffffffff) + p_memsz)   # readelf -l / check_kernel_elf.py check 5
entry_pa = block + 0x200000 ; used_end = block + span ; esym = align_up(used_end, 8)
verify: block+0x4000000 <= 0x60000000 ; span <= 0x4000000 ; memcheck JSON partitions sum to 0x4000000
```

Sources: `boot/shim_main.c`, `boot/entry.S`, `boot/shim.ld`,
`tools/qemu_harness.sh`, `tools/memcheck.py`, `tools/mkbootimg_v0.py`,
`docs/boot-shim.md`, `research/openbsd80-abi.md`,
`research/bootloader-analysis.md`, `tests/fixtures/obsd-qemu-boot.log`,
`tests/fixtures/taimen-qemu-boot.log`,
`tests/run_qemu_regression.sh`, `tests/run_taimenrd_boot.sh`.
