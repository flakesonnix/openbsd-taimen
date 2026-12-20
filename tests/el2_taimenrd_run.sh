#!/usr/bin/env bash
# el2_taimenrd_run.sh -- EL2-entry validation for the TAIMENRD payload
# (Phase C.8, Task A11). Adapted from tests/el2_run.sh (Phase C.5/A1);
# see that file for the full DTB-conduit / shim-x29 background.
#
# Intended host: mireo (~/taimen-c3/repo mirror, system QEMU 11.1.2):
#   ssh mireo 'cd ~/taimen-c3/repo && bash tests/el2_taimenrd_run.sh'
#
# Payload selection:
#   1. $BSDRD if set (explicit override, always honoured);
#   2. $HOME/taimen-c3/bsd.rd.taimen if present (the TAIMENRD ramdisk);
#   3. otherwise fall back to stock $HOME/taimen-c3/bsd.rd WITH a
#      warning line: a PASS on the fallback only proves EL2 entry
#      against stock RAMDISK, NOT against TAIMENRD.
# Either way the chosen payload is printed in the banner and the
# "payload=" line before QEMU starts.
#
# Runs the C.4 QEMU setup entering at EL2 with the selected payload:
#   qemu-system-aarch64 -machine virt,acpi=off,virtualization=on
#     -cpu cortex-a57 -m 512M -kernel boot/shim.elf
#     -device loader,file=$DTB,addr=0x44000000,force-raw=on
#     -device loader,file=$PAYLOAD,addr=0x48000000,force-raw=on
#     -serial file:$LOG -display none -monitor none
# (`virtualization=<bool>` verified in `qemu-system-aarch64 -machine
# virt,help` on QEMU 11.1.2; it gives the CPU a real EL2.)
#
# Exit 0 iff the serial log shows all of:
#   - shim entered at EL2:  "shim: state EL=0x0000000000000002 ..."
#   - PSCI via SMC:         "psci0 at mainbus0: PSCI 1.1"
#     (requires the DTB conduit patch below; with method="hvc" the
#     HVC traps to EL2 hyp_vectors spins and boot stalls at psci0)
#   - "root on rd0a ..."
#   - installer welcome:    "Welcome to the OpenBSD/arm64 8.0
#     installation program." (+ the (I)nstall prompt)
# The guest waits at the prompt, so QEMU is always killed by timeout
# (rc=124 expected, not a failure).
#
# DTB PSCI conduit patch (identical trick to el2_run.sh, read there
# before removing): the stock QEMU virt DTB (/tmp/virt2.dtb) has
# /psci method="hvc". Entered at EL2 with no hypervisor below, the
# later HVC #0 traps to EL2 with nobody implementing PSCI. This
# script patches a temp copy, method "hvc" -> "smc" (same length;
# exactly one "hvc\0" in the blob; 2 bytes differ), so PSCI SMC
# reaches EL3 (QEMU pseudo-firmware). Taimen's stock DTB already
# uses method="smc", so this is a QEMU-fixture workaround only.
#
# Known shim issue at EL2 (NOT worked around here; see el2_run.sh):
# the shim jumps to the kernel with x29 = its own C frame pointer,
# so drop_to_el1 computes a garbage VBAR_EL2. Harmless as long as
# conduit=smc means no EL2 exception fires.
#
# Env:
#   BSDRD    payload override  (default: auto-select, see above)
#   DTB      virt DTB fixture  (default /tmp/virt2.dtb)
#   LOG      serial log output (default /tmp/el2-taimenrd-log.txt)
#   TIMEOUT  QEMU timeout secs (default 240; prompt appears in ~2s)
set -u

SCRIPT_PATH=${BASH_SOURCE[0]:-$0}
SCRIPT_DIR=$(cd -- "$(dirname -- "$SCRIPT_PATH")" 2>/dev/null && pwd) || SCRIPT_DIR=$PWD
REPO_DIR=$(dirname -- "$SCRIPT_DIR")
if [ ! -f "$REPO_DIR/boot/shim.elf" ]; then
	if [ -f "$HOME/taimen-c3/repo/boot/shim.elf" ]; then
		REPO_DIR=$HOME/taimen-c3/repo
	elif [ -f "$PWD/boot/shim.elf" ]; then
		REPO_DIR=$PWD
	fi
fi
cd "$REPO_DIR" || { echo "el2_taimenrd_run: cannot cd to repo dir $REPO_DIR" >&2; exit 2; }

DTB=${DTB:-/tmp/virt2.dtb}
LOG=${LOG:-/tmp/el2-taimenrd-log.txt}
TIMEOUT=${TIMEOUT:-240}
SHIM=boot/shim.elf

# --- payload selection -------------------------------------------------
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
	echo "el2_taimenrd_run: WARNING: TAIMENRD payload $TAIMENRD_PAYLOAD not present; falling back to stock $STOCK_PAYLOAD (a PASS here does NOT validate TAIMENRD)" >&2
else
	echo "el2_taimenrd_run: no payload: neither BSDRD override, nor $TAIMENRD_PAYLOAD, nor stock $STOCK_PAYLOAD exists" >&2
	exit 2
fi
echo "el2_taimenrd_run: payload kind: $PAYLOAD_KIND"
echo "el2_taimenrd_run: payload file: $PAYLOAD"

for f in "$SHIM" "$DTB" "$PAYLOAD"; do
	[ -s "$f" ] || { echo "el2_taimenrd_run: missing/empty $f" >&2; exit 2; }
done
command -v qemu-system-aarch64 >/dev/null 2>&1 || {
	echo "el2_taimenrd_run: qemu-system-aarch64 not found" >&2; exit 2; }
command -v perl >/dev/null 2>&1 || { echo "el2_taimenrd_run: perl not found" >&2; exit 2; }

WORKDIR=$(mktemp -d "${TMPDIR:-/tmp}/taimen-el2-taimenrd.XXXXXX") || exit 2
trap 'rm -rf -- "$WORKDIR"' EXIT
PATCHED_DTB=$WORKDIR/virt-smc.dtb
cp "$DTB" "$PATCHED_DTB" || exit 2
if grep -aq 'hvc' "$PATCHED_DTB"; then
	perl -i -pe 's/hvc\x00/smc\x00/' "$PATCHED_DTB" || exit 2
	ndiff=$(cmp -l "$DTB" "$PATCHED_DTB" 2>/dev/null | wc -l)
	ndiff=${ndiff//[[:space:]]/}
	echo "el2_taimenrd_run: patched /psci method hvc->smc in temp DTB ($ndiff byte(s) differ)"
	[ "$ndiff" -ge 1 ] && [ "$ndiff" -le 2 ] || {
		echo "el2_taimenrd_run: unexpected DTB patch size ($ndiff)" >&2; exit 2; }
else
	echo "el2_taimenrd_run: no 'hvc' in DTB, using it as-is"
fi

ver=$(qemu-system-aarch64 --version 2>/dev/null | head -n 1)
echo "el2_taimenrd_run: $ver"
echo "el2_taimenrd_run: repo=$REPO_DIR shim=$SHIM dtb=$PATCHED_DTB payload=$PAYLOAD ($PAYLOAD_KIND) log=$LOG timeout=${TIMEOUT}s"
rm -f "$LOG"
timeout "$TIMEOUT" qemu-system-aarch64 \
	-machine virt,acpi=off,virtualization=on \
	-cpu cortex-a57 -m 512M \
	-kernel "$SHIM" \
	-device "loader,file=$PATCHED_DTB,addr=0x44000000,force-raw=on" \
	-device "loader,file=$PAYLOAD,addr=0x48000000,force-raw=on" \
	-serial "file:$LOG" \
	-display none -monitor none
rc=$?
echo "el2_taimenrd_run: qemu exited rc=$rc (124 = timeout kill at prompt, expected)"

[ -s "$LOG" ] || { echo "el2_taimenrd_run: FAIL: no serial log" >&2; exit 1; }
echo "--- serial log: $LOG ---"
cat "$LOG"
echo "--- end serial log ---"

ok=1
check() { # $1=label $2=ERE pattern
	if grep -Eq "$2" "$LOG"; then
		echo "el2_taimenrd_run: marker OK: $1"
	else
		echo "el2_taimenrd_run: marker MISSING: $1 ($2)" >&2
		ok=0
	fi
}
check "shim entered at EL2" 'shim: state EL=0x0*2 '
check "PSCI via SMC" 'psci0 at mainbus0: PSCI 1\.1'
check "root on rd0a" 'root on rd0a '
check "installer welcome" 'Welcome to the OpenBSD/arm64 8\.0 installation program\.'
check "installer prompt" '\(I\)nstall, \(U\)pgrade, \(A\)utoinstall or \(S\)hell\?'

if [ "$ok" -eq 1 ]; then
	echo "el2_taimenrd_run: PASS (EL2 entry -> drop_to_el1 -> installer prompt; payload=$PAYLOAD [$PAYLOAD_KIND])"
	exit 0
fi
echo "el2_taimenrd_run: FAIL (payload=$PAYLOAD [$PAYLOAD_KIND])" >&2
exit 1
