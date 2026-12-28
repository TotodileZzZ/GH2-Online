# raylib's header for the runtime, and none of raylib: the game draws, plays
# and reads controllers itself (src/host), so every function the runtime's own
# window would call only has to exist.
cmake_minimum_required(VERSION 3.20)
project(raylib C)
add_library(raylib STATIC raylib_stub.c raylib_janela.c)
target_include_directories(raylib PUBLIC src)
target_include_directories(raylib PRIVATE src/external)
