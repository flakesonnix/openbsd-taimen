# Audio plan — LPASS/QDSP6 + WCD934x/TAS2557 (Task 18, research only, no code)

Status: **READ-ONLY research.** Owns only this file. Effort **XL** overall
(`docs/driver-matrix.md:47`, M6); explicitly **deferred after network**
(USB-Ethernet ladder, `research/network-plan.md`) and after UFS rootfs +
RPM-GLINK milestones. Hardware facts from factory DTB/DTBO (host extraction
`/tmp/opencode/taimen-dtb/`, summarised in `research/taimen-dtb.md`),
factory `vendor.img` (host extraction, this task), upstream Linux master
(fetched 2026-12-20: `qcom_q6v5_pas.c`, `sound/soc/qcom/qdsp6/*`,
`apr.c`, `wcd934x.c`, `msm8998.dtsi`), Android wahoo 4.4 sparse tree
(`/tmp/opencode/android-wahoo/`), OpenBSD 8.0 tree
(`/tmp/opencode_a1/src`, `qcpas.c`, `qcscm.c`, `simpleaudio.c`,
`tascodec.c`, `audio_if.h`). Items needing the phone or mireo are marked
**[VERIFY]**.

## TL;DR verdict

1. **AUD0 (ADSP load probe) is the small, well-bounded first step — M.**
   OpenBSD already has 90% of the loader: `qcpas.c` (1713 lines) implements
   MDT hash-segment handling + SCM PAS (`qcscm_pas_*` in `qcscm.c`) +
   SMEM GLINK-native transport for SC8280/X1E80100. MSM8998 ADSP needs only:
   a new match string (`qcom,msm8998-adsp-pas`, pas_id=1, *no* AOSS
   load-state, *no* DTB/lite images), a shim DT rewrite of the stock
   `qcom,pil-tz-generic` node to the upstream shape, an APCS mailbox
   provider for the GLINK doorbell (shared with the RPM stack), and a
   host-assembled single-file firmware blob. No firmware-left-on shortcut
   exists here (unlike UFS0): ABL never loads ADSP, so the PAS load *is*
   the experiment.
2. **AUD1 (APR/QDSP6 version handshake) is L.** The GLINK-native channel
   machinery exists inside `qcpas.c` (intent reuse, RX_DONE_W_REUSE) but is
   currently wired only to the `PMIC_RTR_ADSP_APPS` protocol. AUD1 adds the
   `apr_apps2` channel + APR packet dispatch + ASM/ADM/AFE service-version
   queries (~400–600 lines). Upstream reference subset (APR path only,
   excluding AudioReach/APM which 8998 does not use): `apr.c` 722 +
   `q6core.c` 375 + `q6afe.c` 2011 + `q6afe-dai.c` 1201 + `q6asm.c` 1689 +
   `q6asm-dai.c` 1349 + `q6adm.c` 609 + `q6routing.c` 1261 ≈ **9,200 lines**
   (fetched master, 2026-12-20). OpenBSD needs only the core+asm+adm+afe
   transport subset, not voice/compress/LSM.
3. **AUD2 (sine out the speaker) is L–XL and bypasses WCD934x entirely.**
   Android taimen routes speaker playback as Q6 ASM stream →
   `Quaternary MI2S
   Playback`→TAS2557 (DTBO frag32 `wahoo,use-external-amp`,
   `wahoo,external-amp-be-sname="Quaternary MI2S Playback"`,
   codec `ti,tas2557s@4d` on I2C7 `i2c@c1b5000`), *not* through the codec's
   WSA/SoundWire path (`qcom,wsa-max-devs=<0>`, tasha disabled by frag33).
   So AUD2 = Q6 ASM stream + ADM route + AFE QUAT-MI2S port + a new
   TAS2557 I2C driver (TI Smart Amp, PPC3 calibration + uCDSP firmware).
   Headphone/earpiece/mic (WCD934x Tavil) is **AUD3 stretch, out of
   ladder**: its control plane is genuinely ambiguous (see §4) and must
   not block speaker sine.
4. **OpenBSD audio fit: a new `qcsnd` card driver** implementing
   `struct audio_hw_if` (`sys/dev/audio_if.h:68`), following the
   `simpleaudio`/`graphaudio` card pattern (`config_defer` until the PAS/GLINK
   side is up, then `audio_attach_mi`). There is **no `qcsnd` in tree
   today** (grep-verified); the name is this plan's proposal. `audio(4)`
   attach is deferred (`config_defer`, cf. `simpleaudio_attach_deferred`)
   because ADSP load happens at mountroot — `qcsnd` must attach after
   `qcpas` has booted the DSP and opened the APR channel.
5. **Firmware is verified on the host, split on disk.** Factory
   `vendor.img` (`/firmware/`, extracted this task from
   `/tmp/opencode/taimen-factory/inner/image-taimen.zip` on p53) contains
   `adsp.mdt` (7260 B) + `adsp.b00`…`adsp.b11` segments, `cpe_9340.*`
   (codec DSP, AUD3 only), `tas2557_cal.bin` (symlink →
   `/persist/audio/tas2557_cal.bin`, per-unit!), `tas2557s_uCDSP.bin`
   (46,874 B) and `tas2557s_PG21_uCDSP.bin` (51,609 B). Whether mireo's
   ffs carries a pre-assembled `qcom/pixel2/adsp.mdt` is **[VERIFY on
   mireo]** — not checked from this host; the factory image is the
   authoritative fallback either way.

---

## 1. What exists today, exactly

### 1.1 OpenBSD side

| Piece | State | Evidence |
|---|---|---|
| PAS loader `qcpas` | **Exists, wrong SoCs.** Matches only `qcom,sc8280xp-adsp-pas` / `qcom,x1e80100-adsp-pas` (`qcpas_match`, `qcpas.c:160-161`). Implements: MDT parse incl. hash segment concat (`qcpas_mdt_init:452-577`), `qcscm_pas_init_image/mem_setup/auth_and_reset` (`qcscm.c:839,868,899` — generic per-peripheral-id SCM PIL svc 0x02), ready-IRQ wait 5 s, then GLINK-native over SMEM (ids 478/479/480) with intent reuse and a protocol table currently containing only `PMIC_RTR_ADSP_APPS` (`qcpas.c:754-756`). Load is deferred to mountroot (`config_mountroot`, `:212`). | 1713 lines |
| Trimmed from TAIMEN | `qcpas` is in the trimmed-other-SoCs comment block (`kernel/TAIMEN:120`), no config line; `qcscm*`/`qcsmem*`/`qcsmptp*` **are** in TAIMEN (`:134-136`). | — |
| GLINK (ADSP edge) | Inside `qcpas` only (file-local `qcpas_glink_*`). No generic rpmsg/GLINK framework; RPM-GLINK is separate (msg-ram xprt, `research/rpm-glink-plan.md`). ADSP edge uses the **SMEM native xprt** (`qcom,glink-smem-native-xprt-adsp@86000000`, stock DT), the same transport `qcpas_glink_attach` already speaks (SMEM 478/479/480, `qcom,remote-pid`, mbox kick `:758-807`). | — |
| APCS mailbox provider | **Missing.** Framework only (`mbox_channel_idx/mbox_send`, `ofw_misc.h`). RPM plan §3.1 scopes `qcapcs` (~120 LOC, BIT(idx) at `0x17911008`). ADSP GLINK needs idx 9 (upstream `mboxes = <&apcs_glb 9>`, stock xprt `qcom,irq-mask=<0x200>` = BIT(9) ✓). | shared with RPM1 |
| QDSP6/APR client | **None.** No `qcsnd`, no APR, no Q6 service code anywhere in tree (grep-verified). | — |
| Audio card drivers | `simpleaudio` (`simple-audio-card`, 583 lines) + `graphaudio` (501 lines) — DAI-pair pattern with `config_defer` + `audio_attach_mi` (`simpleaudio.c:113,207`). Both in GENERIC (`GENERIC:135-139`), neither in TAIMEN. | templates for `qcsnd` |
| TI Smart Amp codec | `tascodec` for **TAS2770** (I2C, 407 lines, `GENERIC:627`) — DAI-codec shape, no calibration/firmware loading. Nearest template for TAS2557, but 2557 adds PPC3 cal file + uCDSP blob load (new work). | §5 |
| SLIMbus / SoundWire | **None.** No NGD/BAM driver. Blocks upstream-style WCD934x (AUD3). | matrix |
| QUPv2 I2C/SPI | **None** (GENI `qciic` only; matrix L, `docs/driver-matrix.md:30`). Blocks TAS2557 (I2C7), WCD934x-SPI variant, touch, charger. Shared M4/M6 work, not audio-owned. | — |
| `audio(4)` frontend | `audio_attach_mi` + `struct audio_hw_if` (`audio_if.h:68-144`): open/close, set_params, allocm/freem, trigger_output/input, halt_*, mixer ports. `uaudio`/`azalia` are the self-contained-hw precedents. | — |

### 1.2 Stock DT reality (runtime = base + DTBO idx12, ABL-patched)

From `research/taimen-dtb.md` + this task's extraction
(`/tmp/opencode/taimen-dtb/taimen-{base,dtbo12}.dts`,
`merge-diff.json`):

- **ADSP PIL node** (`/soc/qcom,lpass@17300000`, base): `compatible=
  "qcom,pil-tz-generic"`, `reg=<0x17300000 0x100>`, single wdog IRQ
  `<0 0xa2 1>` (SPI162 edge), `qcom,pas-id=<1>`, `qcom,smem-id=<0x1a7>`
  (=423, the crash-reason SMEM id Linux also uses), `qcom,sysmon-id=<1>`,
  `qcom,ssctl-instance-id=<0x14>`, `qcom,firmware-name="adsp"`,
  `memory-region=<&pil_adsp_region>` (0x8b200000/0x1a00000, `no-map`),
  `vdd_cx-supply` → vendor `rwcx` level regulator, `clocks=<GCC hashed>`
  named `"xo"`, `status="ok"`. Ready/fatal/stop signalling is via
  **PM8998 GPIO pins** (`qcom,gpio-err-fatal/proxy-unvote/err-ready/
  stop-ack/force-stop`), not SMP2P interrupts — the upstream shape differs
  (§2.1).
- **GLINK ADSP xprt**: `qcom,glink-smem-native-xprt-adsp@86000000`
  (`reg=<0x86000000 0x200000 0x17911008 0x04>`, `qcom,irq-mask=<0x200>`,
  IRQ `<0 0x9d 1>` = SPI157 edge, `label="lpass"`,
  `qcom,qos-config=<0x70>`, ramp 0xaf) + `qcom,glink-qos-config-adsp`
  (mtu 0x800). Stock GLINKPKT node names the APR channel:
  `qcom,glinkpkt-ch-name="apr_apps2"`, edge `adsp` ✓.
- **SLIMbus audio NGD** (`slim@171c0000`, `qcom,slim-ngd`,
  `reg=<0x171c0000 0x2c000 0x17184000 0x32000>`, IRQs SPI163/164):
  children `tasha_codec` (`qcom,tasha-slim-pgd`, **disabled by DTBO
  frag33**), `tavil_codec` (`qcom,tavil-slim-pgd`, elemental-addr
  `[00 01 50 02 17 02]`, 32 codec IRQs, supplies all from one RPM rail
  phandle 0x42 at 1.8 V, micbias 1.8 V, mclk-rate 0x927c00 = 9.216 MHz)
  containing a **`wcd_spi` child** (`qcom,wcd-spi-v2`, master-bus-num
  0x0a in base → **0x02 after DTBO frag33**, chip-select 0,
  mem-base 0x100000) and a disabled `swr_master` (SoundWire, off).
  `msm_dai_slim` (`qcom,msm-dai-slim`) sits alongside.
- **Sound card** (`sound-tavil`, `qcom,msm8998-asoc-snd-tavil`): enables
  `mi2s-audio-intf` + `auxpcm-audio-intf`, `qcom,msm-mi2s-master=<1 1 1 1>`
  (LPASS masters all MI2S), routing ends `... "SpkrLeft IN","SPK1 OUT",
  "SpkrRight IN","SPK2 OUT"`. DTBO frag32 rewires routing, sets
  `qcom,wsa-max-devs=<0>` (no WSA amps), adds
  `wahoo,use-external-amp`, `wahoo,external-amp-be-sname=
  "Quaternary MI2S Playback"`, `...-codec-phandle=<&ti_tas2557_4d>`,
  `...-codec-dai-name="tas2557 Stereo ASI1"`, blackholes the
  us-euro/hph-en gpio props, and retunes QUAT MI2S to rx-lines=<2>,
  tx-lines=<1>, slave (base was rx=1/tx=2) with quat pinctrl default/sleep.
  `sound-9335` (tasha card) is disabled by frag32.
- **TAS2557** (DTBO frag32, on `i2c@c1b5000` = BLSP2 I2C7): `ti,tas2557s@4d`,
  `reg=<0x4d>`, `#sound-dai-cells=<1>`, PM8998 GPIOs reset-left=
  reset-right=**gpio6** (shared), irq-left=gpio7, irq-right=gpio8,
  `ti,left-channel=<0x4c>`, `ti,right-channel=<0x4d>`, `ti,i2s-bits=<0x18>`
  (24-bit), `ti,cal-file-name="tas2557_cal.bin"`, `status="ok"`.
  Sibling `nxp,tfa98xx` nodes @0x34/0x35 are `disabled` (decoys/other rev);
  a bare `tfa98xx@34 status="ok"` also appears — do not bind it.
- **MI2S DAI nodes** (`qcom,msm-dai-mi2s`): prim/sec/tert/quat/quin/senary
  (dev-ids 0,1,2,3,5,6). Taimen speaker path uses **quat (dev-id 3)**.
  TLMM pin groups for pri/sec/tert/quat MI2S (mclk/sck/ws/sd0/sd1, +sd2/sd3
  for quat) exist in base DT; quat active pins are (re)asserted by frag32.
- **Clocks**: codec MCLK sources are `qcom,audio-ref-clk` nodes —
  `audio_ext_clk` (GPIO13 pin + RPM clock, phandle 0x41; DTBO frag33
  points tavil `clocks` at it + a hashed GCC cell 0xcbfe416d) and
  `audio_ext_clk_lnbb` (`qcom,node_has_rpm_clock`, **disabled by frag32**).
  LPASS core clocks in upstream shape come from GCC (`LPASS_Q6_AXI` class)
  + RPM XO; stock ADSP node lists only `"xo"`.
- **SMMU**: `lpass_q6_smmu: arm,smmu-lpass_q6@5100000` (tz-device-id
  "LPASS", clock `lpass_q6_smmu_clk`) — no OpenBSD match; AUD0–2 rely on
  Q6-programmed SMMU state as Linux PAS/`q6v5` do (see §6 risk).

### 1.3 Upstream Linux shape (the shim target)

`msm8998.dtsi:3260-3291` (`remoteproc_adsp`):
`compatible="qcom,msm8998-adsp-pas"`, `reg=<0x17300000 0x4040>`, interrupts
wdog SPI162 + SMP2P slave-kernel ints 0..3, `clocks=<&rpmcc
RPM_SMD_XO_CLK_SRC>` `"xo"`, `memory-region=<&adsp_mem>`
(0x8b200000/0x1a00000 `no-map` — **identical phys/size to stock pil
region** ✓), `power-domains=<&rpmpd RPMPD_VDDCX>` `"cx"`, child
`glink-edge` (SPI157, `label="lpass"`, `qcom,remote-pid=<2>`,
`mboxes=<&apcs_glb 9>`). Wahoo downstream enables it with
`firmware-name="qcom/pixel2/adsp.mdt"` (`wahoo.dtsi:107-110`) — note there
is **no taimen audio card upstream** (`sound/soc/qcom/msm8998.c` is
downstream-only; master returns 404, verified this task, matching
`research/linux-references.md:112`).

PAS data upstream (`qcom_q6v5_pas.c:1097-1106`, `adsp_resource_init`):
`pas_id=1`, crash_reason_smem=423, **no `load_state`** (8998 has no AOSS —
the X1E/SC8280 `load_state="adsp"` AOSS vote must be skipped),
`auto_boot=true`, ssr `lpass`.

---

## 2. AUD0 — ADSP load probe (what `qcpas` needs for 8998)

### 2.1 Shim DT rewrite (stock pil node → upstream shape)

Mirror the USB-plan approach (`research/usb-host-plan.md` §4): in the shim's
ABL-DTB copy, rewrite `/soc/qcom,lpass@17300000`:

1. `compatible` := `qcom,msm8998-adsp-pas` (+ keep stock fallback string).
2. `reg` := `<0x17300000 0x4040>` (stock 0x100 window covers only the PIL
   header; qcpas maps `fa_reg[0]` as-is — enlarge to upstream size so
   halt/status registers are reachable; **[VERIFY]** against Q6v5 pas
   register offsets used at runtime — Linux 8998 pas uses `reg` base only
   for wdog-status read on crash).
3. Interrupts: add `interrupt-names="wdog","fatal","ready","handover",
   "stop-ack"` + upstream-style entries. **Problem:** stock signals ready/
   fatal via PM8998-GPIO pins, upstream via SMP2P slave-kernel interrupts
   (`adsp_smp2p_in` under `smp2p-lpass`, `qcom,smem=<443>,<429>`,
   APCS idx10). `qcpas_intr_establish` resolves names via
   `OF_getindex(node,name,"interrupt-names")` + `fdt_intr_establish_idx`
   — it does not parse `qcom,gpio-*` props. Two AUD0 options:
   (a) shim synthesizes the full upstream `smp2p-lpass` subtree (phis →
   `qcsmptp` interrupt controller) — cleaner, matches SC8280 shape;
   (b) qcpas-8998 variant reads the GPIO props and establishes via
   `qcpmicgpio` IRQ domain. **Recommend (a)**; keep (b) as fallback if
   SMP2P-int delivery doesn't work on 8998 **[VERIFY — this is AUD0's
   highest-risk unknown; the 5 s ready-wait in `qcpas_mdt_init` is the
   pass/fail signal]**.
4. Add `glink-edge` child: IRQ SPI157, `label="lpass"`,
   `qcom,remote-pid=<2>`, `mboxes=<&apcs_glb 9>` (synthesize an
   `apcs_glb` mailbox node if absent — stock DT has none in this shape;
   the xprt node's `irq-reg-base=0x17911008`/mask 0x200 already encode the
   same numbers and can seed the synthesis).
5. `memory-region` := stock `pil_adsp_region` phandle (already
   0x8b200000/0x1a00000 `no-map` — reuse verbatim; **never** the reusable
   `adsp_region` pool).
6. `clocks` := keep stock hashed `"xo"` cell — with no rpmcc provider it
   no-ops, and XO is firmware-on (RPM plan T0). When `qcrpmcc` lands,
   shim rewrites to `<&rpmcc 0>`. `qcpas_init` calls
   `clock_enable(node,"xo")` + `power_domain_enable_all` (`qcpas.c:433-434`)
   — both silent no-ops until providers exist; VDDCX likewise rides the
   firmware vote (RPM plan §5: ADSP/LPASS *is* an rpmpd consumer, but
   swen-only/T0 suffices for load; real corner voting is post-AUD2).
7. `firmware-name` := `qcom/pixel2/adsp.mdt` (assembled blob, §2.3).

### 2.2 `qcpas.c` delta (kernel)

Small, mechanical:
- `qcpas_match`: add `qcom,msm8998-adsp-pas` → `sc_pas_id=1`,
  `sc_load_state=NULL` (skip AOSS `qcaoss_send` at `:420-431`),
  `sc_dtb_pas_id=sc_lite_pas_id=0` (skip `:402-418` branches),
  `sc_chg_ctrl=0`.
- `qcpas_map_memory`: already handles `nitems(memreg)=2` with zero-fill of
  absent second entry; single-region 8998 works as-is (note its bounds
  check at `:536` uses `sc_mem_size[0]` for segment copies — correct for
  single-region, keep an eye out in review).
- Config: add `qcpas* at fdt?` to TAIMEN/TAIMENRD (currently trimmed,
  `kernel/TAIMEN:120`). Boot-order: `qcpas` loads at mountroot, so it
  needs a rootfs to load firmware from (§2.3 size constraint) — this is
  why AUD0 sits **after** UFS-root (or a deliberately enlarged test
  ramdisk), not in the first-light kernel.
- No change needed to MDT/SCM paths: 8998 firmware is `MDT_TYPE_HASH`
  segment + `MDT_RELOCATABLE` PT_LOADs (verified §2.3), exactly the shape
  `qcpas_mdt_init` handles (`relocate` → `minpa` base, `:529`).

### 2.3 Firmware: split files → one blob (host step)

Verified from factory `vendor.img` `/firmware/` (this task):

| file | size | role |
|---|---|---|
| `adsp.mdt` | 7,260 | ELF hdr + 12 phdrs + seg0 (436 B, flags 0x07000000) + seg1 hash (6,824 B @0x1000, flags 0x02200000 = HASH) |
| `adsp.b00` | 436 | seg0 duplicate (metadata) |
| `adsp.b01` | 6,824 | seg1 (hash) |
| `adsp.b02`…`b06`, `b08`, `b09`, `b11` | 381,616 / 104,076 / 1,196 / 2,446,536 / 11,680 / 6,383,528 / 69,380 / 305,840 | PT_LOAD segs 2–6, 8, 9, 11 |
| *(absent)* `adsp.b07`, `b10` | — | segs 7, 10 have `p_filesz=0` (BSS only) |

Phdr PT_LOAD paddrs span 0x91900000…~0x93300000 → span 0x1A00000, exactly
the pil region size ✓ (relocatable: loaded at region base +
`paddr−minpa`). Assembled single-file size ≈ 9.8 MB (last seg ends
0x8fd000+305,840). `qcpas_mdt_init` **rejects split files** ("metadata/
firmware split segment not supported", `:508,:546`) — it requires one
contiguous buffer whose segment offsets match phdr offsets. So the host
step is: concatenate segment files at their phdr `p_offset`s (zero-pad
gaps for the filesz=0 segs) into `adsp.mdt`, sha256 it, install to
`/etc/firmware/qcom/pixel2/adsp.mdt` on the target root. **[VERIFY on
mireo:]** if mireo's ffs already carries a pre-assembled
`qcom/pixel2/adsp.mdt` (as linux-firmware-style trees do), this step is a
copy; otherwise assemble from the factory image above (script ~30 lines
of Python, run at AUD0 build time, not committed as a blob).

**Size constraint (load-bearing):** `TAIMENRD` has
`MINIROOTSIZE=24576` (12 MiB mr.fs, `kernel/TAIMENRD:73`) and the shim
64 MiB ELF block budget (`research/shim-ramdisk-layout.md`). A 9.8 MB
firmware inside mr.fs almost certainly does not fit alongside kernel +
base sets. AUD0 therefore wants a **real rootfs** (UFS per
`research/ufs-plan.md`, or USB-stick root) with firmware in `/etc/firmware`,
or a dedicated trimmed test kernel. Do not block AUD0 on re-sizing the
installer ramdisk; state the root choice in the AUD0 boot log.

### 2.4 AUD0 pass criterion

Cold boot ×3: serial log shows firmware load + `ready` IRQ inside 5 s
(`qcpas_mdt_init` success path, `:567-572`), no fatal/wdog IRQ, SMEM 423
crash-reason reads 0 (optional readback print), and the DSP stays up
during a ≥60 s idle (RPM-vote decay check, same form as UFS0 §3.3).
Failure taxonomy: SCM `init_image` fail → TZ/PAS-id or metadata hash
problem; `mem_setup` fail → region size/phandle; auth fail → hash seg
assembly; ready timeout → interrupt path (§2.1.3) or XO/VDDCX dead.

---

## 3. AUD1 — APR/QDSP6 handshake (no audio yet)

### 3.1 Transport: GLINK `apr_apps2` channel

Stock DT already names it (`glinkpkt-ch-name="apr_apps2"`, edge `adsp`).
Upstream: `apr.c` (722 lines) is an rpmsg client over the GLINK edge;
`q6core.c` (375) is the Q6DSP core driver on top. OpenBSD equivalent:
add an `APR_APPS2` entry to `qcpas_glink_protocols[]`
(`qcpas.c:754-756`, today only `PMIC_RTR_ADSP_APPS`) with
init/recv callbacks; the existing intent machinery (`qcpas_glink_send`
via remote intents, `RX_DONE_W_REUSE` handling) carries APR packets.

**Known qcpas limitation to fix in AUD1:** `qcpas_glink_recv_open_ack`
(`:1081-1099`) allocates 5 local intents of 1024 B but only ever sends the
last one to the remote — effectively one 1024 B remote intent. APR
responses (svc version tables, fw info) can exceed this. AUD1 must offer
several larger remote intents (e.g. 4× 8 KiB = the stock
`qcom,mtu-size=<0x800>`×QoS geometry is a hint, **[VERIFY]** live sizes)
and handle `RX_INTENT_REQ`. Also add explicit disconnect/timeout handling:
AUD1 queries use `tsleep` with a 5 s bound, never hangs boot.

### 3.2 Protocol subset for AUD1

APR packet = `{hdr, svc_id, dest_id, src_id, token}` + payload; services
needed by AUD2:
- **ASM** (`0x00010B??` module id space): stream open/write for AUD2;
  AUD1 only queries version (`apr_q6_asm_get_version` equivalent).
- **ADM** (routing): version query in AUD1; route cmds in AUD2.
- **AFE**: version query in AUD1; port open + media fmt in AUD2.
- Core fw-version query (`q6core_get_fwk_versions`/`get_svc_versions`
  equivalents — `q6core.c:151,181`).

AUD1 pass criterion: cold-boot log prints ASM/ADM/AFE service versions +
ADSP fw version string (from APR fw-info query), all within timeouts;
repeat ×3 (catches intent-exhaustion flakiness). No MI2S pins toggled, no
codec touched — AUD1 failing must leave the phone silent-but-booted.

---

## 4. Codec control planes — the WCD934x question (AUD3, scoped, not scheduled)

Taimen has **both** a SLIMbus NGD with a Tavil PGD child **and** a
`qcom,wcd-spi-v2` child under it (DTBO: SPI bus 2 = `spi@c176000`,
frag30 `status="ok"`; base bus 10). Evidence conflicts:

- **Upstream Linux `wcd934x.c` (5,911 lines fetched) is SLIMbus-only**:
  `struct slim_device`, regmap over SLIMbus elemental access, RX/TX
  `slim_stream` channels (`wcd934x.c:501-534,1688+`). No SPI anywhere.
- **Android wahoo `wcd9xxx-core.c` is also SLIMbus** for registers
  (`slim_request_val_element`, `wcd9xxx_slim_*`, `/tmp/opencode/android-wahoo/drivers/mfd/`).
- The `wcd_spi` node exists in factory DT with `mem-base-addr=0x100000`
  — plausibly the codec's SPI *slave* register window used by the
  vendor driver in a different build, or vestigial from the tasha/9335
  sibling design. The sparse android tree lacks the actual
  `sound/soc/codecs/wcd934x/` driver dir, so the shipped kernel's real
  transport is **[VERIFY at AUD3 time]** (read Android `dmesg` codec
  presence on stock, or sensor-read the SPI2 pins).

Scoping consequence: whichever way AUD3 lands, OpenBSD must first build
either (a) a SLIMbus NGD+BAM driver (XL, no template in tree), or
(b) a QUPv2 SPI driver (already on the M4 critical path for touch) plus a
WCD934x regmap subset. Both are AUD3-sized. **AUD2 deliberately needs
neither** — §5.

Other codec-adjacent AUD3 firmware: `cpe_9340.mdt`+.bXX (in factory
vendor, ~400 KB total) is the WCD934x-internal DSP for always-on voice/
MAD — ignore indefinitely; `tas2557_cal.bin` symlink target lives in the
per-unit `/persist` partition (sda4), readable only after UFS0-style
access (§5.2).

---

## 5. AUD2 — sine out (speaker only)

### 5.1 Q6 audio path (upstream subset, OpenBSD `qcsnd`)

Data path for one PCM stream (from upstream `q6asm.c`/`q6adm.c`/`q6afe.c`
applicable subsets):
1. **ASM open**: `ASM_STREAM_CMD_OPEN_WRITE_V3` (0x00010DB3,
   `q6asm.c:50`) with PCM media fmt (48 kHz, S16, stereo — MULTI_CHANNEL
   _PCM_V2 0x00010DA5) → stream handle.
2. **Shared memory**: `ASM_CMD_SHARED_MEM_MAP_REGIONS` (0x00010D92) maps
   2–4 AP-side DMA buffers (Q6-physical = pil-region-adjacent DMA-coherent
   allocations); buffer data is written directly by AP, `WRITE_V2`
   (0x00010DAB) rings the doorbell, `DATA_EVENT_WRITE_DONE_V2`
   (0x00010D99) completes each block. This maps cleanly onto OpenBSD
   audio: `allocm` returns coherent DMA mem; `trigger_output` primes the
   ring; block completion callback arrives via the GLINK rx task →
   invoke the audio `intr(arg)`.
3. **ADM route**: `ADM_CMD_ROUTE` connects ASM stream → AFE port
   (`QUAT_MI2S_RX`, dev-id 3 quat) — `q6adm.c` subset (~609 lines
   upstream; AUD2 needs open/route/set-dev-path only).
4. **AFE port**: `AFE_PORT_CMD_OPEN` for QUAT MI2S RX + media fmt
   (48 k/24-bit/2ch to match TAS2557 `ti,i2s-bits=<0x18>`), LPASS master
   BCLK/WS/MCLK from the AFE clock tree (firmware-configured at open;
   AP-side GCC LPASS branches left firmware-on for v1, **[VERIFY]** via
   AUD2 failure prints — same T0 stance as RPM/GCC plans).
5. **EOS/flush**: `ASM_DATA_CMD_EOS` (0x00010BDB), `STREAM_CMD_CLOSE`.

Explicitly **excluded** from AUD2: voice (`q6voice`, 8,699 lines vendor /
upstream subset), compress/MP3/FLAC decode in Q6, LSM/hotword, loopback,
HDMI/DP audio, USB audio (`q6usb`), AudioReach APM (845+ only), resampling
in DSP (userspace/sndio converts to 48 k stereo instead).

### 5.2 TAS2557 driver (`tas2557` at iic) — new, ~400–600 lines

Shape after `tascodec.c` (TAS2770, 407 lines) but with two additions that
driver lacks:
- **PPC3 calibration load**: `ti,cal-file-name="tas2557_cal.bin"` is a
  *per-unit* file (factory symlink →
  `/persist/audio/tas2557_cal.bin`). Without it the amp's speaker-protection
  model is uncalibrated — volume may be wrong or the chip may fault.
  AUD2 plan: read the file once from the persist partition (UFS0 access,
  GPT `persist` = sda4) on the host, install to `/etc/firmware/`; fall
  back to a documented generic cal if unavailable, with a loud dmesg
  warning and low initial gain. **[VERIFY]** the PPC3 bin format from the
  TI datasheet/Android driver behavior; do not copy vendor code.
- **uCDSP firmware**: `tas2557s_uCDSP.bin` (46,874 B) or
  `tas2557s_PG21_uCDSP.bin` (51,609 B) in factory vendor — which one
  taimen selects is **[VERIFY]** (selection logic lives in the Android
  TAS2557 codec driver, absent from the sparse local tree; try standard
  first, PG21 if the chip NACKs/status reads wrong).
- Control: I2C7 @0x4d via the future QUPv2 I2C driver; PM8998 GPIO6 reset
  (shared L/R), IRQ GPIOs 7/8 (level/edge **[VERIFY]** from datasheet;
  v1 may poll status regs and leave IRQs unclaimed); ASI1 config:
  I2S slave, 24-bit, slots from `ti,left/right-channel` 0x4c/0x4d
  (these are device addresses of the two chips-as-one-node? — the DT
  models a stereo pair as one node @0x4d with channel-addrs 0x4c/0x4d,
  **[VERIFY]** by probing both addresses at AUD2 bring-up).
- DAI role: registers like `tascodec` (a `dai_device` consumed by the
  card driver) **or**, simpler for v1, `qcsnd` pokes TAS2557 registers
  directly on stream open (hardcoded node lookup by `ti,tas2557s`
  compatible). Recommend: standalone `tas2557` dai driver from the start
  (~+100 lines over direct pokes) to keep `qcsnd` codec-free; the
  `simpleaudio` aux-Dai pattern (`simpleaudio.c:186-203`) is the model.

### 5.3 `qcsnd` (audio frontend)

- Match: new node synthesized by shim or declared in board DT as
  `qcom,msm8998-snd-tavil`-ish card node with quat-mi2s cpu phandle +
  tas2557 codec phandle (shim patch, ~40 lines FDT). Attach deferred
  until APR channel open succeeds (`config_defer` pattern).
- `audio_hw_if`: `set_params` forces SLINEAR_LE 16-bit, 48 kHz, stereo
  (round others), `allocm` coherent DMA, `trigger_output` ASM ring as
  §5.1.2, `halt_output` flush+close, mixer `output.master` via TAS2557
  digital volume (DVC) with `query_devinfo` single-port stub.
  `trigger_input` → ENXIO (no capture until AUD3).
- Config: `qcsnd* at fdt?` + `audio* at qcsnd?`, added only with AUD2
  (size discipline, as with network-plan §2).

### 5.4 AUD2 pass criterion

Bench (phone on bench, volume low first): generate 1 kHz sine WAV
(48 k stereo), play via `aucat`/`audioplay` from serial console;
**audible tone from the bottom speaker**, no GLINK/APR errors in log,
clean stop (EOS), volume ctrl audibly works. Record: cal-file source,
uCDSP variant chosen, TAS2557 reg dump at open. A silent-but-running
stream (DSP meters move, no sound) = codec/amp section fault taxonomy:
check TAS2557 addr/NACK, reset GPIO, ASI slot config, quat pins
(TLMM firmware-default until TLMM driver lands).

---

## 6. Risks and open questions

1. **Ready-interrupt path (§2.1.3)** — SMP2P-int synthesis vs PM8998-GPIO
   pins. AUD0's whole pass/fail can hinge on this.
2. **SMMU `lpass_q6`** — with no AP-side SMMU claim, Q6 firmware programs
   its own SMMU at boot (as on Linux, where the AP driver never touches
   it during PAS load). Watch for ADSP fatal immediately after auth.
3. **TZ/SCM on 8998** — `qcscm` matches (`qcom,scm-msm8998` fallback) but
   PIL svc behavior on 8998 hyp/TZ is unproven; `mem_protect` id absent
   for ADSP in stock DT (MSS has one) — expect plain PAS to work.
4. **XR/VDDCX votes** — AUD0/AUD2 ride firmware-left-on XO + CX domain
   (T0 tier, RPM plan §8). If ADSP load faults with clocks dead, the fix
   is RPM1 subset votes (LN_BB/XO) + rpmpd swen for VDDCX, already scoped.
5. **Intent exhaustion** (§3.1) — stock qcpas offers one 1 KiB remote
   intent; APR version/fmt responses must fit or AUD1 fixes offering first.
6. **TAS2557 cal/uCDSP unknowns** (§5.2) — per-unit cal from `/persist`;
   uCDSP variant selection; dual-address stereo model. All three are
   one-bit hardware experiments at AUD2, budgeted as such.
7. **SSR** — if ADSP crashes (fatal IRQ), v1 logs and leaves it dead
   (stock `qcom,gpio-force-stop`, sysmon/ssctl all ignored). No restart
   machinery in AUD0–2.
8. **Firmware provenance on mireo** — **[VERIFY]**: if mireo ffs has
   `/etc/firmware/qcom/pixel2/adsp.mdt` assembled, use it; else assemble
   from factory `vendor.img` (verified source above). Never commit blobs.
9. **GLINK QoS**: stock `qcom,mtu-size=<0x800>`/ramp props — AUD1 logs
   actual negotiated intent sizes rather than trusting DT.

---

## 7. Milestone ladder and sizes

| milestone | delivers | pass criterion | est. OpenBSD LOC | difficulty |
|---|---|---|---|---|
| **AUD0** | ADSP PAS load probe: qcpas 8998 match + shim DT rewrite (§2.1) + qcapcs (shared RPM1) + assembled firmware on rootfs | cold boot ×3 log: PAS auth ok + ready IRQ <5 s, SMEM423=0, 60 s idle alive; firmware sha256 logged | ~300–500 (incl. shared qcapcs ~120) + ~80 shim | **M** (after RPM0/1) |
| **AUD1** | APR handshake: `apr_apps2` protocol in qcpas + intent fix + svc/fw version queries | log prints ASM/ADM/AFE versions + fw version, ×3 cold boots, bounded timeouts | ~400–600 | **L** (async plumbing) |
| **AUD2** | Speaker sine: qcsnd + ASM/ADM/AFE-quat subset + tas2557 I2C codec (+cal/uCDSP load) | 1 kHz sine audible from speaker via audioplay/aucat, clean EOS, volume works | ~2,000–2,800 (qcsnd ~1,400 + tas2557 ~500) | **L–XL** |
| AUD3 (stretch) | WCD934x headset/mic/earpiece + capture | headset tone + mic capture test | XL (SLIMbus or SPI driver + 5,911-line upstream reference) | **XL, defer** |

Totals AUD0–2 ≈ **2,700–3,900 new lines**, consistent with matrix XL
(`docs/driver-matrix.md:47`). For scale, the Linux reference subset is
~9,200 lines (APR path) + q6v5_pas generic already-covered-by-qcpas +
wcd934x 5,911 (AUD3 only) + vendor qdsp6v2 84,148 (all streams — *not*
the target). TAS2557 has **no upstream Linux driver at all** (tree
listing verified 2026-12-20: tas2552/2562/2764/2770/2780… but no 2557) —
datasheet + PPC3 format are the reference, with `tascodec.c` (TAS2770)
as the OpenBSD-shape template.

Sequencing (binding): AUD0 after RPM0/RPM1 (APCS + XO votes) and after a
rootfs exists for firmware (UFS plan); AUD1/AUD2 after network ladder
(NET2) per task ordering. Nothing in AUD0–2 blocks on display/touch/WiFi.

## 8. Open verifies (for implementers)

- **[VERIFY on mireo]** pre-assembled `qcom/pixel2/adsp.mdt` in ffs (§2.3).
- **[VERIFY on HW]** SMP2P slave-kernel ints deliver `ready` on 8998 (§2.1.3) else GPIO-pin fallback.
- **[VERIFY on HW]** TAS2557 I2C addr(s) 0x4c/0x4d stereo model, uCDSP variant, cal-file sourcing from `/persist` (§5.2).
- **[VERIFY at AUD3]** WCD934x control plane SPI-vs-SLIMbus on shipped units (§4).
- **[VERIFY]** quat MI2S TLMM pin state left by ABL sufficient without TLMM driver (§5.4 taxonomy).

## Sources

Repo: `docs/driver-matrix.md:38,47`, `docs/bringup-roadmap.md:115`,
`docs/hardware.md:70-71`, `research/taimen-dtb.md:156,271-272,323-324`,
`research/linux-references.md:36,48,78,91,107,112,127,148-161`,
`research/upstream-openbsd.md:90,129-137`, `research/rpm-glink-plan.md`
(APCS §3.1, rpmpd consumer §5/§7), `research/ufs-plan.md` (rootfs),
`research/network-plan.md` (ordering), `research/usb-host-plan.md` §4
(shim-rewrite precedent), `research/shim-ramdisk-layout.md` (64 MiB block),
`kernel/TAIMEN:42,120,134-136`, `kernel/TAIMENRD:73`.

OpenBSD 8.0 (`/tmp/opencode_a1/src`): `sys/dev/fdt/qcpas.c` (match
:160-161, mountroot load :212, MDT :452-577, GLINK :682+,
protocols :754), `sys/dev/fdt/qcscm.c` (PIL svc :75-81, pas helpers
:839+), `sys/dev/fdt/simpleaudio.c` (card pattern :113,207),
`sys/dev/fdt/tascodec.c` (TAS2770 template), `sys/dev/audio_if.h:68`,
`sys/arch/arm64/conf/GENERIC:135-139,503-504,625-627`, stock DT values
quoted inline from `/tmp/opencode/taimen-dtb/taimen-base.dts`
(slim@171c0000:2028, pil lpass:4259, sound-tavil:16166,
quat-mi2s:14095) and DTBO frags 30/32/33
(`/tmp/opencode/taimen-dtb/taimen-dtbo12.dts:1446+`).

Linux master (fetched 2026-12-20): `arch/arm64/boot/dts/qcom/msm8998.dtsi`
(adsp_mem :69, smp2p-lpass :425, lpass_q6_smmu :1634, remoteproc_adsp
:3260), `drivers/remoteproc/qcom_q6v5_pas.c` (adsp_resource_init :1097),
`drivers/soc/qcom/apr.c` (722), `sound/soc/qcom/qdsp6/{q6core.c:375,
q6afe.c:2011, q6afe-dai.c:1201, q6asm.c:1689, q6asm-dai.c:1349,
q6adm.c:609, q6routing.c:1261}` + Makefile (APR vs APM split),
`sound/soc/codecs/wcd934x.c` (5911, SLIMbus), codecs dir listing (no
tas2557 upstream), downstream calebccff `wahoo.dtsi:107` (firmware-name).

Android wahoo 4.4 (sparse): `sound/soc/msm/msm8998_wahoo.c` (6943,
external-amp populate :6210), `drivers/mfd/wcd9xxx-core.c` (SLIMbus reg
access), `sound/soc/msm/qdsp6v2/` (84,148 total — vendor superset).

Factory image (this task, host-local only, blobs not committed):
`/tmp/opencode/taimen-factory/inner/image-taimen.zip` → `vendor.img`
(sparse→raw via simg2img) → `/firmware/adsp.{mdt,b00..b11}`,
`cpe_9340.*`, `tas2557_cal.bin` (symlink→/persist), `tas2557s{,_PG21}_uCDSP.bin`;
MDT phdr dump parsed this task (12 phdrs, hash seg1, relocatable loads,
span 0x1a00000 = pil region).
