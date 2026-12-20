# UARTDM bring-up specification (taimen console)

Goal: reliable OpenBSD serial console on Pixel 2 XL BLSP2 UART1
(`serial@0c1b0000`, `qcom,msm-uartdm-v1.4`) via USB-C cereal cable
@115200 8N1. Evidence base: `research/c10-uartdm-audit.md`,
`research/c10-baud.md`, `research/usb-c-serial.md`,
`research/c10-early-console.md`. Nothing here is HW-validated yet.

## Path (three separate layers — do not conflate)

1. **Early console** (`consinit` hook, polled `cnputc`): output from
   `machdep.c` console init onward. Needs: DT `stdout-path` resolving
   to the UARTDM node (stock: `serial0` alias — present), driver in
   config (`qcuartdm* at fdt?`), bounded polls (landed), firmware
   clock+baud already live (ABL assumption).
2. **Attach** (`qcuartdm0 at simplebus0: console`): needs TLMM pinmux
   (`uart_console_active`: gpio4/5 `blsp_uart8_a`, drv 2mA,
   bias-disable — DTBO frag106 enables node+state) or ABL-muxed pins,
   GCC clocks enabled (branch 69 `0x29004` + AHB vote 54 — driver
   must call `clock_enable`; currently does **not**).
3. **TTY** (`/dev/qcuartdm0`, `/dev/console` via `cn_dev`): wedge
   implemented; RX needs IRQ (SPI114) + RF word unpacking verified;
   baud beyond 115200 needs real RCG programming (stage-2 GCC) —
   terminal speeds >115200 will EINVAL or misprogram until then.

## Baud facts (verified numerically, `research/c10-baud.md`)

- Firmware 115200 at handoff cannot come from plain 19.2 MHz XO
  (prescaler scan gives +30.2 % error). Possible sources producing
  exactly 115200: (3686400,÷2), (7372800,÷4), (14745600,÷8),
  (58982400,÷32) with their CSR codes — read IPR + RCG CFG/M/N/D at
  first HW contact to identify which.
- `param()` today: 115200 = keep firmware CSR (correct); 76800
  programs a wrong CSR (tolerance truncation bug, −2.34 % claimed
  ≤2 %); all other standard speeds EINVAL. Fix tolerance check to
  exact rational comparison before HW.

## Acceptance ladder (hardware, post-unlock only)

- **HW0** DTB dump: stdout-path, node status, clocks/pinctrl refs.
- **HW1** Early console: shim banner (UARTDM pokes) then kernel
  banner on cereal cable; mismatch → baud/clock/pin triage table in
  `research/usb-c-serial.md` F1–F16.
- **HW2** Attach line `qcuartdm0 at simplebus0: console`.
- **HW3** Login prompt reachable, keyboard input echoes (RX proven).
- **HW4** `stty -a` shows 115200; `stty 9600` must reject cleanly
  (not garble) until RCG programming is trusted.
- **HW5** TX burst through tty (cat large file) without hang/loss;
  TFWR semantics confirmed empirically.
- **HW6** DDB over console (`^C` in ddb) optional.

## Known risks

Unbounded-spin remnants are bounded (100k polls, drop-char); TXLEV
interrupt wait in tty start remains unbounded if IRQ never fires
with BUSY held. RX `RF & 0xff` may discard 3 of 4 bytes per word if
hardware delivers packed words — verify at HW3. Dead-clock = silent
hang indistinguishable from pinmux failure without HW0 register
reads (SR/ISR/IPR/RCG dump via shim pre-kernel probe).
