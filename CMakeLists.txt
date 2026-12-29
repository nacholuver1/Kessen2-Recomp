cmake_minimum_required(VERSION 3.24) # LINK_LIBRARY:WHOLE_ARCHIVE
# Clang-built game code (K2_CLANG_GAME_DIR or K2_GAME_DLL_DIR, below) exists only for Release (/MD, NDEBUG): such a build
# dir has no other configuration. Must be set before project().
# K2_PLAYER_BUILD: the release exe. It links no game code and needs no generated tree: the player's PC builds the game
# DLLs on first start (app/first_start_build.cpp, docs/first-start-build.md step 3).
if((K2_CLANG_GAME_DIR AND K2_GAME_DLL_DIR) OR (K2_PLAYER_BUILD AND (K2_CLANG_GAME_DIR OR K2_GAME_DLL_DIR)))
    message(FATAL_ERROR "Set one of K2_CLANG_GAME_DIR (static clang libs), K2_GAME_DLL_DIR (game DLLs) or K2_PLAYER_BUILD")
endif()
if(K2_CLANG_GAME_DIR OR K2_GAME_DLL_DIR OR K2_PLAYER_BUILD)
    if(CMAKE_BUILD_TYPE AND NOT CMAKE_BUILD_TYPE STREQUAL "Release")
        message(FATAL_ERROR "K2_CLANG_GAME_DIR, K2_GAME_DLL_DIR and K2_PLAYER_BUILD need CMAKE_BUILD_TYPE=Release")
    endif()
    set(CMAKE_CONFIGURATION_TYPES Release) # a normal variable: clearing the option restores the cached list
endif()
# CMAKE_BUILD_TYPE=Release (or RelWithDebInfo) switches the fork's EnableFastReleaseMode on for the runtime (/fp:fast
# /arch:AVX2, ps2xRuntime/cmake/ReleaseMode.cmake): its float results then differ from the tested builds in the last bits
# (2026-12-12: 14 words of guest RAM from VBlank 3001 of the replay). Every build of this project leaves it empty.
if(CMAKE_BUILD_TYPE)
    message(FATAL_ERROR "Leave CMAKE_BUILD_TYPE empty (configure with -U CMAKE_BUILD_TYPE): with it set, the runtime is "
                        "built with /fp:fast and computes differently from the tested builds")
endif()
project(Kessen2PC VERSION 1.0.5 LANGUAGES C CXX)
# /Brepro: reproducible link (no timestamp). The 1.0.1 release exe linked without it drew Microsoft's machine-learning
# verdict Trojan:Win32/Wacatac.B!ml on VirusTotal (1 of 68); linked with it (and, separately, with /OPT:NOICF) it scanned
# 0 of 69 (2026-12-12). Global linker flags, outside K2_SYMBOLS (that block is off in the player build).
# 1.0.3 (2026-12-13): with /Brepro alone the exe drew the same verdict again (1 of 69, no change that could matter: the
# save importer); with /OPT:NOICF added it scanned 0 of 69. Machine-learning verdicts flip on small differences; this is
# a link setting, not packing or obfuscation.
if(MSVC)
    set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} /Brepro /OPT:NOICF")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# The toolkit: only the runtime (and IOP) is needed to build the game.
set(PS2X_BUILD_RECOMP OFF CACHE BOOL "" FORCE)
set(PS2X_BUILD_ANALYZER OFF CACHE BOOL "" FORCE)
set(PS2X_BUILD_TEST OFF CACHE BOOL "" FORCE)
set(PS2X_BUILD_STUDIO OFF CACHE BOOL "" FORCE)
# The per-function enter/exit log writes two flushed lines per guest call (1.7 GB in 2 minutes);
# turn it on only to trace a specific call path: -DPS2X_ENABLE_FUNCTION_LOG_TRACKER=ON
set(PS2X_ENABLE_FUNCTION_LOG_TRACKER OFF CACHE BOOL "Log every guest function enter/exit (very slow)")
# The toolkit's "aggressive" logs print on hot paths (two lines per sceSifSetDma call, many per frame
# in battle), which cost frame rate and sound. FORCE: an old build folder has it cached ON.
set(PS2X_ENABLE_AGRESSIVE_LOGS OFF CACHE BOOL "Very verbose runtime logs (slow)" FORCE)
add_subdirectory(external/PS2Recomp)

# Generated code comes from tools/py/make_recomp_config.py + ps2_recomp; it is never committed.
set(K2_GENERATED_DIR "${CMAKE_SOURCE_DIR}/generated" CACHE PATH "ps2_recomp output folder")
option(K2_PLAYER_BUILD "Release exe: no game code linked or staged; built on the player's PC on first start" OFF)
file(GLOB K2_GENERATED_SOURCES CONFIGURE_DEPENDS "${K2_GENERATED_DIR}/*.cpp")
if(NOT K2_GENERATED_SOURCES AND NOT K2_PLAYER_BUILD)
    message(FATAL_ERROR "No generated sources in ${K2_GENERATED_DIR}: run the analysis pipeline first "
                        "(docs/research.md, 'Analysis pipeline').")
endif()

# Version from one place (project VERSION): the log line, the updater and the exe's VERSIONINFO.
# No VERSIONINFO resource since 1.0.4: with it the exe drew Microsoft's machine-learning verdict
# Trojan:Win32/Wacatac.B!ml on VirusTotal (1 of 70); the same build without it scanned 0 of 70 (2026-12-29).
# The version still reaches the log and the updater through K2_VERSION. app/kessen2.rc.in is kept for a later retry.
set(K2_RC "")
add_executable(kessen2 app/main.cpp app/kessen2_overrides.cpp app/screenshots.cpp app/probes.cpp app/input_script.cpp app/input_record.cpp app/selftest.cpp app/mouse_pad.cpp
    app/hle_audit.cpp app/vu0_ps2.cpp app/overlay_manager.cpp app/vu1_microvu.cpp app/gs_pcsx2.cpp app/spu2_pcsx2.cpp
    app/perf_split.cpp app/fig_interp.cpp app/fig_helper.cpp app/fig_present.cpp app/fig_replay.cpp app/fig_engine2.cpp app/flip_counter.cpp app/timeline_log.cpp
    app/ee_sampler.cpp app/settings.cpp app/player.cpp app/launcher.cpp app/win_platform.cpp app/frame_stats.cpp app/early_env.cpp
    app/game_code.cpp app/ai_hud.cpp app/hd_textures.cpp app/hd_textures_disc.cpp app/ai_movies.cpp app/ai_movies_play.cpp app/wide2d.cpp app/jp_voice.cpp app/updater.cpp app/sysinfo.cpp app/boot_elf.cpp app/disc_finder.cpp app/portable_fetch.cpp app/card_import.cpp app/first_start_build.cpp app/cpu_check.cpp ${K2_RC})
set_source_files_properties(app/updater.cpp app/main.cpp app/first_start_build.cpp PROPERTIES COMPILE_DEFINITIONS "K2_VERSION=\"${PROJECT_VERSION}\"")
# K2_CLANG_GAME_DIR: use game-code libraries prebuilt with clang (tools/build_game_clang.py; docs/first-start-build.md
# step 1) instead of compiling generated code with MSVC. Everything else is built as usual.
set(K2_CLANG_GAME_DIR "" CACHE PATH "Folder with clang-built k2_generated.lib, k2_ovl_NNN.lib, k2_audit.lib (empty: MSVC)")
# K2_GAME_DLL_DIR: load the game code from DLLs (tools/build_game_clang.py --mode dll; docs/first-start-build.md step 2):
# kessen2_game.dll, kessen2_overlays.dll and kessen2_audit.dll are copied to <exe folder>/game/code, where the player's
# own build puts them (app/game_code.cpp); the exe links no game code.
set(K2_GAME_DLL_DIR "" CACHE PATH "Folder with the game DLLs from tools/build_game_clang.py --mode dll (empty: linked in)")
# Both clang folders carry BUILD.txt: the mode and the registrars' hashes must match this generated tree.
function(k2_check_clang_stamp dir mode)
    if(NOT EXISTS "${dir}/BUILD.txt")
        message(FATAL_ERROR "${dir}/BUILD.txt missing: run tools/build_game_clang.py --mode ${mode} to the end")
    endif()
    file(STRINGS "${dir}/BUILD.txt" stamp)
    if(NOT "mode=${mode}" IN_LIST stamp)
        message(FATAL_ERROR "${dir} was not built with tools/build_game_clang.py --mode ${mode}")
    endif()
    # Every generated source and header (a function body can change while both registrars stay the same).
    find_program(K2_PYTHON NAMES python python3 REQUIRED)
    execute_process(COMMAND "${K2_PYTHON}" -I "${CMAKE_SOURCE_DIR}/tools/build_game_clang.py" --print-digest
                            --generated "${K2_GENERATED_DIR}"
                    OUTPUT_VARIABLE digest OUTPUT_STRIP_TRAILING_WHITESPACE RESULT_VARIABLE digest_result)
    if(NOT digest_result EQUAL 0 OR NOT "inputs=${digest}" IN_LIST stamp)
        message(FATAL_ERROR "${dir} was built from another generated tree than ${K2_GENERATED_DIR}: rebuild it")
    endif()
    file(SHA256 "${K2_GENERATED_DIR}/register_functions.cpp" reg_hash)
    file(SHA256 "${K2_GENERATED_DIR}/ovl/overlay_registry.cpp" ovlreg_hash)
    if(NOT "register_functions=${reg_hash}" IN_LIST stamp OR NOT "overlay_registry=${ovlreg_hash}" IN_LIST stamp)
        message(FATAL_ERROR "${dir} was built from another generated tree than ${K2_GENERATED_DIR}: rebuild it")
    endif()
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${dir}/BUILD.txt"
        "${K2_GENERATED_DIR}/register_functions.cpp" "${K2_GENERATED_DIR}/ovl/overlay_registry.cpp")
    # And again on every build (a custom target always runs): an edited generated file or guest header since the
    # configure must fail the build, not link or stage old game code.
    add_custom_target(k2_check_game_code
        COMMAND "${K2_PYTHON}" -I "${CMAKE_SOURCE_DIR}/tools/build_game_clang.py" --check-stamp "${dir}" --mode ${mode}
                --generated "${K2_GENERATED_DIR}"
        COMMENT "Checking ${dir} against the generated code" VERBATIM)
    add_dependencies(kessen2 k2_check_game_code)
    # A new build always rewrites BUILD.txt: relink then (Ninja and Makefile generators; Visual Studio ignores
    # LINK_DEPENDS and relinks on the libraries' own times, which tools/build_game_clang.py always renews).
    set_property(TARGET kessen2 APPEND PROPERTY LINK_DEPENDS "${dir}/BUILD.txt")
endfunction()
if(K2_PLAYER_BUILD)
    if(NOT MSVC OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
        message(FATAL_ERROR "K2_PLAYER_BUILD needs an MSVC x64 build")
    endif()
    target_compile_definitions(kessen2 PRIVATE K2_GAME_DLL=1 K2_PLAYER_BUILD=1)
elseif(K2_GAME_DLL_DIR)
    if(NOT MSVC OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
        message(FATAL_ERROR "K2_GAME_DLL_DIR needs an MSVC x64 build")
    endif()
    k2_check_clang_stamp("${K2_GAME_DLL_DIR}" dll)
    target_compile_definitions(kessen2 PRIVATE K2_GAME_DLL=1)
    # Exactly the DLLs BUILD.txt lists, staged on every build (a custom target always runs; unchanged files are not
    # copied), after the stamp check, so a deleted or replaced DLL next to the exe is put back.
    add_custom_target(k2_game_dlls
        COMMAND "${CMAKE_COMMAND}" "-DDLL_DIR=${K2_GAME_DLL_DIR}" "-DDEST=$<TARGET_FILE_DIR:kessen2>/game/code"
                -P "${CMAKE_SOURCE_DIR}/tools/stage_game_dlls.cmake"
        VERBATIM)
    add_dependencies(k2_game_dlls k2_check_game_code)
    add_dependencies(kessen2 k2_game_dlls)
elseif(K2_CLANG_GAME_DIR)
    # The libraries are built for MSVC Release (/MD, NDEBUG) with both runtime log options on, from one generated tree:
    # refuse anything else. Only the Release configuration of this build dir is valid.
    if(NOT MSVC OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8 OR NOT CMAKE_CXX_COMPILER_ARCHITECTURE_ID STREQUAL "x64")
        message(FATAL_ERROR "K2_CLANG_GAME_DIR needs an MSVC x64 build")
    endif()
    get_property(K2_MULTI_CONFIG GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
    if(NOT K2_MULTI_CONFIG AND NOT CMAKE_BUILD_TYPE STREQUAL "Release")
        message(FATAL_ERROR "K2_CLANG_GAME_DIR needs CMAKE_BUILD_TYPE=Release")
    endif()
    if(DEFINED CMAKE_MSVC_RUNTIME_LIBRARY AND NOT CMAKE_MSVC_RUNTIME_LIBRARY STREQUAL "MultiThreadedDLL")
        message(FATAL_ERROR "K2_CLANG_GAME_DIR libraries use the DLL CRT (/MD)")
    endif()
    if(NOT PS2X_ENABLE_RUNTIME_LOGS OR NOT PS2X_ENABLE_IOP_RPC_TRACE)
        message(FATAL_ERROR "K2_CLANG_GAME_DIR libraries are built with PS2X_ENABLE_RUNTIME_LOGS and PS2X_ENABLE_IOP_RPC_TRACE on")
    endif()
    k2_check_clang_stamp("${K2_CLANG_GAME_DIR}" static)
    add_library(k2_generated STATIC IMPORTED)
    set_target_properties(k2_generated PROPERTIES IMPORTED_LOCATION "${K2_CLANG_GAME_DIR}/k2_generated.lib")
    target_include_directories(k2_generated INTERFACE "${K2_GENERATED_DIR}")
    target_link_libraries(k2_generated INTERFACE ps2_runtime)
else()
# The selftest probe (a guest frame host exceptions cross) is built with the resident game code.
add_library(k2_generated STATIC ${K2_GENERATED_SOURCES} external/PS2Recomp/ps2xRuntime/guest/ps2_guest_probe.cpp)
set_source_files_properties(external/PS2Recomp/ps2xRuntime/guest/ps2_guest_probe.cpp PROPERTIES SKIP_PRECOMPILE_HEADERS ON)
target_include_directories(k2_generated PUBLIC "${K2_GENERATED_DIR}")
target_link_libraries(k2_generated PUBLIC ps2_runtime)
set_target_properties(k2_generated PROPERTIES UNITY_BUILD ON UNITY_BUILD_BATCH_SIZE 64)
# The game code sees only the slim guest header (ps2_guest_abi.h), never ps2_runtime.h.
target_precompile_headers(k2_generated PRIVATE
    "${CMAKE_SOURCE_DIR}/external/PS2Recomp/ps2xRuntime/include/ps2_guest_abi.h"
    "${K2_GENERATED_DIR}/ps2_recompiled_functions.h")
if(MSVC)
    target_compile_options(k2_generated PRIVATE /MP /bigobj /FS)
endif()
endif()

# The generated registration table must be linked even though nothing references it by name.
if(K2_GAME_DLL_DIR OR K2_PLAYER_BUILD)
    target_link_libraries(kessen2 PRIVATE ps2_runtime)
else()
    target_link_libraries(kessen2 PRIVATE ps2_runtime "$<LINK_LIBRARY:WHOLE_ARCHIVE,k2_generated>")
endif()

# Debug symbols for profiling (lldb or any sampling profiler): the runtime, the IOP and our own
# sources get /Zi and the exe a PDB. Generated code stays without symbols, so only the runtime and
# our sources recompile. Optimisation is unchanged.
option(K2_SYMBOLS "Build the runtime and the app with debug symbols (PDB)" OFF)
if(K2_SYMBOLS AND MSVC)
    foreach(K2_SYM_TARGET ps2_runtime ps2_iop kessen2)
        if(TARGET ${K2_SYM_TARGET})
            target_compile_options(${K2_SYM_TARGET} PRIVATE /Zi /FS)
        endif()
    endforeach()
    target_link_options(kessen2 PRIVATE /DEBUG /OPT:REF /OPT:ICF)
endif()

# VU1 through PCSX2's microVU: the kzvu library (external/kzvu, GPL-3.0+) compiles the VU sources of
# a pinned PCSX2 tree (external/pcsx2, fetched by tools/fetch-pcsx2.sh, never committed).
set(KZVU_PCSX2_DIR "${CMAKE_SOURCE_DIR}/external/pcsx2" CACHE PATH "PCSX2 source tree for kzvu")
if(NOT EXISTS "${KZVU_PCSX2_DIR}/pcsx2/x86/microVU.cpp")
    message(FATAL_ERROR "PCSX2 source not found in ${KZVU_PCSX2_DIR}: run `sh tools/fetch-pcsx2.sh`.")
endif()
set(KZVU_BUILD_TEST OFF CACHE BOOL "" FORCE)
add_subdirectory(external/kzvu)
target_link_libraries(kessen2 PRIVATE kzvu)
# Second VU1 engine for in-betweens (docs/second-engine-plan.md): its own copy of kzvu in a DLL. The exe does not
# depend on it.
add_library(k2_engine2 SHARED app/engine2.cpp app/fig_replay.cpp)
target_compile_definitions(k2_engine2 PRIVATE K2_ENGINE2_BUILD)
target_compile_features(k2_engine2 PRIVATE cxx_std_20)
target_link_libraries(k2_engine2 PRIVATE kzvu)
add_dependencies(kessen2 k2_engine2) # built beside the exe, loaded only with K2_FIG_ENGINE2=1

# PCSX2's hardware GS renderer (--gs pcsx2): the kzgs library (external/kzgs, GPL-3.0+) compiles
# PCSX2's GS from the same tree and needs PCSX2's Windows dependency bundle
# (tools/fetch-pcsx2-deps.sh, never committed). Its shaders and DLLs are staged next to the exe.
set(KZGS_PCSX2_DIR "${KZVU_PCSX2_DIR}" CACHE PATH "PCSX2 source tree for kzgs")
set(KZGS_DEPS_DIR "${CMAKE_SOURCE_DIR}/external/kzgs/deps/deps" CACHE PATH "PCSX2 Windows dependency bundle")
if(NOT EXISTS "${KZGS_DEPS_DIR}/include/zstd.h")
    message(FATAL_ERROR "PCSX2 dependency bundle not found in ${KZGS_DEPS_DIR}: run `sh tools/fetch-pcsx2-deps.sh`.")
endif()
set(KZGS_BUILD_TEST OFF CACHE BOOL "" FORCE)
set(KZGS_BUILD_TOOLS OFF CACHE BOOL "Build kzgs_replay, the GS trace debugger (records: K2_GS_TRACE)")
add_subdirectory(external/kzgs)
# raylib before kzgs: kzgs pulls in winmm.lib, whose PlaySound import would otherwise win over
# raylib's own PlaySound and clash with it at link time.
target_link_libraries(kessen2 PRIVATE raylib kzgs)
kzgs_stage_resources(kessen2)

# PCSX2's SPU2 (--spu2 pcsx2): the kzspu2 library (external/kzspu2, GPL-3.0+), from the same PCSX2
# tree. Same /arch as kzgs: they share PCSX2's inline vector code.
set(KZSPU2_PCSX2_DIR "${KZVU_PCSX2_DIR}" CACHE PATH "PCSX2 source tree for kzspu2")
set(KZ_ARCH_FLAG "/arch:AVX2")
set(KZSPU2_BUILD_TEST OFF CACHE BOOL "" FORCE)
add_subdirectory(external/kzspu2)
target_link_libraries(kessen2 PRIVATE kzspu2 ps2_iop)

# HD textures (app/hd_textures_disc.cpp) name textures as PCSX2 does, with its copy of xxHash.
set_source_files_properties(app/hd_textures_disc.cpp PROPERTIES INCLUDE_DIRECTORIES "${KZVU_PCSX2_DIR}/3rdparty/include")

# FFmpeg runtime DLLs (movie playback) next to the exe, the same way the toolkit stages its runner.
ps2x_stage_ffmpeg_runtime_dlls(kessen2)
# The AI movie step (app/ai_movies.cpp) runs the same LGPL FFmpeg package's ffmpeg.exe; the player decodes the
# upscaled copies with its libraries.
target_link_libraries(kessen2 PRIVATE ffmpeg)
if(WIN32 AND PS2X_FFMPEG_BIN_DIR)
    add_custom_command(TARGET kessen2 POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${PS2X_FFMPEG_BIN_DIR}/ffmpeg.exe" "$<TARGET_FILE_DIR:kessen2>"
        VERBATIM)
endif()

# Swappable code overlays: one recompiled set per overlay (tools/py/make_overlay_sets.py), each in
# generated/ovl/NNN with its own headers of the same names, so each set is its own library with its
# own include directory. overlay_registry.cpp lists the sets and pulls them in.
set(K2_OVERLAY_DIR "${K2_GENERATED_DIR}/ovl")
if(K2_GAME_DLL_DIR OR K2_PLAYER_BUILD)
    # The registry and the overlay sets come from kessen2_overlays.dll, the audit set from kessen2_audit.dll
    # (app/game_code.cpp): always in a player build (its first start builds it), in developer DLL builds when it is there.
    if(K2_PLAYER_BUILD OR EXISTS "${K2_GAME_DLL_DIR}/kessen2_audit.dll")
        target_compile_definitions(kessen2 PRIVATE K2_AUDIT_SET=1)
    endif()
else()
if(NOT EXISTS "${K2_OVERLAY_DIR}/overlay_registry.cpp")
    file(WRITE "${K2_OVERLAY_DIR}/overlay_registry.cpp"
        "// No overlay sets generated yet (tools/py/make_overlay_sets.py).\n#include \"overlay_registry.h\"\n"
        "extern \"C\" const K2OverlaySet k2OverlaySets[] = {{0u, nullptr, 0u, nullptr, nullptr}};\n")
endif()
add_library(k2_overlay_registry STATIC "${K2_OVERLAY_DIR}/overlay_registry.cpp")
target_include_directories(k2_overlay_registry PRIVATE "${CMAKE_SOURCE_DIR}/app")
target_link_libraries(k2_overlay_registry PUBLIC ps2_runtime)
target_link_libraries(kessen2 PRIVATE k2_overlay_registry)

# The audit set (tools/py/make_audit_set.py): the game's own copies of bound library functions,
# for --selftest and for app/vu0_ps2.cpp (blend, apply and rotation run the game's own code).
file(GLOB K2_AUDIT_SOURCES CONFIGURE_DEPENDS "${K2_GENERATED_DIR}/audit/*.cpp")
if(K2_AUDIT_SOURCES)
    if(K2_CLANG_GAME_DIR)
        add_library(k2_audit STATIC IMPORTED)
        set_target_properties(k2_audit PROPERTIES IMPORTED_LOCATION "${K2_CLANG_GAME_DIR}/k2_audit.lib")
        target_link_libraries(k2_audit INTERFACE ps2_runtime)
    else()
    add_library(k2_audit STATIC ${K2_AUDIT_SOURCES})
    target_include_directories(k2_audit PRIVATE "${K2_GENERATED_DIR}/audit")
    target_link_libraries(k2_audit PUBLIC ps2_runtime)
    if(MSVC)
        target_compile_options(k2_audit PRIVATE /bigobj /FS)
    endif()
    endif()
    target_link_libraries(kessen2 PRIVATE k2_audit)
    target_compile_definitions(kessen2 PRIVATE K2_AUDIT_SET=1)
endif()

file(GLOB K2_OVERLAY_SET_DIRS CONFIGURE_DEPENDS LIST_DIRECTORIES true "${K2_OVERLAY_DIR}/[0-9][0-9][0-9]")
foreach(K2_OVL_DIR IN LISTS K2_OVERLAY_SET_DIRS)
    get_filename_component(K2_OVL_TAG "${K2_OVL_DIR}" NAME)
    file(GLOB K2_OVL_SOURCES CONFIGURE_DEPENDS "${K2_OVL_DIR}/*.cpp")
    if(K2_OVL_SOURCES)
        if(K2_CLANG_GAME_DIR)
            add_library(k2_ovl_${K2_OVL_TAG} STATIC IMPORTED)
            set_target_properties(k2_ovl_${K2_OVL_TAG} PROPERTIES IMPORTED_LOCATION "${K2_CLANG_GAME_DIR}/k2_ovl_${K2_OVL_TAG}.lib")
            target_link_libraries(k2_ovl_${K2_OVL_TAG} INTERFACE ps2_runtime)
        else()
        add_library(k2_ovl_${K2_OVL_TAG} STATIC ${K2_OVL_SOURCES})
        target_include_directories(k2_ovl_${K2_OVL_TAG} PRIVATE "${K2_OVL_DIR}")
        target_link_libraries(k2_ovl_${K2_OVL_TAG} PUBLIC ps2_runtime)
        set_target_properties(k2_ovl_${K2_OVL_TAG} PROPERTIES UNITY_BUILD ON UNITY_BUILD_BATCH_SIZE 64 FOLDER "overlays")
        if(MSVC)
            target_compile_options(k2_ovl_${K2_OVL_TAG} PRIVATE /MP /bigobj /FS)
        endif()
        endif()
        target_link_libraries(k2_overlay_registry PUBLIC k2_ovl_${K2_OVL_TAG})
    endif()
endforeach()
endif() # static builds: registry, audit and overlay libraries
