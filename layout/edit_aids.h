#pragma once
// Layout editing aids (P1 gap L16):
// transient ruler stack (dx, dy, Manhattan, Euclidean in um), pin access-direction tags, and BFS Mark-Net
// connectivity tracer across touching shapes on same layer or via-linked layers.
#include <QList>
#include <QPointF>
#include <QRectF>
#include <QSet>
#include <QString>

namespace layout {

struct Ruler {
    QPointF p0_um;
    QPointF p1_um;
    QString label;

    double dx() const;
    double dy() const;
    double manhattan() const;
    double euclidean() const;
};

struct NetShape {
    int id = 0;
    int layer = 0;
    QRectF box_um;
    bool isVia = false;
    int viaUpperLayer = -1;
};

class EditAids {
public:
    void addRuler(const QPointF& p0_um, const QPointF& p1_um, const QString& label = {});
    bool removeRuler(int index);
    void clearRulers();
    const QList<Ruler>& rulers() const { return rulers_; }

    // Traces all shapes electrically connected to seedShapeId (same-layer overlap/abutment or via link).
    static QSet<int> markNet(const QList<NetShape>& shapes, int seedShapeId);

    // Validates pin access direction ("N", "S", "E", "W", "ANY").
    static bool isValidPinAccessDir(const QString& dir);

private:
    QList<Ruler> rulers_;
};

}  // namespace layout
