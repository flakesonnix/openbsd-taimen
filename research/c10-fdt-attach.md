# C.10 (A7): OpenBSD FDT attachment audit — qc8998gcc / qc8998tlmm / qcuartdm

Read-only audit. No code edited. Baseline: branch `c9-qualcomm-drivers`
@c40cf0d (`kernel/qc8998gcc.c` 588L, `kernel/qc8998tlmm.c` 932L — byte-identical
to main HEAD, `kernel/qcuartdm.c` 1296L tty wedge, `patches/0001`–`0005`)
verified against pristine OpenBSD 8.0 (`sys.tar.gz` SHA256
`964b1aed…aaf`, as cited in patch 0001; e.g. `sys/dev/ofw/ofw_clock.c`
SHA256 `837d2955…`). Stock-DT facts: `research/taimen-dtb.md` §§2,5–7b and the
decompiled factory base DTB. On main HEAD, `qc8998gcc.c` and the tty wedge do
not exist yet (only TLMM + UARTDM v0 + patch 0001) — this audit covers the
C.9 branch state the task names.

Method: full reads of the three drivers and patches 0001–0005; 8.0 framework
sources read in-tree (`dev/ofw/ofw_clock.{c,h}`, `ofw_gpio.c`, `ofw_pinctrl.c`,
`fdt.c`, `arch/arm64/dev/{mainbus,simplebus}.c`, `arch/arm64/arm64/{machdep,intr}.c`,
`dev/fdt/qcgpio_fdt.c` as reference); patches replayed (`git apply -p1`, in
order) on a pristine 8.0 mini-tree in /tmp and driver bodies byte-compared
with `kernel/*.c`.

## Verdict summary

| # | Severity | Finding |
|---|----------|---------|
| F1 | **HIGH** | Patches 0002/0003 carry **no build wiring** (no `files.fdt` device/attach/file, no `conf/files` device line, no GENERIC line for `qc8998gcc`/`qc8998tlmm`). Only 0001 (qcuartdm) is fully wired. Replay-verified. |
| F2 | MEDIUM (latent) | Hashed downstream clock IDs reach providers raw; `qc8998gcc_xlate()` covers only 4 of ~344 hashed cells. Latent only because qcuartdm never calls `clock_enable()` yet. |
| F3 | MEDIUM (latent) | No clock/pinctrl preregistration (unlike interrupts): consumer-before-provider is a silent no-op. TAIMEN `early 1` fixes it; plain GENERIC ordering would race (serial precedes gcc/tlmm in DT order). |
| F4 | MEDIUM (latent) | `status="disabled"` divergence: bus gating blocks attach for all three subsystems, but `fdt_find_cons()` (early console) ignores status — split-brain console on a base-only DT. |
| F5 | LOW–MED | TLMM-as-interrupt-controller failure is masked by the preregistered placeholder IC when the summary IRQ is absent (consumer gets a live-looking ih that never fires). |
| F6 | LOW | `fa_nintr >= 1` guards (TLMM, UARTDM) ignore `interrupts-extended`-only nodes. Stock DT unaffected. |
| F7 | LOW | XO seed lookup is dead on stock DT (no `clocks` prop on GCC node, no `xo_board`); 19.2 MHz constant always used (value correct). |
| F8 | LOW | `phandle == 0` silently drops clock/GPIO provider registration (upstream framework); stock phandles present. |
| F9 | LOW | Stale comments/preambles (0002/0003 patch headers, TAIMEN headers, qcuartdm attach comment) — several now false, see §7. |
| F10 | INFO | `pinctrl_byname()` return value cannot detect provider failure (framework swallows it). |
| F11 | INFO | Upstream 8.0 gpio-hog loop passes entry base, not `&cells[1]`; no hogs on stock TLMM, unaffected. |
| F12 | INFO | TLMM suspend polarity inverted vs upstream `qcgpio_fdt.c`; repo semantics look intentional, untested on HW. |

Everything else checked (cells semantics, idx semantics, simplebus descent,
early passes, stdout resolution, matches vs stock compatibles) is **correct**
— itemised PASS list at the end.

## 1. ofw_clock registration — does it pass `cells[0]` raw? Yes.

OpenBSD 8.0 `sys/dev/ofw/ofw_clock.c`:

- `clock_register()` (32–41): reads `#clock-cells` (default 0) and `phandle`
  (default 0) from `cd_node`; **if `phandle == 0` it returns without
  registering and without logging** (F8). `cd_cells` is stored but never used
  for dispatch.
- Dispatch (`clock_get_frequency_cells` 43–56, `…_set_frequency` 77–92,
  `…_set_parent` 94–109, `clock_enable_cells` 111–124): looks up by
  `cells[0]` (the phandle), then calls the provider with **`&cells[1]`** —
  i.e. the provider sees the clock-specifier cells **verbatim, no
  translation, hashing, or remapping of any kind**. For `#clock-cells = <1>`
  the provider's `cells[0]` is exactly the DT clock-ID cell.
- List walking (`clock_next_clock`, 126–138) re-reads `#clock-cells` from the
  provider node by phandle and steps `cells + ncells + 1`; `clock_enable_all`
  (idx −1, `ofw_clock.h:46–50`) enables every entry.
- Fallbacks when no provider matches: frequency → `fixed-clock` /
  `fixed-factor-clock` node check by phandle, else 0 (58–74); enable → silent
  no-op (122–123); set_parent → −1. `reset_register()` is the same shape
  (341–365); qc8998gcc never calls it, so GCC resets are no-ops (documented
  in-driver, and stock UART nodes have no `resets` prop anyway).

Against this, `qc8998gcc` (c9 `kernel/qc8998gcc.c`):

- `clock_register()` called once at attach end (458–463) with
  get/set-frequency + enable, `cd_set_parent = NULL`. ✔
- attach rejects `#clock-cells != 1` (424–428) — stricter than the framework
  and exactly what `clock_next_clock` stepping assumes. Stock GCC node has
  `#clock-cells = <1>`, `phandle = <0x3e>`, `#reset-cells = <1>`,
  `compatible = "qcom,gcc-8998-v2"`, no `clocks` prop (base DTB
  `qcom,gcc@100000`). Match accepts both `qcom,gcc-msm8998` and
  `qcom,gcc-8998-v2` (408–409) ✔ — stock spelling only the latter.
- **`qc8998gcc_xlate()` (294–304) is applied consistently** in all three
  callbacks (`get` 470, `set` 487, `enable` 519): `0x1e1965a3→69`,
  `0x8f283c1d→54`, `0xc3298bd7→53`, `0x8caa5b4f→37`; everything else passes
  through. So the framework's raw pass-through is compensated *inside the
  provider* for exactly the console pair (core→**69** `0x29004`, iface→54
  vote `0x52004` BIT15) and the BLSP1-UART3/HS pair. **F2:** stock has ~344
  hashed clock cells; e.g. `serial@0c170000` core `0xf8a61c96` is not
  translated → `id >= 190` → get=0, set=EINVAL, enable=no-op. Upstream-style
  DTs (plain 0..189) work by pass-through. This is safe-but-silent: a future
  consumer of any other UART/QUP clock gets no clock and no error. Currently
  unreachable on the console path because qcuartdm never calls
  `clock_enable()` (see §6/F3).
- XO seed (450): `clock_get_frequency(node, "xo")` → `OF_getindex` −1 on the
  stock node (no `clock-names`) → always the 19.2 MHz constant (451–452).
  The header's "xo_board fixed-clock on Android DTs" does not exist in the
  stock taimen DT (no `xo_board`/`fixed-clock` node). Value is proven
  correct; comment is wrong (F7).

## 2. GPIO / pinctrl registration

OpenBSD 8.0 `sys/dev/ofw/ofw_gpio.c`: `gpio_controller_register()` (30–41)
reads `#gpio-cells` (default 2) + `phandle`; `phandle == 0` → silent
no-register (same F8 shape). All dispatchers (`config/get/set/intr_establish`,
86–165) pass **`&cells[1]`**, stepping by `gc_cells + 1` (targeted walker
134–145). So a provider sees `{pin, flags}` for `#gpio-cells = <2>`.

`qc8998tlmm` attach (c9 = main, `kernel/qc8998tlmm.c:443–462`): sets
`gc_node/gc_cookie` + all four callbacks, `gpio_controller_register()`, then
conditionally `fdt_intr_register()`, then `pinctrl_register()` last. Stock
TLMM node: `phandle = <0x90>`, `#gpio-cells = <2>`, `#interrupt-cells = <2>`,
`gpio-controller`, `interrupt-controller`, no `status` (base DTB
`pinctrl@03400000`). Callbacks read `cells[0]`=pin, `cells[1]`=flags
(510, 527–528, 546–547) ✔, mirroring upstream `qcgpio_fdt.c:213–279`
(including the forced both-edges `icells[1] = 3` pin path, tlmm 570–580 ≈
qcgpio 268–279).

Pinctrl (`ofw_pinctrl.c`): `pinctrl_register(node, cb, cookie)` (37–42)
registers **every descendant carrying a `phandle`** (recursive
`pinctrl_register_child`, 44–61) — not the node itself. `pinctrl_byphandle`
calls `cb(phandle, cookie)`; `pinctrl_byname` resolves via `pinctrl-names`
index → `pinctrl-<id>` phandle array (99–109). TLMM's callback
(tlmm 911–932) therefore receives *state-node* phandles (e.g.
`uart_console_active` 0x331), resolves with `OF_getnodebyphandle`, walks
`mux{}`/`config{}` children ✔ — matches the framework model exactly,
including rounded/nested states (`wcd9xxx_intr/wcd_intr_default` registers as
its own phandle; harmless).

Caveats:

- **F10:** `pinctrl_byid` (93–96) ignores per-phandle results and returns 0
  whenever the `pinctrl-<id>` prop exists — `pinctrl_byname()` success says
  nothing about whether any provider attached or applied anything.
  qcuartdm ignores the return (c9 qcuartdm:1180) so behaviour is
  "best-effort, keep ABL state" ✔, but no caller can detect failure.
- **F11 (upstream, not our driver):** the gpio-hog loop in
  `gpio_controller_register` (ofw_gpio.c 74–80) passes the array entry base
  (phandle cell) to `gc_config_pin` and steps by `gc_cells` instead of
  `gc_cells + 1`, unlike every other dispatch site. Stock TLMM has no
  `gpio-hog` children (children are pin-state groups), so unaffected today;
  a future DTBO hog would configure pin = phandle (0x90 = 144 < 150 →
  silently wrong pin).

## 3. Interrupt establish / idx semantics

OpenBSD 8.0 arm64 `sys/arch/arm64/arm64/intr.c`:

- `arm_intr_establish_fdt_idx(node, idx, …)` (364–444; macro for
  `fdt_intr_establish_idx`, `fdt.h:46`): **`idx` is a specifier index, not a
  cell index.** It prefers `interrupts-extended` (374–378), steps by the
  parent controller's `ic_cells` per specifier (430–431; phandle cell
  consumed first in extended mode, 402–422), and dispatches
  `ic_establish(cookie, cell, …)` with `cell` pointing at the specifier
  cells *after* any phandle (424–426). Non-extended mode finds the parent via
  `interrupt-parent` inheritance (`arm_intr_get_parent`, 383–392).
- `fdt_intr_register()` (313–338) reads `#interrupt-cells`/`phandle`,
  head-inserts, and **replays preregistered enhances**.
- **Preregistration:** `arm_intr_init_fdt()` (301–308, called first thing in
  `mainbus_attach`, mainbus.c:106) walks the whole tree and installs a
  placeholder IC for every node with an `interrupt-controller` prop
  (281–299). An establish before the real driver registers lands on the
  placeholder and is replayed when the real IC head-inserts. This is why
  interrupt ordering is forgiving (§4) and why F5 exists.

Driver uses:

- TLMM summary: `fdt_intr_establish_idx(faa->fa_node, 0, IPL_BIO, …)`
  (tlmm 439–441). Stock specifier `<0x00 0xd0 0x00>` = SPI 208, 3 cells;
  GIC `arm,gic-v3` `#interrupt-cells = <3>` (phandle 0x1, inherited via root
  `interrupt-parent`); idx 0 ✔. Upstream `qcgpio_fdt` uses the idx-0 wrapper
  `fdt_intr_establish` (qcgpio_fdt.c:142) — equivalent.
  **F6:** guarded by `fa_nintr >= 1` (439). `fa_nintr` is the raw *cell*
  count of the plain `interrupts` prop as filled by mainbus/simplebus
  (mainbus.c:258–264, simplebus.c:243–249) — an `interrupts-extended`-only
  node would have `fa_nintr == 0` and skip an establish that would have
  succeeded. Stock TLMM uses `interrupts` ✔.
- TLMM as IC: registered **only if** the summary establish succeeded
  (451–460); callback signature `(cookie, int *cells, …)` matches the
  framework's `uint32_t*` dispatch; `cells[0]`=pin, `cells[1]`=type
  (601–602) ✔. **F5:** when the summary IRQ is absent the real IC is
  deliberately not registered, but the placeholder IC (TLMM node *does*
  carry `interrupt-controller`) still matches later consumers — they receive
  a non-NULL prereg ih and interrupts silently never fire, whereas the GPIO
  path correctly returns NULL (607–611). On stock taimen this is dead code
  (real GIC registers first, §4); on a no-IRQ synthetic DT it turns a loud
  failure into a silent one.
- UARTDM: `fdt_intr_establish_idx(faa->fa_node, 0, IPL_TTY, …)` (c9
  qcuartdm 1249–1250), same `fa_nintr` guard (1245) with polled-TX fallback
  ✔. Stock `<0x00 0x72 0x00>` (SPI 114) ✔. (QEMU virt PL011 is a different
  node/driver; qcuartdm simply never matches there.)

One intentional divergence from 8.0 reference: upstream `qcgpio_fdt_attach`
**fails attach** (unmap + return) when its summary IRQ cannot be established
(qcgpio_fdt.c:142–147) and registers nothing; qc8998tlmm instead keeps
GPIO/pinctrl alive and degrades only interrupts (header 121–129). Correct
for this port's QEMU-virt fixture; on stock DT both behaviours coincide.

## 4. simplebus descent + early-pass ordering (levels 2/1/0)

Evidence chain in 8.0:

- `mainbus_attach` (mainbus.c:152–157): `for (sc_early = 2; sc_early >= 0;
  sc_early--)` over **root children only**. `mainbus_match_status`
  (296–310) requires `OF_is_enabled` **and** `cf_loc[0] == sc_early` —
  `cf_loc[0]` is the config `early N` location (default 0).
- `/soc` is a root child, `compatible = "simple-bus"`, `#address-cells/
  #size-cells = <1>`, identity `ranges` (stock base DTB). GENERIC has
  `simplebus* at fdt?` plain → level 0, so `/soc` attaches during mainbus
  pass 0. `simplebus_attach` (simplebus.c:141–145) then runs its **own**
  2→1→0 passes over `/soc` children, gated by the identical
  `simplebus_submatch` test (148–157). Consequences:
  - a `/soc` child's `early 1` is honoured *within* the simplebus instance,
    after all root-level early-2/1 devices — providers-before-consumers
    works for `/soc`-local pairs regardless of DT order;
  - within one pass, DT child order decides. Stock `/soc` order puts
    `interrupt-controller@17a00000` (GIC) well before `serial@0c1b0000`,
    `qcom,gcc@100000`, `pinctrl@03400000` (last of the three). So in pass 1
    the real GIC registers before TLMM's summary establish ✔ (prereg replay
    would cover a reversal anyway — interrupts are the only preregistered
    subsystem).
- `simplebus_attach_node` (191–195): requires a `compatible` prop and
  `OF_is_enabled`; offers **direct children only** via `config_found_sm` —
  an unmatched child (e.g. `/soc/ssusb@a800000` pre-0004) prunes its whole
  subtree. All three of our nodes are direct `/soc` children ✔.
- Dedup: `sc_early_nodes[64]` on both buses (`simplebusvar.h`,
  mainbus.c:52–57); overflow just stops recording (TAIMEN has ~10 `early`
  devices — fine).

Our configs: TAIMEN/TAIMENRD have `qc8998gcc* … early 1`,
`qc8998tlmm* … early 1`, `qcuartdm* …` plain (TAIMEN:122–124,
TAIMENRD:139–141) — providers in simplebus pass 1, UARTDM consumer in pass 0
✔. GENERIC (via patches) has only `qcuartdm* at fdt?` plain from 0001 and
*nothing* for gcc/tlmm (F1); the dropped 0002/0003 preamble hunks proposed
plain `at fdt?` for both — under plain ordering the UARTDM attach
(`pinctrl_byname`, c9 qcuartdm:1180) would run **before** TLMM registers
(stock DT order, above) and silently keep ABL pin state (F3). Early console
is unaffected either way: `consinit` runs before autoconf and bypasses
providers by design (§6).

## 5. `status="disabled"` handling, per subsystem

Framework (`OF_is_enabled`, `dev/ofw/fdt.c:1136–1148`): `status =
"disabled"` **or `"reserved"`** → disabled; absent/anything else → enabled.
Enforcement is at the bus, not the driver:

- mainbus: `mainbus_match_status` returns 0 before `ca_match` is even called
  (mainbus.c:303–304). simplebus: early return in `simplebus_attach_node`
  (simplebus.c:194–195).
- None of the three drivers' `match`/`attach` check `OF_is_enabled`
  themselves (gcc 402–410 / attach 412ff; tlmm 393–400; qcuartdm c9
  1140–1146) — identical to upstream `qcgpio_fdt_match` (qcgpio_fdt.c:
  109–116). Standard pattern, no finding by itself; the consequences differ
  per subsystem:

| subsystem | disabled node ⇒ | stock taimen state |
|---|---|---|
| GCC clock | bus never calls attach → `clock_register` never runs → `clock_enable_cells` no-cd no-op, `clock_get_frequency` returns 0 (fixed-clock fallthrough), `set_frequency` −1. Consumers see a dead clock, no error. | status absent (=ok) ✔ attaches |
| TLMM gpio/pinctrl/ic | `gpio_controller_register`/`pinctrl_register`/`fdt_intr_register` never run → gpio get returns 0, config/set no-op (ofw_gpio.c 97–132), `pinctrl_byphandle` −1 (swallowed, F10), DT-interrupt consumers fall to placeholder (F5). | status absent (=ok) ✔ attaches |
| UARTDM | simplebus skips attach → no tty, no `cn_dev` fill, no softintr. **But** `fdt_find_cons` has no status check (§6): early polled console still claims the node. Split-brain: bytes flow, device unit absent. | base DTB: `disabled`; merged (DTBO frag106): `ok`. Runtime merge order vs kernel entry is **[UNKNOWN]** (`research/taimen-dtb.md` §7b). |

**F4** is the UARTDM row. It is a framework property shared by every 8.0
`*_init_cons`, and arguably a feature for the shim flow (console works even
on base-only DT) — but on the C.9 tty-wedge driver the divergence is larger
than on v0: `/dev/console` behaviour (cn_dev at attach, c9 qcuartdm
1222–1229) and DDB-via-softintr silently never come up while printk works.

## 6. `fdt_find_cons` stdout resolution with the stock `serial0` alias

8.0 `sys/arch/arm64/arm64/machdep.c:139–185` (`fdt_find_cons`), walked with
stock values (`stdout-path = "serial0"`, `/aliases/serial0 =
"/soc/serial@0c1b0000"`):

1. Default alias `"serial0"` (142). `/chosen/stdout-path` present, no `:`
   → `stdout_speed` untouched (0); first char ≠ `/` → alias = `"serial0"`,
   path = NULL (160–164).
2. `/aliases` lookup → `"/soc/serial@0c1b0000"` (169–173).
3. `fdt_find_node` + `fdt_is_compatible(node, name)` (176–182): stock
   compatible list is `"qcom,msm-uartdm-v1.4", "qcom,msm-uartdm"` → first
   probe in `qcuartdm_init_cons` (c9:451–452) hits; side effect
   `stdout_node = OF_finddevice(path)`; return value is the internal node
   pointer (used only for NULL check + `fdt_get_reg`) ✔ — re-verified,
   cf. `research/fdt-cons-audit.md`.
4. `fdt_get_reg(node, 0)` (`dev/ofw/fdt.c:712–747`) reads parent (`/soc`,
   1/1 cells) and translates through `ranges` (identity here) → addr
   `0xc1b0000`, size `0x1000` ≥ `QCUARTDM_SPACE` ✔. No status check anywhere
   in this path (F4).
5. `stdout_speed == 0` (stock has no `:115200` suffix) → attach substitutes
   `B115200` (c9:1201) ✔. A shim/ABL rewrite to `serial0:115200` or a full
   path would also parse (colon split 152–159); c9 `boot/shim_main.c`
   actively preserves the `"serial0"` alias form in its DTB copy
   (shim_main.c:388–410).

Probe-order safety (all PASS):

- consinit order after patch 0001: `… qcuart_init_cons();
  qcuartdm_init_cons(); simplefb_init_cons(…)` (machdep.c 207–216 + 0001
  hunk). On mismatch `fdt_find_cons` leaves `stdout_node` untouched, so
  qcuartdm can neither steal another console's node nor be poisoned by an
  earlier probe; on QEMU virt (PL011 stdout) all UARTDM probes fail cleanly
  and PL011 keeps the console ✔.
- Attach-time H1 fallback (c9:1191–1193): only probes when
  `stdout_node == 0`; double-probe (v1.4 then generic) covers
  upstream-style single-string compatibles ✔.
- The one knob with no reset: `stdout_speed` persists across calls, but
  every probe re-parses the same `/chosen` prop, so stale values cannot
  diverge within a boot.

## 7. Patch series 0001–0005 integration

Replay on pristine mini-tree (all five `git apply -p1` clean, in order;
driver bodies byte-match `kernel/*.c` ✔). Per-patch wiring audit:

| patch | files | build wiring present? |
|---|---|---|
| 0001 qcuartdm | machdep.c consinit hook, GENERIC `qcuartdm* at fdt?`, files.fdt `device/attach/file qcuartdm[_fdt]` | ✔ complete (only fully-wired patch) |
| 0002 qcgcc8998 | **only** new `sys/dev/fdt/qc8998gcc.c` | ✘ **none** — see F1 |
| 0003 qctlmm8998 | **only** new `sys/dev/fdt/qc8998tlmm.c` | ✘ **none** — see F1 |
| 0004 qcdwusb-compat | one match hunk in existing `qcdwusb.c` | ✔ not needed: device/attach/file + GENERIC line already in 8.0 (files.fdt:743–745, GENERIC:359, verified). Rationale (simplebus does not recurse into unmatched wrapper, §4) ✔ correct. Caveat: `qcdwusb_attach`'s `clock_enable_all` on stock DT hits hashed GCC IDs → F2 no-ops until xlate grows / providers land; preamble already flags firmware-left-on assumption. |
| 0005 smmu-v2 | match/attach hunks in existing `smmu_fdt.c` | ✔ not needed: `smmu` device + GENERIC line pre-exist (GENERIC:98, verified). Inert in TAIMEN/TAIMENRD (no `smmu* at fdt?` line) — preamble admits this. |

**F1 (HIGH)** detail: after applying 0001–0005 to pristine 8.0, neither
`sys/dev/fdt/files.fdt`, `sys/conf/files`, nor `GENERIC` mentions
`qc8998gcc` or `qc8998tlmm` (grep-verified on the replay tree). Compare
8.0's own pattern for qcgpio: `device qcgpio` in `sys/conf/files:562` +
`attach qcgpio at fdt with qcgpio_fdt` / `file … qcgpio` in files.fdt
(747–749) + `qcgpio* at fdt? early 1` in GENERIC (361). Missing pieces for
our two drivers are exactly: `device qc8998gcc` / `device qc8998tlmm`
(conf/files), `attach qc8998gcc at fdt` (no `with` — cfattach is
`qc8998gcc_ca`, gcc:278) + `file dev/fdt/qc8998gcc.c qc8998gcc`, and
`attach qc8998tlmm at fdt with qc8998tlmm_fdt` + `file
dev/fdt/qc8998tlmm.c qc8998tlmm_fdt` (files.fdt), plus config lines.
Consequences:

- GENERIC build from patches: gcc/tlmm drivers are dead files, never
  compiled — silently absent (their configs don't reference them either).
- TAIMEN/TAIMENRD build (kernel/TAIMEN:122–123 reference both devices):
  config(8) has no definition for `qc8998gcc`/`qc8998tlmm` → config fails.
  (Inferred from config(8) semantics; not run here — no OpenBSD config(8)
  on this host.)
- `tools/vm/build-taimenrd-c9.sh` on the C.9 branch *asserts* the wiring
  exists post-patch (its guest script greps files.fdt for all three device
  names and `sys/conf/files` for qc8998tlmm, ~lines 264–275) — as committed,
  the script fails its own check before `config`. The C.9 commit message's
  "VM-built" therefore reflects a generation tree (cf. the old-name hunks in
  `/tmp/opencode/c9review`'s files.fdt/GENERIC) whose wiring hunks were
  dropped when the drivers were renamed (`qcgcc8998`/`qctlmm8998` →
  `qc8998gcc`/`qc8998tlmm`, digit-ending names rejected by config(8)) and
  the patches regenerated driver-only. `tools/verify_patches.sh` passes
  anyway: it checks apply + byte-match only, not build wiring — a blind
  spot worth closing (grep files.fdt/conf/files/GENERIC after apply).

**F9** doc drift that evidences the drop (all LOW individually):

- 0002 preamble still promises GENERIC/files.fdt hunks (1–2) with the old
  `qcgcc8998` name and describes a 359-line v0 (`kernel/qcgcc8998.c`);
  committed file is `qc8998gcc.c`, 588 lines, stage-2 RCG.
- 0003 preamble describes the 609-line `qctlmm8998` with "GPIO interrupts
  are an explicit ENOTSUP stub; no interrupt-controller"; committed
  `qc8998tlmm.c` (932L) has full GPIO IRQ + registered IC.
- TAIMEN/TAIMENRD headers still say "No GCC clocks / no TLMM driver",
  "qcuartdm is v0 polled only (no tty/IRQ)" (TAIMEN:22–29) — false on C.9.
- qcuartdm attach comment (c9:1171–1178) "no MSM8998 TLMM driver yet" —
  false; the `pinctrl_byname` below it is live when TLMM is `early 1`.
- tlmm header integration note (165–171) predates the `early 1` decision
  and the rename (`qc8998tlmm_fdt.c` basename; patch installs
  `qc8998tlmm.c` with tag `qc8998tlmm_fdt` — harmless, config keys on tag).

**F12:** tlmm `activate` suspend (474–504) clears `ENABLE` for
*non*-wakeup pins; upstream qcgpio (192–195) clears *wakeup* pins. The repo
semantics (wakeup pins stay live) read as intended, but it is a silent
divergence from the 8.0 reference with no HW test behind it.

## PASS checklist (verified correct)

- ofw_clock: provider registered via `clock_register` after `#clock-cells`
  validation; callbacks receive specifier cells raw and xlate hashed IDs
  consistently (get/set/enable); `clock_enable_all` semantics match
  `clock_do_enable_idx(-1)` iteration; dummy-ID policy bounds-safe
  (`>= NUM_CLKS` → 0/EINVAL/no-op, no OOB).
- GPIO: `gpio_controller_register` with stock `#gpio-cells=<2>`/`phandle`;
  `{pin,flags}` cell order matches all framework dispatch sites; hog-free
  stock node avoids the upstream hog-loop quirk (F11).
- Pinctrl: registration model (descendant phandles) and callback walk
  (state → mux/config children, flat-state fallback) match
  `ofw_pinctrl.c`; console state `uart_console_active` (gpio4/5,
  `blsp_uart8_a`, drive-strength 2, bias-disable) is within the supported
  v0 subset.
- Interrupts: idx = specifier index at both establish sites; TLMM IC cells
  `{pin,type}` match `#interrupt-cells=<2>`; gc pin path forces both-edges
  exactly like upstream; prereg replay covers GIC-before-TLMM ordering
  races.
- Bus descent: all three nodes are direct `/soc` children with compatible
  strings the drivers match (`qcom,gcc-8998-v2`, `qcom,msm8998-pinctrl`,
  `qcom,msm-uartdm-v1.4`+generic); `/soc` simple-bus 1/1 + identity ranges
  make `simplebus_bs_map` and early-console `fdt_get_reg` agree on
  addresses.
- Early ordering in TAIMEN/TAIMENRD: gcc+tlmm `early 1` (simplebus pass 1)
  strictly precede plain qcuartdm (pass 0) ✔ F3-mitigated *in those
  configs*.
- stdout: stock `serial0` alias walk, double-probe, H1 attach fallback,
  `stdout_node` (int handle) vs node-pointer return discipline, and
  speed-default handling all correct; QEMU virt (no matching nodes)
  skips every MSM8998 driver cleanly and PL011 console is unclaimed.
- Patches 0001, 0004, 0005 wiring/match changes are correct and minimal;
  all five patches apply sequentially to pristine 8.0 and embedded driver
  bodies byte-match `kernel/*.c`.

## Recommended fixes (severity order, for the lead — not applied here)

1. **F1:** regenerate 0002/0003 with the dropped hunks under the new names:
   `device qc8998gcc`/`device qc8998tlmm` in `sys/conf/files`;
   attach/file lines in `sys/dev/fdt/files.fdt`; `qc8998gcc* at fdt?` and
   `qc8998tlmm* at fdt?` (plain — matching TAIMEN's `early 1` is a config
   choice, but say so) in GENERIC. Extend `verify_patches.sh` to grep the
   patched tree for device/attach/config wiring.
2. **F2/F3:** before wiring `clock_enable_all()` into qcuartdm attach,
   extend `qc8998gcc_xlate()` (or fail loudly on untranslated IDs ≥190 in
   `cd_enable` via a printf) and keep gcc+tlmm `early 1` in every config
   that enables clocks/pinctrl consumers; treat plain-ordering as broken.
3. **F4:** decide intended behaviour for a disabled console node — either
   accept split-brain (document) or gate `qcuartdm_init_cons` on
   `OF_is_enabled(stdout_node)` after a successful probe.
4. **F5/F6:** when summary IRQ is absent, consider unregistering/replacing
   the placeholder IC or documenting that DT-interrupt consumers will
   silently preregister; drop the `fa_nintr` guard in favour of calling
   `fdt_intr_establish_idx` unconditionally (it returns NULL cleanly).
5. **F7–F9, F12:** fix the stale comments listed; re-check TLMM suspend
   polarity against upstream intent before HW suspend tests.
