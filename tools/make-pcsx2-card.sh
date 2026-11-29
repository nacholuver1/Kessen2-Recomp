#!/bin/sh
# Build a PCSX2 memory card (8 MB .ps2) holding the user's Kessen II save from the port, so the
# same save can be loaded in PCSX2 for comparisons. Never overwrites an existing card.
set -eu
SAVE="/d/Kessen II/work/saves/after-tutorial-20261128/BASLUS-20275DATA"
CARD=/d/Tools/pcsx2-v2.8.2/memcards/Kessen2-save.ps2
mc() { PYTHONPATH=/d/Tools/mymcplus python -m mymcplus "$CARD" "$@"; }
mkdir -p "$(dirname "$CARD")"
[ -e "$CARD" ] && { echo "card exists, not touching: $CARD"; exit 1; }
mc format
mc mkdir BASLUS-20275DATA
mc add -d BASLUS-20275DATA "$SAVE/BASLUS-20275DATA" "$SAVE/icon.sys" "$SAVE/saveicon.ico"
mc dir
mc ls BASLUS-20275DATA
