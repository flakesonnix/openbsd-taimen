# C.9 independent review — `kernel/qc8998tlmm.c` (TLMM)

Date: 2026-12-20. Task 39/50. READ-ONLY review; this file is the only
artifact written. No Pixel/flash/contact, no kernel edits.

File under review: `kernel/qc8998tlmm.c`, 609 lines,
sha256 `ac28f4d5c82106202d227f606a7688eaeb6005ad56d0728a40f9bde8298ca945`
(untracked-new; rename of the `qctlmm8998.c` reviewed in
`research/c9-review.md` — logic compared independently below, not
carried over on trust).

References used (all read directly):

- Linux `drivers/pinctrl/qcom/pinctrl-msm8998.c` +
  `drivers/pinctrl/qcom/pinctrl-msm.c` (torvalds/linux master fetches in
  `/tmp/opencode/`; PINGROUP macro :16-52, specials :1489-1492,
  `msm8998_pinctrl` soc_data :1508-1520, of_match :1524-1527).
- Linux `drivers/pinctrl/pinconf-generic.c` master (dt_params table).
- OpenBSD 8.0 `sys/dev/ofw/ofw_pinctrl.{c,h}`, `ofw_gpio.{c,h}`,
  `dev/fdt/qcgpio_fdt.c`, `dev/ofw/fdt.c`, `arch/arm64/dev/mainbus.c`,
  `arch/arm64/arm64/intr.c` (release sources in `/tmp/opencode_a1/src`).
- Taimen shipped DT facts: `research/c9-hw-data.md` §2/§4/§5 and grep
  counts over its `/tmp/opencode/c9-hw/base.dts` extraction.
- Consumer: `kernel/qcuartdm.c:1180` (`pinctrl_byname(node,"default")`,
  return ignored); configs `kernel/TAIMEN:123`, `kernel/TAIMENRD:140`.

Method: full read of the driver; script-parse of all 150 Linux
`PINGROUP(id, WINDOW, ...)` entries compressed and `==`-compared to
`qc8998tlmm_windows[]`; func-list extraction for pins 0,4-7,45,48;
encodings re-derived from `pinctrl-msm.c` (`msm_pinctrl_set_mux`,
`msm_config_reg`, `msm_config_group_set`, `msm_gpio_direction_*`);
host syntax compile:
`gcc -fsyntax-only -nostdinc -D_KERNEL -ffreestanding -fno-builtin
-I<8.0 sys> -I<machine=arm64/include> kernel/qc8998tlmm.c` → rc=0
(only kernel-header `__bounded__` attr notes from host gcc; no
driver warnings). Not a tree build.

## Verdict

**No HIGH findings.** The v0 console path (`uart_console_active`:
gpio4/gpio5, `blsp_uart8_a`, drive-strength 2, bias-disable) is fully
covered by supported encodings, the 150-pin window table and all
field encodings are exact vs Linux, and unsupported features fail
safe (rejected before writes, ABL state preserved). Two MEDIUM
integration/semantics gaps (silent partial pinconf; `early 1`
requirement unstated) should be closed before non-console consumers
use this provider. GPIO interrupts are a safe stub today.

## Findings by severity

### Medium

- **M1 — Unhandled pinconf props are silently ignored (partial
  apply), contradicting the header's fail-stop claim.**
  `kernel/qc8998tlmm.c:130-136` claims anything unsupported is
  "logged and rejected with -1 before that group touches hardware".
  True for function/pin/drive-strength (:481-513, pass-1 :539-557),
  but the pinconf parser (:501-527) recognises only
  `drive-strength` + `bias-disable/pull-down/pull-up/bus-hold`;
  everything else falls through with no log, and if any recognised
  field is present the group writes those fields, sets
  `*applied=1` (:581) and returns 0 (:608). Concrete taimen-DTB
  instances (base.dts counts): `output-high` (26) / `output-low`
  (11) in TLMM config nodes (e.g. gpio67/68, gpio64-66 states) —
  Linux maps these via `PIN_CONFIG_LEVEL` to the io out-bit + OE
  (`pinctrl-msm.c:313-317` `msm_config_reg`, `:473-486`
  `msm_config_group_set`); here the pin gets mux/pull/drive but is
  never driven. `bias-no-pull` (2: `blsp1_uart3_rxcts_sleep`,
  `blsp1_uart3_rfr_sleep` configs, base.dts:11760/11792) — Android
  spelling of no-pull; absent from the driver (0 hits) and from
  Linux master's generic table, so it must be treated as
  `bias-disable` (pull 0) for taimen DT; currently the previous
  pull survives. `drive_strength` (underscore, 6 in base.dts) —
  likewise ignored. Only `input-enable` is a deliberate, documented
  ignore (:527, :136-138; correct — see Verified). Consumer-visible
  effect today: nil for the console state (only supported props,
  `research/c9-hw-data.md:143-162`); any future sleep/output state
  silently half-applies. Fix direction: implement
  `output-high/low` (io bit + OE) and `bias-no-pull`→NONE
  (+ `drive_strength` alias), or log+reject unknown pinconf props
  like unknown functions.

- **M2 — `early 1` config requirement is load-bearing but unstated;
  plain config line loses attach-order race on taimen DT.**
  The driver's own integration instructions (`kernel/qc8998tlmm.c:144-150`)
  and `patches/0003-qctlmm8998.patch:69` add a plain
  `qc8998tlmm* at fdt?`. OpenBSD mainbus attaches in `sc_early`
  passes 2→1→0 (`arch/arm64/dev/mainbus.c:152-157`, match on
  `cf_loc[0]==sc_early` :306ff): plain (loc 0) devices attach in
  pass 0 in DT child order. In taimen `/soc`, `serial@0c1b0000`
  (base.dts:2017) precedes `pinctrl@03400000` (:10059), so with a
  plain line `qcuartdm`'s attach-time `pinctrl_byname(...,"default")`
  (`kernel/qcuartdm.c:1180`) runs before `pinctrl_register()`
  (`kernel/qc8998tlmm.c:356`) — provider silently never invoked,
  console works only via ABL state (compounded by L1: the
  framework hides this). The repo configs already do it right
  (`kernel/TAIMEN:123`, `kernel/TAIMENRD:140`:
  `qc8998tlmm* at fdt? early 1` → pass 1, before plain qcuartdm),
  matching qcgpio's GENERIC priority. Fix: state `early 1` in the
  header instructions and in the GENERIC hunk of 0003.

### Low

- **L1 — Pinctrl callback return contract misdescribed; -1 returns
  are dead via `pinctrl_byname/byid`.**
  Header `kernel/qc8998tlmm.c:138-141` ("the framework returns -1
  and the consumer keeps ABL state" when no provider attached).
  OpenBSD 8.0 `dev/ofw/ofw_pinctrl.c:79-109`: `pinctrl_byid()`
  discards every `pinctrl_byphandle()` result (`:93-94`) and
  returns 0 whenever the `pinctrl-N` prop exists (`:96`), whether
  or not a provider is registered or the callback returned -1;
  `pinctrl_byname()` returns -1 only for missing name/prop
  (`:87-89,104-106`). So the driver's `-1` paths (:608, plus
  group rejects :485,497,508,535) are observable only by direct
  `pinctrl_byphandle()` callers (none relevant on arm64 in 8.0);
  behaviour is still fail-safe (consumer keeps ABL state), and
  `qcuartdm` ignores the result anyway. Fix the comment
  (cf. `research/c9-review.md` L3, which understated this: even
  the no-provider case returns 0).

- **L2 — GPIO `config` pull bits silently ignored; header overclaim.**
  `kernel/qc8998tlmm.c:362-376` implements direction only
  (`config & GPIO_CONFIG_OUTPUT` → OE), ignoring
  `GPIO_CONFIG_PULL_UP/DOWN` (`dev/ofw/ofw_gpio.h:49-50`) with no
  log. The header claim ":89-96 following every in-tree FDT gpio
  driver" is false for bcm2835 (`dev/fdt/bcm2835_gpio.c:244-250`
  honours pull bits); qcgpio/plgpio/imxgpio are direction-only and
  are the correct model for this HW family, so behaviour is fine —
  wording and the silent drop are the issue.

- **L3 — Output-glitch window + unlocked RMW (inherited qcgpio pattern).**
  `qc8998tlmm_config_pin` sets OE (:372-373) before any
  `set_pin` writes the io OUT bit (:411-414), so a pin changing
  input→output briefly drives the stale OUT latch. Linux avoids
  this twice: `msm_gpio_direction_output` writes io before OE
  (`pinctrl-msm.c:576-600`), and `msm_pinctrl_set_mux` copies
  IN→OUT on first mux-to-gpio with OE set (`pinctrl-msm.c:215-231`);
  the provider's mux=gpio write (:567-570) has no such sync.
  All ctl/io RMWs (:247-254 macros) are also unlocked vs Linux's
  `raw_spin_lock_irqsave` per write (`pinctrl-msm.c:209,484,539`).
  Upstream `qcgpio_fdt.c` has identical shape (`:75-78,269-320,473-510`),
  and v0 use is attach-time/serialized, so Low — note for v1
  runtime sleep-state switching.

- **L4 — Interrupt stub: safe today, two caveats.**
  Core is PASS: `qc8998tlmm_intr_establish_pin` (:423-437) touches
  no registers, returns NULL (framework failure path,
  `dev/ofw/ofw_gpio.c:159-165`); no `interrupt_controller` is
  registered and the DT summary IRQ (SPI 208,
  `research/c9-hw-data.md:87-92`) is never established (:351-355),
  so neither genuine nor spurious TLMM IRQs can occur. The sole
  in-tree arm64 consumer pattern handles NULL correctly
  (`dev/fdt/gpiokeys.c:184-195`: NULL → polled sensor fallback).
  Caveats: (a) unconditional `printf` per attempt (:434-436) can
  spam on retry loops, and reads `cells[0]` (:435) trusting the
  framework's ≥1-cell contract; (b) a consumer that calls
  `gpio_controller_intr_disestablish(NULL)` would crash —
  `dev/ofw/ofw_gpio.c:168-171` forwards unchecked to
  `arm_intr_disestablish_fdt`, which dereferences the handle
  (`arch/arm64/arm64/intr.c:559-566`). No in-tree caller does this;
  document "never disestablish a NULL ih" alongside the stub.

- **L5 — Malformed-DT robustness nits (group parser).**
  `kernel/qc8998tlmm.c:540,561` walks the pins stringlist with
  `strlen(p)+1` bounded only by the malloc'd `len` — a final
  unterminated string over-reads (same idiom as upstream
  `qcgpio_fdt_pinctrl_config`). Bias props are recognised only
  when completely empty (`OF_getproplen(... )==0`, :514-526):
  a valued form (e.g. ohms `<2200>`) is silently missed, and
  multiple bias props first-match-wins instead of erroring.
  Mixed flat+child state (pins on both levels) skips the flat
  level once any child applied (:603). All require malformed or
  non-taimen DT; taimen props are all empty/valid.

- **L6 — Install-name drift + copyright placeholder.**
  Header :145-148 instructs installing as
  `sys/dev/fdt/qc8998tlmm_fdt.c`, but `patches/0003-qctlmm8998.patch`
  installs `dev/fdt/qc8998tlmm.c` (tag `qc8998tlmm_fdt`) — pick one
  form at apply time (mismatch fails the build loudly). Copyright
  `TODO <TODO@openbsd.org>` (:2) must be resolved before upstream.
  (Same items as `research/c9-review.md` L5/L6, reconfirmed on the
  renamed file.)

## Verified accurate

- **150-pin window table — exact.** Script-parse of fetched Linux
  `pinctrl-msm8998.c`: 150 `PINGROUP` entries, IDs contiguous
  0..149; contiguous compression = EAST 0-3, WEST 4-7, EAST 8-34,
  NORTH 35-37, WEST 38-39, EAST 40-48, NORTH 49-52, WEST 53-84,
  EAST 85-96, WEST 97-104, NORTH 105-113, WEST 114-116,
  EAST 117-126, WEST 127-129, NORTH 130-131, WEST 132-149 —
  byte-for-byte the 16 ranges at `kernel/qc8998tlmm.c:265-280`,
  full coverage, no overlap/gap. Bases 0x100000/0x500000/0x900000
  (:167-169) = Linux `WEST/NORTH/EAST` (:12-14); stride 0x1000 and
  ctl/io/intr_cfg/intr_status offsets +0/+4/+8/+0xc (:170-175) =
  PINGROUP macro fields. `pin_base()` fallthrough-return-0 (:293)
  is unreachable for pin<150 given full coverage, and `ctl_off()`
  bounds-checks pin<150 and `off+0x8<=reg_size` (:302-307, covers
  io at +4) before any access.
- **ngpios / specials / compatible — exact.** `QCTLMM8998_NGPIOS=150`
  (:204) = soc_data `.ngpios=150` (Linux :1514), correctly not
  DT-derived (header :67-74; taimen reg is 0xc00000,
  `research/c9-hw-data.md:86`); attach window check (:210-211,
  :330-333) requires ≥0x995008 (EAST pin149 io end), taimen passes.
  Pins 150-153 deferred (:76-80): SDC2_CLK/CMD/DATA 0x999000
  pull 14/11/9 drv 6/3/0 and UFS_RESET 0x19d000 pull3/drv0/in0/out1
  match Linux :1489-1492 exactly; they are rejected cleanly by
  `qc8998tlmm_parse_pin` (≥150, :451) in group pass-1 before any
  write (taimen `ufs_reset`/`sdc2_*` states exist in DT and hit
  exactly this path, base.dts:12287-12371). Match is single-value
  `qcom,msm8998-pinctrl` (:317) = Linux of_match (:1525) and
  taimen DT (`c9-hw-data.md:85`); qcgpio compatibles cannot bind.
- **Mux/pull/drive encodings — exact.** Field bits pull0/mux2/
  drv6/oe9/in0/out1 (:177-189) = PINGROUP macro. Mux mask
  `0xf<<2` (:183): `GENMASK(mux_bit+order_base_2(10)-1, mux_bit)`
  (`pinctrl-msm.c:185`) with order_base_2(10)=4 → bits [5:2].
  `gpio`=index 0 (:214) = macro `funcs[0]=msm_mux_gpio`.
  `blsp_uart8_a`=index 2, pins 4-7 only (:215,:550-556): script
  extraction shows PINGROUP(4..7) funcs
  `[blsp_spi8, blsp_uart8_a, ...]` so f2→index 2 for all four
  pins — exact, and a superset of taimen's gpio4/5 console subset.
  Pull 0/1/2/3 none/down/keeper/up (:178-182) =
  `MSM_NO_PULL/PULL_DOWN/KEEPER/PULL_UP` (`pinctrl-msm.c:326-330`
  via `msm_config_reg` :296-304); 8998 soc_data sets neither
  `pull_no_keeper` nor `i2c_pull_bit` (grep: absent), so
  bus-hold=keeper(2)/pull-up=3 (:520-525) is the right mapping.
  Drive: even 2..16 → `(mA/2-1)<<6` (:505,:577) inverts
  `msm_regval_to_drive=(val+1)*2` (`pinctrl-msm.c:333-336`) and
  matches Linux validation (`msm_config_group_set` drive case).
  Empty-prop bias detection `OF_getproplen==0` (:514-526) is the
  correct 8.0 idiom (present-empty=0, absent<0;
  `dev/ofw/fdt.c:940-963`, `OF_getpropbool` :1044-1051).
- **Interrupt defines (unused) — exact.** enable0/polarity1/
  detection[3:2]width2/raw4/target[7:5]kpss=3/status0 (:195-201)
  = PINGROUP macro (`intr_target_kpss_val=3`); header warning
  (:58-64) that qcgpio's "RPM" naming for value 3 must not be
  copied blindly is warranted. Nothing programs them in v0.
- **Pinctrl provider contract — conforms.** Signature
  `int (uint32_t, void*)` (:245,:588-589) =
  `dev/ofw/ofw_pinctrl.h:21`; `pinctrl_register(faa->fa_node,...)`
  (:356) recurses registering every descendant phandle
  (`ofw_pinctrl.c:38-61`), so nested states (e.g.
  `blsp1_uart3/*_active`, `c9-hw-data.md:175-187`) are covered.
  Callback resolves the state phandle (:594), walks mux{}/config{}
  children (:598-601) plus flat-state fallback (:603-606) —
  covers both taimen style and upstream single-node style.
  Per-group atomicity: function/drive validated before any write,
  pins pre-validated in pass 1 (:539-557) before pass-2 RMWs
  (:560-582), so a rejected group touches nothing (pair-level
  mux-then-config partial is possible and documented :133-136).
  Parse pin overflow-safe (early ≥150 exit bounds accumulator,
  :449-455); function buffer force-NUL'd (:487) against
  `OF_getprop` truncation semantics (`fdt.c:990-991`).
- **GPIO semantics — conform.** Direction-only config
  (OE set/clear, :372-375) matches Linux
  `msm_gpio_direction_input/output` OE handling
  (`pinctrl-msm.c:556-600`) and OpenBSD qcgpio/plgpio model;
  `get_pin` reads io IN bit, `set_pin` writes io OUT bit, both
  with `GPIO_ACTIVE_LOW` inversion (:390-414) identical to
  `qcgpio_fdt.c:284-320`. Driver correctly does not touch mux in
  GPIO paths (header :89-96), and 2-cell assumption matches
  taimen `#gpio-cells=<2>` (`c9-hw-data.md:90`).
- **input-enable quirk correctly not replicated.**
  Linux `PIN_CONFIG_INPUT_ENABLE` maps to OE with arg forced 0
  (`pinctrl-msm.c:313-317,496-525`) — both spellings clear OE;
  driver ignores the prop entirely (:527,:136-138). For taimen
  (39 `input-enable` in TLMM configs, incl. UART RX pins) the
  ignore is the safe/correct choice.
- **Interrupt stub core — safe.** See L4: NULL return, no
  register programming, no interrupt-controller registration, no
  summary-IRQ establish; in-tree consumer NULL-checks and falls
  back to polling (`gpiokeys.c:184-195`).

## Checks run

- Script window-table compare (above): MATCH, 16/16 ranges.
- Func-index extraction pins 0,4-7,45,48 from Linux PINGROUPs.
- Taimen DT prop census on `base.dts` (bias-*, output-*,
  drive_strength, input-enable counts; `uart_console_active`
  props; /soc child order serial :2017 < pinctrl :10059).
- 8.0 framework reads: ofw_pinctrl.c (109 lines), ofw_gpio.{c,h},
  mainbus early passes, arm64 intr disestablish.
- Host syntax compile rc=0 (above). No tree build, no QEMU, no HW.

## Bottom line for lead

Safe to land as v0 for the console-UART bring-up once M2's
`early 1` is in the applied GENERIC hunk (repo TAIMEN configs
already correct). Before any consumer beyond qcuartdm relies on
this provider: close M1 (output-*/bias-no-pull) and fix the two
header misstatements (L1 return contract, L2 "every driver").
GPIO interrupts remain a documented stub (L4 caveats noted).
