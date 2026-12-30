# OpenVLSI

**A desktop chip-design suite built on open tools.** One window and one command layer over a shared design database,
with [TreeSPICE](https://github.com/OpenVLSIcreator/TreeSPICE) as the simulator and Yosys, OpenROAD, KLayout, Netgen,
OpenRCX and OpenSTA as implementation and sign-off backends. Everything in the window is also a command, so the same
actions are scriptable and exposed to agents over MCP.

> **Status: in development, macOS first.** A design can go from Verilog to a checked GDS, and analog from schematic
> through ADE-style simulation to a DRC/LVS-checked layout, on open PDKs (IHP SG13G2 is the most complete kit).
> [docs/guide.md](docs/guide.md) walks through it; [docs/rebuild.md](docs/rebuild.md) tracks what runs and what is
> still missing.

## Parts

| Part | Where | What it does |
|---|---|---|
| TreeSPICE | `acutesim_engine/` (submodule) | Simulator: op/dc/tran/ac/noise/sens/tf/pz, RF (`pss`/`pac`/`hb`/...), Monte Carlo |
| Design database | `oadb/` | Libraries (one SQLite file each), cells, views, properties; undo/redo |
| Command layer | `cmd/` | Every action is a typed, validated, undoable, logged command |
| GUI | `app/` | Schematic, layout, 2.5D/3D layout & EM, SI Eye/TDR/PEX, waveform, ADE, Physics Visualizer, Virtual FPGA & Academy |
| Academy & Examples | `lessons/`, `examples/open_m1_soc/` | Interactive VLSI foundations, M1-class SoC capstone (NPU/GPU/Audio/Video/Mixed-Signal), graduate TreeSPICE labs |
| MCP server | `mcp/`, `openvlsi-mcp` | The command registry as MCP tools |
| Flow backends | `flow/`, `dft/`, `layout/` | Yosys / OpenROAD / KLayout drivers, STA, formal, UVM, DFT, rule-deck compiler |
| SoC | `soc/` | RV32I model and firmware co-simulation |
| Kits | `kits/` | Process kits as data (no PDK numbers live in code) |

## Getting the code

```bash
git clone --recurse-submodules https://github.com/OpenVLSIcreator/OpenVLSI.git
git submodule update --init        # in an existing clone
```

## Build (macOS)

```bash
brew install cmake ninja qt@6 tcl-tk
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build             # flow and SoC gates skip when the external EDA tools are absent
```

`scripts/setup_eda_tools.sh` installs the flow tools into `~/eda`. `-DOPENVLSI_GPU=ON` builds Dawn for TreeSPICE's
GPU fronts.

## MCP server

```bash
./build/openvlsi-mcp --workspace ~/designs/openvlsi.libs
```

Speaks MCP over stdio; every command is a tool (`library_create`, `cell_create`, `view_create`, `prop_set`, ...). The
full list is in [docs/api.md](docs/api.md).

## Documentation

[guide](docs/guide.md) · [API](docs/api.md) · [industry crosswalk](docs/industry-crosswalk.md) ·
[SI & parasitics textbook](docs/si-parasitics-textbook.md) · [M1-class SoC textbook](docs/soc-m1-textbook.md) ·
[kits](docs/kits.md) · [menus](docs/menus.md) · [lessons](docs/lessons.md) · [shuttles](docs/shuttles.md) ·
[open tools](docs/open-tools.md) · [rebuild status](docs/rebuild.md) · [suite map](docs/suite.md)

## Contributing

Engine changes go to TreeSPICE first, then bump the `acutesim_engine` submodule here. New tests are added under
`tests/` and registered in `CMakeLists.txt`. Process-specific numbers belong in a kit, never in code.

## License

Apache-2.0. See [LICENSE](LICENSE) and [NOTICE](NOTICE).
