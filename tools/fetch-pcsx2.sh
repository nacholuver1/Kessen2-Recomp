#!/bin/sh
# Fetch the PCSX2 source that the VU1 engine (external/kzvu) and the GS renderer (external/kzgs)
# are built from: a pinned commit, only the folders they compile. PCSX2 is GPL-3.0+; it is never
# committed here (external/pcsx2 is gitignored).
set -e
ROOT=$(cd "$(dirname "$0")/.." && pwd)
COMMIT=646df006a4688063e56c0826e7ea4b8bb0c112c4   # 2026-09-28; the commit kzvu and kzgs were verified against
DIR="$ROOT/external/pcsx2"
# kzvu needs pcsx2, common, fmt, fast_float, include; kzgs also needs the other 3rdparty folders.
FOLDERS="pcsx2 common bin/resources 3rdparty/fmt 3rdparty/fast_float 3rdparty/include 3rdparty/xbyak 3rdparty/imgui
 3rdparty/lzma 3rdparty/cpuinfo 3rdparty/d3d12memalloc 3rdparty/vulkan 3rdparty/winwil 3rdparty/winpixeventruntime
 3rdparty/simpleini"
have() { [ -f "$DIR/pcsx2/x86/microVU.cpp" ] && [ -f "$DIR/pcsx2/GS/GS.cpp" ] && [ -f "$DIR/3rdparty/xbyak/xbyak/xbyak.h" ]; }
# Our changes to PCSX2 (tools/patches/pcsx2-*.patch): apply each once, and fail if one neither applies nor is applied.
patch_pcsx2() {
    for p in "$ROOT"/tools/patches/pcsx2-*.patch; do
        git -C "$DIR" apply --reverse --check --ignore-whitespace "$p" 2>/dev/null && continue
        git -C "$DIR" apply --ignore-whitespace "$p" || { echo "patch does not apply: $p"; exit 1; }
        echo "applied $(basename "$p")"
    done
}

if [ -d "$DIR/.git" ] && [ "$(git -C "$DIR" rev-parse HEAD 2>/dev/null)" = "$COMMIT" ]; then
    # An existing checkout at the pin: only widen the sparse set (never delete a working tree).
    # shellcheck disable=SC2086
    git -C "$DIR" sparse-checkout set $FOLDERS
    have || { echo "external/pcsx2 is at $COMMIT but files are missing"; exit 1; }
    patch_pcsx2
    echo "external/pcsx2 is at $COMMIT"
    exit 0
fi
[ ! -e "$DIR" ] || { echo "external/pcsx2 exists but is not at $COMMIT: move it away first"; exit 1; }
git clone -q --filter=blob:none --no-checkout https://github.com/PCSX2/pcsx2.git "$DIR"
git -C "$DIR" sparse-checkout init --cone
# shellcheck disable=SC2086
git -C "$DIR" sparse-checkout set $FOLDERS
git -C "$DIR" checkout -q "$COMMIT"
[ "$(git -C "$DIR" rev-parse HEAD)" = "$COMMIT" ] || { echo "checkout of $COMMIT failed"; exit 1; }
have || { echo "files missing after checkout"; exit 1; }
patch_pcsx2
echo "external/pcsx2 at $COMMIT"
