# The whole suite: every tool, form and setting to add

Owner, 2026-12-26: everything a chip designer's suite offers is to be known, and added. [menus.md](menus.md) lists menu items; here are the **forms** an engineer works in, their fields, and the **tools** we have no window for.
How the free and open tools do the same is in [open-tools.md](open-tools.md): read its row before building one of these.

**Written again from open sources, 2026-12-26.** An earlier draft used makers' manuals that are for their customers only, some of which forbid use for a product like ours. Nothing is taken from those here. **The rule for this list:**
a row needs a source anyone may read: a page the maker publishes for all, a lab or course a university wrote, a paper or talk, an open-source program. A manual marked confidential, or for licensed customers, is not a source, wherever a copy
lies: look at its first pages before reading on. Names and layouts are to be our own.

**P**: 1 a designer needs it on every cell; 2 for a real block or chip; 3 for experts. It is our judgement. **From**: a code from "Sources", at the end. **Here**: read from our source on 2026-12-26; empty: nothing, or not looked at.
Every item needs a command (`tests/test_api`) and a real-input check.

## What is worst

Seen in our own app:

1. **A transistor's properties are a table of names and values**: no units, limits, linked fields, or operating point.
2. **An analysis is typed as text** in a table's cell (`tran step=1n stop=1u`).
3. **No stimulus editor**, and the parts library has no piecewise-linear source, bit pattern or switch.
4. **No results to print**: operating points, noise by device, mismatch by device.
5. **No checks while simulating.**
6. **Nothing for a new material's device**: no process, device or model-fitting window, which a company with its own material needs first.

## 1. A device's properties

| Add | P | From | Here |
|---|---|---|---|
| A form by device type, from the kit: fields in order, prompt, unit, default, limits | 1 | COL, BUF | names and values |
| Width, length, fingers, multiplier that follow each other | 1 | COL, BUF | w, l, ng, m, unlinked |
| A table of all devices: a row each, a column a parameter; group, filter, copy down, out to a file | 1 | KIC | the selection only |
| Value on a slider, with least, most and step; keep it or go back | 1 | QS, KIC | — |
| A model from a file: search it, see its code, a table of the symbol's pins to the model's | 1 | KIC | typed |
| One device left out of simulation, of layout, or of LVS; or shorted; seen at a glance | 2 | XS, KIC | — |
| What is written beside a symbol: chosen texts, size, by rule from a parameter | 2 | XS, REV | fixed labels |
| A drawing whose pins change with a parameter (a bus's width, a switch's ways) | 3 | REV | — |
| Change one kind of device for another over: this one, those connected, the cell, the library, all; pins matched by place; parameters kept | 1 | EL | one instance |
| Size from gm/Id curves | 1 | PYG | — |
| Gate sizes by logical effort: equal delays, step-up, wire's share | 3 | EL | — |

## 2. Parts for a test bench

Here: `res cap ind vdc idc vsin vpulse vcvs iprobe port`.

| Add | P | From |
|---|---|---|
| Sources by a form with the wave drawn: sine, pulse, piecewise linear, exponential, noise, random, AM, FM; voltage and current | 1 | KIC, QS, NG |
| Controlled sources, all four; by an expression; switches; transmission lines; coupled inductors | 1 | NG |
| Ports with impedance, power, order | 2 | QS |
| Differential voltage probe (click two nets); current probe; a net's label saves its voltage | 1 | QS |
| Measured waves as a source: out of a run as piecewise linear, VCD or a table | 2 | CWV |
| IBIS buffer, with least, typical, most | 2 | KIC |
| N-port from a Touchstone file; its conversion to and from CITI, CSV | 2 | QS, NG |
| Behavioural blocks, Verilog-A from a subcircuit's form | 2 | QS |

## 3. Making a test bench

| Add | P | From | Here |
|---|---|---|---|
| **The datasheet as the bench** (CACE): name, authors, kit; pins with kind, direction, least and most voltage and current; conditions as typical, least, most, a list, or steps (linear, logarithmic); each result with its least, typical and most, and what a miss means | 1 | CA | outputs with min and max |
| In the same sheet: area, DRC, antenna and LVS as results that pass or fail | 1 | CA | apart |
| A row's buttons: simulate, check, edit, copy, delete, plot, **hints**; run all; stop | 1 | CA | — |
| What it runs on: schematic, layout or extracted; make the netlist again or not; how many at once | 1 | CA | config view |
| Results of a row: table, the conditions held, the one to use as x axis; a page as HTML | 1 | CA | Detail |
| Named benches in a drop-list, a corner matrix with each (libraries, variables by range, temperature) | 1 | MON, KIC | tests |
| Mixed signal: RTL with transistors in one run | 2 | CWP | lockstep in the engine |

## 4. Analyses

A form, not a text: the list of analyses, each with its fields and units, and an options page.

| Form | P | From | Fields |
|---|---|---|---|
| Operating point | 1 | NG, XY | node guesses, forced nodes; saved to a file and begun from it |
| DC sweep | 1 | NG, MON | source or parameter; start, stop, step; several, the first is the x axis |
| Transient | 1 | NG, XY | step, stop, start of saving, largest step; start conditions; method; stop, step and go on; state saved and loaded |
| AC, noise | 1 | NG | sweep by decade, octave, linear; output net or pair; input source |
| Transfer, pole-zero, sensitivity | 2 | NG, XY | input, output; poles, zeros or both; sensitivity in DC, AC and time |
| S-parameters | 2 | NG, XY, QS | ports; sweep; noise; to Touchstone |
| Harmonic balance | 2 | XY, QS | tones, harmonics |
| Sweep of anything | 1 | XY | by step, by list, or by a table whose rows go together |
| Monte Carlo and its kin | 1 | XY | plain sampling; sampling inside one run; polynomial chaos |
| Fourier, spectrum | 1 | NG, CWV, XY | from, to, points, window; SNR, SFDR, SNDR, THD, ENOB |
| Measured again on a kept run, without simulating; error against a reference wave | 1 | XY | the measure; the file; the norm |
| Stability, periodic (`stb`, `pss`, `pac`, `pnoise`) | 1 | ours | in the engine; forms to make |
| Post-layout, electrothermal, reliability, faults put in | 2 | CWP | what each needs is to be worked out from papers |

**Options pages**, by what they belong to (Xyce's own division): device, time steps, nonlinear solver, linear solver, continuation, sampling, output, measures, restart, spread over machines. **(XY)**

**When it does not converge**: hints by the row that failed: gmin steps, relative tolerance, the other integration method, node guesses, a shunt resistance. **(CA)** The netlist mended first: other names for ground, parts joined to nothing, a
resistor on nodes left hanging. **(XY)** P1.

## 5. Running, and what comes out

| Add | P | From | Here |
|---|---|---|---|
| Queue: state, input, output, started, elapsed; stop, pause; two runs' netlists compared | 1 | CA, SC | jobs list |
| A run rerun as it was; a failed step packed up to send to someone | 2 | SC | runs kept |
| Click a net for its voltage, a pin for its current | 1 | KIC, COL | Plot Net |
| Outputs chosen on the drawing | 1 | COL, VEM | typed |
| Operating point beside each device, at the plot's cursor | 1 | XS | — |
| A plot on the schematic itself | 1 | XS | — |
| Kinds of plot: x-y, polar, Smith (impedance, admittance), table, 3D, timing, truth table | 1 | QS | one plot |
| Its form: line and marker styles, colour by sweep step, left and right axis, log, limits, number format | 1 | QS | — |
| Marker's form: place, digits, real and imaginary or size and angle, Z0 | 1 | QS | cursors |
| Live readouts fixed to a plot: slope, delta, mean, peak to peak, RMS | 1 | CWV | — |
| Measurement tool: time, frequency, statistics, level, S; drawn on the wave; saved and used on the next run | 1 | CWV | expressions |
| Toolboxes: ADC (histogram, INL, DNL, SNR, SFDR, ENOB); jitter against an ideal or real reference; eye with its opening found | 2 | CWV | — |
| Analog to digital and back; data thinned to an error | 2 | CWV | — |
| Out: a trace or the whole plot as CSV, PNG, SVG | 1 | QS, KIC | — |
| Corners with their variables, libraries, temperature | 1 | MON, CA | a table |
| Requirements first, tests given out, linked; late and missing ones shown; a report | 1 | CWP | tables |
| Extracted netlist with every corner in one; from a net to its R and C on the layout and back; parts from layout, the rest from the schematic | 1 | CWP | Compare |
| RF helpers: matching (L, stubs, stages), attenuators, filters active and passive, combiners, line calculator, receiver budget | 3 | QS | — |

## 6. Schematic, symbol and layout

[menus.md](menus.md) has these item by item; [open-tools.md](open-tools.md) how the open ones do it. More fields:

### Schematic and symbol

| Add | P | From |
|---|---|---|
| Rules of the check, each error, warning or ignore; pin kinds against pin kinds; one left out with a comment; level changed from the marker | 1 | KIC, REV |
| Wire: cut at a point, joined, collapsed; bend turned; choose all that connects up to a junction | 1 | XS |
| Values pushed through the logic by hand: 0, 1, X, Z | 2 | XS |
| Numbers given again: what (chosen, page, all below), in which order | 2 | LEP, REV |
| Hierarchy editor: view list, stop list, a row a cell with the view found and one's own choice | 1 | REV |
| Per format, a device's own line and whether it is left out: SPICE, Verilog, VHDL, LVS | 2 | XS |
| Checked out and in, with a comment; a cell's history; go back | 2 | EL |

### Layout

| Add | P | From |
|---|---|---|
| **Table of objects seen and selectable**, opacity by kind, other layers dimmed or hidden, sets and views kept under keys | 1 | KIC, OR |
| Search and replace: kind, conditions, this cell or below; find, delete, change; kept by name | 1 | KL |
| Layers combined: OR, AND, XOR, NOT, grow, shrink; which inputs go after; into which layer | 1 | TAN, REV |
| Cut by a line; slice; nibble; merge; spread all beyond a line | 1 | UCSB, EL, REV |
| Snap to: vertex, edge, middle, centre, crossing, instance; each on or off | 1 | LED |
| Move exactly, by x and y or by angle and length; place against another thing | 1 | KIC |
| Arrays: grid, staggered, round; count, angle, numbers | 2 | KIC |
| Ruler's form: ends, outline (diagonal, box, ellipse), angle, labels by formula; a passing origin to measure from | 2 | KL, UCSB |
| Path: width, ends, angle; typed steps while drawing; last corner taken back | 1 | KL |
| Router by hand's settings: a layer on or off, width, cost across and along and to turn; contacts; spacings; time limit | 2 | MG |
| Plow: how far jogs reach; straighten after | 2 | MG |
| Repeat the last wire wherever the same pair of pins is found | 2 | EL |
| Find the short: the path that joins two labels | 1 | MG |
| Fill: which region, border, what to stay away from and how far, fill cell and its step, a finer second one | 2 | KL |
| Cross-section along a line, from a list of process steps | 2 | MON |
| Guard ring round any shape; rounded and cut corners; a layer resized as a mask bias | 2 | LED |
| Rules live, with a mode that refuses the move, and the distance to the nearest edges | 1 | LED, MG |
| Vias put in where metals cross; missing ones listed and why; bus tools; clones that follow; arrays without a new level | 1 | CWP |
| Current, resistance and voltage drop looked at while drawing | 2 | CWP |
| Two layouts side by side, moving together; review with a checklist and flags | 2 | CWP, KL |
| Clean up: doubled, in line, hanging; shown before it is done | 2 | KIC |
| Why this distance: two things picked, the rule that won and the ones that lost | 1 | KIC |
| Wafer map, bonding report | 3 | LED |

**Constraint panel**, its kinds from ALIGN's own list **(AL)**, P1: order, abut, align, spread; aspect ratio, largest size, halo; symmetric pairs, blocks, nets; same template; closer together; on an edge or corner; on a grid; distance between
blocks, across, along; guard ring; unit capacitors with dummies; a net's priority, shield, criticality; where a pin goes; supply and clock pins; do not route, do not recognize; layers a net may use; groups with a name. Those found by
a program (MAGICAL, ALIGN) are proposed, and can be changed.

## 7. Physical checks

| Add | P | From | Here |
|---|---|---|---|
| Run window: a column of steps (rules, inputs, outputs, run control, transcript), those not filled in marked; run; results open after | 1 | TAM, NUS | a few fields |
| DRC inputs: whole hierarchy or flat; from the window or a file; top cell; an area; ticks from the deck: off-grid, angle, antenna, recommended rules | 1 | TAM, ETH | recommended on or off |
| Outputs: results file, a summary replaced or added to | 2 | NUS | — |
| Results: every check with a tick or cross and its count; filters: all, not solved; numbered results, two clicks to go there; the rule's words and place in the deck beneath | 1 | TAM, NUS | markers by rule |
| Only the layers a rule is about, lit as one steps | 1 | NUS, RVE | — |
| Antenna and density results with their numbers: ratio, area a layer, window | 2 | SIE | — |
| Left out with a reason; kept over runs, and dropped when the shape changes; a page of them | 1 | RVE | — |
| LVS run: layout against netlist, netlist against netlist, or extraction alone; cells that match by name | 1 | TAM | layout against schematic |
| LVS results: extraction's and comparison's apart; a table by cell of nets, devices, ports on each side and the difference; wrong nets, ports, devices | 1 | SIE, ETH | differences listed |
| Both netlists drawn side by side, lit together | 2 | SIE | — |
| Each error in a plain sentence; a short walked, cut for trial, and checked again without a new run | 1 | RVE | — |
| LVS settings: pins that may be traded, series and parallel joined, tolerances, classes said to be equal, cells as black boxes, smallest C and largest R, split gates | 1 | NET, KL | fixed |
| Extraction: R, C, both; coupled or to ground; ground's name; nets chosen; names of layout or schematic | 1 | NJI, UCR | R and coupling |
| Its finer settings: halo, step, thresholds for C and R, short pieces joined or not | 2 | MG | — |
| Nets by resistance and capacitance, sorted; between two points, the path lit | 1 | SIE, RVE | — |
| Checks by path: ESD, overvoltage by voltages carried through devices, domains crossed, current density, rules by voltage | 2 | PER | rules on one net |
| Well check: contact in each well, farthest tap | 2 | EL | well with no tap |
| Checks written by hand: the measures a rule may use (width, space, separation, notch, enclosure, overlap, grid, angles, area, holes, density, antenna) offered as a list, syntax checked | 2 | KL, KIC | kit editor's rules |
| **Repair**: a failed check has an ordered list of cures (diodes, more passes, lower density, one cell not used, a pin moved); one is tried, run again from the stage it touches, and kept only if nothing else got worse; the deck itself is never changed | 1 | R2G | — |

## 8. RTL, simulation and proof

| Add | P | From | Here |
|---|---|---|---|
| **One time for all panes**; beside every variable, line and message, a jump: what caused this, when next, when last | 1 | IND | cursor |
| Tree of possible causes; go back and try another | 1 | IND | — |
| Log as a table: filters on any column, kept; errors lit; messages on the wave | 1 | IND | text |
| A print added to a line after the run, with no new run | 2 | IND | — |
| Step forward and back through a recorded run; variables; lines that ran | 2 | IND | — |
| Two waves compared: where they first part, signals sorted by when | 1 | WM | — |
| A wrong value, or an X, followed back through its drivers | 1 | WM | — |
| Values at the marker written in the source and on the schematic | 1 | SVP | — |
| Wave as a timing drawing, and a register's fields as a picture | 2 | WD, VP | — |
| Simulator's run form: build, elaborate, run apart; what may be looked at; warnings off by code or raised to errors; X carried on; threads; time limit; seed | 1 | OT, HAM, NVC | few choices |
| Coverage: line, branch, expression, toggle, state, user; which modules; toggles of ports only | 1 | OT, VER, NVC | one run's |
| Runs merged, by union or by what they share; report by instance or by type, short or long | 2 | OT, NVC | — |
| Left out by a file, with a comment and a reason | 2 | OT, NVC | — |
| Which test earns the most | 2 | VER | — |
| Regressions: a tree of tests with filters; only what a change touches; likely failures first; the same seed again; how many at once; results as XML | 1 | VU, CO | one test a run |
| Requirements followed to tests; a page | 2 | OSV | — |
| This warning left out: writes the line itself | 1 | VER | — |
| Schematic of RTL: width, sign, colours, links to the source; and a simpler drawing of the flow of data | 1 | YO | — |
| Logic played with: switches, lamps, step, next event | 1, for learners | DJ | — |
| **Proof's form**: bounded, for ever, cover, liveness; depth; first steps skipped; time limit; several clocks; engines and solvers | 1 | SBY | prove |
| Equivalence's table: matched, joined, split; a strategy each | 2 | EQY | button |
| Connections proved from a table of source and destination, a path checked first | 2 | OT, JAS | — |
| Setup for proof: signal cut and left free, clocks with ratio and edges, reset, assumptions | 1 | OT | — |
| More uses of proof: registers, X, unreachable code, security, low power, datapath, a circuit against its later version | 2 | JAS, VCF | equivalence |
| A RISC-V core proved: which checks, how deep each | 2 | RVF | — |
| Registers from a table or SystemRDL: RTL, C header, pages, UVM model, IP-XACT | 2 | PRD, RGG | — |
| IP blocks: bus interfaces, ports, memory maps, files, and a drawing that joins them | 2 | KAC | — |
| C to RTL: clock, unroll, arrays, pipeline; several settings compared; delay seen on its graph | 3 | XLS, DYN | — |

## 9. Synthesis, place and route

Sections of one window over a run: most is data OpenROAD already gives us.

### The window

| Add | P | From | Here |
|---|---|---|---|
| **What is seen and selectable**, a row a kind: nets (signal, power, ground, clock, reset, tie, scan, analog); cells (plain, sequential, clock buffer, clock gate, level shifter, fill, tap, tie, antenna, macro, pad, bump); rows, tracks, grids, pins, regions; saved | 1 | OR | layers |
| Tree of modules with counts and area; choose or light what is inside; its colour | 1 | OR | — |
| Inspector: next and back over the selection, its paths, a buffer put on a net | 1 | OR | layout picks |
| Highlight in eight numbered groups; a window of what is chosen and lit | 1 | OR | — |
| Right click: nets in, nets out, its buffer tree; clear by kind | 1 | OR | — |
| Find by kind, name and property, by command too | 1 | OR | — |
| Focus on chosen nets, the rest hidden; cone before and after a pin | 1 | OR | — |
| **Heat maps**: density, pins, routing, estimated wires, power, drop; grid, least, most, log, reversed, numbers shown, legend | 1 | OR | voltage drop |
| Clock tree: by clock and corner; drawn on the layout; a branch hidden; its path lit | 1 | OR, BRE | — |
| Labels, rulers with names | 2 | OR | Ruler |
| Pictures and films by script; the whole run as one page to send | 2 | OR | — |
| Flow as a graph: click a step for numbers and files; a table of runs side by side | 1 | SC | runs, stages |
| A list of steps, each with state, run, settings, log, and "stop after this" | 1 | QF | whole runs |

### Bringing a design in, and synthesis

| Add | P | From | Here |
|---|---|---|---|
| Modes, corners and wiring as a table of cases | 1 | STA | by command |
| Constraints checked, a tick each: inputs with no delay, outputs, no clock, several clocks, ends with no limit, loops | 1 | STA | — |
| Synthesis form: strategy, hierarchy kept or not and from what size, adders, multipliers, clock gating, cells not used, warnings that stop the run | 1 | LL, ORF | text |
| Several strategies tried and compared | 1 | LL | exploration |
| Reports: timing, area, gates, clock gating, power | 1 | BRE | per stage |

### Floorplan and power

| Add | P | From | Here |
|---|---|---|---|
| Blocks placed against an edge or each other, in arrays; held softly; halos; blockages hard and soft, for cells and for wires; guides and regions | 1 | BRE, HAM | die, memories |
| Pins by side and order, from a file; places kept free | 1 | LL | the flow's |
| Floorplan as a picture before the run | 1 | HAM | tab |
| Global connections: rows of cell pattern, pin pattern, net, region; run; clear | 1 | OR | the flow's |
| Rings (width, space, offset), straps by pitch or by a share of the tracks, rails | 1 | LL, HAM | straps by layer |
| Grid checked before it is built; failed vias listed; taken out again | 1 | OR | — |
| Power switches in a chain or star | 3 | OR | — |
| Bumps: a grid with some left out, seen from the chip and from the board | 3 | HAM | — |
| Memory made of standard cells, or by a compiler: words, bits, write mask, ports; corners; what comes out | 2 | OR, RAM | IHP's |

### Placement, clock, routing

| Add | P | From | Here |
|---|---|---|---|
| Clock's form: groups by size and diameter, buffers for root and leaves, limits, wire rule, useful skew | 1 | LL, BRE | the flow's |
| Its debugger: tree against time, longest path lit in a colour | 1 | BRE | — |
| Wells' taps, ties, fillers, decoupling to a wished total | 2 | HAM, OR | in the flow |
| Repair's form: which moves, in what order, margins, power given back | 1 | ORF, LL | margins |
| Antennas by jumps or by diodes | 1 | LL | the flow's |
| Routing's form: passes, layers a kind of net may use, pictures between passes | 2 | LL | text |
| Changes by hand from a list: buffers, diodes, cells swapped | 1 | LL | from a path |
| Block handed on: outline, timing model a corner, its edge logic | 2 | BRE, STA | Make Block |
| Settings searched: least, most, step a knob; way of searching; weights for speed, power, area; runs drawn against each other | 2 | ORF | exploration |
| Closure in one cockpit: netlist, slack, path, layout; many changes at once; **why this one cannot be mended** | 1 | PC | — |

### Several dies

| Add | P | From |
|---|---|---|
| Stack read from 3Dblox; seen in three dimensions; heat laid over it | 3 | OR |
| Checked: marks and bumps lined up, faces that touch, dies that float or overlap, connections | 3 | OR |
| Planner: which die on which, face up or down; timing, heat, power and stress of the stack | 3 | CWP |

## 10. Sign-off, test, power, libraries

| Add | P | From | Here |
|---|---|---|---|
| Timing table: columns chosen; setup, hold; from, through, to; corner; one path an end; clock spelled out; ends with no limit | 1 | OR | worst paths |
| Slack histogram, by group and clock; a click filters the table | 1 | OR | — |
| A path's logic levels and delay, buffers left out | 2 | OR | — |
| Fastest each clock can go; a path to SPICE; a margin on a path | 1 | STA | minimum period |
| Variation, crosstalk, glitches as choices; what two clocks share taken out | 2 | HAM | derates, crosstalk |
| Power from a stretch of a recording, or by set activity; how much was covered; the worst cells | 1 | STA | by kind and cell |
| Several recordings by name; power against time, by kind | 2 | HAM | drop over time |
| Drop: still, moving with a recording, or without one; supplies as bumps, straps or all, with resistance; electromigration | 2 | OR, HAM | still and moving |
| Scan's form: longest and most chains, clocks mixed or not, names | 2 | OR | chain count |
| Patterns' form: coverage wished, how many to begin with, most | 2 | FA | patterns |
| Test tool's three states (build, check, test); fault list; fail after which limit; formats out | 2 | KGP, NYC | — |
| Failing chips to a place on the layout | 3 | CWP | — |
| Low-power checks in three steps: intent, design, supplies; one error for each group alike | 2 | VLP | — |
| Libraries: corners foretold, and worked out between two | 3 | CWP | per cell |
| Heat: still or over time; what the board and package hold; maps by layer; the loop with currents | 3 | CEL | — |
| **Ship it**: a shuttle chosen, its own checks as lights; see below | 1 | TT, WS, CF, IHP | seal ring, fill |
| **After the chip comes back**: pick a design, set clock and pins, switches and lamps; the same Python tests on the board as in simulation | 2 | TT | — |

**Shuttles as kits' files (each its own list of checks):**
- **Tiny Tapeout (TT)**: Magic and KLayout DRC, pins, boundary, power pins, layers, cell names, analog pins, the Verilog's syntax; the form asks for title, how it works, how to test, clock, pinout.
- **wafer.space (WS)**: one top cell, its origin, the slot's size (whole, or halves), zero-area shapes, density, antennas, DRC by two tools, marks to identify the chip.
- **ChipFoundry (CF)**: top cell, pads' settings, power grid, density, XOR against the frame, DRC front, back and off-grid, spikes, cell names, output enables, LVS.
- **IHP's open run (IHP)**: a folder with its name's form, its kind (analog, digital, RF, mixed), a file on what is in it, DRC, LVS, seal ring and fill. Read again before use: runs change.

## 11. A material or device of one's own

What a company with gallium nitride, nanotubes or light needs before any of the above. No open kit was found for the first two: here the bring-your-own kit matters most.

| Add | P | From |
|---|---|---|
| **Study as a table**: tools across, a row an experiment; a parameter added splits the rows; state of each step by colour; a branch left out; sets by name | 2 | STF |
| Process as a list of steps: deposit (material, thickness, dopant), implant, anneal, etch by a mask, grow; variables; checked before it runs | 2 | SJS |
| Masks drawn, and the line across them to be simulated | 2 | SJS |
| Material from another: name, kind, what it starts from, then band gap, affinity, permittivity, mobility | 2 | SIL |
| Device run: contacts and voltages, which physics, what to save, how to solve, a ramp to a goal | 2 | CER, DS |
| Seen: contours, a cut through them as a curve, probes, two files over each other | 2 | SIL |
| **Model fitted**: measured data in; setups by device with sweeps, limits of current; steps of extraction in order; measured as dots and model as a line, the error on the plot; a slider a parameter; an area chosen to fit | 1 | ICC, SIU |
| Optics, heat, quantum effects, chemistry as modules | 3 | SIL |
| New technology made by a wizard: general, active, poly, gate, contact, well, metals, vias, antenna, GDS numbers | 1 | EL |
| Layer stack with thickness, height, material, side's angle; out as a solid | 1 | GDF |
| **Electromagnetics from a layout**, as a list with ticks: stack, region, ground, devices taken out for ports, ports (Z0, direction), run, back as a part | 2 | EM |
| Its run: frequencies, mesh by wavelength and by layer, boundaries, passes; preview alone | 2 | GP, HF |
| **Photonics**: path to waveguide and back; bends (round, Euler, S, taper); length, and difference of two; parts that snap; routed so that they stay joined | 2 | SP, NAZ, GDF |
| Optical ports as a kind, one to one; light and current simulated together; a waveguide's length sent back | 3 | OC |
| Checks for light: bend too tight, pins apart or of two widths, shapes outside a part, no model, labels for the test, fibre couplers' pitch and turn | 2 | SP |

## 12. The rest of a designer's day

| Add | P | From |
|---|---|---|
| Kits: here and to be had, versions, the one in use | 1 | CIE |
| Libraries from a map that may include others | 2 | IIC |
| Saved by itself, some copies kept; opened to read only | 1 | IIC, REV |
| A health panel: what is wrong with a cell, and mend all | 1 | GDF |
| A "doctor": which programs are found, and where | 1 | HDL |
| Commands completed as typed; several simulators, those not found not offered | 1 | NG, QS |
| Colours and stipples edited; light, dark, high contrast | 2 | REV |
| Teaching: one transistor, small digital, prove, harden, send; a chip's frame ready made; board, firmware and bring-up planned with the chip | 1 | EDU, TT |

## How a window is laid out

From open programs, and pictures on makers' public pages. To learn from, not to copy.

- **The drawing in the middle, panels at its sides**, each moved, closed or stacked. One table for seen and selectable. **(OR, KIC, KL, CWP)**
- **A list, the drawing, and the detail of one row**, all at once: click the row and the drawing goes there. **(OR, KL, SIE)**
- **Checks' run window**: steps down the left, those not ready marked. **(TAM)**
- **Requirements**: a tree with goals on the left, tests' results on the right, what is tied lit together, one bar of progress. **(CWP)**
- **A flow**: steps to fold, a tick when done. **(CWP, QF, EM)**
- **Setup of a proof or a run**: only the fields the choice needs; the rest on a second page. **(SBY, KIC)**
- **The command beside the click**: shown, to copy into a script. **(OR)**

## The tools, one by one

The names are from the makers' product pages; which matches which is general knowledge.

| Work | Cadence | Synopsys | Here: engine | Here: window |
|---|---|---|---|---|
| Schematic | Virtuoso Schematic | Custom Compiler | yes | basic |
| Simulation set-up | ADE Explorer, Assembler, Verifier | PrimeWave | yes | tables of text |
| Circuit simulation | Spectre | PrimeSim, HSPICE | TreeSPICE | options as text |
| Waveforms | ViVA | Custom WaveView | yes | one plot |
| Custom layout | Virtuoso Layout | Custom Compiler | yes | basic |
| DRC, LVS | Pegasus | IC Validator | KLayout | yes |
| Extraction | Quantus | StarRC | ours, OpenRCX | yes |
| Electromagnetics | EMX, Clarity | — | — | — |
| Logic simulation | Xcelium | VCS, Verdi | Icarus, Verilator | basic |
| Verification planning | vManager | Verdi | coverage | basic |
| Formal | Jasper | VC Formal | Yosys, ABC | basic |
| Lint, clock crossings | Jasper | SpyGlass | lint | list |
| Equivalence | Conformal | Formality | yes | button |
| High-level synthesis | Stratus | — | — | — |
| Synthesis | Genus, Joules | Design Compiler, Fusion Compiler | Yosys | settings |
| Place and route | Innovus | IC Compiler II, Fusion Compiler | OpenROAD | runs, floorplan |
| Search of settings | Cerebrus | DSO.ai | yes | yes |
| Timing | Tempus | PrimeTime, PrimeClosure | OpenSTA | paths |
| Power, voltage drop | Voltus | PrimePower | yes | map |
| Test | Modus | TestMAX | yes | patterns |
| Libraries | Liberate | PrimeLib, SiliconSmart | yes | form |
| Several dies, package | Integrity 3D-IC, Allegro X | 3DIC Compiler | — | — |
| Heat | Celsius | — | — | — |
| System tests | Perspec | VC Portable Stimulus | firmware tests | basic |
| Photonics | Virtuoso | OptoCompiler | — | — |
| Device and process physics | — | Sentaurus | — | — |
| Emulation, prototypes | Palladium, Protium | ZeBu, HAPS | out of scope: hardware | — |

## Order (proposed)

menus.md's order stands; these go in like this, each a slice of its own with one pull request:

1. **Device form** (1) and the table of all devices. Kits already have a list of fields and a form made from it (`kits/fields.json`, `app/kit_view`): do the same for devices.
2. **Analysis forms** (4), made from the table in `sim/ade.cpp`, with the hints for a run that fails.
3. **What is simulated seen where it is drawn** (5): operating points, click a net, a plot on the schematic.
4. **Sources' form, then the datasheet as the bench** (2, 3).
5. **Table of seen and selectable; browser of errors beside the drawing**; constraint panel (6, 7).
6. **Checks' run window and results**, then repair (7).
7. **RTL**: one time for all, cause of a value, waves compared (8).
8. **Digital window** (9, 10): seen and selectable, tree, inspector, heat maps, timing table and histogram, clock tree; then floorplan and power.
9. **Ship it**, with the shuttles' lists (10).
10. **A material of one's own** (11): the technology wizard, then model fitting.

## Sources

Read 2026-12-26, in the parts that bear on this. The names used from OpenROAD, OpenSTA, ngspice, ALIGN, CACE, SiEPIC, Hammer, OpenTitan, riscv-formal and three shuttles' checks were looked up in their files; the other pages were
read through a reader's digest: check a name there before relying on it.

| Code | What |
|---|---|
| **Open programs** | |
| AL | [ALIGN, `align/schema/constraint.py`](https://github.com/ALIGN-analoglayout/ALIGN-public); with it [MAGICAL](https://github.com/magical-eda/MAGICAL) |
| CA | [CACE](https://github.com/efabless/cace): its data sheet's format, its window's source |
| CF | [ChipFoundry's precheck](https://github.com/chipfoundry/cf-precheck) |
| CIE | [Ciel](https://github.com/fossi-foundation/ciel) |
| CO, VU, OSV | [cocotb](https://docs.cocotb.org/en/stable/), [VUnit](https://vunit.github.io/), [OSVVM](https://osvvm.org/) |
| DJ | [DigitalJS Online](https://github.com/tilk/digitaljs_online) |
| DS | [DEVSIM](https://devsim.net/) |
| EL | [Electric's manual](https://www.staticfreesoft.com/jmanual/) |
| EM, GP | [klayout_em_export](https://github.com/VolkerMuehlhaus/klayout_em_export), [gds2palace](https://github.com/VolkerMuehlhaus/gds2palace_ihp_sg13g2) |
| FA | [Fault](https://github.com/AUCOHL/Fault) |
| GDF | [GDSFactory](https://gdsfactory.github.io/gdsfactory/), and GDSFactory+'s list of changes |
| HAM | [Hammer](https://github.com/ucb-bar/hammer): how a flow drives such tools |
| HDL | [the Verilog-HDL extension of VS Code](https://github.com/mshr-h/vscode-verilog-hdl-support) |
| IHP | [IHP's Open-Silicon-MPW](https://github.com/IHP-GmbH/Open-Silicon-MPW) |
| IIC | [IIC-JKU's KLayout add-ons](https://github.com/iic-jku) |
| KAC, PRD, RGG | [Kactus2](https://github.com/kactus2/kactus2dev), [PeakRDL](https://github.com/SystemRDL/PeakRDL), [RgGen](https://github.com/rggen/rggen) |
| KIC | [KiCad 9](https://docs.kicad.org/9.0/en/) |
| KL | [KLayout's manual](https://www.klayout.de/doc-qt5/manual/index.html) |
| LEP | [Lepton EDA](https://github.com/lepton-eda/lepton-eda) |
| LL, ORF | [LibreLane](https://librelane.readthedocs.io/en/latest/), [OpenROAD-flow-scripts](https://openroad-flow-scripts.readthedocs.io/en/latest/) |
| MG, NET | [Magic](http://opencircuitdesign.com/magic/userguide.html), [Netgen](http://opencircuitdesign.com/netgen/reference.html) |
| NAZ, SP | [Nazca](https://nazca-design.org/), [SiEPIC-Tools](https://github.com/SiEPIC/SiEPIC-Tools) |
| NG, XY | ngspice 47's source; [Xyce's reference guide](https://xyce.sandia.gov/), its contents |
| OR, STA | OpenROAD's and OpenSTA's source and documents, on this Mac |
| OT | [OpenTitan's verification scripts](https://github.com/lowRISC/opentitan) |
| PYG | [pygmid](https://github.com/dreoilin/pygmid) |
| QF | [qflow](https://github.com/RTimothyEdwards/qflow) |
| QS | [Qucs-S, source](https://github.com/ra3xdh/qucs_s) and [help](https://github.com/ra3xdh/qucs_s-help) |
| R2G | [r2g-skills](https://github.com/ShenShan123/r2g-skills) |
| RAM | [OpenRAM](https://github.com/VLSIDA/OpenRAM) |
| REV | [Revolution EDA](https://github.com/eskiyerli/revolution-eda) |
| RVF, SBY, EQY, YO | [riscv-formal](https://github.com/YosysHQ/riscv-formal), [sby](https://symbiyosys.readthedocs.io/en/latest/), [eqy](https://github.com/YosysHQ/eqy), Yosys's own help |
| SC | [SiliconCompiler](https://docs.siliconcompiler.com/) |
| SVP, VP, WD | sv-pathfinder, [Vaporview](https://github.com/Lramseyer/vaporview), [WaveDrom](https://github.com/wavedrom/wavedrom) |
| TT, WS | [Tiny Tapeout](https://github.com/TinyTapeout/tt-support-tools), [wafer.space's precheck](https://github.com/wafer-space/gf180mcu-precheck) |
| VER, NVC | [Verilator](https://verilator.org/guide/latest/), [nvc](https://www.nickg.me.uk/nvc/manual.html) |
| WM | [wave-mcp](https://github.com/Tencent/wave-mcp) |
| XLS, DYN | [XLS](https://google.github.io/xls/), [Dynamatic](https://github.com/EPFL-LAP/dynamatic) |
| XS | [Xschem's manual](https://xschem.sourceforge.io/stefan/xschem_man/xschem_man.html) |
| **Written by universities** | |
| BRE | Bremen's labs: [clock and floorplan](http://www.ids.uni-bremen.de/lectures/lab_ic/2_tut_intermediate_cts_floorplan/), [voltage drop](http://www.ids.item.uni-bremen.de/lectures/lab_ic/2_tut_intermediate_ir/) |
| BUF, COL | [Buffalo](https://homepages.buffalo.edu/~aryanpan/vlsiintro/VirtuosoTutorial.html), [Columbia](https://www.bioee.ee.columbia.edu/courses/cad/html/spectresimulation.html) |
| CER | [a school at CERN and Oxford, on device simulation](https://indico.global/event/1778/) |
| EDU | Edu4Chip and Zero to ASIC, on what beginners need |
| ETH | [ETH's winter school, exercise 6](https://ethz.ch/content/dam/ethz/special-interest/itet/efcl-dam/documents/winter-school-2026/track-1/ex06.pdf) |
| KGP, NYC | [IIT Kharagpur](http://facweb.iitkgp.ac.in/~isg/TESTING/SLIDES/Tutorial4.pdf), [NYCU](https://tiger.iee.nycu.edu.tw/course/Testing2024Fall/notes/pdf/lab1_2024F.pdf), on test |
| MON | [Montana State's guide to Tanner](https://www.montana.edu/aolson/eele414/information/Guide_to_TannerEDA_for_VLSI.pdf) |
| NJI | [NJIT, on extraction](https://web.njit.edu/~dmisra/courses/ee658/VLSI_I_Tut/IC/calibre_PEX.pdf) |
| NUS, TAM | [Singapore](https://cde.nus.edu.sg/ece/wp-content/uploads/sites/3/2024/09/DRC_Calibre.pdf) and [Texas A&M](https://people.engr.tamu.edu/spalermo/ecen474/Lab2.pdf), on checks |
| SJS | [San José State, on process simulation](https://ee.kpi.ua/~yv/edu/ep/book/sentaurus_1_eng.pdf) |
| STF | [Stanford EE212](https://web.stanford.edu/class/ee212/SWB/swb_b.html) |
| UCR, VEM | [Riverside's lab 2](https://github.com/sheldonucr/ucr-eecs168-lab/blob/master/lab2/README.md), [Vemuri's tutorial](https://sites.google.com/view/vemuri-vlsi-tut/custom-compiler-tutorial/module-1-creating-a-schematic) |
| UCSB | [Santa Barbara, L-Edit slides](https://sites.engineering.ucsb.edu/~sumita/courses/Courses/ME141B/LEditGettingStarted.pdf) |
| **Published by makers for anyone** | |
| CWP | Cadence's site: [Virtuoso Layout Suite](https://www.cadence.com/en_US/home/resources/datasheets/virtuoso-layout-suite-ds.html), [ADE Verifier](https://www.cadence.com/en_US/home/resources/datasheets/virtuoso-ade-verifier-ds.html), [Spectre](https://www.cadence.com/en_US/home/resources/datasheets/spectre-simulation-platform-ds.html), [Spectre AMS](https://www.cadence.com/en_US/home/resources/datasheets/spectre-ams-designer-ds.html), [Quantus](https://www.cadence.com/en_US/home/resources/datasheets/quantus-extraction-solution-ds.html), [Liberate Trio](https://www.cadence.com/en_US/home/resources/datasheets/liberate-trio-characterization-suite-ds.html), [Modus](https://www.cadence.com/en_US/home/resources/datasheets/cadence-modus-dft-software-solution-ds.html), [Integrity 3D-IC](https://www.cadence.com/en_US/home/resources/datasheets/integrity-3d-ic-platform-ds.html) |
| CEL | [Celsius, data sheet](https://www.ema-eda.com/wp-content/uploads/2024/04/celsius-thermal-solver.pdf) |
| CWV | [Custom WaveView, data sheet](https://www.synopsys.com/content/dam/synopsys/verification/datasheets/Custom-WaveView-ds.pdf) |
| HF | [Ansys's introduction to HFSS, public help](https://ansyshelp.ansys.com/public/Views/Secured/Electronics/v242/en/PDFs/An%20Introduction%20to%20HFSS.pdf) |
| ICC | [IC-CAP, introduction](https://edadownload.software.keysight.com/eedl/iccap/2011_01/pdf/intro.pdf), Keysight's own server |
| IND | [Indago, a talk at DVCon](https://dvcon-proceedings.org/wp-content/uploads/Indago%E2%84%A2-Debug-Platform-Overview.pdf) |
| JAS, VCF, VLP | [Jasper's apps](http://www5.cadence.com/rs/070-BII-206/images/Jasper_Gold_Apps_WP-FINAL.pdf), [VC Formal](https://www.synopsys.com/content/dam/synopsys/verification/datasheets/vc-formal-datasheet.pdf), [VC LP](https://www.synopsys.com/content/dam/synopsys/gated-assets/verification/vc_lp_ds.pdf) |
| LED, TAN | [L-Edit, data sheet](https://eda-solutions.com/app/uploads/2021/02/siemens-sw-l-edit-ic-and-l-edit-advanced-81552-d6.pdf), [note on joining layers](https://www.eda-solutions.com/tn018/) |
| OC | [OptoCompiler, features](https://www.synopsys.com/content/dam/synopsys/photonic-solutions/pdf/optocompiler-product-features.pdf) |
| PC | [PrimeClosure, data sheet](https://www.synopsys.com/content/dam/synopsys/implementation-signoff/datasheets/primeclosure-ds.pdf) |
| PER, RVE, SIE | [Calibre PERC](https://www.saros.co.uk/wp-content/uploads/2024/02/Calibre-PERC.pdf), [Calibre RVE](https://trias-micro.com/wp-content/uploads/2023/04/Siemens-SW-Calibre-RVE-FS-82866-D2.pdf), [a Mentor paper on Calibre's results](https://www.eda-solutions.com/app/uploads/2020/12/mentorpaper_96359.pdf) |
| SIL, SIU | [Silvaco's interactive tools](https://silvaco.com/wp-content/uploads/product/pdf/Interactive_Tools_brief.pdf), [Victory Device](https://silvaco.com/wp-content/uploads/product/pdf/Victory_Device_Modules_brief.pdf), [Utmost IV](https://silvaco.com/model-extraction/device-characterization-and-spice-modeling/) |

**Little found in the open** on: PrimeTime's and Verdi's windows, Layout XL, ADE Assembler, vManager, packaging, Cerebrus. Where we need those, design our own from what the open tools do and what designers ask for.
