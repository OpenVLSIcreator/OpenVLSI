# OpenVLSI in a browser

`/studio` is the desktop app's engine in a web page: the design database, the schematic and layout code, the process kits and TreeSPICE, compiled from the same C++ into one WebAssembly module. The page is a new interface on the same commands. Nothing is sent to a server, and a project stays in the browser it was made in.

## How it fits together

| Part | What it is |
|---|---|
| `web/core/` | The module, `openvlsi_core.wasm`: `bridge.cpp` takes a command's name and JSON, as `openvlsi-mcp` does, and gives what the editors draw, from `app/scene` and `layout/flatten` |
| `flow/subprocess_web.cpp` | A page starts no programs. TreeSPICE runs inside the module, KLayout and Icarus Verilog as modules beside it; anything else is refused with what to do instead |
| `web/klayout/` | `klayout.wasm`: KLayout without its window, and the Ruby its rule decks are written in |
| `web/icarus/` | Icarus Verilog's four programs, and what starts one from another |
| `web/studio/core-worker.js` | Owns the module, in a worker. The project is the folder `/work` in its memory; every change is written through to the browser's private storage (OPFS) |
| `web/studio/` | The interface, plain modules with no build step: `main` (window, navigator, command palette), `schematic`, `layout` (WebGL 2), `simulate`, `waves`, `rtl` |

Any command can be run from **Find a command** (⌘K): its form is made from its own schema, so a command added to the desktop app is in the browser too.

## Building and testing

Needs Qt for WebAssembly, multi-threaded, with the Emscripten it was built with (6.9.3 and 3.1.70), and Emscripten's SQLite port.

```bash
sh web/core/build.sh            # builds the module, checks it in node, puts it in web/engine
node web/serve.mjs              # the site as Vercel serves it, http://localhost:4173/studio
node web/studio/check.mjs       # the whole page in a real Chrome, by keys and clicks
node web/studio/check-lessons.mjs   # the lessons, each step of them
node web/studio/check-digital.mjs   # a testbench, its waveforms, an FPGA's bitstream; the three can run at once
```

The page needs the headers in `web/vercel.json` (`Cross-Origin-Opener-Policy`, `Cross-Origin-Embedder-Policy`): browsers give threads to isolated pages only.

## One net in every view

**Side by side** puts two views next to each other. A click on a wire, a name or a pin in a schematic lights that net in the cell's layout, a click on metal lights it in the schematic, and a curve's name in a plot does both; a part lights the cells drawn for it. **V** on a wire plots its voltage in the cell's last simulation. The layout side asks the engine (`layout_net` with a net's name), so it knows every piece of a net, joined yet or not.

## Lessons

The first page offers the app's lessons ([how they are written](lessons.md)) that need only what the page has: the inverter, its layout, the amplifier, and three more. The engine reads the same files, looks at the drawing and ticks each step, whichever way it was done; **Do it for me** runs the step's commands. Where the page does a thing by another name than the desktop's menus, `HERE` in `web/studio/lessons.js` has the words, and the check fails when one is missing. How far a lesson has gone is kept with the project.

## Testbenches

**Run the testbench** beside a design's source runs it in Icarus Verilog 12, says whether it passed, and shows each signal it recorded; a click reads them all at that time. **Check** names mistakes, and a click on one goes to its line. Icarus is four small programs that start one another (GPL version 2 or later, 1 MB to fetch, with the first test); `web/icarus/icarus.js` does for them what a shell does on a desktop.

```bash
ICARUS_DIR=... sh web/icarus/build.sh                    # a minute, once
node web/icarus/check.mjs $ICARUS_DIR/ivtest/ivltests    # its own tests, some 3,050, here and in the desktop's Icarus
```

Every one of those says the same in both, word for word, but for the size of a computer word (32 bits here), which one of them prints. The routed netlist with its layout's delays, Verilator and coverage stay with the desktop app.

## From Verilog to a chip

**Build a chip** beside a design's source takes it from Verilog to a layout in IHP SG13G2 or SkyWater 130: Yosys and OpenROAD by OpenROAD-flow-scripts' own scripts, then the foundry's design rules and the comparison of layout and netlist in KLayout. Each stage shows its cells, area, slack and power; **Open the layout** shows the result. A counter takes half a minute. The tools are about 25 MB to fetch, once.

```bash
OPENROAD_DIR=... YOSYS_DIR=... (and the libraries web/openroad/build.sh names) sh web/openroad/build.sh   # half an hour, once
ORFS=/path/to/OpenROAD-flow-scripts sh web/openroad/packs.sh
node web/openroad/check.mjs <a desktop run>/implementation/<design>/run.N <OpenROAD-flow-scripts>/flow
```

| Part | What it is |
|---|---|
| `web/openroad/flow.js` | What OpenROAD-flow-scripts' make files do: the settings from their `config.mk`, the steps in order. Also what their scripts ask of the system |
| `web/openroad/` | The build of Yosys (with ABC and Tcl) and OpenROAD from their own sources, and stand-ins for what a page has no library of |

The third command compares a run with the desktop's: the netlist and the databases up to the floorplan are the same byte for byte. From placement on the two differ a little (the browser's OpenROAD is built with a newer Eigen), and both route clean. OpenROAD runs on one thread here, so large designs take much longer than on a desktop. Memories and pads of a process, clustering of flip-flops, and macro placement are the desktop app's.

## Verilog on an FPGA

**Build for an FPGA** beside a design's source asks for a board and its pins, already filled in where a port's name says what it is, and gives the clock it reaches, what it uses, where every cell lies with the slowest path through them, and the bitstream to load. Boards: iCEBreaker, iCEstick, the iCE40-HX8K breakout, TinyFPGA BX and ULX3S; another is a line in `web/studio/fpga.js`. The tools are Yosys, nextpnr and the chips' packers as [YoWASP](https://yowasp.org) builds them, fetched from a CDN the first time, at named versions.

## Stopping

What has run for a second says so at the top, with **Stop**. The engine's thread is busy then and hears no messages, so Stop writes to a byte of its memory that TreeSPICE looks at before each linear solve: a simulation ends in about 0.1 s. What has not ended after three seconds (KLayout has no such byte) goes with the whole engine, which starts again on the project as it was before that command. Its undo history is then gone.

## The processes' transistors

SkyWater 130 and IHP SG13G2 simulate with their foundries' own models. A desktop computer loads each compiled model as a shared library; a page has none, so they are part of the module:

| Step | What it does |
|---|---|
| `web/core/models/openvaf-wasm32.patch` | Teaches OpenVAF-reloaded to compile Verilog-A for WebAssembly |
| `web/core/models/build.sh` | Compiles the models, packs the model files and rule decks the kits read into `web/engine/packs`, and gathers the authors' notices |
| `web/core/models/embed.py` | Gives each model's functions names of their own, and TreeSPICE a loader that finds them |

Run it once, before `web/core/build.sh`; without it the page has ideal parts only. A process's files are fetched when a project first uses it (2.7 MB for SkyWater, 170 kB for IHP).

```bash
OPENVAF_DIR=... SKY130_MODELS=... IHP_PDK=... ORFS=... sh web/core/models/build.sh
KIT_MODELS=... KIT_OSDI=... node web/core/models/check.mjs build-web/web/core build/openvlsi-mcp
```

The second puts 13 devices of the two processes on a voltage sweep, in the module and in the desktop's engine, and compares the currents: they agree to 15 digits. `KIT_MODELS` is a folder with each kit's model files under the kit's name, `KIT_OSDI` one with the desktop's compiled models.

BSIM3 and EKV are left out: their Verilog-A sources do not say that they may be passed on.

## Design rules, LVS and parasitics

**DRC** and **LVS** in a layout's toolbar run the foundry's own decks, unchanged, in KLayout itself. It is a program of its own (GPL version 3) that the worker fetches with the first check (4.6 MB) and lends to the engine, which starts it as the desktop app does. A run is a fresh instance that reads and writes the project's files, and is gone after it. What was found is listed by rule, and a click shows each place. When LVS matches, **Simulate it as laid out** reads the wires' resistance and capacitance back, runs the cell's own test bench on them beside the schematic (`verify_extract`, `ade_layout_compare`), and shows both curves and what each result became.

```bash
KLAYOUT_DIR=... RUBY_SOURCE=... sh web/klayout/build.sh             # ten minutes, once
node web/klayout/check.mjs <desktop's klayout> <OpenROAD-flow-scripts>/flow/platforms
```

The second runs both foundries' DRC decks over layouts of random shapes, here and in the desktop's KLayout: 11,214 markers of 253 rules, the same ones.

| Limit | Why |
|---|---|
| One thread | A deck that asks for more is run on one. The two decks take 0.7 s and 1.4 s here, 0.5 s and 0.9 s on a desktop |
| Ruby decks only | There is no Python in the module. OpenVLSI's own scripts are Ruby for that reason |
| 4 GB of memory | Ruby's collector is off, as it cannot see values WebAssembly holds outside its memory. Enough for cells and blocks; check a whole chip on the desktop |

## Projects

**Project > Export** saves everything as a `.zip`; **Open a project file** reads one. The libraries in it are the desktop's own `.oalib` files, so a project goes either way: unpack it and open `openvlsi.libs` in the desktop app, or zip a desktop workspace and open it here. A kit's library keeps the folder its models are in: opened here it takes the page's, and on the desktop `kit_install` with `models` gives it yours.

A project open in a second tab is worked on in that tab's memory alone, and the page says so: two tabs writing one project would lose work.

## What is not here yet

- **Place and route** (OpenROAD). Verilog is synthesized by Yosys in the page.
- Simulations run one at a time.
