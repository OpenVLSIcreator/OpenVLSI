#include "app/power_diagram.h"
#include "app/theme.h"

#include <QFile>
#include <QMap>
#include <QPainter>
#include <QRegularExpression>
#include <QSvgGenerator>
#include <algorithm>

namespace app {

PowerDiagramWidget::PowerDiagramWidget(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("Power-intent diagram"));
    setMinimumSize(420, 220);
}

void PowerDiagramWidget::setModel(const PowerIntentModel& model) {
    model_ = model;
    update();
}

bool PowerDiagramWidget::loadUpfFile(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return false;
    PowerIntentModel model;
    QMap<QString, int> idx;
    const QRegularExpression domRe(QStringLiteral("^\\s*create_power_domain\\s+(\\S+)"));
    const QRegularExpression supRe(QStringLiteral("^\\s*set_domain_supply_net\\s+(\\S+)(.*)$"));
    const QRegularExpression pwrRe(QStringLiteral("-primary_power_net\\s+(\\S+)"));
    const QRegularExpression gndRe(QStringLiteral("-primary_ground_net\\s+(\\S+)"));
    const QRegularExpression isoRe(QStringLiteral("^\\s*set_isolation\\s+\\S+.*-domain\\s+(\\S+)"));
    const QRegularExpression retRe(QStringLiteral("^\\s*set_retention\\s+\\S+.*-domain\\s+(\\S+)"));
    for (const QString& raw : QString::fromUtf8(f.readAll()).split(QLatin1Char('\n'))) {
        const QString ln = raw.trimmed();
        if (ln.isEmpty() || ln.startsWith(QLatin1Char('#'))) continue;
        if (auto m = domRe.match(ln); m.hasMatch()) {
            const QString name = m.captured(1);
            if (!idx.contains(name)) {
                idx.insert(name, model.domains.size());
                model.domains.append({name, QString(), QStringLiteral("VSS"), {}, false, QStringLiteral("0"), false});
            }
        } else if (auto ms = supRe.match(ln); ms.hasMatch() && idx.contains(ms.captured(1))) {
            auto& d = model.domains[idx.value(ms.captured(1))];
            if (auto mp = pwrRe.match(ms.captured(2)); mp.hasMatch()) d.supplyNet = mp.captured(1);
            if (auto mg = gndRe.match(ms.captured(2)); mg.hasMatch()) d.groundNet = mg.captured(1);
        } else if (auto mi = isoRe.match(ln); mi.hasMatch() && idx.contains(mi.captured(1))) {
            model.domains[idx.value(mi.captured(1))].hasIsolation = true;
        } else if (auto mr = retRe.match(ln); mr.hasMatch() && idx.contains(mr.captured(1))) {
            model.domains[idx.value(mr.captured(1))].hasRetention = true;
        }
    }
    if (model.domains.isEmpty()) return false;
    setModel(model);
    return true;
}

void PowerDiagramWidget::renderToPainter(QPainter& p, const QSize& size) const {
    const Theme& t = Theme::current();
    p.fillRect(QRect(QPoint(0, 0), size), t.canvas);
    const int n = model_.domains.size();
    if (n == 0) {
        p.setPen(t.muted);
        p.drawText(QRect(QPoint(0, 0), size), Qt::AlignCenter, QStringLiteral("No power domains loaded"));
        return;
    }
    const int margin = 28;
    const int gap = 18;
    const int boxW = std::max(80, (size.width() - 2 * margin - (n - 1) * gap) / n);
    const int boxH = std::max(90, size.height() - 2 * margin - 40);
    const QColor palette[] = {t.via, t.pass, t.warn, t.fail};
    // Shared ground rail along bottom
    const int gndY = margin + boxH + 22;
    p.setPen(QPen(t.muted, 2));
    p.drawLine(margin, gndY, size.width() - margin, gndY);
    p.drawText(margin, gndY + 14, QStringLiteral("VSS / Ground"));
    for (int i = 0; i < n; ++i) {
        const PowerDomain& d = model_.domains[i];
        const QRect r(margin + i * (boxW + gap), margin, boxW, boxH);
        const QColor c = palette[i % 4];
        p.setPen(QPen(c, 2));
        p.setBrush(QColor(c.red(), c.green(), c.blue(), 40));
        p.drawRoundedRect(r, 8, 8);
        p.setPen(t.canvasInk);
        p.drawText(r.adjusted(8, 8, -8, -8), Qt::AlignTop | Qt::AlignLeft,
                   QStringLiteral("%1\nVDD: %2\nGND: %3%4%5")
                       .arg(d.name, d.supplyNet, d.groundNet.isEmpty() ? QStringLiteral("VSS") : d.groundNet,
                            d.hasIsolation ? QStringLiteral("\n[ISO]") : QString(),
                            d.hasRetention ? QStringLiteral("\n[RET]") : QString()));
        // Supply wire down to ground rail
        p.setPen(QPen(c, 1.5, Qt::DashLine));
        p.drawLine(r.center().x(), r.bottom(), r.center().x(), gndY);
    }
}

void PowerDiagramWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    renderToPainter(p, size());
}

bool PowerDiagramWidget::exportSvg(const QString& path, QString* error) const {
    if (path.trimmed().isEmpty()) {
        if (error) *error = QStringLiteral("SVG output path is empty.");
        return false;
    }
    QSvgGenerator gen;
    gen.setFileName(path);
    const QSize sz(720, 380);
    gen.setSize(sz);
    gen.setViewBox(QRect(QPoint(0, 0), sz));
    QPainter p;
    if (!p.begin(&gen)) {
        if (error) *error = QStringLiteral("Failed to write SVG '%1'.").arg(path);
        return false;
    }
    renderToPainter(p, sz);
    p.end();
    return true;
}

QJsonObject PowerDiagramWidget::stateJson() const {
    return QJsonObject{{"domains", model_.domains.size()}, {"pstStates", model_.pst.size()}};
}

}  // namespace app
