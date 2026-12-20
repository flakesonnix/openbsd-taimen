#!/usr/bin/env bash
# verify_patches.sh -- verify patches/000{1..5}*.patch apply in order to a
# pristine OpenBSD 8.0 mini-tree and create driver files byte-identical to
# their kernel/*.c counterparts in this repository.
#
# Mini-tree, extracted from sys.tar.gz into a mktemp dir, git init-ed and
# committed as the pristine baseline:
#   sys/dev/fdt/files.fdt
#   sys/arch/arm64/arm64/machdep.c
#   sys/arch/arm64/conf/GENERIC
#   sys/conf/files
# plus, dynamically, any other pre-existing file the 0001..0005 patches touch
# (parsed from their `diff --git` headers, excluding files the patches
# create). This extension is required in practice: 0004 modifies the
# existing sys/dev/fdt/qcdwusb.c, which is in neither the 4-file list nor the
# repo kernel/ dir, so a strict 4-file tree can never apply 0004. The 4
# files above are always extracted; extras are still pristine tarball files.
# Then each patches/000N*.patch is applied with `git apply -p1` in sequence
# order 0001..0005. Missing patch files are SKIPped with a note (not a
# failure) so the script stays usable while 0005 does not exist yet; a patch
# that fails to apply aborts the sequence (later patches are written against
# earlier ones) and fails.
#
# Driver check: every .c file the patches create (untracked after apply,
# i.e. not modified pre-existing files like qcdwusb.c) must byte-match a
# repo file:
#   sys/dev/fdt/qcuartdm_fdt.c   == kernel/qcuartdm.c    (_fdt suffix stripped)
#   sys/dev/fdt/qc8998gcc.c      == kernel/qc8998gcc.c   (exact basename)
#   sys/dev/fdt/qc8998tlmm.c     == kernel/qc8998tlmm.c  (exact basename)
# Discovery is dynamic (exact basename, then *_fdt.c -> *.c), so future
# 0004/0005 drivers need no script change. No kernel counterpart = FAIL.
#
# Usage: tools/verify_patches.sh [sys.tar.gz]
# Env:   SYS_TAR_GZ (tarball path; overridden by the argument, else defaults
#        to /tmp/opencode_a1/sys.tar.gz, then $repo/sys.tar.gz),
#        KEEP_WORK=1 keeps the mktemp directory for inspection.
# Exit:  0 = PASS (all present patches applied, all drivers byte-identical),
#        1 = FAIL (patch apply failure, driver mismatch/missing counterpart,
#                  or nothing verified), 2 = preflight/setup error.
# Limitation: a patch touching a pre-existing file that is neither in the
# 4-file base list nor parseable from its `diff --git` headers (or absent
# from the tarball) will fail to apply here; the git-apply error is shown.

set -u
shopt -s nullglob

SCRIPT_DIR=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
ROOT=$(cd -- "$SCRIPT_DIR/.." && pwd)
KEEP_WORK=${KEEP_WORK:-0}
WORK=""
PREFLIGHT_ERROR=""
APPLY_FAILED=0
APPLIED_COUNT=0
SKIPPED_COUNT=0
FAILED_COUNT=0
APPLIED_LIST=""
SKIPPED_LIST=""
FAILED_LIST=""
CHECKED_COUNT=0
DRIVER_OK=0
DRIVER_FAIL=0
TAR_PATH="unset"

cleanup() {
	if [[ -n "$WORK" && -d "$WORK" && "$KEEP_WORK" != "1" ]]; then
		rm -rf -- "$WORK"
	fi
}
trap cleanup EXIT

summary() {
	local code="$1" result="$2"
	echo "=== verify_patches summary ==="
	echo "sys.tar.gz: $TAR_PATH"
	if [[ -n "$WORK" ]]; then
		if [[ "$KEEP_WORK" == "1" ]]; then
			echo "workdir: $WORK (kept, KEEP_WORK=1)"
		else
			echo "workdir: $WORK (removed)"
		fi
	fi
	[[ -n "$PREFLIGHT_ERROR" ]] && echo "error: $PREFLIGHT_ERROR"
	echo "patches: applied=$APPLIED_COUNT skipped=$SKIPPED_COUNT failed=$FAILED_COUNT"
	[[ -n "$APPLIED_LIST" ]] && echo "  applied: $APPLIED_LIST"
	[[ -n "$SKIPPED_LIST" ]] && echo "  skipped: $SKIPPED_LIST"
	[[ -n "$FAILED_LIST" ]] && echo "  failed: $FAILED_LIST"
	echo "drivers: checked=$CHECKED_COUNT ok=$DRIVER_OK fail=$DRIVER_FAIL"
	echo "RESULT: $result"
	exit "$code"
}

die_preflight() {
	PREFLIGHT_ERROR="$1"
	echo "verify_patches: error: $1" >&2
	summary 2 FAIL
}

# --- tarball selection -------------------------------------------------------
if [[ $# -gt 1 ]]; then
	die_preflight "usage: verify_patches.sh [sys.tar.gz]"
fi
if [[ $# -eq 1 ]]; then
	TAR_PATH="$1"
elif [[ -n "${SYS_TAR_GZ:-}" ]]; then
	TAR_PATH="$SYS_TAR_GZ"
elif [[ -f /tmp/opencode_a1/sys.tar.gz ]]; then
	TAR_PATH=/tmp/opencode_a1/sys.tar.gz
else
	TAR_PATH="$ROOT/sys.tar.gz"
fi
# Absolutise so later git -C / tar -C cannot reinterpret a relative path.
case "$TAR_PATH" in
	/*) ;;
	*) TAR_PATH="$PWD/$TAR_PATH" ;;
esac

# --- preflight ---------------------------------------------------------------
for cmd in git tar cmp awk; do
	command -v "$cmd" >/dev/null 2>&1 || die_preflight "required command not found: $cmd"
done
[[ -f "$TAR_PATH" ]] || die_preflight "sys.tar.gz not found: $TAR_PATH (pass path as arg or set SYS_TAR_GZ)"
[[ -d "$ROOT/patches" ]] || die_preflight "patches dir not found: $ROOT/patches"
[[ -d "$ROOT/kernel" ]] || die_preflight "kernel dir not found: $ROOT/kernel"

# --- pristine mini-tree -------------------------------------------------------
WORK=$(mktemp -d "${TMPDIR:-/tmp}/verify_patches.XXXXXX") || die_preflight "mktemp -d failed"
echo "workdir: $WORK"
echo "sys.tar.gz: $TAR_PATH"

MINI_FILES=(
	sys/dev/fdt/files.fdt
	sys/arch/arm64/arm64/machdep.c
	sys/arch/arm64/conf/GENERIC
	sys/conf/files
)
echo "extract: ${MINI_FILES[*]}"
tar -xzf "$TAR_PATH" -C "$WORK" "${MINI_FILES[@]}" \
	|| die_preflight "tar extract of mini-tree from $TAR_PATH failed"
for f in "${MINI_FILES[@]}"; do
	[[ -f "$WORK/$f" ]] || die_preflight "extracted file missing: $f (tarball layout changed?)"
done

# Extra pristine files touched (but not created) by present 0001..0005
# patches -- e.g. 0004 modifies existing sys/dev/fdt/qcdwusb.c. Parsed from
# `diff --git a/<path> b/<path>` headers, skipping `new file mode` entries.
SEQ_PATCHES=("$ROOT"/patches/0001*.patch "$ROOT"/patches/0002*.patch \
	"$ROOT"/patches/0003*.patch "$ROOT"/patches/0004*.patch \
	"$ROOT"/patches/0005*.patch "$ROOT"/patches/0006*.patch)
if [[ ${#SEQ_PATCHES[@]} -gt 0 ]]; then
	while IFS= read -r extra; do
		[[ -z "$extra" ]] && continue
		case " ${MINI_FILES[*]} " in *" $extra "*) continue ;; esac
		if tar -xzf "$TAR_PATH" -C "$WORK" "$extra" 2>/dev/null && [[ -f "$WORK/$extra" ]]; then
			echo "extract-extra: $extra (pristine file touched by patch sequence)"
		else
			echo "NOTE: could not extract extra touched file $extra from tarball (patch may fail to apply)"
		fi
	done < <(awk '
		/^diff --git a\// {
			if (path != "" && !isnew) print path
			path = $3; sub(/^a\//, "", path); isnew = 0; next
		}
		/^new file mode / { isnew = 1 }
		END { if (path != "" && !isnew) print path }
	' "${SEQ_PATCHES[@]}" | sort -u)
fi

git -C "$WORK" init -q || die_preflight "git init failed in $WORK"
git -C "$WORK" config user.email "verify_patches@localhost"
git -C "$WORK" config user.name "verify_patches"
git -C "$WORK" add -A || die_preflight "git add of pristine mini-tree failed"
git -C "$WORK" commit -qm "pristine OpenBSD 8.0 mini-tree" \
	|| die_preflight "git commit of pristine mini-tree failed"
echo "pristine: committed $(git -C "$WORK" rev-parse --short HEAD)"

# --- apply patches in order ---------------------------------------------------
for seq in 0001 0002 0003 0004 0005 0006; do
	matches=("$ROOT"/patches/"${seq}"*.patch)
	if [[ ${#matches[@]} -eq 0 ]]; then
		echo "SKIP $seq: no patches/${seq}*.patch (missing)"
		SKIPPED_COUNT=$((SKIPPED_COUNT + 1))
		SKIPPED_LIST="${SKIPPED_LIST} ${seq}(missing)"
		continue
	fi
	for p in "${matches[@]}"; do
		rel="${p#$ROOT/}"
		echo "APPLY $rel"
		if git -C "$WORK" apply -p1 "$p" 2>"$WORK/.git/apply.err"; then
			APPLIED_COUNT=$((APPLIED_COUNT + 1))
			APPLIED_LIST="${APPLIED_LIST} $rel"
		else
			echo "FAIL $rel: git apply -p1 failed:" >&2
			sed 's/^/  /' "$WORK/.git/apply.err" >&2
			FAILED_COUNT=$((FAILED_COUNT + 1))
			FAILED_LIST="${FAILED_LIST} $rel"
			APPLY_FAILED=1
			break 2
		fi
	done
done

# --- driver byte-identity checks ---------------------------------------------
# Only patch-created .c files: untracked in the mini-tree git repo after
# apply. Modified pre-existing .c files (e.g. qcdwusb.c from 0004) are
# tracked, hence excluded -- they have no kernel/*.c counterpart by design.
if [[ $APPLY_FAILED -eq 0 ]]; then
	while IFS= read -r rel; do
		[[ "$rel" == *.c ]] || continue
		f="$WORK/$rel"
		[[ -f "$f" ]] || continue
		base=$(basename -- "$f")
		cand=""
		if [[ -f "$ROOT/kernel/$base" ]]; then
			cand="$ROOT/kernel/$base"
		elif [[ "$base" == *_fdt.c && -f "$ROOT/kernel/${base%_fdt.c}.c" ]]; then
			cand="$ROOT/kernel/${base%_fdt.c}.c"
		fi
		CHECKED_COUNT=$((CHECKED_COUNT + 1))
		if [[ -z "$cand" ]]; then
			echo "FAIL $rel: no kernel/ counterpart (kernel/$base or kernel/${base%_fdt.c}.c)"
			DRIVER_FAIL=$((DRIVER_FAIL + 1))
		elif cmp -s "$f" "$cand"; then
			echo "OK $rel == ${cand#$ROOT/}"
			DRIVER_OK=$((DRIVER_OK + 1))
		else
			echo "FAIL $rel != ${cand#$ROOT/}: $(cmp "$f" "$cand" 2>&1)"
			if command -v sha256sum >/dev/null 2>&1; then
				sha256sum "$f" "$cand" | sed 's/^/  /'
			fi
			DRIVER_FAIL=$((DRIVER_FAIL + 1))
		fi
	done < <(git -C "$WORK" ls-files --others --exclude-standard | sort)
fi

# --- verdict -------------------------------------------------------------------
if [[ $APPLY_FAILED -ne 0 || $DRIVER_FAIL -ne 0 ]]; then
	summary 1 FAIL
elif [[ $CHECKED_COUNT -eq 0 ]]; then
	echo "FAIL: no driver files verified (all patches missing or no .c added)" >&2
	summary 1 FAIL
else
	summary 0 PASS
fi
