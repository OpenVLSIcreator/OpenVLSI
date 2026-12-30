#pragma once
// Hierarchical timing budgeting & top-level closure panel (P2 gap L10):
// block budgets, arrival/required allocations, slack margin checks, and model status.
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QWidget>

class QLabel;
class QTableWidget;

namespace app {

struct BlockTimingBudget {
    QString blockName;
    double budgetNs = 0.0;
    double actualNs = 0.0;
    QString modelState;  // "lib" | "ilm" | "etm" | "pending"
};

class TimingBudgetWidget : public QWidget {
    Q_OBJECT
public:
    explicit TimingBudgetWidget(QWidget* parent = nullptr);
    void setBudgets(const QList<BlockTimingBudget>& budgets);
    // Parses OpenSTA/OpenROAD slack lines ("Endpoint: ...", "slack (MET|VIOLATED) <val>") into block budgets.
    bool loadOpenRoadTimingLog(const QString& reportPath, double defaultBudgetNs = 1.0);
    int overBudgetCount() const;
    QJsonObject stateJson() const;
    QSize sizeHint() const override { return {700, 320}; }

private:
    QList<BlockTimingBudget> budgets_;
    QLabel* summary_ = nullptr;
    QTableWidget* table_ = nullptr;
};

}  // namespace app
