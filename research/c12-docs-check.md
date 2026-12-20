# C.12 docs consistency — final pass (G8)

Read-only audit. No doc edits made (per task constraint); this report is
the only file written. Working tree was dirty/concurrent during the
audit (`kernel/qcdwc3dev.c`, `boot/shim_main.c` timestamped mid-audit),
so code line refs below are as of the last check (~12:29 CET) — re-verify
line numbers at commit time.

Scope (13 files read in full): `docs/serial-free-bringup.md`,
`docs/msm8998-usb-device-mode.md`, `docs/usb-cdc-acm.md`,
`docs/usb-networking.md`, `docs/usb-debugging.md`,
`docs/serial-free-hardware-test.md`, `README.md`, `docs/phase-d-plan.md`,
`docs/hardware-test-plan.md`, `docs/bringup-roadmap.md`,
`docs/getting-started.md`, `boot/README.md`, `tools/vm/README.md`.

## Final artifact SHA (mireo, checked live)

- `~/taimen-c3/bsd.rd.taimen.new9` — **15,859,987 B, sha256
  `0b17c3e0c62f80b7911a36514e1bba645f8cf92bb46302319c7af927f16cf619`**
  (appeared 12:28 during this audit; absent at audit start).
- Promoted name `~/taimen-c3/bsd.rd.taimen` still pointed at the new8
  build at last check: 15,859,897 B,
  `ae061017e4599475b14cb0030197c6cc1b1c97375fd5f8c74972764e1ffeecc7`.
  Lead must re-run `sha256sum` at publish/promote time and make docs +
  promoted name agree (see B1).

## Verdict summary

| Check | Result |
|---|---|
| (1) Mandatory cereal/UART wording | **PASS** — none remains; see residuals M10 |
| (2) Internal links resolve | **PASS** — all markdown links + backticked repo paths resolve |
| (3) Claims match code | **FAIL** — 8 blatant (B1–B8), 12 minor (M1–M12) |
| (4) NO-GO gates consistent | **PASS** with 2 wording nits (M5) |

## B — blatant fixes needed (file:line → fix)

- **B1 stale promoted-artifact SHA cited as current.**
  `docs/hardware-test-plan.md:35-38` and `:140` present `bsd.rd.taimen`
  15,854,272 B sha `d7e82520…fcdc072` as the promoted artifact; that is
  the C.8 artifact (still on mireo as `bsd.rd.taimen.c8-d7e82520`).
  Current final is new9 above. `docs/serial-free-hardware-test.md:48-52`
  defers the hash to hardware-test-plan, inheriting the stale value —
  worst case it tells the operator to reject the correct artifact.
  Fix: update both cites to the new9 sha/size (or "hash in mireo
  `SHA256`/manifest, re-verify live") and state new9-vs-promoted status.
- **B2 probes claimed over CDC ACM.** `docs/phase-d-plan.md:75-77`
  ("printed tag + register dump over CDC ACM gadget") is impossible for
  bare probe stubs (no gadget stack) and for kernel `printf` (ACM tty
  carries tty traffic only; `console_write` is not a consdev).
  `docs/hardware-test-plan.md:61-63` and
  `docs/serial-free-hardware-test.md:75-78` already state this correctly.
  Fix phase-d to match them.
- **B3 DWC3 match described as unconditional.**
  `docs/msm8998-usb-device-mode.md:46-49` ("matches at
  `qcdwc3dev.c:630` … as written the gadget match is unconditional").
  Actual `kernel/qcdwc3dev.c:655-672`: `OF_is_compatible(faa,
  "snps,dwc3")` at :659 **plus** `dr_mode == "peripheral"` gate.
  Fix the selection-caveat paragraph.
- **B4 "TX ring never allocated" bug no longer exists.**
  `docs/usb-cdc-acm.md:135-139` and `docs/usb-networking.md:149-151`
  claim `sc_rings[1]` is never DMA-allocated in `attach()`. Actual
  `kernel/qcdwc3dev.c:709-722` allocates all three rings (`i < 3`).
  Fix: delete the bug bullet (RX-absent limitation at
  `usb-cdc-acm.md:129-134` remains true).
- **B5 README C.9 + shim status stale.** `README.md:68-74` and
  `:102-108` say C.9 drivers are "VM build pending / no tree build yet /
  not yet VM-built", contradicting `docs/bringup-roadmap.md:53-56`
  (VM-built, EL1 verified) and the C.11/C.12 builds. `README.md:116-118`
  says shim DTB is patched in place, not copied — actual
  `boot/shim_main.c:479-507` copies to scratch (VA mode) with
  `stdout-path` patch at :510-529. Fix both.
- **B6 build recipes cannot build current TAIMENRD.**
  `docs/getting-started.md:253-276` stages only `qcuartdm.c`,
  `qc8998gcc.c`, `qc8998tlmm.c` + patches 0001–0003, but copies the
  current `kernel/TAIMENRD` which requires `qcdwc3dev*`
  (`kernel/TAIMENRD:142`) → `config TAIMENRD` fails as written.
  Same omission: `docs/getting-started.md:341-342` (repo map lists only
  C.9 drivers/patches), `tools/vm/README.md:135-152` (plain TAIMEN
  build, qcuartdm only) and `:179-221` ("C.9 build recipe" presented as
  the concrete recipe). Fix: stage `kernel/qcdwc3dev.c` + apply
  `patches/0006-qcdwc3dev.patch` (0004/0005 per roadmap series), or
  retitle the C.9 recipes historical with a pointer to the C.12 flow.
- **B7 expected autoconf omits the gadget.**
  `docs/hardware-test-plan.md:147-168`: the expected-lines block lists
  gcc/tlmm/qcuartdm only, under a CDC-first header (`:11-17`). Current
  configs attach `qcdwc3dev*` after `qcuartdm*` (`kernel/TAIMEN:125`,
  `kernel/TAIMENRD:142`). Fix: add the `qcdwc3dev0 … DWC3 peripheral
  running (polled CDC ACM)` line and mark the qcuartdm lines
  fallback-only.
- **B8 boot/README driver table incomplete/stale.**
  `boot/README.md:35-55` claims to list the TAIMENRD drivers but omits
  `qcdwc3dev*` entirely; `:46` says GCC has "no RCG programming yet" —
  stage-2 UART RCG programming exists (`kernel/qc8998gcc.c` header
  scope item 3). Fix: add the qcdwc3dev row, update GCC scope.

## M — minor fixes

- **M1** `docs/msm8998-usb-device-mode.md:11` "993 lines" →
  `kernel/qcdwc3dev.c` is 1048 lines at audit end. `:77`
  `GUSB2PHYCFG` cite `qcdwc3dev.c:685-688` → actual :739-742.
- **M2** `docs/usb-cdc-acm.md:43` string 2 "`taimen CDC ACM Console`"
 missing "OpenBSD" — actual `dwc3_str_prod` decodes to
  "taimen OpenBSD CDC ACM Console" (`docs/usb-debugging.md:28` is
  correct).
- **M3** `docs/usb-debugging.md:50` `qcdwc3dev_console_write()` cite
  `:983` → definition at `kernel/qcdwc3dev.c:1038` (:983 is the
  `sc_rings[1]` line inside `dwc3dev_tx_chunk()`). `:39-41` failure
  grep-list also misses `: can't alloc bulk buffers` and
  `: can't alloc TRB rings` (attach, `qcdwc3dev.c` ~:702/:715).
- **M4** `docs/hardware-test-plan.md:26-27` "unresolved
  LineageOS-vs-stock discrepancy" — resolved stock in
  `docs/phase-d-plan.md` D.1 (also `serial-free-hardware-test.md:26-27`).
  `:151-156` rename caution overstates: patch hunks already use
  `qc8998gcc`/`qc8998tlmm` (`patches/0002:66,79-80`,
  `patches/0003:69,81,94`); old names survive only in patch preamble
  comments (`0002:16-51`, `0003:9-57`). Align with
  `boot/README.md:230`.
- **M5** NO-GO wording nits: `docs/bringup-roadmap.md:62-63` "Final
  artifact `07de93a5…`" (C.11) reads as overall-final and "NO-GO
  pending ABL probes" is circular — probes require unlock first
  (`phase-d-plan.md:63-69`). `:78` "Phase D still deferred" is stale
  (D.0–D.2 done/recorded). `:126` M4 still leads with USB *host*;
  clarify vs the C.12 gadget/ECM pivot (`serial-free-bringup.md:47-52`
  already separates the two rigs).
- **M6** `README.md:154-155` patch queue omits `0004-qcdwusb-compat`
  (required wrapper match, `serial-free-bringup.md:59-62`,
  `patches/0004:90-96`) and `0005-smmu-v2`.
- **M7** `tools/vm/README.md:194-198` stage sizes stale:
  qc8998gcc.c 13976→22545 B, qc8998tlmm.c 20485→29852,
  qcuartdm.c 35916→38206, TAIMENRD 5865→5925, patches
  42317→44607 / 18341→27129 / 25807→35493; `:197` cite
  `kernel/TAIMENRD:139-141` now sits next to `qcdwc3dev*` at :142.
- **M8** `docs/getting-started.md:54` example "Ran 33 tests" → suite
  is 136 tests at audit time (3 shim-static-guard failures in the
  dirty tree at audit moment — recheck at commit; count is the doc
  finding, failures are concurrent-tree noise).
- **M9** `docs/serial-free-bringup.md:45` cites
  `docs/debugging.md:83-84` for "simplefb deferred" — those lines only
  list splash-fb as a fallback; the deferred claim lives in
  `docs/architecture.md:12` / `docs/boot-process.md:78`. Adjust cite.
- **M10 clarification, not an error:** device shim builds
  `UART=UARTDM` (`boot/README.md:107-122,150`,
  `docs/getting-started.md:86-89`) are accurate pre-kernel behaviour,
  but neither file says the shim UART print is simply invisible
  serial-free (ramoops/FB0 are the witnesses —
  `docs/usb-debugging.md:88-98` explains). One line in each prevents
  a mandatory-UART reading.
- **M11** `docs/msm8998-usb-device-mode.md:129` soft-reset poll
  "≤1000×1 µs" vs driver 1000 × `delay(100)` (`qcdwc3dev.c` ~:755).
  Research sequence vs driver wording — align or label as research.
- **M12 unverified assumption:** `docs/serial-free-hardware-test.md:104-108`
  CDC getty/shell pass criteria assume a `/dev` node exists for the
  qcdwc3dev tty; `docs/usb-cdc-acm.md:76-78` conditions on the node
  existing and `docs/hardware-test-plan.md:195-196` flags the ramdisk
  MAKEDEV gap for qcuartdm. Add a verify-by-open/MAKEDEV caveat
  **[VERIFY on HW]**.

## PASS evidence

### (1) No mandatory cereal/UART

Every primary-path mention in the 13 files is explicitly optional /
not-a-prerequisite, e.g. `serial-free-bringup.md:3-7`,
`phase-d-plan.md:42-48,79-82`, `hardware-test-plan.md:11-17`,
`bringup-roadmap.md:68-69,112-115`, `README.md:75-85`,
`serial-free-hardware-test.md:5-6`, `usb-debugging.md:7-8`.
Remaining UART hits are fallbacks, shim internals, virtual-baud
(115200 line coding on CDC), or historical phase entries. Only
residual is the M10 clarification.

### (2) Links

All markdown links resolve: `serial-free-bringup.md` → 
msm8998-usb-device-mode ×3 (:14,:62,:120); `msm8998-usb-device-mode.md`
→ serial-free-bringup (:4); `README.md` → boot-shim ×2, hardware-test-plan
×2, bringup-roadmap, getting-started, GitHub URL, anchors
`#what-does-not-work-yet` / `#safety-rules-binding` (both match headings
`:95`, `:179`). Script-checked backticked repo paths in all 13 files:
every `docs/ research/ kernel/ boot/ tools/ tests/ patches/ device/`
reference exists (only false positives were paths followed by CLI args).

### (3) Claims verified correct (sample)

- Descriptors/VID/PID/EPs in `usb-cdc-acm.md` match `dwc3_dev_desc`/
  `dwc3_cfg_desc` (`qcdwc3dev.c:208-226`); `tests/test_cdc_acm_desc.py`
  passes (4 tests). String 2 cite is M2 only.
- `qcdwc3dev* at fdt?` wired in both configs (`TAIMEN:125`,
  `TAIMENRD:142`); `simplefb*`/`wsdisplay*` present (`:132-133`/`:149-150`)
  as `serial-free-hardware-test.md:53-55` states.
- GCC scope claims (`serial-free-bringup.md:66-68`,
  `msm8998-usb-device-mode.md:62-66`, `getting-started.md:212`): 8 real
  IDs, rest dummy, no resets/GDSC — matches `kernel/qc8998gcc.c` header.
- No `bpfilter`/`pty` in configs (`usb-networking.md:85-86` correct;
  only loop/rd/bio, `TAIMEN:153-155`).
- `install-neofetch.sh` refs in `usb-networking.md:90-116`: functions at
  :162/:182/:231/:257/:272, root+uname guards ~:109-112 — all match.
- Shim ramoops record `usb-debugging.md:69-94` matches
  `boot/shim_main.c:803-811` (words, order, address-from-DTB).
- Attach line `qcdwc3dev.c:805` = "DWC3 peripheral running (polled
  CDC ACM)" as cited; `t_param` B115200-only (`:904-913`) as cited.
- Patch 0004 match hunk exists (`patches/0004-qcdwusb-compat.patch:90-96`).
- Historical SHAs are correctly labelled by phase where cited as
  history: roadmap C.7 `8975d828…` (:43), C.8 `d7e82520…` (:49-50),
  C.9 `48afe99a…` (:55), C.11 `07de93a5…` (:62, see M5). Stock
  `bsd.rd` `c22318df…` 19,851,545 B (`getting-started.md:172-174`)
  verified against local file. Factory zip `2f5c4987…e44f` consistent
  (`phase-d-plan.md:36`, `serial-free-hardware-test.md:23`).

### (4) NO-GO gates

Consistent across all procedural docs: D.0 backup 0/50 gating
(`phase-d-plan.md:29-40,86-87`; `backup-checklist.md` verified
50 unticked / 0 ticked), unlock NO-GO (`phase-d-plan.md:5,84-93`,
`unlock-decision.md:3-5,264`), order D.0 → D.4 → D.3 probes
(`phase-d-plan.md:63-69`), `fastboot boot` only / never flash
(`serial-free-hardware-test.md:10-14,123-127`,
`hardware-test-plan.md:3-22,119-126`, `README.md:179-196`).
Driver docs (`msm8998-usb-device-mode.md`, `usb-cdc-acm.md`,
`usb-networking.md`, `usb-debugging.md`) carry no gate banner — fine
for non-procedural pages; the gate lives in
`serial-free-hardware-test.md` §0–§1. Nits: M5 only.

## Method / verification performed

- Full read of all 13 files; grep passes for cereal/UART/115200/SBU,
  SHA-256 strings, NO-GO/GO wording, driver names.
- Script-resolved every markdown link and backticked repo path.
- Cross-checked cited code lines against `kernel/qcdwc3dev.c`,
  `kernel/qc8998gcc.c`, `kernel/TAIMEN{,RD}`, `boot/shim_main.c`,
  `boot/Makefile`, `patches/0002–0006`, `tools/vm/install-neofetch.sh`.
- Ran `tests/test_cdc_acm_desc.py` — PASS (4 tests). Ran full host
  suite: 136 tests, 3 failures in shim static guards (dirty-tree
  concurrent shim edits; not a docs finding — see M8).
- Live `ssh mireo` sha256sum/size checks for `bsd.rd.taimen.new9`
  (final, above) and promoted `bsd.rd.taimen`.
