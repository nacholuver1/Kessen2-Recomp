"""Minimal ISO 9660 reader: list the root directory, extract named files.
Usage: python -I tools/py/iso_extract.py <iso> <out_dir> [NAME ...]   (no names = list only)
"""
import os, struct, sys

SECTOR = 2048

def read_dir(f, lba, size):
    entries = []
    f.seek(lba * SECTOR)
    data = f.read(size)
    pos = 0
    while pos < len(data):
        ln = data[pos]
        if ln == 0:                     # pad to next sector
            pos = (pos // SECTOR + 1) * SECTOR
            continue
        assert ln >= 34 and pos + ln <= len(data), 'malformed directory record'
        rec = data[pos:pos + ln]
        ext_lba = struct.unpack_from('<I', rec, 2)[0]
        ext_size = struct.unpack_from('<I', rec, 10)[0]
        flags = rec[25]
        nlen = rec[32]
        name = rec[33:33 + nlen].decode('ascii', 'replace')
        if name not in ('\x00', '\x01'):
            entries.append((name, ext_lba, ext_size, bool(flags & 2)))
        pos += ln
    return entries

def main():
    iso, out = sys.argv[1], sys.argv[2]
    names = set(sys.argv[3:])
    with open(iso, 'rb') as f:
        f.seek(16 * SECTOR)
        pvd = f.read(SECTOR)
        assert pvd[1:6] == b'CD001', 'not ISO 9660'
        print('volume id:', pvd[40:72].decode('ascii', 'replace').strip())
        root = pvd[156:190]
        rlba, rsize = struct.unpack_from('<I', root, 2)[0], struct.unpack_from('<I', root, 10)[0]
        for name, lba, size, is_dir in read_dir(f, rlba, rsize):
            print(f'{name:24} lba={lba:8} size={size:11}{" <dir>" if is_dir else ""}')
            base = name.split(';')[0]
            if base in names and not is_dir:
                f.seek(0, 2)
                assert lba * SECTOR + size <= f.tell(), f'{name} extent runs past the end of the image'
                os.makedirs(out, exist_ok=True)
                f.seek(lba * SECTOR)
                data = f.read(size)
                assert len(data) == size, f'{name}: short read'
                with open(os.path.join(out, base), 'wb') as o:
                    o.write(data)

if __name__ == '__main__':
    main()
