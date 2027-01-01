#pragma once
// Flow Gate/Checker table and step provenance browser (P2 gap C18):
// declarative pass/warn/fail thresholds (gating, advisory, deferred) with waiver reasons, plus per-step provenance
// (input SHA-256 hashes, tool versions, exact command, config diff vs prior run, logs, artifacts, runtime/RAM,
// reproducible bundle JSON export).
#include <QJsonObject>
#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>
#include <QWidget>

class QLabel;
class QPlainTextEdit;
class QSplitter;
class QTableWidget;

namespace app {

enum class GateMode { Gating, Advisory, Deferred };
enum class GateVerdict { Pass, Warn, Fail, Waived, Deferred };

struct GateRule {
    QString metric;          // e.g. "drc_errors", "wns_ns", "antenna_violations"
    double limit = 0.0;
    bool higherIsBetter = false;
    GateMode mode = GateMode::Gating;
    bool waived = false;
    QString waiverReason;
};

struct GateEvaluation {
    QString metric;
    double value = 0.0;
    double limit = 0.0;
    GateMode mode = GateMode::Gating;
    GateVerdict verdict = GateVerdict::Pass;
    QString note;
};

struct StepProvenance {
    QString stepId;
    QString toolName;
    QString toolVersion;
    QString commandLine;
    QMap<QString, QString> inputSha256;   // path -> sha256 hex
    QMap<QString, QString> config;        // key -> value
    QStringList artifacts;
    QString stdoutLog;
    QString stderrLog;
    double runtimeSec = 0.0;
    double peakRamMb = 0.0;

    QJsonObject toJson() const;
    static bool fromJson(const QJsonObject& obj, StepProvenance* out, QString* error = nullptr);
};

QString gateModeName(GateMode m);
QString gateVerdictName(GateVerdict v);
QList<GateEvaluation> evaluateGates(const QList<GateRule>& rules, const QMap<QString, double>& metrics);
bool allGatingPass(const QList<GateEvaluation>& evals);
QStringList diffConfigs(const QMap<QString, QString>& before, const QMap<QString, QString>& after);
QJsonObject buildProvenanceBundle(const QList<GateEvaluation>& evals, const QList<StepProvenance>& steps);

class FlowGatesWidget : public QWidget {
    Q_OBJECT
public:
    explicit FlowGatesWidget(QWidget* parent = nullptr);

    void setData(const QList<GateRule>& rules, const QMap<QString, double>& metrics,
                 const QList<StepProvenance>& steps, const QList<StepProvenance>& priorSteps = {});
    bool allPassing() const { return allPass_; }
    QTableWidget* gatesTable() const { return gatesTable_; }
    QTableWidget* stepsTable() const { return stepsTable_; }
    QPlainTextEdit* provenanceView() const { return provView_; }
    QJsonObject stateJson() const;

    QSize sizeHint() const override { return {980, 620}; }

private:
    void showStep(int row);

    QList<GateEvaluation> evals_;
    QList<StepProvenance> steps_;
    QList<StepProvenance> priorSteps_;
    bool allPass_ = false;

    QLabel* summaryLabel_ = nullptr;
    QTableWidget* gatesTable_ = nullptr;
    QTableWidget* stepsTable_ = nullptr;
    QPlainTextEdit* provView_ = nullptr;
};

}  // namespace app
