#!/usr/bin/env bash
# Guitar Hero II (GHClassic) for PS5: link the PS5 build and package it as a PS5 homebrew app
# folder (eboot.bin, sce_module/libc.prx, sce_sys), the way gta4-ps5's
# ps5/tools/ps5_package.sh packages GTA IV.
#
#   scripts/empacotar.sh <cmake build dir> <ps5-plume-triangle checkout> <gta4-ps5 checkout> [title id]
#
# No game files are packaged: the disc's .iso goes in the app's PUT_DISC_HERE.
set -euo pipefail

build=$(realpath "${1:?cmake build dir}")
tri=$(realpath "${2:?ps5-plume-triangle checkout}")
fw=$(realpath "${3:?gta4-ps5 checkout}")
title_id=${4:-PPSA98604}
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
ps5dir=$fw/ps5

sdk_root=${PS5_PAYLOAD_SDK:-$tri/.deps/native/ps5-payload-sdk}
radv_archive=${RADV_ARCHIVE:-$tri/.deps/native/radv-release/lib/libvulkan_radeon.ps5.a}
tool=$tri/build/host/ps5-native-tool
for f in "$sdk_root/bin/prospero-lld" "$radv_archive" "$tool" "$tri/build/obj/app_crt.o" \
         "$tri/build/obj/app_cpp_runtime.o" "$tri/build/stubs/libSceAgc.so" "$tri/runtime/libc.prx"; do
    [[ -e $f ]] || { echo "missing $f (build ps5-plume-triangle first)" >&2; exit 2; }
done

stage=$build/ps5-link
mkdir -p "$stage/build"
ln -sfn "$tri/tooling" "$stage/tooling"
ln -sfn "$tri/vendor" "$stage/vendor"

# The objects and static libraries CMake links into the game, in its order.
link_cmd=$(ninja -C "$build" -t commands GHClassic | tail -1)
mapfile -t inputs < <(cd "$build" && for w in $link_cmd; do
    case $w in
        */libz.a) ;;  # (RADV's archive has zlib in it)
        *.o|*.a) [[ $w = /* ]] && echo "$w" || echo "$build/$w" ;;
    esac
done)
echo "==> [link] ${#inputs[@]} objects and libraries from CMake"
export PS5_CLANG=${PS5_CLANG:-$(command -v clang-19 || command -v clang)}
source "$tri/tools/radv-link.sh"
radv_link_recipe "$stage" "$sdk_root" "$radv_archive"
"$PS5_CLANG" --target=x86_64-sie-ps5 -fPIC -fno-plt -fno-stack-protector \
    -isysroot "$sdk_root" -isystem "$sdk_root/target/include" \
    -O2 -c "$ps5dir/tools/ps5_emutls.c" -o "$stage/build/ps5-emutls-cxa.o"
cc() { "$sdk_root/bin/prospero-clang" -c -O2 -fno-omit-frame-pointer -fno-visibility-from-dllstorageclass -o "$@"; }
cc "$stage/build/ps5_stat.o" "$ps5dir/tools/ps5_stat.c"
# What a title cannot take from the system's libc (port/ps5_wraps.c).
cc "$stage/build/ps5_wraps.o" "$here/../port/ps5_wraps.c"
wraps=(--wrap=stat --wrap=lstat --wrap=getcwd --wrap=chdir --wrap=realpath --wrap=abort --wrap=exit)

last=()  # objects after every library, which decide nothing of what is linked
link_pie() {  # extra objects, if any
    "$sdk_root/bin/prospero-lld" "${radv_linker_script[@]}" --eh-frame-hdr "${radv_link_flags[@]}" \
        --version-script "$tri/tooling/native/app-symbols.map" --exclude-libs=ALL \
        "${wraps[@]}" \
        -e _start -o "$stage/build/llvm-pie.elf" \
        "$tri/build/obj/app_crt.o" "$tri/build/obj/app_cpp_runtime.o" "$stage/build/ps5_stat.o" "$stage/build/ps5_wraps.o" "$@" \
        --start-group "${inputs[@]}" --end-group \
        "$tri/build/stubs/libSceAgc.so" "$tri/build/stubs/libSceAgcDriver.so" \
        "${radv_link_inputs[@]}" \
        --as-needed "$sdk_root"/target/lib/*.so "${last[@]}"
}
make_eboot() {
    "$tool" link --in "$stage/build/llvm-pie.elf" --out "$stage/build/eboot.elf" \
        --stub-dir "$sdk_root/target/lib" --stub "$tri/build/stubs/libSceAgc.so" \
        --stub "$tri/build/stubs/libSceAgcDriver.so" --module-sdk 0x02000009 \
        --companion-sdk 0x08050001 --file-name eboot.elf
}

echo "==> [link] Guitar Hero II + RADV into a PS5 PIE ELF"
link_pie

# Every function it takes from the system, by name, for the log to say which
# one a crash is in (src/host/ps5.cpp's where) and which ones the console has
# not. Assigned as it runs: a table of them would need relocations by symbol.
# One asked for weakly stays so.
imports=$stage/build/ps5_imports.c
undefined() { nm -D --undefined-only "$stage/build/llvm-pie.elf" | awk '{sub(/@.*/, "", $2); print $2, $1}' | sort -u; }
undefined > "$stage/build/imports.txt"
{
    n=0
    while read -r name kind; do
        real=$name weak=
        [[ " ${wraps[*]} ${radv_link_flags[*]} " == *" --wrap=$name "* ]] && real=__real_$name
        [[ $kind == U ]] || weak=" __attribute__((weak))"
        echo "extern char f$n[] __asm__(\"$real\")$weak;"
        n=$((n + 1))
    done < "$stage/build/imports.txt"
    echo "static const char *const names[] = {"; sed 's/ .*//; s/.*/"&",/' "$stage/build/imports.txt"; echo "};"
    echo "static const void *at[$n];"
    echo "__attribute__((visibility(\"hidden\"))) int ps5_imports(const char *const **n, const void *const **a) {"
    for ((i = 0; i < n; ++i)); do echo "at[$i] = f$i;"; done
    echo "*n = names; *a = at; return $n; }"
} > "$imports"
cc "$stage/build/ps5_imports.o" "$imports"
last=("$stage/build/ps5_imports.o")
link_pie
undefined | diff "$stage/build/imports.txt" - || { echo "the names changed what is imported" >&2; exit 1; }
grep -v " U$" "$stage/build/imports.txt" | sed 's/^/    asked for weakly: /' || true
echo "==> [link] $(wc -l < "$stage/build/imports.txt") functions of the system"

echo "==> [package] eboot.bin for $title_id"
if ! make_eboot 2> "$stage/build/eboot.err"; then
    cat "$stage/build/eboot.err" >&2
    grep -q "no room for PS5 process parameters" "$stage/build/eboot.err" || exit 1
    echo "==> [link] again with 2 KB of RELRO padding (room for the process parameters)"
    "$sdk_root/bin/prospero-clang" -c -O2 -fPIC -fno-visibility-from-dllstorageclass \
        -o "$stage/build/ps5_relro_pad.o" "$ps5dir/tools/ps5_relro_pad.c"
    link_pie "$stage/build/ps5_relro_pad.o"
    make_eboot
fi

app=$build/ps5-app/$title_id
rm -rf -- "$app"
mkdir -p "$app/sce_sys" "$app/sce_module" "$app/PUT_DISC_HERE" "$app/tmp"
"$tool" self --sign --in "$stage/build/eboot.elf" --out "$app/eboot.bin" --magic 0x1D3D154F
cp "$tri/runtime/libc.prx" "$app/sce_module/libc.prx"
cat > "$app/sce_sys/param.json" <<EOF
{
  "ageLevel": { "default": 0 },
  "applicationCategoryType": 0,
  "applicationDrmType": "free",
  "attribute": 0,
  "attribute2": 0,
  "attribute3": 262208,
  "conceptId": "${title_id:4}",
  "contentBadgeType": 1,
  "contentId": "UP9000-${title_id}_00-GUITARHERO2PS500",
  "contentVersion": "00.001.000",
  "downloadDataSize": 256,
  "gameIntent": { "permittedIntents": [ { "intentType": "launchActivity" } ] },
  "localizedParameters": {
    "defaultLanguage": "en-US",
    "en-US": { "titleName": "Guitar Hero II Classic by TotodileZ" }
  },
  "masterVersion": "01.00",
  "pubtools": { "creationDate": "$(date -u +%Y-%m-%d) 00:00:00", "loudnessSnd0": "-28.00", "toolVersion": "2.00" },
  "requiredSystemSoftwareVersion": "0x0000000000000000",
  "sdkVersion": "0x0000000000000000",
  "titleId": "${title_id}",
  "versionFileUri": ""
}
EOF
# The console's pictures are yours to give, in arte/ (see arte/LEIA-ME.md).
for f in icon0.png pic0.dds pic1.dds; do
    [[ -f $here/../arte/$f ]] && cp "$here/../arte/$f" "$app/sce_sys/" || echo "    without arte/$f"
done
src=$(realpath "$build/../src")
cp "$src/assets/icon.png" "$app/icon.png"
# The defaults, but what the console decides, and GH2_RANKING, the address of
# your leaderboards' server (servidor/), if set: the picture drawn at 1080 lines
# (half the TV's), nothing to update from, online play on.
sed -E 's/^(render_scale +=) +[0-9]+/\1 50/; s/^(check_updates +=) +true/\1 false/; s/^(online_mode +=) off/\1 on /; s#^(board_url +=) +#\1 '"${GH2_RANKING:-}"'   #' \
    "$src/config/settings.template.ini" > "$app/settings.ini"
grep -E "^(render_scale|check_updates|online_mode|board_url)" "$app/settings.ini"

"$tool" self --inspect --file "$app/eboot.bin" | tail -3
echo "==> $app ($(stat -c %s "$app/eboot.bin") bytes)"
