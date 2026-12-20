# MSM8998 clock dependencies — UARTDM console path (C.10)

Scope: **only** the clocks the serial console needs to emit bytes, plus
the BT UART that shares the pattern. This is the dependency graph a
future `qc8998gcc` consumer (tty wedge, UFS glue) must satisfy before
calling `clock_enable()` — today the console works because ABL left
the clocks on, not because OpenBSD owns them.

Status key: **PROVEN** = observed in shipped DT / running firmware
path; **ASSUMED** = from Linux tables, never read back on taimen;
**MISSING** = no OpenBSD provider exists.

Driver references below are to the C.9 branch (`c9-qualcomm-drivers`,
commit `c40cf0d`): `kernel/qc8998gcc.c` (588 lines, "enable-only v0
plus stage-2 UART RCG programming") and `kernel/qcuartdm.c` (tty
wedge). On `main` only the v0 console (`kernel/qcuartdm.c:37-45`,
TAIMEN/TAIMENRD configs) exists — clocks are firmware-left-on there
by construction. Stock-DT facts: `research/c9-hw-data.md` (C.9 branch);
merged-node facts: `research/taimen-dtb.md` §§5,7b.

## 1. Graph

```mermaid
flowchart BT
  XO["XO 19.2 MHz (PROVEN)<br/>rpmcc RPM_SMD_XO_CLK_SRC / xo_board<br/>GCC input, not a GCC output"]
  GPLL0["GPLL0_OUT_MAIN (ASSUMED 600 MHz)<br/>alpha PLL, enable 0x52000 BIT0<br/>never programmed/read by qc8998gcc"]
  XO --> SRC1
  GPLL0 --> SRC1
  SRC1["BLSP2 UART@0xc1b0000 SRC RCG<br/>cmd_rcgr 0x2900c, SRC id 28<br/>gcc_parent_map_0: XO=0 GPLL0=1"]
  SRC1 --> CORE69["GCC_BLSP2_UART2_APPS_CLK id 69<br/>branch 0x29004 BIT0 (gated)<br/>stock hashed cell 0x1e1965a3"]
  CORE69 --> UARTDM["/soc/serial@0c1b0000<br/>qcom,msm-uartdm-v1.4 (uartblsp2dm1)"]
  UARTDM --> CONS["qcuartdm console (now)<br/>polled early + tty wedge (C.9)"]
  VOTE54{{"0x52004 BIT15 (voted)"}} --> AHB54["GCC_BLSP2_AHB_CLK id 54<br/>stock hashed cell 0x8f283c1d"]
  AHB54 --> UARTDM
  XO2(["BLSP1 side (BT, later)"]) -.-> SRC3
  GPLL02(["GPLL0 (assumed)"]) -.-> SRC3
  SRC3["BLSP1 UART3 SRC RCG<br/>cmd_rcgr 0x1e00c, SRC id 14"] --> CORE53["GCC_BLSP1_UART3_APPS_CLK id 53<br/>branch 0x1e004 BIT0<br/>stock hashed cell 0xc3298bd7"]
  CORE53 -.-> HSBT["/soc/uart@c171000 HSUART + bt_wcn3990<br/>(frag102 ok; future HS/BT driver)"]
  VOTE37{{"0x52004 BIT17 (voted)"}} -.-> AHB37["GCC_BLSP1_AHB_CLK id 37<br/>stock hashed cell 0x8caa5b4f"]
  AHB37 -.-> HSBT
  LNBB["RPM LN_BB_CLK1 19.2 MHz (MISSING provider)<br/>UFS ref_clk only — not on UART path"] -.-> UFS["ufshc + ufsphy (future)"]
```

ASCII equivalent (arrows = "feeds"):

```
XO 19.2MHz ─┐
            ├─> BLSP2 SRC RCG (0x2900c, id28) ─> branch 69 (0x29004 BIT0)
GPLL0 600MHz┘        hashed 0x1e1965a3 ────────┘            │
            voted 0x52004 BIT15 (id54, 0x8f283c1d) ────────┤
                                                           v
                              serial@0c1b0000 (UARTDM) ─> qcuartdm console

XO/GPLL0 ─> BLSP1 UART3 SRC (0x1e00c, id14) ─> branch 53 (0x1e004 BIT0)
            hashed 0xc3298bd7 ───────────────┘        (BT HS, later)
            voted 0x52004 BIT17 (id37, 0x8caa5b4f) ───┘
```

Naming trap (load-bearing): the console node is **labelled**
`uartblsp2dm1` / upstream `blsp2_uart1`, but its hardware clock is
`GCC_BLSP2_UART2_APPS_CLK` (**69**), not UART1 (68). Hardware UART1
is the HS block at `0xc1af000`. Proof: downstream
`msm-clocks-8998.h:192` (`0x1e1965a3` = uart2), downstream
`msm8998.dtsi:615` (`serial@0c1b0000` clocks = uart2+ahb), upstream
`msm8998.dtsi:2553` (same). `research/c9-gcc-review.md` C1 caught an
early `xlate()` mapping to 68; committed `kernel/qc8998gcc.c:298`
now returns **69** — trust 69, verify before wiring any consumer.

## 2. Clock inventory (UARTDM path + BT sibling)

| # | clock (DT `clock-names` order) | upstream ID | GCC reg / bit | stock taimen cell | rate | provider today |
|---|---|---|---|---|---|---|
| 1 | BLSP2 UART core (`core`) | 69 gated (`GCC_BLSP2_UART2_APPS_CLK`); SRC 28 (`BLSP2_UART2_APPS_CLK_SRC`) | branch `0x29004` BIT0; RCG `cmd_rcgr 0x2900c` | `0x1e1965a3` | 19.2 MHz (XO/1) now; table to 63.157895 MHz via GPLL0 | `qc8998gcc` stage-2 (C.9); **unwired** — qcuartdm never calls `clock_enable` |
| 2 | BLSP2 AHB/iface (`iface`) | 54 (`GCC_BLSP2_AHB_CLK`) | voted `0x52004` BIT15 (no RCG) | `0x8f283c1d` | bus clock (no rate in driver) | `qc8998gcc` real branch (refcounted) |
| 3 | BLSP1 UART3 core (`core_clk`, HS node) | 53 gated; SRC 14 | branch `0x1e004` BIT0; RCG `0x1e00c` | `0xc3298bd7` | same 15-entry UART table | `qc8998gcc` real branch; **no HS consumer yet** |
| 4 | BLSP1 AHB/iface (`iface_clk`) | 37 (`GCC_BLSP1_AHB_CLK`) | voted `0x52004` BIT17 | `0x8caa5b4f` | bus clock | `qc8998gcc` real branch |
| 5 | XO (GCC input `xo`/`xo_board`) | — (no GCC ID) | — | no `clocks` prop on GCC node | **19.2 MHz PROVEN** | fixed-clock (Android) / rpmcc (upstream); **MISSING in OpenBSD** |
| 6 | GPLL0_OUT_MAIN (SRC parent) | — (SRC_SEL=1) | enable `0x52000` BIT0 | — | **600 MHz ASSUMED** (see §3) | firmware-left-on; `qc8998gcc` never touches it |
| 7 | RPM LN_BB_CLK1 (UFS `ref_clk`, **not** UART) | rpmcc 80/81 | RPM vote (`clkA` id1 swen) | `0xb867b147` | 19.2 MHz | **MISSING** (needs GLINK-RPM/rpmcc) |

All other GCC IDs (0..189 minus the 8 real branches below): `qc8998gcc`
dummy no-op on enable, `get_frequency`→0, `set_frequency`→EINVAL.
The 8 real branches (`kernel/qc8998gcc.c` `qc8998gcc_branches[]`):
gated UARTs 51/52/53 → `0x1a004/0x1c004/0x1e004` BIT0 and 68/69/70 →
`0x27004/0x29004/0x2b004` BIT0; voted AHB 37/54 → `0x52004`
BIT17/BIT15. Only 4 of ~344 stock hashed cells are translated
(`qc8998gcc_xlate()`); every other hashed cell passes through as
`>= NUM_CLKS` → no-op. That includes the remaining BLSP UART cells —
a future consumer of BLSP1 UART1/UART2 must extend `xlate()` first.

## 3. Frequencies

| source | value | evidence | status |
|---|---|---|---|
| XO | 19,200,000 Hz | `/soc/timer clock-frequency=<0x124f800>` (`research/taimen-dtb.md` §4); ABL console baud math (`kernel/qcuartdm.c:39` "19.2MHz source"); USB `MOCK_UTMI(19.2MHz)` (`research/linux-references.md`) | **PROVEN** |
| GPLL0_OUT_MAIN | 600,000,000 Hz nominal | Linux `ftbl_blsp1_uart1_apps_clk_src` back-solves to 600 MHz (`3686400 = 600M×96/15625`), reused for all six UART SRCs (`kernel/qc8998gcc.c` header scope 3) | **ASSUMED** — `qc8998gcc` neither enables nor reads back GPLL0 (enable reg `0x52000` BIT0 unchecked, review H2); if ABL left it off or at another rate, GPLL0 table entries silently produce no/wrong clock while `get_frequency` reports the nominal rate |
| UART SRC table | 15 exact entries only | `kernel/qc8998gcc.c` `qc8998gcc_uart_freqs[]`: 3.6864/7.3728/14.7456/59.01824 MHz (M/N, GPLL0), 16/24/32/46.4/51.2/56/60/63.157895 MHz (GPLL0 div/M/N), 19.2 MHz (XO div1, `src=XO prediv=1 M/N bypass`), 40/48 MHz (GPLL0 prediv-only). Only the 19.2 MHz XO entry is on the proven console path today. | exact-match only; no CEIL search (vs Linux `clk_rcg2_set_rate` CEIL) |

Consequence: `set_frequency` on a GPLL0 entry programs real
M/N/D+CFG (stage-2, §4) but cannot prove the output rate. Until GPLL0
state is read back (cheapest: check `0x52000` BIT0, fail EINVAL if
clear), treat every non-XO UART rate as nominal. The tty wedge's
`param()` currently sidesteps this: 115200 keeps the firmware CSR
untouched; table hits within 2% program CSR/IPR; everything else is
EINVAL (`kernel/qcuartdm.c` header, C.9 branch).

## 4. What `qc8998gcc` programs vs firmware-left-on

| function | v0 (enable-only, 381-line snapshot) | stage-2 (committed 588-line C.9 file) | still firmware-left-on / never touched |
|---|---|---|---|
| branch enable (8 IDs) | real HSET/HCLR + provider refcount; gated UARTs also toggle RCG `CMD ROOT_EN` on 0↔1; SRC-direct enable toggles `ROOT_EN` unrefcounted (fights gated path, review H1) | same | halt/ROOT_OFF **not polled** — consumer can race a still-halting branch (usually sub-µs) |
| dummy IDs (<190, non-UART/AHB) | silent no-op (`cd_enable` returns void; no error to caller) | same | QUP/USB/UFS/GPLL branches stay at ABL state; **silent success is the trap** (review M3) |
| `get_frequency` | UART IDs → cached rate else XO default (19.2 MHz fallback; stock-DT `xo` lookup is dead — GCC node has no `clocks` prop, review M5); others → 0 | same (cache now only after successful RCG programming) | never-programmed SRC reads back XO even if RCG sits elsewhere (ABL-state assumption, `c9-hw-data.md` §7.4 UNKNOWN) |
| `set_frequency` (UART 12 IDs) | cache-only, no register writes (early v0) | **real RCG2 programming**: M/N/D (16-bit, dual-edge MODE when `m≠n`), CFG SRC_SEL/SRC_DIV/HW_CLK_CTRL=0, then CMD UPDATE + 500×1 µs poll → EBUSY on timeout (HW left programmed, cache stale — review M4). Exact table match only. | GPLL0/XO parents never programmed; rate accuracy = §3 assumption |
| XO seed at attach | `clock_get_frequency(node,"xo")` else 19.2 MHz | same; loses race if rpmcc registers later (needs `early 1`, §6) | XO aliveness itself (root source) |
| resets / GDSC / parents | none (`reset_register()` never called, `cd_set_parent==NULL`) | same | BCR deassert + GDSC power assumed done by firmware (§5) |

Critical wiring gap: **the provider exists, the consumer does not
call it.** C.9 `qcuartdm_fdt_attach` still carries the v0 comment
"No `clock_enable()`/`reset_deassert_all()` here yet … assumed
firmware-running" (`kernel/qcuartdm.c:1172`) and never calls
`clock_enable_all()`/`clock_get_frequency()`. Console output today
depends entirely on ABL having left branch 69 + vote 54 on. The
first real `clock_enable` of `0x1e1965a3` must be tested against
the **69** branch — the pre-fix 68 mapping would have ungated the
HS UART at `0xc1af000` and left the console gated (masked only
because nothing called it yet).

Bare-disable hazard (review M1): `cd_enable(off)` with count==0
still HCLRs the bit — one unpaired `clock_disable_all()` (e.g. on
detach/suspend) silently kills a firmware-left-on or correctly-held
clock, worst on the shared vote register `0x52004` (IDs 37+54, both
BLSP consumers). Consumers must pair strictly; there is no locking
around the RMW+refcount either (review M2 — SMP race on `0x52004`).

## 5. Missing providers, resets, GDSCs

| item | needed by | OpenBSD state | fallback today |
|---|---|---|---|
| rpmcc `RPM_SMD_XO_CLK_SRC` (0/1, `0kl` id0 swen, CLK_IS_CRITICAL) | GCC `xo` input (upstream `msm8998.dtsi:827`); stock equivalent is `xo_board` fixed-clock | **MISSING** — no GLINK-RPM stack at all (`docs/hardware.md`; `research/rpm-glink-plan.md` §4). Stock DT has no rpmcc node and GCC node has no `clocks` prop, so `qc8998gcc` XO lookup always falls back | 19.2 MHz constant (correct value, unvalidated). **Never vote XO off** once rpmcc exists. |
| rpmcc `RPM_SMD_LN_BB_CLK1` (80/81, `clkA` id1, 19.2 MHz) | UFS `ref_clk` (ufshc + ufsphy `ref`); factory cell `0xb867b147` | **MISSING** (XL, part of GLINK-RPM/rpmpd/regulator stack) | firmware vote must persist; OpenBSD has no unused-clock GC to retract it (T0 assumption, `rpm-glink-plan.md` §"Tiers"). UFS bring-up is blocked on this + GCC UFS branches + QMP PHY + rails — **not** on the UART path. |
| rpmcc `RPM_SMD_RF_CLK2_PIN` (24) | WCN3990 `cxo_ref` / BT `rf_clk2` (stock cell `0xa7c5602a`) | MISSING (same stack) | firmware-on; BT deferred to M6 anyway |
| GCC resets (`#reset-cells=<1>` on GCC node) | UFS BCR (upstream reset 17, `0x75000`), USB, PCIe in stock DT (8 pairs / 5 nodes, `c9-hw-data.md` §1) | **MISSING** — `qc8998gcc` registers no resets; `reset_assert/deassert` via GCC is a no-op in `ofw_clock`. **UART nodes have no `resets` prop** in stock or upstream DT, so UART reset deassert is currently firmware state by construction | do not invent a UART BCR poke; if a future consumer needs it, BCRs are in Linux `gcc-msm8998.c` (`*_BCR` IDs) |
| GDSC power domains (Linux: 5 — PCIE0/UFS/LPASS×2/…) | UFS_GDSC, USB_30_GDSC, MMSS… | **MISSING** — no provider; stock DT has **zero** `power-domains` props anywhere (`c9-hw-data.md` §1) | domains assumed powered by firmware; UART needs none on this path |
| MMCC/GPUCC/CAMCC/DISPCC | display/GPU/camera | MISSING (deferred, out of UART scope) | — |

## 6. Order-of-attach (`early 1` evidence)

| device | TAIMEN / TAIMENRD (C.9 branch) | why |
|---|---|---|
| `qc8998gcc* at fdt? early 1` | yes — head of Qualcomm block, **before** `qcuartdm*` (`kernel/TAIMEN:122`, `kernel/TAIMENRD:139`, C.9 branch) | provider registered before first consumer's `clock_enable` (tty wedge / future UFS glue). Plain (pass-0) form works today only by DT node order (gcc@0x100000 precedes serial@0xc1b0000) **and** because qcuartdm calls no clocks yet (`research/c9-config-audit.md` §1.3). Once wired, a late provider = silent no-op enable → hang in `cnputc` spin (`kernel/qcuartdm.c` loops; `research/early-console.md` §4.4 mode 7). |
| `qc8998tlmm* at fdt? early 1` | yes, alongside GCC | same reasoning for `pinctrl_byname()` at attach; TLMM v0 muxes console pins only — ABL state preserved for everything else |
| `qcuartdm* at fdt?` (no early) | pass 0 under `/soc` simplebus | correct: early console (`consinit` → `qcuartdm_init_cons`) runs **before autoconf entirely** and bypasses providers by design — it maps regs via `fdt_cons_bs_tag` and assumes firmware clock/pins (`research/early-console.md` §1.1). `early 1` would not help the console byte; it only orders attach-time `clock_enable`/`pinctrl_byname`. |
| XO race | `qc8998gcc_attach` reads `xo` once | if rpmcc (future) registers after GCC, the 19.2 MHz fallback sticks. `early 1` on GCC makes this *more* likely to lose the race — acceptable only because the fallback value is proven correct; re-validate if rpmcc lands. |

Passes are `sc_early = 2,1,0` (`mainbus`/`simplebus`); `early 1`
devices attach in pass 1, plain devices in pass 0, so every
`early 1` provider precedes every plain consumer regardless of DT
order. Upstream GENERIC carries plain `qcgcc8998*` (patch 0002) —
TAIMEN's `early 1` divergence is deliberate (providers-before-
consumers, matching every other SoC clock/pinctrl `early 1` line in
8.0) and must not be "tidied" to plain without re-testing attach
order (patch 0003's TLMM note declines `early 1` for a different
reason — slot pre-emption — which does not apply here: TAIMEN
already runs six `early 1` devices concurrently).

On QEMU `virt` there is no GCC/TLMM/UARTDM node: both providers
skip cleanly (no match → no registration), `qcuartdm` skips, PL011
console wins — the C.7/C.8 fixture property must be re-proven for
any C.9+ kernel; QEMU proves skip only, never the clock path.

## 7. Downstream consumers

| clock | consumer now | consumer later | notes |
|---|---|---|---|
| 69 core + 54 AHB | `qcuartdm` polled early console + C.9 tty wedge (attach maps + `pinctrl_byname`; **no `clock_enable` yet**) | tty termios with real rates (needs stage-2 `get/set_frequency`; today 115200 = firmware CSR) | console unit = `/soc/serial@0c1b0000`; non-console DM units (Easel `serial@0c16f000` frag66) attach same way, stay idle |
| 53 core + 37 AHB | **none** — stock node `/soc/uart@c171000` is HSUART (`qcom,msm-hsuart-v14`, frag102 `ok`), which `qcuartdm` (DM compatibles only) never binds | WCN3990 BT HCI (`/soc/bt_wcn3990` frag36, `hci_qca` equivalent; 3.2 Mbaud, `research/linux-references.md`) via a future HS/BT driver; needs pins (gpio45–48 states exist in DT) + `rf_clk2` (rpmcc, MISSING) | the in-code TODO phrase "BLSP1 BT UART3" as a UARTDM example (`kernel/qcuartdm.c:1263`, C.9) is imprecise vs stock DT — BT transport is the HS block; budget a driver, not a qcuartdm instance |
| XO (input) | every GCC branch above (implicitly) | rpmcc owner once GLINK-RPM lands | root source — disable = system-wide gate |
| LN_BB_CLK1 | UFS **future** only (ufshc `ref_clk` + PHY `ref`) | same | **not** a UART dependency; listed because tasking often bundles it — do not block UART clock work on rpmcc |

## Sources

- Stock DT (factory RP1A.201005.004.A1, base+DTBO12 merged*):
  `research/c9-hw-data.md` §§1,3,5 (GCC node `qcom,gcc-8998-v2`
  `0x100000/0xb0000`, console clocks `0x1e1965a3`/`0x8f283c1d`, BT
  HS clocks `0xc3298bd7`/`0x8caa5b4f`, zero `power-domains`);
  `research/taimen-dtb.md` §§5,7b (frag106 console `ok`, frag102 BT HS `ok`).
- Driver (C.9 branch `c9-qualcomm-drivers`): `kernel/qc8998gcc.c`
  (branch table, `qc8998gcc_xlate` →69/54/53/37, RCG2 programming,
  dummy-ID policy); `kernel/qcuartdm.c` (no `clock_enable` yet,
  firmware-clock assumption); `kernel/TAIMEN`, `kernel/TAIMENRD`
  (`early 1` lines); `patches/0002-qcgcc8998.patch`.
- Reviews: `research/c9-gcc-review.md` (C1 68→69 fix, H1–H2, M1–M7);
  `research/c9-config-audit.md` §1.3 (`early 1` rationale);
  `research/c9-final-review.md` §3 (unwired-consumer state at freeze);
  `research/early-console.md` §§1–2,4.4 (consinit bypass, dead-clock hang);
  `research/rpm-glink-plan.md` §4 + `research/ufs-plan.md` §2.4
  (rpmcc XO/LN_BB IDs, UFS ref dependency).
- Platform overviews: `docs/hardware.md` (RPM-not-RPMh, GCC/RPM
  absence), `docs/driver-matrix.md` (GCC row L, GLINK-RPM XL),
  `docs/architecture.md` (clocks/power NO).
- Linux references (values only, no code copied): `gcc-msm8998.c`
  (`ftbl_blsp1_uart1_apps_clk_src`, `gcc_parent_map_0`),
  `clk-rcg2.c` (RCG2 layout), `qcom,gcc-msm8998.h` (IDs 12–14/27–29/
  37/51–54/68–70, max 189), `msm8998.dtsi` (GCC/UFS/UART consumers),
  downstream `msm-clocks-8998.h` (hashed cells, C1 proof).
