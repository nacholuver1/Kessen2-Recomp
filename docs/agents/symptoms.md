# Symptoms

Look up a symptom here first, then in `D:\Tools\ai-home\recomp-references\kb\symptoms.md`.
- Add a row for every bug that is solved.
- Mark fixed rows **[fixed]**, with the commit.
- Rows marked *(lead)* are known pitfalls from other PS2Recomp projects; we haven't hit them yet.

| Symptom (player words) | Usual cause, file, function | First cheap check |
|---|---|---|
| Black screen at boot, one core busy | A status poll: an unnamed libcdvd function such as `sceCdDiskReady` retrying a SIF RPC bind, or a spin on INTC/GS_CSR. *(lead)* | Sample the hot guest PC and check whether it is library code that wasn't routed to HLE. The SCE database does not match 0x114C80 (CDVDFSV bind loop) in our ELF, so bind it by hand. |
| Recompiler reports hundreds of "unhandled instructions" whose raw words are ASCII | Ghidra switch-case labels (`caseD_*`) inside a data table; fixed by the skip list in `tools/py/make_recomp_config.py` **[fixed]** | Decode the raw words as text, then dump the bytes at that address. |
| Odd behaviour in movies, CD or memory card after a fresh analysis | The analyzer's `[patches]` NOP "self-modifying code" stores that are really stores to data; `make_recomp_config.py` removes them **[fixed]** | Check that `instructions = []` in the generated config. |
| Crash or "missing target" jump into 0x5A4800+ or 0x7F1800/0x860000 | Code overlay from LINKDATA.BNS that was never recompiled *(lead)* | Log overlay loads. Is the target address inside an overlay segment? |
| Wrong behaviour after a scene or battle change, though nothing crashes | The dispatch table still holds the previous overlay's functions at a shared address (0x7F1800/0x860000) *(lead, see docs/research.md "Overlays")* | Log which overlay index or hash is active compared with the one the game just read. |
| Game loop runs very slowly, no errors | The VSync callback gets the wrong `a0` (libgraph passes the INTC cause, 2), or guest vblank is tied to EE cycle counts *(lead)* | Count VSync handler calls per second. |
| Exits within seconds and no window opens | FFmpeg DLLs missing next to kessen2.exe; `ps2x_stage_ffmpeg_runtime_dlls(kessen2)` in CMakeLists.txt **[fixed]** | Run it from Git Bash, which prints the missing DLL. |
| Log floods with `failed to open IRX 'cdrom0:\MODULES\MODHSYN.IRX;1'`, stuck at boot | The IOP loads IRX files from the disc root folder (`game/disc`), not from the ISO; MODHSYN has no HLE replacement **[fixed: extract MODULES/]** | `ls game/disc/MODULES` |
| Black window, guest PC sits at 0x114D20 | Unnamed libcdvd `sceCdDiskReady` at 0x114C80 spinning on the CDVDFSV RPC bind; hand binding in EXTRA_STUBS **[fixed]** | grep `[run:tick]` for pc=0x114d20 |
| Jump to address 0 or into the middle of a function inside an overlay | Overlay extracted without its 0x80-byte MWo3 header: every function is off by 0x80 **[fixed]** | Count how many call targets land on `addiu sp,sp,-N` prologues. |
| One build unit compiles for 30+ minutes | A Ghidra function range swallowing hundreds of functions (folded far tail) produces a 12 MB .cpp; `fix_ghidra_csv.py` **[fixed]** | `ls -S generated \| head` |
| Main loop stuck at 0x14D754, no frames | sceGsSyncVCallback handler called with a0 = tick count instead of cause 2 (fork 895c078) **[fixed]** | Count `[gs:swapdbuff]` lines. |
| Frames advance but extremely slowly (about one every 4 s) | Vsync spin-wait at 0x14D754 costed in EE cycles; guest time follows cycles *(open)* | Count swapdbuff lines against wall time. |
| Everything runs but far too slowly; a multi-GB `ps2_log.txt` appears | The toolkit per-function enter/exit log (two flushed lines per guest call); `PS2X_ENABLE_FUNCTION_LOG_TRACKER=OFF` in CMakeLists.txt **[fixed]** | `ls -la ps2_log.txt` after a run. |
| Game logic runs at half speed or less with one core busy; VBlank/s under 60 in the stats line | A guest spin-wait accounts too few EE cycles for the VBlank cycle deadline; idle skip for the frame-busy getter 0x14D960 in `app/kessen2_overrides.cpp` **[fixed for the main loop]** | Compare the stats line with and without `--no-idle-skip`. |
| Black screen at 30 fps, sound RPC fn 0x1E returns -9 | (a) IOP AllocSysMemory pool too small (upstream PR #410, cherry-picked); (b) `sceCdReadIOPm` wrote the bank into EE RAM (fork d012497) **[fixed]** | `--probe 0x1B7F20,0x10D808` and read the ret lines. |
| VBlank/s far below 60 while threads spin in yield/rotate calls | Accounted EE cycles lag real time (only checkpoints count); host-time catch-up in the fork (6ce7ba5) **[fixed]** | Stats line: `caught_up=` share; compare with `--no-host-catchup`. |
| Movie stops after 2 pictures, `[MPEG] stream callback dropped` in the log | Runtime-internal guest allocations came from the game heap, which the game had taken whole; runtime-private arena (fork 172e2a9) **[fixed]** | grep the log for `callback dropped` or `arena exhausted`. |
| Movie video stalls although callbacks run; game registered stream type 3 | libmpeg stream types are M2V 0, IPU 1, PCM 2, ADPCM 3; the HLE had PCM 1, ADPCM 2 (fork bc54cea) **[fixed]** | `--probe 0x107CF0` (sceMpegAddStrCallback) and read a1. |
| Picture only in the lower half of the screen, or shown twice | `sceGsSetDefDBuffDc` buffer layout in FIELD mode (upstream #336 + fork 353963a) **[fixed]** | Screenshot, then `[gs:swapdbuff]` dispFbp values in the log. |
| A movie never ends; the picture freezes dark on its last frames | The game waits for its own input ring to empty: NoData callback rarely called and toIPU DMA never completing (upstream #412 + fork 09cbe59) **[fixed]** | `--probe 0x1B5940` (ring fill) and `0x108978` (sceMpegIsEnd). |
| Screenshots from `--shots-dir` are black but the window shows a picture | Capture before raylib flushed its draw batch **[fixed]** | Compare with what the user sees. |
| Black screen right after starting a new game (after the third movie) | Call into an overlay that is not recompiled: `missing-target ... target=0x868a70` is `sopen.bin` in the 0x860000 slot *(open: overlay swapping)* | grep the log for `missing-target`; find the overlay whose bytes at that address are a function prologue. |
| No sound anywhere, no errors | The toolkit has no SPU2 emulation; the real IOP sound modules write voices to registers nothing mixes *(open)* | `grep -ril spu2 external/PS2Recomp/ps2xIOP/src` shows only the memory map. |
| Hangs after a few disc reads, no sound | KOEISND.IRX RPC failing: an IOP sysmem allocation, or `sceCdReadIOPm` writing to EE RAM *(lead)* | Trace the IOP RPC return values. |
| Movie freezes or doubles vertically | libmpeg HLE: stream type values, Nodata callback, `sceMpegCreate` reset, toIPU DMA, `sceGsSetDefDBuffDc` layout *(lead)* | Compare with PCSX2 at the same frame. |
| Black screen in certain scenes while audio and the game run on | A GS feature the hardware renderer gets wrong (in PCSX2 the scene needs software mode) *(lead, PCSX2 wiki)* | Compare the same scene in PCSX2 hardware and software modes, then capture the frame. |
| Battles slow with many soldiers on screen | CPU-bound: EE/VU0 work per unit (up to 500 soldiers) *(lead, PCSX2 wiki)* | Profile a busy battle and see whether the game or the runtime dominates. |
| Wrong unit positions or AI decisions, glitches on magic attacks | COP2 (VU0 macro) MAC-flag timing (PCSX2 patches this) *(lead)* | Check the flag-read site that PCSX2's game database patches. |
