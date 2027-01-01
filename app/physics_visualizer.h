#pragma once
// Interactive Semiconductor Device, Process & SoC PPACT Physics Visualizer for OpenVLSI Academy.
// Computes real-time analytical + Poisson-Boltzmann MOS electrostatics, 2D cross-section
// (depletion, channel pinch-off, Planar / FinFET / GAA / CFET / PN Diode), 1D/lateral energy
// band diagrams, I-V / gm/Id / C-V plots, 8-step CMOS fab process stackup, and SoC PPACT radar.
#include "sim/device_physics.h"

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

using sim::DeviceArch;
using sim::DeviceMetrics;
using sim::DeviceParams;
using sim::PpactMetrics;
using sim::PpactParams;
using sim::solveDevicePhysics;
using sim::solveDrainCurrentMa;
using sim::solveGateCapNorm;
using sim::solveSocPpact;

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
