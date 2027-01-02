#!/bin/sh
# magic.exe, in MSYS2's UCRT64 shell (docs/windows.md): Magic's own source and makefiles, without its window (no X11, Tk or OpenGL), for the scripts that check and
# extract. Into build-magic-windows/magic: bin/magic.exe and lib/magic.   sh packaging/windows/magic/build.sh
set -eu
cd "$(dirname "$0")/../../.."
here=$PWD/packaging/windows/magic; B=$PWD/build-magic-windows; jobs=${JOBS:-$(nproc)}; version=8.3.722; commit=c0c9c8f4e1b47137ecb867df328c3bf1b181902c; u=${MSYS_PREFIX:-/ucrt64}
mkdir -p "$B"
if [ ! -f "$B/source/.fetched" ]; then
  rm -rf "$B/source"; git init -q "$B/source"; git -C "$B/source" remote add origin https://github.com/RTimothyEdwards/magic.git
  git -C "$B/source" fetch -q --depth 1 origin $commit && git -C "$B/source" checkout -q FETCH_HEAD
  /usr/bin/python3 "$here/paths.py" "$B/source"; touch "$B/source/.fetched"
fi
cd "$B/source"
if [ ! -f defs.mak ]; then
  CC=gcc CFLAGS="-O2 -std=gnu17 -I$(cygpath -m "$here")/posix -include $(cygpath -m "$here")/posix/posix.h -Werror=int-to-pointer-cast -Werror=pointer-to-int-cast" \
    ./configure --prefix=/magic --without-cairo --without-opengl --without-x --without-tk --with-tcl="$u/lib" --with-tclincls="$u/include" --with-tcllibs="$u/lib" --disable-readline >"$B/configure.log" 2>&1 || { tail -30 "$B/configure.log"; exit 1; }
fi
make database/database.h >/dev/null
bad=
for m in bplane calma cif cmwind commands database dbwind debug drc ext2sim ext2spice extflat extract garouter gcr graphics grouter irouter lef mzrouter netmenu plot plow resis router select sim tcltk textio tiles utils windows wiring; do
  make -C $m -k -j"$jobs" lib$m.o >"$B/$m.log" 2>&1 || bad="$bad $m"
done
[ -z "$bad" ] || { for m in $bad; do echo "== $m"; grep -E "error|Error" "$B/$m.log" | head -${ERRORS:-30}; done; exit 1; }
make techs >"$B/techs.log" 2>&1 || { tail -20 "$B/techs.log"; exit 1; }
make -C tcltk magic.tcl >/dev/null
to=$B/magic; rm -rf "$to"; mkdir -p "$to/bin" "$to/lib/magic/sys" "$to/lib/magic/tcl"
(cd "$here/.." && windres -i openvlsi.rc -o "$B/rc.o")
g++ -O2 -c "$here/../start.cpp" -o "$B/start.o"
gcc -O2 -I"$u/include" -c "$here/main.c" -o "$B/main.o"
g++ -static-libgcc -o "$to/bin/magic.exe" "$B/main.o" "$B/start.o" "$B/rc.o" */lib*.o $(ls "$u"/lib/libtclstub*.a | head -1) -ltcl86 -lz
strip "$to/bin/magic.exe"
for f in magic.tcl tools.tcl drcmgr.tcl cellmgr.tcl libmgr.tcl texthelper.tcl toolkit.tcl mazeroute.tcl strip_reflibs.tcl reorderLayers.tcl techbuilder.tcl readspice.tcl bsitools.tcl; do cp tcltk/$f "$to/lib/magic/tcl/"; done
make -C magic proto.magicrc >/dev/null
find . -name '*.tech' -path './scmos/*' -exec cp {} "$to/lib/magic/sys/" \;
cp scmos/mos.*style scmos/mos.*.cmap "$to/lib/magic/sys/"; cp windows/*.glyphs graphics/*.glyphs "$to/lib/magic/sys/"; cp magic/proto.magicrc "$to/lib/magic/sys/.magicrc"
cp LICENSE "$to/LICENSE.txt"; echo $version > "$to/VERSION"
