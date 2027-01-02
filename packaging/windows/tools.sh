#!/bin/sh
# The chip tools that go with OpenVLSI on Windows, as one folder (the installer's eda): OpenROAD (openroad/build.sh), Magic (magic/build.sh), Yosys and Icarus Verilog of MSYS2, KLayout without
# what only its window needs, and OpenROAD-flow-scripts with two open processes, SkyWater 130 and IHP SG13G2.   sh packaging/windows/tools.sh <openroad.exe> <folder>
set -eu
cd "$(dirname "$0")/../.."
openroad=$1; to=$2; get=$PWD/build-openroad-windows/get; mkdir -p "$get" "$to/bin" "$to/lib" "$to/share" "$to/licenses"
u=/ucrt64
cp "$openroad" "$to/bin/openroad.exe"
cp $u/bin/yosys.exe $u/bin/iverilog.exe $u/bin/vvp.exe "$to/bin/"
for f in yosys-abc.exe yosys-smtbmc yosys-smtbmc.exe; do [ ! -f $u/bin/$f ] || cp $u/bin/$f "$to/bin/"; done
cp -r $u/lib/ivl "$to/lib/"; cp -r $u/share/yosys "$to/share/"
cp -r "$(dirname "$(find $u/lib -name init.tcl | head -1)")" "$to/lib/"
strip "$to/bin/openroad.exe"
cp build-magic-windows/magic/bin/magic.exe "$to/bin/"; cp -r build-magic-windows/magic/lib/magic "$to/lib/"; cp build-magic-windows/magic/LICENSE.txt "$to/licenses/Magic.txt"  # (magic/build.sh)
sh packaging/windows/libraries.sh "$to/bin"
find "$to/lib/ivl" -name '*.exe' -o -name '*.dll' -o -name '*.vpi' -o -name '*.tgt' | xargs ldd 2>/dev/null | awk '$3 ~ /^\/ucrt64\// {print $3}' | sort -u | while read -r f; do [ -f "$to/bin/$(basename "$f")" ] || cp "$f" "$to/bin/"; done
# KLayout, as its project builds it
v=0.30.12; k=klayout-$v-win64-ucrt
[ -f "$get/$k.zip" ] || curl -fsSL -o "$get/$k.zip" "https://www.klayout.org/downloads/Windows/$k.zip"
rm -rf "$get/k"; mkdir "$get/k"; unzip -q "$get/$k.zip" -d "$get/k"
rm -rf "$to/klayout"; mv "$get"/k/* "$to/klayout"
[ -f "$to/klayout/klayout.exe" ] || cp "$to/klayout/klayout_app.exe" "$to/klayout/klayout.exe"  # (by the name that other programs start it)
du -a "$to/klayout" | sort -rn | head -40
# The flow's scripts and processes, at the version OpenROAD is of
orfs=8b5e62fbba91fda9680d117caf05373fac9dbd44
if [ ! -d "$get/orfs/flow/platforms" ]; then
  git init -q "$get/orfs"; git -C "$get/orfs" remote add origin https://github.com/The-OpenROAD-Project/OpenROAD-flow-scripts.git 2>/dev/null || true
  git -C "$get/orfs" sparse-checkout set --no-cone /LICENSE /flow/Makefile /flow/scripts/ /flow/util/ /flow/platforms/common/ /flow/platforms/ihp-sg13g2/ /flow/platforms/sky130hd/ /flow/platforms/sky130hs/rcx_patterns.rules
  git -C "$get/orfs" -c core.symlinks=false fetch -q --depth 1 --filter=blob:none origin $orfs && git -C "$get/orfs" -c core.symlinks=false checkout -q FETCH_HEAD
fi
mkdir -p "$to/orfs"; (cd "$get/orfs" && tar cf - --exclude=.git .) | tar xf - -C "$to/orfs"
# a link, which Windows has none of, came as a file with the other's name: that other in its place
git -C "$get/orfs" ls-files -s | awk '$1 == "120000" {print $4}' | while read -r f; do [ -f "$to/orfs/$f" ] && target=$(cat "$to/orfs/$f") && [ -e "$to/orfs/$(dirname "$f")/$target" ] && { rm "$to/orfs/$f"; cp -r "$to/orfs/$(dirname "$f")/$target" "$to/orfs/$f"; } || echo "left a link: $f"; done
# IHP's cells for a test of the routed netlist, and its fill (kits/ihp-sg13g2/kit.json names them)
mkdir -p "$to/ihp-verilog" "$to/ihp-fill"; ihp=https://raw.githubusercontent.com/IHP-GmbH/IHP-Open-PDK/main/ihp-sg13g2
for f in sg13g2_stdcell.v sg13g2_udp.v; do curl -fsSL -o "$to/ihp-verilog/$f" "$ihp/libs.ref/sg13g2_stdcell/verilog/$f"; done
grep -oE 'sg13g2_filler_[A-Za-z0-9_]+\.lym' kits/ihp-sg13g2/kit.json | sort -u | while read -r f; do curl -fsSL -o "$to/ihp-fill/$f" "$ihp/libs.tech/klayout/tech/macros/$f"; done
# whose these are
for p in yosys iverilog tcl gcc-libs boost abseil-cpp spdlog fmt yaml-cpp zlib readline libffi; do [ ! -d "$u/share/licenses/$p" ] || cp -r "$u/share/licenses/$p" "$to/licenses/"; done
cp build-openroad-windows/OpenROAD/LICENSE "$to/licenses/OpenROAD.txt"; cp build-openroad-windows/OpenROAD/src/sta/LICENSE "$to/licenses/OpenSTA.txt" 2>/dev/null || true
cat > "$to/SOURCES.txt" <<END
The chip tools that go with OpenVLSI are programs of their own, each under its own license, and OpenVLSI starts them. Their sources:
OpenROAD with OpenSTA (BSD 3-Clause; GNU GPL 3): github.com/The-OpenROAD-Project/OpenROAD at bfac0546a502f30db57e92d801f1eecea86e38ab, built by packaging/windows/openroad in OpenVLSI's source
Magic (its own license, in licenses): github.com/RTimothyEdwards/magic at c0c9c8f4e1b47137ecb867df328c3bf1b181902c, built by packaging/windows/magic in OpenVLSI's source
Yosys (ISC), Icarus Verilog (GNU GPL 2 or later), Tcl and the libraries beside them: as MSYS2 packages them, packages.msys2.org, whose recipes name each source
KLayout $v (GNU GPL 3): github.com/KLayout/klayout/tree/v$v, as its project builds it, www.klayout.org
OpenROAD-flow-scripts with SkyWater 130 and IHP SG13G2 (BSD 3-Clause; Apache 2.0): github.com/The-OpenROAD-Project/OpenROAD-flow-scripts at $orfs; github.com/IHP-GmbH/IHP-Open-PDK
END
du -sh "$to" "$to"/*
