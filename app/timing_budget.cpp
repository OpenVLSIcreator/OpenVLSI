#include "app/timing_budget.h"
#include "app/theme.h"

#include <QFile>
#include <QHeaderView>
#include <QLabel>
#include <QRegularExpression>
#include <QTableWidget>
#include <QVBoxLayout>

namespace app {

bool TimingBudgetWidget::loadOpenRoadTimingLog(const QString& reportPath, double defaultBudgetNs) {
    QFile f(reportPath);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return false;
    const QString text = QString::fromUtf8(f.readAll());
    const QRegularExpression epRe(QStringLiteral("^Endpoint:\\s*(\\S+)"));
    const QRegularExpression slRe(QStringLiteral("^\\s*(-?\\d+(?:\\.\\d+)?)\\s+slack\\s+\\((MET|VIOLATED)\\)"));
    const QRegularExpression slRe2(QStringLiteral("slack\\s+\\((MET|VIOLATED)\\)\\s+(-?\\d+(?:\\.\\d+)?)"));
    QList<BlockTimingBudget> next;
    QString currentEp = QStringLiteral("path");
    for (const QString& raw : text.split(QLatin1Char('\n'))) {
        if (auto me = epRe.match(raw.trimmed()); me.hasMatch()) currentEp = me.captured(1);
        else if (auto ms = slRe.match(raw); ms.hasMatch()) {
            const double slack = ms.captured(1).toDouble();
            next.append({currentEp, defaultBudgetNs, defaultBudgetNs - slack, QStringLiteral("sta")});
        } else if (auto ms2 = slRe2.match(raw); ms2.hasMatch()) {
            const double slack = ms2.captured(2).toDouble();
            next.append({currentEp, defaultBudgetNs, defaultBudgetNs - slack, QStringLiteral("sta")});
        }
    }
    if (next.isEmpty()) return false;
    setBudgets(next);
    return true;
}

TimingBudgetWidget::TimingBudgetWidget(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("Hierarchical timing budgets"));
    auto* root = new QVBoxLayout(this);
    summary_ = new QLabel(QStringLiteral("0 blocks"), this);
    root->addWidget(summary_);
    table_ = new QTableWidget(0, 5, this);
    table_->setHorizontalHeaderLabels({QStringLiteral("Block"), QStringLiteral("Budget (ns)"), QStringLiteral("Actual (ns)"), QStringLiteral("Margin (ns)"), QStringLiteral("Model")});
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    root->addWidget(table_, 1);
}

void TimingBudgetWidget::setBudgets(const QList<BlockTimingBudget>& budgets) {
    budgets_ = budgets;
    const Theme& t = Theme::current();
    table_->setRowCount(budgets_.size());
    for (int i = 0; i < budgets_.size(); ++i) {
        const auto& b = budgets_[i];
        const double margin = b.budgetNs - b.actualNs;
        table_->setItem(i, 0, new QTableWidgetItem(b.blockName));
        table_->setItem(i, 1, new QTableWidgetItem(QString::number(b.budgetNs, 'f', 3)));
        table_->setItem(i, 2, new QTableWidgetItem(QString::number(b.actualNs, 'f', 3)));
        auto* mi = new QTableWidgetItem(QString::number(margin, 'f', 3));
        mi->setForeground(margin < 0.0 ? t.fail : t.pass);
        table_->setItem(i, 3, mi);
        table_->setItem(i, 4, new QTableWidgetItem(b.modelState));
    }
    summary_->setText(QStringLiteral("%1 block(s), %2 over budget").arg(budgets_.size()).arg(overBudgetCount()));
}

int TimingBudgetWidget::overBudgetCount() const {
    int n = 0;
    for (const auto& b : budgets_) if (b.actualNs > b.budgetNs) ++n;
    return n;
}

QJsonObject TimingBudgetWidget::stateJson() const {
    return QJsonObject{{"blocks", budgets_.size()}, {"overBudget", overBudgetCount()}};
}

}  // namespace app
