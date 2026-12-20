# Bring-up roadmap — M0…M7

Binding safety gate for every phase: no unlock/flash/reboot without explicit
owner consent (unlock wipes userdata). See README safety rules + `docs/debugging.md`.

## M0 — Research ✅ (this session, pre-device)

- Hardware verified from sources (not yet on device): `docs/hardware.md`.
- Boot process understood: ABL `LinuxLoader` (EDK2 inside XBL) → Android bootimg
  protocol; OpenBSD needs shim (`docs/boot-process.md`). 
- Upstream OpenBSD support mapped: **MSM8998 = NO**; reusable = GICv3/timer/PSCI/
  SPMI-skeleton/UFSHCI/DWC3-xHCI/SMMU-core (`research/upstream-openbsd.md`).
- Linux reference inventoried: upstream SoC/PMIC dtsi + downstream wahoo
  (msm8998-mainline `taimen/stable`, calebccff `taimen-5.10-panel`), Android
  wahoo DT (`research/linux-references.md`). **No taimen DTS upstream.**
- Driver matrix + this roadmap produced. Nix dev shell verified
  (adb 1.0.41 / fastboot 37.0.0p1 / dtc 1.8.1 / python 3.14).

## M1 — Device identification (needs USB connection + consent)

- ✅ Android-side done (Phase C + C.1): taimen/MSM8998, build
  `RP1A.201005.004.A1`, bootloader `TMZ30m`, slot `_b`, locked+green —
  see `device/hardware-report.md`. Revised order: offline stock `boot.img`
  analysis (Phase E prep) **before** Phase D fastboot reboot.
- ✅ Phase C.2 offline factory analysis done: archive SHA-256 verified,
  stock `boot.img` = header v0 + LZ4-dtb kernel + gzip-cpio ramdisk,
  `dtbo.img` 13 entries (idx 12), vbmeta flags 0. Shim spec updated
  (`docs/boot-shim.md`); host parser + synthetic tests in `tools/`/`tests/`.
  **Phase D is not needed for host-side shim development** — justified
  only later (getvar/slot confirmation) after explicit reboot consent.
- ✅ Phase C.3 shim prototype (15-agent parallel build): freestanding
  AArch64 shim + UART(UARTDM-verified) + host tools, built on mireo with
  `aarch64-none-elf-`, QEMU-verified end-to-end for physical and
  VA-tagged OpenBSD-layout payloads. Open gaps before device: Image-header
  wrapper, ABL codec probe, DTB-copy/stdout-path, stock `bsd.rd` payload.
  See `docs/boot-shim.md` + `boot/README.md`.
- ✅ Phase C.4 real-kernel integration: stock OpenBSD 8.0 `bsd.rd` boots
  through shim in QEMU to installer prompt (log:
  `tests/fixtures/obsd-qemu-boot.log`). Entry ABI (EL1/MMU-off/DAIF,
  VA-load-block, esym, FDT-outside-block) validated against real kernel.
  Next: Image-header wrapper + device codec probe plan, kernel UARTDM
  console driver, TAIMEN config build in OpenBSD VM.
- ✅ Phase C.7 first TAIMEN boot: own `bsd` (SHA256 `8975d828…`) through
  shim in QEMU virt → autoconf → `root device:` prompt, qcuartdm cleanly
  skipped on virt DTB (`tests/fixtures/taimen-qemu-boot.log`). Cast audit
  `research/fdt-cons-audit.md`.
- ✅ Phase C.8 TAIMEN RAMDISK: `kernel/TAIMENRD` + `rdsetroot`-embedded
  `mr.fs` → shim → installer prompt at EL1 and EL2, interactive expect
  session PASS (logs in `tests/fixtures/taimenrd-*`). Artifact SHA256
  `d7e82520…`. Next (C.9): GCC clocks (UARTDM clock), TLMM, UARTDM tty
  wedge; hardware probes remain gated on explicit unlock decision.
  See `docs/boot-shim.md` C.8 + `docs/getting-started.md`.
- ✅ Phase C.9 Qualcomm support: GCC (stage-2 RCG + hashed-ID xlate),
  TLMM (GPIO+pinctrl+IRQ), UARTDM tty wedge — all VM-built into
  TAIMENRD `bsd.rd` (SHA256 `48afe99a…`), EL1 boot verified, patches
  0001–0005 sequential. Shim DTB-copy hardening. Next: ABL probes +
  first hardware boot after explicit unlock decision; then USB host
  (DWC3/QUSB2/RPM) → SSH. See `docs/boot-shim.md` C.9 and
  `docs/unlock-decision.md` (currently NO-GO).
- ✅ Phase C.11 pre-unlock engineering: UARTDM clock wiring, shim
  reserved-memory-aware placement + GCC poke, GCC ROOT_EN unified
  refcount, baud tolerance fix. Final artifact `07de93a5…` EL1-boot
  verified. Unlock still NO-GO pending ABL probes + backup.
- ✅ Phase C.12 serial-free bring-up: DWC3 peripheral gadget + CDC ACM
  tty driver written and VM-built (`kernel/qcdwc3dev.c`,
  `patches/0006-qcdwc3dev.patch`, wired into `kernel/TAIMEN{,RD}`),
  inert on QEMU `virt` (no DWC3 to attach to), hardware-unverified.
  Ordinary USB-C data cable + CDC ACM is now the primary debug path;
  UARTDM/cereal is optional fallback only, never a prerequisite.
  Evidence: `tests/fixtures/taimenrd-c12-boot.log`,
  `tests/test_cdc_acm_desc.py`, `research/c12-cdc-acm.md`. Next: ABL
  probes + first hardware boot after explicit unlock decision.
- ✅ Phase C.5 taimen platform integration: EL2 entry PASS (x29 shim bug
  found+fixed), Image-header shim + compressing bootimg builder, real
  taimen DTB/DTBO analysis (`research/taimen-dtb.md`), 8.0 ABI audit
  PASS, UARTDM kernel driver v0 (`kernel/qcuartdm.c`, uncompiled vs tree),
  QEMU regression 5/5. Hardware test plan: `docs/hardware-test-plan.md`
  (probe-gated on explicit unlock decision; Phase D still deferred).
- ✅ Phase C.6 native kernel integration: OpenBSD 8.0 VM on mireo builds
  TAIMEN kernel (`bsd` 15.85 MB, SHA256 `dae0ca5e…`) with `qcuartdm`
  linked (early console via consinit hook, patch applies to pristine
  8.0). Next: boot TAIMEN bsd in QEMU virt via shim, then hardware
  probes after explicit unlock decision. See `docs/boot-shim.md` C.6.
- Phone: Developer options + USB debugging on, authorize workstation.
- `adb devices -l`, then read-only collection per `docs/debugging.md` Phase C
  (getprops, cpuinfo/meminfo, DT compatibles/model, partitions/mounts, dmesg best-effort).
- Only after Android-side done + explicit reboot consent: `adb reboot bootloader`,
  `fastboot getvar` set (product/unlocked/current-slot/versions/secure).
- Save **sanitized** report to `device/hardware-report.md` (+ DT dump to
  `device/device-tree/`); redact serials/IMEI/Android-ID/SIM. Document permission
  errors; do not bypass. Verify: board variant (Verizon = no OEM unlock), `dtbo_idx`,
  slot state, `flash.locked`, `verifiedbootstate`.
- **Gate to M2:** actual load addresses/header fields from stock `boot.img` unpack.

## M2 — Boot feasibility (design freeze before any kernel code)

- Unpack stock `boot.img`/`dtbo.img` (header version, kernel/ramdisk/tags/dtbo
  addresses, appended DTB, DTBO entries/index) — resolves `[VERIFY]` items.
- Shim spec frozen: ELF loader for `bsd.rd` from ramdisk field, DTB copy+patch
  (bootargs/stdout-path, memory verbatim), polled UARTDM (shim/fallback) +
  ramoops sink — CDC ACM primary in-kernel (C.12) —
  jump `x0=esym,x1=0,x2=DTB` same EL. Sizes vs 40 MiB budget **[VERIFY]**.
- OpenBSD build host ready: OpenBSD/arm64 VM/native (QEMU `virt`), kernel-only loop.
- Dummy-payload probe plan (does **not** touch partitions): gzipped payload +
  appended DTB printing `x0`/cmdline/initrd bounds via polled UART (bare
  stubs; CDC ACM from the first real kernel) — validates
  ABL load PA/EL/cache/DTB. Requires unlocked bootloader (`fastboot boot` only).

## M3 — ARM64 bring-up / first light

- Shim v0 → stock `bsd.rd`, FDT-only entry → `initarm` output.
- Console: ordinary USB-C data cable + CDC ACM gadget (C.12,
  `kernel/qcdwc3dev.c`) primary; cereal debug cable @115200n8 (BLSP2
  UART1) / UARTDM optional fallback only, never a prerequisite. Minimal
  in-kernel UARTDM printk/driver replaces shim-polled output on the
  fallback path. (No test pads, no SuzyQ.)
- CPU/GICv3/timer/PSCI-SMP probe; Kryo280 entries in `cpu.c`; SCM/SMEM/SPMI/PON smoke test.
- Success = reproducible debug log over CDC ACM (or fallback
  UARTDM/ramoops). Display/touch/WLAN explicitly later.

## M4 — Basic hardware

- GPIO (TLMM + pm8998), GCC clocks (minimal UART/USB/UFS first), then
  **GLINK-RPM + rpmpd/rpmcc + regulators** (critical path — no rails without it).
- PMIC children: RTC, temp-alarm/VADC, PMIC GPIO. QUPv2 I2C/SPI+BAM.
- USB host (DWC3 + QUSB2/QMP PHYs + rails) → USB-Ethernet shell / install media.
- UFS (UFSHCI + QMP-UFS-PHY + rails; ICE scope decision) → rootfs path.
- SMMU claim (`arm,smmu-v2`) + quirks validation.

## M5 — Usable system

- Root filesystem (UFS or USB), multi-core (PSCI CPU_ON all 8), networking
  (USB Ethernet first), basic utilities, watchdog/reset hygiene.
- Dev loop via `fastboot boot` (never flash firmware partitions; stock slot fallback).

## M6 — Smartphone hardware

- Display: MDSS/DPU/DSI/DSC + panel sw43402/sw49408 (DCS vs WLED backlight).
- Touch: STM-FTM4 (I2C) **and** LG-SW49408 (SPI) by board rev.
- WLAN/BT: WCN3990 (SNOC ath10k-class + HCI-UART) — large; after USB networking.
- Audio: ADSP remoteproc + LPASS/QDSP6 + WCD934x/TAS2557. Battery: PMI8998
  charger + FG (JEITA) + SMB138x. GPU Adreno 540 as separate follow-up.

## M7 — Upstream preparation

- Native OpenBSD drivers only (no copied Linux code), OpenBSD style, man pages.
- Regression/boot tests, `config` integration (`GENERIC` additions), docs freeze
  re-verifying match strings against `cvsweb.openbsd.org`.
- Patch queue in `patches/` kept bisectable; submit per-subsystem.

## Risks tracked across milestones

Wipe-on-unlock (once); brick via relock-with-custom / firmware-partition flash /
critical-unlock / ARB downgrade / slot mismatch; ABL unknowns (load PAs, header
handling, ramoops preservation, retail UART clock/pin liveness (fallback
channel only; CDC ACM path avoids it), hyp/PSCI for
OpenBSD); `bsd.rd` vs 40 MiB budget; touch/panel rev variance; pmOS clock fragility
(`clk_ignore_unused`) foreshadowing GCC/RPM work.
