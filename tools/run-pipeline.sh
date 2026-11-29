#!/bin/sh
# Full analysis + recompile + build pipeline, from the player's disc image to kessen2.exe.
#   sh tools/run-pipeline.sh [--from STEP]
# Steps: extract, elf, ghidra, analyzer, overlays, config, recomp, build. Every output is under game/,
# work/, generated/ or out/ (all gitignored).
# Needs, once per clone (docs/research.md, "Build and first boot"):
#   cmake -S external/PS2Recomp -B out/ps2recomp && cmake --build out/ps2recomp --config Release
#   cmake -S . -B out/kessen2        (after the first recomp step: it needs generated/ to exist)
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd)
cd "$ROOT"
ISO="game/Kessen II (USA).iso"
steps="extract elf ghidra analyzer overlays config recomp build"
case "$#:${1:-}" in
    0:) FROM=extract ;;
    2:--from) FROM=$2 ;;
    *) echo "usage: sh tools/run-pipeline.sh [--from STEP]   (steps: $steps)"; exit 2 ;;
esac
mkdir -p work/build work/recomp game/analysis
run=0
for s in $steps; do [ "$s" = "$FROM" ] && run=1; eval "do_$s=$run"; done
[ $run = 1 ] || { echo "unknown step $FROM (one of: $steps)"; exit 2; }
log() { echo "[pipeline] $(date +%H:%M:%S) $*"; }

if [ $do_extract = 1 ]; then
    log extract
    python -I tools/py/iso_extract.py "$ISO" game/disc SYSTEM.CNF SLUS_202.75 MODULES/ > work/pipeline-extract.log
    python -I tools/py/bns_overlays.py "$ISO" game/overlays
fi
if [ $do_elf = 1 ]; then
    log elf
    # The resident image: the boot ELF plus app.bin (overlay 1, loaded once at boot). The other
    # 113 overlays share two load addresses and are recompiled as separate sets (step "overlays").
    python -I tools/py/make_combined_elf.py game/disc/SLUS_202.75 game/overlays game/analysis/SLUS_202.75.app.elf 001_app.bin
fi
if [ $do_ghidra = 1 ]; then
    log "ghidra (import, auto analysis, export: several minutes)"
    GHIDRA=${K2_GHIDRA:-/d/Tools/ghidra_12.2_PUBLIC}
    export JAVA_HOME="${K2_JDK:-D:\\Tools\\jdk\\jdk-25.0.5.1+2}"
    rm -rf work/ghidra && mkdir -p work/ghidra/proj work/ghidra/scripts
    rm -f game/analysis/kessen2_ghidra.csv game/analysis/kessen2_ghidra.toml   # no stale exports
    cp external/PS2Recomp/ps2xRecomp/tools/ghidra/ExportPS2Functions.java work/ghidra/scripts/
    # Headless answers for the script's two askFile prompts (the key is prompt text + button text).
    A=$(cygpath -m "$ROOT/game/analysis")
    printf 'Choose output TOML config file Save = %s/kessen2_ghidra.toml\nChoose output CSV file Save = %s/kessen2_ghidra.csv\n' \
        "$A" "$A" > work/ghidra/scripts/ExportPS2Functions.properties
    # Called through cmd so that no PowerShell execution policy is involved.
    cmd.exe //c "$(cygpath -w "$GHIDRA/support/analyzeHeadless.bat")" "$(cygpath -w "$ROOT/work/ghidra/proj")" kessen2 \
        -import "$(cygpath -w "$ROOT/game/analysis/SLUS_202.75.app.elf")" -overwrite \
        -scriptPath "$(cygpath -w "$ROOT/work/ghidra/scripts")" -postScript ExportPS2Functions.java \
        -log "$(cygpath -w "$ROOT/work/ghidra/analysis.log")" < /dev/null > work/ghidra/console.log 2>&1 || true
    [ -s game/analysis/kessen2_ghidra.csv ] && grep -a -q 'Exported TOML config' work/ghidra/console.log \
        || { echo "ghidra export failed: see work/ghidra/console.log"; tail -5 work/ghidra/console.log; exit 1; }
    grep -a -o 'Exported [0-9]* functions and [0-9]* executable labels' work/ghidra/console.log
fi
if [ $do_analyzer = 1 ]; then
    log analyzer
    (cd game/analysis && "$ROOT/out/ps2recomp/ps2xAnalyzer/Release/ps2_analyzer.exe" SLUS_202.75.app.elf kessen2_analyzer.toml > "$ROOT/work/analyzer.log" 2>&1)
    grep -a 'SCE SDK symbol' work/analyzer.log
fi
if [ $do_overlays = 1 ]; then
    # Overlay sets to build, by MWo3 index (see game/overlays/overlays.json). About a minute each;
    # existing sets are kept unless K2_OVERLAYS_FORCE=1.
    log "overlays: ${K2_OVERLAYS:-all}"
    # shellcheck disable=SC2086
    python -I tools/py/make_overlay_sets.py ${K2_OVERLAYS_FORCE:+--force} --jobs ${K2_JOBS:-4} ${K2_OVERLAYS:-all}
    cmake -S . -B out/kessen2 > work/build/configure.log 2>&1 || { tail -5 work/build/configure.log; exit 1; }
fi
if [ $do_config = 1 ]; then
    log config
    python -I tools/py/fix_ghidra_csv.py game/analysis/kessen2_ghidra.csv game/analysis/kessen2_ghidra.fixed.csv
    # Add what only the overlays know: resident functions they call, and unreferenced code.
    python -I tools/py/merge_resident_csv.py game/analysis/kessen2_ghidra.fixed.csv game/analysis/kessen2_ghidra.merged.csv
    python -I tools/py/make_recomp_config.py game/analysis/kessen2_analyzer.toml "$ROOT/game/analysis/kessen2_ghidra.merged.csv" \
        "$ROOT/game/analysis/SLUS_202.75.app.elf" work/recomp/kessen2.toml
fi
if [ $do_recomp = 1 ]; then
    log recomp
    # Clear the resident set only: generated/ovl holds the overlay sets (a minute of Ghidra each).
    mkdir -p generated && find generated -mindepth 1 -maxdepth 1 ! -name ovl -exec rm -rf {} +
    (cd generated && "$ROOT/out/ps2recomp/ps2xRecomp/Release/ps2_recomp.exe" "$ROOT/work/recomp/kessen2.toml" > "$ROOT/work/recomp/recomp.log" 2>&1)
    grep -a -E '^Functions processed|^Unhandled|^Warnings' work/recomp/recomp.log
    grep -a -q '^Unhandled instructions: 0$' work/recomp/recomp.log || { echo "recompiler reported unhandled instructions"; exit 1; }
    grep -a -q 'skipped: 0, decode failures: 0' work/recomp/recomp.log || { echo "unexpected skipped functions or decode failures"; exit 1; }
    if grep -r -l '// ERROR' generated > /dev/null; then echo "generated code has // ERROR markers"; exit 1; fi
    # The game's own copies of bound library functions, for the --selftest HLE audit.
    python -I tools/py/make_audit_set.py || exit 1
fi
if [ $do_build = 1 ]; then
    big=$(find generated -name "*.cpp" -size +4M ! -name register_functions.cpp | head -3)
    [ -z "$big" ] || { echo "generated files over 4 MB (a folded Ghidra function?): $big"; exit 1; }
    # One project at a time: each project already compiles on every core (/MP), and 113 overlay
    # projects in parallel ran a 16 GB machine out of memory. K2_BUILD_JOBS raises it.
    log "build (full rebuild after a regeneration: ~25 minutes)"
    before=$(stat -c %Y out/kessen2/Release/kessen2.exe 2>/dev/null || echo 0)
    # K2_LOW_PRIORITY=1: compile at idle priority on the upper half of the cores (mask in
    # K2_AFFINITY, default FF00 for 16 cores), so the machine stays usable during a build.
    if [ "${K2_LOW_PRIORITY:-0}" = 1 ]; then
        cmd //c "start /low /affinity ${K2_AFFINITY:-FF00} /b /wait cmake --build out/kessen2 --config Release --target kessen2 --parallel ${K2_BUILD_JOBS:-1}" > work/build/build.log 2>&1
    else
        cmake --build out/kessen2 --config Release --target kessen2 --parallel ${K2_BUILD_JOBS:-1} > work/build/build.log 2>&1
    fi || { grep -a -E ' error |fatal error' work/build/build.log | head; exit 1; }
    after=$(stat -c %Y out/kessen2/Release/kessen2.exe)
    [ "$after" -gt "$before" ] || { echo "kessen2.exe was not relinked: the build ran old code"; exit 1; }
    log "built out/kessen2/Release/kessen2.exe"
fi
log done
