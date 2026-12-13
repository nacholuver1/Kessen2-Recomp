# GitHub issue #1 (SteamOS / Proton, 1.0.1): plan and acceptance criteria

Written 2026-12-12 BEFORE the tests. Source: reporter on ROG Xbox Ally X20 (Ryzen AI Z2 Extreme, SteamOS 3.9.8,
Proton 11). Reviewed by Codex and Fable (briefs/answers in work/issue1-*). The user approved this scope and the
file-picker approach in chat.

## Findings from the reporter's logs (work/issue1/)
- Build log: clean, 1062 s on 14 jobs, DLLs byte-identical to the developer build. Progress lines are frequent.
- kessen2.log (Wine 11.0, 16 threads, desktop 1920x1080): settings are the desktop defaults (internal_resolution 6,
  Smooth 60 on, far soldiers on): the Deck preset did not apply (SteamDeck=1 is set by Steam on a Deck, not on an Ally).
  `update: no release information (offline ...)`: the update check uses System32 curl.exe, which Wine does not ship,
  so "offline" is the missing tool, not the network. The HD-textures "no internet" text has the same cause (probable,
  the reporter's on-screen text is not in the logs; `ai_hud.cpp:183-186`, `hd_textures.cpp:582`).
- Silent exit: `app/main.cpp:93` default disc is `game/Kessen II (USA).iso` relative to the working directory; a missing
  disc returns 2 from stderr before the log redirect (`main.cpp:604-609`). The README promises "choose the .iso" but no
  chooser exists. Not Proton-specific: any Windows player with the ISO elsewhere hits it.

## Acceptance criteria (fixed before testing)
A. Disc discovery (Windows-verifiable):
  1. `--iso X` explicit: used as is (relative to cwd), never overridden, never searched around; invalid -> clear error.
  2. No `--iso`: order = remembered `iso =` in kessen2.ini, `<exe>\Kessen II (USA).iso`, `<exe>\game\Kessen II (USA).iso`,
     any other `*.iso` in `<exe>` and `<exe>\game` that validates, then cwd `game/` (developer layout). Independent of cwd.
  3. Nothing valid found, interactive start: a file picker (GetOpenFileNameW; Wine implements it). The pick is validated
     (ISO 9660, SLUS_202.75, known SHA-256) BEFORE it is remembered. Cancel -> message + exit code, nothing remembered.
     Invalid disc -> message naming why, picker offered again (up to 3 tries).
  4. Remembered path that moved or is invalid: ignored with a log line, search continues, picker if needed.
  5. Paths with spaces and non-ASCII characters work (wide APIs).
  6. Helper modes (`--build-game-code`, `--prepare`, `--make-*`, `--check-japanese-voice`, test runs, K2_NO_MESSAGE_BOX):
     no picker, no message box, same exit codes as before, `progress` lines on stdout unchanged, play log not rotated.
  7. No silent pre-log exit in player mode: every early failure (bad arguments, disc not found/invalid, boot ELF read
     failure) lands in logs\kessen2.log AND a message box (unless K2_NO_MESSAGE_BOX).
B. Regression tests (script `tools/test-disc-discovery.ps1`, run against the built exe in scratch folders):
  clean folder + ISO beside exe from 3 different working directories; ISO in `game\`; ISO with spaces/renamed;
  explicit `--iso` unaffected; wrong file named .iso; remembered path moved; no ISO + K2_NO_MESSAGE_BOX -> exit 2,
  log written. First the ORIGINAL 1.0.1 exe must FAIL the ISO-beside-exe case (exit 2, no logs folder) and the new exe pass.
C. HD textures / downloads: establish the failing stage first (Windows: simulate missing curl.exe/tar.exe by overriding
  the tool lookup). Fix = in-process HTTPS download (WinHTTP, certificate verification on, SHA-256 pin kept) and an
  in-process zip extractor, so no System32 tool is needed (also for the AI upscaler, battle HUD and the updater if
  cheap). Failures never block gameplay. The on-screen error states the real stage and cause. Windows: verified by test
  with the tools hidden. Proton: NOT verifiable here (needs the reporter / a Deck).
D. Launcher scaling: first read the scale code (`launcher.cpp:656-690`); add a `ui_scale` setting (auto/percent) only if the
  layout is verifiably not double-scaled (screenshots at 1280x800, 1920x1080, small window, scale 100/150%).
E. No renderer or performance change. Deck preset untouched (a non-Deck handheld is not evidence).
F. Review: Codex loop on the final diff (touches startup, i/o and network code; mandatory). Builds fresh (exe time check),
  content-check passes, 1.0.2 candidate NOT released, nothing pushed.

## Cannot be verified without Proton (state plainly in the reply)
Picker appearance and behaviour under gamescope/Proton, WinHTTP TLS trust store inside the prefix, launcher font size
on the Ally's panel, the performance numbers.

## Amendments after review round 1 (2026-12-13; Codex + Fable)
- A7 reworded: a failure before the start is past the disc (bad arguments, no/invalid disc, cancelled picker) is written to
  `logs\start-error.txt` (never rotates the play logs) and shown in a message box in player mode; a start that gets past
  the disc writes `logs\kessen2.log` (console start) with the buffered early lines and removes a stale start-error.txt.
- A1 sharpened: an explicit `--iso` is validated (player mode and `--find-disc`); helper modes and test runs unchanged.
- C sharpened: pin mandatory for production downloads; per-entry and total caps, deadlines on update unpacking, new empty target
  folder only, junctions/links refused, duplicate names refused, allocation failure is an error not an exception.
- Evidence saved: work/issue1/results-discovery.txt (56 checks incl. helper modes equal to 1.0.1, console start log, GUI start),
  work/issue1/results-portable-fetch.txt (41 checks incl. TLS negative controls, https->http redirect, real 113 MB release zip equal
  to tar). Launcher shots: work/issue1/launcher-*.png (1920x1080, 1280x797, 1280x640, scrolled states).
- Still not verifiable here: the real picker dialog (user click-through), Wine/Proton behaviour, the updater end-to-end round trip
  against a local server (run separately, see results).

## Round 2 and 3 outcome (2026-12-13)
- Codex round 2 (8 findings) and Fable round 2 (methodology): all code findings fixed except the ones listed below; test scripts fixed
  (sentinel log, dirty scratch folder, pin and file:// text assertions, https->http with a local server that must see no request).
- Codex round 3 (4 findings): fixed 2 (start-error.txt for the missing-boot-ELF exit), 3 (UTF-8 in the settings error line) and 4
  (launcher draws a page only after laying it out); 1 accepted: WinHTTP's synchronous phases and redirects can exceed the 10 s update
  check by a few seconds (curl had 6 s overall); every step is bounded (<= 5 s) and redirects <= 3.
- Accepted leftovers: the launcher row shows the saved text size while `--ui-scale` overrides it; helper-mode bad arguments still write
  logs\start-error.txt; K2_TEST_PICK stays in the player exe (the pick is validated like any other).
- Updater round trip verified on Windows with a file:// fixture (work/issue1/results-updater.txt): dialog, pinned download, unzip,
  swap, kessen2.ini kept, relaunch offers the update again, .old cleanup. Not run: against GitHub, and under Proton.
- Saved results are stamped with the exe SHA-256: results-discovery.txt (58 PASS), results-portable-fetch.txt (41 PASS).
- Still open: the real file picker click-through (needs the user), Wine/Proton behaviour (reporter) (done 2026-12-13: the 1.0.1 repro is in work/issue1/results-repro-1.0.1.txt, the picker click-through passed on Windows)
  (repro-orig.ps1 can be rerun).
