# Driver compatibility matrix — taimen (MSM8998)

Columns: HW availability · Linux driver (maturity U=upstream/D=downstream/A=Android)
· OpenBSD today (match ≠ works) · Missing work · Firmware dep · Difficulty · Order.
Sources: `research/upstream-openbsd.md`, `research/linux-references.md`.

Difficulty: S small · M medium · L large · XL very large.

| Subsystem (compatible) | HW | Linux | OpenBSD today | Missing | FW dep | Diff | Order |
|---|---|---|---|---|---|---|---|
| GICv3 `arm,gic-v3` | Y | U `irq-gic-v3.c` | YES `agintc` | — | none | S | M3 |
| Arch timer `arm,armv8-timer` | Y | U `arm_arch_timer.c` | YES `agtimer` | — | none | S | M3 |
| PSCI `arm,psci-1.0` smc | Y | U generic | YES `psci` (smc) | Kryo280 part/errata in `cpu.c` | TZ/HYP | S | M3 |
| CPU Kryo280 `qcom,kryo280` | Y | U generic | PARTIAL (unnamed part) | id/errata entries | none | S | M3 |
| SCM `qcom,scm-msm8998` | Y | U `qcom_scm.c` | YES match `qcscm` | validate on HW | TZ | S | M3 |
| SMEM/SMP2P/TCSR-mutex/syscon | Y | U `smem.c`/`smp2p.c` | YES match | validate ownership | SMEM | S | M3 |
| SPMI arb `qcom,spmi-pmic-arb` | Y | U `spmi-pmic-arb.c` | PARTIAL `qcspmi` (v5 layout unverified) | HW validation/fix | PMIC arb | M | M3/M4 |
| PMIC core `qcom,spmi-pmic` (PM8998/PM8005/PMI8998) | Y | U `qcom-spmi-pmic.c` | PARTIAL `qcpmic` (type-gate) | pm8998 type handling | SPMI | M | M4 |
| PON `qcom,pm8998-pon` | Y | U `pm8941-pwrkey.c` | YES `qcpon` (only explicit 8998 string) | — | PMIC | S | M3 |
| PMIC GPIO `qcom,spmi-gpio` | Y (26/4/14) | U `pinctrl-spmi-gpio.c` | NO-practice `qcpmicgpio` bails (npins pm8350-only) | pm8998/8005/pmi8998 npins | SPMI | M | M4 |
| PMIC RTC `qcom,pm8941-rtc` | Y | U `rtc-pm8xxx.c` | NO `qcrtc` pmk8350 | driver | SPMI | S-M | M4 |
| PMIC PWM `qcom,pmi8998-lpg`, coincell | Y | U generic-ish | NO | driver | SPMI | M | M6 (backlight) |
| TSENS `qcom,msm8998-tsens`/`tsens-v2` | Y | U `tsens*.c` | YES match `qctsens` (sensor only) | validate | GCC/RPM refs | S | M4 |
| VADC/ADC-TM/RRADC/temp-alarm | Y | U `qcom-spmi-vadc.c` etc. | NO | driver(s) | SPMI | M | M4 (therm/batt) |
| TLMM `qcom,msm8998-pinctrl` | Y | U `pinctrl-msm8998.c` | NO `qcgpio` (no 8998) | TLMM driver + mux tables | none (pins FW-default) | M-L | M4 |
| GCC `qcom,gcc-msm8998` (+MM/GPU/CAM/DISP CC) | Y | U `gcc/mmcc/gpucc-msm8998.c` | NO `qcgcc` X1E-only | clock/reset/GDSC providers (minimal UART/USB/UFS first) | RPM refs | L | M3→M4 |
| GLINK-RPM + rpmcc/rpmpd | Y (RPM, not RPMh) | U `qcom_glink_*.c`,`clk-smd-rpm.c` | NO (no GLINK/RPM at all) | rpmsg/GLINK edge, rpmcc, rpmpd power domains | RPM FW (holds votes at handoff) | XL | M4 (critical path) |
| Regulators (RPM PM8998/PMI-BOB, PM8005 S1) | Y | U `qcom_smd-regulator.c`,`qcom_spmi-regulator.c` | NO (fixed/gpio only) | RPM+SPMI regulator drivers | RPM/GLINK | L | M4 |
| Serial `qcom,msm-uartdm-v1.4` (BLSP2-UART1 console; BLSP1-UART3 BT) | Y | U `msm_serial.c` | NO (GENI `qcuart` only) | UARTDM driver (console first) | GCC clock (ABL-on hack first) | M | M3 (first light) |
| I2C `qcom,i2c-qup-v2.2.1` (+SPI/BAM) | Y | U `i2c-qup.c`,`spi-qup.c`,`bam_dma.c` | NO (GENI `qciic` only) | QUPv2 I2C (+SPI/DMA) | GCC/BAM | L | M4/M6 (blocks touch/codec/charger) |
| UFS `qcom,msm8998-ufshc` + QMP-UFS-PHY | Y UFS2.1 2-lane | U `ufs-qcom.c`,`phy-qcom-qmp-ufs.c` | PARTIAL (UFSHCI core matches; clocks/PHY/ICE missing) | GCC clocks, QMP PHY, rails via RPM; ICE decision | RPM votes | L | M4 |
| USB DWC3 glue/core `qcom,dwc3`/`snps,dwc3` | Y | U `dwc3-qcom.c` | PARTIAL (`qcdwusb`+`xhci` match; host-only, no gadget) | GCC + QUSB2/QMP PHY + rails; gadget separate if needed | RPM votes | L | M4 |
| USB PHYs QUSB2/QMP-USB3 | Y (taimen HS-only downstream) | U `phy-qcom-qusb2/qmp-usb.c` | NO | PHY drivers | GCC/RPM | L | M4 |
| SDHCI `qcom,sdhci-msm-v4` | N on taimen (no slot) | U `sdhci-msm.c` | NO | skip | — | — | — |
| SMMU `qcom,msm8998-smmu-v2` | Y ×6+ | U `arm-smmu` legacy | NO match | DT `arm,smmu-v2` claim + 8998 quirks, validate | FW stream state | M-L | M4/M6 |
| PCIe `qcom,pcie-msm8998` | Y (unused) | U generic | NO `dwpcie` | skip initially | — | L | defer |
| Interconnect (BIMC/CNOC/…) | Y silicon | D `msm8998.c` ICC-RPM | NO | defer (GCC+rpmpd votes direct) | RPM | L | defer |
| Remoteprocs ADSP/SLPI/MSS (PAS) | Y (Hexagon) | U `qcom_q6v5_*.c` (+MDT) | NO `qcpas` (SC8280/X1E only) | PAS loader + FW blobs (`firmware-google-wahoo`) | TZ/SCM pills | L-XL | M6 |
| WiFi WCN3990 `qcom,wcn3990-wifi` | Y | U ath10k SNOC (+diag-router) | NO (no WCN3990; `qwx/qwz` PCIe only) | SNOC driver etc. — major | WLan FW/MSA mem | XL | M6 |
| BT WCN3990 `qcom,wcn3990-bt` (UART3) | Y | U `hci_qca.c` | NO | HCI-UART driver | supplies via RPM | M-L | M6 |
| Charger PMI8998 `qcom,pmi8998-charger` | Y (disabled upstream dtsi) | U `qcom_smbx.c` | NO | SMB2 driver | SPMI | L | M6 |
| Fuel gauge `qcom,pmi8998-fg` (+BCL) | Y | D `qcom_fg.c` | NO | FG driver + JEITA data (Android DT) | SPMI | L | M6 |
| USB-PD/Type-C `pmi8998_pdphy` | Y | A (downstream HS-periph only) | NO | PD PHY/Type-C mgr | PMI8998 | XL | defer |
| Display MDSS/DPU/DSI+DSC | Y (1440×2880 AMOLED) | U generic DPU/DSI; panel D | NO `qcdrm` SC8280/X1E | MDSS/DPU/DSI/DSC + panel sw43402/sw49408 (DCS vs WLED) | MMCC/RPM rails | XL | M6 |
| GPU Adreno 540.1 | Y | U drm-msm a5xx (zap FW) | NO | Adreno driver — separate large effort | GPUCC/RPM/PM8005 S1 | XL | M6+ |
| Touch STM-FTM4 / LG-SW49408 SPI | Y (rev-dep) | A/D (stmfts binds `st,stmfts` only; SW49408 none) | NO | both drivers + rev detect | I2C/SPI + rails | L | M6 |
| Audio LPASS/QDSP6 + WCD934x + TAS2557 | Y | D card; U QDSP6/codec parts | NO | LPASS card + codec/amp | ADSP remoteproc | XL | M6 |
| Camera CAMSS+CCI/OIS/EEPROM | Y | A (no upstream 8998 compat) | NO | new CAMSS+sensor drivers | CAMCC/RPM | XL | defer |
| Venus video | Y | U generic | NO | defer | — | L | defer |
| NFC/Fingerprint/Haptics/Easel | Y | A | NO | out of initial scope | — | — | defer/ignore |
| Coresight, QFPROM, RPM-stats | Y | U generic | NO/PARTIAL (`qe*` n/a) | defer (debug only if needed) | — | M | defer |

## Reading

- **First-light set (M3):** shim + UARTDM console (or shim-polled) + GICv3/timer/PSCI/SCM/SPMI/PON.
- **Critical path (M4):** GCC clocks → GLINK-RPM (rpmpd/rpmcc/regulators) + TLMM + QUPv2.
  Without RPM-GLINK there are no UFS/USB/WiFi rails — exactly pmOS's early `clk_ignore_unused` pain.
- **Usable system (M5):** UFS rootfs and/or USB-host networking + SMP.
- **Phone HW (M6):** display (DSC panel), touch (both revs), WCN3990 WiFi/BT, ADSP audio, battery/FG/charger.
- Match-only rows (`qcsmem/qcsmptp/qcscm/qctsens/syscon/qcmtx`) are hypotheses to test on HW, not support claims.
