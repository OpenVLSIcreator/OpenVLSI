// A transistor by its formulas: threshold, channel, current and charge over its bias, for planar, fin, nanosheet and stacked gates and a diode; the steps it is
// made in; and a whole chip's power, speed, area and cost, roughly, by what is on it. To learn from, and instant: a design is simulated with its process's models.
#pragma once
#include <QJsonObject>
#include <QString>

#include <array>

namespace sim {

enum class DeviceArch {
    PlanarMosfet = 0,
    FinFet = 1,
    GaaNanosheet = 2,
    CfetStacked = 3,
    PnDiode = 4
};

struct DeviceParams {
    DeviceArch arch = DeviceArch::PlanarMosfet;
    bool isPmos = false;
    double vgs = 0.85;       // Gate-source voltage [V]
    double vds = 0.60;       // Drain-source voltage [V]
    double vbs = 0.0;        // Body-source voltage [V]
    double lgNm = 130.0;     // Gate length [nm]
    double toxNm = 2.5;      // Equivalent oxide thickness [nm]
    double naLog10 = 17.3;   // log10(N_A [cm^-3])
    double tempK = 300.0;    // Temperature [K]
    double widthUm = 1.0;    // Effective width [um]
};

struct DeviceMetrics {
    double vth = 0.0;           // Threshold voltage [V]
    double vdsat = 0.0;         // Saturation drain voltage [V]
    double idMa = 0.0;          // Drain current [mA]
    double gmMs = 0.0;          // Transconductance [mS]
    double gdsMs = 0.0;         // Output conductance [mS]
    double gmOverId = 0.0;      // Transconductance efficiency [1/V]
    double intrinsicGain = 0.0; // gm / gds [V/V]
    double ssMvDec = 60.0;      // Subthreshold swing [mV/dec]
    double diblMvV = 0.0;       // DIBL [mV/V]
    double coxUfCm2 = 0.0;      // Oxide capacitance [uF/cm^2]
    double wdMaxNm = 0.0;       // Max depletion width [nm]
    double phiF = 0.0;          // Bulk Fermi potential [V]
    double psiS = 0.0;          // Surface potential [V]
    double lambdaEffNm = 0.0;   // Natural electrostatic scaling length [nm]
    QString region;             // Cutoff / Subthreshold / Linear / Saturation / Velocity Saturated
};

struct PpactParams {
    int nodeIndex = 0;       // 0=130nm SG13G2, 1=28nm Planar, 2=7nm FinFET, 3=3nm GAA
    int cpuCores = 4;        // 1..16
    int npuDim = 16;         // Systolic array side (4..64)
    int gpuCores = 4;        // 1..16
    double clockGhz = 1.0;   // 0.1..4.0
    double memBwGbs = 64.0;  // Unified memory BW [GB/s]
};

struct PpactMetrics {
    double powerW = 0.0;
    double perfTops = 0.0;
    double areaMm2 = 0.0;
    double costUsd = 0.0;
    double trafficUtilPct = 0.0;
    // Normalized 0..100 radar scores (higher = better efficiency/headroom)
    double scorePower = 0.0;
    double scorePerf = 0.0;
    double scoreArea = 0.0;
    double scoreCost = 0.0;
    double scoreTraffic = 0.0;
    QString bottleneck;
};

DeviceMetrics solveDevicePhysics(const DeviceParams& p);
double solveDrainCurrentMa(const DeviceParams& p, double vgs, double vds);
double solveGateCapNorm(const DeviceParams& p, double vgs, bool highFreq);
PpactMetrics solveSocPpact(const PpactParams& p);

struct ProcessStepInfo {
    const char* title;
    const char* industryEq;
    const char* summary;
};
extern const std::array<ProcessStepInfo, 8> kProcessSteps;
QString archName(DeviceArch a);

QJsonObject deviceJson(const DeviceParams& p, const DeviceMetrics& m);  // bias, geometry and what comes of them
QJsonObject ppactJson(const PpactMetrics& m);

}  // namespace sim
