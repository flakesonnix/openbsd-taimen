#!/usr/bin/env python3
"""Round-trip tests for tools/mkbootimg_v0.build_bootimg (v0, host-only).

Expected header fields, section layout, the AOSP ``id`` SHA-1 and the
gzip framing are all recomputed here independently of the builder
(no use of mkbootimg_v0.compute_boot_id / compress_kernel for expected
values), so a regression in the builder cannot hide behind itself.
Stdlib only, except the lz4 case which is skipped when the optional
``lz4`` module is absent.
"""
import gzip
import hashlib
import importlib.util
import struct
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "tools"))
import mkbootimg_v0 as mk  # noqa: E402
from mkbootimg_v0 import build_bootimg  # noqa: E402

HEADER_SIZE = 1632
STOCK_PAGE = 4096
STOCK_KERNEL_ADDR = 0x8000
STOCK_RAMDISK_ADDR = 0x1000000
STOCK_SECOND_ADDR = 0
STOCK_TAGS_ADDR = 0x100
STOCK_OS_VERSION = 0x1600014A
STOCK_CMDLINE = (
    "console=ttyMSM0,115200,n8 earlycon=msm_serial_dm,0xc1b0000 "
    "androidboot.hardware=taimen androidboot.console=ttyMSM0 "
    "androidboot.dtbo_idx=12"
)

KERNEL = b"KERNELPAYLOAD!" * 400          # 5600 bytes: spans >1 page
RAMDISK = b"RAMDISKDATA!" * 250           # 3000 bytes
SECOND = b"SECONDBLOB!!" * 100            # 1200 bytes
DTB = struct.pack(">I", 0xD00DFEED) + b"DTBPAYLOAD" * 37  # fake-but-verbatim FDT


def align_up(value, align):
    return (value + align - 1) // align * align


def parse_header(img):
    """Independent v0 header parse: <8s10I then name/cmdline/id/extra."""
    (magic, kernel_size, kernel_addr, ramdisk_size, ramdisk_addr,
     second_size, second_addr, tags_addr, page_size, header_version,
     os_version) = struct.unpack_from("<8s10I", img, 0)
    return {
        "magic": magic,
        "kernel_size": kernel_size, "kernel_addr": kernel_addr,
        "ramdisk_size": ramdisk_size, "ramdisk_addr": ramdisk_addr,
        "second_size": second_size, "second_addr": second_addr,
        "tags_addr": tags_addr, "page_size": page_size,
        "header_version": header_version, "os_version": os_version,
        "name": img[48:64].split(b"\x00", 1)[0],
        "cmdline": img[64:576].split(b"\x00", 1)[0],
        "id": img[576:608],
        "extra_cmdline": img[608:1632].split(b"\x00", 1)[0],
    }


def expected_id(kernel_field, ramdisk, second=b""):
    """AOSP id, recomputed from scratch: SHA1(blob || le32(len)) x3,
    digest zero-padded to the 32-byte field."""
    sha = hashlib.sha1()
    for blob in (kernel_field, ramdisk, second):
        sha.update(blob)
        sha.update(struct.pack("<I", len(blob)))
    return sha.digest() + b"\x00" * 12


def section_blobs(img, hdr):
    """Slice the stored sections back out at page-aligned offsets."""
    page = hdr["page_size"]
    off = align_up(HEADER_SIZE, page)
    out = {}
    for name in ("kernel", "ramdisk", "second"):
        size = hdr[f"{name}_size"]
        out[name] = img[off:off + size] if size else b""
        if size:
            off += align_up(size, page)
    out["_total"] = off
    return out


class TestV0HeaderStock(unittest.TestCase):
    def test_stock_addrs_page_and_sizes(self):
        img = build_bootimg(KERNEL, RAMDISK)
        hdr = parse_header(img)
        self.assertEqual(hdr["magic"], b"ANDROID!")
        self.assertEqual(hdr["kernel_size"], len(KERNEL))
        self.assertEqual(hdr["kernel_addr"], STOCK_KERNEL_ADDR)
        self.assertEqual(hdr["ramdisk_size"], len(RAMDISK))
        self.assertEqual(hdr["ramdisk_addr"], STOCK_RAMDISK_ADDR)
        self.assertEqual(hdr["second_size"], 0)
        self.assertEqual(hdr["second_addr"], STOCK_SECOND_ADDR)
        self.assertEqual(hdr["tags_addr"], STOCK_TAGS_ADDR)
        self.assertEqual(hdr["page_size"], STOCK_PAGE)
        self.assertEqual(hdr["header_version"], 0)
        self.assertEqual(hdr["os_version"], STOCK_OS_VERSION)
        # Module defaults must agree with the stock literals above.
        self.assertEqual(mk.DEFAULT_PAGE_SIZE, STOCK_PAGE)
        self.assertEqual(mk.DEFAULT_KERNEL_ADDR, STOCK_KERNEL_ADDR)
        self.assertEqual(mk.DEFAULT_RAMDISK_ADDR, STOCK_RAMDISK_ADDR)
        self.assertEqual(mk.DEFAULT_SECOND_ADDR, STOCK_SECOND_ADDR)
        self.assertEqual(mk.DEFAULT_TAGS_ADDR, STOCK_TAGS_ADDR)
        self.assertEqual(mk.DEFAULT_OS_VERSION, STOCK_OS_VERSION)
        self.assertEqual(mk.HEADER_SIZE, HEADER_SIZE)
        self.assertEqual(mk.BOOT_MAGIC, b"ANDROID!")

    def test_roundtrip_layout_and_padding(self):
        img = build_bootimg(KERNEL, RAMDISK)
        hdr = parse_header(img)
        secs = section_blobs(img, hdr)
        self.assertEqual(secs["kernel"], KERNEL)
        self.assertEqual(secs["ramdisk"], RAMDISK)
        self.assertEqual(secs["second"], b"")
        expected_len = (align_up(HEADER_SIZE, STOCK_PAGE)
                        + align_up(len(KERNEL), STOCK_PAGE)
                        + align_up(len(RAMDISK), STOCK_PAGE))
        self.assertEqual(len(img), expected_len)
        self.assertEqual(secs["_total"], expected_len)
        # Header padding to one page, and inter-section padding, are zero.
        self.assertEqual(img[HEADER_SIZE:STOCK_PAGE],
                         b"\x00" * (STOCK_PAGE - HEADER_SIZE))
        k_end = STOCK_PAGE + len(KERNEL)
        self.assertEqual(img[k_end:STOCK_PAGE + align_up(len(KERNEL), STOCK_PAGE)],
                         b"\x00" * (align_up(len(KERNEL), STOCK_PAGE) - len(KERNEL)))

    def test_default_cmdline_stored(self):
        hdr = parse_header(build_bootimg(KERNEL, RAMDISK))
        self.assertEqual(hdr["cmdline"], STOCK_CMDLINE.encode())
        self.assertEqual(hdr["extra_cmdline"], b"")
        self.assertEqual(hdr["name"], b"")

    def test_custom_name_cmdline_and_second_roundtrip(self):
        cmdline = "console=tty0 androidboot.hardware=taimen"
        img = build_bootimg(KERNEL, RAMDISK, SECOND,
                            cmdline=cmdline, name="taimen")
        hdr = parse_header(img)
        secs = section_blobs(img, hdr)
        self.assertEqual(hdr["name"], b"taimen")
        self.assertEqual(hdr["cmdline"], cmdline.encode())
        self.assertEqual(hdr["second_size"], len(SECOND))
        self.assertEqual(secs["second"], SECOND)
        self.assertEqual(secs["kernel"], KERNEL)
        expected_len = (align_up(HEADER_SIZE, STOCK_PAGE)
                        + align_up(len(KERNEL), STOCK_PAGE)
                        + align_up(len(RAMDISK), STOCK_PAGE)
                        + align_up(len(SECOND), STOCK_PAGE))
        self.assertEqual(len(img), expected_len)

    def test_cmdline_spills_into_extra_cmdline(self):
        cmdline = "A" * 512 + "B" * 88
        hdr = parse_header(build_bootimg(KERNEL, RAMDISK, cmdline=cmdline))
        self.assertEqual(hdr["cmdline"], b"A" * 512)
        self.assertEqual(hdr["extra_cmdline"], b"B" * 88)

    def test_nondefault_power_of_two_page_drives_layout(self):
        img = build_bootimg(KERNEL, RAMDISK, page_size=2048)
        hdr = parse_header(img)
        secs = section_blobs(img, hdr)
        self.assertEqual(hdr["page_size"], 2048)
        self.assertEqual(secs["kernel"], KERNEL)
        self.assertEqual(secs["ramdisk"], RAMDISK)
        self.assertEqual(img[2048:2048 + len(KERNEL)], KERNEL)


class TestIdField(unittest.TestCase):
    def test_id_sha1_over_stored_fields_independent(self):
        img = build_bootimg(KERNEL, RAMDISK, SECOND)
        hdr = parse_header(img)
        self.assertEqual(hdr["id"], expected_id(KERNEL, RAMDISK, SECOND))
        self.assertEqual(len(hdr["id"]), 32)
        self.assertEqual(hdr["id"][20:], b"\x00" * 12)  # zero padding

    def test_id_covers_final_field_not_raw_kernel(self):
        stored = gzip.compress(KERNEL, compresslevel=9, mtime=0) + DTB
        img = build_bootimg(KERNEL, RAMDISK, compress="gzip", append_dtb=DTB)
        hdr = parse_header(img)
        self.assertEqual(hdr["id"], expected_id(stored, RAMDISK, b""))
        # Hashing the raw (pre-compression/DTB) kernel would be wrong.
        self.assertNotEqual(hdr["id"], expected_id(KERNEL, RAMDISK, b""))
        self.assertNotEqual(
            hdr["id"], expected_id(gzip.compress(KERNEL, compresslevel=9, mtime=0),
                                   RAMDISK, b""))

    def test_no_sha1_id_is_all_zero(self):
        hdr = parse_header(build_bootimg(KERNEL, RAMDISK, compute_id=False))
        self.assertEqual(hdr["id"], b"\x00" * 32)


class TestGzipCompression(unittest.TestCase):
    def test_gzip_deterministic_mtime_zero(self):
        img1 = build_bootimg(KERNEL, RAMDISK, compress="gzip")
        img2 = build_bootimg(KERNEL, RAMDISK, compress="gzip")
        self.assertEqual(img1, img2)  # byte-for-byte deterministic
        hdr = parse_header(img1)
        secs = section_blobs(img1, hdr)
        # Independent stdlib framing at level 9, mtime=0.
        expected = gzip.compress(KERNEL, compresslevel=9, mtime=0)
        self.assertEqual(hdr["kernel_size"], len(expected))
        self.assertEqual(secs["kernel"], expected)
        self.assertEqual(expected[4:8], b"\x00\x00\x00\x00")  # gzip mtime field
        self.assertNotEqual(secs["kernel"], KERNEL)
        self.assertEqual(gzip.decompress(secs["kernel"]), KERNEL)  # round-trip
        self.assertEqual(secs["ramdisk"], RAMDISK)  # ramdisk never compressed


class TestAppendDtb(unittest.TestCase):
    def test_dtb_appended_after_plain_kernel(self):
        img = build_bootimg(KERNEL, RAMDISK, append_dtb=DTB)
        hdr = parse_header(img)
        secs = section_blobs(img, hdr)
        self.assertEqual(hdr["kernel_size"], len(KERNEL) + len(DTB))
        self.assertEqual(secs["kernel"], KERNEL + DTB)
        # DTB sits immediately after the kernel bytes, inside kernel_size;
        # the ramdisk follows at the next page boundary (no own section).
        k_off = align_up(HEADER_SIZE, STOCK_PAGE)
        self.assertEqual(img[k_off + len(KERNEL):k_off + len(KERNEL) + len(DTB)], DTB)
        self.assertEqual(secs["ramdisk"], RAMDISK)
        self.assertEqual(len(img),
                         align_up(HEADER_SIZE, STOCK_PAGE)
                         + align_up(len(KERNEL) + len(DTB), STOCK_PAGE)
                         + align_up(len(RAMDISK), STOCK_PAGE))

    def test_dtb_appended_after_gzip_stream(self):
        img = build_bootimg(KERNEL, RAMDISK, compress="gzip", append_dtb=DTB)
        hdr = parse_header(img)
        secs = section_blobs(img, hdr)
        gz = gzip.compress(KERNEL, compresslevel=9, mtime=0)
        self.assertEqual(secs["kernel"], gz + DTB)
        self.assertEqual(hdr["kernel_size"], len(gz) + len(DTB))
        self.assertEqual(gzip.decompress(secs["kernel"][:-len(DTB)]), KERNEL)
        self.assertEqual(secs["kernel"][len(gz):], DTB)
        self.assertEqual(secs["ramdisk"], RAMDISK)


class TestPadTo(unittest.TestCase):
    def test_pad_to_exact(self):
        plain = build_bootimg(KERNEL, RAMDISK)
        target = align_up(len(plain), STOCK_PAGE) + 3 * STOCK_PAGE
        padded = build_bootimg(KERNEL, RAMDISK, pad_to=target)
        self.assertEqual(len(padded), target)
        self.assertEqual(padded[:len(plain)], plain)
        self.assertEqual(padded[len(plain):], b"\x00" * (target - len(plain)))

    def test_pad_to_natural_size_is_noop_and_smaller_rejected(self):
        plain = build_bootimg(KERNEL, RAMDISK)
        self.assertEqual(build_bootimg(KERNEL, RAMDISK, pad_to=len(plain)), plain)
        with self.assertRaises(ValueError):
            build_bootimg(KERNEL, RAMDISK, pad_to=len(plain) - 1)


class TestValidation(unittest.TestCase):
    def test_oversized_cmdline_value_error(self):
        for n in (1536, 1537, 4096):
            with self.subTest(cmdline_len=n):
                with self.assertRaisesRegex(ValueError, "cmdline"):
                    build_bootimg(KERNEL, RAMDISK, cmdline="A" * n)

    def test_cmdline_just_under_limit_accepted(self):
        cmdline = "A" * 1535  # 512 in cmdline field + 1023 in extra_cmdline
        hdr = parse_header(build_bootimg(KERNEL, RAMDISK, cmdline=cmdline))
        self.assertEqual(hdr["cmdline"] + hdr["extra_cmdline"],
                         cmdline.encode())

    def test_bad_page_size_value_error(self):
        for bad in (0, -4096, 1000, 2049, 4097):
            with self.subTest(page_size=bad):
                with self.assertRaisesRegex(ValueError, "page"):
                    build_bootimg(KERNEL, RAMDISK, page_size=bad)


def _lz4_available():
    try:
        return importlib.util.find_spec("lz4") is not None
    except (ImportError, ValueError):
        return False


class TestLz4Compression(unittest.TestCase):
    @unittest.skipUnless(_lz4_available(), "optional lz4 module not installed")
    def test_lz4_kernel_field_and_dtb(self):
        import lz4.frame

        img = build_bootimg(KERNEL, RAMDISK, compress="lz4", append_dtb=DTB)
        hdr = parse_header(img)
        secs = section_blobs(img, hdr)
        expected = lz4.frame.compress(KERNEL)
        self.assertEqual(secs["kernel"], expected + DTB)
        self.assertEqual(hdr["kernel_size"], len(expected) + len(DTB))
        self.assertEqual(lz4.frame.decompress(secs["kernel"][:-len(DTB)]), KERNEL)
        self.assertEqual(hdr["id"], expected_id(expected + DTB, RAMDISK, b""))

    @unittest.skipIf(_lz4_available(), "lz4 module installed")
    def test_lz4_absent_raises_import_error(self):
        with self.assertRaises(ImportError):
            build_bootimg(KERNEL, RAMDISK, compress="lz4")


if __name__ == "__main__":
    unittest.main(verbosity=2)
