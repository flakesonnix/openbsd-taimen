# Hardware test plan — first taimen experiments (NOT yet authorized)

> **SAFETY GATE — read first, applies to every step below:**
> **No step here is authorized yet.** Explicit owner decision to unlock
> (userdata wipe) is required before any device contact beyond the
> read-only preconditions. Until then this is a paper plan only.
> **Never flash** any partition, never `flash`/`erase`/`set_active`,
> never `unlock_critical`, never relock with custom images. Keep the
> stock slot (`_b` at last report) bootable as fallback. Iteration only
> via `fastboot boot` (RAM, non-persistent). Build host: mireo/P53;
> debug channel = CDC ACM first, over an ordinary USB-C data cable
> (C.12 DWC3 gadget, `kernel/qcdwc3dev.c`); cereal/UARTDM (@115200n8,
> no flow control, BLSP2 UART1 `0xc1b0000`) is optional fallback only,
> + ramoops record as backup channel. No cereal/USB-C debug cable,
> UART adapter, or SBU1/SBU2 wiring is a prerequisite. (Bare shim probe
> stubs have no gadget stack and still emit UARTDM/ramoops — see the
> probe sequence below.)
> If anything goes wrong (unbootable slot, fastboot rejection, ABL
> dead): **stop and follow `research/recovery-plan.md`** (§4 decision
> tree; §5 ABL-alive restore; §8 EDL = stop/unknown). Every
> device-changing step there needs its own owner authorization —
> do not improvise recovery steps from this plan.

## Preconditions to verify on device (read-only first)

1. Android-side state re-check (`getprop` fingerprint/locked/green/slot) —
   note unresolved LineageOS-vs-stock discrepancy (`device/hardware-report.md`).
2. OEM-unlock toggle availability (Verizon units can never unlock).
3. Backup or sacrificial-device decision (unlock wipes userdata).

## Artifacts (final names; verify hashes before any boot)

On build host mireo (`~/taimen-c3/`):

- `bsd.rd.taimen` — **promoted** TAIMENRD ramdisk kernel, 15,854,272 B,
  SHA256 `d7e82520d8a7f4c455e80d88cffad185a06ee0edbc5c1787d0569e745fcdc072`
  (`docs/boot-shim.md` §C.8). Predecessor kept aside as
  `bsd.rd.taimen.old-01bd514d` — do not boot the `.old` artifact.
- `bsd.rd` — stock-derived ramdisk payload (shim baseline, § below).
- `probes/` — dummy-probe boot images from `tools/make_probes.py`
  (repo-verified tool): `probe_p0_raw.img`, `probe_p1_gzip.img`,
  `probe_p2_lz4.img`, plus `manifest.txt` (per-image SHA256/tags/sizes).

Pre-flight (host-only, mandatory): `sha256sum` every artifact against
`probes/manifest.txt` / the hash above. If `~/taimen-c3/probes/` or its
manifest is absent on mireo, build it first
(`tools/make_probes.py --stub <shim-stub> --dtb <donor-dtb> --outdir ~/taimen-c3/probes`);
never `fastboot boot` an unverified image. Repo references used below
(`tools/mkbootimg_v0.py`, `tools/make_probes.py`, `kernel/qcuartdm.c`,
`kernel/qcdwc3dev.c`, `kernel/qc8998gcc.c`, `kernel/qc8998tlmm.c`,
`kernel/TAIMEN{,RD}`,
`research/uartdm-attach-test.md`, `research/recovery-plan.md`,
`research/c9-hw-data.md`, `research/uartdm-tty-test.md`) were checked
present in this checkout on 2026-12-20.

## Probe sequence (dummy payloads, vary ONE thing each)

Common: stock v0 header cloned (`tools/mkbootimg_v0.py`, page 4096,
base-relative addrs), Image-header shim stub printing tag + `x0..x3`,
CurrentEL, SCTLR, own PC, DTB magic/totalsize, `/chosen` cmdline +
initrd bounds to UARTDM (fallback) + ramoops `0xb0000000`, then spin
(no gadget stack in the bare stub; CDC ACM is primary from the first
real kernel onward). Built by
`tools/make_probes.py` (one kernel-field codec per image, appended
stock DTB, padded to 41,943,040 B); boot each image **individually**,
in this order, via `fastboot boot ~/taimen-c3/probes/probe_p*.img`:

1. **P0 raw** — `probe_p0_raw.img` (tag `ABL-PROBE-P0`).
2. **P1 gzip** — `probe_p1_gzip.img` (tag `ABL-PROBE-P1`).
3. **P2 LZ4-frame** (stock-like FLG) — `probe_p2_lz4.img` (tag `ABL-PROBE-P2`).
4. **P3 legacy LZ4** — optional negative control only (expect reject,
   confirms frame-only). Not produced by `make_probes.py`; build
   manually if wanted, never let it block the sequence above.

Pass criteria: tag marker on the debug channel — CDC ACM first where
the booted image provides it (kernel stages); UART (fallback) or
ramoops dump after reset for bare probe stubs.
Record measured contract: load PA, DTB PA, EL, cache state, initrd
bounds. This settles ABL codec set, KernelLoadAddress, DTB scratch
placement — and picks the codec for the shim steps below.

## Abort criteria (explicit — stop the boot attempt, do not retry blind)

Host terminal logs from power-on for the whole session (CDC ACM capture
over the ordinary USB-C cable where available; 115200n8 when using the
optional UARTDM/cereal fallback).
"Abort" = stop capturing, reset/power-cycle the device, record the
log + image SHA256, and triage before any retry. Signatures from
`research/uartdm-attach-test.md` (§3 TX spins, §4 runs A–D, §6 F1–F8)
apply to the UARTDM fallback channel (and to bare probe stubs); the
stop/record/triage discipline is the same on CDC ACM:

- **No probe marker:** no `ABL-PROBE-P*` tag (and no ramoops record
  after reset) within the capture window after `fastboot boot`
  returns → abort that variant; do not re-boot the same image
  unchanged. Likely codec/PA rejection by ABL — back to probes.
- **UARTDM hang (F1):** log ends at `shim: jumping to kernel`, **no
  `Copyright` within ~15 s** → abort immediately. This is the
  unbounded polled-TX spin (stdout→UARTDM over a wrong/dead window),
  *not* a crash — no panic can print through the same broken
  `cnputc`. Before any retry, verify HW0: shim-passed DTB resolves
  stdout to `/soc/serial@0c1b0000` specifically with merged
  `status="ok"` (`research/uartdm-tty-test.md` §4 HW0), and check the
  firmware clock/pin handoff assumption (`research/c9-hw-data.md` §7.4).
- **Frozen/garbled first line (F2):** partial line frozen at the first
  character, or output garbles right at/after the attach line →
  abort; suspect dead UART clock or a wrong CSR/baud write. Host
  terminal stays at 115200n8; reset returns ABL firmware baud.
- **Kernel prints then panic / watchdog reset loop** → abort variant,
  keep the ramoops dump verbatim; marker+hang points at
  DTB/memory-map (compare the A3 reserved-memory list), panic after
  prints points at driver/clock (GCC/BLSP next).
- **DDB hang (F8):** input sent at panic/DDB, output stops dead →
  abort session, power-cycle (RX spin has no timeout either).
- **Dark tap with shim output (F4):** bootloader/shim lines visible
  but kernel silent — console may be routed to the
  wrong UART (e.g. Easel `serial@0c16f000`). Abort tty expectations
  until the resolved stdout target is verified (HW0 above).
- **SAFETY ABORTS (override everything):** fastboot rejects an image,
  verified-bootstate goes red/yellow, active slot changes
  unexpectedly, device vanishes from USB or enumerates as Qualcomm
  HS-USB QDLoader 9008 (`05c6:9008`, EDL) → stop at once, touch
  nothing else, and follow `research/recovery-plan.md` §4 (ABL alive
  → §5, owner-authorized per step; ABL dead/EDL → §8 stop, no
  procedure). Never `flash`/`erase`/`set_active`/`unlock_critical`
  as a reaction.

Not aborts (divergent-but-correct; record, adjust expectations):
live console with **no** `qcuartdm` line at all = stdout node
`status="disabled"` (DTBO frag 106 unapplied; early console claimed,
attach skipped — no tty unit exists, F5); attach failure lines
(`: no registers`, `: register window too small`, `: can't map
registers`) — boot continues, that unit's tty expectations are off.

## Shim-on-device sequence (after probes)

1. Image-header shim (probe-winning codec) + raw stock `bsd.rd` ramdisk,
   built per `tests/build_bootimg_e2e.sh`
   (`mkbootimg_v0.py --kernel boot/shim-image.bin --ramdisk <payload>`).
2. Same shim + promoted `bsd.rd.taimen` (`d7e82520…` above) →
   expect `OpenBSD 8.0 (TAIMENRD)`, `root on rd0a swap on rd0b`,
   installer prompt. Boot only via `fastboot boot`.
3. Failure triage: no marker → codec/PA issue (back to probes);
   marker+hang → DTB/memory-map issue (compare A3 reserved-memory list);
   kernel prints then panic → driver/clock issue (GCC/BLSP next).

## C.9 driver expectations (TAIMEN{,RD} with qc8998gcc/qc8998tlmm/qcuartdm)

Config: `qc8998gcc*` / `qc8998tlmm*` (`early 1`, providers first)
immediately before `qcuartdm*` in both `kernel/TAIMEN` and
`kernel/TAIMENRD`. Naming caveat: `patches/0002-qcgcc8998.patch` /
`patches/0003-qctlmm8998.patch` still carry the pre-rename
`qcgcc8998`/`qctlmm8998` names while the in-tree drivers/configs use
`qc8998gcc`/`qc8998tlmm` — confirm the built kernel's driver names
(e.g. `strings`) before the HW session and grep for whichever pair
was actually built. Register/clock/pin facts: `research/c9-hw-data.md`.

Expected autoconf lines on the debug channel (CDC ACM first; on the
optional cereal/UARTDM fallback), in order (grep key =
suffix + line count, **never unit numbers** — DT child order decides
which unit is console; the console unit is *likely* `qcuartdm0`):

```
qc8998gcc0 at simplebus0
qc8998tlmm0 at simplebus0: 150 gpios
qcuartdm0 at simplebus0: console
qcuartdm1 at simplebus0
```

- `qc8998gcc` success is a bare line (no suffix); failures print
  `: no registers`, `: #clock-cells=<n>, expected 1`,
  `: register window too small`, or `: can't map registers` — boot
  continues, clock consumers degrade (abort clock-dependent
  expectations, not the boot).
- `qc8998tlmm` success suffix is `: 150 gpios`; same failure trio.
- `qcuartdm`: exactly one `: console` unit (BLSP2 UART1
  `serial@0c1b0000`); the other bare unit is the Easel port
  (`serial@0c16f000`, order may swap). A `: no interrupt, polled TX`
  suffix means the IRQ was not established — unexpected on taimen DT
  (node carries SPI 114, `research/c9-hw-data.md` §3); flag it.

Tty expectations, UARTDM fallback channel (driver is `DV_TTY`,
`kernel/qcuartdm.c`; the primary CDC ACM path provides its own tty via
`kernel/qcdwc3dev.c`): the console unit also appears as a tty device —
**`/dev/qcuartdm0`** when
the console unit is 0 (otherwise `/dev/qcuartdm<console-unit>`), with
`/dev/console` routed to the same unit via `cn_dev`. Ordered HW
checks (full procedure: `research/uartdm-tty-test.md` §4 HW1–HW6):

1. Complete ungarbled log shim→installer prompt, no garble at attach.
2. `(S)hell?` → `#` prompt; `uname -a` answers (RX IRQ path alive).
3. `echo hello-tty`, backspace-erase edit, Ctrl-C out of `cat`.
4. `stty -a` shows `speed 115200 baud`, `cs8`, `icanon`, `echo`;
   `tty` names the console device; `ls -l /dev/qcuartdm* /dev/console`.
   Attach line present but **no** `/dev/qcuartdm*` node = ramdisk
   MAKEDEV/device-table gap — record it, do not call it a driver fail.
5. `cat` typed line echoes + prints; `echo hw-test > /dev/console` prints.
6. `stty 9600` must **reject without garbling** (port stays 115200;
   stage-(i) baud scope) — garble here is an abort (F2 above).

## Firmware safety invariants (all phases)

- `boot/dtbo/vbmeta` only ever via `fastboot boot`; stock slot untouched.
- No `flash`, `erase`, `set_active`, `oem unlock_critical`, slot changes.
- Custom vbmeta (`--flags 2`) only if a probe proves it necessary, and
  never combined with relock. Full stock factory images remain the
  recovery path while ABL is intact — see `research/recovery-plan.md`
  (verified archive §1, ABL-alive restore §5, relock rules §7,
  rollback/EDL stop conditions §8) before *any* recovery action.
