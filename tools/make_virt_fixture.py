#!/usr/bin/env python3
"""Reproducible QEMU virt DTB fixture generator (stdlib only, needs dtc).

Given a QEMU ``dumpdtb`` blob and a payload size, produce a patched DTB
for the boot-shim QEMU harness (see tools/qemu_harness.sh):

  * decompile the dumpdtb with ``dtc -I dtb -O dts`` (subprocess; a clear
    error, no traceback, if dtc is missing from PATH),
  * in /chosen: strip any pre-existing ``linux,initrd-*`` and ``bootargs``
    properties first, then set
        linux,initrd-start = <0x00000000 0x48000000>;
        linux,initrd-end   = <0x00000000 align_up(0x48000000+size,0x1000)>;
        bootargs = "console=ttyMSM0,115200,n8 androidboot.dtbo_idx=12";
    (the stock taimen bootargs, so the shim's bootargs-overwrite path is
    exercised). If the decompiled tree has no /chosen node, one is created
    as a direct child of the root node.
  * recompile with ``dtc -I dts -O dtb``.

Editing is done on the decompiled DTS text, but scoped to the /chosen
block only: the block is located with a brace-matching scan that skips
string literals and comments, and properties are stripped only at
statement starts inside that block (quoted strings may contain ';').

CLI:
  make_virt_fixture.py --dumpdtb IN.dtb --payload-size N --out OUT.dtb
Required tool ``dtc`` must be on PATH (see shell.nix; or pass --dtc PATH).
Exit 0 on success, 2 on any error (message on stderr, never a traceback).

Example (regenerate the virt fixture from scratch):
  qemu-system-aarch64 -machine virt,acpi=off,dumpdtb=virt_raw.dtb \\
    -cpu cortex-a57 -m 512M -display none -monitor none -serial none
  python3 tools/make_virt_fixture.py --dumpdtb virt_raw.dtb \\
    --payload-size 19851545 --out virt.dtb
  python3 tools/fdt_check.py --human virt.dtb
"""
import argparse
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

INITRD_START = 0x48000000
INITRD_ALIGN = 0x1000
STOCK_BOOTARGS = "console=ttyMSM0,115200,n8 androidboot.dtbo_idx=12"
_NAME_CHARS = frozenset(
    "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_@,.-")


class FixtureError(Exception):
    """Fatal, user-facing error (printed without a traceback)."""


def align_up(value, alignment):
    return ((value + alignment - 1) // alignment) * alignment


def initrd_bounds(payload_size):
    """Return (start, end) for a payload loaded at INITRD_START."""
    if payload_size <= 0:
        raise FixtureError(f"payload size must be positive, got {payload_size}")
    start = INITRD_START
    end = align_up(start + payload_size, INITRD_ALIGN)
    if end > 0xFFFFFFFFFFFFFFFF:
        raise FixtureError(
            f"initrd end {end:#x} overflows 64 bits "
            f"(payload size {payload_size} is too large)")
    return start, end


def _cells(value):
    return f"<{value >> 32:#010x} {value & 0xFFFFFFFF:#010x}>"


def _new_props(payload_size):
    start, end = initrd_bounds(payload_size)
    return [
        f"linux,initrd-start = {_cells(start)};",
        f"linux,initrd-end = {_cells(end)};",
        f'bootargs = "{STOCK_BOOTARGS}";',
    ]


# --- DTS text scanning helpers (skip string literals and comments) -----

def _skip_string(text, i):
    """i at opening quote; return index just past the closing quote."""
    i += 1
    n = len(text)
    while i < n:
        if text[i] == "\\":
            i += 2
            continue
        if text[i] == '"':
            return i + 1
        i += 1
    return n


def _skip_comment(text, i):
    """i at '//' or '/*'; return index just past the comment."""
    if text.startswith("//", i):
        end = text.find("\n", i)
        return len(text) if end < 0 else end
    end = text.find("*/", i + 2)
    return len(text) if end < 0 else end + 2


def _is_comment_start(text, i):
    return text.startswith("//", i) or text.startswith("/*", i)


def _skip_space_and_comments(text, i):
    n = len(text)
    while i < n:
        if text[i].isspace():
            i += 1
        elif _is_comment_start(text, i):
            i = _skip_comment(text, i)
        else:
            break
    return i


def _matching_brace(text, open_idx):
    """Index of the '}' matching the '{' at open_idx."""
    depth, i, n = 0, open_idx, len(text)
    while i < n:
        if _is_comment_start(text, i):
            i = _skip_comment(text, i)
            continue
        c = text[i]
        if c == '"':
            i = _skip_string(text, i)
            continue
        if c == "{":
            depth += 1
        elif c == "}":
            depth -= 1
            if depth == 0:
                return i
        i += 1
    raise FixtureError("unbalanced braces in decompiled DTS")


def _find_chosen(text):
    """Locate a /chosen node block.

    Returns (open_brace_idx, close_brace_idx, depth_before_open) or None.
    Only a ``chosen`` node that is at top level (depth 0, e.g. ``/chosen``)
    or a direct child of the root (depth 1) counts, and only when the next
    significant token after the name is '{' (so e.g. a ``<&chosen>``
    reference or a property value mentioning \"chosen\" is ignored).
    """
    depth, i, n = 0, 0, len(text)
    while i < n:
        if _is_comment_start(text, i):
            i = _skip_comment(text, i)
            continue
        c = text[i]
        if c == '"':
            i = _skip_string(text, i)
            continue
        if c == "{":
            depth += 1
            i += 1
            continue
        if c == "}":
            depth -= 1
            i += 1
            continue
        if c.isalpha() or c == "_":
            j = i
            while j < n and text[j] in _NAME_CHARS:
                j += 1
            word = text[i:j]
            if word.split("@", 1)[0] == "chosen" and depth in (0, 1):
                k = _skip_space_and_comments(text, j)
                if k < n and text[k] == "{":
                    return k, _matching_brace(text, k), depth
            i = j
            continue
        i += 1
    return None


def _root_block(text):
    """(open, close) brace indices of the first (root) node block."""
    i, n = 0, len(text)
    while i < n:
        if _is_comment_start(text, i):
            i = _skip_comment(text, i)
            continue
        c = text[i]
        if c == '"':
            i = _skip_string(text, i)
            continue
        if c == "{":
            return i, _matching_brace(text, i)
        i += 1
    raise FixtureError("no root node ('{') found in decompiled DTS")


def _property_end(text, i):
    """Index just past the ';' ending the property value scanned from i."""
    depth, n = 0, len(text)
    while i < n:
        if _is_comment_start(text, i):
            i = _skip_comment(text, i)
            continue
        c = text[i]
        if c == '"':
            i = _skip_string(text, i)
            continue
        if c == "{":
            depth += 1
        elif c == "}":
            if depth == 0:
                break
            depth -= 1
        elif c == ";" and depth == 0:
            return i + 1
        i += 1
    raise FixtureError("unterminated property in /chosen block of decompiled DTS")


def _strip_props(inner):
    """Remove bootargs / linux,initrd-* properties from a /chosen body.

    Only properties at a statement start at the top level of the block are
    removed; nested node bodies, string literals and comments are copied
    through verbatim.
    """
    out = []
    depth, at_start, i, n = 0, True, 0, len(inner)
    while i < n:
        if _is_comment_start(inner, i):
            j = _skip_comment(inner, i)
            out.append(inner[i:j])
            i = j
            continue
        c = inner[i]
        if c == '"':
            j = _skip_string(inner, i)
            out.append(inner[i:j])
            i = j
            at_start = False
            continue
        if c == "{":
            depth += 1
            out.append(c)
            i += 1
            at_start = True
            continue
        if c == "}":
            depth = max(0, depth - 1)
            out.append(c)
            i += 1
            at_start = True
            continue
        if c == ";":
            out.append(c)
            i += 1
            if depth == 0:
                at_start = True
            continue
        if depth == 0 and at_start and (c.isalpha() or c == "_"):
            j = i
            while j < n and inner[j] in _NAME_CHARS:
                j += 1
            name = inner[i:j]
            if name == "bootargs" or name.startswith("linux,initrd-"):
                k = _skip_space_and_comments(inner, j)
                if k < n and inner[k] in "=;":
                    i = _property_end(inner, k)  # drop the whole property
                    at_start = True
                    continue
            out.append(name)
            i = j
            at_start = False
            continue
        out.append(c)
        i += 1
        if not c.isspace():
            at_start = False
    return "".join(out)


def patch_dts(text, payload_size):
    """Return DTS text with /chosen initrd bounds + stock bootargs set."""
    props = _new_props(payload_size)
    chosen = _find_chosen(text)
    if chosen is None:
        root_open, root_close = _root_block(text)
        del root_open
        node = "\tchosen {\n" + "".join(f"\t\t{p}\n" for p in props) + "\t};\n"
        prefix = "" if root_close > 0 and text[root_close - 1].isspace() else "\n"
        return text[:root_close] + prefix + node + text[root_close:]
    open_idx, close_idx, depth = chosen
    stripped = _strip_props(text[open_idx + 1:close_idx])
    ind = "\t\t" if depth >= 1 else "\t"
    body = "\n".join(ind + p for p in props)
    if not stripped.strip():
        new_inner = "\n" + body + "\n" + ind[:-1]
    elif stripped[0].isspace():
        new_inner = "\n" + body + stripped
    else:
        new_inner = "\n" + body + "\n" + stripped
    return text[:open_idx + 1] + new_inner + text[close_idx:]


# --- dtc subprocess handling -------------------------------------------

def _resolve_dtc(spec):
    if "/" in spec:
        path = Path(spec)
        if path.is_file() and os.access(path, os.X_OK):
            return str(path)
        raise FixtureError(
            f"dtc not found or not executable at {spec!r} "
            "(install device-tree-compiler, e.g. 'nix shell nixpkgs#dtc', "
            "or pass --dtc PATH)")
    found = shutil.which(spec)
    if not found:
        raise FixtureError(
            "dtc not found in PATH (install device-tree-compiler, e.g. "
            "'nix shell nixpkgs#dtc' / see shell.nix, or pass --dtc PATH)")
    return found


def _run_dtc(dtc_path, args, what):
    try:
        proc = subprocess.run([dtc_path, *args],
                              stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                              text=True)
    except FileNotFoundError:
        raise FixtureError(
            f"dtc not found at {dtc_path!r} (install device-tree-compiler, "
            "e.g. 'nix shell nixpkgs#dtc', or pass --dtc PATH)") from None
    except OSError as exc:
        raise FixtureError(f"cannot run dtc ({dtc_path}): {exc}") from None
    if proc.returncode != 0:
        detail = (proc.stderr or proc.stdout or "").strip()
        raise FixtureError(
            f"dtc {what} failed (rc={proc.returncode})"
            + (f": {detail}" if detail else ""))


def _positive_int(text):
    try:
        value = int(text, 0)
    except ValueError:
        raise argparse.ArgumentTypeError(f"invalid integer: {text!r}") from None
    if value <= 0:
        raise argparse.ArgumentTypeError("payload size must be positive")
    return value


def main(argv=None):
    ap = argparse.ArgumentParser(
        description="Patch a QEMU virt dumpdtb into a boot-shim fixture DTB: "
                    "set /chosen linux,initrd-start/end for a payload at "
                    f"{INITRD_START:#x} and bootargs to the stock taimen string.",
        epilog="Example: qemu-system-aarch64 -machine "
               "virt,acpi=off,dumpdtb=virt_raw.dtb -cpu cortex-a57 -m 512M "
               "-display none -monitor none -serial none, then "
               "make_virt_fixture.py --dumpdtb virt_raw.dtb "
               "--payload-size 19851545 --out virt.dtb")
    ap.add_argument("--dumpdtb", required=True, metavar="IN.dtb",
                    help="QEMU virt dumpdtb input blob")
    ap.add_argument("--payload-size", required=True, type=_positive_int,
                    metavar="N", help="payload size in bytes (decimal or 0x...)")
    ap.add_argument("--out", required=True, metavar="OUT.dtb",
                    help="patched DTB output path")
    ap.add_argument("--dtc", default="dtc", metavar="PATH",
                    help="dtc executable (default: 'dtc' from PATH)")
    args = ap.parse_args(argv)
    try:
        dtc_path = _resolve_dtc(args.dtc)
        in_path = Path(args.dumpdtb)
        if not in_path.is_file():
            raise FixtureError(f"dumpdtb input not found: {in_path}")
        if in_path.stat().st_size == 0:
            raise FixtureError(f"dumpdtb input is empty: {in_path}")
        start, end = initrd_bounds(args.payload_size)
        out_path = Path(args.out)
        with tempfile.TemporaryDirectory(prefix="make_virt_fixture.") as tmp:
            tmpdir = Path(tmp)
            dts_path = tmpdir / "decompiled.dts"
            patched_path = tmpdir / "patched.dts"
            _run_dtc(dtc_path,
                     ["-I", "dtb", "-O", "dts", "-o", str(dts_path), str(in_path)],
                     f"decompile of {in_path}")
            # surrogateescape: non-UTF-8 bytes in strings round-trip intact
            text = dts_path.read_bytes().decode("utf-8", "surrogateescape")
            patched = patch_dts(text, args.payload_size)
            patched_path.write_bytes(patched.encode("utf-8", "surrogateescape"))
            if str(out_path.parent):
                out_path.parent.mkdir(parents=True, exist_ok=True)
            _run_dtc(dtc_path,
                     ["-I", "dts", "-O", "dtb", "-o", str(out_path),
                      str(patched_path)],
                     "recompile of patched DTS")
        if not out_path.is_file() or out_path.stat().st_size == 0:
            raise FixtureError(f"dtc produced no output DTB at {out_path}")
    except (FixtureError, OSError) as exc:
        print(f"make_virt_fixture: error: {exc}", file=sys.stderr)
        return 2
    print(f"make_virt_fixture: {args.dumpdtb} + payload-size={args.payload_size} "
          f"-> {args.out} (dtc: {dtc_path})")
    print(f"  linux,initrd-start = {_cells(start)}")
    print(f"  linux,initrd-end = {_cells(end)}")
    print(f'  bootargs = "{STOCK_BOOTARGS}"')
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
