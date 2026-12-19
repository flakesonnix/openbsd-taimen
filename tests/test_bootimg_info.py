"""Synthetic parser tests: no proprietary images, no device involved."""
import gzip
import struct
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "tools"))
import bootimg_info as bi  # noqa: E402


def align(v, a):
    return (v + a - 1) & ~(a - 1)


def make_arm64_image(text_offset=0x80000, image_size=0x20000):
    img = bytearray(image_size)
    struct.pack_into("<Q", img, 8, text_offset)
    struct.pack_into("<Q", img, 16, image_size)
    img[56:60] = b"ARM\x64"
    return bytes(img)


def make_fdt(totalsize=64):
    fdt = bytearray(totalsize)
    struct.pack_into(">I", fdt, 0, 0xD00DFEED)
    struct.pack_into(">I", fdt, 4, totalsize)
    return bytes(fdt)


def make_bootimg(version=1, page=2048, kernel=None, ramdisk=None,
                 second=b"", tags=0x100, cmdline=b"console=ttyMSM0 test=1",
                 dtb=b""):
    if kernel is None:
        kernel = gzip.compress(make_arm64_image()) + make_fdt()
    if ramdisk is None:
        ramdisk = gzip.compress(b"070701" + b"\x00" * 100)
    header_size = {0: 1632, 1: 1648, 2: 1660}[version]
    buf = bytearray(align(
        header_size + len(kernel) + len(ramdisk) + len(second) + len(dtb) + 4096,
        page))
    struct.pack_into("<8s10I", buf, 0, b"ANDROID!",
                     len(kernel), 0x8000, len(ramdisk), 0x1000000,
                     len(second), 0, tags, page,
                     version if version else 0, 0x1234)
    buf[48:48 + len(b"test-board")] = b"test-board"
    buf[64:64 + len(cmdline)] = cmdline
    off = align(header_size, page)
    ko = off
    buf[ko:ko + len(kernel)] = kernel
    off = align(off + len(kernel), page)
    ro = off
    buf[ro:ro + len(ramdisk)] = ramdisk
    off = align(off + len(ramdisk), page)
    if second:
        buf[off:off + len(second)] = second
        off = align(off + len(second), page)
    if version >= 1:
        struct.pack_into("<IQI", buf, 1632, 0, 0, header_size)
    if version >= 2:
        struct.pack_into("<IQ", buf, 1648, len(dtb), 0x2000000)
        if dtb:
            buf[off:off + len(dtb)] = dtb
    return bytes(buf)


class TestBootimg(unittest.TestCase):
    def test_v1_gzip_kernel_with_appended_dtb(self):
        data = make_bootimg(version=1)
        info = bi.describe_bootimg(data)
        self.assertEqual(info["header_version"], 1)
        self.assertEqual(info["page_size"], 2048)
        kernel = [s for s in info["sections"] if s["name"] == "kernel"][0]
        self.assertTrue(kernel["arm64_image"])
        self.assertEqual(kernel["text_offset"], "0x80000")
        self.assertTrue(kernel["appended_dtb"])
        self.assertEqual(kernel["appended_dtb_totalsize"], 64)
        ramdisk = [s for s in info["sections"] if s["name"] == "ramdisk"][0]
        self.assertTrue(ramdisk["cpio_newc"])
        self.assertIn("console=ttyMSM0", info["cmdline"])

    def test_v0_header(self):
        info = bi.describe_bootimg(make_bootimg(version=0))
        self.assertEqual(info["header_version"], 0)

    def test_v2_dtb_section(self):
        dtb = make_fdt()
        info = bi.describe_bootimg(make_bootimg(version=2, dtb=dtb))
        secs = {s["name"]: s for s in info["sections"]}
        self.assertIn("dtb", secs)
        self.assertEqual(secs["dtb"]["size"], len(dtb))

    def test_bad_magic_rejected(self):
        with self.assertRaises(bi.BootimgError):
            bi.parse_bootimg(b"NOTANDRD" + b"\x00" * 2000)

    def test_truncated_rejected(self):
        data = make_bootimg(version=1)[:3000]
        with self.assertRaises(bi.BootimgError):
            bi.parse_bootimg(data)

    def test_bad_page_size_rejected(self):
        data = bytearray(make_bootimg(version=1))
        struct.pack_into("<I", data, 36, 1000)  # page_size field
        with self.assertRaises(bi.BootimgError):
            bi.parse_bootimg(bytes(data))

    def test_oversized_section_rejected(self):
        data = bytearray(make_bootimg(version=1))
        struct.pack_into("<I", data, 8, 0x7FFFFFFF)  # kernel_size field
        with self.assertRaises(bi.BootimgError):
            bi.parse_bootimg(bytes(data))

    def test_dtbo_parse(self):
        entry = struct.pack(">8I", 64, 0x1000, 12, 3, 0, 0, 0, 0)
        hdr = struct.pack(">8I", 0xD7B7AB1E, 0x1100, 32, 32, 1, 32, 2048, 0)
        table = bytearray(0x1100)
        table[:32] = hdr
        table[32:64] = entry
        table[0x1000:0x1000 + 8] = struct.pack(">2I", 0xD00DFEED, 64)
        out = bi.parse_dtbo(bytes(table))
        self.assertEqual(out["entry_count"], 1)
        self.assertEqual(out["entries"][0]["id"], "0xc")
        self.assertTrue(out["entries"][0]["is_fdt"])

    def test_vbmeta_parse(self):
        buf = bytearray(1024)
        # <4s2I2QI8Q2QQ2I: magic, ver, auth/aux sizes, algorithm,
        # hash/sig/pubkey/pubkey-meta off+size (8Q), desc off+size (2Q),
        # rollback_index (Q), flags+location (2I)
        struct.pack_into(">4s2I2QI8Q2QQ2I", buf, 0,
                         b"AVB0", 1, 0, 0x100, 0x200, 1,
                         0x100, 32, 0x120, 256, 0x220, 1032,
                         0, 0, 0x300, 176, 42, 2, 0)
        buf[128:128 + 8] = b"release\x00"
        out = bi.parse_vbmeta(bytes(buf))
        self.assertEqual(out["rollback_index"], 42)
        self.assertEqual(out["flags"], 2)
        self.assertEqual(out["libavb_version"], "1.0")


if __name__ == "__main__":
    unittest.main(verbosity=2)
