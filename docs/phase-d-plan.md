# Phase D plan — first hardware steps (all read-only until D.4 decision)

Device remains **locked + green** throughout D.0–D.3. No step here
authorizes unlock/flash. Unlock (D.4) is a separate explicit owner
decision with userdata wipe — see `docs/unlock-decision.md` (NO-GO).

## D.1 LineageOS-vs-stock discrepancy — RESOLVED (2026-12-20, read-only)

Owner reported LineageOS installed; device self-reports stock.
Resolution probe (read-only `getprop`, USB debugging authorized):

- `ro.lineage.version`, `ro.modversion`,
  `ro.lineage.build.version`: **empty**
- `getprop | grep -i lineage`: **no hits**
- Fingerprint (system+vendor, identical):
  `google/taimen/taimen:11/RP1A.201005.004.A1/6934943:user/release-keys`
- `ro.boot.flash.locked=1`, `ro.boot.verifiedbootstate=green`
- `ro.oem_unlock_supported=1` (unit is unlock-capable — not a
  carrier-locked variant; needed for any later D.4 decision)

**Verdict: stock Google firmware**, not LineageOS. Locked+green is
incompatible with a custom ROM image. Owner may have reverted to
stock or misremembered. This also resolves the factory-image match
(RP1A.201005.004.A1) as the correct recovery baseline. Details in
`device/hardware-report.md` addendum.

## D.0 Backup (owner-side, gating)

Status: checklist exists (`docs/backup-checklist.md`, 50 items,
**0 ticked**), host verification passes (`tools/verify_backup.sh`:
factory archive SHA-256 verified, docs present). Remaining is
owner action: personal data/accounts/2FA migration + verify-by-open.
Gate: D.3/D.4 must not proceed on an unticked backup.

**Factory image ≠ backup.** The verified factory archive (SHA-256
`2f5c4987…e44f`) proves only that the *stock restore path* is intact
and downloadable/verifiable offline (`tools/recovery_dryrun.sh`
PASS). It contains no personal data and is not a substitute for
the 50-item backup. Both are required: personal backup (D.0) to
survive the wipe, factory image to restore stock afterwards.

**SUPERSEDED by Phase C.12 (serial-free):** the first hardware boot
must rely only on a normal USB-C data cable (USB CDC ACM gadget +
later USB networking). No Cereal cable, UART adapter, or SBU1/SBU2
connection is a prerequisite for D.3/D.4 anymore. Cereal/UARTDM
remain documented as an *optional* fallback (`research/usb-c-serial.md`,
`kernel/qcuartdm.c`) but must not gate the hardware path. See
`docs/serial-free-bringup.md`.

## D.2 Fastboot read-only investigation — DONE (2026-12-20, authorized)

Executed exactly: `adb reboot bootloader`, `fastboot devices`,
`getvar product|unlocked|current-slot|version-bootloader|secure|
get_unlock_ability`, then `fastboot reboot` (no `getvar all`).
Result: only `product=taimen` answered; all others
`unknown command`/`Variable Not found` — ABL TMZ30m exposes a
minimal getvar surface. Android returned normally
(`boot_completed=1`, still locked). Details in
`device/hardware-report.md` D.2 section. No writes of any kind.

## D.3 ABL probes P1/P2/P0 (execution requires unlocked bootloader)

**Correcting the ordering assumption:** `fastboot boot <custom.img>`
is *not* read-only and cannot run on this locked+green device — ABL
verified-boot will reject unsigned images while locked. Probe
execution therefore **requires D.4 unlock first** (userdata wipe).
The boot itself is temporary (RAM only, no partition writes), but
the unlock precondition is destructive. Order is thus:
D.0 backup → D.4 unlock decision → D.3 probes.

Probes prebuilt on mireo `~/taimen-c3/probes/` (P0 raw / P1 gzip /
P2 lz4, manifest with SHA-256s). Execution order P1 → P2 → P0
(optional P3 negative): `fastboot boot probe_p1_gzip.img` only —
never flash. Abort criteria and expected markers:
`docs/hardware-test-plan.md`. Success = printed tag + register dump
over CDC ACM gadget on an ordinary USB-C data cable (primary; C.12
`kernel/qcdwc3dev.c`) and/or ramoops. Preconditions at probe time:
unlocked bootloader (D.4), ordinary USB-C data cable connected, stock
slot untouched as fallback. UARTDM/cereal remains an optional fallback
only (`kernel/qcuartdm.c`, `research/usb-c-serial.md`) and must not
gate D.3/D.4; no cereal/USB-C debug cable, UART adapter, or SBU1/SBU2
wiring is a prerequisite. Each run is a fresh explicit consent.

## D.4 Unlock decision (separate, currently NO-GO) — prerequisite for D.3

Requires: D.0 complete (50/50 verified — currently **0/50**, host
verification PASS for factory archive only) + D.1 resolved (done) +
D.2 recorded (done) + recovery path rehearsed on paper
(`docs/recovery-procedure.md`). Unlock itself:
`fastboot flashing unlock` → on-device confirm → **mandatory
userdata wipe**. Standard unlock only — never `unlock_critical`,
never relock with custom images. Sign-off in
`docs/unlock-decision.md` required before any such command.
