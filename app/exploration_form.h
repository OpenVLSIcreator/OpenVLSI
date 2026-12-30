#pragma once
// Exploration & variation-block form (P3 gap W10):
// goals, parameter ranges, Monte Carlo sample count, and corner list.
#include <QJsonObject>
#include <QList>
#include <QMap>
#include <QString>
#include <QVector>
#include <QWidget>
#include <cstdint>

class QSpinBox;
class QTableWidget;

namespace app {

struct SweepParam {
    QString name;
    double minVal = 0.0;
    double maxVal = 1.0;
    int steps = 3;
};

class ExplorationFormWidget : public QWidget {
    Q_OBJECT
public:
    explicit ExplorationFormWidget(QWidget* parent = nullptr);
    void setParams(const QList<SweepParam>& params, int mcSamples = 100);
    // Generates Cartesian sweep points across all configured parameters.
    QVector<QMap<QString, double>> generateCartesian() const;
    // Generates deterministic Latin Hypercube Sampling (LHS) points across [minVal, maxVal].
    QVector<QMap<QString, double>> generateLhs(int samples, uint32_t seed = 42) const;
    // Runs batch TreeSPICE simulations substituting {param} tokens, writing CSV summary.
    bool runBatchCsv(const QString& templateDeckPath, const QString& outCsvPath,
                     const QVector<QMap<QString, double>>& points,
                     const QString& treespiceBin = QStringLiteral("treespice"));
    int totalSweepPoints() const;
    QJsonObject stateJson() const;
    QSize sizeHint() const override { return {620, 320}; }

private:
    QList<SweepParam> params_;
    QSpinBox* mcSpin_ = nullptr;
    QTableWidget* table_ = nullptr;
};

}  // namespace app
