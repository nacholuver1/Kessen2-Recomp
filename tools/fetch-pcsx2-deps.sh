#!/bin/sh
# Fetch PCSX2's official Windows dependency bundle for the GS renderer (external/kzgs): headers,
# import libraries and DLLs (zstd, libpng, libwebp, libjpeg-turbo, DXC, shaderc). About 170 MB.
# It is never committed (external/kzgs/deps is gitignored). The bundle keeps its own licences
# (external/kzgs/deps/deps/licenses).
#
# The release tag is a moving one ("latest-windows-dependencies"), so the file is pinned by its
# SHA-256 and refused when it differs. To move the pin: read the new digest from
#   gh api repos/PCSX2/pcsx2-windows-dependencies/releases/tags/latest-windows-dependencies
# and change SHA256 below.
set -e
ROOT=$(cd "$(dirname "$0")/.." && pwd)
URL=https://github.com/PCSX2/pcsx2-windows-dependencies/releases/download/latest-windows-dependencies/pcsx2-windows-dependencies.7z
SHA256=c74f3608e7aba8f10aea7b71e829667de2d282ab1d98ca4e8ba04749697a4da6   # published 2026-11-21, 173,760,352 bytes
SEVENZIP=${K2_7Z:-"/c/Program Files/7-Zip/7z.exe"}
DIR="$ROOT/external/kzgs/deps"
ARCHIVE="$DIR/pcsx2-windows-dependencies.7z"
STAMP="$DIR/.extracted-$SHA256"

if [ -f "$STAMP" ] && [ -f "$DIR/deps/include/zstd.h" ]; then
    echo "external/kzgs/deps is already extracted from $SHA256"
    exit 0
fi
mkdir -p "$DIR"
if [ ! -f "$ARCHIVE" ] || [ "$(sha256sum "$ARCHIVE" | cut -d' ' -f1)" != "$SHA256" ]; then
    rm -f "$ARCHIVE"
    curl -L --fail -o "$ARCHIVE.part" "$URL"
    got=$(sha256sum "$ARCHIVE.part" | cut -d' ' -f1)
    [ "$got" = "$SHA256" ] || { rm -f "$ARCHIVE.part"; echo "SHA-256 mismatch: got $got, want $SHA256"; exit 1; }
    mv "$ARCHIVE.part" "$ARCHIVE"
fi
rm -rf "$DIR/deps"
"$SEVENZIP" x -y -bso0 -bsp0 "-o$(cygpath -w "$DIR")" "$(cygpath -w "$ARCHIVE")"
[ -f "$DIR/deps/include/zstd.h" ] || { echo "zstd.h missing after extraction: bundle layout changed?"; exit 1; }
rm -f "$DIR"/.extracted-*
touch "$STAMP"
echo "external/kzgs/deps extracted ($SHA256)"
