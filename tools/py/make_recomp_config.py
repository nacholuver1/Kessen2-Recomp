"""Build the ps2_recomp config from the ps2_analyzer output plus our hand-made overrides.

Usage: python -I tools/py/make_recomp_config.py <analyzer_toml> <ghidra_csv> <input_elf> <out_toml>

The analyzer TOML provides the SDK names (SCE symbol database), entry points and MMIO notes; the
Ghidra CSV provides the function boundaries. The overrides below are ours and are documented in
docs/research.md ("Analysis pipeline"). Every override checks that it applied, so a change in
the analyzer's output shows up here instead of slipping through silently.
"""
import csv as csvmod, os, re, sys, tomllib

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))).replace(os.sep, '/')
GENERATED = ROOT + '/generated/'

# Ranges that must never be recompiled, as ("@0xADDRESS", reason): address only.
# NEVER write "name@0xADDR" here: ps2_recomp then also skips EVERY function with that name.
# Two entries named caseD_3/caseD_5 once skipped 128 real switch-case blocks across the game.
# Empty now: the officer-name table that needed skipping was only mistaken for code while
# app.bin was extracted 0x80 bytes off (docs/research.md, boot 4).
SKIP = [
]


# Library functions the SCE symbol database does not match, bound by hand to runtime handlers.
EXTRA_STUBS = [
    ('sceCdDiskReady@0x00114C80', 'libcdvd: delay loop, then SIF RPC bind to 0x8000059A with the '
                                  'mode as a 4-byte request; spins forever on the IOP without CDVDFSV'),
]


def fwd(p):
    p = p.replace('\\', '/')
    assert '"' not in p, f'path contains a double quote: {p}'
    return p


def sub_once(pattern, repl, text, what):
    new, n = re.subn(pattern, repl, text, count=1, flags=re.M | re.S)
    if n != 1:
        raise SystemExit(f'override "{what}" did not apply (pattern not found): check the analyzer output')
    return new


def main():
    analyzer, csv, elf, out = sys.argv[1:5]
    t = open(analyzer).read()
    t = sub_once(r'^input = ".*?"$', f'input = "{fwd(elf)}"', t, 'input')
    t = sub_once(r'^ghidra_output = ".*?"$', f'ghidra_output = "{fwd(csv)}"', t, 'ghidra_output')
    assert '"' not in GENERATED
    t = sub_once(r'^output = ".*?"$', f'output = "{GENERATED}"', t, 'output')
    # The analyzer NOPs stores it thinks are self-modifying code; on this game they are stores to
    # data (e.g. 0x1C85C0 in sceMpegAddBs), so every one of them would break the game.
    t = sub_once(r'^\[patches\].*?(?=^\[performance\])',
                 '[patches]\n# analyzer NOP patches removed: false positives (stores to data, not code)\n'
                 'instructions = []\n\n', t, 'drop analyzer patches')
    with open(csv, newline='') as f:
        rows = list(csvmod.reader(f))
    assert rows[0] == ['Name', 'Start', 'End', 'Size'], f'unexpected CSV header: {rows[0]}'
    starts = {int(r[1], 16) for r in rows[1:] if r}

    def addr_of(entry):          # "name@0x00114C80" or "@0x114c80" -> 0x114C80; plain names -> None
        return int(entry.rsplit('@', 1)[1], 16) if '@' in entry else None
    for s, _ in SKIP:
        assert s.startswith('@0x'), f'skip entry {s} must be address-only ("@0x..."), never name@address'
        assert addr_of(s) in starts, f'skip entry {s} is not a function start in the Ghidra CSV (stale?)'
    for s, _ in EXTRA_STUBS:
        assert addr_of(s) in starts, f'hand binding {s} is not a function start in the Ghidra CSV'
    if SKIP:
        skip = 'skip = [\n' + ''.join(f'  "{s}",  # {why}\n' for s, why in SKIP) + ']'
        t = sub_once(r'^skip = \[\]$', skip, t, 'skip list')
    extra = ''.join(f'  "{s}",  # hand binding: {why}\n' for s, why in EXTRA_STUBS)
    t = sub_once(r'^stubs = \[\n', lambda m: m.group(0) + extra, t, 'extra stubs')
    # End-state checks on the parsed config, not on the text.
    cfg = tomllib.loads(t)
    g = cfg['general']
    assert g['input'] == fwd(elf) and g['ghidra_output'] == fwd(csv), 'input paths not applied'
    assert g['output'] == GENERATED, 'output path not applied'
    assert cfg['patches'] == {'instructions': []}, f'patches section is not empty: {cfg["patches"]}'
    assert g['skip'] == [s for s, _ in SKIP], f'skip list differs: {g["skip"]}'
    for s, _ in EXTRA_STUBS:
        assert g['stubs'].count(s) == 1, f'hand binding {s} missing or duplicated'
        bound = g['stubs'] + g.get('untracked_stubs', []) + g.get('entry_points', [])
        others = [x for x in bound if x != s and addr_of(x) == addr_of(s)]
        assert not others, f'{addr_of(s):#x} is already named by the analyzer: {others}'
    named = len(g.get('stubs', [])) + len(g.get('untracked_stubs', []))
    assert named >= 200, f'only {named} stub names: did the SCE symbol database load?'
    open(out, 'w').write(t)
    print(f'wrote {out}: {named} stub names, {len(g.get("entry_points", []))} entry points, '
          f'{len(SKIP)} skips, analyzer patches removed')


if __name__ == '__main__':
    main()
