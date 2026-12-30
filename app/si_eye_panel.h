#pragma once
// Signal Integrity Eye Diagram, Pre- vs Post-Layout PEX Same-Axis Overlay,
// TDR Impedance / NEXT-FEXT Crosstalk, and Interactive Smith Chart Analyzer.
#include <QJsonObject>
#include <QWidget>

#include <complex>
#include <vector>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QTabWidget;

namespace app {

struct SiChannelParams {
    double bitRateGbps = 4.0;     // Data rate [Gb/s]
    double swingV = 1.0;          // TX peak-to-peak swing [V]
    double z0Ohm = 50.0;          // Nominal line impedance [Ohm]
    double zLoadOhm = 55.0;       // Load termination [Ohm]
    double lossDbAtNyquist = 3.5; // Pre-layout channel loss [dB]
    double pexExtraCapFf = 180.0; // Post-layout PEX parasitic capacitance [fF]
    double pexExtraResOhm = 18.0; // Post-layout PEX wire/via resistance [Ohm]
    double crosstalkPct = 4.0;    // Coupled-line aggressor crosstalk [%]
    bool enablePostRc = true;     // true: Post-RC PEX, false: Post-C only
};

struct EyeMetrics {
    double uiPs = 250.0;
    double preEyeHeightMv = 0.0;
    double postEyeHeightMv = 0.0;
    double preEyeWidthPs = 0.0;
    double postEyeWidthPs = 0.0;
    double postTiePpPs = 0.0;
    double delayDeltaPs = 0.0;
    int preMaskHits = 0;
    int postMaskHits = 0;
    std::vector<double> timePs;
    std::vector<double> preWaveV;
    std::vector<double> postWaveV;
    std::vector<double> nextNoiseMv;
    std::vector<double> tdrOhm;
    std::vector<std::complex<double>> s11Trace;
    std::vector<double> s21DbTrace;
    std::vector<double> freqGhz;
};

// Pure SI / Eye / TDR / Smith computation (unit-testable)
EyeMetrics simulateSiChannelAndEye(const SiChannelParams& p);

class SiEyeAnalyzerWidget : public QWidget {
    Q_OBJECT
public:
    explicit SiEyeAnalyzerWidget(QWidget* parent = nullptr);

    void setParams(const SiChannelParams& p);
    void setTab(int tabIndex);  // 0=Eye Diagram, 1=Pre vs Post PEX, 2=TDR & Crosstalk, 3=Smith Chart
    const EyeMetrics& metrics() const { return m_; }
    QJsonObject stateJson() const;

signals:
    void stateChanged();

private:
    void recompute();

    SiChannelParams p_;
    EyeMetrics m_;
    bool overlayPrePost_ = true;

    QTabWidget* tabs_ = nullptr;
    QDoubleSpinBox* rateSpin_ = nullptr;
    QDoubleSpinBox* lossSpin_ = nullptr;
    QDoubleSpinBox* pexCapSpin_ = nullptr;
    QDoubleSpinBox* pexResSpin_ = nullptr;
    QDoubleSpinBox* xtalkSpin_ = nullptr;
    QDoubleSpinBox* zLoadSpin_ = nullptr;
    QCheckBox* postRcCheck_ = nullptr;
    QCheckBox* overlayCheck_ = nullptr;
    QLabel* summaryLabel_ = nullptr;

    QWidget* eyeCanvas_ = nullptr;
    QWidget* pexCanvas_ = nullptr;
    QWidget* tdrCanvas_ = nullptr;
    QWidget* smithCanvas_ = nullptr;
};

}  // namespace app
