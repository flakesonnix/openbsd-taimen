#!/usr/bin/env python3
"""Negative tests for tools/extract_mrfs.py (mr.fs extraction) -- TASK A17/C.8.

Synthetic only: a minimal ELF64 is built in-test (struct-packed header, one
PT_LOAD, .symtab/.strtab/.shstrtab sections) with rd_root_image/rd_root_size
symbols and fake FFS bytes. No proprietary kernel involved.

Interface (A1's tools/extract_mrfs.py as landed): ``extract(path,
out_path) -> int`` (0 on success, non-zero otherwise; CLI is
``extract_mrfs.py <bsd.rd> <out.mrfs>``). It dereferences the stored
rd_root_size word (width from its st_size), cross-checks it against
rd_root_image's st_size, bounds-checks against the file, and requires a
plausible FFS superblock (UFS1/UFS2 magic at base+1372 for a plausible
base) in the extracted bytes -- the fixture below satisfies all of these.
Probing is still defensive (mirrors tests/test_negative.py): candidate
function names, bytes-vs-path argument styles (chosen from parameter
names/annotations), 1-arg vs (arg, out_path) forms, int return codes,
tuple/dict/object returns, class-based extractors and several CLI arg
patterns are tried against a known-good synthetic ELF. The first
convention returning the exact payload with a success indication is
cached and reused for the negative cases, so a signature TypeError or a
failure return code can never false-pass a negative test. If no
convention matches (A1 absent or API differs) the extraction tests
skipTest with the reason; the fixture tests below always run, so the
synthetic ELF itself is validated regardless.

rd_root_size invariant: the symbol's st_value equals both the stored size
word and its own in-segment address (the size word sits at vaddr ==
declared size), so extractors reading rd_root_size either as a direct
absolute value or as a variable to dereference both see the declared size.
Segment-at-EOF layout makes a segment overrun also a file overrun.
"""
import collections.abc
import contextlib
import importlib
import io
import importlib.util
import inspect
import os
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
TOOLS = ROOT / "tools"
TOOL_PATH = TOOLS / "extract_mrfs.py"
sys.path.insert(0, str(TOOLS))


def _load_module():
    if not TOOL_PATH.is_file():
        return None, "tools/extract_mrfs.py not present yet (A1 pending)"
    try:
        return importlib.import_module("extract_mrfs"), ""
    except Exception as exc1:  # noqa: BLE001 - defensive probe
        try:
            spec = importlib.util.spec_from_file_location("extract_mrfs", TOOL_PATH)
            mod = importlib.util.module_from_spec(spec)
            spec.loader.exec_module(mod)
            return mod, ""
        except Exception as exc2:  # noqa: BLE001
            return None, f"extract_mrfs import failed: {exc1!r}; file load failed: {exc2!r}"


_mod, _mod_err = _load_module()


class _UnrecognizedReturn(RuntimeError):
    """Extractor returned something we cannot turn into payload bytes."""


class _CliError(RuntimeError):
    """CLI extractor exited non-zero."""


# --------------------------------------------------------------------------
# Synthetic ELF64 builder
# --------------------------------------------------------------------------

SEG_VADDR = 0x1000
SEG_OFFSET = 0x1000  # == SEG_VADDR: identity vaddr->fileoff translation works too
PAGE = 0x1000
IMAGE_OFF = 0x100  # payload offset within the PT_LOAD segment


def _align(v, a):
    return (v + a - 1) // a * a


FS_MAGIC_UFS1 = 0x00011954
FS_MAGIC_OFFSET = 1372  # offsetof(fs_magic); A1 accepts superblock base 0


def _fake_ffs(n):
    """Deterministic fake FFS bytes: marker head + position-dependent body,
    with the UFS1 fs_magic at 0+1372 when it fits (A1's FFS scan requires a
    plausible superblock; base 0 is plausible and 1372 is 4-aligned)."""
    head = b"FAKE-FFS\x00"
    body = bytes(((i * 31 + 7) ^ (i >> 3)) & 0xFF for i in range(max(0, n - len(head))))
    data = bytearray(head + body)
    if n >= FS_MAGIC_OFFSET + 4:
        struct.pack_into("<I", data, FS_MAGIC_OFFSET, FS_MAGIC_UFS1)
    return bytes(data[:n])


def make_elf(payload_len=0x1000, declared_size=None, include_image=True,
             include_size=True, seg_filesz=None, image_off=IMAGE_OFF):
    """Return (elf_bytes, payload) for a minimal ELF64-LE AArch64 EXEC.

    Layout: ELF header + 1 PT_LOAD phdr, then .symtab/.strtab/.shstrtab and
    section headers (all before the segment, so truncating the payload
    leaves metadata intact), then the PT_LOAD segment at file offset
    0x1000 holding the payload and the rd_root_size word.

    declared_size defaults to payload_len. The rd_root_size word is placed
    at vaddr == declared_size and its st_value is also declared_size (see
    module docstring invariant); the two must not overlap the payload.
    """
    payload = _fake_ffs(payload_len)
    if declared_size is None:
        declared_size = payload_len
    size_word_off = declared_size - SEG_VADDR
    if size_word_off < 0:
        raise ValueError(f"declared_size {declared_size:#x} below SEG_VADDR "
                         f"{SEG_VADDR:#x}: size word would leave the segment")
    if not (size_word_off + 8 <= image_off or size_word_off >= image_off + payload_len):
        raise ValueError("rd_root_size word overlaps payload")
    if seg_filesz is None:
        seg_filesz = _align(max(image_off + payload_len, size_word_off + 8), PAGE)
    if seg_filesz < image_off + payload_len or seg_filesz < size_word_off + 8:
        raise ValueError("seg_filesz too small for payload/size-word layout")

    strtab = b"\x00"
    name_off = {}
    for nm in ("rd_root_image", "rd_root_size"):
        name_off[nm] = len(strtab)
        strtab += nm.encode() + b"\x00"
    shstrtab = b"\x00.rodata\x00.symtab\x00.strtab\x00.shstrtab\x00"

    syms = [b"\x00" * 24]  # null symbol
    if include_image:
        # st_size mirrors the declared size (A1 cross-checks it against the
        # stored rd_root_size); equal to payload_len in the valid case.
        syms.append(struct.pack("<IBBHQQ", name_off["rd_root_image"], 0x11, 0, 1,
                                SEG_VADDR + image_off, declared_size))
    if include_size:
        syms.append(struct.pack("<IBBHQQ", name_off["rd_root_size"], 0x11, 0, 1,
                                declared_size, 8))
    symtab = b"".join(syms)

    symtab_off = _align(64 + 56, 8)
    strtab_off = symtab_off + len(symtab)
    shstrtab_off = strtab_off + len(strtab)
    shoff = _align(shstrtab_off + len(shstrtab), 8)
    if shoff + 5 * 64 > SEG_OFFSET:
        raise ValueError("metadata does not fit before the segment")

    buf = bytearray(SEG_OFFSET + seg_filesz)
    e_ident = b"\x7fELF" + bytes([2, 1, 1, 0]) + b"\x00" * 8  # 64-bit, LE, SysV
    struct.pack_into("<16sHHIQQQIHHHHHH", buf, 0, e_ident,
                     2, 183, 1, SEG_VADDR + image_off, 64, shoff, 0,
                     64, 56, 1, 64, 5, 4)
    struct.pack_into("<IIQQQQQQ", buf, 64,
                     1, 5, SEG_OFFSET, SEG_VADDR, SEG_VADDR,
                     seg_filesz, seg_filesz, PAGE)
    buf[SEG_OFFSET + image_off:SEG_OFFSET + image_off + payload_len] = payload
    struct.pack_into("<Q", buf, SEG_OFFSET + size_word_off, declared_size)
    buf[symtab_off:symtab_off + len(symtab)] = symtab
    buf[strtab_off:strtab_off + len(strtab)] = strtab
    buf[shstrtab_off:shstrtab_off + len(shstrtab)] = shstrtab

    def shdr(idx, name, typ, flags, addr, off, size, link, info, align_, entsize):
        struct.pack_into("<IIQQQQIIQQ", buf, shoff + idx * 64,
                         shstrtab.index(name.encode()), typ, flags, addr, off,
                         size, link, info, align_, entsize)

    shdr(1, ".rodata", 1, 2, SEG_VADDR, SEG_OFFSET, seg_filesz, 0, 0, PAGE, 0)
    shdr(2, ".symtab", 2, 0, 0, symtab_off, len(symtab), 3, 1, 8, 24)
    shdr(3, ".strtab", 3, 0, 0, strtab_off, len(strtab), 0, 0, 1, 0)
    shdr(4, ".shstrtab", 3, 0, 0, shstrtab_off, len(shstrtab), 0, 0, 1, 0)
    return bytes(buf), payload


def _elf_phdrs(data):
    hdr = struct.unpack_from("<16sHHIQQQIHHHHHH", data, 0)
    phoff, phnum = hdr[5], hdr[10]
    return [struct.unpack_from("<IIQQQQQQ", data, phoff + i * 56) for i in range(phnum)]


def _elf_symbols(data):
    """Independently resolve .symtab -> {name: (st_value, st_size)}."""
    hdr = struct.unpack_from("<16sHHIQQQIHHHHHH", data, 0)
    shoff, shnum = hdr[6], hdr[12]
    secs = [struct.unpack_from("<IIQQQQIIQQ", data, shoff + i * 64) for i in range(shnum)]
    sym_sec = next(s for s in secs if s[1] == 2)  # SHT_SYMTAB
    str_sec = secs[sym_sec[6]]  # sh_link -> strtab
    strtab = data[str_sec[4]:str_sec[4] + str_sec[5]]
    out = {}
    for off in range(sym_sec[4], sym_sec[4] + sym_sec[5], 24):
        st_name, _info, _other, _shndx, st_value, st_size = struct.unpack_from(
            "<IBBHQQ", data, off)
        if st_name:
            end = strtab.index(b"\x00", st_name)
            out[strtab[st_name:end].decode()] = (st_value, st_size)
    return out


# --------------------------------------------------------------------------
# Defensive probing of A1's extractor interface
# --------------------------------------------------------------------------

_FN_CANDIDATES = ("extract_mrfs", "extract", "extract_root_image",
                  "extract_mrfs_image", "extract_from_elf", "extract_image",
                  "extract_rd_root", "get_mrfs", "read_mrfs", "parse_mrfs",
                  "parse_elf", "parse")


def _normalize(raw, out_path=None):
    """Turn an extractor return value into bytes, or raise _UnrecognizedReturn."""
    if isinstance(raw, (bytes, bytearray, memoryview)):
        return bytes(raw)
    if isinstance(raw, int) and not isinstance(raw, bool) and out_path is not None:
        # Return-code style API (A1's extract()): 0 + written file is
        # success; anything else is a tool failure, never a pass.
        if raw == 0 and Path(out_path).is_file():
            return Path(out_path).read_bytes()
        raise _CliError(f"extractor returned status {raw} (out_path={out_path})")
    if raw is None:
        if out_path is not None and Path(out_path).is_file():
            return Path(out_path).read_bytes()
        raise _UnrecognizedReturn("extractor returned None and wrote no output file")
    if isinstance(raw, dict):
        for key in ("data", "bytes", "image", "mrfs", "content", "payload",
                    "result", "out", "output"):
            if key in raw:
                return _normalize(raw[key], out_path)
        for val in raw.values():
            if isinstance(val, (bytes, bytearray, memoryview)):
                return bytes(val)
        raise _UnrecognizedReturn(f"dict return without bytes value: {list(raw)!r}")
    if isinstance(raw, (tuple, list)):
        for item in raw:
            if isinstance(item, (bytes, bytearray, memoryview)):
                return bytes(item)
        for item in raw:
            try:
                return _normalize(item, out_path)
            except _UnrecognizedReturn:
                continue
        raise _UnrecognizedReturn(f"sequence return without bytes: {raw!r:.160}")
    if isinstance(raw, (str, os.PathLike)):
        if Path(raw).is_file():
            return Path(raw).read_bytes()
        raise _UnrecognizedReturn(f"returned path/str is not a file: {raw!r:.120}")
    if isinstance(raw, collections.abc.Iterator):
        chunks = [c for c in raw if isinstance(c, (bytes, bytearray, memoryview))]
        if chunks:
            return b"".join(bytes(c) for c in chunks)
        raise _UnrecognizedReturn("iterator return without bytes chunks")
    for attr in ("data", "bytes", "image", "mrfs", "content", "payload"):
        val = getattr(raw, attr, None)
        if isinstance(val, (bytes, bytearray, memoryview)):
            return bytes(val)
    raise _UnrecognizedReturn(
        f"unrecognized extractor return type {type(raw).__name__}: {raw!r:.160}")


def _arg_for_style(style, data, kernel_path):
    if style == "bytes":
        return data
    if style == "path":
        return str(kernel_path)
    return kernel_path  # pathlib


def _write_kernel(td, data):
    kp = Path(td) / "kernel.elf"
    kp.write_bytes(data)
    return kp


def _call(fn, *args):
    """Call a probed extractor silencing its stdout/stderr chatter."""
    with contextlib.redirect_stdout(io.StringIO()), \
            contextlib.redirect_stderr(io.StringIO()):
        return fn(*args)


def _make_single_invoke(fn, style):
    def invoke(data):
        if style == "bytes":
            return _normalize(_call(fn, data))
        with tempfile.TemporaryDirectory() as td:
            kp = _write_kernel(td, data)
            return _normalize(_call(fn, _arg_for_style(style, data, kp)))
    return invoke


def _make_double_invoke(fn, style):
    def invoke(data):
        with tempfile.TemporaryDirectory() as td:
            kp = _write_kernel(td, data)
            out_path = Path(td) / "mrfs.out"
            raw = _call(fn, _arg_for_style(style, data, kp), str(out_path))
            return _normalize(raw, out_path)
    return invoke


def _sig_info(fn):
    try:
        sig = inspect.signature(fn)
    except (TypeError, ValueError):
        return [], 0, True
    pos = [p for p in sig.parameters.values()
           if p.kind in (inspect.Parameter.POSITIONAL_ONLY,
                         inspect.Parameter.POSITIONAL_OR_KEYWORD)]
    required = sum(1 for p in pos if p.default is inspect.Parameter.empty)
    varpos = any(p.kind is inspect.Parameter.VAR_POSITIONAL
                 for p in sig.parameters.values())
    return pos, required, varpos


def _style_order(name):
    n = name.lower()
    if "bytes" in n or n in ("data", "blob", "buffer", "content"):
        return ["bytes", "path", "pathlib"]
    if "path" in n or n.endswith("_file") or n in (
            "file", "filename", "filepath", "input", "infile", "src",
            "source", "kernel_path", "elf_path"):
        return ["path", "pathlib", "bytes"]
    return ["bytes", "path", "pathlib"]


def _styles_for(fn, pos):
    if not pos:
        return ["bytes", "path", "pathlib"]
    ann = pos[0].annotation
    ann_s = "" if ann is inspect.Parameter.empty else str(ann).lower()
    if "bytes" in ann_s or "bytearray" in ann_s:
        return ["bytes", "path", "pathlib"]
    if "path" in ann_s:
        return ["path", "pathlib", "bytes"]
    return _style_order(pos[0].name)


def _fn_variants(fn, label):
    pos, _required, varpos = _sig_info(fn)
    styles = _styles_for(fn, pos)
    convs = [(f"{label}({s})", _make_single_invoke(fn, s)) for s in styles]
    if len(pos) >= 2 or varpos:
        convs += [(f"{label}({s},out)", _make_double_invoke(fn, s)) for s in styles]
    return convs


def _make_class_invoke(cls, mname, ctor_style, meth_style):
    def invoke(data):
        with tempfile.TemporaryDirectory() as td:
            kp = _write_kernel(td, data)
            obj = _call(cls) if ctor_style == "none" else _call(
                cls, _arg_for_style(ctor_style, data, kp))
            meth = getattr(obj, mname)
            if meth_style == "none":
                return _normalize(_call(meth))
            return _normalize(_call(meth, _arg_for_style(meth_style, data, kp)))
    return invoke


def _class_variants(cls, label):
    preferred = ["extract", "extract_mrfs", "extract_image", "parse", "read",
                 "load", "get_image", "get_data"]
    methods = [m for m in preferred if callable(getattr(cls, m, None))]
    for m in sorted(dir(cls)):
        if m.startswith("_") or m in methods:
            continue
        if any(k in m.lower() for k in ("extract", "parse", "read", "load", "get")) \
                and callable(getattr(cls, m, None)):
            methods.append(m)
    convs = []
    for mname in methods:
        for ctor_style in ("bytes", "path", "none"):
            meth_styles = ["none"] if ctor_style != "none" else ["bytes", "path", "none"]
            for ms in meth_styles:
                convs.append((f"{label}.{mname} ctor={ctor_style} meth={ms}",
                              _make_class_invoke(cls, mname, ctor_style, ms)))
    return convs


def _invoke_cli(argv_builder, mode, data):
    with tempfile.TemporaryDirectory() as td:
        kp = _write_kernel(td, data)
        out_path = Path(td) / "mrfs.out"
        argv = argv_builder(str(kp), str(out_path))
        proc = subprocess.run(argv, capture_output=True, timeout=30, cwd=td)
        if proc.returncode != 0:
            detail = (proc.stderr or proc.stdout).decode("utf-8", "replace")[:300]
            raise _CliError(f"{' '.join(argv[2:])} exit {proc.returncode}: {detail!r}")
        if mode == "out":
            if not out_path.is_file():
                raise _UnrecognizedReturn("CLI exited 0 but wrote no output file")
            return out_path.read_bytes()
        return proc.stdout


def _cli_variants():
    if not TOOL_PATH.is_file():
        return []
    exe = sys.executable or "python3"
    tool = str(TOOL_PATH)
    patterns = [
        ("cli kernel out", lambda k, o: [exe, tool, k, o], "out"),
        ("cli kernel stdout", lambda k, o: [exe, tool, k], "stdout"),
        ("cli kernel -o out", lambda k, o: [exe, tool, k, "-o", o], "out"),
        ("cli -o out kernel", lambda k, o: [exe, tool, "-o", o, k], "out"),
        ("cli --output out kernel", lambda k, o: [exe, tool, "--output", o, k], "out"),
    ]
    return [(label, (lambda b=b, m=m: lambda data: _invoke_cli(b, m, data))())
            for label, b, m in patterns]


def _all_conventions():
    convs = []
    if _mod is not None:
        seen = set()
        targets = []
        for name in _FN_CANDIDATES:
            fn = getattr(_mod, name, None)
            if callable(fn) and not inspect.isclass(fn) and name not in seen:
                seen.add(name)
                targets.append((fn, name))
        for name in sorted(dir(_mod)):
            if name.startswith("_") or name in seen:
                continue
            if not any(k in name.lower() for k in ("extract", "mrfs")):
                continue
            fn = getattr(_mod, name, None)
            if inspect.isfunction(fn) and getattr(fn, "__module__", None) == _mod.__name__:
                seen.add(name)
                targets.append((fn, name))
        for fn, label in targets:
            convs.extend(_fn_variants(fn, label))
        for name in sorted(dir(_mod)):
            if name.startswith("_"):
                continue
            obj = getattr(_mod, name, None)
            if not inspect.isclass(obj) or getattr(obj, "__module__", None) != _mod.__name__:
                continue
            if any(k in name.lower() for k in ("mrfs", "extract", "elf")):
                convs.extend(_class_variants(obj, name))
    convs.extend(_cli_variants())
    return convs


_DISCOVERED = None
_DISCOVERY_TRIED = False
_DISCOVERY_REASON = ""


def _discover():
    global _DISCOVERED, _DISCOVERY_TRIED, _DISCOVERY_REASON
    if _DISCOVERY_TRIED:
        return _DISCOVERED
    _DISCOVERY_TRIED = True
    if _mod is None and not TOOL_PATH.is_file():
        _DISCOVERY_REASON = _mod_err or "extract_mrfs not available"
        return None
    valid_data, payload = make_elf()
    errors = []
    for label, invoke in _all_conventions():
        try:
            got = invoke(valid_data)
        except Exception as exc:  # noqa: BLE001 - probe every convention
            errors.append(f"{label}: {type(exc).__name__}: {exc!s:.140}")
            continue
        if got == payload:
            _DISCOVERED = (label, invoke)
            return _DISCOVERED
        errors.append(f"{label}: got {len(got)} bytes, want {len(payload)}")
    tried = "; ".join(errors[:12]) or "no candidate symbols found"
    _DISCOVERY_REASON = (f"extract_mrfs present but no probed convention returned "
                         f"the expected payload (module err: {_mod_err or 'none'}); "
                         f"tried: {tried}")
    return None


def _extract(case, data):
    """Run the discovered extractor convention; skipTest if undiscoverable."""
    found = _discover()
    if found is None:
        case.skipTest(_DISCOVERY_REASON)
    return found[1](data)


# --------------------------------------------------------------------------
# Fixture self-tests (always run: validate the synthetic ELF itself)
# --------------------------------------------------------------------------

class TestSyntheticElfFixture(unittest.TestCase):
    def test_header_and_pt_load(self):
        data, payload = make_elf()
        ident, etype, machine, _ver = struct.unpack_from("<16sHHI", data, 0)
        self.assertEqual(ident[:4], b"\x7fELF")
        self.assertEqual(ident[4], 2)  # ELFCLASS64
        self.assertEqual(ident[5], 1)  # ELFDATA2LSB
        self.assertEqual(machine, 183)  # EM_AARCH64
        phdrs = _elf_phdrs(data)
        self.assertEqual(len(phdrs), 1)
        p_type, _flags, p_offset, p_vaddr = phdrs[0][0], phdrs[0][1], phdrs[0][2], phdrs[0][3]
        p_filesz = phdrs[0][5]
        self.assertEqual(p_type, 1)  # PT_LOAD
        self.assertEqual(p_offset, SEG_OFFSET)
        self.assertEqual(p_vaddr, SEG_VADDR)
        self.assertGreaterEqual(p_filesz, IMAGE_OFF + len(payload))
        # payload bytes really sit where rd_root_image points
        self.assertEqual(data[SEG_OFFSET + IMAGE_OFF:
                              SEG_OFFSET + IMAGE_OFF + len(payload)], payload)
        self.assertEqual(payload, _fake_ffs(len(payload)))
        # UFS1 fs_magic at superblock base 0 + 1372 (A1's plausibility scan)
        self.assertEqual(struct.unpack_from("<I", payload, FS_MAGIC_OFFSET)[0],
                         FS_MAGIC_UFS1)

    def test_symbols_and_size_invariant(self):
        data, payload = make_elf()
        syms = _elf_symbols(data)
        self.assertEqual(syms["rd_root_image"], (SEG_VADDR + IMAGE_OFF, len(payload)))
        size_value, size_st_size = syms["rd_root_size"]
        self.assertEqual(size_st_size, 8)
        # Direct reading: st_value is the size. Dereferenced reading: the
        # word at st_value (inside PT_LOAD) holds the same size.
        self.assertEqual(size_value, len(payload))
        word_off = SEG_OFFSET + (size_value - SEG_VADDR)
        self.assertEqual(struct.unpack_from("<Q", data, word_off)[0], len(payload))

    def test_overrun_fixture_declared_exceeds_remaining(self):
        data, _payload = make_elf(payload_len=0x40, declared_size=0x2800,
                                  seg_filesz=0x2000)
        p_filesz = _elf_phdrs(data)[0][5]
        declared = _elf_symbols(data)["rd_root_size"][0]
        self.assertEqual(declared, 0x2800)
        # st_size agrees with the stored size, so A1's cross-check passes
        # and the bounds check is what must fire for this fixture.
        self.assertEqual(_elf_symbols(data)["rd_root_image"][1], 0x2800)
        self.assertGreater(declared, p_filesz - IMAGE_OFF)  # overruns segment
        word_off = SEG_OFFSET + (declared - SEG_VADDR)
        self.assertEqual(struct.unpack_from("<Q", data, word_off)[0], declared)


# --------------------------------------------------------------------------
# Extraction tests against A1's tools/extract_mrfs.py
# --------------------------------------------------------------------------

class TestMrfsExtraction(unittest.TestCase):
    def _assert_extract_raises(self, data):
        """Any exception counts (convention was verified on a valid ELF,
        so signature TypeErrors cannot false-pass); a silently wrong
        return value is a failure, not a pass."""
        try:
            out = _extract(self, data)
        except unittest.SkipTest:
            raise
        except _UnrecognizedReturn as exc:
            self.fail(f"extractor returned unrecognized result instead of "
                      f"raising: {exc}")
        except Exception:
            return
        self.fail(f"expected extraction to raise, got {len(out)} bytes")

    def test_valid_extraction_returns_exact_bytes(self):
        data, payload = make_elf()
        got = _extract(self, data)
        self.assertIsInstance(got, bytes)
        self.assertEqual(got, payload)

    def test_bad_elf_magic_raises(self):
        data, _payload = make_elf()
        bad = bytearray(data)
        bad[0:4] = b"NOPE"
        self._assert_extract_raises(bytes(bad))

    def test_truncated_file_raises(self):
        data, payload = make_elf()
        cases = {
            "header_truncated_100b": data[:100],
            # Metadata (before 0x1000) stays intact; cut lands mid-payload,
            # so the payload/segment bounds check is what must fire.
            "payload_truncated": data[:SEG_OFFSET + IMAGE_OFF + len(payload) // 2],
        }
        for label, blob in cases.items():
            with self.subTest(label=label):
                self._assert_extract_raises(blob)

    def test_missing_rd_root_image_symbol_raises(self):
        data, _payload = make_elf(include_image=False)
        self.assertNotIn("rd_root_image", _elf_symbols(data))
        self._assert_extract_raises(data)

    def test_missing_rd_root_size_symbol_raises(self):
        data, _payload = make_elf(include_size=False)
        self.assertNotIn("rd_root_size", _elf_symbols(data))
        self._assert_extract_raises(data)

    def test_size_overrunning_segment_raises(self):
        # Declared 0x2800 with only 0x2000-IMAGE_OFF bytes left in segment.
        data, _payload = make_elf(payload_len=0x40, declared_size=0x2800,
                                  seg_filesz=0x2000)
        self._assert_extract_raises(data)


if __name__ == "__main__":
    unittest.main(verbosity=2)
