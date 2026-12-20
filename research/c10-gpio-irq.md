# C.10 — GPIO + interrupt audit: `kernel/qc8998tlmm.c` (READ-ONLY)

Scope: current driver incl. agent02 IRQ support (`qc8998tlmm_intr*`,
`:242-760`), pin numbering vs taimen DT gpio references (UART 4/5,
BT 45–48), TLMM window arithmetic, `intr_cfg` bits, SPI 208 routing,
handler ack order / level re-fire, suspend/resume, `#gpio-cells=<2>`
flags, attach-quiesce safety. Cross-checked against Linux
`pinctrl-msm8998.c` + `pinctrl-msm.c` (torvalds/linux master, fetched
2026-12-20 via kernel.org plain mirror), upstream `msm8998.dtsi`,
stock taimen base DTB + DTBO idx12 decompiles (host `/tmp/opencode/`,
facts only — no blobs in repo), and OpenBSD 8.0 `qcgpio_fdt.c` /
`ofw_gpio.h` / `agintc.c` (local src tree).

Status notes: driver not yet wired into `kernel/TAIMEN{,RD}` (no
`qc8998tlmm*` config line; header `:165-171` makes this lead/VM work),
so all IRQ behaviour is **unverified on hardware**. ABL runtime DTB
values (patched `/interrupts`, GIC enable state at handoff) are
**[UNKNOWN]** — shipped-DTB values below.

**Bottom line:** pin/window/`intr_cfg`/SPI-208 programming is correct
against Linux. No Critical/High findings for the console/boot scope.
Medium findings are forward-looking or consumer-contract risks
(level re-fire, missing suspend guard, BT pinmux gap, double-establish).

## 1. Pin numbering vs DT references — PASS

- Driver uses absolute `cells[0]` = 0..149 directly (`:507-560`,
  `:594-677`), matching Linux `ngpios = 150`
  (`pinctrl-msm8998.c:1514`), DT `<&tlmm pin flags>` (e.g. DTBO NFC
  `interrupts = <0x5c 4>`, interrupt-parent `&tlmm` → pin 92; touch
  pin `0x7d` = 125), and the `"gpio<N>"` pinctrl string form
  (`qc8998tlmm_parse_pin` `:762-783` = Linux `PINGROUP` `"gpio"#id`).
  No bank/offset translation exists on 8998 — correct to have none.
- **Console UART pins 4/5:** stock `uart_console_active` =
  `pins = "gpio4","gpio5"`, `function = "blsp_uart8_a"`,
  `drive-strength = <2>`, `bias-disable` (base DTB pinctrl node).
  Also `blsp2_uart2_active` = gpio4–7 `blsp_uart8_a` (same block,
  downstream naming). Linux `PINGROUP(4..7, WEST, blsp_spi8,
  blsp_uart8_a, …)` ⇒ `blsp_uart8_a` is func index **2** (gpio=0,
  f1=1, f2=2) — driver `TLMM_FUNC_BLSP_UART8_A 2` (`:240`), range
  check 4–7 (`:873-879`), drv `2/2−1 = 0`, pull-disable 0: exact
  match, idempotent against ABL state. ✓
- **BT pins 45–48:** these are *pinctrl string* refs, not
  `<&tlmm 45 …>` gpio refs. Stock `blsp1_uart3_*` states:
  gpio45 TX, gpio46 RX, gpio47 CTS, gpio48 RFR, all
  `function = "blsp_uart3_a"`, drive 2, bias-disable (active) —
  the BLSP1 UART3 HS node (`uart@c171000`, DTBO-enables it;
  `pinctrl-0` = sleep states, `pinctrl-1` = active states per
  `pinctrl-names = "sleep","default"`). Upstream `msm8998.dtsi`
  `blsp1_uart3_on` groups the same 45–48 as `blsp_uart3_a`.
  Linux `PINGROUP(45..48, EAST, blsp_spi3, blsp_uart3_a, …)` ⇒
  mux index **2** on EAST pins. Pin *numbering* in the driver is
  right (45–48 → EAST, §2), but the pinctrl provider **rejects**
  `blsp_uart3_a` — see finding F3.
- Pins 150–153 (`sdc2_clk/cmd/data`, `ufs_reset` shared-register
  groups, `pinctrl-msm8998.c:1490-1492`) excluded by `ngpios=150`:
  correct for GPIO/IRQ; `ufs_reset` is a future UFS blocker, noted
  in driver header `:77-81`. Stock/upstream DT carries no
  `gpio-reserved-ranges` on this node (upstream mainline taimen
  DTS adds `<0 4>,<81 4>` board-level only) — driver ignoring
  reserved ranges matches the ABL runtime DT it will actually see.

## 2. TLMM window bases + arithmetic — PASS (1 Low arithmetic bug)

Table `qc8998tlmm_windows` (`:308-329`, 16 ranges) diffed
programmatically against all 150 Linux `PINGROUP(id, WINDOW, …)`
entries: **150/150 match, no gaps/overlaps**. Bases
WEST `0x100000` / NORTH `0x500000` / EAST `0x900000` (`:189-191`)
= Linux `#define`s (`pinctrl-msm8998.c:12-14`); per-pin
ctl `+0x0000`, io `+0x0004`, intr_cfg `+0x0008`, intr_status
`+0x000c`, stride `0x1000` (`:194-197`) = PINGROUP macro
(`:30-33`). Spot absolutes (DT base `0x03400000`): gpio4 ctl
`0x104000` (abs `0x3504000`), gpio45 ctl `0x92d000`, gpio92 ctl
`0x95c000`, gpio125 ctl `0x97d000`. The `0`-sentinel in
`qc8998tlmm_ctl_off/intr_cfg_off` (`:344-372`) is unambiguous
here because every valid offset is ≥ `0x100000`; bounds checks
(`off+8 > size`) exactly cover io_reg (`ctl+4`) and intr_status
(`cfg+4`). ✓

- **F1 [Low] `QCTLMM8998_MIN_REG` arithmetic cites the wrong pin.**
  `:231-236` claims the bound is "EAST pin 149", but pin 149 is
  WEST (`0x19500c`); the true highest touched register is EAST
  pin 126 (`0x97e00c`, end `0x97e010`). Driver requires
  `0x995010` — over by `0x17000`, i.e. safe-direction (attach
  refuses only a hypothetical window in `0x97e010..0x995010`;
  stock `reg = <0x3400000 0xc00000>` passes either way). Fix the
  comment/constant when next touched; no functional risk on taimen.

## 3. `intr_cfg` bits — PASS

Driver defines (`:213-226`) vs Linux PINGROUP macro
(`pinctrl-msm8998.c:44-51`): enable `[0]`, polarity `[1]`,
detection `[3:2]` width 2, raw-status-en `[4]`, target `[7:5]`,
status `[0]` — all exact. `intr_establish` (`:645-674`) vs Linux
`msm_gpio_irq_set_type` width-2 table (`pinctrl-msm.c:1131-1152`):

| DT type | detect | polarity | driver | Linux |
|---|---|---|---|---|
| 1 edge-rising | 1 | 1 | ✓ `:653-654` | ✓ |
| 2 edge-falling | 2 | 1 | ✓ `:657-658` | ✓ |
| 3 edge-both | 3 | 1 | ✓ `:661-662` | ✓ (qcgpio clears pol here — driver correctly follows 8998 Linux) |
| 4 level-high | 0 | 1 | ✓ `:664-666` | ✓ |
| 8 level-low | 0 | 0 | ✓ `:668-670` | ✓ |

- Target: `TLMM_INTR_CFG_TARGET_KPSS (3<<5)` = Linux
  `intr_target_kpss_val = 3` at bit 5; 8998 has no separate
  `intr_target_reg`, and intr-target-via-SCM is confirmed
  ipq8064-only (`pinctrl-msm.c:1619-1621`), so direct MMIO with no
  SCM call is right. The "3 = RPM" naming in `qcgpio_fdt.c` is a
  different SoC's label; driver comment (`:61-65,116-118`) is
  accurate for 8998 (KPSS/APPS), backed by the Linux macro name.
- Sequence: clear ENABLE in the config write, ack stale status,
  then set ENABLE (`:647-674`). Equivalent-or-better than Linux
  (set-type under `IRQCHIP_SET_TYPE_MASKED`, ack-if-changed
  `:1185-1187`) and safer than qcgpio (which never clears ENABLE
  first nor acks). Unsupported types/bad pins return NULL before
  `ih` or hardware is touched (`:607-631`) — qcgpio clobbers
  `ih_func` first and programs ENABLE anyway; driver is better.
- RAW_EN policy matches Linux mask/unmask (`pinctrl-msm.c:835-920`):
  set at establish/unmask (`:650`, `:699`), cleared on disable
  **only for level** pins (`:715-716`) — correctly avoiding the
  documented edge spurious-latch on RAW toggle.

## 4. SPI 208 routing — PASS

- Stock DT: `interrupts = <0x00 0xd0 0x00>` on `pinctrl@03400000`
  (cell0 SPI, cell1 `0xd0` = 208, cell2 0). Upstream:
  `<GIC_SPI 208 IRQ_TYPE_LEVEL_HIGH>`. OpenBSD `agintc` maps
  `cell[2] & 3 == 0` → `IST_LEVEL_HIGH` for both encodings
  (cell2 0 and 4 alike), irq = 208 + SPI_BASE. Driver establishes
  DT index 0 via `fdt_intr_establish_idx(..., 0, IPL_BIO, ...)`
  (`:439-441`) — trusts DT rather than hard-coding 208: correct.
  `#interrupt-cells = <2>` matches `cells = {pin, type}`.
- Assumption to verify on HW: ABL runtime DT leaves this node
  untouched and GIC SPI 208 as level-high (both shipped sources
  agree; runtime patch **[UNKNOWN]**). If cell2 ever arrived as
  edge (1), the §5 re-entry argument would weaken (edge pending
  bit would still re-pend — survivable, not fatal).

## 5. Handler ack order + level re-fire — ack PASS, level Medium

`qc8998tlmm_intr` (`:737-760`): read status → write 0 ack →
call consumer. This matches Linux genirq (`irq_ack` =
`msm_ack_intr_status`, write 0 since `intr_ack_high` unset on
8998, `pinctrl-msm.c:118-124`, precedes the handler) and fixes
qcgpio's ack-after-call edge loss: an edge during the consumer
re-latches (RAW on) and, ENABLE still on + level summary, GIC
re-enters for a second pass. ✓ for edges.

- **F2 [Medium] Level pins: no mask-around-handler ⇒ duplicate
  call + storm risk.** Ack-before-call with RAW_EN still on
  re-latches status instantly while the line is asserted (Linux
  `pinctrl-msm.c:853-874` documents exactly this). Driver never
  masks the pin during `ih->ih_func` (`:754`). Consequences for
  type 4/8 consumers (e.g. DTBO NFC pin 92 level-high): (a) after
  the consumer deasserts the source, the re-latched status bit
  still asserts the summary, so a **second, spurious invocation**
  occurs (consumer re-reads device, finds nothing — benign for
  poll-style handlers, double-count for latch-count handlers);
  (b) if the consumer does not clear the condition, level
  re-entry loops at `IPL_BIO` indefinitely. Linux avoids both via
  `handle_level_irq` masking (mask clears ENABLE+RAW for level)
  around the handler. Fix direction: in the summary handler,
  mask pin (ENABLE+RAW for level) before the call and unmask
  after, or document "level consumers must clear source in
  handler" as a hard contract. Today: latent (no level consumer
  wired yet), hence Medium not High.
- Handler walks only `ih_func != NULL` pins (`:747`): unregistered
  pins are never read/acked. Safe post-quiesce (§8) since their
  ENABLE is off; a hypothetical stuck summary would spin
  returning 0 (spurious) — theoretical only.
- **F4 [Medium-Low] Double-establish clobber.** No ownership
  check (`:633-643`): a second establish on a live pin silently
  replaces func/arg in the shared `ih` struct; the first
  consumer's pointer now routes to the second consumer, and its
  later disable would mask the new owner's pin. Inherited from
  qcgpio; Linux `gpiochip_lock_as_irq` prevents it. Framework
  usually guarantees single ownership — guard anyway.
- No lock around `intr_cfg` RMWs vs handler acks (`:647-674`,
  `:688-717`); Linux uses `raw_spinlock`. Inherited pattern,
  low practical risk (establish/disable conventionally at
  raised IPL). [Low]
- O(150) MMIO walk per summary vs Linux enabled-bitmap
  (`pinctrl-msm.c:1364-1390`): perf only. [Low]

## 6. Suspend/resume — pattern OK, one Medium latent gap

`qc8998tlmm_fdt_activate` (`:474-504`) mirrors qcgpio: save
`intr_cfg` for registered pins, clear ENABLE unless wakeup,
restore verbatim on resume. Wakeup path: `IPL_WAKEUP` ⇒
`intr_set_wakeup(summary)` (`:640-643`) — correct 8998 analogue
(no `wakeup-parent`/PDC direct-connect in stock or upstream DT;
Linux falls back to summary wake likewise). Gaps vs Linux
(`IRQCHIP_MASK_ON_SUSPEND` + `pinctrl_force_sleep/default`,
`:1444,1584-1599` — driver implements no pin-state suspend, only
IRQ cfg):

- **F5 [Medium, latent] No `cpu_suspended` guard in the handler.**
  qcgpio skips non-wakeup pins while suspended
  (`#ifdef SUSPEND`, leaves status latched). This driver has no
  such check (`grep cpu_suspended` = ∅): if the summary fires in
  suspend (a wakeup pin), all registered pins with latched
  status get their consumers called while suspended. Latent
  because `kernel/TAIMEN` currently includes neither `SUSPEND`
  option nor this driver; becomes real under a GENERIC-derived
  config (arm64 GENERIC defines `SUSPEND`). Fix before enabling
  suspend configs.
- Resume restores cfg with **no status ack** (`:498`): edges
  latched while ENABLE was off (RAW stays on — suspend does not
  apply the level-only RAW clear that `intr_disable` does,
  `:488-489` vs `:715-716`) fire stale on resume; asserted
  levels re-fire immediately. For edges this matches Linux
  masked-latch semantics (arguably intended); for levels it is
  the F2 storm arriving at resume. [Low-Medium]
- Double-suspend without resume overwrites saved cfg with the
  ENABLE-cleared value; wakeup flag never cleared on
  disestablish (harmless over-enable: summary wake with all
  pins disabled cannot wake). [Low]

## 7. `#gpio-cells = <2>` flags handling — PASS by OpenBSD contract

- `get/set_pin` invert on `cells[1] & GPIO_ACTIVE_LOW` (`:537,553`):
  OpenBSD bit0 `(1<<0)` (`ofw_gpio.h:22`) — identical to qcgpio.
  Note stock DT vendor props carry Linux/vendor high-bit flags
  (touch `irq-gpio = <&tlmm 0x7d 0x2008>`, panel error-detect
  `0x2001`): bit0 happens to be set ("active-low") in `0x2001`
  but clear in `0x2008`. Future consumers must translate vendor
  flag semantics themselves; the driver correctly implements the
  OpenBSD convention only. `config_pin` ignoring flags is
  correct for direction, but also ignores
  `GPIO_CONFIG_PULL_UP/DOWN` — inherited qcgpio limit, pull is
  pinctrl's job here. [Info]
- `intr_establish_pin` (gpio path, `:570-580`) ignores flags and
  forces both-edges — exact qcgpio precedent. Contract:
  consumers get *both* physical edges regardless of
  ACTIVE_LOW and must sample the level in-handler (`gpio_get`
  applies the flag). Edge-counting consumers that assume
  "IRQ = asserted" will double-fire on active-low lines.
  [Medium-Low, document for consumer authors]
- `interrupt_controller` path (`:594-631`) takes raw DT type
  1/2/3/4/8 — exact. Clean rejection (NULL, no HW touch) of
  type 0 and vendor `0x2008` (stock touch child
  `interrupts = <0x7d 0x2008>`): a future touch driver must use
  the gpio-irq path above, not `fdt_intr_establish` on that
  node. Fail-safe behaviour is the right default. [Info]
- `cells[1]` read unconditionally in get/set: framework
  guarantees 2 cells (`gc_cells` from `#gpio-cells`); same as
  qcgpio. [Info]

## 8. Attach quiesce safety — PASS (firmware *pin* states NOT erased)

`qc8998tlmm_intr_quiesce` (`:380-391`) runs after mapping, before
parent establish and before gc/ic/pinctrl registration
(`:431,439-462`): for all 150 pins, clear intr_cfg ENABLE and
write 0 to intr_status. Assessment vs the task question:

- **Erased:** only interrupt forwarding (ENABLE bit) + latched
  status snapshot. Detection/polarity/RAW/target bits are left
  as firmware set them, but inert while ENABLE=0 and fully
  overwritten-fields at establish (`:648-650`).
- **Preserved (by design, and required):** `ctl_reg`
  mux/pull/drive/OE and `io_reg` out-bit are never touched at
  attach. Firmware functional pin states survive — this is what
  keeps the ABL-muxed console pins 4/5 (and any ABL-set BT
  45–48 / panel outputs) glitch-free and alive across TLMM
  attach. "Quiesce" therefore does **not** mean pin reset; the
  header comment (`:126-129`) states this accurately.
- Level+RAW firmware pins re-latch status right after the ack,
  but summary is gated by ENABLE, so no storm; establish re-acks
  before enabling (`:673-674`) anyway. Stronger than Linux,
  which does no equivalent all-pins quiesce (handler walks only
  the enabled bitmap). ✓
- Residual window: between `bus_space_map` and quiesce the
  summary IRQ is not yet established by this driver; safety
  assumes GIC SPI 208 is masked at ABL→kernel handoff
  **[HW unverified]**. Attach failure modes are clean: short
  window (F1) or no DT interrupt ⇒ GPIO/pinctrl still attach,
  per-pin IRQ yields NULL+log (`:439-471`) instead of qcuartdm-style
  attach death — appropriate for QEMU-virt DTs, but consumers
  must handle NULL (contract noted `:121-126`).

## 9. Pinctrl-provider gaps touching IRQ/pins

- **F3 [Medium for BT] `blsp_uart3_a` (pins 45–48, mux 2)
  unsupported** (`:814-821` rejects): a BT UART driver calling
  `pinctrl_byname("default")` on the HS or DM UART3 node gets
  −1. Partial-apply nuance: the sibling `config{}` subnode
  (drive/bias, no function) *is* applied by the per-child loop
  (`:921-924`) even though `mux{}` was rejected, so pull/drive
  land while mux stays at firmware state — benign if ABL set
  uart3 mux, broken if it left gpio/sleep mux (state at handoff
  **[UNKNOWN]**). Trivial follow-up: accept `blsp_uart3_a` ⇒
  mux 2 restricted to 45–48, mirroring the uart8_a pattern.
  No impact on console today.
- `bias-no-pull` (stock sleep configs for 46–48) unrecognised:
  pull silently left unchanged (drive still applied). [Low]
- Mux changes do not mask established IRQs on mux-away /
  ack on mux-back, and lack Linux's first-gpio-mux OE glitch
  preload (`pinctrl-msm.c:158-236,208-236`): future
  sleep↔active pinmuxing with a live IRQ (touch) can fire
  spuriously. [Low-Medium, future]
- `input-enable` ignored — deliberate, documented (`:157-159`);
  Linux's historical OE-clearing quirk not replicated. [Info]

## Severity summary

| ID | Sev | Finding | Where |
|---|---|---|---|
| F1 | Low | `MIN_REG` cites EAST pin 149 (actually WEST); bound over by `0x17000`, safe-direction | `qc8998tlmm.c:231-236` |
| F2 | Medium | Level re-fire: RAW left on during consumer ⇒ duplicate call after deassert; storm if source not cleared in handler | `:737-760` (cf. Linux `pinctrl-msm.c:853-874`) |
| F3 | Medium (BT) | `blsp_uart3_a` pins 45–48 mux rejected by pinctrl provider; config-only partial apply | `:814-821,921-924` |
| F4 | Medium-Low | Double-establish silently clobbers live `ih` (no ownership guard) | `:633-643` |
| F5 | Medium (latent) | No `cpu_suspended` guard in handler (qcgpio has one); bites only with `SUSPEND` config + wakeup pin | `:737-760` |
| — | Low | Resume w/o ack (stale edge/level fire); suspend skips level RAW-clear; no RMW lock; O(150) walk; `bias-no-pull` ignored; wakeup flag never cleared; mux-away IRQ masking absent | `:474-504,688-717,791-932` |
| — | Info | Both-edges gpio-IRQ ignores ACTIVE_LOW (consumer must sample); vendor flag cells (`0x2008`) consumer-translated; type `0x2008` cleanly rejected; driver not yet in `TAIMEN` config; HW unverified | `:570-580`, kernel/TAIMEN |

Verified correct (no action): 150-pin window table and all
register offsets; UART gpio4/5 `blsp_uart8_a` mux-2/drive/pull;
pin numbering for gpio + interrupt refs; full `intr_cfg` bit
fields incl. target=3/KPSS, both-edges polarity, RAW policy;
SPI 208 level-high routing via DT index 0; ack-before-call for
edges; attach quiesce ordering and firmware-state preservation;
`#gpio-cells=2` ACTIVE_LOW handling per OpenBSD convention.
