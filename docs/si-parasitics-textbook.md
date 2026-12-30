# Signal Integrity, 2.5D/3D Parasitics & Post-Layout Correlation Textbook

*OpenVLSI Academy Embedded Reference — accompanies `Help > 2.5D / 3D Layout & EM…` and `Help > SI Eye & PEX…`.*

## 1. Interconnect Physics & 2D/3D Parasitic Extraction
On-chip wires are distributed $RLGC$ transmission lines, not ideal zero-delay shorts:
- **Sheet Resistance:** $R = R_s \frac{L}{W} + N_{\text{via}} R_{\text{via}}$. Lower metals (M1–M2) have high $R_s$ and tight pitch; top metals (M4–TopMetal) are thick with low $R_s$ for clocks, power grids, and RF spiral inductors.
- **2D Method-of-Moments (MoM) Capacitance (`layout/field.cpp`):** Solving the electrostatic integral equation with mirror-image ground plane at $z = 0$ yields the exact per-length Maxwell capacitance matrix: diagonal $C_{ii}$ (ground + fringe) and off-diagonal $C_{ij}$ (sidewall and inter-layer overlap coupling).
- **Distributed Elmore Delay:** For a wire of length $L$, $t_{\text{pd}} \approx 0.38\,r\,c\,L^2 + 0.69\,R_{\text{drv}} c L$. Because delay grows as $L^2$, global SoC buses require periodic repeater/buffer insertion.

## 2. Transmission Lines, Reflections & TDR
When rise time $t_r < 2.5\,t_{\text{flight}}$, reflections dominate:
- **Characteristic Impedance:** $Z_0 = \sqrt{(R + j\omega L)/(G + j\omega C)} \approx \sqrt{L/C}$ in the low-loss regime.
- **Reflection Coefficient:** $\Gamma = \frac{Z_L - Z_0}{Z_L + Z_0}$.
- **Time-Domain Reflectometry (TDR):** Injecting a fast step into a channel maps discontinuities vs distance: capacitive via/pad stubs create downward impedance dips; inductive bondwires/narrow neckdowns create upward spikes.

## 3. Eye Diagrams, Jitter & Crosstalk (NEXT / FEXT)
- **PRBS7/15 Folding:** Folding a pseudo-random bit stream modulo $2\,\text{UI}$ reveals inter-symbol interference (ISI), vertical **Eye Height (mV)**, horizontal **Eye Width (ps)**, **TIE peak-to-peak jitter**, and hexagonal mask violations.
- **Coupled Lines:** Mutual capacitance $C_m$ and mutual inductance $L_m$ induce Near-End Crosstalk (NEXT, saturated plateau) and Far-End Crosstalk (FEXT, sharp derivative spike proportional to $C_m/C - L_m/L$). Guard shields and differential routing suppress both.

## 4. Pre-Layout vs Post-Layout PEX Correlation & 3D EM
1. **Pre-Layout:** Ideal schematic devices only.
2. **Post-C PEX:** Adds extracted ground + coupling capacitances (captures capacitive loading & Miller crosstalk).
3. **Post-RC PEX:** Adds wire and via resistance (captures IR drop, RC delay, and RF $Q$-factor degradation).
4. **3D Full-Wave EM (`Gmsh` + `AWS Palace`):** Above ~5 GHz or for planar spiral inductors/package transitions, export the extruded 3D stackup from **2.5D / 3D Layout & EM…** into Gmsh + Palace Driven FEM to extract multi-port Touchstone `.sNp` S-parameters and view $S_{11}$ on the Smith Chart.
