**Kessen II PC 1.0.5.** Source and build instructions: https://github.com/nacholuver1/Kessen2-Recomp (tag `v1.0.5`; the zip was built from commit 984620c and the PS2Recomp fork commit 1b1f84a).

Fixes the **launcher acting twice on one click or key press** (issue #5). **Verified on Windows only; Proton is still untested.**

**Please check your launcher settings.** Earlier versions from 1.0.2 could change and save a setting without you noticing: Internal Resolution, Anti-Aliasing, Memory Card Backup, Rumble, Show Launcher at Start, Launcher Text Size, the mouse settings or a key binding. This update does not change them back. In particular, check that **Memory Card Backup** is still on.

- **The double action.** Opening a page or going back could also act on whatever was under the pointer or selected on the new page: Bindings started changing a control, "Back" there could close the launcher.
- **Esc while setting a key.** A very quick tap of Esc (or Backspace / Delete) could be saved as the key. It now cancels (or clears).
- **Thanks to [dorugeber](https://github.com/dorugeber)** for reporting it, working out the cause and suggesting the fix.
- Checked by sending clicks and key presses to the launcher: six checks fail with the old code and pass with the fix. Not checked with a game controller.

| Download | Who it is for |
|---|---|
| `Kessen2PC-1.0.5-Windows-x64.zip` | Windows 10/11 (64-bit) players with their own US disc |

### Known issues
- Everything in 1.0.3's list still applies. Proton/SteamOS: **untested** since 1.0.2's fixes.

### Downloads
- **Windows** (10/11, 64-bit, Direct3D 11): `Kessen2PC-1.0.5-Windows-x64.zip`

You need your own US Kessen II disc (SLUS-20275) as an `.iso`. This download contains no game data. Updating from an earlier version: the program (or RecompLauncher) offers this release itself; your settings, saves and game files stay.

Tested on: **AMD Ryzen 7 5700X (8 cores, 16 threads), NVIDIA GeForce RTX 4070 SUPER, 32 GB RAM, Windows 11**.

SHA256 of the zip: `4b96c9abf6e133516ee5a7490bb52c931711dced63668908fc598ed212af0cb1`
VirusTotal: (2026-12-29) `kessen2.exe` 6ecf2fa1804bdb78c2b3b0bc55e8fba2bfd08449635b6d009442bf25078dc3c7: 0 of 70 (Microsoft: undetected).

Reviewed by Codex; written with the help of Claude (AI assistance).
