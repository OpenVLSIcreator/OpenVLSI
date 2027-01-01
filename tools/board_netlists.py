#!/usr/bin/env python3
"""The gates of the board's examples (examples/board/*.v), as Yosys makes them, so that neither app needs Yosys to show one: run it after changing an example."""
import json, pathlib, subprocess, sys, tempfile

here = pathlib.Path(__file__).resolve().parent.parent / "examples" / "board"
out = []
for name in ("counter", "bus_write", "triangle"):  # in the order the apps list them
    source = (here / f"{name}.v").read_text()
    title, about = (line.removeprefix("// ") for line in source.split("\n")[:2])
    with tempfile.TemporaryDirectory() as d:
        netlist = pathlib.Path(d) / "out.json"
        script = (f"read_verilog -sv {here / f'{name}.v'}; hierarchy -check -top board; flatten; proc; opt; fsm; opt; memory; opt; techmap; opt; "
                  "dfflegalize -cell $_DFF_P_ 01 -cell $_DFF_PP?_ 01 -cell $_DLATCH_P_ 01; opt_clean; abc -g AND,NAND,OR,NOR,XOR,XNOR,ANDNOT,ORNOT,MUX; opt_clean; "
                  f"write_json {netlist}")
        subprocess.run([sys.argv[1] if len(sys.argv) > 1 else "yosys", "-q", "-p", script], check=True)
        m = json.loads(netlist.read_text())["modules"]["board"]
    cells = {str(k): {"type": c["type"], "connections": c["connections"]} for k, c in enumerate(m["cells"].values())}
    names = {n: {"bits": v["bits"], "hide_name": 0} for n, v in m["netnames"].items() if not v["hide_name"]}
    out.append({"title": title, "about": about, "verilog": source.split("\n", 2)[2], "netlist": {"ports": m["ports"], "cells": cells, "netnames": names}})
    print(f"{title}: {len(cells)} cells")
(here / "examples.json").write_text(json.dumps(out, separators=(",", ":")) + "\n")
