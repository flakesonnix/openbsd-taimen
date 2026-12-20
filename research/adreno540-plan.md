# Adreno 540 GPU — scoping plan (research only, no code)

Status: **READ-ONLY research.** Owns only this file. No driver code is
proposed for C.9/C.10 beyond an optional log-only probe (§7).
Hardware facts: factory base DTB (`qcom,kgsl-3d0`, host extraction
`/tmp/opencode/taimen-dtb/taimen-base.dts`, summarised in
`research/taimen-dtb.md` — blobs not committed), upstream Linux DT
(`msm8998-mainline-linux` tree, `msm8998.dtsi` + board files),
Linux drm-msm sources in the same tree, Android wahoo KGSL
(`/tmp/opencode/android-wahoo/drivers/gpu/msm/`). OpenBSD facts:
8.0 tree (`osr="8.0"`, `sys/conf/newvers.sh:71` in both local 8.0
mirrors `/tmp/opencode_a1/src` and `/tmp/opencode/openbsd-src-research`).
Items needing the real phone are marked **[VERIFY ON DEVICE]**.

## TL;DR verdict

1. **Defer the Adreno driver. It is a multi-month, upstream-scale
   effort (new DRM driver + new IOMMU-domain plumbing + firmware
   packaging), not a C.10 milestone item.** OpenBSD 8.0 has no
   Adreno/MSM GPU driver of any kind (§1), no interconnect or OPP/
   devfreq framework, and no GEM-submit/fence consumer for this
   class of hardware. Everything the GPU needs first — GPUCC
   clocks/GDSCs, rpmpd VDDMX corner, PM8005 S1 regulator, zap-shader
   PAS load, PM4/PFP/GPMU firmware — is itself missing (§4–§5).
2. **The GPU is not on the bringup critical path.** Display scanout
   on taimen is MDSS/DSI (separate XL row, `docs/driver-matrix.md:44`),
   not the GPU. Serial console, UFS, USB and WiFi need no GPU.
   Deferring Adreno costs no other milestone anything.
3. **What can exist soon is a log-only DT probe (§7, "GPU0"):**
   match the stock/upstream nodes, print reg/IRQ/chipid/clock-names,
   touch nothing — no MMIO access, no IRQ, no clocks, no regulators.
   An MMIO "GPU ID" read is *not* recommended as the primary probe:
   neither Linux drm-msm nor KGSL reads a hardware ID register —
   both take 540.1 from DT (§3.3) — and a read issued while the GPU
   GX domain is off is of unknown behaviour **[VERIFY]**. A raw
   first-dwords MMIO dump can be an optional, power-gated experiment
   later (§7.2), never a decoded ID.
4. **Do not plan a wholesale drm-msm import as the shortcut.**
   The Linux tree is ~124k lines including display/adreno register
   dumps (§2); the GPU-only subset is still ~9–12k lines before
   OpenBSD adaptation, and it must implement the exact Mesa
   freedreno UAPI or no userspace will ever drive it (§6).

---

## 1. OpenBSD 8.0: verified absence of any Adreno path

Checked on a local 8.0 source mirror (`sys/conf/newvers.sh:71`
`osr="8.0"`):

| 8.0 DRM piece | Where | Relevance |
|---|---|---|
| `inteldrm` (i915) | `sys/dev/pci/drm/files.drm:129-130`, `drm/i915/` | PCI Intel only |
| `radeondrm` | `files.drm:447-448`, `drm/radeon/` | PCI AMD legacy |
| `amdgpu` | `files.drm:598-599`, `drm/amd/` | PCI AMD |
| `apldrm` | `files.drm:1485-1486`, `drm/apple/` (410-line native glue over DCP) | Apple Silicon FDT |
| `rkdrm` | `sys/dev/fdt/files.fdt:395-397`, `dev/fdt/rkdrm.c` (516 lines) | Rockchip FDT display |
| `qcdrm` | `files.fdt:735-737`, `dev/fdt/qcdrm.c` (**170 lines**) | See below — **not a GPU driver, not even a DRM device** |
| DRM core | `sys/dev/pci/drm/drm_*.c`, `ttm/`, `scheduler/` | Shared core exists (GEM/TTM/sched primitives) |

`qcdrm` specifics (correcting the tempting "Qualcomm DRM exists"
reading): `qcdrm_match()` (`qcdrm.c:70-71`) matches only
`qcom,sc8280xp-mdss` / `qcom,x1e80100-mdss`; attach maps the MDSS
window, establishes one IRQ, registers itself as an interrupt
controller (32-bit demux, `MDSS_HW_INTR_STATUS 0x10`) and calls
`simplebus_attach()` for its children. It creates no `drm*` device
and no GPU anything. MSM8998 MDSS does not match it
(`research/upstream-openbsd.md:79`).

Negative results (grep over the whole 8.0 `sys/` tree):

- `adreno`, `drm-msm`, `msm_gem`, `a5xx`, `a6xx`: **0 hits** in code.
- `qcom,adreno-*`, `qcom,kgsl-*`: no match anywhere.
- No interconnect (`icc`) or OPP/devfreq framework under
  `sys/dev/ofw/` or `sys/dev/fdt/` (0 hits for `operating-points-v2`).
- arm64 `GENERIC` config has `radeondrm`/`amdgpu` (PCI, inert with
  no PCI), `apldrm*`, `rkdrm*`, `qcdrm*` — nothing MSM.

Adjacent pieces that *do* exist and matter for §5:

- **SMMU**: `sys/arch/arm64/dev/smmu_fdt.c:72-74` matches
  `arm,mmu-500` / `arm,smmu-v2` / `arm,smmu-v3`. Qualcomm 500-series
  (`qcom,sc7280/sc8280xp/x1e80100-smmu-500`) are explicitly
  *disabled* (`is_qcom → ENXIO`, `smmu_fdt.c:126-138`); MSM8998
  SMMUv2 (`qcom,msm8998-smmu-v2`) is not in that list, so the generic
  v2 path would apply **if** matched via the upstream fallback
  compatible `arm,smmu-v2` (`msm8998.dtsi:2168-2170`). The stock
  taimen node (`qcom,kgsl-smmu-v2`, §3.1) matches nothing. This is
  a bus-DMA translation provider (`iommu_device_register`,
  `id_map`/`id_reserve`) — it is **not** the iommu-domain/page-table
  API a GEM GPU driver consumes (§4.3).
- **SCM/PAS + MDT**: `qcscm_pas_auth_and_reset()` exists
  (`sys/dev/fdt/qcscm.c:899-916`, PIL PAS cmd 0x05), and `qcpas.c`
  already contains an MDT ELF loader + PAS bringup — but matches
  only `qcom,sc8280xp-{adsp-nsp0-nsp1}-pas` /
  `qcom,x1e80100-adsp-pas` (`qcpas.c:160-161`). There is no
  `qcscm_set_remote_state` wrapper (zap *resume* needs it, §3.2).
  So the zap-loader kernel primitive is ~80% present; the wiring
  to a GPU node is not.

## 2. What Linux drm-msm actually is (depth, counted locally)

Local tree `drivers/gpu/drm/msm/` (msm8998-mainline fork — counts
are of the fetched files, generated register headers included):

| Piece | Size | Needed for a540-only? |
|---|---|---|
| Whole `drivers/gpu/drm/msm/**` (`*.c`+`*.h`) | **123,663 lines** | no |
| Top-level core `msm_*.c` (drv, gem, gem_submit, gpu, fence, gpummu, atomic, fbdev…) | 8,942 lines | mostly yes (atomic/fbdev parts are display-side) |
| `adreno/a5xx*` total | 8,368 lines, of which `a5xx.xml.h` 5,492 is the generated register dump | hand-written a5xx: **2,876 lines** (`a5xx_gpu.c` 1848, `a5xx_power.c` 390, `a5xx_preempt.c` 304, `a5xx_debugfs.c` 159, `a5xx_gpu.h` 175) |
| `adreno/adreno_gpu.c` + `adreno_device.c` | 1,091 + 744 | yes (common) |
| `disp/` (mdp4/mdp5/dpu1), `dsi/`, `dp/`, `hdmi/` | rest of the 123k | **no** — display is a separate OpenBSD problem (§6) |

Consequence of the size distribution: there is no "a5xx driver"
file to port. A540 support is: a5xx-specific init/power/preempt
(~2.9k) **plus** the shared MSM core (GEM object mgmt, submitqueue,
fences, ringbuffer, gpummu address spaces, master-bind glue to the
display drivers, ~5–7k of the top-level 8,942) **plus** device
matching/firmware tables. A GPU-only OpenBSD driver that still
speaks to Mesa must clone that core's behaviour and its UAPI.

Android KGSL (stock reference, for contrast): `adreno_a5xx.c`
alone is 3,682 lines (+preempt 585, snapshot 1,105, `a5xx_reg.h`
910), under a completely different (KGSL ioctl) ABI. It is useful
as a register/power-sequence reference only; none of it is reusable
with OpenBSD DRM/Mesa.

## 3. A540 hardware / DT reality

### 3.1 Stock taimen DT (what ABL actually hands the kernel)

From `taimen-base.dts` (shipped-base phandles; runtime renumbering
unknown — resolve dynamically, cf. `research/c9-hw-data.md:201-214`).
DTBO entry 12 contains **no** GPU fragments (grep: no
`kgsl-3d0`/`msm_gpu`/`clock_gpu`/`clock_gfx` — GPU node is base-only,
`status="ok"`):

| Node | Facts |
|---|---|
| `msm_gpu: qcom,kgsl-3d0@5000000` (`:9872`) | compat `qcom,kgsl-3d0`,`qcom,kgsl-3d`; `reg <0x5000000 0x40000>`; IRQ `<0 0x12c 0>` = GIC SPI300 level-high; `qcom,chipid=<0x5040001>`; `qcom,zap-shader="a540_zap"`; `qcom,gpmu-firmware="a540_gpmu.fw2"` v3.0; 8 `clock-names` (`core_clk,iface_clk,rbbmtimer_clk,mem_clk,mem_iface_clk,isense_clk,rbcpr_clk,iref_clk`) with **hashed** vendor cells via gfxcc `0x2f` / gcc `0x3e` / gpucc `0x61`; `regulator-names="vddcx","vdd"` → `vddcx-supply=<0xc6>` = `gdsc_gpu_cx`, `vdd-supply=<0x181>` = `gdsc_gpu_gx` (fake regulators, §4); 8-entry `qcom,gpu-pwrlevels` 179–710 MHz (`0xaba9500..0x2a51bd80`), `initial-pwrlevel=6`; mempools 4 KiB–1 MiB |
| `pil_gpu: qcom,kgsl-hyp` (`:9847`) | compat `qcom,pil-tz-generic`; `qcom,pas-id=<0x0d>` (**13**); `qcom,firmware-name="a540_zap"` — the stock zap loader identity |
| `clock_gpu: qcom,gpucc@5065000` (`:2558`) | compat `qcom,gpucc-8998-v2`; same `0x5065000/0x9000` window as gfxcc below; inputs `xo_ao`,`gpll0` (hashed gcc cells); `vdd_dig-supply` → `pm8998_s1_level` |
| `clock_gfx: qcom,gfxcc@5065000` (`:2574`) | compat `qcom,gfxcc-8998-v2`; **second node on the identical window**; `vdd_gpucc-supply=<0x30>`, `vdd_mx-`/`vdd_gpu_mx-supply=<0x59>`; `qcom,gfxfreq-speedbin0` 9-entry freq table 179–710 MHz (same span as pwrlevels) |
| `gdsc_gpu_cx@5066004` / `gdsc_gpu_gx@5066094` (`:815-843`) | compat `qcom,gdsc` fake-regulators; GX node: `parent-supply=<0x30>`, `core_root_clk` from gfxcc, retain-periph/reset-aon-logic |
| `kgsl_smmu: arm,smmu-kgsl@5040000` (`:5937`) **and** `kgsl_msm_iommu: qcom,kgsl-smmu-v2@5040000` (`:10029`) | two nodes, same window; KGSL one carries `gfx3d_user`/`gfx3d_secure` context banks (`qcom,gpu-offset=<0x48000>`) |
| `pil_ipa_gpu_region@95200000` (`:16528`) | `removed-dma-pool`, `no-map`, 1 MiB reserved — the stock zap-load region candidate **[VERIFY]** (cf. upstream `gpu_mem` next) |

### 3.2 Upstream Linux DT (what a future OpenBSD driver would target)

`msm8998.dtsi:2083-2199`:

- `adreno_gpu: gpu@5000000`, compat `qcom,adreno-540.1`,`qcom,adreno`;
  same `0x5000000/0x40000`; **6** clocks (`iface`=gcc GPU_CFG_AHB,
  `rbbmtimer`/`rbcpr`/`core`=gpucc, `mem`/`mem_iface`=gcc BIMC)
  vs stock 8 (stock adds `isense_clk`, `iref_clk`);
  IRQ `<0 300 IRQ_TYPE_LEVEL_HIGH>` (agrees: 300 = `0x12c`);
  `iommus=<&adreno_smmu 0>`; `interconnects=<&bimc MASTER_OXILI
  &bimc SLAVE_EBI>`; `power-domains=<&rpmpd MSM8998_VDDMX>`;
  `status="disabled"` in the dtsi (boards enable).
- OPP table: 7 points 257,000,000–710,000,097 Hz mapped to RPM
  levels MIN_SVS…TURBO (`msm8998.dtsi:2107-2159`) — upstream has
  **no CPR**; stock KGSL uses closed-loop CPR corner/freq tables.
- `gpu_mem: memory@95600000` 1 MiB `no-map` (`:113-116`) — note a
  **different address** from stock's `0x95200000` 1 MiB region.
  Board files additionally define a small `zap-shader` child with
  its own `memory-region` (8 KiB `shared-dma-pool`, e.g.
  oneplus `0xf6900000` at `msm8998-oneplus-common.dtsi:146-150`,
  sony `0xf6400000`) and a **board-signed** firmware name
  (`qcom/msm8998/oneplus/a540_zap.mbn`, fxtec `qcom/a540_zap.mbn`).
  Which region/firmware flavour taimen's TZ authenticates is
  **[VERIFY ON DEVICE]** — stock DT says pas-id 13 + `a540_zap`
  + the 1 MiB removed region.
- `adreno_smmu: iommu@5040000`: compat `qcom,msm8998-smmu-v2`,
  `qcom,smmu-v2`, `qcom,adreno-smmu`; IRQs SPI 329/330/331;
  `power-domains=<&gpucc GPU_GX_GDSC>` with the in-DT comment
  (`:2178-2190`): GX's parent is CX, SMMU needs CX up, GPU needs
  both, and the Adreno driver owns the VDDMX rpmpd vote. That
  sequencing comment is the power problem in miniature (§4).
- `gpucc: clock-controller@5065000`: compat `qcom,msm8998-gpucc`;
  clocks `&rpmcc RPM_SMD_XO_CLK_SRC`, `&gcc GPLL0_OUT_MAIN`;
  `#power-domain-cells=<1>` (GX/CX GDSCs live here upstream,
  vs stock `qcom,gdsc` fake-regulator nodes).

### 3.3 Identity: there is no hardware GPU-ID register in use

Load-bearing correction to the "read the ID from MMIO" idea:

- Linux `find_chipid()` (`adreno/adreno_device.c:475-514`) parses
  `qcom,adreno-%u.%u` from the **compatible string first**; only if
  that fails does it fall back to the DT property `qcom,chipid`
  (decoded core=`>>24`, major=`>>16`, minor=`>>8`, patch=`&0xff`).
  No MMIO read.
- KGSL does the same from DT (`adreno.c:675-684` reads
  `qcom,chipid`; stock value `0x05040001` → core 5, major 4,
  minor 0, patch 1 → "540.1", displayed patch+1 at `:2758-2761`).
- In `a5xx.xml.h` the RBBM register block starts at dword
  `0x04` (`REG_A5XX_RBBM_CFG_DBGBUS_SEL_A`); dwords `0x00–0x03`
  carry no named HW_ID register in either the mainline or KGSL
  register headers. Whether offset `0x00` holds an undocumented
  ID is **[UNKNOWN]** — treat any value there as raw data, not a
  decoded chip ID (§7.2).

## 4. Power: GMU-less does not mean power-simple

A540 predates the A6xx GMU (no `a630_gmu.bin`, no HFI channel).
That removes one firmware and one mailbox — and replaces them
with a five-deep dependency chain that OpenBSD lacks at *every*
level. Order matters; each row is a blocker for the next.

### 4.1 Voltage rails

| Rail | Mechanism | OpenBSD state |
|---|---|---|
| **PM8005 S1 = VDD_GFX** (SPMI lsid1 `pmic@5`, `qcom,pm8005-regulators`; `pm8005.dtsi:26-35`) | Board DTs define it 524000–1100000 µV, `regulator-always-on`, commented *"Hack until we rig up the gpu consumer"* (`msm8998-mtp.dts:149-156`; identical in wahoo `wahoo.dtsi:88-95`). **No examined board wires it as the gpu node's supply** (grep of `msm8998-*.dts*` `&adreno_gpu` blocks: only `status`+`zap-shader`). So even upstream runs it as an always-on hack and (in `msm_gpu.c:897-902`) tolerates `vdd`/`vddcx` regulators being absent (`NULL`-tolerant `devm_regulator_get`). | No SPMI regulator provider for pm8005 (fixed/gpio only, `docs/driver-matrix.md:27`); **but** under the firmware-left-on assumption (§5) an always-on S1 may already be at a usable voltage from ABL **[VERIFY]** |
| **rpmpd VDDMX** (+VDDCX/SCCX siblings) | Upstream gpu node `power-domains=<&rpmpd MSM8998_VDDMX>`; OPP *levels* (MIN_SVS…TURBO) are the voltage control. Needs the whole XL GLINK-RPM stack (`research/rpm-glink-plan.md` RPM0–3). Stock encodes the same rails as CPR `*-level` fake regulators (`pm8998_s9_level` etc. consumed by gfxcc `vdd_mx-supply`). | No GLINK/RPM/rpmpd at all (§1); `ofw_power` is on/off only — no performance/corner API (`rpm-glink-plan.md:436-441`) |
| **GPU CX / GX GDSCs** | GPUCC power domains upstream (`GPU_GX_GDSC` on the SMMU node, sequencing comment §3.2); stock `qcom,gdsc` fake-negulator nodes `gdsc_gpu_cx`/`gdsc_gpu_gx` wired as gpu `vddcx`/`vdd` supplies. Linux `msm_gpu.c:23-55` enables `gpu_reg` (GX/`vdd`) then `gpu_cx` (`vddcx`) on every resume, disables in reverse. | No GPUCC driver; no GDSC provider of any kind in tree. A dummy-provider (firmware-left-on) approach is conceivable only if ABL leaves GX on **[VERIFY]** — ABL draws the *display*, not the GPU, so GX is likely **off** at handoff, unlike UFS (§5) |

### 4.2 Clocks / resets

- GPUCC (`@5065000`): `GFX3D_CLK` (core, RCG — the 257–710 MHz
  clock), `RBBMTIMER_CLK` (fixed 19.2 MHz, set in
  `msm_gpu.c:64-68`), `RBCPR_CLK`/`ISENSE` (CPR/current telemetry;
  stock-only names). Inputs: rpmcc XO + gcc GPLL0 (upstream);
  hashed gcc cells (stock). Plus GDSCs + the GX `cx_collapse`
  reset (`msm_gpu.c:906-907`).
- GCC: `GPU_CFG_AHB_CLK` (iface), `BIMC_GFX_CLK`/`GPU_BIMC_GFX_CLK`
  (mem/mem_iface) — the *always-on-ish* AHB side. These are the
  clocks that decide whether an MMIO read of the GPU block does
  anything at all (§7.2).
- Stock is further split across **three** providers on two physical
  windows (gcc + gpucc + gfxcc, §3.1) with hashed cells; upstream
  collapses to gcc+gpucc with small IDs. A real driver must pick a
  DT-shape strategy (stock-parse vs shim-synthesis) exactly as
  `rpm-glink-plan.md` §2 documents for RPM/GCC — the same decision
  recurs here, per consumer.

### 4.3 Bus / MMU

- **Interconnect**: upstream gpu votes `gfx-mem` (BIMC→EBI).
  OpenBSD has no ICC framework (§1). Linux itself treats the
  8998 ICC-RPM driver as downstream-only (`docs/driver-matrix.md:37`
  "defer"). A fixed max vote via GCC/RPM direct pokes (T1-style,
  `rpm-glink-plan.md` §8) is the plausible v1 substitute.
- **SMMU**: GPU DMA goes through `adreno_smmu` context 0
  (IRQs 329–331). OpenBSD's `smmu_fdt` is a bus-DMA translation
  provider; drm-msm instead allocates an iommu domain and manages
  its own page tables (`msm_gpummu.c`/`msm_iommu.c`) for GEM
  address spaces. There is no OpenBSD equivalent API for a drm
  driver today — this is new framework work, not driver glue.
  Also note the stock node set (§3.1) has *two* SMMU nodes at
  `0x5040000` and neither matches `smmu_fdt` — a shim-synthesized
  upstream-shaped node would be required even to probe it.
- **IOMMU-less fallback**: Linux falls back to a VRAM carveout
  address space if no IOMMU (`adreno_gpu.c:204-215`). On taimen
  there is no carveout in either DT — not a viable shortcut.

## 5. Firmware inventory (all three blobs are mandatory)

| Firmware | Loaded by | Role | Notes |
|---|---|---|---|
| `a540_zap.mdt` (+`.b00/.b01/.b02`) — or board-signed `a540_zap.mbn` | SCM PAS: copy MDT ELF into reserved region → `qcom_scm_pas_auth_and_reset(GPU_PAS_ID=13)` (`adreno_gpu.c:30-191`); resume via `qcom_scm_set_remote_state(0,13)` (`a5xx_gpu.c:665-697`) | Zap shader: the little secure-world stub the CP runs while the main GPU clocks are off (enables idle entry / WFI power collapse). `a5xx_hw_init` order requires power → zap → clocks (`a5xx_gpu.c:1004-1045`) | Stock: `pil_gpu` pas-id 13 + `a540_zap` (§3.1). Upstream: `zap-shader` child node overrides firmware-name for **device-signed** blobs (`adreno_gpu.c:48-90`) — generic `linux-firmware/qcom/a540_zap.mdt` vs taimen-signed blob is **[VERIFY ON DEVICE]** which TZ accepts. Region: stock 1 MiB `0x95200000` vs upstream `gpu_mem 0x95600000` vs board 8 KiB zap regions (§3.2). OpenBSD has the PAS+MDT primitives (`qcpas.c`) but no GPU wiring and no set-remote-state wrapper (§1) |
| `a530_pm4.fw`, `a530_pfp.fw` (A540 reuses A530's) | Kernel uploads via CP registers during `adreno_load_fw`/`a5xx_hw_init` (`adreno_device.c:242-244` table) | CP command-processor microcode: no PM4/PFP = no ringbuffer protocol at all, including no way to load GPMU (next row) | Static files from linux-firmware; licensing **[VERIFY]** before any OpenBSD firmware-set inclusion |
| `a540_gpmu.fw2` | Kernel builds a CP indirect-buffer payload, submits it (`CP_INDIRECT_BUFFER_PFE`, `a5xx_power.c:222-272`), kicks the GPMU CM3 (`REG_A5XX_GPMU_CM3_SYSRESET`), polls `GPMU_GENERAL_0 == 0xBABEFACE` | GPMU microcontroller + AGC limits management (`a540_lm_setup`, `a5xx_power.c:175-208`: battery limiter *disabled* on A540, fixed `fast_rate` voltage payload "until we get clock scaling"). Failure modes in Linux: CP idle failure is fatal (`-EINVAL`); GPMU-init timeout/status is **log-only** (no power collapse, driver continues) — so GPMU is the one firmware a v1 could skip, at the cost of idle power behaviour | Stock DT also names it (`qcom,gpmu-firmware`, v3.0) |

No blob for taimen exists in this repo or on the host tree
(`find /tmp -name "a540_*"` before writing: none — msm8998-mainline
keeps them in `firmware-google-wahoo` per
`research/linux-references.md:94`). Provenance + redistribution
licence for each blob is a gating question for *any* future stage,
independent of code.

## 6. Software shape: why "minimal native driver" is still large

- **UAPI lock-in**: Mesa's freedreno driver speaks the Linux MSM
  ioctl ABI (`MSM_PARAM_*`, GEM submit with fences, prime, sync).
  An OpenBSD GPU driver that doesn't implement that ABI strands
  all userspace; one that does is, by construction, a reimplementation
  of `msm_gem*`/`msm_gpu`/`msm_fence` + the a5xx CP protocol —
  i.e. §2's ~9–12k-line subset, adapted. (Whether ports' Mesa is
  even built with freedreno on arm64/OpenBSD is a separate
  ports-side check **[VERIFY]** — kernel-first either way.)
- **Scheduling**: submits go through ringbuffers per ring with
  fence timelines, hang detection (`A5XX_RBBM_INTERFACE_HANG_*`
  masks are A540-specific in `a5xx_hw_init`), preemption
  (`a5xx_preempt.c`, 304 lines), and snapshot/crash-dump on fault.
  OpenBSD's drm scheduler core exists (amdgpu uses it) but no
  msm-style submit path is wired to it for FDT hardware.
- **Frequency scaling**: upstream = devfreq + OPP table driving
  GPUCC RCG + rpmpd corner (+ PM8005 voltage implicitly). OpenBSD
  has no OPP/devfreq framework (§1) and no rpmpd corner API.
  Linux's own A540 limits code already punts ("0 is always the
  active power level"), so a **fixed-frequency v1** (one OPP,
  firmware-left-on or always-on rails) is the only sane first
  target — full DVFS is a later, framework-requiring stage.
- **Display independence (the deferral enabler)**: scanout is
  MDSS/DPU+DSI, a different block driven over DSI with its own
  (also XL, also missing) driver. A future `qcdrm`-style MDSS
  driver could light the panel with simplefb-class scanout and
  *zero* GPU involvement. GPU work must never gate console work.

## 7. Minimal probe that could exist in C.10+ (the only near-term item)

### 7.1 GPU0 — DT-only log probe (recommended; zero hardware risk)

A match-and-print driver (following the `qc*` naming, e.g.
`qcadreno`), intentionally **not** a DRM device:

- Match: stock `qcom,kgsl-3d0` **or** upstream
  `qcom,adreno-540.1` / fallback `qcom,adreno` (both spellings
  occur at runtime depending on shim DT strategy).
- On attach, **log only**: node path, `reg` base/size, IRQ cells
  decoded (expect SPI300, level-high), `qcom,chipid` if present
  (decode 5.4.0.1 from `0x05040001`) else the compatible-derived
  revision, `clock-names` list (count + names — resolves the
  stock-8 vs upstream-6 question on real hardware), supply names.
  Example expected line shape:
  `qcadreno0 at fdt0: Adreno 540.1 (DT) reg 0x5000000/0x40000 irq 300 clocks core_clk,…`
- **Explicit non-actions**: no `bus_space_map` read of any register
  (mapping alone is harmless but pointless here), no IRQ establish
  (IRQ300 with firmware state unknown = spurious-interrupt risk),
  no `clock_enable_all()` (stock cells are hashed and providers
  absent — a silent no-op today, a footgun tomorrow), no
  regulator/power-domain calls on the fake-GDSC supplies, no SCM
  calls, no writes of any kind.
- Config: present but **commented out** in `kernel/TAIMEN{,RD}`
  until its phase gate, like the trimmed drivers before it; when
  enabled it must pass cold-boot with zero behavioural change and
  skip-clean on QEMU `virt` (no such node — same property
  `qcuartdm` relies on).
- Size/difficulty: **S** (~100–150 LOC). Value: proves the ABL
  runtime DT actually contains the GPU node at the expected
  address/IRQ in the shape the shim passes through, and records
  the stock-vs-upstream clock-name set on device — the two facts
  every later stage needs. It does **not** prove the GPU block is
  powered or readable.

### 7.2 GPU1 — raw MMIO peek (optional, power-gated, not an "ID read")

Only after a future power stage (§8 AGPU0) can turn on the GPU
AHB iface clock + GX domain + VDDMX (even dummy/firmware-left-on
variants, with on-device proof they took effect):

- Map `0x5000000/0x40000`, read dwords at offsets `0x00,0x04,…,0xf8`
  (RBBM block head), log raw hex. **No decoded "GPU ID" claim**:
  per §3.3 no register there is documented as an ID in mainline or
  KGSL headers; offset `0x00` is the unassigned dword before
  `RBBM_CFG_DBGBUS_SEL_A` (`0x04`). Any value is a datapoint for a
  future register-map validation, nothing more.
- Risks, stated plainly: with GX off the read may return
  `0xffffffff`/`0x00000000` or take a precise data abort depending
  on the fabric — **[VERIFY ON DEVICE]** on a cold boot with a
  power-cycle recovery plan, behind an opt-in config flag, never
  in a default kernel. This experiment's value is low (DT already
  gives identity); its cost is a potential hang. Recommendation:
  **skip GPU1 unless AGPU0 power work happens anyway**, in which
  case fold the peek into AGPU0's gate.

## 8. If it is ever un-deferred: phased outline (for scale, not a plan to start)

| Stage | Content | Size / diff | Hard dependencies |
|---|---|---|---|
| AGPU0 power-only | GPUCC provider (GFX3D RCG fixed rate, RBBM timer, GX/CX GDSC dummy→real), GCC GPU_CFG_AHB branch, rpmpd VDDMX fixed-corner (or T0 dummy), PM8005 S1 always-on mirror via SPMI regulator. Gate: cold-boot functional evidence (GX on ⇒ §7.2 peek sane) | L (mostly other people's drivers) | GCC-8998 real branches, GLINK-RPM stack (XL, `rpm-glink-plan.md`), SPMI regulators |
| AGPU1 zap-only | PAS-13 MDT load of `a540_zap` into the correct reserved region (§3.2/§5) via existing `qcpas` primitives + new set-remote-state wrapper; resume test with clocks otherwise off | M–L | AGPU0, firmware provenance/licence resolved, region question answered on device |
| AGPU2 CP bringup | PM4/PFP upload (`a530_pm4/pfp.fw`), `a5xx_hw_init` register sequence, empty IB submit + idle poll on ring 0, IRQ300 with hang-detect masked appropriately | M–L | AGPU1 |
| AGPU3 GEM/submit | GEM objects, address spaces over SMMU (new IOMMU-domain API), submitqueue+fences, MSM UAPI ioctls, Mesa freedreno interop test (clear colour → scanout via MDSS/simplefb) | XL | AGPU2, SMMU domain API (new framework), display path for pixels |
| AGPU4 power niceties | GPMU fw load (log-only failure acceptable), preemption, snapshot, fixed-OPP→devfreq (needs OPP framework + rpmpd perf API) | L–XL | AGPU3, `ofw_power` perf extension |

Total AGPU0–4: **multiple months of focused work plus two new
framework pieces (IOMMU domains, OPP/devfreq or private equivalents)** —
comparable to importing a new driver into Linux DRM, which is the
honest comparison. Any estimate smaller than that is budgeting
only for `a5xx_gpu.c` and ignoring its input/output contracts.

## 9. Risks and open questions

1. **Zap region + signed firmware on taimen** (§3.2/§5): stock
   1 MiB `0x95200000` detached-pool vs upstream 1 MiB `gpu_mem`
   `0x95600000` vs board 8 KiB zap regions; generic
   `a540_zap.mdt` vs board-signed `a540_zap.mbn`. **[VERIFY]** —
   wrong guess = TZ refuses auth (safe) or loads into a region the
   CP can't reach (hang). Answerable only on device, cheapest
   during AGPU1 with ABL/Android as the known-good oracle.
2. **ABL power state at handoff**: unlike UFS (ABL boots from it,
   `research/ufs-plan.md` §3), nothing in the boot chain needs the
   GPU on. Assume GX/CX/GPUCC clocks are **off** until proven
   otherwise; the firmware-left-on shortcut (§7.1's safety, §4.1)
   therefore does **not** transfer from UFS/GCC-v0 precedent.
3. **Firmware licensing/redistribution** for `a540_zap.*`,
   `a530_pm4/pfp.fw`, `a540_gpmu.fw2` in OpenBSD firmware sets:
   unresolved here; gate AGPU1+ on it.
4. **SMMU variant**: MSM8998 SMMUv2 vs the disabled Qualcomm-500
   path (§1/§4.3) — whether `smmu_fdt`'s generic v2 attach survives
   this silicon, and whether the two stock nodes at `0x5040000`
   (§3.1) are both real, is **[VERIFY ON DEVICE]** (read-only
   probe stage, after GPU0-class logging exists for clocks).
5. **CPR vs RPM-level voltage control** (§3.1 stock CPR tables vs
   upstream opp-levels): AGPU0 must choose one; the stock CPR
   fused tables (8 corners, voltages to 1.15 V at 710 MHz) have no
   OpenBSD consumer and no upstream-driver equivalent.
6. **Userspace**: ports Mesa freedreno enablement on OpenBSD/
   arm64 is unchecked (§6) — AGPU3's gate definition depends on it.

## Sources

Repo: `docs/driver-matrix.md:26-27,35,37,44-45`,
`docs/hardware.md`, `research/upstream-openbsd.md:79-87,104,130-133`,
`research/linux-references.md:26,31,37,94,108-114`,
`research/taimen-dtb.md`, `research/c9-hw-data.md:201-214`,
`research/rpm-glink-plan.md` (§2 DT shape, §5 rpmpd, §8 tiers),
`research/ufs-plan.md` (§3 firmware-left-on precedent).

OpenBSD 8.0 (local mirror): `sys/conf/newvers.sh:71`,
`sys/dev/pci/drm/files.drm:129,447,598,1485`,
`sys/dev/fdt/files.fdt:395,735`, `sys/dev/fdt/qcdrm.c:70-71` (170 lines),
`sys/dev/fdt/rkdrm.c` (516), `sys/arch/arm64/dev/smmu_fdt.c:72-74,126-138`,
`sys/dev/fdt/qcscm.c:839-943`, `sys/dev/fdt/qcpas.c:160-161,343-558`,
arm64 `GENERIC` drm config lines.

Linux (local msm8998-mainline tree): `drivers/gpu/drm/msm/**`
(123,663 lines counted; top-level `msm_*.c` 8,942; `adreno/a5xx*`
8,368 incl. `a5xx.xml.h` 5,492 generated),
`adreno/adreno_device.c:239-255,374-378,475-514`,
`adreno/adreno_gpu.c:30-191`, `adreno/a5xx_gpu.c:503,665-697,726,1004-1045`,
`adreno/a5xx_power.c:175-390`, `msm_gpu.c:23-68,897-907`,
`arch/arm64/boot/dts/qcom/msm8998.dtsi:113-116,2083-2199`,
`pm8005.dtsi:26-35`, `msm8998-mtp.dts:149-156`,
`msm8998-oneplus-common.dtsi:146-150,675-685`,
`msm8998-fxtec-pro1.dts:335-341`.

Android wahoo: `drivers/gpu/msm/adreno_a5xx.c` (3,682),
`adreno.c:649-684,2758-2761` (chipid from DT).

Factory DT (host extraction only, not committed):
`/tmp/opencode/taimen-dtb/taimen-base.dts:815-843,2558-2583,
5937,9847-10060,16528-16533`; `taimen-dtbo12.dts` (no GPU fragments).
