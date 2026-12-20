# Serial-free bring-up — normal USB-C cable only

Status: **architecture/target, hardware-unverified.** The first custom
boot must not require a Cereal/UARTDM cable, UART adapter, or SBU1/SBU2
connection (`docs/phase-d-plan.md` D.0, superseded path). Optional
UARTDM remains a fallback only (`docs/uartdm-bringup.md`,
`kernel/qcuartdm.c`); it does not gate the hardware path.

OpenBSD 8.0 has **no USB gadget framework** — host-only by audit
(`research/c12-openbsd-usbdev.md`: no `udcbus`, `dwc2` gadget code is
dead/stubbed, `xhci_fdt`/`qcdwusb` force host). Serial-free therefore
needs a new peripheral driver, not a config flip. That driver is now
written (`kernel/qcdwc3dev.c`, patch `0006`, HS-only polled) but
**not hardware-tested**; see [msm8998-usb-device-mode.md](msm8998-usb-device-mode.md).

## Principle

One ordinary USB-C **data** cable, phone as USB *peripheral*, host PC
enumerates it. High-Speed only (480 Mb/s, QUSB2 UTMI): D+/D− are
orientation-insensitive, so no SuperSpeed lane mux / Type-C orientation
handling is needed for data. SuperSpeed (QMP PHY, TCSR dp-phymode,
pipe clocks) is deferred (`research/qmp-usb3-plan.md`,
`research/usb-host-plan.md` §3 — downstream wahoo proves HS-only on
this board).

```
 host PC                                taimen (MSM8998, peripheral)
 ┌─────────────┐  normal USB-C cable  ┌──────────────────────────────┐
 │ cdc_acm tty │◄── EP0 + bulk ──────►│ DWC3 gadget (qcdwc3dev)      │
 │ ssh client  │◄── (ECM, planned) ──►│  + later ECM ifnet           │
 │ display     │◄── nothing ─────────│ framebuffer (on-device only) │
 └─────────────┘                      └──────────────────────────────┘
```

Serial-free does not bypass earlier gates: backup (D.0) and the
separate unlock decision (D.4, currently NO-GO) still precede any
custom boot (`docs/phase-d-plan.md`, `docs/unlock-decision.md`).

## Three channels

| # | Channel | Mechanism | Status |
|---|---|---|---|
| 1 | Console/debug | CDC ACM gadget: EP0 standard+class requests, bulk IN/OUT tty (+ notify IN), descriptors in `qcdwc3dev.c:208-266`. Host sees a tty at 115200 8N1 default line coding. | **Written, HW-unverified.** Polled (events drained from tty read/write; no IRQ yet), all waits bounded. VID `0x1209` PID `0x0001` is a pid.codes *test* PID — claim a real PID before redistribution. |
| 2 | Networking / SSH | CDC **ECM** gadget (verdict in `research/c12-usb-networking.md`: stock Linux `cdc_ether` host driver, no NTB framing like NCM, no OID/RNDIS state machine), reusing the DWC3 bulk/TRB plumbing plus an `ifnet` glue; then `ssh root@taimen`. | **Planned, not implemented** in `qcdwc3dev.c` (ACM tty only). ECM is *not* cheaper than ACM — same DWC3 core dominates; sequence B0 core → B1 ACM → B2 ECM. |
| 3 | Framebuffer fallback | On-device only: early simplefb/wsdisplay or splash framebuffer (`cont_splash_mem` panic-dot) if the shim supplies an fb node; otherwise ramoops/`last_kmsg` round-trip. No host link needed — survives total USB failure. | **Planned/partial.** Splash format TBD, simplefb deferred in current boot path (`docs/architecture.md`, `docs/boot-process.md`, `docs/debugging.md:83-84`). Not a console substitute: output-only, format unknown until probed. |

Not the same thing: the *host-mode* path in `research/usb-host-plan.md`
(`xhci_fdt` + `ure`/`axen` USB-Ethernet adapter, externally-powered
hub rig, `ssh root@taimen`) puts a NIC dongle on the phone. It is a
valid alternative rig, but it is not this point-to-point cable design
and needs the host controller path plus phone VBUS (unknown, §2.7
there). Do not conflate the two `ssh` goals.

## Dependency order

Each step gates the next; channel 3 is independent and parallel.

0. **Gates:** D.0 backup complete, D.4 unlock decision (`phase-d-plan.md`).
1. **Shim/DT match:** ABL stock DT wrapper `qcom,dwc-usb3-msm` must be
   reached. Patch `0004` extends `qcdwusb_match()` to accept it (kernel
   patch preferred over shim FDT rewrite — see
   [msm8998-usb-device-mode.md](msm8998-usb-device-mode.md)); shim clock/reset/PHY ID
   rewrites may still be needed for upstream-shaped providers.
2. **GCC clocks/resets/GDSC** (`research/usb-host-plan.md` §2.1–2.2):
   cfg_noc/iface/core/mock_utmi/sleep/clock branches, USB3/QUSB2 BCRs,
   `USB_30_GDSC`. *Today `kernel/qc8998gcc.c` provides none of these
   for USB* (8 UART IDs real, rest dummy; no resets/GDSC) — v0 relies
   on ABL-left-running clocks/domains. GDSC power-up must precede any
   DWC3 register access.
3. **QUSB2 PHY** (`kernel/qcqusb2phy.c`, written): UTMI init, 7-entry
   8998 table, PLL-lock poll; failure print is the USB2 exit signal.
   Regulators are no-ops until GLINK-RPM exists (ABL RPM rail votes
   assumed held — unverified).
4. **Qualcomm glue:** QSCRATCH UTMI-as-PIPE dance + peripheral VBUS
   override in the wrapper (planned `qcdwusb` extension, *not* in
   patch 0004 which is match-only). Details in the sibling doc.
5. **DWC3 peripheral core** (`qcdwc3dev.c`): EP0 bring-up, control
   transfers, bulk endpoints, reset/disconnect recovery.
6. **CDC ACM tty console** (channel 1) → first serial-free shell.
7. **ECM networking + SSH** (channel 2), reusing step 5 plumbing.
   Parallel anytime: **framebuffer fallback** (channel 3).

## Implemented vs planned

| Piece | State |
|---|---|
| Host-only audit, no gadget framework (8.0) | **Verified** in-tree (`research/c12-openbsd-usbdev.md`) |
| `qcdwusb` compat patch `0004` (`qcom,dwc-usb3-msm`) | Written; `git apply --check` vs pristine 8.0 at generation, not tree/device-tested then |
| DWC3 gadget + CDC ACM (`qcdwc3dev.c`/0006) | Written; syntax/descriptor tests only, **no QEMU DWC3-peripheral model exists** |
| QUSB2 PHY driver (`qcqusb2phy.c`) | Written (v0 scope in file header), HW-unverified |
| GCC USB branches/BCR/GDSC | **Planned** (`usb-host-plan.md` USB1); current driver: dummy/no-op for USB |
| QSCRATCH UTMI-as-PIPE + VBUS override | **Planned** glue extension; absent from 0004 and from `qcdwc3dev.c` |
| ECM networking/SSH gadget | **Planned** (research verdict only) |
| IRQ-driven gadget (vs polled v0) | Planned |
| Framebuffer console/fallback | Partial/planned; format TBD |
| SuperSpeed/QMP, Type-C role, phone VBUS | Deferred/unknown (§ below) |

## Verified vs unknown

**Verified (in-tree or by research):** OpenBSD 8.0 is host-only with
no usable gadget scaffolding; stock DT wrapper/core addresses and
compat strings; downstream HS-peripheral shape exists on wahoo;
Linux/NixOS hosts have `cdc_acm`/`cdc_ether` modules (p53 check —
re-verify on the actual test host); DWC3 has no per-EP MMIO registers —
endpoint setup is a DEPCMD command window + TRBs in DMA memory
(`research/c12-dwc3-registers.md` §8).

**Unknown [VERIFY on HW]:** whether ABL leaves USB clocks/GDSC/rails
usable at handoff; QSCRATCH/VBUS override sufficiency; DWC3 silicon
revision quirks (`GSNPSID`-gated); `SET_ADDRESS` timing vs status
stage; QUSB2 layout (8998 table vs v2 +4 offsets) and `utmi_wide`;
SMMU identity for DWC3 DMA; VBUS/Type-C CC state at handoff; whether
the polled gadget keeps up / enumerates reliably at all. Nothing in
channels 1–2 is proven until enumeration is observed on taimen.

## Link map

| Doc | Owns |
|---|---|
| [msm8998-usb-device-mode.md](msm8998-usb-device-mode.md) | DWC3 + Qualcomm glue, EP0 sequence, feasibility |
| `docs/usb-cdc-acm.md` | `qcdwc3dev` ACM gadget detail (descriptors/config) |
| `docs/usb-debugging.md` | Serial-free observability without UART |
| `docs/serial-free-hardware-test.md` | Gated first-boot hardware procedure |
| `docs/phase-d-plan.md` | D.0–D.4 gates (serial-free supersedes Cereal gating) |
| `docs/debugging.md` / `docs/uartdm-bringup.md` | Optional Cereal/UARTDM + ramoops fallbacks |
| `docs/device-tree.md`, `docs/msm8998-clock-dependencies.md` | DT shape, GCC clock dependencies |
| `docs/architecture.md`, `docs/driver-matrix.md`, `docs/bringup-roadmap.md` | Platform model, driver status, roadmap |
| `research/c12-openbsd-usbdev.md` | Host-only verdict, gadget-framework gap, size estimate |
| `research/c12-dwc3-registers.md` | Register map, EP0/TRB/event details |
| `research/c12-usb-networking.md` | ECM-vs-NCM-vs-RNDIS verdict for channel 2 |
| `research/usb-host-plan.md` | Host-mode rig, GCC/QSCRATCH/QUSB2 tables (shared) |
| `research/usb-c-serial.md` | Why Cereal exists (now optional) |
