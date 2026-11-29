"""Set the PCSX2 2.8.2 settings we need for comparisons, keeping everything else as PCSX2 wrote it.
Keys checked against PCSX2 v2.8.2 source (QtHost.cpp, MainWindow.cpp, FullscreenUI_Settings.cpp).
Usage: python -I tools/py/pcsx2_config.py   (backs the ini up once as PCSX2.ini.orig)"""
import os, shutil

INI = 'D:/Tools/pcsx2-v2.8.2/inis/PCSX2.ini'
SDL = {  # DualShock 2 button -> SDL game controller binding, added beside the keyboard default
    'Up': 'DPadUp', 'Right': 'DPadRight', 'Down': 'DPadDown', 'Left': 'DPadLeft',
    'Triangle': 'FaceNorth', 'Circle': 'FaceEast', 'Cross': 'FaceSouth', 'Square': 'FaceWest',
    'Select': 'Back', 'Start': 'Start', 'L1': 'LeftShoulder', 'R1': 'RightShoulder',
    'L2': '+LeftTrigger', 'R2': '+RightTrigger', 'L3': 'LeftStick', 'R3': 'RightStick',
    'LUp': '-LeftY', 'LDown': '+LeftY', 'LLeft': '-LeftX', 'LRight': '+LeftX',
    'RUp': '-RightY', 'RDown': '+RightY', 'RLeft': '-RightX', 'RRight': '+RightX',
}
SET = {
    'UI': {'SetupWizardIncomplete': 'false'},
    'Filenames': {'BIOS': 'scph39001.bin'},            # the user's own US BIOS dump
    'MemoryCards': {'Slot1_Enable': 'true', 'Slot1_Filename': 'Kessen2-save.ps2'},
    'EmuCore/GS': {'OsdShowFPS': 'true', 'OsdShowSpeed': 'true', 'OsdShowCPU': 'true', 'OsdShowGPU': 'true'},
    'AutoUpdater': {'CheckAtStartup': 'false'},
}

if not os.path.exists(INI + '.orig'):
    shutil.copyfile(INI, INI + '.orig')
lines = open(INI, encoding='utf-8').read().splitlines()
out, section, seen = [], None, {}

def flush_missing(sec):
    for k, v in SET.get(sec, {}).items():
        if k not in seen.get(sec, set()):
            out.append(f'{k} = {v}')

for line in lines:
    s = line.strip()
    if s.startswith('[') and s.endswith(']'):
        if section is not None:
            while out and out[-1] == '':
                out.pop()
            flush_missing(section)
            out.append('')
        section = s[1:-1]
        seen.setdefault(section, set())
        out.append(line)
        continue
    if '=' in s and section is not None:
        key, _, val = s.partition('=')
        key, val = key.strip(), val.strip()
        seen[section].add(key)
        if key in SET.get(section, {}):
            line = f'{key} = {SET[section][key]}'
        elif section == 'Pad1' and key in SDL and 'SDL-0/' not in val:
            line = f'{key} = {val} & SDL-0/{SDL[key]}'
    out.append(line)
if section is not None:
    flush_missing(section)
for sec in SET:
    if sec not in seen:
        out += ['', f'[{sec}]'] + [f'{k} = {v}' for k, v in SET[sec].items()]
open(INI, 'w', encoding='utf-8', newline='\n').write('\n'.join(out) + '\n')

# End state, read back from the file.
text = open(INI, encoding='utf-8').read()
for sec, kv in SET.items():
    for k, v in kv.items():
        assert f'{k} = {v}' in text, f'{sec}/{k} not set'
assert text.count('SDL-0/') >= len(SDL), 'controller bindings missing'
print('PCSX2.ini updated:', ', '.join(f'{s}/{k}' for s, kv in SET.items() for k in kv), f'+ {len(SDL)} SDL bindings')
