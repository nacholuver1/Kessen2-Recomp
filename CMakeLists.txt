cmake_minimum_required(VERSION 3.21)
project(Kessen2PC VERSION 0.0.1 LANGUAGES C CXX)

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
add_subdirectory(external/PS2Recomp)

# Generated code comes from tools/py/make_recomp_config.py + ps2_recomp; it is never committed.
set(K2_GENERATED_DIR "${CMAKE_SOURCE_DIR}/generated" CACHE PATH "ps2_recomp output folder")
file(GLOB K2_GENERATED_SOURCES CONFIGURE_DEPENDS "${K2_GENERATED_DIR}/*.cpp")
if(NOT K2_GENERATED_SOURCES)
    message(FATAL_ERROR "No generated sources in ${K2_GENERATED_DIR}: run the analysis pipeline first "
                        "(docs/research.md, 'Analysis pipeline').")
endif()

add_executable(kessen2 app/main.cpp app/kessen2_overrides.cpp app/screenshots.cpp app/probes.cpp)
add_library(k2_generated STATIC ${K2_GENERATED_SOURCES})
target_include_directories(k2_generated PUBLIC "${K2_GENERATED_DIR}")
target_link_libraries(k2_generated PUBLIC ps2_runtime)
set_target_properties(k2_generated PROPERTIES UNITY_BUILD ON UNITY_BUILD_BATCH_SIZE 64)
target_precompile_headers(k2_generated PRIVATE
    "${CMAKE_SOURCE_DIR}/external/PS2Recomp/ps2xRuntime/include/ps2_runtime_macros.h"
    "${CMAKE_SOURCE_DIR}/external/PS2Recomp/ps2xRuntime/include/ps2_runtime.h"
    "${K2_GENERATED_DIR}/ps2_recompiled_functions.h")
if(MSVC)
    target_compile_options(k2_generated PRIVATE /MP /bigobj /FS)
endif()

# The generated registration table must be linked even though nothing references it by name.
target_link_libraries(kessen2 PRIVATE ps2_runtime "$<LINK_LIBRARY:WHOLE_ARCHIVE,k2_generated>")

# FFmpeg runtime DLLs (movie playback) next to the exe, the same way the toolkit stages its runner.
ps2x_stage_ffmpeg_runtime_dlls(kessen2)
