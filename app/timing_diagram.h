#pragma once
// Live timing diagram illustrations (P1 gap T8): structured constraint-driven TimingDiagramSpec
// (lanes, regions, arrows, schema v1 JSON round-trip, strict fail-closed validation, clock generator,
// and ready-made setup/hold/multicycle/false-path/IO-delay builders), a theme-aware QPainter widget
// with hover tooltips and auto time-scale ticks, and dependency-free SVG/PNG exporters.
#include "app/theme.h"

#include <QColor>
#include <QImage>
#include <QJsonObject>
#include <QList>
#include <QPointF>
#include <QRectF>
#include <QSize>
#include <QString>
#include <QWidget>

#include <optional>

namespace app {

enum class SignalKind { Clock, Bit, Bus, ValidWindow };
enum class TimingRole { Setup, Hold, Delay, Slack, Uncertainty, Multicycle };

QString signalKindName(SignalKind kind);
bool parseSignalKind(const QString& text, SignalKind* out);

QString timingRoleName(TimingRole role);
QString timingRoleLabel(TimingRole role);
bool parseTimingRole(const QString& text, TimingRole* out);

QColor timingRoleColor(TimingRole role,
                       std::optional<bool> pass = std::nullopt,
                       const Theme& theme = Theme::current());

struct SignalTransition {
    double timeNs = 0.0;
    QString value;
};

struct SignalLane {
    QString name;
    SignalKind kind = SignalKind::Bit;
    QList<SignalTransition> transitions;
};

struct TimingRegion {
    QString lane;
    double startNs = 0.0;
    double endNs = 0.0;
    QString label;
    TimingRole role = TimingRole::Setup;
};

struct TimingArrow {
    QString fromLane;
    double fromTimeNs = 0.0;
    QString toLane;
    double toTimeNs = 0.0;
    QString label;
    TimingRole role = TimingRole::Delay;
    std::optional<bool> pass;
};

struct TimingDiagramSpec {
    static constexpr int kSchemaVersion = 1;

    int version = kSchemaVersion;
    QString title;
    QString equation;
    std::optional<double> durationNs;
    QList<SignalLane> lanes;
    QList<TimingRegion> regions;
    QList<TimingArrow> arrows;

    bool validate(QString* error = nullptr) const;
    double effectiveDurationNs() const;
    int findLane(const QString& name) const;

    QJsonObject toJson() const;
    static bool fromJson(const QJsonObject& obj, TimingDiagramSpec* out, QString* error = nullptr);
};

// Shorthand clock waveform generator: phaseNs is the first rising edge (or falling edge when startHigh is true).
// Fails closed on non-positive period/duration, dutyCycle outside (0, 1), negative phase, non-finite inputs, or > 500 cycles.
QList<SignalTransition> makeClockTransitions(double periodNs,
                                             double durationNs,
                                             double dutyCycle = 0.5,
                                             double phaseNs = 0.0,
                                             bool startHigh = false,
                                             QString* error = nullptr,
                                             bool* ok = nullptr);

// Ready-made constraint-driven timing diagram builders (each returns a validated spec or std::nullopt with *error).
struct SetupDiagramParams {
    QString launchClockName = "clk_launch";
    QString captureClockName = "clk_capture";
    QString dataName = "data (Q->D)";
    double periodNs = 10.0;
    double dutyCycle = 0.5;
    double launchPhaseNs = 0.0;
    double capturePhaseNs = 0.0;
    double launchClkDelayNs = 0.5;
    double captureClkDelayNs = 0.5;
    double dataDelayNs = 6.2;
    double setupTimeNs = 0.8;
    double uncertaintyNs = 0.3;
};

struct HoldDiagramParams {
    QString launchClockName = "clk_launch";
    QString captureClockName = "clk_capture";
    QString dataName = "data (Q->D)";
    double periodNs = 10.0;
    double dutyCycle = 0.5;
    double launchPhaseNs = 0.0;
    double capturePhaseNs = 0.0;
    double launchClkDelayNs = 0.4;
    double captureClkDelayNs = 0.5;
    double dataDelayNs = 0.9;
    double holdTimeNs = 0.3;
    double uncertaintyNs = 0.2;
};

struct MulticycleDiagramParams {
    QString launchClockName = "clk_launch";
    QString captureClockName = "clk_capture";
    QString dataName = "data (Q->D)";
    double periodNs = 5.0;
    double dutyCycle = 0.5;
    int setupCycles = 2;
    int holdCycles = 1;
    double dataDelayNs = 7.4;
    double setupTimeNs = 0.5;
    double holdTimeNs = 0.2;
    double uncertaintyNs = 0.2;
};

struct FalsePathDiagramParams {
    QString fromClockName = "src_clk";
    QString toClockName = "dst_clk";
    QString dataName = "async_data";
    double fromPeriodNs = 10.0;
    double toPeriodNs = 7.0;
    double toPhaseNs = 2.0;
    double dataDelayNs = 4.5;
    QString reason = "asynchronous clock crossing";
};

struct InputOutputDelayDiagramParams {
    QString clockName = "clk";
    QString inputPortName = "in_port";
    QString outputPortName = "out_port";
    double periodNs = 10.0;
    double dutyCycle = 0.5;
    double inputDelayMinNs = 0.5;
    double inputDelayMaxNs = 2.5;
    double inToRegDelayNs = 4.0;
    double regToOutDelayNs = 5.0;
    double outputDelayMaxNs = 2.0;
};

std::optional<TimingDiagramSpec> makeSetupDiagram(const SetupDiagramParams& params = {}, QString* error = nullptr);
std::optional<TimingDiagramSpec> makeHoldDiagram(const HoldDiagramParams& params = {}, QString* error = nullptr);
std::optional<TimingDiagramSpec> makeMulticycleDiagram(const MulticycleDiagramParams& params = {}, QString* error = nullptr);
std::optional<TimingDiagramSpec> makeFalsePathDiagram(const FalsePathDiagramParams& params = {}, QString* error = nullptr);
std::optional<TimingDiagramSpec> makeInputOutputDelayDiagram(const InputOutputDelayDiagramParams& params = {}, QString* error = nullptr);

// Pure rendering/export helpers sharing the exact same layout engine as TimingDiagramWidget.
QImage renderTimingDiagram(const TimingDiagramSpec& spec,
                           const QSize& size,
                           const Theme& theme = Theme::current(),
                           QString* error = nullptr);

QString timingDiagramToSvg(const TimingDiagramSpec& spec,
                           const QSize& size,
                           const Theme& theme = Theme::current(),
                           QString* error = nullptr);

bool exportTimingDiagramSvg(const TimingDiagramSpec& spec,
                            const QString& path,
                            const QSize& size,
                            const Theme& theme = Theme::current(),
                            QString* error = nullptr);

bool exportTimingDiagramPng(const TimingDiagramSpec& spec,
                            const QString& path,
                            const QSize& size,
                            const Theme& theme = Theme::current(),
                            QString* error = nullptr);

struct TimingHit {
    enum class Kind { None, Arrow, Region };
    Kind kind = Kind::None;
    int index = -1;
    QString tooltip;
};

class TimingDiagramWidget : public QWidget {
    Q_OBJECT
public:
    explicit TimingDiagramWidget(QWidget* parent = nullptr);

    bool setSpec(const TimingDiagramSpec& spec, QString* error = nullptr);
    void clear();
    bool hasSpec() const { return hasSpec_; }
    const TimingDiagramSpec& spec() const { return spec_; }
    QString lastError() const { return lastError_; }

    TimingHit hitTest(const QPointF& pos) const;
    QString tooltipAt(const QPointF& pos) const;

    QImage renderToImage(const QSize& size = {}) const;
    bool exportSvg(const QString& path, const QSize& size = {}, QString* error = nullptr) const;
    bool exportPng(const QString& path, const QSize& size = {}, QString* error = nullptr) const;

    QSize sizeHint() const override { return {760, 320}; }
    QSize minimumSizeHint() const override { return {320, 180}; }

protected:
    bool event(QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    QSize resolveExportSize(const QSize& requested, QString* error) const;

    TimingDiagramSpec spec_;
    bool hasSpec_ = false;
    QString lastError_;
    TimingHit hovered_;
};

}  // namespace app
