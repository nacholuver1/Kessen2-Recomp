**Kessen II PC 1.0.3.** Source and build instructions: https://github.com/nacholuver1/Kessen2-Recomp (tag `v1.0.3`).

New: **bring your PS2 or PCSX2 save over** (issue #3). **Verified on Windows only; Proton is still untested.**

- **Import Save.** A new "Import Save" row in the launcher (a file picker), or `kessen2.exe --import-card <file> [--overwrite]`. It reads a PCSX2 or PS2 memory card image (`.ps2`, `.mc2`, `.mcd`; 8 MB, with or without the extra error-correction bytes) or a PSU export of the save, and writes the US save (`BASLUS-20275DATA`) into the port's memory card folder (`game\disc\mc0`). `.max`, `.cbs` and `.xps` exports: convert to PSU first. Japanese and European saves are refused, and the message lists what the file holds.
- **Safe by design.** The file is only read. The save is built in a staging folder and checked before it goes in. A save that is already on the card is never replaced unless you confirm (launcher) or pass `--overwrite`; then a verified copy of the memory card goes to `backups\import-mc0-<date>` first, and the old save stays until the new one is in place. Close the game before importing.
- Checked against cards and PSU exports made by an independent tool (mymcplus, byte for byte), 95 synthetic-card checks (page layouts, fragmented files, corrupt and truncated images, hostile file names, interrupted overwrite), and in the game: the imported save was read by the game's own Load Game and the campaign and a battle ran from it. Not checked: saving again after the battle, and a card dumped from a real PS2 (we have none; the format is the same).

### Known issues
- Everything in 1.0.2's list still applies. Proton/SteamOS: **untested**.
- The card's error-correction bytes are skipped, not verified; a damaged card shows up as a refused import or as the game's own error.
- Seen while testing, not caused by this release and not yet investigated: in windowed mode the picture can go black after the window loses focus (the game keeps running).

### Downloads
- **Windows** (10/11, 64-bit, Direct3D 11): `Kessen2PC-1.0.3-Windows-x64.zip`

You need your own US Kessen II disc (SLUS-20275) as an `.iso`. This download contains no game data. Updating from 1.0.2: the program (or RecompLauncher) offers this release itself; your settings, saves and game files stay.

Tested on: **AMD Ryzen 7 5700X (8 cores, 16 threads), NVIDIA GeForce RTX 4070 SUPER, 32 GB RAM, Windows 11**.

SHA256 of the zip: SHA_PLACEHOLDER
VirusTotal: VT_PLACEHOLDER

Reviewed by Codex (five rounds); written with the help of Claude (AI assistance).
