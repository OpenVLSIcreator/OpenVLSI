#include "layout/db_diff.h"

#include <QJsonArray>
#include <algorithm>

namespace layout {

QList<ExtrudedLayer> computeStackupZ(const QList<StackLayer>& layers) {
    QList<ExtrudedLayer> out;
    double z = 0.0;
    for (const StackLayer& l : layers) {
        const double z0 = z + std::max(0.0, l.gapBelowUm);
        const double z1 = z0 + std::max(0.0, l.thicknessUm);
        out.append({l.name, z0, z1, l.isVia});
        z = z1;
    }
    return out;
}

QJsonObject DbDiffReport::toJson() const {
    return QJsonObject{
        {"clean", clean()},
        {"onlyInA", QJsonArray::fromStringList(onlyInA)},
        {"onlyInB", QJsonArray::fromStringList(onlyInB)},
        {"transformDiffs", QJsonArray::fromStringList(transformDiffs)},
        {"propertyDiffs", QJsonArray::fromStringList(propertyDiffs)},
        {"textDiffs", QJsonArray::fromStringList(textDiffs)},
    };
}

DbDiffReport diffCellDbs(const QList<DbCellSummary>& a, const QList<DbCellSummary>& b) {
    QMap<QString, DbCellSummary> ma, mb;
    for (const DbCellSummary& c : a) ma.insert(c.name, c);
    for (const DbCellSummary& c : b) mb.insert(c.name, c);
    DbDiffReport r;
    for (auto it = ma.constBegin(); it != ma.constEnd(); ++it) {
        if (!mb.contains(it.key())) { r.onlyInA.append(it.key()); continue; }
        const DbCellSummary& ca = it.value();
        const DbCellSummary& cb = mb.value(it.key());
        if (ca.transform != cb.transform) r.transformDiffs.append(it.key());
        if (ca.properties != cb.properties) r.propertyDiffs.append(it.key());
        if (ca.texts != cb.texts) r.textDiffs.append(it.key());
    }
    for (auto it = mb.constBegin(); it != mb.constEnd(); ++it) {
        if (!ma.contains(it.key())) r.onlyInB.append(it.key());
    }
    return r;
}

}  // namespace layout
