#!/bin/sh
# install-neofetch.sh -- SSH + neofetch userspace prep INSIDE the OpenBSD VM.
#
# Runs ON the OpenBSD 8.0/arm64 guest (mireo QEMU VM), as root, over the
# serial console. Never run it on the mireo host itself, and never on a
# physical Pixel: the uname/root guards below refuse both. This proves
# the userspace path (sshd + key auth + neofetch) in the VM first; the
# eventual Pixel goal (ssh root@taimen.local) additionally needs the
# device network/console workstreams, which are out of scope here.
#
# What it does (all steps idempotent -- safe to re-run):
#   1. enable sshd (rcctl enable sshd; sshd_flags in
#      /etc/rc.conf.local, /etc/rc.conf fallback without rcctl),
#      generate host keys if missing
#      (ssh-keygen -A), validate with sshd -t, restart/start sshd;
#   2. ensure the VM user exists (VM_USER, default "taimen" from the
#      autoinstall template) and authorise its ssh key: a real key from
#      USER_PUBKEY / USER_PUBKEY_FILE when supplied, an existing key
#      left untouched, otherwise a generated throwaway placeholder
#      keypair (~/.ssh/id_ed25519_placeholder) plus a PLACEHOLDER
#      comment in authorised_keys -- replace/delete that placeholder
#      before any use beyond this throwaway VM;
#   3. install neofetch with pkg_add from the OpenBSD 8.0 arm64
#      packages (its bash dependency is pulled in automatically;
#      neofetch upstream is a bash script, which is why THIS installer
#      is POSIX sh -- bash may not exist yet when it starts). Ports
#      fallback is documented, not executed (long build, see below);
#   4. probe neofetch headless-safe and print the invocation.
#
# Env overrides:
#   VM_USER / INSTALL_USER  user to prepare (default: taimen)
#   USER_PUBKEY             single-line public key to authorise
#   USER_PUBKEY_FILE        file (in guest) holding that public key
#                           (takes precedence over USER_PUBKEY)
#   AUTHORISE_ROOT          1 = also authorise the same key for root
#                           and set PermitRootLogin prohibit-password
#                           (default 0: root ssh stays as installed;
#                           opt in only for the eventual Pixel path)
#   PKG_PATH                package source (default: OpenBSD 8.0
#                           arm64 CDN packages, then /etc/installurl)
#   SSH_FLAGS               sshd_flags value (default: empty)
#
# --- Exact mireo invocation lines for the lead -----------------------
# From the checkout, put tools/vm/ on mireo (once per sync):
#   rsync -a tools/vm/ mireo:~/taimen-c3/vm/
# On mireo, boot the VM and leave QEMU running:
#   ssh mireo
#   OPENBSD_VM_KEEP_RUNNING=1 ~/taimen-c3/vm/build-openbsd-vm.sh --boot-only
# Copy this script (and the VM public key) into the guest; /tmp is
# cleared at every boot, so re-copy after each reboot:
#   scp -P 2222 -i ~/taimen-c3/vm/id_vm_ed25519 \
#       ~/taimen-c3/vm/install-neofetch.sh taimen@localhost:/tmp/
#   scp -P 2222 -i ~/taimen-c3/vm/id_vm_ed25519 \
#       ~/taimen-c3/vm/id_vm_ed25519.pub taimen@localhost:/tmp/vm.pub
# Run it as root via --root-console. pkg_add outlives the helper's
# ~3 s-per-command serial pump, so launch detached and poll the log:
#   ~/taimen-c3/vm/build-openbsd-vm.sh --root-console \
#     'chmod +x /tmp/install-neofetch.sh' \
#     'nohup env USER_PUBKEY_FILE=/tmp/vm.pub sh /tmp/install-neofetch.sh >/tmp/install-neofetch.log 2>&1 </dev/null &'
#   ssh -i ~/taimen-c3/vm/id_vm_ed25519 -p 2222 taimen@localhost \
#     'cat /tmp/install-neofetch.log'
#   ssh -i ~/taimen-c3/vm/id_vm_ed25519 -p 2222 taimen@localhost \
#     'command -v neofetch'
#   ssh -i ~/taimen-c3/vm/id_vm_ed25519 -p 2222 taimen@localhost \
#     'env -u DISPLAY TERM=dumb neofetch --stdout --off --disable gpu wm de resolution theme icons'
# Power off from the root console when done: halt -p
# (Synchronous alternative to the nohup line above, same effect but
# the console helper will not wait for pkg_add to finish:
#   ~/taimen-c3/vm/build-openbsd-vm.sh --root-console \
#     'USER_PUBKEY_FILE=/tmp/vm.pub sh /tmp/install-neofetch.sh')
# ---------------------------------------------------------------------
set -eu
umask 022

OPENBSD_PKG_PATH="https://cdn.openbsd.org/pub/OpenBSD/8.0/packages/arm64/:"
PKG_PATH=${PKG_PATH:-$OPENBSD_PKG_PATH}
export PKG_PATH
INSTALL_USER=${INSTALL_USER:-${VM_USER:-taimen}}
SSH_FLAGS=${SSH_FLAGS:-}
AUTHORISE_ROOT=${AUTHORISE_ROOT:-0}
USER_PUBKEY=${USER_PUBKEY:-}
USER_PUBKEY_FILE=${USER_PUBKEY_FILE:-}
RESOLVED_PUBKEY=""

case "${1:-}" in
	-h|--help)
		sed -n '2,/^set -eu$/p' "$0"
		exit 0
		;;
	"")
		;;
	*)
		echo "usage: $0  (no arguments; configure via environment, see header)" >&2
		exit 2
		;;
esac

# Guest PATH (root console / nohup may start with a minimal PATH);
# set after --help so help also works with a bare host PATH.
PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin
export PATH

log() { printf 'install-neofetch: %s\n' "$*"; }
die() {
	printf 'install-neofetch: ERROR: %s\n' "$*" >&2
	exit 1
}

[ "$(id -u)" = "0" ] ||
	die "must run as root inside the OpenBSD VM (via --root-console)"
[ "$(uname -s)" = "OpenBSD" ] ||
	die "must run inside the OpenBSD guest, not on mireo/Linux (uname=$(uname -s))"

# ------------------------------------------------------------ pubkey
resolve_pubkey() {
	if [ -n "$USER_PUBKEY_FILE" ]; then
		[ -r "$USER_PUBKEY_FILE" ] ||
			die "USER_PUBKEY_FILE not readable in guest: $USER_PUBKEY_FILE"
		RESOLVED_PUBKEY=$(head -n 1 "$USER_PUBKEY_FILE" | tr -d '\r')
	elif [ -n "$USER_PUBKEY" ]; then
		RESOLVED_PUBKEY=$USER_PUBKEY
	fi
	case $RESOLVED_PUBKEY in
		"")
			log "no USER_PUBKEY/USER_PUBKEY_FILE supplied; existing key or generated placeholder will be used"
			;;
		ssh-*|ecdsa-*|sk-*)
			;;
		*)
			die "supplied public key does not look like an OpenSSH public key: $RESOLVED_PUBKEY"
			;;
	esac
}

# ------------------------------------------------------- rc.conf var
# set_rc_var FILE VAR VALUE -- replace-or-append VAR="VALUE" in FILE,
# exactly once, regardless of how often the script runs. Rewriting via
# a temp file + cat avoids BSD-vs-GNU sed -i differences and keeps the
# original inode/permissions.
set_rc_var() {
	_file=$1
	_var=$2
	_val=$3
	mkdir -p "$(dirname "$_file")"
	touch "$_file"
	_tmp=$(mktemp /tmp/install-neofetch-rc.XXXXXX)
	awk -v var="$_var" -v val="$_val" '
		BEGIN { done = 0; prefix = var "=" }
		index($0, prefix) == 1 {
			if (!done) printf "%s\"%s\"\n", prefix, val
			done = 1
			next
		}
		{ print }
		END { if (!done) printf "%s\"%s\"\n", prefix, val }
	' "$_file" > "$_tmp"
	cat "$_tmp" > "$_file"
	rm -f "$_tmp"
}

# ------------------------------------------------------------ sshd
ensure_host_keys() {
	mkdir -p /etc/ssh
	_need=0
	for _type in ecdsa ed25519 rsa; do
		if [ ! -f "/etc/ssh/ssh_host_${_type}_key" ]; then
			_need=1
		fi
	done
	if [ "$_need" = 1 ]; then
		log "generating missing sshd host keys (ssh-keygen -A)"
		ssh-keygen -A || die "ssh-keygen -A failed"
	else
		log "sshd host keys already present (leaving untouched)"
	fi
	for _pub in /etc/ssh/ssh_host_*_key.pub; do
		[ -f "$_pub" ] || continue
		ssh-keygen -lf "$_pub" 2>/dev/null || true
	done
}

ensure_sshd_enabled() {
	# Canonical OpenBSD 8.0 path: rcctl(8) records
	# sshd_flags in /etc/rc.conf.local (rc.conf(8): variables in
	# rc.conf.local override /etc/rc.conf). set_rc_var re-asserts
	# the same sshd_flags line there idempotently.
	if command -v rcctl >/dev/null 2>&1; then
		rcctl enable sshd || die "rcctl enable sshd failed"
		if [ -n "$SSH_FLAGS" ]; then
			# Word splitting is intentional: rcctl set
			# takes the flags as separate arguments.
			# shellcheck disable=SC2086
			rcctl set sshd flags $SSH_FLAGS ||
				die "rcctl set sshd flags failed"
		else
			# No argument resets flags to the default (empty).
			rcctl set sshd flags ||
				die "rcctl set sshd flags failed"
		fi
		set_rc_var /etc/rc.conf.local sshd_flags "$SSH_FLAGS"
	else
		log "rcctl not found; falling back to /etc/rc.conf + /etc/rc.conf.local"
		touch /etc/rc.conf
		set_rc_var /etc/rc.conf sshd_flags "$SSH_FLAGS"
		set_rc_var /etc/rc.conf.local sshd_flags "$SSH_FLAGS"
	fi
	log "sshd enabled: sshd_flags=\"$SSH_FLAGS\" (/etc/rc.conf.local)"

	if [ "$AUTHORISE_ROOT" = 1 ]; then
		if [ -f /etc/ssh/sshd_config ]; then
			log "AUTHORISE_ROOT=1: PermitRootLogin prohibit-password in /etc/ssh/sshd_config"
			_tmp=$(mktemp /tmp/install-neofetch-sshd.XXXXXX)
			awk '
				BEGIN { done = 0 }
				/^[[:space:]]*PermitRootLogin[[:space:]]+/ {
					if (!done) print "PermitRootLogin prohibit-password"
					done = 1
					next
				}
				{ print }
				END { if (!done) print "PermitRootLogin prohibit-password" }
			' /etc/ssh/sshd_config > "$_tmp"
			cat "$_tmp" > /etc/ssh/sshd_config
			rm -f "$_tmp"
		else
			log "WARNING: AUTHORISE_ROOT=1 but /etc/ssh/sshd_config missing; root key authorised, check PermitRootLogin manually" >&2
		fi
	fi
}

restart_sshd() {
	/usr/sbin/sshd -t || die "sshd -t failed; sshd not restarted (check /etc/ssh/sshd_config)"
	if command -v rcctl >/dev/null 2>&1; then
		if rcctl restart sshd; then
			log "sshd restarted via rcctl"
		elif rcctl start sshd; then
			log "sshd started via rcctl"
		else
			die "rcctl restart/start sshd failed"
		fi
	else
		if /etc/rc.d/sshd restart; then
			log "sshd restarted via /etc/rc.d/sshd"
		elif /etc/rc.d/sshd start; then
			log "sshd started via /etc/rc.d/sshd"
		else
			die "/etc/rc.d/sshd restart/start failed"
		fi
	fi
}

# ------------------------------------------------------------ users
user_home() {
	awk -F: -v u="$1" '$1 == u { print $6; exit }' /etc/passwd
}

ensure_user() {
	_user=$1
	if id "$_user" >/dev/null 2>&1; then
		log "user $_user already exists"
		return 0
	fi
	if command -v useradd >/dev/null 2>&1; then
		log "user $_user missing; creating it (useradd -m -G wheel -s /bin/ksh)"
		useradd -m -G wheel -s /bin/ksh "$_user" ||
			die "useradd failed for $_user; create it manually (adduser(8)) and re-run"
	else
		die "user $_user missing and no useradd(8) available; create it manually (adduser(8)) and re-run"
	fi
}

# ensure_authorised_key USER PUBKEY -- PUBKEY may be empty.
ensure_authorised_key() {
	_user=$1
	_pubkey=$2
	_home=$(user_home "$_user")
	if [ -z "$_home" ]; then
		case $_user in
			root) _home=/root ;;
			*) _home=/home/$_user ;;
		esac
	fi
	if [ ! -d "$_home" ]; then
		mkdir -p "$_home"
		if [ "$_user" != root ]; then
			chown "$_user:$(id -gn "$_user")" "$_home"
		fi
	fi
	_sshdir="$_home/.ssh"
	_auth="$_sshdir/authorized_keys"
	mkdir -p "$_sshdir"
	touch "$_auth"
	chmod 700 "$_sshdir"
	chmod 600 "$_auth"

	if [ -n "$_pubkey" ]; then
		if grep -Fxq "$_pubkey" "$_auth"; then
			log "$_user: supplied public key already authorised in $_auth"
		else
			printf '%s\n' "$_pubkey" >> "$_auth"
			log "$_user: authorised supplied public key in $_auth"
		fi
	elif grep -Eq '^(ssh-|ecdsa-|sk-)' "$_auth"; then
		log "$_user: existing key in $_auth left untouched"
	else
		if ! grep -Fq 'PLACEHOLDER (install-neofetch.sh)' "$_auth"; then
			printf '%s\n' '# PLACEHOLDER (install-neofetch.sh): replace with a real public key (e.g. mireo ~/taimen-c3/vm/id_vm_ed25519.pub), or rerun with USER_PUBKEY_FILE=<guest path to .pub>.' >> "$_auth"
		fi
		_key="$_sshdir/id_ed25519_placeholder"
		if [ ! -f "$_key" ]; then
			_hn=$(hostname -s 2>/dev/null || printf %s taimen-vm)
			log "$_user: generating throwaway placeholder keypair $_key (delete/replace before any non-VM use)"
			ssh-keygen -q -t ed25519 -N '' -C "placeholder-$_user@$_hn" -f "$_key" ||
				die "ssh-keygen placeholder failed for $_user"
		fi
		chmod 600 "$_key"
		[ -f "$_key.pub" ] && chmod 644 "$_key.pub"
		_pub=$(cat "$_key.pub")
		if grep -Fxq "$_pub" "$_auth"; then
			log "$_user: placeholder public key already authorised in $_auth"
		else
			printf '%s\n' "$_pub" >> "$_auth"
			log "$_user: authorised placeholder public key in $_auth"
		fi
	fi

	if [ "$_user" != root ]; then
		chown "$_user:$(id -gn "$_user")" "$_sshdir" "$_auth"
		for _f in "$_sshdir"/id_ed25519_placeholder "$_sshdir"/id_ed25519_placeholder.pub; do
			[ -f "$_f" ] && chown "$_user:$(id -gn "$_user")" "$_f"
		done
	fi
	chmod 700 "$_sshdir"
	chmod 600 "$_auth"
}

# --------------------------------------------------------- neofetch
ports_fallback_note() {
	cat >&2 <<EOF
install-neofetch: pkg_add neofetch failed (PKG_PATH=$PKG_PATH).
Fallback (ports build -- manual note only, NOT run by this script,
it is a long build): ensure a ports tree, then
  cd /usr/ports/sysutils/neofetch && make install
That needs the OpenBSD 8.0 ports tree (ports.tar.gz from the CDN,
extracted as root) plus build dependencies (pkg_add bash gmake),
and disk space outside the near-full /usr (build in /usr/obj).
Re-running this script after fixing PKG_PATH/network is safe.
EOF
}

install_neofetch() {
	if command -v neofetch >/dev/null 2>&1 &&
		pkg_info -e neofetch >/dev/null 2>&1; then
		log "neofetch already installed: $(command -v neofetch) (pkg_info confirms)"
		return 0
	fi
	log "installing neofetch: pkg_add -v neofetch (PKG_PATH=$PKG_PATH; bash dependency pulled in automatically)"
	if pkg_add -v neofetch; then
		log "pkg_add neofetch OK"
		return 0
	fi
	ports_fallback_note
	die "neofetch installation failed (see ports fallback note above)"
}

probe_neofetch() {
	log "headless-safe invocation: env -u DISPLAY TERM=dumb neofetch --stdout --off --disable gpu wm de resolution theme icons"
	if env -u DISPLAY TERM=dumb neofetch \
		--stdout --off \
		--disable gpu wm de resolution theme icons; then
		log "headless neofetch probe OK (no X/GPU/display needed)"
	else
		log "WARNING: headless neofetch probe exited non-zero (package installed; check output above)" >&2
	fi
}

# -------------------------------------------------------------- main
log "starting in OpenBSD guest as $(id -un) on $(hostname -s 2>/dev/null || printf %s unknown-host)"
resolve_pubkey
ensure_host_keys
ensure_sshd_enabled
ensure_user "$INSTALL_USER"
ensure_authorised_key "$INSTALL_USER" "$RESOLVED_PUBKEY"
if [ "$AUTHORISE_ROOT" = 1 ]; then
	ensure_authorised_key root "$RESOLVED_PUBKEY"
else
	log "AUTHORISE_ROOT=0: root ssh login left as installed (set AUTHORISE_ROOT=1 for the eventual root@taimen.local path)"
fi
restart_sshd
install_neofetch
probe_neofetch

cat <<EOF
install-neofetch: DONE
  sshd: enabled (sshd_flags="$SSH_FLAGS", host keys present, sshd -t OK, restarted)
  user: $INSTALL_USER (authorised_keys prepared in $(user_home "$INSTALL_USER")/.ssh/)
  neofetch: $(command -v neofetch || printf 'NOT FOUND')
  headless-safe invocation:
    env -u DISPLAY TERM=dumb neofetch --stdout --off --disable gpu wm de resolution theme icons
  test from mireo (VM running):
    ssh -i ~/taimen-c3/vm/id_vm_ed25519 -p 2222 $INSTALL_USER@localhost
  eventual Pixel goal (not reachable from this VM script):
    ssh root@taimen.local
EOF
