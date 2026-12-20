#!/usr/bin/env python3
"""Audit an OpenBSD arm64 kernel ELF for the aims/boot-shim load contract.

Stdlib only. Checks (any FAIL -> exit 1; WARN never affects exit unless noted):
  1 ELF64-LE EXEC          EI_CLASS=2, EI_DATA=LE, e_type=ET_EXEC
  2 entry                  == 0xffffff8000200000
  3 PT_LOAD                p_paddr == p_vaddr on every PT_LOAD
  4 first masked offset    first PT_LOAD (p_paddr & 0x7fffffffff) == 0x200000
  5 span                   max masked end (masked paddr + p_memsz) <= 64 MiB
  6 PT_OPENBSD_RANDOMIZE   present (0x65a3dbe6)
  7 rd_root symbols        rd_root_image / rd_root_size values (see below)
  8 file size              non-empty; every PT_LOAD/RANDOMIZE file range in bounds

rd_root policy: if a symtab exists, report rd_root_image (st_value, st_size)
and rd_root_size (st_value, st_size, plus the stored integer read through the
PT_LOAD that maps its VA). Both present, image size > 0, stored size > 0 and
equal -> PASS. Absent symbols, zero size (typical non-ramdisk kernel, e.g.
GENERIC/TAIMEN `bsd`), a single missing symbol, an unreadable stored value,
or a size mismatch -> WARN in default mode. With --require-rd those cases are
FAIL instead (use it for bsd.rd). No symtab at all (stripped kernel) is the
same WARN/FAIL-requirerd treatment: the ramdisk cannot be verified.

Usage: check_kernel_elf.py [--require-rd] KERNEL [KERNEL...]
"""

import argparse
import struct
import sys

ET_EXEC = 2
PT_LOAD = 1
PT_OPENBSD_RANDOMIZE = 0x65A3DBE6
SHT_SYMTAB = 2
SHT_DYNSYM = 11

EXPECTED_ENTRY = 0xFFFFFF8000200000
ADDR_MASK = 0x7FFFFFFFFF
EXPECTED_FIRST_MASKED = 0x200000
MAX_SPAN = 64 * 1024 * 1024

EHDR = struct.Struct("<16sHHIQQQIHHHHHH")  # 64 bytes, ELF64-LE
PHDR = struct.Struct("<IIQQQQQQ")          # 56 bytes
SHDR = struct.Struct("<IIQQQQIIQQ")        # 64 bytes, ELF64 section header
SYM = struct.Struct("<IBBHQQ")             # 24 bytes, ELF64 symbol
PN_XNUM = 0xFFFF


def _parse_sections(data, shoff, shentsize, shnum, phnum):
    """Return (sections, phnum_resolved). Sections are raw SHDR tuples."""
    if shoff == 0 or shentsize < SHDR.size:
        return [], phnum
    if (shnum == 0 or phnum == PN_XNUM) and shoff + SHDR.size <= len(data):
        sec0 = SHDR.unpack_from(data, shoff)
        if shnum == 0:
            shnum = sec0[5]        # sh_size of section 0 holds extended count
        if phnum == PN_XNUM:
            phnum = sec0[7]        # sh_info of section 0 holds extended count
    sections = []
    for i in range(shnum):
        off = shoff + i * shentsize
        if off + SHDR.size > len(data):
            break
        sections.append(SHDR.unpack_from(data, off))
    return sections, phnum


def _find_rd_symbols(data, sections):
    """Return (rd_dict, symtab_symbol_count or None).

    Searches SHT_SYMTAB first, then SHT_DYNSYM as a fallback. rd_dict maps
    name -> (st_value, st_size, st_shndx) for rd_root_image/rd_root_size.
    """
    wanted = ("rd_root_image", "rd_root_size")
    for want_type in (SHT_SYMTAB, SHT_DYNSYM):
        has_table = False
        count_total = 0
        found = {}
        for sec in sections:
            if sec[1] != want_type:
                continue
            has_table = True
            _name, _type, _flags, _addr, offset, size, link, _info, _al, entsize = sec
            entsize = entsize or SYM.size
            if entsize < SYM.size or link >= len(sections):
                continue
            strsec = sections[link]
            strs = data[strsec[4]:strsec[4] + strsec[5]]
            count = size // entsize
            count_total += count
            for j in range(count):
                off = offset + j * entsize
                if off + SYM.size > len(data):
                    break
                st_name, _info_b, _other, st_shndx, st_value, st_size = \
                    SYM.unpack_from(data, off)
                if st_name >= len(strs):
                    continue
                end = strs.find(b"\x00", st_name)
                if end < 0:
                    continue
                name = strs[st_name:end].decode("utf-8", "replace")
                if name in wanted and name not in found:
                    found[name] = (st_value, st_size, st_shndx)
        if has_table:
            return found, count_total
    return {}, None


def _read_at_va(data, loads, va, width):
    """Stored little-endian integer at VA via a PT_LOAD filesz mapping, or None."""
    for seg in loads:
        vaddr, filesz, offset = seg["vaddr"], seg["filesz"], seg["offset"]
        if vaddr <= va < vaddr + filesz:
            foff = offset + (va - vaddr)
            if foff + width <= len(data):
                return int.from_bytes(data[foff:foff + width], "little", signed=False)
            return None
    return None


def check_file(path, require_rd):
    """Check one file, print PASS/FAIL/WARN lines. Return (fails, warns)."""
    fails = 0
    warns = 0
    print(f"== {path}")

    def verdict(kind, text):
        nonlocal fails, warns
        print(f"{kind} {text}")
        if kind == "FAIL":
            fails += 1
        elif kind == "WARN":
            warns += 1

    def result():
        state = "PASS" if fails == 0 else "FAIL"
        print(f"RESULT {path}: {state} ({fails} FAIL, {warns} WARN)")
        return fails, warns

    try:
        with open(path, "rb") as fh:
            data = fh.read()
    except OSError as exc:
        verdict("FAIL", f"0 file open: cannot read: {exc}")
        return result()

    # 1. ELF64-LE EXEC header. Wrong class/data makes the LE layout below
    #    meaningless, so stop there; a wrong e_type still parses as ELF64-LE.
    if len(data) < EHDR.size or data[:4] != b"\x7fELF":
        verdict("FAIL", "1 ELF64-LE EXEC: bad magic or truncated ELF header "
                        f"(size={len(data)})")
        return result()
    (_ident, e_type, e_machine, _ver, e_entry, e_phoff, e_shoff, _flags,
     _ehsize, e_phentsize, e_phnum, e_shentsize, e_shnum, _shstrndx) = \
        EHDR.unpack_from(data, 0)
    ei_class, ei_data = data[4], data[5]
    class_ok = ei_class == 2 and ei_data == 1
    type_ok = e_type == ET_EXEC
    verdict("PASS" if (class_ok and type_ok) else "FAIL",
            f"1 ELF64-LE EXEC: class={'ELF64' if ei_class == 2 else ei_class} "
            f"data={'LE' if ei_data == 1 else ei_data} type={e_type} "
            f"(EXEC={ET_EXEC}) machine=0x{e_machine:x}")
    if not class_ok:
        return result()

    # Program headers (PT_LOAD / PT_OPENBSD_RANDOMIZE).
    sections, e_phnum = _parse_sections(data, e_shoff, e_shentsize, e_shnum, e_phnum)
    loads = []
    randomize = []
    if e_phoff == 0 or e_phnum == 0 or e_phentsize < PHDR.size:
        verdict("FAIL", f"3 PT_LOAD paddr==vaddr: no usable program headers "
                        f"(phoff={e_phoff} phnum={e_phnum} phentsize={e_phentsize})")
        verdict("FAIL", "4 first masked offset: no PT_LOAD")
        verdict("FAIL", "5 span: no PT_LOAD")
        verdict("FAIL", "6 PT_OPENBSD_RANDOMIZE: no program headers")
        verdict("FAIL" if require_rd else "WARN",
                "7 rd_root symbols: no program headers to map rd_root_size; "
                "cannot verify embedded ramdisk"
                + (" (--require-rd)" if require_rd else ""))
        verdict("FAIL" if data else "PASS",
                f"8 file size: {len(data)} bytes")
        return result()
    for i in range(e_phnum):
        off = e_phoff + i * e_phentsize
        if off + PHDR.size > len(data):
            verdict("FAIL", f"1 ELF64-LE EXEC: truncated program header {i}")
            return result()
        p_type, _pflags, p_offset, p_vaddr, p_paddr, p_filesz, p_memsz, _align = \
            PHDR.unpack_from(data, off)
        seg = {"type": p_type, "offset": p_offset, "vaddr": p_vaddr,
               "paddr": p_paddr, "filesz": p_filesz, "memsz": p_memsz}
        if p_type == PT_LOAD:
            loads.append(seg)
        elif p_type == PT_OPENBSD_RANDOMIZE:
            randomize.append(seg)

    # 2. Entry point.
    verdict("PASS" if e_entry == EXPECTED_ENTRY else "FAIL",
            f"2 entry: 0x{e_entry:x} (expected 0x{EXPECTED_ENTRY:x})")

    # 3. PT_LOAD paddr == vaddr.
    mismatched = [i for i, s in enumerate(loads) if s["paddr"] != s["vaddr"]]
    if not loads:
        verdict("FAIL", "3 PT_LOAD paddr==vaddr: no PT_LOAD segments")
    elif mismatched:
        detail = ", ".join(
            f"LOAD[{i}] vaddr=0x{loads[i]['vaddr']:x} paddr=0x{loads[i]['paddr']:x}"
            for i in mismatched)
        verdict("FAIL", f"3 PT_LOAD paddr==vaddr: {len(loads) - len(mismatched)}/"
                        f"{len(loads)} match; mismatches: {detail}")
    else:
        verdict("PASS", f"3 PT_LOAD paddr==vaddr: {len(loads)}/{len(loads)} "
                        f"LOAD segments VA==PA")

    # 4. First masked offset (mask strips the KERNBASE VA tag for shim loads).
    if not loads:
        verdict("FAIL", "4 first masked offset: no PT_LOAD")
    else:
        first_masked = loads[0]["paddr"] & ADDR_MASK
        min_masked = min(s["paddr"] & ADDR_MASK for s in loads)
        verdict("PASS" if first_masked == EXPECTED_FIRST_MASKED else "FAIL",
                f"4 first masked offset: {first_masked:#x} "
                f"(p_paddr & 0x7fffffffff, expected 0x{EXPECTED_FIRST_MASKED:x}; "
                f"min masked={min_masked:#x})")

    # 5. Span: furthest masked end over PT_LOAD memsz must fit the 64 MiB block.
    if not loads:
        verdict("FAIL", "5 span: no PT_LOAD")
    else:
        span_mem = max((s["paddr"] & ADDR_MASK) + s["memsz"] for s in loads)
        span_file = max((s["paddr"] & ADDR_MASK) + s["filesz"] for s in loads)
        verdict("PASS" if span_mem <= MAX_SPAN else "FAIL",
                f"5 span: max masked end={span_mem:#x} ({span_mem} B, "
                f"{span_mem / 1048576:.2f} MiB; filesz-based {span_file:#x}) "
                f"<= {MAX_SPAN} (64 MiB)")

    # 6. PT_OPENBSD_RANDOMIZE presence.
    if randomize:
        seg = randomize[0]
        verdict("PASS", f"6 PT_OPENBSD_RANDOMIZE (0x{PT_OPENBSD_RANDOMIZE:x}): "
                        f"present count={len(randomize)} "
                        f"masked=0x{seg['paddr'] & ADDR_MASK:x} "
                        f"filesz={seg['filesz']:#x} memsz={seg['memsz']:#x}")
    else:
        verdict("FAIL", f"6 PT_OPENBSD_RANDOMIZE (0x{PT_OPENBSD_RANDOMIZE:x}): absent")

    # 7. rd_root symbols (present+values when a symtab exists; policy above).
    rd_kind = "FAIL" if require_rd else "WARN"
    rd_suffix = " (--require-rd)" if require_rd else \
        " (use --require-rd to require an embedded ramdisk)"
    found, symcount = _find_rd_symbols(data, sections)
    if symcount is None:
        verdict(rd_kind, "7 rd_root symbols: no SHT_SYMTAB; stripped kernel, "
                         f"embedded ramdisk cannot be verified{rd_suffix}")
    else:
        img = found.get("rd_root_image")
        siz = found.get("rd_root_size")
        parts = []
        if img is not None:
            parts.append(f"rd_root_image value=0x{img[0]:x} size={img[1]} "
                         f"(0x{img[1]:x}) shndx={img[2]}")
        if siz is not None:
            width = 8 if siz[1] == 8 else 4
            stored = _read_at_va(data, loads, siz[0], width)
            stored_s = f" stored_u{width * 8}={stored}" if stored is not None \
                else " stored=<unreadable via PT_LOAD>"
            parts.append(f"rd_root_size value=0x{siz[0]:x} size={siz[1]}"
                         f" shndx={siz[2]}{stored_s}")
        desc = "; ".join(parts) if parts else "<absent>"
        if img is None or siz is None:
            verdict(rd_kind, f"7 rd_root symbols: symtab present ({symcount} "
                             f"symbols) but rd_root_image/rd_root_size not both "
                             f"present: {desc}; non-ramdisk kernel (no embedded "
                             f"rd){rd_suffix}")
        else:
            width = 8 if siz[1] == 8 else 4
            stored = _read_at_va(data, loads, siz[0], width)
            if img[1] == 0 or stored == 0:
                verdict(rd_kind, f"7 rd_root symbols: {desc}; zero-sized embedded "
                                 f"ramdisk (rd_root_image size={img[1]}, stored "
                                 f"rd_root_size={stored}){rd_suffix}")
            elif stored is None:
                verdict(rd_kind, f"7 rd_root symbols: {desc}; stored rd_root_size "
                                 f"unreadable through PT_LOAD{rd_suffix}")
            elif stored != img[1]:
                verdict(rd_kind, f"7 rd_root symbols: {desc}; size mismatch "
                                 f"(stored rd_root_size={stored} != "
                                 f"rd_root_image size={img[1]}){rd_suffix}")
            else:
                verdict("PASS", f"7 rd_root symbols: {desc}; embedded ramdisk "
                                f"size={img[1]} bytes")

    # 8. File size and segment file bounds.
    out_of_bounds = [f"offset 0x{s['offset']:x}+filesz 0x{s['filesz']:x}"
                     for s in loads + randomize
                     if s["offset"] + s["filesz"] > len(data)]
    size_ok = len(data) > 0 and not out_of_bounds
    extra = f"; out of bounds: {', '.join(out_of_bounds)}" if out_of_bounds else \
        "; all PT_LOAD/RANDOMIZE file ranges within file"
    verdict("PASS" if size_ok else "FAIL",
            f"8 file size: {len(data)} bytes ({len(data) / 1048576:.2f} MiB){extra}")

    return result()


def main(argv=None):
    ap = argparse.ArgumentParser(
        description="Audit OpenBSD arm64 kernel ELF entry/segments/span/"
                    "PT_OPENBSD_RANDOMIZE/rd_root symbols/file size.")
    ap.add_argument("files", nargs="+", help="kernel ELF file(s), e.g. bsd.rd bsd")
    ap.add_argument("--require-rd", action="store_true",
                    help="make absent/zero/mismatched rd_root ramdisk symbols a "
                         "FAIL (default: WARN, exit unaffected)")
    args = ap.parse_args(argv)
    total_fails = 0
    total_warns = 0
    for path in args.files:
        fails, warns = check_file(path, args.require_rd)
        total_fails += fails
        total_warns += warns
    print(f"OVERALL: {'PASS' if total_fails == 0 else 'FAIL'} "
          f"({total_fails} FAIL, {total_warns} WARN)")
    return 1 if total_fails else 0


if __name__ == "__main__":
    raise SystemExit(main())
