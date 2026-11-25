"""Minimal ISO 9660 reader: list the root directory, extract named files or whole folders.
Usage: python -I tools/py/iso_extract.py <iso> <out_dir> [NAME | DIR/ ...]   (no names = list only)
  NAME   a file in the root directory (e.g. SYSTEM.CNF)
  DIR/   a root folder, extracted with everything in it (e.g. MODULES/)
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
            assert not flags & 0x80, f'{name} is a multi-extent file: not supported'
            entries.append((name, ext_lba, ext_size, bool(flags & 2)))
        pos += ln
    return entries


def extract(f, iso_size, name, lba, size, dest):
    assert lba * SECTOR + size <= iso_size, f'{name} extent runs past the end of the image'
    f.seek(lba * SECTOR)
    data = f.read(size)
    assert len(data) == size, f'{name}: short read'
    os.makedirs(os.path.dirname(dest), exist_ok=True)
    with open(dest, 'wb') as o:
        o.write(data)


def safe_name(name):
    """ISO record name -> a plain file name; refuses anything that could leave the output folder."""
    base = name.split(';')[0]
    ok = base and base not in ('.', '..') and all(c.isalnum() or c in '._-' for c in base)
    assert ok, f'refusing unsafe name in the disc image: {name!r}'
    return base


def extract_tree(f, iso_size, lba, size, dest, depth=0, seen=None):
    seen = set() if seen is None else seen
    assert depth <= 8, 'directory nesting deeper than ISO 9660 allows: malformed image?'
    assert lba not in seen, 'directory loop in the disc image'
    seen.add(lba)
    assert size <= 16 << 20 and lba * SECTOR + size <= iso_size, 'directory extent out of range'
    for name, l, s, is_dir in read_dir(f, lba, size):
        base = safe_name(name)
        if is_dir:
            extract_tree(f, iso_size, l, s, os.path.join(dest, base), depth + 1, seen)
        else:
            extract(f, iso_size, name, l, s, os.path.join(dest, base))
            print(f'  {os.path.join(dest, base)} ({s} bytes)')


def main():
    iso, out = sys.argv[1], sys.argv[2]
    names = {n for n in sys.argv[3:] if not n.endswith('/')}
    dirs = {n.rstrip('/') for n in sys.argv[3:] if n.endswith('/')}
    with open(iso, 'rb') as f:
        f.seek(0, 2)
        iso_size = f.tell()
        f.seek(16 * SECTOR)
        pvd = f.read(SECTOR)
        assert pvd[1:6] == b'CD001', 'not ISO 9660'
        print('volume id:', pvd[40:72].decode('ascii', 'replace').strip())
        root = pvd[156:190]
        rlba, rsize = struct.unpack_from('<I', root, 2)[0], struct.unpack_from('<I', root, 10)[0]
        for name, lba, size, is_dir in read_dir(f, rlba, rsize):
            print(f'{name:24} lba={lba:8} size={size:11}{" <dir>" if is_dir else ""}')
            base = name.split(';')[0]
            if is_dir and base in dirs:
                extract_tree(f, iso_size, lba, size, os.path.join(out, safe_name(name)))
            elif not is_dir and base in names:
                extract(f, iso_size, name, lba, size, os.path.join(out, safe_name(name)))


if __name__ == '__main__':
    main()
