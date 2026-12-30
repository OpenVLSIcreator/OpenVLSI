#include "app/optimizer_panel.h"

#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QLabel>
#include <QPushButton>
#include <QSpinBox>
#include <QSplitter>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace app {

double computeOptCost(const QList<OptGoal>& goals) {
    double cost = 0.0;
    for (const OptGoal& g : goals) {
        const double d = g.currentVal - g.target;
        cost += g.weight * d * d;
    }
    return cost;
}

int runBoundedOptimize(QList<OptVariable>& vars, QList<OptGoal>& goals,
                       const OptEvaluator& eval, int maxIter, double relStep) {
    if (!eval || vars.isEmpty() || goals.isEmpty() || maxIter <= 0) return 0;
    auto paramMap = [&] {
        QMap<QString, double> m;
        for (const OptVariable& v : vars) m.insert(v.name, v.current);
        return m;
    };
    auto applyMetrics = [&](const QMap<QString, double>& metrics, bool setInitial) {
        for (OptGoal& g : goals) {
            g.prevVal = g.currentVal;
            g.currentVal = metrics.value(g.metric, g.currentVal);
            if (setInitial) { g.initialVal = g.currentVal; g.prevVal = g.currentVal; }
        }
    };
    applyMetrics(eval(paramMap()), true);
    double bestCost = computeOptCost(goals);
    double stepScale = std::clamp(relStep, 0.01, 0.5);
    int iters = 0;
    for (; iters < maxIter; ++iters) {
        bool improved = false;
        for (OptVariable& v : vars) {
            const double span = std::max(1e-12, v.maxVal - v.minVal);
            const double delta = span * stepScale;
            for (double dir : {1.0, -1.0}) {
                const double oldVal = v.current;
                const double cand = std::clamp(oldVal + dir * delta, v.minVal, v.maxVal);
                if (cand == oldVal) continue;
                v.current = cand;
                const QMap<QString, double> met = eval(paramMap());
                QList<OptGoal> trialGoals = goals;
                for (OptGoal& g : trialGoals) g.currentVal = met.value(g.metric, g.currentVal);
                const double trialCost = computeOptCost(trialGoals);
                if (trialCost < bestCost) {
                    v.prev = oldVal;
                    bestCost = trialCost;
                    applyMetrics(met, false);
                    improved = true;
                    break;
                }
                v.current = oldVal;
            }
        }
        if (!improved) stepScale *= 0.5;
        if (stepScale < 1e-4) break;
    }
    return iters;
}

OptimizerPanel::OptimizerPanel(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("Circuit optimizer"));
    auto* root = new QVBoxLayout(this);
    auto* tb = new QHBoxLayout();
    iterSpin_ = new QSpinBox(this);
    iterSpin_->setRange(1, 200);
    iterSpin_->setValue(20);
    auto* runBtn = new QPushButton("Optimize", this);
    tb->addWidget(new QLabel("Max iterations:", this));
    tb->addWidget(iterSpin_);
    tb->addWidget(runBtn);
    tb->addStretch(1);
    root->addLayout(tb);

    auto* split = new QSplitter(Qt::Vertical, this);
    goalsTable_ = new QTableWidget(0, 5, split);
    goalsTable_->setHorizontalHeaderLabels({"Metric", "Target", "Initial", "Prev", "Current"});
    goalsTable_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    varsTable_ = new QTableWidget(0, 6, split);
    varsTable_->setHorizontalHeaderLabels({"Variable", "Min", "Max", "Initial", "Prev", "Current"});
    varsTable_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    root->addWidget(split, 1);

    status_ = new QLabel("Ready", this);
    root->addWidget(status_);
    connect(runBtn, &QPushButton::clicked, this, [this] { runIterations(iterSpin_->value()); });
}

void OptimizerPanel::setProblem(const QList<OptVariable>& vars, const QList<OptGoal>& goals, OptEvaluator eval) {
    vars_ = vars;
    goals_ = goals;
    eval_ = std::move(eval);
    refreshTables();
}

int OptimizerPanel::runIterations(int maxIter) {
    const int n = runBoundedOptimize(vars_, goals_, eval_, maxIter);
    refreshTables();
    status_->setText(QStringLiteral("Ran %1 iteration(s), cost = %2").arg(n).arg(computeOptCost(goals_), 0, 'g', 6));
    return n;
}

void OptimizerPanel::refreshTables() {
    goalsTable_->setRowCount(goals_.size());
    for (int i = 0; i < goals_.size(); ++i) {
        const OptGoal& g = goals_[i];
        goalsTable_->setItem(i, 0, new QTableWidgetItem(g.metric));
        goalsTable_->setItem(i, 1, new QTableWidgetItem(QString::number(g.target, 'g', 6)));
        goalsTable_->setItem(i, 2, new QTableWidgetItem(QString::number(g.initialVal, 'g', 6)));
        goalsTable_->setItem(i, 3, new QTableWidgetItem(QString::number(g.prevVal, 'g', 6)));
        goalsTable_->setItem(i, 4, new QTableWidgetItem(QString::number(g.currentVal, 'g', 6)));
    }
    varsTable_->setRowCount(vars_.size());
    for (int i = 0; i < vars_.size(); ++i) {
        const OptVariable& v = vars_[i];
        varsTable_->setItem(i, 0, new QTableWidgetItem(v.name));
        varsTable_->setItem(i, 1, new QTableWidgetItem(QString::number(v.minVal, 'g', 6)));
        varsTable_->setItem(i, 2, new QTableWidgetItem(QString::number(v.maxVal, 'g', 6)));
        varsTable_->setItem(i, 3, new QTableWidgetItem(QString::number(v.initial, 'g', 6)));
        varsTable_->setItem(i, 4, new QTableWidgetItem(QString::number(v.prev, 'g', 6)));
        varsTable_->setItem(i, 5, new QTableWidgetItem(QString::number(v.current, 'g', 6)));
    }
}

QJsonObject OptimizerPanel::toJson() const {
    QJsonArray va, go;
    for (const OptVariable& v : vars_) {
        va.append(QJsonObject{{"name", v.name}, {"min", v.minVal}, {"max", v.maxVal},
                              {"initial", v.initial}, {"prev", v.prev}, {"current", v.current}});
    }
    for (const OptGoal& g : goals_) {
        go.append(QJsonObject{{"metric", g.metric}, {"target", g.target}, {"weight", g.weight},
                              {"initial", g.initialVal}, {"prev", g.prevVal}, {"current", g.currentVal}});
    }
    return QJsonObject{{"schemaVersion", 1}, {"variables", va}, {"goals", go}};
}

bool OptimizerPanel::fromJson(const QJsonObject& obj, QString* error) {
    if (obj.value("schemaVersion").toInt(-1) != 1) {
        if (error) *error = QStringLiteral("Unsupported optimizer schemaVersion.");
        return false;
    }
    QList<OptVariable> vs;
    for (const QJsonValue& x : obj.value("variables").toArray()) {
        const QJsonObject o = x.toObject();
        vs.append({o.value("name").toString(), o.value("initial").toDouble(), o.value("prev").toDouble(),
                   o.value("current").toDouble(), o.value("min").toDouble(), o.value("max").toDouble()});
    }
    QList<OptGoal> gs;
    for (const QJsonValue& x : obj.value("goals").toArray()) {
        const QJsonObject o = x.toObject();
        gs.append({o.value("metric").toString(), o.value("target").toDouble(), o.value("weight").toDouble(1.0),
                   o.value("initial").toDouble(), o.value("prev").toDouble(), o.value("current").toDouble()});
    }
    vars_ = std::move(vs);
    goals_ = std::move(gs);
    refreshTables();
    return true;
}

QJsonObject OptimizerPanel::stateJson() const {
    QJsonObject o = toJson();
    o.insert("cost", currentCost());
    return o;
}

}  // namespace app
