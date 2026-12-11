cmake_minimum_required(VERSION 3.6)
project(MY_APP C CXX)

add_library(main SHARED)
target_sources(main PRIVATE main.cpp gfx.cpp audio.cpp character.cpp mods.cpp third_party/stb_vorbis.c)
set_target_properties(main PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
target_compile_options(main PRIVATE -O2 -Wall -Wno-unused-function)
target_link_libraries(main SDL2)
