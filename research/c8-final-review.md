# C.8 final review (F10) — DoD, docs accuracy, newcomer path

Date: 2026-12-20 ~03:33 CET (live snapshot — parallel F-agents were still
landing files during this review; last changes seen: `tools/vm/README.md`,
`tests/fixtures/taimenrd-expect.log` at 03:30–03:32). Scope: read-only
except this file. This supersedes `research/c8-review.md` (19:28 snapshot)
where they conflict; carry-over findings are marked as such.

HEAD `6c59c01` (C.7). Tracked diff vs HEAD: only `README.md`,
`boot/README.md` (docs rewrite, untracked at C.7 HEAD). All C.8 code/config
untracked.

| Artifact | sha256 / size |
|---|---|
| `kernel/TAIMENRD` (local) | `6a51f05f…`, 5810 B |
| mireo `~/taimen-c3/bsd.rd.taimen.new` | `d7e82520d8a7f4c455e80d88cffad185a06ee0edbc5c1787d0569e745fcdc072`, 15854272 B, Dec 20 03:30 |
| mireo `~/taimen-c3/bsd.rd.taimen` (stale) | `01bd514d…`, 15854296 B, Dec 19 20:04 |
| mireo `/tmp/taimenrd-c8.log` (EL1) | `5e6ea479…`, 4039 B, Dec 20 03:30 |
| mireo `/tmp/el2-taimenrd-new-log.txt` (EL2) | `33d9229d…`, 4039 B, Dec 20 03:30 |
| `tests/fixtures/taimenrd-expect.log` (local = mireo f4) | `0b36e523…`, 7179 B |
| `kernel/qcuartdm.c` (unchanged vs HEAD) | `a743c514…` |

## 1. DoD checklist — final

Config check (re-run): `diff kernel/TAIMEN kernel/TAIMENRD` = exactly one
functional line, `config bsd root on rd0a swap on rd0b`
(`kernel/TAIMENRD:89`; earlier `dump on rd0b` variant dropped — header
explains it dropped to the `root device:` prompt, and the Dec 19 19:54
mireo boot of that variant indeed ended at `root device:`; that log was
overwritten by the 03:30 run at the same path).

| # | DoD item | Status | Evidence / gap |
|---|---|---|---|
| 1 | TAIMENRD builds | **DONE on mireo, PENDING repo closure** | `bsd.rd.taimen.new` exists (above): VM `c8build.sh` (`config TAIMENRD` → `obj/bsd` → `cp /tmp/bsd.rd.taimen.new` → `rdsetroot /tmp/bsd.rd.taimen.new /tmp/taimen/mr.fs`); staged `vm/stage/TAIMENRD` sha = local `6a51f05f…`; kernel banner `#0: Sun Dec 20 03:26:15 CET 2026 root@taimen-vm…/compile/TAIMENRD` in all three boot logs. Gaps: (a) mireo `~/taimen-c3/repo/kernel/TAIMENRD` is still stale `f972179f…` (4730 B = TAIMEN) — repo mirror not resynced; (b) no build log for this build in repo or `~/taimen-c3/` (`build-taimenrd.log` is the 19:54 predecessor, `MAKE_RC=0`); (c) artifact is named `.new`, but scripts/VM-README consume `bsd.rd.taimen` — the stale Dec 19 `bsd.rd.taimen` (`01bd514d…`) is still the default payload and would fail current markers. Promotion `.new → bsd.rd.taimen` pending. |
| 2 | shim + own RD → installer (EL1) | **DONE on mireo, PENDING repo fixture** | `/tmp/taimenrd-c8.log`: `EL=0x…1`, `OpenBSD 8.0 (TAIMENRD)`, `root on rd0a swap on rd0b dump on rd0b`, `Welcome…`, `(I)nstall, (U)pgrade, (A)utoinstall or (S)hell?`; runner used explicit `BSDRD=…/bsd.rd.taimen.new` (`/tmp/taimenrd-c8-run.out`). Repo has **no** `tests/fixtures/taimenrd-qemu-boot.log`; `tests/fixtures/obsd-qemu-boot-c8.log` is byte-identical to stock `obsd-qemu-boot.log` (sha `49101e50…`, banner `(RAMDISK) #113`) — misnamed trap, must not be cited as C.8 evidence. `taimenrd-expect.log` did land locally and matches mireo f4 by sha. |
| 3 | EL1 + EL2 | **EL1 done; EL2 done on mireo with caveat, no repo fixture** | EL2 log (`33d9229d…`): `state EL=0x…2`, TAIMENRD banner, `root on rd0a`, installer prompt, `qcuartdm` count 0. Caveat (carry-over M5): EL2 run used default `/tmp/virt2.dtb` (`tests/el2_taimenrd_run.sh:71`) whose stock-sized bounds (`initrd_end=0x492ef000`) do not match the payload (`initrd_end` true end `0x48f1f000`) — it booted because bounds were larger, not correct. No EL2 TAIMENRD fixture in repo (`obsd-qemu-el2.log` is stock C.5). |
| 4 | qcuartdm skip-clean on virt | **PASS, reconfirmed on TAIMENRD** | `grep -c qcuartdm` = 0 in EL1, EL2-new, expect-f4 logs and all repo fixtures; driver byte-identical to HEAD. |
| 5 | regression green | **PARTIAL** | Case 1 verified by me locally: 33 tests OK (incl. `test_mrfs_extract` 9/9 now executing — c8-review M3 fixed). Mireo `c8-regression.log` (Dec 19 19:30): cases 2+5 PASS, but stock-only and pre-dates the TAIMENRD build. Full suite not re-run post-build at snapshot; suite still has no TAIMENRD case (`tests/run_qemu_regression.sh:373-377` cases 1–5), so suite-green alone won't prove items 2–3. Interactive expect proof (shell → `uname` not found → `dmesg` TAIMENRD banner → `halt -p` powerdown) passed on mireo (`taimenrd-expect-f4.log`). |
| 6 | no Pixel changes | **PASS** | `git diff HEAD` = docs only (`README.md`, `boot/README.md`); everything else untracked-new. No `adb`/`fastboot`/flash execution in any C.8 script (grep hits are safety text only). All runs QEMU/mireo. |

Carry-over code findings still open (re-verified, not re-litigated):
H2 stock-fallback PASS (exit 0) in `run_taimenrd_boot.sh:144-147,297` and
`el2_taimenrd_run.sh:85-88,154`, expect defaults stock `bsd.rd` +
`/tmp/virt2.dtb` (`taimenrd_expect.py:202-204`) with identity assert only
`"OpenBSD" in uname_out`; M2 `extract_mrfs.py` still writes output
(`:361`) before FFS scan and has no samefile guard (tests pass, order
unchanged); M6 EL1 script asserts welcome but not the prompt string and
no qcuartdm/panic negative checks (its PASS line still says "installer
prompt"). Layout fixture stale for TAIMENRD: placeholder payload
`0x13a0000`/block `0x49400000` (`taimenrd-layout.json:27,32`) vs actual
`0xf1f000`/`0x49200000` — memcheck passes, coordinates wrong for C.8.

## 2. Docs accuracy (severity-ordered)

### High

- **Root README omits the C.8 result it claims.** Status banner says
  "Phase C.8 — host-verified" (`README.md:3`) but "What works today" has
  no TAIMENRD bullet (lines 53–58 stop at TAIMEN → `root device:`), line
  79–81 says "No root filesystem on the TAIMEN kernel yet", and the repo
  map (`:123`) lists `kernel/` without TAIMENRD. The headline C.8 proof
  (own rd-root kernel → installer prompt, EL1+EL2+interactive) is absent.
- **Committed phase docs still define C.8 differently.** `docs/boot-shim.md:184`
  "installer prompt requires stock `bsd.rd`" (superseded), `docs/bringup-roadmap.md:46-47`
  "Next (C.8): GCC clocks/TLMM", `docs/boot-process.md:68-69` "40 MiB fits
  gzipped `bsd.rd` [VERIFY]" (shim loads raw ELF), `:44-46` DTB-copy/
  stdout-path as done. Paste blocks exist in `research/c8-docs-draft.md`
  but are unapplied and still carry `[FILL FROM A5]` placeholders — now
  fillable: size 15854272 B, sha `d7e82520…`, config delta
  `root on rd0a swap on rd0b` (no dump).
- **Artifact-name trap (docs + scripts vs reality).** `tools/vm/README.md:176,202`
  and both boot scripts default to `~/taimen-c3/bsd.rd.taimen`; the
  verified artifact is `bsd.rd.taimen.new`. Following the docs/scripts
  verbatim on mireo today picks the stale dump-variant `bsd.rd.taimen`
  and FAILs markers. `run_taimenrd_boot.sh` header (`:10`) doesn't mention
  `.new` at all.

### Medium

- **Quickstart step 2 needs QEMU in PATH, not provided by the command**
  (`README.md:102`): cases 3–4 call `qemu-system-aarch64` directly
  (regression script nix-shells only dtc/gcc). Works on mireo/`nix develop`,
  fails on a bare host. "~30 s" also optimistic once cold nix fetches hit.
  Step 1 command verified equivalent locally (33 OK) and `RESULT: PASS`
  wording matches the script (`run_qemu_regression.sh:388`).
- **`shell.nix` contradicts the toolchain story:** provides
  `gcc-arm-embedded` (AArch32-only, `shell.nix:24`) — `nix develop` does
  not give `aarch64-none-elf-` — and its hook still announces "Phase A:
  research only" (`:30`). Root README `:115-116` presents it as the dev shell.
- **"Regression suite passes end-to-end" (`README.md:50`) is present-tense
  overclaim at snapshot** (see DoD #5) and the suite has no TAIMENRD case.
- **`research/rdsetroot.md:182,187-193,216` describes the dropped
  `dump on rd0b` config** as current TAIMENRD; current line is
  `kernel/TAIMENRD:89` without dump. Its §5 flow itself matches
  `tools/vm/README.md:168-175` and the `12582912` capacity claim is right.
- **C.8 test entrypoints are undiscoverable from docs:** neither root
  README, `boot/README.md`, nor `tools/vm/README.md` mentions
  `run_taimenrd_boot.sh`, `el2_taimenrd_run.sh`, `taimenrd_expect.py`, or
  `build_bootimg_e2e.sh` (grep: zero hits).
- **EL2 stale-DTB caveat undocumented** (DoD #3); a reader rerunning
  `el2_taimenrd_run.sh` gets stock-sized bounds silently.

### Low

- `docs/boot-shim.md:1` title "Phase E, not yet implemented" (pre-existing).
- `tools/vm/README.md:135-136` scp example omits `kernel/TAIMENRD` (needed
  by its own TAIMENRD section) and assumes repo-root cwd on mireo.
- `README.md:161` `docs/getting-started.md` honestly marked "not written
  yet" — but it is the only newcomer link in "Where to go next".
- `tests/fixtures/obsd-qemu-boot-c8.log` naming (above).

### Verified accurate (spot-checked against scripts)

Regression `RUN_CASES`/`BSDRD` semantics, case-5 SKIP-never-downloads,
240 s timeout; boot Makefile variants (`UART=PL011|UARTDM` only,
`UART_BASE=0xc1b0000`, `SHIM_BASE`, `TEST_HARNESS=1` forces DTB
`0x44000000`, `make clean` on flag switch); `qemu_harness.sh` exit codes
0/1/2, timeout validation, size/comma preflight, `*.elf` → `-kernel`
path; VM script flags (`--boot-only/--reinstall/--skip-boot-check/
--root-console`), env defaults (MEM/SMP/ports/timeouts/passwords
`taimen-vm`), disk order sd0/sd1, serial-socket drain trap, `halt -p`,
`doas -n poweroff` fallback (`build-openbsd-vm.sh:522-526`); memcheck
accepts ELF input as `rdsetroot.md:402` implies.

## 3. Newcomer walkthrough (README → getting-started → boot README → VM README)

Gaps, in walk order:

1. **getting-started.md doesn't exist**; README admits it, but gives no
   alternate ordered path (quickstart jumps straight to commands).
2. **"mireo" is never introduced.** README says "x86_64 workstation
   mireo" once; boot README's first command rsyncs to
   `mireo:~/taimen-c3/repo/` assuming SSH alias + mirror dir exist.
   Nothing says how to create either (or that a local-only path exists).
3. **Quickstart provenance gaps:** where stock `bsd.rd` comes from for
   case 5 is never said (script defaults `~/taimen-c3/bsd.rd`, never
   downloads); QEMU-on-PATH requirement for step 2 unstated (§2).
4. **TAIMENRD build is buried:** only `tools/vm/README.md` "Building
   kernels" describes it, as a summary pointing to `research/rdsetroot.md`
   §5 — a newcomer must assemble VM-boot + scp (missing TAIMENRD file,
   §2 Low) + root-console quirks + distrib build + graft. The actual
   `c8build.sh` used exists only on mireo (`vm/stage/`), not in repo.
5. **Boot-test discovery dead-end:** after building, no README tells you
   `run_taimenrd_boot.sh` exists, what payload filename it expects
   (`.taimen` vs the produced `.new`), or that EL2/expect variants exist.
6. What *does* work well: boot README (harness contract, variants,
   troubleshooting) and VM README (prereqs, traps, shutdown) are accurate
   and self-contained once you're on mireo with the mirror in place.

## 4. Spot-checks run (this review)

Local: `unittest discover -s tests` → 33 OK; `bash -n` on all C.8 scripts;
`memcheck.py taimenrd-layout.json` → exit 0; `grep -c qcuartdm` on all
fixtures + mireo TAIMENRD logs → 0; TAIMEN↔TAIMENRD diff (one line);
`git status`/`diff HEAD`; sha256 of all artifacts/fixtures above.
Mireo (read-only ssh): artifact/build-log/stage-script inventory,
EL1/EL2/expect log contents and markers, regression log. No VM builds,
no QEMU runs (agents mid-flight), no Pixel contact.

## 5. Verdict

**Functionally DONE on mireo, not yet repo-closed.** TAIMENRD builds
(15854272 B, `d7e82520…`), boots through the shim at EL1 and EL2 to the
installer prompt, interactively drives shell→halt, qcuartdm skips clean,
host tests green, zero Pixel contact.

PENDING before C.8 can be committed as done:

1. Promote `bsd.rd.taimen.new → bsd.rd.taimen` on mireo; resync mireo
   repo `kernel/TAIMENRD`; keep a build log for the shipped artifact.
2. Land repo fixtures: EL1 `taimenrd-qemu-boot.log` + EL2 log; remove or
   rename the misleading stock-identical `obsd-qemu-boot-c8.log`;
   regenerate `taimenrd-layout.json` from the TAIMENRD ELF.
3. Re-run full regression (and wire a TAIMENRD case, or record the
   standalone EL1/EL2/expect runs as the DoD evidence in the commit).
4. Apply docs pastes with real size/sha; add TAIMENRD to root README
   "What works" + repo map; fix roadmap/boot-process/boot-shim stale
   lines, `rdsetroot.md` config line, `shell.nix` Phase-A hook; document
   the three C.8 test scripts in boot/README.
5. Accept or fix carry-overs: stock-fallback PASS exit 0 (H2), EL2 stale
   `virt2.dtb` defaults (M5), EL1 prompt assert (M6), `extract_mrfs`
   write-before-validate (M2).
