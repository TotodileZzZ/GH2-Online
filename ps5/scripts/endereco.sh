#!/usr/bin/env bash
# GHClassic.log with the functions of its crashes named: endereco.sh <GHClassic.log> [elf]
# (its lines say start+N, from gh2::ps5::start in the build that was sent.)
source "$(dirname -- "${BASH_SOURCE[0]}")/ambiente.sh"
# (the .elf of what was sent: keep a copy of build/ps5-link/build/llvm-pie.elf there)
E=${2:-$W/enviado.elf}
S=$((16#$(nm "$E" | awk '$3=="_ZN3gh23ps55startEv"{print $1}')))
while IFS= read -r line; do
    at=$(grep -oE "start[+-][0-9]+" <<< "$line" | head -1)
    # A caller's address is the one after its call.
    [[ -n $at ]] && line+="   <== $(addr2line -Cfe "$E" "$(printf '0x%x' $((S + ${at#start} - 1)))" | head -1)"
    printf '%s\n' "$line"
done < "$1"
