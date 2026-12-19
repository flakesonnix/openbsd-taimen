# Hardware report — real device (sanitized)

Status: **NOT COLLECTED** — device not yet connected (Phase A).
Expected values live in `docs/hardware.md`; this file gets real observations
only, after Phase C/D (`docs/debugging.md`). Redact IMEI, Android ID, SIM IDs,
USB serials, accounts, personal files before committing anything here.

## To fill in (Phase C, Android read-only)

- `ro.product.device` / `ro.product.model` / `ro.board.platform` /
  `ro.boot.hardware` / `ro.bootloader`:
- `ro.build.version.release` / `.sdk` / `ro.boot.slot_suffix`:
- `ro.boot.flash.locked` / `ro.boot.verifiedbootstate`:
- `uname -a` / `/proc/cpuinfo` summary / `/proc/meminfo` (total RAM):
- DT `/compatible` + `/model` (+ permission errors verbatim):
- `/proc/partitions` names / `/proc/mounts` (no content dumps):
- `dmesg` availability (error text if restricted):

## To fill in (Phase D, fastboot read-only — only after reboot consent)

- `fastboot getvar product|unlocked|current-slot|version-bootloader|secure`:
- Unsupported variables (record "not supported" per ABL):
- Board variant check (Verizon units cannot OEM-unlock):
- Stock `boot.img` header fields (unpack): header_version, kernel/ramdisk/
  tags/dtbo addresses, sizes, appended DTB, `dtbo_idx`:
