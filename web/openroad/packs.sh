#!/bin/sh
# What the digital flow reads, packed for the page: OpenROAD-flow-scripts' own scripts, and of each platform its cells (layouts, outlines, timing, netlists) and settings.
# Not the memories and pads, whose layouts are ten times the rest.   ORFS=/path/to/OpenROAD-flow-scripts sh web/openroad/packs.sh
set -eu
: "${ORFS:?OpenROAD-flow-scripts}"
cd "$(dirname "$0")/../.."
packs=$PWD/web/engine/packs; mkdir -p "$packs"
rm -f "$packs/flow.zip"; (cd "$ORFS/flow" && find scripts platforms/common -type f \( -name '*.tcl' -o -name '*.script' -o -name '*.v' -o -name variables.json \) | sort | zip -q -9 -X "$packs/flow.zip" -@)
for kit in ihp-sg13g2 sky130hd; do
  t=$(mktemp -d); mkdir -p "$t/flow"
  # (a link among them is the file it leads to)
  (cd "$ORFS/flow/platforms/$kit" && find -L . -type f ! -path './drc/*' ! -path './lvs/*' ! -path './gds/*' ! -name 'RM_IHPSG13*' ! -name '*_io_*' ! -name '*_io.*' ! -name '*.lyp' ! -name '*.md' ! -name '*.py' ! -name '*_1p35V*' ! -name '*_1p65V*' ! -name '*_1p50V*' | tar cLf - -T -) | tar xf - -C "$t/flow"
  mkdir -p "$t/flow/gds"; cp -L "$ORFS/flow/platforms/$kit"/gds/*stdcell*.gds "$ORFS/flow/platforms/$kit"/gds/sky130_fd_sc_hd.gds "$t/flow/gds" 2>/dev/null || true
  rm -f "$packs/$kit-flow.zip"; (cd "$t" && zip -q -9 -X -r "$packs/$kit-flow.zip" flow); rm -r "$t"
done
ls -l "$packs"
