# Building an M1-Class Heterogeneous SoC Step-by-Step

*OpenVLSI Academy Track 2 textbook accompanying `examples/open_m1_soc/`, `Help > Physics Visualizer...`, `Help > Virtual FPGA Workbench...`, and the Manual Full-Custom SoC Workbench.*

## 1. Architecture & PPACT Budgeting
A unified-memory heterogeneous SoC integrates CPU cores, an INT8 systolic AI NPU, a tiled GPU, audio/video media engines, and mixed-signal power/clock/I/O blocks around a coherent memory fabric. Use **Physics Visualizer > SoC PPACT Explorer** to balance:
- **Peak Compute:** $\text{TOPS}_{\text{NPU}} = 2 N^2 f_{\text{clk}}$ for an $N\times N$ MAC array.
- **Roofline Memory Wall:** Sustained throughput is capped by $\min(\text{Peak TOPS},\, I \cdot \text{BW}_{\text{mem}})$. Wide unified memory buses (or 2.5D HBM on silicon interposer) feed NPU and GPU cores without PCIe copies.
- **Die Cost & Yield (Murphy Model):** $Y = \left(\frac{1 - e^{-A D_0}}{A D_0}\right)^2$.

## 2. Mixed-Signal Subsystem (Custom Schematic + Layout)
- **Bandgap & LDO:** Temperature-compensated $V_{\text{ref}} \approx 1.2\,\text{V}$ and low-dropout regulator verified with TreeSPICE `.ac` stability (phase margin $> 60^\circ$) and PSRR.
- **Charge-Pump PLL (`lessons/soc_m1_mixed_signal.json`):** Phase/frequency detector, charge pump, 2nd-order stabilizing loop filter ($f_z = \frac{1}{2\pi R_1 C_1}$, ripple pole $C_2 \approx C_1/10$), and ring/LC VCO checked with TreeSPICE `.pss`/`.pnoise`.
- **SAR ADC:** Binary-weighted MOM capacitor DAC (`layout::momFringeCapCell`) laid out in common-centroid geometry for zero static DC power and $<0.5\,\text{LSB}$ DNL.

![Manual Full-Custom SoC Workbench](images/manual_soc_workbench.png)

## 3. Compute & Media Accelerators (`examples/open_m1_soc/rtl/`)
| Block | RTL Module | Bit-True Python Golden Model | Key Hardware Concept |
|---|---|---|---|
| **AI NPU** | `npu_systolic_4x4.sv` | `npu_golden_gemm` | Weight-stationary INT8 MAC with INT32 accumulation |
| **Tiled GPU** | `gpu_tile_shader.sv` | `gpu_golden_raster` | Signed 2D edge-function triangle rasterizer |
| **Audio DSP** | `audio_fir_dsp.sv` | `audio_fir_golden` | 4-tap Q1.15 fixed-point FIR streaming filter |
| **Video Codec** | `video_dct4x4.sv` | `video_dct1d_golden` | Multiplier-free H.264/HEVC shift-add integer DCT |
| **SoC Top** | `open_m1_top.sv` | `golden_verify.py` | Unified MMIO accelerator dispatch + status LEDs |

## 4. Memory Hierarchy: SRAM, DRAM (1T1C) & 3D NAND
- **On-chip SRAM (6T):** Dual-inverter latch plus access pass-gates, sized for Read SNM and Write margin across Monte Carlo corners (`high_sigma`).
- **DRAM (1T1C + BLSA):** Charge-sharing voltage swing $\Delta V_{BL} = \frac{V_{DD}}{2}\frac{C_s}{C_s + C_{BL}}$ amplified by cross-coupled bitline sense amplifiers, requiring periodic refresh.
- **3D NAND Flash & ECC:** Stacked charge-trap strings programmed via ISPP pulses, protected by hardware SECDED/BCH ECC.

## 5. Verification, FPGA Prototyping & ASIC Signoff
1. **Bit-True Co-Verification:** Run `python3 examples/open_m1_soc/golden_verify.py` (Python golden models and Verilator `-Wall`).
2. **Virtual FPGA:** In **Help > Virtual FPGA Workbench...**, run a design of your own gate by gate (**Try on a Board** beside its source), with its inputs as switches and its outputs as lights; see its states and registers, load a simulation's `.vcd`, and export Arty S7-25 `.xdc`/Vivado TCL or Lattice ECP5 Yosys+`nextpnr` scripts.
3. **ASIC Tapeout Flow:** Yosys synthesis, OpenROAD floorplan/PDN/PnR, OpenSTA PBA-SI timing closure, TreeSPICE `--pdn-spx` dynamic IR drop, DFT EDT/LBIST (`dft/compress_bist.cpp`), and KLayout SVRF DRC/LVS (`layout/rule_compiler.cpp`).
