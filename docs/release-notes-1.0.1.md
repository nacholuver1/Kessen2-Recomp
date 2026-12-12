**Kessen II PC 1.0.1 (DRAFT, not released; the version number in `CMakeLists.txt` is not bumped yet).** Source: https://github.com/nacholuver1/Kessen2-Recomp

A small update: groundwork for the Steam Deck and Proton, which is still **untested** (we have no Deck).

- **Steam Deck first-start preset.** On a first start where Steam sets `SteamDeck=1`, the new `kessen2.ini` gets 2x internal resolution, Smooth 60 off, far soldiers off and the battle HUD "sharp". On a PC with a Deck-like CPU (4 cores + SMT, boost off) these cut the game thread's time per frame in battles by about 15-25% (release defaults were marginal there, the preset was not). Existing settings are never changed.
- **Shader compiler bundled.** The zip now carries Microsoft's `d3dcompiler_47.dll` next to the exe (from the Windows SDK redistributables; version and SHA-256 listed below). Under Proton the exe folder's copy is used before Wine's, which gave a black screen in a sibling project. Whether it matters here is unknown.
- **Better logs for reports.** The system block names Steam Deck and the Proton tool when it can tell, and which shader compiler loaded. `/home/<name>` and `/run/media/<name>` paths are masked like Windows user names.
- **Clearer messages.** If Windows' `curl.exe` or `tar.exe` is missing (Proton), the updater and the Battle HUD download say so instead of failing silently.
- **Launcher rows** for internal resolution and graphics API (Direct3D 11, 12 or Vulkan; Smooth 60 needs Direct3D 11).
- New issue form: **Steam Deck report**.

### Known issues
- Everything in 1.0.0's list still applies. Steam Deck/Proton: **untested**, no speed claim; the first-start build under Proton is untimed.
- The Deck preset is a guess backed by a PC imitation (CPU only; not GPU, Wine/DXVK, memory or the Deck's shared 15 W budget).

### Before publishing (checklist, delete when done)
- [ ] Bump `project(Kessen2PC VERSION ...)`, build a player build, package, `sh tools/content-check.sh <folder>`.
- [ ] Record the bundled `d3dcompiler_47.dll` version and SHA-256 here; VirusTotal on the new exe (`python -I D:/Tools/ai-home/vt_check.py`).
- [ ] Clean-folder first start of the unzipped release; the user tests it locally first.
- [ ] Re-check `recomplauncher.json` in the launcher's Developer tools.
- [ ] Review: small diff (<150 lines outside the manifest and docs) touching no game logic, timing or renderer: Codex review may be skipped per the SOP; Fable stands in until Dec 23 if wanted.
- [ ] Tested on: (hardware of the final test).
