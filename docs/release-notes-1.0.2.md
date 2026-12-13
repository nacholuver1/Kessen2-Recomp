**Kessen II PC 1.0.2.** Source and build instructions: https://github.com/nacholuver1/Kessen2-Recomp (tag `v1.0.2`; the zip was built from commit df3d28d and the PS2Recomp fork commit a7e07ff; later commits are documentation only).

Fixes for the first report from a Proton/SteamOS player (issue #1). **Everything below was verified on Windows only; Proton is still untested** (we have no Deck or Ally).

- **The game now finds your disc, and says so when it can't.** `--iso` works as before (and is now checked). Otherwise the program looks, in this order, at a remembered path, the folder of `kessen2.exe`, its `game` folder, and then opens a file picker. The picked file is checked against the US release (SLUS-20275) before it is remembered in `kessen2.ini`, so a moved, cut-short or wrong disc is refused with a reason. This no longer depends on the working folder. 1.0.1 left silently, with no log, when it did not find `game\Kessen II (USA).iso` relative to the working folder; every failure before the game starts is now written to `logs\start-error.txt` and shown in a message box. Helper modes (the launcher's build step, `--prepare`, the test switches) keep their exit codes and progress lines.
- **No more `curl.exe` or `tar.exe`.** The update check, the Battle HUD upscaler download (HD textures use it too) and unpacking now use the program's own HTTPS client and zip reader, so nothing depends on Windows tools that Wine/Proton does not ship. The certificate check is never relaxed, downloads are SHA-256 pinned, an https-to-http redirect is refused, and a zip that tries to write outside its folder is refused. Failure messages name the step that failed. HD-texture problems never stop the game from starting.
- **Launcher text size.** A new "Launcher Text Size" row (100% to 200%, also `--ui-scale N`), and the rows scroll (keys, mouse wheel) when they don't fit the window.

### Known issues
- Everything in 1.0.1's list still applies. Proton/SteamOS: **untested**. Not checked there: the file picker and message boxes under gamescope (put the ISO in the `game` folder beside the exe to avoid them), whether the HTTPS client trusts GitHub's certificate inside a Proton prefix (if not, the message says so and nothing is bypassed), and the Real-ESRGAN program under Wine.
- The launcher row shows the saved text size while `--ui-scale` overrides it. A bad command line in a helper mode also writes `start-error.txt`.
- Updating from 1.0.1: its own updater still used `curl.exe`, which works on Windows; on Proton, update by hand once.
- No performance change in this release. 40-45 fps in big battles on a handheld was one uncontrolled report and is being gathered, not guessed at.

### Downloads
- **Windows** (10/11, 64-bit, Direct3D 11): `Kessen2PC-1.0.2-Windows-x64.zip`

You need your own US Kessen II disc (SLUS-20275) as an `.iso`. This download contains no game data. Updating from 1.0.1: the program (or RecompLauncher) offers this release itself; your settings, saves and game files stay and `kessen2.ini` is never changed except for the remembered `iso` line.

Tested on: **AMD Ryzen 7 5700X (8 cores, 16 threads), NVIDIA GeForce RTX 4070 SUPER, 32 GB RAM, Windows 11**: scripted checks (55 for disc discovery on this exe, 42 for download/unzip including certificate and redirect refusals, an updater round trip against a local fixture) and the real file picker clicked through (a Japanese disc refused, the US disc accepted and remembered); the clean-folder first start of this exact zip built the game code to the expected hashes. The game itself was not replayed for this release: the changes are in startup, launcher and download code. Steam Deck/Proton: untested.

VirusTotal (2026-12-13): `kessen2.exe` 7e302c32d47d3b95ae28adee5804e4fdc83cdd9297ecd5ee7d1327c048ad0ac9: 0 of 68 (Microsoft: undetected). Compiler files are unchanged from 1.0.0.

Reviewed by Codex (five rounds) and Fable (two); written with the help of Claude (AI assistance).
