# MDSS/DPU/DSI display scoping — OpenBSD port plan (research only, no code)

Status: **READ-ONLY research.** Owns only this file. Hardware facts are
from factory DTB/DTBO (host extraction under `/tmp/opencode/taimen-dtb/`,
summarised in `research/taimen-dtb.md` — metadata only, no blobs/dumps
committed), upstream Linux `msm8998.dtsi` + drm-msm DPU/DSI files
(local clones `/tmp/opencode/msm8998{,-mainline-linux}/`, torvalds
master fetched for `mmcc-msm8998.c`/`qcom,mmcc-msm8998.h`/single-file
catalog), downstream `msm8998-google-wahoo.dtsi` + `panel-lg-sw43402.c`
(calebccff `taimen-5.10-panel` clone), Android wahoo 4.4
`dsi-panel-sw*.dtsi` (sparse clone `/tmp/opencode/android-wahoo/`), and
OpenBSD 8.0 sources (`/tmp/opencode_a1/src/sys`:
`dev/fdt/{simplefb,qcdrm,rkdrm}.c`, `dev/pci/drm/`, `kernel/qc8998gcc.c`,
`kernel/TAIMEN`, `research/{taimen-dtb,linux-references,rpm-glink-plan,
early-console,c9-hw-data}.md`, `docs/{hardware,driver-matrix,device-tree,
architecture,boot-process}.md`).
Nothing has run on a phone: every runtime claim is **[VERIFY ON DEVICE]**.

## TL;DR verdict

1. **Display is XL and sits on the critical path of everything else.**
   The panel is a 1440×2880 LG AMOLED in **DSI command mode with
   DSC 1.1 mandatory** — there is no video-mode fallback, no
   uncompressed path, and no second (HDMI/DP) output wired on taimen
   (both disabled by DTBO frags 31/108, `research/taimen-dtb.md` §7d).
   A "just clone simplefb" or "video mode without DSC" shortcut does
   not exist past DISP0.
2. **Linux covers the SoC, not the phone.** Upstream has generic
   `qcom,msm8998-dpu` + `qcom,msm8998-dsi-ctrl` + `qcom,dsi-phy-10nm-8998`
   + MMCC + DSC blocks, but **no taimen panel at all**. The only
   mainline-style panel driver anywhere is downstream
   `panel-lg-sw43402.c` (319 lines, generated from vendor DT, sw43402
   only, itself questionable — §6.3). sw49408 has **no** driver in any
   tree examined; its sequence exists only as data (factory DTB /
   Android `dsi-panel-sw49408-…dtsi`).
3. **OpenBSD has no MSM DRM to extend.** `qcdrm.c` (170 lines) is an
   interrupt-aggregator stub matching only `qcom,sc8280xp-mdss` /
   `qcom,x1e80100-mdss`; there is no `qcom,msm8998-mdss` string in
   8.0 (`research/upstream-openbsd.md` §Qualcomm table). The imported
   Linux DRM core in `sys/dev/pci/drm/` serves PCI parts + `rkdrm`
   (516-line Rockchip glue) + `apldrm`; porting drm-msm would be a
   multi-thousand-line GPL import, not an OpenBSD driver. The scoped
   target here is therefore a **native fixed-mode `wsdisplay` driver**:
   one SSPP, LM split, DSC, DSI0 cmd-mode, one panel — no atomic
   modesetting, no output hotplug, no plane flexibility (§7).
4. **Clock/power deps are the long pole, not the panel file.**
   Display needs MMCC (not DISPCC — §3.1 correction), GCC GPLL0,
   RPM rails **l14 (1.88 V panel VDDIO) / l1 (0.88 V PHY) / l2 (1.2 V
   DSI ctrl)** + parents s5/s7/s3, rpmpd CX/MX levels, the MDSS GDSC,
   and (sw49408 only) PMI8998 LAB/IBB boost. None of that exists in
   OpenBSD today; RPM0–2 (`research/rpm-glink-plan.md`, ~1400–1850 LOC)
   is a hard prerequisite, with a firmware-left-on (enable-only)
   shortcut explicitly scoped at each rung (§3.4, §8).
5. **DISP0 (simplefb over ABL splash) is cheap and worth doing first,
   but it is a probe, not a milestone to trust.** `simplefb` already
   exists in `kernel/TAIMEN` (`simplefb* at fdt?`, `wsdisplay* at
   simplefb?`). Reusing `cont_splash_mem` needs shim synthesis of a
   `simple-framebuffer` node **after** probing the splash format
   (width/stride/format/color-order all **[UNKNOWN]**), and the
   reserved region currently lacks `no-map`, so the allocator will
   hand it out unless the shim/kernel reserves it (§8.1).
6. **Size: DISP0 ≈ 150–250 LOC of new logic; DISP1 (DSI+PHY+panel,
   no scanout) ≈ 1800–2600 cumulative; DISP2 (+DPU+DSC scanout) ≈
   3600–5100 cumulative; DISP3 (second panel + backlight variants) ≈
   +800–1500.** Excludes RPM/TLMM/GCC work already planned elsewhere.
   Linux equivalents for scale: `dsi_host.c` 2658 + `dsi_phy.c` 853 +
   `dsi_phy_10nm.c` 1060 + DPU1 `.c` set ≈ 18.8k lines — the OpenBSD
   subset is fixed-mode/single-panel, not a discounted copy (§9).

---

## 1. Hardware inventory: stock vs upstream vs downstream

| Block | Stock taimen (base + DTBO idx12) | Upstream Linux | Downstream (calebccff panel branch) |
|---|---|---|---|
| MDSS top | `qcom,mdss_mdp@c900000` (`mdss_mdp`), reg `0xc900000/0x90000` + `vbif_phys 0xc9b0000/0x1040`, IRQ SPI83 (`<0 0x53 0>`), `vdd-supply`=`gdsc_mdss`, `gdsc-core-supply`=`gdsc_bimc_smmu` phandle (shared GDSC proxy). Children: `mdss_fb0..3` (`qcom,mdss-fb`), `smmu_mdp_{unsec,sec}_cb`. | `qcom,msm8998-mdss` @`0xc900000/0x1000`, interrupt-controller (SPI83), clocks iface/bus/core, `power-domains=<&mmcc MDSS_GDSC>`, `iommus=<&mmss_smmu 0>`, children DPU/DSI0/DSI1/HDMI. | `&mdss { status="okay"; }` |
| DPU | (same node; vendor offsets: `mdss-mdp-reg-offset 0x1000`, SSPP VIG `0x5000/7000/9000/b000`, DMA `0x25000…`, LM `0x45000…`, INTF `0x6b000…`, PP `0x71000…`, **DSC `0x81000 0x81400`**, CDM `0x7a200`, AD `0x79000…`) | `qcom,msm8998-dpu` @`0xc901000/0x8f000` (+regdma/vbif/vbif_nrt), IRQ child 0 of mdss, clocks AHB/AXI/MNOC_AHB/MDP/VSYNC(19.2 MHz assigned), `power-domains=<&rpmpd RPMPD_VDDMX>`, ports INTF1→DSI0, INTF2→DSI1, INTF3→HDMI. Catalog: MDSS v3.0, 4 VIG + 4 DMA SSPP, LM0/1/2/5, DSPP0/1, PP0–3, INTF0 DP/1+2 DSI/3 HDMI, **DSC0/1 @DPU+`0x80000/0x80400`**, UBWC v1.0, src-split, 3d-merge. | (upstream driver, enabled) |
| DSI0 ctrl | `qcom,mdss_dsi@0` ranges wrapper; ctrl0 `qcom,mdss_dsi_ctrl0@c994000`, reg `c994000/0x400` (ctrl) + `c994400/0x7c0` (phy+pll) + `c828000/0xac` (mmss_misc); `lab-supply`/`ibb-supply`/`wqhd-vddio-supply` phandles; DTBO frag26 `hw-config="single_dsi"`, frag27 `qcom,dsi-pref-prim-pan` + GPIOs + `pinctrl mdss_{default,sleep}`, frag28 ctrl1 `disabled`. | `qcom,msm8998-dsi-ctrl` @`0xc994000/0x400` only; clocks byte/byte_intf/pixel/core/iface/bus, assigned byte/pixel src parents = PHY PLLs; `power-domains=<&rpmpd RPMPD_VDDCX>`; regulators vdd 0.9 V/367 mA, vdda 1.2 V/62.8 mA (`dsi_cfg.c:129-141`); `phys=<&mdss_dsi0_phy>`; IRQ child 4 of mdss. | `&dsi0 { status="okay"; vddio-supply=<&vreg_l14a_1p88>; panel@0 { compatible="lge,sw43402"; } }`, `data-lanes=<0 1 2 3>` |
| DSI1 ctrl | present in base, **disabled** by DTBO frag28. | same shape @`0xc996000`, IRQ child 5. | unused |
| DSI PHY0 | no separate node — phy window is reg[1] of ctrl0; sibling PLL nodes `qcom,mdss_dsi_pll@c994400` / `@c996400` (`qcom,mdss_dsi_pll_8998`, `qcom,dsi-pll-ssc-en`, `ssc-mode="down-spread"`) under the mdss tree. | `qcom,dsi-phy-10nm-8998` @`0xc994400/0x200` + lane `0xc994600/0x280` + pll `0xc994a00/0x1e0`; clocks iface (MMCC AHB) + ref (rpmcc XO); `#clock-cells=<1>` (pixel/byte PLL outputs), `#phy-cells=<0>`. | `&dsi0_phy { status="okay"; vdds-supply=<&vreg_l1a_0p875>; }` |
| HDMI/DP | in base DT; DTBO frags 31/108 `status="disabled"`, frag25 `qcom,mdss-pref-prim-intf="dsi"`. | present (DP INTF0, HDMI INTF3). | unused |
| Panel(s) | **24 panel-definition nodes** under `qcom,mdss_mdp` from DTBO frags 15–28/70–91, incl. `qcom,mdss_dsi_sw43402_dsc_qhd_cmd{,_rev1,_rev2}` + `…_sw49408_…`, plus `dsi_panel_pwr_supply{,_no_labibb}` + `sw49408_dsc_qhd_panel_pwr_supply`, TLMM sets for sw43402 (`research/taimen-dtb.md` §7d). Which is probed = kernel panel-ID match, not in DT (§9.3 there). | none (no panel node in `msm8998.dtsi`; boards add their own). | `lge,sw43402` only (sw49408: no driver found anywhere — `research/linux-references.md` Touch/Panel notes) |
| Splash | `splash_region@9d600000` `0x9d600000/0x2400000`, `label="cont_splash_mem"`, **no `no-map`**; DTBO frag95 adds `status="disabled"`; frags 16/18/20/24 merge `qcom,cont-splash-memory` under `mdss_fb0` (fb_primary). | no equivalent node upstream. | no equivalent (display0 alias commented out in wahoo dtsi) |

**Address identity check (stock → upstream):** same absolute windows,
different splits. Stock DPU base `0xc900000` + `mdp-reg-offset 0x1000`
= upstream `0xc901000`; stock DSC `0xc900000+0x81000 = 0xc981000` =
upstream `0xc901000+0x80000`. Stock LM/INTF/PP offsets carry the same
+0x1000 vendor shift — a driver written against upstream catalog
offsets (relative to `0xc901000`) must apply the shift when consuming
the stock node reg `0xc900000/0x90000`, or match `qcom,msm8998-dpu`
nodes synthesized by the shim and read stock `qcom,mdss_mdp` by
hardcoded offsets. This is the same stock-vs-upstream DT-shape
problem as GCC/RPM (§3.3); it does not go away by wishing.

## 2. Panels: sw43402 (×3 revs) and sw49408

All four taimen variants in factory DTBO idx12 (fragments 15–21) and
Android `dsi-panel-sw*.dtsi` are: `dsi_cmd_mode`, 60 Hz, 1440×2880,
24 bpp, `rgb_swap_rgb`, burst mode, 4 lanes, TE pin select 1,
`wr-mem-start 0x2c / continue 0x3c`, `dma-trigger="trigger_sw"`,
`mdp-trigger="none"`, `lp11-init`, `tx-eot-append`, ULPS enabled,
err-detect on. (Values below are from the DTBO decompile in
`/tmp/opencode/taimen-dtb/taimen-dtbo12.dts`, fragments 15–21, and
the matching Android `.dtsi` files; `research/taimen-dtb.md` §7d
summarises presence/selection only.)

| | sw43402 rev1 | sw43402 rev2 | sw43402 base | sw49408 |
|---|---|---|---|---|
| Timing (H fp/bp/pw) | 20/20/32 | 20/20/32 | 20/20/32 | 168/88/16 |
| Timing (V bp/fp/pw) | 20/20/4 | 20/20/4 | 20/20/4 | 10/9/1 |
| Htotal×Vtotal×60 (nominal pixel clk) | 1512×2924 ≈ 265 MHz | same | same | 1712×2900 ≈ 298 MHz |
| DSC config0 | encoders **2**, slice **720×16**, lm-split 720/720 | same | same | encoders **1** (`/* 3D Mux */` in Android dtsi), slice **1440×160**, lm-split 720/720 (see note) |
| DSC common | version `0x11` (1.1), scr `0x01`, bpc 8, bpp 8, block-prediction on, slice-per-pkt 1 | same | same | same |
| Panel timings word | `0x150505 0x201f0505 0x3030400` | same | same | `0x180505 0x90f0506 0x4030400` |
| t-clk-post / pre | `0x0b / 0x23` | same | same | `0x07 / 0x24` |
| Backlight | `bl_ctrl_dcs`, max level `0xe1` (225) | same | same | `bl_ctrl_wled`, min 1, max `0xfff` (4095) |
| Panel supply entries | `dsi_panel_pwr_supply_no_labibb` = **wqhd-vddio (l14) only** | same | same | `sw49408_…_pwr_supply` = **lab + ibb** (4.6–6.0 V range, see §3.2), post-on-sleep 10 ms on ibb |
| Extras | `te-check-enable`, `te-using-te-pin`, `lp11-init` | same | same | `partial-update-enabled`, `panel-roi-alignment 1440/160…`, `hor-line-idle` preset table, `suspend-ulps-enabled` |

Notes:

- **sw49408 lm-split vs slice mismatch is real DT data, not a typo to
  "fix":** config0 says lm-split 720/720 (two layer mixers, hence two
  DPU outputs) but encoders=1 with a full-width 1440×160 slice and
  the Android comment `/* 3D Mux */`. How the vendor stack merges one
  DSC encoder across two LMs (DSC merge / 3D mux block at
  `qcom,mdss-3d-mux-off` region) is **[UNKNOWN]** from DT alone and
  is a DISP3 investigation item; DISP2 should bring up whichever
  panel the dev unit actually has (§6.4).
- sw43402 rev1/rev2/base differ only in a handful of init-sequence
  bytes (second `e7` write tail, `lp-mode-on/off` `ca`/`e6` bytes,
  ALPM `51` brightness bytes) and ALPM command shapes — panel
  silicon rev selection, presumably by ID read. A driver that ships
  one rev's sequence against the wrong rev may still light (wrong
  gamma/ALPM) rather than fail clean — **[VERIFY ON DEVICE]** per rev.
- Physical size (for mode mm): sw43402 68×136 mm (`0x44`/`0x88`);
  sw49408 65×130 mm (`0x41`/`0x82`) — DT `mdss-pan-physical-*-dimension`.

## 3. Clock / reset / regulator dependencies

### 3.1 Correction: there is no DISPCC on MSM8998

The brief listed "MMCC, GCC, DISPCC". **DISPCC does not exist on
8998**: zero `dispcc` hits in factory base DTB and DTBO idx12
(host grep over both `.dts` decompiles), and upstream
`msm8998.dtsi` has exactly one display clock controller —
`qcom,mmcc-msm8998` @`0xc8c0000` (multimedia clock controller,
covers display+video+camera). DISPCC as a separate controller
arrives with SDM845+. (`docs/hardware.md:34`'s "(+CAMCC/DISPCC in
Android)" is imprecise for this SoC; CAMCC likewise does not appear
as a node in stock DT — camera clocks are MMCC branches too.)
OpenBSD scope is therefore: **one** new provider, `qmmcc8998`
(stock compatible `qcom,mmsscc-8998-v2`), plus the existing
GCC-8998 work. Do not budget a DISPCC driver.

### 3.2 Dependency inventory (from stock DT + upstream cross-check)

**MMCC** (`qcom,mmsscc-8998-v2` stock @`0xc8c0000/0x40000`,
`vdd_dig-supply` → `pm8998_s1_level` (RPM CX level),
`vdd_mmsscc_mx-supply` → `pm8998_s9_level` (RPM MX level);
upstream `qcom,mmcc-msm8998`, same address):

- Inputs (upstream names): `xo` (rpmcc XO, 19.2 MHz), `gpll0` +
  `gpll0_div` (GCC `GCC_MMSS_GPLL0_CLK{,_DIV}`), `dsi0dsi/dsi0byte/
  dsi1dsi/dsi1byte` (DSI PHY PLL outputs — MMCC byte/pixel
  `*_clk_src` RCGs take these as parents), `hdmipll`, `dplink`,
  `dpvco`, `extpclk_src`. Stock node encodes the same with vendor
  hashed GCC cell IDs (`clocks = <0x3e 0x79e95308 …>`, cf.
  `research/c9-hw-data.md` §1 vendor-cell warning).
- Display-relevant outputs (upstream IDs, `qcom,mmcc-msm8998.h`):
  `MDSS_AHB_CLK` 62, `MDSS_AXI_CLK` 64, `MDSS_MDP_CLK` 67,
  `MDSS_MDP_LUT_CLK` 68, `MDSS_VSYNC_CLK` 70,
  `MDSS_BYTE0_CLK` 72, `MDSS_PCLK0_CLK` 65, `MDSS_ESC0_CLK` 74,
  `MDSS_BYTE0_INTF_CLK` 82; sources `MDP_CLK_SRC` 43 (parents
  GPLL0/MMPLL5-out-even; table 85.7/100/150/171.4/200/275/330/
  412.5 MHz — DPU OPPs 171.4/275/330/412.5 MHz in upstream DT),
  `VSYNC_CLK_SRC` 44 (XO 19.2 MHz), `AHB_CLK_SRC` 45,
  `AXI_CLK_SRC` 46, `BYTE0_CLK_SRC` 16 / `PCLK0_CLK_SRC` 47
  (parents = DSI0 PHY PLLs, `CLK_SET_RATE_PARENT`).
  DSI1 mirrors (73/66/75/83) — **not needed** (single_dsi).
- Resets: `MDSS_BCR` 5, `THROTTLE_MDSS_BCR` 6 (upstream MMCC reset
  IDs; stock `#reset-cells=1` with vendor hashes).
- Power domain: `MDSS_GDSC` 4 (upstream MMCC GDSC). Stock equivalent
  is the standalone `qcom,gdsc@c8c2304` node (`gdsc_mdss`,
  `proxy-supply` = itself, `qcom,proxy-consumer-enable`) in the
  MMCC window — i.e. the same hardware GDSC register, presented as
  a vendor regulator instead of an MMCC power-domain cell.
- Linux `mmcc-msm8998.c` is 2880 lines covering camera/video/DP/
  HDMI trees + 10 alpha PLLs (MMPLL0/1/3/4/5/6/7/10). The display
  subset is ~15 branches + 6 RCGs + MDSS_BCR/GDSC; the rest is
  stub/dummy territory (§3.4).

**GCC** (`qcom,gcc-8998-v2` stock @`0x100000/0xb0000`; upstream
`qcom,gcc-msm8998`): display needs only `GCC_MMSS_GPLL0_CLK` /
`_DIV_CLK` outputs (MMCC parents) and implicitly XO aliveness.
No display-specific GCC branch besides those. Existing
`kernel/qc8998gcc.c` v0 already dummy-enables all non-UART IDs —
MMCC/GPLL0 count as "firmware left it running" until proven
otherwise (§3.4). GCC's own supplies are the RPM CX levels
(`vdd_dig{,_ao}` → `pm8998_s1_level{,_ao}`, `research/c9-hw-data.md` §1).

**RPM rails + domains** (all via the GLINK-RPM stack in
`research/rpm-glink-plan.md`; parent map there §6):

| Rail | Voltage (DT) | Consumer | Parent (must be on first) |
|---|---|---|---|
| pm8998 **l14** (`ldoa14`) | 1.88 V (`0x1cafc0`, min=max) | panel `wqhd-vddio` (both panels), DSI ctrl0 `wqhd-vddio-supply` | **s5** (SMPA5, 1.904–2.04 V) — wahoo DT `vdd_l7_l12_l14_l15-supply` |
| pm8998 **l1** (`ldoa1`) | 0.88 V (`0xd6d80`) | DSI PHY `vdda-0p9` / `vdds` (stock `vdda-0p9-supply=<0x67>`; wahoo `vdds-supply`) | s7 |
| pm8998 **l2** (`ldoa2`) | 1.2 V (`0x124f80`) | DSI ctrl `vdda-1p2` (stock `vdda-1p2-supply=<0x68>`; load 12560 µA in stock ctrl-supply-entries, 62800 µA upstream `vdda`) | s3 |
| pm8998 **s1_level / s9_level** | voltage-level 16..384 (rpmpd CX/MX encoding, **not µV**) | MMCC `vdd_dig` / `vdd_mmsscc_mx`; DPU `RPMPD_VDDMX`, DSI `RPMPD_VDDCX` (upstream) | vph_pwr (battery) |
| PMI8998 **LAB** (`qcom,lab@de00`) | range `0x4630c0–0x5b8d80` (4.6–6.0 V), init `0x5265c0` (DTBO frag23) | sw49408 panel supply `lab` only | SPMI (PMI8998 sid3), `qpnp-labibb-regulator` enabled by DTBO frag23 |
| PMI8998 **IBB** (`qcom,ibb@dc00`) | same range, init `0x53ec60`, post-on-sleep 10 ms | sw49408 panel supply `ibb` only | same |
| PMI8998 **WLED** (`qcom,leds@d800`, `qcom,qpnp-wled`) | boost + LED strings `0x10203`, ovp 29.6 V | sw49408 backlight (`bl_ctrl_wled`, max 4095) | SPMI; **not** an RPM rail — separate driver (cf. `qcpwm` LPG line already in `kernel/TAIMEN`) |

Stock-DT supply resolution (phandles are shipped-base values;
resolve dynamically at runtime, `research/c9-hw-data.md` §0):
ctrl0 `vdda-0p9=<0x67>`→l1, `vdda-1p2=<0x68>`→l2,
`wqhd-vddio=<0x69>`→l14, `lab=<0x18b>`/`ibb=<0x18c>`→LAB/IBB
children of `qpnp-labibb-regulator` under PMI8998@3. MDSS node
`vdd-supply=<0x2e>`→`gdsc_mdss`; MMCC supplies `0x57`/`0x59`→
s1_level/s9_level. Panel supply-entry nodes (`dsi_panel_pwr_supply*`)
carry only supply *names* + min/max/load — the name→phandle binding
is the ctrl0 props above. sw43402's `_no_labibb` variant therefore
means "panel power = l14 only; LAB/IBB phandles exist on ctrl0 but
the panel entry list never enables them" (and
`research/linux-references.md` notes upstream `pmi8998-lab-ibb`
"unused on taimen — panel uses `dsi_panel_pwr_supply_no_labibb`").
DTBO frag23 enables the labibb node unconditionally in the merged
tree; a driver must still only *enable* LAB/IBB for sw49408.

**TLMM GPIOs** (DTBO frag27 on ctrl0; downstream wahoo confirms):
reset **gpio94** (stock `<&tlmm> 0x5e 0`, wahoo `GPIO_ACTIVE_LOW` —
polarity flag difference, §6.3), TE **gpio10** (`0x0a`),
error-detect **gpio11** (`0x0b`, also ctrl0 `interrupts=<0x0b
0x2001>` + `interrupt-parent=<&tlmm>`), extra-ldo-vddio **gpio133**
(`0x85`), extra-ldo-vpnl **gpio21** (`0x15`). Pinctrl states
`mdss_dsi_active/te_active` (default) / `…_suspend` (sleep) from
base `pmx_mdss`/`pmx_mdss_te`. TLMM driver itself is prerequisite
work already tracked (`qcgpio` has no 8998; `kernel/qc8998tlmm.c`
staging exists).

**SMMU:** upstream MDSS claims `mmss_smmu` stream 0; stock has
`smmu_mdp_{unsec,sec}_cb` children (`iommus=<0xc7 0/1>`). OpenBSD
`smmu_fdt` matches no 8998 compatible (§1 table in
`research/upstream-openbsd.md`). Whether DPU DMA to a
`cont_splash_mem`/fb buffer works under ABL-left stream state
without an SMMU driver is **[UNKNOWN]** — DISP2 must either claim
the SMMU (separate milestone dependency) or prove bypass/identity
streaming on hardware. Do not assume.

**Interconnect:** no ICC nodes on 8998 upstream or stock (vendor
`qcom,msm-bus` vectors in stock DPU/DSI nodes are Android-only
bandwidth tables). Votes are clocks + rpmpd corners direct
(`research/rpm-glink-plan.md` §5). DISP2 corner policy: firmware
corner stands (no vlvl writes) until a performance API exists —
mirrors RPM2 recommendation there.

### 3.3 Stock hashed IDs vs upstream sequential IDs

The recurring tax (already documented for GCC in
`research/c9-hw-data.md` §1 and RPM in `research/rpm-glink-plan.md` §2):
stock consumer `clocks` cells for MMCC (`<0x2b 0x49a394f4 …>`),
GCC (`<0x3e 0x1e1965a3 …>`) etc. are large vendor u32 hashes, not
upstream IDs (MMCC 0–145, GCC 0–189). An OpenBSD MMCC provider
keyed on upstream IDs therefore **cannot be reached** by stock-DT
consumers via `clock_enable_all()` unless either (a) the shim
rewrites clock cells to upstream IDs, or (b) the display driver
enables MMCC clocks by *name/order* through an internal API
(stock `clock-names` strings are present and stable:
`mnoc_clk, iface_clk, bus_clk, core_clk_src, core_clk, vsync_clk,
lut_clk` on the MDP; `byte_clk, pixel_clk, core_clk, byte_clk_rcg,
pixel_clk_rcg, byte_intf_clk` on ctrl0; `xo, gpll0, gpll0_div,
pclk0_src, …` on MMCC itself). Recommendation mirrors the RPM
plan §2.3(a): **internal vote/enable API keyed by name for
bringup, provider registration for upstream-shaped DT later**;
shim cell-rewriting is a separate reviewed item, not display work.
The same applies inversely to resets/GDSC cells.

### 3.4 Enable-only (firmware-left-on) shortcut — scope per rung

Precedent: `kernel/qc8998gcc.c` v0 (dummy-enable all non-UART IDs,
header scope note 2) + `qcuartdm` assuming ABL-left UART clock +
no unused-clock GC in OpenBSD. ABL must have run the display (boot
splash on panel) before jumping to the payload, so at handoff the
MMCC branches, GDSC, DSI PHY PLL, l1/l2/l14 rails and LAB/IBB (if
sw49408) were very likely left **on**. DISP0 needs none of this
touched. DISP1/2 must treat "left on" as a hypothesis to falsify
per-resource (cold-boot gate, never warm-boot alone — same rule as
RPM2 gates in `research/rpm-glink-plan.md` §9), and the fallback is
T1-style re-assert subset votes (GDSC on, branches on, rails at DT
voltages, parents first), **not** a full reimplementation of the
Linux clock tree. Never vote XO/`s1_level` to 0 (root/CX rails,
RPM plan §4/§5 danger notes).

## 4. DSI host + 10nm PHY init complexity

### 4.1 Host (ctrl0 @0xc994000/0x400)

Upstream `dsi_host.c` is 2658 lines (all 6G hosts, video+cmd modes,
bonded DSI, DSC PPS plumbing, TE/error handling). The taimen subset
is much narrower and must be sized as such:

- Register programming for **cmd mode only**: `dsi_timing8214`
  horizontal/vertical cfg from panel porches (or the compressed
  equivalent — upstream computes `byte_clk` from `mode.clock` with
  DSC `dsc` parameters folded in; the exact formula sits in
  `dsi_host.c` `dsi_calc_clk_rates`/timing code and must be ported
  as arithmetic, not copied), ctrl/lane config (4 lanes,
  `lane_map_0123`, non-continuous clock for sw43402; sw49408
  `hor-line-idle` table), DMA trigger sw, TE pin select 1,
  `wr_mem_start 0x2c`/`continue 0x3c`, LP11 init, TX EoT append.
- DCS command transport in **LP mode** on/off-command states
  (`dsi_lp_mode` for on/off/lp-mode changes in all four variants;
  sw49408 off-command is `dsi_hs_mode`), plus readback for panel-ID
  attempts and PPS (DSC picture parameter set, sent by
  `mipi_dsi_compression_mode()` in downstream driver — on OpenBSD
  this is a DCS short/long write sequence computed from the DSC
  config, §5).
- Interrupts: mdss child 4 (upstream) vs stock TLMM error-detect
  GPIO11 edge (DTBO frag27) — two different interrupt sources for
  "panel error"; bringup should log both, require neither.
- `mmss_misc_phys` window (`0xc828000/0xac`, ULP clamp ctrl offset
  `0x14` in stock `qcom,mdss_dsi`) — one clamp register; include
  or explicitly skip with evidence, don't guess.

### 4.2 PHY (10nm, `qcom,dsi-phy-10nm-8998`)

Upstream `dsi_phy_10nm.c` (1060 lines) + shared `dsi_phy.c` (853)
contain: PLL rate calculation (decimal/fractional divider from
19.2 MHz ref, VCO range 1.0–3.5 GHz per `dsi_phy_10nm_8998_cfgs`,
out-dividers for byte/pixel clocks, save/restore PLL state),
lane initialization tables (generated `dsi_phy_10nm.xml.h` register
sequences), tuning (rescode offsets, drive LDO level default
400 mV; stock `qcom,platform-strength-ctrl` byte array on ctrl0 is
the vendor form of the same), and `DSI_PHY_10NM_QUIRK_OLD_TIMINGS`
(set for the 8998 cfg specifically — the old-timings path is
mandatory, not optional).

Complexity drivers specific to taimen:

1. **PLL parentage loop:** MMCC `byte0/pclk0_clk_src` RCGs take the
   PHY PLL outputs as parents (upstream `assigned-clock-parents`),
   while the PHY takes `MDSS_AHB_CLK` (MMCC) + XO (rpmcc) as
   inputs. OpenBSD `ofw_clock` has no parent-rate propagation
   (providers count themselves; cf. GCC v0 header), so the design
   must break the loop manually: PHY driver owns PLL programming
   and registers pixel/byte as its own clock outputs; MMCC treats
   `pclk0_src/byte0_src` rates as cached-from-PHY (enable-only
   branches). A generic "set parent then set rate" sequence like
   Linux CCF is out of scope.
2. **SSC disagreement:** stock PLL nodes carry
   `qcom,dsi-pll-ssc-en` + `ssc-mode="down-spread"`; upstream
   `dsi_pll_setup_config()` sets `ssc_freq 31500, offset 5000,
   enable_ssc=false`. Which the panel/EMI reality needs is
   **[UNKNOWN]**; bringup default = SSC off (upstream), flag the
   divergence, revisit only with evidence.
3. **Jam/re-init risk:** if ABL's PHY programming is left running
   and DISP1 re-programs it, a PLL relock window can glitch the
   panel (cmd-mode GRAM should survive a link glitch; the panel
   itself is not reset unless we drive gpio94). Order matters:
   configure PHY → wait lock (poll status, bounded) → only then
   raise HS-traffic enables. LP-mode DCS writes for panel init do
   not need the HS PLL locked at all — sequence panel `on-command`
   in LP first, lock PLL for scanout (the downstream driver does
   panel prepare (LP) before DSI host transfer enables HS for
   wr_mem; keep that ordering).
4. **Rate target is DSC-reduced, not pixel-clock raw:** nominal
   pixel clocks are ≈265 MHz (sw43402) / ≈298 MHz (sw49408) from
   porches, but the link carries DSC-compressed bytes (8 bpp vs
   24 bpp source) — byte clock and PLL VCO follow the upstream
   `dsi_host` calculation with `dsc` present, *not* `mode.clock`
   alone. Getting this wrong lights nothing or corrupts slices;
   it is the single most likely DISP2 debugging sink. Budget for
   a first-boot register-dump comparison against ABL-left PHY
   state (read-only dump before any write, shim or kernel probe)
   to learn what rate ABL actually chose.

## 5. DPU + DSC encoder block

### 5.1 What the hardware path is (cmd mode)

DRAM fb → SSPP (VIG0, possibly VIG0+VIG1 for split-plane) → LM0/LM1
(`lm-split 720/720`) → DSPP0/1 (bypass: no PCC/GC/IGC for bringup;
stock `qcom,mdss-pp-offsets` describe where they live, not that
they're needed) → **DSC encoder(s)** → pingpong0/1 (cmd-mode
autoprefresh/TE sync) → INTF1 (DSI0) → DSI host → panel GRAM.
Panel then refreshes itself from GRAM on TE; the DPU only writes
GRAM on frame push (`wr_mem 0x2c…0x3c` burst per
`mdp-transfer-time-us 0x3a98` = 15000 µs budget in DT).

Minimal OpenBSD pipeline (DISP2) is exactly that chain with:
1 SSPP format (XRGB8888 linear, no UBWC — UBWC v1.0 exists in
hardware but compressed-fb formats multiply format/stride/vbif
work; linear first), 2×LM (split is mandatory at 1440 wide:
`max_mixer_width` catalog 2560 but panel config splits 720/720 —
follow the panel config, not the catalog max), DSPP bypass,
PP0/PP1 TE-driven, INTF1 only. VBIF QoS: stock defaults
(`ot-rd/wr-limit 0x20`, `vbif-qos-rt 1,2,2,2`) + catalog perf
(6.7 Gpx/s budget) can be programmed as constants; dynamic
danger/safe LUT scaling is DISP3+ polish.

### 5.2 DSC encoder specifics

- Blocks: DSC0/DSC1 at DPU+`0x80000/0x80400`, len `0x140` each
  (upstream `dpu_3_0_msm8998.h` `msm8998_dsc[]`; stock
  `qcom,mdss-dsc-off <0x81000 0x81400>` from `0xc900000` base —
  same absolute regs, §1 note).
- sw43402 uses **both** encoders (slice 720×16 ×2 = full width,
  1440/16=180 slice rows). sw49408 uses **one** encoder
  (slice 1440×160, 18 rows) via 3D mux (§2 note — merge path
  **[UNKNOWN]**).
- Register programming is the `dpu_hw_dsc.c` (212 lines) shape:
  `DSC_COMMON_MODE` (cmd bit: `!(mode & DSC_MODE_VIDEO)` —
  cmd-mode sets initial_lines+1), `ENC` (bpp 6.4-fixed packing:
  `bits_per_pixel` is in 1/16-bit units in `drm_dsc_config`
  convention — 8 bpp ⇒ value 128; LSB/bpp packing in
  `dpu_hw_dsc_config()` lines 58–71 is the reference arithmetic),
  `PICTURE`, `SLICE`, `CHUNK_SIZE`, `DELAY`, `SCALE_*`, `BPG_OFFSET`,
  `DSC_OFFSET`, `FLATNESS`, `RC_MODEL_SIZE`, `RC`, then threshold
  tables (`RC_BUF_THRESH`×14, `RANGE_MIN/MAX_QP`×15,
  `RANGE_BPG_OFFSET`×15).
- **The RC parameters are computed, not tabulated in DT.** Stock
  panel DT gives only slice geometry + bpc/bpp + dims. The
  `drm_dsc_config` fields (initial dec/xmit delay, scale values,
  bpg offsets, rc_model_size, quant incr limits, buf thresholds,
  qp ranges) come from the DSC 1.1 PPS generation rules
  (Linux `drm_dsc.c` helpers / `dpu_encoder_dsc_initial_line_calc`
  for `initial_lines`). OpenBSD must reimplement that arithmetic
  natively (it's ~150 lines of integer math given pic/slice/bpp)
  and send the resulting PPS to the panel over DSI — the panel
  decodes with the same PPS, so encoder and PPS must agree
  bit-exactly or the panel shows slice corruption. sw43402 vs
  sw49408 produce different PPS purely from geometry inputs.
- Version: DSC 1.1 (`0x11`), SCR 1.0 — no v1.2+ features needed.

### 5.3 What is deliberately out of DISP2

Atomic modesetting/planes/cursors, UBWC, scaling (QSEED3),
rotation, writeback, INTF0/2/3 (DP/DSI1/HDMI), bonded DSI, dynamic
clocks/corners, ALPM (ambient-light `51` brightness stepping in
panel DT — needs a light sensor path that doesn't exist yet),
partial update (sw49408 ROI commands), EDID-like mode lists
(single fixed mode). Each is DISP3 or "never" until a consumer
exists. The Linux `dpu_encoder.c`/`dpu_crtc.c`/`dpu_plane.c`/
`dpu_rm.c` resource-manager machinery (2556+1618+1542+667 lines)
is the thing being avoided — on OpenBSD this maps to a fixed
pipeline programmed once at attach/enable, reprogrammed only on
suspend/resume or fb flip.

## 6. Panel init sequence source

### 6.1 Answer: yes — factory DTB carries complete sequences

`research/taimen-dtb.md` §7d established that DTBO idx12 adds all
24 panel nodes (fragments 15–28, 70–91) under
`qcom,mdss_mdp@c900000`, and the host decompile
(`/tmp/opencode/taimen-dtb/taimen-dtbo12.dts`, not committed)
shows each taimen-relevant node carrying full vendor-encoded
`qcom,mdss-dsi-on-command` bytearrays (with per-command
delay/state framing), `post-panel-on-command`, `off-command`,
`lp-mode-on/off`, ALPM command sets, reset sequence, timings
word, DSC config0 child, supply-entry phandle, and backlight
control type. The Android source equivalents
(`arch/arm64/boot/dts/lge/dsi-panel-sw43402-dsc-qhd-cmd{,-rev1,-rev2}.dtsi`,
`dsi-panel-sw49408-dsc-qhd-cmd.dtsi`; 191–243 lines each) contain
the same parameters in source form.

Policy constraint (from `research/taimen-dtb.md` header): no
DTB/DTBO blobs or `.dts` dumps are committed to this repo — they
lived only under `/tmp`. A driver therefore cannot "read the
sequence from DT at runtime" on OpenBSD the way Android mdss does
(stock DT shape is vendor-format anyway — circular dependencies
on phandles, supply-entry name matching, panel-ID selection).
The port must **transcribe the needed sequences as driver data**
(one or two panels, not 24), which is exactly what both prior
art trees did:

### 6.2 Android `.dtsi` (source of truth for data)

Use `dsi-panel-sw*.dtsi` as the transcription source: it's the
same data as the factory DTB (DTBO was compiled from these
overlays — fragment counts/values match), in reviewable source
form, and it's the file a reviewer can diff against Google's
GPL kernel. Decode the vendor framing once (each `on-command`
element: DCS type/delay/VC/len/params — 6-byte header per command
in the encoding seen in DTBO: `39 01 00 00 <delay-lo> <delay-hi>
<len> <payload…>`, `15 …` for short writes, `05 …` for generic
shorts — confirm framing against Android mdss parser before
transcribing, **[VERIFY]**), then emit plain DCS byte tables.

### 6.3 Downstream `panel-lg-sw43402.c` — cross-check, not gospel

The 319-line downstream driver states in its header it was
"Generated with linux-mdss-dsi-panel-driver-generator from vendor
device tree". Its `lg_sw43402_on()` sequence (unlock `b0/b2`,
`35` TE on, exit-sleep `11` + 60 ms, `e7`…`53 00`→`55 0c`,
`fb/ed/e2`, 90 ms, second `e7`, 20 ms, then
`mipi_dsi_compression_mode(true)` in `prepare()`) closely tracks
the DTBO **rev1** node — but with deviations a porter must catch:

- **Mode is half-width in the live path:** `get_modes()` installs
  only `lg_sw43402_mode` (720×2880); the full 1440×2880
  `lg_sw43402_mode_full` is defined but unused. Whether that's a
  deliberate single-LM workaround, a generator bug, or proof the
  branch never displayed full width is **[UNKNOWN]** — pmOS
  taimen status was "Screen Broken" at wiki time
  (`research/linux-references.md`), and the branch commit is
  literally "panel crap". Treat the driver as a sequence-shaped
  hint, **not** as proof of a working 1440×2880 path.
- **Reset polarity inversion is via GPIO flag:** driver toggles
  logical 0→1→0 with 10 ms sleeps; wahoo DTS declares
  `reset-gpios=<&tlmm 94 GPIO_ACTIVE_LOW>`, netting the DT
  physical sequence `<1 10, 0 10, 1 10>`. Stock DT encodes gpio94
  as `<&tlmm 0x5e 0>` with no flag cell — polarity must come from
  the driver's knowledge (ACTIVE_LOW), not stock DT parse.
- **No DSC config in probe:** nothing sets `dsi->dsc` pic params
  in the file; `mipi_dsi_compression_mode()` relies on the DSI
  host/bridge having them (upstream dpu encoder fills from
  connector `dsc` — which this panel never provides). Another
  sign of WIP state; PPS generation (§5.2) is on the porter.
- Backlight is DCS (`0x51`, driver sends raw u16 with a commented
  byte-swap question) max 1023 in driver vs DT `bl-max-level
  0xe1` (225) — driver default brightness 255 already exceeds DT
  max. **[VERIFY]** clamp semantics on HW.

### 6.4 Panel detection (which of the four?)

DT does not encode selection (`research/taimen-dtb.md` §7d/§9.3:
"`qcom,dsi-pref-prim-pan` is a boolean flag, not a selection").
Android mdss selects by panel-ID read over DSI (LP-mode DCS read
after reset/unlock) and/or board rev — the exact ID register and
values are **not** in the DT or the sparse Android clone examined
(`drivers/video/msm/mdss/` absent in the sparse checkout).
OpenBSD bringup options, in order:

1. **Hardcode for the dev unit** once its panel is identified by
   external means (device teardown reports, `getprop` panel props
   on stock Android, or trial: only the correct unlock sequence
   leaves the panel responsive to a subsequent DCS read/TE).
2. ID-read detection (unlock `b0` proprietary prefix differs per
   panel family — sw43402 `b0 20 43`, sw49408 `b0 ac` — followed by
   a vendor ID read) — DISP3.
3. Rev1/rev2/base sw43402 selection similarly by ID — until then,
   ship rev1 (matches downstream generator output) and validate
   gamma/slices on HW; wrong-rev risk (§2) accepted explicitly.

Do not implement "try all four sequences" blind: a wrong unlock
sequence can leave the panel in an undefined state requiring
power-cycle (rails off via l14/LAB disable is the recovery path).

## 7. OpenBSD integration shape

- **No DRM/KMS port.** `qcdrm.c` stays a stub (its MDSS interrupt
  aggregator pattern — `simplebus` parent + `fdt_intr_register`
  child demux, 170 lines — *is* reusable shape for the upstream
  `qcom,msm8998-mdss` node if the shim synthesizes upstream DT;
  stock node is `qcom,mdss_mdp` with its own IRQ SPI83 and
  `interrupt-controller` flag, so a stock-matching variant is
  ~50 lines of match-string delta). Actual scanout attaches as a
  native `wsdisplay` device (pattern: `simplefb.c`/`ssdfb.c`
  accessops + `rasops`), single fixed mode 1440×2880×32 (or one
  720-wide LM mode only if hardware proves split impossible —
  escape hatch, not plan A).
- **Module split (proposed names, `qc*` convention):**
  `qcmmcc8998` (MMCC subset provider, §3), `qcdsi8998` (host+PHY,
  §4 — one file, PHY as sub-function registered as clock/phy
  provider), `qcdpu8998` (DPU+DSC fixed pipeline, §5),
  `qcpanel{sw43402,sw49408}` (DCS sequences + backlight glue,
  §6), `qclabibb` (PMI8998 LAB/IBB regulator, sw49408 only,
  can fold into SPMI regulator work). Config lines land only
  with their ladder rung (DISP0 needs none — `simplefb` already
  in `kernel/TAIMEN:131-132`).
- **FDT consumption:** match stock compatibles
  (`qcom,mmsscc-8998-v2`, `qcom,mdss_mdp`, `qcom,mdss-dsi`/
  `qcom,mdss-dsi-ctrl`, `qcom,mdss_dsi_pll_8998`) *and* upstream
  fallbacks (`qcom,mmcc-msm8998`, `qcom,msm8998-dpu`,
  `qcom,msm8998-mdss`, `qcom,msm8998-dsi-ctrl`,
  `qcom,dsi-phy-10nm-8998`), reading clocks/regulators/GPIOs by
  **name** (§3.3). Phandles resolved at runtime always.
- **Console policy:** serial (UARTDM) stays console. The fb must
  never steal `cn_tab`: keep `/chosen/stdout-path="serial0"` +
  `/aliases/serial0` verbatim (`research/taimen-dtb.md` §8,
  `research/early-console.md` §4.3 — efiboot GOP lesson). DISP0
  fb attaches non-console; DISP2 `wsdisplay` likewise unless a
  deliberate later decision says otherwise.

## 8. Ladder DISP0–DISP3

### DISP0 — simplefb over ABL splash (intermediate milestone)

Goal: text on the already-lit panel with **zero** DPU/DSI/MMCC
programming. ABL has initialized DPU+DSI+panel and is scanning
(or has pushed) a splash frame; cmd-mode panel GRAM retains it
independently of the DPU. Two sub-cases with very different
effort — probe distinguishes them:

- **DISP0a — GRAM persistence only.** Kernel never touches
  display hardware; panel keeps showing the ABL frame forever
  (static image, no updates). Achievable by doing nothing except
  not breaking it (no clock GC exists; ensure no driver claims
  MDSS/GDCC display branches destructively). Value: proves the
  panel survives OpenBSD boot (no rail/clock regression from
  other drivers), gives a "screen still on" heartbeat. Risk:
  first display-driver probe that touches resets/GDSC kills it.
- **DISP0b — live simplefb scanout reuse.** Kernel writes text
  into the splash buffer while ABL's DPU configuration keeps
  scanning it out. Requires: (i) splash format probe (below),
  (ii) allocator exclusion for `cont_splash_mem`, (iii) shim
  synthesizes a `simple-framebuffer` node
  (`compatible`, `reg=<0x9d600000 0x2400000>`, `width`, `height`,
  `stride`, `format` — the exact props `simplefb_init()` reads,
  `simplefb.c:230-244`; formats table `:49-60` accepts
  `x8r8g8b8`/`a8r8g8b8`/`x8b8g8r8`/…).

**Format unknowns (all [UNKNOWN] until probed):**

| Question | Why it matters | Probe (read-only, pre-driver) |
|---|---|---|
| Pixel format / channel order | `format` prop must match table exactly; panel DT says `rgb_swap_rgb` (a DSI color-order flag, not fb layout) | Dump first/last rows of `0x9d600000` via shim (serial hexdump of samples); correlate with known ABL splash (white/red logo on black): byte order of known colors disambiguates XRGB vs XBGR vs ARGB |
| Width/height | assumed 1440×2880 from panel DT; ABL could scan a cropped/scaled mode | Row-periodicity autocorrelation of the dump (repeat stride ⇒ stride, see next) |
| Stride | `stride` prop is separate from width×bpp; padded strides common (e.g. 1440×4=5760 vs aligned 5888?) | Autocorrelation period + known-image edge alignment at several y |
| Is it linear (not UBWC/tiled)? | rasops needs linear; UBWC would need detiling = no-go | Visual structure/autocorrelation; flat black regions + logo edges look linear if rows correlate |
| Which buffer offset is live? | 36 MiB region fits ~2× 32 bpp frames (2×16.6 MB); DPU might scan buffer 1 while ABL wrote buffer 0 | Look for two dissimilar valid images in the region; check MDSS regs read-only (SSPP src0 addr) via shim probe if reachable |
| Alpha/x byte value | `a8…` vs `x8…` format string choice | Sample alpha byte over opaque logo pixels (0x00 vs 0xff) |
| Allocator exclusion | region has **no `no-map`** (base DT) and DTBO frag95 only adds `status="disabled"` — OpenBSD `/memory` minus `no-map` carveouts (`research/early-console.md` §2.2/`initarm`) may hand it to the allocator | Shim copy: add `no-map` to `splash_region@9d600000` (shim patch list item) **or** verify disabled-node handling on HW; log a canary pattern and check survival post-boot |
| DPU still scanning at handoff? | If ABL stopped the DPU (cmd-mode: panel GRAM holds frame, DPU idle), writing the buffer shows nothing — DISP0b impossible, only DISP0a | Read INTF/SSPP enable bits read-only; or write a test pattern into buffer[0] from shim and observe panel (only on authorized HW runs) |

Gate DISP0b: cold-boot serial log shows `simplefb0: 1440x2880,
32bpp` (non-console attach) **and** a human-verifiable text
render on panel. Warm-boot alone does not pass (ABL state may
differ). Size: shim node synthesis + canary/reservation + probe
tooling ≈ **150–250 LOC** new (driver side reuses existing
`simplefb.c`, 396 lines, unmodified). Difficulty **S–M**, risk is
entirely format/state unknowns above.

### DISP1 — DSI + 10nm PHY + panel init (no scanout)

Goal: OpenBSD drives reset GPIOs, rails, PHY PLL and LP-mode DCS
to bring the panel from off to on-command-complete (display
still dark or showing panel-internal state), proving §4/§6
without DPU variables. Contents: MMCC subset enable-only (or
real branches if DISP0 falsified left-on), GDSC on, l14/l1/l2
rails (+parents) via RPM2-era votes or dummy-proven-on, PHY PLL
lock at computed rate, DCS write transport, panel sequence,
DCS backlight to a fixed level (sw43402) — display-on with
garbage/blank GRAM is success here (proves init + PPS acceptance
partially; PPS itself is validated at DISP2 slice integrity).
Gate: cold boot, panel visibly unblanked after `on-command`
sequence, DCS readback (if ID read implemented) matches
expectation, no hangs in PLL lock polls. Size: qmmcc subset
300–450 + qcdsi host/PHY 1300–1900 + panel sw43402 250–350 ≈
**1850–2650 new LOC** (cumulative with DISP0; assumes RPM/TLMM
prerequisites exist). Difficulty **L** (PLL/rate math + polarity/
sequence details).

### DISP2 — DPU + DSC fixed-mode scanout (first real fb)

Goal: `wsdisplay` 1440×2880×32 on the DISP1 panel via §5.1 chain:
SSPP VIG0 (+VIG1 if split requires two pipes for one fb —
upstream `dpu_encoder` assigns 2 SSPP/LM/PP for split 1440;
budget both), LM0/LM1, DSPP bypass, DSC0 (+DSC1 for sw43402),
PP0/PP1, INTF1, DSI wr_mem push on TE (gpio10 IRQ or pingpong
vblank IRQ — pick pp `intr_done`, log TE GPIO as cross-check).
Includes DSC PPS generation (§5.2) shared with panel driver.
Gate: cold boot → OpenBSD text/logo rendered full-frame,
slice-aligned (no 16-line shear — the DSC `initial_lines`
calculation is the usual suspect), stable ≥60 s, clean
suspend-blank/unblank optional at this rung. Size: DPU fixed
pipeline 1200–1800 + DSC/PPS 300–500 + wsdisplay glue 300–500 ≈
**+1800–2800** (cumulative ≈3600–5400). Difficulty **XL** —
largest single rung; failure modes are silent (wrong offset/
stride/DSC param = corrupt image, no error).

### DISP3 — second panel, backlight variants, polish

- sw49408 driver (sequence transcribe ~600+ bytes of DCS from
  Android dtsi, timing/DSC-1-encoder/3D-mux path §2/§5.2,
  `hor-line-idle` + partial-update initially ignored),
  LAB/IBB regulator driver (250–400 LOC, PMI8998 SPMI) + rail
  sequencing (lab/ibb post-on-sleep 10 ms), WLED backlight
  (PMI8998 WLED/LPG via SPMI — reuse `qcpwm` exploration;
  `wsdisplay` brightness ioctl → WLED max 4095 vs DCS 225 clamp
  per panel).
- Panel detection (ID read, §6.4) + sw43402 rev selection.
- Panel power-off sequence (off-command states differ per panel:
  sw49408 off is HS-mode), ULPS suspend entry, ALPM only if a
  light-sensor consumer ever appears (default: never).
- Explicitly never (without new hardware/consumer): DSI1, DP,
  HDMI, bonded DSI, UBWC, scaling/rotation, writeback.

Size: **+800–1500**. Difficulty **L**.

### Totals

| Rung | New LOC (est.) | Difficulty | Hardware gate |
|---|---|---|---|
| DISP0 | 150–250 | S–M | splash text visible, cold boot |
| DISP1 | 1850–2650 cum. | L | panel on after DCS init, cold boot |
| DISP2 | 3600–5400 cum. | XL | full-frame render, slice-clean |
| DISP3 | +800–1500 | L | second panel + both backlights |
| Prereqs (not counted) | RPM0–2 ~1400–1850 (`rpm-glink-plan.md`); TLMM; GCC-real | — | — |

For scale: Linux subset equivalents are `dsi_host.c` 2658 +
`dsi_phy.c` 853 + `dsi_phy_10nm.c` 1060 + `dsi_cfg/manager` ~1000 +
DPU1 `.c` ≈ 18.8k lines (incl. atomic/RM machinery DISP2 avoids) +
`mmcc-msm8998.c` 2880 (all multimedia, display subset ~15%) +
panel 319. The OpenBSD estimates above are the fixed-mode subset
natively written — the discount is scope (one mode, one pipe, no
atomic), not translation.

## 9. Risks and open questions

1. **ABL handoff state is the DISP0/DISP1 unknown that gates
   everything:** DPU scanning or idle? PHY PLL rate/value?
   MMCC/GDSC on? rails on? Each is a one-bit cold-boot experiment
   with a read-only register/rail dump from the shim *before* the
   kernel touches anything. Budget probe infrastructure first;
   do not debug DISP2 by trial-and-error writes.
2. **Panel installed in the dev unit is unknown** (sw43402 vs
   sw49408, and rev). Determine before DISP1 coding finishes —
   wrong-panel sequences waste the rung (§6.4). Touch variant
   correlation (STM-FTM4 vs SW49408-touch, §7c of
   `research/taimen-dtb.md`) is a hint at best (both trees carry
   both; final status depends on fragment order/ABL behavior,
   itself **[VERIFY]**).
3. **DSC PPS/encoder agreement** (§5.2) and **DSI byte-clock with
   compression** (§4.2.4) are the two silent-corruption risks;
   both need ABL-state comparison dumps to validate the math
   before blaming sequences.
4. **Downstream `panel-lg-sw43402.c` may never have worked at
   full width** (§6.3: 720-mode live path, no DSC config). If
   DISP1/2 stall, the fallback reference is the Android sequence
   data + upstream encoder math, not more downstream-driver
   archaeology.
5. **SMMU stream state** (§3.2): DISP2 FB DMA may fault silently
   (black screen) if ABL tore down streams. Probe via MDSS
   interrupt/error registers; claiming `arm,smmu-mmss` is a
   separate milestone dependency (M4/M6 in `docs/driver-matrix.md`).
6. **Stock DT has no `power-domains`/`resets` on display nodes**
   (vendor encoding, §3.3) and no upstream-shaped children
   (ports/graphs). Lead decision pending (same as RPM plan §2):
   name-keyed internal APIs for bringup (recommended) vs shim
   DT synthesis to upstream shape. Display must not silently
   widen the shim-surgery surface.
7. **WLED/LAB-IBB drivers are SPMI work, not RPM work** — do not
   book them under RPM2 rails. sw43402-only bringup (DISP1/2 on
   that panel) avoids both; sw49408 forces them (DISP3).
8. **Thermal/power:** LAB boost at 4.6–6.0 V + WLED boost are the
   highest-power rails in the phone display path; enable-load
   values exist in DT (100 mA class) — respect ramplimits in DT
   (`qpnp-lab-…-limit-maximum-current` etc.) rather than
   boolean on/off if/when implementing `qclabibb`.
9. **Boot-time budget:** `bsd.rd` 40 MiB partition is a DISP2+
   config concern (DRM-stack-sized additions were trimmed from
   TAIMEN for this); native fixed-mode drivers (~5k LOC ≈ tens
   of KiB text) are not a size risk, a Linux-DRM import would be.

## Appendix A — source map

| Topic | Source |
|---|---|
| Stock nodes/addresses/phandles, splash region, 24 panels, frags 15–28/70–91/95, GPIOs | `research/taimen-dtb.md` §3/§7a/§7d/§8 (host decompiles `/tmp/opencode/taimen-dtb/{taimen-base,taimen-dtbo12}.dts` — not committed) |
| GCC/MMCC vendor cell IDs, supply phandles `0x57/0x59` | `research/c9-hw-data.md` §1; base `.dts` MMCC node (`qcom,mmsscc-8998-v2@c8c0000`, supplies, `xo/gpll0/…` clock-names) |
| Upstream DT shape (MMCC/DPU/DSI/PHY nodes, OPPs, assigned clocks) | torvalds `msm8998.dtsi` (mmcc @c8c0000, mdss/dpu/dsi0/dsi1/phy nodes) via `/tmp/opencode/msm8998/msm8998.dtsi:2791-3076` |
| MMCC IDs (MDSS_* 62–83, GDSC 4, BCR 5/6), MDP/VSYNC/AHB/AXI RCG tables | torvalds `include/dt-bindings/clock/qcom,mmcc-msm8998.h`, `drivers/clk/qcom/mmcc-msm8998.c` (2880 lines, fetched master) |
| DSI regulators/clocks cfg, PHY 10nm cfg/quirks/tuning | `/tmp/opencode/msm8998-mainline-linux/drivers/gpu/drm/msm/dsi/{dsi_cfg.c:125-142,phy/dsi_phy_10nm.c:935-1060}` |
| DPU catalog (8998 SSPP/LM/DSPP/PP/DSC@0x80000/INTF, perf) | torvalds `disp/dpu1/catalog/dpu_3_0_msm8998.h` (fetched master); older clone `dpu_hw_catalog.c` (DSC unset there — stale, do not cite) |
| DSC register programming | `dpu_hw_dsc.c` (212 lines, local clone) |
| sw43402 driver (319 lines, generated-from-DT header, 720-mode live path, DCS backlight) | calebccff clone `drivers/gpu/drm/panel/panel-lg-sw43402.c` |
| sw43402/sw49408 sequences, timings, DSC config0, supplies | factory DTBO frags 15–21 (above) ≡ Android `arch/arm64/boot/dts/lge/dsi-panel-sw{43402,49408}-*.dtsi` (`/tmp/opencode/android-wahoo/…`, 191–243 lines each) |
| Wahoo board enables (l14 vddio, l1 vdds, reset gpio94 ACTIVE_LOW, TE gpio10) | calebccff `arch/arm64/boot/dts/qcom/msm8998-google-wahoo.dtsi` (`&dsi0`, `&dsi0_phy`, `&tlmm` blocks) |
| RPM rails/parents, rpmpd CX/MX, enable-only tiers | `research/rpm-glink-plan.md` §4–§9 |
| OpenBSD: no msm8998 DRM match, qcdrm stub shape, simplefb props/formats | `research/upstream-openbsd.md` (Qualcomm table); `/tmp/opencode_a1/src/sys/dev/fdt/{qcdrm.c:65-108,simplefb.c:49-60,222-255}` |
| Console non-steal rule for fb | `research/early-console.md` §4.3; `research/taimen-dtb.md` §8 |
| Existing config state | `kernel/TAIMEN:27-28,42,131-132` (no DRM/display; simplefb+wsdisplay present) |
