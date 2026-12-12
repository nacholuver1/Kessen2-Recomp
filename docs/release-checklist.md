# Public release checklist (SOP §6), state 2026-12-12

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
- [x] Before/after images dropped (user, 2026-12-11).

## Decision 2026-12-11: SOURCE-ONLY public release
The user chose option (a): make the repo public with no binary or zip. B1 (exe contains recompiled game code) and B2 (build from clean public tree) apply only to a later binary; the binary route is a first-start translation step on the player's PC, like Crimson Skies (not yet built). README and release notes now say so. Before flipping the repo public still to do (user's calls): push the main repo and the PS2Recomp fork branch `kessen2-next` publicly (the pin 2986af0 must be fetchable via .gitmodules), check git history with content-check, decide on the three before/after images (Koei art), and keep `.gitmodules` pointing at a fork that carries the pinned commit. B3 (licence texts) is needed when binaries or DLLs are shipped.

## State 2026-12-12: first-start build done (steps 0-3), item 4 (review and release prep) done
- Built: the player's PC builds the game code from the disc (`docs/first-start-build.md`); B1/B2/B3 are met by
  construction: the zip holds no game code (packager refuses it, content check over the zip), the player builds from
  committed rows with the bundled recompiler and Clang, `compiler\LLVM-LICENSE.txt` ships, README and
  THIRD_PARTY_NOTICES name LLVM. Item-4 review: Codex round 4 and one Fable pass (findings in the doc).
- README, release notes, THIRD_PARTY_NOTICES updated; `--iso`/`--elf`/`--japanese-iso` take wide paths.
- **Still the user's, before any zip goes out:** (1) watch one real first start (window, then the first game screens);
  (2) publish the fork `PS2Recomp` branch `kessen2-next` (GPL; the zip's recompiler, analyzer and runtime headers come
  from it; `.gitmodules` must point at a public fork that carries the pin); (3) decide push / make-public / tag and
  upload of the zip (the zip is in `work/release`, never pushed); (4) fill in "Tested on" and the SHA-256 in the
  release notes; (5) test the updater round trip (old build + `K2_UPDATE_URL`) and check `recomplauncher.json` in the
  launcher's Developer tools; (6) decide the three Koei before/after images (already dropped).
- Also from the Fable pass (user decisions): fetch script and recorded origin for the bundled Clang (the packager takes it from
  the Crimson Skies dist folder); name main, fork and PCSX2 pins in the zip's notices; build on a low-core / Defender-on /
  long-path PC (only 16 threads tested); explain the replay's two paths; killed-build and corrupted-DLL checks rerun on the final zip: pass; settle the FFmpeg DLL licence. lld-link.exe: 1/70 VirusTotal (Trapmine ML).
- FFmpeg licence checked 2026-12-12: the shipped `ffmpeg.exe` and DLLs report LGPL-2.1-or-later (`ffmpeg -L`; configuration has no `--enable-gpl`, `--enable-version3` or `--enable-nonfree`), build System233/ffmpeg-msvc-prebuilt n7.1; matches THIRD_PARTY_NOTICES. Closes B3 for FFmpeg; the shipped FFmpeg version string is `b08d796`, so the notice should name that commit with the source link when tags are set.

- [x] User watched one real first start from the final zip (2026-12-12): built and ran fine. Still open: fork source public, push/public/tag decisions.

- [x] Fork source public (2026-12-12): `kessen2-next` a7e07ff pushed to nacholuver1/PS2Recomp; `.gitmodules` already points there. Still to check after the main repo goes public: anonymous clone plus `git submodule update`.

- [x] Updater round trip tested 2026-12-12 (local test server, `K2_UPDATE_URL=file:///...latest.json`, a fake v1.0.1 zip with a marker file and a changed README, digest in the JSON): the update dialog appeared, Yes downloaded, verified the SHA-256, unpacked and swapped the files (marker present, README replaced), `kessen2.ini`, `game\code` and `mc0` untouched, the new exe restarted itself (and cleaned its `.old` files at start: none left). Not tested: a wrong digest, a failed swap/rollback, the No answer, the real GitHub API.
- recomplauncher.json: checked by hand against the current RecompLauncher developer docs (2026-12-12; added `saves`). The launcher's Developer tools check can only be run after the project is submitted to RecompLauncher, which needs a public release: do it then, before announcing.
- History rewritten 2026-12-12 (git filter-branch; tree identical): 4 commits authored with a personal email now use the GitHub noreply address, and the three before/after JPGs are gone from history. All commit hashes from `eabab39` on changed (old `main` kept as `work/pre-rewrite-main.bundle`, local only, never push it). Private `origin/main` was force-pushed. Old commits may still be fetchable by hash on GitHub until it garbage-collects: ask GitHub support to purge before the repo goes public if that matters. Pre-flip scan on a fresh clone: history has no game-file types, no blob over 1 MB except `analysis/rows/resident.csv` (addresses only) and SMAA `AreaTex.h`; no generated-code shapes in any revision; the submodule fetches `a7e07ff` from the public fork.
- README: the repository README stays source-only until a release exists; `tools/package-release.py` writes the zip's own README from it (status block and "Using it" heading rewritten; it stops if those markers disappear). Done 2026-12-12: zip repackaged, SHA-256 in the release notes.
- Compiler provenance done (2026-12-12): `tools/fetch-llvm.py` fetches the official `llvmorg-23.1.6` Windows x64 archive (GitHub digest pinned), extracts clang, lld-link and the resource headers, and pins their hashes; the packager refuses any other compiler. The Crimson Skies compiler we used before was a different build of the same commit (hashes differ); the official one gives byte-identical game DLLs in a clean-folder first start (317 s). The zip in `work/release` was repackaged with it (SHA-256 in the release notes). Needs `pip install --user zstandard`.
- Weak-PC build test (2026-12-12): first start, build-only, process limited to 2 logical cores at low priority (the builder still used 15 jobs: it counts cores, not the affinity limit), in a folder path of 171 characters: built in 1,484 s (about 25 min), no failure, DLLs byte-identical to the developer build. Not tested: a real few-core CPU (job count and memory use differ), Defender real-time scanning (the build writes about 68,000 small files; a slow scan could lengthen it), paths near MAX_PATH. Release notes say "longer on fewer cores".
- Binary = source (2026-12-12): the first zip's kessen2.exe was built in the working tree with two uncommitted off-by-default diagnostics (`app/fig_helper.cpp`, fork `ps2_runtime.cpp`). The release zip is now built from a clean clone of committed HEAD plus the pinned public fork commit (`work/clean`, configured without CMAKE_BUILD_TYPE; the diagnostic string is absent from the exe). Clean-folder build-only first start from it: DLLs byte-identical, 315 s; VirusTotal kessen2.exe 0/68. Not rerun on this exe: `--selftest` and the replay checks (it differs from the tested exe only by the removed diagnostics).
- `--selftest` on the clean-built exe (2026-12-12, headless): passed (0 failures), the same 5 known HLE-audit mismatches (ClipScreen family), game DLLs.
- **Published 2026-12-12:** GitHub release v1.0.0 (tag on commit 504998e) with `Kessen2PC-1.0.0-Windows-x64.zip`, GitHub digest sha256:e5ef40da... = the packaged zip. Open: RecompLauncher submission (needs artwork we draw ourselves, no game art), GitHub support purge of the old commits, announcement post.
- RecompLauncher's submit check flagged `saves` (must be plain path strings): fixed in 8f2fd95; the v1.0.0 tag was moved to the commit that carries the fix and the zip asset replaced (`gh release upload --clobber`); nobody had downloaded the first asset.
