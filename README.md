# OpenVLSI

Desktop chip-design suite for analog, digital, and mixed-signal VLSI on open PDKs. One window, one shared design database, and one typed command layer drive [TreeSPICE](https://github.com/OpenVLSIcreator/TreeSPICE) simulation alongside Yosys, OpenROAD (with bundled OpenSTA and OpenRCX), KLayout, Verilator, and Icarus Verilog. Every GUI action maps to a scriptable command exposed over MCP.

**Use it in your browser, with nothing to install:** [openvlsi.vercel.app/studio](https://openvlsi.vercel.app/studio) is the app's own engine in a page: schematics, simulation, layout with the foundries' rule decks, Verilog to a routed and checked chip, and every lesson. Projects stay in your browser ([how it works](docs/web.md)). TreeSPICE alone is at [openvlsi.vercel.app](https://openvlsi.vercel.app).

## Capabilities

### Analog / Full-Custom & Live 3-Way Cross-Probing
Transistor-level schematic capture with matching and current-mirror constraints, schematic ERC, SPICE netlisting, TreeSPICE OP/DC/AC/Transient/Noise/RF and PVT corner sweeps, PCell layout generation, shielded routing, KLayout DRC/LVS/RCX with coupling capacitance extraction, and GDSII streamout.

Side-by-side split views (`Window > Move Tab to Other Split`, `Ctrl+\`) keep schematic, layout, extracted PEX tables, and Pre vs. Post-PEX waveforms open simultaneously. Clicking a net or instance in the schematic, layout, extracted parasitic table, LVS marker list, or waveform trace (`cross_probe` / `Ctrl+Shift+P`) highlights the matching electrical network across all open views at once.

Verified 2-stage Miller op-amp on extended `ihp-sg13g2`: 79.7 dB `Aol`, 31.2 MHz `UGBW`, 66.8 deg phase margin, 0 DRC violations, 10/10 LVS device match, 57.9 fF extracted coupling capacitance.

| Side-by-Side Schematic + Layout 3-Way Cross-Probe (`vout`) | Open-Loop Bode Response | 2D Shielded Layout |
|---|---|---|
| ![Side-by-side schematic and layout live 3-way cross-probing](docs/images/analog_split_crossprobe.png) | ![Op-amp open-loop AC Bode plot](docs/images/analog_bode.png) | ![Op-amp 2D layout with shielded routing](docs/images/analog_layout_2d.png) |

### TreeSPICE Public Benchmark Suite (28 Circuits vs. ngspice-47 KLU)
TreeSPICE ships with a reproducible 28-circuit suite (`acutesim_engine/bench/public_suite/run_suite.py`) comparing end-to-end wall time and numerical accuracy against `ngspice-47 (KLU)` across analog/mixed-signal circuits, compiled OSDI compact models (BSIM4, BSIM-CMG, IHP SG13G2 PSP103), 1k to 65k node extracted RC/PDN meshes, and native RF periodic/nonlinear analyses (`.pss`, `.hb`, `.pac`, `.hbnoise`, `.pnoise`). Full results, pass rate (27/28), and honest gaps (small Level-1 MOSFET transient chains remain slower than ngspice, with a 1.10% frequency delta on the 15-stage Level-1 ring oscillator vs. 0.00% on BSIM4 OSDI) are published in [TreeSPICE Public Benchmarks](https://github.com/OpenVLSIcreator/TreeSPICE/blob/main/bench/public_suite/README.md).

### Whole Chips at Transistor Level
`.options fast` runs transients of large transistor circuits without one matrix for the whole circuit, on an Apple GPU, a browser's GPU or every CPU core: 200,000 switching BSIM4 transistors in 0.6 s, where ngspice 47 (KLU) takes 73 s (M4 Pro, whole runs). A RISC-V computer of 124,702 transistors, from its own layout with its wires, prints "Hello, world!" at its pins in 5.6 minutes. How it works, its accuracy and what it hands on to the general solver are in TreeSPICE's `docs/fast.md`.

### Digital RTL-to-GDSII
Integrated Yosys, OpenROAD, OpenSTA, OpenRCX, KLayout, Icarus Verilog, and Verilator pipeline supporting RTL lint, 4-state simulation, line/branch/condition/toggle coverage, crosstalk-aware STA, power analysis, single-clock and multi-clock/mixed-edge formal property checking (`formal_prove`), and single-clock and multi-clock stuck-at/transition/bridge ATPG (`dft_patterns`).

| RTL-to-GDSII Implementation Flow | 4-State Simulation Waveforms | Coverage Report |
|---|---|---|
| ![Digital RTL-to-GDSII flow view](docs/images/digital_flow.png) | ![Icarus Verilog 4-state simulation waveforms](docs/images/digital_waveforms.png) | ![Verilator RTL coverage report](docs/images/digital_coverage.png) |

### Tiny Tapeout SkyWater 130nm Reference Design
Full `1x1` Tiny Tapeout tile (`161.0 x 111.52 um`, `sky130hd`, zero `met5`) for a 4-tap programmable signed 8-bit folded FIR filter + 1st-order sigma-delta PDM DAC (`tt_um_openvlsi_mac_dsp`), with reproducible side-by-side comparisons against standalone Verilator/Icarus/ORFS CLIs and `TreeSPICE` vs `ngspice-47 (KLU)` benchmarks. See [examples/tt_um_openvlsi_dsp/README.md](examples/tt_um_openvlsi_dsp/README.md).

Verified SkyWater 130nm `1x1` results: 1,203 active cells (`62.71%` util), `+9.742 ns` crosstalk setup slack (`97.47 MHz` `Fmax`), `0` FEOL+BEOL DRC violations, `465/465` LVS device match, `0` ERC violations, `4/4` formal proofs, `114/114` RTL-vs-routed formal equivalence, and `19/19` `tinytapeout-sky130` shuttle checklist items `met` (`SHA256SUMS` 15/15 OK). Additionally verified locally through unmodified `TinyTapeout/tt-support-tools` + LibreLane `3.1.0` (`sky130A`, Docker): `81/81` stages complete, `1,599` stdcells (`67.65%` util), `0` Magic/route DRC, `0` LVS, `0` antenna, `+14.993 ns` TT / `+5.692 ns` SS `100C` setup slack at `40 MHz` (`+0.108 ns` FF hold), and **`19/19` `precheck.py` checks passed** (see `examples/tt_um_openvlsi_dsp/official_tt_precheck/`).

| Routed SkyWater 130nm `1x1` Tile (`161.0 x 111.52 um`) | Tiny Tapeout Sky130 Shuttle Checklist (`Ready to hand in`) |
|---|---|
| ![Routed SkyWater 130nm 1x1 Tiny Tapeout tile](docs/images/tt_sky130_layout.png) | ![Tiny Tapeout SkyWater 130 checklist passing](docs/images/tt_sky130_ship_it.png) |

### Mixed-Signal & Manual Mode
Manual Full-Custom SoC Builder with a `manual_only` policy that locks out automated PnR for hand placement, routing, guard-ring insertion, and live DRC/ratsnest inspection. Includes a reusable JSON workflow engine (`workflow_templates`, `workflow_validate`, `workflow_run`) that enforces `manual_only` guards and exports structured run reports, plus hierarchical GDSII assembly.

| Manual Full-Custom SoC Workbench (`manual_only`) | Hierarchical Mixed-Signal SoC Layout |
|---|---|
| ![Manual Full-Custom SoC Workbench with live DRC](docs/images/manual_soc_workbench.png) | ![Hierarchical mixed-signal SoC GDSII layout](docs/images/mixed_signal_soc_layout.png) |

### Visualization & Learning
2.5D/3D metal stackup extrusion with a 2D Method-of-Moments E-field solver, a semiconductor device physics visualizer (cross-section, energy bands, I-V, log(`Id`), and C-V with live `.op` overlays), a Signal Integrity eye/TDR/Smith analyzer for Pre vs. Post-PEX `.raw` waveforms, a Virtual FPGA workbench that runs any design's own gates with switches, lights and a screen, and interactive VLSI Academy lessons.

| 2.5D/3D Metal Stackup | 2D MoM E-Field Solver |
|---|---|
| ![2.5D/3D metal stackup extrusion](docs/images/layout_3d_stackup.png) | ![2D MoM E-field cross-section with color bar](docs/images/layout_3d_mom_efield.png) |

| Device Cross-Section | I-V, `log10(Id)`, and C-V Curves |
|---|---|
| ![A transistor in cross-section, its channel and depletion region at the bias given](docs/images/physics_cross_section.png) | ![MOSFET I-V, transfer, and C-V curves](docs/images/physics_iv_cv.png) |

| Signal Integrity Eye Diagram | Pre vs. Post-PEX `.raw` Transient | Virtual FPGA Workbench |
|---|---|---|
| ![2-UI eye diagram with extracted PEX cap](docs/images/si_eye_diagram.png) | ![Pre-layout vs post-layout PEX transient](docs/images/si_pre_post_pex.png) | ![A design's gates drawing a triangle on the virtual board's screen](docs/images/fpga_workbench.png) |

## Architecture

| Directory | Component |
|---|---|
| `acutesim_engine/` | TreeSPICE submodule: op/dc/tran/ac/noise/sens/tf/pz, RF (`pss`/`pac`/`hb`), Monte Carlo, OSDI |
| `oadb/` | Design database (SQLite per library), cells, views, properties, undo/redo |
| `cmd/` | Typed, validated, undoable, logged command registry and JSON workflow engine |
| `app/` | Qt 6 GUI: schematic, layout, 3D/EM, SI eye/TDR/PEX, waveform, ADE, physics visualizer, FPGA, Academy |
| `mcp/` | `openvlsi-mcp` stdio server exposing every command as an MCP tool |
| `flow/`, `dft/`, `layout/` | Yosys, OpenROAD, KLayout, STA, formal, UVM, ATPG/scan, rule-deck compiler |
| `lessons/`, `examples/` | Interactive Academy lessons and `open_m1_soc` reference design |
| `soc/` | RV32I model and firmware co-simulation |
| `kits/` | Process kits as data |
| `web/` | The app in a browser: its engine and the open tools as WebAssembly, and the page's own interface |

## Download (macOS Apple Silicon & Linux Source / AppImage)

Prebuilt self-contained macOS bundles containing `OpenVLSI`, `treespice`, and `openvlsi-mcp` (ready to run for analog schematic capture, TreeSPICE simulation, layout editing, post-PEX cross-probing, 3D/EM, physics visualizer, and Academy) are published on [GitHub Releases](https://github.com/OpenVLSIcreator/OpenVLSI/releases):

- **macOS (`arm64`):** Download `OpenVLSI-<version>-macos-arm64.dmg` (or `.zip`), drag `OpenVLSI.app` to `/Applications`, and clear the macOS Gatekeeper quarantine flag on the ad-hoc signed bundle once:
  ```bash
  xattr -dr com.apple.quarantine /Applications/OpenVLSI.app
  ```
- **Linux (`x86_64`):** Download `OpenVLSI-v0.1.4.1-linux-x86_64.AppImage` (or `.tar.gz`) from [Releases](https://github.com/OpenVLSIcreator/OpenVLSI/releases/tag/v0.1.4.1), verify `SHA256SUMS-linux.txt`, and run `chmod +x OpenVLSI-v0.1.4.1-linux-x86_64.AppImage && ./OpenVLSI-v0.1.4.1-linux-x86_64.AppImage`. To build from source, see below (requires Qt 6.5+ with `ShaderTools`, `Svg`, and `GuiPrivate`).
- **Windows (`x86_64`):** Download `OpenVLSI-v0.1.4.1-windows-x86_64-setup.exe` (or portable `.zip`) from [Releases](https://github.com/OpenVLSIcreator/OpenVLSI/releases/tag/v0.1.4.1) once the Windows release build completes. See [docs/windows.md](docs/windows.md).
- **In-App Updates:** Installed macOS `.app` bundles (and locally packaged Linux AppImages once Linux release artifacts publish) include a built-in updater (`Help > Check for Updates...`, `update_check` / `update_prefs`) that checks GitHub Releases, verifies downloads against `SHA256SUMS`, and performs an atomic swap and relaunch.

The Start tab lists four examples that open with one click (an op-amp before and after layout, an RC filter with its simulation, SkyWater's metals in 3D, a Tiny Tapeout design), the lessons with how far you are in each, and what this computer still lacks.

![OpenVLSI Start tab with one-click starter projects and environment readiness](docs/images/onboarding_start.png)

## Getting the Code

```bash
git clone --recurse-submodules https://github.com/OpenVLSIcreator/OpenVLSI.git
cd OpenVLSI
```

## Build & Dependencies (macOS & Linux)

macOS (Apple Silicon):

```bash
brew install cmake ninja qt@6 tcl-tk
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build
```

Ubuntu 24.04 (`x86_64`, requires Qt 6.5+; Ubuntu 24.04 apt ships Qt 6.4.2, so install Qt 6.8+ with `qtshadertools` via `aqtinstall` or the Qt installer):

```bash
sudo apt-get install -y cmake ninja-build g++ pkg-config libsqlite3-dev tcl-dev \
  libgl1-mesa-dev libegl1-mesa-dev libxkbcommon-dev libfontconfig1-dev libdbus-1-3 \
  libxcb-cursor0 libxcb-xinerama0 libxcb-icccm4 libxcb-image0 \
  libxcb-keysyms1 libxcb-randr0 libxcb-render-util0 libxcb-shape0
# Example with Qt 6.8.3 installed at $QT_ROOT_DIR (e.g. via `aqt install-qt linux desktop 6.8.3 linux_gcc_64 -m qtshadertools`):
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$QT_ROOT_DIR"
cmake --build build
LD_LIBRARY_PATH="$QT_ROOT_DIR/lib:${LD_LIBRARY_PATH:-}" QT_QPA_PLATFORM=offscreen ctest --test-dir build
```

Pass `-DOPENVLSI_GPU=ON` to build Dawn for TreeSPICE GPU fronts. Run `cmake --build build --target bundle` on macOS (`tools/package_macos_release.sh`) or `bash tools/package_linux_appimage.sh build v0.1.4.1` on Linux to produce release archives.

### External EDA Tools

Run `scripts/setup_eda_tools.sh` to install the RTL-to-GDSII flow tools into `~/eda` (approximately 3 GB of sources, ~1 hour build on 14 cores):

| Tool | Source | Purpose |
|---|---|---|
| `yosys`, `verilator`, `icarus-verilog`, `make` (GNU make 4), `ruby` | Homebrew via `setup_eda_tools.sh` | Synthesis, lint, 4-state/SDF sim, formal, KLayout Ruby engine |
| OpenROAD (includes OpenSTA and OpenRCX) | Built from source into `~/eda/openroad` | Floorplan, placement, CTS, routing, STA, RCX |
| KLayout v0.30.12 | Built from source into `~/eda/klayout-bin` | DRC, LVS, ERC, GDSII |
| OpenROAD-flow-scripts + IHP SG13G2 & ASAP7 platforms | Sparse clone into `~/eda/orfs` | Flow Makefile, LEF/Liberty/GDS, DRC/LVS decks |
| IHP SG13G2 stdcell Verilog | Downloaded into `~/eda/ihp-verilog` | Gate-level SDF simulation models |
| `gmsh`, `palace` | Optional external install on `PATH` | 3D meshing and full-wave EM in `ui_layout_3d` / `rf_em_codesign` |
| OpenVAF-Reloaded | Optional external checkout (`acutesim_engine/tests/build_osdi.sh`) | Compiling OSDI compact models (`bsim4.osdi`, `bsim3.osdi`) |

Flow and SoC test gates skip automatically when external EDA tools are absent.

## MCP Server

```bash
./build/openvlsi-mcp --workspace ~/designs/openvlsi.libs
```

Exposes the command registry (`library_create`, `cell_create`, `view_create`, `schematic_check`, `verify_drc`, `verify_lvs`, `verify_extract`, `flow_run`, `workflow_run`, ...) as MCP tools over stdio. See [docs/api.md](docs/api.md) for the full command reference.

## Current Limitations

- Continuous integration targets macOS (`arm64`, `macos-15`) and Ubuntu 24.04 (`x86_64`, Qt 6.8.3); Windows is untested.
- Built-in `ihp-sg13g2` ships without SPICE compact models; extend the kit with `kit_create` and `kit_set` to attach simulation `.lib` files.
- Compiled OSDI models such as `bsim4.osdi` require building via OpenVAF-Reloaded.

## Documentation

[Guide](docs/guide.md) | [API Reference](docs/api.md) | [Release Notes v0.1.4.1](docs/releases/v0.1.4.1.md) | [Industry Crosswalk](docs/industry-crosswalk.md) |
[SI & Parasitics Guide](docs/si-parasitics-guide.md) | [M1-Class SoC Guide](docs/soc-m1-guide.md) |
[Kits](docs/kits.md) | [Menus](docs/menus.md) | [Lessons](docs/lessons.md) | [Shuttles](docs/shuttles.md) |
[Open Tools](docs/open-tools.md) | [In a Browser](docs/web.md) | [Rebuild Status](docs/rebuild.md) | [Suite Map](docs/suite.md)

## Contributing

Simulator engine changes go to [TreeSPICE](https://github.com/OpenVLSIcreator/TreeSPICE) first, followed by bumping the `acutesim_engine` submodule here. Register new tests under `tests/` in `CMakeLists.txt`. Process-specific values belong in `kits/`.

## License

Apache-2.0. See [LICENSE](LICENSE) and [NOTICE](NOTICE).
