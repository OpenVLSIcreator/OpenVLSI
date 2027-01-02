#!/usr/bin/env python3
"""The window under real input: menus clicked, shapes drawn with the mouse, keys pressed, each checked against the database and,
with a GPU, against the pixels on screen. Everything is located through ui_locate, so it clicks what a person would see.

    python3 tools/ui_test.py --app build/OpenVLSI.app/Contents/MacOS/OpenVLSI --mcp build/openvlsi-mcp [--backend qt|os] [--os-input build/os_input] [--keep DIR]

--backend qt: input enters Qt's window-system queue, where the platform's own events enter. Needs no permission; runs offscreen in CI.
--backend os: real macOS events from outside the app (tools/os_input), which take over the mouse while it runs: do not touch it. macOS asks
for Accessibility permission for the terminal; without it this reports that and exits 3. A real window and GPU, so the pixels are checked too.
"""
import argparse
import json
import os
import shutil
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import openvlsi  # noqa: E402

FAILS = []
PASSES = 0

# macOS virtual key codes
KEYCODES = {"a": 0, "s": 1, "d": 2, "f": 3, "h": 4, "g": 5, "z": 6, "x": 7, "c": 8, "v": 9, "b": 11, "q": 12, "w": 13, "e": 14, "r": 15, "y": 16, "t": 17, "o": 31, "u": 32, "i": 34, "p": 35,
            "l": 37, "j": 38, "k": 40, "n": 45, "m": 46, "1": 18, "2": 19, "3": 20, "4": 21, "5": 23, "6": 22, "7": 26, "8": 28, "9": 25, "0": 29,
            "-": 27, ".": 47, "/": 44, " ": 49, "[": 33, "]": 30, "=": 24, "'": 39, ";": 41, ",": 43, "\\": 42,
            "Return": 36, "Esc": 53, "Backspace": 51, "Tab": 48, "Down": 125, "Up": 126, "Left": 123, "Right": 124, "F3": 99}
SHIFTED = {"_": "-", "+": "=", '"': "'", ":": ";", "{": "[", "}": "]", "|": "\\", "(": "9", ")": "0", "$": "4"}  # a US keyboard's shifted characters


def check(ok, what):
    global PASSES
    print(f"  [{'PASS' if ok else 'FAIL'}] {what}", flush=True)
    if ok:
        PASSES += 1
    else:
        FAILS.append(what)


class Hands:
    """One way to act on the window, whichever backend delivers it."""

    def __init__(self, ov, backend, os_input):
        self.ov, self.backend, self.os_input = ov, backend, os_input

    def settle(self):
        for _ in range(200):
            if self.ov.ui_input_pending() == 0:
                break
            time.sleep(0.01)
        time.sleep(0.15 if self.backend == "os" else 0.03)
        for _ in range(100):  # what the events started
            if self.ov.ui_input_pending() == 0:
                return
            time.sleep(0.01)

    def _os(self, *args):
        subprocess.run([self.os_input, *[str(a) for a in args]], check=True)

    def click(self, x, y, modifiers=()):
        if self.backend == "os":
            self._os("click", x, y, *modifiers)
        else:
            self.ov.ui_input(action="click", x=x, y=y, modifiers=list(modifiers))
        self.settle()

    def right(self, x, y):
        """A right click: what it opens stays open, to press an item of it."""
        if self.backend == "os":
            self._os("click", x, y, "right")
        else:
            self.ov.ui_input(action="click", x=x, y=y, button="right")
        self.settle()

    def double(self, x, y):
        if self.backend == "os":
            self._os("double", x, y)
        else:
            self.ov.ui_input(action="double_click", x=x, y=y)
        self.settle()

    def drag(self, x0, y0, x1, y1):
        if self.backend == "os":
            self._os("drag", x0, y0, x1, y1)
        else:
            self.ov.ui_input(action="drag", x=x0, y=y0, x2=x1, y2=y1)
        self.settle()

    def wheel(self, x, y, delta):
        if self.backend == "os":
            self._os("wheel", x, y, delta)
        else:
            self.ov.ui_input(action="wheel", x=x, y=y, delta=delta)
        self.settle()

    def key(self, name):
        if self.backend == "os":
            parts = name.split("+")
            mods = [{"Shift": "shift", "Ctrl": "cmd", "Meta": "ctrl", "Alt": "alt"}[p] for p in parts[:-1]]  # Qt's Ctrl is macOS's Command
            self._os("key", KEYCODES[parts[-1].lower() if len(parts[-1]) == 1 else parts[-1]], *mods)
        else:
            self.ov.ui_input(action="key", key=name)
        self.settle()

    def type(self, text):
        """Text into what has the keyboard: each character as its keys (Shift for capitals and a US keyboard's shifted signs)."""
        if self.backend != "os":
            self.ov.ui_input(action="type", text=text)
            self.settle()
            return
        for ch in text:
            shift = ch.isupper() or ch in SHIFTED
            code = KEYCODES[SHIFTED.get(ch, ch.lower())]
            self._os("key", code, *(["shift"] if shift else []))
        self.settle()

    def at(self, kind, **where):
        r = self.ov.ui_locate(kind=kind, **where)
        return r["cx"], r["cy"]

    def press(self, kind, **where):
        self.click(*self.at(kind, **where))

    def menu(self, title, *items):
        self.press("menu", text=title)
        for item in items:
            self.press("menu_item", text=item)


def run(ov, hands, gpu, work):
    print("Menus and the layout tools", flush=True)
    ov.library_create(library="d", path="d.oalib")
    ov.layout_tech_set(library="d", tech="sg13g2")
    ov.cell_create(library="d", cell="c")
    ov.view_create(library="d", cell="c", view="layout", type="layout")
    w = dict(library="d", cell="c", view="layout")
    ov.editor_open(**w)
    ov.ui_console(visible=False)
    ov.layout_view_window(**w, x0=0, y0=0, x1=10, y1=10)  # microns: a known scale
    state = lambda: ov.layout_view_state(**w)  # noqa: E731
    shapes = lambda: ov.layout_objects_get(**w)["shapes"]  # noqa: E731
    box = lambda s: (min(p[0] for p in s["points"]), min(p[1] for p in s["points"]), max(p[0] for p in s["points"]), max(p[1] for p in s["points"]))  # noqa: E731
    tol = 2 / state()["scale"] + 5  # two pixels, and the grid

    hands.press("tree_item", text="Metal2")
    check(state()["current_layer"] == "10/0", f"a click in the layer panel chooses Metal2: {state().get('current_layer')}")

    hands.press("menu", text="Create")
    check(ov.ui_state()["popup"] == "QMenu", "a click on Create opens its menu")
    hands.press("menu_item", text="Rectangle")
    check(ov.ui_state()["popup"] == "" and state()["tool"] == "rect", "a click on Rectangle starts the tool and closes the menu")

    hands.click(*hands.at("layout_point", x=2000, y=2000))
    check(len(shapes()) == 0, "one click draws nothing yet")
    hands.click(*hands.at("layout_point", x=6000, y=5000))
    made = shapes()
    check(len(made) == 1 and made[0]["layer"] == 10, "the second click draws it, on Metal2")
    if made:
        b = box(made[0])
        check(all(abs(a - e) <= tol for a, e in zip(b, (2000, 2000, 6000, 5000))), f"where the mouse went: {b}")
        check(all(v % 5 == 0 for v in b), "on the manufacturing grid")
    if gpu:
        inside = ov.ui_pixel(x=hands.at("layout_point", x=4000, y=3500)[0], y=hands.at("layout_point", x=4000, y=3500)[1])
        outside = ov.ui_pixel(x=hands.at("layout_point", x=8500, y=8500)[0], y=hands.at("layout_point", x=8500, y=8500)[1])
        check(inside != outside, f"the screen shows it: {inside} inside, {outside} outside")
    hands.key("Esc")
    check(state()["tool"] == "select", "Esc ends the tool")

    hands.click(*hands.at("layout_point", x=4000, y=3500))
    check(state()["selection"] == [made[0]["id"]], f"a click on it selects it: {state()['selection']}, wanted {made[0]['id']}; {state()['status']}, tool {state()['tool']}")
    hands.click(*hands.at("layout_point", x=9000, y=9000))
    check(state()["selection"] == [], "a click on nothing clears the selection")
    hands.click(*hands.at("layout_point", x=4000, y=3500))

    hands.key("m")
    check(state()["tool"] == "move", "M starts Move")
    hands.click(*hands.at("layout_point", x=4000, y=3500))
    hands.click(*hands.at("layout_point", x=5000, y=4500))
    moved = box(shapes()[0])
    check(abs(moved[0] - 3000) <= 2 * tol and abs(moved[1] - 3000) <= 2 * tol, f"two clicks move it by their distance: {moved}")

    before = state()["window"]
    hands.click(*hands.at("layout_point", x=9000, y=9000))
    hands.drag(*hands.at("layout_point", x=9000, y=9000), *hands.at("layout_point", x=1000, y=1000))
    check(state()["selection"] == [made[0]["id"]] and state()["window"] == before and len(shapes()) == 1, f"a drag across it selects it, moving nothing: {state()['selection']}")
    hands.drag(*hands.at("layout_point", x=9000, y=9000), *hands.at("layout_point", x=5000, y=4500))
    check(state()["selection"] == [], "a box that holds only part of it does not")
    hands.key("Right")
    check(state()["window"][0] > before[0] and len(shapes()) == 1, "an arrow key moves the window")
    scale = state()["scale"]
    hands.wheel(*hands.at("layout_point", x=5000, y=5000), 480)
    check(state()["scale"] != scale, f"the wheel zooms: scale {scale:.4f} to {state()['scale']:.4f}")
    ov.layout_view_window(**w, x0=0, y0=0, x1=10, y1=10)

    hands.click(*hands.at("layout_point", x=5000, y=4500))
    hands.menu("Edit", "Delete")
    check(shapes() == [], "Edit > Delete deletes the selection")
    hands.key("u")
    check(len(shapes()) == 1, "U undoes it")
    hands.key("Shift+U")
    check(shapes() == [], "Shift+U redoes it")
    hands.key("u")

    hands.key("p")
    check(state()["tool"] == "path", "P starts Path")
    for x, y in ((1000, 7000), (4000, 7000), (4000, 9000)):
        hands.click(*hands.at("layout_point", x=x, y=y))
    hands.key("Return")
    path = [s for s in shapes() if s["kind"] == "path"]
    check(len(path) == 1 and len(path[0]["points"]) == 3 and path[0]["width"] == 200, "three clicks and Return make a path at the metal's width")

    hands.key("Esc")
    hands.click(*hands.at("layout_point", x=1000, y=7000))
    selected = state()["selection"]
    hands.key("Backspace")
    check(selected and not [s for s in shapes() if s["kind"] == "path"], "Backspace deletes too")
    hands.key("u")

    hands.key("Shift+P")
    for x, y in ((7000, 7000), (9000, 7000)):
        hands.click(*hands.at("layout_point", x=x, y=y))
    hands.double(*hands.at("layout_point", x=9000, y=9000))
    polygons = [s for s in shapes() if s["kind"] == "polygon" and s["points"][0][1] > 6000]
    check(len(polygons) == 1, f"a double click closes a polygon: {[(x['kind'], x['points'][:4]) for x in shapes()]}, tool {state()['tool']}: {state()['status']}")
    hands.key("Esc")

    hands.key("k")
    hands.click(*hands.at("layout_point", x=1000, y=1000))
    hands.click(*hands.at("layout_point", x=4000, y=1000))
    rulers = state()["rulers"]
    check(len(rulers) == 1 and abs(abs(rulers[0][2] - rulers[0][0]) - 3000) <= 2 * tol, f"K and two clicks measure 3 um: {rulers}")
    hands.key("Shift+K")
    check(state()["rulers"] == [], "Shift+K clears it")

    print("The shell", flush=True)
    for stage in ("rtl", "verify", "implement", "test", "simulate", "design"):
        hands.press("rail", text=stage)
        check(ov.ui_state()["stage"] == stage, f"a click on the rail shows {stage}")
    hands.key("Ctrl+3")
    check(ov.ui_state()["stage"] == "simulate", "Ctrl+3 shows the third stage")
    hands.key("Ctrl+1")
    check(ov.ui_state()["stage"] == "design", "Ctrl+1 the first")
    hands.press("console")
    check(ov.ui_state()["console"] is True, "the rail's button opens the command window")
    hands.press("console")
    hands.menu("Options", "Appearance", "Light")
    check(ov.ui_state()["appearance"] == "light", "Options > Appearance > Light, through a submenu")
    if gpu:
        canvas_light = ov.ui_pixel(x=hands.at("layout_point", x=9500, y=500)[0], y=hands.at("layout_point", x=9500, y=500)[1])
    hands.menu("Options", "Appearance", "Dark")
    check(ov.ui_state()["appearance"] == "dark", "and back to Dark")
    if gpu:
        canvas_dark = ov.ui_pixel(x=hands.at("layout_point", x=9500, y=500)[0], y=hands.at("layout_point", x=9500, y=500)[1])
        check(canvas_light != canvas_dark, f"the canvas really changes: {canvas_light}, {canvas_dark}")

    hands.press("rail", text="implement")
    hands.press("button", text="New run…")
    check(ov.ui_state()["modal"] == "New implementation run", f"New run opens its dialog: {ov.ui_state()['modal']!r}")
    hands.press("button", text="Run")
    check(ov.ui_state()["modal"] == "New implementation run", "Run with nothing filled in keeps the dialog open, with why")
    hands.press("button", text="Cancel")
    check(ov.ui_state()["modal"] == "", "Cancel closes it")
    check(ov.flow_list() == [], "and started nothing")

    print("Verilog, by hand", flush=True)
    src = os.path.join(work, "blink.v")
    with open(src, "w") as f:
        f.write("module blink(input clk, output reg q);\n  always @(posedge clk) q <= ~q;\nendmodule\n")
    ov.rtl_design_set(design="blink", verilog=[src], top="blink")
    hands.press("rail", text="rtl")
    hands.press("tree_item", text="blink.v")
    hands.double(*hands.at("tree_item", text="blink.v"))
    check(ov.ui_state()["active_title"] == "blink.v", f"a double click on a file opens it: {ov.ui_state()['active_title']}")
    hands.press("button", text="Check")
    check(ov.rtl_view_state(file=src)["status"] == "No errors", f"Check says so: {ov.rtl_view_state(file=src)['status']}")
    ov.rtl_view_text(file=src, text="module blink(input clk, output reg q);\n  always @(posedge clk) q <= ~r;\nendmodule\n")
    check(ov.rtl_view_state(file=src)["modified"] is True, "an edit is unsaved")
    hands.press("button", text="Check")
    st = ov.rtl_view_state(file=src)
    check(st["modified"] is False and st["problems"] >= 1 and "error" in st["status"], f"Check saves it and lists the mistake: {st}")
    hands.key("Ctrl+S")
    ov.ui_tab_close(title="blink.v")
    hands.press("tab", text="c layout")

    print("A schematic, by hand", flush=True)
    ov.view_create(library="d", cell="c", view="schematic", type="schematic")
    sch = dict(library="d", cell="c", view="schematic")
    ov.editor_open(**sch)
    ov.editor_fit(**sch)
    hands.key("w")
    check(ov.editor_state(**sch)["prompt"].startswith("Wire"), f"W starts a wire, the tab having the keyboard as soon as it opens: {ov.editor_state(**sch)['prompt']!r}, focus {ov.ui_state()['focus']}")
    for x, y in ((-200, 100), (200, 100)):
        hands.click(*hands.at("editor_point", x=x, y=y))
    hands.double(*hands.at("editor_point", x=200, y=-100))
    wires = ov.view_get(**sch)["wires"]
    check(len(wires) == 1 and wires[0]["points"] == [[-200, 100], [200, 100], [200, -100]], f"clicks and a double click draw it, snapped: {wires}")
    hands.key("Esc")

    # A right click, the clipboard and the Properties panel
    ov.cell_create(library="d", cell="amp")
    ov.view_create(library="d", cell="amp", view="symbol", type="symbol")
    ov.shape_add(library="d", cell="amp", view="symbol", kind="rect", points=[[0, 0], [200, 200]])
    ov.pin_add(library="d", cell="amp", view="symbol", name="A", direction="input", x=0, y=100)
    ov.cell_prop_set(library="d", cell="amp", key="params", value={"w": "1u"})
    ov.instance_add(**sch, master_library="d", master_cell="amp", name="M1", x=-600, y=-400)
    ov.editor_fit(**sch)
    placed = lambda: {i["name"]: i for i in ov.view_get(**sch)["instances"]}  # noqa: E731
    hands.right(*hands.at("editor_point", x=-500, y=-300))
    check(ov.ui_state()["popup"] == "QMenu" and ov.editor_state(**sch)["selection"] == [{"kind": "instance", "key": "M1"}], f"a right click on an instance selects it and opens its menu: {ov.ui_state()['popup']!r}")
    hands.press("menu_item", text="Rotate")
    check(placed()["M1"]["orient"] == "R90" and ov.ui_state()["popup"] == "", f"Rotate there turns it: {placed()['M1']['orient']}")
    hands.key("u")
    hands.right(*hands.at("editor_point", x=-500, y=-300))
    hands.press("menu_item", text="Properties")
    hands.double(*hands.at("table_cell", text="w > Value"))
    hands.key("Ctrl+A")
    hands.type("7u")
    hands.key("Return")
    check(placed()["M1"]["params"] == {"w": "7u"}, f"its Properties, a value typed over the cell's default: {placed()['M1']['params']}")
    check(ov.ui_locate(kind="table_cell", text="w > Value")["text"] == "7u", "and the panel shows it")
    if hands.backend != "os":  # a double click whose second press is held a moment, as a hand does
        x, y = hands.at("table_cell", text="Orientation > Value")
        ov.ui_input(action="click", x=x, y=y)
        ov.ui_input(action="press", x=x, y=y)
        hands.settle()
        time.sleep(0.1)
        ov.ui_input(action="release", x=x, y=y)
        hands.settle()
        hands.press("option", text="MX")
        check(placed()["M1"]["orient"] == "MX", f"its orientation, from the list a double click opens: {placed()['M1']['orient']}")
        ov.edit_undo(library="d")
    ov.editor_fit(**sch)  # the panel took some of the window: a point of before may lie outside it now
    hands.click(*hands.at("editor_point", x=-500, y=-300))
    hands.key("Ctrl+C")
    hands.key("Ctrl+V")
    hands.click(*hands.at("editor_point", x=0, y=-300))
    check(sorted(placed()) == ["M1", "M2"] and placed()["M2"]["params"] == {"w": "7u"}, f"Command+C, Command+V and a click place a copy, by the next free name: {sorted(placed())}")
    hands.key("Shift+R")
    check(placed()["M2"]["orient"] == "MY", "Shift+R flips it")
    hands.key("Ctrl+A")
    hands.right(*hands.at("editor_point", x=-500, y=-300))
    hands.press("menu_item", text="Match Pair")
    hands.key("q")
    try:
        ov.ui_locate(kind="table_cell", text="w > Value")
        shown = True
    except Exception:
        shown = False
    check(not shown, "Q puts the Properties away")

    hands.press("tab", text="c layout")
    check(ov.ui_state()["active_title"] == "c layout", "a click on a tab switches to it")
    count = len(shapes())
    ov.layout_view_window(**w, x0=0, y0=0, x1=10, y1=10)
    hands.right(*hands.at("layout_point", x=4000, y=3500))
    hands.press("menu_item", text="Copy")
    for x, y in ((4000, 3500), (4500, 4000)):
        hands.click(*hands.at("layout_point", x=x, y=y))
    check(len(shapes()) == count + 1 and state()["tool"] == "select" and len(state()["selection"]) == 1, "a layout's right-click Copy and two clicks place one more")
    hands.key("Ctrl+X")
    check(len(shapes()) == count, "Command+X takes it away")
    hands.key("Ctrl+V")
    check(state()["tool"] == "paste", f"Command+V holds it at the cursor: {state()['status']}")
    hands.right(*hands.at("layout_point", x=5000, y=5000))
    hands.press("menu_item", text="Rotate")
    hands.click(*hands.at("layout_point", x=5000, y=5000))
    check(len(shapes()) == count + 1, "turned by the right-click menu and placed by a click")
    hands.key("Backspace")
    hands.press("tab_close", text="c schematic")
    check("c schematic" not in ov.ui_state()["tabs"], "its close button closes it")

    print("The hierarchy editor", flush=True)
    part = lambda cell, view="schematic": dict(library="d", cell=cell, view=view)  # noqa: E731
    ov.cell_create(library="d", cell="r")
    ov.view_create(**part("r", "symbol"), type="symbol")
    for pin, y in (("P", 100), ("N", -100)):
        ov.pin_add(**part("r", "symbol"), name=pin, direction="inputOutput", x=0, y=y)
    ov.cell_prop_set(library="d", cell="r", key="spice", value={"prefix": "R", "template": "[|P] [|N] 1k"})
    ov.cell_create(library="d", cell="div")
    ov.view_create(**part("div"), type="schematic")
    for name, y, top, bottom in (("R1", 300, "a", "m"), ("R2", -300, "m", "b")):
        ov.instance_add(**part("div"), master_library="d", master_cell="r", name=name, x=0, y=y)
        ov.label_add(**part("div"), name=top, x=0, y=y + 100)
        ov.label_add(**part("div"), name=bottom, x=0, y=y - 100)
    for pin, y in (("a", 600), ("b", -600)):
        ov.pin_add(**part("div"), name=pin, direction="inputOutput", x=-500, y=y)
    ov.symbol_generate(library="d", cell="div")
    ov.view_create(**part("div", "extracted"), type="extracted")
    ov.prop_set(**part("div", "extracted"), key="ports", value=["a", "b"])
    ov.prop_set(**part("div", "extracted"), key="netlist", value="Rlayout a b 2.2k\n")
    ov.cell_create(library="d", cell="bench")
    ov.view_create(**part("bench"), type="schematic")
    ov.instance_add(**part("bench"), master_library="d", master_cell="div", name="X1", x=0, y=0)
    for pin in ov.view_get(**part("div", "symbol"))["pins"]:
        ov.label_add(**part("bench"), name="n_" + pin["name"], x=pin["at"][0], y=pin["at"][1])
    ov.view_create(**part("bench", "config"), type="config")
    cfg = part("bench", "config")
    uses = lambda cell: next((c.get("uses", "none") for c in ov.config_get(**cfg)["cells"] if c["cell"] == cell), None)  # noqa: E731
    ov.editor_open(**cfg)
    check(ov.ui_state()["active_title"] == "bench config" and ov.config_get(**cfg)["top"] == "", "a config view opens as a tab, with no top yet")
    hands.press("button", text="Apply")
    check(ov.config_get(**cfg)["top"] == "d/bench/schematic" and uses("div") == "schematic" and uses("r") == "spice",
          f"Apply writes the top it offered, and the cells resolve: {ov.config_get(**cfg)}")
    hands.press("field", text="Bind div")
    check(ov.ui_state()["popup"] != "", f"a click on a cell's Bind to opens its list: {ov.ui_state()['popup']!r}")
    hands.press("option", text="extracted")
    check(ov.ui_state()["popup"] == "" and ov.config_get(**cfg)["bindings"] == {"d/div": "extracted"} and uses("div") == "extracted" and uses("r") is None,
          f"a click on extracted binds the cell: {ov.config_get(**cfg)['bindings']}")
    check("Rlayout a b 2.2k" in ov.netlist(**cfg), "and the netlist is the extraction's")
    hands.press("field", text="Bind div")
    hands.press("option", text="(view list)")
    check(ov.config_get(**cfg)["bindings"] == {} and uses("div") == "schematic", "choosing (view list) unbinds it")
    hands.press("field", text="View list")
    hands.key("Ctrl+A")
    ov.ui_input(action="type", text="extracted schematic spice")
    hands.settle()
    hands.key("Return")
    check(ov.config_get(**cfg)["viewList"] == ["extracted", "schematic", "spice"] and uses("div") == "extracted", f"a view list typed and entered is written: {ov.config_get(**cfg)['viewList']}")
    hands.press("tab_close", text="bench config")
    unbound = [x["text"] for x in ov.ui_actions() if not x["command"]]
    check(unbound == [], f"and every control there names its command {unbound}")

    print("Menus and a form's choices", flush=True)
    hands.press("tab", text="Start")
    hands.menu("File", "New View…")
    check(ov.ui_state()["modal"] == "view_create", f"File > New View… opens its form: {ov.ui_state()['modal']!r}")

    hands.right(*hands.at("field", text="library"))
    hands.press("menu_item", text="d")
    check(ov.ui_locate(kind="field", text="library").get("text") == "d", "a right click on a field offers the workspace's libraries; one chosen fills it")
    hands.right(*hands.at("field", text="cell"))
    hands.press("menu_item", text="c")
    check(ov.ui_locate(kind="field", text="cell").get("text") == "c", "and the cell field then offers that library's cells")
    hands.press("button", text="Cancel")
    for menu, item, title in (("Help", "Command Reference", "Command Reference"), ("Help", "User Guide", "User Guide"), ("Options", "Keyboard Shortcuts…", "Keyboard Shortcuts")):
        hands.menu(menu, item)
        check(ov.ui_state()["active_title"] == title, f"{menu} > {item} shows it in a tab: {ov.ui_state()['active_title']!r}")
        hands.press("tab_close", text=title)
    check(ov.ui_input_dropped() == 0, f"no input went nowhere: {ov.ui_input_dropped()} dropped")

    print("A process kit, by hand", flush=True)

    def choose(field, value):  # one entry of a form's list
        hands.press("field", text=field)
        hands.press("option", text=value)
    hands.menu("File", "New Process Kit…")
    hands.press("field", text="kit")
    hands.type("hand")
    choose("extends", "ihp-sg13g2")
    hands.press("button", text="Run")
    check([k["extends"] for k in ov.kit_list() if k["name"] == "hand" and k["ok"]] == ["ihp-sg13g2"], "New Process Kit… makes one that extends SG13G2, chosen from the list")
    check(ov.ui_state()["active_title"] == "hand kit", f"and opens it in the kit editor: {ov.ui_state()['active_title']!r}")

    def metals():
        return {x["layer"]: x["min_width_um"] for x in ov.kit_get(kit="hand")["layout"]["metals"]}

    def cell(where, value, enter=True):  # double-click, all of it replaced, Return
        hands.double(*hands.at("table_cell", text=where))
        hands.key("Ctrl+A")
        hands.type(value)
        if enter:
            hands.key("Return")
    hands.press("tree_item", text="Metals")
    cell("Metal2 > min width (µm)", "0.4")
    check(metals()["Metal2"] == 0.4 and metals()["Metal3"] == 0.2, f"a double-click on a width and a number change it: {metals()}")
    cell("Metal3 > min width (µm)", "0.203")
    said = ov.ui_locate(kind="field", text="Kit state")["text"]
    check(said.startswith("One problem"), f"one off the grid is a problem, and says so: {said[:60]!r}")
    hands.press("tree_item", text="Vias")
    hands.press("tree_item", text="layout.metals[2].min_width_um")
    check(ov.kit_view(kit="hand")["part"] == ["layout", "metals"], "a click on the problem goes back to the metals")
    hands.key("Ctrl+Z")
    check(metals()["Metal3"] == 0.2 and ov.ui_locate(kind="field", text="Kit state")["text"].startswith("Sound"), "Undo takes it back")
    hands.press("tree_item", text="Rules")
    hands.press("button", text="Add Row")
    hands.type("M2.x")
    hands.key("Return")
    hands.double(*hands.at("table_cell", text="M2.x > check"))
    hands.press("option", text="width")
    hands.double(*hands.at("table_cell", text="M2.x > layer"))
    hands.press("option", text="Metal2")
    cell("M2.x > distance (µm)", "0.5")
    check(ov.kit_get(kit="hand", own=True)["layout"]["rules"] == [{"name": "M2.x", "check": "width", "layer": "Metal2", "um": 0.5}], f"Add Row and three choices make a design rule: {ov.kit_get(kit='hand', own=True)['layout'].get('rules')}")
    hands.press("button", text="Take Out Row")
    check("rules" not in ov.kit_get(kit="hand", own=True)["layout"], "Take Out Row takes it out")
    hands.press("tab_close", text="hand kit")
    check("hand" in ov.layout_tech_get(), "and its process is there to attach")

    print("Script consoles", flush=True)
    hands.menu("Tools", "Tcl Console")
    check(ov.ui_state()["active_title"] == "Tcl", f"Tools > Tcl Console opens a tab: {ov.ui_state()['active_title']!r}")
    hands.press("field", text="Tcl input")
    cells = len(ov.cell_list(library="d"))
    hands.type("set n [llength [cell_list -library d]]")
    hands.key("Return")
    hands.type("cell_create -library d -cell from_tcl")
    hands.key("Return")
    log = ov.ui_locate(kind="field", text="Tcl output").get("text", "")
    check("from_tcl" in ov.cell_list(library="d") and f"\n{cells}\n" in log, f"typed Tcl runs the app's commands and shows their results: {log[-120:]!r}")
    hands.key("Up")
    check(ov.ui_locate(kind="field", text="Tcl input")["text"] == "cell_create -library d -cell from_tcl", "Up brings back the last line")
    hands.menu("Tools", "Python Console")
    for _ in range(100):  # python3 starts and connects first
        if ov.ui_state()["active_title"] == "Python":
            break
        time.sleep(0.1)
    check(ov.ui_state()["active_title"] == "Python", f"Tools > Python Console opens a tab: {ov.ui_state()['active_title']!r}")
    hands.press("field", text="Python input")
    hands.type('for c in ov.cell_list(library="d"):')
    hands.key("Return")
    hands.type('    print("cell", c)')
    hands.key("Return")
    hands.key("Return")  # the block ends on an empty line, as in python's own prompt
    for _ in range(50):  # python answers on its own time
        log = ov.ui_locate(kind="field", text="Python output").get("text", "")
        if "cell from_tcl" in log:
            break
        time.sleep(0.1)
    check("cell c" in log and "cell from_tcl" in log, f"a typed Python block runs against the app: {log[-120:]!r}")
    for title in ("Python", "Tcl"):
        hands.press("tab_close", text=title)

    print("S parameters on a Smith chart", flush=True)
    for name, spice in (("prt", {"prefix": "V", "template": "[|P] [|N] portnum 1"}), ("load", {"prefix": "R", "template": "[|P] [|N] 50"})):
        ov.cell_create(library="d", cell=name)
        ov.view_create(**part(name, "symbol"), type="symbol")
        for pin, y in (("P", 100), ("N", -100)):
            ov.pin_add(**part(name, "symbol"), name=pin, direction="inputOutput", x=0, y=y)
        ov.cell_prop_set(library="d", cell=name, key="spice", value=spice)
    ov.cell_create(library="d", cell="match")
    ov.view_create(**part("match"), type="schematic")
    for name, master, x in (("P1", "prt", 0), ("R1", "load", 500)):
        ov.instance_add(**part("match"), master_library="d", master_cell=master, name=name, x=x, y=0)
        for net, y in (("in", 100), ("gnd!", -100)):
            ov.label_add(**part("match"), name=net, x=x, y=y)
    srun = ov.simulate(**part("match"), cards=[".sp dec 5 1meg 1g"])["run"]
    ov.waveform_add(run=srun, expression="SP(1, 1)")
    hands.press("button", text="Smith Chart")
    check(ov.waveform_state(run=srun)["smith"], "Smith Chart, pressed on the viewer's toolbar, turns the plot into one")
    hands.press("plot")
    row = ov.waveform_state(run=srun)["readout"][1]
    check(row[0] == "SP(1, 1)" and row[1].endswith("z = 1"), f"a click at its centre reads a matched load: {row}")
    hands.press("button", text="Smith Chart")
    ov.waveform_cursor(run=srun, cursor="B", x=1e8)
    now = ov.waveform_state(run=srun)
    check(not now["smith"] and now["readout"][0][2] == "100M", f"pressed again, back to its frequency; waveform_cursor places B: {now['readout'][0]}")
    hands.press("tab_close", text=ov.ui_state()["active_title"])

    print("Waveforms: the results' tree, strips, markers, the calculator, a saved setup", flush=True)
    for name, spice in (("wres", {"prefix": "R", "template": "[|P] [|N] 1k"}), ("wcap", {"prefix": "C", "template": "[|P] [|N] 1n"}),
                        ("wsrc", {"prefix": "V", "template": "[|P] [|N] dc 0 pulse(0 1 0 1n 1n 1 2)"})):
        ov.cell_create(library="d", cell=name)
        ov.view_create(**part(name, "symbol"), type="symbol")
        for pin, y in (("P", 100), ("N", -100)):
            ov.pin_add(**part(name, "symbol"), name=pin, direction="inputOutput", x=0, y=y)
        ov.cell_prop_set(library="d", cell=name, key="spice", value=spice)
    ov.cell_create(library="d", cell="wrc")
    ov.view_create(**part("wrc"), type="schematic")
    for name, master, x, top, bottom in (("V1", "wsrc", 0, "in", "gnd!"), ("R1", "wres", 500, "in", "out"), ("C1", "wcap", 1000, "out", "gnd!")):
        ov.instance_add(**part("wrc"), master_library="d", master_cell=master, name=name, x=x, y=0)
        ov.label_add(**part("wrc"), name=top, x=x, y=100)
        ov.label_add(**part("wrc"), name=bottom, x=x, y=-100)
    wrun = ov.simulate(**part("wrc"), cards=[".tran 10n 10u"])["run"]
    ov.waveform_open(run=wrun)
    state = lambda: ov.waveform_state(run=wrun)

    def on_strip(strip, fx, fy):  # a point of a strip, as fractions of it
        plot = ov.ui_locate(kind="plot")
        s = state()["strips"][strip]
        return plot["x"] + s["x"] + s["width"] * fx, plot["y"] + s["y"] + s["height"] * fy

    hands.double(*hands.at("tree_item", text="Transient Analysis > out"))
    check(state()["traces"] == ["VT(out)"], f"a double click on a signal of the tree plots it: {state()['traces']}")
    plot = ov.ui_locate(kind="plot")
    hands.drag(*hands.at("tree_item", text="Transient Analysis > in"), plot["cx"], plot["y"] + plot["height"] - 8)
    check(len(state()["strips"]) == 2 and state()["traces"] == ["VT(out)", "VT(in)"], f"a signal dragged below the plot gets a strip of its own: {state()['strips']}")
    hands.click(*on_strip(0, 0.2, 0.9))
    hands.key("V")
    hands.click(*on_strip(0, 0.6, 0.9))
    now = state()
    check(len(now["markers"]) == 1 and abs(now["markers"][0]["x"] - 2e-6) < 1e-7, f"V drops a vertical marker under the pointer's last place: {now['markers']}")
    x0, y0 = on_strip(0, 0.2, 0.5)
    x1, _ = on_strip(0, 0.5, 0.5)
    hands.drag(x0, y0, x1, y0)
    check(abs(state()["markers"][0]["x"] - 5e-6) < 1e-7, f"and a drag moves it: {state()['markers'][0]['x']}")
    hands.drag(*on_strip(0, 0.6, 0.6), *on_strip(0, 0.9, 0.62))
    check(5.9e-6 < state()["x"][0] < 6.1e-6 and 8.9e-6 < state()["x"][1] < 9.1e-6, f"a drag zooms across: {state()['x']}")
    hands.key("Shift+Z")
    check(state()["x"][0] == 0, f"Shift+Z takes the zoom back: {state()['x']}")
    hands.menu("Axes", "Join Strips")
    check(len(state()["strips"]) == 1, "Axes > Join Strips")
    hands.menu("Axes", "Split Strips")
    check(len(state()["strips"]) == 2, "Axes > Split Strips")
    top = state()["strips"][0]
    at = on_strip(0, 0.8, (top["to"] - 1.0) / (top["to"] - top["from"]))  # out has all but reached 1 V there
    hands.drag(*at, *on_strip(1, 0.8, 0.5))
    check(len(state()["strips"]) == 1, f"a curve dragged into the other strip joins it: {state()['strips']}")
    hands.menu("Waveform", "Calculator")
    hands.press("tree_item", text="Transient Analysis > out")
    check(ov.waveform_calculator(run=wrun)["expression"] == "VT(out)", "with the calculator open a click on a signal puts it in the expression")
    hands.press("field", text="Expression")
    hands.key("Ctrl+A")
    hands.type("ymax(VT(in))")
    hands.key("Return")
    check(ov.waveform_calculator(run=wrun)["history"][0] == "ymax(VT(in)) = 1", f"typed and evaluated: {ov.waveform_calculator(run=wrun)['history']}")
    hands.press("button", text="Evaluate")
    check(len(ov.waveform_calculator(run=wrun)["history"]) == 2, "Evaluate does the same")
    hands.menu("Waveform", "Calculator")
    hands.press("tab", text="Markers")
    check(hands.ov.ui_locate(kind="table_cell", text="M1 > Kind")["text"] == "vertical", "the markers' table lists it")
    hands.press("tab", text="Table")
    ov.waveform_panel(run=wrun, panel="table")
    check(ov.ui_locate(kind="table_cell", text="0 > time")["text"] == "0", "the traces as a table")
    hands.menu("Waveform", "Save Plot Setup…")
    hands.key("Ctrl+A")
    hands.type("mine")
    hands.key("Return")
    hands.menu("Waveform", "Clear")
    check(state()["traces"] == [], "Clear")
    hands.menu("Waveform", "Open Plot Setup…")
    hands.key("Return")
    check(state()["traces"] == ["VT(out)", "VT(in)"] and len(state()["markers"]) == 1, f"the saved setup opens with its marker: {state()['traces']}")
    hands.press("tab_close", text=ov.ui_state()["active_title"])

    print("Menu items of one's own", flush=True)
    ov.menu_item_set(menu="My Tools", text="Describe this cell", command="console_eval", arguments={"language": "tcl", "code": "puts {cell {cell} of {library}}"})
    ov.menu_item_set(menu="My Tools", text="New cell here", command="cell_create", arguments={"library": "{library}"}, key="Ctrl+Alt+9")
    check("My Tools" in ov.ui_state()["menus"] and os.path.isfile(os.path.join(work, "openvlsi.menus.json")), f"a script adds a menu, kept beside the workspace: {ov.ui_state()['menus']}")
    ov.editor_open(**part("div"))
    hands.menu("My Tools", "Describe this cell")
    hands.settle()
    check("cell div of d" in ov.ui_locate(kind="field", text="Tcl output").get("text", ""), f"its item, clicked, runs its script on the open cellview: {ov.ui_locate(kind='field', text='Tcl output').get('text', '')[-60:]!r}")
    hands.press("tab", text="div schematic")
    hands.menu("My Tools", "New cell here")
    check(ov.ui_state()["modal"] == "cell_create", f"one whose command needs more opens its form: {ov.ui_state()['modal']!r}")
    hands.press("field", text="cell")
    hands.type("fromMenu")
    hands.press("button", text="Run")
    check("fromMenu" in ov.cell_list(library="d"), "filled and run, it does it")
    for item, why in (({"command": "no_such"}, "no command"), ({"command": "cell_create", "arguments": {"colour": 1}}, "takes no 'colour'"), ({"command": "cell_create", "key": "Ctrl+Alt+9"}, "New cell here's")):
        try:
            ov.menu_item_set(menu="My Tools", text="Bad", **item)
            said = ""
        except Exception as e:  # noqa: BLE001
            said = str(e)
        check(why in said, f"an item that could not work is refused: {said!r}")
    ov.menu_item_remove(menu="My Tools", text="New cell here")
    ov.menu_item_remove(menu="My Tools", text="Describe this cell")
    check("My Tools" not in ov.ui_state()["menus"] and ov.menu_items() == [], "taken out, the menu goes with the last of them")
    for title in [t for t in ov.ui_state()["tabs"] if t in ("Tcl", "div schematic")]:
        hands.press("tab_close", text=title)

    print("A matched pair, by hand", flush=True)
    ov.library_create(library="sg13g2", path="fakepdk.oalib")  # the PDK's transistor by name: enough to say two are matched
    ov.cell_create(library="sg13g2", cell="sg13_lv_nmos")
    ov.view_create(library="sg13g2", cell="sg13_lv_nmos", view="symbol", type="symbol")
    ov.shape_add(library="sg13g2", cell="sg13_lv_nmos", view="symbol", kind="rect", layer="device", points=[[-50, -50], [50, 50]])
    ov.cell_create(library="d", cell="dp")
    dp = part("dp")
    ov.view_create(**dp, type="schematic")
    for name, x in (("M1", 0), ("M2", 400)):
        ov.instance_add(**dp, master_library="sg13g2", master_cell="sg13_lv_nmos", name=name, x=x, y=0)
    ov.editor_open(**dp)
    ov.editor_fit(**dp)
    hands.click(*hands.at("editor_point", x=0, y=0))
    hands.click(*hands.at("editor_point", x=400, y=0), modifiers=["shift"])
    hands.key("Shift+M")
    check([c["instances"] for c in ov.constraint_list(**dp)] == [["M1", "M2"]], f"two transistors clicked, Shift+M matches them: {ov.constraint_list(**dp)}, {ov.editor_state(**dp)}")
    hands.menu("Edit", "Unmatch")
    check(ov.constraint_list(**dp) == [], "Edit > Unmatch takes it back")
    hands.press("tab_close", text="dp schematic")

    print("A guard ring, a chop, and a proof, by hand", flush=True)
    ov.cell_create(library="d", cell="ringed")
    r = dict(library="d", cell="ringed", view="layout")
    ov.view_create(**r, type="layout")
    ov.layout_shape_add(**r, layer="Metal2", kind="rect", points=[[2000, 4000], [8000, 5000]])
    ov.editor_open(**r)
    ov.layout_view_window(**r, x0=0, y0=0, x1=10, y1=10)
    objects = lambda: ov.layout_objects_get(**r)  # noqa: E731
    hands.key("Shift+G")
    check(ov.ui_state()["modal"] == "" and "select" in ov.layout_view_state(**r)["status"], f"Shift+G with nothing chosen says what to do: {ov.layout_view_state(**r)['status']!r}")
    hands.click(*hands.at("layout_point", x=5000, y=4500))
    hands.key("Shift+S")
    check(ov.ui_state()["modal"] == "layout_chop", f"Shift+S with a rectangle chosen opens Chop's form: {ov.ui_state()['modal']!r}")
    hands.press("field", text="window")
    hands.type("[4000, 3000, 5000, 6000]")
    hands.press("button", text="Run")
    left = sorted(box(s) for s in objects()["shapes"])
    check(left == [(2000, 4000, 4000, 5000), (5000, 4000, 8000, 5000)], f"its window typed and Run pressed, the rectangle is in two: {left}")
    ov.layout_shape_add(**r, layer="Metal2", kind="rect", points=[[4000, 4000], [5000, 5000]])
    hands.key("Ctrl+A")
    hands.key("Shift+M")
    left = sorted(box(s) for s in objects()["shapes"])
    check(left == [(2000, 4000, 8000, 5000)] and len(ov.layout_view_state(**r)["selection"]) == 1, f"the gap filled, all chosen and Shift+M: one rectangle again, chosen: {left}")
    hands.right(*hands.at("layout_point", x=5000, y=4500))
    hands.press("menu_item", text="Make Cell…")
    hands.type("strip")
    hands.key("Return")
    made = objects()
    check(made["shapes"] == [] and [(i["cell"], i["at"]) for i in made["instances"]] == [("strip", [2000, 4000])], f"right-click, Make Cell… and a name: the rectangle is a cell, placed where it was: {made}")
    hands.menu("Hierarchy", "Flatten One Level")
    made = objects()
    check([box(s) for s in made["shapes"]] == [(2000, 4000, 8000, 5000)] and made["instances"] == [], f"Hierarchy > Flatten One Level puts it back: {made}")
    hands.key("u")
    hands.click(*hands.at("layout_point", x=5000, y=4500))
    hands.key("x")
    strip = dict(library=r["library"], cell="strip", view="layout")
    here = ov.layout_view_state(**strip)
    check(ov.ui_state()["active_title"] == "strip layout" and here["in_place"][0]["cell"] == r["cell"], f"X edits the cell in place: {ov.ui_state()['active_title']}, {here.get('in_place')}")
    hands.key("p")
    hands.press("field", text="Width (µm)")
    hands.type("0.6")
    hands.key("Return")
    for x, y in ((0, 2000), (3000, 2100)):
        hands.click(*hands.at("layout_point", x=x, y=y))
    hands.key("Return")
    wires = [s for s in ov.layout_objects_get(**strip)["shapes"] if s["kind"] == "path"]
    check(len(wires) == 1 and wires[0]["width"] == 600 and wires[0]["points"][0][1] == wires[0]["points"][1][1], f"a width typed in the strip over the canvas, two clicks and Return: a level wire of 0.6 um: {wires}")
    hands.key("Esc")
    hands.key("n")
    hands.click(*hands.at("layout_point", x=1500, y=500))
    check(ov.layout_view_state(**strip)["marked_nets"] == 1, f"N and a click light up a net: {ov.layout_view_state(**strip)['status']}")
    hands.key("Esc")
    hands.key("Shift+N")
    check(ov.layout_view_state(**strip)["marked_nets"] == 0, "Shift+N clears it")
    hands.key("u")
    hands.key("Shift+B")
    check(ov.ui_state()["active_title"] == f"{r['cell']} layout", "Shift+B goes back")
    check("in_place" not in ov.layout_view_state(**strip), "and the cell stands alone again")
    ov.editor_open(**r)  # asking a view brings its tab to the front
    hands.click(*hands.at("layout_point", x=5000, y=4500))
    hands.menu("Hierarchy", "Flatten One Level")
    made = objects()
    check(len(made["shapes"]) == 1, f"and flattened again: {made}, {ov.layout_view_state(**r)['selection']} {ov.layout_view_state(**r)['status']!r}")
    ov.layout_chop(**r, shapes=[made["shapes"][0]["id"]], window=[4000, 3000, 5000, 6000])
    hands.click(*hands.at("layout_point", x=3000, y=4500))
    hands.menu("Create", "Guard Ring…")
    check(ov.ui_state()["modal"] == "layout_guard_ring", f"Create > Guard Ring… opens its form: {ov.ui_state()['modal']!r}")
    hands.press("button", text="Run")
    rings = [i["cell"] for i in objects()["instances"]]
    check(ov.ui_state()["modal"] == "" and len(rings) == 1 and rings[0].startswith("guard_ptap_"), f"Run draws the ring around it: {rings}")
    hands.key("u")
    check(objects()["instances"] == [], "U takes it away")
    hands.key("Shift+D")
    check(ov.ui_state()["modal"] == "layout_device", f"Shift+D opens Device's form: {ov.ui_state()['modal']!r}")
    choose("device", "rppd")
    hands.press("field", text="params")
    hands.type('{"w": "0.5u", "l": "2u"}')
    hands.press("button", text="Run")
    hands.click(*hands.at("layout_point", x=9000, y=9000))
    hands.key("Esc")
    check([i["cell"] for i in objects()["instances"]] == ["rppd_w500_l2000"], f"a device of the kit, chosen from its list, drawn and placed where clicked: {objects()['instances']}")

    if any(x["name"] == "yosys" and x["found"] for x in ov.flow_tools()):
        proof = os.path.join(work, "proof.v")
        with open(proof, "w") as f:
            f.write("module proof(input clk, input rst, output reg [3:0] n);\n  always @(posedge clk) if (rst) n <= 0; else if (n < 9) n <= n + 1;\n`ifdef FORMAL\n  always @(posedge clk) begin\n"
                    "    holds: assert (n < 10);\n    breaks: assert (n < 7);\n  end\n`endif\nendmodule\n")
        ov.rtl_design_set(design="proof", verilog=[proof], top="proof")
        hands.press("rail", text="rtl")
        hands.double(*hands.at("tree_item", text="proof.v"))
        hands.press("button", text="Prove")
        for _ in range(200):
            done = [x for x in ov.formal_list() if x["design"] == "proof" and x["state"] != "running"]
            if done:
                break
            time.sleep(0.1)
        time.sleep(1.5)  # the tab looks once a second
        verdict = ov.formal_view(run="proof/properties.1")
        check(ov.ui_state()["active_title"] == "proof properties.1" and verdict == "1 of 2 hold", f"Prove, pressed in the source's tab, opens the proof: {ov.ui_state()['active_title']!r}, {verdict!r}")
        hands.press("button", text="Show Source")
        check(ov.ui_state()["active_title"] == "proof.v" and ov.rtl_view_state(file=proof)["line"] == 6, f"and Show Source goes to the assertion that breaks: line {ov.rtl_view_state(file=proof)['line']}")
        hands.press("rail", text="verify")
        hands.press("button", text="Prove Properties…")
        check(ov.ui_state()["modal"] == "formal_prove", f"the Verify stage has a form for it too: {ov.ui_state()['modal']!r}")
        hands.press("button", text="Cancel")
        hands.press("rail", text="implement")
        hands.press("button", text="New run…")
        for name, text in (("Design", "x1"), ("Top module", "proof"), ("Source path", proof)):
            hands.press("field", text=name)
            hands.key("Ctrl+A")
            hands.type(text)
        hands.key("Return")
        hands.press("button", text="More options")  # the seldom used fields are folded away
        hands.press("field", text="Explore")
        hands.type("PLACE_DENSITY")
        hands.press("button", text="Run")
        check("Explore is NAME=value" in ov.ui_locate(kind="field", text="Error").get("text", "") and ov.flow_explore_list() == [], "New run's Explore field says how to write a sweep, and starts nothing it cannot read")
        hands.press("field", text="Explore")
        hands.key("Ctrl+A")
        hands.key("Backspace")
        hands.press("field", text="Blocks")
        hands.type("x1/run.9")
        hands.press("button", text="Run")
        check("no implementation run 'x1/run.9'" in ov.ui_locate(kind="field", text="Error").get("text", "") and ov.flow_list() == [], f"and its Blocks field refuses a run that is not there: {ov.ui_locate(kind='field', text='Error').get('text', '')!r}")
        hands.press("button", text="Cancel")
        for title in ("proof properties.1", "proof.v"):
            hands.press("tab_close", text=title)

    print("Jobs", flush=True)
    # a job of another process (this one), as a script's or an agent's is: its directory, its record, its growing log
    job = os.path.join(work, "testing", "watched", "run.1")
    os.makedirs(job)
    def record(**more):
        with open(job + ".tmp", "w") as f:
            json.dump({"run": "watched/run.1", "name": "watched", "kind": "testbench", "state": "running", "pid": os.getpid(), "started": time.time(), **more}, f)
        os.replace(job + ".tmp", os.path.join(job, "run.json"))
    def until(what):
        for _ in range(100):
            if what():
                return True
            time.sleep(0.1)
        return False
    field = lambda name: ov.ui_locate(kind="field", text=name).get("text", "")
    hands.menu("Tools", "Jobs")
    log = open(os.path.join(job, "sim.log"), "w")
    print("compiling", file=log, flush=True)
    record()
    def there():
        try:
            return ov.ui_locate(kind="button", text="Jobs: 1 running")  # (a row that only holds the word, as Write a first testbench, is no job)
        except openvlsi.OpenVlsiError:
            return None
    check(until(there), "a job another process started appears in Jobs by itself")
    hands.press("tree_item", text="Test")
    check(until(lambda: "compiling" in field("Job log")), f"chosen, it shows what it has printed: {field('Job log')!r}")
    print("vector 63 passed", file=log, flush=True)
    check(until(lambda: "vector 63 passed" in field("Job log")) and field("Job log").count("compiling") == 1, f"and what it prints next, as it comes: {field('Job log')!r}")
    record(state="done", passed=True, finished=time.time() + 5)
    listed = lambda: [j for j in ov.jobs_list() if j["job"] == "testing/watched/run.1"][0]
    check(until(lambda: listed().get("result") == "passed"), f"its end is in the list: {listed()}")
    hands.press("tab", text="Commands")
    check(until(lambda: "Test watched (testing/watched/run.1) passed" in field("Command log")), f"and in the command log: {field('Command log')[-160:]!r}")
    log.close()
    ov.ui_console(visible=False)
    for title in [t for t in ov.ui_state()["tabs"] if t != "Start"]:
        try:
            ov.ui_tab_close(title=title)
        except openvlsi.OpenVlsiError:
            pass

    print("A device's form, the table of devices, moving with wires, stubs and marked nets, by hand", flush=True)
    ov.kit_install(kit="ihp-sg13g2", library="sgkit")
    ov.cell_create(library="d", cell="formed")
    f = part("formed")
    ov.view_create(**f, type="schematic")
    for name, x in (("M1", 0), ("M2", 600)):
        ov.instance_add(**f, master_library="sgkit", master_cell="sg13_lv_nmos", name=name, x=x, y=0)
    ov.editor_open(**f)
    ov.editor_fit(**f)
    placed = lambda: {i["name"]: i for i in ov.view_get(**f)["instances"]}  # noqa: E731
    cell = lambda text: ov.ui_locate(kind="table_cell", text=text)["text"]  # noqa: E731

    def typed(where, text):
        hands.double(*hands.at("table_cell", text=where))
        hands.key("Ctrl+A")
        hands.type(text)
        hands.key("Return")

    hands.click(*hands.at("editor_point", x=0, y=0))
    hands.key("q")
    typed("Fingers > Value", "4")
    typed("Width per finger (m) > Value", "2u")
    check(placed()["M1"]["params"] == {"ng": "4", "w": "8u"} and cell("Total effective width (m) > Value") == "8u", f"the form: fingers and a finger's width typed, the total follows: {placed()['M1']['params']}")
    typed("Gate length (m) > Value", "1n")
    check("l" not in placed()["M1"]["params"] and cell("Gate length (m) > Value") == "0.13u", f"a length under the least is refused and goes back: {placed()['M1']['params']}")
    hands.key("q")

    hands.menu("View", "Device Table")
    typed("M2 > Total width (m)", "3u")
    check(placed()["M2"]["params"] == {"w": "3u"}, f"View > Device Table: a cell typed over: {placed()['M2']['params']}")
    hands.click(*hands.at("table_cell", text="M2 > Total width (m)"))
    check(ov.editor_state(**f)["selection"] == [{"kind": "instance", "key": "M2"}], "the row selects the instance in the drawing")
    hands.press("field", text="Filter devices")
    hands.type("M2")
    check(ov.editor_device_table(**f)["rows"] == ["M2"], "the filter leaves what holds the text")
    hands.key("Ctrl+A")
    hands.key("Backspace")
    hands.click(*hands.at("table_cell", text="M1 > Total width (m)"))
    hands.click(*hands.at("table_cell", text="M2 > Total width (m)"), modifiers=["shift"])
    hands.press("button", text="Copy Down")
    check(placed()["M2"]["params"]["w"] == "8u", f"Copy Down takes the first row's value to the others: {placed()['M2']['params']}")
    hands.menu("View", "Device Table")
    ov.editor_fit(**f)

    ov.instance_stubs(**f, instances=["M2"])
    wires = len(ov.view_get(**f)["wires"])
    nets = lambda: sorted(sorted(f"{t.get('instance', '')}.{t['pin']}" for t in n["terminals"]) + [n["name"]] for n in ov.schematic_check(**f)["nets"])  # noqa: E731
    before = nets()
    ov.editor_fit(**f)
    hands.click(*hands.at("editor_point", x=600, y=0))
    hands.key("m")
    hands.click(*hands.at("editor_point", x=600, y=0))
    hands.click(*hands.at("editor_point", x=900, y=200))
    check(placed()["M2"]["at"] == [900, 200] and nets() == before and len(ov.view_get(**f)["wires"]) == wires, f"M and two clicks move it with its stubs: {placed()['M2']['at']}")
    hands.key("m")
    hands.key("F3")
    check(ov.ui_state()["focus"] == "QComboBox", f"F3 gives the keyboard to Move's option: {ov.ui_state()['focus']}")
    hands.key("Esc")
    hands.key("Esc")

    ov.editor_fit(**f)
    hands.click(*hands.at("editor_point", x=0, y=0))
    hands.menu("Create", "Wire Stubs…")
    hands.press("field", text="Prefix")
    hands.type("left_")
    hands.press("button", text="OK")
    named = sorted(l["name"] for l in ov.view_get(**f)["labels"])
    check(all(n in named for n in ("left_D", "left_G", "left_S", "left_B")), f"Create > Wire Stubs, with a prefix: {named}")

    ov.editor_select(**f, kind="label", name="left_G")
    hands.key("n")
    check(ov.editor_mark_net(**f) == ["left_G"], f"N marks the chosen name's net: {ov.editor_mark_net(**f)}")
    hands.key("Shift+N")
    check(ov.editor_mark_net(**f) == [], "Shift+N clears")

    print("A design from nothing, by hand", flush=True)
    ov.ui_stage(stage="rtl") if ov.ui_state()["stage"] != "rtl" else None
    hands.press("button", text="New design…")
    hands.type("tick")
    hands.key("Return")
    made = ov.rtl_design_get(design="tick")
    check(ov.ui_state()["active_title"] == "tick.v" and ov.rtl_lint(design="tick")["clean"], f"New design… and a name: a design that compiles, open to edit: {ov.ui_state()['active_title']}")
    ran = ov.test_run(name="tick", top="tb_tick", verilog=made["verilog"], testbench=made["testbenches"], level="rtl")
    check(ran.get("passed") is True, f"its testbench passes: {ran}")
    with open(made["verilog"][0]) as f:
        text = f.read()
    with open(made["verilog"][0], "w") as f:
        f.write(text.replace("count + 8'd1", "count + 8'd2"))
    ran = ov.test_run(name="tick2", top="tb_tick", verilog=made["verilog"], testbench=made["testbenches"], level="rtl")
    check(ran.get("passed") is False, "and fails when it counts wrong")
    ov.ui_tab_close(title="tick.v")

    print("Ship It: what a shuttle asks, filled in and handed over", flush=True)
    form = {"title": "its form", "url": "https://example.org", "read": "2026-12-26"}
    ov.shuttle_save(shuttle="desk", workspace=True, content={
        "title": "The desk's run", "about": "for this test", "processes": ["ihp-sg13g2"], "sources": {"form": form},
        "requirements": [{"id": "name", "check": "top_name", "title": "Its name", "pattern": "^tile$", "source": "form"}, {"id": "title", "check": "fact", "fact": "title", "title": "A title", "source": "form"},
                         {"id": "room", "check": "ask", "title": "Is there room?", "where": "the desk", "source": "form"}],
        "package": [{"write": "gds", "to": "{top}.gds"}, {"write": "text", "to": "about.md", "content": ["{title}"]}]})
    ov.library_create(library="ship", path="ship.oalib")
    ov.layout_tech_set(library="ship", tech="sg13g2")
    tile = dict(library="ship", cell="tile")
    ov.cell_create(**tile, type="layout")
    ov.layout_shape_add(**tile, layer="Metal1", kind="rect", points=[[0, 0], [2000, 2000]])
    ov.editor_open(**tile, view="layout")
    hands.menu("Check", "Ship It")
    seen = lambda: {x["id"]: x["state"] for x in ov.ship_view(**tile, view="layout")["lines"]}  # noqa: E731
    check(ov.ui_tabs()["tabs"][-1] == "Ship ship/tile" and seen() == {"name": "met", "title": "not met", "room": "not checked"}, f"from the layout's Check menu, on the run of this workspace: {seen()}")
    hands.press("button", text="Write Package")
    check(not os.path.exists(os.path.join(work, "shipping")) and "not ready" in ov.ship_view(**tile, view="layout", page="project")["message"], "Write Package refuses while something is missing, and says what")
    hands.press("tab", text="Checklist")
    hands.press("button", text="Fill in: A title")
    hands.type("A tile")
    hands.press("tab", text="Checklist")  # what was typed is kept as the keyboard leaves it
    hands.press("button", text="Fill in: Is there room?")
    hands.type("yes, they said")
    hands.key("Tab")
    hands.press("tab", text="Checklist")
    time.sleep(0.5)
    check(ov.project_get()["facts"] == {"title": "A tile", "answers": {"desk/room": "yes, they said"}} and set(seen().values()) == {"met"}, f"each Fill in goes to its field, and what is typed is met: {ov.project_get()['facts']} {seen()}")
    hands.menu("Ship", "Write Package")
    made = os.path.join(work, "shipping", "desk_tile.1")
    check(os.path.isdir(made) and set(os.listdir(made)) == {"README.md", "SHA256SUMS", "about.md", "checklist.json", "tile.gds"} and "shipping/desk_tile.1" in ov.ship_view(**tile, view="layout")["message"], "Write Package writes the folder and says where")
    hands.press("field", text="Shuttle")
    hands.press("option", text="A foundry's or broker's own form")
    check(ov.ship_view(**tile, view="layout")["shuttle"] == "own-form", "another run is chosen from the list")
    ov.ui_tab_close(title="Ship ship/tile")
    hands.menu("Tools", "Ship It…")
    check(ov.ui_tabs()["tabs"][-1] == "Ship ship/tile", "and Tools > Ship It opens it on the layout in front")
    ov.ui_tab_close(title="Ship ship/tile")


    print("Analyses by form", flush=True)
    if "analogLib" not in ov.workspace_libraries():
        ov.kit_install(kit="ihp-sg13g2", library="simkit")
    ov.library_create(library="simui", path="simui.oalib")
    ov.cell_create(library="simui", cell="rc")
    ov.view_create(library="simui", cell="rc", view="schematic", type="schematic")
    for x, (name, master, plus, minus, params) in enumerate((("V0", "vsin", "in", "gnd!", {"freq": "1meg", "acm": "1"}), ("R0", "res", "in", "out", {"r": "1k"}), ("C0", "cap", "out", "gnd!", {"c": "159p"}))):
        ov.instance_add(library="simui", cell="rc", view="schematic", master_library="analogLib", master_cell=master, name=name, x=1000 * x, y=0, params=params)
        for net, y in ((plus, 100), (minus, -100)):
            ov.label_add(library="simui", cell="rc", view="schematic", name=net, x=1000 * x, y=y)
    ov.view_create(library="simui", cell="rc", view="ade", type="maestro")
    bench = dict(library="simui", cell="rc", view="ade")
    ov.editor_open(**bench)
    hands.settle()
    hands.press("button", text="Analyses…")
    check(ov.ui_locate(kind="field", text="test name").get("text", "") == "rc", "the form opens on the starting test")
    # (its source is a sine of 1 MHz with an AC magnitude: three of its periods and a sweep are there already)
    hands.press("tree_item", text="Transient")
    hands.press("field", text="tran stop")
    hands.key("Ctrl+A")
    hands.type("4u")
    card = lambda: ov.ui_locate(kind="field", text="card").get("text", "")
    check(".tran 6n 4u" in card(), f"the Transient form shows its card as it is filled in: {card()!r}")
    hands.press("button", text="OK")
    held = ov.ade_setup_get(**bench).get("tests", [])
    try:
        said = ov.ui_locate(kind="field", text="analysis problem").get("text", "")
    except openvlsi.OpenVlsiError:
        said = ""
    check([(t["name"], t["analyses"]) for t in held] == [("rc", [{"type": "tran", "step": "6n", "stop": "4u"}, {"type": "ac", "sweep": "dec", "points": "20", "start": "1", "stop": "10G"}])], f"OK changes the test's analysis: {held} {said}")

    # an empty maestro view: a test is there already; a row typed cell by cell stays; a design is picked; Run says what to do
    ov.view_create(library="simui", cell="rc", view="fresh", type="maestro")
    fresh = dict(library="simui", cell="rc", view="fresh")
    ov.editor_open(**fresh)
    hands.settle()
    at = lambda where: ov.ui_locate(kind="table_cell", text=where)
    check(at("Tests > #1 > Name")["text"] == "rc" and at("Tests > #1 > Design (lib/cell/view)")["text"] == "simui/rc/schematic" and ov.ade_setup_get(**fresh) == {},
          "a new simulation opens with one test filled in, nothing written")

    def cell(where, text):
        x = at(where)
        hands.double(x["cx"], x["cy"])
        hands.key("Ctrl+A")
        hands.type(text)
        hands.key("Return")

    cell("Tests > #2 > Name", "dc")
    notice = ov.ui_locate(kind="field", text="Setup notice").get("text", "")
    check(at("Tests > #2 > Name")["text"] == "dc" and "needs a design" in notice, f"a name typed in the blank row stays, and says what it lacks: {notice!r}")
    x = at("Tests > #2 > Design (lib/cell/view)")
    hands.double(x["cx"], x["cy"])
    hands.press("field", text="choice")
    hands.key("Ctrl+A")
    hands.type("simui/rc/schematic")
    hands.key("Return")
    hands.press("table_cell", text="Tests > #2 > Analyses")  # typing edits the text; a double click would open the forms
    hands.type("op")
    hands.key("Return")
    held = ov.ade_setup_get(**fresh).get("tests", [])
    check([t["name"] for t in held] == ["rc", "dc"], f"whole, it is saved with the starting test: {held}")
    for row in ("#1", "#2"):
        x = at(f"Tests > {row} > On")
        hands.click(x["x"] + 10, x["cy"])  # its box, at the left of the cell
    hands.press("button", text="Run")
    notice = ov.ui_locate(kind="field", text="Setup notice").get("text", "")
    check("tick the On box" in notice, f"Run with nothing on says what to do: {notice!r}")

    # a source's wave, from its right-click menu: drawn as typed, set on the instance
    print("A source's wave", flush=True)
    ov.cell_create(library="simui", cell="src")
    ov.view_create(library="simui", cell="src", view="schematic", type="schematic")
    ov.instance_add(library="simui", cell="src", view="schematic", master_library="analogLib", master_cell="vpwl", name="V1", x=0, y=0)
    src = dict(library="simui", cell="src", view="schematic")
    ov.editor_open(**src)
    ov.editor_fit(**src)
    hands.settle()
    x, y = hands.at("editor_point", x=0, y=0)
    hands.right(x, y)
    hands.press("menu_item", text="Source Wave…")
    field = lambda name: ov.ui_locate(kind="field", text=name).get("text", "")
    check(field("wave points") == "0 0 1n 1", f"Source Wave… opens with the standard points: {field('wave points')!r}")
    hands.press("field", text="wave points")
    hands.key("Ctrl+A")
    hands.type("0 0 1n")
    check("one is missing" in field("wave problem"), f"a time without its value is said: {field('wave problem')!r}")
    hands.type(" 1 2n 0")
    check(field("wave problem") == "", f"and whole it draws: {field('wave problem')!r}")
    hands.press("button", text="OK")
    params = ov.view_get(**src)["instances"][0].get("params", {})
    check(params == {"points": "0 0 1n 1 2n 0"}, f"OK sets it on the instance: {params}")

    # the operating point on the drawing: View > Operating Point after a run, and its table saved as CSV
    print("Operating point on the schematic", flush=True)
    rc = dict(library="simui", cell="rc", view="schematic")
    ov.editor_open(**rc)
    ov.editor_fit(**rc)
    hands.settle()
    hands.menu("View", "Operating Point")
    said = ov.editor_state(**rc).get("status", "")
    if "no run" in said:  # ADE's button above was refused by design: simulate once, then show
        ov.simulate(**rc, cards=[".op"])
        hands.menu("View", "Operating Point")
        said = ov.editor_state(**rc).get("status", "")
    check("Operating point from" in said, f"View > Operating Point draws the last run's: {said!r}")
    shown = ov.editor_operating_point(**rc, show=True)
    out = ov.op_points(**rc)["nodes"]["out"]
    check(any(t.endswith("V") for t in shown["texts"]) and any(t.startswith("i ") for t in shown["texts"]), f"the net voltages and the source's current are on it: {shown['texts']} (out {out})")
    check(ov.editor_operating_point(**rc, show=False)["texts"] == [], "and hidden again")
    hands.menu("View", "Operating Point Table…")
    hands.press("button", text="Save CSV")
    check("Saved op_rc.csv" in ov.ui_locate(kind="field", text="operating point table status").get("text", "") and os.path.exists(os.path.join(work, "op_rc.csv")),
          "its table saves as CSV")
    hands.key("Esc")  # its window closed: it would lie over what comes next

    # a run whose numbers mean nothing: said in plain words, with the setting to try as a button
    print("Why a run is wrong", flush=True)
    ov.cell_create(library="simui", cell="float")
    ov.view_create(library="simui", cell="float", view="schematic", type="schematic")
    for x, (name, master, plus, minus) in enumerate((("V0", "vdc", "in", "gnd!"), ("C0", "cap", "in", "mid"), ("C1", "cap", "mid", "gnd!"))):
        ov.instance_add(library="simui", cell="float", view="schematic", master_library="analogLib", master_cell=master, name=name, x=1000 * x, y=0)
        for net, y in ((plus, 100), (minus, -100)):
            ov.label_add(library="simui", cell="float", view="schematic", name=net, x=1000 * x, y=y)
    ov.view_create(library="simui", cell="float", view="ade", type="maestro")
    f = dict(library="simui", cell="float", view="ade")
    ov.editor_open(**f)
    hands.settle()
    hands.press("button", text="Run")
    for _ in range(100):
        time.sleep(0.2)
        state = ov.ade_view_state(**f)
        if state["histories"] and not state["running"]:
            break
    hands.settle()
    said = ov.ui_locate(kind="field", text="hint").get("text", "")
    check("No DC path to ground: mid" in said, f"after the run the node with no DC path is named: {said!r}")
    hands.press("button", text="Set rshunt=1e12")
    options = ov.ade_setup_get(**f)["tests"][0].get("options", {})
    check(options == {"rshunt": "1e12"}, f"the button sets it on the test: {options}")

    simulate_and_compare(ov, hands, work)


def simulate_and_compare(ov, hands, work):
    """What an amplifier drawn by hand ran into (docs/menus.md, the second walk): each step as a person does it."""
    if "analogLib" not in ov.workspace_libraries():
        ov.kit_install(kit="ihp-sg13g2", library="simkit")
    if "simui" not in ov.workspace_libraries():
        ov.library_create(library="simui", path="simui.oalib")
    said = lambda name: ov.ui_locate(kind="field", text=name).get("text", "")  # noqa: E731
    cell = lambda where: ov.ui_locate(kind="table_cell", text=where)  # noqa: E731

    def place(where, lib, master, name, x, nets, params=None):
        ov.instance_add(library="simui", cell=where, view="schematic", master_library=lib, master_cell=master, name=name, x=x, y=0, params=params or {})
        for p in ov.view_get(library=lib, cell=master, view="symbol")["pins"]:
            ov.label_add(library="simui", cell=where, view="schematic", name=nets[p["name"]], x=x + p["at"][0], y=p["at"][1])

    def type_in(where, text):
        x = cell(where)
        hands.double(x["cx"], x["cy"])
        hands.key("Ctrl+A")
        hands.type(text)
        hands.key("Return")

    def ran(b, before):
        for _ in range(200):
            st = ov.ade_view_state(**b)
            if len(st["histories"]) > len(before) and not st["running"]:
                hands.settle()
                return st
            time.sleep(0.05)
        return st

    print("The curve behind a result", flush=True)
    ov.cell_create(library="simui", cell="filter")
    ov.view_create(library="simui", cell="filter", view="schematic", type="schematic")
    for pin, y in (("in", 900), ("out", 1100)):
        ov.pin_add(library="simui", cell="filter", view="schematic", name=pin, direction="inputOutput", x=-900, y=y)
    place("filter", "analogLib", "res", "R1", 0, {"PLUS": "in", "MINUS": "out"}, {"r": "1k"})
    place("filter", "analogLib", "cap", "C1", 1000, {"PLUS": "out", "MINUS": "gnd!"}, {"c": "159.155p"})
    ov.symbol_generate(library="simui", cell="filter")
    ov.cell_create(library="simui", cell="tb")
    ov.view_create(library="simui", cell="tb", view="schematic", type="schematic")
    place("tb", "simui", "filter", "X1", 0, {"in": "a", "out": "y"})
    place("tb", "analogLib", "vpulse", "V1", 2000, {"PLUS": "a", "MINUS": "gnd!"}, {"v1": "0", "v2": "1", "td": "100n", "tr": "1n", "tf": "1n", "pw": "5u", "per": "10u", "acm": "1"})
    ov.view_create(library="simui", cell="tb", view="ade", type="maestro")
    b = dict(library="simui", cell="tb", view="ade")
    outputs = [("gain", "dB20(value(VF(y), 1meg))"), ("corner", "bandwidth(VF(y))"), ("late", "delay(VT(a), 0.5, VT(y), 0.5)"), ("rest", "VOP(y)"), ("never", "ugf(VF(y))")]
    ov.ade_setup_set(**b, setup={"tests": [{"name": "tb", "design": "simui/tb/schematic", "options": {"reltol": "1e-4"},
                                            "analyses": [{"type": "op"}, {"type": "ac", "sweep": "dec", "points": "50", "start": "1k", "stop": "1g"}, {"type": "tran", "step": "1n", "stop": "3u"}]}],
                                 "outputs": [dict(test="tb", name=n, expression=e, **({"min": "-3.5"} if n == "gain" else {})) for n, e in outputs]})
    ov.editor_open(**b)
    hands.settle()
    expression = cell("Outputs > late > Expression")
    check(expression["width"] >= 6 * len(outputs[2][1]) and cell("Outputs > late > Max")["width"] < 80, f"before any run the expression has the room it needs, and Max no more: {expression['width']} px, {cell('Outputs > late > Max')['width']} px")
    hands.press("button", text="Run")
    st = ran(b, [])
    run = ov.ade_history_get(**b, history=st["histories"][-1])["points"][0]
    got = {n: run["outputs"][n].get("value") for n, _ in outputs}

    def look(name):
        """Its result double-clicked: the curves shown, and where its markers are."""
        ov.editor_open(**b)
        x = cell(f"Outputs > {name} > tb \u00b7 Nominal")
        hands.double(x["cx"], x["cy"])
        if ov.ui_state()["active_title"] == "tb ade":
            return [], ov.ade_view_state(**b)["status"]
        w = ov.waveform_state(run=run["dir"])
        return w["traces"], {m["name"]: (m["x"], m["y"]) for m in w.get("markers", [])}
    curves, marks = look("gain")
    check(curves == ["dB20(VF(y))"] and abs(marks["gain"][0] / 1e6 - 1) < 1e-6 and abs(marks["gain"][1] - got["gain"]) < 1e-3, f"a double click on a gain draws the gain in dB, marked at its frequency with its value: {curves}, {marks}, {got['gain']}")
    curves, marks = look("corner")
    check(curves == ["dB20(VF(y))"] and abs(marks["corner"][0] / got["corner"] - 1) < 1e-6 and abs(marks["corner"][1] + 3) < 0.05, f"a bandwidth, the same curve, marked 3 dB down: {marks}")
    curves, marks = look("late")
    check(curves == ["VT(a)", "VT(y)"] and abs(marks["late #2"][0] - marks["late"][0] - got["late"]) < 1e-12 and all(abs(y - 0.5) < 0.01 for _, y in marks.values()), f"a delay draws both its waves, marked at the two crossings: {curves}, {marks}")
    curves, marks = look("rest")
    check(curves == [] and "no curve behind it" in marks, f"an operating point has none, and says so in place of an empty plot: {marks!r}")
    curves, marks = look("never")
    check(curves == ["dB20(VF(y))"], f"an output that found no crossing still shows the curve it looked at: {curves}")
    wave_title = ov.ui_state()["active_title"]
    check(wave_title != "1" and "#1" in wave_title, f"waveform tab title includes run context instead of bare '1': {wave_title!r}")
    hands.press("tab_close", text=wave_title)

    print("A row of ADE's tables", flush=True)
    ov.editor_open(**b)
    ov.editor_open(**b)
    names = lambda table: [t["name"] for t in ov.ade_setup_get(**b)[table]]  # noqa: E731
    before = {w: (cell(w)["x"], cell(w)["y"]) for w in ("Tests > #1 > Name", "Tests > #1 > Analyses", "Outputs > gain > Expression")}
    type_in("Tests > #2 > Name", "half")
    after = {w: (cell(w)["x"], cell(w)["y"]) for w in before}
    check("needs a design" in said("Setup notice") and {w: a[1] for w, a in after.items()} == {w: a[1] for w, a in before.items()}, f"a row that is not whole is said, and no row moves: {before}, {after}")
    histories = ov.ade_view_state(**b)["histories"]
    hands.press("button", text="Run")
    notice = said("Setup notice")
    st = ran(b, histories)
    check("runs without Tests row 2 (half)" in notice and "without Tests row 2 (half)" in st["status"], f"Run goes, and says what is not in it: {notice!r}, {st['status']!r}")
    x = cell("Tests > #1 > Analyses")
    hands.click(x["cx"], x["cy"])
    hands.type("opp")
    hands.key("Return")
    histories = ov.ade_view_state(**b)["histories"]
    hands.press("button", text="Run")
    check("Not run" in said("Setup notice") and "'opp'" in said("Setup notice") and ov.ade_view_state(**b)["histories"] == histories, f"a row that no longer shows what is saved stops it: {said('Setup notice')!r}")
    try:
        ov.ade_view_run(**b)
        refused = ""
    except openvlsi.OpenVlsiError as e:
        refused = str(e)
    check("Not run" in refused, f"and the command says so too: {refused!r}")
    for row in ("#1", "#2"):
        x = cell(f"Tests > {row} > Name")
        hands.right(x["cx"], x["cy"])
        hands.press("menu_item", text="Put Back What Was Saved")
    check(cell("Tests > #1 > Analyses")["text"].startswith("op; ac") and cell("Tests > #2 > Name")["text"] == "" and "Not" not in said("Setup notice"), f"a right click, Put Back What Was Saved: the one as it was, the other gone: {said('Setup notice')!r}")
    x = cell("Tests > #1 > Name")
    hands.right(x["cx"], x["cy"])
    hands.press("menu_item", text="Copy Row")
    tests = ov.ade_setup_get(**b)["tests"]
    check([t["name"] for t in tests] == ["tb", "tb_2"] and {**tests[1], "name": "tb", "enabled": True} == {**tests[0], "enabled": True} and names("outputs") == [n for n, _ in outputs] + [n + "_2" for n, _ in outputs], f"Copy Row on a test: all of it, and its outputs: {names('outputs')}")
    hands.key("Ctrl+T")
    check([t.get("enabled", True) for t in ov.ade_setup_get(**b)["tests"]] == [True, False], "the copy is chosen: Ctrl+T turns it off")
    hands.key("Alt+Up")
    check(names("tests") == ["tb_2", "tb"], f"Alt+Up moves it up: {names('tests')}")
    hands.key("Alt+Down")
    ov.view_create(library="simui", cell="tb", view="post", type="config")
    ov.config_set(library="simui", cell="tb", view="post", top="simui/tb/schematic", viewList=["spice", "schematic"])
    x = cell("Tests > #2 > Design (lib/cell/view)")
    hands.double(x["cx"], x["cy"])
    hands.key("Ctrl+A")
    hands.type("tb/po")
    hands.key("Down")
    hands.key("Return")
    hands.key("Return")
    check(ov.ade_setup_get(**b)["tests"][1]["design"] == "simui/tb/post", f"its design by a part of the name, from the list: {ov.ade_setup_get(**b)['tests'][1]['design']}")
    hands.press("table_cell", text="Tests > #2 > Name")
    hands.key("Ctrl+Backspace")
    check(names("tests") == ["tb"] and names("outputs") == [n for n, _ in outputs], f"Ctrl+Backspace deletes the test and what measured it: {ov.ade_view_state(**b)['status']!r}")
    hands.key("Ctrl+Z")
    check(names("tests") == ["tb", "tb_2"], "Ctrl+Z brings them back")
    hands.key("Shift+Ctrl+Z" if hands.backend == "os" and sys.platform == "darwin" else "Ctrl+Y")
    check(names("tests") == ["tb"], "Redo takes them away again")
    x = cell("Outputs > corner > Name")
    hands.right(x["cx"], x["cy"])
    hands.press("menu_item", text="Move Up")
    check(names("outputs")[:2] == ["corner", "gain"], f"an output moved by its menu: {names('outputs')}")
    x = cell("Outputs > gain > Name")
    hands.click(x["cx"], x["cy"])
    hands.key("Ctrl+D")
    check("gain_2" in names("outputs"), "and copied by Ctrl+D")
    hands.key("Ctrl+Backspace")
    check("gain_2" not in names("outputs"), "and deleted")

    print("Compare", flush=True)
    ov.instance_set_params(library="simui", cell="filter", view="schematic", instance="R1", params={"r": "2k"})
    histories = ov.ade_view_state(**b)["histories"]
    hands.press("button", text="Run")
    st = ran(b, histories)
    hands.press("tab", text="Compare")
    hands.press("field", text="Compare with")
    hands.press("option", text="Interactive.1")
    shown = {c: cell(f"Comparison > gain > {c}")["text"] for c in (st["histories"][-1], "Interactive.1", "Change", "Relative", "Spec")}
    check(shown["Change"].startswith("-") and shown["Relative"].startswith("-") and shown["Spec"] == "fails, not in Interactive.1" and cell("Comparison > late > Change")["text"].startswith("+"),
          f"twice the resistor against the first run: the gain fell, with its sign, and fails its specification now; the delay rose: {shown}, {cell('Comparison > late > Change')['text']}")
    check("less Interactive.1" in said("What a change is") and "1 specification is met in Interactive.1 and not in " in said("What a change is"), f"and a line says which way is which: {said('What a change is')!r}")

    print("A layout against its schematic, by one button", flush=True)
    ov.instance_set_params(library="simui", cell="filter", view="schematic", instance="R1", params={"r": "1k"})
    ov.view_create(library="simui", cell="filter", view="extracted", type="extracted")
    ov.prop_set(library="simui", cell="filter", view="extracted", key="ports", value=["in", "out"])
    ov.prop_set(library="simui", cell="filter", view="extracted", key="netlist", value="R1 in out 1k\nC1 out 0 159.155p\nCpar out 0 10p\n")
    checked = os.path.join(work, "verification", "simui_filter", "lvs.1")  # as an LVS that matched leaves it
    os.makedirs(checked)
    with open(os.path.join(checked, "run.json"), "w") as f:
        json.dump({"run": "simui_filter/lvs.1", "kind": "lvs", "library": "simui", "cell": "filter", "view": "layout", "schematic": "schematic", "state": "done", "matched": True, "clean": True}, f)
    hands.press("rail", text="verify")
    for _ in range(50):
        try:
            hands.press("tree_item", text="simui filter > lvs.1  matched")
            break
        except openvlsi.OpenVlsiError:
            time.sleep(0.1)
    histories = ov.ade_view_state(**b)["histories"]
    hands.press("button", text="Simulate Layout Against Schematic")
    st = ran(b, histories)
    setup = ov.ade_setup_get(**b)
    check([(t["name"], t["design"]) for t in setup["tests"]] == [("tb", "simui/tb/schematic"), ("tb_extracted", "simui/tb/filter_extracted")] and ov.ui_state()["active_title"] == "tb ade", f"one press: the bench opens, with a copy of its test on a config of the layout: {[(t['name'], t['design']) for t in setup['tests']]}")
    shown = {c: cell(f"Comparison > corner > {c}")["text"] for c in ("tb_extracted", "tb", "Change")}
    check(shown["Change"].startswith("-") and shown["tb"] and shown["tb_extracted"] != shown["tb"], f"both have run and stand side by side: 10 fF of wiring, a lower corner: {shown}")
    hands.press("rail", text="verify")
    hands.press("tree_item", text="simui filter > lvs.1  matched")
    hands.press("button", text="Simulate Layout Against Schematic")
    ran(b, st["histories"])
    check(ov.ade_setup_get(**b) == setup and sorted(v["view"] for v in ov.view_list(library="simui", cell="tb")) == ["ade", "filter_extracted", "post", "schematic"], "a second press makes nothing more")
    ov.view_create(library="simui", cell="tb", view="other", type="maestro")
    other = dict(library="simui", cell="tb", view="other")
    ov.ade_setup_set(**other, setup={"tests": [dict(setup["tests"][0], name="slow")], "outputs": [dict(test="slow", name="late", expression=outputs[2][1])]})
    hands.press("rail", text="verify")
    hands.press("tree_item", text="simui filter > lvs.1  matched")
    hands.press("button", text="Simulate Layout Against Schematic")
    check(ov.ui_state()["popup"] == "QMenu", "with two benches it asks which, the one simulated last first")
    hands.press("menu_item", text="simui/tb/other: slow (not simulated yet)")
    ran(other, [])
    check(ov.ui_state()["active_title"] == "tb other" and cell("Comparison > late > Change")["text"].startswith("+"), f"and runs on the one chosen: {cell('Comparison > late > Change')['text']}")
    hands.press("rail", text="design")

    print("A pair that cannot be drawn yet", flush=True)
    kit = next((lib for lib in ov.workspace_libraries() if lib != "sg13g2" and "sg13_lv_nmos" in ov.cell_list(library=lib) and "sg13_lv_pmos" in ov.cell_list(library=lib)), None)
    if not kit:
        ov.kit_install(kit="ihp-sg13g2", library="pairkit")
        kit = "pairkit"
    ov.cell_create(library="simui", cell="pair")
    ov.view_create(library="simui", cell="pair", view="schematic", type="schematic")
    for k, (d, g) in enumerate((("x", "p"), ("y", "n"))):
        place("pair", kit, "sg13_lv_nmos", f"M{k + 1}", 1000 * k, {"D": d, "G": g, "S": "t", "B": "gnd!"}, {"w": "10u", "l": "0.5u", "ng": "2"})
    pair = dict(library="simui", cell="pair", view="schematic")
    ov.editor_open(**pair)
    ov.editor_fit(**pair)
    hands.settle()
    fingers = lambda: [i["params"].get("ng") for i in ov.view_get(**pair)["instances"]]  # noqa: E731
    hands.click(*hands.at("editor_point", x=0, y=0))
    hands.click(*hands.at("editor_point", x=1000, y=0), modifiers=["shift"])
    hands.key("Shift+M")
    check(ov.ui_locate(kind="button", text="Set ng=4 on M1 and M2")["width"] > 0, "Shift+M on two fingers each says at once that they cannot be drawn so, and offers four")
    hands.press("button", text="Leave as They Are")
    problem = ov.constraint_list(**pair)[0].get("problem", "")
    check("fingers in fours" in problem and fingers() == ["2", "2"] and any("fingers in fours" in w for w in ov.schematic_check(**pair)["warnings"]), f"left, they are matched and Check goes on saying it: {problem!r}")
    hands.key("Ctrl+A")
    hands.menu("Edit", "Unmatch")
    hands.key("Ctrl+A")
    hands.key("Shift+M")
    hands.press("button", text="Set ng=4 on M1 and M2")
    check(fingers() == ["4", "4"] and "problem" not in ov.constraint_list(**pair)[0], f"or a click sets what would do: {fingers()}")
    hands.press("tab_close", text="pair schematic")


def make_tiny_run(work):
    """A placed, clocked and routed design of 16 flip-flops as an implementation run, made by OpenROAD in seconds; False without the tools."""
    home = os.path.expanduser("~" + os.environ.get("LOGNAME", ""))
    openroad, klayout, pdk = os.path.join(home, "eda/bin/openroad"), os.path.join(home, "eda/bin/klayout"), os.path.join(home, "eda/orfs/flow/platforms/ihp-sg13g2")
    if not (os.path.exists(openroad) and os.path.exists(klayout) and os.path.isdir(pdk)):
        return False
    base = os.path.join(work, "implementation/t/run.1/results/ihp-sg13g2/t/base")
    os.makedirs(base, exist_ok=True)
    v = ["module t(input clk, input d, output q);"] + [f"  wire q{k}, n{k};" for k in range(16)]
    for k in range(16):
        v.append(f"  sg13g2_inv_1 \\a/g{k} (.A({'q%d' % (k - 1) if k else 'd'}), .Y(n{k}));")
        v.append(f"  sg13g2_dfrbpq_1 \\a/r{k} (.D(n{k}), .CLK(clk), .RESET_B(d), .Q(q{k}));")
    v += ["  assign q = q15;", "endmodule"]
    with open(os.path.join(work, "t.v"), "w") as f:
        f.write("\n".join(v) + "\n")
    with open(os.path.join(work, "make.tcl"), "w") as f:
        f.write(f"""read_lef {pdk}/lef/sg13g2_tech.lef
read_lef {pdk}/lef/sg13g2_stdcell.lef
read_liberty {pdk}/lib/sg13g2_stdcell_typ_1p20V_25C.lib
read_verilog {work}/t.v
link_design t
create_clock -name clk -period 3 [get_ports clk]
set_input_delay 0.5 -clock clk [get_ports d]
set_output_delay 0.5 -clock clk [all_outputs]
initialize_floorplan -die_area {{0 0 60 60}} -core_area {{5 5 55 55}} -site CoreSite
source {pdk}/make_tracks.tcl
place_pins -hor_layers Metal3 -ver_layers Metal2
global_placement -density 0.5
detailed_placement
source {pdk}/setRC.tcl
estimate_parasitics -placement
clock_tree_synthesis -root_buf sg13g2_buf_4 -buf_list {{sg13g2_buf_2 sg13g2_buf_4}} -sink_clustering_enable -sink_clustering_size 8
set_propagated_clock [all_clocks]
detailed_placement
set_routing_layers -signal Metal2-Metal5 -clock Metal2-Metal5
global_route
detailed_route
write_db {base}/6_final.odb
write_sdc {base}/6_final.sdc
write_def {base}/6_final.def
""")
    with open(os.path.join(work, "gds.py"), "w") as f:
        f.write(f"""import pya
opt = pya.LoadLayoutOptions()
opt.lefdef_config.lef_files = ["{pdk}/lef/sg13g2_tech.lef", "{pdk}/lef/sg13g2_stdcell.lef"]
opt.lefdef_config.read_lef_with_def = False
opt.lefdef_config.macro_layout_files = ["{pdk}/gds/sg13g2_stdcell.gds"]
ly = pya.Layout()
ly.read("{base}/6_final.def", opt)
ly.write("{base}/6_final.gds")
""")
    for command in ([openroad, "-no_init", "-threads", "2", "-exit", os.path.join(work, "make.tcl")], [klayout, "-b", "-r", os.path.join(work, "gds.py")]):
        subprocess.run(command, cwd=work, check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    with open(os.path.join(work, "implementation/t/run.1/run.json"), "w") as f:
        json.dump({"run": "t/run.1", "design": "t", "top": "t", "platform": "ihp-sg13g2", "state": "done", "stages": [], "clock_period_ns": 3, "started": 1, "finished": 2}, f)
    return True


def run_view(ov, hands, work):
    """A run's inspector, maps, slacks and clock tree beside its layout."""
    if not make_tiny_run(work):
        print("  SKIP: no OpenROAD or KLayout: the run's views are not tried")
        return
    print("Looking into a run", flush=True)
    os.symlink(os.path.join(os.path.expanduser("~" + os.environ.get("LOGNAME", "")), "eda"), os.path.join(work, "eda"))  # the app's HOME is the work folder: its tools are there

    def row(text):  # a tree row's first column, where the name is
        at = ov.ui_locate(kind="tree_item", text=text)
        hands.click(at["x"] + min(40, at["width"] // 2), at["cy"])
    state = lambda: ov.layout_view_run_state(run="t/run.1")
    layout = lambda: ov.layout_view_state(library="t_run1", cell="t", view="layout")
    ov.ui_console(visible=False)
    ov.layout_view_inspect(run="t/run.1")
    hands.settle()
    hands.press("field", text="Find object")
    hands.type("a/r3")
    hands.key("Return")
    check(state().get("object") == "a/r3" and state().get("kind") == "instance" and layout()["marked"] == 1, f"a name typed shows its cell, lit on the layout: {state()}")
    row("Q")
    check(state()["object"] == "a/r3/Q", f"a pin of it clicked shows the pin: {state()}")
    hands.press("button", text="Back")
    check(state()["object"] == "a/r3", f"and Back the cell again: {state()}")
    at = ov.flow_inspect(run="t/run.1", name="a/r9")["object"]["box_um"]
    x, y = (at[0] + at[2]) / 2, (at[1] + at[3]) / 2
    hands.click(*hands.at("layout_point", x=x * 1000, y=y * 1000))
    check(state().get("object", "").startswith("a/r9"), f"a click on the layout shows what is there, the cell or a pin of it: {state().get('object')}")
    hands.press("tab", text="Modules")
    row("a")
    check(state()["module"] == "a" and layout()["marked"] == 32, f"a module clicked lights its 32 cells: {state()['module']}, {layout()['marked']}")
    hands.press("tab", text="Maps")
    hands.press("button", text="Show Map")
    check(layout()["map_tiles"] > 0 and layout()["overlay"] == "Placement density" and "%" in state()["map"], f"Show Map lays the density over the layout: {state()['map']}")
    hands.press("button", text="Clear Map")
    check(layout()["map_tiles"] == 0, "and Clear Map takes it away")
    hands.press("tab", text="Timing")
    slacks = ov.flow_slacks(run="t/run.1")
    worst = next(k for k, b in enumerate(slacks["bins"]) if b["count"])
    bars = ov.ui_locate(kind="field", text="Slack histogram")
    wide = max(1, (int(bars["width"]) - 8) // len(slacks["bins"]))
    hands.click(bars["x"] + 4 + worst * wide + wide // 2, bars["cy"])
    check(state()["paths_listed"] == slacks["bins"][worst]["count"], f"a bar clicked lists its paths: {state()['paths_listed']} of {slacks['bins'][worst]['count']}")
    hands.press("table_cell", text=f"{slacks['worst_slack_ns']:.3f} > Endpoint")
    check(layout()["path_overlay"] >= 2, f"a path clicked is drawn on the layout: {layout()['overlay']}")
    hands.press("tab", text="Clock")
    row("a/r3")
    check(state()["clock_node"] == "a/r3" and layout()["marked"] == 1 and layout()["path_overlay"] >= 3, f"a leaf clicked draws the way the clock takes to it: {state()['clock_node']}")


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--app", required=True)
    p.add_argument("--mcp", required=True)
    p.add_argument("--backend", default="qt", choices=["qt", "os"])
    p.add_argument("--os-input", default=os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "build", "os_input"))
    p.add_argument("--keep")
    a = p.parse_args()
    a.app, a.mcp, a.os_input = (os.path.abspath(x) for x in (a.app, a.mcp, a.os_input))  # before the chdir below
    if a.backend == "os":
        if not os.path.exists(a.os_input):
            print("os_input is not built: it is macOS only")
            return 3
        if subprocess.run([a.os_input, "trusted"], capture_output=True, text=True).stdout.strip() != "yes":
            print("macOS has not given this terminal Accessibility permission, so its events would not arrive.\n"
                  "Add it in System Settings > Privacy & Security > Accessibility, then run this again.")
            return 3
    work = os.path.abspath(a.keep) if a.keep else tempfile.mkdtemp(prefix="uitest")
    if a.keep:
        shutil.rmtree(work, ignore_errors=True)
    os.makedirs(work, exist_ok=True)
    os.chdir(work)
    libs = os.path.join(work, "openvlsi.libs")
    env = dict(os.environ, HOME=work, OPENVLSI_SETTINGS=work)
    gpu = env.get("QT_QPA_PLATFORM") != "offscreen"
    app = subprocess.Popen([a.app, "--window-menus", libs], env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        ov = None
        for _ in range(100):
            time.sleep(0.2)
            ov = openvlsi.connect(libs, mcp=a.mcp)
            if any(t["name"] == "ui_input" for t in ov.commands()):
                break
            ov.close()
            ov = None
        if ov is None:
            print("FAILED: the app did not answer")
            return 1
        ov.ui_raise()
        time.sleep(0.5)
        hands = Hands(ov, a.backend, a.os_input)
        run(ov, hands, gpu, work)
        run_view(ov, hands, work)
        ov.ui_quit()
        ov.close()
        app.wait(timeout=20)
    finally:
        if app.poll() is None:
            app.kill()
        if not a.keep:
            shutil.rmtree(work, ignore_errors=True)
    print(("PASSED" if not FAILS else "FAILED") + f": {PASSES} of {PASSES + len(FAILS)} checks ({a.backend}, {'a real window' if gpu else 'offscreen'})")
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
