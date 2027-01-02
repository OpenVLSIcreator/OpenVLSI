#!/usr/bin/env bash
# tools/package_linux_appimage.sh <build_dir> <version> [out_dir]
# Packages OpenVLSI, openvlsi-mcp, and treespice into a self-contained Linux x86_64
# AppImage (via linuxdeploy + linuxdeploy-plugin-qt when available) and portable .tar.gz,
# plus SHA256SUMS-linux.txt.
set -euo pipefail

BUILD_DIR=$(cd "${1:-build}" && pwd)
VERSION=${2:-v0.1.2}
OUT_ARG=${3:-"$BUILD_DIR/release"}
mkdir -p "$OUT_ARG"
OUT_DIR=$(cd "$OUT_ARG" && pwd)
REPO_ROOT=$(cd "$(dirname "$0")/.." && pwd)
ARCH=$(uname -m)
BASE="OpenVLSI-${VERSION}-linux-${ARCH}"
APPDIR="$BUILD_DIR/AppDir"
STAGE="$BUILD_DIR/linux_stage/${BASE}"

echo "=== Staging Linux AppDir ==="
rm -rf "$APPDIR" "$STAGE"
mkdir -p "$APPDIR/usr/bin" "$APPDIR/usr/share/applications" "$APPDIR/usr/share/icons/hicolor/scalable/apps"

cp "$BUILD_DIR/OpenVLSI" "$APPDIR/usr/bin/OpenVLSI"
cp "$BUILD_DIR/openvlsi-mcp" "$APPDIR/usr/bin/openvlsi-mcp"
cp "$BUILD_DIR/treespice" "$APPDIR/usr/bin/treespice"
chmod +x "$APPDIR/usr/bin/OpenVLSI" "$APPDIR/usr/bin/openvlsi-mcp" "$APPDIR/usr/bin/treespice"

cp "$REPO_ROOT/tools/openvlsi.py" "$APPDIR/usr/bin/openvlsi.py"
cp "$REPO_ROOT/scripts/setup_eda_tools.sh" "$APPDIR/usr/bin/setup_eda_tools.sh"
chmod +x "$APPDIR/usr/bin/setup_eda_tools.sh"

cat > "$APPDIR/usr/share/applications/org.openvlsi.OpenVLSI.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=OpenVLSI
Comment=Open-source desktop VLSI CAD environment with TreeSPICE
Exec=OpenVLSI
Icon=openvlsi
Categories=Development;Engineering;Electronics;
Terminal=false
EOF

cat > "$APPDIR/usr/share/icons/hicolor/scalable/apps/openvlsi.svg" <<'EOF'
<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 128 128">
  <rect x="8" y="8" width="112" height="112" rx="20" fill="#182032"/>
  <rect x="28" y="28" width="72" height="72" rx="8" fill="none" stroke="#4cc9f0" stroke-width="6"/>
  <path d="M44 44h40v40H44z" fill="#4cc9f0" opacity="0.2"/>
  <path d="M20 44h8M20 64h8M20 84h8M100 44h8M100 64h8M100 84h8M44 20v8M64 20v8M84 20v8M44 100v8M64 100v8M84 100v8" stroke="#90e0ef" stroke-width="5" stroke-linecap="round"/>
  <circle cx="64" cy="64" r="10" fill="#f77f00"/>
</svg>
EOF

echo "=== Building AppImage with linuxdeploy ==="
TOOLS_CACHE="$BUILD_DIR/linuxdeploy_cache"
mkdir -p "$TOOLS_CACHE"
LD_BIN="$TOOLS_CACHE/linuxdeploy-${ARCH}.AppImage"
LD_QT="$TOOLS_CACHE/linuxdeploy-plugin-qt-${ARCH}.AppImage"

if [ ! -x "$LD_BIN" ]; then
    curl -fsSL -o "$LD_BIN" "https://github.com/linuxdeploy/linuxdeploy/releases/download/continuous/linuxdeploy-${ARCH}.AppImage"
    chmod +x "$LD_BIN"
fi
if [ ! -x "$LD_QT" ]; then
    curl -fsSL -o "$LD_QT" "https://github.com/linuxdeploy/linuxdeploy-plugin-qt/releases/download/continuous/linuxdeploy-plugin-qt-${ARCH}.AppImage"
    chmod +x "$LD_QT"
fi

QMAKE_BIN="${QMAKE:-}"
if [ -z "$QMAKE_BIN" ] && [ -n "${QT_ROOT_DIR:-}" ]; then
    QMAKE_BIN=$(find "$QT_ROOT_DIR/bin" -maxdepth 1 \( -name 'qmake6' -o -name 'qmake' \) 2>/dev/null | head -n 1 || true)
fi
if [ -z "$QMAKE_BIN" ]; then
    QMAKE_BIN=$(command -v qmake6 || command -v qmake || find /usr/lib/qt6/bin /usr/bin -maxdepth 1 -name 'qmake*' 2>/dev/null | head -n 1 || true)
fi
export QMAKE="$QMAKE_BIN"
export APPIMAGE_EXTRACT_AND_RUN=1
QT_PLUGINS_DIR=$("$QMAKE" -query QT_INSTALL_PLUGINS 2>/dev/null || true)
PLUGINS=""
for p in svg platforms xcbglintegrations wayland-graphics-integration-client; do
    if [ -z "$QT_PLUGINS_DIR" ] || [ -d "$QT_PLUGINS_DIR/$p" ]; then
        PLUGINS="${PLUGINS:+${PLUGINS};}${p}"
    fi
done
export EXTRA_QT_PLUGINS="${PLUGINS:-svg;platforms;xcbglintegrations}"
export OUTPUT="$OUT_DIR/${BASE}.AppImage"

"$LD_BIN" \
    --appdir "$APPDIR" \
    --desktop-file "$APPDIR/usr/share/applications/org.openvlsi.OpenVLSI.desktop" \
    --icon-file "$APPDIR/usr/share/icons/hicolor/scalable/apps/openvlsi.svg" \
    --executable "$APPDIR/usr/bin/OpenVLSI" \
    --executable "$APPDIR/usr/bin/openvlsi-mcp" \
    --executable "$APPDIR/usr/bin/treespice" \
    --plugin qt \
    --output appimage

echo "=== Creating portable tarball alongside AppImage ==="
mkdir -p "$STAGE"
cp -a "$APPDIR/usr/." "$STAGE/"
cat > "$STAGE/INSTALL.txt" <<'EOF'
OpenVLSI for Linux (x86_64)
===========================

1. AppImage (recommended):
   chmod +x OpenVLSI-*-linux-x86_64.AppImage
   ./OpenVLSI-*-linux-x86_64.AppImage

   If FUSE2 is not installed on your distro:
   ./OpenVLSI-*-linux-x86_64.AppImage --appimage-extract-and-run

2. Bundled CLI tools:
   - bin/OpenVLSI       : Desktop GUI (analog, digital, mixed-signal, 3D/EM, physics, SI)
   - bin/treespice      : TreeSPICE circuit simulator CLI
   - bin/openvlsi-mcp   : Model Context Protocol (MCP) stdio server
   - bin/openvlsi.py    : Python client

3. Optional external digital RTL-to-GDSII tools (Yosys, OpenROAD, KLayout, Verilator, Icarus):
   Analog schematic capture, TreeSPICE simulation, layout editing, 3D/EM, and Academy work out of the box.
   To install external digital RTL-to-GDSII and DRC/LVS tools, run:
     bash bin/setup_eda_tools.sh

Source and documentation: https://github.com/OpenVLSIcreator/OpenVLSI
EOF

(cd "$(dirname "$STAGE")" && tar -czf "$OUT_DIR/${BASE}.tar.gz" "$(basename "$STAGE")")

echo "=== Computing Linux SHA256SUMS ==="
(cd "$OUT_DIR" && sha256sum "${BASE}.AppImage" "${BASE}.tar.gz" > SHA256SUMS-linux.txt)
ls -lh "$OUT_DIR"
cat "$OUT_DIR/SHA256SUMS-linux.txt"
