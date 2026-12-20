# C.10 TLMM/pinctrl audit — `kernel/qc8998tlmm.c`

Scope: read-only audit of the 150-GPIO TLMM/pinctrl/interrupt driver
(`kernel/qc8998tlmm.c`, 932 lines) against:

- Linux v6.12 `drivers/pinctrl/qcom/pinctrl-msm8998.c` +
  `pinctrl-msm.c` (+ `pinctrl-msm.h`, `linux/irq.h` IRQ_TYPE values),
  fetched to `/tmp/opencode/c10/` for this audit (driver header claims
  torvalds/master; encodings checked are stable in v6.12);
- OpenBSD 8.0 in `/tmp/opencode_a1/src`: `dev/ofw/ofw_pinctrl.c`,
  `dev/ofw/ofw_gpio.c/.h`, `dev/fdt/qcgpio_fdt.c`,
  `arch/arm64/dev/simplebus.c` + `mainbus.c`,
  `arch/arm64/arm64/intr.c`;
- taimen effective DT facts in `research/c10-effective-dtb.md` §5
  (TLMM node, `uart_console_active`) and DTBO frag 106
  (`research/c10-dtbo12.md:146,167`).

No code edited. Window table cross-checked by script (see §1).

## Verdict

Register encodings, window map, mux/pull/drive values, console-state
handling and interrupt programming are **correct** against Linux.
No HIGH/CRITICAL defect in the register logic. Two MEDIUM issues are
behavioural/integration risks (output glitch on OE/mux changes;
early-attach vs GIC ordering), the rest LOW/INFO. The driver is not
yet wired into `kernel/TAIMEN{,RD}` (no `qc8998tlmm*` line — integration
is lead work per the header comment at `qc8998tlmm.c:165-171`), so
compile/link behaviour in a TAIMEN kernel was **not** verified here.

### Findings summary

| # | Sev | Finding | Site |
|---|-----|---------|------|
| F1 | MEDIUM | OE-before-OUT glitch: `config_pin` sets OE with no OUT preset; `set_pin` is a separate later call; mux-to-gpio has no IN→OUT copy (Linux does both) | `qc8998tlmm.c:517-520,556-559,890-893` |
| F2 | MEDIUM | `early 1` guarantees TLMM provider precedes pass-0 consumers, but GIC is also `early 1` in the same simplebus pass — sibling order decides whether the summary IRQ establish succeeds; failure is silent-permanent (no ic registered, no retry) | `qc8998tlmm.c:439-441,451-460,607-611` |
| F3 | LOW | `intr_target` comment overstates Linux equivalence: Linux 8998 macro leaves `intr_target_reg=0`, so literal Linux writes regs+0; driver writes target bits in `intr_cfg` (hw-sensible, matches `qcgpio_fdt`, but a deliberate deviation, not a port) | `qc8998tlmm.c:111-118,647-650` |
| F4 | LOW | `pins` buffer: `malloc(len)` with no sentinel, `OF_getprop` short read not checked (`<=0` only), loops trust NUL-termination of every string incl. last | `qc8998tlmm.c:855-863,884-887` |
| F5 | LOW | Cross-group pinctrl application is sequential (mux group applied before config group is validated); malformed non-empty bias props silently fall through the `len==0` chain | `qc8998tlmm.c:837-849,921-924` |
| F6 | LOW | `activate` dereferences `sc_pin_ih` with no NULL check; attach early-returns before malloc leave it NULL (unreachable in TAIMEN today: no `SUSPEND` option). No `cpu_suspended` guard in handler (qcgpio has one) | `qc8998tlmm.c:483,494,745-757` |
| F7 | LOW | No locking on any RMW (Linux uses `raw_spin_lock` throughout); lost-update possible if process-context config/pinctrl races interrupt-context enable/disable on the same pin. Matches `qcgpio_fdt` precedent | `qc8998tlmm.c:299-302` (all HSET/HCLR callers) |
| F8 | INFO | Re-establishing an already-established pin silently overwrites its handler; wakeup flag on the summary line is never cleared on disestablish | `qc8998tlmm.c:633-643,679-686` |
| F9 | INFO | `input-enable`/`output-enable`/`output`/open-drain silently ignored — deliberate divergence from Linux's historical OE-clearing `input-enable` quirk; console state unaffected (has none of these) | `qc8998tlmm.c:850,157-159` |
| F10 | INFO | `gpio-reserved-ranges` (wahoo DTSI: `<0 4>,<81 4>` on `&tlmm`) ignored; quiesce + GPIO ops cover pins 0–3, 81–84. Presence in merged taimen DT unverified (not listed in `c10-effective-dtb.md` §5) | `qc8998tlmm.c:385-390` |
| F11 | INFO | Callback walks only immediate children of the referenced state node; nested sub-groups (e.g. taimen `blsp1_uart3` tx/rxcts/rfr) are skipped unless their own phandle is referenced | `qc8998tlmm.c:921-929` |

## 1. Windows, strides, register offsets — PASS

- Bases `WEST 0x100000 / NORTH 0x500000 / EAST 0x900000`
  (`qc8998tlmm.c:189-191`) = Linux `pinctrl-msm8998.c:11-13`.
- Stride `0x1000`, ctl `+0x0`, io `+0x4`, intr_cfg `+0x8`, intr_status
  `+0xc` (`qc8998tlmm.c:194-197`) = Linux PINGROUP macro
  (`pinctrl-msm8998.c:38-41`: `base + 0x1000*id` etc.).
- Compressed window table (`qc8998tlmm.c:312-329`, 16 ranges) was
  regenerated from the 150 Linux `PINGROUP(id, WINDOW, ...)` entries
  by script: **exact MATCH, 150 pins, 16 ranges**
  (0–3 EAST, 4–7 WEST, 8–34 EAST, 35–37 NORTH, 38–39 WEST, 40–48 EAST,
  49–52 NORTH, 53–84 WEST, 85–96 EAST, 97–104 WEST, 105–113 NORTH,
  114–116 WEST, 117–126 EAST, 127–129 WEST, 130–131 NORTH, 132–149 WEST).
- `ngpios = 150` (`qc8998tlmm.c:229`) = Linux
  `msm8998_pinctrl_soc_data.ngpios` (`pinctrl-msm8998.c:1514`).
  Not DT-derived — correct, since the taimen reg window is `0xc00000`.
  Minimum-window check `0x900000 + 149*0x1000 + 0x10 = 0x995010`
  (`qc8998tlmm.c:235-236,412-415`) covers EAST pin 149 intr_status;
  runtime DT size `0xc00000` (`c10-effective-dtb.md:152`) satisfies it.
- `ctl_off`/`intr_cfg_off` bounds checks (`qc8998tlmm.c:346-372`)
  include the sibling register (`+0x8` covers io at +4 and status at
  +0xc respectively). The `0` sentinel is unambiguous: no valid pin
  maps to offset 0 (smallest is WEST pin 4 at `0x104000`).
- Special pins 150–153 excluded from GPIO space (header
  `qc8998tlmm.c:77-81` values match fetched Linux:
  `SDC_QDSD_PINGROUP(sdc2_clk,0x999000,14,6)` etc. and
  `UFS_RESET(ufs_reset,0x19d000)` at `pinctrl-msm8998.c:1489-1492`).
  They are also untouched by quiesce — correct, firmware may own
  SDC2/UFS state.

## 2. Mux / pull / drive encodings — PASS

| Field | Driver | Linux reference |
|---|---|---|
| pull `[1:0]` 0=none 1=down 2=keeper 3=up | `qc8998tlmm.c:200-204` | `MSM_NO_PULL/MSM_PULL_DOWN/MSM_KEEPER/MSM_PULL_UP` `pinctrl-msm.c:336-340`; keeper valid — 8998 soc_data does not set `pull_no_keeper` |
| mux `[5:2]`, mask `0xf<<2` | `qc8998tlmm.c:205,891-892` | `GENMASK(mux_bit + order_base_2(nfuncs) - 1, mux_bit)`, `nfuncs=10`, `order_base_2(10)=4` → bits 5:2 (`pinctrl-msm.c:197`) |
| drive `[8:6]`, `mA/2-1`, mA even 2..16 | `qc8998tlmm.c:206,828,900` | `msm_config_group_set` `PIN_CONFIG_DRIVE_STRENGTH`: `arg>16||arg<2||odd → invalid`, else `(arg/2)-1` (`pinctrl-msm.c:~492-498`); inverse `msm_regval_to_drive` = `(val+1)*2` (`pinctrl-msm.c:343-346`) |
| OE bit 9 | `qc8998tlmm.c:207` | `.oe_bit = 9` (`pinctrl-msm8998.c:41`) |
| io in bit0 / out bit1 | `qc8998tlmm.c:210-211` | `.in_bit=0, .out_bit=1` (`pinctrl-msm8998.c:42-43`) |

Minor doc typo: header `qc8998tlmm.c:53` names the Linux function
`msm_pinctrl_set_mux()`; actual name is `msm_pinmux_set_mux`
(`pinctrl-msm.c:181`). Encoding unaffected.

## 3. `uart_console_active` exact handling — PASS

Effective DT (`c10-effective-dtb.md:160-162`, DTBO frag 106 attaches it
as `pinctrl-0` of the console UARTDM, `c10-dtbo12.md:146`):

```
mux    { pins = "gpio4","gpio5"; function = "blsp_uart8_a"; }
config { pins = "gpio4","gpio5"; drive-strength = <2>; bias-disable; }
```

Trace through the driver:

1. `pinctrl_register()` (`qc8998tlmm.c:462`) registers every
   phandle-bearing descendant (`ofw_pinctrl.c` `pinctrl_register_child`);
   state phandle `0x331` reaches `qc8998tlmm_pinctrl`
   (`qc8998tlmm.c:911-932`), which walks immediate children mux/config.
2. Mux group: `blsp_uart8_a` → mux 2 (`qc8998tlmm.c:814-815,240`).
   Linux index check: PINGROUP(4..7) funcs are
   `{gpio, blsp_spi8, blsp_uart8_a, ...}` so `blsp_uart8_a` is index 2
   for all of gpio4–7 (fetched `pinctrl-msm8998.c` PINGROUP 4–7 lines).
   Pins 4,5 pass the 4–7 range guard (`qc8998tlmm.c:873-879`);
   gpio6/gpio7 are **not** implicitly touched — exact DT behaviour
   (2-wire console), no overreach.
3. Config group: drive-strength 2 → drv field `(2/2-1)<<6 = 0`
   (`qc8998tlmm.c:900`), bias-disable → pull 0
   (`qc8998tlmm.c:837-839`).
4. Each group is validated in pass 1 before any pin is written in
   pass 2, and each pass-2 RMW re-reads `ctl_reg`, so mux-then-config
   (either order) composes correctly:
   final ctl = mux bits `2<<2`, pull `0`, drv `0` (=2 mA), OE preserved.
   Against ABL state this is idempotent — same value written back.

Result matches the DT + Linux encodings exactly. Caveat F5 only
applies to *invalid* states, not this one.

Consumer side: `qcuartdm` calls `pinctrl_byname(node,"default")`
best-effort and ignores the return (`kernel/qcuartdm.c:329`); the
OpenBSD framework's `pinctrl_byid` also discards the provider's return
(`ofw_pinctrl.c:94`), so a `-1` from this driver is visible only in
its own `printf`s. With no TLMM provider registered yet,
`pinctrl_byphandle` returns -1 silently (`ofw_pinctrl.c:64-77`) and
ABL pin state stands — the documented fallback.

## 4. GPIO direction / glitch — F1 (MEDIUM)

- `config_pin` toggles OE only (`qc8998tlmm.c:517-520`); `set_pin`
  toggles OUT only (`qc8998tlmm.c:556-559`). This split is the
  OpenBSD `gpio_controller`(9) API itself (`ofw_gpio.h`), identical to
  `qcgpio_fdt.c` config/set. But the hog path in
  `gpio_controller_register` calls config **then** set
  (`ofw_gpio.c:76-78`), so OE goes live driving the stale OUT latch
  until the immediately following `set_pin` — a brief wrong-level
  window on any hog/output pin whose latch differs from the target.
- Linux avoids this twice over: `msm_gpio_direction_output` writes
  OUT **before** OE under lock (`pinctrl-msm.c:586-610`), and
  `msm_pinmux_set_mux` copies IN→OUT the first time a pin with OE set
  is muxed to GPIO (`pinctrl-msm.c:231-242`, `ever_gpio`).
  The driver's `function="gpio"` apply (`qc8998tlmm.c:890-893`) does
  neither.
- Impact today: LOW for the console path (uart8 mux is rewritten with
  the same value ABL left; OE/OUT untouched by the pinctrl provider).
  MEDIUM as a design gap for any future hog or `function="gpio"`
  consumer. Fix direction (not applied): preset OUT from IN (or from
  the value being set) before raising OE in `config_pin`, and/or do
  the IN→OUT copy on mux-to-gpio in the pinctrl provider.

`get_pin`/`set_pin` ACTIVE_LOW handling (`qc8998tlmm.c:537-538,553-554`)
is byte-identical in intent to `qcgpio_fdt.c`. Pull flags in
`config` (`GPIO_CONFIG_PULL_UP/DOWN`, `ofw_gpio.h`) are ignored —
parity with qcgpio.

## 5. Interrupts — PASS with F3/F6/F8 notes

- **Type mapping** (`qc8998tlmm.c:617-631,651-671`): DT cell
  1=rise, 2=fall, 3=both, 4=level-high, 8=level-low. These are exactly
  Linux `IRQ_TYPE_*` values (`EDGE_BOTH = EDGE_FALLING|EDGE_RISING`
  = 3, `LEVEL_HIGH`=4, `LEVEL_LOW`=8; `linux/irq.h:79-83`), and the
  same convention `qcgpio_fdt.c:313-329` uses.
- **Detection width 2** (`qc8998tlmm.c:218-222`): mask `0x3<<2`,
  0=level, 1=rise, 2=fall, 3=both = Linux width-2 branch
  (`pinctrl-msm.c:1113-1134`) including polarity=1 for both-edges
  (`pinctrl-msm.c:1125-1127`). The driver follows Linux here;
  `qcgpio_fdt.c` case 3 leaves polarity clear. Header comment
  `qc8998tlmm.c:589-591` states this accurately.
- **Target = 3 (KPSS/APPS)** (`qc8998tlmm.c:224-225,650`): value and
  bit position match `.intr_target_kpss_val=3`, `.intr_target_bit=5`
  (`pinctrl-msm8998.c:46-47`), mask `GENMASK(2,0)` default
  (`pinctrl-msm.c:1045,1099-1102`; 8998 sets no target width).
  Semantic note: numeric 3 is KPSS here, "RPM" in `qcgpio_fdt.c:40`
  for its SoCs — driver header `qc8998tlmm.c:61-65` says this correctly.
  **F3:** the claim "msm8998 has no separate intr_target_reg"
  (`qc8998tlmm.c:114-116`) needs care — the 8998 PINGROUP macro indeed
  never sets `.intr_target_reg` (fetched lines 38–51), so it defaults
  to 0 and literal Linux `msm_readl_intr_target`/`msm_writel_intr_target`
  (`pinctrl-msm.c:85-101,1099-1102`) target regs+0x0. Writing the
  target field inside `intr_cfg` (offset +8), as this driver and
  `qcgpio_fdt.c:331` do, matches the hardware layout used by other
  SoCs (e.g. msm8916 sets `intr_target_reg = 0x8 + 0x1000*id`) and is
  almost certainly the intended behaviour — but it is a deviation
  from the literal 8998 Linux code path, and the header should say so
  instead of presenting it as a straight port. Functionally LOW.
- **Establish sequencing** (`qc8998tlmm.c:647-674`): ENABLE+DETECT+
  POLARITY+TARGET cleared, TARGET|RAW set, detect/polarity programmed,
  cfg written once, stale status acked, then ENABLE set. Stronger
  than both references: Linux `set_type` leaves ENABLE alone and acks
  only if RAW was previously off (`pinctrl-msm.c:1107-1167`);
  `qcgpio_fdt.c:333` sets ENABLE in the same write with no ack at all.
  Unsupported types return NULL **before** the handler struct is
  overwritten or hardware touched (`qc8998tlmm.c:617-631,633-643`) —
  strictly better than qcgpio's default-fallthrough (`qcgpio_fdt.c:325-333`).
- **Mask/unmask RAW** (`qc8998tlmm.c:702-717,689-700`): ENABLE always
  toggled; RAW cleared on mask for level types only, set on unmask —
  exactly Linux `msm_gpio_irq_mask/unmask` (`pinctrl-msm.c:844-921`)
  and its documented edge re-latch hazard. `ih_level` is tracked
  (`qc8998tlmm.c:247,638`); gpio-controller path forces both-edges
  (`qc8998tlmm.c:578`) so RAW correctly stays on there.
- **Summary handler ack order** (`qc8998tlmm.c:751-755`): status read,
  ack (write 0 — correct, 8998 `intr_ack_high` defaults 0,
  `pinctrl-msm.c:103-109`), then consumer call. Matches Linux
  `msm_gpio_irq_ack` (`pinctrl-msm.c:1004-1019`) invoked by the IRQ
  core before the handler; `qcgpio_fdt.c:406-410` acks *after* the
  call and can erase an edge arriving during the handler. Driver is
  right, comment `qc8998tlmm.c:730-735` accurate. Residual inherent
  race (edge landing between status read and ack write) exists in
  Linux too — INFO only.
- **Suspend/resume** (`qc8998tlmm.c:480-501`): saves cfg, clears
  ENABLE for **non-wakeup** pins — the opposite polarity to
  `qcgpio_fdt.c:192` (clears wakeup pins). Driver logic reads as the
  intended semantics; qcgpio's looks inverted. But see F6: no NULL
  guard on `sc_pin_ih` in activate, and no `cpu_suspended` skip in
  the handler (qcgpio `qcgpio_fdt.c:395-400`). Unreachable in TAIMEN
  today (no `option SUSPEND` in `kernel/TAIMEN`; GENERIC has it).

## 6. Attach quiesce — PASS (side effects bounded)

`qc8998tlmm_intr_quiesce` (`qc8998tlmm.c:381-391`, called at
`qc8998tlmm.c:431` before summary establish at `:439-441` and before
gpio/pinctrl registration):

- Touches **only** intr_cfg ENABLE (RMW clear) and intr_status
  (write 0) for pins 0–149. `ctl_reg`/`io_reg` (mux/pull/drive/OE/OUT)
  are never written — ABL console pin state (gpio4/5) is preserved
  bit-for-bit. This is the key safety property and it holds.
- RAW_STATUS_EN and target/detect bits are preserved by the RMW;
  a still-latched level can re-latch status while ENABLE=0 but cannot
  assert the summary line, and establish acks it (`qc8998tlmm.c:673`).
- Side effect to be aware of: any firmware-configured TLMM pin
  interrupt (including wakeup-capable pins) is disabled at attach and
  only returns when an OpenBSD consumer establishes it. Correct for
  a kernel taking ownership; noted because quiesce is unconditional
  over all 150 pins, including F10 reserved ranges.
- Failure handling is better than qcgpio's: missing/failed summary
  IRQ leaves GPIO+pinctrl registered, ic unregistered
  (`qc8998tlmm.c:451-460`), per-pin gpio interrupts fail cleanly with
  a log (`qc8998tlmm.c:607-611`). `qcgpio_fdt.c` aborts attach
  entirely (`goto unmap`) in that case. Early returns before mapping
  (`qc8998tlmm.c:408-423`) touch no hardware. `fa_reg[0]` access is
  guarded by `fa_nreg >= 1`.

## 7. Early-1 ordering — mechanism PASS, necessity PARTIAL (F2)

Evidence from OpenBSD simplebus passes
(`arch/arm64/dev/simplebus.c:142-146` loops `sc_early` 2→1→0;
`:154-157` submatch requires `cf_loc[0] == sc_early`; mainbus does the
same over root children, `mainbus.c:153`). TLMM, GICv3 and both
UARTDM units are all children of `/soc` (`c10-effective-dtb.md:147,155,177-178`),
so inside `/soc`'s simplebus attach:

- **`qc8998tlmm* at fdt? early 1`** ⇒ TLMM attaches in pass 1, before
  every pass-0 `/soc` consumer regardless of sibling order. That is a
  real guarantee for (a) `pinctrl_byname("default")` at
  `qcuartdm.c:329` attach, and (b) DT interrupt consumers calling
  `fdt_intr_establish` against TLMM's `interrupt_controller`
  (framework returns NULL if the ic is not yet registered,
  `arm64/intr.c:386-390,607`). It does **not** help the early console:
  `consinit`/`qcuartdm_init_cons` bypass providers entirely (assumes
  firmware pins/clock; cf. `docs/msm8998-clock-dependencies.md:153`).
- **Necessity on taimen specifically: not proven.** In pass 0 the
  order is DT sibling order. Runtime phandles (tlmm `0x90` <
  serial@0c1b0000 `0x266`, `c10-effective-dtb.md:147,178`) suggest
  TLMM precedes the console UART in the merged DTB, so pass-0 attach
  would likely register the provider first anyway. `early 1` converts
  that likelihood into a guarantee — worth having, but it is
  sufficiency, not demonstrated necessity.
- **F2 hazard:** GICv3 (`agintc* ... early 1`, `kernel/TAIMEN:92`)
  is in the *same* pass. Passes order by pass number, never within a
  pass — sibling DT order decides. If TLMM precedes GIC within
  pass 1, `fdt_intr_establish_idx` at `qc8998tlmm.c:440` returns NULL
  (parent ic not registered, `arm64/intr.c:386-390`), and by design
  (`qc8998tlmm.c:451-460`) the ic is then **never** registered and
  never retried — interrupts silently dead for the boot, GPIO/pinctrl
  unaffected. Evidence is conflicting and the runtime sibling order
  is unverified: downstream Android `msm8998.dtsi` lists `tlmm`
  (~line 1080) before `interrupt-controller@17a00000` (~line 2688),
  while runtime-DTB phandles suggest the opposite encounter order
  (intc `0x1` at `c10-effective-dtb.md:155` vs tlmm `0x90`). The
  integration step must extract the merged-DTB child order under
  `/soc`. Options if TLMM comes first: attach TLMM at pass 0 (GIC
  `early 1` then guarantees parent-first, and pinctrl ordering falls
  back to sibling order), or add deferred ic registration/retry.

Current state: neither TAIMEN config includes the driver yet
(`kernel/TAIMEN:118-122` notes qcgpio trimmed, no tlmm line), so F2
is an integration-time decision, not a live bug.

## 8. Invalid-FDT-entry safety — mostly PASS

Entry-point audit (`qc8998tlmm.c`):

- `match`: single compatible `"qcom,msm8998-pinctrl"` (`:399`) —
  matches Linux `msm8998_pinctrl_of_match` exactly, cannot steal
  qcgpio's nodes. PASS.
- `attach`: `fa_nreg<1`, window `< MIN_REG`, map failure all return
  before any MMIO (`:408-423`). PASS.
- `config/get/set_pin`: pin range enforced via `ctl_off`
  (`:350-351,513,532,550`) before any multiply; `cells[1]` flags read
  assumes `#gpio-cells=2` (taimen true; API gives no length — same
  assumption as qcgpio, framework-level). PASS for well-formed DT.
- `intr_establish_pin`: forces type 3, never reads `cells[1]`; a
  wrapping uint32 pin becomes negative `int` and is rejected
  (`:577-579,612`). PASS.
- `intr_establish` (ic path): pin/type validated before HW and before
  handler struct is touched (`:607-631`); assumes `#interrupt-cells=2`
  (framework guarantees `ncells >= ic_cells` in `arm64/intr.c:424`,
  but a bogus `#interrupt-cells=1` would misread the next cell as
  type — most values then hit the unsupported-type reject). PASS
  for well-formed DT.
- `parse_pin` (`:764-783`): per-digit range check bounds `val`
  (<150 before each multiply, so no overflow on arbitrarily long
  digit strings); rejects no-digits, trailing junk, `>=150`, and
  non-`gpio` names (`sdc2_clk` etc.). Leading zeros accepted
  (harmless). PASS — modulo F4's buffer-termination assumption.
- Pinconf: bad drive-strength (odd/out-of-range/short prop → 0)
  rejected before HW (`:825-833`); unsupported function rejected
  before HW (`:816-821`); per-group two-pass validate-then-apply
  (`:862-905`). PASS within a group; F5 covers cross-group and
  malformed bias props (`len==0` exact match at `:837-849` — a
  bias prop erroneously carrying a cell value falls through to the
  next bias check).
- `pinctrl` callback: `node==0` → -1 (`:917-919`); returns -1 unless
  something was applied (`:931`); framework ignores that return
  (`ofw_pinctrl.c:94`). PASS (framework limitation noted §3).
- `enable/disable/barrier`: invalid pin → no-op; barrier NULL-checks
  the summary ih (`:725-726`) where qcgpio dereferences blindly.
  PASS. `disestablish(NULL)` would crash — framework contract,
  same as qcgpio. INFO.
- `activate` (F6) and `pins` buffer (F4) are the two genuine
  robustness gaps; both need malformed input / failed attach to
  reach, hence LOW.

## 9. Unverified / out of scope

- No hardware run, no QEMU TLMM model exercise: every "PASS" above is
  static register-level verification. Driver has never been compiled
  into a TAIMEN kernel (not in config yet) — build integration
  (`files.fdt`, GENERIC/TAIMEN lines) is the lead's step per
  `qc8998tlmm.c:165-171`.
- Merged-runtime-DTB `/soc` child order (TLMM vs GICv3 vs serial) —
  needed to close F2. (`c10-effective-dtb.md` §5 gives phandles, not
  sibling order.)
- `gpio-reserved-ranges` presence in merged DT (F10).
- Whether ABL leaves intr_cfg target bits at KPSS=3 already — driver
  sets them explicitly at establish, so this does not affect outcome.
- `pull_no_keeper`/wakeirq-map (`msm8998_mpm_map`) not implemented —
  v0 scope, documented; wakeup interrupts via PDC are out of scope.
