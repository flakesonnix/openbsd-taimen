# C.9 hardware data — MSM8998 GCC / TLMM / UART (taimen)

Metadata only: no DTB/DTBO blobs or `.dts` dumps are committed. Extractions
and decompilations lived only under `/tmp` on this host
(`/tmp/opencode/c9-hw/` for this task; identical to the earlier C.5
extraction in `/tmp/opencode/taimen-dtb/`). Values below are hardware-layout
facts for the GCC/TLMM/UARTDM driver agents.

**Source column key:** `base` = shipped base DTB appended in `boot.img`;
`ov12` = DTBO entry 12 standalone; `merged*` = base+ov12 as produced by a
host-side sequential libfdt-order merge (all 118 fragments resolved and
applied in document order; `__fixups__` placeholder cells patched from base
`__symbols__`). The merge is a prediction of the ABL runtime tree, **not**
the runtime tree itself (see §7).

## 0. Provenance

| artifact | offset / size | sha256 |
|---|---|---|
| `boot.img` (factory `RP1A.201005.004.A1`) | 41,943,040 B | `f543d48a…020febd` |
| base DTB appended in `boot.img` kernel field | file off 14,598,811 (=4096+14,594,715), len 392,041 | `81879379…286b0d9` |
| `dtbo.img` | 8,388,608 B | `a353f1f1…c612b37` |
| DTBO entry 12 (id `0xa90`) | file off 991,586, len 120,390 | `902a61e3…1c32e9b0` |

Method: byte-slice extraction (offsets above) → `dtc -I dtb -O dts`
(DTC 1.8.1 via `nix shell nixpkgs#dtc`) → raw-cell reads with the repo's
stdlib FDT parser (`tools/fdt_check.py` internals, read-only) + sequential
overlay merge. Re-decompilation this task was byte-identical to the C.5
`.dts` files. `/soc` parent cells for all `reg` decoding below:
`#address-cells=<1>`, `#size-cells=<1>`, `ranges=<0x0 0x0 0x0 0xffffffff>`
(`simple-bus`, phandle `0x248`) — so a one-cell `reg` pair is the absolute
PA window. Phandle values quoted are the **shipped base** values; the
runtime numbering ABL assigns is **[UNKNOWN]** — drivers must resolve
phandles dynamically, never hardcode `0x3e`/`0x90`/`0x331`.

## 1. GCC — `/soc/qcom,gcc@100000`

| prop | base (= merged*) | source |
|---|---|---|
| label / phandle | `clock_gcc` / `0x3e` (62) | base |
| `compatible` | `"qcom,gcc-8998-v2"` (single entry) | base |
| `reg` | `<0x00100000 0x000b0000>` (addr 0x100000, size 0xb0000) | base |
| `reg-names` | `"cc_base"` | base |
| `#clock-cells` | `<0x1>` | base |
| `#reset-cells` | `<0x1>` | base |
| `status` | **absent** (= ok/enabled) | base, merged* |
| children | 0 | base |

GCC's own input props — all **absent** (0 refs each): `clocks`,
`clock-names`, `power-domains`, `#power-domain-cells`, `resets`. The only
supply props are `vdd_dig-supply=<0x57>` →
`/soc/qcom,rpm-smd/rpm-regulator-smpa1/regulator-s1-level`
(`pm8998_s1_level`) and `vdd_dig_ao-supply=<0x58>` →
`…/regulator-s1-level-ao` (`pm8998_s1_level_ao`).

Inbound reference counts (counted in `clocks` props only, at even cells —
stride 2 given `#clock-cells=<1>`; a pair is `(phandle, id-cell)`):

| relation to GCC `<0x3e …>` | base | merged* |
|---|---|---|
| `clocks` pairs | **338 pairs in 166 nodes** | **344 pairs in 170 nodes** |
| `power-domains` pairs | **0** (no `power-domains` prop anywhere in base; 0 DTBO power-domain fixups) | **0** |
| `resets` pairs (bonus) | 8 pairs in 5 nodes, small ids: `ufshc@1da4000 <0x3e 6>`, `ssusb@a800000 <0x3e 7>`, `qusb@c012000 <0x3e 0>`, `ssphy@c010000 <0x3e 8> <0x3e 9>`, `qcom,pcie@01c00000 <0x3e 0xb> <0x3e 0xa> <0x3e 0xa>` | same 8/5 |

DTBO delta to the clock count (net +6 pairs / +4 nodes; the standalone
`__fixups__` list for symbol `clock_gcc` has **8** cells because frag47
also rewrites `spi@c179000` clocks with values identical to base, net 0):
frag36 `bt_wcn3990:clocks:0`, frag39 `nq@28:clocks:0`,
frag66 `serial@0c16f000:clocks:0,8` + `mnh-sm:clocks:0,8` — all on
fragment-added nodes.

**DTBO effect on the GCC node itself: none.** No fragment targets
`clock_gcc`, and no overlay node is named `gcc@…`; every GCC prop above is
identical in base and merged*.

Driver caution: `clocks` id cells are large arbitrary-looking u32 values
(e.g. UART core `0x1e1965a3`), not small 0..N indices (contrast the reset
ids above). Map consumers by `clock-names` order + exact id cell.

## 2. TLMM — `/soc/pinctrl@03400000`

| prop | base (= merged*) | source |
|---|---|---|
| label / phandle | `tlmm` / `0x90` (144) | base |
| `compatible` | `"qcom,msm8998-pinctrl"` (single entry) | base |
| `reg` | `<0x03400000 0x00c00000>` (addr 0x3400000, size 0xc00000) | base |
| `interrupts` | `<0x0 0xd0 0x0>` (one irq × 3 cells) | base |
| `interrupt-parent` | **absent on this node** — inherits root `/interrupt-parent=<0x1>` → GICv3 `/soc/interrupt-controller@17a00000` (`#interrupt-cells=<3>`), so the TLMM upstream irq is GIC SPI 208 (`0xd0`), flags 0 | base |
| `gpio-controller` | present (bool, len 0) | base |
| `#gpio-cells` | `<0x2>` | base |
| `interrupt-controller` | present (bool, len 0) | base |
| `#interrupt-cells` | `<0x2>` | base |
| `gpio-ranges` | **absent** | base, merged* |
| `ngpio` | **absent** — no DT count; `reg` size `0xc00000` is the only size datum and encodes no stride/count in DT | base, merged* |
| `status` | absent (= ok) | base, merged* |
| direct children | 143 (first: `uart_console_active`) | base → 157 merged* |

Pin-number evidence (all `pins` strings under the TLMM subtree): base
references 91 unique gpio numbers, merged* 95, range `gpio0…gpio133`
(max 133 in both). So `ngpio ≥ 134` *if* the highest literal is a real
pin, but the exact count is **[UNKNOWN from DT]** — a TLMM driver must
take it from the compatible's pin table, not from any DT prop. State
nodes are children of TLMM, each with its own `phandle` and `mux`/`config`
subnodes; consumers' `pinctrl-0` cells point at **state** phandles, not
at the TLMM phandle `0x90`.

**DTBO effect on the TLMM node itself: none** (all props above unchanged
merged*). Subtree-only changes: frag0 (target `/soc`) merges a
`pinctrl@03400000` child subtree (25 overlay children: adds/redefines
groups such as `spi_1`, `spi_4`, `pmx_spi_ts`, `hallic_gpio`;
**no `uart_console_active`**); frag49 (target `<&tlmm>`) adds
`msm_gpio_128`, `msm_gpio_128_output_high`, `msm_gpio_86`;
frag59 (target `<&tlmm>`) adds `laser_sensor/{laser_pwdn=gpio39,
laser_int=gpio62}`; frag63 (target `<&tlmm>`) adds `bcm15602_pins`
(gpio25/26/91) and `easel_pins` (gpio27/28, `esl_console_active/sleep` on
gpio8/9). 143 → 157 direct children merged*.

## 3. Console UART — `/soc/serial@0c1b0000` (BLSP2 UART1, UARTDM)

| prop | base | merged* | source of merged value |
|---|---|---|---|
| label / phandle | `uartblsp2dm1` / `0x266` (614) | same | base |
| `compatible` | `"qcom,msm-uartdm-v1.4"`, `"qcom,msm-uartdm"` | same | base |
| `reg` | `<0x0c1b0000 0x1000>` | same | base |
| `status` | `"disabled"` | `"ok"` | **ov12 frag106** |
| `clocks` (raw cells) | `<0x3e 0x1e1965a3 0x3e 0x8f283c1d>` | same | base |
| `clock-names` | `"core"`, `"iface"` → pairs: (GCC `0x3e`, core id `0x1e1965a3`), (GCC, iface id `0x8f283c1d`) | same | base |
| `interrupts` | `<0x0 0x72 0x0>` (1 irq × 3 cells); `interrupt-parent` absent → root GIC `0x1`, i.e. SPI 114 (`0x72`), flags 0; no `interrupt-names`, no `#interrupt-cells` on node | same | base |
| `pinctrl-names` | **absent** | `"default"` | **ov12 frag106** |
| `pinctrl-0` | **absent** | `<0x331>` → `/soc/pinctrl@03400000/uart_console_active` | **ov12 frag106** (fixup `uart_console_active=/fragment@106/__overlay__:pinctrl-0:0`, resolved via base `__symbols__`) |
| `pinctrl-1` | absent (no sleep state for this node in either DT) | absent | — |

Frag106 verbatim (DTBO): `target=<&uartblsp2dm1>` (`__fixups__`:
`uartblsp2dm1=/fragment@106:target:0`); overlay props exactly
`status="ok"`, `pinctrl-names="default"`, `pinctrl-0=<&uart_console_active>`.
No other fragment targets this node; `compatible`/`reg`/`clocks`/
`interrupts` merged values equal base. Context (base): `/aliases/serial0 =
"/soc/serial@0c1b0000"`, `/chosen/stdout-path="serial0"`. Naming caution:
the HS node `uart@c1b0000` at the same address (`blsp2_uart2_hs`) carries
identical clock cells — same block, alternate driver — and stays
`disabled` merged*.

## 4. `uart_console_active` pin state

**Defined in the base DTB only** — `/soc/pinctrl@03400000/uart_console_active`
(label `uart_console_active`, phandle `0x331`, = base `__symbols__` entry
of the same name). DTBO12 contains **no node** named `uart_console_active`
anywhere (verified by tree walk); its only role there is frag106's
`pinctrl-0` reference above. Merged* state is byte-identical to base.

| subnode | exact props |
|---|---|
| state node | `phandle=<0x331>`, `linux,phandle=<0x331>`; children: `mux`, `config` only |
| `mux` | `pins = "gpio4", "gpio5"`; `function = "blsp_uart8_a"` |
| `config` | `pins = "gpio4", "gpio5"`; `drive-strength = <0x2>`; `bias-disable` (bool present) |

Explicitly absent in `config`: `bias-pull-up`, `bias-pull-down`,
`bias-no-pull`, `input-enable`, `output-low`, `output-high`. For contrast,
the HS sibling state `blsp2_uart2_active` (same block, `uart@c1b0000`)
uses `gpio4,5,6,7` with the same function/drive/bias; the DM console state
uses only the `gpio4/gpio5` subset. Which of gpio4/gpio5 is TX vs RX is
**not labelled in DT [UNKNOWN from DT alone]** — only list order is given.

## 5. BLSP1 UART3 (BT) — `/soc/uart@c171000` (HSUART)

| prop | base | merged* | source |
|---|---|---|---|
| label / phandle | `blsp1_uart3_hs` / `0x1d4` (468) | same | base |
| `compatible` | `"qcom,msm-hsuart-v14"` | same | base |
| `reg` | `<0x0c171000 0x200 0x0c144000 0x25000>`; `reg-names="core_mem","bam_mem"` | same | base |
| `status` | `"disabled"` | `"ok"` | **ov12 frag102** (`target=<&blsp1_uart3_hs>`, overlay = `status="ok"` only; no other fragment targets this node) |
| `clocks` (raw) | `<0x3e 0xc3298bd7 0x3e 0x8caa5b4f>`; `clock-names="core_clk","iface_clk"` → (GCC, core `0xc3298bd7`), (GCC, iface `0x8caa5b4f`) | same | base |
| interrupts | `#address-cells=<0>`, `#interrupt-cells=<1>`, `interrupt-parent=<0x1d4>` (**self**), `interrupts=<0x0 0x1 0x2>`, `interrupt-names="core_irq","bam_irq","wakeup_irq"`, `interrupt-map-mask=<0xffffffff>`, `interrupt-map=<0x00 0x01 0x00 0x00 0x6d 0x00 0x01 0x01 0x00 0x00 0xee 0x00 0x02 0x90 0x2e 0x00>` (16 cells raw; parents as stored include GIC phandle `0x1` and TLMM `0x90` with `0x2e`=46 — downstream HS encoding, decode **[VERIFY]** against HSUART driver) | same | base |
| `pinctrl-names` | `"sleep"`, `"default"` | same | base |
| `pinctrl-0` (sleep) | `<0x1d5 0x1d6 0x1d7>` = `blsp1_uart3_tx_sleep`, `…_rxcts_sleep`, `…_rfr_sleep` under `/soc/pinctrl@03400000/blsp1_uart3/` | same | base |
| `pinctrl-1` (default) | `<0x1d8 0x1d9 0x1da>` = `blsp1_uart3_tx_active`, `…_rxcts_active`, `…_rfr_active` | same | base |

UART3 pin states (all base, all `drive-strength=<0x2>`):

| state (phandle) | pins | function | bias |
|---|---|---|---|
| `tx_active` (0x1d8) | gpio45 | `blsp_uart3_a` | `bias-disable` |
| `tx_sleep` (0x1d5) | gpio45 | `gpio` | `bias-pull-up` |
| `rxcts_active` (0x1d9) | gpio46, gpio47 | `blsp_uart3_a` | `bias-disable` |
| `rxcts_sleep` (0x1d6) | gpio46, gpio47 | `gpio` | `bias-no-pull` |
| `rfr_active` (0x1da) | gpio48 | `blsp_uart3_a` | `bias-disable` |
| `rfr_sleep` (0x1d7) | gpio48 | `gpio` | `bias-no-pull` |

Brief extras: `qcom,bam-tx-ep-pipe-index=<0x4>`,
`qcom,bam-rx-ep-pipe-index=<0x5>`, `qcom,master-id=<0x56>`,
`qcom,msm-bus,name="buart3"`. There is no DM `serial@0c171000` node in
base; the HS node is the BLSP1 UART3 instance. The BT chip itself is a
separate fragment-added node, `/soc/bt_wcn3990` (`qca,wcn3990`, ov12
frag36) with GCC clock `rf_clk2 = <0x3e 0xa7c5602a>`.

## 6. Out of scope

SPMI/PMIC clocks omitted per task scope. (For orientation only: GCC's two
supply phandles in §1 point at RPM-SMD regulator nodes, not SPMI clocks.)

## 7. Runtime (ABL) unknowns — shipped ≠ runtime

1. **ABL patching [UNKNOWN]:** final `/memory/reg` (shipped `0x0/0x0`),
   assembled `/chosen/bootargs` (incl. `androidboot.dtbo_idx=12`),
   `/chosen/linux,initrd-start/end` (absent shipped), final DTB load PA,
   and whether `/chosen/stdout-path` is rewritten. ABL hands the runtime
   DTB to the payload in `x0`; none of §1–§5 runtime values can be seen
   from shipped blobs alone.
2. **Phandle numbering [UNKNOWN]:** quoted phandles (`0x3e`, `0x90`,
   `0x331`, `0x266`, `0x1d4`…) are shipped-base values. The standalone
   DTBO uses `0xffffffff` placeholder cells resolved via `__fixups__`;
   ABL's overlay application may assign fresh numbers to fragment-added
   nodes. Resolve every phandle at runtime; treat all numbers here as
   base-tree identifiers for cross-referencing nodes, not constants.
3. **Fragment apply order [VERIFY]:** merged* assumes libfdt document
   order (frag0…frag117), as in C.5. For the nodes in this note the only
   order sensitivity is frag0's TLMM-subtree merges vs frag49/59/63
   additions (disjoint subtrees) — GCC, `uart_console_active`, and both
   UART nodes are order-insensitive.
4. **Clock/pin state at handoff [UNKNOWN]:** DT prescribes clock ids and
   the `uart_console_active` pin state, but whether ABL/XBL left the
   GCC core/iface clocks enabled (and at what rate), and whether the
   gpio4/gpio5 mux was actually programmed before jumping to the payload,
   is not in DT and remains unverified until a runtime probe.
5. **TLMM `ngpio` [UNKNOWN from DT]** (no prop, §2) and **gpio4/gpio5
   TX/RX assignment [UNKNOWN from DT]** (§4) must come from the
   compatible's table / board knowledge, not this DT.
6. **HSUART3 interrupt-map** encoding is downstream-specific (§5);
   SPI numbers are not safely decodable from the raw cells alone.

Reproduction (from repo root, writes only under `/tmp`):

```sh
nix shell nixpkgs#dtc -c dtc -I dtb -O dts -o /tmp/opencode/c9-hw/base.dts   /tmp/opencode/c9-hw/base.dtb
nix shell nixpkgs#dtc -c dtc -I dtb -O dts -o /tmp/opencode/c9-hw/dtbo12.dts /tmp/opencode/c9-hw/dtbo12.dtb
# raw-cell extraction + sequential merge: throwaway scripts in /tmp/opencode/c9-hw/
# (parse.py, parse2.py, merge.py, diffclocks.py) using tools/fdt_check.py internals
```
