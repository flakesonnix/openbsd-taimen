# C.13 boot-integration / failure-isolation audit — qcdwc3dev attach

Date: 2026-12-20 ~11:54 UTC. Scope: read-only except this file.
Repo: `/home/lucy/Documents/recreational/openbsd-ports/google/pixel/2xl`,
HEAD `4df981b` (Phase C.12) + uncommitted parallel C.13 edits.

**Live-tree warning (load-bearing).** `kernel/qcdwc3dev.c` and both
configs changed during this audit. The audit began on the committed
1063-line driver; the working-tree version (1256 lines at first freeze,
then 1262) gained, in parallel: a QSCRATCH poke (`:336ff`), halt-timeout
return before arming the timer, `sc_ready` open gate, `poll_events`
NULL-evbuf guard, a relaxed `dr_mode` match (`:841-845`, absent prop now
claims), a best-effort `phy_enable_prop_idx` in attach (`:912`), and
`qcdwusb*`+`qcqusb2phy*` config lines in both TAIMEN files; patch 0006
was regenerated to match (extract-and-cmp: IDENTICAL, 1262 lines).
Findings below are bound to the last-verified snapshot: qcdwc3dev.c
sha256 `2c6159b4de8cf4e44858acf6c8c8a01abab72685da64cfc444bc49c14544b2b2`
(1262 lines), TAIMEN `953d7f84…` (157 lines), TAIMENRD `679c8344…`
(174 lines) — re-check shas at commit time; line refs may drift ±few.
`kernel/qc8998gcc.c` is likewise parallel-modified (764 lines at last
read); its numbers will drift.

## 0. Verdict

**Boot-safety: PASS.** As configured in TAIMEN/TAIMENRD the gadget driver
cannot block boot: on QEMU `virt` its match never fires (compat gate
unchanged); on taimen every failure path traced in §1 returns from the
void attach within bounded time (worst case ≈2.3 s of autoconf delay on
dead HW), with no panic/KASSERT anywhere in `kernel/*.c`.

**Feature-integration: gates fixed in-tree during the audit, reentrancy
remains.** The two F1 gates found at audit start (missing `qcdwusb*`
wrapper line; stock-node `dr_mode` absent → match=0) were both fixed in
the working tree before this report froze: wrapper+PHY lines added to
both configs, and the match relaxed to claim on absent `dr_mode`
(reject only explicit host/otg, `:841-845`). Attach is therefore now
reachable on stock taimen DT (given patches 0004+0006 in the build) —
which activates the §2 reentrancy problem (F2/F3, HIGH once a host is
connected) and makes the §1 dead-clock bounds the operative boot story
instead of mere absence.

| # | Finding | Sev (boot) | Sev (feature) |
|---|---|---|---|
| F1 | Was: attach unreachable (no wrapper line + no `dr_mode`). **Fixed in-tree during audit**: `qcdwusb*`/`qcqusb2phy*` lines added (TAIMEN:126-127), match claims on absent `dr_mode` (`:841-845`). Residual: relaxed gate now also claims nodes xhci wants — see F9 | none→LOW (now reachable, §1 bounds apply) | was HIGH, now open |
| F2 | `poll_events` reentrancy: timeout vs read/write/start, lock-free, no spl raise, `static next_buf` race (`:1195`) | LOW (idle: cnt=0) | **HIGH** |
| F3 | `l_rint` called without `spltty()` from softclock/process context (`:749`) | LOW | MED |
| F4 | No clock/reset/power *enable* calls for the core in driver (only best-effort `phy_enable_prop_idx` `:912`); core clocks rely on qcdwusb wrapper + ABL state (§3) | MED* | MED |
| F5 | No GSNPSID/GHWPARAMS sanity gate: garbage rev accepted, warns only (`:908-920`); first core read (`:908`) precedes `phy_enable` (`:912`) | LOW–MED* | MED |
| F6 | Partial-DMA leaks on probe failure; residual unguarded entry points after `sc_ready` gate | LOW | LOW |
| F7 | EP0 cmd failures `(void)`-swallowed in attach (`:995-996` chain) — dead HW "attaches" silently | LOW | LOW |
| F8 | `activate` stub returns 0, no `timeout_del` on suspend; no detach | LOW | LOW |
| F9 | GENERIC (0006) placement: `xhci* at fdt?` (GENERIC:99, unconditional `snps,dwc3` match) precedes `qcdwc3dev*` (~360); with the relaxed gate both claim absent-`dr_mode` nodes — first-match (likely xhci) decides; select by config. TAIMEN omits xhci (comment `:838-839`) so unaffected | none (TAIMEN) | MED (GENERIC only) |
| F10 | Stale docs/comments: poke comment claims `qcom,select-utmi-as-pipe-clk` present on taimen DTBO wrapper — absent in base+dtbo12 (grep §3); TAIMEN headers still say host trimmed (now wrapper present for gadget) | LOW | LOW |

\* F4/F5 boot severity note: attach is now reachable on stock DT via
the wrapper. First core MMIO reads (`:908`) happen before any clock
enable in this driver; clocks come from qcdwusb (dummy for hashed
USB IDs, §3) + ABL state. On MSM8998 fabric reads to a clock-gated
block usually return 0/~0 rather than aborting, but a synchronous
bus abort would panic — unverifiable host-side [VERIFY on HW]. The
wrapper path makes this the ordinary upstream-qcdwusb risk shape;
§1 bounds the non-abort failure modes regardless.

Fixed during parallel C.13 work (verified present, credit — do not
re-report as open): F1 both gates (above), halt-timeout return before
`timeout_set` (`:1013-1018`), `sc_ready` open gate (`:1071`), evbuf
NULL guard (`:723`), QSCRATCH poke with non-fatal skip paths
(`:336-412`), best-effort PHY enable (`:912`), patch 0006 regenerated
byte-identical (1262 lines).

## 1. `dwc3dev_attach` failure trace (every return)

Attach is `void` (`:847`); OpenBSD autoconf continues after any return.
All returns in attach are bare `return;` with a preceding `printf`.
`dwc3dev_dma_alloc` (`:415-441`) internal steps: `bus_dmamem_alloc` fail
→ return err (clean); `bus_dmamem_map` / `bus_dmamap_create` /
`bus_dmamap_load` fail or `dm_nsegs != 1` → return err **with no cleanup**
(no unmap/free/destroy — leak, F6).

| # | Site | Condition | Effect on boot/state |
|---|---|---|---|
| A1 | `:858-861` | `fa_nreg<1` or reg size `<0xcb00` | printf + return. Nothing mapped. Stock node reg `0xcd00` (`base.dts:4155`) passes. |
| A2 | `:864-868` | `bus_space_map` fail | printf + return. `sc_ready`=0 (zeroed softc), timer never armed. |
| A3 | `:870-875` | DMA alloc groups 1 (evbuf/ep0ring/ep0buf) fail | printf + return. Earlier buffers leaked (F6, ≤4.6 KiB). |
| A4 | `:876-882` | bulk-in/out alloc fail (loop ≤4) | printf + return. Prior bufs leaked. |
| A5 | `:883-890` | TRB ring alloc fail (loop ≤3) | printf + return. Prior bufs/rings leaked. |
| A6 | `:908-920` | — (unconditional) | First core MMIO reads (GSNPSID `:908` printed, GHWPARAMS3 warn-only `:915-919`). No sanity gate (F5). Then best-effort `(void)phy_enable_prop_idx(…, "usb-phy", 0)` (`:912`): no-provider → error ignored; provider present (qcqusb2phy, now configured) → bounded power-on (reset pulse `delay(100)`, init seq, PLL poll 100×`delay(100)` ≈10 ms worst, `qcqusb2phy.c:289-314`). Failure non-fatal either way. |
| A7 | poke `:336-412` (called `:931`) | parent absent/not qcom wrapper/cells out of range/reg short/window short/map fail | Each: printf (where applicable) + return **from helper**; attach continues on core alone. Dance gated on `qcom,select-utmi-as-pipe-clk` (absent on stock DT → skipped, F10); VBUS override poked whenever reached. Max added delay 2×1 ms. |
| A8 | `:950-958` | core soft-reset poll: 1000×(read, `delay(100)`) ≈100 ms | Timeout → printf + return. No timer, no EP0. Core left half-reset (RUN_STOP cleared, CSFTRST maybe still set, PRTCAPDIR=peripheral written). Boot proceeds. |
| A9 | `:995-996` → `dwc3dev_reset_ep0` (`:808`), `ep0_arm_setup` | DEPCMD poll `dwc3dev_cmd_poll` (`:444`): 100 000 busy reads/cmd, no delay | All results `(void)`-swallowed (F7). Dead HW: ~8 cmds × ≤100k reads then falls through. Bounded (~10–200 ms est. depending on MMIO latency). |
| A10 | `:1005-1014` | halt-exit poll: 2000×`delay(1000)` = 2 s max | Timeout → printf + **return before `timeout_set`** (`:1017-1019` arm only on success, then SUSPHY). Boot delayed ≤2 s, device inert, `sc_ready`=0 so open → ENXIO. |

Worst-case dead-HW attach stall: A8 100 ms + A9 ~0.2 s + A10 2 s
≈ **≤2.3 s**, then autoconf continues. Healthy HW: all polls exit on
first checks (µs–ms). No path sleeps unboundedly, no path panics by
construction; the only panic-shaped risk is a platform MMIO abort at
A6/A7 (F5 note).

DMA-failure leak accounting (A3–A5): per failed buffer ≤4 KiB segment +
mapping; whole-probe leak ≤ ~8 KiB, boot-time only, device never
retries. Acceptable v0 (same shape as c12-final §4.4), listed for
completeness — no runtime consequence since a failed probe is never
re-probed without reboot.

Post-failure openability (residual after the `:1065` fix): `open`
returns ENXIO when `!sc_ready`, which blocks the normal
open→read/write/ioctl chain. Unguarded leftovers, all requiring a
prior successful open or an external caller: `qcdwc3devread` derefs
`sc_tty` unchecked (`:1220`, then `l_read`); `qcdwc3devioctl` same
(`:1181`); `dwc3dev_tx_chunk` derefs `sc_rings[1].va`/`bulkin[].va`
unchecked (`:1196-1202`) — reachable via
`qcdwc3dev_console_write(sc,…)` (`:1252`, currently uncalled) with a
failed-probe sc; `dwc3dev_sc()` indexes `cd_devs[minor]` unchecked
(`:1052`). LOW (root-made devnode + deliberate use). `poll_events`
bulk-out path derefs `sc_rings[2].va` (`:741`) — safe on reachable
paths (`sc_ready=1` ⇒ rings allocated; timer armed only then).

## 2. Timeout handler vs tty paths — no deadlock, real reentrancy

### 2.1 No-deadlock proof (structural)

- The driver owns **zero locks** (grep: no mutex/rwlock/lockinit in file).
- Every `spltty()` section is a leaf section with no sleep/delay inside:
  open alloc (`:1073-1078`), close flag-clear (`:1111-1113`), start
  queue-drain `getc` loop (`:1143-1156`), start flag-clear
  (`:1159-1161`), stop (`:1168-1172`).
- `qcdwc3devstart` explicitly `splx`s **before** `dwc3dev_tx_chunk`
  (`:1156-1158`); the tx completion loop (`:1207-1212`,
  10000×`delay(100)` ≈1 s/chunk worst) runs at spl0.
- `dwc3dev_timeout` (`:818-823`) calls `poll_events` then unconditionally
  re-arms (`timeout_add_msec(…,10)`); `poll_events` has no exit that
  could skip the re-arm (its cnt==0 return is internal).
- `qcdwc3devwrite` holds nothing across its chunk loop (`:1233-1244`);
  on tx timeout it breaks and returns the error.
  `start` swallows the tx error (`(void)`) but clears TS_BUSY
  and wakes writers — drops data, never wedges.

Therefore: no lock-order inversion, no spl held across a sleep, no
`tsleep` anywhere in the driver. **Deadlock: impossible as written.**
Failure mode is reentrancy corruption + CPU burn (below), and bounded
latency (≤1 s per 512 B chunk in the tty write path on a wedged host).

### 2.2 Reentrancy (F2, HIGH once connected)

`poll_events` callers, all lock-free at spl0: timeout (`:821`, softclock
context, every 10 ms), `qcdwc3devread` (`:1222`), `qcdwc3devwrite`
(`:1233`), `dwc3dev_tx_chunk` loop (`:1208`). A softclock callback can
nest inside process-context `poll_events`/`tx_chunk` at any point;
in-band nesting also occurs via bulk-out RX: `poll_events` →
`l_rint` (`:749`) → line-discipline echo → `t_oproc` =
`qcdwc3devstart` → `tx_chunk` → `poll_events` again.

Shared unguarded state: `sc_ev_rd` (`:732`), `sc_ep0_state` +
`sc_ep0buf`/`sc_setup` (EP0 paths), bulk-out ring[2] TRB re-arm
(`:754-759`), bulk-in `ring[idx]` TRB (`:1203-1206`), file-static
`next_buf` (`:1195`, also races write-vs-start and is wrong across
instances). `dwc3dev_ep_cmd` writes PAR0/1/2 then the CMD register
non-atomically (`:456-470`): a nested `ep_cmd` interleaving between
parameter and command writes issues the wrong command and/or reads
the other's status — the classic corruption shape here.

Mitigations already present (partial): `TS_BUSY` set by `start`
(`:1149`) blocks start-vs-start re-entry, but `qcdwc3devwrite` never
sets TS_BUSY, and the timeout path ignores TS_BUSY entirely. Poll
budget (64 events, `:721`) bounds each nesting level's work, so stack
growth is bounded (each level ≤ ~1 KiB of chunk buffers) — corruption,
not crash-by-overflow, is the expected symptom: lost/duplicated
events, double `STARTTRANSFER`, EP0 state skew, silent TX chunk
drop/overwrite (outer tx sees inner TRB's HWO clear and returns
success for the wrong chunk).

**Boot impact: LOW.** Pre-connect (or with F1 unfixed) GEVNTCOUNT=0 and
every poll is a single register read + return. Risk activates on host
connect/enumeration traffic. Minimal fix direction (lead's call):
raise `spltty()` (or a dedicated IPL) across `poll_events` bodies
*except* around the `l_rint` loop, plus an `sc_polling` guard making
the timeout a no-op while a process-context poll is active; move
`next_buf` into softc and guard `tx_chunk` entry with the same flag.
Note `delay()` inside nested `ep_cmd` polls at raised spl would stall
the 10 ms timer — another reason to prefer the guard flag over spl.

### 2.3 `l_rint` spl discipline (F3, MED)

RX bytes are fed via `(*linesw[tp->t_line].l_rint)(buf[k], tp)`
(`:749`) with no `spltty()`, from both softclock (timeout) and process
(spl0) contexts. Contrast in-tree precedent in the same repo:
`qcuartdm` establishes its RX softintr at `IPL_TTY` and calls `l_rint`
inside `spltty()` (`kernel/qcuartdm.c:647,1240`). tty.c's input path
assumes spltty (races `ttread`/`ttwrite` spltty sections on the same
queue). Corroborated by c12-final §4.2 B9.

## 3. Attach ordering vs the qcdwusb wrapper

Upstream 8.0 `sys/dev/fdt/qcdwusb.c:56-65` (verified in the local
8.0 tree): `qcdwusb_attach` does `power_domain_enable()` +
`clock_enable_all()` + `reset_deassert_all()` **before**
`simplebus_attach()` recurses to children — parent-before-child is
structurally correct *when the wrapper is configured and patch 0004
applies*. Patch 0004 is one hunk accepting `qcom,dwc-usb3-msm`
(stock wrapper string) alongside `qcom,dwc3`.

Substance behind those calls on stock taimen DT (working-tree
`qc8998gcc.c`, parallel-edited): wrapper `clocks` are downstream
*hashed* IDs (`0xb3b4e2cb`… `base.dts:4144`); `qc8998gcc_xlate`
translates only the 4 UART hashed IDs, `enable` returns early for
id ≥ NUM_CLKS / no branch row (`qc8998gcc.c:628ff`) — USB clocks are
dummy no-ops. Resets are real for 7 USB BCRs with downstream-space
selection by compatible (`qc8998gcc.c:270-277`, ssusb downstream 7 =
`0xf000`) — deassert is idempotent. GDSC is a registered no-op stub.
Net: even the correct wrapper ordering currently amounts to
"deassert USB BCR + rely on ABL-left clocks/domains" — documented
v0 posture (`docs/msm8998-usb-device-mode.md:37-44`), not a new
finding, but it means F4's risk concentrates entirely on ABL handoff
state until GCC USB branches land.

At audit start neither gate was satisfied in TAIMEN/TAIMENRD: no
`qcdwusb*` line meant `qcdwusb.c` was not compiled in, and upstream
`simplebus_attach_node` (`sys/arch/arm64/dev/simplebus.c`) recurses
only via a matched driver's `simplebus_attach` — the unmatched
`ssusb@a800000` wrapper (`qcom,dwc-usb3-msm`, `base.dts:4127-4128`)
pruned its subtree including `dwc3@a800000` (`base.dts:4153`); and
even with the wrapper, stock runtime DT (base+DTBO12) carries **no
`dr_mode`** on the dwc3 node (`base.dts:4153-4165`; `grep dr_mode
dtbo12.dts`: none — the `dr_mode="peripheral"` shape in docs is the
downstream *wahoo* overlay, `research/qmp-usb3-plan.md:57-61`) →
match len≤0 → 0. (Shim does no DT compat rewrite — grep of `boot/`
for dwc/ssusb: no hits.)

**Both gates were fixed in the working tree during the audit**
(verified by re-read): `qcdwusb* at fdt?` + `qcqusb2phy* at fdt?`
added to both configs (TAIMEN:126-127, plain), and `dwc3dev_match`
relaxed (`:841-845`): absent `dr_mode` now claims the node; only
explicit `host`/`otg` strings reject. Consequences the lead must
price in: (a) attach now actually runs on stock taimen DT (with
0004+0006 in the build) — §1's bounded dead-clock behavior and the
F5 first-read caveat become live, and the §2 reentrancy risk is no
longer dormant-by-absence once a host connects; (b) the best-effort
`phy_enable_prop_idx(…, "usb-phy", 0)` (`:912`) now finds the
configured qcqusb2phy provider on HW (bounded power-on, §1 A6) —
ordering is core-read (`:908`) → PHY enable (`:912`) → poke/reset;
absent provider (virt) is a silent no-op. Residual ordering note:
file position of `qcdwusb*` *after* `qcdwc3dev*` (TAIMEN:125-126)
is irrelevant — wrapper attach recurses to the child immediately,
and both are plain-pass consumers after the `early 1` GCC provider.

QSCRATCH poke placement is otherwise sound relative to wrapper
ordering: it runs inside core attach after the wrapper (if any) has
enabled clocks, before PRTCAPDIR (`:925` before `:935`), with every
failed check skipping non-fatally. Its comment's premise (wrapper
clocks enabled) is exactly the F1/F4 caveat. Comment claim that
`qcom,select-utmi-as-pipe-clk` is "present on taimen's merged DTBO
wrapper" is contradicted by host-local DT evidence (grep
`select-utmi` over base+dtbo12: no hits; only `utmi_clk` clock-name
and `phy_type="utmi"`) — F10, cosmetic for behavior (dance skipped;
VBUS override still poked).

## 4. Config placement (`qcdwc3dev* at fdt?` after `qcuartdm*`)

- `kernel/TAIMEN:125` / `kernel/TAIMENRD:142`, identical plain
  `qcdwc3dev* at fdt?`, immediately after `qcuartdm*`, after the
  `early 1` providers `qc8998gcc`/`qc8998tlmm` (`TAIMEN:122-123`);
  the wrapper/PHY lines added during the audit follow at
  `TAIMEN:126-127` (TAIMENRD:143-144 by the same +2 shift — verify
  against current sha at commit). Plain (consumer) placement is
  correct per the C.9 audit rule (providers in early pass 1,
  consumers pass 0; `research/c9-config-audit2.md` §1.5). File
  position vs `qcuartdm*`/`qcdwusb*` is cosmetic — within a pass,
  sibling attach order is DT order, not config order; and this node
  is nested under the wrapper, so its attach moment is decided by
  wrapper recursion.
- Sync: active-line diff TAIMEN↔TAIMENRD (executed this audit) shows
  exactly the one intended `config` line difference. ✓
- Console safety: driver registers no `cn_tab`/consinit (grep:
  `qcdwc3dev_console_write` at `:1246` has no callers); it cannot
  hijack the UARTDM/PL011 console. `qcuartdm*` before it is therefore
  not load-bearing — but harmless.
- **Companion lines (F1, fixed in-tree during audit):** patch 0006
  adds the gadget line to GENERIC after `qcdwusb*` (`0006:23-24`);
  TAIMEN initially lacked the wrapper half of that pair (child
  unreachable, §3) — now present (`:126` wrapper, `:127` PHY, both
  plain). Remaining placement caveat is only F9's GENERIC match
  ordering.
- Absent-HW / virt risk: `grep -c qcdwc3\|DWC3
  tests/fixtures/taimenrd-c12-boot.log` = **0** (executed; matches
  c12-final §4.6 — note this fixture predates the relaxed match and
  the new config lines, so re-verify skip-cleanliness with the next
  QEMU fixture; the mechanism is unchanged: no `snps,dwc3` node on
  virt, compat check `:832` fails before any `dr_mode` logic).
  Match itself remains pure OF property reads — no MMIO, no
  allocation. Disabled nodes are skipped by simplebus
  (`OF_is_enabled`) before match. No boot-blocking risk on virt;
  on taimen the now-reachable attach is bounded by §1 (F5 caveat).

## 5. Panic / unbounded-loop grep

Executed over all `kernel/*.c`: **`panic(` = 0, `KASSERT` = 0 in every
file**; no `while(1)`/`for(;;)` anywhere (grep). qcdwc3dev loop
inventory (all bounded): cmd poll 100 000 busy iterations (`:444-453`,
no `delay` — dead-HW cost only, §1 A9); event drain budget 64
(`:724,732`); RX copy ≤512 (`:748`); reset poll 1000×100 µs (`:944`);
halt poll 2000×1 ms (`:999`); tty start drain ≤512 B (`:1144`, also
`c_cc>0` + `getc<0` break); tx wait 10000×100 µs (`:1201`);
write loop bound by `uio_resid` (`:1228`); console_write by `len`
(`:1249`, `n≥1` progress or error exit). Caveat carried from
c12-final §4.3: the 100k busy-poll has no `delay()` — on garbage-busy
reads it is the largest single spin (≤~25 ms/cmd at MMIO latencies),
and nested via F2 it multiplies; at the 10 ms timer cadence a
permanently-garbage event stream could saturate a CPU in softclock
context (livelock-shaped, not a hang of autoconf). Reachable only
post-F1 with a wedged core; note for the F2 fix (guard flag also
caps this).

## 6. C.9 drivers — attach failure-isolation quick scan

Common pattern (all seven): compatible-only match (no MMIO/alloc);
attach guards `fa_nreg`/window-size, `bus_space_map` fail → printf +
return; providers registered only on the success path; no
panic/KASSERT/unbounded loops (§5). Configured in TAIMEN{,RD}:
`qc8998gcc` (early 1), `qc8998tlmm` (early 1), `qcuartdm` (plain),
and — since mid-audit — `qcqusb2phy` (plain, TAIMEN:127; exercised
via `phy_enable_prop_idx` from dwc3dev attach `:912`). The remaining
three (`qcapcs8998`, `qglinkrpm`, `stmfts8998`) are not linked (no
config lines), so their boot risk is currently zero regardless of
the notes below.

| Driver | Attach isolation | Worst-case attach stall | Verdict |
|---|---|---|---|
| `qc8998gcc` (conf) | nreg/#clock-cells<1>/size `<0x52008` (`:193`)/map guards → return; `clock_get_frequency("xo")` 0→default fallback; clock+reset+GDSC-stub registers only at end (`:500-573` working tree) | none (no polls) | PASS |
| `qc8998tlmm` (conf) | nreg/size/map guards → return; `M_WAITOK` mallocarrays (cannot return NULL); IRQ absent/failed tolerated — GPIO+pinctrl still register, intr error only printed (`:399-465`) | none | PASS |
| `qcuartdm` (conf) | nreg/size/map guards → return (`:1155-1172`); `clock_enable_all` best-effort; `pinctrl_byname` result ignored; no-IRQ → polled-TX fallback, attach completes; edge: softintr-establish fail returns *after* `init_hw`/console registration (partially alive, LOW — establish failure ≈ never) | bounded spins exist (`QCUARTDM_POLL_TIMEOUT` 100 000, `:327,350`) | PASS w/ note |
| `qcapcs8998` (not conf) | nreg/size/map guards → return; single IPC read post-map; IRQ fail tolerated; mbox registered (`:161-212`) | none | PASS if enabled |
| `qcqusb2phy` (conf since mid-audit) | nreg/size/map guards → return; attach only maps + `phy_register` (`:208-236`); MMIO deferred to enable callback, PLL poll bounded 100×100 µs (`:305-314`) — cleanest of the set. New caller: gadget attach `phy_enable_prop_idx` (`qcdwc3dev.c:912`, void) → worst added ~10 ms on PLL failure, then power-off + EBUSY ignored by caller | ≤~10 ms (only when gadget attaches) | PASS |
| `qglinkrpm` (not conf) | Thorough: no-msg-ram/small-window/map-fail returns; TOC magic/count/geometry validated *before any write*; VERSION/OPEN failure paths return/print without votes (`:910-1142`) | **Up to ~10 s** if enabled with dead peer (5000×1 ms VERSION + 5000×1 ms OPEN polls, `:211-212`) — bounded but boot-visible; keep unconfigured until needed, or shorten | PASS w/ stall note |
| `stmfts8998` (not conf, i2c) | addr validation → return; polled READ_INFO (iic-layer bounded); all-zero/all-ones reply → EIO return (`:229-260`) | iic timeout bound | PASS if enabled |

Boot-relevant conclusion: the three configured C.9 drivers fail
isolated exactly like qcdwc3dev's guards; nothing in the C.9 set can
wedge autoconf on virt (no nodes → match=0) or on taimen (guards
return). qglinkrpm's 10 s ceiling is the only long-stall shape in the
family and it is not configured.

## 7. Minimal fix list for the lead (ordered; no code changed here)

1. **F1 follow-through (gates already fixed in-tree):** confirm the
   build actually applies 0004 (wrapper match) + regenerated 0006
   and that `qcdwusb0`/`qcqusb2phy0` appear in dmesg before
   `qcdwc3dev0 … DWC3 rev` on HW; re-run QEMU virt skip-clean with
   the new config lines + relaxed match (fixture predates both).
2. **F2/F3 (before first connected HW test):** `poll_events` guard
   flag + `spltty()` around the RX `l_rint` loop; `next_buf` into
   softc. Without this, first enumeration traffic races the 10 ms
   timer — now a live risk, not dormant-by-absence.
3. **F4/F5 (with F1 live):** keep wrapper as the clock/reset owner;
   add a hard sanity check after `:908` (e.g. GSNPSID nonzero and
   GHWPARAMS3 HSPHY_IFC ∈ {1,3} else return) so dead-clock reads
   0/~0 cannot masquerade as a running gadget.
4. **F9 (GENERIC only):** in 0006's GENERIC hunk, omit `xhci* at fdt?`
   from gadget builds or gate one driver by `dr_mode` — with the
   relaxed match, config selection is the only arbiter on
   absent-prop nodes.
5. **Process:** 0006 already regenerated byte-identical at last
   check (1262 lines) — keep it that way at freeze +
   `tools/verify_patches.sh`; fix F10 comments (QSCRATCH prop
   claim, TAIMEN headers) in the same pass.

## 8. Checks run in this audit

- Full read of `kernel/qcdwc3dev.c` (committed 1063-line version,
  then working-tree 1256- and 1262-line versions incl. attach,
  poke `:336-412`, poll/timeout `:717-823`, tty section);
  `git diff` of the parallel edits at each freeze point, incl. the
  mid-audit config additions and match relaxation (re-read
  `dwc3dev_match:826-846`, attach head `:908-931`).
- Configs: full reads; active-line diff TAIMEN↔TAIMENRD (only
  `config` line); grep for qcdwusb/xhci/companion lines (absent).
- Upstream 8.0 sources in local tree: `qcdwusb.c:56-65`,
  `xhci_fdt_match:73-86`, `simplebus.c` attach-node/submatch
  (autoconf recursion + early passes).
- Stock DT evidence: `/tmp/opencode/c9-hw/base.dts` ssusb/dwc3 nodes
  (`:4127-4165`), dtbo12 greps (`dr_mode`, `select-utmi`: absent).
- Greps (executed): `panic(`/`KASSERT`/`while(1)` over all
  `kernel/*.c` (all zero); spl/timeout inventory; clock-call grep in
  qcdwc3dev.c (none); `qcdwc3dev_console_write` callers (none);
  shim DT-rewrite grep over `boot/` (none); fixture DWC3-line count
  (0); 0006-body extract-and-cmp vs kernel file (IDENTICAL at freeze).
- C.9 scan: attach bodies of qc8998gcc/qc8998tlmm/qcuartdm/
  qcapcs8998/qcqusb2phy/qglinkrpm/stmfts8998 read directly.
- No VM builds, no QEMU runs, no device contact, no code edits.
