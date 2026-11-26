"""Apply an IOP module's (IRX) relocations for a given load base and write the flat image.
Use: irx_relocate.py <module.irx> <base hex> <out file>. For local analysis only: the output is
game data (see tools/irx-decompile.sh)."""
import struct, sys, collections
src, base, out = sys.argv[1], int(sys.argv[2], 16), sys.argv[3]
d = open(src, 'rb').read()
(e_type, e_machine, e_version, e_entry, e_phoff, e_shoff, e_flags, e_ehsize, e_phentsize, e_phnum,
 e_shentsize, e_shnum, e_shstrndx) = struct.unpack_from('<HHIIIIIHHHHHH', d, 16)
ph = [struct.unpack_from('<IIIIIIII', d, e_phoff + i * e_phentsize) for i in range(e_phnum)]
load = [p for p in ph if p[0] == 1][0]
img = bytearray(d[load[1]:load[1] + load[4]]) + bytes(load[5] - load[4])
sh = [struct.unpack_from('<IIIIIIIIII', d, e_shoff + i * e_shentsize) for i in range(e_shnum)]
r32 = lambda o: struct.unpack_from('<I', img, o)[0]
w32 = lambda o, v: struct.pack_into('<I', img, o, v & 0xFFFFFFFF)
kinds = collections.Counter()
for s in sh:
    if s[1] != 9:
        continue
    rels = [struct.unpack_from('<II', d, s[4] + i * 8) for i in range(s[5] // 8)]
    i = 0
    while i < len(rels):
        off, info = rels[i]
        t = info & 0xFF
        kinds[t] += 1
        if t == 2:      # R_MIPS_32
            w32(off, r32(off) + base)
        elif t == 4:    # R_MIPS_26
            ins = r32(off)
            w32(off, (ins & 0xFC000000) | ((((ins & 0x03FFFFFF) << 2) + base) >> 2 & 0x03FFFFFF))
        elif t == 5:    # R_MIPS_HI16, paired with the next LO16
            j = i + 1
            while j < len(rels) and (rels[j][1] & 0xFF) == 5:
                j += 1
            assert j < len(rels) and (rels[j][1] & 0xFF) == 6, hex(off)
            lo = r32(rels[j][0]) & 0xFFFF
            lo = lo - 0x10000 if lo & 0x8000 else lo
            for k in range(i, j):
                o = rels[k][0]
                hi = r32(o)
                full = ((hi & 0xFFFF) << 16) + lo + base
                w32(o, (hi & 0xFFFF0000) | (((full + 0x8000) >> 16) & 0xFFFF))
                kinds[5] += (k > i)
            i = j
            continue    # the LO16 itself is handled on its own turn
        elif t == 6:    # R_MIPS_LO16
            ins = r32(off)
            w32(off, (ins & 0xFFFF0000) | ((ins + base) & 0xFFFF))
        else:
            raise SystemExit('unhandled relocation type %d at %#x' % (t, off))
        i += 1
open(out, 'wb').write(img)
text = max((x[3] + x[5]) for x in sh if x[1] == 1 and (x[2] & 4)) if any(x[1] == 1 and (x[2] & 4) for x in sh) else load[4]
print('image %#x bytes at %#x, entry 0x%x, text 0x%x, relocations %s' % (len(img), base, base + e_entry, text, dict(kinds)))
