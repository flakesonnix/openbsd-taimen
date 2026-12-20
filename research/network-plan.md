# Network bring-up plan — USB-Ethernet first (Task C.9)

Read-only plan; only this file is produced. Scope: **USB-Ethernet only.
Explicitly NOT WiFi** — WCN3990 (SNOC ath10k-class + HCI-UART) stays M6
(`docs/bringup-roadmap.md:114`, `docs/driver-matrix.md:32-33` USB row is
the M4 work this plan depends on; WiFi rows are later).
Sources: OpenBSD 8.0 tree at `/tmp/opencode_a1/src/sys` (`OpenBSD8_0`,
`sys/sys/param.h`), in-repo TAIMEN config and research notes. All 8.0
`file:line` cites below are against that tree unless prefixed `kernel/`,
`research/` or `docs/`.

## 1. USB-Ethernet drivers in OpenBSD 8.0 arm64 GENERIC — verified

`sys/dev/usb/files.usb` only *defines* devices; a driver is compiled
in only if the kernel config has its device line. GENERIC arm64
(`sys/arch/arm64/conf/GENERIC`) selects all of these:

| driver | GENERIC line | files.usb | chip(s) | verdict |
|---|---|---|---|---|
| `aue` | `:531` | `:222-224` (`if_aue.c`) | ADMtek AN986 Pegasus / AN8511 Pegasus II, 10/100 | present, legacy — fallback only if a Pegasus dongle is on hand |
| `axe` | `:533` | `:228-230` (`if_axe.c`) | ASIX AX88172 / AX88772 family (`if_axe.c:52,139-143`), 10/100 USB2 | present — cheap fallback, plenty for ssh/install |
| `axen` | `:534` | `:234-236` (`if_axen.c`) | ASIX AX88178a / AX88179 / AX88179a (`if_axen.c:20-21,73-78`), GbE USB3 | **present — primary target** |
| `ure` | `:546` | `:294-296` (`if_ure.c`) | Realtek RTL8152 / RTL8153 / RTL8153B (`if_ure.c:74-131,203-205`), GbE USB2/USB3 | **present — co-primary / alternate** |
| `cue` `:535`, `kue` `:536`, `smsc` `:537`, `cdce` `:538`, `urndis` `:539`, `udav` `:542`, `mos` `:543`, `mue` `:544`, `url` `:545`, `upl`/`ugl` `:540-541` (host-to-host) | listed | `:238-292` region | CATC EL1201A, Kawasaki KL5KUSB101B, SMSC LAN95xx, CDC Ethernet, RNDIS, Davicom DM9601, MOSCHIP MCS7x30, Microchip LAN75xx/78xx, Realtek RTL8150L | present in GENERIC; not buy targets (obsolete/niche). `cdce`/`urndis` are phone-tethering-style classes, irrelevant when taimen is the host |
| `udl` | `:580` | `:43-45` | DisplayLink DL-120/160 **display** (`device udl: wsemuldisplaydev, rasops16, edid`; `udl.c:20`) | **NOT Ethernet — exclude.** Present in GENERIC as `udl* at uhub?  # DisplayLink USB displays` + `wsdisplay* at udl?` |

Also in `files.usb` but **not** in arm64 GENERIC.conf (grep-verified):
`uaq` (Aquantia AQC111, `files.usb:299-301`) — compiled only if a
`uaq* at uhub?` line is added by hand; not a buy target for this plan.

MII PHYs for the ASIX/Realtek parts are in GENERIC too (`ukphy* at mii?`
`:590`, `urlphy* at mii?` `:591`, `rgephy* at mii?` `:588`).

Pick: **`axen` (AX88179-class dongle) primary, `ure` (RTL8153-class)
alternate, `axe` (AX88172) acceptable fallback.** Decide by dongle on
hand; check the exact USB vendor/product against
`if_axen.c`/`if_ure.c` tables *before* buying (§4). Both primary
drivers are `ether, ifnet, mii, ifmedia` devices (`files.usb:234,294`).

## 2. What TAIMEN trims today, and the exact lines to add back

TAIMEN (and TAIMENRD) are RAMDISK-style standalone configs with **no
USB at all**: header `kernel/TAIMEN:26-28` ("no DWC3/xHCI USB host
(qcdwusb/xhci trimmed)"), Qualcomm block comment `:118-121` ("Trimmed:
… qcdwusb USB host …"), stage-2 TODO #4 `:39-40` ("DWC3 host + QUSB2/QMP
PHYs; USB networking shell"). Pseudo-devices are trimmed to
`loop/rd/bio` only (`kernel/TAIMEN:150-152`).

Add-back set (verbatim GENERIC/RAMDISK lines; placement follows
GENERIC order — FDT controllers with the FDT block, Qualcomm glue in
the Qualcomm block, USB stack after the PCI bridges, before
pseudo-devices). This is the *config* delta only; see §3 for the
match/PHY gaps that config alone does not fix.

```config
# --- new options ---
option		USBVERBOSE	# GENERIC:27; bring-up diagnostics, drop when size matters

# --- FDT DWC3 host (with the pciecam block, cf. GENERIC:99) ---
xhci*		at fdt?		# xhci_fdt: files.fdt:248-249, matches snps,dwc3 (see §3)

# --- Qualcomm DWC3 glue (Qualcomm block, cf. GENERIC:359) ---
qcdwusb*	at fdt?		# files.fdt:743-745; matches "qcom,dwc3" ONLY (see §3)

# --- USB stack (cf. GENERIC:460,468-469) ---
usb*		at xhci?
uhub*		at usb?
uhub*		at uhub?

# --- chosen Ethernet (pick axen and/or ure; axe as fallback) ---
axen*		at uhub?	# "ASIX Electronics AX88179 USB Ethernet"
ure*		at uhub?	# "Realtek RTL8152 based adapters"
axe*		at uhub?	# optional fallback, cheap insurance while testing dongles
ukphy*		at mii?		# GENERIC:590, unknown-PHY fallback for axen/ure

# --- emergency USB keyboard (serial remains primary console) ---
uhidev*		at uhub?	# GENERIC:509 / RAMDISK:365
ukbd*		at uhidev?	# GENERIC:518 / RAMDISK:366
wskbd*		at ukbd? mux 1	# GENERIC:519 / RAMDISK:367

# --- pseudo-devices (extend the loop/rd/bio block) ---
pseudo-device	bpfilter 1	# RAMDISK:435; dhclient/tcpdump need BPF
pseudo-device	pty 16		# sys/conf/GENERIC:77; sshd interactive sessions
pseudo-device	wsmux		2	# RAMDISK:440; required by wskbd mux above
# pseudo-device	hotplug	1	# GENERIC:649; optional, only if hot-plug testing wanted
```

Notes:

- `INET6` is already in TAIMEN (`kernel/TAIMEN:61`); IPv4 needs no new
  option. No `pf` needed for this plan.
- Cold-plug first (adapter+dongle attached before boot) so `hotplug`
  is not required for NET0–NET2.
- Size: stock 8.0 `bsd.rd` already carries this whole set
  (`sys/arch/arm64/conf/RAMDISK` USB section) and fits ~19.9 MiB;
  TAIMEN+subset should fit `MINIROOTSIZE=24576` (`kernel/TAIMEN:56`),
  but re-verify the built ELF span ≤ 64 MiB shim block and mr.fs size
  after `config` (contract in `research/shim-ramdisk-layout.md` §1).
  QEMU regression must stay green: with no DWC3 node on `virt`, the
  new lines are inert there.

## 3. Load-bearing gaps config does not fix (read before NET0)

1. **DT match chain (wrapper).** Taimen DT: `/soc/ssusb@a800000` under
   a `qcom,dwc-usb3-msm` wrapper, child `/soc/ssusb@a800000/dwc3@a800000`
   with `snps,dwc3` (`research/taimen-dtb.md:149`; status-less = ok,
   `:262`). OpenBSD `qcdwusb_match` matches **only** `"qcom,dwc3"`
   (`sys/dev/fdt/qcdwusb.c:52`); its attach is what makes simplebus
   enumerate the `dwc3@` child (`qcdwusb.c:59-65`). `xhci_fdt_match`
   matches `"snps,dwc3"`/`"qcom,snps-dwc3"`/… (`xhci_fdt.c:74-88`).
   But simplebus presents only direct children and does not recurse
   into an unmatched node (`sys/arch/arm64/dev/simplebus.c:183-195,262`
   `config_found_sm` per node). So on the stock DT the chain breaks
   at the wrapper unless the wrapper's compatible gains
   `"qcom,dwc3"`. Linux's 8998 glue compat is
   `qcom,msm8998-dwc3`/`qcom,dwc3` (`research/linux-references.md:40`)
   — neither equals `qcom,dwc-usb3-msm` **[VERIFY exact wrapper
   compatible strings from the DTB dump at implementation time]**.
   Cheapest fix: patch the runtime DTB compatible list (shim-side,
   like the other DT fixes) to add `"qcom,dwc3"` as fallback on
   `ssusb@a800000`. Alternative: kernel patch extending
   `qcdwusb_match` — note as upstream candidate, not NET0 blocker.
   Prior in-repo verdict agrees: PARTIAL match, providers missing
   (`research/upstream-openbsd.md:81,107`).
2. **Clocks/PHY/rails.** `qcdwusb_attach` calls
   `power_domain_enable`/`clock_enable_all`/`reset_deassert_all` on
   the wrapper (`qcdwusb.c:59-63`); `xhci_fdt_attach` does the same
   plus `vbus-supply` regulator enable (`xhci_fdt.c:140-160`).
   MSM8998 has no GCC clock provider and no QUSB2/QMP PHY driver in
   8.0 (`docs/driver-matrix.md:32-33`; GLINK-RPM rails are the M4
   critical path, `:27-28`), and `xhci_init_phys` handles only
   fsl/samsung/nop PHYs (`xhci_fdt.c:381-389` table) — no qcom entry.
   NET0 therefore relies on the **ABL-left state** (DWC3 clocks/PHY
   left running by the bootloader, same assumption class as the
   UARTDM baud assumption in `kernel/TAIMEN:22-24`; DTBO frags 92–94
   touch qusb/qmp init-seq props, `research/taimen-dtb.md:258-262`).
   If `xhci0` probes but enumeration times out, that is the
   GCC+PHY+RPM milestone speaking, not a config error.
3. **Host role.** Once probed, `xhci_snps_init` forces DWC3 host
   direction itself (`USB3_GCTL_PRTCAPDIR_HOST`, `xhci_fdt.c:327-337`)
   — no gadget code needed or wanted. Electrically the phone still
   must see a USB-C *accessory/host* presentation (§4): downstream
   wahoo forced `dr_mode="peripheral"`, HS-only
   (`research/linux-references.md:82-85`), so do not copy that DT.
   Expect USB2 high-speed in practice until the QMP USB3 PHY works;
   a USB3 dongle falling back to HS is fine (≥100 Mb/s target).

## 4. Cable / adapter buying criteria

- **Adapter:** USB-C male → USB-A female, explicitly USB-OTG/host
  rated, data-capable (not charge-only), USB 3.x rated passive.
  **Acceptance test before any kernel work:** on stock Android, plug
  adapter + known-good ether dongle into the phone and confirm
  enumeration + link LED. If Android won't host it, the adapter's
  CC presentation is wrong — swap adapter, don't debug the kernel.
- **Dongle chip:** AX88179/AX88179A (`axen`) or RTL8153/RTL8153B
  (`ure`); AX88172 (`axe`) OK as fallback. Before buying, match the
  exact vendor/product IDs in `if_axen.c:73-78` / `if_ure.c:74-131`
  (many rebadged IDs listed; an unlisted new revision = no match).
  Avoid no-name "USB-C to Ethernet" pucks with unknown silicon, and
  avoid DisplayLink docks (`udl` is a display, §1).
- **Power:** direct adapter→dongle, no unpowered hub, no extra
  devices for NET0–NET2. Bus-powered dongles draw from the phone
  battery; short test sessions on battery ≥50%. Charging-while-host
  needs a PD pass-through hub — defer until NET2 passes; a dumb OTG
  adapter cannot charge and host simultaneously.
- **Cabling:** short (<1 m) adapter/dongle leads; Cat5e+ straight
  Ethernet to P53/switch (auto-MDIX makes crossover a non-issue).
  Direct phone↔P53 cable is the NET1 topology (§5); a switch/router
  port is the DHCP topology.

## 5. Bring-up sequence (serial console stays primary throughout)

Topology used below: direct cable, P53 NIC static `192.168.42.1/24`,
taimen `192.168.42.2/24`. Substitute the real interface name
(`axen0`/`ure0`/`axe0` as found at NET0) everywhere.

NET1 first uses a **static** address (isolates link/PHY from
DHCP/BPF), DHCP second:

```sh
# on taimen, serial console, after NET0 passes:
ifconfig axen0 up
ifconfig axen0 inet 192.168.42.2 netmask 255.255.255.0
route add default 192.168.42.1        # only if traffic must leave the p2p link
ping 192.168.42.1

# DHCP variant (needs a DHCP server on the segment: router, or dnsmasq/dhcpd on P53):
ifconfig axen0 up
dhclient axen0
# verify: ifconfig axen0 shows inet; lease in /var/db/dhclient.leases.axen0
```

Persistence once a real root exists (UFS/USB rootfs; on the rd
miniroot these files are ephemeral and the commands above are run
by hand each boot):

```sh
# /etc/myname:  taimen
# /etc/hostname.axen0:   (static form)
inet 192.168.42.2 255.255.255.0 NONE
# — or DHCP form, single line:
dhcp
# /etc/rc.conf.local:
sshd_flags=""
mdnsd_flags=""        # see §6
```

sshd enable sequence (NET2):

```sh
# on taimen:
ls /var/empty                     # privsep dir from base sets; mkdir -p if absent on rd root
/usr/sbin/sshd -t                 # config test (after keys exist on persistent root)
ssh-keygen -A                     # generate /etc/ssh/ssh_host_* if missing
echo 'sshd_flags=""' >> /etc/rc.conf.local   # or: rcctl enable sshd
/usr/sbin/sshd                    # immediate start for the rd-root test boot
sshd -T | grep -i permitrootlogin # know the policy before first login attempt
ssh-keygen -lf /etc/ssh/ssh_host_ed25519.pub  # record fingerprint; verify on P53 at first connect
```

First login credentials: install the P53 public key into taimen's
`~/.ssh/authorized_keys` over the serial console (or password auth
for the bench test, then disable). Serial console remains the
fallback if ssh locks us out — never disable it for NET2.

## 6. Hostname / `taimen.local` — plan both paths

`/etc/myname = taimen` is the hostname; `taimen.local` is only a
name-resolution convenience and must not become a single point of
failure. Plan both, in this order:

1. **`/etc/hosts` on P53 (authoritative, do first):**
   `192.168.42.2  taimen taimen.local` — works on any P53 OS, no
   services needed. Verify: `ssh taimen` and `ping taimen.local`.
2. **mDNS (convenience, add second):** on taimen,
   `rcctl enable mdnsd` (8.0 base daemon; advertises
   `<hostname>.local` on the Ethernet link). On P53, `.local`
   resolves only if its resolver listens to mDNS (e.g. avahi on
   Linux; on OpenBSD a DNS proxy such as replyd in front of mdnsd)
   **[VERIFY against P53's actual OS/services]**. If either side
   lacks it, path 1 carries the day; ssh to the bare IP
   `192.168.42.2` is the final fallback and is what NET2 is judged on.

Caveat: mDNS is link-local multicast — it works on the direct
cable and on a flat switch segment, not across routers. Fine here.

## 7. Milestone ladder

| milestone | pass criterion | notes |
|---|---|---|
| **NET0** | Serial boot log shows the chain `qcdwusb0 → xhci0 → usb0 → uhub0 → axen0` (or `ure0`/`axe0`), `mii0`/`ukphy0` attached, and `ifconfig` lists the ether with a MAC | Needs §2 config + §3.1 DT compatible fix; adapter cold-plugged; §4 Android acceptance done. Failure modes: no `qcdwusb0` = wrapper match (§3.1); `xhci0` probe but no enumeration = clocks/PHY/role (§3.2/3.3) |
| **NET1** | Link up both ends on the direct cable; `ping 192.168.42.1` from taimen and reverse ping from P53, static IPs | Then repeat with DHCP (`dhclient axen0`, server on segment) as NET1-DHCP |
| **NET2** | `ssh` from P53 to taimen by IP, key auth, host fingerprint verified against the serial-console fingerprint; serial console still works | §5 sshd sequence; `/etc/hosts` entry added on P53 |
| NET3 (stretch) | Persistence: reboot on real root with `hostname.<if>` + `rc.conf.local` (sshd, mdnsd) brings ssh back unaided; `ssh taimen.local` works via §6 path 2 or path 1 | Only meaningful once a persistent rootfs exists (UFS/USB, M5) |

Exit criteria for the ladder: each milestone is a serial-log /
`ifconfig` / `ping` / `ssh` observation, recorded verbatim. No
milestone requires WiFi, display, or a second dongle.

## 8. Open verifies flagged for implementation

- **[VERIFY]** exact `compatible` list of `/soc/ssusb@a800000` in the
  runtime DTB (§3.1) before choosing DT-patch vs match-patch.
- **[VERIFY]** ABL leaves DWC3 clocks + QUSB2 PHY running after
  `fastboot boot` (§3.2) — NET0 enumeration is the test.
- **[VERIFY]** P53 OS/resolver for `.local` (§6 path 2).
- **[VERIFY]** built TAIMENRD+USB kernel/mr.fs still fit
  `MINIROOTSIZE` and the 64 MiB shim block (§2 notes).
