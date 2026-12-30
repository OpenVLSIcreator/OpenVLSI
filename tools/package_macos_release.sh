#!/bin/sh
# tools/package_macos_release.sh <build_dir> <version> [out_dir]
# Builds the self-contained OpenVLSI.app bundle, verifies zero external non-system
# dylib dependencies and ad-hoc code signature, and produces .dmg, .zip, and SHA256SUMS.txt.
set -eu

BUILD_DIR=$(cd "${1:-build}" && pwd)
VERSION=${2:-v0.1.0}
OUT_ARG=${3:-"$BUILD_DIR/release"}
mkdir -p "$OUT_ARG"
OUT_DIR=$(cd "$OUT_ARG" && pwd)
REPO_ROOT=$(cd "$(dirname "$0")/.." && pwd)
ARCH=$(uname -m)
STAGE="$BUILD_DIR/release_stage"
APP="$BUILD_DIR/deploy/OpenVLSI.app"
BASE="OpenVLSI-${VERSION}-macos-${ARCH}"

echo "=== Building self-contained OpenVLSI.app bundle ==="
cmake --build "$BUILD_DIR" --target bundle

echo "=== Verifying zero external non-system library links ==="
LEAKS=0
find "$APP" -type f | while read -r f; do
    file -b "$f" | grep -q '^Mach-O' || continue
    own=$(otool -D "$f" 2>/dev/null | sed -n 2p || true)
    bad=$(otool -L "$f" 2>/dev/null | awk 'NR > 1 { print $1 }' | grep -vE '^(/System/|/usr/lib/|@)' | grep -vxF "$own" || true)
    if [ -n "$bad" ]; then
        echo "ERROR: external dependency in $f:" >&2
        echo "$bad" >&2
        exit 1
    fi
done

echo "=== Verifying ad-hoc code signature ==="
codesign --verify --deep --strict --verbose=2 "$APP"

echo "=== Staging release directory ==="
rm -rf "$STAGE" "$OUT_DIR"
mkdir -p "$STAGE" "$OUT_DIR"
cp -R "$APP" "$STAGE/OpenVLSI.app"
cp "$REPO_ROOT/tools/openvlsi.py" "$STAGE/openvlsi.py"
cp "$REPO_ROOT/scripts/setup_eda_tools.sh" "$STAGE/setup_eda_tools.sh"
chmod +x "$STAGE/setup_eda_tools.sh"

cat > "$STAGE/INSTALL.txt" <<'EOF'
OpenVLSI for macOS (Apple Silicon)
==================================

1. Drag OpenVLSI.app into your Applications folder.

2. First launch (ad-hoc signed open-source build):
   macOS Gatekeeper blocks unsigned/ad-hoc downloaded apps on first open.
   Run this command in Terminal once after copying to /Applications:

     xattr -dr com.apple.quarantine /Applications/OpenVLSI.app

   Then open OpenVLSI.app normally.

3. Bundled CLI tools inside OpenVLSI.app/Contents/MacOS/:
   - OpenVLSI       : Desktop GUI (analog, digital, mixed-signal, 3D/EM, physics, SI)
   - treespice      : TreeSPICE circuit simulator CLI
   - openvlsi-mcp   : Model Context Protocol (MCP) stdio server

   Example MCP command:
     /Applications/OpenVLSI.app/Contents/MacOS/openvlsi-mcp --workspace ~/designs/openvlsi.libs

   Python client (openvlsi.py included in this archive):
     OPENVLSI_MCP=/Applications/OpenVLSI.app/Contents/MacOS/openvlsi-mcp python3 -c "import openvlsi; ..."

4. Optional external digital RTL-to-GDSII tools (Yosys, OpenROAD, KLayout, Verilator, Icarus):
   Analog schematic capture, TreeSPICE simulation, layout editing, 3D/EM, and Academy work out of the box.
   To enable the full RTL-to-GDSII and KLayout DRC/LVS flows, run:

     bash setup_eda_tools.sh

Source and documentation: https://github.com/OpenVLSIcreator/OpenVLSI
EOF

echo "=== Creating ZIP archive ==="
(cd "$STAGE" && ditto -c -k --sequesterRsrc --keepParent OpenVLSI.app "$OUT_DIR/${BASE}.zip")

echo "=== Creating DMG image ==="
ln -s /Applications "$STAGE/Applications"
hdiutil create -volname "OpenVLSI ${VERSION}" -srcfolder "$STAGE" -ov -format UDZO "$OUT_DIR/${BASE}.dmg"

echo "=== Computing SHA256SUMS ==="
(cd "$OUT_DIR" && shasum -a 256 "${BASE}.dmg" "${BASE}.zip" > SHA256SUMS.txt)
ls -lh "$OUT_DIR"
cat "$OUT_DIR/SHA256SUMS.txt"
