"""Build an analysis copy of the boot ELF with overlay payloads placed into their NOLOAD segments.

Usage: python -I tools/py/make_combined_elf.py <boot_elf> <overlays_dir> <out_elf> <overlay_file>...
Each overlay is put into the first empty program header and section whose address equals its load
address, so Ghidra and ps2_recomp see the code. The output is game data: keep it under game/ or work/.
"""
import json, os, struct, sys


def main():
    elf_path, ov_dir, out_path = sys.argv[1:4]
    wanted = sys.argv[4:]
    meta = {e['file']: e for e in json.load(open(os.path.join(ov_dir, 'overlays.json')))}
    d = bytearray(open(elf_path, 'rb').read())
    assert d[:4] == b'\x7fELF' and d[4] == 1 and d[5] == 1, 'expected a 32-bit little-endian ELF'
    phoff, shoff = struct.unpack_from('<II', d, 28)
    phnum, shentsize, shnum = struct.unpack_from('<HHH', d, 44)
    used_ph, used_sh = set(), set()
    assert struct.unpack_from('<H', d, 42)[0] == 32 and shentsize == 40, 'unexpected ELF header sizes'
    for name in wanted:
        e = meta[name]
        load = int(e['load'], 16)
        payload = open(os.path.join(ov_dir, name), 'rb').read()
        # Several overlays share a load address and each has its own (empty) segment; they differ in
        # size, so take the first unused one this payload fits in.
        ph = next((i for i in range(phnum)
                   if i not in used_ph and struct.unpack_from('<I', d, phoff + i * 32 + 8)[0] == load
                   and struct.unpack_from('<I', d, phoff + i * 32 + 16)[0] == 0
                   and struct.unpack_from('<I', d, phoff + i * 32 + 20)[0] >= len(payload)), None)
        assert ph is not None, f'{name}: no empty segment at {load:#x} is large enough'
        used_ph.add(ph)
        base = phoff + ph * 32
        sh = next(i for i in range(shnum)
                  if i not in used_sh and struct.unpack_from('<I', d, shoff + i * shentsize + 12)[0] == load
                  and struct.unpack_from('<I', d, shoff + i * shentsize + 20)[0] == 0)
        used_sh.add(sh)
        sbase = shoff + sh * shentsize
        # File offset must be congruent with the address modulo the segment/section alignment.
        align = max(16, struct.unpack_from('<I', d, base + 28)[0], struct.unpack_from('<I', d, sbase + 32)[0])
        while len(d) % align != load % align:
            d.append(0)
        off = len(d)
        d += payload
        memsz = struct.unpack_from('<I', d, base + 20)[0]
        assert len(payload) <= memsz, f'{name} does not fit its segment'
        struct.pack_into('<I', d, base + 4, off)            # p_offset
        struct.pack_into('<I', d, base + 16, len(payload))  # p_filesz
        struct.pack_into('<I', d, base + 24, 5)             # p_flags = R+X
        struct.pack_into('<I', d, sbase + 4, 1)             # SHT_PROGBITS
        struct.pack_into('<I', d, sbase + 8, 6)             # SHF_ALLOC | SHF_EXECINSTR
        struct.pack_into('<I', d, sbase + 16, off)          # sh_offset
        struct.pack_into('<I', d, sbase + 20, len(payload)) # sh_size
        assert off % align == load % align
        print(f'{name}: {len(payload):#x} bytes at {load:#x} (ph {ph}, sh {sh}, file offset {off:#x}, align {align:#x})')
    os.makedirs(os.path.dirname(out_path) or '.', exist_ok=True)
    open(out_path, 'wb').write(d)


if __name__ == '__main__':
    main()
