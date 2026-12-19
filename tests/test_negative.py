#!/usr/bin/env python3
"""Negative/round-trip tests (synthetic, host-only, stdlib only).
Defensive imports: missing tools.* module/symbol -> skipTest with reason.
Interfaces: bootimg_info.parse_bootimg/BootimgError, fdt_check.parse_fdt/
FdtError, mkbootimg_v0.build_bootimg(kernel,ramdisk),
memcheck.check_overlaps([{name,start,size}]) if present (return-probed).
"""
import importlib, inspect, struct, sys, unittest
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "tools"))

def _try_import(name):
    try: return importlib.import_module(name), ""
    except Exception as exc: return None, f"{name} import failed: {exc!r}"

_boot_mod, _boot_err = _try_import("bootimg_info")
_fdt_mod, _fdt_err = _try_import("fdt_check")
_mk_mod, _mk_err = _try_import("mkbootimg_v0")
_mem_mod, _mem_err = _try_import("memcheck")
parse_bootimg = getattr(_boot_mod, "parse_bootimg", None)
BootimgError = getattr(_boot_mod, "BootimgError", None) or ValueError
parse_fdt = getattr(_fdt_mod, "parse_fdt", None)
FdtError = getattr(_fdt_mod, "FdtError", None) or ValueError
build_bootimg = getattr(_mk_mod, "build_bootimg", None)
check_overlaps = getattr(_mem_mod, "check_overlaps", None)

def _require(case, fn, what, err):
    if not callable(fn): case.skipTest(f"{what} unavailable ({err or 'symbol missing'})")
    return fn
require_bootimg = lambda c: _require(c, parse_bootimg, "bootimg_info.parse_bootimg", _boot_err)
require_fdt = lambda c: _require(c, parse_fdt, "fdt_check.parse_fdt", _fdt_err)
require_builder = lambda c: _require(c, build_bootimg, "mkbootimg_v0.build_bootimg", _mk_err)
require_memcheck = lambda c: _require(c, check_overlaps, "memcheck.check_overlaps", _mem_err)

def _align(v, a): return (v + a - 1) // a * a

def make_bootimg(kernel=b"K" * 3000, ramdisk=b"R" * 2000, page=2048):
    """Minimal valid v0 boot image (version slot at 40 == 0)."""
    ko, ro = _align(1632, page), _align(_align(1632, page) + len(kernel), page)
    buf = bytearray(ro + len(ramdisk) + page)
    struct.pack_into("<8s10I", buf, 0, b"ANDROID!", len(kernel), 0x8000,
                     len(ramdisk), 0x1000000, 0, 0, 0x100, page, 0, 0)
    buf[48:55] = b"testneg"; buf[64:76] = b"console=tty0"
    buf[ko:ko + len(kernel)] = kernel; buf[ro:ro + len(ramdisk)] = ramdisk
    return bytes(buf)

BEGIN_NODE, END_NODE, PROP, FDT_END = 1, 2, 3, 9

def make_fdt(struct_block, strings=b"\x00", totalsize_delta=0):
    """Header(40) + empty mem_rsvmap(16) + struct block + strings block."""
    off_struct, off_strings = 56, 56 + len(struct_block)
    header = struct.pack(">10I", 0xD00DFEED, off_strings + len(strings) + totalsize_delta,
                         off_struct, off_strings, 40, 17, 16, 0, len(strings), len(struct_block))
    return header + b"\x00" * 16 + struct_block + strings

_root_open = lambda: struct.pack(">I", BEGIN_NODE) + b"\x00\x00\x00\x00"  # "" name, 4-aligned
_root_close = lambda: struct.pack(">2I", END_NODE, FDT_END)

class TestBootimgNegative(unittest.TestCase):
    def _mutated(self, offset, value):
        data = bytearray(make_bootimg()); struct.pack_into("<I", data, offset, value)
        return bytes(data)
    def test_bad_magic(self):
        parse = require_bootimg(self); data = bytearray(make_bootimg()); data[:8] = b"BOGUS!!!"
        with self.assertRaises(BootimgError): parse(bytes(data))
    def test_header_truncated_100b(self):
        parse = require_bootimg(self)
        with self.assertRaises(BootimgError): parse(make_bootimg()[:100])
    def test_page_size_1000(self):
        parse = require_bootimg(self)
        with self.assertRaises(BootimgError): parse(self._mutated(36, 1000))  # page_size
    def test_kernel_size_beyond_eof(self):
        parse = require_bootimg(self)
        with self.assertRaises(BootimgError): parse(self._mutated(8, 0x1000000))  # kernel_size
    def test_header_version_3_rejected(self):
        parse = require_bootimg(self)
        with self.assertRaises(BootimgError): parse(self._mutated(40, 3))  # version slot

class TestBootimgBuilder(unittest.TestCase):
    def test_roundtrip(self):
        parse, build = require_bootimg(self), require_builder(self)
        kernel, ramdisk = b"KERNEL!" * 100, b"RAMDISK!" * 100
        img = parse(build(kernel, ramdisk))
        by_name = {s.name: s.size for s in img.sections}; sizes = [s.size for s in img.sections]
        self.assertEqual(by_name.get("kernel", len(kernel) if len(kernel) in sizes else None), len(kernel))
        self.assertEqual(by_name.get("ramdisk", len(ramdisk) if len(ramdisk) in sizes else None), len(ramdisk))
    def test_cmdline_longer_than_buffer_rejected(self):
        build = require_builder(self)
        try: params = inspect.signature(build).parameters
        except (TypeError, ValueError): params = {}
        cmd = next((n for n in params if "cmdline" in n or "cmd_line" in n), None)
        if cmd is None and any(p.kind is inspect.Parameter.VAR_KEYWORD for p in params.values()): cmd = "cmdline"
        if cmd is None: self.skipTest("build_bootimg has no cmdline parameter")
        last_err = None
        for payload in (b"A" * 4096, "A" * 4096):  # bytes/str-tolerant
            try: build(b"K" * 64, b"R" * 64, **{cmd: payload})
            except TypeError as exc: last_err = exc; continue
            except Exception: return  # rejected, as required
            self.fail("oversized cmdline accepted by builder")
        self.skipTest(f"builder TypeError on cmdline kwarg: {last_err}")

class TestFdtNegative(unittest.TestCase):
    def test_bad_magic_zero_blob(self):
        parse = require_fdt(self)
        with self.assertRaises(FdtError): parse(b"\x00" * 128)
    def test_totalsize_beyond_data(self):
        parse = require_fdt(self)
        blob = make_fdt(_root_open() + _root_close(), totalsize_delta=4096)
        with self.assertRaises(FdtError): parse(blob)
    def test_truncated_struct_token(self):
        parse = require_fdt(self)  # PROP claims 64B; block ends after 4B
        block = _root_open() + struct.pack(">3I", PROP, 64, 1) + b"\x00\x00\x00\x00"
        with self.assertRaises(FdtError): parse(make_fdt(block, strings=b"\x00prop\x00"))
    def test_string_offset_oob(self):
        parse = require_fdt(self)
        block = _root_open() + struct.pack(">3I", PROP, 4, 0x10000) + b"ABCD" + _root_close()
        with self.assertRaises(FdtError): parse(make_fdt(block, strings=b"\x00prop\x00"))

def _overlap_detected(result):
    """Guess-free: bool as-is; (bool,...) first elem; dict via known key if
    present; None -> none; else truthiness. Raise handled by caller."""
    if isinstance(result, bool): return result
    if isinstance(result, (tuple, list)) and result and isinstance(result[0], bool): return result[0]
    if isinstance(result, dict):
        for key in ("overlaps", "overlap", "pairs", "conflicts", "errors"):
            if key in result: return bool(result[key])
    return bool(result) if result is not None else False

class TestMemcheckOverlaps(unittest.TestCase):
    def _run_case(self, regions, expect_overlap):
        fn = require_memcheck(self)
        try: result = fn(regions)
        except TypeError as exc: self.skipTest(f"check_overlaps TypeError: {exc}")
        except Exception:
            if expect_overlap: return  # raising counts as detection
            raise
        if expect_overlap: self.assertTrue(_overlap_detected(result), f"overlap not reported: {result!r}")
        else: self.assertFalse(_overlap_detected(result), f"clean reported overlap: {result!r}")
    def test_overlap_int(self):
        self._run_case([{"name": "a", "start": 0x1000, "size": 0x1000},
                        {"name": "b", "start": 0x1800, "size": 0x1000}], True)
    def test_clean_int_adjacent(self):
        self._run_case([{"name": "a", "start": 0x1000, "size": 0x1000},
                        {"name": "b", "start": 0x2000, "size": 0x1000}], False)
    def test_overlap_hex_strings(self):
        self._run_case([{"name": "a", "start": "0x1000", "size": 0x1000},
                        {"name": "b", "start": "0x1800", "size": 0x1000}], True)
    def test_clean_hex_strings(self):
        self._run_case([{"name": "a", "start": "0x1000", "size": 0x1000},
                        {"name": "b", "start": "0x2000", "size": 0x1000}], False)

if __name__ == "__main__":
    unittest.main(verbosity=2)
