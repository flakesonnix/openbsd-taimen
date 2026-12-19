# Linux references — MSM8998 / taimen hardware inventory

Sources fetched 2026-12-19: torvalds/linux master DTS, msm8998-mainline +
calebccff downstream forks, Android wahoo 4.4 kernel (googlesource/GrapheneOS
mirror), postmarketOS wiki (Wayback 20241225074702; live wiki Anubis-blocked)
+ pmaports clone.

> **Critical correction:** `msm8998-google-taimen.dts` /
> `msm8998-google-wahoo.dtsi` do **NOT exist in torvalds/linux master**
> (verified by contents listing: only `msm8998.dtsi`, `pm8005.dtsi`,
> `pm8998.dtsi`, `pmi8998.dtsi` + MTP/OnePlus5/5T/Yoshino/sagit/Pro1/NovaGo/
> Envy x2/Miix 630 boards). Taimen DT exists only downstream:
> **msm8998-mainline/linux branch `taimen/stable`** (5.12 base,
> `b12624801` 2021-03-05, `8b054d60` cleanup 2021-05-17) and
> **calebccff/linux-wahoo** (`taimen-5.10-panel`, `taimen/stable`, …).
> Any taimen DTS for OpenBSD must be ported from those, not cherry-picked.

## Upstream SoC DT (`msm8998.dtsi`, ~3400 lines)

| Block | Compatible(s) | Notes |
|---|---|---|
| Root/memory | `qcom,msm-id=<292 0>`; memory `0x80000000` (bootloader fills) | |
| Reserved mem | `qcom,rmtfs-mem` (rmtfs only); hyp/xbl/smem/tz/adsp/mpss/venus/mba/slpi/gpu/wlan_msa… | downstream sizes differ — use ABL DTB |
| CPUs | `qcom,kryo280` ×8 (cpu0–3 @0x0–3 Silver dmips1024, cpu4–7 @0x100–103 Gold dmips1536), `psci` `arm,psci-1.0` method `smc` | idle: retention `0x2` / power-collapse `0x40000003` |
| SCM | `qcom,scm-msm8998`, `qcom,scm` | TZ calls; no RPM-char/AOP |
| RPM/GLINK | `qcom,msm8998-rpm-proc`/`qcom,rpm-proc` → `qcom,glink-rpm` → `qcom,rpm-msm8998`/`qcom,glink-smd-rpm`; `qcom,rpmcc-msm8998`; `qcom,msm8998-rpmpd` (OPP RETENTION…TURBO_PLUS) | **RPM-over-GLINK, not RPMh**; APCS mailbox, SPI168 |
| SMEM/SMP2P | `qcom,smem` (tcsr_mutex 3), `qcom,smp2p` (SPI158…) | |
| Timer/GIC | `arm,armv8-timer`; `arm,gic-v3` GICD `0x17a00000`, GICR `0x17b00000` ×8 stride `0x20000`, PPI9 | |
| GCC | `qcom,gcc-msm8998` (GDSCs: UFS, USB3, LPASS, MDSS via MMCC…) | `soc` is `simple-bus`; **no icc nodes upstream** |
| QFPROM/TSENS | `qcom,msm8998-qfprom`, `qcom,msm8998-tsens`/`qcom,tsens-v2` | `qusb2_hstx_trim` nvmem |
| SMMUv2 ×6+ | `qcom,msm8998-smmu-v2`, `qcom,smmu-v2` (anoc1/2, adreno, mmss, venus, lpass_q6) | **SMMUv2, not v3** |
| PCIe | `qcom,pcie-msm8998`, `qcom,msm8998-qmp-pcie-phy` | present, unused on taimen |
| UFS | `ufshc@1da4000`: `qcom,msm8998-ufshc`,`qcom,ufshc`,`jedec,ufs-2.0`; `qcom,msm8998-qmp-ufs-phy` | §5 detail in hardware.md |
| TCSR | `qcom,tcsr-mutex`; `qcom,msm8998-tcsr`,`syscon` | hwlock + USB3 tcsr-reg |
| TLMM | `qcom,msm8998-pinctrl` (122+ GPIO; reserved `<0 4>,<81 4>` board-level) | |
| Remoteprocs | MSS `qcom,msm8998-mss-pil`, ADSP `qcom,msm8998-adsp-pas` (Hexagon 680), SLPI `qcom,msm8998-slpi-pas` | PAS/MDT firmware |
| GPU | `qcom,adreno-540.1` (`0x05000000`, IRQ300), `qcom,msm8998-gpucc`; OPPs via rpmpd + PM8005 S1 | pre-GMU, zap FW |
| Coresight | `arm,coresight-*`, stm/etm/tmc | MTP only |
| SPMI | `qcom,spmi-pmic-arb` (`spmi_bus@800f000`, SPI326) | |
| USB3 | glue `qcom,msm8998-dwc3`/`qcom,dwc3`; core `snps,dwc3` (quirks: dis_u2_susphy, dis_enblslpm, parkmode-disable-ss, has-lpm-erratum); PHYs `qcom,msm8998-qmp-usb3-phy`, `qcom,msm8998-qusb2-phy` | separate PHYs, not combo |
| SDHCI | `qcom,msm8998-sdhci`, `qcom,sdhci-msm-v4` | taimen: no microSD, unused |
| BLSP QUPv2 | I2C `qcom,i2c-qup-v2.2.1`, SPI `qcom,spi-qup-v2.2.1`, UART `qcom,msm-uartdm-v1.4`/`qcom,msm-uartdm`, BAM `qcom,bam-v1.7.0` (BLSP1+BLSP2) | **QUPv2, not GENI/QUPv3**; BLSP2-UART1=console, BLSP1-UART3=BT |
| MMSS | `qcom,mmcc-msm8998`; `qcom,msm8998-mdss`, `qcom,msm8998-dpu`; DSI `qcom,msm8998-dsi-ctrl`, PHY `qcom,dsi-phy-10nm-8998`; HDMI unused on taimen | |
| Venus | `qcom,msm8998-venus` (+enc/dec) | |
| APCS | `qcom,msm8998-apcs-hmss-global` | mailbox + timer-mem |
| WiFi | `qcom,wcn3990-wifi` (`wifi@18800000`, SNOC, SMMU anoc2, SPI413–425 subset) | ath10k |

Absent upstream: `icc/interconnect`, `rpmh/cmd-db/aoss`, `slimbus/soundwire`
nodes, `camss`, `ipa`, `geni-se`, Type-C/pdphy, fuel-gauge/battery, panel/
touch/camera-sensor nodes, SoC thermal zones (PMIC zones only).

## PMIC DT (upstream `pm8998.dtsi`/`pm8005.dtsi`/`pmi8998.dtsi`)

Note upstream naming is `pm8005.dtsi` etc., not `msm8998-pm8005.dtsi`
(Android naming).

- **PM8998** (`qcom,pm8998` USID0; lsid1 regulators via RPM): `qcom,pm8998-pon`
  + `qcom,pm8941-pwrkey` (+resin disabled), `qcom,spmi-temp-alarm` (105/125°C),
  `qcom,pm8998-coincell` (disabled), `qcom,spmi-adc-rev2` (die_temp),
  `qcom,spmi-adc-tm-hc` (disabled), `qcom,pm8941-rtc`, `qcom,pm8998-gpio`/`qcom,spmi-gpio` (26 GPIO).
- **PM8005** (`qcom,pm8005`): temp-alarm (105/125/145°C), `qcom,pm8005-gpio` (4),
  lsid1 regulators `qcom,pm8005-regulators` — single out `s1`=VDD_GFX (board-defined).
- **PMI8998** (`qcom,pmi8998`): lsid0 `qcom,pmi8998-charger` (**disabled in dtsi**;
  SMB2-class), `qcom,pmi8998-gpio` (14), `qcom,pmi8998-rradc`; lsid1
  `qcom,pmi8998-lab-ibb` (unused on taimen — panel uses `dsi_panel_pwr_supply_no_labibb`),
  `qcom,pmi8998-lpg` PWM (disabled), flash-led (disabled), WLED (disabled in dtsi;
  taimen sw49408 uses WLED, sw43402 uses DCS backlight).
- **No FG/BCL/pdphy nodes upstream** (Android-only).

## Downstream taimen/wahoo (porting source)

`msm8998-google-taimen.dts` (13 lines): `model="Google Pixel 2 XL"`,
`compatible="google,taimen","google,wahoo","qcom,msm8998"`, includes
`msm8998-google-wahoo.dtsi` (363 lines, Caleb Connolly 2020).

Enabled on wahoo: `blsp1_uart3`+BT (`qcom,wcn3990-bt`, s4/l7/l17/l25, 3.2Mbaud;
**no serial alias/stdout-path, blsp2_uart1 NOT enabled** — gap); `qusb2phy`
(l12/l24); ADSP/SLPI remoteprocs (firmware `qcom/pixel2/{adsp.mdt,slpi_v2.mdt}`;
MSS firmware names only, no `status="okay"` → modem disabled); RPM regulators
`qcom,rpm-pm8998-regulators` (full rail map incl. UFS l20/l26/s4, WiFi
l5/l7/l17/l25, USB l1/l2/l24) + `qcom,rpm-pmi8998-regulators` BOB;
`pm8005` s1 always-on hack; TLMM reserved `<0 4>,<81 4>`; USB3 okay but
`phys=<&qusb2phy>` only, `maximum-speed="high-speed"`, `dr_mode="peripheral"`,
`qcom,select-utmi-as-pipe-clk` ("doesn't seem to work in superspeed… force
peripheral until Type-C hooked up"); UFS vcc=l20/vccq=l26/vccq2=s4,
phy vdda-phy=l1/vdda-pll=l2/vddp-ref=l26 always-on; WiFi okay;
`ramoops@a1810000` 2 MiB; `vph_pwr` fixed regulator.

Not enabled in stable wahoo: display/GPU (panel branch `taimen-5.10-panel`
adds MDSS/DSI + `lge,sw43402` panel driver — still no touch/GPU), touch,
cameras, audio/LPASS codec, battery/FG/charger, Type-C, NFC, fingerprint,
haptics, sensors, console UART.

Firmware: `gitlab.com/msm8998-mainline/firmware-google-wahoo`
(`qcom/pixel2/{adsp.mdt,mba.mbn,modem.mdt,slpi_v2.mdt}` + WiFi/BT blobs).

## Linux driver maturity (summary — full table in driver-matrix.md)

Legend: **U**=upstream generic (proven on other 8998 boards), **D**=
downstream fork only, **A**=Android vendor only.

- **U, boots:** PSCI/cpuidle, GICv3, arch timer, SCM, GLINK-RPM+rpmpd/rpmcc,
  SMEM/SMP2P, GCC/MMCC/GPUCC (`clk_ignore_unused` needed early per pmOS),
  TLMM, SPMI-arb, PMIC GPIO/MPP, PON pwrkey, PMIC RTC, VADC/temp-alarm/TSENS,
  RPM+SPMI regulators, UFS host (`ufs-qcom.c`) + QMP-UFS-PHY, DWC3 glue/core
  (taimen downstream: HS-peripheral only), QUP UART/I2C/SPI+BAM, SDHCI (unused),
  remoteproc PAS generic, WCN3990 WiFi ath10k-SNOC driver (+diag-router needed)
  / BT hci_qca (nodes enabled downstream, pmOS wiki blank), Adreno 540 drm-msm
  a5xx generic (not enabled on taimen stable), DPU/DSI generic (panel missing),
  Venus generic, PMI8998 charger (`qcom_pmi8998_charger`→`qcom_smbx`).
- **D only:** interconnect ICC-RPM (`msm8998.c`), panel `panel-lg-sw43402.c`,
  audio card `msm8998.c`/`lpass-msm8998.c` (+generic QDSP6/WCD934x upstream),
  fuel gauge `qcom_fg.c` (`qcom,pmi8998-fg`).
- **A only:** touch (see below), CAMSS 8998 (`qcom,msm8998-camss` absent upstream;
  sensors unnamed in DTS — IMX362/IMX179 commonly reported, **unverified**),
  USB-PD pdphy, NFC (`qcom,nq-nci` vendor), fingerprint (`fpc,fpc1020`), Easel PVC.
- Touch rev-dependent: STM FTM4 (`stm,ftm4_fts` I2C5 0x49; upstream `stmfts.c`
  binds only `st,stmfts`) vs LG SW49408 (`lge,sw49408` SPI5; no driver found).
  DTBO overlays select per board rev. **OpenBSD must detect/cover both.**
- Panel: LG sw43402/sw49408, 1440×2880 DSC cmd-mode AMOLED (slice 720×16 /
  1440×160); BL via DCS (max225) vs WLED (max4095) by variant.

## postmarketOS status (taimen) — stale/unmerged

Wayback wiki (edited 2024-04-03): Category **testing**, Mainline **partial**,
pmOS kernel 5.10-rc2, maintainer Caleb. Verbatim: **Flashing Works, USB
Networking Works, Battery Broken, Screen Broken**; storage/touch/3D/audio/
camera/WiFi/BT/GPS/NFC/calls/sensors/haptics blank. *"Boots Mainline with
basic DTS support, USB networking enough to get to a shell. `clk_ignore_unused`
needed…"* UFS partition map listed (enumeration works).

Current pmaports: **no `device-google-taimen` package** in main/community/
testing; only `soc-qcom-msm8998` + `linux-postmarketos-qcom-msm8998` (6.0, for
OnePlus et al.). Taimen pmOS = 5.10-era testing target, not installable today.
pmOS proof value: ABL→mainline kernel+initramfs→USB-gadget shell works on taimen.

## Android kernel reference (wahoo 4.4)

`kernel/msm` branch `android-msm-wahoo-4.4-android10-qpr2`. Taimen (LG) DTS in
`arch/arm64/boot/dts/lge/`: `msm8998-taimen*.dtsi` (pinctrl/misc/pm/panel/sound/
connectivity/nfc/hdmi/touch/fingerprint/camera/easel/led/haptics/usb),
`dsi-panel-sw43402/sw49408-…dtsi`, battery `lge_blt35_{lgc,tocad}_3620mah.dtsi`
(3620 mAh), DTBO overlays `overlay-taimen-rev-{0,1_0,a,b,c,d,e}.dts` on base
`msm8998-v2*.dtb`. Walleye (HTC) equivalents in `dts/htc/`.

Deltas vs mainline: vendor `msm8998-{blsp,bus,camera,sde,sde-display,gpu,audio,
wcd,wsa881x,pinctrl,ion,vidc,pm,smp2p}.dtsi`, GDSC nodes, SMD-RPM char
regulators, PIL remoteproc naming, MDSS panel descriptors (vs drm_panel),
`ufs_ice`, JEITA FG + BCL + pdphy Type-C PD (5V/9V-3A DRP) + SMB138x parallel
charger, slim_aud Tavil card + TAS2557 amp, QUSB/SSPHY init-seq pokes,
`ramoops/crash_fb/bootlog/htc,bldr_log`, Easel carveout, various vendor nodes.
Use Android DT as data source (rails, pins, panel params), not as driver template.

## MSM8998 specifics (corrections)

- CPU: 4× Kryo280 Silver (A53-derived, cpu0–3) + 4× Kryo280 Gold (A73-derived,
  cpu4–7); all nodes `qcom,kryo280`, distinguished by reg/cluster only.
- GPU Adreno **540.1**, pre-GMU: GCC+GPUCC+rpmpd VDDMX+PM8005 S1 (!always-on hack).
- DSPs: Hexagon 680 (ADSP/LPASS), SLPI, MSS modem. ISP Spectra 180 (CAMSSv2,
  no upstream 8998 compatible). Audio: LPASS+QDSP6+WCD934x Tavil (SPI in Android,
  SLIMbus elsewhere) + TAS2557 amp.
- QUPv2/BLS​P (not GENI — GENI arrives SDM845). **No RPMh/AOP/cmd-db** (SDM845+);
  RPM-over-GLINK `rpmpd`/`rpmcc` is the path. ICC silicon exists but upstream
  exposes no nodes (GCC+rpmpd votes direct); downstream adds ICC-RPM.
- SMMU: Qualcomm SMMUv2 per master (`arm-smmu` legacy driver; "TLBI" = TLMM +
  SMMU TLB maintenance). Display: DPU1 + DSI0 (taimen, 4 lanes) + DSC 1.1
  mandatory for 1440×2880@60 cmd-mode; HDMI in SoC, not wired on taimen.

## UFS 2.1 / USB DWC3 detail

- **UFS:** `ufshc@0x01da4000` IRQ SPI265, `lanes-per-direction=<2>`, clocks
  GCC_UFS_AXI/AGGRE1_UFS_AXI/UFS_AHB/UFS_UNIPRO_CORE + RPM LN_BB_CLK1 + symbol
  clocks, reset `GCC_UFS_BCR`, power `&gcc UFS_GDSC`. PHY `qmp-ufs-phy`
  (refs LN_BB_CLK1/GCC_UFS_PHY_AUX/GCC_UFS_CLKREF). Taimen UFS 2.1 2-lane
  (gear ≤3 class — exact gear not in DTS, **unknown**). Rails: vcc=l20 2.95V,
  vccq=l26 1.2V, vccq2=s4 1.8V, vdda-phy=l1 0.875V, vdda-pll=l2 1.2V.
  ICE present in Android+upstream driver (`ufs-qcom-ice.c`), no ICE node in
  upstream/taimen dtsi — FDE scope decision for OpenBSD.
- **USB:** glue `qcom,msm8998-dwc3` + core `snps,dwc3`; clocks
  GCC_CFG_NOC_USB3_AXI/USB30_MASTER(120MHz)/AGGRE1_USB3_AXI/USB30_SLEEP/
  MOCK_UTMI(19.2MHz); IRQs SPI180/347/243 + core SPI131; power `USB_30_GDSC`.
  Separate PHYs: UTMI `qusb2phy@c012000` + SS `qmp-usb3-phy@c010000`
  (tcsr-reg `0xb244`). Downstream taimen: HS-peripheral only (SS PHY dropped,
  Type-C mux unresolved) → expect HS gadget/host first for OpenBSD.

## Serial console — cereal cable, not test pads

- Console UART: BLSP2 UART1 (`serial@c1b0000`, 19.2MHz) — MTP `serial0`,
  Android `uartblsp2dm1 status="ok"` + `uart_console_active` pinctrl.
  BLSP1 UART3 = WCN3990 BT HCI @3.2Mbaud, not console.
- **No exposed header/test-points documented** (unlike OnePlus 6 TX pad).
  Documented access = **USB-C "Android Debug Cable" (cereal scheme)**:
  pmOS wiki + `github.com/Peter-Easton/android-debug-cable-howto`,
  Google `github.com/google/usb-cereal`; tested with `google-taimen`.
  **SuzyQ/SuzyQable does NOT work for Pixel 2 SoC UART** — do not procure.
  Claim "8727" test-point: **unverified, no source** — do not document as fact.
- Fallbacks: USB DWC3 HS gadget (pmOS shell), ramoops/pstore (corrupts across
  cold reboot per pmOS), ABL log. For OpenBSD: cereal cable = primary console.

## Porting watch-outs / unknowns

- `clk_ignore_unused` → fragile unused-clock/GDSC handling early; PM8005 S1
  always-on hack; `gpio-reserved-ranges <0 4>,<81 4>`; reserved-memory sizes
  differ Android vs wahoo (use downstream wahoo / ABL DTB values).
- Unknowns: camera sensor P/Ns; UFS gear rate; exact paths in newest master
  for `qcom-poweroff`/`qcom_hwspinlock`/`sdhci-msm`/`tas2557`/A540-zap/DSI
  files (renames/429s); post-6.1 msm8998-mainline taimen status.

## Key URLs

- Upstream: https://github.com/torvalds/linux/blob/master/arch/arm64/boot/dts/qcom/msm8998.dtsi · `msm8998-mtp.dts` · `pm8998.dtsi` · `pm8005.dtsi` · `pmi8998.dtsi`
- Downstream: https://gitlab.com/msm8998-mainline/linux (branch `taimen/stable`) · https://github.com/calebccff/linux-wahoo · https://gitlab.com/msm8998-mainline/firmware-google-wahoo · https://mainline.space/
- pmOS: https://wiki.postmarketos.org/wiki/Google_Pixel_2_XL_(google-taimen) (Wayback 20241225074702) · https://gitlab.com/postmarketOS/pmaports
- Android: https://android.googlesource.com/kernel/msm/+/android-msm-wahoo-4.4-android10-qpr2 · https://github.com/GrapheneOS-Archive/kernel_google_wahoo
- Serial: https://wiki.postmarketos.org/wiki/Serial_debugging:Cable_schematics#Google_Pixel_.22Android_Debug_Cable.22 · https://github.com/Peter-Easton/android-debug-cable-howto · https://github.com/google/usb-cereal
