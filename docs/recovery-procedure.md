# Recovery / unlock risk procedure — taimen factory restore

> **This document authorizes no execution by itself.** It is a
> read-only synthesis of `research/recovery-plan.md`,
> `docs/backup-checklist.md`, `docs/hardware-readiness.md`, and
> `docs/unlock-decision.md`. Every device-changing step below is
> tagged **`[OWNER-AUTH REQUIRED — DEVICE-CHANGING]`**; do not run a
> tagged step until the device owner explicitly authorizes that step,
> after seeing its stated consequences. Untagged steps are host-only
> or read-only device queries. A reboot into/out of the bootloader is
> device-changing for this project (`docs/debugging.md` Phase D), so
> it is tagged too. No `adb`/`fastboot` command was run against any
> device to write this document.

Labels used throughout:

- **[VERIFIED-HOST]** — re-checked host-side in this session
  (2026-12-20): archive SHA-256/size, `unzip -l` at both ZIP levels,
  nested-ZIP SHA-256, `android-info.txt`, Google flash-script text
  (read via `unzip -p`, never executed), `tools/recovery_dryrun.sh`
  PASS. No device contact.
- **[VERIFIED-DOC]** — recorded in cited repo docs from prior
  offline/read-only work (Phase C.2 parse, 2026-12-19 device report).
  Not re-run against a device here.
- **[ASSUMED]** — true only if still true when used; must be
  re-checked fresh (device state, slot contents, OS identity).
- **[UNKNOWN]** — not established by anything in this repo; the
  procedure must stop rather than assume.
- **[VERIFY-AT-TIME]** — a value the procedure itself must read
  fresh at execution time, before the step that depends on it.

## 0. Factory archive — SHA verification across docs

Archive: `taimen-rp1a.201005.004.a1-factory-2f5c4987.zip`,
1,796,456,164 B, expected SHA-256
`2f5c4987a8e1c29bb2843d7f7d36721d52f2eb25a0fe4c74b3590e34a06eb44f`.
Matches build `RP1A.201005.004.A1` (6934943), bootloader `TMZ30m`,
baseband `g8998-00034-2006052136` **[VERIFIED-HOST]** (D.5: durable copy on fastboot host P53 at
`/mnt/data/taimen-factory/` re-hashed, `verify_backup.sh` PASS
there; `/tmp/opencode/taimen-factory/` staging copy is ephemeral
and per-host — always re-verify on the host that will run
fastboot).

| Reference | Form | Match |
|---|---|---|
| `research/recovery-plan.md` §1 (c9 branch) | full hash + size | ✅ [VERIFIED-HOST] |
| `docs/backup-checklist.md` §10 (c9 branch) | full hash + size | ✅ |
| `docs/unlock-decision.md` §5 (c9 branch) | full hash | ✅ |
| `research/bootloader-analysis.md:305-306` | full hash | ✅ |
| `tools/recovery_dryrun.sh:41-42`, `tools/verify_backup.sh` (c9) | full hash (+ size) | ✅ |
| `docs/boot-shim.md:11-12`, `docs/hardware-readiness.md` Gate 6 | truncated `2f5c4987…06eb44f` | ✅ consistent suffix |
| `research/recovery-plan.md` §5.1, `docs/hardware-readiness.md` Gate 6 | truncated `…e44f` / `…eb44f` | ✅ consistent suffix |
| `device/hardware-report.md:43` | filename suffix `factory-6934943.zip` (no hash) | ⚠️ **filename differs** — that doc itself flags it **[VERIFY filename/URL when downloading]** (`6934943` is the build incremental, not the archive-hash suffix used everywhere else). Not a SHA mismatch, but do not fetch by that name blind; verify by SHA-256 after download. |

Nested archive **[VERIFIED-HOST]**:
`image-taimen-rp1a.201005.004.a1.zip` (1,737,041,591 B), SHA-256
`ad3c32db1a184a16bb258ca71d570530dc3ae2b8499f4c14deb6f8b5c951eea1`
(matching `research/recovery-plan.md` §1); inner members
`android-info.txt` (106 B), `boot.img` (41,943,040 B), `dtbo.img`
(8,388,608 B), `vbmeta.img` (4,096 B), `system.img`/`vendor.img`/
`system_other.img`. `android-info.txt` requires `board=taimen`,
`version-bootloader=TMZ30m`,
`version-baseband=g8998-00034-2006052136` **[VERIFIED-HOST]**.
Stock `vbmeta.img`: SHA256_RSA2048, rollback_index 0, **flags 0**
**[VERIFIED-DOC]** (`research/recovery-plan.md` §1, C.2 parse).

## 1. Data-loss certainties

### Certain (documented, unavoidable)

| Event | Consequence | Evidence |
|---|---|---|
| `fastboot flashing unlock` | **Erases userdata, once, irreversibly**: internal storage, apps, app data, accounts, settings as they exist at that moment. No undo. | `docs/backup-checklist.md` preamble/§12; `docs/boot-process.md:64`; `docs/unlock-decision.md` §3 |
| `fastboot -w update …` (§3.4 step 14) | **Erases userdata**, then flashes the slot-consistent stock set. | `research/recovery-plan.md` §2/§5.4; Google images page (plan §9) |
| Factory restore (any variant) | Restores stock OS **only** — never personal data. It never replaces the backup checklist. | `docs/backup-checklist.md` §10 |
| Relocking / reflashing stock after a wipe | Does **not** bring erased data back. | `docs/backup-checklist.md`; `docs/unlock-decision.md` §3 |
| Wrong-slot / wrong-build `boot`+`dtbo`+`vbmeta` set on a **locked** ABL | Verification failure is fatal (red state): the slot will not boot until a consistent stock set is restored (§3/§6). | `research/recovery-plan.md` §6; `docs/boot-process.md:65` |
| Relock over a custom/mismatched set | Can leave a device that locked ABL refuses to boot — the classic project-named brick. | `docs/boot-process.md:67`; `research/recovery-plan.md` §7 |

### Assumed / not established — do not rely on these

- **[ASSUMED]** Device state still matches the 2026-12-19 report
  (locked, `green`, slot `_b`, `TMZ30m`, stock fingerprint). OTAs
  swap slots and bump versions; re-check fresh (§2, §3.2). The
  LineageOS-vs-stock discrepancy is **resolved (D.1: stock)**
  (`device/hardware-report.md` owner note + addendum) — archive
  choice is matched to the resolved stock build `RP1A.201005.004.A1`.
- **[ASSUMED]** `fastboot boot` writes nothing and wipes nothing
  (RAM-only, non-persistent) — project design invariant
  (`docs/hardware-test-plan.md:8`), never yet exercised on this
  device.
- **[UNKNOWN]** Whether a *locked* ABL accepts every step of
  `fastboot -w update` for this build (no flashing has ever been
  done in this project). Procedure stops at first rejection (§3.4).
- **[UNKNOWN]** Whether `require version-bootloader=TMZ30m` is
  equality or minimum for this build; what `avb_stored_rollback_indexes`
  currently holds (read **[VERIFY-AT-TIME]** in §3.2 before flashing).
- **[UNKNOWN]** eSIM/profile, app-licence, and DRM survival across
  a wipe for this unit — `docs/backup-checklist.md` §7 requires
  carrier confirmation; assume nothing survives until checked.
- **[UNKNOWN]** Any recovery at all if ABL/XBL execution is lost
  (EDL, §6 row 3): no signed firehose programmer for retail taimen
  is known.

## 2. Preconditions — pointers (this doc duplicates none of them)

Do not start §3 until every pointer below has been re-checked *at
use time*; statuses quoted are the 2026-12-20 audit snapshot, not
live facts.

- **Backup complete or device declared sacrificial** —
  `docs/backup-checklist.md` §0–§12 (verify-by-opening, §9; two
  independent copies; §11 discrepancy step; §12 sign-off). Gate 7
  status (D.7, 2026-12-20): checklist itself **4/50** (files scope:
  photos/videos, documents/downloads, contacts `.vcf`; Music
  excluded by owner); remainder covered by the owner's typed
  partial-sacrifice/data-loss acknowledgement in
  `docs/unlock-decision.md` §7 — not backed up, not ticked. Host
  helper: `tools/verify_backup.sh` (host-only; prints ticks unchecked).
- **OS identity resolved** — Gate 8 (**RESOLVED**, D.1 stock
  verdict appended to `device/hardware-report.md`); recovery build
  matched to the resolved stock identity before trusting the §0
  archive for that unit (`docs/unlock-decision.md` §6).
- **Unlockability** — Gate 9 (D.7 status): Phase D `fastboot
  getvar` recorded (D.2; ABL answers only `product`); toggle
  present/supported on *this* unit (`supported=1`, previous
  `allowed=0`) and **owner-confirmed enabled 2026-12-20 — no new
  readback in D.7** (`docs/unlock-decision.md` §6/§8).
- **Recovery capability in hand** — Gate 6 possession check
  (**DONE**, D.5): resolved-build factory image SHA-256 verified on
  durable storage (P53 `/mnt/data/taimen-factory/`, not only
  `/tmp`), `adb`/`fastboot` present on P53, serial-free diagnostics
  ready (CDC ACM primary; cereal optional fallback only, not
  required) (`docs/unlock-decision.md` §5/§6).
- **GO criteria overall** — `docs/unlock-decision.md` §6–§7:
  D.7 documented the owner's data-loss acknowledgement (Gate 7
  declaration alternative) and owner-confirmed OEM toggle, so the
  packet is ready for a *separate final decision*; execution
  remains **NO-GO** until the §7 GO box, Gate 5/Gates 3/4
  acceptances and the renewed consent line are signed. This
  recovery procedure does **not** substitute for that packet.
- **Host-side dry run** — `tools/recovery_dryrun.sh` (host-only,
  never invokes `adb`/`fastboot`): SHA-256 + `unzip -t` at both ZIP
  levels + inventory + `android-info.txt` vs the docs device record.
  **[VERIFIED-HOST]** PASS this session.
- **Charge/cable/host** — battery comfortably above half,
  known-good USB-C cable, single expected device enumerated
  (`docs/backup-checklist.md` §12; §3.2 step 6 below).

## 3. Factory restore — ABL alive path (manual stepwise)

Scope: a future authorized experiment has damaged the active slot
and stock Android is required again. ABL fastboot responding is the
entry condition; if ABL does not respond, go to §6 row 3 / §4-C of
`research/recovery-plan.md` — **stop**, do not improvise.

### Why manual steps, not `flash-all.sh`

Google's scripts (read, never executed, **[VERIFIED-HOST]**) run:
version gate (fastboot ≥ 28.0.2) → `flash bootloader` →
`reboot-bootloader` → `sleep 5` → `flash radio` →
`reboot-bootloader` → `sleep 5` → `fastboot -w update <inner zip>`
(`flash-all.sh` only; `flash-base.sh` stops after radio). Hazards:
**no `set -e`, no error checking between steps** — a failed flash
does not stop the sequence; scripts contain no unlock step and no
slot handling. Prefer the manual sequence below, checking exit
status and re-enumeration after every step, **stopping on first
failure** (`research/recovery-plan.md` §2).

### 3.1 Pre-checks (host-only, untagged)

1. `sha256sum` + `unzip -t` on the outer archive (§0); full hash
   must match `2f5c4987…06eb44f`. Mismatch ⇒ **STOP**.
   (Or run `tools/recovery_dryrun.sh`.)
2. Extract the *outer* zip fresh into a clean working directory.
   Do **not** reuse the partial `/tmp/opencode/taimen-factory/inner/`
   subset (no bootloader/radio images; nested zip renamed to
   `image-taimen.zip`, which `flash-all.sh` does not expect)
   **[VERIFIED-DOC]** (`research/recovery-plan.md` §1). Confirm
   members: `bootloader-taimen-tmz30m.img`,
   `radio-taimen-g8998-00034-2006052136.img`, flash scripts,
   `image-taimen-rp1a.201005.004.a1.zip`; list the inner zip and
   confirm `android-info.txt` (§0).
3. Confirm platform-tools `fastboot --version` ≥ 28.0.2 (Google's
   gate; `shell.nix`/`nix develop` provides tools).
4. State the cost aloud before authorizing anything later:
   step 14 below erases userdata; so does any unlock (§1).

### 3.2 Enter fastboot and read state

5. `[OWNER-AUTH REQUIRED — DEVICE-CHANGING]` Enter bootloader mode:
   `adb reboot bootloader` from Android, or power-off + Vol− combo.
   (Reboots the device; writes no partition.)
6. Read-only: `fastboot devices` — exactly one `taimen`. Any other
   count ⇒ **STOP**.
7. Read-only: record `getvar product` (expect `taimen`),
   `current-slot`, `unlocked`, `version-bootloader`,
   `version-baseband`, `secure`, `slot-count`, `avb_version`,
   `avb_stored_rollback_indexes` **[VERIFY-AT-TIME]** (record
   "not supported" where ABL says so). **Stop conditions:** product
   is not `taimen`; `version-bootloader` is newer than the archive's
   `TMZ30m` and cannot be reconciled (§6 row 2 — ARB); stored AVB
   rollback index exceeds the stock `vbmeta` rollback_index 0
   (§6 row 2); device count wrong in step 6.

### 3.3 Least-destructive branch first (optional)

8. *Only if* the other slot is **verified stock and bootable**
   (fingerprint/locked/`green` evidence, §3.5 — **[ASSUMED]** until
   verified): `[OWNER-AUTH REQUIRED — DEVICE-CHANGING]`
   `fastboot set_active <stock-slot>`, then
   `[OWNER-AUTH REQUIRED — DEVICE-CHANGING]` `fastboot reboot`;
   verify per §3.5. A verified stock boot here makes §3.4
   unnecessary. `set_active` persists slot priority but writes no
   partition. **Never `set_active` to an unverified slot** — `_b`
   is not permanently "the safe slot" (OTAs swap it).

### 3.4 Full stock flash (manual equivalent of `flash-all.sh`)

Run from the fresh extraction directory (§3.1 step 2). Check every
exit status; re-run `fastboot devices` after each reboot step;
**stop on first failure or ABL rejection** — do not retry blind,
do not improvise an unlock mid-procedure.

9. Locked-device note: Google's scripts contain no unlock step. If
   step 7 showed `unlocked=[no]`, proceed stepwise and stop at the
   first ABL rejection. `[OWNER-AUTH REQUIRED — DEVICE-CHANGING]`
   `fastboot flashing unlock` is a *separate* owner decision (it
   erases userdata, §1; needs the OEM-unlock toggle path;
   `docs/unlock-decision.md` §7 renewed consent). `unlock_critical`
   is prohibited by project rules in all cases.
10. `[OWNER-AUTH REQUIRED — DEVICE-CHANGING]`
    `fastboot flash bootloader bootloader-taimen-tmz30m.img`
    (Safe only because it restores the same `TMZ30m` verified in
    step 7; if step 7 showed newer ⇒ already stopped, §6 row 2.
    No hand-rolled `--slot=` variant for bootloader/radio.)
11. `[OWNER-AUTH REQUIRED — DEVICE-CHANGING]`
    `fastboot reboot-bootloader`; wait ≥5 s; re-confirm
    `fastboot devices`, `product`, `version-bootloader` (read-only).
12. `[OWNER-AUTH REQUIRED — DEVICE-CHANGING]`
    `fastboot flash radio radio-taimen-g8998-00034-2006052136.img`
13. `[OWNER-AUTH REQUIRED — DEVICE-CHANGING]`
    `fastboot reboot-bootloader`; wait ≥5 s; `fastboot devices`;
    re-record `current-slot` (read-only) in the log — this is the
    slot step 14 writes. Do not flash bootloader/radio experimentally
    outside this authorized restore.
14. `[OWNER-AUTH REQUIRED — DEVICE-CHANGING]` (**ERASES userdata**)
    `fastboot -w update image-taimen-rp1a.201005.004.a1.zip`
    Flashes `boot`/`dtbo`/`vbmeta`/`system`/`vendor`/`system_other`
    as one slot-consistent stock set (§4), after fastboot checks
    `android-info.txt` against the device (§0).
15. `[OWNER-AUTH REQUIRED — DEVICE-CHANGING]` `fastboot reboot`;
    let the first stock boot finish fully. Do not interrupt; do
    not relock yet (§5).

Partial alternative (discouraged): a slot-consistent stock trio
flash only if damage is *provably* limited to that trio and the
rest of the slot is verified stock. Prefer step 14 whenever slot
contents are not fully known — mixed-build slots are exactly the
failure this procedure prevents (`research/recovery-plan.md` §5.4).

### 3.5 Post-recovery verification (read-only)

16. `adb devices -l`; `adb shell getprop` for
    `ro.build.fingerprint` (expect
    `google/taimen/taimen:11/RP1A.201005.004.A1/6934943:user/release-keys`),
    `ro.build.id` (`RP1A.201005.004.A1`), `ro.bootloader`
    (`TMZ30m`), `ro.boot.slot_suffix` (record actual),
    `ro.boot.flash.locked`, `ro.boot.verifiedbootstate` (`green`
    if locked, `orange` if intentionally unlocked),
    `ro.product.device` (`taimen`) **[VERIFY-AT-TIME]**.
    Any mismatch (non-stock fingerprint, unexpected slot contents,
    `yellow`/`red`) ⇒ recovery is **not** complete: stop, keep the
    device unlocked, reassess with the owner. Record sanitized
    results only (no IMEI/serials/Android ID).

## 4. Slot rules (binding during restore)

From `research/recovery-plan.md` §6, `docs/boot-process.md`,
`docs/hardware-test-plan.md` — **[VERIFIED-DOC]** as written rules;
their on-device behaviour is **[ASSUMED]** until exercised.

- **One slot, one build:** `boot_<slot>`, `dtbo_<slot>`,
  `vbmeta_<slot>` (and, for a full update, that slot's
  `system`/`vendor`/`system_other`) come from the same build.
  Never flash `boot` to `_a` and `vbmeta`/`dtbo` to `_b`. ABL picks
  a slot, then libavb verifies that slot's `vbmeta` descriptors
  for `boot`/`dtbo` (hash) and `system`/`vendor` (hashtree), with
  DTBO entry `dtbo_idx=12` (stock, **[VERIFIED-DOC]**).
- **Confirm the target before authorizing:** bare
  `fastboot flash boot boot.img` targets the active slot;
  `boot_a` targets that slot explicitly. Read `current-slot`
  immediately before any flash (step 7/13) and log which form was
  intended. `fastboot -w update` writes the current slot as a set —
  that consistency is the point of step 14.
- **Locked vs unlocked:** locked ⇒ verification errors fatal (red);
  unlocked ⇒ non-fatal (orange) (`docs/boot-process.md:65`).
- **Recovery always restores stock `vbmeta` flags 0.** A custom
  `avbtool make_vbmeta_image --flags 2` image (same slot as custom
  `boot`/`dtbo` only, unlocked experiments only) is **prohibited in
  recovery** and must never be present at relock (§5). Prefer
  leaving stock `vbmeta` untouched for `fastboot boot` experiments
  (`research/recovery-plan.md` §6).
- **`fastboot boot <img>` is RAM-only** (requires unlocked;
  `[OWNER-AUTH REQUIRED — DEVICE-CHANGING]` reboot): writes no
  slot, cannot brick a slot, and is the only project-approved
  experimentation path. Flashing a slot is a deliberate authorized
  act (§3.4), never an iteration loop.
- Keep a known-good stock slot untouched as fallback; `_b` was it
  on 2026-12-19 **[ASSUMED — re-verify fresh, §3.2]**.
  `flash-all.sh` sets no slot and spells out no suffixes — do not
  hand-roll slot variants for bootloader/radio from it (§3.4).

## 5. Relock rules (separate decision — not part of un-bricking)

From `research/recovery-plan.md` §7, `docs/boot-process.md:67`.

- A device restored to stock but left unlocked (orange) is safe and
  recoverable. **Default: stay unlocked.** Relock is optional
  hardening with brick downside if rushed; it needs its own
  explicit owner decision, separate from authorizing §3.
- Preconditions, **all** required before relock is even proposed:
  (1) full stock factory flash completed (§3.4, incl.
  bootloader+radio — not a partial trio flash), *or* an equivalently
  complete verified-stock slot; (2) at least one fully successful
  stock Android boot on that slot with §3.5 verification passed;
  (3) no custom `--flags 2` `vbmeta`, custom `boot`/`dtbo`, or
  experimental image on the slot to be locked — and no unknown
  contents on the *other* slot either (clean up first).
- Then only: `[OWNER-AUTH REQUIRED — DEVICE-CHANGING]`
  `fastboot flashing lock` with on-device confirmation. Never
  combine relock with partial recovery, with a custom `vbmeta`, or
  "to see if it boots".
- After relock, verify `flash.locked=1` and
  `verifiedbootstate=green` read-only (§3.5). If not `green`, flash
  nothing experimentally; stop and reassess with the owner.

## 6. Failure scenarios

Each row: detection → recovery → stop-losses (hard limits).
Labels show what is established vs assumed for that row.

| # | Scenario | Detection | Recovery | Stop-losses (do not cross) |
|---|---|---|---|---|
| 1 | **Wrong-slot vbmeta** — `boot`/`dtbo`/`vbmeta` from different slots/builds on one slot **[VERIFIED-DOC rules; ASSUMED on-device shape]** | Locked: slot will not boot (red/fatal AVB), ABL/fastboot still responds. Unlocked: may boot orange with mismatched/unverified set — do not mistake "boots" for "consistent". §3.2 `current-slot` + §3.5 fingerprint/`verifiedbootstate` expose it. | ABL alive ⇒ §3.3 (`set_active` to a *verified* stock slot) or full §3.4 step 14 (`-w update` restores one consistent stock set incl. flags-0 `vbmeta`). Never patch by flashing a lone `vbmeta`/`boot` partition to "match". | No relock over the mismatched set (§5). No `--flags 2` custom `vbmeta` in recovery (§4). No `set_active` to an unverified slot. Stop and reassess if §3.5 shows `yellow`/`red`. |
| 2 | **ARB downgrade** — flashing bootloader/`vbmeta` below fused/stored rollback baseline **[VERIFIED-DOC mechanism (QFPROM/TZ-backed); ASSUMED consequence for this unit — never observed, nothing flashed yet]** | Pre-flash: §3.2 `version-bootloader` newer than `TMZ30m`, or `avb_stored_rollback_indexes` > stock `vbmeta` rollback_index 0 **[VERIFY-AT-TIME]**. During: ABL/fastboot rejects the flash **[VERIFY-AT-TIME]**. Post-downgrade (worst case): device will not boot at all ⇒ row 3. | Prevention only — there is no known undo once a fuse/rollback counter has advanced. If ABL still responds and rejection happened *before* any write: stop, obtain a factory archive at/above the device's current bootloader/baseband/rollback baseline, re-run §3.1 checks against it. Do not force the §0 (2020) archive onto a newer-baseline device on the assumption `require …=TMZ30m` means "minimum" **[UNKNOWN, §1]**. | **STOP before §3.4 step 10/14** if step 7 baselines exceed the archive's. Never retry a rejected bootloader/`vbmeta` flash with variations. Never downgrade, never `unlock_critical`, never create slot/bootloader-version skew deliberately. |
| 3 | **EDL brick** — ABL/XBL execution lost; no fastboot, no boot logo **[VERIFIED-DOC: no signed firehose known for retail taimen; recovery UNKNOWN]** | Host-side only: no `fastboot devices` entry, no logo/charging UI; `lsusb` shows Qualcomm HS-USB QDLoader 9008 (`05c6:9008`) **[VERIFY-AT-TIME]**. First rule out cable/port/charger (host-side swaps, no writes). | **None known — this row is a STOP, not a procedure** (`research/recovery-plan.md` §4-C/§8.2). Owner decision among: professional repair/service; sourcing a *verified-signed* taimen programmer through proper channels (none known today); or accepting the loss. Any future EDL write would itself need per-partition `[OWNER-AUTH REQUIRED — DEVICE-CHANGING]` with taimen layout (`xbl_a/b`, `abl_a/b`, …) verified beforehand. | Do not download/flash random or unsigned `prog_*` firehose loaders (rejected by fused PBL/XBL auth; wrong-layout writes can deepen the brick). Do not short test points / open the device on speculation. Do not flash `xbl`/`abl` experimentally — prevention (never flash firmware partitions, §3.4 step 13) is the EDL plan. |
| 4 | **Watchdog loop** — repeated reset cycle during/after an experimental boot **[VERIFIED-DOC expectation: `docs/hardware-test-plan.md:35-36` judges silent-shim boots by ramoops + watchdog loop; ASSUMED shape on HW]** | Device cycles (logo/shim banner repeats, or resets before Android) instead of settling; UART/ramoops show the same early record each pass. RAM-only `fastboot boot` experiments loop *without* slot damage; a flashed slot can loop persistently. | RAM-only case: stop sending boots; reboot to the stock slot (`adb reboot`/`fastboot reboot` per §3 tags) — nothing persistent to repair. Captured ramoops/UART record ⇒ back to probe triage (`docs/hardware-test-plan.md:39-41`: marker+hang ⇒ DTB/memory-map). Flashed-slot case: ABL alive ⇒ §3.3 or §3.4. | Do not keep flashing variants hoping the loop clears. Do not relock to "stabilize" it. Do not escalate a loop into firmware-partition flashes. Count/record loops, then stop and triage read-only. |
| 5 | **No-console boot** — kernel/shim output never reaches the CDC ACM console (or optional UARTDM) **[VERIFIED-DOC risk: dead-clock ⇒ unbounded `cnputc` spin ⇒ "bootloader output, then silence", indistinguishable from codec/PA failure (`docs/unlock-decision.md` §2; `docs/hardware-readiness.md` Gate 5); ASSUMED on HW — UART clock/pin handoff UNKNOWN]** | No marker/attach line on CDC ACM (and none on cereal cable @115200n8 (`0xc1b0000`) if attached); possible shapes: total silence after ABL, shim banner then silence, or live console with no `qcuartdm` attach line (correct when DTBO leaves UART `status="disabled"` — do not debug as a miss). Codec/PA failure (no marker at all) looks identical from outside ⇒ treat as one no-marker class first. | Judge by the second channel: ramoops `0xb0000000` record + shim's own polled-UARTDM prints (`boot/uart.c`) (`docs/hardware-test-plan.md:28-30,35-38`). RAM-only experiments: reboot to stock slot, nothing to repair. Verify cable/host settings host-side. Accept ramoops-only first light or stop — console absence alone never justifies flashing. | No `flash`/`erase`/`set_active` to chase console output. No blind codec/PA guessing beyond the authorized probe sweep (P1/P2/P0/P3, `docs/hardware-test-plan.md`). No relock. If neither UART nor ramoops yields a record, stop: that is a probe result, not a licence to escalate. |

## 7. Authorization restatement

This procedure is a synthesis for a future, separately authorized
restore. **It authorizes no step — not the unlock, not any flash,
not `set_active`, not relock, and not even the bootloader reboot
that §3.2 begins with.** Current project state per
`docs/unlock-decision.md` §7 / `docs/hardware-readiness.md`:
**NO-GO** (backup Gate 7 and OS-identity Gate 8 BLOCKED,
unlockability Gate 9 unverified, at audit time). *When* an owner
does authorize a step, obtain it per tagged step (§3), re-verify
§2 pointers and §0 SHA at that moment, and stop at the first
failed precondition rather than improvising around it.

## 8. Sources

- `research/recovery-plan.md` — archive evidence (§1), script review
  (§2), slot fallback (§3), decision tree (§4), stepwise ABL-alive
  restore (§5), slot rules (§6), relock (§7), ARB/EDL (§8),
  post-recovery verification (§10). Primary basis for §3–§6 here.
- `docs/backup-checklist.md` — data-loss consequence (§0/§12
  preamble), verify-by-opening (§9), factory image (§10),
  discrepancy (§11). Basis for §1/§2.
- `docs/hardware-readiness.md` — Gates 1–9; NO-GO recommendation and
  flip conditions; Gate 5 no-marker/F1–F2 risk, Gate 6 possession.
  Basis for §2/§6 rows 4–5.
- `docs/unlock-decision.md` — §3 data-loss statement, §5 recovery
  summary, §6 GO criteria, §7 decision/renewed consent, §8
  post-GO sequence. Basis for §2/§7.
- `docs/boot-process.md`, `docs/hardware-test-plan.md`,
  `device/hardware-report.md`, `docs/boot-shim.md` (C.2),
  `research/bootloader-analysis.md` — AVB/slot rules, probe triage,
  device baseline, factory parse (cited inline).
- Host verification this session (no device contact):
  `sha256sum` of the §0 archive; `unzip -l`/`unzip -p` (read-only)
  of both ZIP levels and `flash-all.sh`/`flash-base.sh`;
  `tools/recovery_dryrun.sh` PASS (exit 0). Flash scripts were
  read, never executed.
