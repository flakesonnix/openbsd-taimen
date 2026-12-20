# SDHCI-MSM glue scoping — MSM8998 SDCC2 (research only, no code)

Status: **READ-ONLY research.** Owns only this file. Scope is
completeness only: taimen has no SD slot, so the verdict is DEFER
(§4). Sources: OpenBSD 8.0 tree `/tmp/opencode_a1/src/sys`
(`sdhc_fdt.c` v1.23, `sdhc.c`/`sdhcvar.h`, `files.fdt`, arm64
GENERIC/RAMDISK), upstream Linux `sdhci-msm.c` (torvalds/master,
fetched) + `msm8998.dtsi`, Android wahoo 4.4 DT/driver (host tree
`/tmp/opencode/android-wahoo/`), factory taimen DTB
(`/tmp/opencode/taimen-dtb/taimen-base.dts`), in-repo
`kernel/{TAIMEN,TAIMENRD,qc8998gcc.c,qc8998tlmm.c}` +
`docs/{hardware,driver-matrix}.md`, `research/{ufs-plan,linux-references,rpm-glink-plan}.md`.
Items needing slot-equipped MSM8998 hardware are **[VERIFY ON HW]**.

## TL;DR verdict

1. **DEFER. Do not add config lines, do not write glue for taimen.**
   The phone has no microSD slot (`docs/hardware.md:48`,
   `docs/driver-matrix.md:34` "skip"), stock firmware ships the
   only SDHCI node `status="disabled"`, and root storage is UFS,
   not SD/eMMC (`research/ufs-plan.md`). SDHCI buys nothing.
2. OpenBSD 8.0 `sdhc_fdt.c` matches **no** Qualcomm compatible
   (`sdhc_fdt.c:130-138`: Arasan/BCM/Marvell only), so even the
   stock GENERIC config lines are inert on MSM8998 today.
3. The node that exists is **SDCC2** (`mmc@c0a4900`,
   `qcom,msm8998-sdhci` + `qcom,sdhci-msm-v4`), a 4-bit SD-card
   controller. There is **no SDCC1/eMMC SDHCI on MSM8998** — see
   the GCC_SDCC1 correction in §2.1. Storage is UFS; the eMMC
   SDHCI+ICE path (§3.3) is silicon-absent here, not just unimplemented.
4. A future tiered glue is scoped in §3 (Tier 0 ≈ match-string +
   `core`-window map + POR writes, legacy speeds only; Tier 2 =
   `pwr_irq` power sequencing + DLL tuning). Revisit trigger is a
   slot-equipped MSM8998 board (Sony Yoshino, Fxtec Pro1 enable
   `&sdhc2`), never taimen itself.

## 1. The hardware node (what would have to attach)

Upstream `msm8998.dtsi:2268-2282` (identical in the local
msm8998-mainline tree) defines exactly one SDHCI node:

```
sdhc2: mmc@c0a4900 {
	compatible = "qcom,msm8998-sdhci", "qcom,sdhci-msm-v4";
	reg = <0x0c0a4900 0x314>, <0x0c0a4000 0x800>;
	reg-names = "hc", "core";
	interrupts = <GIC_SPI 125 IRQ_TYPE_LEVEL_HIGH>,
		     <GIC_SPI 221 IRQ_TYPE_LEVEL_HIGH>;
	interrupt-names = "hc_irq", "pwr_irq";
	clock-names = "iface", "core", "xo";
	clocks = <&gcc GCC_SDCC2_AHB_CLK>,
		 <&gcc GCC_SDCC2_APPS_CLK>,
		 <&rpmcc RPM_SMD_XO_CLK_SRC>;	/* local tree: <&xo> */
	bus-width = <4>;
	status = "disabled";
};
```

Factory taimen DTB agrees and adds nothing: `sdhc_2: sdhci@c0a4900`,
`compatible="qcom,sdhci-msm"`, `reg=<0xc0a4900 0x314 0xc0a4000 0x800>`,
`status="disabled"` (`taimen-base.dts:4044-4063`); the DTBO12
overlay has no sdhci node at all. No board file enables it for
taimen/wahoo. By contrast Android MTP (`msm8998-mtp.dtsi:74-92`)
turns it on with `vdd-supply=<&pm8998_l21>` (2.95–2.96 V),
`vdd-io-supply=<&pm8998_l13>` (1.808/2.96 V), `pinctrl-0/1 =
sdc2_{clk,cmd,data,cd}_{on,off}`, `cd-gpios=<&tlmm 95 1>`,
`qcom,clk-rates=<400000 … 200000000>`, speeds SDR12–SDR104.
Mainline Sony Yoshino (`msm8998-sony-xperia-yoshino.dtsi:750-752`)
and Fxtec Pro1 (`msm8998-fxtec-pro1.dts:977-979`) do
`&sdhc2 { status="okay"; cd-gpios=<&tlmm 95 …>; }` — note the
**opposite CD polarity** between the two, so CD handling cannot be
copied blind. None of this board-level wiring exists for taimen
because no connector/pins are routed to a slot.

### 2.1 Correction: GCC_SDCC1 does not exist on MSM8998

`include/dt-bindings/clock/qcom,gcc-msm8998.h` defines only:

| clock ID | macro | reset ID |
|---|---|---|
| 101 | `GCC_SDCC2_AHB_CLK` | 14 `GCC_SDCC2_BCR` |
| 102 | `GCC_SDCC2_APPS_CLK` | |
| 103 | `GCC_SDCC4_AHB_CLK` | 15 `GCC_SDCC4_BCR` |
| 104 | `GCC_SDCC4_APPS_CLK` | |

No `GCC_SDCC1_*` anywhere (`gcc-msm8998.c` has SDCC2/SDCC4 RCG
sources only). "SDCC1 = eMMC" is the pattern on SoCs that put
eMMC behind SDHCI (SDM845 etc.); MSM8998 replaced that slot with
UFSHCI. SDCC4 has GCC clocks but **no DT node/consumer** in any
8998 DTS checked — unclaimed silicon, not a feature to scope.
Any future work here is SDCC2 clocks (101/102) + `xo`, full stop.

## 2. OpenBSD 8.0 side: `sdhc_fdt.c` as-is

Driver plumbing already exists generically:
`sys/conf/files:488-490` (`device sdhc: sdmmcbus`, `dev/sdmmc/sdhc.c`)
and `sys/dev/fdt/files.fdt:245-246` (`attach sdhc at fdt with
sdhc_fdt`) are upstream. Arm64 GENERIC/RAMDISK carry the config
lines (`GENERIC:95-96`, `RAMDISK:81-82`):

```
sdhc*		at fdt?
sdmmc*		at sdhc?
```

TAIMEN/TAIMENRD have neither line (grep-verified) — adding them
today would compile the driver but attach nothing (no match, §2.1
below), so they must not land ahead of glue.

`sdhc_fdt_match()` (`sdhc_fdt.c:125-138`) accepts only
`arasan,sdhci-5.1`, `arasan,sdhci-8.9a`, `brcm,bcm2711-emmc2`,
`brcm,bcm2712-sdhci`, `brcm,bcm2835-sdhci`,
`marvell,armada-3700-sdhci`, `marvell,armada-ap806-sdhci`,
`marvell,armada-cp110-sdhci`. No `qcom,*`. (The RK3399 block at
`:208` is not in match either — it keys off a fallback
`arasan,sdhci-5.1` compatible in that DT; MSM8998 DTs have no
such fallback string to lean on.)

`sdhc_fdt_attach()` (`:140-337`) generic flow, and where MSM
breaks it:

| attach step (8.0) | MSM8998 requirement | gap |
|---|---|---|
| map `fa_reg[0]` only (`:159-163`) | also map `reg[1]` "core" 0x800 window at `0xc0a4000` — all vendor regs (DLL, PWRCTL, HC_MODE) live there | **map reg1** |
| `pinctrl_byname(node,"default")` (`:165`) | `active`/`sleep` states (`sdc2_*_on/off`), sleep on suspend | glue must select by name; DT states don't exist for taimen |
| `clock_set_assigned/enable_all`, `reset_deassert_all` (`:167-169`) | iface+core+xo enable; core rate must vary 400 kHz–200 MHz | framework OK for enable; rate needs `clock_set_frequency_idx` (`ofw_clock.h:39`) from a `bus_clock` hook — in-repo `qc8998gcc` v0 only dummy-enables IDs<190 incl. 101/102 (`kernel/qc8998gcc.c:63-97`), so real SDCC2 branches are a prerequisite |
| one `fdt_intr_establish(IPL_BIO)` (`:171-176`) | **two** IRQs: `hc_irq` 125 + threaded `pwr_irq` 221 (PWRCTL bus/IO transitions, waited on synchronously, 5 s timeout in Linux) | **second IRQ + waiter** |
| `sdhci-caps-mask/caps` DT override (`:178-179`) | caps come from vendor `core_vendor_spec_capabilities0` + quirks (below) | capmask-only is partly enough for Tier 0 |
| cd-gpios if present/removable (`:181-187`), `card_detect` hook | `cd-gpios=<&tlmm 95>` — a TLMM special-function pin (SDC2_CLK/CMD/DATA/CD are the shared-register pins 150–153 class, `kernel/qc8998tlmm.c:76-81`: noted, **not implemented**) | depends on TLMM special-function support |
| `regulator_enable(vmmc)` only (`:328-329`) | vmmc (L21-class) + vqmmc (L13-class) with 1.8/3.3 V **switching** | generic `sdhc_signal_voltage` flips one bit + 5 ms (`sdhc.c:825-860`); MSM needs PWRCTL sequence + `regulator_set_voltage` (API exists, `ofw_regulator.h:46`, used at `sdhc_fdt.c:286` for Marvell only) |
| `sdhc_host_found(...,1,capmask,capset)` (`:331-332`) | `sc_clkbase` must be supplied (Linux quirk `CAP_CLOCK_BASE_BROKEN`: caps base-clock field is garbage) | set from DT/OPP max (200 MHz) **[VERIFY on HW]** |

Generic core limits that bound what Tier 0 can advertise:
`sdhc_host_found` maps caps to only 4-bit/DMA/HS/DDR52
(`sdhc.c:~415-438`); SDR50/SDR104/HS200 `SMC_CAPS_*` exist
(`sdmmcvar.h:198-203`) but are never set from SDHC caps, and
`sdhc_functions` (`sdhc.c:125-138`) has **no `execute_tuning`**
slot filled (field exists, `sdmmcchip.h:49`; Amlogic fills its
own at `amlmmc.c:194`) — so UHS timings that call
`sdmmc_chip_execute_tuning` (`sdmmc_mem.c:735`) would deref NULL
if ever advertised through this core. `sdhc_bus_clock`
(`sdhc.c:686-770`) is a fixed-`clkbase` divider model with only
DDR50 special-cased — the opposite of Linux MSM's rate-set model.

## 3. Linux `sdhci-msm.c` (upstream) vs the above

`qcom,sdhci-msm-v4` selects `sdhci_msm_mci_var` (MCI register
layout): vendor offsets in the separate `core` window
(`core_mci_version 0x50`, `core_generics 0x70`, `core_hc_mode
0x78`, `core_pwrctl_* 0xdc/0xe0/0xe4/0xe8`, `core_dll_config
0x100`, `core_vendor_spec 0x10c`, `core_vendor_spec3 0x1b0`,
`core_ddr_config 0x1b8/0x1bc`, …) vs the v5 layout folded into
the HC window. Quirks: `BROKEN_CARD_DETECTION |
SINGLE_POWER_WRITE | CAP_CLOCK_BASE_BROKEN |
MULTIBLOCK_READ_ACMD12` + `PRESET_VALUE_BROKEN`.

Probe-only vendor work beyond generic attach: optional GCC reset
(`sdhci_msm_gcc_reset`, 200 µs gaps — 8998 DT has no `resets=`,
so a no-op here); `iface`+`core` bulk clocks (+ optional
`cal`/`sleep`/`bus` on newer SoCs' DTs, **not** in the 8998 node);
`xo` for DLL FLL (warn-and-continue if absent); OPP table +
interconnect votes (local mainline DT adds a 50/100/200 MHz OPP
table + `interconnects` — OpenBSD has no OPP/ICC consumers for
this, Tier 0 ignores them); write `CORE_VENDOR_SPEC_POR_VAL
0xa9c`; set `HC_MODE_EN|FF_CLK_SW_RST_DIS` in `core_hc_mode`;
read MCI version (major/minor gates 14lpp DLL reset ≥0x42,
CD-CLP533 DLL <0x34, DDR-config ≥0x49 — all
**[VERIFY ON HW]** for the 8998 SDCC2 instance); force
`SDHCI_CAN_VDD_300|SDHCI_CAN_DO_8BIT` into
`core_vendor_spec_capabilities0`; register vmmc/vqmmc with
SD loads (800 mA / 22 mA); drain pending PWRCTL bits **before**
enabling `pwr_irq` in the GIC; unmask PWRCTL, request threaded
`pwr_irq`; `max_timeout_count=0xF`.

Runtime vendor ops with no OpenBSD generic equivalent:
`set_clock` (OPP rate-set of `core`, ×2 internal clock for
DDR52/HS400 modes), `set_uhs_signaling` (incl. SDR50
`HC_SELECT_IN`, DLL-off/feedback-clock below 100 MHz),
`start_signal_voltage_switch` + PWRCTL bus-on/off/IO-high/low
sequencing that **sleeps on `pwr_irq`**,
`execute_tuning` (DLL phase scan 0–15, grey-coded table,
3/4-window pick, CDR, HS400/DDR calibration incl. the SDC4-path
calibration), and CQE IRQ routing.

### 3.3 ICE: three different things — none needed for SDCC2

1. **eMMC-SDHCI ICE** (what Linux `sdhci-msm.c` has): only under
   `CONFIG_MMC_CRYPTO`, initialised from the CQE host-add path
   when the DT says `supports-cqe`; `devm_of_qcom_ice_get()`
   binds a `qcom,ice` device, per-request keyslot programming for
   non-CQE too. This exists on SoCs with eMMC on SDCC1. **MSM8998
   has no SDCC1, no sdhc1 node, and the SDCC2 node carries no
   ICE phandle** — nothing to glue, ever, for this SoC's SDHCI.
2. **UFS ICE** (`ufsice@1db0000`, `qcom,ice`, `GCC_UFS_ICE_CORE_CLK`):
   a separate block for UFSHCI, present on taimen. Already scoped
   **SKIP** in `research/ufs-plan.md` §5 (bypass mode, never read
   ICE-encrypted `userdata`). Do not conflate with (1): different
   instance, different driver, different decision.
3. **SD-card on SDCC2**: SD media has no QC inline-crypto
   concept. ICE is simply absent from this path.

## 4. Why DEFER is correct for taimen (completeness only)

1. **No hardware.** No slot, no connector, no routed SDC2 pins
   (`docs/hardware.md:48`); factory DT disables the node and no
   taimen/wahoo overlay enables it. There is nothing for a driver
   to find, and no way to test one — every tuning/clock/power
   choice in §3 would be **[VERIFY ON HW]** with no HW.
2. **No boot value.** Root/install is UFS (`research/ufs-plan.md`)
   + embedded rd (`kernel/TAIMENRD`). SDHCI cannot substitute,
   mirror, or rescue any of it. (Contrast UFS0 in ufs-plan, which
   is plausible config-only *because* ABL must run UFS to boot.)
3. **Cost is real and front-loaded on prerequisites taimen
   doesn't have yet**: real `qc8998gcc` SDCC2 branch/RCG
   programming (today dummy-enable), TLMM SDC2 special-function
   pins + CD GPIO, RPM/`xo` sourcing for the DLL, PM8998
   L21/L13-style rails via GLINK-RPM (`research/rpm-glink-plan.md`,
   itself M6-so-far). Each is gated by workstreams that matter
   for UFS/USB regardless; SDHCI would queue behind all of them.
4. **Risk without reward**: probing a disabled, unconnected
   controller with vendor power sequencing (PWRCTL waits, DLL
   calibration, GCC rate pokes on a shared clock tree) is pure
   downside on the only real device. "Completeness" of the
   driver matrix is already recorded (`docs/driver-matrix.md:34`,
   `research/linux-references.md:41`); that record *is* the deliverable.
5. **Revisit trigger (specific)**: a port target with a slot —
   Sony Yoshino / Fxtec Pro1 class MSM8998 boards (upstream
   `&sdhc2` enabled, CD=<95>) — or an upstream-OpenBSD generic
   `sdhci-msm` effort driven by SDM845-class SDCC2 boards.
   Either re-trigger re-runs §3 Tier 0 on *that* hardware first.

## 5. Future glue shape (scoping only — not to implement now)

Smallest-first, reusing `sdhc_fdt` (recommended over a new
device: the cfdriver/files plumbing already exists):

- **Tier 0 — probe + legacy speeds (~80–150 LOC in `sdhc_fdt.c`):**
  add `"qcom,msm8998-sdhci"`/`"qcom,sdhci-msm-v4"` to match;
  map `reg[1]` as core window; POR-write vendor-spec +
  `HC_MODE_EN`; supply `sc_clkbase`; mask caps to
  legacy/HS/DDR50-equivalent (never advertise SDR50/104/HS200
  until tuning exists, §2); ack-and-mask `pwr_irq` without a
  waiter (accept generic signal-voltage timing risk) or leave
  it masked. **[VERIFY ON HW]** — needs a Yoshino/Pro1-class board.
- **Tier 1 — correct power (~+100 LOC):** threaded `pwr_irq`
  with a sleeping waiter behind the existing
  `sc_signal_voltage` hook (`sdhcvar.h:39`); vqmmc
  `regulator_set_voltage` on switch; `pinctrl_byname("active"/"sleep")`
  (generic attach only asks for `"default"`, `sdhc_fdt.c:165`).
  Prereqs: real GCC SDCC2 branches, TLMM SDC2 pins, RPM rails.
- **Tier 2 — UHS speeds (~+300–400 LOC, concept port):** DLL
  init/phase tuning. Requires a new `execute_tuning` hook in
  generic `sdhc_functions` (pattern: `amlmmc.c:194`),
  `clock_set_frequency_idx` rate-setting in `sc_bus_clock_pre`,
  SDR50 `HC_SELECT_IN`, ×2 clock for DDR modes. Pointless
  without Tier 1 and slot HW; HS400/CQE/ICE paths of
  `sdhci-msm.c` are eMMC-only and **out of scope by construction**.

### Exact future config lines (do not land before Tier 0)

In `kernel/TAIMEN` and `kernel/TAIMENRD`, Qualcomm block
(after the `qc8998gcc*`/`qc8998tlmm*` lines, mirroring
GENERIC:95-96 verbatim):

```
sdhc*		at fdt?
sdmmc*		at sdhc?
```

No `bwfm* at sdmmc?` line: that is Broadcom SDIO (GENERIC:97);
WCN3990 on MSM8998 is SNOC-attached, not SDIO-on-SDCC2.
`sd* at scsibus?` already exists in both configs and picks up
the card via `sdmmc`. If a standalone driver were chosen
instead (not recommended), it would additionally need
`files.fdt` entries mirroring `cdsdhc` (`files.fdt:338-340`)
and lines `qcsdhci* at fdt?` / `sdmmc* at qcsdhci?` — never both
forms at once. DT side would also need `status="okay"` plus the
board overlay of §1 (supplies, pinctrl states, `cd-gpios`),
none of which can be authored for taimen (no slot).

## Sources (exact)

- OpenBSD 8.0: `sys/dev/fdt/sdhc_fdt.c:125-138,159-187,328-332`,
  `sys/dev/sdmmc/{sdhc.c:125-138,686-770,825-860,sdhcvar.h:36-39,sdmmcchip.h:49,sdmmc_mem.c:704-735}`,
  `sys/dev/fdt/files.fdt:245-246,338-340`, `sys/conf/files:488-490`,
  `sys/arch/arm64/conf/GENERIC:95-97`, `sys/dev/ofw/{ofw_clock.h:39,ofw_regulator.h:46}` — all under `/tmp/opencode_a1/src`.
- Linux upstream: `drivers/mmc/host/sdhci-msm.c` (master:
  MCI offsets, `sdhci_msm_mci_var`, quirks, probe, ICE-under-CQE),
  `arch/arm64/boot/dts/qcom/msm8998.dtsi:2268-2282`,
  `drivers/clk/qcom/gcc-msm8998.c` + `qcom,gcc-msm8998.h:110-113,220-221`.
- Android/downstream: `/tmp/opencode/android-wahoo/arch/arm64/boot/dts/qcom/msm8998{,-mtp}.dtsi`,
  `drivers/mmc/host/sdhci-msm.c` (vendor, for contrast only).
- Factory: `/tmp/opencode/taimen-dtb/taimen-base.dts:4044-4063`.
- In-repo: `docs/hardware.md:48`, `docs/driver-matrix.md:34`,
  `research/linux-references.md:41`, `research/ufs-plan.md` §5 (UFS ICE),
  `kernel/qc8998gcc.c:63-97`, `kernel/qc8998tlmm.c:76-81`,
  `kernel/TAIMEN:122-123` (gcc/tlmm lines).
