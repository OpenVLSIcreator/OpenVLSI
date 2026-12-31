#!/bin/sh
# KLayout as WebAssembly, for the browser's DRC and LVS: Ruby first, then KLayout with it, into web/engine. Needs KLayout's source and Ruby's, and the
# Emscripten of web/core/build.sh (EMSDK_ENV). About ten minutes, once.
#   KLAYOUT_DIR=/path/to/klayout RUBY_SOURCE=/path/to/ruby-3.4.8 [RUBY=/path/to/ruby] web/klayout/build.sh
set -eu
: "${KLAYOUT_DIR:?KLayout\'s source, github.com/KLayout/klayout}" "${RUBY_SOURCE:?Ruby\'s source, cache.ruby-lang.org/pub/ruby/3.4/ruby-3.4.8.tar.gz}"
cd "$(dirname "$0")/../.."
. "${EMSDK_ENV:-$HOME/Qt/emsdk/emsdk_env.sh}" >/dev/null 2>&1
ruby=$PWD/build-ruby; src=$(cd "$RUBY_SOURCE" && pwd)
if [ ! -f "$ruby/libruby-static.a" ]; then
  mkdir -p "$ruby"
  # its flags at make, as they upset what configure tries out
  (cd "$ruby" && emconfigure "$src/configure" --host=wasm32-unknown-emscripten --build="$("$src/tool/config.guess")" --prefix=/ruby --with-baseruby="${RUBY:-$(command -v ruby)}" --with-static-linked-ext --with-ext= \
     --disable-install-doc --disable-shared --disable-jit-support --disable-yjit --disable-rjit --disable-rubygems CC=emcc CXX=em++ AR=emar RANLIB=emranlib optflags=-Os debugflags=-g0 cppflags= LDFLAGS=-sALLOW_MEMORY_GROWTH=1 &&
   make -j"${JOBS:-8}" optflags="-Os -fwasm-exceptions -ffile-prefix-map=$src=ruby" libruby-static.a encdb.h) >"$ruby/build.log" 2>&1 || { tail -20 "$ruby/build.log"; exit 1; }
fi
emcmake cmake -G Ninja -S web/klayout -B build-klayout -DCMAKE_BUILD_TYPE=Release -DKLAYOUT_DIR="$KLAYOUT_DIR" -DRUBY_SOURCE="$src" -DRUBY_BUILD="$ruby" >/dev/null
cmake --build build-klayout -j"${JOBS:-8}"
mkdir -p web/engine
cp build-klayout/klayout.js web/engine/; cp build-klayout/small.wasm web/engine/klayout.wasm
