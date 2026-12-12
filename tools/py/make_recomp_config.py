"""Build the ps2_recomp config from the ps2_analyzer output plus our hand-made overrides.

Usage: python -I tools/py/make_recomp_config.py <analyzer_toml> <ghidra_csv> <input_elf> <out_toml>

The analyzer TOML provides the SDK names (SCE symbol database), entry points and MMIO notes; the
Ghidra CSV provides the function boundaries. The overrides below are ours and are documented in
docs/research.md ("Analysis pipeline"). Every override checks that it applied, so a change in
the analyzer's output shows up here instead of slipping through silently.
"""
import csv as csvmod, os, re, struct, sys, tomllib

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))).replace(os.sep, '/')
GENERATED = ROOT + '/generated/'

# The overrides live in analysis/recomp_overrides.json, which the player-side build (app/first_start_build.cpp)
# reads too, so both make the same config. What they are:
# - skip: ranges never recompiled, address only ("@0xADDRESS"). NEVER "name@0xADDR": ps2_recomp then also skips EVERY
#   function with that name (two entries named caseD_3/caseD_5 once skipped 128 real switch-case blocks). Empty now.
# - extra_stubs: library functions the SCE symbol database does not match, bound by hand to runtime handlers
#   (sceCdDiskReady: spins forever on the IOP without CDVDFSV).
# - unbind: library functions the analyzer binds that must stay the game's own code. The toolkit's pow and fabs take
#   floats in $f12/$f14, but the game's are soft-float doubles in GPRs: bound to the host, the message formatter at
#   0x13E750 lost its numbers. sprintf, rand, _mbtowc_r and __ieee754_rem_pio2f: the --selftest HLE audit
#   (app/hle_audit.cpp, 2026-11-28) found host and game copy disagree.
# - patches: (address, original word, patched word). The original word is checked in the ELF: a site that does not hold
#   it stops the script. PCSX2's COP2 MAC-flag patch for SLUS-20275 (cfc2 before the vsub at 0x16EFB0); the soldier
#   3D distance and soldier budget patches (docs/battle-detail.md; app/soldier_distance.h writes the guest words).
OVERRIDES = os.path.join(ROOT, 'analysis', 'recomp_overrides.json')


def load_overrides(path=OVERRIDES):
    import json
    with open(path, encoding='utf-8') as f:
        d = json.load(f)
    assert d.get('format') == 1, f'{path}: unknown format'
    pairs = lambda key: [(e['entry'], e['why']) for e in d[key]]
    patches = [(int(e['address'], 16), int(e['original'], 16), int(e['value'], 16), e['why']) for e in d['patches']]
    return pairs('skip'), pairs('extra_stubs'), pairs('unbind'), patches


SKIP, EXTRA_STUBS, UNBIND, PATCHES = load_overrides()


def elf_word(elf_bytes, address):
    """The 32-bit word at a virtual address of the ELF's PT_LOAD segments."""
    phoff = struct.unpack_from('<I', elf_bytes, 0x1C)[0]
    phentsize, phnum = struct.unpack_from('<HH', elf_bytes, 0x2A)
    for i in range(phnum):
        p_type, off, vaddr, _, filesz = struct.unpack_from('<5I', elf_bytes, phoff + i * phentsize)
        if p_type == 1 and vaddr <= address < vaddr + filesz:
            return struct.unpack_from('<I', elf_bytes, off + address - vaddr)[0]
    raise SystemExit(f'patch address {address:#x} is not in the ELF')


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
    # Guest ABI (docs/first-start-build.md step 2): generated code includes ps2_guest_abi.h only and registers through
    # k2RegisterResident (k2_register in kessen2_game.dll); the host owns the function table.
    t = sub_once(r'^\[general\]\n', lambda m: m.group(0) + 'guest_abi = true\nguest_set_id = "resident"\n'
                 'table_register_function = "k2RegisterResident"\n',
                 t, 'guest_abi')
    # The analyzer NOPs stores it thinks are self-modifying code; on this game they are stores to
    # data (e.g. 0x1C85C0 in sceMpegAddBs), so every one of them would break the game.
    elf_bytes = open(elf, 'rb').read()
    for address, original, _, why in PATCHES:
        found = elf_word(elf_bytes, address)
        assert found == original, f'patch site {address:#x} holds {found:08X}, not {original:08X} ({why})'
    ours = ''.join(f'  {{ address = "0x{a:08X}", value = "0x{v:08X}" }},  # {why}\n' for a, _, v, why in PATCHES)
    t = sub_once(r'^\[patches\].*?(?=^\[performance\])',
                 '[patches]\n# analyzer NOP patches removed: false positives (stores to data, not code)\n'
                 '# ours: tools/py/make_recomp_config.py PATCHES\n'
                 'instructions = [\n' + ours + ']\n\n', t, 'drop analyzer patches')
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
    for s, _ in UNBIND:
        assert addr_of(s) in starts, f'unbind entry {s} is not a function start in the Ghidra CSV (it must be recompiled)'
        t = sub_once(r'^  "' + re.escape(s) + r'",\n', '', t, f'unbind {s}')
    extra = ''.join(f'  "{s}",  # hand binding: {why}\n' for s, why in EXTRA_STUBS)
    t = sub_once(r'^stubs = \[\n', lambda m: m.group(0) + extra, t, 'extra stubs')
    # End-state checks on the parsed config, not on the text.
    cfg = tomllib.loads(t)
    g = cfg['general']
    assert g['input'] == fwd(elf) and g['ghidra_output'] == fwd(csv), 'input paths not applied'
    assert g['output'] == GENERATED, 'output path not applied'
    assert g['guest_abi'] is True and g['table_register_function'] == 'k2RegisterResident' and g['guest_set_id'] == 'resident', \
        'guest ABI not applied'
    wanted = [{'address': f'0x{a:08X}', 'value': f'0x{v:08X}'} for a, _, v, _ in PATCHES]
    assert cfg['patches'] == {'instructions': wanted}, f'patches section differs: {cfg["patches"]}'
    assert g['skip'] == [s for s, _ in SKIP], f'skip list differs: {g["skip"]}'
    for s, _ in EXTRA_STUBS:
        assert g['stubs'].count(s) == 1, f'hand binding {s} missing or duplicated'
        bound = g['stubs'] + g.get('untracked_stubs', []) + g.get('entry_points', [])
        others = [x for x in bound if x != s and addr_of(x) == addr_of(s)]
        assert not others, f'{addr_of(s):#x} is already named by the analyzer: {others}'
    for s, _ in UNBIND:
        bound = g['stubs'] + g.get('untracked_stubs', [])
        assert not [x for x in bound if addr_of(x) == addr_of(s)], f'{s} is still bound to a runtime handler'
    named = len(g.get('stubs', [])) + len(g.get('untracked_stubs', []))
    assert named >= 200, f'only {named} stub names: did the SCE symbol database load?'
    open(out, 'w').write(t)
    print(f'wrote {out}: {named} stub names, {len(g.get("entry_points", []))} entry points, '
          f'{len(SKIP)} skips, {len(UNBIND)} unbound, analyzer patches removed, {len(PATCHES)} instruction patches')


if __name__ == '__main__':
    main()
