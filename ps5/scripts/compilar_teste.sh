#!/usr/bin/env bash
# The same source as the PS5's, for Linux or WSL itself: the menus and the online play
# are tried here before they go to the console. Nothing of it is sent.
set -euo pipefail
source "$(dirname -- "${BASH_SOURCE[0]}")/ambiente.sh"
B=$W/build-linux; mkdir -p "$B"
export CCACHE_MAXSIZE=10G
dep() { ls -d $D/$1-[0-9a-f]* | head -1; }
clang-19 -O2 -c "$PS5DIR/testes/som_falso.c" -o $B/som_falso.o
if [ ! -f $B/build.ninja ]; then
  src=()
  for p in SDL3:sdl3 VULKANHEADERS:vulkanheaders VOLK:volk VK-BOOTSTRAP:vk-bootstrap VULKANMEMORYALLOCATOR:vulkanmemoryallocator \
           GLSLANG:glslang LIBMPEG2:libmpeg2 STB:stb OGG:ogg VORBIS:vorbis OPUS:opus OPUSFILE:opusfile \
           SIGNALSMITH-LINEAR:signalsmith-linear SIGNALSMITH-STRETCH:signalsmith-stretch; do
    src+=("-DFETCHCONTENT_SOURCE_DIR_${p%%:*}=$(dep ${p##*:})"); done
  cmake -S $S -B $B -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHC_PLAIN_HTTP=ON \
    -DCMAKE_C_COMPILER=clang-19 -DCMAKE_CXX_COMPILER=clang++-19 "-DCMAKE_EXE_LINKER_FLAGS=-fuse-ld=lld $B/som_falso.o" \
    -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache \
    -DGHC_GENERATED_DIR=$W/gen/output -DGHC_ENABLE_LTO=OFF -DFETCHCONTENT_FULLY_DISCONNECTED=ON \
    -DFETCHCONTENT_SOURCE_DIR_RAYLIB=$D/raylib_stub "${src[@]}" -DPS2X_ENABLE_SCCACHE=OFF \
    -DSDL_X11=OFF -DSDL_WAYLAND=OFF -DSDL_KMSDRM=OFF -DSDL_OPENGL=OFF -DSDL_OPENGLES=OFF -DSDL_OSS=OFF \
    -DSDL_ALSA=OFF -DSDL_PULSEAUDIO=OFF -DSDL_PIPEWIRE=OFF -DSDL_JACK=OFF -DSDL_SNDIO=OFF -DSDL_HIDAPI=OFF \
    -DSDL_DBUS=OFF -DSDL_IBUS=OFF -DSDL_LIBUDEV=OFF -DSDL_VULKAN=ON -DSDL_DUMMYVIDEO=ON -DSDL_DUMMYAUDIO=ON \
    -DSDL_OFFSCREEN=ON -DSDL_CAMERA=OFF -DSDL_LIBUSB=OFF -DSDL_UNIX_CONSOLE_BUILD=ON \
    -DCMAKE_POLICY_VERSION_MINIMUM=3.5
fi
ninja -C $B -k 0 GHClassic online_test
