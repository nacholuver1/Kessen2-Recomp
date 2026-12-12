"""Recompile swappable code overlays, each as its own set (own symbol prefix, own function table).

Usage: python -I tools/py/make_overlay_sets.py [--force] [--jobs N] INDEX|all [INDEX ...]   (e.g. 2 3 4 5 6)

Many overlays share one load address, so they cannot live in the resident function table. For each
overlay this script:
  1. builds an analysis ELF: boot ELF + app.bin (resident) + this overlay, so Ghidra sees the calls
     from resident code into the overlay and finds its entry points;
  2. runs Ghidra headless with PS2Recomp's export script (about a minute; kept and reused);
  3. keeps only the rows inside the overlay's CODE part, [load + 0x80, load + code size). The
     MWo3 header gives the code size at +0x0C and the size of the data that follows at +0x10.
     Ghidra also makes "functions" in the data part (resident code calls fixed slot addresses
     such as 0x868A70, which is code in one overlay and data in another): all 43,105 unhandled
     instructions of the first full run were in data parts, none in a code part;
  4. runs ps2_recomp with symbol_prefix = ovlNNN_ and table_register_function = k2RegisterOvlNNN
     into generated/ovl/NNN/.
Each stage records a manifest of its inputs and is redone only when they change. Finally it writes
generated/ovl/overlay_registry.cpp, listing every valid set for app/overlay_manager.cpp.
Everything it writes is game-derived: generated/, game/ and work/ only.
"""
import bisect, csv, hashlib, json, os, shutil, struct, subprocess, sys
from concurrent.futures import ThreadPoolExecutor

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import merge_resident_csv   # gap fill rule shared with the resident set
import row_flow             # where control leaves a row (shared with the resident scan)

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))).replace(os.sep, '/')
GHIDRA = os.environ.get('K2_GHIDRA', 'D:/Tools/ghidra_12.2_PUBLIC')
JDK = os.environ.get('K2_JDK', 'D:\\Tools\\jdk\\jdk-25.0.5.1+2')
RECOMP = ROOT + '/out/ps2recomp/ps2xRecomp/Release/ps2_recomp.exe'
EXPORT_SCRIPT = ROOT + '/external/PS2Recomp/ps2xRecomp/tools/ghidra/ExportPS2Functions.java'
BOOT_ELF = ROOT + '/game/disc/SLUS_202.75'
APP_BIN = ROOT + '/game/overlays/001_app.bin'
HEADER = 0x80
# The header's size at +0x0C is not the exact end of the code: in 43 of the 113 overlays the last
# function runs past load + size, by up to 0x34 bytes (survey of every overlay, 2026-11-25: no
# `jr ra` and no Ghidra function end lies more than 0x40 past it, and the data visibly starts at
# load + size + 0x40). Cutting the code there dropped the tail of that last function: efbase's
# FUN_00813390 fell through to an unregistered 0x813540 and the game stopped at the first battle.
CODE_TAIL = 0x40
SET_FORMAT = 4   # bump when this script changes what a set contains (row filter, config, names)

SLOTS = ((0x007F1800, 0x00860000), (0x00860000, 0x0095D000))
JR_RA = 0x03E00008

_hash_cache = {}
_cross_targets = {0: set(), 1: set()}   # slot -> addresses that an overlay in the OTHER slot calls


def slot_of(address):
    for i, (lo, hi) in enumerate(SLOTS):
        if lo <= address < hi:
            return i
    return None


def find_cross_slot_targets(entries):
    """Calls between the two slots. An overlay in one slot (evs, efbase) calls functions of the
    overlay in the other slot (evs -> sopen at 0x8665E0 stopped the game on the strategy map).
    Each overlay is analysed with the resident image only, so Ghidra never sees those calls."""
    for e in entries:
        if e['index'] == 1:
            continue
        data = open(f'{ROOT}/game/overlays/{e["file"]}', 'rb').read()
        load, code = int(e['load'], 16), min(int(e['image_size'], 16) + CODE_TAIL, len(data))
        own = slot_of(load)
        for off in range(HEADER, code - 3, 4):
            w = struct.unpack_from('<I', data, off)[0]
            if (w >> 26) in (2, 3):                                   # j, jal
                target = ((load + off) & 0xF0000000) | ((w & 0x03FFFFFF) << 2)
                s = slot_of(target)
                if s is not None and s != own:
                    _cross_targets[s].add(target)
        # Pointers in the data part into the other slot: efbase's callback table at 0x82B4A4 holds
        # efevt01's 0x860530, a function nothing in efevt01 refers to; called through it, the Ru
        # Nan battle stopped on a missing target. make_set keeps only function boundaries.
        for off in range(code - code % 4, len(data) - 3, 4):
            w = struct.unpack_from('<I', data, off)[0]
            s = slot_of(w)
            if w % 4 == 0 and s is not None and s != own:
                _cross_targets[s].add(w)


def at_function_boundary(data, off):
    """True if a function can start at this offset of the overlay image: a stack prologue, or the
    first instruction after the end of the previous function. A function ends with an
    unconditional transfer (jr, or a tail `j`) plus its delay slot, optionally followed by up to
    three words of zero padding (0x8665E0 in sopen follows `j`, delay slot, two zero words)."""
    word = lambda o: struct.unpack_from('<I', data, o)[0]
    w = word(off)
    if off == HEADER or ((w >> 16) == 0x27BD and (w & 0x8000)):
        return True
    back = off
    for _ in range(4):                       # no padding, or 1 to 3 zero words of it
        if back - 8 >= HEADER:
            transfer = word(back - 8)
            if (transfer >> 26) == 2 or ((transfer >> 26) == 0 and (transfer & 0x3F) == 0x08):
                return True
        if back - 4 < HEADER or word(back - 4) != 0:
            return False
        back -= 4
    return False


def sha(path):
    if path not in _hash_cache:
        h = hashlib.sha256()
        with open(path, 'rb') as f:
            for block in iter(lambda: f.read(1 << 20), b''):
                h.update(block)
        _hash_cache[path] = h.hexdigest()[:16]
    return _hash_cache[path]


def export_script_csv_key():
    """Hash of the Ghidra export script as far as its CSV goes. This step uses only the CSV (the
    function list). The script's RUNTIME_HANDLER_NAMES table only decides which functions it lists
    as stubs in its TOML, which this step never reads, and upstream adds SDK names to that table
    regularly: such a change must not force 113 Ghidra runs. Anything else in the script does."""
    if 'export_csv' not in _hash_cache:
        with open(EXPORT_SCRIPT, encoding='utf-8') as f:
            text = f.read()
        a = text.index('private static final Set<String> RUNTIME_HANDLER_NAMES')
        b = text.index('));', a) + 3
        rest = text[:a] + text[b:]
        # The table must still be nothing but a lookup set (3 lookups, 2 size reports), or the rule
        # above no longer holds.
        assert rest.count('RUNTIME_HANDLER_NAMES') == 5 and rest.count('RUNTIME_HANDLER_NAMES.contains(') == 3 and rest.count('RUNTIME_HANDLER_NAMES.size()') == 2, \
            'ExportPS2Functions.java uses RUNTIME_HANDLER_NAMES in a new way: review export_script_csv_key'
        _hash_cache['export_csv'] = hashlib.sha256(rest.replace('\r\n', '\n').encode()).hexdigest()[:16]
    return _hash_cache['export_csv']


def manifest_ok(path, wanted):
    try:
        return json.load(open(path)) == wanted
    except (OSError, ValueError):
        return False


def run(cmd, log, **kw):
    with open(log, 'wb') as f:
        return subprocess.run(cmd, stdout=f, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL, **kw).returncode


def win(p):
    return p.replace('/', '\\')


def ghidra_stage(entry, tag, work, ana, force):
    """Returns the path of the fixed Ghidra CSV, or None."""
    wanted = {'boot': sha(BOOT_ELF), 'app': sha(APP_BIN), 'overlay': sha(f'{ROOT}/game/overlays/{entry["file"]}'),
              'export_script_csv': export_script_csv_key(), 'fix_script': sha(ROOT + '/tools/py/fix_ghidra_csv.py')}
    fixed = ana + '/ghidra.fixed.csv'
    if not force and os.path.exists(fixed) and manifest_ok(ana + '/ghidra.manifest.json', wanted):
        return fixed
    if not force and os.path.exists(ana + '/ghidra.csv') and not os.path.exists(ana + '/ghidra.manifest.json'):
        pass  # an export from before manifests existed: adopt it below (same inputs, same day)
    else:
        for d in (work, ana):
            shutil.rmtree(d, ignore_errors=True)
            os.makedirs(d)
        elf = f'{ana}/SLUS_202.75.ovl{tag}.elf'
        if subprocess.run([sys.executable, '-I', ROOT + '/tools/py/make_combined_elf.py', BOOT_ELF,
                           ROOT + '/game/overlays', elf, '001_app.bin', entry['file']],
                          stdout=subprocess.DEVNULL).returncode != 0:
            print(f'[ovl {tag}] combined ELF failed')
            return None
        os.makedirs(work + '/scripts')
        os.makedirs(work + '/proj')
        shutil.copy(EXPORT_SCRIPT, work + '/scripts/')
        with open(work + '/scripts/ExportPS2Functions.properties', 'w', newline='\n') as f:
            f.write(f'Choose output TOML config file Save = {ana}/ghidra.toml\n')
            f.write(f'Choose output CSV file Save = {ana}/ghidra.csv\n')
        run(['cmd.exe', '/c', win(GHIDRA + '/support/analyzeHeadless.bat'), win(work + '/proj'), 'k2ovl',
             '-import', win(elf), '-overwrite', '-scriptPath', win(work + '/scripts'),
             '-postScript', 'ExportPS2Functions.java', '-log', win(work + '/analysis.log')],
            work + '/ghidra-console.log', env=dict(os.environ, JAVA_HOME=JDK))
        shutil.rmtree(work + '/proj', ignore_errors=True)   # large, not needed again
        if not os.path.exists(ana + '/ghidra.csv'):
            print(f'[ovl {tag}] Ghidra export failed: see {work}/ghidra-console.log')
            return None
    if subprocess.run([sys.executable, '-I', ROOT + '/tools/py/fix_ghidra_csv.py', ana + '/ghidra.csv', fixed],
                      stdout=subprocess.DEVNULL).returncode != 0:
        print(f'[ovl {tag}] fix_ghidra_csv refused the export (unsafe overlap): check it by hand')
        return None
    json.dump(wanted, open(ana + '/ghidra.manifest.json', 'w'))
    return fixed


def gap_fill_rows(keep, image, load, code_end):
    """Code in the overlay that no row covers: functions reached only through a pointer, which
    Ghidra never saw called (efbase calls efevtt01's 0x8601E0 through a table: `missing-target
    kind=IndirectCall ... target=0x8601e0`). Same rule as the resident gap fill: a chunk that
    decodes as code and ends in a return or a jump becomes a `gap_ADDR` row."""
    out, covered = [], load + HEADER
    for start, end in sorted((int(r[1], 16), int(r[2], 16)) for r in keep) + [(code_end, code_end)]:
        if start > covered:
            out += merge_resident_csv.split_gap(image, load, covered, min(start, code_end),
                                                b_is_row_start=start < code_end)
        covered = max(covered, end)
    return out


def data_pointer_entries(keep, image, load, code_end):
    """Entry rows for function pointers in the overlay's own data. A word of the data part that
    points at a function boundary of this overlay's code (a stack prologue, or the instruction
    after a return) with no row starting there is a table entry Ghidra did not follow; called
    through the table it would be a missing target. Seven such targets in five overlays."""
    starts = sorted({int(r[1], 16) for r in keep})
    known = set(starts)
    out = []
    for off in range(code_end - load, len(image) - 3, 4):
        target = struct.unpack_from('<I', image, off)[0]
        if target % 4 or not (load + HEADER <= target < code_end) or target in known:
            continue
        if not at_function_boundary(image, target - load):
            continue
        inside = [int(x[2], 16) for x in keep if int(x[1], 16) <= target < int(x[2], 16)]
        if inside:
            stop = min(inside)
        else:
            i = bisect.bisect_right(starts, target)
            stop = starts[i] if i < len(starts) else code_end
        out.append([f'ptr_{target:08x}', f'0x{target:08X}', f'0x{stop:08X}', str(stop - target)])
        known.add(target)
    return out


def merged_function_entries(keep, image, load, code_end):
    """Entry rows for functions Ghidra folded into the row before them. The instruction after a
    `jr ra`, its delay slot and up to three words of zero padding starts a function (or a later
    block of the same one, which is as valid an entry). If it lies inside a row and no row starts
    there, a call through a pointer finds nothing: efbase's 0x7F1A20, a four-instruction setter
    inside `entry_007f1a14`, stopped the first battle that way. Two such starts in all overlays."""
    known = {int(r[1], 16) for r in keep}
    spans = [(int(r[1], 16), int(r[2], 16)) for r in keep]
    word = lambda a: struct.unpack_from('<I', image, a - load)[0]
    out = []
    a = load + HEADER
    while a < code_end - 8:
        if word(a) != 0x03E00008:                       # jr ra
            a += 4
            continue
        target, pad = a + 8, 0
        while target < code_end and word(target) == 0 and pad < 3:
            target, pad = target + 4, pad + 1
        if target < code_end and word(target) != 0 and target not in known:
            inside = [e for s, e in spans if s <= target < e]
            if inside:
                stop = min(inside)
                out.append([f'fn_{target:08x}', f'0x{target:08X}', f'0x{stop:08X}', str(stop - target)])
                known.add(target)
        a += 8
    return out


def is_call(word):
    """jal, or jalr (SPECIAL function 9)."""
    return (word >> 26) == 3 or ((word >> 26) == 0 and (word & 0x3F) == 9)


def missing_return_entries(keep, image, load, code_end):
    """Rows for return addresses that have no entry point.

    When Ghidra takes a callee for non-returning it ends the caller on the `jal` itself and starts
    another function at the delay slot. The generated caller then runs the call, sets pc to the
    return address and leaves, and the dispatcher finds nothing registered there (efevtt01:
    `missing-target ... target=0x860664` at the start of the first battle). 23 rows in 15 overlays
    end like this, none in the resident set. Each gets a `ret_ADDR` row from the return address to
    the end of the row that contains it."""
    starts = sorted({int(r[1], 16) for r in keep})
    known = set(starts)
    extra = []
    for r in keep:
        end = int(r[2], 16)
        ret = end + 4                                   # row ends on the call: delay slot at end
        if end - int(r[1], 16) < 4 or ret >= code_end or ret in known:
            continue
        if not is_call(struct.unpack_from('<I', image, end - 4 - load)[0]):
            continue
        inside = [int(x[2], 16) for x in keep if int(x[1], 16) <= ret < int(x[2], 16)]
        if inside:
            stop = min(inside)
        else:
            i = bisect.bisect_right(starts, ret)
            stop = starts[i] if i < len(starts) else code_end
        extra.append([f'ret_{ret:08x}', f'0x{ret:08X}', f'0x{stop:08X}', str(stop - ret)])
        known.add(ret)
    return extra


def delay_slot_joins(keep, image, load, code_end):
    """Join a row that ends on a conditional branch with the row that starts at its delay slot.

    Resident code calls fixed slot addresses (0x860660), so Ghidra starts a "function" there in
    every overlay, even where that address is the delay slot of a branch in the middle of a
    function. The row before then ends on the branch, and its not-taken path (branch + 8) leaves
    the row for an address no row starts at: efevtt02 locked on a black screen at 0x860664 when
    the tutorial's second part loaded. The earlier row is extended over the delay-slot row, so
    the function is whole again; the delay-slot row stays as an entry of its own. Calls ending a
    row the same way are left to missing_return_entries. Changes keep in place; returns the count."""
    word = lambda a: struct.unpack_from('<I', image, a - load)[0]
    joined = 0
    while True:
        by_start = {}
        for r in keep:
            s, e = int(r[1], 16), int(r[2], 16)
            by_start[s] = max(by_start.get(s, 0), e)
        changed = False
        for r in keep:
            s, e = int(r[1], 16), int(r[2], 16)
            if e - s < 4 or e not in by_start or by_start[e] <= e:
                continue
            d = row_flow.decode(word(e - 4), e - 4)
            if d is None or d[0] != 'branch' or not d[2]:
                continue
            new_end = min(by_start[e], code_end)
            r[2], r[3] = f'0x{new_end:08X}', str(new_end - s)
            joined += 1
            changed = True
        if not changed:
            return joined


def flow_entries(keep, image, load, code_end):
    """Entry rows for the exits the dispatcher cannot follow (row_flow.unreachable): branch, `j`
    and call targets outside their row, not-taken paths, fall-throughs off a row's end. Each gets a
    `flow_ADDR` row from the target to the end of the row containing it. A new row has exits of
    its own (a backward branch out of it), so this repeats until no new row appears."""
    word = lambda a: struct.unpack_from('<I', image, a - load)[0]
    zero = lambda a: word(a) == 0
    out = []
    for _ in range(8):
        spans = [(int(r[1], 16), int(r[2], 16)) for r in keep + out]
        bad, _ = row_flow.unreachable(spans, word, load + HEADER, code_end, want_zero=zero)
        targets = sorted({t for _, t, *_ in bad})
        if not targets:
            return out
        for t in targets:
            stop = row_flow.containing_end(spans, t, code_end)
            out.append([f'flow_{t:08x}', f'0x{t:08X}', f'0x{stop:08X}', str(stop - t)])
    raise SystemExit(f'flow_entries did not settle for the overlay at 0x{load:X}')


def check_exits(keep, image, load, code_end):
    """End state of the row rules: every exit of every row is a row start (or a label in its own
    row). Returns (problems, rows walked + exits checked)."""
    word = lambda a: struct.unpack_from('<I', image, a - load)[0]
    spans = [(int(r[1], 16), int(r[2], 16)) for r in keep]
    bad, counts = row_flow.unreachable(spans, word, load + HEADER, code_end, want_zero=lambda a: word(a) == 0)
    problems = [f'{c} 0x{t:08X} from row 0x{s:08X}-0x{e:08X} at 0x{a:08X}' for c, t, s, e, a in bad]
    problems += [f'row {r[0]} starts unaligned or is empty' for r in keep
                 if int(r[1], 16) % 4 or int(r[2], 16) <= int(r[1], 16)]
    return problems, sum(counts.values())


def make_set(entry, force):
    idx, name = entry['index'], entry['name'][:-4]
    tag = f'{idx:03d}'
    load = int(entry['load'], 16)
    image = open(f'{ROOT}/game/overlays/{entry["file"]}', 'rb').read()
    code_end = load + min(int(entry['image_size'], 16) + CODE_TAIL, len(image))   # tiny overlays end sooner
    out = f'{ROOT}/generated/ovl/{tag}'
    work = f'{ROOT}/work/ovl/{tag}'
    ana = f'{ROOT}/game/analysis/ovl/{tag}'
    elf = f'{ana}/SLUS_202.75.ovl{tag}.elf'

    fixed = ghidra_stage(entry, tag, work, ana, force)
    if fixed is None:
        return False
    # Entry points that only an overlay in the other slot calls (see find_cross_slot_targets).
    with open(fixed, newline='') as f:
        known = {int(r[1], 16) for r in list(csv.reader(f))[1:] if r}
    cross = sorted(t for t in _cross_targets[slot_of(load)]
                   if load + HEADER <= t < code_end and t not in known and at_function_boundary(image, t - load))
    wanted = {'format': SET_FORMAT, 'ghidra_csv': sha(fixed), 'recompiler': sha(RECOMP), 'elf': sha(elf)}
    if cross:
        wanted['cross_slot_entries'] = [f'0x{t:08X}' for t in cross]

    with open(fixed, newline='') as f:
        rows = list(csv.reader(f))
    keep = []
    for r in rows[1:]:
        if not r:
            continue
        start, end = int(r[1], 16), int(r[2], 16)
        if start % 4 or not (load + HEADER <= start < code_end):
            continue
        if end > code_end:                      # a range running into the data part: clamp, and
            end = code_end                      # keep the Size column true
            r = [r[0], r[1], f'0x{end:08X}', str(min(int(r[3]), end - start))]
        if end > start:
            keep.append(r)
    joins = delay_slot_joins(keep, image, load, code_end)
    gaps = gap_fill_rows(keep, image, load, code_end)
    if gaps:
        keep.extend(gaps)
        keep.sort(key=lambda r: int(r[1], 16))
    merged = merged_function_entries(keep, image, load, code_end)
    if merged:
        keep.extend(merged)
        keep.sort(key=lambda r: int(r[1], 16))
    pointers = data_pointer_entries(keep, image, load, code_end)
    if pointers:
        keep.extend(pointers)
        keep.sort(key=lambda r: int(r[1], 16))
    returns = missing_return_entries(keep, image, load, code_end)
    if returns:
        keep.extend(returns)
        keep.sort(key=lambda r: int(r[1], 16))
    if cross:
        fun_starts = sorted(int(r[1], 16) for r in keep)
        for target in cross:
            if target in fun_starts:            # gap fill or a pointer rule found it already
                continue
            i = bisect.bisect_right(fun_starts, target)
            end = fun_starts[i] if i < len(fun_starts) else code_end
            keep.append([f'xovl_{target:08x}', f'0x{target:08X}', f'0x{end:08X}', str(end - target)])
        keep.sort(key=lambda r: int(r[1], 16))
    # Last, after every rule that adds or changes rows: entries for exits nothing else covers.
    flows = flow_entries(keep, image, load, code_end)
    if flows:
        keep.extend(flows)
        keep.sort(key=lambda r: int(r[1], 16))
    # End state, checked on every run (also for a set that is up to date): no exit left.
    problems, checked = check_exits(keep, image, load, code_end)
    if problems or checked < len(keep):
        for p in problems[:20]:
            print(f'[ovl {tag}] unreachable exit: {p}')
        print(f'[ovl {tag} {name}] row end-state check FAILED ({len(problems)} problems, {checked} rows and exits checked)')
        return False
    # The rows are what the set is made from: a change of the row rules redoes exactly the sets
    # whose rows change.
    before_rows = dict(wanted)
    wanted['rows'] = hashlib.sha256('\n'.join(','.join(r) for r in keep).encode()).hexdigest()[:16]
    manifest = out + '/set.manifest.json'
    if not force and os.path.exists(out + '/register_functions.cpp'):
        if manifest_ok(manifest, wanted):
            print(f'[ovl {tag} {name}] up to date')
            return True
        # A set from before the manifest recorded its rows: adopt it if it was made from these rows.
        try:
            with open(ana + '/overlay.csv', newline='') as f:
                made_from = [r for r in list(csv.reader(f))[1:] if r]
        except OSError:
            made_from = None
        if manifest_ok(manifest, before_rows) and made_from == keep:
            json.dump(wanted, open(manifest, 'w'))
            print(f'[ovl {tag} {name}] up to date (rows recorded)')
            return True
    os.makedirs(work, exist_ok=True)
    shutil.rmtree(out, ignore_errors=True)
    if not keep:
        # An overlay with no code of its own (data only): a valid, empty set is not needed.
        print(f'[ovl {tag} {name}] no functions inside 0x{load + HEADER:X}-0x{code_end:X}: no set')
        return True
    with open(ana + '/overlay.csv', 'w', newline='') as f:
        w = csv.writer(f, lineterminator='\n')
        w.writerow(rows[0])
        w.writerows(keep)
    os.makedirs(out)
    with open(work + '/overlay.toml', 'w', newline='\n') as f:
        f.write(f'''# Kessen II overlay {idx} ({name}): generated by tools/py/make_overlay_sets.py
[general]
input = "{elf}"
ghidra_output = "{ana}/overlay.csv"
output = "{out}/"
single_file_output = false
patch_syscalls = false
patch_cop0 = true
patch_cache = true
symbol_prefix = "ovl{tag}_"
table_register_function = "k2RegisterOvl{tag}"
guest_abi = true
guest_set_id = "ovl{tag}"
stubs = []
skip = []

[patches]
instructions = []
''')
    rc = run([RECOMP, work + '/overlay.toml'], work + '/recomp.log', cwd=out)
    log = open(work + '/recomp.log', 'rb').read().decode('utf-8', 'replace')
    summary = [l for l in log.splitlines() if l.startswith(('Functions processed', 'Unhandled', 'Warnings'))]
    ok = (rc == 0 and 'Unhandled instructions: 0' in log and 'skipped: 0, decode failures: 0' in log
          and os.path.exists(out + '/register_functions.cpp'))
    if ok:
        for fn in os.listdir(out):
            if fn.endswith('.cpp') and b'// ERROR' in open(f'{out}/{fn}', 'rb').read():
                ok = False
                print(f'[ovl {tag}] // ERROR marker in {fn}')
    print(f'[ovl {tag} {name}] code 0x{load + HEADER:X}-0x{code_end:X} rows={len(keep)} '
          + (f' (+{len(cross)} cross-slot entries)' if cross else '')
          + (f' (+{len(returns)} return entries)' if returns else '')
          + (f' (+{len(gaps)} gap-fill rows)' if gaps else '')
          + (f' (+{len(pointers)} data-pointer entries)' if pointers else '')
          + (f' (+{len(merged)} merged-function entries)' if merged else '')
          + (f' ({joins} delay-slot joins)' if joins else '')
          + (f' (+{len(flows)} flow entries)' if flows else '')
          + ' | ' + ' | '.join(summary) + ('' if ok else '  FAILED'))
    if ok:
        json.dump(wanted, open(out + '/set.manifest.json', 'w'))
    else:
        shutil.rmtree(out, ignore_errors=True)
    return ok


def registry_text(sets):
    """The overlay registry source for (index, name, load address) of every set: linked into the exe in a static build,
    compiled into kessen2_overlays.dll (exported k2OverlaySets) in a DLL build. Guest ABI v2: each set's register
    function under its own name."""
    lines = ['// Generated by tools/py/make_overlay_sets.py (or app/first_start_build.cpp): the overlay sets of this build.',
             '#include "overlay_registry.h"', '']
    for index, _, _ in sets:
        lines.append(f'extern "C" int32_t k2RegisterOvl{index:03d}(const Ps2HostApi *api, Ps2GuestTable *table);')
    lines += ['', 'K2_OVERLAY_REGISTRY_EXPORT const K2OverlaySet k2OverlaySets[] = {']
    for index, name, load in sets:
        lines.append(f'    {{{index}u, "{name}", 0x{load:x}u, "{index:03d}", &k2RegisterOvl{index:03d}}},')
    lines += ['    {0u, nullptr, 0u, nullptr, nullptr}, // terminator', '};', '']
    return '\n'.join(lines)


def write_registry(entries):
    base = ROOT + '/generated/ovl'
    os.makedirs(base, exist_ok=True)
    # Only sets that carry a manifest (a complete, checked run) go in; anything else is removed.
    have = []
    for e in entries:
        d = f'{base}/{e["index"]:03d}'
        if os.path.exists(d + '/register_functions.cpp') and os.path.exists(d + '/set.manifest.json'):
            have.append(e)
        elif os.path.isdir(d):
            shutil.rmtree(d, ignore_errors=True)
    # registry_text() is also what app/first_start_build.cpp writes on the player's PC: keep the two the same.
    text = registry_text([(e['index'], e['name'][:-4], int(e['load'], 16)) for e in have])
    path = base + '/overlay_registry.cpp'
    if not os.path.exists(path) or open(path).read() != text:
        with open(path, 'w', newline='\n') as f:
            f.write(text)
    print(f'registry: {len(have)} overlay set(s)')


def main():
    args = sys.argv[1:]
    force = '--force' in args
    jobs = 1
    if '--jobs' in args:
        i = args.index('--jobs')
        jobs = max(1, min(8, int(args[i + 1])))
        del args[i:i + 2]
    entries = json.load(open(ROOT + '/game/overlays/overlays.json'))
    by_index = {e['index']: e for e in entries}
    names = [a for a in args if a != '--force']
    wanted = sorted(i for i in by_index if i != 1) if names == ['all'] else sorted({int(a) for a in names})
    assert wanted and all(i in by_index and i != 1 for i in wanted), \
        'give overlay indices from overlays.json (not 1: app.bin is resident)'
    for p in (BOOT_ELF, APP_BIN, RECOMP):
        sha(p)                                  # warm the cache before the threads start
    export_script_csv_key()
    find_cross_slot_targets(entries)
    # Each set is mostly subprocess work (Ghidra, ps2_recomp), so threads are enough.
    with ThreadPoolExecutor(max_workers=jobs) as pool:
        results = list(pool.map(lambda idx: (idx, make_set(by_index[idx], force)), wanted))
    failed = [idx for idx, ok in results if not ok]
    write_registry(entries)
    if failed:
        raise SystemExit(f'failed overlays: {failed}')


if __name__ == '__main__':
    main()
