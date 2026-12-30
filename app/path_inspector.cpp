#include "app/path_inspector.h"

#include <QCheckBox>
#include <QComboBox>
#include <QEvent>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMap>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QRegularExpression>
#include <QTabWidget>
#include <QTableWidget>
#include <QToolTip>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <limits>

namespace app {

namespace {

bool isValidKind(const QString& kind) {
    return kind.isEmpty() || kind == "setup" || kind == "hold";
}

bool readFiniteDouble(const QJsonObject& obj, const QString& key, bool required, double fallback, double* out, QString* error) {
    if (!obj.contains(key)) {
        if (required) {
            if (error) *error = QString("Missing required number '%1'.").arg(key);
            return false;
        }
        *out = fallback;
        return true;
    }
    const QJsonValue v = obj.value(key);
    if (!v.isDouble() || !std::isfinite(v.toDouble())) {
        if (error) *error = QString("Field '%1' must be a finite number.").arg(key);
        return false;
    }
    *out = v.toDouble();
    return true;
}

bool compileWildcard(const QString& fieldName, const QString& glob, QRegularExpression* out, QString* error) {
    if (glob.isEmpty()) {
        *out = QRegularExpression();
        return true;
    }
    if (glob.contains(QChar('\0'))) {
        if (error) *error = QString("Invalid '%1' filter: pattern contains a null character.").arg(fieldName);
        return false;
    }
    // Qt turns malformed bracket expressions (e.g. "[abc", "[z-a]", "[]") into an invalid regex, caught below.
    const QString pattern = QRegularExpression::wildcardToRegularExpression(glob, QRegularExpression::NonPathWildcardConversion);
    const QRegularExpression re(pattern);
    if (!re.isValid()) {
        if (error) *error = QString("Invalid '%1' wildcard '%2': %3.").arg(fieldName, glob, re.errorString());
        return false;
    }
    *out = re;
    return true;
}

bool matchesAnyThrough(const TimingPath& p, const QRegularExpression& re) {
    const auto hit = [&re](const QString& s) { return !s.isEmpty() && re.match(s).hasMatch(); };
    if (hit(p.startpoint) || hit(p.endpoint) || hit(p.crpPoint)) return true;
    for (const PathPoint& pt : p.points) {
        if (hit(pt.displayName()) || hit(pt.instance) || hit(pt.pin) || hit(pt.net)) return true;
    }
    for (const QList<PathSegment>* list : {&p.launchClockSegs, &p.captureClockSegs, &p.dataSegs}) {
        for (const PathSegment& seg : *list) {
            if (hit(seg.fromName) || hit(seg.toName) || hit(seg.net)) return true;
        }
    }
    return false;
}

QString fmtNs(double v, int digits = 3) {
    if (!std::isfinite(v)) return "not known";
    return QString::number(v, 'f', digits) + " ns";
}

QString shortNode(const QString& name) {
    if (name.size() <= 18) return name;
    const int slash = name.lastIndexOf('/');
    if (slash > 0 && name.size() - slash - 1 <= 16) return "…/" + name.mid(slash + 1);
    return "…" + name.right(17);
}

QString effectiveCrpPoint(const TimingPath& p, QPointF* whereUm = nullptr) {
    if (!p.crpPoint.isEmpty()) {
        if (whereUm) {
            *whereUm = QPointF();
            for (const QList<PathSegment>* list : {&p.launchClockSegs, &p.captureClockSegs, &p.dataSegs}) {
                for (const PathSegment& s : *list) {
                    if (s.toName == p.crpPoint) {
                        *whereUm = s.toUm;
                        return p.crpPoint;
                    }
                    if (s.fromName == p.crpPoint) {
                        *whereUm = s.fromUm;
                        return p.crpPoint;
                    }
                }
            }
            for (const PathPoint& pt : p.points) {
                if (pt.displayName() == p.crpPoint || pt.instance == p.crpPoint || pt.pin == p.crpPoint) {
                    *whereUm = QPointF(pt.xUm, pt.yUm);
                    return p.crpPoint;
                }
            }
        }
        return p.crpPoint;
    }
    return detectCrpPoint(p, whereUm);
}

QStringList chainNodes(const QList<PathSegment>& segs, QList<QPointF>* coords) {
    QStringList nodes;
    if (coords) coords->clear();
    if (segs.isEmpty()) return nodes;
    nodes.append(segs.first().fromName);
    if (coords) coords->append(segs.first().fromUm);
    for (const PathSegment& s : segs) {
        nodes.append(s.toName);
        if (coords) coords->append(s.toUm);
    }
    return nodes;
}

void addTreeRow(QTreeWidget* tree, const QString& what, const QString& value, const QColor& fg = QColor()) {
    auto* item = new QTreeWidgetItem(tree);
    item->setText(0, what);
    item->setText(1, value);
    item->setToolTip(1, value);
    if (fg.isValid()) item->setForeground(1, fg);
}

bool matchNameExactOrPart(const QString& target, const QString& query) {
    if (target.isEmpty() || query.isEmpty()) return false;
    return target.compare(query, Qt::CaseInsensitive) == 0 ||
           target.startsWith(query + "/", Qt::CaseInsensitive);
}

bool pathMatchesSelection(const TimingPath& p, const QString& needle) {
    if (needle.isEmpty()) return false;
    if (matchNameExactOrPart(p.endpoint, needle) || matchNameExactOrPart(p.startpoint, needle) ||
        matchNameExactOrPart(p.crpPoint, needle) || p.id.compare(needle, Qt::CaseInsensitive) == 0) {
        return true;
    }
    for (const PathPoint& pt : p.points) {
        if (matchNameExactOrPart(pt.displayName(), needle) || matchNameExactOrPart(pt.instance, needle) ||
            matchNameExactOrPart(pt.net, needle)) {
            return true;
        }
    }
    for (const QList<PathSegment>* list : {&p.launchClockSegs, &p.captureClockSegs, &p.dataSegs}) {
        for (const PathSegment& s : *list) {
            if (matchNameExactOrPart(s.fromName, needle) || matchNameExactOrPart(s.toName, needle) ||
                matchNameExactOrPart(s.net, needle)) {
                return true;
            }
        }
    }
    return false;
}

QList<PathSegment> segsFromPoints(const QList<PathPoint>& pts, PathRole role) {
    QList<PathSegment> out;
    for (int i = 0; i + 1 < pts.size(); ++i) {
        const PathPoint& a = pts[i];
        const PathPoint& b = pts[i + 1];
        PathSegment seg;
        seg.fromName = a.displayName();
        seg.toName = b.displayName();
        seg.net = !a.net.isEmpty() ? a.net : b.net;
        seg.fromUm = QPointF(a.xUm, a.yUm);
        seg.toUm = QPointF(b.xUm, b.yUm);
        seg.delayNs = b.incrNs != 0.0 ? b.incrNs : (b.arrivalNs - a.arrivalNs);
        seg.isNet = (!a.net.isEmpty() && a.net == b.net);
        seg.role = role;
        out.append(seg);
    }
    return out;
}

}  // namespace

QString pathRoleName(PathRole role) {
    switch (role) {
    case PathRole::Data: return "Data path";
    case PathRole::LaunchClock: return "Launch clock";
    case PathRole::CaptureClock: return "Capture clock";
    case PathRole::Crp: return "CRP";
    }
    return "Data path";
}

QColor pathRoleColor(PathRole role, const Theme& theme) {
    switch (role) {
    case PathRole::Data: return theme.via;
    case PathRole::LaunchClock: return theme.pass;
    case PathRole::CaptureClock: return theme.fail;
    case PathRole::Crp: return theme.warn;
    }
    return theme.via;
}

QString PathPoint::displayName() const {
    if (!instance.isEmpty() && !pin.isEmpty()) return instance + "/" + pin;
    if (!pin.isEmpty()) return pin;
    return instance;
}

QJsonObject PathPoint::toJson() const {
    return {
        {"instance", instance},
        {"cell", cell},
        {"pin", pin},
        {"net", net},
        {"x_um", xUm},
        {"y_um", yUm},
        {"arrival_ns", arrivalNs},
        {"incr_ns", incrNs},
        {"slew_ns", slewNs},
        {"cap_pf", capPf},
        {"edge", edge},
        {"role", pathRoleName(role)},
        {"is_crp", isCrp},
    };
}

bool PathPoint::fromJson(const QJsonObject& obj, PathPoint* out, QString* error) {
    if (!out) return false;
    PathPoint pt;
    pt.instance = obj.value("instance").toString();
    pt.cell = obj.value("cell").toString();
    pt.pin = obj.value("pin").toString();
    pt.net = obj.value("net").toString();
    pt.edge = obj.value("edge").toString();
    pt.isCrp = obj.value("is_crp").toBool(false);
    if (!readFiniteDouble(obj, "x_um", false, 0.0, &pt.xUm, error) ||
        !readFiniteDouble(obj, "y_um", false, 0.0, &pt.yUm, error) ||
        !readFiniteDouble(obj, "arrival_ns", false, 0.0, &pt.arrivalNs, error) ||
        !readFiniteDouble(obj, "incr_ns", false, 0.0, &pt.incrNs, error) ||
        !readFiniteDouble(obj, "slew_ns", false, 0.0, &pt.slewNs, error) ||
        !readFiniteDouble(obj, "cap_pf", false, -1.0, &pt.capPf, error)) {
        return false;
    }
    if (obj.contains("role") && !obj.value("role").isString()) {
        if (error) *error = "Field 'role' must be a string.";
        return false;
    }
    const QString roleStr = obj.value("role").toString().toLower();
    if (roleStr.isEmpty() || roleStr == "data" || roleStr == "data path") pt.role = PathRole::Data;
    else if (roleStr == "launch" || roleStr == "launch clock") pt.role = PathRole::LaunchClock;
    else if (roleStr == "capture" || roleStr == "capture clock") pt.role = PathRole::CaptureClock;
    else if (roleStr == "crp") pt.role = PathRole::Crp;
    else {
        if (error) *error = QString("Unknown path point role '%1'. Use data, launch clock, capture clock, or crp.").arg(roleStr);
        return false;
    }
    *out = std::move(pt);
    return true;
}

QJsonObject PathSegment::toJson() const {
    return {
        {"from", fromName},
        {"to", toName},
        {"net", net},
        {"from_um", QJsonArray{fromUm.x(), fromUm.y()}},
        {"to_um", QJsonArray{toUm.x(), toUm.y()}},
        {"delay_ns", delayNs},
        {"is_net", isNet},
        {"role", pathRoleName(role)},
    };
}

bool PathSegment::fromJson(const QJsonObject& obj, PathSegment* out, QString* error) {
    if (!out) return false;
    PathSegment seg;
    seg.fromName = obj.value("from").toString();
    seg.toName = obj.value("to").toString();
    seg.net = obj.value("net").toString();
    seg.isNet = obj.value("is_net").toBool(false);
    if (!readFiniteDouble(obj, "delay_ns", false, 0.0, &seg.delayNs, error)) return false;
    const auto readPt = [error](const QJsonObject& o, const QString& key, QPointF* p) {
        if (!o.contains(key)) {
            *p = QPointF();
            return true;
        }
        const QJsonValue v = o.value(key);
        if (!v.isArray()) {
            if (error) *error = QString("Field '%1' must be a two-number [x, y] array.").arg(key);
            return false;
        }
        const QJsonArray arr = v.toArray();
        if (arr.size() != 2 || !arr[0].isDouble() || !arr[1].isDouble() ||
            !std::isfinite(arr[0].toDouble()) || !std::isfinite(arr[1].toDouble())) {
            if (error) *error = QString("Field '%1' must contain two finite numbers [x, y].").arg(key);
            return false;
        }
        *p = QPointF(arr[0].toDouble(), arr[1].toDouble());
        return true;
    };
    if (!readPt(obj, "from_um", &seg.fromUm) || !readPt(obj, "to_um", &seg.toUm)) return false;
    if (obj.contains("role") && !obj.value("role").isString()) {
        if (error) *error = "Field 'role' must be a string.";
        return false;
    }
    const QString roleStr = obj.value("role").toString().toLower();
    if (roleStr.isEmpty() || roleStr == "data" || roleStr == "data path") seg.role = PathRole::Data;
    else if (roleStr == "launch" || roleStr == "launch clock") seg.role = PathRole::LaunchClock;
    else if (roleStr == "capture" || roleStr == "capture clock") seg.role = PathRole::CaptureClock;
    else if (roleStr == "crp") seg.role = PathRole::Crp;
    else {
        if (error) *error = QString("Unknown path segment role '%1'. Use data, launch clock, capture clock, or crp.").arg(roleStr);
        return false;
    }
    *out = std::move(seg);
    return true;
}

QString detectCrpPoint(const TimingPath& path, QPointF* whereUm) {
    QList<QPointF> launchCoords, captureCoords;
    const QStringList launchNodes = chainNodes(path.launchClockSegs, &launchCoords);
    const QStringList captureNodes = chainNodes(path.captureClockSegs, &captureCoords);
    const int n = std::min(launchNodes.size(), captureNodes.size());
    int lastShared = -1;
    for (int i = 0; i < n; ++i) {
        if (!launchNodes[i].isEmpty() && launchNodes[i] == captureNodes[i]) lastShared = i;
        else break;
    }
    // Require at least one shared downstream clock node beyond the root (index >= 1) to call it a reconvergence point.
    if (lastShared >= 1) {
        if (whereUm) *whereUm = launchCoords[lastShared];
        return launchNodes[lastShared];
    }
    // Fallback: explicit CRP flag on a point
    for (const PathPoint& pt : path.points) {
        if (pt.isCrp) {
            if (whereUm) *whereUm = QPointF(pt.xUm, pt.yUm);
            return pt.displayName();
        }
    }
    if (whereUm) *whereUm = QPointF();
    return {};
}

bool TimingPath::hasCrp() const {
    return !effectiveCrpPoint(*this).isEmpty() || std::fabs(crpNs) > 1e-12;
}

QList<PathOverlaySeg> TimingPath::overlaySegments(const Theme& theme) const {
    QList<PathOverlaySeg> out;
    const auto appendSegs = [&out, &theme](const QList<PathSegment>& segs, PathRole role) {
        const QColor color = pathRoleColor(role, theme);
        for (const PathSegment& s : segs) {
            PathOverlaySeg ov;
            ov.fromUm = s.fromUm;
            ov.toUm = s.toUm;
            ov.role = role;
            ov.color = color;
            ov.delayNs = s.delayNs;
            ov.label = s.net.isEmpty() ? QString("%1 -> %2").arg(s.fromName, s.toName) : s.net;
            ov.isCrpMarker = false;
            out.append(ov);
        }
    };
    appendSegs(launchClockSegs, PathRole::LaunchClock);
    appendSegs(captureClockSegs, PathRole::CaptureClock);
    if (!dataSegs.isEmpty()) {
        appendSegs(dataSegs, PathRole::Data);
    } else if (points.size() >= 2) {
        appendSegs(segsFromPoints(points, PathRole::Data), PathRole::Data);
    }
    QPointF crpUm;
    const QString crp = effectiveCrpPoint(*this, &crpUm);
    if (!crp.isEmpty() || std::fabs(crpNs) > 1e-12) {
        PathOverlaySeg marker;
        marker.fromUm = crpUm;
        marker.toUm = crpUm;
        marker.role = PathRole::Crp;
        marker.color = pathRoleColor(PathRole::Crp, theme);
        marker.delayNs = crpNs;
        marker.label = crp.isEmpty() ? QString("CRP (%1)").arg(fmtNs(crpNs))
                                     : QString("CRP: %1 (%2)").arg(crp, fmtNs(crpNs));
        marker.isCrpMarker = true;
        out.append(marker);
    }
    return out;
}

QJsonObject TimingPath::toJson() const {
    const auto segsToJson = [](const QList<PathSegment>& segs) {
        QJsonArray arr;
        for (const PathSegment& s : segs) arr.append(s.toJson());
        return arr;
    };
    QJsonArray pts;
    for (const PathPoint& p : points) pts.append(p.toJson());
    return {
        {"id", id},
        {"kind", kind},
        {"group", group},
        {"startpoint", startpoint},
        {"endpoint", endpoint},
        {"launch_clock", launchClock},
        {"capture_clock", captureClock},
        {"delay_type", delayType},
        {"slack_ns", slackNs},
        {"arrival_ns", arrivalNs},
        {"required_ns", requiredNs},
        {"crp_ns", crpNs},
        {"crp_point", crpPoint},
        {"launch_clock_segs", segsToJson(launchClockSegs)},
        {"capture_clock_segs", segsToJson(captureClockSegs)},
        {"data_segs", segsToJson(dataSegs)},
        {"points", pts},
    };
}

bool TimingPath::fromJson(const QJsonObject& obj, TimingPath* out, QString* error) {
    if (!out) return false;
    TimingPath p;
    p.id = obj.value("id").toString();
    p.kind = obj.contains("kind") ? obj.value("kind").toString().toLower() : "setup";
    if (p.kind != "setup" && p.kind != "hold") {
        if (error) *error = QString("Invalid timing path kind '%1'. Use 'setup' or 'hold'.").arg(p.kind);
        return false;
    }
    p.group = obj.value("group").toString();
    p.startpoint = obj.value("startpoint").toString();
    p.endpoint = obj.value("endpoint").toString();
    if (p.endpoint.trimmed().isEmpty()) {
        if (error) *error = "Timing path is missing an endpoint name.";
        return false;
    }
    const QString fallbackClock = obj.value("clock").toString();
    p.launchClock = obj.contains("launch_clock") ? obj.value("launch_clock").toString() : fallbackClock;
    p.captureClock = obj.contains("capture_clock") ? obj.value("capture_clock").toString() : fallbackClock;
    p.delayType = obj.contains("delay_type") ? obj.value("delay_type").toString() : (p.kind == "hold" ? "min" : "max");
    p.crpPoint = obj.value("crp_point").toString();
    if (!readFiniteDouble(obj, "slack_ns", true, 0.0, &p.slackNs, error) ||
        !readFiniteDouble(obj, "arrival_ns", false, 0.0, &p.arrivalNs, error) ||
        !readFiniteDouble(obj, "required_ns", false, 0.0, &p.requiredNs, error) ||
        !readFiniteDouble(obj, "crp_ns", false, 0.0, &p.crpNs, error)) {
        return false;
    }
    const auto readSegArray = [error](const QJsonObject& o, const QString& key, PathRole defaultRole, QList<PathSegment>* dst) {
        if (!o.contains(key)) return true;
        const QJsonValue v = o.value(key);
        if (!v.isArray()) {
            if (error) *error = QString("Field '%1' must be a JSON array.").arg(key);
            return false;
        }
        for (const QJsonValue& item : v.toArray()) {
            if (!item.isObject()) {
                if (error) *error = QString("Each entry in '%1' must be a JSON object.").arg(key);
                return false;
            }
            PathSegment seg;
            QJsonObject segObj = item.toObject();
            if (!segObj.contains("role")) segObj.insert("role", pathRoleName(defaultRole));
            if (!PathSegment::fromJson(segObj, &seg, error)) return false;
            dst->append(seg);
        }
        return true;
    };
    if (!readSegArray(obj, "launch_clock_segs", PathRole::LaunchClock, &p.launchClockSegs) ||
        !readSegArray(obj, "capture_clock_segs", PathRole::CaptureClock, &p.captureClockSegs) ||
        !readSegArray(obj, "data_segs", PathRole::Data, &p.dataSegs)) {
        return false;
    }
    const QString ptsKey = obj.contains("points") ? "points" : (obj.contains("steps") ? "steps" : QString());
    if (!ptsKey.isEmpty()) {
        const QJsonValue v = obj.value(ptsKey);
        if (!v.isArray()) {
            if (error) *error = QString("Field '%1' must be a JSON array.").arg(ptsKey);
            return false;
        }
        for (const QJsonValue& item : v.toArray()) {
            if (!item.isObject()) {
                if (error) *error = QString("Each entry in '%1' must be a JSON object.").arg(ptsKey);
                return false;
            }
            const QJsonObject ptObj = item.toObject();
            PathPoint pt;
            if (!PathPoint::fromJson(ptObj, &pt, error)) return false;
            if (!ptObj.contains("incr_ns") && !p.points.isEmpty()) {
                pt.incrNs = pt.arrivalNs - p.points.last().arrivalNs;
            }
            p.points.append(pt);
        }
    }
    if (p.dataSegs.isEmpty() && p.points.size() >= 2) {
        p.dataSegs = segsFromPoints(p.points, PathRole::Data);
    }
    if (p.crpPoint.isEmpty()) {
        p.crpPoint = detectCrpPoint(p);
    }
    if (p.id.isEmpty()) {
        p.id = QString("%1:%2->%3").arg(p.kind, p.startpoint, p.endpoint);
    }
    *out = std::move(p);
    return true;
}

QList<TimingPath> filterPaths(const QList<TimingPath>& paths,
                              const QString& fromGlob,
                              const QString& throughGlob,
                              const QString& toGlob,
                              const QString& kind,
                              const QString& clock,
                              QString* error,
                              bool* ok) {
    if (ok) *ok = false;
    if (error) error->clear();

    const QString normKind = kind.trimmed().toLower();
    if (!isValidKind(normKind)) {
        if (error) *error = QString("Invalid path kind '%1'. Use 'setup', 'hold', or leave blank for both.").arg(kind);
        return {};
    }

    QRegularExpression fromRe, throughRe, toRe, clockRe;
    if (!compileWildcard("from", fromGlob.trimmed(), &fromRe, error) ||
        !compileWildcard("through", throughGlob.trimmed(), &throughRe, error) ||
        !compileWildcard("to", toGlob.trimmed(), &toRe, error) ||
        !compileWildcard("clock", clock.trimmed(), &clockRe, error)) {
        return {};
    }

    QList<TimingPath> out;
    for (const TimingPath& p : paths) {
        if (!normKind.isEmpty() && p.kind.compare(normKind, Qt::CaseInsensitive) != 0) continue;
        if (!fromGlob.trimmed().isEmpty() && !fromRe.match(p.startpoint).hasMatch()) continue;
        if (!toGlob.trimmed().isEmpty() && !toRe.match(p.endpoint).hasMatch()) continue;
        if (!clock.trimmed().isEmpty()) {
            const bool lMatch = clockRe.match(p.launchClock).hasMatch();
            const bool cMatch = clockRe.match(p.captureClock).hasMatch();
            if (!lMatch && !cMatch) continue;
        }
        if (!throughGlob.trimmed().isEmpty() && !matchesAnyThrough(p, throughRe)) continue;
        out.append(p);
    }
    if (ok) *ok = true;
    return out;
}

// ---- PathDiagramWidget

PathDiagramWidget::PathDiagramWidget(QWidget* parent) : QWidget(parent) {
    setMouseTracking(true);
    setAccessibleName("Timing path schematic");
    setToolTip("Colour-coded path schematic: launch clock, data path, capture clock, and clock reconvergence point.");
    connect(Theme::notifier(), SIGNAL(changed()), this, SLOT(update()));
}

void PathDiagramWidget::setPath(const TimingPath& path) {
    path_ = path;
    hasPath_ = true;
    hovered_ = -1;
    update();
}

void PathDiagramWidget::clear() {
    path_ = TimingPath();
    hasPath_ = false;
    hasCrpMarker_ = false;
    crpMarkerPos_ = QPointF();
    hitItems_.clear();
    hovered_ = -1;
    update();
}

QString PathDiagramWidget::tooltipAt(const QPointF& pos) const {
    for (int i = hitItems_.size() - 1; i >= 0; --i) {
        if (hitItems_[i].area.contains(pos)) return hitItems_[i].tooltip;
    }
    return {};
}

void PathDiagramWidget::rebuildAndPaint(QPainter* painter) {
    const Theme& t = Theme::current();
    QPainter& p = *painter;
    p.setRenderHint(QPainter::Antialiasing, true);
    p.fillRect(rect(), t.field);
    p.setPen(QPen(t.line, 1));
    p.drawRect(rect().adjusted(0, 0, -1, -1));

    const QString hoveredName = (hovered_ >= 0 && hovered_ < hitItems_.size()) ? hitItems_[hovered_].name : QString();
    hitItems_.clear();
    hasCrpMarker_ = false;
    crpMarkerPos_ = QPointF();

    QFont small = font();
    small.setPixelSize(10);
    p.setFont(small);

    if (!hasPath_) {
        p.setPen(t.muted);
        p.drawText(rect(), Qt::AlignCenter, "Select a timing path to view its schematic.");
        return;
    }

    const QColor dataCol = pathRoleColor(PathRole::Data, t);
    const QColor launchCol = pathRoleColor(PathRole::LaunchClock, t);
    const QColor captureCol = pathRoleColor(PathRole::CaptureClock, t);
    const QColor crpCol = pathRoleColor(PathRole::Crp, t);

    // Legend strip across top
    const struct { const char* label; QColor color; Qt::PenStyle style; } legend[] = {
        {"Launch clk", launchCol, Qt::DashLine},
        {"Data", dataCol, Qt::SolidLine},
        {"Capture clk", captureCol, Qt::DashDotLine},
        {"CRP", crpCol, Qt::SolidLine},
    };
    int lx = 10;
    const int ly = 14;
    for (const auto& item : legend) {
        if (QString(item.label) == "CRP") {
            QPolygonF diamond;
            diamond << QPointF(lx + 5, ly - 5) << QPointF(lx + 10, ly)
                    << QPointF(lx + 5, ly + 5) << QPointF(lx, ly);
            p.setPen(QPen(t.dark ? t.window.darker(180) : t.ink, 1));
            p.setBrush(item.color);
            p.drawPolygon(diamond);
            p.setBrush(Qt::NoBrush);
        } else {
            p.setPen(QPen(item.color, 2.5, item.style));
            p.drawLine(lx, ly, lx + 14, ly);
        }
        p.setPen(t.ink);
        const QString text = QString::fromLatin1(item.label);
        const int tw = p.fontMetrics().horizontalAdvance(text);
        p.drawText(lx + 18, ly + 4, text);
        lx += 18 + tw + 14;
    }

    // Lane geometry
    const double leftPad = 88.0;
    const double rightPad = 24.0;
    const double usableW = std::max(80.0, width() - leftPad - rightPad);
    const double topY = 48.0;
    const double bottomY = std::max(topY + 90.0, double(height()) - 28.0);
    const double launchY = topY + (bottomY - topY) * 0.16;
    const double dataY = topY + (bottomY - topY) * 0.52;
    const double captureY = topY + (bottomY - topY) * 0.86;

    // Subtle horizontal lane guides and labels
    const struct { const char* name; double y; QColor col; } lanes[] = {
        {"Launch clk", launchY, launchCol},
        {"Data path", dataY, dataCol},
        {"Capture clk", captureY, captureCol},
    };
    for (const auto& lane : lanes) {
        p.setPen(QPen(t.line, 1, Qt::DotLine));
        p.drawLine(QPointF(leftPad, lane.y), QPointF(width() - rightPad, lane.y));
        p.setPen(lane.col);
        p.drawText(QRectF(8, lane.y - 8, leftPad - 14, 16), Qt::AlignRight | Qt::AlignVCenter, QString::fromLatin1(lane.name));
    }

    const QList<PathSegment> dataSegs = !path_.dataSegs.isEmpty()
                                            ? path_.dataSegs
                                            : segsFromPoints(path_.points, PathRole::Data);
    const QString crpName = effectiveCrpPoint(path_);

    const auto drawLane = [&](const QList<PathSegment>& segs,
                              const QString& fallbackFrom,
                              const QString& fallbackTo,
                              double y,
                              const QColor& col,
                              Qt::PenStyle penStyle,
                              PathRole role,
                              QMap<QString, QPointF>* nodePositions) {
        if (segs.isEmpty()) {
            // Draw minimal annotated stub so launch/capture clock roles are always visually distinguished.
            const QPointF a(leftPad, y);
            const QPointF b(leftPad + usableW, y);
            p.setPen(QPen(col, 2.0, penStyle));
            p.drawLine(a, b);
            p.setBrush(col);
            p.drawRect(QRectF(a.x() - 3.5, a.y() - 3.5, 7, 7));
            p.drawRect(QRectF(b.x() - 3.5, b.y() - 3.5, 7, 7));
            p.setBrush(Qt::NoBrush);
            p.setPen(t.muted);
            const QString mid = fallbackFrom.isEmpty() ? fallbackTo : fallbackFrom;
            p.drawText(QRectF(a.x() + 6, y - 16, usableW - 12, 14), Qt::AlignCenter, mid.isEmpty() ? pathRoleName(role) : shortNode(mid));
            if (nodePositions && !fallbackFrom.isEmpty()) nodePositions->insert(fallbackFrom, a);
            if (nodePositions && !fallbackTo.isEmpty()) nodePositions->insert(fallbackTo, b);
            hitItems_.append({QRectF(a.x(), y - 8, usableW, 16), mid, QString("%1: %2").arg(pathRoleName(role), mid), role});
            return;
        }
        const int count = segs.size();
        const double stepX = usableW / std::max(1, count);
        for (int i = 0; i < count; ++i) {
            const PathSegment& s = segs[i];
            const QPointF a(leftPad + i * stepX, y);
            const QPointF b(leftPad + (i + 1) * stepX, y);
            if (nodePositions) {
                if (!s.fromName.isEmpty()) nodePositions->insert(s.fromName, a);
                if (!s.toName.isEmpty()) nodePositions->insert(s.toName, b);
            }
            p.setPen(QPen(col, role == PathRole::Data ? 2.8 : 2.2, penStyle));
            p.drawLine(a, b);

            // Delay annotation above segment
            const QString delayStr = QString("+%1").arg(QString::number(s.delayNs, 'f', 3));
            p.setPen(t.ink);
            p.drawText(QRectF(a.x(), y - 16, stepX, 13), Qt::AlignCenter, delayStr);

            // Net/segment label below when wide enough
            if (stepX >= 48 && !s.net.isEmpty()) {
                p.setPen(t.muted);
                p.drawText(QRectF(a.x() + 2, y + 6, stepX - 4, 13), Qt::AlignCenter, shortNode(s.net));
            }
            const QString tip = QString("%1\n%2 -> %3%4\nDelay: %5")
                                    .arg(pathRoleName(role), s.fromName, s.toName,
                                         s.net.isEmpty() ? QString() : QString("\nNet: %1").arg(s.net),
                                         fmtNs(s.delayNs));
            hitItems_.append({QRectF(a.x(), y - 10, stepX, 20), s.net.isEmpty() ? s.toName : s.net, tip, role});
        }
        // Draw nodes along the lane
        for (int i = 0; i <= count; ++i) {
            const QString nodeName = (i == 0) ? segs.first().fromName : segs[i - 1].toName;
            const QPointF pt(leftPad + i * stepX, y);
            const bool isHover = (!hoveredName.isEmpty() && hoveredName == nodeName);
            p.setPen(QPen(t.dark ? t.field : t.ink, isHover ? 2.0 : 1.0));
            p.setBrush(col);
            if (role == PathRole::Data) {
                p.drawEllipse(pt, isHover ? 5.0 : 4.0, isHover ? 5.0 : 4.0);
            } else if (role == PathRole::LaunchClock) {
                p.drawRect(QRectF(pt.x() - 3.8, pt.y() - 3.8, 7.6, 7.6));
            } else {
                QPolygonF tri;
                tri << QPointF(pt.x(), pt.y() - 4.5) << QPointF(pt.x() + 4.5, pt.y() + 3.5) << QPointF(pt.x() - 4.5, pt.y() + 3.5);
                p.drawPolygon(tri);
            }
            if ((i == 0 || i == count || stepX >= 68) && !nodeName.isEmpty()) {
                p.setPen(t.ink);
                p.drawText(QRectF(pt.x() - 46, y + (role == PathRole::CaptureClock ? 7 : 18), 92, 13),
                           Qt::AlignCenter, shortNode(nodeName));
            }
            const QString tip = QString("%1 node: %2").arg(pathRoleName(role), nodeName);
            hitItems_.append({QRectF(pt.x() - 7, y - 7, 14, 14), nodeName, tip, role});
        }
        p.setBrush(Qt::NoBrush);
    };

    QMap<QString, QPointF> launchNodes, captureNodes, dataNodes;
    drawLane(path_.launchClockSegs, path_.launchClock, path_.startpoint, launchY, launchCol, Qt::DashLine, PathRole::LaunchClock, &launchNodes);
    drawLane(dataSegs, path_.startpoint, path_.endpoint, dataY, dataCol, Qt::SolidLine, PathRole::Data, &dataNodes);
    drawLane(path_.captureClockSegs, path_.captureClock, path_.endpoint, captureY, captureCol, Qt::DashDotLine, PathRole::CaptureClock, &captureNodes);

    // Subtle vertical tie-lines connecting launch FF clock -> data start, and data end -> capture FF clock
    p.setPen(QPen(t.muted, 1.0, Qt::DotLine));
    p.drawLine(QPointF(leftPad, launchY + 4), QPointF(leftPad, dataY - 4));
    p.drawLine(QPointF(leftPad + usableW, dataY + 4), QPointF(leftPad + usableW, captureY - 4));

    // CRP marker connecting launch and capture clock lanes at the reconvergence node
    if (!crpName.isEmpty() || std::fabs(path_.crpNs) > 1e-12) {
        double crpX = leftPad + usableW * 0.25;
        QPointF lPos, cPos;
        const bool hasL = launchNodes.contains(crpName);
        const bool hasC = captureNodes.contains(crpName);
        if (hasL && hasC) {
            lPos = launchNodes.value(crpName);
            cPos = captureNodes.value(crpName);
            crpX = (lPos.x() + cPos.x()) * 0.5;
        } else if (hasL) {
            lPos = launchNodes.value(crpName);
            crpX = lPos.x();
            cPos = QPointF(crpX, captureY);
        } else if (hasC) {
            cPos = captureNodes.value(crpName);
            crpX = cPos.x();
            lPos = QPointF(crpX, launchY);
        } else {
            lPos = QPointF(crpX, launchY);
            cPos = QPointF(crpX, captureY);
        }
        p.setPen(QPen(crpCol, 1.8, Qt::DashLine));
        p.drawLine(lPos, cPos);
        const QPointF mid(crpX, (launchY + dataY) * 0.5);
        crpMarkerPos_ = mid;
        hasCrpMarker_ = true;

        const QColor outline = t.dark ? t.window.darker(180) : t.ink;
        p.setPen(QPen(outline, 1.5));
        p.setBrush(crpCol);
        for (const QPointF& anchor : {lPos, mid, cPos}) {
            const double r = (anchor == mid) ? 7.0 : 5.0;
            QPolygonF diamond;
            diamond << QPointF(anchor.x(), anchor.y() - r)
                    << QPointF(anchor.x() + r, anchor.y())
                    << QPointF(anchor.x(), anchor.y() + r)
                    << QPointF(anchor.x() - r, anchor.y());
            p.drawPolygon(diamond);
        }
        p.setBrush(Qt::NoBrush);
        const QString crpLabel = crpName.isEmpty()
                                     ? QString("CRP %1").arg(fmtNs(path_.crpNs))
                                     : QString("CRP: %1 (%2)").arg(shortNode(crpName), fmtNs(path_.crpNs));
        const QRectF lblBox(mid.x() + 10, mid.y() - 9, std::max(80.0, width() - mid.x() - 18), 18);
        p.setPen(crpCol);
        p.drawText(lblBox, Qt::AlignLeft | Qt::AlignVCenter, crpLabel);
        const QString tip = QString("Clock reconvergence point (CRP)\nNode: %1\nAdjustment: %2")
                                .arg(crpName.isEmpty() ? "(unspecified)" : crpName, fmtNs(path_.crpNs));
        hitItems_.append({QRectF(mid.x() - 9, mid.y() - 9, 18, 18), crpName.isEmpty() ? "CRP" : crpName, tip, PathRole::Crp});
    }

    // Slack badge at top-right
    const bool failing = path_.slackNs < 0.0;
    const QString slackBadge = QString("%1  slack %2").arg(path_.kind.toUpper(), fmtNs(path_.slackNs));
    const int bw = p.fontMetrics().horizontalAdvance(slackBadge) + 12;
    const QRect badgeRect(width() - bw - 8, 5, bw, 18);
    p.fillRect(badgeRect, failing ? t.fail : t.pass);
    p.setPen(t.dark ? t.field : QColor(Qt::white));
    p.drawText(badgeRect, Qt::AlignCenter, slackBadge);
}

void PathDiagramWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    rebuildAndPaint(&p);
}

void PathDiagramWidget::mouseMoveEvent(QMouseEvent* event) {
    int found = -1;
    for (int i = hitItems_.size() - 1; i >= 0; --i) {
        if (hitItems_[i].area.contains(event->position())) {
            found = i;
            break;
        }
    }
    if (found != hovered_) {
        hovered_ = found;
        update();
    }
    if (found >= 0) {
        QToolTip::showText(event->globalPosition().toPoint(), hitItems_[found].tooltip, this);
    } else {
        QToolTip::hideText();
    }
    QWidget::mouseMoveEvent(event);
}

void PathDiagramWidget::mousePressEvent(QMouseEvent* event) {
    for (int i = hitItems_.size() - 1; i >= 0; --i) {
        if (hitItems_[i].area.contains(event->position())) {
            emit nodeClicked(hitItems_[i].name, hitItems_[i].role);
            break;
        }
    }
    QWidget::mousePressEvent(event);
}

void PathDiagramWidget::leaveEvent(QEvent* event) {
    if (hovered_ != -1) {
        hovered_ = -1;
        update();
    }
    QWidget::leaveEvent(event);
}

// ---- PathInspector

PathInspector::PathInspector(QWidget* parent) : QWidget(parent) {
    setAccessibleName("Path inspector");
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(4, 4, 4, 4);
    root->setSpacing(4);

    // Filter controls
    auto* grid = new QGridLayout;
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setSpacing(4);

    fromEdit_ = new QLineEdit;
    fromEdit_->setPlaceholderText("from (*, ?)");
    fromEdit_->setAccessibleName("From filter");

    throughEdit_ = new QLineEdit;
    throughEdit_->setPlaceholderText("through (*, ?)");
    throughEdit_->setAccessibleName("Through filter");

    toEdit_ = new QLineEdit;
    toEdit_->setPlaceholderText("to (*, ?)");
    toEdit_->setAccessibleName("To filter");

    kindCombo_ = new QComboBox;
    kindCombo_->addItems({"all", "setup", "hold"});
    kindCombo_->setAccessibleName("Path kind");

    clockEdit_ = new QLineEdit;
    clockEdit_->setPlaceholderText("clock (*, ?)");
    clockEdit_->setAccessibleName("Clock filter");

    auto* applyBtn = new QPushButton("Apply");
    applyBtn->setProperty("api", "layout_view_slacks");
    applyBtn->setAutoDefault(false);
    applyBtn->setAccessibleName("Apply path filters");

    auto* clearBtn = new QPushButton("Clear");
    clearBtn->setProperty("api", "layout_view_slacks");
    clearBtn->setAutoDefault(false);
    clearBtn->setAccessibleName("Clear path filters");

    followCheck_ = new QCheckBox("Follow selection");
    followCheck_->setProperty("api", "layout_view_slacks");
    followCheck_->setAccessibleName("Follow selection");
    followCheck_->setToolTip("Automatically select the matching timing path when an instance, pin, or net is selected.");

    grid->addWidget(new QLabel("From"), 0, 0);
    grid->addWidget(fromEdit_, 0, 1);
    grid->addWidget(new QLabel("Through"), 0, 2);
    grid->addWidget(throughEdit_, 0, 3);
    grid->addWidget(new QLabel("To"), 0, 4);
    grid->addWidget(toEdit_, 0, 5);
    grid->addWidget(new QLabel("Kind"), 1, 0);
    grid->addWidget(kindCombo_, 1, 1);
    grid->addWidget(new QLabel("Clock"), 1, 2);
    grid->addWidget(clockEdit_, 1, 3);
    auto* btnRow = new QHBoxLayout;
    btnRow->addWidget(applyBtn);
    btnRow->addWidget(clearBtn);
    btnRow->addWidget(followCheck_);
    grid->addLayout(btnRow, 1, 4, 1, 2);
    root->addLayout(grid);

    errorLabel_ = new QLabel;
    errorLabel_->setProperty("role", "error");
    errorLabel_->setWordWrap(true);
    errorLabel_->hide();
    root->addWidget(errorLabel_);

    pathTable_ = new QTableWidget(0, 5);
    pathTable_->setAccessibleName("Filtered timing paths");
    pathTable_->setHorizontalHeaderLabels({"Slack ns", "Kind", "Startpoint", "Endpoint", "Launch / Capture"});
    pathTable_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    pathTable_->horizontalHeader()->setStretchLastSection(true);
    pathTable_->verticalHeader()->hide();
    pathTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    pathTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
    pathTable_->setSelectionMode(QAbstractItemView::SingleSelection);
    pathTable_->setMaximumHeight(130);
    root->addWidget(pathTable_);

    diagram_ = new PathDiagramWidget;
    root->addWidget(diagram_);

    tabs_ = new QTabWidget;
    tabs_->setAccessibleName("Path detail tabs");

    summaryTree_ = new QTreeWidget;
    summaryTree_->setHeaderLabels({"Item", "Value"});
    summaryTree_->setRootIsDecorated(false);
    summaryTree_->setAccessibleName("Path summary");
    summaryTree_->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    tabs_->addTab(summaryTree_, "Summary");

    clockTree_ = new QTreeWidget;
    clockTree_->setHeaderLabels({"Branch", "From", "To", "Net", "Delay ns"});
    clockTree_->setRootIsDecorated(false);
    clockTree_->setAccessibleName("Clock path");
    clockTree_->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    tabs_->addTab(clockTree_, "Clock Path");

    dataTree_ = new QTreeWidget;
    dataTree_->setHeaderLabels({"Point", "Cell", "Net", "Incr ns", "Arrival ns", "Slew ns", "Cap pF"});
    dataTree_->setRootIsDecorated(false);
    dataTree_->setAccessibleName("Data path");
    dataTree_->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    tabs_->addTab(dataTree_, "Data Path");

    root->addWidget(tabs_, 1);

    connect(applyBtn, &QPushButton::clicked, this, [this] { applyFilter(); });
    connect(clearBtn, &QPushButton::clicked, this, [this] { clearFilters(); });
    for (QLineEdit* e : {fromEdit_, throughEdit_, toEdit_, clockEdit_}) {
        connect(e, &QLineEdit::returnPressed, this, [this] { applyFilter(); });
    }
    connect(kindCombo_, &QComboBox::currentIndexChanged, this, [this] {
        if (!quiet_) applyFilter();
    });
    connect(followCheck_, &QCheckBox::toggled, this, [this](bool on) {
        emit followSelectionChanged(on);
    });
    connect(pathTable_, &QTableWidget::currentCellChanged, this, [this](int row) {
        if (!quiet_ && row >= 0) selectPath(row);
    });
    connect(pathTable_, &QTableWidget::cellClicked, this, [this](int row) {
        if (!quiet_ && row >= 0) selectPath(row);
    });
}

void PathInspector::setPaths(const QList<TimingPath>& paths) {
    allPaths_ = paths;
    applyFilter();
}

void PathInspector::setFilters(const QString& fromGlob,
                               const QString& throughGlob,
                               const QString& toGlob,
                               const QString& kind,
                               const QString& clock) {
    quiet_ = true;
    fromEdit_->setText(fromGlob);
    throughEdit_->setText(throughGlob);
    toEdit_->setText(toGlob);
    clockEdit_->setText(clock);
    const QString k = kind.trimmed().toLower();
    if (k.isEmpty() || k == "all") kindCombo_->setCurrentIndex(0);
    else if (k == "setup") kindCombo_->setCurrentIndex(1);
    else if (k == "hold") kindCombo_->setCurrentIndex(2);
    else {
        quiet_ = false;
        const QString err = QString("Invalid path kind '%1'. Use 'setup', 'hold', or 'all'.").arg(kind);
        showError(err);
        filteredPaths_.clear();
        currentIndex_ = -1;
        populateTable();
        clearSelectionDetails();
        emit filterError(err);
        return;
    }
    quiet_ = false;
    applyFilter();
}

bool PathInspector::applyFilter(QString* error) {
    const QString kind = kindCombo_->currentIndex() == 0 ? QString() : kindCombo_->currentText();
    QString err;
    bool ok = false;
    const QList<TimingPath> result = filterPaths(allPaths_,
                                                 fromEdit_->text(),
                                                 throughEdit_->text(),
                                                 toEdit_->text(),
                                                 kind,
                                                 clockEdit_->text(),
                                                 &err,
                                                 &ok);
    if (!ok) {
        if (error) *error = err;
        showError(err);
        filteredPaths_.clear();
        currentIndex_ = -1;
        populateTable();
        clearSelectionDetails();
        emit filterError(err);
        return false;
    }
    errorLabel_->clear();
    errorLabel_->hide();
    filteredPaths_ = result;
    currentIndex_ = -1;
    populateTable();
    if (!filteredPaths_.isEmpty()) {
        selectPath(0);
    } else {
        clearSelectionDetails();
    }
    return true;
}

void PathInspector::clearFilters() {
    quiet_ = true;
    fromEdit_->clear();
    throughEdit_->clear();
    toEdit_->clear();
    clockEdit_->clear();
    kindCombo_->setCurrentIndex(0);
    quiet_ = false;
    applyFilter();
}

bool PathInspector::selectPath(int filteredIndex) {
    if (filteredIndex < 0 || filteredIndex >= filteredPaths_.size()) return false;
    currentIndex_ = filteredIndex;
    quiet_ = true;
    pathTable_->selectRow(filteredIndex);
    quiet_ = false;
    const TimingPath& p = filteredPaths_[filteredIndex];
    populateDetails(&p);
    diagram_->setPath(p);
    emit pathSelected(p);
    emit layoutHighlightRequested(p.overlaySegments(Theme::current()));
    return true;
}

bool PathInspector::selectPathById(const QString& id) {
    for (int i = 0; i < filteredPaths_.size(); ++i) {
        if (filteredPaths_[i].id == id) return selectPath(i);
    }
    return false;
}

const TimingPath* PathInspector::currentPath() const {
    if (currentIndex_ < 0 || currentIndex_ >= filteredPaths_.size()) return nullptr;
    return &filteredPaths_[currentIndex_];
}

void PathInspector::setFollowSelection(bool on) {
    followCheck_->setChecked(on);
}

bool PathInspector::followSelection() const {
    return followCheck_->isChecked();
}

void PathInspector::onSelectionChanged(const WorkItem& item) {
    if (!followSelection()) return;
    const auto tryName = [this](const QString& name) {
        const QString needle = name.trimmed();
        if (needle.isEmpty()) return false;
        for (int i = 0; i < filteredPaths_.size(); ++i) {
            if (pathMatchesSelection(filteredPaths_[i], needle)) {
                selectPath(i);
                return true;
            }
        }
        return false;
    };
    if (!tryName(item.id)) tryName(item.label);
}

void PathInspector::onSelectionName(const QString& name) {
    if (!followSelection() || name.trimmed().isEmpty()) return;
    const QString needle = name.trimmed();
    for (int i = 0; i < filteredPaths_.size(); ++i) {
        if (pathMatchesSelection(filteredPaths_[i], needle)) {
            selectPath(i);
            return;
        }
    }
    // If hidden by a filter, widen only by looking in allPaths_? No — respect active filters (fail closed, don't silently drop filters).
}

void PathInspector::populateTable() {
    const Theme& t = Theme::current();
    quiet_ = true;
    pathTable_->setRowCount(filteredPaths_.size());
    for (int i = 0; i < filteredPaths_.size(); ++i) {
        const TimingPath& p = filteredPaths_[i];
        auto* slackItem = new QTableWidgetItem(QString::number(p.slackNs, 'f', 3));
        slackItem->setForeground(p.slackNs < 0.0 ? t.fail : t.pass);
        pathTable_->setItem(i, 0, slackItem);
        pathTable_->setItem(i, 1, new QTableWidgetItem(p.kind));
        pathTable_->setItem(i, 2, new QTableWidgetItem(p.startpoint));
        pathTable_->setItem(i, 3, new QTableWidgetItem(p.endpoint));
        pathTable_->setItem(i, 4, new QTableWidgetItem(QString("%1 / %2").arg(p.launchClock, p.captureClock)));
    }
    quiet_ = false;
}

void PathInspector::populateDetails(const TimingPath* p) {
    const Theme& t = Theme::current();
    summaryTree_->clear();
    clockTree_->clear();
    dataTree_->clear();
    if (!p) return;

    const QString crp = effectiveCrpPoint(*p);
    const bool failing = p->slackNs < 0.0;
    addTreeRow(summaryTree_, "Path ID", p->id);
    addTreeRow(summaryTree_, "Check kind", p->kind);
    addTreeRow(summaryTree_, "Delay type", p->delayType.isEmpty() ? (p->kind == "hold" ? "min" : "max") : p->delayType);
    if (!p->group.isEmpty()) addTreeRow(summaryTree_, "Group", p->group);
    addTreeRow(summaryTree_, "Startpoint", p->startpoint);
    addTreeRow(summaryTree_, "Endpoint", p->endpoint);
    addTreeRow(summaryTree_, "Launch clock", p->launchClock.isEmpty() ? "none" : p->launchClock, pathRoleColor(PathRole::LaunchClock, t));
    addTreeRow(summaryTree_, "Capture clock", p->captureClock.isEmpty() ? "none" : p->captureClock, pathRoleColor(PathRole::CaptureClock, t));
    addTreeRow(summaryTree_, "Slack", fmtNs(p->slackNs) + (failing ? " (VIOLATED)" : " (MET)"), failing ? t.fail : t.pass);
    addTreeRow(summaryTree_, "Arrival time", fmtNs(p->arrivalNs));
    addTreeRow(summaryTree_, "Required time", fmtNs(p->requiredNs));
    if (!crp.isEmpty() || std::fabs(p->crpNs) > 1e-12) {
        addTreeRow(summaryTree_, "CRP point", crp.isEmpty() ? "(not named)" : crp, pathRoleColor(PathRole::Crp, t));
        addTreeRow(summaryTree_, "CRP adjustment", fmtNs(p->crpNs), pathRoleColor(PathRole::Crp, t));
    } else {
        addTreeRow(summaryTree_, "CRP", "None detected");
    }
    addTreeRow(summaryTree_, "Segments", QString("launch %1, data %2, capture %3")
                                             .arg(p->launchClockSegs.size())
                                             .arg(p->dataSegs.isEmpty() ? std::max(0, (int)p->points.size() - 1) : (int)p->dataSegs.size())
                                             .arg(p->captureClockSegs.size()));

    // Clock Path tab: launch segments, CRP marker row if any, capture segments
    const auto addClockRow = [this, &t](const QString& branch, const QString& from, const QString& to,
                                        const QString& net, const QString& delay, PathRole role) {
        auto* item = new QTreeWidgetItem(clockTree_);
        item->setText(0, branch);
        item->setText(1, from);
        item->setText(2, to);
        item->setText(3, net);
        item->setText(4, delay);
        item->setForeground(0, pathRoleColor(role, t));
    };
    for (const PathSegment& s : p->launchClockSegs) {
        addClockRow("Launch clock", s.fromName, s.toName, s.net, QString::number(s.delayNs, 'f', 3), PathRole::LaunchClock);
    }
    if (!crp.isEmpty() || std::fabs(p->crpNs) > 1e-12) {
        addClockRow("CRP", crp, crp, "common clock", QString::number(p->crpNs, 'f', 3), PathRole::Crp);
    }
    for (const PathSegment& s : p->captureClockSegs) {
        addClockRow("Capture clock", s.fromName, s.toName, s.net, QString::number(s.delayNs, 'f', 3), PathRole::CaptureClock);
    }

    // Data Path tab
    if (!p->points.isEmpty()) {
        for (const PathPoint& pt : p->points) {
            auto* item = new QTreeWidgetItem(dataTree_);
            item->setText(0, pt.displayName());
            item->setText(1, pt.cell);
            item->setText(2, pt.net);
            item->setText(3, QString::number(pt.incrNs, 'f', 3));
            item->setText(4, QString::number(pt.arrivalNs, 'f', 3));
            item->setText(5, QString::number(pt.slewNs, 'f', 3));
            item->setText(6, pt.capPf >= 0.0 ? QString::number(pt.capPf, 'g', 4) : QString());
            if (pt.isCrp) item->setForeground(0, pathRoleColor(PathRole::Crp, t));
        }
    } else {
        double cum = 0.0;
        for (const PathSegment& s : p->dataSegs) {
            cum += s.delayNs;
            auto* item = new QTreeWidgetItem(dataTree_);
            item->setText(0, QString("%1 -> %2").arg(s.fromName, s.toName));
            item->setText(1, s.isNet ? "(net)" : "(cell)");
            item->setText(2, s.net);
            item->setText(3, QString::number(s.delayNs, 'f', 3));
            item->setText(4, QString::number(cum, 'f', 3));
            item->setText(5, QString());
            item->setText(6, QString());
        }
    }
}

void PathInspector::showError(const QString& message) {
    errorLabel_->setText(message);
    errorLabel_->setVisible(!message.isEmpty());
}

void PathInspector::clearSelectionDetails() {
    diagram_->clear();
    summaryTree_->clear();
    clockTree_->clear();
    dataTree_->clear();
}

QJsonObject PathInspector::state() const {
    const TimingPath* cur = currentPath();
    return {
        {"total_paths", (int)allPaths_.size()},
        {"filtered_paths", (int)filteredPaths_.size()},
        {"selected_id", cur ? cur->id : QString()},
        {"tab", tabs_->tabText(tabs_->currentIndex())},
        {"follow_selection", followSelection()},
        {"error", errorLabel_->isHidden() ? QString() : errorLabel_->text()},
    };
}

}  // namespace app
