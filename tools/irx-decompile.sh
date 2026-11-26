#!/bin/sh
# Decompile an IOP module (IRX) for local reading: applies its relocations for the address the IOP
# emulator loaded it at, loads the flat image into Ghidra at that address, labels its import stubs
# and writes one C file. The output is game-derived: it goes under work/ (gitignored) and must never
# be committed or sent to an outside tool.
#   sh tools/irx-decompile.sh <module.irx> <load base hex> [entry addresses hex...]
# The load base is in the run log: "[ps2xIOP] [IOP] loaded IRX id=N entry=0x... base=0x...".
# Extra entry addresses: thread entries, RPC and interrupt handlers seen in a
# PS2X_IOP_TRACE_IMPORTS run (functions reached only through pointers).
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd)
IRX=$1; BASE=$2; shift 2
NAME=$(basename "$IRX" | tr 'A-Z' 'a-z' | sed 's/\.irx$//')
OUT="$ROOT/work/irx/$NAME"
mkdir -p "$OUT/proj"
info=$(python -I "$ROOT/tools/py/irx_relocate.py" "$IRX" "$BASE" "$OUT/$NAME.flat")
echo "$info"
entry=$(echo "$info" | sed -n 's/.*entry 0x\([0-9a-f]*\).*/\1/p')
text=$(echo "$info" | sed -n 's/.*text 0x\([0-9a-f]*\).*/\1/p')
GHIDRA=${K2_GHIDRA:-/d/Tools/ghidra_12.2_PUBLIC}
export JAVA_HOME="${K2_JDK:-D:\Tools\jdk\jdk-25.0.5.1+2}"
cmd.exe //c "$(cygpath -w "$GHIDRA/support/analyzeHeadless.bat")" "$(cygpath -w "$OUT/proj")" "$NAME" \
    -import "$(cygpath -w "$OUT/$NAME.flat")" -overwrite -loader BinaryLoader -loader-baseAddr "0x$BASE" \
    -processor "MIPS:LE:32:default" -scriptPath "$(cygpath -w "$ROOT/tools/ghidra")" \
    -postScript DumpIrx.java "$(cygpath -m "$OUT/decomp.c")" "$text" "$entry" "$@" \
    -log "$(cygpath -w "$OUT/ghidra.log")" < /dev/null > "$OUT/console.log" 2>&1 || true
grep -a -o 'DumpIrx: .*' "$OUT/console.log" || { echo "decompile failed: see $OUT/console.log"; exit 1; }
