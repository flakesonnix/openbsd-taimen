# taimen Boot Shim — design spec (Phase E, not yet implemented)

Goal: smallest testable ARM64 loader that turns ABL's Android-bootimg
handoff into OpenBSD/arm64's entry contract. Developed/tested on the P53
(QEMU + offline boot.img analysis) before any device contact beyond
read-only diagnostics. Kernel experiments on {taimen} only after an
explicit unlock decision (wipe) — see `docs/boot-process.md`.

## Verified from stock factory image (Phase C.2, offline)

Archive `taimen-rp1a.201005.004.a1-factory-2f5c4987.zip` SHA-256 verified
exactly (`2f5c4987…06eb44f`), both ZIP levels pass integrity test. Outer:
`image-taimen-….zip` (1.74 GB), `bootloader-…-tmz30m.img` (37 MB — matches
device `ro.bootloader=TMZ30m`), `radio-…g8998-00034….img`, flash scripts
**listed only, never executed**. Inner: `boot.img` 41943040,
`dtbo.img` 8388608, `vbmeta.img` 4096, system/vendor/other. Artifacts kept
outside git (`/tmp/opencode/taimen-factory/`); only metadata documented
(Google factory terms restrict redistribution/RE — see roadmap).

Stock `boot.img` (parser: `tools/bootimg_info.py`, tests: `tests/`):

| Field | Verified value |
|---|---|
| Header | **v0** (no version/ext fields), page 4096, header 1632 B @file 0 |
| kernel | @4096, **14,986,756 B = LZ4 frame 14,594,715 + appended FDT 392,041** (`d00dfeed`, totalsize == trailing) |
| ramdisk | @14,991,360, 11,637,051 B **gzip → newc-cpio 22,648,832 B** |
| second | size 0 @26,632,192; file padded to 40 MiB partition |
| addrs | kernel `0x8000`, ramdisk `0x1000000`, second `0`, tags `0x100`, os_version `0x1600014a` — **base-relative** (BoardConfig base 0; DRAM base `0x80000000` presumably added by ABL — hypothesis) |
| kernel Image | decompressed 36,369,408 B, `ARM\x64`, text_offset `0x80000`, image_size `0x2688000` |
| cmdline | `console=ttyMSM0,115200,n8 earlycon=msm_serial_dm,0xc1b0000 … androidboot.dtbo_idx=12 …` |

`dtbo.img`: DT table v0, total 1,111,976 B valid (+padding to 8 MiB),
**13 entries** idx0–12, entry 12 = id `0xa90` size 120,390 @991,586 —
selected by `dtbo_idx=12`. `vbmeta.img`: `AVB0`, libavb 1.0,
auth 320 + aux 2816, **algorithm 1 (SHA256_RSA2048)**, hash 32/sig 256/
pubkey 520, descriptors 2248, rollback_index 0, **flags 0** (verification on).

**Shim design changes:** (1) kernel field needs appended valid DTB in our
payload too (ABL pipeline consumes it; use stock base DTB copy as donor
pattern — metadata above proves the mechanism); (2) shim itself is
LZ4-decompressed by ABL before entry, so shim needs **no LZ4** — but keep
tooling LZ4-aware; (3) ramdisk field is passed through compressed —
shim either gunzips `bsd.rd` (inflate needed) or we store raw ELF
(simpler, size vs 40 MiB **[VERIFY]**); (4) v0 header clone only.

**Unknowns needing hardware/dummy probe (post-unlock decision):** ABL's
actual decompressed-kernel load PA (kernel_addr+DRAM-base?) and DTB scratch
PA (`tags 0x100`+base would collide with kernel @`0x8000` — ABL must place
DTB elsewhere), ramdisk PA vs decompressed-kernel span overlap
(image_size `0x2688000` vs ramdisk `0x1000000`+base), x0 DTB final PA,
EL/cache state at entry, ramdisk-preservation. Do not assume.

## Contract gap (from Phase A)

- ABL loads bootimg → kernel field (gzipped, DTB appended) + ramdisk field
  → patches taimen DTB (memory, `/chosen` cmdline, initrd bounds,
  `androidboot.dtbo_idx`) → jumps `x0=DTB PA, x1=x2=x3=0`, EL1, MMU off.
- OpenBSD `locore0.S`→`initarm()` needs `x0=esym, x1=0, x2=FDT`, 2 MiB-aligned
  load in 64 MiB block, EL1 or EL2. Direct jump panics (`no FDT`).
- Stock bootimg to clone: build `RP1A.201005.004.A1` (6934943) factory image
  `boot.img` (identify header_version/addresses/sizes first — Phase E step 1).

## Shim responsibilities (v0)

1. Save ABL DTB (`x0`) to scratch RAM immediately (load region may overlap).
2. Locate OpenBSD ELF in ramdisk field (`/chosen linux,initrd-start/end`,
   fallback: header-derived PA); gunzip if needed.
3. Minimal ELF loader: PT_LOAD → `p_paddr`, zero BSS, compute entry + esym.
4. Patch DTB copy: `/chosen/bootargs` (drop `androidboot.*`), `stdout-path`
   + `/aliases serial0` → `serial@c1b0000`; keep `/memory` + `/reserved-memory`
   **verbatim** (never hand-author; MemTotal 3749956 kB already excludes carveouts).
5. Polled UARTDM output @`0xc1b0000` (assume ABL-left clock on — verify) +
   ramoops log sink @`0xb0000000` (warm-reboot survival **[VERIFY]**).
6. Cache flush; jump `x0=esym, x1=0, x2=patched-DTB PA`, same EL as entered.

Image layout: `boot.img` header cloned from stock (likely v1) →
kernel=gzipped shim+appended DTB, ramdisk=`bsd.rd` ELF. Budget 40 MiB
boot partition **[VERIFY bsd.rd gzipped size]**.

## Test strategy (host-side first)

- Unit: bootimg header parser vs stock `boot.img` fields; ELF loader vs
  synthetic ELF (QEMU `virt`); DTB patcher vs ABL DTB fixture (no PII).
- QEMU: run shim→dummy payload printing `x0`/EL/initrd bounds under
  `qemu-system-aarch64 virt` to validate ELF/DTB logic before hardware.
- Hardware (post-unlock decision only): `fastboot boot` dummy payload →
  shim v0 → `initarm` serial output. Never flash firmware partitions;
  keep stock slot (`_b` currently active) as fallback.

## Non-goals for v0

No UEFI, no U-Boot/EDK2 replacement, no storage/USB drivers, no display.
Shim shares minimal UARTDM pokes with the later in-kernel `msm-uartdm` driver.
