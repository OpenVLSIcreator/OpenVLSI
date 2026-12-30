#pragma once
// Corner analysis + performance-measurements window (P2 gap W13):
// corner matrix (name, temp, process, voltage, enabled), performance specs (target, lower, upper),
// margin computation, worst-corner summary, strict JSON round-trip, and interactive table panel.
#include <QJsonObject>
#include <QList>
#include <QMap>
#include <QString>
#include <QWidget>

#include <optional>

class QLabel;
class QSplitter;
class QTableWidget;

namespace app {

struct CornerDef {
    QString name;
    QString process;
    double voltage = 1.2;
    double tempC = 27.0;
    bool enabled = true;
};

struct PerfSpec {
    QString metric;
    std::optional<double> target;
    std::optional<double> lower;
    std::optional<double> upper;
};

struct CornerResultRow {
    QString corner;
    QString metric;
    double value = 0.0;
    bool pass = true;
    double margin = 0.0;  // positive = meeting spec with margin
};

QList<CornerResultRow> evaluateCorners(const QList<CornerDef>& corners,
                                       const QList<PerfSpec>& specs,
                                       const QMap<QString, QMap<QString, double>>& values);

class CornerPerfWidget : public QWidget {
    Q_OBJECT
public:
    explicit CornerPerfWidget(QWidget* parent = nullptr);

    void setData(const QList<CornerDef>& corners,
                 const QList<PerfSpec>& specs,
                 const QMap<QString, QMap<QString, double>>& values);
    bool exportCsv(const QString& path) const;
    bool saveJson(const QString& path) const;
    bool loadJson(const QString& path);
    int failCount() const { return failCount_; }
    QTableWidget* cornersTable() const { return cornersTable_; }
    QTableWidget* perfTable() const { return perfTable_; }
    QJsonObject stateJson() const;

    QSize sizeHint() const override { return {920, 560}; }

private:
    QList<CornerDef> corners_;
    QList<PerfSpec> specs_;
    QList<CornerResultRow> rows_;
    int failCount_ = 0;

    QLabel* summary_ = nullptr;
    QTableWidget* cornersTable_ = nullptr;
    QTableWidget* perfTable_ = nullptr;
};

}  // namespace app
