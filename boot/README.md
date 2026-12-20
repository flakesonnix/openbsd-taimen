# boot/ — taimen (Pixel 2 XL) boot shim user guide

Freestanding AArch64 shim (no libc, no allocation) that bridges the
Android bootloader (ABL) Linux boot protocol to OpenBSD/arm64's entry
protocol. Deeper design/gap notes: `../docs/boot-shim.md`.

## What the shim does

```
ABL (taimen)                      shim (this dir)                 OpenBSD bsd ELF
────────────                      ───────────────                 ───────────────
load shim-image.bin               entry.S _start                  (uncompressed ELF
  as kernel payload   ──▶         save x0, set sp,                in ramdisk)
enter at +0, MMU off,             bl shim_main(x0=dtb_pa)               ▲
EL1/EL2, DAIF masked,                   │                               │ PT_LOADs copied
x0 = DTB physical addr            validate FDT                    to p_paddr (physical)
                                  read /chosen/linux,initrd-*     or block+off (VA-tagged)
                                  patch /chosen/bootargs="bsd"          │
                                  parse+validate ELF program            │ e_entry
                                  headers (pass 1, no copies)           │
                                  copy segments, zero BSS,              │
                                  clean D-cache, ic ialluis             │
                                        │                               │
                                        └──── branch, same EL ──────────┘
                                              x0=esym  x1=0  x2=dtb_pa
```

Entry contract in: ARM64 Linux stub protocol — `_start`, EL1 (or EL2)
preserved (no EL drop/`eret`), MMU off, DAIF masked, `x0` = DTB PA.
Contract out (OpenBSD/arm64): branch to ELF `e_entry` at the current EL
with `x0=esym` (8-aligned end of highest PT_LOAD destination), `x1=0`,
`x2=dtb_pa`, DAIF set (`daifset #0xf`), `x29=x30=0`. On any error it
prints `ERROR:`/`OVERLAP:` and spins in `wfi` (never returns).

## Source files

| File | Role |
|---|---|
| `entry.S` | `_start`: under `TEST_HARNESS` force `x0=0x44000000` (QEMU loader passes no DTB pointer); save `x0` in `x19`, `sp=stack_top`, `x29=x30=0`, `bl shim_main`, then spin (unreachable). |
| `shim_main.c` | All logic: FDT validation/walk, `/chosen` patch, ELF64-LE validation + load, cache maintenance, final jump (see "How it works"). Volatile byte-wise reads so the compiler cannot widen loads on 4-mod-8 addresses. |
| `uart.c` / `uart.h` | Polled TX only — no init: clocks/pinmux/115200-8N1 assumed set up by prior firmware (QEMU virt PL011 accepts writes unprogrammed). PL011: `DR+0x00`, `FR+0x18` TXFF bit5. UARTDM: poll `SR` TX_EMPTY/TX_READY, `CR_CMD_RESET_TX_READY`, `NCF_TX=1`, write `UARTDM_TF+0x70`. `\n`→`\r\n` expansion lives only in `uart_putc()`; PL011 wins if both macros defined. |
| `shim.ld` | Link script: `ENTRY(_start)`, single RWX `PT_LOAD` (`FILEHDR PHDRS`), `.text` first at `SHIM_BASE` (default `0x40000000`, overridden by `--defsym`), so ELF entry = `SHIM_BASE` and flat `shim.bin` starts at `_start`. 64 KiB `.stack` (NOLOAD) provides `stack_top`. |
| `image_header.S` | Exactly-64-byte ARM64 Linux Image header for ABL: plain `b` to `+64` at `+0`/`+32` (preserves `x0` DTB), `text_offset=0x80000` at `+8` (stock taimen; ABL semantics unverified — see file header), `image_size=0` placeholder at `+16`, magic `0x644d5241` ("ARM\x64") at `+56`. |
| `Makefile` | `CROSS ?= aarch64-none-elf-`, `SHIM_BASE ?= 0x40000000`, `UART ?= PL011`, `TEST_HARNESS ?= 0`; targets below. |

### Makefile targets

| Target | What |
|---|---|
| `all` (default) | `shim.elf` + `shim.bin` + `shim-image.bin` |
| `shim.elf` | Linked ELF (`entry.o shim_main.o uart.o`, `shim.ld`). QEMU-harness form. |
| `shim.bin` | `objcopy -O binary shim.elf` — flat code starting at `_start`. |
| `image_header.bin` | `objcopy` of `image_header.o`; build fails unless exactly 64 bytes. |
| `shim-image.bin` | `cat image_header.bin shim.bin` — ABL payload (entered at `+0`, branches to shim at `+64`). No `shim-image.elf`: ABL consumes the flat image. The `+64` shift puts `entry.S`'s absolute `stack_top` 64 B below the true top (still inside the 64 KiB stack, 16 B aligned) and C references are PC-relative, so it is benign. |
| `clean` | Removes all artifacts and objects. |

## Build

Toolchain warning: nixpkgs `gcc-arm-embedded` is **AArch32-only**;
the package providing `aarch64-none-elf-` is
`pkgsCross.aarch64-embedded.buildPackages.gcc`/`.binutils`. Builds
run on **mireo** (NixOS x86_64, SSH):

```sh
rsync -a boot tests tools mireo:~/taimen-c3/repo/

# QEMU harness build (PL011, base 0x40000000, fake DTB at 0x44000000):
ssh mireo 'cd ~/taimen-c3/repo && nix shell nixpkgs#gnumake \
  nixpkgs#pkgsCross.aarch64-embedded.buildPackages.gcc \
  nixpkgs#pkgsCross.aarch64-embedded.buildPackages.binutils \
  nixpkgs#dtc --command sh -c \
  "make -C boot clean && make -C boot TEST_HARNESS=1 CROSS=aarch64-none-elf-"'

# Device (taimen/ABL) build (UARTDM, base 0x80008000, real DTB in x0):
ssh mireo 'cd ~/taimen-c3/repo && nix shell nixpkgs#gnumake \
  nixpkgs#pkgsCross.aarch64-embedded.buildPackages.gcc \
  nixpkgs#pkgsCross.aarch64-embedded.buildPackages.binutils \
  nixpkgs#dtc --command sh -c \
  "make -C boot clean && make -C boot UART=UARTDM SHIM_BASE=0x80008000 CROSS=aarch64-none-elf-"'
```

### Build variants

| Variant | Make vars | Defines / effect | Use |
|---|---|---|---|
| QEMU harness | `TEST_HARNESS=1` | `-DTEST_HARNESS -DTEST_DTB_ADDR=0x44000000`; `entry.S` overrides `x0` | `shim.elf` under `tools/qemu_harness.sh` |
| Device | `UART=UARTDM SHIM_BASE=0x80008000` | `-DUART_UARTDM -DUART_BASE=0xc1b0000`, linked at `0x80008000`, trusts ABL `x0` | `shim-image.bin` as ABL/boot.img payload |
| Defaults | (none) | `UART=PL011` → `-DUART_PL011 -DUART_BASE=0x09000000`; `SHIM_BASE=0x40000000`; `TEST_HARNESS=0` | Only if the loader really passes DTB in `x0` |

`UART` accepts only `PL011` or `UARTDM` (Makefile `$(error …)`
otherwise). `make -C boot` with no vars builds all three artifacts at
the defaults. Always `make clean` when switching variants — objects
are not rebuilt on flag-only changes.

## QEMU harness (host-only, no device)

```
tools/qemu_harness.sh <shim> <test.dtb> <payload.bin> [logfile]
```

- `shim`: prefer `boot/shim.elf` — a `*.elf` path is loaded via
  `-kernel` (see Troubleshooting: virt-DTB overwrite). A raw `.bin`
  falls back to `loader,…,cpu-num=0`.
- `test.dtb` / `payload.bin`: loaded `force-raw=on` (contiguous) at
  the fixed addresses below. The DTB's `/chosen` must carry
  `linux,initrd-start/end` covering the payload buffer.
- Env `QEMU_HARNESS_TIMEOUT` (seconds, default 10). Exit codes:
  `0` = non-empty serial log, `1` = empty log, `2` = usage/preflight
  error. QEMU rc `124` (timeout kill) is expected — the shim/payload
  spin forever; check the marker string in the log instead.
- Preflight rejects empty/oversized files and commas in paths
  (QEMU `-device` parsing): shim < 64 MiB (to DTB), DTB < 64 MiB (to
  payload), payload must end by RAM end `0x60000000`.

Memory map (QEMU `virt`, 512 MiB RAM `0x40000000..0x60000000`):

```
0x09000000  PL011 UART (MMIO, serial log)        ← shim prints here (PL011 build)
0x40000000  shim.elf  (SHIM_BASE, -kernel)       < 64 MiB
0x44000000  DTB fixture (TEST_DTB_ADDR)          < 64 MiB
0x48000000  payload ELF = ramdisk buffer ──▶ PT_LOAD dst:
              physical payload: p_paddr verbatim (e.g. tests/payload.S @0x50000000)
              VA-tagged payload: block_base+(p_paddr&0x7fffffffff),
                                  block_base = align2M(max(initrd_end,dtb_end)+1MiB)
0x60000000  RAM end
```

Full regression (fixtures generated in a private temp dir; cases 3–4
use synthetic payloads, case 5 real `bsd.rd` if present):

```sh
ssh mireo 'cd ~/taimen-c3/repo && bash tests/run_qemu_regression.sh'
ssh mireo 'cd ~/taimen-c3/repo && RUN_CASES="2 3 4" bash tests/run_qemu_regression.sh'
```

Success for cases 3–4: serial shows `shim: dtb_pa=0x…44000000`,
`initrd_start/end`, per-segment `PT_LOAD … dst=…`, `entry=… esym=…`,
`shim: jumping to kernel`, then `PAYLOAD-ALIVE` with `x0=esym`,
`x2=dtb` from `tests/payload.S`. Case 5 expects `Welcome to the
OpenBSD` + `root on rd0a`. The harness intentionally does not
simulate ABL; device builds additionally need the Image-header
wrapper above (see `docs/boot-shim.md`).

## How bootargs/ELF loading works (10 lines)

1. Validate FDT header: magic `0xd00dfeedu`, `40 ≤ totalsize ≤ 16 MiB`, version 16/17, struct/strings blocks in bounds.
2. Walk the struct block (`BEGIN_NODE`/`END_NODE`/`PROP`/`NOP`/`END`) with bounds checks; only `/chosen` at depth 1 is inspected.
3. In `/chosen`, read `linux,initrd-start/end` (u64 BE) and the first `bootargs`; die if either initrd prop is missing or the range is empty/reversed.
4. Patch `bootargs` in place to `"bsd"` (OpenBSD format `<path> -<flags>`; a Linux `console=…` string would be misparsed) only if the existing value fits including NUL — else warn and keep the original; the FDT is never grown.
5. Parse ELF64-LE at `initrd_start`: magic, 64-bit/LE, `e_entry≠0`, `1≤e_phnum≤256`, `e_phentsize≥56`, program headers inside the ramdisk.
6. Pass 1 validates every `PT_LOAD` before any copy: `filesz≤memsz`, source inside ramdisk, `p_paddr≠0`, destination overlaps neither the DTB nor its own/later ramdisk sources; `e_entry` must land inside a loaded segment.
7. VA-tagged OpenBSD ELFs (`entry>>48≠0`, `p_paddr==p_vaddr` like `0xffffff80…`) load at `block_base+(p_paddr&0x7fffffffff)` with a 2 MiB-aligned 64 MiB block placed after both ramdisk and DTB (kernel `pmap_steal` would zero a DTB inside it); entry must be at `block+0x200000`. Physical ELFs load at `p_paddr` verbatim.
8. Pass 2 copies `p_filesz` bytes and zeroes the `p_memsz-p_filesz` BSS tail per segment, then `dc civac` on each segment + DTB, `dsb sy / ic ialluis / dsb sy / isb`.
9. `esym = align_up(highest destination end, 8)`; print EL/SCTLR_EL1/DAIF state before jumping.
10. Branch to `load_dst(e_entry)` at the current EL with `x0=esym, x1=0, x2=dtb_pa`, DAIF fully masked, `x29=x30=0` — never returns.

## Troubleshooting

| Symptom | Cause / fix |
|---|---|
| `ERROR: shim: null dtb_pa` under QEMU | Non-harness build: without `TEST_HARNESS=1`, `entry.S` trusts `x0`, which the QEMU loader doesn't set to the fixture. Rebuild with `TEST_HARNESS=1` (device builds correctly omit it — ABL passes the real DTB). |
| Empty serial log, QEMU rc 0/124, harness exit 1 | virt-DTB overwrite: QEMU `virt` copies its generated DTB ROM blob at RAM base `0x40000000` after CLI loaders, clobbering a loader-loaded shim head. Use the harness's `-kernel` path: pass `shim.elf` (matched by `*.elf` suffix), not raw `shim.bin`, and don't hand-roll a `loader` line without `cpu-num=0`. |
| "FDT totalsize must be 8-aligned" rejected elsewhere / padding added | Myth: `totalsize` need **not** be 8-aligned (stock taimen appended DTB `totalsize` is 392041, odd). The shim only bounds-checks it (`40…16 MiB`); only the `dtb_pa` alignment matters. Don't pad/reject on alignment. |
| No output at all on device/QEMU | UART backend mismatch: a `UART=UARTDM` build prints to `0xc1b0000`, invisible on QEMU virt's PL011 serial at `0x09000000` (and vice versa). Match `UART=` to the target. |
| `WARNING: bootargs too short, keeping original` | Existing `bootargs` is shorter than `"bsd\0"`; the shim cannot grow the FDT in place, so the original (e.g. Linux `console=…`) is kept and OpenBSD will likely misparse it. Lengthen the DTB's `bootargs` value. |
| `bad FDT magic` / `unsupported FDT version` / `missing linux,initrd-start/end` | Wrong/stripped DTB, or shim entered with a DTB that ABL/QEMU didn't intend. Check `/chosen` carries both initrd props covering the payload buffer. |
| `bad ELF magic` / `ELF not 64-bit` / `ramdisk too small` | Payload at `initrd_start` isn't an uncompressed ELF64-LE (compressed `bsd.rd` images and raw formats rejected by design). |
| `OVERLAP: …` | A PT_LOAD destination hits the DTB, its own source, or a later segment's source. Physical payloads must not target the DTB (`0x44000000`) or ramdisk (`0x48000000…`) ranges. |
| `ELF entry not at block+0x200000` / `ELF span exceeds 64MiB block` | VA-tagged ELF preflight failed: OpenBSD layout expects entry offset `0x200000` within a ≤64 MiB image. Check the linker script/`p_vaddr` layout. |
| Harness exit 2 | Preflight: missing/empty file, oversized for its region (see limits above), comma in a path, or bad `QEMU_HARNESS_TIMEOUT`. Read stderr — it names the exact check. |
