# Device Tree — taimen strategy

## Sources (priority order)

1. **ABL-provided DTB at runtime** (authoritative): ABL applies DTBO overlay
   (`dtbo_idx=12` expected), patches memory/cmdline/initrd, passes in `x0`.
   The shim consumes this verbatim (see `docs/boot-process.md`). Never hand-author
   `/memory` or `/reserved-memory` — missing carveouts corrupt TZ/modem RAM.
2. **Downstream wahoo DTS** (porting template): `msm8998-mainline/linux`
   branch `taimen/stable` (`msm8998-google-taimen.dts` 13 lines +
   `msm8998-google-wahoo.dtsi` 363 lines) and `calebccff/linux-wahoo`
   `taimen-5.10-panel` (521-line wahoo.dtsi + `panel-lg-sw43402.c`).
   **Not in torvalds/linux** — do not cherry-pick from upstream.
3. **Upstream SoC/PMIC dtsi** (node inventory/compatibles):
   `msm8998.dtsi`, `pm8998.dtsi`, `pm8005.dtsi`, `pmi8998.dtsi`, `msm8998-mtp.dts`.
4. **Android wahoo 4.4 DT** (data source for rails/pins/panel/battery/power):
   `arch/arm64/boot/dts/lge/msm8998-taimen*.dtsi`, `overlay-taimen-rev-*.dts`
   (rev selects touch/panel variants), `dsi-panel-sw*.dtsi`, `lge_blt35_*3620mah.dtsi`.

## What ABL gives us (to confirm on device, Phase C/D)

- Flattened base+overlay tree at `tags_addr`, `x0` pointer, `androidboot.*`
  cmdline in `/chosen`, `linux,initrd-start/end`, real RAM size, carveouts
  (incl. taimen `ramoops@0xb0000000`, `bootloader_log@0xafffc000`,
  modem @`0x8cc00000`+ — downstream `msm8998-taimen.dtsi`).
- Shim patch list (copy, then minimal edits): `/chosen/bootargs`
  (strip `androidboot.*`), `stdout-path`→`serial@c1b0000` + `/aliases serial0`
  (ABL DT for wahoo downstream lacks console alias — shim adds it),
  keep `/memory`+`/reserved-memory`, strip `linux,initrd-*` after load,
  optional simple-framebuffer node once splash format probed.

## Known DT gaps / fixes needed for OpenBSD

- **Console:** downstream wahoo enables neither `blsp2_uart1` nor `serial0`
  alias/`stdout-path` (BT takes `blsp1_uart3`). Shim/OpenBSD DT must add
  `serial0=&blsp2_uart1`, `stdout-path="serial0:115200n8"`; verify
  `uart_console_active` pinmux vs Android `taimen-pinctrl.dtsi`.
- **USB:** downstream forces HS-peripheral (`qusb2phy` only, SS PHY dropped).
  OpenBSD host-mode decision needs GCC/QMP/QUSB2 clocks+regulators first.
- **Reserved memory:** sizes differ Android vs downstream wahoo
  (`0x8cc00000/0x94400000/0x94900000/0x94b00000` overrides) — trust ABL DTB.
- **Touch/panel variant by rev:** DTBO overlays select STM-FTM4 vs SW49408
  touch and sw43402 vs sw49408 panel (+DCS vs WLED backlight). DT must carry
  both; driver binds by compatible.
- **Absent upstream (must not assume):** ICC nodes, RPMh/cmd-db, CAMSS 8998,
  SLIMbus audio, Type-C/pdphy, FG/battery nodes, panel/touch/camera nodes.

## OpenBSD-side DT handling

- Match semantics: `OF_is_compatible()` accepts fallback strings anywhere in
  the list — many upstream drivers *match* 8998 nodes by fallback while the
  load-bearing providers (GCC, TLMM, QUP, PHYs, RPM regulators) are absent.
  See `research/upstream-openbsd.md` table. Match ≠ works.
- `initarm()` falls back to `/memory`+`/reserved-memory` when no EFI mmap —
  FDT-only boot path exists; efiboot's synthesized `stdout-path`/GOP-fb must
  be replicated by the shim.
- Collect on device (read-only): `/proc/device-tree/compatible`, `/model`,
  `/sys/firmware/fdt` dump if permitted; save sanitized copy under
  `device/device-tree/` (no serials/IDs). DTBO `dtbo_idx` expected 12.
