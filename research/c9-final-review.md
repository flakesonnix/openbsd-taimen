# C.9 final coordinator review — device-ready assessment (snapshot-bound)

Date: snapshot start 2026-12-20 03:12:31 UTC, freeze check 03:14:40 UTC
(04:12–04:14 CET; host `p53`, repo
`/home/lucy/Documents/recreational/openbsd-ports/google/pixel/2xl`).
Scope: read-only except this file. Method: full inventory (`git status`,
`find`, sha256/wc), full reads of the C.9 drivers/patches/configs/plans
named in §1, patch-apply trials on a pristine 8.0 mini-tree in
`/tmp/opencode/c9final`, `tools/verify_patches.sh` run, host unit tests
re-run. No VM builds, no QEMU runs, no Pixel contact in this review.

**LIVE-TREE WARNING (load-bearing).** Parallel agents were still landing
files throughout this review: between the start snapshot and the freeze
check, `kernel/qcuartdm.c`, `kernel/qc8998gcc.c`, `kernel/qcqusb2phy.c`
changed underfoot and `kernel/qcapcs8998.c`, `kernel/qcqusb2phy.c`,
`kernel/qglinkrpm.c`, `kernel/stmfts8998.c`, `patches/0004-*.patch`,
`docs/unlock-decision.md`, `tests/fixtures/abl-map.json`, three new test
files and several `tools/` scripts appeared. Every sha/line reference
below is bound to the freeze check at 03:14:40 UTC unless stated; the
structural findings (no VM build, no ABL contract, no HW evidence) are
not snapshot-sensitive. A lead must re-freeze and re-run
`tools/verify_patches.sh` at commit time — verdicts about patch bodies
expire in minutes on this tree (see §4).

HEAD (last committed, C.8): `3fa0308b0577f46fc41fde075476aff216952b78a4efdff30b619b453bdcce0d`
("Phase C.8: TAIMEN RAMDISK boots via shim to installer (EL1+EL2)").
Everything C.9 is uncommitted working-tree state on top of it.

## 0. Verdict on the "theoretical device-ready" claim

**REJECT as stated. The correct claim at freeze is: "probe-ready
payload *hypothesis*, pending freeze + lead VM build" — not
device-ready.**

What "device-ready" would have to mean here: (1) a VM-built
TAIMEN/TAIMENRD kernel from the repo configs with all C.9 drivers
linked, recorded by sha/size; (2) that kernel booted in QEMU at least
skip-clean; (3) a measured ABL contract (codec, load PAs, DTB PA,
entry EL/cache, initrd bounds) from the dummy-probe sweep; (4) a
runtime-DT/console/pin/clock handoff observed on hardware (HW0–HW6 of
`research/uartdm-tty-test.md`). **None of (1)–(4) is met at freeze.**
What exists is the committed, host-proven C.8 chain (shim → own
TAIMENRD → installer in QEMU) plus a large body of well-researched,
register-verified, syntax/host-checked v0 driver *code* and a complete
probe plan. That is real progress and it is also, by construction,
everything except the evidence that counts for a first hardware boot.
The honest README banner at freeze says exactly this ("C.9 drivers
written, lead VM build pending", `README.md:66-99`); patch preambles
that say otherwise are stale (§4, F4).

## 1. Snapshot — all C.9 artifacts present, with git evidence

### 1.1 `git status` at freeze (2026-12-20 03:14:40 UTC, verbatim)

```text
 M README.md
 M boot/README.md
 M boot/shim_main.c
 M docs/getting-started.md
 M docs/hardware-test-plan.md
 M kernel/TAIMEN
 M kernel/TAIMENRD
 M kernel/qcuartdm.c
 M kernel/qcuartdm.h
 M patches/0001-qcuartdm-driver.patch
 M tools/bootimg_info.py
 M tools/vm/README.md
?? docs/backup-checklist.md
?? docs/hardware-readiness.md
?? docs/unlock-decision.md
?? kernel/qc8998gcc.c
?? kernel/qc8998tlmm.c
?? kernel/qcapcs8998.c
?? kernel/qcqusb2phy.c
?? kernel/qglinkrpm.c
?? kernel/stmfts8998.c
?? patches/0002-qcgcc8998.patch
?? patches/0003-qctlmm8998.patch
?? patches/0004-qcdwusb-compat.patch
?? research/c9-config-audit.md
?? research/c9-docs-draft2.md
?? research/c9-hw-data.md
?? research/c9-review.md
?? research/network-plan.md
?? research/recovery-plan.md
?? research/rpm-glink-plan.md
?? research/uartdm-tty-test.md
?? research/ufs-plan.md
?? research/usb-host-plan.md
?? tests/fixtures/abl-map.json
?? tests/test_check_kernel_elf.py
?? tests/test_fdt_check.py
?? tests/test_mkbootimg.py
?? tools/make_probes.py
?? tools/merge_taimen_dtb.sh
?? tools/recovery_dryrun.sh
?? tools/verify_backup.sh
?? tools/verify_patches.sh
?? tools/vm/build-taimenrd-c9.sh
?? tools/vm/install-neofetch.sh
```

No C.9 commit exists; `main` = `origin/main` = `3fa0308`. Tracked diff
vs HEAD at freeze: 12 files, +2526/−210 (`git diff --stat`), dominated
by docs + `boot/shim_main.c` (+171: DTB scratch-copy + `stdout-path`
patching in VA-tagged mode) + `kernel/qcuartdm.c` tty wedge. The start
snapshot (03:12:31 UTC) had the same tracked set except
`README.md`/`boot/*`/`docs/*` modifications and the `kernel/qcapcs*` /
`qcqusb2phy*` / `qglinkrpm*` / `stmfts8998*` / `0004` additions landed
during the review — drift is documented, not hidden.

### 1.2 Drivers (`kernel/`)

| File | Git state | Lines at freeze* | cfdriver / scope | Patch? | In TAIMEN{,RD}? |
|---|---|---|---|---|---|
| `kernel/qcuartdm.c` (+`.h`) | tracked-modified | 1296 (growing) | `qcuartdm`, **`DV_TTY`** wedge: polled console + cdevsw tty, IMR/ISR, bounded waits | 0001 (body stale at freeze, §4) | yes (`qcuartdm* at fdt?`, pre-existing) |
| `kernel/qc8998gcc.c` | untracked-new | 551 (was 381 at 04:07) | `qc8998gcc`, GCC provider: 6 UART + 2 AHB real branches, 4-entry hashed-ID xlate, cached-not-programmed rates, dummy others, no resets/GDSC | 0002 (body stale at freeze) | yes, `early 1` (added during C.9) |
| `kernel/qc8998tlmm.c` | untracked-new | 609 | `qc8998tlmm`, TLMM gpio + minimal pinctrl (`gpio`, `blsp_uart8_a` p4–7 only), IRQ stub ENOTSUP | 0003 (body identical at its freeze) | yes, `early 1` |
| `kernel/qcapcs8998.c` | untracked-new (during review) | 293 | `qcapcs8998`, APCS-HMSS mailbox provider v0 (RPM0 prerequisite) | **none** | **no** |
| `kernel/qcqusb2phy.c` | untracked-new (during review) | 330 | `qcqusb2phy`, QUSB2 HS PHY v0 (~220-line plan shape) | **none** | **no** |
| `kernel/qglinkrpm.c` | untracked-new (during review) | 1149 | `qglinkrpm`, GLINK-RPM msg-ram transport, **probe-only at attach** | **none** | **no** |
| `kernel/stmfts8998.c` | untracked-new (during review) | — | touch (STM FTM4), M6 scope | **none** | **no** |

\* Line counts are moving targets on this tree; treat as freeze-check
values, not stable identifiers. The last three orphan drivers plus
APCS/QUSB2 have no patch, no config line, and no build evidence — they
are code drops, not integrated subsystems.

### 1.3 Patches (`patches/`)

| File | Git state | Content | Sequencing evidence |
|---|---|---|---|
| `0001-qcuartdm-driver.patch` | tracked-modified, regenerated during C.9 | machdep consinit hook + GENERIC + files.fdt + folded `qcuartdm_fdt.c` (tty wedge) | Applied clean **in sequence** on pristine mini-tree at ~04:13 CET and body was then cmp-identical to `kernel/qcuartdm.c`; by freeze the kernel file had gained bounded-tty waits (1296 vs 1221 lines) → **body stale again** |
| `0002-qcgcc8998.patch` | untracked-new | GENERIC (plain `qc8998gcc*`, no `early 1`) + files.fdt + `qc8998gcc.c` | Same trial: applies after 0001, cmp-identical **then**; kernel file grew 381→551 lines by freeze → **body stale**; preamble still names `kernel/qcgcc8998.c`/old SHA (11× `qcgcc8998`, 0× `qc8998gcc`) |
| `0003-qctlmm8998.patch` | untracked-new | GENERIC (plain) + `sys/conf/files` + files.fdt + `qc8998tlmm.c` | Sequenced after 0002 (GENERIC/files.fdt context already carries `qc8998gcc`) — the C.9-review H3 `git apply` failure is **fixed in order 0001→0002→0003** (verified); preamble still names `qctlmm8998` (23×, 0× new spelling); body cmp-identical at freeze |
| `0004-qcdwusb-compat.patch` | untracked-new (during review) | one hunk: `qcdwusb_match()` also accepts `qcom,dwc-usb3-msm` (stock wrapper; child `snps,dwc3` then reachable) | **Unverifiable by `tools/verify_patches.sh`** at freeze: its mini-tree lacks `sys/dev/fdt/qcdwusb.c` → `RESULT: FAIL` (script limitation, correctly loud) |
| `0005-*` | **absent** | — (anticipated by `tools/verify_patches.sh` header; presumably APCS/QUSB2/GLINK) | Missing patch files SKIP in that script by design — do not mistake SKIP for done |

Patch *filenames* 0002/0003 still use the old `qcgcc8998`/`qctlmm8998`
spellings while embedded drivers/configs use `qc8998gcc`/`qc8998tlmm`
(cfdriver names). Harmless if the lead applies bodies, a trap if they
follow preambles or `research/c9-config-audit.md` §1.3 verbatim (its
`qcgcc8998*`/`qctlmm8998*` lines would config-fail against the actual
cfdrivers). Repo configs were correctly updated to the new spellings
during C.9 (`kernel/TAIMEN:122-123`, `kernel/TAIMENRD:139-140`,
both `early 1`, before `qcuartdm*`).

### 1.4 Configs

`kernel/TAIMEN` (154 lines) / `kernel/TAIMENRD` (171 lines):
tracked-modified, +2 lines each only (`qc8998gcc*`/`qc8998tlmm*`
`early 1`). Still standalone (no `include`), `SMALL_KERNEL` +
`SOCKET_SPLICE` kept, `DDB` absent, `MINIROOTSIZE=24576`, pseudo-devices
`loop/rd/bio` only (no `pty`, correctly deferred per
`research/c9-config-audit.md` §3). **Absent at freeze** (all planned,
none landed): `ufshci*`, `qcdwusb*`/`xhci*`/USB stack, `qcapcs8998*`,
`qcqusb2phy*`, `qglinkrpm*`, any RPM provider. TAIMEN↔TAIMENRD active
lines still differ only in the `config` line (audit §5.1, re-verified
shape at freeze).

### 1.5 Research / docs / tools / tests (C.9-relevant)

- Research (untracked-new unless noted): `c9-review.md` (368 lines,
  snapshot review — several findings since fixed, §4),
  `c9-config-audit.md` (306, names now superseded), `c9-hw-data.md`
  (238, shipped-DT facts + §7 runtime unknowns),
  `uartdm-tty-test.md` (600, tiered test plan B1/HW0–HW8),
  `rpm-glink-plan.md` (869, RPM0–3 phased plan + firmware-on shortcut
  test), `ufs-plan.md` (624, config-only UFS hypothesis + ICE-skip),
  `usb-host-plan.md` (458, NET0 path), `network-plan.md` (269,
  axen/ure picks), `recovery-plan.md` (595, factory recovery),
  `c9-docs-draft2.md` (paste-ready C.9 docs section, `[FILL FROM LEAD]`
  placeholders unresolved). Committed predecessors: `c8-final-review.md`,
  `c8-review.md`, `c6-review.md`, `uartdm-attach-test.md`,
  `early-console.md`, `fdt-cons-audit.md`, `taimen-dtb.md`,
  `bootloader-analysis.md`, `upstream-openbsd.md`, roadmap drafts.
- Docs (new/modified): `docs/hardware-readiness.md` (gate audit,
  NO-GO recommendation; grew during review), `docs/backup-checklist.md`
  (318, **all items unticked**), `docs/unlock-decision.md` (new,
  NO-GO packet), plus modified `README.md`, `boot/README.md`,
  `docs/getting-started.md`, `docs/hardware-test-plan.md` (probe
  P0/P1/P2/P3 + shim sequence), `tools/vm/README.md`. Committed:
  `docs/boot-shim.md` (C.2–C.8 evidence; **no C.9 section yet** —
  correctly, pending lead build), `driver-matrix.md`, `boot-process.md`,
  `bringup-roadmap.md`, `debugging.md`, `hardware.md`, `device-tree.md`.
- Tools (untracked-new): `tools/make_probes.py` (P0/P1/P2 dummy-probe
  builder, host-only), `tools/merge_taimen_dtb.sh` (base+DTBO12 merge,
  explicitly *not* the ABL runtime tree), `tools/verify_patches.sh`
  (apply-in-order + byte-identity checker; see §4 for its freeze-time
  FAIL), `tools/recovery_dryrun.sh`, `tools/verify_backup.sh`,
  `tools/vm/build-taimenrd-c9.sh` (lead VM build driver; author-side
  `bash -n`/`--dry-run` only, header: lead runs it, one VM at a time).
  Committed: `tools/mkbootimg_v0.py`, `bootimg_info.py` (modified at
  freeze: raw Image-dtb sniff), `check_kernel_elf.py`,
  `check_taimen_fdt.py`, `fdt_check.py`, `extract_mrfs.py`,
  `make_virt_fixture.py`, `memcheck.py`, `qemu_harness.sh`, `vm/*`
  (+ modified `vm/README.md`, untracked `vm/install-neofetch.sh`).
- Boot shim: `boot/{entry.S,image_header.S,shim.ld,shim_main.c,uart.c,h,Makefile}`
  committed; `shim_main.c` modified at freeze (DTB scratch copy +
  deferred bootargs/`stdout-path` patching, VA-tagged mode). **This
  modified shim has no committed QEMU fixture at freeze** — the C.4–C.8
  logs all predate it.
- Tests: committed `build_bootimg_e2e.sh`, `el2_run.sh`,
  `el2_taimenrd_run.sh`, `run_qemu_regression.sh` (cases 1–5, **no C.9
  case**), `run_taimenrd_boot.sh`, `taimenrd_expect.py`, 3 python test
  files; untracked-new during review: `test_check_kernel_elf.py`,
  `test_fdt_check.py`, `test_mkbootimg.py`, `fixtures/abl-map.json`
  (naive ABL map, *expected to fail* memcheck — it encodes the PA
  collision, §5). Fixtures: 7 committed logs, all C.4–C.8 era
  (`grep -c qcuartdm` = 0 in all — PL011 console, clean skip).

## 2. What is host-proven (evidence in repo, committed or re-run here)

1. **C.8 chain (committed `3fa0308`).** Own TAIMENRD kernel builds in
   the OpenBSD VM and boots through the shim in QEMU `virt` to the
   installer prompt at EL1 and EL2, plus interactive expect →
   `halt -p` (`tests/fixtures/taimenrd-{qemu-boot,qemu-el2,expect}.log`;
   `docs/boot-shim.md` §C.8). TAIMEN `bsd` → `root device:` likewise
   (C.7). Shim EL1/EL2 entry, ELF loading, DTB handling in QEMU shapes.
2. **Bootimg builder host round-trip (C.8).**
   `tools/mkbootimg_v0.py` clones stock v0 layout, emits
   none/gzip/lz4 + appended DTB; `tests/build_bootimg_e2e.sh` asserts
   header/addrs/size host-side. Stock `boot.img` fully decoded offline
   (C.2: LZ4-frame kernel + appended FDT, dtbo idx12, AVB0 flags 0).
3. **Host unit tests re-run at freeze:** `python3 -m unittest discover
   -s tests` → **104 tests OK (skipped=2)** in 0.105 s (33 at C.8;
   test files landed during C.9 review). Covers bootimg_info/mkbootimg
   negatives, mrfs extraction, kernel-ELF and FDT checks. This proves
   host tooling logic only — no kernel, no device.
4. **Patch bodies applied clean in order at an earlier freeze**
   (~04:13 CET, this review, pristine mini-tree from
   `/tmp/opencode_a1/sys.tar.gz`): 0001→0002→0003 `git apply -p1`
   CHECK+APPLY OK, applied `qcuartdm_fdt.c`/`qc8998gcc.c`/
   `qc8998tlmm.c` cmp-identical to `kernel/` copies *at that moment*.
   Proves the then-current bodies were well-formed patches. (Stale by
   freeze — §4 F1.)
5. **Register maps / IDs verified against upstream Linux and OpenBSD
   8.0 APIs** (`research/c9-review.md` §4, spot-checked in this
   review's reads): GCC branch regs/halt bits, UART freq table,
   TLMM windows (150 pins → 16 ranges), mux/pull/drive encodings,
   UARTDM register/baud tables, ofw_clock/gpio/pinctrl/tty API shapes.
   Syntax-compile vs real 8.0 headers rc=0 for all three C.9 drivers
   (c9-review §5; not a tree build).
6. **Shipped-DT facts** (`research/c9-hw-data.md`, spot-verified
   against `/tmp/opencode/c9-hw/base.dts` in c9-review): GCC/TLMM/UART
   nodes, `uart_console_active` (gpio4/5, `blsp_uart8_a`, ds=2,
   bias-disable), frag106 `disabled→ok`, hashed clock cells
   (`0x1e1965a3`/`0x8f283c1d` console), zero `power-domains` props.
7. **Fake-node attach behaviour** (`research/uartdm-attach-test.md`,
   committed C.8): QEMU variants prove attach-only boots normally and
   stdout→UARTDM-on-wrong-window hangs in the (then-unbounded) spin.
   Negative knowledge, correctly not in any pass suite.

## 3. What is code-only (written, not built/booted/tested at freeze)

- **All C.9 drivers.** `qc8998gcc`, `qc8998tlmm`, qcuartdm tty wedge:
  syntax-checked (c9-review), **not config(8)-built** — no
  `bsd`/`bsd.rd` artifact, build log, symbol dump, or sha for any C.9
  config exists in the repo at freeze (`README.md:66-99` and
  `research/c9-docs-draft2.md` §0 agree; `tools/vm/build-taimenrd-c9.sh`
  exists precisely to close this). Consequently even the QEMU
  skip-clean property is unproven *for a C.9 kernel* (the committed
  fixtures prove it for the C.8 kernel, which lacks the new lines).
- **GCC v0 reality:** 8 real branch enables only; every other ID <190
  is a silent dummy no-op returning freq 0; UART rates are *cached,
  never programmed* (no RCG/PLL writes — `kernel/qc8998gcc.c` header
  scope 3); no resets, no GDSCs, no parent selection. The new
  `qc8998gcc_xlate()` maps exactly the 4 hashed UART IDs (console
  core/iface → 68/54, BT UART3 → 53/37) — real progress on c9-review
  H1 for those four, and nothing for the other ~344 taimen clock pairs.
- **TLMM v0 reality:** gpio direction/get/set + pinctrl for
  `function="gpio"` (any pin) and `"blsp_uart8_a"` (pins 4–7 only)
  with drive-strength/bias; everything else rejected with -1 (ABL
  state preserved for the rejected group); `gc_intr_establish` is an
  ENOTSUP stub; no interrupt-controller registered; SDC2/UFS_RESET
  specials unimplemented.
- **UARTDM tty reality:** wedge exists (`DV_TTY`, cdevsw, IMR/ISR,
  softintr) but: `param()` offers **115200 only** (firmware CSR kept
  untouched) and EINVALs essentially every other standard baud at the
  hardcoded 19.2 MHz assumption; `TFWR=0`/`RFWR=1` watermarks are
  unconfirmed on UARTDM 1.4 HW (Linux uses 10 / ¾·64) — TXLEV-at-empty
  is a HW gate (c9-review M2); RX is per-byte PIO ignoring DM packing
  counts/RXFS, stale-timeout IPR retained from firmware at 115200
  (M3); attach still never calls `clock_enable()`/`clock_get_frequency()`
  (stale "once that driver exists" comment) and resets every unit's
  UART in `init_hw` (M5). Bounded waits now cover console + tty
  start paths in the *kernel file at freeze* (c9-review H5 fix landed
  during review) — but that fix is not yet in patch 0001 (§4 F1), so
  the built artifact, whenever built, depends on which copy the lead
  stages. `tools/vm/build-taimenrd-c9.sh` stages `kernel/*.c` over
  patch copies, which would hide patch staleness in the VM build
  while shipping a stale patch — the verify step must cmp both.
- **Orphan drivers** (`qcapcs8998`, `qcqusb2phy`, `qglinkrpm`,
  `stmfts8998`): no patch, no config line, no build. `qglinkrpm` is
  explicitly probe-only at attach (TOC dump + bounded VERSION poll);
  `qcqusb2phy` is the HS PHY init table; APCS is a doorbell-only
  mailbox provider. Useful RPM0/USB building blocks; zero integration
  evidence.
- **Plans** (`rpm-glink`, `ufs`, `usb-host`, `network`, `recovery`,
  `uartdm-tty-test`, `c9-config-audit`): thorough, sourced, and
  entirely unexecuted beyond the tier-1/2 items above. In particular
  the UFS "config-only experiment" (add `ufshci*`, rely on
  ABL-trained link surviving) has not had its one config line added.

## 4. Freeze-time findings (new / superseded vs `c9-review.md`)

- **F1 (HIGH, process) — patch↔kernel identity already broken again
  at freeze.** c9-review H2 (stale 0001) and H3 (0002/0003 sequencing)
  were fixed during C.9 (regenerated bodies; 0003 sequenced on 0002;
  verified §2.4 above), and H4 (missing config lines) fixed with
  correct new spellings + `early 1`. But by the 03:14:40 UTC freeze,
  `kernel/qcuartdm.c` (1296 lines, bounded-tty fix) and
  `kernel/qc8998gcc.c` (551 lines) had moved past the bodies embedded
  in 0001 (1221 lines) and 0002 (381 lines) — extract-and-cmp:
  0001 **False**, 0002 **False**, 0003 True. Root cause is process,
  not code: three+ agents editing drivers while patches are generated
  from them. **Gate: freeze drivers → regenerate 0001–0004 (+0005 if
  orphans enter scope) → `tools/verify_patches.sh` must print
  `RESULT: PASS` with drivers checked>0 at the exact shas committed.**
- **F2 (HIGH) — `verify_patches.sh` cannot verify 0004 and aborts
  before driver checks.** At freeze it applied 0001–0003, then failed
  0004 (`sys/dev/fdt/qcdwusb.c: No such file or directory` — not in
  its 4-file mini-tree extract list) and reported `drivers:
  checked=0`, `RESULT: FAIL`. Two fixes needed before it can gate a
  commit: add `qcdwusb.c` (and any 0005 targets) to the extract list,
  and run byte-identity checks per-patch rather than only after a
  full clean sequence (otherwise a 0004 gap masks 0001/0002 staleness
  — exactly what happened here). Note the script's exit code is
  masked if piped; check `RESULT:` text.
- **F3 (MEDIUM) — premature VM-verified claims in patch preambles.**
  0001's C.9 UPDATE asserts "VM-build-verified at C.9 integration; see
  docs/boot-shim.md" — `docs/boot-shim.md` has no C.9 section and no
  C.9 build exists at freeze (draft2 flags this correctly). 0002/0003
  preambles describe the pre-rename drivers (wrong filenames, wrong
  SHAs, wrong cfdriver names) while their bodies are correct. Fix
  preambles in the same regeneration as F1; a lead following preamble
  text would stage/config the wrong names and fail loudly but waste
  the one VM slot.
- **F4 (MEDIUM) — stale attach comments now actively misleading.**
  `qcuartdm` attach still says no GCC provider exists / never calls
  clocks, although `qc8998gcc` now exists and translates the console
  IDs. The *decision* (wire clock_enable now or keep firmware-on
  assumption with the xlate table) must be written down, not left as
  a pre-C.9 comment (c9-review M1, still open). Same class: TAIMEN
  header comments still describe qcuartdm as "v0 polled console only
  (no tty…)" and "No GCC clocks/resets, no TLMM" (true for resets/
  GDSC, false for GCC/TLMM providers now configured). Cosmetic until
  a config(8) failure sends someone debugging in the wrong place.
- **F5 (MEDIUM) — modified shim unfixtured.** `boot/shim_main.c`
  gained DTB-scratch-copy + `stdout-path` handling during C.9
  (+171 lines). The change is described as QEMU-fixture-neutral in
  physical mode, but no new fixture was landed at freeze; the next
  QEMU run of the committed scripts will silently test the new shim
  against old expectations (totalsize/initrd lines in fixtures will
  drift). Regenerate fixtures in the same commit or revert-split the
  shim change.
- **F6 (LOW) — new host tests are real but narrow.** 104 passing
  tests cover host tools (bootimg/FDT/ELF/mrfs). There is still no
  C.9 regression case (`run_qemu_regression.sh` cases 1–5 unchanged):
  the only QEMU-provable C.9 property (skip-clean with GCC/TLMM/tty
  linked) has no entrypoint. Add it when the lead build lands
  (tier-2 N1/N2 of `uartdm-tty-test.md`), keyed on absence of
  `qcuartdm`/`qc8998gcc`/`qc8998tlmm` lines on `virt`.

Superseded c9-review items, for the record: H1 narrowed (4-ID xlate,
still open for all other clocks + no consumer wiring), H2/H3/H4 fixed
then re-broken by drift (F1), H5 fixed in kernel file (bounded waits
incl. tty start; verify the *built* kernel carries it), M1/M2/M3 open.

## 5. Readiness matrix

Legend — **Host-built:** tree-built in the OpenBSD VM with artifact
evidence in repo. **QEMU-booted:** fixture/success log in repo at
freeze. **HW-tested:** observed on a Pixel at any point. Every row is
HW-untested; the last column is the work that first hardware contact
must do. `—` = not applicable/never attempted by design.

| Subsystem | Host-built | Host-booted-QEMU | HW-tested | HW-required-work (first boot) |
|---|---|---|---|---|
| Boot shim + Image header (`boot/`) | YES (C.3–C.5, committed; modified shim at freeze unbuilt/unfixtured, F5) | YES EL1+EL2 (C.4/C.5 fixtures, pre-modification) | **NO** | ABL entry contract: codec, load PA, EL/cache, DTB PA — probes P0/P1/P2/P3 only (§6 B3) |
| Bootimg builder + probe tools (`mkbootimg_v0`, `make_probes`) | YES (host-built scripts; e2e host test) | n/a (host round-trip only) | **NO** | ABL acceptance of each encoding is the probe itself; LZ4-module presence decides P2 availability |
| TAIMEN / TAIMENRD base kernel (C.6–C.8 configs) | YES (`d7e82520…` TAIMENRD etc., committed docs) | YES EL1+EL2+interactive | **NO** | All of: codec/PA/DT entry, UARTDM console, firmware clock/pin state |
| UARTDM polled console (`qcuartdm` cons path) | YES at C.6 (v0 driver linked) | attach-only vs fake nodes; hang-shape mapped | **NO** | HW0 stdout/status check; TX/RX register reality at `0xc1b0000`; bounded-spin behaviour with dead clock |
| UARTDM tty wedge (C.9) | **NO** (no C.9 VM build at freeze) | **NO** (no model; N1/N2 skip-clean unrun for C.9 kernel) | **NO** | HW1–HW6 sequence: prompt RX, echo/erase, `stty -a`, cat loop, 9600-rejection; TFWR=0 TXLEV + RX packing gates |
| GCC MSM8998 (`qc8998gcc`) | **NO** (syntax only) | **NO** (no node on `virt`) | **NO** | Read halt/vote regs read-only first; decide xlate scope; RCG programming stage-2 if >115200 ever needed; resets/GDSC absent |
| TLMM (`qc8998tlmm`) | **NO** (syntax only) | **NO** | **NO** | Read gpio4/5 ctl regs before/after `pinctrl_byname`; confirm ABL mux; expand function table per consumer |
| APCS mailbox (`qcapcs8998`) | **NO** (orphan code drop) | **NO** | **NO** | Integrate (patch+config+build) only with GLINK-RPM; doorbell BIT(0)@`0x17911008` is a write — HW-gated step, not a probe freebie |
| GLINK-RPM transport (`qglinkrpm`) + rpmcc/rpmpd/regulators | **NO** (transport probe-only drop; providers do not exist) | **NO** | **NO** | First: test firmware-votes-left-on shortcut (RPM0/T0 in plan §8). Only if insufficient: VERSION exchange → rpmcc → rpmpd → PM8998/PM8005 rails |
| DWC3/xHCI + QUSB2 PHY + USB-Eth (`qcdwusb` 0004, `qcqusb2phy`) | **NO** (0004 unverified; PHY orphan; no USB config lines) | **NO** (skip-clean would pass trivially; enumeration untestable) | **NO** | NET0 chain in order: 0004 match → GCC USB branches/BCR/GDSC → QUSB2 init → UTMI-as-PIPE poke → `axen0`/`ure0` attach |
| UFS (`ufshci` in-tree core) | **NO** (no config line at freeze) | **NO** | **NO** | Config-only experiment first (`ufshci* at fdt?`); if HCE/link fails: GCC-UFS branches keyed by hashed IDs, then QMP PHY; ICE bypass decision before any write |
| SPMI/PMIC/GIC/timer/PSCI/SCM/SMEM consumers (in-tree, match) | YES as part of C.6–C.8 kernels | YES in QEMU shapes (PL011/virt DT) | **NO** | Match≠works: each needs HW attach validation; PM8998 npins/type-gates known-open (`driver-matrix.md`) |
| Display/GPU/touch/focaltech/audio/WiFi/BT/camera (M6+) | NO | NO | NO | Out of first-boot scope entirely; `stmfts8998.c` drop noted, unintegrated |

Reading: the *only* rows with host-built = YES are the committed C.8
baseline and its in-tree neighbours. Every C.9 row is code-only, and
the two newest rows (APCS/GLINK-RPM) are not even wired into a config.

## 6. Blockers for first Pixel boot, in priority order

**B0 — Policy gates (NO-GO stands).** `docs/hardware-readiness.md` and
`docs/unlock-decision.md` both conclude NO-GO at freeze, and this
review concurs: backup BLOCKED (`docs/backup-checklist.md` exists,
zero items ticked), LineageOS-vs-stock discrepancy BLOCKED
(`device/hardware-report.md` owner note vs self-report), OEM-unlock
toggle/Verizon exclusion unverified (Phase D needs reboot consent),
factory-image possession + cereal cable unconfirmed in-repo. Unlock
is a one-way userdata wipe; none of the technical work below changes
that. Owner decides; this review authorizes nothing.

**B1 — Freeze + regenerate + lead VM build (host, do first).**
Freeze driver files; regenerate 0001–0004 (and write 0005 or formally
descope APCS/QUSB2/GLINK from C.9); fix preambles (F3) and stale
comments (F4); extend `verify_patches.sh` (F2) and get `RESULT: PASS`
at committed shas; run `tools/vm/build-taimenrd-c9.sh` (or manual
equivalent) for **both** `config TAIMEN` and `config TAIMENRD`:
config(8) clean, symbols present (`qcuartdm_init_cons`, tty entry
points, `qc8998gcc`/`qc8998tlmm` attach), `rdsetroot` size gate,
artifact sha/size recorded; then QEMU tier-2 N1+N2 skip-clean with
the C.9 kernel and a TAIMENRD case added to the regression suite (F6).
Until B1 completes, every downstream claim is hypothetical and every
patch file is a liability.

**B2 — Decide the clock/pin wiring explicitly (host, before HW).**
Record in `qcuartdm` attach: (a) clocks — keep firmware-on assumption
for first light (documented), or call `clock_enable_all()` now that
xlate maps the console IDs (68/54 real; note a bare disable would
clear a firmware-left-on AHB bit — refcount starts at 0); (b) rates —
115200 via untouched firmware CSR only, GCC cached rates must not be
trusted for divisor math until RCG programming exists; (c) pins —
`qc8998tlmm* early 1` ordering vs `pinctrl_byname` at attach, with
rejected-group ABL preservation as the safety story. These are
one-paragraph decisions; leaving them as stale comments is how a
first boot garbles at open() instead of at consinit.

**B3 — ABL dummy-probe sweep P0/P1/P2/P3 (first HW contact, RAM-only).**
Settles the two unknowns that make every other first-boot symptom
ambiguous: kernel-field codec (raw/gzip/LZ4-frame accepted? legacy
LZ4 rejected?) and the load contract (decompressed PA, DTB scratch
PA, ramdisk PA vs kernel span, entry EL, cache/MMU state, initrd
bounds). `tests/fixtures/abl-map.json` encodes why the naive
base+header map cannot be trusted (tags `0x80000100` ∩ kernel
`0x80008000`+`0x2688000` ∩ ramdisk `0x81000000` ∩ shim block
`0x82400000` ∩ `removed_regions@0x85800000` — expected memcheck FAIL).
Tools ready (`make_probes.py`, Image-header shim); payloads unbuilt
against a frozen shim (F5). Marker + ramoops (`0xb0000000`) per
`docs/hardware-test-plan.md`. No shim/kernel boot attempt before B3
returns a measured contract — a silent hang then is undecidable
(codec vs PA vs UARTDM-clock, the F1/F2 shapes).

**B4 — Runtime-DT + handoff-state reads (same first sessions).**
HW0 precheck: stdout→`serial@0c1b0000`, merged `status="ok"` (frag106
applied by ABL?), phandle renumbering tolerated (drivers resolve
dynamically — verify no hardcoded `0x3e`/`0x90`/`0x331` crept in),
`/memory/reg` + `/chosen` as ABL actually patched them, `stdout-path`
rewrite by shim vs ABL. Read-only handoff probes before any writes:
GCC UART halt/vote bits + RCG rates, TLMM ctl/io for gpio4/5 (mux=2?
drive=2? pull=none?), UARTDM CSR/MR1/MR2/IPR firmware values. These
four reads convert the firmware-left-on assumption from hope to data
and decide B2 retroactively.

**B5 — Console/tty acceptance HW1–HW6** (`uartdm-tty-test.md` §4, in
order): ungarbled boot to prompt with exactly one `: console` line →
shell interaction → echo/erase → `stty -a` golden capture → cat/
`/dev/console` TX → `stty 9600` must EINVAL-not-garble. Gates inside:
TFWR=0 TXLEV behaviour (M2), RX packing/stale at single-char input
(M3), bounded-spin timeouts actually firing on a dead clock (H5 fix
must be in the built kernel — B1). Failure triage table §6 of that
plan maps each symptom shape; do not debug B3/B4 failures as driver
crashes (a dead `cnputc` has no panic path).

**B6 — RPM/firmware-on fork.** Test the shortcut first: if B4 reads
show clocks/rails firmware-held and UFS/USB enumerate with
dummy/no-op providers, first boot does not need RPM at all. If any
consumer needs a vote changed (clock rate, rail enable, GDSC), the
order per `research/rpm-glink-plan.md` is APCS doorbell → GLINK-RPM
transport (probe-only drop exists; needs patch/config/build) →
rpmcc → rpmpd → SMD regulators (UFS l20/l26/s4, USB l12/l24, GCC
`vdd_dig`→`pm8998_s1_level` first). Budget this as its own phase
(RPM0–RPM3), not as a first-boot prerequisite — but do not promise
UFS root or USB networking until the fork is resolved by observation.

**B7 — Second-stage subsystems, dependency order.** (i) UFS:
one-line config experiment, ICE-bypass/sacrificial-partition decision
before any write, `root on rd0a` remains the fallback until UFS root
is proven (`research/ufs-plan.md` UFS0→UFS2 ladder). (ii) USB NET0:
0004 + GCC USB branches/BCR/GDSC (growing in `qc8998gcc.c` at freeze —
keep it in the same regenerate cycle) + `qcqusb2phy` integration +
config lines per `c9-config-audit.md` §4, then axen/ure attach and
ssh by IP (`research/network-plan.md` NET0–NET2). (iii) only then
persistent root, sshd/mdnsd, and eventually M6 phone hardware.

## 7. Checks run in this review

- Inventory: `git status --porcelain=v1 -uall`, `git log --oneline`,
  `find` (all files, `.git` excluded), `sha256sum`/`wc -l`/`stat` on
  drivers, patches, configs (§1; drift between start/freeze noted).
- Full reads: all C.9 drivers (headers + bodies), patches 0001–0004
  (preambles + hunks), `kernel/TAIMEN{,RD}`, `c9-review.md`,
  `c9-config-audit.md`, `c9-hw-data.md`, `c8-final-review.md`,
  `uartdm-tty-test.md`, `hardware-readiness.md`, `driver-matrix.md`,
  heads/tails of `rpm-glink-plan.md`, `ufs-plan.md`, `usb-host-plan.md`,
  `network-plan.md`, `recovery-plan.md`, `backup-checklist.md`,
  `make_probes.py`, `merge_taimen_dtb.sh`, `verify_patches.sh`,
  `build-taimenrd-c9.sh`, `unlock-decision.md`, `c9-docs-draft2.md`,
  `abl-map.json`, `shim_main.c` diff.
- Patch trial: pristine mini-tree (8.0 `files.fdt`, `GENERIC`,
  `machdep.c`, `sys/conf/files` from `/tmp/opencode_a1`) in
  `/tmp/opencode/c9final`: 0001→0002→0003 `git apply --check`+apply
  OK in order; applied drivers cmp-identical to `kernel/` *at trial
  time*; extract-and-cmp re-run at freeze shows 0001/0002 stale (F1).
- `bash tools/verify_patches.sh` → applies 0001–0003, FAILs 0004
  (mini-tree gap), `drivers: checked=0`, `RESULT: FAIL` (F2).
- `python3 -m unittest discover -s tests` → 104 OK, skipped=2.
- No VM builds, no QEMU runs, no `config(8)`, no device contact.

## 8. Bottom line for the coordinator

C.9 as a *research + code* phase succeeded: the MSM8998 clock/pin/UART
surface is mapped against shipped DT and upstream Linux, three
drivers are written to verified register maps with honest v0 limits,
the probe/tool/test scaffolding for first contact exists, and the
safety gates are correctly still NO-GO. C.9 as a *device-ready*
claim fails on evidence, not on effort: no frozen patch set (F1/F2),
no VM-built C.9 kernel, no measured ABL contract, no observed
clock/pin/RPM handoff state. Sequence B1 → B2 → B3 → B4 → B5 before
anyone says "first Pixel boot" again; B6/B7 are follow-on phases.
Commit discipline for the landing: one freeze, regenerated patches,
verify_patches PASS, both configs built, QEMU N1/N2 (+fixtures for
the modified shim, F5) in the same bisectable commit — or explicitly
split docs/tools from drivers. Do not commit the current moving tree
as-is.
