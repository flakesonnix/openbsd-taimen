# C.9 independent review — kernel/qc8998gcc.c (READ-ONLY)

Snapshot reviewed: `kernel/qc8998gcc.c`, 588 lines, sha256
`612d4585e0cf81d3d9083507ac7debdab381477c8e78fc57cef20ef5283d420a`
(file gained stage-2 RCG programming during this review, 381→588 lines;
all `file:line` below refer to this snapshot). No code was edited.

References fetched/checked for this review:

- Linux `drivers/clk/qcom/gcc-msm8998.c` (master): branch structs
  `gcc_blsp1_ahb_clk`:1448, `gcc_blsp1_uart{1,2,3}_apps_clk`:1690/1708/1726,
  `gcc_blsp2_ahb_clk`:1744, `gcc_blsp2_uart{1,2,3}_apps_clk`:1986/2004/2022;
  RCG srcs `blsp1_uart{1,2,3}_apps_clk_src`:673/687/701,
  `blsp2_uart{1,2,3}_apps_clk_src`:883/897/911;
  `ftbl_blsp1_uart1_apps_clk_src`:654; desc `num_clks=ARRAY_SIZE`:3326.
- Linux `drivers/clk/qcom/clk-rcg2.c` (master): `update_config`:114,
  `__clk_rcg2_configure_mnd`:517, `clk_rcg2_configure`:580,
  `clk_rcg2_set_rate` (CEIL):620+, `clk_rcg2_ops` (no enable/disable):801,
  `clk_rcg2_set_force_enable`:1322. Register defines:26-47.
- Linux `include/dt-bindings/clock/qcom,gcc-msm8998.h` (master): IDs
  12-14, 27-29, 37, 51-54, 68-70, last ID 189.
- Linux `arch/arm64/boot/dts/qcom/msm8998.dtsi`: GCC node:819,
  `protected-clocks`:840, `serial@c1b0000`:2553.
- Downstream Android (wahoo, LineageOS lineage-17.1 tree, for the hashed
  ID encoding): `include/dt-bindings/clock/msm-clocks-8998.h`:162,175-178,
  191-193; `arch/arm/boot/dts/qcom/msm8998.dtsi` `uartblsp2dm1`:615;
  `msm8998-blsp.dtsi` HS nodes:717,793.
- OpenBSD 8.0 (`/tmp/opencode_a1/src`): `sys/dev/ofw/ofw_clock.{h,c}`,
  `sys/dev/fdt/qcgcc.c` (X1E80100 provider pattern).
- `research/c9-hw-data.md` §§1,3,5,7 (stock taimen DT cells).

## Verdict

Branch offsets/bits, RCG2 programming math, and the frequency table are
correct against upstream. One load-bearing bug: the hashed-ID translation
for the **console UART core clock targets the wrong branch** (C1). Several
documented v0 trade-offs (dummy enable, freq cache, bare-disable) are
accurately described in the header but remain unsafe contracts for future
consumers. Fix C1 before wiring any consumer (e.g. qcuartdm
`clock_enable`, currently still a TODO at `kernel/qcuartdm.c:1097`).

---

## CRITICAL

### C1. Hashed console core `0x1e1965a3` → 68 is wrong; correct is 69 (BLSP2 UART2)

`kernel/qc8998gcc.c:298` (`case 0x1e1965a3U: return (68); /* BLSP2_UART1_APPS_CLK */`),
also `:69` and `:289` comments.

Three independent sources agree the cell encodes **UART2**, not UART1:

1. Downstream header defining the hashed values:
   `msm-clocks-8998.h:192` `#define clk_gcc_blsp2_uart2_apps_clk 0x1e1965a3`
   (cf. `:191` uart1 = `0x8c3512ff`, `:193` uart3 = `0x382415ab`).
2. Downstream DT for the same node/address:
   `msm8998.dtsi:615-621` `uartblsp2dm1: serial@0c1b0000 { clocks =
   <&clock_gcc clk_gcc_blsp2_uart2_apps_clk>, <&clock_gcc
   clk_gcc_blsp2_ahb_clk>; }` — and the HS sibling at the same address
   `msm8998-blsp.dtsi:793` is `blsp2_uart2_hs: uart@c1b0000 /* BLSP2 UART2 */`
   with the same `clk_gcc_blsp2_uart2_apps_clk` (`:815`), matching
   `research/c9-hw-data.md:139-141` ("identical clock cells").
3. Upstream DT for the same hardware block: `msm8998.dtsi:2553-2558`
   `blsp2_uart1: serial@c1b0000 { clocks = <&gcc
   GCC_BLSP2_UART2_APPS_CLK>, <&gcc GCC_BLSP2_AHB_CLK>; }` — the node
   *label* says uart1 but the clock is UART2 (ID 69). The label is
   evidently what misled this mapping: "DM1" is the first UARTDM instance,
   while the hardware UART block at `0xc1b0000` is UART2 (UART1 is the HS
   block at `0xc1af000`, downstream `msm8998-blsp.dtsi:756`).

Consequences in this driver: hashed-id enable programs branch
`0x27004` BIT0 (UART1, `qc8998gcc.c:193`) instead of `0x29004` (UART2,
`:194`); hashed-id get/set_frequency use slot 3 (SRC 27/UART1,
`qc8998gcc.c:317,321`) instead of slot 4 (SRC 28/UART2). The branch/slot
tables themselves are correct — only `xlate()` (and its comments) are
wrong. Currently masked because qcuartdm does not call `clock_enable`
yet and firmware left the real branch on; the first real
enable/disable of the console clock will ungate/gate the wrong block
(the HS UART at `0xc1af000`) and leave the console branch untouched.

Fix: `0x1e1965a3 → 69`; update `:69` and `:289`. Optionally also add
`0x8c3512ff → 68` (UART1 HS at `0xc1af000`) for completeness.

The other three hashed translations are **correct** (verified against
`msm-clocks-8998.h:162,177,178` and downstream DT):

| hashed cell | driver | verdict |
|---|---|---|
| `0x1e1965a3` | 68 (`:298`) | **WRONG → 69** |
| `0x8f283c1d` | 54 BLSP2_AHB (`:299`) | correct |
| `0xc3298bd7` | 53 BLSP1_UART3 (`:300`) | correct |
| `0x8caa5b4f` | 37 BLSP1_AHB (`:301`) | correct |

Residual coverage gap (by design, note only): only these 4 of the stock
DT's hashed cells are translated (`research/c9-hw-data.md:59-61`: 338
clock pairs). Every other hashed cell passes through `>= NUM_CLKS` →
get=0 / set=EINVAL / enable=no-op. That includes other UART cells a
future consumer might use, e.g. `clk_gcc_blsp1_uart2_apps_clk
0xf8a61c96 → 52` (BLSP1 DM at `0xc170000`, downstream `msm8998.dtsi:605`)
and all `*_apps_clk_src` hashed cells (`msm-clocks-8998.h:138-139`).

---

## HIGH / MEDIUM

### H1. ROOT_EN is refcounted only on the gated path; SRC-direct enable/disable fights it

`kernel/qc8998gcc.c:543-566` (gated, refcounted) vs `:570-586` (SRC IDs
12-14/27-29, unrefcounted ROOT_EN toggle; author acknowledges at
`:573` "ROOT_EN is not refcounted against it").

Failure sequences: (a) gated enable (count=1, ROOT_EN=1, branch=1) then
SRC disable → ROOT_EN=0, clock dead while branch count says held;
(b) SRC enable (ROOT_EN=1, branch=0) then gated enable+disable →
last gated disable clears ROOT_EN the SRC user still expects.
Also diverges from Linux: `clk_rcg2_ops` has no enable/disable at all
(`clk-rcg2.c:801`); root state is not toggled per-branch there (only
`clk_rcg2_set_force_enable`:1322 for shared RCGs, which also polls
ROOT_OFF). Latent today (stock/upstream UART consumers reference
gated+AHB, not SRC), but any SRC-ID consumer breaks. Either refcount
ROOT_EN across both paths (one count per slot) or make SRC enable a
no-op like Linux.

### H2. GPLL0-based rates are accepted on an unverified firmware assumption

`kernel/qc8998gcc.c:496-509`, header `:106-113`. 14 of 15 table entries
select `SRC_GPLL0`; the driver never enables or reads back GPLL0
(Linux `gpll0` enable_reg `0x52000` BIT0) and assumes it is running at
600 MHz OUT_MAIN. If GPLL0 is off or at another rate, `set_frequency`
returns 0 and caches the nominal rate while hardware produces nothing
(or the wrong rate). Mitigants: documented in-header, and GPLL0 cannot
be turned off through this provider (its ID 125 enable is a dummy
no-op, `:587`), so the assumption is stable once firmware state holds —
but it is still state the driver does not check. Cheapest hardening:
read `0x52000` BIT0 before accepting GPLL0 entries (and fail EINVAL if
clear), matching the existing defensive size checks.

### M1. Refcount logic: correct for balanced callers, unsafe for bare disable (by design, documented)

`kernel/qc8998gcc.c:543-566`. Truth table (count, HW bit) verified:

- enable 0→1: HSET (+ROOT_EN), count=1 ✓; enable again: count=2, no
  reprogram ✓ (double-enable is a proper refcount++ and needs a
  matching second disable; a consumer expecting idempotent enable
  leaks the clock on — benign/power only);
- disable 1→0 via count 2→1: no HCLR ✓; 1→0: HCLR ✓;
- **disable without enable: count stays 0 and HCLR executes** (`:555-559`)
  — clears a firmware-left-on bit. Intentional per comment `:535-536`
  and arguably necessary to ever turn off a firmware-on clock, but it
  means one consumer's unpaired `clock_disable`/
  `clock_disable_all()` (detach/suspend paths that disable without a
  prior enable through this provider) silently kills the clock for a
  second, correctly-refcounted holder — worst case the shared BLSP
  AHB votes (IDs 37/54), where every BLSP consumer is a potential
  holder. The count cannot go negative to record the debt. This is an
  `ofw_clock` API limitation (no ownership/count callback, header
  `:55-56`), not a coding error; keep the comment, and make consumers
  pair enable/disable strictly. Note `clock_disable_all()` on a
  consumer node whose clocks were never enabled is exactly the bare
  case.

### M2. No locking around RMW + refcount; shared vote register

`kernel/qc8998gcc.c:264-270` (HSET4/HCLR4 read-modify-write),
`:543-566` (count++/--). IDs 37 and 54 share register `0x52004`
(BIT17/BIT15): concurrent enable of BLSP1_AHB and BLSP2_AHB on SMP can
lose one vote bit (both read-modify-write the same word), and
concurrent enable/disable of one branch can lose a count update or a
bit update. Same pattern as upstream `qcgcc.c` (no lock either), but
the shared vote register + provider-side refcount make the window
observable here. Needs a lock whose IPL matches the call contexts
`cd_enable` can be invoked from.

### M3. Dummy enable is silent for all non-UART/AHB IDs < 190

`kernel/qc8998gcc.c:587` (and `:523-524` for IDs ≥190): a consumer of
any other clock (QUP, SDCC, USB, GPLL*, …) gets no error and possibly
no clock. Accurately documented (`:86-93`), and safer than programming
unknown branches, but the asymmetry is a trap: `get_frequency`
returns 0 (`:477`) and `set_frequency` returns EINVAL (`:495`) for the
same IDs, while `enable` pretends success. Fail-loud (printf once, or
at least under a debug flag like upstream `qcgcc.c:142`) for unknown
IDs would surface M1/C1-class wiring bugs instead of hanging a UART
later. Severity is latency in future consumers, not current UART path.

### M4. `EBUSY` on RCG update leaves HW programmed but cache stale

`kernel/qc8998gcc.c:333-348,371-399,504-508`. M/N/D and CFG are written
before the CMD UPDATE poll; on timeout the registers hold the new
config (and UPDATE may still be pending) while `sc_uart_freq` keeps
the old/XO value, so `get_frequency` (`:478-480`) diverges from HW.
This mirrors Linux's sequence (`clk_rcg2_configure` writes CFG then
`update_config` can fail with `-EBUSY`, `clk-rcg2.c:580-598`), so it is
upstream-faithful; note only that the header (`:105`) says "rate not
cached" without mentioning the HW side effect.

### M5. Attach XO lookup is dead on stock DT; get-default is an unverified readback

`kernel/qc8998gcc.c:450-452`, `:478-480`. The comment (`:443-445`)
claims ofw_clock resolves `xo`/`xo_board` on Android DTs, but the
stock GCC node has **no** `clocks`/`clock-names` property at all
(`research/c9-hw-data.md:49-50`), so `OF_getindex` fails and this
always falls back to 19.2 MHz on taimen; upstream it can also lose the
race against rpmcc registration (`qc8998gcc* ... early 1` in TAIMEN
configs). 19.2 MHz is the correct MSM8998 XO, so this is a
documentation/robustness issue, not a wrong-rate bug today — but the
fallback is load-bearing and unvalidated (no sanity check that the
returned XO matches the table's 19.2 MHz assumption, `:107`). Related:
`get_frequency` returning XO for never-programmed SRCs (`:480`) is an
assumption about firmware/ABL state (`research/c9-hw-data.md:220-224`
marks it UNKNOWN), true only if RCGs sit at reset XO/div1.

### M6. Error returns use positive errno where ofw_clock providers return -1

`kernel/qc8998gcc.c:347` (EBUSY), `:369`, `:492`, `:495`, `:512`
(EINVAL). The framework's own sentinel is -1
(`ofw_clock.c:clock_set_frequency_cells` returns -1 when no provider)
and most in-tree providers return -1/1 (amlclock, rkclock, imxccm);
consumers checking `!= 0` (the common pattern) work fine, but any
consumer checking `< 0` will misread EINVAL(22)/EBUSY(16) as success.
Return -1 to match the framework convention.

### M7. `sc_branch_count[8]` hardcodes the branch count the macros derive

`kernel/qc8998gcc.c:261` vs `:200-201` (`QCGCC8998_NBRANCHES` from
sizeof) and the loop at `:526,553-556`. Correct today (exactly 8 rows,
`:187-199`), but stage-2 growth of `qc8998gcc_branches[]` (planned in
the header, `:92`) past 8 writes past the last softc member into heap.
Size the array from a named constant shared with the sizeof macro (or
assert `_Static_assert`). Same latent pattern, currently consistent:
`sc_uart_freq[6]` (`:259`) vs slot ranges (`:313-324`).

---

## LOW / NITS

- **No halt/ROOT_OFF polling on enable/disable** — `kernel/qc8998gcc.c:543-566`
  vs Linux `BRANCH_HALT`/`BRANCH_HALT_VOTED` polling in clk-branch and
  the ROOT_OFF poll in `clk_rcg2_set_force_enable`. Documented
  (`:79-81`); a consumer touching UART regs immediately after
  `clock_enable` can race a still-unhalting branch. Usually sub-µs.
- **Attach: `clock_register` can silently drop the provider** —
  `kernel/qc8998gcc.c:456-463`: `ofw_clock.c:clock_register` returns
  void and does nothing when `phandle==0`; the `printf("\n")` at
  `:456` already claimed success. Check `OF_getpropint(node,
  "phandle", 0)` first (pattern in other providers). All other attach
  error paths are good: every early return prints (`:421,426,430,438`)
  and nothing is registered on failure.
- **Zero-init reliance is inconsistent** — `sc_uart_freq` is explicitly
  zeroed (`:453-454`) while `sc_branch_count` (`:261`) and
  `cd_set_parent==NULL` (`:458-462` never assigns it) rely on the
  kernel's zeroed softc. Guaranteed by the config allocator today;
  either rely on it everywhere or zero both explicitly.
- **Refcount increment is unbounded** — `kernel/qc8998gcc.c:553`:
  signed-overflow UB at INT_MAX enables; unreachable in practice, but
  a clamp costs one comparison.
- **Freq cache is never invalidated** — `kernel/qc8998gcc.c:508,478`:
  survives disable/enable cycles and is overwritten by any second
  consumer of the shared SRC/gated slot. Fine for one-consumer-per-UART,
  worth knowing for stage 2.
- **Dead defensive checks** — `kernel/qc8998gcc.c:368,529,545-546,577`
  can never fire given `QCGCC8998_MIN_SIZE` (`:152`, attach `:429`)
  covers every accessed register (max `0x52004`, RCGs ≤ `0x2b00c+0x14`).
  Harmless; they also silently skip ROOT_EN (`:545`) while still
  counting/enabling the branch if ever reached.
- **`rcg_update` printf lacks device name** — `kernel/qc8998gcc.c:345`:
  bare `printf(": ...")` at runtime (not attach); use `dv_xname` like
  other runtime diagnostics.
- **Exact-match-only rates** — `kernel/qc8998gcc.c:496-512` vs Linux
  CEIL policy (`clk_rcg2.c:620-640`): documented (`:100-101`), fine for
  ofw_clock consumers that pass table rates.
- **Style**: `:274` function decl uses a space where siblings use a
  tab; attach local `cells` (`:417,424`) shadows the callback
  parameter name used everywhere else; one-line `case …: return`
  (`:298-301`) vs OpenBSD style; copyright TODO placeholder (`:2`,
  self-noted `:11-12`); protected-clocks rationale (`:88-89`) is
  overbroad — upstream lists only 3 protected IDs
  (`msm8998.dtsi:840-842`: AGGRE2_SNOC_NORTH_AXI, SSC_XO,
  SSC_CNOC_AHBS_CLK), though the hypervisor-ROI comment there supports
  caution in general.
- **No detach/activate handling** (informational): matches all other
  fdt clock providers; suspend/resume clock state is the consumer's
  responsibility.

---

## Verified correct

- **Branch table** (`kernel/qc8998gcc.c:187-199`): all 8 entries exact
  vs Linux — gated UARTs 51/52/53 → `0x1a004/0x1c004/0x1e004` BIT0,
  68/69/70 → `0x27004/0x29004/0x2b004` BIT0 (enable==halt,
  BRANCH_HALT); voted AHB 37 → `0x52004` BIT17, 54 → `0x52004` BIT15
  (halt regs `0x17004`/`0x25004` VOTED, correctly not used for
  enable). No hwcg bits on these branches in Linux data.
- **RCG programming** (`:154-178,208-247,326-400`): cmd_rcgr offsets
  `0x1a00c/0x1c00c/0x1e00c`, `0x2700c/0x2900c/0x2b00c` ✓; layout
  CMD+0/CFG+4/M+8/N+0xc/D+0x10 ✓ (`clk-rcg2.c:26-47`); M=`m`,
  N=`~(n-m)`, D=`~clamp(n, m, 2(n-m))` masked to 16 bits ✓
  (`__clk_rcg2_configure_mnd`:517); dual-edge MODE iff `n && m!=n` ✓;
  SRC_SEL from `gcc_parent_map_0` (XO=0, GPLL0_OUT_MAIN=1) ✓;
  pre-divider `2h-1` encodings all correct incl. half-integers
  (h=12.5→24, h=9.5→18); UPDATE set-preserve + 500×1µs poll → EBUSY ✓
  (`update_config`:114). All 15 freq entries match
  `ftbl_blsp1_uart1_apps_clk_src` exactly (freq/src/h/m/n), shared by
  all six UART SRCs in Linux.
- **Freq cache semantics (new code)**: rate is cached only after
  successful programming (`:504-508`) — the old cache-only lie is
  gone; SRC and gated IDs sharing a slot (`:306-324`) correctly
  mirrors Linux CLK_SET_RATE_PARENT propagation. Remaining caveats
  are H2/M4/M5 above.
- **IDs/slots**: NUM_CLKS=190 (`:150`) matches dt-bindings max 189 and
  Linux `ARRAY_SIZE` desc; SRC 12-14/27-29 and gated 51-53/68-70 slot
  mapping (`:313-324`) exact.
- **Window size**: `QCGCC8998_MIN_SIZE 0x52008` (`:152`) exactly covers
  the vote register; stock reg `0x100000/0xb0000` fits. Busy-poll uses
  `DELAY` with `<machine/cpu.h>` included (`:142`).
- **Match**: both `"qcom,gcc-msm8998"` (upstream) and
  `"qcom,gcc-8998-v2"` (stock, `research/c9-hw-data.md:41`) (`:408-409`).
- **Attach validation**: no-reg / `#clock-cells!=1` / small window /
  map failure all print and return unregistered (`:420-440`).
- **Bounds**: post-xlate `id >= NUM_CLKS` rejected in get/set/enable
  (`:473,491,523`); `cells[0]` deref is safe because registration is
  gated on `#clock-cells==1` and ofw_clock slices by the provider's
  cell count.
- **Refcount balanced paths**: see M1 truth table — 0→1 programs,
  intermediate holds, 1→0 clears, for both branch bit and ROOT_EN
  (modulo H1's SRC-path split).
