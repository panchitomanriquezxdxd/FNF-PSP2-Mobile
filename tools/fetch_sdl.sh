#!/usr/bin/env bash
# Descarga SDL2 (fuente) en app/jni/SDL. Necesario una sola vez antes de compilar el APK.
set -e
cd "$(dirname "$0")/.."
if [ ! -d app/jni/SDL ]; then
  git clone --depth 1 --branch release-2.30.9 https://github.com/libsdl-org/SDL.git app/jni/SDL
  rm -rf app/jni/SDL/.git
fi
echo "SDL2 listo en app/jni/SDL"
