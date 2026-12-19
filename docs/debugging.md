# Debugging — connection & read-only diagnostics

> **Binding safety rules:** no bootloader unlock, no flashing, no erasing,
> no slot/variable changes until the device owner explicitly authorizes it
> (unlocking erases user data). Everything below is read-only until then.
> Exact commands are listed so the owner can review before anything runs.

## Phase C — Android side (USB debugging)

Prereqs on the phone: Developer options enabled, USB debugging on,
"Allow USB debugging" authorized on-device for this workstation.
Then:

```sh
nix develop        # provides adb/fastboot/dtc (shell.nix)
adb devices -l     # expect: <serial> device ... — wait for on-device OK
```

Collect (read-only):

```sh
# identification
adb shell getprop ro.product.device
adb shell getprop ro.product.model
adb shell getprop ro.board.platform
adb shell getprop ro.boot.hardware
adb shell getprop ro.bootloader
adb shell getprop ro.build.version.release
adb shell getprop ro.build.version.sdk
adb shell getprop ro.boot.slot_suffix
adb shell getprop ro.boot.flash.locked
adb shell getprop ro.boot.verifiedbootstate

# cpu / memory
adb shell uname -a
adb shell cat /proc/cpuinfo
adb shell cat /proc/meminfo

# device tree (public nodes; permission errors are documented, not bypassed)
adb shell 'tr "\000" "\n" < /proc/device-tree/compatible'
adb shell cat /proc/device-tree/model

# storage layout (names only)
adb shell cat /proc/partitions
adb shell cat /proc/mounts

# kernel log (best effort without root)
adb shell dmesg   # may be restricted; record the error if so
```

Redact before committing anything: IMEI, Android ID (`settings get secure
android_id`, `getprop ro.serialno`), SIM identifiers, USB serial numbers,
personal files/accounts. Save sanitized output to `device/hardware-report.md`.

## Phase D — fastboot (only after explicit permission to reboot)

```sh
adb reboot bootloader    # STATE-CHANGING: needs explicit owner consent first
fastboot devices
fastboot getvar product
fastboot getvar unlocked
fastboot getvar current-slot
fastboot getvar version-bootloader
fastboot getvar secure
```

Some variables may be unsupported on ABL — record "not supported" as a
finding. Never run `unlock`, `flash`, `erase`, `set_active`, or `oem` commands
in this phase.

## Serial/debug console — USB-C cereal debug cable

Resolved in Phase A research (`research/bootloader-analysis.md`,
`research/linux-references.md`): no exposed UART header/test pads are
documented for Pixel 2 XL (the "8727" test-point claim is unverified — do
not rely on it; SuzyQ/SuzyQable does **not** work for Pixel 2 SoC UART).
Documented path = **USB-C "Android Debug Cable" (cereal scheme)**:
<https://github.com/Peter-Easton/android-debug-cable-howto> /
<https://github.com/google/usb-cereal> (tested with `google-taimen`).

- Console UART: BLSP2 UART1, `serial@c1b0000`, 115200n8 (`ttyMSM0`).
- BLSP1 UART3 is WCN3990 Bluetooth HCI @3.2Mbaud — not a console.
- Fallbacks: ramoops/`last_kmsg` round-trip, ABL log buffer `0xafffc000`,
  splash framebuffer, USB-host Ethernet once clocks/PHYs land.

Bring-up target is kernel startup with captured serial output before any
display work; see `docs/bringup-roadmap.md`.
