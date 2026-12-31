#!/bin/sh
# openvaf-r for the browser, as acutesim_engine/tests/build_osdi.sh calls it: one relocatable object in place of a shared library. OPENVAF_WASM names an
# OpenVAF-reloaded with the target wasm32-unknown-emscripten; its linker is the clang in ld/.
export PATH="$(cd "$(dirname "$0")" && pwd)/ld:${EMSDK:?source emsdk_env.sh}/upstream/bin:$PATH"
exec "${OPENVAF_WASM:?}" --target wasm32-unknown-emscripten --target_cpu generic "$@"
