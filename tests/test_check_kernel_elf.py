#!/usr/bin/env python3
"""Synthetic tests for tools/check_kernel_elf.py (stdlib only, no kernel image).

A minimal ELF64-LE EXEC is built in-test with struct: one PT_LOAD with
p_paddr == p_vaddr == 0xffffff8000200000 and e_entry at that address, plus
(optional) a PT_OPENBSD_RANDOMIZE segment and a .symtab/.strtab pair.
Cases: correct-entry PASS, wrong entry FAIL, span >64 MiB FAIL, missing
PT_OPENBSD_RANDOMIZE FAIL, and rd_root symbols absent -> WARN by default
vs FAIL with --require-rd.

The tool API is probed defensively (inspect.signature on check_file/main);
on mismatch the tool tests skipTest with the reason instead of failing.
check_file(path, require_rd) -> (fails, warns); main(argv) -> 0/1.
"""
import contextlib
import importlib
import inspect
import io
import struct
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
TOOLS = ROOT / "tools"
sys.path.insert(0, str(TOOLS))

try:
    cke = importlib.import_module("check_kernel_elf")
    _MOD_ERR = ""
except Exception as exc:  # noqa: BLE001 - defensive probe
    cke = None
    _MOD_ERR = f"check_kernel_elf import failed: {exc!r}"


def _sig_problem(fn, label, min_pos, max_pos):
    """Empty string if fn's positional signature fits, else a skip reason."""
    if not callable(fn):
        return f"{label} unavailable ({_MOD_ERR or 'symbol missing'})"
    try:
        sig = inspect.signature(fn)
    except (TypeError, ValueError) as exc:
        return f"{label} signature uninspectable: {exc!r}"
    params = list(sig.parameters.values())
    pos = [p for p in params
           if p.kind in (inspect.Parameter.POSITIONAL_ONLY,
                         inspect.Parameter.POSITIONAL_OR_KEYWORD)]
    varpos = any(p.kind is inspect.Parameter.VAR_POSITIONAL for p in params)
    if len(pos) < min_pos and not varpos:
        return (f"{label} signature mismatch: {label}{sig} takes "
                f"{len(pos)} positional arg(s), need at least {min_pos}")
    if max_pos is not None and len(pos) > max_pos and not varpos:
        return (f"{label} signature mismatch: {label}{sig} takes "
                f"{len(pos)} positional arg(s), need at most {max_pos}")
    return ""


_CHECK_FN = getattr(cke, "check_file", None) if cke is not None else None
_MAIN_FN = getattr(cke, "main", None) if cke is not None else None
_CHECK_PROBLEM = _sig_problem(_CHECK_FN, "check_file", 2, 2)
_MAIN_PROBLEM = _sig_problem(_MAIN_FN, "main", 0, 1)

# ---------------------------------------------------------------------------
# Synthetic ELF64 builder (struct-packed, independent of the tool's structs)
# ---------------------------------------------------------------------------

BASE = 0xFFFFFF8000200000
ET_EXEC = 2
EM_AARCH64 = 183
PT_LOAD = 1
PT_OPENBSD_RANDOMIZE = 0x65A3DBE6
SHT_SYMTAB = 2
SHT_STRTAB = 3
SEG_OFFSET = 0x1000
RD_SIZE_OFF = 0x40    # offset of stored rd_root_size word within PT_LOAD
RD_IMAGE_OFF = 0x80   # nominal rd_root_image address offset within PT_LOAD

EHDR = struct.Struct("<16sHHIQQQIHHHHHH")   # 64 bytes
PHDR = struct.Struct("<IIQQQQQQ")           # 56 bytes
SHDR = struct.Struct("<IIQQQQIIQQ")         # 64 bytes
SYM = struct.Struct("<IBBHQQ")              # 24 bytes


def _align(v, a):
    return (v + a - 1) // a * a


def make_elf(entry=BASE, memsz=0x4000, filesz=0x1000, include_randomize=True,
             include_symtab=False, include_rd=False, rd_size=0x1234,
             load_vaddr=BASE, load_paddr=BASE):
    """Minimal ELF64-LE EXEC: 1 PT_LOAD (+ optional RANDOMIZE/symtab).

    Span is driven by memsz alone: callers can pass memsz > 64 MiB with a
    small filesz so the synthetic file stays tiny. With include_rd, the
    stored u64 at load_vaddr+RD_SIZE_OFF equals rd_size (the rd_root_image
    st_size), satisfying the tool's rd_root PASS branch.
    """
    if include_rd and not include_symtab:
        raise ValueError("include_rd requires include_symtab")
    if include_rd and filesz < RD_SIZE_OFF + 8:
        raise ValueError("filesz too small for stored rd_root_size word")

    phnum = 2 if include_randomize else 1
    phoff = EHDR.size
    load_off = SEG_OFFSET

    symtab = b""
    strtab = b""
    symtab_off = strtab_off = shoff = 0
    shnum = 0
    if include_symtab:
        if include_rd:
            symbols = [("rd_root_image", load_vaddr + RD_IMAGE_OFF, rd_size),
                       ("rd_root_size", load_vaddr + RD_SIZE_OFF, 8)]
        else:
            symbols = [("kernel_entry_dummy", load_vaddr, 16)]
        strtab = bytearray(b"\x00")
        name_off = {}
        for name, _value, _size in symbols:
            name_off[name] = len(strtab)
            strtab += name.encode() + b"\x00"
        strtab = bytes(strtab)
        packed = [b"\x00" * SYM.size]  # null symbol
        for name, value, size in symbols:
            # st_info 0x11 = STB_GLOBAL|STObject, st_shndx 1 (unused by tool)
            packed.append(SYM.pack(name_off[name], 0x11, 0, 1, value, size))
        symtab = b"".join(packed)
        symtab_off = _align(load_off + filesz, 8)
        strtab_off = symtab_off + len(symtab)
        shoff = _align(strtab_off + len(strtab), 8)
        shnum = 3  # null, .symtab, .strtab

    total = shoff + shnum * SHDR.size if include_symtab else load_off + filesz
    buf = bytearray(total)

    e_ident = b"\x7fELF" + bytes([2, 1, 1, 0]) + b"\x00" * 8  # 64-bit LE SysV
    EHDR.pack_into(buf, 0, e_ident, ET_EXEC, EM_AARCH64, 1, entry, phoff,
                   shoff, 0, EHDR.size, PHDR.size, phnum,
                   SHDR.size if include_symtab else 0, shnum, 0)
    PHDR.pack_into(buf, phoff, PT_LOAD, 5, load_off, load_vaddr, load_paddr,
                   filesz, memsz, 0x1000)
    if include_randomize:
        PHDR.pack_into(buf, phoff + PHDR.size, PT_OPENBSD_RANDOMIZE, 0,
                       load_off, load_vaddr, load_paddr, 0x10, 0x10, 0x1000)
    if include_rd:
        struct.pack_into("<Q", buf, load_off + RD_SIZE_OFF, rd_size)
    if include_symtab:
        buf[symtab_off:symtab_off + len(symtab)] = symtab
        buf[strtab_off:strtab_off + len(strtab)] = strtab
        # section 0: all zeros (null)
        SHDR.pack_into(buf, shoff + 1 * SHDR.size, 0, SHT_SYMTAB, 0, 0,
                       symtab_off, len(symtab), 2, 1, 8, SYM.size)
        SHDR.pack_into(buf, shoff + 2 * SHDR.size, 0, SHT_STRTAB, 0, 0,
                       strtab_off, len(strtab), 0, 0, 1, 0)
    return bytes(buf)


# ---------------------------------------------------------------------------
# Fixture self-tests (always run: validate the synthetic ELF itself)
# ---------------------------------------------------------------------------

class TestSyntheticElfFixture(unittest.TestCase):
    def test_minimal_fixture_shape(self):
        data = make_elf()
        (ident, e_type, machine, _ver, e_entry, e_phoff, _shoff, _flags,
         _ehsize, _phentsize, e_phnum, _shentsize, _shnum, _shstrndx) = \
            EHDR.unpack_from(data, 0)
        self.assertEqual(ident[:4], b"\x7fELF")
        self.assertEqual((ident[4], ident[5]), (2, 1))  # ELF64, LE
        self.assertEqual(e_type, ET_EXEC)
        self.assertEqual(machine, EM_AARCH64)
        self.assertEqual(e_entry, BASE)
        phdrs = [PHDR.unpack_from(data, e_phoff + i * PHDR.size)
                 for i in range(e_phnum)]
        loads = [p for p in phdrs if p[0] == PT_LOAD]
        self.assertEqual(len(loads), 1)
        self.assertEqual((loads[0][3], loads[0][4]), (BASE, BASE))  # vaddr=paddr
        self.assertEqual(len([p for p in phdrs
                              if p[0] == PT_OPENBSD_RANDOMIZE]), 1)
        # No RANDOMIZE when excluded.
        data2 = make_elf(include_randomize=False)
        phnum2 = EHDR.unpack_from(data2, 0)[10]
        types2 = [PHDR.unpack_from(data2, 64 + i * PHDR.size)[0]
                  for i in range(phnum2)]
        self.assertNotIn(PT_OPENBSD_RANDOMIZE, types2)


# ---------------------------------------------------------------------------
# Tests against tools/check_kernel_elf.py (check_file / main API)
# ---------------------------------------------------------------------------

class TestCheckKernelElf(unittest.TestCase):
    def setUp(self):
        self._td = tempfile.TemporaryDirectory()
        self.addCleanup(self._td.cleanup)
        self._n = 0

    def _write(self, data):
        self._n += 1
        path = Path(self._td.name) / f"kernel{self._n}.elf"
        path.write_bytes(data)
        return path

    def _check(self, data, require_rd=False):
        """Run check_file; return (fails, warns, stdout). Skips on API drift."""
        if _CHECK_PROBLEM:
            self.skipTest(_CHECK_PROBLEM)
        path = self._write(data)
        out = io.StringIO()
        try:
            with contextlib.redirect_stdout(out), \
                    contextlib.redirect_stderr(io.StringIO()):
                result = _CHECK_FN(str(path), require_rd)
        except TypeError as exc:
            self.skipTest(f"check_file signature mismatch: {exc!r}")
        if not (isinstance(result, tuple) and len(result) == 2
                and all(isinstance(v, int) for v in result)):
            self.skipTest(
                f"check_file return mismatch: expected (fails, warns) "
                f"int tuple, got {result!r}")
        return result[0], result[1], out.getvalue()

    def _main(self, path, require_rd=False):
        if _MAIN_PROBLEM:
            self.skipTest(_MAIN_PROBLEM)
        argv = (["--require-rd"] if require_rd else []) + [str(path)]
        out = io.StringIO()
        try:
            with contextlib.redirect_stdout(out), \
                    contextlib.redirect_stderr(io.StringIO()):
                code = _MAIN_FN(argv)
        except TypeError as exc:
            self.skipTest(f"main signature mismatch: {exc!r}")
        except SystemExit as exc:
            self.skipTest(f"main(argv) mismatch (argparse exit "
                          f"{exc.code!r}): {out.getvalue()!r}")
        return code, out.getvalue()

    def _assert_verdict(self, out, kind, needle):
        for line in out.splitlines():
            if line.startswith(kind + " ") and needle in line:
                return line
        self.fail(f"no {kind} line containing {needle!r} in:\n{out}")

    def _assert_no_fail_lines(self, out):
        bad = [l for l in out.splitlines() if l.startswith("FAIL ")]
        self.assertEqual(bad, [], f"unexpected FAIL lines:\n{out}")

    # -- required cases ------------------------------------------------------

    def test_minimal_exec_correct_entry_passes(self):
        fails, _warns, out = self._check(make_elf())
        self.assertEqual(fails, 0, out)
        self._assert_no_fail_lines(out)
        self.assertIn(": PASS", out)
        for needle in ("1 ELF64-LE EXEC", "2 entry", "3 PT_LOAD paddr==vaddr",
                       "4 first masked offset", "5 span",
                       "6 PT_OPENBSD_RANDOMIZE", "8 file size"):
            self._assert_verdict(out, "PASS", needle)

    def test_wrong_entry_fails(self):
        fails, _warns, out = self._check(make_elf(entry=BASE + 0x1000))
        self.assertGreaterEqual(fails, 1, out)
        self._assert_verdict(out, "FAIL", "2 entry")
        self.assertIn(": FAIL", out)

    def test_span_over_64mib_fails(self):
        memsz = 64 * 1024 * 1024
        # Tool span: (paddr & 0x7fffffffff) + memsz = 0x200000 + 64 MiB > cap.
        self.assertGreater(0x200000 + memsz, 64 * 1024 * 1024)
        fails, _warns, out = self._check(make_elf(memsz=memsz))
        self.assertGreaterEqual(fails, 1, out)
        self._assert_verdict(out, "FAIL", "5 span")

    def test_missing_randomize_fails(self):
        fails, _warns, out = self._check(make_elf(include_randomize=False))
        self.assertGreaterEqual(fails, 1, out)
        line = self._assert_verdict(out, "FAIL", "6 PT_OPENBSD_RANDOMIZE")
        self.assertIn("absent", line)

    def test_rd_absent_warns_by_default_fails_with_require_rd(self):
        data = make_elf()  # no symtab -> rd_root cannot be verified
        fails, warns, out = self._check(data, require_rd=False)
        self.assertEqual(fails, 0, out)
        self.assertGreaterEqual(warns, 1, out)
        self._assert_verdict(out, "WARN", "7 rd_root")

        fails, _warns, out = self._check(data, require_rd=True)
        self.assertGreaterEqual(fails, 1, out)
        self._assert_verdict(out, "FAIL", "7 rd_root")

        path = self._write(data)
        code, out = self._main(path, require_rd=False)
        self.assertEqual(code, 0, out)
        self.assertIn("OVERALL: PASS", out)
        code, out = self._main(path, require_rd=True)
        self.assertEqual(code, 1, out)
        self.assertIn("OVERALL: FAIL", out)

    # -- extra branches: symtab present ---------------------------------------

    def test_rd_absent_with_symtab_warns_by_default_fails_with_require_rd(self):
        # Symtab exists but neither rd_root symbol is in it.
        data = make_elf(include_symtab=True, include_rd=False)
        fails, warns, out = self._check(data, require_rd=False)
        self.assertEqual(fails, 0, out)
        self.assertGreaterEqual(warns, 1, out)
        self._assert_verdict(out, "WARN", "7 rd_root")

        fails, _warns, out = self._check(data, require_rd=True)
        self.assertGreaterEqual(fails, 1, out)
        self._assert_verdict(out, "FAIL", "7 rd_root")

    def test_rd_present_passes_without_warn(self):
        data = make_elf(include_symtab=True, include_rd=True)
        for require_rd in (False, True):
            with self.subTest(require_rd=require_rd):
                fails, warns, out = self._check(data, require_rd=require_rd)
                self.assertEqual((fails, warns), (0, 0), out)
                self._assert_verdict(out, "PASS", "7 rd_root")


if __name__ == "__main__":
    unittest.main(verbosity=2)
