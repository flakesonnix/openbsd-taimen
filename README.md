# OpenBSD on Google Pixel 2 XL (taimen)

Native OpenBSD/arm64 port for the Google Pixel 2 XL (`taimen`, Qualcomm
MSM8998 / Snapdragon 835). Not an Android app, not Linux, not a BSD userspace
on top of Android: the goal is a genuine OpenBSD kernel booting directly on
the hardware, with hardware support added incrementally.

> Status: **Phase A — research only.** No device connected yet, no flashing,
> no bootloader unlock. Bootloader unlocking erases user data and is out of
> scope until explicitly authorized.

## Target

| Item | Value (to verify on real hardware) |
|---|---|
| Device | Google Pixel 2 XL |
| Codename | `taimen` |
| SoC | Qualcomm Snapdragon 835, platform MSM8998 |
| CPU | Qualcomm Kryo (Armv8-A), 8 cores |
| RAM | 4 GB LPDDR4X |
| Storage | UFS 2.1 |
| GPU | Adreno 540 |
| Display | 1440×2880 AMOLED |
| Boot chain | Qualcomm PBL → XBL → ABL (LK-based), Android Verified Boot |

## Layout

```
docs/        architecture, hardware, boot-process, device-tree,
             driver-matrix, bringup-roadmap, debugging
research/    upstream OpenBSD, Linux references, bootloader analysis
device/      read-only hardware reports from the real device (redacted)
boot/        boot image / loader experiments (none yet — see roadmap)
kernel/      OpenBSD kernel work (separate from upstream tree)
patches/     upstream-ready patch queue
tools/       host-side diagnostic helpers (read-only by default)
tests/       regression / bring-up test notes
```

Upstream OpenBSD source is kept separate from experimental changes in this
repository. Linux is used as a hardware reference only; drivers are not copied.

## Safety rules (binding)

Until explicitly authorized by the device owner:

- Never unlock the bootloader (or critical partitions).
- Never flash, erase, format, or repartition anything.
- Never modify bootloader variables or active slot.
- All device investigation is read-only (`adb shell getprop …`, `fastboot getvar …`).
- Before any state-changing or rebooting operation: explain, then wait for consent.
- Redact IMEI, Android ID, SIM IDs, USB serials, and personal data from logs.

## Development environment

Nix-based, no host modification:

```sh
nix develop   # or: nix shell …
adb devices -l            # Phase C, only when the phone is connected
```

See `docs/debugging.md` for the exact read-only diagnostic checklist and
`docs/bringup-roadmap.md` for milestones M0–M7.

## First practical milestone

Not "a phone OS" — a reproducible, documented way to start an experimental
OpenBSD kernel on the real device and capture serial/debug output, then grow
hardware support from there (console → storage/USB → SMP → display/wifi/…).

## License

ISC — see `LICENSE`. Upstream OpenBSD components remain under their own
licenses.
