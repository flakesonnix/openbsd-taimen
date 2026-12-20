# C.10 Task G — shim memory/DTB audit + negative-test coverage (Task A12)

Read-only audit. Artifacts of this task: this file and
`tests/test_shim_negative.py` (new, 28 tests). No shim/tool code changed.

**Disk state (verified at audit time):** HEAD `2f6a375` (C.9 TLMM), worktree
clean for the audited files. `boot/shim_main.c` is 529 lines.
**Agent-21 DTB-copy is NOT on disk:** no `scratch`/`dtb_copy` string in
`boot/shim_main.c`/`boot/entry.S`; the shim patches `/chosen/bootargs`
**in place** in the ABL DTB (`boot/shim_main.c:300-313`) and jumps with
`x2 = dtb_pa` unchanged (`:514,520`). This matches the known-gap list in
`docs/boot-shim.md:71,121,248` (spec item 1 "save DTB to scratch" still
unimplemented), not a landed copy. `research/c10-effective-dtb.md` was
present (untracked, parallel agent) and was used: it is **BASE-only**
(re-extracted base DTB, §4/§8) and explicitly does not re-merge DTBO, so
the runtime merged `/reserved-memory` numbers below are from
`research/taimen-dtb.md` §7a, cross-confirmed by `research/c10-dtbo12.md`
(§187-217: merged = 20 children, same values). Base values in
`c10-effective-dtb.md` §4 are row-identical to `taimen-dtb.md` §3.

Method: line-by-line read of `boot/shim_main.c`, `boot/entry.S`,
`boot/shim.ld`, `boot/Makefile`, `docs/boot-shim.md`,
`tools/mkbootimg_v0.py`, `tools/bootimg_info.py`, `tools/memcheck.py`,
`tools/fdt_check.py`, `tools/check_kernel_elf.py`, plus prior audits
`research/shim-ramdisk-layout.md` (R1–R5) and `research/openbsd80-abi.md`
(§4 steal/UVM steps, §7-P2). Tests: host python only (repo shell has no
bare `python3`; run via `nix shell nixpkgs#python3`). **The AArch64 shim
was not compiled or executed in this task** — coverage limits are stated
in §8, not papered over.

## 1. Bootimg v0 generation (builder) — `tools/mkbootimg_v0.py`

| aspect | verdict | evidence |
|---|---|---|
| Header format | PASS | 1632 B v0 header packed `<8s10I` at `:367-377`, `unused0/header_version=0` slot at `:375`; name @48 (≤16 B, `:351-353`), cmdline @64 spilling at 512 into extra @608 (`:378-384`), `id` @576 (`:385`) — matches parser `tools/bootimg_info.py:139-143` |
| Defaults clone stock | PASS | page 4096, kernel `0x8000`, ramdisk `0x1000000`, second 0, tags `0x100`, `os_version 0x1600014a` (`:81-91`), stored verbatim base-relative (ABL adds DRAM base = hypothesis, `docs/boot-shim.md:28`) |
| `id` hash | PASS | SHA-1 over final stored kernel (post-compression+appended DTB, `:324`) ‖ ramdisk ‖ second, each with LE32 length (`:163-175,361`) — AOSP semantics |
| Field ranges | PASS (host) | blob sizes ≤ u32 (`:327-328`), addresses u32 after base add (`:335-343`), cmdline <1536 B (`:346-350`), name ≤16 B (`:352-353`) all raise `ValueError` |
| Compression | PASS | `none`/`gzip` (mtime=0 deterministic, `:206`)/`lz4` (clear `ImportError` if module absent, `:208-216`) |
| `append_dtb` | BY DESIGN, no validation | appended verbatim (`:20-21,323-324`); garbage/truncated DTB builds fine and is only rejected downstream by `fdt_check`/the shim — pinned by `TestBuilderDtbNotValidated` |
| Load-address overlap | GAP (builder) | no check that kernel/ramdisk/second load ranges are disjoint as ABL will place them; the naive stock map overlaps (§4) and the builder will happily emit it |
| Page-size divergence | GAP (minor) | builder accepts any power of two >0 (`:332-333`), parser requires ≥1024 (`bootimg_info.py:136-137`): `page_size=512` builds but does not parse (pinned in tests). No upper bound either: `align_up` is Python bigint (no wrap, `:100-105`) but page-layout zero-fill (`:389-393`) with e.g. a 2³¹ page attempts a giant host allocation — host-tool DoS only, not a target bug |
| `pad_to` | OK | must be ≥ image size (`:396-405`); `0/None` = no pad (documented `:249-251`) |

## 2. FDT validation/walk in the shim (`boot/shim_main.c:149-313`)

Header: magic (`:153`), `40 ≤ totalsize ≤ 16 MiB` (`:156-161`),
version 16/17 (`:162-164`), `off_dt_struct` 4-aligned, ≥ header size,
`< totalsize` (`:167-170`), `off_strings ≤ totalsize` (`:171`), and for
v17 `size_dt_struct/size_dt_strings` fit via subtraction-before-add
(`:176-180`); `struct_end_rel/strings_end_rel` sums are then provably
≤ totalsize (`:185-186`, see §7). The walk is fully bounded by
`struct_end_rel`: token truncation (`:197`), unterminated node name
(`:204-208`) + padding overrun (`:209-211`), PROP header/value/nameoff/
name bounds (`:231-244`), PROP padding (`:263-265`). Every token arm
advances `pos` by ≥4, so no infinite loop on crafted input; missing
`FDT_END` dies as truncated block. `str_eq` is only called after a
NUL-within-bounds is proven (`:207`, `:243`), so it cannot read past
the block.

Divergences / soft spots (trusted-ABL-input caveats, not reachable
corruption with a well-formed ABL DTB):

- **Only `/chosen` is interpreted** (`depth==1 && "chosen"`, `:213`;
  props `:245-262`). `/memory` and `/reserved-memory` are never parsed
  (see §4 — the load-bearing gap), and `off_mem_rsvmap` (+16) is never
  read at all.
- **Unclosed tree accepted:** `FDT_END` jumps out regardless of `depth`
  (`:270-271`); `fdt_check.py` rejects unclosed nodes and multiple
  roots (`tools/fdt_check.py:95-98,129-131`), the shim does not (a
  second depth-1 `chosen` node would re-enter `in_chosen`). ABL DTBs
  are well-formed; flagged as oracle divergence for tests (§8).
- **`dtb_pa` alignment is commented, not asserted:** "only dtb_pa
  alignment matters" (`:158-159`) but there is no `(dtb_pa & …)` check;
  byte-wise volatile reads (`:18-34`) tolerate unaligned input for the
  shim itself. The kernel consumer may care — unverified here.
- **Readable-length is trusts:** header fields at `dtb+0..+36` are read
  before any length proof beyond `totalsize ≥ 40` (`:153-175`); the
  shim cannot know actual RAM extent — ABL must hand it a valid PA.
  (`fdt_check` analog: `totalsize ≤ file size`, `fdt_check.py:57-58`.)
- v16 fallback derives both block sizes from totalsize−off (`:182-183`)
  without block-order checks; stock is v17.

Bootargs patch is in-place and length-gated (`:300-313`): replaces with
`"bsd\0…"` only if the old prop is ≥4 B, else warns and keeps the
original (Android cmdline would then be misparsed kernel-side, but the
shim does not die). No DTB copy exists to patch instead (§0/F2).

## 3. ELF loading & overlap checks (`boot/shim_main.c:315-483`)

Two passes: pass 1 validates **all** PT_LOADs before any copy (`:357`),
pass 2 copies (`:459-483`). Present and correct:

- ELF64-LE class/data (`:325-330`), header fits ramdisk (`:323`),
  `e_entry ≠ 0` (`:335`), `1 ≤ phnum ≤ 256` (`:337`), `phentsize ≥ 56`
  (`:339`), phdr table fits ramdisk by division (`:341-343`, §7).
- Per segment: `filesz ≤ memsz` (`:371`), zero-`memsz` skipped only
  after that check (`:373`), source fits ramdisk by ordered subtraction
  (`:375-377`), `p_paddr ≠ 0` (`:378`), **destination wrap die**
  `p_memsz > ~0ul − dest0` (`:381-382`), dest-vs-DTB die (`:386-387`),
  dest-vs-own-source / dest-vs-later-source logic (`:390-411`, with the
  `jsrc1 > jsrc0` wrap guard at `:404`).
- Post-pass asserts: VA entry mask `== 0x200000` and span ≤ 64 MiB
  (`:425-431`, the former A4-P1 latent gap — now present on disk),
  entry inside some PT_LOAD (`:433-450`), ≥1 load (`:421`).
  `esym = align_up(esym_max, 8)` (`:452`).

Gaps (all latent for real OpenBSD ELFs, relevant for crafted/device inputs):

- **No dest-vs-dest overlap check.** Pass 1 never compares PT_LOAD
  destinations against each other (only 3 `ranges_overlap` call sites
  exist: DTB, own/later source). Overlapping destinations copy in
  phdr order in pass 2, later overwriting earlier. Real kernels are
  disjoint; `tools/memcheck.py` would catch this class but the shim
  does not run it. Pinned statically in tests (call count == 4 incl.
  definition).
- **Pass 2 trusts pass 1 + source immutability.** Pass 2 re-reads phdrs
  from the ramdisk source (`:460-470`) with no re-validation. For
  VA-tagged payloads destinations are proven disjoint from all sources
  (block after `initrd_end`, `research/shim-ramdisk-layout.md` R1), so
  this is safe; for the physical QEMU path an early destination
  covering the phdr area could corrupt later re-reads (R2 there).
- **No shim-self / RAM-top / reserved check on destinations** (§4).
  Mixed-tag ELFs (VA entry, one verbatim-PA segment) translate per
  segment (`load_dst`, `:120-126`) but block mode is decided from
  `e_entry` alone (`:349`); `p_vaddr`, `e_type`, `e_machine`, `p_align`
  are never read — the shim accepts ELF variants `check_kernel_elf.py`
  would flag (it requires `p_paddr==p_vaddr`, check 3, and exact entry).
- `entry_ok` compares VA `p_paddr` ranges, which is the right ABI
  comparison for OpenBSD images; it does not itself verify the masked
  entry for physical payloads (no alignment assert there — F4).

## 4. VA block placement vs `/memory` + `/reserved-memory` (main ABL risk)

The shim places the VA block blind:

```c
hi_end     = max(initrd_end, dtb_end);                     // :350-351
block_base = align_up(hi_end + 0x100000, 0x200000);        // :352
dst        = block_base + (p_paddr & 0x7fffffffff);        // :124
```

It parses **only** `/chosen` (`:213,245`): no `/memory` range, no
`/reserved-memory` `no-map` range, no RAM-top, no shim-image/stack
extent is ever consulted (static pin in tests). The kernel, meanwhile,
subtracts `no-map` first-`reg` ranges, then removes and **re-adds the
whole 64 MiB block** to UVM (`research/openbsd80-abi.md` §4 steps 3–4):
carveout pages inside `[block, block+64MiB)` are handed out anyway.
Quantification with the merged runtime map (`taimen-dtb.md` §7a; base
confirmed by `c10-effective-dtb.md` §4, merge confirmed by
`c10-dtbo12.md` §187-217). ABL PAs are still **[UNKNOWN]** (probe-gated,
`taimen-dtb.md` §9.1), so this uses the naive map (DRAM `0x80000000` +
header-relative addrs, `research/shim-ramdisk-layout.md` §4):

| quantity (naive ABL map) | stock `bsd.rd` | TAIMENRD placeholder* |
|---|---|---|
| ramdisk dest → `rd_end` | `[0x81000000, 0x822ef000)` | `[0x81000000, 0x82480000)` |
| `block_base` (shim formula) | `0x82400000` | `0x82600000` |
| used end (`block+span`) | `0x83abf500` (span `0x16bf500`) | `≈0x83ad0000` (span `≈0x14d0000`) |
| first fixed carveout at/above block | `removed_regions [0x85800000, 0x88f00000)` `no-map` | same |
| shim **writes** vs carveout | clear by `0x1d40b00` (29.25 MiB) | clear by `0x1d30000` (29.19 MiB) |
| `[block, block+64MiB)` vs carveout | **overlaps tail by `0xc00000` (12 MiB)**: block64 end `0x86400000` | **overlaps by `0xe00000` (14 MiB)**: end `0x86600000` |
| used-span hits carveout if | `block ≥ 0x84200000` ⇔ `hi_end ∈ (0x83f00000, 0x84100000]`, i.e. `hi_end` relocated **+>0x1c11000 (28.07 MiB)** above naive `rd_end` | `block ≥ 0x84400000` ⇔ `hi_end ∈ (0x84100000, 0x84300000]`, ≈ **+>0x1c80000 (28.5 MiB)** |

\* placeholder sizes from `research/shim-ramdisk-layout.md` §0/§2 (marked ≈ there too).

Merged fixed `no-map` map for reference (addr..end, all ≥ `0x85800000`,
pairwise disjoint — recomputed): removed `0x85800000..0x88f00000`,
spss `0x8ab00000..0x8b200000`, pil_adsp `0x8b200000..0x8cd00000`,
modem `0x8cc00000..0x94400000` (DTBO-grown), pil_video
`0x94400000..0x94900000`, pil_mba `0x94900000..0x94b00000`, pil_slpi
`0x94b00000..0x95a00000`, pil_ipa_gpu `0x95a00000..0x95b00000`,
ramoops_meta `0xaffff000..0xb0000000`, bootloader_log
`0xaffffc000..0xafffff000`, ramoops `0xb0000000..0xb0200000`,
alt_ramoops `0xb0e00000..0xb1000000`. Non-`no-map` fixed regions
(easel `0x96000000/0x4000000`, splash `0x9d600000/0x2400000` disabled,
crash_fb `0xb0200000/0xc00000`) are not subtracted by the kernel's
`no-map`-only step, and the five `shared-dma-pool` allocators have no
fixed `reg` — neither is quantifiable as a block collision, and both
are equally invisible to the shim. `/memory` shipped is `0x0/0x0`
(`c10-effective-dtb.md` §4); runtime value **[UNKNOWN]**.

**Verdict.** QEMU: PASS by fixture arithmetic (block64 end `0x4d400000`,
300 MiB slack to RAM top, no reserved conflicts — `shim-ramdisk-layout.md`
§2). ABL naive map: shim **writes** miss the carveout by ~29 MiB, but the
64 MiB block the kernel re-adds **already overlaps `removed_regions` by
12 MiB** — the kernel will hand removed (TZ/firmware) RAM to UVM. And
because placement is unvalidated, an ABL ramdisk/DTB placement only
~28 MiB higher than naive flips the used span itself into the carveout,
where the shim would write the kernel image over it before the kernel
starts. This is the one load-bearing device risk (prior P2/R4, stands).

## 5. esym / entry alignment asserts

Present: `e_entry ≠ 0` (`:335`), VA `(entry & 0x7fffffffff) == 0x200000`
(`:426`), span ≤ 64 MiB (`:428-430`), entry-in-PT_LOAD (`:443-449`),
`esym` 8-aligned by rounding (`:452`). `check_kernel_elf.py` is stricter
(exact `0xffffff8000200000`, `:36,198-199`) — the shim accepts any
`>>48≠0` tag masking to `0x200000`; harmless for real 8.0 kernels, noted
as a divergence. Gaps: no entry-alignment assert on the physical path;
`align_up(esym_max,8)` rounding (vs asserting) means a future kernel
with `_end ≢ 0 (mod 8)` gets `xesym = _end+1..7`, breaking the
`xesym == &end` no-symtab path the current kernels rely on
(`openbsd80-abi.md` #10/P5; both measured ends are 8-aligned today).

## 6. Cache / DAIF / EL handling

Cache: per-segment `dc civac` over `[dst, dst+memsz)` after copy+BSS
zero (`:478-481`), DTB cleaned after loads (`:484` — safe order because
pass 1 already proved dests disjoint from the DTB), then
`dsb sy / ic ialluis / dsb sy / isb` (`:485-488`). `clean_dcache` derives
line size from `CTR_EL0` with clamping (`:101-107`). This is complete
for the data the shim writes.

Entry state: `boot/entry.S:18-33` saves `x0`, installs `stack_top`
(16 B-aligned by `boot/shim.ld:54-57`; the ABL +64 B image shift keeps
alignment, `boot/Makefile:44-47`), nulls `x29/x30`, `bl shim_main`. It
**assumes** EL1/EL2, MMU off, DAIF masked (comment `:3-6`) but enforces
nothing. `shim_main` reads and prints `CurrentEL/SCTLR_EL1/DAIF` only
after loading (`:490-498`) — log-only, no die on unexpected values, no
`msr sctlr` anywhere. At the jump it masks DAIF (`msr daifset,#0xf`,
`:515`), zeroes `x29/x30` (EL2 `drop_to_el1` fix), `br` at entry EL
with `x0=esym, x1=0, x2=dtb_pa` (`:507-523`). Measured QEMU state
(`docs/boot-shim.md:112-115`: EL1, `SCTLR=0xc50838` M=0/C=0,
`DAIF=0x3c0`) matches the kernel contract, but on device an MMU-on or
unexpected-EL handoff would silently change what the shim's PA
dereferences mean. `die()` spins in `wfi` (`:69-78`).

## 7. Integer-overflow hunt (`totalsize`/initrd/phdr/offset math)

Verdict up front: **no reachable overflow with ABL-sane values.** Every
attacker-controlled u64 product/sum that matters is either explicitly
guarded or provably bounded by an earlier check. Remaining sites need
fields within a few MiB of 2⁶⁴, i.e. an already-broken FDT/PA — listed
for completeness, severity low. `unsigned long` is 64-bit AArch64.

SAFE (proved): block-end sums `off+size` ≤ totalsize (`:176-186`,
subtractions ordered after `off ≤ totalsize` checks `:169,171`);
walker `pos` invariant ≤ `struct_end_rel` (`:197,209-211,231,237,
263-265`; `len`/`nl` ≤ 16 MiB since `totalsize ≤ 16 MiB`);
`nameoff`/`pname` bounds (`:239-244`); `initrd_size = end−start` after
`end>start` (`:280,318`); phdr fit by division with `phentsize ≥ 56`
checked first (`:339-343`, `||` short-circuits the subtraction);
segment source `src1 = start+offset+filesz ≤ initrd_end` by the ordered
subtraction checks (`:375-385`); **dest wrap explicitly died** (`:381`);
span subtraction short-circuit (`:428-430`); `entry−pa` short-circuit
(`:443`); later-source wrap detected by `jsrc1 > jsrc0` (`:404`) with
pass-1-before-pass-2 as backstop (a wrapped later source dies at its own
`:375` iteration before any copy); `depth` ≤ ~2 M (each `BEGIN_NODE`
consumes ≥8 B of a ≤16 MiB block) ≪ INT_MAX; pass-2 `dst+filesz` ≤
validated `dest1` (`:479`, given phdr immutability, §3).

THEORETICAL (crafted-near-2⁶⁴ only): `align_up` has no guard
(`:35-36`) — callers at `:209/:263` are bounded-safe, but
`align_up(hi_end + 0x100000, 0x200000)` (`:352`), `load_dst`'s
`block_base + mask` (`:124`), `dtb_end = dtb_pa + totalsize` (`:321`),
`esym` rounding (`:452`), `entry_pa` (`:509`), and `clean_dcache`'s
`(end−aligned+line−1)` / `aligned+i*line` (`:110,112`) all wrap if fed
values near 2⁶⁴. `initrd_start/end` are u64 FDT values checked only for
`end>start, start≠0` (`:280`) — never against RAM top — so a corrupt
DTB *can* manufacture these, but the subsequent ELF dereferences at
such PAs fault long before the wrapped arithmetic produces a silent
bad copy on real hardware. Builder/host side: Python bigint cannot
wrap; the only hazard is the page-size allocation in §1.

## 8. Negative-test coverage — what `tests/test_shim_negative.py` proves (and doesn't)

28 tests, all passing; full suite 61 passed (33 pre-existing + 28 new)
via `nix shell nixpkgs#python3 -c python3 -m unittest discover -s tests`.
The shim is **not executed**; each task case uses the named host mirror
where one exists (defensive imports, `skipTest` if an API is absent),
plus static source-presence pins for the rest:

| task case | host mirror used | shim lines | honesty |
|---|---|---|---|
| truncate DTB mid-struct | `fdt_check.parse_fdt` raises: file<totalsize, 2-byte token, unterminated name, PROP overrun, no FDT_END (`TestFdtTruncatedMidStruct`) | `:197,207,231-238` | exact mirror (same bounds logic, independent implementation) |
| initrd range overflow `end<start` | `memcheck.normalize_regions` raises on `end<start`; fdt inverted-pair test *characterises* `fdt_check` not comparing cells (`TestInitrdRangeOverflow`) | `:280` | exact for `end<start`; divergence pinned for `end==start` (memcheck size-0 legal, shim dies) and len<8 props (fdt_check accepts 4-byte cell, shim dies) |
| ELF segment dest wrap | `check_kernel_elf` span FAIL on huge memsz (proxy); memcheck u64-end test *characterises* Python no-wrap; static pin on the explicit guard (`TestKernelElfEntryAndSpan`, `TestDestVsDtbOverlap`) | `:381-382` | proxy + static only — no host tool mirrors u64 wrap semantics |
| entry outside PT_LOAD | `check_kernel_elf` FAIL check 2 (exact-entry) on synthetic ELF; truncated-phdrcontrol (`TestKernelElfEntryAndSpan`) | `:443-449` | proxy: `check_file` has no entry-in-load test; static pin covers the real check's presence |
| overlapping dest vs DTB (copy) | `memcheck.check_overlaps` on dest∩DTB, adjacent-clean, QEMU block-clean (`TestDestVsDtbOverlap`) | `:386-387` | exact for the **original** DTB region; there is no DTB copy on disk to overlap (F2) |
| static guard presence | regex pins for FDT/ELF/overlap/entry/cache guards + gap pins (no `/memory` parse, no DTB copy, no dest-dest call, `ranges_overlap` count) (`TestShimStaticGuards`) | throughout | presence ≠ execution/order; pins fail loudly if guards move |
| bootimg builder DTB | builder accepts garbage/truncated `append_dtb`, parser accepts image, `fdt_check` rejects blob; page-512 divergence (`TestBuilderDtbNotValidated`) | builder `:323-324` | pins the documented deferral of DTB validation |

Controls included (valid FDT parses, valid synthetic ELF passes
`check_file` with 0 FAIL) so the negative cases cannot pass vacuously.

## 9. Findings (severity order)

- **F1 (load-bearing, §4):** VA block placement is blind to
  `/memory`, `no-map` carveouts, RAM top, and the shim itself. Naive ABL
  map: kernel writes clear `removed_regions` by ~29 MiB, but the 64 MiB
  block overlaps it by 12 MiB and the kernel re-adds it to UVM; a
  ~28 MiB upward ABL placement shift puts the kernel image itself in
  the carveout. Fix direction: parse `/memory` + first-`reg` `no-map`
  ranges in the shim and require `[block, block+64MiB)` ⊂ RAM, disjoint
  from carveouts/shim/DTB/source before copying (prior P2).
- **F2:** No DTB copy-to-scratch on disk (agent-21 absent); bootargs is
  patched in place in ABL's DTB and `x2` is the original PA. Destination
  overlap with the DTB therefore dies instead of being handled by
  relocation — correct-but-fatal if ABL ever places the DTB inside a
  future load span. Spec gap already tracked in `docs/boot-shim.md`.
- **F3:** No dest-vs-dest overlap check in pass 1 (§3); a crafted ELF
  with overlapping PT_LOADs loads silently in phdr order.
- **F4:** Entry EL/SCTLR/DAIF are logged, not enforced (§6); `dtb_pa`
  alignment is commented, not asserted (§2); shim accepts unclosed FDT
  trees that `fdt_check` rejects. All trust-the-bootloader items.
- **F5 (positive):** FDT walk, phdr-fit division, source-fit ordered
  subtractions, explicit dest-wrap die, dest-vs-DTB/source/later-source
  dies, validate-all-before-copy, entry/span asserts, and the
  cache/barrier sequence are all present and correctly bounded (§2, §3,
  §6, §7). No reachable integer overflow found (§7). Host tools diverge
  from the shim exactly where noted (u64 wrap, size-0 ranges, inverted
  initrd cells, 4-byte initrd props, exact-entry strictness) — the new
  tests pin those divergences instead of hiding them.

Sources: `boot/shim_main.c`, `boot/entry.S`, `boot/shim.ld`,
`boot/Makefile`, `docs/boot-shim.md`, `tools/mkbootimg_v0.py`,
`tools/bootimg_info.py`, `tools/memcheck.py`, `tools/fdt_check.py`,
`tools/check_kernel_elf.py`, `research/taimen-dtb.md`,
`research/c10-effective-dtb.md`, `research/c10-dtbo12.md`,
`research/shim-ramdisk-layout.md`, `research/openbsd80-abi.md`,
`tests/test_shim_negative.py`.
