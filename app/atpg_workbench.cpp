#include "app/atpg_workbench.h"
#include "app/theme.h"

#include <QDir>
#include <QFile>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QProcess>
#include <QPushButton>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QVBoxLayout>
#include <algorithm>

namespace app {

bool AtpgWorkbenchWidget::extractFaultsFromVerilog(const QString& verilogPath) {
    QFile f(verilogPath);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return false;
    const QString text = QString::fromUtf8(f.readAll());
    const QRegularExpression sigRe(QStringLiteral("\\b(?:input|output|inout|wire)\\s+(?:wire\\s+|reg\\s+|logic\\s+)?(?:\\[[^\\]]+\\]\\s+)?([A-Za-z_][A-Za-z0-9_$]*)"));
    const QSet<QString> kw = {"input", "output", "inout", "wire", "reg", "logic", "signed", "unsigned"};
    QSet<QString> seen;
    QList<FaultItem> out;
    auto it = sigRe.globalMatch(text);
    while (it.hasNext()) {
        const QString name = it.next().captured(1);
        if (name.isEmpty() || kw.contains(name) || seen.contains(name)) continue;
        seen.insert(name);
        out.append({name, QStringLiteral("sa0"), false});
        out.append({name, QStringLiteral("sa1"), false});
    }
    if (out.isEmpty()) return false;
    setFaults(out);
    return true;
}

bool AtpgWorkbenchWidget::runFaultSim(const QString& verilogPath, const QString& tbPath,
                                      const QString& dutInstance, int maxFaults) {
    const QString iverilog = QStandardPaths::findExecutable(QStringLiteral("iverilog"));
    const QString vvp = QStandardPaths::findExecutable(QStringLiteral("vvp"));
    if (iverilog.isEmpty() || vvp.isEmpty()) return false;
    if (faults_.isEmpty() && !extractFaultsFromVerilog(verilogPath)) return false;

    QTemporaryDir tmp;
    if (!tmp.isValid()) return false;
    const QString baseOut = tmp.filePath(QStringLiteral("base.vvp"));
    auto runCmd = [](const QString& exe, const QStringList& args, int timeoutMs = 15000) -> int {
        QProcess p;
        p.start(exe, args);
        if (!p.waitForFinished(timeoutMs)) { p.kill(); return -1; }
        return p.exitStatus() == QProcess::NormalExit ? p.exitCode() : -1;
    };
    // Fault-free golden run must exit 0.
    if (runCmd(iverilog, {QStringLiteral("-g2012"), QStringLiteral("-o"), baseOut, verilogPath, tbPath}) != 0) return false;
    if (runCmd(vvp, {baseOut}) != 0) return false;

    const int n = std::min(static_cast<int>(faults_.size()), std::max(1, maxFaults));
    for (int i = 0; i < n; ++i) {
        const QString val = (faults_[i].kind == QStringLiteral("sa1")) ? QStringLiteral("1'b1") : QStringLiteral("1'b0");
        const QString injPath = tmp.filePath(QStringLiteral("inj_%1.v").arg(i));
        QFile inj(injPath);
        if (!inj.open(QIODevice::WriteOnly | QIODevice::Text)) continue;
        inj.write(QStringLiteral("module __ov_fault_inj;\n  initial force %1.%2 = %3;\nendmodule\n")
                      .arg(dutInstance, faults_[i].site, val).toUtf8());
        inj.close();
        const QString simOut = tmp.filePath(QStringLiteral("f_%1.vvp").arg(i));
        if (runCmd(iverilog, {QStringLiteral("-g2012"), QStringLiteral("-o"), simOut, verilogPath, tbPath, injPath}) != 0) {
            faults_[i].detected = false;
            continue;
        }
        const int rc = runCmd(vvp, {simOut});
        // Non-zero exit code from self-checking TB means the injected fault caused an observable mismatch.
        faults_[i].detected = (rc != 0 && rc != -1);
    }
    setFaults(faults_);
    return true;
}

AtpgWorkbenchWidget::AtpgWorkbenchWidget(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("ATPG workbench"));
    auto* root = new QVBoxLayout(this);
    auto* bar = new QHBoxLayout();
    for (const char* stage : {"ATPG"}) {  // (dft_patterns: its patterns, simulated on the routed netlist)
        auto* btn = new QPushButton(QStringLiteral("Make Test Patterns…"), this);
        btn->setProperty("api", "ui_atpg_workbench");
        const QString s = QString::fromLatin1(stage).toLower().replace(' ', '_');
        connect(btn, &QPushButton::clicked, this, [this, s] { emit stageTriggered(s); });
        bar->addWidget(btn);
    }
    bar->addStretch(1);
    root->addLayout(bar);

    coverage_ = new QLabel(QStringLiteral("Coverage: 0.0%"), this);
    root->addWidget(coverage_);

    table_ = new QTableWidget(0, 3, this);
    table_->setHorizontalHeaderLabels({QStringLiteral("Site"), QStringLiteral("Kind"), QStringLiteral("Detected")});
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    root->addWidget(table_, 1);
}

void AtpgWorkbenchWidget::setFaults(const QList<FaultItem>& faults) {
    faults_ = faults;
    const Theme& t = Theme::current();
    table_->setRowCount(faults_.size());
    for (int i = 0; i < faults_.size(); ++i) {
        const auto& f = faults_[i];
        table_->setItem(i, 0, new QTableWidgetItem(f.site));
        table_->setItem(i, 1, new QTableWidgetItem(f.kind));
        auto* st = new QTableWidgetItem(f.detected ? QStringLiteral("DET") : QStringLiteral("UNDET"));
        st->setForeground(f.detected ? t.pass : t.fail);
        table_->setItem(i, 2, st);
    }
    coverage_->setText(QStringLiteral("Coverage: %1% (%2 faults)").arg(faultCoveragePct(), 0, 'f', 1).arg(faults_.size()));
}

double AtpgWorkbenchWidget::faultCoveragePct() const {
    if (faults_.isEmpty()) return 0.0;
    int det = 0;
    for (const auto& f : faults_) if (f.detected) ++det;
    return 100.0 * static_cast<double>(det) / static_cast<double>(faults_.size());
}

QJsonObject AtpgWorkbenchWidget::stateJson() const {
    return QJsonObject{{"faults", faults_.size()}, {"coveragePct", faultCoveragePct()}};
}

}  // namespace app
