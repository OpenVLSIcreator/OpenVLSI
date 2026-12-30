#pragma once
// Histogram family beyond slack (P2 gap T11):
// binned distribution widget for slew, capacitance, fanout, logic levels, cell delay, wire delay, or slack.
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QWidget>

#include <vector>

namespace app {

struct MetricBin {
    double lo = 0.0;
    double hi = 0.0;
    int count = 0;
};

QList<MetricBin> binMetricValues(const std::vector<double>& values, int bins = 10);

class MetricHistogramWidget : public QWidget {
    Q_OBJECT
public:
    explicit MetricHistogramWidget(QWidget* parent = nullptr);
    void setData(const QString& metricName, const QString& unit, const std::vector<double>& values, int bins = 10);
    // Loads a numeric CSV column by header name (or column index 0 if single-column) and bins it.
    bool loadCsvColumn(const QString& path, const QString& columnName, const QString& unit = {}, int bins = 10);
    bool exportBinsCsv(const QString& path) const;
    const QList<MetricBin>& bins() const { return bins_; }
    QJsonObject stateJson() const;
    QSize sizeHint() const override { return {560, 240}; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QString metric_;
    QString unit_;
    QList<MetricBin> bins_;
    int total_ = 0;
};

}  // namespace app
