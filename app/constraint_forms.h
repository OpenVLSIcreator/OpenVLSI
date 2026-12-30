#pragma once
// SDC timing constraint model, strict fail-closed validator, Tcl-quoted SDC emitter, versioned JSON round-trip,
// live timing-waveform preview widget, and form dialog (P1 gap F1).
#include "app/theme.h"

#include <QDialog>
#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QWidget>

#include <vector>

class QCheckBox;
class QComboBox;
class QDialogButtonBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QStackedWidget;

namespace app {

constexpr int kConstraintSchemaVersion = 1;

enum class ConstraintKind {
    CreateClock,
    GeneratedClock,
    InputDelay,
    OutputDelay,
    FalsePath,
    MulticyclePath,
    MaxDelay,
    MinDelay,
    ClockGroups,
    ClockUncertainty,
};

enum class ClockEdge {
    Rise,
    Fall,
};

enum class DelayBound {
    Both,
    Max,
    Min,
};

enum class PathObjectKind {
    Ports,
    Pins,
    Clocks,
    Cells,
    Nets,
};

enum class ClockGroupRelation {
    Asynchronous,
    LogicallyExclusive,
    PhysicallyExclusive,
};

enum class MulticycleEdge {
    Default,
    Start,
    End,
};

const std::vector<ConstraintKind>& allConstraintKinds();
QString constraintKindName(ConstraintKind kind);   // "create_clock", ...
QString constraintKindLabel(ConstraintKind kind);  // "Clock", ...
QString constraintKindSummary(ConstraintKind kind);
bool parseConstraintKind(const QString& text, ConstraintKind* out);

QString clockEdgeName(ClockEdge edge);
bool parseClockEdge(const QString& text, ClockEdge* out);

QString delayBoundName(DelayBound bound);
bool parseDelayBound(const QString& text, DelayBound* out);

QString pathObjectKindName(PathObjectKind kind);
QString pathObjectKindLabel(PathObjectKind kind);
QString pathObjectGetter(PathObjectKind kind);  // "get_ports", "get_pins", ...
bool parsePathObjectKind(const QString& text, PathObjectKind* out);

QString clockGroupRelationName(ClockGroupRelation rel);
QString clockGroupRelationLabel(ClockGroupRelation rel);
QString clockGroupRelationFlag(ClockGroupRelation rel);  // "-asynchronous", ...
bool parseClockGroupRelation(const QString& text, ClockGroupRelation* out);

QString multicycleEdgeName(MulticycleEdge edge);
bool parseMulticycleEdge(const QString& text, MulticycleEdge* out);

// Single validated SDC constraint record.
// ponytail: virtual clocks (no ports), set_clock_latency, and set_disable_timing are left for a follow-on slice
// without changing the schema version 1 envelope.
struct TimingConstraint {
    ConstraintKind kind = ConstraintKind::CreateClock;

    // CreateClock, GeneratedClock, optional on ClockGroups
    QString name;

    // CreateClock (ports), GeneratedClock (target pins/ports), InputDelay/OutputDelay (ports)
    QStringList ports;

    // CreateClock
    double period = 10.0;
    bool useWaveform = false;
    double riseEdge = 0.0;
    double fallEdge = 5.0;

    // GeneratedClock
    QString sourcePin;
    PathObjectKind sourceKind = PathObjectKind::Pins;
    PathObjectKind targetKind = PathObjectKind::Pins;
    QString masterClock;
    bool hasDivideBy = false;
    int divideBy = 2;
    bool hasMultiplyBy = false;
    int multiplyBy = 1;
    bool invert = false;

    // InputDelay, OutputDelay
    QString clock;
    ClockEdge clockEdge = ClockEdge::Rise;
    DelayBound delayBound = DelayBound::Both;
    bool addDelay = false;

    // Shared delay value: InputDelay, OutputDelay, MaxDelay, MinDelay
    double delay = 0.0;

    // FalsePath, MulticyclePath, MaxDelay, MinDelay, and inter-clock ClockUncertainty
    QStringList from;
    PathObjectKind fromKind = PathObjectKind::Clocks;
    QStringList through;
    PathObjectKind throughKind = PathObjectKind::Pins;
    QStringList to;
    PathObjectKind toKind = PathObjectKind::Clocks;

    // MulticyclePath
    bool hasSetupCycles = false;
    int setupCycles = 2;
    bool hasHoldCycles = false;
    int holdCycles = 1;
    MulticycleEdge referenceEdge = MulticycleEdge::Default;

    // MaxDelay, MinDelay
    bool ignoreClockLatency = false;

    // ClockGroups
    ClockGroupRelation groupRelation = ClockGroupRelation::Asynchronous;
    QList<QStringList> clockGroups;
    bool allowPaths = false;

    // ClockUncertainty
    bool interClock = false;
    QStringList clocks;
    bool hasSetupUncertainty = false;
    double setupUncertainty = 0.0;
    bool hasHoldUncertainty = false;
    double holdUncertainty = 0.0;

    // Fails closed with a plain-word error message on any missing, negative/non-positive, reversed, or non-finite value.
    bool validate(QString* error = nullptr) const;
    // Emits valid OpenSTA/SDC Tcl line(s) using lossless Tcl quoting (reusing ActionEcho::formatTclString).
    // Returns empty string and sets *error when validation fails.
    QString toSdc(QString* error = nullptr) const;
    // Strict schema-versioned JSON serialization (only includes keys valid for `kind`).
    QJsonObject toJson(QString* error = nullptr) const;
    // Strict schema-versioned JSON parser (version == 1, unknown keys and wrong types refused, leaves *out untouched on error).
    static bool fromJson(const QJsonObject& obj, TimingConstraint* out, QString* error = nullptr);

    static TimingConstraint makeDefault(ConstraintKind kind);

    bool operator==(const TimingConstraint& other) const;
    bool operator!=(const TimingConstraint& other) const { return !(*this == other); }
};

// Live QPainter timing-waveform preview rendered directly from a TimingConstraint.
// Theme-aware via Theme::current() and repaints automatically when Theme::notifier() fires.
class ConstraintWaveformWidget : public QWidget {
    Q_OBJECT
public:
    explicit ConstraintWaveformWidget(QWidget* parent = nullptr);

    void setConstraint(const TimingConstraint& constraint);
    const TimingConstraint& constraint() const { return constraint_; }

    // Reference clock period used when drawing non-clock constraints (must be finite and > 0).
    void setReferencePeriod(double period);
    double referencePeriod() const { return referencePeriod_; }

    QSize sizeHint() const override { return {580, 224}; }
    QSize minimumSizeHint() const override { return {340, 172}; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    TimingConstraint constraint_;
    double referencePeriod_ = 10.0;
    bool valid_ = false;
    QString error_;
};

// Interactive dialog with kind selector, live waveform picture, context-sensitive fields,
// validation banner (disabling OK when invalid), and live copyable SDC preview.
class ConstraintFormDialog : public QDialog {
    Q_OBJECT
public:
    explicit ConstraintFormDialog(QWidget* parent = nullptr);
    explicit ConstraintFormDialog(const TimingConstraint& initial, QWidget* parent = nullptr);

    void setConstraint(const TimingConstraint& constraint);
    TimingConstraint constraint() const;

    void setKind(ConstraintKind kind);
    ConstraintKind kind() const;

    void setReferencePeriod(double period);

    bool isValid() const { return valid_; }
    QString validationError() const { return error_; }
    QString sdcPreview() const;
    bool copySdc();

    ConstraintWaveformWidget* waveformWidget() const { return waveform_; }
    QComboBox* kindSelector() const { return kindBox_; }
    QPushButton* okButton() const;
    QPushButton* copySdcButton() const { return copyButton_; }
    QLabel* validationBanner() const { return errorBanner_; }
    QPlainTextEdit* sdcPreviewEdit() const { return sdcPreview_; }

    void accept() override;

signals:
    void constraintChanged(const app::TimingConstraint& constraint, bool valid);

private:
    void buildUi();
    void buildPages();
    void loadIntoPage(const TimingConstraint& c);
    TimingConstraint buildFromUi(QString* parseError) const;
    void refresh();

    QComboBox* kindBox_ = nullptr;
    QLabel* kindSummary_ = nullptr;
    ConstraintWaveformWidget* waveform_ = nullptr;
    QStackedWidget* pages_ = nullptr;
    QLabel* errorBanner_ = nullptr;
    QPlainTextEdit* sdcPreview_ = nullptr;
    QPushButton* copyButton_ = nullptr;
    QDialogButtonBox* buttons_ = nullptr;

    // Page 0: CreateClock
    QLineEdit* ccName_ = nullptr;
    QLineEdit* ccPorts_ = nullptr;
    QLineEdit* ccPeriod_ = nullptr;
    QCheckBox* ccUseWave_ = nullptr;
    QLineEdit* ccRise_ = nullptr;
    QLineEdit* ccFall_ = nullptr;

    // Page 1: GeneratedClock
    QLineEdit* gcName_ = nullptr;
    QComboBox* gcSourceKind_ = nullptr;
    QLineEdit* gcSource_ = nullptr;
    QComboBox* gcTargetKind_ = nullptr;
    QLineEdit* gcTargets_ = nullptr;
    QLineEdit* gcMaster_ = nullptr;
    QCheckBox* gcUseDiv_ = nullptr;
    QLineEdit* gcDiv_ = nullptr;
    QCheckBox* gcUseMul_ = nullptr;
    QLineEdit* gcMul_ = nullptr;
    QCheckBox* gcInvert_ = nullptr;

    // Page 2: InputDelay
    QLineEdit* idClock_ = nullptr;
    QLineEdit* idPorts_ = nullptr;
    QLineEdit* idDelay_ = nullptr;
    QComboBox* idBound_ = nullptr;
    QComboBox* idEdge_ = nullptr;
    QCheckBox* idAddDelay_ = nullptr;

    // Page 3: OutputDelay
    QLineEdit* odClock_ = nullptr;
    QLineEdit* odPorts_ = nullptr;
    QLineEdit* odDelay_ = nullptr;
    QComboBox* odBound_ = nullptr;
    QComboBox* odEdge_ = nullptr;
    QCheckBox* odAddDelay_ = nullptr;

    // Page 4: FalsePath
    QComboBox* fpFromKind_ = nullptr;
    QLineEdit* fpFrom_ = nullptr;
    QComboBox* fpThroughKind_ = nullptr;
    QLineEdit* fpThrough_ = nullptr;
    QComboBox* fpToKind_ = nullptr;
    QLineEdit* fpTo_ = nullptr;

    // Page 5: MulticyclePath
    QCheckBox* mcUseSetup_ = nullptr;
    QLineEdit* mcSetup_ = nullptr;
    QCheckBox* mcUseHold_ = nullptr;
    QLineEdit* mcHold_ = nullptr;
    QComboBox* mcRefEdge_ = nullptr;
    QComboBox* mcFromKind_ = nullptr;
    QLineEdit* mcFrom_ = nullptr;
    QComboBox* mcThroughKind_ = nullptr;
    QLineEdit* mcThrough_ = nullptr;
    QComboBox* mcToKind_ = nullptr;
    QLineEdit* mcTo_ = nullptr;

    // Page 6: MaxDelay
    QLineEdit* maxDelay_ = nullptr;
    QCheckBox* maxIgnoreLat_ = nullptr;
    QComboBox* maxFromKind_ = nullptr;
    QLineEdit* maxFrom_ = nullptr;
    QComboBox* maxThroughKind_ = nullptr;
    QLineEdit* maxThrough_ = nullptr;
    QComboBox* maxToKind_ = nullptr;
    QLineEdit* maxTo_ = nullptr;

    // Page 7: MinDelay
    QLineEdit* minDelay_ = nullptr;
    QCheckBox* minIgnoreLat_ = nullptr;
    QComboBox* minFromKind_ = nullptr;
    QLineEdit* minFrom_ = nullptr;
    QComboBox* minThroughKind_ = nullptr;
    QLineEdit* minThrough_ = nullptr;
    QComboBox* minToKind_ = nullptr;
    QLineEdit* minTo_ = nullptr;

    // Page 8: ClockGroups
    QLineEdit* cgName_ = nullptr;
    QComboBox* cgRelation_ = nullptr;
    QCheckBox* cgAllowPaths_ = nullptr;
    QPlainTextEdit* cgGroups_ = nullptr;

    // Page 9: ClockUncertainty
    QCheckBox* cuInterClock_ = nullptr;
    QLineEdit* cuClocks_ = nullptr;
    QLineEdit* cuFrom_ = nullptr;
    QLineEdit* cuTo_ = nullptr;
    QCheckBox* cuUseSetup_ = nullptr;
    QLineEdit* cuSetup_ = nullptr;
    QCheckBox* cuUseHold_ = nullptr;
    QLineEdit* cuHold_ = nullptr;

    bool updating_ = false;
    bool valid_ = false;
    QString error_;
    TimingConstraint current_;
};

}  // namespace app
