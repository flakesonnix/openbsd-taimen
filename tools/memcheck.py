#!/usr/bin/env python3
"""Detect overlaps between boot components in a memory layout (stdlib only).

Usage:
    memcheck.py layout.json
    memcheck.py layout.txt        # lines:  name start size   (# comments ok)
    memcheck.py payload.elf       # ELF64 PT_LOADs, via regions_from_elf()

JSON layout: {"regions": [{"name": ..., "start": ..., "size": ...}, ...]}
`start`/`size` (or `end`) may be ints or hex/dec strings ("0x80008000").
A bare JSON list of regions is also accepted. Ranges are half-open
[start, start+size): adjacent regions do not overlap, size-0 never does.

Prints the regions sorted by start, then one OVERLAP line per intersecting
pair. Exit 0 = clean, 1 = overlaps found, 2 = bad input / usage.
"""

import json
import struct
import sys

PT_LOAD = 1


class MemcheckError(ValueError):
    pass


def _num(value, what):
    if isinstance(value, bool):
        raise MemcheckError(f"{what}: not a number: {value!r}")
    if isinstance(value, int):
        n = value
    elif isinstance(value, str):
        s = value.strip().replace("_", "")
        try:
            n = int(s, 0)
        except ValueError:
            raise MemcheckError(f"{what}: not a number: {value!r}") from None
    else:
        raise MemcheckError(f"{what}: not a number: {value!r}")
    if n < 0:
        raise MemcheckError(f"{what}: negative value: {value!r}")
    return n


def normalize_regions(regions):
    """Validate `regions`; return sorted dicts {name,start,size,end} (ints)."""
    if isinstance(regions, dict) and isinstance(regions.get("regions"), list):
        regions = regions["regions"]
    if not isinstance(regions, (list, tuple)):
        raise MemcheckError("regions must be a list")
    out = []
    for i, r in enumerate(regions):
        if isinstance(r, dict):
            name = r.get("name")
            start = r.get("start", r.get("addr", r.get("address")))
            size = r.get("size", r.get("length", r.get("len")))
            end = r.get("end")
            if name is None:
                name = f"region{i}"
            if start is None and size is None and end is not None:
                raise MemcheckError(f"region {name!r}: missing start")
        elif isinstance(r, (list, tuple)) and len(r) == 3:
            name, start, size = r
            end = None
        else:
            raise MemcheckError(f"region {i}: expected mapping or (name,start,size)")
        if not isinstance(name, str) or not name:
            raise MemcheckError(f"region {i}: bad name {name!r}")
        if start is None:
            raise MemcheckError(f"region {name!r}: missing start")
        start = _num(start, f"{name}.start")
        if size is not None:
            size = _num(size, f"{name}.size")
        elif end is not None:
            end = _num(end, f"{name}.end")
            size = end - start
            if size < 0:
                raise MemcheckError(f"{name}: end < start")
        else:
            raise MemcheckError(f"region {name!r}: missing size")
        out.append({"name": name, "start": start, "size": size,
                    "end": start + size})
    out.sort(key=lambda r: (r["start"], r["end"], r["name"]))
    return out


def check_overlaps(regions):
    """Return [(a, b), ...] for each intersecting pair of regions.

    `regions` is any input accepted by normalize_regions(); `a`/`b` are
    normalized dicts (name/start/size/end, ints) in start order. Ranges are
    half-open, so touching at a boundary is not an overlap.
    """
    regs = normalize_regions(regions)
    pairs = []
    for i, a in enumerate(regs):
        if a["size"] == 0:
            continue
        for b in regs[i + 1:]:
            if b["start"] >= a["end"]:
                break  # sorted by start: nothing later can hit `a`
            if b["size"] and b["start"] < a["end"] and a["start"] < b["end"]:
                pairs.append((a, b))
    return pairs


def parse_text_layout(text):
    """Parse 'name start size' lines (# comments and blank lines ignored)."""
    regs = []
    for lineno, line in enumerate(text.splitlines(), 1):
        line = line.split("#", 1)[0].strip()
        if not line:
            continue
        parts = line.split()
        if len(parts) != 3:
            raise MemcheckError(f"line {lineno}: expected 'name start size'")
        regs.append({"name": parts[0], "start": parts[1], "size": parts[2]})
    return normalize_regions(regs)


def load_layout(path):
    """Load a JSON / text layout file (or ELF64) into normalized regions."""
    with open(path, "rb") as fh:
        data = fh.read()
    if data[:4] == b"\x7fELF":
        return regions_from_elf(path)
    text = data.decode("utf-8", "strict")
    stripped = text.strip()
    if stripped.startswith(("{", "[")):
        try:
            doc = json.loads(text)
        except json.JSONDecodeError as exc:
            raise MemcheckError(f"bad JSON: {exc}") from None
        if isinstance(doc, dict) and "regions" not in doc and doc and \
                all(isinstance(v, dict) for v in doc.values()):
            doc = {"regions": [{"name": k, **v} for k, v in doc.items()]}
        return normalize_regions(doc)
    return parse_text_layout(text)


def regions_from_elf(path):
    """ELF64 PT_LOAD segments as regions {name: segN, start: p_paddr,
    size: p_memsz} (sorted). Names count PT_LOADs only, in header order."""
    with open(path, "rb") as fh:
        data = fh.read()
    if len(data) < 64 or data[:4] != b"\x7fELF":
        raise MemcheckError("not an ELF file")
    if data[4] != 2:  # EI_CLASS: 2 = 64-bit
        raise MemcheckError("not an ELF64 file")
    endian = "<" if data[5] == 1 else ">" if data[5] == 2 else None
    if endian is None:
        raise MemcheckError("bad ELF data encoding")
    # e_phoff @32 (Q), e_phentsize @54 (H), e_phnum @56 (H)
    phoff = struct.unpack_from(endian + "Q", data, 32)[0]
    phentsize, phnum = struct.unpack_from(endian + "2H", data, 54)
    if phnum == 0xFFFF:
        raise MemcheckError("extended PT_LOAD count (PN_XNUM) unsupported")
    if phentsize < 56:
        raise MemcheckError(f"bad program header entry size {phentsize}")
    regs = []
    for i in range(phnum):
        off = phoff + i * phentsize
        if off + 56 > len(data):
            raise MemcheckError("truncated program header")
        p_type, _flags, _off, _va, p_paddr, _fs, p_memsz, _al = \
            struct.unpack_from(endian + "IIQQQQQQ", data, off)
        if p_type == PT_LOAD:
            regs.append({"name": f"seg{len(regs)}", "start": p_paddr,
                         "size": p_memsz})
    return normalize_regions(regs)


def main(argv=None):
    argv = sys.argv if argv is None else argv
    if len(argv) != 2:
        print("usage: memcheck.py layout.json", file=sys.stderr)
        return 2
    try:
        regs = load_layout(argv[1])
    except (OSError, UnicodeDecodeError, MemcheckError) as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 2
    for r in regs:
        print(f"0x{r['start']:08x}..0x{r['end']:08x} "
              f"({r['size']:#x}) {r['name']}")
    overlaps = check_overlaps(regs)
    for a, b in overlaps:
        lo, hi = max(a["start"], b["start"]), min(a["end"], b["end"])
        print(f"OVERLAP {a['name']} {b['name']} 0x{lo:08x}..0x{hi:08x}")
    return 1 if overlaps else 0


if __name__ == "__main__":
    raise SystemExit(main())
