# Third-party notices

## PS2Recomp
- Source: https://github.com/ran-j/PS2Recomp (fork: https://github.com/nacholuver1/PS2Recomp)
- License: GPL-3.0 (see external/PS2Recomp/LICENSE)
- Use: static recompiler and runtime, pinned as the submodule `external/PS2Recomp`.
- Our changes are kept as separate commits on the fork.

## Upstream pull requests carried in our fork
Since 2026-11-25 the fork branch `kessen2-next` is based on upstream main ccc1655f, which contains
PR #359 by Ethan Hurst (SPU2 and host audio, IPU, multithreaded GS, shared IOP arena) and
equivalents of #410, #328, #332, #331 and #336. On that branch we still carry **#412** and **#376**
(below), cherry-picked with `-x`, authors kept. The older branch `kessen2` carries all of the
following on upstream e5636981.
- **ran-j/PS2Recomp PR #410**, "Share one first-fit IOP memory pool between modules and
  AllocSysMemory", by Ethan Hurst (0xLeathery), GPL-3.0. Cherry-picked as 8 commits with the author
  kept (fork branch `kessen2`).
- **PR #412**, "Call the libmpeg NoData callback when GetPicture runs out of frames", by Ethan Hurst
  (5 commits).
- **PR #328** (flush EE timers and IOP service in 4096-cycle quanta), **#332** (cap VBlank pacing debt),
  **#331** and **#336** (GS stub arguments per the EE ABI; sceGsSetDefDBuff, sceGsSetDefDispEnv and
  sceGszbufaddr laid out like libgraph), by abilliontokens.
- **PR #376**, "sceMpegCreate: clear the end-of-stream word that sceMpegIsEnd reads", by Pablo
  (Lautreck).
- All of these are GPL-3.0 and were cherry-picked with `-x`, authors kept.

- **On `kessen2-next`, cherry-picked 2026-11-25 (still open upstream), authors kept:**
  - PR #312, "Fix VU1 EFU sub-opcode numbering", by Yan Moura (yanm1103);
  - PR #418, "VU1: JR and JALR read the current VI", by Noah Peterson;
  - PR #306, "VU1: skip commitReadyPipelines until the next entry is due", PR #305, "VU: don't
    hide a VI write in a taken branch's delay slot from the target", and PR #303, "Route all four
    VU memories through the special-address path", by Peter J De Sousa (VariableDeclared);
  - PR #437, "wrap VIF MPG uploads within micro memory", by Tzeentchnet.
  - PR #297, "Raise the DMA chain tag limit and warn when it is hit", by Peter J De Sousa: it no
    longer applies to main, so the same change was re-applied by hand (fork d3f001d).

Our own change on `kessen2-next` borrows an idea from an open pull request: checking for queued DMAC
completions before taking the lock, from ran-j/PS2Recomp **PR #343** by abilliontokens (its extra drains and
header change are not taken).

## PCSX2 VU engine (microVU) through kzvu
- **kzvu** (`external/kzvu`): PCSX2's VU1 execution as a static library, by drakolordx7, from
  https://github.com/drakolordx7/KillzoneRecomp (`ext/kzvu`, commit 23bcab57, 2026-11-16).
  Licence: GPL-3.0+ (its README; `external/kzvu/LICENSE-GPL-3.0`). Copied unmodified, without its
  `test` folder. See `external/kzvu/VENDORED.txt`.
- **PCSX2** (https://github.com/PCSX2/pcsx2, GPL-3.0+): kzvu compiles PCSX2's VU sources
  (microVU, the VU interpreter, the x86 emitter and part of `common`) and its bundled fmt and
  fast_float, unmodified, from commit 646df006 (2026-09-28). The source is fetched by
  `tools/fetch-pcsx2.sh` into `external/pcsx2` and is not committed here. The executable contains
  PCSX2 code, which is one more reason this project is GPL-3.0.
- The hook into the runtime (`app/vu1_microvu.cpp`, fork `PS2Memory::setExternalVu1Memory`) follows
  the integration sketch in kzvu's README; dvilelaf/battlestadium-don (`src/vubridge`) showed the
  same approach working in a second project.

## PCSX2 hardware GS renderer through kzgs (`--gs pcsx2`)
- **kzgs** (`external/kzgs`): PCSX2's GS (Direct3D 11/12, Vulkan and software renderers) as a static
  library, by drakolordx7, from https://github.com/drakolordx7/KillzoneRecomp (`ext/kzgs`, commit
  23bcab57, 2026-11-16). Licence: GPL-3.0+ (its README and SPDX lines; KillzoneRecomp's LICENSE
  "Scope" keeps `ext/kzgs` under the GPL; `external/kzgs/LICENSE-GPL-3.0`). Copied without its `test`
  folder; one change to its CMakeLists (its C sources in a target of their own, so it builds under
  the Visual Studio generator). See `external/kzgs/VENDORED.txt`.
- **SMAA** (inside kzgs: `third_party/smaa`, `shaders/SMAA.hlsl`), by Jorge Jimenez, Jose I. Echevarria,
  Belen Masia, Fernando Navarro and Diego Gutierrez: MIT (`SMAA-LICENSE.txt`).
- **PCSX2** (GPL-3.0+): kzgs compiles PCSX2's `pcsx2/GS`, part of `common`, `Pcsx2Config.cpp` and the
  bundled 3rdparty code it needs (fmt, fast_float, imgui, xbyak, lzma, cpuinfo, D3D12MemoryAllocator,
  Vulkan headers and VMA, WIL, WinPixEventRuntime, simpleini; each under its own licence in
  `external/pcsx2/3rdparty`), from the same commit 646df006 with our patches in `tools/patches/`
  (text quads sampled half a texel higher when upscaling), fetched by
  `tools/fetch-pcsx2.sh`. It links against PCSX2's Windows dependency bundle
  (https://github.com/PCSX2/pcsx2-windows-dependencies, release `latest-windows-dependencies`, pinned
  by SHA-256 in `tools/fetch-pcsx2-deps.sh`, not committed): zstd (BSD), libpng (libpng licence),
  zlib (zlib), libwebp (BSD), libjpeg-turbo (IJG/BSD), DXC (LLVM Apache-2.0 with exceptions / MIT),
  shaderc (Apache-2.0). The bundle carries no licence texts for these (its `licenses` folder has
  SDL3's only), so a release must collect each one from its project and ship it next to the DLLs.
- The runtime hook (fork: `runtime/ps2_host_gs.h`, the GIF arbiter, the VBlank event, the present
  loop) and `app/gs_pcsx2.cpp` are our own code. They follow KillzoneRecomp's patches 0002 and 0012
  (`patches/ps2recomp`) and `src/kz_gs.cpp` (drakolordx7, MIT): the arbiter forward, the
  SIGNAL/FINISH/LABEL filter for an exclusive host GS, the GSPrivRegSet layout with the NTSC SMODE1 and
  SYNCV fallbacks, and presenting only changed frames with a non-blocking vsync. Ideas, rewritten for
  our runtime base; dvilelaf/battlestadium-don and thiagordsfx/urban-reign-recomp showed the same
  route working.

## PCSX2 SPU2 through kzspu2 (`--spu2 pcsx2`, optional)
- **kzspu2** (`external/kzspu2`): PCSX2's SPU2 (sound processor) as a static library without an audio
  backend, by drakolordx7, from https://github.com/drakolordx7/KillzoneRecomp (`ext/kzspu2`, commit
  23bcab57, 2026-11-16). Licence: GPL-3.0+ (its README; KillzoneRecomp's LICENSE "Scope";
  `external/kzspu2/LICENSE-GPL-3.0`). Copied unmodified, without its `test` folder. See
  `external/kzspu2/VENDORED.txt`.
- **PCSX2** (GPL-3.0+): kzspu2 compiles PCSX2's `pcsx2/SPU2` sources (registers, mixer, ADSR, reverb,
  DMA) unmodified from the same commit 646df006.
- The runtime hook (fork: `ps2x/iop/iop_host_spu2.h`, IOP memory and emulator) and
  `app/spu2_pcsx2.cpp` are our own code, after KillzoneRecomp's patch 0006 and `src/kz_audio.cpp`
  (drakolordx7, MIT): the hook's shape (register accesses, DMA channels 4/7, advance and next-event
  calls, queued IRQ and DMA-end requests), rewritten for our runtime base.

## FFmpeg (movie decoding, sharper-movies step)
The runtime's LGPL FFmpeg build (System233/ffmpeg-msvc-prebuilt n7.1-241205, `lgpl-amd64-shared`) ships as DLLs, and
its `ffmpeg.exe` sits next to `kessen2.exe` for the opt-in sharper-movies step (`--make-ai-movies`), run as a separate
program. LGPL-2.1-or-later: the licence text is in `licenses/FFmpeg-LGPL-2.1.txt`. The build reports version `b08d796`
(FFmpeg n7.1); source at https://github.com/FFmpeg/FFmpeg/tree/b08d7969c550a804a59511c7b83f2dd8cc0499b8, build scripts at
https://github.com/System233/ffmpeg-msvc-prebuilt/tree/n7.1-241205.

The step itself follows our own Crimson Skies PC (`src/common/ai_movies.cpp`).

## LLVM: clang and lld-link (game code built on the player's PC)
The release's `compiler\` folder holds `clang.exe` and `lld-link.exe` (LLVM 23.1.6, the official Windows x64 release `llvmorg-23.1.6`, fetched and SHA-256 checked by `tools/fetch-llvm.py`; commit 5b10d2d74929eae78912771222c9855af97496f4)
and clang's resource headers (`compiler\lib\clang\23\include`). On first start they compile the game code that our
recompiler (`compiler\ps2_recomp.exe`, `ps2_analyzer.exe`: PS2Recomp, GPL-3.0) makes from the player's own disc.
License: Apache-2.0 WITH LLVM-exception, text in `compiler\LLVM-LICENSE.txt`; source at https://github.com/llvm/llvm-project.

## Real-ESRGAN (battle HUD frames, optional)
Not shipped: downloaded on the player's PC when asked (the launcher's Battle HUD row or `--get-ai-hud`), pinned by
SHA-256: `realesrgan-ncnn-vulkan` v0.2.5.0 from https://github.com/xinntao/Real-ESRGAN/releases (program MIT; ncnn
BSD-3-Clause; the `realesrgan-x4plus-anime` model BSD-3-Clause). The download step follows our own Crimson Skies PC.

## Licence texts in the release (`licenses\`)
One file per component, named after it, copied unchanged from the sources the build uses (`xxHash.txt` is the notice at
the head of `xxhash.h`):
- **In `kessen2.exe`:** raylib and its GLFW, Dear ImGui, rlImGui, and from PCSX2's `3rdparty`: cpuinfo, D3D12 Memory
  Allocator, fast_float, fmt, LZMA, simpleini, Vulkan headers and VMA, WIL, xxHash. Also the helper libraries bundled
  with raylib (`raylib-bundled-libraries.txt`) and rlImGui's Font Awesome icons.
- **In `compiler\ps2_recomp.exe` and `ps2_analyzer.exe`:** ELFIO, fmt, libdwarf (LGPL-2.1), nlohmann/json,
  rabbitizer, toml11.
- **DLLs:** FFmpeg (`FFmpeg-LGPL-2.1.txt`) and SDL2.
- **Built into the FFmpeg DLLs:** FriBidi (LGPL-2.1-or-later; the same licence text, `FFmpeg-LGPL-2.1.txt`), libass,
  libvpx.
- **Other DLLs from the FFmpeg package:** zlib 1.3.1 (`zlib1.dll`), Brotli, FreeType, HarfBuzz, libjxl (with Highway and
  skcms), libwebp, OpenEXR (with libdeflate), Imath.
- **DLLs from PCSX2's dependency bundle:** zlib 1.3.2 (`z.dll`), zstd, libpng, libjpeg-turbo, DXC, shaderc (with
  glslang, SPIRV-Tools, SPIRV-Headers).
- **In `kessen2.exe` from PCSX2's `3rdparty`, also:** xbyak.

The text for DXC is the LICENSE.TXT of the source project's main branch (the shipped `dxcompiler.dll` is Microsoft's
build 1.9.2609.5), and xbyak's is from its master branch; the others match the version or commit the build scripts name.

Portions of this software are copyright The FreeType Project (https://freetype.org). All rights reserved.
This software is based in part on the work of the Independent JPEG Group.

## Corresponding source of a release (GPL-3.0)
A release zip is built from these exact sources; every one is public:
- **This project:** https://github.com/nacholuver1/Kessen2-Recomp at the release's tag (`v<version>`); the tag's commit is
  named in the release notes.
- **PS2Recomp fork** (recompiler, analyzer, runtime headers, runtime): https://github.com/nacholuver1/PS2Recomp,
  branch `kessen2-next`, commit `a7e07ff1d93363810099256fd26ebcff0d7755a3` (the submodule pin of this project).
- **PCSX2 source used by kzgs, kzvu and kzspu2:** https://github.com/PCSX2/pcsx2 at commit
  `646df006a4688063e56c0826e7ea4b8bb0c112c4`, fetched and trimmed by `tools/fetch-pcsx2.sh`.
- **LLVM** (`compiler\clang.exe`, `lld-link.exe`): the official release `llvmorg-23.1.6`
  (https://github.com/llvm/llvm-project/releases/tag/llvmorg-23.1.6), source commit
  `5b10d2d74929eae78912771222c9855af97496f4`; fetched by `tools/fetch-llvm.py`.
- **FFmpeg** (`ffmpeg.exe` and DLLs): System233/ffmpeg-msvc-prebuilt n7.1 (see its section); FFmpeg commit `b08d7969c550a804a59511c7b83f2dd8cc0499b8`.

## Studied, not copied
- **PCSX2** (https://github.com/PCSX2/pcsx2, GPL-3.0+): used as the reference for correct behaviour.
  Game database notes on the Kessen II COP2 patch.
- **creativeprofit22/kessen2** (https://github.com/creativeprofit22/kessen2, GPL-3.0-or-later): an
  independent PS2Recomp project on the same game. Its public bring-up notes were read for leads; any
  idea we use is credited here with the matching commit.
- **Play!** (https://github.com/jpd002/Play-, BSD-2-Clause style): reference for IOP module HLE.
- **ps2sdk** (https://github.com/ps2dev/ps2sdk, AFL-2.0): reference for Sony library behaviour.
- **PCSX2's game database** (`bin/resources/GameIndex.yaml`, GPL-3.0+): its COP2 patch for SLUS-20275
  (`cfc2` moved in front of a `vsub`) is applied in `tools/py/make_recomp_config.py` (`PATCHES`).
- **vs-sr-dev/pc-dynastywarriors2** (MIT, own runtime): notes on a Koei battle's display list
  length (about 25,000 DMA tags) and on VU1; led us to the 4096-tag chain cap.
- **Scotho/socom-unzipped** HAZARDS notes: the VU1 cycle budget cutting programs off.
- **sp00nznet/reo** (`docs/mwo3-overlay-format.md`): an independent description of the MWo3 overlay header.
- **Other PS2Recomp game projects** whose public notes gave leads (no code taken): Scotho/socom-unzipped,
  dvilelaf/battlestadium-don, jjmhalew/RampageRE, YYOzcan/Tobiichi-Port, koaque/Metropolismania-PC,
  Destinity13/TimeSplitters-2-Native-Recomp.
- **PCSX2's widescreen patch** for SLUS-20275 (`patches.zip`, `SLUS-20275_53A803AF.pnach`, GPL-3.0+): the value
  (0.75 for the projection's X scale at 16:9) used by our widescreen override in `app/kessen2_overrides.cpp`.
- **Launcher layout** (`app/launcher.cpp`, our own code, drawn with raylib): the panel of "Label < value >" rows with a
  note line follows our Crimson Skies recomp's launcher (MIT), itself after darkuni's recomp menus
  (https://github.com/darkuni/outrun-arcade-recomp, MIT License, Copyright (c) 2026 darkuni).

## HD textures (app/hd_textures*.cpp)
- `app/gs_column_tables.h`: two tables copied from **PCSX2**'s `pcsx2/GS/GSTables.cpp` (GPL-3.0+).
- **xxHash** (BSD-2-Clause), from the PCSX2 source tree's `3rdparty/include/xxhash.h`, compiled in.
- **Real-ESRGAN ncnn Vulkan** (see above): the same download, with the `realesrgan-x4plus` model (BSD-3-Clause).


## Microsoft shader compiler (d3dcompiler_47.dll)
The release holds Microsoft's `d3dcompiler_47.dll` next to `kessen2.exe`, taken by `tools/package-release.py` from the
Windows SDK's redistributable folder (`Redist\D3D\x64`), which the SDK license lists as redistributable. It is there for
Proton/Wine (Steam Deck, Linux), where the exe folder's copy is used instead of Wine's own, which failed on a sibling
project's shaders. On Windows the same file is used instead of the system's.

## Downloading and unpacking (app/portable_fetch.cpp)
- The inflate routine follows **puff.c** by Mark Adler (zlib distribution, `contrib/puff`, zlib license; the algorithm is
  public knowledge): rewritten in our own code, with the same structure of canonical Huffman decoding. Downloads use
  Windows' own WinHTTP; nothing else is bundled.

## Save import (app/card_import.cpp)
Reads PS2 memory card images and PSU exports (GitHub issue 3). The file layouts were written from the descriptions in Ross Ridge's mymc (public domain, https://github.com/ps2dev/mymc) and PCSX2's PS2-MemoryCardFileSystem notes; no code was taken. The tests cross-check against cards and exports made by mymcplus. Requested by the issue's reporter; design reviewed by Codex (five rounds).

## Invocation stack reuse (fork `EeScheduler.cpp`)
Reported by GitHub user dorugeber (issue 4), who also supplied the diagnosis and the recycling patch the fix is based on.
