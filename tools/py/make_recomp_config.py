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


# Library functions the analyzer binds to runtime handlers that must stay the game's own code, as
# ("name@0xADDRESS", reason). The toolkit's pow and fabs take floats in $f12/$f14 and answer in $f0,
# but the game's are the C library's double versions: on the EE a double is software floating point,
# passed and returned in one 64-bit GPR (a0, a1 -> v0). Bound to the host, every result was garbage:
# the message formatter at 0x13E750 builds each digit as value / pow(10.0, n), so post-battle messages
# lost their numbers ("from / to =/"). Unbound, they are recompiled like the rest of the double maths
# (dpadd, dpmul, litodp, dptoli are game code already).
UNBIND = [
    ('pow@0x0011C038', 'double pow: soft-float ABI in GPRs, the host handler reads $f12/$f14'),
    ('fabs@0x0011B198', 'double fabs: soft-float ABI in GPRs, the host handler reads $f12'),
    # Found by the --selftest HLE audit (app/hle_audit.cpp, 2026-11-28): host handler and game copy
    # called with the same inputs disagree.
    ('sprintf@0x00122180', 'host %f/%e print 0.00 (doubles read from the wrong place) and %hd ignores h'),
    ('rand@0x00122028', 'host generator differs and ignores the seed the game keeps at 0x1CB1E8'),
    ('_mbtowc_r@0x00120100', 'host returns 0 for n=0 where newlib returns -1'),
    ('__ieee754_rem_pio2f@0x00119DF0', 'host loses precision for large angles (12345 rad: other remainder)'),
]


# Instruction patches as (address, original word, patched word, reason). The original word is
# checked in the ELF: a patch site that does not hold it stops the script (another build of the
# game, or a stale table).
# PCSX2's GameIndex patch for SLUS-20275 (and every other region): in entry_0016ef70, cfc2 v1,vi17
# reads the MAC flags; on hardware a macro-mode op's flags show up a few cycles late, so the game
# reads the flags of the op BEFORE the vsub at 0x16EFB0. With instant flags (PCSX2, and our
# recompiler since the fork's MAC-flag commit) the cfc2 must move in front of the vsub.
PATCHES = [
    (0x0016EFB0, 0x4BE521AC, 0x48438800, 'PCSX2 COP2 patch: cfc2 v1,vi17 before the vsub'),
    (0x0016EFB4, 0x30848000, 0x4BE521AC, 'PCSX2 COP2 patch: vsub.xyzw vf6,vf4,vf5'),
    (0x0016EFB8, 0x4BE72B3C, 0x30848000, 'PCSX2 COP2 patch: andi a0,a0,0x8000'),
    (0x0016EFBC, 0x48438800, 0x4BE72B3C, 'PCSX2 COP2 patch: vmove.xyzw vf7,vf5'),
    # Soldier 3D-to-picture distance (docs/battle-detail.md). The game compares each soldier's camera distance
    # with the constant 6000.0f; read it instead from the guest word 0x000F0000, which the app writes at start
    # (app/soldier_distance.h; 6000.0f unless asked otherwise). 0x1466A4 is a branch delay slot whose path
    # joins at 0x1466B4, so it must change together with 0x1466B0.
    (0x001466A4, 0x3C0245BB, 0x3C02000F, 'soldier distance: lui v0,0x000F (delay slot)'),
    (0x001466B0, 0x3C0245BB, 0x3C02000F, 'soldier distance: lui v0,0x000F'),
    (0x001466B4, 0x34428000, 0x8C420000, 'soldier distance: lw v0,0(v0)'),
    (0x001715A0, 0x3C0245BB, 0x3C02000F, 'soldier distance, part switch: lui v0,0x000F'),
    (0x001715A4, 0x34428000, 0x8C420000, 'soldier distance, part switch: lw v0,0(v0)'),
    # 3D soldier budget (docs/battle-detail.md). FUN_00147100 stops giving soldiers a 3D model when their summed
    # cost (1.2 or 1.6, plus 0.8) reaches a budget the game sets (50 or 100). Load the three costs from guest words
    # 0x000F0004/8/C instead: the app writes the game's values, or zeros so only the 70-model cap is left.
    (0x0014714C, 0x3C023F99, 0x3C02000F, 'soldier cost 1.2: lui v0,0x000F'),
    (0x00147150, 0x3442999A, 0x8C420004, 'soldier cost 1.2: lw v0,4(v0)'),
    (0x0014715C, 0x3C023FCC, 0x3C02000F, 'soldier cost 1.6: lui v0,0x000F'),
    (0x00147160, 0x3442CCCD, 0x8C420008, 'soldier cost 1.6: lw v0,8(v0)'),
    (0x00147168, 0x3C023F4C, 0x3C02000F, 'soldier cost 0.8: lui v0,0x000F'),
    (0x0014716C, 0x3442CCCD, 0x8C42000C, 'soldier cost 0.8: lw v0,12(v0)'),
]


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
    t = sub_once(r'^\[general\]\n', lambda m: m.group(0) + 'guest_abi = true\ntable_register_function = "k2RegisterResident"\n',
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
    assert g['guest_abi'] is True and g['table_register_function'] == 'k2RegisterResident', 'guest ABI not applied'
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
