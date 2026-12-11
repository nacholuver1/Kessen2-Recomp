# Public release checklist (SOP §6), state 2026-12-11

Repo stays private until the user says go. Nothing is published before the user has tested the build.

## Done
- [x] `LICENSE` (GPL-3.0), `THIRD_PARTY_NOTICES.md`, content check clean over tracked files (`--tracked`).
- [x] History scan: no game-file names, no blob over 1 MB except SMAA `AreaTex.h` (third party).
- [x] `recomplauncher.json` present (re-check in the launcher's Developer tools before release).
- [x] README with AI-assistance statement and credits; bug-report issue form.
- [x] Private repo has description.

## Open (needs code or a decision)
- [ ] Uncommitted `app/fig_helper.cpp` (77 lines) and submodule state: commit or drop first.
- [x] Version: `project(Kessen2PC VERSION 0.0.1)` -> 1.0.0 from one source, shown in launcher and log.
- [x] Updater (built 2026-12-11; round trip with an old build and K2_UPDATE_URL NOT yet tested) (GitHub releases/latest, SHA-256 check, .old rollback, off switch, `RECOMPLAUNCHER=1`):
      not built. Reference: Crimson Skies `src/common/updater.cpp`.
- [x] VERSIONINFO resource built; still to do: VirusTotal on the exact release exe
      (`python -I D:/Tools/ai-home/vt_check.py <exe>`).
- [x] Packaging script `tools/package-release.py` (zip passes the content check; old text: ship `kessen2.exe` + needed DLLs only. Out dir also holds `ffmpeg.exe`, dev
      exes and `before-*.exe` backups that must not ship. Check FFmpeg DLL licence (GPL build?).
- [ ] Player log header block (version, OS, CPU, RAM, GPU, display, audio, settings; user names masked)
      and log rotation `.1`-`.3`: verify present.
- [ ] Linux: not supported by this toolkit path; say so in the README (done: Windows only) and ask.
- [ ] Player README and release notes with known issues and tested hardware.
- [ ] Clean-folder first start from the unzipped release (needs a game launch: ask the user first).
- [ ] Codex or Fable review (Fable stands in until Dec 23) of the release diff.
- [ ] `Co-Authored-By: Claude` on Claude commits; scan release folder with `content-check.sh <dir>`.
- [ ] User tests the build locally; then v1.0.0 tag/release, About + topics; the user flips visibility.

- [x] Japanese disc: README steps, optional launcher input, `--japanese-iso=PATH` (2026-12-11).
- [x] Before/after images in docs/images (user waived the no-images rule once, 2026-12-11; do not add more without asking).

## Decision 2026-12-11: SOURCE-ONLY public release
The user chose option (a): make the repo public with no binary or zip. B1 (exe contains recompiled game code) and B2 (build from clean public tree) apply only to a later binary; the binary route is a first-start translation step on the player's PC, like Crimson Skies (not yet built). README and release notes now say so. Before flipping the repo public still to do (user's calls): push the main repo and the PS2Recomp fork branch `kessen2-next` publicly (the pin 2986af0 must be fetchable via .gitmodules), check git history with content-check, decide on the three before/after images (Koei art), and keep `.gitmodules` pointing at a fork that carries the pinned commit. B3 (licence texts) is needed when binaries or DLLs are shipped.
