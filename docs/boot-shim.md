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
decompressed by ABL before entry (Phase C.3/A1 verdict: arm64 kernel has
no self-decompressor stub; shipped taimen ABL expands LZ4F by elimination
though public CAF BootLib is gzip-only — codec set for payloads is
**[VERIFY by post-unlock probe P1 gzip / P2 LZ4F / P0 raw]**; shim needs no
kernel-field decompressor, but its decompressed form MUST start with a
valid arm64 Image header (@+0 code, `ARM\x64` @+56) or ABL misclassifies
it as a 32-bit kernel — device builds need an Image-header wrapper
[TODO, QEMU builds unaffected]); (3) ramdisk field is passed through compressed —
shim either gunzips `bsd.rd` (inflate needed) or we store raw ELF
(simpler, size vs 40 MiB **[VERIFY]**); (4) v0 header clone only.

**Unknowns needing hardware/dummy probe (post-unlock decision):** ABL's
actual decompressed-kernel load PA (kernel_addr+DRAM-base?) and DTB scratch
PA (`tags 0x100`+base would collide with kernel @`0x8000` — ABL must place
DTB elsewhere), ramdisk PA vs decompressed-kernel span overlap
(image_size `0x2688000` vs ramdisk `0x1000000`+base), x0 DTB final PA,
EL/cache state at entry, ramdisk-preservation. Do not assume.

## Contract gap (from Phase A)

- ABL loads bootimg → kernel field (gzip/LZ4F per probe, DTB appended) + ramdisk field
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
kernel=compressed(Image-header shim)+appended DTB, ramdisk=`bsd.rd` ELF
(raw preferred; stock arm64 `bsd.rd` raw 18.93 MiB fits 40 MiB with
~19 MiB slack per Phase C.3/A12 measurement).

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

## Phase C.4 — real OpenBSD kernel through the shim (verified in QEMU)

Stock OpenBSD 8.0 arm64 `bsd.rd` (SHA-256 `c22318df…efc` vs CDN, raw ELF
19,851,545 B in ramdisk field @`0x48000000`, QEMU-virt DTB fixture with
`/chosen linux,initrd-*` @`0x44000000`) boots **through the unmodified
C.3 shim to the installer prompt** on mireo QEMU (`virt`, cortex-a57,
EL1): `OpenBSD 8.0 (RAMDISK)`, `pluart0: console`, `agtimer0`,
`root on rd0a`, `(I)nstall, (U)pgrade, (A)utoinstall or (S)hell?`.
Full serial log: `tests/fixtures/obsd-qemu-boot.log` (86 lines).

Measured shim state at jump: `EL=1 SCTLR_EL1=0xc50838` (M=0,C=0) `DAIF=0x3c0`
(masked) — matches OpenBSD `locore0.S` assumptions (MMU/D-cache off,
2 MiB-aligned entry `block_base+0x200000`, 64 MiB block, FDT outside block
at `0x44000000`, bootargs absent→defaults). VA-segment translation:
`block_base=0x49400000`, LOAD dsts `0x49600000/0x49c00000/0x49e00000`,
`esym=0x4aabf500`. This validates the full entry ABI against a real
kernel, not just payloads. EL2-entry path (`drop_to_el1`) not yet tested.

Remaining for device (unchanged): Image-header wrapper + codec probe,
DTB copy-to-scratch + `stdout-path` patch, kernel-side `msm-uartdm`
console driver (stock GENERIC is silent on taimen UARTDM), ABL PAs.
UARTDM register evidence for that driver: Linux `msm_serial.c`
(SR@0x8, ISR@0x14, TF@0x70, NCF_TX@0x40) — see `boot/uart.c` comments.

## Phase C.5 — taimen platform integration (verified host-side)

Six targeted workstreams, built/tested on mireo, no device contact:

- **EL2 entry PASS** (`tests/el2_run.sh`, log `tests/fixtures/obsd-qemu-el2.log`):
  found+fixed a real shim bug — C frame pointer in `x29` corrupted the
  kernel's `drop_to_el1` VBAR_EL2 computation. Shim now zeroes `x29/x30`
  before the jump (also EL1-safe; filtered regression re-verified PASS).
  EL2 run additionally requires PSCI conduit `smc` in DT (taimen stock
  DTB already `method="smc"`; QEMU virt fixture is `hvc` — test-only patch).
- **Image-header variant + builder**: `boot/image_header.S` (64 B,
  `ARM\x64`=`0x644d5241` @+56, branch-to-+64 preserves x0) → `shim-image.bin`
  via Makefile; `tools/mkbootimg_v0.py --compress {none,gzip,lz4}
  --append-dtb` round-trips through `bootimg_info.py`. ABL `text_offset`
  semantics + accepted codec remain probe items (P1/P2/P0, see
  `docs/hardware-test-plan.md`).
- **Real taimen DTB analysis** (`research/taimen-dtb.md`): stock base DTB
  already carries `stdout-path="serial0"`; DTBO idx12 enables
  `serial@0c1b0000` + console pinmux, touch FTM4 live (SW49408 disabled),
  panel nodes added; ABL patches `/memory` (shipped 0/0) at runtime.
- **OpenBSD 8.0 ABI audit** (`research/openbsd80-abi.md`): shim PASS vs
  GENERIC+RAMDISK ELFs; entry-mask/span asserts added (A4-P1); GENERIC
  `bsd` also boots through shim to `root device:` prompt.
- **UARTDM kernel driver** (`kernel/qcuartdm.c`, console-only v0,
  OpenBSD-style, register-verified; NOT yet compiled against a real
  OpenBSD tree — integration steps in file header/research notes).
- **Regression suite** (`tests/run_qemu_regression.sh`): 5/5 PASS on
  mireo (host tests, build, physical, VA-tagged, real `bsd.rd` EL1).

Still gated on hardware probes: ABL load/DTB PAs, entry EL in ABL,
codec acceptance, UARTDM clock state. No unlock authorized.

## Phase C.6 — native OpenBSD kernel integration (verified build)

OpenBSD 8.0 arm64 VM on mireo (`tools/vm/build-openbsd-vm.sh`,
autoinstall, serial+ssh access) builds a **TAIMEN kernel with the
qcuartdm driver linked in**: `bsd` 15,854,296 B, SHA256
`dae0ca5e…f25ef8`, `qcuartdm_fdt.o` present. Repo artifacts
(`kernel/TAIMEN`, `kernel/qcuartdm.c`, `patches/0001-qcuartdm-driver.patch`)
rebuilt end-to-end by lead after A4 config fixes (drop `DDB`, add
`SOCKET_SPLICE`, keep consinit-probed UARTs+simplefb/wsdisplay) and the
A6-H1 fix (attach resolves stdout-path itself; `stdout_node` is `int`,
cast from `fdt_find_cons`'s `void*`). Patch applies clean to pristine
8.0 (`git apply --check` verified). Early-console placement:
`research/early-console.md` (consinit slot #9); FDT/stdout-path checker:
`tools/check_taimen_fdt.py` (stock base DTB PASS except UART
`disabled` — DTBO frag106 enables it); review: `research/c6-review.md`.

Not yet done: TAIMEN bsd boot-tested on QEMU virt (pluart path) or
taimen (needs probe/unlock decision); tty wedge for UARTDM;
GCC/TLMM clocks (UART clock still assumed firmware-on).

## Phase C.7 — first TAIMEN kernel boot (verified in QEMU)

Own TAIMEN `bsd` (15,854,296 B, SHA256 `8975d828…23db`, built in the
OpenBSD VM from repo `kernel/TAIMEN` + `kernel/qcuartdm.c`) boots through
the shim on QEMU `virt` to the `root device:` prompt — expected terminal
state for the generic-root TAIMEN config (no embedded rd image yet;
installer prompt requires stock `bsd.rd` as in C.4). Log:
`tests/fixtures/taimen-qemu-boot.log`. `qcuartdm` logs zero lines on
virt DTB (no UARTDM node — clean skip, no panic), PL011 console as
intended. This is kernel-integration proof, **not** a UARTDM hardware
test (QEMU has no MSM UARTDM).

Also resolved in C.7: `fdt_find_cons()` cast audit
(`research/fdt-cons-audit.md`) — return value is an internal node
pointer, `stdout_node` (int OF handle) is set as side effect; driver
now uses the return only as success flag. Patch regenerated and
VM-rebuilt (this C.7 binary includes the fix).

## Phase C.8 — TAIMEN RAMDISK boot (verified: EL1 + EL2 + interactive)

Own kernel + own ramdisk system through the shim to the installer:

- `kernel/TAIMENRD` (TAIMEN + `config bsd root on rd0a swap on rd0b`;
  an earlier `dump on rd0b` clause broke root mounting → prompt, removed)
  builds in the OpenBSD VM; `rdsetroot` embeds the stock-derived
  `mr.fs` (12,582,912 B, extracted from stock `bsd.rd`, FFS-verified)
  in place. Artifact: 15,854,272 B, SHA256
  `d7e82520d8a7f4c455e80d88cffad185a06ee0edbc5c1787d0569e745fcdc072`
  (predecessor `01bd514d…` kept as `bsd.rd.taimen.old-01bd514d`).
- EL1 QEMU boot → `OpenBSD 8.0 (TAIMENRD) #0`, `root on rd0a`,
  installer prompt (`tests/fixtures/taimenrd-qemu-boot.log`);
  EL2 likewise (`taimenrd-qemu-el2.log`); interactive expect session
  reaches shell + `halt -p` powerdown (`taimenrd-expect.log`).
- Helpers: `tools/extract_mrfs.py`, `tools/check_kernel_elf.py`
  (`--require-rd` PASS 8/8), `tools/make_virt_fixture.py`,
  `tools/check_taimen_fdt.py`, `tests/run_taimenrd_boot.sh`,
  `tests/taimenrd_expect.py`, `tests/el2_taimenrd_run.sh`,
  `tests/build_bootimg_e2e.sh`. Host tests now 33.
- Still open (hardware-gated): ABL probe, UARTDM on real hardware
  (attach-tested only against fake nodes — see
  `research/uartdm-attach-test.md`: stdout-pointing UARTDM on wrong
  window hangs in unbounded cnputc spin), GCC clocks/TLMM (C.9).

## Phase C.9 — Qualcomm clocks/pins/UARTDM tty (built, QEMU-boot-verified)

50-agent round + lead integration. Kernel now carries:

- `qc8998gcc` (GCC MSM8998): stage-2 RCG programming for BLSP UART
  sources (Linux table-verified), hashed factory clock-ID translation
  (`0x1e1965a3`→69 UART2-apps, `0x8f283c1d`→54, `0xc3298bd7`→53,
  `0x8caa5b4f`→37), dummy-enable elsewhere. NOTE device name must not
  end in a digit (config(8) `getdevbase`) — hence `qc*8998` names.
- `qc8998tlmm` (TLMM): 150-GPIO controller + pinctrl for
  `blsp_uart8_a` console pins, interrupts (KPSS target=3).
- `qcuartdm` tty wedge: cdevsw/termios, IRQ RX + polled TX fallback,
  bounded polls (100k), 115200 only via firmware CSR until GCC rates
  are trusted; early console unchanged (`research/c9-tty-review.md`).
- Shim: VA-mode DTB copy-to-scratch + stdout-path patch (physical
  mode unchanged, QEMU fixtures still pass).
- Patches apply sequentially 0001→0005 on pristine 8.0
  (`tools/verify_patches.sh`); TAIMEN/TAIMENRD gained
  `qc8998gcc*`/`qc8998tlmm* … early 1` (attach-order load-bearing).

VM build with final repo artifacts PASS: `bsd.rd.taimen` 15,857,249 B,
SHA256 `48afe99a…2b98c`; EL1 shim boot → installer PASS
(`tests/fixtures/taimenrd-c9-boot.log`), drivers correctly absent on
virt DTB. Host tests 33+. Next: ABL probes (unlock decision), GCC
clock programming on HW, USB host (DWC3 compat patch 0004 ready).

## Phase C.11 — pre-unlock engineering (verified host-side)

- UARTDM now calls `clock_enable_all()` at attach (GCC provider,
  hashed-ID translated); early console before autoconf still relies
  on firmware clocks (provider not yet registered — documented).
- Shim VA placement now parses `/memory` + `/reserved-memory`
  `no-map` ranges and searches for a disjoint 2 MiB-aligned 64 MiB
  block; on QEMU virt (no reserved ranges) placement is unchanged
  (cases 3+4 re-PASS). Shim also pokes GCC BLSP2 UART2 + AHB-vote +
  ROOT_EN before jump when a GCC node is present in DTB (no-op on
  QEMU) — `research/usb-c-serial.md` F1–F16 covers failure modes.
- GCC ROOT_EN split-refcount unified (SRC + gated share one count);
  baud tolerance truncation fixed (76800 no longer programs).
- Recovery dry-run PASS host-side; backup remains owner-side 0/50.
- Recommendation remains **NO-GO** for unlock (ABL probes pending).
  Details: `docs/c10-hardware-preflight.md`, `docs/uartdm-bringup.md`.

## Phase C.12 — serial-free bring-up (USB gadget path)

No Cereal/UART/SBU prerequisite: first hardware boot debug channel
is USB CDC ACM over a normal USB-C cable.

- OpenBSD 8.0 has **no** USB device-mode framework (host-only);
  `kernel/qcdwc3dev.c` is a new minimal polled DWC3 peripheral
  driver (EP0 enumeration + CDC ACM tty, HS-only, bounded waits,
  `dr_mode=peripheral` gate so xHCI host keeps the node otherwise).
  Descriptors byte-verified (`tests/test_cdc_acm_desc.py`); EP
  mapping phys OUT4/IN5/NOTIFY3, DALEPENA RMW, line-coding length
  gate, TX ring offsets — all review-fixed (G6).
- QEMU 11.1.2 cannot emulate DWC3 peripheral (Versal wrapper is
  host xHCI) — validation is host descriptor/protocol tests +
  clean-skip on virt + VM build. **HW-unverified.**
- Shim: reserved-memory-aware placement + GCC poke (C.11) plus
  ramoops diagnostic record (warm-reset only, guarded writes).
- Framebuffer fallback ladder FB0–FB2 documented
  (`research/c12-framebuffer.md`); USB networking (ECM) planned,
  SSH via `192.168.77.2` after NET2 (`docs/usb-networking.md`).
- Final artifact: `bsd.rd.taimen` 15,860,051 B, SHA256
  `73155983…4840`; EL1 QEMU boot PASS
  (`tests/fixtures/taimenrd-c12-boot.log`).
- Docs: `docs/serial-free-bringup.md`, `docs/msm8998-usb-device-mode.md`,
  `docs/usb-cdc-acm.md`, `docs/usb-networking.md`,
  `docs/usb-debugging.md`, `docs/serial-free-hardware-test.md`.
  Cereal/UARTDM remain optional fallback only.
- Unlock remains NO-GO (backup 0/50, ABL probes pending).

## Phase C.3 implementation status (15-agent parallel build, verified)

Host prototype built with `aarch64-none-elf-` GCC (nixpkgs
`gcc-arm-embedded` is AArch32-only — do not use) **on mireo** (NixOS host,
see `boot/README.md`), QEMU `virt` (cortex-a57, PL011) end-to-end:

- `boot/entry.S` — Linux-protocol entry, saves DTB, own stack, EL preserved.
- `boot/shim_main.c` — FDT validate/walk (`/chosen` initrd bounds, bootargs),
  in-place bootargs patch to OpenBSD form `"bsd"`, ELF64 PT_LOAD loader with
  ABL-style destination translation, overlap die-spins, `dc civac`+
  `ic ialluis`+`dsb/isb`, `msr daifset`, jump `x0=esym,x1=0,x2=dtb` same EL.
- `boot/uart.{c,h}` — polled PL011 (QEMU) and UARTDM (taimen, registers
  verified vs Linux `msm_serial.c`: SR@0x8 TX_READY, ISR@0x14, TF@0x70,
  NCF_TX@0x40; firmware clock/baud assumed) behind one API.
- Host tools: `tools/bootimg_info.py`, `tools/mkbootimg_v0.py` (v0 builder),
  `tools/fdt_check.py`, `tools/memcheck.py`, `tools/qemu_harness.sh`;
  tests `tests/test_bootimg_info.py` + `tests/test_negative.py` (24 pass).

Verified QEMU runs (mireo): physical payload →
`PAYLOAD-ALIVE x0=esym x2=dtb`; VA-tagged OpenBSD-layout payload
(`p_paddr=0xffffff8000200000`) → load-block translation exact
(`dst = block_base + 0x200000`, entry PA correct). REAL OpenBSD ELF loads
via `dst = block_base + (p_paddr & 0x7fffffffff)` (efiboot LOADADDR);
`block_base` = 2 MiB-aligned after ramdisk/DTB ends (FDT outside block).

**Known gaps before device use (do not skip):** (1) Image-header wrapper
for ABL payload classification (above); (2) kernel-field encoding choice
by probe P1/P2/P0; (3) DTB copy-to-scratch + `stdout-path`/`serial0`
patch (shim currently patches ABL DTB in place, bootargs only — stock
GENERIC has no UARTDM console anyway, kernel `msm-uartdm` driver needed);
(4) ABL load PAs/EL/cache state; (5) `bsd.rd` payload build (OpenBSD VM;
raw stock `bsd.rd` 18.93 MiB fits, TAIMEN config from RAMDISK).
