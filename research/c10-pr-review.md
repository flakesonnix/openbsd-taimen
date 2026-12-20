# C.10 — PR #1 review + docs integration review

Task A15 (C.10). Read-only review; this file is the only output.
Line numbers are PR-branch (`origin/c9-qualcomm-drivers` @ `c40cf0d`)
unless stated. Paths relative to repo root.

## Scope / refs / method

- PR: [#1 "Phase C.9: Qualcomm GCC/TLMM/UARTDM-tty drivers"](https://github.com/flakesonnix/openbsd-taimen/pull/1),
  head `c40cf0d695a6bf7afcfbac9c9269b9a2fb1814a1ddf4eff81a81ddec71bfb0df`,
  base remote `main` @ `3fa0308` (Phase C.8). 68 files, +26495/−223
  (via `gh pr view 1` / `git diff --stat origin/main...origin/c9-qualcomm-drivers`;
  `gh pr diff` itself 406s — diff too large).
- PR contains **3 commits**: `7abede3` (recovery dry-run script),
  `2f6a375` (qc8998tlmm IRQ), `c40cf0d` (C.9 mega-squash, 66 files).
  Local `main` is already at `2f6a375` (2 ahead of `origin/main`), so
  pushing local `main` first reduces the PR to `c40cf0d` alone.
- Reviewed in a detached worktree of the PR head: `kernel/qc8998gcc.c`
  (588), `kernel/qc8998tlmm.c` (932), `kernel/qcuartdm.c` (1296),
  `boot/shim_main.c` diff, `patches/0001–0005`, `kernel/TAIMEN{,RD}`,
  `tools/vm/build-taimenrd-c9.sh`, `tools/verify_patches.sh`, tests,
  boot-log fixture, and skimmed the 8 unwired `kernel/*.c` drivers.
- Executed verification: host test suite re-run on PR head —
  `python3 -m unittest discover -s tests` → **Ran 104 tests, OK
  (skipped=2)**. Patch-body↔`kernel/` byte-identity checked by
  extracting `+` lines per file. Link/ref existence checked
  programmatically over the 6 docs. No OpenBSD tree / `sys.tar.gz`
  available in repo or worktree (`/tmp/opencode_a1/` holds only agent
  scratch), so patch-application and VM-build claims could not be
  re-executed — assessed from patch contents + build script instead.

---

## 1. PR review

### 1.1 Verdict: NOT merge-ready as-is

Three blockers (B1–B3). The three wired drivers and the shim change are
generally sound (bounded polls, careful fallbacks, window checks) and
the test-count / QEMU-boot claims check out, but the patch set as
committed cannot reproduce the claimed pristine build, ~4.6k lines of
unwired drivers ride along unmentioned, and one squashed commit mixes
drivers/patches/tools/tests/docs/research. Fix B1–B3 (or explicitly
re-scope the PR) before merge. Details §1.3, fix list §1.5.

### 1.2 PR-body claim verification

| Body claim | Verdict | Evidence |
|---|---|---|
| qc8998gcc: stage-2 RCG, hashed-ID xlate (`0x1e1965a3->69` etc.), dummy elsewhere | **True in code** | `kernel/qc8998gcc.c:294-304,483-513`; see H1 on the 68/69 ambiguity |
| qc8998tlmm: 150-GPIO + pinctrl (`blsp_uart8_a`) + interrupts (KPSS) | **True in code** | `kernel/qc8998tlmm.c:229,439-462,594-677` |
| qcuartdm: tty wedge, bounded polls, 115200 via firmware CSR | **True in code** | `kernel/qcuartdm.c:205,702-710,829-905` |
| Shim: VA-mode DTB copy-to-scratch + stdout-path patch | **True** | `boot/shim_main.c:367-410,591` (PR diff) |
| "Patches 0001-0005 apply sequentially on pristine OpenBSD 8.0" | **Misleading** | 0002/0003 contain only the `.c` file; their own preambles promise GENERIC+files.fdt hunks that are absent (B1). `git apply` may pass; a `config(8)` build cannot |
| "TAIMENRD kernel builds with all drivers linked" (VM) | **Irreproducible as committed** | `tools/vm/build-taimenrd-c9.sh:264,271-276` asserts files.fdt/conf entries "after patches" that 0002/0003 don't provide → script fails on pristine tree. The mireo build must have used hand edits not captured in the patches |
| QEMU EL1 boot → installer (`taimenrd-c9-boot.log`), drivers absent on virt | **Supported** | `tests/fixtures/taimenrd-c9-boot.log`: shim VA copy, `pluart0: console`, installer prompt, no `qc*` lines |
| "104 host tests pass (2 skipped)" | **Exact** | Re-run on PR head: `Ran 104 tests … OK (skipped=2)` |
| Artifact `bsd.rd.taimen` 15,857,249 B, sha256 `48afe99a…` | **Unverifiable from repo** | Artifact is not committed (host-only on mireo). Size is plausible vs C.8's 15,854,272 B. Attach the VM build log or drop the sha |
| "Device names must not end in a digit → qc8998gcc/qc8998tlmm" | **True** | `kernel/TAIMEN:122-124`, `kernel/TAIMENRD:139-141` |
| Scope = GCC/TLMM/UARTDM + shim (+ patches named 0001-0003 in text) | **Understated** | PR also adds/reworks 0004 (qcdwusb) + 0005 (SMMUv2), 8 unwired drivers (B2), recovery script commit, `tools/make_probes.py` etc., 25 research docs. Body never mentions 0004/0005 or the orphans |

### 1.3 Findings (severity, file:line)

#### Blockers

- **B1 — Patches 0002/0003 are incomplete; promised config hunks missing.**
  `patches/0002-qcgcc8998.patch` and `patches/0003-qctlmm8998.patch`
  each contain exactly **1 `diff --git`** (the new `.c` file only).
  Their preambles (0002 lines ~28-45; 0003 lines ~30-50) describe
  GENERIC + `files.fdt` hunks ("Hunks, in order: 1. GENERIC … 2.
  files.fdt … 3. driver") that are not in the files, and admit
  "NOT tree-compiled … git apply --check only" (0002:13, 0003:22).
  Preambles are also stale on names/counts (`qcgcc8998.c` 359 lines /
  13202 B vs actual `qc8998gcc.c` 588; `qctlmm8998.c` 609 vs actual
  `qc8998tlmm.c` 932). Without `device`/`attach`/`file` lines,
  `qc8998gcc* at fdt?` / `qc8998tlmm* at fdt?` (`kernel/TAIMEN:122-123`)
  fail `config(8)`. `tools/vm/build-taimenrd-c9.sh:264` even asserts
  the opposite ("The patches carry the files.fdt + conf/files +
  GENERIC hunks") and greps for the entries at `:271-276` — on a
  pristine tree that script dies there. 0001 is complete (machdep +
  GENERIC + files.fdt `device/attach/file` at patch lines 106-108 +
  `.c`, all byte-identical to `kernel/qcuartdm.c`). Fix: add the two
  missing hunks per patch, regenerate preambles, prove with a
  patches-only `config(8)`+build log.
- **B2 — Eight unwired, unbuilt kernel drivers shipped (4,521 lines).**
  `kernel/qcapcs8998.c` (293), `kernel/qcbat8998.c` (603),
  `kernel/qcqmpusb3.c` (200), `kernel/qcqusb2phy.c` (330),
  `kernel/qcrpmreg.c` (1176; header `:25` literally "SKELETON — DO
  NOT wire into kernel/TAIMEN yet"), `kernel/qcufsphy.c` (446),
  `kernel/qglinkrpm.c` (1148), `kernel/stmfts8998.c` (280) — none in
  `kernel/TAIMEN{,RD}`, none in any patch, not staged by the build
  script. They have never been compiled in this PR's story. Plus
  unused `kernel/qcuartdm.h` (45 lines; harmless, documented as
  intentional in `tools/vm/README.md:196`). Remove from this PR
  (keep on a draft branch / follow-up PRs per subsystem).
- **B3 — Build/apply claims not reproducible (see table).**
  `tools/verify_patches.sh` only `git apply`s + byte-compares created
  `.c` files; it never runs `config(8)` (by design, header `:37-40`),
  so it cannot catch B1. Until B1 is fixed and a patches-only build
  log exists, downgrade the body/commit wording ("blobs apply;
  config hunks pending") — current text overclaims.

#### High

- **H1 — GCC hashed-ID 68-vs-69 ambiguity + self-contradicting comments.**
  `kernel/qc8998gcc.c:298` maps stock console core `0x1e1965a3` → 69
  (BLSP2_UART2 RCG `0x2900c`), justified in `research/c9-gcc-review.md`
  C1 via the downstream header name `clk_gcc_blsp2_uart2_apps_clk`.
  But the same file's header (`:58-69`) says the taimen console is
  `GCC_BLSP2_UART1_APPS_CLK` (68), and `:289` calls `0x1e1965a3` the
  "BLSP2 UART1 core" — while `research/c9-hw-data.md` §3 identifies
  the node at `0xc1b0000` as BLSP2 UART1. One of the two names is
  wrong at the RCG level. Today harmless (qcuartdm never calls
  `clock_set_frequency`; baud stays firmware-CSR), but the first
  consumer that trusts GCC rates could program the wrong RCG and
  wedge the console. Must resolve on hardware (or from ABL clock-tree
  evidence) before any `set_frequency` use; fix the stale comments
  either way.
- **H2 — qcuartdm polled-TX fallback drains the whole queue at spltty.**
  `kernel/qcuartdm.c:829-875` (`POLLED FALLBACK`): `start()` loops over
  all `t_outq` doing bounded-but-real polls per char (100k MMIO reads,
  `:205`). Live-clock cost is wire-paced (~87µs/char @115200 → ~0.35s
  for 4KB at spltty); dead-clock worst case is seconds at spltty
  despite the bounds. v0-acceptable and clearly marked for removal,
  but cap chars-per-`start()` in the fallback, and note the IRQ path
  is the expected taimen default (DT carries SPI 114).

#### Medium

- **M1 — qcuartdm never enables clocks/resets** (`kernel/qcuartdm.c:1171-1175`
  comment admits it). With `qc8998gcc` now in-tree, attach should
  `clock_enable` core+iface (hashed cells xlate correctly for these
  two) instead of assuming ABL-left-on. HW-gate item; documented TODO.
- **M2 — GCC ROOT_EN/refcount asymmetries (documented v0 tradeoffs):**
  SRC-ID enable/disable toggles RCG ROOT_EN unrefcounted against the
  gated branch (`kernel/qc8998gcc.c:569-586`) — disabling via SRC
  kills a branch-enabled clock; bare `disable` clears a
  firmware-left-on bit (`:554-565`). Also `sc_branch_count[8]`
  hardcoded at `:261` (== `QCGCC8998_NBRANCHES` today, fragile) —
  size as `[QCGCC8998_NBRANCHES]`.
- **M3 — TLMM pinctrl string walk can overread.** `kernel/qc8998tlmm.c:863,884`
  `for (p = pins; p < end; p += strlen(p) + 1)` over an
  `OF_getprop(..., len)` buffer (`:855-860`): a malformed DT string
  list without a final NUL walks off the malloc'd block. Bound with
  remaining length. (Pass-1 validation itself is good: bad pin /
  out-of-group pin rejected before any write, `:862-880`.)
- **M4 — Patch 0005 changes GENERIC-kernel behavior; inert on taimen.**
  `patches/0005-smmu-v2.patch` (vs `smmu_fdt.c`): adds
  `qcom,msm8998-smmu-v2`/`qcom,smmu-v2` matches, sets `sc_is_qcom`,
  lifts the upstream ": disabled" ENXIO gate **only** for those
  strings. TAIMEN{,RD} have no `smmu* at fdt?` line
  (`kernel/TAIMEN:27` "no SMMU claim"), so it's a no-op there — but
  any GENERIC arm64 kernel booting a board with a `qcom,smmu-v2` node
  now enables a previously-disabled SMMU path (preamble `:16,226`
  admits NOT built / NOT device-tested). Keep out of this merge, or
  land it with a build test + explicit GENERIC-impact note.
- **M5 — Patch 0004 similarly inert + unmentioned.**
  `patches/0004-qcdwusb-compat.patch` (`qcdwusb_match` +=
  `qcom,dwc-usb3-msm`) is correct and minimal, but TAIMEN{,RD} trim
  qcdwusb (`kernel/TAIMEN:27,120`), so it does nothing today.
  Body/docs should say "staged, inert until USB host wiring".
- **M6 — Shim residuals:** VA scratch copy
  (`boot/shim_main.c:367-383`) has wrap/overlap checks but no
  RAM-top bound (no `/memory` parse) — HW risk if ABL places the
  ramdisk near DRAM top. Shim UART polls are unbounded
  (`boot/uart.c:143,156,159,181`) — dead clock = silent pre-kernel
  hang (kernel-side polls are bounded). Both acceptable for a shim;
  worth one `docs/boot-shim.md` known-gaps line each.

#### Low (style / hygiene, none merge-blocking alone)

- **L1** `kernel/qcuartdm.c:231` mixed tabs/spaces in decl; field
  `sc_ibufhigh` written (`:653,:948`) never read — `IHIGHWATER`
  flow-control unimplemented (`rx_intr :549-593` checks only
  `sc_ibufend`). Dead field or implement + comment.
- **L2** Rename residue: `kernel/qc8998tlmm.c:229,235`
  `QCTLMM8998_*` macro prefix vs device `qc8998tlmm`; unprefixed
  `TLMM_*` defines (`:194-226`) risk future collisions — prefix
  `QC8998TLMM_` before upstreaming.
- **L3** `cells[0]` derefed without ncells (`qc8998gcc.c:470,487,519`)
  — mitigated by attach-time `#clock-cells==1` enforcement (`:424-428`).
- **L4** TLMM re-establish on same pin silently overwrites handler
  (`qc8998tlmm.c:633`); `gc_intr_establish` forces both-edges, ACTIVE_LOW
  ignored for edge choice (`:562-580`, documented, matches qcgpio).
- **L5** qcuartdm attach: `pinctrl_byname` return ignored (`:1180`,
  fine given ABL-state fallback but log it); softintr-fail path
  (`:1232-1236`) returns with `cn_tab` already installed — console
  still prints (own mapping), tty RX dead; acceptable, note only.
- **L6** Stale comments to refresh: `kernel/qcuartdm.c:46-55,1171-1175`
  ("no GCC provider yet" — provider exists, unused); header scope
  lines 68-69/289 in gcc (H1); `kernel/TAIMEN:29,32-33` +
  `kernel/TAIMENRD:41,44-45` ("v0 polled only (no tty/IRQ yet)" /
  "Integration needed: files.fdt … then tty wedge" — all done in C.9).
- **L7** `Copyright (c) 2026 TODO <TODO@openbsd.org>` placeholders in
  all three drivers (+ orphans) — acknowledged in-file; fix before
  any upstream submission, fine for this port repo.
- **L8** No detach/unmap/free paths in any driver (TLMM mallocs
  `qc8998tlmm.c:425-428` `M_WAITOK` unchecked — panics inside malloc
  on failure, acceptable; cmapped-twice console+device windows in
  qcuartdm mirror com(4)). Standard built-in-FDT v0; note only.

#### Verified good (explicitly checked, no action)

- Bounded waits everywhere in-kernel: qcuartdm 100k-poll
  (`:205,325-370`, timeout drops char / wakes tty instead of hanging),
  GCC RCG update 500×`DELAY(1)` → `EBUSY`, rate uncached (`gcc.c:333-348,496-513`).
- TLMM quiesces all 150 pins before establishing the parent IRQ
  (`qc8998tlmm.c:380-391,431`); absent/failed parent IRQ keeps attach
  alive with `gc_intr_establish → NULL` (`:439-460,607-611`) — QEMU
  virt boots (fixture proves it).
- Attach-time validation before mapping: GCC `#clock-cells`+window
  (`gcc.c:420-440`), TLMM window incl. EAST pin 149 (`tlmm.c:408-423`),
  UARTDM window (`qcuartdm.c:1155-1169`); bad `#clock-cells` returns
  before `bus_space_map` (no leak).
- FDT handling: GCC `"qcom,gcc-8998-v2"` match string is real (stock
  taimen single compatible, `research/c9-hw-data.md` §1); `"xo"` input
  seeded via provider with 19.2MHz fallback (`gcc.c:450-452`);
  non-UART hashed IDs (338 clock pairs in stock DT!) fail safe to
  rate-0/dummy-enable (`:473-481,523-524,587`) — silent, documented v0.
  qcuartdm stdout resolution distinguishes int handle vs node pointer
  correctly (`qcuartdm.c:1191-1197`); `fa_nintr<1` → polled fallback
  without failing console (`:1245-1255`).
- Shim: overlap+wrap checks, backward copy for `dst>src`
  (`boot/shim_main.c:68-76,371-383,489-493`), block placement accounts
  for copy end, `clean_dcache` on effective DTB (`:591`).
  `stdout-path`→`serial0` only when it fits, copy-only in VA mode.
- Patch bodies 0001–0003 byte-identical to `kernel/` copies
  (verified by extraction diff); 0004 is a clean 2-line match widening.

### 1.4 Per-area notes

- **Patches:** 0001 mergeable (complete: machdep consinit hook,
  GENERIC line, files.fdt block, driver; header comments stale per
  L6). 0002/0003 blocked by B1. 0004 fine-but-inert (M5). 0005
  hold-or-gate (M4). Preamble rewrite needed for 0002/0003 (names,
  line counts, "NOT built" → actual verification state after fix).
- **Configs:** `kernel/TAIMEN`/`TAIMENRD` differ only by the two
  `early 1` provider lines — correct attach order (gcc/tlmm before
  qcuartdm). No `smmu`/`qcdwusb`/orphan lines (consistent with
  0004/0005 inertness and B2). Refresh stale header comments (L6).
- **Tools in PR:** `build-taimenrd-c9.sh` logic is careful (fresh
  tree, `.rej` check, `verify`-style greps) but its central comment
  claim is false until B1 lands. `verify_patches.sh` is honest about
  its limits — pair it with a `config(8)` smoke step. New tests
  (fdt_check/mkbootimg/check_kernel_elf) run green (104 total).
- **Shim (boot/shim_main.c):** the VA scratch-copy change is the
  riskiest C.9 piece and reads correct; residuals are M6 only.

### 1.5 Merge-readiness — recommended remediation (in order)

1. Fix B1: add GENERIC + files.fdt hunks to 0002/0003, regenerate
   preambles, run patches-only build on mireo, attach log; fix the
   `build-taimenrd-c9.sh:264` comment to match reality.
2. Drop B2 orphans (+ decide `qcuartdm.h`) from this PR.
3. Split `c40cf0d` into bisectable commits: gcc(+0002), tlmm(+0003),
   uartdm-tty(+0001 refresh), shim, 0004, 0005 (or drop 0005 here),
   tools/tests, docs/research. Push local `main` (`2f6a375`) first so
   the PR base stops carrying `7abede3`/`2f6a375`.
4. Correct PR body: 0004/0005 inert-on-taimen note, artifact sha =
   unverifiable-unless-log-attached, B1 status until fixed.
5. Cheap code fixes while in there: gcc comments (H1/L6), 
   `sc_branch_count` sizing (M2), TLMM strlen bound (M3),
   qcuartdm:231 whitespace + `sc_ibufhigh` (L1), TAIMEN header
   comments (L6). H1 hardware resolution stays a pre-HW gate, not a
   merge gate (no `set_frequency` consumer yet).

---

## 2. Docs review (6 files, PR-branch versions)

Method: read all six files in full on PR head; cross-checked every
driver/artifact/test-count/patch claim against code + §1; link/ref
check below. Replacement texts are exact pastes (OLD → NEW).

### Link / reference check — PASS (no changes needed)

- None of the six docs contain Markdown `](...)` links — all
  references are backtick paths. Programmatic existence check over
  every `docs/ research/ tools/ tests/ kernel/ boot/ device/ patches/`
  backtick ref: **all resolve** (glob forms `boot/uart.{c,h}`,
  `tests/fixtures/taimenrd-*` match real files; `boot/dtbo/vbmeta`
  in `hardware-test-plan.md:186` is partition prose, not a path).
- Section refs verified: `research/c9-hw-data.md` §7 item 4 (cited as
  §7.4, `hardware-test-plan.md:90`) exists; `research/uartdm-tty-test.md`
  §4 HW0–HW6 exist (cited `:171`); `research/recovery-plan.md` §4/§5/§8
  exist (cited `:14-17,190-192`).
- New-in-PR targets all exist: `docs/unlock-decision.md`,
  `docs/hardware-readiness.md`, `docs/backup-checklist.md`,
  `research/recovery-plan.md`, `tools/make_probes.py` (probe
  filenames at `hardware-test-plan.md:36-37` match `make_probes.py:84-86`).

### 2.1 `docs/hardware.md` (unchanged by PR — stale vs C.9)

**1. GCC line (L34-35).**
OLD:
```
- GCC `qcom,gcc-msm8998` + MMCC/GPUCC (+CAMCC/DISPCC in Android), GDSC power domains.
  OpenBSD `qcgcc` matches X1E80100 only.
```
NEW:
```
- GCC `qcom,gcc-msm8998` + MMCC/GPUCC (+CAMCC/DISPCC in Android), GDSC power domains.
  Upstream OpenBSD `qcgcc` matches X1E80100 only; this repo adds an
  enable-only v0 `qc8998gcc` (BLSP UART RCGs + 8 branch clocks,
  `kernel/qc8998gcc.c`, patch `0002-qcgcc8998.patch`) — see `docs/driver-matrix.md`.
```

**2. TLMM line (L41).**
OLD:
```
- **TLMM** `qcom,msm8998-pinctrl`, reserved GPIO `<0 4>,<81 4>`. No OpenBSD driver.
```
NEW:
```
- **TLMM** `qcom,msm8998-pinctrl`, reserved GPIO `<0 4>,<81 4>`. In-tree
  v0 `qc8998tlmm` (GPIO + `blsp_uart8_a` pinctrl + summary IRQ,
  `kernel/qc8998tlmm.c`, patch `0003-qctlmm8998.patch`); upstream
  `qcgpio` has no 8998 match.
```

**3. Serial line (L53-56), last sentence.**
OLD: `No OpenBSD UARTDM driver (GENI \`qcuart\` ≠).`
NEW:
```
In-tree `qcuartdm` (early console + tty wedge, `kernel/qcuartdm.c`,
  patch `0001-qcuartdm-driver.patch`); upstream OpenBSD has no UARTDM
  driver (GENI `qcuart` ≠).
```

**4. SMMU lines (L81-82).**
OLD:
```
Qualcomm SMMUv2 per master (apps/GPU/MMSS/Venus/LPASS/ANoC for MSS/WCN3990) —
OpenBSD `smmu_fdt` matches none (`arm,smmu-v2` claim + quirks needed).
```
NEW:
```
Qualcomm SMMUv2 per master (apps/GPU/MMSS/Venus/LPASS/ANoC for MSS/WCN3990) —
upstream `smmu_fdt` matches none of the qcom strings; repo patch
`0005-smmu-v2.patch` adds `qcom,msm8998-smmu-v2`/`qcom,smmu-v2` match +
`sc_is_qcom` quirks (inert until `smmu* at fdt?` is added to
TAIMEN{,RD}; unbuilt/untested).
```

### 2.2 `docs/boot-process.md` (unchanged by PR — 3 nits)

**1. Shim rationale (L34-35).**
OLD:
```
needs a GCC-8998 clock driver + platform port first — heavier than a shim.
```
NEW:
```
needs a GCC-8998 clock driver + platform port first — heavier than a shim.
(A minimal enable-only GCC provider now exists in-tree as `qc8998gcc`,
`kernel/qc8998gcc.c`; this does not change the shim decision.)
```

**2. Shim description (L44-46) — stdout-path direction wrong.**
OLD:
```
Shim: save ABL DTB → ELF-load ramdisk kernel → patch DTB copy (bootargs,
`stdout-path`→`serial@c1b0000`, keep `/memory`+`/reserved-memory` verbatim)
→ polled UARTDM + ramoops logging → jump `x0=esym, x1=0, x2=DTB PA`.
```
NEW:
```
Shim: save ABL DTB → ELF-load ramdisk kernel → patch DTB (bootargs;
`stdout-path`→`serial0` alias in VA-tagged mode on a scratch copy,
`boot/shim_main.c`; stock DTB already carries `serial0`), keep
`/memory`+`/reserved-memory` verbatim → polled UART + ramoops logging →
jump `x0=esym, x1=0, x2=DTB PA` (scratch copy in VA mode, original in
physical mode).
```

**3. Closing line (L81) — first light long achieved.**
OLD: `First-light target: shim v0 → \`initarm\` console output. Display/touch/WLAN later.`
NEW: `First light achieved (Phase C.4/C.8, QEMU): shim → \`initarm\` → installer prompt. Display/touch/WLAN later.`

(Verified-accurate, keep: L68-70 stock `bsd.rd` 18.93 MiB / 40 MiB
budget — matches C.4's measured 19,851,545 B; the C.9 own-artifact
15,857,249 B is smaller still.)

### 2.3 `docs/boot-shim.md` (PR-added C.9 §; older sections stale)

**1. Title (L1).**
OLD: `# taimen Boot Shim — design spec (Phase E, not yet implemented)`
NEW: `# taimen Boot Shim — design spec (implemented Phase C.3+; see phase log below)`

**2. Responsibilities item 4 (L75-77) — inverted stdout-path.**
OLD:
```
4. Patch DTB copy: `/chosen/bootargs` (drop `androidboot.*`), `stdout-path`
   + `/aliases serial0` → `serial@c1b0000`; keep `/memory` + `/reserved-memory`
   **verbatim** (never hand-author; MemTotal 3749956 kB already excludes carveouts).
```
NEW:
```
4. Patch DTB: `/chosen/bootargs` (drop `androidboot.*`) in place (physical
   mode) or on the scratch copy (VA mode); `stdout-path` → `serial0` alias
   on the scratch copy only (VA mode; stock DTB already `serial0`);
   keep `/memory` + `/reserved-memory`
   **verbatim** (never hand-author; MemTotal 3749956 kB already excludes carveouts).
```

**3. Header version self-contradiction (L82 vs L24).**
OLD: `Image layout: \`boot.img\` header cloned from stock (likely v1) →`
NEW: `Image layout: \`boot.img\` header cloned from stock (v0, see table above) →`

**4. Non-goals (L100).**
OLD: `Shim shares minimal UARTDM pokes with the later in-kernel \`msm-uartdm\` driver.`
NEW: `Shim shares minimal UARTDM pokes with the in-kernel \`qcuartdm\` driver (\`kernel/qcuartdm.c\`, C.6+).`

**5. C.4 remainder (L120-122) — done in C.9.**
OLD:
```
Remaining for device (unchanged): Image-header wrapper + codec probe,
DTB copy-to-scratch + `stdout-path` patch, kernel-side `msm-uartdm`
console driver (stock GENERIC is silent on taimen UARTDM), ABL PAs.
```
NEW:
```
Remaining for device: Image-header wrapper + codec probe, ABL PAs.
(DTB copy-to-scratch + `stdout-path` patch and the kernel UARTDM
console/tty driver landed in C.9 — see §C.9 below.)
```

**6. C.5 UARTDM bullet (L149-151).**
OLD:
```
- **UARTDM kernel driver** (`kernel/qcuartdm.c`, console-only v0,
  OpenBSD-style, register-verified; NOT yet compiled against a real
  OpenBSD tree — integration steps in file header/research notes).
```
NEW:
```
- **UARTDM kernel driver** (`kernel/qcuartdm.c`, console-only v0 at
  C.5 time, OpenBSD-style, register-verified; tree-compiled in C.6,
  tty wedge added in C.9 — see §C.6/§C.9 below).
```

**7. C.9 patch claim (L237-239) — carry the B1 caveat.**
OLD:
```
- Patches apply sequentially 0001→0005 on pristine 8.0
  (`tools/verify_patches.sh`); TAIMEN/TAIMENRD gained
```
NEW:
```
- Patches apply sequentially 0001→0005 on pristine 8.0
  (`tools/verify_patches.sh`; NOTE: 0002/0003 as committed contain only
  the `.c` file — their described GENERIC/files.fdt hunks are missing,
  see `research/c10-pr-review.md`); TAIMEN/TAIMENRD gained
```

**8. C.9 test count (L244) — 33+ is C.8-era; actual 104.**
OLD: `virt DTB. Host tests 33+. Next: ABL probes (unlock decision), GCC`
NEW: `virt DTB. Host tests 104 (2 skipped). Next: ABL probes (unlock decision), GCC`

**9. Known gaps item (3) (L274-276) — done.**
OLD:
```
(3) DTB copy-to-scratch + `stdout-path`/`serial0`
patch (shim currently patches ABL DTB in place, bootargs only — stock
GENERIC has no UARTDM console anyway, kernel `msm-uartdm` driver needed);
```
NEW:
```
(3) ~~DTB copy-to-scratch + `stdout-path`/`serial0` patch~~ DONE in C.9
(VA mode; physical mode still patches in place, bootargs only);
```
(Items (1),(2),(4),(5) remain accurate. Historical per-phase sections
C.4–C.8 bodies/sizes/shas checked consistent — leave as history.)

### 2.4 `docs/driver-matrix.md` (unchanged by PR — 4 rows + reading list stale)

**1. TLMM row (L25).**
OLD:
```
| TLMM `qcom,msm8998-pinctrl` | Y | U `pinctrl-msm8998.c` | NO `qcgpio` (no 8998) | TLMM driver + mux tables | none (pins FW-default) | M-L | M4 |
```
NEW:
```
| TLMM `qcom,msm8998-pinctrl` | Y | U `pinctrl-msm8998.c` | IN-TREE v0 `qc8998tlmm` (GPIO + blsp_uart8_a pinctrl + summary IRQ; upstream `qcgpio` no 8998) | full mux tables, HW validation | none (pins FW-default) | M-L | M4 |
```

**2. GCC row (L26).**
OLD:
```
| GCC `qcom,gcc-msm8998` (+MM/GPU/CAM/DISP CC) | Y | U `gcc/mmcc/gpucc-msm8998.c` | NO `qcgcc` X1E-only | clock/reset/GDSC providers (minimal UART/USB/UFS first) | RPM refs | L | M3→M4 |
```
NEW:
```
| GCC `qcom,gcc-msm8998` (+MM/GPU/CAM/DISP CC) | Y | U `gcc/mmcc/gpucc-msm8998.c` | IN-TREE v0 `qc8998gcc` (UART RCGs + 8 branches, dummy elsewhere; upstream `qcgcc` X1E-only) | remaining branches, resets/GDSC, HW validation of hashed-ID xlate | RPM refs | L | M3→M4 |
```

**3. Serial row (L29).**
OLD:
```
| Serial `qcom,msm-uartdm-v1.4` (BLSP2-UART1 console; BLSP1-UART3 BT) | Y | U `msm_serial.c` | NO (GENI `qcuart` only) | UARTDM driver (console first) | GCC clock (ABL-on hack first) | M | M3 (first light) |
```
NEW:
```
| Serial `qcom,msm-uartdm-v1.4` (BLSP2-UART1 console; BLSP1-UART3 BT) | Y | U `msm_serial.c` | IN-TREE `qcuartdm` (console + tty wedge, bounded polls; upstream GENI `qcuart` only) | HW validation, GCC-driven baud, DMA/BAM | GCC clock (ABL-on hack first) | M | M3 (first light) |
```

**4. SMMU row (L35).**
OLD:
```
| SMMU `qcom,msm8998-smmu-v2` | Y ×6+ | U `arm-smmu` legacy | NO match | DT `arm,smmu-v2` claim + 8998 quirks, validate | FW stream state | M-L | M4/M6 |
```
NEW:
```
| SMMU `qcom,msm8998-smmu-v2` | Y ×6+ | U `arm-smmu` legacy | PATCH-ONLY `0005-smmu-v2.patch` (qcom strings + `sc_is_qcom`; no upstream match) | add `smmu* at fdt?` to TAIMEN{,RD}, validate FW stream state | FW stream state | M-L | M4/M6 |
```

**5. Reading bullets (L55-56).**
OLD:
```
- **First-light set (M3):** shim + UARTDM console (or shim-polled) + GICv3/timer/PSCI/SCM/SPMI/PON.
- **Critical path (M4):** GCC clocks → GLINK-RPM (rpmpd/rpmcc/regulators) + TLMM + QUPv2.
```
NEW:
```
- **First-light set (M3):** shim + UARTDM console (or shim-polled) + GICv3/timer/PSCI/SCM/SPMI/PON. (Achieved in QEMU, C.4/C.8; UARTDM tty in C.9.)
- **Critical path (M4):** GLINK-RPM (rpmpd/rpmcc/regulators) + QUPv2. (Minimal GCC/TLMM providers landed in C.9 as `qc8998gcc`/`qc8998tlmm`.)
```

### 2.5 `docs/hardware-test-plan.md` (PR-expanded — 5 items)

**1. Promoted artifact is C.8, not C.9 (L30-33).**
OLD:
```
- `bsd.rd.taimen` — **promoted** TAIMENRD ramdisk kernel, 15,854,272 B,
  SHA256 `d7e82520d8a7f4c455e80d88cffad185a06ee0edbc5c1787d0569e745fcdc072`
  (`docs/boot-shim.md` §C.8). Predecessor kept aside as
  `bsd.rd.taimen.old-01bd514d` — do not boot the `.old` artifact.
```
NEW:
```
- `bsd.rd.taimen` — **promoted** TAIMENRD ramdisk kernel, 15,857,249 B,
  SHA256 `48afe99a…2b98c` (full hash: PR #1 body / commit `c40cf0d`;
  `docs/boot-shim.md` §C.9). Predecessors (`d7e82520…` C.8,
  `bsd.rd.taimen.old-01bd514d`) — do not boot `.old` artifacts.
```

**2. F1 abort text predates bounded kernel polls (L83-87).**
OLD:
```
- **UARTDM hang (F1):** log ends at `shim: jumping to kernel`, **no
  `Copyright` within ~15 s** → abort immediately. This is the
  unbounded polled-TX spin (stdout→UARTDM over a wrong/dead window),
  *not* a crash — no panic can print through the same broken
  `cnputc`.
```
NEW:
```
- **UARTDM hang (F1):** log ends at `shim: jumping to kernel`, **no
  `Copyright` within ~15 s** → abort immediately. Pre-C.9 this was the
  unbounded polled-TX spin; the C.9 kernel `cnputc`/`cngetc` polls are
  bounded (100k) and drop characters instead of hanging, but the shim's
  own `boot/uart.c` UARTDM polls remain unbounded — a dead UART clock
  still hangs the shim phase. No panic can print through the same
  broken window.
```

**3. F8 RX-spin claim stale (L99-100).**
OLD:
```
- **DDB hang (F8):** input sent at panic/DDB, output stops dead →
  abort session, power-cycle (RX spin has no timeout either).
```
NEW:
```
- **DDB hang (F8):** input sent at panic/DDB, output stops dead →
  abort session, power-cycle. (Kernel `cngetc` is bounded since C.9 and
  returns 0 on timeout; a dead clock still presents as an endless NUL
  stream with no response.)
```

**4. Shim sequence artifact (L126).**
OLD: `2. Same shim + promoted \`bsd.rd.taimen\` (\`d7e82520…\` above) →`
NEW: `2. Same shim + promoted \`bsd.rd.taimen\` (\`48afe99a…\` above) →`

**5. Naming caveat misdiagnoses B1 (L137-142).**
OLD:
```
Config: `qc8998gcc*` / `qc8998tlmm*` (`early 1`, providers first)
immediately before `qcuartdm*` in both `kernel/TAIMEN` and
`kernel/TAIMENRD`. Naming caveat: `patches/0002-qcgcc8998.patch` /
`patches/0003-qctlmm8998.patch` still carry the pre-rename
`qcgcc8998`/`qctlmm8998` names while the in-tree drivers/configs use
`qc8998gcc`/`qc8998tlmm` — confirm the built kernel's driver names
(e.g. `strings`) before the HW session and grep for whichever pair
was actually built. Register/clock/pin facts: `research/c9-hw-data.md`.
```
NEW:
```
Config: `qc8998gcc*` / `qc8998tlmm*` (`early 1`, providers first)
immediately before `qcuartdm*` in both `kernel/TAIMEN` and
`kernel/TAIMENRD`. WARNING (C.10 review, `research/c10-pr-review.md`):
`patches/0002-qcgcc8998.patch` and `patches/0003-qctlmm8998.patch` as
committed contain ONLY the driver `.c` file (renamed `qc8998gcc`/
`qc8998tlmm`, byte-identical to `kernel/`) — the GENERIC and files.fdt
hunks their preambles describe are missing, so a patches-only tree
cannot config(8) TAIMEN{,RD}. Before the HW session, either regenerate
0002/0003 with those hunks or record the exact hand edits used for the
mireo build. Register/clock/pin facts: `research/c9-hw-data.md`.
```
(Also verified accurate in this doc: `stty 9600` must reject —
`qcuartdm_param` rejects non-table bauds with `EINVAL`
(`kernel/qcuartdm.c:702-710`); expected autoconf suffixes match
driver printfs.)

### 2.6 `docs/bringup-roadmap.md` (PR +7 lines — 3 updates + ordering)

**1. C.9 entry patch claim (L55-56).**
OLD: `TAIMENRD \`bsd.rd\` (SHA256 \`48afe99a…\`), EL1 boot verified, patches\n  0001–0005 sequential. Shim DTB-copy hardening.`
NEW: `TAIMENRD \`bsd.rd\` (SHA256 \`48afe99a…\`), EL1 boot verified, patches\n  0001–0005 sequential (0002/0003 incomplete as committed — see\n  \`research/c10-pr-review.md\`). Shim DTB-copy hardening.`

**2. M4 GPIO/GCC bullet (L104-105).**
OLD:
```
- GPIO (TLMM + pm8998), GCC clocks (minimal UART/USB/UFS first), then
  **GLINK-RPM + rpmpd/rpmcc + regulators** (critical path — no rails without it).
```
NEW:
```
- GPIO (TLMM v0 `qc8998tlmm` done C.9 + pm8998), GCC clocks (minimal
  UART `qc8998gcc` done C.9; USB/UFS next), then
  **GLINK-RPM + rpmpd/rpmcc + regulators** (critical path — no rails without it).
```

**3. M4 SMMU bullet (L109).**
OLD: `- SMMU claim (\`arm,smmu-v2\`) + quirks validation.`
NEW:
```
- SMMU claim (patch `0005-smmu-v2.patch`: `qcom,msm8998-smmu-v2` +
  `sc_is_qcom` quirks; still needs `smmu* at fdt?` in TAIMEN{,RD}) +
  quirks validation.
```

**4. Ordering nit (no paste):** the C.9 ✅ bullet (L53-59) sits
before C.5/C.6 (L60-70). Move it after C.6 for chronology.

---

## Appendix — verification log (what was actually run/checked)

- `gh pr view 1 --json …` → title/body/commits (3)/68 files/+26495/−223.
- `git diff --stat origin/main...origin/c9-qualcomm-drivers` (68 files);
  `gh pr diff 1 --name-only` → HTTP 406 (too large) — used worktree reads.
- Worktree: `git worktree add /tmp/opencode/pr1 origin/c9-qualcomm-drivers` (`c40cf0d`).
- Patch↔kernel byte-identity (extract `+` lines per target file):
  0001 `qcuartdm_fdt.c` == `kernel/qcuartdm.c` (1296 lines) IDENTICAL;
  0002 == `kernel/qc8998gcc.c` (588) IDENTICAL;
  0003 == `kernel/qc8998tlmm.c` (932) IDENTICAL.
  `diff --git` counts: 0001=4, 0002=1, 0003=1, 0004=1, 0005=1.
- Host tests (PR head): `Ran 104 tests in 0.113s — OK (skipped=2)` ✔ body claim.
- Config greps: TAIMEN/TAIMENRD reference only qcuartdm/qc8998gcc/qc8998tlmm
  (orphans absent); no `smmu`/`qcdwusb` lines (0004/0005 inert).
- Fixture read: `tests/fixtures/taimenrd-c9-boot.log` (EL1, pluart
  console, installer prompt, no qc lines) ✔ body claim.
- Artifact `bsd.rd.taimen`: `git ls-files` — not in repo; sha/size
  unverifiable from PR.
- Docs: all 6 files read in full (PR-head versions); backtick-ref +
  §-ref existence checked programmatically + manually; no Markdown links.
- Not run (no tree on host): `verify_patches.sh`, `config(8)`, VM build,
  QEMU — B1/B3 rest on patch contents + build-script assertions.
