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
# The site's Academy lists the app's own lessons, each of which it opens in the Studio
python3 - <<'PY'
import glob, json, re
lessons = sorted(({"id": f[8:-5], **json.load(open(f))} for f in glob.glob("lessons/*.json") if "steps" in open(f).read()), key=lambda l: l["order"])
keep = ("id", "title", "about", "minutes", "order", "track", "level")
json.dump([{**{k: l[k] for k in keep}, "about": re.sub(r"\[\[(?:[^]|]*\|)?([^]]*)\]\]", r"\1", l["about"]), "steps": [{"title": s["title"]} for s in l["steps"]]} for l in lessons], open("web/data/lessons.json", "w"), indent=1, ensure_ascii=False)
PY
