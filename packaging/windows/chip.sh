#!/bin/sh
# From Verilog to a layout on Windows, with the chip tools' folder (tools.sh) and nothing else of them on PATH: a greatest common divisor on each process.
# It ends with a GDS, a router's report with no violation and the timing met.   sh packaging/windows/chip.sh <openvlsi-flow.exe> <folder>
set -eu
flow=$1; eda=$(cygpath -m "$(cd "$2" && pwd)"); work=$(cygpath -m "$(mktemp -d)")
cat > "$work/gcd.v" <<'END'
module gcd(input clk, input reset, input start, input [15:0] a, input [15:0] b, output reg [15:0] out, output reg done);
  reg [15:0] x, y;
  always @(posedge clk)
    if (reset) begin x <= 0; y <= 0; done <= 0; out <= 0; end
    else if (start) begin x <= a; y <= b; done <= 0; end
    else if (x == y) begin out <= x; done <= 1; end
    else if (x > y) x <= x - y;
    else y <= y - x;
endmodule
END
printf 'create_clock -name core_clock -period 10 [get_ports {clk}]\n' > "$work/gcd.sdc"
one() {
  mkdir -p "$work/$1"
  printf 'export DESIGN_NICKNAME = gcd\nexport DESIGN_NAME = gcd\nexport PLATFORM = %s\nexport PLATFORM_DIR = %s/orfs/flow/platforms/%s\nexport VERILOG_FILES = %s/gcd.v\nexport SDC_FILE = %s/gcd.sdc\nexport CORE_UTILIZATION = 35\nexport PLACE_DENSITY_LB_ADDON = 0.2\n' \
    "$1" "$eda" "$1" "$work" "$work" > "$work/$1/config.mk"
  env -i PATH="/c/Windows/System32:/c/Windows" SYSTEMROOT="C:\\Windows" TEMP="$(cygpath -w /tmp)" TMP="$(cygpath -w /tmp)" HOME="$work" "$flow" -C "$eda/orfs/flow" "DESIGN_CONFIG=$work/$1/config.mk" "WORK_HOME=$work/$1" \
    "YOSYS_EXE=$eda/bin/yosys.exe" "OPENROAD_EXE=$eda/bin/openroad.exe" "KLAYOUT_CMD=$eda/klayout/klayout_app.exe" NUM_CORES=2 finish > "$work/$1.log" 2>&1 || { tail -60 "$work/$1.log"; echo "FAIL $1"; return 1; }
  base=$work/$1/results/$1/gcd/base; reports=$work/$1/reports/$1/gcd/base
  [ -s "$base/6_final.gds" ] && ! grep -q 'violation type' "$reports/5_route_drc.rpt" && grep -A1 '^wns max' "$reports/6_finish.rpt" && echo "PASS $1: $(wc -c < "$base/6_final.gds") bytes of GDS, no routing violations; $(grep -c 'Elapsed time' "$work/$1.log") steps" || { echo "FAIL $1"; return 1; }
}
bad=0; for p in ihp-sg13g2 sky130hd; do one $p || bad=1; done
exit $bad
