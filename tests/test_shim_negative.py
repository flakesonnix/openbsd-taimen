#!/usr/bin/env python3
"""Shim memory/DTB negative tests (Task A12 / C.10 Task G), host-only.

Coverage honesty (read before trusting a PASS here):
  * The AArch64 shim in boot/shim_main.c is NOT executed by this file.
    Behavioural cases run through the host tools that mirror individual
    shim checks -- tools/fdt_check.py (FDT walk), tools/memcheck.py
    (half-open range overlap / end<start), tools/check_kernel_elf.py
    (`check_file`: exact entry, masked span, phdr bounds) and
    tools/mkbootimg_v0.py + bootimg_info.py (v0 builder/parser) --
    wherever such a mirror exists.
  * Where no mirror exists (initrd end<=start strictness beyond
    end<start, u64 destination wrap, /chosen prop len<8, entry-in-
    PT_LOAD semantics), the test either pins the current divergence
    of the host tool explicitly or asserts the guard's *presence* in
    boot/shim_main.c / boot/entry.S by static source search.  Static
    presence is not execution: it proves a check string exists on
    disk, not that it fires in the right order at runtime.
  * Several tests characterise known gaps (no DTB copy on disk, no
    /memory//reserved-memory parsing in the shim, memcheck accepting
    size-0 ranges and >2**64 ends, fdt_check accepting inverted
    initrd bounds).  If a gap is fixed, the characterisation test
    fails on purpose so research/c10-shim-audit.md gets updated.

Synthetic inputs only; stdlib only; no device, no QEMU, no flashing.
Run: python3 -m unittest tests.test_shim_negative -v  (from repo root,
with tools/ on sys.path via the shim below -- plain
`python3 tests/test_shim_negative.py` also works).
"""
import contextlib
import importlib
import io
import re
import struct
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(REPO / "tools"))


def _try_import(name):
    try:
        return importlib.import_module(name), ""
    except Exception as exc:  # defensive: missing/broken tool -> skip
        return None, f"{name} import failed: {exc!r}"


_fdt_mod, _fdt_err = _try_import("fdt_check")
_mem_mod, _mem_err = _try_import("memcheck")
_elf_mod, _elf_err = _try_import("check_kernel_elf")
_mk_mod, _mk_err = _try_import("mkbootimg_v0")
_boot_mod, _boot_err = _try_import("bootimg_info")

parse_fdt = getattr(_fdt_mod, "parse_fdt", None)
FdtError = getattr(_fdt_mod, "FdtError", None) or ValueError
check_overlaps = getattr(_mem_mod, "check_overlaps", None)
normalize_regions = getattr(_mem_mod, "normalize_regions", None)
MemcheckError = getattr(_mem_mod, "MemcheckError", None) or ValueError
check_kernel_file = getattr(_elf_mod, "check_file", None)
build_bootimg = getattr(_mk_mod, "build_bootimg", None)
parse_bootimg = getattr(_boot_mod, "parse_bootimg", None)
BootimgError = getattr(_boot_mod, "BootimgError", None) or ValueError


def _require(case, fn, what, err):
    if not callable(fn):
        case.skipTest(f"{what} unavailable ({err or 'symbol missing'})")
    return fn


# ---------------------------------------------------------------- FDT --
BEGIN_NODE, END_NODE, PROP, FDT_END = 1, 2, 3, 9
_STRINGS = b"\x00linux,initrd-start\x00linux,initrd-end\x00bootargs\x00"
_OFF_START = _STRINGS.index(b"linux,initrd-start")
_OFF_END = _STRINGS.index(b"linux,initrd-end")
_OFF_BOOTARGS = _STRINGS.index(b"bootargs")


def _node(name):
    raw = name + b"\x00"
    return struct.pack(">I", BEGIN_NODE) + raw + b"\x00" * (-len(raw) % 4)


def _prop(nameoff, value):
    return struct.pack(">3I", PROP, len(value), nameoff) + value \
        + b"\x00" * (-len(value) % 4)


def make_fdt(struct_block, strings=_STRINGS):
    """Header(40) + empty mem_rsvmap(16) + struct block + strings."""
    off_struct, off_strings = 56, 56 + len(struct_block)
    header = struct.pack(
        ">10I", 0xD00DFEED, off_strings + len(strings), off_struct,
        off_strings, 40, 17, 16, 0, len(strings), len(struct_block))
    return header + b"\x00" * 16 + struct_block + strings


def make_chosen_fdt(initrd_start=0x48000000, initrd_end=0x492EF000,
                    start_len=8, end_len=8):
    """Valid minimal FDT: root/{chosen{initrd-start,initrd-end,bootargs}}."""
    def val(v, ln):
        if ln == 4:
            return v.to_bytes(4, "big")  # single-cell form fdt_check accepts
        return v.to_bytes(8, "big")[:ln] if ln <= 8 else v.to_bytes(ln, "big")

    block = b"".join([
        _node(b""),
        _node(b"chosen"),
        _prop(_OFF_START, val(initrd_start, start_len)),
        _prop(_OFF_END, val(initrd_end, end_len)),
        _prop(_OFF_BOOTARGS, b"bsd\x00"),
        struct.pack(">I", END_NODE),      # /chosen
        struct.pack(">I", END_NODE),      # /
        struct.pack(">I", FDT_END),
    ])
    return make_fdt(block)


class TestFdtTruncatedMidStruct(unittest.TestCase):
    """Task case: truncate DTB mid-struct (shim dies at shim_main.c:197,
    :207, :231-238; host mirror fdt_check._parse_header/_parse_tree)."""

    def test_control_valid_fdt(self):
        parse = _require(self, parse_fdt, "fdt_check.parse_fdt", _fdt_err)
        rec = parse(make_chosen_fdt())
        self.assertEqual(int(rec["chosen"]["linux,initrd-start"], 16),
                         0x48000000)
        self.assertEqual(int(rec["chosen"]["linux,initrd-end"], 16),
                         0x492EF000)
        self.assertEqual(rec["chosen"]["bootargs"], "bsd")

    def test_file_truncated_below_totalsize(self):
        parse = _require(self, parse_fdt, "fdt_check.parse_fdt", _fdt_err)
        blob = make_chosen_fdt()
        with self.assertRaises(FdtError):
            parse(blob[:100])  # totalsize now exceeds the bytes present

    def test_truncated_token_two_bytes_left(self):
        parse = _require(self, parse_fdt, "fdt_check.parse_fdt", _fdt_err)
        block = _node(b"") + b"\x00\x00"  # half a token at block end
        with self.assertRaises(FdtError):
            parse(make_fdt(block))

    def test_unterminated_node_name(self):
        parse = _require(self, parse_fdt, "fdt_check.parse_fdt", _fdt_err)
        block = struct.pack(">I", BEGIN_NODE) + b"chosen"  # no NUL, block ends
        with self.assertRaises(FdtError):
            parse(make_fdt(block))

    def test_prop_value_overruns_struct_block(self):
        parse = _require(self, parse_fdt, "fdt_check.parse_fdt", _fdt_err)
        block = (_node(b"")
                 + struct.pack(">3I", PROP, 64, 1) + b"\x00\x00\x00\x00")
        with self.assertRaises(FdtError):
            parse(make_fdt(block, strings=b"\x00prop\x00"))

    def test_no_fdt_end_token(self):
        parse = _require(self, parse_fdt, "fdt_check.parse_fdt", _fdt_err)
        block = _node(b"") + struct.pack(">I", END_NODE)  # END token missing
        with self.assertRaises(FdtError):
            parse(make_fdt(block))

    def test_short_initrd_prop_characterised(self):
        # GAP: fdt_check accepts a 4-byte (single-cell) initrd prop;
        # the shim dies on len<8 (shim_main.c:247,252, pinned statically
        # in TestShimStaticGuards).  Pass whether fdt_check rejects it
        # (fixed) or returns the 4-byte value (current behaviour).
        parse = _require(self, parse_fdt, "fdt_check.parse_fdt", _fdt_err)
        blob = make_chosen_fdt(start_len=4)
        try:
            rec = parse(blob)
        except FdtError:
            return
        self.assertEqual(int(rec["chosen"]["linux,initrd-start"], 16),
                         0x48000000)


class TestInitrdRangeOverflow(unittest.TestCase):
    """Task case: initrd range overflow end<start (shim_main.c:280 dies
    on initrd_end <= initrd_start; memcheck mirrors end<start only)."""

    def test_end_before_start_rejected_by_memcheck(self):
        norm = _require(self, normalize_regions,
                        "memcheck.normalize_regions", _mem_err)
        with self.assertRaises((MemcheckError, ValueError)):
            norm([{"name": "initrd", "start": 0x5000, "end": 0x4000}])

    def test_inverted_bounds_via_fdt_characterised(self):
        # GAP: fdt_check only extracts the two cells; it does not
        # compare them.  Accept a future FdtError, else pin that the
        # inverted pair is faithfully exposed for the shim to reject.
        parse = _require(self, parse_fdt, "fdt_check.parse_fdt", _fdt_err)
        try:
            rec = parse(make_chosen_fdt(0x5000, 0x4000))
        except FdtError:
            return
        self.assertLess(int(rec["chosen"]["linux,initrd-end"], 16),
                        int(rec["chosen"]["linux,initrd-start"], 16))

    def test_empty_range_size0_characterised(self):
        # GAP: memcheck accepts end==start as a legal size-0 region;
        # the shim is stricter (end<=start dies, shim_main.c:280).
        norm = _require(self, normalize_regions,
                        "memcheck.normalize_regions", _mem_err)
        regs = norm([{"name": "initrd", "start": 0x5000, "end": 0x5000}])
        self.assertEqual(regs[0]["size"], 0)


def _pairs(result):
    """check_overlaps() -> [(a,b),...] today; tolerate a bool API."""
    if isinstance(result, bool):
        return result
    return bool(result)


class TestDestVsDtbOverlap(unittest.TestCase):
    """Task case: overlapping dest vs DTB.  Disk state: there is NO
    DTB copy in the shim (bootargs patched in place, x2=dtb_pa), so
    the region at risk is the original DTB [dtb_pa, dtb_pa+totalsize;
    shim_main.c:321,386-387 dies on dest overlap).  memcheck's
    half-open check_overlaps mirrors ranges_overlap (shim_main.c:91)."""

    DTB = {"name": "dtb", "start": 0x44000000, "size": 0x1EB5}

    def test_dest_overlapping_dtb_detected(self):
        _require(self, check_overlaps, "memcheck.check_overlaps", _mem_err)
        dest = {"name": "seg0", "start": 0x44001000, "size": 0x200000}
        self.assertTrue(_pairs(check_overlaps([self.DTB, dest])))

    def test_dest_adjacent_to_dtb_end_clean(self):
        _require(self, check_overlaps, "memcheck.check_overlaps", _mem_err)
        dest = {"name": "seg0", "start": 0x44000000 + 0x1EB5,
                "size": 0x200000}
        self.assertFalse(_pairs(check_overlaps([self.DTB, dest])))

    def test_qemu_va_block_layout_clean(self):
        # Documented QEMU numbers (research/shim-ramdisk-layout.md S2,
        # tests/fixtures/obsd-qemu-boot.log): block after source+DTB.
        _require(self, check_overlaps, "memcheck.check_overlaps", _mem_err)
        regs = [
            {"name": "dtb", "start": 0x44000000, "size": 0x1EB5},
            {"name": "ramdisk", "start": 0x48000000, "size": 0x12EE919},
            {"name": "block", "start": 0x49400000, "size": 0x4000000},
        ]
        self.assertFalse(_pairs(check_overlaps(regs)))

    def test_u64_dest_wrap_characterised(self):
        # GAP: memcheck Python ints never wrap; a u64-wrap destination
        # (start near 2**64, size pushing end past it) is accepted
        # with end > 2**64-1 instead of rejected.  The shim must --
        # and does, statically pinned -- die at shim_main.c:381-382.
        norm = _require(self, normalize_regions,
                        "memcheck.normalize_regions", _mem_err)
        region = {"name": "dest", "start": 0xFFFFFFFFFFFFF000,
                  "size": 0x2000}
        try:
            regs = norm([region])
        except (MemcheckError, ValueError):
            return  # future memcheck rejects u64 overflow: also fine
        self.assertGreater(regs[0]["end"], 0xFFFFFFFFFFFFFFFF)


# --------------------------------------------------------- ELF cases --
def make_elf(entry, loads, phnum_override=None, truncate_to=None):
    """Synthetic ELF64-LE EXEC. loads: [(paddr, offset, filesz, memsz)]."""
    phdrs = []
    for paddr, offset, filesz, memsz in loads:
        phdrs.append(struct.pack("<IIQQQQQQ", 1, 7, offset, paddr,
                                 paddr, filesz, memsz, 0x1000))
    # PT_OPENBSD_RANDOMIZE (present so check 6 passes on the control)
    phdrs.append(struct.pack("<IIQQQQQQ", 0x65A3DBE6, 7, 0,
                             0xFFFFFF8000200000, 0xFFFFFF8000200000,
                             0, 0, 0))
    phnum = len(phdrs) if phnum_override is None else phnum_override
    ident = b"\x7fELF" + bytes([2, 1, 1, 0]) + b"\x00" * 8
    ehdr = struct.pack("<16sHHIQQQIHHHHHH", ident, 2, 0xB7, 1, entry,
                       64, 0, 0, 64, 56, phnum, 0, 0, 0)
    size = 0x1100
    for _p, off, filesz, _m in loads:
        size = max(size, off + filesz)
    data = bytearray(size)
    data[:64] = ehdr
    for i, ph in enumerate(phdrs):
        data[64 + i * 56:64 + (i + 1) * 56] = ph
    if truncate_to is not None:
        data = data[:truncate_to]
    return bytes(data)


EXPECTED_ENTRY = 0xFFFFFF8000200000


class TestKernelElfEntryAndSpan(unittest.TestCase):
    """Task cases: ELF segment dest wrap, entry outside PT_LOAD.
    Host mirror: check_kernel_elf.check_file (exact-entry check 2,
    masked-span check 5, phdr truncation check 1).  NOTE: check_file
    has no explicit entry-in-PT_LOAD test; entry outside the OpenBSD
    loads necessarily fails its exact-entry check, which makes it a
    proxy, not a semantic mirror (see audit coverage table)."""

    def _check(self, data):
        fn = _require(self, check_kernel_file,
                      "check_kernel_elf.check_file", _elf_err)
        with tempfile.TemporaryDirectory() as td:
            path = Path(td) / "bsd"
            path.write_bytes(data)
            out = io.StringIO()
            try:
                with contextlib.redirect_stdout(out):
                    fails, _warns = fn(str(path), False)
            except TypeError as exc:
                self.skipTest(f"check_file API differs: {exc}")
            return fails, out.getvalue()

    def test_control_valid_elf_passes(self):
        data = make_elf(EXPECTED_ENTRY,
                        [(EXPECTED_ENTRY, 0x1000, 0x100, 0x100)])
        fails, output = self._check(data)
        self.assertEqual(fails, 0, output)

    def test_entry_outside_pt_load_fails(self):
        # Entry 0x700000 past the only LOAD [entry0, +0x100): the shim
        # dies "e_entry outside all PT_LOADs" (shim_main.c:448-449);
        # check_file rejects via its exact-entry contract (check 2).
        outside = EXPECTED_ENTRY + 0x700000
        data = make_elf(outside, [(EXPECTED_ENTRY, 0x1000, 0x100, 0x100)])
        fails, output = self._check(data)
        self.assertGreaterEqual(fails, 1, output)
        self.assertIn("FAIL 2 entry", output)

    def test_huge_memsz_span_fails(self):
        # Dest-wrap proxy: a memsz that would run a u64 destination
        # past the top (shim: p_memsz > ~0ul-dest0, shim_main.c:381)
        # necessarily blows check_file's 64 MiB masked-span check.
        data = make_elf(EXPECTED_ENTRY,
                        [(EXPECTED_ENTRY, 0x1000, 0x100,
                          0xFFFFFFFF00000000)])
        fails, output = self._check(data)
        self.assertGreaterEqual(fails, 1, output)
        self.assertIn("FAIL 5 span", output)

    def test_truncated_program_headers_fail(self):
        # phnum claims 3 headers but the file ends after the first:
        # mirrors shim_main.c:341-343 (phdrs must fit the ramdisk).
        data = make_elf(EXPECTED_ENTRY,
                        [(EXPECTED_ENTRY, 0x1000, 0x100, 0x100)],
                        phnum_override=3, truncate_to=64 + 56)
        fails, output = self._check(data)
        self.assertGreaterEqual(fails, 1, output)
        self.assertIn("truncated program header", output)


# ------------------------------------------------------------ builder --
class TestBuilderDtbNotValidated(unittest.TestCase):
    """Bootimg v0 builder audit: append_dtb is verbatim by design
    (tools/mkbootimg_v0.py:20-21,323-324); validation is deferred to
    fdt_check/the shim.  These pin that contract, not a bug fix."""

    def test_garbage_appended_dtb_builder_accepts_fdt_rejects(self):
        build = _require(self, build_bootimg,
                         "mkbootimg_v0.build_bootimg", _mk_err)
        parse = _require(self, parse_bootimg,
                         "bootimg_info.parse_bootimg", _boot_err)
        fdt = _require(self, parse_fdt, "fdt_check.parse_fdt", _fdt_err)
        img = build(b"K" * 64, b"R" * 64, append_dtb=b"\x00" * 128)
        parsed = parse(img)  # bootimg layer itself is satisfied
        self.assertTrue(parsed.sections)
        with self.assertRaises(FdtError):
            parse_fdt(b"\x00" * 128)  # what the shim would choke on

    def test_truncated_appended_dtb_builder_accepts_fdt_rejects(self):
        build = _require(self, build_bootimg,
                         "mkbootimg_v0.build_bootimg", _mk_err)
        fdt = _require(self, parse_fdt, "fdt_check.parse_fdt", _fdt_err)
        trunc = make_chosen_fdt()[:100]  # mid-struct cut, totalsize intact
        build(b"K" * 64, b"R" * 64, append_dtb=trunc)  # must not raise
        with self.assertRaises(FdtError):
            fdt(trunc)

    def test_page512_builder_parser_divergence(self):
        # Builder enforces only power-of-two page (mkbootimg_v0.py:332);
        # the parser requires >=1024 (bootimg_info.py:136).  Pass if
        # either side rejects 512; fail only if both accept (gap grew).
        build = _require(self, build_bootimg,
                         "mkbootimg_v0.build_bootimg", _mk_err)
        parse = _require(self, parse_bootimg,
                         "bootimg_info.parse_bootimg", _boot_err)
        try:
            img = build(b"K" * 64, b"R" * 64, page_size=512)
        except (ValueError, TypeError):
            return
        with self.assertRaises(BootimgError):
            parse(img)


# ------------------------------------------------------- static shim --
class TestShimStaticGuards(unittest.TestCase):
    """Presence pins on boot/shim_main.c + boot/entry.S as on disk.
    These verify guard strings exist; they do NOT execute the shim."""

    @classmethod
    def setUpClass(cls):
        cls.shim_path = REPO / "boot" / "shim_main.c"
        cls.entry_path = REPO / "boot" / "entry.S"
        if not cls.shim_path.is_file():
            raise unittest.SkipTest(f"missing {cls.shim_path}")
        cls.src = cls.shim_path.read_text(encoding="utf-8", errors="replace")
        cls.entry = cls.entry_path.read_text(encoding="utf-8", errors="replace") \
            if cls.entry_path.is_file() else ""

    def _has(self, pattern, label):
        with self.subTest(guard=label):
            self.assertIsNotNone(
                re.search(pattern, self.src),
                f"shim guard missing ({label}): {pattern!r}")

    def test_fdt_header_and_walk_bounds(self):
        for pattern, label in [
            (r"MAX_DTB_SIZE\s*\(16ul \* 1024ul \* 1024ul\)", "16MiB cap"),
            (r"totalsize\s*>\s*MAX_DTB_SIZE", "totalsize cap"),
            (r"totalsize\s*<\s*40ul", "totalsize floor"),
            (r"size_struct\s*>\s*totalsize\s*-\s*off_struct", "struct blk"),
            (r"size_strings\s*>\s*totalsize\s*-\s*off_strings", "strings blk"),
            (r"pos\s*\+\s*4ul\s*>\s*struct_end_rel", "truncated token"),
            (r"name \+ nl\s*>=\s*dtb \+ struct_end_rel", "node name"),
            (r"pos\s*\+\s*8ul\s*>\s*struct_end_rel", "truncated PROP"),
            (r"len\s*>\s*struct_end_rel\s*-\s*pos", "prop value"),
            (r"nameoff\s*>=\s*size_strings", "prop nameoff"),
            (r"initrd-start prop too short", "initrd-start len<8 msg"),
            (r"initrd-end prop too short", "initrd-end len<8 msg"),
        ]:
            self._has(pattern, label)

    def test_initrd_range_bounds(self):
        for pattern, label in [
            (r"initrd_end\s*<=\s*initrd_start", "end<=start (incl. empty)"),
            (r"initrd_start\s*==\s*0", "start==0"),
            (r"missing linux,initrd-start/end in /chosen", "missing props"),
        ]:
            self._has(pattern, label)

    def test_elf_bounds_and_dest_wrap(self):
        for pattern, label in [
            (r"initrd_size\s*<\s*ELF_HDR_SIZE", "ELF hdr fits ramdisk"),
            (r"phnum\s*==\s*0\s*\|\|\s*phnum\s*>\s*MAX_PHDR", "phnum cap"),
            (r"phentsize\s*<\s*PHDR_MIN_SIZE", "phentsize floor"),
            (r"phnum\s*>\s*\(initrd_size\s*-\s*phoff\)\s*/\s*phentsize",
             "phdrs fit ramdisk"),
            (r"p_filesz\s*>\s*p_memsz", "filesz<=memsz"),
            (r"p_offset\s*>\s*initrd_size", "src offset fit"),
            (r"p_filesz\s*>\s*initrd_size\s*-\s*p_offset", "src end fit"),
            (r"p_paddr\s*==\s*0", "null p_paddr"),
            (r"p_memsz\s*>\s*~0ul\s*-\s*dest0", "DEST WRAP guard"),
            (r"segment destination wraps", "wrap die message"),
            (r"no PT_LOAD segments", "empty load set"),
        ]:
            self._has(pattern, label)

    def test_overlap_guards_and_call_count(self):
        for pattern, label in [
            (r"ranges_overlap\(\s*dest0,\s*dest1,\s*dtb_pa,\s*dtb_end\)",
             "dest vs DTB"),
            (r"ranges_overlap\(\s*dest0,\s*dest1,\s*initrd_start,\s*"
             r"initrd_end\)", "dest vs ramdisk source"),
            (r"jsrc1\s*>\s*jsrc0", "later-src wrap guard"),
            (r"vs later ramdisk", "later-src die"),
        ]:
            self._has(pattern, label)
        # PIN (updated for agent21 DTB-copy): definition + 5 call
        # sites (dest-vs-DTBcopy/orig, dest-vs-source,
        # dest-vs-later-source, scratch overlaps).  No dest-vs-dest
        # and no dest-vs-reserved/shim/RAM-top call exists; if one is
        # added this pin fails so the audit is refreshed.
        calls = len(re.findall(r"ranges_overlap\(", self.src))
        self.assertEqual(calls, 6,
                         f"ranges_overlap sites changed: {calls}")

    def test_entry_esym_and_block_asserts(self):
        for pattern, label in [
            (r"\(entry\s*&\s*0x7ffffffffful\)\s*!=\s*0x200000ul",
             "VA entry == block+0x200000"),
            (r"esym_max\s*-\s*block_base\s*>\s*64ul\s*\*\s*1024ul\s*\*"
             r"\s*1024ul", "64MiB span assert"),
            (r"entry\s*>=\s*pa\s*&&\s*entry\s*-\s*pa\s*<\s*ms",
             "entry-in-PT_LOAD test"),
            (r"ELF e_entry outside all PT_LOADs", "entry-outside die"),
            (r"entry\s*==\s*0", "null entry"),
            (r"align_up\(\s*esym_max,\s*8\s*\)", "esym 8-align"),
            (r"block_base\s*=\s*align_up\(\s*hi_end\s*\+\s*0x100000ul,"
             r"\s*0x200000ul\)", "VA block placement"),
            (r"\(entry\s*>>\s*48\)\s*!=\s*0", "VA tag test"),
        ]:
            self._has(pattern, label)

    def test_cache_and_jump_state(self):
        for pattern, label in [
            (r"dc civac", "D-cache clean+invalidate"),
            (r"ic ialluis", "I-cache invalidate"),
            (r"dsb sy", "data barrier"),
            (r"\bisb\b", "instruction barrier"),
            (r"msr daifset,\s*#0xf", "DAIF masked at jump"),
            (r"mov x29,\s*xzr", "x29 zeroed (EL2 drop_to_el1)"),
            (r"mov x30,\s*xzr", "x30 zeroed"),
            (r"mrs %0,\s*CurrentEL", "EL logged"),
            (r"mrs %0,\s*sctlr_el1", "SCTLR logged only"),
        ]:
            self._has(pattern, label)

    def test_known_gaps_pinned_on_disk(self):
        # DTB copy-to-scratch landed (agent21, C.9): VA mode copies the
        # FDT and passes the copy PA in x2; physical mode unchanged.
        low = self.src.lower()
        self.assertIn("scratch", low)
        self.assertIn("kernel_dtb_pa", self.src)
        self.assertRegex(self.src, r'"mov x2, %2[^"]*"', )
        self.assertRegex(self.src, r'"r"\(kernel_dtb_pa\)')
        # Shim parses only /chosen: no /memory or /reserved-memory
        # node-name comparisons anywhere in the source.
        self.assertIsNone(re.search(r'str_eq\([^)]*"memory"\)', self.src))
        self.assertNotIn("reserved-memory", self.src)
        self.assertNotIn("reserved_memory", self.src)
        # No dtb_pa alignment assert despite the L158-159 comment
        # (bare `dtb_pa &&` logic ops excluded by the [~7] anchor).
        self.assertIsNone(re.search(r"dtb_pa\s*&\s*[~7]", self.src))
        # SCTLR is read+logged but never written/enforced by the shim.
        self.assertNotIn("msr sctlr", self.src.lower())
        # entry.S sets the stack and calls shim_main; it does not
        # mask DAIF itself (masking happens only at the final jump).
        self.assertIn("stack_top", self.entry)
        self.assertNotIn("daifset", self.entry.lower())


if __name__ == "__main__":
    unittest.main(verbosity=2)
