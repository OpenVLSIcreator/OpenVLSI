#include "app/path_delay_profile.h"
#include "app/theme.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPainter>
#include <algorithm>

namespace app {

DelayProfileStats summarizeDelayProfile(const QList<DelayStage>& stages) {
    DelayProfileStats s;
    for (const DelayStage& st : stages) {
        s.totalCellNs += std::max(0.0, st.cellDelayNs);
        s.totalNetNs += std::max(0.0, st.netDelayNs);
    }
    s.totalNs = s.totalCellNs + s.totalNetNs;
    s.netSharePct = s.totalNs > 0.0 ? (100.0 * s.totalNetNs / s.totalNs) : 0.0;
    return s;
}

PathDelayProfileWidget::PathDelayProfileWidget(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("Path delay profile"));
}

void PathDelayProfileWidget::setStages(const QList<DelayStage>& stages) {
    stages_ = stages;
    stats_ = summarizeDelayProfile(stages);
    update();
}

bool PathDelayProfileWidget::loadProfileFile(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return false;
    const QByteArray raw = f.readAll();
    QList<DelayStage> out;
    if (path.endsWith(QStringLiteral(".json"), Qt::CaseInsensitive)) {
        QJsonParseError err{};
        const auto doc = QJsonDocument::fromJson(raw, &err);
        if (err.error != QJsonParseError::NoError || !doc.isArray()) return false;
        for (const auto& v : doc.array()) {
            const auto o = v.toObject();
            out.append({o.value(QStringLiteral("label")).toString(),
                        o.value(QStringLiteral("cellDelayNs")).toDouble(),
                        o.value(QStringLiteral("netDelayNs")).toDouble()});
        }
    } else {
        for (const QString& ln : QString::fromUtf8(raw).split(QLatin1Char('\n'))) {
            const QString t = ln.trimmed();
            if (t.isEmpty() || t.startsWith(QLatin1Char('#')) || t.startsWith(QStringLiteral("label,"))) continue;
            const QStringList c = t.split(QLatin1Char(','));
            if (c.size() < 3) continue;
            bool okC = false, okN = false;
            const double cd = c[1].trimmed().toDouble(&okC);
            const double nd = c[2].trimmed().toDouble(&okN);
            if (okC && okN) out.append({c[0].trimmed(), cd, nd});
        }
    }
    if (out.isEmpty()) return false;
    setStages(out);
    return true;
}

bool PathDelayProfileWidget::exportCsv(const QString& path) const {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) return false;
    f.write("label,cellDelayNs,netDelayNs\n");
    for (const auto& s : stages_)
        f.write(QStringLiteral("%1,%2,%3\n").arg(s.label).arg(s.cellDelayNs, 0, 'f', 6).arg(s.netDelayNs, 0, 'f', 6).toUtf8());
    return true;
}

void PathDelayProfileWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    const Theme& t = Theme::current();
    p.fillRect(rect(), t.canvas);
    if (stages_.isEmpty() || stats_.totalNs <= 0.0) {
        p.setPen(t.muted);
        p.drawText(rect(), Qt::AlignCenter, QStringLiteral("No path delay profile"));
        return;
    }
    double maxStage = 1e-9;
    for (const DelayStage& st : stages_) maxStage = std::max(maxStage, st.cellDelayNs + st.netDelayNs);
    const double left = 110.0, right = width() - 18.0, plotW = std::max(40.0, right - left);
    const double rowH = std::min(28.0, std::max(14.0, (height() - 36.0) / stages_.size()));
    p.setPen(t.canvasInk);
    p.drawText(QRectF(8, 4, width() - 16, 18), Qt::AlignLeft,
               QStringLiteral("Cell: %1 ns | Net: %2 ns (%3%)")
                   .arg(stats_.totalCellNs, 0, 'f', 3).arg(stats_.totalNetNs, 0, 'f', 3).arg(stats_.netSharePct, 0, 'f', 1));
    for (int i = 0; i < stages_.size(); ++i) {
        const double y = 28.0 + i * rowH;
        const double cw = (std::max(0.0, stages_[i].cellDelayNs) / maxStage) * plotW;
        const double nw = (std::max(0.0, stages_[i].netDelayNs) / maxStage) * plotW;
        p.setPen(t.muted);
        p.drawText(QRectF(6, y, left - 12, rowH - 2), Qt::AlignRight | Qt::AlignVCenter, stages_[i].label);
        p.fillRect(QRectF(left, y + 2, cw, rowH - 5), t.via);
        p.fillRect(QRectF(left + cw, y + 2, nw, rowH - 5), t.warn);
    }
}

QJsonObject PathDelayProfileWidget::stateJson() const {
    return QJsonObject{
        {"stages", stages_.size()}, {"totalCellNs", stats_.totalCellNs},
        {"totalNetNs", stats_.totalNetNs}, {"netSharePct", stats_.netSharePct},
    };
}

}  // namespace app
