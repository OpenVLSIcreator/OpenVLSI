#include "app/wave_markers.h"

#include "sim/calc.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>

#include <algorithm>
#include <cmath>
#include <limits>
#include <set>
#include <stdexcept>
#include <utility>

namespace app {

namespace {

constexpr double kPi = 3.14159265358979323846;

[[noreturn]] void refuse(const QString& why) { throw std::runtime_error(why.toStdString()); }

bool isIdentStart(QChar c) { return c.isLetter() || c == '_'; }
bool isIdentChar(QChar c) { return c.isLetterOrNumber() || c == '_'; }

bool isValidEdge(const QString& e) { return e == "rising" || e == "falling" || e == "either"; }
bool isValidSense(const QString& s) { return s == "max" || s == "min"; }

double wrapPi(double rad) {
    while (rad <= -kPi) rad += 2.0 * kPi;
    while (rad > kPi) rad -= 2.0 * kPi;
    return rad;
}

double parseFiniteSi(const QString& text, const QString& what) {
    const QString trimmed = text.trimmed();
    if (trimmed.isEmpty()) refuse(what + " needs a number");
    const double v = sim::siNumber(trimmed.toStdString());
    if (!std::isfinite(v)) refuse(what + " must be a finite number");
    return v;
}

double requireFiniteJson(const QJsonObject& obj, const char* key, double fallback, bool required) {
    if (!obj.contains(key)) {
        if (required) refuse(QString("marker JSON is missing '%1'").arg(key));
        return fallback;
    }
    const QJsonValue v = obj.value(key);
    if (!v.isDouble()) refuse(QString("marker JSON field '%1' must be a number").arg(key));
    const double d = v.toDouble();
    if (!std::isfinite(d)) refuse(QString("marker JSON field '%1' must be finite").arg(key));
    return d;
}

int requireIntJson(const QJsonObject& obj, const char* key, int fallback, bool required) {
    if (!obj.contains(key)) {
        if (required) refuse(QString("marker JSON is missing '%1'").arg(key));
        return fallback;
    }
    const QJsonValue v = obj.value(key);
    if (!v.isDouble()) refuse(QString("marker JSON field '%1' must be an integer").arg(key));
    const double d = v.toDouble();
    if (!std::isfinite(d) || std::floor(d) != d || d < std::numeric_limits<int>::min() || d > std::numeric_limits<int>::max()) {
        refuse(QString("marker JSON field '%1' must be an integer").arg(key));
    }
    return static_cast<int>(d);
}

QString requireStringJson(const QJsonObject& obj, const char* key, const QString& fallback, bool required) {
    if (!obj.contains(key)) {
        if (required) refuse(QString("marker JSON is missing '%1'").arg(key));
        return fallback;
    }
    const QJsonValue v = obj.value(key);
    if (!v.isString()) refuse(QString("marker JSON field '%1' must be a string").arg(key));
    return v.toString();
}

void requireFinite(double v, const char* what) {
    if (!std::isfinite(v)) refuse(QString("marker field '%1' must be finite").arg(what));
}

template <typename V>
std::optional<V> interpolateSeries(const std::vector<double>& xs, const std::vector<V>& ys, double x, bool logX) {
    if (logX && !(x > 0.0)) return std::nullopt;
    if (!std::isfinite(x)) return std::nullopt;
    auto u = [logX](double d) { return logX ? std::log10(d) : d; };
    const double target = u(x);
    for (size_t k = 1; k < xs.size() && k < ys.size(); ++k) {
        const double x0 = xs[k - 1], x1 = xs[k];
        if (!std::isfinite(x0) || !std::isfinite(x1)) continue;
        if (logX && (!(x0 > 0.0) || !(x1 > 0.0))) continue;
        const double a = u(x0), b = u(x1);
        const bool inside = (target >= a && target <= b) || (target >= b && target <= a);
        if (!inside) continue;
        const double f = (a == b) ? 0.0 : (target - a) / (b - a);
        return ys[k - 1] + f * (ys[k] - ys[k - 1]);
    }
    return std::nullopt;
}

const PlotTrace& requireTrace(const std::vector<PlotTrace>& traces, int index, const QString& role) {
    if (index < 0 || index >= static_cast<int>(traces.size())) {
        refuse(role + " needs a trace of the plot (by its position, from 0)");
    }
    return traces[static_cast<size_t>(index)];
}

std::pair<double, double> traceExtreme(const PlotTrace& t, bool wantMax) {
    bool found = false;
    double bestX = 0.0, bestY = 0.0;
    const size_t n = std::min(t.x.size(), t.y.size());
    for (size_t k = 0; k < n; ++k) {
        if (!std::isfinite(t.x[k]) || !std::isfinite(t.y[k])) continue;
        if (!found || (wantMax ? t.y[k] > bestY : t.y[k] < bestY)) {
            bestX = t.x[k], bestY = t.y[k], found = true;
        }
    }
    if (!found) refuse(t.name + " has no finite points");
    return {bestX, bestY};
}

double resolveX(PositionMode mode, const PlotTrace* trace, double explicitX, double levelY, int n,
                const QString& edge, const MarkerContext& ctx, const QString& who) {
    switch (mode) {
        case PositionMode::X:
            if (!std::isfinite(explicitX)) refuse(who + " x coordinate must be finite");
            return explicitX;
        case PositionMode::CursorA:
            if (!ctx.cursorA || !std::isfinite(*ctx.cursorA)) refuse(who + " needs cursor A placed first");
            return *ctx.cursorA;
        case PositionMode::CursorB:
            if (!ctx.cursorB || !std::isfinite(*ctx.cursorB)) refuse(who + " needs cursor B placed first");
            return *ctx.cursorB;
        case PositionMode::Min:
            if (!trace) refuse(who + " in min mode needs a trace");
            return traceExtreme(*trace, false).first;
        case PositionMode::Max:
            if (!trace) refuse(who + " in max mode needs a trace");
            return traceExtreme(*trace, true).first;
        case PositionMode::YCrossing: {
            if (!trace) refuse(who + " in y_crossing mode needs a trace");
            if (n < 1) refuse("crossing index n must be 1 or more");
            if (!isValidEdge(edge)) refuse("edge must be rising, falling, or either");
            const auto hits = findCrossings(*trace, levelY, edge, ctx.logX);
            if (n > static_cast<int>(hits.size())) {
                refuse(QString("%1 crosses %2 (%3) only %4 time(s)").arg(trace->name, si(levelY), edge).arg(hits.size()));
            }
            return hits[static_cast<size_t>(n - 1)].x;
        }
    }
    refuse("unknown position mode");
}

QString fmtOptNumber(const std::optional<double>& v, int digits, const QString& suffix = {}) {
    if (!v || !std::isfinite(*v)) return QString::fromUtf8("\xe2\x80\x94");  // em dash
    return si(*v, digits) + suffix;
}

QString fmtOptAngle(const std::optional<double>& deg, int digits) {
    if (!deg || !std::isfinite(*deg)) return QString::fromUtf8("\xe2\x80\x94");
    const double clean = std::abs(*deg) < 1e-12 ? 0.0 : *deg;
    return QString::number(clean, 'g', digits) + QString::fromUtf8("\xc2\xb0");  // degree sign
}

QString numberText(double v) {
    return QString::number(std::abs(v) < 1e-15 ? 0.0 : v, 'g', 12);
}

bool kindUsesTraceA(MarkerKind k) {
    return k != MarkerKind::Vertical && k != MarkerKind::Horizontal;
}

}  // namespace

const std::vector<MarkerKind>& allMarkerKinds() {
    static const std::vector<MarkerKind> kinds{
        MarkerKind::Point, MarkerKind::Vertical, MarkerKind::Horizontal, MarkerKind::Delta,
        MarkerKind::Edge,  MarkerKind::Spec,     MarkerKind::Circular,   MarkerKind::AbDelta,
    };
    return kinds;
}

const std::vector<PositionMode>& allPositionModes() {
    static const std::vector<PositionMode> modes{
        PositionMode::X,       PositionMode::YCrossing, PositionMode::CursorA,
        PositionMode::CursorB, PositionMode::Min,       PositionMode::Max,
    };
    return modes;
}

QString markerKindName(MarkerKind kind) {
    switch (kind) {
        case MarkerKind::Point: return "point";
        case MarkerKind::Vertical: return "vertical";
        case MarkerKind::Horizontal: return "horizontal";
        case MarkerKind::Delta: return "delta";
        case MarkerKind::Edge: return "edge";
        case MarkerKind::Spec: return "spec";
        case MarkerKind::Circular: return "circular";
        case MarkerKind::AbDelta: return "ab_delta";
    }
    refuse("unknown marker kind");
}

MarkerKind parseMarkerKind(const QString& name) {
    for (MarkerKind k : allMarkerKinds())
        if (markerKindName(k) == name) return k;
    refuse("unknown marker kind '" + name + "': expected point, vertical, horizontal, delta, edge, spec, circular, or ab_delta");
}

QString markerKindLabel(MarkerKind kind) {
    switch (kind) {
        case MarkerKind::Point: return "Point";
        case MarkerKind::Vertical: return "Vertical";
        case MarkerKind::Horizontal: return "Horizontal";
        case MarkerKind::Delta: return "Delta";
        case MarkerKind::Edge: return "Edge";
        case MarkerKind::Spec: return "Spec";
        case MarkerKind::Circular: return "Circular";
        case MarkerKind::AbDelta: return "AB Delta";
    }
    refuse("unknown marker kind");
}

QString positionModeName(PositionMode mode) {
    switch (mode) {
        case PositionMode::X: return "x";
        case PositionMode::YCrossing: return "y_crossing";
        case PositionMode::CursorA: return "cursor_a";
        case PositionMode::CursorB: return "cursor_b";
        case PositionMode::Min: return "min";
        case PositionMode::Max: return "max";
    }
    refuse("unknown position mode");
}

PositionMode parsePositionMode(const QString& name) {
    for (PositionMode m : allPositionModes())
        if (positionModeName(m) == name) return m;
    refuse("unknown position mode '" + name + "': expected x, y_crossing, cursor_a, cursor_b, min, or max");
}

QString positionModeLabel(PositionMode mode) {
    switch (mode) {
        case PositionMode::X: return "Explicit X";
        case PositionMode::YCrossing: return "Y Crossing";
        case PositionMode::CursorA: return "Cursor A";
        case PositionMode::CursorB: return "Cursor B";
        case PositionMode::Min: return "Trace Min";
        case PositionMode::Max: return "Trace Max";
    }
    refuse("unknown position mode");
}

QString markerBindkey(MarkerKind kind) {
    switch (kind) {
        case MarkerKind::Point: return "M";
        case MarkerKind::Vertical: return "V";
        case MarkerKind::Horizontal: return "H";
        case MarkerKind::Delta: return "D";
        case MarkerKind::Circular: return "C";
        case MarkerKind::AbDelta: return "A";
        case MarkerKind::Edge:
        case MarkerKind::Spec: return {};
    }
    return {};
}

QString markerTooltip(MarkerKind kind) {
    switch (kind) {
        case MarkerKind::Point: return "Point marker (M): mark a trace at an x coordinate";
        case MarkerKind::Vertical: return "Vertical marker (V): mark an x coordinate across strips";
        case MarkerKind::Horizontal: return "Horizontal marker (H): mark a y level on a strip";
        case MarkerKind::Delta: return "Delta marker (D): measure dx, dy, and slope on a trace";
        case MarkerKind::Edge: return "Edge marker: mark the nth rising, falling, or either crossing of level y";
        case MarkerKind::Spec: return "Spec marker: check whether a trace stays under (max) or over (min) level y";
        case MarkerKind::Circular: return "Circular marker (C): measure radius, angle, arc, and chord on polar, Smith, or XY";
        case MarkerKind::AbDelta: return "AB-delta marker (A): measure dx, dy, slope, and dB ratio between A and B";
    }
    return {};
}

QString defaultLabelTemplate(MarkerKind kind) {
    switch (kind) {
        case MarkerKind::Point: return "%name  %x, %y";
        case MarkerKind::Vertical: return "%name  %x";
        case MarkerKind::Horizontal: return "%name  %y";
        case MarkerKind::Delta:
        case MarkerKind::AbDelta: return "%name  dx %dx  dy %dy  slope %slope";
        case MarkerKind::Edge: return "%name  %x";
        case MarkerKind::Spec: return "%name  %y";
        case MarkerKind::Circular: return QString::fromUtf8("%name  r %radius  \xe2\x88\xa0%angle");
    }
    return "%name";
}

// ---- WaveMarker validation and serialization

void WaveMarker::validate() const {
    markerKindName(kind);
    positionModeName(mode);
    positionModeName(mode2);
    if (trace < -1) refuse("marker trace index must be -1 or greater");
    if (traceB < -1) refuse("marker traceB index must be -1 or greater");
    if (n < 1) refuse("crossing index n must be 1 or more");
    if (n2 < 1) refuse("crossing index n2 must be 1 or more");
    if (strip < 0) refuse("marker strip must be 0 or greater");
    if (axis != 0 && axis != 1) refuse("marker axis must be 0 (left) or 1 (right)");
    if (!isValidEdge(edge)) refuse("edge must be rising, falling, or either");
    if (!isValidEdge(edge2)) refuse("edge2 must be rising, falling, or either");
    if (!isValidSense(sense)) refuse("spec sense must be max or min");
    requireFinite(x, "x");
    requireFinite(x2, "x2");
    requireFinite(y, "y");
    requireFinite(y2, "y2");
    requireFinite(centerX, "centerX");
    requireFinite(centerY, "centerY");
    requireFinite(radius, "radius");
    requireFinite(angleDeg, "angleDeg");
    requireFinite(angle2Deg, "angle2Deg");
    if (radius < 0.0) refuse("circular marker radius must be 0 or greater");
}

QJsonObject WaveMarker::toJson() const {
    validate();
    return QJsonObject{
        {"version", kWaveMarkerSchemaVersion},
        {"name", name},
        {"kind", markerKindName(kind)},
        {"trace", trace},
        {"traceB", traceB},
        {"x", x},
        {"x2", x2},
        {"y", y},
        {"y2", y2},
        {"n", n},
        {"n2", n2},
        {"strip", strip},
        {"axis", axis},
        {"edge", edge},
        {"edge2", edge2},
        {"sense", sense},
        {"mode", positionModeName(mode)},
        {"mode2", positionModeName(mode2)},
        {"centerX", centerX},
        {"centerY", centerY},
        {"radius", radius},
        {"angleDeg", angleDeg},
        {"angle2Deg", angle2Deg},
        {"hasSecondPoint", hasSecondPoint},
        {"labelTemplate", labelTemplate},
    };
}

WaveMarker WaveMarker::fromJson(const QJsonObject& obj) {
    const int ver = requireIntJson(obj, "version", 0, true);
    if (ver != kWaveMarkerSchemaVersion) {
        refuse(QString("unsupported marker JSON version %1 (expected %2)").arg(ver).arg(kWaveMarkerSchemaVersion));
    }
    static const std::set<QString> allowed{
        "version", "name",    "kind",    "trace",  "traceB", "x",         "x2",      "y",
        "y2",      "n",       "n2",      "strip",  "axis",   "edge",      "edge2",   "sense",
        "mode",    "mode2",   "centerX", "centerY","radius", "angleDeg",  "angle2Deg",
        "hasSecondPoint", "labelTemplate",
    };
    for (auto it = obj.constBegin(); it != obj.constEnd(); ++it) {
        if (!allowed.count(it.key())) refuse("unknown marker JSON field '" + it.key() + "'");
    }
    WaveMarker m;
    m.name = requireStringJson(obj, "name", {}, false);
    m.kind = parseMarkerKind(requireStringJson(obj, "kind", {}, true));
    m.mode = parsePositionMode(requireStringJson(obj, "mode", {}, true));
    m.mode2 = obj.contains("mode2") ? parsePositionMode(requireStringJson(obj, "mode2", "x", true)) : PositionMode::X;
    m.trace = requireIntJson(obj, "trace", -1, false);
    m.traceB = requireIntJson(obj, "traceB", -1, false);
    m.x = requireFiniteJson(obj, "x", 0.0, false);
    m.x2 = requireFiniteJson(obj, "x2", 0.0, false);
    m.y = requireFiniteJson(obj, "y", 0.0, false);
    m.y2 = requireFiniteJson(obj, "y2", 0.0, false);
    m.n = requireIntJson(obj, "n", 1, false);
    m.n2 = requireIntJson(obj, "n2", 1, false);
    m.strip = requireIntJson(obj, "strip", 0, false);
    m.axis = requireIntJson(obj, "axis", 0, false);
    m.edge = requireStringJson(obj, "edge", "either", false);
    m.edge2 = requireStringJson(obj, "edge2", "either", false);
    m.sense = requireStringJson(obj, "sense", "max", false);
    m.centerX = requireFiniteJson(obj, "centerX", 0.0, false);
    m.centerY = requireFiniteJson(obj, "centerY", 0.0, false);
    m.radius = requireFiniteJson(obj, "radius", 0.0, false);
    m.angleDeg = requireFiniteJson(obj, "angleDeg", 0.0, false);
    m.angle2Deg = requireFiniteJson(obj, "angle2Deg", 0.0, false);
    if (obj.contains("hasSecondPoint")) {
        const QJsonValue v = obj.value("hasSecondPoint");
        if (!v.isBool()) refuse("marker JSON field 'hasSecondPoint' must be a boolean");
        m.hasSecondPoint = v.toBool();
    }
    m.labelTemplate = requireStringJson(obj, "labelTemplate", {}, false);
    m.validate();
    return m;
}

Marker WaveMarker::toLegacyMarker() const {
    if (kind == MarkerKind::Circular || kind == MarkerKind::AbDelta) {
        refuse(markerKindLabel(kind) + " cannot be converted to a legacy Plot::Marker");
    }
    return Marker{name, markerKindName(kind), trace, x, x2, y, n, strip, axis, edge, sense};
}

WaveMarker WaveMarker::fromLegacyMarker(const Marker& m) {
    WaveMarker w;
    w.name = m.name;
    w.kind = parseMarkerKind(m.kind);
    w.trace = m.trace;
    w.x = m.x;
    w.x2 = m.x2;
    w.y = m.y;
    w.n = m.n;
    w.strip = m.strip;
    w.axis = m.axis;
    w.edge = m.edge;
    w.sense = m.sense;
    w.mode = (w.kind == MarkerKind::Edge) ? PositionMode::YCrossing : PositionMode::X;
    w.validate();
    return w;
}

// ---- Trace helpers

int axisOfTrace(const std::vector<PlotTrace>& traces, int trace) {
    if (trace < 0 || trace >= static_cast<int>(traces.size())) return 0;
    const PlotTrace& target = traces[static_cast<size_t>(trace)];
    for (const auto& t : traces)
        if (t.strip == target.strip) return t.unit == target.unit ? 0 : 1;
    return 0;
}

std::optional<double> valueAtTrace(const PlotTrace& trace, double x, bool logX) {
    return interpolateSeries(trace.x, trace.y, x, logX);
}

std::optional<std::complex<double>> complexAtTrace(const PlotTrace& trace, double x, bool logX) {
    return interpolateSeries(trace.x, trace.z, x, logX);
}

std::vector<TraceCrossing> findCrossings(const PlotTrace& trace, double level, const QString& edge, bool logX) {
    if (!std::isfinite(level)) refuse("crossing level must be finite");
    if (!isValidEdge(edge)) refuse("edge must be rising, falling, or either");
    std::vector<TraceCrossing> hits;
    const size_t n = std::min(trace.x.size(), trace.y.size());
    for (size_t k = 1; k < n; ++k) {
        const double x0 = trace.x[k - 1], x1 = trace.x[k];
        const double y0 = trace.y[k - 1], y1 = trace.y[k];
        if (!std::isfinite(x0) || !std::isfinite(x1) || !std::isfinite(y0) || !std::isfinite(y1)) continue;
        if (logX && (!(x0 > 0.0) || !(x1 > 0.0))) continue;
        const double a = y0 - level, b = y1 - level;
        const bool rising = a < 0.0 && b >= 0.0;
        const bool falling = a > 0.0 && b <= 0.0;
        if (!((rising && edge != "falling") || (falling && edge != "rising"))) continue;
        const double frac = a / (a - b);
        const double xc = logX ? std::pow(10.0, std::log10(x0) + (std::log10(x1) - std::log10(x0)) * frac)
                               : x0 + (x1 - x0) * frac;
        if (std::isfinite(xc)) hits.push_back({xc, rising ? QString("rising") : QString("falling")});
    }
    return hits;
}

// ---- Label formatting

QString formatMarkerLabel(const QString& tmpl, const WaveMarker& m, const MarkerReadout& r,
                          int digits, QStringList* unknownTokens) {
    const QString source = tmpl.isEmpty() ? defaultLabelTemplate(m.kind) : tmpl;
    QString out;
    out.reserve(source.size() + 16);
    for (int i = 0; i < source.size(); ++i) {
        if (source[i] != '%') {
            out.append(source[i]);
            continue;
        }
        if (i + 1 < source.size() && source[i + 1] == '%') {
            out.append('%');
            ++i;
            continue;
        }
        if (i + 1 >= source.size() || !isIdentStart(source[i + 1])) {
            out.append('%');
            continue;
        }
        int end = i + 1;
        while (end < source.size() && isIdentChar(source[end])) ++end;
        const QString tok = source.mid(i + 1, end - (i + 1));
        i = end - 1;

        if (tok == "name") out.append(m.name);
        else if (tok == "trace") out.append(r.traceName);
        else if (tok == "x") out.append(fmtOptNumber(r.x, digits));
        else if (tok == "y") out.append(fmtOptNumber(r.y, digits));
        else if (tok == "dx") out.append(fmtOptNumber(r.dx, digits));
        else if (tok == "dy") out.append(fmtOptNumber(r.dy, digits));
        else if (tok == "slope") out.append(fmtOptNumber(r.slope, digits));
        else if (tok == "radius") out.append(fmtOptNumber(r.radius, digits));
        else if (tok == "angle") out.append(fmtOptAngle(r.angleDeg, digits));
        else {
            const QString raw = "%" + tok;
            out.append(raw);
            if (unknownTokens && !unknownTokens->contains(raw)) unknownTokens->append(raw);
        }
    }
    return out;
}

// ---- MarkerReadout JSON

QJsonObject MarkerReadout::toJson() const {
    QJsonObject o{{"name", name}, {"kind", markerKindName(kind)}};
    if (trace >= 0) o["trace"] = trace;
    if (!traceName.isEmpty()) o["expression"] = traceName;
    if (traceB >= 0) o["traceB"] = traceB;
    if (!traceBName.isEmpty()) o["expressionB"] = traceBName;
    if (x) o["x"] = *x;
    if (y) o["y"] = *y;
    if (x2) o["x2"] = *x2;
    if (y2) o["y2"] = *y2;
    if (dx) o["dx"] = *dx;
    if (dy) o["dy"] = *dy;
    if (slope) o["slope"] = *slope;
    if (ratioDb) o["ratioDb"] = *ratioDb;
    if (centerX) o["centerX"] = *centerX;
    if (centerY) o["centerY"] = *centerY;
    if (radius) o["radius"] = *radius;
    if (radius2) o["radius2"] = *radius2;
    if (angleDeg) o["angleDeg"] = *angleDeg;
    if (angle2Deg) o["angle2Deg"] = *angle2Deg;
    if (dAngleDeg) o["dAngleDeg"] = *dAngleDeg;
    if (arc) o["arc"] = *arc;
    if (chord) o["chord"] = *chord;
    if (real) o["real"] = *real;
    if (imag) o["imag"] = *imag;
    if (crossing) o["crossing"] = *crossing;
    if (!crossingEdge.isEmpty()) o["edge"] = crossingEdge;
    if (pass) o["pass"] = *pass;
    if (!note.isEmpty()) o["note"] = note;
    if (!label.isEmpty()) o["label"] = label;
    if (!unknownTokens.isEmpty()) {
        QJsonArray unk;
        for (const QString& t : unknownTokens) unk.append(t);
        o["unknownTokens"] = unk;
    }
    return o;
}

// ---- Marker evaluation

MarkerReadout evaluateMarker(const WaveMarker& m, const std::vector<PlotTrace>& traces, const MarkerContext& ctx) {
    m.validate();
    MarkerReadout r;
    r.name = m.name;
    r.kind = m.kind;

    auto setRatioDb = [&](double ya, double yb) {
        if (std::isfinite(ya) && std::isfinite(yb) && std::abs(ya) > 0.0 && std::abs(yb) > 0.0) {
            const double db = 20.0 * std::log10(std::abs(yb) / std::abs(ya));
            if (std::isfinite(db)) r.ratioDb = db;
        }
    };

    switch (m.kind) {
        case MarkerKind::Point: {
            const PlotTrace& t = requireTrace(traces, m.trace, "a point marker");
            const double x = resolveX(m.mode, &t, m.x, m.y, m.n, m.edge, ctx, "point marker");
            const auto y = valueAtTrace(t, x, ctx.logX);
            if (!y || !std::isfinite(*y)) refuse(t.name + " has no value at " + si(x));
            r.trace = m.trace, r.traceName = t.name, r.x = x, r.y = *y;
            break;
        }
        case MarkerKind::Delta: {
            const PlotTrace& t = requireTrace(traces, m.trace, "a delta marker");
            const double x1 = resolveX(m.mode, &t, m.x, m.y, m.n, m.edge, ctx, "delta marker point 1");
            const double x2 = resolveX(m.mode2, &t, m.x2, m.y2, m.n2, m.edge2, ctx, "delta marker point 2");
            const auto y1 = valueAtTrace(t, x1, ctx.logX);
            const auto y2 = valueAtTrace(t, x2, ctx.logX);
            if (!y1 || !std::isfinite(*y1)) refuse(t.name + " has no value at " + si(x1));
            if (!y2 || !std::isfinite(*y2)) refuse(t.name + " has no value at " + si(x2));
            r.trace = m.trace, r.traceName = t.name;
            r.x = x1, r.y = *y1, r.x2 = x2, r.y2 = *y2;
            r.dx = x2 - x1, r.dy = *y2 - *y1;
            if (x2 != x1) r.slope = (*y2 - *y1) / (x2 - x1);
            setRatioDb(*y1, *y2);
            break;
        }
        case MarkerKind::AbDelta: {
            const PlotTrace& tA = requireTrace(traces, m.trace, "an AB-delta marker (trace A)");
            const PlotTrace& tB = requireTrace(traces, m.traceB, "an AB-delta marker (trace B)");
            const double x1 = resolveX(m.mode, &tA, m.x, m.y, m.n, m.edge, ctx, "AB-delta point A");
            const double x2 = resolveX(m.mode2, &tB, m.x2, m.y2, m.n2, m.edge2, ctx, "AB-delta point B");
            if (m.trace == m.traceB && x1 == x2) {
                refuse("an AB-delta marker needs two distinct traces or two distinct x positions");
            }
            const auto y1 = valueAtTrace(tA, x1, ctx.logX);
            const auto y2 = valueAtTrace(tB, x2, ctx.logX);
            if (!y1 || !std::isfinite(*y1)) refuse(tA.name + " has no value at " + si(x1));
            if (!y2 || !std::isfinite(*y2)) refuse(tB.name + " has no value at " + si(x2));
            r.trace = m.trace, r.traceB = m.traceB;
            r.traceName = (m.trace == m.traceB) ? tA.name : (tA.name + " vs " + tB.name);
            r.traceBName = tB.name;
            r.x = x1, r.y = *y1, r.x2 = x2, r.y2 = *y2;
            r.dx = x2 - x1, r.dy = *y2 - *y1;
            if (x2 != x1) r.slope = (*y2 - *y1) / (x2 - x1);
            setRatioDb(*y1, *y2);
            QStringList bits;
            bits << ("dx " + si(*r.dx, 6)) << ("dy " + si(*r.dy, 6));
            if (r.slope) bits << ("slope " + si(*r.slope, 6));
            if (r.ratioDb) bits << ("ratio " + si(*r.ratioDb, 6) + " dB");
            r.note = bits.join(", ");
            break;
        }
        case MarkerKind::Vertical: {
            if (ctx.maxStrip > 0 && m.strip > ctx.maxStrip) refuse("no such strip");
            const PlotTrace* t = (m.trace >= 0 && m.trace < static_cast<int>(traces.size()))
                                     ? &traces[static_cast<size_t>(m.trace)]
                                     : nullptr;
            if ((m.mode == PositionMode::YCrossing || m.mode == PositionMode::Min || m.mode == PositionMode::Max) && !t) {
                refuse("a vertical marker in " + positionModeName(m.mode) + " mode needs a trace");
            }
            const double x = resolveX(m.mode, t, m.x, m.y, m.n, m.edge, ctx, "vertical marker");
            r.x = x;
            QStringList there;
            for (const auto& tr : traces) {
                if (const auto y = valueAtTrace(tr, x, ctx.logX); y && std::isfinite(*y)) {
                    there << (tr.name + " = " + si(*y, 6));
                }
            }
            r.note = there.join(", ");
            break;
        }
        case MarkerKind::Horizontal: {
            if (ctx.maxStrip > 0 && m.strip > ctx.maxStrip) refuse("no such strip");
            double yLevel = m.y;
            if (m.mode != PositionMode::X) {
                const PlotTrace& t = requireTrace(traces, m.trace, "a horizontal marker in " + positionModeName(m.mode) + " mode");
                if (m.mode == PositionMode::Min) yLevel = traceExtreme(t, false).second;
                else if (m.mode == PositionMode::Max) yLevel = traceExtreme(t, true).second;
                else if (m.mode == PositionMode::CursorA || m.mode == PositionMode::CursorB) {
                    const double x = resolveX(m.mode, &t, m.x, m.y, m.n, m.edge, ctx, "horizontal marker");
                    const auto y = valueAtTrace(t, x, ctx.logX);
                    if (!y || !std::isfinite(*y)) refuse(t.name + " has no value at " + si(x));
                    yLevel = *y;
                } else if (m.mode == PositionMode::YCrossing) {
                    r.x = resolveX(m.mode, &t, m.x, m.y, m.n, m.edge, ctx, "horizontal marker");
                }
                r.trace = m.trace, r.traceName = t.name;
            }
            r.y = yLevel;
            break;
        }
        case MarkerKind::Edge: {
            const PlotTrace& t = requireTrace(traces, m.trace, "an edge marker");
            const auto hits = findCrossings(t, m.y, m.edge, ctx.logX);
            if (m.n > static_cast<int>(hits.size())) {
                refuse(QString("%1 crosses %2 (%3) only %4 time(s)").arg(t.name, si(m.y), m.edge).arg(hits.size()));
            }
            const TraceCrossing& hit = hits[static_cast<size_t>(m.n - 1)];
            r.trace = m.trace, r.traceName = t.name;
            r.x = hit.x, r.y = m.y;
            r.crossing = m.n, r.crossingEdge = hit.edge;
            r.note = QString("crossing %1, %2").arg(m.n).arg(hit.edge);
            break;
        }
        case MarkerKind::Spec: {
            const PlotTrace& t = requireTrace(traces, m.trace, "a spec marker");
            r.trace = m.trace, r.traceName = t.name, r.y = m.y;
            const bool top = (m.sense == "max");
            bool passed = true;
            QString verdict = "pass";
            const size_t n = std::min(t.x.size(), t.y.size());
            for (size_t k = 0; k < n; ++k) {
                if (!std::isfinite(t.x[k]) || !std::isfinite(t.y[k])) continue;
                if (top ? t.y[k] > m.y : t.y[k] < m.y) {
                    double xFail = t.x[k];
                    if (k > 0 && std::isfinite(t.x[k - 1]) && std::isfinite(t.y[k - 1]) && t.y[k] != t.y[k - 1]) {
                        xFail = t.x[k - 1] + (t.x[k] - t.x[k - 1]) * (m.y - t.y[k - 1]) / (t.y[k] - t.y[k - 1]);
                    }
                    r.x = xFail;
                    passed = false;
                    verdict = "fail from " + si(xFail, 6);
                    break;
                }
            }
            r.pass = passed;
            r.note = QString("%1 %2: %3").arg(top ? "at most" : "at least", si(m.y, 6), verdict);
            break;
        }
        case MarkerKind::Circular: {
            r.centerX = m.centerX, r.centerY = m.centerY;
            if (m.trace < 0) {
                if (!(m.radius > 0.0)) refuse("a circular marker without a trace needs a positive radius");
                const double a1 = m.angleDeg * kPi / 180.0;
                const double px1 = m.centerX + m.radius * std::cos(a1);
                const double py1 = m.centerY + m.radius * std::sin(a1);
                r.x = px1, r.y = py1, r.real = px1, r.imag = py1;
                r.radius = m.radius, r.angleDeg = m.angleDeg;
                if (m.hasSecondPoint) {
                    const double a2 = m.angle2Deg * kPi / 180.0;
                    const double px2 = m.centerX + m.radius * std::cos(a2);
                    const double py2 = m.centerY + m.radius * std::sin(a2);
                    const double dTheta = a2 - a1;
                    r.x2 = px2, r.y2 = py2;
                    r.radius2 = m.radius, r.angle2Deg = m.angle2Deg;
                    r.dAngleDeg = m.angle2Deg - m.angleDeg;
                    r.arc = m.radius * std::abs(dTheta);
                    r.chord = std::hypot(px2 - px1, py2 - py1);
                } else {
                    r.arc = 0.0, r.chord = 0.0, r.dAngleDeg = 0.0;
                }
                r.note = QString::fromUtf8("center (%1, %2), r %3, \xe2\x88\xa0%4\xc2\xb0, arc %5, chord %6")
                             .arg(si(m.centerX, 4), si(m.centerY, 4), si(*r.radius, 6))
                             .arg(*r.angleDeg, 0, 'g', 6)
                             .arg(si(*r.arc, 6), si(*r.chord, 6));
            } else {
                const PlotTrace& t = requireTrace(traces, m.trace, "a circular marker");
                auto samplePoint = [&](PositionMode pm, double ex, double ly, int idx, const QString& ed, const QString& who) {
                    const double xv = resolveX(pm, &t, ex, ly, idx, ed, ctx, who);
                    if (!t.z.empty()) {
                        const auto z = complexAtTrace(t, xv, ctx.logX);
                        if (!z || !std::isfinite(z->real()) || !std::isfinite(z->imag())) {
                            refuse(t.name + " has no complex value at " + si(xv));
                        }
                        return std::make_tuple(xv, z->real(), z->imag(), std::abs(*z), true);
                    }
                    const auto yv = valueAtTrace(t, xv, ctx.logX);
                    if (!yv || !std::isfinite(*yv)) refuse(t.name + " has no value at " + si(xv));
                    return std::make_tuple(xv, xv, *yv, *yv, false);
                };
                const auto [xv1, px1, py1, ymag1, isComplex] =
                    samplePoint(m.mode, m.x, m.y, m.n, m.edge, "circular marker point 1");
                const double r1 = std::hypot(px1 - m.centerX, py1 - m.centerY);
                const double theta1 = std::atan2(py1 - m.centerY, px1 - m.centerX);
                r.trace = m.trace, r.traceName = t.name;
                r.x = xv1, r.y = ymag1;
                if (isComplex) r.real = px1, r.imag = py1;
                r.radius = r1, r.angleDeg = theta1 * 180.0 / kPi;
                if (m.hasSecondPoint) {
                    const auto [xv2, px2, py2, ymag2, unusedComplex] =
                        samplePoint(m.mode2, m.x2, m.y2, m.n2, m.edge2, "circular marker point 2");
                    (void)unusedComplex;
                    const double r2 = std::hypot(px2 - m.centerX, py2 - m.centerY);
                    const double theta2 = std::atan2(py2 - m.centerY, px2 - m.centerX);
                    const double dTheta = wrapPi(theta2 - theta1);
                    r.x2 = xv2, r.y2 = ymag2;
                    r.dx = px2 - px1, r.dy = py2 - py1;
                    r.radius2 = r2, r.angle2Deg = theta2 * 180.0 / kPi;
                    r.dAngleDeg = dTheta * 180.0 / kPi;
                    r.arc = 0.5 * (r1 + r2) * std::abs(dTheta);
                    r.chord = std::hypot(px2 - px1, py2 - py1);
                } else {
                    r.arc = 0.0, r.chord = 0.0, r.dAngleDeg = 0.0;
                }
                r.note = QString::fromUtf8("center (%1, %2), r %3, \xe2\x88\xa0%4\xc2\xb0, arc %5, chord %6")
                             .arg(si(m.centerX, 4), si(m.centerY, 4), si(*r.radius, 6))
                             .arg(*r.angleDeg, 0, 'g', 6)
                             .arg(si(*r.arc, 6), si(*r.chord, 6));
            }
            break;
        }
    }

    r.label = formatMarkerLabel(m.labelTemplate, m, r, 6, &r.unknownTokens);
    return r;
}

// ---- Intercepts

std::vector<MarkerIntercept> computeIntercepts(const std::vector<WaveMarker>& markers,
                                               const std::vector<PlotTrace>& traces,
                                               const MarkerContext& ctx,
                                               QStringList* warnings) {
    std::vector<MarkerIntercept> out;
    for (const WaveMarker& m : markers) {
        if (m.kind != MarkerKind::Vertical && m.kind != MarkerKind::Horizontal) continue;
        MarkerReadout r;
        try {
            r = evaluateMarker(m, traces, ctx);
        } catch (const std::exception& e) {
            if (warnings) warnings->append(m.name + ": " + QString::fromUtf8(e.what()));
            continue;
        }
        if (m.kind == MarkerKind::Vertical && r.x) {
            for (size_t k = 0; k < traces.size(); ++k) {
                const PlotTrace& t = traces[k];
                const auto y = valueAtTrace(t, *r.x, ctx.logX);
                if (!y || !std::isfinite(*y)) continue;
                out.push_back({m.name, MarkerKind::Vertical, static_cast<int>(k), t.name, *r.x, *y, 0, {},
                               t.strip, axisOfTrace(traces, static_cast<int>(k))});
            }
        } else if (m.kind == MarkerKind::Horizontal && r.y) {
            for (size_t k = 0; k < traces.size(); ++k) {
                const PlotTrace& t = traces[k];
                const int axis = axisOfTrace(traces, static_cast<int>(k));
                if (t.strip != m.strip || axis != m.axis) continue;
                const auto hits = findCrossings(t, *r.y, "either", ctx.logX);
                for (size_t h = 0; h < hits.size(); ++h) {
                    out.push_back({m.name, MarkerKind::Horizontal, static_cast<int>(k), t.name, hits[h].x, *r.y,
                                   static_cast<int>(h + 1), hits[h].edge, t.strip, axis});
                }
            }
        }
    }
    return out;
}

QJsonArray interceptsToJson(const std::vector<MarkerIntercept>& intercepts) {
    QJsonArray arr;
    for (const MarkerIntercept& it : intercepts) {
        QJsonObject o{
            {"marker", it.markerName},
            {"kind", markerKindName(it.markerKind)},
            {"trace", it.trace},
            {"expression", it.traceName},
            {"x", it.x},
            {"y", it.y},
            {"crossing", it.crossing},
            {"strip", it.strip},
            {"axis", it.axis},
        };
        if (!it.edge.isEmpty()) o["edge"] = it.edge;
        arr.append(o);
    }
    return arr;
}

// ---- MarkerStore

const WaveMarker* MarkerStore::find(const QString& name) const {
    for (const WaveMarker& m : markers_)
        if (m.name == name) return &m;
    return nullptr;
}

QString MarkerStore::nextName() const {
    for (int k = 1;; ++k) {
        const QString candidate = "M" + QString::number(k);
        if (!find(candidate)) return candidate;
    }
}

QString MarkerStore::add(WaveMarker m) {
    m.validate();
    if (m.name.isEmpty()) m.name = nextName();
    else if (find(m.name)) refuse("there is a marker " + m.name + " already");
    markers_.push_back(std::move(m));
    return markers_.back().name;
}

QString MarkerStore::add(WaveMarker m, const std::vector<PlotTrace>& traces, const MarkerContext& ctx) {
    m.validate();
    if (m.name.isEmpty()) m.name = nextName();
    else if (find(m.name)) refuse("there is a marker " + m.name + " already");
    if (kindUsesTraceA(m.kind) && m.trace >= 0 && m.trace < static_cast<int>(traces.size())) {
        m.strip = traces[static_cast<size_t>(m.trace)].strip;
        m.axis = axisOfTrace(traces, m.trace);
    }
    evaluateMarker(m, traces, ctx);
    markers_.push_back(std::move(m));
    return markers_.back().name;
}

void MarkerStore::update(const QString& name, WaveMarker to) {
    to.validate();
    if (to.name.isEmpty()) refuse("a marker needs a name");
    if (to.name != name && find(to.name)) refuse("there is a marker " + to.name + " already");
    for (WaveMarker& m : markers_) {
        if (m.name == name) {
            m = std::move(to);
            return;
        }
    }
    refuse("no marker " + name);
}

void MarkerStore::update(const QString& name, WaveMarker to, const std::vector<PlotTrace>& traces, const MarkerContext& ctx) {
    to.validate();
    if (to.name.isEmpty()) refuse("a marker needs a name");
    if (to.name != name && find(to.name)) refuse("there is a marker " + to.name + " already");
    for (WaveMarker& m : markers_) {
        if (m.name == name) {
            if (kindUsesTraceA(to.kind) && to.trace >= 0 && to.trace < static_cast<int>(traces.size())) {
                to.strip = traces[static_cast<size_t>(to.trace)].strip;
                to.axis = axisOfTrace(traces, to.trace);
            }
            evaluateMarker(to, traces, ctx);
            m = std::move(to);
            return;
        }
    }
    refuse("no marker " + name);
}

bool MarkerStore::remove(const QString& name) {
    const size_t before = markers_.size();
    markers_.erase(std::remove_if(markers_.begin(), markers_.end(),
                                  [&](const WaveMarker& m) { return name.isEmpty() || m.name == name; }),
                   markers_.end());
    return markers_.size() != before;
}

void MarkerStore::forgetTrace(int removed) {
    markers_.erase(std::remove_if(markers_.begin(), markers_.end(),
                                  [&](const WaveMarker& m) { return m.trace == removed || m.traceB == removed; }),
                   markers_.end());
    for (WaveMarker& m : markers_) {
        if (m.trace > removed) --m.trace;
        if (m.traceB > removed) --m.traceB;
    }
}

std::vector<MarkerIntercept> MarkerStore::intercepts(const std::vector<PlotTrace>& traces,
                                                     const MarkerContext& ctx,
                                                     QStringList* warnings) const {
    return computeIntercepts(markers_, traces, ctx, warnings);
}

QJsonObject MarkerStore::toJson() const {
    QJsonArray arr;
    for (const WaveMarker& m : markers_) arr.append(m.toJson());
    return QJsonObject{{"version", kWaveMarkerSchemaVersion}, {"markers", arr}};
}

void MarkerStore::loadJson(const QJsonObject& obj) {
    const int ver = requireIntJson(obj, "version", 0, true);
    if (ver != kWaveMarkerSchemaVersion) {
        refuse(QString("unsupported marker store JSON version %1 (expected %2)").arg(ver).arg(kWaveMarkerSchemaVersion));
    }
    if (!obj.value("markers").isArray()) refuse("marker store JSON field 'markers' must be an array");
    const QJsonArray arr = obj.value("markers").toArray();
    std::vector<WaveMarker> next;
    next.reserve(static_cast<size_t>(arr.size()));
    std::set<QString> seen;
    for (int i = 0; i < arr.size(); ++i) {
        if (!arr[i].isObject()) refuse(QString("marker entry %1 must be an object").arg(i));
        WaveMarker m = WaveMarker::fromJson(arr[i].toObject());
        if (m.name.isEmpty()) refuse(QString("marker entry %1 needs a name").arg(i));
        if (!seen.insert(m.name).second) refuse("duplicate marker name '" + m.name + "'");
        next.push_back(std::move(m));
    }
    markers_ = std::move(next);
}

MarkerStore MarkerStore::fromJson(const QJsonObject& obj) {
    MarkerStore store;
    store.loadJson(obj);
    return store;
}

// ---- MarkerCreateDialog

MarkerCreateDialog::MarkerCreateDialog(const std::vector<PlotTrace>& traces,
                                       const MarkerContext& ctx,
                                       QWidget* parent)
    : QDialog(parent), traces_(traces), ctx_(ctx) {
    setWindowTitle("Create Marker");
    setAccessibleName("Create Marker");

    auto* form = new QFormLayout(this);

    name_ = new QLineEdit(this);
    name_->setObjectName("markerName");
    name_->setAccessibleName("Marker name");
    name_->setPlaceholderText("Auto (M1, M2, ...)");
    form->addRow("Name", name_);

    kind_ = new QComboBox(this);
    kind_->setObjectName("markerKind");
    kind_->setAccessibleName("Marker kind");
    for (MarkerKind k : allMarkerKinds()) {
        kind_->addItem(markerKindLabel(k), markerKindName(k));
        kind_->setItemData(kind_->count() - 1, markerTooltip(k), Qt::ToolTipRole);
    }
    form->addRow("Kind", kind_);

    bindkeyHint_ = new QLabel(this);
    bindkeyHint_->setObjectName("markerBindkeyHint");
    bindkeyHint_->setAccessibleName("Bindkey hint");
    bindkeyHint_->setWordWrap(true);
    form->addRow("", bindkeyHint_);

    traceA_ = new QComboBox(this);
    traceA_->setObjectName("traceA");
    traceA_->setAccessibleName("Trace A");
    traceA_->addItem("(none)", -1);
    for (size_t i = 0; i < traces_.size(); ++i) traceA_->addItem(traces_[i].name, static_cast<int>(i));
    if (!traces_.empty()) traceA_->setCurrentIndex(1);
    form->addRow("Trace A", traceA_);

    traceB_ = new QComboBox(this);
    traceB_->setObjectName("traceB");
    traceB_->setAccessibleName("Trace B");
    for (size_t i = 0; i < traces_.size(); ++i) traceB_->addItem(traces_[i].name, static_cast<int>(i));
    if (traces_.size() >= 2) traceB_->setCurrentIndex(1);
    form->addRow("Trace B", traceB_);

    int maxStrip = ctx_.maxStrip;
    for (const auto& t : traces_) maxStrip = std::max(maxStrip, t.strip);
    strip_ = new QSpinBox(this);
    strip_->setObjectName("markerStrip");
    strip_->setAccessibleName("Strip");
    strip_->setRange(0, std::max(0, maxStrip));
    form->addRow("Strip", strip_);

    axis_ = new QComboBox(this);
    axis_->setObjectName("markerAxis");
    axis_->setAccessibleName("Axis");
    axis_->addItem("Left (0)", 0);
    axis_->addItem("Right (1)", 1);
    form->addRow("Axis", axis_);

    mode_ = new QComboBox(this);
    mode_->setObjectName("positionMode");
    mode_->setAccessibleName("Position mode");
    for (PositionMode pm : allPositionModes()) mode_->addItem(positionModeLabel(pm), positionModeName(pm));
    form->addRow("Position mode", mode_);

    posLabel_ = new QLabel("Position value", this);
    posValue_ = new QLineEdit("0", this);
    posValue_->setObjectName("positionValue");
    posValue_->setAccessibleName("Position value");
    form->addRow(posLabel_, posValue_);

    mode2_ = new QComboBox(this);
    mode2_->setObjectName("secondPositionMode");
    mode2_->setAccessibleName("Second position mode");
    for (PositionMode pm : allPositionModes()) mode2_->addItem(positionModeLabel(pm), positionModeName(pm));
    form->addRow("Second mode", mode2_);

    pos2Label_ = new QLabel("Second value", this);
    pos2Value_ = new QLineEdit("0", this);
    pos2Value_->setObjectName("secondPositionValue");
    pos2Value_->setAccessibleName("Second position value");
    form->addRow(pos2Label_, pos2Value_);

    edge_ = new QComboBox(this);
    edge_->setObjectName("markerEdge");
    edge_->setAccessibleName("Edge direction");
    for (const char* e : {"either", "rising", "falling"}) edge_->addItem(e, QString(e));
    form->addRow("Edge", edge_);

    crossingN_ = new QSpinBox(this);
    crossingN_->setObjectName("crossingIndex");
    crossingN_->setAccessibleName("Crossing index");
    crossingN_->setRange(1, 100000);
    crossingN_->setValue(1);
    form->addRow("Crossing #", crossingN_);

    sense_ = new QComboBox(this);
    sense_->setObjectName("specSense");
    sense_->setAccessibleName("Spec sense");
    sense_->addItem("max (stay under)", QString("max"));
    sense_->addItem("min (stay over)", QString("min"));
    form->addRow("Spec sense", sense_);

    centerX_ = new QLineEdit("0", this);
    centerX_->setObjectName("centerX");
    centerX_->setAccessibleName("Center X");
    form->addRow("Center X", centerX_);

    centerY_ = new QLineEdit("0", this);
    centerY_->setObjectName("centerY");
    centerY_->setAccessibleName("Center Y");
    form->addRow("Center Y", centerY_);

    radius_ = new QLineEdit("1", this);
    radius_->setObjectName("radius");
    radius_->setAccessibleName("Radius");
    form->addRow("Radius", radius_);

    angle1_ = new QLineEdit("0", this);
    angle1_->setObjectName("angle1");
    angle1_->setAccessibleName("Angle 1 (deg)");
    form->addRow("Angle 1 (deg)", angle1_);

    angle2_ = new QLineEdit("90", this);
    angle2_->setObjectName("angle2");
    angle2_->setAccessibleName("Angle 2 (deg)");
    form->addRow("Angle 2 (deg)", angle2_);

    secondPoint_ = new QCheckBox("Include second point (arc / chord)", this);
    secondPoint_->setObjectName("secondPoint");
    secondPoint_->setAccessibleName("Include second point");
    form->addRow("", secondPoint_);

    labelTemplate_ = new QLineEdit(defaultLabelTemplate(MarkerKind::Point), this);
    labelTemplate_->setObjectName("labelTemplate");
    labelTemplate_->setAccessibleName("Label template");
    labelTemplate_->setPlaceholderText("%name %trace %x %y %dx %dy %slope %radius %angle (%% literal)");
    form->addRow("Label template", labelTemplate_);

    preview_ = new QLabel(this);
    preview_->setObjectName("labelPreview");
    preview_->setAccessibleName("Label preview");
    preview_->setWordWrap(true);
    preview_->setFrameShape(QFrame::StyledPanel);
    form->addRow("Preview", preview_);

    buttons_ = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    form->addRow(buttons_);

    connect(buttons_, &QDialogButtonBox::accepted, this, [this] {
        updatePreview();
        if (valid_) accept();
    });
    connect(buttons_, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto refresh = [this] { updateFieldVisibility(); updatePreview(); };
    connect(kind_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        if (!templateCustom_) {
            const MarkerKind k = parseMarkerKind(kind_->currentData().toString());
            labelTemplate_->blockSignals(true);
            labelTemplate_->setText(defaultLabelTemplate(k));
            labelTemplate_->blockSignals(false);
        }
        updateFieldVisibility();
        updatePreview();
    });
    connect(labelTemplate_, &QLineEdit::textEdited, this, [this] {
        templateCustom_ = true;
        updatePreview();
    });
    connect(name_, &QLineEdit::textChanged, this, refresh);
    connect(traceA_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, refresh);
    connect(traceB_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, refresh);
    connect(strip_, QOverload<int>::of(&QSpinBox::valueChanged), this, refresh);
    connect(axis_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, refresh);
    connect(mode_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, refresh);
    connect(posValue_, &QLineEdit::textChanged, this, refresh);
    connect(mode2_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, refresh);
    connect(pos2Value_, &QLineEdit::textChanged, this, refresh);
    connect(edge_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, refresh);
    connect(crossingN_, QOverload<int>::of(&QSpinBox::valueChanged), this, refresh);
    connect(sense_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, refresh);
    connect(centerX_, &QLineEdit::textChanged, this, refresh);
    connect(centerY_, &QLineEdit::textChanged, this, refresh);
    connect(radius_, &QLineEdit::textChanged, this, refresh);
    connect(angle1_, &QLineEdit::textChanged, this, refresh);
    connect(angle2_, &QLineEdit::textChanged, this, refresh);
    connect(secondPoint_, &QCheckBox::toggled, this, refresh);

    updateFieldVisibility();
    updatePreview();
}

void MarkerCreateDialog::updateFieldVisibility() {
    const MarkerKind k = parseMarkerKind(kind_->currentData().toString());
    const PositionMode pm = parsePositionMode(mode_->currentData().toString());
    const PositionMode pm2 = parsePositionMode(mode2_->currentData().toString());

    const QString tip = markerTooltip(k);
    kind_->setToolTip(tip);
    bindkeyHint_->setText(tip);

    const bool twoPointKind = (k == MarkerKind::Delta || k == MarkerKind::AbDelta);
    const bool circular = (k == MarkerKind::Circular);
    const bool traceNone = (traceA_->currentData().toInt() < 0);

    traceA_->setEnabled(true);
    traceB_->setEnabled(k == MarkerKind::AbDelta);
    strip_->setEnabled(k == MarkerKind::Vertical || k == MarkerKind::Horizontal);
    axis_->setEnabled(k == MarkerKind::Horizontal);

    const bool modeSelectable = (k != MarkerKind::Edge && k != MarkerKind::Spec) && !(circular && traceNone);
    mode_->setEnabled(modeSelectable);
    if (k == MarkerKind::Edge) posLabel_->setText("Level (y)");
    else if (k == MarkerKind::Spec) posLabel_->setText("Limit (y)");
    else if (k == MarkerKind::Horizontal && pm == PositionMode::X) posLabel_->setText("Level (y)");
    else if (pm == PositionMode::YCrossing) posLabel_->setText("Level (y)");
    else posLabel_->setText("X value");
    posValue_->setEnabled(!(circular && traceNone) &&
                          (k == MarkerKind::Edge || k == MarkerKind::Spec || pm == PositionMode::X || pm == PositionMode::YCrossing));

    const bool showSecond = twoPointKind || (circular && !traceNone && secondPoint_->isChecked());
    mode2_->setEnabled(showSecond);
    pos2Label_->setText(pm2 == PositionMode::YCrossing ? "Second level (y)" : "Second X");
    pos2Value_->setEnabled(showSecond && (pm2 == PositionMode::X || pm2 == PositionMode::YCrossing));

    const bool usesCrossing = (k == MarkerKind::Edge || pm == PositionMode::YCrossing || (showSecond && pm2 == PositionMode::YCrossing));
    edge_->setEnabled(usesCrossing);
    crossingN_->setEnabled(usesCrossing);
    sense_->setEnabled(k == MarkerKind::Spec);

    centerX_->setEnabled(circular);
    centerY_->setEnabled(circular);
    radius_->setEnabled(circular && traceNone);
    angle1_->setEnabled(circular && traceNone);
    angle2_->setEnabled(circular && traceNone && secondPoint_->isChecked());
    secondPoint_->setEnabled(circular);
}

WaveMarker MarkerCreateDialog::buildUnchecked() const {
    WaveMarker m;
    m.name = name_->text().trimmed();
    m.kind = parseMarkerKind(kind_->currentData().toString());
    m.trace = traceA_->currentData().toInt();
    m.traceB = traceB_->count() > 0 ? traceB_->currentData().toInt() : -1;
    m.strip = strip_->value();
    m.axis = axis_->currentData().toInt();
    m.mode = parsePositionMode(mode_->currentData().toString());
    m.mode2 = parsePositionMode(mode2_->currentData().toString());
    m.edge = edge_->currentData().toString();
    // ponytail: dialog shares edge direction and crossing index across endpoints 1 and 2; add separate controls if needed
    m.edge2 = m.edge;
    m.n = crossingN_->value();
    m.n2 = crossingN_->value();
    m.sense = sense_->currentData().toString();
    m.labelTemplate = labelTemplate_->text();
    m.hasSecondPoint = secondPoint_->isChecked();

    if (m.kind == MarkerKind::Edge || m.kind == MarkerKind::Spec) {
        m.y = parseFiniteSi(posValue_->text(), m.kind == MarkerKind::Edge ? "level" : "limit");
        m.mode = (m.kind == MarkerKind::Edge) ? PositionMode::YCrossing : PositionMode::X;
    } else if (m.kind == MarkerKind::Horizontal && m.mode == PositionMode::X) {
        m.y = parseFiniteSi(posValue_->text(), "level");
    } else if (m.kind == MarkerKind::Circular && m.trace < 0) {
        m.centerX = parseFiniteSi(centerX_->text(), "center X");
        m.centerY = parseFiniteSi(centerY_->text(), "center Y");
        m.radius = parseFiniteSi(radius_->text(), "radius");
        m.angleDeg = parseFiniteSi(angle1_->text(), "angle 1");
        if (m.hasSecondPoint) m.angle2Deg = parseFiniteSi(angle2_->text(), "angle 2");
    } else {
        if (m.mode == PositionMode::X) m.x = parseFiniteSi(posValue_->text(), "position x");
        else if (m.mode == PositionMode::YCrossing) m.y = parseFiniteSi(posValue_->text(), "crossing level");
        if (m.kind == MarkerKind::Circular) {
            m.centerX = parseFiniteSi(centerX_->text(), "center X");
            m.centerY = parseFiniteSi(centerY_->text(), "center Y");
        }
        const bool needSecond = (m.kind == MarkerKind::Delta || m.kind == MarkerKind::AbDelta ||
                                 (m.kind == MarkerKind::Circular && m.hasSecondPoint));
        if (needSecond) {
            if (m.mode2 == PositionMode::X) m.x2 = parseFiniteSi(pos2Value_->text(), "second position x");
            else if (m.mode2 == PositionMode::YCrossing) m.y2 = parseFiniteSi(pos2Value_->text(), "second crossing level");
        }
    }
    return m;
}

void MarkerCreateDialog::updatePreview() {
    try {
        WaveMarker m = buildUnchecked();
        if (m.name.isEmpty()) m.name = "M?";
        const MarkerReadout r = evaluateMarker(m, traces_, ctx_);
        QString text = r.label;
        if (!r.unknownTokens.isEmpty()) {
            text += "  (unknown: " + r.unknownTokens.join(", ") + ")";
        }
        preview_->setText(text);
        valid_ = true;
    } catch (const std::exception& e) {
        preview_->setText(QString::fromUtf8("\xe2\x9c\x97 ") + QString::fromUtf8(e.what()));
        valid_ = false;
    }
    if (QPushButton* ok = buttons_->button(QDialogButtonBox::Ok)) ok->setEnabled(valid_);
}

WaveMarker MarkerCreateDialog::marker() const {
    WaveMarker m = buildUnchecked();
    evaluateMarker(m, traces_, ctx_);
    return m;
}

QString MarkerCreateDialog::previewText() const { return preview_->text(); }

void MarkerCreateDialog::setName(const QString& name) { name_->setText(name); }
void MarkerCreateDialog::setKind(MarkerKind kind) {
    const int idx = kind_->findData(markerKindName(kind));
    if (idx >= 0) kind_->setCurrentIndex(idx);
}
void MarkerCreateDialog::setTraceA(int traceIndex) {
    const int idx = traceA_->findData(traceIndex);
    if (idx >= 0) traceA_->setCurrentIndex(idx);
}
void MarkerCreateDialog::setTraceB(int traceIndex) {
    const int idx = traceB_->findData(traceIndex);
    if (idx >= 0) traceB_->setCurrentIndex(idx);
}
void MarkerCreateDialog::setStrip(int strip) { strip_->setValue(strip); }
void MarkerCreateDialog::setAxis(int axis) {
    const int idx = axis_->findData(axis);
    if (idx >= 0) axis_->setCurrentIndex(idx);
}
void MarkerCreateDialog::setPositionMode(PositionMode mode) {
    const int idx = mode_->findData(positionModeName(mode));
    if (idx >= 0) mode_->setCurrentIndex(idx);
}
void MarkerCreateDialog::setPositionValue(const QString& text) { posValue_->setText(text); }
void MarkerCreateDialog::setSecondPositionMode(PositionMode mode) {
    const int idx = mode2_->findData(positionModeName(mode));
    if (idx >= 0) mode2_->setCurrentIndex(idx);
}
void MarkerCreateDialog::setSecondPositionValue(const QString& text) { pos2Value_->setText(text); }
void MarkerCreateDialog::setEdge(const QString& edge, int n) {
    const int idx = edge_->findData(edge);
    if (idx >= 0) edge_->setCurrentIndex(idx);
    crossingN_->setValue(n);
}
void MarkerCreateDialog::setSpecSense(const QString& sense) {
    const int idx = sense_->findData(sense);
    if (idx >= 0) sense_->setCurrentIndex(idx);
}
void MarkerCreateDialog::setCenter(double cx, double cy) {
    centerX_->setText(numberText(cx));
    centerY_->setText(numberText(cy));
}
void MarkerCreateDialog::setRadius(double r) { radius_->setText(numberText(r)); }
void MarkerCreateDialog::setAngles(double angle1Deg, double angle2Deg, bool useSecondPoint) {
    angle1_->setText(numberText(angle1Deg));
    angle2_->setText(numberText(angle2Deg));
    secondPoint_->setChecked(useSecondPoint);
}
void MarkerCreateDialog::setLabelTemplate(const QString& tmpl) {
    templateCustom_ = true;
    labelTemplate_->setText(tmpl);
    updatePreview();
}

}  // namespace app
