# C.13 — DWC3 clock dependency audit (qc8998gcc dummy gaps)

Scope: every GCC clock the MSM8998 DWC3 core + QUSB2 PHY need, verified
against upstream Linux, vs. what `kernel/qc8998gcc.c` actually enables
today. Read-only audit; implementation table in §4–§5 is ready to code.
Companions: `research/usb-host-plan.md` §2.1/§4 (shim shape),
`research/c12-dwc3-registers.md` §11 (glue sequence).

Sources fetched 2026-12-20 (Linux master, git.kernel.org + GitHub copies
byte-identical): `drivers/clk/qcom/gcc-msm8998.c` (3,388 lines),
`include/dt-bindings/clock/qcom,gcc-msm8998.h` (316),
`drivers/usb/dwc3/dwc3-qcom.c` (861), `drivers/phy/qualcomm/phy-qcom-qusb2.c`
(1,150), `arch/arm64/boot/dts/qcom/msm8998.dtsi` (usb nodes :2179–2262).
Stock DT cells re-extracted this task from the local factory base DTB
(`/tmp/opencode/c9-hw/base.dts`, retained from C.9; nothing committed).

> **Verdict:** 7 HS-path branch clocks are needed; **all 7 are dummy
> no-ops in `qc8998gcc.c` today** (upstream IDs fall through to the
> silent dummy at `qc8998gcc.c:599-600`; stock hashed IDs ≥190 are
> rejected even earlier at `:523-524`). All 7 are plain
> `enable_reg == halt_reg`, BIT(0) branches — the minimal fix is 7 rows
> in the existing `qc8998gcc_branches[]` table (`:185-197`) plus ROOT_EN
> handling for the two RCG sources, mirroring the existing UART code.
> Rates still need `set_frequency` (currently EINVAL for USB IDs,
> `:494-495`) and a caller for `assigned-clock-rates` (none today).

## 1. Every clock needed (upstream shape)

Consumers split three ways: the **glue/wrapper node** owns the DWC3 core
clocks (`dwc3-qcom.c` does `devm_clk_bulk_get_all` :633 +
`clk_bulk_prepare_enable` :652 on the glue node, then hands the core
`ignore_clocks_and_resets=true` :706 — the `snps,dwc3` core node itself
has **no** `clocks` prop in either DTS); the **QUSB2 PHY driver** enables
its own clocks in `qusb2_phy_init`; the QMP SS clocks are listed only
for completeness (SS deferred, `kernel/qcqmpusb3.c` skeleton).

| ID | Clock (dt-bindings) | Enable reg / bit | Parent (Linux data) | Rate | Needed by / when |
|---|---|---|---|---|---|
| 71 | `GCC_CFG_NOC_USB3_AXI_CLK` | `0x5018` BIT(0) | `usb30_master_clk_src` RCG, `CLK_SET_RATE_PARENT` (`gcc-msm8998.c:2040`) | = master | glue `cfg_noc`; first in DT list |
| 32 | `GCC_AGGRE1_USB3_AXI_CLK` | `0x82024` BIT(0) | `usb30_master_clk_src` (`:1248`) | = master | glue `iface` |
| 116 | `GCC_USB30_MASTER_CLK` | `0xf008` BIT(0) | `usb30_master_clk_src` RCG `cmd_rcgr 0xf014` (`:2700`,`:1170`) | 120 MHz SS / **60 MHz HS** | glue `core` |
| 117 | `GCC_USB30_MOCK_UTMI_CLK` | `0xf010` BIT(0) | `usb30_mock_utmi_clk_src` RCG `cmd_rcgr 0xf028` (`:2718`,`:1184`) | 19.2 MHz (only table entry) | glue `mock_utmi`; PIPE-clock substitute in UTMI-as-PIPE mode |
| 118 | `GCC_USB30_SLEEP_CLK` | `0xf00c` BIT(0) | none listed (parentless branch, `:2736`) | — | glue `sleep` |
| 121 | `GCC_USB_PHY_CFG_AHB2PHY_CLK` | `0x6a004` BIT(0) | none listed (`:2780`) | — | QUSB2 `cfg_ahb`; enabled in `qusb2_phy_init` before PHY reg writes (`phy-qcom-qusb2.c:782`) |
| 170 | `GCC_RX1_USB2_CLKREF_CLK` | `0x88014` BIT(0) | `xo` fw_name (`:2857`) | 19.2 MHz | QUSB2 `ref` — fetched but **not enabled** on 8998 (see §2) |
| 163 | `USB30_MASTER_CLK_SRC` | RCG root only (`0xf014` CMD ROOT_EN) | `gcc_parent_map_0`: XO=0, GPLL0_OUT_MAIN=1, PLL0_EARLY_DIV=6 (`:399`) | see §5 | parent of 71/32/116; no DT consumer (assigned-clocks targets gated 116) |
| 164 | `USB30_MOCK_UTMI_CLK_SRC` | RCG root only (`0xf028`) | map_0 (`:1184`) | 19.2 MHz | parent of 117 |
| 119 | `GCC_USB3_PHY_AUX_CLK` | `0x50000` BIT(0) | `usb3_phy_aux_clk_src` RCG `0x5000c`, 1.2 MHz (`:2749`,`:1198`) | 1.2 MHz | QMP `aux` — **SS deferred** |
| 120 | `GCC_USB3_PHY_PIPE_CLK` | `0x50004` BIT(0), `BRANCH_HALT_SKIP` | none (`:2767`) | PHY output | QMP `pipe` — SS deferred; in reality an *output* of the QMP PHY |
| 166 | `GCC_USB3_CLKREF_CLK` | `0x88008` BIT(0) | `xo` (`:2825`) | 19.2 MHz | QMP `ref` — SS deferred |

Notes/corrections to the task's candidate list:

- **No "ind" clock exists** for 8998 QUSB2 in either DT. Linux
  `phy-qcom-qusb2.c` optionally gets an `"iface"` clock (`:1031`
  `devm_clk_get_optional`) that the 8998 node does not list; the
  programming clock that matters is `cfg_ahb` (121) above.
- **Sleep: yes, required-for-parity.** Upstream wrapper lists it and
  the glue bulk-enables it. It is a plain branch bit; include it.
- QUSB2 "reference" stock cells (`ref_clk_src`/`ref_clk`) map in §6 —
  upstream lists **no** `ref_clk_src` at all; upstream `ref` = 170.

## 2. How Linux enables them (order matters)

1. `dwc3-qcom.c` probe: get resets → assert/deassert pulse → **bulk
   enable all glue clocks** → QSCRATCH UTMI-as-PIPE poke (HS-only) →
   core probe with clocks/resets ignored. DT order is
   `cfg_noc, core, iface, sleep, mock_utmi`
   (`msm8998.dtsi:2189-2201`), rates via `assigned-clocks`:
   mock 19.2 MHz, core **120 MHz** upstream; wahoo HS override 60 MHz;
   stock taimen `qcom,core-clk-rate-hs = 0x3938700` (60 MHz,
   base.dts:4147) vs `-rate = 0x7270e00` (120 MHz, :4146).
2. Enabling a gated branch in CCF also enables its parent RCG (root
   enable). 71/32 have `CLK_SET_RATE_PARENT` on the master source.
   OpenBSD `ofw_clock` has **no parent propagation and no refcount** —
   the provider must emulate this (§5), exactly as the UART path
   already does with `sc_root_count` (`qc8998gcc.c:260,542-598`).
3. `phy-qcom-qusb2.c`: `msm8998_phy_cfg` has
   `se_clk_scheme_default=true` and no `clk_scheme_offset`; the 8998
   DT node has no `qcom,tcsr-syscon`, so `has_se_clk_scheme` stays
   true and **`ref` (170) is never enabled** in init/resume (only
   disabled on exit when differential). `cfg_ahb` (121) **is**
   enabled before the reset pulse and register writes. In-tree
   `kernel/qcqusb2phy.c:286` calls `clock_enable_all()` (enables both
   when listed) — enabling 170 is harmless extra, already noted at
   `qcqusb2phy.c:67-69`.
4. OpenBSD `clock_set_assigned()` exists (`ofw_clock.c:286`) but the
   only caller in the USB path is `xhci_fdt` on the **core** node
   (`xhci_fdt.c:142`), which has no `assigned-*` props. `qcdwusb`
   does not call it; `qcdwc3dev.c` calls nothing clock-related at all
   (no `clock_*` calls — it reads `GSNPSID` at `:744` directly).
   So even with real branches, assigned rates are never applied
   unless a consumer/shim change adds the call on the wrapper node.

## 3. Current state in `qc8998gcc.c` → all USB clocks dummy

Real branches today: IDs 51,52,53,68,69,70 (UART) + 37,54 (BLSP AHB
votes) — `qc8998gcc.c:185-197`. Every other ID <190: `cd_enable`
falls through the UART-slot check and returns silently (`:599-600`,
header scope note 2 `:84-91`); `get_frequency` returns 0 (`:476-477`);
`set_frequency` returns EINVAL (`:494-495`).

Two distinct dummy mechanisms for USB:

| ID shape reaching provider | Path | Result |
|---|---|---|
| Upstream IDs (32,71,116,117,118,121,170,163,164…) from a shim-rewritten DT | `< NUM_CLKS`, no branch row, `uart_slot()==-1` → `:599` comment | silent no-op enable |
| Stock hashed IDs (e.g. `0xb3b4e2cb`) from un-rewritten stock DT | `qc8998gcc_xlate()` (`:294-304`) passes through (only 4 UART hashes translated), then `id >= 190` early return `:523-524` | silent no-op, branch table never consulted |

Consumer side today: `qcdwc3dev.c` enables **nothing** (no clock/reset/
power/phy calls in attach); `qcqusb2phy.c` does `clock_enable_all`
(`:286`) which is a no-op per above; `qcdwusb` (in TAIMEN config) would
`clock_enable_all` on the wrapper **if** it matched — stock wrapper
compatible is `qcom,dwc-usb3-msm`, `qcdwusb` matches only `qcom,dwc3`,
and the shim currently rewrites no USB props (`boot/shim_main.c` has no
USB clock handling). Everything therefore runs on ABL-left clock state.

## 4. Minimal real-branch additions (ready to implement)

Append to `qc8998gcc_branches[]` (same `{id, reg, bit}` shape, BIT(0)
for all; grow `sc_branch_count[8]` accordingly). All verified
`enable_reg == halt_reg` in `gcc-msm8998.c`:

```c
{ 71,  0x5018,  (1U << 0) },  /* GCC_CFG_NOC_USB3_AXI_CLK  */
{ 32,  0x82024, (1U << 0) },  /* GCC_AGGRE1_USB3_AXI_CLK   */
{ 116, 0xf008,  (1U << 0) },  /* GCC_USB30_MASTER_CLK + ROOT_EN @0xf014 */
{ 117, 0xf010,  (1U << 0) },  /* GCC_USB30_MOCK_UTMI_CLK + ROOT_EN @0xf028 */
{ 118, 0xf00c,  (1U << 0) },  /* GCC_USB30_SLEEP_CLK       */
{ 121, 0x6a004, (1U << 0) },  /* GCC_USB_PHY_CFG_AHB2PHY_CLK */
{ 170, 0x88014, (1U << 0) },  /* GCC_RX1_USB2_CLKREF_CLK   */
```

Deferred with SS (optional same-shape rows, no HS effect):
`{119, 0x50000}`, `{120, 0x50004}`, `{166, 0x88008}`.

Register window: DT `reg` size is `0xb0000` (stock + upstream), covering
all rows (max `0x88014`); per-row `reg+4 > sc_size` guard already exists
(`qc8998gcc.c:529`). `QCGCC8998_MIN_SIZE` `0x52008` (`:150`) does not
need raising for correctness (attach rejects only smaller windows),
but note it no longer documents the true max offset.

## 5. ROOT_EN / rate additions required beyond branch rows

Branch bits alone do not run the RCGs. Mirror the UART pattern
(`sc_root_count`, set-before-branch / clear-after-branch):

- **Master root** (`cmd_rcgr 0xf014`): ROOT_EN on enable of 116, and
  (provider-side parent emulation) on 71/32 enables, since Linux
  parents both to `usb30_master_clk_src`. One shared refcount across
  {71, 32, 116, 163}. SRC ID 163 enable = ROOT_EN only (cf. UART SRC
  handling `:581-598`).
- **Mock root** (`cmd_rcgr 0xf028`): ROOT_EN on 117/164, shared count.
- 118/121/170: branch bit only (parentless / XO-fed, no RCG).

`set_frequency` table (Linux `ftbl_usb30_master_clk_src`
`gcc-msm8998.c:1162`; `F(rate,parent,h,m,n)` → SRC_SEL from
`gcc_parent_map_0`, prediv reg = `2h-1` as in the UART table;
all entries `m=n=0` bypass, so no M/N/D writes — `mnd_width=8`
master / `0` mock is irrelevant for bypass entries):

| freq | SRC_SEL | prediv reg | applies to |
|---|---|---|---|
| 19200000 | 0 (XO) | 1 | master 163/116; mock 164/117 (only entry, `ftbl_hmss_rbcpr_clk_src` reused :995) |
| 60000000 | 1 (GPLL0_OUT_MAIN) | 19 | master — **HS rate** |
| 120000000 | 1 | 9 | master — SS rate (upstream assigned default) |
| 150000000 | 1 | 7 | master |

`get_frequency`: return cached programmed rate; mock may fall back to
`sc_xo_freq` like UARTs (only possible rate). Master fallback honesty
is an implementer choice — ABL-left rate is not readable from the
existing API (no readback helper in this driver).

Caller gap (outside this file, required for rates to take effect):
someone must call `clock_set_assigned(wrapper_node)` with HS rates
(mock 19200000, core 60000000) — candidates: patched `qcdwusb`, or
`qcdwc3dev` before first register access. Shim must write the HS
60 MHz rate, not upstream's 120 MHz, for HS-only mode.

## 6. Stock hashed IDs (factory DTB) — verified mapping

Downstream DT clock cells are **MD5(clock .name)[0:4] big-endian** of
the GCC clock name string. Verified this task: `printf %s NAME|md5sum`
reproduces every USB cell below except the two flagged, plus the 4
known UART hashes (`qc8998gcc.c:298-301`) and QoS-label corroboration
(`clk-aggre1-usb3-axi-cfg-no-rate` = `0xc5c3fbe8`, base.dts node-qos-clks):

| Stock node (base.dts) | clock-name | hashed cell | upstream identity (verified) |
|---|---|---|---|
| `ssusb@a800000` :4144 | `core_clk` | `0xb3b4e2cb` | = md5(`gcc_usb30_master_clk`) → **116** |
| `ssusb@a800000` | `iface_clk` | `0x9ea4c2d9` | = md5(`gcc_cfg_noc_usb3_axi_clk`) → **71** (note: stock "iface" ≠ upstream "iface"=32) |
| `ssusb@a800000` | `bus_aggr_clk` | `0xc5c3fbe8` | = md5(`gcc_aggre1_usb3_axi_clk`) → **32** |
| `ssusb@a800000` | `utmi_clk` | `0xa800b65a` | = md5(`gcc_usb30_mock_utmi_clk`) → **117** |
| `ssusb@a800000` | `sleep_clk` | `0xd0b65c92` | = md5(`gcc_usb30_sleep_clk`) → **118** |
| `ssusb@a800000` | `xo` | `0xf79c19f6` | = md5(`cxo_dwc3_clk`) — downstream-only XO gate, **no upstream ID**; drop in shim rewrite |
| `qusb@c012000` :4210 | `ref_clk_src` | `0xb867b147` | shared PHY XO source (UFS/PCIe/DP/USB consumers); **no match** among 188 upstream GCC names (md5-checked) — upstream has no such clock (XO is a GCC *input*); drop |
| `qusb@c012000` | `ref_clk` | `0x53351d25` | = md5(`gcc_rx1_usb2_clkref_clk`) → **170** |
| `qusb@c012000` | — (absent) | `0xd1231a0e` would be md5(`gcc_usb_phy_cfg_ahb2phy_clk`) → **121**; 0 occurrences in stock DTB — shim must **add** it |
| `ssphy@c010000` :4230 | `aux_clk` | `0x0d9a36e0` | = md5(`gcc_usb3_phy_aux_clk`) → 119 (SS deferred) |
| `ssphy@c010000` | `pipe_clk` | `0xf279aff2` | = md5(`gcc_usb3_phy_pipe_clk`) → 120 (SS deferred) |
| `ssphy@c010000` | `ref_clk_src` | `0xb867b147` | as above |
| `ssphy@c010000` | `ref_clk` | `0xb6cc8f00` | **unverified**: md5(`gcc_usb3_clkref_clk`) = `0xb6cc8f01` — differs in last digit only (raw DTB bytes confirm `…8f00` ×3). Probable 166, but do not xlate blindly; SS deferred anyway |

DTBO12 does not change any USB clocks/resets/status (frags 92–94 touch
init-seqs/PDO props only, dtbo12.dts:4170–4194); merged* = base above.
Stock ssusb also carries `qcom,core-clk-rate[-hs]` (120M/60M, §2) which
upstream expresses as assigned-clocks — shim rewrite must translate.

Two implementation routes for IDs (pick one, table above serves both):
(a) shim rewrites cells to upstream IDs (existing plan,
`usb-host-plan.md` §4) — hashed table then only documents provenance;
(b) extend `qc8998gcc_xlate()` with the 7 verified HS mappings
(116,71,32,117,118,170 + 121→`0xd1231a0e` future-proof) so stock-shaped
DT works un-rewritten (relevant because `qcqusb2phy`/`qcdwc3dev` match
stock compatibles directly). Do **not** xlate `0xf79c19f6`/`0xb867b147`
(no upstream branch) or `0xb6cc8f00` (unverified).

## 7. Severity-ordered gaps

1. **CRITICAL — master/mock branches + ROOT_EN dummy.** 116/117 (and
   children 71/32) never toggle a real bit (§3). DWC3 core registers
   and the UTMI-as-PIPE clock depend on them; today attach works only
   on ABL-left state. Fix: §4 rows + §5 ROOT_EN counts.
2. **CRITICAL (adjacent, not a clock) — GDSC/reset provider absent.**
   `qc8998gcc.c` registers neither reset nor power-domain providers
   (`:114-120` scope note). `USB_30_GDSC` (`gdscr 0xf004`, ID 2) and
   BCRs `GCC_USB_30_BCR` (18, `0xf000`), `GCC_QUSB2PHY_PRIM_BCR`
   (106, `0x12000`), `GCC_USB_PHY_CFG_AHB2PHY_BCR` (74, `0x6a000`)
   are silent no-ops in `qcdwusb`/`qcqusb2phy`. A collapsed GDSC
   makes core regs unreachable regardless of clocks. Separate
   provider registration, same file (`usb-host-plan.md` USB1).
3. **HIGH — QUSB2 `cfg_ahb` (121) dummy *and absent* in stock DT.**
   PHY register programming needs it (§2.3); stock node lists only
   `ref_clk_src`+`ref_clk`. Shim must present upstream shape
   (`cfg_ahb`+`ref`) or xlate route (b) plus an added cell.
4. **HIGH — no rate programming path.** `set_frequency` EINVAL for
   USB IDs; no `clock_set_assigned` caller on the wrapper (§2.4).
   Master must run 60 MHz HS (19.2 MHz mock exact). Fix: §5 table +
   one caller; shim writes HS assigned rates.
5. **HIGH (system-level) — nothing enables wrapper clocks on the
   peripheral path today.** `qcdwc3dev` makes no clock calls;
   `qcdwusb` won't match stock `qcom,dwc-usb3-msm`. Even with §4
   landed, clocks stay at ABL state unless shim/consumer matching is
   fixed (`usb-host-plan.md` §4 / §1 descent trap).
6. **MEDIUM — no parent propagation.** 71/32 enables don't raise
   master ROOT_EN in OpenBSD's model; DT order (cfg_noc first) makes
   bit-before-root harmless only if 116 is also listed+enabled.
   Fix in §5 (shared root refcount).
7. **MEDIUM — sleep (118) dummy.** Parity-required branch; likely
   attach-tolerable if omitted (no PM implemented), include anyway.
8. **LOW — SRC IDs (163/164) rate queries return 0/EINVAL.** Only
   matters for assigned-clocks targeting SRC IDs (upstream targets
   gated IDs). Implement with §5 for symmetry with UART SRCs.
9. **LOW/DEFERRED — SS clocks 119/120/166 dummy.** QMP deferred;
   enabling branch bits without PHY programming is meaningless.
   `0xb6cc8f00`→166 mapping unverified (md5 off-by-one, §6).
10. **INFO — stock-only XO cells** (`cxo_dwc3_clk`, shared
    `ref_clk_src`): no upstream branch exists or is needed; drop on
    rewrite (XO crystal is always on; provider seeds `sc_xo_freq`
    from the GCC node's own `xo` input at `:450`).

## 8. Uncertainties

- ABL handoff state (branches on? master RCG at 60 or 120 MHz? mock
  ROOT_EN set?) is not observable from DT — §5 readback/debug print
  at first USB attach remains the way to close it. HS enumeration at
  120 MHz core clock is [VERIFY] (upstream HS wahoo forces 60 MHz).
- `0xb867b147` downstream name unresolved (md5 brute over upstream
  names + ~1.1M token permutations, no hit); functionally the shared
  XO PHY-ref source — no HS-path action depends on its name.
- `0xb6cc8f00` vs md5(`gcc_usb3_clkref_clk`)=`…f01`: downstream name
  apparently differs by ≥2 chars from upstream, or ID was adjusted;
  irrelevant while SS is deferred.
- Halt polling: all rows above are `enable==halt` BIT(0) (pipe is
  `BRANCH_HALT_SKIP`, clkrefs have no explicit `halt_check`); the
  existing no-poll pattern (`qc8998gcc.c:77-79`) is consistent.
