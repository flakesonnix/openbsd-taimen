#!/usr/bin/env python3
"""Build post-unlock ABL dummy-probe boot images (host-side only).

Generates the three dummy-payload probes from
``docs/hardware-test-plan.md`` -- one kernel-field codec per image,
everything else held constant:

* ``P0`` raw       -- stub stored verbatim in the kernel field
* ``P1`` gzip      -- stub gzip-framed (stdlib, level 9, ``mtime=0``)
* ``P2`` lz4-frame -- stub LZ4-frame compressed (optional ``lz4`` module)

Each probe image is::

    bootimg_v0(compress(stub) || donor_dtb)

i.e. the (already Image-header-wrapped) shim stub binary given with
``--stub``, compressed per variant, with the donor DTB file given with
``--dtb`` appended verbatim after the compressed stream (the stock
``Image.gz-dtb`` / ``Image.lz4-dtb`` pattern), wrapped by
:func:`mkbootimg_v0.build_bootimg` with the stock v0 header clone
(page 4096, kernel=0x8000, ramdisk=0x1000000, second=0, tags=0x100,
``os_version=0x1600014a``, stock taimen cmdline, empty ramdisk/second),
zero-padded to the full 41943040-byte (40 MiB) boot partition size.

Outputs are written to ``--outdir``:

* ``probe_p0_raw.img``, ``probe_p1_gzip.img``, ``probe_p2_lz4.img``
* ``manifest.txt`` -- per-variant tag string, sha256 of the image,
  and the stub / compressed-stub / kernel-field / DTB / image sizes,
  plus the input stub and DTB hashes and sizes.

LZ4 is optional, exactly as in ``mkbootimg_v0.py``: when the ``lz4``
module is absent, P2 is skipped with the clear ``ImportError`` from
``mkbootimg_v0.compress_kernel`` on stderr (P0/P1 are still written
and recorded in the manifest), and the exit status is 1.

Host-side only: this tool only writes files in ``--outdir``.  It never
contacts a device, never flashes, and never boots anything; actually
booting a probe (``fastboot boot``) is a separate, explicitly gated
manual step (see ``docs/hardware-test-plan.md``).

Usage:
    make_probes.py --stub STUB --dtb DTB --outdir DIR
"""

import argparse
import hashlib
import struct
import sys
from pathlib import Path

# mkbootimg_v0 lives next to this file; import the sibling even when
# this script is invoked from another working directory / via a path.
_TOOLS_DIR = Path(__file__).resolve().parent
if str(_TOOLS_DIR) not in sys.path:
    sys.path.insert(0, str(_TOOLS_DIR))

from mkbootimg_v0 import (  # noqa: E402
    DEFAULT_CMDLINE,
    DEFAULT_KERNEL_ADDR,
    DEFAULT_OS_VERSION,
    DEFAULT_PAGE_SIZE,
    DEFAULT_RAMDISK_ADDR,
    DEFAULT_SECOND_ADDR,
    DEFAULT_TAGS_ADDR,
    build_bootimg,
)

__all__ = [
    "PAD_TO",
    "VARIANTS",
    "build_probe_images",
    "format_manifest",
    "main",
]

PAD_TO = 41943040  # stock taimen boot partition size (40 MiB)

_DTB_MAGIC = 0xD00DFEED
_ARM64_IMAGE_MAGIC = b"ARM\x64"  # at +56 of the decompressed stub

# (tag, mkbootimg compress mode, bootimg_info compression kind, filename)
VARIANTS = (
    ("P0", "none", "none", "probe_p0_raw.img"),
    ("P1", "gzip", "gzip", "probe_p1_gzip.img"),
    ("P2", "lz4", "lz4-frame", "probe_p2_lz4.img"),
)


def tag_string(tag):
    """UART/manifest tag string identifying one probe variant."""
    return f"ABL-PROBE-{tag}"


def sha256_hex(data):
    return hashlib.sha256(bytes(data)).hexdigest()


def build_probe_images(stub_b, dtb_b):
    """Build all probe variants in memory.

    Returns ``(images, errors)`` where ``images`` is a list of dicts
    with per-variant metadata (tag, compress mode, filename, image
    bytes, sizes, sha256) for every variant that built, and ``errors``
    is a list of ``(tag, message)`` for variants that did not -- in
    practice only P2, when the optional ``lz4`` module is missing
    (:func:`mkbootimg_v0.build_bootimg` raises ``ImportError`` with an
    explanatory message, propagated here verbatim).
    """
    stub_b = bytes(stub_b)
    dtb_b = bytes(dtb_b)
    images = []
    errors = []
    for tag, compress, kind, filename in VARIANTS:
        try:
            data = build_bootimg(
                stub_b,
                b"",          # ramdisk: dummy probes carry none
                b"",          # second
                page_size=DEFAULT_PAGE_SIZE,
                kernel_addr=DEFAULT_KERNEL_ADDR,
                ramdisk_addr=DEFAULT_RAMDISK_ADDR,
                second_addr=DEFAULT_SECOND_ADDR,
                tags_addr=DEFAULT_TAGS_ADDR,
                os_version=DEFAULT_OS_VERSION,
                cmdline=DEFAULT_CMDLINE,
                pad_to=PAD_TO,
                compress=compress,
                append_dtb=dtb_b,
            )
        except ImportError as exc:
            errors.append((tag, str(exc)))
            continue
        # kernel_size is the stored kernel field (compressed stub + DTB).
        kernel_field_size = struct.unpack_from("<I", data, 8)[0]
        images.append({
            "tag": tag,
            "tag_string": tag_string(tag),
            "compress": compress,
            "kind": kind,
            "filename": filename,
            "data": data,
            "sha256": sha256_hex(data),
            "bootimg_size": len(data),
            "kernel_field_size": kernel_field_size,
            "compressed_stub_size": kernel_field_size - len(dtb_b),
        })
    return images, errors


def format_manifest(images, errors, *, stub_desc, dtb_desc,
                    stub_b, dtb_b):
    """Return the ``manifest.txt`` text for a build run."""
    lines = [
        "# ABL dummy-probe boot images (host-side only; never flash "
        "automatically)",
        f"stub_file: {stub_desc}",
        f"stub_sha256: {sha256_hex(stub_b)}",
        f"stub_size: {len(stub_b)}",
        f"dtb_file: {dtb_desc}",
        f"dtb_sha256: {sha256_hex(dtb_b)}",
        f"dtb_size: {len(dtb_b)}",
        f"pad_to: {PAD_TO}",
        "",
    ]
    for img in images:
        lines += [
            f"[{img['tag']}]",
            f"tag: {img['tag']}",
            f"tag_string: {img['tag_string']}",
            f"compression: {img['compress']}",
            f"bootimg_info_compression: {img['kind']}",
            f"file: {img['filename']}",
            f"sha256: {img['sha256']}",
            f"stub_size: {len(stub_b)}",
            f"dtb_size: {len(dtb_b)}",
            f"compressed_stub_size: {img['compressed_stub_size']}",
            f"kernel_field_size: {img['kernel_field_size']}",
            f"bootimg_size: {img['bootimg_size']}",
            # One-line summary, easy to grep/parse mechanically.
            f"{img['filename']} sha256={img['sha256']} "
            f"tag={img['tag_string']} "
            f"compression={img['compress']} "
            f"bootimg_size={img['bootimg_size']} "
            f"kernel_field_size={img['kernel_field_size']} "
            f"stub_size={len(stub_b)} dtb_size={len(dtb_b)}",
            "",
        ]
    for tag, message in errors:
        lines += [
            f"[{tag}]",
            f"tag: {tag}",
            f"tag_string: {tag_string(tag)}",
            f"compression: {dict((t, c) for t, c, _k, _f in VARIANTS)[tag]}",
            f"bootimg_info_compression: "
            f"{dict((t, k) for t, _c, k, _f in VARIANTS)[tag]}",
            "status: skipped",
            f"error: {message}",
            "",
        ]
    return "\n".join(lines)


def _read_input(path_text, label):
    path = Path(path_text)
    data = path.read_bytes()  # OSError propagates to main's handler
    if not data:
        raise ValueError(f"{label} file {path} is empty")
    return data


def _warn_inputs(stub_b, dtb_b):
    """Non-fatal sanity warnings (mkbootimg does not validate DTB)."""
    if len(stub_b) < 60 or stub_b[56:60] != _ARM64_IMAGE_MAGIC:
        print("warning: stub does not look like an ARM64 Image "
              "(no 'ARM\\x64' magic at +56); ABL may misclassify it",
              file=sys.stderr)
    if len(dtb_b) < 4 or struct.unpack_from(">I", dtb_b, 0)[0] != _DTB_MAGIC:
        print("warning: donor DTB does not start with FDT magic "
              "0xd00dfeed; appending its bytes verbatim anyway",
              file=sys.stderr)


def main(argv=None):
    parser = argparse.ArgumentParser(
        description="Build ABL dummy-probe boot images P0 (raw) / "
                    "P1 (gzip) / P2 (lz4-frame): compressed --stub "
                    "plus appended --dtb in a stock v0 header, "
                    "padded to 41943040 bytes. Host-side only; "
                    "never flashes or boots a device.")
    parser.add_argument("--stub", required=True,
                        help="Image-header shim stub binary (flat, "
                             "starting with the ARM64 Image header)")
    parser.add_argument("--dtb", required=True,
                        help="donor DTB file appended after the "
                             "compressed stub (Image.*-dtb style)")
    parser.add_argument("--outdir", required=True,
                        help="output directory for probe images and "
                             "manifest.txt (created if missing)")
    args = parser.parse_args(argv)

    try:
        stub_b = _read_input(args.stub, "stub")
        dtb_b = _read_input(args.dtb, "dtb")
        _warn_inputs(stub_b, dtb_b)

        outdir = Path(args.outdir)
        outdir.mkdir(parents=True, exist_ok=True)

        images, errors = build_probe_images(stub_b, dtb_b)
        for tag, message in errors:
            compress = dict((t, c) for t, c, _k, _f in VARIANTS)[tag]
            print(f"error: {tag} ({compress}): {message}",
                  file=sys.stderr)
        for img in images:
            (outdir / img["filename"]).write_bytes(img["data"])
            print(f"{img['tag']}: {img['filename']} "
                  f"sha256={img['sha256']} "
                  f"bootimg_size={img['bootimg_size']} "
                  f"kernel_field_size={img['kernel_field_size']}")
        manifest = format_manifest(
            images, errors,
            stub_desc=args.stub, dtb_desc=args.dtb,
            stub_b=stub_b, dtb_b=dtb_b,
        )
        (outdir / "manifest.txt").write_text(manifest, encoding="utf-8")
    except (OSError, ValueError, ImportError) as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 1
    # Any skipped variant (e.g. P2 without the lz4 module) is a failure,
    # even though the other probes and the manifest were written.
    return 1 if errors else 0


if __name__ == "__main__":
    raise SystemExit(main())
