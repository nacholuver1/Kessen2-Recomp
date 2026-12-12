**Kessen II PC 1.0.1.** Source and build instructions: https://github.com/nacholuver1/Kessen2-Recomp (tag `v1.0.1`; the zip was built from commit 862fa5e and the PS2Recomp fork commit a7e07ff; later commits are documentation only).

A small update: groundwork for the Steam Deck and Proton, which is still **untested** (we have no Deck).

- **Steam Deck first-start preset.** On a first start where Steam sets `SteamDeck=1`, the new `kessen2.ini` gets 2x internal resolution, Smooth 60 off, far soldiers off and the battle HUD "sharp". On a PC with a Deck-like CPU (4 cores + SMT, boost off) these cut the game thread's time per frame in battles by about 15-25% (release defaults were marginal there, the preset was not). Existing settings are never changed.
- **Shader compiler bundled.** The zip now carries Microsoft's `d3dcompiler_47.dll` next to the exe (Microsoft, version 10.0.26100.7705, SHA-256 `a05f99734f7c4822fefc12b367af21fd0976ed6608752fb1e1e80b6ece7ecbbb`, from the Windows SDK redistributables). Under Proton the exe folder's copy is used before Wine's, which gave a black screen in a sibling project. Whether it matters here is unknown.
- **Better logs for reports.** The system block names Steam Deck and the Proton tool when it can tell, and which shader compiler loaded. `/home/<name>` and `/run/media/<name>` paths are masked like Windows user names.
- **Clearer messages.** If Windows' `curl.exe` or `tar.exe` is missing (Proton), the updater and the Battle HUD download say so instead of failing silently.
- **Launcher rows** for internal resolution and graphics API (Direct3D 11, 12 or Vulkan; Smooth 60 needs Direct3D 11).
- New issue form: **Steam Deck report**.

- **Reproducible link.** The exe is now linked with `/Brepro` (no timestamp). The same source linked without it drew Microsoft's machine-learning verdict `Trojan:Win32/Wacatac.B!ml` on VirusTotal (a false positive: 1 of 68; changing only the version number or removing our code changes did not clear it). The released exe scans 0 of 69.
- A diagnostic for the Smooth 60 helper (`K2_FIG_NONE_DIR`, off by default) is in the source.

### Known issues
- Everything in 1.0.0's list still applies. Steam Deck/Proton: **untested**, no speed claim; the first-start build under Proton is untimed.
- The Deck preset is a guess backed by a PC imitation (CPU only; not GPU, Wine/DXVK, memory or the Deck's shared 15 W budget).

### Downloads
- **Windows** (10/11, 64-bit, Direct3D 11): `Kessen2PC-1.0.1-Windows-x64.zip`

You need your own US Kessen II disc (SLUS-20275) as an `.iso`. This download contains no game data. Updating from 1.0.0: the program (or RecompLauncher) offers this release itself; your settings, saves and game files stay, and an existing `kessen2.ini` is never changed (the Steam Deck preset only applies to a new one).

Tested on: **AMD Ryzen 7 5700X (8 cores, 16 threads), NVIDIA GeForce RTX 4070 SUPER, 32 GB RAM, Windows 11**: the 1.0.0 release was play-tested there; **this 1.0.1 build was scanned and packaged but its clean-folder first start was not repeated before release**, so please report anything odd. Steam Deck/Proton: untested.

VirusTotal (2026-12-12): `kessen2.exe` 062f7c4be7424b036d169ccb454fd23e9d9a9f6fe20c1e5f23ab142fd5d039f2: 0 of 69 (Microsoft: undetected). Compiler files are unchanged from 1.0.0.
