# Camera CAMSS scoping — Spectra 180, deferral verdict, CAM0 probe (Task 19/50)

Read-only plan; only this file is produced. No code.

**Verdict up front: DEFER camera capture.** Keep the existing
`docs/driver-matrix.md:48` row (`Camera CAMSS+CCI/OIS/EEPROM … XL …
defer`). The only camera milestone worth defining before the M6 phone-HW
phase is **CAM0**: a probe-only, log-only CCI bus scan (no streaming, no
`/dev/video` node), and even CAM0 is *blocked* until the clock/pinctrl/
GPIO/regulator basics it needs to power a sensor already exist. Full
capture needs three missing stacks at once — a new CAMSS ISP driver, two
unnamed sensor drivers, and a non-USB backend for OpenBSD's flat
`video(4)` — none of which is a port of an existing upstream driver.

Sources: in-repo `docs/{hardware,driver-matrix,device-tree}.md`,
`research/{linux-references,taimen-dtb}.md`; stock taimen base DTB +
DTBO idx12 decompiles in `/tmp/opencode/taimen-dtb/` (host only, nothing
copied in); Android wahoo kernel tree at `/tmp/opencode/android-wahoo`
(`drivers/media/platform/msm/camera_v2/`, `arch/arm64/boot/dts/lge/`);
upstream Linux CAMSS at `/tmp/opencode/msm8998-mainline-linux/drivers/
media/platform/qcom/camss/`; OpenBSD 8.0 tree at
`/tmp/opencode_a1/src/sys`.

## 1. Hardware / DT reality (verified)

MSM8998 ISP is **Spectra 180** (`docs/hardware.md:24,72-73`;
`research/linux-references.md:159-160`). Stock taimen DT has **no single
CAMSS node** — it is the old vendor split-node layout, every block
`status="ok"` in base DTB:

| Block | Node (base DTB) | Compatible | Reg / IRQ (as encoded) |
|---|---|---|---|
| CAMSS umbrella | `qcom,msm-cam@8c0000` | `qcom,msm-cam` | `0x8c0000/0x40000` |
| CSIPHY ×3 | `qcom,csiphy@ca34/35/36000` | `qcom,csiphy-v5.01`, `qcom,csiphy` | `0xca34000/35000/36000` +0x1000, IRQ SPI 0x4e/0x4f/0x50 |
| CSID ×4 | `qcom,csid@ca30000..ca30c00` | `qcom,csid-v5.0`, `qcom,csid` | +0x400 each, IRQ SPI 0x128–0x12b |
| ISPIF | `qcom,ispif@ca31000` | `qcom,ispif-v3.0`, `qcom,ispif` | `0xca31000/0xc00`, SPI 0x135 |
| VFE ×2 | `vfe0: qcom,vfe0@ca10000`, `vfe1: …@ca14000` | `qcom,vfe48` | `0x4000` + VBIF `0xca40000/0x3000`, SPI 0x13a/0x13b |
| CPP / FD / JPEG | `qcom,cpp@ca04000`, `qcom,fd@caa4000`, `qcom,jpeg@ca1c000`, `qcom,jpegdma@caa0000` | vendor | CPP/FD/JPEG blocks, own IRQs |
| CAM SMMU | `qcom,cam_smmu` | `qcom,msm-cam-smmu` (+`-cb` ×5: vfe/cpp/camera_fd/jpeg_enc0/jpeg_dma) | stream IDs per context |
| CCI | `cci: qcom,cci@ca0c000` | `qcom,cci` | `0xca0c000/0x4000`, IRQ SPI 0x127, `#address-cells=<1>` |

CCI is the sensor-control I2C master block, **not** a generic I2C
controller node consumers hang off with real slave addresses (contrast
`i2c@c179000` touch in `research/taimen-dtb.md:218-228`). It has two
masters (DT pin labels `CCI_I2C_DATA0/CLK0`, `CCI_I2C_DATA1/CLK1`) and
four timing child nodes (`qcom,i2c_{standard,fast,custom,fast_plus}_mode`
with `qcom,hw-thigh/tlow/tsu-sto/tsu-sta/thd-dat/thd-sta/tbuf/trdhld/tsp`
values at a `qcom,cci-clk-src = <0x23c3460>` ≈ 37.5 MHz rate) — i.e. the
timing parameters a CAM0 scan must program come from DT, verbatim.

All camera clocks in stock DT are vendor-encoded cells pointing at the
GCC/MMSS phandles (e.g. CCI `clock-names = "mmssnoc_axi", "mnoc_ahb",
"smmu_ahb", "smmu_axi", "camss_ahb_clk", "camss_top_ahb_clk",
"cci_src_clk", "cci_ahb_clk", "camss_cci_clk"`,
`qcom,clock-rates` giving `cci_src_clk = 0x124f800` = 19.2 MHz,
`camss_cci_clk = 0x23c3460`). Same vendor-cell problem as GCC/RPM
(`research/rpm-glink-plan.md` §2.3): no upstream clock ID reaches these
consumers until CAMCC/MMSS clock plumbing exists or is bypassed
explicitly. GDSC power domains (`gdsc_camss_top@0xc8c34a0`,
`gdsc_vfe0/vfe1`, `gdsc_cpp`) are likewise vendor GCC GDSCs.

### 1.1 No upstream `qcom,msm8998-camss` (task fact, verified)

Upstream Linux CAMSS (`drivers/media/platform/qcom/camss/camss.c`)
matches exactly five compatibles — `qcom,msm8916-camss`,
`qcom,msm8996-camss`, `qcom,sdm660-camss`, `qcom,sdm845-camss`,
`qcom,sm8250-camss` (`camss_dt_match[]`, and the `version/csiphy_num/
csid_num/vfe_num` table in probe). There is no 8998 entry, no 8998
resource table, and no `camss` node at all in upstream `msm8998.dtsi`
(`research/linux-references.md:48-50,114-115`; `docs/device-tree.md:45-46`
"Absent upstream (must not assume): … CAMSS 8998").

Consequence, stated plainly: MSM8996-CAMSS and SDM660-CAMSS are the
*nearest templates* (same CAMSS generation family, VFE/CSID/CSIPHY
register heritage), but Spectra 180 on 8998 has its own CSIPHY v5.01 /
CSID v5.0 / ISPIF v3.0 / VFE48 register maps, clock lists, IRQ map and
CCI queue implementation (stock `qcom,vfe48` ≠ upstream VFE naming).
Nothing is a drop-in compatible claim. Porting = writing a new
generation variant, sized XL in `docs/driver-matrix.md:48`, not enabling
a config line.

## 2. Sensors are unnamed in DT (task fact, verified)

DTBO fragment 56 (`research/taimen-dtb.md:273-274`) adds six children
under `cci`, and the Android source DTSI
(`arch/arm64/boot/dts/lge/msm8998-taimen-camera.dtsi`, 357 lines) is the
same content. Summary:

| Slot | DT node | Compatible | `qcom,cci-master` | `qcom,sensor-position` | Attached subdevices |
|---|---|---|---|---|---|
| Rear | `qcom,camera@0` (`reg=<0>` = slot index, **not** an I2C address) | `qcom,camera` | 0 | 0 (rear) | `actuator20` (`qcom,actuator`), `ois20` (`qcom,ois`), `eeprom20`, `led_flash0` (`qcom,camera-flash@0`, frag 55); CSIPHY/CSID sd-index 0/0, mount-angle 0x10e (270°) |
| Front | `qcom,camera@1` (`reg=<0x02>`) | `qcom,camera` | 1 | 1 (front) | `eeprom30` only; CSIPHY/CSID sd-index 1/1, mount-angle 0x5a (90°) |

EEPROMs: rear `eeprom20` is `onsemi,lc898123f40_flash` (an ON Semi
EEPROM-flash combo part with its own in-kernel vendor driver,
`camera_v2/sensor/eeprom/lc898123f40_flash.c`); front `eeprom30` is
generic `qcom,eeprom`. Both carry `cam_vio-supply = <&pm8998_lvs1>`
(1.8 V) as their only regulator prop; `cam_vana/vdig` entries are
`0x0` min/max — the real rails are PMIC-GPIO toggles named in
`qcom,gpio-vdig/vana/custom1/custom2/vaf` (rear: DVDD `pm8998_gpios 20`,
2.8 V AVDD `pm8998_gpios 15`, 1.8 V AVDD2 `pm8998_gpios 19`, OIS drv
`pm8998_gpios 9`, VCM/VAF `pm8998_gpios 10`, MCLK0 `tlmm 13`, RESET
`tlmm 24`; front: DVDD `pmi8998_gpios 6` 1.2 V, AVDD `pmi8998_gpios 3`
2.7 V, MCLK `tlmm 14`, RESET `tlmm 23`; both `qcom,clock-rates =
<24000000 0>` = 24 MHz MCLK). Actuator and OIS nodes carry **only**
`reg=<0>` slot + `qcom,cci-master` — no address, no register data.

So DT answers *which CCI master, which MCLK/reset/rail GPIOs, which
EEPROM/flash/OIS partner, mount angle, CSIPHY/CSID index* — and nothing
about sensor identity. There is no `qcom,slave-addr`, no sensor
compatible string, no mode/PLL/lane table anywhere in taimen DT.

**IMX362 / IMX179: unverified, and not taimen evidence.** Task fact and
docs agree (`docs/hardware.md:72-73` "IMX362/IMX179 commonly reported,
unverified"; `research/linux-references.md:114-115,205`).
Trap to avoid: the Android tree *does* contain the string
`imx362_gt24c64a` — in Qualcomm QRD reference DTSIs
(`arch/arm/boot/dts/qcom/msm8998-camera-sensor-qrd-vr1.dtsi:223`,
`-skuk.dtsi:287`, `-skuk-evt3.dtsi:305`,
`qcom,special-support-sensors`), which are not taimen/wahoo files and
prove nothing about the part fitted to a Pixel 2 XL. Do not promote
QRD strings, teardown reports, or other phones' IMX362 values into a
taimen driver constant. **[VERIFY on hardware — §4.]**

## 3. OpenBSD video stack: `video(4)` is a USB-only flat shim

(task fact, verified against the 8.0 tree at `/tmp/opencode_a1/src/sys`)

- `sys/dev/video.c` (`$OpenBSD: video.c,v 1.61`) + `sys/dev/video_if.h`
  define a **single-node** framework: one hardware driver registers one
  `struct video_hw_if` (open/close, `querycap`, `enum_fmt`,
  `enum_fsizes/fivals`, `s/g_fmt`, `s/g_parm`, `enum/s/g_input`,
  `reqbufs/querybuf/qbuf/dqbuf`, `streamon/streamoff`, `queryctrl/
  g/s_ctrl`, `mappage`, `get_bufsize`, `start_read`) and one
  `video_attach_mi()` creates one `/dev/videoN`. The softc owns one
  frame buffer (`sc_fbuffer`, mmap or read mode) filled by the hardware
  driver. The ioctl surface in `sys/sys/videoio.h` is a V4L2 *subset
  for capture devices*, not V4L2 proper.
- The **only** in-tree implementations of `video_hw_if` are
  `sys/dev/usb/uvideo.c` (`uvideo_hw_if`, `:282`; attaches via
  `video_attach_mi` at `:723`) and the legacy `sys/dev/usb/utvfu.c`.
  Arm64 GENERIC enables exactly `uvideo* at uhub?` + `video* at
  uvideo?` / `video* at utvfu?` (`sys/arch/arm64/conf/GENERIC:575-578`).
  There is no other producer of a `video` device in the tree.
- There is **no Media Controller / V4L2-subdev equivalent**: no entity
  graph (sensor → CSIPHY → CSID → ISPIF → VFE paths), no pad/link
  negotiation, no async subdev probe, no sensor control framework, no
  format propagation between blocks. A CAMSS port cannot expose its
  five hardware blocks the way Linux CAMSS does; at best it would be
  *one* private driver internally programming CCI+CSIPHY+CSID+ISPIF+VFE
  and registering *one* `video_hw_if` backend (rear and front = two
  video nodes, or two instances of the same driver).
- There is also **no OpenBSD Sony IMX sensor driver** and no generic
  I2C-sensor-over-CCI framework to hang one on (`qciic` is GENI/QUPv3;
  the camera bus here is the memory-mapped CCI queue hardware at
  `0xca0c000`, §1). Sensor register programming would be private to the
  CAMSS driver until/unless an upstream framework decision exists —
  that decision is out of scope for this project and must not be
  invented silently.
- Userspace consequence: applications expecting Linux V4L2/media-ctl
  topology (libcamera, media-ctl, Android HAL3) have no OpenBSD target
  at all. Even a working CAM1–CAM3 port (§6) surfaces only as
  `video0`/`video1` with `video(4)` ioctls.

This absence is load-bearing for sequencing, not just API taste: CAM0
(probe log, no frames) needs none of it; any capture milestone is
blocked on designing the non-USB `video_hw_if` backend, which is an
upstream-plausibility question (new hardware class for `video.c`'s
single-buffer model, whose assumptions come from USB isoc/bulk delivery).

## 4. Sensor-ID discovery path: the Android kernel tree does not contain the probe values

This is the central desk finding. The task asks for "CCI probe values
from Android kernel tree"; the honest answer is that **the wahoo 4.4
kernel tree contains the CCI *mechanism* but not the taimen sensor
*values*** — slave address, chip-ID register/address/mask, power
sequence and register-init tables are supplied at runtime from
userspace. Evidence (`/tmp/opencode/android-wahoo/drivers/media/
platform/msm/camera_v2/sensor/`):

- `msm_sensor_driver_probe()` (`msm_sensor_driver.c:700`) takes a
  `void *setting` and `copy_from_user`s a
  `msm_camera_sensor_slave_info32` into kernel memory: `slave_addr`,
  `camera_id`, `addr_type`, `i2c_freq_mode`,
  `sensor_id_info.{sensor_id_reg_addr, sensor_id, sensor_id_mask}`,
  `power_setting_array.{size, size_down, power_setting,
  power_down_setting}`, `sensor_init_params` (position, mount angle),
  and the subdevice *name strings* (`sensor_name`, `eeprom_name`,
  `actuator_name`, `ois_name`, `flash_name`) — lines ~755–775 and the
  `camera id %d Slave addr 0x%X … sensor_id_reg_addr 0x%X sensor_id
  0x%X sensor id mask %d` CDBG dump at `:807-815`. It then programs
  `cci_client->sid = slave_info->slave_addr >> 1`,
  `camera_info->sensor_slave_addr / sensor_id_reg_addr / sensor_id /
  sensor_id_mask` (`:895-920`), and matches EEPROM/actuator/OIS/flash
  subdevices **by those userspace-supplied names** (`:943+`).
- All later sensor I/O goes through the same userspace-driven path:
  `CFG_SLAVE_READ_I2C` in `msm_sensor.c:607-665` copies a
  `msm_camera_i2c_read_config {slave_addr, reg_addr, addr_type,
  data_type}` from userspace, shifts `slave_addr >> 1` into the CCI
  client SID, and issues `i2c_read`. Register-init and mode tables
  travel the same way (`power_setting_array`, `sensor_init_params`).
- What *is* in the kernel tree: the CCI register model
  (`cci/msm_cam_cci_hwreg.h`: M0 regs at `0x100`+, M1 at `0x200`+,
  Q0 queue regs at `0x300`+, IRQ status masks; `cci/msm_cci.c` queue
  command programming), the generic sensor/EEPROM/actuator/OIS
  frameworks, and — as the one in-kernel exception — the
  `lc898123f40_flash` EEPROM driver with its own register protocol
  (`qcom,slave-addr` read at `lc898123f40_flash.c:1791` *if present in
  DT*; taimen DT has no such prop, §2, so even this part's address is
  userspace-supplied on taimen). There is no `imx362`/`imx179` sensor
  driver file in the wahoo kernel tree at all (grep over `drivers/media`
  finds sensor files only for the generic framework + actuator/eeprom/
  ois/flash subdevices).

So the Android architecture is: **proprietary userspace camera HAL
owns sensor identity** (per-sensor config: slave address, ID
register/value/mask, power sequence, mode tables — shipped in vendor
HAL blobs/`chromatix` data on the device, not in GPL kernel source).
The kernel is a transport + power/GPIO executor fed by ioctls.

### 4.1 Discovery paths that can actually work (in order)

1. **Stock-Android runtime log (cheapest, authoritative for values).**
   On an unmodified taimen booted to Android, open the camera HAL probe
   path and capture the kernel's own CDBG lines quoted above
   (`Slave addr 0x%X`, `sensor_id_reg_addr 0x%X sensor_id 0x%X`,
   `power up size …`) plus the "I2c probe succeeded" line
   (`msm_sensor_driver.c:88`) per slot. This yields the exact
   `slave_addr` (already >>1-normalized in-kernel — record both forms),
   ID reg/value/mask and addr_type per sensor without guessing.
   **[VERIFY on device; method only — no values asserted here.]**
2. **Vendor-partition strings/tables (desk, offline).** Search the
   stock vendor image's camera HAL libraries/config for sensor-name
   strings and slave-addr/ID tables. Treat any filename/layout as
   **[VERIFY]** until looked at on a real image; do not cite a path
   from memory. Whatever is found is *data to confirm by path 1/3*,
   not a driver constant by itself. (Licensing: extract values/facts,
   not blobs of vendor code, into this repo.)
3. **OpenBSD CAM0 itself (§5).** Once a sensor slot is powered
   correctly, an ACK scan + raw ID-register reads (§5 Phase B) confirm
   or refute paths 1–2 on taimen hardware. CAM0 is the *confirmation*
   tool, not the discovery oracle for unknown register widths: a
   blind read at the wrong reg width/address proves nothing (see
   fail taxonomy in §5).

Explicitly **not** a path: copying IMX362/IMX179 slave addresses, ID
registers or values from other phones' mainline drivers, QRD DTSIs
(§2 trap), or memory. Sony sensors commonly use 16-bit register
addressing and an ID at a low register, and may sit at more than one
7-bit alias depending on strap pins — all of which is exactly what
paths 1–3 must establish for *this* board. Until then every candidate
value in a CAM0 log must be labelled **[VERIFY]**.

## 5. CAM0 — minimal probe milestone (CCI bus scan log)

CAM0 is the *entire* camera commitment recommended now. It proves the
CCI block is reachable and the fitted sensors answer on the bus. It
streams nothing, registers no `/dev/video` node, and touches no
CSIPHY/CSID/ISPIF/VFE register.

### 5.1 Prerequisites (all must hold; CAM0 is BLOCKED, not failed, without them)

| Prereq | Why | Status today |
|---|---|---|
| CCI clocks + CAMSS GDSC live (or proven ABL-left) | Unclocked CCI reads back garbage/timeouts | CAMCC/MMSS clocks missing (`docs/driver-matrix.md:26` GCC row; vendor cells §1). ABL-left state **[VERIFY]** |
| TLMM pinctrl for CCI pins + MCLK0/MCLK pins | CCI_DATA/CLK and MCLK must be muxed to the camera function | No `qcom,msm8998-pinctrl` driver (`docs/driver-matrix.md:25`) |
| PMIC GPIO rails: rear DVDD/AVDD/AVDD2 (+OIS/VAF off for CAM0), front DVDD/AVDD; `cam_vio` 1.8 V via `pm8998_lvs1` | An unpowered sensor NACKs everything — scan result would be a meaningless false negative | SPMI/PMIC-GPIO partial, RPM regulators missing (`docs/driver-matrix.md:17-18,20,27-28`) |
| MCLK 24 MHz per slot (`qcom,clock-rates=<24000000>`) | Sony sensors need MCLK running to answer ID reads reliably | MMSS MCLK clocks missing (same row as CCI clocks) |
| Reset sequencing per DT (`qcom,gpio-reset`: rear `tlmm 24`, front `tlmm 23`) | Assert→rails/MCLK→deassert order from §2 labels | TLMM driver (above) |

CAM0 must **log which prerequisite mode it used for each item**
(real driver enable vs ABL-left state assumed) — a scan log without
that annotation is not reproducible evidence. If any prereq cannot be
met, the correct CAM0 outcome is "blocked on <prereq>", recorded in the
test log; do not run a token scan on an unpowered bus and record
"no sensors".

Guardrails: power rails in DT order, no rapid rail toggling; if the
power/clock drivers are absent, stop. Never issue CCI *writes* to a
scanned address in CAM0 (a write to an EEPROM/OIS/actuator address
sharing the same master — rear master 0 has sensor + `lc898123` EEPROM
+ actuator + OIS, front master 1 has sensor + EEPROM — must not happen
accidentally). Probe reads only.

### 5.2 Procedure (probe-only, serial log is the deliverable)

1. Match stock node `qcom,cci@ca0c000` (`0xca0c000/0x4000`, IRQ SPI
   0x127 as encoded). Map it; program the **100 kHz standard-mode**
   timings from the DT child `qcom,i2c_standard_mode` (§1) — slowest
   mode for a first scan. Log mode + timing values used. (400 kHz
   fast mode is a CAM0-repeat variant once 100 kHz ACKs.)
2. Per CCI master (0 = rear, 1 = front), in order:
   a. Power the slot (§5.1 rails + MCLK 24 MHz), hold reset asserted,
      then deassert; settle per sensor norms **[VERIFY]**; log rail/
      clock/reset steps taken.
   b. **Phase A — address ACK scan.** For each 7-bit address
      `0x08`–`0x77` (skip reserved `0x00–0x07`, `0x78–0x7f`): one
      zero-length / repeated-start probe read via the CCI queue,
      bounded retries (Android uses `cci_client->retries = 3`,
      `msm_sensor_driver.c:920` — a reasonable CAM0 bound), bounded
      per-transaction timeout with the timeout logged as its own
      result (not collapsed into NACK). Log `master addr ack/nack/
      timeout` for every address — the full map, not just hits.
   c. **Phase B — ID reads (only at ACK addresses, only with
      candidates from §4.1).** For each ACK address and each candidate
      ID register from the §4.1 desk/runtime step: read 1–2 bytes at
      the candidate register width, log **raw bytes returned**
      regardless of match/mismatch. If no candidate exists yet, Phase
      B is skipped and CAM0 ends at the ACK map — that is still a
      pass for CAM0-Phase-A (see §5.3).
   d. Power the slot down in reverse order, reset re-asserted.
3. Repeat the whole scan cold-boot (power cycle) once Phase A passes
   warm — ABL-left clock/rail state differs between the two (§5.1
   annotation matters here).

Expected annotations for the log (from §2, to be confirmed): master 0
ACKs may include up to four devices (sensor, EEPROM, actuator, OIS —
only those powered in CAM0; actuator/OIS rails are off in CAM0, so
their absence is expected, not a failure) and master 1 up to two
(sensor, EEPROM). An ACK map that matches a §4.1 candidate address for
the sensor slot is the goal; extra/missing subdevice ACKs are recorded,
not "fixed" by writing to them.

### 5.3 Pass / fail taxonomy

| Outcome | Meaning | Next step |
|---|---|---|
| **CAM0-A pass:** reproducible ACK map per master, cold + warm, no hangs; kernel boots normally after probe | CCI block + power/clock/reset path work; at least sensor-slot addresses identified as ACKing candidates | Phase B / §4.1 path 1 to pin sensor identity |
| **CAM0-B pass:** Phase B raw bytes match a §4.1 ID value/mask at the candidate address | Sensor P/N confirmed on taimen hardware (closes the IMX362/179 question empirically) | Unblocks CAM1 scoping (§6) |
| **Blocked:** a §5.1 prereq unavailable | No information about sensors either way | Land the prereq driver first (M4/M6 ordering, §6) |
| **No ACK anywhere** | Power/clock/reset/mode problem — **not** evidence sensors are absent | Debug prereqs/mode; do not tweak sensor candidates |
| **ACKs but ID mismatch** | Wrong candidate reg/width/value, or wrong slot powered | Revisit §4.1; try remaining candidates; record all raw bytes |
| **CCI timeouts** | CCI programming/clock problem | Debug CCI queue setup against `msm_cci.c` model (§4) |

## 6. Verdict and ladder beyond CAM0 (deferral is the plan)

**Deferral verdict: keep `defer` (XL) for camera capture.** Rationale
stacked in §§1–4: no upstream compatible to port (§1.1), sensors
unnamed with identity values outside the kernel tree (§§2, 4), no
OpenBSD media/subdev framework and no non-USB `video_hw_if` backend
(§3), and hard dependencies on the M4 critical path (GCC/CAMCC clocks,
RPM regulators, TLMM, SPMI-GPIO) that every other subsystem also needs
first (`docs/driver-matrix.md:55-59` ordering; camera is not in the
M3/M4/M5 first-light, critical-path, or usable-system sets at all).

If camera work is ever un-deferred, the honest ladder is:

| Milestone | Scope | Gate |
|---|---|---|
| **CAM0** (§5) | CCI probe log only; sensor identity confirmed | Cold-boot ACK map + Phase B match, annotated per §5.1 |
| CAM1 | Real CCI driver (queue programming, both masters, timeouts) + sensor power sequences + ID-verified rear sensor driver skeleton (no modes yet) | ID match in-kernel; power-down clean |
| CAM2 | CSIPHY/CSID/ISPIF programming + raw MIPI lane capture to a kernel buffer (no VFE, no video node) — needs CAMCC/SMMU/GDSC stack | Frame-size-valid raw dump of a test pattern / dark frame |
| CAM3 | VFE programming + first non-USB `video_hw_if` backend (§3 design decision) | `video0` streams via `video(4)` ioctls |
| CAM4 | Front sensor, EEPROM (`lc898123` rear protocol), actuator/OIS/flash, mode tables with PLL/lane programming from §4.1 path 1/3 data | Both sensors stream; EEPROM data parsed |

CAM1 is M–L, CAM2 is L, CAM3 is L (mostly §3 framework risk, not
registers), CAM4 is L per sensor — XL overall, consistent with
`docs/driver-matrix.md:48`. CAM2+ also inherits the SMMU camera-context
and interconnect-vote problems (`docs/driver-matrix.md:35,37`), which
CAM0 deliberately avoids.

Explicit non-goals at every rung until CAM4: 3A (auto-exposure/focus
is doubly absent — no VFE statistics path *and* no libcamera-class
userspace on OpenBSD), JPEG/CPP/FD blocks (stock nodes exist; ignore
them), Easel PVC (out of scope, `docs/hardware.md:74-77`).

## 7. Open verifies (for whoever runs CAM0)

- **[VERIFY]** §4.1 path 1 values on stock Android (slave addr both
  forms, ID reg/value/mask, addr_type, i2c_freq_mode) per slot, before
  any Phase B read.
- **[VERIFY]** ABL-left CCI/CAMSS clock and GDSC state at `fastboot
  boot` handoff (§5.1) — determines whether CAM0 needs real CAMCC
  enables or can ride firmware state like the GCC-v0 precedent.
- **[VERIFY]** `pm8998_lvs1` (1.8 V `cam_vio`) state at handoff and
  whether sensor rails are ever on before Android userspace powers
  them (expected: off — hence §5.1).
- **[VERIFY]** CCI IRQ encoding (SPI 0x127) and whether CAM0 can stay
  polled-only (preferred for CAM0; IRQ adds nothing to a scan log).
- **[VERIFY]** Sensor MCLK settle/reset timing norms for the fitted
  parts once §4.1 path 1 identifies them.
