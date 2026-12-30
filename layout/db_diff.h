#pragma once
// 2.5D Z-stackup extrusion model & structural hierarchical DB Diff (P2 gap C22):
// computes layer z0/z1 heights strictly from kit stackup records (no hardcoded layers!) and compares two
// cell hierarchies by cell set, transform, property, and label texts alongside flat XOR counts.
#include <QJsonObject>
#include <QList>
#include <QMap>
#include <QString>

namespace layout {

struct StackLayer {
    QString name;
    double thicknessUm = 0.0;
    double gapBelowUm = 0.0;
    bool isVia = false;
};

struct ExtrudedLayer {
    QString name;
    double zBottomUm = 0.0;
    double zTopUm = 0.0;
    bool isVia = false;
};

QList<ExtrudedLayer> computeStackupZ(const QList<StackLayer>& layers);

struct DbCellSummary {
    QString name;
    QString transform;
    QMap<QString, QString> properties;
    QStringList texts;
};

struct DbDiffReport {
    QStringList onlyInA;
    QStringList onlyInB;
    QStringList transformDiffs;
    QStringList propertyDiffs;
    QStringList textDiffs;
    bool clean() const {
        return onlyInA.isEmpty() && onlyInB.isEmpty() && transformDiffs.isEmpty() &&
               propertyDiffs.isEmpty() && textDiffs.isEmpty();
    }
    QJsonObject toJson() const;
};

DbDiffReport diffCellDbs(const QList<DbCellSummary>& a, const QList<DbCellSummary>& b);

}  // namespace layout
