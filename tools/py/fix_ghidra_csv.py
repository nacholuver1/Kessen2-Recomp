"""Fix function ranges in the Ghidra CSV export before ps2_recomp reads it.

Usage: python -I tools/py/fix_ghidra_csv.py <in_csv> <out_csv>

ExportPS2Functions writes each function as [entry, highest body address]. When Ghidra folds a
shared tail-jump target far away into one function's body, that range swallows hundreds of other
functions: FUN_005d10e0 has a 60-byte body but a 160 KB range over 404 other functions, which
generated a 12 MB .cpp that MSVC could not finish compiling. Such a function is trimmed to end
at the next function start. Entry labels (entry_*, LAB_*, caseD_* ...) are untouched, and the far
tail keeps its own entry, so nothing becomes unreachable.
"""
import sys

MAX_TRIMS = 20   # more than a handful means something else is wrong with the export


def main():
    src, dst = sys.argv[1:3]
    lines = open(src).read().splitlines()
    header, rows = lines[0], [l.split(',') for l in lines[1:] if l]
    assert header == 'Name,Start,End,Size', f'unexpected CSV header: {header}'
    fun_starts = sorted({int(r[1], 16) for r in rows if r[0].startswith('FUN_')})
    import bisect
    trimmed = []
    for r in rows:
        if not r[0].startswith('FUN_'):
            continue
        start, end = int(r[1], 16), int(r[2], 16)
        i = bisect.bisect_right(fun_starts, start)
        nxt = fun_starts[i] if i < len(fun_starts) else None
        if nxt is not None and nxt < end:
            inside = bisect.bisect_left(fun_starts, end) - i
            trimmed.append((r[0], start, end, nxt, inside))
            r[2] = f'0x{nxt:08X}'
    assert len(trimmed) <= MAX_TRIMS, f'{len(trimmed)} functions overlap the next function: check the export'
    with open(dst, 'w', newline='\n') as o:
        o.write(header + '\n')
        o.write('\n'.join(','.join(r) for r in rows) + '\n')
    for name, s, e, n, k in trimmed:
        print(f'  trimmed {name}: {s:#x}-{e:#x} -> {s:#x}-{n:#x} ({k} functions were inside)')
    print(f'wrote {dst}: {len(rows)} rows, {len(trimmed)} trimmed')


if __name__ == '__main__':
    main()
