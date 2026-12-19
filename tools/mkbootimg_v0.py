#!/usr/bin/env python3
"""Build stock-format Android boot image v0 (host-side only; never flash).

Clones the verified stock taimen (Pixel 2 XL) layout:

* page size 4096, header size 1632 bytes, header version 0
* base-relative load addresses (stored verbatim; ABL adds the DRAM base):
  kernel=0x8000, ramdisk=0x1000000, second=0, tags=0x100
* ``os_version`` field default ``0x1600014a``
* default cmdline is the stock taimen string (see ``DEFAULT_CMDLINE``)

The kernel payload is taken as a single blob: a caller that wants the
stock ``Image.lz4-dtb`` / ``Image.gz-dtb`` pattern concatenates its shim
binary and appended DTB bytes itself before passing the file / bytes here.
This builder performs no compression and has no separate DTB field (v0).

Header ``id`` field (AOSP mkbootimg algorithm): SHA-1 over, for each of
kernel, ramdisk and second (in that order, even when empty)::

    blob || little-endian-uint32(len(blob))

i.e. ``SHA1(kernel||size32||ramdisk||size32||second||size32)``.  The
20-byte digest is padded with zero bytes to the 32-byte (8 x uint32)
``id`` field.  Use ``compute_id=False`` / ``--no-sha1-id`` for an all-zero
``id`` instead.

Stdlib only.  This tool only writes a host file; it never flashes a device.

Usage:
    mkbootimg_v0.py --kernel K --ramdisk R --out O [--page 4096]
                    [--kernel-addr 0x8000] [--ramdisk-addr 0x1000000]
                    [--second-addr 0] [--tags-addr 0x100]
                    [--os-version 0x1600014a] [--cmdline ...]
                    [--second SECOND] [--name NAME]
                    [--pad-to 41943040]
"""

import argparse
import hashlib
import os
import struct
import sys
from pathlib import Path

__all__ = [
    "BOOT_MAGIC",
    "HEADER_SIZE",
    "DEFAULT_PAGE_SIZE",
    "DEFAULT_KERNEL_ADDR",
    "DEFAULT_RAMDISK_ADDR",
    "DEFAULT_SECOND_ADDR",
    "DEFAULT_TAGS_ADDR",
    "DEFAULT_OS_VERSION",
    "DEFAULT_CMDLINE",
    "align_up",
    "compute_boot_id",
    "build_bootimg",
    "main",
]

BOOT_MAGIC = b"ANDROID!"
HEADER_SIZE = 1632

DEFAULT_PAGE_SIZE = 4096
DEFAULT_KERNEL_ADDR = 0x8000
DEFAULT_RAMDISK_ADDR = 0x1000000
DEFAULT_SECOND_ADDR = 0
DEFAULT_TAGS_ADDR = 0x100
DEFAULT_OS_VERSION = 0x1600014A
DEFAULT_CMDLINE = (
    "console=ttyMSM0,115200,n8 earlycon=msm_serial_dm,0xc1b0000 "
    "androidboot.hardware=taimen androidboot.console=ttyMSM0 "
    "androidboot.dtbo_idx=12"
)

_NAME_SIZE = 16
_CMDLINE_SIZE = 512          # header cmdline field
_EXTRA_CMDLINE_SIZE = 1024   # header extra_cmdline field
_ID_SIZE = 32                # 8 x uint32; SHA-1 digest padded with zeros
_U32_MAX = 0xFFFFFFFF


def align_up(value, align):
    """Round ``value`` up to a multiple of power-of-two ``align``."""
    if not isinstance(align, int) or isinstance(align, bool) \
            or align <= 0 or align & (align - 1):
        raise ValueError(f"alignment {align!r} is not a power of two")
    return (value + align - 1) & ~(align - 1)


def _coerce_int(value, label):
    if isinstance(value, bool):
        raise TypeError(f"{label} must be an int, not bool")
    if isinstance(value, int):
        return value
    if isinstance(value, str):
        try:
            return int(value, 0)
        except ValueError:
            raise ValueError(f"{label}: invalid integer {value!r}") from None
    raise TypeError(f"{label} must be an int, got {type(value).__name__}")


def _validate_u32(value, label):
    value = _coerce_int(value, label)
    if not 0 <= value <= _U32_MAX:
        raise ValueError(f"{label} {value} out of uint32 range [0, 0xffffffff]")
    return value


def _coerce_bytes(data, label):
    """Accept bytes-like payloads, or a path to an existing file.

    ``os.PathLike`` values are always read as files.  A ``str`` is read as
    a file when it names an existing file, otherwise it is encoded as
    UTF-8 (so tests may pass literal payloads as strings).
    """
    if data is None:
        return b""
    if isinstance(data, (bytes, bytearray, memoryview)):
        return bytes(data)
    if isinstance(data, os.PathLike):
        return Path(data).read_bytes()
    if isinstance(data, str):
        path = Path(data)
        if path.is_file():
            return path.read_bytes()
        return data.encode("utf-8")
    raise TypeError(f"{label} must be bytes or a path, got {type(data).__name__}")


def _encode_text(value, label):
    if value is None:
        return b""
    if isinstance(value, (bytes, bytearray, memoryview)):
        raw = bytes(value)
    elif isinstance(value, str):
        raw = value.encode("ascii")  # UnicodeEncodeError is a ValueError
    else:
        raise TypeError(f"{label} must be str or bytes, got {type(value).__name__}")
    if b"\x00" in raw:
        raise ValueError(f"{label} must not contain NUL bytes")
    return raw


def compute_boot_id(kernel, ramdisk, second=b""):
    """Return the 32-byte AOSP ``id`` field for the given blobs.

    SHA-1 over ``blob || le32(len(blob))`` for kernel, ramdisk, second
    (second included even when empty), digest zero-padded to 32 bytes.
    """
    sha = hashlib.sha1()
    for blob in (kernel, ramdisk, second):
        blob = bytes(blob)
        sha.update(blob)
        sha.update(struct.pack("<I", len(blob)))
    digest = sha.digest()
    return digest + b"\x00" * (_ID_SIZE - len(digest))


def build_bootimg(kernel=None, ramdisk=None, second=b"", *,
                  page_size=DEFAULT_PAGE_SIZE,
                  kernel_addr=DEFAULT_KERNEL_ADDR,
                  ramdisk_addr=DEFAULT_RAMDISK_ADDR,
                  second_addr=DEFAULT_SECOND_ADDR,
                  tags_addr=DEFAULT_TAGS_ADDR,
                  os_version=DEFAULT_OS_VERSION,
                  cmdline=DEFAULT_CMDLINE,
                  name="",
                  pad_to=None,
                  base=0,
                  compute_id=True,
                  boot_id=None,
                  **kwargs):
    """Build a complete Android boot image v0 and return it as ``bytes``.

    ``kernel`` / ``ramdisk`` / ``second`` may be bytes-like, or a path
    (``str`` naming an existing file, or ``os.PathLike``) to read.
    Addresses are stored verbatim (stock values are base-relative);
    ``base`` (default 0) is added to each address when given.

    ``pad_to``: if given and non-zero, zero-pad the result to exactly
    that many bytes (must be >= the aligned image size).  ``0``/``None``
    means no padding beyond page alignment.

    Raises ``ValueError`` for a non-power-of-two page size, a cmdline of
    1536 bytes or more, or any field that does not fit its slot.
    """
    # ---- aliases (accepted kwargs) -----------------------------------
    if kernel is None:
        kernel = kwargs.pop("kernel_data", None)
    if ramdisk is None:
        ramdisk = kwargs.pop("ramdisk_data", None)
    if "second_data" in kwargs:
        if second:
            raise TypeError("second given both positionally and as second_data=")
        second = kwargs.pop("second_data")
    if "page" in kwargs:
        page_size = kwargs.pop("page")
    for alias, target in (
        ("kernel_offset", "kernel_addr"),
        ("kernel_address", "kernel_addr"),
        ("ramdisk_offset", "ramdisk_addr"),
        ("ramdisk_address", "ramdisk_addr"),
        ("second_offset", "second_addr"),
        ("second_address", "second_addr"),
        ("tags_offset", "tags_addr"),
        ("tags_address", "tags_addr"),
        ("page_size_", "page_size"),
    ):
        if alias in kwargs:
            if target == "kernel_addr":
                kernel_addr = kwargs.pop(alias)
            elif target == "ramdisk_addr":
                ramdisk_addr = kwargs.pop(alias)
            elif target == "second_addr":
                second_addr = kwargs.pop(alias)
            elif target == "tags_addr":
                tags_addr = kwargs.pop(alias)
            elif target == "page_size":
                page_size = kwargs.pop(alias)
    if "sha1" in kwargs:
        compute_id = kwargs.pop("sha1")
    if "no_sha1" in kwargs:
        compute_id = not kwargs.pop("no_sha1")
    if "id" in kwargs:
        if boot_id is not None:
            raise TypeError("boot id given both as boot_id= and id=")
        boot_id = kwargs.pop("id")
    if kwargs:
        raise TypeError(
            "unexpected keyword argument(s): " + ", ".join(sorted(kwargs))
        )
    if kernel is None:
        raise TypeError("build_bootimg() missing required argument: 'kernel'")
    if ramdisk is None:
        raise TypeError("build_bootimg() missing required argument: 'ramdisk'")

    # ---- payloads -----------------------------------------------------
    kernel_b = _coerce_bytes(kernel, "kernel")
    ramdisk_b = _coerce_bytes(ramdisk, "ramdisk")
    second_b = _coerce_bytes(second, "second")
    for label, blob in (("kernel", kernel_b), ("ramdisk", ramdisk_b),
                        ("second", second_b)):
        if len(blob) > _U32_MAX:
            raise ValueError(f"{label} size {len(blob)} exceeds uint32 range")

    # ---- validated scalar fields --------------------------------------
    page_size = _coerce_int(page_size, "page_size")
    if page_size <= 0 or page_size & (page_size - 1):
        raise ValueError(f"page_size {page_size} is not a power of two")
    base = _coerce_int(base, "base")
    kernel_addr = _validate_u32(base + _coerce_int(kernel_addr, "kernel_addr"),
                                  "kernel_addr")
    ramdisk_addr = _validate_u32(base + _coerce_int(ramdisk_addr, "ramdisk_addr"),
                                   "ramdisk_addr")
    second_addr = _validate_u32(base + _coerce_int(second_addr, "second_addr"),
                                  "second_addr")
    tags_addr = _validate_u32(base + _coerce_int(tags_addr, "tags_addr"),
                                "tags_addr")
    os_version = _validate_u32(os_version, "os_version")

    cmdline_b = _encode_text(cmdline, "cmdline")
    if len(cmdline_b) >= _CMDLINE_SIZE + _EXTRA_CMDLINE_SIZE:
        raise ValueError(
            f"cmdline length {len(cmdline_b)} must be < "
            f"{_CMDLINE_SIZE + _EXTRA_CMDLINE_SIZE}"
        )
    name_b = _encode_text(name, "name")
    if len(name_b) > _NAME_SIZE:
        raise ValueError(f"name length {len(name_b)} exceeds {_NAME_SIZE} bytes")

    if boot_id is not None:
        id_b = _coerce_bytes(boot_id, "id")
        if len(id_b) > _ID_SIZE:
            raise ValueError(f"id length {len(id_b)} exceeds {_ID_SIZE} bytes")
        id_b = id_b + b"\x00" * (_ID_SIZE - len(id_b))
    elif compute_id:
        id_b = compute_boot_id(kernel_b, ramdisk_b, second_b)
    else:
        id_b = b"\x00" * _ID_SIZE

    # ---- header (1632 bytes, v0) ---------------------------------------
    header = bytearray(HEADER_SIZE)
    struct.pack_into(
        "<8s10I", header, 0,
        BOOT_MAGIC,
        len(kernel_b), kernel_addr,
        len(ramdisk_b), ramdisk_addr,
        len(second_b), second_addr,
        tags_addr,
        page_size,
        0,  # unused0: header_version 0 for v0
        os_version,
    )
    header[48:48 + len(name_b)] = name_b
    # cmdline spills from the 512-byte cmdline field into extra_cmdline.
    header[64:64 + min(len(cmdline_b), _CMDLINE_SIZE)] = \
        cmdline_b[:_CMDLINE_SIZE]
    if len(cmdline_b) > _CMDLINE_SIZE:
        extra = cmdline_b[_CMDLINE_SIZE:]
        header[608:608 + len(extra)] = extra
    header[576:576 + _ID_SIZE] = id_b

    # ---- layout: header page(s), then each non-empty section page(s) ---
    out = bytearray(bytes(header))
    out += b"\x00" * (align_up(HEADER_SIZE, page_size) - HEADER_SIZE)
    for blob in (kernel_b, ramdisk_b, second_b):
        if blob:
            out += blob
            out += b"\x00" * (align_up(len(blob), page_size) - len(blob))

    # ---- optional whole-file padding (e.g. to partition size) ----------
    if pad_to is not None:
        pad_to = _coerce_int(pad_to, "pad_to")
        if pad_to < 0:
            raise ValueError(f"pad_to {pad_to} must be >= 0")
        if pad_to:
            if pad_to < len(out):
                raise ValueError(
                    f"pad_to {pad_to} is smaller than image size {len(out)}"
                )
            out += b"\x00" * (pad_to - len(out))
    return bytes(out)


def _parse_int_arg(text):
    return int(text, 0)


def main(argv=None):
    parser = argparse.ArgumentParser(
        description="Build Android boot image v0 (stock taimen layout). "
                    "Host-side only; never flash the result automatically.")
    parser.add_argument("--kernel", required=True,
                        help="kernel blob file (shim+DTB already concatenated)")
    parser.add_argument("--ramdisk", required=True,
                        help="ramdisk file")
    parser.add_argument("--second", default=None,
                        help="optional second-stage file (default: empty)")
    parser.add_argument("--out", "-o", required=True,
                        help="output boot image path")
    parser.add_argument("--page", "--page-size", dest="page_size",
                        type=_parse_int_arg, default=DEFAULT_PAGE_SIZE,
                        help="page size, power of two (default: %(default)s)")
    parser.add_argument("--kernel-addr", "--kernel_offset", dest="kernel_addr",
                        type=_parse_int_arg, default=DEFAULT_KERNEL_ADDR,
                        help="kernel load address (default: 0x8000)")
    parser.add_argument("--ramdisk-addr", "--ramdisk_offset",
                        dest="ramdisk_addr", type=_parse_int_arg,
                        default=DEFAULT_RAMDISK_ADDR,
                        help="ramdisk load address (default: 0x1000000)")
    parser.add_argument("--second-addr", "--second_offset",
                        dest="second_addr", type=_parse_int_arg,
                        default=DEFAULT_SECOND_ADDR,
                        help="second load address (default: 0)")
    parser.add_argument("--tags-addr", "--tags_offset", dest="tags_addr",
                        type=_parse_int_arg, default=DEFAULT_TAGS_ADDR,
                        help="tags load address (default: 0x100)")
    parser.add_argument("--base", type=_parse_int_arg, default=0,
                        help="added to every load address (default: 0)")
    parser.add_argument("--os-version", dest="os_version",
                        type=_parse_int_arg, default=DEFAULT_OS_VERSION,
                        help="os_version field (default: 0x1600014a)")
    parser.add_argument("--cmdline", default=DEFAULT_CMDLINE,
                        help="kernel cmdline (< 1536 bytes; default: stock taimen)")
    parser.add_argument("--name", default="",
                        help="board name field, <= 16 bytes (default: empty)")
    parser.add_argument("--pad-to", dest="pad_to", type=_parse_int_arg,
                        default=None,
                        help="zero-pad output file to this size "
                             "(e.g. 41943040 for the stock partition)")
    parser.add_argument("--no-sha1-id", action="store_true",
                        help="write an all-zero id field instead of the "
                             "AOSP SHA-1 id")
    args = parser.parse_args(argv)

    try:
        kernel_b = Path(args.kernel).read_bytes()
        ramdisk_b = Path(args.ramdisk).read_bytes()
        second_b = Path(args.second).read_bytes() if args.second else b""
        data = build_bootimg(
            kernel_b, ramdisk_b, second_b,
            page_size=args.page_size,
            kernel_addr=args.kernel_addr,
            ramdisk_addr=args.ramdisk_addr,
            second_addr=args.second_addr,
            tags_addr=args.tags_addr,
            base=args.base,
            os_version=args.os_version,
            cmdline=args.cmdline,
            name=args.name,
            pad_to=args.pad_to,
            compute_id=not args.no_sha1_id,
        )
        out_path = Path(args.out)
        if out_path.parent and not out_path.parent.exists():
            out_path.parent.mkdir(parents=True, exist_ok=True)
        out_path.write_bytes(data)
    except (OSError, ValueError) as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
