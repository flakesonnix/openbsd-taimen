# Hardware test plan — first taimen experiments (NOT yet authorized)

Gate: explicit owner decision to unlock (userdata wipe) is required before
any step here. Until then this is a paper plan only. Build host: mireo/P53;
console: USB-C cereal debug cable @115200n8 (BLSP2 UART1 `0xc1b0000`) +
ramoops record as backup channel. Never flash firmware partitions, never
`unlock_critical`, never relock with custom images, keep stock slot (`_b`)
bootable as fallback. Iteration only via `fastboot boot` (RAM, non-persistent).

## Preconditions to verify on device (read-only first)

1. Android-side state re-check (`getprop` fingerprint/locked/green/slot) —
   note unresolved LineageOS-vs-stock discrepancy (`device/hardware-report.md`).
2. OEM-unlock toggle availability (Verizon units can never unlock).
3. Backup or sacrificial-device decision (unlock wipes userdata).

## Probe sequence (dummy payloads, vary ONE thing each)

Common: stock v0 header cloned (`tools/mkbootimg_v0.py`, page 4096,
base-relative addrs), Image-header shim stub printing tag + `x0..x3`,
CurrentEL, SCTLR, own PC, DTB magic/totalsize, `/chosen` cmdline +
initrd bounds to UARTDM + ramoops `0xb0000000`, then spin.

1. **P1 gzip** kernel field + appended stock DTB.
2. **P2 LZ4-frame** (stock-like FLG) field + appended DTB.
3. **P0 raw** field + appended DTB.
4. **P3 legacy LZ4** — expect reject (confirms frame-only).
Pass criteria: marker on UART (or ramoops dump after reset). Record measured
contract: load PA, DTB PA, EL, cache state, initrd bounds. This settles
ABL codec set, KernelLoadAddress, DTB scratch placement.

## Shim-on-device sequence (after probes)

1. Image-header shim (probe-winning codec) + raw stock `bsd.rd` ramdisk.
2. Expect: shim UARTDM banner → kernel silent (no UARTDM console driver
   yet) — judge by ramoops/shim handoff prints + watchdog reset loop.
   With `kernel/qcuartdm.c` integrated in a TAIMEN kernel build:
   expect OpenBSD autoconf on cereal cable.
3. Failure triage: no marker → codec/PA issue (back to probes);
   marker+hang → DTB/memory-map issue (compare A3 reserved-memory list);
   kernel prints then panic → driver/clock issue (GCC/BLSP next).

## Firmware safety invariants (all phases)

- `boot/dtbo/vbmeta` only ever via `fastboot boot`; stock slot untouched.
- No `flash`, `erase`, `set_active`, `oem unlock_critical`, slot changes.
- Custom vbmeta (`--flags 2`) only if a probe proves it necessary, and
  never combined with relock. Full stock factory images remain the
  recovery path while ABL is intact.
