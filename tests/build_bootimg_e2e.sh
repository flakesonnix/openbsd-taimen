#!/usr/bin/env bash
# build_bootimg_e2e.sh -- full boot.img build E2E validation (Phase C.8).
#
# Intended host: mireo (repo mirror ~/taimen-c3/repo; python3/dtc/make/
# aarch64-none-elf-gcc are resolved from PATH, a Nix-store binary, or
# `nix shell` as needed -- mireo's PATH has none of them). Run:
#
#   ssh mireo 'cd ~/taimen-c3/repo && bash tests/build_bootimg_e2e.sh'
#
# Steps:
#   1. make -C boot TEST_HARNESS=0 CROSS=aarch64-none-elf- shim-image.bin
#      (after `make clean`, so stale TEST_HARNESS=1 objects from the QEMU
#      regression cannot leak into the ABL image; rerunnable.)
#   2. Tiny valid DTB generated with dtc, round-trip checked with dtc.
#   3. For each payload present, build with tools/mkbootimg_v0.py:
#        --compress gzip --append-dtb <dtb> --pad-to 41943040
#        --kernel boot/shim-image.bin --ramdisk <payload>
#      Payloads:
#        stock   $BSDRD    (default ~/taimen-c3/bsd.rd, mandatory)
#        taimen  $TAIMENRD (default ~/taimen-c3/bsd.rd.taimen, SKIP if absent)
#      Plus a --compress lz4 variant per payload when an lz4-capable
#      python3 is available. Resolution order (method printed):
#        a) python3 that already imports lz4.frame ("direct")
#        b) PYTHONPATH Nix-store trick: a store python3.14-lz4-*
#           site-packages dir prepended for a matching store python3
#        c) nix shell --impure --expr '(import <nixpkgs> {}).
#           python3.withPackages (ps: [ps.lz4])' (cf. shell.nix)
#      If none works the lz4 variant is SKIP, not FAIL.
#   4. Parse each output with tools/bootimg_info.py (JSON output) and assert:
#        kernel section appended_dtb == true (size == DTB size)
#        ramdisk section size == payload file size
#        header_version == 0, page_size 4096, stock v0 addresses
#          (kernel 0x8000, ramdisk 0x1000000, second 0x0, tags 0x100)
#        total file size <= 41943040 (== PAD_TO: padding is exact)
#
# Sizes + SHA-256 of shim-image.bin, the DTB, each payload and each
# output boot.img are printed. All outputs go to a fresh mktemp dir
# (deleted on exit unless KEEP_WORKDIR=1); re-running is safe.
#
# Env:
#   BSDRD          stock ramdisk payload (default ~/taimen-c3/bsd.rd)
#   TAIMENRD       taimen ramdisk payload (default ~/taimen-c3/bsd.rd.taimen)
#   PAD_TO         pad-to size (default 41943040, the stock partition size)
#   PYTHON3        python3 binary to prefer
#   KEEP_WORKDIR=1 keep the mktemp output dir (path printed)
#
# Exit: 0 iff no FAIL (SKIP allowed), 1 on any validation FAIL,
#       2 on setup/preflight failure.

set -u

# --- locate repo root (script lives in tests/) -------------------------------
SCRIPT_PATH=${BASH_SOURCE[0]:-$0}
SCRIPT_DIR=$(cd -- "$(dirname -- "$SCRIPT_PATH")" 2>/dev/null && pwd) || SCRIPT_DIR=$PWD
REPO_DIR=$(dirname -- "$SCRIPT_DIR")
if [ ! -f "$REPO_DIR/tools/mkbootimg_v0.py" ]; then
	if [ -f "$HOME/taimen-c3/repo/tools/mkbootimg_v0.py" ]; then
		REPO_DIR=$HOME/taimen-c3/repo
	elif [ -f "$PWD/tools/mkbootimg_v0.py" ]; then
		REPO_DIR=$PWD
	fi
fi
cd "$REPO_DIR" || {
	echo "build_bootimg_e2e: cannot cd to repo dir $REPO_DIR" >&2
	exit 2
}
for f in tools/mkbootimg_v0.py tools/bootimg_info.py boot/Makefile; do
	[ -f "$f" ] || {
		echo "build_bootimg_e2e: missing $f under $REPO_DIR" >&2
		exit 2
	}
done

BSDRD=${BSDRD:-$HOME/taimen-c3/bsd.rd}
TAIMENRD=${TAIMENRD:-$HOME/taimen-c3/bsd.rd.taimen}
PAD_TO=${PAD_TO:-41943040}

WORKDIR=$(mktemp -d "${TMPDIR:-/tmp}/taimen-bootimg-e2e.XXXXXX") || {
	echo "build_bootimg_e2e: mktemp -d failed" >&2
	exit 2
}
cleanup() {
	if [ "${KEEP_WORKDIR:-0}" = "1" ]; then
		echo "workdir kept: $WORKDIR"
	else
		rm -rf -- "$WORKDIR"
	fi
}
trap cleanup EXIT

# --- helpers -----------------------------------------------------------------
have_nix() { command -v nix >/dev/null 2>&1; }

file_size() { # $1=path -> size in bytes
	local s
	s=$(wc -c <"$1")
	s=${s//[[:space:]]/}
	printf '%s' "$s"
}

show_hash() { # $1=label $2=path
	if [ -f "$2" ]; then
		echo "$1: size=$(file_size "$2") sha256=$(sha256sum -- "$2" | awk '{print $1}') path=$2"
	else
		echo "$1: MISSING path=$2"
	fi
}

# python3 resolution: $PYTHON3, PATH, Nix-store binary, else nix shell.
PYBIN=""
PY_METHOD=""
resolve_python() {
	if [ -n "${PYTHON3:-}" ] && [ -x "${PYTHON3:-}" ]; then
		PYBIN=$PYTHON3
		PY_METHOD="env PYTHON3"
		return 0
	fi
	if command -v python3 >/dev/null 2>&1; then
		PYBIN=$(command -v python3)
		PY_METHOD="PATH"
		return 0
	fi
	local p
	for p in $(ls -d /nix/store/*-python3-*/bin/python3 2>/dev/null); do
		if [ -x "$p" ] && "$p" -c '' >/dev/null 2>&1; then
			PYBIN=$p
			PY_METHOD="nix-store binary"
			return 0
		fi
	done
	if have_nix; then
		PYBIN=""
		PY_METHOD="nix shell nixpkgs#python3"
		return 0
	fi
	return 1
}

run_python() { # python3 (stdlib-only tools) via the resolved python
	if [ -n "$PYBIN" ]; then
		"$PYBIN" "$@"
	else
		nix shell nixpkgs#python3 --command python3 "$@"
	fi
}

# dtc resolution: PATH, Nix-store binary, else nix shell.
DTCBIN=""
DTC_METHOD=""
resolve_dtc() {
	if command -v dtc >/dev/null 2>&1; then
		DTCBIN=$(command -v dtc)
		DTC_METHOD="PATH"
		return 0
	fi
	local p
	for p in $(ls -d /nix/store/*-dtc-*/bin/dtc 2>/dev/null); do
		if [ -x "$p" ]; then
			DTCBIN=$p
			DTC_METHOD="nix-store binary"
			return 0
		fi
	done
	if have_nix; then
		DTCBIN=""
		DTC_METHOD="nix shell nixpkgs#dtc"
		return 0
	fi
	return 1
}

run_dtc() {
	if [ -n "$DTCBIN" ]; then
		"$DTCBIN" "$@"
	else
		nix shell nixpkgs#dtc --command dtc "$@"
	fi
}

# lz4-capable python resolution (see header). Sets LZ4_METHOD ("" if none),
# LZ4_PYBIN and LZ4_PYTHONPATH for the direct/store-pythonpath methods.
LZ4_METHOD=""
LZ4_PYBIN=""
LZ4_PYTHONPATH=""
resolve_lz4() {
	LZ4_METHOD=""
	LZ4_PYBIN=""
	LZ4_PYTHONPATH=""
	# a) direct: resolved python (or any store python) imports lz4.frame
	if [ -n "$PYBIN" ] && "$PYBIN" -c 'import lz4.frame' >/dev/null 2>&1; then
		LZ4_METHOD="direct ($PYBIN)"
		LZ4_PYBIN=$PYBIN
		return 0
	fi
	# b) PYTHONPATH store trick: store python3.*-lz4-* site-packages +
	#    a store python3 binary of the matching minor version.
	local sp p
	for sp in $(ls -d /nix/store/*python3.*-lz4-*/lib/python*/site-packages \
		/nix/store/*-lz4-*/lib/python*/site-packages 2>/dev/null); do
		[ -d "$sp/lz4" ] || continue
		for p in "$PYBIN" $(ls -d /nix/store/*-python3-*/bin/python3 2>/dev/null); do
			[ -n "$p" ] && [ -x "$p" ] || continue
			if PYTHONPATH="$sp" "$p" -c 'import lz4.frame' >/dev/null 2>&1; then
				LZ4_METHOD="PYTHONPATH store trick (PYTHONPATH=$sp, python=$p)"
				LZ4_PYBIN=$p
				LZ4_PYTHONPATH=$sp
				return 0
			fi
		done
	done
	# c) nix shell with withPackages lz4 (same recipe as shell.nix)
	if have_nix; then
		if nix shell --impure \
			--expr '(import <nixpkgs> {}).python3.withPackages (ps: [ps.lz4])' \
			--command python3 -c 'import lz4.frame' >/dev/null 2>&1; then
			LZ4_METHOD="nix shell --expr python3.withPackages ps.lz4"
			return 0
		fi
	fi
	return 1
}

run_lz4_python() { # python3 guaranteed lz4-capable by resolve_lz4
	case "$LZ4_METHOD" in
	direct*)
		"$LZ4_PYBIN" "$@"
		;;
	PYTHONPATH*)
		PYTHONPATH="$LZ4_PYTHONPATH${PYTHONPATH:+:$PYTHONPATH}" "$LZ4_PYBIN" "$@"
		;;
	nix\ shell*)
		nix shell --impure \
			--expr '(import <nixpkgs> {}).python3.withPackages (ps: [ps.lz4])' \
			--command python3 "$@"
		;;
	*)
		echo "build_bootimg_e2e: no lz4 python available" >&2
		return 1
		;;
	esac
}

# --- shim build --------------------------------------------------------------
build_shim() {
	echo "=== shim build: make -C boot TEST_HARNESS=0 CROSS=aarch64-none-elf- shim-image.bin ==="
	if command -v make >/dev/null 2>&1 \
		&& command -v aarch64-none-elf-gcc >/dev/null 2>&1 \
		&& command -v aarch64-none-elf-objcopy >/dev/null 2>&1; then
		echo "method: PATH tools (make=$(command -v make), aarch64-none-elf-gcc=$(command -v aarch64-none-elf-gcc))"
		make -C boot clean || return 1
		make -C boot TEST_HARNESS=0 CROSS=aarch64-none-elf- shim-image.bin
	elif have_nix; then
		echo "method: nix shell gnumake + pkgsCross.aarch64-embedded gcc/binutils"
		nix shell \
			nixpkgs#gnumake \
			nixpkgs#pkgsCross.aarch64-embedded.buildPackages.gcc \
			nixpkgs#pkgsCross.aarch64-embedded.buildPackages.binutils \
			--command sh -c 'make -C boot clean && make -C boot TEST_HARNESS=0 CROSS=aarch64-none-elf- shim-image.bin'
	else
		echo "build_bootimg_e2e: neither PATH toolchain nor nix available" >&2
		return 1
	fi
}

# --- tiny DTB ----------------------------------------------------------------
DTB=$WORKDIR/tiny.dtb
DTB_SIZE=0
make_tiny_dtb() {
	echo "=== tiny DTB via dtc (method: $DTC_METHOD) ==="
	local dts=$WORKDIR/tiny.dts
	cat >"$dts" <<'EOF'
/dts-v1/;
/ {
	#address-cells = <2>;
	#size-cells = <2>;
	compatible = "google,taimen", "qcom,msm8998";
	model = "taimen bootimg e2e tiny dtb";
	memory@80000000 {
		device_type = "memory";
		reg = <0x00000000 0x80000000 0x00000000 0x20000000>;
	};
	chosen {
		bootargs = "console=ttyMSM0,115200,n8 earlycon=msm_serial_dm,0xc1b0000 androidboot.hardware=taimen androidboot.dtbo_idx=12";
	};
};
EOF
	run_dtc -I dts -O dtb -o "$DTB" "$dts" || return 1
	[ -s "$DTB" ] || return 1
	# round-trip: proves dtc accepts it as a valid FDT
	run_dtc -I dtb -O dts -o "$WORKDIR/tiny.roundtrip.dts" "$DTB" || return 1
	DTB_SIZE=$(file_size "$DTB")
	show_hash "dtb" "$DTB"
}

# --- per-variant build + assertions ------------------------------------------
PASS_COUNT=0
FAIL_COUNT=0
SKIP_COUNT=0

note_pass() { # $1=label
	PASS_COUNT=$((PASS_COUNT + 1))
	echo "VARIANT $1: PASS"
}

note_fail() { # $1=label $2=reason
	FAIL_COUNT=$((FAIL_COUNT + 1))
	echo "VARIANT $1: FAIL ($2)"
}

note_skip() { # $1=label $2=reason
	SKIP_COUNT=$((SKIP_COUNT + 1))
	echo "SKIP $1: $2"
}

# assert_bootimg LABEL IMG PAYLOAD EXPECT_COMPRESSION MODE(gzip|lz4)
# Parses IMG with tools/bootimg_info.py (invoked here) and asserts on its
# JSON output: appended_dtb, ramdisk size, stock v0 header addrs, total size.
assert_bootimg() {
	local label=$1 img=$2 payload=$3 expect_comp=$4 mode=$5
	local safe_label
	safe_label=$(printf '%s' "$label" | tr '/' '_')
	local info_json=$WORKDIR/${safe_label}.json
	local payload_size img_size
	payload_size=$(file_size "$payload")
	img_size=$(file_size "$img")

	echo "--- bootimg_info.py: $img ($mode parse) ---"
	if [ "$mode" = "lz4" ]; then
		# lz4 sniffing inside bootimg_info needs the lz4 module too
		run_lz4_python tools/bootimg_info.py "$img" >"$info_json" || {
			echo "bootimg_info.py failed on $img" >&2
			return 1
		}
	else
		run_python tools/bootimg_info.py "$img" >"$info_json" || {
			echo "bootimg_info.py failed on $img" >&2
			return 1
		}
	fi
	cat "$info_json"

	run_python - "$label" "$img" "$payload_size" "$img_size" \
		"$expect_comp" "$DTB_SIZE" "$PAD_TO" "$info_json" <<'PYEOF'
import json
import sys

(label, img, payload_size, img_size, expect_comp, dtb_size, pad_to, info_path) = sys.argv[1:9]
payload_size = int(payload_size)
img_size = int(img_size)
dtb_size = int(dtb_size)
pad_to = int(pad_to)

text = open(info_path).read()
# bootimg_info CLI prints a "== <path> (<n> bytes)" line before the JSON
info = json.loads(text[text.index("{"):])


def check(cond, msg):
    if not cond:
        print(f"ASSERT FAIL [{label}]: {msg}")
        sys.exit(1)
    print(f"  ok [{label}]: {msg}")


check(info["header_version"] == 0, f"header_version == 0 (got {info['header_version']})")
check(info["header_size"] == 1632, f"header_size == 1632 (got {info['header_size']})")
check(info["page_size"] == 4096, f"page_size == 4096 (got {info['page_size']})")
check(info["kernel_addr"] == "0x8000", f"kernel_addr stock 0x8000 (got {info['kernel_addr']})")
check(info["ramdisk_addr"] == "0x1000000", f"ramdisk_addr stock 0x1000000 (got {info['ramdisk_addr']})")
check(info["second_addr"] == "0x0", f"second_addr stock 0x0 (got {info['second_addr']})")
check(info["tags_addr"] == "0x100", f"tags_addr stock 0x100 (got {info['tags_addr']})")

secs = {s["name"]: s for s in info["sections"]}
kern = secs["kernel"]
ram = secs["ramdisk"]
check(kern.get("compression") == expect_comp,
      f"kernel compression == {expect_comp} (got {kern.get('compression')!r})")
check(kern.get("appended_dtb") is True,
      f"kernel appended_dtb is true (got {kern.get('appended_dtb')!r})")
check(kern.get("appended_dtb_size") == dtb_size,
      f"appended_dtb_size == dtb size {dtb_size} (got {kern.get('appended_dtb_size')})")
check(kern.get("appended_dtb_totalsize") == dtb_size,
      f"appended_dtb_totalsize == dtb size {dtb_size} (got {kern.get('appended_dtb_totalsize')})")
check(ram["size"] == payload_size,
      f"ramdisk size == payload size {payload_size} (got {ram['size']})")
check(secs["second"]["size"] == 0,
      f"second size == 0 (got {secs['second']['size']})")
check(img_size <= pad_to, f"total size {img_size} <= {pad_to}")
check(img_size == pad_to, f"total size == pad-to {pad_to} (got {img_size})")
print(f"ASSERT PASS [{label}]")
PYEOF
}

# build_variant LABEL PAYLOAD_TAG PAYLOAD COMPRESS(gzip|lz4)
build_variant() {
	local label=$1 tag=$2 payload=$3 compress=$4
	local out=$WORKDIR/boot-${tag}-${compress}.img
	local expect_comp="gzip"
	[ "$compress" = "lz4" ] && expect_comp="lz4-frame"

	echo "=== VARIANT $label: compress=$compress payload=$payload ==="
	show_hash "payload[$tag]" "$payload"
	show_hash "kernel" boot/shim-image.bin

	local rc=0
	if [ "$compress" = "lz4" ]; then
		run_lz4_python tools/mkbootimg_v0.py \
			--kernel boot/shim-image.bin \
			--ramdisk "$payload" \
			--out "$out" \
			--compress "$compress" --append-dtb "$DTB" --pad-to "$PAD_TO" || rc=$?
	else
		run_python tools/mkbootimg_v0.py \
			--kernel boot/shim-image.bin \
			--ramdisk "$payload" \
			--out "$out" \
			--compress "$compress" --append-dtb "$DTB" --pad-to "$PAD_TO" || rc=$?
	fi
	if [ "$rc" -ne 0 ]; then
		note_fail "$label" "mkbootimg_v0.py rc=$rc"
		return 0
	fi
	show_hash "bootimg[$label]" "$out"
	if assert_bootimg "$label" "$out" "$payload" "$expect_comp" "$compress"; then
		note_pass "$label"
	else
		note_fail "$label" "bootimg_info assertions failed"
	fi
}

# --- main --------------------------------------------------------------------
echo "build_bootimg_e2e (Phase C.8): full boot.img build E2E validation"
echo "repo: $REPO_DIR"
echo "host: $(hostname 2>/dev/null || echo unknown)"
echo "workdir: $WORKDIR"
echo "PAD_TO: $PAD_TO"

resolve_python || {
	echo "build_bootimg_e2e: no python3 found (install python3 or nix)" >&2
	exit 2
}
echo "python3: method=$PY_METHOD bin=${PYBIN:-'(nix shell)'}"
resolve_dtc || {
	echo "build_bootimg_e2e: no dtc found (install dtc or nix)" >&2
	exit 2
}
echo "dtc: method=$DTC_METHOD bin=${DTCBIN:-'(nix shell)'}"

if resolve_lz4; then
	echo "lz4 python: AVAILABLE via $LZ4_METHOD"
else
	echo "lz4 python: unavailable (tried direct import, PYTHONPATH store trick, nix shell withPackages)"
fi

build_shim || {
	echo "build_bootimg_e2e: shim build failed" >&2
	exit 2
}
[ -s boot/shim-image.bin ] || {
	echo "build_bootimg_e2e: boot/shim-image.bin missing or empty after build" >&2
	exit 2
}
show_hash "kernel" boot/shim-image.bin

make_tiny_dtb || {
	echo "build_bootimg_e2e: tiny DTB generation failed" >&2
	exit 2
}

# stock payload (mandatory), gzip + lz4-if-available
if [ -f "$BSDRD" ]; then
	build_variant "stock/gzip" "stock" "$BSDRD" gzip
	if [ -n "$LZ4_METHOD" ]; then
		build_variant "stock/lz4" "stock" "$BSDRD" lz4
	else
		note_skip "stock/lz4" "lz4 python module unavailable (tried direct import, PYTHONPATH store trick, nix shell withPackages expr)"
	fi
else
	note_fail "stock/gzip" "mandatory stock payload missing: $BSDRD"
	note_skip "stock/lz4" "mandatory stock payload missing: $BSDRD"
fi

# taimen payload (optional)
if [ -f "$TAIMENRD" ]; then
	build_variant "taimen/gzip" "taimen" "$TAIMENRD" gzip
	if [ -n "$LZ4_METHOD" ]; then
		build_variant "taimen/lz4" "taimen" "$TAIMENRD" lz4
	else
		note_skip "taimen/lz4" "lz4 python module unavailable (tried direct import, PYTHONPATH store trick, nix shell withPackages expr)"
	fi
else
	note_skip "taimen/gzip" "taimen payload not present: $TAIMENRD (set TAIMENRD=<path> to enable)"
	note_skip "taimen/lz4" "taimen payload not present: $TAIMENRD (set TAIMENRD=<path> to enable)"
fi

echo "=== SUMMARY ==="
echo "pass=$PASS_COUNT fail=$FAIL_COUNT skip=$SKIP_COUNT"
if [ "$FAIL_COUNT" -gt 0 ]; then
	echo "RESULT: FAIL"
	exit 1
fi
echo "RESULT: PASS"
exit 0
