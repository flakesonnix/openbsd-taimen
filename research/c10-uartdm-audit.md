# C.10 / A3 — UARTDM completion audit (`qcuartdm.c`)

Date: 2026-12-20. Scope: read-only audit of the UARTDM driver against
Linux `msm_serial.c`. No driver edits (this file is the only output).

## 0. Load-bearing state discrepancy (read first)

The task premise — *"console + tty wedge + bounded polls after agent03
patch, review CURRENT disk state"* — **does not match the worktree this
audit was spawned in**:

| Tree | File | Size | SHA-256 (prefix) | tty wedge | bounded polls |
|---|---|---|---|---|---|
| worktree `main` @ `2f6a375` (HEAD) | `kernel/qcuartdm.c` | 393 lines, 13409 B | `a743c514c5f4…` | **absent** | **absent (unbounded)** |
| branch `c9-qualcomm-drivers` @ `c40cf0d` | `kernel/qcuartdm.c` | 1296 lines | `cfc3c0a8e7f7…` | present | present |

Evidence: `git status` clean for `kernel/qcuartdm.c` (mtime 2026-12-20
04:44, before C.10 spawned); header of the on-disk file says
*"deliberately no tty(4) wedge, no interrupt handler and no DMA/BAM
yet"* (`kernel/qcuartdm.c:29-35`, main) and the poll comment says
*"(Unlike Linux this spin is unbounded…)"* (`kernel/qcuartdm.c:186-188`,
main). The bounded-poll delta is identifiable exactly: comparing
`/tmp/opencode/qcuartdm-task03-before.c` (1221 lines, tty wedge,
unbounded) with the c9-branch file (1296 lines) shows the only change
is `QCUARTDM_POLL_TIMEOUT` + `qcuartdm_wait_sr()` + bounded
`qcuartdm_reset_dm_count()/cnputc()/cngetc()/start()` callers — i.e.
the c9-branch file *is* the "agent03 patch" content, already committed
upstream of C.10 on that branch, but **not present on `main`**.

Consequence: this audit covers both states, labelled

- **[main]** — `kernel/qcuartdm.c` @ `main`/`2f6a375`, 393 lines (v0 polled console only), and
- **[tty]** — `c9-qualcomm-drivers:c40cf0d:kernel/qcuartdm.c`, 1296 lines (console + tty wedge + bounded polls; extracted to `/tmp/opencode/c10-a3-c9.c` for line-accurate reading — line numbers below refer to that file).

If the parent merges the [tty] snapshot (or an agent03 re-roll of it)
into the C.10 tree, [main]-only findings (F1) retire; all other
findings apply to [tty] as cited. If neither lands, F1 is a BLOCKER:
there is no tty path at all.

Method / references:

- Linux reference fetched via webfetch from
  `https://raw.githubusercontent.com/torvalds/linux/master/drivers/tty/serial/msm_serial.c`
  (1941 lines, sha256 `495b314a7b6a3733…`, identical to the pre-fetched
  `/tmp/opencode/c10/msm_serial.c`; all `msm_serial.c:N` citations are
  to that line numbering).
- DT facts: `/tmp/opencode/msm8998.dtsi:2553-2561` and decompiled taimen
  DTB (`/tmp/opencode/c10-a4/taimen-base.dts:2017-2026`,
  `research/taimen-dtb.md:122`): node `/soc/serial@0c1b0000`,
  `qcom,msm-uartdm-v1.4`, reg `0xc1b0000/0x1000`, IRQ
  `GIC_SPI 114 LEVEL_HIGH` (DTB `<0 0x72 0x00>`), clocks `core`/`iface`
  (GCC gated UART clock for this instance is **id 69**
  `GCC_BLSP2_UART2_APPS_CLK`, SRC id 28, hashed cell `0x1e1965a3` —
  see sibling `docs/msm8998-clock-dependencies.md:29-33,60-74`,
  corroborated by `c9:kernel/qc8998gcc.c:289-300`).
- OpenBSD reference: `qcuart.c` (openbsd/src master, fetched) —
  `qcuartcngetc()` is an unbounded `for(;;)` blocking loop; the tty
  wedge in [tty] is modelled on it.
- Prior in-repo audits: `research/c6-review.md`, `research/early-console.md`,
  `research/uartdm-attach-test.md` (findings M2/N3 there are subsumed
  below with fresh line numbers).

Severity scale: **BLOCKER** = hardware dead / hang / data loss on the
affected path; **HIGH** = path broken for a supported use-case;
**MEDIUM** = degraded/races, needs HW confirmation; **LOW** =
cosmetic/stale comment/export drift.

## 1. Register map verification (vs Linux)

All offsets/bits *present* in either driver match Linux. The problem
is registers *absent* in [main] and *defined-but-unused/underused* in
[tty]. Linux layout (`msm_serial.c:33-147`):

| Offset | Read | Write | [main] | [tty] |
|---|---|---|---|---|
| 0x00 | MR1 | MR1 | — | `134-136` (RX_RDY_CTL b7, CTS_CTL b6) |
| 0x04 | MR2 | MR2 | — | `137-151` |
| 0x08 | SR (RX_RDY b0, TX_READY b2, TX_EMPTY b3, OVERRUN b4, PAR_FRAME b5, RX_BREAK b6) | CSR (baud code) | SR only `90-93` | SR `152-158` + CSR `159` |
| 0x0c | RF (non-DM) | TF (non-DM) | — (DM only) | — (DM only) |
| 0x10 | **MISR** | **CR** (RESET_RX 1<<4, RESET_TX 2<<4, RESET_ERR 3<<4, START_BREAK 5<<4, STOP_BREAK 6<<4, RESET_STALE_INT 8<<4, STALE_EVENT_ENABLE 80<<4, FORCE_STALE 4<<8, RESET_TX_READY 3<<8, TX_EN b2, RX_EN b0) | CR only `94-99` | CR+MISR `160-171` |
| 0x14 | **ISR** (TX_READY b7) | **IMR** (TXLEV b0, RXSTALE b3, RXLEV b4, DELTA_CTS b5, CURRENT_CTS b6, RXBREAK_START b10) | ISR/IMR `100-102` (TX_READY only) | `172-180` full |
| 0x18 | IPR (stale timeout; LSB mask 0x1f, DM MSB mask 0xffffff80) | IPR | — | `181-183` |
| 0x1c | TFWR | TFWR | define only `103`, never written | `184`, written `785` (=0) |
| 0x20 | RFWR | RFWR | — | `185`, written `786` (=1) |
| 0x34 | DMRX | DMRX | — | `186`, written `544` (0xffffff) |
| 0x38 | RX_TOTAL_SNAP | — | — | **absent** (Linux `147`, used `585,741`) |
| 0x3c | DMEN (1.4 BAM: TX b2, RX b3; <1.4 DM: TX b0, RX b1; SC b4/b5) | DMEN | `104`, written 0 at `174` | `187`, written 0 at `313,790` |
| 0x40 | NCF_TX (DM mode; non-DM this offset is MISR_MODE) | NCF_TX | `105` | `188` |
| 0x50 | RXFS (packing count: bits 7-9 buf count) | — | — | define `189`, **never read** |
| 0x70 | RF (DM) | TF (DM) | `106-107` | `190-191` |

Window check `QCUARTDM_SPACE=0x74` ([main] `:110`, [tty] `:194`)
covers 0x70 word access; DT window is 0x1000 — safe.

Verdict: no wrong offsets. Findings are about *programming* (or not)
the registers above, detailed in §5–§8.

## 2. Early-console path (`cnputc`/`cngetc`/`cnpollc`) — correctness

### 2.1 TX sequence — faithful to Linux poll path (both trees)

Linux `msm_poll_put_char` (`msm_serial.c:1519-1544`): mask IMR →
`msm_reset_dm_count(1)` → wait `SR_TX_READY` → write TF → wait
`SR_TX_READY` → restore IMR. `msm_reset_dm_count`
(`msm_serial.c:444-449`) → `msm_wait_for_xmitr` (`409-421`: wait
`SR_TX_EMPTY`, break early on `ISR_TX_READY` bit7, bounded
500000×1µs, then `CR=RESET_TX_READY`) → write `NCF_TX=count` →
readback `NCF_TX`.

[main] `qcuartdm_reset_dm_count:191-201` + `qcuartdmcnputc:203-218`
reproduce this exactly minus IMR masking (IMR is 0 in console-only
mode, so harmless) and minus the bound (the two `SR_TX_READY` spins
at `:213,:216-217` are unbounded — but so are Linux's poll spins at
`1532,1539`; Linux only bounds the TX_EMPTY wait). [tty]
`qcuartdm_reset_dm_count:348-370`, `qcuartdm_wait_sr:325-336`,
`cnputc:372-388` bound every wait at `QCUARTDM_POLL_TIMEOUT=100000`
(`:205`) and drop the char on timeout. That is a strict improvement
over both [main] and Linux for a dead clock, at the cost of silent
output truncation in panic paths (each dropped char still burns
100k polls first). **Correct.**

**NCF_TX semantics (verified):** NCF_TX is the DM-transfer character
count the host commits to write into TF *after* latching it. Linux
console/PIO latches the *total* batch count then writes packed
4-char words (`msm_serial.c:862,908,1636`); poll/x_char latches 1.
Both drivers latch 1 per TF write — consistent pairing, no desync.
The readback (`[main]:200`, `[tty]:368`) matches Linux `448` and is
the bus-ordering flush; keep it.

Residual console-TX risks:

- **F-console-TX-1 [MEDIUM, [tty] only]** `cnputc`/`cngetc` never mask
  IMR or raise `spltty`. Linux poll paths save/restore IMR
  (`msm_serial.c:1505-1514,1525-1543`) precisely so a hard IRQ cannot
  interleave a second `RESET_TX_READY`+`NCF_TX` latch between the
  console's latch and its TF write (byte stolen/garbled), nor steal
  an RF word during DDB input. In [tty] after `open()`, RX/TX IMR
  bits are live (`:951-954,884`), so DDB `cnputc` races
  `qcuartdm_start()`/`qcuartdm_intr()`. In [main] IMR≡0, not a bug.
- **F-console-TX-2 [LOW, [tty]]** Timeout after a successful
  `reset_dm_count` (latch done, `SR_TX_READY` wait times out,
  `cnputc:384-385` drops char) leaves `NCF_TX=1` pending in HW.
  Next writer re-latches via `RESET_TX_READY` first (`:366`), which
  is the same self-healing Linux assumes; residual risk only if
  RESET_TX_READY does not cancel a pending count. HW-confirm item.

### 2.2 RX sequence — the packing-buffer hole (both trees)

`cngetc`: [main] `:220-232` unbounded spin on `SR_RX_READY` then
`RF & 0xff`; [tty] `:390-403` bounded spin, **returns 0 on timeout**
(`:399-400`).

- **F-console-RX-1 [BLOCKER for interactive console/DDB input,
  conditional on packed-word RF reads — see §6.1]** In UARTDM (DM)
  mode an RF read returns a 32-bit word packing up to 4 chars.
  Linux's DM paths are unambiguous: `msm_handle_rx_dm` reads words
  with `ioread32_rep(...,buf,1)` and delivers up to 4 chars/word
  (`msm_serial.c:758-790`); `msm_poll_get_char_dm` keeps a static
  `slop` word + residue count across calls (`1458-1497`).
  `& 0xff` (both trees) discards bytes 1–3 of every word. For
  human-typed input arriving ≤1 char per word this is masked, but
  any burst/paste/DDB scripted input loses ~75% of chars.
  (The non-DM `msm_poll_get_char_single:1447-1456` does use `&0xff`
  — [main]/[tty] copied the non-DM shape onto DM hardware.)
- **F-console-RX-2 [HIGH, both]** Trailing partial words: chars in
  the RX *packing buffer* (RXFS count >0) do not assert
  `SR_RX_READY` until the stale timeout flushes them (Linux poll
  comment `msm_serial.c:1471-1474`). Linux handles this with
  RXFS-count check + `CR_CMD_FORCE_STALE (4<<8)` + stale rearm
  (`1475-1485`). Neither driver ever reads RXFS (0x50), never issues
  FORCE_STALE, and [main] never enables stale events at all
  (`qcuartdm_init_hw:170-179` has no stale rearm). A lone short
  input (e.g. just `\n` after 3 chars, or any <4-char final burst
  if the firmware IPR stale timeout is 0/disabled — IPR is never
  programmed, §5.3) can sit forever: [main] `cngetc` spins
  unbounded (`:228-229`), [tty] returns NUL (`:399-400`).
- **F-console-RX-3 [MEDIUM, [tty]]** Returning 0 on timeout
  conflates "no char" with a real NUL. OpenBSD `cn_getc` contract
  (cf. `qcuartcngetc`, unbounded blocking loop) is *block until a
  char arrives*; DDB's polled reader has no timeout-retry based on
  a 0 return distinct from input. Bounded-is-better-than-hang for
  bring-up, but the return value should be reviewed against how
  `db_readchar`/`cn_getc` callers treat 0 (and the `ioh==0` case
  already returns 0 in both trees, pre-existing).
- **F-console-RX-4 [MEDIUM, [tty]]** `qcuartdmcnpollc:405-409` is a
  no-op with the comment *"Interrupts are never enabled"* — false
  after tty `open()` (RX IMR enabled `:952-954`). Linux
  `msm_poll_get_char` masks IMR around polling (`1505-1514`).
  DDB-via-tty softintr path (`:666-673`, `db_rint`) works through
  the IRQ, but direct `cngetc` polling (breakpoint-entry DDB)
  races `qcuartdm_rx_intr` for RF words. [main] `cnpollc:234-238`
  no-op is correct there (IMR≡0).

Early-console output-only use (printk at 115200n8 under ABL) is
unaffected by F-console-RX-1/2; input is.

## 3. Attach path

### 3.1 [main] (393-line) attach — `qcuartdm_fdt_attach:297-372`

- Match `qcom,msm-uartdm-v1.4` | `qcom,msm-uartdm` (`:293-294`) —
  correct for MSM8998 v1.4; generic fallback is version-agnostic
  here because DMEN is always written 0 (§7).
- **F-attach-main-1 [BLOCKER, by-design v0]** No tty wedge: cfdriver
  is `DV_DULL` (`:141-144`), no `cdevsw`, `cn_dev` stays `NODEV`
  forever (`:256-261`). Only direct `cn_putc/cn_getc` (printk/DDB)
  work; `/dev/console` never routes through this driver, no getty,
  no userland serial. Non-console units map+bail (`:369-370` TODO).
  This is the single largest [main] gap and is exactly what [tty]
  closes.
- Clock: `pinctrl_byname(..., "default")` only (`:329`); explicit
  *"No clock_enable()/reset_deassert_all() here yet… clock is
  assumed firmware-running"* (`:320-324`). See §8/R1. The
  "no TLMM driver yet" comment (`:326-328`) is now stale on `main`
  (TLMM landed `2f6a375`, `kernel/qc8998tlmm.c`) but the call itself
  is harmless best-effort.
- Console-unit hardware init happens *only* via `qcuartdmcnattach →
  qcuartdm_init_hw` (`:252`), i.e. only if consinit ran or the
  `cn_tab==NULL` fallback fires (`:355-357`). If another console
  claimed `cn_tab`, attach still prints `": console"` (`:345`)
  without owning the console — misleading log, [LOW]. Fallback
  path double-maps registers (`sc_ioh` `:314-315` plus a second map
  inside cnattach `:249`) — harmless MMIO-wise, leaks a mapping.
- `sc_conspeed` (`:344`) is stored but unused except as the
  suspend/resume gate (`:380`, `sc_conspeed==0` ⇒ "not console") —
  works only because of the `B115200` fallback; fragile, [LOW].
- `qcuartdm_init_hw` (`:170-179`): `IMR=0, DMEN=0, RESET_RX,
  RESET_TX, TX|RX_ENABLE` — matches Linux earlycon DM setup
  (`msm_serial.c:1751-1755`: DMEN=0, RESET_RX, RESET_TX, TX_ENABLE)
  plus RX_ENABLE. Correct order (mask+DM-off before FIFO resets).

### 3.2 [tty] attach — `qcuartdm_fdt_attach:1148-1266`

Same mapping/console logic, plus:

- `qcuartdm_init_hw` for **every** unit (`:1182-1184`) — resets
  RX/TX FIFOs of non-console ports too; acceptable under autoconf
  exclusivity, noted.
- `cn_dev` filled from own major scan (`:1222-1229`,
  `cdevsw[maj].d_open == qcuartdmopen`) — same pattern as upstream
  `qcuart_attach_common`. Silent no-op if major not found [LOW].
- Hard IRQ: `fdt_intr_establish_idx(...,0,IPL_TTY,...)` (`:1249-1250`);
  DT says `GIC_SPI 114 LEVEL_HIGH`, Linux uses `IRQF_TRIGGER_HIGH`
  (`msm_serial.c:1237`) — consistent *if* OpenBSD's FDT IRQ parser
  honours the DT type cell. **Unverified on HW.**
- **F-attach-tty-1 [MEDIUM]** `softintr_establish` failure path
  (`:1232-1236`) returns before setting `sc_polltx=1` and before IRQ
  setup, yet `open()` will still enable RX IMR (`:951-954`) and
  `qcuartdm_rx_intr` would `softintr_schedule(NULL)` (`:581`).
  Practically unreachable (IRQ never established ⇒ handler never
  runs ⇒ TX waits forever in `TS_BUSY` instead). Fix: set
  `sc_polltx=1` / refuse open on this path.
- No-IRQ path sets `sc_polltx=1` (`:1245-1254`) and TX falls back
  to synchronous drain, but RX is then completely dead except via
  console `cngetc`; DDB-via-tty (`:666-673`) also dead. Documented
  in-code, [MEDIUM] for DT-without-interrupt configurations.

## 4. TTY path ([tty] only; absent on [main])

Structure (`cdev_tty_init(3,qcuartdm):256`, `DV_TTY:267-270`,
open `:910-997`, param `:680-805`, start `:807-908`, intr
`:595-628`, softintr `:630-677`) follows the upstream `qcuart`
pattern closely, including `param`'s `TS_BUSY` ttysleep wait
(`:713-724`, cf. `qcuart_param`) and softcar open. Register-level
defects, ordered by severity:

- **F-tty-RX-1 [BLOCKER, same root as F-console-RX-1]**
  `qcuartdm_rx_intr:562-563`: `c = RF & 0xff` per `SR_RX_READY`
  iteration — discards 3 of every 4 packed bytes (Linux DM FIFO
  reads are word-packed, §2.2). Interactive tty input at any burst
  rate is corrupt. The per-char `SR_RX_BREAK`→NUL/`TTY_FE` and
  `PAR_FRAME_ERR`→`TTY_FE` mapping (`:565-571`) is reasonable, but
  it operates on a snapshot `sr` re-read per word (`:556,576`) —
  with word reads the flags belong to the whole word, not byte 0.
- **F-tty-RX-2 [HIGH]** No RXFS/FORCE_STALE handling (explicit TODO
  `:586-592`): <4-byte residue relies entirely on the stale timeout
  pushing it into the FIFO. But IPR is practically never programmed
  (§5.3), so this relies on the ABL-left IPR. If firmware left
  stale timeout 0 or stale events disabled (init_hw doesn't enable
  stale; first enable is in `param:789` at open), short lines
  (the common case: `"ls\n"`) are delayed or lost.
  `qcuartdm_stale_rearm:540-546` itself is a faithful copy of
  Linux's trio (RESET_STALE_INT + DMRX=0xffffff +
  STALE_EVENT_ENABLE 80<<4, cf. `msm_serial.c:790-792`), and is
  called from `param:789` and resume `:1283` — but **only on the
  RXSTALE branch** in `rx_intr` (`:584-585`). Linux rearms
  unconditionally at the end of `msm_handle_rx_dm` (`:789-792`)
  and in `msm_start_rx_dma`/sw-mode (`:671-672,697-699`). A stale
  event consumed outside the handler (e.g. during the IMR=0 window
  or POll races) may never be re-armed [MEDIUM, subsumed by R4].
- **F-tty-TX-1 [BLOCKER until HW-verified]** `TFWR=0` assumption
  (`param:785`, rationale `:778-786`, header `:74-79`): TXLEV
  fires when FIFO level ≤ TFWR. TFWR=0 ⇒ fires only at *empty*,
  which the one-char-per-transfer design needs (handler
  `:616-621` clears BUSY and calls `l_start`). If TFWR=0 actually
  means "interrupt disabled" or the threshold encoding is
  different on UARTDM 1.4, the first tty `write()` sets `TS_BUSY`
  (`:884-904`) and waits forever — there is **no TX watchdog**
  (bounded polls guard only the pre-write waits `:892-894`; once
  the char is in TF, completion is pure IRQ). Linux instead uses
  `TFWR=10` (`msm_serial.c:1168`) with FIFO-filling PIO
  (`msm_handle_tx_pio:848-885`, NCF=batch count). The in-code
  comments honestly flag this as unconfirmed; it remains the
  top tty-TX risk. See R3.
- **F-tty-TX-2 [MEDIUM]** Polled fallback (`sc_polltx`) drains the
  whole outq synchronously *at spltty* (`start:816,843-868`):
  per char it calls `reset_dm_count` (waits TX_EMPTY/ISR_TX_READY)
  + `SR_TX_READY` waits + post-write wait. At 115200 that is
  ~87µs/char of wire time if the TX_EMPTY wait serialises to
  drain-per-char — seconds of spltty for a 4KB write, starving all
  tty IRQs. Bounded now (post-agent03), but bounded ≠ short.
  Marked "remove once IRQ verified" in-code (`:831-837`); correct
  instinct, keep the mark.
- **F-tty-TX-3 [MEDIUM]** Interrupt-path start timeout retry loop:
  on pre-write timeout, BUSY+TXLEV cleared and upper layer woken
  (`:895-900`) — if the cause is a dead clock, `ttwrite`→`start`
  immediately re-spins 2×100k polls at spltty, forever. Live-HW
  timeouts should not occur; dead-HW becomes a spltty livelock
  instead of the old unbounded hang. Acceptable, note for R3/R6.
- **F-tty-MODEM-1 [LOW]** No DELTA_CTS/CURRENT_CTS/RXBREAK_START in
  `sc_imr` ever (only RXLEV|RXSTALE|TXLEV, grep-verified);
  `TIOCMSET/BIS/BIC/DTR/CTR` are no-ops (`:1081-1087`),
  `TIOCMGET` returns soft `CAR|CTS|DSR|RTS` (`:1088-1091`) —
  matches Linux `msm_get_mctrl` (`msm_serial.c:1001-1004`)
  behaviour. Break ioctls use correct `START_BREAK/STOP_BREAK`
  encodings (`:1075-1080`). `qcuartdmstop` sets `TS_FLUSH`
  (`:1107-1117`) but the polltx loop (`:843-845`) doesn't check
  `TS_FLUSH` — flush is delegated to the line discipline on the
  next `l_start`, fallback-only [LOW].
- Open path calls `qcuartdm_param` at spltty (`:942-944`); `param`
  may `ttysleep` on TS_BUSY (`:713-724`). This mirrors upstream
  `qcuartopen`/`qcuart_param` exactly, so inherited-risk only.

## 5. Register programming vs Linux — detailed verification

### 5.1 MR1 (0x00)

Linux: `msm_startup:1212-1229` sets auto-RFR level
`fifosize>12 ? fifosize-12 : fifosize` (=52 for the 64-byte FIFO,
`msm_serial.c:1577`) into LEVEL0/LEVEL1 fields (DM mask
`0xFFFFFF00`); `msm_set_termios:1331-1337` sets
CTS_CTL|RX_RDY_CTL iff CRTSCTS; `msm_set_mctrl:1032-1041` toggles
RX_RDY_CTL with RTS; `msm_reset:1019-1021` clears RX_RDY_CTL.

[tty] `param:772-776`: CTS_CTL|RX_RDY_CTL iff CRTSCTS — correct.
**MR1-1 [MEDIUM]** Auto-RFR level left at firmware value (TODO
`:765-770`); no startup equivalent. If ABL left RFR level 0 /
RX_RDY_CTL semantics differently, HW flow-control behaviour is
firmware-defined, not driver-defined. No RTS handling at all
(`TIOCM*` no-op) — if CRTSCTS is on and peer expects RTS drop on
FIFO full, RX_RDY_CTL never deasserts. For 2-wire console use:
[LOW].

### 5.2 MR2 (0x04)

Linux `msm_set_termios:1291-1328`: parity [1:0] (NONE 0/ODD 1/
EVEN 2/SPACE 3), bits-per-char [5:4] (5→0,6→1,7→2,8→3 <<4),
stop-len [3:2] (ONE 1<<2, TWO 3<<2), read-modify-write preserving
ERROR_MODE (b6) and other bits.

[tty] `param:733-762`: identical masks/values, preserves b6.
Parity SPACE unavailable → PARENB&&!PARODD maps to EVEN (`:756`)
— OpenBSD termios has no CMSPAR; correct local choice.
**MR2 verdict: correct.** [main]: MR2 never touched — format frozen
at firmware 8N1; fine for console, not configurable [by-design v0].

### 5.3 CSR (0x08 write) + IPR (0x18) — baud programming effectively dead

Linux `msm_set_baud_rate:1127-1189` + `msm_find_best_baud:1058-1125`:
`target = clk_round_rate(core_clk, 16*baud)` (GCC changes the
*clock* per baud), divisor table `{1:0xff, 2:0xee, 3:0xdd, 4:0xcc,
6:0xbb, 8:0xaa, 12:0x99, 16:0x88, 24:0x77, 32:0x66, 48:0x55,
96:0x44, 192:0x33, 384:0x22, 768:0x11, 1536:0x00}` with rxstale
values, pick best `divisor ≤ round(target/16/baud)`; then
`CSR=code` (`:1147`), `IPR = (rxstale & 0x1f) | (DM mask &
(rxstale<<2))`, mask `0xFFFFFF80` for DM (`:1151-1161`),
`RFWR=(fifosize*3)/4`, `TFWR=10` (`:1164-1168`),
`CR=PROTECTION_EN`, then `msm_reset()` + TX|RX_ENABLE + IMR +
stale rearm (`:1170-1186`).

[tty]: table copied exactly (`:468-489`, verified entry-by-entry);
IPR encoding formula identical (`:526-528`); lookup
`qcuartdm_baud_lookup:496-530` at fixed `QCUARTDM_SRC_FREQ=19200000`
(`:213`). Computed with exact C integer semantics
(`divisor=(freq+8*baud)/(16*baud)`):

| baud | div | best entry | result | err | outcome |
|---|---|---|---|---|---|
| 9600 | 125 | 96 (0x44) | 12500 | 30.2% | EINVAL |
| 38400 | 31 | 24 (0x77) | 50000 | 30.2% | EINVAL |
| 57600 | 21 | 16 (0x88) | 75000 | 30.2% | EINVAL |
| 115200 | 10 | 8 (0xaa) | 150000 | 30.2% | firmware-path |
| 230400 | 5 | 4 (0xcc) | 300000 | 30.2% | EINVAL |
| 460800 | 3 | 3 (0xdd) | 400000 | 13.2% | EINVAL |
| 921600 | 1 | 1 (0xff) | 1200000 | 30.2% | EINVAL |

**No standard termios speed hits the 2% test at 19.2 MHz** (only
nonstandard exact divisors of 1.2 MHz: 100000, 37500, 50000, …).
So `baudprog==0` (CSR/IPR write, `:727-729`) is dead code for
termios-driven `param`, 115200 takes the firmware-untouched branch
(`:706-707`), everything else is EINVAL (`:708-709`).

- **F-baud-1 [HIGH for tty, n/a console]** Non-115200 tty speeds
  are impossible until the core clock is driven per-baud
  (Linux `clk_round_rate` ≈ GCC `clock_set_frequency` + lookup at
  the *actual* rate; the c9 GCC driver already has the exact-match
  freq table incl. 14745600 = 115200×16×8, `c9:qc8998gcc.c:234-250`).
  Wiring spec in R2. Console path: CSR never programmed by design
  in both trees — correct *iff* ABL truly leaves 115200n8 (§8/R1).
- **F-baud-2 [MEDIUM]** Tolerance test truncates:
  `bestdiff * 100 / baud > 2` (`:521`, integer division) accepts
  e.g. 2.99% error. Harmless today (dead branch), fix with R2.
- **F-baud-3 [LOW]** On a table hit, CSR/IPR are written *before*
  MR2/MR1 with no FIFO reset (Linux does `msm_reset()`:
  RESET_RX/TX/ERR/BREAK_INT/CTS/RFR + MR1 RX_RDY_CTL clear +
  DMEN=0, `msm_serial.c:1007-1026`) and without `PROTECTION_EN`.
  [tty] `param` does stale-rearm+DMEN=0+TX|RX_ENABLE after
  (`:789-792`) but no resets. Latent until R2 makes hits real.
- **F-ipr-1 [HIGH, subsumed by F-tty-RX-2]** Because IPR is only
  written on a (dead) table hit, the stale timeout that F-tty-RX-2
  relies on is whatever ABL left. Linux always programs IPR from
  the baud table. Until R2 lands, `param` should at minimum write
  the firmware-baud IPR entry (115200 → rxstale 1 → IPR encoding
  `(1 & 0x1f) | (0xFFFFFF80 & (1<<2))` = 1) rather than trust
  firmware — *if* HW confirms stale semantics (R4 test).

### 5.4 TFWR (0x1c) / RFWR (0x20)

Linux (`msm_set_baud_rate:1164-1168`): `RFWR = fifosize*3/4` (=48),
`TFWR = 10`, rewritten on every baud set. Note Linux's RXLEV path
derives count as `4 * read(RFWR)` (`:745`) — i.e. in DM mode the
RFWR readback carries the available-word count, consistent with
RFWR being a word-granular watermark register; the *written*
watermark units on 1.4 HW are exactly what [tty]'s TODO
(`:779-784`) flags as unconfirmed.

[tty] `param:785-786`: `TFWR=0`, `RFWR=1`.
- TFWR=0: see F-tty-TX-1 — BLOCKER-until-verified.
- RFWR=1: if units are words, RXLEV at ≥1 word (early, more IRQs,
  safe); if bytes, at ≥1 byte (also safe, chattier). Either way
  *functional*, but the drain loop's correctness depends on
  F-tty-RX-1's word handling, not on RFWR. [LOW as written]
- [main]: neither written; watermark = firmware. Irrelevant for
  polled console (SR polling), correct to leave.

### 5.5 TX FIFO handling

Linux PIO (`msm_handle_tx_pio:848-885`): one `reset_dm_count(N)`,
then while `SR_TX_READY`, pack ≤4 chars into a 32-bit word,
`iowrite32_rep(TF,buf,1)`, repeat; stop TXLEV when queue empty.
DMA path similar with `NCF_TX=count` (`:545`).

Both drivers: 1 char per transfer (`NCF=1`, single-byte TF write
in low byte). Register-correct (Linux poll/x_char do the same,
`msm_serial.c:908,1529-1536`), just IRQ-per-char at wire rate.
No FIFO-fill batching — acceptable first-light, [tty] header
`:72-79` says so. No defect beyond efficiency + F-tty-TX-1's
completion dependency.

### 5.6 ISR vs MISR usage

Overlays (Linux `msm_serial.c:127-129,171`): 0x10 read=MISR
(IMR-bit-encoded), 0x14 read=ISR (TX_READY b7). Linux IRQ handler
(`:952-991`): `misr=read(MISR); write(IMR,0); dispatch on
RXLEV|RXSTALE / TXLEV / DELTA_CTS / RXBREAK_START; write(IMR,imr)`.
`ISR_TX_READY` is used only in `msm_wait_for_xmitr` (`:414`).

- [main]: no MISR define; ISR_TX_READY read in `reset_dm_count`
  (`:194`) — correct overlay use, mirrors Linux wait. Reading ISR
  at 0x14 while IMR is written-only-there is safe (Linux does the
  same in poll context).
- [tty] `qcuartdm_intr:603,608,626`: `pending = MISR & sc_imr`,
  IMR=0 during handling, restore via shadow — faithful to Linux.
  **Verdict: correct.** Caveats: shadow-masking means unenabled
  bits (RXBREAK_START, DELTA_CTS) are invisible to the handler
  (intended, §4 F-tty-MODEM-1); `pending==0 → return 0` (`:604-605`)
  correctly handles spurious IRQs; TXLEV gated on `TS_BUSY`
  (`:616`) with `l_start` re-clearing TXLEV when the queue drains
  (`:822-825`) avoids an empty-TXLEV storm in the common path.
  Residual storm risk [MEDIUM, HW-confirm]: if RXLEV remains
  level-asserted because packing residue (RXFS>0, SR_RX_READY=0)
  keeps the FIFO "non-empty" after the SR drain, handler returns,
  IMR restored with RXLEV set → immediate re-IRQ loop. Linux
  avoids this by counting via RX_TOTAL_SNAP/RFWR and forcing
  stale; [tty] has neither (R4).

### 5.7 Stale-interrupt handling

Covered in F-tty-RX-2/F-console-RX-2. Summary of Linux vs drivers:

| Step | Linux | [main] | [tty] |
|---|---|---|---|
| IPR timeout program | every baud set (`:1161`) | never | dead branch only (`:729`) |
| RESET_STALE_INT+DMRX=max+STALE_ENABLE | handle_rx_dm always (`:790-792`), start_rx_dma (`:671-672`), sw-mode (`:697-699`), set_baud (`:1183-1185`) | never | param/resume/always-on-stale-branch only (`:543-545,584-585,789,1283`) |
| FORCE_STALE for packing residue | poll path (`:1478`) | never | never (TODO `:587-592`) |
| RXFS count read | poll (`:1475-1476`), RX_TOTAL_SNAP delta in IRQ (`:741-743`) | never | never (define only `:189`) |

### 5.8 DMEN (0x3c) implications

Linux DMEN bits are version-dependent (1.4 BAM TX b2/RX b3;
<1.4 DM TX b0/RX b1; SC enables b4/b5 — `msm_serial.c:135-143`)
and DMA paths toggle them around `reset_dm_count` with
version-specific ordering (`:539-548,674-683`). PIO paths never
set DMEN bits; `msm_reset`/earlycon explicitly write DMEN=0
(`:1025,1751`).

Both drivers write DMEN=0 once at init ([main] `:174`, [tty]
`:313`, plus [tty] param `:790`). **Verdict: correct and
sufficient for PIO** — TF/RF at 0x70 + NCF_TX are the CPU FIFO
interface in DMEN=0 mode (Linux `msm_handle_tx_pio` uses exactly
this). Two notes: (a) writing 0 is version-agnostic, so the
generic `qcom,msm-uartdm` match is safe for pre-1.4 parts in PIO;
(b) if ABL/firmware left a BAM channel armed (DMEN≠0), init_hw's
clear is load-bearing — it is present in both trees. Future DMA
work must use the 1.4 BAM bits (b2/b3) for MSM8998, per
[tty] TODO `:1260-1262`.

## 6. The two hardware-semantics questions the code cannot answer

### 6.1 Do DM-mode RF reads return packed words? (determines F-*-RX-1 severity)

All Linux DM RX code assumes yes (`ioread32_rep` word reads in
`msm_handle_rx_dm`, static slop word in `msm_poll_get_char_dm`),
*including* the PIO fallback where DMEN is cleared
(`msm_start_rx_dma` sw_mode `msm_serial.c:691-703` → interrupts →
`msm_handle_rx_dm`). The drivers' `& 0xff` assumes no (1 char/read,
true only for non-DM `msm_handle_rx` on the 0x0c register).
**Settle on HW:** with DMEN=0, send a 4+ char burst from a host
UART at 115200, read RF once when RX_READY asserts, dump all 4
bytes. If packed, F-console-RX-1/F-tty-RX-1 are BLOCKERs as
written; fix = R4's slop-word drain.

### 6.2 TFWR=0 / RFWR=1 semantics on UARTDM 1.4 (determines F-tty-TX-1)

Linux uses TFWR=10/RFWR=48 (bytes-or-words as programmed values).
[tty] uses 0/1 with a units TODO. **Settle on HW:** program
TFWR=0, fill TX with 1 char (NCF=1), observe whether TXLEV (MISR
b0) asserts at FIFO empty; repeat TFWR=1,2,10. Same for RFWR
RXLEV threshold vs bytes-in-FIFO. Until then, tty TX completion
is an unproven assumption.

## 7. Clock path (cross-cutting, gates everything)

Neither tree calls any clock API in `qcuartdm.c`
([main] `:320-324`, [tty] `:1171-1179` — both comments say "no
provider yet", which is **stale on the c9 branch**: `qc8998gcc.c`
there implements gated UART branch+RCS control, refcounting, and
the exact-match freq table, incl. this instance's core id 69 /
iface id 54 via hashed DT cells `0x1e1965a3`/`0x8f283c1d`,
`c9:qc8998gcc.c:289-300,234-250`; on `main` no GCC file exists in
`kernel/` at all).

- Linux probe gets `core`+`iface` clocks (`msm_serial.c:1829-1836`),
  `msm_init_clock` enables both (`:1196-1197`), console setup also
  enables (`:1705`), shutdown/pm disable.
- Early console *cannot* enable clocks (consinit precedes
  autoconf/provider attach) in any tree — ABL must leave the UART
  clocked. That assumption is documented in both headers
  ([main] `:37-45`, [tty] `:46-55`) and is the standing bring-up
  risk (`research/c6-review.md` M2, `research/early-console.md:413`).
- **F-clock-1 [BLOCKER for non-console tty ports and for
  suspend/resume; HIGH for console robustness]** Without
  `clock_enable(core)+clock_enable(iface)` in attach/open (and
  re-enable in resume), every non-console UARTDM (e.g. BLSP1 BT
  UART) is dead on HW — its clock is certainly not firmware-on in
  the same way — and a console UART whose clock ABL gated after
  handoff, or that the kernel's PM/idle later gates, reads back
  garbage/zero: [main] hangs in unbounded spins, [tty] drops chars
  (`cnputc`) / loses RX. [tty] `activate` resume (`:1279-1292`)
  re-runs `init_hw` but no clock enable and no `param` restore
  (MR1/MR2/CSR/IPR/TFWR/RFWR lost if the block power-collapsed;
  sim. [main] `:387-389` re-runs init_hw only).

## 8. Remaining-work specification (hardware-blocking order)

Ordered as tasked: clock → baud/CSR(+IPR) → TFWR → RX packing,
then the follow-on fixes. Each item: change, anchor file:lines,
HW acceptance test.

### R1. Wire clock enable (BLOCKER)

- In [tty] `qcuartdm_fdt_attach` (`:1171-1180` comment site) and
  `open`/resume: `clock_enable` for DT clocks `core` then `iface`
  (order per Linux `msm_init_clock:1196-1197`; iface first is also
  defensible — match GCC provider expectations), `reset_deassert`
  if the DT exposes resets (taimen node shows none in the DTS
  dumps — confirm in effective DTB). Enable is refcounted by the
  c9 GCC provider; pair with disable in close/shutdown only for
  non-console units (console must stay on for panic output —
  Linux keeps console clock via `msm_console_setup` enable and
  never disables it on the console port).
- Requires the GCC driver in-tree: on `main` this item is blocked
  on landing `qc8998gcc` (c9 patch 0002); on c9-branch trees it is
  pure wiring. Delete the stale "no provider" comments ([tty]
  `:52-54,1172-1175`, [main] `:41-42,321-324`).
- `activate` resume ([tty] `:1279-1292`, [main] `:387-389`):
  re-enable clocks *before* `init_hw`, then re-run `param` (tty)
  to restore MR1/MR2/CSR/IPR/TFWR/RFWR if the block lost power.
- HW test: cold boot with ABL clock left on (baseline), then a
  variant where the shim/ABL does *not* enable BLSP2 UART (or
  gates it post-handoff): console must still appear after attach;
  BT/BLSP1 UART must open and pass chars. Register-read sanity:
  `SR` must not read all-0/all-1 with clock off vs on.

### R2. Real baud programming: CSR+IPR from actual core rate (HIGH)

- Replace fixed `QCUARTDM_SRC_FREQ` lookup ([tty] `:496-530,703-709`)
  with Linux's algorithm (`msm_serial.c:1058-1189`): for requested
  baud, ask the GCC provider to round/set the core rate
  (c9 `qc8998gcc` freq table is exact-match only — nearest-rate
  selection must live in qcuartdm or the provider), compute
  divisor/code/rxstale at the *achieved* rate, write CSR+IPR,
  then `msm_reset`-equivalent (RESET_RX/TX/ERR, MR1 RX_RDY_CTL
  clear, DMEN=0), TX|RX_ENABLE, stale rearm. Fix the truncating
  tolerance test (`:521`) to round-to-nearest percent or compare
  `diff*100 > 2*baud`.
- 115200 must go through the programmed path (rate 14745600,
  divisor 8, code 0xaa, rxstale 1 on the c9 table) — retiring the
  firmware special case (`:706-707`) is the HW acceptance proof
  that CSR/IPR writes do what Linux says.
- HW test: loopback or host-UART at 9600/57600/115200/460800,
  verify framing + measured baud (scope/UART capture), verify
  termios `B38400` etc. no longer EINVAL.

### R3. TFWR semantics + TX completion watchdog (BLOCKER until verified)

- HW-probe first (§6.2): determine TFWR threshold encoding and
  whether 0 fires TXLEV at empty on UARTDM 1.4. Record result in
  the `:778-786` comment; set TFWR accordingly (if 0 is invalid,
  use Linux's 10 and switch to batch PIO: `reset_dm_count(N>1)` +
  packed TF writes per `msm_handle_tx_pio:862-881`, which also
  fixes the IRQ-per-char inefficiency and F-tty-TX-2's drain cost).
- Add a TX completion watchdog regardless: if `TS_BUSY` persists
  beyond a baud-scaled timeout with no TXLEV, clear BUSY, disable
  TXLEV, wake writers (mirror the pre-write timeout handling at
  `:895-900`). A stuck-BUSY tty write must never be unkillable.
- HW test: 64KB write at 115200 and 9600 completes, no stuck
  BUSY after `^C`/close mid-write, `TXLEV` count sane.

### R4. RX packing: word reads + slop residue + stale flush (BLOCKER if §6.1 confirmed)

- `qcuartdm_rx_intr` ([tty] `:549-593`): on `SR_RX_READY`, read a
  full RF word, deliver up to 4 bytes (respecting a count derived
  like Linux: RX_TOTAL_SNAP delta on RXSTALE, else RFWR-readback×4
  — needs `QCUARTDM_RX_TOTAL_SNAP 0x38` define + `sc_old_snap`
  state, [tty] softc `:215-235`). Keep a per-unit slop word +
  residue count for the console path (Linux `msm_poll_get_char_dm`
  shape) shared by `cngetc`.
- `cngetc` ([main] `:220-232`, [tty] `:390-403`): serve residue
  bytes first; when `SR_RX_READY==0` but RXFS packing count >0,
  issue `FORCE_STALE (4<<8)`, read the word, then
  RESET_STALE_INT+DMRX=max+STALE_ENABLE (Linux `:1478-1484`).
  Decide the timeout return value per F-console-RX-3 (blocking
  contract vs drop) with the DDB callers in view.
- Rearm stale unconditionally at `rx_intr` exit (Linux `:790-792`),
  not only on the RXSTALE branch.
- HW test: host sends bursts of 1..9 bytes incl. trailing `\n`
  with no following traffic; every byte delivered once, in order,
  with < stale-timeout latency (and with FORCE_STALE, ~immediate).

### R5. Console/IRQ mutual exclusion (MEDIUM)

- `cnpollc(on)` ([tty] `:405-409`): on=1 → save+clear IMR (and
  spltty where available), on=0 → restore (Linux `:1505-1514`).
  `cnputc`/`cngetc`: same IMR save/restore around the sequence
  (Linux `:1525-1543`), or raise to `spltty` for the duration —
  pick one and apply consistently; `reset_dm_count` callers in
  `start()` already run at spltty ([tty] `:816`).
- HW test: DDB entry via breakpoint while tty output in flight;
  typed DDB commands neither lost nor duplicated.

### R6. Polltx fallback latency (MEDIUM, fallback-only)

- Batch the fallback drain (NCF=chunk, packed writes) or drop the
  per-char TX_EMPTY wait in favour of `SR_TX_READY`-only waits
  (FIFO space) in `start:843-868`; at minimum, re-drops spltty
  between chunks. Remove entirely once R3's IRQ path is
  HW-verified (in-code TODO `:831-837`).

### R7. MR1 startup programming (MEDIUM/LOW)

- In attach or first `param`, set auto-RFR level from FIFO size
  (Linux `msm_startup:1212-1229`, fifosize 64 → level 52, DM mask
  `0xFFFFFF00` on LEVEL1) instead of trusting firmware; keep the
  CRTSCTS `param` handling (`:772-776`). RTS toggling via
  `TIOCM*` stays no-op until modem pins exist — document at the
  ioctl (`:1081-1087`).

### R8. Attach-path hygiene (MEDIUM/LOW bundle)

- [tty] softintr-failure path (`:1232-1236`): set `sc_polltx=1`
  (or fail open with ENXIO) — F-attach-tty-1.
- Double register mapping on the cnattach fallback ([main]
  `:314-315`+`:249`, [tty] `:1165`+`:1213-1214`): reuse `sc_ioh`
  for the console handle instead of re-mapping.
- [main] ": console" log when another console owns `cn_tab`
  (`:343-357`): only print/claim when actually installed.
- `sc_conspeed==0` as console flag ([main] `:380`): replace with
  an explicit `sc_console` bool (also fixes the
  stdout_speed==B115200 ambiguity).

### R9. Tree-state / patch sync (process, do first)

- Land exactly one driver state in the C.10 tree: either [main]
  v0 (console-only, F-attach-main-1 stands as the known scope) or
  the [tty] snapshot. Regenerate `patches/0001-qcuartdm-driver.patch`
  from the landed `kernel/qcuartdm.c` and re-verify with
  `tools/verify_patches.sh` (the c9 branch carries its own
  regenerated 0001; `main`'s 0001 embeds the 393-line v0 — mixing
  trees silently desyncs patch vs repo file, which is how this
  audit's premise diverged from disk).
- Update the stale header claims wherever they landed: [tty]
  `:46-55` ("no OpenBSD provider yet" for GCC) and `:1171-1179`
  contradict the same patchset's `qc8998gcc.c`; [main] `:37-45,
  320-328` TLMM comment predates `2f6a375`.

## 9. Findings index

| ID | Sev | Where | One-liner |
|---|---|---|---|
| F1/state | BLOCKER | worktree vs premise | Disk is [main] v0 (no tty, unbounded polls); premise's [tty] file exists only on `c9-qualcomm-drivers` |
| F-clock-1 | BLOCKER (non-console/resume), HIGH (console) | [main] `:320-324`, [tty] `:1171-1179`, resume [tty] `:1279-1292` | No `clock_enable` anywhere; firmware-clock assumption load-bearing |
| F-tty-TX-1 | BLOCKER until HW-verified | [tty] `:74-79,785,884-904` | TFWR=0 TXLEV-at-empty assumption + no TX watchdog |
| F-tty-RX-1 / F-console-RX-1 | BLOCKER (if packed, §6.1) | [tty] `:563`, both `cngetc` RF reads | `RF & 0xff` discards 3 of 4 packed bytes |
| F-tty-RX-2 / F-console-RX-2 / F-ipr-1 | HIGH | [tty] `:586-592,729`, [main] init_hw | No RXFS/FORCE_STALE; IPR never programmed → stale flush is firmware luck |
| F-baud-1 | HIGH (tty) | [tty] `:213,496-530,703-709` | Fixed 19.2 MHz lookup: no standard baud ≤2%; CSR/IPR dead path; non-115200 = EINVAL |
| F-console-TX-1 / F-console-RX-4 | MEDIUM | [tty] `:372-409` | No IMR masking/spltty in cnputc/cngetc/cnpollc; `cnpollc` comment false post-open |
| F-tty-TX-2/-3 | MEDIUM | [tty] `:816,843-900` | Polltx drain at spltty (per-char wire-time); dead-clock retry livelock in IRQ start |
| F-attach-tty-1 | MEDIUM | [tty] `:1232-1236` | softintr-fail path leaves polltx=0 with no IRQ → stuck BUSY |
| F-console-RX-3 | MEDIUM | [tty] `:399-400` | Bounded cngetc returns NUL on timeout (contract question) |
| F-baud-2/-3 | MEDIUM/LOW | [tty] `:521,727-729` | Tolerance truncation; CSR/IPR write without reset sequence |
| MR1-1 | MEDIUM/LOW | [tty] `:765-776` | Auto-RFR level never programmed (firmware value trusted) |
| F-attach-main hygiene | LOW | [main] `:249,314-315,343-357,380` | Double-map, misleading ": console", conspeed-as-flag |
| R9/state | process | `patches/0001` | Patch must be regenerated from whichever tree lands |

Verified-correct (no action): register offsets/bits present (§1);
MR2 programming ([tty] `:733-762`); NCF_TX latch+readback pairing
(both); DMEN=0 init order (both); MISR-based IRQ dispatch with
IMR mask/restore ([tty] `:603,608,626`); ISR_TX_READY use in
`reset_dm_count` (both, mirrors Linux `:414`); `init_hw` sequence
IMR=0→DMEN=0→RESET_RX→RESET_TX→TX|RX_EN (both, mirrors Linux
earlycon `:1751-1755`); stale-rearm trio encoding ([tty] `:541-546`
= Linux `:790-792`); break ioctl encodings ([tty] `:1075-1080`);
soft-carrier `TIOCMGET` (matches Linux `msm_get_mctrl`).

## 10. Bottom line

On `main` as-is: a correct-but-minimal polled console whose TX path
is faithful to Linux `msm_poll_put_char`, whose RX path shares the
packing-buffer holes above, and which has no tty device at all.

On the c9/agent03 [tty] snapshot: a structurally sound qcuart-style
wedge with correct MR2/MISR/DMEN/NCF handling and bounded polls,
blocked for real hardware by exactly four things, in order:
(1) no clock enable wiring, (2) dead CSR/IPR baud programming at a
fixed 19.2 MHz assumption, (3) unproven TFWR=0 TX completion with
no watchdog, (4) byte-at-a-time RF reads against a word-packed DM
FIFO with no RXFS/FORCE_STALE residue handling. R1–R4 + two
half-day HW probes (§6) close all four; R5–R9 are follow-on hygiene.
