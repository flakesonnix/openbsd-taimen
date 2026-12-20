# Pixel 2 XL — Android read-only hardware characterization (2026-12-20)

Status: **PARTIAL overall** (per-section PASS/PARTIAL/UNKNOWN/BLOCKED
below). Twenty parallel read-only agent workstreams (A01–A20)
collected this inventory on the real device under stock Android
11; no bootloader unlock, no reboot, no write of any kind was
performed. This characterizes the *hardware* as seen by the stock
Linux kernel — it does **not** validate any OpenBSD driver.
Wherever an Android observation is used, it is labelled
**HW-reference** below.

- Host: `p53` (NixOS, kernel 6.18.64), repo HEAD `0ed703a`
  at start; `adb 1.0.41` / `fastboot 37.0.0p1-android-tools`
  (Nix `android-tools`); `lsusb` via Nix `usbutils`.
- Raw captures (unfiltered dumpsys/interrupts/cpuinfo) stay
  host-local under `/tmp/opencode/android-ro/a01-…a20/` (mode 700)
  and are **not** committed. No serial numbers, IMEIs, MACs,
  WLAN passwords, account or app data appear in this file.
- Safety enforced for every agent: read-only `adb` enumeration
  (`devices`, `getprop` single keys, `exec-out cat/ls`,
  `dumpsys` status) and host `lsusb` only. Forbidden and not used:
  `fastboot` operations, `adb reboot/root/remount/push/install`,
  `setprop`/`settings put`/`svc`, any write to
  `/sys`/`/proc`/`/dev`/DT, mounts, module load, GPIO/clock/
  reset/regulator/display/USB/power changes, opening tty or
  framebuffer devices. Dumpsys outputs were whitelist-filtered
  host-side; serial-bearing lines were dropped, never printed.

## Identity and SoC (A01–A03) — PASS

Exactly one authorized device: `taimen` / Pixel_2_XL
(USB `18d1:4ee7`, Bus 001 Dev 009 Port 005, High Speed 480M).

| Item | Observed |
|---|---|
| `ro.board.platform` / `ro.boot.hardware` | `msm8998` / `taimen` |
| Fingerprint | `google/taimen/taimen:11/RP1A.201005.004.A1/6934943:user/release-keys` |
| Slot / verified boot / lock | `_b` / `green` / `flash.locked=1` |
| Kernel | `4.4.223-g52750b8f2138-ab6846512` |
| OEM unlock | `ro.oem_unlock_supported=1`, **`sys.oem_unlock_allowed=1`** (readback in this phase; supersedes the D.7 "owner-confirmed, no readback" state) |
| CPUs | 8 online (`0-7`); cpu0–3 implementer `0x51` part `0x801` rev 4, cpu4–7 part `0x800` rev 1, arch 8 variant `0xa`; Features `fp asimd evtstrm aes pmull sha1 sha2 crc32`; Hardware `Qualcomm Technologies, Inc MSM8998`; cpufreq `policy0`/`policy4` (two 4-CPU clusters by name) |
| Memory | `MemTotal 3749956 kB` (exact project-record match), `SwapTotal 2097148 kB`, `CmaTotal 163840 kB` |

All match the Phase C records in `device/hardware-report.md`;
no discrepancy.

## Device Tree runtime access (A04–A06) — listings PASS, values BLOCKED

- `/sys/firmware/devicetree/base` and `/proc/device-tree` list
  identically (20 top-level nodes); `chosen/` has 6 entries
  (`bootargs`, `kaslr-seed`, `linux,initrd-end`,
  `linux,initrd-start`, `name`, `stdout-path`);
  `reserved-memory/` has 26 children.
- **Every property-value read is Permission denied** for the
  shell user (149 files swept in A05: 147 denied, 2 absent,
  0 readable): `compatible`, `model`, `#address-cells`,
  `memory/reg`, all `chosen/*`, all reserved-memory `reg`.
  Runtime `/memory/reg` is therefore **UNKNOWN** — neither the
  factory value `0/0` nor an ABL-patched DRAM window can be
  confirmed from Android shell. (This supersedes the older
  Phase-C note "/proc/device-tree permission denied": listings
  work, values do not.)
- Node *names* are fully enumerable (A06, 398 direct `/soc`
  child directories; find over property files denied). Runtime
  DT ≠ factory DTB: ABL may have selected/patched nodes
  (reserved-memory, ramoops/splash, panel choice, status,
  phandles). Gate 4's runtime-FDT unknowns remain open; a
  name-level diff against the factory merged DTB is a possible
  follow-up host analysis (§ Next steps).

Key runtime nodes by name: `qcom,gcc@100000`,
`pinctrl@03400000` (TLMM), `uart@c16f000/c170000/c171000/
c1af000/c1b0000/c1b1000`, `ssusb@a800000` with
`dwc3@a800000` child, `qusb@c012000`, `ssphy@c010000`,
`interrupt-controller@17a00000` (+`gic-its@0x17a20000`),
`ramoops_region@b0000000`, `alt_ramoops_region@b0e00000`,
`ramoops_meta_region@affff000`, `splash_region@9d600000`,
PMICs under `qcom,spmi@800f000` (`pm8998@{0,1}`,
`pmi8998@{2,3}`, `pm8005@{4,5}`, `qcom,usb-pdphy@1700` on
PMI8998), MDSS `qcom,mdss_mdp@c900000` (+~30 panel variants).

## GPIO, interrupts, platform inventory (A07–A09)

- GPIO: 26 `gpiochip*` listed. Main TLMM is `gpiochip0` with
  parent `3400000.pinctrl` (platform device `3400000.pinctrl`);
  other chips: WCD codec (327), 18× smp2p virtual chips
  (332–974), external `bcm15602-gpio` (748), PMIC chips
  PMI8998 (1006) / PM8998 (1011) by parent path. Every
  `label/base/ngpio` read is Permission denied; `/sys/class/
  pinctrl` absent; debugfs gpio/pinctrl denied. Chip *count
  and parents*: PASS (HW-reference); values: UNKNOWN.
  Project cross-check: `kernel/qc8998tlmm.c:21` expects reg
  `0x3400000` — matches the runtime parent address.
- Interrupts: `/proc/interrupts` readable — 228 numbered IRQs
  (range 3–794), controllers GICv3 (110 lines), pmic_arb (79),
  smp2p_gpio (13), msmgpio (10), msm-pcie-msi (7). Names
  include `dwc3`, `msm_dwc3`, `hs_phy_irq`, `ss_phy_irq`,
  several `usbin-*`. No last-column name matched
  `uart|tlmm` (the HS-UART IRQ appears under a different
  name); `/sys/class/irq` does not exist on this kernel.
- Platform devices: 689 total. Relevant: `100000.qcom,gcc`,
  `3400000.pinctrl`, `a800000.dwc3`, `a800000.ssusb`,
  `c010000.ssphy`, `c012000.qusb`, `c171000.uart` (only
  `*uart*` device), `c900000.qcom,mdss_mdp`,
  `soc:ramoops`, `…qcom,usb-pdphy@1700` (PMI8998).
  Registered drivers include `dwc3`, `qcom-dwc3`,
  `msm-dwc3`, `msm-qusb-phy`, `msm-usb-ssphy-qmp`,
  `qcom,gcc-8998`, `msm_serial_hs`, `qcom,cpufreq`/`msm-cpufreq`.

## Clocks, resets, regulators (A10/A11) — PARTIAL / UNKNOWN

- debugfs is mounted and `/sys/kernel/debug/clk` exists
  (463 links), but listing/`clk_summary` are denied/absent for
  shell (`uid=2000`, SELinux): **all clock names/rates/counts
  UNKNOWN**. No bypass attempted.
- Resets: no reset-controller device/sysfs found by name.
  Regulators: 85 `regulator.*` entries listed, names denied;
  debugfs regulator denied. PMIC/SPMI/PON *existence* is
  CONFIRMED by device names (`800f000.qcom,spmi`,
  `qcom,pm8998@0:qcom,power-on@800`,
  `qcom,pmi8998@2:qcom,power-on@800`, RPM SMPS/LDO tree).
  Project implication: OpenBSD port has no PMIC/regulator
  driver in scope (upstream only carries a `pm8998-pon`
  string); ABL/Android leave power already sequenced at boot
  handoff — still an assumption for kernel bring-up, now with
  confirmed device inventory behind it.

## USB / DWC3 (A12–A15) — role PASS, attributes PARTIAL

Answers to the seven characterization questions:

1. **PHY:** both PHYs exist in runtime hardware inventory —
   HS QUSB2 (`c012000.qusb`) and SS QMP (`c010000.ssphy`);
   Type-C/PHY control sits on PMI8998 (`qcom,usb-pdphy@1700`).
   The *currently negotiated* Android ADB link is HS (480M,
   `lsusb`), so the HS path is the one exercised today.
2. **DWC3 controller:** `a800000.dwc3`, child of
   `a800000.ssusb` (`ssusb@a800000`), matching the project
   address model (`kernel/qcdwc3dev.c`, DWC3 @ `0xa800000`).
3. **Current role:** peripheral — power `sink`, data `device`,
   `current_mode=ufp`, `connected=true, configured=true,
   host_connected=false` (dumpsys usb, A13/A14).
4. **Registered gadget controller:** `a800000.dwc3` —
   `sys.usb.controller` and the sole `/sys/class/udc` entry
   agree exactly.
5. **Endpoints:** Android's current configuration exposes one
   vendor-specific ADB interface (FF/42/01, bulk IN/OUT 512 B,
   host `lsusb`). UDC endpoint attributes are Permission
   denied; the OpenBSD gadget's EP0+bulk layout is its own
   configuration and is *not* probed by Android's.
6. **HS/SS capability:** link negotiated HS 480M
   (`bcdUSB 2.00`, device `4ee7`); SS PHY hardware is present
   but SS is not negotiated in the current config. OpenBSD
   v0 is HS-only by design — consistent, SS remains deferred.
7. **OpenBSD CDC-ACM path:** *Confirmed (HW-reference):*
   DWC3 at the expected address, peripheral role, HS link,
   QUSB2+QMP PHY inventory, GCC device at `100000.qcom,gcc`.
   *Still unproven:* enumeration of *our* gadget (clock/PHY/
   reset sequencing under OpenBSD), endpoint behavior, and
   any CDC interface under OpenBSD (none exists under stock
   Android — expected). UDC speed/state attributes and
   `/sys/class/usb_role` (absent) / `android_usb` (denied)
   remain UNKNOWN from shell.

## Display / framebuffer (A16–A18) — PARTIAL

- `fb0`/`fb1` exist; all fb attribute files Permission denied;
  no `/sys/class/drm` on this 4.4 kernel.
- `dumpsys display` (filtered): Built-in Screen INTERNAL,
  **1440×2880**, 60 Hz modes, 560-dpi class, state DOZE.
- SurfaceFlinger (strict whitelist): primary framebuffer
  buffers `1440 (1472) x 2880` (**stride 1472**), 2 buffers,
  HWC display 0 internal; UBWC tokens present in raw dump
  (count-only, lines not retained).
- Project implication: the shim's splash detection looks for a
  `splash` reserved region — runtime DT has
  `splash_region@9d600000` (A06, name-level). Row-0 dots stay
  stride-independent, but **bpp is UNKNOWN**: the SF buffer
  stride (1472 px) does not distinguish 24 vs 32 bpp storage,
  and at 24 bpp the shim's 32-bit white writes would not be
  format-neutral (A16). FB0b byte-lane discrimination on real
  hardware remains necessary; do not treat dots as proven.

## UARTDM (A19 + A06/A08) — PARTIAL, instance discrepancy

- Runtime DT (names) has six `uart@…` nodes **including
  `uart@c1b0000`** — the project console UART exists in the
  runtime tree.
- Stock Android instantiates only `c171000.uart`, bound to
  driver `msm_serial_hs`, exposing `/dev/ttyHS0`. There is no
  `c1b0000` platform device and no `ttyMSM*` at runtime —
  consistent with `c1b0000` being `status="disabled"` in the
  stock runtime tree (inference; property values are denied).
  This matches the factory picture (base DTB disabled, DTBO
  frag106 enables `serial@0c1b0000` in the merged tree the
  shim appends) — i.e. Android-runtime ≠ shim-DTB here.
- Baud (115200 assumption) cannot be verified without opening
  the tty: **UNKNOWN**, deliberately not attempted.
- Project cross-check: `kernel/qcuartdm.c` binds
  `qcom,msm-uartdm-v1.4`/`qcom,msm-uartdm` via the console
  node; runtime values (compatible/status) are denied, so
  exact-instance confirmation stays with the Gate 4 probes.

## Thermal / power (A20) — PASS via dumpsys, sysfs UNKNOWN

- `/sys/class/thermal` denied to shell; `dumpsys
  thermalservice` works: 12 HAL sensors, all status 0
  (snapshot 28–44 °C across tsens/battery/usb-port sensors).
- `dumpsys battery` (filtered): level **100**, status full,
  health good, ~28 °C, USB powered. (Execution-time charge
  re-check still required before any boot test.)
- cpufreq: `policy0` (cpu0–3) 300000–1900800 kHz,
  `policy4` (cpu4–7) 300000–2457600 kHz, governor `schedutil`,
  driver `msm` (values read-only; one `scaling_max_freq` file
  denied on policy0).

## Hardware matrix (HW-reference confidence ≠ OpenBSD PASS)

| Component | Android hardware finding (source) | OpenBSD support in this port | Confidence |
|---|---|---|---|
| MSM8998 | Exact CPU/MIDR/cluster match (A02), `msm8998` props (A01) | Shim+TAIMENRD QEMU-proven; HW boot unproven | **High** (identity) |
| GCC | `100000.qcom,gcc` device + `qcom,gcc-8998` driver registered (A09); clk_summary denied (A10) | `qc8998gcc` (merged-tree downstream IDs + USB branches) | Medium (existence) / clock values UNKNOWN |
| TLMM | `3400000.pinctrl` = gpiochip0 parent (A07/A09) | `qc8998tlmm`, reg `0x3400000` expected | Medium-High (address/parent), pin values denied |
| UARTDM | 6 DT uart nodes incl. `c1b0000`; only `c171000`/`ttyHS0` bound under Android (A19/A06) | `qcuartdm` console+tty on shim-merged DTB | Medium; exact instance/baud UNKNOWN |
| DWC3 | `a800000.dwc3` UDC = `sys.usb.controller`, peripheral role (A12/A13) | `qcdwc3dev` HS gadget (C.12), HW enumeration unproven | High (existence/role) |
| USB PHY | `c012000.qusb` (HS), `c010000.ssphy` (SS QMP), PMI8998 `usb-pdphy` (A09/A06) | `qcqusb2phy` (patch 0007) HS only; QMP/SS not implemented | Medium |
| Display | 1440×2880, stride 1472, fb0/fb1 exist, contents denied, no DRM (A16–A18) | Shim FB0 dots only; no display driver in boot scope | Medium; bpp UNKNOWN |
| RAM / reserved | MemTotal exact match (A03); 26 reserved regions by name incl. bases (A05/A06) | Shim reserved-aware placement (code) | Medium; runtime sizes UNKNOWN (values denied) |
| Ramoops | `soc:ramoops` device; regions `…@b0000000`, `…@affff000`, `…@b0e00000` (A09/A06) | Shim ramoops *writer* record | Medium (existence/address names) |
| Interrupt ctrl | `interrupt-controller@17a00000` + GICv3, 228 IRQs (A08/A06) | Upstream GENERIC GICv3 (not port code) | High (inventory) |
| PMIC | SPMI PM8998/PMI8998/PM8005, PON, RPM regulators by name (A11/A06) | No PMIC driver in port scope | Medium (inventory only) |
| Thermal | 12 sensors via thermalservice; sysfs zones denied (A20) | No thermal driver in port scope | Medium (via dumpsys) |

Deviations / corrections to earlier assumptions:

1. Phase C's "/proc/device-tree permission denied" is refined:
   *listings* are readable; *values* are denied (A04/A05).
2. Console UART `c1b0000` exists as a runtime-DT node but is not
   instantiated under stock Android (A06 vs A19) — the shim's
   merged factory DTB remains the relevant tree, not Android's.
3. FB0 dots are not format-neutral if DRAM is 24bpp (A16);
   bpp stays UNKNOWN despite stride 1472 (A18).
4. `sys.oem_unlock_allowed=1` is now readback-confirmed (A01) —
   terminal state for D.6 before any execution step, still not
   an execution release.
5. No CDC-ACM interface exists under stock Android (A15) —
   expected; absence proves nothing about the OpenBSD gadget.

## Commands executed (grouped; all read-only)

- Host: `git status/log`, `lsusb`, `lsusb -t`, `lsusb -v -d
  18d1:4ee7` (serial lines filtered), `journalctl -k` tail,
  `udevadm monitor` 3 s passive window (previous Phase B).
- ADB (via `nix shell nixpkgs#android-tools`): `adb version`,
  `adb devices -l`, single-key `getprop` set (§2/A01),
  `uname -r`, `exec-out cat /proc/cpuinfo|meminfo|interrupts`,
  `ls`/`find -maxdepth 4 -type d` over
  `/sys/firmware/devicetree/base`, `exec-out cat` sweeps of DT
  property files (all denied, A05), `ls`/info-`cat` over
  `/sys/class/gpio|pinctrl`, `/sys/bus/platform/devices|drivers`,
  `/sys/kernel/debug/{clk,gpio,pinctrl,regulator}` (denied),
  `/sys/class/udc/*` attribute cats (denied), `usb_role`/
  `android_usb` listings, `getprop sys.usb.*`,
  `exec-out dumpsys usb|display|SurfaceFlinger|thermalservice|
  battery` (raw local-only, whitelist-filtered), `/sys/class/
  graphics/fb*` + `/sys/class/drm` listings, `/sys/class/tty`
  + `/dev/tty*` listings, `/sys/class/thermal` listing (denied),
  cpufreq policy listings/reads.
- Explicitly **not** executed: any `fastboot` command in this
  characterization, `adb reboot/root/remount/push/install/
  sideload`, `setprop`, `settings put`, `svc`, any write to
  sysfs/procfs/dev/device-tree, mounts, module operations.

## Next steps (prioritized, §13)

1. Drivers better secured by hardware references: GCC (device/
   address + downstream-ID reality), TLMM (address/parent),
   DWC3+HS-PHY (address/role), UARTDM instance picture,
   GICv3 inventory. All remain HW-reference, not OpenBSD PASS.
2. DT assumptions to correct/verify host-side: name-level diff
   runtime-DT inventory (A06 list) vs factory merged-DTB node
   inventory from the offline DTB — pure host analysis, no
   device needed; plus the Phase-C record refinement above.
3. Still unconfirmed (need Gate 3/4 probes or authorized
   execution-time reads): runtime `memory/reg` + `chosen/
   linux,initrd-*` values, clk rates/counts for USB/UART
   branches, UDC speed/state attributes, fb bpp/stride format,
   UART baud/console-instance status in the *shim* DTB.
4. Sensible additional host tests now: that name-level DT diff;
   re-run `tools/check_taimen_fdt.py` expectations against
   runtime-inventoried node names; keep unit suite green.
5. Only after Gate 3/4/5 + ABL/EDL decisions and §7 GO:
   P1 RAM probe (`docs/hardware-tests/taimen-2026-12-20-test-1.md`,
   currently BLOCKED) — Android characterization does not
   substitute for any of those gates.
6. Before P1 additionally: copy probe durably to P53 +
   re-verify SHA-256 there, re-check charge >50% and
   `sys.oem_unlock_allowed=1`, start host kernel-log/USB
   monitoring, exactly one boot attempt per authorization.

## Closing confirmation (this characterization)

No unlock. No reboot. No `fastboot boot`. No flash. No write to
the device. No access to personal user data. No change to
kernel, shim, drivers, patches or frozen artifacts. Gate
decisions and §7 signatures were not filled in by agents; the
unlock state remains NO-GO for execution.
