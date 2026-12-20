# C.9/C.10 config audit round 2 — TAIMEN / TAIMENRD early-1, pty, USB staging

Scope: read-only round-2 audit of `kernel/TAIMEN` (154 lines) vs
`kernel/TAIMENRD` (171 lines) as currently on disk (working tree vs HEAD
`3fa0308` C.8), for the C.9 GCC/TLMM + tty additions and the C.10 USB-host
staging. No config edits made (lead applies). Round 1 is
`research/c9-config-audit.md`; this file supersedes it where they disagree
(each correction flagged). Upstream tree: OpenBSD 8.0 at
`/tmp/opencode_a1/src/sys` (same sys.tar.gz as `kernel/TAIMEN:15`).
Host-local DT evidence: `/tmp/opencode/c9-hw/base.dts` (decompiled stock
base DTB, sha in `research/c9-hw-data.md:319`-area; line numbers below are
that file's).

## 0. State on disk (checked during audit)

- **C.9 device lines ALREADY LANDED in the working tree** (uncommitted,
  `git diff HEAD` = +2 lines in each file, nothing else in either config):

  ```text
  kernel/TAIMEN:122-123     qc8998gcc*	at fdt? early 1
                            qc8998tlmm*	at fdt? early 1
  kernel/TAIMENRD:139-140   (identical two lines)
  ```

  Immediately before `qcuartdm*` (`TAIMEN:124` / `TAIMENRD:141`), head of
  the Qualcomm block. §1 verdict: correct as-is; do not re-add, do not
  strip `early 1`, do not revert to round-1 names (next bullet).
- **Driver names changed since round 1.** Round 1 specified
  `qcgcc8998*`/`qctlmm8998*` (§1.3 there). Current drivers are
  `kernel/qc8998gcc.c` (588 lines, `qc8998gcc_cd = "qc8998gcc"`,
  `qc8998gcc_ca` no `with` suffix, `kernel/qc8998gcc.c:278,282`) and
  `kernel/qc8998tlmm.c` (691 lines, `qc8998tlmm_cd = "qc8998tlmm"`,
  `qc8998tlmm_fdt_ca` needs `with qc8998tlmm_fdt`,
  `kernel/qc8998tlmm.c:270,275`). Matches: GCC `qcom,gcc-msm8998` |
  `qcom,gcc-8998-v2` (`qc8998gcc.c:408-409`, i.e. both upstream and stock
  taimen spellings); TLMM only `qcom,msm8998-pinctrl`
  (`qc8998tlmm.c:399`). (Line numbers as of final check this round —
  parallel agents are still editing these files; cfdriver/cfattach
  names above are the stable anchors.) Patches 0002/0003 hunks already use the new names
  (`device qc8998gcc: fdt` + `attach qc8998gcc at fdt` +
  `file dev/fdt/qc8998gcc.c qc8998gcc`, 0002:79-81; TLMM `device
  qc8998tlmm` in `sys/conf/files` + `attach qc8998tlmm at fdt with
  qc8998tlmm_fdt` + `file dev/fdt/qc8998tlmm.c qc8998tlmm_fdt`,
  0003:81,94-95). Their preambles still say `qcgcc8998.c` /
  `qctlmm8998.c` (0002:19,23-25; 0003:9,15-18) — stale text, correct
  hunks; fix preambles at upstreaming time, not a config hazard.
  **Adding round-1 names `qcgcc8998*`/`qctlmm8998*` to TAIMEN now is an
  undefined-device config(8) error.** Neither driver has `#ifdef`s;
  no new `option` lines for GCC/TLMM.
- **tty wedge now exists** in `kernel/qcuartdm.c` (1296 lines): `DV_TTY`
  cfdriver (`:267-269`), `cdevsw qcuartdmdev = cdev_tty_init(3, …)`
  (`:256`), `cn_dev` filled from own major at attach (`:1220-1228`).
  Patches/0001 regenerated to match (0001:58 preamble "C.9 UPDATE …
  tty wedge (DV_TTY …)"), closing round-1-era H2 in `research/c9-review.md`.
- **`research/network-plan.md` NOW EXISTS** (269 lines; was absent in
  round 1). §2 there (lines 55-86) is the canonical C.10 USB line set;
  §3 of this audit reconciles it with `research/usb-host-plan.md` §5.
- Header comments in both configs are now stale (see §6.3): "No GCC
  clocks/resets, no TLMM …" (`TAIMEN:22-24` / `TAIMENRD:34-36`), TODO 2
  (`TAIMEN:34-36` / `TAIMENRD:46-48`), "qcuartdm is v0 polled early
  console only (no tty/IRQ/DMA yet)" (`TAIMEN:29` / `TAIMENRD:41`).
  Resets/GDSCs/RCG-parent-selection are still absent from GCC v0
  (`kernel/qc8998gcc.c:116-122`), so reword, don't delete wholesale.

## 1. `early 1` placement correctness — CORRECT, and load-bearing

### 1.1 What `early N` actually does (8.0 `simplebus.c`, verified)

`sys/arch/arm64/dev/simplebus.c:142-154,260-270` (8.0 tree):

```c
for (sc->sc_early = 2; sc->sc_early >= 0; sc->sc_early--)
	for (node = OF_child(sc->sc_node); node; node = OF_peer(node))
		simplebus_attach_node(self, node);
...
simplebus_submatch: if (cf->cf_loc[0] == sc->sc_early)
	return (*cf->cf_attach->ca_match)(...);
```

So per simple-bus node (`/soc`), autoconf runs **three passes in DT
child order**: pass `early 2`, then `early 1`, then plain (`loc[0]==0`).
Nodes attached in an early pass are recorded in `sc_early_nodes[64]`
(`simplebus_attach_node`, `:263-270`; `simplebusvar.h:34`) and skipped
in later passes (no double-attach). Consequences:

1. **File order in TAIMEN does not order provider-vs-consumer attach.**
   Only the `early` locator value does (then DT order within a pass).
   The current file position (providers immediately before `qcuartdm*`
   in the Qualcomm block) is readability/tie-breaking only — keep it,
   but it is not what makes C.9 correct.
2. Both providers are direct `/soc` children (gcc `/soc/qcom,gcc@100000`,
   TLMM `/soc/pinctrl@03400000`; `research/c9-hw-data.md:36,80`), as are
   the consumers (serial `/soc/serial@0c1b0000`, USB wrapper
   `/soc/ssusb@a800000`). The pass mechanism therefore applies directly;
   no nested-simplebus subtlety for C.9. (C.10: `qcdwusb` is itself a
   simplebus — `sys/dev/fdt/qcdwusb.c:61-65` calls
   `simplebus_attach()` — so `xhci` (plain) attaches in the nested
   pass-0 over its children, still after the `/soc` early providers.)
3. `sc_early_nodes[64]` cap: TAIMEN has ≤10 `early 1` lines
   (ampintc(si)/agintc(si) :90-93, pinctrl :104, psci :107, syscon :108,
   qc8998gcc/tlmm :122-123, qcmtx :133). Far under cap on either DT
   (QEMU virt matches ampintc/pl* subset only). No hazard.

### 1.2 Correction to round 1: DT order alone attaches the CONSUMER first

Round 1 (§1.3) claimed plain form works because "taimen DT node order
(gcc@0x100000, pinctrl@0x3400000 before serial@0xc1b0000) attaches
providers first". **That assumed address order; the actual FDT order is
the opposite.** Decompiled base DTB (`/tmp/opencode/c9-hw/base.dts`),
`/soc` child order by line: `serial@0c1b0000` :2017 <
`qcom,gcc@100000` :2532 < `ssusb@a800000` :4127 <
`pinctrl@03400000` :10059. DTBO frag106 flips serial status in place
(`research/taimen-dtb.md:200-201`); it does not move the node. So in a
plain-only config the single pass would attach `qcuartdm` **before**
both providers. Today that is masked twice over:

- `qcuartdm_attach` calls `pinctrl_byname(faa->fa_node, "default")`
  (`kernel/qcuartdm.c:1180`); with no TLMM registered yet,
  `pinctrl_byname` returns -1 (`ofw_pinctrl.c:93-96` no-provider path)
  and the consumer keeps ABL pin state — the exact degradation the
  TLMM header documents (`kernel/qc8998tlmm.c:159-163`: "If no TLMM
  provider is attached yet when a consumer calls pinctrl_byname() …
  the framework returns -1 and the consumer keeps ABL's pin state").
- `qcuartdm` still never calls `clock_enable*` (attach comment
  `kernel/qcuartdm.c:1172-1179`, now stale in its first reason — "no
  GCC provider upstream" — but the call is still absent), so GCC order
  is currently invisible.

With `early 1` on both providers, pass 1 registers
`clock_register()` (`kernel/qc8998gcc.c:463`) and
`gpio_controller_register()` + `pinctrl_register()`
(`kernel/qc8998tlmm.c:431,438`) **before any plain consumer attaches,
regardless of DT sibling order**. That is the correct, order-independent
property, and it is also the upstream idiom: every other SoC clock and
pinctrl/GPIO driver in 8.0 GENERIC/RAMDISK is `early 1`
(`qcgpio* at fdt? early 1` GENERIC:361/RAMDISK:273; `rkclock`/`amlclock`/
`bcmclock`/`imxccm`/`rkpinctrl` …), as are TAIMEN's own interrupt
controllers, generic `pinctrl*` (`TAIMEN:104`; that driver matches only
`pinctrl-single`/`pinconf-single`, `sys/dev/fdt/pinctrl.c:68-71` —
disjoint from `qcom,msm8998-pinctrl`, no claim conflict).

### 1.3 Order *between* the two providers: irrelevant in v0

Same pass (`early 1`), so GCC-vs-TLMM order = DT order (gcc :2532
before tlmm :10059). Neither consumes the other at attach: GCC attach
queries only its `xo` input (`clock_get_frequency(faa->fa_node, "xo")`,
`qc8998gcc.c:450`, falling back to 19.2 MHz `:451-452`; `xo` resolves
via fixed-clock/`ofw_clock` fallback, not via TLMM, and there is no
rpmcc line in TAIMEN today); TLMM attach maps registers and registers
GPIO/pinctrl, calling no clock API. `early 2` (used upstream only by
`aplpmgr`) is not needed. Do not add it.

### 1.4 Divergence vs patches 0002/0003 GENERIC hunks — lead's call, TAIMEN form wins

0002/0003 add *plain* `qc8998gcc* at fdt?` / `qc8998tlmm* at fdt?` to
upstream GENERIC (0002:66, 0003:69). GENERIC is not TAIMEN's parent
(both TAIMEN files are standalone, no `include`, `TAIMEN:13-15`), so
the two forms never coexist in one build — no duplication (§4.6).
But a GENERIC-built kernel would attach in DT order (consumer first,
§1.2). Recommendation: **keep `early 1` in TAIMEN/TAIMENRD; regenerate
the GENERIC hunks to `early 1` too** (or record the divergence in the
commit message). Do not "fix" TAIMEN down to plain for byte-consistency
with the patches.

### 1.5 Forward rule for C.10 (consumers stay plain)

`qcdwusb_attach` calls `power_domain_enable()` / `clock_enable_all()` /
`reset_deassert_all()` (`qcdwusb.c:61-63`); `xhci_fdt_attach` likewise
(`xhci_fdt.c:140-143`). USB lines in §3 are therefore **plain, never
`early 1`** — early USB would race GCC in pass 1 in DT order (gcc
:2532 < ssusb :4127 happens to win today, but that is the §1.2 luck
this audit just disproved for serial). Same rule already holds for
`qcuartdm*` (plain, `TAIMEN:124`).

## 2. `pseudo-device pty` — exact line staged with C.10, not needed by the tty wedge

Verified upstream facts (unchanged from round 1 §3, re-checked):

- No `option TTY` exists in 8.0 — adding one is a config(8) unknown-option
  error. TTY core (`kern/tty.c` etc.) is unconditional
  (`sys/conf/files:795-802`); only the pty line discipline is conditional
  (`pseudo-device pty: tty`, `files:583`; `file kern/tty_pty.c pty
  needs-count`, `files:797`).
- Verbatim precedent: `pseudo-device pty 16` (`sys/conf/GENERIC:77`,
  "initial number of pseudo-terminals"). Stock arm64 RAMDISK has **no**
  pty (installer runs on `/dev/console` via cn; RAMDISK:431-440
  loop/vlan/aggr/trunk/bpfilter/rd/bio/wsmux) — TAIMEN's current
  `loop/rd/bio` (`TAIMEN:152-154`) matches that spirit today.

What needs pty and what does not (round-2 update: the wedge exists now):

- **Not needed:** GCC/TLMM (providers, no tty), the qcuartdm tty wedge
  itself (`/dev/console` reaches it via `cn_dev` + own cdevsw major,
  `qcuartdm.c:1220-1228`; serial shell stdin/stdout need no pty), or
  single-user console work.
- **Needed:** C.10 NET2 — `sshd` interactive sessions
  (`research/network-plan.md:83,209-220`), plus tmux/script in the rd
  userspace. Count is the initial `needs-count` allocation, not a hard
  cap: `pty 16` is the GENERIC precedent; `pty 4` would suffice for a
  minimal rd. Recommend **16** (matches upstream verbatim, negligible
  text cost under SMALL_KERNEL; trim later only with size evidence).

**Exact line/placement (both files, add exactly once — see §4.3):**

```text
pseudo-device	pty	16
```

Anchor: immediately **after `pseudo-device bio 1`** — i.e. new last
pseudo line, `TAIMEN:155` / `TAIMENRD:172` after insertion (currently
`TAIMEN:154` / `TAIMENRD:171`). Tabs as shown match file style;
whitespace is not significant to config(8). Timing: land it with the
C.10 block (§3d), where `network-plan.md:83` already lists it. Landing
it in the C.9 commit instead is harmless but must then be *removed*
from the C.10 staged list — the §6 list accounts for it exactly once.

Link-safety constraint that bounds all trimming (unchanged):
patched `machdep` `consinit()` calls every `*_init_cons()` unconditionally
(8.0 `machdep.c:187-215` + `qcuartdm_init_cons()` from 0001:73-81).
Every one of `com*` (`TAIMEN:101`), `pluart*` (:106), `qcuartdm*` (:124),
`qcuart*` (:125), `amluart*` (:126), `cduart*` (:127), `exuart*` (:128),
`imxuart*` (:129), `mvuart*` (:130), `simplefb*` (:131) must keep its
config line forever, regardless of pty/USB work.

## 3. USB host lines for C.10 — staged set from `network-plan.md` §2 (exists)

Source of truth per task: `research/network-plan.md:55-86` (verbatim
GENERIC/RAMDISK lines). Reconciled against `research/usb-host-plan.md`
§5 (`:310-332`, copies the full GENERIC Ethernet zoo + `umass`/`ugen`)
and round-1 §4. Canonical staged set below = network-plan set
**plus `umass*`** (usb-host-plan:331-332 "keep `umass` — free storage
wins later"; RAMDISK:364; `sd*` already present `TAIMEN:83`),
**minus nothing** from network-plan, with `cdce`/`urndis`/`ugen`/zoo
explicitly excluded (rationale per line group). **Stage for C.10 —
do not land in the C.9 commit.**

### 3a. Option (bring-up only)

```text
option		USBVERBOSE
```

`GENERIC:27` / `RAMDISK:7` verbatim. Debug aid, not a requirement;
adds strings/text — include for NET0 bring-up, drop when size matters
(network-plan:57). Anchor: with the other `option` lines
(`TAIMEN:49-53` group, after `PCIVERBOSE`), both files. No other new
options: `INET6` already present (`TAIMEN:61`); IPv4 needs none; no `pf`.

### 3b. FDT controllers (plain — consumers of GCC, §1.5)

```text
xhci*		at fdt?		# GENERIC:99; xhci_fdt matches snps,dwc3 child
qcdwusb*	at fdt?		# GENERIC:359; files.fdt qcdwusb, matches qcom,dwc3 ONLY
```

Anchors: `xhci*` after `pci* at pciecam?` (`TAIMEN:98` / `TAIMENRD:115`,
mirrors GENERIC:99 neighbourhood); `qcdwusb*` in the Qualcomm block
immediately **before** `qc8998gcc*` (`TAIMEN:122` / `TAIMENRD:139`,
mirrors GENERIC:359-before-GCC order). Add **only** the `at fdt?`
variants: GENERIC's `xhci* at acpi?` (:71) and `xhci* at pci?` (:454)
are dead on taimen FDT boots and excluded (§4.4).

### 3c. USB stack + chosen Ethernet + emergency keyboard (after ppb block)

Anchor: after `pci* at ppb?` (`TAIMEN:149` / `TAIMENRD:166`), before
the pseudo-device block. Verbatim GENERIC/RAMDISK lines:

```text
usb*		at xhci?	# GENERIC:460 — ONLY xhci parent (not ohci/uhci/ehci)
uhub*		at usb?		# GENERIC:463
uhub*		at uhub?	# GENERIC:464 — distinct locator, required (§4.5)
axen*		at uhub?	# AX88179-class GbE — primary (network-plan §1)
ure*		at uhub?	# RTL8152/8153 GbE — co-primary/alternate
axe*		at uhub?	# AX88172 fallback, cheap insurance while testing
ukphy*		at mii?		# GENERIC:590 unknown-PHY fallback for axen/ure
umass*		at uhub?	# RAMDISK:364; storage (usb-host-plan addition)
uhidev*		at uhub?	# GENERIC:509/RAMDISK:365
ukbd*		at uhidev?	# GENERIC:518/RAMDISK:366
wskbd*		at ukbd? mux 1	# GENERIC:519/RAMDISK:367; needs wsmux (§3d)
```

Excluded deliberately: the rest of the GENERIC zoo (`aue/cue/kue/smsc/
mos/mue/url/udav/atu/wi/uath/…`, GENERIC:531-582) — network-plan §1
verdict is axen+ure primary, axe fallback; copying the zoo into a
SMALL_KERNEL rd buys nothing. `cdce`/`urndis` (round-1 §4, usb-host-plan
§5): excluded — CDC/RNDIS are device-side tethering classes, irrelevant
with taimen as host (network-plan:24); re-add only if phone-tethering
is ever wanted. `ugen*` (usb-host-plan:329): excluded — generic catch-all,
no NET0-NET3 use. `udl*`: DisplayLink **display**, not Ethernet
(network-plan:25) — never add for networking. Pick-one note from
network-plan stands: having all three of axen/ure/axe configured is
fine (unmatched drivers cost only text); buy by exact VID/PID in
`if_axen.c`/`if_ure.c` tables (network-plan §4).

### 3d. Pseudo-device additions (extend loop/rd/bio block)

```text
pseudo-device	bpfilter	1	# RAMDISK:435; dhclient/tcpdump need BPF
pseudo-device	pty	16	# §2 above; sshd sessions — add ONCE
pseudo-device	wsmux		2	# RAMDISK:440; required by wskbd mux (§3c)
```

Anchor: after `bio 1` (and after `pty` if §2 lands it in C.9 — then
`bpfilter`/`wsmux` follow it; final order in-file is cosmetic).
`hotplug` (GENERIC `pseudo-device hotplug 1`): optional, omit —
cold-plug first (network-plan:92-93) so NET0-NET2 need no hotplug.

### 3e. Prerequisites config alone does NOT fix (do not mistake §3b-c for NET0)

Staged ≠ sufficient. From network-plan §3 / usb-host-plan §1-4:

1. **DT match chain:** stock wrapper `ssusb@a800000` compat
   `qcom,dwc-usb3-msm` matches nothing (`qcdwusb_match` wants
   `qcom,dwc3` only, `qcdwusb.c:52`); simplebus does not descend into
   an unmatched node, so the `snps,dwc3` child (`xhci`) is never
   scanned. Needs the shim DT compatible patch (or a match patch)
   **before** NET0. Mid-audit update: parallel work has since produced
   `patches/0004-qcdwusb-compat.patch` (kernel-match fix, accepting
   `qcom,dwc-usb3-msm`) — if the lead takes 0004, the shim rewrite for
   the wrapper compatible is unnecessary (clock-ID rewriting may still
   be needed, see item 2).
2. **Clocks/resets/GDSC/PHY:** `qc8998gcc` today registers no resets or
   power domains (`kernel/qc8998gcc.c:116-122`, "reset_register() is
   never called") and has no USB branch clocks; no RPM rails are in
   config. (Mid-audit: untracked WIP `kernel/qcqusb2phy.c` (330 lines,
   matches `qcom,msm8998-qusb2-phy`/`qcom,qusb2phy-v2`) and
   `kernel/qcqmpusb3.c` (200 lines) have appeared in parallel, but
   neither has a TAIMEN config line or files.fdt entry yet — config-
   wise §3b-d above is unchanged, and any PHY driver line is a C.10
   follow-up for the lead/agent owning those files, plain (consumer
   of GCC clocks, §1.5), never `early 1`.) `power_domain_enable`/
   `clock_enable_all`/`reset_deassert_all` with no provider are silent
   no-ops (`ofw_clock.c`/`ofw_power.c` missing-provider paths) — NET0
   on stock DT relies on ABL-left state and may probe-but-not-enumerate.
3. **QEMU safety:** on `virt` there is no DWC3 node, so §3b-c are inert
   there (clean skip, regression-safe), same proof shape as GCC/TLMM.

## 4. Duplicate-line hazards — TAIMEN ↔ TAIMENRD (verified clean today)

### 4.1 Current state (re-verified this round)

```text
$ diff <(grep -v '^#' kernel/TAIMEN | grep -v '^$') \
       <(grep -v '^#' kernel/TAIMENRD | grep -v '^$')
21c21
< config		bsd	swap generic
---
> config		bsd	root on rd0a swap on rd0b
```

81 active lines each (round 1: 79; +2 qc lines, §0). That `config` line
is the **only** intended difference — matches both headers' "TAIMEN
verbatim plus…" claim (`TAIMENRD:14-16`). No exact-duplicate active
lines within either file today (`sort | uniq -d` empty on both).

### 4.2 Hazards when applying C.9/C.10

1. **Re-adding landed lines.** `qc8998gcc*`/`qc8998tlmm*` already exist
   (`TAIMEN:122-123`/`TAIMENRD:139-140`). A second copy is at best a
   redundant attachment attempt, at worst a config(8) duplicate error.
   Likewise the dead round-1 names (§0). Apply = verify presence, then
   move on; the C.9 config diff vs HEAD should stay exactly +2/file.
2. **One-file drift (main risk, unchanged).** Both files are standalone
   copies (no `include`); every device/option/pseudo line must land
   **identically in both**. §3 staged set = 17 lines × 2 files
   (1 option + 2 FDT + 11 stack + 3 pseudo, `pty` counted once).
   Missing one file silently diverges the QEMU-proven variant from the
   generic-root variant. Gate: §4.1 diff after every apply — expected
   output is exactly the `config`-line hunk above, nothing else.
3. **`pty` double-add.** `pty 16` appears in both the C.9 tty discussion
   (§2) and network-plan's C.10 block (`network-plan.md:83`). It is
   **one** line in **one** final position (after `bio 1`). Lead picks
   C.9-commit or C.10-commit once; §6 lists it once. Same discipline
   for `bpfilter`/`wsmux` (only in §3d).
4. **GENERIC wholesale copy.** GENERIC repeats names across parents by
   design: `xhci*` ×3 (acpi/fdt/pci), `usb*` ×4 (ohci/uhci/ehci/xhci),
   `wskbd*` ×6+. Copying all variants adds dead lines (and wrong-parent
   ones). §3 takes exactly one variant per device. Conversely —
5. **Required same-name pairs are NOT duplicates; do not dedupe:**
   `uhub* at usb?` + `uhub* at uhub?` (root hub + hubs), and the
   already-present `virtio* at fdt?`/`at pci?` (`TAIMEN:111-112`),
   `pci* at pciecam?`/`at ppb?` (`TAIMEN:98,149`). Distinct locators,
   both attach. Exact-line `uniq -d` (§4.1) correctly does not flag them.
6. **Standalone vs GENERIC-include duplication.** Patches 0002/0003's
   GENERIC lines + TAIMEN's lines live in different builds; neither
   duplicates the other. But adding `include "../../../conf/GENERIC"`
   to TAIMEN later would duplicate *everything* (options, mainbus,
   cpu0, all devices — config(8) error) and silently re-add DDB/
   DIAGNOSTIC/`pty 16` (§5). Keep standalone; the §5.3-style shared-
   fragment refactor from round 1 remains deferred (needs VM copy step
   + proof build; not C.9/C.10 scope).
7. **files.fdt `device` defined once.** GCC device in `files.fdt`
   (0002:79), TLMM device in `sys/conf/files` (0003:81). Do not add a
   second `device qc8998tlmm` to files.fdt (or vice versa) — config(8)
   keys on cfdriver name (`qc8998gcc`/`qc8998tlmm`), and tag must equal
   cfattach name (`qc8998gcc`, `qc8998tlmm_fdt`).

## 5. SMALL_KERNEL / SOCKET_SPLICE invariants — KEEP BOTH, verbatim positions

Re-verified current state (identical in both files):

| option | TAIMEN | TAIMENRD | stock 8.0 arm64 RAMDISK | `sys/conf/GENERIC` |
|---|---|---|---|---|
| `SMALL_KERNEL` | :50 | :67 | :8 present | — |
| `SOCKET_SPLICE` | :53 | :70 | **absent** | :45 present |
| `DDB` | absent (comment :17) | absent (comment :26) | absent | :6 (via include) |
| `DIAGNOSTIC` | absent | absent | absent | :9 (via include) |
| `NO_PROPOLICE`/`BOOT_CONFIG`/`RAMDISK_HOOKS`/`MINIROOTSIZE=24576` | :51,52,55,56 | :68,69,72,73 | same set | — |

- **SMALL_KERNEL — keep.** Effects in
  `sys/arch/arm64/conf/Makefile.arm64:93-99`: `-Oz`,
  `-mbranch-protection=none` (vs `bti`), `SORTR=cat`. It is the
  RAMDISK precedent and the baseline for every C.6-C.8 size/boot/shim
  comparison (64 MiB load block contract, `TAIMEN:18-19`). GCC/TLMM/tty
  do not interact with it. For C.10: the invariant is the *option*, not
  the size — §3 additions grow text, so re-verify built ELF span ≤
  64 MiB shim block after `config` (network-plan §2 notes, :94-100).
  `MINIROOTSIZE=24576` sizes the embedded rd image (12,582,912 B), not
  kernel text; unchanged by C.9, re-check only if mr.fs itself grows.
- **SOCKET_SPLICE — keep; do not "trim to verbatim RAMDISK"** (that
  would drop it; it comes from `sys/conf/GENERIC:45`). All splice code
  is `#ifdef SOCKET_SPLICE`-guarded in `kern/uipc_socket.c` (e.g.
  :120,258,434 in 8.0 tree), so the kernel configures either way; the
  repo records it as a required C.6 lead fix (`docs/boot-shim.md:166`:
  "drop `DDB`, add `SOCKET_SPLICE`, keep consinit-probed UARTs…").
  Treat as load-bearing until a lead build proves otherwise; removal
  is a separate experiment, not C.9/C.10 scope.
- **DDB stays absent** for the round-1 reasons: standalone configs
  (no GENERIC include pulling `sys/conf/GENERIC:6` DDB + DIAGNOSTIC +
  pf + ksyms…), and useless via the shim today (`esym == &end` ⇒ no
  symbol blob, `research/openbsd80-abi.md:234`). The §4.1 active-line
  diff is the mechanical guard: any future `include` or option drift
  shows up there immediately.
- Interaction to watch at C.10 only: `USBVERBOSE` (§3a) under
  SMALL_KERNEL is the one deliberate size spend; everything else in §3
  is device lines. If the span gate fails, drop `USBVERBOSE` first,
  then `axe` fallback, then `uhidev/ukbd/wskbd` — never §5 options.

## 6. Exact diff-ready line list for the lead

Tabs below match file style. "Both files" = identical insertion in
`kernel/TAIMEN` and `kernel/TAIMENRD` at the TAIMENRD anchor given.

### 6.1 C.9 — already in working tree, verify only (no new device lines)

```text
# TAIMEN:122-123 / TAIMENRD:139-140 — PRESENT, keep verbatim (early 1 per §1)
qc8998gcc*	at fdt? early 1
qc8998tlmm*	at fdt? early 1
```

Checks: `grep -c` each name = 1 per file; no `qcgcc8998`/`qctlmm8998`
lines anywhere in either config; `qcuartdm*` still plain, immediately
after the pair.

### 6.2 C.9 (optional, lead's choice) — pty now vs C.10

```text
# after `pseudo-device bio 1` (TAIMEN:154 / TAIMENRD:171), both files:
pseudo-device	pty	16
```

Recommendation: **defer to 6.3** (not needed by GCC/TLMM/tty, §2). If
taken now, delete it from 6.3. Never add twice.

### 6.3 C.10 staged block — apply TOGETHER in both files, at C.10 (not C.9)

```text
# (i) options group, after PCIVERBOSE (TAIMEN:49 / TAIMENRD:66):
option		USBVERBOSE

# (ii) after `pci* at pciecam?` (TAIMEN:98 / TAIMENRD:115):
xhci*		at fdt?

# (iii) Qualcomm block, immediately BEFORE qc8998gcc* (TAIMEN:122 / TAIMENRD:139):
qcdwusb*	at fdt?

# (iv) after `pci* at ppb?` (TAIMEN:149 / TAIMENRD:166), before pseudo-devices:
usb*		at xhci?
uhub*		at usb?
uhub*		at uhub?
axen*		at uhub?
ure*		at uhub?
axe*		at uhub?
ukphy*		at mii?
umass*		at uhub?
uhidev*		at uhub?
ukbd*		at uhidev?
wskbd*		at ukbd? mux 1

# (v) pseudo-device block, after `bio 1` (after pty if 6.2 taken):
pseudo-device	bpfilter	1
pseudo-device	pty	16
pseudo-device	wsmux		2
```

All of (ii)-(iv) plain — **no `early 1`** (§1.5). Prerequisites in
§3e (shim DT compatible patch, GCC USB branches/BCR/GDSC, QUSB2 PHY)
gate NET0, not the config apply itself.

### 6.4 Comment fixes for the same C.9 commit (both files, wording lead's)

- `TAIMEN:22-24` / `TAIMENRD:34-36`: delete "No GCC clocks/resets, no
  TLMM pinmux/GPIO driver:" → GCC/TLMM v0 present (`qc8998gcc`/
  `qc8998tlmm` lines); resets/GDSCs still absent (`qc8998gcc.c:116-122`);
  pins/baud still ABL-assumed until consumers call the providers
  (`qcuartdm.c:1172-1179` calls neither clock nor — beyond best-effort
  `pinctrl_byname` :1180 — reset).
- `TAIMEN:29` / `TAIMENRD:41`: "v0 polled early console only (no
  tty/IRQ/DMA yet)" → tty wedge + IRQ present (`DV_TTY`, cdevsw);
  DMA/BAM still TODO.
- TODO 1 (`TAIMEN:32-33`): tty wedge done; RX/TX IRQs done in wedge;
  DMA/BAM + files.fdt/consinit are patch-0001 items (landed with patch).
- TODO 2 (`TAIMEN:34-36`): GCC/TLMM item done as `qc8998gcc`/`qc8998tlmm`
  (not upstream `qcgcc`/`qcgpio`, correctly trimmed at :119-121);
  PM8998 GPIO-validation + qcspmi/qcpmic HW validation remain.
- Qualcomm-block comment (`TAIMEN:118-121`): add "qc8998gcc/qc8998tlmm
  NEW (below, early 1 — providers before plain consumers)" alongside
  the qcuartdm NEW note; keep "qcdwusb USB host trimmed" until C.10.

## 7. Lead verification checklist

- [ ] §4.1 active-line diff: only the `config` hunk. §4.2.1 greps clean.
- [ ] `config TAIMEN` + `config TAIMENRD` succeed in VM (patches
      0001+0002+0003 applied first; `patch` fuzz sequencing per
      `research/c9-review.md` H3 if GENERIC hunks conflict);
      `qc8998gcc.o`/`qc8998tlmm.o` present, no `qcgpio`/`qcgcc` objects.
- [ ] `SMALL_KERNEL` + `SOCKET_SPLICE` present, `DDB` absent, both files (§5).
- [ ] QEMU virt: unchanged boot, zero qc8998gcc/qc8998tlmm attach lines
      (no such nodes on virt — clean skip is the expected C.9 proof).
- [ ] HW (later): `qc8998gcc` clock provider registered before
      `qcuartdm` attach in dmesg (early pass 1 before plain pass 0,
      §1.1); `qc8998tlmm …: 150 gpios` (`qc8998tlmm.c:440` printf);
      `pinctrl_byname("default")` in qcuartdm attach now finds a
      provider even though serial precedes TLMM in DT order (§1.2).
- [ ] C.10 only: ELF span ≤ 64 MiB + `MINIROOTSIZE` re-check (§5);
      NET0 gate additionally needs §3e items — config-only "success"
      with no `qcdwusb0`/`xhci0` enumeration is the known §3e.1/3e.2
      failure shape, not a config error.

## Summary

1. **C.9 config is done in-tree and correct:** `qc8998gcc*`/`qc8998tlmm*`
   `at fdt? early 1` before plain `qcuartdm*`, both files. `early 1` is
   load-bearing (DT order puts serial first), not cosmetic — keep it,
   and fix the GENERIC patch hunks to match. Round-1 driver names are
   dead; do not re-add.
2. **pty:** exact line `pseudo-device pty 16` after `bio 1`, both
   files, **once**, staged with C.10/sshd (not needed by tty wedge,
   GCC, or TLMM). No `option TTY`.
3. **C.10 USB:** §6.3 block (network-plan §2 + `umass`), plain lines
   only, both files together, gated on shim-DT + GCC-USB + QUSB2-PHY
   prerequisites (§3e) for anything beyond inert-on-QEMU attach.
4. **Sync gate:** §4.1 diff must show only the `config` line, forever.
5. **Invariants:** `SMALL_KERNEL` + `SOCKET_SPLICE` stay; `DDB` stays
   out; no GENERIC `include`.
