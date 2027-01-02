#!/usr/bin/env bash
# Builds the PS5 game, on Linux or WSL, after preparar.sh. Usage: compilar.sh [configure]
set -euo pipefail
source "$(dirname -- "${BASH_SOURCE[0]}")/ambiente.sh"
B=$W/build
G=$FW/glue/rexglue-sdk-main
cp "$G/src/core/ps5_libc_extras.c" "$PS5DIR/port/ps5_libc_extras.c"
python3 "$PS5DIR/port/aplicar.py" "$S" "$D" "$PS5DIR/port"
dep() { ls -d $D/$1-[0-9a-f]* | head -1; }
if [ "${1:-}" = configure ] || [ ! -f $B/build.ninja ]; then
  src=()
  for p in SDL3:sdl3 VULKANHEADERS:vulkanheaders VOLK:volk VK-BOOTSTRAP:vk-bootstrap VULKANMEMORYALLOCATOR:vulkanmemoryallocator \
           LIBMPEG2:libmpeg2 STB:stb OGG:ogg VORBIS:vorbis OPUS:opus OPUSFILE:opusfile \
           SIGNALSMITH-LINEAR:signalsmith-linear SIGNALSMITH-STRETCH:signalsmith-stretch; do
    src+=("-DFETCHCONTENT_SOURCE_DIR_${p%%:*}=$(dep ${p##*:})"); done
  H=$(find $FW -name ps5_compat.h | head -1)
  # No fused multiply-adds: the PC's build has none, and online play needs both
  # to round alike (what desynced FIFA Street 3 between the two).
  echo "add_compile_options(-include $H -ffp-contract=off)" > $W/flags.cmake
  cmake -S $S -B $B -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_TOOLCHAIN_FILE=$FW/ps5/cmake/ps5-toolchain.cmake -DPS5_PAYLOAD_SDK=$PS5_PAYLOAD_SDK \
    -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache \
    "-DCMAKE_PROJECT_INCLUDE=$W/flags.cmake" \
    "-DGHC_VERSION=${GH2_VERSAO:-$(git -c safe.directory='*' -C "$FONTE" describe --tags --always 2>/dev/null || echo dev)}" \
    -DGHC_HOST_GLSLANG=$(command -v glslang) -DGHC_GENERATED_DIR=$W/gen/output -DGHC_ENABLE_LTO=OFF -DFETCHCONTENT_FULLY_DISCONNECTED=ON \
    -DFETCHCONTENT_SOURCE_DIR_RAYLIB=$D/raylib_stub "${src[@]}" -DPS2X_ENABLE_SCCACHE=OFF \
    -DOPUS_DISABLE_INTRINSICS=OFF -DOPUS_STACK_PROTECTOR=OFF -DOPUS_FORTIFY_SOURCE=OFF \
    -DSDL_X11=OFF -DSDL_WAYLAND=OFF -DSDL_KMSDRM=OFF -DSDL_OPENGL=OFF -DSDL_OPENGLES=OFF -DSDL_OSS=OFF \
    -DSDL_ALSA=OFF -DSDL_PULSEAUDIO=OFF -DSDL_PIPEWIRE=OFF -DSDL_JACK=OFF -DSDL_SNDIO=OFF -DSDL_HIDAPI=OFF \
    -DSDL_DBUS=OFF -DSDL_IBUS=OFF -DSDL_LIBUDEV=OFF -DSDL_VULKAN=OFF -DSDL_RENDER_VULKAN=OFF -DSDL_DUMMYVIDEO=ON -DSDL_DUMMYAUDIO=ON \
    -DSDL_OFFSCREEN=OFF -DSDL_DISKAUDIO=OFF -DSDL_CAMERA=OFF -DSDL_VIRTUAL_JOYSTICK=ON -DSDL_LIBUSB=OFF -DSDL_UNIX_CONSOLE_BUILD=ON \
    -DCMAKE_POLICY_VERSION_MINIMUM=3.5
fi
ninja -C $B -k 0 GHClassic
