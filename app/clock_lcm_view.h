#pragma once
// Cross-domain clock relationship view on a shared LCM time axis (P1 gap T13).
// Reuses ClockGraphModel::computeDomainRatio() (T4) to align interacting synchronous/generated clocks onto a common
// base period and explicitly flags asynchronous/irrational pairs with worst-case phase drift markers.
#include "app/clock_graph.h"

#include <QColor>
#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QWidget>

class QCheckBox;
class QComboBox;
class QLabel;
class QPushButton;

namespace app {

struct ClockWaveformSpec {
    QString domain;
    double period_ns = 10.0;
    double phaseOffset_ns = 0.0;
    double dutyCycle = 0.5;   // (0, 1)
    double latency_ns = 0.0;  // source/insertion latency
    QColor color;
};

struct ClosestLaunchCapture {
    bool valid = false;
    double launch_ns = 0.0;
    double capture_ns = 0.0;
    double setupWindow_ns = 0.0;  // capture_ns - launch_ns (> 0)
    double holdMargin_ns = 0.0;
    QString summary;
};

// Computes exact rising-edge alignment and tightest positive launch->capture setup window across the shared LCM span.
ClosestLaunchCapture analyzeClockAlignment(const ClockWaveformSpec& launch,
                                           const ClockWaveformSpec& capture,
                                           double span_ns,
                                           double minEdgeGap_ns = 1e-6);

class ClockLcmCanvas : public QWidget {
    Q_OBJECT
public:
    explicit ClockLcmCanvas(QWidget* parent = nullptr);

    void setModel(const ClockGraphModel* model);
    void setDomainPair(const QString& domainA, const QString& domainB);
    void setCustomPair(const ClockWaveformSpec& a, const ClockWaveformSpec& b,
                       ClockRelation relation = ClockRelation::Unknown);
    void setShowLatency(bool show);
    bool showLatency() const { return showLatency_; }

    ClockDomainRatio ratio() const { return ratio_; }
    ClosestLaunchCapture alignment() const { return alignment_; }
    double spanNs() const { return span_ns_; }

    bool exportSvg(QString* out, QString* error = nullptr) const;
    bool saveSvgFile(const QString& path, QString* error = nullptr) const;

    QSize sizeHint() const override { return {760, 280}; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    void recompute();
    QVector<double> risingEdges(const ClockWaveformSpec& spec, double span) const;

    const ClockGraphModel* model_ = nullptr;
    ClockWaveformSpec a_;
    ClockWaveformSpec b_;
    ClockRelation relation_ = ClockRelation::Unknown;
    ClockDomainRatio ratio_;
    ClosestLaunchCapture alignment_;
    double span_ns_ = 40.0;
    bool showLatency_ = true;
};

class ClockLcmView : public QWidget {
    Q_OBJECT
public:
    explicit ClockLcmView(QWidget* parent = nullptr);

    void setModel(const ClockGraphModel* model);
    void selectPair(const QString& domainA, const QString& domainB);
    void setShowLatency(bool show);

    ClockLcmCanvas* canvas() const { return canvas_; }
    QComboBox* launchCombo() const { return launchCombo_; }
    QComboBox* captureCombo() const { return captureCombo_; }
    QLabel* summaryLabel() const { return summary_; }
    QJsonObject stateJson() const;

    QSize sizeHint() const override { return {820, 360}; }

private:
    void populateCombos();
    void updateSummary();

    const ClockGraphModel* model_ = nullptr;
    bool quiet_ = false;
    QComboBox* launchCombo_ = nullptr;
    QComboBox* captureCombo_ = nullptr;
    QCheckBox* latencyCheck_ = nullptr;
    QPushButton* exportBtn_ = nullptr;
    ClockLcmCanvas* canvas_ = nullptr;
    QLabel* summary_ = nullptr;
};

}  // namespace app
