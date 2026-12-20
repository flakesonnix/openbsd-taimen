# WCN3990 WiFi/BT scoping — USB-Ethernet first, BT-unit later, ath10k XL

Read-only plan; only this file is produced. Scope: **why WCN3990 WiFi is
last, ath10k-SNOC port size, and the BT-only intermediate milestone**
(HCI over BLSP1 UART3 via the existing `qcuartdm` tty). No code.
Sources: OpenBSD 8.0 tree at `/tmp/opencode_a1/src` (`sys/sys/param.h`),
Linux master fetched 2026-12-20 (`msm8998.dtsi`, `msm8998-google-wahoo.dtsi`
referenced via in-repo notes, `drivers/net/wireless/ath/ath10k/*`,
`drivers/bluetooth/hci_qca.c`, linux-firmware `WHENCE`), in-repo
`kernel/qcuartdm.c`, `kernel/qc8998gcc.c`, `research/{network-plan,
usb-host-plan,rpm-glink-plan,c9-hw-data,taimen-dtb,linux-references}.md`,
`docs/{driver-matrix,bringup-roadmap,hardware}.md`. All 8.0 `file:line`
cites are against that tree unless prefixed otherwise.

> **Verdict:** OpenBSD 8.0 has **no ath10k** (grep-verified, §2) and no
> Bluetooth stack surface to attach a UART HCI driver to. WiFi is a new
> ~20k-line driver on top of three unbuilt prerequisite stacks (RPM
> rails, SMMU claim, rpmsg/QMI) — XL, M6, correctly last. Bluetooth,
> by contrast, needs **no new kernel driver**: the BT UART is the same
> UARTDM block `qcuartdm` already drives, once the GCC clock runs at a
> 3.2 Mbaud-capable rate. Raw HCI over that tty is a realistic M4/M5-era
> milestone (BT0–BT2, §4).

## 1. Why USB-Ethernet first (user strategy — endorsed)

`research/network-plan.md:3-6` scopes networking to USB-Ethernet only
and puts WCN3990 at M6 (`docs/bringup-roadmap.md:114`,
`docs/driver-matrix.md:39-40`). That ordering is forced by the
dependency graph, not preference:

| | USB-Ethernet (NET0–NET2) | WCN3990 WiFi |
|---|---|---|
| Driver | **already in 8.0 GENERIC** (`axen`/`ure`/`axe`, `research/network-plan.md:18-38`) — config lines only | **does not exist** in any OpenBSD (§2) — new driver, XL (§3) |
| Firmware | none (dongle-resident) | `firmware-5.bin` + `board-2.bin` host-loaded (§3.3), plus MSA memory + QMI handshake with MSS firmware |
| Prerequisite stacks | DWC3 host (in-tree `qcdwusb`+`xhci_fdt`) + GCC USB branches + QUSB2 PHY (`research/usb-host-plan.md` USB0–USB3, ~500 lines total) | **all of USB's prerequisites plus**: RPM-GLINK rails + RF ref clock (`research/rpm-glink-plan.md:519,525`), SMMU `anoc2` stream claim (`docs/driver-matrix.md:35`), rpmsg/GLINK edge to MSS + QMI WLFW client (§3.2) |
| Pays for | ssh/install/dev-loop from M5 (`docs/bringup-roadmap.md:104-108`) — the usable-system gate | nothing until the whole chain lands; the phone has no other NIC |

USB-Ethernet is also the *test instrument* for the WiFi prerequisites:
every hour spent getting DWC3/QUSB2 clocks and RPM rails right is
reused by WCN3990 power-up. Doing WiFi first would mean debugging a
20k-line new driver on top of three unproven stacks simultaneously.

## 2. OpenBSD 8.0 today — ath10k verified absent

Searched `/tmp/opencode_a1/src` (8.0 `sys.tar.gz`):

- **`ath10k`: zero hits** in `sys/` (grep over the whole tree). No
  driver, no man page, no firmware path.
- `athn` **is** present (`sys/dev/ic/athn.c`, 3167 lines; `athn* at pci?`
  GENERIC:428, `athn* at uhub?` GENERIC:558) but it is the AR9k-family
  **802.11a/g/n, host-driver/MAC-in-software** driver (PCIe/USB cards,
  `sys/dev/ic/athn.c:29` "802.11a/g/n chipsets"). Different chip
  generation, different firmware model (no WMI/HTT/CE, no HL target
  offload) — not reusable for WCN3990 beyond net80211 device glue.
- `qwx`/`qwz` **are** present (`sys/dev/pci/if_qwx_pci.c`, 4275 lines;
  `sys/dev/ic/qwx.c`, 27640 lines; GENERIC:433-434) but are **PCIe-only
  ath11k (802.11ax) / ath12k (802.11be)**. They prove OpenBSD can host a
  modern Qualcomm HL driver — against `net80211` with VHT support
  (`sys/net80211/ieee80211_ra_vht.c` exists) — but the bus (PCIe BAR +
  MHI) and target (ath11k HW) share no code path with SNOC/WCN3990.
- **Bluetooth: no stack surface in this tree.** No `sys/netbt/`
  directory, no `ubt`/`hci_uart` driver in `sys/dev/usb/files.usb` or
  arm64 GENERIC (grep-verified); only the `PF_BLUETOOTH` constant
  remains (`sys/sys/socket.h:288`). Consequence for §4: the BT
  milestone is **raw HCI bytes over a tty**, not a kernel BT driver —
  there is nothing in-kernel to plug HCI into.

## 3. WiFi scoping — ath10k SNOC, XL

### 3.1 Hardware/DT shape (upstream; stock differs in spelling)

Upstream `msm8998.dtsi:3373-3396`: `qcom,wcn3990-wifi` at
`0x18800000/0x800000`, interrupts SPI 413–418, 420–425 (12 lines),
`memory-region = <&wlan_msa_mem>` (`0x95700000/0x100000`, `msm8998.dtsi`
reserved-memory), clock `cxo_ref_clk_pin` ← rpmcc `RPM_SMD_RF_CLK2_PIN`,
`iommus = <&anoc2_smmu 0x1900>, <&anoc2_smmu 0x1901>`, quirks
`qcom,snoc-host-cap-8bit-quirk`, `qcom,no-msa-ready-indicator`.
Stock taimen DT presents the same block Android-style
(`qcom,msm_ath10k_wlan@0x18800000` + ICNSS rails, `research/rpm-glink-plan.md:525`;
exact stock node **[VERIFY]** from the DTB dump at implementation time —
same shim-rewrite pattern as USB, `research/usb-host-plan.md` §4).
Board-level supplies (upstream `snoc.c:48-53`, fed from RPM rails
l5/l7/l17/l25 per `research/rpm-glink-plan.md:525`): `vdd-0.8-cx-mx`,
`vdd-1.8-xo`, `vdd-1.3-rfa`, `vdd-3.3-ch0`, `vdd-3.3-ch1`; clocks
`cxo_ref_clk_pin` + `qdss` (`snoc.c:55-58`).

### 3.2 Linux driver anatomy (fetched master, line counts)

| File | Lines | Role |
|---|---|---|
| `ath10k/mac.c` | 10380 | mac80211 glue → **net80211 adaptation is the port's core cost** |
| `ath10k/wmi.c` | 9640 | WMI control plane |
| `ath10k/htt_rx.c` | 4474 | HTT RX path |
| `ath10k/core.c` | 3784 | FW download (BMI), board data |
| `ath10k/ce.c` | 1966 | CopyEngine rings (12 CEs, `snoc.c:33-45`) |
| `ath10k/snoc.c` | 1948 | SNOC bus: power, MSA+QMI, CE config |
| `ath10k/htc.c` | 1323 | HTC transport |
| `ath10k/hw.c` | 1157 | WCN3990 hw ops |
| `ath10k/qmi.c` | 1148 | QMI WLFW client to MSS |

Fetched subset alone: **~32k lines**; the full directory (incl.
`htt_tx`, `peer`, `debug`, `thermal`, …) is larger. An OpenBSD port
drops mac80211/cfg80211/debugfs surface but pays net80211 glue of
comparable size to `qwx`'s. **Estimate: XL — 15–25k new lines +
prerequisites, i.e. a multi-month single-driver effort** (compare
`qwx.c` at 27640 lines for the PCIe sibling). Phasing if ever started:

- **WIFI0** — DT rewrite + RPM rails (RF_CLK2_PIN + l5/l7/l17/l25,
  T0/T1 per `research/rpm-glink-plan.md` §8) + 1 MiB MSA region +
  SMMU `anoc2` claim (streams 0x1900/0x1901). No driver; pass =
  power-on without hang, chip-id read via CE0/BMI **[VERIFY]**.
- **WIFI1** — rpmsg/QMI transport to MSS WLFW service + `qmi.c`
  equivalent (wlan enable, FW-ready event). Depends on a GLINK-edge
  transport this repo does not yet have for the MSS edge (RPM-GLINK
  covers only the RPM edge). Pass = QMI enable acked.
- **WIFI2** — BMI firmware load into MSA (`firmware-5.bin` segments,
  `board-2.bin`), HTC/CE bring-up, WMI init. Pass = WMI service-ready.
- **WIFI3** — net80211 association (station mode, WPA2 via
  `wpa_supplicant`/`ifconfig`), scan. Pass = assoc + ping.
- **WIFI4** — data path hardening (HTT TX/RX, power save, restart).

### 3.3 Firmware

- `ath10k/WCN3990/hw1.0/firmware-5.bin`, `…/board-2.bin`
  (linux-firmware `WHENCE`; dir from `hw.h` `WCN3990_HW_1_0_FW_DIR`,
  API-min file set `firmware-5.bin` per `ATH10K_FW_API5_FILE`).
  `wlanmdsp.mbn` also ships in that dir — **[VERIFY]** whether SNOC on
  8998 needs it (it is the PIL-loaded WLAN DSP image on some SoCs;
  upstream SNOC loads segments itself after QMI enable, `snoc.c:1669`
  `fw_start_addr = msa.paddr`). Redistributable per
  `LICENSE.QualcommAtheros-ath10k`.
- OpenBSD delivery: `/etc/firmware/ath10k/WCN3990/hw1.0/` via the
  firmware(9) mechanisms `qwx` uses.

### 3.4 diag-router / µQoS — assessed, probably not gating

In-repo notes flag "need diag-router" (`docs/hardware.md:68`,
`research/linux-references.md:107`). Evidence from the fetched
driver: **core boot does not require it.** WCN3990 sets
`fw_diag_ce_download = false` (`core.c:741` in the WCN3990 hw-params
block) — firmware is *not* downloaded over the diag CE. The diag
window exists as CE7 (`snoc.c:201` "ce_diag, the Diagnostic Window",
2+2 entries) carrying FW logs; `ath10k_qmi_set_fw_log_mode`
(`snoc.c:1145`) selects log routing via QMI. diag-router is the
userspace daemon that drains modem/WLAN diag to a chardev — needed
for *log streaming*, not for association. **µQoS: no evidence found in
driver or docs [VERIFY]** — likely a downstream/vendor QoS service,
not an upstream ath10k dependency. v1 port: stub CE7 (drop pktsog
log ring), revisit only if FW asserts waiting for a diag consumer
**[VERIFY on HW at WIFI2]**.

## 4. BT-only intermediate milestone — HCI over UART3 (do this first)

Bluetooth needs none of §3: no firmware files, no QMI, no SMMU, no new
driver. The chip's BT core speaks plain HCI over BLSP1 UART3; the
work is making that UART a usable tty at 115200 → 3.2 Mbaud.

### 4.1 The UART exists in `qcuartdm`'s shape — after a shim rewrite

| | Stock ABL DT | Upstream `msm8998.dtsi:2298-2310` |
|---|---|---|
| Node | `/soc/uart@c171000`, `qcom,msm-hsuart-v14` (`research/c9-hw-data.md:164-176`) | `serial@c171000`, `qcom,msm-uartdm-v1.4` |
| Reg | `0xc171000/0x200` + BAM `0xc144000/0x25000` | `0xc171000/0x1000` |
| IRQ | downstream `interrupt-map` (3 lines: core/bam/wakeup, decode [VERIFY], `research/c9-hw-data.md:173`) | single `GIC_SPI 109` |
| Clocks | GCC hashed cells `core 0xc3298bd7`, `iface 0x8caa5b4f` | `GCC_BLSP1_UART3_APPS_CLK` (53) + `GCC_BLSP1_AHB_CLK` (37) |
| Pins | gpio45 TX, 46 RX, 47 CTS, 48 RFR, `blsp_uart3_a` (`research/c9-hw-data.md:178-187`) | same (`blsp1_uart3_on`) |

`kernel/qcuartdm.c` matches only `qcom,msm-uartdm-v1.4`/`…dm`
(attach match, `kernel/qcuartdm.c:1140-1144`) and IRQ index 0 — so the
**shim must rewrite the stock HSUART node to the upstream UARTDM shape**
(compatible, 0x1000 window, SPI 109), exactly the approved pattern for
USB (`research/usb-host-plan.md` §4). BAM/DMA is dropped: `qcuartdm`
is PIO ("PIO above is sufficient first light", `kernel/qcuartdm.c:1262`)
and the driver already anticipates this port: "Non-console UARTDM
ports (e.g. BLSP1 BT UART3) attach the same way and stay idle until
opened" (`kernel/qcuartdm.c:1263-1264`). The HS register block is the
same UARTDM core Linux's `msm_serial` drives in both modes
**[VERIFY on HW at BT0]**.

### 4.2 GCC clock — branch exists, 3.2 Mbaud rate does not (yet)

- `kernel/qc8998gcc.c` already has **real branch enable** for
  `GCC_BLSP1_UART3_APPS_CLK` (id 53, `0x1e004` BIT0,
  `kernel/qc8998gcc.c:191` branch table) and voted `GCC_BLSP1_AHB_CLK` (id 37,
  `0x52004` BIT17, `:145`), and translates the stock hashed cells
  (`0xc3298bd7`→53, `0x8caa5b4f`→37, `:210-211`). Header names it as a
  first-class consumer (`:57`).
- **Rate programming** (updated: RCG2 stage-2 has since landed in
  `qc8998gcc.c`): `set_frequency` now programs the real RCG
  (M/N/D, CFG, CMD UPDATE with bounded poll; header scope §3,
  `cmd_rcgr` table `0x1a00c/0x1c00c/0x1e00c` for BLSP1 UART1..3) and
  caches only on success. Assumptions baked in: nominal 19.2 MHz XO
  and GPLL0 = 600 MHz left running by firmware **[VERIFY on HW]**.
  The table includes 51.2 MHz (`kernel/qc8998gcc.c:242`, GPLL0
  source), and 51.2 MHz / 16 = 3.2 Mbaud exactly. **Remaining gate
  is the consumer side**: `qcuartdm` still assumes a fixed 19.2 MHz
  source (`QCUARTDM_SRC_FREQ`, `kernel/qcuartdm.c:213,703`) and
  never calls `clock_set_frequency`, so at 19.2 MHz the 3.2 Mbaud
  divisor is sub-unity in its 16× table (`:429-485`). BT2 = make
  the UART3 unit request 51.2 MHz from the provider and look the
  baud up against the programmed rate. This is the literal "once
  the GCC clock for BLSP1 UART3 exists" gate — branch + RCG now
  exist in the provider; `qcuartdm` does not yet ask.
- `qcuartdm` attach does not call `clock_enable()` yet
  (`kernel/qcuartdm.c:1172` "No clock_enable()/reset… Add both
  calls here once that driver exists") — now unblocked by
  `qc8998gcc`; add `clock_enable_all()` (pinctrl_byname already
  called in attach) for the UART3 unit. TLMM
  pinmux for gpio45–48 needs the MSM8998 TLMM driver
  (`docs/driver-matrix.md:25`) or ABL-left mux **[VERIFY]**.

### 4.3 tty-level gaps for HCI

- **CRTSCTS flow control: already programmed.** `qcuartdm_param`
  sets MR1 `CTS_CTL|RX_RDY_CTL` under `CRTSCTS`
  (`kernel/qcuartdm.c:765-775`); `TIOCM` reports CTS/RTS asserted
  (`:1090`). Note CTS *changes* are not monitored (no DELTA_CTS IRQ,
  `:768-770`) — fine for v1 (HW auto-flow), revisit if HCI_IBS is ever
  wanted.
- **3.2 Mbaud termios path: [VERIFY].** OpenBSD `sys/sys/termios.h`
  caps standard speeds at `B230400` (`termios.h:240`); Linux
  `hci_qca` switches the port to exactly 3,200,000 after a vendor
  baud-change command (`hci_qca.c:1339-1340,1403-1408`). Whether
  `TCSETS`/`cfsetospeed(3200000)` is accepted end-to-end (libc →
  tty ioctl → `qcuartdm_param` numeric `c_ospeed`) must be verified;
  if clamped, BT2 adds a driver-local extended-speed path. Either
  way `qcuartdm_param`'s lookup needs the 3.2 M entry against the
  *programmed* GCC rate, not the assumed 19.2 MHz
  (`kernel/qcuartdm.c:197-202,660-664`).
- **Power rails/clock for the chip (not the UART):** BT needs
  `vddio/vddxo/vddrf/vddch0` (`hci_qca.c:2177-2182`, WCN3990 data) and
  the chip ref clock `RF_CLK2_PIN` (rpmcc `clkA` id5,
  `research/rpm-glink-plan.md:359,519`). Stock rail list
  (s3/s5/l7/l17/l25+BOB-pin) conflicts with wahoo (s4/…):
  `research/rpm-glink-plan.md:519` — stock wins, **[VERIFY]
  functionally**. Under the RPM plan's T0 (firmware-left votes,
  §8 there) these may already be on — same one-bit HW experiment.
  `bt_en` GPIO is optional in Linux (`devm_gpiod_get_optional`,
  `hci_qca.c:2525`) **[VERIFY stock bt node: `bt_wcn3990` frag36,
  `research/taimen-dtb.md:275-276`]**. Chip power-on is a **single-byte
  pulse at 115200** decoded by an external circuit on the TX pin
  (`hci_qca.c:1411-1423`) — rails alone do not boot BT.

### 4.4 Milestone ladder (kernel delta ≈ shim + GCC RCG + qcuartdm glue)

No new driver file. Userspace drives raw HCI over `/dev/ttyXX`
(`tty` in raw mode); HCI packet = type byte + opcode/params per the
standard HCI UART transport (H:1). HCI_IBS in-band sleep
(`hci_qca.c:43-110`) is **excluded in v1** — keep the chip awake
(continuous 3.2 M link); IBS is a power optimization, not a
correctness requirement for Reset/Version queries **[VERIFY chip
does not auto-sleep mid-sequence; if it does, send vendor wake
commands from userspace per `hci_qca` IBS section]**.

| Step | Action | Pass criterion |
|---|---|---|
| BT0 | Shim UART3 rewrite (§4.1); `qcuartdm` attaches tty unit for UART3 (GCC branches 53+37 enabled, pins muxed or ABL-left); read back RCG `0x1e00c`; enable BT rails (`vdd*` + RF_CLK2_PIN, T0 first) | dmesg shows tty attach; **115200 raw mode**: power-on pulse byte sent, chip responds to `HCI_Reset` (opcode 0x0C03) with Command Complete event — or silence logged as rails/clock/pin failure discriminator |
| BT1 | At 115200: `HCI_Reset`, `Read_Local_Version_Information` (0x1001), `Read_BD_ADDR` (0x1009) | Events parse; version + BD_ADDR recorded verbatim |
| BT2 | `qcuartdm` requests 51.2 MHz via provider RCG (§4.2); vendor baud-change cmd (per `hci_qca.c:1226-1230,1348-1390`: send at old rate, switch port, expect event at new rate); port to 3.2 Mbaud; repeat BT1 queries | Identical HCI answers at 3.2 Mbaud; no framing errors over 1000-command soak |
| BT3 (stretch) | `HCI_Inquiry` / LE scan from userspace; coexist check with WiFi off | Devices seen; recorded as stretch only — needs flow-control/IBS correctness beyond v1 |

Sizes: shim rewrite ~30 lines (precedent `research/usb-host-plan.md`
§4); provider RCG2 already landed (§4.2); `qcuartdm`
clock-enable/set-frequency + baud-table/termios path ~50–80.
**Total kernel delta ≈ 100–150 lines touched, zero new drivers.
Difficulty M** — gated by TLMM pins and RPM-rail T0 experiments,
not by protocol work.

## 5. Risks / open verifies

1. HSUART-vs-UARTDM register compatibility at `0xc171000` in PIO mode
   **[VERIFY BT0]** — if the stock block needs HS-mode MR2 bits,
   `qcuartdm` grows a mode flag; upstream-DM shape is the fallback
   (the block is one UARTDM core in both DTs).
2. ABL-left state for UART3: GCC branches, pin mux (gpio45–48), BT
   rails, RCG rate — four independent bits, each a BT0 discriminator;
   log register readbacks (`0x1e004`, `0x1e00c`, pinmux regs) at probe.
3. Stock-vs-wahoo BT rail conflict (s3/s5 vs s4,
   `research/rpm-glink-plan.md:519`) **[VERIFY]** — wrong rail set =
   pulse sent into a dead chip, indistinguishable from dead UART
   without current/voltage evidence.
4. 3.2 Mbaud termios acceptance on OpenBSD (§4.3) **[VERIFY]** —
   possible libc/tty change needed; keep out of BT0/BT1.
5. WiFi: stock ICNSS node shape + `wlanmdsp.mbn` necessity + CE7/diag
   assertion behaviour (§3.3–3.4) **[VERIFY]** — all gated behind
   WIFI0–WIFI2 hardware probes; do not design past them.
6. Coexistence: BT+WiFi share RF rails/coex firmware state
   (`btcoex-param` feature, `core.c` WCN3990 params). Powering BT
   (BT0–BT2) with WiFi down must be the tested configuration;
   simultaneous bring-up is a WIFI4 concern.

## Sources

- OpenBSD 8.0 (`/tmp/opencode_a1/src`): ath10k absence (tree grep),
  `sys/dev/ic/athn.c:29`, `athn.c` 3167 lines, `sys/dev/ic/qwx.c`
  27640 lines + `sys/dev/pci/if_qwx_pci.c` 4275, arm64 GENERIC
  `athn* at pci?`:428 / `qwx* at pci?`:433 / `qwz* at pci?`:434 /
  `athn* at uhub?`:558, `sys/net80211/ieee80211_ra_vht.c`,
  `sys/sys/socket.h:288` (PF_BLUETOOTH), `sys/sys/termios.h:240`
  (B230400 cap), no `sys/netbt/`.
- Linux master (fetched 2026-12-20): `msm8998.dtsi:2298-2310`
  (blsp1_uart3 UARTDM), `:3373-3396` (wifi@18800000), reserved
  `wlan_msa_mem 0x95700000/0x100000`; `ath10k/{snoc,core,mac,wmi,htt_rx,
  ce,htc,hw,qmi}.c` (line counts §3.2; `snoc.c:48-58` rails/clocks,
  `:201` CE7 diag, `:1145` QMI log mode, `:1669` MSA fw addr;
  `core.c` WCN3990 params `fw_diag_ce_download=false`);
  `bluetooth/hci_qca.c` (2890 lines; `:43-110` IBS, `:1226-1230`
  baud-change, `:1339-1340` 3.2M, `:1411-1423` power pulse,
  `:2175-2184` WCN3990 vregs); linux-firmware WHENCE
  (`ath10k/WCN3990/hw1.0/{firmware-5.bin,board-2.bin,wlanmdsp.mbn}`).
- In-tree: `kernel/qcuartdm.c:213,429-485,703,765-775,1090,1140-1144,
  1172,1262-1264`; `kernel/qc8998gcc.c` header scope §§1–3 (branch
  enable + RCG2 programming, `cmd_rcgr` table), `:191` branch rows,
  `:242` 51.2 MHz entry, `:300-301` hashed-cell translation; `research/{network-plan.md:3-40,usb-host-plan.md §4,
  rpm-glink-plan.md:359,519,525 §8,c9-hw-data.md:164-194,
  taimen-dtb.md:275-290,linux-references.md:46,76-77,107,190}`;
  `docs/driver-matrix.md:29,35,39-40,55-59`;
  `docs/bringup-roadmap.md:100-116`; `docs/hardware.md:54,67-69`.
