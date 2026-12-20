# MSM8998 DWC3 USB device mode (taimen)

Status: **feasible; driver written, hardware-unverified.**
Architecture context: [serial-free-bringup.md](serial-free-bringup.md).
Register facts: `research/c12-dwc3-registers.md` (Linux master DWC3,
fetched 2026-12-20). Host-mode tables shared with
`research/usb-host-plan.md` §1–3 — same clocks/registers, opposite role.

> OpenBSD 8.0 is host-only: no gadget framework, no DWC3 peripheral
> driver, `dwc2` gadget code dead (`research/c12-openbsd-usbdev.md`).
> `kernel/qcdwc3dev.c` (patch `0006`, 993 lines) therefore bundles
> framework + controller + CDC ACM class in one polled HS-only v0
> driver, instead of the generic 4,000–5,500-line framework split.
> It has **not** run on hardware (no QEMU DWC3-peripheral model;
> syntax + descriptor tests only).

## Hardware map (stock ABL DT)

| Node | Address / IRQ | Compat (stock) | Role here |
|---|---|---|---|
| Wrapper `ssusb@a800000` | `0xa800000/0xf8c00`, QSCRATCH at +`0xf8800` (`0x400` window inside reg0) | `qcom,dwc-usb3-msm` only | Qualcomm glue: clocks/resets/GDSC, QSCRATCH, VBUS override |
| Core `dwc3@a800000` | `0xa800000/0xcd00`, IRQ SPI 131 | `snps,dwc3` | Synopsys DWC3; device registers `0xc100–0xcbff`, xHCI space `0x0000–0x7fff` untouched in peripheral mode |
| QUSB2 PHY `qusb@c012000` | `0xc012000/0x2a8` | `qcom,qusb2phy-v2` | **HS-only UTMI PHY** — the only PHY used |
| QMP SS PHY `ssphy@c010000` | `0xc010000/...` | `qcom,usb-ssphy-qmp-v2` | Dropped: no SS PHY → no PIPE clock, no TCSR dp-phymode |

Downstream wahoo forces exactly this shape: `phys=<&qusb2phy>` only,
`maximum-speed="high-speed"`, `dr_mode="peripheral"`,
`qcom,select-utmi-as-pipe-clk`, mock-utmi 19.2 MHz / core 60 MHz.
480 Mb/s suffices for console + SSH.

## Wrapper: `qcom,dwc-usb3-msm` → `qcdwusb` (patch 0004)

OpenBSD `simplebus` does not recurse into unmatched nodes, so stock
`qcom,dwc-usb3-msm` matches nothing and the `snps,dwc3` child is never
reached. Patch `0004-qcdwusb-compat.patch` (one hunk in upstream
`sys/dev/fdt/qcdwusb.c`) extends `qcdwusb_match()` to also accept
`qcom,dwc-usb3-msm` alongside `qcom,dwc3`. On match, `qcdwusb_attach()`
does `power_domain_enable(); clock_enable_all(); reset_deassert_all();
simplebus_attach()` — i.e. it enables wrapper power/clocks/resets
*before* descending. Patch 0004 was `git apply --check`-verified
against pristine 8.0 at generation; it is match-only and provides
**no** GCC clocks/GDSC, PHY, or QSCRATCH (those are later milestones;
until then the enable calls are no-ops on stock downstream IDs and
boot relies on ABL-left state for clocks).

Selection caveat: `qcdwc3dev` matches `snps,dwc3` directly
(`qcdwc3dev.c:630`) — the same string `xhci_fdt` claims as host.
Device vs host must be selected by config/`dr_mode` so the two never
attach together; as written the gadget match is unconditional.

## GCC clocks / resets / GDSC (researched, not yet provided)

Upstream IDs (Linux `gcc-msm8998`): cfg_noc 71 (`0x5018`), iface/aggre1
32 (`0x82024`), core/master 116 (`0xf008`, RCG `0xf014`, 60 MHz HS —
not the 120 MHz SS rate), mock_utmi 117 (`0xf010`, RCG `0xf028`,
19.2 MHz), sleep 118 (`0xf00c`), phy-cfg-ahb 121 (`0x6a004`), rx1-clkref
170 (`0x88014`). Resets (BCR, assert=set BIT0): USB3 18 (`0xf000`),
QUSB2 106 (`0x12000`), phy-cfg 74 (`0x6a000`). GDSC `USB_30_GDSC` ID 2
(`0xf004`: clear `SW_COLLAPSE` BIT0, poll `POWER_UP` BIT16) —
power-up must precede first register/clock access.

**Gap:** `kernel/qc8998gcc.c` currently implements real branches for
8 UART IDs only; all other IDs are dummy no-ops, and it registers no
resets/GDSC. USB branch/BCR/GDSC rows are planned
(`usb-host-plan.md` USB1, ~180 lines). RCG rates left by ABL are
[VERIFY] — dump at first USB boot; program RCG2 only if unusable.

## QUSB2 PHY (HS-only)

`kernel/qcqusb2phy.c` (written, v0): regulators best-effort →
`clock_enable_all` → reset pulse → `POWER_DOWN` → 7-entry 8998 init
table (`0x04←0x13, 0x18c←0x7c, 0x2c←0x80, 0x184←0x0a, TUNE1←0xa5,
TUNE2←0x09, 0xb4←0x19`, identical to stock `qcom,qusb-phy-init-seq`) →
clear `POWER_DOWN` → poll `PLL_STATUS.CORE_READY`; failure prints
`status reg = %x`. No efuse HSTX trim, no suspend/resume (v1
deferred). DWC3-side `GUSB2PHYCFG(0)` (UTMIW: `PHYIF`=1, `USBTRDTIM`=5,
clear `SUSPHY`; driver does this at `qcdwc3dev.c:685-688`) is
complementary, not a substitute for PHY-macro init. [VERIFY] 8998
layout vs `qusb2-v2` (+4 on TUNE regs) if PLL won't lock; rails
(l12/l24) are RPM-held until GLINK-RPM exists.

## QSCRATCH: UTMI-as-PIPE + VBUS override (planned glue)

With no SS PHY there is no PIPE clock; the 19.2 MHz mock-UTMI clock is
substituted. On wrapper+`0xf8800`, `QSCRATCH_GENERAL_CFG (+0x08)`,
read-modify-write with readback flush, gated on
`qcom,select-utmi-as-pipe-clk`:

1. set `PIPE_UTMI_CLK_DIS` BIT8; delay 100–1000 µs
2. set `PIPE_UTMI_CLK_SEL` BIT0 | `PIPE3_PHYSTATUS_SW` BIT3; delay
3. clear `PIPE_UTMI_CLK_DIS`

Peripheral VBUS override (fakes VBUS-valid so the core enumerates;
Linux `dwc3-qcom`): `QSCRATCH_SS_PHY_CTRL (+0x30)` set
`LANE0_PWR_PRESENT` BIT24; `QSCRATCH_HS_PHY_CTRL (+0x10)` set
`UTMI_OTG_VBUS_VALID` BIT20 | `SW_SESSVLD_SEL` BIT28. Host direction
leaves the HS bits clear. **Neither dance is in patch 0004 or
`qcdwc3dev.c` yet** — planned `qcdwusb` extension (~40 lines,
`usb-host-plan.md` §2.3). Upstream `dwc3-qcom` must not run this when
an SS PHY is present.

## VBUS / Type-C unknowns

- Peripheral direction: host supplies VBUS; the override bits above
  fake session-valid to the UTMI interface. Whether that suffices on
  this glue is [VERIFY].
- Phone-side PD/CC role is uboot/ABL residue: PMI8998 charger/pdphy
  (`qcom,qpnp-pdphy`) has no OpenBSD driver, and OpenBSD has no
  role-switch framework (`tcpci`/`fusbtc` print "device mode" for CC
  role only). v0 assumption: fixed peripheral, "always pullup when
  configured". Whether ABL leaves the port attach-detectable at
  handoff, and whether a *normal* (non-debug) cable negotiates a data
  role, is unknown.
- HS D+/D− needs no orientation mux, which is why HS is the only
  viable first mode; SS TX/RX orientation is exactly what is deferred.

## EP0 bring-up sequence (summary)

Controller (`research/c12-dwc3-registers.md` §10; driver
`dwc3dev_attach()` follows it):

1. Glue first: GDSC/clocks/resets, QSCRATCH dance + VBUS override,
   QUSB2 init — core registers are garbage until wrapper clocks run.
2. Read `GHWPARAMS0..9` + `GSNPSID` (`0xc120`); confirm gadget mode,
   UTMI `HSPHY_IFC`. Revision-gated quirks key off this.
3. RMW `GCTL (0xc110)`: `PRTCAPDIR`=2 (device); clear both `SUSPHY`
   bits around the switch on DRD cores.
4. Core soft reset via `DCTL.CSftRst` (clear `RUN_STOP`; every `DCTL`
   RMW first clears `ULSTCHNGREQ[8:5]`), bounded poll ≤1000×1 µs.
   Mandatory again before every re-connect.
5. PHYCFG: `GUSB2PHYCFG(0)` UTMIW + clear `SUSPHY`;
   `GUSB3PIPECTL(0)` clear `SUSPHY`/`UX_EXIT_PX`.
6. Event buffer 0: 4 KiB DMA buffer → `GEVTNADRLO/HI`, `GEVNTSIZ`,
   write back `GEVNTCOUNT` (byte count, `EHB` bit31; `INTMASK` during
   drain). Events are 4-byte words; device types 0=Disconnect,
   1=Reset, 2=ConnectDone must be handled.
7. `DCFG`: HS speed `[2:0]`=0, `DEVADDR`=0, `NUMP` from RAM2/FIFO
   depth, `IGNSTRMPP`; clear `GRXTHRCFG.PKTCNTSEL`.
8. `DEPSTARTCFG` (DEPCMD 0x09) on EP0, param 0 (reset all resources);
   then per physical EP 0/1: `SETEPCONFIG` (control, MPS — 512 start,
   64 once HS known at ConnectDone), `SETTRANSFRESOURCE` (param=1,
   read back resource index), `DALEPENA |= 0x3`. No per-EP MMIO
   registers exist — DEPCMD window (`0xc800+0x10n`, PAR0/PAR1/PAR2
   then CMD; poll `CMDACT`→0, check `STATUS`) + TRBs in DMA memory.
9. Arm SETUP: CONTROL_SETUP TRB on EP0-OUT, buffer = TRB ring itself,
   len 8, `HWO` set last after barrier; `STARTTRANSFER` (param0=ring
   hi, param1=ring lo — reversed). Enable `DEVTEN` (Disconnect/Reset/
   ConnectDone/WkUp/CmdCmplt/Overflow), `DCTL.RUN_STOP`, poll
   `DSTS.DEVCTRLHLT` clear, then set `SUSPHY` on both PHYCFGs.
10. On ConnectDone: fix EP0 MPS from `DSTS.CONNECTSPD` (HS → 64).

Control flow: XferComplete on EP0-OUT delivers the 8-byte SETUP;
`XferNotReady` status 1 (DATA) / 2 (STATUS) — not XferComplete —
triggers queuing the next stage (DATA TRB type 5 on the expected EP,
zero-len STATUS TRB type 3/4 on the opposite EP). `SET_ADDRESS`
writes `DCFG.DEVADDR`; `SET_CONFIGURATION` re-runs `DEPSTARTCFG`
param 2 (preserves EP0). Errors stall EP0-OUT (physical 0) and
re-arm SETUP; USB Reset zeroes `DEVADDR` and ENDTRANSFERs actives;
Disconnect ENDTRANSFERs before clearing `RUN_STOP`.

v0 simplifications in `qcdwc3dev.c`: polled events (no IRQ), physical
EPs 0/1 control + 2 bulk-OUT + 3 bulk-IN + 5 notify-IN, 512-byte
bounce buffers, bounded waits everywhere (`DWC3_POLL_MAX`).

## Feasibility verdict

**Feasible, driver written, HW-unverified.** Nothing upstream needs
to change except the one-hunk wrapper match (0004); the gadget is a
new self-contained driver. Remaining HW risks, in likely order:
ABL clock/GDSC/rail state at handoff; missing GCC USB providers and
QSCRATCH/VBUS glue (planned, not written); `GSNPSID`-gated quirks
(pre-2.20a forced-SS `DCFG` encoding, pre-2.50a ULStChng,
`RAMCLKSEL` reset value); `DEVADDR` write timing vs status stage
(Linux relies on RTL — [VERIFY]); QUSB2 layout/`utmi_wide` choice;
SMMU identity for DWC3 DMA; VBUS/Type-C attach state; polled-mode
throughput/latency. First proof is enumeration observed on taimen
with a normal cable, not any host-side test.
