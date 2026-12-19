# Hardware report — real device (sanitized)

Collected 2026-12-19 via USB debugging, read-only only (commands in
`docs/debugging.md` Phase C). No unlock/flash/reboot. USB serial, IMEI,
Android ID, SIM IDs deliberately not collected/recorded.

## Identification (`getprop`)

| Property | Value |
|---|---|
| `ro.product.device` | `taimen` |
| `ro.product.model` | `Pixel 2 XL` |
| `ro.board.platform` | `msm8998` |
| `ro.boot.hardware` | `taimen` |
| `ro.bootloader` | `TMZ30m` |
| `ro.build.version.release` | `11` |
| `ro.build.version.sdk` | `30` |
| `ro.boot.slot_suffix` | `_b` (active slot b) |
| `ro.boot.flash.locked` | `1` → **bootloader LOCKED** |
| `ro.boot.verifiedbootstate` | `green` (locked, OEM key) |

Matches desk research exactly (`docs/hardware.md`): taimen / MSM8998.

## Kernel / CPU / memory

- `uname -a`: `Linux localhost 4.4.223-g52750b8f2138-ab6846512 #1 SMP PREEMPT
  Fri Sep 18 09:49:34 UTC 2020 aarch64` — stock wahoo 4.4 kernel, as expected.
- CPU: 8 processors, all `CPU implementer 0x51` (Qualcomm), `architecture 8`,
  `variant 0xa`, `Features: fp asimd evtstrm aes pmull sha1 sha2 crc32`.
  - cpu0–3: `CPU part 0x801, revision 4`
  - cpu4–7: `CPU part 0x800, revision 1`
  - Two clusters as expected (Kryo 280 Silver/Gold). Note: OpenBSD `cpu.c`
    names only Kryo 400 (`0x804`/`0x805`) + Oryon — neither `0x800` nor
    `0x801` is named upstream; confirms PARTIAL verdict in
    `research/upstream-openbsd.md` §4.
- `Hardware: Qualcomm Technologies, Inc MSM8998` (cpuinfo footer).
- Memory: `MemTotal: 3749956 kB` (~3.58 GiB visible of nominal 4 GB;
  remainder is firmware carveouts — consistent with ABL DTB strategy,
  never hand-author the map). `SwapTotal: 2097148 kB`.

## Permission-denied (documented, not bypassed)

- `/proc/device-tree/compatible` and `/model`:
  `/system/bin/sh: can't open …: Permission denied` (SELinux, unprivileged shell).
  DT dump therefore deferred to ABL-provided DTB at shim time (M2).
- `/proc/partitions`: `cat: /proc/partitions: Permission denied`.
  Partition layout deferred to fastboot phase (M1, after reboot consent).

## Bootloader state (consequence for M2)

Locked + green means: no custom boot possible yet. Shim experiments
(`fastboot boot`) require `fastboot flashing unlock` = **userdata wipe** —
separate explicit owner decision, not taken here. Active slot `_b` recorded;
any future flash/boot work must keep slot images consistent.

## Phase D (fastboot) — NOT yet collected

Requires explicit consent to `adb reboot bootloader` first; not given/asked
in this phase. Planned read-only vars: `product`, `unlocked`,
`current-slot`, `version-bootloader`, `secure` (see `docs/debugging.md`).
