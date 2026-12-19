# taimen Boot Shim — design spec (Phase E, not yet implemented)

Goal: smallest testable ARM64 loader that turns ABL's Android-bootimg
handoff into OpenBSD/arm64's entry contract. Developed/tested on the P53
(QEMU + offline boot.img analysis) before any device contact beyond
read-only diagnostics. Kernel experiments on {taimen} only after an
explicit unlock decision (wipe) — see `docs/boot-process.md`.

## Contract gap (from Phase A)

- ABL loads bootimg → kernel field (gzipped, DTB appended) + ramdisk field
  → patches taimen DTB (memory, `/chosen` cmdline, initrd bounds,
  `androidboot.dtbo_idx`) → jumps `x0=DTB PA, x1=x2=x3=0`, EL1, MMU off.
- OpenBSD `locore0.S`→`initarm()` needs `x0=esym, x1=0, x2=FDT`, 2 MiB-aligned
  load in 64 MiB block, EL1 or EL2. Direct jump panics (`no FDT`).
- Stock bootimg to clone: build `RP1A.201005.004.A1` (6934943) factory image
  `boot.img` (identify header_version/addresses/sizes first — Phase E step 1).

## Shim responsibilities (v0)

1. Save ABL DTB (`x0`) to scratch RAM immediately (load region may overlap).
2. Locate OpenBSD ELF in ramdisk field (`/chosen linux,initrd-start/end`,
   fallback: header-derived PA); gunzip if needed.
3. Minimal ELF loader: PT_LOAD → `p_paddr`, zero BSS, compute entry + esym.
4. Patch DTB copy: `/chosen/bootargs` (drop `androidboot.*`), `stdout-path`
   + `/aliases serial0` → `serial@c1b0000`; keep `/memory` + `/reserved-memory`
   **verbatim** (never hand-author; MemTotal 3749956 kB already excludes carveouts).
5. Polled UARTDM output @`0xc1b0000` (assume ABL-left clock on — verify) +
   ramoops log sink @`0xb0000000` (warm-reboot survival **[VERIFY]**).
6. Cache flush; jump `x0=esym, x1=0, x2=patched-DTB PA`, same EL as entered.

Image layout: `boot.img` header cloned from stock (likely v1) →
kernel=gzipped shim+appended DTB, ramdisk=`bsd.rd` ELF. Budget 40 MiB
boot partition **[VERIFY bsd.rd gzipped size]**.

## Test strategy (host-side first)

- Unit: bootimg header parser vs stock `boot.img` fields; ELF loader vs
  synthetic ELF (QEMU `virt`); DTB patcher vs ABL DTB fixture (no PII).
- QEMU: run shim→dummy payload printing `x0`/EL/initrd bounds under
  `qemu-system-aarch64 virt` to validate ELF/DTB logic before hardware.
- Hardware (post-unlock decision only): `fastboot boot` dummy payload →
  shim v0 → `initarm` serial output. Never flash firmware partitions;
  keep stock slot (`_b` currently active) as fallback.

## Non-goals for v0

No UEFI, no U-Boot/EDK2 replacement, no storage/USB drivers, no display.
Shim shares minimal UARTDM pokes with the later in-kernel `msm-uartdm` driver.
