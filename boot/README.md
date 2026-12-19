# boot/ — taimen boot shim (Phase C.3 prototype)

Freestanding AArch64 shim: ABL/Linux-protocol entry (`x0`=DTB) →
validate/patch DTB → ELF-load ramdisk payload (OpenBSD `bsd`) →
jump `x0=esym, x1=0, x2=dtb`. Design: `../docs/boot-shim.md`.

## Toolchain (important)

nixpkgs `gcc-arm-embedded` is **AArch32-only** and cannot build this.
Use `aarch64-none-elf-` (bare-metal) — Makefile default `CROSS` is set
accordingly, overridable. Builds run on **mireo** (NixOS x86_64, SSH):

```sh
rsync -a boot tests tools mireo:~/taimen-c3/repo/
ssh mireo 'cd ~/taimen-c3/repo && nix shell nixpkgs#gnumake \
  nixpkgs#pkgsCross.aarch64-embedded.buildPackages.gcc \
  nixpkgs#pkgsCross.aarch64-embedded.buildPackages.binutils \
  nixpkgs#dtc --command sh -c \
  "make -C boot clean && make -C boot TEST_HARNESS=1 CROSS=aarch64-none-elf-"'
```

Variants: `UART=UARTDM SHIM_BASE=0x80008000` (taimen target addresses),
`TEST_HARNESS=1` forces `x0=0x44000000` for QEMU (real ABL passes DTB in x0).

## QEMU test (host-only, no device)

`tools/qemu_harness.sh boot/shim.elf <test.dtb> <payload.elf> <log>` —
DTB fixture at `0x44000000` with `/chosen linux,initrd-start/end` pointing
at the payload buffer `0x48000000`; shim must print `PAYLOAD-ALIVE` from
`tests/payload.S` with `x0=esym`, `x2=dtb`. Verified on mireo for both
physical (`p_paddr=0x50000000`) and VA-tagged OpenBSD-layout payloads.

Device builds additionally need the arm64 Image-header wrapper + probe-
chosen kernel-field compression (see `docs/boot-shim.md` gaps) — the
QEMU harness intentionally does not simulate ABL.
