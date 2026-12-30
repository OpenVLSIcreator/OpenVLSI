#!/usr/bin/env python3
"""From a finished chip to the files a shuttle takes, on a process and a shuttle that exist nowhere (docs/shuttles.md), through openvlsi-mcp alone.

    python3 tools/ship_test.py --mcp build/openvlsi-mcp [--keep DIR]

1. A shuttle's file: the ones built in are sound, each kind of mistake in one is said with its place, and one of the workspace's own wins.
2. A small chip with pads, seal ring and fill, checked by the real KLayout. Every line of the checklist is seen met; then the one thing it is about is broken,
   and it is not met, or not checked; then that is undone, and the reports made before are good again, being of that drawing.
3. A run of the flow, written by hand: its timing, its size, its ports, and reports older than the layout.
4. The package: refused while something is missing, a draft marked in each file, checksums and contents read back.
KLayout does the checking; without it the test is skipped (exit code 77).
"""
import argparse
import hashlib
import json
import os
import re
import shutil
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).parent))
import kit_gate
import m3_gate
from m3_gate import Mcp, check

UM = 100  # the process's database unit is 10 nm
MET, NOT, UNCHECKED, NONE = "met", "not met", "not checked", "does not apply"
CHIP = dict(library="nchip", cell="tt_chip")

KIT = {
    "title": "Ship 1", "about": "a made-up process with all a chip needs",
    "layout": {"unit_um": 0.01, "grid_um": 0.05, "pin_datatype": 2, "label_datatype": 25,
               "layers": [{"name": n, "gds": g} for n, g in (("Tube", "1/0"), ("Gate", "2/0"), ("Metal1", "8/0"), ("Via1", "19/0"), ("Metal2", "10/0"), ("Seal", "39/0"), ("Edge", "39/4"))],
               "metals": [{"layer": n, "min_width_um": 0.5, "min_space_um": 0.5, "min_area_um2": 1} for n in ("Metal1", "Metal2")],
               "vias": [{"layer": "Via1", "from": "Metal1", "to": "Metal2", "cut_um": 0.4, "space_um": 0.4, "from_enclosure_um": 0.05, "to_enclosure_um": 0.05}],
               "rules": [{"name": "T.w", "check": "width", "layer": "Tube", "um": 1}, {"name": "Ant.g", "check": "area", "layer": "Gate", "um2": 0.5}]},
    "devices": {"cells": [{"name": "cnfet_n", "make": "script", "script": "cnfet.py", "polarity": "n", "pins": ["D", "G", "S"], "params": {"tubes": "4", "l": "2u"},
                           "netlist": {"prefix": "X", "template": "[|D] [|G] [|S] cnfet_n tubes=[@tubes]"}}]},
    "chip": {"pads": {"library": "nchip", "cells": "pad_", "corner": "corner", "width_um": 20, "depth_um": 30, "from_edge_um": 40, "fillers": [{"cell": "gap1", "width_um": 1}], "bond_pad": {"cell": "bond", "size_um": 16, "beside_um": 2, "metal": "Metal2"},
                      "kinds": [{"cell": "pad_in", "kind": "input", "title": "In", "pin": "pad", "in": "core"}, {"cell": "pad_out", "kind": "output", "title": "Out", "pin": "pad", "out": "core"}]},
             "seal_ring": {"width_um": 4, "corner_stairs": 3, "least_die_um": 100, "marker": "Seal", "boundary": "Edge", "layers": [{"layer": n, "from_um": 8} for n in ("Seal", "Metal1", "Metal2")]},
             "fill": {"from_edge_um": 20, "shapes": [{"name": n, "layer": n, "size_um": 3, "space_um": 1.5, "away_um": 2} for n in ("Metal1", "Metal2")]}}}

# pads of one transistor each, and a block between them
DECK = """.subckt pad_in pad core
x1 pad core core cnfet_n tubes=2
.ends
.subckt pad_out pad core
x1 pad core core cnfet_n tubes=3
.ends
.subckt block a y
x1 y a a cnfet_n tubes=4
.ends
.subckt tt_chip a y
xpa a ai pad_in
xpy y yi pad_out
xb ai yi block
.ends
"""


def requirement(name, kind, **more):
    return {"id": name, "check": kind, "title": name.replace("_", " "), "source": "form", **more}


SHUTTLE = {
    "title": "A shuttle of nowhere", "about": "made up for a test", "processes": ["ship1"],
    "sources": {"form": {"title": "its form", "url": "https://example.org/form", "read": "2026-12-26"}},
    "sizes": [{"name": "small", "width_um": 100, "height_um": 100}, {"name": "large", "width_um": 400, "height_um": 300}], "sizes_source": "form",
    "refused_for": {"rules": ["Metal1.width", "Metal1.space"], "source": "form"},
    "facts": [{"name": "grade", "title": "Grade", "type": "choice", "choices": ["A", "B"], "about": "its grade"}, {"name": "level", "title": "Level", "type": "number", "otherwise": 3, "about": "its level"}],
    "requirements": [
        requirement("day", "open", closes="2999-01-01"), requirement("name", "top_name", pattern="^tt_([a-z]+)$", cell_names="^[A-Za-z0-9_$]+$"), requirement("size", "size", fits="within", max_area_mm2=1),
        requirement("drc", "drc", density=True, recommended=False, explain=True), requirement("deck", "deck_has"), requirement("lvs", "lvs"), requirement("erc", "erc", required=False), requirement("antenna", "antenna", rules="^Ant"),
        requirement("seal", "seal_ring"), requirement("fill", "fill"), requirement("pads", "pads"), requirement("layers", "layers", forbidden=[]), requirement("timing", "timing"),
        requirement("ports", "ports", names=["a", "y"]), requirement("title", "fact", fact="title"), requirement("grade", "fact", fact="grade"), requirement("pins", "pins"),
        requirement("lab", "ask", where="the shuttle's desk"), requirement("wish", "fact", fact="repository", required=False)],
    "package": [
        {"write": "gds", "to": "gds/{top}.gds"}, {"write": "cdl", "to": "netlist/{top}.cdl"}, {"write": "lef", "to": "lef/{top}.lef"}, {"write": "sources", "to": "src", "optional": True}, {"write": "reports", "to": "reports"},
        {"write": "json", "to": "info.json", "content": {"name": "{top}", "part": "{match}", "level": "{level}", "wide": "{width_um}", "size": "{slot}", "both": "{width_mm} x {height_mm}", "pins": "{pins}", "grade": "{grade}", "a": "{pin:a}"}},
        {"write": "yaml", "to": "info.yaml", "content": {"project": {"title": "{title}", "authors": "{authors}", "n": "{level}"}, "list": ["{pin:a}", 2]}},
        {"write": "text", "to": "docs/info.md", "content": ["# {title}", "{how_to_test}", "{pins_table}"]}],
    "hand_in": ["Take {top} to the desk."]}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--mcp", required=True)
    ap.add_argument("--keep")
    a = ap.parse_args()
    work = Path(a.keep or tempfile.mkdtemp(prefix="ship_test_")).resolve()
    work.mkdir(parents=True, exist_ok=True)
    os.environ["OPENVLSI_KITS"], os.environ["OPENVLSI_SHUTTLES"] = str(work / "kits_mine"), str(work / "shuttles_mine")
    (work / "kits_mine/ship1").mkdir(parents=True)
    (work / "kits_mine/ship1/kit.json").write_text(json.dumps(KIT))
    (work / "kits_mine/ship1/cnfet.py").write_text(kit_gate.CNFET)
    m = Mcp(str(Path(a.mcp).resolve()), str(work / "w.libs"))
    if not next(t["found"] for t in m("flow_tools") if t["name"] == "klayout"):
        print("no KLayout (scripts/setup_eda_tools.sh): skipped")
        return 77
    shuttle_files(m, work)
    facts(m)
    chip(m, work)
    flow_run(m, work)
    electrical(m, work)
    package(m, work)
    if not a.keep:
        shutil.rmtree(work, ignore_errors=True)
    print(f"\n{'PASSED' if not m3_gate.G_FAIL else 'FAILED'}: {m3_gate.G_PASS} of {m3_gate.G_PASS + len(m3_gate.G_FAIL)}")
    return 1 if m3_gate.G_FAIL else 0


def shuttle_files(m, work):
    print("[1] what a shuttle asks for, as a file")
    built = {x["name"]: x for x in m("shuttle_list")}
    check({"ihp-open-mpw", "tinytapeout-ihp", "tinytapeout-sky130", "own-form"} <= set(built) and not any(x["problems"] for x in built.values()), f"those built in are sound: {', '.join(built)}")
    unread = [(n, r["id"]) for n in built for c in [m("shuttle_get", shuttle=n)["content"]] for r in c["requirements"] if not c["sources"][r["source"]]["url"] and r["source"] not in ("own", "form")]
    check(not unread, f"each requirement of theirs says where it was read {unread}")
    m("shuttle_save", shuttle="nowhere", content=SHUTTLE)

    def broken(change):
        c = json.loads(json.dumps(SHUTTLE))
        change(c)
        return m.refused("shuttle_save", shuttle="bad", content=c)

    def req(k, **kv):
        return lambda c: c["requirements"][k].update(kv)
    wrong = {
        "there is no check drcc": req(3, check="drcc"), "drc needs density": lambda c: c["requirements"][3].pop("density"), "closes says nothing to top_name": req(1, closes="2027-01-01"),
        "sources has no brochure": req(2, source="brochure"), "no regular expression": req(1, pattern="("), "closes is a day": req(0, closes="soon"), "unknown parameter": req(0, colour="red"),
        "the id is there twice": req(4, id="drc"), "there is no fact colour": req(14, fact="colour"), "there are no sizes to fit": lambda c: c.pop("sizes"), "read: a day": lambda c: c["sources"]["form"].update(read="last week"),
        "{colour} is neither a fact": lambda c: c["package"][5]["content"].update(x="{colour}"), "a path inside the folder": lambda c: c["package"][0].update(to="../x.gds"),
        "written already": lambda c: c["package"][1].update(to="gds/{top}.gds"), "write is one of": lambda c: c["package"][0].update(write="oasis"), "needs refused_for": lambda c: c.pop("refused_for"),
        "choices go with": lambda c: c["facts"][0].pop("choices"), "title is there already": lambda c: c["facts"][0].update(name="title"), "not above 0": lambda c: c["sizes"][0].update(width_um=0)}
    said = {want: broken(change) for want, change in wrong.items()}
    check(all(want in got for want, got in said.items()), f"{len(wrong)} kinds of mistake, each said {[(w, g) for w, g in said.items() if w not in g]}")
    check("not facts" in m.refused("shuttle_save", shuttle="facts", content=SHUTTLE) and "is there already" in m.refused("shuttle_save", shuttle="nowhere", **{"from": "own-form"}) and "give from" in m.refused("shuttle_save", shuttle="x"), "a copy never overwrites, and says what it needs")
    m("shuttle_save", shuttle="nowhere", content={**SHUTTLE, "title": "The workspace's own"}, workspace=True)
    mine = next(x for x in m("shuttle_list") if x["name"] == "nowhere")
    check(mine["where"] == "workspace" and mine["title"] == "The workspace's own", "the workspace's own wins")
    (work / "shuttles/nowhere.json").write_text('{"title": "x",\n "about": }')
    bad = next(x for x in m("shuttle_list") if x["name"] == "nowhere")
    check("line 2" in bad["problems"][0] and "cannot be used" in m.refused("ship_checklist", shuttle="nowhere", **CHIP), f"a file that is not JSON says where, and is not used: {bad['problems']}")
    (work / "shuttles/nowhere.json").unlink()


def facts(m):
    print("[1b] the project's facts")
    refused = {"no fact colour": {"colour": "red"}, "one of A, B": {"grade": "C"}, "is a number": {"level": "3"}, "is one line": {"title": "a\nb"}, "list of texts": {"authors": "Ann"}, "is a table": {"pins": "clk"}, "no shuttle other": {"answers": {"other/lab": "x"}},
               "nothing the shuttle is to be asked": {"answers": {"nowhere/drc": "fine"}}, "has no size huge": {"slots": {"nowhere": "huge"}}}
    check(all(want in m.refused("project_set", facts={"title": "kept out", **given}) for want, given in refused.items()) and m("project_get")["facts"] == {}, f"{len(refused)} wrong facts are refused, and nothing of them is kept")
    m("project_set", facts={"pins": {"a": "in", "b": "gone"}, "title": "T"})
    now = m("project_set", facts={"pins": {"b": None}, "title": None})
    check(now == {"pins": {"a": "in"}}, f"a table changes by the names given, and null takes out: {now}")
    m("project_set", facts={"pins": None})


def lines(m, shuttle="nowhere", **of):
    return {x["id"]: x for x in m("ship_checklist", shuttle=shuttle, **(of or CHIP))["lines"]}


def states(got, *ids):
    return [got[i]["state"] for i in ids]


def rect(m, cell, layer, x0, y0, x1, y1):
    return m("layout_shape_add", library="nchip", cell=cell, layer=layer, kind="rect", points=[[round(v * UM) for v in p] for p in ((x0, y0), (x1, y1))])


def chip(m, work):
    print("[2] a chip, and each line of the list met, broken and mended")
    (work / "chip.sp").write_text(DECK)
    m("library_create", library="nchip", path="nchip.oalib")
    m("layout_tech_set", library="nchip", tech="ship1")
    m("kit_install", kit="ship1")
    m("netlist_import", file=str(work / "chip.sp"), library="nchip")
    for cell in ("pad_in", "pad_out", "block", "tt_chip"):
        m("layout_generate", library="nchip", cell=cell)
        r = m("layout_route", library="nchip", cell=cell)
        if not r["clean"]:
            check(False, f"{cell} is routed: {r}")
    b = m("layout_info", **CHIP)["box"]
    o = m("layout_objects_get", **CHIP)
    m("layout_objects_move", **CHIP, shapes=[s["id"] for s in o["shapes"]], instances=[i["id"] for i in o["instances"]], dx=round((150 - (b["x0"] + b["x1"]) / 2) * 20) * 5, dy=round((130 - (b["y0"] + b["y1"]) / 2) * 20) * 5)
    first = lines(m)
    check(states(first, "drc", "lvs", "erc", "deck", "antenna", "pads") == [UNCHECKED] * 6 and states(first, "seal", "fill") == [NOT, NOT] and "not run" in first["drc"]["found"], "nothing was checked yet, and the list says so")
    check(first["drc"]["fix"]["command"] == "verify_drc" and first["seal"]["fix"]["command"] == "layout_seal_ring" and first["fill"]["fix"]["command"] == "layout_fill", "and each has the command that does it")
    m("layout_seal_ring", **CHIP, die=[300, 260])
    m("layout_fill", **CHIP)
    m("verify_drc", **CHIP, recommended=False)
    plain = lines(m)["drc"]
    check(plain["state"] == UNCHECKED and "without the density rules" in plain["found"], f"a check without the density rules is not the one asked for: {plain['found']}")

    def run():
        m(first["drc"]["fix"]["command"], **{**first["drc"]["fix"]["args"], "wait": True})
        m(first["lvs"]["fix"]["command"], **{**first["lvs"]["fix"]["args"], "wait": True})
    run()
    m("project_set", facts={"title": "A chip", "grade": "A", "pins": {"a": "what goes in", "y": "what comes out"}, "answers": {"nowhere/lab": "they said yes, by mail"}, "authors": ["Ann", "Bo"], "how_to_test": "Look.\nThen look again."})
    got = lines(m)
    whole = {i: x["state"] for i, x in got.items()}
    check({i for i, s in whole.items() if s != MET} == {"timing", "wish", "erc"} and whole["timing"] == NONE and whole["wish"] == NOT and whole["erc"] == UNCHECKED and m("ship_checklist", shuttle="nowhere", **CHIP)["ready"] is True,
          f"all is met, timing does not apply, no one looked inside its boxes of devices, and an advice not taken is no hindrance: {[(i, s, got[i]['found']) for i, s in whole.items() if s != MET]}")
    check("by your word" in got["lab"]["found"] and "300 x 260" in got["seal"]["found"] and "within large" in got["size"]["found"], f"with what was found: {got['size']['found']}")

    # each thing broken by itself; undone, all is as it was, the old reports among it. rerun: with the checks made again
    was = {}
    undo = dict(library="nchip")

    def seen(what, change, want, back=1, rerun=False, says=""):
        change()
        if not rerun:
            old = lines(m)
            stale = old["drc"]["state"] == old["lvs"]["state"] == UNCHECKED or want.get("drc") == MET
        else:
            old, stale = lines(m), True
            stale = old["drc"]["state"] == UNCHECKED and "earlier drawing" in old["drc"]["found"]
            run()
        now = lines(m)
        ok = {i: now[i]["state"] for i in want} == want and stale and any(says in now[i]["found"] for i in want)
        for _ in range(back):
            m("edit_undo", **undo)
        after = {i: x["state"] for i, x in lines(m).items()}
        was[what] = ok and after == whole
        if not was[what]:
            print("   ", what, {i: (now[i]["state"], now[i]["found"]) for i in want}, "reports out of date:", stale, "after:", {i: (s, whole[i]) for i, s in after.items() if s != whole[i]})
    seen("a wire too thin, before the checks are run again", lambda: rect(m, "tt_chip", "Metal1", 60, 200, 60.3, 210), {"drc": UNCHECKED, "lvs": UNCHECKED, "erc": UNCHECKED, "deck": UNCHECKED, "antenna": UNCHECKED, "pads": UNCHECKED})
    seen("a wire too thin", lambda: rect(m, "tt_chip", "Metal1", 60, 200, 60.3, 210), {"drc": NOT}, rerun=True, says="Metal1.width")
    seen("an antenna rule", lambda: rect(m, "tt_chip", "Gate", 60, 200, 60.5, 200.5), {"antenna": NOT, "drc": NOT}, rerun=True, says="Ant.g (1)")
    wires = [s for s in m("layout_objects_get", **CHIP)["shapes"] if s["kind"] != "text" and (s["layer"], s["datatype"]) in ((8, 0), (10, 0))]
    longest = max(wires, key=lambda s: max(p[0] for p in s["points"]) - min(p[0] for p in s["points"]) + max(p[1] for p in s["points"]) - min(p[1] for p in s["points"]))
    seen("a wire gone", lambda: m("layout_objects_delete", **CHIP, shapes=[longest["id"]]), {"lvs": NOT, "pads": UNCHECKED}, rerun=True)
    ring = next(i for i in m("layout_objects_get", **CHIP)["instances"] if i["cell"].startswith("sealring"))
    filler = next(i for i in m("layout_objects_get", **CHIP)["instances"] if i["cell"].endswith("__fill"))
    seen("no seal ring", lambda: m("layout_objects_delete", **CHIP, instances=[ring["id"]]), {"seal": NOT}, says="there is none")
    seen("something outside the seal ring", lambda: rect(m, "tt_chip", "Metal2", 302, 10, 304, 12), {"seal": NOT}, says="outside")
    # LVS never sees the fill, so without it LVS is still of this drawing; the design rules are not
    m("layout_objects_delete", **CHIP, instances=[filler["id"]])
    bare = lines(m)
    m("edit_undo", **undo)
    check(states(bare, "fill", "drc", "lvs") == [NOT, UNCHECKED, MET], "without its fill the design rules are to be checked again, and LVS, which leaves fill out, is not")
    seen("a layer of no process", lambda: m("layout_shape_add", **CHIP, layer="77/3", kind="rect", points=[[6000, 20000], [6100, 20100]]), {"layers": NOT}, says="77/3")
    named = {i["master"].split("/")[1]: i["name"] for i in m("view_get", **CHIP, view="schematic")["instances"]}
    seen("a pad with nothing behind it", lambda: m("objects_delete", **CHIP, view="schematic", objects=[{"kind": "instance", "key": named["block"]}]), {"pads": NOT, "lvs": UNCHECKED, "drc": MET}, says=named["pad_in"] + ".core")
    check(all(was.values()), f"{len(was)} faults: each seen on its own line, the reports of before not taken for it, and good again once it is undone {[k for k, v in was.items() if not v]}")

    # what is not in the drawing
    def with_shuttle(change, **of):
        c = json.loads(json.dumps(SHUTTLE))
        change(c)
        m("shuttle_save", shuttle="nowhere", content=c)
        got = lines(m, **of)
        m("shuttle_save", shuttle="nowhere", content=SHUTTLE)
        return got

    def req(name, **kv):
        return lambda c: next(r for r in c["requirements"] if r["id"] == name).update(kv)
    other = {"day": req("day", closes="2001-01-01"), "name": req("name", pattern="^mpw_"), "size": lambda c: c["sizes"].pop(), "layers": req("layers", forbidden=["Gate"]), "ports": req("ports", names=["a", "clk"]),
             "deck": lambda c: c["refused_for"]["rules"].append("Metal9.width")}
    now = {k: with_shuttle(change)[k] for k, change in other.items()}
    check({k: x["state"] for k, x in now.items()} == {**dict.fromkeys(other, NOT), "deck": UNCHECKED} and "clk" in now["ports"]["found"] and "Gate" in now["layers"]["found"] and "Metal9.width" in now["deck"]["found"],
          f"a day gone by, another name, no size it fits, a layer refused, a port it has not, and a rule its deck lacks: {[(k, x['state'], x['found']) for k, x in now.items()]}")
    area = with_shuttle(req("size", max_area_mm2=0.05))["size"]
    names = with_shuttle(req("name", cell_names="^[a-z_]+$"))["name"]
    allowed = with_shuttle(req("layers", allowed=["Metal1", "Metal2"]))["layers"]
    check([area["state"], names["state"], allowed["state"]] == [NOT] * 3 and "0.05" in area["found"] and "Seal" in allowed["found"], "an area, the names of the cells inside, and a list of the only layers taken")
    m("project_set", facts={"slots": {"nowhere": "small"}})
    chosen = lines(m)["size"]
    m("project_set", facts={"slots": None, "answers": {"nowhere/lab": None}, "title": " ", "grade": None, "pins": {"y": None, "z": "nothing"}})
    empty = lines(m)
    m("project_set", facts={"pins": {"y": "what comes out"}})
    gone = lines(m)["pins"]
    m("project_set", facts={"title": "A chip", "grade": "A", "pins": {"z": None}, "answers": {"nowhere/lab": "they said yes, by mail"}})
    check(chosen["state"] == NOT and "small" in chosen["found"] and states(empty, "lab", "title", "grade", "pins") == [UNCHECKED, NOT, NOT, NOT] and "desk" in empty["lab"]["found"] and "of y" in empty["pins"]["found"] and gone["state"] == NOT and "no pin z" in gone["found"],
          "a size chosen that is too small; facts not filled in; a pin not described, and one described that is not there")

    # findings: explained where that may be, never where the shuttle refuses for them
    rect(m, "tt_chip", "Tube", 60, 200, 60.9, 210)
    run()
    before = lines(m)["drc"]
    m("project_set", facts={"explained": {"T.w": "a mark, not a tube"}})
    explained = lines(m)["drc"]
    strict = with_shuttle(req("drc", explain=False))["drc"]
    hard = with_shuttle(lambda c: c["refused_for"]["rules"].append("T.w"))["drc"]
    m("project_set", facts={"explained": None})
    m("edit_undo", **undo)
    check(before["state"] == NOT and "T.w (1)" in before["found"] and explained["state"] == MET and "a mark, not a tube" in explained["found"] and strict["state"] == NOT and hard["state"] == NOT and "no explanation will do" in hard["found"],
          f"a finding, explained, is met and says so: {explained['found']}; not where the shuttle does not take that, nor for a rule it refuses for")
    check(all(x["state"] == whole[i] for i, x in lines(m).items()), "and at the end all is as it was")
    check("is no layout" in m.refused("ship_checklist", shuttle="nowhere", library="nchip", cell="tt_chip", view="schematic") and "give a layout's" in m.refused("ship_checklist", shuttle="nowhere", library="nchip"), "what is no layout is refused")
    m("cell_create", library="nchip", cell="nothing", type="layout")
    check("nothing drawn" in m.refused("ship_checklist", shuttle="nowhere", library="nchip", cell="nothing"), "nor is an empty one looked at")
    check("is a run on sky130hd" in m.refused("ship_checklist", shuttle="tinytapeout-sky130", **CHIP), "and a chip on another process than the shuttle's")


def flow_run(m, work):
    """A run's folder as the flow leaves it, with a layout drawn here for its final GDS"""
    print("[3] a run of the flow")
    dir_ = work / "implementation/tile/run.1"
    tail = "ihp-sg13g2/tile/base"
    results, logs, reports = dir_ / "results" / tail, dir_ / "logs" / tail, dir_ / "reports" / tail
    for d in (results, logs, reports, dir_ / "signoff"):
        d.mkdir(parents=True)
    (work / "tile.v").write_text("module tt_um_tile(input clk); endmodule\n")
    (dir_ / "run.json").write_text(json.dumps({"run": "tile/run.1", "design": "tile", "top": "tt_um_tile", "platform": "ihp-sg13g2", "state": "done", "clean": True, "verilog": [str(work / "tile.v")], "dir": str(dir_), "pid": 1,
                                               "stages": [{"name": n, "state": "done"} for n in ("synth", "floorplan", "place", "cts", "route", "finish", "drc", "lvs")]}))
    m("library_create", library="tile", path="tile.oalib")
    m("layout_tech_set", library="tile", tech="sg13g2")
    m("cell_create", library="tile", cell="tt_um_tile", type="layout")
    tile = dict(library="tile", cell="tt_um_tile")
    w, h = 202080, 154980
    ids = [m("layout_shape_add", **tile, layer=layer, kind="rect", points=[[x0, y0], [x1, y1]]) for layer, x0, y0, x1, y1 in (("189/4", 0, 0, w, h), ("Metal4", 0, 0, 1000, h), ("Metal4.pin", 0, 0, 1000, h), ("Metal4", w - 1000, 0, w, h), ("Metal4.pin", w - 1000, 0, w, h))]
    for text, x in (("VGND", 500), ("ui_in[0]", w - 500)):
        m("layout_shape_add", **tile, layer="Metal4.text", kind="text", points=[[x, 500]], text=text)
    gds = results / "6_final.gds"

    def stream():
        m("layout_export_gds", **tile, file=str(gds))
        for f in ("6_final.odb", "6_final.spef"):
            (results / f).write_text("x")
    ports = " ".join(f"{p}[{k}]" for p in ("ui_in", "uo_out", "uio_in", "uio_out", "uio_oe") for k in range(8))
    (results / "6_lvs.cdl").write_text(f".SUBCKT inner a b\n.ENDS\n.SUBCKT tt_um_tile clk rst_n ena\n+ {ports}\n+ VGND VDPWR\n.ENDS\n")
    (results / "6_final.v").write_text("module tt_um_tile(); endmodule\n")

    def reported(antennas=0, broken=()):
        (logs / "5_2_route.json").write_text(json.dumps({"detailedroute__antenna__violating__nets": antennas, "detailedroute__route__drc_errors": 0, "detailedroute__route__wirelength": 1, "detailedroute__route__vias": 1}))
        items = "".join(f"<item><category>'{r}'</category><cell>c</cell><values/></item>" for r in broken)
        (reports / "6_drc.lyrdb").write_text("<report-database><categories>" + "".join(f"<category><name>{r}</name></category>" for r in ("M1.a", "M1.b")) + f"</categories><cells/><items>{items}</items></report-database>")

    def timed(corners=("slow", "typ", "fast"), hold=0.1, state="done"):
        rows = [{"corner": c, "mode": "func", "setup_slack_ns": 1.0, "hold_slack_ns": hold} for c in corners]
        (dir_ / "signoff/timing.json").write_text(json.dumps({"state": state, "met": hold >= 0, "corners": rows}))

    def is_(name):
        got = lines(m, "tinytapeout-ihp", run="tile/run.1")[name]
        return got["state"], got["found"]
    stream()
    reported()
    check(is_("timing")[0] == UNCHECKED, "timing not analyzed is not checked")
    timed()
    seen = {k: is_(k)[0] for k in ("name", "size", "ports", "drc", "antenna", "layers", "timing", "run")}
    check(set(seen.values()) == {MET}, f"a tile of the right size, name and ports, clean, timed at every corner: {seen}")
    timed(hold=-0.05)
    slow = is_("timing")
    timed(corners=("typ",))
    few = is_("timing")
    timed(state="running")
    going = is_("timing")
    timed()
    check(slow[0] == NOT and "-0.050" in slow[1] and few[0] == UNCHECKED and "slow, fast" in few[1] and going[0] == UNCHECKED, f"a hold time missed, corners left out, an analysis under way: {slow[1]}; {few[1]}")
    reported(antennas=2)
    ant = is_("antenna")
    reported(broken=("M1.a", "M1.a"))
    drc = is_("drc")
    lvsdb = results / "6_lvs.lvsdb"
    lvsdb.write_text("J(\n)\nZ(\n X(top TOP 1\n  Z(\n   N(1 2 1)\n   D(1 1 1)\n  )\n )\n)\n")
    match = is_("lvs")
    lvsdb.write_text("J(\n)\nZ(\n X(top TOP 0\n  Z(\n   N(1 2 1)\n   D(1 () 0)\n  )\n )\n)\n")
    differ = is_("lvs")
    check(match[0] == MET and differ[0] == NOT and "2 differences" in differ[1], f"its LVS, and one that differs: {match[1]}; {differ[1]}")
    reported()
    check(ant == (NOT, "2 nets") and drc[0] == NOT and "M1.a (2)" in drc[1], f"antennas, and design rules: {ant[1]}, {drc[1]}")
    m("layout_shape_add", **tile, layer="134/0", kind="rect", points=[[0, 0], [5000, 5000]])
    stream()
    for f in (gds, results / "6_final.odb", results / "6_final.spef"):
        os.utime(f, (os.path.getmtime(f) + 5,) * 2)
    top = {k: is_(k) for k in ("layers", "drc", "timing")}
    check(top["layers"][0] == NOT and "134/0" in top["layers"][1] and top["drc"][0] == top["timing"][0] == UNCHECKED and "older than the layout" in top["drc"][1] + "" and "older than the layout" in top["timing"][1],
          f"on the shuttle's own metal it is refused, and reports older than the layout are not taken: {top}")
    m("edit_undo", library="tile")
    sizes = {}
    for what, points in (("larger", [[0, 0], [w + 10, h]]), ("moved", [[-10, 0], [w - 10, h]])):
        m("layout_shape_add", **tile, layer="Metal5", kind="rect", points=points)
        if what == "moved":
            m("layout_objects_delete", **tile, shapes=ids)
        stream()
        sizes[what] = is_("size")
        for _ in range(2 if what == "moved" else 1):
            m("edit_undo", library="tile")
    check([v[0] for v in sizes.values()] == [NOT, NOT] and "exactly" in sizes["larger"][1] and "must be at 0, 0" in sizes["moved"][1], f"10 nm too wide, or beside the origin: {sizes}")
    stream()
    reported()
    timed()
    refused = m.refused("ship_checklist", shuttle="tinytapeout-ihp", run="tile/run.2")
    check("no implementation run" in refused, "a run there is none of is refused")

    # a block of a run in a chip drawn here is timed by its run
    m("cell_prop_set", library="nchip", cell="block", key="macro", value={"run": "tile/run.1"})
    inside = lines(m)["timing"]
    timed(hold=-0.05)
    late = lines(m)["timing"]
    timed()
    check(inside["state"] == MET and "nchip/block" in inside["found"] and late["state"] == NOT, f"a chip that places a block of the flow is timed by its run: {inside['found']}")


def electrical(m, work):
    """SkyWater's own LVS deck knows a transistor's bulk: one on the wrong supply, in schematic and layout alike, matches, and is a finding"""
    flow = next(t["path"] for t in m("flow_tools") if t["name"] == "OpenROAD-flow-scripts") or "/none"
    if not (Path(flow) / "platforms/sky130hd/lvs").exists():
        print("  (left out: no sky130hd platform)")
        return
    m("library_create", library="sky", path="sky.oalib")
    m("layout_tech_set", library="sky", tech="sky130")
    m("kit_install", kit="sky130hd")
    inv = "mn y a vss {b} sky130_fd_pr__nfet_01v8 w=1u l=0.15u\nmp y a vdd vdd sky130_fd_pr__pfet_01v8 w=2u l=0.15u\n.ends\n"
    (work / "inv.sp").write_text(".subckt good a y vdd vss\n" + inv.format(b="vss") + ".subckt wrong a y vdd vss\n" + inv.format(b="vdd"))
    m("netlist_import", file=str(work / "inv.sp"), library="sky")
    got = {}
    for cell in ("good", "wrong"):
        at = dict(library="sky", cell=cell)
        m("layout_generate", **at)
        m("layout_route", **at)
        m("verify_lvs", **at)
        got[cell] = lines(m, "own-form", **at)
    check(states(got["good"], "lvs", "erc") == [MET, MET] and states(got["wrong"], "lvs", "erc") == [MET, NOT], f"with SkyWater's deck, a bulk on the wrong supply matches and is a finding: {[got[c][k]['found'] for c in got for k in ('lvs', 'erc')]}")


def package(m, work):
    print("[4] the folder to hand in")
    m("project_set", facts={"grade": None})
    refused = m.refused("ship_package", shuttle="nowhere", **CHIP)
    check("not ready" in refused and "grade (not met" in refused and not list((work / "shipping").glob("*")) if (work / "shipping").exists() else "grade (not met" in refused, f"not ready, it is refused, naming what is missing: {refused}")
    draft = m("ship_package", shuttle="nowhere", **CHIP, draft=True)
    folder = Path(draft["folder"])
    text = {f["file"]: (folder / f["file"]).read_bytes() for f in draft["files"]}
    marked = [f for f, b in text.items() if b"DRAFT" in b or b"not ready to be handed in" in b or f == "checklist.json" and json.loads(b)["draft"]]
    check(draft["draft"] and ".draft" in folder.name and set(text) - set(marked) <= {f for f in text if f.startswith("reports/")} and "grade" in (folder / "DRAFT.txt").read_text(), f"a draft says so in its files {sorted(set(text) - set(marked))}")
    m("project_set", facts={"grade": "A"})

    made = m("ship_package", shuttle="nowhere", **CHIP)
    folder = Path(made["folder"])
    on_disk = {str(p.relative_to(folder)) for p in folder.rglob("*") if p.is_file()}
    sums = dict(reversed(line.split("  ", 1)) for line in (folder / "SHA256SUMS").read_text().splitlines())
    check(on_disk == set(sums) | {"SHA256SUMS"} and all(hashlib.sha256((folder / f).read_bytes()).hexdigest() == s for f, s in sums.items()) and {f["file"]: f["sha256"] for f in made["files"]} == sums, f"{len(sums)} files, each with its checksum")
    check(on_disk == {"README.md", "SHA256SUMS", "checklist.json", "gds/tt_chip.gds", "netlist/tt_chip.cdl", "lef/tt_chip.lef", "src/tile.v", "info.json", "info.yaml", "docs/info.md", "reports/drc/report.lyrdb", "reports/drc/run.json", "reports/lvs/report.lvsdb",
                      "reports/lvs/run.json", "reports/tile_run.1/run.json", "reports/tile_run.1/report.json", "reports/tile_run.1/timing.json"} and not any(b"DRAFT" in (folder / f).read_bytes() for f in on_disk), f"and no others: {sorted(on_disk)}")
    drc = json.loads((folder / "reports/drc/run.json").read_text())
    check(sums["gds/tt_chip.gds"] == drc["layout_sha256"] == json.loads((folder / "checklist.json").read_text())["layout_sha256"], "its GDS is, byte for byte, the one the design rules were checked on")
    info = json.loads((folder / "info.json").read_text())
    check(info == {"name": "tt_chip", "part": "chip", "level": 3, "wide": 300, "size": "large", "both": "0.3 x 0.26", "pins": {"a": "what goes in", "y": "what comes out"}, "grade": "A", "a": "what goes in"}, f"the facts as the shuttle wants them: {info}")
    check((folder / "info.yaml").read_text() == 'list:\n  - "what goes in"\n  - 2\nproject:\n  authors: "Ann, Bo"\n  n: 3\n  title: "A chip"\n', "and as YAML")
    check((folder / "docs/info.md").read_text() == "# A chip\nLook.\nThen look again.\n| Pin | What it is for |\n|---|---|\n| a | what goes in |\n| y | what comes out |\n", "and as a page")
    lef = (folder / "lef/tt_chip.lef").read_text()
    check(re.search(r"MACRO tt_chip\n", lef) and set(re.findall(r"  PIN (\S+)", lef)) == {"a", "y"} and "RECT" in lef, "a LEF of its pins")
    cdl = (folder / "netlist/tt_chip.cdl").read_text()
    check(".SUBCKT tt_chip a y" in cdl and ".SUBCKT pad_in" in cdl, "the netlist LVS compared")
    readme = (folder / "README.md").read_text()
    check("Nothing has been sent" in readme and "1. Take tt_chip to the desk." in readme and "| met | drc |" in readme and "(advice)" in readme, "a README that says what was asked and found, and how to hand it in")
    private = [f for f in on_disk if str(work).encode() in (folder / f).read_bytes() or str(Path.home()).encode() in (folder / f).read_bytes()]
    check(not private, f"and no file of it tells where on this computer it was made {private}")
    again = m("ship_package", shuttle="nowhere", **CHIP)
    check(again["folder"] != made["folder"] and "not empty" in m.refused("ship_package", shuttle="nowhere", **CHIP, folder=made["folder"]), "a second one is another folder, and none is written over")
    tile = m("ship_package", shuttle="tinytapeout-ihp", run="tile/run.1", folder=str(work / "tile_out"), draft=True)
    names = {f["file"] for f in tile["files"]}
    lef = (work / "tile_out/lef/tt_um_tile.lef").read_text()
    check({"gds/tt_um_tile.gds", "lef/tt_um_tile.lef", "src/tile.v", "info.yaml", "docs/info.md", "reports/drc/report.lyrdb"} <= names and "SIZE 202.080 BY 154.980 ;" in lef and "PIN VGND\n    USE GROUND ;" in lef and "RECT 201.080 0.000 202.080 154.980 ;" in lef
          and 'tiles: "1x1"' in (work / "tile_out/info.yaml").read_text(), f"a run's folder as Tiny Tapeout's repositories have theirs, its LEF by the numbers drawn: {sorted(names)}")


if __name__ == "__main__":
    sys.exit(main())
