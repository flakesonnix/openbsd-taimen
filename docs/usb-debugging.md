# USB debugging without UART — taimen serial-free observability

How to observe boot on Pixel 2 XL (`taimen`) with only a normal USB-C
data cable (D+/D− path): no SBU1/SBU2 cereal cable, no FTDI, no
`fastboot oem uart enable`. Sources: `research/usb-c-serial.md`
(F1–F16), `research/c12-framebuffer.md` (FB0–FB2),
`kernel/qcdwc3dev.c`, `boot/shim_main.c`. UARTDM remains an optional
fallback (`kernel/qcuartdm.c`); nothing here gates on it.

## 1. Channels, in boot order

| Stage | Channel | Works when | Limits |
|---|---|---|---|
| ABL | host `fastboot` replies; splash stays on panel | ABL accepts/rejects image | no payload output; reject ≠ codec proof alone |
| Shim (pre-jump) | FB0 dots/byte-lane/bars on splash DRAM (`0x9d600000`, 36 MiB); ramoops diag record (below) | shim reached the write; DPU still scanning that buffer | eye/photo only; kernel may overwrite minutes later |
| Kernel early | FB2 `simplefb` console (after FB0 probes, §3) | probed format/stride injected as `/chosen/framebuffer` | write-only (no DDB input without USB HID); wrong `format` = blind boot |
| Kernel tty | CDC ACM via `qcdwc3dev` (§2) | DWC3 driver attached + host opened the tty | not a `consdev` yet: early `printf` does not reach it (see §2) |
| Userspace | FB1 deferred `wsdisplay` at mountroot; CDC tty getty/shell | mountroot reached | FB1 shows no kernel log; splash blanked (`RI_CLEAR`) at attach |

There is no channel for panics before `consinit()` (W0) except shim
FB0 dots + ramoops. Do not expect one.

## 2. CDC ACM console channel (`kernel/qcdwc3dev.c`)

Device side: HS-only DWC3 peripheral, polled (events drained from
tty read/write/start paths — enumeration stalls until the host side
drives traffic). VID `0x1209` PID `0x0001` (pid.codes TEST PID),
strings “taimen OpenBSD” / “taimen OpenBSD CDC ACM Console” /
serial `taimen0001`; EP0 + bulk IN/OUT + notify IN. All waits
bounded (100000 polls; TX chunk 10000×100 µs then `ETIMEDOUT`,
char/drop, never spin forever).

Attach prints:

```
qcdwc3dev0 at simplebus0: DWC3 rev xxxxxxxx: DWC3 peripheral running (polled CDC ACM)
```

Failures to grep for: `: no/undersized registers` (DT window
`< 0xcb00`), `: can't map registers`, `: can't alloc DMA buffers`,
`: core soft reset timeout`, `: DWC3 did not leave halt state`.

TTY behaviour (v0): default 115200 8N1; `qcdwc3devparam` accepts
*only* matching B115200 — any other speed returns `EINVAL` (baud is
virtual; the cable carries bytes, not a baud clock). Host needs no
115200 ritual: open the CDC tty (`/dev/ttyACM*` Linux,
`/dev/cu.*` macOS, OpenBSD `ucom`/`umodem` node), raw, and type.

Console status — read before relying on it:
`qcdwc3dev_console_write()` (`kernel/qcdwc3dev.c:983`) is a bounded
bulk-IN helper documented “for future cons(4) wiring”. It is **not**
yet registered as the kernel console. Until that wiring lands:

- kernel `printf`/panic text goes to UARTDM/FB console, not CDC;
- CDC carries tty traffic only (shell, `dmesg` redirected, getty);
- if neither UART nor FB is attached, a panic is observable only
  via ramoops/FB0, not on CDC. Plan probes accordingly.

Enumeration check (host, phone in OpenBSD):

```sh
lsusb -d 1209:0001        # or: usbconfig / dmesg on OpenBSD host
# then open the ACM node and confirm shell echo + `uname -a`
```

No enumeration ⇒ DWC3/driver/host-cable problem (§4), not a baud
problem (F3 cannot garble CDC).

## 3. Shim ramoops diag record (`boot/shim_main.c:803`)

If the ABL DTB has a `/reserved-memory` child whose name contains
`ramoops` with a `reg` (taimen does; QEMU does not → skipped), the
shim writes five 64-bit words at that PA just before
“jumping to kernel”:

| Word | Value |
|---|---|
| `dp[0]` | `0x5441494d` “TAIM” |
| `dp[1]` | `block_base` (64 MiB kernel load block) |
| `dp[2]` | `esym` |
| `dp[3]` | `kernel_dtb_pa` (scratch DTB copy in VA mode) |
| `dp[4]` | entry PA (`load_dst(entry, block_base)`) |

Facts that bound its use:

- **Warm reset only.** Survives a warm reset/power-cycle-by-reset;
  a full power-off/cold boot may clear it. **[VERIFY on device]**
- Written *late* in the shim (after ELF load + GCC UART-clock poke).
  A shim hung in the unbounded UART TX spin (F1) writes nothing —
  absent record is itself a signal (hang before this point, or ABL
  rejected the image). Present record proves shim reached the jump.
- Readback needs a next-boot reader (probe/kernel ramoops support)
  that knows the PA from DTB (historical `0xb0000000`; re-read from
  DTB, do not hardcode). The reader’s own output still needs a
  channel (FB0 dots, or dump via CDC once the kernel is up).
- Shim also prints `shim: diag record -> ramoops` on UART — invisible
  in serial-free runs; do not treat its absence on a (missing) UART
  tap as failure.

## 4. Framebuffer fallback ladder (FB0–FB2)

Splash DRAM: `splash_region@0x9d600000`, 0x2400000 (36 MiB), **no
`no-map`** — until the shim adds it, OpenBSD hands it to UVM as RAM
and any fb mapping corrupts heap (hard blocker for FB1/FB2, not
FB0). Panel is 1440×2880, DSI bpp 24 — that is the *link*, not the
DRAM format. DRAM bpp/channel-order/stride/live-offset/DPU-state
are all **[UNKNOWN]**; conforming guesses fail as in
`research/c12-framebuffer.md` §6 (stride error ⇒ progressive shear;
24-vs-32 bpp ⇒ rainbow bands; wrong offset/DPU idle ⇒ unchanged
splash; UBWC ⇒ scrambled tiles).

| Rung | What | Kernel text? | Use when |
|---|---|---|---|
| FB0a | do nothing; splash GRAM persists | no (static image) | baseline: confirms panel lit at handoff |
| FB0b | shim writes origin block + byte-lane blocks at offset 0 (row 0 is stride-independent) | no (diagnostic dots) | first probe: liveness + bpp/channel order |
| FB0c | shim horizontal lines at y∈{0,100,500,1000,2000,2879} + vertical x=720; alpha 00-vs-FF halves | no | pin stride + alpha byte; repeat at 2nd offset if invisible |
| FB1 | shim grows DTB: `/chosen/framebuffer` simplefb node (probed `format`/`width`/`height`/`stride`, `reg` 4 cells, `status="okay"`) + `no-map` on splash; `stdout-path` unchanged | userspace tty at mountroot only | validate format safely where another console exists |
| FB2 | same node + `stdout-path` → fb | full kernel incl. panic from `consinit()` | early text without UART; only after FB0c proves format |

Serial-free caveats: FB1’s “serial stays primary” safety argument
does not transfer (UART is unobserved) — FB1 alone shows late
userspace text only. FB2 is the early-text rung but wrong `format`
installs nothing *and* suppresses the UART probe ⇒ blind boot.
Order is therefore FB0b → FB0c → (FB1 if a second channel exists)
→ FB2. Shim DT-grow is the riskiest change here (malformed blob =
no boot): land behind FB0, scratch-copy only, keep a known-good
shim image for rollback. Full geometry/failure analysis:
`research/c12-framebuffer.md` §4–§7.

FB0 write discipline: physical writes from shim (MMU off), then
`clean_dcache` + `dsb` over the written range (existing shim
pattern) before any scan-out read. Photograph each pattern.

## 5. Triage: symptom → likely cause → next probe

One variable per iteration; log host commands + image SHA-256 every
run. F-numbers: `research/usb-c-serial.md` §4.

| Symptom (serial-free) | Likely cause | Next probe |
|---|---|---|
| `fastboot boot` rejected outright | locked ABL (F8-class), bad codec/header | confirm unlock state by `getvar`; try next codec P1/P2/P0 (`docs/hardware-test-plan.md`); never flash to “fix” |
| Nothing on panel, no CDC, no ramoops “TAIM” | ABL reject, or shim hung before diag write on dead UART clock (F1) / DMEN/TX_EN left wrong (F9/F10) | FB0a baseline (splash lit?); dummy probe P1/P2/P0; stock-Android UART capture would isolate ABL state (optional fallback) |
| Splash unchanged after FB0b origin block | DPU not scanning, or live frame ≠ region base (wrong offset) | repeat block at candidate offsets (`0`, `0xfd2000`, `0xbdd800`…); SSPP register dump (`SRC0_ADDR/SIZE/YSTRIDE/FORMAT`) via shim/kernel probe |
| Colourful/rainbow block, geometry smeared | bpp mismatch (F3-analogue: format, not baud) or UBWC tiling | byte-lane blocks at row 0 (§4); if tiled, stop — FB1 needs detiling (DISP2 scope) |
| Lines shear progressively with y | stride wrong (assumed ≠ true) | FB0c line displacement: `St = Sa·(assumed y / observed y)`; correct + retest |
| Ramoops “TAIM” present, nothing else | shim reached jump; kernel died pre-CDC (DT/placement/clock) | read `dp[1..4]` vs DTB/memory map; verify stdout→`serial@0c1b0000` (F11) or Easel `serial@0c16f000` split-brain (F12) with a DT-capture probe |
| Kernel up (FB2/ramoops), host sees no `1209:0001` | DWC3 clock/PHY/PHYCFG, charge-only cable (no D+/D−, F4-analogue), or polled events never driven | swap known data cable; host `lsusb`/`dmesg` during boot; grep attach failures (§2); ensure host opened tty to drive polls |
| CDC enumerates, shell dead/garbled input | host tty settings (F15), wrong node, or events starved (no read/write) | open node raw 115200 8N1 no flow control; echo test; check `qcdwc3devparam` rejects non-115200 |
| CDC shell works, kernel log never appears there | expected v0 behaviour: `console_write` not yet a consdev (§2), or stdout→wrong UART (F11/F12) | `dmesg` on CDC tty; check DT `stdout-path`; do not debug cable |
| FB2 blind boot (no text anywhere) | bad `format` string suppressed all consoles (§4) | reboot to ABL; roll back to FB1-known-good shim; re-probe format with FB0b/c |
| First tty output then stalls (UART path) | TXLEV IRQ never fires (F13) | polled fallback test; CDC unaffected — use CDC tty |
| DDB/short input lags or needs timeout (UART RX) | RX packing stale, no `FORCE_STALE` flush (F14) | slow-typed vs pasted input comparison; note, do not block TX work |

Not failures: no `qcuartdm` attach line with live console =
`status="disabled"` stdout node (correct, F11 note); FB1 splash
blink at mountroot = `RI_CLEAR` (correct); `qcdwc3devparam`
rejecting `stty 9600` = v0 design (correct).
