#pragma once
// Trace Info assistant & RF circle math (P2 gap W8):
// computes summary stats (min/max/mean/rms/pk-pk/point count), VSWR from |S11|, and constant-Q / stability
// circle center & radius helpers for Smith-chart overlays (math-verified, zero external deps).
#include <QJsonObject>
#include <QString>
#include <QWidget>

#include <complex>
#include <vector>

class QLabel;
class QTableWidget;

namespace app {

struct TraceStats {
    int count = 0;
    double xMin = 0.0;
    double xMax = 0.0;
    double yMin = 0.0;
    double yMax = 0.0;
    double mean = 0.0;
    double rms = 0.0;
    double peakToPeak = 0.0;

    QJsonObject toJson() const;
};

struct SmithCircle {
    std::complex<double> center;
    double radius = 0.0;
    bool valid = false;
};

TraceStats computeTraceStats(const std::vector<double>& x, const std::vector<double>& y);
double computeVswr(std::complex<double> gamma);
// Constant-Q circle in reflection-coefficient plane: center = (0, +/-1/Q), radius = sqrt(1 + 1/Q^2).
SmithCircle constantQCircle(double q, bool upperHalf = true);

class TraceInfoWidget : public QWidget {
    Q_OBJECT
public:
    explicit TraceInfoWidget(QWidget* parent = nullptr);
    void setTrace(const QString& name, const std::vector<double>& x, const std::vector<double>& y);
    // Loads a CSV trace (x,y) by column index (1-based yCol) and populates stats.
    bool loadCsvTrace(const QString& path, int yCol = 1);
    bool exportStatsJson(const QString& path) const;
    TraceStats stats() const { return stats_; }
    QJsonObject stateJson() const;
    QSize sizeHint() const override { return {420, 320}; }

private:
    QString name_;
    TraceStats stats_;
    QLabel* title_ = nullptr;
    QTableWidget* table_ = nullptr;
};

}  // namespace app
