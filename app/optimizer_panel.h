#pragma once
// Circuit optimizer window (P2 gap W14): Goals & Variables panes with Initial / Prev / Current columns,
// bounded coordinate-descent optimization loop over a user-supplied evaluator callback, and JSON session save/load.
#include <QJsonObject>
#include <QList>
#include <QMap>
#include <QString>
#include <QWidget>

#include <functional>

class QLabel;
class QPushButton;
class QSpinBox;
class QTableWidget;

namespace app {

struct OptVariable {
    QString name;
    double initial = 1.0;
    double prev = 1.0;
    double current = 1.0;
    double minVal = 0.0;
    double maxVal = 10.0;
};

struct OptGoal {
    QString metric;
    double target = 0.0;
    double weight = 1.0;
    double initialVal = 0.0;
    double prevVal = 0.0;
    double currentVal = 0.0;
};

using OptEvaluator = std::function<QMap<QString, double>(const QMap<QString, double>& params)>;

double computeOptCost(const QList<OptGoal>& goals);
// Runs bounded coordinate-search optimization for up to maxIter cycles; updates vars/goals in place.
int runBoundedOptimize(QList<OptVariable>& vars, QList<OptGoal>& goals,
                       const OptEvaluator& eval, int maxIter = 20, double relStep = 0.15);

class OptimizerPanel : public QWidget {
    Q_OBJECT
public:
    explicit OptimizerPanel(QWidget* parent = nullptr);

    void setProblem(const QList<OptVariable>& vars, const QList<OptGoal>& goals, OptEvaluator eval = {});
    int runIterations(int maxIter = 10);
    const QList<OptVariable>& variables() const { return vars_; }
    const QList<OptGoal>& goals() const { return goals_; }
    double currentCost() const { return computeOptCost(goals_); }
    QJsonObject toJson() const;
    bool fromJson(const QJsonObject& obj, QString* error = nullptr);
    QJsonObject stateJson() const;

    QSize sizeHint() const override { return {880, 520}; }

private:
    void refreshTables();

    QList<OptVariable> vars_;
    QList<OptGoal> goals_;
    OptEvaluator eval_;
    QTableWidget* goalsTable_ = nullptr;
    QTableWidget* varsTable_ = nullptr;
    QSpinBox* iterSpin_ = nullptr;
    QLabel* status_ = nullptr;
};

}  // namespace app
