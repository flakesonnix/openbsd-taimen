# QMP USB3 PHY plan — scoping for SuperSpeed on MSM8998 (DEFERRED)

Scope: what enabling **SuperSpeed** on taimen would require, beyond the
HS-only path in [usb-host-plan.md](usb-host-plan.md) (DWC3 + QUSB2 UTMI
PHY + UTMI-as-PIPE, 480 Mb/s). Companion skeleton:
`kernel/qcqmpusb3.c` (probe-logs-only, DEFERRED, no register writes).

> **Verdict: DEFERRED.** SuperSpeed is not needed for the USB-host
> goal (`ssh root@taimen` over a USB-Ethernet adapter works at HS),
> and unlike QUSB2 there is **no upstream register table to port**:
> Linux master has no MSM8998 QMP-USB3 cfg at all, the one upstream
> DTS node disagrees with stock hardware on the TCSR offset, the
> stock register map is a combo (USB/DP) multi-lane map, and there
> is no Type-C orientation/role driver to route the lanes. SS is a
> hardware-derivation project (~350+ lines plus on-device iteration),
> not a port. This note fixes exactly what must be derived, in order.

## 1. Verified premises (fetched 2026-12-20)

### 1.1 Linux master: no MSM8998 match (verify, don't trust memory)

- `drivers/phy/qualcomm/phy-qcom-qmp-usb.c` (torvalds/linux master,
  fetched fresh for this note): `grep -c msm8998` = **0**. The
  `qmp_usb_of_match_table` contains no `qcom,msm8998-qmp-usb3-phy`;
  nearest entries are `qcom,msm8996-qmp-usb3-phy` (v2 layout, offsets
  serdes `0x0` / tx `0x200` / rx `0x400` / pcs `0x600`,
  `qmp_v2_usb3phy_regs_layout`) and SDM845-era uni-phy cfgs. The file
  also contains no `tcsr` handling at all.
- `arch/arm64/boot/dts/qcom/msm8998.dtsi` (master) *does* have the
  node, unbound in practice:

  ```
  usb3phy: phy@c010000 {
      compatible = "qcom,msm8998-qmp-usb3-phy";
      reg = <0x0c010000 0x1000>;
      clocks = <&gcc GCC_USB3_PHY_AUX_CLK>, <&gcc GCC_USB3_CLKREF_CLK>,
               <&gcc GCC_USB_PHY_CFG_AHB2PHY_CLK>, <&gcc GCC_USB3_PHY_PIPE_CLK>;
      clock-output-names = "usb3_phy_pipe_clk_src";  #clock-cells = <0>;
      resets = <&gcc GCC_USB3_PHY_BCR>, <&gcc GCC_USB3PHY_PHY_BCR>; // "phy","phy_phy"
      qcom,tcsr-reg = <&tcsr_regs_2 0xb244>;
      status = "disabled";
  };
  ```

  `tcsr_regs_2` is `qcom,msm8998-tcsr,syscon` at `0x1fc0000`, so
  `0xb244` ⇒ PA `0x1fcb244`. See §2.1 for why that word is suspect.

### 1.2 Downstream taimen/wahoo drops SS (HS-only proof)

msm8998-mainline wahoo DTS (`calebccff/linux-wahoo`, `taimen/stable`,
`msm8998-google-wahoo.dtsi`, fetched 2026-12-20):

```
&usb3 { status = "okay";
        assigned-clock-rates = <19200000>, <60000000>;  /* mock_utmi, master(HS) */
        qcom,select-utmi-as-pipe-clk; };
&usb3_dwc3 {
        phys = <&qusb2phy>;  phy-names = "usb2-phy";     /* SS PHY dropped */
        maximum-speed = "high-speed";
        /* Force to peripheral until we have Type-C hooked up */
        dr_mode = "peripheral"; };
```

So the only known-working mainline configuration on this exact board
is HS-only with UTMI-as-PIPE. (OpenBSD translation: `xhci_fdt` forces
host mode regardless of `dr_mode`; see usb-host-plan §3.)

### 1.3 Stock taimen DTB: combo node, long init-seq, hashed clocks

Stock ABL-runtime base DTB (`research/taimen-dtb.md` §7e;
decompiled `/soc/ssphy@c010000`, host-local only):

```
ssphy: ssphy@c010000 {
    compatible = "qcom,usb-ssphy-qmp-v2";
    reg = <0xc010000 0xe0c            /* qmp_phy_base */
           0x1fcb244 0x04             /* vls_clamp_reg */
           0x1fcb248 0x04>;           /* tcsr_usb3_dp_phymode */
    reg-names = "qmp_phy_base", "vls_clamp_reg", "tcsr_usb3_dp_phymode";
    vdd-supply = <&pm8998_l1>;  core-supply = <&pm8998_l2>;   /* phandles 0x67/0x68 verified vs regulator nodes */
    qcom,vdd-voltage-level = <0x00 0xd6d80 0xd6d80>;
    qcom,vbus-valid-override;
    qcom,qmp-phy-init-seq = <… 357 cells …>;   /* 119 triples: 118 reg/val + 0xffffffff terminator */
    qcom,qmp-phy-reg-offset = <0xd74 0xcd8 0xcdc 0xc04 0xc00 0xc08 0xa00>;
    clocks = <&gcc 0xd9a36e0>, <&gcc 0xf279aff2>, <&gcc 0xb867b147>, <&gcc 0xb6cc8f00>;
    clock-names = "aux_clk", "pipe_clk", "ref_clk_src", "ref_clk";  /* downstream salted IDs */
    resets = <&gcc 8>, <&gcc 9>;  reset-names = "phy_reset", "phy_phy_reset";
};
```

Facts that matter for SS bring-up:

- The init-seq spans **two lane blocks offset by 0x400** (e.g.
  tx-side `0x260/0x2a4/0x28c/0x244` ↔ `0x660/0x6a4/0x68c/0x644`;
  rx-side `0x430…0x504` ↔ `0x830…0x904`; serdes `0x00…0x1c4`; and a
  PCS-area cluster `0x964`, `0xc00…0xdd8`). That is a **combo**
  (USB + DP) QMP, not the single-lane map `msm8996_usb3phy_cfg`
  describes. Copying the 8996 tables verbatim would program lane 0
  and stop — **insufficient [VERIFY on HW]**.
- `qcom,qmp-phy-reg-offset` (7 cells) presumably names the
  serdes/tx/rx/pcs/pcs_misc… bases the downstream driver indexed
  into; its cell semantics are **not documented in any source
  fetched for this note [VERIFY]** — derive from the seq grouping
  and/or the downstream 4.4 driver, do not guess the mapping.
- Supplies are stock-named `vdd-supply`/`core-supply` (RPM l1/l2),
  not upstream `vdda-phy`/`vdda-pll` (the 8996 cfg's `qmp_phy_vreg_l`
  list). Voltage-level and `vbus-valid-override` props have no
  upstream-dtsi counterpart.
- Clocks are downstream salted IDs (>= 0x80000000 class, like the
  GCC trap in usb-host-plan §1) — the shim must rewrite to upstream
  IDs 119/120/121/166 (aux/pipe/cfg_ahb/ref) or the driver must
  translate, exactly as `kernel/qc8998gcc.c` does for UART clocks.
- DWC3 core stock prop: `usb-phy = <&qusb_phy0 &ssphy>` (legacy,
  index 1 = this PHY). `xhci_init_phys()` probes index 1 second;
  in HS-only builds the shim must drop this entry (usb-host-plan §4).

## 2. What enabling SS would require

### 2.1 TCSR 0xb244 (upstream) vs 0xb248 (stock) — resolve before any write

| Source | Word | Name |
|---|---|---|
| upstream `msm8998.dtsi` | `tcsr_regs_2 + 0xb244` = **PA 0x1fcb244** | `qcom,tcsr-reg` (purpose unstated in dtsi; no consumer in `phy-qcom-qmp-usb.c`) |
| stock taimen DTB | **PA 0x1fcb244** | `vls_clamp_reg` |
| stock taimen DTB | **PA 0x1fcb248** | `tcsr_usb3_dp_phymode` |

The upstream offset lands on stock's **vls_clamp** register, *not*
the dp-phymode register 4 bytes later. Both cannot be "the" USB3
TCSR control. Hypotheses, all **[VERIFY on HW]**, none assumed:

1. Upstream dtsi is simply wrong/off-by-one-register (nobody ever
   bound the node, §1.1 — plausible: the prop is dead code today).
2. The combo driver's `tcsr-reg` means the clamp register (e.g.
   lane/voltage clamp for the shared combo block) and dp-phymode
   is set elsewhere/by a mux driver that does not exist upstream.
3. Stock reg-names mislead: `0xb244` value at runtime (ABL/Android
   left it in USB mode) will show which bits look like a mode field.

Resolution procedure (SS1, read-only): at first HW probe, dump both
TCSR words (and neighbours `0xb240…0xb254`) in the probe log under
both the stock-Android handoff state and after skeleton attach;
compare against the known-good Android gadget state. Only then
decide which word gets a USB-mode write, with what mask/value.
**No TCSR write until this is closed** — writing vls_clamp with a
dp-phymode value (or vice versa) is the fastest way to wedge the
combo block.

OpenBSD consumer path exists (correcting usb-host-plan §2.5's
"no regmap-by-phandle yet"): OpenBSD 8.0 `syscon` matches any node
whose compatible list contains `"syscon"` (upstream `tcsr_regs_2`
has it second) and calls `regmap_register()`; consumers use
`regmap_byphandle()` / `regmap_read_4()` / `regmap_write_4()`
(`sys/dev/ofw/ofw_misc.h`). But the *stock* DT has no
`tcsr-reg = <&phandle offset>` prop on the SS PHY — its TCSR words
are ssphy `reg` entries 1/2 as absolute PAs. SS milestone must
choose one shape (recommended: shim-synthesise the upstream
`tcsr-reg` prop after §2.1 resolution, keep absolute-PA fallback
for stock-shape nodes) and match it in the driver. The skeleton
does neither (PHY window probe only).

### 2.2 Combo register map (the actual driver work)

Derive, from stock init-seq grouping + `qmp-phy-reg-offset` +
downstream 4.4 source if obtainable, **before** writing tables:

- Lane bases: serdes COM block, lane0/lane1 TX, lane0/lane1 RX
  (seq shows the +0x400 duplication, §1.3). Which lane(s) carry
  USB3 vs DP is decided by the TCSR dp-phymode word (§2.1);
  a USB-only host presumably uses one lane pair — **which one
  [VERIFY]**, and whether the unused lane must be powered down,
  clamped (vls_clamp!) or left alone.
- PCS / PCS_MISC / PCS_USB bases: seq cluster at `0xc00…0xdd8` and
  a value at `0xa00` in reg-offset suggest pcs_misc/pcs_usb split
  that msm8996's single `pcs=0x600` layout does not have.
- `regs_layout` indices (SW_RESET, START_CTRL, PCS_STATUS,
  POWER_DOWN, AUTONOMOUS_MODE, LFPS_RXTERM_IRQ_CLEAR, …): lock
  detection must poll the real PCS_STATUS of the chosen lane;
  the 8996 v2-layout offsets are a starting hypothesis only.
- Init tables: either (a) translate the stock 118-pair seq into
  named serdes/tx/rx/pcs tables (third cell of each stock triple
  is undocumented here **[VERIFY semantic]** — likely a delay/flag
  the downstream driver interprets), or (b) start from 8996
  tables and diff against stock seq register-by-register. (a) is
  more trustworthy for this SoC; both must end at a PCS lock.
- Power sequence: regulators (stock l1/l2; no RPM provider yet —
  rely on ABL votes as with QUSB2, usb-host-plan §2.6) → clocks
  aux/ref/cfg_ahb → resets 69/70 (below) → TCSR mode → tables →
  SW_RESET release → START_CTRL → poll lock with timeout and a
  `status reg = %x` failure print (the SS analogue of QUSB2's
  USB2 exit signal).

### 2.3 Clocks, resets, GDSC, pipe clock

GCC IDs (Linux `qcom,gcc-msm8998.h`, master; branch/BCR offsets per
gcc-msm8998.c as tabulated in usb-host-plan §2.1–2.2):

| Item | ID | Reg | Now |
|---|---|---|---|
| `GCC_USB3_PHY_AUX_CLK` | 119 | `0x50000` | dummy in `qc8998gcc` v0 → must become real |
| `GCC_USB3_PHY_PIPE_CLK` | 120 | `0x50004` | **QMP pipe-clock output divider — see below** |
| `GCC_USB_PHY_CFG_AHB2PHY_CLK` | 121 | `0x6a004` | dummy → real (shared with QUSB2) |
| `GCC_USB3_CLKREF_CLK` | 166 | `0x88008` | dummy → real ("ref"; parent XO) |
| `GCC_USB3_PHY_BCR` / `GCC_USB3PHY_PHY_BCR` | 69 / 70 | `0x50020` / `0x50024` | no reset provider yet → add with QUSB2's |
| `GCC_USB3_DP_PHY_BCR` | 71 | (combo DP block) | upstream SS node lists only 69/70; whether 71 must also deassert for the shared combo block **[VERIFY]** |
| `USB_30_GDSC` | 2 | `0xf004` | shared with DWC3 wrapper (HS milestone) |

**Pipe clock trap:** upstream dtsi declares the PHY a clock
provider (`usb3_phy_pipe_clk_src`, `#clock-cells=<0>` feeding DWC3
PIPE). GCC 120 is on the QMP side of that clock. OpenBSD's
`phy_device` framework (8.0 `ofw_misc.h`) offers only `pd_enable` —
no clock-output registration — so SS bring-up must additionally
register a clock provider from the PHY driver (pattern:
`clock_register()` in `kernel/qc8998gcc.c`) or prove DWC3 gets its
PIPE clock purely via GCC 120 with QMP powered. HS-only mode
sidesteps this entirely via UTMI-as-PIPE (mock_utmi, usb-host-plan
§2.3); that is a large part of why SS is deferred behind HS.

### 2.4 DWC3/controller side (shim + config reversal)

Enabling SS reverses the HS-only shim choices (usb-host-plan §3–4):

- Remove `qcom,select-utmi-as-pipe-clk`; QSCRATCH UTMI-as-PIPE
  dance must not run (PIPE clock then comes from QMP, §2.3).
- `phys = <&qusb2phy>, <&usb3phy>`, `phy-names = "usb2-phy","usb3-phy"`
  (or stock `usb-phy` 2-entry form — `xhci_init_phys` tries both).
- `assigned-clock-rates`: master back to **120 MHz** (HS used 60);
  mock_utmi stays 19.2 MHz (unused in SS mode but harmless).
- Drop `maximum-speed = "high-speed"`.
- `xhci_init_phys()` will call this driver's `pd_enable` for
  usb3-phy — with the skeleton in place that currently returns
  EOPNOTSUPP by design (§3). The SS milestone replaces the stub;
  until then the shim must keep usb3phy out of `phys`.

### 2.5 Type-C mux absence (the un-driverable part, for now)

- No Type-C role/orientation driver exists in this tree's scope:
  stock has PMI8998 `qcom,qpnp-pdphy` (USB-PD) and charger/OTG VBUS;
  OpenBSD 8.0/taimen tree has neither (usb-host-plan §2.7,
  driver-matrix pdphy = XL/defer). Wahoo's comment (§1.2) is the
  upstream admission of the same gap.
- Consequences for SS specifically (HS survives without it because
  D+/D− are orientation-insensitive): SS TX/RX pairs **swap with
  connector orientation**, and the combo lane(s) are muxed
  USB↔DP by the TCSR dp-phymode word (§2.1). Without a mux driver:
  - Orientation must be assumed fixed at whatever ABL left, and
    SS enumeration tested with the plug in **both** orientations
    (one will presumably fail or fall back to HS — record which).
  - DP alt-mode state at handoff could route the lane(s) to DP;
    forcing USB mode via TCSR (§2.1 resolution) is the mux-driver
    substitute — acceptable for a fixed host-only port, but it
    must be a conscious, logged write, not an accident.
- VBUS: phone-supplied VBUS needs the PMI8998 charger/OTG path
  (absent). SS test rig therefore also uses an externally-powered
  hub/adapter first (same caveat as HS, usb-host-plan §2.7); a
  bus-powered SS device test is a separate, later criterion.

## 3. Skeleton delivered (`kernel/qcqmpusb3.c`)

- Matches **`qcom,msm8998-qmp-usb3-phy` only** (stock
  `qcom,usb-ssphy-qmp-v2` deliberately unmatched, §1.3/header).
- Attach: maps reg0, **one read** at offset `0x00` (liveness probe;
  semantics [VERIFY], value logged verbatim, not interpreted),
  prints `DEFERRED SS PHY (HS-only), probe word@0x00=… regsz=…`,
  registers `phy_device` with a stub `pd_enable` that logs
  `SS PHY enable DEFERRED (EOPNOTSUPP)` and returns `EOPNOTSUPP`.
- **No writes anywhere**: no `bus_space_write_*`, no
  `clock_enable_all`, no `reset_deassert_all`, no regulators, no
  pinctrl, no TCSR/regmap access. `xhci_init_phys()` ignores the
  stub's error, so even a mis-shimmed DT keeps HS attach working.
- Integration (lead's call, not in this task): `files.fdt` device/
  attach/file lines next to `amlusbphy` + `qcqmpusb3* at fdt?` in a
  config, upstream-shaped DT node (shim). Default HS builds should
  not enable it (node stays out of `phys`; matching a
  shim-disabled node never happens — and if it did, probe-only
  attach is harmless).

## 4. SS milestone ladder (post-goal, in order)

| Step | Work | Exit criterion |
|---|---|---|
| SS0 (this task) | Skeleton probe (§3) | DEFERRED log line on HW; probe word recorded (≠ dead-bus pattern); HS path unchanged |
| SS1 | Read-only dump: probe both TCSR words + neighbours, candidate PCS_STATUS offsets, GCC branch/BCR states; resolve §2.1 and lane bases (§2.2) | Written register map; TCSR word identified with evidence |
| SS2 | GCC: real branches 119/120/121/166 + BCRs 69/70 (+71 if [VERIFY] says so) in `qc8998gcc`; `pd_enable` = clocks/resets only | PHY regs answer after enable; lock poll fails *cleanly* with status print (tables still absent) |
| SS3 | Tables from stock seq (§2.2), TCSR USB-mode write, SW_RESET→START_CTRL→lock poll; pipe-clock provider (§2.3) | PCS lock on chosen lane, both plug orientations recorded (§2.5) |
| SS4 | Shim reversal (§2.4); SS device (RTL8153 `ure` at 5 Gb/s or UASP stick) | dmesg/usbdevs shows SuperSpeed (not 480M); HS regression still passes with shim flag off |

## 5. Uncertainties [VERIFY on HW]

1. §2.1 TCSR word (0xb244 clamp vs 0xb248 dp-phymode) and bitfields.
2. Combo lane bases / which lane is USB3; reg-offset cell mapping;
   stock init-seq third-cell semantics.
3. Whether `GCC_USB3_DP_PHY_BCR` (71) must deassert/deassert-order.
4. Pipe-clock ownership (QMP provider vs GCC 120 vs both), §2.3.
5. ABL handoff mux/orientation state; DP alt-mode left stuck (§2.5).
6. Probe word@0x00 semantics (skeleton logs it; may be ~0 if the
   block is GDSC-collapsed at handoff — that itself is SS1 data).
7. Stock supply names/voltages vs upstream vreg list (§1.3) once
   RPM regulators exist; until then ABL votes are assumed (§2.2).

## Sources

- Linux master (fetched 2026-12-20):
  `drivers/phy/qualcomm/phy-qcom-qmp-usb.c` (match table, msm8996
  cfg/offsets, no tcsr), `arch/arm64/boot/dts/qcom/msm8998.dtsi`
  (§1.1 node), `include/dt-bindings/clock/qcom,gcc-msm8998.h`
  (§2.3 IDs).
- Downstream: `calebccff/linux-wahoo` `taimen/stable`
  `msm8998-google-wahoo.dtsi` (§1.2 HS-only proof).
- Stock taimen base DTB decompile (host-local
  `/tmp/opencode/taimen-dtb/taimen-base.dts`, lines 4220-4236;
  summarised in `research/taimen-dtb.md` §7e) (§1.3).
- In-tree: `research/usb-host-plan.md` (§1 table, §2.3/§2.5/§2.7,
  §3–4 shim), `kernel/qcqmpusb3.c` (§3),
  `kernel/qc8998gcc.c` (dummy-clock scope, clock_register pattern),
  `kernel/qc8998tlmm.c` (strict-match precedent).
- OpenBSD 8.0 (local `/tmp/opencode_a1/src`): `sys/dev/fdt/syscon.c`
  (regmap_register, "syscon" match), `sys/dev/ofw/ofw_misc.h`
  (phy_device, regmap_byphandle), `sys/dev/fdt/xhci_fdt.c`
  (`xhci_init_phys` error handling, usb-phy/phys fallbacks),
  `sys/dev/fdt/amlusbphy.c` (PHY driver template).
