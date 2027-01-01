#!/bin/sh
# Yosys and OpenROAD as WebAssembly, for the way from Verilog to a layout in the browser: what they are built with first (Tcl, CUDD, yaml-cpp and LEMON; SWIG
# and Bison for this computer), then each, into web/engine. Needs the sources of each and the Emscripten of web/core/build.sh (EMSDK_ENV); half an hour, once.
#   OPENROAD_DIR=... TCL_DIR=.../tcl8.6.16 CUDD_DIR=... YAML_DIR=... SWIG_DIR=... YOSYS_DIR=.../yosys-0.70 BISON_DIR=... LEMON_DIR=... BOOST_DIR=... EIGEN_DIR=... SPDLOG_DIR=... sh web/openroad/build.sh
set -eu
: "${OPENROAD_DIR:?OpenROAD\'s source, github.com/The-OpenROAD-Project/OpenROAD, with its submodules}" "${TCL_DIR:?Tcl 8.6}" "${CUDD_DIR:?CUDD 3.0.0}" "${YAML_DIR:?yaml-cpp 0.8.0}" "${SWIG_DIR:?SWIG 4.3}" "${BOOST_DIR:?Boost 1.89}" "${BISON_DIR:?Bison 3.8.2}" "${LEMON_DIR:?LEMON 1.3.1}" "${YOSYS_DIR:?Yosys 0.70, its release\'s yosys.tar.gz, with ABC}"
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

mkdir -p "$B/include/flex"; cp "${FLEX_HEADER:-$(dirname "$(xcrun -f flex 2>/dev/null || command -v flex)")/../include/FlexLexer.h}" "$B/include/flex/"
# Yosys, with its optimizer (ABC) in it, and of its data what is no maker's of FPGAs
mkdir -p "$B/pc" "$B/yosys" "$B/share"
printf 'Name: tcl\nDescription: Tcl\nVersion: 8.6.16\nCflags: -I%s\nLibs: %s\n' "$B/tcl/include" "-L$B/tcl/lib -ltcl8.6" > "$B/pc/tcl.pc"
printf 'Name: zlib\nDescription: zlib\nVersion: 1.3\nCflags: -sUSE_ZLIB=1\nLibs: -sUSE_ZLIB=1\n' > "$B/pc/zlib.pc"
rm -rf "$B/share"; mkdir -p "$B/share"; cp "$YOSYS_DIR"/techlibs/common/*.v "$B/share"; cp -R "$YOSYS_DIR/techlibs/common/choices" "$B/share/"
em++ $flags -std=c++20 -I"$B/tcl/include" -c web/openroad/yosys.cpp -o "$B/yosys-page.o"
# (from a copy, where its lexer's sizes are those of the flex here: Apple's are size_t)
mkdir -p "$B/yosys-source"; rsync -a --exclude='/tests/[!u]*' --exclude=/docs --exclude=verilog_lexer.h --exclude=YosysVersion.cmake "$YOSYS_DIR/" "$B/yosys-source/"
size=$(grep -q 'LexerInput( char\* buf, size_t' "$B/include/flex/FlexLexer.h" && echo size_t || echo int)
sed "s/int LexerInput(char\* buf, int max_size)/$size LexerInput(char* buf, $size max_size)/" "$YOSYS_DIR/frontends/verilog/verilog_lexer.h" > "$B/verilog_lexer.h"
# (its banner names the compiler by its path on the computer that built it)
grep -v 'APPEND YOSYS_BUILD_INFO " ${CMAKE_CXX_COMPILER}")' "$YOSYS_DIR/cmake/YosysVersion.cmake" > "$B/YosysVersion.cmake"
cmp -s "$B/YosysVersion.cmake" "$B/yosys-source/cmake/YosysVersion.cmake" || cp "$B/YosysVersion.cmake" "$B/yosys-source/cmake/YosysVersion.cmake"
cmp -s "$B/verilog_lexer.h" "$B/yosys-source/frontends/verilog/verilog_lexer.h" || cp "$B/verilog_lexer.h" "$B/yosys-source/frontends/verilog/verilog_lexer.h"
PKG_CONFIG_PATH="$B/pc" GIT_CEILING_DIRECTORIES="$B" PATH="$B/bison/bin:$PATH" emcmake cmake -G Ninja -S "$B/yosys-source" -B "$B/yosys" -DCMAKE_BUILD_TYPE=MinSizeRel -DYOSYS_ENABLE_HOMEBREW=OFF -DYOSYS_WITHOUT_SLANG=ON -DYOSYS_WITHOUT_LIBFFI=ON -DYOSYS_WITHOUT_READLINE=ON \
  -DYOSYS_WITHOUT_EDITLINE=ON -DYOSYS_DISABLE_THREADS=ON -DYOSYS_ENABLE_UNIT_TESTS=OFF -DCMAKE_FIND_ROOT_PATH_MODE_LIBRARY=BOTH -DYOSYS_ABC_EXECUTABLE=INTEGRATED-NOTFOUND -DBISON_EXECUTABLE="$B/bison/bin/bison" -DFLEX_INCLUDE_DIR="$B/include/flex" -DCMAKE_C_FLAGS="$flags -ffile-prefix-map=$B=yosys" -DCMAKE_CXX_FLAGS="$flags -w -I$PWD/web/openroad/stand-ins -ffile-prefix-map=$B=yosys" \
  -DCMAKE_EXE_LINKER_FLAGS="$flags $B/yosys-page.o -Wl,--wrap=Tcl_Init -Wl,--error-limit=0 -sUSE_ZLIB=1 -sMODULARIZE=1 -sEXPORT_NAME=createYosys -sENVIRONMENT=worker,node -sFORCE_FILESYSTEM=1 -lproxyfs.js -sEXPORTED_RUNTIME_METHODS=FS,PROXYFS,ENV,callMain -sINVOKE_RUN=0 -sEXIT_RUNTIME=1 -sALLOW_MEMORY_GROWTH=1 -sMAXIMUM_MEMORY=4GB -sINITIAL_MEMORY=64MB -sSTACK_SIZE=16MB --embed-file $TCL_DIR/library@/tcl8.6 --embed-file $B/share@/share" >"$B/log/yosys-cmake.log" 2>&1 || { tail -30 "$B/log/yosys-cmake.log" | cut -c1-300; exit 1; }
cmake --build "$B/yosys" --target yosys -j"${JOBS:-8}" -- ${KEEP_GOING:+-k 0}
[ "${1:-}" = yosys ] && exit 0

# The headers that come from this computer's package manager, those alone
mkdir -p "$B/include"; ln -sfn "${SPDLOG_DIR:-/opt/homebrew/include}/spdlog" "$B/include/spdlog"; ln -sfn "${FMT_DIR:-/opt/homebrew/include}/fmt" "$B/include/fmt"; ln -sfn "${EIGEN_DIR:-/opt/homebrew/include/eigen3}" "$B/include/eigen3"
python3 web/openroad/prepare.py "$OPENROAD_DIR" "$B/source"
emcmake cmake -G Ninja -S "$B/source" -B "$B/openroad" -DCMAKE_PROJECT_TOP_LEVEL_INCLUDES="$PWD/web/openroad/deps.cmake" -DCMAKE_BUILD_TYPE=Release -DDEPS="$B" -DBOOST_DIR="$BOOST_DIR" \
  -DSWIG_EXECUTABLE="$B/swig/bin/swig" -DFLEX_INCLUDE_DIR="$B/include/flex" -DTCL_SCRIPTS="$TCL_DIR/library" -DCMAKE_POLICY_VERSION_MINIMUM=3.5 -DBISON_EXECUTABLE="$B/bison/bin/bison" >"$B/log/cmake.log" 2>&1 || { tail -30 "$B/log/cmake.log" | cut -c1-300; exit 1; }
cmake --build "$B/openroad" -j"${JOBS:-8}" -- ${KEEP_GOING:+-k 0}
! grep -q "$HOME" "$B/openroad/src/openroad.wasm" "$B/openroad/src/openroad.js" "$B/yosys/yosys.wasm" "$B/yosys/yosys.js" || { echo "a path of this computer is in the program"; exit 1; }
mkdir -p web/engine/openroad; cp "$B/yosys/yosys.js" "$B/yosys/yosys.wasm" "$B/openroad/src/openroad.js" "$B/openroad/src/openroad.wasm" web/openroad/flow.js web/openroad/merge.rb web/openroad/macros.tcl web/openroad/thread.js web/engine/openroad/
# as they are stored and fetched, a quarter of the size: the page unpacks them (a free Vercel plan takes 100 MB of site)
gzip -9nf web/engine/openroad/openroad.wasm web/engine/openroad/yosys.wasm
