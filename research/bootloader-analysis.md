# Bootloader analysis — Pixel 2 XL (taimen, MSM8998)

Evidence: fetched AOSP/Qualcomm/kernel/OpenBSD primary sources, AOSP
`device/google/wahoo` + downstream kernel DTS, CodeAurora/CodeLinaro ABL.
Unverified items marked **[UNKNOWN]** / **[VERIFY ON DEVICE]**.
Method note: pmOS wiki was bot-walled during research; statements relying on
search snippets are flagged.

## 0. Headline correction

> "Pixel ABL is LK-based, NOT UEFI" — **wrong for taimen (MSM8998)**.

True for pre-820 Qualcomm (`aboot`/LK) and for Tensor Pixels (Pixel 6+;
eShard shows LK structures there). For Pixel 2 XL: Zhuowei unpacked factory
`taimen-ppr2.181005.003` `xbl.img`/`abl.img` with `uefi-firmware-parser`:
XBL is EDK2 UEFI firmware (DXE drivers, compressed FVs), ABL is a **single
UEFI application, `LinuxLoader`** (QcomModulePkg `BootLib`/`FastbootLib`).
But ABL is not a general UEFI environment for payloads: it exits the UEFI
world and jumps to the kernel with the ARM64 Linux protocol (`x0 = dtb`).
No ESP/`BOOTAA64.EFI` scanning, no Boot Services handoff.

- https://worthdoingbadly.com/qcomxbl/
- https://blog.inoki.cc/2021/10/18/android-bootloader-analysis-abl-1-en/
- https://eshard.com/blog/pixel6-bootloader-3 (Pixel 6/Tensor — do not conflate)

## 1. Boot chain PBL → SBL1/XBL → TZ/RPM/DEVCFG → ABL

```
QFPROM fuses → PBL (BootROM, immutable)
                 │ authenticates next stage with fused root-cert hash
                 ▼
               SBL1 ── DRAM/clocks/PMIC, loads+authenticates:
                 ├── TZ/QSEE (EL3, keymaster, AVB stored rollback)
                 ├── RPM firmware (Hexagon, GLINK; votes rails/clocks/pd)
                 ├── DEVCFG (config blob programmed into RPM)
                 ├── HYP (EL2 hypervisor firmware)
                 └── XBL EDK2 UEFI firmware
                       ▼ DXE drivers (UFS, USB, display, charger…; off-mode charging)
               ABL = LinuxLoader.efi (abl_a/b, authenticated by XBL)
                       │ AVB-verify (libavb via TZ/SCM), pick A/B slot, apply dtbo
                       ▼
               Linux kernel (x0 = flattened DTB) → Android init
```

- PBL reads QFPROM (secure-boot fuse, root-key hash, JTAG disable, ARB
  counters), loads SBL1 from UFS, EDL (USB 9008) fallback.
- Secure boot: fused hash roots chain SBL1→TZ/RPM/XBL→ABL. Retail Pixels
  have the fuse blown ⇒ modified XBL/TZ/RPM/ABL rejected. `qtestsign`
  dev-board path does **not** apply to retail taimen.
- Anti-rollback at two layers: QFPROM ARB (XBL/TZ class — downgrade can
  permanently brick) + AVB stored rollback indexes. **Never downgrade
  bootloader firmware on a retail unit.**
- EDL recovery on retail taimen: **[UNKNOWN]** (signed firehose availability).
  Treat `xbl`/`abl` corruption as potentially unrecoverable; supported
  recovery is fastboot (ABL). Never touch those partitions.

URLs: https://blog.quarkslab.com/analysis-of-qualcomm-secure-boot-chains.html ·
https://www.linaro.org/blog/initial-u-boot-release-for-qualcomm-platforms/ ·
https://docs.qualcomm.com/doc/80-70014-4/topic/bootloader.html

## 2. ABL surfaces exposed

Flow: `DeviceInfoInit()` → partition enumerate → A/B slot pick → key-scan
(Vol− fastboot, Vol+ recovery, Esc EDL) → load+verify → `BootLinux()` or fastboot.

- **Fastboot** (bootloader mode, not `fastbootd`): `getvar` (product,
  versions, `unlocked`, `secure`, `slot-count`, `current-slot`,
  `avb_version`, `avb_stored_rollback_indexes`, …), `flash`, `boot`,
  `erase`, `reboot`, `flashing unlock|lock|unlock_critical`, `set_active`.
  No `super` logical-partition flashing in ABL (irrelevant here).
- **Boot loading**: parse header, gzip-decompress kernel (`BootLib`+zlib),
  ramdisk, base DTB (appended to kernel this era), select+apply DTBO,
  patch DTB (memory, `/chosen` cmdline incl. `androidboot.*`,
  initrd bounds, `androidboot.dtbo_idx`, vbmeta digest), jump.
- **Handoff = Linux ARM64 protocol**: `x0 = DTB PA`, `x1=x2=x3=0`,
  DAIF masked, MMU off, caches cleaned, secondary CPUs off.
- **No UEFI protocols to payloads**: no Boot Services/GOP service/OESP scan.
  (XBL splash fb remains in `cont_splash_mem`.)
- Logs: ABL/TZ log buffer `0xafffc000` (`htc,bldr_log`), kernel-readable only.

## 3. Boot images / DTB / DTBO / AVB (taimen build facts)

From AOSP `device/google/taimen/BoardConfig.mk` + `wahoo/BoardConfig.mk`
(android10-release/main):

- `TARGET_BOARD_PLATFORM=msm8998`, `BOARD_KERNEL_BASE=0x00000000`,
  `BOARD_KERNEL_PAGESIZE=4096`; normal offsets `TAGS=0x01E00000`,
  `RAMDISK=0x02000000` (the `0x80000/0x2500000/0x2700000` triple is
  `*_kasan` only — easy misread).
- `BOARD_BOOTIMAGE_PARTITION_SIZE=41943040` (**40 MiB** budget), `DTBO=8388608`,
  `BOARD_PREBUILT_DTBOIMAGE=wahoo-kernel/dtbo.img`, `AVB_ENABLE=true`,
  `RECOVERY_AS_BOOT=true` (recovery ramdisk inside `boot.img`).
- Cmdline: `console=ttyMSM0,115200,n8 earlycon=msm_serial_dm,0xc1b0000`,
  `androidboot.console=ttyMSM0`, `androidboot.dtbo_idx=12`,
  `user_debug=31 msm_rtb.filter=0x37`, `swiotlb=2048`, …
- **[VERIFY ON DEVICE]** `base=0`: header may store addresses without the
  `0x80000000` DRAM base (ABL adds it) or absolute. Unpack stock `boot.img`
  first (`avbtool`/`unpack_bootimg`), record actual fields. Don't trust offsets.

Header versions: v0 pre-A9; v1 A9; v2 A10 (adds `dtb_size/dtb_addr`);
v3/v4 A11/12 (vendor_boot split). **Taimen predates `vendor_boot`** — classic
layout: header → kernel → ramdisk → (DTB appended, `Image.gz-dtb` era),
DTBO separate partition. EDK2-msm8998 for same-generation ABLs uses
`--header_version 1`, `uefi.img.gz-dtb`, zeroed offsets — existence proof.
v2 `dtb_addr` probably ignored by taimen ABL **[UNKNOWN]**; safest = clone
stock header exactly, change only sizes/checksums.

ABL DTB pipeline: slot pick → base DTB → DTBO entry by platform/hw IDs
(`dtbo_idx=12` for taimen) → flattened, fixups (real memory size,
`/chosen` assembly, initrd bounds, vbmeta digest) → placed at `tags_addr`,
passed in `x0`. **Consequence: custom payload does not dictate the DTB —
consume ABL's `x0` DTB as authoritative**, patch a copy minimally.

AVB 2.0: `vbmeta` signed image, descriptors (hash boot/dtbo, hashtree
system/vendor, chain partitions); libavb `avb_slot_verify()`; rollback
indexes from TZ-backed storage. vbmeta flags: bit0 hashtree-disabled (1),
bit1 verification-disabled (2) → `avbtool make_vbmeta_image --flags 2`.

Locked vs unlocked: **LOCKED** verification errors fatal (red state).
**UNLOCKED** errors non-fatal (`ALLOW_VERIFICATION_ERROR`), `verifiedbootstate=orange`.
Cmdline states: `green`=locked+OEM key, `yellow`=locked+user key, `orange`=unlocked.

URLs: https://source.android.com/docs/core/architecture/bootloader/boot-image-header ·
https://source.android.com/docs/security/features/verifiedboot/avb ·
https://android.googlesource.com/platform/external/avb/+/refs/heads/master/README.md

## 4. Unlocking — practical rules (project-binding)

- Prereq: Developer options → **OEM unlocking ON** (Verizon taimen/walleye
  can never enable it — check unit variant **[VERIFY]**).
- `fastboot flashing unlock` → on-device confirm → **mandatory userdata wipe**.
- `unlock_critical`: **do not use** (only widens brick surface; boot/dtbo/
  vbmeta need standard unlock only).
- After unlock: custom `boot.img`, `fastboot boot` works; orange splash normal.
- Custom vbmeta recipes: (1) leave stock vbmeta (unlocked tolerates mismatch —
  simplest for boot-only experiments); (2) `avbtool make_vbmeta_image --flags 2`
  flashed to active slot (standard custom-ROM recipe).
- **Never relock with custom images.** Relock only after full stock factory
  flash + confirmed green boot.
- Slot hygiene: `boot`+`dtbo`+`vbmeta` same slot; check `current-slot`.

URLs: https://developers.google.com/android/images

## 5. Alternative boot paths

### 5a `fastboot boot` — recommended dev loop
Temporary RAM boot, same pipeline as slot boot, unlocked only, non-persistent.
ABL slot-bookkeeping effects **[VERIFY]**. (`fastboot boot boot-<device>.img`
is the EDK2-msm8998/U-Boot chainload pattern.)

### 5b U-Boot / EDK2 intermediate loaders
1. **Chainload as fake kernel** in boot partition (gzip binary + appended DTB,
   `mkbootimg`) — works unlocked; inherits ABL DTB patching. EDK2-msm8998 does this.
2. **Replace EDK2 in XBL** (`patchxbl.py`+`qtestsign`) — **not viable on retail
   fused taimen** (PBL rejects). Ruled out.

Mainline U-Boot: `mach-snapdragon`, `qcom_defconfig`, 8998 board DTBs exist
(cheeseburger/dumpling/sagit/Pro1/Yoshino/Miix/novago…) — **no taimen board,
no `clock-msm8998`** (`drivers/clk/qcom/` has sdm845/sm8250/sm8550…).
Serial/pinctrl-generic exist, but GCC driver-or-hack + taimen DTS needed first;
no SD slot, UFS support unproven → U-Boot value = USB gadget loading only.
EDK2-msm8998 supported devices: cheeseburger/dumpling/joan/sagit/chiron/mata/
htc_ocmdtwl — **no taimen target**; full platform port heavier than a shim.

### 5c postmarketOS on taimen
Boots mainline kernel (`linux-postmarketos-qcom-msm8998`, msm8998-mainline
fork — **not** torvalds upstream) via stock ABL + Android bootimg +
initramfs ramdisk; USB-C gadget (ECM/serial) is the bring-up console.
Proves "ABL → custom kernel+ramdisk → shell over USB gadget" on taimen itself.
Key difference for OpenBSD: no DWC3 gadget stack (OpenBSD USB host-only).

### 5d Other BSDs on MSM8998
No evidence of NetBSD/FreeBSD/OpenBSD booting taimen or any 8998 phone.
NetBSD evbarm: no Qualcomm. FreeBSD: no `sys/arm64/qcom` (ACPI laptops only).
OpenBSD has the closest FDT pieces (SC7180/X13s era) but no 8998 phone boot.
(Details + URLs in Linux report / upstream report.)

URLs: https://www.linaro.org/blog/initial-u-boot-release-for-qualcomm-platforms/ ·
https://github.com/edk2-porting/edk2-msm8998 ·
https://raw.githubusercontent.com/u-boot/u-boot/master/configs/qcom_defconfig ·
https://gitlab.com/msm8998-mainline/linux

## 6. Kernel entry expectations (ARM64 protocol + MSM8998)

Linux protocol: DTB 8-byte aligned ≤2 MiB; Image header (magic,
`text_offset`, `image_size`); entry `x0=DTB PA`, x1–x3=0, DAIF masked,
MMU off, I-cache clean, DMA quiesced; **EL2 or EL1** non-secure, all CPUs
same EL. Secondaries: `spin-table` or `psci` (`CPU_ON`).

MSM8998: DRAM `0x80000000` (bootloader fills `reg`); PSCI 1.0 `method="smc"`,
all CPUs `enable-method="psci"`; SCM separate (`qcom,scm-msm8998`).
**PSCI via SMC** (not HVC — ABL hands off at EL1 non-secure, hyp below TZ).
OpenBSD `psci.c` handles smc/hvc. ABL runs EL1 under hyp; OpenBSD
`locore.S drop_to_el1` handles EL2 too. Shim must preserve entry EL.

Reserved memory — **reuse ABL DTB, never hand-author**: generic 8998 map
(`hyp_mem@0x85800000`, `xbl_mem@0x85e00000`, `smem@0x86000000`,
`tz_mem@0x86200000` 0x2d00000, rmtfs/spss/adsp/mpss/venus/mba/slpi/gpu/wlan…)
+ taimen-specific (`ramoops@0xb0000000` 2 MiB, alt `@0xb0e00000`,
`bootloader_log@0xafffc000`, `crash_fb@0xb0200000`, easel, modem `0x8cc00000`+).
Missing carveouts in FDT = kernel allocator hands TZ/modem RAM out → hang.

URLs: https://www.kernel.org/doc/html/latest/arch/arm64/booting.html ·
https://raw.githubusercontent.com/torvalds/linux/master/arch/arm64/boot/dts/qcom/msm8998.dtsi

## 7. Debug channels without opening the device (ranked)

Stock cmdline proves UART path is hardware-real: `serial@c1b0000`
(`qcom,msm-uartdm-v1.4`, BLSP2 UART1), downstream `&uartblsp2dm1 status="ok"`.
`ramoops` 2 MiB `@0xb0000000` (record 0x20000, console 0x100000, pmsg 0x80000),
alt-ramoops `@0xb0e00000`, `bootlog@0xafffc000`.

1. **UARTDM @0xc1b0000** (best if pins reachable): **[UNKNOWN]** retail
   test-pad header/pinout — no teardown docs found. Requires teardown +
   verification; do not solder blind. Retail fuses may silence XBL/ABL UART
   while kernel earlycon works — test with stock kernel first.
2. **USB host mode**: `qcdwusb` exists in OpenBSD; OTG adapter → USB-Ethernet
   shell / mass-storage rootfs. Needs GCC/PHY/regulators (may work ABL-left-on).
   *Gadget mode* (pmOS-style): needs DWC3 peripheral driver — **doesn't exist**;
   shim gadget is a project of its own. (U-Boot chainload would give USB gadget.)
3. **ramoops round-trip**: OpenBSD has no ramoops backend; shim/kernel can log
   to `0xb0000000` (warm-reboot surviving, cold-boot lost; ABL preservation
   **[VERIFY]**). Readback needs a host-visible channel (gadget/USB host/next
   shim dump). Stock `/proc/last_kmsg` only helps stock-kernel debugging —
   worth one early test that the region survives ABL.
4. **Framebuffer**: `cont_splash_mem@0x9d600000` + `crash_fb@0xb0200000` —
   ABL leaves splash panel up; simplefb-style node could give panic-dot output
   (format/stride unknown until probed).
5. **ABL log** `0xafffc000`: copy out via kernel once any channel works;
   not host-readable directly. `fastboot getvar`/errors = only ABL-host channel.
6. **Watchdog/reset loop**: panic → reset → ABL fastboot-boots shim → dump
   preserved ramoops. Design dev loop around this from day one.

## 8. OpenBSD entry contract vs ABL (the shim gap)

- OpenBSD `efiboot/exec.c:124`: `entry(marks[MARK_END], 0, fdt)` —
  **`x0=esym`, `x1=0`, `x2=FDT`**. Linux/ABL: `x0=dtb`, x1=x2=0. Direct jump
  → kernel reads DTB addr as esym, NULL as FDT → `initarm` panic "no FDT".
- `initarm()` (`bootconfig.h`, `machdep.c`): arg0/1/2 mirror x0/x1/x2;
  kernel in 64 MiB block, KERNBASE `0xffffff8000000000`; FDT `/chosen`
  (`bootargs`, `openbsd,boothowto/bootduid/bootmac`, optional `openbsd,uefi-mmap-*`);
  EFI mmap **optional** — falls back to `/memory` + `/reserved-memory`.
  **FDT-only boot is a valid kernel path**; efiboot's UEFI services are not
  required by `initarm` itself. But efiboot also synthesizes `stdout-path`
  and GOP simple-framebuffer — a shim must do equivalent minimal fixups.
- EL: OpenBSD handles EL1 or EL2 (`drop_to_el1`). Preserve entry EL.
- **Conclusion: stock OpenBSD will not boot taimen via ABL unaided;
  an intermediate loader (shim) is mandatory.** No UEFI handoff exists to use.

## 9. Feasibility verdict + recommended shim

**Feasible via ABL + bootimg + custom shim. Not stock, not via UEFI.**

Proven pattern on this HW: unlocked ABL loads gzipped "kernel" + appended
DTB + ramdisk, patches correct taimen DTB, jumps Linux-style (EDK2-msm8998,
U-Boot chainloads on sibling 8998; pmOS mainline on taimen itself).

`boot.img` (40 MiB budget, header cloned from stock, likely v1):
- kernel field = shim, gzipped, DTB appended (so ABL pipeline succeeds)
- ramdisk field = OpenBSD `bsd.rd` ELF (ABL exposes bounds via
  `/chosen linux,initrd-start/end`)

Shim duties:
1. Save ABL `x0` DTB immediately (copy — may overlap kernel load region); parse FDT.
2. Locate ramdisk, gunzip if needed, minimal ELF loader (PT_LOAD → `p_paddr`,
   zero BSS, compute entry + esym).
3. Patch DTB copy: `/chosen/bootargs` (drop `androidboot.*`), `stdout-path`
   → `serial@c1b0000` (+`/aliases serial0`); keep `/memory` +
   `/reserved-memory` verbatim; strip `linux,initrd-*`; optional simplefb
   node once probed. **Never hand-author memory map.**
4. Early polled UARTDM @`0xc1b0000` (clock assumed ABL-on — verify) +
   ramoops log sink `@0xb0000000`.
5. Flush caches; jump `x0=esym, x1=0, x2=patched-DTB PA`, same EL.

Why shim over U-Boot/EDK2: both need GCC-8998 clock driver + taimen platform
port before probing, and still need an EFI/ESP story with no SD/UFS.
Shim (few hundred lines) reuses ABL's correct patched DTB and shares minimal
clock pokes with the eventual OpenBSD UARTDM driver.

Phased kernel work after shim first-light:
1. UARTDM console driver (`qcom,msm-uartdm`) for OpenBSD.
2. Minimal GCC-8998 clocks (UART/USB/UFS) + TLMM stub (firmware muxing first).
3. DWC3 host (`qcdwusb` exists) + QUSB2 PHY/clocks/RPM regulators → USB net/root.
4. UFS (`ufshci_fdt` exists) + QMP-UFS-PHY/regulators/ICE → userdata rootfs
   (until then ramdisk-only; 40 MiB fits gzipped `bsd.rd` **[VERIFY sizes]**).
5. Display/PMIC regulators etc. — long tail.

Risks: userdata wipe on unlock (once, unavoidable); brick via relock-with-custom,
flashing firmware partitions, critical-unlock, ARB downgrade, slot mismatch
(recoverable via fastboot if ABL intact); AVB locked-fatal vs unlocked-tolerant;
unknowns (ABL load PAs/header handling, ramoops preservation, UART clocks/pins
on retail, hyp/PSCI interaction unproven for OpenBSD).

First hardware experiments (post-authorization, in order):
1. Stock dump: `fastboot getvar all`, partitions, unpack `boot.img`/`dtbo.img`,
   save cmdline, test ramoops/`last_kmsg` across `fastboot boot` of stock kernel.
2. Dummy-payload probe: gzipped payload + appended DTB, polled-UART print of
   `x0`/cmdline/initrd bounds → confirms load PA, EL, cache state, DTB.
3. Shim v0 → stock `bsd.rd`, FDT-only entry → `initarm` output via UARTDM
   (first-light needs minimal in-kernel UARTDM printk).

## 10. Addendum — verified stock factory image (Phase C.2, offline)

Supersedes §3/§9 hypotheses where they conflict. Method: downloaded
`taimen-rp1a.201005.004.a1-factory-2f5c4987.zip`, SHA-256
`2f5c4987a8e1c29bb2843d7f7d36721d52f2eb25a0fe4c74b3590e34a06eb44f`
verified BEFORE extraction; ZIP integrity OK at both levels; flash
scripts only listed, never executed; artifacts outside git, metadata only
below (Google factory terms restrict redistribution/RE).

- Outer: nested image zip 1,737,041,591 B; `bootloader-taimen-tmz30m.img`
  37,228,544 B (matches device `TMZ30m`); radio `g8998-00034-2006052136`;
  `android-info.txt` requires board=taimen, bootloader TMZ30m,
  baseband g8998-00034-2006052136.
- Inner partition sizes: `boot.img` 41,943,040, `dtbo.img` 8,388,608,
  `vbmeta.img` 4,096, system/vendor/system_other. (Only boot/dtbo/vbmeta
  extracted for metadata; system/vendor only inventoried.)
- **`boot.img` header version 0** (unused field zero — so §3 "likely v1"
  corrected): page_size 4096, header_size 1632. Addresses are
  base-relative: kernel `0x8000`, ramdisk `0x1000000`, second `0`,
  tags `0x100`, os_version `0x1600014a`, name empty. With DRAM base
  `0x80000000` these read as the classic `0x80008000/0x81000000/0x80000100`
  **[hypothesis — ABL base addition/handling VERIFY with dummy payload]**.
- Layout (file offsets, page-aligned): header @0; kernel @4096 size
  14,986,756; ramdisk @14,991,360 size 11,637,051; second @26,632,192
  size 0; zero padding to 40 MiB.
- **Kernel payload = LZ4 frame (14,594,715 B) + appended FDT (392,041 B)**
  — i.e. `Image.lz4-dtb`. Decompressed Image 36,369,408 B, `ARM\x64` @+56,
  text_offset `0x80000`, image_size `0x2688000`. Trailing-FDT proof:
  LZ4 chunk-API `bytes_read`=14,594,715, remainder starts `d00dfeed`,
  totalsize == trailing length. No v2 `dtb_addr` field (v0 header).
- **Ramdisk = gzip → newc cpio** (22,648,832 B decompressed, clean stream).
  Contains Android initramfs — **not** a BSD rootfs; shim strategy puts
  OpenBSD `bsd.rd` ELF in this field instead (content is ABL-opaque).
- Cmdline (header): `console=ttyMSM0,115200,n8 earlycon=msm_serial_dm,
  0xc1b0000 … androidboot.dtbo_idx=12 buildvariant=user` (+hardware/swiotlb/etc).
- **`dtbo.img`**: DT-table header v0 (BE), total_size 1,111,976 (rest
  padding to 8 MiB partition), entry_size 32, **13 entries**, page 2048.
  Entry 12: id `0xa90`, rev 0, size 120,390 @991,586, valid FDT — the
  `dtbo_idx=12` selected overlay. Entries 0–5 share id `0x1bc`, 6–11
  `0x190/0x490/0x590/0x690/0x790/0x890` (other variants/revs).
- **`vbmeta.img`**: magic `AVB0`, libavb **1.0** (BE fields), auth block
  320 + aux 2,816, **algorithm 1 = SHA256_RSA2048**, hash 32 / sig 256 /
  pubkey 520, descriptors 2,248, rollback_index 0 @location 0,
  **flags 0** (verification+hashtree enabled), release `avbtool 1.1.0`.
  Header+blocks = 3,392 of the 4,096 B partition.
- Parser cross-check: `tools/bootimg_info.py` (stdlib; optional lz4 pkg)
  reproduces all figures; synthetic tests (v0/v1/v2, appended-DTB,
  truncated/bad-magic/bad-pagesize/oversized, DTBO, vbmeta) 9/9 pass.

Remaining ABL unknowns (unchanged, now sharper): final DTB PA (`tags
0x100`+base collides with kernel @`0x8000`+base — ABL must relocate),
decompressed-kernel PA vs ramdisk PA span overlap (`image_size
0x2688000` from `0x80008000` would cover `0x81000000` — placement or
relocation differs), whether ABL adds DRAM base to header addrs or uses
BoardConfig-fixed PAs, entry EL/cache state, ramoops preservation.
All require post-unlock dummy-payload probe; none blocks host shim dev.

Host-side parser-tooling note: `shell.nix` now offers optional
`python3Packages.lz4` for full LZ4 sniffing; without it the parser still
reports LZ4 magic + sizes (magic-only degradation). Synthetic tests need
only stdlib.

## Key URLs

- Qualcomm/ABL: https://worthdoingbadly.com/qcomxbl/ · https://blog.inoki.cc/2021/10/18/android-bootloader-analysis-abl-1-en/ · https://blog.quarkslab.com/analysis-of-qualcomm-secure-boot-chains.html · https://www.linaro.org/blog/initial-u-boot-release-for-qualcomm-platforms/ · https://docs.qualcomm.com/doc/80-70014-4/topic/bootloader.html
- AVB/bootimg: https://source.android.com/docs/security/features/verifiedboot/avb · https://android.googlesource.com/platform/external/avb/+/refs/heads/master/README.md · https://source.android.com/docs/core/architecture/bootloader/boot-image-header · https://source.android.com/docs/core/architecture/bootloader/dtb-images
- Taimen: https://android.googlesource.com/device/google/taimen/+/refs/heads/android10-release/BoardConfig.mk · https://android.googlesource.com/device/google/wahoo/+/refs/heads/android10-release/BoardConfig.mk · https://android.googlesource.com/kernel/msm/+/refs/heads/android-msm-wahoo-4.4-android10-release/arch/arm64/boot/dts/lge/msm8998-taimen.dtsi
- Protocol: https://www.kernel.org/doc/html/latest/arch/arm64/booting.html · https://raw.githubusercontent.com/torvalds/linux/master/arch/arm64/boot/dts/qcom/msm8998.dtsi
- Alternatives: https://github.com/edk2-porting/edk2-msm8998 · https://raw.githubusercontent.com/u-boot/u-boot/master/configs/qcom_defconfig · https://gitlab.com/msm8998-mainline/linux · https://wiki.postmarketos.org/wiki/Google_Pixel_2_XL_(google-taimen)
- OpenBSD: https://www.openbsd.org/arm64.html · `efiboot/exec.c` · `arm64/machdep.c` · `include/bootconfig.h` · `arm64/locore.S` · `dev/fdt/psci.c`
