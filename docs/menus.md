# Menus, editors and commands: what a designer expects, and what is here

Owner, 2026-12-26: design a whole chip by hand to find what is missing from the menus, editors and terminal that Cadence's and Synopsys's suites offer, and put it in the pipeline.

Each item below is something to add. "Here" was read from the app's source on 2026-12-26 (`app/view_editor.cpp`, `app/layout_viewer.cpp`, `app/shell.cpp`, `app/navigator.cpp`, `sim/calc.h`), not from memory.
Every item needs a command (`tests/test_api`) and a real-input check (`tools/ui_test.py`), as all else does.

Done so far (2026-12-26): the first group of the Order at the end. What it added is taken out of the tables, or named in their "Here now" column.

Marks: **[1]** a designer is stopped or slowed on every cell without it. **[2]** needed for a real block or chip. **[3]** comfort, or for experts. **(k)** from general knowledge of the tools, not
from a source read for this list: check before copying its details.

## The largest gaps

1. **No hierarchy tree**, and no edit in place in a schematic. In a layout it is there; Descend opens the cell in a tab; Return goes back.
2. **The schematic has no stretch** that keeps wires attached to what moves, and none on purpose without them.
3. **The layout cannot align or group.** Merge, layer operations, size, Make Cell and Flatten are there, for right-angled shapes.
4. **No options on a command under way in the schematic.** The layout's tools have a strip of them.
5. **No simulation results on the schematic** (node voltages, operating points), and no Direct Plot.
6. **No bindkey editor.** The shortcuts are listed, and cannot be changed.

## One way to build it

A menu item is a text, a key, a command's name and what it is for (`addItem`, `app/editor_items`). One table of those per editor (`buildMenus`) feeds the menu bar, the right-click menu, the shortcuts and `ui_actions`, so an item is
written once, and a person's own item (`menu_item_set`, menu `Right-click`) goes to the right-click menu too. A new item goes into that table, with its `on::` flags.

## Every editor

| Add | | Here now |
|---|---|---|
| A select filter: which kinds a click or a box may take | 2 | hidden layers are left out |
| Command options (F3): what a running command can be told, in a strip over the canvas | 1 | the layout's tools |
| Return to Top, Descend for reading or editing, edit in place | 1 | Descend, Return; Edit in Place in a layout |
| Hierarchy tree of the open design; where a cell is used | 1 | - |
| Replace across a cell or a library; find in a whole library | 1 | Find in a cell, then the Properties of all that was found |
| Zoom to area, previous and next view | 1 | Fit, Fit Selection, In, Out, wheel, arrows |
| Repeat the last command | 2 | - |
| Bindkey editor, with Virtuoso's and KLayout's sets to choose from | 2 | a list to read |
| Display options: grid, snap, what is drawn, how deep | 2 | layout: levels, layers |
| Align, distribute, array of copies | 2 | - |
| Bookmarks of a view; two cells side by side; an overview window | 3 | tabs |
| Compare two versions of a cell, and show what changed | 2 | - |
| Notes on the drawing | 3 | - |
| Save an image, print | 2 | `ui_grab`, no menu item |

## Schematic and symbol

| Add | | Here now |
|---|---|---|
| Move with the wires attached and without | 1 | Move, Copy, Rotate, Flip |
| Wire stubs with names on every pin of an instance | 1 | names by hand, one click each |
| Edit a parameter where it is written | 1 | the form |
| Check and Save, with a list to step through and marks on the drawing | 1 | Check, a message box |
| Highlight a net, through the hierarchy; clear | 1 | select a net |
| Annotate: node voltages, currents, operating points (gm, vth, region) | 1 | - |
| Swap a pin | 2 | another cell for an instance: Properties |
| Renumber instances | 2 | rename one |
| Wide wires and buses drawn as such; split a bus | 2 | buses by name |
| Net expressions, inherited supplies | 2 | - |
| Off-sheet connectors, several sheets **(k)** | 3 | - |
| Symbol: pin table, arcs, selection box, a symbol from a text block, pins by side | 2 | shapes, a symbol of a schematic |
| Print the hierarchy; a bill of devices | 2 | - |

## Layout

| Add | | Here now |
|---|---|---|
| Part of a shape: one edge or corner chosen, split, notch, round a corner | 1 | Stretch |
| Group, Ungroup | 2 | Make Cell, Flatten |
| Merge, size and combine slanted shapes | 3 | right-angled ones |
| Bus: several paths at once; multipart paths | 1 | one path, its width, ends and angle |
| Interactive wiring: follows the net from a pin, vias as the layer changes, widths by the rules, a route's style for rows of devices | 1 | Path, or route every net |
| Rules checked as one draws | 1 | DRC as a run |
| Generate from Source by choice; Update from the schematic, and what differs | 1 | Generate all |
| Choose in both: schematic and layout select each other as one works | 1 | after LVS, by a marker |
| Route the net chosen; unroute; lock a route | 2 | all nets |
| Rows and patterns of devices as symbols (A B B A) moved by hand before they are drawn; dummies | 2 | matched pairs by a constraint |
| Constraint panel: every matched, symmetric, shielded, wide net, listed and edited | 2 | commands and the Edit menu |
| Abut devices, chained diffusions | 2 | placed cells abut |
| Pins from labels; boundary; blockages; areas for one well | 2 | Pin |
| Rulers: angle, radius, area, several segments | 3 | Ruler |
| Snap angles (right, diagonal, any), gravity on and off | 2 | edges within 6 pixels |
| Layer sets saved by name; only used layers; order, stipple | 2 | Show All, Hide All, a click |
| Trace a net's resistance; a density map | 3 | - |
| Compare two layouts (XOR) | 2 | in a gate only |

## Simulation and waveforms

| Add | | Here now |
|---|---|---|
| Direct Plot: click a net or a terminal, by kind of analysis | 1 | Plot Net |
| Outputs chosen on the schematic | 1 | typed |
| Results browser: every signal of a run as a tree, with a search | 1 | expressions typed |
| Markers: point, vertical, horizontal, delta, at an edge, at a specification; a table of them | 1 | cursors |
| Strips: split, combine, move a trace; a second Y axis; log axes; one signal against another | 1 | one plot |
| Calculator window: keys, a stack, functions by group, a signal by a click | 1 | a line to type in |
| Results as a table; CSV | 1 | - |
| Plots saved and loaded; image out | 2 | - |
| Histogram, eye diagram, spectrum | 2 | numbers only |
| Overlay two runs | 2 | Compare, as a table |
| Save and load an ADE state; copy a test; run one point | 2 | history |
| Optimize sizes to the specifications | 2 | sweeps |
| Report as a page | 2 | - |

**Calculator functions** to add to `sim/calc.h`, from ngspice's own functions and commands, Xyce's measures and the public data sheet of Synopsys's Custom WaveView: exp, ln, sin and the other plain mathematics; integral, derivative,
running average, interpolation, a piece cut out, phase unwrapped, group delay; fft and its inverse, power density, windows; frequency, period and duty cycle against time; peak, peak to peak, mean, standard deviation, a wave's
least and greatest place; SNR, SNDR, SFDR, ENOB; INL, DNL, histogram; jitter against a reference; eye; analog to digital and back; error against another wave.
([1] for the first three groups, frequency, peak to peak and standard deviation; the rest [2].)

## RTL, synthesis, place and route, sign-off

| Add | | Here now |
|---|---|---|
| Trace a signal's driver and loads, with values from a waveform beside the code **(k)** | 1 | - |
| Schematic of the RTL and of the gates; a path's cone of logic | 1 | - |
| Design tree of modules, with area, cells and power | 1 | totals a stage |
| Inspector: click a cell, net or pin and see all there is, with links | 1 | layout picks |
| Clock tree viewer: skew and latency by branch, picked on the layout | 1 | - |
| Heat maps: placement density, congestion (estimated and routed), power, voltage drop | 1 | voltage drop |
| Slack histogram; paths by group; a path and its cones drawn | 1 | the worst paths, one drawn |
| Floorplan: cores by utilization and ratio, rows, halos, blockages, regions; pins placed by side | 1 | die, memories |
| Power planning: rings, straps, rails, connect by name; seen before the run | 1 | straps by layer |
| Run one stage, stop after one, go on from one | 1 | whole runs |
| Constraints editor: clocks, delays in and out, exceptions, and what they leave out | 1 | an SDC file |
| Filler, tap and spare cells as choices | 2 | in the flow |
| Highlight by module, by net, by selection, in colours | 2 | - |
| Resize or buffer from the layout, too | 2 | from a path |
| DRC and antenna findings of the router, stage by stage | 2 | the final DRC |
| Power domains (UPF) | 3 | - |

## Terminal

Every command is there in Tcl and Python. To add:

| Add | |
|---|---|
| Completion of commands and parameters, and `help` by topic | 1 |
| Every click written as its command, to copy into a script | 1 |
| Ask and change objects by a pattern, as `get_cells`, `get_nets`, `get_property` do | 1 |
| The OpenROAD and OpenSTA consoles on a run, open at its stage | 2 |
| A start-up script for a person and for a workspace | 2 |
| A script of the session, to run again | 2 |

## The chip by hand

The way to find the rest. One mixed-signal chip on SG13G2, by mouse, keyboard and terminal alone, no gate script and no command that a menu does not name:

- **What:** a bias and a two-stage amplifier drawn by hand, a comparator, a small digital block from Verilog, an SRAM, pads, seal ring and fill; DRC and LVS clean, simulated from its layout, tested at its pads.
- **How:** in the real window, macOS's own events. Each time a step takes a detour, a typed name, JSON or a script, it goes into the log below with the step, what was wanted and what was done instead.
- **When:** now, for a first list from the app as it is; and again after each group below. The measure is the number of detours and of clicks.
- **Then:** the same chip on SkyWater 130, once its cells and pads come from the kit.

### Log

2026-12-26, the first walk, from an empty workspace to a counter in its pads and a bias cell, offscreen by simulated mouse and keys. **Fixed** items were mended as they were met.

| Step | Wanted | Did instead | Item |
|---|---|---|---|
| Install a process | choose its folder and model file | typed two paths; Browse was behind a right click | **Fixed**: Browse and Choose buttons in every form |
| Any form | know what is wrong, and keep what was typed | the form closed; the reason was in the command window | **Fixed**: it stays open and says it |
| A library | name it, say its process | a file's path, then a second form for the process | **Fixed**: one form, the path optional |
| A schematic | New Schematic | a cell, then a view, its type and name typed | **Fixed**: File and the right click, New Schematic, Layout, Symbol, Simulation, Verilog-A |
| An empty drawing | know how to begin | nothing said | **Fixed**: a line in the middle of it |
| Place a transistor | find it by name | its library first; cells with no symbol offered | **Fixed**: Find, over all libraries |
| See its size | w and l beside it | `[@w] [@l]` until they were set | **Fixed**: the standard ones show |
| A pin on a wire's corner | joined | apart, with no warning | **Fixed**: joined, as anywhere along a wire |
| A wire right after a click | its first point | taken for a double click and lost | **Fixed**, in both editors |
| A symbol of the cell | ground below, supply above | both above | **Fixed** |
| Set a size | a form with units and limits | names and values | suite.md 1, under way |
| Simulate what is drawn | a menu item | a guess: a view named maestro | **Fixed**: Simulation > Set Up Simulation |
| The first test | the drawn circuit, its models, one analysis | an empty table; what was typed in a new row vanished | under way |
| A layout from the schematic | a menu item | a command known by its name | **Fixed**: Create > From Schematic, and in the schematic |
| Check the layout | from its own menu | the Verify panel, or Tools | **Fixed**: Check > Design Rules, Against the Schematic |
| Write a first design in Verilog | a new file | an editor elsewhere, then its path | **Fixed**: New design, a counter and its test |
| Panels with nothing in them | say what goes there | blank | **Fixed** |
| Implement a small design with every default | a layout | failed: too small a core for the power straps | under way |
| Know why a run failed | the reason, first | the reports of stages that never ran; the reason in the command window | under way |
| New run of a design that is open | its own settings | a blank form, another process | under way |
| Make a block of a finished run | a click | the standard cells had to be brought in first, by a command | **Fixed**: it does so itself |
| A chip's pads in its schematic | a pad for each pin | fifteen cells placed and named one by one | **Fixed**: Create > Pads for Every Pin |
| Arrange the pads | see them and move them | JSON | **Fixed**: Create > Pad Ring, four lists to drag between, each pad first where its block has the pin |
| The seal ring | as large as the pad ring | the size typed again, another one offered | **Fixed** |
| Route the pads | clean | 104 shapes off the grid: a block of an uneven size | **Fixed** |
| A whole chip | clean and matched | | Done: 2.8 million shapes, LVS matched, IHP's DRC clean but for Seal.m, which its own ring gets too |

2026-12-26, the second walk: an amplifier of five transistors, on screen, by hand.

| Step | Wanted | Did instead | Item |
|---|---|---|---|
| Place the next part | as it is drawn | turned and flipped as the last one | **Fixed** |
| P-channel transistors | the source at the supply | upside down: nothing shows which end is the source. It works the same (they are symmetric), and the operating point reads Vgs 0 | **Fixed**: an arrow on the source |
| A wire ending on another's corner | a dot | joined, no dot | **Fixed** |
| A symbol of the cell | its names readable | the cell's name on a pin's | **Fixed**: the name goes above the box |
| One of two selected parts | a click chooses it | both stayed selected | **Fixed** |
| Turn a part in its Properties | the list | it closed at once, now and then: the double click's release was taken by the list | **Fixed** |
| Results of a test bench on the amplifier's own drawing | View > Operating Point | "no run of amp": only the simulated level is annotated | to do, with the operating points |
| See the curve behind a result | double-click it | the viewer opened empty; no menu on a signal; the expression typed again | to do |
| Match two transistors | be told at once that they need fingers in fours | told when the layout was generated | to do |
| Simulate the layout with its wiring | one click on the extraction | a config view made, its view list typed, the test's design typed | to do |
| The same test on another design | copy the row | no menu on a test; the models would have to be typed | to do |
| Edit the tests | the row under the pointer | the notice above the table went away and the rows moved up: the next click changed another one. Run took the setup as last saved, without a word | to do |
| Compare two runs | a fall with its sign | the change without one | to do |
| Read an output's expression | the column as wide as it | cut, while Max took the room, until the first run | to do, with ADE's tables |
| The amplifier | specification met, clean, matched, met again as laid out | | Done: 26.4 dB and 38.6 MHz drawn, 26.4 dB and 37.7 MHz with its wiring; DRC 0, LVS matched |

## Order

1. Done: the table of items, right-click menus, selection, clipboard, Properties, rotate and flip, Return.
2. The first walk of the chip by hand; its log puts what follows in order. Done once, to a counter in its pads; next the amplifier and the comparator, an SRAM, and several blocks in one chip (`layout_route_chip` takes one).
3. Done: the layout's merge and layer operations, make cell, flatten, edit in place, Mark Net, command options.
4. Schematic: stretch, stubs, highlight, annotation; cross-selection with the layout.
5. Waveforms: markers, strips, results browser, calculator window and functions.
6. Digital: inspector, heat maps, clock tree, slack histogram, floorplan and power by hand, stage by stage.
7. RTL: driver and load tracing, schematics of RTL.
8. Interactive wiring with rules live; constraint panel; device patterns.
9. Bindkeys, consoles, layer sets, the rest.

## Sources

Read:
- Virtuoso's editors: [Berkeley EE140, editing shortcuts, 2025](https://people.eecs.berkeley.edu/~pister/140sp25/labs/Cadence_Editing_Shortcuts_Sp25.pdf); [Virginia Tech, bindkeys](https://mics.ece.vt.edu/ICDesign/Tutorials/AnalogIC/bindkeys.html) (an old release, 5.1.41);
  [docs-ee, layout](https://docs-ee.readthedocs.io/en/latest/cad/cadence/virtuoso/layout.html).
- Waveforms and calculator: ngspice 47's source, [Xyce](https://xyce.sandia.gov/), [Qucs-S](https://github.com/ra3xdh/qucs_s), [Custom WaveView's data sheet](https://www.synopsys.com/content/dam/synopsys/verification/datasheets/Custom-WaveView-ds.pdf).
- Innovus: labs of [Georgia Tech](https://limsk.ece.gatech.edu/course/ece6133/lab/innovus.pdf) and [Auburn](https://eng.auburn.edu/~nelsovp/courses/elec5250_6250/slides/ASIC%20Layout_2%20%20Digital%20Innovus.pdf). They name a few menus only.
- Synopsys Custom Compiler: [datasheet](https://www.synopsys.com/content/dam/synopsys/implementation-signoff/datasheets/custom-compiler-ds.pdf), [its layout assistants](https://www.synopsys.com/blogs/chip-design/custom-compiler-layout.html).
- OpenROAD: its GUI's own source (`src/gui`). KLayout: [its manual](https://www.klayout.de/doc-qt5/manual/index.html), in part.

Sources are open ones only: the rule is in [suite.md](suite.md). Not found in public, and so not covered item by item: the full menus of Synopsys's Fusion Compiler, IC Compiler II and Verdi, and of Innovus. Their manuals are behind a customer's login. The rows on their ground
come from OpenROAD's GUI, the labs above and general knowledge.
