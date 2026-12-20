# Hardware report — real device (sanitized)

Collected 2026-12-19 via USB debugging, read-only only (commands in
`docs/debugging.md` Phase C). No unlock/flash/reboot. USB serial, IMEI,
Android ID, SIM IDs deliberately not collected/recorded.

> **Owner note 2026-12-19:** owner reports LineageOS currently installed
> on this Pixel 2 XL. **Discrepancy RESOLVED 2026-12-20 (Phase D.1,
> read-only):** `ro.lineage.version`/`ro.modversion`/
> `ro.lineage.build.version` all empty, zero `lineage` props in full
> getprop dump, stock fingerprint (system+vendor identical),
> `flash.locked=1`, `verifiedbootstate=green`,
> `ro.oem_unlock_supported=1`. Verdict: **stock Google firmware** —
> locked+green is incompatible with a custom ROM. Factory-image match
> (RP1A.201005.004.A1) confirmed as recovery baseline. See
> Phase D.1 addendum below.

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

### Build fingerprint (Phase C.1, read-only)

| Property | Value |
|---|---|
| `ro.build.fingerprint` | `google/taimen/taimen:11/RP1A.201005.004.A1/6934943:user/release-keys` |
| `ro.build.id` | `RP1A.201005.004.A1` |
| `ro.build.version.incremental` | `6934943` |
| `ro.vendor.build.fingerprint` | identical to `ro.build.fingerprint` |

Matching stock factory image to fetch offline for Phase E shim analysis
(do not flash it): `taimen-rp1a.201005.004.a1-factory-6934943.zip` from
<https://developers.google.com/android/images#taimen> **[VERIFY filename/URL
when downloading]**. Bootloader `TMZ30m` is consistent with this build.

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
  - Verified against live `sys/arch/arm64/arm64/cpu.c` (`cpu_cores_qcom`,
    `cpu_identify()`): implementer `0x51` selects the Qualcomm table; an
    unlisted part prints `Unknown, MIDR 0x…` and continues generically
    (feature/cache reporting from ID registers, no panic). Mitigations fall
    back to firmware defaults for unknown parts: Spectre-V2 (firmware
    branch-loop flush unless CSV2 says otherwise), Spectre-BHB (firmware /
    PSCI trampoline), Spectre-V4 (firmware workaround unless SSBS),
    CVE-2025-10263 (repeat-TLBI patch NOP-ed out). Kryo 280 errata handling
    is therefore absent but boot is not blocked by the unknown MIDR.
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

## Phase D.2 (fastboot, 2026-12-20, owner-authorized read-only)

`adb reboot bootloader` → read-only `getvar` set only (no `getvar all`,
no unlock/flash/erase/variable writes) → `fastboot reboot` to Android
(`sys.boot_completed=1` verified after return):

| Variable | Result |
|---|---|
| `product` | `taimen` |
| `unlocked` | FAILED `unknown command` |
| `current-slot` | FAILED `GetVar Variable Not found` |
| `version-bootloader` | FAILED `GetVar Variable Not found` |
| `secure` | FAILED `GetVar Variable Not found` |
| `get_unlock_ability` | FAILED `GetVar Variable Not found` |

Finding: this ABL (TMZ30m) fastboot exposes a minimal getvar surface
— only `product` of the standard set answered. Unlock/slot state
therefore rests on the Android-side props above (`flash.locked=1`,
slot `_b`, `verifiedbootstate=green`), re-confirmed after return
(`flash.locked=1` again). No device state was changed beyond the
two authorized reboots.

## Phase D.1 addendum (2026-12-20, read-only ADB)

LineageOS discrepancy resolved — device is stock (see owner note at
top). Additional read-only props: lineage props empty/absent (grep
clean), `ro.oem_unlock_supported=1`, vendor fingerprint identical to
system. No state was changed. Next hardware step (D.2 fastboot
getvar) still needs explicit reboot consent; plan in
`docs/phase-d-plan.md`.
