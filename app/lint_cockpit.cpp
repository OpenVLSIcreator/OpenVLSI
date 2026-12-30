#include "app/lint_cockpit.h"

#include <QHeaderView>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTableWidget>
#include <QVBoxLayout>

namespace app {

bool LintCockpitWidget::runVerilatorLint(const QString& verilogPath) {
    const QString verilator = QStandardPaths::findExecutable(QStringLiteral("verilator"));
    if (verilator.isEmpty()) return false;
    QStringList args{QStringLiteral("--lint-only"), QStringLiteral("-Wall")};
    const QRegularExpression verilatorRuleRe(QStringLiteral("^[A-Z0-9_]+$"));
    for (const auto& r : rules_) {
        if (!r.enabled && verilatorRuleRe.match(r.ruleId).hasMatch())
            args << (QStringLiteral("-Wno-") + r.ruleId);
    }
    args << verilogPath;
    QProcess p;
    p.start(verilator, args);
    if (!p.waitForFinished(15000)) { p.kill(); return false; }
    const QString log = QString::fromUtf8(p.readAllStandardOutput() + p.readAllStandardError());
    const QRegularExpression re(QStringLiteral("^%(Error|Warning)-([A-Z0-9_]+):\\s*(.*)$"));
    QList<LintRuleEntry> found;
    for (const QString& line : log.split(QLatin1Char('\n'))) {
        if (auto m = re.match(line.trimmed()); m.hasMatch()) {
            const QString sev = m.captured(1).compare(QStringLiteral("Error"), Qt::CaseInsensitive) == 0
                                    ? QStringLiteral("error") : QStringLiteral("warning");
            found.append({QStringLiteral("verilator"), m.captured(2), m.captured(3), sev, QStringLiteral("-Wall"), true});
        }
    }
    setRules(found);
    return true;
}

LintCockpitWidget::LintCockpitWidget(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("Lint cockpit rule organizer"));
    auto* root = new QVBoxLayout(this);
    table_ = new QTableWidget(0, 6, this);
    table_->setHorizontalHeaderLabels({QStringLiteral("On"), QStringLiteral("Group"), QStringLiteral("Rule ID"),
                                       QStringLiteral("Severity"), QStringLiteral("Description"), QStringLiteral("Args")});
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    root->addWidget(table_, 1);

    connect(table_, &QTableWidget::itemChanged, this, [this](QTableWidgetItem* item) {
        if (item->column() != 0) return;
        const int r = item->row();
        if (r >= 0 && r < rules_.size()) rules_[r].enabled = (item->checkState() == Qt::Checked);
    });
}

void LintCockpitWidget::setRules(const QList<LintRuleEntry>& rules) {
    rules_ = rules;
    table_->blockSignals(true);
    table_->setRowCount(rules_.size());
    for (int i = 0; i < rules_.size(); ++i) {
        const LintRuleEntry& r = rules_[i];
        auto* chk = new QTableWidgetItem();
        chk->setFlags(Qt::ItemIsUserCheckable | Qt::ItemIsEnabled | Qt::ItemIsSelectable);
        chk->setCheckState(r.enabled ? Qt::Checked : Qt::Unchecked);
        table_->setItem(i, 0, chk);
        table_->setItem(i, 1, new QTableWidgetItem(r.group));
        table_->setItem(i, 2, new QTableWidgetItem(r.ruleId));
        table_->setItem(i, 3, new QTableWidgetItem(r.severity));
        table_->setItem(i, 4, new QTableWidgetItem(r.description));
        table_->setItem(i, 5, new QTableWidgetItem(r.args));
    }
    table_->blockSignals(false);
}

bool LintCockpitWidget::setRuleEnabled(const QString& ruleId, bool enabled) {
    for (int i = 0; i < rules_.size(); ++i) {
        if (rules_[i].ruleId != ruleId) continue;
        rules_[i].enabled = enabled;
        table_->blockSignals(true);
        if (auto* it = table_->item(i, 0)) it->setCheckState(enabled ? Qt::Checked : Qt::Unchecked);
        table_->blockSignals(false);
        return true;
    }
    return false;
}

int LintCockpitWidget::enabledCount() const {
    int n = 0;
    for (const LintRuleEntry& r : rules_) if (r.enabled) ++n;
    return n;
}

QJsonObject LintCockpitWidget::stateJson() const {
    return QJsonObject{{"totalRules", rules_.size()}, {"enabledRules", enabledCount()}};
}

}  // namespace app
