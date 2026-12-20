# C.10 — UARTDM baud-rate / clock calculation verification (A9, read-only numerics)

Status: **READ-ONLY. No driver edits.** Owns only this file.
Method: independent recomputation in Python 3 (integer + `Fraction`
arithmetic; script in Appendix A, output quoted inline). Nothing below
is copied from a prior agent's arithmetic without re-deriving it;
prior findings are cited only as claims to check.

## 0. Snapshots under test — read this first

Two different `qcuartdm.c` exist in this repo and "current param()
behaviour" is only meaningful for one of them:

| Snapshot | `param()` exists? | Baud behaviour |
|---|---|---|
| `main` @ `2f6a375` (`kernel/qcuartdm.c`, working tree) | **No** — console-only v0, `DV_DULL`, TODO at `:361-371` | Never touches CSR/MR1/MR2; `sc_conspeed = stdout_speed ?: B115200` (`:344`). No tty surface, so nothing to `EINVAL`. |
| `c9-qualcomm-drivers` @ `c40cf0d` (`kernel/qcuartdm.c`, `git show`) | **Yes** — tty wedge, `qcuartdm_param()` at `:681` | This is the snapshot §§4–5 analyse. All `qcuartdm.c:<line>` below are **c9-branch** lines unless marked "main". |

Likewise `kernel/qc8998gcc.c` in §5 is the **c9-branch** file (588
lines, stage-2 RCG programming); it does not exist on `main`.
Linux references fetched fresh for this pass:
`drivers/tty/serial/msm_serial.c` (`msm_baud_map` table +
`msm_find_best_baud`/`msm_set_baud_rate`),
`drivers/clk/qcom/gcc-msm8998.c` (`ftbl_blsp1_uart1_apps_clk_src:654`),
`drivers/clk/qcom/clk-rcg2.c` (`calc_rate`, `convert_to_reg_val`,
`__clk_rcg2_configure_mnd`). OpenBSD `B*` list from
`sys/sys/termios.h` (`B50…B230400`, incl. `B7200/B14400/B28800/B76800`).

**Headline results**

1. A15's `+30.21 %` at 115200 / 19.2 MHz / div 8 is **arithmetically
   correct** — but only under the Linux *prescaler-code* model, and
   only because the search never considers div 12 at a fixed clock
   (§2). The plain-divisor models give −0.20 % / +4.17 % and are the
   wrong programming model (§2.2).
2. At a fixed 19.2 MHz source **no** prescaler entry makes 115200
   (or any standard baud except a −2.34 % near-miss at B76800).
   Firmware at 115200 therefore cannot have a 19.2 MHz core clock
   under this model — the "19.2 MHz source" assumption in both
   snapshots' headers is inconsistent with the proven 115200
   console (§3). Exact firmware combos exist at other ftbl sources.
3. `param()` (c9): of all OpenBSD `B*`, only **B115200 passes**
   (firmware CSR kept, no write) and **B76800 wrongly programs**
   (integer-truncation leak, true error −2.34 % > the stated 2 %).
   Everything else `EINVAL`; B0 is format-only (§4).
4. qc8998gcc stage-2 table: **14 of 15 entries exact**; the
   63157895 entry is the rounded value of 600 MHz·2/19 =
   63157894.74 Hz (+0.26 Hz). All entries scale linearly if the
   assumed XO/GPLL0 parents are wrong (§5).

---

## 1. Linux `msm_baud_map` prescaler table at two source clocks

Model (Linux `msm_set_baud_rate`, `msm_serial.c`): CSR (write-only,
offset `0x08`, aliased with SR read) holds a **code**, not a divisor.
Effective baud = `core_clock / divisor / 16`. The c9 driver's
`qcuartdm_baud_table[]` (`kernel/qcuartdm.c:472-487`, c9) is
row-for-row identical to Linux `msm_baud_map` — verified by direct
comparison, 16/16 rows (divisor, code, rxstale).

Achievable bauds at the two sources the task asks for
(`baud = freq / (16·divisor)`, exact rationals shown):

| divisor | CSR code | rxstale | @19.2 MHz | @14.7456 MHz |
|---:|---:|---:|---:|---:|
| 1 | `0xff` | 31 | 1200000 | 921600 |
| 2 | `0xee` | 16 | 600000 | 460800 |
| 3 | `0xdd` | 8 | 400000 | 307200 |
| 4 | `0xcc` | 6 | 300000 | 230400 |
| 6 | `0xbb` | 6 | 200000 | 153600 |
| 8 | `0xaa` | 6 | 150000 | **115200** |
| 12 | `0x99` | 6 | 100000 | 76800 |
| 16 | `0x88` | 1 | 75000 | 57600 |
| 24 | `0x77` | 1 | 50000 | 38400 |
| 32 | `0x66` | 1 | 37500 | 28800 |
| 48 | `0x55` | 1 | 25000 | 19200 |
| 96 | `0x44` | 1 | 12500 | 9600 |
| 192 | `0x33` | 1 | 6250 | 4800 |
| 384 | `0x22` | 1 | 3125 | 2400 |
| 768 | `0x11` | 1 | 1562.5 | 1200 |
| 1536 | `0x00` | 1 | 781.25 | 600 |

Work shown for 14.7456 MHz: `14745600 / 16 = 921600`, and every table
divisor divides 921600 exactly (921600/1536=600 … 921600/1=921600),
so the whole column is integral — 14.7456 MHz is the canonical
"brick" UART clock, which is exactly why it is in the GCC ftbl (§5).
At 19.2 MHz: `19200000/16 = 1200000`; only divisors 768/1536 leave a
fraction (781.25, 1562.5). Note the c9 driver truncates in C
(`freq/div/16`, `qcuartdm.c:510`), computing 781 and 1562 for those
two rows; the true hardware rates are the rationals above. This
matters only for the two lowest rows and never changes a verdict.

Linux does **not** stop at a fixed source: `msm_find_best_baud`
calls `clk_round_rate()` and, whenever the next table divisor
exceeds `DIV_ROUND_CLOSEST(target, 16·baud)`, raises the core-clock
target to the next achievable rate and restarts the scan. The c9
driver replicates the scan but **not** the clock-raising (fixed
`QCUARTDM_SRC_FREQ 19200000`, `qcuartdm.c:213` c9) — that omission
is the entire story of §4.

## 2. The 115200 / 19.2 MHz case: verifying A15's +30.21 %

### 2.1 Prescaler model (the one Linux and the driver program)

```
ideal divisor  = 19200000 / (16 · 115200) = 125/12 = 10.4167
driver ideal   = DIV_ROUND_CLOSEST = (19200000 + 8·115200)/(16·115200)
               = 20025600/1843200 → 10        (integer division)
scan considers divisors ≤ 10: 1, 2, 3, 4, 6, 8
best by |result − baud|:  div 8 → 19200000/(8·16) = 150000
error = (150000 − 115200)/115200 = +30.2083 %   ✓ A15 verified
```

Unrestricted nearest entry at the same fixed clock would be div 12
(`0x99`) → 100000, −13.1944 % — closer, but **excluded by the scan**
(12 > ideal 10). The scan is one-sided: it can only pick a divisor
≤ ideal, i.e. a result ≳ target. Linux escapes this only by raising
the clock (§1); at fixed 19.2 MHz the driver cannot, so +30.21 % is
its honest best. The same +30.2083 % repeats for B9600, B19200,
B38400, B57600, B230400, B2400, B4800, B28800 and B600 at 19.2 MHz
because each has `ideal/largest-table-divisor-≤-ideal = 125/96`
(e.g. 9600: ideal 125, pick 96; 115200: 125/12, pick 8;
125/96 = 10.4167/8). It is an artefact of the 19.2 MHz base, not ten
independent coincidences.

### 2.2 Plain-divisor models (what A15/the test plan considered, and why they lose)

| Model | Computation | Result | Error |
|---|---|---:|---:|
| Plain, no 16× | CSR := round(19200000/115200) = round(166.67) = 167; baud = 19200000/167 | 114970.06 | −0.20 % |
| Plain, with 16× | CSR := round(19200000/(16·115200)) = round(10.4167) = 10; baud = 19200000/(16·10) | 120000 | +4.17 % |

Both are arithmetically prettier than +30.21 %, and both are
**category errors** under the Linux model: they treat the CSR
register content as a divisor *number*, when the hardware content
is a prescaler *code* (`0xff, 0xee, …, 0x00`). 167 (`0xa7`) and 10
(`0x0a`) are not codes Linux ever emits; what the UARTDM hardware
does with an arbitrary CSR value is a TRM question this repo has not
verified **[VERIFY against UARTDM TRM before ever writing one]**.
Linux `msm_set_baud_rate` writes `entry->code`; the c9 driver copied
the table, not the plain model. Conclusion: A15's +30.21 % is the
correct statement *of the prescaler model's* failure at fixed
19.2 MHz, and the plain models' −0.20 % is not an available
alternative — it describes a register that does not exist.

## 3. What firmware plausibly left in CSR/IPR at ABL handoff

Premise (given, and consistent with the repo): stock taimen cmdline
carries `console=ttyMSM0,115200,n8` (`research/bootloader-analysis.md:93`,
`docs/getting-started.md:134`), and the SHIM-era polled TX at
115200n8 works on hardware assumptions documented in `boot/uart.c`.
So at handoff the wire rate **is** 115200. Under §1's model,
`source = 16 · 115200 · divisor = 1843200 · divisor`. Checking each
divisor against every source in the qc8998gcc ftbl (§5):

| divisor | CSR | rxstale→IPR | source needed | in GCC ftbl? |
|---:|---:|---:|---:|---|
| 1 | `0xff` | 31 | 1843200 | no |
| 2 | `0xee` | 16 | **3686400** | **yes** |
| 3 | `0xdd` | 8 | 5529600 | no |
| 4 | `0xcc` | 6 | **7372800** | **yes** |
| 6 | `0xbb` | 6 | 11059200 | no |
| 8 | `0xaa` | 6 | **14745600** | **yes** |
| 12 | `0x99` | 6 | 22118400 | no |
| 16 | `0x88` | 1 | 29491200 | no |
| 24 | `0x77` | 1 | 44236800 | no |
| 32 | `0x66` | 1 | **58982400** | **yes** |
| 48–1536 | … | 1 | ≥88473600 | no (above ftbl max) |

(IPR column: the DM encoding `(rxstale & 0x1f) | (0xffffff80 &
(rxstale << 2))` reduces to `IPR = rxstale` for every table row,
since `rxstale ≤ 31 ⇒ rxstale<<2 ≤ 124 < 128` clears the MSB mask.
This holds for both Linux and the c9 driver at `qcuartdm.c:526-528`.)

**Impossibility proof for the "19.2 MHz source" story:**
`19200000/(16·115200) = 125/12 ∉ {table divisors}`, and the four
exact sources above are all GPLL0-derived ftbl rates, *not* XO.
Therefore at most one of {core source = 19.2 MHz, CSR = prescaler
code} can be true at ABL handoff if the wire rate is 115200. The
headers in both snapshots assert the first conjunct
(main `kernel/qcuartdm.c:37-40` "from its 19.2MHz source";
c9 `qcuartdm.c:47-55`), so under the Linux model that assertion —
not the 115200 premise — is the one to drop. The c9 GCC driver's
companion claim that ABL leaves the UART at "XO/div1"
(`kernel/qc8998gcc.c` header, c9) is likewise impossible for
115200: XO/div1 with any code gives Table §1's 19.2 MHz column,
which has no 115200 row.

**Plausible firmware states** (four exact combos; ranked by
argument, not by repo evidence — ABL's actual choice is
**[VERIFY]**, see below):

1. `(3686400, div 2, CSR 0xee, IPR 16)` — my primary candidate.
   It is the first exact hit of Linux's own search: the smallest
   ftbl rate ≥ 16·115200, giving divisor 2 and an exact result on
   the first probe (reproduced by simulating `msm_find_best_baud`
   with CEIL `clk_round_rate` over the ftbl — §4.2). Lowest power,
   minimal clock. If ABL (EDK2) implements anything resembling the
   Linux "round clock up, then divide" logic, it lands here.
2. `(14745600, div 8, CSR 0xaa, IPR 6)` — the canonical-UART-clock
   choice a hardcoded bootloader table would most likely contain
   (14.7456 MHz = 115200 × 128; §1's integral column). Plausible
   for fixed-table ABL code.
3. `(7372800, div 4, CSR 0xcc, IPR 6)` — equally exact, equally
   canonical (×64). No argument separates it from #2 except taste.
4. `(58982400, div 32, CSR 0x66, IPR 1)` — exact but burns a
   ~59 MHz clock to make a 115200 console; implausible for ABL.

**How to settle it on hardware (HW1 probe, no guessing needed):**
CSR at `0x08` is write-only (read returns SR), so firmware CSR
cannot be read back directly. But (a) **IPR at `0x18` is readable**
pre-`param()` — 16 ⇒ combo 1, 6 ⇒ combo 2 or 3, 1 ⇒ combo 4 (under
the Linux encoding); (b) the console UART's GCC RCG
(CFG/M/N/D, `cmd_rcgr` — whichever BLSP2 slot actually clocks
`serial@0xc1b0000`; slot identity is itself disputed upstream vs
downstream, cf. `research/c9-gcc-review.md` C1) is readable and
gives the source directly; (c) a baud measurement on the wire
confirms 115200. Record all three before any GDSC/RCG-touching
driver lands. Until then, any code that *assumes* a specific
firmware source (including `QCUARTDM_SRC_FREQ`) is assuming §3's
unproven conjunct.

## 4. `qcuartdm_param()` current behaviour per rate (c9 snapshot)

### 4.1 Algorithm as written (`qcuartdm.c:681-730`, c9)

1. `sc == NULL` → `ENXIO`. `c_ospeed < 0`, or `c_ispeed != 0 &&
   c_ispeed != c_ospeed` → `EINVAL` (before any HW write).
2. If `c_ospeed != 0`: `qcuartdm_baud_lookup(19200000, c_ospeed)`
   — ideal-`DIV_ROUND_CLOSEST`, scan divisors ≤ ideal in table
   order, `result = freq/div/16` (C truncation), keep min |diff|,
   break on exact; reject iff `bestdiff*100/baud > 2` (C integer
   division — the leak, §4.3). Hit ⇒ `baudprog = 0` (program).
3. Miss but `c_ospeed == B115200` ⇒ `baudprog = 1` (firmware CSR/IPR
   untouched). Other miss ⇒ `EINVAL`, HW untouched.
4. `baudprog == 0` only: write CSR code + IPR (`:727-730`).
   MR1/MR2 format, TFWR/RFWR, stale-rearm, CR enables are written
   **unconditionally** on every successful param (including the
   115200 open path) — see `research/c9-tty-review.md` B1c/B1e;
   baud registers are the only gated writes.
5. `c_ospeed == 0` (B0): step 2 skipped entirely (`baudprog` stays
   −1 ≠ 0, so no CSR write, no drain wait) but format registers are
   still programmed — a silent format-only hangup, see table note.

### 4.2 Master table — every OpenBSD `B*`

"Driver best" = c9 scan at fixed 19.2 MHz (§2.1 rules; result shown
as exact rational, driver compares the C-truncated integer — same
verdict). "Joint best" = min-error over all 15 ftbl sources × 16
prescalers (§5 sources at nominal parents) — i.e. what Linux's
clock-rounding search can reach, for contrast; the current driver
**cannot** reach it because it never calls `clock_set_frequency`.

| target | driver-scan best @19.2M (div/code → baud) | error % | **driver verdict** | joint ftbl×prescaler best | joint err % |
|---:|---|---:|---|---:|---:|
| B50 | 1536/`0x00` → 781.25 | +1462.50 | EINVAL | 3686400/1536 → 150 | +200.00 |
| B75 | 1536/`0x00` → 781.25 | +941.67 | EINVAL | 3686400/1536 → 150 | +100.00 |
| B110 | 1536/`0x00` → 781.25 | +610.23 | EINVAL | 3686400/1536 → 150 | +36.36 |
| B134 | 1536/`0x00` → 781.25 | +483.02 | EINVAL | 3686400/1536 → 150 | +11.94 |
| B150 | 1536/`0x00` → 781.25 | +420.83 | EINVAL | 3686400/1536 → 150 | 0 (exact) |
| B200 | 1536/`0x00` → 781.25 | +290.63 | EINVAL | 3686400/1536 → 150 | −25.00 |
| B300 | 1536/`0x00` → 781.25 | +160.42 | EINVAL | 3686400/768 → 300 | 0 (exact) |
| B600 | 1536/`0x00` → 781.25 | +30.21 | EINVAL | 3686400/384 → 600 | 0 (exact) |
| B1200 | 768/`0x11` → 1562.5 | +30.21 | EINVAL | 3686400/192 → 1200 | 0 (exact) |
| B1800 | 384/`0x22` → 3125 | +73.61 | EINVAL | 46400000/1536 → 1888.02 | +4.89 |
| B2400 | 384/`0x22` → 3125 | +30.21 | EINVAL | 3686400/96 → 2400 | 0 (exact) |
| B4800 | 192/`0x33` → 6250 | +30.21 | EINVAL | 3686400/48 → 4800 | 0 (exact) |
| B7200 | 96/`0x44` → 12500 | +73.61 | EINVAL | 3686400/32 → 7200 | 0 (exact) |
| B9600 | 96/`0x44` → 12500 | +30.21 | EINVAL | 3686400/24 → 9600 | 0 (exact) |
| B14400 | 48/`0x55` → 25000 | +73.61 | EINVAL | 3686400/16 → 14400 | 0 (exact) |
| B19200 | 48/`0x55` → 25000 | +30.21 | EINVAL | 3686400/12 → 19200 | 0 (exact) |
| B28800 | 32/`0x66` → 37500 | +30.21 | EINVAL | 3686400/8 → 28800 | 0 (exact) |
| B38400 | 24/`0x77` → 50000 | +30.21 | EINVAL | 3686400/6 → 38400 | 0 (exact) |
| B57600 | 16/`0x88` → 75000 | +30.21 | EINVAL | 3686400/4 → 57600 | 0 (exact) |
| B76800 | 16/`0x88` → 75000 | **−2.34** | **PROGRAM CSR `0x88`, IPR 1** ⚠ | 3686400/3 → 76800 | 0 (exact) |
| B115200 | 8/`0xaa` → 150000 | +30.21 | **FIRMWARE — pass, no CSR/IPR write** | 3686400/2 → 115200 | 0 (exact) |
| B230400 | 4/`0xcc` → 300000 | +30.21 | EINVAL | 3686400/1 → 230400 | 0 (exact) |

(All "exact" joint rows use the minimum ftbl source 3686400 with
the divisor shown; each was enumerated exhaustively in the script,
Appendix A §F.)

Per-rate verdicts, answering the task directly:

- **B115200: PASS as firmware-pass-through.** Lookup fails
  (+30.21 % ≫ 2 %), the `== B115200` special case (`:706-707`)
  sets `baudprog = 1`, CSR/IPR writes are gated off (`:727`).
  This is the *only* standard baud the driver supports, and it is
  correct **clock-independently** — it never believes the
  19.2 MHz premise. At open this is exactly the path taken:
  `t_ospeed = sc_conspeed ?: B115200` then `param()`
  (`:940,944` c9).
- **B76800: PROGRAMMED — and wrong twice.** See §4.3.
- **All other named `B*` (B50…B230400): EINVAL**, HW baud registers
  untouched (format registers also untouched: the `EINVAL` return
  at `:708-709` precedes all writes). Sub-600 targets are hopeless
  at 19.2 MHz regardless of scan (min achievable 781.25); B1800
  even fails *jointly* (+4.89 % best possible with ftbl sources),
  as do B50–B134/B200 (min joint baud 150). The remaining ≥B600
  EINVAL rows fail only because the driver cannot change the
  clock — Linux's joint search reaches them exactly via the
  3686400 source (§4.2 joint column; 16 of 22 `B*` exact in total,
  B1800/B200/B50–B134 not).
- **B0 (`c_ospeed == 0`): neither EINVAL nor programming** —
  format-only param, no baud change, no hangup semantics. If the
  lead wants POSIX B0 hangup, that is a behaviour gap to decide,
  not a numerics bug.
- **Non-standard numeric speeds** are not whitelisted: `param()`
  accepts *any* positive `c_ospeed` whose lookup lands within the
  (truncated) tolerance — e.g. at assumed 19.2 MHz, 100000
  (div 12, exact), 12500 (div 96, exact), 150000 (div 8, exact),
  300000 (div 4, exact) all PROGRAM. The 16 exactly-achievable
  rates at 19.2 MHz are §1's left column. `stty` with a numeric
  speed outside `B*` therefore reaches the PROGRAM branch even
  though no named baud except B76800 does.

### 4.3 The B76800 leak (recomputed, confirms c9-tty-review MED-1)

```
B76800: ideal = 19200000/(16·76800) = 15.625 → 16 (rounded)
scan div ≤ 16 → best div 16 (0x88) → 19200000/(16·16) = 75000
diff = |75000 − 76800| = 1800
driver test: 1800·100/76800 = 2  (C integer division: 180000/76800 = 2.34 → 2)
             2 > 2 is false  →  ACCEPTED, CSR 0x88 + IPR 1 written
true error: 1800/76800 = 2.34375 %  >  the "within 2%" the header claims
```

Effective tolerance is `diff·100/baud < 3`, i.e. **< 3 %**, not
≤ 2 %. Fix (for the lead, not applied here): `bestdiff*100 >
2*baud`. **Second-order problem:** even the "75000" is only true if
the core clock really is 19.2 MHz. Per §3 it almost certainly is
not (firmware 115200 ⇒ ftbl source). If the actual source is
3686400 and a user runs `stty 76800`, the driver writes `0x88`
(div 16) → wire rate 3686400/(16·16) = **14400**, silently, with no
error. If the source is 14745600 → 57600. Every PROGRAM verdict in
§4.2 is predicated on the false 19.2 MHz premise; only the
B115200 firmware branch escapes it. **The PROGRAM branch must not
be trusted on hardware until either the RCG is actually set to
19200000 by the same `param()` path (making the premise true) or
the lookup is fed the measured RCG rate.** This is the load-bearing
numerics finding of C.10.

## 5. qc8998gcc stage-2 UART frequency table — recomputation

Kernel under test: `c9-qualcomm-drivers:kernel/qc8998gcc.c:231-247`
(15 entries; header `:213-222` documents fields). Formula from Linux
`clk-rcg2.c` `calc_rate()` + `convert_to_reg_val()`:

```
rate = parent · 2/(prediv_reg + 1) · (m/n if n ≠ 0 and MODE ≠ 0)
prediv_reg = 2h − 1   ⇒   2/(prediv_reg+1) = 1/h
parents: XO = 19200000 (src 0), GPLL0_OUT_MAIN = 600000000 (src 1)
```

Transcription check first: the 15 rows match Linux
`ftbl_blsp1_uart1_apps_clk_src` field-for-field
(freq, src, h, m, n) including half-integer h (12.5→reg 24,
9.5→reg 18). Then independent recomputation from (parent, prediv,
m, n) — work per row:

| listed freq | src | prediv_reg (h) | m/n | mode | recomputed | Δ (listed − exact) |
|---:|---|---:|---|---|---:|---:|
| 3686400 | GPLL0 | 1 (1) | 96/15625 | dual | 600000000·96/15625 = 3686400 | 0 |
| 7372800 | GPLL0 | 1 (1) | 192/15625 | dual | 600000000·192/15625 = 7372800 | 0 |
| 14745600 | GPLL0 | 1 (1) | 384/15625 | dual | 600000000·384/15625 = 14745600 | 0 |
| 16000000 | GPLL0 | 9 (5) | 2/15 | dual | 600000000/5·2/15 = 16000000 | 0 |
| 19200000 | XO | 1 (1) | 0/0 | bypass | 19200000 | 0 |
| 24000000 | GPLL0 | 9 (5) | 1/5 | dual | 600000000/5·1/5 = 24000000 | 0 |
| 32000000 | GPLL0 | 1 (1) | 4/75 | dual | 600000000·4/75 = 32000000 | 0 |
| 40000000 | GPLL0 | 29 (15) | 0/0 | bypass | 600000000/15 = 40000000 | 0 |
| 46400000 | GPLL0 | 1 (1) | 29/375 | dual | 600000000·29/375 = 46400000 | 0 |
| 48000000 | GPLL0 | 24 (12.5) | 0/0 | bypass | 600000000·2/25 = 48000000 | 0 |
| 51200000 | GPLL0 | 1 (1) | 32/375 | dual | 600000000·32/375 = 51200000 | 0 |
| 56000000 | GPLL0 | 1 (1) | 7/75 | dual | 600000000·7/75 = 56000000 | 0 |
| 58982400 | GPLL0 | 1 (1) | 1536/15625 | dual | 600000000·1536/15625 = 58982400 | 0 |
| 60000000 | GPLL0 | 19 (10) | 0/0 | bypass | 600000000/10 = 60000000 | 0 |
| 63157895 | GPLL0 | 18 (9.5) | 0/0 | bypass | 600000000·2/19 = 63157894.7368… | **+0.2632 Hz** |

**Verdict: correct, with one cosmetic/rounding exception.**
14/15 entries are integer-exact. Entry 15 is Linux's own rounded
listing (nearest integer to 1200000000/19); the hardware divider
produces the exact rational 63157894.74 Hz, Linux's truncating
`mult_frac` recalc yields 63157894 (listed − kernel = +1 Hz).
Consequence under the driver's exact-match `set_frequency`
(`qc8998gcc.c:496-508` c9): requesting 63157894 Hz → `EINVAL`;
requesting 63157895 → programs the h=9.5 divider (true output
63157894.74 Hz) and caches 63157895, so `get_frequency` overstates
by 0.26 Hz (4×10⁻⁷ % — irrelevant to baud, relevant only to
"exact match" purists). No other entry has this issue.

Register-fit sanity (all pass): prediv_reg ≤ 29 < 32 (hid_width 5);
m ≤ 1536, n ≤ 15625 < 65536 (mnd_width 16) and n−m fits likewise;
every dual entry has m < n so MODE=dual-edge is correctly set by
both Linux (`__clk_rcg2_configure_mnd`: `f->n && f->m != f->n`) and
the c9 driver (`entry->n != 0 && entry->m != entry->n`); bypass
entries (m=n=0) leave MODE=0 and M/N/D untouched in both.

**Parent-rate caveats (load-bearing, quantified):** every GPLL0 row
assumes GPLL0_OUT_MAIN = exactly 600 MHz and the XO row assumes
19.2 MHz. The driver neither programs nor reads back GPLL0
(header, c9 `:108-113`); XO comes from DT `"xo"` with a 19.2 MHz
default (`:450-452`). If a parent differs by factor k, *every*
output row scales by k while `get_frequency` still reports the
nominal listed rate — e.g. GPLL0 at 588 MHz ⇒ row 3 actually
outputs 14450688 Hz, not 14745600, a −1.96 % baud error downstream
that no amount of prescaler choice can see. And the *default*
`get_frequency` for a never-programmed UART slot returns the XO
rate 19.2 MHz (`:478-480`) — per §3 that is almost certainly
**not** the rate ABL left running, so any future consumer that
trusts `get_frequency` before its own `set_frequency` inherits a
wrong clock. Stage-2 programming itself is sound; its *reporting*
is nominal-only.

## 6. Conclusions for the lead (no code changed by A9)

1. **Keep the B115200 firmware branch; it is the only
   clock-independent correct path in `param()`.** Do not "fix" it
   to program CSR from the 19.2 MHz table — §2 shows that writes
   `0xaa` ⇒ 150000 baud (+30.21 %) against a 19.2 MHz source, and
   against the §3 firmware sources `0xaa` (div 8) yields 28800
   (@3686400), 57600 (@7372800), 115200 (@14745600, the one lucky
   case) or 460800 (@58982400) — three of four garble the console.
2. **Fix or gate the PROGRAM branch before HW.** Options:
   (a) strict stage-(i): reject everything except B115200
   (and decide B0); (b) fix the tolerance comparison
   (`bestdiff*100 > 2*baud`) *and* feed the lookup the real RCG
   rate; (c) have `param()` call `clock_set_frequency(19200000)`
   first so the 19.2 MHz premise becomes true (then B115200 must
   program div… at 19.2 MHz 115200 is unreachable — firmware
   branch must be rethought, not kept). (a) is the only option
   that is safe without new HW data.
3. **HW1 must record IPR (`0x18`) + console-RCG CFG/M/N/D before
   any `param()` runs** (§3) — that settles the firmware combo and
   tells the lead which of §4.2's PROGRAM predications are false.
   CSR itself is unreadable (SR overlay).
4. **qc8998gcc stage-2 table is verified** (§5); its risks are
   reporting-side (nominal parents, XO default), not arithmetic.
   When qcuartdm is wired to it, `get_frequency` must not be
   trusted pre-programming.
5. Correct the headers' "19.2 MHz source" firmware claim in both
   snapshots when next touched — §3's impossibility proof shows
   it cannot coexist with the proven 115200 console under the
   prescaler model.

## Appendix A — recomputation script (as executed)

Everything above was produced by this script (Python 3, stdlib
only). Re-run: `python3 c10_compute.py`. Driver lookup transcribed
from c9 `qcuartdm_baud_lookup` including its C truncation; exact
rates use `Fraction`.

```python
#!/usr/bin/env python3
"""C.10 TASK A9 recompute: UARTDM baud + qc8998gcc UART RCG freq table.
Pure integer/fraction arithmetic. Driver algorithm transcribed from
c9-qualcomm-drivers:kernel/qcuartdm.c qcuartdm_baud_lookup() and
kernel/qc8998gcc.c qc8998gcc_uart_freqs[] (read via `git show`)."""
from fractions import Fraction

BAUD_TABLE = [  # Linux msm_serial.c msm_baud_map: (divisor, CSR code, rxstale)
    (1,0xff,31),(2,0xee,16),(3,0xdd,8),(4,0xcc,6),(6,0xbb,6),(8,0xaa,6),
    (12,0x99,6),(16,0x88,1),(24,0x77,1),(32,0x66,1),(48,0x55,1),(96,0x44,1),
    (192,0x33,1),(384,0x22,1),(768,0x11,1),(1536,0x00,1)]

def driver_lookup(freq, baud):
    """Mirror qcuartdm_baud_lookup: ideal=DIV_ROUND_CLOSEST(freq,16*baud);
    scan entries divisor<=ideal in table order, result=freq/div/16 (C trunc);
    keep min |result-baud| (first wins ties: strict <); reject iff
    bestdiff*100//baud > 2 (C integer truncation). Returns dict or None-best."""
    if baud <= 0 or freq <= 0: return None
    ideal = (freq + 8*baud)//(16*baud)  # DIV_ROUND_CLOSEST
    best=None
    for div,code,stale in BAUD_TABLE:
        if div > ideal: continue
        result = freq//div//16
        diff = abs(result-baud)
        if best is None or diff < best[3]:
            best=(div,code,stale,diff,result)
        if result==baud: break
    if best is None: return None
    div,code,stale,diff,result = best
    verdict = "EINVAL" if diff*100//baud > 2 else "PROGRAM"
    return dict(ideal=ideal,div=div,code=code,stale=stale,best=result,diff=diff,verdict=verdict)

def unrestricted(freq, baud):
    """Nearest table entry at fixed freq, any divisor (for contrast)."""
    best=None
    for div,code,stale in BAUD_TABLE:
        r=Fraction(freq, div*16); d=abs(r-baud)
        if best is None or d < best[4]: best=(div,code,stale,r,d)
    return best

OPENBSD_B = [50,75,110,134,150,200,300,600,1200,1800,2400,4800,7200,9600,
             14400,19200,28800,38400,57600,76800,115200,230400]  # termios.h B50..B230400 (B0=0 special)
EXTRA = [460800,500000,576000,921600,1000000,1152000,1500000,2000000,2500000,3000000,3500000,4000000]  # NOT OpenBSD B* ; context only

print("== A. prescaler achievable @19.2MHz and @14.7456MHz (baud=freq/div/16) ==")
for div,code,stale in BAUD_TABLE:
    a=Fraction(19200000,div*16); b=Fraction(14745600,div*16)
    print(f"div={div:5d} 0x{code:02x} stale={stale:2d}  19.2M={a} ({float(a):.2f})  14.7456M={b} ({float(b):.2f})")

print("\n== B. 115200 @19.2M plain-divisor models vs prescaler ==")
ideal=Fraction(19200000,16*115200); print("ideal div (16x):",ideal,float(ideal))
for d in (8,10,12):
    r=Fraction(19200000,d*16); print(f" prescaler div{d}: {r} err={(r-115200)/115200*100:+.4f}%")
p=Fraction(19200000,115200); print("plain no-16 clock/baud:",p,float(p),"round->167 baud",float(Fraction(19200000,167)),f"{(Fraction(19200000,167)-115200)/115200*100:+.4f}%")
print("plain with-16 round10 baud: 120000 err +4.1667%")
print("driver lookup 115200@19.2M:",driver_lookup(19200000,115200))
print("unrestricted 115200@19.2M:",unrestricted(19200000,115200))

print("\n== C. exact 115200 combos: source in gcc ftbl x prescaler div: src=16*115200*div ==")
FTBL_SRC=[3686400,7372800,14745600,16000000,19200000,24000000,32000000,40000000,46400000,48000000,51200000,56000000,58982400,60000000,63157895]
for div,code,stale in BAUD_TABLE:
    need=16*115200*div
    print(f"div={div:5d} code=0x{code:02x} stale={stale:2d} need_src={need:9d} in_ftbl={need in FTBL_SRC}")
print("also XO 19.2M: 19200000/(16*115200)=",Fraction(19200000,16*115200),"not a table divisor")

print("\n== D. driver_lookup @19.2MHz, all OpenBSD B* (target, idealdiv, bestdiv/code, best, err%, trunc-test, verdict) ==")
for baud in OPENBSD_B:
    r=driver_lookup(19200000,baud)
    if r is None: print(f"B{baud}: no entry"); continue
    trunc=r['diff']*100//baud; exactpct=r['diff']*100/baud
    special=" FIRMWARE(no CSR write)" if baud==115200 else ""
    print(f"B{baud:<7d} ideal={r['ideal']:<5d} div={r['div']:<5d} 0x{r['code']:02x} stale={r['stale']} best={r['best']:<8d} err={(r['best']-baud)/baud*100:+8.2f}%  diff*100/baud={trunc} (true {exactpct:.4f}%) -> {r['verdict']}{special}")
print("\n-- unrestricted nearest @19.2M where differs from driver-scan --")
for baud in OPENBSD_B:
    r=driver_lookup(19200000,baud); u=unrestricted(19200000,baud)
    if u[0]!=r['div'] or u[3]!=r['best']:
        print(f"B{baud}: driver div{r['div']}->{r['best']} ({(r['best']-baud)/baud*100:+.2f}%)  unrestricted div{u[0]}->{float(u[3]):.2f} ({float((u[3]-baud)/baud*100):+.2f}%)")

print("\n== E. same driver algorithm @14.7456MHz (hypothetical fixed source) ==")
for baud in OPENBSD_B:
    r=driver_lookup(14745600,baud)
    print(f"B{baud:<7d} ideal={r['ideal']:<5d} div={r['div']:<5d} 0x{r['code']:02x} best={r['best']:<8d} err={(r['best']-baud)/baud*100:+8.2f}% -> {r['verdict']}")

print("\n== F. Linux-style joint search: ftbl source (exact-match rates only) x prescaler, minimize err (tie: smaller src, then table order) ==")
for baud in OPENBSD_B+[460800,921600,3000000]:
    cands=[]
    for si,src in enumerate(FTBL_SRC):
        for div,code,stale in BAUD_TABLE:
            r=Fraction(src,div*16)
            if r==baud: cands.append((src,div,code,stale))
    print(f"B{baud}: exact combos (src,div,code,stale)={cands[:6]}{' ...n='+str(len(cands)) if len(cands)>6 else ''}")
print("\nnon-OpenBSD context bauds @19.2M driver lookup:")
for baud in EXTRA:
    r=driver_lookup(19200000,baud)
    if r is None: print(f"{baud}: ideal=0, no table entry <= ideal (max 1200000) -> EINVAL"); continue
    print(f"{baud}: ideal={r['ideal']} div={r['div']} 0x{r['code']:02x} best={r['best']} err={(r['best']-baud)/baud*100:+.2f}% -> {r['verdict']}")

print("\n== G. qc8998gcc stage2 ftbl recompute: rate = parent * 2/(prediv_reg+1) [* m/n if n!=0 and MODE!=0] ==")
# driver entries: freq, src(0=XO 19.2M,1=GPLL0 600M), prediv_reg, m, n  (prediv_reg = 2*h-1)
GCC=[(3686400,1,1,96,15625),(7372800,1,1,192,15625),(14745600,1,1,384,15625),
(16000000,1,9,2,15),(19200000,0,1,0,0),(24000000,1,9,1,5),(32000000,1,1,4,75),
(40000000,1,29,0,0),(46400000,1,1,29,375),(48000000,1,24,0,0),(51200000,1,1,32,375),
(56000000,1,1,7,75),(58982400,1,1,1536,15625),(60000000,1,19,0,0),(63157895,1,18,0,0)]
for freq,src,pd,m,n in GCC:
    parent=19200000 if src==0 else 600000000
    h=Fraction(pd+1,2)  # Linux h
    r=Fraction(parent,1)*Fraction(2,pd+1)
    mode = "dual" if (n!=0 and m!=n) else "bypass"
    if n!=0 and m!=n: r*=Fraction(m,n)
    err_hz = r-freq
    print(f"freq={freq:9d} src={'XO' if src==0 else 'GPLL0'} prediv_reg={pd:2d} h={float(h):>5} m={m:5d} n={n:5d} mode={mode:6s} computed={r} ({float(r):.4f}) listed-computed={-err_hz} ({float(-err_hz):+.4f} Hz, {float((r-freq)/freq*100) if freq else 0:+.6f}%)")
    # kernel mult_frac truncating integer version
    kr=parent
    if pd: kr = kr*2//(pd+1)
    if n!=0 and m!=n: kr = kr*m//n
    print(f"   kernel-trunc stepwise: {kr}  (listed-kernel={freq-kr:+d} Hz)")

print("\n== H. B76800 truncation detail ==")
r=driver_lookup(19200000,76800); print(r, "diff*100//baud=",(76800-75000)*100//76800, "true%",(76800-75000)*100/76800)
r=driver_lookup(19200000,115200); print("115200:",r,"diff*100//baud=",r['diff']*100//115200)

```
