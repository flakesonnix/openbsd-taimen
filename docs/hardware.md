# Hardware — Google Pixel 2 XL (taimen)

Status: desk research (Linux upstream/downstream + Android DT). All values
**[VERIFY ON DEVICE]** in Phase C (`docs/debugging.md`) before relying on them.
Full inventories: `research/linux-references.md`, `research/upstream-openbsd.md`.

## Identity (expected, to verify)

| Item | Expected value |
|---|---|
| Product / codename | Pixel 2 XL / `taimen` (family `wahoo`; sibling `walleye` = Pixel 2/HTC) |
| SoC | Qualcomm Snapdragon 835, platform MSM8998 (`TARGET_BOARD_PLATFORM=msm8998`) |
| `ro.board.platform` / DT compatible | `msm8998` / `google,taimen`, `google,wahoo`, `qcom,msm8998` |
| Bootloader | ABL (`LinuxLoader.efi`, EDK2 app in XBL), A/B slots, AVB 2.0 |
| `dtbo_idx` | 12 (per BoardConfig cmdline) **[VERIFY]** |

## SoC (MSM8998)

- **CPU:** 4× Kryo 280 Silver (A53-derived, cpu0–3, dmips 1024) + 4× Kryo 280
  Gold (A73-derived, cpu4–7 @`0x100+`, dmips 1536); all `qcom,kryo280`.
  PSCI 1.0 via SMC (`arm,psci-1.0`, `method="smc"`), idle retention/power-collapse.
  OpenBSD `cpu.c` names only Kryo 400/Oryon — 280 will show as unknown part **[PARTIAL]**.
- **GPU:** Adreno 540.1 (`0x05000000`), pre-GMU; GCC+GPUCC+rpmpd+PM8005 S1 rail. No OpenBSD driver.
- **DSPs:** Hexagon 680 ADSP/LPASS, SLPI sensors, MSS modem. ISP Spectra 180.
- **Memory:** DRAM at `0x80000000` (bootloader fills `/memory`); 4 GB LPDDR4X expected.
  Firmware carveouts (hyp/xbl/smem/tz/rmtfs/modem/adsp/venus/gpu/wlan…) — **consume ABL DTB**.
- **GIC/timer:** GICv3 (`0x17a00000`/`0x17b00000`), `arm,armv8-timer` — both generic in OpenBSD.

## Power/clock/interconnect (the hard part)

- **RPM-over-GLINK, NOT RPMh** (RPMh/cmd-db/AOP are SDM845+): RPM coprocessor
  via GLINK (`qcom,glink-rpm`) providing `rpmpd` (CX/MX/… power domains) and
  `rpmcc` (XO/RF/LN-BB clocks). **No OpenBSD GLINK/RPM stack exists** — largest single port item.
- GCC `qcom,gcc-msm8998` + MMCC/GPUCC (+CAMCC/DISPCC in Android), GDSC power domains.
  OpenBSD `qcgcc` matches X1E80100 only.
- Interconnect silicon (BIMC/CNOC/SNOC/MNOC/GNOC/A1/A2NOC) has **no upstream
  ICC nodes** (GCC+rpmpd votes direct); downstream adds ICC-RPM providers.
- **PMICs:** PM8998 (USID0/1, 26 GPIO, `pm8941-rtc`, PON `qcom,pm8998-pon`),
  PM8005 (S1=VDD_GFX single rail), PMI8998 (charger/FG/BCL/pdphy/LAB-IBB/LPG/WLED).
  SPMI arbiter `qcom,spmi-pmic-arb`. OpenBSD: SPMI/PON match, most children don't.
- **TLMM** `qcom,msm8998-pinctrl`, reserved GPIO `<0 4>,<81 4>`. No OpenBSD driver.

## Storage / USB / serial

- **UFS 2.1**, 2-lane: `ufshc@0x01da4000` (`qcom,msm8998-ufshc`/`qcom,ufshc`/`jedec,ufs-2.0`),
  QMP PHY `qcom,msm8998-qmp-ufs-phy`; rails l20/l26/s4 (+phy l1/l2). OpenBSD UFSHCI core
  matches; clocks/PHY/regulators missing. ICE (inline crypto) — scope decision TBD.
  Exact gear rate unknown from DTS. No microSD on taimen (SDHCI unused).
- **USB:** dual-role DWC3 (glue `qcom,msm8998-dwc3` + `snps,dwc3`), separate
  QUSB2 UTMI + QMP-USB3 PHYs, GCC clocks, `USB_30_GDSC`. Downstream taimen runs
  **HS-peripheral only** (SS PHY dropped, Type-C mux unresolved). OpenBSD: host-only
  (no gadget driver); `qcdwusb`+`xhci` match partially.
- **Serial:** BLSP2 UART1 `serial@c1b0000` (`qcom,msm-uartdm-v1.4`, 19.2MHz) = console
  @115200n8; BLSP1 UART3 = WCN3990 BT @3.2Mbaud. Physical access via **USB-C Android
  Debug Cable (cereal)** — SuzyQ does **not** work on Pixel 2; no documented test pads
  ("8727" claim unverified). No OpenBSD UARTDM driver (GENI `qcuart` ≠).
- **Buses:** BLSP QUPv2 I2C/SPI/BAM (2×BLSP ×6+6) — **not GENI/QUPv3**. No OpenBSD drivers.

## Display / touch / radio / audio / cameras

- **Display:** DPU + DSI0 (4 lanes, 10nm PHY), **DSC 1.1 mandatory** for
  1440×2880@60 cmd-mode AMOLED. Panels: LG **sw43402** (DCS backlight) /
  **sw49408** (WLED) by variant. Downstream panel driver only; no OpenBSD MDSS.
  HDMI-TX in SoC, not wired on taimen.
- **Touch (rev-dependent!):** STM FTM4 (`stm,ftm4_fts` I2C5) **or** LG SW49408
  (`lge,sw49408` SPI5) selected by DTBO overlay/board rev. Must detect both.
- **WiFi/BT:** WCN3990 (`qcom,wcn3990-wifi` SNOC ath10k; BT `qcom,wcn3990-bt`
  over UART3). Linux drivers exist upstream; pmOS wiki blank (need diag-router).
  No OpenBSD WCN3990 driver (`qwx`/`qwz` are PCIe cards only).
- **Audio:** LPASS/QDSP6 + WCD934x codec (Tavil; SPI in Android) + TAS2557 amp.
  Downstream-only card driver. No SLIMbus/SoundWire nodes upstream.
- **Cameras:** Spectra 180 CAMSS — **no upstream 8998 compatible**; sensor P/Ns
  not in DTS (IMX362/IMX179 commonly reported, unverified). Android vendor only.
- **Extras (Android-only):** NFC (`nxp,pn81a`+`qcom,nq-nci`), fingerprint
  (`fpc,fpc1020`), haptics (`ti,drv2624`), Easel PVC (`brcm,bcm15602`), PMI8998
  fuel-gauge (JEITA, 3620 mAh cell `lge_blt35_*`) + SMB138x parallel charger +
  USB-PD pdphy. All out of initial scope.

## SMMU / firmware

Qualcomm SMMUv2 per master (apps/GPU/MMSS/Venus/LPASS/ANoC for MSS/WCN3990) —
OpenBSD `smmu_fdt` matches none (`arm,smmu-v2` claim + quirks needed).
SCM (`qcom,scm-msm8998`) and PSCI-SMC both ride TZ/HYP; hyp present on 8998.
pmOS notes `clk_ignore_unused` needed early + pstore corruption on cold reboot.
