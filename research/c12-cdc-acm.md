# C.12 — CDC ACM descriptor/request data pack (R5)

Status: **READ-ONLY research. No driver code.** Owns only this file.
Purpose: byte-exact USB CDC Abstract Control Model (ACM) descriptors and
EP0 class-request data for a taimen DWC3 gadget-mode serial console,
ready to transcribe into C arrays by the implementing driver (OpenBSD
8.0 has no gadget framework — see `research/c12-openbsd-usbdev.md` —
so these bytes will be served by new DWC3 gadget code; this file
supplies only the wire format).
Scope limits: USB2 HS/FS only. SuperSpeed/BOS is **deferred**
(repo context: downstream wahoo is HS-only, UTMI-as-PIPE,
`research/qmp-usb3-plan.md:53-61`); SS bytes are noted once (§6.3)
and deliberately not templated.

Conventions: all multi-byte fields little-endian, hex shown in wire
order. One concrete instantiation is used throughout (change the
three bytes marked † if the gadget core allocates differently):

| Placeholders | Value | Notes |
|---|---|---|
| `IF_CTRL` / `IF_DATA` | 0 / 1 | only alt-setting 0 on both interfaces (Linux `f_acm` likewise: `acm_set_alt` "we know alt == 0") |
| EP notify IN | `0x81` † | interrupt IN, EP1 |
| EP bulk IN / OUT | `0x82` / `0x02` † | EP2 both directions (legal: address bit7 = direction) |
| String indices | 1..6 | §8 map; single-function device, nothing else allocated |

## 1. VID/PID decision: 0x1209 / 0x0001 (pid.codes test PID)

| Field | Bytes (wire) | Value |
|---|---|---|
| `idVendor` | `09 12` | **0x1209** |
| `idProduct` | `01 00` | **0x0001** |

Rationale (pid.codes, fetched 2026-12-20):

- VID 0x1209 was assigned to pid.codes for allocation to open-source
  hardware projects; all projects using it must be under a recognised
  open-source licence (this repo is ISC — fits). PIDs `0x0000–0x0FFF`
  are "reserved for assignment to common tasks, such as testing,
  generic USB-CDC devices, etc." (https://pid.codes/1209/).
- PID 0x0001 is a pid.codes **Test PID**: "reserved for use in
  private testing. Anyone may assign it to their device while
  they're testing in-house, but it MUST NOT be used on any device
  that will be redistributed, sold, or manufactured… should warn
  users that the PID is not universally unique and should not be
  used outside test environments" (https://pid.codes/1209/0001/).
  That is exactly this project's state: bench prototype, `fastboot
  boot` only, nothing redistributed (repo safety rules). The
  implementer must carry that warning in code/config comments.
- Honesty note: pid.codes states it is *not* supported/endorsed by
  USB-IF (https://pid.codes/faq/). 0x1209:0x0001 is a sound
  enumeration-identity choice for private testing, not a
  USB-IF compliance claim.

Rejected alternatives: Google VID 0x18D1 (impersonation of stock
Android gadget identity — wrong, and invites host-driver confusion
on first light); an invented VID (collides with a real assignee);
Linux-gadget historical IDs 0x0525/0x1d6b (other projects' IDs;
Linux's own `g-serial.c:31-39` warns "DO NOT REUSE THESE IDs").
Before anything redistributable: claim a project PID under 0x1209
(a `0x2000+` number, not the reserved `0xxx`/`1xxx` ranges) via the
pid.codes pull-request process (public source + OSS licence
required, https://pid.codes/howto/).

## 2. Device descriptor (18 bytes)

USB 2.0 §9.6.1 layout (`ch9.h:296-314`, `USB_DT_DEVICE_SIZE`=18).
Hex: `12 01 00 02 EF 02 01 40 09 12 01 00 00 01 01 02 03 01`

| Off | Field | Sz | Value | Wire | Citation |
|---:|---|---:|---|---|---|
| 0 | `bLength` | 1 | 18 | `12` | USB 2.0 §9.6.1 |
| 1 | `bDescriptorType` | 1 | DEVICE (1) | `01` | USB 2.0 Table 9-5; `ch9.h:241` |
| 2 | `bcdUSB` | 2 | 0x0200 (USB 2.0) | `00 02` | HS/FS DWC3 gadget; SS would be 0x0300+BOS (§6.3) |
| 4 | `bDeviceClass` | 1 | **0xEF** Misc. | `EF` | IAD ECN strong recommendation, §2.1; usb.org defined-class-codes (EFh = Miscellaneous) |
| 5 | `bDeviceSubClass` | 1 | **0x02** | `02` | IAD triple EF/02/01, device-descriptor only (usb.org class codes) |
| 6 | `bDeviceProtocol` | 1 | **0x01** | `01` | same triple (IAD ECN) |
| 7 | `bMaxPacketSize0` | 1 | 64 | `40` | USB 2.0 §9.6.1; legal at FS and HS |
| 8 | `idVendor` | 2 | 0x1209 | `09 12` | §1 |
| 10 | `idProduct` | 2 | 0x0001 | `01 00` | §1 |
| 12 | `bcdDevice` | 2 | 0x0100 (v1.00) | `00 01` | prototype release, arbitrary |
| 14 | `iManufacturer` | 1 | 1 | `01` | §8 string 1 |
| 15 | `iProduct` | 1 | 2 | `02` | §8 string 2 |
| 16 | `iSerialNumber` | 1 | 3 | `03` | §8 string 3 (test placeholder; see warning there) |
| 17 | `bNumConfigurations` | 1 | 1 | `01` | USB 2.0 §9.6.1 |

### 2.1 Device-class presentation variants (offsets 4–6 only)

Primary (bytes `EF 02 01`) follows the IAD ECN. Two other widely
used presentations enumerate identically on Linux/Windows hosts;
if first hardware tests show a host quirk, change only these
three bytes, in this order:

| Variant | Bytes 4–6 | When |
|---|---|---|
| **A. IAD multi-interface (primary)** | `EF 02 01` | IAD ECN: devices using IAD should use the multi-interface function class codes in the device descriptor so older OSes can identify them for a driver upgrade (`iad-ecn.txt:204-216`); EF/02/01 triple is device-only (usb.org class codes) |
| B. CDC device-level | `02 00 00` | CDC 1.2 Table 8 (device-level CDC: class 02h, subclass/protocol "unused" 00h); Linux `g-serial.c:295` does exactly this with `f_acm` |
| C. Per-interface | `00 00 00` | `bDeviceClass`=0 means class defined per-interface; common Linux composite default |

CDC 1.2 §3.3: a device either identifies at device level with the
CDC class code **or** shall employ the IAD mechanism — variant A
takes the IAD branch, so the union descriptor (§4.5) plus IAD (§3.2)
are both present, which is also what modern Windows expects
(usbccgp parent + usbser child per IAD).

## 3. Configuration descriptor + Interface Association

### 3.1 Configuration descriptor (9 bytes)

USB 2.0 §9.6.3 / `ch9.h:358-377`. Hex (identity in both speeds):
`09 02 4B 00 01 01 00 80 FA`

| Off | Field | Sz | Value | Wire | Citation |
|---:|---|---:|---|---|---|
| 0 | `bLength` | 1 | 9 | `09` | |
| 1 | `bDescriptorType` | 1 | CONFIGURATION (2) | `02` | `07` when served as OTHER_SPEED_CONFIG (§7.2) |
| 2 | `wTotalLength` | 2 | **75** (0x004B) | `4B 00` | = 9 + 8+9+5+5+4+5+7+9+7+7 (§7.1 offsets) |
| 4 | `bNumInterfaces` | 1 | 2 | `02` | ctrl+data |
| 5 | `bConfigurationValue` | 1 | 1 | `01` | value host sends in SET_CONFIGURATION |
| 6 | `iConfiguration` | 1 | 0 (none) | `00` | no config string; optional string 7 if wanted (§8) |
| 7 | `bmAttributes` | 1 | 0x80 | `80` | D7 must be 1 (`ch9.h:373`); D6 self-powered=0 (bus-powered presentation), D5 wakeup=0 |
| 8 | `bMaxPower` | 1 | 250 | `FA` | units 2 mA ⇒ 500 mA max draw (HS and FS-configured ceiling) |

### 3.2 Interface Association Descriptor (8 bytes)

USB 2.0 IAD ECN Table 9-Z (`iad-ecn.txt:166-200`); struct
`ch9.h:809-821`. Hex: `08 0B 00 02 02 02 01 06`
(= `len type first count 02 02 01 iFunction`). Must precede the
associated interface descriptors; associated numbers contiguous
(IAD ECN §9.X.Y).

| Off | Field | Sz | Value | Wire | Citation |
|---:|---|---:|---|---|---|
| 0 | `bLength` | 1 | 8 | `08` | |
| 1 | `bDescriptorType` | 1 | INTERFACE_ASSOCIATION (0x0B) | `0B` | `ch9.h:252` |
| 2 | `bFirstInterface` | 1 | `IF_CTRL` (0) | `00` | = ctrl `bInterfaceNumber` |
| 3 | `bInterfaceCount` | 1 | 2 | `02` | ctrl+data; Linux `f_acm.c:93` |
| 4 | `bFunctionClass` | 1 | 0x02 COMM | `02` | CDC120 Table 3 (`02h` Communications Interface Class); `f_acm.c:94` |
| 5 | `bFunctionSubClass` | 1 | 0x02 ACM | `02` | CDC120 Table 4 (`02h` Abstract Control Model); `uapi-cdc.h:15`; `f_acm.c:95` |
| 6 | `bFunctionProtocol` | 1 | 0x01 V.250 | `01` | CDC120 Table 5 (`01h` ITU-T V.250 AT); Linux default `f_acm.c:888` |
| 7 | `iFunction` | 1 | 6 | `06` | §8 string 6; `f_acm.c:632` patches same field |

ECN preference: IAD function triple = first associated interface's
triple (`iad-ecn.txt:163-165`) — holds here. Protocol 0x01 vs 0x00:
Linux `f_acm` defaults to V.25ter (1); CDC120 §4.4 says use 00h
when no protocol is required. Primary = 01 (Linux/host-driver
parity for a plain serial function); flip offsets 6 here and in
§4.1 together to use 00.

## 4. Control (Communications) interface + functional descriptors

### 4.1 Interface descriptor (9 bytes)

USB 2.0 §9.6.4 / `ch9.h:401-414`, field values constrained by
CDC120 Table 9. Hex: `09 04 00 00 01 02 02 01 04`

| Off | Field | Sz | Value | Wire | Citation |
|---:|---|---:|---|---|---|
| 0 | `bLength` | 1 | 9 | `09` | |
| 1 | `bDescriptorType` | 1 | INTERFACE (4) | `04` | |
| 2 | `bInterfaceNumber` | 1 | 0 (`IF_CTRL`) | `00` | |
| 3 | `bAlternateSetting` | 1 | 0 | `00` | only alt 0 exists |
| 4 | `bNumEndpoints` | 1 | **1** | `01` | notification EP only; **0** in no-notify variant (§7.3) |
| 5 | `bInterfaceClass` | 1 | 0x02 | `02` | CDC120 Table 3 |
| 6 | `bInterfaceSubClass` | 1 | 0x02 ACM | `02` | CDC120 Table 4 |
| 7 | `bInterfaceProtocol` | 1 | 0x01 | `01` | §3.2 note |
| 8 | `iInterface` | 1 | 4 | `04` | §8 string 4 |

Management element is EP0 (§9 requests); notification element is
the interrupt-IN endpoint in §6.1. CDC120 §3.4.1: only the
management element is required.

### 4.2 Header Functional Descriptor (5 bytes)

Common functional format: CDC120 Table 11/12 (`bDescriptorType`
= CS_INTERFACE 0x24). Header: CDC120 §5.2.3.1 Table 15; struct
`uapi-cdc.h:63-69`. Must be the **first** functional descriptor
(CDC120 §5.2: "The first functional descriptor returned… shall be
a header functional descriptor"). Hex: `05 24 00 20 01`

| Off | Field | Sz | Value | Wire | Citation |
|---:|---|---:|---|---|---|
| 0 | `bFunctionLength` | 1 | 5 | `05` | |
| 1 | `bDescriptorType` | 1 | CS_INTERFACE | `24` | CDC120 Table 12 |
| 2 | `bDescriptorSubtype` | 1 | 0x00 Header | `00` | CDC120 Table 13; `uapi-cdc.h:46` |
| 3 | `bcdCDC` | 2 | **0x0120** | `20 01` | CDC 1.2 release in BCD (CDC120 Table 15). Linux uses 0x0110 (`f_acm.c:127` → bytes `10 01`); CDC120's own sample Table 18 also shows 0110h. Hosts do not branch on this; 0120 is the spec-true value for a 1.2 implementation |

### 4.3 Call Management Functional Descriptor (5 bytes)

PSTN120 §5.3.1 Table 3; struct `uapi-cdc.h:72-82`.
Hex: `05 24 01 00 01`

| Off | Field | Sz | Value | Wire | Citation |
|---:|---|---:|---|---|---|
| 0 | `bFunctionLength` | 1 | 5 | `05` | |
| 1 | `bDescriptorType` | 1 | CS_INTERFACE | `24` | |
| 2 | `bDescriptorSubtype` | 1 | 0x01 Call Mgmt | `01` | CDC120 Table 13; `uapi-cdc.h:47` |
| 3 | `bmCapabilities` | 1 | **0x00** | `00` | D0=0 device does not handle call management itself; D1 then ignored and must be 0 (PSTN120 Table 3) — a serial console has no "call". Linux: `f_acm.c:135` `bmCapabilities = 0` |
| 4 | `bDataInterface` | 1 | `IF_DATA` (1) | `01` | PSTN120 Table 3; patched by Linux to data if# (`f_acm.c:651`) |

Do **not** copy CDC120 Table 18's sample value 0x03 here: that
sample is a modem handling its own call management (D0) multiplexed
over the data interface (D1) — semantics a console does not have.

### 4.4 ACM Functional Descriptor (4 bytes)

PSTN120 §5.3.2 Table 4; struct `uapi-cdc.h:85-91`, capability bits
`uapi-cdc.h:95-98`. Hex: `04 24 02 06`

| Off | Field | Sz | Value | Wire | Citation |
|---:|---|---:|---|---|---|
| 0 | `bFunctionLength` | 1 | 4 | `04` | |
| 1 | `bDescriptorType` | 1 | CS_INTERFACE | `24` | |
| 2 | `bDescriptorSubtype` | 1 | 0x02 ACM | `02` | CDC120 Table 13; `uapi-cdc.h:48` |
| 3 | `bmCapabilities` | 1 | **0x06** | `06` | D1\|D2 (PSTN120 Table 4): line-coding/control-line **+ SerialState** combo (D1) and SendBreak (D2); D0 comm-feature=0, D3 network-connection=0 (§9 implements exactly D1+D2). Linux advertises only D1 (`USB_CDC_CAP_LINE`, `f_acm.c:143`) although it implements SendBreak (`f_acm.c:390`) — under-advertisement; `06` is the spec-true byte. If SendBreak is dropped (§9.4), use `02` |

### 4.5 Union Functional Descriptor (5 bytes)

CDC120 §5.2.3.2 Table 16 (1.2 field names `bControlInterface` /
`bSubordinateInterface0`; struct `uapi-cdc.h:101-111` uses the
older master/slave names, same bytes).
Hex: `05 24 06 00 01`

| Off | Field | Sz | Value | Wire | Citation |
|---:|---|---:|---|---|---|
| 0 | `bFunctionLength` | 1 | 5 | `05` | |
| 1 | `bDescriptorType` | 1 | CS_INTERFACE | `24` | |
| 2 | `bDescriptorSubtype` | 1 | 0x06 Union | `06` | CDC120 Table 13; `uapi-cdc.h:49` |
| 3 | `bControlInterface` | 1 | `IF_CTRL` (0) | `00` | master/controlling interface of the union |
| 4 | `bSubordinateInterface0` | 1 | `IF_DATA` (1) | `01` | first (only) subordinate |

Order note: order below follows Linux `acm_hs_function[]`
(`f_acm.c:217-229`): header, call-mgmt, ACM, union. CDC120
Table 18's modem sample orders header, ACM, union, call-mgmt.
Functional descriptors are subtype-tagged and hosts scan them;
only header-first is normative.

## 5. Data interface descriptor (9 bytes)

USB 2.0 §9.6.4; values per CDC120 Table 10.
Hex: `09 04 01 00 02 0A 00 00 05`

| Off | Field | Sz | Value | Wire | Citation |
|---:|---|---:|---|---|---|
| 0 | `bLength` | 1 | 9 | `09` | |
| 1 | `bDescriptorType` | 1 | INTERFACE (4) | `04` | |
| 2 | `bInterfaceNumber` | 1 | 1 (`IF_DATA`) | `01` | |
| 3 | `bAlternateSetting` | 1 | 0 | `00` | no empty alt-1 (unlike some CDC devices) |
| 4 | `bNumEndpoints` | 1 | 2 | `02` | bulk IN + bulk OUT |
| 5 | `bInterfaceClass` | 1 | 0x0A CDC-Data | `0A` | CDC120 Table 6; `ch9.h:331`; `f_acm.c:117` |
| 6 | `bInterfaceSubClass` | 1 | 0x00 | `00` | CDC120 §4.6/Table 10 ("currently unused… 00h") |
| 7 | `bInterfaceProtocol` | 1 | 0x00 | `00` | CDC120 Table 7 (no protocol required) |
| 8 | `iInterface` | 1 | 5 | `05` | §8 string 5 |

No class-specific descriptors on the data interface (CDC120
§5.2.3: "the Data Class does not [define class-specific
descriptor information]").

## 6. Endpoint descriptors (7 bytes each)

USB 2.0 §9.6.6 / `ch9.h:419-434` (`USB_DT_ENDPOINT_SIZE`=7):
`[0]=07 [1]=05 [2]=address [3]=attributes [4..5]=wMaxPacketSize LE [6]=bInterval`.
Direction bit: `0x80` = IN (device→host), `0x00` = OUT
(`ch9.h:47-48`). Transfer types: bulk=2, interrupt=3
(`ch9.h:447-448`).

### 6.1 Notification EP — interrupt IN (optional element, included)

CDC120 §3.4.1: the notification element is **optional** ("Only
the management element is required for a complete Communications
Class interface"). Decision: **include it** (Linux parity), so
SerialState notifications (§10) work. Payload is fixed 10 bytes
(8-byte CDC notification header + 2-byte UART bitmap, §10) —
`f_acm.c:82-83` (`GS_NOTIFY_MAXPACKET 10`).

| Speed | Hex | `wMaxPacketSize` | `bInterval` | Citation |
|---|---|---|---|---|
| HS | `07 05 81 03 0A 00 09` | 10 | 9 ⇒ 2⁸×125 µs = 32 ms | `f_acm.c:194-201`; interval macro `composite.h:56` |
| FS | `07 05 81 03 0A 00 20` | 10 | 32 ⇒ 32×1 ms frames | `f_acm.c:156-163` |

HS interval derivation: `USB_MS_TO_HS_INTERVAL(32)` =
`ilog2(32·1000/125)+1 = ilog2(256)+1 = 9` (`composite.h:56`);
HS interrupt period is 2^(bInterval−1) microframes (125 µs).
Address `81` = IN|EP1 (template choice †).

### 6.2 Bulk IN / OUT (data interface)

| EP | HS hex | FS hex | `wMaxPacketSize` | `bInterval` |
|---|---|---|---|---|
| Bulk IN `0x82` | `07 05 82 02 00 02 00` | `07 05 82 02 40 00 00` | HS 512 / FS 64 | 0 (ignored, bulk) |
| Bulk OUT `0x02` | `07 05 02 02 00 02 00` | `07 05 02 02 40 00 00` | HS 512 / FS 64 | 0 |

Citations: HS 512 explicit in Linux (`f_acm.c:203-215`). FS:
Linux leaves `wMaxPacketSize`=0 in the struct (`f_acm.c:165-177`)
and the gadget core patches it at bind time from endpoint
capabilities — a static byte template must spell out **64**, the
largest legal FS bulk packet. Zero-length-packet/short-packet
handling on these pipes is controller/driver behaviour, not
descriptor data (out of scope here).

### 6.3 SuperSpeed note (deferred, not templated)

Linux SS variant (`f_acm.c:231-265`): bulk MPS 1024 + a 6-byte SS
Endpoint Companion (`06 30 00 00 00 00` = len, type 0x30
`USB_DT_SS_ENDPOINT_COMP` (`ch9.h:272`), `bMaxBurst`=0,
`bmAttributes`=0, `wBytesPerInterval`=0) after **each** bulk EP,
reusing the HS-form notify descriptor. SS also requires a BOS
descriptor set and `bcdUSB`=0x0300. None of that is provided here:
SS on taimen is deferred behind the QMP work
(`research/qmp-usb3-plan.md`), and a half-SS descriptor set would
be worse than none.

## 7. Assembled configuration descriptor

Order: config, IAD, ctrl-iface, header, call-mgmt, ACM, union,
notify-EP, data-iface, bulk-IN, bulk-OUT (Linux `acm_hs_function[]`
order, `f_acm.c:217-229`, with the config descriptor in front).

### 7.1 HS primary (75 bytes, `wTotalLength`=0x004B)

```
09 02 4b 00 01 01 00 80 fa   config (9)
08 0b 00 02 02 02 01 06      IAD (8)                    off 9
09 04 00 00 01 02 02 01 04   ctrl iface (9)             off 17
05 24 00 20 01               header (5)                 off 26
05 24 01 00 01               call mgmt (5)              off 31
04 24 02 06                  ACM (4)                    off 36
05 24 06 00 01               union (5)                  off 40
07 05 81 03 0a 00 09         notify EP HS (7)           off 45
09 04 01 00 02 0a 00 00 05   data iface (9)             off 52
07 05 82 02 00 02 00         bulk IN HS (7)             off 61
07 05 02 02 00 02 00         bulk OUT HS (7)            off 68
```

### 7.2 FS deltas (same 75 bytes otherwise)

- Config offset 51 (notify `bInterval`): `09` → `20` (32).
- Bulk-IN MPS bytes (offsets 65–66): `00 02` → `40 00`. Bulk-OUT
  MPS bytes (offsets 72–73): `00 02` → `40 00`.
- When an HS-capable device is serving the FS configuration to an
  HS host (device-qualifier flow), the config descriptor type byte
  (offset 1) is `07` OTHER_SPEED_CONFIG instead of `02` (`ch9.h:247`);
  the byte templates above are otherwise unchanged. Whether/when
  the gadget core presents an other-speed config (and a device
  qualifier descriptor) is core behaviour, not ACM data.

### 7.3 No-notification variant (68 bytes)

Delete the 7 notify-EP bytes (offsets 45–51), set §4.1
`bNumEndpoints` (config offset 21) `01`→`00`, `wTotalLength`
`4B 00`→`44 00` (68). Everything else unchanged. Consequences:
no SerialState/SendBreak reporting (§10 impossible); EP0 requests
in §9.1–9.3 still work; hosts bind on EP0+bulk alone (this is how
many minimal CDC devices ship). ACM `bmCapabilities` D1 strictly
names the "…and the notification Serial_State" combination
(PSTN120 Table 4), so a no-notify build advertising `06` is
imprecise — Linux nevertheless ships notify-capable `f_acm` only.
Primary recommendation remains §7.1.

## 8. String descriptors

USB 2.0 §9.6.7 (`ch9.h:383-396`): `bLength`=2+2·chars,
`bDescriptorType`=3 (STRING), then UTF-16LE code units; max 126
chars (`ch9.h:381`). Index 0 is the LangID list, not a string.

| Idx | Used by | Text | bLen | Hex (wire) |
|---:|---|---|---:|---|
| 0 | LangID | (list: en-US only) | 4 | `04 03 09 04` |
| 1 | `iManufacturer` | `taimen OpenBSD` (14 ch) | 30 (`1E`) | `1E 03 74 00 61 00 69 00 6D 00 65 00 6E 00 20 00 4F 00 70 00 65 00 6E 00 42 00 53 00 44 00` |
| 2 | `iProduct` | `taimen CDC ACM Console` (22 ch) | 46 (`2E`) | `2E 03 74 00 61 00 69 00 6D 00 65 00 6E 00 20 00 43 00 44 00 43 00 20 00 41 00 43 00 4D 00 20 00 43 00 6F 00 6E 00 73 00 6F 00 6C 00 65 00` |
| 3 | `iSerialNumber` | `taimen0001` (10 ch) — **test placeholder** | 22 (`16`) | `16 03 74 00 61 00 69 00 6D 00 65 00 6E 00 30 00 30 00 30 00 31 00` |
| 4 | ctrl `iInterface` | `CDC Abstract Control Model (ACM)` (32 ch) | 66 (`42`) | `42 03 43 00 44 00 43 00 20 00 41 00 62 00 73 00 74 00 72 00 61 00 63 00 74 00 20 00 43 00 6F 00 6E 00 74 00 72 00 6F 00 6C 00 20 00 4D 00 6F 00 64 00 65 00 6C 00 20 00 28 00 41 00 43 00 4D 00 29 00` |
| 5 | data `iInterface` | `CDC ACM Data` (12 ch) | 26 (`1A`) | `1A 03 43 00 44 00 43 00 20 00 41 00 43 00 4D 00 20 00 44 00 61 00 74 00 61 00` |
| 6 | IAD `iFunction` | `CDC Serial` (10 ch) | 22 (`16`) | `16 03 43 00 44 00 43 00 20 00 53 00 65 00 72 00 69 00 61 00 6C 00` |

LangID word 0x0409 en-US (Linux gadget strings likewise
`f_acm.c:282`; serial strings `f_acm.c:274-278` — texts for
indices 4–6 are byte-identical to Linux's, indices differ because
Linux allocates string IDs dynamically after device strings).
Index 3 warning: never reuse a stock Android/USB serial; if this
string is later derived from device-unique data it becomes a
device identifier — keep it a fixed non-secret placeholder for
prototypes, and redact serials in logs (repo safety rules).
`iConfiguration`=0: no config string (optional index 7, e.g.
`CDC ACM config`, if a future implementer wants one).

## 9. EP0 class requests (control interface = management element)

All ACM requests: `bmRequestType` = class(0x20)|interface(0x01)
plus direction (OUT `0x21`, IN `0xA1` — PSTN120 §6.3 tables print
these as binary `00100001`/`10100001`), `wIndex` = `IF_CTRL` in
the low byte (high byte 0). Wrong `wIndex` ⇒ STALL, for every row
(Linux checks `w_index != acm->ctrl_id` in each case,
`f_acm.c:353-396`). Request codes: CDC120 Table 19 / PSTN120
Table 13; `uapi-cdc.h:239-242`.

### 9.1 SET_LINE_CODING (0x20) — OUT, wLength=7, data = line coding

PSTN120 §6.3.10. `wValue`=0, `wLength` must equal 7 else STALL
(`f_acm.c:355-357`). Action: store the 7 bytes verbatim as the
current coding (Linux `acm_complete_set_line_coding` stores, does
not program hardware — hosts use this for virtual/console ports).
Hardware-programming policy for a qcuartdm-backed port is the
driver's decision; descriptor-pack requirement is only
store-and-report (see §11 note on baud).

Line Coding Structure (7 bytes; PSTN120 Table 17 §6.3.11;
`uapi-cdc.h:261-276`):

| Off | Field | Sz | Values |
|---:|---|---:|---|
| 0 | `dwDTERate` | 4 | bits/sec, LE32 |
| 4 | `bCharFormat` | 1 | 0=1 stop bit, 1=1.5, 2=2 |
| 5 | `bParityType` | 1 | 0 none, 1 odd, 2 even, 3 mark, 4 space |
| 6 | `bDataBits` | 1 | 5, 6, 7, 8, or 16 |

### 9.2 GET_LINE_CODING (0x21) — IN, returns stored coding

PSTN120 §6.3.11. `wValue`=0. Return `min(wLength,7)` bytes of the
stored coding (`f_acm.c:370-372`). Initial stored value before
any SET (primary template — this repo's console is 115200n8,
`research/usb-c-serial.md:187-198`):

```
00 C2 01 00 00 00 08     115200 bps (0x0001C200 LE), format 0 (1 stop), parity 0 (none), 8 data bits
```

(9600-8-N-1 would be `80 25 00 00 00 00 08`.) Do **not** copy
Linux `u_serial`'s allocation default: `u_serial.c:1292-1295`
sets `bCharFormat=8` and `bDataBits=USB_CDC_1_STOP_BITS` (=0) —
the two fields are swapped, yielding invalid stop-bits=8,
data-bits=0 on the wire. Linux hosts tolerate it only because
they SET_LINE_CODING right after open.

### 9.3 SET_CONTROL_LINE_STATE (0x22) — OUT, no data

PSTN120 §6.3.12 Table 18; bitmap `uapi-cdc.h:279-280`:
`wValue` D0=DTR (V.24 108/2, "DTE present"), D1=RTS (V.24 105,
carrier control; ignored in full duplex), D15..D2 reserved 0.
`wLength`=0. Action: store handshake bits (`f_acm.c:387`), ACK
with empty status stage. Recommendation: **do not gate bulk data
on DTR** — a kernel debug console must emit output before any
host terminal opens and sets DTR. (Linux flags the same choice:
`f_acm.c:383-386` FIXME notes data flow is *not* gated on DTR.)

### 9.4 SEND_BREAK (0x23) — OUT, no data (implements ACM D2)

PSTN120 §6.3.13: `wValue` = break duration ms; `0xFFFF` = break
until a SEND_BREAK with `wValue`=0. Action: assert the SerialState
BREAK bit and emit a SerialState notification (§10) if the notify
EP exists; clear on 0/timeout per driver policy
(Linux `acm_send_break`, `f_acm.c:390-396,594-606`).
Include this row iff ACM `bmCapabilities` D2 is set (§4.4).

### 9.5 Everything else class-specific ⇒ STALL

- `SEND_ENCAPSULATED_COMMAND` (0x00) / `GET_ENCAPSULATED_RESPONSE`
  (0x01): PSTN120 Table 11 lists them "Required" for the ACM
  profile (modem AT-command tunnelling), but Linux `f_acm`
  stalls both (`f_acm.c:345-348`: "we don't handle any, and
  respond to them by stalling") and plain serial hosts never
  send them. STALL is the interoperable choice.
- `SET/GET/CLEAR_COMM_FEATURE` (0x02/0x03/0x04): not advertised
  (ACM D0=0, §4.4) ⇒ STALL.
- PSTN telephony requests (aux-line, hook, pulse, ringer, dial,
  line-parms, …): "inappropriate for an Abstract Control Model
  and would generate a STALL" (PSTN120 §6.2.2). STALL.
- Interface requests with `wIndex` ≠ `IF_CTRL` (e.g. addressed to
  the data interface), and SET_INTERFACE to alt ≠ 0: STALL/reject
  at the gadget-core layer.

Boundary: standard chapter-9 requests (GET_DESCRIPTOR for
device/config/string, SET_CONFIGURATION, GET_STATUS, feature
clear/set, GET_INTERFACE, …) are the gadget core's job, below
this ACM layer — Linux likewise splits them ("composite driver
infrastructure handles everything except CDC class messages",
`f_acm.c:342-343`).

## 10. Notification endpoint payload: SerialState

Format: 8-byte CDC notification header + variable data (CDC120
§3.4.1); struct `uapi-cdc.h:305-311`. Only notification this
function sends: SERIAL_STATE = 0x20 (CDC120 Table 20; PSTN120
Table 30/§6.5.4). Header `bmRequestType`=0xA1 (IN|class|interface,
device→host, PSTN120 §6.5.4 table).

Template (10 bytes = notify MPS, §6.1):

```
A1 20 00 00 <IF_CTRL> 00 02 00 <bitmap LE16>
off: 0=bmRequestType 1=bNotificationType 2..3=wValue(0) 4..5=wIndex(IF_CTRL) 6..7=wLength(2) 8..9=data
```

UART State Bitmap (PSTN120 Table 31 §6.5.4; `uapi-cdc.h:314-320`):
D0 `bRxCarrier` (DCD), D1 `bTxCarrier` (DSR), D2 `bBreak`,
D3 `bRingSignal`, D4 `bFraming`, D5 `bParity`, D6 `bOverRun`,
D15..D7 reserved 0.

| Event | Bitmap | Packet bytes (IF_CTRL=0) |
|---|---|---|
| port open (host tty opened) | DCD\|DSR = 0x0003 | `A1 20 00 00 00 00 02 00 03 00` |
| port close | 0x0000 | `A1 20 00 00 00 00 02 00 00 00` |
| break asserted (§9.4) | D2 = 0x0004 | `A1 20 00 00 00 00 02 00 04 00` |

Open/close semantics mirror Linux (`acm_connect` sets
DSR|DCD `f_acm.c:582`; `acm_disconnect` clears them `:590`).
SerialState is edge-like ("used like a real interrupt status
register… another notification will not be generated until there
is a state change", PSTN120 §6.5.4): send on change only, one
outstanding notification request at a time. Absent notify EP
(§7.3): never sent; hosts still bind (§7.3).

## 11. Cross-check vs Linux `f_acm.c` — deliberate divergences

| # | This pack | Linux | Why |
|---|---|---|---|
| 1 | `bcdCDC`=0x0120 (§4.2) | 0x0110 (`f_acm.c:127`) | 0120 is the CDC 1.2 release value (Table 15); hosts don't branch on it |
| 2 | ACM caps `06` (§4.4) | `02` CAP_LINE only (`f_acm.c:143`) | pack advertises implemented SendBreak (D2); Linux under-advertises |
| 3 | Device class `EF 02 01` (§2.1A) | `g-serial.c:295` = `02 00 00`; composite default `00 00 00` | IAD ECN recommendation; fallbacks documented §2.1 |
| 4 | FS bulk MPS explicit 64 (§6.2) | struct 0, patched at bind (`f_acm.c:165-177`) | static byte array has no bind-time patcher |
| 5 | Initial coding 115200-8-N-1 (§9.2) | zero-init in `f_acm`, then swapped-field default `u_serial.c:1292-1295` | do not copy the swap bug; 115200n8 matches this repo's console |
| 6 | Protocol 01 | 01 (`f_acm.c:888`) | identical; 00 alternative noted (§3.2) |
| 7 | Header/call-mgmt/union bytes, notify MPS 10, 32 ms→HS 9, HS bulk 512, SS 1024+companion (§6.3) | identical (`f_acm.c:87-265`) | — |
| 8 | String texts idx 4–6 | identical texts, dynamic indices (`f_acm.c:274-278`) | fixed indices suit a single-function static device |
| 9 | Config `bmAttributes`/`bMaxPower` fixed `80`/`FA` | gadget core patches VBUS draw | static template must be explicit |

Baud-programming caution for the implementer (from
`research/c10-baud.md`): today only B115200 firmware-pass is
proven on the qcuartdm path; a SET_LINE_CODING for other rates
that blindly reprograms the UARTDM prescaler can garble the
console. Store-and-report (§9.1) keeps the USB layer correct
regardless of that driver policy.

## 12. UNKNOWNs / first-hardware checks

- Windows `usbser` binding with primary device class `EF 02 01`
  (§2.1A): expected to work via IAD (modern CDC presentation);
  fallback order B→C costs 3 bytes if a host quirk appears.
- Endpoint numbers `81/82/02` (†): DWC3 gadget allocation in the
  new driver may choose different logical numbers; only
  `bEndpointAddress` bytes change.
- Whether hosts tolerate the no-notify variant (§7.3) on every
  OS: Linux/macOS yes in practice; primary build avoids the
  question by including the EP.
- `wMaxPacketSize` 10 for notify: exactly fits SerialState;
  a future larger notification would need an MPS bump.

## Appendix — verification (recomputed, Python 3 stdlib)

Script asserted, over the byte strings in §§2–10: every
descriptor's `bLength` equals its actual length; config body
8+9+5+5+4+5+7+9+7+7=66, +9 config = **75** = `wTotalLength`;
device descriptor = 18; each string `bLength` = 2+2·chars and
UTF-16LE hex matches; HS interval: `ilog2(256)+1=9`, period
2⁸·125 µs = 32 ms; line-coding initial `115200` = 0x0001C200 →
`00 C2 01 00`; SerialState packets are 10 bytes; assembled §7.1
hex re-parsed descriptor-by-descriptor at offsets
0/9/17/26/31/36/40/45/52/61/68 totals 75. All checks passed.

## Appendix — fetch provenance (2026-12-20)

Specs (usb.org document library):

- `CDC1.2_WMC1.1_012011_0.zip` (4,004,006 B, sha256 `25dd732a…bcd`)
  containing `CDC120_with_Errata_and_ECN_through_Apr_3_2025.pdf`
  (CDC 1.2 + errata/ECN, cited as CDC120) and `PSTN120.pdf`
  (PSTN subclass 1.2, 2007-02-09, cited as PSTN120).
- `usb_20_20250603.zip` (14,489,344 B, sha256 `5fe9c53c…692`)
  containing `InterfaceAssociationDescriptor_ecn.pdf` (cited as
  IAD ECN, Table 9-Z).
- usb.org "Defined Class Codes" page: EFh Miscellaneous;
  02h/01h IAD triple, device-descriptor only.

Linux (fetched via googlesource `kernel/common` android-mainline
TEXT endpoint — raw.githubusercontent.com returned HTTP 429 for
headers on retry; `f_acm.c` descriptor sections were also read
from torvalds/master the same day and agree):

| File | Bytes | SHA-256 (prefix) |
|---|---:|---|
| `drivers/usb/gadget/function/f_acm.c` | 25813 | `976f3d8c…` |
| `include/uapi/linux/usb/cdc.h` | 13495 | `59508aa8…` |
| `include/uapi/linux/usb/ch9.h` | 41079 | `56ac7890…` |
| `include/linux/usb/composite.h` | 25197 | `6269b274…` |
| `drivers/usb/gadget/function/u_serial.c` | 39437 | `3f22d0b0…` |
| `drivers/usb/gadget/legacy/serial.c` (g-serial) | 7982 | `13738c99…` |

(Line numbers above refer to these fetched copies.)
pid.codes: `/1209/`, `/1209/0001/`, `/howto/`, `/faq/`
(fetched 2026-12-20). Repo context: `research/qmp-usb3-plan.md`,
`research/usb-host-plan.md`, `research/usb-c-serial.md`,
`research/c10-baud.md`, `research/c12-openbsd-usbdev.md`.
