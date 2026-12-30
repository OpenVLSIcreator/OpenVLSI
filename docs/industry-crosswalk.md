# OpenVLSI Industry Crosswalk

Maps workflows, windows, file formats, and scripting commands in **OpenVLSI + TreeSPICE** to commercial Cadence, Synopsys, and Siemens EDA suites.

## 1. Suite & Window Map

| Domain | OpenVLSI + TreeSPICE | Cadence | Synopsys | Siemens EDA |
|---|---|---|---|---|
| **Database & Library Manager** | SQLite `oadb` (`.oalib`), Library Manager | OpenAccess (`oa`), Virtuoso Library Manager | Milkyway / NDM, Custom Compiler | |
| **Schematic Capture** | Schematic Editor (`view_editor`) | Virtuoso Schematic Editor (XL) | Custom Compiler Schematic | |
| **Analog / RF Simulation** | ADE Explorer + **TreeSPICE** (`.op`/`.dc`/`.ac`/`.tran`/`.hb`/`.pss`/`.pnoise`/`.envlp`/`.disto`) | Virtuoso ADE Explorer / Assembler + Spectre / SpectreRF / APS | PrimeSim / HSPICE / FineSim / PrimeSim RF | Analog FastSPICE (AFS) |
| **Waveform & Calculator** | Waveform Viewer + Direct Plot + Full Calculator | Virtuoso Visualization & Analysis (ViVA) | WaveView / Custom WaveView | EZwave |
| **Custom Layout & PCells** | Layout Editor + Layout-XL PCells (`dogbone`, `spiral`, `mom`) + PathFinder Router | Virtuoso Layout Suite XL / GXL | Custom Compiler Layout | |
| **Manual SoC Floorplan & Routing** | Manual Full-Custom SoC Workbench (`manual_only` policy) | Virtuoso Chip Assembly | Custom Compiler Chip Assembly | |
| **Workflow Automation** | JSON Workflow Engine (`workflow_templates`, `workflow_validate`, `workflow_run`) | Virtuoso Skill/Flow Scripts | Tcl Reference Flow | |
| **Physical Verification (DRC/LVS)** | KLayout + SVRF/ICV-subset Rule Compiler (`layout/rule_compiler.cpp`) | Pegasus / PVS / Assura | IC Validator (ICV) | Calibre nmDRC / nmLVS |
| **Parasitic Extraction (PEX)** | OpenRCX (inside OpenROAD) / KLayout PEX | Quantus Extraction | StarRC | Calibre xRC / xACT |
| **RTL Simulation & UVM** | Verilator + `uvm/uvm_pkg.sv` + Icarus Verilog | Xcelium | VCS | QuestaSim |
| **Formal Verification** | Yosys `smtbmc` + `yosys-abc` (`formal_prove`, `formal_equivalence`) | JasperGold | VC Formal | Questa Formal |
| **Logic Synthesis** | Yosys + ABC | Genus | Design Compiler / Fusion Compiler | |
| **Place & Route (PnR)** | OpenROAD (`flow/rtl_flow.cpp`) | Innovus | IC Compiler II / Fusion Compiler | Aprisa |
| **Static Timing & SI** | OpenSTA (inside OpenROAD) + PBA-SI-CCS (`flow/sta_pba.cpp`) | Tempus | PrimeTime / PrimeTime-SI | |
| **DFT / Scan / ATPG / LBIST** | `dft/atpg.cpp` + `dft/compress_bist.cpp` (EDT + LFSR/MISR) | Modus | DFTMAX / TetraMAX | Tessent TestKompress / LBIST |
| **2.5D/3D Parasitics & Full-Wave EM** | 2D MoM E-Field Solver + optional Gmsh / AWS Palace FEM | EMX / Clarity 3D | | |
| **Device / Process Physics & PPACT** | Physics Visualizer (`Help > Physics Visualizer...`) | | Sentaurus TCAD + Platform Architect | |

## 2. Scripting Crosswalk (OpenVLSI Tcl/Python vs SKILL / Synopsys Tcl)

| Task | OpenVLSI Tcl / Python (`tools/openvlsi.py`) | Cadence Virtuoso SKILL | Synopsys Tcl |
|---|---|---|---|
| Create library | `library_create(library="mylib", path="mylib.oadb")` | `ddCreateLib("mylib")` | `dm::createLib mylib` |
| Create schematic view | `view_create(library="mylib", cell="inv", view="schematic", type="schematic")` | `dbOpenCellViewByType("mylib" "inv" "schematic" "schematic" "w")` | `dm::createCellView inv -view schematic` |
| Check schematic ERC | `schematic_check(library="mylib", cell="inv", view="schematic")` | `schCheck(cv)` | `sch::check` |
| Generate symbol | `symbol_generate(library="mylib", cell="inv")` | `schViewToView(...)` | `sch::createSymbol` |
| Run ADE simulation | `ade_run(library="mylib", cell="tb_inv", view="maestro")` | `maeRunSimulation()` | `sa::run` |
| Run DRC | `verify_drc(library="mylib", cell="inv", view="layout")` | `pvRunDRC(...)` | `icv -drc ...` |
| Run LVS | `verify_lvs(library="mylib", cell="inv", view="layout")` | `pvRunLVS(...)` | `icv -lvs ...` |
| Extract RC + coupling PEX | `verify_extract(run=lvs_run, resistance=True, coupling=True)` | `qxRun(...)` | `starrc ...` |
| Run RTL-to-GDS flow | `flow_run(design="my_soc")` | `innovus -files run.tcl` | `fc_shell -f run.tcl` |
| Run custom JSON workflow | `workflow_run(workflow=wf_spec)` | Skill flow script | Tcl flow script |

## 3. Open File Formats

| Stage | Format | OpenVLSI Support |
|---|---|---|
| Analog Netlist | SPICE / Spectre subset (`.cir`, `.scs`) | Native parser & netlister (`TreeSPICE`) |
| Compact Models | Verilog-A to OSDI 0.3 to 0.5 (`.osdi`) | OpenVAF-Reloaded + `osdi/osdi_device.cpp` |
| Layout Mask Data | GDSII (`.gds`), OASIS | Native `layout/gds.cpp` + KLayout |
| Standard Cell / Macro Views | LEF / DEF (`.lef`, `.def`), Liberty (`.lib`) | Native `flow/def_parser.cpp`, `flow/liberty_export.cpp` |
| Timing & Power Constraints | SDC (`.sdc`), UPF (`.upf`), SPEF (`.spef`) | Native constraint forms + OpenROAD/OpenSTA |
| RF / EM Networks | Touchstone v1/v2 (`.s1p` to `.s64p`) | Native `app/rf_em_codesign.cpp` + TreeSPICE |
| Waveforms | SPICE RAW, VCD, FST, GHW | Native `WaveformViewer` |
| Reusable Workflows | JSON (`workflow_templates` / `workflow_validate` / `workflow_run`) | Native `cmd/workflow_commands.cpp` |
