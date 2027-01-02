#!/bin/sh
# The installer and the portable zip for Windows, in MSYS2's UCRT64 shell after a build (docs/windows.md): sh tools/package_windows.sh <build> <version> [<folder of chip tools>]
# The third is what goes in as eda/ (packaging/windows/tools.sh makes it); without it the app runs, and looks for the chip tools on the computer.
set -eu
cd "$(dirname "$0")/.."
build=$1; version=$2; tools=${3:-}; out=$build/release; name=OpenVLSI-$version-windows-x86_64; stage=$out/$name
rm -rf "$stage"; mkdir -p "$stage/bin" "$stage/lib" "$stage/licenses"
cp "$build/OpenVLSI.exe" "$build/openvlsi-mcp.exe" "$build/openvlsi-flow.exe" "$build/treespice.exe" tools/openvlsi.py "$stage/bin/"
cp LICENSE "$stage/LICENSE.txt"; cp NOTICE "$stage/NOTICE.txt"
strip "$stage"/bin/*.exe
deploy=$(command -v windeployqt6 || command -v windeployqt-qt6 || command -v windeployqt)
"$deploy" --release --no-translations --no-compiler-runtime "$stage/bin/OpenVLSI.exe"
sh packaging/windows/libraries.sh "$stage/bin"
cp -r "$(dirname "$(find /ucrt64/lib -name init.tcl | head -1)")" "$stage/lib/"
[ -z "$tools" ] || cp -r "$tools" "$stage/eda"
# the licenses of the packages whose files these are
find "$stage" -name '*.dll' -exec basename {} \; | sort -u | while read -r f; do pacman -Qqo "/ucrt64/bin/$f" 2>/dev/null || true; done | sort -u | sed 's/mingw-w64-ucrt-x86_64-//' | while read -r p; do
  [ -d "/ucrt64/share/licenses/$p" ] && cp -r "/ucrt64/share/licenses/$p" "$stage/licenses/" || echo "no license file of $p"
done
rm -f "$out/$name.zip" "$out/$name-setup.exe"
(cd "$out" && zip -q -9 -r "$name.zip" "$name")
(cd packaging/windows && makensis -V2 -DVERSION="$version" -DSTAGE="$(cygpath -w "$OLDPWD/$stage")" -DOUT="$(cygpath -w "$OLDPWD/$out/$name-setup.exe")" openvlsi.nsi)
(cd "$out" && sha256sum "$name-setup.exe" "$name.zip" | sed 's/ \*/  /' > SHA256SUMS-windows.txt; ls -l "$name"*.exe "$name.zip"; cat SHA256SUMS-windows.txt)
