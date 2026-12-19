#!/usr/bin/env python3
"""Host-side FDT (flattened device tree blob) validator/checker (stdlib only).

Usage: fdt_check.py [--human] file.dtb [file2.dtb ...]
Default output is JSON (single object for one file, array for several).
Malformed input -> error JSON on stderr, exit 2, never a traceback.
``parse_fdt(data) -> dict`` raises ``FdtError`` for tests.
"""
import json
import struct
import sys

FDT_MAGIC = 0xD00DFEED
FDT_BEGIN_NODE, FDT_END_NODE, FDT_PROP, FDT_NOP, FDT_END = 1, 2, 3, 4, 9
HEADER_SIZE = 40  # 10 big-endian u32 fields


class FdtError(ValueError):
    """Malformed FDT blob."""


def _align_up(value, alignment):
    return (value + alignment - 1) & ~(alignment - 1)


def _u32(data, offset):
    return struct.unpack_from(">I", data, offset)[0]


def _string_at(block, offset, what):
    if offset >= len(block):
        raise FdtError(f"string offset {offset} out of bounds for {what} "
                       f"(strings block size {len(block)})")
    end = block.find(b"\x00", offset)
    if end < 0:
        raise FdtError(f"unterminated string at strings offset {offset} ({what})")
    return block[offset:end].decode("utf-8", "replace")


def _parse_header(data):
    if len(data) < 4:
        raise FdtError("truncated header: file shorter than magic")
    magic = _u32(data, 0)
    if magic != FDT_MAGIC:
        raise FdtError(f"bad magic {magic:#010x}, expected {FDT_MAGIC:#010x}")
    if len(data) < HEADER_SIZE:
        raise FdtError(f"truncated header: {len(data)} bytes, need {HEADER_SIZE}")
    (magic, totalsize, off_s, off_str, off_rsv, version, last_comp,
     boot_cpuid, size_str, size_s) = struct.unpack_from(">10I", data, 0)
    hdr = dict(magic=magic, totalsize=totalsize, off_dt_struct=off_s,
               off_dt_strings=off_str, off_mem_rsvmap=off_rsv, version=version,
               last_comp_version=last_comp, boot_cpuid_phys=boot_cpuid,
               size_dt_strings=size_str, size_dt_struct=size_s,
               file_size=len(data))
    if totalsize < HEADER_SIZE:
        raise FdtError(f"invalid totalsize {totalsize} (< header size)")
    if totalsize > len(data):
        raise FdtError(f"totalsize {totalsize} exceeds file size {len(data)}")
    for label, off, size in (("struct block", off_s, size_s),
                             ("strings block", off_str, size_str)):
        if off > totalsize or size > totalsize - off:
            raise FdtError(f"{label} [{off}, {off + size}) exceeds totalsize {totalsize}")
    if off_rsv > totalsize:
        raise FdtError(f"off_mem_rsvmap {off_rsv} exceeds totalsize {totalsize}")
    if off_s % 4:
        raise FdtError(f"misaligned off_dt_struct {off_s} (not 4-byte aligned)")
    if size_s == 0:
        raise FdtError("truncated: size_dt_struct is 0")
    return hdr


def _parse_tree(data, hdr):
    """Build {name, props{name:bytes}, children[]} from the struct block."""
    base, end = hdr["off_dt_struct"], hdr["off_dt_struct"] + hdr["size_dt_struct"]
    strings = data[hdr["off_dt_strings"]:hdr["off_dt_strings"] + hdr["size_dt_strings"]]
    root, stack, pos, seen_end = None, [], base, False
    while pos < end:
        if (pos - base) % 4:
            raise FdtError(f"misaligned token at struct offset {pos - base}")
        if pos + 4 > end:
            raise FdtError("truncated: token runs past end of struct block")
        token = _u32(data, pos)
        pos += 4
        if token == FDT_BEGIN_NODE:
            nul = data.find(b"\x00", pos, end)
            if nul < 0:
                raise FdtError("truncated: unterminated node name in struct block")
            node = {"name": data[pos:nul].decode("utf-8", "replace"),
                    "props": {}, "children": []}
            pos = base + _align_up(nul + 1 - base, 4)
            if pos > end:
                raise FdtError("truncated: node name padding past struct block")
            if stack:
                stack[-1]["children"].append(node)
            elif root is None:
                root = node
            else:
                raise FdtError("multiple root nodes")
            stack.append(node)
        elif token == FDT_END_NODE:
            if not stack:
                raise FdtError("FDT_END_NODE without matching BEGIN_NODE")
            stack.pop()
        elif token == FDT_PROP:
            if not stack:
                raise FdtError("FDT_PROP outside any node")
            if pos + 8 > end:
                raise FdtError("truncated: property header past struct block")
            length, nameoff = struct.unpack_from(">2I", data, pos)
            name = _string_at(strings, nameoff, "property name")
            if not name:
                raise FdtError(f"empty property name at strings offset {nameoff}")
            value_start, value_end = pos + 8, pos + 8 + length
            if value_end > end:
                raise FdtError(f"truncated: property {name!r} value exceeds struct block end")
            stack[-1]["props"][name] = data[value_start:value_end]
            pos = base + _align_up(value_end - base, 4)
            if pos > end:
                raise FdtError(f"truncated: property {name!r} padding past struct block")
        elif token == FDT_NOP:
            continue
        elif token == FDT_END:
            seen_end = True
            break
        else:
            raise FdtError(f"unknown token {token:#x} at struct offset {pos - base - 4}")
    if not seen_end:
        raise FdtError("truncated: no FDT_END token in struct block")
    if stack:
        raise FdtError("truncated: unclosed node(s) at FDT_END: " +
                       ", ".join(n["name"] or "/" for n in stack))
    if root is None:
        raise FdtError("no root node in struct block")
    return root


def _prop_string(raw):
    return raw.split(b"\x00", 1)[0].decode("utf-8", "replace")


def _prop_strlist(raw):
    return [s.decode("utf-8", "replace") for s in raw.split(b"\x00") if s]


def _cells(raw, what):
    if len(raw) % 4:
        raise FdtError(f"{what}: length {len(raw)} is not a multiple of 4")
    return struct.unpack(f">{len(raw) // 4}I", raw) if raw else ()


def _combine(cells):
    value = 0
    for cell in cells:
        value = (value << 32) | cell
    return value


def _cell_value(raw, what):
    """A single u32/u64 BE property value (e.g. linux,initrd-start)."""
    cells = _cells(raw, what)
    if not cells or len(cells) > 2:
        raise FdtError(f"{what}: expected 4 or 8 bytes, got {len(raw)}")
    return _combine(cells)


def _cell_count(node, root, prop, what):
    """#address-cells/#size-cells: node's prop, else root's, else 1."""
    for source in (node, root):
        if prop in source["props"]:
            cells = _cells(source["props"][prop], what)
            if len(cells) != 1:
                raise FdtError(f"{what}: expected one cell, got {len(cells)}")
            return cells[0]
    return 1


def _reg_ranges(node, addr_cells, size_cells, what):
    if "reg" not in node["props"]:
        return []
    cells = _cells(node["props"]["reg"], what)
    stride = addr_cells + size_cells
    if stride == 0:
        if cells:
            raise FdtError(f"{what}: reg present but #cells sum to 0")
        return []
    if len(cells) % stride:
        raise FdtError(f"{what}: reg has {len(cells)} cells, not a multiple of "
                       f"#address-cells+#size-cells ({stride})")
    return [{"addr": hex(_combine(cells[i:i + addr_cells])),
             "size": hex(_combine(cells[i + addr_cells:i + stride]))}
            for i in range(0, len(cells), stride)]


def _child(node, base_name):
    if node is None:
        return None
    for kid in node["children"]:
        if kid["name"].split("@", 1)[0] == base_name:
            return kid
    return None


def parse_fdt(data):
    """Parse an FDT blob into a JSON-serializable dict. Raises FdtError."""
    if not isinstance(data, (bytes, bytearray)):
        raise FdtError(f"expected bytes, got {type(data).__name__}")
    data = bytes(data)
    hdr = _parse_header(data)
    root = _parse_tree(data, hdr)
    chosen_node = _child(root, "chosen")
    chosen = {}
    if chosen_node is not None:
        for prop in ("bootargs", "stdout-path"):
            if prop in chosen_node["props"]:
                chosen[prop] = _prop_string(chosen_node["props"][prop])
        for prop in ("linux,initrd-start", "linux,initrd-end"):
            if prop in chosen_node["props"]:
                chosen[prop] = hex(_cell_value(chosen_node["props"][prop],
                                                f"/chosen {prop}"))
    memory_node = _child(root, "memory")
    memory = []
    if memory_node is not None:
        memory = _reg_ranges(
            memory_node,
            _cell_count(memory_node, root, "#address-cells", "/memory #address-cells"),
            _cell_count(memory_node, root, "#size-cells", "/memory #size-cells"),
            "/memory reg")
    reserved_memory = []
    rmem_node = _child(root, "reserved-memory")
    if rmem_node is not None:
        a_cells = _cell_count(rmem_node, root, "#address-cells", "/reserved-memory #address-cells")
        s_cells = _cell_count(rmem_node, root, "#size-cells", "/reserved-memory #size-cells")
        for kid in rmem_node["children"]:
            ranges = _reg_ranges(kid, a_cells, s_cells, f"/reserved-memory/{kid['name']} reg")
            no_map = "no-map" in kid["props"]
            for rng in ranges or [{"addr": None, "size": None}]:
                reserved_memory.append({"name": kid["name"], "addr": rng["addr"],
                                        "size": rng["size"], "no_map": no_map})
    aliases, aliases_node = {}, _child(root, "aliases")
    if aliases_node is not None:
        for name, raw in aliases_node["props"].items():
            if name.startswith("serial"):
                aliases[name] = _prop_string(raw)
    return {
        "magic_ok": True, "magic": hex(hdr["magic"]), "totalsize": hdr["totalsize"],
        "file_size": hdr["file_size"], "version": hdr["version"],
        "last_comp_version": hdr["last_comp_version"],
        "boot_cpuid_phys": hdr["boot_cpuid_phys"],
        "off_dt_struct": hdr["off_dt_struct"], "off_dt_strings": hdr["off_dt_strings"],
        "off_mem_rsvmap": hdr["off_mem_rsvmap"],
        "size_dt_strings": hdr["size_dt_strings"], "size_dt_struct": hdr["size_dt_struct"],
        "root": {
            "compatible": (_prop_strlist(root["props"]["compatible"])
                           if "compatible" in root["props"] else None),
            "model": (_prop_string(root["props"]["model"])
                      if "model" in root["props"] else None)},
        "chosen": chosen, "memory": memory,
        "reserved_memory": reserved_memory, "aliases": aliases,
    }


def _human_line(record):
    chosen = record["chosen"]
    return "\n".join([
        f"{record.get('file', '<dtb>')}: magic_ok={str(record['magic_ok']).lower()} "
        f"totalsize={record['totalsize']} version={record['version']} "
        f"off_dt_struct={record['off_dt_struct']} off_dt_strings={record['off_dt_strings']} "
        f"size_dt_strings={record['size_dt_strings']}",
        f"  root compatible={record['root']['compatible']} model={record['root']['model']!r}",
        f"  /chosen {chosen or '(absent)'}",
        f"  /memory {record['memory'] or '(none)'}",
        f"  /reserved-memory {record['reserved_memory'] or '(none)'}",
        f"  aliases {record['aliases'] or '(none)'}",
    ])


def main(argv):
    human = "--human" in argv[1:]
    paths = [a for a in argv[1:] if a not in ("--human", "--json")]
    if not paths or any(a.startswith("-") for a in paths):
        print("usage: fdt_check.py [--human] file.dtb [file2.dtb ...]", file=sys.stderr)
        return 2
    records, status = [], 0
    for path in paths:
        try:
            with open(path, "rb") as fh:
                record = {"file": path, **parse_fdt(fh.read())}
        except FdtError as exc:
            print(json.dumps({"file": path, "error": str(exc)}), file=sys.stderr)
            status = 2
            continue
        except OSError as exc:
            print(json.dumps({"file": path, "error": str(exc)}), file=sys.stderr)
            status = 2
            continue
        print(_human_line(record)) if human else records.append(record)
    if not human and records:
        print(json.dumps(records[0] if len(paths) == 1 and status == 0 else records,
                         indent=2))
    return status


if __name__ == "__main__":
    raise SystemExit(main(sys.argv))
