#!/usr/bin/env python3
"""Extract the miniroot FFS image (mr.fs) embedded in a stock bsd.rd.

Stdlib only. Parses the ELF64 symbol table of an OpenBSD ramdisk kernel
(bsd.rd), locates rd_root_image / rd_root_size (also accepting the
__rd_root_image / __rd_root_size spellings), maps the symbol virtual
address to a file offset through the PT_LOAD program headers, reads the
stored rd_root_size value, and writes exactly that many bytes to the
output file.

The extracted image is then validated as FFS by scanning for superblock
magics instead of trusting a single guessed offset. Findings on the stock
aarch64 bsd.rd used for development (the values reported below are what
the scan finds, not assumptions baked into the extraction):

  * The superblock is UFS1: fs_magic == 0x00011954. The UFS2 magic
    0x00019554 does not occur at any plausible superblock offset in this
    image (its only occurrence is an unaligned hit inside file data).
  * struct fs places fs_magic at byte offset 1372 from the superblock
    base, so the primary superblock at offset 8192 carries the magic at
    file offset 8192+1372 = 9564 (0x255c). An identical backup copy sits
    at 16384+1372 (0x455c).
  * Field offsets used for the consistency report (bytes from the
    superblock base, all little-endian u32): +36 size in fragments,
    +48 fs_bsize, +52 fs_fsize, +56 fs_frag, +72/-4096 fs_bmask,
    +76 fs_fmask, +80 fs_bshift, +84 fs_fshift, +88 fs_maxcontig,
    +92 fs_maxbpg, +1372 fs_magic. A value of 8 at +56 is fs_frag, not a
    magic; a guessed "1024+56" location contains zeros in this image.

Usage:
    extract_mrfs.py <bsd.rd> <out.mrfs>

Prints symbol addresses, file offsets, sizes, the FFS scan report and a
sha256 of the extracted image. Exit status is 0 only if the extraction
succeeded and a plausible FFS superblock was found in the image.
"""

import hashlib
import struct
import sys
from dataclasses import dataclass, field

ELF_MAGIC = b"\x7fELF"
ET_EXEC = 2
PT_LOAD = 1
SHT_SYMTAB = 2

FS_MAGIC_UFS1 = 0x00011954
FS_MAGIC_UFS2 = 0x00019554
FS_MAGIC_OFFSET = 1372  # offsetof(fs_magic) in struct fs, verified empirically
SB_BASES = (0, 512, 1024, 2048, 4096, 8192, 16384, 32768, 65536, 131072, 262144)

IMAGE_SYM_NAMES = ("rd_root_image", "__rd_root_image", "_rd_root_image")
SIZE_SYM_NAMES = ("rd_root_size", "__rd_root_size", "_rd_root_size")

EXPECTED_MINIROOT_BYTES = 24576 * 512  # MINIROOTSIZE (blocks) * DEV_BSIZE


class ExtractError(ValueError):
    pass


@dataclass
class Segment:
    offset: int
    vaddr: int
    filesz: int
    memsz: int
    flags: int


@dataclass
class Symbol:
    name: str
    value: int
    size: int
    info: int


@dataclass
class ElfImage:
    data: bytes
    endian: str
    entry: int
    segments: list = field(default_factory=list)
    symbols: dict = field(default_factory=dict)

    def vaddr_to_offset(self, vaddr, what="address"):
        for seg in self.segments:
            if seg.vaddr <= vaddr < seg.vaddr + seg.filesz:
                return seg.offset + (vaddr - seg.vaddr)
            if seg.vaddr <= vaddr < seg.vaddr + seg.memsz:
                raise ExtractError(
                    f"{what} {vaddr:#x} is in segment "
                    f"[{seg.vaddr:#x},{seg.vaddr + seg.memsz:#x}) but beyond "
                    f"p_filesz (bss), not present in the file"
                )
        raise ExtractError(f"{what} {vaddr:#x} not covered by any PT_LOAD segment")


def parse_elf64(data: bytes) -> ElfImage:
    """Parse an ELF64 header, program headers and .symtab (stdlib only)."""
    if len(data) < 64 or data[:4] != ELF_MAGIC:
        raise ExtractError("not an ELF file (bad magic/truncated header)")
    ei_class, ei_data = data[4], data[5]
    if ei_class != 2:
        raise ExtractError(f"expected ELF64 (EI_CLASS=2), got EI_CLASS={ei_class}")
    if ei_data == 1:
        en = "<"
    elif ei_data == 2:
        en = ">"
    else:
        raise ExtractError(f"bad EI_DATA value {ei_data}")
    (
        _etype,
        _machine,
        _version,
        entry,
        phoff,
        shoff,
        _flags,
        _ehsize,
        phentsize,
        phnum,
        shentsize,
        shnum,
        shstrndx,
    ) = struct.unpack_from(en + "HHIQQQIHHHHHH", data, 16)

    if phoff + phnum * phentsize > len(data):
        raise ExtractError("program headers extend past end of file (truncated?)")

    segments = []
    for i in range(phnum):
        p_type, p_flags, p_offset, p_vaddr, _p_paddr, p_filesz, p_memsz, _align = (
            struct.unpack_from(en + "IIQQQQQQ", data, phoff + i * phentsize)
        )
        if p_type == PT_LOAD:
            segments.append(Segment(p_offset, p_vaddr, p_filesz, p_memsz, p_flags))
    if not segments:
        raise ExtractError("no PT_LOAD program headers found")

    if shoff == 0 or shnum == 0:
        raise ExtractError("no section headers; need the .symtab section")
    if shoff + shnum * shentsize > len(data):
        raise ExtractError("section headers extend past end of file (truncated?)")

    def section_header(idx):
        keys = struct.unpack_from(
            en + "IIQQQQIIQQ", data, shoff + idx * shentsize
        )
        return {
            "name": keys[0], "type": keys[1], "flags": keys[2],
            "addr": keys[3], "offset": keys[4], "size": keys[5],
            "link": keys[6], "info": keys[7], "addralign": keys[8],
            "entsize": keys[9],
        }

    symbols = {}
    for idx in range(shnum):
        sec = section_header(idx)
        if sec["type"] != SHT_SYMTAB:
            continue
        if (sec["offset"] + sec["size"] > len(data)
                or sec["link"] >= shnum):
            raise ExtractError(".symtab section extends past end of file (truncated?)")
        strsec = section_header(sec["link"])
        if strsec["offset"] + strsec["size"] > len(data):
            raise ExtractError("symbol string table extends past end of file (truncated?)")
        strtab = data[strsec["offset"]:strsec["offset"] + strsec["size"]]
        entsize = sec["entsize"] or 24
        for off in range(sec["offset"], sec["offset"] + sec["size"] - (entsize - 1), entsize):
            st_name, st_info, _other, _shndx, st_value, st_size = struct.unpack_from(
                en + "IBBHQQ", data, off
            )
            if st_name >= len(strtab):
                continue
            end = strtab.find(b"\x00", st_name)
            name = strtab[st_name:end].decode("ascii", "replace")
            if name and name not in symbols:
                symbols[name] = Symbol(name, st_value, st_size, st_info)
    if not symbols:
        raise ExtractError("no symbols found (stripped .symtab?)")

    return ElfImage(data=data, endian=en, entry=entry, segments=segments,
                    symbols=symbols)


def find_symbol(symbols, names, what):
    for name in names:
        if name in symbols:
            return symbols[name]
    raise ExtractError(
        f"symbol {what} not found (tried {', '.join(names)}); "
        f"symbols present: {', '.join(sorted(symbols)[:10])} ..."
    )


def read_stored_size(elf: ElfImage, sym: Symbol) -> int:
    """Value stored in the rd_root_size variable (4 bytes per its st_size)."""
    off = elf.vaddr_to_offset(sym.value, "rd_root_size")
    width = sym.size if sym.size in (4, 8) else 4
    if off + width > len(elf.data):
        raise ExtractError("rd_root_size variable extends past end of file")
    fmt = elf.endian + ("I" if width == 4 else "Q")
    return struct.unpack_from(fmt, elf.data, off)[0]


def find_magic_hits(img: bytes, en: str, magic: int):
    """All 4-byte-aligned occurrences of magic (LE/BE per ELF endianness)."""
    pat = struct.pack(en + "I", magic)
    hits = []
    start = 0
    while True:
        j = img.find(pat, start)
        if j < 0:
            return hits
        if j % 4 == 0:
            hits.append(j)
        start = j + 1


def scan_ffs(img: bytes, en: str):
    """Scan plausible superblock offsets; return (lines, plausible_bases)."""
    lines = []
    plausible = {}
    for magic, label in ((FS_MAGIC_UFS1, "UFS1"), (FS_MAGIC_UFS2, "UFS2")):
        hits = find_magic_hits(img, en, magic)
        base_hits = [h - FS_MAGIC_OFFSET for h in hits
                     if h - FS_MAGIC_OFFSET in SB_BASES]
        lines.append(
            f"  magic {label} {magic:#010x}: {len(hits)} aligned hit(s) "
            f"at {[hex(h) for h in hits]}"
        )
        for h in hits:
            base = h - FS_MAGIC_OFFSET
            if base in SB_BASES:
                lines.append(
                    f"    hit at {h:#x}: superblock base {base} "
                    f"(hit == base+{FS_MAGIC_OFFSET}), plausible"
                )
                plausible.setdefault(base, []).append(label)
            else:
                lines.append(
                    f"    hit at {h:#x}: base {base} not a plausible "
                    f"superblock offset, treating as file-data hit"
                )
        if not base_hits:
            # Also report the unaligned hits so a stray is not mistaken
            # for a superblock.
            pat = struct.pack(en + "I", magic)
            start, unaligned = 0, []
            while True:
                j = img.find(pat, start)
                if j < 0:
                    break
                if j % 4 != 0:
                    unaligned.append(j)
                start = j + 1
            if unaligned:
                lines.append(
                    f"    ({len(unaligned)} unaligned hit(s) at "
                    f"{[hex(h) for h in unaligned]}, ignored)"
                )

    lines.append("  value at base+1372 (fs_magic offset) / base+56 "
                 "for plausible superblock bases:")
    for base in SB_BASES:
        if base + FS_MAGIC_OFFSET + 4 <= len(img):
            v_magic = struct.unpack_from(en + "I", img, base + FS_MAGIC_OFFSET)[0]
            v_56 = struct.unpack_from(en + "I", img, base + 56)[0]
            tag = ""
            if v_magic in (FS_MAGIC_UFS1, FS_MAGIC_UFS2):
                tag = "  <-- FFS magic"
            lines.append(f"    base {base:>7}: @{base + FS_MAGIC_OFFSET:#x}="
                         f"{v_magic:#010x}, @+56={v_56:#010x}{tag}")

    # Consistency checks on each plausible primary superblock.
    def u32(base, off):
        return struct.unpack_from(en + "I", img, base + off)[0]

    for base in sorted(plausible):
        size_frags = u32(base, 36)
        bsize = u32(base, 48)
        fsize = u32(base, 52)
        frag = u32(base, 56)
        lines.append(
            f"  superblock at {base}: size_frags@+36={size_frags}, "
            f"bsize@+48={bsize}, fsize@+52={fsize}, frag@+56={frag}, "
            f"bmask@+72={struct.unpack_from(en + 'i', img, base + 72)[0]}, "
            f"fmask@+76={struct.unpack_from(en + 'i', img, base + 76)[0]}, "
            f"bshift@+80={u32(base, 80)}, fshift@+84={u32(base, 84)}, "
            f"maxcontig@+88={u32(base, 88)}, maxbpg@+92={u32(base, 92)}, "
            f"magic@+{FS_MAGIC_OFFSET}={u32(base, FS_MAGIC_OFFSET):#010x} "
            f"({','.join(plausible[base])})"
        )
        checks = [
            ("bsize is a power of two >= 512",
             bsize >= 512 and bsize & (bsize - 1) == 0),
            ("fsize divides bsize and frag == bsize//fsize",
             fsize > 0 and bsize % fsize == 0 and frag == bsize // fsize),
            ("size_frags * fsize == image size",
             size_frags * fsize == len(img)),
        ]
        for label, ok in checks:
            lines.append(f"    [{'OK' if ok else 'FAIL'}] {label}")

    return lines, plausible


def extract(bsd_rd_path: str, out_path: str) -> int:
    try:
        data = open(bsd_rd_path, "rb").read()
    except OSError as exc:
        print(f"error: cannot read {bsd_rd_path}: {exc}", file=sys.stderr)
        return 1

    try:
        elf = parse_elf64(data)
        img_sym = find_symbol(elf.symbols, IMAGE_SYM_NAMES, "rd_root_image")
        size_sym = find_symbol(elf.symbols, SIZE_SYM_NAMES, "rd_root_size")

        img_off = elf.vaddr_to_offset(img_sym.value, "rd_root_image")
        stored_size = read_stored_size(elf, size_sym)
    except ExtractError as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 1

    print(f"input: {bsd_rd_path} ({len(data)} bytes sha256 "
          f"{hashlib.sha256(data).hexdigest()[:16]}...)")
    print(f"ELF64 entry: {elf.entry:#x}")
    for seg in elf.segments:
        print(f"  PT_LOAD offset={seg.offset:#x} vaddr={seg.vaddr:#x} "
              f"filesz={seg.filesz:#x} memsz={seg.memsz:#x} flags={seg.flags}")
    print(f"symbol {img_sym.name}: vaddr={img_sym.value:#x} "
          f"st_size={img_sym.size} file_offset={img_off:#x}")
    size_off = elf.vaddr_to_offset(size_sym.value, "rd_root_size")
    print(f"symbol {size_sym.name}: vaddr={size_sym.value:#x} "
          f"st_size={size_sym.size} file_offset={size_off:#x} "
          f"stored_value={stored_size}")

    if img_sym.size and stored_size != img_sym.size:
        print(f"error: stored rd_root_size ({stored_size}) != rd_root_image "
              f"st_size ({img_sym.size}); refusing to extract",
              file=sys.stderr)
        return 1
    size = stored_size or img_sym.size
    if size <= 0:
        print("error: rd_root_size is zero", file=sys.stderr)
        return 1
    if size != EXPECTED_MINIROOT_BYTES:
        print(f"note: extracted size {size} != MINIROOTSIZE*512 "
              f"({EXPECTED_MINIROOT_BYTES}) for this kernel config")
    if img_off + size > len(data):
        print(f"error: image [{img_off:#x},{img_off + size:#x}) exceeds "
              f"file size {len(data)}", file=sys.stderr)
        return 1

    img = data[img_off:img_off + size]
    try:
        with open(out_path, "wb") as fh:
            fh.write(img)
    except OSError as exc:
        print(f"error: cannot write {out_path}: {exc}", file=sys.stderr)
        return 1

    digest = hashlib.sha256(img).hexdigest()
    print(f"extracted: file_offset={img_off:#x} size={size} -> {out_path}")
    print(f"sha256: {digest}")

    print("FFS validation scan:")
    lines, plausible = scan_ffs(img, elf.endian)
    for line in lines:
        print(line)

    if not plausible:
        print("error: no plausible FFS superblock found in extracted image",
              file=sys.stderr)
        return 1
    bases = ", ".join(str(b) for b in sorted(plausible))
    print(f"result: OK -- FFS superblock(s) at offset(s) {bases}, "
          f"extracted {size} bytes, sha256 {digest}")
    return 0


def main(argv):
    if len(argv) != 3:
        print(f"usage: {argv[0]} <bsd.rd> <out.mrfs>", file=sys.stderr)
        return 2
    if argv[1] == argv[2]:
        print("error: input and output paths must differ", file=sys.stderr)
        return 2
    return extract(argv[1], argv[2])


if __name__ == "__main__":
    raise SystemExit(main(sys.argv))
