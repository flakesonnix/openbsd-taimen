#!/usr/bin/env bash
# merge_taimen_dtb.sh -- merge taimen base DTB + DTBO entry12, validate merged.
#
# Extracts (offsets COMPUTED from headers at runtime, not assumed):
#   base.dtb    boot.img v0: page_size=4096, kernel_size=14986756,
#               kernel_off=align_up(1632,page_size)=4096. The kernel section
#               is an LZ4 frame (14594715 bytes) + appended FDT, so the base
#               DTB ends at kernel_off+kernel_size and starts at
#               kernel_off + (kernel_size - FDT totalsize)
#               = 4096+14594715 = 14598811, len=392041 (this factory image).
#               The extractor scans the kernel section for the FDT magic
#               whose totalsize lands exactly on kernel_end.
#   entry12.dtb dtbo.img DT-table header (>8I): entry 12 is at
#               entries_off + 12*entry_size; its dt_offset/dt_size fields give
#               @991586 len=120390 on this factory image. FDT magic and
#               totalsize==dt_size are verified.
# Then: fdtoverlay -i base.dtb -o merged.dtb entry12.dtb
# (fdtoverlay is shipped by nixpkgs#dtc; if fdtoverlay/python3 are not in
# PATH this script re-execs itself once via `nix shell nixpkgs#dtc
# nixpkgs#python3 --command`, unless _MERGE_TAIMEN_DTB_NIX is already set.)
# Finally runs tools/check_taimen_fdt.py on base alone (contrast: uart
# status="disabled" there) and on merged.dtb (expected ALL PASS: DTBO
# fragment@106/frag106 sets uart status="ok").
#
# Limitation: ABL runtime patches are still unknown -- shipped trees carry
# /memory/reg 0x0/0x0 and ABL patches it (and possibly more) at boot, so
# merged.dtb is the static base+DTBO view, not a byte-exact ABL runtime FDT.
#
# Usage: merge_taimen_dtb.sh [boot.img [dtbo.img]]
# Env: BOOT_IMG, DTBO_IMG (default /tmp/opencode/taimen-factory/inner/{boot,dtbo}.img),
#      DTBO_ENTRY (default 12), WORKDIR (default mktemp -d under /tmp;
#      blobs are kept in /tmp only), KEEP_WORK=1 to keep the temp dir.
# Exit: merged check rc (0=PASS, 1=FAIL), 2 on preflight/extract/merge errors.

set -u

die() {
	echo "merge_taimen_dtb: error: $*" >&2
	exit 2
}

usage() {
	echo "usage: $0 [boot.img [dtbo.img]]" >&2
	echo "  env BOOT_IMG DTBO_IMG DTBO_ENTRY WORKDIR KEEP_WORK" >&2
}

[ $# -le 2 ] || { usage; exit 2; }

# Re-exec once inside nix shell if the tools are missing from PATH.
if ! command -v fdtoverlay >/dev/null 2>&1 || ! command -v python3 >/dev/null 2>&1; then
	if [ -z "${_MERGE_TAIMEN_DTB_NIX:-}" ] && command -v nix >/dev/null 2>&1; then
		echo "merge_taimen_dtb: fdtoverlay/python3 not in PATH, re-exec via nix shell nixpkgs#dtc nixpkgs#python3" >&2
		export _MERGE_TAIMEN_DTB_NIX=1
		exec nix shell nixpkgs#dtc nixpkgs#python3 --command "$0" "$@"
	fi
	command -v fdtoverlay >/dev/null 2>&1 || die "fdtoverlay not found in PATH (nix pkgs#dtc provides it; see shell.nix)"
	command -v python3 >/dev/null 2>&1 || die "python3 not found in PATH"
fi

SCRIPT_DIR=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd) || die "cannot resolve script dir"
CHECK="$SCRIPT_DIR/check_taimen_fdt.py"
[ -f "$CHECK" ] || die "checker not found: $CHECK"

BOOT_IMG=${1:-${BOOT_IMG:-/tmp/opencode/taimen-factory/inner/boot.img}}
DTBO_IMG=${2:-${DTBO_IMG:-/tmp/opencode/taimen-factory/inner/dtbo.img}}
ENTRY=${DTBO_ENTRY:-12}
case $ENTRY in
	''|*[!0-9]*) die "DTBO_ENTRY must be a non-negative integer, got '$ENTRY'" ;;
esac
[ -f "$BOOT_IMG" ] || die "boot.img not found: $BOOT_IMG"
[ -f "$DTBO_IMG" ] || die "dtbo.img not found: $DTBO_IMG"

CREATED_WORK=
if [ -n "${WORKDIR:-}" ]; then
	mkdir -p -- "$WORKDIR" || die "cannot create WORKDIR: $WORKDIR"
else
	WORKDIR=$(mktemp -d "${TMPDIR:-/tmp}/merge-taimen-dtb.XXXXXX") || die "mktemp failed"
	CREATED_WORK=1
fi
BASE="$WORKDIR/base.dtb"
OVERLAY="$WORKDIR/entry${ENTRY}.dtb"
MERGED="$WORKDIR/merged.dtb"
cleanup() {
	if [ -n "$CREATED_WORK" ] && [ -z "${KEEP_WORK:-}" ]; then
		rm -rf -- "$WORKDIR"
		echo "workdir removed: $WORKDIR (set KEEP_WORK=1 or WORKDIR=/tmp/... to keep blobs)"
	fi
}
trap cleanup EXIT
echo "workdir: $WORKDIR"
echo "boot.img: $BOOT_IMG"
echo "dtbo.img: $DTBO_IMG (entry $ENTRY)"

# --- extract base.dtb + entry${ENTRY}.dtb (python inline, offsets computed) ---
python3 - "$BOOT_IMG" "$DTBO_IMG" "$ENTRY" "$BASE" "$OVERLAY" <<'PY' || die "extraction failed"
import struct, sys
boot_path, dtbo_path, entry, base_out, overlay_out = sys.argv[1:6]
entry = int(entry)
FDT_MAGIC = 0xD00DFEED

def totalsize(buf, off=0):
    return struct.unpack_from(">I", buf, off + 4)[0]

# boot.img v0: <8s10I header; kernel at first page boundary after the
# 1632-byte v0 header. Kernel = LZ4 frame + appended DTB; the DTB is the
# FDT-magic candidate in the kernel section whose totalsize ends exactly
# at kernel_end (rel offset = kernel_size - totalsize, e.g. 14594715).
with open(boot_path, "rb") as fh:
    head = fh.read(1632)
    if len(head) < 48 or head[:8] != b"ANDROID!":
        raise SystemExit("boot.img: bad ANDROID! magic / truncated header")
    (_, kernel_size, _ka, _rs, _ra, _ss, _sa, _ta, page_size, unused0, _osv) = \
        struct.unpack_from("<8s10I", head, 0)
    if unused0 != 0:
        raise SystemExit(f"boot.img: expected v0 header (unused0=0), got {unused0}")
    if page_size < 1024 or page_size & (page_size - 1):
        raise SystemExit(f"boot.img: implausible page_size {page_size}")
    kernel_off = (1632 + page_size - 1) // page_size * page_size
    fh.seek(0, 2)
    if kernel_off + kernel_size > fh.tell():
        raise SystemExit("boot.img: kernel section exceeds file size")
    fh.seek(kernel_off)
    kernel = fh.read(kernel_size)
base = None
pos = kernel.find(struct.pack(">I", FDT_MAGIC))
while pos >= 0:
    if pos + 8 <= len(kernel):
        tot = totalsize(kernel, pos)
        if tot >= 40 and pos + tot == kernel_size:
            base = (pos, tot)
            break
    pos = kernel.find(struct.pack(">I", FDT_MAGIC), pos + 1)
if base is None:
    raise SystemExit("boot.img: no appended FDT ending exactly at kernel_end found")
rel, tot = base
print(f"base.dtb: kernel_off={kernel_off} kernel_size={kernel_size} "
      f"dtb_off={kernel_off + rel} (=kernel_off+{rel}) len={tot}")
with open(base_out, "wb") as fh:
    fh.write(kernel[rel:rel + tot])

# dtbo.img DT table: >8I header, 32-byte entries (dt_size, dt_offset, id, rev).
with open(dtbo_path, "rb") as fh:
    hdr = fh.read(32)
    if len(hdr) < 32:
        raise SystemExit("dtbo.img: truncated DT-table header")
    magic, _total, _hs, entry_size, count, entries_off, _page, _ver = \
        struct.unpack_from(">8I", hdr, 0)
    if magic != 0xD7B7AB1E:
        raise SystemExit(f"dtbo.img: bad DT-table magic {magic:#x}")
    if entry >= count:
        raise SystemExit(f"dtbo.img: entry {entry} out of range (count={count})")
    if entry_size < 16 or entries_off + (entry + 1) * entry_size > _total:
        raise SystemExit("dtbo.img: entry table exceeds dtbo size")
    fh.seek(entries_off + entry * entry_size)
    ent = fh.read(16)
    dt_size, dt_offset, dt_id, dt_rev = struct.unpack_from(">4I", ent, 0)
    fh.seek(dt_offset)
    blob = fh.read(dt_size)
if len(blob) != dt_size or dt_size < 8 or struct.unpack_from(">I", blob, 0)[0] != FDT_MAGIC:
    raise SystemExit(f"dtbo.img entry{entry}: bad FDT magic at @{dt_offset}")
if totalsize(blob) != dt_size:
    raise SystemExit(f"dtbo.img entry{entry}: totalsize {totalsize(blob)} != dt_size {dt_size}")
print(f"entry{entry}.dtb: dt_offset={dt_offset} len={dt_size} id={dt_id:#x} rev={dt_rev}")
with open(overlay_out, "wb") as fh:
    fh.write(blob)
PY

# --- merge ---
fdtoverlay -i "$BASE" -o "$MERGED" "$OVERLAY" || die "fdtoverlay failed"
[ -s "$MERGED" ] || die "fdtoverlay produced no output: $MERGED"
echo "merged.dtb: $MERGED"

# --- checks: base alone (contrast), then merged (must PASS) ---
echo "== check base.dtb alone (contrast) =="
python3 "$CHECK" "$BASE"
base_rc=$?
echo "== check merged.dtb =="
python3 "$CHECK" "$MERGED"
merged_rc=$?
echo "NOTE: ABL runtime patches still unknown (/memory/reg is 0x0/0x0 in the shipped trees; ABL patches it at runtime)"
echo "base_rc=$base_rc merged_rc=$merged_rc"
exit "$merged_rc"
