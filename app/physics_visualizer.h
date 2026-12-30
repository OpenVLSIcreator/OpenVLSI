#pragma once
// Interactive Semiconductor Device, Process & SoC PPACT Physics Visualizer for OpenVLSI Academy.
// Computes real-time analytical + Poisson-Boltzmann MOS electrostatics, 2D cross-section
// (depletion, channel pinch-off, Planar / FinFET / GAA / CFET / PN Diode), 1D/lateral energy
// band diagrams, I-V / gm/Id / C-V plots, 8-step CMOS fab process stackup, and SoC PPACT radar.
#include <QJsonObject>
#include <QWidget>

#include <vector>

class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QSlider;
class QSpinBox;
class QTabWidget;

namespace app {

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

// Pure physics computation helpers (Qt-GUI-free logic, unit-testable)
DeviceMetrics solveDevicePhysics(const DeviceParams& p);
double solveDrainCurrentMa(const DeviceParams& p, double vgs, double vds);
double solveGateCapNorm(const DeviceParams& p, double vgs, bool highFreq);
PpactMetrics solveSocPpact(const PpactParams& p);

class PhysicsVisualizerWidget : public QWidget {
    Q_OBJECT
public:
    explicit PhysicsVisualizerWidget(QWidget* parent = nullptr);

    void setDeviceArch(DeviceArch arch);
    void setBias(double vgs, double vds, double vbs = 0.0);
    void setGeometry(double lgNm, double toxNm, double naLog10, double tempK = 300.0);
    void setProcessStep(int stepIndex);  // 0..7
    void setTab(int tabIndex);           // 0..4
    void setPpact(const PpactParams& p);
    // Real design-flow hooks: overlay live TreeSPICE .op MOSFET bias & PnR flow_report silicon metrics
    void applyOperatingPoint(const QJsonObject& mosOp, const QString& sourceLabel = {});
    void applyFlowReport(const QJsonObject& report, const QString& sourceLabel = {});
    void clearLiveOverlays();

    DeviceParams deviceParams() const { return dev_; }
    DeviceMetrics deviceMetrics() const { return metrics_; }
    PpactMetrics ppactMetrics() const { return ppactMetrics_; }
    int processStep() const { return processStep_; }
    int currentTab() const;

    QJsonObject stateJson() const;

signals:
    void stateChanged();
    void requestActiveOp();
    void requestLatestFlowReport();

private:
    void updatePhysics();
    void updatePpact();

    DeviceParams dev_;
    DeviceMetrics metrics_;
    PpactParams ppact_;
    PpactMetrics ppactMetrics_;
    int processStep_ = 5;
    QString liveOpBanner_;
    QString liveFlowBanner_;

    QTabWidget* tabs_ = nullptr;
    QComboBox* archBox_ = nullptr;
    QDoubleSpinBox* vgsSpin_ = nullptr;
    QDoubleSpinBox* vdsSpin_ = nullptr;
    QDoubleSpinBox* vbsSpin_ = nullptr;
    QDoubleSpinBox* lgSpin_ = nullptr;
    QDoubleSpinBox* toxSpin_ = nullptr;
    QDoubleSpinBox* naSpin_ = nullptr;
    QDoubleSpinBox* tempSpin_ = nullptr;
    QLabel* metricsLabel_ = nullptr;

    QWidget* crossCanvas_ = nullptr;
    QWidget* bandCanvas_ = nullptr;
    QWidget* ivCanvas_ = nullptr;
    QWidget* processCanvas_ = nullptr;
    QSlider* processSlider_ = nullptr;
    QLabel* processDesc_ = nullptr;

    QWidget* ppactCanvas_ = nullptr;
    QComboBox* nodeBox_ = nullptr;
    QSpinBox* cpuSpin_ = nullptr;
    QSpinBox* npuSpin_ = nullptr;
    QSpinBox* gpuSpin_ = nullptr;
    QDoubleSpinBox* clkSpin_ = nullptr;
    QDoubleSpinBox* bwSpin_ = nullptr;
    QLabel* ppactSummary_ = nullptr;
};

}  // namespace app
