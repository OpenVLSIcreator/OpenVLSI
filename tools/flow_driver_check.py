#!/usr/bin/env python3
"""openvlsi-flow against GNU make: one design through both, and every file they leave the same but for the dates in it. Skipped (77) without the chip tools.

    python3 tools/flow_driver_check.py build/openvlsi-flow [target]
"""
import filecmp
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile

eda = os.path.expanduser("~/eda")
orfs = os.environ.get("ORFS_FLOW_HOME", f"{eda}/orfs/flow")
tools = {"gmake": shutil.which("gmake"), "yosys": shutil.which("yosys"), "openroad": shutil.which(f"{eda}/bin/openroad") or shutil.which("openroad"), "klayout": shutil.which(f"{eda}/bin/klayout") or shutil.which("klayout")}
if not all(tools.values()) or not os.path.exists(f"{orfs}/platforms/ihp-sg13g2"):
    print("SKIP: needs", [k for k, v in tools.items() if not v] or orfs)
    sys.exit(77)
driver, target = os.path.abspath(sys.argv[1]), sys.argv[2] if len(sys.argv) > 2 else "finish"
work = tempfile.mkdtemp(prefix="flowdriver")


def undated(path):
    """A file without what says when it was made"""
    data = open(path, "rb").read()
    if path.endswith(".gds"):
        at, out = 0, []
        while at + 4 <= len(data):
            size, kind = struct.unpack(">HH", data[at:at + 4])
            if size < 4:
                break
            out.append((kind, b"" if kind in (0x0102, 0x0502) else data[at + 4:at + size]))  # BGNLIB, BGNSTR
            at += size
        return out
    return re.sub(rb"\*DATE .*", b"", data)


open(f"{work}/count.v", "w").write("module counter(input clk, input reset, output reg [7:0] q);\n  always @(posedge clk) q <= reset ? 0 : q + 1;\nendmodule\n")
open(f"{work}/count.sdc", "w").write("create_clock -name core_clock -period 8 [get_ports {clk}]\n")
runs = {}
for name, program in (("make", tools["gmake"]), ("driver", driver)):
    os.mkdir(f"{work}/{name}")
    open(f"{work}/{name}/config.mk", "w").write("".join(f"export {k} = {v}\n" for k, v in {"DESIGN_NAME": "counter", "DESIGN_NICKNAME": "count", "PLATFORM": "ihp-sg13g2", "PLATFORM_DIR": f"{orfs}/platforms/ihp-sg13g2",
        "VERILOG_FILES": f"{work}/count.v", "SDC_FILE": f"{work}/count.sdc", "DIE_AREA": "0 0 200 200", "CORE_AREA": "30 30 170 170", "PLACE_DENSITY_LB_ADDON": "0.2"}.items()))
    runs[name] = subprocess.Popen([program, "-C", orfs, f"DESIGN_CONFIG={work}/{name}/config.mk", f"WORK_HOME={work}/{name}", f"YOSYS_EXE={tools['yosys']}", f"OPENROAD_EXE={tools['openroad']}", f"KLAYOUT_CMD={tools['klayout']}", "NUM_CORES=2", target],
                                  stdout=open(f"{work}/{name}.log", "w"), stderr=subprocess.STDOUT)
bad = [n for n, p in runs.items() if p.wait() != 0]
compared = 0
for part in ("results", "reports"):
    root = f"{work}/make/{part}"
    for folder, _, files in os.walk(root):
        for f in files:
            a, compared = os.path.join(folder, f), compared + 1
            b = a.replace(f"{work}/make/", f"{work}/driver/")
            if not os.path.exists(b) or not (filecmp.cmp(a, b, False) or undated(a) == undated(b)):
                bad.append(os.path.relpath(a, root))
if bad or not compared:
    print("FAIL:", bad, f"(kept in {work})")
    sys.exit(1)
shutil.rmtree(work)
print(f"PASS: {compared} files the same from make and from openvlsi-flow")
