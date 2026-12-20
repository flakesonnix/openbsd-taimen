# DTBO index-12 deep analysis — taimen factory RP1A.201005.004.A1 (C.10)

Metadata only (Google factory terms): no DTB/DTBO blobs, `.dts` dumps,
panel/battery timing tables, or pin assignments are committed. All extracts
and decompilations stayed in `/tmp/opencode/c10-dtbo12/` on this host.
Method: independent re-parse (`struct` DT-table walk + repo
`tools/fdt_check.py` tree parser) → fresh `dtc` decompile of entry 12 →
fragment-target resolution via overlay `__fixups__` against base
`__symbols__` → `fdtoverlay` merge cross-check (§9). Cross-ref:
`research/taimen-dtb.md` (base DTB, §7 is the prior idx12 diff; this file
re-derives it and adds the full 13-row table, entry-to-entry diffs, and the
selection-logic audit). Where this file disagrees with earlier notes it
says so explicitly.

**Shipped ≠ runtime.** Everything below is the on-disk base+entry12 view.
ABL's runtime patching (`/memory`, `/chosen`, initrd bounds, DTB placement)
is still **[UNKNOWN]** — `research/taimen-dtb.md` §9 stands.

| artifact | offset / size (file) | sha256 (host file) |
|---|---|---|
| `dtbo.img` | 8,388,608 B file; DT-table `total_size` 1,111,976 | `a353f1f1…b37` |
| entry 12 (extracted) | @991,586, 120,390 B | `902a61e3…2e9b0` |
| base DTB (in `boot.img`) | @14,598,811, 392,041 B | `81879379…b0d9` |

## 1. DT table: all 13 entries

Header (BE, `>8I` at 0): magic `0xd7b7ab1e`, `total_size=1111976`,
`header_size=32`, `entry_size=32`, `entry_count=13`, `entries_off=32`,
`page_size=2048`, `version=0`. Each entry is
`(dt_size, dt_offset, dt_id, dt_rev)` BE. Every entry's blob verified: FDT
magic `0xd00dfeed` and FDT `totalsize == dt_size`. These match
`tools/bootimg_info.py:parse_dtbo` output exactly.

| idx | id | rev | dt_offset | size | end | payload sha256 (prefix) |
|---|---|---|---|---|---|---|
| 0 | `0x1bc` | 0 | 448 | 134,869 | 135,317 | `26358d36ea89bcdc…` |
| 1 | `0x1bc` | 1 | 448 | 134,869 | 135,317 | same (shared offset) |
| 2 | `0x1bc` | 2 | 448 | 134,869 | 135,317 | same (shared offset) |
| 3 | `0x1bc` | 3 | 135,317 | 134,877 | 270,194 | `229b96de7a57804e…` |
| 4 | `0x1bc` | 4 | 135,317 | 134,877 | 270,194 | same (shared offset) |
| 5 | `0x1bc` | 128 | 135,317 | 134,877 | 270,194 | same (shared offset) |
| 6 | `0x190` | 0 | 270,194 | 120,936 | 391,130 | `afa1444a17af582b…` |
| 7 | `0x490` | 0 | 391,130 | 119,892 | 511,022 | `d40d734ba1ad8d39…` |
| 8 | `0x590` | 0 | 511,022 | 119,688 | 630,710 | `eb99db5ac389dfb2…` |
| 9 | `0x690` | 0 | 630,710 | 120,061 | 750,771 | `8b144b60dbe9d7f0…` |
| 10 | `0x790` | 0 | 750,771 | 120,390 | 871,161 | `902a61e34250d9af…` |
| 11 | `0x890` | 0 | 871,161 | 120,425 | 991,586 | `ba1149cb5dd0fcd1…` |
| 12 | `0xa90` | 0 | 991,586 | 120,390 | 1,111,976 | `902a61e34250d9af…` |

Structure facts that matter for §8:

- **13 rows but only 9 unique payloads.** Rows 0–2 share one offset
  (rev 0/1/2), rows 3–5 share another (rev 3/4/128); rows 6–12 are
  back-to-back distinct offsets. Unique blobs chain **contiguously**:
  first blob at `32 + 13×32 = 448`, each next offset = previous end, last
  end = `total_size` (1,111,976) exactly; the remaining 7,276,632 B of the
  8 MiB partition is padding.
- **Entry 10 and entry 12 are byte-identical** (0 differing bytes,
  identical sha256 `902a61e3…`). Ids differ (`0x790` vs `0xa90`), payload
  does not. This contradicts any reading of `0xa90` as a
  content-unique "taimen id" — see §8.
- Id pattern: rows 6–12 all have low byte `0x90`, rev 0, ids
  `0x190, 0x490 (+0x300), 0x590, 0x690, 0x790, 0x890, 0xa90 (+0x100)` —
  decode of these bits is **not** in any artifact here; do not speculate.
- Fragment counts per payload (root `fragment@*` children): rows 0–2:
  148, rows 3–5: 147, row 6: 119, 7: 115, 8: 114, 9: 117, 10: 118,
  11: 119, 12: 118. Rows 0–5 are a wholesale different (larger) overlay
  set from rows 6–12 (147/148 vs 114–119 fragments, almost every fragment
  canonically different from entry 12).

## 2. Entry 12 identity

Fresh extraction + `dtc -I dtb -O dts` (exit 0; 221 warning lines —
expected standalone-overlay context artifacts, same count as Phase C.5):

- FDT v17, `/plugin/` overlay (decompile header), root name `""` with
  **no root props**. Root children: 118 × `fragment@0…117` +
  `__symbols__` (86 props), `__fixups__` (106 symbols), `__local_fixups__`.
- Fragment **document order == numeric order** 0–117 (parser-verified).
- **All 118 fragment targets resolve via base symbols**: every
  `:target:0` fixup symbol is in base `__symbols__` (118/118, none via
  overlay-chained symbols) → **56 distinct target paths**, 0 unresolved.
- Applying fragments sequentially (libfdt order): every target pre-exists
  in base, so no fragment depends on an earlier fragment to *resolve* its
  target — order only matters where fragments rewrite the same
  node/prop (§7).

### 2a. What entry 12 does NOT touch (verified three ways)

No fragment targets `/memory`, `/chosen`, `/cpus`, or `/psci`, and none
targets either timer node (`/soc/timer`, `/soc/timer@17920000`); no
overlay adds a subnode under any of those paths (137 added-subnode paths
checked). Corroborated on the merged tree: `/memory`, `/chosen`, `/cpus`,
`/psci`, and both timer subtrees are canonically identical to base.
Those reach the kernel only via ABL runtime patching. The only
non-`/soc`, non-`/reserved-memory` targets are `/aliases` (frag 61,
adds `serial1` only — `serial0` untouched) and `/firmware/android`
(frag 110).

## 3. Fragment partition by subsystem (all 118, disjoint)

Each fragment assigned once (verified: union = 0–117, no overlaps).
Detail for the load-bearing groups follows in §4–§6; the rest is one
line per group (prop *values* for battery/panel/pin content omitted —
metadata only).

| group | # | fragments | what |
|---|---|---|---|
| TLMM pinctrl definitions | 3 | 0, 49, 59 | pin-group subtrees merged into `/soc/pinctrl@03400000` (frag 0 via a `/soc` child of the same name) |
| PMIC/SPMI (GPIO, VADC/ADC-TM, RPM regulators, BCL) | 22 | 4,5,6,9,12,13,14,34,35,37,40,41,42,44,45,57,58,67,107,112,116,117 | PMIC GPIO node additions, VADC/ADC-TM `chan@*` additions (incl. late repeats 112/116/117), ldoa18/l28/l6 + `rpm-regulator-ldoa19` |
| Battery/charger/FG/USB-PD | 7 | 2,7,8,10,11,94,115 | `qcom,battery-data` node, SMB2 charger props, FG props, BCL-adjacent PDPhy `vbus-supply` re-point (10), smb138x parallel slave (11), PD PDO props (94), charger port-overheat props (115) |
| Display/panel | 38 | 15–28, 31, 70–91, 108 | §6 |
| Audio | 2 | 32, 33 | `/soc` sound/tavil/mi2s subtree; SLIMbus tasha/tavil codec merges |
| GPIO keys | 2 | 1, 29 | `gpio_keys` (+ `hall_ic` in 29) under `/soc` |
| Sensors (misc) | 2 | 3, 114 | `qcom,bcl` + `qcom,sensor-information` (3, also under `/soc`); second sensor-information merge (114) |
| BT / NFC / ESE / fingerprint | 4 | 36, 38, 39, 48 | `bt_wcn3990`; `spi@c175000` ok + `ese@0`; `i2c@c1b6000` okay + `nq@28`; `fp_fpc1020` |
| Touch buses | 4 | 46, 47, 111, 113 | §5 |
| Camera (+ laser) | 3 | 55, 56, 60 | `qcom,camera-flash@0`; CCI children (actuator/OIS/eeprom×2/camera×2); `wahoo_laser@29` on `i2c@c1b7000` |
| Easel / mnh | 5 | 61, 63, 64, 65, 66 | `serial1` alias (61); `bcm15602_pins`/`easel_pins` groups (63); `bcm15602@8` + container ok (64); `mnh-spi@0` (65); UARTDM `serial@0c16f000` + `mnh-sm`/`mnh_thermal`/`thermal-zones` (66) |
| LEDs / haptics / vibrator | 8 | 43, 50–54, 68, 69 | vibrator; flash/torch/switch `status="ok"`; haptic `status="disabled"` (68, already disabled in base); `drv2624@5a` + container ok (69) |
| USB PHY / PCIe | 3 | 62, 92, 93 | PCIe `reg`/`ranges` rewrite + pinctrl (62); QUSB/QMP PHY init-seq props only (92, 93) — no `ssusb`/`dwc3` status change |
| Reserved memory + consumers | 7 | 95–101 | §4 |
| UART enables | 2 | 102, 106 | §4a |
| UFS | 3 | 103, 104, 105 | `ufsphy`/`ufshc`/`ufsice` `disabled→ok` + supply props |
| SPI container | 1 | 30 | `spi@c176000` `disabled→ok` (no overlay child) |
| Firmware (Android) | 1 | 110 | `/firmware/android` `compatible="android,firmware"` + `vbmeta`/`fstab` children (ignore for BSD) |
| Misc disable | 1 | 109 | `wil6210` `status="disabled"` (already disabled) |

Overlay-root `status` spellings across all 27 status-setting fragments:
`"ok"` ×13, `"okay"` ×7 (23, 39, 44, 45, 64, 65, 69), `"disabled"` ×7.
Merged consumers must accept both enable spellings
(`tools/check_taimen_fdt.py:20` does).

## 4. UART: fragment 106 exact props, and neighbours

Frag 106 target symbol `uartblsp2dm1` → `/soc/serial@0c1b0000`
(base: `qcom,msm-uartdm-v1.4` + `qcom,msm-uartdm`, reg
`0xc1b0000/0x1000`, `status="disabled"`). The complete `__overlay__`
(3 props, no children — confirmed in both the parser tree and the fresh
`dtc` decompile, `fragment@106` at `entry12.dts:4409`):

| prop | standalone overlay value | after merge |
|---|---|---|
| `status` | `"ok"` (3 B, **not** `"okay"`) | `"ok"` (was `"disabled"`) |
| `pinctrl-names` | `"default"` (8 B) | `["default"]` |
| `pinctrl-0` | `<0xffffffff>` (1 placeholder cell) | phandle → TLMM **`uart_console_active`** (`/soc/pinctrl@03400000/uart_console_active`; fixup `uart_console_active: /fragment@106/__overlay__:pinctrl-0:0`; merged cell `0x331` = that node's base phandle in the `fdtoverlay` merge, §9) |

Nothing else: no `compatible`/`reg`/`interrupts`/`clocks` in frag 106 —
the merged node inherits all of those from base unchanged. This single
fragment is the entire stock-console enable; without it the merged
`/chosen/stdout-path="serial0"` target stays disabled (§9 base-alone
contrast).

Neighbours: frag 102 → `/soc/uart@c171000` (HS, `blsp1_uart3_hs`),
`status: disabled→"ok"` only (base pinctrl sleep/default sets untouched).
Frag 66 *creates* DM `serial@0c16f000` under `/soc` (reg
`0xc16f000/0x1000`, `pinctrl-names=["default","sleep"]`, **no `status`
prop** = present-ok) for the Easel block; frag 61 adds
`aliases/serial1="/soc/serial@0c16f000"`. All other UARTDM/HSUART nodes
stay disabled after merge (DM `0xc170000`; HS `c16f000`, `c170000`,
`c1af000`, `c1b0000`, `c1b1000`).

### 4a. Pinctrl refs introduced by entry 12 (names only)

33 distinct `__fixups__` symbols patch a `pinctrl-*` cell inside
entry-12 fragments (placeholder `0xffffffff` cells in the standalone
overlay). Resolved against base TLMM (`/soc/pinctrl@03400000/…`):

- console: `uart_console_active` (frag 106, above) — 1
- touch/i2c: `i2c_5_{active,sleep,bitbang}`, `ts_active` (frag 46);
  `ts_reset_{active,suspend1}`, `ts_int_{active,suspend1}` (frag 47
  `sw49408` child) — 8
- display: `mdss_dsi_{active,suspend}`, `mdss_te_{active,suspend}`
  (frag 27) — 4
- PCIe: `pcie0_clkreq_default`, `pcie0_perst_default` (frag 62) — 2
- camera: `cam_sensor_{mclk0,mclk1,front,rear}_{active,suspend}`
  (frag 56, rear/front = eeprom/camera@0/@1 respectively) — 8
- NFC: `nfc_{int,enable}_{active,suspend}` (frag 39 `nq@28`) — 4
- audio: `quat_mi2s_{active,sleep}`, `quat_mi2s_sd{0,1}_{active,sleep}`
  (frag 32 mi2s child) — 6

No other pinctrl references are added. (Pin *numbers*/mux values are in
the /tmp decompile only, per metadata policy.)

## 5. Reserved memory: fragments 95–100 (+101 consumers)

Base `/reserved-memory` (14 children, `research/taimen-dtb.md` §3) is
**not** the runtime map. Frag 95 (target `/reserved-memory`) merges six
new regions and touches one existing node:

| new child (frag 95) | addr / size | notes |
|---|---|---|
| `ramoops_region@b0000000` | `0xb0000000 / 0x200000` | `removed-dma-pool`, `no-map` |
| `alt_ramoops_region@b0e00000` | `0xb0e00000 / 0x200000` | `removed-dma-pool`, `no-map` |
| `ramoops_meta_region@affff000` | `0xaffff000 / 0x1000` | `removed-dma-pool`, `no-map` |
| `bootloader_log_region@affffc000` | `0xaffffc000 / 0x3000` | `removed-dma-pool`, `no-map` |
| `crash_fb_mem@b0200000` | `0xb0200000 / 0xc00000` | `linux,contiguous-region`, label `crash_fb_mem` |
| `easel_mem@96000000` | `0x96000000 / 0x4000000` | `linux,contiguous-region`, label `easel_mem` |
| `splash_region@9d600000` (existing) | reg unchanged | merges `status="disabled"` in |

Frags 96–100 are single-prop `reg` rewrites (2/2 cells, addr hi cell 0):

| frag | node | base addr/size | merged addr/size | Δ |
|---|---|---|---|---|
| 96 | `pil_ipa_gpu_region@95200000` | `0x95200000/0x100000` | `0x95a00000/0x100000` | addr +0x800000 |
| 97 | `pil_slpi_region@94300000` | `0x94300000/0xf00000` | `0x94b00000/0xf00000` | addr +0x800000 |
| 98 | `pil_mba_region@94100000` | `0x94100000/0x200000` | `0x94900000/0x200000` | addr +0x800000 |
| 99 | `pil_video_region@93c00000` | `0x93c00000/0x500000` | `0x94400000/0x500000` | addr +0x800000 |
| 100 | `modem_region@8cc00000` | `0x8cc00000/0x7000000` | `0x8cc00000/0x7800000` | size +0x800000 |

(Consistent +0x800000 shift/growth; modem's new end `0x94400000` is
exactly video's new start. Node *names* keep base `@<old-addr>` —
consumers must use `reg`, not names.) Frag 101 (target `/soc`) then adds
the consumers: `ramoops` (memory-region phandles into the frag-95
regions), `access_ramoops@0`, `access_ramoops@1`, `crash_fb`, `bootlog`,
`bootloader_log`, a `qcom,ion` heap child, and a `qcom,wdt@17817000`
bark-time prop. Merged `/reserved-memory` = **20 children** (§9).

## 6. Touch (46, 47, 111, 113) and panel (15–28, 70–91)

Touch — both variants are carried; the *parent-bus final status* picks
the live one (apply order is load-bearing, §7):

| frag | target | effect |
|---|---|---|
| 46 | `i2c_5` → `/soc/i2c@c179000` | root `status="disabled"` **at that point**, `pinctrl-names=["i2c_active","i2c_sleep","i2c_bitbang"]`, UART-style clk/dat phandle props; adds child `ftm4_fts@49` (`compatible="stm,ftm4_fts"`, `status="ok"`, pinctrl `ts_active`/off-state) |
| 47 | `soc` → `/soc` | merges into the **already-in-base** `spi@c179000` (`spi_5` symbol): sets its props incl. `status="ok"`, `compatible="qcom,spi-qup-v2"`; adds child `sw49408` (`compatible="lge,sw49408"`, `status="ok"`) |
| 111 | `i2c_5` → `/soc/i2c@c179000` | `status="ok"` (overrides frag 46) |
| 113 | `spi_5` → `/soc/spi@c179000` | `status="disabled"` (overrides frag 47) |

Sequential-merge result (verified §9): **I2C live** with `ftm4_fts@49`;
SPI node merged but **disabled** with `sw49408` child present. Neither
variant may be stripped — the other board population needs it.

Panel/display (38 fragments): 24 panel-definition nodes are added under
`/soc/qcom,mdss_mdp@c900000` — frags 15, 17, 19, 21 (`sw43402_dsc_qhd_cmd`
+ `_rev1`/`_rev2`, `sw49408_dsc_qhd_cmd`) and frags 70–89 (6×
`nt35597…wqxga…`, 2× `sharp_4k_dsc…`, `jdi_qhd_{video,dualmipi_cmd}`,
`sharp_1080p_cmd`, `jdi_1080p_video`, `dual_sharp_1080p_120hz_cmd`,
`jdi_a407_wqhd_cmd`, 4× `…sim…`/`dual_sim…`, `s6e3ha3_amoled_wqhd_cmd`,
`nt36850_truly_wqhd_cmd`). The definitions carry no per-panel enable —
which panel probes is kernel panel-ID matching, **not** a DTBO status.
Selection-adjacent props are only: frag 25 (`qcom,mdss-pref-prim-intf=
"dsi"` on mdss_mdp), frag 26 (`hw-config="single_dsi"` on
`qcom,mdss_dsi@0`), frag 27 (boolean `qcom,dsi-pref-prim-pan` — a
presence flag, not a phandle/selection — plus
`pinctrl-names=["mdss_default","mdss_sleep"]` and platform
reset/te/extra-ldo/error-detect phandle props on `dsi_ctrl0`), frag 28
(`dsi_ctrl1 status="disabled"`), frag 23 (labibb regulator
`disabled→"okay"` + ibb/lab children), frags 16/18/20/24 (repeated
`qcom,cont-splash-memory` merge under `fb_primary`), frags 31/108
(hdmi-tx / dp-ctrl `status="disabled"`), frags 22/90/91 (panel power
supply nodes under `/soc`). Frag 30 (above) is the only other
display-adjacent status.

## 7. Fragment apply-order caveats

Verified: document order == numeric order (0–117) in entry 12, and
`fdtoverlay` (libfdt) applies in that order — the §9 merged PASS uses
exactly that. **[VERIFY]** ABL's overlay engine walks the same order;
host artifacts cannot prove it. Order matters only for repeated
targets/props:

- **Touch final statuses** (§6): frag 46→111 on `i2c@c179000` and
  frag 47→113 on `spi@c179000`. Reversed application would leave I2C
  disabled (dead `ftm4_fts`) and/or SPI enabled (both touch variants
  live). This is the sharpest order sensitivity in entry 12.
- **Repeated child merges**: `cont-splash-memory` (frags 16/18/20/24 —
  same single bool prop each time, idempotent); `qcom,sensor-information`
  under `/soc` (frags 3 and 114 — union-merge, same-name props would be
  last-wins); VADC/ADC-TM `chan@51` (frags 4/5 create, 116/117 re-merge);
  `splash_region@9d600000` (frag 95 merges `status` into the base node).
- **Fixups**: standalone placeholder cells (`0xffffffff`) are patched
  from `__fixups__` (106 symbols) + `__local_fixups__` (overlay-local
  phandles, e.g. panel nodes). `fdtoverlay` handles all of them (§9
  pinctrl-0 check passes); an ABL engine that skipped a fixup class
  would produce a silently different tree the checker would not catch
  (it validates names/status, not every phandle cell).
- **Fragment numbers are per-entry compile order, not stable IDs.**
  Across entries 6–11 the tail is renumbered (e.g. entry 6's frag 111
  adds a TLMM `pmx_mdss` subtree; entry 12's frag 111 is the touch
  status). "frag106" means entry 12 only — always quote it with the
  entry index.

## 8. Selection logic: why index 12 for taimen — known vs unknown

### Known (artifact-verified)

1. **The build pins the index.** `boot.img` (v0) header cmdline contains
   `androidboot.hardware=taimen … androidboot.dtbo_idx=12` (independent
   parse; also `tools/bootimg_info.py`). `BoardConfig.mk` cmdline agrees
   (`research/bootloader-analysis.md` §3/§10, secondary source).
   `android-info.txt` requires `board=taimen` for flashing — that gates
   the *flash*, and is not by itself bootloader DT-selection proof.
2. **Row 12 is the unique `(0xa90, rev 0)` row** — but see 3.
3. **(id,rev) is not a content-unique key.** Entry 10 `(0x790, 0)` is
   byte-identical to entry 12; rows 0–2 / 3–5 (`0x1bc`, revs 0/1/2 and
   3/4/128) alias two payloads across six rows. Applied to the same
   base, entry 10 and entry 12 produce **identical** runtime trees. So
   even if ABL selects by (id,rev) match, a unit matching `0x790`
   instead of `0xa90` would get the same overlay from this image.
4. **The selection input is not in the shipped base DTB.** Base root
   `qcom,msm-id = <0x124 0x20001>` is the SoC/platform id; a scan of
   every base prop cell finds **zero** occurrences of any DTBO-table id
   (`0x1bc`, `0x190`…`0xa90`). If ABL matches by id, the board-id/rev
   it matches against comes from outside the DTB (straps/fuses/PMIC/
   SMEM — source not in these artifacts).
5. **No board-id/rev value for any taimen unit exists in the host
   artifacts.** The on-device snapshot
   (`/tmp/opencode/taimen-phasec/01-getprop.txt`: `ro.boot.hardware=
   taimen`, `ro.board.platform=msm8998`, bootloader `TMZ30m`) carries no
   board-id/hw-rev/`dtbo_idx` property. CPU "revision" fields there are
   ARM part revisions, unrelated.

### Entry-to-entry diffs (rows 6–11 vs 12, canonical fragment trees)

Frag-root summaries are identical for frags 0–110 in all of rows 6–11
(except a below-root difference inside frag 15's panel child for rows
7/8/11 — same child name; internal props not listed here). Differences
concentrate in the renumbered tail: row 8 = entry 12 minus frags
114–117 (sensor-information merge, charger overheat props, VADC/ADC-TM
`chan@51` repeats); row 9 = same minus the charger-overheat fragment
(its 115/116 are entry 12's 116/117); rows 6/11 add a 119th fragment and
shift tail assignments (WLED, fingerprint, regulator, sensor variants
under *their* numbering — see §7 caveat); row 7 lacks 115–117
equivalents and carries different 111–114 tail assignments. Row 10: no
differences at all. Net: rows 6–12 are near-identical variants of one
wahoo overlay differing only in a handful of tail fragments — consistent
with **board-revision variants of one platform image**, but the exact
(id,rev)→hardware mapping is not derivable from the image alone.

### Unknown

- **ABL mechanism**: index-from-cmdline (`dtbo_idx=12`) vs (board-id,
  board-rev) table match vs both with fallback/priority — and the
  behaviour on no-match. No ABL binary/source for taimen was analyzed
  here; `research/bootloader-analysis.md` §3 asserts the
  "DTBO entry by platform/hw IDs (`dtbo_idx=12` for taimen)" pipeline
  from BoardConfig inference and flags it **[VERIFY]**.
- **Board-id/rev source and values** on retail taimen units, and what
  the `0x…90` id pattern encodes. In particular: is there a taimen
  population matching `0x790` (row 10) rather than `0xa90`? Host
  artifacts cannot say — and per fact 3 it would not matter for this
  image's payload.
- **Rows 0–5** (`0x1bc`): plausibly legacy/other-wahoo rows in the
  shared `wahoo-kernel/dtbo.img` (per `BOARD_PREBUILT_DTBOIMAGE`),
  but that provenance is **[VERIFY]**, not proven by the table alone.
- If selection *is* (id,rev) match: row 12 exists only at rev 0 — a
  unit reporting rev ≠ 0 for id `0xa90` would miss; fallback behaviour
  (fail / nearest rev / index) is unknown.

Practical consequence for the shim (unchanged from `taimen-dtb.md` §8):
consume ABL's `x0` runtime DTB verbatim; never select entry 12 by
re-implementing guessed id-matching on the host. Host-side fixtures
should select by **table index 12** (the cmdline-pinned value), which
fact 3 shows is payload-equivalent to the `0x790` row regardless.

## 9. Merge cross-check (`tools/merge_taimen_dtb.sh` → merged PASS)

Provenance note: `merge_taimen_dtb.sh` is **not on `main`** in this
checkout (`git ls-tree main tools/` has no such file;
`tools/recovery_dryrun.sh:37` references it as expected tooling). It
exists on branch `c9-qualcomm-drivers` (commit `c40cf0d`). I ran a
verbatim copy (via `git show`, with that branch's
`check_taimen_fdt.py` + `fdt_check.py`, blobs in `/tmp` only):

```
$ WORKDIR=/tmp/opencode/c10-dtbo12/mergework KEEP_WORK=1 \
    bash merge_taimen_dtb.sh        # via nix shell nixpkgs#dtc nixpkgs#python3
base.dtb:   dtb_off=14598811 len=392041
entry12.dtb: dt_offset=991586 len=120390 id=0xa90 rev=0
== base alone ==   FAIL (1 FAIL)   # only check 3: uart status="disabled"
== merged.dtb ==   PASS (0 FAIL)   # OVERALL: PASS; reserved-memory count=20
base_rc=1 merged_rc=0
```

Independent post-checks on that `merged.dtb` (own tree walk, not the
checker): `/soc/serial@0c1b0000` status `"ok"`,
`pinctrl-names=["default"]`, `pinctrl-0` cell `0x331` == base
`uart_console_active` phandle; `/soc/uart@c171000` `"ok"`;
`/soc/i2c@c179000` `"ok"` (children: `ftm4_fts@49`);
`/soc/spi@c179000` `"disabled"` (children: `sw49408`);
`/reserved-memory` = 20 children; `/memory`, `/chosen`, `/cpus`,
`/psci`, both timers canonically identical to base (§2a).

Caveat on the PASS: checker item 4b (`/memory` present) passes on the
shipped `reg=<0x0 0x0>` with an explanatory note — **merged PASS means
base+entry12 static merge is self-consistent, not that the tree is
ABL-runtime-valid.** Real `/memory`, bootargs, and initrd bounds remain
ABL-patched unknowns.

## Appendix — reproduction (host, /tmp only)

```sh
# parse table + extract entry12 + fragment analysis (this file's numbers)
nix shell nixpkgs#python3 nixpkgs#dtc -c python3 /tmp/opencode/c10-dtbo12/analyze.py
nix shell nixpkgs#python3 -c python3 /tmp/opencode/c10-dtbo12/diff_detail.py
nix shell nixpkgs#python3 -c python3 /tmp/opencode/c10-dtbo12/verify_merged.py
# fresh decompile of entry 12
nix shell nixpkgs#dtc -c sh -c 'dtc -I dtb -O dts \
  -o /tmp/opencode/c10-dtbo12/entry12.dts /tmp/opencode/c10-dtbo12/entry12.dtb'
# merge cross-check (script from c9-qualcomm-drivers branch, see §9)
nix shell nixpkgs#dtc nixpkgs#python3 -c sh -c \
  'WORKDIR=/tmp/opencode/c10-dtbo12/mergework KEEP_WORK=1 bash merge_taimen_dtb.sh'
nix shell nixpkgs#python3 -c python3 tools/bootimg_info.py \
  /tmp/opencode/taimen-factory/inner/dtbo.img /tmp/opencode/taimen-factory/inner/boot.img
```

Uncertainties carried forward (unchanged): ABL runtime values and
overlay-engine order (§7), ABL selection mechanism and board-id/rev
source (§8), per-unit panel/touch population (kernel/hw state, §6),
UART clock/pin handoff state. None blocks host-side fixture work that
selects table index 12.
