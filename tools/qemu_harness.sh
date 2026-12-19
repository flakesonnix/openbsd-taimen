#!/usr/bin/env bash
# qemu_harness.sh -- run the boot shim under QEMU virt (host-only test).
#
# Usage: qemu_harness.sh <shim.bin> <test.dtb> <payload.bin> [logfile]
#   payload is the ramdisk ELF blob, loaded raw as a contiguous buffer.
#
# Memory map (fixed):
#   0x40000000  shim    linked at QEMU virt RAM base; with -DTEST_HARNESS
#                     its entry sets x0 = DTB address, QEMU's x0 ignored
#   0x44000000  DTB fixture (shim reads /chosen initrd bounds from it)
#   0x48000000  payload (shim reads linux,initrd-start/end = 0x48000000..end)
#   RAM: 512M at 0x40000000..0x60000000
#
# Exit status: 0 if the serial log is non-empty, 1 if it is empty (QEMU
# ran but produced no output, or failed), 2 on usage/pre-flight errors.
# Diagnostics go to stderr, the serial log verbatim to stdout. The shim
# normally spins forever after printing, so timeout killing QEMU
# (rc=124) is expected, not a failure; the caller checks its marker
# string in the log.
#
# Env: QEMU_HARNESS_TIMEOUT (seconds, default 10).
#
# Gotchas (QEMU generic-loader / virt, verified in QEMU v11.1.2 source):
# - loader,file=... without cpu-num= never sets the PC, so the shim
#   device carries cpu-num=0 (raw: PC=addr; ELF: PC=ELF entry).
# - The loader auto-detects ELF/U-Boot/HEX and ignores addr for non-raw
#   files, so DTB/payload use force-raw=on to land contiguously at addr.
# - virt writes its generated DTB as a ROM blob at RAM base 0x40000000
#   (hw/arm/virt.c virt_machine_done -> hw/arm/boot.c arm_load_dtb),
#   registered after the CLI loaders and copied at reset after them:
#   it may overwrite the shim head. Empty log? Check this first.

set -u

SHIM_ADDR=0x40000000
DTB_ADDR=0x44000000
PAYLOAD_ADDR=0x48000000
RAM_END=$((0x40000000 + 512 * 1024 * 1024)) # 0x60000000

die_preflight() {
	echo "qemu_harness: error: $*" >&2
	exit 2
}

usage() {
	echo "usage: $0 <shim.bin> <test.dtb> <payload.bin> [logfile]" >&2
	echo "  serial (PL011) is captured to logfile (default: temp file, printed then removed)" >&2
	echo "  env QEMU_HARNESS_TIMEOUT sets the run timeout in seconds (default 10)" >&2
}

[ $# -ge 3 ] && [ $# -le 4 ] || { usage; exit 2; }

SHIM=$1
DTB=$2
PAYLOAD=$3
LOG=${4:-}

for tool in qemu-system-aarch64 timeout wc mktemp dirname head; do
	command -v "$tool" >/dev/null 2>&1 ||
		die_preflight "required tool '$tool' not found in PATH (install qemu-system-aarch64; see shell.nix, e.g. 'nix develop')"
done

TIMEOUT_SECS=${QEMU_HARNESS_TIMEOUT:-10}
case $TIMEOUT_SECS in
	''|*[!0-9]*)
		die_preflight "QEMU_HARNESS_TIMEOUT must be a positive integer, got '$TIMEOUT_SECS'"
		;;
esac
[ "$TIMEOUT_SECS" -gt 0 ] ||
	die_preflight "QEMU_HARNESS_TIMEOUT must be > 0, got '$TIMEOUT_SECS'"

check_file() {
	# $1=label $2=path $3=max size in bytes
	case $2 in
		*,*)
			die_preflight "$1 path contains a comma, which QEMU -device parsing cannot handle: $2"
			;;
	esac
	[ -f "$2" ] || die_preflight "$1 not found: $2"
	[ -r "$2" ] || die_preflight "$1 not readable: $2"
	size=$(wc -c <"$2") || die_preflight "cannot size $1: $2"
	size=${size//[[:space:]]/}
	[ "$size" -gt 0 ] || die_preflight "$1 is empty: $2"
	[ "$size" -le "$3" ] ||
		die_preflight "$1 is $size bytes, exceeding the $3-byte space before the next load region / RAM end: $2"
}

# Load regions must not overlap: shim <64MiB to DTB, DTB <64MiB to payload,
# payload must end within RAM.
check_file shim "$SHIM" $((0x44000000 - 0x40000000))
check_file dtb "$DTB" $((0x48000000 - 0x44000000))
check_file payload "$PAYLOAD" $((RAM_END - 0x48000000))

TEMP_LOG=
if [ -z "$LOG" ]; then
	LOG=$(mktemp "${TMPDIR:-/tmp}/qemu_harness.XXXXXX.log") ||
		die_preflight "mktemp failed"
	TEMP_LOG=1
	trap 'rm -f -- "$LOG"' EXIT
else
	case $LOG in
		*,*)
			die_preflight "logfile path contains a comma, which QEMU -serial parsing cannot handle: $LOG"
			;;
	esac
	logdir=$(dirname -- "$LOG")
	[ -d "$logdir" ] || mkdir -p -- "$logdir" ||
		die_preflight "cannot create log directory: $logdir"
fi
# Truncate any stale log so an empty result cannot be a leftover file.
: >"$LOG" || die_preflight "cannot write logfile: $LOG"

ver=$(qemu-system-aarch64 --version 2>/dev/null | head -n 1)
echo "qemu_harness: $ver" >&2
echo "qemu_harness: shim=$SHIM dtb=$DTB payload=$PAYLOAD log=$LOG timeout=${TIMEOUT_SECS}s" >&2
echo "qemu_harness: running qemu-system-aarch64 -machine virt -cpu cortex-a57 -m 512M ..." >&2

# Shim via -kernel (ELF): virt's generated-DTB-at-RAM-base ROM overwrites a
# loader-loaded shim head (verified on QEMU 11.1.2); -kernel places the DTB
# after the kernel image instead. Raw .bin shim falls back to loader cpu-num=0.
case $SHIM in
	*.elf)
		shim_args=(-kernel "$SHIM")
		;;
	*)
		shim_args=(-device "loader,file=$SHIM,addr=$SHIM_ADDR,cpu-num=0")
		;;
esac

qemu_args=(
	-machine virt,acpi=off
	-cpu cortex-a57
	-m 512M
	-nographic
	-monitor none
	"${shim_args[@]}"
	-device "loader,file=$DTB,addr=$DTB_ADDR,force-raw=on"
	-device "loader,file=$PAYLOAD,addr=$PAYLOAD_ADDR,force-raw=on"
	-serial "file:$LOG"
	-display none
)

rc=0
timeout "$TIMEOUT_SECS" qemu-system-aarch64 "${qemu_args[@]}" || rc=$?

echo "qemu_harness: qemu exited rc=$rc (124 = timeout kill, expected once the shim spins)" >&2

if [ -s "$LOG" ]; then
	cat "$LOG"
	exit 0
fi

[ -n "$TEMP_LOG" ] && echo "qemu_harness: no serial output (temp log removed on exit; pass a logfile argument to keep it)" >&2 ||
	echo "qemu_harness: no serial output; see logfile $LOG" >&2
echo "qemu_harness: empty log means the shim never wrote to the PL011 (0x40000000 head may have been overwritten by virt's generated DTB -- see header)" >&2
exit 1
