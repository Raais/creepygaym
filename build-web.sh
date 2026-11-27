#!/bin/sh
set -eu
cd "$(dirname "$0")"
emcmake cmake -S . -B build/web -G Ninja -DCMAKE_BUILD_TYPE=Release -DCGAME_PUBLIC_BUILD=ON -DCGAME_DEV_UI=OFF "$@"
cmake --build build/web
