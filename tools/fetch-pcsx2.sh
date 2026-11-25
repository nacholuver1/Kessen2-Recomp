#!/bin/sh
# Fetch the PCSX2 source the VU1 engine (external/kzvu) is built from: a pinned commit, only the
# folders kzvu compiles. PCSX2 is GPL-3.0+; it is never committed here (external/pcsx2 is gitignored).
set -e
ROOT=$(cd "$(dirname "$0")/.." && pwd)
COMMIT=646df006a4688063e56c0826e7ea4b8bb0c112c4   # 2026-09-28; the commit kzvu was verified against
DIR="$ROOT/external/pcsx2"
if [ -d "$DIR/.git" ] && [ "$(git -C "$DIR" rev-parse HEAD 2>/dev/null)" = "$COMMIT" ] && [ -f "$DIR/pcsx2/x86/microVU.cpp" ]; then
    echo "external/pcsx2 is already at $COMMIT"
    exit 0
fi
rm -rf "$DIR"
git clone -q --filter=blob:none --no-checkout https://github.com/PCSX2/pcsx2.git "$DIR"
git -C "$DIR" sparse-checkout init --cone
git -C "$DIR" sparse-checkout set pcsx2 common 3rdparty/fmt 3rdparty/fast_float 3rdparty/include bin/resources
git -C "$DIR" checkout -q "$COMMIT"
[ "$(git -C "$DIR" rev-parse HEAD)" = "$COMMIT" ] || { echo "checkout of $COMMIT failed"; exit 1; }
[ -f "$DIR/pcsx2/x86/microVU.cpp" ] || { echo "microVU.cpp missing after checkout"; exit 1; }
echo "external/pcsx2 at $COMMIT"
