# C.12 finish (G9) — PR #1 readiness assessment (draft)

Read-only assessment via `gh pr view 1` + `git log`/`git diff` +
re-execution on an archived copy of the PR head. This file is the only
output; no code/docs edited, no `gh` writes.

- Snapshot: 2026-12-20T11:27Z. PR head `origin/c9-qualcomm-drivers` @
  `7b706fe` ("chore: set copyright to Lucy …"). Remote base
  `origin/main` @ `3fa0308` (Phase C.8). Local `main` @ `2f6a375`
  (2 ahead of `origin/main`: the two agent commits below).
- Working tree is **dirty and actively edited** (other C.12 agents):
  8 modified tracked files + 11 untracked at snapshot. Those changes
  are **not in PR #1** (§4). Counts below are for the pushed PR head
  unless marked "dirty".

## 0. Verdict: NOT merge-ready

B1 is functionally fixed at head, but B2 is untouched, B3 is only
partly closed, the host suite is red at head, and there has been no
independent review of the current head. Details §3, path to ready §6.

---

## 1. PR state (`gh pr view 1`)

| Field | Value |
|---|---|
| Title | "Phase C.9: Qualcomm GCC/TLMM/UARTDM-tty drivers" (**stale** — branch now also carries C.10/C.11/D.1/D.2 + C.12 research) |
| State | OPEN, **not draft**, `mergeable: MERGEABLE` (textual only — no checks) |
| Base/head | `main` (`3fa0308`) ← `c9-qualcomm-drivers` (`7b706fe`) |
| Size | 100 files, +37,212 / −266 |
| Reviews | **0 reviews**, `reviewDecision: ""` — never independently reviewed on GitHub |
| Checks | `statusCheckRollup`: **empty** (no CI) |
| Comments | 3, all by the owner (lead): C.10 preflight @781758d (08:04Z), C.10 complete @45351cf / 132-OK claim (09:50Z), C.11 @4c11582 (10:15Z). **Last commit `7b706fe` (10:30Z) postdates the last comment** — unreviewed even by lead-comment standards |
| Body | C.9-era: artifact sha `48afe99a…`, "104 host tests", unqualified "Patches 0001-0005 apply sequentially", no mention of C.10/C.11/D phases, 0004/0005 inertness, or the 8 orphan drivers. Superseded by the lead's comments but never edited |

## 2. What the PR contains now

13 commits vs remote `main`, but only **11 vs local `main`**
(local `main` already holds the first two; pushing it first would
drop `tools/recovery_dryrun.sh` from the PR diff: 99 files instead
of 100). `git log main..c9-qualcomm-drivers`:

| # | Commit | What | Files |
|---|---|---|---|
| 1 | `7abede3` (agent) | recovery dry-run script | 1 (`tools/recovery_dryrun.sh`) |
| 2 | `2f6a375` (agent) | qc8998tlmm TLMM GPIO IRQ (932-line `qc8998tlmm.c`) | 1 |
| 3 | `c40cf0d` (lead, C.9) | mega-squash: GCC/TLMM/UARTDM-tty + shim + patches 0001–0005 + tools/tests/docs/research (incl. all 8 orphans) | 66, +25,254/−223 |
| 4 | `781758d` (lead, C.10) | 15-agent audits (`research/c10-*.md`), GCC/uartdm fixes, patch regen, build/boot fixtures | 28 |
| 5 | `45351cf` (lead, C.10) | GCC ROOT_EN fix, patch 0002/0003 hunks, `taimenrd-c11-boot.log` | 5 |
| 6 | `4c11582` (lead, C.11) | UARTDM `clock_enable_all`, shim reserved-memory search + GCC poke | 3 |
| 7 | `8dffdbb` | docs: C.11 roadmap bullet | 1 |
| 8 | `b2f88d3` (D.1) | LineageOS discrepancy resolved (stock, read-only) | 2 |
| 9 | `60ee47e` (D.2) | fastboot read-only results | 2 |
| 10 | `52abad1` | docs: D.3/D.4 ordering (unlock before probes) | 1 |
| 11 | `fffa789` | docs: D.0 factory-vs-backup + cereal gate | 1 |
| 12 | `581b855` | docs: Phase D supersedes cereal (C.12 serial-free) | 1 |
| 13 | `7b706fe` | copyright sweep (all drivers + patches 0001–0003 regen) **mixed with** 5× `research/c12-*.md` | 20 |

Notes:

- **No C.12 code commit exists.** C.12 in the PR = commit 12's doc
  line + commit 13's five research packs (`c12-cdc-acm`,
  `c12-dwc3-registers`, `c12-framebuffer`, `c12-openbsd-usbdev`,
  `c12-usb-networking`). The C.12 gadget code is dirty-only (§4).
- Commit 2's TLMM file is subsumed/replaced by commit 3's squash —
  pushing local `main` first is still the cheapest PR shrink.
- Bisectability (C.10 §1.5 step 3) was **not** done: commits 3, 4, 13
  remain multi-topic mega-commits.

Files by area (remote PR diff, 100 files): `research/` 42, `tests/`
14 (4 test modules + 10 fixtures incl. two **FAIL** build logs, §3/B3),
`kernel/` 14, `docs/` 12, `tools/` 9, `patches/` 5, `boot/` 2,
`README.md` 1, `device/` 1.

Kernel dir in PR: wired = `qc8998gcc.c` (600), `qc8998tlmm.c` (928),
`qcuartdm.c` (1304), `TAIMEN`, `TAIMENRD`. Everything else in
`kernel/` is orphan material (§3/B2).

## 3. C.10 blockers B1–B3 — status at head `7b706fe`

Source: `research/c10-pr-review.md` §1.3/§1.5.

### B1 — patches 0002/0003 missing config hunks → **FIXED (functionally), preamble still stale**

- `diff --git` counts at head: 0001=4, **0002=3** (GENERIC +
  files.fdt + driver), **0003=4** (GENERIC + `sys/conf/files` +
  files.fdt + driver), 0004=1, 0005=1. The GENERIC/files.fdt hunks
  `tools/vm/build-taimenrd-c9.sh` greps for now exist in the patches.
- Re-verified by this review: `git archive origin/c9-qualcomm-drivers`
  → `tools/verify_patches.sh /tmp/opencode_a1/sys.tar.gz` →
  **RESULT: PASS** (applied=5, drivers checked=3 byte-identical:
  `qc8998gcc.c`, `qc8998tlmm.c`, `qcuartdm_fdt.c`).
- Residual (non-blocking, fix before upstream): patch preambles were
  only partly regenerated — 0002 header still says `qcgcc8998.c`
  359 lines / "NOT tree-compiled" / TODO copyright; 0003 still says
  `qctlmm8998.c` 609 lines / "NOT config(8)-built". 0002 also lacks
  the `sys/conf/files` hunk that 0003 carries (asymmetry; did not
  block sequential apply, but the build script's `conf/files` grep
  only asserts it for tlmm).

### B2 — eight unwired orphan drivers shipped → **NOT FIXED**

Still committed in the PR's `kernel/` root, in neither
`TAIMEN{,RD}` nor any patch (4458 lines + unused header):

| File | Lines | Header status (head) |
|---|---|---|
| `kernel/qcapcs8998.c` | 291 | APCS mailbox provider v0 |
| `kernel/qcbat8998.c` | 601 | charger/FG probe-only v0 |
| `kernel/qcqmpusb3.c` | 198 | "DEFERRED skeleton", probe-logs-only |
| `kernel/qcqusb2phy.c` | 328 | QUSB2 PHY v0 |
| `kernel/qcrpmreg.c` | 1174 | **"SKELETON — DO NOT wire into kernel/TAIMEN yet"** |
| `kernel/qcufsphy.c` | 444 | UFS PHY enable-only v0 |
| `kernel/qglinkrpm.c` | 1146 | GLINK-RPM transport, probe-only v0 |
| `kernel/stmfts8998.c` | 276 | FTS touchscreen v0, one bounded I2C probe |
| `kernel/qcuartdm.h` | 42 | unused (documented intentional) |

C.10's prescribed fix (drop from this PR to draft/follow-up PRs) was
not taken; the lead's PR comments only say "keep out of GENERIC
until individually built/tested" — true, but they still ride along
unmentioned in the body. Either remove them or explicitly re-scope
the PR body to acknowledge them (§5 does the latter as a stopgap;
removal remains the clean fix).

### B3 — build/apply claims not reproducible → **PARTIAL**

- `tools/verify_patches.sh` still only `git apply`s + byte-compares
  (no `config(8)`); with B1 fixed its PASS is now meaningful for
  apply-correctness, but it still cannot prove a kernel link.
- **No PASS build log is committed.** The only build fixtures in the
  PR, `tests/fixtures/c10-build-host.log` /
  `c10-build-guest-patch.log`, end in
  `TAIMENRD_C9_FAIL: files.fdt has no qc8998gcc entry after patches`
  (the pre-fix B1 failure, committed in `781758d`). No fixture
  contains `TAIMENRD_C9_DONE`.
- VM-build/VM-boot PASS claims exist only in commit messages, PR
  comments, and `docs/c10-hardware-preflight.md`, with **four
  different artifact shas** for near-identical trees: body/C.9
  `48afe99a…` (15,857,249 B), `781758d` `f5915958…`, docs
  `5280a30f…7391` (15,858,036 B), `45351cf`+comments `07de93a5…`
  (15,858,116 B, still quoted after C.11's shim/UARTDM changes).
  Head has since moved again (`4c11582`, `7b706fe` copyright sweep
  touching every driver + patch) — **no quoted sha describes head**.
- EL1 QEMU boot to installer *is* fixture-backed
  (`taimenrd-c10-boot.log`, `taimenrd-c11-boot.log`, `c10-el1-…`:
  shim → `pluart0: console` → installer prompt, drivers absent on
  virt DTB as expected).
- **New since C.10 — host suite is red at head.** Re-run by this
  review on the archived head (bare nix python3.13):
  `Ran 132 tests — FAILED (failures=3, skipped=2)`. All 3 failures
  are `tests/test_shim_negative.py` static guards left stale by the
  C.11 shim rework (`test_entry_esym_and_block_asserts`,
  `test_known_gaps_pinned_on_disk`, `test_overlap_guards_and_call_count`
  — 7 `ranges_overlap` sites, not 6). Skip count is env-dependent
  (1 under `nix-shell`, cf. `research/c12-final-review.md` §2, which
  independently confirms the same 3 pre-existing failures at HEAD).
  This contradicts the lead comment "132 OK (2 skipped)" and any
  body text repeating it.

## 4. Dirty working tree — NOT in PR (snapshot 11:27Z, drifting)

Modified (8): `README.md`, `boot/shim_main.c` (ramoops diag record),
`docs/bringup-roadmap.md`, `docs/hardware-test-plan.md`,
`docs/phase-d-plan.md`, `kernel/TAIMEN{,RD}` (+`qcdwc3dev* at fdt?`),
`tools/verify_patches.sh` (0006 in sequence).

Untracked (11): `kernel/qcdwc3dev.c` (1048 lines at snapshot — a 9th
kernel-root driver, wired only in the dirty configs),
`patches/0006-qcdwc3dev.patch`, `tests/test_cdc_acm_desc.py`,
`tests/fixtures/taimenrd-c12-boot.log`, 6× new `docs/*usb*` /
serial-free docs, `research/c12-final-review.md` (+ this file).

Per `research/c12-final-review.md`: verify (incl. 0006) PASSes, but
EP0-path bugs B1 (DALEPENA self-write), B2 (`SET_LINE_CODING`
`wLength` unchecked), B3 (TX ring base vs indexed TRB) are open, no
Qualcomm clock/reset glue in attach, and the mireo artifact quoted
there (`ae061017…`) **predates the current source** — rebuild owed.
If this set is committed+pushed as-is, PR scope grows again and
inherits those findings. Recommend: separate follow-up PR, or fix
B1/B2(/B3) + rebuild + re-verify before folding into PR #1.

## 5. Suggested PR body (paste-ready; lead fills `[FILL:final]`)

```markdown
## Summary
- qc8998gcc: MSM8998 GCC clock provider — stage-2 RCG for BLSP UART
  sources, hashed factory clock-ID translation (0x1e1965a3 -> 69,
  BLSP2 UART2), dummy-enable elsewhere
- qc8998tlmm: 150-GPIO TLMM + pinctrl (blsp_uart8_a) + KPSS interrupts
- qcuartdm: tty wedge (termios, IRQ RX, bounded polls), early console;
  115200 via firmware CSR; clock_enable_all wired at attach (C.11)
- Shim: VA-mode DTB copy-to-scratch + stdout-path patch; C.11:
  reserved-memory-aware block placement, GCC UART2/AHB poke (VA on HW)
- Patches 0001-0005 apply sequentially on pristine OpenBSD 8.0
  (tools/verify_patches.sh PASS, drivers byte-identical to kernel/)
- C.10: 15-agent hardware-preflight audits (research/c10-*.md);
  C.11: pre-unlock engineering. Unlock remains NO-GO
  (docs/unlock-decision.md); no hardware was touched in C.9-C.11

## Scope notes (honest exclusions)
- 0004 (qcdwusb compat) and 0005 (SMMUv2) are inert on taimen today:
  no qcdwusb/smmu lines in TAIMEN{,RD}; keep staged, do not enable
  without HW validation
- kernel/ also carries 8 unwired v0/skeleton drivers (qcapcs8998,
  qcbat8998, qcqmpusb3, qcqusb2phy, qcrpmreg, qcufsphy, qglinkrpm,
  stmfts8998) + qcuartdm.h: not in TAIMEN{,RD}, not in any patch,
  never built in this PR's story — follow-up PRs per subsystem
  (removal from this PR still TODO)
- Device names must not end in a digit (config(8)) -> qc8998gcc/qc8998tlmm

## Test plan (host/VM only, no hardware)
- [x] tools/verify_patches.sh on pristine 8.0 sys.tar.gz:
      patches 0001-0005 sequential PASS, 3 drivers byte-identical
- [x] OpenBSD 8.0 VM (mireo): TAIMENRD config+build PASS
      [lead: attach/replace with [FILL:final] build log]
- [x] QEMU EL1 boot via shim -> installer prompt
      (tests/fixtures/taimenrd-c11-boot.log; qc drivers correctly
      absent on virt DTB)
- [ ] Host tests: UPDATE after fixing 3 pre-existing
      test_shim_negative guard failures at head
      (132 ran: 3 FAIL shim-static-guards, skipped env-dependent)
- [ ] Final artifact: bsd.rd.taimen [FILL:final] B,
      sha256 [FILL:final]
      (supersedes C.9 48afe99a... / C.10 07de93a5... — head moved)
```

(Also update the PR **title** — e.g. "Phase C.9–C.11: Qualcomm
GCC/TLMM/UARTDM-tty drivers + preflight audits" — or split C.12.)

## 6. Merge recommendation

**Do not merge yet.** Concise reasons, in fix order:

1. **B2 open** — 4,458 lines of unwired skeleton drivers ship
   unmentioned (§3). Drop them to follow-up branches/PRs, or merge
   §5's explicit re-scope (removal preferred).
2. **No independent review** — 0 GitHub reviews, no checks, body +
   title stale, last commit postdates last comment. Needs a real
   re-review of `7b706fe` (and of any C.12 commit added on top).
3. **B3 evidence gap** — no PASS VM build log in-repo (only FAIL
   fixtures); quoted artifact shas conflict and none match head.
   Rebuild at final head, commit the PASS log, fill `[FILL:final]`.
4. **Host tests red** — 3 `test_shim_negative` guards fail at head;
   fix guards (or shim) and re-run before quoting any pass count.
5. **Cosmetics** — regenerate 0002/0003 preambles (stale names/
   counts/"NOT built"); consider pushing local `main` first to
   shrink the PR by the 2 agent commits.
6. **C.12 dirty set** — decide explicitly: separate PR (recommended,
   given open EP0 bugs + rebuild owed per `c12-final-review.md`) or
   fold in only after fixes + rebuild + re-verify.
7. Hardware/unlock NO-GO is **not** itself a merge blocker for this
   host-side code, but the body must not imply HW validation;
   H1-class items (GCC hashed-ID on HW, UARTDM clocks on device)
   remain pre-HW gates.

## Appendix — verification log (this review)

- `gh pr view 1 --json …` (state/files/reviews/comments/commits):
  OPEN, not draft, MERGEABLE, 0 reviews, 0 checks, 100 files
  +37,212/−266, 3 owner comments; `gh pr diff` not used (too large).
- `git log origin/main..origin/c9-qualcomm-drivers` (13) vs
  `main..c9-qualcomm-drivers` (11); per-commit `--stat` for all 13.
- Patch `diff --git` counts + preamble greps at head for 0001–0005.
- Archived head → `verify_patches.sh` on pristine tarball → PASS
  (5 applied, 3 drivers byte-identical).
- Archived head → `python3 -m unittest discover -s tests` →
  Ran 132, FAILED (failures=3 shim guards, skipped=2 bare-env;
  cross-checked vs `research/c12-final-review.md` §2 nix-shell run).
- Fixture greps: only `TAIMENRD_C9_FAIL` build logs committed; c10/c11
  EL1 boot logs reach installer prompt. Artifact-sha grep across
  docs/comments/commits → 4 conflicting shas, none at head.
- Not run: OpenBSD VM `config(8)` build / QEMU (no VM here) —
  B3's VM-PASS rests on lead logs/fixtures as noted.
