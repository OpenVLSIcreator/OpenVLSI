# Open tools: what they do, and how it joins the rest

Owner, 2026-12-26: search the free and open tools too, learn their menus and documents, and join what is found to the rest ([suite.md](suite.md), [menus.md](menus.md)).

**How to read it.** "Open" is the best way an open tool has; **Take** is what to do here: **use** (run the program, as we do Yosys), **learn** (build our own to its idea), or **have**. **(K)** is general knowledge, no source read.
A row is one thing to build, not two: where a row's need is already in suite.md, the number in brackets is its section there, and this adds how to do it.

## What the open tools do better

Worth more than another copy of a Virtuoso form, since the closed suites have no answer to them, or a heavier one:

1. **Rules checked as one paints** (Magic): every change is checked at once round itself; a light in the title is green, yellow while it works, red with the count. Errors are drawn on the spot; `y` says why.
2. **Plowing** (Magic): push an edge, and all in its way moves ahead of it, to the least distance the rules allow, still connected.
3. **Wire tool of three clicks** (Magic): take layer and width from what is under the pointer, click the legs, Shift to go up or down a layer with the contact put in.
4. **Select by `s` again and again** (Magic): a piece, then all of that layer that touches, then the whole net.
5. **One key for everything**: Surfer's Space opens a line that finds any command by a few letters. Our palette (Ctrl+K) is that already.
6. **Waveforms inside the schematic** (Xschem): a plot is a thing on the drawing, saved with it; a net goes into it by one key; the operating point is written beside the devices.
7. **Search by a query** (KLayout): find, delete or replace shapes and instances by what they are, over a cell or all below, by a form or by a line of query; saved by name.
8. **The drawing in three dimensions** (KLayout's 2.5D, GDS3D (K)): each layer as a slab at its height. Our kits hold the heights already.
9. **A knob on a value** (KiCad, Qucs-S): slide a resistor's value and see the curve move; keep it, and it is written to the schematic.
10. **A table of all devices** (KiCad): every instance a row, every parameter a column, grouped, filtered, edited many at once.
11. **A specification that runs itself** (CACE): one file says pins, conditions, limits and test; it comes back as a data sheet with pass or fail.
12. **Tests tested** (MCY): the design is broken in small ways, to see which breaks the tests miss.
13. **A flow with every step named, and a check after each** (LibreLane): each check has a switch, and says at the end all that failed.
14. **A chip sent in by a form** (Tiny Tapeout): from a drawing to a shuttle through a browser, its checks a row of green lights.

## Merged, by what a designer does

### Schematic

| Need | Open | Take |
|---|---|---|
| Wires that follow (1, 6) | Xschem: `m` moves, Ctrl+`m` drags the wires, Alt+`m` puts wires in where pins part; Space turns the bend; `W` snaps to the nearest pin | learn |
| Net names on every pin (6) | Xschem: `H` on an instance names all its pins | learn |
| Light a net (6) | Xschem: `k` lights it, each net its colour, down into the cells; `5` shows only what is lit; its value 0, 1, X, Z set by hand; through a switch or resistor too | learn |
| Clashing names | Xschem: `#` lights them, Ctrl+`#` renames them | learn |
| Rules with a level each (6) | KiCad: a list of some forty with a level each; a table of pin kinds against pin kinds; leave one out with a reason; one's own rule as a note on the drawing | learn; ours has the engine |
| Many devices at once (1) | KiCad's table of fields: group, filter, copy a cell down, saved layouts, out to a file | learn |
| Symbol against library | KiCad: old and new drawn over each other with a slider; update by all, chosen, or by a pattern, choosing what to keep | learn |
| Sheet pins and labels kept the same | KiCad: one window with both lists, add or take out on either side | learn, for cell and symbol |
| Pieces used again | KiCad's design blocks: save a selection with its notes, place it as a sheet or as parts | learn |
| Find | KiCad: a panel of all results, click to go, by kind; a list of a net's places by sheet | learn |
| What may be picked (windows) | KiCad: ticks by kind, at the corner | learn; first in suite.md's list |
| Leave a part out | KiCad: out of simulation, of the board, of the list; Xschem: ignore, or short its pins, shown in red | learn |
| Symbol from pins; schematic from a symbol | Xschem both ways; also a cell of what is chosen | learn the second and third |
| Data formats | Revolution EDA, Xschem: text files that git can compare | have a database: add export as text |

### Simulation and waveforms

| Need | Open | Take |
|---|---|---|
| Quick look (5) | Xschem: plot on the drawing; KiCad: click wire for voltage, pin for current | learn |
| Annotate (5) | Xschem: operating point beside devices, at the plot's cursor | learn |
| Tune (new) | KiCad's and Qucs-S's knob, with standard value series | learn |
| Optimize (5) | Qucs: variables with least, most, start; goals; best values copied back | learn the form |
| Impedance match (new) | Qucs: a marker on the S-parameter plot, right click, "matching", and the network is placed | learn |
| Sources (2) | KiCad, Qucs-S: sine, pulse, PWL, exponential, noise, random, AM, FM, by a form with the wave drawn | learn; TreeSPICE has the engine for most |
| Models brought in (2, 11) | KiCad: pick a file, search its models, see its code, a table of symbol's pin to model's pin; IBIS with least, typical, most | learn |
| Workbooks (5) | KiCad: tabs of analyses in one file; plot to picture, clipboard or schematic; signals as CSV | learn |
| Expressions | Xschem: running average, derivative, integral, by a stack | have most; add these |
| Several runs together | Xschem: a signal of a run by its number, from another file too | learn |
| Waves: find (8) | GTKWave: an edge or value in many signals, all places marked and counted; clocks told apart; names by pattern | learn |
| Waves: formats | GTKWave: signed, enum, real, fixed point, ones counted, bits turned; Surfer: background colour, height, smooth or stepped | learn |
| Waves: translate | both: numbers to words by a file or a program (a disassembler); Surfer by a plug-in | learn: a file, then a command |
| Waves: time | GTKWave: 26 named markers, one kept to another; a signal slid in time to compare; Surfer: Shift and drag to measure | learn |
| Waves: transactions (8) | both | later |
| Waves: pictures, memory | Surfer: a memory as a picture, a memory as a table | later |
| From far | Surfer: a server by the file, the window here | later |
| Characterize to a specification (5) | CACE: conditions as typical, least, most, list, step; source: schematic, layout, extracted; runs side by side; a page as result | learn: read and write its file, so designs are shared |
| gm/Id (1) | pygmid | learn |
| Mixed signal (3) | cocotb with a bridge to ngspice (spicebind) | learn; ours has lockstep in the engine |

### Layout

| Need | Open | Take |
|---|---|---|
| Rules live (6) | Magic's, above | learn: check what changed, by the kit's rules |
| Push aside (new) | Magic's plow; straighten jogs | learn |
| Wire tool (6) | Magic's, above; its router from pointer to box, with paint that forbids or draws a route | learn |
| Part of a shape (6) | KLayout: Partial; Tab opens two boxes for the exact move; Shift straight, Ctrl diagonal; double click adds a corner | learn |
| Shape operations (6) | KLayout: on chosen shapes (first with others) or on layers; size; round corners; smallest overlap for a merge; kissing corners kept apart or joined | use KLayout for layers; learn for shapes |
| Hierarchy (6) | KLayout: make cell, move up, flatten one or all levels, resolve arrays, variants of a turned cell, change the origin | learn |
| Align, spread | KLayout: align, distribute, to edges or centres | learn |
| Layers (windows) | KLayout: tabs of layer sets, groups in a tree, only used, only in view, sorted; layers that blink; a view of a cell's own layers | learn; tabs first |
| How deep | KLayout: `*` all, `0` boxes, `1` top, `+`, `-` | learn the keys |
| Compare (6) | KLayout: XOR with tolerances as groups, in tiles; Diff cell by cell; two views moving together | use |
| Trace a net (6) | KLayout: point, or path between two points; all nets into a browser | use |
| Browse | KLayout: shapes of a cell, places of a cell, where am I | learn |
| Markers (7) | KLayout: important, waived, visited, one's own; a picture kept with each; category by cell; next | learn |
| Rulers | KLayout: templates (arrow, box, cross, angle, auto from edge to edge), labels by formula | learn: auto, angle, box |
| Pictures | KLayout: a photograph laid beneath, held by landmarks | later |
| Undo | KLayout: a list to go back to | learn; the database has it |
| Generators (6) | KLayout: shape to generator and back; gdsfactory: cells as plain functions, with cross-sections and bends; Electric: a wizard for a new technology | use gdsfactory through a kit's script |
| Automatic layout (6) | ALIGN: netlist and constraints to layout; Glayout, OpenFASOC: made blocks | use, behind Generate |
| Density, fill | KLayout: density map; fill tool | have fill; use the map |

### RTL, proof and tests

| Need | Open | Take |
|---|---|---|
| Schematic of RTL (8, 9) | netlistsvg on Yosys's netlist; TerosHDL shows it in the editor | learn: draw it ourselves from Yosys's JSON |
| State machines (8) | TerosHDL: drawn from the code, and code from a drawing | learn |
| Editor (8) | TerosHDL, Verible's language server: go to, hover, rename, format, templates of a module's bench | use Verible |
| Style rules (8) | Verible: some 60 with switches, leave out by file, mend by itself | use |
| Documents (8) | TerosHDL: ports, registers and diagrams from the comments | learn |
| Clock crossings (8) | opencdc, checkrtl | try both, then use one |
| Registers from a table (8) | rggen | use |
| Proof (8) | sby: bounded, for ever, cover, liveness, the engine chosen by trying; eqy | have; add liveness and autotune |
| Benches in Python (8) | cocotb, pyuvm: reports for a build server | use |
| Are the tests good (new) | mcy, its results as a page and marks in the source | use |
| C, blocks | Amaranth, Veryl as languages; FuseSoC for packages; Kactus2 for block diagrams | later |

### Place and route

| Need | Open | Take |
|---|---|---|
| Window (9) | OpenROAD's own: display control, inspector with links, tree of modules, clock tree, charts of slack, timing, DRC, scripts; heat maps with a scale each; focus on a net; route guides; labels | learn: each is a small panel over data we have |
| Steps (9) | LibreLane: some eighty steps, each a folder with what went in and out | learn: show ours so |
| Checks as gates (9) | LibreLane: unmapped cells, latches and loops, assigns, lint, routing rules, loose pins, wire too long, power grid, overlap, XOR of two GDS writers, density, antennas, slew, load; each may stop the run or not, by corner | learn: a table with a switch a row |
| Two of each | LibreLane: GDS written by Magic and KLayout, and compared; DRC by both | use, where a second deck exists |
| Macros (9) | LibreLane: every view of a macro in one entry; arrays of them | learn |
| Films | OpenROAD: a film of placement as it goes | learn |
| Pads (9, menus) | padring, prep-ic | learn the table |
| Commands as buttons (9) | OpenROAD: button or menu item from a script | have |

### Sending a chip in

Nothing in the closed suites covers it; for an open chip it is the last mile. From Tiny Tapeout and the MPW precheck, as our "Ship it" list (rebuild.md, item 4):

1. **Who and what:** title, description, clock, each pin's name; how it works, how to test it; a licence for the design. All go on the shuttle's data sheet.
2. **Frame:** the size bought (tiles), the frame's own layout with its pins and supplies, untouched; the top cell's name as asked; unused outputs tied.
3. **Analog pins:** resistance, capacitance and current of the shuttle's switch within its limits (Tiny Tapeout: 500 ohm, 5 pF, 4 mA); the top metal left free.
4. **Checks, each a light:** documents there; netlist's ports and supplies; pads' settings; nothing outside the frame (XOR); DRC front and back; grid; density; antennas; LVS; output enables.
5. **Seen:** a picture, and the chip in three dimensions.
6. **Files:** GDS, LEF with pins only, netlist, in the folders asked; sent through the shuttle's own page, by the person.

These numbers and names are a shuttle's, so they belong in a kit's file, not in the program.

## Engines worth trying

From the list of a ready-made collection of open chip tools (IIC-OSIC-TOOLS: about a hundred, all in one container). What we have no answer to yet:

| For | Tool |
|---|---|
| Electromagnetics | openEMS, Palace, FastHenry2, FasterCap; an S-parameter file to a circuit: snp2le |
| Extraction with a field solver | KPEX |
| Memory | OpenRAM |
| Optimizing an analog circuit | PyOPUS |
| Test insertion | Fault |
| VHDL | GHDL, NVC |
| SystemVerilog, whole | slang for Yosys, Surelog |
| Self-checking circuit rules | CVC |
| Library characterization, to compare with ours | CharLib, lctime |
| Second simulator to compare with | Xyce, VACASK |
| Registers, blocks | rggen, Kactus2 |
| Process kits kept up to date | Ciel |

**Licences.** Run as programs of their own, as Yosys and KLayout are now, they stay apart from our code. Copying source is another matter: KLayout, KiCad, Xschem and GTKWave are under the GPL (K: check each before any copying). The rule here is to learn from
what a tool does and write our own. OpenVLSI's repository has no licence file yet: that is the owner's to choose, and worth doing before others are invited in.

**Before any of them:** a download is asked for first, and each is held against one we trust before it is relied on.

## KLayout's whole menu

Read out of the program on this Mac, so it is complete for its version. Not in our layout editor, by what a designer meets first (left out: files, bookmarks, what is above):

- **Edit:** rotate by any angle; move by, move to; make array; change layer; tap (pick the layer under the pointer, `T`); duplicate; enable and disable what may be picked, by kind; area and perimeter of what is chosen; user properties; clip a region out as a cell.
- **Zoom:** back and forward; fit what is chosen; go to a place; show a cell as the new top; descend in place, ascend; the whole view turned or mirrored.
- **View:** views that move together; finer and coarser grid by `G`; tool options by `F3`; what is under the pointer lit; crosshair; layers without fill.
- **Tools:** shapes to markers; layer stack; packages (add-ons by click).
- **Layer list, right click:** hide, show, show only this, hide empty, in view only, sort by five ways, group by layer or datatype, tabs.
- **Cell tree, right click:** hide a cell, split view, sort by area, where am I, save chosen cells as a file.

## Order

It does not change suite.md's order; it says how to do its steps, and puts five things in:

1. With **the table of what is seen and may be picked**: KiCad's ticks, KLayout's layer tabs and depth keys.
2. With **the browser of nets and errors**: Magic's live check and its light; KLayout's tags.
3. With **the device form**: KiCad's table of all devices.
4. With **Print, Annotate, Direct Plot**: Xschem's plot on the drawing; the **knob** on a value.
5. With **test benches**: CACE's file, read and written.
6. With **layout's forms**: select by `s`, the three-click wire, Partial with typed numbers; plow after them.
7. With **checks' forms**: LibreLane's table of gates.
8. With **RTL**: Verible, cocotb, mcy; schematics from Yosys's JSON; GTKWave's search.
9. **Three dimensions** and the **Ship it** list beside "learning in the app": both teach.

## Sources

Read 2026-12-26. Not every page of each; what was left out is said.
- From programs and source on this Mac: KLayout's menu; OpenROAD's window (`src/gui`: its panels, menu and part of its commands).
- [Magic](http://opencircuitdesign.com/magic/userguide.html): list of commands, key macros, tutorials 2, 3, 6, 8, 10. [Netgen](http://opencircuitdesign.com/netgen/): its first page.
- [Xschem](https://xschem.sourceforge.io/stefan/xschem_man/xschem_man.html): commands, properties, simulation, graphs, probes; part of the developer's page.
- [KLayout](https://www.klayout.de/doc-qt5/manual/index.html): about 25 pages of the manual.
- [KiCad's schematic editor 9](https://docs.kicad.org/9.0/en/eeschema/eeschema.html): nearly all. [Qucs-S](https://github.com/ra3xdh/qucs_s) and [Qucs](https://qucs-help.readthedocs.io/en/latest/): start, optimization, subcircuits, matching; its simulation and diagram pages were not found.
- [GTKWave](https://gtkwave.github.io/gtkwave/): menus and window, all; [Surfer](https://docs.surfer-project.org/): commands, cursors, gestures, remote.
- [LibreLane](https://librelane.readthedocs.io/en/latest/): flows, macros, power, timing; its table of variables in part.
- [CACE](https://cace.readthedocs.io/en/latest/), [gdsfactory](https://gdsfactory.github.io/gdsfactory/), [ALIGN](https://github.com/ALIGN-analoglayout/ALIGN-public), [OpenFASOC](https://github.com/idea-fasoc/OpenFASOC): their first pages, CACE's reference.
- [Tiny Tapeout](https://tinytapeout.com/guides/workshop/create-your-gds/) and its [analog page](https://tinytapeout.com/specs/analog/); [Caravel's project](https://github.com/efabless/caravel_user_project); [the MPW precheck](https://github.com/efabless/mpw_precheck). Efabless's own shuttle has closed (K): its checks are kept here as a list, not as a place to send to.
- [Electric](https://www.staticfreesoft.com/jmanual/): contents and seven pages; [Revolution EDA](https://github.com/eskiyerli/revolution-eda): its first page.
- [TerosHDL](https://github.com/TerosTechnology/vscode-terosHDL), [Verible's rules](https://chipsalliance.github.io/verible/verilog_lint.html), [sby](https://symbiyosys.readthedocs.io/en/latest/), [mcy](https://github.com/YosysHQ/mcy), [eqy](https://github.com/YosysHQ/eqy), [cocotb](https://docs.cocotb.org/en/stable/), [netlistsvg](https://github.com/nturley/netlistsvg): first pages.
- [IIC-OSIC-TOOLS](https://github.com/iic-jku/IIC-OSIC-TOOLS): its list. The tools under "Engines worth trying" were not tried or read about beyond it.
