# C.10 Task B core — effective taimen DTB (A4: base DTB, independently re-extracted)

**Scope: BASE only.** This report independently re-extracts the base DTB
appended to the factory `boot.img` kernel field and reads its values with
`dtc` + the repo `tools/fdt_check.py` parser. Every value below is the
**shipped BASE value**, not the ABL runtime DTB. What ABL (and DTBO
application before it) must patch on top is listed as **[UNKNOWN]** in §8 —
no runtime probe was done in A4. Metadata only: extracts/decompilations
lived only under `/tmp/opencode/c10-a4/` on this host; nothing but this
`.md` was added to the repo.

Prior claims in `research/taimen-dtb.md` (C.5) were re-verified from the
raw artifacts, not copied: **all checked claims confirmed** (§2 verdict
table). No discrepancies found.

| artifact | size | sha256 (host file) |
|---|---|---|
| `inner/boot.img` | 41,943,040 | `f543d48a…020febd` |
| `inner/dtbo.img` (present; not re-merged in A4) | 8,388,608 | `a353f1f1…b37` |
| base DTB (re-extracted) | **392,041** | `818793798f075906212845fd4a0a6c9ab7c8834abb179a6a03e898710286b0d9` |

Artifacts: `/tmp/opencode/taimen-factory/inner/{boot.img,dtbo.img}`.

## 1. Extraction verification (independent)

- `boot.img` header v0, page 4096; kernel field at file offset 4096,
  size 14,986,756 (`0xe4ae04`), so kernel field ends at 14,990,852.
  It is `Image.lz4-dtb`: LZ4 frame 14,594,715 B + appended FDT.
- Searching the whole kernel field for the FDT magic `d00dfeed` yields
  **exactly one hit**: absolute file offset **14,598,811**
  (= 4096 + 14,594,715). Its `totalsize` field is **392041**, and
  14598811 + 392041 = 14,990,852 ends exactly at the kernel-field end.
- FDT header: version 17 / last-comp 16, `off_dt_struct=56`,
  `size_dt_struct=353520`, `off_dt_strings=353576`,
  `size_dt_strings=38465`, `off_mem_rsvmap=40`, `boot_cpuid_phys=0`.
- `dtc` (DTC 1.7.2 via `nix-shell -p dtc`, exit 0; warnings only) and
  `tools/fdt_check.py --human` (exit 0) agree on the tree: **2048 nodes
  incl. root**, `__symbols__` 986 label props, `/soc` 379 direct children.
- Root (context): `#address-cells=<2>`, `#size-cells=<2>`;
  `compatible = "qcom,msm8998-mtp", "qcom,msm8998", "qcom,mtp"`;
  `model = "Qualcomm Technologies, Inc. MSM8998 v2.1"`;
  `qcom,msm-id = <0x124 0x20001>`. Root children (12): `cpus soc chosen
  aliases memory psci vendor firmware reserved-memory
  regulator-gfx-stub ramoops __symbols__`. The root identity is the
  generic MSM8998 MTP string, not taimen-specific.
- `boot.img` header cmdline (distinct from DTB `/chosen/bootargs`, §7)
  carries `console=ttyMSM0,115200,n8 earlycon=msm_serial_dm,0xc1b0000 …
  androidboot.hardware=taimen … androidboot.dtbo_idx=12 …` — i.e. DTBO
  entry 12 is the selected overlay; A4 did not re-merge it (§8).

## 2. Prior-claim verdicts

| prior claim (C.5 `taimen-dtb.md`) | A4 verdict |
|---|---|
| extract at 14598811, len 392041, sha `81879379…b0d9` | **CONFIRMED** exactly |
| `/chosen/stdout-path = "serial0"` present in shipped base | **CONFIRMED** (§7; only 2 props total) |
| `/aliases/serial0 = "/soc/serial@0c1b0000"` | **CONFIRMED** (only `serial*` alias in base) |
| `/memory reg = <0 0 0 0>` (addr 0x0 / size 0x0 shipped) | **CONFIRMED** (§4) |
| `/reserved-memory` base list, 14 children (9 fixed-reg + 5 pools) | **CONFIRMED** row-for-row (§4) |
| 8 CPUs `arm,armv8` + `enable-method="psci"`, `/psci method="smc"` | **CONFIRMED** (§3) |
| 2 UARTDM `serial@…` in base, both `disabled`, no pinctrl; `serial@0c16f000` absent | **CONFIRMED** (§6) |

## 3. CPUs / PSCI (BASE)

`/cpus`: `#address-cells=<2>`, `#size-cells=<0>` (so `reg` is a single
64-bit MPIDR-style affinity value, no size). All 8 CPU nodes:
`device_type="cpu"`, `compatible="arm,armv8"`,
**`enable-method="psci"`**, no `status` prop.

| node | reg (raw `<0x0 N>`) | efficiency | next-level-cache |
|---|---|---|---|
| `/cpus/cpu@0` | 0x0 | 0x400 | ph 0x6 → `/cpus/cpu@0/l2-cache` |
| `/cpus/cpu@1` | 0x1 | 0x400 | ph 0x6 |
| `/cpus/cpu@2` | 0x2 | 0x400 | ph 0x6 |
| `/cpus/cpu@3` | 0x3 | 0x400 | ph 0x6 |
| `/cpus/cpu@100` | 0x100 | 0x600 | ph 0x12 → `/cpus/cpu@100/l2-cache` |
| `/cpus/cpu@101` | 0x101 | 0x600 | ph 0x12 |
| `/cpus/cpu@102` | 0x102 | 0x600 | ph 0x12 |
| `/cpus/cpu@103` | 0x103 | 0x600 | ph 0x12 |

CPU phandles are sequential `0x1a..0x21` (cpu@0..3, cpu@100..103);
`cpu-map` = cluster0 {cpu@0–3}, cluster1 {cpu@100–103}
(`efficiency` 0x400/0x600 splits the two clusters); each CPU also carries
L1/L2 cache child nodes and `qcom,ea` / `qcom,lmh-dcvs` /
`qcom,limits-info` / `sched-energy-costs` phandle props (not reproduced
here — shim does not need them).

- `/psci`: only two props — `compatible = "arm,psci-1.0"`,
  **`method = "smc"`**. No children, no `status`.
- Adjacent context (not A4-requested, verified in passing):
  `/soc/timer` `arm,armv8-timer`, 4 interrupts × 3 cells,
  `clock-frequency = <0x124f800>` (19,200,000);
  `/soc/timer@17920000` `arm,armv7-timer-mem`, `reg=<0x17920000 0x1000>`.

## 4. Memory + reserved-memory (BASE, full table)

`/memory`: `device_type="memory"`, **`reg = <0x0 0x0 0x0 0x0>` → addr
0x0, size 0x0 as shipped** (2/2 cells from root). Useless alone; ABL must
patch the real DRAM window at runtime (§8). Never use shipped `/memory`.

`/reserved-memory`: `#address-cells=<2>`, `#size-cells=<2>`, empty
`ranges;` present. 9 children with fixed `reg`; 5 `shared-dma-pool`
allocators with no `reg` (their extent is the `size` prop).

| child (DTS order) | addr | size | no-map | compatible / notes |
|---|---|---|---|---|
| `removed_regions@85800000` | 0x85800000 | 0x3700000 | yes | `removed-dma-pool` |
| `pil_ipa_gpu_region@95200000` | 0x95200000 | 0x100000 | yes | `removed-dma-pool` |
| `pil_slpi_region@94300000` | 0x94300000 | 0xf00000 | yes | `removed-dma-pool` |
| `pil_mba_region@94100000` | 0x94100000 | 0x200000 | yes | `removed-dma-pool` |
| `pil_video_region@93c00000` | 0x93c00000 | 0x500000 | yes | `removed-dma-pool` |
| `modem_region@8cc00000` | 0x8cc00000 | 0x7000000 | yes | `removed-dma-pool` |
| `pil_adsp_region@0x8b200000` | 0x8b200000 | 0x1a00000 | yes | `removed-dma-pool`; `@0x` literal in name |
| `spss_region@8ab00000` | 0x8ab00000 | 0x700000 | yes | `removed-dma-pool` |
| `adsp_region` | — (no reg) | size 0x800000 | no, `reusable` | `shared-dma-pool`, alignment 0x400000 |
| `qseecom_region` | — | size 0x1400000 | no, `reusable` | `shared-dma-pool`, alignment 0x400000 |
| `sp_region` | — | size 0x800000 | no, `reusable` | `shared-dma-pool`, alignment 0x100000 |
| `secure_region` | — | size 0x5c00000 | no, `reusable` | `shared-dma-pool`, alignment 0x200000 |
| `linux,cma` | — | size 0x2000000 | no, `reusable` | `shared-dma-pool` + `linux,cma-default`, alignment 0x400000 |
| `splash_region@9d600000` | 0x9d600000 | 0x2400000 | **no** | no compatible; `label="cont_splash_mem"` |

All five pools share `alloc-ranges = <0x0 0x0 0x0 0xffffffff>`
(addr 0, size 0xffffffff under 2/2 cells) and carry no `no-map`.
**This is the BASE list only** — prior C.5 work (§7a of
`taimen-dtb.md`) found DTBO idx12 relocates five of these regions and
adds six more; A4 did not re-verify that merge, so the effective runtime
map is **[UNKNOWN]** from A4 alone (§8).

## 5. GCC + TLMM (BASE)

### GCC — `/soc/qcom,gcc@100000` (label `clock_gcc`, phandle 0x3e)

| prop | BASE value |
|---|---|
| compatible | `"qcom,gcc-8998-v2"` (single) |
| reg | `<0x100000 0xb0000>` (parent `/soc` 1/1 cells), `reg-names = "cc_base"` |
| `#clock-cells` | `<0x1>` |
| `#reset-cells` | `<0x1>` |
| status | absent (= ok) |
| supplies | `vdd_dig-supply` ph 0x57 → `…/rpm-regulator-smpa1/regulator-s1-level` (`pm8998_s1_level`); `vdd_dig_ao-supply` ph 0x58 → `…/regulator-s1-level-ao` (`pm8998_s1_level_ao`) |

No `clocks` prop on GCC itself; it is the clock provider (ph 0x3e)
referenced by the UARTDM nodes in §6 (second cell of each `clocks` pair
is a 1-cell clock id because `#clock-cells=<1>` — those large hex ids
are clock specifiers, **not** phandles).

### TLMM pinctrl — `/soc/pinctrl@03400000` (label `tlmm`, phandle 0x90)

| prop | BASE value |
|---|---|
| compatible | `"qcom,msm8998-pinctrl"` (single) |
| reg | `<0x3400000 0xc00000>` (`/soc` 1/1 cells) |
| `#gpio-cells` / `#interrupt-cells` | `<0x2>` / `<0x2>` |
| `gpio-controller` / `interrupt-controller` | both present (boolean) |
| interrupts | `<0x00 0xd0 0x00>` — SPI 208, flags 0; parent is root `interrupt-parent` ph 0x1 → `/soc/interrupt-controller@17a00000` (`arm,gic-v3`, `#interrupt-cells=<3>`) |
| status | absent (= ok) |
| children | 143 pin-group nodes |

Console pin group **already present in BASE**:
`/soc/pinctrl@03400000/uart_console_active` (ph 0x331) —
`mux { pins = "gpio4", "gpio5"; function = "blsp_uart8_a"; }`,
`config { pins = "gpio4", "gpio5"; drive-strength = <0x02>; bias-disable; }`.
In BASE no UARTDM node references it (both DM nodes have no `pinctrl-*`
props, §6); attaching it to the console node is a DTBO/ABL-stage change
(prior C.5: DTBO frag 106 — not re-verified in A4). TLMM also holds the
HS-UART pin groups used in §6 (`blsp{1,2}_uart{1,2,3}_{sleep,active}`,
with `blsp1_uart3` nested as tx/rxcts/rfr sub-groups).

## 6. UARTDM nodes (BASE) + HS siblings

Parent `/soc`: `simple-bus`, `#address-cells=<1>`, `#size-cells=<1>`.
Only **two** UARTDM (`serial@…`) nodes exist in BASE; `serial@0c16f000`
is **absent** in base (prior C.5: added by DTBO frag 66).

| path (label, phandle) | compatible | reg | interrupts | clocks = `<&gcc id>` ×2 (`clock-names="core","iface"`) | status | pinctrl |
|---|---|---|---|---|---|---|
| `/soc/serial@0c170000` (`uartblsp1dm1`, 0x265) | `qcom,msm-uartdm-v1.4`, `qcom,msm-uartdm` | `<0xc170000 0x1000>` | `<0x00 0x6c 0x00>` (SPI 108) | core `<0x3e 0xf8a61c96>`, iface `<0x3e 0x8caa5b4f>` | **disabled** | none (no `pinctrl-*` props) |
| `/soc/serial@0c1b0000` (`uartblsp2dm1`, 0x266) | `qcom,msm-uartdm-v1.4`, `qcom,msm-uartdm` | `<0xc1b0000 0x1000>` | `<0x00 0x72 0x00>` (SPI 114) | core `<0x3e 0x1e1965a3>`, iface `<0x3e 0x8f283c1d>` | **disabled** | none (no `pinctrl-*` props) |

Notes: DM nodes carry no own `interrupt-parent` — inherited from root
(ph 0x1, GICv3, `#interrupt-cells=<3>`), so the 3-cell form above is
`<type=0, SPI n, flags=0>`. `0x3e` in `clocks` is the GCC phandle (§5);
pairs are in `clock-names` order (`"core"` first, `"iface"` second);
the BLSP1 pair shares iface id `0x8caa5b4f`, BLSP2 shares `0x8f283c1d`.

HS siblings (alternate driver on the same blocks; all
`qcom,msm-hsuart-v14`, all `status="disabled"` in BASE; core window
0x200 + BAM window 0x25000 at `0xc144000` (BLSP1) / `0xc184000`
(BLSP2); core IRQ is entry 0 of `interrupt-map`, `interrupts=<0 1 2>`
is the local placeholder):

| path (label) | reg core / BAM | core IRQ (map) | pinctrl (BASE): `pinctrl-0`=`sleep`, `pinctrl-1`=`default` |
|---|---|---|---|
| `/soc/uart@c16f000` (`blsp1_uart1_hs`) | 0xc16f000 / 0xc144000 | 0x6b (107) | `blsp1_uart1_sleep` / `blsp1_uart1_active` |
| `/soc/uart@c170000` (`blsp1_uart2_hs`) | 0xc170000 / 0xc144000 | 0x6c (108) | `blsp1_uart2_sleep` / `blsp1_uart2_active` |
| `/soc/uart@c171000` (`blsp1_uart3_hs`) | 0xc171000 / 0xc144000 | 0x6d (109) | `…_uart3_tx/rxcts/rfr_sleep` / `…_active` (3 nodes each) |
| `/soc/uart@c1af000` (`blsp2_uart1_hs`) | 0xc1af000 / 0xc184000 | 0x71 (113) | `blsp2_uart1_sleep` / `blsp2_uart1_active` |
| `/soc/uart@c1b0000` (`blsp2_uart2_hs`) | 0xc1b0000 / 0xc184000 | 0x72 (114) | `blsp2_uart2_sleep` / `blsp2_uart2_active` |
| `/soc/uart@c1b1000` (`blsp2_uart3_hs`) | 0xc1b1000 / 0xc184000 | 0x73 (115) | `blsp2_uart3_sleep` / `blsp2_uart3_active` |

Naming caution: `serial@0c1b0000` (DM "uartblsp2dm1", the console target
via `serial0`, §7) and `uart@c1b0000` (HS "blsp2_uart2_hs") are the
**same hardware block** under alternate drivers, not two UARTs.

## 7. `/chosen` + aliases (BASE, complete)

`/chosen` props — **only these two**:
`stdout-path = "serial0"`, `bootargs = "rcupdate.rcu_expedited=1"`.
Absent in BASE: `linux,initrd-start`, `linux,initrd-end`,
any `androidboot.*`, any `openbsd,*`.

`/aliases`: `serial0 = "/soc/serial@0c1b0000"` — the only `serial*`
alias in BASE (other aliases: i2c1–12, spi1–12, sdhc2, pci-domain0).
So `stdout-path` resolves, via the alias, to the UARTDM node at
0xc1b0000 — but in BASE that node is `disabled` with no pinctrl (§6):
the alias alone does not enable the console.

(For contrast, the `boot.img` *header* cmdline — not a DTB prop — is:
`console=ttyMSM0,115200,n8 earlycon=msm_serial_dm,0xc1b0000
androidboot.hardware=taimen androidboot.console=ttyMSM0 … androidboot.dtbo_idx=12 …`.)

## 8. What ABL must patch at runtime — unknowns

**Shipped ≠ runtime.** The shim's authoritative input is ABL's runtime
DTB (base + DTBO idx12 + ABL patches, passed in `x0`), never the shipped
base alone. A4 re-verified only the base layer; the following effective
values remain **[UNKNOWN]** until a dummy-payload/`fastboot boot` probe:

| item | BASE (verified here) | effective must be / likely source | status |
|---|---|---|---|
| `/memory/reg` | `<0 0 0 0>` (0x0/0x0) | real DRAM addr+size window | exact addr/size **[UNKNOWN]** |
| `/chosen/bootargs` | stub `rcupdate.rcu_expedited=1` | full assembled cmdline (header cmdline incl. `androidboot.dtbo_idx=12` is the presumed source) | exact string/order **[UNKNOWN]** |
| `/chosen/linux,initrd-start/end` | **absent** | ABL may add ramdisk bounds for its own payload | presence + values **[UNKNOWN]** |
| `/chosen/stdout-path` | `"serial0"` present, resolves via alias | presumably preserved to DM console | whether ABL rewrites it **[UNKNOWN]** |
| console UART enable | `serial@0c1b0000` disabled, no pinctrl | stock console needs `status="ok"` + `pinctrl-0 → uart_console_active` (TLMM subnode exists in BASE, §5; prior C.5 attributes the flip to DTBO frag 106) | DTBO-apply order vs ABL **[UNKNOWN]** in A4 |
| `/reserved-memory` map | 14 children, §4 table | effective map differs (prior C.5: 5 regions relocated, 6 added by DTBO) | runtime values **[UNKNOWN]** in A4 |
| `/cpus`, `/psci`, GCC, TLMM | §3/§5 values | presumed passed through unchanged | any ABL/DTBO patch **[UNKNOWN]** |
| final DTB load PA / size, `x0` handoff | n/a (in-file offsets only) | ABL-chosen | **[UNKNOWN]** |

Shim rules that follow from the BASE evidence alone:

- Consume the ABL runtime DTB in `x0`; treat §4's table and the
  `0x0/0x0` `/memory` as host-side fixtures only, never as the runtime
  allocator map.
- Resolve `/chosen/stdout-path="serial0"` through `/aliases` to
  `/soc/serial@0c1b0000` and require a `qcom,msm-uartdm-v1.4` node whose
  **merged** status is ok — do not synthesize the alias (it exists).
- Do not assume `linux,initrd-*` exist: they are absent in BASE and
  only possibly added by ABL.

## Appendix — reproducible extraction (host, /tmp only)

```python
boot = open("/tmp/opencode/taimen-factory/inner/boot.img","rb").read()
assert boot[:8] == b"ANDROID!"
kernel_size = struct.unpack_from("<I", boot, 8)[0]      # 14986756
page_size   = struct.unpack_from("<I", boot, 36)[0]     # 4096
off = boot.find(struct.pack(">I", 0xD00DFEED), 4096)    # 14598811, only hit
tot = struct.unpack_from(">I", boot, off+4)[0]          # 392041
assert off + tot == 4096 + kernel_size
open("/tmp/opencode/c10-a4/taimen-base.dtb","wb").write(boot[off:off+tot])
```

```sh
nix-shell -p dtc python3 --run '
  dtc -I dtb -O dts -o /tmp/opencode/c10-a4/taimen-base.dts \
      /tmp/opencode/c10-a4/taimen-base.dtb        # DTC 1.7.2, exit 0
  python3 tools/fdt_check.py --human /tmp/opencode/c10-a4/taimen-base.dtb'
```

Tree walks used a throwaway `/tmp` script over the `tools/fdt_check.py`
parser internals (`_parse_header`/`_parse_tree`) with parent-cell-aware
`reg` decoding and phandle→path resolution for `clocks`/`pinctrl-*`/
supply refs. No blob or `.dts` was copied into the repository.
