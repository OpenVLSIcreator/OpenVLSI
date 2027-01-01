#include "app/plot.h"

#include "sim/calc.h"

#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QWheelEvent>

#include <QJsonValue>

#include <algorithm>
#include <climits>
#include <cmath>
#include <stdexcept>

namespace app {

QString si(double v, int digits) { return QString::fromStdString(sim::si(v, digits)); }

namespace {
// ticks a "nice" step apart (1, 2 or 5 times a power of ten) across [lo, hi]
std::vector<double> ticks(double lo, double hi) {
    std::vector<double> out;
    if (!(hi > lo)) return out;
    const double raw = (hi - lo) / 6, mag = std::pow(10, std::floor(std::log10(raw)));
    const double step = mag * (raw / mag >= 5 ? 5 : raw / mag >= 2 ? 2 : 1);
    for (double t = std::ceil(lo / step) * step; t <= hi + step * 1e-9; t += step) out.push_back(std::abs(t) < step * 1e-9 ? 0 : t);
    return out;
}
}  // namespace

Plot::Plot(QWidget* parent) : QWidget(parent) {
    setAccessibleName("Waveform plot");
    setMinimumSize(320, 200);
    setMouseTracking(true);
    setFocusPolicy(Qt::ClickFocus);
}

namespace {
[[noreturn]] void refuse(const QString& why) { throw std::runtime_error(why.toStdString()); }
}

void Plot::setTraces(std::vector<PlotTrace> traces, bool logX, const QString& xLabel, bool fitView) {
    traces_ = std::move(traces);
    xLabel_ = xLabel;
    logX_ = fitView ? logX : logX_;
    for (Marker& m : markers_) {  // a marker stays with its trace; a line with its strip, while there is one
        if (m.trace >= 0 && m.trace < (int)traces_.size()) m.strip = traces_[(size_t)m.trace].strip, m.axis = axisOf(m.trace);
        else m.strip = std::min(m.strip, strips() - 1);
    }
    if (fitView) fit(), history_.clear();
    else fixed_.clear(), update();
}

int Plot::strips() const {
    int n = 1;
    for (const auto& t : traces_) n = std::max(n, t.strip + 1);
    return n;
}

QString Plot::axisUnit(int strip, int axis) const {
    for (size_t k = 0; k < traces_.size(); ++k)
        if (traces_[k].strip == strip && axisOf((int)k) == axis) return traces_[k].unit;
    return {};
}
int Plot::axisOf(int trace) const {
    if (xy_) return 0;
    for (const auto& t : traces_)
        if (t.strip == traces_[(size_t)trace].strip) return t.unit == traces_[(size_t)trace].unit ? 0 : 1;
    return 0;
}
bool Plot::rightAxis() const {
    for (size_t k = 0; k < traces_.size(); ++k)
        if (axisOf((int)k)) return true;
    return false;
}

QRectF Plot::stripRect(int strip) const {
    const int n = strips();
    const double gap = 8, all = std::max(10, height() - 56), h = (all - gap * (n - 1)) / n;
    return QRectF(70, 16 + strip * (h + gap), std::max(10, width() - (rightAxis() ? 140 : 90)), h);
}
int Plot::stripAt(const QPointF& at) const {
    for (int s = 0; s + 1 < strips(); ++s)
        if (at.y() < stripRect(s).bottom() + 4) return s;
    return strips() - 1;
}

void Plot::fit() {
    bool any = false;
    double lo = 0, hi = 1;
    for (const auto& t : traces_)
        for (const double x : t.x) {
            if (logX_ && x <= 0) continue;  // a log axis shows the positive part
            lo = any ? std::min(lo, x) : x, hi = any ? std::max(hi, x) : x, any = true;
        }
    if (any && hi == lo) lo -= 0.5, hi += 0.5;
    fixed_.clear();
    setXRange(lo, hi);
}

void Plot::setXRange(double lo, double hi) {
    if (lo > hi) std::swap(lo, hi);
    if (logX_ && lo <= 0) lo = hi > 0 ? hi / 1e6 : 1;
    if (hi == lo) return;
    x0_ = lo, x1_ = hi;
    update();
}

void Plot::setYRange(int strip, int axis, double lo, double hi) {
    if (!(lo < hi)) refuse("the lower limit must be under the upper one");
    if (logY_ && lo <= 0) refuse("a log axis has no 0 or negative values");
    fixed_[{strip, axis}] = {lo, hi};
    update();
}

std::pair<double, double> Plot::yRange(int strip, int axis) const {  // as set, else what fits what is visible in x
    if (const auto it = fixed_.find({strip, axis}); it != fixed_.end()) return it->second;
    bool any = false;
    double lo = 0, hi = 1;
    for (size_t k = 0; k < traces_.size(); ++k) {
        const PlotTrace& t = traces_[k];
        if (t.strip != strip || axisOf((int)k) != axis) continue;
        for (size_t i = 0; i < t.x.size(); ++i) {
            if (t.x[i] < x0_ || t.x[i] > x1_ || !std::isfinite(t.y[i]) || (logY_ && t.y[i] <= 0)) continue;
            lo = any ? std::min(lo, t.y[i]) : t.y[i], hi = any ? std::max(hi, t.y[i]) : t.y[i], any = true;
        }
    }
    if (logY_) {
        if (!any) return {1, 10};
        if (hi == lo) return {lo / 2, hi * 2};
        const double pad = std::pow(hi / lo, 0.05);
        return {lo / pad, hi * pad};
    }
    const double pad = hi > lo ? (hi - lo) * 0.05 : std::max(std::abs(hi) * 0.05, 1e-12);
    return {lo - pad, hi + pad * 3};  // room above for the names
}

void Plot::setLog(bool x, bool y) {
    auto positive = [&](bool ofX) {
        for (const auto& t : traces_)
            for (const double d : ofX ? t.x : t.y)
                if (d > 0) return true;
        return traces_.empty();
    };
    if (x && !positive(true)) refuse("nothing on the x axis is above 0: it cannot be log");
    if (y && !positive(false)) refuse("no trace is above 0: the y axis cannot be log");
    remember();
    const bool refit = x != logX_;
    logX_ = x, logY_ = y;
    fixed_.clear();
    if (refit) {
        fit();
    } else {
        update();
    }
}

void Plot::remember() {
    history_.push_back({x0_, x1_, fixed_});
    if (history_.size() > 50) history_.erase(history_.begin());
}
bool Plot::undoZoom() {
    if (history_.empty()) return false;
    const View view = history_.back();
    history_.pop_back();
    x0_ = view.x0, x1_ = view.x1, fixed_ = view.y;
    if (logX_ && x0_ <= 0) x0_ = x1_ / 1e6;
    update();
    return true;
}

void Plot::setSmith(bool on) {
    smith_ = on;
    update();
    emit cursorsChanged();  // they read otherwise
}

void Plot::setSearchHits(const std::vector<WaveHit>& hits, int activeIndex) {
    searchHits_ = hits;
    activeSearchHit_ = activeIndex;
    update();
}

void Plot::clearSearchHits() {
    searchHits_.clear();
    activeSearchHit_ = -1;
    update();
}

void Plot::setCursor(int k, double x) {
    cursors_[k] = x;
    update();
    emit cursorsChanged();
}

namespace {
template <class V, class U>
std::optional<V> between(const std::vector<double>& xs, const std::vector<V>& ys, double x, U u) {
    for (size_t k = 1; k < xs.size() && k < ys.size(); ++k) {
        const double a = u(xs[k - 1]), b = u(xs[k]), v = u(x);
        if ((v - a) * (v - b) > 0) continue;
        const double f = a == b ? 0 : (v - a) / (b - a);
        return ys[k - 1] + f * (ys[k] - ys[k - 1]);
    }
    return std::nullopt;
}
}  // namespace
std::optional<double> Plot::valueAt(const PlotTrace& t, double x) const { return between(t.x, t.y, x, [this](double d) { return u(d); }); }
std::optional<std::complex<double>> Plot::complexAt(const PlotTrace& t, double x) const { return between(t.x, t.z, x, [this](double d) { return u(d); }); }

// ---- markers

const Marker* Plot::marker(const QString& name) const {
    for (const Marker& m : markers_)
        if (m.name == name) return &m;
    return nullptr;
}

QJsonObject Plot::markerInfo(const Marker& m) const {
    QJsonObject o{{"name", m.name}, {"kind", m.kind}};
    const PlotTrace* t = m.trace >= 0 && m.trace < (int)traces_.size() ? &traces_[(size_t)m.trace] : nullptr;
    if (t) o["trace"] = m.trace, o["expression"] = t->name;
    auto at = [&](const char* key, double x) {
        const auto y = valueAt(*t, x);
        if (!y) refuse(t->name + " has no value at " + si(x));
        o[key] = *y;
        return *y;
    };
    if (m.kind == "point" || m.kind == "delta") {
        o["x"] = m.x;
        const double a = at("y", m.x);
        if (m.kind == "delta") {
            o["x2"] = m.x2;
            const double b = at("y2", m.x2);
            o["dx"] = m.x2 - m.x, o["dy"] = b - a;
            if (m.x2 != m.x) o["slope"] = (b - a) / (m.x2 - m.x);
        }
    } else if (m.kind == "vertical") {
        o["x"] = m.x;
        QStringList there;
        for (const auto& tr : traces_)
            if (const auto y = valueAt(tr, m.x)) there << tr.name + " = " + si(*y, 6);
        o["note"] = there.join(", ");
    } else if (m.kind == "horizontal") {
        o["y"] = m.y;
    } else if (m.kind == "edge") {
        int found = 0;
        for (size_t k = 1; k < t->y.size(); ++k) {
            const double a = t->y[k - 1] - m.y, b = t->y[k] - m.y;
            const bool rising = a < 0 && b >= 0, falling = a > 0 && b <= 0;
            if (!((rising && m.edge != "falling") || (falling && m.edge != "rising")) || ++found != m.n) continue;
            o["x"] = t->x[k - 1] + (t->x[k] - t->x[k - 1]) * a / (a - b);
            o["y"] = m.y;
            o["note"] = QString("crossing %1, %2").arg(m.n).arg(rising ? "rising" : "falling");
            return o;
        }
        refuse(QString("%1 crosses %2 (%3) only %4 time(s)").arg(t->name, si(m.y), m.edge).arg(found));
    } else {  // spec: where it first breaks the limit
        o["y"] = m.y;
        const bool top = m.sense == "max";
        QString verdict = "pass";
        for (size_t k = 0; k < t->y.size(); ++k)
            if (top ? t->y[k] > m.y : t->y[k] < m.y) {
                double x = t->x[k];
                if (k) x = t->x[k - 1] + (t->x[k] - t->x[k - 1]) * (m.y - t->y[k - 1]) / (t->y[k] - t->y[k - 1]);
                o["x"] = x;
                verdict = "fail from " + si(x, 6);
                break;
            }
        o["note"] = QString("%1 %2: %3").arg(top ? "at most" : "at least", si(m.y, 6), verdict);
    }
    return o;
}

QString Plot::addMarker(Marker m) {
    static const QStringList kinds{"point", "vertical", "horizontal", "delta", "edge", "spec"};
    if (xy_ || smith_) refuse("markers need a plot over its own scale, not x-y or a Smith chart");
    if (!kinds.contains(m.kind)) refuse("a marker is " + kinds.join(", "));
    const bool onTrace = m.kind != "vertical" && m.kind != "horizontal";
    if (onTrace && (m.trace < 0 || m.trace >= (int)traces_.size())) refuse("a " + m.kind + " marker needs a trace of the plot (by its position, from 0)");
    if (!onTrace) m.trace = -1;
    if (onTrace) m.strip = traces_[(size_t)m.trace].strip, m.axis = axisOf(m.trace);
    if (m.strip < 0 || m.strip >= strips()) refuse("no such strip");
    if (m.kind == "edge" && m.n < 1) refuse("the nth crossing: n is 1 or more");
    if (m.name.isEmpty())
        for (int k = 1; m.name.isEmpty() || marker(m.name); ++k) m.name = "M" + QString::number(k);
    else if (marker(m.name))
        refuse("there is a marker " + m.name + " already");
    markerInfo(m);  // that it says something
    markers_.push_back(m);
    update();
    emit markersChanged();
    return m.name;
}

void Plot::changeMarker(const QString& name, const Marker& to) {
    for (Marker& m : markers_)
        if (m.name == name) {
            if (to.name.isEmpty()) refuse("a marker needs a name");
            if (to.name != name && marker(to.name)) refuse("there is a marker " + to.name + " already");
            markerInfo(to);
            m = to;
            update();
            emit markersChanged();
            return;
        }
    refuse("no marker " + name);
}

bool Plot::removeMarker(const QString& name) {
    const size_t before = markers_.size();
    markers_.erase(std::remove_if(markers_.begin(), markers_.end(), [&](const Marker& m) { return name.isEmpty() || m.name == name; }), markers_.end());
    update();
    emit markersChanged();
    return markers_.size() != before;
}

void Plot::forgetTrace(int removed) {
    markers_.erase(std::remove_if(markers_.begin(), markers_.end(), [&](const Marker& m) { return m.trace == removed; }), markers_.end());
    for (Marker& m : markers_)
        if (m.trace > removed) --m.trace;
}

// ---- where things are

QPointF Plot::smithPoint(std::complex<double> g) const {
    double most = 1;  // the unit circle, or what an active circuit reflects beyond it
    for (const auto& t : traces_)
        for (size_t k = 0; k < t.z.size(); ++k) if (t.x[k] >= x0_ && t.x[k] <= x1_ && std::isfinite(std::abs(t.z[k]))) most = std::max(most, std::abs(t.z[k]));
    const double r = (std::min(width(), height()) / 2.0 - 24) / most;
    return QPointF(width() / 2.0 + r * g.real(), height() / 2.0 - r * g.imag());
}

void Plot::paintSmith(QPainter& p) {
    const QColor grid = palette().mid().color(), ink = palette().text().color();
    const QPointF centre = smithPoint(0);
    const double unit = smithPoint(1).x() - centre.x();
    QPainterPath disc;
    disc.addEllipse(centre, unit, unit);
    p.save();
    p.setClipPath(disc);
    p.setPen(QPen(grid, 1));
    p.drawLine(smithPoint(-1), smithPoint(1));
    for (const double v : {0.2, 0.5, 1.0, 2.0, 5.0}) {
        p.drawEllipse(smithPoint(v / (v + 1)), unit / (v + 1), unit / (v + 1));                                   // resistance v
        for (const double s : {v, -v}) p.drawEllipse(smithPoint({1, 1 / s}), unit / v, unit / v);  // reactance v and -v
    }
    p.restore();
    p.setPen(QPen(ink, 1));
    p.drawPath(disc);
    for (const double v : {0.0, 0.2, 0.5, 1.0, 2.0, 5.0}) {
        p.drawText(smithPoint((v - 1) / (v + 1)) + QPointF(3, -3), QString::number(v));
        if (v == 0) continue;
        for (const double s : {v, -v}) {  // where the reactance's arc meets the rim
            const std::complex<double> j(0, s), g = (j - 1.0) / (j + 1.0);
            const QPointF at = smithPoint(g * (1 + 14 / unit));
            p.drawText(QRectF(at.x() - 20, at.y() - 8, 40, 16), Qt::AlignCenter, (s < 0 ? "-j" : "j") + QString::number(v));
        }
    }
    for (const auto& t : traces_) {
        QPainterPath path;
        bool started = false;
        for (size_t k = 0; k < t.z.size(); ++k) {
            if (t.x[k] < x0_ || t.x[k] > x1_ || !std::isfinite(std::abs(t.z[k]))) continue;
            started ? path.lineTo(smithPoint(t.z[k])) : path.moveTo(smithPoint(t.z[k]));
            started = true;
        }
        p.setPen(QPen(t.color, 1.6));
        p.drawPath(path);
        for (int k = 0; k < 2; ++k)
            if (const auto g = cursors_[k] ? complexAt(t, *cursors_[k]) : std::nullopt) {
                p.setBrush(t.color);
                p.drawEllipse(smithPoint(*g), 3.5, 3.5);
                p.setBrush(Qt::NoBrush);
                p.drawText(smithPoint(*g) + QPointF(6, -4), k ? "B" : "A");
            }
    }
}

double Plot::px(double x) const {
    const QRectF a = stripRect(0);
    return a.left() + (u(x) - u(x0_)) / (u(x1_) - u(x0_)) * a.width();
}
double Plot::py(int strip, int axis, double y) const {
    const QRectF a = stripRect(strip);
    const auto [lo, hi] = yRange(strip, axis);
    return a.bottom() - (v(y) - v(lo)) / (v(hi) - v(lo)) * a.height();
}
double Plot::xAt(double p) const {
    const QRectF a = stripRect(0);
    const double d = u(x0_) + (p - a.left()) / a.width() * (u(x1_) - u(x0_));
    return logX_ ? std::pow(10, d) : d;
}
double Plot::yAt(int strip, int axis, double p) const {
    const QRectF a = stripRect(strip);
    const auto [lo, hi] = yRange(strip, axis);
    const double d = v(lo) + (a.bottom() - p) / a.height() * (v(hi) - v(lo));
    return logY_ ? std::pow(10, d) : d;
}

bool Plot::monotonic(const PlotTrace& t) const { return std::is_sorted(t.x.begin(), t.x.end()); }

int Plot::traceAt(const QPointF& at) const {
    const int strip = stripAt(at);
    double best = 36;  // within 6 px
    int found = -1;
    for (size_t k = 0; k < traces_.size(); ++k) {
        const PlotTrace& t = traces_[k];
        if (t.strip != strip) continue;
        const int axis = axisOf((int)k);
        const auto [lo, hi] = yRange(strip, axis);
        const QRectF a = stripRect(strip);
        auto map = [&](size_t i) {
            return QPointF(a.left() + (u(t.x[i]) - u(x0_)) / (u(x1_) - u(x0_)) * a.width(), a.bottom() - (v(t.y[i]) - v(lo)) / (v(hi) - v(lo)) * a.height());
        };
        for (size_t i = 1; i < t.x.size(); ++i) {  // the distance to each segment
            const QPointF p = map(i - 1), q = map(i), d = q - p;
            if (std::max(p.x(), q.x()) < at.x() - 6 || std::min(p.x(), q.x()) > at.x() + 6) continue;
            const double len = QPointF::dotProduct(d, d), f = len > 0 ? std::clamp(QPointF::dotProduct(at - p, d) / len, 0.0, 1.0) : 0;
            const QPointF off = at - (p + f * d);
            if (const double far = QPointF::dotProduct(off, off); far < best) best = far, found = (int)k;
        }
    }
    return found;
}

int Plot::markerAt(const QPointF& at, int* end) const {
    for (int k = (int)markers_.size() - 1; k >= 0; --k) {
        const Marker& m = markers_[(size_t)k];
        QJsonObject o;
        try { o = markerInfo(m); } catch (const std::exception&) { continue; }
        auto near = [&](double x, double y) { return std::hypot(px(x) - at.x(), py(m.strip, m.axis, y) - at.y()) <= 7; };
        *end = 0;
        if (m.kind == "vertical" && std::abs(px(m.x) - at.x()) <= 4) return k;
        if ((m.kind == "horizontal" || m.kind == "spec" || m.kind == "edge") && stripAt(at) == m.strip && std::abs(py(m.strip, m.axis, m.y) - at.y()) <= 4) return k;
        if ((m.kind == "point" || m.kind == "delta") && near(m.x, o.value("y").toDouble())) return k;
        if (m.kind == "delta" && near(m.x2, o.value("y2").toDouble())) return *end = 1, k;
    }
    return -1;
}

// ---- painting

void Plot::paintEvent(QPaintEvent*) {
    QPainter p(this);
    draw(p);
}

void Plot::draw(QPainter& p) {
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(rect(), palette().base());
    p.setFont(QFont(font().family(), 10));
    if (smith_) return paintSmith(p);
    for (int s = 0; s < strips(); ++s) {
        paintStrip(p, s);
        if (!searchHits_.empty()) paintHits(p, stripRect(s), x0_, x1_, logX_, searchHits_, activeSearchHit_);
    }
    const QRectF a = stripRect(strips() - 1);
    p.setPen(palette().text().color());
    if (traces_.empty() && !hint_.isEmpty()) p.drawText(a, Qt::AlignCenter | Qt::TextWordWrap, hint_);
    p.drawText(QRectF(a.left(), a.bottom() + 20, a.width(), 16), Qt::AlignHCenter, xLabel_ + (logX_ ? " (log)" : ""));
    paintMarkers(p);
    for (int k = 0; k < 2; ++k)
        if (!xy_ && cursors_[k] && *cursors_[k] >= x0_ && *cursors_[k] <= x1_) {
            p.setPen(QPen(palette().text().color(), 1, k ? Qt::DotLine : Qt::DashLine));
            p.drawLine(QPointF(px(*cursors_[k]), stripRect(0).top()), QPointF(px(*cursors_[k]), a.bottom()));
            p.drawText(QPointF(px(*cursors_[k]) + 3, a.bottom() - 4), k ? "B" : "A");
        }
    if (dragFrom_ && dragTrace_ >= 0 && stripAt(dragTo_) != traces_[(size_t)dragTrace_].strip) {
        p.setPen(QPen(traces_[(size_t)dragTrace_].color, 2));
        p.setBrush(Qt::NoBrush);
        p.drawRect(stripRect(stripAt(dragTo_)));
    } else if (dragFrom_ && dragMarker_ < 0) {
        const QRectF strip = stripRect(stripAt(*dragFrom_));
        const bool box = std::abs(dragTo_.y() - dragFrom_->y()) > 12;
        QColor fill = palette().highlight().color();
        fill.setAlpha(50);
        p.fillRect(QRectF(QPointF(dragFrom_->x(), box ? dragFrom_->y() : strip.top()), QPointF(dragTo_.x(), box ? dragTo_.y() : strip.bottom())).normalized() & strip, fill);
    }
}

void Plot::paintStrip(QPainter& p, int strip) {
    const QRectF a = stripRect(strip);
    const QColor grid = palette().mid().color(), ink = palette().text().color();
    const bool last = strip == strips() - 1;
    // grid and tick labels: decades (and 2..9) on a log axis
    auto marks = [](double lo, double hi, bool log) {
        std::vector<std::pair<double, bool>> out;  // value, labelled
        if (log && hi / lo > 3) {
            for (double d = std::floor(std::log10(lo)); d <= std::ceil(std::log10(hi)); ++d)
                for (int m = 1; m < 10; ++m)
                    if (const double x = m * std::pow(10, d); x >= lo && x <= hi) out.emplace_back(x, m == 1);
        } else {
            for (const double t : ticks(lo, hi)) out.emplace_back(t, true);
        }
        return out;
    };
    for (const auto& [x, major] : marks(x0_, x1_, logX_)) {
        p.setPen(QPen(grid, major ? 1 : 0.5, major ? Qt::SolidLine : Qt::DotLine));
        p.drawLine(QPointF(px(x), a.top()), QPointF(px(x), a.bottom()));
        if (major && last) {
            p.setPen(ink);
            p.drawText(QRectF(px(x) - 40, a.bottom() + 4, 80, 16), Qt::AlignHCenter | Qt::AlignTop, si(x, 3));
        }
    }
    for (int axis = 0; axis < 2; ++axis) {
        bool used = axis == 0;
        for (size_t k = 0; k < traces_.size(); ++k) used = used || (traces_[k].strip == strip && axisOf((int)k) == axis);
        if (!used) continue;
        const auto [lo, hi] = yRange(strip, axis);
        const QString unit = axisUnit(strip, axis);
        for (const auto& [y, major] : marks(lo, hi, logY_)) {
            const double at = py(strip, axis, y);
            if (axis == 0) p.setPen(QPen(grid, major ? 1 : 0.5, major ? Qt::SolidLine : Qt::DotLine)), p.drawLine(QPointF(a.left(), at), QPointF(a.right(), at));
            if (!major) continue;
            p.setPen(ink);
            if (axis == 0) p.drawText(QRectF(0, at - 8, a.left() - 6, 16), Qt::AlignRight | Qt::AlignVCenter, si(y, 3));
            else p.drawText(QRectF(a.right() + 6, at - 8, 62, 16), Qt::AlignLeft | Qt::AlignVCenter, si(y, 3));
        }
        if (!unit.isEmpty()) {
            p.setPen(ink);
            p.drawText(QRectF(axis ? a.right() + 6 : 4, a.top() - 15, 62, 14), Qt::AlignLeft | Qt::AlignBottom | Qt::TextDontClip, "(" + unit + ")");
        }
    }
    p.setPen(QPen(ink, 1));
    p.setBrush(Qt::NoBrush);
    p.drawRect(a);

    // traces: at most two points per pixel column (the column's extremes) once a trace is denser than the screen
    // ponytail: rebuilt every paint; cache per trace and x range when traces reach 10^7 points
    p.save();
    p.setClipRect(a);
    for (size_t index = 0; index < traces_.size(); ++index) {
        const PlotTrace& t = traces_[index];
        if (t.strip != strip || t.x.empty()) continue;
        const int axis = axisOf((int)index);
        const auto [lo, hi] = yRange(strip, axis);
        const double xa = u(x0_), xs = a.width() / (u(x1_) - u(x0_)), ya = v(lo), ys = a.height() / (v(hi) - v(lo));
        auto mx = [&](double x) { return a.left() + (u(x) - xa) * xs; };
        auto my = [&](double y) { return a.bottom() - (v(y) - ya) * ys; };
        const bool sorted = monotonic(t);
        const auto [first, lastX] = std::minmax_element(t.x.begin(), t.x.end());
        const double jump = (*lastX - *first) / 2;  // a fall back this far is a new sweep (an eye's): the pen lifts
        QPainterPath path;
        bool started = false;
        int col = INT_MIN;
        double low = 0, high = 0;
        auto flush = [&] {
            if (col == INT_MIN) return;
            const QPointF l(col, my(low)), h(col, my(high));
            started ? path.lineTo(l) : path.moveTo(l);
            path.lineTo(h);
            started = true;
        };
        for (size_t k = 0; k < t.x.size(); ++k) {
            if ((logX_ && t.x[k] <= 0) || (logY_ && t.y[k] <= 0) || !std::isfinite(t.y[k])) continue;
            if (!sorted) {
                if (k && t.x[k - 1] - t.x[k] > jump) started = false;
                started ? path.lineTo(mx(t.x[k]), my(t.y[k])) : path.moveTo(mx(t.x[k]), my(t.y[k]));
                started = true;
                continue;
            }
            const int c = (int)std::floor(mx(t.x[k]));
            if (c != col) {
                flush();
                col = c, low = high = t.y[k];
            } else {
                low = std::min(low, t.y[k]), high = std::max(high, t.y[k]);
            }
        }
        flush();
        p.setPen(QPen(t.color, 2, t.dashed ? Qt::DashLine : Qt::SolidLine));
        p.setBrush(Qt::NoBrush);
        p.drawPath(path);
    }
    // which is which: each trace's name by a stroke of its colour, the text in the plot's ink
    double at = a.left() + 8;
    for (size_t index = 0; index < traces_.size(); ++index) {
        const PlotTrace& t = traces_[index];
        if (t.strip != strip) continue;
        const QString name = t.name + (axisOf((int)index) ? " (right)" : "");
        const double w = p.fontMetrics().horizontalAdvance(name) + 34;
        if (at + w > a.right()) break;  // the list beside the plot has them all
        QColor back = palette().base().color();
        back.setAlpha(200);
        p.fillRect(QRectF(at - 3, a.top() + 3, w - 4, 15), back);
        p.setPen(QPen(t.color, 2, t.dashed ? Qt::DashLine : Qt::SolidLine));
        p.drawLine(QPointF(at, a.top() + 11), QPointF(at + 14, a.top() + 11));
        p.setPen(ink);
        p.drawText(QPointF(at + 19, a.top() + 15), name);
        at += w;
    }
    p.restore();
}

void Plot::paintMarkers(QPainter& p) {
    if (xy_) return;
    const QColor ink = palette().text().color(), base = palette().base().color();
    std::vector<QRectF> labels;
    for (const Marker& m : markers_) {
        QJsonObject o;
        try { o = markerInfo(m); } catch (const std::exception&) { continue; }  // says nothing any more: the table says why
        const QRectF a = stripRect(m.strip);
        p.save();
        p.setClipRect(m.kind == "vertical" ? QRectF(a.left(), 0, a.width(), height()) : a);
        auto dot = [&](double x, double y) {
            const QPointF at(px(x), py(m.strip, m.axis, y));
            p.setPen(QPen(base, 2));  // a ring, so it stands off its trace
            p.setBrush(m.trace >= 0 ? traces_[(size_t)m.trace].color : ink);
            p.drawEllipse(at, 5, 5);
            return at;
        };
        auto label = [&](const QPointF& at, const QString& text) {
            const QRectF box(at.x() + 7, at.y() - 16, p.fontMetrics().horizontalAdvance(text) + 6, 14);
            QRectF in = box.right() > a.right() ? box.translated(-box.width() - 14, 0) : box;
            const auto taken = [&] { return std::any_of(labels.begin(), labels.end(), [&](const QRectF& l) { return l.intersects(in); }); };
            for (int k = 0; k < 8 && taken() && in.bottom() + in.height() < a.bottom(); ++k) in.translate(0, in.height() + 2);  // under those already there
            labels.push_back(in);
            QColor back = base;
            back.setAlpha(215);
            p.fillRect(in, back);
            p.setPen(ink);
            p.drawText(in, Qt::AlignCenter, text);
        };
        p.setPen(QPen(ink, 1, Qt::DashDotLine));
        if (m.kind == "vertical") {
            p.drawLine(QPointF(px(m.x), stripRect(0).top()), QPointF(px(m.x), stripRect(strips() - 1).bottom()));
            label(QPointF(px(m.x), stripRect(0).top() + 36), m.name + "  " + si(m.x));
        } else if (m.kind == "horizontal" || m.kind == "spec" || m.kind == "edge") {
            p.drawLine(QPointF(a.left(), py(m.strip, m.axis, m.y)), QPointF(a.right(), py(m.strip, m.axis, m.y)));
            if (o.contains("x")) {
                const QPointF at = dot(o.value("x").toDouble(), m.y);
                label(at, m.name + "  " + si(o.value("x").toDouble()) + (m.kind == "spec" ? "  fail" : ""));
            } else {
                label(QPointF(a.left() + 4, py(m.strip, m.axis, m.y)), m.name + "  " + si(m.y) + (m.kind == "spec" ? "  pass" : ""));
            }
        } else {
            const QPointF at = dot(m.x, o.value("y").toDouble());
            label(at, m.name + "  " + si(m.x) + ", " + si(o.value("y").toDouble()));
            if (m.kind == "delta") {
                const QPointF to = dot(m.x2, o.value("y2").toDouble());
                p.setPen(QPen(ink, 1, Qt::DashLine));
                p.drawLine(at, to);
                label((at + to) / 2, "dx " + si(o.value("dx").toDouble()) + "  dy " + si(o.value("dy").toDouble()) +
                                         (o.contains("slope") ? "  slope " + si(o.value("slope").toDouble()) : QString()));
            }
        }
        p.restore();
    }
}

// ---- the mouse

void Plot::mousePressEvent(QMouseEvent* e) {
    if (smith_) {  // the nearest point drawn
        double best = 400;  // within 20 px
        std::optional<double> x;
        for (const auto& t : traces_)
            for (size_t k = 0; k < t.z.size(); ++k) {
                if (t.x[k] < x0_ || t.x[k] > x1_) continue;
                const QPointF d = smithPoint(t.z[k]) - e->position();
                if (const double far = QPointF::dotProduct(d, d); far < best) best = far, x = t.x[k];
            }
        if (x && e->button() == Qt::LeftButton) setCursor(e->modifiers() & Qt::ShiftModifier ? 1 : 0, *x);
        return;
    }
    if (e->button() != Qt::LeftButton) return;
    dragFrom_ = e->position(), dragTo_ = e->position();
    dragMarker_ = xy_ ? -1 : markerAt(e->position(), &dragEnd_);
    dragTrace_ = dragMarker_ < 0 ? traceAt(e->position()) : -1;
}

void Plot::mouseMoveEvent(QMouseEvent* e) {
    mouse_ = e->position();
    if (!dragFrom_) return;
    dragTo_ = e->position();
    if (dragMarker_ >= 0) {
        Marker m = markers_[(size_t)dragMarker_];
        const double x = std::clamp(xAt(e->position().x()), x0_, x1_);
        if (m.kind == "point" || m.kind == "vertical") m.x = x;
        else if (m.kind == "delta") (dragEnd_ ? m.x2 : m.x) = x;
        else m.y = yAt(m.strip, m.axis, e->position().y());
        try {
            changeMarker(markers_[(size_t)dragMarker_].name, m);
        } catch (const std::exception&) {}  // past the trace's end, or a level it never crosses: the marker stays where it was
    }
    update();
}

void Plot::mouseReleaseEvent(QMouseEvent* e) {
    if (!dragFrom_ || e->button() != Qt::LeftButton) return;
    const QPointF from = *dragFrom_, to = e->position();
    dragFrom_.reset();
    const int trace = dragTrace_, held = dragMarker_;
    dragTrace_ = dragMarker_ = -1;
    update();
    if (held >= 0) return;
    const bool wide = std::abs(to.x() - from.x()) > 5, tall = std::abs(to.y() - from.y()) > 12;
    if (trace >= 0 && stripAt(to) != traces_[(size_t)trace].strip) return emit traceMoved(trace, stripAt(to));
    if (wide || tall) {  // a drag zooms: across, and down too when the box is tall
        remember();
        const int s = stripAt(from);
        if (tall)
            for (int axis = 0; axis < 2; ++axis) {
                const double a = yAt(s, axis, std::clamp(to.y(), stripRect(s).top(), stripRect(s).bottom())), b = yAt(s, axis, from.y());
                if (a != b) fixed_[{s, axis}] = {std::min(a, b), std::max(a, b)};
            }
        if (wide) setXRange(xAt(from.x()), xAt(to.x()));
        wheeling_ = false;
        return;
    }
    if (trace >= 0) emit traceClicked(trace);
    if (!xy_) setCursor(e->modifiers() & Qt::ShiftModifier ? 1 : 0, xAt(to.x()));  // a click places a cursor
}

void Plot::mouseDoubleClickEvent(QMouseEvent*) {
    remember();
    fit();
}

void Plot::wheelEvent(QWheelEvent* e) {
    if (smith_) return;
    if (!wheeling_) remember(), wheeling_ = true;  // one undo for a turn of the wheel
    const double f = std::pow(1.0015, -e->angleDelta().y()), at = u(xAt(e->position().x()));
    const double lo = at + (u(x0_) - at) * f, hi = at + (u(x1_) - at) * f;
    setXRange(logX_ ? std::pow(10, lo) : lo, logX_ ? std::pow(10, hi) : hi);
    e->accept();
}

}  // namespace app
