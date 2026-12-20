# USB CDC ACM gadget (taimen, `qcdwc3dev`)

HS-only DWC3 peripheral + CDC ACM serial console for MSM8998/taimen,
in `kernel/qcdwc3dev.c` (attached in `kernel/TAIMEN{,RD}` as
`qcdwc3dev* at fdt?`, matches `snps,dwc3`). Full byte-level research:
`research/c12-cdc-acm.md`. This page describes what the driver as
written actually serves — not just the spec template.

## Status

Polled v0, bench/prototype only. No interrupt handler is installed:
events are drained (`dwc3dev_poll_events()`, bounded) only from the
tty read/write/`t_oproc` paths and the bulk-IN completion poll.
SuperSpeed/QMP, FS/other-speed config, BOS: not served.

## Descriptors served

Device descriptor (18 B, `dwc3_dev_desc`): `bcdUSB` 0x0200,
class/subclass/protocol `EF 02 01` (IAD multi-interface triple),
EP0 MPS 64, `bcdDevice` 0x0100, one configuration, strings 1–3.

> **VID/PID warning:** `idVendor` 0x1209 / `idProduct` 0x0001 is the
> pid.codes **test PID** (reserved range 0x1209:0000–0x0FFF).
> Private testing only — MUST NOT ship on a device that is
> redistributed, sold, or manufactured; the PID is not universally
> unique. Claim a real pid.codes PID (0x2000+) before any
> redistribution. Not a USB-IF compliance claim.

Configuration (75 B HS, `dwc3_cfg_desc`, `wTotalLength` 75):
config (bus-powered `bmAttributes` 0x80, `bMaxPower` 0xFA = 500 mA)
→ IAD (first interface 0, count 2, function `02/02/01`,
string 6) → control interface 0 `02/02/01` (1 EP, string 4):
Header (`bcdCDC` 0x0120), Call Management (caps 0x00, data iface 1),
ACM (caps 0x06), Union (0 → 1), notify EP `0x81` interrupt IN
(MPS 10, interval 9 = 32 ms HS) → data interface 1 `0A/00/00`
(string 5): bulk IN `0x82`, bulk OUT `0x02`, MPS 512 each (HS).

Note the ACM caps byte 0x06 advertises line-coding + SerialState
notification (D1) and SendBreak (D2); only line coding is actually
implemented (see Limitations).

Strings (UTF-16LE, LangID 0 = en-US 0x0409): 1 `taimen OpenBSD`,
2 `taimen CDC ACM Console`, 3 `taimen0001` (fixed test placeholder
serial — never a stock Android/USB serial; treat as non-secret),
4 `CDC Abstract Control Model (ACM)`, 5 `CDC ACM Data`,
6 `CDC Serial`. No configuration string (`iConfiguration` 0).

Physical DWC3 endpoints (driver-internal, not on the wire):
0/1 = EP0 OUT/IN, 2 = bulk OUT, 3 = bulk IN, 5 = notify IN.
Validated by `tests/test_cdc_acm_desc.py`.

## EP0 request handling (`dwc3dev_ep0_setup()` / `_complete()`)

Standard requests are recognised by `bmRequestType & 0x60 == 0x00`,
CDC class by `== 0x20` with `wIndex` low byte 0 (control interface).
On reset/disconnect events the address and configured flag are
cleared and EP0 SETUP is re-armed.

| Request | Dir | Driver action |
|---|---|---|
| `GET_DESCRIPTOR` (6) device/config/string | IN | DATA_IN, `min(wLength,len)` of device (18 B), config (75 B), or string 0–6 |
| `SET_ADDRESS` (5) | OUT | Stash `wValue & 0x7f`; STATUS_IN; apply to `DCFG` after status completes |
| `SET_CONFIGURATION` (9) | OUT | STATUS_OUT. If value ≠ 0: configure bulk OUT (phys 2, MPS 512), bulk IN (phys 3, MPS 512, FIFO 1), notify (phys 5, interrupt, MPS 10, FIFO 2), set `DALEPENA`. Value 0 only clears the flag (no endpoint teardown) |
| `GET_STATUS` (0) | IN | DATA_IN, 2 zero bytes (no self-powered/remote-wakeup state) |
| `SET_LINE_CODING` (0x20, class) | OUT | Queue DATA_OUT `wLength` bytes into the 512 B EP0 bounce buffer; on completion copy the first 7 bytes to the stored coding; STATUS_IN. Stored only — no validation that `wLength == 7`, no hardware programming |
| `GET_LINE_CODING` (0x21, class) | IN | DATA_IN, 7 stored bytes (initially 115200 8N1: `00 C2 01 00 00 00 08`), truncated to `wLength` |
| `SET_CONTROL_LINE_STATE` (0x22, class) | OUT | Store `wValue` (DTR/RTS bits) in `sc_ctrl_line_state`; STATUS_OUT; no data stage |
| anything else | — | Fallback: STALL both EP0 directions if `wLength ≠ 0`; a bare STATUS_OUT ACK if `wLength == 0`. Covers `SEND_BREAK`, encapsulated commands (0x00/0x01), comm-feature (0x02–0x04), `SET_INTERFACE`, `GET_INTERFACE`, feature/configure queries, wrong-interface class requests |

There is no `SET_INTERFACE` handling: only alt-setting 0 exists on
both interfaces, and an alt-setting request falls into the fallback
above rather than reconfiguring endpoints.

## tty behaviour (device side)

`qcdwc3dev` is a `DV_TTY` cfdriver with a `cdev_tty_init` cdevsw, so
the ACM port appears as a normal tty once the matching `/dev` node
exists.

- **Open:** allocates the tty once, loads `TTYDEF_*` flags, sets
  speed `B115200` both ways, and forces `TS_CARR_ON` — carrier is
  always present, so open never blocks waiting for host DCD/DTR.
- **`t_param`:** accepts only `c_ispeed == c_ospeed == B115200`
  (anything else `EINVAL`), and resets the stored line coding to
  115200 8N1. There is no physical UART behind this port.
- **Output:** `qcdwc3devwrite()` polls events, then moves data in
  ≤512 B chunks through `dwc3dev_tx_chunk()` (rotating 4×512 B DMA
  bounce buffers, one NORMAL TRB on bulk-IN, bounded poll on the
  TRB HWO bit, `ETIMEDOUT` on expiry). `t_oproc` (`qcdwc3devstart`)
  drains ≤512 B from `t_outq` per call and wakes writers.
- **Console export:** `qcdwc3dev_console_write(sc, buf, len)` is a
  non-static, best-effort polled helper (512 B chunks via the same
  TX path; returns bytes sent, drops the rest on timeout). It is
  **not** wired to `cons(4)` — no `cn_tab` is installed; the UARTDM
  console remains the boot console. Wiring it up is future work.
- **Close/ioctl/stop:** close clears `TS_BUSY|TS_FLUSH`; ioctl
  delegates to the line discipline then `ttioctl()`; stop sets
  `TS_FLUSH` if busy.

## Host side (NixOS/Linux) — expected detection

1. Plug in a USB-C **data** cable. The host should see a 0x1209:0x0001
   composite (IAD) CDC device at High Speed.
2. Stock NixOS autoloads `cdc_acm` by modalias (verified `=m` on the
   reference host; none of the four USB modules was built-in — if in
   doubt `modprobe cdc_acm` before first plug, and re-check module
   presence on the actual bench host).
3. Expect `/dev/ttyACM0` (`lsusb -v -d 1209:0001` shows the strings
   above; `dmesg` shows `cdc_acm … ttyACM0`). A stable
   `/dev/serial/by-id/` name follows the placeholder serial.
4. Open it at 115200 8N1, e.g. `screen /dev/ttyACM0 115200` or
   `minicom -D /dev/ttyACM0 -b 115200`. The host terminal will send
   `SET_LINE_CODING` and `SET_CONTROL_LINE_STATE` (DTR): both are
   tolerated, and data flow is deliberately **not** gated on DTR,
   so kernel output queued before any terminal opens is not held.

Detection ≠ interactive shell yet: see the RX limitation below.

## Limitations — NOT implemented

- **Notifications:** the notify EP is described and configured in
  hardware, but no transfer is ever queued on it. No SerialState
  packets (open/close/break) are sent, ever. `SEND_BREAK` asserts
  nothing (it hits the generic fallback).
- **Baud programming:** `SET_LINE_CODING` is store-and-report only.
  Nothing reprograms any UART (there is none on this path; pacing
  is USB bulk). `GET_LINE_CODING` returns whatever was last stored,
  even values the device-side tty `t_param` would reject.
- **IRQ-driven RX — in fact RX at all (v0):** no interrupt is
  registered; everything is polled from tty paths. No bulk-OUT RX
  TRBs are ever armed, `dwc3dev_poll_events()` ignores non-EP0
  endpoint events, nothing feeds the tty input queue (`sc_rxbuf`
  is unused), and `qcdwc3devread()` is poll + `l_read` only. Bytes
  typed on the host are not delivered to the phone in v0.
- **Known TX bug as read:** `dwc3dev_tx_chunk()` issues TRBs through
  `sc_rings[1]`, but `attach()` never DMA-allocates `sc_rings[]`
  (only the bounce buffers, EP0/event rings) — the bulk-IN TRB ring
  pointer is still zero in the current source. Fix/verify before
  trusting host-visible output, whichever way hardware behaves.
- **Deferred:** FS/other-speed + device qualifier, SuperSpeed/BOS,
  suspend/resume/LPM, remote wakeup, endpoint teardown on
  unconfigure, `SET_INTERFACE` altsettings, `GET_STATUS` real bits.
