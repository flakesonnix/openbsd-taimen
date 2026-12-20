# rdsetroot mechanism (Task A3 / C.8) — how `mr.fs` gets into a TAIMENRD kernel

Scope: read-only research for A5 (build `bsd.rd.taimen`). Sources are
OpenBSD **8.0** (verified, see §6), not master lore. Local repo paths are
relative to repo root; upstream paths are `src/...` (CDN `src.tar.gz`)
or `sys/...` (CDN `sys.tar.gz` at `/tmp/opencode_a1/sys.tar.gz`, SHA256
`964b1aed7839b86f4e010a0fdd03dcd409e6f569e69fe85f95e5fceb740c2aaf`).

> **Verdict up front.** `rdsetroot` is a *data-segment patcher*, not an
> ELF rewriter: it finds two global symbols in the unstripped kernel
> ELF, mmaps the containing `PT_LOAD` segment `MAP_SHARED`, and copies
> `mr.fs` over the pre-reserved `rd_root_image[]` array. It never
> patches `rd_root_size`, never changes the file size, never touches
> any ELF header. Our `kernel/TAIMENRD` satisfies every kernel-side
> prerequisite (same `MINIROOTSIZE`/`rd`/`RAMDISK_HOOKS` as upstream
> arm64 `RAMDISK`, plus `root on rd0a`), **provided** (a) A5 runs it on
> the unstripped `obj/bsd` before any `strip`, and (b) the built
> `mr.fs` is ≤ 12,582,912 B. Both are checkable with the commands in §5.

---

## 1. Mechanism — symbols, ELF handling, size limits

### 1.1 Kernel side: the reservation

`sys/dev/rd.c` (8.0 CDN `sys.tar.gz`) is compiled only when the config
has the pseudo-device (`sys/conf/files:580-582`):

```c
pseudo-device rd: disk
file dev/rd.c rd needs-flag
```

and `rd.c:36-47` defines the two symbols `rdsetroot` hunts for:

```c
#ifndef MINIROOTSIZE
#define MINIROOTSIZE 512
#endif
#define ROOTBYTES (MINIROOTSIZE << DEV_BSHIFT)
u_int32_t rd_root_size = ROOTBYTES;                       /* rd.c:46 */
char rd_root_image[ROOTBYTES] = "|This is the root ramdisk!\n"; /* rd.c:47 */
```

Semantics that matter:

* `MINIROOTSIZE` is in **512-byte blocks**: `DEV_BSHIFT=9`
  (`sys/sys/param.h:136-139`), so `ROOTBYTES = MINIROOTSIZE << 9`.
  The default `512` blocks = 256 KiB placeholder.
* `rd_root_size` is a `u_int32_t` **variable whose stored value** is
  the capacity in bytes (`ROOTBYTES`). The symbol's `st_value` is its
  *address*; the capacity is the 4-byte integer kept at that address
  (`rd.c:46`). This distinction is exactly what `rdsetroot -s` prints.
* `rd_root_image` is a **zero-padded, initialised** array: the string
  literal forces it into `.data` (file-backed `PT_LOAD`), not BSS.
  The rest of the array is file zeros. This is load-bearing — see the
  `p_filesz` check in §1.2. The comment at `rd.c:42-45` says so:
  *"This array will be patched to contain a file-system image."*
* At runtime the driver spoofs a disklabel sized by the stored value
  (`sys/dev/rd.c:320`: `d_nsectors = rd_root_size >> DEV_BSHIFT`)
  then lets `readdisklabel(DISKLABELDEV(dev), rdstrategy, ...)`
  (`rd.c:339`) overlay the real label embedded in `mr.fs` sector 0.
  Transfers are clamped to `rd_root_size` (`rd.c:228-233`). Only one
  unit is ever attached regardless of config count (`rd.c:83-84`:
  `num = 1`).

### 1.2 Host side: `usr.sbin/rdsetroot/rdsetroot.c` (not `sbin/`)

Note the path: upstream lives at `src/usr.sbin/rdsetroot/`, installed
as `/usr/sbin/rdsetroot`; it is **not** in `sys.tar.gz` (§6). It links
only `-lelf` (`src/usr.sbin/rdsetroot/Makefile:6-7`) and uses libelf
`gelf` APIs plus `pledge("stdio", NULL)` (`rdsetroot.c:98-99`) — i.e.
it is an OpenBSD host tool; there is no Linux build as shipped.

Embed path, step by step:

1. **Parse ELF, require class.** `elf_begin(..., ELF_C_RDWR)` (or
   `ELF_C_READ` with `-x`), reject non-ELF / `ELFCLASSNONE`
   (`rdsetroot.c:104-111`).
2. **Find section `.symtab` (SHT_SYMTAB) only.** It scans section
   headers for a section named `ELF_SYMTAB` (`.symtab`) with
   `sh_type == SHT_SYMTAB` (`rdsetroot.c:119-137`), and for its
   `SHT_STRTAB`. No symtab ⇒ `errx(1, "symbol table not found")`
   (`rdsetroot.c:139-143`). It never looks at `.dynsym`: a stripped
   kernel is unusable, full stop (§4).
3. **Resolve two symbol addresses** by exact string match in that
   symtab (`symbol_get_u64`, `rdsetroot.c:270-302`):
   `rd_root_size` (`rdsetroot.c:225-226`) and `rd_root_image`
   (`rdsetroot.c:228-229`). Either missing ⇒
   `errx(1, "no rd_root_image symbols?")` (the message names only the
   image even when it is `rd_root_size` that failed).
4. **Map symbol VAs to a file offset through the PT_LOADs**
   (`find_rd_root_image`, `rdsetroot.c:215-268`). For each `PT_LOAD`:
   `kernel_start = p_paddr`, `kernel_size = p_filesz`,
   `adiff = p_vaddr - p_paddr` (`rdsetroot.c:243-245`); then
   `size_off = rd_root_size - kernel_start - adiff` and likewise for
   the image (`rdsetroot.c:247-253`). Fit rules:
   * offsets must be ≥ segment start after bias removal
     (`rdsetroot.c:249-250`, else try next segment);
   * `image_off >= kernel_size` ⇒ try next segment
     (`rdsetroot.c:254-255`) — **the image symbol must lie inside
     `p_filesz`, not merely `p_memsz`**;
   * `size_off >= kernel_size` ⇒ immediate fatal
     `errx(1, "rd_root_size not in data segment")` (`rdsetroot.c:256-257`).
   If no segment qualifies: `can't locate space for rd_root_image!`
   (`rdsetroot.c:145-147`). The VA-tagged arm64 layout
   (`p_vaddr = 0xffffff8000…`, `p_paddr = 0x00200000`, cf.
   `KERNEL_BASE_*`) is handled by the `adiff` subtraction; that is the
   stock layout our shim also special-cases (`boot/shim_main.c:117-126`).
5. **mmap the segment file-backed, shared.** `dataseg = mmap(NULL,
   mmap_size=p_filesz, PROT_READ|PROT_WRITE, MAP_SHARED, kfd,
   mmap_off=p_offset)` (`rdsetroot.c:159-163,259-260`). The comment at
   `rdsetroot.c:155-158` notes the file offset must be page-aligned —
   true for kernel `PT_LOAD`s by construction.
6. **Read the capacity from the mapped bytes, never write it.**
   `rd_root_size_val = *(uint32_t *)(dataseg + rd_root_size_off)`
   (`rdsetroot.c:168-169`). `-s` prints it and exits
   (`rdsetroot.c:170-173`); `-x` extracts exactly that many bytes from
   `rd_root_image_off` (`rdsetroot.c:182-186`).
7. **Size-check then copy.** For a regular-file argument,
   `st_size > rd_root_size_val` ⇒ print
   `ramdisk too small 0x… 0x…` and `exit(1)` **before any byte is
   copied** (`rdsetroot.c:192-198`). Otherwise
   `read(fsfd, dataseg + rd_root_image_off, rd_root_size_val)` and
   `msync()` (`rdsetroot.c:199-205`). The kernel file's size and every
   ELF header byte are unchanged; only bytes inside the reserved
   array (starting at `rd_root_image`'s file offset) differ.

So: **no ELF segment rewriting, no phdr/shdr edits, no `rd_root_size`
patch, no size growth.** The "embedding" is possible only because the
linker already reserved `ROOTBYTES` of `.data` at build time.

Two corollaries A5 must internalise:

* **Re-embedding is idempotent and cheap.** Re-running `rdsetroot`
  with a different (smaller) `mr.fs` on an already-embedded `bsd.rd`
  just overwrites the array; no kernel rebuild needed. The stored
  capacity never changes, so an oversize image can *never* be fixed
  by patching the size variable — only by relinking with a larger
  `MINIROOTSIZE` (patching `rd_root_size` upward alone would make
  `rdstrategy` read past the array into adjacent `.data`,
  `sys/dev/rd.c:228-237`).
* **Short `mr.fs` is silently accepted.** `read()` returning fewer
  bytes than requested is not an error (only `n < 0`,
  `rdsetroot.c:201-202`); the tail keeps its link-time zeros (plus
  nothing else — the placeholder string at offset 0 is overwritten by
  `mr.fs` sector 0). Extraction (`-x`) therefore always yields
  `rd_root_size_val` bytes, tail included; compare with `head -c`
  (§5). Reading from stdin skips even the size check (the `S_ISREG`
  test at `rdsetroot.c:192` only applies to a regular file) — always
  pass `mr.fs` as a file argument.

### 1.3 `mr.fs` format expected by the kernel

`src/distrib/arm64/ramdisk/Makefile:29-30,135` builds it as

```make
MRDISKTYPE= rdroot
MRMAKEFSARGS= -o disklabel=${MRDISKTYPE},minfree=0,density=4096
...
makefs ${MRMAKEFSARGS} $@ $@.d
```

`makefs`'s `rdroot` label (`src/usr.sbin/makefs/ffs.c:221-256`,
`ffs_makerdroot`) writes partition **a** = the whole FFS image at
offset 0 (`ffs.c:245-250`) plus raw partition **c** (`ffs.c:251-254`);
there is deliberately **no partition b**. That is why upstream's
`swap on rd0b` (and our extra `dump on rd0b`) refer to a zero-size
partition — accepted and effectively inert, exactly as in stock
`RAMDISK`. `makefs` enforces `rdroot requires -s`, `minfree=0`,
bsize/fsize/density (`ffs.c:395-400`), all supplied by
`MRMAKEFSARGS` plus makefs defaults.

---

## 2. Kernel-config prerequisites

| Requirement | Mechanically needed for | Source | TAIMENRD |
|---|---|---|---|
| `pseudo-device rd 1` | `rd.c` compiled at all ⇒ both symbols exist; device `rd0` attaches | `sys/conf/files:580-582`; `rdattach` `sys/dev/rd.c:77-117` | ✅ `kernel/TAIMENRD:167` (upstream `RAMDISK:436` identical) |
| `option MINIROOTSIZE=N` | array size **and** stored capacity = `N<<9` bytes | `sys/dev/rd.c:36-47` | ✅ `kernel/TAIMENRD:72` `=24576` ⇒ **12,582,912 B = 0xC00000 = 12 MiB** (upstream `RAMDISK:17` identical) |
| `config bsd root on rd0a …` | `rd0a` is the *default* root (no root-device prompt) | upstream `sys/arch/arm64/conf/RAMDISK:32` vs `GENERIC:34` (`swap generic`) | ✅ `kernel/TAIMENRD:88` `root on rd0a swap on rd0b dump on rd0b` (see deviation note) |
| `option FFS` (+`FFS2`) | mount the FFS `mr.fs` on `rd0a` | `mr.fs` is FFS (`tools/extract_mrfs.py:16-28` UFS1 scan) | ✅ `kernel/TAIMENRD:74-75` |
| `option RAMDISK_HOOKS` | **not** required by `rd.c`/`rdsetroot` (no `#ifdef` in `rd.c`); gates installer conveniences: firmware fallback to `/mnt/etc/firmware/...` after root mount (`sys/dev/firmload.c:58ff`) and a VGA-aperture notice (`sys/dev/pci/vga_pci.c:233ff`) | grep of 8.0 `sys/` shows only those two users | ✅ present anyway, `kernel/TAIMENRD:71` (upstream `RAMDISK:16`) — keep it, harmless and matches stock |
| `KERNEL_BASE_PHYS/VIRT` untouched | shim/locore 64 MiB contract; `rdsetroot`'s `adiff` math assumes normal VA-tagged PT_LOADs | `kernel/TAIMENRD:84-85` verbatim upstream (`RAMDISK:29-30`) | ✅ |

Deviation worth knowing (not a blocker): upstream `RAMDISK:32` is
`config bsd root on rd0a swap on rd0b`; TAIMENRD adds
`dump on rd0b` (`kernel/TAIMENRD:88`, documented at
`kernel/TAIMENRD:28-29`). `rddump()` returns `ENXIO`
(`sys/dev/rd.c:355-358`) and the `rdroot` label has no partition b
(§1.3), so dump-to-rd0b is a no-op. It does not affect `rdsetroot`
at all (embedding is independent of the `config` line).

Note the converse: **embedding works even with `swap generic`**
(TAIMEN as-is) — the `config` line only controls default-root
selection. TAIMEN's prompt-at-root-device behaviour would persist
with a perfectly embedded image. TAIMENRD's `config` change is what
removes the prompt.

---

## 3. TAIMENRD audit vs upstream arm64 RAMDISK

`kernel/TAIMENRD` (168 lines) is TAIMEN plus, per its own header
(`kernel/TAIMENRD:13-20`), only the `config` line change and header
text. Diffing the machine-relevant lines against 8.0
`sys/arch/arm64/conf/RAMDISK`:

| Line | Upstream RAMDISK | TAIMENRD | Match |
|---|---|---|---|
| `option RAMDISK_HOOKS` | `:16` | `:71` | ✅ |
| `option MINIROOTSIZE=24576` | `:17` | `:72` | ✅ |
| `option FFS / FFS2` | `:19-20` | `:74-75` | ✅ |
| `KERNEL_BASE_PHYS/VIRT` | `:29-30` | `:84-85` | ✅ |
| `config bsd root on rd0a swap on rd0b` | `:32` | `:88` (+ `dump on rd0b`) | ✅ (deviation above) |
| `pseudo-device rd 1` | `:436` | `:167` | ✅ |

Everything `rdsetroot` cares about is therefore already in place
**in the config file**. What does *not* exist yet is any built
artifact: no `mr.fs`, no `bsd.rd.taimen`, and the capacity question
(`mr.fs` ≤ 12,582,912 B) is unanswered until A5 builds the image.
That is a build-time check (§5), not a config defect.

TAIMEN-shim interactions specific to us (all favourable, one to verify):

* The shim copies `p_filesz` bytes per `PT_LOAD` and zero-fills
  `p_memsz-p_filesz` (`boot/shim_main.c:476-480`). The embedded image
  lives inside `p_filesz` (guaranteed by `rdsetroot.c:254-255`'s fit
  test), so it survives the shim load verbatim. Stripping `.symtab`
  also would not hurt the *bytes*, but destroys verifiability (§4) —
  don't.
* The 12 MiB reservation inflates the kernel span. The shim dies if
  span-from-block exceeds 64 MiB (`boot/shim_main.c:425-430`); stock
  `bsd.rd` span is 22.75 MiB (`research/openbsd80-abi.md:70`) and
  already includes the same 12 MiB reservation, so TAIMENRD (a
  trimmed RAMDISK) should land near or below that. Still a hard
  A5 check: `tools/check_kernel_elf.py` check #5 (§5).
* File size: stock raw `bsd.rd` is 19,851,545 B
  (`research/openbsd80-abi.md:12`) and fits the 40 MiB boot budget
  with slack (`docs/boot-shim.md:82-85`). TAIMENRD's file will be
  similar (kernel + 12 MiB mostly-zero reservation, which compresses
  well if A5 ever gzips, but the shim expects a raw ELF payload —
  `boot/shim_main.c:315-343` parses ELF headers in the ramdisk
  field). Measure, don't assume.

---

## 4. Failure modes

Embed-time (host tool aborts; kernel file untouched because the
checks precede the copy, or the mmap never happens):

1. **Stripped kernel** (`strip`, `strip-all`, or copying the
   installed stripped `/bsd`): no `.symtab` section ⇒
   `symbol table not found` (`rdsetroot.c:139-140`). Also
   `tools/check_kernel_elf.py:20-21,253-254` treats this as
   unverifiable. **Run `rdsetroot` on compile-dir `obj/bsd` only.**
2. **No `rd` pseudo-device** in config ⇒ `rd.c` not compiled
   (`sys/conf/files:580-582`) ⇒ both symbols absent ⇒
   `no rd_root_image symbols?` (`rdsetroot.c:225-229`). Also catches
   ld-discarded symbols.
3. **`mr.fs` larger than reservation** (regular file): 
   `ramdisk too small 0x<mr.fs> 0x<capacity>`, exit 1, no copy
   (`rdsetroot.c:192-198`). Fix = raise `MINIROOTSIZE` and relink
   (§1.2), never patch the size variable. Fix by trimming the
   `mr.fs` file list if the overflow is marginal.
4. **Image symbol in BSS** (`p_memsz` but beyond `p_filesz`): no
   `PT_LOAD` qualifies ⇒ `can't locate space for rd_root_image!`
   (`rdsetroot.c:147,254-255,267`). Should not happen while
   `rd.c:47` keeps its string initializer; would happen if someone
   "optimised" the initializer away.
5. **`rd_root_size` symbol outside every `PT_LOAD` filesz**:
   immediate `rd_root_size not in data segment` (`rdsetroot.c:256-257`)
   — note the asymmetry vs (4): fatal on first segment test, not
   "try next".
6. **Non-ELF / wrong class / unaligned segment**: `not an elf` /
   `invalid elf` (`rdsetroot.c:107-111`); `mmap` failure
   `cannot map data seg` (`rdsetroot.c:162-163`) if `p_offset` is not
   page-aligned (comment `rdsetroot.c:155-158`).
7. **Wrong host**: `pledge()` (`rdsetroot.c:98`) ⇒ OpenBSD only as
   shipped. Build/embed inside the OpenBSD VM; use the repo's
   Python verifiers on the Linux side instead (§5).

Boot-time (embed succeeded, root still wrong):

8. **`config … swap generic` left in place** (plain TAIMEN): image
   embedded correctly but kernel still prompts for a root device.
9. **`root on rd0a` but never embedded** (plain `bsd` booted as
   `bsd.rd`): `rd_root_image` holds only the placeholder string +
   zeros; spoofed label (`rd.c:320`) finds no embedded label/FFS
   (`rd.c:339` fails) ⇒ mountroot failure. Embedding is a separate
   build step, not implied by the config file — TAIMENRD's header
   says exactly this (`kernel/TAIMENRD:16-20`).
10. **Oversize-after-embed drift**: if A5 later grows `mr.fs`
    (bigger `list`) past 12,582,912 B, failure shows up as (3) at
    embed time — loud, not silent. Good.
11. **Span/boot-budget overflow**: kernel span > 64 MiB ⇒ shim
    `die("ELF span exceeds 64MiB block")` (`boot/shim_main.c:428-430`);
    boot.img > partition budget ⇒ ABL/fastboot-side failure before
    the shim runs. Both are A5 measurements (§3), unlikely for a
    trimmed RAMDISK but not yet measured for TAIMENRD.
12. **Stored size ≠ array size** (manual patching): kernel trusts
    the stored value (`rd.c:228-233`); `tools/extract_mrfs.py:342-346`
    refuses such images. Treat any mismatch as corruption.

---

## 5. Exact commands A5 must run

Environment: OpenBSD 8.0 arm64 VM (the existing build VM,
`tools/vm/build-openbsd-vm.sh`), full `src.tar.gz` tree — **not**
`sys.tar.gz` alone: `sys.tar.gz` has no `distrib/` and no
`usr.sbin/rdsetroot` (§6). `rdsetroot` itself is a base-system tool
(`command -v rdsetroot` should print `/usr/sbin/rdsetroot`); embed
with the installed binary, don't rebuild it.

### 5.1 Build the TAIMENRD kernel (unstripped `obj/bsd` is the input)

Mirror the TAIMEN build in `tools/vm/build-openbsd-vm.sh` (kernel
build section), swapping the config name:

```sh
# on the VM, as root, src tree at /usr/src (from 8.0 src.tar.gz),
# qcuartdm.c + patch already applied exactly as for TAIMEN:
cp /path/to/kernel/TAIMENRD /usr/src/sys/arch/arm64/conf/TAIMENRD
cd /usr/src/sys/arch/arm64/conf && config TAIMENRD
cd ../compile/TAIMENRD && make obj && make -j4
# artifact: obj/bsd  (unstripped ELF; cf. distrib Makefile:125)
```

### 5.2 Preflight the ELF (must all pass before touching `mr.fs`)

```sh
cd /usr/src/sys/arch/arm64/compile/TAIMENRD
readelf -h obj/bsd | head -3                 # ELF64 LE EXEC expected
readelf -SW obj/bsd | grep -E 'symtab| Name' # .symtab MUST be present
nm obj/bsd | grep -E ' rd_root_(image|size)$'
# expect: <addr> D rd_root_image   (st_size 0xc00000 = 12582912)
#         <addr> D rd_root_size    (st_size 4, stored value 12582912)
readelf -lW obj/bsd                          # note PT_LOAD filesz/memsz
rdsetroot -s obj/bsd                         # MUST print: 12582912
```

If `nm` prints nothing or `rdsetroot -s` errors, stop: that is
failure (1) or (2) in §4 — wrong file (stripped/installed) or `rd`
dropped from the config. Do not proceed.

### 5.3 Build `mr.fs` without rebuilding the stock RAMDISK kernel

Upstream wiring (`src/distrib/arm64/ramdisk/Makefile`):
`bsd.rd` target is `cp bsd bsd.rd && rdsetroot bsd.rd mr.fs`
(`:118-120`); `bsd` target rebuilds `compile/RAMDISK` stock kernel
(`:122-125`, `RAMDISK=RAMDISK` at `:13`); `mr.fs` target runs the
crunch/list/makefs pipeline (`:127-135`). We substitute our kernel
for the `bsd` prerequisite file and gate on `make -n` so the stock
rebuild recipe can never fire:

```sh
cd /usr/src/distrib/arm64/ramdisk
cp -p /usr/src/sys/arch/arm64/compile/TAIMENRD/obj/bsd ./bsd
make -n mr.fs            # MUST NOT show compile/RAMDISK rebuild
                         # (bsd target has no prereqs; existing file = up to date)
make mr.fs               # instbin (crunchgen, :137-145) + runlist + makefs (:127-135)
```

Caveat: the stock `list` copies Raspberry Pi firmware/u-boot files
(`src/distrib/arm64/ramdisk/list`, `COPY /usr/local/share/...`
lines; packages required per `Makefile:3-6`). If those packages are
absent on the VM, either `pkg_add` them or trim those COPY lines in
the *local* list copy and record the trim — TAIMEN has no use for
RPi blobs. This affects `mr.fs` contents/size only, not the
`rdsetroot` mechanics.

### 5.4 Size gate, embed, verify

```sh
cd /usr/src/distrib/arm64/ramdisk
CAP=$(rdsetroot -s bsd)                    # 12582912
FSBYTES=$(wc -c < mr.fs)
echo "capacity=$CAP mr.fs=$FSBYTES"
test "$FSBYTES" -le "$CAP" || { echo "FAIL: mr.fs $FSBYTES > capacity $CAP"; exit 1; }

cp -p bsd bsd.rd.taimen
rdsetroot -d bsd.rd.taimen mr.fs          # -d logs offsets (rdsetroot.c:149-153,175-180)

# verify round-trip (extract yields full capacity; compare prefix):
rdsetroot -s bsd.rd.taimen                 # still 12582912
rdsetroot -x bsd.rd.taimen mr.fs.check     # 12582912 bytes out
head -c "$FSBYTES" mr.fs.check | cmp - mr.fs && echo "embed prefix OK"
wc -c bsd bsd.rd.taimen                    # MUST be identical sizes
sha256 bsd.rd.taimen mr.fs
```

Then on the Linux host, with the repo's independent verifiers:

```sh
tools/check_kernel_elf.py --require-rd bsd.rd.taimen
#   checks 5 (64 MiB span) and 7 (rd_root symbols, stored == st_size)
tools/extract_mrfs.py bsd.rd.taimen /tmp/taimen-mrfs.out
#   must end "result: OK -- FFS superblock(s) ..." (extract_mrfs.py:376-383)
tools/memcheck.py bsd.rd.taimen            # if A5's flow uses it
```

Only after all of the above: hand `bsd.rd.taimen` to the
boot.img/boot flow as the ramdisk-field payload (raw ELF, per
`docs/boot-shim.md:82-85` and `boot/shim_main.c:315-343`), and
confirm the final `boot.img` size against the budget in §3.
**Never strip `bsd.rd.taimen` before verification** — after
verification a strip would still boot (image bytes are in
`PT_LOAD`), but it would make `rdsetroot -s/-x` and both Python
verifiers useless for the shipped artifact, and stock `bsd.rd` is
shipped unstripped for the same reason.

Expected boot-time confirmation on serial (for A5's QEMU run):
`root on rd0a` (not a root-device prompt), then the installer
banner from the embedded image — same shape as the C.4 stock
`bsd.rd` log (`docs/boot-shim.md:107-110`), but with
`OpenBSD 8.0 (TAIMENRD)`.

---

## 6. Source provenance

* `sys.tar.gz` (`/tmp/opencode_a1/sys.tar.gz`, SHA256
  `964b1aed…aaf`, matches `tools/vm/build-openbsd-vm.sh` `SYS_SHA256`)
  contains **only** `sys/...` — no `distrib/`, no
  `usr.sbin/rdsetroot`. The task's "CDN sys.tar.gz or GitHub master"
  therefore only covers the kernel half (`sys/dev/rd.c`,
  `sys/conf/files`, `sys/arch/arm64/conf/RAMDISK`).
* The other half was fetched from CDN
  `pub/OpenBSD/8.0/src.tar.gz` (streamed extraction of
  `usr.sbin/rdsetroot/*`, `distrib/arm64/ramdisk/*`, `distrib/miniroot/*`,
  `usr.sbin/makefs/*`): `rdsetroot.c` SHA256
  `fa70125fad76…1709c`, `distrib/arm64/ramdisk/Makefile` SHA256
  `57a9110fb8ee…871`. Both files are byte-identical to GitHub master
  (`diff` clean), so master citations and 8.0 citations coincide for
  these two files; all line numbers above are from the 8.0 copies.
* `sys/dev/rd.c` SHA256 `5d167c398f82…c21` (from `sys.tar.gz`).
