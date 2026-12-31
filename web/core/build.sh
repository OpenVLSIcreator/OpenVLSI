#!/bin/sh
# Builds openvlsi_core.wasm, checks it in node and puts it where the site serves it from. Qt for WebAssembly (multi-threaded) and the Emscripten it was built with:
# QT_WASM and QT_HOST (its desktop twin of the same version) name them, EMSDK_ENV the script that sets Emscripten up.
set -e
cd "$(dirname "$0")/../.."
. "${EMSDK_ENV:-$HOME/Qt/emsdk/emsdk_env.sh}" >/dev/null 2>&1
"${QT_WASM:-$HOME/Qt/6.9.3/wasm_multithread}/bin/qt-cmake" -S . -B build-web -DCMAKE_BUILD_TYPE=Release -DQT_HOST_PATH="${QT_HOST:-$HOME/Qt/6.9.3/macos}" >/dev/null
cmake --build build-web --target openvlsi_core -j"${JOBS:-8}"
node web/core/check.mjs build-web/web/core
mkdir -p web/engine
cp build-web/web/core/openvlsi_core.js build-web/web/core/openvlsi_core.wasm web/engine/
