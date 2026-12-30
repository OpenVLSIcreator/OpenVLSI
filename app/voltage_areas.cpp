#include "app/voltage_areas.h"
#include "app/theme.h"

#include <QFile>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QTableWidget>
#include <QVBoxLayout>
#include <algorithm>

namespace app {

QRectF mergedVoltageBounds(const VoltageArea& area) {
    if (area.rects.isEmpty()) return {};
    QRectF u = area.rects.first();
    for (int i = 1; i < area.rects.size(); ++i) u = u.united(area.rects[i]);
    return u;
}

int countVoltageAreaOverlaps(const QList<VoltageArea>& areas) {
    int n = 0;
    for (int i = 0; i < areas.size(); ++i) {
        for (int j = i + 1; j < areas.size(); ++j) {
            bool hit = false;
            for (const QRectF& a : areas[i].rects) {
                for (const QRectF& b : areas[j].rects) {
                    if (a.intersects(b)) { hit = true; break; }
                }
                if (hit) break;
            }
            if (hit) ++n;
        }
    }
    return n;
}

VoltageAreasWidget::VoltageAreasWidget(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("Voltage areas and power domains"));
    auto* root = new QVBoxLayout(this);
    summary_ = new QLabel(QStringLiteral("0 voltage areas"), this);
    root->addWidget(summary_);
    table_ = new QTableWidget(0, 4, this);
    table_->setHorizontalHeaderLabels({QStringLiteral("Domain"), QStringLiteral("Order"), QStringLiteral("Rects"), QStringLiteral("Merged Bounds")});
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    root->addWidget(table_, 1);
}

void VoltageAreasWidget::setAreas(const QList<VoltageArea>& areas) {
    areas_ = areas;
    std::sort(areas_.begin(), areas_.end(), [](const VoltageArea& a, const VoltageArea& b) { return a.stackOrder < b.stackOrder; });
    overlaps_ = countVoltageAreaOverlaps(areas_);
    table_->setRowCount(areas_.size());
    for (int i = 0; i < areas_.size(); ++i) {
        const VoltageArea& a = areas_[i];
        const QRectF b = mergedVoltageBounds(a);
        table_->setItem(i, 0, new QTableWidgetItem(a.domainName));
        table_->setItem(i, 1, new QTableWidgetItem(QString::number(a.stackOrder)));
        table_->setItem(i, 2, new QTableWidgetItem(QString::number(a.rects.size())));
        table_->setItem(i, 3, new QTableWidgetItem(QStringLiteral("(%1,%2)-(%3,%4)").arg(b.left()).arg(b.top()).arg(b.right()).arg(b.bottom())));
    }
    summary_->setText(QStringLiteral("%1 voltage area(s), %2 overlap(s)").arg(areas_.size()).arg(overlaps_));
    summary_->setStyleSheet(overlaps_ > 0 ? QStringLiteral("color: %1;").arg(Theme::current().fail.name())
                                          : QStringLiteral("color: %1;").arg(Theme::current().pass.name()));
}

bool VoltageAreasWidget::saveAreasJson(const QString& path) const {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) return false;
    QJsonArray arr;
    for (const auto& a : areas_) {
        QJsonArray rs;
        for (const auto& r : a.rects)
            rs.append(QJsonArray{r.left(), r.top(), r.right(), r.bottom()});
        arr.append(QJsonObject{{"domain", a.domainName}, {"stackOrder", a.stackOrder}, {"rects", rs}});
    }
    f.write(QJsonDocument(arr).toJson(QJsonDocument::Indented));
    return true;
}

bool VoltageAreasWidget::loadAreasJson(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return false;
    QJsonParseError err{};
    const auto doc = QJsonDocument::fromJson(f.readAll(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isArray()) return false;
    QList<VoltageArea> out;
    for (const auto& v : doc.array()) {
        const auto o = v.toObject();
        VoltageArea a{o.value(QStringLiteral("domain")).toString(), {}, o.value(QStringLiteral("stackOrder")).toInt()};
        for (const auto& rv : o.value(QStringLiteral("rects")).toArray()) {
            const auto r = rv.toArray();
            if (r.size() >= 4)
                a.rects.append(QRectF(QPointF(r[0].toDouble(), r[1].toDouble()), QPointF(r[2].toDouble(), r[3].toDouble())).normalized());
        }
        out.append(std::move(a));
    }
    if (out.isEmpty()) return false;
    setAreas(out);
    return true;
}

bool VoltageAreasWidget::exportOpenRoadTcl(const QString& path) const {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) return false;
    QString out = QStringLiteral("# Neutral OpenROAD voltage areas\n");
    for (const auto& a : areas_) {
        const QRectF b = mergedVoltageBounds(a);
        out += QStringLiteral("create_voltage_area -name {%1} -region {%2 %3 %4 %5}\n")
                   .arg(a.domainName).arg(b.left()).arg(b.top()).arg(b.right()).arg(b.bottom());
    }
    f.write(out.toUtf8());
    return true;
}

QJsonObject VoltageAreasWidget::stateJson() const {
    return QJsonObject{{"areas", areas_.size()}, {"overlaps", overlaps_}};
}

}  // namespace app
