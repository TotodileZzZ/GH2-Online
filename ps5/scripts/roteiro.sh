#!/usr/bin/env bash
# Runs one of testes/roteiros in compilar_teste.sh's build: roteiro.sh <name> [setting=value]...
# Pictures and log to $GH2_OBRA/roda/<name>, and the pictures from
# there to logs/roda/<name>.
set -u
source "$(dirname -- "${BASH_SOURCE[0]}")/ambiente.sh"
R=$PS5DIR; O=$W/roda/$1; name=$1; shift
rm -rf "$O"; mkdir -p "$O/dados"
sed -E 's/^(check_updates +=) +true/\1 false/; s/^(online_mode +=) off/\1 on /; s/^(boot +=) true/\1 auto/' "$W/src/config/settings.template.ini" > "$O/settings.ini"
[ -n "${SALVO:-}" ] && cp "$SALVO" "$O/save.bin"
for s in "$@"; do sed -i -E "s|^(${s%%=*} *=) *[^#]*|\1 ${s#*=} |" "$O/settings.ini"; done
export SDL_VIDEO_DRIVER=offscreen SDL_AUDIO_DRIVER=dummy VK_DRIVER_FILES=/usr/share/vulkan/icd.d/lvp_icd.json XDG_DATA_HOME=$O/dados
cd $W/build-linux
timeout ${LIMITE:-400} ./GHClassic "$ISO" ${EXTRA:-} --mute --res 480p --shot-every 100000000 \
  --settings "$O/settings.ini" --save "$O/save.bin" --shots "$O" --scenario "$R/testes/roteiros/$name.dta" > "$O/saida.log" 2>&1
echo "rc $?"
cat "$O/saida.log" "$O"/dados/*/GHClassic.log 2>/dev/null | grep -E "${VER:-scenario|online|FAIL|screen\]|crash|error}" | grep -vE "ps2xIOP" | tail -n ${LINHAS:-60} | cut -c1-200
bash "$R/scripts/fotos.sh" "$name"; ls "$O"
