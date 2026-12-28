#!/usr/bin/env bash
# Runs one of testes/roteiros in compilar_teste.sh's build and films its (record on) parts, frame by frame, with the game's clock
# stepped: filmar.sh <name> [out name] [setting=value]...   Frames to $GH2_OBRA/filme/<out name>/<clip>/00000.jpg.
set -u
source "$(dirname -- "${BASH_SOURCE[0]}")/../../scripts/ambiente.sh"
R=$PS5DIR; name=$1; as=${2:-$1}; shift; [ $# -gt 0 ] && shift
O=$W/filme/$as; rm -rf "$O"; mkdir -p "$O/dados" "$W/filme/bin"
tr -d '\r' < "$R/testes/filme/ffmpeg" > "$W/filme/bin/ffmpeg"; chmod +x "$W/filme/bin/ffmpeg"
sed -E 's/^(check_updates +=) +true/\1 false/; s/^(online_mode +=) off/\1 on /' "$W/src/config/settings.template.ini" > "$O/settings.ini"
for s in "$@"; do sed -i -E "s|^(${s%%=*} *=) *[^#]*|\1 ${s#*=} |" "$O/settings.ini"; done
export PATH="$W/filme/bin:$PATH" SDL_VIDEO_DRIVER=offscreen SDL_AUDIO_DRIVER=dummy VK_DRIVER_FILES=/usr/share/vulkan/icd.d/lvp_icd.json XDG_DATA_HOME=$O/dados
cd $W/build-linux
timeout ${LIMITE:-560} ./${JOGO:-GHClassic} "$ISO" --hidden --mute --res ${RES:-480p} --shot-every 100000000 \
  --settings "$O/settings.ini" --save "$O/save.bin" --shots "$O" --record "$O" --scenario "$R/testes/roteiros/$name.dta" > "$O/saida.log" 2>&1
echo "rc $?"
cat "$O/saida.log" "$O"/dados/*/GHClassic.log 2>/dev/null | grep -aE "scenario|FAIL|screen\]|crash|record|\[song\]" | cut -c1-200 | tail -${LINHAS:-40}
for d in "$O"/*/; do ls "$d" | grep -c jpg | xargs echo "$(basename "$d")"; done
