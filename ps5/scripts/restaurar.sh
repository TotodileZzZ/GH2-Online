#!/usr/bin/env bash
# Puts the PC's own text back in the copy's edited files, so a changed
# aplicar.py starts from it. The PC's source is only read.
set -euo pipefail
source "$(dirname -- "${BASH_SOURCE[0]}")/ambiente.sh"; R=$FONTE
for d in src config lib/PS2Recomp/ps2xRuntime/src CMakeLists.txt; do
  diff -rq "$R/$d" "$S/$d" | sed -n 's/^Files \(.*\) and .* differ$/\1/p' | while IFS= read -r f; do
    cp "$f" "$S/${f#"$R/"}"; echo "restored ${f#"$R/"}"; done || true
done
