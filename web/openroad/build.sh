#!/bin/sh
# OpenROAD as WebAssembly, for place and route in the browser: what it is built with first (Tcl, CUDD, yaml-cpp, SWIG for this computer), then OpenROAD, into
# web/engine. Needs the sources of each and the Emscripten of web/core/build.sh (EMSDK_ENV); half an hour, once.
#   OPENROAD_DIR=... TCL_DIR=.../tcl8.6.16 CUDD_DIR=... YAML_DIR=... SWIG_DIR=... BISON_DIR=... LEMON_DIR=... BOOST_DIR=... EIGEN_DIR=... SPDLOG_DIR=... sh web/openroad/build.sh
set -eu
: "${OPENROAD_DIR:?OpenROAD\'s source, github.com/The-OpenROAD-Project/OpenROAD, with its submodules}" "${TCL_DIR:?Tcl 8.6}" "${CUDD_DIR:?CUDD 3.0.0}" "${YAML_DIR:?yaml-cpp 0.8.0}" "${SWIG_DIR:?SWIG 4.3}" "${BOOST_DIR:?Boost 1.89}" "${BISON_DIR:?Bison 3.8.2}" "${LEMON_DIR:?LEMON 1.3.1}"
cd "$(dirname "$0")/../.."
. "${EMSDK_ENV:-$HOME/Qt/emsdk/emsdk_env.sh}" >/dev/null 2>&1
B=$PWD/build-openroad; mkdir -p "$B/log"
flags="-Os -pthread -fwasm-exceptions"
host() { env -u CC -u CXX -u AR -u RANLIB "$@"; }

swig() {
  [ -x "$B/swig/bin/swig" ] && return
  mkdir -p "$B/swig/build" && cd "$B/swig/build" && host "$SWIG_DIR/configure" --prefix="$B/swig" --without-pcre --without-alllang CC=/usr/bin/cc CXX=/usr/bin/c++ && make -j"${JOBS:-4}" && make install
}
bison() {
  [ -x "$B/bison/bin/bison" ] && return
  mkdir -p "$B/bison/build" && cd "$B/bison/build" && host "$BISON_DIR/configure" --prefix="$B/bison" --disable-nls CC=/usr/bin/cc CXX=/usr/bin/c++ && make -j"${JOBS:-4}" && make install
}
lemon() {
  [ -f "$B/lemon/lib/libemon.a" ] && return
  # (OpenROAD's own patch of it; of its two files the one that C++20 needs)
  rm -rf "$B/lemon"; mkdir -p "$B/lemon/include" "$B/lemon/lib" && cp -R "$LEMON_DIR/lemon" "$B/lemon/include/" && cd "$B/lemon/include" && sed '/^diff .*path\.h$/,$d' "$OPENROAD_DIR/third-party/lemon/patches/allocator-patch.patch" | patch -p1 &&
    printf '#define LEMON_VERSION "1.3.1"\n#define LEMON_HAVE_LONG_LONG 1\n#define LEMON_USE_PTHREAD 1\n' > lemon/config.h && emcc $flags -std=c++17 -w -Wno-register -I. -c lemon/base.cc -o ../lib/base.o && emcc $flags -std=c++17 -w -Wno-register -I. -c lemon/random.cc -o ../lib/random.o &&
    emar rcs ../lib/libemon.a ../lib/base.o ../lib/random.o
}
tcl() {
  [ -f "$B/tcl/lib/libtcl8.6.a" ] && return
  # what configure would try by running a program, which it cannot here
  mkdir -p "$B/tcl/build/as" && printf '#!/bin/sh\necho Linux\n' > "$B/tcl/build/as/uname" && chmod +x "$B/tcl/build/as/uname" && cd "$B/tcl/build" && PATH="$PWD/as:$PATH" tcl_cv_sys_version=Linux tcl_cv_strtod_buggy=ok tcl_cv_strstr_unbroken=ok tcl_cv_strtoul_unbroken=ok ac_cv_func_strtod=yes tcl_cv_type_64bit="long long" \
    emconfigure "$TCL_DIR/unix/configure" --prefix=/tcl --host=wasm32-unknown-emscripten --disable-shared --disable-load --enable-threads CFLAGS="$flags -ffile-prefix-map=$TCL_DIR=tcl" &&
    make -j"${JOBS:-4}" libtcl8.6.a && mkdir -p "$B/tcl/lib" "$B/tcl/include" && cp libtcl8.6.a "$B/tcl/lib" && cp "$TCL_DIR"/generic/tcl*.h "$B/tcl/include"
}
cudd() {
  [ -f "$B/cudd/lib/libcudd.a" ] && return
  # A host its old script knows, of the same word size. (Its makefile wants automake only when it is newer than what that made: it is not)
  mkdir -p "$B/cudd/build" && cd "$B/cudd/build" && emconfigure "$CUDD_DIR/configure" --prefix="$B/cudd" --host=i686-pc-linux-gnu --disable-shared CFLAGS="$flags -ffile-prefix-map=$CUDD_DIR=cudd" CXXFLAGS="$flags" &&
    make -j"${JOBS:-4}" ACLOCAL=: AUTOMAKE=: AUTOCONF=: AUTOHEADER=: cudd/libcudd.la && mkdir -p "$B/cudd/lib" "$B/cudd/include" && cp cudd/.libs/libcudd.a "$B/cudd/lib" && cp "$CUDD_DIR/cudd/cudd.h" "$B/cudd/include"
}
yaml() {
  [ -f "$B/yaml/lib/libyaml-cpp.a" ] && return
  emcmake cmake -G Ninja -S "$YAML_DIR" -B "$B/yaml/build" -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$B/yaml" -DCMAKE_POLICY_VERSION_MINIMUM=3.5 -DYAML_CPP_BUILD_TESTS=OFF -DYAML_CPP_BUILD_TOOLS=OFF -DYAML_CPP_BUILD_CONTRIB=OFF \
    -DCMAKE_CXX_FLAGS="$flags -include cstdint" && cmake --build "$B/yaml/build" -j"${JOBS:-4}" && cmake --install "$B/yaml/build"
}
for l in swig bison lemon tcl cudd yaml; do ( $l ) >"$B/log/$l.log" 2>&1 & eval "p_$l=$!"; done
failed=
for l in swig bison lemon tcl cudd yaml; do eval "wait \$p_$l" || failed="$failed $l"; done
[ -z "$failed" ] || { for l in $failed; do echo "== $l did not build ($B/log/$l.log)"; grep -i "error" "$B/log/$l.log" | tail -8 | cut -c1-300; done; exit 1; }
[ "${1:-}" = libraries ] && exit 0

# The headers that come from this computer's package manager, those alone
mkdir -p "$B/include"; ln -sfn "${SPDLOG_DIR:-/opt/homebrew/include}/spdlog" "$B/include/spdlog"; ln -sfn "${FMT_DIR:-/opt/homebrew/include}/fmt" "$B/include/fmt"; ln -sfn "${EIGEN_DIR:-/opt/homebrew/include/eigen3}" "$B/include/eigen3"
mkdir -p "$B/include/flex"; cp "${FLEX_HEADER:-$(dirname "$(xcrun -f flex 2>/dev/null || command -v flex)")/../include/FlexLexer.h}" "$B/include/flex/"
python3 web/openroad/prepare.py "$OPENROAD_DIR" "$B/source"
emcmake cmake -G Ninja -S "$B/source" -B "$B/openroad" -DCMAKE_PROJECT_TOP_LEVEL_INCLUDES="$PWD/web/openroad/deps.cmake" -DCMAKE_BUILD_TYPE=Release -DDEPS="$B" -DBOOST_DIR="$BOOST_DIR" \
  -DSWIG_EXECUTABLE="$B/swig/bin/swig" -DFLEX_INCLUDE_DIR="$B/include/flex" -DTCL_SCRIPTS="$TCL_DIR/library" -DCMAKE_POLICY_VERSION_MINIMUM=3.5 -DBISON_EXECUTABLE="$B/bison/bin/bison" >"$B/log/cmake.log" 2>&1 || { tail -30 "$B/log/cmake.log" | cut -c1-300; exit 1; }
cmake --build "$B/openroad" -j"${JOBS:-8}" -- ${KEEP_GOING:+-k 0}
! grep -q "$HOME" "$B/openroad/src/openroad.wasm" "$B/openroad/src/openroad.js" || { echo "a path of this computer is in the program"; exit 1; }
mkdir -p web/engine/openroad; cp "$B/openroad/src/openroad.js" "$B/openroad/src/openroad.wasm" web/openroad/flow.js web/openroad/merge.rb web/engine/openroad/
