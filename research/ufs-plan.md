# C.9 UFS storage path — plan (research only, no code changed)

Status: **READ-ONLY research.** Owns only this file. Hardware facts are
from factory DTB/DTBO (host extraction, `/tmp/opencode/taimen-dtb/`,
summarised in `research/taimen-dtb.md` + `research/c9-hw-data.md`),
upstream Linux (`gcc-msm8998.c`, `phy-qcom-qmp-ufs.c`, `msm8998.dtsi`,
downstream wahoo DTS), Android wahoo 4.4 glue (host tree
`/tmp/opencode/android-wahoo/`), and OpenBSD `-current`/8.0 sources
(host tree `/tmp/opencode/openbsd-src-research/`). Items needing the
real phone are marked **[VERIFY ON DEVICE]**.

## TL;DR verdict

1. **UFS0 is plausibly a config-only experiment.** OpenBSD's
   `ufshci_fdt_attach()` calls `clock_enable_all()` and
   `phy_enable("ufsphy")` but **ignores both results**, and the OFW
   clock/PHY frameworks silently no-op when no provider is registered
   (`ofw_clock.c:112-124`, `ofw_misc.c:214-236`). ABL must have used
   UFS (XBL loads ABL from UFS; ABL loads `boot_b` from UFS) with the
   controller powered, PHY trained and link up at shim handoff, and
   the shim never touches UFS/GCC/RPM. OpenBSD has no unused-clock
   garbage collection, so firmware-left-on state should survive into
   the kernel. Adding just `ufshci* at fdt?` (+ existing `sd*`) to
   TAIMEN/TAIMENRD may print `ufshci0: UFSHCI 2.1` and find `sd0`
   with **zero new drivers**. **[VERIFY ON DEVICE]**
2. If that fails at HCE/LINKSTARTUP, the next step is **not** the full
   RPM stack: it is a minimal GCC-UFS branch-enable provider (10 CBCR
   bits + GDSC bit, §2.1) keyed by the **factory DTB hashed clock
   IDs**, which the sibling `qcgcc8998` v0 (dummy-enable all IDs,
   `kernel/qcgcc8998.c:63-97`) already approximates.
3. A real QMP-UFS PHY driver is **M** (~64 init-table entries, one
   `pd_enable` callback in OpenBSD shape) but only needed if the
   firmware-trained link must be (re)created — e.g. core's
   `DME_LINKSTARTUP` on a live link fails, or auto-hibernate
   (AHIT 150 ms, core-set) strands the link. Every `fastboot boot`
   entry path comes through ABL, which always trains UFS first.
4. **ICE: skip (defer indefinitely).** Never read Android `userdata`
   (file-based encryption ciphertext via ICE). Write OpenBSD only to
   a freshly formatted sacrificial partition; with no ICE keyslot
   programmed by OpenBSD, transfers pass through in bypass. pmOS /
   mainline plaintext installs to `userdata` prove the bypass path.
5. Rootfs: LUN0's GPT (Linux `sda`) carries `system_a/b` +
   `userdata`. OpenBSD only probes LUN0 (`saa_luns = 1`), which is
   fortunately the big GPT one. UFS1 writes FFS into the **inactive
   slot's `system_*` partition** (reversible, active Android slot
   untouched); UFS2 makes it proper root (`root on sd0<x>`, later
   optionally retyped to an OpenBSD-GUID partition with inner
   disklabel → `root on sd0a`).

---

## 1. What exists today, exactly

### 1.1 OpenBSD side (match ≠ works)

- Glue: `sys/dev/fdt/ufshci_fdt.c` (**93 lines**, current mirror).
  Match: `jedec,ufs-2.0` OR `qcom,ufshc` (`:49-50`) — factory DTB has
  only `qcom,ufshc` (taimen base `ufshc@1da4000`, reg
  `<0x1da4000 0x2500>`, IRQ `<0 265 0>` = GIC SPI265 level-high) →
  **match YES**. Attach (`:60-93`): map regs, establish IRQ
  `IPL_BIO`, then unconditionally:
  ```c
  clock_set_assigned(faa->fa_node);   /* no assigned-* props in stock DT: no-op */
  clock_enable_all(faa->fa_node);     /* void; no provider => silent no-op */
  phy_enable(faa->fa_node, "ufsphy"); /* returns ENXIO w/o provider; IGNORED */
  ufshci_attach(sc);
  ```
  **No** regulator enable, **no** power-domain (`power-domains`
  prop ignored), **no** reset assert/deassert, **no** `freq-table-hz`
  handling, **no** clock `set_frequency`. Verified by grep over
  `ufshci_fdt.c` + `sys/dev/ic/ufshci.c`: zero hits.
- Core: `sys/dev/ic/ufshci.c` (**2151 lines**), `ufshcivar.h` (105),
  `ufshcireg.h`. `ufshci_attach()` (`ufshci.c:171-277`):
  `ufshci_reset()` writes `HCE=1`, polls ≤10×1 ms for `HCE==1`
  (`:290-303`); reads VER/CAP/HCPID/HCMID; validates NUTRS;
  `ufshci_alloc()` + `ufshci_init()`; attaches `scsibus` with
  `saa_adapter_buswidth = UFSHCI_TARGETS_MAX+1` (=2),
  **`saa_luns = 1`** (`:264-266`), `saa_adapter_target = 0`.
  `ufshci_init()` (`:425-507`): IE ← UTRCE|UTMRCE (+UHES/UHXS if
  AUTOH8), `UICCMD ← DME_LINKSTARTUP`, poll `IS_UCCS`
  (50000×10 µs = 500 ms, `:448-449`), read HCS.DP (debug only),
  UTMI/UTRD DMA bases, run-stop bits. AHIT ← 150 ms if AUTOH8
  (`:255-259`). **Known core TODOs**: no DME_SET power-mode/gear
  negotiation (`:432`, `:480` "Do we need to set DME_SET?" / "More
  UIC commands to issue?"), no PHY calibrate hook, no gear selection
  at all. It assumes the device/link come up acceptable after
  LINKSTARTUP at whatever mode firmware/device negotiation left.
- Frameworks: clock provider API `struct clock_device`
  (`cd_enable(cookie, cells, on)`, `ofw_clock.h:23-34`);
  `clock_enable_cells()` no-ops with no registered provider
  (`ofw_clock.c:122-123`). PHY provider API is a single callback:
  `struct phy_device { pd_enable(cookie, cells) }`, registered via
  `phy_register()` (pattern: `sys/dev/fdt/amlpciephy.c:107-112`);
  `phy_enable_cells()` returns `ENXIO` without one
  (`ofw_misc.c:225-236`), and `ufshci_fdt` ignores it.
- Config: `GENERIC` has `ufshci* at fdt?` (:102) + `sd* at scsibus?`;
  repo `kernel/TAIMEN`/`TAIMENRD` deliberately trim both glue and
  note "no UFSHCI glue (clocks/PHY/ICE)" (`kernel/TAIMEN:26,38-40`).

### 1.2 Linux/Android side (reference only, sizes for §2)

- Host glue `ufs-qcom.c`: Android wahoo **2849 lines**; upstream
  equivalent does: get+enable clock list, power-up sequence
  (regulators vcc/vccq/vccq2/vddp-ref, `dev_ref_clk_ctrl` MMIO bit,
  lane sync clocks after PHY init), `phy_init`+`phy_power_on`,
  `ufs_qcom_post_init` (UniPro timers from `core_clk` rate,
  `REG_UFS_SYS1CLK_1US` etc.), `hce_enable_notify` PRE_CHANGE =
  force-mem-config + power-up + lane clocks + **ICE init if ICE
  present**, POST_CHANGE = hibernate-exit check. OpenBSD core covers
  only the JEDEC-standard parts; the Qualcomm-specific timers/refclk
  pokes are **not** in OpenBSD core (new-works list §2.5).
- PHY `phy-qcom-qmp-ufs.c` (upstream master, **2456 lines** total;
  8998 uses the `sdm845_ufsphy_cfg` verbatim — match table
  `"qcom,msm8998-qmp-ufs-phy" → &sdm845_ufsphy_cfg`, `:2382-2383`):
  see §2.2. Android vendor equivalent is
  `phy-qcom-ufs-qmp-v3.c` (298 lines) + `.h` (387) matching factory
  compat `qcom,ufs-phy-qmp-v3`, with rate-A/rate-B calibration tables
  selected by host-controller revision major/minor/step.
- DT (upstream `msm8998.dtsi:1011-1070`): `ufshc@1da4000`
  `qcom,msm8998-ufshc,qcom,ufshc,jedec,ufs-2.0`, `reg 0x2500`,
  SPI265, `phys=<&ufsphy>` (`phy-names="ufsphy"`),
  `lanes-per-direction=<2>`, `power-domains=<&gcc UFS_GDSC>`,
  8 clocks (core/bus_aggr/iface/core_unipro/`ref_clk`=RPM
  LN_BB_CLK1/tx0/rx0/rx1 sync), `freq-table-hz` core 50→200 MHz,
  unipro 37.5→150 MHz, `resets=<&gcc GCC_UFS_BCR>`, `#reset-cells=<1>`.
  `phy@1da7000` `qcom,msm8998-qmp-ufs-phy`, `reg 0x1000`, clocks
  ref=`RPM_SMD_LN_BB_CLK1`, ref_aux=`GCC_UFS_PHY_AUX_CLK`,
  qref=`GCC_UFS_CLKREF_CLK`, `resets=<&ufshc 0>` (name `ufsphy`).

---

## 2. Exact missing providers

### 2.1 GCC UFS clocks / GDSC / reset — **S–M** (UFS subset)

Upstream IDs (`include/dt-bindings/clock/qcom,gcc-msm8998.h`,
`drivers/clk/qcom/gcc-msm8998.c` 3388 lines total — UFS slice below):

| clock (upstream ID) | branch enable reg (BIT0) | notes |
|---|---|---|
| `GCC_AGGRE1_UFS_AXI_CLK` (31) | `0x82028` | parent `ufs_axi_clk_src` RCG `0x75018`, 100/200/240 MHz |
| `GCC_UFS_AXI_CLK` (109) | `0x75008` | same src |
| `GCC_UFS_AHB_CLK` (108) | `0x7500c` | halt-checked |
| `GCC_UFS_UNIPRO_CORE_CLK` (115) | `0x76008` | parent `ufs_unipro_core_clk_src` RCG `0x76028`, 37.5/75/150 MHz |
| `GCC_UFS_PHY_AUX_CLK` (111) | `0x76040` | PHY ref_aux |
| `GCC_UFS_TX_SYMBOL_0_CLK` (114) | `0x75010` | `BRANCH_HALT_SKIP` |
| `GCC_UFS_RX_SYMBOL_0_CLK` (112) | `0x75014` | `BRANCH_HALT_SKIP` |
| `GCC_UFS_RX_SYMBOL_1_CLK` (113) | `0x7605c` | `BRANCH_HALT_SKIP` |
| `GCC_UFS_CLKREF_CLK` (168) | `0x88004` | parent XO (`xo` fw) |
| `GCC_UFS_ICE_CORE_CLK` (110) | `0x7600c` | only if ICE enabled (§5) |
| `UFS_GDSC` (register `0x75004`, `VOTABLE`, `PWRSTS_OFF_ON`) | — | `gdscr` bit0 = on-request (verify polarity in gdsc core before poking) |
| `GCC_UFS_BCR` (reset ID 17 upstream) | `0x75000` | deassert = clear bit0 (standard BCR) |

Plus the non-GCC clock: **`ref_clk` = `RPM_SMD_LN_BB_CLK1`**
(rpmcc over GLINK-RPM) — the 26 MHz-class LN_BB reference feeding
both ufshc `ref_clk` and PHY `ref`. No OpenBSD rpmcc provider exists;
under firmware-left-on it is already running (see §3).

⚠ **Factory-DTB ID trap (load-bearing):** the runtime DTB ABL hands
us is the *Android* tree, where GCC clock cells are **large hashed
u32 IDs**, not upstream 0..189 (`research/c9-hw-data.md:76-78`:
"Map consumers by `clock-names` order + exact id cell"). Factory
values (base DTB, GCC phandle `0x3e` in shipped numbering —
**[VERIFY runtime phandle]**, resolve dynamically):

| consumer | clock-names → factory cell |
|---|---|
| `ufshc@1da4000` (9 clocks, incl. ICE) | `core_clk` `0x69385b45`, `bus_aggr_clk` `0x873459d8`, `iface_clk` `0x1914bb84`, `core_clk_unipro` `0x4a4e0f3d`, `core_clk_ice` `0x84e15a5b`, `ref_clk` `0xb867b147`, `tx_lane0_sync_clk` `0x6a9f747a`, `rx_lane0_sync_clk` `0x7f43251c`, `rx_lane1_sync_clk` `0x03182fde` |
| `ufsphy@1da7000` | `ref_clk_src` `0xb867b147` (=shared LN_BB), `ref_clk` `0x92aa126f`, `ref_aux_clk` `0x7dbdb2e2` |
| `ufsice@1db0000` | `ufs_core_clk` `0x47c743a7`, `bus_clk` `0x873459d8`, `iface_clk` `0x1914bb84`, `ice_core_clk` `0x310b0710` |
| `ufshc` resets | `<GCC 6>` (`core_reset`) — small-ID namespace, **not** upstream BCR 17 |

Freq table (factory, 9 pairs in clock-names order): core
50M/200M, bus_aggr 0, iface 0, unipro 37.5M/150M, ice 300M/0, rest 0
— consistent with upstream rates above. A real branch driver must
therefore key its enable table by these factory cells (or by
consumer-node clock-names index), **or** the shim rewrites the
ufshc/phy clock cells in its DTB copy to upstream IDs. Do not assume
upstream IDs appear at runtime. (Same trap applies to sibling
`qcgcc8998` UART IDs — its current dummy-enable behaviour is
unaffected, but real UART branch pokes need the same treatment.)

Size/difficulty: UFS branch table ≈ 10 entries + GDSC/BCR ≈
**S–M** as an extension of the sibling GCC-8998 effort (matrix row
GCC overall stays **L**, `docs/driver-matrix.md:26`). RCG rate
programming (200 MHz core / 150 MHz unipro = freq-table high end)
is only needed to *raise* rates from firmware defaults; firmware
already runs at a working rate for ENABLE reads.

### 2.2 QMP-UFS PHY driver essentials — **M code, HW-gated debug**

Factory node: `ufsphy@1da7000`, compat `qcom,ufs-phy-qmp-v3`
(upstream name `qcom,msm8998-qmp-ufs-phy`), `reg <0x1da7000 0xda8>`
(factory; upstream 0x1000 — offsets below fit either). One window,
sub-bases (both Android v3 header and upstream `qmp_ufs_offsets`
agree): serdes/COM `0x000`, TX0 `0x400`, RX0 `0x600`, TX1 `0x800`,
RX1 `0xa00`, PCS `0xc00`. DTBO frag103 enables it and adds
`vdda-phy`→l1, `vdda-pll`→l2, `vddp-ref-clk`→l26 (always-on).

Upstream sequence (`sdm845_ufsphy_cfg`, reused for 8998):
`lanes=2`, `max_supported_gear=HS_G3`, `regs=ufsphy_v3_regs_layout`
(PCS: `PHY_START 0x000`, `POWER_DOWN_CONTROL 0x004`,
`READY_STATUS 0x160`; `no_pcs_sw_reset=true`), vregs
`vdda-phy` 51.4 mA / `vdda-pll` 14.6 mA.

- `power_on`: bulk-enable regulators → bulk-enable clocks
  (ref/ref_aux/qref) → `PCS+POWER_DOWN_CONTROL |= SW_PWRDN` (BIT0;
  note active-high "power on" naming in upstream QMP).
- `calibrate` (the real work): assert reset (phy's `resets =
  <&ufshc 0>` ⇔ GCC_UFS_BCR — circular dep, upstream defers the get
  to `phy_init` `:2131-2158`); write init tables; deassert reset;
  `PCS+PHY_START |= SERDES_START` (BIT0); poll `PCS+READY_STATUS`
  bit0 (`PCS_READY`), 200 µs × 10 ms timeout
  (`PHY_INIT_COMPLETE_TIMEOUT`).
- Tables (sdm845 cfg, count entries): serdes **36**, hs_b serdes
  **1** (`QSERDES_V3_COM_VCO_TUNE_MAP=0x44`, PWM-gear-B overlay),
  tx **3**, rx **16**, pcs **8** = **64 entries**. Data only —
  re-derive as OpenBSD table data, do not copy Linux code
  (`docs/driver-matrix.md` upstreaming rule; repo precedent in
  `research/c8-roadmap-draft.md` WP9.2b "generated data").
- `power_off`: clear SW_PWRDN, disable clocks, disable regulators.
  `set_mode(gear)`: upstream only records gear (≤HS_G3 for 8998)
  and picks overlay tables at calibrate.

OpenBSD shape: single `pd_enable(cookie, cells)` callback — so
`qcufsphy` ≈ map window + `clock_enable_all(phy_node)` +
(regulators when RPM exists) + 64-entry table write + PCS_READY
poll ≈ **250–350 lines, M**. Compatibility must match **both**
`qcom,ufs-phy-qmp-v3` (factory runtime) and
`qcom,msm8998-qmp-ufs-phy` (upstream-style DTs). Android's
rate-A/B-by-host-revision selection (`phy-qcom-ufs-qmp-v3.c:23-55`)
is a vendor-fixup superset; upstream's single sdm845 table for 8998
is the cleaner claim — **[VERIFY ON DEVICE]** which trains on
taimen silicon (PCS_READY poll is the pass/fail).

### 2.3 RPM regulators (host + PHY rails) — **XL shared, S UFS-specific**

Factory merged DT (DTBO frags 103–104, `taimen-dtbo12.dts`):

| supply | rail | voltage | limit | consumer |
|---|---|---|---|---|
| `vcc` | PM8998 **l20** | 2.96 V (`0x2d2a80`) | 750 mA (`0xb71b0`) | ufshc |
| `vccq` | PM8998 **l26** | 1.20 V | 560 mA (`0x88b80`) | ufshc |
| `vccq2` | PM8998 **s4** (SMPA4) | 1.80 V (`0x1b7740`) | 750 mA | ufshc |
| `vdd-hba` | `gdsc_ufs` (fixed-regulator hack over GCC GDSC) | — | — | ufshc |
| `vdda-phy` | PM8998 **l1** | 0.875 V | 51.4 mA (`0xc8c8`) | PHY |
| `vdda-pll` | PM8998 **l2** | 1.20 V | 14.6 mA (`0x3908`) | PHY |
| `vddp-ref-clk` | PM8998 **l26** again | 1.20 V | 100 µA, `always-on` | PHY |

Downstream wahoo DTS agrees exactly (`vcc=l20 2.95V, vccq=l26 1.2V,
vccq2=s4 1.8V`, PHY `l1/l2/l26`, `research/linux-references.md:85-86,
175-176`). In factory DT these live under
`/soc/qcom,rpm-smd/rpm-regulator-ldoa{N}|smpa4/regulator-*`
(`compatible=qcom,rpm-smd-regulator`, `qcom,resource-id` =
rail number, e.g. l20 id `0x14`) — i.e. **SMD-RPM** in Android naming,
GLINK-RPM (`qcom,rpm-pm8998-regulators`) in upstream naming. Either
way: **no OpenBSD GLINK/RPM stack exists** (matrix XL, critical
path `docs/driver-matrix.md:27-28,56-57`). UFS-specific work once
that lands is trivial (5 rails + load limits above) — **S**. Until
then OpenBSD `ufshci_fdt` never enables them; rails are whatever
ABL/RPM left ([VERIFY §3]).

### 2.4 RPM LN_BB_CLK1 (`ref_clk`) — part of XL RPM stack

Both ufshc (`ref_clk`) and PHY (`ref_clk_src`) consume it
(upstream `&rpmcc RPM_SMD_LN_BB_CLK1`; factory id `0xb867b147`).
No provider → `clock_enable` no-op in OpenBSD glue; correctness
depends entirely on firmware having left LN_BB voted-on and RPM
not expiring the vote during an OpenBSD session. pmOS needed
`clk_ignore_unused` precisely because a *Linux* clock framework
would otherwise turn firmware clocks off (`research/
linux-references.md:129-130,202-204`) — OpenBSD has no such GC, so
the hazard is absent by construction.

### 2.5 Host-glue extras OpenBSD core lacks — watchlist, not v0 blockers

From Android `ufs-qcom.c` (2849 lines), absent in OpenBSD core:
UniPro timer programming from real `core_clk` rate
(`REG_UFS_SYS1CLK_1US`, core-clock period regs — core uses no rate
info at all); `dev_ref_clk_ctrl` MMIO (REG_UFS_CFG1 bit26/bit5
variants) to gate device refclk around hibernate; DME power-mode
set to HS gear (core TODO §1.1); lane-sync-clock enable ordering
(after PHY init — irrelevant if firmware-trained). If UFS0 shows
LINKSTARTUP/HCS timeouts or stalls under AHIT, these are the first
suspects, in that order.

---

## 3. Firmware-left-on hypothesis (v0 experiment rationale)

**Claim:** at ABL→shim→OpenBSD handoff, UFS host + PHY + clocks +
rails are in the state ABL's last UFS access left them, and nothing
in the shim or OpenBSD glue turns them off. Evidence for:

- Boot chain uses UFS at every stage: PBL loads SBL1 from UFS; XBL
  DXE drivers include UFS; ABL (LinuxLoader.efi) enumerates
  partitions, picks slot, loads+verifies `boot_b`/`dtbo`/`vbmeta`
  from UFS (`research/bootloader-analysis.md:38,46,63-74`). ABL
  cannot hand off a booted-from-UFS payload with GDSC off, rails
  off, PHY untrained.
- DTBO frags 103–105 set ufshc/phy/ice `status=ok` with supplies
  (`research/taimen-dtb.md:255-257`) — the firmware's own view is
  "UFS on".
- Repo precedent: `qcuartdm` already assumes "UART clock left
  running by firmware" and shim design assumes ABL-left UART clock
  (`kernel/qcuartdm.c` header, `research/bootloader-analysis.md:
  271-272`); pmOS's `clk_ignore_unused` pain proves firmware leaves
  *UFS-relevant* clocks running at kernel entry on this very device
  (`research/linux-references.md:129`, `docs/hardware.md:84`).
- Shim touches only RAM/ELF/UARTDM (`boot/`), kernel entry is FDT
  (no UEFI ExitBootServices, no device teardown). OpenBSD OFW
  clock/PHY calls with no provider are no-ops (§2), and there is no
  unused-clock GC to undo firmware state later.

Evidence against / risks **[all VERIFY ON DEVICE at UFS0]**:

1. **LINKSTARTUP on a live link.** Core re-issues `DME_LINKSTARTUP`
   (`ufshci.c:446-449`). If ABL left link in HS-active, a second
   LINKSTARTUP may error/time out (UCCS poll 500 ms) or drop to PWM.
   Linux handles this via hce_enable_notify + `check_hibern8` +
   power-up sequence. UFS0 log distinguishes: `HCE` readback +
   `UFSHCI x.y` print = controller clocked; failure inside
   `ufshci_init` LINKSTARTUP poll = link-state problem → then PHY
   driver (§2.2) and/or skip-LINKSTARTUP-if-HCS.DP-set core quirk
   becomes the work item.
2. **AHIT 150 ms auto-hibernate.** If CAP.AUTOH8 set, core enables
   it (`ufshci.c:255-259,436-439`) and handles enter/exit *interrupts*
   (`:148-157`) but has no explicit DME_HIBERN8_EXIT path. First
   idle→command transition is the test; stalls there ⇒ core quirk
   (disable AHIT for 8998) before blaming PHY.
3. **RPM vote persistence.** Whether RPM (8998, DEVCFG-programmed)
   holds l20/l26/s4/l1/l2 + LN_BB votes indefinitely without AP
   refresh is **[UNKNOWN]**. If rails decay minutes after boot,
   HCE reads fail §later while early reads succeed — UFS0 should
   re-read VER after a delay / under `dd`-read load to catch this.
4. **GDSC/branch gating.** GDSC is `VOTABLE`; ABL/XBL votes on are
   sticky in hardware until commanded off. Branch CBCR bits read
   would confirm; v0c (§4) pokes them only if reads are 0.
5. **ICE keyslots.** If ABL left ICE keyslots programmed for the
   boot LUN, OpenBSD (never programs crypto caps) should still see
   bypass on LUN0 — but a garbage `sd0` read of `userdata` is
   **expected, not a UFS failure** (§5). Judge UFS0 by GPT headers
   on LUN0 + inactive `system_*`, not by userdata content.

---

## 4. v0 experiment design (UFS0), staged fallbacks

All stages: TAIMENRD-style `fastboot boot` (RAM only, stock slot
fallback), read-only diagnosis first. **No writes to UFS in UFS0.**

| stage | change | pass signal | if fail |
|---|---|---|---|
| **v0a config-only** | add `ufshci* at fdt?` to TAIMEN(D) (GENERIC already has `sd*`/`scsibus*`); no drivers added | `ufshci0: UFSHCI 2.1` + `sd0` attach, GPT-spoofed disklabel readable (`disklabel sd0` from installer shell) | read where it stopped (below) |
| **v0b dummy providers** | sibling `qcgcc8998` v0 integrated (dummy-enable for all GCC IDs) + optional 30-line no-op PHY provider (`pd_enable` returns 0) so `phy_enable` succeeds explicitly. Logically ≈ v0a in OpenBSD (no-op either way) — value is plumbing proof + preventing a future real provider from being required | same as v0a, plus provider-registration lines in dmesg | — |
| **v0c real branch pokes** | GCC-8998 provider gains UFS branch table (§2.1 regs), keyed by **factory hashed IDs** (or shim-rewritten upstream IDs); GDSC `0x75004` bit0 set if read-clear; BCR `0x75000` deassert only if HCE dead | HCE reads 1, VER sane even if firmware had gated a branch | PHY driver next |

Instrumentation for v0 (in the experiment kernel only, upstream
later): before `ufshci_reset`, print raw VER/CAP/HCS values
(distinguishes "controller unclocked: reads 0xffffffff/0" from
"clocked but link down"); after LINKSTARTUP poll print HCS.DP and
IS. These 5 prints save a full boot cycle per hypothesis.

Safety/abort: UFS0 kernel must not auto-mount or write. Use
`config … root on rd0a` (TAIMENRD) so a hung UFS attach cannot
wedge root selection; drop to installer shell, `disklabel sd0`,
`dd if=/dev/rsd0i bs=512 count=1` (GPT header/MBR reads), compare
against §6 map. Any sign of UFS writes (access-light equivalents,
unexpected resets → warm reboot to ABL) = stop, power-cycle via
fastboot, keep stock slot.

Note the LUN0-only caveat in judging results: OpenBSD core probes
target0/LUN0 only (`saa_luns=1`). Expected `sd0` = Linux `sda`
(LUN0 GPT: `laf/ssd/persist/misc/ftm/system_a/system_b/pstore/
aes_a/aes_b/align_parti/userdata`). The firmware LUN (Linux `sde`:
`boot_a/b` … `metadata`) will **not** appear — that is expected,
not a failure; we never need to read `boot_b` from OpenBSD (ABL
already loaded us from it).

---

## 5. ICE inline-crypto decision: **SKIP**

Facts: factory node `ufsice@1db0000` `qcom,ice`, `reg 0x8000`,
DTBO frag105 enables it; ufshc carries `ufs-qcom-crypto = <&ufs_ice>`
(factory base). Android `ufs-qcom-ice.c` (736 lines) programs
ICE keyslots (AES-XTS/ESS per-file keys from TZ/keymaster via
`crypto/ice.h`) at `hce_enable_notify` when `host->ice.pdev`
exists. Upstream has `ufs-qcom-ice.c` too, but **no ICE node in
upstream/taimen dtsi** (`research/linux-references.md:177-178`:
"no ICE node in upstream/taimen dtsi — FDE scope decision").

Decision rationale:

- OpenBSD has no ICE driver, no inline-crypto block layer hooks in
  `ufshci` (grep: zero hits), and softraid crypto operates *above*
  `sd` — an ICE-keyed device would be incompatible with it anyway.
- Android FBE encrypts **only `userdata`** (and `metadata`-key
  material). `boot/system/vendor` (AVB hashtree, not ICE) read
  plain. Our UFS1/UFS2 targets (§6) are therefore not ICE-affected.
- ICE transforms data only for keyslots the host programs into
  UFSHCI crypto-capability registers. OpenBSD never programs them ⇒
  bypass/plaintext, matching pmOS/mainline behaviour installing
  plaintext rootfs onto the `userdata` partition. **[VERIFY]**
  in UFS1 by writing a known pattern to the sacrificial partition
  and reading it back after a reboot (cold keyslot state).
- Never mount/read stock `userdata` expecting plaintext:
  post-unlock it is wiped/reformatted by ABL, pre-unlock it is
  FBE ciphertext. Garbage there proves nothing about UFS health.
- Enabling ICE later would be **L–XL** (keyslot programming, crypto
  API integration via `cryptodev`, per-LUN capability quirks,
  TZ-keymaster interop for Android FBE = effectively impossible
  without Android key material). Revisit only if a requirement
  appears to read Android userdata or provide hardware FDE —
  neither is in `docs/bringup-roadmap.md` M4/M5.

Leave `GCC_UFS_ICE_CORE_CLK` (0x7600c) and `ufsice` node untouched.

---

## 6. GPT / rootfs layout on taimen UFS

### 6.1 Partition map (pmOS, from real device by-name listing)

Source: postmarketOS wiki (Wayback 20241225074702) "Partition Map —
Map of partitions on Caleb's Pixel 2 XL", `ls -lah
/dev/block/bootdevice/by-name/` (`research/linux-references.md:
123-135`; enumeration works on mainline). Grouped by Linux sdX
(= UFS LUN ascending **[VERIFY LUN↔sdX at UFS0]**):

| Linux dev (LUN?) | GPT entries (by-name → dev) |
|---|---|
| `sda` (LUN0, big GPT) | `laf_a` sda1, `laf_b` sda2, `ssd` sda3, `persist` sda4, `misc` sda5, `ftm` sda6, **`system_a` sda7, `system_b` sda8**, `pstore` sda9, `aes_a` sda10, `aes_b` sda11, `align_parti` sda12, **`userdata` sda13** |
| `sdb`/`sdc` | `xbl_a` sdb1, `xbl_b` sdc1 |
| `sdd` | `cdt` sdd1, `ddr` sdd2 |
| `sde` (firmware GPT) | `rpm_a/b`, `tz_a/b`, `hyp_a/b`, `pmic_a/b`, `modem_a/b`, `abl_a` sde6 / `abl_b` sde20, `keymaster_a/b`, **`boot_a` sde8 / `boot_b` sde22** (40 MiB each, `research/bootloader-analysis.md:90,315`), `cmnlib_a/b`, `cmnlib64_a/b`, `devcfg_a/b`, `vbmeta_a/b`, `dtbo_a/b` (8 MiB), `vendor_a` sde14 / `vendor_b` sde28, `apdp`, `msadp`, `storsec`, `fsg`, `sec`, `devinfo`, `dip`, `dpo`, `limits`, `toolsfv`, `logfs`, `sti`, `metadata` |
| `sdf` | `modemst1` sdf1, `modemst2` sdf2, `fsc` sdf3 |
| `sdg` | `frp` sdg1 |

Factory image sizes confirmed in-repo for `boot.img` 41,943,040 B,
`dtbo.img` 8,388,608 B, `vbmeta.img` 4,096 B
(`research/bootloader-analysis.md:315-317`); `system/vendor` sizes
only inventoried there — get exact LBA spans from GPT at UFS0
(`disklabel sd0` spoofed letters show offsets+sizes directly).
Current active slot on the owner's device is `_b`
(`device/hardware-report.md:27`) → sacrificial candidate is
**`system_a`** (re-verify `current-slot` at experiment time; use
whichever slot is inactive).

### 6.2 How OpenBSD sees a GPT LUN

OpenBSD kernel GPT support is *spoofing* (`sys/kern/subr_disk.c`,
`spoofgpt()`): on a protective-MBR (0xEE) disk it synthesises a
disklabel where GPT partitions appear as letters **`i`, `j`, `k`, …**
in GPT order (skipping out-of-range), **except** a partition typed
with the OpenBSD GPT GUID (`FS_BSDFFS`): the first such partition
becomes the *label partition* — its start is where an on-disk BSD
disklabel is read (sector 1 of that partition), and inner partitions
`a`/`b`/… live inside it. `dk_mountroot()` dispatches on the
spoofed fstype; unknown/GUID-less types fall back to assuming FFS.
Writable on GPT disks: `writedisklabel` refuses when the spoofed
label offset ≠ 0, i.e. you cannot plant a BSD label at LBA0 of a
GPT disk — the two supported shapes are (a) FFS directly in a
spoofed `i..` partition, (b) OpenBSD-GUID partition containing a
real inner disklabel.

### 6.3 Rootfs options (in recommended order)

- **Option A (UFS1 experiment, no GPT edits):** `newfs` (via rd
  installer shell, `dd` of a prepared FFS image is equally fine)
  into the inactive `system_*` spoofed partition of `sd0`
  (letter = `'i' + index` among LUN0 GPT entries — for `system_a`
  the 7th entry ⇒ `sd0o` **if** all 13 entries are in range and
  spoofed in order;
  confirm from `disklabel sd0` at UFS0, do not guess). Boot:
  kernel `root on sd0o` (via bootargs/`config` in the
  experiment kernel, or interactive `root device: sd0o`).
  Reversible: reflash stock `system_a` from factory image; ABL
  never reads `system_*` (AVB may complain on stock Android boot
  if slot activated — stay on active slot `_b` for Android).
  Size: `system_*` ≈ multi-GB (confirm at UFS0) ≫ minimal OpenBSD
  root (~1–2 GB). ✅ **Recommended for UFS1/UFS2.**
- **Option B (UFS2 hardening):** retype that GPT entry's type GUID
  to OpenBSD GUID (host-side `sgdisk -t` from Linux/fastbootd
  context, Android off), write inner disklabel (`a`=root FFS,
  `b`=swap) inside it → canonical `root on sd0a`, installer/DUID
  workflows work. GPT header CRCs must be recomputed correctly —
  do this host-side, never from the experimental OpenBSD kernel.
- **Option C (final-install shape, later decision):** same as B
  but on `userdata` (13th entry) after unlock-wipe, giving
  ~60–250 GB root. Only once Option A/B flow is proven and the
  owner accepts "no Android userdata" as the permanent shape.
  Note `metadata` partition (sde41, Android FBE metadata) stays
  untouched either way.

Swap note: `swap generic` root selection assumes swap = partition
`b` of the root disk (`subr_disk.c:setroot`). Under Option A there
is no inner `b`; use explicit `config bsd root on sd0o swap on none`
style experiment config or accept the prompt. Under B/C inner `b`
works naturally.

---

## 7. Milestone ladder

### UFS0 — probe log (read-only) — **S** (+ HW gate)
TAIMENRD + `ufshci* at fdt?` (+v0b/c fallbacks §4), `fastboot boot`,
no writes. **Done =** serial log captured containing:
`ufshci0: … UFSHCI 2.1` (exact format per `ufshci.c:183-187`),
`sd0` attach with sector count ≈ LUN0 size, `disklabel sd0` output
matching §6.1 LUN0 entries (letters, offsets, `system_a/b` +
`userdata` spans), a `dd`d GPT-header read matching pmOS map, and a
second VER/HCS readback after ≥60 s idle (RPM-vote decay check).
Failure taxonomy recorded: (i) no `ufshci0` line → match/IRQ/reg
problem; (ii) `Enabling Host Controller failed!` → clocks/GDSC/rails
(v0c); (iii) LINKSTARTUP timeout → link/PHY problem (§2.2/§2.5);
(iv) `sd0` present, GPT unreadable → LUN assumption wrong.
Host-side prep: build+QEMU-boot unchanged (ufshci cleanly absent on
virt DTB — same skip pattern as `qcuartdm`).

### UFS1 — read/write device + sacrificial partition — **S–M**
From rd installer shell (root still `rd0a`): `newfs` a scratch FFS
`sd0<system-letter>` (inactive slot only — double-check slot +
letter against UFS0 `disklabel` output **and** GPT entry name via
host-side dump; wrong-letter write here corrupts stock Android
`system_*` or worse `userdata`), mount rw, write/readback pattern
file, `fsck` clean, reboot via `fastboot boot` again and re-read
pattern (ICE bypass + persistence check, §5). Also exercise
AHIT idle→wake (sleep 5 s between ops). **Done =** pattern intact
across two boots, no stalls, stock active-slot Android still boots
after `fastboot reboot` (slot untouched). Size (partition span),
letter, and slot recorded in `device/` notes.

### UFS2 — root on UFS — **M**
Experiment kernel with root on the Option-A partition
(`config bsd root on sd0<x> …` or bootargs rootdev; swap `none`
until Option B), FFS image containing a minimal system (base +
`etc` seeded from install media in rd shell), boot via shim →
`root on sd0<x>` → login prompt, clean `halt -p` (orderly UFS
shutdown), reboot ×3 (cold-ish via fastboot) with `fsck` clean.
Then optionally Option B retype → `root on sd0a` + inner swap.
**Done =** multi-boot persistence with rd fallback intact
(`fastboot boot` TAIMENRD still works), rollback path documented
(reflash inactive `system_*` from factory). This closes M5's
"Root filesystem (UFS …)" item (`docs/bringup-roadmap.md:106`).

**Post-ladder hardening (not UFS2-blocking):** real QMP-UFS PHY
driver (§2.2) + GDSC/RPM providers when GLINK-RPM lands (§2.3/2.4),
core DME power-mode/AHIT quirks if observed (§2.5), hibernate
(`ufshci_hibernate_io` exists in core `#ifdef HIBERNATE`) — then
UFS no longer depends on firmware-left-on state.

---

## 8. Sizes / difficulty summary

| item | ref size | OpenBSD work | diff |
|---|---|---|---|
| `ufshci_fdt` glue enable lines in TAIMEN | 0 (exists upstream) | config line only | **S** |
| GCC UFS branch subset (§2.1) | 10 branches + GDSC/BCR in 3388-line Linux file | table extension of GCC-8998 driver, factory-ID keyed | **S–M** |
| QMP-UFS PHY (§2.2) | 2456-line upstream file; 64 table entries for 8998; Android v3 298+387 lines | new `qcufsphy` ~250–350 lines, data tables | **M** (debug HW-gated) |
| RPM regulators l20/l26/s4 + l1/l2 (§2.3) | full rail map in wahoo DTS | blocked on GLINK-RPM stack | **XL shared / S UFS-part** |
| RPM LN_BB_CLK1 (§2.4) | — | blocked on GLINK-RPM/rpmcc | **XL shared** |
| Host DME/timer quirks (§2.5) | Android glue extras | core quirk(s), TBD by UFS0 stalls | **M unknown** |
| ICE (§5) | Android 736 lines + TZ keys | — deferred | **L–XL, skipped** |
| GPT rootfs mechanics (§6) | — | newfs/dd + config; optional GUID retype host-side | **S–M** |

Matrix alignment: UFS row stays **L** overall
(`docs/driver-matrix.md:31`) until PHY+RPM land; UFS0/UFS1/UFS2 as
defined here are the staged path to de-risk it. Critical-path note
unchanged: without RPM-GLINK there are no *managed* rails
(`docs/driver-matrix.md:56-57`) — UFS0–UFS2 explicitly ride on
firmware-left-on rails instead, and must say so in their logs/docs.

## 9. Open questions for UFS0 to answer

1. Does HCE succeed config-only (v0a)? Does LINKSTARTUP poll pass on
   the ABL-trained link? HCS.DP set?
2. Which LUN is `sd0`, exact GPT letters/spans (§6.1 vs
   `disklabel sd0`)? Is `saa_luns=1` really LUN0-only here?
3. Gear/mode ABL left (HS-G3 class per upstream cfg vs PWM):
   measurable? (`ufshci` kstat/debug prints; CAP.UICDMETMS)
4. RPM vote decay over minutes (§3.3); AHIT idle-wake stalls (§3.2).
5. `system_a` exact size/LBA span; inactive-slot confirmation.
6. Factory hashed clock IDs: do they match shipped-base values at
   runtime (ABL phandle renumbering)? Needed before v0c.

## Sources

Repo: `docs/driver-matrix.md:26-31,56-57`, `docs/hardware.md:45-48,84`,
`docs/bringup-roadmap.md:97-107`, `research/upstream-openbsd.md:106,
129-133`, `research/linux-references.md:33,80-87,105,129-130,169-178`,
`research/taimen-dtb.md:145-149,253-257,323-324`,
`research/c9-hw-data.md:34,40-63,76-78`, `research/c9-config-audit.md:
11-14,105,216`, `research/bootloader-analysis.md:38,46,63-74,90,271-285,
315-317`, `device/hardware-report.md:27,78-79`, `kernel/TAIMEN:21-30,
37-44`, `kernel/qcgcc8998.c:63-97` (sibling C.9 WIP, untracked at
research time).

Upstream files (host trees): OpenBSD `$OpenBSD: ufshci_fdt.c,v 1.3`,
`sys/dev/ic/ufshci.c` (2151 lines; `:171-277,290-303,425-507`),
`sys/dev/ofw/ofw_clock.{h,c}`, `ofw_misc.c:214-276`,
`sys/dev/fdt/amlpciephy.c:107-112`, `sys/kern/subr_disk.c`
(`spoofgpt`, `dk_mountroot`, `setroot`); Linux
`arch/arm64/boot/dts/qcom/msm8998.dtsi:1000-1070`,
`drivers/clk/qcom/gcc-msm8998.c` (3388 lines; UFS branches
`:1229-1241,2586-2680,2809-2820`, GDSC `:2972-2980`),
`include/dt-bindings/clock/qcom,gcc-msm8998.h` (316 lines),
`drivers/phy/qualcomm/phy-qcom-qmp-ufs.c` (2456 lines; sdm845 cfg
`:423-500,1240-1243,1478-1503`, offsets `:1300-1307`,
power/calibrate `:2037-2158`, match `:2382-2383`),
`phy-qcom-qmp-pcs-ufs-v3.h` (PHY_START/POWER_DOWN/READY 0x000/0x004/
0x160); downstream `msm8998-google-wahoo.dtsi` (rails
`:127-290,457-470`); Android wahoo 4.4 `drivers/scsi/ufs/ufs-qcom.c`
(2849 lines), `ufs-qcom-ice.c` (736), `drivers/phy/phy-qcom-ufs-qmp-v3.
{c,h}`, `arch/arm64/boot/dts/qcom/msm8998.dtsi:1753-1768` (ICE node).

Factory DT (host extraction only, not committed):
`/tmp/opencode/taimen-dtb/taimen-base.dts` (`ufshc:4098-4125`,
`ufsphy:4067-4077`, `ufsice:4079-4096`, rpm-smd regulators e.g.
l20 `:3500-3520`), `taimen-dtbo12.dts` frags 103–105 (`:4384-4418`).

pmOS: <https://wiki.postmarketos.org/wiki/Google_Pixel_2_XL_(google-taimen)>
(Wayback 20241225074702), Partition Map section (by-name listing).
