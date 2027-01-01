#!/bin/sh
# What the digital flow reads, packed for the page: OpenROAD-flow-scripts' own scripts, and of each platform its cells (layouts, outlines, timing, netlists) and settings.
# and the cells' Verilog models, for a test of the routed netlist (IHP_VERILOG: a folder with IHP-Open-PDK's sg13g2_stdcell.v and sg13g2_udp.v).
# Not the memories and pads, whose layouts are ten times the rest.   ORFS=/path/to/OpenROAD-flow-scripts sh web/openroad/packs.sh
set -eu
: "${ORFS:?OpenROAD-flow-scripts}"
cd "$(dirname "$0")/../.."
packs=$PWD/web/engine/packs; mkdir -p "$packs"
rm -f "$packs/flow.zip"; (cd "$ORFS/flow" && find scripts platforms/common -type f \( -name '*.tcl' -o -name '*.script' -o -name '*.v' -o -name variables.json \) | sort | zip -q -9 -X "$packs/flow.zip" -@)
for kit in ihp-sg13g2 sky130hd; do
  t=$(mktemp -d); mkdir -p "$t/flow"
  # (a link among them is the file it leads to)
  (cd "$ORFS/flow/platforms/$kit" && find -L . -type f ! -path './drc/*' ! -path './lvs/*' ! -path './gds/*' ! -name 'RM_IHPSG13*' ! -name '*_io_*' ! -name '*_io.*' ! -name '*.md' ! -name '*.py' ! -name '*_1p35V*' ! -name '*_1p65V*' ! -name '*_1p50V*' | tar cLf - -T -) | tar xf - -C "$t/flow"
  mkdir -p "$t/flow/gds"; cp -L "$ORFS/flow/platforms/$kit"/gds/*stdcell*.gds "$ORFS/flow/platforms/$kit"/gds/sky130_fd_sc_hd.gds "$t/flow/gds" 2>/dev/null || true
  # (under home/: where the process's kit looks for them, kits/ihp-sg13g2/kit.json cell_verilog)
  mkdir -p "$t/home/eda/ihp-verilog"; [ $kit != ihp-sg13g2 ] || cp "${IHP_VERILOG:-$HOME/eda/ihp-verilog}"/sg13g2_stdcell.v "${IHP_VERILOG:-$HOME/eda/ihp-verilog}"/sg13g2_udp.v "$t/home/eda/ihp-verilog"
  # IHP's fill, as it publishes it (ihp-sg13g2/libs.tech/klayout/tech/macros)
  [ $kit != ihp-sg13g2 ] || { mkdir -p "$t/home/eda/ihp-fill"; cp "${IHP_FILL:-$HOME/eda/ihp-fill}"/sg13g2_filler_*.lym "$t/home/eda/ihp-fill"; }
  rm -f "$packs/$kit-flow.zip"; (cd "$t" && zip -q -9 -X -r "$packs/$kit-flow.zip" flow home); rm -r "$t"
done
ls -l "$packs"
