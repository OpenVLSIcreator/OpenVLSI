// The capacitance of wires from their cross-section, by solving for the charge on them: what an extraction needs where the process
// gives no value (between two nets), or gives it for a wire alone (to ground, beside or below another).
#pragma once
#include <vector>

namespace layout {

struct Bar { double left, right, bottom, top; };  // a wire's cross-section, um; the ground plane is at height 0

struct CrossSectionField {
    std::vector<std::vector<double>> capFfPerUm;  // [i][i] = C_gnd, [i][j] = C_coupling (fF/um)
    double xMin = 0.0, xMax = 1.0, zMin = 0.0, zMax = 1.0;
    int nx = 0, nz = 0;
    int excitedBar = 0;
    std::vector<double> phi;   // nx * nz electrostatic potential [V] (excitedBar at 1V, others 0V)
    std::vector<double> ex;    // nx * nz E_x [V/um]
    std::vector<double> ez;    // nx * nz E_z [V/um]
    std::vector<double> eMag;  // nx * nz |E| [V/um]
    double maxEMag = 0.0;
};

// fF per um of length: between bars i and j at [i][j], and from a bar to ground at [i][i]. One dielectric, everywhere above the plane.
std::vector<std::vector<double>> capacitance(const std::vector<Bar>& bars, double relativePermittivity);

// Full 2D Method-of-Moments cross-section capacitance matrix + electrostatic potential & E-field grid
// (excitedBar held at 1 V, all other conductors and substrate ground plane z=0 at 0 V).
CrossSectionField solveCrossSectionField(const std::vector<Bar>& bars,
                                         double relativePermittivity,
                                         int excitedBar = 0,
                                         int nx = 48,
                                         int nz = 32);

}  // namespace layout
