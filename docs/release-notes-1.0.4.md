**Kessen II PC 1.0.4.** Source and build instructions: https://github.com/nacholuver1/Kessen2-Recomp (tag `v1.0.4`; the zip was built from commit 301b48e and the PS2Recomp fork commit 1b1f84a).

Fixes a **crash to the desktop after many cutscenes** in one session (issue #4). **Verified on Windows only; Proton is still untested.**

- **The crash.** After about 15 movies the game closed; the log ended with `EE invocation stack space exhausted`. Each movie left two small blocks of memory reserved. They are now reused.
- **Thanks to [dorugeber](https://github.com/dorugeber)** for reporting it, working out the cause and suggesting the fix.
- Checked with new automated tests that fail on the old code and pass now, and in the game with a run of four movies (the reserved blocks stop piling up). Not checked in the game: a session of 15 or more movies.
- The download now includes the licence texts of the third-party software it ships (`licenses\`).

| Download | Who it is for |
|---|---|
| `Kessen2PC-1.0.4-Windows-x64.zip` | Windows 10/11 (64-bit) players with their own US disc |

### Known issues
- Everything in 1.0.3's list still applies. Proton/SteamOS: **untested** since 1.0.2's fixes.

### Downloads
- **Windows** (10/11, 64-bit, Direct3D 11): `Kessen2PC-1.0.4-Windows-x64.zip`

You need your own US Kessen II disc (SLUS-20275) as an `.iso`. This download contains no game data. Updating from an earlier version: the program (or RecompLauncher) offers this release itself; your settings, saves and game files stay.

Tested on: **AMD Ryzen 7 5700X (8 cores, 16 threads), NVIDIA GeForce RTX 4070 SUPER, 32 GB RAM, Windows 11**.

SHA256 of the zip: `c6903b37f5294cc5a0e538b4db14c63b6350ca45cff17620ce94e56ec85631a4`
VirusTotal: (2026-12-29) `kessen2.exe` dc3e130d7a207942c9ef6df5c64a96ba3df21373e3eaa8497619cdf9f45fdb0d: 0 of 70 (Microsoft: undetected). A first build drew Microsoft's machine-learning verdict `Trojan:Win32/Wacatac.B!ml` (1 of 70, a false positive); the same build without the Windows version-information block scans clean, so this exe ships without it (its file Properties show no version; the game's launcher and log still do).

Reviewed by Codex; written with the help of Claude (AI assistance).
