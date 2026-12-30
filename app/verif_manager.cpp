#include "app/verif_manager.h"

#include <QFile>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QProcess>
#include <QRegularExpression>
#include <QTableWidget>
#include <QVBoxLayout>

namespace app {

VerifManagerWidget::VerifManagerWidget(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("Verification management cockpit"));
    auto* root = new QVBoxLayout(this);
    summary_ = new QLabel(QStringLiteral("0 sessions"), this);
    root->addWidget(summary_);
    table_ = new QTableWidget(0, 4, this);
    table_->setHorizontalHeaderLabels({QStringLiteral("Session"), QStringLiteral("Passed"), QStringLiteral("Failed"), QStringLiteral("Status")});
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    root->addWidget(table_, 1);
}

void VerifManagerWidget::setSessions(const QList<RegressionSession>& sessions) {
    sessions_ = sessions;
    table_->setRowCount(sessions_.size());
    for (int i = 0; i < sessions_.size(); ++i) {
        const auto& s = sessions_[i];
        table_->setItem(i, 0, new QTableWidgetItem(s.name));
        table_->setItem(i, 1, new QTableWidgetItem(QString::number(s.passed)));
        table_->setItem(i, 2, new QTableWidgetItem(QString::number(s.failed)));
        table_->setItem(i, 3, new QTableWidgetItem(s.status));
    }
    summary_->setText(QStringLiteral("%1 session(s), pass rate %2%").arg(sessions_.size()).arg(overallPassPct(), 0, 'f', 1));
}

bool VerifManagerWidget::savePlanJson(const QString& path) const {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) return false;
    QJsonArray arr;
    for (const auto& s : sessions_)
        arr.append(QJsonObject{{"name", s.name}, {"passed", s.passed}, {"failed", s.failed}, {"status", s.status}});
    f.write(QJsonDocument(arr).toJson(QJsonDocument::Indented));
    return true;
}

bool VerifManagerWidget::loadPlanJson(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return false;
    QJsonParseError err{};
    const auto doc = QJsonDocument::fromJson(f.readAll(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isArray()) return false;
    QList<RegressionSession> out;
    for (const auto& v : doc.array()) {
        const auto o = v.toObject();
        out.append({o.value(QStringLiteral("name")).toString(), o.value(QStringLiteral("passed")).toInt(),
                    o.value(QStringLiteral("failed")).toInt(), o.value(QStringLiteral("status")).toString()});
    }
    setSessions(out);
    return true;
}

bool VerifManagerWidget::runSession(const QString& name, const QString& program, const QStringList& args,
                                    const QString& workDir, int timeoutMs) {
    if (name.trimmed().isEmpty() || program.trimmed().isEmpty()) return false;
    QProcess proc;
    if (!workDir.isEmpty()) proc.setWorkingDirectory(workDir);
    proc.start(program, args);
    if (!proc.waitForStarted(3000)) return false;
    const bool finished = proc.waitForFinished(timeoutMs);
    if (!finished) proc.kill();
    const QString out = QString::fromUtf8(proc.readAllStandardOutput() + proc.readAllStandardError());
    int passed = 0, failed = 0;
    const QRegularExpression passRe(QStringLiteral("\\b(\\d+)\\s+tests?\\s+passed\\b|\\bPASS(?:ED)?\\b"),
                                    QRegularExpression::CaseInsensitiveOption);
    const QRegularExpression failRe(QStringLiteral("\\b(\\d+)\\s+tests?\\s+failed\\b|\\bFAIL(?:ED)?\\b"),
                                    QRegularExpression::CaseInsensitiveOption);
    auto pi = passRe.globalMatch(out);
    while (pi.hasNext()) {
        const auto m = pi.next();
        passed += m.captured(1).isEmpty() ? 1 : m.captured(1).toInt();
    }
    auto fi = failRe.globalMatch(out);
    while (fi.hasNext()) {
        const auto m = fi.next();
        failed += m.captured(1).isEmpty() ? 1 : m.captured(1).toInt();
    }
    if (passed == 0 && failed == 0) {
        if (finished && proc.exitCode() == 0) passed = 1;
        else failed = 1;
    }
    const QString status = (!finished) ? QStringLiteral("TIMEOUT")
                         : (proc.exitCode() == 0 && failed == 0) ? QStringLiteral("PASS")
                         : QStringLiteral("FAIL");
    auto next = sessions_;
    next.append({name, passed, failed, status});
    setSessions(next);
    return finished && proc.exitCode() == 0;
}

double VerifManagerWidget::overallPassPct() const {
    int p = 0, t = 0;
    for (const auto& s : sessions_) { p += s.passed; t += s.passed + s.failed; }
    return t == 0 ? 0.0 : 100.0 * static_cast<double>(p) / static_cast<double>(t);
}

QJsonObject VerifManagerWidget::stateJson() const {
    return QJsonObject{{"sessions", sessions_.size()}, {"passPct", overallPassPct()}};
}

}  // namespace app
