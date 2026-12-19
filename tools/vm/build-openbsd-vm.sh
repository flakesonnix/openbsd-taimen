#!/usr/bin/env bash
# build-openbsd-vm.sh -- OpenBSD 8.0 arm64 build VM on QEMU virt (TCG).
#
# Runs ON mireo (the build host), never touches a physical Pixel.
# Creates/boots an unattended-installed OpenBSD VM used to (a) verify the
# stock toolchain/kernel build and (b) build the taimen kernel
# (kernel/TAIMEN + patches/0001-qcuartdm-driver.patch).
#
# Usage (on mireo, after rsyncing tools/vm/ there):
#   ~/taimen-c3/vm/build-openbsd-vm.sh              # download + install + ssh check
#   ~/taimen-c3/vm/build-openbsd-vm.sh --boot-only  # boot installed VM, ssh check, power off
#   OPENBSD_VM_REINSTALL=1 .../build-openbsd-vm.sh  # wipe root.qcow2 (kept as .bak.<ts>) and reinstall
#   OPENBSD_VM_KEEP_RUNNING=1 .../build-openbsd-vm.sh --boot-only
#                                                   # leave QEMU running for interactive ssh
#   ~/taimen-c3/vm/build-openbsd-vm.sh --root-console '<cmd>' [...]
#                                                   # root login on the serial
#                                                   # console (VM must be running
#                                                   # with KEEP_RUNNING, serial.sock
#                                                   # present); runs each <cmd> in
#                                                   # the root shell. See below.
#
# Env overrides:
#   VM_DIR (default ~/taimen-c3/vm)  MEM_MB (4096)  SMP (4)
#   SSH_PORT (2222)  HTTP_PORT (18080)  DISK_G (16)
#   VM_HOSTNAME (taimen-vm)  VM_USER (taimen)  VM_TIMEZONE (Europe/Berlin)
#   VM_PASSWORD / VM_ROOT_PASSWORD (default: taimen-vm; fall back to each other)
#   VM_ROOT_DISK (sd1 = 2nd virtio-blk-pci; sd0 is install80.img)
#   OPENBSD_VM_EFI_CODE  INSTALL_TIMEOUT_SEC (3600)  SSH_WAIT_SEC (900)
#   OPENBSD_VM_SKIP_BOOT_CHECK=1
#
# Layout in VM_DIR (host mireo, NOT in the git repo):
#   install80.img base80.tgz comp80.tgz sys.tar.gz SHA256  (verified downloads)
#   root.qcow2                       16G system disk
#   http/install.conf                generated autoinstall response file
#   id_vm_ed25519(.pub)              generated ssh key for VM_USER
#   install-serial.log boot-serial.log ssh-check.log qemu.pid
#   .install-done / .installed       phase markers (idempotency)
#
# Idempotency: existing verified downloads are reused; an installed VM
# (.install-done) is not reinstalled unless OPENBSD_VM_REINSTALL=1.
#
# Access after a successful run:
#   ssh -i ~/taimen-c3/vm/id_vm_ed25519 -p 2222 taimen@localhost
#   (password login also works with the VM_PASSWORD above; root password
#    login over ssh is disabled by the autoinstall template.)
# QEMU must be running for that (see --boot-only / OPENBSD_VM_KEEP_RUNNING=1).
#
# Root access: the fresh install has NO /etc/doas.conf, so doas(1) is
# disabled ("doas is not enabled") even though the user is in wheel.
# Root is reachable on the serial console (secure tty, root password):
#   ~/taimen-c3/vm/build-openbsd-vm.sh --root-console 'id'
# One-time fix from that root shell (then doas works over ssh):
#   printf 'permit persist :wheel\n' > /etc/doas.conf
#
# Kernel build (files via ssh as taimen, builds as root on the console;
# /tmp is cleared at every boot, so copy files in AFTER the VM is up;
# build in /usr/obj/build because /usr is 86% full and /usr/src is 2G):
#   scp -P 2222 -i ~/taimen-c3/vm/id_vm_ed25519 ~/taimen-c3/vm/sys.tar.gz \
#       taimen@localhost:/tmp/
#   scp -P 2222 -i ~/taimen-c3/vm/id_vm_ed25519 \
#       kernel/qcuartdm.c kernel/TAIMEN patches/0001-qcuartdm-driver.patch \
#       taimen@localhost:/tmp/taimen/    (mkdir /tmp/taimen over ssh first)
#   build-openbsd-vm.sh --root-console \
#     'mkdir -p /usr/obj/build && cd /usr/obj/build && tar -xzf /tmp/sys.tar.gz' \
#     'cd /usr/obj/build/sys/arch/arm64/conf && config RAMDISK' \
#     'cd ../compile/RAMDISK && make -j4 obj && make -j4'   # stock proof
#   build-openbsd-vm.sh --root-console \
#     'cd /usr/obj/build && patch -p1 < /tmp/taimen/0001-qcuartdm-driver.patch' \
#     'cp /tmp/taimen/qcuartdm.c sys/dev/fdt/qcuartdm_fdt.c' \
#     'cp /tmp/taimen/TAIMEN sys/arch/arm64/conf/TAIMEN' \
#     'cd sys/arch/arm64/conf && config TAIMEN' \
#     'cd ../compile/TAIMEN && make -j4 obj && make -j4'
# (Long builds: launch detached in the root shell with output to a log
#  file and poll the log over ssh, e.g.
#  'nohup ksh /tmp/build.sh >/tmp/build.log 2>&1 </dev/null &'.)
# Power off cleanly from the root console with: halt -p
# (plain `poweroff` is not on the default root PATH in the guest).
#
# Notes / gotchas (all verified on mireo, QEMU 11.1.2, TCG):
# - Boot uses `-bios edk2-aarch64-code.fd` (found next to the qemu binary
#   in the Nix store). NixOS ships no aarch64 vars template, and none is
#   needed: EDK2 falls back to \EFI\BOOT\BOOTAA64.EFI on the ESP each boot.
# - Drive order (virtio-blk-pci #1/#2) makes OpenBSD see sd0=install
#   media, sd1=root disk. The autoinstall template encodes sd1.
# - Autoinstall fetches its response file over HTTP from the DHCP
#   "Response file location?" prompt (QEMU slirp provides no
#   next-server/filename, so the installer asks). The guest reaches the
#   host HTTP server as 10.0.2.2. No sudo/loop-mount is required, which
#   matters because mireo has no passwordless sudo.
# - After a successful install the installer execs reboot; the serial
#   driver kills QEMU at the second UEFI banner so it cannot loop back
#   into the install image (whose ESP would otherwise win EDK2 fallback).
set -euo pipefail

SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
VM_DIR=${VM_DIR:-"$HOME/taimen-c3/vm"}
MEM_MB=${MEM_MB:-4096}
SMP=${SMP:-4}
SSH_PORT=${SSH_PORT:-2222}
HTTP_PORT=${HTTP_PORT:-18080}
DISK_G=${DISK_G:-16}
VM_HOSTNAME=${VM_HOSTNAME:-taimen-vm}
VM_USER=${VM_USER:-taimen}
VM_TIMEZONE=${VM_TIMEZONE:-Europe/Berlin}
VM_PASSWORD=${VM_PASSWORD:-taimen-vm}
VM_ROOT_PASSWORD=${VM_ROOT_PASSWORD:-$VM_PASSWORD}
VM_ROOT_DISK=${VM_ROOT_DISK:-sd1}
INSTALL_TIMEOUT_SEC=${INSTALL_TIMEOUT_SEC:-3600}
SSH_WAIT_SEC=${SSH_WAIT_SEC:-900}
REINSTALL=${OPENBSD_VM_REINSTALL:-0}
KEEP_RUNNING=${OPENBSD_VM_KEEP_RUNNING:-0}
SKIP_BOOT_CHECK=${OPENBSD_VM_SKIP_BOOT_CHECK:-0}
CPU=${OPENBSD_VM_CPU:-cortex-a57}
CDN_ARM64="https://cdn.openbsd.org/pub/OpenBSD/8.0/arm64"
CDN_SYS="https://cdn.openbsd.org/pub/OpenBSD/8.0/sys.tar.gz"
SYS_SHA256="964b1aed7839b86f4e010a0fdd03dcd409e6f569e69fe85f95e5fceb740c2aaf"

BOOT_ONLY=0
ROOT_CONSOLE=0
ROOT_CONSOLE_CMDS=()
if [ "${1:-}" = "--root-console" ]; then
	ROOT_CONSOLE=1
	shift
	ROOT_CONSOLE_CMDS=("$@")
	set --
fi
for arg in "$@"; do
	case $arg in
		--boot-only) BOOT_ONLY=1 ;;
		--reinstall) REINSTALL=1 ;;
		--skip-boot-check) SKIP_BOOT_CHECK=1 ;;
		-h|--help) sed -n '2,60p' "$0"; exit 0 ;;
		*) echo "build-openbsd-vm: unknown argument: $arg" >&2; exit 2 ;;
	esac
done

T0=$SECONDS
log() { printf '[%s +%4ds] %s\n' "$(date +%T)" "$((SECONDS - T0))" "$*" >&2; }
die() { log "ERROR: $*"; exit 1; }

mkdir -p "$VM_DIR/http" || die "cannot create $VM_DIR"
cd "$VM_DIR"

# ---------------------------------------------------------------- tools
for tool in qemu-system-aarch64 qemu-img curl sha256sum ssh ssh-keygen; do
	command -v "$tool" >/dev/null 2>&1 || die "required tool not found: $tool"
done

# Python: mireo's PATH has none; use a Nix-store python3 if present,
# otherwise `nix shell` (all three verified present/working on mireo).
resolve_python() {
	if command -v python3 >/dev/null 2>&1; then
		PYBIN=$(command -v python3); RUNPY=("$PYBIN"); return 0
	fi
	local p
	for p in $(ls -d /nix/store/*-python3-*/bin/python3 2>/dev/null | sort | tail -n 1); do
		if [ -x "$p" ]; then PYBIN=$p; RUNPY=("$PYBIN"); return 0; fi
	done
	if command -v nix >/dev/null 2>&1; then
		PYBIN="nix-shell"; RUNPY=(nix shell nixpkgs#python3 --command python3); return 0;
	fi
	return 1
}
resolve_python || die "no python3 found (install python3 or nix)"
python_cmd() { "${RUNPY[@]}" "$@"; }

resolve_efi() {
	if [ -n "${OPENBSD_VM_EFI_CODE:-}" ]; then EFI_CODE=$OPENBSD_VM_EFI_CODE; return 0; fi
	local qbin qdir f
	qbin=$(readlink -f "$(command -v qemu-system-aarch64)")
	qdir="$(dirname "$(dirname "$qbin")")/share/qemu"
	for f in "$qdir/edk2-aarch64-code.fd" "$qdir/QEMU_EFI.fd" \
		/usr/share/qemu-efi-aarch64/QEMU_EFI.fd \
		/usr/share/AAVMF/AAVMF_CODE.fd \
		/usr/share/qemu/edk2-aarch64-code.fd; do
		[ -f "$f" ] && EFI_CODE=$f && return 0
	done
	return 1
}
resolve_efi || die "no aarch64 EDK2 firmware found (set OPENBSD_VM_EFI_CODE)"

TEMPLATE=""
for f in "$SCRIPT_DIR/autoinstall.conf" "$VM_DIR/autoinstall.conf"; do
	[ -f "$f" ] && TEMPLATE=$f && break
done
[ -n "$TEMPLATE" ] || die "autoinstall.conf template not found (looked in $SCRIPT_DIR and $VM_DIR); rsync tools/vm/ to mireo first"

log "VM_DIR=$VM_DIR EFI=$EFI_CODE template=$TEMPLATE python=${PYBIN:-nix-shell} mem=${MEM_MB}M smp=$SMP ssh_port=$SSH_PORT"

# ------------------------------------------------------------ downloads
sha256_of() { sha256sum "$1" 2>/dev/null | awk '{print $1}'; }

expected_arm64() { # $1=filename -> expected sha from CDN SHA256, or empty
	[ -f SHA256 ] || return 0
	awk -v f="$1" '$2==f {print $1}' SHA256 | head -n 1
}

download() { # $1=url $2=dest $3=expected-sha256-or-empty
	local url=$1 dest=$2 want=${3:-}
	if [ -s "$dest" ]; then
		if [ -z "$want" ] || [ "$(sha256_of "$dest")" = "$want" ]; then
			log "have $dest (verified, skipping)"; return 0
		fi
		log "have $dest but sha256 mismatch; re-downloading"
	fi
	log "downloading $url"
	curl -fL --retry 3 -o "$dest.tmp" "$url" || die "download failed: $url"
	if [ -n "$want" ]; then
		[ "$(sha256_of "$dest.tmp")" = "$want" ] || die "sha256 mismatch after download: $dest"
	fi
	mv "$dest.tmp" "$dest"
	log "downloaded $dest sha256 OK"
}

fetch_artifacts() {
	log "=== phase 1: downloads (CDN OpenBSD 8.0 arm64) ==="
	if [ ! -s SHA256 ]; then
		curl -fsSL -o SHA256 "$CDN_ARM64/SHA256" || die "cannot fetch SHA256"
	fi
	download "$CDN_ARM64/install80.img" install80.img "$(expected_arm64 install80.img)"
	download "$CDN_ARM64/base80.tgz" base80.tgz "$(expected_arm64 base80.tgz)"
	download "$CDN_ARM64/comp80.tgz" comp80.tgz "$(expected_arm64 comp80.tgz)"
	download "$CDN_SYS" sys.tar.gz "$SYS_SHA256"
}

# ------------------------------------------------------- disk + config
make_root_disk() {
	if [ "$REINSTALL" = 1 ] && [ -f root.qcow2 ]; then
		local bak="root.qcow2.bak.$(date +%Y%m%d%H%M%S)"
		log "REINSTALL: moving root.qcow2 -> $bak"
		mv root.qcow2 "$bak"
		rm -f .install-done .installed
	fi
	if [ ! -f root.qcow2 ]; then
		qemu-img create -f qcow2 root.qcow2 "${DISK_G}G" >/dev/null ||
			die "qemu-img create failed"
		log "created root.qcow2 (${DISK_G}G)"
	else
		log "root.qcow2 exists (keeping)"
	fi
}

make_ssh_key() {
	if [ ! -f id_vm_ed25519 ]; then
		ssh-keygen -q -t ed25519 -N '' -C "taimen-vm@$VM_HOSTNAME" -f id_vm_ed25519 ||
			die "ssh-keygen failed"
		log "generated id_vm_ed25519"
	fi
}

gen_install_conf() {
	# Substitute %%TOKEN%% placeholders; empty pubkey -> "none".
	local user_key root_key
	user_key=$(cat id_vm_ed25519.pub)
	root_key="none"
	python_cmd - "$TEMPLATE" http/install.conf <<PYEOF
import os, sys
src, dst = sys.argv[1], sys.argv[2]
subs = {
    "%%HOSTNAME%%": os.environ.get("VM_HOSTNAME", "$VM_HOSTNAME"),
    "%%USER%%": os.environ.get("VM_USER", "$VM_USER"),
    "%%PASSWORD%%": os.environ.get("VM_PASSWORD", "$VM_PASSWORD"),
    "%%ROOT_PASSWORD%%": os.environ.get("VM_ROOT_PASSWORD", "$VM_ROOT_PASSWORD"),
    "%%ROOT_DISK%%": os.environ.get("VM_ROOT_DISK", "$VM_ROOT_DISK"),
    "%%TIMEZONE%%": os.environ.get("VM_TIMEZONE", "$VM_TIMEZONE"),
    "%%USER_SSH_PUBKEY%%": """$user_key""",
    "%%ROOT_SSH_PUBKEY%%": """$root_key""",
}
text = open(src).read()
for k, v in subs.items():
    text = text.replace(k, v)
missing = [t for t in ("%%HOSTNAME%%","%%USER%%","%%PASSWORD%%","%%ROOT_PASSWORD%%","%%ROOT_DISK%%","%%TIMEZONE%%","%%USER_SSH_PUBKEY%%","%%ROOT_SSH_PUBKEY%%") if t in text]
if missing:
    sys.exit(f"unsubstituted placeholders: {missing}")
open(dst, "w").write(text)
PYEOF
	# Export for the heredoc python (values already baked above via
	# defaults; the env lookups only matter for direct env overrides).
	log "generated http/install.conf from $TEMPLATE"
}

# ------------------------------------------------------------- qemu run
qemu_common_args() {
	# $1 = with_install_disk(0/1)
	QEMU_ARGS=(
		-machine virt,acpi=off
		-cpu "$CPU"
		-accel tcg,thread=multi
		-m "${MEM_MB}M"
		-smp "$SMP"
		-nographic -monitor none -display none
		-bios "$EFI_CODE"
		-netdev "user,id=net0,hostfwd=tcp::${SSH_PORT}-:22"
		-device virtio-net-pci,netdev=net0
		-device virtio-blk-pci,drive=root
		-drive "id=root,if=none,format=qcow2,file=$VM_DIR/root.qcow2"
	)
	if [ "$1" = 1 ]; then
		# install disk FIRST so it is sd0, root disk sd1 (template assumes this)
		QEMU_ARGS=(
			-machine virt,acpi=off
			-cpu "$CPU"
			-accel tcg,thread=multi
			-m "${MEM_MB}M"
			-smp "$SMP"
			-nographic -monitor none -display none
			-bios "$EFI_CODE"
			-netdev "user,id=net0,hostfwd=tcp::${SSH_PORT}-:22"
			-device virtio-net-pci,netdev=net0
			-device virtio-blk-pci,drive=inst
			-drive "id=inst,if=none,format=raw,file=$VM_DIR/install80.img"
			-device virtio-blk-pci,drive=root
			-drive "id=root,if=none,format=qcow2,file=$VM_DIR/root.qcow2"
		)
	fi
}

stop_pid() { # $1=pidfile-or-pid
	local pid=$1
	[ -n "$pid" ] || return 0
	kill -TERM "$pid" 2>/dev/null || true
	for _ in 1 2 3 4 5 6 7 8 9 10; do
		kill -0 "$pid" 2>/dev/null || return 0
		sleep 1
	done
	kill -KILL "$pid" 2>/dev/null || true
}

write_serial_driver() {
	cat > serial_driver.py <<'PYEOF'
import os, re, select, signal, socket, sys, time

# NOTE: the driver MUST continuously recv() from the serial socket.
# A send-only client lets QEMU's socket send queue fill (~208K), at which
# point QEMU blocks writing serial output and the guest stalls mid-boot
# (observed on mireo run1: ss showed 213504 bytes queued, guest frozen
# in efiboot). The QEMU logfile is only a record; matching is done on
# socket-received data (also mirrored to stdout -> install-driver.log).
log_path, sock_path, pid_path, url = sys.argv[1:5]
timeout = int(sys.argv[5]) if len(sys.argv) > 5 else 3600
pid = int(open(pid_path).read().strip())

# (regex, answer, label) -- each fires at most once, in order.
rules = [
    (re.compile(r"\(I\)nstall, \(U\)pgrade, \(A\)utoinstall or \(S\)hell\?"),
     "A\n", "choose (A)utoinstall"),
    (re.compile(r"Response file location\?"),
     url + "\n", "answer response-file URL"),
    (re.compile(r"Which network interface should be used for the initial DHCP request"),
     "\n", "accept default dhcp interface"),
    (re.compile(r"\(I\)nstall or \(U\)pgrade\?"),
     "I\n", "choose (I)nstall"),
]
for i, (pat, ans, label) in enumerate(rules):
    rules[i] = [pat, ans, label, False]

def kill_qemu():
    for sig in (signal.SIGTERM, signal.SIGKILL):
        try: os.kill(pid, sig)
        except ProcessLookupError: return
        time.sleep(2)

# Connect to the serial socket (retry while QEMU starts).
deadline = time.time() + 120
sock = None
while time.time() < deadline:
    try:
        sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        sock.connect(sock_path)
        break
    except OSError:
        sock = None
        time.sleep(1)
if sock is None:
    print("serial_driver: cannot connect to", sock_path, flush=True)
    sys.exit(2)

sock.setblocking(False)
start = time.time()
buf = ""
while time.time() - start < timeout:
    try:
        r, _, _ = select.select([sock], [], [], 1)
    except (OSError, ValueError):
        r = []
    data = ""
    if r:
        try:
            raw = sock.recv(65536)
        except BlockingIOError:
            raw = b""
        except OSError:
            raw = b""
        if raw:
            data = raw.decode("utf-8", "replace")
            buf += data
            sys.stdout.write(data)
            sys.stdout.flush()
    if data:
        # One-shot rules on the raw (control-char-laden) serial stream.
        for rule in rules:
            if not rule[3] and rule[0].search(buf):
                rule[3] = True
                print(f"\nserial_driver: {rule[2]} -> {rule[1]!r}", flush=True)
                sock.sendall(rule[1].encode())
                time.sleep(0.5)
        # Success: installer exec-reboots -> second UEFI banner.
        if buf.count("UEFI firmware") >= 2:
            print("\nserial_driver: reboot detected (2nd UEFI banner); stopping QEMU", flush=True)
            kill_qemu()
            sys.exit(0)
        if "Question has no answer in response file" in buf:
            print("\nserial_driver: FAILURE: autoinstall answer missing (see install-serial.log)", flush=True)
            kill_qemu()
            sys.exit(3)
        if "Exit to (S)hell, (H)alt or (R)eboot?" in buf:
            print("\nserial_driver: FAILURE: installer exited to shell/halt prompt", flush=True)
            kill_qemu()
            sys.exit(4)
    try:
        os.kill(pid, 0)
    except ProcessLookupError:
        print("\nserial_driver: QEMU exited on its own", flush=True)
        sys.exit(5)

print(f"serial_driver: TIMEOUT after {timeout}s (see install-serial.log)", flush=True)
kill_qemu()
sys.exit(6)
PYEOF
}

start_http_server() {
	log "starting HTTP server on :$HTTP_PORT serving $VM_DIR/http (guest: 10.0.2.2:$HTTP_PORT)"
	( cd "$VM_DIR/http" && exec setsid "${RUNPY[@]}" -m http.server "$HTTP_PORT" --bind 0.0.0.0 \
		> "$VM_DIR/http-server.log" 2>&1 ) &
	HTTP_PID=$!
	echo "$HTTP_PID" > http-server.pid
	for _ in $(seq 1 30); do
		if curl -fsS "http://127.0.0.1:$HTTP_PORT/install.conf" >/dev/null 2>&1; then
			log "HTTP server up (install.conf reachable)"
			return 0
		fi
		sleep 1
	done
	die "HTTP server did not come up; see http-server.log"
}

run_install() {
	log "=== phase 2: unattended install (autoinstall via HTTP) ==="
	[ -f install80.img ] || die "install80.img missing (run downloads first)"
	rm -f install-serial.log serial.sock
	qemu_common_args 1
	qemu-system-aarch64 "${QEMU_ARGS[@]}" \
		-chardev "socket,id=ser0,path=$VM_DIR/serial.sock,server=on,wait=off,logfile=$VM_DIR/install-serial.log" \
		-serial chardev:ser0 \
		> qemu-install.out 2> qemu-install.err &
	QPID=$!
	echo "$QPID" > qemu.pid
	log "QEMU install boot pid=$QPID (timeout ${INSTALL_TIMEOUT_SEC}s); serial log: install-serial.log"
	write_serial_driver
	start_http_server
	set +e
	python_cmd serial_driver.py install-serial.log serial.sock qemu.pid \
		"http://10.0.2.2:$HTTP_PORT/install.conf" "$INSTALL_TIMEOUT_SEC" \
		2>&1 | tee install-driver.log
	rc=${PIPESTATUS[0]}
	set -e
	stop_pid "$HTTP_PID"
	case $rc in
		0) log "install driver reports success (reboot detected)"; : > .install-done ;;
		*) die "install failed (driver rc=$rc); logs: install-serial.log install-driver.log qemu-install.err" ;;
	esac
	# Make sure QEMU is really gone before the boot check reuses the disk.
	stop_pid "$QPID"
	log "=== phase 2 done in $((SECONDS - T0))s (cumulative) ==="
}

# ------------------------------------------------------------ boot check
ssh_opts() {
	SSH_OPTS=(-i "$VM_DIR/id_vm_ed25519" -p "$SSH_PORT"
		-o IdentitiesOnly=yes -o StrictHostKeyChecking=no
		-o UserKnownHostsFile=/dev/null -o LogLevel=ERROR
		-o ConnectTimeout=10 -o BatchMode=yes)
}

boot_check() {
	[ -f .install-done ] || [ -f .installed ] ||
		die "$VM_DIR has no installed system (.install-done missing); run without --boot-only first"
	log "=== phase 3: boot installed system + ssh check (port $SSH_PORT) ==="
	ssh_opts
	rm -f boot-serial.log
	qemu_common_args 0
	rm -f serial.sock
	qemu-system-aarch64 "${QEMU_ARGS[@]}" \
		-chardev "socket,id=ser0,path=$VM_DIR/serial.sock,server=on,wait=off,logfile=$VM_DIR/boot-serial.log" \
		-serial chardev:ser0 \
		> qemu-boot.out 2> qemu-boot.err &
	QPID=$!
	echo "$QPID" > qemu.pid
	log "QEMU boot pid=$QPID; waiting up to ${SSH_WAIT_SEC}s for sshd"
	local deadline=$((SECONDS + SSH_WAIT_SEC)) ok=0
	while [ "$SECONDS" -lt "$deadline" ]; do
		kill -0 "$QPID" 2>/dev/null || die "QEMU exited during boot; see boot-serial.log qemu-boot.err"
		if ssh "${SSH_OPTS[@]}" "$VM_USER@localhost" true 2>/dev/null; then ok=1; break; fi
		sleep 5
	done
	[ "$ok" = 1 ] || die "sshd never answered on :$SSH_PORT within ${SSH_WAIT_SEC}s; see boot-serial.log"
	ssh "${SSH_OPTS[@]}" "$VM_USER@localhost" \
		'echo "--- uname ---"; uname -a; echo "--- id ---"; id;
		 echo "--- kern.version ---"; sysctl -n kern.version;
		 echo "--- df ---"; df -h / /usr 2>/dev/null;
		 echo "--- dmesg vio/sd ---"; dmesg | grep -E "^(sd|vio|pluart)" | head -n 20' \
		| tee ssh-check.log
	: > .installed
	log "ssh check PASS (saved to ssh-check.log)"
	if [ "$KEEP_RUNNING" = 1 ] || [ "${OPENBSD_VM_KEEP_RUNNING:-0}" = 1 ]; then
		log "OPENBSD_VM_KEEP_RUNNING=1: QEMU left running (pid $QPID)."
		log "  ssh -i $VM_DIR/id_vm_ed25519 -p $SSH_PORT $VM_USER@localhost"
		log "  stop with: kill \$(cat $VM_DIR/qemu.pid)"
		return 0
	fi
	# Polite poweroff only if doas was enabled (see header: fresh
	# installs have no /etc/doas.conf, and OpenBSD doas has no -S).
	# Otherwise QEMU is stopped below (FFS fscks clean on next boot).
	ssh "${SSH_OPTS[@]}" "$VM_USER@localhost" \
		"doas -n poweroff" >/dev/null 2>&1 || true
	for _ in $(seq 1 15); do
		kill -0 "$QPID" 2>/dev/null || break
		sleep 1
	done
	stop_pid "$QPID"
	log "=== phase 3 done; VM powered off ==="
}

# --------------------------------------------------------- root console
write_console_helper() {
	cat > console_root.py <<'PYEOF'
import socket, sys, time, select
sock_path, password = sys.argv[1], sys.argv[2]
cmds = sys.argv[3:]
s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
for _ in range(60):
    try:
        s.connect(sock_path); break
    except OSError:
        time.sleep(1)
s.setblocking(False)
buf = ""
mark = 0
def pump(secs):
    global buf
    end = time.time() + secs
    while time.time() < end:
        r, _, _ = select.select([s], [], [], 0.5)
        if r:
            try: data = s.recv(65536)
            except OSError: data = b""
            if data:
                t = data.decode("utf-8", "replace")
                buf += t
                sys.stdout.write(t); sys.stdout.flush()
def wait_for(pat, secs=30):
    global mark
    end = time.time() + secs
    while time.time() < end:
        pump(1)
        i = buf.find(pat, mark)
        if i >= 0:
            mark = i + len(pat)
            return True
    return False
def wait_for_any(pats, secs=30):
    global mark
    end = time.time() + secs
    while time.time() < end:
        pump(1)
        best = None
        for pat in pats:
            i = buf.find(pat, mark)
            if i >= 0 and (best is None or i < best[0]):
                best = (i, pat)
        if best is not None:
            mark = best[0] + len(best[1])
            return best[1]
    return None
def send(line, wait=2):
    print("\n>>> SEND:", line, flush=True)
    s.sendall((line + "\n").encode())
    pump(wait)

# Already logged in as root? (root prompt reprints after each command;
# a bare newline makes an idle shell/getty reprint its prompt, which
# also handles the reconnect case where the prompt predates connect)
send("", 2)
which = wait_for_any(["login:", "# "], 20)
if which is None:
    print("\n[no login prompt]", flush=True); sys.exit(3)
if which == "# ":
    print("\n[existing root shell]", flush=True)
else:
    send("root", 2)
    if not wait_for("Password:", 20):
        print("\n[no Password prompt]", flush=True); sys.exit(3)
    send(password, 4)
    deadline = time.time() + 30
    ok = False
    while time.time() < deadline:
        pump(1)
        if "Login incorrect" in buf[mark:]:
            print("\n[LOGIN FAILED]", flush=True); sys.exit(4)
        if "# " in buf[mark:]:
            ok = True; break
    print("\n[shell ok]", ok, flush=True)
for c in cmds:
    send(c, 3)
print("\n[done]", flush=True)
PYEOF
}

root_console_main() {
	[ -S "$VM_DIR/serial.sock" ] ||
		die "no serial socket at $VM_DIR/serial.sock -- start the VM first (OPENBSD_VM_KEEP_RUNNING=1 ... --boot-only)"
	[ "${#ROOT_CONSOLE_CMDS[@]}" -gt 0 ] ||
		die "usage: $0 --root-console '<cmd>' [...]"
	write_console_helper
	python_cmd "$VM_DIR/console_root.py" "$VM_DIR/serial.sock" \
		"$VM_ROOT_PASSWORD" "${ROOT_CONSOLE_CMDS[@]}"
}

# ------------------------------------------------------------------ main
if [ "$ROOT_CONSOLE" = 1 ]; then
	root_console_main
	exit $?
fi
fetch_artifacts
make_root_disk
make_ssh_key

if [ "$BOOT_ONLY" = 1 ]; then
	boot_check
elif [ -f .install-done ] || [ -f .installed ]; then
	log "installed system already present (.install-done) -- skipping install"
else
	gen_install_conf
	run_install
fi

if [ "$SKIP_BOOT_CHECK" != 1 ] && [ "$BOOT_ONLY" != 1 ]; then
	boot_check || die "boot check failed (system may still be installed; see boot-serial.log)"
fi

log "SUCCESS in $((SECONDS - T0))s total"
log "VM: user=$VM_USER password=$VM_PASSWORD (root password same by default)"
log "access (while QEMU running): ssh -i $VM_DIR/id_vm_ed25519 -p $SSH_PORT $VM_USER@localhost"
log "logs: $VM_DIR/install-serial.log $VM_DIR/boot-serial.log $VM_DIR/ssh-check.log"
