"""Where control leaves a function row, and whether the dispatcher can follow it.

ps2_recomp turns each row of the function list into one C++ function. A branch to an address in
the same row becomes a local label; every other way out sets ctx->pc and returns to the EE
dispatcher, which finds only row START addresses. So each of these must be a row start (or lie in
the same row, for branches and jumps):
  - targets of PC-relative branches and `j` (DirectJump), and of `jal`/`bal`/`bgezal`... (calls);
  - the address after the delay slot of a conditional branch when the row ends between the branch
    and its delay slot: the emitter synthesises the delay slot and its not-taken path publishes
    branch + 8 (efevtt02 0x860664: the tutorial's second part locked on a black screen);
  - the row's end when its last instruction (or the delay slot of a transfer) is not an
    unconditional transfer: the emitter publishes function.end and returns.
`jr`/`jalr` targets are not static and are not checked here.
"""
import bisect

JR_RA = 0x03E00008


def _simm(w):
    return ((w & 0xFFFF) ^ 0x8000) - 0x8000


def decode(w, pc):
    """(kind, target, conditional) for a transfer with a delay slot, else None.
    kind: 'branch' | 'jump' | 'call' | 'jr' | 'jalr'."""
    op, rs, rt = w >> 26, (w >> 21) & 31, (w >> 16) & 31
    rel = (pc + 4 + (_simm(w) << 2)) & 0xFFFFFFFF
    if op in (4, 20):                                     # beq, beql
        return ('branch', rel, rs != rt)
    if op in (5, 6, 7, 21, 22, 23):                       # bne blez bgtz (+likely)
        return ('branch', rel, True)
    if op == 1:
        if rt in (0, 2):                                  # bltz, bltzl
            return ('branch', rel, True)
        if rt in (1, 3):                                  # bgez, bgezl ($zero: plain `b`)
            return ('branch', rel, rs != 0)
        if rt in (16, 18):                                # bltzal, bltzall
            return ('call', rel, True)
        if rt in (17, 19):                                # bgezal, bgezall ($zero: `bal`)
            return ('call', rel, rs != 0)
        return None
    if op in (16, 17, 18) and rs == 8:                    # bc0x, bc1x, bc2x
        return ('branch', rel, True)
    if op == 2:
        return ('jump', ((pc + 4) & 0xF0000000) | ((w & 0x03FFFFFF) << 2), False)
    if op == 3:
        return ('call', ((pc + 4) & 0xF0000000) | ((w & 0x03FFFFFF) << 2), False)
    if op == 0 and (w & 0x3F) == 8:
        return ('jr', None, False)
    if op == 0 and (w & 0x3F) == 9:
        return ('jalr', None, False)
    return None


def exits(rows, word, lo, hi):
    """Every place control can leave each row for the dispatcher.

    rows: [(start, end)], word(addr) -> instruction, [lo, hi) the code range of this set. Yields
    (category, target, row_start, row_end, at): category is 'branch', 'jump', 'call', 'not_taken'
    (row ends between a conditional branch and its delay slot) or 'fallthrough' (row end).
    Calls returning to a row end are 'fallthrough' too (their return address)."""
    for start, end in rows:
        a, ends_on_transfer = start, False
        while a < end:
            d = decode(word(a), a)
            if d is None:
                a += 4
                continue
            kind, target, conditional = d
            if target is not None and lo <= target < hi:
                yield (kind, target, start, end, a)
            goes_on = conditional or kind in ('call', 'jalr')     # a path continues after the slot
            if a + 4 == end:                              # delay slot outside the row
                ends_on_transfer = True
                if goes_on and a + 8 < hi:
                    yield ('not_taken', a + 8, start, end, a)
                break
            if a + 8 == end:                              # row ends right after the delay slot
                ends_on_transfer = True
                if goes_on and end < hi:
                    yield ('fallthrough', end, start, end, a)
                break
            a += 8                                        # skip the delay slot
        if not ends_on_transfer and end < hi:             # plain fall-through off the end
            yield ('fallthrough', end, start, end, end - 4)


def unreachable(rows, word, lo, hi, want_zero=None):
    """The exits the dispatcher cannot follow, and a count of all exits by category.
    A branch or jump may stay inside its own row (a local label); everything else, and anything
    leaving the row, must be a row start. want_zero(addr) -> True skips a fall-through into zero
    padding (the end of the code, or alignment words between functions that nothing reaches)."""
    starts = {s for s, _ in rows}
    bad, counts = [], {'rows': len(rows)}
    for cat, target, s, e, at in exits(rows, word, lo, hi):
        counts[cat] = counts.get(cat, 0) + 1
        if target in starts:
            continue
        if cat in ('branch', 'jump') and s <= target < e:
            continue
        if cat == 'fallthrough' and want_zero is not None and want_zero(target):
            continue
        bad.append((cat, target, s, e, at))
    return bad, counts


def containing_end(rows, target, hi):
    """End for a new entry row at target: the smallest end of the rows that contain it, else the
    next row start, else hi."""
    inside = [e for s, e in rows if s <= target < e]
    if inside:
        return min(inside)
    starts = sorted(s for s, _ in rows)
    i = bisect.bisect_right(starts, target)
    return starts[i] if i < len(starts) else hi
