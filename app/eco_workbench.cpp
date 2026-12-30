#include "app/eco_workbench.h"
#include "app/theme.h"

#include <QFile>
#include <QHeaderView>
#include <QLabel>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>
#include <QTableWidget>
#include <QVBoxLayout>

namespace app {

namespace {
QStringList extractNetlistSymbols(const QString& text, bool isVerilog) {
    QStringList out;
    const QRegularExpression vMod(QStringLiteral("^\\s*module\\s+([A-Za-z_][A-Za-z0-9_$]*)"));
    const QRegularExpression vInst(QStringLiteral("^\\s*([A-Za-z_][A-Za-z0-9_$]*)\\s+([A-Za-z_][A-Za-z0-9_$]*)\\s*\\("));
    const QSet<QString> vKw = {"module", "endmodule", "if", "else", "for", "while", "case", "always", "assign", "function", "task"};
    for (const QString& raw : text.split(QLatin1Char('\n'))) {
        const QString line = raw.trimmed();
        if (line.isEmpty() || line.startsWith(QStringLiteral("//")) || line.startsWith(QLatin1Char('*'))) continue;
        if (isVerilog) {
            if (auto m = vMod.match(line); m.hasMatch()) out.append(QStringLiteral("module:") + m.captured(1));
            else if (auto mi = vInst.match(line); mi.hasMatch() && !vKw.contains(mi.captured(1)))
                out.append(mi.captured(1) + QLatin1Char(':') + mi.captured(2));
        } else {
            if (line.startsWith(QLatin1Char('.'))) continue;
            const QStringList tok = line.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
            if (tok.size() >= 3) out.append(tok[0].toUpper() + QLatin1Char(':') + tok[1]);
        }
    }
    return out;
}
}  // namespace

bool EcoWorkbenchWidget::compareFiles(const QString& origPath, const QString& modPath) {
    QFile fa(origPath), fb(modPath);
    if (!fa.open(QIODevice::ReadOnly | QIODevice::Text) || !fb.open(QIODevice::ReadOnly | QIODevice::Text)) return false;
    const bool isV = origPath.endsWith(QStringLiteral(".v"), Qt::CaseInsensitive) ||
                     origPath.endsWith(QStringLiteral(".sv"), Qt::CaseInsensitive);
    compare(extractNetlistSymbols(QString::fromUtf8(fa.readAll()), isV),
            extractNetlistSymbols(QString::fromUtf8(fb.readAll()), isV));
    return true;
}

bool EcoWorkbenchWidget::runYosysEquiv(const QString& goldVerilog, const QString& gateVerilog,
                                       const QString& topModule, QString* reportOut) {
    lastEquivPassed_ = false;
    const QString yosys = QStandardPaths::findExecutable(QStringLiteral("yosys"));
    if (yosys.isEmpty() || topModule.isEmpty()) {
        if (reportOut) *reportOut = QStringLiteral("yosys not found or empty top module");
        return false;
    }
    const QString script = QStringLiteral(
        "read_verilog \"%1\"; prep -top %3; design -stash gold; "
        "read_verilog \"%2\"; prep -top %3; design -stash gate; "
        "design -copy-from gold -as gold %3; design -copy-from gate -as gate %3; "
        "equiv_make gold gate equiv; prep -top equiv; equiv_simple -seq 2; equiv_status -assert")
        .arg(goldVerilog, gateVerilog, topModule);
    QProcess proc;
    proc.start(yosys, {QStringLiteral("-q"), QStringLiteral("-p"), script});
    if (!proc.waitForFinished(30000)) {
        proc.kill();
        if (reportOut) *reportOut = QStringLiteral("yosys equivalence timed out");
        return false;
    }
    const QString log = QString::fromUtf8(proc.readAllStandardOutput() + proc.readAllStandardError());
    if (reportOut) *reportOut = log;
    lastEquivPassed_ = (proc.exitStatus() == QProcess::NormalExit && proc.exitCode() == 0);
    for (auto& r : rows_) r.equivalent = lastEquivPassed_;
    const Theme& t = Theme::current();
    for (int i = 0; i < rows_.size(); ++i) {
        auto* st = new QTableWidgetItem(lastEquivPassed_ ? QStringLiteral("EQ") : QStringLiteral("NEQ"));
        st->setForeground(lastEquivPassed_ ? t.pass : t.fail);
        table_->setItem(i, 3, st);
    }
    summary_->setText(QStringLiteral("%1 ECO delta(s), Yosys equiv: %2")
                          .arg(rows_.size()).arg(lastEquivPassed_ ? QStringLiteral("EQUIVALENT") : QStringLiteral("FAIL/NEQ")));
    return lastEquivPassed_;
}

QList<EcoDiffRow> diffNetlistSymbols(const QStringList& original, const QStringList& modified) {
    const QSet<QString> a(original.begin(), original.end());
    const QSet<QString> b(modified.begin(), modified.end());
    QList<EcoDiffRow> out;
    for (const QString& s : original) {
        if (!b.contains(s)) out.append({s, QStringLiteral("removed"), QStringLiteral("Missing in modified netlist"), false});
    }
    for (const QString& s : modified) {
        if (!a.contains(s)) out.append({s, QStringLiteral("added"), QStringLiteral("Added in modified netlist"), false});
    }
    return out;
}

EcoWorkbenchWidget::EcoWorkbenchWidget(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("ECO workbench"));
    auto* root = new QVBoxLayout(this);
    summary_ = new QLabel(QStringLiteral("0 ECO deltas"), this);
    root->addWidget(summary_);
    table_ = new QTableWidget(0, 4, this);
    table_->setHorizontalHeaderLabels({QStringLiteral("Scope"), QStringLiteral("Change"), QStringLiteral("Detail"), QStringLiteral("Status")});
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    root->addWidget(table_, 1);
}

void EcoWorkbenchWidget::compare(const QStringList& original, const QStringList& modified) {
    rows_ = diffNetlistSymbols(original, modified);
    const Theme& t = Theme::current();
    table_->setRowCount(rows_.size());
    for (int i = 0; i < rows_.size(); ++i) {
        const auto& r = rows_[i];
        table_->setItem(i, 0, new QTableWidgetItem(r.scope));
        table_->setItem(i, 1, new QTableWidgetItem(r.change));
        table_->setItem(i, 2, new QTableWidgetItem(r.detail));
        auto* st = new QTableWidgetItem(r.equivalent ? QStringLiteral("EQ") : QStringLiteral("NEQ"));
        st->setForeground(r.equivalent ? t.pass : t.fail);
        table_->setItem(i, 3, st);
    }
    summary_->setText(QStringLiteral("%1 ECO delta(s), %2 non-equivalent").arg(rows_.size()).arg(nonEquivalentCount()));
}

int EcoWorkbenchWidget::nonEquivalentCount() const {
    int n = 0;
    for (const auto& r : rows_) if (!r.equivalent) ++n;
    return n;
}

QJsonObject EcoWorkbenchWidget::stateJson() const {
    return QJsonObject{{"deltas", rows_.size()}, {"nonEquivalent", nonEquivalentCount()}};
}

}  // namespace app
