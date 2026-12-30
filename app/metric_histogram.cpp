#include "app/metric_histogram.h"
#include "app/theme.h"

#include <QFile>
#include <QPainter>
#include <algorithm>
#include <cmath>

namespace app {

QList<MetricBin> binMetricValues(const std::vector<double>& values, int bins) {
    if (values.empty() || bins <= 0) return {};
    double lo = values.front(), hi = values.front();
    int valid = 0;
    for (double v : values) {
        if (!std::isfinite(v)) continue;
        if (valid == 0) { lo = hi = v; }
        else { lo = std::min(lo, v); hi = std::max(hi, v); }
        ++valid;
    }
    if (valid == 0) return {};
    if (hi <= lo) hi = lo + 1.0;
    const double step = (hi - lo) / bins;
    QList<MetricBin> out;
    out.reserve(bins);
    for (int i = 0; i < bins; ++i) out.append({lo + i * step, lo + (i + 1) * step, 0});
    for (double v : values) {
        if (!std::isfinite(v)) continue;
        int idx = static_cast<int>((v - lo) / step);
        if (idx >= bins) idx = bins - 1;
        if (idx < 0) idx = 0;
        ++out[idx].count;
    }
    return out;
}

MetricHistogramWidget::MetricHistogramWidget(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("Metric histogram"));
}

void MetricHistogramWidget::setData(const QString& metricName, const QString& unit,
                                    const std::vector<double>& values, int bins) {
    metric_ = metricName;
    unit_ = unit;
    bins_ = binMetricValues(values, bins);
    total_ = static_cast<int>(values.size());
    update();
}

bool MetricHistogramWidget::loadCsvColumn(const QString& path, const QString& columnName, const QString& unit, int bins) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return false;
    const QStringList lines = QString::fromUtf8(f.readAll()).split(QLatin1Char('\n'));
    int col = -1;
    std::vector<double> vals;
    for (const QString& raw : lines) {
        const QString ln = raw.trimmed();
        if (ln.isEmpty() || ln.startsWith(QLatin1Char('#'))) continue;
        const QStringList cols = ln.split(QLatin1Char(','));
        if (col < 0) {
            for (int i = 0; i < cols.size(); ++i)
                if (cols[i].trimmed().compare(columnName, Qt::CaseInsensitive) == 0) { col = i; break; }
            if (col < 0 && cols.size() == 1) col = 0;
            if (col < 0) return false;
            continue;
        }
        if (col >= cols.size()) continue;
        bool ok = false;
        const double v = cols[col].trimmed().toDouble(&ok);
        if (ok && std::isfinite(v)) vals.push_back(v);
    }
    if (vals.empty()) return false;
    setData(columnName, unit, vals, bins);
    return true;
}

bool MetricHistogramWidget::exportBinsCsv(const QString& path) const {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) return false;
    f.write("lo,hi,count\n");
    for (const auto& b : bins_)
        f.write(QStringLiteral("%1,%2,%3\n").arg(b.lo, 0, 'g', 10).arg(b.hi, 0, 'g', 10).arg(b.count).toUtf8());
    return true;
}

void MetricHistogramWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    const Theme& t = Theme::current();
    p.fillRect(rect(), t.canvas);
    if (bins_.isEmpty()) {
        p.setPen(t.muted);
        p.drawText(rect(), Qt::AlignCenter, QStringLiteral("No metric samples"));
        return;
    }
    int maxC = 1;
    for (const MetricBin& b : bins_) maxC = std::max(maxC, b.count);
    const double left = 36, top = 26, right = width() - 16, bot = height() - 28;
    const double bw = std::max(4.0, (right - left) / bins_.size());
    p.setPen(t.canvasInk);
    p.drawText(QRectF(left, 4, right - left, 18), Qt::AlignLeft,
               QStringLiteral("%1 (%2) — %3 samples").arg(metric_, unit_).arg(total_));
    for (int i = 0; i < bins_.size(); ++i) {
        const double h = (static_cast<double>(bins_[i].count) / maxC) * std::max(10.0, bot - top);
        p.fillRect(QRectF(left + i * bw + 1, bot - h, std::max(2.0, bw - 2), h), t.via);
    }
    p.setPen(t.muted);
    p.drawText(QRectF(left, bot + 4, 80, 18), Qt::AlignLeft, QString::number(bins_.first().lo, 'g', 4));
    p.drawText(QRectF(right - 80, bot + 4, 80, 18), Qt::AlignRight, QString::number(bins_.last().hi, 'g', 4));
}

QJsonObject MetricHistogramWidget::stateJson() const {
    return QJsonObject{{"metric", metric_}, {"unit", unit_}, {"total", total_}, {"bins", bins_.size()}};
}

}  // namespace app
