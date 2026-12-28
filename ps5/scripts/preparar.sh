#!/usr/bin/env bash
# Makes the work folder, once: a copy of the PC source, the game's generated
# code and the libraries' sources. The last two come from a PC build of this
# same repository (python tools/ghc.py build), which has to be done first:
#
#   GH2_GERADO  its build/recomp (default: this repository's)
#   GH2_DEPS    GHClassic/deps in %LOCALAPPDATA% on Windows (/mnt/c/Users/<you>/AppData/Local/GHClassic/deps
#               from WSL), in ~/.cache on Linux (default)
#
# The generated code comes from your disc: never share it.
set -euo pipefail
source "$(dirname -- "${BASH_SOURCE[0]}")/ambiente.sh"
GERADO=${GH2_GERADO:-$FONTE/build/recomp}
DEPS=${GH2_DEPS:-$HOME/.cache/GHClassic/deps}
[ -d "$GERADO/output" ] && [ -f "$GERADO/retail.elf" ] || { echo "missing $GERADO's output or retail.elf: build the PC game first" >&2; exit 2; }
[ -d "$DEPS" ] || { echo "missing $DEPS: set GH2_DEPS" >&2; exit 2; }
[ -f "$FONTE/lib/PS2Recomp/ps2xRuntime/CMakeLists.txt" ] || { echo "missing lib/PS2Recomp: git submodule update --init --recursive" >&2; exit 2; }
mkdir -p "$S" "$D" "$W/gen"
tar -C "$FONTE" --exclude=./build --exclude=./ps5 --exclude=./game --exclude=.git --exclude=./.planning --exclude=./runs --exclude=./review -cf - . | tar -C "$S" -xf -
cp -r "$GERADO/." "$W/gen/"
for d in "$DEPS"/*-[0-9a-f]*; do
  case $d in *-subbuild|*.lock) ;; *) cp -r "$d" "$D/" ;; esac
done
echo "ready in $W"
