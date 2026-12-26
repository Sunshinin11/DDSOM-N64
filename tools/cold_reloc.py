#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Turns a cold group linked at address BASE (ld --emit-relocs) into the file the N64 loads anywhere in RAM.

  cold_reloc.py group.elf out.bin

Out: header (magic, image bytes, relocation words), the image, then the relocations, each a word with the kind in the
top 2 bits and the word's offset in the image below: 0 a 32-bit address, 1 a jump (26 bits), 2 the low half of an
address, 3 the high half (a second word follows: the offset in the image of what it points at).
Only what points into the group is listed: the rest of the program does not move. (runtime/cold_n64.cpp applies them.)
"""
import struct
import sys


def main():
    d = open(sys.argv[1], "rb").read()
    be = ">"
    shoff, = struct.unpack_from(be + "I", d, 32)
    shentsize, shnum, shstrndx = struct.unpack_from(be + "HHH", d, 46)
    sec = [struct.unpack_from(be + "10I", d, shoff + i * shentsize) for i in range(shnum)]
    name = lambda i: d[sec[shstrndx][4] + sec[i][0]:].split(b"\0", 1)[0].decode()
    cold = next(i for i in range(shnum) if name(i) == ".cold")
    base, off, size = sec[cold][3], sec[cold][4], sec[cold][5]
    image = bytearray(d[off:off + size])
    out = []
    for i in range(shnum):
        if sec[i][1] not in (9, 4) or sec[i][7] != cold:
            continue
        rela, sym = sec[i][1] == 4, sec[sec[i][6]]
        step = 12 if rela else 8
        entries = []
        for at in range(sec[i][4], sec[i][4] + sec[i][5], step):
            where, info = struct.unpack_from(be + "II", d, at)
            entries.append((where - base, info >> 8, info & 0xFF))
        word = lambda o: struct.unpack_from(be + "I", image, o)[0]
        for n, (o, s, kind) in enumerate(entries):
            shndx, = struct.unpack_from(be + "H", d, sym[4] + s * 16 + 14)
            if shndx != cold:
                continue
            w = word(o)
            if kind == 2:                      # R_MIPS_32
                assert base <= w < base + size + 16, hex(w)
                out.append(0 << 30 | o)
            elif kind == 4:                    # R_MIPS_26
                out.append(1 << 30 | o)
            elif kind == 5:                    # R_MIPS_HI16: the target needs the matching low half
                low = next((word(o2) for o2, s2, k2 in entries[n + 1:] if k2 == 6 and s2 == s), None)
                assert low is not None, "HI16 without LO16"
                lo = low & 0xFFFF
                target = (((w & 0xFFFF) << 16) + (lo - 0x10000 if lo & 0x8000 else lo)) & 0xFFFFFFFF
                assert base <= target <= base + size, hex(target)
                out += [3 << 30 | o, target - base]
            elif kind == 6:                    # R_MIPS_LO16
                out.append(2 << 30 | o)
            elif kind in (0, 10, 37):          # none, PC16, JALR (a hint)
                pass
            else:
                raise SystemExit("cold_reloc: relocation kind %d" % kind)
    while len(image) & 15:
        image.append(0)
    with open(sys.argv[2], "wb") as f:
        f.write(struct.pack(be + "4I", 0x434F4C44, len(image), len(out), base))
        f.write(image)
        f.write(struct.pack(be + "%dI" % len(out), *out))


main()
