# Upstream OpenBSD — arm64 / Qualcomm state

Source basis: upstream `-current` HEAD `9135cc9f7ce2` (2026-12-19,
`github.com/openbsd/src` mirror), OpenBSD 8.0 arm64 pages/INSTALL,
`sys/arch/arm64/conf/{GENERIC,GENERIC.MP,RAMDISK,files.arm64}`,
`sys/dev/fdt/files.fdt`, per-driver `OF_is_compatible()` strings.
Full-tree `git grep` for `msm8998|pm8998|8998|sdm845|sc8280xp|x1e80100|taimen`
over `sys/dev/{fdt,acpi,ic,usb}`, `sys/arch/arm64`, man4, `distrib/notes/arm64`.

> **Verdict: MSM8998 = NO (unsupported).** No `msm8998` string anywhere in the
> searched tree; the only `8998` hit is `qcom,pm8998-pon` in
> `sys/dev/fdt/qcpon.c:67`. Generic blocks exist (GICv3, arch timer, PSCI,
> SPMI, UFSHCI core, DWC3/xHCI), but the SoC glue MSM8998 needs first —
> GCC/RPM clocks, TLMM pinctrl/GPIO, BLSP QUP serial/I2C/SPI, QMP PHYs,
> display — has no OpenBSD driver. Upstream-supported Qualcomm arm64 is
> exclusively SC7180 (ACPI laptop), SC8280XP, X1E80100-class (+ in-development
> Glymur/Mahua/Glex).

Caveat (future-dated mirror): HEAD/tags dated late 2026 (`qcgcc.c` 2026-12-02,
`GENERIC` v1.321 2026-12-08) — re-verify against `cvsweb.openbsd.org` at
documentation-freeze time; `qcgpio_fdt`/`qcgcc` match strings are churning.

## Platform model (`sys/arch/arm64/`)

- `arm64/` MD core (`machdep.c:initarm()`, `pmap.c`, `trap.c`, `cpu.c`,
  `locore0.S`), `dev/` (`mainbus.c`, `simplebus.c`, `efi_machdep.c`,
  `ampintc/agintc/agtimer`, `smmu*`), `include/`, `conf/` (only `GENERIC`,
  `GENERIC.MP`, `RAMDISK`), `stand/efiboot/` only.
- **One generic kernel, FDT/ACPI-probed** — no per-SoC kernels.
  `GENERIC:31-34`: `KERNEL_BASE_PHYS="0x00200000"`,
  `KERNEL_BASE_VIRT="0xffffff8000200000"`. `mainbus0` always matches,
  walks FDT (`/psci`, CPUs via MPIDR, `/firmware`, `/reserved-memory`,
  early passes levels 2/1/0, `simple-framebuffer` deferred).
  Matching is `OF_is_compatible()` (`sys/dev/ofw/fdt.c`): true if the string
  appears *anywhere* in the node's compatible list (fallbacks count).
- Entry contract: `locore0.S:_start` saves x0–x2, drops to EL1, builds page
  tables assuming **2 MiB-aligned load address in a 64 MiB block**, calls
  `initarm()` with FDT in x2. `initarm()` panics on invalid FDT; reads
  `/chosen` (`bootargs`, `openbsd,boothowto/bootduid/bootmac/sr-boot*`,
  `openbsd,uefi-mmap-*`, …); RAM from EFI map if present else `/memory`
  minus `/reserved-memory no-map`.
  → **Kernel binary needs only: EL1 entry @2 MiB-aligned + valid FDT in x2.**
- Console: no EARLYCON. `consinit()` after pmap/FDT tries `amluart`,
  `cduart`, `com_fdt` (ns16550a/dw-apb-uart/bcm2835-aux/xscale/armada/
  mt6577/omap-uart), `exuart`, `imxuart`, `mvuart`, `pluart`, `qcuart`
  (`qcom,geni-uart`/`geni-debug-uart`), then `simplefb` — via
  `/chosen/stdout-path` or `/aliases/serial0`. MSM8998 BLSP UART
  (`qcom,msm-uartdm-v1.4`) matches **none** → no serial console upstream;
  nothing prints before `consinit()` (pre-consinit only in msgbuf).

## Bootloader: UEFI required upstream

- `INSTALL.arm64`: "OpenBSD/arm64 requires a minimal UEFI firmware
  (including U-Boot)…" Flow: U-Boot `bootefi` with `efi/boot/bootaa64.efi`
  on FAT, native UEFI, EDK2 (RPi4), or m1n1+U-Boot (Apple Silicon).
- Only in-tree arm64 bootloader: `sys/arch/arm64/stand/efiboot/` →
  `BOOTAA64.EFI`. No `boot1`/non-EFI program. `efiboot`: PE32+ EFI app,
  reads FDT from EFI config table (`FDT_TABLE_GUID`), GOP/PXE/disk,
  loads ELF kernel into 64 MiB block, appends `openbsd,*` props + EFI mmap
  to copied FDT, `ExitBootServices`, jumps `entry(end, 0, fdt)`
  (x0=end, x1=0, x2=FDT). Commands incl. `machine dtb <file>`; hard-coded
  SMBIOS→DTB table (`smbios_dtb[]`) has SC8280XP/X1E80100 laptops, **no taimen**.
- DTB-only boot (non-EFI loader): technically plausible given the entry
  contract + `/memory` fallback, but **no such loader/procedure exists
  in-tree**; efiboot provides GOP→`simple-framebuffer` injection,
  `stdout-path` fixups, `dma-constraint` quirks (msm8998 not listed),
  EFI mmap handoff. Treat as a porting project (new loader), not supported.

## Qualcomm drivers vs MSM8998 (exact match strings)

Match ≠ works on hardware. Linux `msm8998.dtsi`/`pm8998.dtsi` used only as
compatible-string reference.

| Driver | Matches | MSM8998 |
|---|---|---|
| `qcaoss` (`qcom,aoss-qmp`) | AOSS-QMP | NO (8998: RPM/GLINK) |
| `qccpu` (`qcom,cpufreq-epss`) | EPSS | NO (8998 cpufreq via RPM) |
| `qccpucp` (glymur/x1e80100 cpucp-mbox) | — | NO |
| `qcdrm` (sc8280xp/x1e80100-mdss) | MDSS | NO (`qcom,msm8998-mdss/dpu`) |
| `qcdpc` (sc8280xp/x1e80100-dp/edp) | DP | NO |
| `qcdwusb` (`qcom,dwc3`) | DWC3 glue | PARTIAL (fallback match; clocks/phy provider missing) |
| `qcgcc` (`qcom,x1e80100-gcc` only, 2026-12 minimal) | GCC | NO (`qcom,gcc-msm8998` + mmcc/gpucc/camcc/dispcc/rpmcc) |
| `qcgeniqup` (`qcom,geni-se-qup`) | GENI QUP | NO (8998: BLSP QUPv2, no GENI) |
| `qcgpio` FDT (glymur/mahua/sc7280/sc8280xp/x1e80100-tlmm) | TLMM | NO (`qcom,msm8998-pinctrl`) |
| `qcgpio` ACPI (QCOM060C/080D/0C0C/0F0C) | TLMM ACPI | NO |
| `qciic` FDT (`qcom,geni-i2c`) / ACPI | I2C | NO (`qcom,i2c-qup-v2.2.1`) |
| `qcuart` FDT (`qcom,geni-debug-uart`) / ACPI | UART | NO (`qcom,msm-uartdm-*`) |
| `qcipcc` (`qcom,ipcc`) | IPCC | NO (no IPCC node on 8998) |
| `qcmtx` (`qcom,tcsr-mutex`) | TCSR mutex | YES match (minor) |
| `qcpas` (sc8280xp/x1e80100-adsp-pas) | PAS | NO (8998 PAS nodes unlisted) |
| `qcscm` (`qcom,scm`) | SCM | YES match (`scm-msm8998` + fallback) |
| `qcsmem` (`qcom,smem`) | SMEM | YES match |
| `qcsmptp` (`qcom,smp2p`) | SMP2P | YES match |
| `qcspmi` (`qcom,spmi-pmic-arb`) | SPMI arb | PARTIAL (exact node; v5 reg layout unverified) |
| `qcpdc` (`qcom,pdc`) | PDC | N/R (8998 has no PDC; 845+) |
| `qctsens` (`qcom,tsens-v2`) | TSENS | YES match (sensor only) |
| `qcpmic` (`qcom,spmi-pmic`) | PMIC | PARTIAL (PMIC_TYPE gate may bail on pm8998) |
| `qcpmicgpio` (`qcom,spmi-gpio`) | PMIC GPIO | NO in practice (npins only for pm8350-class; pm8998=26 GPIOs unhandled) |
| `qcpon` (`qcom,pm8998-pon`, `pmk8350-pon`) | PON/power button | YES — tree's only explicit 8998 string |
| `qcpwm` (pm8350c/pmk8550-pwm) | PMIC PWM | NO (`qcom,pm8998-pwm`) |
| `qcrng` (`prng-ee`/`trng`) | RNG | NO evidence on 8998 |
| `qcrtc` (`pmk8350-rtc`) | PMIC RTC | NO (`qcom,pm8941-rtc`) |
| `qcsdam` (`spmi-sdam`) | SDAM | NO |
| `smmu` FDT (`arm,mmu-500`/`arm,smmu-v2`/`-v3`) | SMMU | NO match (`qcom,msm8998-smmu-v2`); DT-edit + quirks needed |
| `dwpcie` (sc7280/sc8280xp/x1e80100/glymur) | PCIe | NO (`pcie-msm8998`) |
| `ufshci` FDT (`jedec,ufs-2.0`, `qcom,ufshc`) | UFSHCI | PARTIAL match YES; glue needs clocks + `phy_enable("ufsphy")` — no provider on 8998 |
| `xhci` FDT (`qcom,snps-dwc3`, `snps,dwc3`, …) | DWC3 host | PARTIAL match YES; QMP/QUSB2 PHY + GCC clocks missing. Host only, no gadget |
| `sdhc` FDT (no qcom entry) | SDHCI | NO (`qcom,sdhci-msm-v4`) |
| `syscon` (`syscon`) | TCSR | YES match |
| `scmi` (`arm,scmi`) | SCMI | NO (8998: RPM firmware) |

`qwx`/`qwz` are PCIe Wi-Fi cards (QCNFA765/WCN7850) — **no WCN3990 driver**
(taimen Wi-Fi/BT). `umsm` is legacy USB modem serial, not the internal modem.

## CPU / GIC / timer / PSCI

- GIC: `agintc` matches `arm,gic-v3/v4` → 8998 `arm,gic-v3` **YES**.
  `ampintc` is GICv2-era (`arm,gic-400` etc.).
- Timer: `agtimer` matches `arm,armv8-timer` (CNTFRQ_EL0) → **YES**.
- PSCI: `psci` matches `arm,psci-1.0`, method `smc` → **YES**
  (`psci_cpu_on` for SMP; spin-table also implemented, unused on 8998).
- CPU: `cpu.c` implementer `0x51`=Qualcomm; named parts only Kryo 400
  Gold/Silver + Oryon/Oryon V3. Kryo 280 (8998) unnamed → generic
  MIDR/feature paths run, no 280 errata/BHB handling. **PARTIAL** (cosmetic
  + mitigations). `cpu.c` idle already special-cases Qualcomm OS-Initiated.

## Generic FDT support gaps for 8998

- Clocks: OF framework + fixed clocks only; **no gcc/mmcc/gpucc/camcc/
  dispcc/rpmcc-msm8998 provider**. RPM clocks need GLINK/RPM (absent).
- Resets/power-domains/regulators/PHYs: frameworks exist (fixed/gpio
  regulators only); **no Qualcomm GCC reset/pd, no RPM regulators
  (`qcom,rpm-msm8998`/`rpmpd`), no QMP/QUSB2/UFS PHY driver**.
- GPIO/pinctrl: generic `pinctrl` is TI `pinctrl-single` only; TLMM
  (`qcgpio`) NO for 8998 → `pinctrl-0` silently ignored, pins at firmware defaults.
- BLSP QUPv2 serial/I2C/SPI: **no drivers** — blocks console + every
  I2C peripheral (touchscreen, codecs, chargers, sensors).

## 835 vs 845/850 — do not conflate

- SDM845/SDM850 appear only as ACPI USB `_HID`s in
  `sys/dev/acpi/xhci_acpi.c` (`QCOM0304` SDM845 URS, `QCOM24B6` SDM850 URS)
  — Windows/ACPI laptops (Miix 630/Envy x2 class) with UEFI+ACPI firmware.
  SDM850 is **not** in the supported-hardware list either (`arm64.html` lists
  only SC7180, SC8280XP, X1E80100). No SDM845-phone support. None of this
  helps DT-only taimen (no ACPI, no QCOM0xxx HIDs).
- GENI drivers (`qcgeniqup`/`qciic`/`qcuart`/`qcgcc`) target SC7280+/X1E;
  MSM8998 predates GENI → **not reusable**. Reusable: GICv3, timer, PSCI,
  SPMI-PMIC skeleton, SCM/SMEM/SMP2P, UFSHCI core, DWC3/xHCI-SNPS, SMMU-v2 core.
- Linux-mainline note: **no `msm8998-google-taimen.dts` in mainline**
  (other 8998 boards only: MTP, OnePlus 5/5T, Xperia XZ1, Mi6, Fxtec Pro1,
  Miix 630, Envy x2, NovaGo). Taimen downstream DT unverified here — see Linux report.

## Cross-building from Linux/NixOS

- FAQ5: cross tools exist for bring-up but "not maintained for general use";
  documented flow is fully native OpenBSD (`config`/`make` in
  `compile/GENERIC.MP`, then `make build`).
- `Makefile.cross` still ships but assumes an **OpenBSD host** (BSD make,
  `/usr/...` paths, in-tree binutils-2.17). Native toolchain: base
  Clang/LLD + in-tree binutils + `config(8)`.
- **Implication:** don't plan `nix build` → OpenBSD kernel. Build host =
  OpenBSD/arm64 itself (native HW or `qemu-system-aarch64 -machine virt`
  VM on NixOS — practical inference, not upstream-documented), kernel-only
  iteration (`cd compile/<CFG> && make`) as inner loop; no full world needed.

## Uncertainties

1. Future-dated mirror — re-verify match strings at freeze time.
2. Linux DT as proxy for compatibles; taimen downstream DT (panel, touch IC,
   enabled PMIC children, `stdout-path`, fb node, reserved memory) unaudited.
3. Match ≠ works: `qcspmi` layout, `ufshci`/`xhci` firmware-powered pipes,
   `qcpmic` type gate, SMEM ownership — all untested on 8998 HW upstream.
4. SDM845/850 ACPI HIDs ≠ listed support.
5. No taimen UEFI assessed here (separate research).
6. `qcrng` on 8998: NO-evidence, not definitively NO.
7. Out-of-tree/ports 8998 efforts would not appear in-tree greps; none referenced.

## Sources

- https://www.openbsd.org/arm64.html · https://cdn.openbsd.org/pub/OpenBSD/snapshots/arm64/INSTALL.arm64 · `distrib/notes/arm64/hardware` · https://www.openbsd.org/faq/faq5.html · release(8)
- `sys/arch/arm64/conf/GENERIC`, `files.arm64`, `arm64/machdep.c`, `locore0.S`, `dev/mainbus.c`, `arm64/cpu.c`, `pmap.c`/`trap.c`/`exception.S`
- `sys/arch/arm64/stand/efiboot/{efiboot.c,exec.c,start.S,conf.c}` · `distrib/arm64/ramdisk/install.md`
- `sys/dev/fdt/{files.fdt,qc*.c,ufshci_fdt.c,xhci_fdt.c,simplefb.c,psci.c,pinctrl.c,dwpcie.c,sdhc_fdt.c}` · `sys/arch/arm64/dev/{ampintc,agintc,agtimer,smmu_fdt}.c` · `sys/dev/ofw/fdt.c`
- `Makefile.cross`, `share/mk/bsd.own.mk` · Linux ref (non-OpenBSD): torvalds/linux `msm8998.dtsi`, `pm8998.dtsi`
