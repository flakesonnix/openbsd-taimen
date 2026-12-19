# Architecture — OpenBSD/arm64 on taimen

Design synthesis from `research/upstream-openbsd.md` (OpenBSD tree @HEAD
`9135cc9f7ce2`), `research/bootloader-analysis.md`, `research/linux-references.md`.
No code written yet; this fixes interfaces before implementation (M0/M2).

## OpenBSD/arm64 model (upstream facts)

- **Single generic FDT/ACPI kernel** (`GENERIC`, `GENERIC.MP` = +`MULTIPROCESSOR`,
  `RAMDISK` installer). No per-SoC kernels. `mainbus0` always matches, walks FDT
  (PSCI, CPUs via MPIDR, `/firmware`, `/reserved-memory`, early levels 2/1/0,
  simplefb deferred). Matching by DT `compatible` (fallbacks count) or ACPI `_HID`.
- **Entry:** `locore0.S` (x0/x1/x2 saved, EL1, MMU off→on, 2 MiB-aligned 64 MiB
  block) → `initarm(arg2=FDT)`. Panics without valid FDT. `/chosen` carries
  `bootargs`/`openbsd,boothowto|bootduid|bootmac|sr-boot*`, optional
  `openbsd,uefi-mmap-*`. RAM from EFI map if present else `/memory` − carveouts.
- **Bootloader upstream:** UEFI only (`BOOTAA64.EFI` efiboot, GOP→simplefb,
  `machine dtb` override, SMBIOS→DTB table without taimen). Kernel itself needs
  no EFI services — efiboot conveniences (fb node, `stdout-path`, mmap) must be
  replicated by our shim.
- **Consoles:** none before `consinit()`; probes `com_fdt` (16550/DW-UART/…),
  `pluart`, `qcuart` (**GENI only**), then `simplefb`. MSM8998 UARTDM matches none.
- **Cross-build:** upstream unsupported from Linux (`Makefile.cross` assumes
  OpenBSD host). Build host = OpenBSD/arm64 (native or QEMU `virt` VM on NixOS);
  kernel-only iteration loop. `nix shell` here is for adb/dtc/python tooling only.

## Taimen platform deltas

| Area | OpenBSD today | Taimen needs |
|---|---|---|
| GICv3 / timer / PSCI-SMC | YES generic (`agintc`, `agtimer`, `psci`) | — (Kryo280 unnamed in `cpu.c` → add part/errata entries) |
| SCM/SMEM/SMP2P/TCSR/TSENS/syscon | YES match | verify on HW (SMEM ownership) |
| SPMI-PMIC skeleton | PARTIAL (`qcspmi` arb layout unverified, `qcpmic` type-gate, `qcpmicgpio` bails, only `qcpon` explicit 8998) | validate arb v5 map; add pm8998 GPIO(26)/RTC(`pm8941-rtc`)/PWM/coincell |
| Clocks/power | NO (X1E-only `qcgcc`; no RPM/GLINK, no regulators/PHYs) | GCC-8998 (+MM/GPU/CAM/DISP) minimal first; **GLINK-RPM + rpmpd/rpmcc + SMD regulators = biggest work item** |
| Pinctrl/GPIO | NO (`qcgpio` lacks `msm8998-pinctrl`) | TLMM driver (extend `qcgpio_fdt` + mux/npins tables) |
| Serial/I2C/SPI | NO (GENI-only; 8998 = BLSP QUPv2) | `qcom,msm-uartdm` driver first (console), then `i2c-qup-v2.2.1`/SPI+BAM |
| USB | PARTIAL host (`qcdwusb` fallback-match, `xhci`/`snps,dwc3` match; no gadget, no PHY/clock provider) | GCC+QUSB2/QMP PHY + RPM rails; gadget = separate project if needed |
| UFS | PARTIAL (UFSHCI core + `qcom,ufshc` match; glue needs clocks/`phy_enable`) | GCC + QMP-UFS-PHY (+ICE decision) |
| SDHCI | NO (`sdhci-msm-v4` unmatched) — unused on taimen, skip | — |
| SMMU | NO match (`qcom,msm8998-smmu-v2`) | DT claim `arm,smmu-v2` + 8998 quirks, validate stream state |
| Display/GPU | NO (`qcdrm` SC8280/X1E-only; no Adreno) | MDSS/DPU+DSI+DSC panel (sw43402/sw49408); Adreno 540 separate |
| PCIe/WiFi/BT | NO (no 8998 PCIe glue; no WCN3990) | defer; WiFi SNOC is large |

Reusable upstream Qualcomm work is mostly **not** reusable: GENI drivers
(`qcgeniqup`/`qciic`/`qcuart`/`qcgcc`) target SC7280+/X1E; MSM8998 predates GENI.
SDM845/850 ACPI `_HID`s (`xhci_acpi.c`) are Windows-laptop paths — taimen is DT-only.
Linux drivers are reference only; **do not copy Linux code** — write native OpenBSD drivers.

## Boot architecture (decision: shim, see boot-process.md)

ABL (EDK2 `LinuxLoader`) loads compressed "kernel" (gzip/LZ4F per probe)
+ appended DTB + ramdisk,
patches taimen DTB, jumps `x0=DTB`. OpenBSD needs `x0=esym, x1=0, x2=FDT`.
→ Minimal position-aware shim in the kernel field loads `bsd.rd` ELF from the
ramdisk field, patches a DTB copy (bootargs/stdout-path, memory verbatim),
polled-UARTDM + ramoops logging, jumps in entry EL. U-Boot/EDK2 replacements
need GCC-8998 + taimen platform first and stay rejected (XBL replacement
impossible on fused retail).

## Build/host architecture (proposed, M2/M3)

- OpenBSD source kept separate (`kernel/` holds patches/config only; upstream
  tree cloned outside this repo, built natively). Inner loop: `config` +
  `make` in `compile/<CFG>` on OpenBSD/arm64 VM (QEMU `virt`) on the NixOS host;
  `bsd.rd` sizes verified against 40 MiB boot budget **[VERIFY]**.
- Host tooling via `shell.nix` (adb/fastboot/dtc/python/qemu) — read-only by
  default; every state-changing device op needs explicit owner consent.
- Serial via USB-C cereal debug cable @115200n8 (primary); USB-host Ethernet
  and ramoops round-trip as secondary channels once clocks/PHYs land.

## Non-goals (initial)

No Android/Linux userspace, no chroot, no copied Linux drivers, no speculative
drivers before boot strategy + HW config understood. Display/touch/WLAN only
after console→storage/USB→SMP milestones (see roadmap).
