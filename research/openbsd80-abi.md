# OpenBSD 8.0 arm64 ABI / memory layout vs boot shim — verification (Task A4, Phase C.5)

Scope: verify the current shim (`boot/shim_main.c`, `boot/entry.S`, spec
`docs/boot-shim.md`) against the **real OpenBSD 8.0 arm64** kernel entry
ABI, using the shipped binaries (not a synthetic ELF). Read-only audit;
this file is the only artifact. Lead patches are listed in §7, none applied.

## 0. Method / artifacts

| Artifact | Source | SHA-256 / note |
|---|---|---|
| `bsd.rd` (RAMDISK) | CDN `pub/OpenBSD/8.0/arm64/bsd.rd`, identical to `mireo:~/taimen-c3/bsd.rd` | `c22318df…efc` (match CDN `SHA256`), 19,851,545 B |
| `bsd` (GENERIC, non-rd) | CDN `pub/OpenBSD/8.0/arm64/bsd` | `361bc392…c06` (match CDN `SHA256`), 21,715,873 B |
| `bsd.mp` header only | CDN range-read first 1 MiB | 21,723,348 B total; same layout (see §1) |
| 8.0 kernel sources | CDN `pub/OpenBSD/8.0/sys.tar.gz` (extracted subset to `/tmp/opencode/a4/sys80/`) | `964b1aed…aaf` (match CDN `SHA256`); file revs cited inline |
| ELF facts | `readelf -h/-l/-S/-s` on both binaries in `/tmp/opencode/a4/` | tables in §1 |
| GENERIC-through-shim run | mireo QEMU `virt`/cortex-a57, C.4 harness (`tools/qemu_harness.sh boot/shim.elf /tmp/virt2.dtb <GENERIC>`, 25 s timeout) | full log on mireo `/tmp/a4-generic-boot.log`; excerpt §6 |

GENERIC conf cross-checked raw via cvsweb checkout
(`sys/arch/arm64/conf/GENERIC?rev=1.318`, the 8.0_BASE trunk rev; the
release tarball carries the same file, `GENERIC,v 1.318 2026/09/06`).

## 1. ELF header + program headers (real 8.0 binaries)

Both kernels: ELF64 LE `EXEC`, AArch64, `e_phoff=64`, `e_phentsize=56`,
`e_phnum=4`, `e_shnum=13`, **entry `0xffffff8000200000`**, and
**`p_vaddr == p_paddr` on every segment** (VA-tagged). Shim-relevant
consequence: a loader must translate `p_paddr` by masking the tag off
(efiboot `LOADADDR`, §3), never use `p_paddr` as a PA verbatim for these.

`bsd.rd` (RAMDISK):

| # | Type | p_offset | VA == PA | p_filesz | p_memsz | Fl | Align | Sections |
|---|---|---|---|---|---|---|---|---|
| 0 | `PT_LOAD` | `0x10000` | `0xffffff8000200000` (mask `0x200000`) | `0x4001a8` | `0x4001a8` | R-E | `0x10000` | `.text` (`0x200000`, `0x331938`), `.cptext` (`0x600000`, `0x1a8`) |
| 1 | `PT_LOAD` | `0x420000` | `0xffffff8000800000` (mask `0x800000`) | `0x14f400` | `0x14f400` | R | `0x10000` | `.rodata` (`0x800000`, `0x14cbe6`), `.openbsd.randomdata` (`0x94d000`, `0x2400`) |
| 2 | `PT_LOAD` | `0x570000` | `0xffffff8000a00000` (mask `0xa00000`) | `0xc20498` | `0xcbf500` | RW | `0x10000` | `.data` (`0xa00000`, `0xc20498`), `.bss` (`0x1621000`, `0x9e500`) |
| 3 | `PT_OPENBSD_RANDOMIZE` (`0x65a3dbe6`) | `0x56d000` | `0xffffff800094d000` (mask `0x94d000`) | `0x2400` | `0x2400` | RW | `0x4` | `.openbsd.randomdata` (tail of LOAD1) |

GENERIC `bsd` (differences only):

| # | p_offset | mask | p_filesz | p_memsz | Notes |
|---|---|---|---|---|---|
| 0 | `0x10000` | `0x200000` | `0xe0032c` | same | `.text` `0xc58030` + `.cptext` at `0x1000000` (`0x32c`), end `0x100032c` |
| 1 | `0xe20000` | `0x1200000` | `0x2e9408` | same | `.rodata` `0x2de880` + randomdata `0x14df000`/`0xa408`, end `0x14e9408` |
| 2 | `0x1110000` | `0x1600000` | `0x4f540` | `0x1226a8` | BSS `0xd3168`; `.bss` at `0x1650000`, size `0xd26a8` |
| 3 | `0x10ff000` | `0x14df000` | `0xa408` | same | align `0x8`; 4,037 `__retguard_*` symbols in section |

`bsd.mp`: identical shape, LOAD2 `filesz 0x51000 / memsz 0x126590`,
span-from-block `0x1726590` — also fits (below).

Alignment gaps (masked VA offsets, i.e. offsets inside the 64 MiB block):

- **First-segment rule:** first LOAD / entry sits at block offset
  **`0x200000`**, not `0`. The first 2 MiB of the block
  (`KERNBASE … KERNEL_BASE_VIRT`) is a hole: `locore0.S:199-200` — "The
  first 2MB of this 64MB block is unused and not mapped" (TTBR1).
- `bsd.rd`: text→rodata gap `0x6001a8..0x800000` (`0x1ffe58` B);
  rodata→data gap `0x94f400..0xa00000` (`0xb0c00` B).
- GENERIC: text→rodata `0x100032c..0x1200000` (`0x1ffcd4` B);
  rodata→data `0x14e9408..0x1600000` (`0x116bf8` B).
- File offsets are **not** congruent to VA offsets (e.g. LOAD0 file
  `0x10000` vs mask `0x200000`); a loader must use `p_offset` per segment
  independently — the shim does (`boot/shim_main.c:367,384-385,467-468`).

Span vs the 64 MiB block (`locore0.S:188-191,199`; `initarm` §4):

| Kernel | Last end (mask) | Span from block base | Span from first LOAD | Headroom to 64 MiB | `_end`/`end` symbol |
|---|---|---|---|---|---|
| `bsd.rd` | `0x16bf500` | `0x16bf500` = 23,852,288 B (22.75 MiB) | `0x14bf500` | `0x2940b00` (41.25 MiB) | `0xffffff80016bf500` |
| GENERIC | `0x17226a8` | `0x17226a8` = 24,258,216 B (23.13 MiB) | `0x15226a8` | `0x28dd958` (40.87 MiB) | `0xffffff80017226a8` |
| `bsd.mp` | `0x1726590` | 24,274,320 B | — | ~40.8 MiB | — |

BSS (`p_memsz − p_filesz`, LOAD2 only): `bsd.rd` `0x9f068` (651,368 B,
incl. the `0x1620498..0x1621000` pad after `.data` up to `__bss_start`);
GENERIC `0xd3168` (864,616 B). Note the pad gap is *inside* memsz but
*before* `__bss_start`, so only a loader-side BZERO (or efiboot) zeroes
it — the kernel's own loop (`locore0.S:137-143`, `__bss_start.._end`)
does not cover it. Shim BZERO parity matters here (§5).

`PT_OPENBSD_RANDOMIZE` (`sys/sys/exec_elf.h:480`, value `0x65a3dbe6` in
both binaries, readelf type `OPENBSD_RANDOM`): exactly the tail of LOAD1
(`.openbsd.randomdata`), **file bytes are all zero** in both kernels
(verified: 9,216/9,216 and 41,992/41,992 zero bytes). These are the
per-function retguard cookies (`__retguard_*`, 8 B each; GENERIC
`__retguard_start…end` span `0xa408`). efiboot overwrites them (§3);
the shim leaves the file zeros (§5).

## 2. Kernel base constants + locore block contract

- `sys/arch/arm64/conf/GENERIC:31-32` (8.0, and `RAMDISK:29-30` identical):
  `KERNEL_BASE_PHYS="0x00200000"`, `KERNEL_BASE_VIRT="0xffffff8000200000"`.
- `sys/arch/arm64/include/param.h:54`: `KERNBASE 0xffffff8000000000`.
  So `KERNEL_BASE_VIRT = KERNBASE + 0x200000`, matching
  `KERNEL_BASE_PHYS` as the mask offset of §1.
- `locore0.S:50-56` entry assumptions: MMU on-identity or off, D-cache
  off, I-cache either, **loaded at a 2 MiB-aligned address**.
- `locore.S:get_virt_delta` (`173-187`): recovers load PA as
  `adr virt_map … and x28, x28, #~0x001fffff` — i.e. PA of `_start`
  **truncated down to a 2 MiB boundary is the block base**. The kernel
  therefore *derives* the block from the entry PA; a loader must place
  entry at `block_base + 0x200000` exactly (§7-P1: shim assumes, does
  not assert, this equality).
- `locore0.S:184-204,213-287` `create_pagetables`: TTBR0 identity-maps
  the contiguous **64 MiB block** (31×2 MiB L2 entries from `x28`), TTBR1
  maps the same block at kernel VA starting `KERNBASE+0x200000`. Anything
  of the kernel outside `[block, block+64MiB)` is unmapped early → crash.
- `locore0.S:137-143`: zeroes `__bss_start.._end` after MMU on (after
  page-table creation, which separately cleans the pagetable area in
  `.data`, `225-231`). Kernel re-zeroes BSS; loader BZERO is still the
  efiboot contract and covers the §1 pad gap.
- `locore0.S:62-65,145-169`: saves `x0,x1,x2`; `drop_to_el1`
  (`locore.S:44-53`+) handles EL2→EL1 (HCR setup) or no-ops at EL1;
  args repacked into `arm64_bootparams{modulep,kern_l1pt,kern_delta,
  kern_stack, x0arg, x1arg, fdt}` → `initarm(abp)` → `main`. EL1 entry
  is the tested path; EL2 entry is supported by the kernel (untested
  through the shim — `docs/boot-shim.md:118`).

## 3. efiboot reference loader (what "correct" looks like upstream)

- Block allocation: `efiboot.c:752-760` `machdep()` allocates a
  **64 MiB, 2 MiB-aligned** block (`efi_memprobe_find(64MiB, 0x200000,
  EfiLoaderCode)`), `efi_loadaddr = addr`.
- Destination: `include/loadfile_machdep.h:41-42`
  `LOADADDR(a) = ((((a)+offset) & 0x7fffffffff) + efi_loadaddr)` with
  `offset = marks[MARK_START] = 0` (`stand/boot/boot.c:127`). I.e.
  `dst = block_base + (p_paddr & 0x7fffffffff)` — the shim's formula
  verbatim (§5).
- Load flags: `boot.c:128` `loadfile(..., LOAD_ALL)` =
  TEXT|DATA|BSS|SYM|HDR|RANDOM (`lib/libsa/loadfile.h:47-55`;
  `LOAD_KERNEL`/`COUNT_KERNEL` in `loadfile_machdep.h:36-37` are the
  counting variants of the same set).
- Per segment (`lib/libsa/loadfile_elf.c`): skip non-`PT_LOAD` and
  `PT_LOAD` with `(PF_R|PF_W|PF_X)==0` (`118-120`); `READ` filesz to
  `LOADADDR(p_paddr)` (`147-152`); track `minp/maxp` over filesz then
  `+ (memsz−filesz)` (`157-178`); `BZERO(p_paddr+filesz, memsz−filesz)`
  if BSS (`168-173`).
- `PT_OPENBSD_RANDOMIZE` (`100-116`): if `LOAD_RANDOM`, fill
  `LOADADDR(p_paddr)` for `p_filesz` with `rc4_getbytes()`; record
  `MARK_RANDOM/ERANDOM`. Seed: `boot.c:110-121` — `/boot.random`
  (`loadrandom(BOOTRANDOM)`) XOR `mdrandom` XOR `fwrandom` (EFI RNG
  protocol, `efiboot/efirng.c:fwrandom`), `rc4_keysetup` + `rc4_skip 1536`.
  Fill happens in phdr order, i.e. **after** LOAD1 copied the zero file
  bytes — overwrite wins.
- `MARK_END` (`185-190,285-290`): `elfp = maxp = roundup(maxp, 8)`;
  `+ sizeof(Elf_Ehdr)` (64) if `LOAD_HDR`; `+ roundup(shdrs)` +
  SYMTAB/STRTAB/`.debug_line`/CTF sections if `LOAD_SYM` (`189-271`);
  copied Ehdr (frobbed `e_shoff=64, e_phoff=0`, `277-283`) sits **at**
  `elfp` (= `roundup(_end,8)`). `MARK_END = LOADADDR(maxp_after_blob)`.
- Entry: `efiboot/exec.c:119-124` — flush D-cache
  `MARK_ENTRY..MARK_END`, inval I-cache, flush FDT, jump
  `entry((void*)MARK_END, 0, fdt)`. So contract: **`x0=esym(MARK_END),
  x1=0, x2=FDT`**, same EL (kernel drops EL2 itself).

Kernel consumption of `esym`:

- `locore0.S:89-94`: stores `x0 + (PA−VA)` into the `esym` variable
  (VA `0xffffff8001605000` in `bsd.rd` .data).
- `machdep.c:856-862`: `memstart = KERNBASE+kvo` (= block base PA),
  `memend = memstart+64MiB`; `pmap_bootstrap(kvo, kern_l1pt, kernbase,
  esym, memstart, memend)`. `pmap.c:1294-1297` removes
  `[block_base, esym_PA)` from the steal-avail pool (so stolen page
  tables/FDT copy never overwrite kernel image **or appended blob**).
- `ddb/db_sym.c:58-81` `ddb_init()`: on arm64 `xssym = &end`;
  `if (xesym != NULL && xesym != xssym) db_elf_sym_init(...)` expecting
  the ELF header **at `&end`** (`db_elf.c:78-100` format comment + magic
  check); else prints `[ no symbol table formats found ]` and continues.
  `/dev/ksyms` likewise invalid without the blob.

## 4. `initarm()` specifics for 8.0 (`arm64/machdep.c`, sys.tar.gz revs)

- FDT gate: `864-872` maps FDT header from `config` (x2 arg), panics
  `initarm: no FDT` if magic/size bad; `881-882` panics on corrupt FDT.
  The FDT PA may be anywhere in RAM (mapped via `pmap_kenter_cache`) —
  but see steal-pool note in §5.
- `/chosen` props (`884-946`): `bootargs` → `collect_kernel_args`;
  `openbsd,boothowto/bootduid/bootmac/sr-boot*/dma-constraint`;
  `openbsd,uefi-mmap-{start,size,desc-size,desc-ver}` +
  `openbsd,uefi-system-table` (all optional, length-checked).
- Bootargs parse (`1126-1180`): `strlcpy` into 256 B `bootargs[]`;
  `process_kernel_args` **skips the first token** (kernel path) to the
  first space, NUL-terminates it, skips spaces, `boot_args = rest`,
  prints it, then scans for `-` and maps `a/c/d/s` →
  `RB_ASKNAME/RB_CONFIG/RB_KDB/RB_SINGLE` (unknown letters print
  `unknown option`). A bare `"bsd"` (no dash) → empty `boot_args`, no
  flags, scan hits NUL and returns (`1156-1158`). This is exactly the
  shim's patched value (§5).
- FDT relocation (`963-977`): copies FDT to `pmap_steal_avail` RAM
  (steal pool = block remainder after `pmap_bootstrap` removed the
  kernel image, §3) and re-`fdt_init`s the copy. **If the original FDT
  sat inside the block but beyond `esym`, the steal could overwrite it
  before/without the copy completing** — hence the shim rule "FDT
  outside block" is load-bearing, not cosmetic.
- Memory map (`1026-1108`), the `/memory` fallback the shim relies on:
  1. If `mmap != NULL && mmap_desc_ver == EFI_MEMORY_DESCRIPTOR_VERSION`
     (i.e. efiboot supplied `openbsd,uefi-mmap-*`): `memreg_add` only
     `EfiConventionalMemory|EfiBootServicesCode|EfiBootServicesData`
     ranges (`1042-1048`); comment `1030-1033` notes the 64 MiB block is
     `EfiLoaderData` so it is not double-added here.
  2. **Else**: `/memory` node required, else panic
     `initarm: no memory specified` (`1051-1063`); every `fdt_get_reg`
     range (multi-range supported) is added. *The shim sets no
     `openbsd,uefi-mmap-*` props, so this branch is the shim path —
     the FDT `/memory` must be present and correct (ABL's is; shim
     passes it verbatim).*
  3. Reserved subtraction (**both branches**, `1065-1079`): for each
     child of `/reserved-memory` carrying a **`no-map`** property,
     `memreg_remove(first reg only)`. Children without `no-map`, and
     extra `reg` entries beyond index 0, are *not* subtracted.
  4. Remove the initial 64 MiB block (`1081-1084`), `uvm_page_physload`
     the rest (`1086-1093`), then re-add the block (`1097-1100`).
     ⇒ If the shim's block overlapped a `no-map` carveout, step 4 would
     hand those pages to UVM anyway. Shim currently chooses the block
     without consulting `/memory` or `/reserved-memory` (§7-P2).

## 5. Shim-vs-ABI compliance checklist

Shim lines are `boot/shim_main.c` (current repo). Verdicts: **PASS** =
matches ABI/efiboot for both real 8.0 kernels; **GAP** = divergence,
functional impact noted; **LATENT** = correct for 8.0 binaries, breaks
silently if an invariant changes.

| # | ABI requirement | Shim behavior | Verdict |
|---|---|---|---|
| 1 | VA-mask dst: `block + (p_paddr & 0x7fffffffff)` (`loadfile_machdep.h:41`) | `load_dst()` `120-126`: `>>48!=0 → block_base + (p_paddr & 0x7fffffffff)`, else verbatim PA. Identical for `0xffffff80…` addrs; physical-payload path preserved for QEMU tests. | **PASS** |
| 2 | Entry at `block+0x200000`, 2 MiB-aligned block (`locore:50-56,187`) | `block_base = align_up(hi+0x100000, 0x200000)` (`352`); entry via same `load_dst` (`499-500`) → `block+0x200000` for both kernels. But masked-entry equality `==0x200000` never asserted (§7-P1). | **PASS** (LATENT assert gap) |
| 3 | Whole kernel inside one 64 MiB block (`locore:188-191`) | No span check anywhere (pass 1 `380-414`, `esym` `442`). Real spans 22.75/23.13 MiB from block base ⇒ ~41 MiB headroom, but a future >64 MiB image would silently run off the early maps. | **LATENT GAP** §7-P1 |
| 4 | FDT outside block (steal-pool safety, §4) | `block_base` after `max(initrd_end, dtb_end)` (`350-352`), plus per-segment dest-vs-DTB overlap die (`386-387`). Block starts strictly after DTB end regardless of holes/gaps. | **PASS** |
| 5 | Block disjoint from ramdisk source | VA case: block after `initrd_end` by construction. Physical case: pass-1 source-overlap logic (`390-411`) + conservative dies. Copy order safe (later-source check). | **PASS** |
| 6 | Block disjoint from shim itself / RAM top / `no-map` carveouts | No check: shim walks only `/chosen` (`213,245`), never `/memory`/`/reserved-memory`, never its own image/stack range. `block+64MiB` could exceed RAM (`pmap_setup_avail` steals blindly, §4) or cover a carveout (re-added to UVM, §4 step 4). ABL PAs on taimen still unknown (`docs/boot-shim.md:52-57`). | **GAP (device-unknown)** §7-P2 |
| 7 | BSS zero `memsz−filesz` (efiboot `BZERO`, `loadfile_elf.c:168`) | Pass 2 `469-471` memset after memcpy. Covers the §1 pad gap before `__bss_start` that kernel re-zero (`locore:137`) misses. Kernel re-zero is then idempotent. | **PASS** |
| 8 | Inter-segment gaps / 2 MiB hole not zeroed (efiboot parity) | Shim copies only `[dst, dst+memsz)` per LOAD. Gaps keep stale RAM; kernel never executes there. Same as efiboot. | **PASS** |
| 9 | `PT_OPENBSD_RANDOMIZE` filled with RNG bytes (`loadfile_elf.c:100-109`) | Skipped as non-LOAD in both passes (`365,456`); bytes arrive via LOAD1 copy = **all-zero file bytes** (verified §1) ⇒ every retguard cookie `0`, predictable. Prologue/epilogue read the same stored cookie ⇒ functions work; ROP/retguard mitigation void for shim-loaded kernels. Also no loader entropy ⇒ kernel prints `warning: no entropy supplied by boot loader` (GENERIC run, §6). | **GAP (security only, boots fine)** §7-P3 |
| 10 | `esym` = `MARK_END` (efiboot: roundup8(max) +64 Ehdr + symtab blob) | `esym = align_up(max_dest_end, 8)` (`443`), **no blob copied**. For both kernels `max_dest_end == _end` exactly and already 8-aligned (`0xf500`/`0x6a8` ≡ 0 mod 8), so `xesym == &end` ⇒ DDB cleanly takes the no-symbols path (`db_sym.c:75` requires `!=` to parse) — confirmed empirically: `[ no symbol table formats found ]`, `/dev/ksyms: Symbol table not valid.` (§6). `+64` alone (without copying the Ehdr+blob at `_end`) would be *wrong*: it would move `xesym` past `&end` and make DDB parse garbage at `&end`. `+64` is only meaningful as part of a copied blob (then esym = blob end, not `_end+64`). | **PASS** for no-symtab boot; symbols/ksyms unavailable by design |
| 11 | `x0=esym, x1=0, x2=dtb_pa`, same EL, interrupts masked | `498-511`: `x0=esym, x1=0, x2=dtb_pa`, `msr daifset,#0xf`, `br` at entry EL; `entry.S` preserves EL, sets own 16 B-aligned stack. Matches efiboot `exec.c:124` (its DAIF is firmware's; shim's mask is a safe superset — kernel unmasks via `splraise` later). EL2 entry path relies on kernel `drop_to_el1`; untested via shim (known, `docs/boot-shim.md:118`). | **PASS** (EL2 untested) |
| 12 | Cache maintenance (efiboot `exec.c:119-122`) | Per-segment `dc civac` over memsz (`472`, CTR_EL0 DminLine calc `96-115` mirrors efiboot `cpu_get_dcache_line_size`), DTB cleaned (`475`), `dsb sy / ic ialluis / dsb / isb` (`476-479`). Superset of efiboot range flush (also covers BSS). | **PASS** |
| 13 | Bootargs `"path -flags"` parse (`machdep:1141-1158`) | Patches in place to `"bsd"` (`130-133,300-308`), zero-fills tail. First (only) token skipped by kernel, no `-` ⇒ no flags. If ABL prop were <4 B, keeps original + warns (`310-312`) — ABL cmdline is long, so fits in practice; no space to grow the prop (FDT-copy gap already tracked in docs). No `openbsd,boothowto` etc. set ⇒ kernel defaults; no `uefi-mmap-*` ⇒ `/memory` fallback (§4). `linux,initrd-*` left in FDT: kernel ignores them. | **PASS** |
| 14 | `/memory` + `/reserved-memory` passed verbatim | Shim touches nothing but `bootargs` in `/chosen`; kernel fallback + `no-map` subtraction (§4) therefore operate on ABL's real map. In-place DTB patch + `clean_dcache(dtb)` (`475`) before jump. (Copy-to-scratch + `stdout-path` patch remain device gaps per `docs/boot-shim.md:120-124,151-157` — outside ABI scope here.) | **PASS** |
| 15 | Segment validation parity with efiboot | Shim dies on `filesz>memsz` (`371`), OOB source (`375-377`), null `p_paddr` (`378`), entry outside LOADs (`424-441`). Divergences: shim *loads* flags-0 PT_LOADs that efiboot skips (`loadfile_elf.c:118-120`); shim ignores `p_vaddr` (efiboot also loads by `p_paddr` — parity); VA-tag class decided from *entry* (`349`) but applied per-segment (`124`) — mixed-tag ELF would misload silently (real kernels uniform). | **PASS** (LATENT mixed-tag, §7-P4) |
| 16 | `PT_LOAD` count / phdr sanity | `phnum ∈ [1,256]`, `phentsize ≥ 56`, phdrs within ramdisk (`337-343`); reads fields at fixed offsets within stride — correct for `phentsize>56`. Real `phnum=4`. No `PN_XNUM` handling (irrelevant at 4). | **PASS** |

No functional bug against either real 8.0 kernel was found: every
shim-loaded byte, address, and register matches the efiboot contract
except the deliberate no-symtab `esym` (#10) and the missing randomize
fill (#9), both boot-compatible. §6 confirms GENERIC end-to-end.

## 6. GENERIC (non-rd) kernel as shim payload — empirical C.5 test

**Expected outcome (verified, not hypothetical):** full autoconf, then
the interactive mountroot prompt — **not** a panic.

Run (mireo QEMU, C.4 harness, `virt2.dtb` fixture whose
`linux,initrd-end=0x492ef000` is `bsd.rd`-sized; sufficient because all
GENERIC LOAD sources end at file offset `0x115f540 < 0x12ef000`, the
fixture range; a clean C.5 fixture should size initrd-end to the
actual payload):

```text
shim: VA-tagged ELF block_base=0x0000000049400000
shim: PT_LOAD paddr=0xffffff8000200000 dst=0x0000000049600000 filesz=0xe0032c memsz=0xe0032c
shim: PT_LOAD paddr=0xffffff8001200000 dst=0x000000004a600000 filesz=0x2e9408 memsz=0x2e9408
shim: PT_LOAD paddr=0xffffff8001600000 dst=0x000000004aa00000 filesz=0x4f540  memsz=0x1226a8
shim: entry=0xffffff8000200000 esym=0x000000004ab226a8
shim: state EL=0x1 SCTLR_EL1=0xc50838 DAIF=0x3c0
shim: jumping to kernel
[ no symbol table formats found ]
OpenBSD 8.0 (GENERIC) #115: Wed Oct  7 04:12:14 MDT 2026
real mem  = 536870912 (512MB)
warning: no entropy supplied by boot loader
… cpu0/mainbus/pluart0: console/agtimer0 autoconf …
/dev/ksyms: Symbol table not valid.
root device:            ← blocks here (25 s timeout kill; serial is file-only)
```

Why prompt instead of `root on rd0a` (bsd.rd log line 82): RAMDISK conf
has `config bsd root on rd0a swap on rd0b` (`RAMDISK:32`) +
`pseudo-device rd 1` (`RAMDISK:436`); GENERIC has only
`config bsd swap generic` (`GENERIC:34`) — no default root, no `rd`, so
`mountroot` asks `root device:`. With no console input it waits
indefinitely; the C.5 harness must timeout-kill and grep, exactly like
the C.4 installer-prompt wait.

**Is it a useful C.5 test? Yes — arguably the best shim ABI test:**
it exercises a different (larger) real ELF through the unmodified shim,
proves the `/memory` fallback with a non-rd kernel, and its terminal
state (`root device:`) is unambiguously distinct from both shim die-spins
and `bsd.rd`'s installer prompt. Assert: `OpenBSD 8.0 (GENERIC)`,
`pluart0: console`, `root device:`, and absence of `panic`.

Sizes / fit: file 21,715,873 B (`0x14b5ba1`) vs `bsd.rd` 19,851,545 B.
In a stock-layout 40 MiB (41,943,040 B) `boot.img`: header 4,096 B +
raw GENERIC ramdisk field leaves **20,223,071 B** for the (compressed)
kernel field + padding — fits comfortably before any compression
choice. Loaded span from block base 23.13 MiB (§1) leaves 40.87 MiB
block headroom.

## 7. Lead patches (precise flags; none applied — read-only task)

Priority order. P1/P2 are latent-crash hardening; P3 is security;
P4/P5 are robustness notes. None is needed to boot either 8.0 kernel
today (proven §6).

- **P1 — Assert the 64 MiB block invariants** (`boot/shim_main.c:348-355`
  block choice; `413-414` esym_max update; `442-443` esym).
  Die if (a) VA-tagged and `(entry & 0x7fffffffff) != 0x200000`, and
  (b) any `dest1 > block_base + 0x4000000` (equivalently
  `esym_max − block_base > 64 MiB` when `block_base != 0`).
  Today a kernel linked at a different `KERNEL_BASE_PHYS`, or grown
  past the block, is silently misloaded/unmapped by `locore` instead
  of a clean shim `ERROR:`.

- **P2 — Validate block placement against the FDT memory map**
  (`boot/shim_main.c:213,245-262` — only `/chosen` is walked;
  `348-352` — placement).
  Parse `/memory` ranges and `/reserved-memory` `no-map` ranges;
  require `[block_base, block_base+64MiB)` inside a RAM range and
  disjoint from every `no-map` carveout (and, cheaply, from the shim's
  own image/stack via linker symbols — currently unchecked). Until
  ABL's taimen DTB PAs are captured on device this cannot be proven
  either way; the current "after ramdisk/DTB ends" heuristic is the
  risk. Kernel-side stakes: §4 steps 3–4 (steal pool / UVM re-add).

- **P3 — Fill `PT_OPENBSD_RANDOMIZE` with entropy** (new pass after
  `450-474`; segment currently skipped at `365,456`).
  Must run **after** the LOAD1 copy (phdr order would also work, but a
  separate post-pass is order-proof) and overwrite
  `[block_base+(p_paddr&mask), +p_filesz)` with RNG bytes, mirroring
  `loadfile_elf.c:103-109`. Blocker is the entropy source without
  UEFI: efiboot uses EFI RNG + `/boot.random` (`boot.c:110-121`);
  the ABL environment offers neither today — a build-time seed file or
  the MSM RNG device must be chosen first. Do **not** emit
  pseudo-random filler from a fixed seed and call it fixed; zero
  cookies (current) at least fail honestly. Until then, document the
  divergence wherever shim-loaded kernels are described as hardened.

- **P4 — VA-tag consistency** (`boot/shim_main.c:120-126` vs `349`).
  Decide "VA-tagged" once from the first PT_LOAD's `p_paddr` (or
  require all LOADs + entry share the same `>>48` class) and die on
  mismatch, instead of block-mode from entry + per-segment mode from
  segment. Real kernels are uniform; mixed synthetic ELFs currently
  misload silently.

- **P5 — `esym` alignment fragility (note, optional tidy)**
  (`boot/shim_main.c:443`). `align_up(esym_max,8)` mimics efiboot's
  `elfp` rounding, but without a blob the kernel-preferred value is
  exactly `_end` (`xesym == xssym` skip path, `db_sym.c:75`). Both 8.0
  kernels have `_end ≡ 0 (mod 8)` so this is a no-op today; a future
  kernel with `_end ≢ 0 (mod 8)` would get `xesym = _end+1..7` and a
  spurious DDB parse attempt at `&end` (still boots). If P1-style
  asserts are added, assert `esym_max` 8-aligned instead of rounding,
  or keep rounding and accept the cosmetic DDB probe. Do not "fix" by
  blindly adding 64 — see §5 #10.

## Sources

- Binaries: `cdn.openbsd.org/pub/OpenBSD/8.0/arm64/{bsd,bsd.rd,bsd.mp,SHA256}`;
  mireo `~/taimen-c3/bsd.rd` (byte-identical, same SHA-256).
- Sources (8.0 release `sys.tar.gz`, SHA-256 `964b1aed…aaf`):
  `sys/arch/arm64/conf/{GENERIC,RAMDISK}`, `arm64/{locore0.S,locore.S,machdep.c,pmap.c}`,
  `include/{param.h,loadfile_machdep.h}`, `stand/efiboot/{efiboot.c,exec.c,efirng.c,conf.c}`,
  `stand/boot/boot.c`, `lib/libsa/{loadfile.c,loadfile_elf.c,loadfile.h}`,
  `sys/exec_elf.h`, `ddb/{db_sym.c,db_elf.c}` — local copies in
  `/tmp/opencode/a4/sys80/` (ephemeral; re-extract from the tarball).
- Shim under test: `boot/shim_main.c`, `boot/entry.S`, `boot/shim.ld`;
  prior QEMU evidence `docs/boot-shim.md:102-124`,
  `tests/fixtures/obsd-qemu-boot.log`.
- GENERIC QEMU run: mireo, `tools/qemu_harness.sh` (C.4), payload CDN
  `bsd` copied to mireo `/tmp/a4-bsd-generic`, log
  `/tmp/a4-generic-boot.log` (ephemeral on mireo; key lines in §6).
