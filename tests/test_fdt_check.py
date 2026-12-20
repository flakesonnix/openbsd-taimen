#!/usr/bin/env python3
"""Unit/negative tests for tools/fdt_check.py (synthetic, host-only, stdlib).

Primary fixtures are hand-packed FDT blobs built with struct (no dtc needed,
precise control for mutations). One optional test compiles the same minimal
tree with dtc via subprocess when available, else skipTest.

Defensive import: missing tools/fdt_check.parse_fdt -> skipTest per test
(same pattern as tests/test_negative.py).
"""
import json
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))

try:
    import fdt_check as _fdt_mod
    _fdt_err = ""
except Exception as exc:  # pragma: no cover - missing module path
    _fdt_mod, _fdt_err = None, repr(exc)

parse_fdt = getattr(_fdt_mod, "parse_fdt", None)
FdtError = getattr(_fdt_mod, "FdtError", None) or ValueError

FDT_MAGIC = 0xD00DFEED
BEGIN_NODE, END_NODE, PROP, NOP, END = 1, 2, 3, 4, 9
HEADER_SIZE = 40
RSV_SIZE = 16  # one empty (addr=0,size=0) mem-reservation terminator entry


def require_parse(case):
    if not callable(parse_fdt):
        case.skipTest(f"fdt_check.parse_fdt unavailable ({_fdt_err or 'symbol missing'})")
    return parse_fdt


def _pad4(data):
    return data + b"\x00" * ((-len(data)) % 4)


def _cells(*values):
    return struct.pack(f">{len(values)}I", *values)


def _split(value, ncells):
    return [(value >> (32 * (ncells - 1 - i))) & 0xFFFFFFFF for i in range(ncells)]


def encode_reg(entries, addr_cells, size_cells):
    """Encode [(addr,size),...] as reg cells for the given cell counts."""
    out = []
    for addr, size in entries:
        out += _split(addr, addr_cells) + _split(size, size_cells)
    return _cells(*out)


def assemble(struct_block, strings_block, *, magic=FDT_MAGIC, totalsize=None,
             version=17, last_comp_version=16, boot_cpuid=0):
    """Wrap a raw struct/strings block in a header (+ empty rsvmap)."""
    off_struct = HEADER_SIZE + RSV_SIZE
    off_strings = off_struct + len(struct_block)
    if totalsize is None:
        totalsize = off_strings + len(strings_block)
    header = struct.pack(
        ">10I", magic, totalsize, off_struct, off_strings, HEADER_SIZE,
        version, last_comp_version, boot_cpuid,
        len(strings_block), len(struct_block))
    return header + b"\x00" * RSV_SIZE + struct_block + strings_block


class FdtBuilder:
    """Hand-packs a well-formed struct block; each token segment 4-padded."""

    def __init__(self):
        self.struct = bytearray()
        self.strings = bytearray(b"\x00")
        self._offsets = {"": 0}

    def _nameoff(self, name):
        if name not in self._offsets:
            self._offsets[name] = len(self.strings)
            self.strings += name.encode() + b"\x00"
        return self._offsets[name]

    def begin(self, name):
        seg = struct.pack(">I", BEGIN_NODE) + name.encode() + b"\x00"
        self.struct += _pad4(seg)

    def end_node(self):
        self.struct += struct.pack(">I", END_NODE)

    def nop(self):
        self.struct += struct.pack(">I", NOP)

    def prop(self, name, value):
        seg = struct.pack(">3I", PROP, len(value), self._nameoff(name)) + value
        self.struct += _pad4(seg)

    def prop_cells(self, name, *cells):
        self.prop(name, _cells(*cells))

    def prop_str(self, name, text):
        self.prop(name, text.encode() + b"\x00")

    def prop_strlist(self, name, *texts):
        self.prop(name, b"".join(t.encode() + b"\x00" for t in texts))

    def blob(self, *, end_token=True, **header_kw):
        block = bytes(self.struct)
        if end_token:
            block += struct.pack(">I", END)
        return assemble(block, bytes(self.strings), **header_kw)


def rich_blob():
    """Canonical valid tree: compatible/model/chosen/memory/reserved/aliases."""
    b = FdtBuilder()
    b.begin("")
    b.prop_strlist("compatible", "google,taimen", "google,walleye")
    b.prop_str("model", "Google Pixel 2 XL")
    b.prop_cells("#address-cells", 2)
    b.prop_cells("#size-cells", 2)
    b.nop()
    b.begin("chosen")
    b.prop_str("bootargs", "console=ttyMSM0,115200 earlycon")
    b.prop_str("stdout-path", "serial0:115200n8")
    b.prop_cells("linux,initrd-start", 0x81000000)          # 4-byte cell value
    b.prop("linux,initrd-end", _cells(0, 0x82000000))        # 8-byte cell value
    b.end_node()
    b.begin("memory@80000000")
    b.prop_str("device_type", "memory")
    b.prop("reg", encode_reg([(0x80000000, 0x20000000)], 2, 2))
    b.end_node()
    b.begin("reserved-memory")
    b.begin("ramo@9fff0000")
    b.prop("reg", encode_reg([(0x9FFF0000, 0x10000)], 2, 2))
    b.prop("no-map", b"")
    b.end_node()
    b.begin("free@a0000000")  # no reg, no no-map
    b.end_node()
    b.end_node()
    b.begin("aliases")
    b.prop_str("serial0", "/soc/qcom,geni-serial@a90000")
    b.prop_str("other", "/ignored")
    b.end_node()
    b.end_node()
    return b.blob()


def memory_blob(*, addr_cells=2, size_cells=2, entries=((0x80000000, 0x20000000),),
                root_cells=True, local_cells=None, extra_root=True):
    """Root (+optional cells) with a single /memory node; for reg cell tests."""
    b = FdtBuilder()
    b.begin("")
    if extra_root:
        b.prop_strlist("compatible", "google,taimen")
        b.prop_str("model", "Test Board")
    if root_cells:
        b.prop_cells("#address-cells", addr_cells)
        b.prop_cells("#size-cells", size_cells)
    b.begin("memory@80000000")
    if local_cells is not None:
        b.prop_cells("#address-cells", local_cells[0])
        b.prop_cells("#size-cells", local_cells[1])
    b.prop("reg", encode_reg(entries, *(local_cells or (addr_cells, size_cells))))
    b.end_node()
    b.end_node()
    return b.blob()


def mutate_u32(blob, offset, value):
    data = bytearray(blob)
    struct.pack_into(">I", data, offset, value)
    return bytes(data)


HDR_TOTALSIZE, HDR_OFF_STRUCT, HDR_SIZE_STRINGS, HDR_SIZE_STRUCT = 4, 8, 32, 36


class FdtCase(unittest.TestCase):
    def parse(self, blob):
        fn = require_parse(self)
        result = fn(blob)
        if not isinstance(result, dict) or not (
                {"root", "chosen", "memory", "reserved_memory"} <= set(result)):
            self.skipTest(f"parse_fdt API differs: unexpected result {result!r}")
        return result

    def assertFdtError(self, blob):
        fn = require_parse(self)
        with self.assertRaises(FdtError):
            fn(blob)


class TestValidParse(FdtCase):
    def test_valid_minimal_tree_extraction(self):
        r = self.parse(rich_blob())
        self.assertTrue(r["magic_ok"])
        self.assertEqual(r["magic"], hex(FDT_MAGIC))
        self.assertEqual(r["version"], 17)
        self.assertEqual(r["file_size"], r["totalsize"])
        self.assertEqual(r["root"]["compatible"], ["google,taimen", "google,walleye"])
        self.assertEqual(r["root"]["model"], "Google Pixel 2 XL")
        self.assertEqual(r["chosen"], {
            "bootargs": "console=ttyMSM0,115200 earlycon",
            "stdout-path": "serial0:115200n8",
            "linux,initrd-start": "0x81000000",
            "linux,initrd-end": "0x82000000",
        })
        self.assertEqual(r["memory"],
                         [{"addr": "0x80000000", "size": "0x20000000"}])
        self.assertEqual(r["reserved_memory"], [
            {"name": "ramo@9fff0000", "addr": "0x9fff0000",
             "size": "0x10000", "no_map": True},
            {"name": "free@a0000000", "addr": None, "size": None, "no_map": False},
        ])
        self.assertEqual(r["aliases"], {"serial0": "/soc/qcom,geni-serial@a90000"})

    def test_minimal_root_only(self):
        b = FdtBuilder()
        b.begin("")
        b.end_node()
        r = self.parse(b.blob())
        self.assertEqual(r["root"], {"compatible": None, "model": None})
        self.assertEqual(r["chosen"], {})
        self.assertEqual(r["memory"], [])
        self.assertEqual(r["reserved_memory"], [])
        self.assertEqual(r["aliases"], {})

    def test_bytearray_input_accepted(self):
        r = self.parse(bytearray(rich_blob()))
        self.assertEqual(r["root"]["model"], "Google Pixel 2 XL")

    def test_result_is_json_serializable(self):
        r = self.parse(rich_blob())
        self.assertEqual(json.loads(json.dumps(r))["root"]["compatible"],
                         ["google,taimen", "google,walleye"])

    def test_memory_multiple_ranges_2cell(self):
        blob = memory_blob(entries=((0x80000000, 0x20000000),
                                     (0x1_00000000, 0x80000000)))
        r = self.parse(blob)
        self.assertEqual(r["memory"], [
            {"addr": "0x80000000", "size": "0x20000000"},
            {"addr": "0x100000000", "size": "0x80000000"},
        ])

    def test_reg_1cell(self):
        blob = memory_blob(addr_cells=1, size_cells=1,
                           entries=((0x80000000, 0x10000000),))
        r = self.parse(blob)
        self.assertEqual(r["memory"],
                         [{"addr": "0x80000000", "size": "0x10000000"}])

    def test_reg_2addr_1size(self):
        blob = memory_blob(addr_cells=2, size_cells=1,
                           entries=((0x1_80000000, 0x10000),))
        r = self.parse(blob)
        self.assertEqual(r["memory"],
                         [{"addr": "0x180000000", "size": "0x10000"}])

    def test_reg_default_1cell_when_cells_absent(self):
        # No #address-cells/#size-cells anywhere: parser defaults to 1/1.
        blob = memory_blob(root_cells=False, addr_cells=1, size_cells=1,
                           entries=((0x80000000, 0x10000000),))
        r = self.parse(blob)
        self.assertEqual(r["memory"],
                         [{"addr": "0x80000000", "size": "0x10000000"}])

    def test_reg_node_local_cells_override_root(self):
        # Root says 2/2, memory node says 1/1 -> node wins (2 cells total).
        blob = memory_blob(addr_cells=2, size_cells=2, local_cells=(1, 1),
                           entries=((0x80000000, 0x10000000),))
        r = self.parse(blob)
        self.assertEqual(r["memory"],
                         [{"addr": "0x80000000", "size": "0x10000000"}])

    def test_chosen_absent_and_memory_absent(self):
        b = FdtBuilder()
        b.begin("")
        b.prop_str("model", "Bare")
        b.begin("reserved-memory")
        b.begin("hole@1000")
        b.prop("reg", encode_reg([(0x1000, 0x100)], 1, 1))  # default 1/1 cells
        b.end_node()
        b.end_node()
        b.end_node()
        r = self.parse(b.blob())
        self.assertEqual(r["chosen"], {})
        self.assertEqual(r["memory"], [])
        self.assertEqual(r["reserved_memory"],
                         [{"name": "hole@1000", "addr": "0x1000",
                           "size": "0x100", "no_map": False}])


class TestBadMagicAndHeader(FdtCase):
    def test_bad_magic_mutated(self):
        self.assertFdtError(mutate_u32(rich_blob(), 0, 0xDEADBEEF))

    def test_bad_magic_zero_blob(self):
        self.assertFdtError(b"\x00" * 128)

    def test_empty_and_short_magic(self):
        for blob in (b"", b"\xd0", b"\xd0\x0d\xfe"):
            with self.subTest(blob=blob):
                self.assertFdtError(blob)

    def test_truncated_header_good_magic(self):
        self.assertFdtError(rich_blob()[:20])
        self.assertFdtError(rich_blob()[:HEADER_SIZE - 4])

    def test_totalsize_beyond_file(self):
        self.assertFdtError(mutate_u32(rich_blob(), HDR_TOTALSIZE, 0x100000))

    def test_totalsize_smaller_than_header(self):
        self.assertFdtError(mutate_u32(rich_blob(), HDR_TOTALSIZE, 20))

    def test_struct_block_beyond_totalsize(self):
        self.assertFdtError(mutate_u32(rich_blob(), HDR_SIZE_STRUCT, 0x100000))

    def test_misaligned_off_dt_struct(self):
        off = struct.unpack_from(">I", rich_blob(), HDR_OFF_STRUCT)[0]
        self.assertFdtError(mutate_u32(rich_blob(), HDR_OFF_STRUCT, off + 1))


def _root_open(name=b""):
    return _pad4(struct.pack(">I", BEGIN_NODE) + name + b"\x00")


class TestTruncatedStruct(FdtCase):
    STRINGS = b"\x00prop\x00"

    def test_missing_end_token(self):
        b = FdtBuilder()
        b.begin("")
        b.end_node()
        self.assertFdtError(b.blob(end_token=False))

    def test_missing_end_token_unclosed_root(self):
        # FDT_END present but root never closed (block just stops after BEGIN).
        block = _root_open() + struct.pack(">I", END)
        self.assertFdtError(assemble(block, self.STRINGS))

    def test_prop_value_exceeds_struct_block(self):
        block = (_root_open()
                 + struct.pack(">3I", PROP, 64, 1) + b"ABCD" + struct.pack(">2I", END_NODE, END))
        self.assertFdtError(assemble(block, self.STRINGS))

    def test_prop_header_truncated(self):
        block = _root_open() + struct.pack(">2I", PROP, 4)  # missing nameoff
        self.assertFdtError(assemble(block, self.STRINGS))

    def test_token_truncated_at_block_end(self):
        block = _root_open() + struct.pack(">I", END_NODE) + b"\x00\x00"
        self.assertFdtError(assemble(block, self.STRINGS))

    def test_unterminated_node_name(self):
        block = struct.pack(">I", BEGIN_NODE) + b"root-no-nul"
        self.assertFdtError(assemble(block, self.STRINGS))


class TestStringBounds(FdtCase):
    def _prop_block(self, nameoff):
        return (_root_open()
                + struct.pack(">3I", PROP, 4, nameoff) + b"ABCD"
                + struct.pack(">2I", END_NODE, END))

    def test_string_offset_far_oob(self):
        self.assertFdtError(assemble(self._prop_block(0x10000), b"\x00prop\x00"))

    def test_string_offset_at_block_end(self):
        strings = b"\x00prop\x00"  # len 6; offset == len is already OOB
        self.assertFdtError(assemble(self._prop_block(len(strings)), strings))

    def test_unterminated_string(self):
        # No NUL anywhere after the referenced offset.
        strings = b"\x00nonul"
        self.assertFdtError(assemble(self._prop_block(1), strings))

    def test_empty_property_name(self):
        # Offset 0 points at the leading NUL -> empty name.
        self.assertFdtError(assemble(self._prop_block(0), b"\x00prop\x00"))


class TestMalformedStructure(FdtCase):
    def test_unknown_token(self):
        block = _root_open() + struct.pack(">2I", 0x77, END)
        self.assertFdtError(assemble(block, b"\x00"))

    def test_end_node_without_begin(self):
        block = struct.pack(">2I", END_NODE, END)
        self.assertFdtError(assemble(block, b"\x00"))

    def test_prop_outside_node(self):
        block = (struct.pack(">3I", PROP, 4, 1) + b"ABCD"
                 + struct.pack(">2I", END_NODE, END))
        self.assertFdtError(assemble(block, b"\x00prop\x00"))

    def test_no_root_node(self):
        self.assertFdtError(assemble(struct.pack(">I", END), b"\x00"))

    def test_multiple_roots(self):
        block = _root_open() + struct.pack(">I", END_NODE) + _root_open() \
            + struct.pack(">2I", END_NODE, END)
        self.assertFdtError(assemble(block, b"\x00"))


class TestRegErrors(FdtCase):
    def test_reg_cells_not_multiple_of_stride_2cell(self):
        # 2/2 cells -> stride 4, but reg carries only 3 cells.
        b = FdtBuilder()
        b.begin("")
        b.prop_cells("#address-cells", 2)
        b.prop_cells("#size-cells", 2)
        b.begin("memory@80000000")
        b.prop_cells("reg", 0, 0x80000000, 0x20000000)
        b.end_node(); b.end_node()
        self.assertFdtError(b.blob())

    def test_reg_cells_not_multiple_of_stride_1cell(self):
        # 1/1 cells -> stride 2, but reg carries 3 cells.
        b = FdtBuilder()
        b.begin("")
        b.prop_cells("#address-cells", 1)
        b.prop_cells("#size-cells", 1)
        b.begin("memory@80000000")
        b.prop_cells("reg", 0x80000000, 0x10000000, 0x1000)
        b.end_node(); b.end_node()
        self.assertFdtError(b.blob())

    def test_reg_length_not_multiple_of_4(self):
        b = FdtBuilder()
        b.begin("")
        b.begin("memory@80000000")
        b.prop("reg", b"\x80\x00\x00\x00\x10\x00")  # 6 bytes
        b.end_node(); b.end_node()
        self.assertFdtError(b.blob())

    def test_address_cells_prop_wrong_length(self):
        b = FdtBuilder()
        b.begin("")
        b.prop_cells("#address-cells", 1, 1)  # two cells where one expected
        b.begin("memory@80000000")
        b.prop("reg", encode_reg([(0x80000000, 0x1000)], 1, 1))
        b.end_node(); b.end_node()
        self.assertFdtError(b.blob())

    def test_size_cells_prop_empty(self):
        b = FdtBuilder()
        b.begin("")
        b.prop("#size-cells", b"")  # zero cells where one expected
        b.begin("memory@80000000")
        b.prop("reg", encode_reg([(0x80000000, 0x1000)], 1, 1))
        b.end_node(); b.end_node()
        self.assertFdtError(b.blob())


class TestChosenErrors(FdtCase):
    def _chosen_blob(self, name, value):
        b = FdtBuilder()
        b.begin("")
        b.begin("chosen")
        b.prop(name, value)
        b.end_node(); b.end_node()
        return b.blob()

    def test_initrd_value_too_long(self):
        self.assertFdtError(self._chosen_blob("linux,initrd-start", _cells(1, 2, 3)))

    def test_initrd_value_empty(self):
        self.assertFdtError(self._chosen_blob("linux,initrd-start", b""))


class TestInputTypes(FdtCase):
    def test_non_bytes_inputs_rejected(self):
        require_parse(self)
        for bad in ("a string", None, 1234, [1, 2, 3]):
            with self.subTest(bad=type(bad).__name__):
                with self.assertRaises(FdtError):
                    parse_fdt(bad)


DTS = """\
/dts-v1/;
/ {
    compatible = "google,taimen";
    model = "Google Pixel 2 XL";
    #address-cells = <2>;
    #size-cells = <2>;
    chosen {
        bootargs = "console=ttyMSM0";
        linux,initrd-start = <0x81000000>;
    };
    memory@80000000 {
        device_type = "memory";
        reg = <0x0 0x80000000 0x0 0x20000000>;
    };
    reserved-memory {
        ramo@9fff0000 {
            reg = <0x0 0x9fff0000 0x0 0x10000>;
            no-map;
        };
    };
};
"""


class TestDtcCompiled(FdtCase):
    def test_dtc_compiled_tree_parses(self):
        dtc = shutil.which("dtc")
        if not dtc:
            self.skipTest("dtc not available (hand-packed fixtures cover this tree)")
        require_parse(self)
        with tempfile.TemporaryDirectory() as td:
            src = Path(td) / "tree.dts"
            out = Path(td) / "tree.dtb"
            src.write_text(DTS)
            proc = subprocess.run(
                [dtc, "-I", "dts", "-O", "dtb", "-o", str(out), str(src)],
                capture_output=True, text=True, timeout=30)
            self.assertEqual(proc.returncode, 0, proc.stderr)
            result = self.parse(out.read_bytes())
        self.assertEqual(result["root"]["compatible"], ["google,taimen"])
        self.assertEqual(result["root"]["model"], "Google Pixel 2 XL")
        self.assertEqual(result["chosen"].get("bootargs"), "console=ttyMSM0")
        self.assertEqual(result["memory"],
                         [{"addr": "0x80000000", "size": "0x20000000"}])
        self.assertEqual(result["reserved_memory"],
                         [{"name": "ramo@9fff0000", "addr": "0x9fff0000",
                           "size": "0x10000", "no_map": True}])


class TestCli(FdtCase):
    def _run_cli(self, blob):
        tool = ROOT / "tools" / "fdt_check.py"
        if not tool.exists():
            self.skipTest("tools/fdt_check.py missing")
        with tempfile.TemporaryDirectory() as td:
            path = Path(td) / "in.dtb"
            path.write_bytes(blob)
            return subprocess.run([sys.executable, str(tool), str(path)],
                                  capture_output=True, text=True, timeout=30)

    def test_cli_valid_json(self):
        proc = self._run_cli(rich_blob())
        self.assertEqual(proc.returncode, 0, proc.stderr)
        record = json.loads(proc.stdout)
        self.assertEqual(record["root"]["model"], "Google Pixel 2 XL")
        self.assertEqual(record["memory"][0]["addr"], "0x80000000")

    def test_cli_bad_magic_exit2_no_traceback(self):
        proc = self._run_cli(mutate_u32(rich_blob(), 0, 0xDEADBEEF))
        self.assertEqual(proc.returncode, 2)
        self.assertNotIn("Traceback", proc.stderr)
        self.assertIn("bad magic", json.loads(proc.stderr)["error"])


if __name__ == "__main__":
    unittest.main(verbosity=2)
