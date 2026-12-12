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

### Status 2026-12-12 (candidate zip, not published)
- Built from a clean clone of `cec7220` (fork pin a7e07ff) in `work/clean`; packaged as `work/release-101/Kessen2PC-1.0.1-Windows-x64.zip` (560 files: 1.0.0's plus `d3dcompiler_47.dll`; content check clean; expected DLL hashes unchanged from 1.0.0).
- Zip SHA-256 `e4cf6137...ee824c3`; `kessen2.exe` SHA-256 `09b7b9cb9f44e31c74ce6579861f48eceb1ce4f427b1e0b826bca0d81d89c706`; bundled `d3dcompiler_47.dll` 10.0.26100.7705, SHA-256 `a05f99734f7c4822fefc12b367af21fd0976ed6608752fb1e1e80b6ece7ecbbb`.
- **BLOCKED: VirusTotal flags this exe 1 of 67: Microsoft `Trojan:Win32/Wacatac.B!ml`** (machine-learning verdict; 1.0.0's exe was 0/68). Keep this exe and its hash; per the SOP rebuild one change at a time to find what tips it, never pack or pad, and submit the flagged exe to Microsoft as a false positive if it stays.
- VirusTotal bisect 2026-12-12 (all built in `work/clean`, scanned with `vt_check.py`; every variant `Trojan:Win32/Wacatac.B!ml`, 1 of 67-69):
  candidate 09b7b9cb... (full 1.0.1); V1 dcb41447... (no LoadLibrary shader-compiler probe); V2 f9e42ac1... (all session app changes reverted, only the version bump to 1.0.1); V3 7fc32621... (full 1.0.1, no VERSIONINFO resource).
  1.0.0's exe f977406d... shows 0/68 (possibly a cached older analysis). So none of our code changes cause it: Microsoft's ML verdict flips on tiny binary differences. Next: more benign variations, wait and rescan, and a false-positive submission of the exe to Microsoft (wdsi/filesubmission, the user's).
- **RESOLVED 2026-12-12:** linking with `/Brepro` (commit 862fa5e; earlier /Brepro commits 5ce138c and 95dbeed never reached the player exe, they sat in the K2_SYMBOLS block) gives `kessen2.exe` SHA-256 `062f7c4be7424b036d169ccb454fd23e9d9a9f6fe20c1e5f23ab142fd5d039f2`, VirusTotal 0 of 69, Microsoft undetected, scanned from inside the packaged zip. Variants: cache-flag /Brepro 2f927b6a... 0/69, /OPT:NOICF 83f784a0... 0/68; the same source linked plainly 352b502c... 1/68 (Wacatac.B!ml).
- **Final candidate zip (built from a clean clone of 862fa5e + fork a7e07ff):** `work/release-101/Kessen2PC-1.0.1-Windows-x64.zip`, SHA-256 `f766dcc7b2004b1b9ef0b5b53d0c08eae2b7eade9143ad1babd7975f0c792ebb`, 560 files, content check clean. Still open: the user's local test and clean-folder first start, the launcher manifest re-check, "Tested on", then tag and release.
