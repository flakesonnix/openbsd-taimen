# C.12 Phase B — USB device-side networking feasibility (ECM vs NCM vs RNDIS)

Scope: **research only, no code.** Evaluate CDC ECM / CDC NCM / RNDIS as
the *device-side* (gadget/peripheral) class for OpenBSD on taimen's DWC3,
for the serial-free C.12 goal (`docs/phase-d-plan.md:42-48`: first hardware
boot relies only on a normal USB-C data cable, ACM gadget first, USB
networking later). Host side is Linux/NixOS. All OpenBSD cites are the
8.0 tree at `/tmp/opencode_a1/src/sys` unless prefixed `kernel/`,
`research/` or `docs/`; Linux gadget/host line counts are
`torvalds/linux` master fetched 2026-12-20 (same fetch date as the rest
of the repo's research).

## 0. Verdict

- **CDC ECM is the right Phase-B class.** It is the only candidate that is
  simultaneously (a) claimed by a stock Linux/NixOS host driver with no
  extra software to install, (b) frame-per-bulk-transfer (no aggregation
  parsing, no OID state machine), and (c) mirrored by an in-tree OpenBSD
  *host* driver (`cdce`) whose attach/ioctl/start shape can be copied in
  reverse for the `struct ifnet` glue.
- **CDC NCM: defer.** Stock-host support is equal, but the NTB/NDP framing,
  16 KiB buffers, flush timer, and NTB-parameter control requests buy
  nothing at High-Speed (HS) — the only speed this board reaches until
  the deferred QMP SuperSpeed PHY (`research/qmp-usb3-plan.md`). Revisit
  only if a measured HS-ECM throughput problem appears (none is expected
  for ssh/shell traffic) or SS ever lands.
- **RNDIS: reject for this target.** It exists to serve Windows hosts.
  Device-side it is an encapsulated OID RPC state machine over EP0 plus
  a 44-byte per-packet header — the largest *protocol* risk of the three
  for zero benefit on a Linux host.
- **Fallback honesty (load-bearing): ECM is NOT cheaper than ACM.**
  Both sit on the same missing DWC3 peripheral core, which dominates the
  work (§5, §7). The class+glue delta is a few hundred lines either way.
  Sequence therefore: **B0 DWC3 peripheral core (enumeration/EP0) → B1 ACM
  function (Phase A, visible shell, debug console) → B2 ECM function
  (reuse bulk/TRB plumbing, add `ifnet` glue) → B3 NCM/RNDIS only on a
  new measured requirement.** If schedule forces exactly one function,
  pick ECM and accept that a networking failure then leaves no console —
  that trade must be explicit, not discovered on hardware (§7).

## 1. Verified premises

### 1.1 Host support on Linux/NixOS — present as modules, **not** built-in

Verified on the `p53` NixOS host (kernel 6.18.64, 2026-12-20):

```
CONFIG_USB_NET_CDCETHER=m
CONFIG_USB_NET_CDC_NCM=m
CONFIG_USB_NET_RNDIS_HOST=m
CONFIG_USB_ACM=m
modules.builtin: 0 matches   (none of the four is =y)
```

Module files ship in the stock NixOS kernel-modules set
(`cdc_ether.ko.xz` 8048 B → depends `usbnet,mii`; `cdc_ncm.ko.xz`
18816 B → depends `cdc_ether,usbnet,mii`; `rndis_host.ko.xz` 8984 B →
depends `cdc_ether,usbnet,mii`; `cdc-acm.ko.xz` 19456 B).
Binding is by standard USB modalias, so `udev`/kernel hotplug autoloads
them on enumeration with **nothing to install**:

| function | class/sub/proto | Linux host driver | modalias (generic) |
|---|---|---|---|
| CDC ECM | `02/06/00` | `cdc_ether` (1000 ln) over `usbnet` | `ic02isc06ip00in*` |
| CDC NCM | `02/0D/00` | `cdc_ncm` (2158 ln) over `usbnet`+`cdc_ether` | `ic02isc0Dip00in*` |
| RNDIS | `02/02/FF` (ACM veneer) | `rndis_host` (732 ln) over `cdc_ether` | `ic02isc02ipFFin*` |
| CDC ACM (reference) | `02/02/00..06` | `cdc_acm` (2220 ln) | `ic02isc02ip00in*` … `ip06in*` |

Caveats, both **[VERIFY on the actual test host, e.g. mireo]**:
`modinfo`/`modules.builtin` on mireo were not checked for this note —
do not assume byte-identical to p53 if mireo runs a different NixOS
kernel. And "module present" ≠ "interface usable": NetworkManager (or a
DHCP client service) may grab the new `enx…` interface and try DHCP.
The test procedure (§6) sets a static address and marks the interface
unmanaged; a one-line `modprobe cdc_ether` before first plug removes
any autoload doubt.

Note the RNDIS/ACM overlap: both are `02/02`, distinguished only by
protocol `0xFF` (vendor) vs `0x00-06`. `rndis_host`'s generic alias is
the `ipFF` one, so binding resolves correctly on Linux, but a device
that *looks* like an ACM modem while speaking RNDIS over EP0 is exactly
the confusion Linux's own gadget comment warns about (§2.3). ECM/NCM
have no such ambiguity.

### 1.2 OpenBSD 8.0 host side exists — useful as templates, not as the device driver

OpenBSD is a *host* for all of these classes in GENERIC arm64
(`cdce* at uhub?` GENERIC:538, `urndis*` :539, `umb*` :565,
`umodem`+`ucom` :467-468). Line counts (this tree): `if_cdce.c` 860,
`if_urndis.c` 1524, `umodem.c` 708 + `ucom.c` 1318. Two facts matter:

- **Standalone CDC-NCM has no OpenBSD host driver.** `umb_match`
  (`if_umb.c:311-341`) claims a `UISUBCLASS_NETWORK_CONTROL_MODEL`
  (0x0D, `usb.h:514`) function only to look for an MBIM altsetting 1
  (`if_umb.c:326-331`); a pure NCM function (alt 1 = bulk, no MBIM)
  matches nothing on an OpenBSD host. Irrelevant for a Linux test host,
  but it means NCM cannot be loopback-tested OpenBSD↔OpenBSD, and
  `cdce` claims only ECM subclass 0x06 (`usb.h:511`, `if_cdce.c:137-139`)
  — ECM and RNDIS are the only two testable against a second OpenBSD box.
- The host drivers are still excellent *specimens*: `cdce_attach` is the
  exact mirror image of the descriptors a gadget must present (§4), and
  `urndis` (1524 ln for a *host* that only has to ask questions) sizes
  the RNDIS OID machinery a device would have to answer (§2.3).

### 1.3 No gadget precedent in tree — verified (R1 expectation confirmed)

There is **no USB device-mode (peripheral/UDC) framework and no DWC3
gadget driver** in OpenBSD 8.0. Verified directly:

- `xhci_fdt.c:333-337`: "We don't support device mode, so always force
  host mode" — `xhci_snps_init()` writes `GCTL_PRTCAPDIR_HOST`.
  `PRTCAPDIR_DEVICE (0x2<<12)` is *defined* (`xhci_fdt.c:267`) and never
  used. Same comment in `amldwusb.c:208`; `mtxhci.c:208` disables device
  mode. (The Apple `device_ports` registration in `xhci_snps_attach`,
  `xhci_fdt.c:307-321`, is a Type-C connector port for UCSI/PD, not a
  USB data gadget.)
- `qcdwusb.c` (66 ln total) matches `qcom,dwc3` only (`qcdwusb.c:52`),
  enables power/clocks/resets and calls `simplebus_attach()` to descend
  into the `snps,dwc3` child for `xhci_fdt` — a host wrapper, and the
  correct starting point for wrapper clock/reset handling in gadget mode
  too, but it contains zero endpoint/TRB/event code.
- DWC2 is no exception: its gadget entry point `dwc2_gadget_init()` is
  `#if 0`'d out (`dwc2.c:1379-1388`), `files.dwc2` lists only `hcd`
  files, and there is no `dwc2_gadget.c`. Even the controller family
  Linux uses as its simplest gadget example is host-only here.
- `files.fdt` USB entries are `xhci_fdt`, `dwctwo` (host), `mtxhci`
  (host) and vendor `*dwusb` wrappers. No `udc`, no gadget API header.

For scale, Linux's DWC3 peripheral side is `dwc3/gadget.c` **5067 ln**
plus the device half of `dwc3/core.c` (2937 ln total file). An OpenBSD
subset (§5) can be far smaller — fixed HS-only descriptor set, one
configuration, no LPM/SS/resume — but it is a new-subsystem-sized piece
of work, and it is *shared* by ACM and ECM. Prior repo verdicts agree:
"no gadget driver" (`research/usb-host-plan.md:34`,
`docs/driver-matrix.md:32`, `research/bootloader-analysis.md:170,219`).

### 1.4 Taimen config today

`kernel/TAIMEN`/`TAIMENRD` have **no USB lines at all** (trimmed,
`kernel/TAIMENRD:39`), `option INET6` already present (`kernel/TAIMEN:61`;
IPv4 needs no new option, `research/network-plan.md:90-91`), and
pseudo-devices are only `loop/rd/bio` (`kernel/TAIMENRD:169-171`).
A gadget-ether build needs, at minimum: the new peripheral driver +
device lines, `pseudo-device bpfilter 1` and `pty 16` (sshd sessions;
exact add-back set in `research/network-plan.md:81-85`), and — see §4 —
deliberately **not** `xhci`/`qcdwusb`-as-host on the same DWC3 instance.

## 2. Descriptor and control-request differences

All three present a CDC communication interface + a CDC-data interface
(ECM/RNDIS) or a single communication interface with altsettings (NCM).
Linux gadget line counts (master, fetched): `f_ecm.c` 973, `f_ncm.c`
1843, `f_rndis.c` 1014, `f_acm.c` 902; shared plumbing `u_ether.c` 1279
(ECM/NCM/RNDIS) vs `u_serial.c` 1711 (ACM).

### 2.1 CDC ECM — union + Ethernet functional descriptor, raw frames

Descriptors (Linux `f_ecm.c`, mirrored by what OpenBSD `cdce_attach`
parses): IAD (2 interfaces) → control interface `02/06/00` carrying
Header, **Union** (`bMasterInterface`=control, `bSlaveInterface[0]`=data),
and **Ethernet functional** (`iMacAddress` string index,
`wMaxSegmentSize = ETH_FRAME_LEN` = 1514 in Linux), plus a 16-byte
interrupt-notify endpoint (32 ms FS interval); data interface `0A/00/00`
with alt 0 = **no endpoints** and alt 1 = bulk-IN + bulk-OUT. The
altsetting dance is mandatory and is what the host waits for:
`cdce_attach` walks alternate settings until it finds a setting with
both bulk endpoints (`if_cdce.c:261-290` region, `usbd_set_interface`).
The gadget core must therefore implement `SET_INTERFACE` alt 0→1 =
activate bulk endpoints and alt 1→0/unconfigure = deactivate them.

Control requests the device must answer (or legally stall): the host
sends `SET_ETHERNET_PACKET_FILTER` (class request 0x43, seen in Linux
`cdc_ether.c:84`) when the interface is opened. A p2p gadget may accept
and largely ignore it (accept-all; multimcast/promiscuous bits recorded,
not enforced) — Linux `u_ether` does essentially this. Notifications
(`NETWORK_CONNECTION`, `CONNECTION_SPEED_CHANGE` on the interrupt EP)
are optional on the wire: omit them or send connect-once; `cdc_ether`
tolerates a silent notify EP. **Include the EP anyway** — it is cheap
and some hosts' probe paths expect the descriptor (§8).

Data plane: **one Ethernet frame per bulk transfer**, no header, no
trailer, short-packet/ZLP termination when the frame length is an exact
multiple of the 512-byte HS maxpacket (Linux `f_ecm.c` header comment:
"normal short packet termination"). Host RX buffer precedent:
`CDCE_BUFSZ 1542`, single-element chains (`if_cdcereg.h:37-39`).

### 2.2 CDC NCM — no union, no Ethernet descriptor; NTB framing instead

NCM (subclass 0x0D, protocol 0 = "NTB") is a **single** communication
interface `02/0D/00`: alt 0 = notify endpoint only, alt 1 = notify +
bulk-IN + bulk-OUT. There is no union descriptor and no Ethernet
functional descriptor; instead an NCM functional descriptor carries the
NTB parameters. Control requests are NCM-specific and mandatory —
`GET_NTB_PARAMETERS (0x80)`, `GET/SET_NTB_INPUT_SIZE (0x81/0x82)`,
`GET/SET_NTB_FORMAT (0x83/0x84)` (NTB16 vs NTB32), datagram-index queries
(0x85…), plus the inherited Ethernet packet-filter request
(constants already in-tree for MBIM's NCM half, `mbim.h:607-618`).

Data plane is the cost: every bulk transfer is a **Network Transfer
Block** — NTB16/32 header (`NCMH` signature, length, sequence, next-NDP
index) followed by one or more Network Datagram Pointers (pointer/len
pairs, 0-terminated), frames placed at aligned offsets
(divisor/remainder/alignment from the parameters). The gadget must
*aggregate* on TX (pack frames into an NTB, append NDPs) and *deaggregate
and validate* on RX (signatures, bounds, alignment — a buggy host or a
corrupt TRB must not walk off the buffer). Aggregation needs a flush
policy: send immediately per frame (correct, wastes buffer) or timer-
flush partial NTBs (Linux gadget uses an `hrtimer`) — get it wrong and
small interactive TCP segments (ssh ACKs, keystrokes) sit in the NTB
while the peer waits. Defaults to copy from Linux `f_ncm.c`:
`NTB_DEFAULT_IN_SIZE`/`NTB_OUT_SIZE` = **16384** bytes.

### 2.3 RNDIS — ACM veneer, encapsulated OID RPC, per-packet header

RNDIS control interface is `02/02/FF` (ACM subclass, vendor protocol)
with Header/Call-Management/ACM/Union descriptors — indistinguishable
from a modem until EP0 traffic starts. All real control is
*encapsulated*: host sends `SEND_ENCAPSULATED_COMMAND (0x00)` carrying
`RNDIS_INITIALIZE_MSG`, then `QUERY_MSG`/`SET_MSG` against the OID list
in `dev/rndis.h` (GEN_SUPPORTED_LIST, PHYSICAL_MEDIUM, PERMANENT/CURRENT
ADDRESS, LINK_SPEED, MAXIMUM_TOTAL_SIZE, CURRENT_PACKET_FILTER,
MULTICAST_LIST, MEDIA_CONNECT_STATUS, …), device replies via
`GET_ENCAPSULATED_RESPONSE (0x01)` polling; session ends with
`HALT_MSG`. Data carries a 44-byte `REMOTE_NDIS_PACKET_MSG` header
(type/len/data-offset/data-len/…) per frame. Linux `rndis_host` queries
permanent address + physical medium and sets a default packet filter
before enabling data; OpenBSD's host does the same dance
(`if_urndis.c` 1524 ln — size that, not any gadget file, is the honest
proxy for the state machine a device must implement: initialize →
query/set rounds → filter → media-connected → keepalive → halt/reset,
with request-ID matching and `PENDING` handling).

Linux's own gadget file is blunt: RNDIS is "a Microsoft protocol…
wrapped in a CDC ACM veneer", with "undocumented protocol requirements"
(`f_rndis.c` header comment). For a Linux-only test host this entire
apparatus is self-inflicted.

### 2.4 Side-by-side

| | ECM | NCM | RNDIS |
|---|---|---|---|
| Host driver needed | `cdc_ether` | `cdc_ncm` (→`cdc_ether`) | `rndis_host` (→`cdc_ether`) |
| Interfaces | 2 (ctl+data, union, IAD) | 1 (alt 0/1, IAD) | 2 (ctl ACM-like + data, union, IAD) |
| Ethernet functional desc | yes (MAC string, max segment) | no (NTB params instead) | no |
| Data framing | raw frame / transfer | NTB16/32 + NDP table | 44 B packet-msg header / frame |
| Control requests | packet filter (stub-able) | NTB params/format/size (mandatory) | full OID initialize/query/set/halt RPC |
| Altsettings | data alt 0/1 (must) | single-iface alt 0/1 (must) | none |
| TX buffering | 1 frame | NTB up to 16 KiB + flush timer | 1 frame + header |
| OpenBSD host for testing | `cdce` ✓ | **none standalone** | `urndis` ✓ |
| Linux gadget size | 973 + `u_ether` 1279 | 1843 + `u_ether` 1279 | 1014 + `u_ether` 1279 |

## 3. Packet path and TRB sizing (DWC3 device side)

DWC3 *device* TRBs are 16-byte descriptors (buffer addr, size/status,
control: HWO/LST/CSP/TRBCTL) in a per-endpoint ring — do not confuse
with the xHCI TRBs in OpenBSD's `xhci.c` (host rings, different format).
Sizing below is a *starting budget for the design*, derived from the
Host-side constants in-tree; final ring depths are a tuning knob
(**[VERIFY]** by ping-flood/throughput test, §8).

| path | TRB buffer | ring (starting) | notes |
|---|---|---|---|
| EP0 control | 64 B (HS ctrl maxpacket) | small, per direction | stall unsupported requests; encapsulated-response polling state for RNDIS only |
| ECM RX | 2048 B (≥ `CDCE_BUFSZ` 1542, MTU 1500 + slack) | 8 TRBs, 1 frame each | actual length from TRB status; drop >2048, never truncate |
| ECM TX | 2048 B per frame (mbuf copied in) | 4–8 TRBs | ZLP handling when `len % 512 == 0`; `wMaxSegmentSize` 1514 in descriptor |
| NCM RX/TX | 16384 B NTB (Linux gadget default) | 2+2 TRBs single-TRB-per-NTB = 64 KiB, or chain 8×2048 TRBs/NTB with CSP | plus alignment padding; flush timer ≤ a few ms [VERIFY] interactive latency |
| RNDIS RX/TX | 2048 B (`0x4000` host `RNDIS_BUFSZ` is the host's *receive* ceiling, `if_urndisreg.h:24`) | 4+4 TRBs | advertise sizes consistently in OID answers |

DMA notes that apply to all three: TRBs, event ring and data buffers
come from `bus_dmamem_alloc` on the DWC3 wrapper's dmatag; whether the
MSM8998 SMMU is identity at ABL handoff is the same open question as
host mode (`research/usb-host-plan.md:218-227`) and is **[VERIFY on HW]**
the first time a TRB completion fires. v1 should copy mbufs into
dedicated DMA buffers (no scatter-gather across mbuf chains) — the
copy is noise at ssh traffic rates and removes a class of TRB-chain bugs.

Throughput expectation (HS 480 Mb/s theoretical): ECM frame-per-transfer
sustains roughly 200–350 Mb/s in practice on comparable hardware —
two orders above ssh needs. NCM's aggregation advantage shows up at
SuperSpeed CPU-bound rates, which this board cannot reach without the
deferred QMP PHY; at HS it is overhead without payoff.

## 4. OpenBSD net-stack glue point (the `ifnet` attach)

**Verified: there is no precedent for an `ifnet` attached from a USB
device-mode driver, because there is no device-mode driver at all (§1.3).**
But the `ifnet` half of the problem is bus-agnostic and precedented
everywhere — every FDT-attached ether (`dwqe`, `bcmgenet`, …) and every
host USB ether calls the same two functions. The gadget ether driver
mirrors `cdce_attach`'s tail (`if_cdce.c:324-335`, identically
`if_urndis.c:1485-1488`):

- softc embeds `struct device` + `struct arpcom` (`ac_if`, `ac_enaddr`);
- `ifp->if_softc = sc`, `if_flags = IFF_BROADCAST | IFF_SIMPLEX |
  IFF_MULTICAST`, `if_ioctl`/`if_start`/`if_watchdog` set,
  `strlcpy(ifp->if_xname, dv_xname, …)` so the interface name follows
  the driver name (`cdce0`-style), then `if_attach(ifp)` +
  `ether_ifattach(ifp)` under `splnet`;
- `if_start`: dequeue from `if_snd`, copy frame into the next TX TRB
  buffer, issue DEPCMD START TRANSFER, set `ifq` oactive until the TRB
  completion event clears it (the gadget analogue of `cdce_start`/
  `cdce_encap`, `if_cdce.c:369-410`);
- `if_ioctl`: delegate to `ether_ioctl(ifp, &sc->arpcom, …)` and handle
  `SIOCSIFADDR`/`SIOCSIFFLAGS` → init/stop (start RX TRBs / enable EPs
  vs teardown), exactly the `cdce_ioctl` shape (`if_cdce.c:500-530`);
- detach: `ether_ifdetach` + `if_detach` (`if_cdce.c:340-360` region);
- driver registered `DV_IFNET` with a `device <name>: ether, ifnet`
  line — except `attach … at` the new DWC3-peripheral parent instead of
  `at uhub`, which is the one structurally new line in the config.

Table stakes that must not be forgotten: a build defining the gadget
ether also needs `bpfilter` + `pty` pseudo-devices for the sshd use
(§6), and a config **choice** at the DWC3 node: one instance is host
(`xhci_fdt`, `PRTCAPDIR_HOST`) *or* gadget (`PRTCAPDIR_DEVICE`), never
both. The qcdwusb wrapper handling (clocks/resets/GDSC,
`research/usb-host-plan.md` USB1) and the QUSB2 PHY driver
(`kernel/qcqusb2phy.c`, HS) are shared between the two modes; the
GCC USB branch clocks it needs are still dummy/absent
(`kernel/qc8998gcc.c` enables only UART branches,
`research/usb-host-plan.md:203-207`). On the plus side, gadget mode
*removes* two host-mode blockers: device needs no phone-supplied VBUS
(it is bus-powered *by* the host, `usb-host-plan.md:202-216`), and HS
D+/D− are orientation-insensitive so the missing Type-C mux does not
apply (`research/qmp-usb3-plan.md:241-251`). What remains **[VERIFY]**:
CC/Rd pull-down presentation and VBUS-detect state ABL leaves behind,
and whether `pd_enable` of the QUSB2 PHY is mode-identical.

MAC address: fix a locally-administered MAC in the Ethernet functional
descriptor's `iMacAddress` string — `02:77:00:00:00:02` is suggested
(mnemonic with §6's `.2`; Linux will name the host interface
`enx027700000002`). `cdce_attach`'s `ether_fakeaddr()` fallback
(`if_cdce.c:310-312`) exists for devices without the string; a gadget
has no excuse to use it.

## 5. What the DWC3 peripheral core must provide (shared cost)

Order-of-magnitude budget for a stripped HS-only OpenBSD DWC3 gadget
core (no SS, no LPM, no remote-wakeup resume, one configuration, fixed
descriptors — every omission is a deliberate, logged [VERIFY]):

- wrapper reuse: `qcdwusb`-style clock/reset/GDSC enable + QUSB2 PHY
  `pd_enable` — mostly exists (USB1 milestone of the host plan);
- `GCTL.PRTCAPDIR → DEVICE`, core soft reset, PHY config for device mode;
- event buffer + interrupt handling (connection done, reset, suspend,
  endpoint events, transfer/status events);
- EP0: descriptor/configure/interface requests, stall handling;
- non-EP0 endpoint lifecycle: DEPSTARTCFG → DEPCFG → activate on
  `SET_INTERFACE` alt 1, deactivate on alt 0/unconfigure, ENDTRANSFER on
  teardown; TRB issue/retire per endpoint;
- bus speed from reset (HS negotiation), frame/microframe basics.

Linux reference points: `dwc3/gadget.c` 5067 ln (full-featured) vs the
~1500–2500 ln a fixed-configuration OpenBSD subset plausibly needs.
This is the number to stare at — not the few hundred lines that
distinguish ECM from ACM (§7).

## 6. Static IP plan and sshd readiness

Point-to-point, no DHCP anywhere (DHCP would need a server on one end
and solves nothing on a cable with exactly two hosts):

```
taimen (OpenBSD gadget ether, <if>):  192.168.77.2/24
Linux host (enx027700000002):          192.168.77.1/24
```

Device side (rd root, ephemeral — run by hand each boot, cf.
`research/network-plan.md:182-186`):

```sh
ifconfig <if> up
ifconfig <if> inet 192.168.77.2 netmask 255.255.255.0
# no default route: leave it unset (host has nowhere to forward to)
```

Persistent-root form later: `/etc/hostname.<if>` with
`inet 192.168.77.2 255.255.255.0 NONE`. Host side: assign
`192.168.77.1/24`, bring the link up, exclude the interface from
NetworkManager DHCP (unmanaged or static profile), then
`ping 192.168.77.2` / `ssh root@192.168.77.2`. Add
`192.168.77.2 taimen` to the host's `/etc/hosts` at first success
(`research/network-plan.md:233-238` argues the same order for the
host-mode plan; mDNS is optional garnish and must not be a dependency).

**sshd readiness — mostly solved, two caveats.** `tools/vm/install-neofetch.sh`
already implements the enable sequence idempotently: host keys via
`ensure_host_keys`/`ssh-keygen -A` (:162-180), `rcctl enable sshd` +
`sshd_flags` in `/etc/rc.conf.local` (:182-207), `sshd -t` +
restart/start (:231-250), optional `AUTHORISE_ROOT=1` →
key authorised for root + `PermitRootLogin prohibit-password`
(:209-228, :383-388), and it creates the `taimen` user by default
(:257-270). Caveats for taimen use:

1. **Do not run it verbatim on the phone.** Its header scopes it to the
   VM and says "never on a physical Pixel" (:4-9) — the guards enforce
   only root + `uname` (:109-112), so running it is a *deliberate
   adaptation by the lead*, and the neofetch half (`pkg_add neofetch`,
   :351-364) must be skipped: it needs network/DNS/package space that
   an ephemeral rd root over a just-working gadget link does not have
   (and must not become a reason the gadget link "fails"). Use only the
   sshd half, or hand-roll the equivalent sequence
   (`research/network-plan.md:211-220`): `ssh-keygen -A`, enable in
   `rc.conf.local`, `/usr/sbin/sshd -t`, start sshd, record the
   fingerprint on the serial/ACM console.
2. **rd-root ephemerality.** Keys, `rc.conf.local` and
   `authorized_keys` vanish at reboot unless baked into `mr.fs` at
   build time (then they are *identical every boot* and must be treated
   as a shared bench secret) or regenerated per boot (fingerprint
   changes every boot — record it per boot and verify on first connect,
   never blanket-disable host-key checking). Also **[VERIFY]**: whether
   the staged `mr.fs` miniroot even contains `sshd`, `rc.d/sshd`,
   `ssh-keygen` and `/var/empty` (the VM path used full install sets;
   the miniroot contents are a build artifact, `tools/vm/build-taimenrd-c9.sh:80,202`). `/var/empty` missing ⇒ privsep sshd refuses to start.

Root-vs-user decision for the bench: script default creates user
`taimen` and *deliberately* leaves root ssh alone unless
`AUTHORISE_ROOT=1` (:387). For `ssh root@192.168.77.2` use the
`AUTHORISE_ROOT=1` path (key-only root); for strictest bench hygiene
ssh as `taimen` and `su` — either works once the key is in the right
`authorized_keys`. Decide once, write it in the test log.

## 7. Comparison, sizing honesty, and sequencing

| criterion | ECM | NCM | RNDIS | ACM (reference) |
|---|---|---|---|---|
| Stock Linux/NixOS host | ✓ `cdc_ether` (=m, autoload) | ✓ `cdc_ncm` (=m) | ✓ `rndis_host` (=m) | ✓ `cdc_acm` (=m) |
| Framing/control complexity | low (raw frames, 1 stub-able request) | high (NTB/NDP + timer + 6+ requests) | highest (OID RPC + hdr) | low-med (line coding, DTR/RTS) |
| Linux gadget lines | 973 | 1843 | 1014 | 902 |
| Shared plumbing | `u_ether` 1279 | `u_ether` 1279 | `u_ether` 1279 | `u_serial` 1711 |
| OpenBSD-side glue | `ifnet`/`arpcom` (~host `cdce` tail, few hundred ln) | `ifnet` + NTB pack/parse + timer (largest) | `ifnet` + OID state machine (largest protocol risk) | `tty`/`ucom`-like (termios, carrier, break; host side `umodem`+`ucom` = 2026 ln) |
| HS throughput for ssh | ample | ample, no gain at HS | ample, header tax | ample (shell) |
| Failure visibility while debugging | poor (no console if net down) | poor + NTB bugs | poor + RPC stalls | **good** (bytes on terminal) |

The honest sizing conclusion: **ECM ≈ ACM in total new-code terms.**
The DWC3 peripheral core (§5, dominant, shared) swamps the difference;
below it, ECM's `ifnet` glue and ACM's `tty` glue are the same order of
magnitude (Linux: 902+1711 vs 973+1279 — if anything ACM's *shared*
plumbing is bigger). Anyone budgeting "ECM instead of ACM to save the
serial driver" is saving at most a few hundred lines while giving up
the only console that works when the network doesn't.

**Recommended sequencing:**

| step | work | exit criterion |
|---|---|---|
| B0 | DWC3 peripheral core: enumeration, EP0, fixed descriptors, bulk EP activate on alt 1, TRB ring + events; vendor-specific or null function | `lsusb` on host shows device at HS; `usbmon` shows clean enumeration; no crashes on unplug/replug ×10 |
| B1 | ACM function (Phase A): line coding, DTR/RTS, tty glue, getty/shell | `minicom`/host `ttyACM0` login shell; survives unplug/replug |
| B2 | ECM function on the same bulk/TRB layer: descriptors (§2.1), packet-filter stub, `ifnet` glue (§4), static IP (§6), sshd (§6) | host `enx…` up at 192.168.77.1; `ping` both ways; `ssh` by IP; ACM shell still reachable as fallback |
| B3 (only on need) | NCM (throughput, post-SS) or RNDIS (Windows host appears) | new requirement written down first |

If B2 must precede B1 (schedule), say so explicitly in the plan and keep
a non-network fallback for debugging (ramoops/pstore per
`research/linux-references.md:197`, or the UARTDM console) — do not
discover mid-bringup that the only console is the thing being debugged.

## 8. Uncertainties [VERIFY]

1. mireo's modules (`=m` vs `=y`, autoload) match p53's (§1.1).
2. `mr.fs` contains sshd/rc.d/ssh-keygen/`/var/empty` (§6).
3. Notify EP: include ECM interrupt endpoint (recommended) vs omit —
   host tolerance for absence is **[VERIFY]**; inclusion costs ~nothing.
4. DWC3 device-mode register sequence/quirks on the MSM8998 `qcom,dwc3`
   wrapper; whether `qcdwusb` clock/reset enable is mode-identical;
   QUSB2 `pd_enable` in device mode; ABL-left CC/VBUS-detect state;
   SMMU identity for device DMA (§3, §4).
5. ZLP/short-packet behaviour of `cdc_ether` RX for frames of exactly
   512/1024 B; NTB flush latency if NCM is ever tried.
6. Ring depths (§3 are budgets): ping-flood + bulk transfer test decides.
7. Host interface naming (`enx027700000002` assumed from the suggested
   MAC) and NetworkManager interference on the actual bench host.

## Sources

- Host verification (p53, NixOS 6.18.64, this session):
  `CONFIG_USB_NET_CDCETHER/CDC_NCM/RNDIS_HOST/USB_ACM` from kernel
  config; `modinfo` aliases/depends and `modules.builtin` (0 hits) for
  `cdc_ether`/`cdc_ncm`/`rndis_host`/`cdc_acm`.
- Linux master (fetched 2026-12-20): `drivers/usb/gadget/function/`
  `f_ecm.c` (973 ln), `f_ncm.c` (1843), `f_rndis.c` (1014, header
  comment §2.3), `f_acm.c` (902), `u_ether.c` (1279), `u_serial.c`
  (1711); `drivers/usb/dwc3/gadget.c` (5067), `dwc3/core.c` (2937);
  `drivers/net/usb/cdc_ether.c` (1000, packet-filter :84),
  `cdc_ncm.c` (2158), `rndis_host.c` (732); `drivers/usb/class/cdc-acm.c`
  (2220).
- OpenBSD 8.0 (`/tmp/opencode_a1/src/sys`): `dev/fdt/xhci_fdt.c`
  (:267 PRTCAPDIR_DEVICE unused, :333-337 force host), `qcdwusb.c`
  (66 ln, match :52), `amldwusb.c:208`, `mtxhci.c:208`;
  `dev/usb/dwc2/dwc2.c:1379-1388` (`#if 0` gadget), `dwc2/files.dwc2`;
  `dev/usb/if_cdce.c` (860 ln; match :137-139, attach/ifnet :324-335,
  ioctl :500-530), `if_cdcereg.h:37-39` (1542 B), `if_urndis.c`
  (1524 ln; ifnet :1485-1488), `if_urndisreg.h:24` (0x4000),
  `dev/rndis.h` (OID list), `dev/usb/mbim.h:607-618` (NCM requests),
  `dev/usb/usb.h:511,514` (subclasses 0x06/0x0D), `dev/usb/if_umb.c`
  (:311-341 NCM→MBIM match), `dev/usb/usbcdc.h` (union/Ethernet descs);
  `arch/arm64/conf/GENERIC` (:538,539,565, usb lines).
- In-repo: `docs/phase-d-plan.md:42-48` (C.12 serial-free),
  `research/usb-host-plan.md` (§2.1 GCC USB clocks, §2.7 VBUS, §2.8
  SMMU), `research/qmp-usb3-plan.md:241-251` (HS orientation),
  `research/network-plan.md` (§2 config add-backs, §5 static-IP/sshd
  sequence), `kernel/TAIMEN:61`, `kernel/TAIMENRD:39,169-171`,
  `kernel/qc8998gcc.c` (UART-only branches), `kernel/qcqusb2phy.c`,
  `tools/vm/install-neofetch.sh` (:4-9 scope, :109-112 guards,
  :162-250 sshd, :351-364 neofetch), `tools/vm/build-taimenrd-c9.sh:80,202`.
