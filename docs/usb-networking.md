# USB networking (CDC ECM) — plan, NOT implemented yet

> **Honest status: NOT implemented.** `kernel/qcdwc3dev.c` today is
> CDC ACM only (`DV_TTY`, no `ifnet`, no ECM descriptors, no
> packet-filter handling). ACM first: it gives a visible console
> while debugging. ECM reuses the same DWC3 peripheral core and
> bulk/TRB plumbing afterwards. Full research:
> `research/c12-usb-networking.md`.

## Why ECM first (and only ECM, for now)

| | ECM | NCM | RNDIS |
|---|---|---|---|
| Linux/NixOS host driver | `cdc_ether` (`=m`, autoload) | `cdc_ncm` (`=m`) | `rndis_host` (`=m`) |
| Data framing | raw Ethernet frame / bulk transfer | NTB16/32 + NDP table, 16 KiB blocks | 44 B packet-msg header / frame |
| Control requests | packet filter only (stub-able) | NTB params/format/size (mandatory) | encapsulated OID RPC state machine |
| OpenBSD host for cross-testing | `cdce` ✓ | none standalone | `urndis` ✓ |
| Verdict | **chosen** | defer (no gain at HS) | reject (Windows-oriented) |

ECM is *not* cheaper than ACM overall — both sit on the same DWC3
peripheral core, which dominates the work; the class delta is a few
hundred lines. Its advantages: no aggregation parsing, no OID
machine, and OpenBSD's in-tree host driver `if_cdce.c` is a mirror
image of the descriptors to present and of the `ifnet` attach tail
to copy (`arpcom`, `if_attach` + `ether_ifattach`, `ether_ioctl`
delegation, `if_start` → TX TRB).

Deferred/rejected, honestly: NCM buys nothing until SuperSpeed
(QMP deferred) and needs a flush timer so small ssh segments are
not held; RNDIS exists for Windows hosts and adds the largest
protocol risk over EP0 for zero benefit on a Linux host.

## ECM descriptor/ctrl sketch (target, not in tree)

IAD (2 interfaces) → control `02/06/00` with Header + Union +
Ethernet functional descriptor (`iMacAddress` string,
`wMaxSegmentSize` 1514) + interrupt-notify EP (MPS 16, 32 ms) →
data `0A/00/00`, **alt 0 = no endpoints, alt 1 = bulk IN + bulk
OUT**. The gadget core must implement `SET_INTERFACE` alt 0→1 =
activate bulk endpoints, alt 1→0/unconfigure = deactivate — the
current ACM driver has no `SET_INTERFACE` handling at all, and
`SET_CONFIGURATION 0` does no endpoint teardown; NET0 must add both.

Control: accept-and-mostly-ignore `SET_ETHERNET_PACKET_FILTER`
(class 0x43; record promiscuous/multicast bits, accept-all on this
p2p link). Notify EP: include the descriptor (cheap, some hosts
expect it); NETWORK_CONNECTION / SPEED_CHANGE notifications are
optional — `cdc_ether` tolerates a silent notify EP.

MAC: fixed locally-administered `02:77:00:00:00:02` in the
`iMacAddress` string (host interface becomes `enx027700000002`).
Do not use `cdce`'s `ether_fakeaddr()` fallback.

Data plane starting budget (tune on hardware): 2048 B RX/TX
buffers (≥ MTU 1500; host precedent `CDCE_BUFSZ` 1542), one frame
per TRB, actual length from TRB status, drop oversize — never
truncate. ZLP/short-packet termination when `len % 512 == 0`.
v1 copies mbufs into dedicated DMA buffers (no mbuf scatter-gather).
Expect ~200–350 Mb/s at HS in practice; ssh needs far less.

## Static IP plan (no DHCP, ever, on this link)

Point-to-point cable, exactly two hosts — DHCP solves nothing:

```
taimen (OpenBSD gadget ether):  192.168.77.2/24
Linux host (enx027700000002):   192.168.77.1/24
```

Device side, ephemeral rd-root form (run each boot) then
persistent once a real root exists:

```sh
ifconfig <if> up
ifconfig <if> inet 192.168.77.2 netmask 255.255.255.0
# no default route: leave unset
```

Persistent form: `/etc/hostname.<if>` with
`inet 192.168.77.2 255.255.255.0 NONE`. Host side: assign
`192.168.77.1/24`, mark the interface unmanaged/static in
NetworkManager (it will otherwise try DHCP), add
`192.168.77.2 taimen` to `/etc/hosts` at first success. mDNS is
optional garnish, never a dependency. Kernel config needs the
usual add-backs (`pseudo-device bpfilter 1`, `pty 16` for sshd
sessions) — absent from `TAIMEN{,RD}` today (only loop/rd/bio).

## sshd path — what transfers from `tools/vm/install-neofetch.sh`

That script is scoped to the QEMU VM ("never on a physical Pixel",
lines 4–9; guards check only root + `uname`, lines 109–112). Pieces:

**Apply (the sshd half, adapted by hand):**

- `ensure_host_keys`: `ssh-keygen -A` + fingerprint print (162–180).
- `ensure_sshd_enabled`: `rcctl enable sshd`, `sshd_flags` in
  `/etc/rc.conf.local` (182–207); with `AUTHORISE_ROOT=1`,
  `PermitRootLogin prohibit-password` in `sshd_config` (209–228).
- `restart_sshd`: `/usr/sbin/sshd -t` then `rcctl restart/start`
  (231–250).
- `ensure_user` (`taimen`, wheel, ksh; 257–270) and
  `ensure_authorised_key` with a **real** supplied key
  (`USER_PUBKEY_FILE`; 272–335). Root path: `AUTHORISE_ROOT=1`
  authorises the same key for root (384–388). Decide once —
  `ssh taimen@…` + `su`, or key-only `ssh root@…` — and log it.

**Do NOT apply on the phone:**

- The script verbatim (VM-only by design; running it is a deliberate
  lead adaptation, not a supported path).
- The neofetch half: `pkg_add neofetch` (351–364) + probe
  (366–375) needs network/DNS/package space an ephemeral rd root
  over a just-working gadget link does not have. It must never
  become a precondition for the link working — skip entirely.
- The generated placeholder keypair (309–324): throwaway-VM only.
  Always supply a real `USER_PUBKEY_FILE`.

**Caveats [VERIFY]:** (1) rd-root ephemerality — host keys,
`rc.conf.local`, `authorized_keys` vanish per reboot unless baked
into `mr.fs` (then identical every boot = shared bench secret) or
regenerated per boot (fingerprint changes; record and verify it on
the ACM/UART console each boot, never blanket-disable checking).
(2) Whether the staged `mr.fs` miniroot even contains `sshd`,
`rc.d/sshd`, `ssh-keygen`, and `/var/empty` (privsep refuses
without it) — the VM used full install sets.

## Milestones

| Step | Work | Exit criterion |
|---|---|---|
| NET0 | ECM function on the ACM DWC3 core: descriptors/MAC above, `SET_INTERFACE` alt 0/1 endpoint lifecycle, packet-filter stub, silent notify EP | Host `cdc_ether` binds, `enx027700000002` appears on plug; survives unplug/replug ×10 |
| NET1 | `ifnet` glue: TX from `if_snd` to TRBs, RX completion → mbuf/`ether_input`, `ether_ioctl` delegation, ZLP handling; static IPs above | `ping` both ways at 192.168.77.1/.2; small + 512-mult frames intact |
| NET2 | sshd path above (adapted pieces only) | `ssh` by IP works; **ACM console still reachable as fallback** |

Sequencing rule: ACM (done first, `docs/usb-cdc-acm.md`) stays the
fallback console while NET0–2 are debugged — never debug the only
console over the link being debugged. NCM/RNDIS only on a new
written requirement (measured HS throughput problem / Windows host).

## Open questions [VERIFY on hardware]

- DWC3 device-mode sequence on the `qcom,dwc3` wrapper; whether
  QUSB2 PHY `pd_enable` and wrapper clock/reset are mode-identical;
  ABL-left CC/VBUS-detect state; SMMU identity for device DMA.
- `cdc_ether` ZLP/short-packet behaviour at exactly 512/1024 B.
- Ring depths (budget above): ping-flood + bulk transfer decides.
- Bench host actually auto-loads `cdc_ether` (=m, modalias) and
  NetworkManager behaviour on the new `enx…` interface.
- ACM v0 holes inherited by NET0: polled-only events (no IRQ),
  no RX TRB arming yet, and the bulk-IN TRB ring (`sc_rings[1]`)
  not DMA-allocated in current `attach()` — see `usb-cdc-acm.md`.
