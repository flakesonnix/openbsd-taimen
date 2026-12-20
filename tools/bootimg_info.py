#!/usr/bin/env python3
"""Metadata-only Android boot image / DTBO / vbmeta parser (stdlib only).

Format reference: AOSP boot image header
https://source.android.com/docs/core/architecture/bootloader/boot-image-header
and dtb-images / AVB vbmeta docs. This tool only reports sizes, offsets,
addresses and magic/compression sniffing -- it never executes, flashes
or modifies any image, and extracts nothing to disk.

Usage:
    bootimg_info.py boot.img [dtbo.img] [vbmeta.img] ...
"""

import struct
import sys
import zlib
from dataclasses import dataclass, field

BOOT_MAGIC = b"ANDROID!"
DTB_MAGIC = 0xD00DFEED
DT_TABLE_MAGIC = 0xD7B7AB1E


class BootimgError(ValueError):
    pass


def align_up(value, align):
    if align <= 0 or align & (align - 1):
        raise BootimgError(f"alignment {align} is not a power of two")
    return (value + align - 1) & ~(align - 1)


@dataclass
class Section:
    name: str
    offset: int
    size: int
    addr: int = 0


@dataclass
class BootImage:
    header_version: int
    header_size: int
    page_size: int
    kernel_addr: int
    ramdisk_addr: int
    second_addr: int
    tags_addr: int
    os_version: int
    dtb_addr: int = 0
    recovery_dtbo_size: int = 0
    recovery_dtbo_offset: int = 0
    cmdline: str = ""
    name: str = ""
    sections: list = field(default_factory=list)  # of Section


def parse_bootimg(data: bytes) -> BootImage:
    """Parse v0/v1/v2 headers. Raises BootimgError on malformed input."""
    if len(data) < 8 or data[:8] != BOOT_MAGIC:
        raise BootimgError("bad magic: not an Android boot image")
    if len(data) < 52:
        raise BootimgError("truncated header")

    (
        magic,
        kernel_size,
        kernel_addr,
        ramdisk_size,
        ramdisk_addr,
        second_size,
        second_addr,
        tags_addr,
        page_size,
        unused_or_version,
        os_version,
    ) = struct.unpack_from("<8s10I", data, 0)
    assert magic == BOOT_MAGIC

    # v0 predates the header_version field (zero); v1/v2 store it in the
    # `unused0` slot. Distinguish by the remaining struct presence/size.
    if unused_or_version == 0:
        header_version = 0
        header_size = 1632
    elif unused_or_version in (1, 2, 3, 4):
        header_version = unused_or_version
        if header_version >= 3:
            raise BootimgError(
                "header v3/v4 (vendor_boot layout) unsupported by this parser"
            )
        if len(data) < 1632 + 16:
            raise BootimgError("truncated v1+ header extension")
        (
            recovery_dtbo_size,
            recovery_dtbo_offset,
            header_size,
        ) = struct.unpack_from("<IQI", data, 1632)
        if header_size < 1648:
            raise BootimgError(f"bad header_size {header_size}")
        img = BootImage(
            header_version=header_version,
            header_size=header_size,
            page_size=page_size,
            kernel_addr=kernel_addr,
            ramdisk_addr=ramdisk_addr,
            second_addr=second_addr,
            tags_addr=tags_addr,
            os_version=os_version,
            recovery_dtbo_size=recovery_dtbo_size,
            recovery_dtbo_offset=recovery_dtbo_offset,
        )
        if header_version >= 2:
            if len(data) < 1660:
                raise BootimgError("truncated v2 header extension")
            dtb_size, dtb_addr = struct.unpack_from("<IQ", data, 1648)
            img.sections.append(Section("dtb", -1, dtb_size, dtb_addr))
            img.dtb_addr = dtb_addr
            img._dtb_size = dtb_size  # type: ignore[attr-defined]
    else:
        raise BootimgError(f"implausible header_version/unused0 {unused_or_version}")

    if header_version == 0:
        img = BootImage(
            header_version=0,
            header_size=1632,
            page_size=page_size,
            kernel_addr=kernel_addr,
            ramdisk_addr=ramdisk_addr,
            second_addr=second_addr,
            tags_addr=tags_addr,
            os_version=os_version,
        )

    if page_size < 1024 or page_size & (page_size - 1):
        raise BootimgError(f"bad page_size {page_size}")

    name = data[48:64].split(b"\x00")[0].decode("ascii", "replace")
    cmdline = data[64:576].split(b"\x00")[0].decode("ascii", "replace")
    extra = data[608:1632].split(b"\x00")[0].decode("ascii", "replace")
    img.name = name
    img.cmdline = (cmdline + extra).strip()

    # Section layout: each starts on a page boundary after the header page(s).
    off = align_up(img.header_size, page_size)
    layout = [
        ("kernel", kernel_size, kernel_addr),
        ("ramdisk", ramdisk_size, ramdisk_addr),
        ("second", second_size, second_addr),
    ]
    if header_version >= 1 and img.recovery_dtbo_size:
        layout.append(
            ("recovery_dtbo", img.recovery_dtbo_size, img.recovery_dtbo_offset)
        )
    dtb_size_v2 = getattr(img, "_dtb_size", 0)
    secs = []
    for sec_name, sec_size, sec_addr in layout:
        if sec_size:
            if off + sec_size > len(data):
                raise BootimgError(
                    f"section {sec_name} [{off},{off + sec_size}) exceeds "
                    f"file size {len(data)}"
                )
            secs.append(Section(sec_name, off, sec_size, sec_addr))
            off = align_up(off + sec_size, page_size)
        else:
            secs.append(Section(sec_name, off, 0, sec_addr))
    if dtb_size_v2:
        if off + dtb_size_v2 > len(data):
            raise BootimgError("section dtb exceeds file size")
        secs.append(Section("dtb", off, dtb_size_v2, img.dtb_addr))
    img.sections = secs
    return img


def sniff_payload(data: bytes) -> dict:
    """Report compression + ARM64 Image / FDT / cpio magic, metadata only."""
    info = {"first_bytes": data[:4].hex() if data else ""}
    if not data:
        return info
    if data[:4] == b"\x04\x22\x4d\x18":
        info["compression"] = "lz4-frame"
        try:
            import lz4.frame  # type: ignore

            # Chunk API reports frame consumption, exposing any appended
            # DTB (Image.lz4-dtb) that plain decompress() would silently drop.
            ctx = lz4.frame.create_decompression_context()
            plain, read, _eof = lz4.frame.decompress_chunk(ctx, data)
            info["decompressed_size"] = len(plain)
            info["frame_bytes"] = read
            trailing = data[read:]
            if len(trailing) >= 8 and struct.unpack_from(">I", trailing, 0)[0] == DTB_MAGIC:
                info["appended_dtb"] = True
                info["appended_dtb_totalsize"] = struct.unpack_from(">I", trailing, 4)[0]
                info["appended_dtb_size"] = len(trailing)
            if len(plain) >= 64 and plain[56:60] == b"ARM\x64":
                info["arm64_image"] = True
                info["text_offset"] = hex(struct.unpack_from("<Q", plain, 8)[0])
                info["image_size"] = hex(struct.unpack_from("<Q", plain, 16)[0])
            if plain[:6] == b"070701":
                info["cpio_newc"] = True
        except ImportError:
            info["note"] = "lz4 module unavailable; magic-only detection"
        except Exception as exc:  # trailing appended DTB etc.
            info["lz4_error"] = str(exc)
            info["note"] = "frame decompress failed (see shim docs)"
    elif data[:2] == b"\x1f\x8b":
        info["compression"] = "gzip"
        decomp = zlib.decompressobj(wbits=31)
        try:
            plain = decomp.decompress(data)
            info["decompressed_size"] = len(plain)
            info["unused_tail_size"] = len(decomp.unused_data)
            if len(plain) >= 64 and plain[56:60] == b"ARM\x64":
                info["arm64_image"] = True
                info["text_offset"] = hex(struct.unpack_from("<Q", plain, 8)[0])
                info["image_size"] = hex(struct.unpack_from("<Q", plain, 16)[0])
            # Appended DTB after the gzip stream (Image.gz-dtb pattern).
            tail = decomp.unused_data
            if len(tail) >= 8 and struct.unpack_from(">I", tail, 0)[0] == DTB_MAGIC:
                info["appended_dtb"] = True
                info["appended_dtb_totalsize"] = struct.unpack_from(">I", tail, 4)[0]
                info["appended_dtb_size"] = len(tail)
            if plain[:6] == b"070701":
                info["cpio_newc"] = True
        except zlib.error as exc:
            info["gzip_error"] = str(exc)
    elif data[:6] == b"070701":
        info["compression"] = "none"
        info["cpio_newc"] = True
    elif len(data) >= 64 and data[56:60] == b"ARM\x64":
        info["compression"] = "none"
        info["arm64_image"] = True
        info["text_offset"] = hex(struct.unpack_from("<Q", data, 8)[0])
        image_size = struct.unpack_from("<Q", data, 16)[0]
        info["image_size"] = hex(image_size)
        # Raw Image-dtb pattern: an FDT appended immediately after the
        # header-declared image_size bytes. (image_size=0 placeholders,
        # e.g. the shim header, cannot use this and fall through to
        # the trailing-header heuristic below.)
        if (
            0 < image_size < len(data)
            and len(data) - image_size >= 8
            and struct.unpack_from(">I", data, image_size)[0] == DTB_MAGIC
        ):
            info["appended_dtb"] = True
            info["appended_dtb_totalsize"] = struct.unpack_from(
                ">I", data, image_size + 4
            )[0]
            info["appended_dtb_size"] = len(data) - image_size
        if len(data) >= 8 and struct.unpack_from(">I", data[-8:-4], 0)[0] == DTB_MAGIC:
            info["trailing_dtb_header_near_end"] = True
    else:
        info["compression"] = "unknown"
    return info


def parse_dtbo(data: bytes) -> dict:
    """Parse DT table header (big-endian); return entry metadata only."""
    if len(data) < 32:
        raise BootimgError("truncated DT table header")
    magic, total, header_size, entry_size, count, entries_off, page_size, version = (
        struct.unpack_from(">8I", data, 0)
    )
    if magic != DT_TABLE_MAGIC:
        raise BootimgError(f"bad DT table magic {magic:#x}")
    if header_size < 32 or entry_size < 32 or entries_off + count * entry_size > len(data):
        raise BootimgError("DT entries exceed file size")
    entries = []
    for i in range(count):
        dt_size, dt_off, dt_id, dt_rev = struct.unpack_from(
            ">4I", data, entries_off + i * entry_size
        )
        has_fdt = (
            dt_off + 8 <= len(data)
            and struct.unpack_from(">I", data, dt_off)[0] == DTB_MAGIC
        )
        entries.append(
            {"index": i, "dt_size": dt_size, "dt_offset": dt_off,
             "id": hex(dt_id), "rev": dt_rev, "is_fdt": has_fdt}
        )
    return {
        "total_size": total,
        "header_size": header_size,
        "entry_size": entry_size,
        "entry_count": count,
        "page_size": page_size,
        "version": version,
        "entries": entries,
    }


def parse_vbmeta(data: bytes) -> dict:
    """Parse AvbVBMetaImage header fields (metadata only)."""
    if len(data) < 256 or data[:4] != b"AVB0":
        raise BootimgError("bad vbmeta magic")
    (
        _magic,
        libavb_major,
        libavb_minor,
        auth_block_size,
        aux_block_size,
        algorithm_type,
        _hash_off,
        hash_size,
        _sig_off,
        sig_size,
        _pk_off,
        pk_size,
        _pkm_off,
        _pkm_size,
        desc_off,
        desc_size,
        rollback_index,
        flags,
        rollback_location,
    ) = struct.unpack_from(">4s2I2QI8Q2QQ2I", data, 0)
    release = data[128:176].split(b"\x00")[0].decode("ascii", "replace")
    return {
        "libavb_version": f"{libavb_major}.{libavb_minor}",
        "auth_block_size": auth_block_size,
        "aux_block_size": aux_block_size,
        "algorithm_type": algorithm_type,
        "hash_size": hash_size,
        "signature_size": sig_size,
        "public_key_size": pk_size,
        "descriptors_offset": desc_off,
        "descriptors_size": desc_size,
        "rollback_index": rollback_index,
        "flags": flags,
        "rollback_index_location": rollback_location,
        "release_string": release,
    }


def describe_bootimg(data: bytes) -> dict:
    img = parse_bootimg(data)
    out = {
        "header_version": img.header_version,
        "header_size": img.header_size,
        "page_size": img.page_size,
        "name": img.name,
        "cmdline": img.cmdline,
        "os_version_field": hex(img.os_version),
        "kernel_addr": hex(img.kernel_addr),
        "ramdisk_addr": hex(img.ramdisk_addr),
        "second_addr": hex(img.second_addr),
        "tags_addr": hex(img.tags_addr),
        "recovery_dtbo": {"size": img.recovery_dtbo_size,
                          "offset": img.recovery_dtbo_offset},
        "sections": [],
    }
    for sec in img.sections:
        entry = {"name": sec.name, "file_offset": sec.offset,
                 "size": sec.size, "load_addr": hex(sec.addr)}
        if sec.size and sec.offset >= 0:
            entry.update(sniff_payload(data[sec.offset:sec.offset + sec.size]))
        out["sections"].append(entry)
    return out


def main(argv):
    for path in argv[1:]:
        data = open(path, "rb").read()
        print(f"== {path} ({len(data)} bytes)")
        try:
            if data[:8] == BOOT_MAGIC:
                import json
                print(json.dumps(describe_bootimg(data), indent=2))
            elif len(data) >= 4 and struct.unpack_from(">I", data, 0)[0] == DT_TABLE_MAGIC:
                import json
                print(json.dumps(parse_dtbo(data), indent=2))
            elif data[:4] == b"AVB0":
                import json
                print(json.dumps(parse_vbmeta(data), indent=2))
            else:
                print("  unrecognized image magic")
        except BootimgError as exc:
            print(f"  ERROR: {exc}")
            return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv))
