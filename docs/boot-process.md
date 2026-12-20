# Boot process — taimen (MSM8998) and the OpenBSD entry gap

Full analysis: `research/bootloader-analysis.md`. Summary + decision here.

## Stock chain

```
QFPROM → PBL (BootROM) → SBL1 → TZ/RPM/DEVCFG/HYP + XBL (EDK2 UEFI)
       → ABL (LinuxLoader.efi) → AVB verify → Linux (x0=DTB)
```

Retail units are secure-boot fused: XBL/TZ/RPM/ABL cannot be replaced
(`qtestsign` dev-board path N/A). ABL internally is an EDK2 UEFI app, but
externally it speaks the Android bootimg protocol — **no UEFI handoff,
no ESP scan, no `BOOTAA64.EFI`**. Never flash firmware partitions, never
`unlock_critical`, never downgrade bootloader firmware (ARB brick risk).

## The entry-contract mismatch (why stock OpenBSD can't boot directly)

| | ABL/Linux gives | OpenBSD `locore0.S`/`initarm()` needs |
|---|---|---|
| x0 | DTB physical address | `esym` (end-of-loaded kernel) |
| x1 | 0 | 0 |
| x2 | 0 | FDT pointer |
| Load | `text_offset` from 2 MiB base | 2 MiB-aligned, 64 MiB block |
| EL | EL1 (ABL, under hyp) | EL1 or EL2 (`drop_to_el1`) |

Direct ABL→`bsd` jump = DTB address misread as esym, NULL FDT → `initarm` panic.

## Decision: minimal shim loader (not U-Boot, not EDK2)

Feasibility proven on this hardware class: pmOS boots a mainline kernel on
taimen via stock ABL + bootimg; EDK2-msm8998/U-Boot chainload the same way
on sibling 8998 devices. U-Boot/EDK2 ports for taimen don't exist and each
needs a GCC-8998 clock driver + platform port first — heavier than a shim.

`boot.img` (40 MiB partition, header cloned from stock — unpack and record
first **[VERIFY ON DEVICE]**):
- kernel field = Image-header shim, compressed (gzip or LZ4F — probe
  decides, A1), DTB appended (ABL pipeline succeeds)
- ramdisk field = OpenBSD `bsd.rd` ELF (bounds via ABL-patched
  `/chosen linux,initrd-start/end`)

Shim: save ABL DTB → ELF-load ramdisk kernel → patch DTB copy (bootargs,
`stdout-path`→`serial@c1b0000`, keep `/memory`+`/reserved-memory` verbatim)
→ polled UARTDM + ramoops logging → jump `x0=esym, x1=0, x2=DTB PA`.

**Never hand-author the memory map.** ABL's DTB carries the correct
taimen carveouts (tz/smem/hyp/modem/ramoops…); missing carveouts corrupt TZ RAM.

## Verified stock image facts (Phase C.2, offline — `docs/boot-shim.md`)

Factory `RP1A.201005.004.A1` archive checksum-verified; parse via
`tools/bootimg_info.py`. Stock `boot.img` is **header v0**, page 4096,
base-relative addresses (`0x8000/0x1000000/0x100`), kernel =
**LZ4 frame + 392,041 B appended FDT** (`Image.lz4-dtb`, no separate v2
DTB field), ramdisk = gzip newc-cpio. `dtbo.img` has 13 entries (idx 12
selected). Stock `vbmeta` flags 0 / SHA256_RSA2048 — locked device
verifies strictly (green). ABL load PAs/DTB scratch remain **[VERIFY]**
via post-unlock dummy payload; shim clones the v0 header.

## AVB / unlock rules (binding)

- Unlock wipes userdata (once, unavoidable). Standard unlock only.
- Unlocked: verification errors non-fatal (orange). Locked: fatal (red).
- Either keep stock `vbmeta`, or flash `--flags 2` vbmeta to the same slot.
- **Never relock with custom images.** Keep a known-good stock slot as fallback.
- Kernel work stays ramdisk-only until UFS works (raw stock `bsd.rd`
  18.93 MiB fits the 40 MiB boot partition with ~19 MiB slack — verified
  Phase C.4/C.8; shim loads the raw ELF, no gunzip in the shim);
  `fastboot boot` is the iteration loop.

## Debug channels (no device opening)

1. UARTDM `@0xc1b0000` — hardware-real (stock earlycon), retail pads **[UNKNOWN]**.
2. USB host (OTG Ethernet/storage) — needs GCC/PHY clocks; ABL-left-on may suffice.
3. ramoops `@0xb0000000` round-trip via shim dump on next boot.
4. Splash framebuffer (`cont_splash_mem`) — panic-dot output, format TBD.
5. ABL log `@0xafffc000` — kernel-readable once any channel works.

First-light target: shim v0 → `initarm` console output. Display/touch/WLAN later.
