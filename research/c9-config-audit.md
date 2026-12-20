# C.9 config audit — TAIMEN / TAIMENRD for GCC + TLMM (+ USB host later)

Scope: read-only audit of `kernel/TAIMEN` (152 lines) vs `kernel/TAIMENRD`
(169 lines) for adding the C.9 MSM8998 GCC/TLMM drivers, plus USB-host lines
for later. No config edits made (lead applies). Upstream references are the
OpenBSD 8.0 tree at `/tmp/opencode_a1/src/sys` (the same sys.tar.gz cited in
`kernel/TAIMEN:15`); repo file:line refs are to this checkout at audit time.

## 0. State on disk (checked during audit)

- G1/G2 drivers **are present**: `kernel/qcgcc8998.c` (359 lines, untracked)
  and `kernel/qctlmm8998.c` (609 lines, untracked). At audit start there was
  no patch beyond `patches/0001-qcuartdm-driver.patch`; during the audit the
  parallel agents created `patches/0002-qcgcc8998.patch` and
  `patches/0003-qctlmm8998.patch` (both `git apply --check`-verified by their
  authors against pristine 8.0, neither tree-built yet). Neither driver is
  referenced by `kernel/TAIMEN*` yet.
- `research/network-plan.md` **absent** (no such file in `research/`);
  §4 below is therefore generic 8.0 GENERIC/RAMDISK + `docs/driver-matrix.md`
  / `research/upstream-openbsd.md`, not a network plan.

## 1. Exact lines to add for qcgcc8998 / qctlmm8998

### 1.1 Names verified in the driver sources (not assumed)

| | G1 GCC | G2 TLMM |
|---|---|---|
| cfdriver | `qcgcc8998_cd = { NULL, "qcgcc8998", DV_DULL }` (`kernel/qcgcc8998.c:192`) | `qctlmm8998_cd = { NULL, "qctlmm8998", DV_DULL }` (`kernel/qctlmm8998.c:235`) |
| cfattach | `qcgcc8998_ca` (`kernel/qcgcc8998.c:188`) — **no `with` suffix** | `qctlmm8998_fdt_ca` (`kernel/qctlmm8998.c:230`) — **needs `with qctlmm8998_fdt`** |
| match | `qcom,gcc-msm8998` or `qcom,gcc-8998-v2` (`kernel/qcgcc8998.c:222`) | only `qcom,msm8998-pinctrl` (`kernel/qctlmm8998.c:317`) |
| provider calls | `clock_register()` (`kernel/qcgcc8998.c:277`) | `gpio_controller_register()` + `pinctrl_register()` (`kernel/qctlmm8998.c:349,356`) |

Neither file has any `#ifdef` conditional compilation, so no new `option`
lines are needed for either driver.

### 1.2 files.fdt lines (VM/upstream tree, via patches 0002/0003)

As shipped in the patches (authoritative over the slightly different
anticipations in the driver headers — see discrepancy note):

```text
# patches/0002-qcgcc8998.patch, after the qcdwusb block in sys/dev/fdt/files.fdt
device		qcgcc8998
attach		qcgcc8998 at fdt
file		dev/fdt/qcgcc8998.c	qcgcc8998

# patches/0003-qctlmm8998.patch, after the qcgpio block
device		qctlmm8998
attach		qctlmm8998 at fdt with qctlmm8998_fdt
file		dev/fdt/qctlmm8998.c	qctlmm8998_fdt
```

Discrepancy to resolve at apply time (harmless either way if consistent):
`kernel/qctlmm8998.c:144-148` anticipates installation as
`dev/fdt/qctlmm8998_fdt.c`, but `patches/0003` deliberately installs
`dev/fdt/qctlmm8998.c` tagged `qctlmm8998_fdt` (config(8) keys on the tag =
cfattach name `qctlmm8998_fdt_ca`, cf. upstream `qcgpio_fdt.c` tagged
`qcgpio`). If the lead applies 0003 as-is, use the patch form above; do not
mix basename/tag from the two forms — a `file` line naming a nonexistent
`qctlmm8998_fdt.c` fails the build. The G1 header
(`kernel/qcgcc8998.c:99-107`) and 0002 agree exactly.

### 1.3 TAIMEN / TAIMENRD config lines (identical in both files)

Recommended (add in **both** files, see §5):

```text
qcgcc8998*	at fdt? early 1
qctlmm8998*	at fdt? early 1
```

Placement: immediately **before** the `qcuartdm*` line — TAIMEN:122 /
TAIMENRD:139 — i.e. at the head of the Qualcomm block (TAIMEN:118-143 /
TAIMENRD:135-160), with the existing trimmed-devices comment updated (it
currently says "GENI qcuart/qciic/qcgpio … trimmed", TAIMEN:119-121).
Rationale: providers before their first consumer (qcuartdm) for readability
and attach-order tie-breaking; `early 1` does the real ordering work.

`early 1` divergence — deliberate, lead's call:
- Patches 0002/0003 add *plain* `qcgcc8998* at fdt?` / `qctlmm8998* at fdt?`
  to upstream GENERIC (0003 explicitly declines `early 1`, arguing TLMM must
  not "pre-empt qcgpio's early fdt slot" — but `early 1` is not exclusive:
  TAIMEN already has ampintc/agintc/pinctrl/psci/syscon/qcmtx all early 1).
- Every other SoC clock driver and pinctrl/GPIO driver in 8.0 GENERIC/RAMDISK
  is `early 1` (amlclock/rkclock/bcmclock/hiclock/mvclock/imxccm lines;
  `qcgpio* at fdt? early 1`, GENERIC:361, RAMDISK:273), and TAIMEN already
  carries `pinctrl* at fdt? early 1` (TAIMEN:104).
- Plain form still works today: taimen DT node order (gcc@0x100000,
  pinctrl@0x3400000 before serial@0xc1b0000) attaches providers first, and
  qcuartdm v0 calls neither provider at all (`kernel/qcuartdm.c:37-45`).
  `early 1` only matters once the tty wedge (§3) calls
  `clock_enable()`/`pinctrl_byname()` at attach time — qctlmm8998's header
  notes a late/absent provider returns -1 and the consumer keeps ABL pin
  state (`kernel/qctlmm8998.c:138-141`), so even then it degrades, not breaks.

If the lead wants byte-consistency with 0002/0003 GENERIC hunks, drop
`early 1` in both TAIMEN files; record the choice in the commit message.
Either way: do **not** add upstream `qcgcc*` (X1E80100-only, no 8998 match)
or `qcgpio*` (matches glymur/sc7280/sc8280xp/x1e80100 TLMMs only; dead
weight on taimen and on QEMU virt).

Comment updates the lead should make in the same edit (both files):
TAIMEN:22-24 / TAIMENRD:33-36 ("No GCC clocks/resets, no TLMM …") and TODO
item 2 (TAIMEN:34-36 / TAIMENRD:46-48) become false once these lines land;
resets/GDSCs are still absent (qcgcc8998 v0 scope, `kernel/qcgcc8998.c:91-97`),
so reword rather than delete.

## 2. Options interplay — SMALL_KERNEL / SOCKET_SPLICE / DDB

Verified current state (both files, identical):

| option | TAIMEN | TAIMENRD | stock 8.0 arm64 RAMDISK |
|---|---|---|---|
| `SMALL_KERNEL` | :50 present | :67 present | :8 present |
| `SOCKET_SPLICE` | :53 present | :70 present | **absent** (not in RAMDISK:6-10) |
| `DDB` | absent (comment only, :17) | absent (comment only, :26) | absent |
| `DIAGNOSTIC` | absent | absent | absent |
| `NO_PROPOLICE`, `BOOT_CONFIG`, `RAMDISK_HOOKS`, `MINIROOTSIZE=24576` | :51,52,55,56 | :68,69,72,73 | same set |

Lessons from the C.6 builds (`docs/boot-shim.md:165-166`: "drop `DDB`, add
`SOCKET_SPLICE`, keep consinit-probed UARTs+simplefb/wsdisplay"):

- **SMALL_KERNEL — keep.** RAMDISK precedent; effects are in
  `sys/arch/arm64/conf/Makefile.arm64:93-99` (`-Oz`,
  `-mbranch-protection=none` vs `bti`, `SORTR=cat`) plus header shrink guards.
  G1/G2 are unconditional small files, unaffected. Dropping it is not needed
  for GCC/TLMM and would invalidate every C.6–C.8 size/boot comparison.
- **SOCKET_SPLICE — keep, do not "trim to verbatim RAMDISK".** It comes from
  `sys/conf/GENERIC:45`, not arm64 RAMDISK; TAIMEN adds it deliberately as a
  C.6 lead fix. In 8.0 all splice code is `#ifdef SOCKET_SPLICE`-guarded in
  `kern/uipc_socket.c`, so the kernel configures either way — the repo
  records it as required by the C.6 build, with no deeper rationale written
  down. Treat as load-bearing until a lead build proves otherwise; removal
  is a separate experiment, not C.9 scope.
- **DDB — keep absent.** Absent *because* TAIMEN/TAIMENRD are standalone
  RAMDISK-style configs with no `include "../../../conf/GENERIC"`
  (TAIMEN:13-14). arm64 GENERIC includes it (`GENERIC:22`) and thereby pulls
  in `option DDB` (`sys/conf/GENERIC:6`) plus DIAGNOSTIC, pf, `pty 16`,
  ksyms, etc. Adding that include later would silently re-add all of it.
  DDB is also useless via the shim today: `esym == &end` ⇒ no symbol-table
  blob ⇒ `[ no symbol table formats found ]`
  (`research/openbsd80-abi.md:234`). Revisit only with a symtab-copying shim
  or a QEMU-only debug config.
- `MINIROOTSIZE=24576` unchanged for C.9: it sizes the embedded rd image
  (24576×512 B = 12,582,912 B, the C.8 mr.fs size, `docs/boot-shim.md:203`),
  not kernel text. GCC/TLMM growth does not affect it; re-check only if
  mr.fs itself grows.

## 3. tty: is anything missing for the future tty wedge?

**No `option TTY` exists in 8.0 — do not add one** (config(8) would reject
it as an unknown option). The tty core is unconditional:
`sys/conf/files:795-802` compiles `kern/tty.c`, `tty_conf.c`, `tty_subr.c`,
`tty_tty.c` for every kernel; only line disciplines / ptys are conditional
(`pseudo-device pty: tty`, files:583; `file kern/tty_pty.c pty needs-count`,
files:797).

Current pseudo-devices are minimal in both files: `loop 1`, `rd 1`, `bio 1`
(TAIMEN:150-152 / TAIMENRD:167-169). That matches stock arm64 RAMDISK
exactly in spirit — RAMDISK:431-440 also has **no `pty`** (loop/vlan/aggr/
trunk/bpfilter/rd/bio/wsmux; the installer runs on `/dev/console` via cn).
GENERIC gets ptys only through the conf/GENERIC include:
`pseudo-device pty 16` (`sys/conf/GENERIC:77`, "initial number of pseudo-terminals").

Conclusion for C.9:
- The qcuartdm tty wedge needs **driver work only** (cdevsw, IRQ handler,
  termios, `DV_DULL`→`DV_TTY`, cn_dev — TODO at `kernel/qcuartdm.c:362-367`),
  no config option. `DV_*` is a driver cfdriver field, not a config line.
- Add `pseudo-device pty 16` (after `bio 1`, TAIMEN:152 / TAIMENRD:169) only
  when rd userspace actually needs ptys (sshd/tmux/script in mr.fs). It is
  not needed for GCC/TLMM, console input, or single-user shell. If added
  for a small rd, a smaller count (e.g. `pty 4`) is sufficient — count is
  the initial allocation (needs-count), not a hard cap on the concept.
- Link-safety unchanged: machdep consinit() calls the aml/cd/com/ex/imx/mv/
  pl/qcuart(dm) `*_init_cons` functions unconditionally
  (`sys/arch/arm64/arm64/machdep.c:187-215` in the 8.0 tree), so every one
  of those device lines in TAIMEN:101,106,123-128 (+simplefb/wsdisplay:129-130)
  must stay, regardless of tty/USB work.

## 4. USB host config lines (later, not C.9)

`research/network-plan.md` absent (§0), so line sets below are the trimmed
RAMDISK precedents. Today TAIMEN/TAIMENRD have **no USB lines at all**
("qcdwusb/xhci trimmed", TAIMEN:26-28).

Stage it in three pieces (config(8) needs all of them together to be useful):

```text
# (a) DWC3 glue + host core — glue in the qc block, core adjacent
qcdwusb*	at fdt?		# matches "qcom,dwc3"; glue only, attaches child
xhci*		at fdt?		# matches "snps,dwc3"/"qcom,snps-dwc3" child

# (b) USB bus + minimal device set — new section after ppb block
#     (TAIMEN:145-147), before pseudo-devices; mirrors RAMDISK:356-397
usb*		at xhci?
uhub*		at usb?
uhub*		at uhub?
umass*		at uhub?	# install media / storage (sd* already present, TAIMEN:83)
uhidev*		at uhub?	# HID fallback
ukbd*		at uhidev?
cdce*		at uhub?	# CDC Ethernet — candidate net shell
urndis*		at uhub?	# RNDIS Ethernet — candidate net shell
# pick ONE real adapter family (axe/axen/ure/…) once hardware is tested;
# do not copy the whole GENERIC USB zoo into a SMALL_KERNEL rd.

# (c) only if wskbd is wanted: wskbd mux needs the mux pseudo-device
wskbd*		at ukbd? mux 1
pseudo-device	wsmux		2	# RAMDISK:440 / GENERIC:653 precedent;
					# TAIMEN has neither today
```

Notes / prerequisites config(8) will not tell you:
- `option USBVERBOSE` (RAMDISK:7, GENERIC:27; absent in TAIMEN today) is a
  debug aid for bringup, not a requirement — add temporarily if wanted.
- `qcdwusb` attach calls `clock_enable_all()` / `reset_deassert_all()` /
  `power_domain_enable()` (`sys/dev/fdt/qcdwusb.c` attach). With qcgcc8998
  v0, resets are dummy no-ops (no `reset_register()` call,
  `kernel/qcgcc8998.c:91-97`; note `research/c9-hw-data.md:63` lists the
  ssusb reset pair `<0x3e 7>`), and there is still no QUSB2/QMP PHY provider
  and no RPM rails (`docs/driver-matrix.md:32-33`,
  `research/upstream-openbsd.md:81,107`). So (a)+(b) compile and attach the
  glue cleanly (and skip cleanly under QEMU virt, which has no DWC3 node),
  but host mode on real hardware stays dead until PHY/reset work lands.
  OpenBSD USB is host-only — no gadget driver (`research/bootloader-analysis.md:170`).

## 5. config(8) risks and the TAIMEN ←→ TAIMENRD sync problem

### 5.1 Current duplication (documented, verified)

TAIMENRD's header claims "TAIMEN verbatim … plus the RAMDISK-style config
line" (TAIMENRD:14-16). Verified by diffing non-comment lines: **79 active
lines each, exactly one differs** —

```text
TAIMEN:72     config	bsd	swap generic
TAIMENRD:89   config	bsd	root on rd0a swap on rd0b
```

Everything else (options, makeoptions, all devices, pseudo-devices) is
identical; the remaining diff is comments. There are no duplicate lines
within either file. Both are standalone (no `include`, TAIMEN:13-14) —
deliberately, per §2 (an include of conf/GENERIC would re-add DDB et al.).

### 5.2 Risks when applying C.9 (and USB later)

1. **Drift (main risk).** Every change must be applied twice, identically.
   C.9 = 2 lines × 2 files; USB (§4) ≈ 10 lines × 2. Missing one file
   leaves the QEMU-tested variant and the generic-root variant silently
   divergent; the only current enforcement is manual diff.
2. **Undefined device (build-time, loud).** Adding `qcgcc8998*`/`qctlmm8998*`
   to a config before the VM tree has the files.fdt entries + .c files
   (patches 0002/0003 applied) makes config(8) fail. Conversely files.fdt
   without a config line is harmless (file compiles only when configured)
   and neither driver is referenced by machdep, so no link failure that way.
3. **Exact duplicate lines.** Never add a line already present in the same
   file (e.g. don't copy the patch's GENERIC hunk into a config that also
   includes GENERIC — TAIMEN doesn't, so the patch GENERIC lines and the
   TAIMEN lines are in different builds and do not duplicate each other).
   Named devices (`cpu0 at mainbus?`) duplicated are a config(8) error;
   wildcard duplicates are at best redundant attachments of the same node.
4. **files.fdt tag/name mismatch** (§1.2): device name =
   cfdriver name (`qcgcc8998`, `qctlmm8998`); attach suffix = cfattach name
   (`qcgcc8998` default, `qctlmm8998_fdt` with). Mixing forms breaks
   config(8) even though the C compiles.

### 5.3 Proposal — keep both, enforce sync (recommended for C.9)

Keep the proven standalone-duplication model (zero build-script change:
the VM build copies one config file in, `tools/vm/build-openbsd-vm.sh:70-72`)
and add a mechanical guard the lead can run before every VM build:

```sh
# active-line diff TAIMEN vs TAIMENRD must show ONLY the config line
diff <(grep -v '^#' kernel/TAIMEN   | grep -v '^$') \
     <(grep -v '^#' kernel/TAIMENRD | grep -v '^$')
# expected: single hunk swap generic <-> root on rd0a swap on rd0b
```

A future delta-style refactor (shared fragment included by both leaf files,
each leaf keeping only its own `config` line) is cleaner long-term but is
**not** a drop-in: the fragment must exclude `config`/`machine` lines
(included `config` from TAIMEN would collide with TAIMENRD's own), the
fragment must be copied into the VM's `sys/arch/arm64/conf/` alongside the
leaf (extra build step), and it needs a config(8) proof build. Defer until
after USB; do not combine with the C.9 driver landing.

### 5.4 Lead verification checklist for the C.9 apply

- [ ] `config TAIMEN` and `config TAIMENRD` both succeed in the VM
      (patches 0001+0002+0003 applied first); active-line diff (§5.3) clean.
- [ ] `qcgcc8998.o` / `qctlmm8998.o` in `../compile/TAIMEN{,RD}`; no
      `qcgpio`/`qcgcc` objects pulled in.
- [ ] QEMU virt boots unchanged (pluart console; zero qcgcc8998/qctlmm8998
      lines — no such nodes in virt DTB, clean skip expected).
- [ ] dmesg on hardware (later): `qcgcc8998` clock provider registered;
      `qctlmm8998 …: 150 gpios` (`kernel/qctlmm8998.c:358` printf).
- [ ] Stale comments (§1.3) updated; `DDB` still absent, `SOCKET_SPLICE` +
      `SMALL_KERNEL` still present in both files (§2).

## Summary of concrete asks for the lead apply

1. Both configs: add the two §1.3 lines before `qcuartdm*` (+ comment fixes).
2. VM tree: apply patches 0002/0003 (§1.2 files.fdt forms); keep DDB out,
   SOCKET_SPLICE/SMALL_KERNEL in (§2).
3. No `option TTY`, no `pty` yet (§3); USB per §4 when PHY/reset work exists.
4. Adopt the §5.3 active-line diff as the sync gate between TAIMEN/TAIMENRD.
