# Hardware test 1 — P1 codec probe (RAM-only) — BLOCKED / NOT STARTED

Status: **BLOCKED** (preflight done 2026-12-20; attempt not started,
no hardware command executed). One status per test per protocol;
a PASS/FAIL/INCONCLUSIVE can only be recorded after an authorized
execution.

## Attempt identity

- Date/time (preflight): 2026-12-20 16:04 CET, host `p53`
  (NixOS, kernel `6.18.64`)
- Git commit at preflight: `28fcbe0`
  ("docs: add Gate 3/4/5 risk-decision audit")
- Planned probe: **P1** (gzip kernel field + appended stock DTB),
  first of the P1→P2→P0 sweep (single variable, RAM-only)
- Image (durable): `mireo:~/taimen-c3/probes/probe_p1_gzip.img`
  - SHA-256: `184750891f5fded2ac684e504c2c719d6c4670281e6c01894ff8fdf711267013`
  - Size: 41,943,040 B (padded to stock boot partition size)
  - Staged copy on P53 (ephemeral): `/tmp/opencode/phaseA-probes/`
    — re-copy to durable storage and re-verify SHA-256 on the
    fastboot host during execution prep; do not boot from `/tmp`
    by habit.
- Fastboot host tooling: `fastboot 37.0.0p1-android-tools`,
  `adb 1.0.41` (Nix `android-tools`, on P53)
- USB at preflight: `18d1:4ee7` Google Nexus/Pixel (charging +
  debug), Bus 001 Dev 009, 480M, driver `usbfs`; `adb devices -l`
  reports `taimen`/`Pixel_2_XL` authorized; `fastboot devices`
  empty (phone in Android, correct). Serial numbers are not
  recorded in this file.

## Artifact suitability (Phase A finding)

| Artifact | Exact path | SHA-256 / size | RAM-boot suitable? |
|---|---|---|---|
| P1 probe (planned first) | `mireo:~/taimen-c3/probes/probe_p1_gzip.img` | `18475089…711267013` / 41,943,040 B | **Yes** — Android bootimg v0, page 4096, kernel `0x8000`, ramdisk `0x1000000`, tags `0x100`, gzip kernel (1f8b…), appended DTB 392,041 B (verified with `tools/bootimg_info.py` 2026-12-20; SHA matches `probes/manifest.txt`) |
| P2 probe (later, separate decision) | `mireo:~/taimen-c3/probes/probe_p2_lz4.img` | `37330a61…ef88` / 41,943,040 B | Yes (LZ4-frame kernel field; same header layout) |
| P0 probe (later, separate decision) | `mireo:~/taimen-c3/probes/probe_p0_raw.img` | `ec04ade8…5110b4` / 41,943,040 B | Yes (raw kernel field; same header layout) |
| TAIMENRD kernel (frozen) | `mireo:~/taimen-c3/bsd.rd.taimen` | `0b2690ae…746458` / 15,860,376 B | **No — not directly.** Raw ELF payload (kernel + embedded ramdisk), no Android header. Usable only wrapped later via `tools/mkbootimg_v0.py` (shim-image as kernel field, this file as ramdisk, real appended DTB). No such wrapped image exists persistently today (builder e2e outputs to mktemp); building it is a later, separately authorized prep step, not done in Phase A. |
| TAIMENRD C13 variant | `mireo:~/taimen-c3/bsd.rd.taimen.c13` | `5bb15f2e…826f14` / 15,861,991 B | No (same raw-ELF wrapping requirement; not the promoted/frozen kernel) |
| Stock factory archive | `P53:/mnt/data/taimen-factory/…zip` | `2f5c4987…e44f` / 1,796,456,164 B | Recovery path only; never a probe/payload source for boot tests |

Download-limit check: **open**. The probes are padded to the stock
boot partition size (41,943,040 B, same as the stock `boot.img`),
but the ABL-reported download limit can only be read after unlock
(D.2 step; D.2 showed ABL TMZ30m getvar answers only `product`, so
the limit may remain unreported — host-side fastboot acceptance/
rejection is then the measurement).

## Preconditions (all must hold before this test may start)

- [ ] Gate 3 decision signed (`docs/gate345-risk-audit.md`)
- [ ] Gate 4 decision signed
- [ ] Gate 5 decision signed
- [ ] Cross-cutting ABL/EDL line signed
- [ ] `docs/unlock-decision.md` §7 GO box signed
- [ ] Renewed consent signed (unlock-decision §7 last line) and
      executed as its own step (unlock precedes any probe:
      `fastboot boot` of unsigned images requires unlocked ABL)
- [ ] Execution-time read-only re-checks: product `taimen`,
      `sys.oem_unlock_allowed=1`, charge >50%, exactly one
      fastboot device, image SHA-256 re-verified on P53
- [ ] Host logging running (kernel log tail / USB monitor) before
      the single boot command

## Planned execution (NOT executed — for a future authorized step)

1. Separate unlock step (own release): standard unlock only,
   on-device confirm; record outcome; do not auto-continue.
2. Read-only readback: `fastboot devices`, `getvar product`
   (expect `taimen`); stop on any surprise.
3. Exactly **one** `fastboot boot` of the P1 image above.
   No flash, no retry loop, no P2/P0 in the same session without
   a new decision.
4. Record: host acceptance vs ABL error verbatim, reset/hang
   behaviour, ramoops record after warm reset if any (read-back
   is a further authorized step), host USB/kernel logs.
5. Classify this test PASS / FAIL / INCONCLUSIVE from evidence
   only; a fastboot reject alone is a valid FAIL-for-P1 result
   (codec data), not a device failure.

Expected (corrected by the P1 instrumentation audit,
`taimen-2026-12-20-p1-instrumentation-audit.md`): host-visible
evidence is the fastboot accept/reject result only. The as-built
stub (older shim, UARTDM build) has **no ramoops record and no
FB0 dots**, so entry/die outcomes are UARTDM-only and invisible
serial-free without a cereal tap; a ramoops record would
require a rebuilt probe (audit options C/D, not authorized).

Actual: **none — no command was run against the device beyond
passive enumeration (`adb devices`, `fastboot devices`, `lsusb`)
during Phase A/B preflight.**

## Host observations at preflight (passive, no device change)

- `lsusb`: phone present as `18d1:4ee7` (see above); `lsusb -t`
  shows it on Bus 001 Port 005 at 480M.
- `adb devices -l`: one `taimen` device, state `device`
  (authorized). `fastboot devices`: empty (Android mode).
- `dmesg` direct read: not permitted for the unprivileged user on
  this host; `journalctl -k` works and is the log source to use
  (plus `udevadm monitor` passive window: started OK, no events
  in 3 s). No live monitor was left running.

## Decision for next step

**BLOCKED.** Missing, in order: Gate 3/4/5 + ABL/EDL decisions
(form unsigned), §7 GO (unsigned), renewed consent (unsigned).
OEM unlocking is owner-confirmed enabled (no D.7 readback yet).
No probe, unlock, or boot is authorized by this file.
