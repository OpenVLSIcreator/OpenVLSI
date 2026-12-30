#!/usr/bin/env bash
# Standalone open-source CLI reference build (no OpenVLSI) for side-by-side comparison.
# Builds the exact same tt_um_openvlsi_mac_dsp (SkyWater 130nm sky130hd, 1x1 Tiny Tapeout tile:
# 161.0 x 111.52 um, 50 MHz, no met5) using raw iverilog, verilator, ORFS Makefile, and klayout.
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
WORK="${1:-/tmp/tt_sky130_standalone_orfs}"
ORFS_FLOW="${ORFS_FLOW_HOME:-$HOME/eda/orfs/flow}"
export PATH="$HOME/eda/bin:/opt/homebrew/bin:$PATH"

rm -rf "$WORK"
mkdir -p "$WORK/design"
T0=$(python3 -c 'import time; print(time.perf_counter())')

echo "=== Standalone Open-Source CLI Build (Icarus + Verilator + ORFS + KLayout) ==="

# 1. Manual Verilator lint
T_LINT=$(python3 -c 'import time; print(time.perf_counter())')
verilator --lint-only -Wall "$HERE/src/tt_um_openvlsi_mac_dsp.v"
T_LINT_DT=$(python3 -c "import time; print(round(time.perf_counter() - $T_LINT, 3))")
echo "  [1] verilator --lint-only: ${T_LINT_DT}s"

# 2. Manual Icarus 4-state RTL simulation
T_SIM=$(python3 -c 'import time; print(time.perf_counter())')
iverilog -g2012 -o "$WORK/tb.vvp" "$HERE/src/tt_um_openvlsi_mac_dsp.v" "$HERE/tb/tb_tt_um_openvlsi_mac_dsp.sv"
vvp "$WORK/tb.vvp" | grep -q "PASS: all 5"
T_SIM_DT=$(python3 -c "import time; print(round(time.perf_counter() - $T_SIM, 3))")
echo "  [2] iverilog + vvp RTL sim: ${T_SIM_DT}s"

# 3. Hand-authored SDC + ORFS config.mk
cat > "$WORK/design/constraint.sdc" <<'EOF'
create_clock [get_ports clk] -name core_clock -period 20.0
set_input_delay  [expr 20.0 * 0.2] -clock core_clock [all_inputs]
set_output_delay [expr 20.0 * 0.2] -clock core_clock [all_outputs]
EOF

cat > "$WORK/design/config.mk" <<EOF
export DESIGN_NICKNAME = tt_um_openvlsi_mac_dsp
export DESIGN_NAME     = tt_um_openvlsi_mac_dsp
export PLATFORM        = sky130hd
export VERILOG_FILES   = $HERE/src/tt_um_openvlsi_mac_dsp.v
export SDC_FILE        = $WORK/design/constraint.sdc
export DIE_AREA        = 0 0 161.0 111.52
export CORE_AREA       = 5.44 5.44 155.56 106.08
export MAX_ROUTING_LAYER = met4
export PDN_TCL         = $HERE/sky130/pdn_tt_sky130.tcl
export USE_FILL        = 0
export PLACE_DENSITY_LB_ADDON = 0.2
export TNS_END_PERCENT = 100
EOF

# 4. Run ORFS Makefile (Yosys + OpenROAD + OpenSTA + OpenRCX + KLayout GDS merge)
T_ORFS=$(python3 -c 'import time; print(time.perf_counter())')
gmake -C "$ORFS_FLOW" \
  DESIGN_CONFIG="$WORK/design/config.mk" \
  WORK_HOME="$WORK/orfs_work" \
  OPENROAD_EXE="$HOME/eda/bin/openroad" \
  KLAYOUT_CMD="$HOME/eda/bin/klayout" \
  YOSYS_EXE="$(command -v yosys)" \
  finish > "$WORK/orfs.log" 2>&1
T_ORFS_DT=$(python3 -c "import time; print(round(time.perf_counter() - $T_ORFS, 3))")
echo "  [3] ORFS gmake finish (synth->gds): ${T_ORFS_DT}s"

GDS="$WORK/orfs_work/results/sky130hd/tt_um_openvlsi_mac_dsp/base/6_final.gds"
GDS_SIZE=$(stat -f%z "$GDS")
T_TOT=$(python3 -c "import time; print(round(time.perf_counter() - $T0, 2))")
echo "=== Standalone CLI Total (lint + RTL sim + ORFS finish, excl. formal/ATPG/LVS/packaging): ${T_TOT}s | GDS=${GDS_SIZE} bytes ==="
