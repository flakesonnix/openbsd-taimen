# OpenBSD on Google Pixel 2 XL (taimen)

> **Status: Phase C.12 in progress — DWC3 gadget/CDC ACM driver written
> and VM-built; inert on QEMU `virt`, hardware-unverified.**
> The boot shim and TAIMEN OpenBSD kernels built from this repo boot under
> QEMU. C.12 adds a DWC3 peripheral gadget + CDC ACM tty
> (`kernel/qcdwc3dev.c`, below) so the primary debug path is serial-free:
> an ordinary USB-C data cable, with UARTDM/cereal only as an optional
> fallback. Nothing has run on a real phone: bootloader locked, nothing
> flashed, unlocking not authorized.
> See [What does NOT work yet](#what-does-not-work-yet) and [safety rules](#safety-rules-binding).

## What is this

A native OpenBSD/arm64 port for the Google Pixel 2 XL (`taimen`,
Qualcomm MSM8998 / Snapdragon 835). Not an Android app, not Linux, not a
BSD userspace on Android: the goal is a genuine OpenBSD kernel booting
directly on the hardware, with hardware support added piece by piece.

The phone's stock bootloader (ABL) speaks the Android bootimg protocol,
but OpenBSD/arm64 expects a different entry contract. So the core piece
is a small freestanding ARM64 *boot shim* (`boot/`) that ABL hands off
to, which loads the OpenBSD kernel ELF from the boot image's ramdisk
field, patches the device tree, and jumps to the kernel the OpenBSD way.
Design and phase-by-phase evidence: [`docs/boot-shim.md`](docs/boot-shim.md).

Target hardware, for orientation only (nothing verified on device yet):

| Item | Value |
|---|---|
| Device / codename | Google Pixel 2 XL / `taimen` |
| SoC | Qualcomm Snapdragon 835 (MSM8998), Kryo Armv8-A, 8 cores |
| RAM / storage | 4 GB LPDDR4X / UFS 2.1 |
| GPU / display | Adreno 540 / 1440×2880 AMOLED |
| Boot chain | Qualcomm PBL → XBL → ABL (LK-based), Android Verified Boot |

## What works today

Everything below is verified on the host (x86_64 workstation "mireo",
QEMU `virt`), with serial logs and exact commands recorded in the repo:

- [x] **Boot shim boots dummy payloads in QEMU** — physical and
  VA-tagged OpenBSD-layout ELFs print `PAYLOAD-ALIVE` with the right
  `x0=esym, x2=dtb` handoff. Evidence: `boot/README.md`,
  `tests/run_qemu_regression.sh` cases 3–4.
- [x] **Stock OpenBSD 8.0 `bsd.rd` boots through the shim in QEMU**
  (EL1) to the installer prompt (`Welcome to the OpenBSD …`,
  `root on rd0a`). Evidence: `tests/fixtures/obsd-qemu-boot.log`,
  `docs/boot-shim.md` §C.4.
- [x] **EL2 entry path works** — shim entered at EL2 drops to EL1
  correctly (this caught and fixed a real shim bug). Evidence:
  `tests/fixtures/obsd-qemu-el2.log`, `docs/boot-shim.md` §C.5.
- [x] **Regression suite passes end-to-end** — host python tests, shim
  build, synthetic payloads, and (when a `bsd.rd` is present) the real
  kernel boot. Evidence: `tests/run_qemu_regression.sh`.
- [x] **Own TAIMEN kernel builds and boots in QEMU** — an OpenBSD 8.0
  arm64 kernel with the `qcuartdm` UART driver linked in
  (`kernel/TAIMEN`, `kernel/qcuartdm.c`,
  `patches/0001-qcuartdm-driver.patch`) boots through the shim to the
  `root device:` prompt. Evidence: `tests/fixtures/taimen-qemu-boot.log`,
  `docs/boot-shim.md` §C.6–C.7.
- [x] **Own TAIMEN RAMDISK reaches the installer** — `kernel/TAIMENRD`
  + embedded `mr.fs` (`rdsetroot`) boots via shim at EL1 and EL2 to the
  installation prompt, interactively drivable. Evidence:
  `tests/fixtures/taimenrd-qemu-boot.log`,
  `tests/fixtures/taimenrd-qemu-el2.log`,
  `tests/fixtures/taimenrd-expect.log`, `docs/boot-shim.md` §C.8.
- [ ] **C.9 drivers written; VM build pending lead verification** —
  enable-only MSM8998 GCC clock provider (`kernel/qc8998gcc.c`,
  `patches/0002-qcgcc8998.patch`), MSM8998 TLMM gpio/pinctrl v0
  (`kernel/qc8998tlmm.c`, `patches/0003-qctlmm8998.patch`), and a
  UARTDM tty wedge on top of the polled console (`kernel/qcuartdm.c`,
  updated `patches/0001-qcuartdm-driver.patch`); `TAIMEN`/`TAIMENRD` list
  all three. Patch headers record apply-checks only — no tree build yet. See `research/c9-review.md`.
- [ ] **C.12 serial-free DWC3 gadget/CDC ACM driver written + VM-built;
  hardware-unverified** — DWC3 peripheral (device-mode) gadget + CDC ACM
  tty (`kernel/qcdwc3dev.c`, `patches/0006-qcdwc3dev.patch`, wired into
  `kernel/TAIMEN`/`TAIMENRD`) makes an ordinary USB-C data cable the
  primary debug console: no cereal/USB-C debug cable, UART adapter, or
  SBU1/SBU2 wiring needed. Inert on QEMU `virt` (no DWC3 to attach to),
  not yet run on hardware. Evidence:
  `tests/fixtures/taimenrd-c12-boot.log`,
  `tests/test_cdc_acm_desc.py`, `research/c12-cdc-acm.md`. UARTDM/cereal
  (`kernel/qcuartdm.c`) remains optional fallback only — see
  `docs/hardware-test-plan.md` and `docs/phase-d-plan.md`.
- [x] **Stock boot image fully decoded offline** — header format,
  LZ4/GZIP fields, DTBO entries, cmdline; host tools parse and rebuild
  it. Evidence: `tools/bootimg_info.py`, `tools/mkbootimg_v0.py`,
  `tests/test_bootimg_info.py`, `docs/boot-shim.md` §C.2.

Early device identification (read-only) is also done: fingerprint,
bootloader version, slot `_b`, locked state — see
`device/hardware-report.md`.

## What does NOT work yet

- [ ] **Nothing on real hardware.** No unlock, no `fastboot boot`, no
  serial output from a phone. ABL's real load addresses, entry EL,
  cache state, and accepted kernel-field codec (gzip/LZ4/raw) are
  unprobed — the probe plan is written but gated on an explicit unlock
  decision: [`docs/hardware-test-plan.md`](docs/hardware-test-plan.md).
- [ ] **C.9 drivers (GCC, TLMM, UARTDM tty) are not yet VM-built or
  hardware-tested.** They are written and patch-prepared (above), but
  the lead `config TAIMEN`/`TAIMENRD` arm64 build is still pending, and
  QEMU `virt` has no MSM serial/GCC/TLMM hardware to exercise them
  against. The tty still runs at firmware-fixed 115200n8 (no DMA/BAM,
  no modem pins); GCC is enable-only and TLMM v0 has no usable GPIO
  interrupts yet.
- [ ] **No root filesystem on the TAIMEN kernel yet** — it stops at
  `root device:` (expected for its current config; the stock `bsd.rd`
  installer prompt is the demo path above).
- [ ] **No device drivers beyond early console + written C.9/C.12 drafts**
  — storage (UFS), USB host, display, touch, Wi-Fi, audio, GPU, SMP are
  all future milestones (`docs/bringup-roadmap.md` M4–M6); the C.12 DWC3
  gadget is written/VM-built above but hardware-unverified.
- [ ] **Shim device gaps** — DTB is patched in place (bootargs only),
  not copied to scratch with `stdout-path` fixup; ABL payload
  classification depends on the probes above.

## 5-minute quickstart (host only, no phone)

You need Nix (the commands below pull everything else from nixpkgs).
The AArch64 cross toolchain is `aarch64-none-elf-` — **not**
nixpkgs `gcc-arm-embedded`, which is AArch32-only (see `boot/README.md`).

```sh
# 1. Host-side python unit tests (bootimg parser, shim negative tests)
nix shell nixpkgs#python3 --command python3 -m unittest discover -s tests

# 2. Build the shim (QEMU test-harness variant) and run the fast
#    regression cases: python tests + shim build + QEMU payload boots.
#    Takes ~30 s. Case 5 (real bsd.rd) is added by the full run below.
RUN_CASES="1 2 3 4" bash tests/run_qemu_regression.sh

# 3. Full suite, including a real OpenBSD bsd.rd booting through the
#    shim. Needs a bsd.rd file; without one case 5 SKIPs (never
#    downloads). Full run takes ~5 min (240 s guest timeout).
BSDRD=/path/to/bsd.rd bash tests/run_qemu_regression.sh
```

Expected: `RESULT: PASS`. Case 3/4 serial logs must contain
`PAYLOAD-ALIVE`; case 5 must contain `Welcome to the OpenBSD` and
`root on rd0a`. Details and variants (taimen UART/address build,
single-payload harness): `boot/README.md`.

Development shell (adb/fastboot/dtc/qemu, read-only diagnostics):
`nix develop` — see `shell.nix`.

## Repo map

| Path | What is in it |
|---|---|
| `boot/` | Freestanding AArch64 boot shim (entry, ELF loader, UART) + its README |
| `kernel/` | OpenBSD kernel work: `TAIMEN`/`TAIMENRD` configs; `qcuartdm` (console+tty), `qc8998gcc`, `qc8998tlmm`, `qcdwc3dev` (DWC3 gadget/CDC ACM) drivers |
| `patches/` | Upstream-ready patch queue (`0001` qcuartdm, `0002` GCC, `0003` TLMM, `0006` DWC3 gadget/CDC ACM) |
| `tools/` | Host tools: bootimg parser/builder, FDT checkers, QEMU harness, OpenBSD VM builder |
| `tests/` | Python unit tests, QEMU regression runner, payload fixtures, boot logs |
| `docs/` | Design docs: boot shim, hardware, boot process, device tree, driver matrix, roadmap |
| `research/` | Upstream/ABI/DTB analysis notes that the design decisions rest on |
| `device/` | Sanitized read-only hardware reports from the real phone |

Upstream OpenBSD source stays separate from this repo; Linux is a
hardware reference only — drivers are written natively, not copied.

## GitHub repo + branch/PR workflow

Remote: [github.com/flakesonnix/openbsd-taimen](https://github.com/flakesonnix/openbsd-taimen)
(`origin`, per `git remote -v`).

- `main` is protected-ish: do not push feature work directly to it.
- Work on a feature branch (e.g. `c9-gcc-tlmm`, `fix/shim-el2`), push
  it, and open a pull request into `main`; get the PR reviewed/merged
  there rather than committing straight to `main`.
- Tag verified milestones on `main` (e.g. `v0.1-c8-taimenrd` for C.8);
  do not tag unverified/wip states as milestones.
- Keep each branch/PR scoped to one phase or fix, with its build/test
  evidence recorded (see `docs/boot-shim.md` phase notes).

## Safety rules (binding)

> Until explicitly authorized by the device owner:
>
> - Never unlock the bootloader (or critical partitions) — it erases
>   all user data.
> - Never flash, erase, format, or repartition anything. No
>   `fastboot flash/erase/set_active`, no slot changes, no relocking
>   with custom images.
> - All device investigation is read-only (`adb shell getprop …`,
>   `fastboot getvar …`).
> - Before any state-changing or rebooting operation: explain, then
>   wait for consent.
> - Redact IMEI, Android ID, SIM IDs, and USB serials from logs.
>
> The hardware probe plan in `docs/hardware-test-plan.md` is written
> so that, once authorized, experiments run via `fastboot boot` (RAM
> only, non-persistent) with the stock slot untouched as fallback.

## Where to go next

- [`docs/boot-shim.md`](docs/boot-shim.md) — shim design spec and the
  phase-by-phase verified evidence (C.2–C.12; C.12 gadget VM-built,
  hardware-unverified).
- [`docs/hardware-test-plan.md`](docs/hardware-test-plan.md) — the
  gated first-on-device probe sequence (P1/P2/P0 codec probes).
- [`docs/bringup-roadmap.md`](docs/bringup-roadmap.md) — milestones
  M0–M7 from research to upstream submission.
- [`docs/getting-started.md`](docs/getting-started.md) — newcomer guide;
  plus this README and `boot/README.md` for the quickstart.

## License

ISC — see `LICENSE`. Upstream OpenBSD components remain under their
own licenses.
