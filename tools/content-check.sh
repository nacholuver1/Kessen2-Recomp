#!/bin/sh
# Content check: blocks game data and generated (recompiled) code.
#   sh tools/content-check.sh --staged      check the files staged for commit (pre-commit hook)
#   sh tools/content-check.sh --tracked     check every file git tracks (CI)
#   sh tools/content-check.sh <dir|file>... check a folder, e.g. an unpacked release
# Exit 0 = clean, 1 = blocked content found, 2 = usage error.
#
# It fails closed: a file it cannot read, or a path it cannot represent safely, is blocked.
# Generated sources are recognised by the marker below (once the fixup step adds it) and by
# PS2Recomp's own output shape: per-instruction address/opcode comments and its function table.
# Patterns are assembled at runtime so that this script does not match itself.
MARKER="KESSEN2-""GENERATED-CODE"
GEN_INSN='^[[:space:]]*// 0x[0-9a-f]{5,8}'': 0x[0-9a-f]{8} '   # one comment per guest instruction
GEN_TABLE='g_ps2Recompiled''FunctionTable\['                 # the generated registration table
MAX_BYTES=5242880   # 5 MB: anything bigger in a commit is suspicious

fail=0
report() { echo "content-check: BLOCKED $1: $2" >&2; fail=1; }

# check_file <display name> <path to the bytes>
check_file() {
    name=$1; f=$2
    case "/$name" in
        */game/*|*/generated/*|*/work/*) report "$name" "path is inside a game/generated/work folder"; return ;;
        */movies/ai/*|*/movies/work/*) report "$name" "AI-upscaled movie made from the game (movies/ai, movies/work)"; return ;;
    esac
    lower=$(printf '%s' "$name" | tr 'A-Z' 'a-z')
    case "$lower" in
        *.iso|*.bin|*.cue|*.img|*.mdf|*.chd|*.cso|*.nrg|*.elf|*.irx|*.erx|*.bns|*.cns|*.ans|*.pss|*.m2v|*.mp4|*.mcd|*.mc2|*.ps2|*.vag|*.adx|*.tm2|*.kzm|*.kzs)
            report "$name" "game-data file type"; return ;;
        */kessen2_game*.dll|*/kessen2_ovl*.dll|*/kessen2_overlays.dll|*/kessen2_audit.dll|kessen2_game*.dll|kessen2_ovl*.dll|kessen2_overlays.dll|kessen2_audit.dll)
            report "$name" "generated game-code DLL"; return ;;
        *slus_*|*sles_*|*slpm_*|*scus_*|*scps_*|*linkdata*)
            report "$name" "file named like game data"; return ;;
    esac
    [ -f "$f" ] || { report "$name" "could not be read"; return; }
    case "/$name" in
        */analysis/rows/*|*/compiler/rows/*)
            # Function-row files (addresses only, user-approved 2026-12-11): every line must be exactly the row
            # schema, or the manifest. Anything else here is refused.
            case "$name" in
                *.json) [ "$(basename "$name")" = manifest.json ] || { report "$name" "unexpected file in analysis/rows"; return; } ;;
                *.csv)
                    if [ "$(head -n 1 "$f" | tr -d '')" != "Name,Start,End,Size" ] ||                        tr -d '' < "$f" | tail -n +2 | grep -q -v -E '^[A-Za-z0-9_.@]+,0x[0-9A-Fa-f]{8},0x[0-9A-Fa-f]{8},[0-9]+$'; then
                        report "$name" "function-row file does not match the Name,Start,End,Size schema"; return
                    fi ;;
                *) report "$name" "unexpected file in analysis/rows"; return ;;
            esac ;;
    esac
    size=$(wc -c < "$f" | tr -d ' ')
    if [ "$size" -gt "$MAX_BYTES" ]; then
        # An unpacked release (K2_RELEASE_BIG set by tools/package-release.py) may hold our exe and the named
        # runtime DLLs above 5 MB; nothing else. The exe is compiled code, not generated source. (User-approved 2026-12-11.)
        big_ok=0
        # Only when a folder is checked (never --staged or --tracked), only a top-level file of that folder listed in
        # K2_RELEASE_BIG, and only a Windows program (MZ header): a data file named like a DLL stays blocked.
        if [ "$K2_MODE" = folder ] && [ "$(head -c 2 "$f")" = "MZ" ]; then
            for ok in $K2_RELEASE_BIG; do [ "${name#*/}" = "$ok" ] && big_ok=1; done
        fi
        [ "$big_ok" = 1 ] || { report "$name" "larger than 5 MB ($size bytes)"; return; }
    fi
    magic=$(head -c 4 "$f" | od -An -c | tr -d ' \n')
    [ "$magic" = "177ELF" ] && { report "$name" "ELF executable"; return; }
    if [ "$size" -gt 32774 ] && [ "$(dd if="$f" bs=1 skip=32769 count=5 2>/dev/null)" = "CD001" ]; then
        report "$name" "ISO 9660 disc image"; return
    fi
    # Our recompiler holds the templates it writes generated code from, so it matches the shapes below. An unpacked
    # release may ship it (compiler/ps2_recomp.exe, step 3 of docs/first-start-build.md) only as that exact file: a
    # folder check, a Windows program, and the SHA-256 tools/package-release.py passed in K2_RELEASE_RECOMPILER.
    if [ "$K2_MODE" = folder ] && [ -n "$K2_RELEASE_RECOMPILER" ] && [ "${name#*/}" = compiler/ps2_recomp.exe ] &&
       [ "$(head -c 2 "$f")" = "MZ" ] && [ "$(sha256sum < "$f" | cut -d' ' -f1)" = "$K2_RELEASE_RECOMPILER" ]; then
        return
    fi
    if grep -q -a "$MARKER" "$f" 2>/dev/null; then
        report "$name" "contains the generated-code marker"; return
    fi
    if grep -q -a -E "$GEN_INSN" "$f" 2>/dev/null || grep -q -a -E "$GEN_TABLE" "$f" 2>/dev/null; then
        report "$name" "looks like PS2Recomp generated code"; return
    fi
}

tmp=$(mktemp -d 2>/dev/null || mktemp -d -t cc)
trap 'rm -rf "$tmp"' EXIT

case "$1" in
    --staged|--tracked)
        # core.quotePath=false keeps non-ASCII names readable; names git still has to quote
        # (newline, tab, quote, backslash) start with a double quote and are blocked outright.
        if [ "$1" = "--staged" ]; then
            git -c core.quotePath=false diff --cached --name-only --diff-filter=ACMRT > "$tmp/list"
        else
            git -c core.quotePath=false ls-files > "$tmp/list"
        fi
        git -c core.quotePath=false ls-files -s | awk '$1 == "160000" { sub(/^[^\t]*\t/, ""); print }' > "$tmp/gitlinks"
        while IFS= read -r p; do
            [ -n "$p" ] || continue
            case "$p" in
                \"*) report "$p" "file name with a newline, tab, quote or backslash"; continue ;;
            esac
            [ "$p" = "tools/content-check.sh" ] && continue
            grep -qxF -- "$p" "$tmp/gitlinks" && continue      # submodule pointer, not a file
            if [ "$1" = "--staged" ]; then
                if git show ":$p" > "$tmp/blob" 2>/dev/null; then
                    check_file "$p" "$tmp/blob"
                else
                    report "$p" "staged content could not be read"
                fi
            else
                check_file "$p" "$p"
            fi
        done < "$tmp/list"
        ;;
    ""|-h|--help)
        sed -n '2,8p' "$0"; exit 2 ;;
    *)
        K2_MODE=folder
        for root in "$@"; do
            [ -e "$root" ] || { report "$root" "does not exist"; continue; }
            nl=$(find "$root" -name '*
*' | head -1)
            [ -n "$nl" ] && report "$root" "contains a file name with a newline"
            root=${root%/}
            base=$(basename "$root")        # keep the root's own name, so a game/ or generated/
            find "$root" -type f > "$tmp/files"   # root is caught, but not its parent folders
            while IFS= read -r p; do
                check_file "$base/${p#"$root"/}" "$p"
            done < "$tmp/files"
        done
        ;;
esac

if [ "$fail" = 1 ]; then
    echo "content-check: refusing. Game data and generated code must never be committed or released." >&2
    exit 1
fi
echo "content-check: clean"
