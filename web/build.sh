#!/bin/sh
# Builds the browser rack into web/dist. Needs: pip install ziglang
set -e
cd "$(dirname "$0")/.."
mkdir -p web/dist
EXPORTS=$(grep -oE '\bvk_[a-z0-9_]+\(' core/include/vektur/vektur.h | tr -d '(' | sort -u | sed 's/^/-Wl,--export=/')
python3 -m ziglang c++ -target wasm32-wasi -mexec-model=reactor -std=c++20 -O3 -msimd128 -ffast-math -fno-finite-math-only -fno-exceptions -DNDEBUG \
  -Icore/include -Icore/devices core/src/*.cpp core/devices/*.cpp $EXPORTS -Wl,--export=malloc -Wl,--export=free -Wl,--strip-all -o /tmp/vektur.wasm
{ printf 'const VEKTUR_WASM = "'; base64 -w0 /tmp/vektur.wasm; printf '";\n'; } > web/dist/wasm.js
cp web/index.html web/rack.js web/song.js web/engine.js web/worklet.js web/dist/
ls -la web/dist
