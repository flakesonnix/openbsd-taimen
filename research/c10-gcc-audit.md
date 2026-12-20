# C.10 GCC audit — `kernel/qc8998gcc.c` stage-2 RCG + hashed-ID translation (READ-ONLY)

Tags: **[verified-source]** = checked line-by-line in a fetched source;
**[verified-code]** = read in the driver snapshot; **[hypothesis]** =
plausible but not proven from sources; **[unknown]** = no source available
in this audit. No driver code was edited.

## Snapshot / provenance caveat (read first)

- The driver does **not exist on `main`** (HEAD `2f6a375`): no
  `kernel/qc8998gcc.c` there. It exists only on branch
  `c9-qualcomm-drivers` tip `c40cf0d695a6bf7afcfbac9c9269b9a2fb1814a1ddf4eff81a81ddec71bfb0df`
  ("Phase C.9: Qualcomm GCC/TLMM/UARTDM-tty drivers"), 588 lines,
  sha256 `e82f003690725dfd698c5c8fd6b0259eb016360f6e08446984e5786a2bb3c01c`.
  All `kernel/qc8998gcc.c:NNN` below refer to that snapshot (extracted
  read-only via `git show`; byte-identical copy at `/tmp/opencode/pr1/kernel/qc8998gcc.c`).
  **[verified-code]**
- The earlier C.9 review (`research/c9-gcc-review.md` on that branch)
  audited an intermediate snapshot (sha256 `612d4585…`, 381→588 lines
  during review) in which `0x1e1965a3` mapped to **68**. The current
  snapshot already contains the fix (`:298` → 69) but stale comments
  remain (finding L1). Audit against the wrong snapshot will
  re-report a fixed bug. **[verified-source/code]**

References fetched raw for this audit (torvalds/linux `master` via
`raw.githubusercontent.com`, LineageOS `android_kernel_google_wahoo`
`lineage-17.1` for downstream; local copies in `/tmp/opencode_a1_c10/up/`):

| file | lines | sha256 (short) |
|---|---|---|
| `drivers/clk/qcom/gcc-msm8998.c` | 3388 | `b76f6094…` |
| `drivers/clk/qcom/clk-rcg2.c` | 1866 | `b173e0f4…` |
| `drivers/clk/qcom/clk-branch.c` | 200 | `d29259eb…` |
| `drivers/clk/qcom/clk-rcg.h` | — | `F` macro `:10` |
| `include/dt-bindings/clock/qcom,gcc-msm8998.h` | 316 | `2a37bb6f…` |
| `arch/arm64/boot/dts/qcom/msm8998.dtsi` | 3400 | `599a5345…` |
| downstream `include/dt-bindings/clock/msm-clocks-8998.h` | 524 | `67572895…` |
| downstream `arch/arm/boot/dts/qcom/msm8998.dtsi` | 3479 | `165e20cd…` |
| downstream `arch/arm/boot/dts/qcom/msm8998-blsp.dtsi` | 866 | `19fe1a8c…` |

OpenBSD 8.0 API checked in `/tmp/opencode_a1/src/sys/dev/ofw/ofw_clock.{h,c}`
and `sys/kern/subr_autoconf.c:448` (softc `M_ZERO`), `sys/arch/arm64/include/cpu.h:362`
(`DELAY(x)` = `delay(x)`).

## Verdict

| area | verdict |
|---|---|
| Hashed-ID translation (code) | **All 4 correct** in this snapshot — see table below. Comments at `:69`, `:289` still wrong (L1). |
| RCG cmd/cfg offsets per UART source | Correct (all 6). |
| SRC_SEL / MODE / prediv / M/N/D math | Correct; all 15 table entries reproduce exactly (numeric check, §Verified). |
| UPDATE poll semantics | Faithful to Linux `update_config()` (500×1µs, EBUSY). |
| ROOT_EN in `set_frequency` | Preserved (never touched) — matches Linux. ROOT_EN in `enable` deviates from Linux and is split-refcounted — **H1**. |
| Branch vote reg `0x52004` bits | Correct (BLSP1 BIT17, BLSP2 BIT15). |
| Refcount edge cases | Balanced paths correct; bare-disable and SRC-path unsafe — **H1/M1**. |
| Error paths (EBUSY) | HW left programmed, cache stale — **M3** (mirrors Linux). |
| Dummy IDs | Header-honest, runtime-silent — **M4**. |
| GPLL0-based rates | Accepted on unverified firmware state — **H2**. |

No CRITICAL code bug in this snapshot. The two HIGHs are latent
(no current consumer hits them: `qcuartdm` still never calls
`clock_enable` — `kernel/qcuartdm.c:321` on main, `:1172` on the c9
branch — and no in-tree DT references a UART SRC ID directly).

---

## Hashed-ID translation — verified per ID

Driver code: `kernel/qc8998gcc.c:294-304` (`qc8998gcc_xlate`).
Code is correct for all four; the mislabelled *comments* are findings.

### `0x1e1965a3 → 69` ✓ CORRECT (was 68 in the C.9-reviewed snapshot)

Three-way chain, all **[verified-source]**:

1. Downstream header defining the hashed values:
   `msm-clocks-8998.h:192` `#define clk_gcc_blsp2_uart2_apps_clk 0x1e1965a3`
   (cf. `:191` `clk_gcc_blsp2_uart1_apps_clk 0x8c3512ff`,
   `:193` `clk_gcc_blsp2_uart3_apps_clk 0x382415ab`).
2. Downstream (wahoo-tree) DT, same node/address:
   `ds-msm8998.dtsi:615-621`
   `uartblsp2dm1: serial@0c1b0000 { clocks = <&clock_gcc
   clk_gcc_blsp2_uart2_apps_clk>, <&clock_gcc clk_gcc_blsp2_ahb_clk>; }`
   and the HS sibling at `0xc1b0000`,
   `ds-msm8998-blsp.dtsi:793` `blsp2_uart2_hs: uart@c1b0000 /* BLSP2 UART2 */`
   with `clk_gcc_blsp2_uart2_apps_clk` at `:815`.
   Shipped taimen base DT carries the identical raw cells
   `<0x3e 0x1e1965a3 0x3e 0x8f283c1d>` at `serial@0c1b0000`
   (`research/c9-hw-data.md:126-127` on the c9 branch).
3. Upstream DT/bindings for the same hardware:
   `msm8998.dtsi:2553-2558` `blsp2_uart1: serial@c1b0000 { clocks =
   <&gcc GCC_BLSP2_UART2_APPS_CLK>, <&gcc GCC_BLSP2_AHB_CLK>; }` —
   the node *label* says "uart1" but the clock is UART2.
   `qcom,gcc-msm8998.h:77-79`: UART1=68, **UART2=69**, UART3=70.

"DM1" is the first UARTDM instance; the hardware block at
`0xc1b0000` is UART2 (UART1 is the HS block at `0xc1af000`,
`ds-msm8998-blsp.dtsi:756`). The label misled the original mapping
and still misleads two comments (`:69`, `:289`, see L1) and
`kernel/qcuartdm.c:24,38,87-88` ("BLSP2 UART1 … serial@0c1b0000") —
outside this file, noted for the parent.

Consequence if 68 were used: branch `0x27004` (UART1) and RCG slot 3
instead of `0x29004`/slot 4. In this snapshot `:298` returns 69, and
branch/slot tables (`:193-195`, `:321`) are correct, so the
translation is right.

### `0x8f283c1d → 54` ✓ CORRECT

`msm-clocks-8998.h:178` `clk_gcc_blsp2_ahb_clk 0x8f283c1d`;
`qcom,gcc-msm8998.h:63` `GCC_BLSP2_AHB_CLK 54`;
upstream `gcc-msm8998.c:1744` (`gcc_blsp2_ahb_clk`): enable
`0x52004` `BIT(15)`, halt `0x25004` `BRANCH_HALT_VOTED` — matches
driver `:198 {54, 0x52004, 1U<<15}` and `:299`. **[verified-source]**

### `0xc3298bd7 → 53` ✓ CORRECT

`msm-clocks-8998.h:177` `clk_gcc_blsp1_uart3_apps_clk 0xc3298bd7`;
`qcom,gcc-msm8998.h:62` `GCC_BLSP1_UART3_APPS_CLK 53`;
downstream `ds-msm8998-blsp.dtsi:717,739-740`
(`blsp1_uart3_hs: uart@c171000` clocks = core `clk_gcc_blsp1_uart3_apps_clk`
+ `clk_gcc_blsp1_ahb_clk`); upstream `msm8998.dtsi:2298-2303`
(`blsp1_uart3: serial@c171000`, `GCC_BLSP1_UART3_APPS_CLK` = 53);
shipped taimen BT node `uart@c171000` cells
`<0x3e 0xc3298bd7 0x3e 0x8caa5b4f>` (`c9-hw-data.md:172`).
Driver `:300` → 53, branch `:191 0x1e004 BIT0` matches upstream
`gcc-msm8998.c:1726`. **[verified-source]**

### `0x8caa5b4f → 37` ✓ CORRECT

`msm-clocks-8998.h:162` `clk_gcc_blsp1_ahb_clk 0x8caa5b4f`;
`qcom,gcc-msm8998.h:46` `GCC_BLSP1_AHB_CLK 37`;
upstream `gcc-msm8998.c:1448` (`gcc_blsp1_ahb_clk`): enable
`0x52004` `BIT(17)`, halt `0x17004` `BRANCH_HALT_VOTED` — matches
driver `:197 {37, 0x52004, 1U<<17}` and `:301`. **[verified-source]**

### Coverage gap (by design — note only)

Only these 4 hashed cells are translated (`:294-304`). Every other
stock hashed cell passes through `id >= 190` → get=0 / set=EINVAL /
enable no-op (`:473,491,523`). That includes the remaining gated
UART cells (`clk_gcc_blsp2_uart1_apps_clk 0x8c3512ff → 68`,
`clk_gcc_blsp1_uart2_apps_clk 0xf8a61c96 → 52`,
`clk_gcc_blsp2_uart3_apps_clk 0x382415ab → 70`,
`clk_gcc_blsp1_uart1_apps_clk 0xc7c62f90 → 51`; `msm-clocks-8998.h:175-176,191-193`)
and all hashed `*_apps_clk_src` cells (`:123-125,138-140`).
The two intended taimen consumers (console `uartblsp2dm1`, BT
`blsp1_uart3_hs`) are covered. **[verified-source]**

---

## Verified correct

### Register offsets (RCG cmd/cfg per UART source) **[verified-source]**

Driver `:208-210`: `0x1a00c, 0x1c00c, 0x1e00c, 0x2700c, 0x2900c, 0x2b00c`.
Upstream `gcc-msm8998.c`: `blsp1_uart{1,2,3}_apps_clk_src`
`cmd_rcgr` at `:674,688,702`; `blsp2_uart{1,2,3}` at `:884,898,912` —
identical, `mnd_width=16, hid_width=5, gcc_parent_map_0`, all sharing
`ftbl_blsp1_uart1_apps_clk_src` (`:654`). Gated branch enable regs
are `cmd_rcgr − 8` (`0x1a004…0x2b004`, driver `:189-195`): upstream
`:1690,1708,1726,1986,2004,2022`, all `enable_reg == halt_reg`,
`BIT(0)`, `BRANCH_HALT`, `CLK_SET_RATE_PARENT` — driver comment
`:206` and slot sharing (`:306-324`) are accurate.

Layout from `clk-rcg2.c:26-47`: CMD `+0x0`, CFG `+0x4`, M `+0x8`,
N `+0xc`, D `+0x10` — driver `:162-167` identical. CMD bits
UPDATE 0 / ROOT_EN 1 / DIRTY 4-7 / ROOT_OFF 31; CFG SRC_DIV shift 0,
SRC_SEL `(0x7<<8)`, MODE `(0x3<<12)`, DUAL_EDGE `(0x2<<12)`,
HW_CLK_CTRL `BIT(20)` — driver `:168-175` identical.

### SRC_SEL / MODE / prediv / M/N/D field math **[verified-source + numeric]**

- Parent map: `gcc_parent_map_0` = XO cfg 0, GPLL0_OUT_MAIN cfg 1,
  PLL0_EARLY_DIV cfg 6 (`gcc-msm8998.c:399-403`). Driver
  `:177-178` (XO=0, GPLL0=1) correct; SRC_SEL written as
  `(src<<8) & (0x7<<8)` (`:394`), Linux `clk-rcg2.c:503-512`.
- Pre-div: Linux `F(f,s,h,m,n)` macro itself encodes the register
  value `2*h−1` (`clk-rcg.h:10`); `convert_to_reg_val`
  (`clk-rcg2.c:159-163`) is the same transform for the calc path.
  Driver table (`:231-247`) prediv values verified entry-by-entry
  against `ftbl_blsp1_uart1_apps_clk_src:654-670`: h=1→1, 5→9,
  15→29, 12.5→24, 10→19, 9.5→18 — all exact.
- M/N/D: Linux `__clk_rcg2_configure_mnd` (`clk-rcg2.c:517-562`):
  M=`m`, N=`~(n−m)`, D=`~clamp(n, m, 2(n−m))`, all masked to
  `BIT(mnd_width)−1` = 0xffff, upper bits preserved via
  `regmap_update_bits`. Driver `:371-388` is the same RMW. Bypass
  (`n==0`): Linux skips M/N/D writes and clears MODE; driver
  `:371,395-396` same. Dual-edge MODE iff `mnd_width && n && m!=n`
  (`clk-rcg2.c:553`) = driver `:395`. HW_CLK_CTRL cleared unless
  `rcg->hw_clk_ctrl` (no UART RCG sets it; `clk-rcg2.c:550-558`) =
  driver `:391-392`. CFG mask cleared = SRC_DIV|SRC_SEL|MODE|
  HW_CLK_CTRL — same union as Linux (`:550` + `:511`).
- Numeric check (script, this audit): with XO=19.2MHz /
  GPLL0_OUT_MAIN=600MHz, `rate = parent × 2/(prediv+1) × m/n`
  (Linux `calc_rate`, `clk-rcg2.c:177-186`) reproduces all 15
  upstream freqs exactly (63157895 within 1 Hz rounding).
  The M/N/D clamp never triggers for any table entry
  (`d=n` always within `[m, 2(n−m)]`), so driver clamp order
  (`:379-384`) is dead-but-harmless for this table.
- `set_frequency` exact-match-only (`:496-512`) vs Linux CEIL
  floor/ceil search (`clk-rcg2.c:620-640`): documented difference,
  fine for ofw_clock consumers passing table rates. **[verified-code]**

### UPDATE poll semantics **[verified-source]**

Linux `update_config()` (`clk-rcg2.c:114-137`): `regmap_update_bits`
set CMD UPDATE (preserving other CMD bits), then poll: read, if
clear return 0, else `udelay(1)`, 500 iterations, then `-EBUSY`.
Driver `qc8998gcc_rcg_update` (`:333-348`): `HSET4` UPDATE, poll
500× (`DELAY(1)` = arm64 `delay()`, `cpu.h:362`), `EBUSY` on
timeout — structurally identical, counts identical.
`set_frequency` path never touches ROOT_EN (`:361-400` writes only
M/N/D/CFG/UPDATE) — same as Linux `clk_rcg2_configure`
(`clk-rcg2.c:580-598`), and `clk_rcg2_ops` has no enable/disable
at all (`:801-812`), so Linux also programs rates on
root-off RCGs. **[verified-source/code]**

### Branch vote register `0x52004` **[verified-source]**

BLSP1_AHB BIT17 / BLSP2_AHB BIT15 at `0x52004`, halt regs
`0x17004`/`0x25004` `BRANCH_HALT_VOTED` — driver `:196-198` exact
vs `gcc-msm8998.c:1448,1744`. Adjacent votes in the same word
(BLSP*_SLEEP BIT16/BIT14, BOOT_ROM BIT10, BIMC BIT22) are preserved
by the driver's RMW (`:267-270`) in the single-threaded case.

### IDs, slots, window, match, attach **[verified-source]**

- `NUM_CLKS 190` (`:150`): bindings max ID 189
  (`qcom,gcc-msm8998.h:198` `GCC_MSS_Q6_BIMC_AXI_CLK 189`), Linux
  `num_clks = ARRAY_SIZE(...)` (`gcc-msm8998.c:3329`).
  SRC 12-14/27-29, gated 51-53/68-70 (bindings `:18-33,60-79`;
  slot map `:313-324`) exact.
- `MIN_SIZE 0x52008` (`:152`) exactly covers vote reg `0x52004+4`;
  stock/upstream reg `<0x100000 0xb0000>` (`msm8998.dtsi:819-826`;
  shipped DT same, `c9-hw-data.md` §1).
- Match strings (`:408-409`): upstream `"qcom,gcc-msm8998"` ✓,
  stock `"qcom,gcc-8998-v2"` ✓. (Plain downstream
  `"qcom,gcc-8998"`, `ds-msm8998.dtsi:925`, is not matched — but
  the `-v2` variant `ds-msm8998-v2.dtsi:320` is what shipped
  taimen carries. Low, L2.)
- Attach validation (`:420-440`): no-reg / `#clock-cells!=1` /
  small window / map failure all print and return unregistered.
  Softc is `M_ZERO` (`subr_autoconf.c:448`), so `sc_branch_count`
  zero-init and `cd_set_parent==NULL` (`:458-462` never assigns)
  are guaranteed, not bugs. OFW slicing (`ofw_clock.c:126-138`)
  makes `cells[0]` deref safe after the `#clock-cells==1` gate.

---

## Findings by severity

### CRITICAL

None in this snapshot. (The C.9 C1 hashed-ID bug is fixed in code;
see L1 for the leftover comments.)

### HIGH

#### H1. ROOT_EN refcounted on the gated path only; SRC-direct enable/disable fights it **[verified-code]**

`kernel/qc8998gcc.c:543-566` (gated branch IDs: provider refcount,
ROOT_EN set on 0→1 before the branch bit, cleared on 1→0 after it)
vs `:570-586` (SRC IDs 12-14/27-29: unconditional ROOT_EN
set/clear, no count; author notes this at `:573`).

Failure sequences (simulated against the code):
(a) gated enable (count=1, ROOT_EN=1) → SRC disable → ROOT_EN=0,
clock dead while the gated holder believes it holds it;
(b) SRC enable (ROOT_EN=1, branch=0 — output at the RCG root but
the gated branch never opened, so a peripheral consumer sees
nothing) → gated enable+disable → final gated disable clears
ROOT_EN the SRC user still expects.
Also diverges from Linux, where `clk_rcg2_ops` has no
enable/disable (`clk-rcg2.c:801-812`) and root state is only ever
toggled by `clk_rcg2_set_force_enable` (`:1322-1347`, which also
polls ROOT_OFF — the driver never polls ROOT_OFF, `:543-566`).

Latent today: no upstream DT node references a UART SRC ID
(grep of fetched `msm8998.dtsi`: none; consumers use gated+AHB,
e.g. `:2298-2311,2553-2558`), stock hashed SRC cells are not
translated (see coverage gap), and `qcuartdm` calls no clock API
yet. Fix direction (not applied): one ROOT_EN count per slot
shared by both paths, or make SRC enable a no-op like Linux.

#### H2. GPLL0-based rates accepted on an unverified firmware assumption **[verified-code / unknown HW state]**

14 of 15 table entries select `SRC_GPLL0` (`:232-246`); the
600 MHz GPLL0_OUT_MAIN design rate is verified (table arithmetic
above; downstream `gpll0` `.rate = 600000000` in the local
downstream-gcc8998 copy — secondary source, not re-fetched raw
this audit). But the driver never enables or reads back GPLL0
(enable reg `0x52000` BIT0, `gcc-msm8998.c:35-42`): if GPLL0 is
off or at another rate at handoff, `set_frequency` returns 0 and
caches the nominal rate (`:504-508`) while hardware produces
nothing or the wrong rate. Documented in-header (`:106-113`) and
stable once firmware state holds (GPLL0 cannot be turned off
through this provider — its enable is a dummy no-op, `:587`) —
but firmware GPLL0 state at ABL handoff is **[unknown]**
(`c9-hw-data.md` §7 "clock state at handoff [UNKNOWN]").
Cheapest hardening: check `0x52000` BIT0 before accepting GPLL0
entries.

### MEDIUM

#### M1. Bare disable clears a firmware/foreign-held bit **[verified-code]**

`:554-566`: disable with count==0 stays 0 and still executes
`HCLR4`. Balanced paths verified correct (0→1 programs, holds
don't reprogram, 1→0 clears). But `clock_disable_all()`
(`ofw_clock.h:52-56` → `ofw_clock.c:237-244`, idx=−1 disables
*every* clock on the node) on a consumer that never enabled (or a
detach path) silently kills the clock for a correctly-refcounted
second holder — worst case the shared BLSP AHB votes (37/54).
Intentional per `:535-536` (needed to ever turn off a
firmware-left-on clock) and forced by the API (no
ownership/count callback, `ofw_clock.h:21-32`); keep the comment,
consumers must pair strictly. Count cannot go negative to record
debt. **[verified-source]**

#### M2. No locking around RMW + refcount; shared vote register **[verified-code / hypothesis]**

`HSET4/HCLR4` (`:264-270`), counts (`:553-556`), freq cache
(`:508`), and RCG sequences (`:371-399`) are unguarded; the
softc has no lock. IDs 37/54 share `0x52004` (`:197-198`):
concurrent SMP enable of BLSP1_AHB + BLSP2_AHB can lose one vote
bit (both RMW the same word); concurrent `set_frequency` on one
RCG can interleave M/N/D/CFG/UPDATE. Same pattern as in-tree
providers (`ofw_clock.c` itself has no lock), but the shared
vote word + provider refcount make the window observable here.
Requires concurrent callers (tty open/ioctl vs attach) —
**[hypothesis]** for reachability, **[verified-code]** for absence
of any lock. Also: driver reads CFG *after* writing M/N/D
(`:390`) where Linux reads CFG first and carries it in a local
(`clk-rcg2.c:580-597`) — only matters under such concurrency.

#### M3. EBUSY on RCG update leaves HW programmed, cache stale **[verified-code]**

`:371-399` writes M/N/D and CFG *before* the UPDATE poll
(`:338-348`). On timeout the shadow registers hold the new
config (and UPDATE may still be pending — hardware may latch it
after the caller was told EBUSY) while `sc_uart_freq` keeps the
old/XO value (`:504-508`), so `get_frequency` (`:478-480`)
diverges from HW. This mirrors Linux (`clk_rcg2_configure`
writes CFG then `update_config` can fail `-EBUSY`,
`clk-rcg2.c:580-598`), so it is upstream-faithful; the header
(`:105`, "rate not cached") omits the HW side effect. Contrast
the size-check EINVAL (`:368-369`), which correctly fires before
any write. **[verified-source/code]**

#### M4. Dummy enable is runtime-silent for all other IDs **[verified-code]**

`:587` (IDs <190) and `:523-524` (IDs ≥190): a consumer of any
other clock (QUP, SDCC, USB, GPLL*) gets no error and possibly
no clock. The header is honest (`:86-93` "pragmatic, not
correct"), and `cd_enable` is `void` in the API
(`ofw_clock.h:27`, `ofw_clock.c:111-124`), so the provider
*cannot* return an error — but a one-time `printf` is possible.
Asymmetry trap: the same IDs return `get=0` (`:477`) /
`set=EINVAL` (`:495`) while enable pretends success. Severity is
latency for future consumers, not the current UART path.

#### M5. Attach XO lookup is dead on stock DT; get-default is unverified readback **[verified-source]**

`:450-452,478-480`. Comment `:443-445` claims ofw_clock resolves
`"xo"` on Android DTs, but the stock GCC node has **no**
`clocks`/`clock-names` at all (`c9-hw-data.md` §1), so
`OF_getindex` fails (`ofw_clock.c:174-176`) and this always falls
back to 19.2 MHz on taimen; upstream it can also lose the race
against a provider that does not exist in OpenBSD 8.0 (no rpmcc
driver in `/tmp/opencode_a1/src/sys/dev/fdt/` — grep empty;
`clock_get_frequency_cells` returns 0 for non-fixed-clock nodes,
`ofw_clock.c:58-74`). 19.2 MHz is the correct MSM8998 XO design
rate (P_XO table entry), so this is a documentation/robustness
issue, not a wrong-rate bug today — but the fallback is
load-bearing and unchecked. Related: returning XO for
never-programmed SRCs (`:480`) assumes RCGs sit at firmware
XO/div1 — **[unknown]** (`c9-hw-data.md` §7).

### LOW / NITS

- **L1. Stale hashed-ID comments (docs only, code fixed).**
  `:69` "GCC_BLSP2_UART1_APPS_CLK (68, taimen console UART…)" and
  `:289` "BLSP2 UART1 core 0x1e1965a3" still describe the pre-fix
  (wrong) mapping; `:298` code and its inline comment are correct.
  The same mislabel exists in `kernel/qcuartdm.c:24,38`. Fix
  comments when next touching the file; do not "fix" `:298` back.
  **[verified-code]**
- **L2. Match misses plain downstream spelling.**
  `:408-409` covers `"qcom,gcc-msm8998"` + `"qcom,gcc-8998-v2"`
  but not `"qcom,gcc-8998"` (`ds-msm8998.dtsi:925`). Shipped
  taimen carries `-v2`, so no taimen impact. **[verified-source]**
- **L3. No halt/ROOT_OFF polling on enable/disable.**
  `:543-566` vs Linux `clk_branch_wait` (`clk-branch.c:59-99`:
  200×1µs poll on enable for `BRANCH_HALT` and enabling-voted,
  `udelay(10)` on voted-disable, `-EBUSY` on stuck) and the
  ROOT_OFF poll in `clk_rcg2_set_force_enable`
  (`clk-rcg2.c:1336-1347`). A consumer touching UART regs
  immediately after `clock_enable` can race a still-halting
  branch. Documented (`:79-81`); usually sub-µs. **[verified-source]**
- **L4. Error-return convention.** `:347` EBUSY, `:369,492,495,512`
  EINVAL (positive). In-tree providers are mixed (amlclock
  returns `-1`, `amlclock.c:572,596`, and also `EINVAL` in other
  paths `:295,387`; qccpu returns `1`, `qccpu.c:214`; framework
  sentinel is `-1`, `ofw_clock.c:91,186,217`) and in-tree
  consumers test `!= 0` (`es8316ac.c:331-332`, `sximmc.c:469`),
  so positive errno works today; only a future `< 0` consumer
  would misread it. Low. **[verified-source]**
- **L5. `clock_register` can silently drop the provider.**
  `:456-463`: `printf("\n")` precedes `clock_register()`, which
  returns void and does nothing when `phandle==0`
  (`ofw_clock.c:35-38`). Stock phandle exists in base DT; runtime
  ABL numbering is **[unknown]**. Check phandle first.
- **L6. `sc_branch_count[8]` hardcodes the row count.**
  `:261` vs sizeof-derived `QCGCC8998_NBRANCHES` (`:200-201`):
  correct today (8 rows, `:187-199`), but growing the table past
  8 (the planned stage-3 per header `:92`) corrupts the softc
  tail. Same latent pattern: `sc_uart_freq[6]` (`:259`).
- **L7. Misc.** `rcg_update` printf lacks `dv_xname` (`:345`,
  bare `printf(": …")` at runtime); refcount increment unbounded
  (`:553`, INT_MAX overflow unreachable in practice); freq cache
  never invalidated, survives disable/enable, second consumer of
  a shared slot overwrites (`:508`); defensive size checks
  `:368,529,545-546,577` can never fire given `MIN_SIZE`
  (`:152`, attach `:429`) — and `:545` would silently skip
  ROOT_EN while still counting if ever reached; `:274` decl
  spacing, `cells` shadowing in attach (`:417,424`), copyright
  TODO (`:2`, self-noted `:11-12`); header rationale `:88-89`
  overbroad — upstream lists only 3 protected clocks
  (`msm8998.dtsi:840-842`).

---

## Unknowns (not resolvable from sources in this audit)

- Whether ABL/XBL leaves GPLL0 enabled at 600 MHz, and whether
  each UART RCG sits at XO/div1 with ROOT_EN=1 and branch on, at
  OpenBSD handoff — **[unknown]** (`c9-hw-data.md` §7); needs a
  runtime register probe. The driver's defaults assume yes.
- Whether CMD UPDATE completes while ROOT_OFF=1 on this hardware
  revision — Linux `set_rate` on disabled RCGs is
  **[verified-source]** behaviour, but the silicon latch timing
  is not in these sources.
- Reachability of the M2 races — depends on future consumers'
  call contexts; no lock exists **[verified-code]**, concurrency
  is **[hypothesis]**.

## Bottom line for the parent

Code-level hashed translation, RCG offsets, field math, UPDATE
poll, and vote bits are all correct against fetched upstream +
downstream sources. Fix before wiring consumers, in order:
H1 (unify ROOT_EN counting), H2 (gate GPLL0 entries on GPLL0
state), then M1/M2 if multiple consumers are expected. L1
comments should be corrected in the same commit that carries
this branch to main — and note the driver currently lives only
on `c9-qualcomm-drivers` (`c40cf0d`), not on `main`.
