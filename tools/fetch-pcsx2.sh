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
# Our changes to PCSX2 (tools/patches/pcsx2-*.patch), applied in name order: apply each once, and fail
# if one neither applies nor is applied. A later patch may change the lines around an earlier one, so
# "is it applied?" is asked on a scratch copy of the patched files, unwinding the newest patch first.
# The missing ones are then tried on a second copy: the checkout changes only if all of them apply,
# and it is never reset.
# The patches may edit and add files; renames, copies and mode changes are not handled.
patch_pcsx2() {
    scratch=$(mktemp -d)
    trap 'rm -rf "$scratch"' EXIT
    trap 'exit 1' INT TERM
    # --whitespace=nowarn: the checkout's own apply.whitespace must not fail a patch the copy accepted.
    autocrlf=$(git -C "$DIR" config core.autocrlf || echo false)
    git init -q "$scratch/try"
    git -C "$scratch/try" config core.autocrlf "$autocrlf"
    for p in "$ROOT"/tools/patches/pcsx2-*.patch; do
        git -C "$scratch/try" apply --numstat "$p" > "$scratch/files" || { echo "unreadable patch: $p"; exit 1; }
        while read -r _ _ f; do
            # git apply refuses to write through a link, which the copies would not show.
            d=$f
            while [ "$d" != . ]; do
                [ ! -L "$DIR/$d" ] || { echo "external/pcsx2/$d is a symbolic link: external/pcsx2 was not changed"; exit 1; }
                d=$(dirname "$d")
                # Likewise a file where a patch needs a folder.
                [ ! -e "$DIR/$d" ] || [ -d "$DIR/$d" ] || { echo "external/pcsx2/$d is not a folder: external/pcsx2 was not changed"; exit 1; }
            done
            [ ! -d "$DIR/$f" ] || { echo "external/pcsx2/$f is a folder: external/pcsx2 was not changed"; exit 1; }
            [ -f "$DIR/$f" ] || continue
            mkdir -p "$scratch/try/$(dirname "$f")"
            cp "$DIR/$f" "$scratch/try/$f"
        done < "$scratch/files"
    done
    cp -R "$scratch/try" "$scratch/unwind"

    applied=" "
    # Newest first (the names, reversed). Patch names have no spaces.
    for n in $(cd "$ROOT/tools/patches" && printf '%s\n' pcsx2-*.patch | sed '1!G;h;$!d'); do
        if git -C "$scratch/unwind" apply --reverse --ignore-whitespace --whitespace=nowarn "$ROOT/tools/patches/$n" 2>/dev/null; then
            applied="$applied$n "
        fi
    done

    # What is left after unwinding should be the pinned file. If not, say so: it is either your own edit
    # or a leftover of a patch that has since changed or gone.
    (cd "$scratch/unwind" && find . -type f ! -path './.git/*') | while read -r f; do
        f=${f#./}
        git -C "$DIR" show "HEAD:$f" 2>/dev/null | tr -d '\r' > "$scratch/pinned"
        tr -d '\r' < "$scratch/unwind/$f" | cmp -s - "$scratch/pinned" ||
            echo "note: external/pcsx2/$f differs from the pinned file plus our patches"
    done

    missing=
    for p in "$ROOT"/tools/patches/pcsx2-*.patch; do
        n=${p##*/}
        case $applied in *" $n "*) continue ;; esac
        git -C "$scratch/try" apply --ignore-whitespace --whitespace=nowarn "$p" || {
            echo "patch does not apply: $p"
            echo "external/pcsx2 was not changed. If it holds edits or an older version of a patch, save"
            echo "what you want to keep (git -C external/pcsx2 diff > saved.diff), restore the file named"
            echo "above (git -C external/pcsx2 checkout -- <file>) and run this script again."
            exit 1
        }
        missing="$missing $n"
    done
    for n in $missing; do
        git -C "$DIR" apply --ignore-whitespace --whitespace=nowarn "$ROOT/tools/patches/$n" || {
            echo "could not write patch: $n (is a file read-only or open elsewhere?)"
            echo "Patches reported as applied above are in external/pcsx2; run this script again."
            exit 1
        }
        echo "applied $n"
    done
}

if [ -d "$DIR/.git" ] && [ "$(git -C "$DIR" rev-parse HEAD 2>/dev/null)" = "$COMMIT" ]; then
    # An existing checkout at the pin: only widen it (never delete a working tree). "add" keeps the
    # folders already selected, and a full checkout needs nothing.
    if [ "$(git -C "$DIR" config core.sparseCheckout)" = true ]; then
        # shellcheck disable=SC2086
        git -C "$DIR" sparse-checkout add $FOLDERS
    fi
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
