#pragma once
// PBA-SI-CCS Static Timing Analysis engine (PrimeTime / Tempus layer, Qt-free).
// Implements:
//   1. 2D NLDM bilinear table lookup (input slew x output load)
//   2. CCS-style resistive-shielding effective capacitance (C_eff) fixed-point iteration on pi-loads
//   3. Graph-Based Analysis (GBA, worst-slew merging) vs Path-Based Analysis (PBA, exact path slew)
//   4. Iterative SI crosstalk delta-delay via switching-window overlap & Miller coupling factor
//   5. CSV exporters compatible with app/path_compare and app/timing_driver.
#include <map>
#include <string>
#include <vector>

namespace flow {

struct TimingLut2D {
    std::vector<double> indexSlewNs;
    std::vector<double> indexCapPf;
    std::vector<std::vector<double>> valuesNs;  // [slewIdx][capIdx]

    double eval(double slewNs, double capPf) const;
};

struct CellTimingModel {
    std::string name;
    TimingLut2D delay;       // ns
    TimingLut2D slew;        // ns
    double inputCapPf = 0.0;
    double ccsDriverOhm = 0.0;  // optional CCS equivalent output resistance proxy
};

struct PiLoad {
    double cNearPf = 0.0;
    double rWireOhm = 0.0;
    double cFarPf = 0.0;
    double totalPf() const { return cNearPf + cFarPf; }
};

struct StaArc {
    std::string id;
    std::string cellType;
    std::string fromNode;
    std::string toNode;
    std::string netName;
    PiLoad load;
    double wireDelayNs = 0.0;
    double wireSlewNs = 0.0;
};

struct CouplingEdge {
    std::string victimNet;
    std::string aggressorNet;
    double capPf = 0.0;
    double aggMillerMax = 1.0;  // +1.0 => up to 2*Cc (opposite switch)
};

struct StaConfig {
    double requiredTimeNs = 1.0;
    double inputArrivalNs = 0.0;
    double inputSlewNs = 0.05;
    double siTolNs = 1e-6;
    int maxSiIters = 16;
    bool enableCeff = true;
    bool enableSi = true;
};

struct StaPathStage {
    std::string arcId;
    std::string pin;
    double gbaDelayNs = 0.0;
    double pbaDelayNs = 0.0;
    double siDeltaNs = 0.0;
    double cEffPf = 0.0;
};

struct StaPathReport {
    std::vector<std::string> nodes;
    std::vector<StaPathStage> stages;
    double gbaArrivalNs = 0.0;
    double pbaArrivalNs = 0.0;
    double gbaSlackNs = 0.0;
    double pbaSlackNs = 0.0;
    double siPenaltyNs = 0.0;
    int siIterations = 0;
};

// Fixed-point Qian-Pulley-Pillage effective capacitance with resistive shielding.
double computeEffectiveCapPf(const PiLoad& load, double transitionNs, double* outRatio = nullptr);

// Runs full GBA, PBA, C_eff, and iterative SI delta-delay analysis over the DAG.
StaPathReport runStaPbaSi(const std::map<std::string, CellTimingModel>& lib,
                          const std::vector<StaArc>& arcs,
                          const std::vector<CouplingEdge>& couplings,
                          const std::string& startNode,
                          const std::string& endNode,
                          const StaConfig& cfg);

std::string formatPathCompareCsv(const StaPathReport& rep);

}  // namespace flow
