#!/usr/bin/env bash
# run_taimenrd_boot.sh -- QEMU boot of the TAIMENRD ramdisk through the
# boot shim (Phase C.8, Task A6).
#
# Intended host: mireo (system qemu-system-aarch64; NOT the OpenBSD VM):
#   ssh mireo 'cd ~/taimen-c3/repo && bash tests/run_taimenrd_boot.sh'
#
# Payload selection:
#   1. $BSDRD if set (explicit override, always honoured);
#   2. $HOME/taimen-c3/bsd.rd.taimen if present (the TAIMENRD ramdisk);
#   3. otherwise fall back to stock $HOME/taimen-c3/bsd.rd WITH a
#      warning line: a PASS on the fallback only proves the shim boots
#      stock RAMDISK, NOT TAIMENRD.
# Either way the chosen payload + kind are printed in the banner.
#
# DTB fixture: regenerated in a private mktemp dir the same way as
# tests/run_qemu_regression.sh case 5 -- dumpdtb from QEMU virt,
# decompile with dtc, patch /chosen linux,initrd-start/end to cover
# the payload at the harness load address 0x48000000 (end page-
# rounded), recompile. Nothing under /tmp from earlier runs is used.
#
# Execution is delegated to tools/qemu_harness.sh (shim at
# 0x40000000, DTB at 0x44000000, payload at 0x48000000, 512M virt).
# The guest waits at the installer prompt, so QEMU is always killed
# by the harness timeout (rc=124 expected, not a failure); a full
# run therefore burns the whole TAIMENRD_TIMEOUT.
#
# Exit 0 iff the serial log shows all of:
#   - kernel version line: "OpenBSD 8.0 (TAIMEN" for the TAIMENRD
#     payload, or "OpenBSD 8.0 (RAMDISK)" for the stock fallback
#     (stock bsd.rd; a literal "(STOCK)" is also accepted);
#   - "root on rd0a";
#   - installer welcome line:
#     "Welcome to the OpenBSD/arm64 8.0 installation program."
# Exit 1 on marker/preflight-at-run failure, 2 on usage/pre-flight
# config errors (missing payload/shim/tools, bad timeout).
#
# Env:
#   BSDRD             payload override (default: auto-select, above);
#                     an explicit override whose basename contains
#                     "taimen" expects the TAIMEN version marker,
#                     anything else expects the stock marker
#   SHIM              shim override (default $REPO_DIR/boot/shim.elf,
#                     falling back to $HOME/taimen-c3/repo/boot/shim.elf)
#   LOG               serial log output (default $WORKDIR/taimenrd.log
#                     inside the mktemp dir, removed on exit)
#   TAIMENRD_TIMEOUT  harness timeout in seconds (default 240)
#
# Options:
#   --dry-run   resolve + existence-check paths/tools, then exit 0
#               without generating the DTB or starting QEMU
#   -h, --help  print this header's usage summary and exit 0
set -u

usage() {
	echo "usage: bash tests/run_taimenrd_boot.sh [--dry-run]" >&2
	echo "  env: BSDRD, SHIM, LOG, TAIMENRD_TIMEOUT (default 240)" >&2
}

DRY_RUN=0
for arg in "$@"; do
	case $arg in
	--dry-run)
		DRY_RUN=1
		;;
	-h|--help)
		usage
		exit 0
		;;
	*)
		echo "run_taimenrd_boot: unknown argument: $arg" >&2
		usage
		exit 2
		;;
	esac
done

# --- locate repo root (script lives in tests/) -------------------------------
SCRIPT_PATH=${BASH_SOURCE[0]:-$0}
SCRIPT_DIR=$(cd -- "$(dirname -- "$SCRIPT_PATH")" 2>/dev/null && pwd) || SCRIPT_DIR=$PWD
REPO_DIR=$(dirname -- "$SCRIPT_DIR")
if [ ! -f "$REPO_DIR/tools/qemu_harness.sh" ]; then
	if [ -f "$HOME/taimen-c3/repo/tools/qemu_harness.sh" ]; then
		REPO_DIR=$HOME/taimen-c3/repo
	elif [ -f "$PWD/tools/qemu_harness.sh" ]; then
		REPO_DIR=$PWD
	fi
fi
cd "$REPO_DIR" || {
	echo "run_taimenrd_boot: cannot cd to repo dir $REPO_DIR" >&2
	exit 2
}

# --- helpers -----------------------------------------------------------------
have_nix() { command -v nix >/dev/null 2>&1; }

file_size() { # $1=path -> size in bytes (no whitespace)
	local s
	s=$(wc -c <"$1")
	s=${s//[[:space:]]/}
	printf '%s' "$s"
}

run_dtc() { # dtc if on PATH, else nix-shell dtc
	if command -v dtc >/dev/null 2>&1; then
		dtc "$@"
	elif have_nix; then
		nix shell nixpkgs#dtc --command dtc "$@"
	else
		echo "run_taimenrd_boot: dtc not in PATH and nix unavailable" >&2
		return 1
	fi
}

show_log() { # $1=label $2=logfile
	echo "--- serial log: $1 ---"
	if [ -f "$2" ]; then
		cat "$2"
	else
		echo "(no serial log produced: $2)"
	fi
	echo "--- end serial log: $1 ---"
}

# --- shim selection ----------------------------------------------------------
if [ -n "${SHIM:-}" ]; then
	: # explicit SHIM override, honoured strictly below
else
	SHIM=$REPO_DIR/boot/shim.elf
	if [ ! -s "$SHIM" ] && [ -s "$HOME/taimen-c3/repo/boot/shim.elf" ]; then
		SHIM=$HOME/taimen-c3/repo/boot/shim.elf
	fi
fi

# --- payload selection -------------------------------------------------------
TAIMENRD_PAYLOAD=$HOME/taimen-c3/bsd.rd.taimen
STOCK_PAYLOAD=$HOME/taimen-c3/bsd.rd
if [ -n "${BSDRD:-}" ]; then
	PAYLOAD=$BSDRD
	PAYLOAD_KIND="explicit BSDRD override"
elif [ -s "$TAIMENRD_PAYLOAD" ]; then
	PAYLOAD=$TAIMENRD_PAYLOAD
	PAYLOAD_KIND="TAIMENRD"
elif [ -s "$STOCK_PAYLOAD" ]; then
	PAYLOAD=$STOCK_PAYLOAD
	PAYLOAD_KIND="stock fallback"
	echo "run_taimenrd_boot: WARNING: TAIMENRD payload $TAIMENRD_PAYLOAD not present; falling back to stock $STOCK_PAYLOAD (a PASS here does NOT validate TAIMENRD)" >&2
else
	echo "run_taimenrd_boot: no payload: neither BSDRD override, nor $TAIMENRD_PAYLOAD, nor stock $STOCK_PAYLOAD exists" >&2
	exit 2
fi

# Version-marker expectation follows the payload kind: TAIMENRD (or an
# explicit override whose basename says taimen) must print the TAIMEN
# kernel name; the stock fallback prints RAMDISK (STOCK also accepted).
case $PAYLOAD_KIND in
TAIMENRD)
	VERSION_PATTERN='OpenBSD 8\.0 \(TAIMEN'
	VERSION_LABEL='OpenBSD 8.0 (TAIMEN'
	;;
*)
	case $(basename -- "$PAYLOAD") in
	*taimen*|*TAIMEN*)
		VERSION_PATTERN='OpenBSD 8\.0 \(TAIMEN'
		VERSION_LABEL='OpenBSD 8.0 (TAIMEN'
		;;
	*)
		VERSION_PATTERN='OpenBSD 8\.0 \((RAMDISK|STOCK)\)'
		VERSION_LABEL='OpenBSD 8.0 (RAMDISK|STOCK)'
		;;
	esac
	;;
esac

TIMEOUT_SECS=${TAIMENRD_TIMEOUT:-240}
case $TIMEOUT_SECS in
''|*[!0-9]*)
	echo "run_taimenrd_boot: TAIMENRD_TIMEOUT must be a positive integer, got '$TIMEOUT_SECS'" >&2
	exit 2
	;;
esac
[ "$TIMEOUT_SECS" -gt 0 ] || {
	echo "run_taimenrd_boot: TAIMENRD_TIMEOUT must be > 0, got '$TIMEOUT_SECS'" >&2
	exit 2
}

# --- pre-flight --------------------------------------------------------------
for f in "$SHIM" "$PAYLOAD"; do
	[ -s "$f" ] || { echo "run_taimenrd_boot: missing/empty $f" >&2; exit 2; }
done
[ -s "$REPO_DIR/tools/qemu_harness.sh" ] || {
	echo "run_taimenrd_boot: missing/empty $REPO_DIR/tools/qemu_harness.sh" >&2
	exit 2
}
command -v qemu-system-aarch64 >/dev/null 2>&1 || {
	echo "run_taimenrd_boot: qemu-system-aarch64 not found in PATH" >&2
	exit 2
}
if ! command -v dtc >/dev/null 2>&1 && ! have_nix; then
	echo "run_taimenrd_boot: dtc not in PATH and nix unavailable" >&2
	exit 2
fi

echo "run_taimenrd_boot: payload kind: $PAYLOAD_KIND"
echo "run_taimenrd_boot: payload file: $PAYLOAD"
echo "run_taimenrd_boot: shim: $SHIM"
echo "run_taimenrd_boot: repo: $REPO_DIR timeout=${TIMEOUT_SECS}s (TAIMENRD_TIMEOUT)"

if [ "$DRY_RUN" -eq 1 ]; then
	echo "run_taimenrd_boot: dry-run OK: shim/payload/harness/tools resolve; markers expected:"
	echo "run_taimenrd_boot:   version: $VERSION_LABEL"
	echo "run_taimenrd_boot:   root on rd0a"
	echo "run_taimenrd_boot:   installer welcome line"
	echo "run_taimenrd_boot: dry-run: skipping DTB generation and QEMU boot"
	exit 0
fi

WORKDIR=$(mktemp -d "${TMPDIR:-/tmp}/taimen-taimenrd.XXXXXX") || {
	echo "run_taimenrd_boot: mktemp -d failed" >&2
	exit 2
}
trap 'rm -rf -- "$WORKDIR"' EXIT
LOG=${LOG:-$WORKDIR/taimenrd.log}

# --- DTB fixture: dumpdtb + patch initrd bounds (run_qemu_regression case 5) --
size=$(file_size "$PAYLOAD")
end=$(( (0x48000000 + size + 0x1000 - 1) & ~(0x1000 - 1) ))
end_hex=$(printf '0x%x' "$end")
echo "run_taimenrd_boot: payload size=$size initrd=[0x48000000,$end_hex)"

raw_dtb=$WORKDIR/virt_raw.dtb
virt_dts=$WORKDIR/virt.dts
virt_dtb=$WORKDIR/virt_patched.dtb

timeout 15 qemu-system-aarch64 \
	-machine "virt,acpi=off,dumpdtb=$raw_dtb" \
	-cpu cortex-a57 -m 512M -display none -monitor none -serial none || {
	echo "run_taimenrd_boot: qemu dumpdtb failed" >&2
	exit 1
}
[ -s "$raw_dtb" ] || {
	echo "run_taimenrd_boot: dumpdtb produced no output ($raw_dtb)" >&2
	exit 1
}
run_dtc -I dtb -O dts -o "$virt_dts" "$raw_dtb" || {
	echo "run_taimenrd_boot: dtc decompile of dumped virt DTB failed" >&2
	exit 1
}
sed -i -E 's/linux,initrd-start[[:space:]]*=[[:space:]]*<[^>]*>;//g; s/linux,initrd-end[[:space:]]*=[[:space:]]*<[^>]*>;//g' "$virt_dts" || {
	echo "run_taimenrd_boot: strip of existing linux,initrd-* props failed" >&2
	exit 1
}
sed -i -E "s/(chosen[[:space:]]*\{)/\1 linux,initrd-start = <0x00000000 0x48000000>; linux,initrd-end = <0x00000000 $end_hex>;/" "$virt_dts" || {
	echo "run_taimenrd_boot: patch of /chosen initrd bounds failed" >&2
	exit 1
}
grep -q 'linux,initrd-start' "$virt_dts" || {
	echo "run_taimenrd_boot: no /chosen node in dumped virt DTS; cannot patch initrd bounds" >&2
	exit 1
}
run_dtc -I dts -O dtb -o "$virt_dtb" "$virt_dts" || {
	echo "run_taimenrd_boot: dtc recompile of patched virt DTS failed" >&2
	exit 1
}

# --- run through the harness -------------------------------------------------
ver=$(qemu-system-aarch64 --version 2>/dev/null | head -n 1)
echo "run_taimenrd_boot: $ver"
echo "run_taimenrd_boot: repo=$REPO_DIR shim=$SHIM dtb=$virt_dtb payload=$PAYLOAD ($PAYLOAD_KIND) log=$LOG timeout=${TIMEOUT_SECS}s"

rc=0
QEMU_HARNESS_TIMEOUT=${TAIMENRD_TIMEOUT:-240} \
	bash tools/qemu_harness.sh "$SHIM" "$virt_dtb" "$PAYLOAD" "$LOG" \
	>"$WORKDIR/harness.stdout" || rc=$?
echo "run_taimenrd_boot: qemu_harness exited rc=$rc (124 = timeout kill at installer prompt, expected)"

show_log taimenrd "$LOG"

ok=1
if [ "$rc" -eq 2 ]; then
	echo "run_taimenrd_boot: qemu_harness preflight failed (rc=2)" >&2
	ok=0
fi
check() { # $1=label $2=ERE pattern
	if grep -Eq "$2" "$LOG" 2>/dev/null; then
		echo "run_taimenrd_boot: marker OK: $1"
	else
		echo "run_taimenrd_boot: marker MISSING: $1 ($2)" >&2
		ok=0
	fi
}
check "kernel version ($VERSION_LABEL)" "$VERSION_PATTERN"
check "root on rd0a" 'root on rd0a'
check "installer welcome" 'Welcome to the OpenBSD(/arm64)? 8\.0 installation program\.'

if [ "$ok" -eq 1 ]; then
	echo "run_taimenrd_boot: PASS (shim -> payload -> installer prompt; payload=$PAYLOAD [$PAYLOAD_KIND])"
	exit 0
fi
echo "run_taimenrd_boot: FAIL (payload=$PAYLOAD [$PAYLOAD_KIND])" >&2
exit 1
