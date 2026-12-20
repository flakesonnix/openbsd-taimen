# LG SW49408 SPI touch — scoping plan (research only, no code)

Status: **READ-ONLY research.** Owns only this file. Task 14/50.
Question: can the rev-variant LG SW49408 SPI touch controller be driven
for OpenBSD/taimen, what is actually known about its SPI protocol, and
what must exist first?

Sources: in-repo `research/taimen-dtb.md` (factory RP1A.201005.004.A1
DTB/DTBO idx12, host extraction — no blobs committed),
`research/linux-references.md` (Phase C.5 desk research),
`research/upstream-openbsd.md`, `docs/{hardware,device-tree,driver-matrix}.md`,
`kernel/stmfts8998.c` (existing FTM4 v0), and — fetched 2026-12-20 —
the Android wahoo 4.4 kernel tree at
`android.googlesource.com/kernel/msm` branch
`android-msm-wahoo-4.4-android10-qpr2`
(`?format=JSON` dir listings, `?format=TEXT` base64 file bodies;
fetched copies under `/tmp/opencode/sw49408/` on this host, not in repo).
Unverified-on-device items are marked **[VERIFY ON DEVICE]**.

## 0. Correction to the task premise — read first

The premise "command set NOT in any public source found" is **false
as stated**, and this plan corrects it with evidence (§3–§4):

- **True:** no *mainline/upstream* Linux driver for `lge,sw49408`
  exists. C.5 research (`research/linux-references.md:117-119`):
  upstream `drivers/input/touchscreen/stmfts.c` binds only
  `st,stmfts`; for SW49408 "no driver found". That finding stands —
  it was a search of *upstream/downstream-mainline* trees.
- **False if read broadly:** the register/SPI command set **is**
  present in a public source — the Android *vendor* driver
  (`drivers/input/touchscreen/lge/lgsic/touch_sw49408{,_abt}.c/.h`,
  3,404 + 1,463 lines) in the public wahoo 4.4 googlesource tree.
  It is defined only as code/constants in vendor C, **not** as a
  standalone datasheet or prose protocol spec; no datasheet was
  found in any source checked for this plan (mainline, downstream
  msm8998 forks, OpenBSD, Android googlesource listings above).
  Do not cite "no public source" for the protocol — cite "no
  upstream driver, no datasheet; protocol recoverable only from
  Android vendor code". **[Status: datasheet existence globally
  UNKNOWN — absence here means not-found-in-checked-sources.]**

## 1. Variant selection: both chips in DT, one bus live per rev

### 1.1 Factory DTBO idx12 (the unit class analysed in C.5)

`research/taimen-dtb.md:216-228` (§7c, sequential libfdt-order merge
of base DTB + DTBO idx12, fragment order assumed — ABL apply order
**[VERIFY]**, §9.2 there):

| fragment | node | effect |
|---|---|---|
| 46 | `/soc/i2c@c179000` + child `ftm4_fts@49` (`stm,ftm4_fts`, ok) | FTM4 touch added; controller disabled at that point |
| 47 | `/soc/spi@c179000` (`qcom,spi-qup-v2`, ok) + child `sw49408` (`lge,sw49408`, ok) | SW49408 touch added |
| 111 | `/soc/i2c@c179000` | `status="ok"` — **I2C live** |
| 113 | `/soc/spi@c179000` | `status="disabled"` — **SPI dead, child present** |

Merged result for idx12: **STM FTM4 on I2C5 live; SW49408 on SPI5
present but disabled.** Selection is by *parent-bus status*, both
nodes must survive into the runtime DTB (`research/taimen-dtb.md:318-321`
§8: stripping the "unused" variant breaks the other population;
which chip a given unit has is panel-ID/rev state, not DT —
ibid. §9.3).

### 1.2 Android source overlays (same pattern, per-rev)

`arch/arm64/boot/dts/lge/overlay-taimen-rev-{0,1_0,a,b,c,d,e}.dts`,
all including `msm8998-taimen.dtsi:23` → `...-touch.dtsi`, which
includes both `...-touch-stm-ftm4.dtsi` and
`...-touch-sic-sw49408.dtsi`:

- Base includes: FTM4 dtsi sets `i2c_5 status="disabled"`;
  SW49408 dtsi sets `spi@c179000 status="ok"` — i.e. the
  *default* (rev-0 overlay, which touches neither bus) is
  **SW49408-SPI live, FTM4-I2C disabled**.
- rev-`1_0`, `a`, `b`, `c`, `d`, `e` overlays each set
  `&i2c_5 status="ok"` + `&spi_5 status="disabled"` —
  **FTM4 live** (rev-a/e also change `stm,firmware_name`).

So 6 of 7 source rev overlays select FTM4; only rev-0 selects
SW49408. Which overlay name corresponds to factory DTBO idx12 is
**[UNKNOWN]** (idx12's merged outcome matches the FTM4 pattern,
§1.1). Repo summaries agree: rev-dependent touch, detect both
(`docs/hardware.md:65-66`, `docs/device-tree.md:42-44`,
`docs/driver-matrix.md:46`).

### 1.3 Same silicon block, same pins — either way

Both variants occupy **BLSP1 QUP5 @ `0xc179000`** — as
`i2c@c179000` (FTM4) or `spi@c179000` (SW49408) — and share the
same hard pins: reset TLMM **gpio89**, touch IRQ TLMM **gpio125**
(FTM4 dtsi `:51,62`; SW49408 dtsi `:62-63`). A QUP5 controller
driver therefore proves the address/clock/pin plumbing for the
other variant too; only the bus mode differs. **[VERIFY]** that
ABL leaves the *selected* QUP5 powered/configured at handoff —
same open question `kernel/stmfts8998.c:51-65` records for FTM4.

## 2. OpenBSD prerequisites (both variants blocked here first)

Neither bus exists on OpenBSD for MSM8998 today: no QUPv2
I2C/SPI/BAM driver (`research/upstream-openbsd.md:86,136-137`;
`docs/driver-matrix.md:30` — QUPv2 I2C+SPI+BAM = "L", order M4/M6,
"blocks touch/codec/charger"). GENI `qciic` does not match
`qcom,i2c-qup-v2.2.1` / `qcom,spi-qup-v2`. Touch (M6) additionally
needs, in both builds: GCC clocks for BLSP1 QUP5, TLMM pinctrl/GPIO
(gpio89/125 + `spi_ts_active/suspend` or `ts_active/suspend` pin
sets — pin lists in `msm8998-taimen-pinctrl.dtsi`, not fetched
here **[VERIFY]**), and whatever rails ABL leaves on (§4.4).

## 3. What public evidence exists (Android wahoo 4.4, fetched)

Branch `android-msm-wahoo-4.4-android10-qpr2`, tree
`drivers/input/touchscreen/` (id `5ae8f160…`), subtrees `lge/` and
`stm/`. Relevant file list (line counts from fetched bodies):

`drivers/input/touchscreen/lge/` (generic LGE touch core):
`Kconfig`, `Makefile`, `touch_core.c` (874) / `.h`,
`touch_core_sysfs.c`, `touch_common.c/.h`, `touch_model.c`
(DT property parsing), `touch_hwif.c/.h` (bus abstraction +
power/GPIO helpers), `touch_i2c.c/.h`, `touch_spi.c` (279) / `.h`,
`touch_notify.c`.

`drivers/input/touchscreen/lge/lgsic/` (SW49408 chip driver):
`Kconfig`, `Makefile`, `touch_sw49408.c` (**3,404**),
`touch_sw49408.h` (618), `touch_sw49408_abt.c` (**1,463**) / `.h`
(231; ABT debug/TCP tooling + register helpers),
`touch_sw49408_asc.c` (602) / `.h` (104; auto-sensitivity — **not
in Makefile, not compiled in this branch**),
`touch_sw49408_prd.c` (2,267) / `.h` (139; production-test, built
only under separate `CONFIG_LGE_TOUCH_LGSIC_SW49408_PRD`),
`touch_filter.c/.h` (133; build line commented out).

Build wiring: `lgsic/Makefile:10` `sw49408.o = touch_sw49408.o +
touch_sw49408_abt.o`; `arch/arm64/configs/wahoo_defconfig:380-382`
builds **both** touch drivers as modules
(`CONFIG_LGE_TOUCH_CORE=m`, `CONFIG_LGE_TOUCH_LGSIC_SW49408=m`,
`CONFIG_TOUCHSCREEN_FTM4=m`).

`drivers/input/touchscreen/stm/`: `ftm4_ts.c` (2,566) / `.h` (558),
`ftm4_fwu.c`, `ftm4_pdc.c`, `Kconfig`, `Makefile` (for §6).

DT: `arch/arm64/boot/dts/lge/msm8998-taimen-touch{,-stm-ftm4,-sic-sw49408}.dtsi`
+ 7 rev overlays (file:line cites below are against fetched copies;
SW49408 dtsi = `dts-sw49408.dtsi` in host /tmp).

## 4. SW49408 SPI protocol — known from vendor code, unknown as spec

### 4.1 Transport parameters (vendor driver `touch_sw49408.c:3370-3376`,
hwif table; registration at `:3379-3391`)

- `compatible = "lge,sw49408"` (MATCH_NAME, `:3362-3365`);
  SPI mode **0**, **8 bits/word**, driver `max_freq = 25 MHz` —
  but DT caps controller *and* child at 40 MHz (SW49408 dtsi
  `:27,:56`). Effective rate on Android = min(driver, DT, QUP
  quirks) **[VERIFY]**; start OpenBSD at ≤25 MHz.
- DT child `reg = <1>` (dtsi `:51`) **vs** vendor probe hardcoding
  `spi->chip_select = 0` (`touch_spi.c`, `touch_spi_probe`).
  Contradiction — **[VERIFY ON DEVICE]** which CS the QUP5
  routing actually uses; do not trust either source alone.
- Controller node (dtsi `:14-41`): `qcom,spi-qup-v2`, reg
  `0xc179000/0x600` + BAM `0xc144000/0x25000`, IRQs SPI99 + BAM238,
  `qcom,use-bam=1` (pipes 14/15), clocks `clk_gcc_blsp1_ahb_clk` +
  `clk_gcc_blsp1_qup5_spi_apps_clk`. OpenBSD QUP-SPI must decide
  PIO-first vs BAM (§2) — vendor `touch_spi.c` uses plain
  `spi_sync` single/multi-transfer messages (`cs_change` between
  segments except last), i.e. the *chip* protocol needs no BAM.
- Child DT (dtsi `:49-85`): IRQ TLMM125 `interrupts=<125 0x2008>`,
  `irqflags=<2>`; reset gpio89; pinctrl `ts_reset_{active,suspend1}`
  + `ts_int_{active,suspend1}`; caps `max_x=1439 max_y=2879`
  (panel 1440×2880), `max_pressure=0xff`, `max_id=10`,
  `hw_reset_delay=90` ms, `sw_reset_delay=10` ms; `use_lpwg=1`;
  ASC thresholds.

### 4.2 Framing (the actual wire protocol, from code)

All register traffic is 16-bit-addressed, multi-byte values are
transferred as host u32/u16 memory images (`memcpy` — on the
ARM64 Android build that is little-endian; chip byte order
**[VERIFY]** by reading a known field, §5 step 2). A per-chip
`spi_lock` mutex serialises every transfer. Buffer caps:
single read/write 64 KiB, multi-segment ≤15 × ≤1 KiB/segment
(`touch_hwif.h`). `R_HEADER_SIZE=6`, `W_HEADER_SIZE=2`
(`touch_sw49408.h:194-195`).

| op | header bytes | payload |
|---|---|---|
| write (`sw49408_reg_write`, `touch_sw49408.c:213-233`) | `b0 = 0x40 \| ((addr>>8)&0xf)`, `b1 = addr&0xff` (2 B) | `size` bytes verbatim |
| read (`sw49408_reg_read`, `:177-211`) | `b0 = (size>4 ? 0x20 : 0x00) \| ((addr>>8)&0xf)`, `b1 = addr&0xff`, `b2..b5 = 0` (6 B) | full-duplex `6+size` B in one transfer; payload = `rx[6..]` |
| multi-read (xfer path, `:90-160`) | like read, but opcode `0x10`/`0x30` (≤4 B / >4 B) when `0xC00 ≤ addr ≤ 0xEFF` ("command window"), else `0x00`/`0x20`; command-window reads **pad TX to 18 B** (`:119-120` addr window) | segments concatenated; payload per segment after 6 B skip |

Unknowns *within* the known framing: the 6 RX header bytes are
**discarded unchecked** by vendor code — any status/error/echo
encoding there is **[UNKNOWN]** (no CRC or error check exists in
the porting source). No inter-transfer delay, CS setup/hold, or
`cs_change` timing requirement is documented **[UNKNOWN]** —
assume QUP defaults conservative, measure on device (§7).

### 4.3 Register map: half fixed, half firmware-loaded

Fixed addresses (`touch_sw49408.h`): `info_ptr_addr=0x43` (u32 →
low 12 bits = chip-info addr, bits 12–23 = reg-info addr);
`tc_ic_status=0x200`, `tc_status=0x201`; bootloader/SPI regs
`SPI_RST_CTL=0xFE0`, `SPI_CLK_CTL=0xFE1`, `SPI_OSC_CTL=0xFE2`,
`SERIAL_I2C_EN=0xFE5`, `SPI_TATTN_OPT=0xFF3`, `SPI_FAULT_TYPE=0xFF4`,
`rst_cnt_addr=0xFF5`, `SPI_ERROR_ST=0x021`, `spr_rst_ctl=0x006`,
`spr_boot_ctl=0x00F`, `spr_sram_ctl=0x010`, `fw_boot_code_addr=0x044`,
`spr_code_offset=0x086`, `spr_data_offset=0x08B`,
`code_access_addr=0xFD0`, `data_access_addr=0xFD1`; version/product
offsets at chip-info base (`tc_version=0`, product_id1/2 = 2/3,
`chip_rev_addr=0x001`, `spr_boot_st=0x011`).

Everything else is **runtime-loaded from the chip itself**:
`sw49408_chip_info_load()` (`:1998-2065`) reads
`[0x200]` (8 B: ic_status + tc_status; checks model-ID-loaded bit
27 and production-test checksum bit 28 of tc_status), then the
u32 at `0x43`, then `struct sw49408_chip_info` and
`struct sw49408_reg_info` at the decoded addresses. The reg-info
struct supplies the 19 base addresses (tc_cmd, watch_cmd,
test_cmd, abt_cmd, cfg_c/sram offsets, ic/tc/abt status, chip/reg/
pt info, tc_sts, abt_sts, tune, aod, …). On any load error the
vendor falls back to a hardcoded default map (`:1972-1996`:
tc_cmd `0xC00`, watch `0xC10`, test `0xC20`, abt_cmd `0xC30`,
ic_status `0x200`, …). **An OpenBSD driver must implement the
load + a validated fallback**, and must re-validate loaded bases
against the command/status windows before use — vendor checks
only `info_ptr` top byte (the port should be stricter).

Command offsets within bases (header): tc_cmd+`tc_device_ctl=0`,
+`tc_interrupt_ctl=1`, +`tc_interrupt_status=2`,
+`tc_driving_ctl=3`, +`tc_flash_dn_ctl=5` (`:113-117`); abt_cmd+
charger-sts `0x30`, IME `0x31`, call-state `0x34`, runtime-debug
`0x2A`, qcover-sensitivity `0x2F`, and the TCI/double-tap + swipe
config windows (`:133-192`, ~40 named offsets at `0xC30+…`).

### 4.4 Power/reset/IRQ pins and supplies

- Reset: gpio89. HW reset = drive 0 for 1 ms, then 1, wait
  `hw_reset_delay` (90 ms DT); SW reset = write 0 then 1 to
  `SPI_RST_CTL (0xFE0)`, wait `sw_reset_delay` (10 ms)
  (`sw49408_reset_ctrl`, `:261-290`).
- Power: `touch_power_{vdd,vio}` (`touch_hwif.c:66-128`) try, in
  order, DT `vdd-gpio`/`vio-gpio`, else regulators named
  `"vdd"`/`"vio"` — and **log-and-continue if absent**. The
  taimen SW49408 DT node has **neither** (dtsi `:49-85`: no
  supply/gpio power props at all). So on Android the chip's rails
  are already on (firmware/panel supply state at handoff) and
  `POWER_ON/OFF` degenerates to the reset GPIO
  (`sw49408_power`, `:292-325`). OpenBSD v1: assume ABL-on rails,
  gate only on reset pulse — **[VERIFY ON DEVICE]**; never
  invent a regulator binding (§7).
- IRQ: gpio125, threaded. Top half just wakes the thread
  (`touch_core.c` `touch_irq_handler`); thread reads the report
  block (§5 step 4) under a core lock, then reports to input.

### 4.5 Touch report format (decoded)

IRQ path (`sw49408_irq_handler`, `:2878-2905`): single read at
`tc_ic_status (0x200)` of `struct sw49408_touch_info`
(`touch_sw49408.h:80-91`, packed): `ic_status u32`,
`device_status u32`, then `wakeup_type:8 | touch_cnt:5 |
button_cnt:3 | palm_bit:16`, then `data[10]` of
`struct sw49408_touch_data` (`:64-78`, packed bitfields:
`track_id:5, tool_type:3, angle:8, event:2, x:14` / `y:14,
pressure:8, …` / `width_major:14, width_minor:14` — 12 B/contact),
reserved[3], debug block. `track_id ≥ 14` = water/palm pseudo-
contacts (`WATER_ID/PALM_ID`, `:93-94`) — vendor cancels the frame.
Port note: decode bitfields explicitly from LE u32s; do **not**
copy packed-bitfield structs into OpenBSD code.

Vendor `sw49408_check_status()` (`:2452-2632`) additionally masks
`device_status` bit-by-bit (`INT_NORMAL_MASK 0x5080E0` etc.) and
escalates to chip reset / firmware re-upgrade on CRC/ESD/watchdog
bits. **v1 must not replicate the auto-reset/upgrade escalation**
(log + drop frame instead) — those loops are exactly how a
half-ported driver bricks its own debug session.

## 5. Init sequence (vendor, condensed to port-relevant order)

From `touch_core.c` (`touch_core_probe_normal:720-790`,
`touch_init_work_func:248-272`, `touch_upgrade_work_func:274-303`)
+ `touch_sw49408.c` probe/init. Charger-boot path diverges early
(deep-sleep, no IRQ) — OpenBSD: ignore for v1, no charger mode.

1. **Bus probe** (`touch_spi_probe`): register a platform child,
   pin SPI mode 0 / 8 bpw / CS (see §4.1 discrepancy) / 25 MHz.
2. **Chip probe** (`sw49408_probe:1704-1757`): reset pin out=0 →
   int pin in → `maker_id_pin` in (DT `maker_id-gpio` absent on
   taimen → no-op) → power init (no-op per §4.4) → bus init.
3. **Power cycle**: core calls `power(OFF)` then `power(ON)`
   (= reset gpio 0, 1 ms, 1; rails no-op). IRQ requested
   **masked**, input device registered, init work queued after
   `hw_reset_delay`.
4. **Delayed init** (`sw49408_init:2351-2453`): (a)
   `chip_info_load` (§4.3; on failure power-cycle + retry once
   via core); (b) `sw49408_ic_info` — 7-segment xfer read:
   version + product-id×2 @ chip-info base, boot status
   @ `0x011`, fpc/lcm/lot @ pt-info base, chip_rev @ `0x001`
   (vendor sanity: version bytes must decode to protocol 9.4,
   else "FW abnormal" — observed check at `:480-503` region);
   (c) writes: tc_cmd+device_ctl=1, tc_cmd+interrupt_ctl=1,
   abt_cmd+charger-sts, +IME-state, +call-state,
   +qcover-sensitivity, `SERIAL_I2C_EN=PROTOCOL_DISABLE(0)`,
   `SPI_TATTN_OPT=ATTN_ESD_EN|ATTN_WDOG_EN`, abt_cmd+runtime-debug;
   (d) LPWG mode setup + TE info read. Then IRQ unmasked.
5. **Firmware upgrade work (probe-time, after init)**:
   `sw49408_upgrade:2225-2288` requests DT `fw_image`
   (`touch/taimen/sw49408/L1L57P2_1_02.img`, dtsi `:82`), calls
   `fw_compare` (version/product at img offsets `0xe8`/`0xf0`;
   product must be `L1L57P2` for the default path) and only
   downloads if newer/forced. Download (`sw49408_fw_upgrade`
   `:2068-2224`): verify img (size/CRC fields at
   `FLASH_FW_SIZE-4/-8`, 84 KiB code + config area in a 128 KiB
   flash image), CM3 hold → SRAM enable → code-offset 0 → write
   60 KiB @ `code_access_addr` → offset 60 KiB/4 → write rest →
   bootloader init/boot magic (`0x74696E69` "tini" →
   `0x544F4F42` "TOOB") → CM3 release → poll boot-done; then
   config: `tc_flash_dn_ctl` keys `0xDFC1`(code)/`0xE87B`(conf),
   cfg-common @ cfg_c SRAM offset, cfg-specific[index-1] @ cfg_s
   offset, poll status `0x42`/`0x8C`.
6. **Runtime**: IRQ thread (§4.5) → input events; suspend/resume
   re-runs LPWG-mode checks ± power cycle (`:2290-2349`);
   LPWG/TCI/swipe/AOD, ABT debug socket (TCP 8095/8097 + raw-reg
   sysfs `reg_ctrl`!) are vendor extras — **explicitly out of
   v1 scope** (§6).

## 6. Driver skeleton requirements (spec only — no code in this task)

Proposed shape, mirroring the in-repo FTM4 v0 pattern
(`kernel/stmfts8998.c`) and OpenBSD FDT conventions. Repo-local
file name TBD by lead (e.g. `kernel/qsw49408.c` → `sys/dev/fdt/`);
do not create it under this task.

**Match/attach gates**

- Match `lge,sw49408` only. Rely on the QUP-SPI controller to
  enumerate children only when the controller node itself
  matched — i.e. parent `status="ok"` (rev-selected, §1) is the
  variant gate; a selected-away SW49408 must never attach.
  **[VERIFY]** the OpenBSD QUP-SPI enumerator honours this.
- v0 = **read-only probe**, FTM4-v0 style: one bounded, polled
  SPI read (`tc_ic_status` 8 B, then `info_ptr` @ `0x43`), reject
  all-0x00/all-0xff, log version/product decoding, **no reset
  pulse, no register writes, no IRQ, no wsmouse**. Failure = log
  + detach-clean, never hang (bounded transfer, no retry loop).
  Legal only if ABL left rails+chip firmware up (§4.4) — if v0
  reads garbage on a real SW49408 unit, that *is* the finding:
  escalate to step 2 of the sequence below, not to more writes.

**Transport layer (shared by all steps)**

- `rd16(addr, buf, len)` / `wr16(addr, buf, len)` / multi-segment
  xfer implementing §4.2 framing exactly (opcodes, 6 B read
  header, 18 B command-window pad, len caps, serialising lock),
  LE explicit encode/decode. Verify CS index + clock
  (§4.1) before trusting any readback.
- All chip access behind this layer; no other SPI call sites.

**v1 attach sequence** (each step gated on the previous readback)

1. Controller prerequisites landed (§2): QUPv2-SPI (PIO ok),
   GCC BLSP1-QUP5 clocks, TLMM gpio89/125 + spi pinctrl.
2. GPIO: reset out (assert 1 ms / deassert / wait DT
   `hw_reset_delay` 90 ms); **`[VERIFY]` rails state first** —
   read-only probe (§6 v0) must pass before any power writing.
3. `chip_info_load` + fallback default map (§4.3), bases range-
   checked; `ic_info` 7-segment read; require sane
   version/product (vendor's 9.4-protocol check as a *log* gate,
   not a hard fail until HW confirms).
4. Init writes (§5 step 4c) verbatim, each readback-checked
   where vendor reads back. Skip LPWG/TE/TCI/swipe/charger/IME/
   call/qcover state writes in v1 except device_ctl +
   interrupt_ctl + SERIAL_I2C_EN-disable + TATTN_OPT — flag
   every skipped vendor write in the driver comment.
5. IRQ: establish masked/threated on the DT interrupt (gpio125
   via TLMM), handler schedules the §4.5 report read at IPL<tty>;
   decode contacts to a `wsmouse` mt child (model:
   `kernel/stmfts8998.c:108-118` TODO pattern — `wsmouse_mtstate`
   + `tsscale`, maxima from DT caps 1439×2879, not hardcoded
   panel size). Water/palm frames dropped, not reported.
6. Suspend/resume/detach stubs that only mask IRQ + reset-pin
   idle (vendor LPWG suspend semantics deferred).

**Explicit v1 exclusions** (each needs its own reviewed step)

- Firmware **download** (§5 step 5): no blob in tree, blob
  provenance/licence **[UNKNOWN]** (DT path
  `touch/taimen/sw49408/L1L57P2_1_02.img` is an Android vendor
  path, not fetched here); a bad flash write is unrecoverable
  from OpenBSD. v1 assumes chip-resident FW (vendor itself only
  upgrades on version mismatch) **[VERIFY ON DEVICE]**.
- LPWG/AOD/TCI/swipe, ABT debug socket + raw-register sysfs,
  production-test (`_prd`), ASC (`_asc`, unbuilt upstream in
  this branch), charger/IME/call-state notifications, panel
  `panel_spec` txt files, `sw49408_check_status` auto-reset/
  auto-upgrade escalation (§4.5).

**Licence hygiene:** vendor code is GPL-2.0 (kernel). The OpenBSD
driver must be a fresh implementation from the protocol facts in
§4 (constants/framing), not a copy/port of vendor C functions —
same constraint the FTM4 v0 header already follows
(`kernel/stmfts8998.c:17-20`).

## 7. Why FTM4-first is the correct sequencing

1. **It is the chip in the analysed factory unit.** DTBO idx12
   merged outcome (§1.1) = FTM4 live, SW49408 disabled. The
   device on the bench (if it matches RP1A.201005.004.A1 stock)
   cannot test SW49408 at all; FTM4-first tests *this* unit.
2. **Population:** 6 of 7 Android source rev overlays select
   FTM4 (§1.2); SW49408 is the rev-0/default minority variant.
3. **A portable reference exists for FTM4, none for SW49408.**
   Upstream `stmfts.c` (binds `st,stmfts`) already starts an
   FTM4-class chip with 1-byte commands + bounded event reads,
   and an in-repo v0 (`kernel/stmfts8998.c:39-122`) already
   implements the safe-probe + ordered TODO list (power → IRQ →
   configure → events → wsmouse). SW49408 has no upstream
   reference: runtime firmware-loaded register map (§4.3),
   multi-segment command-window reads (§4.2), firmware compare/
   download (§5.5), LPWG — all must be written fresh from
   vendor code under licence hygiene (§6).
4. **Shared block, shared pins (§1.3):** finishing FTM4 lands
   QUP5-clock/pin/GPIO89+125 plumbing and the **QUPv2 I2C**
   controller — which also unblocks every other I2C slave
   (codecs/chargers/sensors, `docs/driver-matrix.md:30`).
   SW49408 then only adds the **QUPv2 SPI** personality of the
   same block + this protocol layer. FTM4-first is therefore not
   throwaway work for SW49408; it is its first half.
5. **Risk order:** FTM4 v1 needs no firmware upload and no
   flash writes; SW49408's vendor flow touches bootloader SRAM/
   flash keys (§5.5). Doing the no-flash-write chip first
   validates the whole attach/IRQ/wsmouse path before the
   first driver that *could* strand a touch IC mid-download.

Caveat: both still wait on a QUPv2 controller (§2) — "FTM4-first"
means first *touch chip driver* to complete (its v0 already
exists), not first hardware block. If QUP-SPI lands before
QUP-I2C for unrelated reasons, the SW49408 **v0 read-only probe**
(§6) can run ahead of FTM4 reporting without changing the order
above.

## 8. Device-verification checklist (before any SW49408 code)

1. On a rev-0/SW49408 unit (if one can be identified — how ABL
   picks rev/idx **[UNKNOWN]**, `research/taimen-dtb.md` §9.3):
   confirm runtime DTB shows `spi@c179000 status="ok"`, child
   `lge,sw49408`, and capture its full property set (rails? CS?
   pin sets?) from the ABL DTB — do not trust the Android dtsi.
2. Read-only SPI (§6 v0) at 25 MHz mode 0: `0x200` 8 B, `0x43`
   ptr, chip/reg-info structs. Check LE decode, CS=0 vs 1, and
   whether FW-resident version/product decode sanely with **no**
   reset/power action by us.
3. Logic-analyser or QUP register trace if reads fail: clock
   rate, CS line, header echo in first 6 RX bytes (§4.2 unknown).
4. Only then: reset pulse timing, init writes with readback,
   one IRQ frame decode vs finger position on glass.
5. Firmware *read* compare path on paper (§5.5) reviewed before
   any download code exists; blob provenance resolved first.

## 9. Open unknowns (summary)

Datasheet existence (§0) · ABL rev→overlay-index mapping and
fragment order (§1.1) · CS index and 25-vs-40 MHz (§4.1) · RX
header/status encoding, chip byte order, CS/inter-frame timing
(§4.2) · runtime reg-map validity across FW revisions (§4.3) ·
rail state at handoff (§4.4) · whether FW is chip-resident and
current on OpenBSD boot (§5.5, §6) · firmware blob availability/
licence · QUP-SPI PIO-vs-BAM and controller child-enumeration
semantics (§§2, 4.1, 6) · panel↔touch co-variant pairing (no
1:1 relation proven; touch driver must stay display-independent
except deferred LPWG/LCD notifications).

## Appendix — fetch receipts (2026-12-20, host /tmp/opencode/sw49408/)

Gitiles JSON listings: `drivers/input/touchscreen/` id
`5ae8f160674b67188121c7b012a89b7d135517a9`,
`.../lge/` id `965181f17793f877b58617b6abca72519d67ff31`,
`.../lge/lgsic/`, `.../stm/`,
`arch/arm64/boot/dts/lge/` id `5ec4385a5295406fd77cfe1d042a796a6a97e4ef`
— all on `kernel/msm` ref
`refs/heads/android-msm-wahoo-4.4-android10-qpr2`.
Files fetched (bodies): lge `Makefile`/`Kconfig`, `touch_spi.c/.h`,
`touch_hwif.h/.c`, `touch_core.h/.c`, `touch_common.c`,
`touch_model.c`; lgsic `Kconfig`/`Makefile`, `touch_sw49408.c`,
`touch_sw49408.h`, `touch_sw49408_abt.c/.h`, `touch_sw49408_asc.c`,
`touch_sw49408_prd.c`, `touch_filter.c`; stm `ftm4_ts.c/.h`;
DTS `msm8998-taimen-touch.dtsi`, `...-touch-sic-sw49408.dtsi`,
`...-touch-stm-ftm4.dtsi`, `msm8998-taimen.dtsi`, all 7
`overlay-taimen-rev-*.dts`; `arch/arm64/configs/wahoo_defconfig`.
Method: `curl '<base>/<path>?format=TEXT' | base64 -d` (Gitiles
raw), listings via `?format=JSON`. No other tree was modified;
host copies are evidence only.
