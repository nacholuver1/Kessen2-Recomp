"""Extract Kessen II code overlays (Metrowerks 'MWo3') from LINKDATA.BNS inside the disc image.

Usage: python -I tools/py/bns_overlays.py <iso> <out_dir>
Writes <out_dir>/NNN_<name>.bin (the loaded image, header included) and <out_dir>/overlays.json.
All output is game data: keep it under game/ (gitignored).

MWo3 header (0x80 bytes, little-endian), worked out from the US disc. The header is part of the
loaded image: the file is loaded from its first byte at the load address, so code starts at
load + 0x80 (boot 4 showed that stripping it shifts every function by 0x80).
  +0x00 'MWo3'
  +0x04 overlay index (1-based)
  +0x08 load address
  +0x0C size of the CODE part, counted from the start of the file (header included)
  +0x10 size of the DATA part that follows the code (initialised data; Ghidra "functions" found
        there are false positives: see make_overlay_sets.py)
  +0x14 BSS size
  +0x18 / +0x1C BSS start: always load + image + extra, rounded up to 0x80. The two fields are equal
                in all 114 overlays.
  +0x20 file name, NUL-terminated
"""
import json, os, struct, sys

SECTOR = 2048
HDR = 0x80


def find_root_file(f, wanted):
    f.seek(16 * SECTOR)
    pvd = f.read(SECTOR)
    assert pvd[1:6] == b'CD001', 'not ISO 9660'
    rlba, rsize = struct.unpack_from('<I', pvd, 158)[0], struct.unpack_from('<I', pvd, 166)[0]
    f.seek(rlba * SECTOR)
    data = f.read(rsize)
    pos = 0
    while pos < len(data):
        ln = data[pos]
        if ln == 0:
            pos = (pos // SECTOR + 1) * SECTOR
            continue
        assert ln >= 34 and pos + ln <= len(data), 'malformed directory record'
        name = data[pos + 33:pos + 33 + data[pos + 32]].decode('ascii', 'replace').split(';')[0]
        if name == wanted:
            assert not data[pos + 25] & 0x80, f'{wanted} is a multi-extent file: not supported'
            lba, size = struct.unpack_from('<I', data, pos + 2)[0], struct.unpack_from('<I', data, pos + 10)[0]
            f.seek(0, 2)
            assert (lba * SECTOR + size) <= f.tell(), f'{wanted} extent runs past the end of the image'
            return lba, size
        pos += ln
    raise SystemExit(f'{wanted} not found in the root directory')


def main():
    iso_path, out = sys.argv[1], sys.argv[2]
    os.makedirs(out, exist_ok=True)
    entries = []
    with open(iso_path, 'rb') as f:
        lba, size = find_root_file(f, 'LINKDATA.BNS')
        for sec in range(size // SECTOR):
            f.seek((lba + sec) * SECTOR)
            head = f.read(HDR)
            if head[:4] != b'MWo3':
                continue
            idx, load, img, extra, bss, a18, a1c = struct.unpack_from('<7I', head, 4)
            name = head[0x20:0x40].split(b'\0')[0].decode('ascii')
            assert sec * SECTOR + img + extra <= size, f'overlay {idx} runs past the end of LINKDATA.BNS'
            assert a18 == a1c == (load + img + extra + 0x7f) & ~0x7f, f'overlay {idx}: unexpected header layout'
            assert name and all(c.isalnum() or c in '._' for c in name), f'overlay {idx}: odd file name {name!r}'
            payload = head + f.read(img + extra - HDR)   # header included: it is loaded too
            assert len(payload) == img + extra, f'overlay {idx}: short read'
            assert payload[:4] == b'MWo3'
            fn = f'{idx:03d}_{name}'
            with open(os.path.join(out, fn), 'wb') as o:
                o.write(payload)
            entries.append(dict(index=idx, name=name, file=fn, bns_sector=sec, load=hex(load),
                                image_size=hex(img), extra_size=hex(extra), bss_size=hex(bss),
                                end=hex(load + img + extra + bss), a18=hex(a18), a1c=hex(a1c)))
    with open(os.path.join(out, 'overlays.json'), 'w') as j:
        json.dump(entries, j, indent=1)
    by_load = {}
    for e in entries:
        by_load.setdefault(e['load'], []).append(e['name'])
    print(f'{len(entries)} overlays')
    for load, names in sorted(by_load.items()):
        print(f'  {load}: {len(names)}  e.g. {", ".join(names[:6])}')


if __name__ == '__main__':
    main()
