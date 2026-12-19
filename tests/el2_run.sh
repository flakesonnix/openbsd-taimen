#!/usr/bin/env bash
# el2_run.sh -- EL2-entry validation (Phase C.5, Task A1).
#
# Intended host: mireo (~/taimen-c3/repo mirror, system QEMU 11.1.2):
#   ssh mireo 'cd ~/taimen-c3/repo && bash tests/el2_run.sh'
#
# Runs the C.4 QEMU setup entering at EL2:
#   qemu-system-aarch64 -machine virt,acpi=off,virtualization=on
#     -cpu cortex-a57 -m 512M -kernel boot/shim.elf
#     -device loader,file=$DTB,addr=0x44000000,force-raw=on
#     -device loader,file=$BSDRD,addr=0x48000000,force-raw=on
#     -serial file:$LOG -display none -monitor none
# (`virtualization=<bool>` verified in `qemu-system-aarch64 -machine
# virt,help` on QEMU 11.1.2; it gives the CPU a real EL2.)
#
# Exit 0 iff the serial log shows: shim EL=0x2, PSCI 1.1, and the
# installer prompt (same markers as tests/fixtures/obsd-qemu-boot.log).
# The guest waits at the prompt, so QEMU is always killed by timeout
# (rc=124 expected, not a failure).
#
# DTB PSCI conduit patch (read before removing):
#   The stock QEMU virt DTB (/tmp/virt2.dtb) has /psci method="hvc".
#   Entered at EL2 with no hypervisor below, OpenBSD __start calls
#   drop_to_el1, which overwrites VBAR_EL2 with its own hyp_vectors
#   (all `b .` empty spins). The later HVC #0 from psci_attach then
#   traps to EL2 with nobody implementing PSCI: -d int shows
#   "Taking exception 11 [Hypervisor Call] ... from EL1 to EL2 ...
#   ELR 0xffffff800038ae24 (hvc_call+8)" followed by an endless
#   EL2 Prefetch Abort loop, serial stalled at "psci0 at mainbus0".
#   This script therefore patches a temp copy of the DTB,
#   method "hvc" -> "smc" (same length; exactly one "hvc\0" in the
#   blob), so PSCI SMC reaches EL3 (QEMU pseudo-firmware). Taimen's
#   stock DTB already uses method="smc", so this is a QEMU-fixture
#   workaround only, not a shim/device behaviour change.
#
# Known shim issue at EL2 (NOT worked around here; fix in shim_main.c):
#   The shim jumps to the kernel with x29 = its own C frame pointer
#   (0x40011840 = stack_top 0x40011900 - 0xc0). __start calls
#   drop_to_el1 before get_virt_delta, and drop_to_el1 computes
#   VBAR_EL2 = hyp_vectors_PA - x29, i.e. 0x4977a800 - 0x40011840
#   = 0x9768fc0 (garbage; -d int confirms EL2 vectors there).
#   Harmless once an EL2 exception never fires (conduit=smc above),
#   but any EL2 trap loops on Prefetch Abort. Proposed shim fix:
#   zero x29 (and x30) in the jump asm before `br x9`:
#       "mov x29, xzr\n\t" "mov x30, xzr\n\t" ... "br x9\n"
#   with "x29", "x30" added to the clobber list.
#
# Env:
#   DTB      virt DTB fixture   (default /tmp/virt2.dtb)
#   BSDRD    OpenBSD ramdisk    (default $HOME/taimen-c3/bsd.rd)
#   LOG      serial log output  (default /tmp/el2-log.txt)
#   TIMEOUT  QEMU timeout secs  (default 240; prompt appears in ~2s)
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
cd "$REPO_DIR" || { echo "el2_run: cannot cd to repo dir $REPO_DIR" >&2; exit 2; }

DTB=${DTB:-/tmp/virt2.dtb}
BSDRD=${BSDRD:-$HOME/taimen-c3/bsd.rd}
LOG=${LOG:-/tmp/el2-log.txt}
TIMEOUT=${TIMEOUT:-240}
SHIM=boot/shim.elf

for f in "$SHIM" "$DTB" "$BSDRD"; do
	[ -s "$f" ] || { echo "el2_run: missing/empty $f" >&2; exit 2; }
done
command -v qemu-system-aarch64 >/dev/null 2>&1 || {
	echo "el2_run: qemu-system-aarch64 not found" >&2; exit 2; }
command -v perl >/dev/null 2>&1 || { echo "el2_run: perl not found" >&2; exit 2; }

WORKDIR=$(mktemp -d "${TMPDIR:-/tmp}/taimen-el2.XXXXXX") || exit 2
trap 'rm -rf -- "$WORKDIR"' EXIT
PATCHED_DTB=$WORKDIR/virt-smc.dtb
cp "$DTB" "$PATCHED_DTB" || exit 2
if grep -aq 'hvc' "$PATCHED_DTB"; then
	perl -i -pe 's/hvc\x00/smc\x00/' "$PATCHED_DTB" || exit 2
	ndiff=$(cmp -l "$DTB" "$PATCHED_DTB" 2>/dev/null | wc -l)
	ndiff=${ndiff//[[:space:]]/}
	echo "el2_run: patched /psci method hvc->smc in temp DTB ($ndiff byte(s) differ)"
	[ "$ndiff" -ge 1 ] && [ "$ndiff" -le 2 ] || {
		echo "el2_run: unexpected DTB patch size ($ndiff)" >&2; exit 2; }
else
	echo "el2_run: no 'hvc' in DTB, using it as-is"
fi

ver=$(qemu-system-aarch64 --version 2>/dev/null | head -n 1)
echo "el2_run: $ver"
echo "el2_run: repo=$REPO_DIR shim=$SHIM dtb=$PATCHED_DTB bsrd=$BSDRD log=$LOG timeout=${TIMEOUT}s"
rm -f "$LOG"
timeout "$TIMEOUT" qemu-system-aarch64 \
	-machine virt,acpi=off,virtualization=on \
	-cpu cortex-a57 -m 512M \
	-kernel "$SHIM" \
	-device "loader,file=$PATCHED_DTB,addr=0x44000000,force-raw=on" \
	-device "loader,file=$BSDRD,addr=0x48000000,force-raw=on" \
	-serial "file:$LOG" \
	-display none -monitor none
rc=$?
echo "el2_run: qemu exited rc=$rc (124 = timeout kill at prompt, expected)"

[ -s "$LOG" ] || { echo "el2_run: FAIL: no serial log" >&2; exit 1; }
echo "--- serial log: $LOG ---"
cat "$LOG"
echo "--- end serial log ---"

ok=1
check() { # $1=label $2=ERE pattern
	if grep -Eq "$2" "$LOG"; then
		echo "el2_run: marker OK: $1"
	else
		echo "el2_run: marker MISSING: $1 ($2)" >&2
		ok=0
	fi
}
check "shim entered at EL2" 'shim: state EL=0x0*2 '
check "PSCI via SMC" 'psci0 at mainbus0: PSCI 1\.1'
check "GIC/timer probe after drop" 'ampintc0 at mainbus0'
check "installer welcome" 'Welcome to the OpenBSD/arm64 8\.0 installation program\.'
check "installer prompt" '\(I\)nstall, \(U\)pgrade, \(A\)utoinstall or \(S\)hell\?'

if [ "$ok" -eq 1 ]; then
	echo "el2_run: PASS (EL2 entry -> drop_to_el1 -> installer prompt)"
	exit 0
fi
echo "el2_run: FAIL" >&2
exit 1
