#include "app/flow_gates.h"
#include "app/theme.h"

#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QLabel>
#include <QPlainTextEdit>
#include <QSplitter>
#include <QTableWidget>
#include <QVBoxLayout>

#include <cmath>

namespace app {

QString gateModeName(GateMode m) {
    switch (m) {
        case GateMode::Gating: return QStringLiteral("gating");
        case GateMode::Advisory: return QStringLiteral("advisory");
        case GateMode::Deferred: return QStringLiteral("deferred");
    }
    return QStringLiteral("gating");
}

QString gateVerdictName(GateVerdict v) {
    switch (v) {
        case GateVerdict::Pass: return QStringLiteral("pass");
        case GateVerdict::Warn: return QStringLiteral("warn");
        case GateVerdict::Fail: return QStringLiteral("fail");
        case GateVerdict::Waived: return QStringLiteral("waived");
        case GateVerdict::Deferred: return QStringLiteral("deferred");
    }
    return QStringLiteral("pass");
}

QList<GateEvaluation> evaluateGates(const QList<GateRule>& rules, const QMap<QString, double>& metrics) {
    QList<GateEvaluation> out;
    for (const GateRule& r : rules) {
        GateEvaluation e;
        e.metric = r.metric;
        e.limit = r.limit;
        e.mode = r.mode;
        if (!metrics.contains(r.metric)) {
            e.value = std::numeric_limits<double>::quiet_NaN();
            e.verdict = r.mode == GateMode::Deferred ? GateVerdict::Deferred
                      : r.mode == GateMode::Advisory ? GateVerdict::Warn : GateVerdict::Fail;
            e.note = QStringLiteral("missing metric");
            out.append(e);
            continue;
        }
        e.value = metrics.value(r.metric);
        const bool ok = std::isfinite(e.value) && (r.higherIsBetter ? (e.value >= r.limit) : (e.value <= r.limit));
        if (r.mode == GateMode::Deferred) {
            e.verdict = GateVerdict::Deferred;
            e.note = QStringLiteral("deferred");
        } else if (ok) {
            e.verdict = GateVerdict::Pass;
        } else if (r.waived && !r.waiverReason.trimmed().isEmpty()) {
            e.verdict = GateVerdict::Waived;
            e.note = r.waiverReason.trimmed();
        } else if (r.mode == GateMode::Advisory) {
            e.verdict = GateVerdict::Warn;
            e.note = QStringLiteral("advisory limit exceeded");
        } else {
            e.verdict = GateVerdict::Fail;
            e.note = QStringLiteral("gating limit exceeded");
        }
        out.append(e);
    }
    return out;
}

bool allGatingPass(const QList<GateEvaluation>& evals) {
    if (evals.isEmpty()) return false;  // nothing was checked
    for (const GateEvaluation& e : evals) {
        if (e.mode == GateMode::Gating && e.verdict == GateVerdict::Fail) return false;
    }
    return true;
}

QStringList diffConfigs(const QMap<QString, QString>& before, const QMap<QString, QString>& after) {
    QStringList out;
    for (auto it = before.constBegin(); it != before.constEnd(); ++it) {
        if (!after.contains(it.key())) out.append(QStringLiteral("- %1=%2").arg(it.key(), it.value()));
        else if (after.value(it.key()) != it.value()) out.append(QStringLiteral("~ %1: %2 -> %3").arg(it.key(), it.value(), after.value(it.key())));
    }
    for (auto it = after.constBegin(); it != after.constEnd(); ++it) {
        if (!before.contains(it.key())) out.append(QStringLiteral("+ %1=%2").arg(it.key(), it.value()));
    }
    return out;
}

QJsonObject StepProvenance::toJson() const {
    QJsonObject hashes, cfg;
    for (auto it = inputSha256.constBegin(); it != inputSha256.constEnd(); ++it) hashes.insert(it.key(), it.value());
    for (auto it = config.constBegin(); it != config.constEnd(); ++it) cfg.insert(it.key(), it.value());
    return QJsonObject{
        {"stepId", stepId}, {"toolName", toolName}, {"toolVersion", toolVersion},
        {"commandLine", commandLine}, {"inputSha256", hashes}, {"config", cfg},
        {"artifacts", QJsonArray::fromStringList(artifacts)},
        {"stdoutLog", stdoutLog}, {"stderrLog", stderrLog},
        {"runtimeSec", runtimeSec}, {"peakRamMb", peakRamMb},
    };
}

bool StepProvenance::fromJson(const QJsonObject& obj, StepProvenance* out, QString* error) {
    if (!out) return false;
    const QString id = obj.value("stepId").toString().trimmed();
    if (id.isEmpty()) {
        if (error) *error = QStringLiteral("stepId is required.");
        return false;
    }
    StepProvenance s;
    s.stepId = id;
    s.toolName = obj.value("toolName").toString();
    s.toolVersion = obj.value("toolVersion").toString();
    s.commandLine = obj.value("commandLine").toString();
    const QJsonObject hashes = obj.value("inputSha256").toObject();
    for (auto it = hashes.constBegin(); it != hashes.constEnd(); ++it) s.inputSha256.insert(it.key(), it.value().toString());
    const QJsonObject cfg = obj.value("config").toObject();
    for (auto it = cfg.constBegin(); it != cfg.constEnd(); ++it) s.config.insert(it.key(), it.value().toString());
    for (const QJsonValue& v : obj.value("artifacts").toArray()) s.artifacts.append(v.toString());
    s.stdoutLog = obj.value("stdoutLog").toString();
    s.stderrLog = obj.value("stderrLog").toString();
    s.runtimeSec = obj.value("runtimeSec").toDouble(0.0);
    s.peakRamMb = obj.value("peakRamMb").toDouble(0.0);
    *out = std::move(s);
    return true;
}

QJsonObject buildProvenanceBundle(const QList<GateEvaluation>& evals, const QList<StepProvenance>& steps) {
    QJsonArray gArr, sArr;
    for (const GateEvaluation& e : evals) {
        gArr.append(QJsonObject{
            {"metric", e.metric}, {"value", std::isfinite(e.value) ? QJsonValue(e.value) : QJsonValue::Null},
            {"limit", e.limit}, {"mode", gateModeName(e.mode)}, {"verdict", gateVerdictName(e.verdict)}, {"note", e.note},
        });
    }
    for (const StepProvenance& s : steps) sArr.append(s.toJson());
    return QJsonObject{
        {"schemaVersion", 1}, {"allGatingPass", allGatingPass(evals)},
        {"gates", gArr}, {"steps", sArr},
    };
}

FlowGatesWidget::FlowGatesWidget(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("Flow gates and provenance"));
    auto* root = new QVBoxLayout(this);
    summaryLabel_ = new QLabel(QStringLiteral("No flow gates loaded"), this);
    root->addWidget(summaryLabel_);

    auto* split = new QSplitter(Qt::Vertical, this);
    gatesTable_ = new QTableWidget(0, 6, split);
    gatesTable_->setHorizontalHeaderLabels({"Metric", "Value", "Limit", "Mode", "Verdict", "Note"});
    gatesTable_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    gatesTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);

    auto* bot = new QSplitter(Qt::Horizontal, split);
    stepsTable_ = new QTableWidget(0, 4, bot);
    stepsTable_->setHorizontalHeaderLabels({"Step", "Tool", "Runtime (s)", "RAM (MB)"});
    stepsTable_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    stepsTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
    stepsTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    provView_ = new QPlainTextEdit(bot);
    provView_->setReadOnly(true);
    provView_->setFont(QFont("Menlo"));
    root->addWidget(split, 1);

    connect(stepsTable_, &QTableWidget::currentCellChanged, this, [this](int r) { showStep(r); });
}

void FlowGatesWidget::setData(const QList<GateRule>& rules, const QMap<QString, double>& metrics,
                              const QList<StepProvenance>& steps, const QList<StepProvenance>& priorSteps) {
    evals_ = evaluateGates(rules, metrics);
    steps_ = steps;
    priorSteps_ = priorSteps;
    allPass_ = allGatingPass(evals_);
    const Theme& t = Theme::current();

    gatesTable_->setRowCount(evals_.size());
    for (int i = 0; i < evals_.size(); ++i) {
        const GateEvaluation& e = evals_[i];
        gatesTable_->setItem(i, 0, new QTableWidgetItem(e.metric));
        gatesTable_->setItem(i, 1, new QTableWidgetItem(std::isfinite(e.value) ? QString::number(e.value, 'g', 8) : QStringLiteral("missing")));
        gatesTable_->setItem(i, 2, new QTableWidgetItem(QString::number(e.limit, 'g', 8)));
        gatesTable_->setItem(i, 3, new QTableWidgetItem(gateModeName(e.mode)));
        auto* vItem = new QTableWidgetItem(gateVerdictName(e.verdict));
        vItem->setForeground(e.verdict == GateVerdict::Fail ? t.fail
                           : (e.verdict == GateVerdict::Warn || e.verdict == GateVerdict::Waived) ? t.warn
                           : e.verdict == GateVerdict::Pass ? t.pass : t.muted);
        gatesTable_->setItem(i, 4, vItem);
        gatesTable_->setItem(i, 5, new QTableWidgetItem(e.note));
    }

    stepsTable_->setRowCount(steps_.size());
    for (int i = 0; i < steps_.size(); ++i) {
        const StepProvenance& s = steps_[i];
        stepsTable_->setItem(i, 0, new QTableWidgetItem(s.stepId));
        stepsTable_->setItem(i, 1, new QTableWidgetItem(s.toolName + " " + s.toolVersion));
        stepsTable_->setItem(i, 2, new QTableWidgetItem(QString::number(s.runtimeSec, 'f', 2)));
        stepsTable_->setItem(i, 3, new QTableWidgetItem(s.peakRamMb > 0 ? QString::number(s.peakRamMb, 'f', 1) : QString()));
    }
    summaryLabel_->setText(allPass_ ? QStringLiteral("All gating checks PASS (%1 checks, %2 steps)").arg(evals_.size()).arg(steps_.size())
                                    : QStringLiteral("Gating check FAILED (%1 checks, %2 steps)").arg(evals_.size()).arg(steps_.size()));
    summaryLabel_->setStyleSheet(QStringLiteral("color: %1;").arg((allPass_ ? t.pass : t.fail).name()));
    if (!steps_.isEmpty()) { stepsTable_->setCurrentCell(0, 0); showStep(0); }
}

void FlowGatesWidget::showStep(int row) {
    if (row < 0 || row >= steps_.size()) { provView_->clear(); return; }
    const StepProvenance& s = steps_[row];
    QStringList lines;
    lines << QStringLiteral("Step: %1").arg(s.stepId);
    lines << QStringLiteral("Tool: %1 %2").arg(s.toolName, s.toolVersion);
    if (!s.commandLine.isEmpty()) lines << QStringLiteral("Command: %1").arg(s.commandLine);
    lines << QStringLiteral("Runtime: %1 s").arg(s.runtimeSec, 0, 'f', 2) + (s.peakRamMb > 0 ? QStringLiteral(" | Peak RAM: %1 MB").arg(s.peakRamMb, 0, 'f', 1) : QString());
    if (!s.inputSha256.isEmpty()) lines << QStringLiteral("\nInput SHA-256:");
    for (auto it = s.inputSha256.constBegin(); it != s.inputSha256.constEnd(); ++it) {
        lines << QStringLiteral("  %1  %2").arg(it.value(), it.key());
    }
    // Diff against matching prior step if present.
    for (const StepProvenance& p : priorSteps_) {
        if (p.stepId == s.stepId) {
            const QStringList diffs = diffConfigs(p.config, s.config);
            lines << QStringLiteral("\nConfig diff vs prior run:");
            lines << (diffs.isEmpty() ? QStringList{"  (no changes)"} : diffs);
            break;
        }
    }
    if (!s.artifacts.isEmpty()) lines << QStringLiteral("\nArtifacts:\n  ") + s.artifacts.join("\n  ");
    if (!s.stdoutLog.isEmpty()) lines << QStringLiteral("\nStdout:\n") + s.stdoutLog;
    if (!s.stderrLog.isEmpty()) lines << QStringLiteral("\nStderr:\n") + s.stderrLog;
    provView_->setPlainText(lines.join('\n'));
}

QJsonObject FlowGatesWidget::stateJson() const {
    return buildProvenanceBundle(evals_, steps_);
}

}  // namespace app
