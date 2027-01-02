#!/bin/sh
# openroad.exe, in MSYS2's UCRT64 shell (docs/windows.md): CUDD and LEMON first, which MSYS2 has no packages of, then OpenROAD at the version the flow's scripts are of.
# Into build-openroad-windows/made/src (not openroad: to Windows that is OpenROAD, the source beside it).   sh packaging/windows/openroad/build.sh
set -eu
cd "$(dirname "$0")/../../.."
here=$PWD/packaging/windows/openroad; B=$PWD/build-openroad-windows; mkdir -p "$B"; jobs=${JOBS:-$(nproc)}
commit=bfac0546a502f30db57e92d801f1eecea86e38ab
fetch() {  # <folder> <address> <tag or commit>
  [ -d "$B/$1/.git" ] || { git init -q "$B/$1" && git -C "$B/$1" remote add origin "$2"; }
  [ -f "$B/$1/.fetched" ] || { git -C "$B/$1" fetch -q --depth 1 origin "$3" && git -C "$B/$1" checkout -q FETCH_HEAD && touch "$B/$1/.fetched"; }
}
fetch OpenROAD https://github.com/The-OpenROAD-Project/OpenROAD.git $commit
[ -f "$B/OpenROAD/src/sta/CMakeLists.txt" ] || git -C "$B/OpenROAD" submodule update -q --init --depth 1 src/sta
fetch cudd-source https://github.com/The-OpenROAD-Project/cudd.git refs/tags/3.0.0
fetch lemon-source https://github.com/The-OpenROAD-Project/lemon-graph.git refs/tags/1.3.1
if [ ! -f "$B/cudd/lib/libcudd.a" ]; then
  (cd "$B/cudd-source" && autoreconf -fi && ./configure --build=x86_64-w64-mingw32 --prefix="$B/cudd" --disable-shared CFLAGS="-O2 -w -std=gnu17" && make -j"$jobs" cudd/libcudd.la &&
    mkdir -p "$B/cudd/lib" "$B/cudd/include" && cp cudd/.libs/libcudd.a "$B/cudd/lib" && cp cudd/cudd.h "$B/cudd/include") >"$B/cudd.log" 2>&1 || { tail -40 "$B/cudd.log"; exit 1; }
fi
if [ ! -f "$B/lemon/lib/libemon.a" ]; then
  # (its project's copy, which has C++20's allocators already)
  (mkdir -p "$B/lemon/include" "$B/lemon/lib" && cp -R "$B/lemon-source/lemon" "$B/lemon/include/" && cd "$B/lemon/include" &&
    printf '#define LEMON_VERSION "1.3.1"\n#define LEMON_HAVE_LONG_LONG 1\n#define LEMON_USE_PTHREAD 1\n' > lemon/config.h &&
    for f in base random; do g++ -O2 -std=c++17 -w -DWIN32 -I. -c lemon/$f.cc -o ../lib/$f.o; done && if [ -f lemon/bits/windows.cc ]; then g++ -O2 -std=c++17 -w -DWIN32 -I. -c lemon/bits/windows.cc -o ../lib/windows.o; fi &&
    ar rcs ../lib/libemon.a ../lib/*.o) >"$B/lemon.log" 2>&1 || { tail -40 "$B/lemon.log"; exit 1; }
fi
mkdir -p "$B/flex"; cp /usr/include/FlexLexer.h "$B/flex/"  # (the shell's flex, whose header Windows' compiler does not look for)
/usr/bin/python3 web/openroad/prepare.py "$B/OpenROAD" "$B/source" "$here"
cmake -G Ninja -S "$B/source" -B "$B/made" -DCMAKE_BUILD_TYPE=Release -DCMAKE_PROJECT_TOP_LEVEL_INCLUDES="$here/deps.cmake" -DFLEX_INCLUDE_DIR="$B/flex" -DDEPS="$B" -DHERE="$here" -DVERSION_TEXT="$(echo $commit | cut -c1-10)-windows" -DCMAKE_POLICY_VERSION_MINIMUM=3.5 \
  ${CCACHE_DIR:+-DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache}
cmake --build "$B/made" --target openroad -j"$jobs" -- ${KEEP_GOING:+-k 0}
