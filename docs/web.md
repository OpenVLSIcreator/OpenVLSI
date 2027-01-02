# OpenVLSI in a browser

`/studio` is the desktop app's engine in a web page: the design database, the schematic and layout code, the process kits and TreeSPICE, compiled from the same C++ into one WebAssembly module. The page is a new interface on the same commands. Nothing is sent to a server, and a project stays in the browser it was made in.

## How it fits together

| Part | What it is |
|---|---|
| `web/core/` | The module, `openvlsi_core.wasm`: `bridge.cpp` takes a command's name and JSON, as `openvlsi-mcp` does, and gives what the editors draw, from `app/scene` and `layout/flatten` |
| `flow/subprocess_web.cpp` | A page starts no programs. TreeSPICE runs inside the module, KLayout and Icarus Verilog as modules beside it; anything else is refused with what to do instead |
| `web/klayout/` | `klayout.wasm`: KLayout without its window, and the Ruby its rule decks are written in |
| `web/icarus/` | Icarus Verilog's four programs, and what starts one from another |
| `web/studio/gpu-worker.js`, `gpu.wgsl` | Large transistor circuits on the browser's GPU |
| `web/studio/engine.js`, `web/stamp.mjs`, `web/release.mjs` | Content-hashed engine assets (`web/e/` + `web/studio/engine.json`): big files load from [jsDelivr](https://cdn.jsdelivr.net/gh/OpenVLSIcreator/openvlsi-engine@e1/) with SHA-256 Subresource Integrity, an 8 s stall watchdog, and a 24-hour blocked-CDN cache, falling back to Vercel `/e/` if blocked, stalled, or altered; scripts stay on Vercel. Without a fresh `web/e/`, `web/serve.mjs` falls back to plain `/engine/*` paths for local development |
| `web/studio/core-worker.js` | Owns the module, in a worker. The project is the folder `/work` in its memory; every change is written through to the browser's private storage (OPFS) |
| `web/studio/` | The interface, bundled into `app.bundle.js` via `web/bundle-studio.mjs` (cutting Studio load requests from ~30 to 9; `web/serve.mjs` rebuilds it automatically whenever a source file changes locally) while keeping lazy modules directly runnable: `main` (window, navigator, command palette), `schematic`, `layout` (WebGL 2; `solid` raises it to 3D, each layer where the process puts it), `simulate`, `waves`, `rtl`, `chip` and `inside` (a built chip), with its `timing` at every corner and its power, `explore` (a design built several ways), `measure` (a standard cell's speed beside the foundry's figures), `jobs` (what runs and has run, with Stop and its log), `kits` (create, inspect, edit, attach models/decks, validate, and export custom process kits), `analysis` (scan chains, power grid pattern, channel congestion with what-if moves, hierarchical timing budgets, and stage/run/corner path comparison), `device` (a transistor to bias, how it is made, and a chip by its numbers), `eye` (a fast link and its eye), `field` (wires cut, and the field about them), `board` (a design's own gates run with switches and lights, by `gates`), `soc` (a chip put together by hand); these five on `bench`; `ship` (what a shuttle asks of a chip, and the folder to hand in) |
| `web/sw.js` | Offline service worker: cache-first for immutable `/e/*` and jsDelivr `openvlsi-engine@*` assets, network-first with offline fallback for the app shell, preserving COOP/COEP headers |

Any command can be run from **Find a command** (⌘K): its form is made from its own schema, so a command added to the desktop app is in the browser too.

## Building and testing

Needs Qt for WebAssembly, multi-threaded, with the Emscripten it was built with (6.9.3 and 3.1.70), and Emscripten's SQLite port.

```bash
sh web/core/build.sh            # builds the module, checks it in node, puts it in web/engine
node web/serve.mjs              # the site as Vercel serves it, http://localhost:4173/studio
node web/studio/check.mjs       # the whole page in a real Chrome, by keys and clicks
node web/studio/check-site.mjs  # the site's first page and its tabs
node web/studio/check-lessons.mjs   # the lessons, each step of them
node web/studio/check-digital.mjs   # a testbench, its waveforms, an FPGA's bitstream; the three can run at once
node web/bundle-studio.mjs          # bundles Studio static UI modules into web/studio/app.bundle.js
node web/stamp.mjs                  # stamps web/engine and web/wasm into content-hashed web/e/ + web/studio/engine.json
node web/studio/check-engine.mjs    # checks CDN loading, stalled/blocked/tampered fallback, 24h cache, Process Kits, mobile, and plain-path mode
node web/verify-cdn.mjs             # verifies every file on jsDelivr matches its SHA-256 SRI checksum and COEP headers
node web/release.mjs --tag e2 --deploy prod  # one-command bundle, stamp, tag/push openvlsi-engine, verify CDN, test, and deploy
```

The page needs the headers in `web/vercel.json` (`Cross-Origin-Opener-Policy`, `Cross-Origin-Embedder-Policy`): browsers give threads to isolated pages only.

**Delivery & privacy:** Production serves big immutable WebAssembly modules and process packs (39.7 MB gzipped across 31 files: core 5.2 MB, KLayout 5.2 MB, Yosys 9.9 MB, OpenROAD 11.0 MB, Icarus 1.0 MB, TreeSPICE 0.9 MB, plus packs) from jsDelivr (`OpenVLSIcreator/openvlsi-engine`, immutable tags `e1`, `e2`, ...) verified by SHA-256 Subresource Integrity, with Vercel `/e/` as an automatic backup if jsDelivr is blocked, slow (>4 s probe), stalls mid-transfer (>8 s without data), or returns altered bytes. Blocked networks are remembered for 24 hours in Cache Storage so repeat visits skip the probe. Setting `"cdn": ""` in `web/studio/engine.json` and redeploying disables jsDelivr cleanly. Because assets fetch from jsDelivr, jsDelivr sees visitors' IP addresses when Studio opens; designs and projects still never leave your browser.

## One net in every view

**Side by side** puts two views next to each other. A click on a wire, a name or a pin in a schematic lights that net in the cell's layout, a click on metal lights it in the schematic, and a curve's name in a plot does both; a part lights the cells drawn for it. **V** on a wire plots its voltage in the cell's last simulation. The layout side asks the engine (`layout_net` with a net's name), so it knows every piece of a net, joined yet or not.

## Lessons

The first page offers the app's lessons ([how they are written](lessons.md)), all fourteen of them. The engine reads the same files, looks at the drawing and ticks each step, whichever way it was done; **Do it for me** runs the step's commands. Where the page does a thing by another name than the desktop's menus, `HERE` in `web/studio/lessons.js` has the words, and the check fails when one is missing. How far a lesson has gone is kept with the project.

## Things to try

The **Project** menu has five, each on `bench.js`: a transistor, a fast link, wires and the field about them, a board, and a chip put together by hand. All but the board ask the engine for what they show. **Try on a board** beside a design's source has Yosys make gates of it, and `gates.js` works them out at every clock edge, in the page: some 100,000 edges a second for a thousand gates. The desktop app has the same in C++ (`sim/gates`), and its command `rtl_run`. The examples' gates are made beforehand (`tools/board_netlists.py`).

## Testbenches

**Run the testbench** beside a design's source runs it in Icarus Verilog 12, says whether it passed, and shows each signal it recorded; a click reads them all at that time. **Check** names mistakes, and a click on one goes to its line. Icarus is four small programs that start one another (GPL version 2 or later, 1 MB to fetch, with the first test); `web/icarus/icarus.js` does for them what a shell does on a desktop.

```bash
ICARUS_DIR=... sh web/icarus/build.sh                    # a minute, once
node web/icarus/check.mjs $ICARUS_DIR/ivtest/ivltests    # its own tests, some 3,050, here and in the desktop's Icarus
```

Every one of those says the same in both, word for word, but for the size of a computer word (32 bits here), which one of them prints. Verilator and coverage stay with the desktop app.

## From Verilog to a chip

**Build a chip** beside a design's source takes it from Verilog to a layout in IHP SG13G2 or SkyWater 130: Yosys and OpenROAD by OpenROAD-flow-scripts' own scripts, then the foundry's design rules and the comparison of layout and netlist in KLayout. Each stage shows its cells, area, slack and power; **Open the layout** shows the result. A counter takes half a minute.

**Memories.** A design that names one of IHP's (`RM_IHPSG13_1P_64x64_c2_bm_bist` and nine more, as its Verilog module) gets it from the repository of the open project that publishes it, on GitHub, the first time: about 1.3 MB, at the version and with the checksums in `web/studio/assets.json` (`node web/openroad/assets.mjs <OpenROAD-flow-scripts>` writes it), and kept by the browser. None of it is in this site. They are placed in rows from the core's corner (`web/openroad/macros.tcl`), or where `flow_run`'s `macros` says. A counter around a 64x64 memory takes 2 min 16 s to a clean layout.

**Look inside** draws the chip from above: a map of its cells, pins, power or wires tile by tile, the clock's tree, and the slowest paths from cell to cell; a click says all there is about the cell or net under it.

**Test the chip** then tries what was built with the design's own testbench: **Test its gates** runs the routed netlist in Icarus with its wires' delays (IHP, whose cells come with Verilog models), and **Run its transistors** every transistor of the layout with its wires' resistance and capacitance, in TreeSPICE's fast transient, each output compared with the testbench's at each clock. The counter's 1,418 transistors take 3 s for twenty clocks. The flow tools are about 21 MB gzipped to fetch, once (Yosys 9.9 MB, OpenROAD 11.0 MB, plus process pack).

```bash
OPENROAD_DIR=... YOSYS_DIR=... (and the libraries web/openroad/build.sh names) sh web/openroad/build.sh   # half an hour, once
ORFS=/path/to/OpenROAD-flow-scripts sh web/openroad/packs.sh
node web/openroad/check.mjs <a desktop run>/implementation/<design>/run.N <OpenROAD-flow-scripts>/flow
```

| Part | What it is |
|---|---|
| `web/openroad/flow.js` | What OpenROAD-flow-scripts' make files do: the settings from their `config.mk`, the steps in order. Also what their scripts ask of the system |
| `web/openroad/` | The build of Yosys (with ABC and Tcl) and OpenROAD from their own sources, and stand-ins for what a page has no library of |

The third command compares a run with the desktop's: the netlist and the databases up to the floorplan are the same byte for byte. From placement on the two differ a little (the browser's OpenROAD is built with a newer Eigen), and both route clean. Detailed routing, the longest step, runs on up to eight threads, with the same result as on one: `omp.cpp` answers the calls clang makes of OpenROAD's OpenMP loops. Its helpers (`thread.js`) start before the flow, because a worker started by a busy one waits until that is done. All other steps run on one thread.

Memories of a process are fetched when a design names one (`web/studio/assets.json`). The browser's OpenROAD has no macro placer (that needs OR-Tools), so `macros.tcl` puts them in rows from the lower left corner, with their pins towards the middle; give `flow_run` its `macros` for a better floorplan. **Put pads around it…** on a finished chip makes a die of it (`flow_make_chip`): IHP's pads, 72 MB, come from the same place the first time. The clustering of flip-flops is the desktop app's.

The start page's first example is a whole chip: a RISC-V computer with its program and a 64 x 64 memory of IHP's. In a tab it takes two minutes from Verilog to a layout and seven and a half with the foundry's checks (M4 Pro, 125,000 transistors); `Test its gates` then runs the routed netlist, which says "Hello, world!".

## Verilog on an FPGA

**Build for an FPGA** beside a design's source asks for a board and its pins, already filled in where a port's name says what it is, and gives the clock it reaches, what it uses, where every cell lies with the slowest path through them, and the bitstream to load. Boards: iCEBreaker, iCEstick, the iCE40-HX8K breakout, TinyFPGA BX and ULX3S; another is a line in `web/studio/fpga.js`. The tools are Yosys, nextpnr and the chips' packers as [YoWASP](https://yowasp.org) builds them, fetched from a CDN the first time, at named versions.

## Stopping

What has run for a second says so at the top, with **Stop**. The engine's thread is busy then and hears no messages, so Stop writes to a byte of its memory that TreeSPICE looks at before each linear solve, or each step of a fast transient: a simulation ends in about 0.1 s. Yosys, OpenROAD and Icarus end at the next thing they ask of the system, and a stopped chip build has a **Go on** button: it builds from the first stage not done. What has not ended after three seconds (KLayout looks at no such byte; a chip build gets twenty) goes with the whole engine, which starts again on the project as it was before that command. Its undo history is then gone.

## Threads and the GPU

TreeSPICE solves on up to eight threads, started with the module. Simulations and a cell's measurements run in the engine's background, so the window goes on meanwhile (`background` in `core.js`); corners, Monte Carlo samples and measurements run several side by side; `web/core/threads.cpp` keeps their threads for the next ones. **Fast** on a simulation's test (`.options fast`, `acutesim_engine/docs/fast.md`) runs the transients of transistor circuits without a global matrix, and from 20,000 transistors on, on the GPU, where the browser has WebGPU: `gpu-worker.js` keeps the circuit there and runs `gpu.wgsl`, the engine's kernel in WGSL. WebGPU answers only between a worker's turns, and the engine's thread has none during a run, so that worker is its own, and the two meet in a mailbox in the module's shared memory (`fast_webgpu.cpp`).

`node web/studio/check-gpu.mjs` compares the two with the general solver in a real Chrome. On an M4 Pro, whole commands, inverter chains all switching for 1 ns of 3:

| Transistors | Threads | GPU |
|---|---|---|
| 60,000 | 1.6 s | 0.7 s |
| 200,000 | 5.0 s | 1.6 s |
| 600,000 | 14.6 s | 4.3 s |

The edges are the same to 0.03 ps. A browser with no WebGPU uses the threads.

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

**DRC** and **LVS** in a layout's toolbar run the foundry's own decks, unchanged, in KLayout itself. It is a program of its own (GPL version 3) that the worker fetches with the first check (5.2 MB gzipped) and lends to the engine, which starts it as the desktop app does. A run is a fresh instance that reads and writes the project's files, and is gone after it. What was found is listed by rule, and a click shows each place. When LVS matches, **Simulate it as laid out** reads the wires' resistance and capacitance back, runs the cell's own test bench on them beside the schematic (`verify_extract`, `ade_layout_compare`), and shows both curves and what each result became.

```bash
KLAYOUT_DIR=... RUBY_SOURCE=... sh web/klayout/build.sh             # ten minutes, once
node web/klayout/check.mjs <desktop's klayout> <OpenROAD-flow-scripts>/flow/platforms
```

The second runs both foundries' DRC decks over layouts of random shapes, here and in the desktop's KLayout: 11,214 markers of 253 rules, the same ones.

| Limit | Why |
|---|---|
| One thread | A deck that asks for more is run on one (measured: IHP DRC took 268 s on 8 threads vs 245 s on 1). Splitting the DRC deck across processes was tested and dropped because shared-layer state caused a missed `CntB.a` violation (1 in 165,774 random shapes) |
| Ruby decks only | There is no Python in the module. OpenVLSI's own scripts are Ruby for that reason (`kits/ihp-sg13g2/fill.rb` matches `filler.py` shape for shape) |
| Fill by cell | IHP's fill of a chip goes through each cell once (`deep`), taking ~0.4 GB instead of 7.4 GB flat for the RISC-V chip. It leaves out about one piece in 300 that the desktop's has |
| 4 GB of memory | Ruby's collector is off, as it cannot see values WebAssembly holds outside its memory. Enough for cells and blocks; check a whole chip on the desktop |

**Persistence & threading notes:** OPFS `createSyncAccessHandle` handles stay open in `core-worker.js` to avoid a Chrome hang when reopening a freshly closed file, and `openvlsi.libs` is written last so interrupting a save never locks a project. `web/core/threads.cpp` pools `std::thread` workers for reuse across long commands (such as `lib_characterize`: inverter `26 -> 3.7 s`, NAND `57 -> 7 s`, flip-flop `91 s`), using 1 MB I/O buffers and `mimalloc`. WebGL2 2D renders 2.16M shapes in ~15 ms median; `solid.js` 3D renders 30,766 shapes in ~0.3 ms.

## Projects

**Project > Export** saves everything as a `.zip`; **Open a project file** reads one. The libraries in it are the desktop's own `.oalib` files, so a project goes either way: unpack it and open `openvlsi.libs` in the desktop app, or zip a desktop workspace and open it here. A kit's library keeps the folder its models are in: opened here it takes the page's, and on the desktop `kit_install` with `models` gives it yours.

A project open in a second tab is worked on in that tab's memory alone, and the page says so: two tabs writing one project would lose work.

## What is not here yet

The desktop app has these and the page has not:

- **Tools:** formal proofs, Verilator and code coverage, and Tiny Tapeout's own check of a design before it is handed in.
- **Windows:** timing constraints, power intent, scan and test patterns, clock crossings, equivalence, and other specialist views. Their commands can be run from **Find a command** where the engine has them.
- **Waveforms:** the Smith chart, strips, markers and saved setups. The page has expressions and two cursors.
- **Scripts:** the Tcl and Python consoles, recorded scripts and menus of one's own.

Custom process kits can be created, edited, attached with local model/deck files, validated (`kit_check`), installed, and exported from **Project > Process kits...** (or `/studio?open=kits`).

A page has 4 GB of memory at most, so check a whole chip on the desktop. It is tested in Chrome only.
