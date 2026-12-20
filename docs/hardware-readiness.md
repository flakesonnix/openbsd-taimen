# Hardware-readiness audit — unlock gates (desk review, no device contact)

Date: 2026-12-20 (first audit); **refreshed 2026-12-20** with the C.9/C.8
evidence now on disk (see "Refresh note" below); **C.13 freeze note:**
reference stand is tag `v0.2-c12-serialfree` (`36aa7fe`) + shim FB0
splash heartbeat (independent visual diagnostic when USB enumeration
fails; ramoops record retained). No new driver rounds until backup
completes and a renewed GO/NO-GO audit passes. Scope: read-only audit
of this repo against the unlock prerequisites in
`docs/hardware-test-plan.md` (gate: explicit owner decision to unlock)
plus the task gate list. No `adb`/`fastboot` was run for this audit;
every status below rests on commits, logs, and files already in the
repo. This document authorizes nothing: until the device owner
explicitly authorizes it, the README safety rules stay binding
(no unlock/flash/erase/set_active/`unlock_critical`/relock; read-only
diagnostics only).

Refresh note (2026-12-20): since the first audit, the C.8 TAIMENRD
installer-boot evidence, the bootimg E2E 4/4 run, the merged-DTB PASS
(`tools/merge_taimen_dtb.sh`, re-run at refresh), the C.9 GCC/TLMM/tty
working-tree drivers, `docs/backup-checklist.md` (exists, 0/50 ticked),
`research/recovery-plan.md`, and `tools/make_probes.py` have landed on
disk. Statuses below reflect that evidence — but **no gate flips to
DONE on C.9/C.8 host evidence alone**: the recommendation remains
**NO-GO** (see §Recommendation), pending the post-unlock ABL probes,
backup completion, and the LineageOS-vs-stock clarification. Commit
hashes cited are this clone's `git log --oneline` (HEAD `3fa0308`,
Phase C.8); the first audit's mireo-mirror hashes are superseded.

Status taxonomy:

- **DONE** — satisfied with repo evidence (commit/log/file cited).
- **PENDING** — work remains; subdivided into *(pre-unlock)* owner/host
  actions and *(post-unlock probe)* items that by construction can only
  run after unlock via `fastboot boot`.
- **BLOCKED** — gate-blocking: unlock must not proceed until resolved.

## Summary

| # | Gate | Status | Evidence (short) | Next step |
|---|---|---|---|---|
| 1 | TAIMEN kernel boots in QEMU (C.7/C.8) | **DONE** (host scope) | `b3a5f37`, `3fa0308`; `tests/fixtures/taimen*.log`, `taimenrd-*.log` (EL1+EL2 installer) | — (HW boot is probe-gated, #3/#4) |
| 2 | Bootimg builder tested (C.8) | **DONE** (host scope) | `f868665`, `3fa0308`; `tools/mkbootimg_v0.py`, `tests/build_bootimg_e2e.sh` E2E 4/4 (2026-12-20 run) | — (ABL acceptance is #3) |
| 3 | ABL compression behavior | **PENDING** *(post-unlock probe P1/P2/P0/P3)* | Unknowns: `docs/boot-shim.md` C.2/C.5; plan: `docs/hardware-test-plan.md:24-30`; probe images preparable host-side (`tools/make_probes.py`) | Run probes after unlock; cannot be settled beforehand |
| 4 | ABL load addresses / entry state | **PENDING** *(post-unlock probe)* | Unknowns: `docs/boot-shim.md:52-57`; plan: `docs/hardware-test-plan.md:28-30`; static merged DTB PASS (`tools/merge_taimen_dtb.sh`) ≠ ABL runtime tree | Same probe sweep records PA/EL/cache/initrd bounds |
| 5 | UARTDM build + attach integrated (C.6/C.9 in flight) | **PENDING** *(pre-unlock host work)* | Build DONE `5fc3018`; HW attach untested; C.9 GCC/TLMM/tty present in working tree, **not VM-built**; clock-ID mismatch H1 open (`research/c9-hw-data.md` §1/§3 × `research/c9-review.md` H1) | Lead VM build + H1 decision, or accept risk explicitly |
| 6 | Recovery plan exists | **DONE** (plan) / possession check **PENDING** *(pre-unlock)* | `docs/hardware-test-plan.md:43-49`, `docs/boot-process.md:62-71`, C.2 factory SHA in `docs/boot-shim.md`; detailed plan `research/recovery-plan.md` (2026-12-20) | Owner confirms matching factory image + tools in hand before unlock |
| 7 | Android data backup | **BLOCKED** *(pre-unlock)* | Precondition `docs/hardware-test-plan.md:15`; `docs/backup-checklist.md` exists on disk, **0/50 boxes ticked**, no completion evidence | Complete checklist or record sacrificial-device decision |
| 8 | LineageOS-vs-stock discrepancy resolved | **BLOCKED** *(pre-unlock)* | `device/hardware-report.md:7-14` owner note vs stock self-report | Read-only re-check (§ "Discrepancy resolution step") |
| 9 | OEM-unlock toggle availability (incl. Verizon exclusion) | **PENDING** *(pre-unlock, needs reboot consent)* | `docs/hardware-test-plan.md:14`; Phase D deferred, `device/hardware-report.md:88-92` | `fastboot getvar` set after explicit reboot consent (`docs/debugging.md` Phase D) |

## Gate 1 — TAIMEN kernel boots QEMU [C.7/C.8] — DONE (host scope)

Evidence:

- C.7 (`b3a5f37`): own TAIMEN `bsd` (15,854,296 B, SHA256
  `8975d828…23db`) boots through the shim on QEMU `virt` to the
  `root device:` prompt; log `tests/fixtures/taimen-qemu-boot.log`.
  `docs/boot-shim.md` §C.7, `README.md:53-58`.
- C.8 (`3fa0308`): `kernel/TAIMENRD` + `rdsetroot`-embedded `mr.fs`
  boots via shim to the installer prompt at EL1 and EL2, plus an
  interactive expect session (`halt -p` powerdown). Logs:
  `tests/fixtures/taimenrd-qemu-boot.log`,
  `tests/fixtures/taimenrd-qemu-el2.log`,
  `tests/fixtures/taimenrd-expect.log` (all three end at the
  `(I)nstall, (U)pgrade…` prompt; re-verified at refresh —
  `grep -c qcuartdm` = 0 in each, the expected clean skip);
  artifact 15,854,272 B, SHA256 `d7e82520…`. `docs/boot-shim.md` §C.8,
  `README.md:59-64`.
- Predecessors: stock OpenBSD 8.0 `bsd.rd` through the shim (C.4,
  `7219d5f`, `tests/fixtures/obsd-qemu-boot.log`) and the EL2 entry
  path incl. the real `x29` VBAR_EL2 shim-bug fix (C.5, `f868665`,
  `tests/fixtures/obsd-qemu-el2.log`).

Caveat (unchanged): QEMU `virt` console is PL011. Zero `qcuartdm`
lines appear in any fixture log (verified: `grep -c qcuartdm
tests/fixtures/taimen*.log` = 0) — clean skip on a DTB with no UARTDM
node. This proves kernel/shim integration, **not** MSM UARTDM hardware
behavior (`README.md:81-84`, `docs/boot-shim.md` §C.7).

## Gate 2 — Bootimg builder tested [C.8] — DONE (host scope)

Evidence:

- Builder: `tools/mkbootimg_v0.py` clones the stock v0 layout
  (page 4096, kernel `0x8000`, ramdisk `0x1000000`, tags `0x100`,
  `os_version 0x1600014a`) with `--compress {none,gzip,lz4}` and
  `--append-dtb` (`SUPPORTED_COMPRESSIONS`, `compress_kernel()`).
  Compressing variant + Image-header shim landed in C.5 (`f868665`:
  `boot/image_header.S`, `shim-image.bin` target in `boot/Makefile`,
  builder round-trip through `tools/bootimg_info.py`).
- E2E test: `tests/build_bootimg_e2e.sh` (C.8, `3fa0308`) builds
  `shim-image.bin` (`TEST_HARNESS=0`), generates a tiny DTB with `dtc`,
  builds gzip (and lz4-if-available) images for stock/`TAIMENRD`
  payloads padded to 41,943,040 B, and asserts via `bootimg_info.py`
  JSON: `appended_dtb`, ramdisk size, header v0 + stock addresses,
  total size. LZ4/`TAIMENRD` variants SKIP (not FAIL) when the lz4
  python module / payload is absent — see script header. **2026-12-20
  run: E2E 4/4 PASS** (stock + TAIMENRD × gzip/lz4, no FAIL/SKIP) —
  host scope only; ABL acceptance remains Gate 3.
- Host unit tests: **104 OK (2 skipped)**, re-run at this refresh
  (`python3 -m unittest discover -s tests`, incl.
  `tests/test_mkbootimg.py`, `tests/test_bootimg_info.py`,
  `tests/test_negative.py`, `tests/test_mrfs_extract.py`,
  `tests/test_fdt_check.py`, `tests/test_check_kernel_elf.py`);
  `docs/boot-shim.md` §C.8 recorded 33 at C.8 time. Stock `boot.img`
  fully decoded offline in C.2 (`2366e64`): kernel = LZ4 frame
  14,594,715 B + appended FDT 392,041 B, ramdisk = gzip→newc-cpio,
  `dtbo.img` 13 entries (idx 12), `vbmeta` AVB0/flags 0.

Caveat: host round-trip ≠ ABL acceptance. Which codec ABL expands is
Gate 3; the builder can already emit all three probe encodings.

## Gate 3 — ABL compression behavior — PENDING (probe pending)

What is known vs unknown (`docs/boot-shim.md` C.2, lines 41-44):
stock ships LZ4-frame + appended DTB, and elimination suggests the
shipped ABL expands LZ4F — but public CAF BootLib is gzip-only, so the
accepted codec set for *our* payloads is explicitly
**[VERIFY by post-unlock probe P1 gzip / P2 LZ4F / P0 raw]** (P3 legacy
LZ4 expected to reject, confirming frame-only). The shim itself needs
no kernel-field decompressor; its decompressed form must start with a
valid arm64 Image header (`ARM\x64` @+56) or ABL misclassifies it as a
32-bit kernel — the Image-header wrapper exists (`boot/image_header.S`,
C.5) but its ABL acceptance is part of the probe.

Probe (cannot run pre-unlock): dummy payloads varying ONE thing,
stock-v0 header cloned, marker to UARTDM + ramoops `0xb0000000`
(`docs/hardware-test-plan.md:24-30`). Until P1/P2/P0 settle, **every**
first `fastboot boot` is a blind codec guess.

Host-side probe preparation is now on disk, which removes the
preparation excuse but not the gate: `tools/make_probes.py` (untracked
working-tree tool) builds the P0 raw / P1 gzip / P2 lz4-frame dummy
images (`compress(stub) || donor_dtb`, stock v0 header, padded to
41,943,040 B, with a `manifest.txt` of sizes/SHA-256s) and writes
nothing to any device. Building the probes is DONE host-side;
*booting* them (`fastboot boot`) is exactly the post-unlock step this
gate waits for.

## Gate 4 — ABL load addresses / entry state — PENDING (probe pending)

Open unknowns (`docs/boot-shim.md:52-57`): decompressed-kernel load PA
(`kernel_addr 0x8000` + DRAM base `0x80000000` is hypothesis only),
DTB scratch PA (`tags 0x100` + base would collide with kernel @`0x8000`;
ABL must place the DTB elsewhere), ramdisk PA vs decompressed-kernel
span overlap (`image_size 0x2688000` vs ramdisk `0x1000000`+base),
final `x0` DTB PA, EL/cache state at entry, ramdisk preservation.
Do not assume any of these.

The same probe sweep settles them as a measured contract: load PA,
DTB PA, EL, cache state, initrd bounds
(`docs/hardware-test-plan.md:28-30`). Note the QEMU-measured shim state
(MMU/D-cache off, DAIF masked, EL1/EL2 both proven host-side) says
nothing about ABL's hand-off — that is exactly what the probes measure.

New host-side evidence (does not settle this gate):
`tools/merge_taimen_dtb.sh` (untracked) extracts the base DTB from
`boot.img` + DTBO entry 12 from `dtbo.img` and merges them with
`fdtoverlay`, then runs `tools/check_taimen_fdt.py`. **Re-run at this
refresh (2026-12-20): merged DTB PASS** — base alone FAILs only on
UART `status="disabled"`; merged PASSes all checks incl. frag106
`status="ok"` on `serial@0c1b0000` and 20 `/reserved-memory` children
(`merged_rc=0`). This proves the *static* base+DTBO view the probes
will append. It does **not** prove the ABL runtime tree: the script
itself warns, and `research/c9-hw-data.md` §7 agrees, that ABL
patching stays **[UNKNOWN]** — final `/memory/reg` (shipped
`0x0/0x0`), assembled `/chosen/bootargs`, `linux,initrd-start/end`,
final DTB load PA, runtime phandle numbering, and clock/pin state at
handoff. Do not treat merged-PASS as load-PA/entry evidence.

## Gate 5 — UARTDM build + attach integrated [C.6/C.9 in flight] — PENDING

Sub-statuses (do not collapse):

- **Build: DONE (C.6 committed scope).** C.6 (`5fc3018`): OpenBSD 8.0
  VM builds TAIMEN `bsd` 15,854,296 B (SHA256 `dae0ca5e…`) with
  `qcuartdm_fdt.o` linked; `patches/0001-qcuartdm-driver.patch`
  applies clean to pristine 8.0. Integration: `kernel/TAIMEN` /
  `kernel/TAIMENRD` (`qcuartdm* at fdt?`), `kernel/qcuartdm.c`,
  consinit slot 9 (`research/early-console.md`). C.7 regenerated the
  patch with the `fdt_find_cons()` cast audit
  (`research/fdt-cons-audit.md`, `b3a5f37`). This DONE covers the
  *committed C.6/C.7 console driver only* — not the C.9 working-tree
  GCC/TLMM/tty below, for which no tree build exists yet.
- **Attach on fake nodes: DONE (host).** `research/uartdm-attach-test.md`
  (C.8, `3fa0308`): four QEMU variants prove (A/D) stdout→UARTDM over a
  non-UARTDM window hangs in the unbounded `cnputc` spin, (B)
  attach-only (stdout stays PL011) boots normally with
  `qcuartdm0 at mainbus0`, (C) `status="disabled"` non-stdout nodes
  are silently skipped. Predicted real-HW lines:
  `qcuartdm0 at simplebus0: console` + one bare unit (key on the
  `: console` suffix, not the unit number).
- **Attach on real UARTDM hardware: PENDING.** No MSM UARTDM model
  exists in QEMU; the driver has never touched a real `0xc1b0000`
  window. Standing risks: firmware-left clock/baud assumption,
  unbounded TX/RX spins (working-tree `kernel/qcuartdm.c` console
  spins at `:335/:353/:356/:368`, tty-path spins at `:816/:820/:838`
  — `research/c9-review.md` H5) turning a dead clock into a hang
  indistinguishable from a codec/PA failure (F1/F2 in the attach-test
  research), DTBO-dependent `status disabled→ok` (frag 106;
  base-DTB-only boots get a live console with no attach line —
  correct, don't debug as a miss). Merged-DTB PASS (Gate 4) proves
  the overlay sets `ok` in the static tree; whether ABL programs the
  `uart_console_active` pins (gpio4/gpio5) and leaves GCC clocks on
  at handoff remains **[UNKNOWN]** (`research/c9-hw-data.md` §7.4).
- **C.9 in flight: PENDING (present in working tree, NOT VM-built).**
  Since the first audit the working tree gained, untracked except
  where noted: `kernel/qc8998gcc.c` (381 lines, GCC enable-only v0;
  renamed from the `qcgcc8998.c` name in `research/c9-review.md`'s
  snapshot) and `kernel/qc8998tlmm.c` (609 lines, TLMM v0);
  `kernel/TAIMEN:122-123` / `kernel/TAIMENRD:139-140` now carry
  `qc8998gcc* at fdt? early 1` + `qc8998tlmm* at fdt? early 1`
  (tracked-modified, answering `research/c9-review.md` H4);
  `kernel/qcuartdm.c` (tracked-modified, 1221 lines) now carries the
  tty wedge (`cdev_tty_init` `:256`, `DV_TTY` `:269`) but still makes
  **no `clock_enable` call** (attach comment `:1097`; only
  `pinctrl_byname` at `:1105`; baud still assumes the firmware-left
  19.2 MHz source). `patches/0001` (tracked-modified) now embeds the
  tty driver (its preamble still says "polled console only" — stale),
  and `patches/0002-qcgcc8998.patch` / `0003-qctlmm8998.patch`
  (untracked) use the new `qc8998gcc`/`qc8998tlmm` names; all patch
  headers still state NOT tree-compiled / apply-check only, and
  `research/c9-review.md` (03:46 snapshot) records host syntax-compile
  rc=0 only, with H2/H3 (patch staleness/sequencing) to re-verify
  after the renames. **No lead VM build (`config TAIMEN{,RD}` + link
  + QEMU skip-clean) is evidenced in-repo. Roadmap C.9 scope: GCC
  clocks (UARTDM clock), TLMM, tty wedge
  (`docs/bringup-roadmap.md:50-51`, `docs/boot-shim.md:216-219`).**
- **Clock-ID finding (cross-link, load-bearing):**
  `research/c9-hw-data.md` §1/§3 extracted from the shipped base DTB
  shows taimen references GCC clocks by downstream magic cells —
  console UART `clocks = <0x3e 0x1e1965a3 0x3e 0x8f283c1d>`
  (`core`/`iface`, `:126-127`; "large arbitrary-looking u32 values,
  not small 0..N indices", `:76-78`; 338 GCC clock pairs in base,
  344 merged*). The C.9 GCC driver instead caps upstream-style IDs at
  `NUM_CLKS=190` and silently no-ops/freq-0 above it
  (`kernel/qc8998gcc.c:124`, `:307/:325/:352`), so — per
  `research/c9-review.md` **H1** — *none of the 8 real branch enables
  or UART rates can ever be reached by a DT-driven consumer on the
  ABL-merged runtime tree*; they work only with an upstream-style
  DTB. H1 is masked today only because qcuartdm never calls
  `clock_enable` and relies on firmware-left-on clocks (state itself
  UNKNOWN, `research/c9-hw-data.md:220-224`). A lead decision is owed
  and must be written into the GCC header: (a) accept HW-unusable v0
  for taimen (upstream-DTB only), or (b) a magic-ID→upstream-ID
  translation from downstream sources (not in c9-hw-data). Wiring
  `clock_enable` blindly would no-op anyway (c9-review M1).

Net: build+attach *integration scaffolding* is proven host-side for
the committed console driver; C.9 GCC/TLMM/tty exist on disk but are
unbuilt and, via H1, partly unreachable on taimen DT as written.
First real-HW console output remains a probe-era risk, mitigated only
by the shim's own polled UARTDM path (`boot/uart.c`) + ramoops
fallback channel during P1–P3.

## Gate 6 — Recovery plan — DONE (plan); possession check PENDING

Documented invariants (`docs/hardware-test-plan.md:43-49`,
`docs/boot-process.md:62-71`):

- `boot`/`dtbo`/`vbmeta` only ever via `fastboot boot` (RAM,
  non-persistent); stock slot (`_b`, currently active per
  `device/hardware-report.md:27`) stays bootable as fallback.
- Never `flash`/`erase`/`set_active`/`oem unlock_critical`, never
  relock with custom images, never downgrade bootloader firmware
  (ARB brick risk). Custom `vbmeta --flags 2` only if a probe proves
  it necessary, never combined with relock. Standard unlock only.
- Full stock factory images remain the recovery path while ABL is
  intact. C.2 verified the archive offline: `taimen-rp1a.201005.004.a1-factory-2f5c4987.zip`
  SHA256 `2f5c4987…06eb44f` (metadata in `docs/boot-shim.md` C.2;
  artifacts kept outside git under `/tmp/opencode/taimen-factory/`).
- Detailed plan now on disk: `research/recovery-plan.md` (595 lines,
  2026-12-20, untracked) — factory archive re-verified on host
  (SHA-256 full `2f5c4987…e44f`, `unzip -t` OK at both ZIP levels),
  Google `flash-all.sh` reviewed-not-executed, ABL-alive stepwise
  fastboot restore with per-step owner-auth tags, slot-consistent
  `boot`/`dtbo`/`vbmeta` rules, relock preconditions, ARB rollback
  warnings, and EDL/9008 treated as a STOP (no signed firehose known
  for retail taimen). It authorizes nothing by itself. This upgrades
  Gate 6 from "invariants documented" to "executable plan written";
  it does not upgrade the possession check below.

Pre-unlock possession check still owed by owner: the factory image
matching the *resolved* build (Gate 8) actually downloaded + SHA
verified locally, `adb`/`fastboot` available (`shell.nix`, roadmap M0),
and the USB-C cereal debug cable (`docs/debugging.md` serial section;
BLSP2 UART1 `0xc1b0000` @115200n8) on hand. A plan on paper is DONE;
recovery *capability* at unlock time is not yet evidenced in-repo.

## Gate 7 — Android data backup — BLOCKED

`docs/hardware-test-plan.md:15` precondition 3: "Backup or
sacrificial-device decision (unlock wipes userdata)." Unlock wipes
userdata exactly once, unavoidably (`docs/boot-process.md:64`,
`README.md:144-148`).

At refresh time there is still **no backup completion evidence in the
repo**. `docs/backup-checklist.md` now exists on disk (318 lines,
untracked in git) and defines the work — but verified at this refresh:
**0 of 50 `- [ ]` boxes ticked** (`grep -c '^- \[x\]'` = 0), §0
re-check dates blank, §11 LineageOS-resolution and §12 sign-off blank.
It records nothing done yet; this audit references it rather than
duplicating it. No checklist item is marked complete anywhere under
`docs/`/`device/`.

This gate BLOCKS the unlock decision until one of:

1. the owner works `docs/backup-checklist.md` to completion (personal
   data, accounts/2FA, photos/media, app data — per checklist) and
   records completion, or
2. the owner explicitly declares this device sacrificial (no data to
   preserve) in the decision record.

Until then: **NO-GO** (see Recommendation).

## Gate 8 — LineageOS-vs-stock discrepancy — BLOCKED

Evidence conflict (`device/hardware-report.md:7-14`, owner note
2026-12-19): owner reports LineageOS installed; the device
self-reports stock `google/taimen:11/RP1A.201005.004.A1/6934943:user/release-keys`,
`flash.locked=1`, `verifiedbootstate=green`, stock 4.4.223 kernel,
slot `_b`, bootloader `TMZ30m`. None of that matches a LineageOS
install (expects lineage fingerprint, unlocked/orange). Factory-image
analysis (C.2) matches the *self-reported* build regardless.

Why this BLOCKS unlock: backup scope (Gate 7), the correct recovery
factory image (Gate 6), and the slot/device being unlocked all depend
on which OS is actually present. Unlocking the wrong assumption risks
restoring the wrong build or wiping data the owner believed was
already custom-ROM state (or vice versa).

### Discrepancy resolution step (read-only, pre-unlock)

1. Owner states current-belief OS + which physical device/slot it was
   seen on, and when the stock build could have returned (re-flash?
   other slot? other device?). Record verbatim in an addendum to
   `device/hardware-report.md`.
2. Re-run the Android-side read-only set from `docs/debugging.md`
   Phase C on the target unit (no reboot, no state change): all ten
   `getprop` identification props, `uname -a`, `/proc/cpuinfo`,
   `/proc/meminfo`. Compare against the 2026-12-19 table
   (`device/hardware-report.md:18-45`): fingerprint/build ID/
   incremental/vendor fingerprint, `ro.boot.flash.locked`,
   `ro.boot.verifiedbootstate`, `ro.boot.slot_suffix`,
   `ro.bootloader`.
3. Branch:
   - Re-check still stock+locked+green → treat owner memory as stale
     (reverted/other-slot/other-device); proceed on the stock
     assumption; factory image = Gate 6 build; backup scope = stock
     userdata.
   - Re-check shows lineage fingerprint / orange → STOP: the
     hardware-report baseline is wrong; re-collect identification,
     re-pick the matching recovery image, and re-scope backup before
     any further gate work. Do not reuse C.2 stock assumptions for
     that unit.
4. Append the dated re-check + branch outcome to
   `device/hardware-report.md` (sanitized: no IMEI/Android ID/serials)
   and flip this gate to DONE only then.

## Gate 9 — OEM-unlock toggle / Verizon exclusion — PENDING (needs reboot consent)

`docs/hardware-test-plan.md:14`: "OEM-unlock toggle availability
(Verizon units can never unlock)." Current evidence: Android-side
`flash.locked=1` (locked) only. The fastboot-side confirmation
(`getvar product/unlocked/current-slot/version-bootloader/secure`,
`docs/debugging.md` Phase D) was **never collected** — Phase D is
explicitly deferred (`device/hardware-report.md:88-92`,
`docs/bringup-roadmap.md:29-30` order: offline analysis first).

This gate needs `adb reboot bootloader` (state-changing) → explicit
owner reboot consent first, then read-only `getvar` only (never
`unlock`/`flash`/`erase`/`set_active`/`oem` in Phase D). Until the
toggle is confirmed present/available on *this* unit, unlockability
is assumed, not proven — a Verizon-locked unit would make the whole
probe plan moot after a wipe elsewhere. Treat as GO-blocking
alongside Gates 7–8.

Related preconditions already DONE: Android-side state re-check
(fingerprint/locked/green/slot) collected 2026-12-19
(`device/hardware-report.md`, C/C.1) — subject to Gate 8 re-verification
above; slot `_b` recorded as the fallback to preserve.

## Recommendation — NO-GO for unlock authorization (2026-12-20 refresh)

**NO-GO (unchanged).** Do not authorize `fastboot flashing unlock`
yet. Host work (C.9 VM build + H1 decision, probe-payload
preparation, backup execution) is unaffected and should continue.

Rationale, in gate order: Gates 1, 2, 6(plan) are DONE and stronger
than at first audit — the host chain (shim → TAIMENRD installer,
EL1+EL2) and the bootimg builder (E2E 4/4, all three probe encodings
+ appended DTB, `tools/make_probes.py` ready) are proven, the static
merged DTB PASSes, and `research/recovery-plan.md` is written. But
every flip condition below is still unmet: Gates 7 and 8 BLOCK
(backup checklist exists but 0/50 ticked; OS identity unresolved) and
Gate 9 is unverified; Gates 3–5 mean first device contact would still
be blind on codec, load PAs/entry state, and real-UARTDM behavior
(incl. hang modes F1/F2 where bootloader output then silence is the
expected failure shape, not a panic), now sharpened by the H1
clock-ID finding (taimen magic clock IDs unreachable by the C.9 GCC
driver; firmware clock/pin handoff state UNKNOWN). Probes
P1/P2/P0/P3 can only run *after* unlock — which is precisely why the
pre-unlock gates must be airtight first: unlock is a one-way userdata
wipe in exchange for information we cannot otherwise get. C.9/C.8
host evidence shrinks host-side risk; it does not touch the wipe,
identity, or toggle gates, so it cannot flip this recommendation.

Conditions to flip to GO (all pre-unlock items DONE, then a fresh
explicit owner decision minute):

1. Gate 7: `docs/backup-checklist.md` complete, or sacrificial-device
   decision recorded.
2. Gate 8: discrepancy resolution step executed; dated re-check
   appended to `device/hardware-report.md`; recovery build chosen
   from the *resolved* OS identity.
3. Gate 9: Phase D `getvar` set collected after reboot consent;
   OEM-unlock toggle confirmed available (Verizon excluded);
   `unlocked= [no]`, `current-slot` consistent with `_b` fallback plan.
4. Gate 6 possession: resolved-build factory image downloaded + SHA
   verified; `adb`/`fastboot` + cereal cable in hand.
5. Gate 5 risk explicitly accepted *or* mitigated: C.9 GCC/TLMM/tty
   VM-built (`config TAIMEN{,RD}` + link + QEMU skip-clean recorded)
   **and** the H1 clock-ID decision written into the GCC header
   (accept upstream-DTB-only v0, or magic-ID translation), or owner
   accepts shim-polled-UARTDM + ramoops-only first light with F1/F2
   hang risk and firmware-left clock/pin assumptions stated.
6. Owner authorizes the probe scope by name: dummy-payload
   `fastboot boot` sweep P1/P2/P0/P3 only, stock `_b` untouched, no
   flash/erase/slot changes — with `fastboot flashing unlock` itself
   requiring renewed explicit consent at execution time.

Even under GO, the first authorized device actions remain read-only
re-checks and RAM-only `fastboot boot` probes. Any shim-on-device
step (`docs/hardware-test-plan.md` §"Shim-on-device sequence") follows
only after the probe sweep returns a measured contract (codec, load
PA, DTB PA, EL, cache, initrd bounds).

## Evidence index

| Item | Pointer |
|---|---|
| Phase commits | C.8 `3fa0308`, C.7 `b3a5f37`, C.6 `5fc3018`, C.5 `f868665`, C.4 `7219d5f`, C.3 `65f0f9c`, C.2 `2366e64`, C.1 `5a2ecef`, C `7189673`, A `12e232a` (this clone, `git log --oneline`; supersedes first audit's mireo hashes) |
| QEMU logs | `tests/fixtures/taimen-qemu-boot.log`, `taimenrd-qemu-boot.log`, `taimenrd-qemu-el2.log`, `taimenrd-expect.log`, `obsd-qemu-boot.log`, `obsd-qemu-el2.log` |
| Kernel artifacts (docs) | TAIMEN `bsd` SHA `8975d828…` (C.7) / `dae0ca5e…` (C.6 first build); TAIMENRD SHA `d7e82520…` (C.8) — `docs/boot-shim.md` §C.6–C.8 |
| Builder/tests | `tools/mkbootimg_v0.py`, `tools/bootimg_info.py`, `tests/build_bootimg_e2e.sh` (E2E 4/4, 2026-12-20), `tools/make_probes.py` (P0/P1/P2 prep, untracked); host tests 104 OK (2 skipped) re-run 2026-12-20 |
| Merged DTB | `tools/merge_taimen_dtb.sh` + `tools/check_taimen_fdt.py` — merged PASS re-run 2026-12-20 (base FAIL uart-disabled → merged PASS frag106 `ok`); static tree only, ABL runtime UNKNOWN (`research/c9-hw-data.md` §7) |
| UARTDM | `kernel/qcuartdm.c` (working tree: tty wedge, no `clock_enable`), `kernel/TAIMEN`, `kernel/TAIMENRD`, `patches/0001-qcuartdm-driver.patch`, `research/early-console.md`, `research/fdt-cons-audit.md`, `research/uartdm-attach-test.md`, `research/uartdm-tty-test.md` |
| C.9 in flight | untracked `kernel/qc8998gcc.c` (381 l.), `kernel/qc8998tlmm.c` (609 l.); `qc8998gcc/tlmm* at fdt? early 1` in `kernel/TAIMEN:122-123`/`TAIMENRD:139-140` (working tree); `patches/0002-qcgcc8998.patch`, `0003-qctlmm8998.patch` (headers: NOT tree-compiled; no VM build evidenced) |
| C.9 hardware data | `research/c9-hw-data.md` (GCC/TLMM/UART extraction; §1/§3 magic clock IDs e.g. UART core `0x1e1965a3`); `research/c9-review.md` H1 (IDs unreachable on taimen DT), H2–H5; `research/c9-config-audit.md` |
| Recovery plan | `research/recovery-plan.md` (2026-12-20, untracked) — archive SHA re-verified, ABL-alive restore procedure, EDL STOP; possession check still owed (Gate 6) |
| Device baseline | `device/hardware-report.md` (2026-12-19, locked/green/_b, stock fingerprint) + owner-note discrepancy `:7-14` |
| Plans/rules | `docs/hardware-test-plan.md`, `docs/boot-process.md` (AVB rules), `docs/boot-shim.md` (C.2–C.8 evidence), `docs/bringup-roadmap.md`, `docs/debugging.md`, `README.md` safety rules |
| Backup | `docs/backup-checklist.md` — exists on disk (untracked), **0/50 ticked** at 2026-12-20 refresh; Gate 7 references it, does not duplicate it |
