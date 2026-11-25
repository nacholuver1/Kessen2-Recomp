"""Fix function ranges in the Ghidra CSV export before ps2_recomp reads it.

Usage: python -I tools/py/fix_ghidra_csv.py <in_csv> <out_csv>

ExportPS2Functions writes each function as [entry, highest body address] plus its real body
size in bytes. When Ghidra folds a shared tail-jump target far away into one function's body,
the range swallows hundreds of other functions: FUN_005d10e0 has a 60-byte body but a 160 KB
range over 403 other functions, which generated a 12 MB .cpp that MSVC could not finish.

A function is trimmed to end at the next function start ONLY when its body size shows that the
body fits before that start (so the extra range can only be a far, folded chunk). The far chunk
must already have its own row, so it stays reachable. Any other overlap between functions stops
the script for a manual look: trimming it could drop real instructions.
"""
import bisect, csv, sys

MAX_TRIMS = 20   # more than a handful means something else is wrong with the export


def main():
    src, dst = sys.argv[1:3]
    with open(src, newline='') as f:
        rows = list(csv.reader(f))
    header, rows = rows[0], [r for r in rows[1:] if r]
    assert header == ['Name', 'Start', 'End', 'Size'], f'unexpected CSV header: {header}'
    assert all(len(r) == 4 for r in rows), 'row with an unexpected number of fields'
    all_starts = {int(r[1], 16) for r in rows}
    fun_starts = sorted({int(r[1], 16) for r in rows if r[0].startswith('FUN_')})
    trimmed, unsafe, nested = [], [], []
    for r in rows:
        if not r[0].startswith('FUN_'):
            continue
        start, end, body = int(r[1], 16), int(r[2], 16), int(r[3])
        i = bisect.bisect_right(fun_starts, start)
        nxt = fun_starts[i] if i < len(fun_starts) else None
        if nxt is None or nxt >= end:
            continue
        inside = bisect.bisect_left(fun_starts, end) - i
        # Rows inside (nxt, end) that start right at the tail of the old range: the far chunk.
        far_has_row = any(s in all_starts for s in range(max(nxt, end - 0x40), end, 4))
        if start + body <= nxt and far_has_row:
            trimmed.append((r[0], start, end, nxt, inside, body))
            r[2] = f'0x{nxt:08X}'
        elif end - start <= 2 * body + 0x100:
            # The body really spans the range: another function starts inside this one (a second
            # entry into shared code). That is ordinary and the recompiler handles it like any
            # entry label; trimming would drop instructions. Keep it as it is.
            nested.append((r[0], start, end, nxt, body))
        else:
            unsafe.append((r[0], start, end, nxt, body))
    if unsafe:
        for name, s, e, n, b in unsafe:
            print(f'  UNSAFE overlap {name}: {s:#x}-{e:#x}, body {b} bytes, next function at {n:#x}')
        raise SystemExit('functions overlap in a way that is not a folded far tail: check them by hand')
    assert len(trimmed) <= MAX_TRIMS, f'{len(trimmed)} functions needed trimming: check the export'
    with open(dst, 'w', newline='') as f:
        w = csv.writer(f, lineterminator='\n')
        w.writerow(header)
        w.writerows(rows)
    for name, s, e, n, k, b in trimmed:
        print(f'  trimmed {name}: {s:#x}-{e:#x} -> {s:#x}-{n:#x} (body {b} bytes; {k} functions were inside)')
    for name, s, e, n, b in nested:
        print(f'  kept nested {name}: {s:#x}-{e:#x} (body {b} bytes), another function starts at {n:#x}')
    print(f'wrote {dst}: {len(rows)} rows, {len(trimmed)} trimmed, {len(nested)} nested kept')


if __name__ == '__main__':
    main()
