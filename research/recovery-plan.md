# Factory recovery plan — taimen slot brick (ABL alive vs ABL dead)

Date: 2026-12-20. Type: read-only research, no device contact in this
task. This plan authorizes nothing by itself.

> **Authorization rule (applies to the whole document):** every
> device-changing step is tagged
> **`[OWNER-AUTH REQUIRED — DEVICE-CHANGING]`**. Do not run a tagged
> step until the device owner explicitly authorizes that step (after
> seeing the data-wipe / brick consequences stated beside it).
> Untagged steps are host-only or read-only device queries. A reboot
> into/out of the bootloader is device-changing for this project's
> purposes (see `docs/debugging.md` Phase D), so it is tagged too.

## 0. Scope and current device facts

Assumed scenario: a *future* authorized hardware experiment has
damaged/bricked the active A/B slot (e.g. a flashed `boot`/`dtbo`/
`vbmeta` set that will not boot), and recovery to stock Android is
required. This plan covers the stock-recovery path only; it is not a
procedure for experimental flashing.

Device state at last read-only report (`device/hardware-report.md`,
collected 2026-12-19; re-check before relying on any of it):

| Fact | Value |
|---|---|
| Device / codename | Pixel 2 XL / `taimen`, platform `msm8998` |
| Build | `google/taimen/taimen:11/RP1A.201005.004.A1/6934943:user/release-keys` |
| Bootloader | `TMZ30m` |
| Active slot at report time | `_b` (`ro.boot.slot_suffix=_b`) |
| Bootloader lock | LOCKED (`ro.boot.flash.locked=1`) |
| Verified boot | `green` (locked, OEM key) |

No unlock/flash has been authorized or performed yet (`README.md`
safety rules; `docs/hardware-test-plan.md` gate). The unresolved
LineageOS-vs-stock discrepancy in `device/hardware-report.md` must be
settled by a fresh read-only re-check before any future experiment —
it does not change the recovery archive choice below, because the
archive matches the *self-reported* build (see §1), but a changed
device state would (see rollback warning, §8).

## 1. Verified factory archive (the recovery source)

Archive named in the task: `taimen-rp1a.201005.004.a1-factory-2f5c4987.zip`,
expected location `/tmp/opencode/taimen-factory/` (named host: mireo).

Re-verified 2026-12-20 in this session at that path (host-local,
read-only host commands; this session's hostname was `p53`, so
re-verify on mireo before relying on the mireo copy — `/tmp` is
ephemeral and must not be assumed persistent):

```sh
sha256sum taimen-rp1a.201005.004.a1-factory-2f5c4987.zip
# 2f5c4987a8e1c29bb2843d7f7d36721d52f2eb25a0fe4c74b3590e34a06eb44f
unzip -l taimen-rp1a.201005.004.a1-factory-2f5c4987.zip   # listing only
unzip -t taimen-rp1a.201005.004.a1-factory-2f5c4987.zip   # integrity test
```

Result: size 1,796,456,164 B, SHA-256
`2f5c4987a8e1c29bb2843d7f7d36721d52f2eb25a0fe4c74b3590e34a06eb44f`
(matching `2f5c4987…e44f`), `unzip -t` OK at the outer level and,
for the nested image zip, at the inner level. This matches the
Phase C.2 verification recorded in `docs/boot-shim.md` and
`research/bootloader-analysis.md` §10 (verified before extraction;
scripts listed, never executed).

Outer listing (from `unzip -l`, not execution):

| Member | Size (B) |
|---|---|
| `taimen-rp1a.201005.004.a1/image-taimen-rp1a.201005.004.a1.zip` | 1,737,041,591 |
| `taimen-rp1a.201005.004.a1/bootloader-taimen-tmz30m.img` | 37,228,544 |
| `taimen-rp1a.201005.004.a1/radio-taimen-g8998-00034-2006052136.img` | 61,837,312 |
| `taimen-rp1a.201005.004.a1/flash-all.sh` | 1,095 |
| `taimen-rp1a.201005.004.a1/flash-base.sh` | 1,040 |
| `taimen-rp1a.201005.004.a1/flash-all.bat` | 978 |

Inner listing (`image-…zip`, via `unzip -l`; SHA-256 of the nested
zip file as stored under `inner/`:
`ad3c32db1a184a16bb258ca71d570530dc3ae2b8499f4c14deb6f8b5c951eea1`):

| Member | Size (B) | Note |
|---|---|---|
| `android-info.txt` | 106 | `require board=taimen`, `require version-bootloader=TMZ30m`, `require version-baseband=g8998-00034-2006052136` |
| `boot.img` | 41,943,040 | stock v0 header; see `docs/boot-shim.md` §C.2 |
| `dtbo.img` | 8,388,608 | 13 entries, `dtbo_idx=12` selected |
| `vbmeta.img` | 4,096 | AVB, flags 0 (§6) |
| `system.img` / `vendor.img` / `system_other.img` | 2,569,773,684 / 341,471,440 / 326,111,560 | inventoried only in C.2 |

Stock `vbmeta.img` re-parsed 2026-12-20 with
`tools/bootimg_info.py`: libavb 1.0, auth 320 + aux 2816,
algorithm 1 (SHA256_RSA2048), rollback_index 0 @ location 0,
**flags 0** (verification + hashtree enabled), release
`avbtool 1.1.0` — consistent with `docs/boot-shim.md` and
`research/bootloader-analysis.md` §10.

Why this archive matches this device: build ID
`RP1A.201005.004.A1`, bootloader `TMZ30m`, and baseband
`g8998-00034-2006052136` all match the device self-report and the
archive's `android-info.txt` requirements
(`device/hardware-report.md`; `research/bootloader-analysis.md` §10).

Concrete pitfalls found while listing:

- Google's factory terms restrict redistribution/store-outside-git
  handling (`docs/boot-shim.md`; Google page §9). Keep the archive
  outside git; this plan records hashes/sizes only.
- The already-extracted `/tmp/opencode/taimen-factory/inner/` subset
  contains only `boot.img`/`dtbo.img`/`vbmeta.img`/`android-info.txt`
  plus the nested zip renamed to `image-taimen.zip`. It does **not**
  contain the bootloader/radio images, and its nested-zip name differs
  from what `flash-all.sh` expects (`image-taimen-rp1a.201005.004.a1.zip`).
  For recovery, unzip the *outer* archive fresh into a clean working
  directory and work there; do not run the scripts from the `inner/`
  subset as-is.
- `/tmp` is ephemeral (and per-host). Before any recovery session,
  re-run the `sha256sum` + `unzip -t` checks above on the host that
  will actually run fastboot. If the hash differs, stop — wrong or
  corrupt archive (§8).

## 2. What Google's flash scripts do (reviewed, NOT executed)

Method: members extracted with `unzip -p` to text files and read;
**no script was executed** in this task, and none has been in this
project (`docs/boot-shim.md`: "flash scripts listed only, never
executed"). All steps the scripts perform are device-changing:
running any of them requires `[OWNER-AUTH REQUIRED — DEVICE-CHANGING]`
for each underlying fastboot operation (see §5 for the tagged,
stepwise equivalent).

`flash-all.sh` (and `flash-base.sh`, minus the last step), in order:

1. Version gate (sh only): parse `fastboot --version`, require
   ≥ 28.0.2 (`… -ge 2802`), else print the platform-tools URL and
   `exit 1`. No device change.
2. `[OWNER-AUTH REQUIRED — DEVICE-CHANGING]` `fastboot flash bootloader
   bootloader-taimen-tmz30m.img`
3. `[OWNER-AUTH REQUIRED — DEVICE-CHANGING]` `fastboot reboot-bootloader`,
   then `sleep 5`.
4. `[OWNER-AUTH REQUIRED — DEVICE-CHANGING]` `fastboot flash radio
   radio-taimen-g8998-00034-2006052136.img`
5. `[OWNER-AUTH REQUIRED — DEVICE-CHANGING]` `fastboot reboot-bootloader`,
   then `sleep 5`.
6. `flash-all.sh` only:
   `[OWNER-AUTH REQUIRED — DEVICE-CHANGING]` `fastboot -w update
   image-taimen-rp1a.201005.004.a1.zip` — `-w` **wipes userdata**,
   then flashes the inner zip's partitions (per its
   `android-info.txt`: board/bootloader/baseband requirements checked
   by fastboot) to the active slot.

`flash-all.bat` is the same sequence (bootloader → reboot → radio →
reboot → `-w update`) without the version gate, using `ping -n 5`
as the sleep. `flash-base.sh` stops after step 5 (firmware-only,
for bringing bootloader+radio to the archive's versions).

Hazards in the scripts as shipped, relevant to recovery execution:

- Neither sh script uses `set -e`, and there is no error checking
  between steps: if a `flash` fails (wrong device, USB drop, locked
  ABL rejecting a partition), the following steps still run. The
  `.bat` has no checks at all. **Prefer the manual stepwise sequence
  in §5**, stopping on the first failure, rather than running a
  script blind.
- The scripts do not unlock, do not set a slot, and do not spell out
  slot suffixes: `fastboot flash bootloader/radio` and
  `fastboot -w update` rely on ABL/fastboot's own handling of the
  (partly slotted, partly common) firmware partitions and of the
  current slot. Do not hand-roll `--slot=` variants for
  bootloader/radio; if you run the `-w update` step manually, note
  in the log which slot `current-slot` reported beforehand (§5).
- Whether a *locked* ABL accepts every step of `fastboot -w update`
  for this build is not established by anything in this repo (no
  device flashing has ever been done here). If ABL rejects a step,
  stop and get an owner decision; do not improvise an unlock/relock
  mid-procedure (§7). Google's images page describes factory images
  as the way to "return your device to its factory state" and warns
  installation erases all data (§9); it does not remove the need for
  the §5 pre-checks.

## 3. Stock-slot `_b` fallback concept (and its limits)

Project invariant since before any hardware work: keep a known-good
stock slot untouched as fallback; iterate only via `fastboot boot`
(RAM, non-persistent) (`docs/hardware-test-plan.md`;
`docs/boot-process.md`; `README.md` safety rules).

At the 2026-12-19 report the active slot was `_b`, locked+green,
stock — i.e. `_b` was the stock fallback *at that time*
(`device/hardware-report.md`). Concept for a future bricked-slot
scenario, in order of increasing invasiveness:

1. **Nothing was ever flashed** (experiments stayed `fastboot boot`
   only): both slots are still stock; a failed RAM boot cannot brick
   a slot. Reboot normally; no recovery (§4, branch A).
2. **Experimental slot flashed and unbootable, other slot still
   stock**: switch the active slot to the known-stock slot
   (`[OWNER-AUTH REQUIRED — DEVICE-CHANGING]` `fastboot set_active
   <slot>`, §5 step 4). This changes slot priority persistently;
   it is still far less destructive than a full factory flash, and
   it must be verified (fingerprint/locked/green, §10) before being
   trusted as "the stock slot".
3. **Both slots suspect, or activation failed**: full stock factory
   flash to the current slot (§5).

Limits — do not treat "`_b` = safe" as a permanent fact: OTAs swap
the active slot, a future experiment may have flashed both slots,
and `_b` is only a fallback if it is *verified* stock and bootable
at recovery time. `current-slot`/`slot_suffix` must be read fresh
(§5); never `set_active` to a slot whose contents are unknown.

## 4. Decision tree

```
START: device misbehaves after a future hardware experiment
  |
  |-- A. Android (stock slot) still boots normally?
  |      YES -> No slot damage. Stop; diagnose read-only (getprop
  |             fingerprint/slot/locked/green). Rebooting into the
  |             bootloader for getvar is
  |             [OWNER-AUTH REQUIRED -- DEVICE-CHANGING].
  |      NO  -> B
  |
  |-- B. Does ABL/fastboot respond? (display/logo, or USB-C +
  |      `fastboot devices` enumerates after entering bootloader
  |      mode; entering it is
  |      [OWNER-AUTH REQUIRED -- DEVICE-CHANGING])
  |      |
  |      YES -> ABL ALIVE -> go to section 5.
  |             B1. Other slot verified stock + bootable?
  |                 YES -> [OWNER-AUTH REQUIRED -- DEVICE-CHANGING]
  |                        set_active to it (least
  |                        destructive), verify boot (section 10).
  |                 NO/UNKNOWN -> full factory flash (section 5),
  |                        then verify (section 10).
  |      NO  -> C
  |
  |-- C. ABL DEAD? (no fastboot, no boot logo/charging UI)
         |
         |-- C1. Host sees Qualcomm HS-USB QDLoader 9008 (05c6:9008)?
         |       YES -> EDL territory: STOP. Section 8: no signed
         |              firehose/programmer for retail taimen is
         |              known; recovery is UNKNOWN, not a procedure.
         |       NO  -> C2. Try other cable/port/charger (host-side,
         |              no flashing). Still nothing -> hardware /
         |              service path; do not open or short test
         |              points on speculation (section 8).
```

Key distinction: a *bricked slot* with ABL alive is recoverable via
fastboot (§5). *ABL dead* (corrupt/absent XBL/ABL execution) is a
different failure class with no known recovery on retail taimen
(§8). Nothing in this plan should ever put ABL/XBL at risk: never
flash firmware partitions experimentally, never `unlock_critical`
(`docs/boot-process.md`; `research/bootloader-analysis.md` §1).

## 5. Recovery procedure — ABL alive (fastboot stock restore)

Execute on the host holding the verified archive (§1), in a clean
extraction directory. Read-only steps need no step-specific consent;
tagged steps each need explicit owner authorization — obtain it
stepwise, confirming the wipe/brick consequence each time.

### 5.1 Pre-checks (host-only and read-only)

1. Host-only: `sha256sum` + `unzip -t` on the outer archive (§1);
   confirm full hash `2f5c4987…eb44f`. If mismatch: **stop**.
2. Host-only: extract the *outer* zip to a fresh directory; confirm
   the five expected members and the nested-zip filename
   `image-taimen-rp1a.201005.004.a1.zip` (§1 pitfalls). List the
   inner zip; confirm `android-info.txt` requirements
   (`board=taimen`, `version-bootloader=TMZ30m`, baseband
   `g8998-00034-2006052136`).
3. Host-only: confirm current platform-tools `fastboot --version`
   (Google's scripts require ≥ 28.0.2; the dev shell provides
   adb/fastboot via `shell.nix` / `nix develop`).
4. Understand the cost before authorizing anything later:
   `fastboot -w update` **erases userdata** (Google images page,
   §9); unlocking (only if §5.3 forces the question) also erases
   userdata (`docs/hardware-test-plan.md`).

### 5.2 Enter fastboot and read state (read-only queries)

5. `[OWNER-AUTH REQUIRED — DEVICE-CHANGING]` Enter bootloader mode:
   `adb reboot bootloader` from Android, or power-off + Vol− key
   combo. (This reboots the device; it changes no partition.)
6. Read-only: `fastboot devices` (confirm exactly one taimen).
7. Read-only: record
   `fastboot getvar product` (expect `taimen`),
   `… current-slot`, `… unlocked`, `… version-bootloader`
   (expect ≥/=`TMZ30m` per §8 — stop if newer, see §5.3/§8),
   `… version-baseband`, `… secure`, `… slot-count`,
   `… avb_version`, `… avb_stored_rollback_indexes`
   (var set per `docs/debugging.md` Phase D and
   `research/bootloader-analysis.md` §2; record "not supported"
   where ABL says so). **Stop conditions:** product is not
   `taimen`; bootloader version is newer than the archive's
   `TMZ30m` requirement and cannot be reconciled (§8 rollback);
   more/fewer devices than expected.

### 5.3 Least-destructive branch first (optional, owner decision)

8. If §4-B1 applies (other slot *verified* stock): 
   `[OWNER-AUTH REQUIRED — DEVICE-CHANGING]` `fastboot set_active <stock-slot>`
   (device-changing: persists new slot priority; consequences are
   limited — no partition is written — but do not flip slots
   casually). Then
   `[OWNER-AUTH REQUIRED — DEVICE-CHANGING]` `fastboot reboot` and
   verify per §10. If it boots stock/green-verifiable, the full
   flash below is unnecessary; record which slot is now active.
   If verification fails, return to fastboot (step 5) and continue
   to §5.4. Do not `set_active` to an unverified slot.
9. Locked-bootloader question: the Google scripts contain no
   unlock step. If `unlocked` reports locked, proceed stepwise
   (§5.4) and stop at the first ABL rejection. 
   `[OWNER-AUTH REQUIRED — DEVICE-CHANGING]` `fastboot flashing unlock`
   (if ever proposed) is a separate owner decision: it **erases
   userdata**, requires the on-device OEM-unlocking toggle path,
   and must never be combined with §7 relock improvisation.
   `unlock_critical` is prohibited by project rules in all cases
   (`docs/hardware-test-plan.md`; `research/bootloader-analysis.md` §4).

### 5.4 Full stock flash (manual equivalent of `flash-all.sh`)

Run from the fresh outer extraction directory (§5.1 step 2). Check
each command's exit status and `fastboot devices` re-enumeration;
**stop on first failure** (the shipped scripts do not — §2).

10. `[OWNER-AUTH REQUIRED — DEVICE-CHANGING]` 
    `fastboot flash bootloader bootloader-taimen-tmz30m.img`
11. `[OWNER-AUTH REQUIRED — DEVICE-CHANGING]`
    `fastboot reboot-bootloader`; wait ≥5 s; re-run
    `fastboot devices` and re-confirm `product`/`version-bootloader`
    (read-only) before continuing.
12. `[OWNER-AUTH REQUIRED — DEVICE-CHANGING]`
    `fastboot flash radio radio-taimen-g8998-00034-2006052136.img`
13. `[OWNER-AUTH REQUIRED — DEVICE-CHANGING]`
    `fastboot reboot-bootloader`; wait ≥5 s; `fastboot devices`;
    re-record `current-slot` (read-only) into the log — this is
    the slot step 14 will write.
14. `[OWNER-AUTH REQUIRED — DEVICE-CHANGING]` (**erases userdata**)
    `fastboot -w update image-taimen-rp1a.201005.004.a1.zip`
    This flashes the inner partitions of §1 (`boot`, `dtbo`,
    `vbmeta`, `system`, `vendor`, `system_other`) as one
    slot-consistent stock set (§6), after fastboot checks
    `android-info.txt` against the device.
15. `[OWNER-AUTH REQUIRED — DEVICE-CHANGING]` `fastboot reboot`;
    allow the first stock boot to complete fully (longer than
    usual; do not interrupt or relock yet — §7).
16. Verify per §10 (read-only `adb getprop` set). Only after a
    verified stock boot may relock even be *considered* (§7).

Partial alternative (only if the damage is provably limited to the
boot trio and the rest of the slot is verified stock): the
slot-consistent trio flash of §6, each step
`[OWNER-AUTH REQUIRED — DEVICE-CHANGING]`. Prefer the full factory
update above whenever the slot's contents are not fully known —
mixed-build slots are exactly the failure this plan prevents.

## 6. Slot-consistent `boot` / `dtbo` / `vbmeta` rules

Rules distilled from `research/bootloader-analysis.md` §3–§4,
`docs/boot-process.md`, and `docs/hardware-test-plan.md` §"Firmware
safety invariants":

- ABL picks a slot, then libavb verifies that slot's `vbmeta`
  (stock: SHA256_RSA2048, **flags 0**, rollback_index 0 — §1)
  against its descriptors for `boot`/`dtbo` (hash) and
  `system`/`vendor` (hashtree), applying the DTBO entry selected
  by `androidboot.dtbo_idx=12`. The three partitions are therefore
  one logical set per slot.
- **Same slot, same build:** `boot_<slot>`, `dtbo_<slot>`,
  `vbmeta_<slot>` (and, for a full update, `system`/`vendor`/
  `system_other` of that slot) must come from the same build.
  Never flash `boot` to `_a` and `vbmeta`/`dtbo` to `_b`, and never
  mix a custom `boot` with a stock `dtbo`/`vbmeta` set from another
  build except under the narrow unlocked rules below.
- Check `current-slot` (read-only) immediately before any flash;
  a bare `fastboot flash boot boot.img`
  (`[OWNER-AUTH REQUIRED — DEVICE-CHANGING]`) targets the active
  slot, a suffixed target (`boot_a`) targets that slot explicitly —
  confirm which form you intended before authorizing the step.
- Locked device: verification errors are fatal (red state;
  `research/bootloader-analysis.md` §3). A mismatched trio on a
  locked ABL will not boot — this is the §4-B brick being fixed.
- Unlocked device: verification errors are non-fatal (orange).
  Project-approved options, in preference order:
  (1) leave stock `vbmeta` in place for boot-only experiments —
  simplest, and the reason `fastboot boot` needs no `vbmeta`
  change at all; (2) a custom `avbtool make_vbmeta_image --flags 2`
  image flashed to the **same** slot as the custom `boot`/`dtbo`
  (`[OWNER-AUTH REQUIRED — DEVICE-CHANGING]`). Option (2) is
  prohibited in recovery: recovery always restores the stock
  flags-0 `vbmeta` from §1 (via §5.4 step 14).
- A custom `--flags 2` `vbmeta` (or any custom/mismatched image)
  must **never** be present when relocking (§7).
- `fastboot boot <img>` (RAM-only;
  `[OWNER-AUTH REQUIRED — DEVICE-CHANGING]`: requires an unlocked
  device and reboots it) writes no slot: it cannot brick
  a slot, and it is the only project-approved experimentation path
  (`docs/hardware-test-plan.md`). Flashing a slot is a deliberate,
  authorized act (§5), not an iteration loop.

## 7. Relock rules

Sources: `research/bootloader-analysis.md` §4 ("Never relock with
custom images. Relock only after full stock factory flash +
confirmed green boot"), `docs/boot-process.md`, and Google's images
page ("make sure that you relock your bootloader when the process
is complete" — §9; Google's framing assumes a completed factory
restore, which is exactly the precondition below).

- Relock is **not** part of un-bricking. A device restored to stock
  but left unlocked (orange) is safe and recoverable; relocking is
  an optional hardening step with irreversible-ish downside if
  rushed. Leave it unlocked unless the owner explicitly wants the
  locked end-state.
- Preconditions, all required, before relock is even proposed:
  1. Full stock factory flash completed (§5.4, all steps incl.
     bootloader+radio, not a partial trio flash), **or** an
     equivalently complete verified-stock slot;
  2. At least one fully successful stock Android boot on that
     slot (§10 verification passed: fingerprint, build, and —
     pre-relock — the expected unlocked/orange state);
  3. No custom `--flags 2` vbmeta, custom `boot`/`dtbo`, or
     experimental image present on the slot to be locked
     (a custom vbmeta on the *other* slot is also a reason to
     stop and clean up first — do not lock over unknown slot
     contents).
- Then, and only then:
  `[OWNER-AUTH REQUIRED — DEVICE-CHANGING]` `fastboot flashing lock`
  with on-device confirmation. This is the single most
  consequential step in this document: relocking over a
  custom/mismatched set can leave a device that locked ABL refuses
  to boot (red state) — the classic project-named brick
  (`README.md`; `docs/bringup-roadmap.md` risks;
  `research/bootloader-analysis.md` §9).
- After relock: verify `flash.locked=1` and
  `verifiedbootstate=green` read-only (§10). If green is not
  achieved, do not flash anything else experimentally; stop and
  reassess with the owner.
- Never combine relock with partial recovery, with a custom
  vbmeta, or "to see if it boots". If in doubt, stay unlocked.

## 8. Rollback / ARB warnings and EDL unknowns

### 8.1 Anti-rollback (ARB) — two layers, both binding

- **QFPROM/bootloader ARB:** PBL reads QFPROM fuses including ARB
  counters; secure boot is fused on retail units. Downgrading
  bootloader firmware (XBL/TZ class) can permanently brick the
  device (`research/bootloader-analysis.md` §1;
  `docs/boot-process.md`: "never downgrade bootloader firmware
  (ARB brick risk)"). The §5.4 bootloader flash is safe only
  because it restores the *same* `TMZ30m` the device reported —
  if `version-bootloader` read in §5.2 step 7 is newer than the
  archive's requirement, **stop**: obtain a factory archive at or
  above the device's current bootloader, do not force this 2020
  archive onto a newer-bootloader device on the assumption that
  `require version-bootloader=TMZ30m` means "minimum". (Whether
  fastboot/ABL treats that requirement as equality or minimum for
  this build is **[VERIFY]** at flashing time from the actual
  error output — §5 stops on rejection rather than retrying.)
- **AVB stored rollback:** rollback indexes are TZ-backed
  (`avb_stored_rollback_indexes` getvar). Stock `vbmeta` here has
  rollback_index 0 (§1). Flashing a `vbmeta` whose rollback index
  is below the stored value is rejected by a locked ABL; on an
  unlocked ABL it may appear to "work" while poisoning future
  locked boots. Read the stored indexes in §5.2 and compare
  before authorizing §5.4 step 14.
- Google's images page carries ARB warnings for newer Pixels
  (May 2025 Pixel 6/8; May 2026 Pixel 10): a bootloader ARB
  increment prevents rollback, and an inactive slot still holding
  the older bootloader can make the device unbootable when
  fallback engages (§9). Those warnings are **not** taimen
  evidence — taimen's last builds predate them — but they document
  the same mechanism and reinforce the rule: never intentionally
  create a slot/bootloader-version skew, and never downgrade.
- Practical rule for this project: the recovery archive must be
  ≥ the device's current bootloader/baseband/rollback baseline,
  re-checked fresh at recovery time. The archive in §1 matched
  the device as reported 2026-12-19; a later OTA voids that match
  until re-verified.

### 8.2 EDL (USB 9008) — unknown on retail taimen; treat as stop

- SoC level: PBL falls back to EDL (USB 9008) if the next stage
  fails to load, and ABL's key scan includes an EDL entry
  (`research/bootloader-analysis.md` §1–§2). That proves an EDL
  *mode* exists in the silicon/boot chain — it does not prove a
  usable recovery path on a retail unit.
- Retail-unit reality, per project research: "EDL recovery on
  retail taimen: **[UNKNOWN]** (signed firehose availability).
  Treat `xbl`/`abl` corruption as potentially unrecoverable;
  supported recovery is fastboot (ABL)"
  (`research/bootloader-analysis.md` §1). No signed MSM8998/taimen
  firehose programmer (the `prog_*` loader a host tool such as
  QDL/MiFlash-style loaders must present for authentication) was
  found in this research — see §9 sources note. An unsigned or
  wrong-SoC programmer will simply be rejected by PBL/XBL
  authentication on a fused retail unit; downloading random
  loaders from the internet is not a procedure.
- Therefore §4-C is a **stop**, not a branch with steps:
  host-side observation only (`lsusb` for `05c6:9008` QDLoader,
  trying a known-good cable/port/charger) to confirm the state;
  then owner decision among: professional repair/service,
  sourcing a *verified-signed* taimen programmer through proper
  channels (none known today), or accepting the loss. Any future
  EDL attempt, if a signed programmer is ever legitimately
  obtained, would itself be
  `[OWNER-AUTH REQUIRED — DEVICE-CHANGING]` per partition write,
  with the taimen partition layout (`xbl_a/b`, `abl_a/b`, …)
  verified beforehand — writing a wrong layout via EDL can
  convert a recoverable state into a dead one.
- Prevention is the actual EDL plan: never flash `xbl`/`abl`/
  bootloader/radio experimentally, never `unlock_critical`,
  never downgrade (§8.1), keep ABL intact by experimenting only
  via `fastboot boot` (`docs/hardware-test-plan.md`;
  `docs/boot-process.md`). If ABL is alive, §5 is the recovery;
  EDL unknowns never need to be exercised.

## 9. Sources

Google / Android (external, fetched 2026-12-20):

- Factory images page — factory restore purpose, "relock when the
  process is complete", installing erases all data, full-OTA
  sideload as the easier/safer alternative, and the (newer-Pixel)
  ARB-increment warnings discussed in §8.1:
  <https://developers.google.com/android/images>
  (taimen anchor: `#taimen`; page requires the ToS acknowledgement
  checkbox for downloads, which is why §1 relies on the locally
  present, hash-verified archive).
- Android Verified Boot overview — AVB/libavb, rollback protection
  as an AVB goal: <https://source.android.com/docs/security/features/verifiedboot/avb>
- Platform-tools (adb/fastboot) from the official downloads page
  referenced by the scripts' version gate:
  <https://developer.android.com/studio/releases/platform-tools.html>

This repo (evidence and binding rules; line refs to the tree as of
2026-12-20):

- `docs/boot-shim.md` — §C.2 verified archive (SHA-256 at both ZIP
  levels, scripts listed-only), stock `boot`/`dtbo`/`vbmeta` facts.
- `research/bootloader-analysis.md` — §1 boot chain, QFPROM ARB,
  EDL-unknown verdict; §2 ABL fastboot surface; §3 AVB
  locked/unlocked semantics; §4 unlock/relock/slot rules; §10
  factory-image addendum (archive, `android-info`, sizes).
- `docs/boot-process.md` — AVB/unlock binding rules, "never relock
  with custom images", never downgrade/`unlock_critical`.
- `docs/hardware-test-plan.md` — gate, `fastboot boot`-only loop,
  stock-slot fallback, firmware safety invariants.
- `device/hardware-report.md` — device self-report (fingerprint,
  `TMZ30m`, slot `_b`, locked, green) the archive was matched to.
- `docs/debugging.md` — Phase C/D read-only command sets
  (`getprop`/`getvar`) reused in §5/§10; reboot-consent rule.

Local verification performed for this plan (host-only, 2026-12-20):
`sha256sum` of the outer archive and of the nested zip / extracted
`boot.img`/`dtbo.img`/`vbmeta.img`; `unzip -l` and `unzip -t` at
both ZIP levels; `unzip -p` extraction of `flash-all.sh` /
`flash-base.sh` / `flash-all.bat` for reading (not execution);
`tools/bootimg_info.py` parse of stock `vbmeta.img`. No adb/fastboot
command was run against any device for this document.

Note on EDL sourcing: web search for a taimen signed firehose was
attempted during this research and returned no usable result;
the §8.2 verdict therefore rests on the repo's prior primary-source
research (`research/bootloader-analysis.md` §1) plus the absence of
any signed programmer in the verified factory archive (§1 listing
contains only bootloader/radio/image/flash scripts — no firehose
loader ships in it).

## 10. Post-recovery verification (read-only)

After §5.4 step 15/16 (or §5.3 step 8), before any further decision
(including §7 relock):

```sh
adb devices -l
adb shell getprop ro.build.fingerprint   # expect google/taimen/taimen:11/RP1A.201005.004.A1/6934943:user/release-keys
adb shell getprop ro.build.id            # expect RP1A.201005.004.A1
adb shell getprop ro.bootloader          # expect TMZ30m
adb shell getprop ro.boot.slot_suffix    # record actual slot boot came from
adb shell getprop ro.boot.flash.locked   # 1 only if locked (see section 7)
adb shell getprop ro.boot.verifiedbootstate  # green if locked; orange if intentionally unlocked
adb shell getprop ro.product.device      # expect taimen
```

Any mismatch (non-stock fingerprint, unexpected slot contents,
`yellow`/`red` verified-boot states) means recovery is **not**
complete: stop, keep the device unlocked, and reassess — do not
paper over a mismatch with a relock or an experimental flash.
Record the sanitized results (no IMEI/serials/Android ID, per
`README.md` safety rules) alongside the recovery log.
