#!/usr/bin/env bash
# recovery_dryrun.sh -- host-only dry-run verification of the taimen stock
# factory archive for the recovery procedure in research/recovery-plan.md.
#
# HOST-ONLY: this script NEVER invokes adb or fastboot (no device
# commands whatsoever, and no device is contacted at all). The
# step-by-step recovery outline it prints at the end is text for a
# human reader only; running any of those steps requires the
# per-step owner authorization tagged beside it in the outline.
#
# Checks performed (all on the host, against the archive file only):
#   1. Factory archive exists: $FACTORY_ZIP if set, otherwise
#      /tmp/opencode/taimen-factory/taimen-rp1a.201005.004.a1-factory-2f5c4987.zip
#      (fallback: the sole *.zip in that directory).
#   2. SHA-256 equals the verified archive hash (2f5c4987...e44f,
#      research/recovery-plan.md @1). Mismatch -> exit nonzero, stop.
#   3. unzip -t integrity test at BOTH levels: outer archive, and the
#      nested image-*.zip extracted (to a temp dir) from it.
#   4. Nested inventory: bootloader-*.img / radio-*.img present in the
#      outer listing; boot.img / dtbo.img / vbmeta.img (and
#      android-info.txt) present in the inner listing.
#   5. android-info.txt requirement: version-bootloader=TMZ30m,
#      matching the device record (docs only -- device/hardware-report.md
#      and research/recovery-plan.md @0/@1; this script makes no
#      device query, so the comparison is against the docs, not live
#      hardware).
#   6. Prints the step-by-step recovery outline with OWNER-AUTH tags.
#
# Usage: recovery_dryrun.sh
# Env:   FACTORY_ZIP (path to the outer factory .zip; overrides the
#        default /tmp/opencode/taimen-factory/... location)
# Exit:  0 = all checks pass, 1 = a check failed (incl. SHA-256
#        mismatch), 2 = preflight/usage error (missing archive/tools).
#
# If unzip/sha256sum are not in PATH, the script re-execs itself once
# via `nix shell nixpkgs#unzip nixpkgs#coreutils` (same pattern as
# tools/merge_taimen_dtb.sh), unless _RECOVERY_DRYRUN_NIX is set.

set -u

EXPECTED_SHA256=2f5c4987a8e1c29bb2843d7f7d36721d52f2eb25a0fe4c74b3590e34a06eb44f
EXPECTED_NAME=taimen-rp1a.201005.004.a1-factory-2f5c4987.zip
FACTORY_DIR=/tmp/opencode/taimen-factory
# Device record, docs only (device/hardware-report.md; research/recovery-plan.md
# section 0): bootloader TMZ30m, baseband g8998-00034-2006052136, board taimen.
EXPECTED_BOOTLOADER=TMZ30m
EXPECTED_BASEBAND=g8998-00034-2006052136
EXPECTED_BOARD=taimen

fail_count=0
note_fail() {
	echo "FAIL: $*" >&2
	fail_count=$((fail_count + 1))
}

die() {
	echo "recovery_dryrun: error: $*" >&2
	exit 2
}

usage() {
	echo "usage: $0" >&2
	echo "  env FACTORY_ZIP overrides the default archive path" >&2
	echo "  ($FACTORY_DIR/$EXPECTED_NAME)" >&2
}

[ $# -eq 0 ] || { usage; exit 2; }

# --- preflight: required host tools (re-exec once via nix if missing) ---
if ! command -v unzip >/dev/null 2>&1 || ! command -v sha256sum >/dev/null 2>&1; then
	if [ -z "${_RECOVERY_DRYRUN_NIX:-}" ] && command -v nix >/dev/null 2>&1; then
		echo "recovery_dryrun: unzip/sha256sum not in PATH, re-exec via nix shell nixpkgs#unzip nixpkgs#coreutils" >&2
		export _RECOVERY_DRYRUN_NIX=1
		exec nix shell nixpkgs#unzip nixpkgs#coreutils --command "$0" "$@"
	fi
	command -v unzip >/dev/null 2>&1 ||
		die "unzip not found in PATH (install unzip or run inside 'nix develop' / nix shell)"
	command -v sha256sum >/dev/null 2>&1 ||
		die "sha256sum not found in PATH"
fi
for tool in awk grep mktemp; do
	command -v "$tool" >/dev/null 2>&1 || die "required tool '$tool' not found in PATH"
done

# --- 1. locate the factory archive ---------------------------------------
archive=${FACTORY_ZIP:-}
if [ -z "$archive" ]; then
	if [ -f "$FACTORY_DIR/$EXPECTED_NAME" ]; then
		archive="$FACTORY_DIR/$EXPECTED_NAME"
	else
		candidates=()
		for cand in "$FACTORY_DIR"/*.zip; do
			[ -f "$cand" ] && candidates+=("$cand")
		done
		case ${#candidates[@]} in
		1) archive=${candidates[0]} ;;
		0) die "factory archive not found at $FACTORY_DIR/$EXPECTED_NAME and no other *.zip in $FACTORY_DIR (set FACTORY_ZIP=/path/to/archive.zip to override)" ;;
		*) die "multiple *.zip archives in $FACTORY_DIR (${candidates[*]}); set FACTORY_ZIP explicitly" ;;
		esac
	fi
fi
[ -f "$archive" ] || die "factory archive not found: $archive"
[ -r "$archive" ] || die "factory archive not readable: $archive"

echo "== recovery dry-run (HOST-ONLY: no device commands are run) =="
echo "factory archive: $archive"

# --- 2. SHA-256 (mismatch -> exit nonzero immediately) -------------------
actual_sha=$(sha256sum -- "$archive" | awk '{print $1}') ||
	die "sha256sum failed for: $archive"
echo "sha256 actual:   $actual_sha"
echo "sha256 expected: $EXPECTED_SHA256"
if [ "$actual_sha" != "$EXPECTED_SHA256" ]; then
	echo "FAIL: SHA-256 mismatch -- wrong or corrupt archive; STOP" >&2
	echo "      (verified hash 2f5c4987...e44f, research/recovery-plan.md section 1)" >&2
	exit 1
fi
echo "PASS: SHA-256 matches 2f5c4987...e44f"

# --- temp workdir: holds only the extracted nested image zip -------------
work=$(mktemp -d "${TMPDIR:-/tmp}/recovery-dryrun.XXXXXX") ||
	die "mktemp failed"
trap 'rm -rf -- "$work"' EXIT

# --- 3a. unzip -t, outer level -------------------------------------------
echo "== unzip -t (outer archive) =="
if unzip -t "$archive"; then
	echo "PASS: unzip -t outer archive"
else
	note_fail "unzip -t failed at the outer level"
fi

# --- outer listing / nested member discovery -----------------------------
echo "== unzip -l (outer archive) =="
unzip -l "$archive" || note_fail "unzip -l failed at the outer level"
outer_names=$(unzip -Z1 "$archive" 2>/dev/null) || outer_names=
inner_member=$(printf '%s\n' "$outer_names" | grep -E '(^|/)image-[^/]*\.zip$' | head -n 1)
inner_names=
inner_zip="$work/inner.zip"
if [ -z "$inner_member" ]; then
	note_fail "no nested image-*.zip member found in the outer archive"
else
	echo "nested archive member: $inner_member"
	if unzip -p "$archive" "$inner_member" >"$inner_zip"; then
		[ -s "$inner_zip" ] || note_fail "extracted nested archive is empty: $inner_member"
	else
		note_fail "failed to extract nested archive member: $inner_member"
	fi
fi

# --- 3b. unzip -t, inner level -------------------------------------------
if [ -s "$inner_zip" ]; then
	echo "== unzip -t (nested archive) =="
	if unzip -t "$inner_zip"; then
		echo "PASS: unzip -t nested archive"
	else
		note_fail "unzip -t failed at the nested level"
	fi
	echo "== unzip -l (nested archive) =="
	unzip -l "$inner_zip" || note_fail "unzip -l failed at the nested level"
	inner_names=$(unzip -Z1 "$inner_zip" 2>/dev/null) || inner_names=
fi

# --- 4. nested inventory --------------------------------------------------
check_present() {
	# $1 = label, $2 = member-name list, $3 = extended-regex matched
	# against whole lines of the list (basename patterns).
	if printf '%s\n' "$2" | grep -qE "$3"; then
		echo "PRESENT: $1"
	else
		note_fail "$1 is MISSING from the factory archive inventory"
	fi
}

echo "== nested inventory =="
check_present "bootloader (outer bootloader-*.img)" "$outer_names" '(^|/)bootloader-[^/]*\.img$'
check_present "radio (outer radio-*.img)" "$outer_names" '(^|/)radio-[^/]*\.img$'
check_present "boot (inner boot.img)" "$inner_names" '(^|/)boot\.img$'
check_present "dtbo (inner dtbo.img)" "$inner_names" '(^|/)dtbo\.img$'
check_present "vbmeta (inner vbmeta.img)" "$inner_names" '(^|/)vbmeta\.img$'
check_present "android-info (inner android-info.txt)" "$inner_names" '(^|/)android-info\.txt$'

# --- 5. android-info.txt vs device record (docs only) ---------------------
echo "== android-info.txt (device record compared from docs only) =="
if [ -s "$inner_zip" ]; then
	android_info=$(unzip -p "$inner_zip" android-info.txt 2>/dev/null) || android_info=
	if [ -z "$android_info" ]; then
		note_fail "could not extract android-info.txt from the nested archive"
	else
		printf '%s\n' "$android_info" | sed 's/^/  /'
		if printf '%s\n' "$android_info" | grep -q "require version-bootloader=$EXPECTED_BOOTLOADER"; then
			echo "PASS: android-info requires version-bootloader=$EXPECTED_BOOTLOADER, matching the device record (docs only: device/hardware-report.md; research/recovery-plan.md sections 0-1; no device query made)"
		else
			note_fail "android-info does NOT require version-bootloader=$EXPECTED_BOOTLOADER (device record, docs only)"
		fi
		if printf '%s\n' "$android_info" | grep -q "require board=$EXPECTED_BOARD"; then
			echo "PASS: android-info requires board=$EXPECTED_BOARD"
		else
			note_fail "android-info does NOT require board=$EXPECTED_BOARD"
		fi
		if printf '%s\n' "$android_info" | grep -q "require version-baseband=$EXPECTED_BASEBAND"; then
			echo "PASS: android-info requires version-baseband=$EXPECTED_BASEBAND"
		else
			note_fail "android-info does NOT require version-baseband=$EXPECTED_BASEBAND"
		fi
	fi
fi

# --- 6. step-by-step recovery outline (PRINT ONLY, never executed) -------
cat <<'EOF'

== recovery outline (PRINTED TEXT ONLY -- this dry run executed none of it) ==
Source: research/recovery-plan.md sections 4-5, 7 and 10. Every
device-changing step is tagged [OWNER-AUTH REQUIRED — DEVICE-CHANGING]:
do not run a tagged step until the device owner explicitly authorizes
that step after seeing its stated consequences. Untagged steps are
host-only or read-only device queries. A reboot into/out of the
bootloader is device-changing for this project, hence tagged.

Pre-checks (host-only -- already done by this dry run):
  1. sha256sum + unzip -t on the outer archive; expect the full hash
     2f5c4987a8e1c29bb2843d7f7d36721d52f2eb25a0fe4c74b3590e34a06eb44f.
     If mismatch: STOP (wrong or corrupt archive).
  2. Extract the OUTER archive fresh into a clean working directory
     (do NOT reuse the partial inner/ subset; its nested-zip name
     differs from what flash-all.sh expects). Confirm members:
     bootloader-taimen-tmz30m.img,
     radio-taimen-g8998-00034-2006052136.img, flash scripts, and the
     nested image-taimen-rp1a.201005.004.a1.zip; list the inner zip
     and confirm android-info.txt requirements (board=taimen,
     version-bootloader=TMZ30m, baseband g8998-00034-2006052136).
  3. Host-only: confirm platform-tools fastboot --version >= 28.0.2.
  4. Understand the cost first: the -w update step below ERASES
     userdata; so does unlocking.

Enter fastboot and read state:
  5. [OWNER-AUTH REQUIRED — DEVICE-CHANGING] Enter bootloader mode:
     command: adb reboot bootloader (from Android), or the
     power-off + Vol- key combo.
  6. Read-only: fastboot devices (confirm exactly one taimen).
  7. Read-only: record fastboot getvar product (expect taimen),
     current-slot, unlocked, version-bootloader (expect TMZ30m;
     STOP if newer -- anti-rollback, recovery-plan.md section 8.1),
     version-baseband, secure, slot-count, avb_version,
     avb_stored_rollback_indexes. STOP if product is not taimen, if
     the bootloader is newer than the archive's TMZ30m requirement,
     or if the device count is wrong.

Least-destructive branch first (optional, owner decision):
  8. ONLY if the other slot is VERIFIED stock and bootable:
     [OWNER-AUTH REQUIRED — DEVICE-CHANGING] fastboot set_active <stock-slot>
     then [OWNER-AUTH REQUIRED — DEVICE-CHANGING] fastboot reboot and
     verify per step 16 below. If that boots stock, the full flash
     below is unnecessary. Never set_active to an unverified slot.
  9. Locked-bootloader question: Google's scripts contain no unlock
     step; proceed stepwise and STOP at the first ABL rejection.
     [OWNER-AUTH REQUIRED — DEVICE-CHANGING] fastboot flashing unlock
     (if ever proposed) is a SEPARATE owner decision: it ERASES
     userdata. unlock_critical is prohibited by project rules always.

Full stock flash (manual equivalent of flash-all.sh; STOP on first
failure -- the shipped scripts do not stop, so prefer this list):
 10. [OWNER-AUTH REQUIRED — DEVICE-CHANGING] fastboot flash bootloader bootloader-taimen-tmz30m.img
 11. [OWNER-AUTH REQUIRED — DEVICE-CHANGING] fastboot reboot-bootloader;
     wait >= 5 s; re-run fastboot devices and re-confirm product /
     version-bootloader (read-only) before continuing.
 12. [OWNER-AUTH REQUIRED — DEVICE-CHANGING] fastboot flash radio radio-taimen-g8998-00034-2006052136.img
 13. [OWNER-AUTH REQUIRED — DEVICE-CHANGING] fastboot reboot-bootloader;
     wait >= 5 s; fastboot devices; record current-slot (read-only) --
     this is the slot the next step writes.
 14. [OWNER-AUTH REQUIRED — DEVICE-CHANGING] (ERASES userdata)
     command: fastboot -w update image-taimen-rp1a.201005.004.a1.zip
     Flashes the inner partitions (boot/dtbo/vbmeta/system/vendor/
     system_other) as one slot-consistent stock set after fastboot
     checks android-info.txt against the device.
 15. [OWNER-AUTH REQUIRED — DEVICE-CHANGING] fastboot reboot; let the
     first stock boot finish fully. Do not interrupt or relock yet.

Post-recovery verification (read-only, recovery-plan.md section 10):
 16. adb devices -l; adb shell getprop ro.build.fingerprint (expect
     google/taimen/taimen:11/RP1A.201005.004.A1/6934943:user/release-keys),
     ro.build.id (RP1A.201005.004.A1), ro.bootloader (TMZ30m),
     ro.boot.slot_suffix (record actual), ro.boot.flash.locked,
     ro.boot.verifiedbootstate (green if locked), ro.product.device
     (taimen). Any mismatch: recovery is NOT complete -- stop, keep
     the device unlocked, reassess with the owner.

Relock (separate decision, NOT part of un-bricking):
 17. Only after a full stock flash + a verified stock boot + no
     custom/mismatched image on either slot:
     [OWNER-AUTH REQUIRED — DEVICE-CHANGING] fastboot flashing lock
     with on-device confirmation. Relocking over a custom set can
     brick the device (red state). If in doubt, stay unlocked.

ABL-dead branch (recovery-plan.md sections 4-C / 8.2):
 18. No fastboot response and no boot logo: STOP. EDL (9008) recovery
     on retail taimen is UNKNOWN (no signed firehose programmer is
     known); do not flash xbl/abl experimentally or improvise.

== end of outline (printed text only; nothing above was executed) ==
EOF

# --- summary --------------------------------------------------------------
if [ "$fail_count" -gt 0 ]; then
	echo "DRY-RUN RESULT: FAIL ($fail_count check(s) failed)" >&2
	exit 1
fi
echo "DRY-RUN RESULT: PASS -- archive verified host-side only; NO device commands were run"
exit 0
