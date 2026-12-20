# C.12 — OpenBSD 8.0 USB device-mode (peripheral/gadget) status

Scope: read-only audit of the OpenBSD **8.0** tree
(`/tmp/opencode_a1/src`, from `sys.tar.gz` SHA256
`964b1aed7839b86f4e010a0fdd03dcd409e6f569e69fe85f95e5fceb740c2aaf`;
`sys/sys/param.h:45` `#define OpenBSD8_0 1`). Question: is there *any*
USB peripheral/gadget framework in-tree, and what must a minimal native
device-mode implementation (e.g. a CDC ACM console on taimen) provide?

> **Verdict: No. OpenBSD 8.0 USB is host-only, with no exceptions.**
> There is no UDC/gadget framework, no device-side `usbdi`, and no
> peripheral controller driver compiled in any config. The only
> device-mode code in-tree is **dead Linux-import scaffolding inside
> `dwc2`** (types commented out, `gadget_init` stubbed to `return 0`,
> `dr_mode` hard-coded to HOST, the actual `gadget.c` file absent).
> Every HC attach path actively forces host mode. A minimal device
> mode is **feasible as a new driver** — the tree already has the
> descriptor/CDC headers, DMA helpers, and a reusable tty layer — but
> it is a **new-driver project of roughly 4,000–5,500 lines** for a
> DWC3 HS-only CDC ACM function (framework + controller + class),
> not a config flip. See §4 for the breakdown, and the taimen caveat
> in §3.3: taimen's controller is DWC3, so the dead `dwc2` gadget
> scaffolding does not help this board directly.

## 1. Any USB peripheral/gadget framework? No.

### 1.1 No device-side bus type exists in config(8)

The machine-independent USB config glue defines exactly one bus
attribute and attaches every function driver underneath the **host**
bus (`sys/dev/usb/files.usb:8-9` `device usb {}` / `attach usb at
usbus`; `sys/conf/files:454` `define usbus {}`).
The only other bus defines are `ucombus` (`files.usb:26`) and
`uhidbus` (`files.usb:67`) — both children of the host bus. There is
no `udcbus`/`gadgetbus`/`peripheralbus` define anywhere, and every
device attaches `at uhub`, `at uhidbus`, or `at ucombus`
(e.g. `files.usb:305` `device umodem: ucombus`, `attach umodem at
uhub`). A peripheral controller such as DWC2/DWC3 declares
`device dwctwo: usbus` (`sys/dev/usb/dwc2/files.dwc2:6`) — i.e. it
provides a **host** bus for `usb* at dwctwo?` (`sys/arch/arm64/conf/GENERIC:256-257`),
the exact inverse of a UDC.

### 1.2 Filename search: no gadget/UDC/MUSB/DWC3-peripheral driver

`find sys -iname '*gadget*' -o -iname '*udc*' -o -iname '*musb*'
-o -iname '*dwc3*'` returns only: the `dwc2/` directory (host, §1.3),
`sys/dev/usb/udcf.c` (a host-side DCF77 clock driver, not a UDC), and
`sys/arch/armv7/omap/omusbtll.c` (OMAP USB **TLL PHY glue** for the
EHCI host shim; `omusbtll.c:96-97` `cfdriver "omusbtll"`, and armv7
GENERIC pairs it with `omehci*` EHCI host). There is no MUSB
controller driver and no DWC3 gadget driver; `qcom,dwc3` /
`snps,dwc3` matches in-tree are the **host glue** `qcdwusb`
(`sys/dev/fdt/qcdwusb.c:52`) and the xHCI FDT driver
(`sys/dev/fdt/xhci_fdt.c:79-85`), see §2.

### 1.3 The `dwc2` "gadget" code is present but compiled out at every level

`sys/dev/usb/dwc2/` is a NetBSD/Linux import (`dwc2.h:1-3`
`$OpenBSD`/`$NetBSD`; `dwc2_core.c:43-45` "used by both the Host
Controller Driver and the Peripheral Controller Driver") in which
the peripheral half was stripped before import:

- **Mode macros are pinned to host:** `dwc2.h:49-51`
  `CONFIG_USB_DWC2_HOST 1`, `CONFIG_USB_DWC2_DUAL_ROLE 0`,
  `CONFIG_USB_DWC2_PERIPHERAL 0`; `IS_ENABLED(x)` is literally
  `(x)` (`dwc2var.h:133`).
- **Linux gadget types do not exist in OpenBSD headers.** Every use
  is commented out — `dwc2_core.h:170` `// struct usb_ep ep;`,
  `dwc2_core.h:215` `// struct usb_request req;` — and no
  `struct usb_gadget {…}` / `struct usb_gadget_driver {…}` definition
  exists anywhere under `sys/`. Flipping the macros above therefore
  does not compile, let alone link.
- **All gadget entry points degrade to no-ops:** `call_gadget()`
  expands to `do {} while (0)` when peripheral is disabled
  (`dwc2_core.h:220-232`); the gadget prototypes at
  `dwc2_core.h:1440-1471` are replaced by inline stubs returning 0
  (`dwc2_core.h:1479-1517`, e.g. `dwc2_gadget_init` at `:1479-1480`).
  The gadget fields in `struct dwc2_hsotg` are inside the same
  `#if` (`dwc2_core.h:1235-1265`: `driver`, `ep0_reply`, `gadget`,
  `eps_in`/`eps_out`).
- **The implementation file is absent:** `files.dwc2:9-15` lists
  only `dwc2_core.c`, `dwc2_coreintr.c`, and the four `*_hcd*.c`
  host files plus `dwc2_params.c` — there is no `dwc2/gadget.c`.
  The sole reference to it is a comment quoting a Linux WARN:
  `dwc2_core.c:484-495` ("gadget.c:307 dwc2_hsotg_init_fifo …
  drivers/usb/dwc2/gadget.c"), i.e. evidence of the *Linux* source
  the import was cut from, not of OpenBSD code.
- **Attach hard-codes host mode and the gadget call is `#if 0`:**
  `dwc2.c:1347` `hsotg->dr_mode = USB_DR_MODE_HOST;` unconditionally;
  the `dwc2_gadget_init(hsotg)` block at `dwc2.c:1380-1387` is inside
  `#if 0`, while `dwc2_hcd_init(hsotg)` at `dwc2.c:1389` runs when
  `dr_mode != USB_DR_MODE_PERIPHERAL`. The interrupt entry point
  dispatches only host + common handlers
  (`dwc2.c:1293-1303`: `dwc2_handle_hcd_intr` + 
  `dwc2_handle_common_intr`); there is no device-mode interrupt
  handler to dispatch to. Device-mode branches that survive in
  `dwc2_coreintr.c` (e.g. `:137`, `:326`, `:374`) all call the
  stubbed functions above.

So: dead scaffolding, not a framework. Nothing in `dwc2` can be
enabled by a config change.

### 1.4 False positives ruled out

- **`udc` in `usb.c`/`usb.h` is not USB Device Controller.** It is
  `struct usb_device_cdesc` (`usb.h:666-671`, `udc_bus`/`udc_addr`),
  a host-side ioctl payload (`USB_DEVICE_GET_CDESC`, `usb.h:761`)
  filled by `usb_fill_udc_task` (`usb.c:507-529`, dispatched at
  `usb.c:706-722`) to let `/dev/usb*` report the config descriptor
  of an *attached host-side device*. Direction is host→device.
- **`gadget` outside `dwc2/`:** the only hits in `sys/` are the
  DRM `gud` header comment (`sys/dev/pci/drm/include/drm/gud.h:17`,
  about a *Linux* gadget driver for a display device) and the
  NETCHIP `ETHERNETGADGET` product-ID string in `usbdevs` — a
  host-side device name, not code.
- **Type-C "device mode" prints are CC-role only:**
  `sys/dev/fdt/tcpci.c:504` and `sys/dev/fdt/fusbtc.c:577` print
  "connected in device mode" for the PD data role. Neither driver
  implements any USB protocol; there is no role-switch glue in
  `sys/dev/usb/` (the dwc2 `role_sw` field is commented out,
  `dwc2_core.h:1107-1108`).
- **`octhcireg.h:919`** `/* XXX Device Mode Registers */` is an
  empty comment stub followed by host FIFO defines — no device-mode
  register definitions, no driver.

## 2. Host-only confirmation

All five HC families register the same host `usbus` methods
(`struct usbd_bus_methods`, `usbdivar.h:63-70`: `open_pipe`,
`dev_setaddr`, `soft_intr`, `do_poll`, `allocx`, `freex`) and attach
a root hub:

| Controller | Bus methods | Root-hub emulation |
|---|---|---|
| xhci | `xhci.c:160-167` | `xhci_devd`, `xhci.c:2268` |
| ehci | `ehci.c:220` | `ehci_devd`, `ehci.c:1707-1718` ("emulate the root hub", UDCLASS_HUB) |
| ohci | `ohci.c:232` | `ohci_devd`, `ohci.c:2192` |
| uhci | `uhci.c:249` | `uhci_devd`, `uhci.c:2705` |
| dwc2 | `dwc2.c:138-145` (`dwc2_open`, `dwc2_setaddr`, …) | via `dwc2_hcd_init` (`dwc2.c:1389`) |

Notes on specific questions:

- **ehci gadget? No.** `ehci.c` contains no gadget/peripheral code;
  its `usb_device_descriptor_t` is the root-hub descriptor above.
  Same for ohci/uhci/xhci — these are host enumeration aids, and the
  `usbd_bus` they fill is host-shaped by construction
  (`usbdivar.h:108-119`: `root_hub`, `devices[USB_MAX_DEVICES]`).
- **DWC3 wrappers force host in hardware, explicitly:**
  `xhci_fdt.c:333-336` "We don't support device mode, so always
  force host mode" (`GCTL_PRTCAPDIR_HOST`, defined `:265-267`);
  `amldwusb.c:208` same comment/force; `mtxhci.c:208` "disable
  device mode" (`MTXHCI_CFG_DEV | CFG_PWRDN`) then enable host.
  `qcdwusb.c:52,65` is pure glue: match `qcom,dwc3`, enable
  power/clocks/resets, `simplebus_attach()` into the `snps,dwc3`
  child that `xhci_fdt` then claims as a host controller.
- **MUSB? No driver.** OMAP MUSB is reached only as EHCI host via
  `omehci` + `omusbtll` PHY glue (§1.2); no peripheral path.
- **Configs agree:** arm64 GENERIC has only `usb* at {xhci,ehci,
  dwctwo,mtxhci,…}?` host attachments (`GENERIC:256-257,291-292,
  453-460`); no gadget line exists to turn on.

## 3. What a minimal native device-mode implementation must provide

The host `usbdi` cannot be reused as-is for the device side: its
API is initiator-shaped (`usbd_open_pipe(iface, addr, …)`,
`usbdi.h:90`; `usbd_do_request(dev, req, …)`, `usbdi.h:120`;
`usbd_setup_xfer(pipe, …)`, `usbdi.h:95-101`), and `usbd_device`
models an *enumerated attached device* under a root hub
(`usbdivar.h:118-119,142-160`). Device mode is the exact inverse:
the kernel must *serve* descriptors and EP0 setup packets, and
queue transfers *out of* endpoints the host polls. A minimal
implementation therefore needs three new pieces:

### 3.1 A device-side framework (new bus + EP0 core, ~600–1,000 lines)

- `define udcbus {}` beside `usbus` (`sys/conf/files:454`) and a
  new `device ugadget` (name TBD) attaching at it in a new
  `files.usb`-style fragment; a `struct upd_dev` (peripheral
  device) analogue of `usbd_bus` with controller ops: `ep_alloc/
  enable/disable`, `ep_queue` (submit xfer, completion callback),
  `ep_dequeue`, `ep_halt/wedge`, `set_address`, `connect/disconnect`
  (pullup), `vbus`/`resume`/`suspend` notifications. EP0 belongs to
  the framework, shared by controllers: standard-request handling
  (GET/SET_DESCRIPTOR, SET_ADDRESS, SET_CONFIGURATION,
  GET_STATUS, CLEAR/SET_FEATURE) against an opaque descriptor blob
  supplied by the class driver, using the already-in-tree types
  (`usb_device_request_t` `usb.h:91`, descriptor structs
  `usb.h:194,211,225,268`, `UR_*`/`UDESC_*` `usb.h:130-152`).
  DMA buffers can reuse `usb_allocmem` (`usb_mem.h:54-57`) if the
  framework carries a `bus_dma_tag_t` like `usbd_bus` does
  (`usbdivar.h:137-139`).

### 3.2 A controller driver (~2,500–3,500 lines for DWC3 HS-only)

Per-controller: core init + force peripheral mode, EP0 state
machine, TRB/DMA ring management, endpoint alloc/enable/queue/
dequeue/halt (+ZLP), and the event ISR (bus reset, connect-done,
disconnect, suspend/resume). Sized against in-tree host drivers
(measured: `xhci.c` 3,342, `ehci.c` 3,615, `ohci.c` 3,305 lines;
the whole dwc2 host stack is ~16.5k lines across 8 files) — a
peripheral-only driver drops hub emulation, scheduling, and
link-TRB handling, but EP0+TRB+IRQ is still the bulk of a HC
driver. HS-only (no SuperSpeed/PIPE/LPM/isochronous) is what keeps
it at the low end; see §3.4. Role/pullup control must be wired
separately: OpenBSD has no `usb_role_switch` framework in
`sys/dev/usb/` (§1.4), so attach/detach starts as "always pullup
when configured" (fixed peripheral role, matching a console use),
with Type-C (`tcpci`/`fusbtc`) integration deferred.

### 3.3 The DWC2-vs-DWC3 choice — and the taimen caveat

- **DWC2 route (generic boards):** the in-tree import gives you
  core/params/register headers and host-tested common code
  (`dwc2_core.c`, `dwc2_params.c`), but the ~3k-line Linux
  `gadget.c` must be written/resurrected against invented OpenBSD
  gadget types (§1.3) plus the §3.1 framework. Total comparable to
  DWC3; the scaffolding saves register-level work only.
- **DWC3 route (taimen):** taimen's USB2/3 controller is the
  Synopsys DWC3 core (`research/taimen-dtb.md:149`
  `/soc/ssusb@a800000/dwc3@a800000`, `snps,dwc3`; HS-peripheral
  only downstream, `research/linux-references.md:179-184`). **No
  DWC3 gadget code exists in-tree in any form** — flippable stubs
  or otherwise. A taimen gadget driver is net-new, must *not*
  match when `xhci_fdt` host mode is wanted (`xhci_fdt.c:79-85`
  already claims `snps,dwc3`; select by config/`dr_mode` DT prop),
  and reuses the existing `qcdwusb` wrapper glue (`qcdwusb.c:52,65`)
  plus the QUSB2 PHY/clock work the host plan already needs
  (`research/usb-host-plan.md` §1–2). Do not let the dwc2 stubs
  create the impression that "the gadget driver is half done" —
  for this board it is 0% done.

### 3.4 A class driver: CDC ACM on the device side

`ucom` as-is is host-coupled and cannot attach under a UDC:
`ucom_attach_args` requires `struct usbd_device *device` and
`struct usbd_interface *iface` (`ucomvar.h:83-104`); `ucom.c`
stores both (`ucom.c:192-193`), opens pipes on the interface's
endpoints (`ucom.c:364,373` `usbd_open_pipe`), and submits
`usbd_setup_xfer`/`usbd_transfer` on those pipes
(`ucom.c:1039-1048,1137-1142`). Two viable shapes:

- **Refactor (recommended):** generalize `ucom`'s pipe submit to a
  small backend ops table (queue-read / queue-write / set-line),
  host backend = current pipes, device backend = UDC endpoints.
  The tty core (1,318-line `ucom.c`) and `ucom_methods` shape
  (`ucomvar.h:42-58`) carry over; a new `umodemdev` (device-side
  ACM) supplies the method set instead of host `umodem`
  (`umodem.c:120-126` methods, `:382` `config_found_sm` to `ucom`).
- **Standalone:** a fresh `ucdcdev` tty driver copying ucom's
  tty glue. Simpler diff, ~whole `ucom.c`+`umodem.c` adapted.

Either way the class driver must itself provide: the full
descriptor blob (device/config/interface/CS_ACM/union/endpoint
descriptors — all types already in `usb.h`/`usbcdc.h`), EP0 class
requests `SET_LINE_CODING`/`GET_LINE_CODING`/
`SET_CONTROL_LINE_STATE`/`SEND_BREAK` (`usbcdc.h:110-115`, line
state struct `:126-140`), bulk-IN/OUT endpoint queueing bridged to
the tty (`ucom.c`'s read/write paths are the model), and optionally
the interrupt-IN notification endpoint (`usbcdc.h:142-159`).

## 4. Precedent check and size estimate

**Precedent: none in OpenBSD.** The only device-mode USB code in
the 8.0 tree is the disabled dwc2 import scaffolding (§1.3), whose
own comment attributes the real implementation to Linux
(`dwc2_core.c:488`, `drivers/usb/dwc2/gadget.c`). Device-mode
support in other BSDs/Linux is out-of-tree evidence and must not be
counted as an OpenBSD precedent; within this tree the answer to
"any in-tree device-mode code (dwc2/ehci/musb/…)?" is uniformly no.
The nearest reusable precedents are host-side: HC drivers as
register/DMA templates, `usb_mem.c` for DMA, and `ucom`/`umodem`
as the tty/ACM model (§3.4).

**Estimated size** (new/changed lines, CDC ACM console, HS-only):

| Piece | Estimate | Basis |
|---|---|---|
| Framework: `udcbus` config, `upd_dev` API, EP0 standard-request core | 600–1,000 | `usbdivar.h` bus/device core is ~150 lines of decls + `usbdi.c` 1,125 host-side; device side adds EP0 core |
| DWC3 gadget controller (taimen) | 2,500–3,500 | §3.2; cf. host HCs 3.3–3.6k lines each, minus hub/scheduling |
| CDC ACM class driver + ucom backend refactor | 700–1,500 | `umodem.c` 708 host-side; `ucom.c` 1,318 if standalone copy |
| Config/glue (files.*, GENERIC, qcdwusb `dr_mode` select) | 100–200 | cf. `files.dwc2` (15 lines), GENERIC usb lines |
| **Total (DWC3, taimen)** | **≈4,000–5,500** | |
| DWC2 alternative (if board had DWC2) | ≈4,500–6,000 | gadget.c resurrection (~3k) on top of framework+class; existing stubs save core/params only |

**Feasibility verdict:** feasible as a new driver — nothing in the
host stack needs to change, and the tree contains every
descriptor/CDC/DMA building block — but it is a multi-thousand-line
new-driver project (framework + controller + class), roughly the
size of one host-controller driver plus its glue. It is *not*
signalled by any existing config knob: there is no `option`/`device`
line in 8.0 GENERIC, `files.*`, or the dwc2 macros that brings a
peripheral stack into existence. For taimen specifically, budget
the DWC3 number; the dwc2 scaffolding is relevant only as a
negative example of how much of a Linux gadget driver an import
can silently drop.
