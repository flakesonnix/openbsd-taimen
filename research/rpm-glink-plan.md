# C.9 — MSM8998 RPM-over-GLINK power stack research plan

READ-ONLY research. No code. Own file: this document only.

Scope: what OpenBSD lacks for the MSM8998 Resource Power Manager (RPM)
stack, the Linux protocol essentials, the exact clocks / power domains /
rails taimen consumers need, the firmware-left-on (enable-only) shortcut
vs a full vote stack, and a phased implementation plan (RPM0–RPM3).

## Sources and method

- Linux master (fetched raw, torvalds/linux):
  `drivers/rpmsg/qcom_glink_native.c` (1986 lines),
  `drivers/rpmsg/qcom_glink_rpm.c` (405),
  `drivers/soc/qcom/smd-rpm.c` (272),
  `drivers/clk/qcom/clk-smd-rpm.c` (1440),
  `drivers/pmdomain/qcom/rpmpd.c` (1190; formerly `drivers/soc/qcom/rpmpd.c`),
  `drivers/regulator/qcom_smd-regulator.c` (1548),
  `drivers/mailbox/qcom-apcs-ipc-mailbox.c` (198),
  `include/linux/soc/qcom/smd-rpm.h`,
  `include/dt-bindings/clock/qcom,rpmcc.h`,
  `include/dt-bindings/power/qcom-rpmpd.h`,
  `arch/arm64/boot/dts/qcom/msm8998.dtsi`, `msm8998-mtp.dts`,
  `pm8998.dtsi` / `pmi8998.dtsi` / `pm8005.dtsi`.
- Downstream taimen/wahoo DT: `msm8998-google-wahoo.dtsi`
  (msm8998-mainline `taimen/stable`, same file in calebccff/linux-wahoo).
- Stock taimen DT (ABL runtime input): node/property metadata already
  extracted in `research/taimen-dtb.md` (Phase C.5; blobs only in /tmp,
  nothing copied into the repo), corroborated for the GCC/supply/clock
  cells by `research/c9-hw-data.md` §1 (GCC `vdd_dig-supply` →
  `pm8998_s1_level`, vendor-encoded clock cells, zero `power-domains`
  props in stock DT). Taimen rail voltages cross-checked against the
  wahoo dtsi + upstream msm8998.dtsi/mtp.dts; every wahoo-vs-stock
  discrepancy is flagged where it occurs.
- OpenBSD side: upstream tree at `/tmp/opencode_a1/src` (8.0-era,
  `sys/dev/fdt/qc*.c`, `sys/dev/ofw/ofw_{clock,power,regulator,misc}.h`),
  this repo's `kernel/qcgcc8998.c` (GCC v0 enable-only precedent),
  `kernel/qcuartdm.c`, `kernel/TAIMEN`, `docs/{hardware,driver-matrix,
  architecture,bringup-roadmap}.md`, `research/upstream-openbsd.md`.

All Linux line references below are to the fetched master files.

> **Verdict up front.** MSM8998 uses the legacy **RPM-over-GLINK**
> (`qcom,glink-rpm` → `qcom,glink-smd-rpm`), **not** RPMh/cmd-db/AOP
> (SDM845+) and **not** AOSS-QMP. OpenBSD has *no* GLINK, *no* rpmsg,
> *no* SMD-RPM client, *no* APCS mailbox provider, and *no* rpmcc /
> rpmpd / RPM-regulator drivers — but the generic FDT frameworks they
> need (`ofw_clock`, `ofw_power`, `ofw_regulator`, mailbox in
> `ofw_misc`) all exist. The transport itself is small and fixed
> (one channel, `rpm_requests`, intentless); the bulk of the work is
> provider tables and DT-shape friction, not protocol complexity.
> A dummy-provider shortcut (firmware votes left in place, exactly
> like GCC v0 in `kernel/qcgcc8998.c`) is plausible for first boot
> and must be tested before building the full vote stack — see §8.

## 1. What OpenBSD lacks entirely

| Layer | Linux | OpenBSD today | Gap |
|---|---|---|---|
| APCS mailbox provider (`qcom,msm8998-apcs-hmss-global` @0x17911000) | `qcom-apcs-ipc-mailbox.c` | Framework only (`struct mbox_device`, `mbox_channel_idx()`, `mbox_send()` in `dev/ofw/ofw_misc.h:298-318`); no APCS driver. `qcaoss` is AOSS-QMP mailbox *client* for newer SoCs; `qcipcc` is IPCC (SDM845+), different block. | New provider driver: map 0x1000, send = write `BIT(idx)` to reg+8. ~120 LOC. S–M. |
| GLINK native transport | `qcom_glink_native.c` (1986 lines incl. tracing/chrdev/rpmsg framework) | Nothing. No rpmsg framework, no GLINK edge concept. | New transport core, but RPM edge needs only the intentless subset (§3.3): VERSION/OPEN/TX_DATA/READ_NOTIF, one channel. ~400–500 LOC subset. M–L. |
| GLINK-RPM transport (msg-ram fifos) | `qcom_glink_rpm.c` (405) | Nothing. | TOC parse + fifo ring + APCS kick + SPI168. ~200 LOC. M. |
| SMD-RPM client (`qcom,glink-smd-rpm`, channel `rpm_requests`) | `smd-rpm.c` (272) | Nothing. | Packet build/ack/timeout + child enumeration. ~150–200 LOC. S–M. |
| rpmcc clocks (`qcom,rpmcc-msm8998`) | `clk-smd-rpm.c` (1440; 8998 table = 40 entries) | Framework only (`ofw_clock`: get/set freq, enable; **no refcount, no parent/suspend semantics** — providers count themselves, cf. `qcgcc8998.c`). No Qualcomm producer. | Provider + vote logic. Subset ~250–350 LOC. M. |
| rpmpd power domains (`qcom,msm8998-rpmpd`) | `rpmpd.c` (1190; 8998 table = 10 cells) | Framework only (`ofw_power`: `pd_enable(cookie,cells,on)` — **on/off only, no performance/corner level**). | Provider possible, but corner scaling needs either a fixed default corner or an `ofw_power` extension. ~150–200 LOC (fixed-corner v1). M. |
| RPM regulators (`qcom,rpm-pm8998-regulators`, `qcom,rpm-pmi8998-regulators`) | `qcom_smd-regulator.c` (1548; PM8998 table = 43 rails + BOB) | Framework only (`ofw_regulator`: per-phandle get/set voltage, enable; **no parent-supply chaining in the provider API**; see §6 for the register-time clamp quirk). | Driver ~300–400 LOC for full table, less for subset. M–L. |
| Child enumeration (rpm-requests → rpmcc/rpmpd/regulators) | `of_platform_populate()` | Pattern exists without a framework helper: `qcspmi.c` walks `OF_child()`/`OF_peer()` + `config_found()` per PMIC child. Same pattern works here. | No new framework needed. |

Explicitly **not** needed on MSM8998 (do not port by analogy):
RPMh (`qcom,rpmh-rsc`, cmd-db, AOP), AOSS-QMP (`qcaoss` already in
OpenBSD, wrong SoC generation), IPCC (`qcipcc`), the SMEM-based SMD
transport `qcom_smd.c` (1622 lines; different edges — MSS/ADSP),
`qcom_glink_ssr.c` (subsystem-restart notification; v1 can ignore
SSR entirely), and PAS firmware loading for RPM itself (the RPM
Hexagon firmware is loaded by XBL before ABL; the upstream
`rpm: remoteproc` node is only a container for the glink-edge child,
with no `firmware-name`/`memory-region`).

## 2. DT reality: upstream shape vs stock (ABL) shape

This is the single largest integration risk, larger than the protocol.

**Upstream Linux shape** (`msm8998.dtsi:345-417,845-848,3293-3299`):

- `rpm: remoteproc` (`qcom,msm8998-rpm-proc`, `qcom,rpm-proc`)
  → `glink-edge` (`qcom,glink-rpm`, IRQ SPI168 edge-rising,
  `qcom,rpm-msg-ram = <&rpm_msg_ram>`, `mboxes = <&apcs_glb 0>`)
  → `rpm-requests` (`qcom,rpm-msm8998`, `qcom,glink-smd-rpm`,
  `qcom,glink-channels = "rpm_requests"`)
  → children `rpmcc: clock-controller` (`qcom,rpmcc-msm8998`,
  `qcom,rpmcc`, clocks=`< &xo >`) and `rpmpd: power-controller`
  (`qcom,msm8998-rpmpd`, `#power-domain-cells=<1>`, OPP table),
  plus (board-level, MTP/wahoo) `regulators-0`/`pm8998-regulators`
  (`qcom,rpm-pm8998-regulators`) and `regulators-1`/`pmi8998-regulators`
  (`qcom,rpm-pmi8998-regulators`, BOB only) under `&rpm_requests`.
- `rpm_msg_ram: sram@778000` (`qcom,rpm-msg-ram`, `0x778000/0x7000`).
- `apcs_glb: mailbox@17911000` (`qcom,msm8998-apcs-hmss-global`,
  `qcom,msm8994-apcs-kpss-global`, `0x17911000/0x1000`, `#mbox-cells=<1>`).

**Stock taimen shape** (shipped base DTB, `research/taimen-dtb.md` §6
plus C.5 decompile metadata): *none* of the upstream nodes above
exist. Instead:

- `qcom,glink-rpm-native-xprt-rpm@778000`:
  `compatible="qcom,glink-rpm-native-xprt"`, `label="rpm"`,
  `reg = <0x778000 0x7000 0x17911008 0x04>`,
  `reg-names = "msgram","irq-reg-base"`, `qcom,irq-mask = <0x01>`,
  `interrupts = <0 0xa8 1>` — i.e. msg-ram `0x778000/0x7000`, APCS
  IPC register at `0x17911000+8`, mask BIT(0), SPI168 (0xa8)
  edge-rising. **Numerically identical to upstream** — only the node
  shape/bindings differ.
- `rpm_bus: qcom,rpm-smd`: `compatible="qcom,rpm-glink"`,
  `qcom,glink-edge="rpm"`, `rpm-channel-name="rpm_requests"`, with
  vendor regulator children: `rpm-regulator-*` resources
  (`qcom,rpm-smd-regulator-resource` with `qcom,resource-name`
  4-char string, `qcom,resource-id`, `qcom,regulator-type`) each
  holding `qcom,rpm-smd-regulator` children (`regulator-name`,
  `qcom,set` 3=active+sleep / 1=active-only, min/max µV or
  voltage-level 16..384, `status`, phandles consumers reference
  directly, e.g. `<0x67>` = `pm8998_l1`).
- `qcom,glink-ssr-rpm` (`qcom,glink_ssr`, label/edge `rpm`) — SSR
  notification only; ignore in v1.
- **No rpmcc node, no rpmpd node.** Vendor consumers reference RPM
  clocks through the vendor GCC node (`qcom,gcc-8998-v2` @0x100000):
  e.g. UFS `ref_clk` and WiFi `cxo_ref_clk_pin`/`rf_clk2` all point at
  the GCC phandle (`0x3e`) with vendor-encoded 32-bit clock cells
  (large values, e.g. serial core/iface `<0x3e 0x1e1965a3 …>`,
  UFS ref `<0x3e 0xb867b147>`), **not** upstream sequential IDs
  (0..189 for GCC, `qcom,rpmcc.h` IDs for rpmcc). The stock GCC node
  has no `clocks`/`xo` property at all; it consumes CX/CX-AO rails
  (`vdd_dig-supply`, `vdd_dig_ao-supply` → `pm8998_s1_level[_ao]`
  phandles, the vendor encoding of rpmpd VDDCX).

Consequences (decision needed by lead, costed in §9):

1. **Addresses/interrupts can be read from stock DT** (xprt node
   reg[0]=msgram, reg[1]=irq-reg-base, irq-mask, SPI168). A kernel
   driver matching `qcom,glink-rpm-native-xprt` (+ upstream
   `qcom,glink-rpm` for completeness/QEMU fixtures) needs no shim
   DT surgery for RPM0.
2. **Regulator phandles in stock DT already resolve to the right
   RPM resources** if the driver registers per vendor child node
   (phandle = child node phandle). Registering upstream-shaped
   `regulators-0` children requires shim synthesis.
3. **Consumer clock phandles in stock DT never reach an rpmcc
   provider** (`clock_enable_all()` on UFS/USB nodes calls the GCC
   provider with vendor cells; cf. `qcgcc8998.c`, which already
   treats cells ≥190 as dummy no-ops). So an rpmcc *provider*
   alone changes nothing for stock-DT consumers. Bringup options:
   (a) rpmcc as an **internal vote service** called explicitly by
   future UFS/USB/WiFi glue keyed by clock *name* (`ref_clk`,
   `cxo_ref_clk_pin`), plus a provider registered for
   upstream-shaped/future DT; or (b) **shim synthesizes** the whole
   upstream tree (glink-edge, rpm-requests, rpmcc, rpmpd,
   regulators-0/1, and rewrites consumer `clocks`/`*-supply`
   phandles to upstream IDs/phandles). (b) is cleaner long-term
   and matches Linux tables verbatim, but is extensive shim FDT
   surgery on the ABL DT (each rewrite is a chance to break the
   only known-good DT). This plan recommends (a) for RPM0–RPM2,
   with (b) as a later, separately-reviewed shim item. The same
   consumer-translation problem already exists for GCC (vendor
   cells vs upstream IDs in `qcgcc8998.c`) and is tracked there;
   RPM work should not silently widen it.
4. Stock regulator tree conflates rpmpd into regulators: resource
   `rwcx` id0 appears as `rpm-regulator-smpa1` with children
   `pm8998_s1_level` / `_floor_level` / `_level_ao`
   (use-voltage-level, 16..384); `rwmx` id0 as `smpa9` (MX/S9);
   `rwsm` id0 as `ldoa4` (SSCMX L4-level); `rwsc` id0 as `ldoa27`
   (SSCCX L27-level). Plain SMPA/LDOA/VSA/BOB children are the
   upstream regulator table (§6). A vendor-tree parser must skip
   `use-voltage-level`/`use-voltage-floor-level` children (they
   are rpmpd cells, §5) and the `*-pin-ctrl`/`pin1..3` duplicates
   (same resource, pin-ctrl key; §4/§6) in v1.

## 3. Protocol essentials

### 3.1 APCS mailbox — the doorbell

- Block `0x17911000/0x1000` (`qcom,msm8998-apcs-hmss-global` →
  Linux data `msm8994_apcs_data`, **offset 8**, no aux clock;
  `qcom-apcs-ipc-mailbox.c:40-42,160`).
- Send: write `BIT(idx)` (32-bit) to `base+8`. GLINK-RPM uses
  **idx 0 → `BIT(0)` at `0x17911008`** (stock DT confirms:
  `irq-reg-base = 0x17911008`, `qcom,irq-mask=<0x01>`).
- There is **no mailbox RX** for GLINK-RPM: TX kick only
  (`mbox_send_message` + txdone, `qcom_glink_rpm.c:195-202`).
  Reception is via the GLINK-RPM IRQ (SPI168) directly.
- OpenBSD: implement as an `mbox_device` provider
  (`md_channel` from cells, `md_send` = the BIT write). GLINK kick
  is then `mbox_send(chan,NULL,0)`, mirroring `qcaoss`'s use of the
  framework. No interrupt needed in the mailbox provider.

### 3.2 Msg-ram fifos — the transport

- Window: `0x778000/0x7000` (28 KiB), from DT (`qcom,rpm-msg-ram`
  upstream; xprt `reg-names="msgram"` stock).
- TOC: last 256 bytes of the window (`msg_ram + size − 256`):
  magic **`grt0` = 0x67727430**, `count`, then entries
  `{le32 id, le32 offset, le32 size}` (`qcom_glink_rpm.c:25-46,213-286`).
  Two entries matter:
  `ap2r = 0x61703272` (AP→RPM TX fifo) and
  `r2ap = 0x72326170` (RPM→AP RX fifo) (lines 30–31).
- Each fifo descriptor at its TOC offset: `+0 tail`, `+4 head`,
  `+8 fifo bytes` (32-bit words). Linux sets `length = size`
  (TOC size, header included) and wraps head/tail at `length`
  (lines 257–271, 69–160) — RPM0 must log the actual TOC
  offsets/sizes and head/tail ranges on hardware; do not assume
  usable capacity beyond what RPM0a (§9) observes.
- Access is word-granular: RX peek copies `count/4` words
  (wrapping), RX advance writes `tail` (mod length); TX write
  copies header+data as words, pads the tail so the total is
  8-byte aligned, writes `head`, then mailbox-kicks
  (lines 138–193). Unaligned payload tail bytes are parked in a
  padding chunk (lines 177–192).
- Probe sequence (Linux, `qcom_glink_rpm.c:288-362`):
  parse TOC → request IRQ **disabled** (`IRQF_NO_AUTOEN`) →
  acquire mailbox ch0 → `writel(0, tx.head)`, `writel(0, rx.tail)`
  → `qcom_glink_native_probe(features=0, intentless=true)` (this
  sends GLINK VERSION, §3.3) → `enable_irq`. Replies arriving
  before IRQ enable simply sit in the RX fifo.
- IRQ handler is exactly `qcom_glink_native_rx()` (line 204-211).
  OpenBSD v1 may poll instead of IRQ (RPM0), then move RX draining
  to IRQ+task/thread (§3.3 deferral note).

### 3.3 GLINK native (intentless subset only)

Wire header (`qcom_glink_native.c:35-45`): 8 bytes, packed:
`le16 cmd, le16 param1, le32 param2`, then payload.
Commands (lines 200–214): `0 VERSION, 1 VERSION_ACK, 2 OPEN,
3 CLOSE, 4 OPEN_ACK, 5 INTENT, 6 RX_DONE, 7 RX_INTENT_REQ,
8 RX_INTENT_REQ_ACK, 9 TX_DATA, 11 CLOSE_ACK, 12 TX_DATA_CONT,
13 READ_NOTIF, 14 RX_DONE_W_REUSE, 15 SIGNALS`.
All received frames/consumed TX chunks advance by
`ALIGN(len,8)`.

RPM edge specialization (`qcom_glink_rpm.c:345-349`): probe passes
`features=0, intentless=true`. Therefore:

- **No intents, ever.** TX: `TX_DATA` with `param1=lcid`,
  `param2=iid=0`, followed by `{le32 chunk_size, le32 left_size}`
  and payload (native.c:1480-1548). RX_DONE is never sent
  (native.c:599-603). INTENT/RX_INTENT_REQ handling can be
  dropped (log-and-advance) in an RPM-only transport.
- **VERSION negotiation:** AP sends `VERSION(param1=1 /*v1*/,
  param2=features=0)` at probe (native.c:398-409,1928). If RPM
  sends VERSION first, AP replies `VERSION_ACK(1, features)`
  (631–647); if RPM's VERSION_ACK differs, AP re-sends VERSION
  with `features &= remote` (660–680). With features=0 both sides
  this converges immediately. Version 0 = negotiation failure.
- **Channel open:** AP (rpmsg client `smd-rpm`) creates endpoint
  `rpm_requests`: sends `OPEN(param1=lcid, param2=name_len,
  data=name[32])` (483–503 area), waits ≤5 s for OPEN_ACK **and**
  the remote OPEN_REQ echo, then sends OPEN_ACK
  (native.c:1244–1285). LCID allocation is local IDR in
  [1, 65536] for RPM (`RPM_GLINK_CID_MIN/MAX`, lines 32–33) — v1
  needs exactly one channel; allocate lcid=1, record rcid from
  OPEN_ACK/OPEN_REQ. Remote-initiated open (1287–1317) is
  symmetric; RPM0 logging must handle either order.
- **Data:** TX_DATA header above; chunking at 8 KiB when waiting
  (native.c:1522–1548 and `TX_DATA_CONT` for continuations).
  RPM payloads are <256 B (§3.4), so one chunk in practice;
  RX reassembly for intentless (`channel->buf`, fragments append
  until `left_size==0`, then deliver whole message to callback in
  IRQ context, native.c:945–1014) must still be implemented
  correctly — RPM may fragment arbitrarily.
- **Flow control:** if TX fifo lacks space, wait ≤10 s for
  `tx_avail ≥ tlen`; AP sends `READ_NOTIF(param1=param2=0)` once
  (native.c:329–396). Receiving READ_NOTIF just re-kicks the
  mailbox (1016–1022).
- **Deferral:** control commands (VERSION/OPEN/…) are copied to a
  deferred queue processed by a workqueue because handlers may
  TX (ACKs) (native.c:56–61,1170–1242,1760+). OpenBSD equivalent:
  IRQ only records "fifo non-empty"; a task/thread drains and
  replies. Do **not** TX from hard IRQ except the READ_NOTIF
  re-kick path; keep the RPM0 poll loop single-threaded.
- Unknown-channel TX_DATA is dropped after advancing
  (native.c:938–943); mirror that (log once).

### 3.4 SMD-RPM packet layer

One GLINK channel (`rpm_requests`) carries request/response
packets (`smd-rpm.c:41-84,94-193`):

- Request: header `{le32 service='req\0' (0x00716572), le32 len}`
  + `{le32 msg_id++, le32 flags, le32 type, le32 id, le32 data_len}`
  + payload. `flags`: **0 = ACTIVE_STATE, 1 = SLEEP_STATE**
  (`smd-rpm.h`: `QCOM_SMD_RPM_ACTIVE_STATE/SLEEP_STATE`).
  Total packet **must be < 256 bytes** (smd-rpm.c:110-112).
- Payload is one or more `{le32 key, le32 nbytes(=4), le32 value}`
  triples (`struct clk_smd_rpm_req`/`rpmpd_req`/`rpm_regulator_req`
  in smd-rpm.h and each client — same 12-byte shape everywhere).
  Clients batch: clocks/rpmpd send 1 triple per write; regulators
  send up to 3 (swen+uv+ma) in one packet.
- Response: same `service` header; body is stacked
  `{le32 msg_type, le32 length, …}` messages, 4-byte aligned
  strides: `msg#` (0x2367736d) = OK ack for msg_id;
  `err\0` (0x00727265) + text: `"resource does not exist"` →
  ENXIO, anything else → EINVAL (smd-rpm.c:169–192).
- Serialization: single mutex + completion, **one outstanding
  request**, timeout **5 s** (`RPM_REQUEST_TIMEOUT`, line 17).
  Note the callback completes the waiter on *any* well-formed
  response — msg_id is not matched. OpenBSD must preserve
  single-outstanding semantics (a `tsleep`/condvar with the same
  timeout) or ack attribution breaks.
- Keys (LE32 constants; ASCII shown as stored bytes):
  `RATE 0x007a484b` (value = rate in **kHz**, `DIV_ROUND_UP`),
  `ENABLE/swen 0x6e657773` (value 0/1),
  `STATE 0x54415453` (QDSS-type clocks only; not in 8998 table),
  `SOFTWARE_ENABLE` = swen (XO buffers),
  `PIN_CTRL…ENABLE 0x62636370` (`pccb`, pin variants),
  regulator `uv 0x00007675` (µV), `ma 0x0000616d` (mA = µA/1000),
  rpmpd `vlvl 0x6c766c76`, `vfl 0x006c6676`, `corn 0x6e726f63`,
  `vfc 0x00636676` (corn/vfc unused by 8998 CX/MX/SSC, §5).

### 3.5 Resource type codes used on MSM8998

From `include/linux/soc/qcom/smd-rpm.h` (LE32 of lowercase ASCII):

| Type | Hex | Used by |
|---|---|---|
| `0kl` `QCOM_SMD_RPM_MISC_CLK` | 0x306b6c63 | XO (BI_TCXO id0), QDSS clk (id1), scaling-enable (id2) |
| `clkA` `QCOM_SMD_RPM_CLK_BUF_A` | 0x616b6c63 | LN_BB/RF/BB/CXO/div/diff XO buffers (ids §4) |
| `1kl` `QCOM_SMD_RPM_BUS_CLK` | 0x316b6c63 | PNOC/SNOC/CNOC/MSMNOC bus votes (8998: PCNOC id0) |
| `2kl` `QCOM_SMD_RPM_MEM_CLK` | 0x326b6c63 | BIMC/GFX3D/OCMEM (ICC kickstart only on 8998) |
| `aggr` `QCOM_SMD_RPM_AGGR_CLK` | 0x72676761 | AGGRE1/2 NOC (ICC kickstart) |
| `ce1`·`QCOM_SMD_RPM_CE_CLK` 0x6563, `ipa` 0x617069, `mmaxi` 0x69786d6d, `mcfg` 0x6766636d | various | 8998 table entries CE1/IPA/MMSSNOC-AXI/MSS-CFG — defer (§4) |
| `rwcx`/`rwmx`/`rwsc`/`rwsm` (`RPMPD_RWCX` etc.) | 0x78637772 / 0x786d7772 / 0x63737772 / 0x6d737772 | rpmpd CX/MX/SSCCX/SSCMX id0 (§5) |
| `smpa`/`ldoa`/`vsa`/`bobb` (+`smpb`/`ldob`/`ncp*` on other PMICs) | 0x61706d73 / 0x616f646c / 0x00617376 / 0x62626f62 | PM8998 SMPS/LDO/switch, PMI8998 BOB (§6) |

Stock vendor DT uses the same strings (`qcom,resource-name="rwcx"`
etc., §2) — the RPM resource namespace is identical across vendor
and upstream bindings; only the DT presentation differs.

## 4. rpmcc clocks MSM8998 needs

Linux: `clk-smd-rpm.c`. Each DT clock ID (`qcom,rpmcc.h`,
`RPM_SMD_*`) maps to a `(type, id, key, branch?, rate)` tuple via
the DEFINE macros (lines 21–157); pairs are
non-A (votes active **and** sleep) + A (active-only, sleep vote 0)
sharing one resource; `prepare` votes
`max(this, enabled-peer)` (branch: booleanized to 0/1) to ACTIVE
then SLEEP (256–334); `set_rate` only affects enabled clocks
(336–371); recalc returns the cached rate — RPM rounds internally
(373–384). Probe (1334–1416) for 8998
(`scaling_before_handover=false`): **handoff every table clock**
(active+sleep write of `INT_MAX` for rate clocks, `1` for branch
clocks; 190–211), then handoff ICC clocks, then
**scaling-enable** (`MISC_CLK id2 swen=1` active+sleep; 386–413),
then register providers. Handoff exists so firmware-enabled clocks
survive AP takeover at max vote regardless of later enable state.

**8998 table** (`msm8998_clks[]`, lines 990–1031, 40 entries;
DT IDs from `qcom,rpmcc.h`). Taimen-relevant subset highlighted:

| DT ID (name) | Resource | Key | Rate | Taimen consumer |
|---|---|---|---|---|
| 0 `RPM_SMD_XO_CLK_SRC` (+1 `_A`) | `0kl` id0 (BI_TCXO branch) | swen | 19.2 MHz | **GCC `xo` input** (upstream `msm8998.dtsi:827`; stock `xo_board` fixed-clock equivalent). Root source — AO peer is `CLK_IS_CRITICAL` ("disabling could gate the root clock source of the entire system", line 429). |
| 80 `RPM_SMD_LN_BB_CLK1` (+81 `_A`; pin 96/97) | `clkA` id1 (XO buffer) | swen (pin: pccb) | 19.2 MHz | **UFS `ref_clk`** (ufshc + ufsphy `ref`, `msm8998.dtsi:1036,1058-1061`) |
| 24 `RPM_SMD_RF_CLK2_PIN` (+23) | `clkA` id5 (XO buffer) | pccb | 19.2 MHz | **WCN3990 `cxo_ref_clk_pin`** (`msm8998.dtsi:3379-3380`; stock icnss/BT `rf_clk2` same vendor cell) |
| 2 `RPM_SMD_PCNOC_CLK` (+3) | `1kl` id0 (bus) | RATE kHz | AO 19.2 MHz min, critical | ICC kickstart only on 8998 (no direct consumer in minimal boot) |
| 8/9 `RPM_SMD_QDSS_CLK` (+A) | `0kl` id1 (branch form in 8998 table) | swen | 19.2 MHz | Coresight — defer |
| 70/71 `RPM_SMD_CE1_CLK`, 68/69 `RPM_SMD_IPA_CLK` | `ce1` id0 / `ipa` id0 | RATE | INT_MAX | Crypto/IPA — defer (dummy) |
| 46–49 `DIV_CLK1/2` (+A), 72/73 `DIV_CLK3` | `clkA` ids 11/12/13 | swen | 19.2 MHz | No taimen consumer in minimal set — defer (dummy) |
| 82–95 `LN_BB_CLK2/3` (+A, +pin 98/99, 84/85), 14–22 `RF_CLK1/2/3` non-pin (+A), 25–27 RF pin variants | `clkA` ids 2,3,4,6 | swen/pccb | 19.2 MHz | Unused on taimen (only RF_CLK2_PIN used) — defer (dummy) |

Notes:

- **UART needs no rpmcc clock directly.** BLSP UART core/iface
  clocks are GCC branches (`qcgcc8998.c` IDs 51–53/68–70, 37/54);
  their *source* ultimately derives from XO/GPLL0 inside GCC.
  What UART needs from RPM is XO staying alive (GCC input) — which
  the dummy/firmware model already assumes (`qcgcc8998.c:256-266`
  falls back to 19.2 MHz when no provider answers). RPM1 makes
  that fallback real.
- **USB needs no rpmcc clock directly** in upstream DT (GCC
  `USB30_MOCK_UTMI` 19.2 MHz assigned-rate, master 120 MHz /
  60 MHz HS on taimen — GCC/assigned-clocks, not RPM). XO aliveness
  is again the indirect dependency.
- LN_BB_CLK1 rate is fixed 19.2 MHz (XO buffer, branch semantics:
  vote value is 0/1 after booleanization, key swen; the
  "rate" field 19200000 is only the recalc value).
- OpenBSD `ofw_clock` has no peer/AO concept and no refcount:
  provider must merge A/non-A per resource itself (count enables
  per resource; vote active+simplified-sleep on 0→1, clear on
  1→0 — exactly the `qcgcc8998.c:344-356` pattern) and must
  **never vote XO off** (disable = no-op for IDs 0/1, mirroring
  `CLK_IS_CRITICAL`).

## 5. rpmpd power domains (CX/MX/SSC)

Linux: `rpmpd.c`. Request = 1 triple. Power-on sends
`swen=1` to the **active set only** (966–976); performance sends
`vlvl=<corner>` to active and sleep sets via peer aggregation
`max(this, enabled AO peer)`, AO peer contributes sleep=0
(990–1028); power-off sends `swen=0` active-only (1049–1063).
Pre-`sync_state`, every domain aggregates to
`max_state` (1009–1013) — i.e. Linux votes *maximum* until all
consumers have probed, then re-votes real corners. Corners are
RPM-internal voltage-level enums (`qcom-rpmpd.h`):
RETENTION 16, RETENTION_PLUS 32, MIN_SVS 48, LOW_SVS 64, SVS 128,
SVS_PLUS 192, NOM 256, NOM_PLUS 320, TURBO 384, TURBO_NO_CPR 416,
TURBO_HIGH 448, BINNING 512.

**MSM8998 table** (`msm8998_rpmpds[]`, rpmpd.c:798–815;
`max_state = RPM_SMD_LEVEL_BINNING` = 512):

| Cell | Name | Resource | Key | Peer |
|---|---|---|---|---|
| 0 `RPMPD_VDDCX` | cx | `rwcx` id0 | vlvl | cx_ao (1) |
| 1 `RPMPD_VDDCX_AO` | cx_ao | `rwcx` id0 | vlvl (active-only) | cx |
| 2 `RPMPD_VDDCX_VFL` | cx_vfl | `rwcx` id0 | vfl (floor) | — |
| 3 `RPMPD_VDDMX` | mx | `rwmx` id0 | vlvl | mx_ao (4) |
| 4 `RPMPD_VDDMX_AO` | mx_ao | `rwmx` id0 | vlvl (active-only) | mx |
| 5 `RPMPD_VDDMX_VFL` | mx_vfl | `rwmx` id0 | vfl | — |
| 6 `RPMPD_SSCCX` | ssc_cx | `rwsc` id0 | vlvl | — |
| 7 `RPMPD_SSCCX_VFL` | ssc_cx_vfl | `rwsc` id0 | vfl | — |
| 8 `RPMPD_SSCMX` | ssc_mx | `rwsm` id0 | vlvl | — |
| 9 `RPMPD_SSCMX_VFL` | ssc_mx_rwsm0_vfl | `rwsm` id0 | vfl | — |

OPP table in DT (`msm8998.dtsi:371-413`) exposes levels
16/32/48/64/128/192/256/320/384/512 (opp10 labeled
`RPM_SMD_LEVEL_BINNING`).

**Who consumes rpmpd on 8998?** Upstream DT consumers are
ADSP/LPASS (VDDCX), GPU/MMSS/Venus-class blocks (VDDCX/VDDMX) —
**none of UART, UFS, USB, or WCN3990/WiFi use rpmpd** for their
first-boot path (WiFi's "cx-mx" supply is PM8998 L5, a regulator,
§7; UFS/USB domains are GCC GDSCs: `UFS_GDSC`, `USB_30_GDSC`).
Stock DT encodes the same four rails as voltage-level regulator
children (CX=`s1_level`, MX=`s9_level`, SSCMX=`l4_level`,
SSCCX=`l27_level`, range 16..384, §2) consumed e.g. by GCC
`vdd_dig` — but the OpenBSD GCC v0 driver reads no supplies.
**Conclusion: rpmpd is not on the UART/UFS/USB critical path.**
RPM2 should register a dummy-or-minimal rpmpd provider (below)
and defer real corner voting to when GPU/display/ADSP consumers
exist. Load-bearing OpenBSD gap: `ofw_power` has no
performance-state API at all (`pd_enable` on/off only), so real
corner control later requires either a framework extension
(`pd_set_performance`-equivalent — upstream OpenBSD decision) or
a private exported helper consumed only by in-tree Qualcomm
drivers. Do not invent the framework extension silently in RPM2.

Danger if real votes are added naively: voting corner 0 (or
swen=0) before consumers are ready can drop CX/MX under a running
kernel. Linux's clamp-to-512-until-sync is the behavior to
mirror conceptually: **default to no write (firmware vote stands)
or to a high floor, never to 0**, until a real consumer opts in.

## 6. RPM regulators (PM8998 / PMI8998; PM8005 is separate)

Linux: `qcom_smd-regulator.c`. Per rail: writes go to the
**active set only**, batched triples in one packet:
`swen` (enable/disable), `uv` (only if enabled+updated),
`ma` (load µA/1000, only if enabled+updated) (42–82). Voltage
get returns the cached value (no hardware readback exists);
`is_enabled` is cached state. Sleep set is never voted by this
driver. Probe instantiates **only rails named in DT** (1437–1524).

**PM8998 table** (`rpm_pm8998_regulators[]`, lines 1262–1305;
43 rails) — types/ranges from the desc definitions (548–595):

| Rails | Resource | Desc | Range |
|---|---|---|---|
| s1,s2,s6,s8,s9,s10,s11,s12,s13 | `smpa` ids 1,2,6,8–13 | ftsmps | 320000 + 4 mV × 258 |
| s3,s4,s5,s7 | `smpa` ids 3,4,5,7 | hfsmps | 320000 + 8 mV × 215 |
| l1,l2,l3,l4,l5,l8,l11,l17,l26,l27 | `ldoa` ids 1,2,3,4,5,8,11,17,26,27 | nldo | 312000 + 8 mV × 127 |
| l6,l9,l10,l13,l16,l18,l19,l20,l21,l22,l23,l24,l25,l28 | `ldoa` ids 6,9,10,13,16,18–25,28 | pldo | 1664000 + 8 mV × 255 |
| l7,l12,l14,l15 | `ldoa` ids 7,12,14,15 | pldo_lv | 1256000 + 8 mV × 127 |
| lvs1,lvs2 | `vsa` ids 1,2 | switch | (pass-through, no uv) |

**PMI8998**: single rail `bob` = `bobb` id1, range
1824000 + 32 mV × 83 (board restricts 3312000–3600000 µV).
**PM8005 S1 (VDD_GFX) is NOT an RPM regulator** — no
`qcom,rpm-pm8005-regulators` exists in the SMD driver; it is an
SPMI regulator (`pm8005.dtsi` lsid1 node, `qcom_spmi-regulator.c`
upstream). RPM2 must not claim it; it belongs to the SPMI stack
(already always-on-hack in wahoo/MTP DT). Conversely
`docs/driver-matrix.md`'s "RPM PM8998/PMI-BOB, PM8005 S1" row
must be read as two different drivers.

OpenBSD framework interactions (verified in
`/tmp/opencode_a1/src/sys/dev/ofw/ofw_regulator.c`):

- `regulator_register()` **auto-clamps at registration**: if
  `rd_get_voltage()` returns below DT `regulator-min-microvolt`,
  it immediately calls `rd_set_voltage(min)` (lines 66–85).
  Therefore the RPM driver's `rd_set_voltage` must be
  **cache-only** (store µV, write hardware only together with
  enable) or registration alone will power every registered rail
  at its minimum. Cache-only also matches Linux semantics
  (uv triple only piggybacks on enabled writes).
- `regulator_set()` honors `regulator-always-on` (disable
  ignored, line 178) — usable for parent SMPS/BOB rails.
- **No parent-supply chaining**: the provider API has no
  supply/parent field (fixed/gpio regulators hand-roll
  `vin-supply` following). An LDO voted on while its parent SMPS
  is off does nothing. Parent map must be hardcoded (from
  MTP/wahoo DT `vdd_*-supply` props) or taken from
  upstream-shaped DT if shim synthesis ever provides it:
  s1–s13 ← `vph_pwr` (battery fixed regulator);
  l1/l27,l3/l11,l4/l5 ← s7; l2/l8/l17,l26 ← s3;
  l6,l7/l12/l14/l15 ← s5; l9,l10/l23/l25,l13/l19/l21,
  l16/l28,l18/l22,l20/l24 ← BOB; lvs1/lvs2 ← s4.
  Stock vendor children carry only sporadic
  `proxy-supply`/`parent-supply` props (e.g. l24→l12, l1/l2 proxy)
  — inconsistent; do not parse them as the parent mechanism.

## 7. Taimen consumer map (what must be alive, per consumer)

Cross-checked: upstream `msm8998.dtsi` + `msm8998-mtp.dts`,
downstream `msm8998-google-wahoo.dtsi`, stock base DTB + DTBO idx12
metadata (`research/taimen-dtb.md`, §2 note). Voltages are the
DT-regulated values (min=max unless noted). "GCC" = `qcgcc8998`
domain, not RPM; listed only to bound RPM scope.

| Consumer | RPM clocks | RPM power domains | RPM regulators (resource:type id, µV) | Notes |
|---|---|---|---|---|
| **Console UART** BLSP2 UART1 `serial@0xc1b0000` (DM) | XO_CLK_SRC indirectly (GCC input) | — | — | GCC BLSP2_UART1+AHB branches only. No rail. Already the qcuartdm/qcgcc8998 v0 path. |
| **BT UART** BLSP1 UART3 + WCN3990 BT (DTBO `bt_wcn3990`, `qca,wcn3990`) | RF_CLK2_PIN (`clkA` id5, pccb) for the chip | — | Stock: s3 `smpa3` 1352000, s5 `smpa5` 1904000–2040000, l7 `ldoa7` 1800000, l17 `ldoa17` 1304000, l25 `ldoa25` 3312000, BOB pin1 `bobb1` 3312000–3600000 (chip-pwd). **Wahoo downstream lists s4/l7/l17/l25 instead — conflict, stock wins; [VERIFY].** | UART3 itself: GCC BLSP1_UART3 clocks. Pin-ctrl rail variants (`*_pin_ctrl`) — defer (§9 RPM3). |
| **UFS host** `ufshc@0x1da4000` | **`RPM_SMD_LN_BB_CLK1`** (`clkA` id1, swen) as `ref_clk` | — (GCC `UFS_GDSC`) | vcc l20 `ldoa20` 2960000; vccq l26 `ldoa26` 1200000; vccq2 s4 `smpa4` 1800000 (MTP also vdd-hba=l26) | Stock ufshc node has **no** `*-supply` props and OpenBSD `ufshci_fdt.c` reads none (clock_enable_all + phy_enable only) — see §8/§9 for enable strategy. |
| **UFS PHY** `ufsphy@0x1da7000` (QMP) | LN_BB_CLK1 as `ref` (+ GCC aux/qref) | — | vdda-phy l1 `ldoa1` 880000; vdda-pll l2 `ldoa2` 1200000; vddp-ref l26 (wahoo only, always-on) | Stock PHY node has no supply props either. |
| **USB DWC3** glue+core `ssusb@0xa800000`/`dwc3` | — (GCC mock_utmi 19.2 MHz, master; taimen HS 60 MHz) | — (GCC `USB_30_GDSC`) | — directly | HOST path also needs QUSB2 PHY rails (next row). OpenBSD `qcdwusb`+`xhci_fdt` already call power_domain_enable/clock_enable_all/reset_deassert_all and xhci reads `vbus-supply`/`vdd-supply`. |
| **USB QUSB2 PHY** `qusb@c012000` | — (GCC cfg_ahb + rx1 clkref) | — | Stock/MTP: vdd l1 880000, vdda12 l2 1200000, vdda-pll/vdda18 l12 1800000, vdda-phy-dpdm/vdda33 l24 3088000. **Wahoo omits `vdd-supply` (l1) — discrepancy; stock wins for l1 [VERIFY].** | OpenBSD xhci reads only `vdd-supply` (l1) on the phy node today; vdda* props need the future QUSB2 phy driver or RPM2 hardcoded enable. |
| **USB QMP SS PHY** `ssphy@c010000` | — (GCC aux/ref/cfg/pipe) | — | l1/l2 (MTP) | Taiment downstream is HS-only (SS PHY dropped, Type-C unresolved) — defer entirely. |
| **WiFi** WCN3990 `qcom,msm_ath10k_wlan@0x18800000` + ICNSS | **RF_CLK2_PIN** (`clkA` id5, pccb) as `cxo_ref_clk_pin` | — (no rpmpd in upstream wifi node) | Stock icnss: l5 `ldoa5` 800000, l7-pin `ldoa7` 1800000, l17-pin `ldoa17` 1304000, l25-pin `ldoa25` 3312000. Wahoo wifi node: same rails without pin variants (l5/l7/l17/l25). | M6 scope (ath10k-SNOC); listed here because RF_CLK2_PIN + these four rails gate any WiFi work. |
| (later) GPU/display/ADSP | XO (inputs) | **VDDCX/VDDMX** (+AO/VFL), SSC* for SLPI | PM8005 S1 via **SPMI** (VDD_GFX); panel rails via vendor supplies | RPM3+; not first-boot. |

Parent rails that must be on for the above LDOs to conduct:
s3 (l2/l17/l26), s4 (lvs, and itself a UFS rail), s5 (l7/l12),
s7 (l1/l4/l5), BOB (l20/l24/l25). All five are candidates for
"always-on" treatment in RPM2 (parent-first enable, never
disabled), mirroring their `regulator-always-on`/`boot-on`
treatment in board DTs (wahoo marks only `vph_pwr` always-on;
MTP marks pm8005 s1 always-on as a hack — parents are enabled
implicitly by consumer votes in Linux).

## 8. Enable-only shortcut vs full vote stack

Precedent in-tree: `kernel/qcgcc8998.c` v0 provides *real* branch
enable for 8 UART/AHB clocks and **dummy no-op enable for every
other clock ID**, explicitly relying on "firmware (ABL) left
system clocks running … several GCC clocks [are] protected"
(header scope note 2). `kernel/qcuartdm.c` similarly assumes the
ABL-left UART clock (XO/div1) and never calls clock_enable.
`kernel/TAIMEN` stage-1 limits state the same assumption globally
("pins and the UARTDM clock/baud are assumed as left by ABL").

Applied to RPM, three tiers:

| Tier | Behavior | What it proves/needs |
|---|---|---|
| **T0 — dummy providers** (GCC-v0 analog) | Register rpmcc/rpmpd/regulator providers whose enable/set are cached no-ops (freq = 19.2 MHz / DT min µV). Zero SMD-RPM writes (channel may not even need to open). | Works iff firmware votes persist for the whole boot. Plausible: OpenBSD has **no `clk_ignore_unused`-equivalent disable pass** and no suspend/idle power collapse yet — the two mechanisms that force Linux to handoff-vote and re-vote. ABL/XBL votes are per-APSS-master aggregates in RPM; nothing in OpenBSD ever writes a 0 vote to retract them. pmOS's `clk_ignore_unused` pain (docs/hardware.md) is a Linux-clock-core artifact, not evidence FW votes decay. |
| **T1 — handoff/re-assert votes** | Open GLINK channel; Linux-style handoff for the needed subset only (XO=1, LN_BB1=1, RF2_PIN=1, each active+sleep; scaling-enable; regulators: parents+needed rails swen=1+uv at DT values). | Needed iff T0 fails functionally (e.g. UFS ref_clk dead, USB PHY unpowered) or if a future idle/suspend path retracts votes. Writes are idempotent re-assertions of FW state — lowest-risk real votes. |
| **T2 — full dynamic votes** | Per-client enable/disable + peer A/non-A merging + corner performance + load (ma) + sleep sets, §4–§6 semantics. | Needed for power management (idle/suspend, GPU DVFS), not for bringup. Requires `ofw_power` performance API for rpmpd corners. Defer to RPM3+. |

Risks of T0 that must be stated plainly:

1. **Unverifiable from software**: SMD-RPM has no readback. A
   dummy provider returning success while a clock/rail is
   actually off is indistinguishable from success until the
   consumer fails (UFS PHY timeout, USB link never trains).
   GCC v0 already accepts this failure mode; RPM2 regulators
   amplify it (a dummy-enabled rail that is off looks identical
   at the printf level). Mitigation: functional gates per phase
   (§9), and log loudly at provider registration that votes are
   firmware-owned.
2. **ABL vote coverage is unknown per rail.** Console UART clocks
   are proven-ish (qcuartdm bringup assumption); UFS rails are
   *likely* on (ABL boots from UFS-attached boot image via
   fastboot flows), USB PHY rails are *uncertain* (cereal-cable
   console does not prove DWC3/PHY power; fastboot mode would).
   XO is near-certainly on (it sources everything). LN_BB_CLK1
   is likely on iff UFS was active in ABL. Each is a
   one-bit hardware experiment in RPM1/RPM2, not a desk decision.
3. **Warm reboot / kexec-like re-entry**: second OpenBSD boot
   without power cycle inherits votes from the previous kernel —
   T0 still fine. Cold boot is the real test; RPM0/1 validation
   must include cold-boot (power-cycle) runs, not just warm.
4. **Never vote XO off** in any tier (root source, §4). T1/T2
   code must special-case it exactly like Linux's
   `CLK_IS_CRITICAL` peer.

Recommendation: **T0 experiment first (inside RPM1/RPM2 gates),
fall back to T1 subset votes per-resource as functional tests
dictate.** This matches the GCC v0 sequencing already accepted
in-tree and avoids 80+ handoff writes (Linux votes all 40 clocks
× 2 states + ICC) for resources taimen consumers never touch.

## 9. Phased implementation plan (no code; sizes are OpenBSD LOC estimates)

Module naming follows in-tree convention (`qc*`): proposed
`qcapcs` (mailbox), `qcglinkrpm` (transport+SMD-RPM client),
`qcrpmcc` (clocks), `qcrpmpd` (power domains),
`qcrpmregulator` (regulators). Files land in the OpenBSD tree's
`sys/dev/fdt/` (this repo's `kernel/` holds staging copies per
`qcgcc8998.c` precedent). All phases: add `files.fdt` + config
lines in `kernel/TAIMEN` style — but note `TAIMEN` is stage-1
trimmed; RPM drivers should be added only with their phase gate.

### RPM0 — read-only GLINK probe logging (no resource writes)

Goal: learn the live wire on taimen hardware with zero votes cast.

- **RPM0a TOC dump.** Match stock `qcom,glink-rpm-native-xprt`
  (and upstream `qcom,glink-rpm` node + `qcom,rpm-msg-ram` sram
  for fixtures). Map msg-ram `0x778000/0x7000` (from DT reg, not
  hardcoded — but log both). Read TOC: expect magic `grt0`,
  entries `ap2r`/`r2ap` with offsets/sizes; dump each fifo
  head/tail. **No writes at all** in 0a (not even fifo resets).
  Gate: magic/count match; offsets+sizes within window; record
  values in the Phase-C log (fifo sizes set TX chunk assumptions).
- **RPM0b VERSION negotiation (poll).** Reset `tx.head=0`,
  `rx.tail=0` (Linux probe does exactly this,
  `qcom_glink_rpm.c:342-343` — the only writes in RPM0, and they
  only occur pre-VERSION with no traffic in flight); send
  `VERSION(1,0)` + APCS BIT(0) kick via direct register write
  (0x17911008) — mailbox provider driver not yet needed; poll RX
  fifo (bounded ~5 s, draining ALIGN(8) frames): expect
  VERSION_ACK(1,0) and/or RPM-initiated VERSION→ACK reply.
  Log every cmd/param pair. Handle OPEN frames if RPM initiates.
- **RPM0c OPEN `rpm_requests`.** Send OPEN(lcid=1,
  "rpm_requests"), await OPEN_ACK + OPEN_REQ, reply OPEN_ACK.
  Log rcid. Stop here — **no SMD-RPM packet is sent in RPM0.**
- Implementation: single polled driver, no IRQ, no threads.
  TX path must still implement word-copy + 8-align pad + kick
  (§3.2) correctly or 0b fails spuriously. RX parser: header
  peek, bounds-check against fifo length, advance ALIGN(8);
  control cmds logged, VERSION answered, OPEN answered, others
  logged+dropped.
- Size: ~350–450 LOC (TOC+fifos+poll+open). Difficulty **M**.
  The protocol subset is small; risk is hardware unknowns
  (fifo geometry, who-speaks-first, any ABL-left frames in fifo
  at entry — 0a dump answers this).

### RPM1 — SMD-RPM client + rpmcc XO/LN_BB (real votes, subset)

Goal: XO and UFS ref clock owned by OpenBSD, proven functionally.

- `qcapcs` mailbox provider (~120 LOC, S): register
  `mbox_device` for `qcom,msm8998-apcs-hmss-global`
  (offset 8). GLINK kick becomes `mbox_send()`.
- `qcglinkrpm` grows the SMD-RPM client (~200 LOC on top of RPM0):
  serialized `qcom_rpm_smd_write`-equivalent (mutex-equivalent
  lock + tsleep 5 s), packet build (<256 B), ack parse
  (`msg#`/`err\0`, ENXIO on "resource does not exist"),
  msg_id counter. RX delivery moves from poll to IRQ SPI168 +
  task/thread drain (control replies may TX; data completes the
  waiter). Keep the RPM0 poll path as init fallback until IRQ
  proven — OPEN handshake in Linux happens with IRQ enabled only
  at the end; mirror: enable IRQ after channel open.
- `qcrpmcc` provider (~250–350 LOC, M): match upstream
  `qcom,rpmcc-msm8998` *if present*, else bind by hardcoded
  sibling lookup from the glink-rpm node (stock DT has no rpmcc
  node, §2 — provider registration keyed to a synthesized/internal
  node is a lead decision; the internal-vote API below is the
  bringup path). Internal API: `qc_rpmcc_vote(resource, on)`
  used by future UFS glue for `ref_clk` by name (stock DT
  consumer phandles point at GCC, §2.3 — provider registration
  alone does not reach UFS). Clock cells: support IDs
  0/1 (XO, 19.2 MHz, enable=no-op-vote-1, **disable=no-op**),
  80/81 (LN_BB_CLK1, 19.2 MHz), 24 (RF_CLK2_PIN, 19.2 MHz,
  pccb key — WiFi-gated, may ship dummy in RPM1), 96/97
  (LN_BB pin, only if a consumer appears); all other IDs
  2..130 dummy (get_freq 0, enable no-op) GCC-v0-style.
  `cd_set_frequency`: accept only 19200000 for the real IDs
  (branch clocks have no set-rate in Linux).
- Vote strategy per §8: **first** ship T0 (provider/vote API with
  writes stubbed) and run the UFS-functional gate; if UFS ref
  clock is dead, enable T1 for LN_BB_CLK1 only (swen=1
  active+sleep, then scaling-enable `0kl` id2). XO handoff
  (swen=1 both states) is cheap insurance and matches Linux —
  recommend enabling it in RPM1 regardless (it cannot gate
  anything; it only re-asserts). Do **not** implement Linux's
  full 40-clock INT_MAX handoff.
- Size: ~600–800 LOC total new (incl. qcapcs). Difficulty **M–L**
  (IRQ/thread plumbing + ack semantics are the new surface;
  tables are trivial).
- Gates: cold-boot log shows VERSION/OPEN + first acked write;
  GCC `xo` frequency resolves via provider (removing reliance on
  `qcgcc8998.c` 19.2 MHz fallback — fallback stays in code);
  UFS PHY ref clock functional when UFS glue exists (else gate
  is deferred to the UFS milestone and RPM1 ships on handshake
  evidence only — state this explicitly, do not overclaim).

### RPM2 — rpmpd (dummy/fixed) + RPM regulators for USB/UFS rails

Goal: every rail in §7's UFS/USB rows owned or proven dummy-on.

- `qcrpmpd` (~150–200 LOC, M): register one `power_domain_device`
  (`#power-domain-cells=1`, cells 0–9 per §5) or, if the lead
  prefers no writes until consumers exist, register with
  `pd_enable` = no-op (T0). If real: enable = `swen=1` (active)
  + `vlvl` re-assert at a **fixed safe corner** — recommend
  **no vlvl write in RPM2** (swen only; firmware corner stands),
  because no RPM2 consumer needs a specific corner and
  `ofw_power` cannot express one. Floor cells (2,5,7,9): no-op
  in RPM2. Document that `power_domain_enable_all()` on stock DT
  finds no `power-domains` props for GPU/display nodes (vendor
  DT uses supplies) — rpmpd consumer linkage is a shim/future-GPU
  issue, not RPM2.
- `qcrpmregulator` (~300–400 LOC, M–L): parse **stock vendor
  tree** under `qcom,rpm-glink` (children
  `rpm-regulator-{smpa,ldoa,vsa,bobb}*`): build resource
  `(type4cc, id)` from `qcom,resource-name`+`qcom,resource-id`;
  register each plain child (`regulator-name` pm8998_lN/sN,
  skipping `*-level*`, `*-pin-ctrl`, `*-pin*`, disabled plain
  children like s1/s9/l4/l27) with `regulator_register()` on the
  child node (phandle already correct for stock consumers).
  (If lead chooses shim-synthesized upstream DT instead, same
  driver keyed on `qcom,rpm-pm8998-regulators`/
  `qcom,rpm-pmi8998-regulators` children sN/lN/bob — table in §6
  is identical; only the enumeration differs. Do not build both
  parsers in RPM2.)
  Callbacks: `rd_get_voltage`=cached µV (init 0 → register-time
  clamp caches DT min, §6 — cache-only set),
  `rd_set_voltage`=cache (+write `{swen=1,uv}` iff enabled),
  `rd_enable`=write `{swen=1, uv=cached-or-min}` (+parent
  first, below), `rd_disable`=write `{swen=0}` (respect
  always-on via framework; parents never disabled in RPM2),
  load/current: no-op cache.
  `qcom,set`: 3 = normal (ignore sleep distinction — regulators
  never vote sleep, §6); 1 (AO level children) skipped with
  level children.
- **Parent-first enable** (hardcoded map §6): enabling
  l1/l2/l12/l20/l24/l26/s4 first re-asserts its parent
  (s7/s3/s5/BOB/vph) at DT voltage. `vph_pwr` is a fixed
  regulator in board DT (battery) — treat as always-on, no RPM
  write. In T0 mode parents are skipped (firmware-owned) and
  this code path sleeps until T1 is needed.
- **Consumer linkage problem**: stock UFS/UFS-PHY nodes have no
  supply props (§7) and `ufshci_fdt.c` reads none. RPM2 options
  in order of preference: (i) hardcoded boot-time enable list in
  the regulator driver for the §7 UFS/USB subset + parents
  (rails on at probe; consumers just work — honest bringup
  hack, documented as such, removed when (ii) lands);
  (ii) a future OpenBSD UFS glue/QUSB2 phy driver reading
  upstream `*-supply` props after shim DT synthesis.
  xhci's existing `vdd-supply` read (l1 via stock qusb node)
  works today once l1 is registered — but only fires if the
  phy driver's `phy_enable` path runs; qcdwusb glue itself reads
  no regulators.
- Size: ~450–600 LOC. Difficulty **L** (framework quirks +
  parent logic + consumer gap, not protocol).
- Gates: cold-boot functional: UFS enumerates (when glue lands)
  and/or USB host probes with QUSB2 powered (link/enumeration
  evidence), rails logged with resource+µV per write; T0-vs-T1
  per rail recorded (which rails needed real votes). Warm-boot
  alone does not pass RPM2.

### RPM3 — completeness (only on demand)

- Full 40-entry rpmcc table + peer A/non-A sleep semantics +
  PCNOC/ICC kickstart votes (only if interconnect work starts).
- rpmpd performance: `ofw_power` extension proposal (separate
  upstream discussion) or private corner API for GPU/display;
  floor-level (vfl) cells; sync-state clamp semantics.
- Pin-ctrl variants (`*_pin_ctrl` rails, LN_BB/RF `*_PIN`
  clocks with pccb key) for WiFi/BT accuracy.
- Regulator `ma` load votes; coupled-rail handling (none needed
  for §7 subset).
- PM8005 S1 via SPMI regulator driver (separate stack, not RPM).
- Suspend/idle vote retraction (sleep sets) — only with a
  suspend framework decision; until then never vote sleep=0 for
  XO-critical resources.
Size: open-ended (L–XL cumulative). Difficulty **L**.

### Totals

| Phase | New LOC (est.) | Difficulty | New FW surface |
|---|---|---|---|
| RPM0 | 350–450 | M | read-only (+fifo reset) |
| RPM1 | 600–800 | M–L | XO/LN_BB (+RF pin) votes |
| RPM2 | 450–600 | L | rpmpd swen (opt.), ~10 rails + 5 parents |
| RPM3 | 1000+ | L–XL | full tables/perf |
| **RPM0–2 (bringup-relevant)** | **~1400–1850** | **L overall** | subset votes only |

For scale: the equivalent Linux subset is
glink_rpm 405 + glink_native intentless path (~500 of 1986) +
smd-rpm 272 + apcs-mailbox 8998 lines (~30 of 198) + 8998 rows of
clk-smd-rpm/rpmpd/smd-regulator (~250 table lines) ≈ 1500 lines —
but Linux totals include rpmsg framework, tracing, chrdev, and
20+ other SoCs' tables, so the OpenBSD estimate is not a
discounted copy; it is the same subset natively written.
Difficulty driver is **not** LOC: it is (1) IRQ/task plumbing for
ack waits, (2) DT-shape decisions (§2), (3) framework quirks
(no clock refcount, no pd performance, regulator register-clamp,
no parent chaining), (4) cold-boot hardware validation of
firmware-vote persistence per clock/rail.

## 10. Risks and open questions

1. **DT strategy (lead decision, §2)**: vendor-tree parsing +
   internal vote API (recommended RPM0–2) vs shim-synthesized
   upstream tree. Everything else is downstream of this.
2. **Probe order**: OpenBSD autoconf follows DT order; stock
   `/soc` order places the glink xprt node late. Early consumers
   (GCC reading `xo`, future UFS) may attach before RPM providers
   register — `ofw_clock`/`ofw_regulator` calls then silently
   no-op (safe under T0, confusing under T1). `qcgcc8998.c`
   already tolerates missing XO provider. If T1 votes become
   load-bearing, consider `early 1` config placement for
   `qcapcs`/`qcglinkrpm` (precedent: `psci`, `qcmtx` in TAIMEN)
   and verify IRQ-safe early attach (no tsleep-dependent probe
   before threads/scheduler — RPM0 poll design must respect
   whatever early context is chosen; Linux does VERSION TX in
   probe with IRQ off, waits only in channel-open).
3. **Fifo reset safety**: zeroing tx.head/rx.tail at probe
   (Linux does) assumes RPM has no in-flight frames for APSS at
   handoff. RPM0a dump on cold boot validates; if head/tail are
   nonzero with pending frames, log and drain before reset
   instead (order TBD from 0a evidence).
4. **RPM SSR**: if RPM firmware restarts (never expected in
   bringup; stock DT has `qcom,glink_ssr` rpm edge), the channel
   dies silently in v1. Accept for RPM0–2; note in driver.
5. **Sleep-state votes**: Linux writes both sets for clocks/pd.
   With no suspend/idle in OpenBSD yet, voting sleep=active is
   harmless; voting sleep=0 for XO-class resources is not.
   RPM1 simplification (active+sleep both = enable value for
   non-A and A alike) must be documented as a v1 divergence.
6. **BT rail conflict** (stock s3/s5/l7/l17/l25/BOB-pin vs wahoo
   s4/l7/l17/l25, §7) and **QUSB2 `vdd` (l1) omission in wahoo**:
   stock DT is authoritative for ABL-booted OpenBSD; wahoo
   discrepancies likely reflect downstream simplification.
   [VERIFY] functionally before enabling BT/USB-SS work (M6).
7. **UFS ICE**: stock `ufsice@1db0000` (ICE clock + `vdd-hba`
   = phandle 0x73) exists; whether OpenBSD UFS needs ICE clock
   votes via GCC/rpmcc is a UFS-milestone question, not RPM0–2.
8. **Vendor GCC clock cells** (§2.3) block stock-DT consumers
   from reaching *any* upstream-ID provider (GCC and rpmcc
   alike). RPM plans must not claim "UFS ref_clk enabled via
   clock_enable_all" until either shim translation or explicit
   glue calls exist. This is the same blocker already noted for
   GCC v0 consumers beyond UART.

## Appendix A — Linux source map (fetched master)

| File | Lines | Role for 8998 |
|---|---|---|
| `drivers/rpmsg/qcom_glink_rpm.c` | 405 | TOC/fifos/APCS kick/SPI168; `intentless=true, features=0` (345–349) |
| `drivers/rpmsg/qcom_glink_native.c` | 1986 | Wire cmds (200–214), VERSION (631–680), OPEN (1244–1317), intentless TX/RX (945–1014, 1473–1558), READ_NOTIF (329–396) |
| `drivers/soc/qcom/smd-rpm.c` | 272 | Packet/ack/timeout; compatibles incl. `qcom,rpm-msm8998` (237) |
| `drivers/clk/qcom/clk-smd-rpm.c` | 1440 | Macros (21–157), vote logic (190–413), 8998 table (990–1038) |
| `drivers/pmdomain/qcom/rpmpd.c` | 1190 | Keys (36–41), 8998 table (798–815), enable/corner (966–1083), sync clamp (1145–1171) |
| `drivers/regulator/qcom_smd-regulator.c` | 1548 | Batched writes (42–82), PM8998 descs (548–595), PM8998 table (1262–1305), BOB (1368–1370) |
| `drivers/mailbox/qcom-apcs-ipc-mailbox.c` | 198 | 8998→`msm8994_apcs_data` offset 8 (40–42,160); send=BIT(idx) (63–70) |
| `include/linux/soc/qcom/smd-rpm.h` | 68 | Resource 4CCs, keys (RATE/ENABLE/STATE), req triple |
| `include/dt-bindings/clock/qcom,rpmcc.h` | — | DT IDs: XO 0/1, LN_BB_CLK1 80/81, RF_CLK2_PIN 24, PCNOC 2/3 |
| `include/dt-bindings/power/qcom-rpmpd.h` | — | Cells 0–9 (8998 = RPMPD_* aliases), levels 16–512 |
| `msm8998.dtsi` | ~3400 | rpm/glink-rpm/rpm-requests/rpmcc/rpmpd (345–417), msg-ram (845–848), APCS (3293–3299), UFS/USB/WiFi consumers |

Not used: `drivers/rpmsg/qcom_smd.c` (SMEM SMD, other edges),
`qcom_glink_ssr.c` (SSR notification), `qcom_glink_native` tracing/
chrdev/rpmsg-framework bulk (intentful engines, ADSP/MSS edges).

## Appendix B — Cheat sheet

**Addresses:** msg-ram `0x00778000/0x7000`; TOC at end−256
(`grt0`); APCS `0x17911000/0x1000`, RPM doorbell reg `+8` BIT(0);
GLINK-RPM IRQ SPI168 edge-rising.

**First votes (RPM1, if T0 insufficient):**
XO `0kl`:0 swen=1 (active+sleep, never 0);
LN_BB_CLK1 `clkA`:1 swen=1; scaling `0kl`:2 swen=1.

**First rails (RPM2):** parents s3/s4/s5/s7/BOB(`bobb`:1);
UFS l20 2960000 (`ldoa`:20), l26 1200000 (`ldoa`:26),
s4 1800000 (`smpa`:4), phy l1 880000 (`ldoa`:1), l2 1200000
(`ldoa`:2); USB l12 1800000 (`ldoa`:12), l24 3088000
(`ldoa`:24). WiFi/BT rails (§7) join at M6 with RF_CLK2_PIN.
