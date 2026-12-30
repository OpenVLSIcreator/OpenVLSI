#include "layout/edit_aids.h"

#include <QQueue>
#include <cmath>

namespace layout {

double Ruler::dx() const { return std::fabs(p1_um.x() - p0_um.x()); }
double Ruler::dy() const { return std::fabs(p1_um.y() - p0_um.y()); }
double Ruler::manhattan() const { return dx() + dy(); }
double Ruler::euclidean() const { return std::hypot(dx(), dy()); }

void EditAids::addRuler(const QPointF& p0_um, const QPointF& p1_um, const QString& label) {
    rulers_.append({p0_um, p1_um, label});
}

bool EditAids::removeRuler(int index) {
    if (index < 0 || index >= rulers_.size()) return false;
    rulers_.removeAt(index);
    return true;
}

void EditAids::clearRulers() { rulers_.clear(); }

static bool touches(const QRectF& a, const QRectF& b) {
    constexpr double eps = 1e-9;
    return !(a.right() < b.left() - eps || b.right() < a.left() - eps ||
             a.bottom() < b.top() - eps || b.bottom() < a.top() - eps);
}

static bool connected(const NetShape& a, const NetShape& b) {
    if (!touches(a.box_um, b.box_um)) return false;
    if (a.layer == b.layer) return true;
    if (a.isVia && (a.viaUpperLayer == b.layer)) return true;
    if (b.isVia && (b.viaUpperLayer == a.layer)) return true;
    return false;
}

QSet<int> EditAids::markNet(const QList<NetShape>& shapes, int seedShapeId) {
    int seedIdx = -1;
    for (int i = 0; i < shapes.size(); ++i) {
        if (shapes[i].id == seedShapeId) { seedIdx = i; break; }
    }
    if (seedIdx < 0) return {};
    QSet<int> visited;
    QQueue<int> q;
    visited.insert(seedIdx);
    q.enqueue(seedIdx);
    while (!q.isEmpty()) {
        const int cur = q.dequeue();
        for (int i = 0; i < shapes.size(); ++i) {
            if (visited.contains(i)) continue;
            if (connected(shapes[cur], shapes[i])) {
                visited.insert(i);
                q.enqueue(i);
            }
        }
    }
    QSet<int> out;
    for (int idx : visited) out.insert(shapes[idx].id);
    return out;
}

bool EditAids::isValidPinAccessDir(const QString& dir) {
    const QString d = dir.trimmed().toUpper();
    return d == "N" || d == "S" || d == "E" || d == "W" || d == "ANY";
}

}  // namespace layout
