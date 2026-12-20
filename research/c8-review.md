# C.8 independent review + DoD checklist — TAIMENRD (Task A20)

Date: 2026-12-19 ~19:28 +0100 (snapshot). Reviewer scope: read-only on all
files except this one. No VM builds run (per task); host spot-checks only
(bash -n, dry-run preflight, memcheck, extract negative tests).

## 0. Snapshot identity (what was reviewed)

HEAD `6c59c01` "Phase C.7" (`git diff HEAD` empty; all C.8 work untracked).
Mid-flight files landed during this review (19:25–19:28) and are included
as noted; `research/rdsetroot.md` and boot-log fixtures had **not** landed
at snapshot (see §4 Pending).

| File | sha256 (prefix) / size |
|---|---|
| `kernel/TAIMENRD` | `d9b064d5…`, 5760 B |
| `kernel/TAIMEN` (baseline) | `f972179f…`, 4730 B |
| `kernel/qcuartdm.c` (unchanged vs HEAD) | `a743c514…` |
| `boot/shim_main.c` (unchanged vs HEAD) | `d1715d82…` |
| `tests/run_taimenrd_boot.sh` | `435258a8…`, 10385 B |
| `tests/el2_taimenrd_run.sh` | `48700bba…`, 6775 B |
| `tests/taimenrd_expect.py` | `a8f18bb6…` |
| `tests/test_mrfs_extract.py` | `6a1bdbf6…` |
| `tools/extract_mrfs.py` | `ca5e59d5…`, 14926 B |
| `tools/check_kernel_elf.py` | `f758c5fa…` |
| `tools/make_virt_fixture.py` | `141ad28e…` |
| `tests/fixtures/taimenrd-layout.json` | `8f6711fc…` |
| `research/c8-docs-draft.md` / `c8-roadmap-draft.md` / `shim-ramdisk-layout.md` | drafts, read |

Severity: **High** = DoD cannot be signed off / wrong evidence.
**Medium** = functional or evidence-integrity gap. **Low** = robustness/
cosmetic. Nit = style.

## 1. DoD checklist (user definition of done, C.8)

| # | DoD item | Status at snapshot | Evidence / gap |
|---|---|---|---|
| 1 | TAIMENRD builds | **PENDING** | Config ready (§2), but no VM build log, no `bsd.rd.taimen` size/SHA on disk; `research/c8-docs-draft.md:10-16` placeholders unfilled; MINIROOTSIZE fit explicitly TODO `kernel/TAIMENRD:57-59` |
| 2 | shim + own-RD → installer prompt in QEMU | **PENDING** | EL1 harness ready (`tests/run_taimenrd_boot.sh`, §3-P3) but no `taimenrd-qemu-boot.log` fixture yet; EL1 script asserts welcome, not prompt (M6) |
| 3 | EL1 + EL2 | **PENDING** | EL2 script ready (`tests/el2_taimenrd_run.sh`) but no EL2 log fixture; EL2 fixture stale/shared (M5) |
| 4 | qcuartdm skip-clean on virt | **PASS by carry-over, reconfirm pending** | C.7 TAIMEN log has 0 `qcuartdm` lines (verified `grep -c` = 0, `tests/fixtures/taimen-qemu-boot.log:1-82`); driver byte-identical to HEAD and TAIMENRD keeps the same device line (`kernel/TAIMENRD:138`). Skip logic: `kernel/qcuartdm.c:279-281` (init_cons bail) + `:293-294` (match only on compatible). Re-prove on the TAIMENRD log when it lands |
| 5 | regression green | **PENDING (A9/A18)** | Not run here (VM builds excluded by task). Note M4: suite has no TAIMENRD case, so suite-green alone won't cover items 2–3. Host spot-checks in §5 |
| 6 | no Pixel changes | **PASS** | `git status` = untracked new files only, `git diff HEAD` empty; `grep -i adb/fastboot/flash` in all new C.8 files: none. Scripts are QEMU/mireo-only |

## 2. TAIMENRD config diff vs TAIMEN — exactly one functional line ✓

Verified `diff -u kernel/TAIMEN kernel/TAIMENRD` (comment-filtered):

```diff
-config		bsd	swap generic
+config		bsd	root on rd0a swap on rd0b dump on rd0b
```

(`kernel/TAIMEN:72` → `kernel/TAIMENRD:88`.) Everything else is header
comments (`kernel/TAIMENRD:1-2,10-20,27-29,54-60`). Retained verbatim from
TAIMEN: `RAMDISK_HOOKS`, `MINIROOTSIZE=24576` (`kernel/TAIMENRD:71-72`),
`pseudo-device rd 1` (`:167`), `KERNEL_BASE_*` (`:84-85`), device set
incl. `qcuartdm* at fdt?` (`:138`). The file is honest that the config
alone embeds nothing: mr.fs graft via `rdsetroot` is a VM step still to
do (`kernel/TAIMENRD:17-20,57-59`). `dump on rd0b` syntax is proven by
the stock log line `root on rd0a swap on rd0b dump on rd0b`
(`tests/fixtures/obsd-qemu-boot.log:82`). No finding on the config itself.

## 3. Findings by severity

### High

- **H1 — DoD evidence artifacts absent at snapshot.** No TAIMENRD build
  log/artifact/SHA, no EL1 or EL2 boot-log fixture, no filled docs.
  `research/c8-docs-draft.md:161-167` (written 19:26, pre-config-landing)
  is now stale on the config point (§2) but its `[FILL FROM A5]`
  placeholders (`:10-16`) remain the accurate status for build/boot.
  C.8 cannot be called done until A5/A6/A9/A18 artifacts land (§4).

- **H2 — Stock-fallback PASS paths undermine evidence integrity.**
  Both boot scripts fall back to stock `bsd.rd` and still exit 0/PASS:
  `tests/run_taimenrd_boot.sh:144-151,296-299`,
  `tests/el2_taimenrd_run.sh:85-88,153-155`. A warning + `PAYLOAD_KIND`
  banner are printed and the PASS line names the kind (human-readable
  mitigation), but any automated consumer recording only exit code sees
  a green TAIMENRD run that may be stock RAMDISK. Worse in
  `tests/taimenrd_expect.py:198-200`: defaults are stock payload
  (`~/taimen-c3/bsd.rd`) + stale DTB with no kind banner at all, and its
  only identity assert is `"OpenBSD" in uname_out` (`:253-255`), which
  stock also satisfies. Fix direction: fallback ⇒ exit 2 (or require
  explicit `ALLOW_STOCK_FALLBACK=1`); expect script should default to
  `bsd.rd.taimen` and assert the `(TAIMENRD)` version line.

### Medium

- **M1 — `extract_mrfs.py` ELF parsing is not bounds-guarded (crash /
  misparse on malformed input).** Unhandled `struct.error` tracebacks:
  program headers `tools/extract_mrfs.py:131-134` (no `phoff + i*phentsize`
  vs file-size check, no `phentsize >= 56` minimum — small entsize silently
  straddles into the next header), section headers `:143-146`, symtab
  link `:159` (unbounded `sec["link"]`), symbols `:162-165`
  (`entsize < 24` misparses; section range past EOF crashes).
  `extract()` catches only `ExtractError`/`OSError` (`:302-317`), so these
  escape as tracebacks (exit ≠ 0, Python memory-safe, but not the clean
  refusal the tool's contract implies). Sibling tools in this repo do it
  right: `tools/check_kernel_elf.py:170,183-187` and
  `tools/memcheck.py:160-166`. Happy path on a well-formed stock
  `bsd.rd` is sound (BSS rejected `:92-97`, stored-vs-`st_size` refuse
  `:332-336`, EOF bound `:344-347`); the gap is malformed/truncated
  inputs — exactly the negative-test cases (M3).

- **M2 — `extract_mrfs.py` writes output before validating it, and the
  same-file guard is string-only.** Image is written at
  `tools/extract_mrfs.py:349-355`, FFS scan runs after (`:361-369`); on
  validation failure a bad `.mrfs` remains on disk for a downstream
  `rdsetroot` step that checks existence rather than exit code. Input
  aliasing: `:380-382` compares path strings only, so
  `extract_mrfs.py bsd.rd ./bsd.rd` (or a symlink) reads the input fully
  (`:303`, safe in memory) then truncates it with the extracted image.
  Fix: scan in memory first, write on success (temp + rename), and refuse
  `os.path.samefile` input/output.

- **M3 — Extract negative tests execute zero extraction cases (hollow
  green).** Host-verified: `tests.test_mrfs_extract` = 9 ran, **7 skipped**,
  3 fixture-only pass. Skip reason: the probe (written before the tool
  existed, `tests/test_mrfs_extract.py:8-21`) expects a bytes-returning
  function or a CLI that passes its synthetic fake-FFS payload; the real
  tool is CLI `extract(path, out) -> int` (`tools/extract_mrfs.py:31,301`)
  and rejects the fake image at FFS validation (after writing it — see
  M2). Bounds cases that matter (`test_size_overrunning_segment_raises`,
  truncated file/symbol cases) never run, yet regression case 1
  (`unittest discover`, `tests/run_qemu_regression.sh:141-149`) stays
  green. Fix the probe to the real CLI (check outfile bytes + exit code)
  and give the synthetic payload a plausible superblock (magic at
  8192+1372 with self-consistent fields per `tools/extract_mrfs.py:287-294`).

- **M4 — Regression suite has no TAIMENRD case.** `tests/run_qemu_regression.sh:373-377`
  runs cases 1–5 only; case 5 is stock `bsd.rd` EL1 (`:254-325`). The new
  EL1/EL2/expect scripts are standalone, so "regression green" (DoD #5)
  does not by itself prove DoD #2/#3. Wire `run_taimenrd_boot.sh` (+ EL2 or
  expect) in as case 6, gated on payload presence like case 5's SKIP.

- **M5 — EL2 harness path hygiene (inherited, not fixed).**
  `tests/el2_taimenrd_run.sh:71` defaults `DTB=/tmp/virt2.dtb` — a shared,
  stale fixture whose `/chosen` initrd bounds are sized for stock
  `bsd.rd` (`tests/fixtures/obsd-qemu-el2.log:5`, end `0x492ef000`); with a
  differently-sized TAIMENRD payload the shim's PT_LOAD source check
  (`boot/shim_main.c:375-377`) dies or reads past the loaded file.
  `LOG=/tmp/el2-taimenrd-log.txt` (`:72`, `rm -f "$LOG"` `:121`) is a fixed
  shared path (parallel-run race; unguarded `rm -f` on a user-supplied
  path). No payload/DTB size-window preflight (contrast
  `tools/qemu_harness.sh:88-92`); `TIMEOUT` unvalidated (`:73`).
  `tests/run_taimenrd_boot.sh:218-264` does all of this correctly (mktemp
  WORKDIR+trap, DTB regenerated sized to the payload, LOG inside WORKDIR)
  — port that pattern. Same stale defaults pre-exist in
  `tests/el2_run.sh:67-70` and `tests/taimenrd_expect.py:198`.

- **M6 — EL1 script doesn't assert the installer prompt (or qcuartdm
  skip / no-panic).** `tests/run_taimenrd_boot.sh:292-294` checks version
  + `root on rd0a` + welcome line, but not
  `(I)nstall, (U)pgrade, (A)utoinstall or (S)hell?` — the actual DoD
  wording. The EL2 script checks both (`tests/el2_taimenrd_run.sh:150-151`).
  Welcome precedes prompt contiguously in proven logs
  (`tests/fixtures/obsd-qemu-boot.log:86-87`), so risk is low, but add the
  prompt check for symmetry. Also add `! grep qcuartdm` / `! grep panic`
  asserts to machine-check DoD #4 instead of eyeballing logs. Minor:
  version pattern `\(TAIMEN` (`tests/run_taimenrd_boot.sh:158`) also
  matches plain `(TAIMEN)`; the `root on rd0a` check closes most of that
  hole, exact `(TAIMENRD)` would be tighter.

### Low

- **L1 — `extract_mrfs.py` remaining bounds/validation nits.**
  (a) Image end checked against EOF only (`:344`), not against the
  containing PT_LOAD's `p_filesz` end — a declared size overrunning the
  segment silently reads following file bytes (the skipped
  `test_size_overrunning_segment_raises` case). (b) Unterminated last
  strtab string truncated instead of skipped (`:168-169`, `end=-1` slice;
  contrast `tools/check_kernel_elf.py:98-100`). (c) FFS gate accepts any
  plausible base (`:366-372`) even if all consistency checks FAIL
  (`:287-296` are print-only). (d) `e_machine`/`e_type` unchecked
  (`:115-116`); entry not validated (`:321` print-only). All read-only
  misparse risks on trusted inputs; harden with M1.

- **L2 — `EXPECTED_MINIROOT_BYTES` hardcode.** `tools/extract_mrfs.py:56`
  assumes `24576*512` (= TAIMENRD's `MINIROOTSIZE`, `kernel/TAIMENRD:72`)
  while the documented input is stock `bsd.rd`; mismatch is note-only
  (`:341-343`), acceptable, but `research/rdsetroot.md` (pending) must
  state stock vs TAIMENRD miniroot sizes and confirm the grafted image
  fits `MINIROOTSIZE` (open TODO `kernel/TAIMENRD:59`).

- **L3 — `taimenrd-layout.json` coordinates inconsistent with its own
  placeholder size.** Ramdisk size `0x13a0000` ⇒ shim computes
  `block_base=0x49600000` (`boot/shim_main.c:352`), fixture says
  `0x49400000` (`tests/fixtures/taimenrd-layout.json:28,31-46`);
  independently derived in `research/shim-ramdisk-layout.md:280-299`.
  memcheck passes (exit 0, host-verified) because partitions are
  disjoint, but the fixture is one 2 MiB bin low vs runtime and its
  kernel-span conflates dst with size. Provisional/self-flagged
  (`:28,40`); regenerate from the built ELF per
  `research/shim-ramdisk-layout.md:322-332` before treating as evidence.
  Runtime unaffected (shim derives block dynamically).

- **L4 — Stale comments.** `tests/el2_taimenrd_run.sh:47-50` (copied from
  `tests/el2_run.sh:36-46`) claims the shim x29 bug is "NOT worked
  around"; the shim zeroes x29/x30 before the jump since C.5
  (`boot/shim_main.c:516-522`). Pre-existing nit:
  `patches/0001-qcuartdm-driver.patch:13` "NOT tree-compiled" vs its own
  C.6 update note `:49-56`.

- **L5 — Shim freshness not verified by boot scripts.**
  `tests/run_taimenrd_boot.sh:130-132` silently falls back to
  `$HOME/taimen-c3/repo/boot/shim.elf`; both boot scripts only `-s`-check
  the shim (`tests/run_taimenrd_boot.sh:188-190`,
  `tests/el2_taimenrd_run.sh:96-98`), never rebuild or compare against
  `boot/shim_main.c`. A stale mirror shim passes preflight. (Regression
  case 2 does build it: `tests/run_qemu_regression.sh:151-175`.)

- **L6 — `check_kernel_elf.py` audit gaps (bounds themselves sound).**
  Guards are correct (`:52-63,84-100,109-118,170,183-187` — contrast M1),
  but checks 3–8 (`:201-301`) don't verify `filesz <= memsz`, entry
  inside a LOAD, or `rd_root_image` VA mapped within a segment filesz;
  `rd_root_size` width heuristic `:263`. Audit-only/read-only, so Low;
  worth adding the segment-containment check L1(a) wants in extract.

- **L7 — Three divergent DTB-fixture paths; `make_virt_fixture.py` nits.**
  Regression sed (`tests/run_qemu_regression.sh:291-298`),
  `run_taimenrd_boot.sh` sed (`:249-264`, bootargs left absent), and
  `tools/make_virt_fixture.py:13,81` (sets stock bootargs, exercising
  shim overwrite `boot/shim_main.c:300-308`) produce different fixtures;
  plus stale `/tmp/virt2.dtb` (M5). Pick one canonical generator.
  In `make_virt_fixture.py`: no RAM-end bound on initrd end
  (`initrd_bounds` `:59-69` checks 64-bit overflow only); `_cells`
  (`:72-73`) assumes `#cells=2` (shim dies on a 4-byte prop,
  `boot/shim_main.c:247-249`); dtc subprocess has no timeout (`:332-347`).

- **L8 — `taimenrd_expect.py` nits.** PASS on powerdown *text* without
  QEMU exit (`:260`, `exited or saw` — docstring `:21-22` promises
  powerdown); unbounded transcript buffer (`:75`); float timeouts
  unvalidated (`:202-204`). Its interactive shell+uname+halt flow is
  otherwise the strongest evidence path — fix defaults per H2 and prefer
  it for the C.8 boot proof.

## 4. Pending items (expected from parallel agents, absent at snapshot)

1. `research/rdsetroot.md` — graft semantics + exact VM commands
   (build mr.fs via distrib vs extract-from-stock via
   `tools/extract_mrfs.py`, then `rdsetroot` onto TAIMENRD `bsd`);
   must confirm resulting ELF still satisfies shim contract
   (`tools/check_kernel_elf.py --require-rd`, entry/span checks) and
   MINIROOTSIZE fit (L2).
2. TAIMENRD VM build log + `bsd.rd.taimen` size/SHA256 (fills
   `research/c8-docs-draft.md:10-16`, `research/c8-roadmap-draft.md` §1).
3. Boot fixtures: `tests/fixtures/taimenrd-qemu-boot.log` (EL1) and an
   EL2 log, with `(TAIMENRD)` banner, `root on rd0a`, installer prompt,
   and qcuartdm-absent visible (M6).
4. Regression wiring (M4) and A9/A18 green run (DoD #5).
5. Docs paste into `docs/boot-shim.md` / `bringup-roadmap.md` /
   `boot-process.md` from `research/c8-docs-draft.md` +
   `research/c8-roadmap-draft.md` after fill-ins; regenerate
   `taimenrd-layout.json` from the real ELF (L3).

## 5. Host spot-checks run (this review, no VM builds)

- `bash -n` on `tests/run_taimenrd_boot.sh`, `tests/el2_taimenrd_run.sh`,
  `tests/el2_run.sh`, `tests/run_qemu_regression.sh`,
  `tools/qemu_harness.sh` — OK.
- `bash tests/run_taimenrd_boot.sh --dry-run` on this host (no payload)
  — clean exit 2 preflight, no QEMU started.
- `python3 tools/memcheck.py tests/fixtures/taimenrd-layout.json` —
  exit 0, no OVERLAP (coordinates themselves flagged L3).
- `python3 -m unittest tests.test_mrfs_extract` — 9 ran, 7 skipped,
  3 fixture-only pass (M3); skip output also demonstrates M2
  (fake payload written, then FFS validation failed).
- `tools/extract_mrfs.py` usage/non-ELF paths — clean exit 2/1.
- `grep -c qcuartdm tests/fixtures/taimen-qemu-boot.log` — 0 (DoD #4
  carry-over); TAIMENRD-vs-TAIMEN diff — exactly one line (§2);
  `git diff HEAD` — empty (DoD #6).

## 6. Verdict

Config and harness scaffolding are in good shape and honestly
self-flagging (TAIMENRD header TODOs, docs-draft placeholders, layout
placeholder notes). **C.8 is not done at this snapshot**: DoD items
1–3 and 5 are pending artifact landings, and the two evidence-integrity
issues (H2 stock-fallback PASS, M3 hollow extract tests) should be fixed
before the boot/build logs are accepted as proof. No Pixel-facing risk
found in any new file.
