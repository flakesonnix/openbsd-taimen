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

## D.2 Fastboot read-only investigation (needs reboot consent)

Precondition: explicit owner go for `adb reboot bootloader`
(state change: reboot only, no write). Then read-only only:

```sh
fastboot devices
fastboot getvar product            # expect: taimen
fastboot getvar unlocked           # expect: no (locked)
fastboot getvar current-slot       # expect: b (per hardware-report)
fastboot getvar version-bootloader # expect: TMZ30m
fastboot getvar secure             # record as-is
fastboot getvar all                # optional full dump, redacted serial
```

Record outputs (redact serial) in `device/hardware-report.md`.
Never `unlock`/`flash`/`erase`/`set_active`/`oem` in D.2.
Exit: `fastboot reboot` back to Android (also needs consent at the time).

## D.3 ABL probe P1 (needs unlock — D.4 gate)

Probes prebuilt on mireo `~/taimen-c3/probes/` (P0 raw / P1 gzip /
P2 lz4, manifest with SHA-256s). Execution order P1 → P2 → P0
(optional P3 negative): `fastboot boot probe_p1_gzip.img` only —
never flash. Abort criteria and expected markers:
`docs/hardware-test-plan.md`. Success = printed tag + register dump
on cereal cable / ramoops. Each run is a fresh explicit consent.

## D.4 Unlock decision (separate, currently NO-GO)

Requires: D.0 complete (50/50 verified) + D.1 resolved (done) +
D.2 recorded + recovery path rehearsed on paper
(`docs/recovery-procedure.md`). Unlock itself:
`fastboot flashing unlock` → on-device confirm → **mandatory
userdata wipe**. Standard unlock only — never `unlock_critical`,
never relock with custom images. Sign-off in
`docs/unlock-decision.md` required before any such command.
