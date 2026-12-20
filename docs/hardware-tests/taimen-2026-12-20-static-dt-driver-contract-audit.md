# Static DT-to-driver contract audit (host-only, 2026-12-20)

Scope: every DT contract the port's drivers and shim rely on,
checked against the factory merged DTB (static values) and, where
the Android characterization could read them, the live device.
**No device command was run for this audit** (runtime side reuses
`taimen-2026-12-20-android-readonly.md` evidence only), no driver
was changed, nothing was built.

Trust levels per row (kept separate; do not collapse):

- **STATIC** — proven in the factory merged DTB
  (`/tmp/opencode/dtdiff-work/merged.dts`, built by
  `tools/merge_taimen_dtb.sh` from the durable factory images;
  checker PASS).
- **RUNTIME** — actually read on the real device during the
  read-only characterization (node *names* and the few readable
  props; DT property *values* were Permission denied, A05).
- **OPENBSD-HW** — behavior of our kernel/shim code on real
  hardware. **Nothing is confirmed at this level yet**; every row
  ends UNPROVEN here until Gate 3/4/5 probes and a first boot run.

## 1. GCC (`kernel/qc8998gcc.c`) vs `/soc/qcom,gcc@100000`

Static node: `compatible = "qcom,gcc-8998-v2"`,
`reg = <0x100000 0xb0000>`, `#clock-cells = <1>`,
`#reset-cells = <1>`, no `#power-domain-cells`.

| Contract | Static DT | Driver expectation | Runtime | OpenBSD-HW |
|---|---|---|---|---|
| Compatible / ID space | downstream `gcc-8998-v2` | matches downstream branch (`qc8998gcc.c:518`), reset ID space selected from compatible (`:573`) | node exists (A06/A09); value denied | UNPROVEN |
| Register window | base `0x100000`, size `0xb0000` | min size `0x52008` (`:193`); highest used branch offset `0x88014` (USB, `:251`) inside window | as static (name-level) | UNPROVEN |
| Clock cells format | 1 cell per clock | single-ID provider (`cells[0]`) | denied | UNPROVEN |
| USB wrapper clocks | `b3b4e2cb 9ea4c2d9 c5c3fbe8 a800b65a d0b65c92 f79c19f6` ("core,iface,bus_aggr,utmi,sleep,xo") | xlate: 116, 71, 32, 117, 118 real branches (`:405-409`); `xo` (cxo_dwc3_clk) has no upstream ID → dummy no-op | denied | UNPROVEN (xo relies on firmware-left-on) |
| QUSB2 PHY clocks | `b867b147` ("ref_clk_src"), `53351d25` ("ref_clk") | `53351d25`→170 real (`:410`); `b867b147` unresolved → dummy | denied | UNPROVEN |
| SS PHY clocks | `d9a36e0 f279aff2 b867b147 b6cc8f00` | none translated (all dummy) | denied | UNPROVEN (SS deferred by design) |
| Resets | wrapper `resets=<gcc 7>` ("core_reset"); qusb `<gcc 0>`; ssphy `<gcc 8,9>` | downstream table 7→`0xf000`, 0→`0x12000`, 8→`0x50020`, 9→`0x50024` (`:262-268`) | denied | UNPROVEN (deassert-only in practice) |
| Clock rates | wrapper `qcom,core-clk-rate=<120000000>`, `…-hs=<60000000>` | USB SRC IDs get ROOT_EN refcounting only; no RCG rate programming for USB IDs (UART RCG path is separate) | denied | UNPROVEN — firmware-rate assumption |
| GDSC | no `#power-domain-cells` on GCC; wrapper has only `USB3_GDSC-supply` | GDSC stub is a documented no-op (C.13/A3) | denied | UNPROVEN (stub unreachable statically; upstream `qcdwusb` power call has no static provider to consume) |

Finding F1: every hashed USB/UART clock the HS path needs is in
the driver's translation table with a real branch register;
the three unresolved hashes (`xo` f79c19f6, qusb `ref_clk_src`
b867b147, all SS-PHY clocks) degrade to dummy no-ops — correct
only if firmware leaves those clocks running.

## 2. TLMM (`kernel/qc8998tlmm.c`) vs `/soc/pinctrl@03400000`

Static node: `compatible = "qcom,msm8998-pinctrl"`,
`reg = <0x3400000 0xc00000>`, `#gpio-cells = <2>`,
`#interrupt-cells = <2>`, `interrupts = <0 0xd0 0>` (summary
SPI 208; the node carries no own `interrupt-parent` — parent
is the root `interrupt-parent = <0x01>` →
`/soc/interrupt-controller@17a00000`, `arm,gic-v3`).

| Contract | Static DT | Driver expectation | Runtime | OpenBSD-HW |
|---|---|---|---|---|
| Compatible / reg | as above | match `qcom,msm8998-pinctrl` only (`qc8998tlmm.c:395`); header expects reg `0x3400000/0xc00000` (`:21`) | platform dev `3400000.pinctrl`, parent of gpiochip0 (A07) | UNPROVEN |
| GPIO cells | 2 | driver parses pin+flags form | denied | UNPROVEN |
| Summary interrupt | SPI 208 (`0xd0`) | summary handler + registered FDT interrupt-controller when DT interrupt present (header `:95-119`) | GICv3 present, `msmgpio` IRQ lines exist (A08, different driver) | UNPROVEN |
| Pin count | **no `ngpios` property in DT** | hard-coded 150 from Linux `msm8998_pinctrl_soc_data` (`:64-67,225`), deliberately not DT-derived (window is sparse 3×1MB banks) | gpiochip0 exists; `ngpio` denied | UNPROVEN — 150 is Linux-sourced, not DT-confirmed |

Finding F2: address/compatible/cells/summary-IRQ all align;
pin count is the one driver constant with no DT source —
correctness rides on the Linux soc-data it was copied from.

## 3. UARTDM (`kernel/qcuartdm.c`) vs console node

Static console contract (`/soc/serial@0c1b0000`, DTBO frag106):

- `compatible = "qcom,msm-uartdm-v1.4", "qcom,msm-uartdm"` —
  driver tries exactly these via `fdt_find_cons`
  (`qcuartdm.c:448-449`). ✔ STATIC
- `reg = <0xc1b0000 0x1000>`; `interrupts = <0 0x72 0>`
  (GIC SPI 114). ✔ STATIC
- `status = "ok"`; `/aliases serial0 = "/soc/serial@0c1b0000"`;
  `/chosen stdout-path = "serial0"` (checker PASS 1–3). ✔ STATIC
- `clocks = <gcc 0x1e1965a3, gcc 0x8f283c1d>` ("core","iface")
  → driver xlate 69 (BLSP2 UART2) / 54 (BLSP2 AHB), both real
  branches with ROOT_EN + rate path. ✔ STATIC
  `clock_enable_all()` is called on this node at consinit and
  attach (`qcuartdm.c:461,1184`).
- `pinctrl-0` with `pinctrl-names = "default"` only; driver
  attaches `pinctrl_byname(..., "default")` (`:1188`). ✔ STATIC
- Base nodes for contrast: `uart@c1b0000` (hsuart-v14,
  `disabled`, same clock hashes, BAM regs) and `uart@c171000`
  (`ok`, hashes `c3298bd7`→53 / `8caa5b4f`→37) — the Android
  `ttyHS0` path. Two node families, one hardware block each;
  no contradiction (see DT-diff audit).
- Baud source: DT carries no rate; driver assumes the
  firmware-left 19.2 MHz XO-derived core clock (header `:205-207`).
  **UNKNOWN** statically and at runtime (A19: not verifiable
  without opening the tty). OPENBSD-HW UNPROVEN.

## 4. DWC3 (`kernel/qcdwc3dev.c`, `kernel/qcqusb2phy.c`) vs ssusb

Static wrapper `/soc/ssusb@a800000`:
`compatible = "qcom,dwc-usb3-msm"`,
`reg = <0xa800000 0xf8c00 0xc016000 0x400>`
(`core_base`, `ahb2phy_base`), clocks/resets as §1,
interrupts `hs_phy_irq` SPI 347, `ss_phy_irq` SPI 243,
`pwr_event_irq` SPI 180. Core `/soc/ssusb@a800000/dwc3@a800000`:
`compatible = "snps,dwc3"`, `reg = <0xa800000 0xcd00>`,
`interrupt-parent` GIC, `interrupts = <0 0x83 0>` (SPI 131),
`usb-phy = <&qusb2phy(0x34) &ssphy(0x7b)>`.

| Contract | Static DT | Driver expectation | Runtime | OpenBSD-HW |
|---|---|---|---|---|
| Core compatible | `snps,dwc3` | match requires it (`qcdwc3dev.c` dwc3dev_match) | UDC `a800000.dwc3` exists (A12) | UNPROVEN |
| `dr_mode` | **absent** on wrapper and core | negative gate: claim when absent-or-peripheral, reject host/otg (dwc3dev_match) | role device/sink (A13/A14, Android config) | UNPROVEN |
| Register window | core reg size `0xcd00` | attach requires ≥ `0xcb00` (dwc3dev_attach) | denied (values) | UNPROVEN |
| QSCRATCH window | wrapper reg0 size `0xf8c00` | poke maps reg0+`0xf8800` size `0x400` (`:83-84,365`); `0xf8800+0x400 == 0xf8c00` — fits **exactly** at the boundary | denied | UNPROVEN |
| PHY link | `usb-phy[0]` = QUSB2 (phandle 0x34), `[1]` = SS QMP (0x7b) | `phy_enable_prop_idx("usb-phy", 0)` at attach → enables the HS PHY first | phy devices present (A09); attrs denied | UNPROVEN |
| Interrupts | core SPI 131; wrapper PHY/power IRQs 347/243/180 | driver is polled; attaches no interrupt handler (by design) | IRQ names exist in Android (A08) | UNPROVEN (polling only) |
| Wrapper clocks/resets | §1 hashes + reset 7 | consumed by upstream `qcdwusb` glue (`clock_enable_all`/`reset_deassert_all`, patch 0004), not by qcdwc3dev itself | denied | UNPROVEN |
| QUSB2 PHY device | `qcom,qusb2phy-v2`, reg `c012000/0x2a8` (+TCSR/efuse windows), reset 0, init-seq tables present | `qcqusb2phy` (patch 0007): register sequence from Linux tables; supplies best-effort (no RPM provider; firmware state assumed, driver header `:60-69`) | device present (A09) | UNPROVEN |

Finding F3: the QSCRATCH guard condition is met with **zero
margin** (`off+size == window size`); any future reg-size
shrink in a regenerated DTB would silently skip the poke
(driver printf+continue, by design) — worth watching, not a
current mismatch.

## 5. Reserved memory (20) vs shim placement / ramoops / splash

Static `/reserved-memory` children with `reg` (15) and shim
treatment (`boot/shim_main.c`): children with `reg` **and**
`no-map` (12) go into the avoid-list for the 64 MiB VA load
block (`:324-327,610-628`); name scans set ramoops/splash
pointers (`:293-322`); three `reg` regions without `no-map`
are **not** avoided (by design: reusable/output):
`easel_mem@96000000`, `crash_fb_mem@b0200000`,
`splash_region@9d600000` (status `disabled` statically —
the shim's splash scan checks name+reg only, so FB0 dots do
not depend on that status).

| Region (static reg/size) | no-map | Shim/kernel use |
|---|---|---|
| `ramoops_region@b0000000` `0x200000` | yes | shim ramoops record target (name+reg scan) |
| `ramoops_meta_region@affff000` `0x1000` | yes | avoided by placement |
| `alt_ramoops_region@b0e00000` `0x200000` | yes | avoided |
| `bootloader_log_region@affffc000` `0x3000` | yes | avoided (contiguous below meta) |
| `removed_regions@85800000` `0x3700000` | yes | avoided |
| `pil_adsp@8b200000/1a00000`, `modem@8cc00000/7800000`, `pil_mba@94900000/200000` (name@94100000!), `pil_slpi@94b00000/f00000` (name@94300000!), `pil_video@94400000/500000` (name@93c00000!), `pil_ipa_gpu@95a00000/100000` (name@95200000!), `spss@8ab00000/700000` | yes (all) | avoided; node-name unit addresses **disagree with reg** for the four PIL regions — shim and kernel must (and do) use `reg`, never the name suffix |
| `easel_mem@96000000/4000000`, `crash_fb_mem@b0200000/c00000`, `splash_region@9d600000/2400000` (disabled) | no | not avoided; splash = FB0 dot target |
| `adsp_region`, `linux,cma`, `qseecom_region`, `secure_region`, `sp_region` (alloc-ranges only, no reg) | n/a | dynamic allocation pools; no static placement impact |

Runtime side: names/bases confirmed (A05/A06, values denied) —
sizes and `no-map` flags at runtime are **UNKNOWN** (property
values denied), so avoid-list equality at runtime is UNPROVEN.

Two shim preconditions style the Gate-4 measurement (static
derivations, not new bugs):

- **F4 (`/memory`):** static `/memory reg = <0 0>` parses as one
  zero-size range; the VA placement loop requires the 64 MiB
  block inside a single `/memory` range when any range was
  parsed (`shim_main.c:629-641`). If ABL does not patch
  `/memory` in the appended DTB it hands the shim, placement
  cannot converge (`die`). Whether ABL patches *our appended*
  DTB is exactly what the first kernel boot will measure.
- **F5 (`/chosen`):** static `/chosen` has only `bootargs` +
  `stdout-path` — no `linux,initrd-start/end`. The shim dies
  without them (`:448`). ABL must inject initrd bounds into
  the loaded DTB (as it does for Android); the P1 probe prints
  the chosen/initrd contract *before* any kernel exists, which
  is the planned measurement for F4/F5-class unknowns.

## Summary of findings

- No compatible-string, register-window, clock-hash, reset-ID,
  IRQ-number or phandle-order mismatch was found between the
  static merged DTB and qc8998gcc / qc8998tlmm / qcuartdm /
  qcdwc3dev / qcqusb2phy / shim expectations. (F1–F3 are
  margin/assumption notes, not mismatches.)
- Deliberate firmware-state assumptions (all OPENBSD-HW
  UNPROVEN): `xo` + qusb `ref_clk_src` clocks left running;
  USB RCG rates left at firmware values (120/60 MHz props are
  not programmed by our GCC driver); UART baud source;
  TLMM pin count 150 from Linux soc-data (no DT `ngpios`).
- Runtime-confirmed items are existence/topology only (node
  names, UDC presence + `sys.usb.controller`, device role,
  HS link, `ttyHS0` binding to the *other* UART instance,
  MemTotal, GIC inventory, gpiochip parents). Every DT
  property value at runtime remains UNKNOWN (denied).
- F4/F5 are the concrete static predictions the P1/kernel
  boots will test: ABL patching of `/memory` and injection of
  `/chosen/linux,initrd-*` into the appended DTB.

## Closing confirmation

Host-only audit; no device command run, no driver/kernel/shim
change, no artifact rebuilt. Gate 3/4/5 and §7 remain unsigned;
unlock remains NO-GO. This audit upgrades *static* contract
confidence only — OpenBSD-HW remains UNPROVEN everywhere above.
