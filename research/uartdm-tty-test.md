# UARTDM tty wedge — verification strategy / test plan (Task C.9)

Status: **plan only, no code edits.** Parallel agent G3 is adding the tty
wedge to `kernel/qcuartdm.c` (today: v0 polled console only — `DV_DULL`
`kernel/qcuartdm.c:141-144`, `cn_dev = NODEV` `:150-153`, TODO at
`:361-371`). This file owns only the test plan; it assumes G3 follows that
TODO: cdevsw open/read/write/ioctl/stop/start/param modelled on OpenBSD
`qcuart.c`, a PIO interrupt handler (IMR/ISR), termios param, then
`DV_TTY` + `cn_dev` setup. Where G3 deviates, §3 flags the deviation and
the affected test expectations must be updated *before* running them.

## 0. TL;DR — why hardware tty cannot be tested in QEMU

QEMU `virt` only models a PL011 at `0x09000000`. There is no Qualcomm
MSM UARTDM device model, and no PL011 register window behaves like a
UARTDM window: the offsets the driver polls are reserved holes on PL011
(SR `0x08` reads 0, ISR/IMR `0x14` reads 0, TF/RF `0x70` is beyond the
PL011 block) and the polled TX spin never exits
(`research/uartdm-attach-test.md` §3, §4 runs A/D). A test-only MMIO stub
would only prove the driver against its own assumptions, so it is out of
scope. Verification is therefore four tiers, none of which substitutes
for another:

| tier | proves | cannot prove | gate |
|---|---|---|---|
| §1 VM build/link (lead) | wedge compiles, links, config consistent, symbols present | any register semantics, IRQ wiring, baud math | **required, first** |
| §2 QEMU negative | skip path unbroken (node absent/disabled), no eager HW touch for non-console ports | tty open/RX/TX — the wedge is never exercised | **required** |
| §3 host review | baud/termios math, IMR/ISR + softint logic vs `qcuart.c`, `cn_dev` assignment | firmware clock/pin state, real CSR encoding | **required, incl. baud gate B1** |
| §4 real hardware | everything, in order: early console → prompt → `stty`/`cat` | DMA/BAM, arbitrary bauds (stage ii), SSH/USB-Eth (later stages) | **required for C.9 done** |

Exit criteria are collected in §6. One load-bearing finding up front:
the baud maths in §3.1 — a naïve "19.2 MHz ÷ baud" divisor and Linux's
actual UARTDM CSR prescaler-code table disagree by +30 % at 115200, and
the C.9 GCC driver (`kernel/qcgcc8998.c`) caches requested rates without
programming the RCG, so G3's choice here decides whether the first HW
boot garbles. Reviewer must resolve gate B1 (§3.1) in writing before §4.

Sources: repo `kernel/qcuartdm.c` (`qcuartdm.c:NNN`); OpenBSD 8.0
`qcuart.c` (upstream, fetched for comparison, cited `qcuart.c:NNN`);
Linux `drivers/tty/serial/msm_serial.c` master (cited from the fetched
file, §3.1); `research/uartdm-attach-test.md` (QEMU A/B/C/D runs),
`research/early-console.md`, `research/taimen-dtb.md`,
`research/c8-roadmap-draft.md` WP9.3; fixtures
`tests/fixtures/taimen-qemu-boot.log`, `tests/fixtures/obsd-qemu-boot.log`.

## 1. Tier 1 (lead): build/link in the OpenBSD VM

Same flow as `tools/vm/README.md` "Building kernels" (`:124-153`), on
mireo. This is the *lead* tier: no QEMU or HW step is meaningful until
the wedge links.

```sh
# on mireo, VM running (OPENBSD_VM_KEEP_RUNNING=1), then:
ssh-key=~/taimen-c3/vm/id_vm_ed25519
scp -P 2222 -i $ssh-key kernel/qcuartdm.c kernel/TAIMEN kernel/TAIMENRD \
    patches/0001-qcuartdm-driver.patch taimen@localhost:/tmp/taimen/

~/taimen-c3/vm/build-openbsd-vm.sh --root-console \
  'cd /usr/obj/build && patch -p1 < /tmp/taimen/0001-qcuartdm-driver.patch' \
  'cp /tmp/taimen/qcuartdm.c sys/dev/fdt/qcuartdm_fdt.c' \
  'cp /tmp/taimen/TAIMEN sys/arch/arm64/conf/TAIMEN' \
  'cd sys/arch/arm64/conf && config TAIMEN' \
  'cd ../compile/TAIMEN && make -j4 obj && make -j4'
# repeat with TAIMENRD + config TAIMENRD for the ramdisk kernel (§4 uses it)
```

Pass criteria (all must hold; record exact commands + log in the C.9
commit/fixture notes):

1. `patch -p1` applies cleanly to pristine 8.0 `sys.tar.gz`
   (SHA256 `964b1aed…c2aaf`, `patches/0001-qcuartdm-driver.patch:3-5`),
   and the driver file in the tree is byte-identical to the repo copy:
   `cmp` guest `sys/dev/fdt/qcuartdm_fdt.c` vs `kernel/qcuartdm.c`
   (the VM flow overwrites with `cp`, so also verify the *patch's*
   embedded copy matches — the patch is the upstreamable artifact).
2. `config TAIMEN` and `config TAIMENRD` exit 0 with no duplicate-device
   warnings (`qcuartdm* at fdt?` exactly once per config:
   `kernel/TAIMEN:122`, `kernel/TAIMENRD:139`); `make obj && make`
   completes with no undefined symbols. Known loud failure, by design:
   machdep `qcuartdm_init_cons()` call without the device configured is
   a **link error** (`research/early-console.md` §3) — if seen, the
   config/files.fdt hunks diverged, not a runtime bug.
3. Symbols present in the built kernel (`nm`/`objdump -t` on the guest
   `obj/bsd`): `qcuartdm_init_cons`, `qcuartdmcnattach`,
   `qcuartdm_cd`, the cdevsw entry (`qcuartdmdev` or G3's name), the
   interrupt handler and softintr callback, `qcuartdmopen` /
   `qcuartdmstart` / `qcuartdmparam` (names per G3). Absence of the
   handler symbol = wedge not linked, stop here.
4. TAIMENRD size gate: `rdsetroot -s` capacity check passes before
   grafting `mr.fs` (`tools/vm/README.md:168-175`, capacity 12582912
   for `MINIROOTSIZE=24576`); copy the finished kernel out of the VM
   and record size + SHA256. Never strip before verifying.
5. Optional pre-VM sanity (host, 1 min): `gcc -fsyntax-only` against
   real 8.0 headers as recorded in `patches/0001-qcuartdm-driver.patch:14-17`.
   Catches typos only; the VM build above is the real gate.

## 2. Tier 2: QEMU negative tests

All on mireo QEMU `virt` (cortex-a57) via `tools/qemu_harness.sh`, DTBs
generated under `/tmp` only, never the repo (method of
`research/uartdm-attach-test.md` §4). Timeout discipline: full-boot
variants `QEMU_HARNESS_TIMEOUT=60` (rc=124 at the `root device:` /
installer prompt is expected, not a failure); hang variants are
deliberately excluded from the suite (§2.3). Assertions key on counts
and suffixes, never unit numbers (`uartdm-attach-test.md` §7.5).

### 2.1 N1 — node absent = C.7 baseline clean skip (PASS test)

Stock QEMU virt DTB (stdout = PL011, no UARTDM node), new TAIMEN and/or
TAIMENRD kernel from §1. This re-proves the C.7 result with the wedge
linked: match and attach are never called, and — the new-teeth part —
G3's cdevsw/softint registration must be side-effect-free at link/init
time (no register writes, no IRQ established without a node).

```sh
ssh mireo 'cd ~/taimen-c3/repo && QEMU_HARNESS_TIMEOUT=60 \
  bash tools/qemu_harness.sh boot/shim.elf <virt2-style.dtb> \
  ~/taimen-c3/bsd.taimen <log>'   # or tests/run_taimenrd_boot.sh for TAIMENRD
```

Expected (verbatim from `tests/fixtures/taimen-qemu-boot.log:74-75,82`,
modulo kernel version/date/mem lines and shim totalsize):

```
pluart0 at mainbus0: rev 1, 16 byte fifo
pluart0: console
root device:
```

PASS iff: **zero** `qcuartdm` lines in the log, both PL011 lines above,
boot reaches `root device:` (TAIMEN) / `root on rd0a` + installer
welcome (TAIMENRD, `tests/run_taimenrd_boot.sh:28-35`). Any `qcuartdm`
line, panic, or missing PL011 console line = FAIL (wedge broke skip).

### 2.2 N2 — node disabled (non-stdout) = invisible skip (PASS test)

Run C pattern (`uartdm-attach-test.md` §4): add root node
`uartdm@9000000 { compatible="qcom,msm-uartdm-v1.4"; reg=<0x9000000 0x1000>;
status="disabled"; }`, stdout unchanged (PL011). Purpose with the
wedge: disabled must mean the tty unit is never created — attach-time
IRQ/softint setup must be skipped too, not just the `printf`.

Expected: kernel log **byte-identical to N1** except the shim
`FDT totalsize` line; zero `qcuartdm` lines; **no**
`"uartdm@9000000" at mainbus0 not configured` line either (mainbus
prints QUIET for disabled nodes, `uartdm-attach-test.md` §2). PASS iff
all three hold. Note the asymmetry that must **not** be "tested" here:
`status="disabled"` on the *stdout* node is not a safe negative control
— `fdt_find_cons` ignores status and still claims it
(`uartdm-attach-test.md` §2, F5). Never build that variant as a pass test.

### 2.3 X1 — UARTDM-on-PL011-window / stdout=UARTDM (EXCLUDED, not a pass test)

Runs A/D of `uartdm-attach-test.md` §4: stdout node UARTDM-compatible
over PL011 memory (`0x9000000`) or over the unmapped taimen PA
(`0xc1b0000`). Expected outcome is a **hang**, not a boot: slot-9
`qcuartdm_init_cons` steals `cn_tab`, first post-consinit `cnputc`
spins forever in loop 1 (`qcuartdm.c:193`) because SR/ISR read 0 on a
PL011 window (§3 table there). Log signature (782 B shim-only):

```
shim: jumping to kernel
(no Copyright, no qcuartdm line, ever)
```

**Do not include X1 in any regression/pass suite.** It proves nothing
about the tty wedge (the wedge is never reached), and its only correct
use is a dedicated, short (~15 s), explicitly-labelled EXPECTED-HANG
run asserting the three absences above (`uartdm-attach-test.md` §7.3) —
and even then only if G3 changed the cnputc spin behaviour, to record
the new outcome. QEMU has no UARTDM model and no PL011-compatible
register window for it, so there is no variant of this setup that can
pass. Same exclusion: never construct a multi-compatible node
(`arm,pl011` + `qcom,msm-uartdm-v1.4`) — deterministic steal-then-hang
(F3, `uartdm-attach-test.md` §6).

### 2.4 N3 — attach-only, enabled non-stdout node (CONDITIONAL)

Run B pattern (`uartdm-attach-test.md` §4): enabled UARTDM node added,
stdout stays PL011. Pre-wedge this was safe because non-console attach
touched no registers (`qcuartdm.c` attach `:298-372` maps only). With
the wedge this invariant is G3's to preserve-or-lose:

- **Run N3 only after §3 review confirms** attach performs no register
  writes and no IMR enable for a non-console unit before first open
  (param/start are open-time, per `qcuart.c` pattern). If attach writes
  CSR/MR1/MR2 unconditionally, those writes land on the PL011 window
  (MR1 `0x00` = PL011 DR — would emit a garbage byte on the console):
  demote N3 to not-run, record why.
- Also pre-decide with §3: if G3 requires an IRQ at attach, the
  synthetic N3 node has no `interrupts` prop (runs A–D nodes had none),
  so attach may legitimately fail with G3's new error line. Whatever
  string G3 chose is the expected line; pin it in the test before running.
- If run, PASS iff boot completes, `pluart0: console` intact, exactly
  one attach line with **no** `: console` suffix (pre-wedge verbatim:
  `qcuartdm0 at mainbus0`), and no stray garbage bytes before
  `Copyright`. N3 never counts as tty evidence either way.

## 3. Tier 3: host unit review checklist (against G3's diff)

Reviewer recomputes, does not eyeball. Items are pass/fail gates; HW
time (§4) is spent only after all of §3.1–§3.3 pass.

### 3.1 R-BAUD — termios param math, 19.2 MHz → 115200 (gate B1, load-bearing)

Context the reviewer must hold G3 to: today the driver never programs
baud (firmware assumed, `qcuartdm.c:37-45`); `qcgcc8998` returns the XO
rate 19.2 MHz by default (`kernel/qcgcc8998.c:125,264-266,293`) and its
`set_frequency` only *caches* a rate from the Linux table — it programs
no RCG (`:84-90,308-320`). So in C.9 stage (i)
(`research/c8-roadmap-draft.md` WP9.3) there is exactly one honest
design: **preserve the firmware CSR/MR1/MR2 at 115200n8 and reject
everything else**. Blocking checks:

- [ ] **B1a — encoding stated.** G3 writes down which CSR model he
  implements and cites the source. The two candidates disagree:
  1. *Plain divisor* (write `round(clock/baud)` to CSR `0x08`, the
     offset aliased with SR read): at 19.2 MHz, 115200 →
     `19200000/115200 = 166.67 → 167`, effective 114970.1, error
     −0.20 %. Full row (recomputed): 9600→2000 exact,
     19200→1000 exact, 38400→500 exact, 57600→333 (+0.10 %),
     **115200→167 (−0.20 %)**, 230400→83 (+0.40 %), 460800→42 (−0.79 %),
     921600→21 (−0.79 %) — arithmetically all within ±2 %.
  2. *Linux prescaler-code table* (`msm_find_best_baud` /
     `msm_set_baud_rate` in `msm_serial.c`): CSR holds a **code**, not a
     divisor — table (divisor→code): 1→`0xff`, 2→`0xee`, 3→`0xdd`,
     4→`0xcc`, 6→`0xbb`, 8→`0xaa`, 12→`0x99`, 16→`0x88`, 24→`0x77`,
     32→`0x66`, 48→`0x55`, 96→`0x44`, 192→`0x33`, 384→`0x22`,
     768→`0x11`, 1536→`0x00`; effective baud =
     `clock / divisor / 16`, with the *clock rounded* to fit
     (`clk_round_rate(16·baud)`). At a **fixed** 19.2 MHz this table
     cannot make 115200: best is divisor 8/code `0xaa` → 150000 baud,
     **+30.21 % error** (same +30.21 % for 9600/19200/38400/57600/
     230400/921600; 460800→400000, −13.19 %). Exact hits need a
     different source clock, e.g. 14.7456 MHz with divisor 8/code
     `0xaa` → 115200 exact (and 9600→96/`0x44`, 57600→16/`0x88`,
     460800→2/`0xee` all exact), or 29.4912 MHz with divisor 16/`0x88`.
  Δ between models is decisive on HW: wrong model = garbled console
  from the first `param()` at open. Reviewer must get G3's model **and**
  his clock source (below) pinned before §4; "we'll see on hardware"
  fails this gate if the chosen code breaks the firmware baud.
- [ ] **B1b — clock source honest.** If param() divides by a rate from
  `clock_get_frequency()`: which DT clock name/cell, what value on
  taimen merged DT (verify against the `serial@0c1b0000` node; note the
  upstream-dtsi UART1/UART2 cell-id quirk flagged in
  `c8-roadmap-draft.md` WP9.1), and fallback when it returns 0. If he
  calls `clock_set_frequency(14745600)` trusting `qcgcc8998` to apply
  it: **fail** — v0 GCC only caches (`qcgcc8998.c:308-320`), HW stays
  at the firmware rate and a code computed for 14.7456 MHz garbles at
  19.2 MHz. Division-by-zero / divisor-0 on a 0 return = fail.
- [ ] **B1c — stage-(i) behaviour at 115200n8.** First `param()` comes
  from open with `t_ospeed = sc_conspeed ?: B115200` (`qcuart.c`
  open pattern, `qcuart.c` qcuartopen). For `ospeed==B115200 &&
  CS8 && no parity && 1 stop bit` param must be a **no-op on
  CSR/MR1/MR2** (or read-modify-write preserving firmware values).
  Any unconditional CSR write at open is a HW-garble risk unless B1a/B1b
  fully justify the value — reviewer recomputes the written constant
  for 115200 at the stated clock and initials it here: `CSR(115200) = ___`.
- [ ] **B1d — rejection of unsupported.** Other speeds, `ispeed !=
  ospeed`, CS5/CS6/CS7, parity/stop-bit changes G3 does not implement:
  return `EINVAL` (mirror `qcuart_param`: `ospeed < 0`, ispeed mismatch,
  CS5–CS7 all `EINVAL`), leaving HW untouched. §4 HW6 assumes this
  branch; if G3 implements more, HW6's expectation changes accordingly.
- [ ] **B1e — format registers if written.** MR2 (`0x04`) fields per
  Linux: bits-per-char mask `0x30` (8→`0x3<<4`), parity mask `0x3`
  (none→0), stop mask `0xC` (one→`0x1<<2`, two→`0x3<<2`) — RMW, mask
  only those fields. MR1 (`0x00`): CRTSCTS → CTS_CTL bit6 + RX_RDY_CTL
  bit7 in Linux `msm_set_termios`; console default must leave flow
  control **off**. IPR (`0x18`) stale-timeout and TFWR (`0x1c`, Linux
  writes 10) / RFWR (`0x20`, Linux: `fifosize*3/4` = 48 at fifosize 64):
  reviewer recomputes entries for G3's divisor/stale choice from the
  Linux `rxstale` column (31,16,8,6,6,6,6,1,1,1,1,1…) and checks the
  units (bytes vs words — Linux DM RX path multiplies RFWR by 4). If
  G3 omits RXSTALE entirely, single typed characters can sit in the RX
  FIFO until a watermark fills: flag it, HW3 adjudicates.
- [ ] **B1f — TS_BUSY drain.** Param while transmitting must wait like
  `qcuart_param` (`ttysleep` on `t_outq` while `TS_BUSY`, with a
  `sc_halt`-style guard so `start` doesn't re-enter), else termios
  changes mid-char corrupt TF/NCF_TX sequencing.

### 3.2 R-IRQ — IMR/ISR handler + softint logic vs `qcuart.c`

Reference shapes: OpenBSD `qcuart_intr` (read status, write CLEAR =
status, mask with EN, dispatch TX/RX, return `m_stat ? 1 : 0`),
`qcuart_rx_intr` (drain FIFO into double buffer, schedule softint),
`qcuart_softintr` (spltty, swap buffers, `db_rint` DDB check when
`tp->t_dev == cn_tab->cn_dev`, then `l_rint` per char);
Linux `msm_uart_irq` (read MISR `0x10`, write IMR=0, dispatch
RXLEV|RXSTALE / TXLEV / DELTA_CTS, restore IMR). UARTDM specifics:
IMR is write-only mask and ISR read-only status at the **same** offset
`0x14` (`qcuartdm.c:100-101`); there is no write-to-clear — status
clears by draining the FIFO and CR commands (RESET_STALE_INT etc.).

- [ ] Handler reads ISR (or MISR `0x10`) first, returns 0 on no bits
  (spurious), masks **IMR=0 on entry** and restores the saved `sc_imr`
  on exit (level-triggered line: without masking, re-entry storm).
  Restoring a recomputed mask instead of the saved one = fail.
- [ ] RX: loop `while (SR & RX_READY) read RF (0x70)`, check
  `SR_OVERRUN` (bit4 → `CR_CMD_RESET_ERR`) and break/frame bits
  (bit6/bit5) **before** consuming the char, feed chars via the
  softintr buffer only — hard handler must not call `l_rint` directly
  (mirror `qcuart_rx_intr`→`qcuart_softintr`). Word reads: one RF read
  returns up to 4 chars little-endian in DM mode; reviewer verifies
  G3's byte extraction order, since a reversed pack shows as garbage
  typed input at HW3 while single chars still "work".
- [ ] TX: on TXLEV/ISR_TX_READY, run start logic; when `t_outq` empties,
  **clear IMR_TXLEV** (else permanent interrupt storm at idle — visible
  as a hung/slow console), re-set it in `start`. `start` guards:
  `TS_BUSY | TS_TIMEOUT | TS_TTSTOP` and halt count, `spltty()`,
  `ttwakeupwr`, one TF batch per `NCF_TX` latch (reuse
  `qcuartdm_reset_dm_count` semantics, `qcuartdm.c:191-201`) — TF is
  `0x70`, chars are low byte(s) of a 32-bit write.
- [ ] Softint does the DDB escape check (`tp->t_dev == cn_tab->cn_dev`
  → `db_rint`) exactly as `qcuart_softintr`, buffer swap under
  `spltty()`, drop/flag on buffer-full (`sc_floods` equivalent) rather
  than overrun.
- [ ] `cnpollc` is no longer a no-op (`qcuartdm.c:234-238` today):
  entering DDB/panic polling must write IMR=0, leaving must restore —
  otherwise the tty IRQ steals chars from polled `cngetc`
  (`qcuartdm.c:220-232`). Same for polled `cnputc`: save IMR, write 0,
  restore (Linux `msm_poll_put_char` does exactly this), so panic
  prints can't interleave with tty TX and corrupt NCF_TX counts.
- [ ] IRQ source from DT (`fa_intr`), established at `IPL_TTY` via
  `fdt_intr_establish`; today attach reads no IRQ at all
  (`qcuartdm.c:313-329`). Taimen UART nodes carry exactly one IRQ
  (3 cells, `research/taimen-dtb.md:133`; upstream `blsp2_uart1` =
  SPI 114 level-high — verify in merged DT, never hardcode). Failure
  to establish: error line + device left unopened-safe (mirror
  `qcuart_attach_common` softint failure print), never panic.
- [ ] `activate`: suspend writes IMR=0 (existing `:384-386`); resume
  re-runs `qcuartdm_init_hw` **and** re-applies param/IMR if the tty is
  open (mirror `qcuart_activate` resume), for *every* unit with a tty,
  not only `sc_conspeed != 0` (existing gate `:380-381`).

### 3.3 R-CNDEV — console wiring, cdevsw, softc

- [ ] `cn_dev` assignment follows `qcuart_attach_common`
  (`qcuart.c:97-106`): only when `console` (`fa_node == stdout_node`),
  loop `maj = 0..nchrdev` for `cdevsw[maj].d_open == qcuartdmopen`,
  then `cn_tab->cn_dev = makedev(maj, sc->sc_dev.dv_unit)`. Guards:
  `cn_tab != NULL` (attach-fallback path when the machdep hook never
  ran — dereferencing NULL here is the known crash shape,
  `early-console.md` §4.4 mode 2), `maj != nchrdev` (no bogus makedev),
  and the **same** `consdev` object is patched — never a second
  `consdev`, never replacing `cn_tab` (double-registration rules,
  `early-console.md` §4.1). The once-flag `qcuartdmconsattached`
  (`qcuartdm.c:148,243-253`) must still prevent a second map/init_hw.
- [ ] Exactly one `: console` on the line: existing attach prints
  `printf(": console")` (`qcuartdm.c:345`) then `printf("\n")` (`:359`).
  If G3's common-attach helper also prints `: console`/`"\n"`, one of
  them goes — expected line stays `qcuartdm0 at simplebus0: console`
  (§5). Duplicate or split lines = fail here, cheaper than on HW.
- [ ] `DV_DULL → DV_TTY` in `qcuartdm_cd` (`qcuartdm.c:141-144`
  comment already anticipates this), cdevsw via `cdev_decl` +
  `cdev_tty_init` pattern, softc gains `sc_tty`, RX double buffers,
  `sc_halt`/flood counter as needed; `*_sc(dev)` by `DEVUNIT` with
  `cd_ndevs` bounds check (mirror `qcuart_sc`), DEVCUA handling in
  open (mirror `qcuartopen`) so `/dev/tty*` vs cua open semantics
  don't deadlock getty vs dial-out.
- [ ] Non-console units: tty created but IMR stays 0 until open;
  attach does not call `qcuartdm_init_hw` for them (preserves the
  N3/QEMU invariant, §2.4, and keeps the Easel port at `0xc16f000`
  harmless). Window check: any new register ≥ `QCUARTDM_SPACE`
  (`0x74`, `:110`) forces the constant up first (all Linux PIO regs
  ≤ `0x70`/RF, `0x50` RXFS — verify G3's list).
- [ ] Open path: `ttychar`s + `TTYDEF_*` defaults, `t_ispeed/t_ospeed =
  sc_conspeed ?: B115200` (mirror `qcuartopen`), `TS_CARR_ON` set (no
  carrier detect — cereal cable), param called before RX interrupts
  enabled. Close: IMR=0 unless `TS_WOPEN`, clear
  `TS_BUSY|TS_FLUSH`, `sc_cua = 0` (mirror `qcuartclose`).

## 4. Tier 4: real-hardware acceptance (ordered)

Preconditions (all verified in the captured log, not assumed):
owner unlock consent given (unlock wipes userdata, `docs/bringup-
roadmap.md:3-4` safety gate); iteration **only** via `fastboot boot`
(RAM, never flash; stock slot fallback intact,
`docs/hardware-test-plan.md:43-49`); host terminal on the cereal cable
at **115200 8N1, no flow control**, logging to a timestamped file from
power-on. Payload: TAIMENRD kernel from §1 (installer shell gives a
prompt without UFS/rootfs stages). Record kernel + boot.img SHA256 in
the log header.

### HW0 — DTB/stdout precheck (stop here if wrong)

Before first boot, confirm the shim-passed DTB resolves stdout to
`/soc/serial@0c1b0000` specifically (path + `qcom,msm-uartdm-v1.4` +
merged status `ok` via DTBO frag 106), not merely "a UARTDM node"
(`uartdm-attach-test.md` §7.6, F4; `early-console.md` §4.4 checklist).
If the console node is `disabled`: early polled output will still work
but attach is skipped — **no `qcuartdm` line and no tty**, expected
behaviour, not a G3 failure (§5.3). Fix the DT expectation first.

### HW1 — early console first (polled path regression)

`fastboot boot` the TAIMENRD image. Pass = complete, ungarbled serial
log from `shim: jumping to kernel` through the installer prompt,
including exactly the lines in §5.2, with **no garble at attach**
(attach/open-time param is where a wrong B1 model corrupts output:
look for a frozen partial line or suddenly-garbled text right after
the `qcuartdm…: console` line, F2-shape `uartdm-attach-test.md` §6)
and no duplicated `: console`. This step alone re-validates the v0
polled console (`cnputc` IMR-masking per §3.2 included — panic-free
boot must survive the tty now owning IMR).

### HW2 — prompt interaction (first tty RX)

At `(I)nstall, (U)pgrade, (A)utoinstall or (S)hell?` send `S`, get the
`#` shell prompt, run `uname -a`. Pass = typed line executes and
prints output naming the OpenBSD arm64 TAIMENRD kernel. This is the
first proof the RX IRQ→softint→line-disc path works (polled `cngetc`
alone cannot service the installer's console reads at this point).

### HW3 — echo + erase

`echo hello-tty` → echoed once, output `hello-tty` once. Then type
`echx`, backspace, `o hello-tty`, Enter → same output (erase handled
by the line discipline, not raw byte pass-through). Fail shapes:
no echo = RX dead or RXSTALE-sitting (§3.1 B1e); garbage/reversed
chars = RF word-pack order (§3.2); double output beyond echo = TX
replay. Interrupt check: start `cat`, send Ctrl-C → back at `#`.

### HW4 — `stty` inspection

```
stty -a
tty
ls -l /dev/console
```

Pass = `stty -a` reports `speed 115200 baud` with `cs8`, `icanon`,
`echo` (record the **full** output verbatim — first HW run establishes
the golden file for later diffs; flag spellings are not asserted
beyond speed/cs8/icanon/echo here), `tty` names the console device,
and `/dev/console`'s major matches the major §3.3 verified for
`cn_dev`. Fail = speed shows 9600 (open defaulted instead of
`sc_conspeed`) or `stty` itself errors `ENOTTY`/`ENXIO` (wedge or
`cn_dev` wiring broken — polled output in HW1 can still look fine).

### HW5 — `cat` typed-input loopback-ish check + console write

There is no loopback plug on a cereal cable (TX/RX both go to the host
terminal), so loopback is emulated through the tty itself:

```
cat
tty-c9-test-123
^D
echo hw-test > /dev/console
```

Pass = the typed line appears twice (once echoed by the tty, once
printed by `cat`); Ctrl-D on its own line ends `cat` cleanly back to
`#`; the redirect prints `hw-test` on the wire (tty TX path on a
fresh open, independent of the shell's stdout). Optional stronger
variant: `stty -echo` then `cat` — line printed exactly once (by
`cat` only), then `stty echo` to restore. Any hardware loopback plug
test is **not** required and must not be invented post-hoc.

### HW6 — unsupported termios rejection (branch per §3.1 B1d)

Expected C.9 stage-(i) behaviour — **reject, don't garble**:

```
stty 9600        # or: stty speed 9600
stty -a          # must still show speed 115200 baud, prompt responsive
```

Pass = `stty` reports an error (record exact text), the port stays at
115200 (host terminal untouched, no garble, next command executes),
`stty -a` unchanged. If G3 instead implemented the full Linux table
(B1a model 2 with a real clock), this step changes: switch the host
terminal to the new speed *before* the command takes effect needs a
scripted two-terminal procedure and a recovery plan (reset/reboot
returns ABL firmware baud 115200) — that variant is **not** the C.9
expectation; flag it in review, don't improvise it here. Same branch
for `stty cs7` if G3 chose to support it via MR2.

### HW7 — output burst (optional, cheap)

`seq 1 100` completes with no dropped, duplicated, or truncated lines
(TX IRQ pacing + NCF_TX batching under load). Skip if HW1–HW6 already
burned the session; never let HW7 be the only TX evidence.

### HW8 — SSH over USB Ethernet (LATER, explicitly deferred)

Not a C.9 criterion and not attempted now: it needs the DWC3/xHCI +
rootfs stages (`docs/bringup-roadmap.md` M4/M5). When that stage
lands, the recorded procedure is: `ifconfig` shows the USB-Ethernet
interface up with an address, `ssh <user>@<addr>` from the host logs
in while the serial console stays idle — proving a console-independent
login path. Until then, mark HW8 **SKIP (stage-gated)**, and do not
let a C.9 "done" claim imply network login works.

## 5. Expected dmesg lines (exact strings to grep)

Unit numbers are **not** stable (merges/DT order);
`qcuartdm0` below is the likely console unit, assertions key on the
`: console` suffix and line *counts* (`uartdm-attach-test.md` §5, §7.5).
`…` = HW-dependent lines (mem sizes, dates, build number `#N`) that
are pattern-matched, not exact.

### 5.1 QEMU (N1/N2 pass, N3 conditional)

N1/N2 (identical; N2 differs only in shim `FDT totalsize`):

```
pluart0 at mainbus0: rev 1, 16 byte fifo
pluart0: console
```

plus zero lines matching `qcuartdm`, and boot completion
`root device:` (TAIMEN) or `root on rd0a swap on rd0b` + installer
welcome (TAIMENRD). N3 if run (§2.4 conditions): additionally exactly

```
qcuartdm0 at mainbus0
```

(no colon — non-console, `pluart0: console` still present above it).

### 5.2 Real taimen, merged DTB (HW success)

In wire order, shim UARTDM output first, then kernel from consinit:

```
shim: jumping to kernel
Copyright (c) 1995-2026 OpenBSD. All rights reserved.  https://www.OpenBSD.org
OpenBSD 8.0 (TAIMEN) #N: ...
qcuartdm0 at simplebus0: console
qcuartdm1 at simplebus0
root on rd0a swap on rd0b
Welcome to the OpenBSD/arm64 8.0 installation program.
(I)nstall, (U)pgrade, (A)utoinstall or (S)hell?
```

Notes: version line per fixture shape
(`tests/fixtures/taimen-qemu-boot.log:18`); `TAIMENRD` payload prints
`(TAIMENRD)`-style name per `tests/run_taimenrd_boot.sh:157-160`
pattern `OpenBSD 8.0 (TAIMEN…`; second line is the Easel
`serial@0c16f000` unit, bare (no colon), order may swap with the
console unit (`uartdm-attach-test.md` §5). `root on rd0a swap on rd0b`
per `kernel/TAIMENRD:89` config; plain TAIMEN stops at `root device:`.

### 5.3 Divergent-but-correct cases (do not misjudge as failures)

- Console live, **no `qcuartdm` line at all**: stdout node `disabled`
  (DTBO frag 106 not applied) — early console claimed, attach skipped
  (`uartdm-attach-test.md` §5). HW1 passes, but there is no tty unit:
  HW2+ cannot pass; treat as DT problem (HW0), not a wedge verdict.
- Attach failure lines (existing exact strings, boot continues):
  `qcuartdm0 at simplebus0: no registers`,
  `qcuartdm0 at simplebus0: register window too small`,
  `qcuartdm0 at simplebus0: can't map registers`
  (`qcuartdm.c:305,309,316`). Any G3-added error line (IRQ/softint
  failure) must be pinned verbatim in §3 review before §4 greps for it.

## 6. Failure triage + C.9 exit criteria

| symptom | most likely cause | next step |
|---|---|---|
| shim lines, then silence, no Copyright | X1 shape: console stolen over wrong window, or dead firmware clock (F1/F2) | HW0 DTB/stdout recheck; do not debug as crash — no panic path exists through a broken `cnputc` |
| boot fine to attach line, then garble/frozen partial line | B1 baud model wrote wrong CSR at open/param | §3.1 B1a/B1b redo; HW cannot pass until model fixed |
| banner + attach fine, no `qcuartdm2`… / no line at all | node disabled (DTBO), §5.3 | HW0 again — DT, not driver |
| installer prompt, typing does nothing | RX IRQ/softint dead, or RXSTALE sitting (B1e) | §3.2 RX path re-review; check IMR restored on intr exit |
| typed chars garbage/reversed | RF word byte order (§3.2) | fix unpack; HW3 re-run |
| prompt works, output bursts corrupt | TXLEV storm/missing clear, NCF_TX interleaving with `cnputc` | §3.2 TX + poll-masking checks |
| `stty -a` shows 9600 or errors | open lost `sc_conspeed` default, or `cn_dev`/wedge wiring (§3.3) | fix open/`makedev` guards |
| `stty 9600` garbles instead of rejecting | B1d violated (unconditional param write) | reject-path fix; do not accept as "feature" without B1a/B1b |

**C.9 tty done iff:** §1 build PASS (TAIMEN + TAIMENRD, symbols,
`cmp` patch-vs-repo) **and** §2 N1+N2 PASS (N3 recorded as run-pass or
waived-by-review with reason; X1 never in suite) **and** §3 review all
gates pass with `CSR(115200)` initialled **and** §4 HW1–HW6 PASS on
the captured log (HW7 optional, HW8 SKIP stage-gated). Explicit
non-claims at C.9 done: DMA/BAM untested, non-console (BT/Easel) tty
unvalidated beyond attach, arbitrary bauds unclaimed in stage (i),
SSH/USB-Eth untouched.

## Appendix — reproduction commands

```sh
# VM build (§1): tools/vm/README.md:147-153 flow, TAIMEN then TAIMENRD.

# QEMU N1 (§2.1): stock virt DTB through harness, 60 s:
ssh mireo 'cd ~/taimen-c3/repo && QEMU_HARNESS_TIMEOUT=60 \
  bash tools/qemu_harness.sh boot/shim.elf <dtb> ~/taimen-c3/bsd.taimen <log>'
grep -c qcuartdm <log>    # expect 0; also grep 'pluart0: console'

# QEMU N2 (§2.2): run C DTB recipe in uartdm-attach-test.md §4
# (add uartdm@9000000 status="disabled", stdout=PL011), same command;
# diff kernel portion vs N1 log: only shim totalsize may differ.

# QEMU TAIMENRD (§2.1 variant): tests/run_taimenrd_boot.sh (EL1),
# tests/el2_taimenrd_run.sh (EL2) — payload-kind banner must say
# TAIMENRD, stock fallback PASS does not count (run_taimenrd_boot.sh:11-14).

# HW (§4): fastboot boot only (never flash), cereal @115200n8,
# full-session capture from power-on; greps per §5.
```
