# USB-C serial path audit, end-to-end (Task 51)

Pixel 2 XL (taimen) debug serial via USB-C Android Debug Cable ("cereal"
scheme): cable electrical facts, shim (`boot/uart.c`) vs kernel
(`kernel/qcuartdm.c`) vs Linux `msm_serial.c` register cross-check, mireo
host build check of the UARTDM shim, failure-mode table, and a
pre-hardware bench checklist. Read-only research + host build only; no
device contact, no VM builds, no code edits. This file is the only
artifact.

## 0. TL;DR / verdict

- **Cable:** the path is SBU1/SBU2 only, not USB D+/D−. Phone TX → SBU1
  (USB-C A8), phone RX → SBU2 (B8), GND → A1. The FT232 adapter crosses
  over normally: adapter RXD → A8, adapter TXD → B8, adapter GND → A1,
  adapter VCC (red) **unconnected**. Orientation is directional (flip
  the plug and TX/RX swap). A plain USB-C cable carries no SBU breakout
  and gives fastboot only; SuzyQ/SuzyQable is a different debug path
  (ChromeOS/Citadel) and does **not** give Pixel 2 SoC UART — do not
  procure (§1.5).
- **Enablement:** retail ABL keeps UART off. Documented flow is unlock
  (owner-authorized, wipes userdata) → fastboot → `fastboot oem uart
  enable` → serial at **115200n8** (§1.4). Whether ABL leaves clock,
  pinmux, CSR baud code, DMEN and TX-enable in the state the shim
  silently assumes is **[UNKNOWN]** until a hardware probe (§6).
- **Code:** shim and kernel polled TX sequences are instruction-for-
  instruction the Linux `msm_poll_put_char` sequence (SR/ISR poll,
  `CR_CMD_RESET_TX_READY`, `NCF_TX=1` + readback, `SR.TX_READY` poll,
  `TF` write, trailing poll) — every offset and bit agrees (§2.1–2.2).
  The divergences that matter are all in what surrounds that core:
  the shim does **no init at all** (no IMR=0, DMEN=0, FIFO resets,
  TX/RX enable, clock, pinmux — `boot/uart.c:140-161` vs kernel
  `qcuartdm_init_hw` `kernel/qcuartdm.c:310-318` vs Linux earlycon
  setup), both shim spins are **unbounded** while the kernel now
  bounds at 100000 polls and drops the char
  (`kernel/qcuartdm.c:205,325-388`), and **neither shim nor kernel
  programs a baud rate**: 115200 works only if ABL left a coherent
  GCC-rate + CSR-code pair (`kernel/qcuartdm.c:46-55,695-710`).
  Standalone `kernel/qc8998gcc.c` / `kernel/qc8998tlmm.c` exist and
  the TAIMEN configs list them `early 1`, but `qcuartdm.c` still
  never calls `clock_enable()` and its attach comment still says
  "no GCC provider yet" (`kernel/qcuartdm.c:1171-1180`) — integration
  gap for lead, §2.3 D10.
- **Build:** UARTDM shim builds clean on mireo and the binary really
  talks to `0xc1b0000` with the right offsets — objdump spot-check in
  §3 (no PL011 constants survive).

Provenance / snapshot: public sources fetched 2026-12-20 (Easton howto
README raw, google/usb-cereal README + `docs/cereal-sch.PDF` text
layer, `torvalds/linux` master `msm_serial.c` raw). pmOS wiki
`Serial_debugging:Cable_schematics` was attempted and is bot-walled
(Anubis challenge) — pmOS facts below rest on the repo's earlier
citations (`research/linux-references.md:186-198`) plus the two
primary sources. Repo snapshot audited: `boot/uart.c` sha256
`2f51fc6b…d3`, `boot/Makefile` `c26ab2cc…e6`, `kernel/qcuartdm.c`
sha256 `cfc3c0a8…78d` (1296 lines, 2026-12-20T03:15Z). Note:
`qcuartdm.c` changed during this audit (unbounded polls → bounded
H5 hardening); line numbers below are the snapshot above, older
research files (`uartdm-attach-test.md` §3/§6) describe the previous
unbounded kernel.

## 1. Cable electrical / signal facts

### 1.1 Required wiring (Easton howto, primary source)

Peter Easton's "How To Make Your Own Pixel 2, Pixel 3 or Pixel 4
Debugging Cable" builds a cable from a USB-C male-to-female
passthrough breakout board (ELab Bay USB 3.1 CM/CF) plus a SparkFun
USB-to-TTL serial cable (FT232 in the USB-A shell), with a normal
USB-C→USB-A cable plugged into the breakout's female side to the
host. Wiring onto the breakout (positions are silkscreened A/B):

| Breakout position | USB-C pin | FTDI wire (SparkFun 12977 colours) | Direction |
|---|---|---|---|
| A1 | GND | black (GND) | common ground |
| A8 | SBU1 | yellow (RXD, adapter input) | phone TX → adapter RX |
| B8 | SBU2 | orange (TXD, adapter output) | adapter TX → phone RX |
| — | — | red (VCC) | **leave unconnected**, tape off / cut |

Easton: "GND, the Black Wire, should be connected in position A1 …
RXD, the Yellow Wire … A8 … TXD, the Orange Wire … B8 … VCC, the Red
Wire, should be left alone." He also warns not to use the cable
until the breakout pins are taped/insulated in a case (short risk).

The naming trap: Easton's "RXD→A8, TXD→B8" (adapter side) and Google
usb-cereal README's "SBU1 pin corresponds to TX and SBU2 pin
corresponds to RX" (target side, see §1.2) are the **same** wiring,
read from opposite ends. Phone TX lands on SBU1/A8, where the
adapter's RXD input listens; the adapter's TXD output on SBU2/B8
drives phone RX. Normal serial crossover — TX does not go to TX.

Only three signal wires are needed (TX/RX/GND). No resistor is
soldered into Easton's DIY cable: CC/VBUS/D+/D− continuity is
provided by the passthrough breakout plus the ordinary host USB-C
cable plugged into its female side, which is also the fastboot
channel (Easton: plug a USB-C cable into the breakout, plug both USB
and serial into the computer, then `fastboot oem uart enable` over
the USB leg). Do not improvise a bare FTDI→USB-C-plug cable without
thinking about CC/VBUS: the phone side still has to see a valid
Type-C attachment (§1.2, §4).

### 1.2 Pins, orientation, and the usb-cereal board (Google, primary)

USB-C connector pinout (24 contacts): A1/B1 = GND, A8 = SBU1,
B8 = SBU2, A5 = CC1, B5 = CC2, A4/A9/B4/B9 = VBUS. The serial path
uses only the two SBU (sideband-use) pins in the **A8/B8** positions
in the orientation Easton documents; the usb-cereal schematic text
layer confirms the same nets (`PIJ10A8 … SBU1`, `PIJ10B8 … SBU2` on
its passthrough connectors J1/J2, `docs/cereal-sch.PDF`).

Google's `usb-cereal` (archived 2023-01-10, Apache-2.0) is the
reference board implementation of the same scheme: a passthrough
between two USB-C connectors, FT232RQ tapped straight into the SBU
lines through 0 Ω series resistors (schematic R1/R2 in the SBU
paths, R7/R8 `TXD_R`/`RXD_R` 0 Ω to the FT232), so USB data/power
pass through untouched while serial is broken out. README warnings,
verbatim in substance:

- "not a USB-C hub/splitter … not USB-C spec compliant … might
  damage target devices that hasn't been designed to work with
  USB-Cereal";
- "operate correctly only when SBU1 pin corresponds to TX and SBU2
  pin corresponds to RX" (orientation, §4 F6);
- logic level is DIP-switch selected 1.8 V/3.3 V, not automatic;
  wrong setting "might permanently damage your device", start at
  1.8 V if unsure.

Resistor scheme (from the schematic text layer, not visually
traced): R18 and R20 are **5.1 kΩ** on nets `DBG_CC1`/`DBG_CC2` —
the standard CC pull-down (Rd, UFP/device advertising) value — and
`DBG_VBUS` is the board's power domain. In other words the cereal
board presents itself as a device on CC (so a host/source accepts
the connection) while passing VBUS/D+/D− through. Easton's breakout
gets the same CC termination implicitly from the host cable/source
it passes through to. **Verify R18/R20's far end against the PDF
page visually before cloning the board** — the text layer proves
component values and net names, not the trace topology.

Easton troubleshooting confirms directionality empirically: gibberish
or nothing → "the debugging cable is directional and may not work
correctly if plugged in upside-down … top side of the breakout board
facing in the same direction that the screen is". Flipping the plug
swaps SBU1↔SBU2 (A8↔B8), i.e. phone TX output ends up wired to the
adapter TX output — no comms, and two outputs fighting until you
flip it back (§4 F6).

### 1.3 Logic voltage: 1.8 V vs 3.3 V — unresolved for taimen

- Easton's documented-working adapter is the SparkFun 12977 FT232
  cable, a **3.3 V** TTL cable, used on Pixel 2/3/4.
- usb-cereal supports **both** 1.8 V and 3.3 V by DIP switch and
  warns explicitly that the wrong level can permanently damage the
  target, advising 1.8 V first when unsure.
- **No source fetched for this audit states the taimen SBU/UART IO
  voltage.** MSM8998 TLMM gpio4/gpio5 (`uart_console_active`, see
  `research/c9-hw-data.md:143-162`) are SoC pins; what voltage the
  Type-C mux/SBU path presents is a board-level fact not in DT.

Conclusion for the bench (§5): measure the phone's idle TX level
with a DMM/scope before ever connecting an adapter's TX output, and
prefer a level-selectable adapter (usb-cereal DIP at 1.8 V first, or
an FT232 with solder-jumper/level-shifter) for first light on
taimen. Easton's 3.3 V success on Pixel 2 is evidence the SBU path
tolerates 3.3 V in practice, but it is not a datasheet guarantee for
this board — treat "3.3 V works on Pixel 2" as reported practice,
not proof. RS-232 (±12 V) adapters and 5 V-tolerant-unverified
clones are damage risks, full stop.

### 1.4 Enablement flow and 115200n8 expectations

Easton (GrapheneOS-linked flow), condensed:

1. Unlock the bootloader (factory reset, data loss — owner decision,
   see repo safety rules in `docs/debugging.md:3-6`).
2. Boot to fastboot (Power + Vol-Down), connect **both** legs: the
   passthrough USB cable (fastboot) and the FTDI serial cable.
3. `fastboot oem uart enable` → expect `OKAY`.
4. A new `/dev/ttyUSB0` appears (that only proves FTDI enumeration
   on the host — it exists whenever the FTDI is plugged in, phone
   attached or not; do not treat it as proof of the phone path).
5. `minicom --device /dev/ttyUSB0`, unlimited scrollback, then boot
   the phone from fastboot menu (Vol keys) and watch kernel logs.
6. `fastboot oem uart disable` to turn it off. Easton's DANGER note:
   locking the bootloader does **not** disable UART — disable UART
   before relocking or daily use (security: UART console = root).

Repo-side expectations agree: console UART is BLSP2 UART1
`serial@c1b0000` at 115200n8 (`docs/debugging.md:81-82`,
`research/linux-references.md:188-190`,
`research/taimen-dtb.md:134-137` — stock cmdline
`console=ttyMSM0 … earlycon=msm_serial_dm,0xc1b0000`; DT
`stdout-path="serial0"` has **no speed suffix**, so the kernel
defaults `stdout_speed`→B115200, `kernel/qcuartdm.c:1201`).
BLSP1 UART3 is WCN3990 BT HCI at 3.2 Mbaud, not a console — do not
tap it. Host terminal: 115200, 8 data bits, no parity, 1 stop,
no hardware/software flow control (the cable has no RTS/CTS wiring;
`qcuartdm_start`/param leave CTS unmonitored even if CRTSCTS is
requested, `kernel/qcuartdm.c:764-776`).

Unknowns in this flow for taimen specifically: whether ABL's uart
enable persists across reboot/`fastboot boot` of a custom payload,
and whether ABL leaves the UART clock/pins/CSR enabled at handoff
to the payload — both flagged **[UNKNOWN]** in
`research/taimen-dtb.md:353-355` and `research/c9-hw-data.md:220-224`,
and both load-bearing (§4 F1/F2/F11). The stock-Android capture in
§5 Phase F is how you prove them before OpenBSD is involved.

### 1.5 SuzyQ incompatibility — confirmed, do not procure

Easton, intro: "Unlike a standard USB cable **or a Suzy Qable**, a
debugging cable allows for uart debugging via Serial TTL to retrieve
the kernel logs." His troubleshooting adds that repeated USB
reconnect churn under Android "even happens to the commercially
available Suzy Qable used for debugging ChromeOS or retrieving
citadel logs" — i.e. SuzyQ's target is the ChromeOS/Citadel debug
path, not the phone SoC UART. Repo prior research is unambiguous
and consistent across three files: "SuzyQ/SuzyQable does **not**
work for Pixel 2 SoC UART" (`docs/debugging.md:76`,
`docs/hardware.md:55`, `research/linux-references.md:195`). The
Pixel 2 SoC UART reaches the connector only as raw TTL on SBU1/SBU2
after ABL muxes it there (`oem uart enable`); a SuzyQ expects its
own accessory/debug interface and never becomes that TTL tap. If a
SuzyQ appears to enumerate, it is talking to something else (or
nothing) — it will not produce `ttyMSM0`/BLSP2 logs.

### 1.6 Cable variants — what to buy/build

| Variant | Serial? | Notes |
|---|---|---|
| Easton DIY: passthrough breakout + FT232 TTL cable (SparkFun 12977, 3.3 V) + host USB-C cable | Yes (documented Pixel 2/3/4) | A1/A8/B8 wiring §1.1; red VCC off; tape/insulate breakout. Colours are SparkFun-specific — trust printed TXD/RXD/GND labels on non-SparkFun clones, not colours. |
| Google usb-cereal board | Yes (reference design) | Passthrough + FT232RQ, DIP 1.8/3.3 V (start 1.8 V), 5.1 k CC Rd; not for sale/supported by Google, build from published ECAD. |
| Commercial "Android debug cable" (FTDI/CH340/CP210x on SBU breakout) | Should, if truly SBU-wired | Verify A8/B8 pinout by continuity (§5B) before trusting; verify logic level (§1.3) — many clones are 5 V or 3.3 V only. |
| Plain USB-C charge/data cable | **No** | SBU pins are not broken out; fastboot/USB only. The #1 procurement mistake. |
| USB-C→USB-A adapter / charge-only cable in the passthrough leg | USB may fail | Charge-only legs have no D+/D− → no fastboot → no `oem uart enable` even if serial wiring is right. |
| SuzyQ / SuzyQable | **No** (§1.5) | ChromeOS/Citadel path. Do not procure for this. |
| DB9 RS-232 adapter "that looks the same" | **Damage risk** | ±12 V on SBU. TTL only. |
| FTDI cable with red VCC wired to VBUS/SBU | Damage/back-power risk | Easton: leave red alone, tape it off. The adapter is powered from host USB; the phone leg must not feed it. |

## 2. Shim vs kernel vs Linux msm_serial — register cross-check

Sources: `boot/uart.c` (213 lines, snapshot above), `kernel/
qcuartdm.c` (1296 lines), Linux `drivers/tty/serial/msm_serial.c`
torvalds/master fetched 2026-12-20 (cited as `msm_serial.c:NNN`
from that fetch; the repo's own comment block in `boot/uart.c:29-106`
already records the same maxima — verified still accurate).

### 2.1 Register map — every offset/bit used by any of the three

| Off | Name (rd overlay / wr overlay) | Shim | Kernel | Linux | Verdict |
|---|---|---|---|---|---|
| 0x00 | MR1 | — | `RX_RDY_CTL` bit7, `CTS_CTL` bit6; RFR levels left firmware (`:772-776`) | same bits; startup programs RFR level = fifosize−12 | bits agree; kernel leaves RFR field unprogrammed (D6) |
| 0x04 | MR2 | — | bits/char mask 0x30, stop mask 0xC, parity mask 0x3 (`:733-762`) | identical encodings in `msm_set_termios` | agree |
| 0x08 | SR (rd) / CSR baud code (wr) | SR bits 2,3 only (`boot/uart.c:114-116`) | SR bits 0,2,3,4,5,6 (`:152-158`); CSR written only on table hit (`:727-730`) | SR bits 0–7 (adds RX_FULL b1, HUNT b7); CSR in `msm_set_baud_rate:1159` | shim subset is exactly the TX bits it polls; no shim CSR write ever (D3) |
| 0x10 | CR (wr) / MISR (rd) | `RESET_TX_READY (3<<8)` only (`:118-119,147`) | cmds `RESET_RX 1<<4`, `RESET_TX 2<<4`, `RESET_ERR 3<<4`, `START/STOP_BREAK 5/6<<4`, `RESET_STALE_INT 8<<4`, `RESET_TX_READY 3<<8`, `STALE_EVENT_ENABLE 80<<4`, `TX_EN b2`, `RX_EN b0` (`:161-170`) | identical values (`msm_serial.c:61-88`); additionally `NULL`, `RESET_BREAK_INT 4<<4`, `RESET_CTS 7<<4`, `PACKET_MODE`, `MODE_RESET`, `SET/RESET_RFR`, `PROTECTION_EN 16<<4`, `STALE_DISABLE 6<<8`, `FORCE_STALE 4<<8`, `TX/RX_DISABLE` | all repo values match Linux; kernel omits the extras (D5/D7) |
| 0x14 | IMR (wr) / ISR (rd) | reads ISR bit7 only (`:121-122,144`); never writes IMR | IMR bits TXLEV b0, RXSTALE b3, RXLEV b4, DELTA_CTS b5, CURRENT_CTS b6, RXBREAK_START b10; ISR_TX_READY b7 (`:174-180`) | identical (`msm_serial.c:90-97,110`) | agree; shim never masks IMR (D1) |
| 0x18 | IPR stale timeout | — | DM encoding: `(rxstale & 0x1f) \| (0xffffff80 & (rxstale<<2))` (`:526-528`) | DM mask `0xFFFFFF80` same (`:1155-1165`) | agree |
| 0x1c | TFWR (TX watermark cfg — **not** a status/full bit) | — | param writes **0** (`:785`) | `msm_set_baud_rate` writes **10** | deliberate divergence, documented `:778-784` (D6) |
| 0x20 | RFWR | — | param writes **1** (word) (`:786`) | **3/4 fifosize** (48) | deliberate divergence, same comment (D6) |
| 0x34 | DMRX | — | stale flush `0xffffff` in rearm (`:541-546`, `qcuartdm_stale_rearm`) | identical in `msm_handle_rx_dm` epilogue | agree |
| 0x38 | RX_TOTAL_SNAP | listed in shim comment block only | **not defined, never read** | used by DMA/stale RX counting | kernel TODO residue (D8) |
| 0x3c | DMEN | — (never written) | writes 0 (PIO) in init_hw + param (`:313,790`) | earlycon writes 0; PIO paths keep 0; DMA sets b2/b3 (1.4) or b0/b1 (<1.4) | agree on value; shim relies on ABL having left 0 (D1) |
| 0x40 | NCF_TX (DM count) | writes 1 per char (`:148-149`) | writes 1 per char (`:367-368`) | `msm_reset_dm_count(port,count)` variable (`:444-448`); poll path count=1 | agree for poll/1-char paths |
| 0x50 | RXFS | defined in comment only | defined (`:189`), never read | poll RX uses RXFS packing count + `FORCE_STALE` (`msm_poll_get_char_dm`) | both repo paths omit packing flush (D8) |
| 0x70 | UARTDM_TF (wr) / UARTDM_RF (rd) | TF write, `(unsigned char)c` (`:158`) | TF write `(uint32_t)c`; RF read `&0xff` (`:386,402`) | TF via `iowrite32_rep` word writes; RF word reads | agree; kernel CN path does not mask to u8 before TF (harmless with NCF=1, low byte only) |

Base-window size: kernel requires ≥0x74 (`QCUARTDM_SPACE`,
`:194`) and DT `reg` is 0x1000 on taimen; shim indexes the same
window via `uart_base[off/4]` (`boot/uart.c:127-138`) with no size
check possible. The TFWR "FULL" idea in older drafts is wrong on
all three sources: 0x1c is a writable watermark config, no code
polls it (shim comment `:65-69`, still true).

### 2.2 TX sequence, step by step

Linux reference (`msm_serial.c`): `msm_wait_for_xmitr:409-421`
(poll SR.TX_EMPTY, ISR.TX_READY break-out, `udelay(1)`, 500000
timeout, then `CR=RESET_TX_READY`), `msm_reset_dm_count:444-448`
(wait, write NCF_TX, readback), `msm_poll_put_char:1519-1545`
(save IMR, IMR=0, reset_dm_count(1), poll SR.TX_READY, write TF,
poll SR.TX_READY, restore IMR), `__msm_console_write:1609-1678`
(one reset_dm_count(total incl. expanded CRs), pack ≤4 chars/word,
poll TX_READY before each word, no trailing poll),
`msm_serial_early_console_setup_dm:1744-1759` (DMEN=0, RESET_RX,
RESET_TX, TX_ENABLE — note: TX only, no IMR write, no RX_ENABLE),
full path `msm_set_baud_rate:1127-1185` + `msm_reset:1007-1025`
(CSR, IPR, RFWR, TFWR=10, PROTECTION_EN, resets incl ERR/
BREAK_INT/CTS/RFR, DMEN=0, TX|RX_ENABLE, IMR=RXLEV|RXSTALE|
CURRENT_CTS|RXBREAK_START, stale rearm).

| Step | Linux poll_put_char | Shim `uart_raw_putc` (`boot/uart.c:152-161`) | Kernel `qcuartdmcnputc` (`:372-388`) | Kernel tty (`:829-905`) |
|---|---|---|---|---|
| Init before TX | earlycon setup (above) or full startup | **none** (header contract `boot/uart.h:7-13`) | `qcuartdm_init_hw` at cnattach: IMR=0, DMEN=0, RESET_RX, RESET_TX, TX\|RX_EN (`:310-318`) | init_hw at attach (`:1184`) + param(): MR1/MR2/TFWR=0/RFWR=1/DMEN=0/stale rearm/TX\|RX_EN (`:732-795`) |
| Mask IRQs around putc | save IMR, write 0, restore | none (DAIF masked at shim entry, no GIC code in `boot/` at all) | none in cnputc (relies on IMR=0 from init_hw; tty-open race possible, D9) | handler masks IMR=0 while handling (`qcuartdm_intr`), restores shadow |
| Wait TX_EMPTY / ISR break | `msm_wait_for_xmitr`, 500k×udelay(1) | identical loop minus timeout/udelay (`:143-146`) | identical loop, bounded 100000 polls, returns −1 **before** touching CR/NCF (`:353-365`) | same helper |
| `CR = RESET_TX_READY` | yes, end of wait_for_xmitr | yes (`:147`) | yes, only after successful wait (`:366`) | same |
| `NCF_TX = count` + readback | count=1 (poll) | 1 + readback (`:148-149`) | 1 + readback (`:367-368`) | 1 + readback |
| Poll SR.TX_READY | yes | yes (`:156-157`) | yes via `qcuartdm_wait_sr` (`:326-336,384-385`) | yes before TF write |
| Write TF (0x70) | 1 byte | 1 byte, zero-extended | 1 char (unmasked u32) | 1 char |
| Trailing TX_READY poll | yes | yes (`:159-160`) | yes, result ignored (`:387`) | polled fallback: yes; IRQ path: **no** (BUSY until TXLEV IRQ, TFWR=0) |
| `\n`→`\r\n` | console path expands; poll_put_char does not (caller expands) | **expands in `uart_putc`** (`:190-191`, prev-CR guard) | **does not expand** in cnputc (no `\r` handling in file); tty relies on termios OPOST/ONLCR | same |
| Timeout behaviour | wait_for_xmitr gives up after ~0.5 s then proceeds; TX_READY polls still unbounded | **all three spins unbounded** | all waits bounded 100000 polls; console drops char, tty wakes/retries (`:346,872-900`) | bounded |

RX (for completeness): shim has no RX path at all (TX-only by
design, `boot/uart.h:5`). Kernel `qcuartdmcngetc:390-403` polls
SR.RX_READY (bounded now) and reads RF&0xff, with no RXFS packing
flush — Linux `msm_poll_get_char_dm` reads RXFS, issues
`CR_CMD_FORCE_STALE`, reads RF, re-arms stale. Kernel RX IRQ path
does SR-drain + stale rearm and carries the same RXFS TODO
(`:587-593`: "DM packing-buffer residue … confirm on hardware"). Consequence: short DDB input (< 4 bytes
sitting in the DM packing buffer) may not arrive until the stale
timeout flushes it — input lag/garbled DDB entry risk, not TX risk.

### 2.3 Divergences (numbered; severity = impact on first light)

- **D1 (shim, high risk, unproven): no init.** Shim never writes
  IMR=0, DMEN=0, RESET_RX/TX, or TX_ENABLE. If ABL hands off with
  DMEN DMA/BAM bits set, TX disabled (CR bit2=0), FIFOs unreset, or
  IMR nonzero, the shim's TF writes go nowhere or hang — while
  kernel init_hw and both Linux paths explicitly clear all four.
  Mitigating fact: shim runs DAIF-masked with no IRQ handler, so a
  leftover IMR can't vector anywhere; and ABL's own console use
  probably leaves the UART in a sane PIO state — **[VERIFY]**, not
  known. The kernel's init_hw is the model if lead hardens the shim
  (suggested in §6, not implemented here).
- **D2 (shim, high): unbounded spins.** All three shim loops spin
  forever on a dead clock/garbage window (acknowledged
  `boot/uart.c:96-100`). Symptom: total silence, no panic possible.
  Kernel snapshot now bounds at 100000 polls (`:205,320-336`) and
  drops chars — but that only helps *after* the shim jumps; a dead
  clock kills the shim first and the kernel bound is never reached.
- **D3 (both, high): baud is firmware-or-nothing.** Shim never
  writes CSR(0x08)/IPR(0x18). Kernel `qcuartdm_param` writes them
  only on a ≥2%-tolerance table hit at assumed 19.2 MHz; 115200
  misses at 19.2 MHz (best table entry ≤ divisor gives 150000,
  +30%), so B115200 keeps firmware CSR/IPR (`:695-710`). Linux
  reaches 115200 by programming the GCC core clock
  (`clk_round_rate`, e.g. 14.7456 MHz ÷8 ÷16) *and* CSR together
  (`msm_set_baud_rate:1147-1159`). Repo pair (rate+CSR) is coherent
  only if ABL left both halves matching; the assumed
  `QCUARTDM_SRC_FREQ 19200000` (`:213`) is a computation input,
  not a measured rate. See §4 F3.
- **D4 (shim address, medium): hardcoded base.** Shim UART base is
  compile-time `0xc1b0000` (`boot/Makefile:14`, fallback
  `boot/uart.c:111`); kernel takes the window from DT
  (`qcuartdm_init_cons:445-458`, attach `:1164-1169`). If ABL ever
  points stdout at Easel `serial@0c16f000` (serial1), shim still
  prints to the right pins while the kernel follows DT to the
  wrong UART (or vice versa) — split-brain symptom (§4 F12).
  DT `stdout-path` on stock taimen does resolve to
  `serial@0c1b0000` (`research/taimen-dtb.md:57-63`), so this is a
  robustness gap, not a current bug.
- **D5 (kernel init, low-medium): partial reset set.** Kernel
  init_hw does RESET_RX+RESET_TX only; Linux `msm_reset` also does
  RESET_ERR, RESET_BREAK_INT, RESET_CTS, RESET_RFR and clears
  MR1.RX_RDY_CTL. Kernel param does RESET_ERR on overrun in RX
  path only. Leftover error/break/CTS state from ABL could surface
  as spurious break framing early — cosmetic at first light.
- **D6 (kernel param, low): watermarks/RFR.** TFWR=0/RFWR=1word vs
  Linux TFWR=10/RFWR=48; MR1 RFR auto-levels left firmware vs
  Linux fifosize−12. TFWR=0 is load-bearing for the kernel's
  TXLEV-at-empty IRQ design (`:778-786`); if TFWR units/semantics
  differ on HW, tty TX stalls after first char (§4 F13). Polled
  console doesn't care. Shim doesn't touch either register.
- **D7 (kernel, low): no PROTECTION_EN, no FORCE_STALE, no
  RXBREAK_START/CURRENT_CTS interrupts.** All Linux extras the
  kernel deliberately omits (header `:41-57`). PROTECTION_EN
  (CR 16<<4) in `msm_set_baud_rate` is the only one with unclear
  first-light relevance — flagged, not claimed as a bug.
- **D8 (kernel RX, medium for DDB): no RX_TOTAL_SNAP counting, no
  RXFS/FORCE_STALE flush** (§2.2 RX note). TX unaffected.
- **D9 (kernel cnputc, low): no IMR save/mask.** Linux
  poll_put_char masks and restores; kernel cnputc assumes IMR=0.
  If tty is open (IMR RXLEV|RXSTALE|TXLEV live) and a panic/DDB
  printk hits cnputc concurrently with the IRQ handler, both call
  reset_dm_count — interleaving risk. Panic path clears much of
  this in practice; noted for completeness.
- **D10 (integration, high for reproducibility): clocks/pinmux
  providers exist but are not wired into qcuartdm.** Current
  snapshot: `kernel/qc8998gcc.c` implements real enable for the
  six UART gated clocks incl. `GCC_BLSP2_UART1_APPS_CLK (68)`
  (`:187-199`) plus UART RCG programming; `kernel/qc8998tlmm.c`
  implements `blsp_uart8_a` on gpio4–7 (`:118-125`); TAIMEN/
  TAIMENRD list both `early 1`. But `qcuartdm.c` attach still
  comments "No clock_enable() … yet" and calls only
  `pinctrl_byname(node,"default")` (`:1171-1180`), and early
  console (consinit, before autoconf) runs before either provider
  attaches anyway. So at first light: pinmux at attach **may**
  become real (TLMM provider registered early; attach-order caveat
  in `qc8998tlmm.c:138-141`), pinmux at consinit does not, and
  clock enable at any stage does not — everything still leans on
  ABL-left state. Lead's call; this audit only records the gap.

Everything not listed above — offsets, bit positions, CR command
values, IPR encoding, DMRX stale flush value, NCF_TX readback,
ISR break-out in the TX_EMPTY loop — matches Linux exactly in both
repo files. The shim's comment block (`boot/uart.c:29-106`) is an
accurate transcription of current Linux master, re-verified here
against a fresh fetch (incl. its note that there is no
`msm_serial.h` and no TFWR_FULL status bit).

## 3. Build check on mireo (UARTDM shim variant)

Isolated copy (does not clobber the shared mireo tree):
`boot/` copied from mireo `~/taimen-c3/repo` (sha256 of `uart.c`/
`Makefile` identical local↔mireo) to `/tmp/opencode/task51/boot`
on mireo, then:

```sh
ssh mireo 'cd /tmp/opencode/task51 && nix shell \
  nixpkgs#gnumake \
  nixpkgs#pkgsCross.aarch64-embedded.buildPackages.gcc \
  nixpkgs#pkgsCross.aarch64-embedded.buildPackages.binutils \
  --command sh -c "make -C boot clean && \
  make -C boot UART=UARTDM SHIM_BASE=0x80008000 TEST_HARNESS=0 \
  CROSS=aarch64-none-elf-"'
```

Result: **exit 0**. Compile line confirms the variant selects the
right backend: `aarch64-none-elf-gcc … -DUART_UARTDM
-DUART_BASE=0xc1b0000 …` for all objects (`boot/Makefile:13-14`).
Artifacts: `shim.elf` 41032 B sha256 `9a6a9d55…23`, `shim.bin`
6656 B `938a2dc5…6d`, `shim-image.bin` 6720 B `3fde6dd7…69`
(full hashes in Appendix). Only diagnostic: the pre-existing
linker `LOAD segment with RWX permissions` warning (single RWX
PT_LOAD by design, `boot/README.md:42`) — not UART-related.

Objdump spot-check (`aarch64-none-elf-objdump -d
--disassemble=uart_raw_putc boot/shim.elf`, linked at
`0x80008000`, `uart_raw_putc` at `0x800090e0`):

| Address | Instruction | Decodes to |
|---|---|---|
| `…910e4/910f0` | `mov x1,#8; movk x1,#0xc1b,lsl#16` | x1 = `0x0c1b0008` = UART_BASE+SR(0x08) |
| `…910f8` | `ldr w2,[x1,#12]` → `tbnz w2,#7` | ISR at base+0x08+0x0c=0x14, break-out on TX_READY bit7 |
| `…91100` | `ldr w2,[x1]` → `tbz w2,#3` | SR at +0x08, loop on TX_EMPTY bit3 |
| `…91108-91114` | `x2 = 0xc1b00010 − 8` | x2 = `0x0c1b0008` (SR ptr reused as base−8) |
| `…91118` | `mov w1,#0x300; str w1,[x2,#8]` | CR at 0x0c1b0010 ← `3<<8` = RESET_TX_READY ✓ |
| `…91120-91124` | `mov w1,#1; str/ldr [x2,#56]` | NCF_TX at 0x08+56=0x40 ← 1, readback ✓ |
| `…91128` | `ldr w1,[x2]; tbz w1,#2` | SR.TX_READY bit2 poll ✓ |
| `…91134` | `str w0,[x2,#104]` (w0 masked `&0xff` at entry) | TF at 0x08+104=0x70 ← char ✓ |
| `…91140` | `ldr w0,[x1]; tbz w0,#2` (x1 rebuilt `0x0c1b0008`) | trailing SR.TX_READY poll ✓ |

Compiler offset shifting (x2 = base+8, hence CR at +8, NCF at +56,
TF at +104 from x2) is correct arithmetic, not a bug. `uart_putc`
at `0x80009150` shows the `\n`→`\r` expansion (`cmp w3,#0xa` …
`mov w0,#0xd`). Symbols: `uart_raw_putc` (local), `uart_putc`,
`uart_puts`, `uart_hex64` present; **no** `0x09000000` PL011 base
immediate and no PL011 FR(0x18)/TXFF logic anywhere in the UARTDM
build (grep of full disassembly). A UARTDM build flashed/run on
QEMU virt would be invisible (prints to `0xc1b0000`, QEMU has no
such device) — expected, per `boot/README.md:164`; this check
proves codegen only, not hardware behaviour.

## 4. Failure modes

Stage key: **S** = shim (pre-jump), **K** = kernel early console,
**T** = kernel tty. "Wire" = what the host terminal sees.

| # | Mode | Stage | Wire symptom | Distinguishing test |
|---|---|---|---|---|
| F1 | **Dead GCC clock** (core and/or iface not enabled; ABL gated it, or clk dropped) | S: hang; K: silent | S: *nothing, ever* (shim spins in TX_EMPTY loop, first char never written). K alone (if shim somehow passed): chars dropped at 100k-poll bound, boot continues dark, evidence only in msgbuf/ramoops | Stock-Android capture (§5F) also dead ⇒ ABL/clock, not OpenBSD. Scope SBU TX pin: flat. Register reads return 0 / SR never sets TX_EMPTY\|TX_READY — same shape as `uartdm-attach-test.md` runs A/D |
| F2 | **Pinmux not applied** (gpio4/5 not `blsp_uart8_a`; shim never muxes, K consinit runs before TLMM attach) | S/K | Registers work internally (TX "succeeds"), wire flat/idle — pin not driven to SBU path. Scope at SoC-side test point vs connector SBU distinguishes mux vs cable | K attach `pinctrl_byname` (D10) may fix it *after* consinit — symptom: kernel log appears mid-boot, early lines missing. TLMM state readback via probe payload (§5) |
| F3 | **Wrong baud** (ABL RCG rate ≠ CSR code assumption, or host terminal ≠115200n8, or parity/stop mismatch) | S/K/T | Garbled/framing-error text, sometimes partially readable at related rates; at 2× off, periodic junk | Stock capture garbles identically ⇒ ABL pair wrong, not OpenBSD (neither writes CSR — D3). Try host baud sweep only as diagnostic; fix is GCC rate programming (lead), not terminal |
| F4 | **Cable: plain USB-C cable** (no SBU breakout) | all | Fastboot works, serial totally dead, no F1 hang (shim registers still respond) | Continuity: A8/B8 at phone plug do not reach FTDI (§5B). Swap in breakout cable |
| F5 | **Cable: TX/RX swapped or GND missing** | all | Swapped: dead + possible output contention. Missing GND: erratic/gibberish, level shifts with host/phone charger state | §5B continuity table catches both pre-power. GND missing often "works" via passthrough USB ground then breaks when charger topology changes |
| F6 | **Cable flipped** (SBU1↔SBU2) | all | Dead or gibberish (Easton directional warning) | Flip plug 180°, or re-pin A8/B8. Mark orientation with tape/paint (§5) |
| F7 | **Wrong logic level** (3.3 V into 1.8 V domain, 5 V clone, RS-232) | all | May "work" briefly then corrupt/damage; RS-232 = immediate damage risk. No clean signature — damage is the failure | Measure idle TX (§5D) *before* connecting adapter TX. Start 1.8 V (usb-cereal DIP) |
| F8 | **ABL silencing retail UART** (locked bootloader, `oem uart enable` never run, or ABL re-disables on payload boot) | S/K | Identical to F1/F2 from OpenBSD's side: hang (S) or drop (K). Stock boot also silent | `fastboot oem uart enable` returns OKAY and stock kernel logs appear ⇒ enablement was the gate. Locked bootloader ⇒ cannot enable (Easton flow requires unlock) |
| F9 | **DMEN left in DMA/BAM mode by ABL** | S (K immune: init_hw writes DMEN=0) | Shim TF writes consumed by DMA engine / count semantics wrong → garbled or hung shim, kernel then fine | Shim marker absent but kernel (via ramoops/other console) alive. Fix candidate: shim DMEN=0 in a minimal init (D1, lead) |
| F10 | **TX_ENABLE left off / FIFO unreset by ABL** | S (K immune) | Shim hangs on TX_READY poll forever | Same signature class as F1; distinguish by probe payload reading SR/CR and printing via ramoops |
| F11 | **ABL DT/handoff surprises** (stdout-path rewritten, DTBO frag106 not applied, ABL patches `/chosen`) | K/T | Shim fine (hardcoded 0xc1b0000), kernel console claims wrong/no UART: complete boot on wire stops at shim banner. Or: live console, no `qcuartdm0` attach line (status=disabled divergence, `early-console.md` §4.4.6) — that one is *correct* behaviour, don't chase it | Capture ABL-passed DTB in probe (§5F); verify resolved stdout = `/soc/serial@0c1b0000` specifically |
| F12 | **Wrong UARTDM claimed** (stdout → Easel `serial@0c16f000`, serial1) | K | Kernel prints to wrong pins; tap on main SBU stays dark after shim handoff — looks like "kernel never boots" | Shim banner then silence + ramoops shows full boot. DT check (F11) |
| F13 | **TXLEV interrupt never fires** (TFWR=0 semantics wrong, IMR/IRQ wiring wrong) | T | First tty char(s) out, then TX stalls forever (BUSY never cleared); polled console unaffected | `stty`/cat hangs after first line; polled fallback (no-IRQ DT) works ⇒ IRQ path is the fault (D6) |
| F14 | **RX packing stale** (no RXFS/FORCE_STALE flush) | K/T input | DDB/tty input lags or short entries need extra chars/timeout to appear; TX perfect | Send `D` then Enter slowly vs paste; compare. Kernel TODO (D8) |
| F15 | **Host terminal settings** (flow control on, wrong device, local echo fibre) | host | Echo soup, dropped input, or nothing on a working link | §5C loopback isolates host side completely before phone is involved |
| F16 | **VCC (red) wired** to phone VBUS/SBU or 5 V adapter on SBU | all | Back-powering, corrupt levels, possible damage | §5B: red must be open-circuit both ends, insulated |

Cross-reference: F1/F11/F12 signatures overlap heavily (silence) —
the bench checklist (§5) is ordered to separate cable → host →
stock-phone → shim → kernel in that order, changing one variable
at a time, exactly so these don't get debugged as each other.

## 5. Pre-hardware bench checklist (paper protocol, no device touched yet)

Owner gate first: unlocking wipes userdata and `oem uart enable`
requires unlocked fastboot. Nothing below authorizes that step;
steps A–E need no phone at all. Steps F–G are the future authorized
hardware session, written now so the variables are isolated.

**Phase A — paperwork (host only)**
1. Record artifact hashes: shim UARTDM build (§3 hashes or rebuild),
   kernel TAIMEN/TAIMENRD, merged DTB with `stdout-path`→
   `serial@0c1b0000` verified (`tools/fdt_check.py` / merge script).
2. Decide adapter + level: FT232 3.3 V (Easton-proven practice) vs
   1.8 V-first selectable (usb-cereal). Write the decision down;
   "whichever cable was on the bench" is how F7 happens.
3. Host terminal preset: 115200 8N1, no parity, no RTS/CTS, XON/XOFF
   off, raw logging to file with unlimited buffer (Easton scrollback
   warning). Note the host OS device name (`/dev/ttyUSB0` Linux,
   `/dev/cu.*` macOS, OpenBSD uftdi node) — and that its mere
   existence proves only FTDI enumeration.

**Phase B — cable continuity (unpowered, DMM, phone absent)**
Expected readings (breakout + FTDI pigtail, plug end = phone side):

| Measurement | Expect |
|---|---|
| FTDI GND (black) → plug A1 | ≈0 Ω |
| FTDI RXD (yellow, SparkFun) → plug A8 (SBU1) | ≈0 Ω |
| FTDI TXD (orange) → plug B8 (SBU2) | ≈0 Ω |
| FTDI VCC (red) → anything | open (OL), red insulated both ends |
| A8 ↔ B8, A8/A1, B8/A1 | open (OL), no leakage |
| Passthrough leg (breakout female → phone plug): VBUS, D+, D−, CC1, CC2, GND | ≈0 Ω each |
| Passthrough SBU1/SBU2 (female → phone plug) | typically open in host cables — **fine**, FTDI taps the breakout itself; just record it |
| Any adjacent-pin shorts at clamp screws / exposed breakout pins | none; breakout taped or cased before power (Easton warning) |

Photograph wiring before taping. Paint/tape an orientation arrow:
the cable only works one way up (F6).

**Phase C — FTDI loopback self-test (host + adapter only, no phone)**
4. Jumper adapter TXD↔RXD (orange↔yellow at the breakout clamps or
   female headers), GND common. Terminal 115200n8: type → characters
   echo. Proves FTDI, driver, terminal settings, baud (F15 ruled out).
5. Remove jumper: typing now produces nothing, line idles high.
   (End-to-end plug loopback — shorting SBU1↔SBU2 at a sacrificial
   plug — is feasible on paper and additionally proves the A8/B8
   legs through the connector, but needs a sacrificial breakout;
   the clamp jumper in step 4 already covers everything except the
   last few cm of connector contacts. Do the sacrificial version
   only if Phase F fails mysteriously.)
6. Optional cross-check: second adapter or a known UART board
   (e.g. any SBC/console-header device) at 115200 through the same
   terminal profile — proves the profile against a known-good target
   if one is on the bench.

**Phase D — voltage sanity (adapter powered from host USB, unplugged from phone)**
7. DMM on adapter TXD→GND at idle (mark): record the voltage
   (expect ≈3.3 V for SparkFun 12977; ≈1.8 V if usb-cereal DIP set
   low). This number is the one you will compare against the
   phone's idle TX in Phase F step 9 before allowing the cross-connect.

**Phase E — fastboot leg (host only prep)**
8. Confirm host sees fastboot over the passthrough leg with a
   *stock* phone/session when authorized (out of scope for this
   audit). Charge-only passthrough cables fail here (F4 table).

**Phase F — known-good target first (authorized hardware session; stock Android, no OpenBSD)**
9. Phone unlocked (owner decision recorded), fastboot, connect both
   legs, `fastboot oem uart enable` → OKAY. **Before** trusting
   serial: measure SBU1 idle (phone TX) vs GND with DMM (powered
   phone, adapter TX *disconnected*) — compare with Phase D step 7;
   choose the adapter level that matches. Then connect adapter TX.
10. Boot stock Android normally. Pass criteria: readable Linux
    kernel log at 115200n8 in the terminal file. This single step
    proves, in order: cable continuity/orientation/levels, ABL uart
    enable, SBU mux routing, BLSP2 clock+pinmux+CSR coherence
    (F1/F2/F3/F8 all ruled out simultaneously). If it garbles,
    fix host baud (should be none) or levels/orientation — do not
    proceed to OpenBSD; OpenBSD cannot fix a garbling stock path.
11. `fastboot oem uart disable` after capture if returning to stock
    daily use (Easton security note). Note whether enable persists
    across reboot — record it; it decides whether the OpenBSD
    session must re-enable per boot.

**Phase G — OpenBSD first light (only after F10 passes)**
12. Boot UARTDM shim (§3 build) via `fastboot boot` (RAM only, stock
    slot untouched). Expect shim banner on wire. No banner ⇒
    F9/F10 (shim init assumptions) or F8 (enable lost across
    `fastboot boot`) — distinguish with a ramoops-printing probe
    payload, not by rewiring. Shim banner + kernel silence ⇒
    F11/F12 (DT/stdout) — capture ABL DTB. Kernel garble ⇒ F3.
    One variable per iteration, log every run to file.

## 6. Open unknowns / recommendations for lead (not implemented here)

1. **Taimen SBU/UART voltage** (§1.3) — measure at Phase F step 9;
   until then 1.8 V-first is the conservative choice for a
   switchable adapter.
2. **ABL handoff state** (GCC core/iface enable + RCG rate, CSR
   code, DMEN, CR TX_EN, IMR, gpio4/5 mux, uart-enable persistence
   across `fastboot boot`) — all **[UNKNOWN]** from shipped blobs
   (`research/taimen-dtb.md:353-355`, `c9-hw-data.md:220-224`).
   A dummy-payload probe that reads SR/CR/DMEN/CSR and the TLMM
   ctl regs for gpio4/5 and reports via ramoops settles every one
   of these in one boot; that probe is the single highest-value
   next hardware step.
3. **Shim hardening candidate (D1/D2):** mirror kernel
   `qcuartdm_init_hw` (IMR=0, DMEN=0, RESET_RX, RESET_TX,
   TX|RX_ENABLE) plus the kernel's bounded-poll-with-drop pattern
   in `uart_raw_putc`. Trade-off to decide explicitly: a bounded
   shim that drops chars boots dark-but-alive (diagnosable via
   ramoops) whereas today's shim hangs silently (undiagnosable
   without a probe). Either is defensible; the current unbounded
   behaviour should be a *choice*, not an accident.
4. **Kernel clock integration (D10):** wire
   `clock_enable(core)+clock_enable(iface)` (+ `clock_set_frequency`
   from the `msm_find_best_baud` search) into qcuartdm attach/param
   now that `qc8998gcc` exists, and update the stale comments at
   `kernel/qcuartdm.c:46-55,1171-1178`. Until then F1/F3 remain
   "trust ABL" failure modes by construction.
5. gpio4-vs-gpio5 TX/RX assignment at the SoC is unlabelled in DT
   (`c9-hw-data.md:161-162`) — irrelevant to the cable (connector
   side is empirically A8/B8 per Easton) but relevant to any future
   TLMM-only debugging; don't let the two pin namings get conflated
   in test notes.

## Appendix — sources and fingerprints

External (fetched 2026-12-20):
- Peter Easton, `android-debug-cable-howto` README (raw master):
  https://raw.githubusercontent.com/Peter-Easton/android-debug-cable-howto/master/README.md
  — wiring A1/A8/B8, red VCC off, passthrough+FTDI parts, unlock →
  `oem uart enable` → 115200-era minicom flow, directionality
  troubleshooting, SuzyQ contrast, relock danger note.
- Google, `usb-cereal` README (raw main) + `docs/cereal-sch.PDF`
  text layer (pdftotext; values R18/R20 5.1 k, R1/R2 + R7/R8 0 Ω,
  nets DBG_CC1/2, SBU1=A8/SBU2=B8):
  https://raw.githubusercontent.com/google/usb-cereal/main/README.md ,
  https://raw.githubusercontent.com/google/usb-cereal/main/docs/cereal-sch.PDF
  (repo archived 2023-01-10; DIP 1.8/3.3 V warnings quoted §1.2–1.3).
- Linux `msm_serial.c` (torvalds/master raw, fetched for line cites):
  https://raw.githubusercontent.com/torvalds/linux/master/drivers/tty/serial/msm_serial.c
- pmOS wiki Serial_debugging:Cable_schematics — fetch attempted,
  Anubis bot-wall; not relied on directly (see §0).

Repo: `boot/uart.c:29-161`, `boot/uart.h:5-26`, `boot/Makefile:11-17`,
`kernel/qcuartdm.c` (snapshot §0), `research/taimen-dtb.md`
(§2/§5/§7b/§9), `research/c9-hw-data.md` (§3/§4/§7),
`research/uartdm-attach-test.md` (§3/§5/§6 — note spin-boundedness
superseded, §0), `research/early-console.md` (§4.4),
`docs/debugging.md:71-84`, `docs/hardware.md:53-56`.

Build fingerprints (mireo, §3): `shim.elf` 41032 B sha256
`9a6a9d55ab809413ad3f12a50851a06f34f1f862c4e981beb449f9c207c9dd23`;
`shim.bin` 6656 B sha256
`938a2dc59d8963957c176d83ddc43dbac228ff83ca31ea57865dabaed833716d`;
`shim-image.bin` 6720 B sha256
`3fde6dd77054b49530ed4e6100e18a325594962041d9c725579270656a48669f`.
Audited sources: `boot/uart.c` sha256
`2f51fc6ba5107e5dc0f63f2c675f836e4cb25c65dd3841ab7fef9b8b2f9427d3`,
`kernel/qcuartdm.c` sha256
`cfc3c0a8e7f7337a6fc1120a00fbbe4f852b35e1748b19b735da250a1f25778d`.
