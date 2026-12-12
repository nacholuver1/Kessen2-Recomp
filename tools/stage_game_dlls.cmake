# Copies the game DLLs that DLL_DIR/BUILD.txt lists (output= lines) into DEST (<exe folder>/game/code, where the loader
# looks). Run by CMake on every
# build of a K2_GAME_DLL_DIR configuration (docs/first-start-build.md step 2):
#   cmake -DDLL_DIR=<folder> -DDEST=<exe folder>/game/code -P tools/stage_game_dlls.cmake
# A script rather than one long copy command: 115 paths can pass cmd's 8,191-character command-line limit.
cmake_minimum_required(VERSION 3.24) # script mode sets no policies otherwise; IN_LIST needs CMP0057
if(NOT DLL_DIR OR NOT DEST)
    message(FATAL_ERROR "usage: cmake -DDLL_DIR=<folder> -DDEST=<exe folder> -P stage_game_dlls.cmake")
endif()
if(DEST MATCHES "[][*?]") # the stale-DLL cleanup below globs DEST
    message(FATAL_ERROR "the exe folder ${DEST} has glob characters ([ ] * ?): use another build folder")
endif()
# The manifest is read once: every check below is against this one copy.
file(STRINGS "${DLL_DIR}/BUILD.txt" manifest)
set(lines "")
foreach(line IN LISTS manifest)
    if(line MATCHES "^output=")
        list(APPEND lines "${line}")
    endif()
endforeach()
if(NOT lines)
    message(FATAL_ERROR "${DLL_DIR}/BUILD.txt lists no outputs")
endif()
file(MAKE_DIRECTORY "${DEST}")
set(have_game OFF)
foreach(line IN LISTS lines)
    string(REGEX REPLACE "^output=" "" name "${line}")
    if(NOT EXISTS "${DLL_DIR}/${name}")
        message(FATAL_ERROR "${DLL_DIR}/${name} is listed in BUILD.txt but missing")
    endif()
    if(name STREQUAL "kessen2_game.dll")
        set(have_game ON)
    endif()
    file(COPY_FILE "${DLL_DIR}/${name}" "${DEST}/${name}" ONLY_IF_DIFFERENT)
    # The staged bytes must be the ones the manifest certifies (not a file a rebuild swapped in after the check).
    file(SHA256 "${DEST}/${name}" got)
    if(NOT "output_sha256=${name} ${got}" IN_LIST manifest)
        message(FATAL_ERROR "${DEST}/${name} does not match its BUILD.txt hash: rebuild or restage the game DLLs")
    endif()
endforeach()
if(NOT have_game)
    message(FATAL_ERROR "${DLL_DIR}/BUILD.txt lists no kessen2_game.dll")
endif()
# A game DLL staged by an older build that this manifest no longer lists (a removed set) is deleted.
set(listed "")
foreach(line IN LISTS lines)
    string(REGEX REPLACE "^output=" "" name "${line}")
    string(TOLOWER "${name}" lower) # Windows file names ignore case: KESSEN2_GAME.DLL is the same file
    list(APPEND listed "${lower}")
endforeach()
file(GLOB staged RELATIVE "${DEST}" "${DEST}/kessen2_game.dll" "${DEST}/kessen2_overlays.dll" "${DEST}/kessen2_audit.dll"
     "${DEST}/kessen2_ovl_*.dll")
foreach(name IN LISTS staged)
    string(TOLOWER "${name}" lower)
    if(NOT lower IN_LIST listed)
        file(REMOVE "${DEST}/${name}")
        if(EXISTS "${DEST}/${name}") # file(REMOVE) does not report a failed delete
            message(FATAL_ERROR "cannot remove the stale ${DEST}/${name}: delete it by hand")
        endif()
        message(STATUS "removed stale ${DEST}/${name}")
    endif()
endforeach()
