# USB host plan — shortest path to `ssh root@taimen` (MSM8998 DWC3)

Goal: OpenBSD USB **host** on taimen with a USB-Ethernet adapter in the
USB-C port, ending in an `ifconfig`-visible ether interface and
`ssh root@taimen`. Source basis: `docs/driver-matrix.md:32-33`,
`research/upstream-openbsd.md:81,107`, `research/linux-references.md:40,82-85,179-184`,
OpenBSD **8.0** `sys.tar.gz` (SHA256 `964b1aed…aaf`, same tarball as
`kernel/TAIMEN` provenance; verified locally 2026-12-20), Linux master
`dwc3-qcom.c` / `phy-qcom-qusb2.c` / `phy-qcom-qmp-usb.c` /
`gcc-msm8998.c` / `msm8998.dtsi`, msm8998-mainline wahoo DTS
(calebccff/linux-wahoo `taimen/stable`), and the stock taimen DTB
analysis in `research/taimen-dtb.md:149,255-262` + extracted `.dts`
(host-local `/tmp/opencode/taimen-dtb/taimen-base.dts`, not committed).

> **Verdict:** the DWC3 core needs **no new driver**. OpenBSD 8.0 already
> has the glue (`qcdwusb`, 66 lines) and the host controller (`xhci_fdt`
> Synopsys path, forces host mode). The work is (1) a shim DT patch so the
> stock Android-shaped nodes match those drivers and use upstream clock/
> reset IDs, (2) extending the in-tree enable-only GCC driver
> (`kernel/qcgcc8998.c`) with the USB branch clocks + BCR resets + USB3
> GDSC, (3) a small QSCRATCH UTMI-as-PIPE poke in `qcdwusb` for HS-only
> mode, (4) **one** new PHY driver (QUSB2, ~220 lines). SuperSpeed (QMP
> PHY, TCSR mux, Type-C) is explicitly deferred — downstream wahoo proves
> HS-only networking works on this exact board.

## 1. What already matches — and the stock-DT trap

OpenBSD matching is `OF_is_compatible()` = string anywhere in the node's
compatible list (`research/upstream-openbsd.md:34-35`).

| Node | Stock ABL DT (runtime on HW) | Upstream Linux `msm8998.dtsi` | OpenBSD 8.0 today |
|---|---|---|---|
| DWC3 glue | `/soc/ssusb@a800000`, compat **`qcom,dwc-usb3-msm` only**; reg `core_base 0xa800000/0xf8c00` + `ahb2phy_base 0xc016000/0x400`; IRQ SPI 347/243/180; clocks core/iface/bus_aggr/utmi/sleep/xo (downstream IDs, phandle `0x3e`); reset `core_reset`; `USB3_GDSC-supply` → `qcom,gdsc` node `gdsc_usb30` | `usb@a8f8800`, compat **`qcom,msm8998-dwc3`,`qcom,dwc3`**; reg `0xa8f8800/0x400` (QSCRATCH window only); clocks cfg_noc/core/iface/sleep/mock_utmi; assigned mock 19.2 MHz, core 120 MHz; IRQ SPI 180/347/243; `power-domains=<&gcc USB_30_GDSC>`; reset `GCC_USB_30_BCR` | `qcdwusb` (`sys/dev/fdt/qcdwusb.c:52`) matches **`qcom,dwc3` only** → does **not** match stock wrapper. On match it does `power_domain_enable(); clock_enable_all(); reset_deassert_all(); simplebus_attach()` (`qcdwusb.c:61-65`) — i.e. it is exactly the wrapper-clock enabler + descent into the core child |
| DWC3 core | `dwc3@a800000`, compat **`snps,dwc3`**; reg `0xa800000/0xcd00`; IRQ SPI 131; `usb-phy = <&qusb_phy0 &ssphy>` (legacy prop, no `phys/phy-names`); `snps,has-lpm-erratum`, `snps,hird-threshold` | `usb@a800000`, compat `snps,dwc3`; reg same; IRQ SPI 131; quirks `dis_u2_susphy`, `dis_enblslpm`, `parkmode-disable-ss`, `has-lpm-erratum`, `hird-threshold=0x10`; `phys=<&qusb2phy>,<&usb3phy>`, `phy-names="usb2-phy","usb3-phy"` | `xhci_fdt` (`sys/dev/fdt/xhci_fdt.c`) matches **`snps,dwc3`** and **`qcom,snps-dwc3`** (+ generic-xhci/cdns/apple/…). `xhci_snps_init()` forces `GCTL_PRTCAPDIR_HOST` (host-only, no gadget), programs `GUSB2PHYCFG0` from quirks `snps,dis-u2-freeclk-exists-quirk` / `snps,dis_enblslpm_quirk` / `snps,dis_u2_susphy_quirk` (underscore spellings) and `phy_type` (`utmi_wide` → PHYIF + USBTRDTIM 0x5, else 0x9). `xhci_init_phys()` tries `phy_enable_prop_idx(node,"usb-phy",0/1)`, falls back to `phy_enable(node,"usb2-phy"/"usb3-phy")` — **so the stock `usb-phy` prop already works** if a PHY provider registers. Non-Apple path: no gadget task, no IOMMU mirroring |
| QUSB2 PHY (UTMI/HS) | `/soc/qusb@c012000`, compat **`qcom,qusb2phy-v2`**; reg `0xc012000/0x2a8` + TCSR clamp `0x1fcb24c` + efuse `0x784238`; supplies vdd/vdda12/vdda18/vdda33; clocks `ref_clk_src`,`ref_clk`; reset `phy_reset` (GCC id 0 downstream); `qcom,qusb-phy-init-seq` = 7 reg/val pairs | `phy@c012000`, compat **`qcom,msm8998-qusb2-phy`**; reg `0xc012000/0x2a8`; clocks `cfg_ahb` (`GCC_USB_PHY_CFG_AHB2PHY_CLK`), `ref` (`GCC_RX1_USB2_CLKREF_CLK`); reset `GCC_QUSB2PHY_PRIM_BCR`; nvmem `qusb2_hstx_trim` (QFPROM `0x784000+0x23a`, bits 0..3) | **NO driver.** `phy_register()` framework exists (`sys/dev/ofw/ofw_misc.h:59-73`, `struct phy_device { pd_enable }`); templates: `amlusbphy.c` (215 lines), `rkusbphy.c` (472) |
| QMP USB3 PHY (SS) | `/soc/ssphy@c010000`, compat **`qcom,usb-ssphy-qmp-v2`**; reg `0xc010000/0xe0c` + vls_clamp `0x1fcb244` + tcsr dp-phymode `0x1fcb248`; supplies vdd/core; long `qcom,qmp-phy-init-seq`; `qcom,qmp-phy-reg-offset` | `phy@c010000`, compat **`qcom,msm8998-qmp-usb3-phy`**; reg `0xc010000/0x1000`; clocks aux/ref/cfg_ahb/pipe; resets `GCC_USB3_PHY_BCR`/`GCC_USB3PHY_PHY_BCR`; `qcom,tcsr-reg=<&tcsr_regs_2 0xb244>` | **NO driver.** (Linux master `phy-qcom-qmp-usb.c` match table has **no `qcom,msm8998-qmp-usb3-phy` entry at all** — nearest is `msm8996-qmp-usb3-phy`; upstream 8998 SS PHY is effectively unbound/unfinished. Deferred, §3) |
| GCC | `/soc/qcom,gcc@100000`, compat `qcom,gcc-8998-v2`, reg `0x100000/0xb0000` (assumed; verify) | `qcom,gcc-msm8998`, reg `0x100000/0xb0000`, `#clock/#reset/#power-domain-cells=<1>` | No upstream provider for 8998 (`qcgcc` is X1E-only). In-tree WIP `kernel/qcgcc8998.c` matches `qcom,gcc-msm8998` **and** `qcom,gcc-8998-v2` (`qcgcc8998.c:222-223`) but only really enables 8 UART/AHB clocks; **all other IDs are dummy no-op** (`qcgcc8998.c:71-77,358`) and there are no resets/GDSC. Stock downstream clock IDs are salted 32-bit values (≥ NUM_CLKS) → hit the early return, i.e. stock-ID clock_enable_all() on the wrapper is a silent no-op today |
| TCSR | `/soc/syscon@…` nodes (incl. `0x1fc0000/0x26000` region) | `tcsr_regs_2` `qcom,msm8998-tcsr,syscon` @`0x1fc0000`; SS PHY uses offset `0xb244` | `syscon` matches (`syscon* at fdt?` in GENERIC). Only needed for QMP DP-phymode (deferred) — note stock `0x1fcb248 − 0x1fc0000 = 0xb248`, upstream `0xb244`: 4-byte difference **[VERIFY]** if SS is ever done |

**Descent trap (why the shim patch is mandatory):** OpenBSD `simplebus`
(`sys/arch/arm64/dev/simplebus.c`) offers each enabled child of a
simple-bus only to matching drivers; an unmatched child is not descended
into. `/soc` is `simple-bus`, but `ssusb@a800000` (`qcom,dwc-usb3-msm`)
matches nothing in 8.0 → the `snps,dwc3` child is never scanned, and the
wrapper's clocks/reset/GDSC are never enabled even if it were. Two fixes:
(a) **shim-rewrite** the wrapper compatible to add `qcom,dwc3`
(recommended; keeps upstream drivers untouched), or (b) add
`qcom,dwc-usb3-msm` to `qcdwusb_match()`. (a) is preferred because the
shim must rewrite clock/reset IDs and PHY compatibles anyway (§4).

## 2. Missing providers, in dependency order

### 2.1 GCC clocks (extend `kernel/qcgcc8998.c` — no new file)

Branch clocks needed for HS host (all `enable_reg == halt_reg`, BIT(0),
from Linux `gcc-msm8998.c`; IDs from `qcom,gcc-msm8998.h`):

| ID | Clock | enable reg | Needed by |
|---|---|---|---|
| 71 | `GCC_CFG_NOC_USB3_AXI_CLK` | `0x5018` | DWC3 wrapper `cfg_noc` |
| 32 | `GCC_AGGRE1_USB3_AXI_CLK` | `0x82024` | DWC3 wrapper `iface` |
| 116 | `GCC_USB30_MASTER_CLK` | `0xf008` | DWC3 wrapper `core`; parent `usb30_master_clk_src` RCG `cmd_rcgr 0xf014`, assigned 120 MHz (SS) — wahoo HS overrides to **60 MHz** (`assigned-clock-rates <19200000>,<60000000>`) |
| 117 | `GCC_USB30_MOCK_UTMI_CLK` | `0xf010` | DWC3 wrapper `mock_utmi`; parent RCG `0xf028`, 19.2 MHz (UTMI ref — the HS PHY's clock source in HS-only/UTMI-as-PIPE mode) |
| 118 | `GCC_USB30_SLEEP_CLK` | `0xf00c` | DWC3 wrapper `sleep` |
| 121 | `GCC_USB_PHY_CFG_AHB2PHY_CLK` | `0x6a004` | QUSB2 `cfg_ahb` (+ QMP `cfg_ahb` later) |
| 170 | `GCC_RX1_USB2_CLKREF_CLK` | `0x88014` | QUSB2 `ref` (parent XO) |
| 119/120/166 | `GCC_USB3_PHY_AUX/PIPE_CLK`, `GCC_USB3_CLKREF_CLK` | `0x50000`/`0x50004`/`0x88008` | QMP only — defer with SS |

No GPS/GPUCC/MMCC clocks are on this path (8998 "GPS" would be GNSS
subsystem clocks; irrelevant here). Enable-only is the right v1 shape,
exactly as the existing file does for UARTs (`qcgcc8998_branches[]`,
provider-side refcount because `ofw_clock` has none). **Open question
[VERIFY on HW]:** RCG programming. `usb30_master_clk_src`/`mock_utmi_src`
are RCG2s (cmd `0xf014`/`0xf028`); v0 does not program RCGs. ABL leaves
USB clocks configured for Android gadget/concurrent use; if the master
RCG is left at a usable rate (≥60 MHz HS-class per wahoo comment),
branch-enable suffices for v1. Dump RCG regs in the driver debug print
at USB1 exit; only implement RCG2 programming if enumeration fails.

### 2.2 GCC resets + GDSC (same file, two more providers)

OpenBSD APIs exist: `reset_register()`/`struct reset_device`
(`sys/dev/ofw/ofw_clock.h:58-68`) and
`power_domain_register()`/`struct power_domain_device`
(`sys/dev/ofw/ofw_power.h`). `qcgcc8998.c` currently registers neither
(`qcgcc8998.c:91-97`). Needed BCRs (Linux `gcc-msm8998.c` reset_map;
semantics from `clk/qcom/reset.c`: assert = set BIT(0), deassert = clear):

| Reset ID | BCR reg | For |
|---|---|---|
| 18 `GCC_USB_30_BCR` | `0xf000` | DWC3 wrapper (`qcdwusb` deasserts all) |
| 106 `GCC_QUSB2PHY_PRIM_BCR` | `0x12000` | QUSB2 PHY |
| 74 `GCC_USB_PHY_CFG_AHB2PHY_BCR` | `0x6a000` | PHY cfg block (optional v1) |
| 69/70 `GCC_USB3_PHY_BCR`/`GCC_USB3PHY_PHY_BCR` | `0x50020`/`0x50024` | QMP — defer |

GDSC: `USB_30_GDSC` (power-domain ID 2), `gdscr 0xf004`, `gds_hw_ctrl=0`,
`VOTABLE`, `PWRSTS_RET_ON` (Linux `usb_30_gdsc`). No `HW_CTRL` flag →
software sequence only: clear `SW_COLLAPSE` BIT(0) at `0xf004`
(Linux `gdsc.c` `gdsc_toggle_logic(GDSC_ON)`), poll `POWER_UP BIT(16)`
in `0xf004` status. `qcdwusb` + `xhci_fdt` both call
`power_domain_enable()`; with no provider registered these are silent
no-ops (`ofw_power.c:51-52` guards `pd && pd->pd_enable`), and
`clock_enable_all`/`reset_deassert_all` likewise no-op without a
provider — which is why USB0 can attach "successfully" while doing
nothing. That silence is a debugging hazard: add provider-side prints.

### 2.3 QSCRATCH UTMI-as-PIPE (the HS-only enabler — small `qcdwusb` extension)

Without the SS PHY there is no PIPE clock. Linux `dwc3-qcom.c` handles
this via `qcom,select-utmi-as-pipe-clk` →
`dwc3_qcom_select_utmi_clk()`: on the QSCRATCH window (wrapper reg0 base
`0xa800000` + `0xf8800`, size `0x400`; stock wrapper reg0
`0xa800000/0xf8c00` covers it exactly):

- `QSCRATCH_GENERAL_CFG (0x08)`: set `PIPE_UTMI_CLK_DIS BIT(8)`, delay,
  set `PIPE_UTMI_CLK_SEL BIT(0) | PIPE3_PHYSTATUS_SW BIT(3)`, delay,
  clear `PIPE_UTMI_CLK_DIS`.
- Host mode also wants `QSCRATCH_SS_PHY_CTRL (0x30)` `LANE0_PWR_PRESENT
  BIT(24)` set (Linux `dwc3_qcom_vbus_override_enable()` — called for
  peripheral; harmless/needed for host VBUS detect **[VERIFY]**) and
  `QSCRATCH_HS_PHY_CTRL (0x10)` `UTMI_OTG_VBUS_VALID BIT(20)` /
  `SW_SESSVLD_SEL BIT(28)` are peripheral-flavoured — leave clear for host.

OpenBSD `qcdwusb.c` is 66 lines and knows nothing of QSCRATCH. Plan:
extend it (~40 lines): if node has `qcom,select-utmi-as-pipe-clk`
(shim-added), map reg0+`0xf8800` and do the three writes above between
clock enable and `simplebus_attach()`. Do **not** port the rest of
Linux `dwc3-qcom.c` (861 lines: role-switch, wakeup IRQs SPI 180/347/243,
ICC, PM — all unneeded; note current upstream `dwc3-qcom` matches only
`qcom,snps-dwc3`, so upstream 8998 glue is itself in flux).

### 2.4 QUSB2 PHY driver (the one new driver) — Linux essentials

`phy-qcom-qusb2.c`, `msm8998_phy_cfg`: byte-addressed registers,
`msm8998_regs_layout`: `PLL_CORE_INPUT_OVERRIDE 0xa8`,
`PLL_STATUS 0x1a0` (lock = `CORE_READY_STATUS BIT(0)`),
`PORT_POWERDOWN 0x210` (`POWER_DOWN BIT(0)`; 8998 `disable_ctrl =
POWER_DOWN` only — no CLAMP/FREEZIO), `INTR_CTRL 0x22c`,
`PORT_TUNE1 0x23c`, `TUNE2 0x240`, `TUNE3 0x244`, `TUNE4 0x248`,
`TEST1 0x24c`, `TEST2 0x250`. Fixed-offset init regs:
`PLL_ANALOG_CONTROLS_TWO 0x04`, `PLL_CMODE 0x2c`,
`PLL_DIGITAL_TIMERS_TWO 0xb4`, `PLL_LOCK_DELAY 0x184`,
`PLL_CLOCK_INVERTERS 0x18c`. **8998 init table is only 7 entries**
(`msm8998_init_tbl`): `0x04←0x13, 0x18c←0x7c, 0x2c←0x80, 0x184←0x0a,
TUNE1←0xa5, TUNE2←0x09, 0xb4←0x19` — identical to the stock DT
`qcom,qusb-phy-init-seq`. Power-on sequence (`qusb2_phy_init`):
regulators on → iface/cfg_ahb clocks → assert reset, 100 µs →
deassert → set POWERDOWN → write tbl → (efuse trim, below) → clear
POWERDOWN → 150 µs → poll `PLL_STATUS & CORE_READY` (fail = `-EBUSY`
print `status reg = %x`; this print is the USB2 exit signal).
`has_pll_override=true` only affects suspend/resume (skip in v1);
`se_clk_scheme_default=true` and 8998 has no `clk_scheme_offset` →
skip TCSR PHY_CLK_SCHEME read and differential-ref branch entirely.
Efuse HSTX trim (`update_tune1_with_efuse=true`): QFPROM
`qusb2_hstx_trim` bits 0..3 → `TUNE1[7:4]`; Linux skips silently if
cell absent/zero. OpenBSD 8.0 has no QFPROM/nvmem consumer → **skip in
v1**, keep table `TUNE1=0xa5`; add later if signal integrity demands.
Register via `phy_register()` with `pd_enable` doing the sequence
above (template: `amlusbphy_enable()`: `clock_enable_all(node)`,
reset assert/delay/deassert, supply enables, reg writes, `return 0`).
Match both `qcom,msm8998-qusb2-phy` (shim-written upstream name) and
`qcom,qusb2phy-v2` (stock string) with the **same** 8998 table —
caution: Linux's `qusb2_v2_phy_cfg` layout differs by +4 on TUNE regs
and `INTR_CTRL 0x230`; the stock init-seq proves the HW wants the
8998 table, but **[VERIFY]** via PLL lock + HS enumeration; if lock
fails, try v2 layout (TUNE1 `0x240`…).

### 2.5 QMP-USB3 PHY — deferred (SS later)

For completeness: Linux `phy-qcom-qmp-usb.c` has no 8998 cfg; the
closest is `msm8996_usb3phy_cfg` (offsets v3_msm8996: serdes `0x0`,
tx `0x200`, rx `0x400`, pcs `0x600`; serdes tbl 32 entries, tx 3, rx 10,
pcs ~14; `qmp_phy_vreg_l` = vdd/core). 8998 SS bring-up would need:
those tables (or the stock `qcom,qmp-phy-init-seq` + `reg-offset`
`<0xd74 0xcd8 0xcdc 0xc04 0xc00 0xc08 0xa00>` — Android style, lots of
secrets to validate), TCSR `0xb244` DP-phymode write via
`&tcsr_regs_2` (needs a syscon/regmap consumer — OpenBSD `syscon` match
exists but no regmap-by-phandle for this use yet), clocks aux/ref/
cfg_ahb/pipe (+ pipe-clock output feeding DWC3), resets 69/70. Est.
~350 lines + HW iterations. **Not needed for the goal.** Revisit only
if HS bandwidth (480 Mb/s) proves insufficient.

### 2.6 Regulators (RPM) — the critical-path item that v1 routes around

USB rails (wahoo DTS + stock DT phandles): QUSB2 `vdda-pll = l12`
(1.8 V), `vdda-phy-dpdm = l24` (3.075 V); stock names l1 (vdd, both
PHYs), l2 (vdda12/core), l12, l24 — all `qcom,rpm-smd-regulator`
children under the GLINK-RPM node. OpenBSD has **no GLINK/RPM at all**
(`docs/driver-matrix.md:27-28` rates this XL, critical path for
UFS/USB/WiFi). `regulator_enable()` calls with no provider are no-ops,
and RPM firmware holds its votes from handoff — so v1 simply does not
touch regulators and relies on ABL/Android-boot rail state, exactly as
stage-1 already relies on ABL-left clocks/pins (`kernel/TAIMEN:22-28`).
Risk: if ABL drops USB rails before jumping to the shim kernel, USB2
PLL lock will fail with all-zero status — the diagnostic distinguishing
this from a PHY-table bug. The real fix (GLINK-RPM + rpmpd + RPM
regulators) is a separate milestone shared with UFS; do not block USB
host on it. Same reasoning for the USB3 GDSC supply phandle and
`vbus-supply` on the core node (none in stock; `xhci_fdt` only enables
it if present).

### 2.7 VBUS / role / Type-C — hardware caveat, not a driver (yet)

`xhci_fdt` forces DWC3 host mode in hardware (`GCTL_PRTCAPDIR_HOST`),
so no role-switch driver is needed for the controller. What no driver
provides: PMI8998 charger boost/OTG VBUS and `pmi8998_pdphy`
(`qcom,qpnp-pdphy`, stock only) Type-C PD negotiation
(`docs/driver-matrix.md:43` rates pdphy XL/defer). Pixel USB-C host
mode conventionally needs OTG VBUS from the phone. **v1 test rig:
externally-powered USB hub + adapter** (hub supplies VBUS; DWC3 sees
connect regardless). If enumeration works with the powered hub but not
bus-powered, VBUS-from-phone is the blocker and becomes its own
(powering) milestone — it does not block the driver work below.
Whether ABL leaves the port in a host-capable mux state at handoff is
**[VERIFY]** (wahoo mainline never got Type-C hooked up either:
"Force to peripheral until we have Type-C hooked up").

### 2.8 SMMU note

DWC3 DMA goes through `fa_dmat` from simplebus `iommu_device_map()`.
Taimen SMMU nodes are `qcom,msm8998-smmu-v2` — no OpenBSD match
(`arm,smmu-v2` claim needed, `docs/driver-matrix.md:35`). With no IOMMU
claimed, the dmatag is used as-is (identity), consistent with how the
stage-1 kernel already runs. If the SMMU is actually enforcing at
handoff, xHCI DMA will fault/hang — watch for that at USB0/USB3; the
fix (DT claim `arm,smmu-v2` + 8998 quirks) is shared with other DMA
devices and out of scope here.

## 3. HS-only downstream shortcut (copy wahoo, not upstream defaults)

Proven on this board by msm8998-mainline wahoo DTS
(calebccff/linux-wahoo `taimen/stable`, `msm8998-google-wahoo.dtsi`):

```
&usb3     { status = "okay";
            assigned-clock-rates = <19200000>, <60000000>;   /* mock, core(HS) */
            qcom,select-utmi-as-pipe-clk; };
&usb3_dwc3{ phys = <&qusb2phy>;  phy-names = "usb2-phy";     /* SS PHY dropped */
            maximum-speed = "high-speed";
            dr_mode = "peripheral"; };                       /* ← host for us */
&qusb2phy { status = "okay";
            vdda-pll-supply = <&vreg_l12a_1p8>;
            vdda-phy-dpdm-supply = <&vreg_l24a_3p075>; };
```

Translation for OpenBSD host mode: keep everything except
`dr_mode` (xhci_fdt forces host anyway; delete the prop). Effects:
QMP PHY driver, TCSR dp-phymode, pipe clocks (119/120/166), SS resets
(69/70), and `usb3phy` in `phys` all disappear from the critical path.
DWC3 then runs UTMI-as-PIPE (§2.3) with `mock_utmi` 19.2 MHz + master
≥60 MHz. HS ceiling 480 Mb/s is fine for ssh/install traffic.

## 4. Shim DT patch (the other half of "matching")

In `boot/shim_main.c` (ABL runtime DTB is authoritative —
`research/taimen-dtb.md:294-296`), rewrite the USB subtree to the
upstream shape, finding nodes by path (`/soc/ssusb@a800000`,
`/soc/ssusb@a800000/dwc3@a800000`, `/soc/qusb@c012000`,
`/soc/ssphy@c010000`) and the GCC phandle dynamically (stock `0x3e` is
just this unit's value — never hardcode):

1. Wrapper: compatible := `qcom,msm8998-dwc3`, `qcom,dwc3`
   (keep stock one too, harmless). Clocks := upstream names/IDs
   `cfg_noc`(71), `core`(116), `iface`(32), `sleep`(118),
   `mock_utmi`(117) with assigned rates 19.2 MHz / 60 MHz.
   Resets := `<gcc 18>`. Power-domains := `<gcc 2>`
   (drop stock `USB3_GDSC-supply`). Add
   `qcom,select-utmi-as-pipe-clk`.
2. Core child: keep `snps,dwc3`. `phys = <&qusb2phy>`,
   `phy-names = "usb2-phy"` (or keep stock `usb-phy` single-entry —
   both code paths exist in `xhci_init_phys`; upstream form preferred).
   Add quirks `snps,dis_u2_susphy_quirk`, `snps,dis_enblslpm_quirk`,
   `snps,dis-u2-freeclk-exists-quirk`; `phy_type = "utmi_wide"`
   **[VERIFY]** (QUSB2 is a 16-bit UTMI PHY; flip to absent/0x9 if HS
   devices misdetect). Drop `qcom,usbbam`/`dbm` children (USB BAM is
   gadget-DMA, unused in host mode; leaving them is also fine — they
   match nothing).
3. QUSB2 node: compatible := `qcom,msm8998-qusb2-phy`
   (keep `qcom,qusb2phy-v2` as fallback string). Clocks :=
   `cfg_ahb`(121), `ref`(170). Reset := `<gcc 106>`.
   Supplies: leave stock props (no-op until RPM exists) or drop.
4. SS PHY node: leave disabled/absent from `phys` (HS-only, §3).
   Do not enable.

Estimated shim cost: ~100 lines of FDT prop rewriting, right beside
the existing `/memory`/`/chosen` patching.

## 5. USB-Ethernet candidates in OpenBSD 8.0 GENERIC

All already in `sys/arch/arm64/conf/GENERIC` (and RAMDISK):
`usb* at xhci?` (GENERIC:460), `uhub* at usb?/uhub?` (463-464), and
Ethernet class drivers (531-546): `aue` (ADMtek AN986), `axe`
(ASIX AX88172), `axen` (AX88179), `cue`, `kue`, `smsc` (LAN95xx),
`cdce` (CDC Ethernet), `urndis`, `upl`, `ugl`, `udav`, `mos`, `mue`
(LAN75xx/78xx), `url` (RTL8150), `ure` (RTL8152/8153). **`udl` is
DisplayLink display, not Ethernet** (`udl* at uhub?`, `wsdisplay* at
udl?`, GENERIC:580) — ignore for networking.

Recommended test adapters (all HS-compatible; SS capability unused in
HS-only mode):
- **RTL8153→`ure0`** (USB3 GbE, falls back to HS; most common) or
  RTL8152→`ure0` (100 Mb, cheapest).
- **AX88179→`axen0`** or AX88172→`axe0` (ASIX, equally fine).
Any one suffices; `ure` first choice (ubiquitous, in GENERIC).

TAIMEN config lines needed (current `kernel/TAIMEN`/`TAIMENRD` have
**no** USB lines — trimmed at stage-1, `kernel/TAIMEN:26-28,120`):
copy verbatim from GENERIC into both TAIMEN and TAIMENRD:

```
qcdwusb*	at fdt?			# GENERIC:359
xhci*		at fdt?			# GENERIC:99
usb*		at xhci?
uhub*		at usb?
uhub*		at uhub?
aue*		at uhub?
axe*		at uhub?
axen*		at uhub?
cue*		at uhub?
kue*		at uhub?
smsc*		at uhub?
cdce*		at uhub?
urndis*		at uhub?
mos*		at uhub?
mue*		at uhub?
url*		at uhub?
ure*		at uhub?
umass*		at uhub?
ugen*		at uhub?
```
(Trim to `ure axen axe cdce` if size matters; keep `umass` — free
storage wins later.)

## 6. Milestone ladder USB0 → USB3

Sizes are new/changed lines of C, excluding shim FDT rewriting (~100,
§4, needed from USB0).

### USB0 — match & attach (no new kernel code)
- Shim patch §4.1-4.3 (compatible + clocks/resets IDs + phys form).
- TAIMEN/TAIMENRD: add §5 config block.
- Boot on HW with **powered hub + RTL8153/AX88179** attached.
- Expected: `qcdwusb0` attaches (silent power/clock/reset no-ops),
  `xhci0` attaches, `xhci_snps_init` forces host, root hub `uhub0`
  appears. No PHY init (no provider → `phy_enable_prop_idx` −1,
  ignored), no devices enumerate (unless ABL left PHY/clocks running —
  bonus, note it). Watch for: xhci register hang (GDSC collapsed →
  proves USB1 needed), SMMU faults (§2.8), IRQ131 never firing.
- Exit: dmesg shows `qcdwusb0 at fdt?`, `xhci0 at qcdwusb0`, `uhub0`,
  boot reaches shell prompt. `usbdevs`/`dmesg` logged.

### USB1 — GCC USB clocks/resets/GDSC + QSCRATCH UTMI (~180 lines)
- `kernel/qcgcc8998.c`: add USB branch rows (§2.1: IDs 71,32,116,117,
  118,121,170), `reset_register()` provider for BCRs 18/106/74, and a
  `power_domain_register()` provider for GDSC ID 2 (`0xf004`:
  clear SW_COLLAPSE BIT0, poll POWER_UP BIT16). Debug-print actual
  RCG rates/readback for `cmd_rcgr 0xf014/0xf028` to close the §2.1
  [VERIFY] — program RCG2 only if reads show unusable rates.
- `qcdwusb.c`: UTMI-as-PIPE QSCRATCH dance (§2.3) gated on
  `qcom,select-utmi-as-pipe-clk` (~40 lines).
- Exit: no more silent no-ops (prints prove harness); `xhci0` init
  completes deterministically from cold boot (power-cycle test x3);
  root hub present, port power/status readable. Still no devices
  (PHY uninitialised) — or slow enumeration if ABL left QUSB2 alive.

### USB2 — QUSB2 PHY driver (~220 lines, one new file)
- New `dev/fdt/qcqusb2phy.c` (+ `files.fdt` entry + config line
  `qcqusb2phy* at fdt?`): match §2.4 strings, byte-register access,
  7-entry 8998 table, reset/clock sequence, PLL-lock poll with
  `status reg = %x` failure print, `phy_register()`.
- No efuse trim, no suspend/resume, no interrupts (SPI347 `qusb2_phy`
  wakeup IRQ is Linux-only PM), no regulators (no-op until RPM).
- Exit: `xhci_init_phys` → `phy_enable("usb2-phy")` returns 0; dmesg
  PLL-lock OK; plugging/unplugging the adapter (or hub devices)
  produces connect/disconnect + `uhub`/device attach lines at HS.
  If PLL_STATUS reads 0x00: distinguish rails (§2.6) vs clocks (§2.1)
  vs table (§2.4) by reading `PORT_POWERDOWN`/`PLL_STATUS` back in the
  failure print.

### USB3 — Ethernet visible, then ssh
- §5 adapters: expect `ure0` (RTL8152/53) or `axen0` (AX88179) attach
  at HS (`480M`), `mii` link up through the powered hub.
- `ifconfig ure0 up`, address via host DHCP (test rig serves
  192.168.x) or static; ping both ways.
- ssh integration: the rd/miniroot needs an address + sshd config
  (e.g. `/etc/hostname.ure0` with `inet 192.168.x.x`, root password or
  key in the ramdisk root, `sshd` enabled) — userland packaging, no
  kernel work. Decide TAIMENRD (installer shell over ssh) vs full
  rootfs as the ssh target depending on which root the boot reaches.
- Exit: **`ifconfig` shows the ether interface, `ssh root@taimen`
  works from the test host**, powered-hub rig documented. Bus-powered
  adapter test recorded separately (VBUS §2.7 result).

### Post-goal (not in USB0-3)
QMP SS PHY + TCSR + pipe clocks (§2.5, ~350 lines) for SuperSpeed;
GLINK-RPM rpmpd/regulators (§2.6, shared with UFS, XL); PMI8998
charger/pdphy for phone-supplied VBUS and Type-C role (§2.7, XL);
QFPROM efuse trim for QUSB2 (§2.4); SMMU claim (§2.8).

## 7. Order rationale & driver-size summary

| Piece | Size | Why this order |
|---|---|---|
| Shim DT patch (§4) | ~100 ln shim | Prerequisite for any matching on stock DT |
| GCC branches + BCR + GDSC (`qcgcc8998.c` ext.) | ~140 ln | Mechanical tables from known offsets; **before** PHY because PHY programming needs cfg_ahb/ref clocks actually enabled (relying on ABL-left clocks makes USB2 results uninterpretable) |
| `qcdwusb` QSCRATCH UTMI | ~40 ln | Tiny; makes HS-only mode functional at the controller |
| QUSB2 PHY (new) | ~220 ln | Only new driver; template `amlusbphy.c` (215 ln) + 7-entry table. **PHY-before-GCC was rejected**: enable-only GCC rows are cheaper than debugging "PHY regs dead?" ambiguity |
| QMP PHY (deferred) | ~350 ln | Tables + TCSR consumer; zero benefit until SS is wanted |

## 8. Uncertainties [VERIFY on HW]

1. ABL handoff state: USB GDSC collapsed? master/mock RCG rates sane?
   QUSB2 rails (l12/l24) held by RPM votes? (USB1 prints close these.)
2. `phy_type` utmi_wide (USBTRDTIM 0x5) vs default (0x9) for QUSB2.
3. 8998 QUSB2 layout vs `qusb2-v2` layout (TUNE +4) if PLL won't lock.
4. VBUS: powered-hub works? bus-powered adapter? phone OTG boost?
5. TCSR SS offset `0xb244` (upstream) vs `0xb248` (stock) — SS only.
6. SMMU identity at handoff (§2.8) — watch USB0 xhci DMA.
7. Stock GCC reg size/phandle and downstream→upstream ID rewrite
   correctness in shim (§4 finds phandle dynamically; IDs are Linux
   upstream constants).
8. Linux master drift: `dwc3-qcom.c` now matches only `qcom,snps-dwc3`
   and `phy-qcom-qmp-usb.c` has no 8998 entry — re-check at
   implementation time; OpenBSD-side facts above are pinned to 8.0.

## Sources

- OpenBSD 8.0 (local `/tmp/opencode_a1/src`, sys.tar.gz
  `964b1aed…aaf`): `sys/dev/fdt/qcdwusb.c` (match `qcom,dwc3`:52,
  enable sequence:61-65), `sys/dev/fdt/xhci_fdt.c` (matches
  `snps,dwc3`/`qcom,snps-dwc3`, `xhci_snps_init` GCTL host-forcing +
  quirk props, `xhci_init_phys` usb-phy/phys fallbacks),
  `sys/dev/ofw/ofw_misc.h` (phy_device), `ofw_clock.h` (reset_device),
  `ofw_power.h` (power_domain_device), `ofw_power.c`/`ofw_clock.c`
  (no-provider no-op semantics), `sys/arch/arm64/conf/GENERIC`
  (qcdwusb:359, xhci:99, usb-at-xhci:460, uhub:463-464, ether
  drivers:531-546, udl:580), `sys/arch/arm64/dev/simplebus.c`
  (attach/descent), `sys/dev/fdt/amlusbphy.c` (PHY template),
  `sys/dev/fdt/files.fdt` (qcdwusb:743-745, xhci_fdt:248-249).
- In-tree: `kernel/qcgcc8998.c` (match strings:222-223, dummy-clock
  scope:71-97,358), `kernel/TAIMEN:22-40,120` (stage-1 trims USB),
  `research/taimen-dtb.md:149,255-262`, `docs/driver-matrix.md:27-33,35,43`,
  `research/upstream-openbsd.md:81,107,129-137`,
  `research/linux-references.md:26,34,40,82-85,179-184`.
- Linux master (fetched 2026-12-20): `arch/arm64/boot/dts/qcom/msm8998.dtsi`
  (usb@a8f8800/usb@a800000/phy@c010000/phy@c012000 nodes),
  `drivers/usb/dwc3/dwc3-qcom.c` (QSCRATCH 0x08/0x10/0x30,
  `dwc3_qcom_select_utmi_clk`, match table), `drivers/phy/qualcomm/phy-qcom-qusb2.c`
  (8998 layout/tbl/cfg, `qusb2_phy_init`), `drivers/phy/qualcomm/phy-qcom-qmp-usb.c`
  (msm8996 cfg, no 8998 match), `drivers/clk/qcom/gcc-msm8998.c` +
  `include/dt-bindings/clock/qcom,gcc-msm8998.h` (branch/BCR/GDSC
  offsets & IDs), `drivers/clk/qcom/reset.c` (BCR assert=set BIT0),
  `drivers/clk/qcom/gdsc.c` v6.6 (SW_COLLAPSE BIT0/POWER_UP BIT16).
- Downstream: calebccff/linux-wahoo `taimen/stable`
  `msm8998-google-wahoo.dtsi` (`&usb3`, `&usb3_dwc3`, `&qusb2phy` —
  HS-only proof); stock taimen base DTB (`/tmp/opencode/taimen-dtb/taimen-base.dts`:
  `ssusb@a800000`, `dwc3@a800000`, `qusb@c012000`, `ssphy@c010000`,
  `pm8998_l1/l2/l12/l24` rpm-smd-regulators, `gdsc_usb30`).
