# OpenVLSI ↔ Commercial EDA Industry Crosswalk

This Rosetta Stone maps every workflow, window, file format, and scripting command in **OpenVLSI + TreeSPICE** to its equivalent in commercial Cadence, Synopsys, and Siemens EDA suites so students and engineers can move seamlessly between OpenVLSI and industry tapeout environments.

## 1. Suite & Window Map

| Domain | OpenVLSI + TreeSPICE | Cadence | Synopsys | Siemens EDA |
|---|---|---|---|---|
| **Database & Library Manager** | SQLite `oadb` (`.oalib`), Library Manager | OpenAccess (`oa`), Virtuoso Library Manager | Milkyway / NDM, Custom Compiler | — |
| **Schematic Capture** | Schematic Editor (`view_editor`) | Virtuoso Schematic Editor (XL) | Custom Compiler Schematic | — |
| **Analog / RF Simulation** | ADE Explorer + **TreeSPICE** (`.op`/`.dc`/`.ac`/`.tran`/`.hb`/`.pss`/`.pnoise`/`.envlp`/`.disto`) | Virtuoso ADE Explorer / Assembler + Spectre / SpectreRF / APS | PrimeSim / HSPICE / FineSim / PrimeSim RF | Analog FastSPICE (AFS) |
| **Waveform & Calculator** | Waveform Viewer + Direct Plot + Full Calculator | Virtuoso Visualization & Analysis (ViVA) | WaveView / Custom WaveView | EZwave |
| **Custom Layout & PCells** | Layout Editor + Layout-XL PCells (`dogbone`, `spiral`, `mom`) + PathFinder Router | Virtuoso Layout Suite XL / GXL | Custom Compiler Layout | — |
| **Physical Verification (DRC/LVS)** | KLayout + SVRF/ICV-subset Rule Compiler (`layout/rule_compiler.cpp`) | Pegasus / PVS / Assura | IC Validator (ICV) | Calibre nmDRC / nmLVS |
| **Parasitic Extraction (PEX)** | OpenRCX / KLayout PEX | Quantus Extraction | StarRC | Calibre xRC / xACT |
| **RTL Simulation & UVM** | Verilator + `uvm/uvm_pkg.sv` + Icarus Verilog | Xcelium | VCS | QuestaSim |
| **Formal Verification** | Yosys `smtbmc` + Z3 / Yices2 (`flow/formal_unbounded.cpp`) | JasperGold | VC Formal | Questa Formal |
| **Logic Synthesis** | Yosys + ABC | Genus | Design Compiler / Fusion Compiler | — |
| **Place & Route (PnR)** | OpenROAD (`flow/rtl_flow.cpp`) | Innovus | IC Compiler II / Fusion Compiler | Aprisa |
| **Static Timing & SI** | OpenSTA + PBA-SI-CCS (`flow/sta_pba.cpp`) | Tempus | PrimeTime / PrimeTime-SI | — |
| **DFT / Scan / ATPG / LBIST** | `dft/atpg.cpp` + `dft/compress_bist.cpp` (EDT + LFSR/MISR) | Modus | DFTMAX / TetraMAX | Tessent TestKompress / LBIST |
| **Full-Wave 3D EM** | AWS Palace FEM (`app/rf_em_codesign.cpp`) | EMX / Clarity 3D | — | — |
| **Device / Process Physics & PPACT** | Physics Visualizer (`Help > Physics Visualizer…`) | — | Sentaurus TCAD + Platform Architect | — |

## 2. Scripting Crosswalk (OpenVLSI Tcl/Python ↔ SKILL / Synopsys Tcl)

| Task | OpenVLSI Tcl / Python (`tools/openvlsi.py`) | Cadence Virtuoso SKILL | Synopsys Tcl |
|---|---|---|---|
| Create library | `library_create library mylib process sg13g2` | `ddCreateLib("mylib")` | `dm::createLib mylib` |
| Create schematic cell | `cell_create library mylib cell inv type schematic` | `dbOpenCellViewByType("mylib" "inv" "schematic" "schematic" "w")` | `dm::createCellView inv -view schematic` |
| Check schematic ERC | `schematic_check library mylib cell inv view schematic` | `schCheck(cv)` | `sch::check` |
| Generate symbol | `symbol_generate library mylib cell inv` | `schViewToView(...)` | `sch::createSymbol` |
| Run ADE simulation | `ade_run library mylib cell tb_inv view maestro` | `maeRunSimulation()` | `sa::run` |
| Run DRC | `verify_drc library mylib cell inv` | `pvRunDRC(...)` | `icv -drc ...` |
| Run RTL-to-GDS flow | `flow_run design my_soc` | `innovus -files run.tcl` | `fc_shell -f run.tcl` |

## 3. Open File Formats

| Stage | Format | OpenVLSI Support |
|---|---|---|
| Analog Netlist | SPICE / Spectre subset (`.cir`, `.scs`) | Native parser & netlister (`TreeSPICE`) |
| Compact Models | Verilog-A → OSDI 0.3–0.5 (`.osdi`) | OpenVAF + `osdi/osdi_device.cpp` |
| Layout Mask Data | GDSII (`.gds`), OASIS | Native `layout/gds.cpp` + KLayout |
| Standard Cell / Macro Views | LEF / DEF (`.lef`, `.def`), Liberty (`.lib`) | Native `flow/def_parser.cpp`, `flow/liberty_export.cpp` |
| Timing & Power Constraints | SDC (`.sdc`), UPF (`.upf`), SPEF (`.spef`) | Native constraint forms + OpenROAD/OpenSTA |
| RF / EM Networks | Touchstone v1/v2 (`.s1p`–`.s64p`) | Native `app/rf_em_codesign.cpp` + TreeSPICE |
| Waveforms | SPICE RAW, VCD, FST, GHW | Native `WaveformViewer` |
