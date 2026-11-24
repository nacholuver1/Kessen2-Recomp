"""Build the ps2_recomp config from the ps2_analyzer output plus our hand-made overrides.

Usage: python -I tools/py/make_recomp_config.py <analyzer_toml> <ghidra_csv> <input_elf> <out_toml>

The analyzer TOML provides the SDK names (SCE symbol database), entry points and MMIO notes; the
Ghidra CSV provides the function boundaries. The overrides below are ours and are documented in
docs/research.md ("Analysis pipeline"). Every override checks that it applied, so a change in
the analyzer's output shows up here instead of slipping through silently.
"""
import re, sys

# Data that Ghidra marks as switch-case code: never recompile it.
SKIP = [
    ('caseD_3@0x00241978', 'data: officer name table, not code (Ghidra switch-target false positive)'),
    ('caseD_5@0x0024B610', 'data: tail of the same table'),
]


def fwd(p):
    return p.replace('\\', '/')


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
    t = sub_once(r'^output = ".*?"$', 'output = "D:/Kessen II/generated/"', t, 'output')
    # The analyzer NOPs stores it thinks are self-modifying code; on this game they are stores to
    # data (e.g. 0x1C85C0 in sceMpegAddBs), so every one of them would break the game.
    t = sub_once(r'^\[patches\].*?(?=^\[performance\])',
                 '[patches]\n# analyzer NOP patches removed: false positives (stores to data, not code)\n'
                 'instructions = []\n\n', t, 'drop analyzer patches')
    skip = 'skip = [\n' + ''.join(f'  "{s}",  # {why}\n' for s, why in SKIP) + ']'
    t = sub_once(r'^skip = \[\]$', skip, t, 'skip list')
    # End-state checks.
    assert 'value = "0x0"' not in t, 'analyzer patches still present'
    for s, _ in SKIP:
        assert f'"{s}"' in t, f'skip entry {s} missing'
    assert t.count('@0x') >= 500, 'far fewer SDK names than expected: did the symbol database load?'
    open(out, 'w').write(t)
    print(f'wrote {out}: {t.count("@0x")} named entries, {len(SKIP)} skips, analyzer patches removed')


if __name__ == '__main__':
    main()
