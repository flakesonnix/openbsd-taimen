# C.13 — Type-C / USB role control for taimen peripheral mode

Scope: fixed HS-only **peripheral** (device) role on the DWC3 in the
USB-C port, for the C.12 CDC ACM gadget (`kernel/qcdwc3dev.c`).
No Type-C/PD driver design beyond what v0 needs. Read-only research;
the only change this note proposes is, in §8, a *text*
extension to patch `0004` (no patch file written).

> **Verdict (v0): fixed peripheral, no role negotiation in OpenBSD.**
> 1. Build peripheral-only kernels: `qcdwusb*` present (patch 0004),
>    `xhci*` **absent** (already trimmed in TAIMEN/TAIMENRD).
> 2. `qcdwc3dev_match()` becomes a *negative* gate: claim `snps,dwc3`
>    when `dr_mode="peripheral"` **or absent** (stock DT has no
>    `dr_mode` — verified §2), reject explicit `"host"`/`"otg"`.
> 3. Extend patch 0004 in `qcdwusb_attach()` (wrapper, before
>    `simplebus_attach()`): QSCRATCH UTMI-as-PIPE dance + VBUS
>    override (§8 exact bits), gated on the same `dr_mode` reading.
> 4. `qcdwc3dev_attach()` calls `phy_enable` for the HS PHY
>    (today nobody does — §5.3).
>
> This works **iff** ABL leaves the PMI8998 pdphy presenting Rd
> (sink) at handoff, which is the normal fastboot/gadget end state.
> That residue is the single load-bearing assumption [VERIFY on HW].
> Forcing `dr_mode="peripheral"` in the shim DT is the correct
> long-term shape but needs FDT-insert machinery the shim does not
> have (§7.2) — do not block v0 on it.

## 1. Evidence base

- Stock runtime DT (base + DTBO idx12, host-local decompile under
  `/tmp/opencode/taimen-dtb/`, summed up in
  `research/taimen-dtb.md` §6/§7e — blobs never committed).
- Downstream wahoo DTS shape: `research/usb-host-plan.md` §3,
  `research/qmp-usb3-plan.md` §1.2, `research/linux-references.md:82-85`.
- Linux master `drivers/usb/dwc3/dwc3-qcom.c` (fetched this task):
  QSCRATCH offsets/bits, `dwc3_qcom_vbus_override_enable()`,
  `dwc3_qcom_select_utmi_clk()`, probe-time `dr_mode` handling.
- In-tree: `kernel/qcdwc3dev.c`, `patches/0004-qcdwusb-compat.patch`,
  `kernel/TAIMEN{,RD}`, OpenBSD 8.0 `sys/dev/fdt/qcdwusb.c` /
  `xhci_fdt.c` (`/tmp/opencode_a1/src`).

## 2. Stock Android: role lives in pdphy + extcon, not `dr_mode`

### 2.1 The pdphy node

`/soc/qcom,spmi@800f000/qcom,pmi8998@2/qcom,usb-pdphy@1700`
(label `pmi8998_pdphy`), compatible `qcom,qpnp-pdphy`, SPMI
`reg <0x1700 0x100>`, supplies `vdd-pdphy-supply`, `vbus-supply`,
`vconn-supply`, 7 interrupts (`sig-tx`, `sig-rx`, `msg-tx`,
`msg-rx`, `msg-tx-failed`, `msg-tx-discarded`, `msg-rx-discarded` —
BMC signalling + PD message FIFO). It is an **extcon provider**:
the DWC3 wrapper carries `extcon = <&pmi8998_pdphy>` (phandle
`0x7a`), i.e. in Android the downstream `dwc-usb3-msm` glue learns
host/device role from pdphy state changes over extcon, never from a
`dr_mode` property. DTBO frag 10 re-points `vbus-supply` to the
parallel SMB138x slave charger (`smb138x_vbus`), frag 11 sets its
`qcom,otg-current-limit` — the phone-as-source VBUS path is the
charger IC, also AP-driven, no OpenBSD driver.

### 2.2 PDO / port-type props (DTBO frag 94, merged runtime values)

Decoded as quads `[type, mV, mA, flags]`; the mV/mA reading
cross-checks against the `max-snk-*` props in the same fragment
(arithmetic shown). Enum *names* are **[VERIFY]** against the
downstream `qpnp-pdphy` header (not in-tree/fetched); the values
and their sink-first bias are not in doubt.

| prop (frag 94 @ `pmi8998_pdphy`) | value | decode |
|---|---|---|
| `src-pdo` | `<0 5000 900 0>` (1 quad) | one fixed source PDO: 5 V / 900 mA — phone-as-host OTG is deliberately feeble |
| `snk-pdo` | `<0 5000 3000 0, 0 9000 3000 0>` (2 quads) | sink PDOs 5 V/3 A, 9 V/3 A |
| `max-snk-mv` / `max-snk-ma` | `9000` / `3000` (`0x2328`/`0xbb8`) | matches snk-pdo[1] — confirms the quad decode |
| `max-snk-mw` | `27000` (`0x6978`) | 9 V × 3 A |
| `op-snk-mw` | `7500` (`0x1db0`) | 5 V × 1.5 A operating draw |
| `port-type` | `<2>` | DRP (dual-role port) under the usual `SNK=0, SRC=1, DRP=2` enum [VERIFY name] |
| `default-role` | `<0>` | sink-first default power role [VERIFY name] |
| `try-role-hw` | present (boolean) | hardware Try-role (DRP toggling in pdphy HW, not AP software) |

Base DTB (pre-overlay) also carries `qcom,default-sink-caps`
3 mV/mA pairs (5 V/3 A, 9 V/3 A, 12 V/2.25 A) — the driver's
fallback sink advertisement; frag 94's PDO props supersede it at
runtime. Either way Android taimen is a **DRP, sink-default** port
whose negotiated contract is entirely a PMI8998 AP-driver state
machine (SPMI interrupts above + SMB2 charger). OpenBSD has none
of: SPMI pdphy driver, charger driver, extcon/role-switch
consumer (`docs/driver-matrix.md:43` rates pdphy XL/defer;
`research/usb-host-plan.md` §2.7). For v0 we simply never touch
SPMI — PMIC registers keep ABL's last programmed state (§3).

### 2.3 What stock DWC3 DT does *not* carry (verified by grep)

Base+DTBO `dwc3@a800000`: **no `dr_mode`, no `maximum-speed`, no
`qcom,select-utmi-as-pipe-clk`**; only `usb-phy = <&qusb_phy0
&ssphy>` (legacy 2-entry), `tx-fifo-resize`, snps quirks.
Wrapper `ssusb@a800000`: compat `qcom,dwc-usb3-msm` only, sinks
described in `research/taimen-dtb.md:149,255-262`.
Consequence: any OpenBSD code that *requires* `dr_mode` (or
`select-utmi-as-pipe-clk`) on stock DT silently never runs (§5).

### 2.4 Downstream wahoo contrast

msm8998-mainline wahoo (the only known-working mainline config on
this board) *adds* exactly the upstream-style props stock lacks:

```
&usb3_dwc3 { phys = <&qusb2phy>;  phy-names = "usb2-phy";  /* SS dropped */
             maximum-speed = "high-speed";
             dr_mode = "peripheral"; };   /* "Force to peripheral until
                                              we have Type-C hooked up" */
&usb3 { qcom,select-utmi-as-pipe-clk; assigned-clock-rates = <19200000>,<60000000>; }
```

(`research/qmp-usb3-plan.md:53-62`, `research/usb-host-plan.md:234-244`.)
Note it forces peripheral *in DT* and drops the SS PHY — the
shape §7.2 recommends for the shim once it can insert props.

## 3. Why peripheral-on-a-cable usually enumerates with no negotiation (HS-only)

Role negotiation (CC toggle, Try.SRC/SNK, PD contract) decides
who sources VBUS and at what voltage. For a *fixed sink* at
default 5 V none of it is needed by the device side:

1. **CC/Rd (attach detect).** A PC/laptop USB-C port is a Source:
   it puts Rp on CC1+CC2 and waits. Any sink presenting Rd
   (5.1 kΩ) on either CC leg is accepted; the source then applies
   default 5 V VBUS (current class advertised by Rp value, no PD
   messages required) and the CC leg that fired also gives
   plug orientation for free. Taimen's pdphy presents Rd when in
   sink/default role — and DTBO says default-role = sink. ABL
   ends in fastboot/gadget (sink) state, so [VERIFY] Rd is still
   asserted after the shim jumps to OpenBSD; nobody deasserts it,
   because OpenBSD never writes SPMI. Plug-*after*-boot works the
   same way: Rd assertion is a static resistor, not a message
   exchange — the host detects attach by itself.
2. **VBUS.** Supplied by the host end; the phone only *sinks* it.
   The DWC3 side needs VBUS-*valid* signalling, which the QSCRATCH
   override fakes (§4/§8) — it sources nothing and must not be
   confused with charger OTG boost (host direction, deferred).
3. **Data role.** The host (DFP) drives bus reset; a powered
   gadget with D+ pull-up up enumerates. `DWC3` device-mode
   connect needs `RUN_STOP` + session-valid, i.e. steps in
   `qcdwc3dev_attach()` plus the §8 override — no DRSwap, no PD.
4. **Orientation.** USB 2.0 D+/D− land on **both** A6/B6 and
   A7/B7 of the Type-C receptacle (wired in parallel by the
   connector/cable), so flipping the plug is electrically a
   no-op for HS. SS TX/RX pairs (A2/A3 vs B2/B3) are the ones that
   swap — that mux is exactly what HS-only defers
   (`research/qmp-usb3-plan.md` §2.5). SBU1/SBU2 swap on flip too,
   but SBU carries UART-debug/alt-mode, unused here.

Caveats where "usually" fails — all host/cable-side, none fixable
in the gadget driver: a **PD-only charger brick** that withholds
5 V until a PD contract (and often lacks USB data entirely);
a **charge-only cable** (no D+/D−); ABL residue in *source* role
(Rp presented → source-vs-source standoff, no VBUS anywhere);
Rd somehow released at handoff (host never applies VBUS —
contingency §7.4). Test host = PC USB port, normal data cable.

## 4. DWC3 glue facts (`dwc3-qcom.c`, current master)

From `research/c12-dwc3-registers.md` §11 (fetched copy, re-verified
this task against master):

- QSCRATCH window: wrapper reg0 base + `0xf8800`, size `0x400`
  (`SDM845_QSCRATCH_BASE_OFFSET/SIZE`). On taimen stock wrapper
  reg0 `0xa800000/0xf8c00` covers it exactly.
- `dwc3_qcom_select_utmi_clk()` (only with
  `qcom,select-utmi-as-pipe-clk`, HS-only builds with no SS PHY):
  §8 sequence on `QSCRATCH_GENERAL_CFG +0x08`.
- `dwc3_qcom_vbus_override_enable(bool)`:
  `QSCRATCH_SS_PHY_CTRL +0x30` `LANE0_PWR_PRESENT` BIT(24);
  `QSCRATCH_HS_PHY_CTRL +0x10` `UTMI_OTG_VBUS_VALID` BIT(20) |
  `SW_SESSVLD_SEL` BIT(28); clear counterpart when disabling.
  Called at probe when `dr_mode == peripheral`, and again on
  gadget run/stop. This is what makes the UTMI interface report
  VBUS/session valid so the core raises connect events —
  without it a peripheral on this glue may never enumerate
  (`research/c12-dwc3-registers.md` §11.3).
- Upstream glue matches only `qcom,snps-dwc3` today — stock
  `qcom,dwc-usb3-msm` wrapper needs patch 0004 (or shim rewrite),
  same conclusion as `research/usb-host-plan.md` §1/§4.

## 5. Current-tree audit: three independent ways enumeration is dead today

### 5.1 Host-steal / match gate (the `dr_mode` trap)

- `xhci_fdt` matches `snps,dwc3` **unconditionally** (OpenBSD 8.0
  `xhci_fdt.c:78-85`) and `xhci_snps_init()` forces
  `GCTL.PRTCAPDIR = HOST` ("We don't support device mode",
  `xhci_fdt.c:333-337`). If `xhci*` is compiled in and wins the
  node, the gadget can never run; the phone presents as a host
  with no VBUS source — dead port.
- `qcdwc3dev_match()` (`kernel/qcdwc3dev.c:694-713`) claims the
  node only if `snps,dwc3` **and** `dr_mode` reads exactly
  `"peripheral"`. Stock DT has no `dr_mode` (§2.3) ⇒ return 0 ⇒
  gadget declines even when offered. (Note:
  `docs/msm8998-usb-device-mode.md:46-49` still calls this match
  "unconditional" — stale; trust the code.)
- Even with `dr_mode="peripheral"` present, if both drivers are
  compiled both matches return 1 and autoconf order decides —
  fragile. v0 must not compile `xhci*` into peripheral kernels
  (see §7); a future shared kernel needs an `xhci_fdt` dr_mode
  gate patch as well (§8.3).

### 5.2 Wrapper never descended in TAIMEN/TAIMENRD

TAIMEN/TAIMENRD trim `qcdwusb*`/`xhci*` (comments
`kernel/TAIMEN:26-28,120-125`) — only `qcdwc3dev*` is present.
OpenBSD `simplebus` does not recurse into the unmatched
`qcom,dwc-usb3-msm` wrapper (§5 trap in
`research/usb-host-plan.md:40-49`), so `dwc3@a800000` is never
offered to `qcdwc3dev` at all, and wrapper clocks/GDSC (via
`qcdwusb_attach()`, `qcdwusb.c:61-65`) never enable. Patch 0004
(match extension) is written and apply-checked but is a
match-only patch: QSCRATCH/PHY/GCC are explicitly out of its
scope (`patches/0004-qcdwusb-compat.patch:60-69`).

### 5.3 HS PHY never enabled in the peripheral path

`xhci_fdt` calls `xhci_init_phys()` → `phy_enable_prop_idx(
"usb-phy",0)` fallback `phy_enable("usb2-phy")`
(`xhci_fdt.c:454-471`). `qcdwc3dev_attach()` does **no**
`phy_enable` call (grep: none) — QUSB2 init
(`kernel/qcqusb2phy.c`, provider registered, `pd_enable` at
`:321`) is never triggered from the gadget side today;
enumeration would rely entirely on ABL leaving the PHY powered
*and* correctly tuned. Stock DT even carries separate
host/device QUSB2 init-seqs (DTBO frag 92; they differ at
`0x21c`), while `qcqusb2phy` v0 plays one generic 8998 table —
existing [VERIFY], see §9.

Plus the known non-role gates from earlier notes, unchanged:
GCC USB branches/BCR/GDSC providers absent (dummy no-ops),
QSCRATCH dances absent (§8), SMMU identity unverified
(`research/c12-dwc3-registers.md` §11.4/§12).

## 7. Minimal v0 role strategy

### 7.1 Decision (implement this)

Fixed role by *build + DT-absence semantics*, pokes in the wrapper:

1. **Config:** TAIMEN/TAIMENRD add `qcdwusb* at fdt?` (with patch
   0004 applied), keep `xhci*` (and USB host stack) **out**,
   keep `qcdwc3dev*`. (`qcqusb2phy*` provider line per its own
   header integration note, `kernel/qcqusb2phy.c:85-94`.)
2. **Match:** `qcdwc3dev_match()` — claim `snps,dwc3` unless
   `dr_mode` is explicitly `"host"` or `"otg"`; `"peripheral"`
   and absent both claim. Rationale: absent is the stock-DT fact
   (§2.3); explicit host is the only signal that a future
   shimmed/host DT intends the other driver. Log the outcome.
3. **Glue pokes:** patch-0004 extension in `qcdwusb_attach()`
   (§8.1): UTMI-as-PIPE dance (§8 gate) + VBUS override set
   unless `dr_mode="host"` (then explicitly *clear* — ABL may
   have left Android's bits set). Pokes run after
   power/clock/reset enable, before `simplebus_attach()`, i.e.
   before either child probes `GCTL`.
4. **PHY:** `qcdwc3dev_attach()` calls
   `phy_enable_prop_idx(faa->fa_node, "usb-phy", 0)`, fallback
   `phy_enable(..., "usb2-phy")` (mirror `xhci_fdt.c:458-462`),
   logs result, does not abort on failure (ABL-left-powered
   fallback stays possible).
5. **Nothing else:** no pdphy/SPMI writes, no charger/VBUS
   sourcing, no extcon, no role-switch framework. The
   `extcon = <&pmi8998_pdphy>` wrapper prop is ignored, harmless.

### 7.2 Rejected for v0: shim forces `dr_mode="peripheral"` in DT

Correct long-term shape (matches wahoo §2.4; lets one DT serve
both host and peripheral kernels via symmetric gates; the shim
will need FDT-insert machinery anyway for upstream clock/reset
IDs, `research/usb-host-plan.md` §4 ~100 lines). But today
`boot/shim_main.c` only overwrites `/chosen/bootargs` **in
place if it fits** (`boot/shim_main.c:562-580`; FDT is never
grown). Inserting a new 11-byte string prop into
`dwc3@a800000` means shifting the struct block and fixing
offsets/sizes — structural FDT editing, disproportionate risk
for one prop, and the reason patch 0004 already rejected a
shim-side compat rewrite (`patches/0004-qcdwusb-compat.patch:41-54`).
Trick replacements (renaming `tx-fifo-resize` in the strings
block) still cannot grow the *value* space. Defer: when the
§4 FDT-rebuild lands, shim should set `dr_mode="peripheral"`,
`maximum-speed="high-speed"`, `qcom,select-utmi-as-pipe-clk`
together and §7.1.2/3 can tighten to require them.

### 7.3 Rejected: unconditional match / full pdphy driver

- Ignore `dr_mode` entirely (always claim): one line simpler,
  but silently wrong-role on any future host-intended DT and
  removes the only guard against §5.1. The negative gate costs
  ~5 lines. Rejected.
- pdphy/DRP driver (SPMI + charger + CC state machine + role
  framework): XL (`docs/driver-matrix.md:43`), and unnecessary
  for a fixed sink *if* §3's residue assumption holds. Revisit
  only on HW evidence (§9).

### 7.4 Contingency if Rd residue fails on HW

Cheapest next step is *not* a PD driver: poke PMI8998 pdphy CC
registers over SPMI (existing `qcspmi` path) to statically
assert Rd (sink advertisement), no message exchange. Register
offsets/bits are downstream `qpnp-pdphy` facts not yet in-tree
[VERIFY from downstream source at that time]. Only if static-Rd
also fails (e.g. port left in source/DP-altmode mux state) does
role control become a real driver milestone.

## 8. Exact proposal (text only — no patch file in this task)

### 8.1 Patch 0004 extension: QSCRATCH pokes in `qcdwusb`

Placement: `qcdwusb_attach()`, between `reset_deassert_all()`
and `simplebus_attach()` (upstream `qcdwusb.c:61-65`) — the
wrapper owns reg0 `0xa800000/0xf8c00`, which contains QSCRATCH;
children see clocks live and pokes already applied, exactly
like Linux glue-before-core (`dwc3-qcom.c` probe order).

```c
/* --- proposal sketch, not applied --- */
#define QC_QSCRATCH_OFF		0xf8800	/* SDM845_QSCRATCH_BASE_OFFSET */
#define QC_QSCRATCH_SIZE	0x400
#define QC_GENERAL_CFG		0x08
#define QC_PIPE_UTMI_CLK_SEL	(1U << 0)
#define QC_PIPE3_PHYSTATUS_SW	(1U << 3)
#define QC_PIPE_UTMI_CLK_DIS	(1U << 8)
#define QC_HS_PHY_CTRL		0x10
#define QC_UTMI_OTG_VBUS_VALID	(1U << 20)
#define QC_SW_SESSVLD_SEL	(1U << 28)
#define QC_SS_PHY_CTRL		0x30
#define QC_LANE0_PWR_PRESENT	(1U << 24)

/* RMW with readback flush (posted-write guarantee), Linux parity. */
static void qc_setbits(bus_space_tag_t iot, bus_space_handle_t ioh,
    bus_size_t off, uint32_t bits)
{
	uint32_t v = bus_space_read_4(iot, ioh, off);
	bus_space_write_4(iot, ioh, off, v | bits);
	(void)bus_space_read_4(iot, ioh, off);
}
/* qc_clrbits(): same with v & ~bits */

static void
qcdwusb_qscratch(struct fdt_attach_args *faa)
{
	bus_space_handle_t qio; char role[16]; int len, dance;

	if (faa->fa_nreg < 1 ||
	    faa->fa_reg[0].size < QC_QSCRATCH_OFF + QC_QSCRATCH_SIZE)
		return;			/* stock 0xf8c00 passes; log in real code */
	if (bus_space_map(faa->fa_iot,
	    faa->fa_reg[0].addr + QC_QSCRATCH_OFF, QC_QSCRATCH_SIZE,
	    0, &qio))
		return;

	/* Role: wrapper prop wins, else dwc3 child, else absent (=periph v0). */
	len = OF_getprop(faa->fa_node, "dr_mode", role, sizeof(role));
	if (len <= 0) { /* walk OF_child(faa->fa_node) for snps,dwc3, same read */ }

	/* UTMI-as-PIPE: HS-only/no-SS builds only (see text). */
	dance = (OF_getproplen(faa->fa_node, "qcom,select-utmi-as-pipe-clk") >= 0) ||
	    OF_is_compatible(faa->fa_node, "qcom,dwc-usb3-msm"); /* v0 stock */
	if (dance) {
		qc_setbits(iot, qio, QC_GENERAL_CFG, QC_PIPE_UTMI_CLK_DIS);
		delay(200);	/* Linux: usleep_range(100,1000) */
		qc_setbits(iot, qio, QC_GENERAL_CFG,
		    QC_PIPE_UTMI_CLK_SEL | QC_PIPE3_PHYSTATUS_SW);
		delay(200);
		qc_clrbits(iot, qio, QC_GENERAL_CFG, QC_PIPE_UTMI_CLK_DIS);
	}

	/* VBUS override: set for peripheral/absent, clear for host. */
	if (len > 0 && strcmp(role, "host") == 0) {
		qc_clrbits(iot, qio, QC_SS_PHY_CTRL, QC_LANE0_PWR_PRESENT);
		qc_clrbits(iot, qio, QC_HS_PHY_CTRL,
		    QC_UTMI_OTG_VBUS_VALID | QC_SW_SESSVLD_SEL);
	} else {
		qc_setbits(iot, qio, QC_SS_PHY_CTRL, QC_LANE0_PWR_PRESENT);
		qc_setbits(iot, qio, QC_HS_PHY_CTRL,
		    QC_UTMI_OTG_VBUS_VALID | QC_SW_SESSVLD_SEL);
	}
	/* real code: printf readback of +0x08/+0x10/+0x30 + role + dance */
	bus_space_unmap(faa->fa_iot, qio, QC_QSCRATCH_SIZE);
}
```

Gate notes:
- Dance gate is role-independent: it is about *no SS PIPE clock*.
  The `qcom,dwc-usb3-msm` fallback is v0-only (this kernel never
  powers QMP; `qcqmpusb3` is a deferred stub). When SS lands,
  dance must be prop-only and the prop absent — dance with a
  live PIPE clock would break SS (`research/qmp-usb3-plan.md` §2.4).
- `delay(200)` in attach context matches existing driver style
  (`qcdwc3dev` bounded `delay()` polls); never in interrupt path.
- Readback print is the HW diagnostic distinguishing "GDSC/
  clocks dead, writes dropped" from "bits set, still no
  enumeration → CC/VBUS/PHY problem upstream of DWC3".

### 8.2 `qcdwc3dev_match` + attach deltas (sketch)

```c
/* match: replace len<=0 reject with reject-only-on-explicit-host */
len = OF_getprop(faa->fa_node, "dr_mode", buf, sizeof(buf));
if (len > 0) {
	buf[sizeof(buf) - 1] = '\0';
	if (strcmp(buf, "host") == 0 || strcmp(buf, "otg") == 0)
		return (0);
}
return (1);	/* "peripheral" or absent (stock DT): claim */

/* attach, before GCTL PRTCAPDIR write (~qcdwc3dev.c:768): */
rv = phy_enable_prop_idx(faa->fa_node, "usb-phy", 0);
if (rv != 0)
	rv = phy_enable(faa->fa_node, "usb2-phy");
printf("... hs phy_enable=%d\n", rv);	/* log only; ABL-residue fallback */
```

### 8.3 Future shared-kernel hardening (not v0)

If one kernel ever compiles both drivers: gate `xhci_fdt_match`
symmetrically (claim `snps,dwc3` only when `dr_mode` absent or
`"host"`), and let `qcdwusb` §8.1's role reading be the single
source both children inherit decisions from. Until then,
config exclusion (§7.1.1) is the gate.

## 9. Risks

| # | Risk | Effect if wrong | v0 posture |
|---|---|---|---|
| R1 | ABL leaves pdphy in source role, Rd released, or DP-altmode mux state | Host never applies VBUS / no data route → no enumeration, silent | [VERIFY on HW] plug-at-boot + plug-after-boot tests; contingency §7.4 |
| R2 | Test source is PD-only brick / charge-only cable | No default 5 V or no D+/D− → looks like driver bug | Test rig: PC port + known data cable only (§3) |
| R3 | `xhci*` re-enters a peripheral config (GENERIC-derived config!) | Host-steal, `GCTL=HOST`, gadget dead (§5.1) | Keep xhci trimmed in TAIMEN{,RD}; §8.3 before any shared config |
| R4 | Wrapper clocks/GDSC not actually enabled (GCC providers dummy) | QSCRATCH writes dropped, core regs garbage | Readback print (§8.1); GCC USB rows are the parallel milestone |
| R5 | UTMI dance fallback fires while SS ever becomes live | SS PIPE clock broken | Dance is stock-compat v0 hack; remove fallback with SS (§8.1 note) |
| R6 | VBUS override always-on masks real disconnect/suspend | Gadget may miss disconnect events; Linux re-asserts on run/stop instead | Accept v0 (polled, fixed cable); revisit with IRQ/PM work |
| R7 | `phy_enable` re-inits QUSB2 with generic table vs stock device seq (frag 92 differs @0x21c/0x23c) | PLL no-lock / marginal HS signalling | Log-only failure = keep ABL state; PLL print in `qcqusb2phy` is the signal; seq table [VERIFY] |
| R8 | VBUS sunk into charger path with no charger driver | Charging behaviour = ABL register residue; thermals/current unmediated | Never source; phone draws per host Rp class; monitor on HW, do not leave plugged unattended pre-verification |
| R9 | `dr_mode` absent=peripheral mis-claims a future host DT | Gadget steals node from xhci on host-intended system | Explicit-host reject (§7.1.2); tighten when shim sets props (§7.2) |
| R10 | SMMU not identity at handoff (out of role scope) | DWC3 DMA faults/hang regardless of role | Existing caveat (`usb-host-plan.md` §2.8); watch first HW boot |

## 10. HW verification checklist (role-specific slice)

1. Boot plugged into PC (data cable): connector VBUS ≈5 V;
   `qcdwusb` readback print shows dance+override applied;
   host sees CDC ACM enumeration at HS. → closes R1-plugged-at-boot, R4.
2. Boot unplugged, then plug in; unplug/replug ×3; flip plug
   orientation (both must enumerate — §3 item 4). → closes
   plug-after-boot Rd residue, R6 gross behaviour.
3. `usb-phy` enable line: OK vs error; if error *and*
   enumeration still works, ABL powered the PHY (note it).
4. Negative controls (document, don't debug): PD charger brick,
   charge-only cable — expect no tty (§3).
5. Confirm no `xhci0` in dmesg for peripheral kernels (R3).

## Sources

- In-tree: `research/taimen-dtb.md:149,255-262`;
  `research/usb-host-plan.md` §1,§2.3,§2.7,§3,§4;
  `research/qmp-usb3-plan.md` §1.2,§2.5;
  `research/c12-dwc3-registers.md` §11;
  `research/linux-references.md:82-91`;
  `kernel/qcdwc3dev.c:694-713` (match; attach `GCTL` block follows);
  `kernel/TAIMEN:26-28,120-125`;
  `patches/0004-qcdwusb-compat.patch:41-69`; `boot/shim_main.c:562-580`.
- Stock DT (host-local `/tmp/opencode/taimen-dtb/taimen-base.dts`,
  `taimen-dtbo12.dts` frags 10/11/92/94): pdphy node + PDO props,
  wrapper `extcon`, absence of `dr_mode`/`maximum-speed`/
  `select-utmi-as-pipe-clk` on `dwc3@a800000`.
- Linux master (fetched this task): `drivers/usb/dwc3/dwc3-qcom.c`
  (QSCRATCH map, `dwc3_qcom_vbus_override_enable`,
  `dwc3_qcom_select_utmi_clk`, probe `dr_mode` handling).
- OpenBSD 8.0 (`/tmp/opencode_a1/src`): `sys/dev/fdt/qcdwusb.c:47-66`,
  `sys/dev/fdt/xhci_fdt.c:78-85,333-337,454-471`.
