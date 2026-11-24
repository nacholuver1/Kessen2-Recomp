#!/bin/sh
# Content check: blocks game data and generated (recompiled) code.
#   sh tools/content-check.sh --staged      check the files staged for commit (pre-commit hook)
#   sh tools/content-check.sh --tracked     check every file git tracks (CI)
#   sh tools/content-check.sh <dir|file>... check a folder, e.g. an unpacked release
# Exit 0 = clean, 1 = blocked content found, 2 = usage error.
#
# Generated sources must carry the marker below (the recompile fixup step adds it).
# The marker is assembled at runtime so that this script does not match itself.
MARKER="KESSEN2-""GENERATED-CODE"
MAX_BYTES=5242880   # 5 MB: anything bigger in a commit is suspicious

fail=0
report() { echo "content-check: BLOCKED $1: $2" >&2; fail=1; }

# check_file <display name> <path to the bytes>
check_file() {
    name=$1; f=$2
    case "$name" in
        game/*|generated/*|work/*) report "$name" "path is inside a game/generated/work folder"; return ;;
    esac
    lower=$(printf '%s' "$name" | tr 'A-Z' 'a-z')
    case "$lower" in
        *.iso|*.bin|*.cue|*.img|*.mdf|*.chd|*.elf|*.irx|*.erx|*.bns|*.cns|*.pss|*.mcd|*.ps2|*.vag|*.adx|*.tm2)
            report "$name" "game-data file type"; return ;;
        *slus_*|*sles_*|*slpm_*|*scus_*|*scps_*)
            report "$name" "file named like a PS2 boot executable"; return ;;
    esac
    [ -f "$f" ] || return
    size=$(wc -c < "$f" | tr -d ' ')
    [ "$size" -gt "$MAX_BYTES" ] && { report "$name" "larger than 5 MB ($size bytes)"; return; }
    magic=$(head -c 4 "$f" | od -An -c | tr -d ' \n')
    [ "$magic" = "177ELF" ] && { report "$name" "ELF executable"; return; }
    if [ "$size" -gt 32774 ] && [ "$(dd if="$f" bs=1 skip=32769 count=5 2>/dev/null)" = "CD001" ]; then
        report "$name" "ISO 9660 disc image"; return
    fi
    if grep -q -a "$MARKER" "$f" 2>/dev/null; then
        report "$name" "contains the generated-code marker"; return
    fi
}

tmp=$(mktemp -d 2>/dev/null || mktemp -d -t cc)
trap 'rm -rf "$tmp"' EXIT

case "$1" in
    --staged|--tracked)
        if [ "$1" = "--staged" ]; then
            list=$(git diff --cached --name-only --diff-filter=ACMR)
        else
            list=$(git ls-files)
        fi
        printf '%s\n' "$list" | while IFS= read -r p; do
            [ -n "$p" ] || continue
            [ "$p" = "tools/content-check.sh" ] && continue
            if [ "$1" = "--staged" ]; then
                git show ":$p" > "$tmp/blob" 2>/dev/null || continue
                check_file "$p" "$tmp/blob"
            else
                check_file "$p" "$p"
            fi
            [ "$fail" = 1 ] && echo x > "$tmp/failed"
        done
        [ -f "$tmp/failed" ] && fail=1
        ;;
    ""|-h|--help)
        sed -n '2,8p' "$0"; exit 2 ;;
    *)
        for root in "$@"; do
            find "$root" -type f > "$tmp/files"
            while IFS= read -r p; do
                rel=${p#"$root"/}
                check_file "$rel" "$p"
            done < "$tmp/files"
        done
        ;;
esac

if [ "$fail" = 1 ]; then
    echo "content-check: refusing. Game data and generated code must never be committed or released." >&2
    exit 1
fi
echo "content-check: clean"
