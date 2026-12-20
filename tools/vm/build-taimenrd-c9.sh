#!/usr/bin/env bash
# build-taimenrd-c9.sh -- build TAIMENRD (C.9) in the OpenBSD VM, export
# bsd.rd.taimen.c9.
#
# *** DO-NOT-RUN-WHILE-VM-BUILDING ***
# One VM / one build at a time: this script assumes the VM is UP and
# IDLE. The lead runs it; do not run it while another VM build (or any
# other build-openbsd-vm.sh --root-console session) is in progress --
# the guest stage dir (/tmp/taimen-c9) and build tree (/usr/obj/build)
# are wiped unconditionally at launch. (Author-side verification was
# bash -n + --dry-run only; the full build is run by the lead.)
#
# Runs ON mireo (the build host, bash), never in the guest and never
# on a physical Pixel. It assumes the OpenBSD 8.0/arm64 VM is already
# booted and left running:
#   OPENBSD_VM_KEEP_RUNNING=1 ~/taimen-c3/vm/build-openbsd-vm.sh --boot-only
# (plain --boot-only powers QEMU off after its ssh check -- useless here.)
#
# What it does:
#   1. Stages into the guest (scp as VM_USER, /tmp/taimen-c9/):
#      $VM_DIR/sys.tar.gz, $MR_FS (default ~/taimen-c3/vm/mr.fs), repo
#      kernel/qc8998gcc.c, kernel/qc8998tlmm.c, kernel/qcuartdm.c,
#      kernel/TAIMENRD and repo patches/*.patch (lexical order;
#      currently 0001-qcuartdm-driver, 0002-qcgcc8998, 0003-qctlmm8998,
#      0004-qcdwusb-compat), plus a
#      generated guest build script.
#   2. Launches that script as root via --root-console (short commands,
#      nohup background, output to /tmp/taimen-c9/build.log -- the
#      console helper pumps ~3s per command and never waits for a
#      long build to finish, so completion is polled over ssh).
#   3. Guest-side patch application (chosen over a pre-patched tree):
#      fresh-extract sys.tar.gz into /usr/obj/build, patch -p1 each
#      patch in order, copy the kernel/*.c drivers over the
#      patch-embedded copies (kernel/ is authoritative: qcuartdm.c ->
#      sys/dev/fdt/qcuartdm_fdt.c, qc8998gcc.c -> .../qc8998gcc.c,
#      qc8998tlmm.c -> .../qc8998tlmm.c), cp TAIMENRD into
#      sys/arch/arm64/conf/, config TAIMENRD, make -j$MAKE_JOBS obj
#      && make -j$MAKE_JOBS (all stdout/stderr lands in build.log via
#      the nohup redirect), then the rdsetroot size gate + embed of
#      the unstripped obj/bsd with $MR_FS (never stripped), plus the
#      research/rdsetroot.md S5.4 prefix round-trip check.
#   4. Polls the guest status file over ssh until DONE / FAIL /
#      BUILD_TIMEOUT_SEC.
#   5. Fetches the guest build log to
#      $VM_DIR/build-taimenrd-c9.guest.log and scps the artifact out
#      to $OUT_FILE (default $VM_DIR/bsd.rd.taimen.c9), printing its
#      size and sha256. The VM is left running; stop it with
#      kill $(cat $VM_DIR/qemu.pid) (verify the pid first) or
#      --root-console 'halt -p'.
#
# Usage (on mireo):
#   rsync -a <repo>/ mireo:~/taimen-c3/repo/   (or tools/vm/ +
#       kernel/ + patches/ by any means; REPO_DIR auto-detects)
#   OPENBSD_VM_KEEP_RUNNING=1 \
#       ~/taimen-c3/vm/build-openbsd-vm.sh --boot-only
#   ~/taimen-c3/repo/tools/vm/build-taimenrd-c9.sh            # full build
#   ~/taimen-c3/repo/tools/vm/build-taimenrd-c9.sh --dry-run  # checks + plan only
#
# Env overrides:
#   REPO_DIR (auto: ../.. from this script, else ~/taimen-c3/repo,
#       else $PWD)  VM_DIR (~/taimen-c3/vm)  VM_USER (taimen)
#   SSH_PORT (2222)  SSH_KEY ($VM_DIR/id_vm_ed25519)
#   SYS_TARBALL ($VM_DIR/sys.tar.gz)  MR_FS ($VM_DIR/mr.fs)
#   OUT_FILE ($VM_DIR/bsd.rd.taimen.c9)
#   VM_BOOT_SCRIPT (next to this script, else $VM_DIR)
#   MAKE_JOBS (4)  BUILD_TIMEOUT_SEC (7200)  POLL_SEC (20)
#   TAIMENRD_C9_FORCE=1  start even if the guest status of a previous
#       run in this boot still says RUNNING (normally refused)
# VM_ROOT_PASSWORD / VM_PASSWORD are inherited by
# build-openbsd-vm.sh --root-console and are never set, printed or
# logged by this script.
set -euo pipefail

SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
VM_DIR=${VM_DIR:-"$HOME/taimen-c3/vm"}
VM_USER=${VM_USER:-taimen}
SSH_PORT=${SSH_PORT:-2222}
SSH_KEY=${SSH_KEY:-"$VM_DIR/id_vm_ed25519"}
SYS_TARBALL=${SYS_TARBALL:-"$VM_DIR/sys.tar.gz"}
MR_FS=${MR_FS:-"$VM_DIR/mr.fs"}
OUT_FILE=${OUT_FILE:-"$VM_DIR/bsd.rd.taimen.c9"}
MAKE_JOBS=${MAKE_JOBS:-4}
BUILD_TIMEOUT_SEC=${BUILD_TIMEOUT_SEC:-7200}
POLL_SEC=${POLL_SEC:-20}
FORCE=${TAIMENRD_C9_FORCE:-0}
GUEST_STAGE=/tmp/taimen-c9
DRY_RUN=0

T0=$SECONDS
log() { printf '[%s +%4ds] %s\n' "$(date +%T)" "$((SECONDS - T0))" "$*" >&2; }
die() { log "ERROR: $*"; exit 1; }

for arg in "$@"; do
	case $arg in
		--dry-run) DRY_RUN=1 ;;
		-h|--help) sed -n '2,/^set -euo pipefail$/p' "$0"; exit 0 ;;
		*) echo "build-taimenrd-c9: unknown argument: $arg (try --dry-run / --help)" >&2; exit 2 ;;
	esac
done

valid_uint() { # $1=value $2=name; dies unless a positive integer
	case $1 in
		''|*[!0-9]*) die "$2 must be a positive integer (got: $1)" ;;
	esac
	[ "$1" -gt 0 ] || die "$2 must be > 0 (got: $1)"
}

# ---------------------------------------------------------------- paths
REPO_DIR=${REPO_DIR:-}
resolve_repo_dir() {
	if [ -n "$REPO_DIR" ]; then
		[ -f "$REPO_DIR/kernel/TAIMENRD" ] ||
			die "REPO_DIR=$REPO_DIR has no kernel/TAIMENRD"
		return 0
	fi
	local cand
	for cand in "$SCRIPT_DIR/../.." "$HOME/taimen-c3/repo" "$PWD"; do
		if [ -f "$cand/kernel/TAIMENRD" ] && [ -d "$cand/patches" ]; then
			REPO_DIR=$(CDPATH= cd -- "$cand" && pwd)
			return 0
		fi
	done
	die "cannot find the repo checkout (no kernel/TAIMENRD + patches/); set REPO_DIR=<checkout>"
}

VM_BOOT_SCRIPT=${VM_BOOT_SCRIPT:-}
resolve_vm_boot_script() {
	if [ -z "$VM_BOOT_SCRIPT" ]; then
		local cand
		for cand in "$SCRIPT_DIR/build-openbsd-vm.sh" "$VM_DIR/build-openbsd-vm.sh"; do
			if [ -f "$cand" ]; then VM_BOOT_SCRIPT=$cand; break; fi
		done
	fi
	[ -n "$VM_BOOT_SCRIPT" ] ||
		die "build-openbsd-vm.sh not found (looked next to this script and in $VM_DIR); rsync tools/vm/ to mireo"
	[ -x "$VM_BOOT_SCRIPT" ] ||
		die "VM_BOOT_SCRIPT=$VM_BOOT_SCRIPT is not executable"
}

PATCHES=()
resolve_patches() {
	shopt -s nullglob
	PATCHES=("$REPO_DIR"/patches/*.patch)
	shopt -u nullglob
	[ "${#PATCHES[@]}" -ge 1 ] ||
		die "no patches/*.patch in $REPO_DIR/patches"
	local p
	for p in "${PATCHES[@]}"; do
		[ -s "$p" ] || die "patch file missing/empty: $p"
	done
}

# ---------------------------------------------------------------- checks
preflight_local() {
	local tool
	for tool in ssh scp; do
		command -v "$tool" >/dev/null 2>&1 || die "required tool not found on mireo host: $tool"
	done
	local f
	for f in \
		"$REPO_DIR/kernel/qc8998gcc.c" \
		"$REPO_DIR/kernel/qc8998tlmm.c" \
		"$REPO_DIR/kernel/qcuartdm.c" \
		"$REPO_DIR/kernel/TAIMENRD"; do
		[ -s "$f" ] || die "missing/empty repo file: $f"
	done
	[ -s "$SYS_TARBALL" ] ||
		die "missing sys.tar.gz: $SYS_TARBALL (build-openbsd-vm.sh downloads it into VM_DIR on first install)"
	[ -s "$MR_FS" ] ||
		die "missing mr.fs: $MR_FS (expected ~/taimen-c3/vm/mr.fs; build it per research/rdsetroot.md S5.3 or set MR_FS=...)"
	[ -f "$SSH_KEY" ] ||
		die "missing ssh key: $SSH_KEY (generated by build-openbsd-vm.sh in VM_DIR)"
	log "preflight OK: repo=$REPO_DIR"
	log "  patches: ${PATCHES[*]}"
	log "  sys.tar.gz=$SYS_TARBALL mr.fs=$MR_FS"
}

# --------------------------------------------------------- guest script
GUEST_TMP=""
cleanup() { [ -n "$GUEST_TMP" ] && rm -f "$GUEST_TMP"; }
trap cleanup EXIT

write_guest_script() { # $1 = dest path (host-local temp file)
	cat > "$1" <<'GUEST_EOF'
#!/bin/sh
# build-guest.sh -- GENERATED by build-taimenrd-c9.sh (host: mireo).
# Runs as root INSIDE the OpenBSD 8.0/arm64 VM, launched detached via
# --root-console + nohup; stdout/stderr is /tmp/taimen-c9/build.log.
# Progress goes to $STATUS (RUNNING -> DONE | FAIL rc=N) for the host
# poller. Do not edit by hand -- regenerate by re-running the host script.
set -eu
umask 022
PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin
export PATH

STAGE=/tmp/taimen-c9
BUILD=/usr/obj/build
SRC=$BUILD/sys
CONF=$SRC/arch/arm64/conf
COMPILE=$SRC/arch/arm64/compile/TAIMENRD
OBJ_BSD=$COMPILE/obj/bsd
MRFS=$STAGE/mr.fs
ART=$STAGE/bsd.rd.taimen.c9
STATUS=$STAGE/status
JOBS=${TAIMENRD_C9_JOBS:-4}

case $JOBS in
	''|*[!0-9]*) echo "TAIMENRD_C9_FAIL: bad TAIMENRD_C9_JOBS=$JOBS"; exit 1 ;;
esac
[ "$JOBS" -gt 0 ] || { echo "TAIMENRD_C9_FAIL: TAIMENRD_C9_JOBS must be > 0"; exit 1; }

SUCCESS=0
on_exit() {
	_rc=$?
	if [ "$SUCCESS" = 1 ]; then
		printf 'DONE\n' > "$STATUS" 2>/dev/null || true
	elif [ "$_rc" -ne 0 ]; then
		printf 'FAIL rc=%s\n' "$_rc" > "$STATUS" 2>/dev/null || true
		echo "TAIMENRD_C9_FAIL rc=$_rc (see $STAGE/build.log)"
	fi
}
trap on_exit 0
printf 'RUNNING\n' > "$STATUS"

fail() { echo "TAIMENRD_C9_FAIL: $*" >&2; exit 1; }
step() { echo "==> $*"; }

step "taimenrd-c9 guest build start: $(date) jobs=$JOBS"
id; uname -a
[ -s "$STAGE/sys.tar.gz" ] || fail "staged sys.tar.gz missing: $STAGE/sys.tar.gz"
[ -s "$MRFS" ] || fail "staged mr.fs missing: $MRFS"
for _f in qcuartdm.c qc8998gcc.c qc8998tlmm.c TAIMENRD; do
	[ -s "$STAGE/$_f" ] || fail "staged repo file missing: $STAGE/$_f"
done

# 1. Fresh source tree (idempotent re-runs; never patch on top of an
#    already-patched tree). /usr/obj/build is the documented build
#    location (/usr is ~86% full, /usr/src is only 2G of the tree).
step "fresh extract sys.tar.gz -> $BUILD"
case $BUILD in
	/usr/obj/build) ;;
	*) fail "refusing to rm -rf unexpected BUILD=$BUILD" ;;
esac
rm -rf "$BUILD"
mkdir -p "$BUILD"
tar -xzf "$STAGE/sys.tar.gz" -C "$BUILD"

# 2. Guest-side patch application, lexical order (0001 -> 0002 -> ...).
step "patch -p1 in $BUILD"
cd "$BUILD"
_npatch=0
for _p in "$STAGE"/patches/*.patch; do
	[ -f "$_p" ] || fail "no patches staged in $STAGE/patches"
	_npatch=$((_npatch + 1))
	step "patch -p1 < $_p"
	patch -p1 < "$_p"
done
[ "$_npatch" -ge 1 ] || fail "no patches applied"
if find "$BUILD" -name '*.rej' -print | grep -q .; then
	fail "patch left .rej files under $BUILD"
fi

# 3. kernel/*.c drivers over the patch-embedded copies, then TAIMENRD.
#    The patches carry the files.fdt + conf/files + GENERIC hunks; the
#    repo kernel/*.c files are authoritative for the driver bodies.
step "install drivers + TAIMENRD config"
cp "$STAGE/qcuartdm.c"  "$SRC/dev/fdt/qcuartdm_fdt.c"
cp "$STAGE/qc8998gcc.c" "$SRC/dev/fdt/qc8998gcc.c"
cp "$STAGE/qc8998tlmm.c" "$SRC/dev/fdt/qc8998tlmm.c"
cp "$STAGE/TAIMENRD"    "$CONF/TAIMENRD"
for _d in qcuartdm qc8998gcc qc8998tlmm; do
	grep -q "$_d" "$SRC/dev/fdt/files.fdt" ||
		fail "files.fdt has no $_d entry after patches (patch/ tree mismatch?)"
done
grep -q 'qc8998tlmm' "$SRC/conf/files" ||
	fail "sys/conf/files has no qc8998tlmm device line after patches"

# 4. config + build. Output lands in build.log via the nohup redirect
#    on the host side (task shorthand: make -j$JOBS >log).
step "config TAIMENRD"
cd "$CONF" && config TAIMENRD
step "make -j$JOBS obj && make -j$JOBS"
cd "$COMPILE" && make -j"$JOBS" obj && make -j"$JOBS"
[ -f "$OBJ_BSD" ] || { ls -l "$COMPILE" "$COMPILE/obj" 2>&1; fail "obj/bsd not produced: $OBJ_BSD"; }

# 5. rdsetroot: size gate against the unstripped obj/bsd, embed mr.fs
#    into a copy (never strip either file), verify round-trip prefix
#    and identical size (research/rdsetroot.md S5.4).
step "rdsetroot size gate + embed"
command -v rdsetroot >/dev/null 2>&1 ||
	fail "rdsetroot not found in guest PATH (expected /usr/sbin/rdsetroot from base)"
CAP=$(rdsetroot -s "$OBJ_BSD" | awk '{print $NF}')
FSBYTES=$(wc -c < "$MRFS" | awk '{print $1}')
echo "rd_root capacity=$CAP mr.fs bytes=$FSBYTES"
case $CAP in
	''|*[!0-9]*) fail "rdsetroot -s gave non-numeric capacity: $CAP" ;;
esac
case $FSBYTES in
	''|*[!0-9]*) fail "wc -c gave non-numeric mr.fs size: $FSBYTES" ;;
esac
[ "$FSBYTES" -le "$CAP" ] ||
	fail "mr.fs ($FSBYTES) exceeds rd_root capacity ($CAP); enlarge MINIROOTSIZE in kernel/TAIMENRD"
cp -p "$OBJ_BSD" "$ART"
rdsetroot "$ART" "$MRFS"
rdsetroot -s "$ART"
step "rdsetroot round-trip prefix check"
rdsetroot -x "$ART" "$STAGE/mr.fs.check"
head -c "$FSBYTES" "$STAGE/mr.fs.check" | cmp - "$MRFS" ||
	fail "embedded image prefix does not match staged mr.fs"
echo "embed prefix OK"
OBJ_BYTES=$(wc -c < "$OBJ_BSD" | awk '{print $1}')
ART_BYTES=$(wc -c < "$ART" | awk '{print $1}')
[ "$OBJ_BYTES" = "$ART_BYTES" ] ||
	fail "artifact size changed across rdsetroot: obj/bsd=$OBJ_BYTES artifact=$ART_BYTES"
if command -v sha256 >/dev/null 2>&1; then
	sha256 "$ART" "$MRFS" || true
fi
ls -l "$OBJ_BSD" "$ART"
SUCCESS=1
echo "TAIMENRD_C9_DONE artifact=$ART"
exit 0
GUEST_EOF
}

# ------------------------------------------------------------------- ssh
SSH_OPTS=(-i "$SSH_KEY" -p "$SSH_PORT"
	-o IdentitiesOnly=yes -o StrictHostKeyChecking=no
	-o UserKnownHostsFile=/dev/null -o LogLevel=ERROR
	-o ConnectTimeout=10 -o BatchMode=yes)
SCP_OPTS=(-i "$SSH_KEY" -P "$SSH_PORT"
	-o IdentitiesOnly=yes -o StrictHostKeyChecking=no
	-o UserKnownHostsFile=/dev/null -o LogLevel=ERROR
	-o ConnectTimeout=10 -o BatchMode=yes)
ssh_guest() { ssh "${SSH_OPTS[@]}" "$VM_USER@localhost" "$@"; }
scp_to_guest() { scp "${SCP_OPTS[@]}" "$@" "$VM_USER@localhost:$GUEST_STAGE/"; }
scp_from_guest() { scp "${SCP_OPTS[@]}" "$VM_USER@localhost:$1" "$2"; }

preflight_vm() {
	[ -S "$VM_DIR/serial.sock" ] ||
		die "no serial socket at $VM_DIR/serial.sock -- boot the VM and leave it running: OPENBSD_VM_KEEP_RUNNING=1 $VM_DIR/build-openbsd-vm.sh --boot-only"
	local i
	for i in 1 2 3 4 5 6; do
		if ssh_guest true 2>/dev/null; then
			log "guest sshd reachable as $VM_USER@localhost:$SSH_PORT"
			return 0
		fi
		log "guest ssh not up yet (try $i/6), retrying in 5s"
		sleep 5
	done
	die "guest sshd unreachable at $VM_USER@localhost:$SSH_PORT (key $SSH_KEY); is the VM booted with OPENBSD_VM_KEEP_RUNNING=1?"
}

guard_not_running() {
	local prev
	prev=$(ssh_guest "cat $GUEST_STAGE/status" 2>/dev/null || true)
	case $prev in
		RUNNING*)
			if [ "$FORCE" = 1 ]; then
				log "WARNING: previous guest run still says RUNNING; TAIMENRD_C9_FORCE=1: proceeding anyway"
			else
				die "a previous taimenrd-c9 build in this boot still says RUNNING ($GUEST_STAGE/status); let it finish (poll $GUEST_STAGE/build.log over ssh) or set TAIMENRD_C9_FORCE=1 to wipe it"
			fi
			;;
	esac
}

stage_files() { # $1 = host-local guest script path
	log "staging guest dir $GUEST_STAGE (rm -rf + mkdir over ssh)"
	ssh_guest "rm -rf $GUEST_STAGE && mkdir -p $GUEST_STAGE/patches" ||
		die "cannot prepare $GUEST_STAGE in guest"
	log "scp sys.tar.gz + mr.fs"
	ssh_guest "mkdir -p $GUEST_STAGE" >/dev/null
	scp "${SCP_OPTS[@]}" "$SYS_TARBALL" "$MR_FS" "$VM_USER@localhost:$GUEST_STAGE/" ||
		die "scp of sys.tar.gz/mr.fs failed"
	log "scp drivers + TAIMENRD + patches"
	scp_to_guest \
		"$REPO_DIR/kernel/qc8998gcc.c" \
		"$REPO_DIR/kernel/qc8998tlmm.c" \
		"$REPO_DIR/kernel/qcuartdm.c" \
		"$REPO_DIR/kernel/TAIMENRD" ||
		die "scp of kernel/ files failed"
	local p
	for p in "${PATCHES[@]}"; do
		scp "${SCP_OPTS[@]}" "$p" "$VM_USER@localhost:$GUEST_STAGE/patches/" ||
			die "scp of patch failed: $p"
	done
	scp "${SCP_OPTS[@]}" "$1" "$VM_USER@localhost:$GUEST_STAGE/build-guest.sh" ||
		die "scp of guest build script failed"
	log "staged: sys.tar.gz mr.fs qc8998gcc.c qc8998tlmm.c qcuartdm.c TAIMENRD patches/ build-guest.sh"
}

launch_build() {
	log "launching guest build via --root-console (nohup, log: $GUEST_STAGE/build.log)"
	"$VM_BOOT_SCRIPT" --root-console \
		"chmod +x $GUEST_STAGE/build-guest.sh" \
		"nohup env TAIMENRD_C9_JOBS=$MAKE_JOBS sh $GUEST_STAGE/build-guest.sh >$GUEST_STAGE/build.log 2>&1 </dev/null &" ||
		die "--root-console launch failed (VM serial socket dead? see boot-serial.log)"
	log "guest build launched detached; polling status (timeout ${BUILD_TIMEOUT_SEC}s)"
}

poll_build() { # returns 0=DONE, 1=FAIL, 2=timeout, 3=lost ssh
	local deadline=$((SECONDS + BUILD_TIMEOUT_SEC))
	local status="" fails=0
	while [ "$SECONDS" -lt "$deadline" ]; do
		if status=$(ssh_guest "cat $GUEST_STAGE/status" 2>/dev/null) &&
			[ -n "$status" ]; then
			fails=0
			case $status in
				DONE*) log "guest build DONE"; return 0 ;;
				FAIL*) log "guest build reported: $status"; return 1 ;;
			esac
		else
			fails=$((fails + 1))
			if [ "$fails" -gt 20 ]; then
				log "ERROR: lost ssh to guest for ~$((fails * POLL_SEC))s+ (build may still be running in the guest)"
				return 3
			fi
		fi
		log "waiting (+$((SECONDS - T0))s, status=${status:-?}); guest log tail:"
		ssh_guest "tail -n 3 $GUEST_STAGE/build.log" 2>/dev/null || true
		sleep "$POLL_SEC"
	done
	log "ERROR: guest build did not finish within ${BUILD_TIMEOUT_SEC}s"
	return 2
}

fetch_guest_log() {
	if scp_from_guest "$GUEST_STAGE/build.log" "$VM_DIR/build-taimenrd-c9.guest.log" 2>/dev/null; then
		log "guest build log saved: $VM_DIR/build-taimenrd-c9.guest.log"
	else
		log "WARNING: could not fetch $GUEST_STAGE/build.log from guest"
	fi
}

export_artifact() {
	local tmp="$OUT_FILE.tmp.$$"
	mkdir -p "$(dirname -- "$OUT_FILE")"
	log "exporting $GUEST_STAGE/bsd.rd.taimen.c9 -> $OUT_FILE"
	scp_from_guest "$GUEST_STAGE/bsd.rd.taimen.c9" "$tmp" ||
		die "scp of artifact out of the guest failed"
	[ -s "$tmp" ] || die "exported artifact is empty: $tmp"
	mv "$tmp" "$OUT_FILE"
	log "artifact: $OUT_FILE"
	wc -c "$OUT_FILE" | awk '{print "  bytes:", $1}'
	if command -v sha256sum >/dev/null 2>&1; then
		sha256sum "$OUT_FILE" | awk '{print "  sha256:", $1}'
	fi
}

print_plan() {
	cat <<EOF
build-taimenrd-c9.sh --dry-run plan (NO guest contact, nothing staged)
  repo:        $REPO_DIR
  VM_DIR:      $VM_DIR  (serial.sock + ssh :$SSH_PORT as $VM_USER, key $SSH_KEY)
  boot helper: $VM_BOOT_SCRIPT
  sys.tar.gz:  $SYS_TARBALL
  mr.fs:       $MR_FS
  patches:     ${PATCHES[*]}
  drivers:     kernel/qc8998gcc.c kernel/qc8998tlmm.c kernel/qcuartdm.c
  config:      kernel/TAIMENRD
  guest stage: $GUEST_STAGE/ (+ patches/, build-guest.sh, build.log, status)
  guest tree:  /usr/obj/build (fresh extract, patch -p1 in order, cp drivers+TAIMENRD)
  guest build: config TAIMENRD; make -j$MAKE_JOBS obj && make -j$MAKE_JOBS
  rdsetroot:   unstripped obj/bsd + staged mr.fs -> bsd.rd.taimen.c9 (never stripped)
  poll:        ssh status file every ${POLL_SEC}s, timeout ${BUILD_TIMEOUT_SEC}s
  host log:    $VM_DIR/build-taimenrd-c9.guest.log
  export:      scp out bsd.rd.taimen.c9 -> $OUT_FILE
  launch cmd:  $VM_BOOT_SCRIPT --root-console 'chmod +x $GUEST_STAGE/build-guest.sh' \\
                 'nohup env TAIMENRD_C9_JOBS=$MAKE_JOBS sh $GUEST_STAGE/build-guest.sh >$GUEST_STAGE/build.log 2>&1 </dev/null &'
EOF
}

main() {
	valid_uint "$MAKE_JOBS" MAKE_JOBS
	valid_uint "$BUILD_TIMEOUT_SEC" BUILD_TIMEOUT_SEC
	valid_uint "$POLL_SEC" POLL_SEC
	resolve_repo_dir
	resolve_vm_boot_script
	resolve_patches
	preflight_local

	GUEST_TMP=$(mktemp "${TMPDIR:-/tmp}/taimenrd-c9-guest.XXXXXX") ||
		die "mktemp failed"
	write_guest_script "$GUEST_TMP"
	if command -v sh >/dev/null 2>&1; then
		sh -n "$GUEST_TMP" || die "generated guest script fails local 'sh -n' syntax check"
		log "generated guest script passes local sh -n"
	else
		log "WARNING: no local sh for guest-script syntax check (skipped)"
	fi

	if [ "$DRY_RUN" = 1 ]; then
		print_plan
		log "dry-run OK (local checks only; VM untouched)"
		return 0
	fi

	log "host=mireo assumed; VM_DIR=$VM_DIR ssh=$VM_USER@localhost:$SSH_PORT jobs=$MAKE_JOBS"
	preflight_vm
	guard_not_running
	stage_files "$GUEST_TMP"
	launch_build

	local rc=0
	poll_build || rc=$?
	fetch_guest_log
	case $rc in
		0) ;;
		1) die "guest build FAILED; see $VM_DIR/build-taimenrd-c9.guest.log (guest copy: $GUEST_STAGE/build.log)" ;;
		2) die "guest build TIMED OUT after ${BUILD_TIMEOUT_SEC}s; it may still be running in the guest -- poll $GUEST_STAGE/status + build.log over ssh before re-running (TAIMENRD_C9_FORCE=1 wipes a stale RUNNING stage)" ;;
		*) die "lost contact with guest during build; check $VM_DIR/boot-serial.log, then ssh tail $GUEST_STAGE/build.log" ;;
	esac

	export_artifact
	log "SUCCESS: $OUT_FILE"
	log "VM left running (ssh -i $SSH_KEY -p $SSH_PORT $VM_USER@localhost); stop it when done (verify pid in $VM_DIR/qemu.pid first)"
}

main "$@"
