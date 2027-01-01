#pragma once
// Signal Integrity Eye Diagram, Pre- vs Post-Layout PEX Same-Axis Overlay,
// TDR Impedance / NEXT-FEXT Crosstalk, and Interactive Smith Chart Analyzer.
#include "sim/channel_eye.h"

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

using sim::EyeMetrics;
using sim::SiChannelParams;
using sim::simulateSiChannelAndEye;

// Real design-flow loaders (unit-testable)
bool parseTouchstoneS2pFull(const QString& path,
                            std::vector<double>& freqGhz,
                            std::vector<std::complex<double>>& s11,
                            std::vector<double>& s21Db,
                            double& refOhm,
                            QString* errorOut = nullptr);
bool computeEyeFromSpiceRaw(const QString& preRawPath,
                            const QString& postRawPath,
                            const QString& signalName,
                            double bitRateGbps,
                            EyeMetrics& outMetrics,
                            QString* matchedSignal = nullptr,
                            QString* errorOut = nullptr);

class SiEyeAnalyzerWidget : public QWidget {
    Q_OBJECT
public:
    explicit SiEyeAnalyzerWidget(QWidget* parent = nullptr);

    void setParams(const SiChannelParams& p);
    void setTab(int tabIndex);  // 0=Eye Diagram, 1=Pre vs Post PEX, 2=TDR & Crosstalk, 3=Smith Chart
    bool loadTouchstoneS2p(const QString& path, QString* errorOut = nullptr);
    bool loadSpiceRawWaveforms(const QString& preRawPath,
                               const QString& postRawPath,
                               const QString& signalName = {},
                               QString* errorOut = nullptr);
    void applyExtractedParasitics(double capFf, double resOhm, double crosstalkPct, const QString& sourceLabel);
    void resetAnalytical();
    const EyeMetrics& metrics() const { return m_; }
    QJsonObject stateJson() const;

signals:
    void stateChanged();

private:
    void recompute();

    SiChannelParams p_;
    EyeMetrics m_;
    bool overlayPrePost_ = true;
    QString dataSource_ = QStringLiteral("Analytical Channel Model");
    bool hasTouchstone_ = false;
    bool hasRawWaveforms_ = false;
    std::vector<double> tsFreqGhz_;
    std::vector<std::complex<double>> tsS11_;
    std::vector<double> tsS21Db_;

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
