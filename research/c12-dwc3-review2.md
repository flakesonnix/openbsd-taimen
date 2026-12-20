# C.12 finish (G6) — independent review of final `kernel/qcdwc3dev.c`

Status: **READ-ONLY review, no code edited.** Owns only this file.
Subject: `kernel/qcdwc3dev.c` (1048 lines, sha256
`668e17c0d1d33ab0a766f6a644409e018f81084e81dd99d53d89da62d38e6d83`),
the post-fix version (rings alloc, RX arm, `dr_mode` check, DALEPENA
fix, line-coding length check, TX ring offset).
Baseline packs: `research/c12-dwc3-registers.md`,
`research/c12-cdc-acm.md`. Prior review
(`research/c12-final-review.md`, v2/1042-line snapshot) was used only to
avoid re-reporting closed items under old numbers; findings below are
re-derived from the current file.

> **Snapshot note:** `patches/0006-qcdwc3dev.patch` was regenerated at
> 12:27 during this review (stale 1042-line body → in sync). Verified at
> snapshot *after* regeneration: `tools/verify_patches.sh` → PASS
> (applied=6, drivers checked=4 ok=4, incl. `0006-qcdwc3dev.c ==
> kernel/qcdwc3dev.c`); `tests/test_cdc_acm_desc.py` → 4/4 OK. Source
> hash above was stable for the whole review. Linux `ep0.c`/`core.h`
> (6.12.y, googlesource) were fetched only to adjudicate two pack
> ambiguities (STATUS2/3 selection, event bit 0); citations to it are
> marked "Linux xref".

## 0. Bottom line

Descriptors and the six named post-fixes are present and correct **in
the source file**. The driver is still **not hardware-ready**: one
critical endpoint-numbering error makes the advertised bulk/notify
endpoints unreachable, EP0 status-stage selection deviates from the
register pack on 4 of 5 paths, stall recovery does not re-arm, and
the polled RX path deadlocks a blocked reader. Counts: **1 Critical,
3 High, 8 Medium, 9 Low, 1 Info** (details §11 tally).

## 1. Post-fix items — verified in source

| Claimed fix | Where | Verdict |
|---|---|---|
| `sc_rings[]` allocated + LINK TRBs | `kernel/qcdwc3dev.c:708-721` | PASS. 3 rings × 8 TRBs, `memset(0)`, LINK at `[7]` → ring base, `HWO=1, CHN=1, IOC=0` (`:719-720`). Notify ring `[0]` allocated but never used (§6/M7). |
| RX arm at SET_CONFIGURATION + re-arm on completion | `:471-480`, `:607-612` | Present and structurally right (single NORMAL TRB, `512-residual` length, re-init+STARTTRANSFER). **But targets the wrong physical EP — see Critical C1.** |
| `dr_mode="peripheral"` match gate | `:659-670` | PASS. Exact `strcmp`, `len<=0` reject, forced NUL at `:669` (a >15-byte prop truncates safely to mismatch). Correctly cedes to host driver otherwise (pack context `research/c12-dwc3-registers.md:511-522`). |
| DALEPENA written with read-modify-write | `:466-470` | PASS as a *form* fix: `rd4(DALEPENA)\|bits`, no longer writes the offset `0xc720` as data. **The bits themselves are wrong — see C1.** |
| SET_LINE_CODING `wLength==7` check | `:498-502` | PASS. Stalls otherwise, exactly per `research/c12-cdc-acm.md:398-399`. Residual short-packet copy issue is L5. |
| TX STARTTRANSFER at `ring+idx*sizeof(TRB)` | `:989-992` | PASS. Matches the TRB actually written at `ring[idx]` (`:985-990`), closing prior B3. Residual slot-reuse issues are M5. |

Also verified correct against the packs (no action):

- **Deferred SET_ADDRESS apply** (`:454`, `:556-564`): pending address
  is written to `DCFG.DEVADDR` only in the `EP0_STATUS_IN` completion
  branch, *before* `dwc3dev_ep0_arm_setup`. This is the safe variant
  the pack flags (`research/c12-dwc3-registers.md:474-480`: Linux
  writes immediately and relies on the RTL; deferred is the
  spec-safe choice). Edge cases only (L4).
- **Event word format** (`:130-134`): bit0=1 ⇒ endpoint event,
  `EPNUM[5:1]`, `EPTYPE[9:6]`, `STATUS[15:12]`, device-event type
  `[11:8]`. The pack's §6.2 first sentence
  (`research/c12-dwc3-registers.md:190-191`) is inverted relative to
  its own raw-layout note (`:199`) and to Linux `core.h`
  (`one_bit` = endpoint event); **the driver is right, the pack
  sentence is wrong.**
- **DEPCMD window**: PAR0/PAR1/PAR2 write order (`:325-327`),
  `CMDIOC|CMDACT` set + poll + `STATUS` readback (`:328-334`),
  STARTTRANSFER param0=hi/param1=lo swap (`:382-384`),
  SETTRANSFRESOURCE count in PAR0 (`:353`), DEPSTARTCFG param 0 at
  cold start (`:645-646`) — all match pack §7.2.
- **SETUP TRB**: buffer = EP0 ring base, len 8, `HWO|LST|IOC|ISP_IMI`
  (`:401-404`); setup bytes copied out of ring[0] memory (`:618`) —
  matches pack §9/§10.1 step 10.
- **All waits bounded**: CMDACT poll 100000×`CPU_BUSY_CYCLE`
  (`:312-316`), core-reset 1000×100 µs (`:751-759`), DEVCTRLHLT
  2000×1 ms (`:797-805`), event budget 64 (`:581`), TX wait
  10000×100 µs ≈ 1 s/chunk (`:993-998`). No `while(1)`/`for(;;)`.
  The busy-poll has no `delay()` and may be too short under load (L7).

## 2. Critical

### C1 — Physical EP numbers for all class endpoints are wrong
`kernel/qcdwc3dev.c:147-149`, used at `:463-470`, `:593`, `:991-992`.

Driver: `BULK_OUT=2, BULK_IN=3, NOTIFY_IN=5` (comment at `:143-144`
even says "4=notify-IN", contradicting the `#define 5`).
Descriptor endpoint addresses are notify `0x81`, bulk-IN `0x82`,
bulk-OUT `0x02` (`:221-224`). DWC3 physical index is
`((addr&0xf)<<1)|IN` — pack §8 states the rule and the example
explicitly (`research/c12-dwc3-registers.md:317-325`: "USB 0x81 →
physical 3"). Correct mapping is therefore:

| Descriptor EP | Correct phys | Driver uses | Consequence |
|---|---|---|---|
| notify IN `0x81` (EP1 IN) | **3** | 5 | phys 5 is actually EP2-IN |
| bulk OUT `0x02` (EP2 OUT) | **4** | 2 | phys 2 is EP1-OUT; phys 4 never configured/enabled |
| bulk IN `0x82` (EP2 IN) | **5** | 3 | phys 3 is EP1-IN (descriptor's notify slot) |

Effects: SET_CONFIG's `ep_config` calls succeed silently on the
wrong EPs (any implemented index accepts DEPCMDs); DALEPENA sets
bits 2,3,5 instead of 3,4,5 (`:466-470`); host bulk-OUT data routes
to phys 4, which has no TRB armed, so the RX handler at `:593`
(which waits for events on phys 2) never fires for descriptor
traffic; TX TRBs queued on phys 3 are never fetched by the host
(which polls EP2-IN = phys 5, configured here as interrupt/MPS 10).
Any fix must change the defines **and** swap the FIFO arguments at
`:464-465` (bulk-IN phys 5 → FIFO 2; notify phys 3 → FIFO 1;
`kernel/qcdwc3dev.c:346-347` takes FIFO from the caller, pack
`research/c12-dwc3-registers.md:280` FIFO = phys≫1 for IN EPs) and
the `:143-144` comment. `sc_rscidx[6]` (`:181`) still bounds phys≤5.
EP0 enumeration can succeed under this bug; the ACM data path
cannot. **Confidence: high** (pack example is explicit).

## 3. High

### H1 — STATUS stage EP / TRB type wrong on 4 of 5 paths
Pack rule (`research/c12-dwc3-registers.md:465-469`): queue the
zero-length status TRB on theEP opposite the data direction
(`direction = !expect_in`), type STATUS3 if 3-stage else STATUS2.
Linux xref confirms verbatim: `three_stage_setup ?
CONTROL_STATUS3 : CONTROL_STATUS2` on `eps[!ep0_expect_in]`
(6.12.y `ep0.c:1086-1087,1113`). Driver selects type **by EP**
(OUT→STATUS2, IN→STATUS3) instead of by stage count, and selects
the EP wrong for 2-stage requests:

| Path | Driver (`file:line`) | Pack/Linux expects |
|---|---|---|
| SET_ADDRESS (2-stage) | IN + STATUS3 (`:456-457`) | IN + STATUS**2** |
| SET_CONFIGURATION (2-stage) | OUT + STATUS2 (`:483-484`) | **IN** + STATUS2 |
| SET_CONTROL_LINE_STATE (2-stage) | OUT + STATUS2 (`:514-515`) | **IN** + STATUS2 |
| DATA_IN complete (3-stage) | OUT + STATUS2 (`:546-547`) | OUT + STATUS**3** |
| DATA_OUT complete (3-stage) | IN + STATUS3 (`:553-554`) | IN + STATUS3 ✓ |

For SET_CONFIGURATION the host awaits an IN zero-length status;
the device queues an OUT TRB. Likely enumeration-blocking. The
proactive queuing itself (no XferNotReady wait) is M1.

### H2 — Stall sets both EPs, never clears, never re-arms
`kernel/qcdwc3dev.c:407-415`, `:522-525`; defines
`:102` (CLEARSTALL) and `:104` (ENDTRANSFER) are never used.

`dwc3dev_ep0_stall` issues SETSTALL on EP0-OUT **and** EP0-IN.
Pack §10.4 (`research/c12-dwc3-registers.md:500-504`): stall is
always issued on EP0-OUT only; EP0-IN is reset/re-enabled, not
stalled (Linux xref `dwc3_ep0_stall_and_restart` agrees: halt
`eps[0]`, clear `eps[1]` resource flags, reset both enqueue
pointers, `state=SETUP`, immediately `dwc3_ep0_out_start`).
Here state becomes `EP0_STALL` with **no re-arm**: recovery
depends on a later EP0 XferComplete reaching the `default:` arm
in `dwc3dev_ep0_complete` (`:569-571`) or on a bus-reset event
(`:626-632`, which also never CLEARSTALLs). But no SETUP TRB is
armed while stalled (`ring[0]` HWO was cleared by the first
completion), so the next SETUP has nowhere to land. First
unsupported request (GET_CONFIGURATION, SEND_BREAK, device
qualifier — all currently stall, §6) can therefore brick EP0
until a bus reset, and even then the IN stall bit persists.
**This is the "stall-and-rearm" gap: there is stall, no rearm.**

### H3 — Polled RX deadlocks a blocked reader
`kernel/qcdwc3dev.c:1002-1010`, `:196-197`.

`qcdwc3devread` polls events **once**, then calls `l_read`, which
sleeps until input/timeout. Host keystrokes arriving after that
poll sit in the DWC3 event buffer / armed RX TRB with nothing to
drain them: no IRQ, and the two fields that would implement a
poll timeout — `sc_to` (struct timeout) and `sc_polltx`
(`:196-197`) — are declared and never used (grep: no other
reference). Interactive input is therefore only delivered if
unrelated tty activity (a write, a TX wait loop at `:994`)
happens to poll first. Output prompts work (write path polls,
`:1019`); the shell read that follows them does not wake. For a
polled v0 this needs at minimum a rearmed `timeout` that drains
events + `l_rint` feeds, started in open/read.

## 4. EP0 state machine — transition audit

States `:200-206`. Dispatch is by **XferComplete only**
(`:615-622`); `DEPEVT_XFERNOTRDY` (`:136`) is defined, EP0
DEPCFG sets `XFERNOTREADY_EN` (`:348-349`), and the resulting
events are silently dropped (type 3 ≠ XFERCOMPLETE at `:615`).

| From | Trigger in code | To | Notes |
|---|---|---|---|
| SETUP | XferComplete, `state==EP0_SETUP` (`:616-619`), parsed at `:433-537` | DATA_IN / DATA_OUT / STATUS_IN / STATUS_OUT / STALL | Event phys not checked to be EP0-OUT (0); any phys≤1 completion while in SETUP parses `ring[0]` as a setup packet. |
| DATA_IN | any EP0 XferComplete (`:620-621`) → `:543-548` | STATUS_OUT | No residual/`TRBSTS` check (pack §10.3 `research/c12-dwc3-registers.md:461-464`); `SETUP_PENDING` races misread as DATA completion. |
| DATA_OUT | XferComplete → `:549-555` | STATUS_IN | Copies 7 B unconditionally (`:551`); see L5. |
| STATUS_IN | XferComplete → `:556-564` | SETUP (arm) | SET_ADDRESS deferred apply here ✓ (L4 edges). |
| STATUS_OUT | XferComplete → `:566-568` | SETUP (arm) | — |
| STALL | *default* only if some EP0 XferComplete arrives (`:569-571`) | SETUP (arm, still stalled) | Broken recovery — H2. |
| any | device Reset/Disconnect event (`:626-632`) | SETUP (arm) | No ENDTRANSFER/stall-clear/EP0-reconfig — M3. |

### M1 — XferNotReady ignored; stage advance is completion-whack-a-mole
Pack checklist (`research/c12-dwc3-registers.md:619-621`): "EP0
XferNotReady status 1/2 is the trigger to queue the next stage —
XferComplete alone does not advance DATA/STATUS on DWC3." Linux
queues STATUS (and on older programming models DATA) from
`dwc3_ep0_xfernotready` keyed on event EP + `CONTROL_DATA(1)` /
`CONTROL_STATUS(2)`. This driver pre-queues DATA/STATUS inside
the SETUP handler (`:534-536`, `:456-457`, etc.) and advances on
*any* EP0 XferComplete without checking phys, event status, or
TRB `TRBSTS` (`:590-622`). A conforming slow host may work; a
host abort, a back-to-back SETUP, or a setup-pending completion
is consumed as "current stage done" and the new setup packet
(overwritten into `ring[0]`) is lost. **Med** (robustness/
interoperability, HW-dependent).

## 5. TRB audit (HWO / CHN / LST / IOC)

`dwc3dev_trb_init` (`:364-377`) always sets `ISP_IMI` (`:372`);
callers pass flags explicitly:

| TRB site | HWO | LST | CHN | IOC | Verdict |
|---|---|---|---|---|---|
| SETUP `ring[0]` (`:401-402`) | 1 | 1 | 0 | 1 | Correct (pack §10.1 step 10). |
| EP0 DATA/STATUS `ring[1]` (`:393`) | 1 | 1 | 0 | 1 | Flags correct; EP/type wrong per H1. Shared IN/OUT slot is OK since STARTTRANSFER re-points HW each stage (cf. Linux shared `ep0_trb`). |
| Bulk RX `rings[2][0]` (`:475-477`, `:608-610`) | 1 | 1 | 0 | 1 | Flags correct; wrong phys (C1). LINK at `[7]` unreachable — harmless. |
| Bulk TX `rings[1][idx]` (`:989-990`) | 1 | 1 | 0 | 1 | Flags correct post-fix; see M5 for slot lifecycle. |
| LINK `rings[*][7]` (`:719-720`) | 1 | 0 | 1 | 0 | Unreachable (every data TRB is LST-terminal before it). Harmless dead TRB. |

Notes: `size` is masked to 24 bits (`:370`) — fine at ≤512 B
callers. `dw_bph = buf>>32` (`:369`) correct. Every DEPCMD also
sets `CMDIOC` (`:329`), generating EPCmdCmplt events that
`poll_events` ignores — wasted budget only (Info). `ISP_IMI` on
bulk NORMAL TRBs (`:372`) goes beyond the pack's "EP0 TRBs
additionally set ISP_IMI" (`research/c12-dwc3-registers.md:347-349`);
likely harmless, Info.

### M4 — No DMA sync or write barrier anywhere
Grep: zero `bus_dmamap_sync` / `membar` in the file. TRB fields
are written then `ctrl` (with HWO) last (`:368-376`) with no
barrier; bounce copies (`:488-489`, `:533`, `:988`) are not
`POSTWRITE`-synced before STARTTRANSFER; DMA-written setup
(`:618`), event words (`:586`), RX residual (`:597`) and TX HWO
(`:995`) are read with no `PREREAD` sync/invalidate. Pack §9
requires barrier-then-HWO and cache invalidate before reading
residual/`TRBSTS` (`research/c12-dwc3-registers.md:345-349,356-358`).
`BUS_DMA_COHERENT` mapping (`:290`) may make this a no-op on the
MSM8998 interconnect, but nothing in the driver establishes
that. **Med (latent, HW-dependent).**

### M5 — TX slot lifecycle: static round-robin over timeouts
`kernel/qcdwc3dev.c:981-999`, callers `:943-944`, `:1026-1028`.

`static int next_buf` picks `ring[idx]`, idx 0–3, incremented
*before* the completion wait. Normal path is safe (blocks until
HWO clears). On timeout (1 s) the slot may still be HW-owned;
the next chunk uses idx+1 (good), but after 4 timeouts idx wraps
and overwrites a TRB + bounce buffer the HW may still be reading
(`:988-992`). `qcdwc3devwrite` has already `uiomove`d the chunk
(`:1023`) before `tx_chunk` can fail (`:1026-1028`), so a timeout
reports `ETIMEDOUT` for bytes partially consumed — retry duplicates,
no-retry loses. `qcdwc3devstart` silently drops its chunk the same
way (`:943-944`, bytes already dequeued at `:936-941`).
`next_buf` is also a file-static (not per-softc, not atomic):
two concurrent `tx_chunk` callers (write path does not hold
`TS_BUSY`; echo via `start` can run concurrently — see M6) can
compute the same idx between `:982` and `:987` and clobber each
 other's bounce buffer. **Med.**

## 6. EP0 request coverage

Handled: GET_DESCRIPTOR (dev/config/string, `:445-452`),
SET_ADDRESS (`:453-458`), SET_CONFIGURATION (`:459-486`),
GET_STATUS → 2 zero bytes (`:487-491`), SET_LINE_CODING (`:498-506`),
GET_LINE_CODING (`:507-510`), SET_CONTROL_LINE_STATE (`:511-516`).
Everything else falls to stall (`:522-525`).

### M7 — Missing standard requests; advertised ≠ implemented class surface
- **GET_CONFIGURATION (8), GET_INTERFACE (10), SET_INTERFACE (3),
  CLEAR/SET_FEATURE (1/3), SET_SEL (48)** — none handled; all stall
  via `:522-525`. Pack boundary (`research/c12-cdc-acm.md:471-476`)
  assigns standard requests to the gadget core — i.e. this file —
  and hosts routinely poll GET_CONFIGURATION after SET_CONFIG.
  GET_STATUS (`:487-491`) ignores recipient/`wValue` and always
  returns 0 (endpoint-halt bit never reportable).
- **SEND_BREAK (0x23)** stalls (`:517-519` default), yet ACM
  `bmCapabilities=0x06` (D1+D2) is advertised (`:220`), and pack
  §9.4 requires implementing SEND_BREAK iff D2 is set
  (`research/c12-cdc-acm.md:445-452`). Either implement it or drop
  D2 to `0x02`.
- **Notify EP never queued**: phys 5 (wrong anyway, C1) is
  configured (`:465`) but no SerialState packet (pack §10,
  `research/c12-cdc-acm.md:478-510`) is ever built or sent;
  `sc_rings[0]` is dead. Linux hosts tolerate a silent notify EP;
  Windows `usbser` behaviour is unverified (pack §12).
Stall is the correct answer for the §9.5 class set
(encapsulated/comm-feature/telephony) — that part is right.
**Med** (GET_CONFIGURATION/GET_INTERFACE are trivial state reads;
their absence is the riskiest part).

### M2 — SET_CONFIGURATION reconfiguration hazards
`kernel/qcdwc3dev.c:459-486`:
- No `DEPSTARTCFG` param 2 / TX-FIFO flush before enabling class
  EPs (pack `research/c12-dwc3-registers.md:481-484`; only the
  cold-start param 0 exists, at `:645-646`). Each re-run of
  `dwc3dev_ep_config` issues a fresh SETTRANSFRESOURCE
  (`:353`) — HW resource leak/overwrite of `sc_rscidx[phys]`.
- All three `ep_config` results are `(void)` (`:463-465`); on
  failure the code still sets DALEPENA and STARTTRANSFERs with a
  stale/zero `sc_rscidx` (`:466-479`).
- De-configure (`wValue==0`, `:460`) only clears
  `sc_configured`: DALEPENA bits, armed RX TRB and EP configs all
  remain. A following SET_CONFIG re-inits `ring[0]` and re-arms
  (`:472-479`) possibly while the previous transfer is HW-owned.
- Any nonzero `wValue` counts as configure — `wValue=0x0101` or
  an undefined config value is accepted without validation.
**Med.**

## 7. Event drain, reset/reconnect

Bounds are real: snapshot count masked `0xfffc` (`:579`), budget
64 (`:581`), local `cnt` decremented per event, write-back of
exactly `handled*4|EHB` (`:637-638`) so a >64-event backlog
resumes at the right `sc_ev_rd` on the next poll. TX wait loop
re-polls (`:994`), mitigating backlog on the TX path only.

### M3 — Reset/disconnect recovery is a stub
`kernel/qcdwc3dev.c:624-633` handles Disconnect and USB Reset
identically: clear DEVADDR, clear `addr_pending`/`configured`,
`ep0_arm_setup`. Vs pack §10.4 (`research/c12-dwc3-registers.md:489-507`):
no ENDTRANSFER of active DATA/STATUS/bulk transfers, no stall
clear (compounds H2), no EP0 re-configure, no `RUN_STOP` drop +
core-soft-reset before reconnect. `arm_setup` then STARTTRANSFERs
on an EP that may be stalled or mid-transfer; failure is
`(void)` (`:404`). Whether `sc_ev_rd` needs resync on bus reset
is **unverified** (pack is silent; HW event write-pointer reset
behaviour not established) — listed as suspect, not asserted.
**Med.**

### M8 — Event-buffer desync handled silently
`kernel/qcdwc3dev.c:579-588`, `:790-792`, `:624-633`:
- `cnt > 4096` (SW/HW desync) wraps `sc_ev_rd` modulo 4096 and
  interprets stale buffer contents as events, up to budget.
  Pack: treat count > buffer as fatal
  (`research/c12-dwc3-registers.md:183-184`, checklist `:616-618`).
- EvntOverflow is enabled (`:792`) but ignored — lost events are
  invisible.
- ConnectDone (`:139`) enabled (`:791`) but ignored: speed/MPS
  never adapted (acceptable only because DCFG forces HS and EP0
  MPS is hardcoded 64, `:647-648`; pack §10.1
  `research/c12-dwc3-registers.md:427-431` wants ConnectDone-driven
  MPS — FS fallback would make the 512-byte bulk descriptors
  illegal, L7).
**Med (latent).**

### M6 — `poll_events` is re-entrant through the tty layer
`kernel/qcdwc3dev.c:577-640`, RX feed `:603-605`, TX poll `:994`.

RX delivery calls `l_rint` inline. With echo enabled, the line
discipline can call `t_oproc` (`qcdwc3devstart`) synchronously →
`dwc3dev_tx_chunk` → nested `dwc3dev_poll_events` while the outer
drain is mid-loop. Both share `sc_ev_rd` and perform independent
`GEVNTCOUNT` write-backs with their own `handled` tallies: the
outer loop resumes with a stale local `cnt` and an `sc_ev_rd`
already advanced by the inner drain, corrupting the HW release
count (skipped/duplicated events, possible M8 desync). No lock,
spl, or in-progress flag serializes `poll_events` entry; read,
write, start, and (future) console paths can all call it
concurrently on an SMP kernel. **Med.**

## 8. tty paths

### L1 (Low) — close never calls `ttyclose`
`kernel/qcdwc3dev.c:884-901`. In-tree idiom
(`kernel/qcuartdm.c:1021-1031`): `l_close`, clear BUSY/FLUSH,
then `ttyclose(tp)`. Here `l_close` runs *before* any
`TS_ISOPEN` check (`:896`, cf. `qcuartdm.c:1018`) and `ttyclose`
is missing entirely — queue flush/`TS_ISOPEN` teardown is
skipped, so reopen takes the `ISSET(TS_ISOPEN)` branch at
`:870` and skips termios re-init. Bounded (one tty, reused), so
Low, but it is a real lifecycle deviation. `cdev_tty_init`
(`:832`) wires the driver's own close directly; nothing else
calls `ttyclose` for it.

### L2 (Low) — write bypasses the line discipline; start/stop semantics incomplete
`kernel/qcdwc3dev.c:1012-1031` (write), `:920-949` (start),
`:951-960` (stop):
- Write `uiomove`s straight to `tx_chunk`, bypassing `l_write`
  (contrast `kernel/qcuartdm.c:1048-1056`). Output post-processing
  (OPOST/ONLCR/tab expansion) and outq flow control are skipped
  on the syscall path; only echo/`l_write`-originated output uses
  the queue. Host-side termios masks most of this in practice.
- `start` drains at most one 512 B chunk, clears `TS_BUSY`, then
  calls `ttwakeupwr` (`:949`) — it never re-drives itself if
  `t_outq` still holds >512 B queued during BUSY.
- `stop` sets `TS_FLUSH` (copied idiom, cf.
  `kernel/qcuartdm.c:1112-1123`) but `start` never checks
  `TS_FLUSH`, and the direct write path never checks `t_state`
  at all — stop cannot cancel or discard anything. `TS_TIMEOUT`
  is tested (`:931`) but never set.
- RX feed at `:603-605` calls `l_rint` with no `spltty`; the
  in-tree UART feeds from softint context after dropping spl
  (`kernel/qcuartdm.c:667-681`), so this alone is not flagged
  beyond the reentrancy in M6.

### L3 (Low) — `param` is stricter than the tty contract and ignores most fields
`kernel/qcdwc3dev.c:903-918`:
- Rejects `c_ispeed==0` (`:908`); the in-tree UART accepts
  ispeed 0 as "same as ospeed" (`kernel/qcuartdm.c:698`).
  `stty`-style callers that zero ispeed get spurious `EINVAL`.
- Rejects every speed ≠ B115200 (`:910-911`) — documented v0
  policy, but note it also rejects the `B0`/hangup convention
  handled by `ttioctl` callers.
- Data bits/parity/stop/flow in `t` are accepted silently while
  the coding is hardcoded 8N1 (`:912-915`); no `TS_BUSY` drain
  before reprogramming (cf. `kernel/qcuartdm.c:718-731`).
- `sc_line_coding` is `uint16_t[7]` carrying 7 *bytes*
  (`:188`, init `:724-726`, store `:551`, report `:508`). I
  verified the byte pattern is correct **on little-endian only**
  (`00 c2 01 00 00 00 08` — recomputed from the initialisers);
  arm64 LE makes it work today. Should be `uint8_t[7]`.
  MLow/Info on its own; lives here because `param` rewrites it.

### L5 (Low) — EP0 request validation gaps
- SET_ADDRESS: `wValue>127` wraps via `&0x7f` (`:454`) instead of
  stalling (Linux xref rejects >127); no Configured-state check;
  `wLength`/direction unchecked on all early-return requests
  (`:453`, `:459`, `:511-513` — SET_CONTROL_LINE_STATE should
  require `wLength==0`, pack `research/c12-cdc-acm.md:434-440`).
- SET_LINE_CODING completion copies 7 B unconditionally (`:551`):
  the `wLength==7` gate (`:499`) covers conforming hosts, but a
  short DATA packet's residual is never read (pack §10.3
  transferred = requested − residual), so stale `ep0buf` bytes
  can enter the stored coding.
- GET_DESCRIPTOR: no device-qualifier (6) / other-speed-config
  (7) / BOS cases (`:445-452`) — hosts that probe the qualifier
  at HS get a stall (usually tolerated, cf. pack
  `research/c12-cdc-acm.md:340-344`). String requests ignore
  LangID `wIndex` (`:449`, `:417-428`). Class requests check only
  the low byte of `wIndex` (`:496`), not recipient bits/high byte
  (pack `research/c12-cdc-acm.md:388-394`).
- `GET_LINE_CODING` truncation to `wLength<7` (`:531-532`) does
  conform to pack §9.2. `wLength==0` on an IN request queues a
  len-0 CONTROL_DATA TRB (`:535-536`) instead of the pack's
  bounce-buffer empty-DATA handling (§10.3 edge cases) — Low.

### L4 (Low) — SET_ADDRESS pending-address edges
Deferred apply itself is correct (§1). Edges: address 0 never
applies (`sc_addr_pending != 0` guard, `:557` — harmless in
practice since reset clears DEVADDR directly at `:629`); a
pending address survives an intervening stall
(`dwc3dev_ep0_stall` at `:407-415` doesn't clear it) and would be
applied by the *next* STATUS_IN completion, whatever request it
belongs to. Low because H2 usually wedges the machine first.

### L6 (Low) — RX/TX data-path edges
- RX completion ignores event status (BUSERR/SHORT, pack §6.2):
  length is derived from TRB residual alone (`:597-598`), so a
  bus-error completion can deliver up to 512 B of stale buffer
  to `l_rint`.
- RX with no tty open drops the packet and re-arms (`:601-612`) —
  correct for v0, but host output before first open is lost
  silently (no console wiring exists; `qcdwc3dev_console_write`
  at `:1037-1048` is exported but uncalled in-tree — if wired as
  a consdev it would block in `delay()` polls from printf
  context; treat as future-work hazard, Info).
- TX never sends a zero-length packet: exact-512 B writes
  (`:1021-1026`, `:936-944`) may sit in the host's bulk buffer
  until the next packet. Host `cdc_acm` usually returns full
  512 B reads immediately; Low/speculative, verify on HW.

### L7 (Low) — attach/register nits vs pack §10.1/§11
- `:737`: `v &= ~DWC3_GUSB2PHYCFG_SUSPHY` applied to the **GCTL**
  value clears GCTL bit 6 (RAMCLKSEL[0], reset 0 — harmless
  no-op); the intended PHYCFG clear correctly follows at
  `:740-741`. Typo-grade.
- DCTL soft-reset write (`:747-750`) does not clear
  `ULSTCHNGREQ[8:5]` first (pack rule,
  `research/c12-dwc3-registers.md:234-236`); the run write at
  `:794` does. Reset value is 0, so latent only.
- NUMP derived from `GRXFIFOSIZ0` depth/1024 (`:770-777`) vs the
  pack's RAM2 formula (`research/c12-dwc3-registers.md:388-391`);
  self-described "documented approx" (`:768`). No
  `GTXFIFOSIZ`/`GRXFIFOSIZ` programming — relies on reset values.
- `GSNPSID` printed, `GHWPARAMS0` read and discarded
  (`:731-732`); no revision-gated quirks (pack
  `research/c12-dwc3-registers.md:629-632`), no EP-count check
  (`sc_rscidx[6]` assumed).
- **No Qualcomm glue in attach** (clocks/resets/GDSC/QSCRATCH
  UTMI-as-PIPE/VBUS/QUSB2 init — pack §11, first checklist item
  `research/c12-dwc3-registers.md:606-607`). `ofw_clock.h` is
  included (`:46`) and unused. Whether trampoline/qcdwusb glue
  covers this in the peripheral config is outside this file —
  flagged here because the file touches DWC3 registers at
  `:731` with nothing establishing the core is clocked/powered.

### L8 (Low) — DMA alloc failure leaks (bounded; acceptable for v0 probe)
`dwc3dev_dma_alloc` (`kernel/qcdwc3dev.c:279-306`) leaks at every
stage past the first success, with no cleanup calls:
1. `bus_dmamem_map` fails (`:289-292`) — segment from
   `bus_dmamem_alloc` leaked.
2. `bus_dmamap_create` fails (`:294-297`) — segment **and**
   VA mapping leaked.
3. `bus_dmamap_load` fails (`:298-301`) — segment, mapping and
   map leaked.
4. `dm_nsegs != 1` (`:302-303`) — all three leaked.
`dwc3dev_attach` (`:694-721`) likewise returns on any failure
without freeing earlier buffers (evbuf/ep0ring/ep0buf at
`:695-697`; bulkin/bulkout at `:701-707` — note `bulkout[0]` is
the only one ever used, `[1]` allocated at `:703` is dead) or
unmapping the register window mapped at `:689`. There is no
detach (`:262-265` `.ca_detach=NULL`) and `activate` is a stub
(`:815-819`), so nothing can be released even on the success path.
**Acceptable?** For a boot-time, once-only autoconf probe: yes,
bounded (~7 KB trapped, device never attaches/opens successfully
 past the failed alloc — see L9 caveat). Not acceptable as
upstream hygiene: the fix is a reverse-order unwind, and the
single-segment enforcement itself (`:302`) is correct.
Severity Low because the failure is terminal for the probe, not
repeatable at runtime.

### L9 (Low) — NULL/minor robustness on tty entry points
- `dwc3dev_sc` indexes `cd_devs[minor(dev)]` unchecked
  (`:835-839`); in-tree UART uses `DEVUNIT` + bounds
  (`kernel/qcuartdm.c:1135-1139` region). Reachable only via a
  bogus/root-created node — Low.
- `ioctl`/`read`/`write` deref `sc_tty` without NULL check
  (`:967`, `:1006`, `:1015`; in-tree guards return `ENODEV`,
  `kernel/qcuartdm.c:1041-1042`). Normally unreachable because
  `open` allocates the tty first — **except** when attach failed
  early (`:685-721` returns with registers unmapped and
  `sc_evbuf.va==NULL`): `open` still succeeds (`:860-861`) and a
  subsequent read/write polls events through a NULL buffer /
  unmapped register window (`:586`, `:579`). That combination
  (failed attach + manual open) is the crash path; Low-Med in
  practice, rated Low.

### L10 (Info) — dead code
Unused defines: `CLEARSTALL` (`:102`), `ENDTRANSFER` (`:104`),
`XFERNOTRDY` (`:136`, see M1), ULSTCHNG DEVTEN bit (`:85`).
Unused softc fields: `sc_rxbuf/sc_rxlen/sc_rxpos` (`:193-195`),
`sc_polltx` (`:197`; `sc_to` at `:196` is H3's missing poll),
`sc_open` (`:192`). `dwc3dev_ep_config` re-polls CMDBUSY with no
new command (`:356-358`) — harmless. Attach `r` (`:680`) is
assigned nowhere, silenced at `:812`. `sc_rings[0]` (notify)
allocated, never started (§6/M7).

## 9. Descriptors vs `research/c12-cdc-acm.md` — PASS (byte-exact)

Full byte comparison (script-extracted C arrays vs pack hex, not
just the repo test's structural subset):
- Device descriptor 18 B (`:208-211`) == pack §2
  (`research/c12-cdc-acm.md:67`): IAD triple `EF 02 01`, MPS0 64,
  VID `1209`/PID `0001`, strings 1/2/3, 1 config. ✓
- Config 75 B (`:213-225`) == pack §7.1
  (`research/c12-cdc-acm.md:320-332`) at every offset
  (0/9/17/26/31/36/40/45/52/61/68): IAD, ctrl iface, header
  `0120`, call-mgmt `00 01`, ACM caps `06`, union, notify `81`
  MPS10 interval 9, data iface, bulk IN `82`/OUT `02` MPS 512. ✓
  (Caps `06` vs SEND_BREAK-not-implemented is M7, a semantics
  gap, not a byte error.)
- Strings (`:226-256`) == pack §8: LangID `0409`, and UTF-16LE
  texts `taimen OpenBSD`, `taimen CDC ACM Console`, `taimen0001`,
  `CDC Abstract Control Model (ACM)`, `CDC ACM Data`,
  `CDC Serial`; every `bLength` == array length. ✓
- Endpoints in descriptors (`81/82/02`) are the pack's choices —
  the mismatch is driver-side phys numbering (C1), not the bytes.
- `tests/test_cdc_acm_desc.py` 4/4 OK reinforces lengths/types/
  EP addresses/string headers, but does not byte-compare; the
  full compare above covers the rest.
- EP0 MPS consistency: descriptor `bMaxPacketSize0=64` (`:209`)
  matches hardcoded EP0 DEPCFG MPS 64 (`:647-648`) under the
  forced-HS DCFG (`:778-780`). HS-only serving (no FS/other-speed
  variants) is by design (pack §6.3/§7.2, driver header `:19`).
- VID/PID test-PID warning is carried in the header comment
  (`:27-29`). ✓

## 10. DMA allocation inventory (for L8)

| Buffer | Size | Alloc site | Used |
|---|---|---|---|
| `sc_evbuf` | 4096 | `:695` | event ring |
| `sc_ep0ring` | 4 TRB (64 B) | `:696` | `[0]` SETUP, `[1]` DATA/STATUS |
| `sc_ep0buf` | 512 | `:697` | EP0 bounce |
| `sc_bulkin[4]` | 512 ea | `:702` | TX bounce, idx 0–3 only |
| `sc_bulkout[2]` | 512 ea | `:703` | only `[0]` ever armed (`:476`, `:602`) |
| `sc_rings[3]` | 8 TRB (128 B) ea | `:711-712` | `[1]` TX, `[2]` RX, `[0]` notify unused |

All allocations: 16-byte alignment, `BUS_DMA_64BIT`,
`BUS_DMA_COHERENT` map, single-segment enforced (`:302-303`).
Sizes round up to 16 B at `:284`. Leak-on-failure list is L8.

## 11. Tally and suggested fix order

| Sev | Items |
|---|---|
| Critical (1) | C1 phys EP mapping 2/3/5 → 4/5/3 (§2) |
| High (3) | H1 STATUS EP/type (§3), H2 stall-and-rearm (§3), H3 RX poll liveness (§3) |
| Medium (8) | M1 XferNotReady (§4), M2 SET_CONFIG reconfig (§6), M3 reset/disconnect (§7), M4 DMA sync (§5), M5 TX slot lifecycle (§5), M6 poll reentrancy (§7), M7 missing standard requests/caps (§6), M8 event desync (§7) |
| Low (9) + Info (1) | L1 ttyclose, L2 write/start/stop semantics, L3 param, L4 SET_ADDRESS edges, L5 EP0 validation, L6 RX/TX edges, L7 attach nits/glue, L8 DMA leaks, L9 NULL/minor, L10 dead code (Info) |

Suggested order (each is independently bisectable):
1. C1 (defines + FIFO args + comment) — blocks all data-path HW tests.
2. H1 + H2 together (status selection by stage-count/EP, OUT-only
   stall with CLEARSTALL-free re-arm) — blocks enumeration robustness.
3. H3 (timeout-driven poll feeding `l_rint`) — needed for any
   interactive use; also the natural place to serialize M6.
4. M2/M3 (DEPSTARTCFG-2, error propagation, reset hygiene), M4
   (sync calls), M5 (slot ownership), M7 (GET_CONFIGURATION/
   GET_INTERFACE, SEND_BREAK-or-drop-D2), M8 (fatal desync).
5. Lows opportunistically; regenerate patch 0006 after any change
   (12:27 regeneration during this review is the cautionary tale —
   the three post-fixes were absent from the patch until then).

Not assessed (out of scope / no evidence available): actual DWC3
RTL behaviour for deferred DEVADDR timing, event-pointer reset on
bus reset, FIFO reset sizes, FUNCTIONFS-style host quirks, and any
hardware enumeration — nothing in this repo snapshot has run the
gadget on a device (QEMU virt has no DWC3 model; boot fixture is
inert for this driver).

