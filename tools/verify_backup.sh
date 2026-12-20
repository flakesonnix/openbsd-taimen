#!/usr/bin/env bash
# verify_backup.sh -- host-only backup verification helper.
#
# Supports docs/backup-checklist.md using host files only:
#   1. factory archive SHA-256 (focused: sha + size only, no unzip/test,
#      no extraction) against the value recorded in the checklist S10,
#   2. repo docs exist: docs/backup-checklist.md,
#      device/hardware-report.md, research/recovery-plan.md,
#   3. device-state record grepped from device/hardware-report.md,
#   4. a tick-list summary template with per-section counts.
#
# This script never accesses a device (no adb/fastboot), never edits
# docs/backup-checklist.md, and never marks user items done: the tick
# template is printed unchecked by default. Tick boxes by hand in your
# own offline copy, only after verifying each item. This helper does
# not authorize a bootloader unlock.
#
# Usage: verify_backup.sh [--skip-sha] [FACTORY_ZIP]
# Env:   FACTORY_ZIP (default
#          /tmp/opencode/taimen-factory/taimen-rp1a.201005.004.a1-factory-2f5c4987.zip),
#        REPO_ROOT (default: parent dir of this script's tools/ dir)
# Exit:  0 = all checks passed (or SHA skipped by request), 1 = a
#        required check failed, 2 = usage/preflight error.
#        All sections are still printed on failure.

set -u

EXPECTED_SHA="2f5c4987a8e1c29bb2843d7f7d36721d52f2eb25a0fe4c74b3590e34a06eb44f"
EXPECTED_SIZE=1796456164
DEFAULT_FACTORY_ZIP="/tmp/opencode/taimen-factory/taimen-rp1a.201005.004.a1-factory-2f5c4987.zip"

usage() {
	echo "usage: $0 [--skip-sha] [FACTORY_ZIP]" >&2
	echo "  env FACTORY_ZIP REPO_ROOT; --skip-sha skips SHA/size check (reported unverified)" >&2
}

skip_sha=0
factory_zip=${FACTORY_ZIP:-$DEFAULT_FACTORY_ZIP}
positional=0
while [ $# -gt 0 ]; do
	case $1 in
		-h|--help)
			usage
			exit 0
			;;
		--skip-sha)
			skip_sha=1
			;;
		-*)
			echo "verify_backup: error: unknown option '$1'" >&2
			usage
			exit 2
			;;
		*)
			positional=$((positional + 1))
			[ "$positional" -le 1 ] || {
				echo "verify_backup: error: at most one FACTORY_ZIP argument" >&2
				usage
				exit 2
			}
			factory_zip=$1
			;;
	esac
	shift
done

SCRIPT_DIR=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd) || {
	echo "verify_backup: error: cannot resolve script dir" >&2
	exit 2
}
REPO_ROOT=${REPO_ROOT:-$(dirname -- "$SCRIPT_DIR")}
[ -d "$REPO_ROOT" ] || {
	echo "verify_backup: error: REPO_ROOT not a directory: $REPO_ROOT" >&2
	exit 2
}

failures=0

echo "verify_backup -- host-only backup verification (no device access)"
echo "repo: $REPO_ROOT"
echo

# --- 1. repo docs exist ---
echo "== 1. Repo docs =="
docs=(
	"docs/backup-checklist.md"
	"device/hardware-report.md"
	"research/recovery-plan.md"
)
for doc in "${docs[@]}"; do
	if [ -f "$REPO_ROOT/$doc" ]; then
		echo "OK      $doc"
	else
		echo "MISSING $doc"
		failures=$((failures + 1))
	fi
done
echo

# --- 2. factory archive SHA-256 (focused: size + sha only) ---
echo "== 2. Factory archive SHA-256 =="
echo "file:     $factory_zip"
echo "expected: $EXPECTED_SHA (size $EXPECTED_SIZE bytes)"
if [ "$skip_sha" -eq 1 ]; then
	echo "SKIPPED   SHA/size check (--skip-sha); archive is UNVERIFIED"
elif [ ! -f "$factory_zip" ]; then
	echo "MISSING   factory archive not found on this host"
	failures=$((failures + 1))
elif [ ! -r "$factory_zip" ]; then
	echo "FAIL      factory archive not readable"
	failures=$((failures + 1))
else
	archive_fail=0
	size=$(wc -c <"$factory_zip") || size=""
	size=${size//[[:space:]]/}
	if [ "$size" = "$EXPECTED_SIZE" ]; then
		echo "OK        size $size bytes"
	else
		echo "FAIL      size $size bytes (expected $EXPECTED_SIZE)"
		archive_fail=1
	fi
	actual_sha=""
	if command -v sha256sum >/dev/null 2>&1; then
		actual_sha=$(sha256sum -- "$factory_zip" 2>/dev/null | awk '{print $1}')
	elif command -v sha256 >/dev/null 2>&1; then
		actual_sha=$(sha256 -q "$factory_zip" 2>/dev/null)
	else
		echo "FAIL      no sha256sum/sha256 tool in PATH"
		archive_fail=1
	fi
	if [ -n "$actual_sha" ]; then
		echo "actual:   $actual_sha"
		if [ "$actual_sha" = "$EXPECTED_SHA" ]; then
			echo "OK        SHA-256 matches docs/backup-checklist.md S10"
		else
			echo "FAIL      SHA-256 mismatch -- wrong or corrupt archive, do not rely on it"
			archive_fail=1
		fi
	fi
	[ "$archive_fail" -eq 0 ] || failures=$((failures + 1))
fi
echo

# --- 3. device-state record from device/hardware-report.md ---
echo "== 3. Device-state record (device/hardware-report.md, key lines) =="
hw_report="$REPO_ROOT/device/hardware-report.md"
if [ -f "$hw_report" ]; then
	if grep -E '^Collected |^\| `ro\.|`uname -a`.*4\.4\.223' "$hw_report"; then
		echo "NOTE      values above are as recorded in the report; re-check fresh on the device before relying on them (checklist S0)"
	else
		echo "FAIL      no key device-state lines found in $hw_report"
		failures=$((failures + 1))
	fi
else
	echo "MISSING   $hw_report (see section 1)"
fi
echo

# --- 4. tick-list summary template (unchecked by default) ---
echo "== 4. Tick-list summary template (unchecked by default) =="
echo "Counts below describe the current docs/backup-checklist.md."
echo "Template boxes start unchecked regardless; this script marks nothing done."
echo "Copy to your offline note and tick by hand only after verifying each item:"
checklist="$REPO_ROOT/docs/backup-checklist.md"
if [ -f "$checklist" ]; then
	rows=$(awk '
		/^## / {
			if (sec != "" && total > 0)
				print sec "\t" total "\t" checked "\t" unchecked
			sec = $0; sub(/^## /, "", sec)
			total = 0; checked = 0; unchecked = 0
			next
		}
		sec != "" && /^- \[ \]/    { total++; unchecked++; next }
		sec != "" && /^- \[[xX]\]/ { total++; checked++; next }
		END {
			if (sec != "" && total > 0)
				print sec "\t" total "\t" checked "\t" unchecked
		}
	' "$checklist")
	total_all=$(grep -cE '^- \[([ xX])\]' "$checklist" || true)
	unchecked_all=$(grep -cE '^- \[ \]' "$checklist" || true)
	checked_all=$(grep -cE '^- \[[xX]\]' "$checklist" || true)
	while IFS="$(printf '\t')" read -r sec total checked unchecked; do
		[ -n "$sec" ] || continue
		echo "- [ ] $sec -- $checked/$total checked in checklist ($unchecked unchecked); tick by hand offline"
	done <<<"$rows"
	echo "Total: $checked_all checked, $unchecked_all unchecked, $total_all tick items"
else
	echo "MISSING $checklist (see section 1); no template printed"
fi
echo

# --- result ---
if [ "$failures" -eq 0 ]; then
	if [ "$skip_sha" -eq 1 ]; then
		echo "RESULT: PASS (factory SHA skipped -- archive unverified)"
	else
		echo "RESULT: PASS"
	fi
	rc=0
else
	echo "RESULT: FAIL ($failures failing check(s))"
	rc=1
fi
echo "NOTE: host-only check; no adb/fastboot/device access used, no file edited,"
echo "      and nothing ticked for you. It does not authorize a bootloader unlock."
exit "$rc"
