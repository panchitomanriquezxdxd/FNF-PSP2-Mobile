cmake_minimum_required(VERSION 3.6)
project(FNF C CXX)

# SDL2 se descarga en app/jni/SDL (ver tools/fetch_sdl.sh)
add_subdirectory(SDL)
add_subdirectory(src)
