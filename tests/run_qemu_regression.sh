#!/usr/bin/env bash
# run_qemu_regression.sh -- integration regression runner (Phase C.5).
#
# Intended host: mireo (system qemu-system-aarch64; python3/dtc/cross-gcc
# are provided per case via `nix shell`). Run from the repo mirror:
#
#   ssh mireo 'cd ~/taimen-c3/repo && bash tests/run_qemu_regression.sh'
#
# Cases (PASS/FAIL/SKIP printed per case; exit nonzero iff any FAIL):
#   1 host python unittests (nix shell nixpkgs#python3)
#   2 shim build TEST_HARNESS=1 (aarch64-none-elf via nix shell, boot/README.md)
#   3 QEMU synthetic physical payload (tests/payload.S @0x50000000)
#     -> expect PAYLOAD-ALIVE
#   4 QEMU VA-tagged payload (linker script sed'ed 0x50000000 ->
#     0xffffff8000200000) -> expect PAYLOAD-ALIVE + PT_LOAD dst line
#     with dst == block_base+0x200000
#   5 QEMU real bsd.rd through the shim (EL1) -> expect
#     "Welcome to the OpenBSD" + "root on rd0a" (harness timeout 240s;
#     SKIP, never downloads, when bsd.rd is absent)
#
# All fixtures are regenerated in a private mktemp dir (payload ELFs,
# tiny synthetic DTB via dtc, QEMU virt DTB via dumpdtb+patch); nothing
# under /tmp from earlier manual runs is relied on. Cases 3-5 reuse
# tools/qemu_harness.sh; case 5 always burns its full harness timeout
# (the guest waits at the installer prompt), so a full run takes ~5 min.
#
# Env:
#   BSDRD                 bsd.rd path for case 5 (default ~/taimen-c3/bsd.rd)
#   RUN_CASES             space-separated subset, e.g. RUN_CASES="1 2 3 4"
#                         (default: all). Cases 3-5 reuse boot/shim.elf,
#                         so run case 2 first on a fresh checkout.
#   BSDRD_TIMEOUT         case 5 harness timeout in seconds (default 240)
#   QEMU_HARNESS_TIMEOUT  cases 3-4 harness timeout in seconds (default 10)

set -u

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
	echo "run_qemu_regression: cannot cd to repo dir $REPO_DIR" >&2
	exit 2
}

WORKDIR=$(mktemp -d "${TMPDIR:-/tmp}/taimen-regression.XXXXXX") || {
	echo "run_qemu_regression: mktemp -d failed" >&2
	exit 2
}
trap 'rm -rf -- "$WORKDIR"' EXIT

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
		echo "run_qemu_regression: dtc not in PATH and nix unavailable" >&2
		return 1
	fi
}

build_payload() { # $1=linker script $2=out ELF (tests/payload.S)
	if command -v aarch64-none-elf-gcc >/dev/null 2>&1; then
		aarch64-none-elf-gcc -nostdlib -static -T "$1" -o "$2" \
			"$REPO_DIR/tests/payload.S"
	elif have_nix; then
		nix shell \
			nixpkgs#pkgsCross.aarch64-embedded.buildPackages.gcc \
			nixpkgs#pkgsCross.aarch64-embedded.buildPackages.binutils \
			--command aarch64-none-elf-gcc -nostdlib -static \
			-T "$1" -o "$2" "$REPO_DIR/tests/payload.S"
	else
		echo "run_qemu_regression: aarch64-none-elf-gcc not in PATH and nix unavailable" >&2
		return 1
	fi
}

# Tiny synthetic DTB for cases 3-4: /chosen linux,initrd-* covers the
# payload at the harness load address 0x48000000 (end page-rounded).
make_synthetic_dtb() { # $1=payload ELF $2=out DTB
	local size end end_hex dts=$WORKDIR/test.dts
	size=$(file_size "$1")
	end=$(( (0x48000000 + size + 0x1000 - 1) & ~(0x1000 - 1) ))
	end_hex=$(printf '0x%x' "$end")
	cat >"$dts" <<EOF
/dts-v1/;
/ {
 #address-cells = <2>; #size-cells = <2>;
 compatible = "google,taimen", "qcom,msm8998";
 model = "QEMU Shim Test";
 memory@40000000 { device_type = "memory"; reg = <0x00000000 0x40000000 0x00000000 0x20000000>; };
 chosen {
  bootargs = "console=ttyMSM0,115200,n8 earlycon=msm_serial_dm,0xc1b0000 androidboot.hardware=taimen androidboot.dtbo_idx=12";
  linux,initrd-start = <0x00000000 0x48000000>;
  linux,initrd-end = <0x00000000 $end_hex>;
  stdout-path = "serial0";
 };
 aliases { serial0 = "/serial@9000000"; };
 serial@9000000 { compatible = "arm,pl011"; reg = <0x00000000 0x09000000 0x00000000 0x00001000>; };
};
EOF
	run_dtc -I dts -O dtb -o "$2" "$dts"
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

require_shim() {
	if [ ! -s "$REPO_DIR/boot/shim.elf" ]; then
		echo "boot/shim.elf missing or empty (run case 2 first)" >&2
		return 1
	fi
}

# --- cases (return 0=PASS, 1=FAIL, 2=SKIP) -----------------------------------
case_1() {
	echo "=== CASE 1/5: host python unit tests ==="
	echo "cmd: (cd $REPO_DIR && nix shell nixpkgs#python3 --command python3 -m unittest discover -s tests)"
	if ! have_nix; then
		echo "nix not found in PATH" >&2
		return 1
	fi
	nix shell nixpkgs#python3 --command python3 -m unittest discover -s tests
}

case_2() {
	echo "=== CASE 2/5: shim build TEST_HARNESS=1 (aarch64-none-elf via nix shell) ==="
	echo "cmd: nix shell nixpkgs#gnumake nixpkgs#pkgsCross.aarch64-embedded.buildPackages.gcc nixpkgs#pkgsCross.aarch64-embedded.buildPackages.binutils nixpkgs#dtc --command sh -c 'make -C boot clean && make -C boot TEST_HARNESS=1 CROSS=aarch64-none-elf-'"
	if ! have_nix; then
		echo "nix not found in PATH" >&2
		return 1
	fi
	local rc=0
	nix shell \
		nixpkgs#gnumake \
		nixpkgs#pkgsCross.aarch64-embedded.buildPackages.gcc \
		nixpkgs#pkgsCross.aarch64-embedded.buildPackages.binutils \
		nixpkgs#dtc \
		--command sh -c 'make -C boot clean && make -C boot TEST_HARNESS=1 CROSS=aarch64-none-elf-' || rc=$?
	if [ "$rc" -ne 0 ]; then
		echo "shim build failed (nix/make rc=$rc)" >&2
		return 1
	fi
	if [ ! -s boot/shim.elf ]; then
		echo "boot/shim.elf missing or empty after build" >&2
		return 1
	fi
	ls -l boot/shim.elf
	return 0
}

case_3() {
	echo "=== CASE 3/5: QEMU synthetic physical payload (tests/payload.S @0x50000000) ==="
	require_shim || return 1
	local payload=$WORKDIR/payload_phys.elf dtb=$WORKDIR/test_phys.dtb
	local log=$WORKDIR/case3.log rc=0
	build_payload "$REPO_DIR/tests/payload.ld" "$payload" || {
		echo "physical payload build failed" >&2
		return 1
	}
	make_synthetic_dtb "$payload" "$dtb" || {
		echo "synthetic DTB build failed" >&2
		return 1
	}
	QEMU_HARNESS_TIMEOUT=${QEMU_HARNESS_TIMEOUT:-10} \
		bash tools/qemu_harness.sh boot/shim.elf "$dtb" "$payload" "$log" \
		>"$log.stdout" || rc=$?
	show_log case3 "$log"
	if [ "$rc" -eq 2 ]; then
		echo "qemu_harness preflight failed (rc=2)" >&2
		return 1
	fi
	if grep -q 'PAYLOAD-ALIVE' "$log" 2>/dev/null; then
		return 0
	fi
	echo "marker PAYLOAD-ALIVE not found in serial log (harness rc=$rc)" >&2
	return 1
}

case_4() {
	echo "=== CASE 4/5: QEMU VA-tagged payload (0xffffff8000200000) ==="
	require_shim || return 1
	local va_ld=$WORKDIR/payload_va.ld payload=$WORKDIR/payload_va.elf
	local dtb=$WORKDIR/test_va.dtb log=$WORKDIR/case4.log rc=0
	local block_hex expected_hex
	sed 's/0x50000000/0xffffff8000200000/g' "$REPO_DIR/tests/payload.ld" >"$va_ld" || {
		echo "VA linker script generation failed" >&2
		return 1
	}
	grep -q '0xffffff8000200000' "$va_ld" || {
		echo "VA linker script sed did not retarget the load address" >&2
		return 1
	}
	build_payload "$va_ld" "$payload" || {
		echo "VA payload build failed" >&2
		return 1
	}
	make_synthetic_dtb "$payload" "$dtb" || {
		echo "synthetic DTB build failed" >&2
		return 1
	}
	QEMU_HARNESS_TIMEOUT=${QEMU_HARNESS_TIMEOUT:-10} \
		bash tools/qemu_harness.sh boot/shim.elf "$dtb" "$payload" "$log" \
		>"$log.stdout" || rc=$?
	show_log case4 "$log"
	if [ "$rc" -eq 2 ]; then
		echo "qemu_harness preflight failed (rc=2)" >&2
		return 1
	fi
	grep -q 'PAYLOAD-ALIVE' "$log" 2>/dev/null || {
		echo "marker PAYLOAD-ALIVE not found in serial log (harness rc=$rc)" >&2
		return 1
	}
	# PT_LOAD dst must be block_base + 0x200000 (p_paddr & 0x7fffffffff).
	block_hex=$(sed -n 's/.*VA-tagged ELF block_base=0x\([0-9a-fA-F][0-9a-fA-F]*\).*/\1/p' "$log" | head -n 1)
	if [ -z "$block_hex" ]; then
		echo "no 'VA-tagged ELF block_base=' line in serial log" >&2
		return 1
	fi
	expected_hex=$(printf '%016x' $((16#$block_hex + 0x200000)))
	if grep -Fq "paddr=0xffffff8000200000 dst=0x$expected_hex" "$log"; then
		echo "VA dst check OK: block_base=0x$block_hex dst=0x$expected_hex (block+0x200000)"
		return 0
	fi
	echo "VA dst check FAILED: expected 'paddr=0xffffff8000200000 dst=0x$expected_hex' (block_base 0x$block_hex + 0x200000)" >&2
	return 1
}

case_5() {
	echo "=== CASE 5/5: QEMU real bsd.rd through shim (EL1) ==="
	local bsrd_path=${BSDRD:-$HOME/taimen-c3/bsd.rd}
	if [ ! -f "$bsrd_path" ]; then
		echo "SKIP-WARNING: bsd.rd not found at $bsrd_path (set BSDRD=<path>); not downloading it here" >&2
		return 2
	fi
	require_shim || return 1
	if ! command -v qemu-system-aarch64 >/dev/null 2>&1; then
		echo "qemu-system-aarch64 not found in PATH" >&2
		return 1
	fi
	local size end end_hex rc=0 ok=1
	local raw_dtb=$WORKDIR/virt_raw.dtb virt_dts=$WORKDIR/virt.dts
	local virt_dtb=$WORKDIR/virt_patched.dtb log=$WORKDIR/case5.log
	size=$(file_size "$bsrd_path")
	end=$(( (0x48000000 + size + 0x1000 - 1) & ~(0x1000 - 1) ))
	end_hex=$(printf '0x%x' "$end")
	echo "BSDRD=$bsrd_path size=$size initrd=[0x48000000,$end_hex)"

	# Regenerate the QEMU virt DTB fixture: dumpdtb, decompile, patch
	# /chosen linux,initrd-* to cover bsd.rd at the harness load
	# address 0x48000000, recompile. (No reliance on /tmp/virt2.dtb.)
	timeout 15 qemu-system-aarch64 \
		-machine "virt,acpi=off,dumpdtb=$raw_dtb" \
		-cpu cortex-a57 -m 512M -display none -monitor none -serial none || {
		echo "qemu dumpdtb failed" >&2
		return 1
	}
	[ -s "$raw_dtb" ] || {
		echo "dumpdtb produced no output ($raw_dtb)" >&2
		return 1
	}
	run_dtc -I dtb -O dts -o "$virt_dts" "$raw_dtb" || {
		echo "dtc decompile of dumped virt DTB failed" >&2
		return 1
	}
	sed -i -E 's/linux,initrd-start[[:space:]]*=[[:space:]]*<[^>]*>;//g; s/linux,initrd-end[[:space:]]*=[[:space:]]*<[^>]*>;//g' "$virt_dts" || {
		echo "strip of existing linux,initrd-* props failed" >&2
		return 1
	}
	sed -i -E "s/(chosen[[:space:]]*\{)/\1 linux,initrd-start = <0x00000000 0x48000000>; linux,initrd-end = <0x00000000 $end_hex>;/" "$virt_dts" || {
		echo "patch of /chosen initrd bounds failed" >&2
		return 1
	}
	grep -q 'linux,initrd-start' "$virt_dts" || {
		echo "no /chosen node in dumped virt DTS; cannot patch initrd bounds" >&2
		return 1
	}
	run_dtc -I dts -O dtb -o "$virt_dtb" "$virt_dts" || {
		echo "dtc recompile of patched virt DTS failed" >&2
		return 1
	}

	QEMU_HARNESS_TIMEOUT=${BSDRD_TIMEOUT:-240} \
		bash tools/qemu_harness.sh boot/shim.elf "$virt_dtb" "$bsrd_path" "$log" \
		>"$log.stdout" || rc=$?
	show_log case5 "$log"
	if [ "$rc" -eq 2 ]; then
		echo "qemu_harness preflight failed (rc=2)" >&2
		return 1
	fi
	grep -q 'Welcome to the OpenBSD' "$log" 2>/dev/null || {
		echo "marker 'Welcome to the OpenBSD' not found in serial log (harness rc=$rc)" >&2
		ok=0
	}
	grep -q 'root on rd0a' "$log" 2>/dev/null || {
		echo "marker 'root on rd0a' not found in serial log (harness rc=$rc)" >&2
		ok=0
	}
	[ "$ok" -eq 1 ]
}

# --- runner ------------------------------------------------------------------
RUN_CASES=${RUN_CASES:-"1 2 3 4 5"}

should_run() { # $1=case number
	case " $RUN_CASES " in
	*" $1 "*) return 0 ;;
	*) return 1 ;;
	esac
}

PASS_COUNT=0
FAIL_COUNT=0
SKIP_COUNT=0
FAILED_CASES=""
declare -a SUMMARY=()

execute_case() { # $1=num $2=label $3=function
	local num=$1 label=$2 fn=$3 start=$SECONDS rc=0 dur
	"$fn" || rc=$?
	dur=$((SECONDS - start))
	case $rc in
	0)
		PASS_COUNT=$((PASS_COUNT + 1))
		echo "CASE $num ($label): PASS (${dur}s)"
		SUMMARY+=("CASE $num $label: PASS")
		;;
	2)
		SKIP_COUNT=$((SKIP_COUNT + 1))
		echo "CASE $num ($label): SKIP (${dur}s)"
		SUMMARY+=("CASE $num $label: SKIP")
		;;
	*)
		FAIL_COUNT=$((FAIL_COUNT + 1))
		FAILED_CASES="$FAILED_CASES $num"
		echo "CASE $num ($label): FAIL (${dur}s)"
		SUMMARY+=("CASE $num $label: FAIL")
		;;
	esac
}

TOTAL_START=$SECONDS
echo "taimen QEMU regression runner (Phase C.5)"
echo "repo: $REPO_DIR"
echo "workdir: $WORKDIR (removed on exit)"
echo "cases: $RUN_CASES"

should_run 1 && execute_case 1 "host-python-unittests" case_1
should_run 2 && execute_case 2 "shim-build-TEST_HARNESS" case_2
should_run 3 && execute_case 3 "qemu-synthetic-physical" case_3
should_run 4 && execute_case 4 "qemu-synthetic-VA-tagged" case_4
should_run 5 && execute_case 5 "qemu-real-bsd.rd" case_5

echo "=== SUMMARY ==="
if [ "${#SUMMARY[@]}" -gt 0 ]; then
	printf '%s\n' "${SUMMARY[@]}"
fi
echo "total: $((SECONDS - TOTAL_START))s pass=$PASS_COUNT fail=$FAIL_COUNT skip=$SKIP_COUNT"
if [ "$FAIL_COUNT" -gt 0 ]; then
	echo "RESULT: FAIL (failed cases:$FAILED_CASES)"
	exit 1
fi
echo "RESULT: PASS"
exit 0
