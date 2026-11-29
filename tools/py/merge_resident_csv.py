"""Complete the resident function list with what only the overlays know about.

Usage: python -I tools/py/merge_resident_csv.py <resident_fixed_csv> <out_csv>

The resident image (boot ELF + app.bin) is analysed on its own, so Ghidra only finds functions that
resident code itself refers to. Overlays call other resident functions too, and jump into the
middle of some. Two sources fill that in:
  1. rows inside the resident range that an overlay analysis found and the resident one did not
     (game/analysis/ovl/NNN/ghidra.fixed.csv: Ghidra saw the overlay's references);
  2. gap fill: stretches of resident code that no row covers. Each chunk that looks like code
     (valid R5900 opcodes, no pointer table, ends in a return or jump) becomes a `gap_ADDR` row.
     An unreferenced function costs nothing if nobody calls it; a missing one stops the game
     (`missing-target ... target=0x148590` from sopen was one of these).
"""
import bisect, csv, glob, os, struct, sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))).replace(os.sep, '/')
BOOT_BASE, APP_BASE = 0x00100000, 0x005A4800
SLOT_START = 0x007F1800          # first swappable overlay slot: nothing resident at or above it

VALID_OP = set(range(0x00, 0x13)) | {0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1A, 0x1B, 0x1C, 0x1E, 0x1F} | \
    set(range(0x20, 0x30)) | {0x31, 0x33, 0x36, 0x37, 0x39, 0x3E, 0x3F}
VALID_SPECIAL = {0x00, 0x02, 0x03, 0x04, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0F, 0x10, 0x11, 0x12,
                 0x13, 0x14, 0x16, 0x17, 0x18, 0x19, 0x1A, 0x1B, 0x1C, 0x1D, 0x1E, 0x1F, 0x20, 0x21, 0x22, 0x23,
                 0x24, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2A, 0x2B, 0x2C, 0x2D, 0x2E, 0x2F, 0x30, 0x31, 0x32, 0x33,
                 0x34, 0x36, 0x38, 0x3A, 0x3B, 0x3C, 0x3E, 0x3F}
JR_RA = 0x03E00008


def read_rows(p):
    with open(p, newline='') as f:
        rows = list(csv.reader(f))
    assert rows[0] == ['Name', 'Start', 'End', 'Size'], p
    return [r for r in rows[1:] if r]


def looks_like_code(words, need_terminator=True):
    if not words or need_terminator and JR_RA not in words and not any((w >> 26) == 2 for w in words):
        return False
    pointer_run = text_run = 0
    for w in words:
        op = w >> 26
        if op not in VALID_OP or (op == 0 and (w & 0x3F) not in VALID_SPECIAL):
            return False
        # Three address-like words in a row are a jump table, not instructions.
        pointer_run = pointer_run + 1 if (BOOT_BASE <= w < 0x00960000 and w % 4 == 0) else 0
        if pointer_run >= 3:
            return False
        # Two words of printable bytes in a row are text. One alone can be an instruction:
        # `addiu a1, v0, 0x7D50` is "P}E$", and rejecting it hid a pointer-called function
        # (efevtt01 0x8601E0).
        text_run = text_run + 1 if all(0x20 <= b < 0x7F for b in struct.pack('<I', w)) else 0
        if text_run >= 2:
            return False
    return True


def gap_rows(image, base, code_end, starts, ends):
    """Chunks of [base, code_end) that no row covers and that look like code."""
    out = []
    covered_to = base
    order = sorted(starts)
    bounds = order + [code_end]
    for i, s in enumerate(order):
        if s >= code_end:
            break
        if s > covered_to:
            out += split_gap(image, base, covered_to, s)
        covered_to = max(covered_to, min(ends[s], code_end))
    return out


def split_gap(image, base, a, b, b_is_row_start=True):
    """Rows for the code-like chunks of the uncovered stretch [a, b). A chunk normally ends in a
    return or a jump. One that starts with a stack prologue and runs up to the row at b without
    either is a function whose tail Ghidra made a separate row (eftubute 0x8601A0, reached only
    through a pointer table, flows into a row holding just its `jr ra`): it is kept too, and the
    generated code falls through into that row."""
    rows = []
    def word(addr):
        return struct.unpack_from('<I', image, addr - base)[0]
    cur = a
    while cur < b:
        while cur < b and word(cur) == 0:     # padding between functions
            cur += 4
        if cur >= b:
            break
        end, terminated = cur, False
        while end < b:
            w = word(end)
            end += 4
            if w == JR_RA or (w >> 26) == 2:  # return or jump: the delay slot ends the chunk
                end = min(end + 4, b)
                terminated = True
                break
        words = [word(x) for x in range(cur, end, 4)]
        # addiu sp, sp, -N within the first four instructions: compilers schedule a few address
        # loads ahead of it (efevt01 0x860530: lui, addiu, then the stack frame; reached only
        # through efbase's pointer table, it stopped the Ru Nan battle with a missing target).
        prologue = any((w >> 16) == 0x27BD and (w & 0x8000) != 0 for w in words[:4])
        # Or it starts right after the previous function ended (jr/j, delay slot, up to three
        # zero words): leaf and branch-first functions have no prologue (team meeting 2026-11-28).
        after_return = False
        for pad in range(4):
            t = cur - 8 - 4 * pad
            if t < base or any(word(x) for x in range(cur - 4 * pad, cur, 4)):
                break
            w = word(t)
            if (w >> 26) == 2 or ((w >> 26) == 0 and (w & 0x3F) == 0x08):
                after_return = True
                break
        flows_into_row = not terminated and b_is_row_start and end == b and (prologue or after_return)
        if end - cur >= 8 and looks_like_code(words, need_terminator=not flows_into_row):
            rows.append([f'gap_{cur:08x}', f'0x{cur:08X}', f'0x{end:08X}', str(end - cur)])
        cur = end
    return rows


def main():
    src, dst = sys.argv[1:3]
    rows = read_rows(src)
    starts = {int(r[1], 16) for r in rows}

    # 1. Resident rows that only an overlay analysis found.
    from_overlays = {}
    for p in sorted(glob.glob(ROOT + '/game/analysis/ovl/*/ghidra.fixed.csv')):
        for r in read_rows(p):
            s = int(r[1], 16)
            if BOOT_BASE <= s < SLOT_START and s not in starts and s not in from_overlays:
                from_overlays[s] = r
    code_rows = [r for r in rows if not r[0].startswith(('gap_',))]
    # Resident code ends where the resident analysis' own rows end: do not add rows past the data.
    boot = open(ROOT + '/game/disc/SLUS_202.75', 'rb').read()
    phoff = struct.unpack_from('<I', boot, 28)[0]
    off, _, _, filesz = struct.unpack_from('<4xIII4xI', boot, phoff)[0:4] if False else (
        struct.unpack_from('<I', boot, phoff + 4)[0], 0, 0, struct.unpack_from('<I', boot, phoff + 16)[0])
    boot_img = boot[off:off + filesz]
    app_img = open(ROOT + '/game/overlays/001_app.bin', 'rb').read()
    boot_rows = sorted(int(r[1], 16) for r in code_rows if int(r[1], 16) < APP_BASE)
    app_rows = sorted(int(r[1], 16) for r in code_rows if int(r[1], 16) >= APP_BASE)
    ends = {int(r[1], 16): int(r[2], 16) for r in code_rows}

    # Code areas end where the resident analysis' own functions end. Rows an overlay analysis
    # reports beyond that are data mistaken for code (a `caseD_8` at 0x242470 was a text table).
    boot_code_end = max(ends[s] for s in boot_rows if s < 0x001BA000)
    app_code_end = max(ends[s] for s in app_rows)
    added_overlay, rejected = [], 0
    for s, r in sorted(from_overlays.items()):
        in_boot = BOOT_BASE <= s < boot_code_end
        in_app = APP_BASE + 0x80 <= s < app_code_end
        if in_boot or in_app:
            if int(r[2], 16) > (boot_code_end if in_boot else app_code_end):
                r = [r[0], r[1], f'0x{(boot_code_end if in_boot else app_code_end):08X}', r[3]]
            added_overlay.append(r)
            starts.add(s)
            ends[s] = int(r[2], 16)
        else:
            rejected += 1

    # 2. Gap fill inside the code areas (up to the last function the resident analysis found).
    all_starts = sorted(starts)
    gaps = gap_rows(boot_img, BOOT_BASE, boot_code_end, [s for s in all_starts if s < APP_BASE], ends)
    gaps += gap_rows(app_img, APP_BASE, min(app_code_end, APP_BASE + len(app_img)),
                     [s for s in all_starts if s >= APP_BASE], ends)
    gaps = [g for g in gaps if int(g[1], 16) not in starts and int(g[1], 16) >= BOOT_BASE + 8
            and not (APP_BASE <= int(g[1], 16) < APP_BASE + 0x80)]

    # A reviewable list of what was added (work/ is gitignored).
    os.makedirs(ROOT + '/work/recomp', exist_ok=True)
    with open(ROOT + '/work/recomp/resident-added-rows.csv', 'w', newline='') as f:
        w = csv.writer(f, lineterminator='\n')
        w.writerow(['Source', 'Name', 'Start', 'End', 'Size'])
        w.writerows([['overlay-analysis'] + r for r in added_overlay] + [['gap-fill'] + g for g in gaps])

    merged = rows + added_overlay + gaps
    merged.sort(key=lambda r: (int(r[1], 16), r[0]))
    with open(dst, 'w', newline='') as f:
        w = csv.writer(f, lineterminator='\n')
        w.writerow(['Name', 'Start', 'End', 'Size'])
        w.writerows(merged)
    print(f'wrote {dst}: {len(rows)} resident rows + {len(added_overlay)} found by overlay analyses '
          f'({rejected} outside the code areas dropped) '
          f'+ {len(gaps)} gap-fill rows ({sum(int(g[3]) for g in gaps)} bytes)')


if __name__ == '__main__':
    main()
