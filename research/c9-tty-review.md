# C.9 independent review — UARTDM tty wedge (`kernel/qcuartdm.c`)

Scope: read-only except this file. Checked against the §3 gates in
`research/uartdm-tty-test.md` (R-BAUD §3.1, R-IRQ §3.2, R-CNDEV §3.3),
plus `cnputc` spin bounds and activate paths. References for pattern
comparison: OpenBSD 8.0 `dev/ic/qcuart.c[:NNN]` (local tree
`/tmp/opencode_a1/src`), Linux `msm_serial.c` fetched copy
(`/tmp/opencode/msm_serial.c`), `sys/sys/tty.h`/`ttydefaults.h`/
`termios.h`, PL011 offsets in `dev/ic/pluart.c`.

## 0. Snapshot (start state — load-bearing for all line cites)

Review started 2026-12-20T04:12:29+01:00 on disk state:

| Artifact | sha256 | size/lines |
|---|---|---|
| `kernel/qcuartdm.c` (snapshot S) | `b1924636765d38b…` | 35916 B / 1221 lines, mtime 03:44:34 |
| `research/uartdm-tty-test.md` | `80ddd85fe5c81553…` | 32104 B |
| `patches/0001-qcuartdm-driver.patch` | `03de1539c4f9061f…` | 42317 B, mtime 03:48:46 |

All `qcuartdm.c:NNN` cites below are **snapshot S** unless marked
(current). `patches/0001` embedded driver == S byte-for-byte at
snapshot (verified by extraction; §1 cmp gate passed for S).

**Concurrent patch (agent03):** at 04:14:09 `kernel/qcuartdm.c`
changed under this review to sha `cfc3c0a8e7f7337a…`, 37962 B / 1296
lines ("current C"). The delta is confined to bounding the polled
spins (`QCUARTDM_POLL_TIMEOUT`, `qcuartdm_wait_sr()`, bounded
`qcuartdm_reset_dm_count()`, bounded paths in `cnputc`/`cngetc`/
`start`). §5 re-reviews that delta; §§1–4 stay anchored to S as
instructed. After the concurrent patch, `patches/0001` (unchanged,
03:48) no longer matches the kernel file → Tier-1 `cmp` gate FAILS
for C until 0001 is regenerated. No other concurrent change was seen
in `qcuartdm.h`/test plan during the window (re-checked 04:16, C
stable at `cfc3c0a8…`).

## 1. Verdict summary

- **Snapshot S: FAIL §3 as-is.** Baud/cn_dev/softint shapes are
  largely faithful to `qcuart.c`, but the tty wedge introduced
  unbounded spinning at `spltty` (HIGH-1), a `B76800` tolerance leak
  in the baud gate (MED-1), an unhandled TXLEV re-assert path
  (MED-3), and missing `cnputc`/`cnpollc` IMR masking vs the plan
  text (MED-4). Hardware gates HW1–HW6 should not be spent until
  HIGH-1's fix (constituent of C, §5) and the MED-1/MED-3 decisions
  are recorded.
- **Current C: spin hang mitigated** (§5), but MED-1…MED-6 below are
  untouched by the concurrent patch (it is spin-only), and the
  TXLEV-at-`TFWR=0` dependence (MED-2) remains the top HW unknown.

## 2. Gate-by-gate (§3.1 baud, §3.2 IRQ, §3.3 cn_dev)

### 2.1 R-BAUD (B1a–B1f)

| Gate | Verdict | Evidence (S) |
|---|---|---|
| B1a encoding stated | **PASS** | Header `:46-57` states Linux prescaler-code table at fixed 19.2 MHz, no standard baud within tolerance, 115200 via firmware CSR. Table `:429-446` identical to Linux `msm_baud_map` (`msm_serial.c:1066-1083`); plain-divisor model correctly not used. Initial: `CSR(115200) = <firmware, untouched>`. |
| B1b clock source honest | **PASS (avoidance)** | No `clock_get_frequency()`/`clock_set_frequency()` call; hardcoded `QCUARTDM_SRC_FREQ 19200000` (`:202`) with TODO. No div-by-zero path. 115200 pass-through is clock-independent (firmware CSR retained). Programmed-hit accuracy depends entirely on the 19.2 MHz assumption — see MED-1. |
| B1c 115200n8 no-op | **PARTIAL** | `baudprog=1` branch (`:663-664`) skips CSR/IPR writes (`:684-687` gated on `baudprog==0`) ✓. But MR2/MR1 RMW and `TFWR=0`/`RFWR=1`/stale-rearm/CR-enable are written unconditionally at every param (`:689-752`), including 115200n8 open. At 8N1/no-flow the MR values equal presumed firmware and RMW preserves other bits; `TFWR` is a functional change, not a no-op — MED-2/MED-6. |
| B1d rejection | **PARTIAL / MED-1** | Recomputed at 19.2 MHz (script, §6): every OpenBSD `B*` rate is `EINVAL` except `B115200` (firmware) and **`B76800` (wrongly programmed)**. `ispeed!=ospeed` / `ospeed<0` → `EINVAL` (`:649-650`) ✓, before any HW write and before the drain ✓. |
| B1e format regs | **PARTIAL** | MR2 masks/values (`:690-718`) match Linux `msm_set_termios` exactly (bits `0x30`, parity `0x3`, stop `0xc`); MR1 (`:729-733`) matches (CTS_CTL+RX_RDY_CTL iff CRTSCTS), flow off by default ✓. IPR encoding (`:483-485`) matches Linux DM formula. Deviations: TFWR=0/RFWR=1 vs Linux 10/48 (`:742-743`, documented TODO `:736-741`); IPR only rewritten on a table hit, so at 115200 stale-timeout is whatever firmware left (unknown) — MED-2/MED-5. CS5–CS7/parity/stop/CRTSCTS are *implemented*, not `EINVAL` (plan allows this only if HW6 expectation is updated; CRTSCTS half-implemented — MED-6). |
| B1f TS_BUSY drain | **PASS** | `:669-682`: `sc_halt++`, `ttysleep(TTOPRI\|PCATCH)`, decrement, `qcuartdm_start()` on error — mirrors `qcuart_param:289-300`, including the `c_ospeed!=0` guard (so a B0/format-only param can still rewrite MR regs mid-TX; harmless vs `qcuart` which writes nothing, noted LOW). |

Recomputed baud table at 19200000 Hz (best Linux-table entry with
divisor ≤ ideal, driver lookup `:454-487`):

```
B9600→12500 (+30.21%) EINVAL   B57600→75000 (+30.21%) EINVAL
B19200→25000 (+30.21%) EINVAL  B115200→150000 (+30.21%) FIRMWARE
B38400→50000 (+30.21%) EINVAL  B230400→300000 (+30.21%) EINVAL
B76800→75000  (−2.34%) PROGRAMMED (see MED-1)   all other B* EINVAL
```

### 2.2 R-IRQ (IMR/ISR + softint vs `qcuart.c`)

| Gate | Verdict | Evidence (S) |
|---|---|---|
| MISR-first, spurious 0, IMR=0 entry, restore saved | **PASS** | `qcuartdm_intr :560-565,583`: reads MISR `0x10` & `sc_imr`, returns 0 if none, writes IMR=0, restores via `qcuartdm_set_imr()` (saved `sc_imr` shadow; `sc_polltx` forces 0 but then no handler is registered). Mirrors Linux `msm_uart_irq:961-962,991`. |
| RX drain, errors, softint-only delivery | **PASS w/ HW caveat** | `qcuartdm_rx_intr :513-534`: overrun → `CR_CMD_RESET_ERR` before drain; break/frame flags taken from pre-read SR before storing char; chars go only to the ibuf + `softintr_schedule` — hard handler never calls `l_rint` ✓ (mirrors `qcuart_rx_intr:171-193`→softintr). Byte-per-RF-read `&0xff` assumption unverified — MED-5. `TTY_FE` encoding `c\|flags` matches com-style idiom. |
| TX dispatch + `start` guards | **PARTIAL / MED-3** | Intr TX (`:573-579`) mirrors `qcuart_tx_intr:162-167` (clear BUSY\|FLUSH, wakeup on halt, `l_start`). `start :773-784` guards BUSY/TIMEOUT/TTSTOP/halt at `spltty`, `ttwakeupwr`, clears `IMR_TXLEV` when `c_cc==0` ✓. Missing: TXLEV clear on the early-out paths reached *from* the intr — MED-3. 1-char DM latch via `reset_dm_count` (`:319-329`) ✓. |
| Softint DDB escape + swap + flood | **PASS** | `qcuartdm_softintr :588-634` is `qcuart_softintr:221-267` with one improvement: `cn_tab != NULL &&` guard before the `cn_dev` compare (`:623`, `qcuart.c:256` dereferences unconditionally). Double-buffer swap under `spltty` identical; full-buffer bytes dropped+counted in rx_intr (`sc_floods`, `:529-532`) instead of overrunning. `sc_ibufhigh` maintained but unused — same as `qcuart.c`. |
| `cnpollc` / polled `cnputc` IMR masking | **FAIL (plan) / parity (qcuart)** | `qcuartdmcnpollc :363-366` is empty with stale comment "Interrupts are never enabled" (false post-wedge; still empty in C). `cnputc :332-346` never masks IMR. Both mirror upstream `qcuartcnpollc:640`/`comcnpollc` empty bodies, but deviate from plan §3.2 and Linux `msm_poll_put_char:1524-1543` (save IMR, write 0, restore). MED-4. |
| IRQ from DT, `IPL_TTY`, fail-safe | **PASS** | `fdt_intr_establish_idx(faa->fa_node,0,IPL_TTY,…)` (`:1174-1175`, mirrors `amluart` precedent); no-IRQ/establish-failure → `sc_polltx=1` + pinned strings `: no interrupt, polled TX` / `: can't establish interrupt, polled TX`, attach continues, IMR stays 0 ✓ never panics. Softint established before hard IRQ ✓. |
| `activate` | **PARTIAL** | Suspend writes IMR=0 (`:1202`) ✓. Resume (`:1205-1216`): `init_hw`, `sc_imr=0`, re-arms stale + RX/TX enable + `RXLEV\|RXSTALE` (+TXLEV iff BUSY) for *every* open unit (not conspeed-gated) ✓ — but never re-applies `param` (MR1/MR2/CSR/IPR/TFWR/RFWR assumed retained across suspend). LOW-1. |

### 2.3 R-CNDEV (console wiring)

| Gate | Verdict | Evidence (S) |
|---|---|---|
| `cn_dev`/`makedev` | **PASS** | `:1147-1154`: only if `cn_tab == &qcuartdm_cons`, loop `maj<nchrdev` for `d_open==qcuartdmopen`, then `cn_tab->cn_dev = makedev(maj, dv_unit)` iff `maj<nchrdev`. Safer than `qcuart_attach_common:101-107` (unconditional deref + bogus makedev on miss). Same single `qcuartdm_cons` object (`:265-268`), `qcuartdmconsattached` once-flag (`:371`) prevents double map/init ✓. Fallback `cnattach` only if `cn_tab==NULL` (`:1137-1139`) — never clobbers another console ✓. |
| One `: console` | **PASS normally** | `: console` once (`:1127`), single trailing `\n` (`:1182`). Failure suffixes append before that `\n` (pin them in §5 HW greps). Softint-failure early return skips the `\n` — LOW-2. |
| `DV_TTY`, cdevsw, softc, bounds | **PASS** | `DV_TTY` (`:258`), `cdev_decl`+`cdev_tty_init(3,qcuartdm)` (`:239,245`, identical shape to `qcuart.c:71-81`), `sc_tty`/double ibuf/`sc_halt`/`sc_floods` present, `qcuartdm_sc()` bounds-checked (`:1059`), DEVCUA handling in open mirrors `qcuartopen:396-426` ✓. |
| Non-console IMR=0 until open | **PASS for IMR / FAIL literal writes** | `sc_imr` stays 0 until open (`:877-879`) ✓, but attach calls `qcuartdm_init_hw` for **every** unit (`:1109`: IMR=0, DMEN=0, CR reset RX/TX, CR enable). Plan §2.4 N3 gate ("no register writes before open") is literally violated; see MED-6/N3 note. |
| Open defaults / close | **PASS** | Open (`:857-921`): `ttychars`, `TTYDEF_*`, `t_ispeed/t_ospeed = sc_conspeed ?: B115200`, param before RX IMR enable, `TS_CARR_ON` ✓. Note `t_*` are macros into `t_termios` (`tty.h:154-162`) and `TTYDEF_CFLAG` includes CS8, so the open-time param sees real speeds/format (not a zeroed struct). Close (`:942-950`): IMR=0 unless `TS_WOPEN`, clear BUSY\|FLUSH, `sc_cua=0` ✓ plus NULL guards `qcuart` lacks. |
| Window | **PASS** | Max register touched is TF/RF `0x70` < `QCUARTDM_SPACE 0x74` (`:194`); RXFS defined-unused ✓. |

## 3. Findings by severity (snapshot S; C status in §5)

### HIGH

- **H1 (S) — unbounded spin, wedge-extended.** Seven unbounded
  `CPU_BUSY_CYCLE()` loops in S: `reset_dm_count` TX_EMPTY wait
  (`:321-325`), `cnputc` TX_READY waits ×2 (`:341-342,344-345`),
  `cngetc` RX_READY wait (`:356-357`), POLLED FALLBACK waits ×2
  (`:803-809`), IRQ-path `start` TX_READY wait (`:826-827`). The
  console `cnputc` loops are inherited/documented (`:314-316`
  mirrors `qcuartcnputc`), but `start` spinning at `spltty` is new
  wedge surface `qcuart_start` does not have (it never spins): on a
  dead firmware clock the machine wedges with tty interrupts
  masked, and the polltx fallback does so for the *entire* queued
  burst under the entry `spltty()` (`:773`). **Status in C:
  mitigated** — §5. Residuals there.

### MEDIUM

- **MED-1 — baud tolerance truncation leaks `B76800`; stage-(i)
  "115200-only" is not what the code does.** Lookup rejects iff
  `bestdiff*100/baud > 2` (`:478`): integer truncation makes the
  effective tolerance "<3%", contradicting the header's "within
  2%" (`:451`). Concretely `B76800` (best 75000, −2.34%) passes and
  programs CSR code `0x88`/IPR at the *assumed* 19.2 MHz
  (`stty 76800` reaches it). All other standard speeds
  correctly `EINVAL`; 115200 correctly firmware-pass-through.
  Non-standard table hits (e.g. 150000→code `0xaa`) also program,
  deviating from plan stage-(i) "reject everything else" and
  depending on `QCUARTDM_SRC_FREQ` being the true core clock.
  Lead decision needed before HW: either (a) fix the comparison
  (`bestdiff*100 > 2*baud`) and accept the programmed-hit branch
  as a documented deviation with HW6 updated, or (b) restrict to
  115200-only for stage (i). Do not leave the truncation silent.
- **MED-2 — TX/RX pacing hangs on unconfirmed watermark semantics.**
  `param` writes TFWR=0/RFWR=1 (`:742-743`) vs Linux 10/48
  (`msm_serial.c:1164-1168`); the whole IRQ TX design (stay BUSY
  until TXLEV-at-empty, `:814-830`) and activate-resume TXLEV
  re-arm depend on `TFWR=0` producing TXLEV at empty on UARTDM
  1.4 HW. If it does not, first tty write leaves `TS_BUSY` set
  forever (interruptible sleeps in param/write can still be
  signalled; the machine does not hard-hang). RXLEV-at-1-word is
  benign given the SR-poll drain. HW gate HW1/HW5-adjacent; the
  documented TODO (`:736-741`) is honest. Consider Linux TFWR=10
  + chunked DM as the fallback if HW shows no TXLEV.
- **MED-3 — TXLEV re-assert loop when `l_start` declines.** Intr
  clears BUSY then calls `l_start` (`:575-578`); `start` early-outs
  on `TS_TIMEOUT|TS_TTSTOP` or `sc_halt>0` (`:776-777`) *without*
  clearing `IMR_TXLEV` from `sc_imr`; intr exit restores `sc_imr`
  (`:583`) with TXLEV still enabled while the FIFO is empty
  (TFWR=0 premise) → level re-entry with BUSY clear → branch
  skipped, `handled=0`, restore again → interrupt livelock.
  Reachable via ^S/`TS_TTSTOP` during output, or a `param` drain
  (`sc_halt>0`) overlapping TX completion — ordinary `stty`
  timing, not an exotic race. `qcuart` avoids this because GENI
  clears on write-CLEAR=status; UARTDM level TXLEV does not.
  Fix direction for lead (not applied here): in the TXLEV intr
  path, clear `IMR_TXLEV` if BUSY is not re-set by `l_start`.
  HW7/`seq`+^S is the cheap probe.
- **MED-4 — polled console does not mask tty IMR.** `cnputc`
  (`:332-346`) and empty `cnpollc` (`:363-366`, stale "never
  enabled" comment) vs plan §3.2 (save IMR → 0 → restore, as
  Linux `msm_poll_put_char`). Parity with upstream `qcuart`/
  `com` (their `cnpollc` are equally empty), but UARTDM's
  NCF_TX-latch sequence makes interleave worse: a TXLEV intr
  between `cnputc`'s count-latch and TF write can steal/duplicate
  a character, and RX intr drains RF bytes a panic `cngetc`
  wanted. Panic/DDB-path only; normal HW1–HW6 unaffected.
- **MED-5 — RX byte extraction + stale at 115200 unverified.**
  Drain reads one `&0xff` byte per RF read (`:520`, `cngetc :359`)
  and never consults RXFS/word packing (documented TODO
  `:85-91,544-549`). If a DM-mode RF read pops up to 4 packed
  chars, bursts lose 3 of 4 bytes (pasted `cat` input/HW5 shows
  it; single chars flushed by stale still work). At 115200 the
  stale IPR is firmware-retained (MED-2 gate B1e), so trailing
  chars may sit until a watermark fills. HW3/HW5 adjudicate;
  first-light acceptable only if the C.9 commit records it.
- **MED-6 — param writes more than stage-(i) allows; CRTSCTS
  accepted but not implemented.** (a) B1c partial above: MR/TFWR/
  RFWR/DMEN/CR/stale writes at every param, incl. the 115200 open
  — baud itself cannot garble at 115200n8 (CSR/IPR untouched),
  but format/flow bits are forced. (b) `stty crtscts` programs
  MR1 CTS_CTL+RX_RDY_CTL (`:731-732`) with no DELTA_CTS/CURRENT_CTS
  handling, no CTS read anywhere, and `TIOCMGET` always reporting
  CTS (`:1015`): on a 3-wire cereal cable this either does
  nothing or stalls TX if CTS floats low. Stage-(i) should
  `EINVAL` CRTSCTS or HW-verify it; silently accepting is the
  worst option. (c) N3 corollary: attach `init_hw` writes
  `0x10/0x14/0x3c/0x10` on every unit (`:1109`). On a PL011
  window those offsets are reserved/RIS-write-ignore per
  `pluart.c` (DR is `0x00`, IMSC `0x38`, LCR_H `0x2c` — none
  touched), so N3 is *probably* benign, but the plan's literal
  "no register writes" precondition fails: run N3 only as a
  waived/demoted variant with the PL011-console + no-garbage
  assertions, never as a clean PASS. No `0x00` (PL011 DR) write
  occurs before open, so the specific garbage-byte shape in
  plan §2.4 does not apply.

### LOW

- **LOW-1 — resume does not re-apply param.** Activate resume
  re-arms IMR/stale/enables but leaves MR1/MR2/CSR/IPR/TFWR/RFWR
  at suspend-survival values, and `init_hw`'s RESET_TX discards a
  BUSY char whose TXLEV is then re-armed (`:1205-1216`).
  `qcuart_activate` has the same shape (GENI context survives);
  UARTDM power-collapse survival is unknown. Suspend is outside
  HW1–HW6 gates.
- **LOW-2 — attach failure shapes.** (a) Softint failure returns
  before the final `\n` (`:1158-1160`) and before hard-IRQ
  setup with `sc_polltx==0`: a later open would program IMR with
  no handler (unreachable in practice — `softintr_establish`
  failure is near-impossible — and inherited from
  `qcuart_attach_common:114-118`). (b) `maj==nchrdev` leaves
  `cn_dev=NODEV` silently (no printf); unreachable while the
  `device qcuartdm` files.fdt line exists. (c) Five attach
  suffix strings must be pinned for HW greps: `: console`,
  `: no registers`, `: register window too small`,
  `: can't map registers`, `: can't establish soft interrupt`,
  `: no interrupt, polled TX`,
  `: can't establish interrupt, polled TX`.
- **LOW-3 — small pattern deviations.** RX flags lump
  break+parity/frame into `TTY_FE` and force break char to 0
  (`:522-528`), ignoring `INPCK`/`IGNBRK` masking (Linux
  `read_status_mask`); `stop` sets FLUSH but `start` never
  checks FLUSH (relies on tty layer/`qcuart` parity); B0 param
  skips the drain yet still rewrites format regs (B1f guard
  inherited from `qcuart_param`).

## 4. cn_dev / activate — explicit answers

- **cn_dev:** correct. `makedev(maj, dv_unit)` from this driver's
  own major, looked up by `d_open` identity, guarded by
  `cn_tab == &qcuartdm_cons` and `maj < nchrdev` — strictly
  safer than the `qcuart.c:106` pattern it copies. The
  attach-fallback `cnattach` path (machdep hook absent) sets
  `cn_tab` before the check, so it still fills `cn_dev`; a
  foreign console already owning `cn_tab` is never clobbered.
  `/dev/console` major will match `cdevsw` major for the
  console unit (HW4 `ls -l /dev/console` check is meaningful).
- **activate:** suspend correct; resume partial (IMR/stale/
  enables restored for every open unit — the pre-wedge
  `sc_conspeed`-only gate is gone ✓ — but no param re-apply,
  LOW-1). Activate has no `sc_ioh==0` guard if attach failed
  mapping; same shape as upstream `qcuart_fdt`/`qcuart_activate`,
  not G3-specific.

## 5. Concurrent spin-bound patch (S → C, agent03) — re-review

Delta (verified by diff against `/tmp/opencode/qcuartdm-task03-before.c`
== S): `QCUARTDM_POLL_TIMEOUT 100000` (C `:205`), `qcuartdm_wait_sr`
(C `:326-336`), `qcuartdm_reset_dm_count` returns −1 on pre-write
timeout without touching CR/NCF_TX (C `:349-370`), `cnputc` drops
the char on pre-write timeout / ignores post-write timeout
(C `:372-388`), `cngetc` returns 0 on timeout (C `:391-403`),
`start` waits *before* `getc` so pre-write timeouts leave the
char queued, clears BUSY/TXLEV, `wakeup`+`ttwakeupwr` and returns
(C `:854-867,892-901`).

Assessment: **H1 mitigated for every spin-wait site** (only two
`CPU_BUSY_CYCLE` sites remain, both counter-bounded). Success-path
sequence unchanged (first poll immediate; post-write TX_READY
wait retained). Residuals, descending:

1. **MED-2/MED-3 unchanged:** BUSY still waits indefinitely for a
   TXLEV interrupt that may never come (that's an interrupt wait,
   not a spin — param/write sleeps are interruptible), and the
   TXLEV-declined re-assert loop (MED-3) is untouched.
2. **Polltx still holds `spltty` for the whole burst** (C
   `:816,843-868`): bounded per char, but RX interrupts are
   masked for the entire synchronous drain. Only reachable with
   no IRQ (taimen console unit has one per DT); synthetic-N3
   opens would hit it.
3. **Timeout retry shape:** cleared-BUSY + wakeup lets the upper
   layer re-call `start` and re-spin 100k polls per attempt —
   schedulable busy-retry on dead HW instead of a hang. Acceptable
   first-light; note `seq` on dead HW will churn, not wedge.
4. `cngetc` returning 0 on timeout (vs blocking contract) can
   inject NULs into a panic/DDB poll loop that retries reads;
   same value as the pre-existing no-handle return. LOW.
5. `cnputc`/`cnpollc` IMR masking (MED-4) and the stale
   "never enabled" comment are **not** addressed by C.

Process: `patches/0001` still embeds S (unbounded). Regenerate
0001 from C and re-run Tier-1 cmp before any VM build claims to
prove the wedge; §1 gate 1 otherwise tests the old spins.

## 6. Checks run (this review)

- Full reads: S `kernel/qcuartdm.c` (1221 lines), C delta by
  unified diff vs task03-before copy, `qcuart.c` (641 lines),
  relevant `msm_serial.c` sections, `tty.c` TIOCSETA/`ttyopen`,
  `tty.h` macros, `pluart.c` offsets, plan §§3–6.
- Baud recompute script (19.2 MHz, driver algorithm incl.
  `bestdiff*100/baud` truncating division) over all OpenBSD `B*`
  rates: table in §2.1; `B76800` leak and 115200 firmware branch
  confirmed numerically. Non-standard hits sampled (12500, 75000,
  150000, 300000 …) confirm the programmed branch is reachable.
- Host syntax: `gcc -fsyntax-only -nostdinc -D_KERNEL` vs real
  8.0 headers (`/tmp/opencode_a1/src`, `machine`→arm64 include)
  on C: **rc=0** (only host-gcc `bounded`-attribute warnings from
  `systm.h`). Host-only; not a tree build (§1 VM gate still owed).
- Patch extraction: embedded `qcuartdm_fdt.c` in `patches/0001`
  == S exactly (1221 lines); != C (121 +/- lines, spin patch).
- Spin-site inventory: S 7 unbounded sites (§3 H1); C 2 bounded
  sites (`qcuartdm_wait_sr`, `reset_dm_count` loop).
- No QEMU runs, no VM builds, no Pixel contact, no code edits.
  `kernel/qcuartdm.c` was modified concurrently by agent03 during
  the review (not by this review); `git status` otherwise shows
  only pre-existing parallel-agent changes.

## 7. Before HW (lead checklist, in order)

1. Regenerate `patches/0001` from C; Tier-1 VM build both configs.
2. Decide MED-1 (tolerance comparison + programmed-branch policy)
   and record `CSR(115200)` (firmware — §2.1) in the commit.
3. Decide MED-3 fix (clear TXLEV when intr-dispatched `l_start`
   declines) — cheap, no HW needed to justify.
4. Pin the §3 LOW-2(c) attach strings; update HW6 for
   `B76800`/CRTSCTS/CS7 branches actually implemented (MED-6).
5. N3: waived-or-run per MED-6(c), with PL011 assertions.
6. HW probes for MED-2 (TXLEV at TFWR=0: HW1 attach garble check +
   HW5 console write) and MED-5 (HW3 paste/`cat` burst for RF
   packing; single-char stale behaviour).
