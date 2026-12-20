# Runtime-DT vs factory merged-DTB diff audit (host-only, 2026-12-20)

Status: **PASS** (comparison completed; runtime side names-only).
Host-only audit: no device command was run for this diff. Runtime
side reuses the A06 directory inventory captured earlier same day
(`/tmp/opencode/android-ro/a06-dtsearch/dt_dirs_maxdepth4.txt`,
read-only `find` under stock Android; see
`taimen-2026-12-20-android-readonly.md` A04–A06). Factory side is
the offline static tree built on P53 from the durable factory
images (`/tmp/opencode/taimen-factory/inner/{boot,dtbo}.img`):
`tools/merge_taimen_dtb.sh` → `merged.dtb` (`check_taimen_fdt.py`
PASS on merged; base alone FAILs only the known disabled-UART
check), decompiled with `dtc -O dts`, node paths extracted with a
string-aware brace parser.

## Method and depth rule

- Runtime inventory: directories only, `find …/base -maxdepth 4`
  → depth = edges below `/` (root 0, `/soc` 1, SoC node 2, its
  child 3, grandchild 4). 1,694 paths + root.
- Merged inventory: all nodes from decompiled DTS (2,263 paths);
  comparison restricts merged to depth ≤ 4 to match what the
  runtime enumeration can see. 566 deeper merged nodes
  (e.g. pinconf grand-children, panel timing leaves) are
  **not compared** and are not claimed equal or different.
- Runtime property *values* are Permission denied (A05), so this
  diff compares **node paths only**. Merged-side property values
  quoted below are static factory values, explicitly not runtime
  verification.

## Headline result

| Set (depth ≤ 4) | Count |
|---|---|
| Runtime paths | 1,694 |
| Merged paths (depth ≤ 4) | 1,697 |
| **Common** | **1,693** |
| Only runtime | **1** |
| Only merged | **4** |

Node topology of the ABL-handed runtime tree and the static
factory base+DTBO12 merged tree is effectively identical at
comparable depth, with exactly five exceptions:

- Only runtime: `/calibration_data` — present in the runtime
  tree (A04 listing), absent from both static trees (base and
  merged decompiles have no such node). *Inference:* added by
  ABL/bootloader at load time (calibration blob node); values
  are denied, so its content and purpose are UNKNOWN here.
- Only merged: `/firmware/android/fstab`,
  `/firmware/android/fstab/persist`,
  `/firmware/android/fstab/vendor`, `/firmware/android/vbmeta`
  — present in the static merged tree (fstab carries
  `compatible = "android,fstab"`) but no such directories in
  the runtime sysfs inventory. Android-side consumers may
  synthesize these at runtime instead of inheriting them from
  the FDT; mechanism UNKNOWN, shim relevance: none (the shim
  does not consume `/firmware/android`).

No other path differs. In particular ABL did **not** prune
node sets visible at this depth (e.g. all ~30 MDSS panel
variants are present in both trees).

## Focus subsystems (counts identical, depth ≤ 4)

| Subsystem | Runtime | Merged | Notes |
|---|---|---|---|
| GCC | 2 (`qcom,gcc@100000`, `qcom,debugcc@162000`) | 2 | identical paths |
| TLMM/pinctrl | 481 (all under `pinctrl@03400000` + codec pinctrls) | 481 | identical |
| UART (base `uart@`) | 6 (`c16f000,c170000,c171000,c1af000,c1b0000,c1b1000`) | 6 | identical |
| UART (overlay `serial@`) | 3 (`serial@0c16f000/0c170000/0c1b0000`) | 3 | identical; see below |
| DWC3/ssusb | 4 (`ssusb@a800000`, `dwc3@a800000`, `usbbam`, `pipe0`) | 4 | identical |
| QUSB2 PHY | 1 (`qusb@c012000`) | 1 | identical |
| SS PHY (QMP) | 1 (`ssphy@c010000`) | 1 | identical |
| MDSS/display | 131 | 131 | identical, incl. panel variants |
| reserved-memory children | 20 | 20 | identical names (see below) |
| ramoops refs | 7 matches | 7 | identical |

Reserved-memory children (identical 20): `adsp_region`,
`alt_ramoops_region@b0e00000`, `bootloader_log_region@affffc000`,
`crash_fb_mem@b0200000`, `easel_mem@96000000`, `linux,cma`,
`modem_region@8cc00000`, `pil_adsp_region@0x8b200000`,
`pil_ipa_gpu_region@95200000`, `pil_mba_region@94100000`,
`pil_slpi_region@94300000`, `pil_video_region@93c00000`,
`qseecom_region`, `ramoops_meta_region@affff000`,
`ramoops_region@b0000000`, `removed_regions@85800000`,
`secure_region`, `sp_region`, `splash_region@9d600000`,
`spss_region@8ab00000`. (A04's "26 entries" for
`reserved-memory/` = these 20 directories + 6 property files.)
Name-level agreement supports the shim's name-based
ramoops/splash region scan on the appended merged DTB; the
`reg` *sizes* at runtime remain UNKNOWN (values denied).

## Merged-tree static properties for focus nodes (factory values only)

These are read from the static merged DTS — they are the values
the shim/kernel will see in the appended DTB (subject to ABL
patching, Gate 4). Runtime values were not readable.

- GCC `/soc/qcom,gcc@100000`: `compatible = "qcom,gcc-8998-v2"`,
  `reg = <0x100000 0xb0000>` — downstream ID space (driver at
  `kernel/qc8998gcc.c:518` handles this compatible); the
  0xb0000 window covers the USB branch offsets used by C.12/C.13.
- TLMM `/soc/pinctrl@03400000`: `compatible =
  "qcom,msm8998-pinctrl"`, `reg = <0x3400000 0xc00000>` —
  exactly the driver's match/reg expectation
  (`kernel/qc8998tlmm.c:21,395`).
- Base UARTs `/soc/uart@c1xxxxxx`: all
  `compatible = "qcom,msm-hsuart-v14"`; status `ok` only on
  `uart@c171000`, `disabled` on the other five (incl.
  `uart@c1b0000`) — this is why stock Android binds only
  `c171000`/`ttyHS0` (characterization A19) while the node
  exists in both trees.
- Overlay console `/soc/serial@0c1b0000` (DTBO frag106):
  `compatible = "qcom,msm-uartdm-v1.4", "qcom,msm-uartdm"`,
  `reg = <0xc1b0000 0x1000>`, `interrupts = <0 0x72 0>`
  (SPI 114), `status = "ok"`, clocks hashed
  `<0x1e1965a3 0x8f283c1d>` ("core","iface") — matches
  `qcuartdm` match strings (`kernel/qcuartdm.c:448`) and the
  C.10/C.13 hashed-ID translation (BLSP2 UART2 = 69).
  `/chosen stdout-path = "serial0"` → `/soc/serial@0c1b0000`
  (checker PASS 1). Runtime *status* of this node is UNKNOWN
  (values denied; no platform device under Android suggests
  disabled at Android runtime, inference only).
- DWC3 wrapper `/soc/ssusb@a800000`:
  `compatible = "qcom,dwc-usb3-msm"`,
  `reg = <0xa800000 0xf8c00 0xc016000 0x400>`; core
  `/soc/ssusb@a800000/dwc3@a800000`: `compatible = "snps,dwc3"`,
  `reg = <0xa800000 0xcd00>`. QUSB2 `/soc/qusb@c012000`:
  `qcom,qusb2phy-v2`. SS PHY `/soc/ssphy@c010000`:
  `qcom,usb-ssphy-qmp-v2`.
- `/memory reg = <0 0 0 0>` in the static tree (ABL patches at
  runtime — the known Gate 4 unknown; this audit changes
  nothing about it).

## Interpretation for the port

1. **No driver compatible corrections are indicated.** GCC,
   TLMM, UARTDM (overlay node), DWC3 wrapper/core and both PHYs
   carry, in the merged tree the shim appends, exactly the
   compatibles/addresses the C.9–C.12 drivers match on.
2. **Topology confidence up, values still open.** The shim's
   assumption "appended merged DTB ≈ ABL runtime tree" now has
   name-level evidence (1693/1697 paths common, exceptions
   explained above). Statuses, `reg` sizes, clock cells and
   phandles at runtime remain unverified (values denied) —
   Gate 4 probes are still required; nothing here downgrades
   or waives them.
3. **Android runtime state must not be transferred to the shim
   tree.** Example: `serial@0c1b0000` is `ok` in the merged
   tree but uninstantiated under Android; conversely
   `uart@c171000` is the Android TTY but `disabled`-class in
   the base naming. Console selection follows the appended
   DTB + `stdout-path`, as the checker verifies.

## Artifacts and reproducibility (host-only)

- Runtime inventory: `/tmp/opencode/android-ro/a06-dtsearch/`
  (from the characterization; not committed).
- Factory inputs: `/tmp/opencode/taimen-factory/inner/{boot,dtbo}.img`
  (durable zip: `/mnt/data/taimen-factory/…`).
- Merge/decompile/diff workdir (host temp, not committed):
  `/tmp/opencode/dtdiff-work/` (`merged.dtb`, `merged.dts`,
  `diff.py`, `diff.json`, `diff-output.txt`), built with
  `WORKDIR=… KEEP_WORK=1 tools/merge_taimen_dtb.sh` and
  `dtc -I dtb -O dts`. No kernel/shim/driver file was touched;
  no device was contacted for this audit.

## Closing confirmation

No unlock, no reboot, no `fastboot boot`, no flash, no write to
the device, no personal-data access in this audit. Gate 3/4/5
decisions and §7 signatures remain unsigned; unlock remains
NO-GO. This diff reduces *topology* uncertainty only — it does
not validate OpenBSD drivers on hardware and does not change
any gate state.
