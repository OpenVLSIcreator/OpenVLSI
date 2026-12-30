#include "app/trace_info.h"

#include <QFile>
#include <QHeaderView>
#include <QJsonDocument>
#include <QLabel>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <limits>

namespace app {

QJsonObject TraceStats::toJson() const {
    return QJsonObject{
        {"count", count}, {"xMin", xMin}, {"xMax", xMax},
        {"yMin", yMin}, {"yMax", yMax}, {"mean", mean}, {"rms", rms}, {"peakToPeak", peakToPeak},
    };
}

TraceStats computeTraceStats(const std::vector<double>& x, const std::vector<double>& y) {
    TraceStats s;
    const size_t n = std::min(x.size(), y.size());
    if (n == 0) return s;
    s.count = static_cast<int>(n);
    s.xMin = s.xMax = x[0];
    s.yMin = s.yMax = y[0];
    double sum = 0.0, sumSq = 0.0;
    for (size_t i = 0; i < n; ++i) {
        s.xMin = std::min(s.xMin, x[i]);
        s.xMax = std::max(s.xMax, x[i]);
        s.yMin = std::min(s.yMin, y[i]);
        s.yMax = std::max(s.yMax, y[i]);
        sum += y[i];
        sumSq += y[i] * y[i];
    }
    s.mean = sum / static_cast<double>(n);
    s.rms = std::sqrt(sumSq / static_cast<double>(n));
    s.peakToPeak = s.yMax - s.yMin;
    return s;
}

double computeVswr(std::complex<double> gamma) {
    const double mag = std::abs(gamma);
    if (!std::isfinite(mag) || mag >= 1.0) return std::numeric_limits<double>::infinity();
    return (1.0 + mag) / (1.0 - mag);
}

SmithCircle constantQCircle(double q, bool upperHalf) {
    SmithCircle c;
    if (!std::isfinite(q) || q <= 0.0) return c;
    const double invQ = 1.0 / q;
    c.center = {0.0, upperHalf ? invQ : -invQ};
    c.radius = std::sqrt(1.0 + invQ * invQ);
    c.valid = true;
    return c;
}

TraceInfoWidget::TraceInfoWidget(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("Trace info"));
    auto* root = new QVBoxLayout(this);
    title_ = new QLabel("No trace selected", this);
    table_ = new QTableWidget(0, 2, this);
    table_->setHorizontalHeaderLabels({"Metric", "Value"});
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    root->addWidget(title_);
    root->addWidget(table_, 1);
}

void TraceInfoWidget::setTrace(const QString& name, const std::vector<double>& x, const std::vector<double>& y) {
    name_ = name;
    stats_ = computeTraceStats(x, y);
    title_->setText(name);
    const QList<QPair<QString, QString>> rows = {
        {"Points", QString::number(stats_.count)},
        {"X range", QStringLiteral("%1 .. %2").arg(stats_.xMin, 0, 'g', 6).arg(stats_.xMax, 0, 'g', 6)},
        {"Min", QString::number(stats_.yMin, 'g', 6)},
        {"Max", QString::number(stats_.yMax, 'g', 6)},
        {"Mean", QString::number(stats_.mean, 'g', 6)},
        {"RMS", QString::number(stats_.rms, 'g', 6)},
        {"Peak-to-Peak", QString::number(stats_.peakToPeak, 'g', 6)},
    };
    table_->setRowCount(rows.size());
    for (int i = 0; i < rows.size(); ++i) {
        table_->setItem(i, 0, new QTableWidgetItem(rows[i].first));
        table_->setItem(i, 1, new QTableWidgetItem(rows[i].second));
    }
}

bool TraceInfoWidget::loadCsvTrace(const QString& path, int yCol) {
    if (yCol < 1) return false;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return false;
    QString name = path;
    std::vector<double> x, y;
    bool header = true;
    for (const QString& raw : QString::fromUtf8(f.readAll()).split(QLatin1Char('\n'))) {
        const QString ln = raw.trimmed();
        if (ln.isEmpty() || ln.startsWith(QLatin1Char('#'))) continue;
        const QStringList cols = ln.split(QLatin1Char(','));
        if (cols.size() <= yCol) continue;
        if (header) {
            bool ok0 = false;
            cols[0].trimmed().toDouble(&ok0);
            if (!ok0) { name = cols[yCol].trimmed(); header = false; continue; }
            header = false;
        }
        bool okX = false, okY = false;
        const double xv = cols[0].trimmed().toDouble(&okX);
        const double yv = cols[yCol].trimmed().toDouble(&okY);
        if (okX && okY) { x.push_back(xv); y.push_back(yv); }
    }
    if (x.empty()) return false;
    setTrace(name, x, y);
    return true;
}

bool TraceInfoWidget::exportStatsJson(const QString& path) const {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) return false;
    f.write(QJsonDocument(stateJson()).toJson(QJsonDocument::Indented));
    return true;
}

QJsonObject TraceInfoWidget::stateJson() const {
    return QJsonObject{{"name", name_}, {"stats", stats_.toJson()}};
}

}  // namespace app
