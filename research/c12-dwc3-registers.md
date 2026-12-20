# C.12 — DWC3 controller hardware essentials (minimal peripheral implementation)

Scope: implementation-ready register map for a **HS-only peripheral**
implementation on taimen's Synopsys DWC3 core (MSM8998, `snps,dwc3` @
`0xa800000`), plus the EP0 bring-up/control-transfer sequence and the
Qualcomm (`dwc3-qcom`) glue essentials for the HS-only downstream shape
(QUSB2 UTMI PHY, no SS/PIPE PHY). Companion context:
`research/c12-openbsd-usbdev.md` (no gadget framework in OpenBSD 8.0 —
this note is the hardware side such a driver would sit on),
`research/usb-host-plan.md` §2.1–2.3/§3 (GCC clocks/GDSC/QSCRATCH,
written for the host direction; registers/clocks are shared),
`research/qmp-usb3-plan.md` §1.2/§2.4 (why SS is dropped).

> **Headline correction to the task's register list:** Linux DWC3 has
> **no per-endpoint MMIO registers** (`DOEPnCTL`, `DIEPnDMAAddr`, …),
> no `GEVTNTFYIDX`, `GPCI`, `DEPXFERINFO`, `DALEPFIFO`, `DUSBNTIM` or
> `DTHR2` register. Those names do not occur in any fetched Linux DWC3
> header/source (grep §8). DWC3 configures endpoints through a
> **command window** (`DEPCMDPAR2/1/0`+`DEPCMD` per physical EP) and
> moves data through **TRBs in system memory**. §8 maps every requested
> legacy name to its real DWC3 mechanism — do not invent offsets for
> the absent names.

Sources fetched 2026-12-20 from Linux master (line numbers below are
master-as-fetched; re-verify at implementation time):

- `core.h` — <https://raw.githubusercontent.com/torvalds/linux/master/drivers/usb/dwc3/core.h>
  (1,773 lines; register offsets/bitfields, TRB/event structs)
- `gadget.c` — <https://raw.githubusercontent.com/torvalds/linux/master/drivers/usb/dwc3/gadget.c>
  (5,067 lines; the task's "gadgets.c" is this file)
- `ep0.c` — <https://raw.githubusercontent.com/torvalds/linux/master/drivers/usb/dwc3/ep0.c>
  (1,242 lines; EP0 state machine — split out of gadget.c upstream)
- `gadget.h` — <https://raw.githubusercontent.com/torvalds/linux/master/drivers/usb/dwc3/gadget.h>
  (`DEPCFG`/`DEPXFERCFG` parameter bitfields)
- `core.c` — <https://raw.githubusercontent.com/torvalds/linux/master/drivers/usb/dwc3/core.c>
  (supplement for soft-reset/PHY-setup/event-buffer programming order)
- `dwc3-qcom.c` — <https://raw.githubusercontent.com/torvalds/linux/master/drivers/usb/dwc3/dwc3-qcom.c>
  (861 lines; QSCRATCH, reset/clock sequence)

All offsets are byte offsets from the DWC3 core base (`0xa800000` on
taimen). Register facts only are reproduced; sequences are paraphrased.

## 1. Address-space partition

| Range | Block | Citation |
|---|---|---|
| `0x0000`–`0x7fff` | xHCI host registers (must stay untouched in peripheral mode) | `core.h:86-87` |
| `0xc100`–`0xc6ff` | Global registers | `core.h:88-89` |
| `0xc700`–`0xcbff` | Device registers (incl. per-EP command window) | `core.h:90-91` |
| `0xcc00`–`0xccff` | OTG registers | `core.h:92-93` |

32 physical endpoints max (`core.h:53` `DWC3_ENDPOINTS_NUM 32`); the
implemented count comes from `GHWPARAMS0` (§3).

## 2. Global register map

From `core.h:98-156`. `(n)` = port/FIFO/EP-buffer index as noted;
stride is one register (4 B) unless stated.

| Offset | Register | Use in minimal peripheral impl |
|---|---|---|
| `0xc100` | `GSBUSCFG0` | AHB burst enables; usually leave reset value (`core.h:188-200`) |
| `0xc104` | `GSBUSCFG1` | leave reset value |
| `0xc108` | `GTXTHRCFG` | TX thresholding; leave reset unless tuning (§8 `DTHR2?`) |
| `0xc10c` | `GRXTHRCFG` | RX thresholding; **clear `PKTCNTSEL` BIT(29)** at gadget start — Linux does this so `DCFG.NUMP` (not threshold pktcnt) governs ACK TP bursting (`gadget.c:3004-3010`) |
| `0xc110` | `GCTL` | core mode/reset/clock-select; §4 |
| `0xc114` | `GEVTEN` | global event enables (leave 0 for device-only minimal) |
| `0xc118` | `GSTS` | status: `CURMOD[1:0]` 0=device/1=host (`core.h:295-297`), `CSR_TIMEOUT` BIT(5) |
| `0xc11c` | `GUCTL1` | quirks; `PARKMODE_DISABLE_HS` BIT(16) used by upstream 8998 dtsi (`gadget.c` host side; `core.h:283-285`) — optional |
| `0xc120` | `GSNPSID` | ID `[31:16]`, revision `[15:0]` (`core.h:77-79`); log it — several workarounds key off revision (§10) |
| `0xc124`/`0xc128` | `GGPIO`/`GUID` | not needed |
| `0xc12c` | `GUCTL` | `REFCLKPER[31:22]` (`core.h:421-422`); leave reset |
| `0xc130`/`0xc134` | `GBUSERRADDR0/1` | bus-error DMA address capture, diagnostic only |
| `0xc140`–`0xc15c` | `GHWPARAMS0`–`7` | §3 (read-only capability decode) |
| `0xc160` | `GDBGFIFOSPACE` | FIFO-space query: write `NUM[4:0]`+`TYPE[8:5]`, read space `[31:16]` (`core.h:209-211`, `core.c:305-315`) — optional diagnostics |
| `0xc19c` | `GUCTL2` | leave reset for minimal |
| `0xc1a0`/`0xc1a4` | `VER_NUMBER`/`VER_TYPE` | version decode, diagnostic |
| `0xc200+4n` | `GUSB2PHYCFG(n)` | HS PHY config; §5 |
| `0xc240+4n` | `GUSB2I2CCTL(n)` | unused (no I2C PHY) |
| `0xc280+4n` | `GUSB2PHYACC(n)` | ULPI indirect access; unused for UTMI/QUSB2 |
| `0xc2c0+4n` | `GUSB3PIPECTL(n)` | SS/PIPE PHY config; §5 (HS-only: mostly leave, clear `SUSPHY` during init) |
| `0xc300+4n` | `GTXFIFOSIZ(n)` | TX FIFO `n` = IN-EP number ≫ 1; depth `[15:0]`, start addr `[31:16]` (`core.h:344-345`). EP0-IN FIFO 0 is sized at gadget start (`gadget.c:730-776,879-902`) |
| `0xc380+4n` | `GRXFIFOSIZ(n)` | RX FIFO depth `[15:0]` (`core.h:349`); FIFO 0 depth feeds the `NUMP` calculation (§9 step 7) |
| `0xc400+0x10n` | `GEVTNTADRLO(n)` / `+4 HI` / `+8 SIZ` / `+0xc COUNT` | event buffer `n=0` only in peripheral mode; §6 |
| `0xc600` | `GHWPARAMS8` | §3 |
| `0xc60c` | `GUCTL3` | leave reset (`SPLITDISABLE` BIT(14) is host-side) |
| `0xc630` | `GFLADJ` | frame-length adjustment; leave reset for HS-only |
| `0xc6e0` | `GHWPARAMS9` | §3 |

## 3. GHWPARAMS capability decode (`core.h:356-410`)

Read all of `GHWPARAMS0..9` (`0xc140`–`0xc15c`, `0xc600`, `0xc6e0`)
before touching anything else; Linux caches them verbatim
(`core.c:621-632`).

| Reg | Field | Meaning |
|---|---|---|
| 0 | `MODE[1:0]` | 0 gadget-only, 1 host-only, 2 DRD (`core.h:356-359`) |
| 0 | `MBUS_TYPE[5:3]`, `SBUS_TYPE[7:6]` | bus types |
| 0 | `MDWIDTH[15:8]`, `SDWIDTH[23:16]`, `AWIDTH[31:24]` | datapath widths; `MDWIDTH` (+ `GHWPARAMS6` low bits on DWC32) drives FIFO sizing (`core.h:362-364,402,1647-1655`) |
| 1 | `EN_PWROPT[25:24]` | 0 none, 1 clock gating, 2 hibernation (`core.h:367-372`); bit31 `ENDBC` |
| 3 | `SSPHY_IFC[1:0]` | 0 disabled, 1 Gen1 PIPE (2 = Gen2, DWC_usb31) (`core.h:376-379`) |
| 3 | `HSPHY_IFC[3:2]` | 0 disabled, **1 UTMI**, 2 ULPI, 3 both (`core.h:380-384`) — taimen/QUSB2 expects UTMI; this selects the `GUSB2PHYCFG` personality in §5 |
| 3 | `FSPHY_IFC[5:4]` | 0 disabled, 1 enabled (`core.h:385-387`) |
| 4 | `HIBER_SCRATCHBUFS[16:13]` | hibernate scratch count (`core.h:390`) |
| 6 | bits 14/13/12/11/10 | BC / OTG3 / ADP / HNP / SRP support (`core.h:394-398`); log only |
| 7 | `RAM1_DEPTH[15:0]`, `RAM2_DEPTH[31:16]` | internal RAM depths in MDWIDTH words (`core.h:405-406`); RAM2 depth → `NUMP` (§9) |
| 9 | bit0 `DEV_TXF_FLUSH_BYPASS`, bit1 `DEV_MST` | (`core.h:409-410`); `DEV_MST` gates the `DCFG1` MST enable (`gadget.c:3022-3028`) — skip for minimal |

## 4. GCTL (`0xc110`, `core.h:254-276`)

| Bits | Field | Values |
|---|---|---|
| `[31:19]` | `PWRDNSCALE` | leave reset |
| 16 | `U2RSTECN` | leave reset |
| `[7:6]` | `RAMCLKSEL` | 0 = bus clock, 1 = PIPE, 2 = PIPE-half. **Reset to 0 by every USB reset** — reprogram on ConnectDone if changed (`gadget.c:4330-4336`); minimal impl never changes it |
| `[13:12]` | `PRTCAPDIR` | **1 = host, 2 = device, 3 = OTG** (`core.h:264-267`). Peripheral bring-up writes 2 (`core.c:138-163` `dwc3_set_prtcap`) |
| 11 | `CORESOFTRESET` | self-clearing style: set, wait ≥50–100 ms for clock sync, clear (`core.c:220-234`). Distinct from `DCTL.CSftRst` (§7) — both exist; gadget connect uses the DCTL one (§9) |
| 10 | `SOFITPSYNC` | leave reset |
| `[5:4]` | `SCALEDOWN` | leave reset |
| 3/2/1/0 | `DISSCRAMBLE` / `U2EXIT_LFPS` / `GBLHIBERNATIONEN` / `DSBLCLKGTNG` | leave reset for HS-only (no hibernation) |

Mode-switch caution (DRD cores): clear `GUSB2PHYCFG.SUSPHY` and
`GUSB3PIPECTL.SUSPHY` while changing `PRTCAPDIR`, restore after core
init (`core.c:146-153,856-865`).

## 5. PHY configuration registers

### 5.1 GUSB2PHYCFG(n) — `0xc200+4n` (`core.h:300-314`)

| Bit(s) | Field |
|---|---|
| 31 | `PHYSOFTRST` |
| 30 | `U2_FREECLK_EXISTS` |
| 17 | `ULPIEXTVBUSDRV` |
| 9 | `XCVRDLY` |
| 8 | `ENBLSLPM` (LPM enable; clear if `dis_enblslpm` quirk / pre-init, §9) |
| 6 | `SUSPHY` (suspend PHY; **must be 0 before PHY init**, set after gadget start via the SUSPHY helper) |
| 4 | `ULPI_UTMI` (ULPI-vs-UTMI select, dual-interface cores only) |
| 3 | `PHYIF` |
| `[13:10]` | `USBTRDTIM` |

UTMI values (`core.h:311-314`): 8-bit = `PHYIF(0)`+`USBTRDTIM(9)`;
**16-bit (UTMIW, what a QUSB2 wants) = `PHYIF(1)`+`USBTRDTIM(5)`**.
Linux applies these from `GHWPARAMS3.HSPHY_IFC` + the DT `hsphy_mode`
in `core.c:714-776` (`dwc3_hs_phy_setup`); for HS-only minimal impl:
clear `SUSPHY`, set/clear `ENBLSLPM` per quirk, program UTMIW fields
if the PHY is 16-bit UTMI, write once. (OpenBSD host side already
notes a `phy_type=utmi_wide` [VERIFY] item, `research/usb-host-plan.md:34,414`.)

### 5.2 GUSB3PIPECTL(n) — `0xc2c0+4n` (`core.h:326-339`)

`PHYSOFTRST`31, `U2SSINP3OK`29, `DISRXDETINP3`28, `UX_EXIT_PX`27
(clear — "not supposed to be used in normal operation"),
`REQP1P2P3`24, `DEP1P2P3[21:19]`, `DEPOCHANGE`18, `SUSPHY`17,
`LFPSFILT`9, `RX_DETOPOLL`8, `TX_DEEPH[2:1]`; rest quirk-gated
(`core.c:667-705`). HS-only minimal: clear `SUSPHY`+`UX_EXIT_PX`
before PHY init, set `SUSPHY` together with `GUSB2PHYCFG.SUSPHY`
after gadget start (`core.c:111-136`), otherwise leave reset values.
With no SS PHY there is no PIPE clock — the QSCRATCH UTMI-as-PIPE
selection (§11) is what replaces it.

## 6. Event buffer registers and event format

### 6.1 Registers (`core.h:148-151,352-353`; programming `core.c:558-575`)

Only index 0 is used for peripheral events. Program order at
bring-up: `GEVTNADRLO(0)`/`HI(0)` ← DMA address of the event buffer,
`GEVNTSIZ(0)` ← `SIZE[15:0]` (buffer bytes; Linux allocates 4096 B,
`core.h:55`), then write back the current `GEVNTCOUNT(0)` value to
discard stale events. `GEVNTCOUNT[31]` is `EHB` (event handler busy —
re-arm bit), count field mask `0xfffc` (`core.h:75-76`: count is in
bytes, low 2 bits zero). `GEVNTSIZ[31]` `INTMASK` masks the parent
interrupt while the buffer is being drained.

IRQ drain protocol (paraphrased from `gadget.c:4730-4795` +
`4655-4705`): read `GEVNTCOUNT(0)&0xfffc`; if 0, no work. Copy that
many bytes out of the (circular) DMA buffer starting at the software
read offset (wrap at buffer length), write the same count back to
`GEVNTCOUNT(0)` to release, set `INTMASK` in `GEVNTSIZ(0)` before
copying and clear it after; optionally write `EHB` back to re-enable
(immediately, or after the interrupt-moderation interval, §7
`DEV_IMOD`). A count larger than the buffer means SW/HW desync —
Linux treats it as fatal/recovery (§10). Events are **4-byte entries**
in the buffer (one known 12-byte exception noted in `gadget.c:4674-4688`
— ignore for minimal EP0).

### 6.2 Event word format (`core.h:1461-1593`)

Top-level dispatch bit: word bit 0 (`is_devspec`). `0` ⇒ endpoint
event; `1` ⇒ device/other event, whose bits `[7:1]` select the type
(0 = device event, 3 = carkit, 4 = I2C) — `core.h:56-60`,
dispatch `gadget.c:4649-4655`.

Endpoint event (`dwc3_event_depevt`, `core.h:1493-1532`):

| Bits | Field |
|---|---|
| 0 | `one_bit` (1 marks endpoint event in the raw layout; Linux tests `!is_devspec`) |
| `[5:1]` | `endpoint_number` — physical EP index (§8 numbering) |
| `[9:6]` | `endpoint_event`: 1 XferComplete, 2 XferInProgress, 3 XferNotReady, 4 RxTxFifoEvt, 6 StreamEvt, 7 EPCmdCmplt (`core.h:1465-1471`) |
| `[15:12]` | `status` — per event type (below) |
| `[31:16]` | `parameters` — stream id / command-complete info; for EPCmdCmplt, command code at `[11:8]` of this field (`DEPEVT_PARAMETER_CMD`, `core.h:1530`) |

Status meanings: XferComplete/XferInProgress — `BUSERR` bit0,
`SHORT` bit1, `IOC` bit2, `LST`/missed-isoc bit3 (`core.h:1500-1505`).
XferNotReady — `CONTROL_DATA`=1 / `CONTROL_STATUS`=2 for EP0
(`core.h:1516-1519`); these two values drive the EP0 state machine
(§10). StreamEvt — found=1/notfound=2 (unused HS-only).

Device event (`dwc3_event_devt`, `core.h:1555-1564`): bits `[7:1]`
device_event = 0, `[11:8]` type, `[24:16]` `event_info`. Types
(`core.h:62-73`, header struct comment lists the same): 0 Disconnect,
1 USB Reset, 2 ConnectDone, 3 ULStChng, 4 WkUp, 5 HibernationReq,
6 Suspend, 7 SOF, 9 ErraticError, 10 CmdCmplt, 11 EvntOverflow.
Minimal impl must handle at least Disconnect/Reset/ConnectDone
(§10.4); `event_info` for ULStChng carries the new link state.

## 7. Device registers

| Offset | Reg | Key fields (citation) |
|---|---|---|
| `0xc700` | `DCFG` | `DEVADDR[9:3]` (7-bit addr ≪3) `core.h:435-436`; speed `[2:0]`: FS=1, **HS=0**, SS=4, SS+=5 (`core.h:438-442`); `NUMP[21:17]` (`core.h:444-446`, §9); `LPM_CAP`22, `IGNSTRMPP`23, `NUMLANES[31:30]` (usb32 only) |
| `0xc704` | `DCTL` | `RUN_STOP`31, `CSFTRST`30, `LSFTRST`29, `HIRD_THRES[28:24]`, `APPL1RES`23, `TRGTULST[20:17]` (U2=2, U3=3, SS_DIS=4, RX_DET=5, SS_INACT=6), `NYET_THRES[23:20]`, `KEEP_CONNECT`19, `L1_HIBER_EN`18, `CRS`17, `CSS`16, `INITU2ENA`12, `ACCEPTU2ENA`11, `INITU1ENA`10, `ACCEPTU1ENA`9, `ULSTCHNGREQ[8:5]` (0 none, 4 SS_DISABLED, 5 RX_DETECT, 6 SS_INACTIVE, 8 RECOVERY, 10 COMPLIANCE, 11 LOOPBACK), `TSTCTRL[4:1]` (`core.h:451-493`) |
| `0xc708` | `DEVTEN` | enables: Disconnect0, USBRst1, ConnectDone2, ULStChng3, WkUp4, HibernationReq5, U3L2L1Susp6, SOF7, ErraticErr9, CmdCmplt10, EvntOverflow11, VndrDevTstRcved12 (`core.h:496-507`; bit 8 undefined) |
| `0xc70c` | `DSTS` | `DCNRD`29 (controller not ready — poll before DCTL link-state writes), `COREIDLE`23, `DEVCTRLHLT`22 (halted), `USBLNKST[21:18]`, `RXFIFOEMPTY`17, `SOFFN[16:3]`, `CONNECTSPD[2:0]` same speed encoding as DCFG (`core.h:509-537`). (Bits 24/25 are `SSS`/`RSS` on ≥1.94a, `PWRUPREQ` pre-1.87a — revision-dependent, `core.h:512-519`) |
| `0xc710` | `DGCMDPAR` | generic-command parameter (`core.h:560-567`) |
| `0xc714` | `DGCMD` | generic commands §7.1; `CMDACT`10, `CMDIOC`8, `STATUS[15:12]` (`core.h:540-557`) |
| `0xc720` | `DALEPENA` | bit *n* = physical EP *n* active (`core.h:595`); set bits 0+1 for EP0 (§9) |
| `0xc740` | `DCFG1` | DWC_usb32 only (`DIS_MST_ENH` bit1); skip on DWC3 |
| `0xca00+4n` | `DEV_IMOD(n)` | interrupt moderation: `COUNT[31:16]`, `INTERVAL[15:0]` (`core.h:605-608`); `n=0` used, 0 = off. When used, Linux writes it then sets `EHB` in `GEVNTCOUNT(0)` (`gadget.c:4700-4703`) |
| `0xc800+0x10n` | EP command window | §7.2 |

DCTL write rule: any read-modify-write must clear `ULSTCHNGREQ[8:5]`
first or the write is interpreted as a link-state-change request
(`gadget.h:140-148` "write safe" helper; used throughout `gadget.c`).

### 7.1 DGCMD commands (`core.h:540-553`)

`SET_LMP`0x01, `SET_PERIODIC_PAR`0x02, `XMIT_FUNCTION`0x03,
`SET_SCRATCHPAD_ADDR_LO/HI`0x04/0x05 (≥1.94a), `DEV_NOTIFICATION`0x07,
`SELECTED_FIFO_FLUSH`0x09, `ALL_FIFO_FLUSH`0x0a,
`SET_ENDPOINT_NRDY`0x0c, `SET_ENDPOINT_PRIME`0x0d,
`RUN_SOC_BUS_LOOPBACK`0x10. Minimal EP0 impl needs none of these
except possibly `ALL_FIFO_FLUSH` on error recovery.

### 7.2 Endpoint command window (`core.h:168-172,570-592`)

Per physical EP *n* (16-byte stride): `DEPCMDPAR2`+0x00,
`DEPCMDPAR1`+0x04, `DEPCMDPAR0`+0x08, `DEPCMD`+0x0c — note **PAR2 is
at the lowest address, PAR0 above it**; Linux writes PAR0, PAR1,
PAR2 in that order then `DEPCMD` (`gadget.c:359-361`).

`DEPCMD` layout: command `[3:0]`, `CMDIOC` bit8, `CMDACT` bit10,
`HIPRI_FORCERM`/`CLEARPENDIN` bit11, `STATUS[15:12]` (readback),
parameter field `[22:16]` (`DEPCMD_PARAM(x)=x<<16`,
`GET_RSC_IDX` mask 0x7f) (`core.h:570-577`). Completion: set
`CMDACT`, poll until it clears, read `STATUS` (0 = ok;
1 = no resource, 2 = bus expiry — `core.h:1523-1525`); the
`UPDATETRANSFER` no-response variant is the one exception
(`gadget.c:365-395`).

| Cmd | Code | Parameter use |
|---|---|---|
| `SETEPCONFIG` | 0x01 | DEPCFG params, §7.3 |
| `SETTRANSFRESOURCE` | 0x02 | param0 = resource count (1) |
| `GETEPSTATE` | 0x03 | ≥1.94a (was `GETSEQNUMBER` pre-1.94a) (`core.h:586-589`) |
| `SETSTALL` | 0x04 | — |
| `CLEARSTALL` | 0x05 | — |
| `STARTTRANSFER` | 0x06 | param0 = TRB-ring DMA **high** 32, param1 = **low** 32 (reversed vs memory order — `ep0.c:65-82`, `gadget.c:1730-1741`); `DEPCMD.PARAM` = resource index returned by `GET_RSC_IDX` after SETTRANSFRESOURCE |
| `UPDATETRANSFER` | 0x07 | skip for minimal |
| `ENDTRANSFER` | 0x08 | `DEPCMD.PARAM` = resource index; `CMDIOC` to get EPCmdCmplt (`ep0.c:1124-1146`) |
| `DEPSTARTCFG` | 0x09 | sent to EP0; `DEPCMD.PARAM` = 0 (reset all EP resources) or 2 (reset non-control only, on SET_CONFIGURATION) (`gadget.c:543-580`) |

### 7.3 DEPCFG parameters (`gadget.h:25-52`, built in `gadget.c:586-667`)

Written via `SETEPCONFIG` (action in param0 bits `[31:30]`):

- param0: `EP_TYPE[2:1]` (control0/isoc1/bulk2/intr3, `core.h:600-603`),
  `MAX_PACKET_SIZE[13:3]`, `FIFO_NUMBER[21:17]` (IN EPs only:
  `dep_number>>1`), `BURST_SIZE[25:22]` (SS only — omit HS),
  `DATA_SEQ_NUM[31:26]`, `ACTION[31:30]`: INIT=0, RESTORE=bit30,
  MODIFY=2≪30 (≥1.94a; pre-1.94a bit31 is `IGN_SEQ_NUM`).
- param1: `INT_NUM[4:0]`, `XFER_COMPLETE_EN`8,
  `XFER_IN_PROGRESS_EN`9, `XFER_NOT_READY_EN`10, `FIFO_ERROR_EN`11,
  `STREAM_EVENT_EN`13, `BINTERVAL_M1[23:16]`, `STREAM_CAPABLE`24,
  `EP_NUMBER[29:25]` (physical EP index — see §8 numbering),
  `BULK_BASED`30, `FIFO_BASED`31.
- param2: saved state only for `ACTION_RESTORE`; 0 otherwise.

For EP0 specifically Linux sets param1 =
`XFER_COMPLETE_EN`, plus `XFER_NOT_READY_EN` because
`dep->number <= 1`, plus `EP_NUMBER` (`gadget.c:611-632`).
`DEPXFERCFG` param0 = `NUM_XFER_RES[15:0]`; Linux always requests 1
resource per EP (`gadget.c:521-537`).

## 8. Requested legacy names — audit (all absent from fetched DWC3 sources)

Grep of `core.h`/`core.c`/`gadget.c`/`gadget.h`/`ep0.c`/`dwc3-qcom.c`
(master, fetched above) finds **none** of: `DOEP*`, `DIEP*`,
`DEPXFERINFO`, `DALEPFIFO`, `DUSBNTIM`, `DTHR2`, `GEVTNTFYIDX`,
`GPCI`. (`DOEPCTL`-style names belong to the DWC2 OTG IP, a different
controller — the likely source of the confusion.) DWC3 equivalents:

| Requested name | DWC3 reality |
|---|---|
| `DOEPnCTL` / `DIEPnCTL` | No per-EP control MMIO. Use `SETEPCONFIG` DEPCMD with DEPCFG param0/param1 (§7.3) on physical EP *n*. Direction is encoded in the EP index itself (below), not a direction bit in a CTL register |
| `DOEPnINTIM` / `DIEPnINTIM` | No EP interrupt-mask/timer register. Event enables live in DEPCFG param1 (`XFER_COMPLETE_EN` etc.); device-level enables in `DEVTEN`; moderation in `DEV_IMOD(0)` (`0xca00`) |
| `DOEPnTSIZ` / `DIEPnTSIZ` | TRB `size` word (§9): length `[23:0]` at DW8–11 |
| `DOEPnDMAAddr` / `DIEPnDMAAddr` | TRB `bpl`/`bph` (DW0–7) **and** the STARTTRANSFER parameters pointing at the TRB ring (§7.2) — two different addresses, both needed |
| `DEPXFERINFO` | No such register. Completion info = XferComplete event (`status`/`parameters`) + residual length/`TRBSTS` read back from the completed TRB's `size` word (§9). `GETEPSTATE` (DEPCMD 0x03) is the nearest query |
| `DALEPFIFO?` | Doesn't exist. `DALEPENA` (`0xc720`) is real (enable bitmap). FIFO sizing is `GTXFIFOSIZ(n)`/`GRXFIFOSIZ(n)` (§2) |
| `DUSBNTIM` / `DTHR2?` | No such registers. Thresholding = `GTXTHRCFG` (`0xc108`)/`GRXTHRCFG` (`0xc10c`); DWC_usb31 adds periodic-threshold fields inside the same registers (`core.h:234-250`). Timing-ish register that does exist: `GFLADJ` (`0xc630`). Leave both at reset for minimal |
| `GEVTNTFYIDX` | Doesn't exist. Equivalent is `GEVNTCOUNT(0)` (`0xc40c`): byte count `[30:2]`, `EHB` bit31 (§6.1) |
| `GPCI` | No hit in any fetched DWC3 source; **offset unknown — do not guess**. Nearest real registers are `GHWPARAMS*` and `GGPIO` (`0xc124`). If a databook names GPCI for this silicon revision it must be sourced from the databook, not Linux |

**EP numbering/direction (the DWC3 replacement for DIEP/DOEP
distinction):** physical EP index 0..31 is a single numberingspace
where bit 0 is direction: EP0 = control OUT (always), EP1 = control
IN (always) (`core.h:594-595`); generally USB EP*n* OUT = physical
`2n`, IN = `2n+1` (e.g. USB 0x81 → physical 3, `gadget.c:626-632`
comment + mapping). DWC3-internal direction flag: `TX`(=IN)=true,
`RX`(=OUT)=false (`core.h:714-715`). `DALEPENA` bit, `DEPCFG
EP_NUMBER`, FIFO number (`number>>1` for IN) all use this physical
index.

## 9. TRB format (16 bytes, `core.h:853-897`, `gadget.h`/`gadget.c:1308-1450`)

One TRB = four little-endian 32-bit words in DMA memory:

| Word | Field | Bits |
|---|---|---|
| DW0 | `bpl` | buffer DMA address `[31:0]` |
| DW4 | `bph` | buffer DMA address `[63:32]` |
| DW8 | `size` | length `[23:0]`; `PCM1[25:24]` (isoc only); `TRBSTS[31:28]` status — **HW-written on completion**: 0 OK, 1 missed-isoc, 2 setup-pending, 4 xfer-in-progress (`core.h:853-861`). Residual = `size & 0xffffff` after completion |
| DW12 | `ctrl` | `HWO`0, `LST`1, `CHN`2, `CSP`3, `TRBCTL[9:4]`, `ISP_IMI`10, `IOC`11, `SID_SOFN[29:14]` (`core.h:864-872`) |

`TRBCTL` types (`core.h:875-882`): 1 NORMAL (bulk/intr),
2 CONTROL_SETUP, 3 CONTROL_STATUS2 (2-stage status),
4 CONTROL_STATUS3 (3-stage status), 5 CONTROL_DATA,
6 ISOCHRONOUS_FIRST, 7 ISOCHRONOUS, 8 LINK_TRB.

Rules that matter for a minimal impl:

- Fill `bpl/bph/size/ctrl` fully, **memory-barrier, then set
  `HWO` last** — HW keys validity solely off `HWO` (`gadget.c:1430-1445`
  paraphrase). EP0 SETUP/DATA/STATUS TRBs additionally set
  `ISP_IMI` always, and `IOC|LST` on the terminal TRB / `CHN` when
  chained (`ep0.c:36-63`).
- Rings: normal EPs use a 256-TRB pool with a LINK TRB at index 255
  pointing back to pool base, `HWO` set and never cleared
  (`core.h:717`, `gadget.c:1006-1015`). EP0 instead uses a dedicated
  2-TRB allocation (`gadget.c:4908-4911`) — the SETUP packet is DMA'd
  **into the first TRB's own memory**, which is why SETUP TRB buffer
  address = the TRB ring DMA address and length = 8 (`ep0.c:296-306`).
- On completion, invalidate/flush cache before reading `size`
  (`TRBSTS`, residual) and before reusing the TRB; clear `HWO` to
  mark a TRB consumed (`gadget.c:2126-2129,3591-3641`).

## 10. EP0 bring-up sequence + control-transfer flow

Order below follows Linux's gadget path (`core.c` mode set →
`gadget.c` start → `ep0.c`), paraphrased into hardware steps. HS-only
simplifications are marked; everything marked [VERIFY] needs the
taimen revision from `GSNPSID` first.

### 10.1 Controller bring-up (before any bus activity)

1. **Glue first** (§11): clocks/resets/GDSC on, QSCRATCH UTMI-as-PIPE
   dance, VBUS override, QUSB2 PHY init. DWC3 core registers are
   unreachable/garbage until the wrapper clocks run.
2. **Read capabilities**: `GHWPARAMS0..9`, `GSNPSID` (§3). Confirm
   `MODE` includes gadget and `HSPHY_IFC` = UTMI.
3. **Select peripheral mode**: RMW `GCTL`, `PRTCAPDIR`=2 (§4). For DRD
   cores, clear both `SUSPHY` bits around the switch (`core.c:150-153`).
4. **Core soft reset**: set `DCTL.CSftRst`, clear `RUN_STOP` (via the
   ULSTCHNGREQ-safe write, §7), poll `CSFTRST`→0 (≤1000 × 1 µs on
   DWC3, or 10 × 20 ms on DWC31 ≥1.90a; then ≥50 ms before PHY access
   on DWC31 ≤1.80a) (`core.c:322-380`). This is also required before
   every re-connect (§10.4).
5. **PHY register setup** (§5): `GUSB2PHYCFG(0)` — clear `SUSPHY`,
   program UTMIW `PHYIF`/`USBTRDTIM`, `ENBLSLPM` per quirk
   (`core.c:714-776`); `GUSB3PIPECTL(0)` — clear `SUSPHY`/`UX_EXIT_PX`
   (`core.c:667-705`). QUSB2 PHY chip-side init is separate (§11).
6. **Event buffer**: allocate 4096 B DMA-coherent buffer; program
   `GEVTNADRLO/HI(0)`, `GEVNTSIZ(0)=SIZE`, write back `GEVNTCOUNT(0)`
   (§6.1, `core.c:558-575`).
7. **DCFG setup**: clear `GRXTHRCFG.PKTCNTSEL`; compute `NUMP` from
   `RAM2_DEPTH × MDWIDTH / 8 − 24 − 16` bytes, ÷1024, cap 16, write
   `DCFG.NUMP[21:17]`; set `DCFG.IGNSTRMPP`; set speed `[2:0]` —
   HS = 0 for taimen HS-only (`gadget.c:2940-3028,2620-2665`).
   [VERIFY] pre-2.20a RTL metastability workaround forces SS speed
   encoding instead (`gadget.c:2628-2634`) — check `GSNPSID` rev.
   `DEVADDR` stays 0 until SET_ADDRESS (§10.3).
   Interrupt moderation: write `DEV_IMOD(0)=0` (or interval) and
   `GEVNTCOUNT(0)=EHB` (`gadget.c:2985-2992`).
8. **Reset EP resources**: `DEPSTARTCFG` (DEPCMD 0x09) on EP0 with
   param 0 (= reset *all* allocations) (`gadget.c:553-580`).
9. **Configure EP0/EPI0**: for physical EPs 0 and 1, in order
   (`gadget.c:965-1015,1180`):
   a. `SETEPCONFIG` DEPCMD 0x01, ACTION_INIT: param0 = type control
      (0≪1) | `MPS<<3` (start 512 = SS default, `gadget.c:3029-3030`);
      param1 = `XFER_COMPLETE_EN` | `XFER_NOT_READY_EN` |
      `EP_NUMBER(phys)` (§7.3).
   b. `SETTRANSFRESOURCE` DEPCMD 0x02, param0 = 1; read back the
      allocated resource index via `DEPCMD.GET_RSC_IDX` (§7.2).
   c. `DALEPENA |= BIT(0)|BIT(1)` (`0xc720`).
   (Non-control EPs additionally set `XFER_IN_PROGRESS_EN`, FIFO
   number, and a 256-TRB ring with LINK TRB — `gadget.c:965-1015`;
   out of minimal-EP0 scope but the same three commands.)
10. **Arm SETUP reception**: state = SETUP; queue one CONTROL_SETUP
    TRB on EP0-OUT (physical 0): buffer = EP0 TRB-ring DMA base,
    len = 8, `HWO|ISP_IMI|IOC|LST`; then `STARTTRANSFER` DEPCMD 0x06
    with param0=ring-addr-hi, param1=ring-addr-lo, PARAM=resource
    index (`ep0.c:65-82,289-306`). This is `dwc3_ep0_out_start`.
11. **Enable device interrupts**: `DEVTEN` = EvntOverflow |
    CmdCmplt | ErraticErr | WkUp | ConnectDone | USBRst | Disconnect
    (+ ULStChng pre-2.50a, + U3L2L1Susp ≥2.30a) (`gadget.c:2905-2925`).
    No SOF (bit7 stays clear).
12. **Run**: set `DCTL.RUN_STOP` (and re-assert DCFG speed in the same
    step — Linux programs speed inside run/stop, `gadget.c:2700-2745`),
    then poll `DSTS.DEVCTRLHLT` until it reports running (Linux:
    up to 2000 × 1–2 ms, `-ETIMEDOUT` beyond). Finally enable
    `SUSPHY` on both PHYCFG registers (`core.c:856-865`,
    `gadget.c:3068-3075`).

Wait for **ConnectDone** (device event type 2): read
`DSTS.CONNECTSPD[2:0]`, set EP0 maxpacket accordingly — HS/FS = 64,
SS = 512 — on both EP0 descriptors (`gadget.c:4309-4385`). For
taimen HS-only expect HS/64. (Also reprogram `GCTL.RAMCLKSEL` here
if non-reset — §4.)

### 10.2 Control transfer — SETUP stage

- XferComplete event on physical EP 0 while in SETUP state
  (`ep0.c:968-994`): the 8-byte setup packet is now in the EP0 TRB
  buffer (`bRequestType, bRequest, wValue, wIndex, wLength`).
- Parse: `wLength==0` ⇒ **2-stage** (no DATA; next expected event =
  STATUS XferNotReady). Else **3-stage**, and
  `ep0_expect_in = (bRequestType & 0x80) != 0` ⇒ next = DATA
  XferNotReady (`ep0.c:835-863`).
- Dispatch: type-standard → standard-request handler (SET_ADDRESS,
  SET_CONFIGURATION, GET_STATUS, features — `ep0.c:801-833`);
  class/vendor → upper layer. Any error ⇒ stall-and-restart (§10.4).

### 10.3 DATA and STATUS stages

State machine (`ep0.c:994-1242`, paraphrased):

- **DATA IN/OUT**: triggered by XferNotReady on the expected EP with
  `status==CONTROL_DATA(1)`. Queue a CONTROL_DATA TRB (type 5) on
  physical EP 1 if IN else 0, len = `min(wLength, actual)`, then
  STARTTRANSFER. Direction check: XferNotReady arriving on the
  *wrong* EP ⇒ `ENDTRANSFER` the wrongly-started transfer, then
  stall-and-restart (`ep0.c:1150-1175`). Edge cases Linux handles
  with a bounce buffer (zero-length IN when `length==0`;
  length not multiple of maxpacket on OUT; aligned+`zero` packet
  needing a trailing zero-length TRB) — `ep0.c:1006-1075`. A minimal
  impl must at least handle: empty DATA (queue len-0 TRB on the
  expected EP per above) and must not lose the `zero`-packet case.
  Completion: XferComplete on that EP; transferred =
  `requested − (TRB.size & 0xffffff)` (`ep0.c:871-927`); `TRBSTS ==
  SETUP_PENDING(2)` means a new SETUP raced in — fail the request
  and restart.
- **STATUS stage**: triggered by XferNotReady with
  `status==CONTROL_STATUS(2)`. Queue a zero-length TRB on the
  **opposite** EP (`direction = !expect_in`, `ep0.c:1111-1122`):
  type CONTROL_STATUS3(4) if 3-stage else CONTROL_STATUS2(3),
  buffer = TRB-ring base (dummy), len 0 (`ep0.c:1081-1091`).
  Delayed-status cases (SET_CONFIGURATION finishing endpoint setup,
  CLEAR_FEATURE(ENDPOINT_HALT) finishing an ENDTRANSFER): defer
  queuing STATUS until the side effect completes, then send it
  (`ep0.c:1185-1210`, `gadget.c:4433-4440`).
- **SET_ADDRESS**: write `DCFG.DEVADDR` (bits `[9:3]`, validate
  ≤127, reject in Configured state) in the standard handler —
  note Linux programs it there directly, before STATUS is queued
  (`ep0.c:607-635`). (USB 2.0 requires the address to take effect
  after the status stage; if the specific RTL samples DEVADDR
  early, deferring the write to STATUS-complete is the safe variant
  — [VERIFY] on HW, Linux master relies on the RTL here.)
- **SET_CONFIGURATION**: `DEPSTARTCFG` param **2** (reset
  non-control EP resources only, EP0 resources survive), flush TX
  FIFOs, then enable the class EPs (§10.1 step 9 pattern)
  (`ep0.c:649-680`, `gadget.c:553-580`).
- **STATUS complete**: XferComplete on the status EP ⇒ give back
  the request, state := SETUP, re-arm via §10.1 step 10
  (`ep0.c:929-965`).

### 10.4 Reset / disconnect / stall recovery

- **USB Reset event** (type 1): `DCFG.DEVADDR := 0`; `ENDTRANSFER`
  every active transfer (databook requirement, `gadget.c:4280-4288`);
  if EP0 is not in SETUP phase, ENDTRANSFER the in-flight
  DATA/STATUS EP then stall-and-restart EP0 (`gadget.c:142-158,
  4227-4307`); clear `DCTL.TSTCTRL`, clear stall on all EPs. EP0
  then re-arms for SETUP (ConnectDone follows with new speed/MPS).
- **Disconnect event** (type 0): complete/fail pending requests as
  `-ECONNRESET`/`-ESHUTDOWN`, ENDTRANSFER actives **before**
  clearing `RUN_STOP` (`gadget.c:2788-2848`).
- **Stall-and-restart** (protocol error): `SETSTALL` on EP0-OUT
  (physical 0) only — stall is always issued there; reset both EP0
  enqueue pointers, state := SETUP, re-arm SETUP TRB
  (`ep0.c:229-260,271-287`). Note the IN EP is *reset/re-enabled*
  but not stalled (`ep0.c:234-238`).
- **Reconnect** (soft connect after disconnect): core soft reset
  (§10.1 step 4) is mandatory before setting `RUN_STOP` again
  (`gadget.c:2836-2848`).

## 11. Qualcomm glue essentials (`dwc3-qcom.c`) — taimen HS-only shape

Taimen DT shape (from `research/usb-host-plan.md:33,107-130,229-251`
and `research/qmp-usb3-plan.md:48-66`): wrapper `ssusb@a800000`
(reg `0xa800000/0xf8c00`, QSCRATCH inside it at +`0xf8800`) →
core `dwc3@a800000` (reg `0xa800000/0xcd00`, IRQ SPI 131);
downstream wahoo forces **HS-peripheral**: `phys=<&qusb2phy>` only
(SS/QMP PHY dropped), `maximum-speed="high-speed"`,
`dr_mode="peripheral"`, `qcom,select-utmi-as-pipe-clk`,
assigned rates mock-utmi 19.2 MHz / core 60 MHz. Upstream
`dwc3-qcom` currently matches only `qcom,snps-dwc3`
(`dwc3-qcom.c:841-845`) — the stock `qcom,dwc-usb3-msm` wrapper
string will not match upstream glue; the boot shim must rewrite
compat/clock/reset IDs (already planned in `usb-host-plan.md` §4).

### 11.1 Probe/reset/clock sequence (`dwc3-qcom.c:626-710`, paraphrased)

1. Get reset array + **all** clocks (bulk).
2. **Assert resets, sleep 10–1000 µs, deassert.**
3. **Enable all clocks** (bulk prepare+enable).
4. Map QSCRATCH: take wrapper reg0, set end = start+`0xf8800`
   (`SDM845_QSCRATCH_BASE_OFFSET`, `dwc3-qcom.c:41-43`), map
   `0x400` bytes there. (On taimen the stock wrapper reg
   `0xa800000/0xf8c00` already covers base+0xf8800..+0xf8c00.)
5. (Wakeup/port IRQs, interconnect: skip for minimal — upstream
   does them at `dwc3-qcom.c:667-675,713-718`; no ICC consumer
   exists in-tree.)
6. If `qcom,select-utmi-as-pipe-clk` present → UTMI dance (§11.2).
7. If dr_mode = peripheral → VBUS override (§11.3).
8. Hand the truncated core resource (start..start+0xf8800, core
   size `0xcd00` inside it) to DWC3 core probe with
   `ignore_clocks_and_resets=true` (`dwc3-qcom.c:700-710`) — the
   glue owns clocks/resets; the core must not re-toggle them.

Taimen-specific providers behind steps 1–3 are **not** in
`dwc3-qcom.c` (no GDSC/clock/reset register pokes in that file —
grep: only bulk clk/reset API calls). They come from GCC via DT:
branch clocks cfg_noc 71 (`0x5018`), iface/aggre1 32 (`0x82024`),
core/master 116 (`0xf008`, RCG `0xf014`, 60 MHz HS / 120 MHz SS),
mock_utmi 117 (`0xf010`, RCG `0xf028`, 19.2 MHz), sleep 118
(`0xf00c`), phy-cfg-ahb 121 (`0x6a004`), rx1-clkref 170 (`0x88014`);
BCR resets USB30 18 (`0xf000`), QUSB2 106 (`0x12000`), phy-cfg 74
(`0x6a000`); GDSC `USB_30_GDSC` id 2 (`gdscr 0xf004`: clear
`SW_COLLAPSE` BIT(0), poll `POWER_UP` BIT(16)) — full table +
citations in `research/usb-host-plan.md:53-105`. Order note: GDSC
power-up must precede register/clock access; `qcdwusb` already
calls `power_domain_enable(); clock_enable_all();
reset_deassert_all()` (`research/usb-host-plan.md:33`).

### 11.2 QSCRATCH UTMI-as-PIPE dance (`dwc3-qcom.c:422-437`)

Needed because with no SS PHY there is no PIPE clock; the mock-UTMI
clock (19.2 MHz) is substituted as the PIPE clock. QSCRATCH base =
wrapper+`0xf8800`; `QSCRATCH_GENERAL_CFG` at +`0x08`:

1. Set `PIPE_UTMI_CLK_DIS` BIT(8); delay 100–1000 µs.
2. Set `PIPE_UTMI_CLK_SEL` BIT(0) | `PIPE3_PHYSTATUS_SW` BIT(3);
   delay 100–1000 µs.
3. Clear `PIPE_UTMI_CLK_DIS`.

All QSCRATCH writes are read-modify-write with a readback flush
(`dwc3-qcom.c:97-114`). Gate strictly on
`qcom,select-utmi-as-pipe-clk` (`dwc3-qcom.c:677-684`); with an SS
PHY present this dance must **not** run (`research/qmp-usb3-plan.md:222-223`).

### 11.3 VBUS override (peripheral connect detect, `dwc3-qcom.c:116-128,688-692`)

When enabling peripheral role (and again on run/stop transitions):

- `QSCRATCH_SS_PHY_CTRL` (+`0x30`): set `LANE0_PWR_PRESENT` BIT(24).
- `QSCRATCH_HS_PHY_CTRL` (+`0x10`): set `UTMI_OTG_VBUS_VALID` BIT(20)
  | `SW_SESSVLD_SEL` BIT(28).

This fakes VBUS-valid/session-valid to the DWC3 UTMI interface so
the core generates connect/reset events; without it a peripheral
may never enumerate on this glue. (Host-mode direction leaves these
clear — `research/usb-host-plan.md:118-122`.)

### 11.4 What HS-only peripheral still needs outside DWC3

- **QUSB2 PHY init** (UTMI): regulators (ABL-held votes until RPM
  exists), phy-cfg+ref clocks, reset pulse, 7-entry 8998 init table,
  power-down release, PLL lock poll — `research/usb-host-plan.md:132-166`.
  DWC3 `GUSB2PHYCFG` programming (§5.1) is complementary, not a
  substitute: the core-side bits tell the *controller* the PHY
  interface width; the PHY driver programs the *PHY macro*.
- **No QMP/SS PHY, no TCSR dp-phymode, no pipe clocks** (119/120/166),
  no Type-C mux driver — all deferred with SuperSpeed
  (`research/qmp-usb3-plan.md:8-16,234-255`). SS TX/RX orientation
  is precisely why HS (D+/D−, orientation-insensitive) is the only
  viable first mode here.
- **VBUS sourcing** for host direction is a non-issue in peripheral
  direction (host supplies VBUS); phone-side PD/CC role is uboot/ABL
  residue [VERIFY] — same caveat class as `usb-host-plan.md:202-216`.

## 12. Minimal-implementation checklist / traps

- [ ] GDSC + clocks + resets **before** first DWC3 register read;
      QSCRATCH dance + VBUS override **before** core probe (§11).
- [ ] `GCTL.PRTCAPDIR`=2; peripheral uses `DCTL.CSftRst` (not
      `GCTL.CORESOFTRESET`) for connect-path resets (§10.1).
- [ ] Every `DCTL` RMW clears `ULSTCHNGREQ[8:5]` first (§7).
- [ ] DEPCMD completion poll on `CMDACT`→0 + `STATUS`; remember
      STARTTRANSFER param0/param1 = hi/lo swap (§7.2).
- [ ] TRB: `HWO` set **last** after a write barrier; cache
      invalidate before reading residual/`TRBSTS`; EP0 setup TRB
      buffer = TRB ring itself, len 8 (§9).
- [ ] Event buffer: `GEVNTCOUNT` is a **byte** count, write-back
      releases, `INTMASK`/`EHB` handshake (§6.1); treat
      count > buffer as fatal desync.
- [ ] EP0 `XferNotReady` status 1/2 (DATA/STATUS) is the trigger to
      queue the next stage — XferComplete alone does not advance
      DATA/STATUS on DWC3 (`ep0.c:1150-1210`).
- [ ] EP0 MPS is speed-dependent and only known at ConnectDone:
      HS 64 / SS 512 — `DEPCFG.MAX_PACKET_SIZE` for EPs 0/1 must be
      (re)programmed if it changes (`gadget.c:4376-4385`).
- [ ] `DEPSTARTCFG` param 0 at cold start, param 2 at
      SET_CONFIGURATION (preserves EP0 resources) (§7.2).
- [ ] `DCFG.DEVADDR` write timing vs STATUS stage [VERIFY] (§10.3);
      bus/USB reset must zero it (`gadget.c:4298-4303`).
- [ ] Revision-gated quirks to check against `GSNPSID` before
      hard-coding: pre-1.90a SS-reset-event workaround, pre-2.20a
      forced-SS DCFG encoding, pre-2.50a ULStChng event enable,
      `RAMCLKSEL` reset value (§4, §10).
- [ ] Do not touch xHCI space `0x0000–0x7fff` in peripheral mode;
      do not invent offsets for the §8 absent names.

## Sources

- Linux master (fetched 2026-12-20): `drivers/usb/dwc3/core.h`,
  `gadget.c`, `ep0.c`, `gadget.h`, `core.c`, `dwc3-qcom.c`
  (URLs in header). Line citations are to those fetched copies.
- In-tree: `research/usb-host-plan.md` (§1 DWC3/GCC/QSCRATCH tables,
  §2.1–2.3, §3 HS-only downstream shape, §4 shim), `research/qmp-usb3-plan.md`
  (§1.2 downstream HS-peripheral proof, §2.3 pipe-clock, §2.4 shim
  reversal), `research/c12-openbsd-usbdev.md` (OpenBSD has no gadget
  framework — driver this note feeds), `docs/device-tree.md:38`
  (taimen downstream forces HS-peripheral).
