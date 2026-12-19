# Taimen DTB/DTBO analysis — factory RP1A.201005.004.A1 (Phase C.5)

Metadata only (Google factory terms): no DTB/DTBO blobs, `.dts` dumps, or
panel/battery/pin tables are committed. Extracted blobs and decompilations
lived only under `/tmp/opencode/taimen-dtb/` on this host. All addresses,
sizes, compatibles and node names below are hardware-layout facts the shim
needs. Method: python extraction (Appendix A) → `tools/fdt_check.py`
(stdlib parser) → `dtc -I dtb -O dts` (DTC 1.8.1, `nixpkgs#dtc`) → tree walk
via `fdt_check` internals + sequential overlay merge for the DTBO diff.

**Shipped ≠ runtime.** The base DTB and DTBO as stored on disk are reported
here. ABL additionally applies DTBO idx12, patches `/memory`, `/chosen`
(cmdline, initrd bounds) and passes the result in `x0` — exact runtime values
are **[UNKNOWN]** until a dummy-payload probe (§9).

| artifact | size | sha256 (host file) |
|---|---|---|
| `boot.img` | 41,943,040 | `f543d48a…020febd` |
| `dtbo.img` | 8,388,608 | `a353f1f1…b37` |
| base DTB (extracted) | 392,041 | `81879379…b0d9` |
| DTBO idx12 (extracted) | 120,390 | `902a61e3…2e9b0` |

## 1. Extraction verification

- `boot.img` header v0, page 4096 (Phase C.2 figures independently
  re-verified). Kernel field: file offset 4096, size 14,986,756.
- That field is `Image.lz4-dtb`: LZ4 frame 14,594,715 B + appended FDT.
  First `d00dfeed` magic inside the kernel field is at **offset 14598811**
  (= 4096 + 14594715); its `totalsize` field is 392041 and
  14598811 + 392041 ends exactly at the kernel-field end. No other FDT
  header precedes it. Base DTB: version 17 / last-comp 16,
  `off_dt_struct=56`, `size_dt_struct=353520`, `off_dt_strings=353576`,
  `size_dt_strings=38465`, `boot_cpuid_phys=0`. Node count 2048 incl. root
  (`/__symbols__` alone carries 986 label→path props).
- `dtbo.img`: DT-table, 13 entries. Idx12: **offset 991586, size 120390,
  id `0xa90`, rev 0**, valid FDT (totalsize == entry size). Ids follow the
  Phase C.2 pattern (0–5 share `0x1bc`, 6–11 step `0x190`→`0x890`; idx12
  `0xa90` is the taimen entry, matching header cmdline `dtbo_idx=12`).
- `fdt_check.py --human` exits 0 on both blobs; `dtc` decompiles both
  (exit 0; warnings only — overlay-standalone cell-size false positives and
  downstream duplicate-unit-address noise).

## 2. Base DTB root / memory / chosen

- Root: `#address-cells=<2>`, `#size-cells=<2>`;
  `compatible = "qcom,msm8998-mtp", "qcom,msm8998", "qcom,mtp"`;
  `model = "Qualcomm Technologies, Inc. MSM8998 v2.1"`;
  **`qcom,msm-id = <0x124 0x20001>`**. Note the root identity is the generic
  MSM8998 MTP platform string, *not* taimen-specific — taimen-ness comes
  from DTBO entry id `0xa90` selection + ABL patching.
  Root children (12): `cpus soc chosen aliases memory psci vendor firmware
  reserved-memory regulator-gfx-stub ramoops __symbols__`.
- `/memory`: `device_type="memory"`, `reg=<0x0 0x0 0x0 0x0>` → **addr
  0x0, size 0x0 as shipped**. Useless alone; ABL must patch the real DRAM
  window at runtime (value **[UNKNOWN]**; DRAM base 0x80000000 per earlier
  phases). Shim must never use the shipped `/memory`.
- `/chosen` (base, complete prop list — only two props):
  `stdout-path = "serial0"`, `bootargs = "rcupdate.rcu_expedited=1"`.
  **No** `linux,initrd-start/end`, no `androidboot.*`, no `openbsd,*`.
  So `stdout-path` is *present* in the shipped stock DTB (alias form;
  `docs/device-tree.md`'s "DT lacks console alias" refers to downstream
  mainline wahoo DTS, a different source). `/aliases`:
  `serial0 = "/soc/serial@0c1b0000"` (plus i2c1–12/spi1–12/sdhc2/pci-domain0).
- `/firmware/android` in base is an empty stub (phandle only; DTBO adds
  `compatible` + children, §7). Root `/ramoops` in base is likewise an
  empty stub — the real ramoops node arrives via DTBO (§7).

## 3. `/reserved-memory` in base DTB (full list, 14 children)

`#address-cells=<2>`, `#size-cells=<2>`, `ranges` present (empty).
Nine children carry a fixed `reg`; five are `shared-dma-pool` allocators
with no `reg`/`no-map` (size + alloc-ranges grades below).

| child | addr | size | no-map | compat / notes |
|---|---|---|---|---|
| `removed_regions@85800000` | 0x85800000 | 0x3700000 | yes | `removed-dma-pool` |
| `pil_adsp_region@0x8b200000` | 0x8b200000 | 0x1a00000 | yes | `removed-dma-pool`; `@0x` in name is literal |
| `spss_region@8ab00000` | 0x8ab00000 | 0x700000 | yes | `removed-dma-pool` |
| `modem_region@8cc00000` | 0x8cc00000 | 0x7000000 | yes | `removed-dma-pool` |
| `pil_video_region@93c00000` | 0x93c00000 | 0x500000 | yes | `removed-dma-pool` |
| `pil_mba_region@94100000` | 0x94100000 | 0x200000 | yes | `removed-dma-pool` |
| `pil_slpi_region@94300000` | 0x94300000 | 0xf00000 | yes | `removed-dma-pool` |
| `pil_ipa_gpu_region@95200000` | 0x95200000 | 0x100000 | yes | `removed-dma-pool` |
| `splash_region@9d600000` | 0x9d600000 | 0x2400000 | **no** | no compat; `label="cont_splash_mem"` |
| `adsp_region` | — (no reg) | size 0x800000 | no, `reusable` | `shared-dma-pool`, align 0x400000 |
| `qseecom_region` | — | size 0x1400000 | no, `reusable` | `shared-dma-pool`, align 0x400000 |
| `sp_region` | — | size 0x800000 | no, `reusable` | `shared-dma-pool`, align 0x100000 |
| `secure_region` | — | size 0x5c00000 | no, `reusable` | `shared-dma-pool`, align 0x200000 |
| `linux,cma` | — | size 0x2000000 | no, `reusable` | `shared-dma-pool`, `linux,cma-default`, align 0x400000 |

All five pools share `alloc-ranges = <0x0 0x0 0x0 0xffffffff>`
(addr 0, size 0xffffffff under 2/2 cells). **This base list is not the
runtime list** — DTBO moves five regions and adds six more (§7).

## 4. CPUs / PSCI / timer (base)

- `/cpus` (`#address-cells=<2>`, `#size-cells=<0>`): 8 CPU nodes
  `cpu@0..3` (`reg` 0x0–0x3) and `cpu@100..103` (`reg` 0x100–0x103), each
  `device_type="cpu"`, `compatible="arm,armv8"`, **`enable-method="psci"`**.
  Plus `cpu-map` (cluster0/cluster1) and `energy-costs` children.
- `/psci`: `compatible="arm,psci-1.0"`, **`method="smc"`** (only two props).
- Timer is under `/soc`, not `/timer`:
  - `/soc/timer`: `compatible="arm,armv8-timer"`,
    `interrupts` = 12 cells = **4 interrupts × 3 cells**,
    `clock-frequency = <0x124f800>` (19,200,000).
  - `/soc/timer@17920000`: `compatible="arm,armv7-timer-mem"`,
    `reg=<0x17920000 0x1000>`, same clock-frequency, no `interrupts`
    prop, 7 `frame@…` children.

## 5. UART nodes (base; DM vs HS are alternate drivers, same blocks)

Two node families overlap at the same addresses: `serial@…` (UARTDM,
`qcom,msm-uartdm-v1.4` + `qcom,msm-uartdm`, one 0x1000 window) and
`uart@…` (HSUART, `qcom,msm-hsuart-v14`, core 0x200 + BAM 0x25000 windows).
Labels below are base `__symbols__` entries. Pinctrl refs are given by
target-node name only.

| path | label | compat | reg[0] | base status | pinctrl (base) |
|---|---|---|---|---|---|
| `/soc/serial@0c16f000` | — (absent in base) | — | — | — | added by DTBO, §7 |
| `/soc/serial@0c170000` | `uartblsp1dm1` | msm-uartdm-v1.4 | 0xc170000/0x1000 | disabled | none |
| `/soc/serial@0c1b0000` | `uartblsp2dm1` | msm-uartdm-v1.4 | **0xc1b0000**/0x1000 | disabled | none (DTBO adds, §7) |
| `/soc/uart@c16f000` | `blsp1_uart1_hs` | msm-hsuart-v14 | 0xc16f000/0x200 + 0xc144000/0x25000 | disabled | sleep=`blsp1_uart1_sleep`, default=`blsp1_uart1_active` |
| `/soc/uart@c170000` | `blsp1_uart2_hs` | msm-hsuart-v14 | 0xc170000/0x200 + BAM | disabled | `blsp1_uart2_sleep` / `blsp1_uart2_active` |
| `/soc/uart@c171000` | `blsp1_uart3_hs` | msm-hsuart-v14 | **0xc171000**/0x200 + BAM | disabled | sleep=`blsp1_uart3_{tx,rxcts,rfr}_sleep`, default=`…_active` (3 nodes each) |
| `/soc/uart@c1af000` | `blsp2_uart1_hs` | msm-hsuart-v14 | 0xc1af000/0x200 + 0xc184000/0x25000 | disabled | `blsp2_uart1_sleep` / `blsp2_uart1_active` |
| `/soc/uart@c1b0000` | `blsp2_uart2_hs` | msm-hsuart-v14 | 0xc1b0000/0x200 + BAM | disabled | `blsp2_uart2_sleep` / `blsp2_uart2_active` |
| `/soc/uart@c1b1000` | `blsp2_uart3_hs` | msm-hsuart-v14 | 0xc1b1000/0x200 + BAM | disabled | `blsp2_uart3_sleep` / `blsp2_uart3_active` |

Naming caution: earlier phases call `serial@0c1b0000` "BLSP2 UART1" (DM
numbering, `uartblsp2dm1`); the HS node at the same address is labelled
`blsp2_uart2_hs`. They are the same hardware block under alternate drivers,
not two UARTs. Every UART node has exactly one interrupt (3 cells).
The stock console path is the DM node: header cmdline
`console=ttyMSM0 … earlycon=msm_serial_dm,0xc1b0000`, `/chosen/stdout-path`
→ `serial0` → `/soc/serial@0c1b0000`. All UARTs are `disabled` in base —
enabling happens in DTBO (§7). Parent `/soc` is `simple-bus`, 1/1 cells.

## 6. `/soc` inventory (base): 379 direct children, key compatibles

Presence only (full inventory is in the decompiled `.dts` in /tmp):

| block | node | compatible | base status |
|---|---|---|---|
| GCC | `/soc/qcom,gcc@100000` | `qcom,gcc-8998-v2` | absent (=ok) |
| TLMM pinctrl | `/soc/pinctrl@03400000` (symbol `tlmm`) | `qcom,msm8998-pinctrl` | absent (=ok) |
| UFSHC | `/soc/ufshc@1da4000` | `qcom,ufshc` | disabled → ok in DTBO |
| UFS PHY/ICE | `/soc/ufsphy@1da7000`, `/soc/ufsice@1db0000` | `qcom,ufs-phy-qmp-v3`, `qcom,ice` | disabled → ok in DTBO |
| DWC3 USB | `/soc/ssusb@a800000/dwc3@a800000` under `qcom,dwc-usb3-msm` wrapper | `snps,dwc3` | absent (=ok) both |
| SPMI | `/soc/qcom,spmi@800f000` | `qcom,spmi-pmic-arb` | absent (=ok) |

SPMI children: `qcom,pm8998@0`, `qcom,pm8998@1`, `qcom,pmi8998@2`,
`qcom,pmi8998@3`, `qcom,pm8005@4`, `qcom,pm8005@5` (all `qcom,spmi-pmic`).
Also present (one line each): GICv3 + ITS, `qcom,pcie@01c00000`, `qcom,ion`,
`qcom,qseecom@86600000`, smem/glink/rpm-smd plumbing, camera `qcom,msm-cam`,
mdss display blocks, I2C/SPI QUPs, SLIMbus audio. `/soc` direct-child count
379 in base; 398 after DTBO (+19, §7). Total base nodes 2048 incl. root.

## 7. DTBO idx12 vs base (path-level diff)

Idx12 is a `/plugin/` overlay FDT (no root props): **118 `fragment@N`**
nodes + `__symbols__` (86 props), `__fixups__` (106 symbols),
`__local_fixups__`. Targets are `<&label>` phandles resolved through
`__fixups__` (`/fragment@N:target:0`) against base `__symbols__` — 56
distinct target paths, every fragment resolved, none unresolved.
Applying fragments sequentially (standard libfdt order) onto a copy of
base: **106 added node paths** (topmost missing node per subtree) and
**355 prop assignments added/changed** (incl. repeat overwrites).
No fragment targets `/memory`, `/chosen`, `/cpus`, `/psci`, or any timer
node — those reach the kernel only via ABL runtime patching.

### 7a. Reserved memory (fragments 95–100) — runtime map differs from §3

Five `reg` overrides (fragment → node: base → merged):

| frag | node | merged addr/size |
|---|---|---|
| 96 | `pil_ipa_gpu_region@95200000` | 0x95a00000 / 0x100000 |
| 97 | `pil_slpi_region@94300000` | 0x94b00000 / 0xf00000 |
| 98 | `pil_mba_region@94100000` | 0x94900000 / 0x200000 |
| 99 | `pil_video_region@93c00000` | 0x94400000 / 0x500000 |
| 100 | `modem_region@8cc00000` | 0x8cc00000 / **0x7800000** (size grows) |

Six additions (fragment 95 → `/reserved-memory`): `ramoops_region@b0000000`
0xb0000000/0x200000 `no-map`, `alt_ramoops_region@b0e00000`
0xb0e00000/0x200000 `no-map`, `ramoops_meta_region@affff000`
0xaffff000/0x1000 `no-map`, `bootloader_log_region@affffc000`
0xaffffc000/0x3000 `no-map` (all four `removed-dma-pool`);
`crash_fb_mem@b0200000` 0xb0200000/0xc00000 and `easel_mem@96000000`
0x96000000/0x4000000 (no compat, `linux,contiguous-region`, not no-map).
Fragment 95 also merges into existing `splash_region@9d600000` adding
`status="disabled"` (reg unchanged). Merged `/reserved-memory` = 20
children. Fragment 101 then adds the consumers under `/soc`:
`ramoops` (`compatible="ramoops"`, memory-region phandles into the above),
`access_ramoops@0/1`, `crash_fb`, `bootlog`, `bootloader_log`
(`htc,bldr_log`), and tweaks `qcom,wdt@17817000` (`qcom,bark-time`).

### 7b. UART / aliases

- fragment 106 → `/soc/serial@0c1b0000`: `status disabled→ok`, adds
  `pinctrl-names="default"`, `pinctrl-0` → TLMM `uart_console_active`.
  This is the stock console enable.
- fragment 102 → `/soc/uart@c171000`: `status disabled→ok` only
  (BLSP1 UART3 HS; its base pinctrl sleep/default sets are untouched).
- fragment 66 → `/soc`: adds `serial@0c16f000` (UARTDM, reg
  0xc16f000/0x1000, label `esl_console`, pinctrl `esl_console_{active,sleep}`,
  no `status` prop) for the Easel/mnh block, plus `mnh-sm`, `mnh_thermal`,
  `thermal-zones`. Fragment 61 → `/aliases`: adds
  `serial1 = "/soc/serial@0c16f000"`.
- Everything else stays disabled: `serial@0c170000`, `uart@c16f000`
  (DM sibling now occupies its address), `uart@c170000`, `uart@c1af000`,
  `uart@c1b0000` HS, `uart@c1b1000`. Final merged UART states:
  DM `0xc1b0000` ok, HS `0xc171000` ok, DM `0xc16f000` present-ok,
  all other UARTDM/HS nodes disabled.

### 7c. Touch (fragments 46, 47, 111, 113) — both variants in DT, one bus live

Fragment 46 targets `/soc/i2c@c179000` (i2c_5): adds touch child
`ftm4_fts@49`, `compatible="stm,ftm4_fts"`, `status="ok"` (overlay sets
the *controller* `status="disabled"` at that point). Fragment 111 later
sets the same controller `status="ok"`. Fragment 47 → `/soc`: merges a
`spi@c179000` (`qcom,spi-qup-v2`, status ok at that point) with child
`sw49408` (`lge,sw49408`, status ok). Fragment 113 finally sets
`/soc/spi@c179000` `status="disabled"`. Sequential-merge result:
**I2C live with STM FTM4 touch; SPI node present but disabled with its
sw49408 child** — variant selection is by parent-bus status, both nodes
must survive into the runtime DTB. (Assumes libfdt fragment order = node
order; ABL behaviour **[VERIFY]**, §9.)

### 7d. Panel/display (fragments 15–28, 70–91)

24 panel-definition nodes added under `/soc/qcom,mdss_mdp@c900000`:
`qcom,mdss_dsi_sw43402_dsc_qhd_cmd{,_rev1,_rev2}`,
`qcom,mdss_dsi_sw49408_dsc_qhd_cmd`, six `…nt35597_…wqxga…`,
`…sharp_4k_dsc_{video,cmd}`, `dsi_jdi_qhd_{video,dualmipi_cmd}`,
`…sharp_1080p_cmd`, `…jdi_1080p_video`, `…dual_sharp_1080p_120hz_cmd`,
`…jdi_a407_wqhd_cmd`, four `…sim…/…dual_sim…`, `…s6e3ha3_amoled_wqhd_cmd`,
`…nt36850_truly_wqhd_cmd`. Plus `/soc/dsi_panel_pwr_supply{,_no_labibb}`,
`/soc/sw49408_dsc_qhd_panel_pwr_supply`, TLMM pin sets for sw43402.
Selection/config props: fragment 26 → `/soc/qcom,mdss_dsi@0` adds
`hw-config="single_dsi"`; fragment 27 → `…/qcom,mdss_dsi_ctrl0@c994000`
adds boolean `qcom,dsi-pref-prim-pan` (empty prop — a presence flag, not a
phandle), platform gpio props (reset/te/extra-ldo/error-detect, TLMM
phandles), `interrupts`, pinctrl `mdss_{default,sleep}`; fragment 25 →
mdss_mdp adds `qcom,mdss-pref-prim-intf`; fragment 28 sets ctrl1
`status="disabled"`; fragment 23 enables `qpnp-labibb-regulator`
(`disabled→okay`, adds ibb/lab children); fragments 16/18/20/24 merge
`qcom,cont-splash-memory` under fb_primary clearing
`linux,contiguous-region`; fragments 31/108 set hdmi-tx/dp-ctrl
`status="disabled"`. Which of the 24 panels is actually probed is a
kernel-side panel-ID match — not encoded in DTBO beyond the flags above.

### 7e. Storage / USB / PCIe enablement

- UFS: fragments 103–105 set `/soc/ufsphy@1da7000`, `/soc/ufshc@1da4000`,
  `/soc/ufsice@1db0000` `disabled→ok` and add their regulator supply props
  (vdda/vcc/vccq/vccq2 names only here).
- USB: fragments 92–94 touch only init-sequence/PDO props
  (`qcom,qusb-phy-*-init-seq` on `/soc/qusb@c012000`,
  `qcom,qmp-phy-init-seq` on `/soc/ssphy@c010000`, USB-PD props on
  `qcom,usb-pdphy@1700`, `vbus-supply` re-point). No status change on
  `ssusb`/`dwc3` (already status-less = ok in base).
- PCIe: fragment 62 rewrites `reg`/`ranges` of `/soc/qcom,pcie@01c00000`
  (config-window translation changes; values in /tmp `.dts` only).

### 7f. Everything else (one line per group)

Battery/charger/FG prop sets on pmi8998 charger+fg+bcl (frag 7–11, 115);
PMIC/PMI GPIO nodes enabled + configured (frag 6, 13, 34, 40–42, 57, 58,
107); VADC/ADC-TM channel children added (frag 4, 5, 14, 112, 116, 117);
power-on debounce props (frag 12); audio: sound-tavil reconfig +
tasha/tavil codec merges, external-amp props, mi2s lines (frag 32, 33);
camera: six `qcom,cci@ca0c000` children actuator/ois/eeprom×2/camera×2
(frag 55, 56) + camera-flash node; fingerprint `fp_fpc1020` (frag 48);
NFC `nq@28` on i2c@c1b6000 + ESE `ese@0` on spi@c175000 (frag 38, 39 —
containers enabled); BT `bt_wcn3990` (frag 36); Easel `bcm15602@8` +
pins (frag 63, 64); haptics `drv2624@5a` (frag 69), `vibrator@fd8c3420`
(frag 43); `gpio_keys`+`hall_ic` (frag 1, 29); LEDs flash/torch/switch
statuses + rgb props (frag 50–54, 67); `wil6210` disabled (frag 109);
sensor-information children (frag 3, 114); regulators ldo6/l18/l19/l28
tweaks (frag 35, 37, 44, 45); `/firmware/android` gains
`compatible="android,firmware"` + `vbmeta`/`fstab` children (frag 110,
Android-only — shim/kernel should ignore).

New direct `/soc` children from DTBO (19): `gpio_keys`, `qcom,battery-data`,
`sw49408_dsc_qhd_panel_pwr_supply`, `bt_wcn3990`, `vibrator@fd8c3420`,
`fp_fpc1020`, `qcom,camera-flash@0`, `serial@0c16f000`, `mnh-sm`,
`mnh_thermal`, `thermal-zones`, `dsi_panel_pwr_supply`,
`dsi_panel_pwr_supply_no_labibb`, `access_ramoops@0`, `access_ramoops@1`,
`ramoops`, `crash_fb`, `bootlog`, `bootloader_log`.

## 8. Shim-relevant conclusions

**Authoritative input is ABL's runtime DTB (base+idx12+ABL patches), never
the shipped base alone.** Shipping-base numbers above are for host-side
development fixtures and for predicting ABL output; the shim consumes `x0`.

ABL must patch at runtime (all **[UNKNOWN]** values — probe required):
`/memory/reg` (shipped 0x0/0x0), `/chosen/bootargs` (shipped stub →
full cmdline incl. `androidboot.dtbo_idx=12`), and
`/chosen/linux,initrd-start/end` (**absent** in shipped base+merged — the
current shim `boot/shim_main.c` dies without them). Presumably ABL also
keeps `/chosen/stdout-path` valid; whether it rewrites it is unknown.

Shim must preserve from the ABL DTB:
- `/memory` and the **merged** `/reserved-memory` (20 children incl. the
  five relocated PIL/modem regions and ramoops/crash_fb/easel/bootloader_log
  regions) verbatim — never hand-author; base-only maps hand TZ/modem RAM
  to the allocator (ipa_gpu/slpi/mba/video each moved +0x800000,
  modem grew to 0x7800000).
- `/chosen/stdout-path="serial0"` **and** `/aliases/serial0` (both already
  present — `stdout-path` is *not* missing in stock DTB, correcting the
  earlier efiboot-gap hypothesis for the ABL path). The repo kernel probe
  (`kernel/qcuartdm.c`, `fdt_find_cons`) is written to resolve the alias
  form; safest shim belt-and-braces is to also accept/verify the full path
  `/soc/serial@0c1b0000` resolves to a `qcom,msm-uartdm-v1.4` node whose
  merged status is `ok` (DTBO frag 106). Do not synthesize a new alias.
- Both touch variants (`ftm4_fts` under I2C-ok, `sw49408` under SPI-disabled)
  and all 24 panel nodes + `hw-config`/`qcom,dsi-pref-prim-pan` flags;
  drivers bind by compatible + parent status. Stripping "unused" variants
  breaks the other panel/touch population.
- `/cpus` (8× `enable-method="psci"`), `/psci` `method="smc"`,
  `/soc/timer` (4 interrupts), GCC/TLMM/SPMI nodes as merged (DTBO flips
  UFSHC/PHY/ICE and the two UARTs to ok; GCC/TLMM/DWC3 gain no status).

Shim must patch on its copy:
- `/chosen/bootargs`: replace ABL/Android cmdline with OpenBSD args
  (drop `androidboot.*`/`rcupdate.*`); add `openbsd,boothowto` etc. only if
  the kernel FDT path requires them (no `openbsd,*` props exist in stock DT).
- Strip `/chosen/linux,initrd-*` after loading the ELF from the ramdisk
  field (props exist only in the runtime DTB).
- Nothing for `/memory`/`/reserved-memory`. Optional later: simplefb node
  for splash (no framebuffer node/`simple-framebuffer` compat exists in
  stock DT — only `cont_splash_mem` reservation + panel nodes; format **[UNKNOWN]**).

Missing-for-OpenBSD check: `stdout-path` present (alias form); console node
present and enabled post-DTBO; no EFI mmap (kernel FDT fallback to
`/memory`+`/reserved-memory` is the path); no `chosen` initrd in shipped DT
(runtime-only, above).

## 9. Uncertainties

1. **ABL runtime patching unknown**: final `/memory` value, assembled
   `/bootargs`, `linux,initrd-*` values, final DTB load PA, and whether ABL
   rewrites `/chosen/stdout-path` all need a dummy-payload/`fastboot boot`
   probe. Host merge here predicts base+idx12 only.
2. **Fragment apply order**: assumed libfdt node order (matters for
   i2c@c179000/spi@c179000 final status, §7c, and any repeated prop).
   ABL's overlay engine order/phandle-fixup handling **[VERIFY]**.
3. **Panel/touch population**: DTBO carries all variants; which panel and
   touch chip a given unit has (panel-ID/strapping) is kernel/hw state,
   not in DT. `qcom,dsi-pref-prim-pan` is a boolean flag, not a selection.
4. **UART clock/pin state at handoff**: DTBO sets `uart_console_active`
   pinctrl for `serial@0c1b0000`, but GCC clock enable state left by ABL/XBL
   and retail pin reachability remain unverified (prior phases).
5. **ramoops preservation** across ABL warm reboot still unverified;
   regions exist in merged DT (§7a) but survival is a runtime property.
6. `dtc` warnings on standalone overlay decompile (221 lines) are expected
   artifacts of missing base context (cells/phandles), not DTBO corruption;
   all 106 `__fixups__` symbols resolved against base `__symbols__`.

## Appendix A — reproducible extraction + parse commands

Extraction script (run under `/tmp/opencode/taimen-dtb/`, never in repo;
asserts re-verify every pinned offset):

```python
#!/usr/bin/env python3
"""Extract (to /tmp only) base DTB appended in boot.img kernel + DTBO idx12."""
import struct, pathlib, hashlib, json
BOOT = pathlib.Path("/tmp/opencode/taimen-factory/inner/boot.img")
DTBO = pathlib.Path("/tmp/opencode/taimen-factory/inner/dtbo.img")
OUT = pathlib.Path("/tmp/opencode/taimen-dtb"); OUT.mkdir(parents=True, exist_ok=True)
FDT_MAGIC = 0xD00DFEED
boot = BOOT.read_bytes(); assert boot[:8] == b"ANDROID!"
(kernel_size, kernel_addr, _) = struct.unpack_from("<III", boot, 8)
page_size = struct.unpack_from("<I", boot, 36)[0]; assert page_size == 4096
LZ4_FRAME_LEN = 14594715                      # Phase C.2 LZ4 chunk-API length
base_off = 4096 + LZ4_FRAME_LEN
assert struct.unpack_from(">I", boot, base_off)[0] == FDT_MAGIC
base_size = struct.unpack_from(">I", boot, base_off + 4)[0]
assert base_off + base_size == 4096 + kernel_size
idx = boot.find(struct.pack(">I", FDT_MAGIC), 4096)   # cross-check: == base_off
assert idx == base_off, idx
base = boot[base_off:base_off + base_size]
dtbo = DTBO.read_bytes()
magic, total, hdr, esz, count, eoff, pgs, ver = struct.unpack_from(">8I", dtbo, 0)
off = sz = None
for i in range(count):
    s_, o_, id_, rev = struct.unpack_from(">4I", dtbo, eoff + i * esz)
    if i == 12: sz, off = s_, o_
assert struct.unpack_from(">I", dtbo, off)[0] == FDT_MAGIC
assert struct.unpack_from(">I", dtbo, off + 4)[0] == sz
ov = dtbo[off:off + sz]
(OUT / "taimen-base.dtb").write_bytes(base)
(OUT / "taimen-dtbo12.dtb").write_bytes(ov)
print("base", base_off, len(base), hashlib.sha256(base).hexdigest())
print("dtbo12", off, sz, hashlib.sha256(ov).hexdigest())
```

Commands (host has no bare `python3`/`dtc`; use the repo's nix shell):

```sh
nix shell nixpkgs#python3 nixpkgs#dtc -c python3 /tmp/opencode/taimen-dtb/extract.py
nix shell nixpkgs#python3 -c python3 tools/fdt_check.py --human /tmp/opencode/taimen-dtb/taimen-base.dtb
nix shell nixpkgs#python3 -c python3 tools/fdt_check.py --human /tmp/opencode/taimen-dtb/taimen-dtbo12.dtb
nix shell nixpkgs#dtc -c sh -c '
  dtc -I dtb -O dts -o /tmp/opencode/taimen-dtb/taimen-base.dts  /tmp/opencode/taimen-dtb/taimen-base.dtb
  dtc -I dtb -O dts -o /tmp/opencode/taimen-dtb/taimen-dtbo12.dts /tmp/opencode/taimen-dtb/taimen-dtbo12.dtb'
```

Tree walks/diff used `tools/fdt_check.py` internals (`_parse_header`/
`_parse_tree`) from throwaway `/tmp/opencode/taimen-dtb/analyze*.py`:
parent-cell-aware `reg` decoding, phandle→path map for pinctrl refs,
`__fixups__` `:target:0` resolution via base `__symbols__`, and sequential
overlay merge (added-node / prop-change accounting in §7). No extracted
blob or `.dts` was copied into the repository — only this `.md` was added.
