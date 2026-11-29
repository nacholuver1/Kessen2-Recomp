"""Static audit (team meeting 14, 2026-11-29): every word that points into an overlay slot, against the
function entries the overlay sets register. Needs no game run.

Usage: python -I tools/py/audit_slot_pointers.py [--list N]

Sources: the boot ELF's loaded segments, the resident app.bin, and every overlay (its data part, and
the j/jal targets of its code part). For each distinct target in a slot:
  entry      some overlay that can occupy the slot registers a function starting there;
  GAP        no overlay registers it, but in at least one overlay the target is in the code part at a
             function boundary (a stack prologue, or right after a return): a likely missing target;
  mid-code   inside some overlay's code part, never at a boundary, no entry: usually a word that only
             looks like an address (or a mid-function jump), listed for reading;
  data-only  only inside data parts (or past every overlay's code): a data pointer, fine.
The output names addresses only; the game's bytes stay local. Writes work/audit-slot-pointers.txt.
"""
import glob, json, os, re, struct, sys
from collections import defaultdict

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import make_overlay_sets as mos

ROOT = mos.ROOT


def elf_segments(path):
    d = open(path, 'rb').read()
    phoff, phentsize, phnum = struct.unpack_from('<I', d, 0x1C)[0], *struct.unpack_from('<HH', d, 0x2A)
    for i in range(phnum):
        p_type, off, vaddr, _, filesz = struct.unpack_from('<IIIII', d, phoff + i * phentsize)
        if p_type == 1 and filesz:
            yield vaddr, d[off:off + filesz]


def main():
    show = int(sys.argv[sys.argv.index('--list') + 1]) if '--list' in sys.argv else 40
    entries = json.load(open(ROOT + '/game/overlays/overlays.json'))
    ovl = []                                         # (index, load, code_end, image) per overlay
    for e in entries:
        if e['index'] == 1:
            continue
        img = open(f'{ROOT}/game/overlays/{e["file"]}', 'rb').read()
        load = int(e['load'], 16)
        code_end = load + min(int(e['image_size'], 16) + mos.CODE_TAIL, len(img))
        ovl.append((e['index'], load, code_end, img))

    registered = defaultdict(set)                    # overlay index -> function starts
    for f in glob.glob(f'{ROOT}/generated/ovl/[0-9][0-9][0-9]/*_0x*.cpp'):
        m = re.search(r'[/\\](\d{3})[/\\][^/\\]*_0x([0-9a-fA-F]+)\.cpp$', f)
        if m:
            registered[int(m.group(1))].add(int(m.group(2), 16))

    sources = defaultdict(set)                       # target -> source labels
    def scan_words(label, base, data, start, end):
        for off in range(start - start % 4, min(end, len(data)) - 3, 4):
            w = struct.unpack_from('<I', data, off)[0]
            if w % 4 == 0 and mos.slot_of(w) is not None:
                sources[w].add(label)

    for vaddr, seg in elf_segments(mos.BOOT_ELF):
        scan_words('boot', vaddr, seg, 0, len(seg))
    app = open(mos.APP_BIN, 'rb').read()
    scan_words('app', 0, app, 0, len(app))
    for idx, load, code_end, img in ovl:
        own = mos.slot_of(load)
        code = code_end - load
        for off in range(mos.HEADER, code - 3, 4):
            w = struct.unpack_from('<I', img, off)[0]
            if (w >> 26) in (2, 3):
                t = ((load + off) & 0xF0000000) | ((w & 0x03FFFFFF) << 2)
                if mos.slot_of(t) is not None and mos.slot_of(t) != own:
                    sources[t].add(f'ovl{idx:03d}.jal')
        for off in range(code - code % 4, len(img) - 3, 4):
            w = struct.unpack_from('<I', img, off)[0]
            if w % 4 == 0 and mos.slot_of(w) is not None:   # own slot too: its own tables
                sources[w].add(f'ovl{idx:03d}.data')

    kinds = defaultdict(list)
    for t, src in sorted(sources.items()):
        s = mos.slot_of(t)
        holders = [(i, l, c, img) for i, l, c, img in ovl if mos.slot_of(l) == s]
        if any(t in registered[i] for i, *_ in holders):
            kinds['entry'].append((t, src, []))
            continue
        in_code = [(i, l, img) for i, l, c, img in holders if l + mos.HEADER <= t < c]
        # A zero word is padding after a return, not code (2026-11-29: 0x800008 in efbase,
        # 0x86DE10 in efjoumon).
        at_b = [i for i, l, img in in_code if mos.at_function_boundary(img, t - l)
                and struct.unpack_from('<I', img, t - l)[0] != 0]
        if at_b:
            kinds['GAP'].append((t, src, at_b))
        elif in_code:
            kinds['mid-code'].append((t, src, [i for i, *_ in in_code]))
        else:
            kinds['data-only'].append((t, src, []))

    lines = [f'{k}: {len(kinds[k])}' for k in ('entry', 'GAP', 'mid-code', 'data-only')]
    for k in ('GAP', 'mid-code'):
        lines.append(f'\n== {k} (first {show}) target | sources | overlays (boundary or code)')
        for t, src, ov in kinds[k][:show]:
            lines.append(f'0x{t:08X} | {",".join(sorted(src))[:120]} | {",".join(f"{i:03d}" for i in ov)[:80]}')
    open(ROOT + '/work/audit-slot-pointers.txt', 'w').write('\n'.join(lines) + '\n')
    print('\n'.join(lines[:4]))


if __name__ == '__main__':
    main()
