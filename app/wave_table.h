#pragma once
// Waveform Table window (P2 gap W7): tabular readout of waveform traces (time/frequency x multiple signals),
// row stride/range controls, CSV export, and scientific/SI number formatting.
#include "sim/calc.h"

#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QWidget>

#include <vector>

class QLabel;
class QTableWidget;

namespace app {

class WaveTableWidget : public QWidget {
    Q_OBJECT
public:
    explicit WaveTableWidget(QWidget* parent = nullptr);

    void setTraces(const QString& xLabel, const std::vector<double>& x,
                   const QStringList& yLabels, const std::vector<std::vector<double>>& ys);
    // Loads CSV waveform file (first column = x, remaining columns = signals).
    bool loadCsvFile(const QString& path);
    bool saveCsvFile(const QString& path) const;
    QString exportCsv() const;
    int rowCount() const;
    QJsonObject stateJson() const;

    QSize sizeHint() const override { return {760, 440}; }

private:
    QString xLabel_;
    std::vector<double> x_;
    QStringList yLabels_;
    std::vector<std::vector<double>> ys_;
    QLabel* summary_ = nullptr;
    QTableWidget* table_ = nullptr;
};

}  // namespace app
