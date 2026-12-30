#include "app/wave_strips.h"

#include "sim/calc.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>
#include <tuple>

namespace app {

namespace {

[[noreturn]] void refuse(const QString& why) { throw std::runtime_error(why.toStdString()); }

void requireKeys(const QJsonObject& obj, const std::set<QString>& allowed, const QString& where) {
    for (auto it = obj.constBegin(); it != obj.constEnd(); ++it) {
        if (allowed.find(it.key()) == allowed.end()) refuse(where + " has unexpected field '" + it.key() + "'");
    }
}

int strictInt(const QJsonValue& v, const QString& what) {
    if (!v.isDouble()) refuse(what + " must be an integer");
    const double d = v.toDouble();
    if (!std::isfinite(d) || std::floor(d) != d || d < std::numeric_limits<int>::min() || d > std::numeric_limits<int>::max())
        refuse(what + " must be an integer");
    return static_cast<int>(d);
}

double strictDouble(const QJsonValue& v, const QString& what) {
    if (!v.isDouble()) refuse(what + " must be a finite number");
    const double d = v.toDouble();
    if (!std::isfinite(d)) refuse(what + " must be a finite number");
    return d;
}

QString strictString(const QJsonValue& v, const QString& what) {
    if (!v.isString()) refuse(what + " must be a string");
    return v.toString();
}

bool strictBool(const QJsonValue& v, const QString& what) {
    if (!v.isBool()) refuse(what + " must be a boolean");
    return v.toBool();
}

bool closeEnough(double a, double b, double tol) {
    if (a == b) return true;
    const double scale = std::max(std::abs(a), std::abs(b));
    return std::abs(a - b) <= tol * scale;
}

QString formatSweep(double v) { return QString::fromStdString(sim::si(v, 5)); }

void validateTrace(const FamilyTrace& t) {
    if (t.signal.trimmed().isEmpty()) refuse("a trace needs a non-empty signal name");
    if (t.x.size() != t.y.size())
        refuse(QString("trace '%1' has mismatched x (%2) and y (%3) lengths").arg(t.signal).arg(t.x.size()).arg(t.y.size()));
    if (!t.z.empty() && t.z.size() != t.x.size())
        refuse(QString("trace '%1' has mismatched z (%2) and x (%3) lengths").arg(t.signal).arg(t.z.size()).arg(t.x.size()));
    if (t.stripIndex < 0) refuse(QString("trace '%1' has a negative strip index (%2); strips start at 0").arg(t.signal).arg(t.stripIndex));
    if (t.sweepValue.has_value()) {
        if (t.sweepVar.trimmed().isEmpty())
            refuse(QString("trace '%1' sets a sweep value without a sweep variable name").arg(t.signal));
        if (!std::isfinite(*t.sweepValue))
            refuse(QString("trace '%1' has a non-finite sweep value for '%2'").arg(t.signal, t.sweepVar));
    }
    for (size_t i = 0; i < t.x.size(); ++i) {
        if (!std::isfinite(t.x[i]))
            refuse(QString("trace '%1' has a non-finite x coordinate at point %2").arg(t.signal).arg(i));
    }
}

void validateFilter(const FamilyFilter& f) {
    const bool any = f.signal.has_value() || f.corner.has_value() || f.sweepVar.has_value() || f.sweepValue.has_value() || f.run.has_value();
    if (!any) refuse("give at least one family criterion (signal, corner, sweepVar, or run)");
    if (f.sweepValue.has_value()) {
        if (!f.sweepVar.has_value() || f.sweepVar->trimmed().isEmpty())
            refuse("sweepValue requires a non-empty sweepVar name");
        if (!std::isfinite(*f.sweepValue)) refuse("sweepValue must be a finite number");
    }
    if (!std::isfinite(f.sweepTol) || f.sweepTol < 0.0) refuse("sweepTol must be a finite non-negative number");
}

bool matchesFilter(const FamilyTrace& t, const FamilyFilter& f) {
    if (f.signal.has_value() && t.signal != *f.signal) return false;
    if (f.corner.has_value() && t.corner != *f.corner) return false;
    if (f.run.has_value() && t.run != *f.run) return false;
    if (f.sweepVar.has_value() && t.sweepVar != *f.sweepVar) return false;
    if (f.sweepValue.has_value()) {
        if (!t.sweepValue.has_value()) return false;
        if (!closeEnough(*t.sweepValue, *f.sweepValue, f.sweepTol)) return false;
    }
    return true;
}

QString familyKey(const FamilyTrace& t, FamilyGroupBy by) {
    switch (by) {
        case FamilyGroupBy::Signal: return t.signal;
        case FamilyGroupBy::Corner: return t.corner.isEmpty() ? QString("(nominal)") : t.corner;
        case FamilyGroupBy::SweepVar: return t.sweepVar.isEmpty() ? QString("(unswept)") : t.sweepVar;
        case FamilyGroupBy::Run: return t.run.isEmpty() ? QString("(default)") : t.run;
    }
    refuse("unknown family grouping");
}

QString axisDisplay(YAxis assigned, YAxis resolved) {
    if (assigned == YAxis::Left) return "Left";
    if (assigned == YAxis::Right) return "Right";
    return resolved == YAxis::Right ? "Auto (Right)" : "Auto (Left)";
}

// Interpolates a trace at x0 along linear or log10(x). Fails closed on empty/non-monotonic/out-of-range/non-finite.
std::pair<double, std::optional<std::complex<double>>> sliceTrace(const FamilyTrace& t, double x0, bool logX) {
    const size_t n = t.x.size();
    if (n == 0) refuse(QString("trace '%1' has no data points to slice").arg(t.displayName()));
    if (!std::isfinite(x0)) refuse("x0 must be a finite number");
    if (logX && x0 <= 0.0) refuse(QString("x0 (%1) must be above 0 for log-X interpolation").arg(x0));
    auto mapX = [logX, &t](double x) -> double {
        if (logX && x <= 0.0) refuse(QString("trace '%1' has non-positive x (%2); cannot interpolate on a log X axis").arg(t.displayName()).arg(x));
        return logX ? std::log10(x) : x;
    };
    if (n == 1) {
        if (!closeEnough(t.x[0], x0, 1e-12))
            refuse(QString("x0 (%1) is outside trace '%2' (only point is %3)").arg(x0).arg(t.displayName()).arg(t.x[0]));
        if (!std::isfinite(t.y[0])) refuse(QString("trace '%1' has a non-finite y value at x0 = %2").arg(t.displayName()).arg(x0));
        std::optional<std::complex<double>> z;
        if (!t.z.empty()) {
            if (!std::isfinite(t.z[0].real()) || !std::isfinite(t.z[0].imag()))
                refuse(QString("trace '%1' has a non-finite complex value at x0 = %2").arg(t.displayName()).arg(x0));
            z = t.z[0];
        }
        return {t.y[0], z};
    }

    // Require strictly monotonic X so interpolation is unambiguous.
    int dir = 0;  // +1 ascending, -1 descending
    for (size_t i = 1; i < n; ++i) {
        if (t.x[i] == t.x[i - 1])
            refuse(QString("trace '%1' has duplicate x coordinate %2; x must be strictly monotonic to swap sweep axis").arg(t.displayName()).arg(t.x[i]));
        const int step = t.x[i] > t.x[i - 1] ? 1 : -1;
        if (dir == 0) dir = step;
        else if (dir != step)
            refuse(QString("trace '%1' has non-monotonic x coordinates; x must be strictly monotonic to swap sweep axis").arg(t.displayName()));
    }

    const double lo = dir > 0 ? t.x.front() : t.x.back();
    const double hi = dir > 0 ? t.x.back() : t.x.front();
    if (x0 < lo || x0 > hi)
        refuse(QString("x0 (%1) is outside trace '%2' range [%3, %4]").arg(x0).arg(t.displayName()).arg(lo).arg(hi));

    for (size_t i = 0; i < n; ++i) {
        if (t.x[i] == x0) {
            if (!std::isfinite(t.y[i])) refuse(QString("trace '%1' has a non-finite y value at x0 = %2").arg(t.displayName()).arg(x0));
            std::optional<std::complex<double>> z;
            if (!t.z.empty()) {
                if (!std::isfinite(t.z[i].real()) || !std::isfinite(t.z[i].imag()))
                    refuse(QString("trace '%1' has a non-finite complex value at x0 = %2").arg(t.displayName()).arg(x0));
                z = t.z[i];
            }
            return {t.y[i], z};
        }
        if (i > 0) {
            const bool inside = dir > 0 ? (t.x[i - 1] < x0 && x0 < t.x[i]) : (t.x[i - 1] > x0 && x0 > t.x[i]);
            if (!inside) continue;
            const double ua = mapX(t.x[i - 1]);
            const double ub = mapX(t.x[i]);
            const double ux = mapX(x0);
            const double f = (ux - ua) / (ub - ua);
            const double y0 = t.y[i - 1] + f * (t.y[i] - t.y[i - 1]);
            if (!std::isfinite(y0))
                refuse(QString("trace '%1' produced a non-finite value when interpolated at x0 = %2").arg(t.displayName()).arg(x0));
            std::optional<std::complex<double>> z0;
            if (!t.z.empty()) {
                const std::complex<double> z = t.z[i - 1] + f * (t.z[i] - t.z[i - 1]);
                if (!std::isfinite(z.real()) || !std::isfinite(z.imag()))
                    refuse(QString("trace '%1' produced a non-finite complex value when interpolated at x0 = %2").arg(t.displayName()).arg(x0));
                z0 = z;
            }
            return {y0, z0};
        }
    }
    refuse(QString("x0 (%1) could not be bracketed in trace '%2'").arg(x0).arg(t.displayName()));
}

QStringList sortedUnique(const std::set<QString>& s) {
    QStringList out;
    out.reserve(static_cast<int>(s.size()));
    for (const QString& item : s) out << item;
    return out;
}

}  // namespace

// ---- enum conversions

QString yAxisToString(YAxis axis) {
    switch (axis) {
        case YAxis::Auto: return "auto";
        case YAxis::Left: return "left";
        case YAxis::Right: return "right";
    }
    refuse("unknown Y axis mode");
}

YAxis yAxisFromString(const QString& text) {
    if (text == "auto") return YAxis::Auto;
    if (text == "left") return YAxis::Left;
    if (text == "right") return YAxis::Right;
    refuse("invalid Y axis '" + text + "'; expected 'auto', 'left', or 'right'");
}

QString groupByToString(FamilyGroupBy by) {
    switch (by) {
        case FamilyGroupBy::Signal: return "signal";
        case FamilyGroupBy::Corner: return "corner";
        case FamilyGroupBy::SweepVar: return "sweepVar";
        case FamilyGroupBy::Run: return "run";
    }
    refuse("unknown family grouping");
}

FamilyGroupBy groupByFromString(const QString& text) {
    if (text == "signal") return FamilyGroupBy::Signal;
    if (text == "corner") return FamilyGroupBy::Corner;
    if (text == "sweepVar") return FamilyGroupBy::SweepVar;
    if (text == "run") return FamilyGroupBy::Run;
    refuse("invalid groupBy '" + text + "'; expected 'signal', 'corner', 'sweepVar', or 'run'");
}

// ---- FamilyTrace

QString FamilyTrace::displayName() const {
    QStringList tags;
    if (!corner.isEmpty()) tags << corner;
    if (!sweepVar.isEmpty() && sweepValue.has_value()) tags << (sweepVar + "=" + formatSweep(*sweepValue));
    else if (!sweepVar.isEmpty()) tags << sweepVar;
    if (!run.isEmpty()) tags << run;
    return tags.isEmpty() ? signal : QString("%1 [%2]").arg(signal, tags.join(", "));
}

PlotTrace FamilyTrace::toPlotTrace() const {
    return PlotTrace{displayName(), color, x, y, z, stripIndex, unit, dashed};
}

QString FamilyTrace::inferUnit(const QString& signal) {
    const QString low = signal.trimmed().toLower();
    if (low.startsWith("v(") || low.startsWith("vt(") || low.startsWith("vf(") || low.startsWith("vdc(") ||
        low.startsWith("vop(") || low.startsWith("vpss(") || low.startsWith("vh(") || low.startsWith("vhb("))
        return "V";
    if (low.startsWith("i(") || low.startsWith("it(") || low.startsWith("if(") || low.startsWith("idc(") ||
        low.startsWith("iop(") || low.startsWith("ipss(") || low.startsWith("ih(") || low.startsWith("ihb("))
        return "A";
    return {};
}

QJsonObject FamilyTrace::toJson() const {
    validateTrace(*this);
    QJsonArray xArr, yArr;
    for (const double v : x) {
        if (!std::isfinite(v)) refuse(QString("trace '%1' contains a non-finite x value").arg(signal));
        xArr.append(v);
    }
    for (const double v : y) {
        if (!std::isfinite(v)) refuse(QString("trace '%1' contains a non-finite y value").arg(signal));
        yArr.append(v);
    }
    QJsonObject o{
        {"id", id},
        {"signal", signal},
        {"sweepVar", sweepVar},
        {"sweepValue", sweepValue.has_value() ? QJsonValue(*sweepValue) : QJsonValue(QJsonValue::Null)},
        {"corner", corner},
        {"run", run},
        {"xLabel", xLabel},
        {"unit", unit},
        {"logX", logX},
        {"yAxis", yAxisToString(yAxis)},
        {"stripIndex", stripIndex},
        {"visible", visible},
        {"selected", selected},
        {"color", color.isValid() ? QJsonValue(color.name(QColor::HexArgb)) : QJsonValue(QJsonValue::Null)},
        {"dashed", dashed},
        {"x", xArr},
        {"y", yArr},
    };
    if (!z.empty()) {
        QJsonArray zArr;
        for (const auto& c : z) {
            if (!std::isfinite(c.real()) || !std::isfinite(c.imag()))
                refuse(QString("trace '%1' contains a non-finite complex value").arg(signal));
            zArr.append(QJsonObject{{"re", c.real()}, {"im", c.imag()}});
        }
        o.insert("z", zArr);
    }
    return o;
}

FamilyTrace FamilyTrace::fromJson(const QJsonObject& obj) {
    static const std::set<QString> kAllowed{"id", "signal", "sweepVar", "sweepValue", "corner", "run", "xLabel", "unit",
                                            "logX", "yAxis", "stripIndex", "visible", "selected", "color", "dashed", "x", "y", "z"};
    requireKeys(obj, kAllowed, "trace");
    for (const char* key : {"id", "signal", "sweepVar", "sweepValue", "corner", "run", "xLabel", "unit",
                            "logX", "yAxis", "stripIndex", "visible", "selected", "color", "dashed", "x", "y"}) {
        if (!obj.contains(key)) refuse(QString("trace is missing required field '%1'").arg(key));
    }

    FamilyTrace t;
    t.id = strictInt(obj.value("id"), "trace.id");
    if (t.id < 0) refuse("trace.id must be 0 or greater");
    t.signal = strictString(obj.value("signal"), "trace.signal");
    t.sweepVar = strictString(obj.value("sweepVar"), "trace.sweepVar");
    const QJsonValue sv = obj.value("sweepValue");
    if (sv.isNull()) t.sweepValue.reset();
    else t.sweepValue = strictDouble(sv, "trace.sweepValue");
    t.corner = strictString(obj.value("corner"), "trace.corner");
    t.run = strictString(obj.value("run"), "trace.run");
    t.xLabel = strictString(obj.value("xLabel"), "trace.xLabel");
    t.unit = strictString(obj.value("unit"), "trace.unit");
    t.logX = strictBool(obj.value("logX"), "trace.logX");
    t.yAxis = yAxisFromString(strictString(obj.value("yAxis"), "trace.yAxis"));
    t.stripIndex = strictInt(obj.value("stripIndex"), "trace.stripIndex");
    t.visible = strictBool(obj.value("visible"), "trace.visible");
    t.selected = strictBool(obj.value("selected"), "trace.selected");
    const QJsonValue cv = obj.value("color");
    if (!cv.isNull()) {
        const QString cs = strictString(cv, "trace.color");
        const QColor parsed(cs);
        if (!parsed.isValid()) refuse("trace.color '" + cs + "' is not a valid color");
        t.color = parsed;
    }
    t.dashed = strictBool(obj.value("dashed"), "trace.dashed");

    const QJsonValue xv = obj.value("x");
    const QJsonValue yv = obj.value("y");
    if (!xv.isArray() || !yv.isArray()) refuse("trace.x and trace.y must be JSON arrays");
    const QJsonArray xArr = xv.toArray();
    const QJsonArray yArr = yv.toArray();
    t.x.reserve(static_cast<size_t>(xArr.size()));
    t.y.reserve(static_cast<size_t>(yArr.size()));
    for (int i = 0; i < xArr.size(); ++i) t.x.push_back(strictDouble(xArr.at(i), QString("trace.x[%1]").arg(i)));
    for (int i = 0; i < yArr.size(); ++i) t.y.push_back(strictDouble(yArr.at(i), QString("trace.y[%1]").arg(i)));

    if (obj.contains("z")) {
        const QJsonValue zv = obj.value("z");
        if (!zv.isArray()) refuse("trace.z must be a JSON array");
        const QJsonArray zArr = zv.toArray();
        t.z.reserve(static_cast<size_t>(zArr.size()));
        static const std::set<QString> kZKeys{"re", "im"};
        for (int i = 0; i < zArr.size(); ++i) {
            if (!zArr.at(i).isObject()) refuse(QString("trace.z[%1] must be an object with 're' and 'im'").arg(i));
            const QJsonObject zo = zArr.at(i).toObject();
            requireKeys(zo, kZKeys, QString("trace.z[%1]").arg(i));
            if (!zo.contains("re") || !zo.contains("im")) refuse(QString("trace.z[%1] must contain 're' and 'im'").arg(i));
            t.z.emplace_back(strictDouble(zo.value("re"), QString("trace.z[%1].re").arg(i)),
                             strictDouble(zo.value("im"), QString("trace.z[%1].im").arg(i)));
        }
    }

    validateTrace(t);
    return t;
}

// ---- FamilyIndex

int FamilyIndex::addTrace(FamilyTrace trace) {
    validateTrace(trace);
    if (trace.id < 0) refuse("trace id must be positive (or 0 to assign automatically)");
    if (trace.id == 0) {
        trace.id = nextId_++;
    } else {
        if (findById(trace.id) >= 0) refuse(QString("duplicate trace id %1").arg(trace.id));
        if (trace.id >= nextId_) nextId_ = trace.id + 1;
    }
    const int assigned = trace.id;
    traces_.push_back(std::move(trace));
    return assigned;
}

std::vector<int> FamilyIndex::addPlot(const sim::Plot& plot, const QString& corner, const QString& sweepVar,
                                      std::optional<double> sweepValue, const QString& run, const QString& unitOverride) {
    if (plot.vectors.size() < 2) refuse("plot needs at least a scale vector and one signal vector");
    if (plot.data.size() != plot.vectors.size())
        refuse(QString("plot has %1 vector names but %2 data columns").arg(plot.vectors.size()).arg(plot.data.size()));
    const size_t n = plot.data[0].size();
    for (size_t k = 1; k < plot.data.size(); ++k) {
        if (plot.data[k].size() != n)
            refuse(QString("plot vector '%1' has %2 points, expected %3 to match scale '%4'")
                       .arg(QString::fromStdString(plot.vectors[k]))
                       .arg(plot.data[k].size())
                       .arg(n)
                       .arg(QString::fromStdString(plot.vectors[0])));
    }

    const QString xLabel = QString::fromStdString(plot.vectors[0]);
    const bool logX = xLabel.compare("frequency", Qt::CaseInsensitive) == 0 ||
                      QString::fromStdString(plot.name).contains("AC Analysis", Qt::CaseInsensitive);
    std::vector<double> xs;
    xs.reserve(n);
    for (const auto& c : plot.data[0]) xs.push_back(c.real());

    std::vector<int> ids;
    ids.reserve(plot.vectors.size() - 1);
    for (size_t k = 1; k < plot.vectors.size(); ++k) {
        FamilyTrace t;
        t.signal = QString::fromStdString(plot.vectors[k]);
        t.corner = corner;
        t.sweepVar = sweepVar;
        t.sweepValue = sweepValue;
        t.run = run;
        t.xLabel = xLabel;
        t.unit = unitOverride.isEmpty() ? FamilyTrace::inferUnit(t.signal) : unitOverride;
        t.logX = logX;
        t.x = xs;
        t.y.reserve(n);
        bool hasImag = plot.complex;
        for (const auto& c : plot.data[k]) {
            if (c.imag() != 0.0) hasImag = true;
        }
        if (hasImag) t.z = plot.data[k];
        for (const auto& c : plot.data[k]) t.y.push_back(hasImag ? std::abs(c) : c.real());
        ids.push_back(addTrace(std::move(t)));
    }
    return ids;
}

void FamilyIndex::removeTrace(int index) {
    if (index < 0 || index >= size()) refuse(QString("trace index %1 is out of range (0 .. %2)").arg(index).arg(size() - 1));
    traces_.erase(traces_.begin() + index);
}

void FamilyIndex::clear() {
    traces_.clear();
    nextId_ = 1;
}

const FamilyTrace& FamilyIndex::traceAt(int index) const {
    if (index < 0 || index >= size()) refuse(QString("trace index %1 is out of range (0 .. %2)").arg(index).arg(size() - 1));
    return traces_[static_cast<size_t>(index)];
}

FamilyTrace& FamilyIndex::mutableTraceAt(int index) {
    if (index < 0 || index >= size()) refuse(QString("trace index %1 is out of range (0 .. %2)").arg(index).arg(size() - 1));
    return traces_[static_cast<size_t>(index)];
}

int FamilyIndex::findById(int id) const {
    for (int i = 0; i < size(); ++i) {
        if (traces_[static_cast<size_t>(i)].id == id) return i;
    }
    return -1;
}

QStringList FamilyIndex::distinctSignals() const {
    std::set<QString> s;
    for (const auto& t : traces_) s.insert(t.signal);
    return sortedUnique(s);
}

QStringList FamilyIndex::distinctCorners() const {
    std::set<QString> s;
    for (const auto& t : traces_) {
        if (!t.corner.isEmpty()) s.insert(t.corner);
    }
    return sortedUnique(s);
}

QStringList FamilyIndex::distinctSweepVars() const {
    std::set<QString> s;
    for (const auto& t : traces_) {
        if (!t.sweepVar.isEmpty()) s.insert(t.sweepVar);
    }
    return sortedUnique(s);
}

QStringList FamilyIndex::distinctRuns() const {
    std::set<QString> s;
    for (const auto& t : traces_) {
        if (!t.run.isEmpty()) s.insert(t.run);
    }
    return sortedUnique(s);
}

std::vector<int> FamilyIndex::matching(const FamilyFilter& filter) const {
    validateFilter(filter);
    std::vector<int> out;
    for (int i = 0; i < size(); ++i) {
        if (matchesFilter(traces_[static_cast<size_t>(i)], filter)) out.push_back(i);
    }
    return out;
}

std::map<QString, std::vector<int>> FamilyIndex::groupBy(FamilyGroupBy by) const {
    std::map<QString, std::vector<int>> groups;
    for (int i = 0; i < size(); ++i) {
        groups[familyKey(traces_[static_cast<size_t>(i)], by)].push_back(i);
    }
    return groups;
}

int FamilyIndex::selectFamily(const FamilyFilter& filter, bool selected, bool exclusive) {
    const std::vector<int> hits = matching(filter);
    if (exclusive) {
        for (auto& t : traces_) t.selected = false;
    }
    for (const int idx : hits) traces_[static_cast<size_t>(idx)].selected = selected;
    return static_cast<int>(hits.size());
}

void FamilyIndex::setTraceSelected(int index, bool selected) {
    mutableTraceAt(index).selected = selected;
}

void FamilyIndex::clearSelection() {
    for (auto& t : traces_) t.selected = false;
}

std::vector<int> FamilyIndex::selectedIndices() const {
    std::vector<int> out;
    for (int i = 0; i < size(); ++i) {
        if (traces_[static_cast<size_t>(i)].selected) out.push_back(i);
    }
    return out;
}

void FamilyIndex::setTraceVisible(int index, bool visible) {
    mutableTraceAt(index).visible = visible;
}

std::vector<FamilyTrace> FamilyIndex::swapSweepAxis(const SweepSliceOptions& opts) const {
    const QString param = opts.sweepVar.trimmed();
    if (param.isEmpty()) refuse("swapSweepAxis requires a non-empty sweep variable name");
    if (!std::isfinite(opts.x0)) refuse("swapSweepAxis requires a finite x0 value");
    if (opts.filterActive) validateFilter(opts.filter);

    using GroupKey = std::tuple<QString, QString, QString>;  // (signal, corner, run)
    std::map<GroupKey, std::vector<int>> groups;
    for (int i = 0; i < size(); ++i) {
        const FamilyTrace& t = traces_[static_cast<size_t>(i)];
        if (opts.selectedOnly && !t.selected) continue;
        if (opts.filterActive && !matchesFilter(t, opts.filter)) continue;
        if (t.sweepVar != param) continue;
        if (!t.sweepValue.has_value())
            refuse(QString("trace '%1' uses sweep parameter '%2' but has no sweep value").arg(t.signal, param));
        groups[{t.signal, t.corner, t.run}].push_back(i);
    }

    if (groups.empty()) {
        const QStringList avail = distinctSweepVars();
        refuse(avail.isEmpty()
                   ? QString("no traces carry sweep parameter '%1'").arg(param)
                   : QString("no matching traces carry sweep parameter '%1' (available: %2)").arg(param, avail.join(", ")));
    }

    struct SlicedGroup {
        GroupKey key;
        std::vector<double> params;
        std::vector<double> values;
        std::vector<std::complex<double>> zValues;
        bool hasZ = false;
        const FamilyTrace* anchor = nullptr;
    };

    std::vector<SlicedGroup> sliced;
    sliced.reserve(groups.size());

    for (const auto& kv : groups) {
        std::vector<int> idxs = kv.second;
        std::sort(idxs.begin(), idxs.end(), [this](int a, int b) {
            return *traces_[static_cast<size_t>(a)].sweepValue < *traces_[static_cast<size_t>(b)].sweepValue;
        });

        const FamilyTrace& first = traces_[static_cast<size_t>(idxs[0])];
        bool anyZ = !first.z.empty();
        bool allZ = !first.z.empty();
        for (size_t k = 1; k < idxs.size(); ++k) {
            const FamilyTrace& cur = traces_[static_cast<size_t>(idxs[k])];
            const FamilyTrace& prev = traces_[static_cast<size_t>(idxs[k - 1])];
            if (closeEnough(*cur.sweepValue, *prev.sweepValue, 1e-12))
                refuse(QString("duplicate %1=%2 in family '%3'").arg(param).arg(*cur.sweepValue).arg(first.signal));
            if (cur.unit != first.unit)
                refuse(QString("family '%1' mixes units '%2' and '%3' across sweep '%4'").arg(first.signal, first.unit, cur.unit, param));
            anyZ = anyZ || !cur.z.empty();
            allZ = allZ && !cur.z.empty();
        }
        if (anyZ && !allZ) refuse(QString("family '%1' mixes real-only and complex curves across sweep '%2'").arg(first.signal, param));
        if (idxs.size() < 2)
            refuse(QString("family '%1' needs at least 2 points of '%2' to swap onto the X axis (found %3)")
                       .arg(first.displayName(), param)
                       .arg(idxs.size()));

        SlicedGroup g;
        g.key = kv.first;
        g.anchor = &first;
        g.hasZ = allZ;
        g.params.reserve(idxs.size());
        g.values.reserve(idxs.size());
        if (allZ) g.zValues.reserve(idxs.size());

        for (const int idx : idxs) {
            const FamilyTrace& t = traces_[static_cast<size_t>(idx)];
            const auto pt = sliceTrace(t, opts.x0, opts.logX);
            g.params.push_back(*t.sweepValue);
            g.values.push_back(pt.first);
            if (allZ) g.zValues.push_back(*pt.second);
        }
        sliced.push_back(std::move(g));
    }

    // Verify all families share the same sweep length and parameter coordinates.
    const SlicedGroup& ref = sliced[0];
    for (size_t i = 1; i < sliced.size(); ++i) {
        const SlicedGroup& cur = sliced[i];
        if (cur.params.size() != ref.params.size())
            refuse(QString("mismatched sweep lengths for '%1': '%2' has %3 points, '%4' has %5 points")
                       .arg(param, ref.anchor->signal)
                       .arg(ref.params.size())
                       .arg(cur.anchor->signal)
                       .arg(cur.params.size()));
        for (size_t k = 0; k < ref.params.size(); ++k) {
            if (!closeEnough(cur.params[k], ref.params[k], 1e-12))
                refuse(QString("mismatched sweep values for '%1' at index %2: '%3' has %4, '%5' has %6")
                           .arg(param)
                           .arg(k)
                           .arg(ref.anchor->signal)
                           .arg(ref.params[k])
                           .arg(cur.anchor->signal)
                           .arg(cur.params[k]));
        }
    }

    std::vector<FamilyTrace> out;
    out.reserve(sliced.size());
    std::set<int> usedStrips;
    for (const auto& g : sliced) usedStrips.insert(g.anchor->stripIndex);

    for (size_t i = 0; i < sliced.size(); ++i) {
        const SlicedGroup& g = sliced[i];
        FamilyTrace t;
        t.id = static_cast<int>(i) + 1;
        t.signal = std::get<0>(g.key);
        t.corner = std::get<1>(g.key);
        t.run = std::get<2>(g.key);
        t.sweepVar = g.anchor->xLabel.isEmpty() ? QString("x") : g.anchor->xLabel;
        t.sweepValue = opts.x0;
        t.xLabel = param;
        t.unit = g.anchor->unit;
        t.logX = false;
        t.yAxis = g.anchor->yAxis;
        t.stripIndex = static_cast<int>(std::distance(usedStrips.begin(), usedStrips.find(g.anchor->stripIndex)));
        t.visible = true;
        t.selected = false;
        t.color = g.anchor->color;
        t.dashed = g.anchor->dashed;
        t.x = g.params;
        t.y = g.values;
        if (g.hasZ) t.z = g.zValues;
        out.push_back(std::move(t));
    }
    return out;
}

QJsonObject FamilyIndex::toJson() const {
    QJsonArray arr;
    for (const auto& t : traces_) arr.append(t.toJson());
    return QJsonObject{{"version", 1}, {"nextId", nextId_}, {"traces", arr}};
}

FamilyIndex FamilyIndex::fromJson(const QJsonObject& obj) {
    static const std::set<QString> kAllowed{"version", "nextId", "traces"};
    requireKeys(obj, kAllowed, "familyIndex");
    if (!obj.contains("version") || strictInt(obj.value("version"), "familyIndex.version") != 1)
        refuse("familyIndex.version must be 1");
    if (!obj.contains("nextId")) refuse("familyIndex is missing required field 'nextId'");
    const int savedNextId = strictInt(obj.value("nextId"), "familyIndex.nextId");
    if (savedNextId < 1) refuse("familyIndex.nextId must be 1 or greater");
    if (!obj.contains("traces") || !obj.value("traces").isArray()) refuse("familyIndex.traces must be a JSON array");

    FamilyIndex idx;
    const QJsonArray arr = obj.value("traces").toArray();
    for (int i = 0; i < arr.size(); ++i) {
        if (!arr.at(i).isObject()) refuse(QString("familyIndex.traces[%1] must be an object").arg(i));
        FamilyTrace t = FamilyTrace::fromJson(arr.at(i).toObject());
        if (t.id <= 0) refuse(QString("familyIndex.traces[%1].id must be positive").arg(i));
        idx.addTrace(std::move(t));
    }
    if (savedNextId < idx.nextId_)
        refuse(QString("familyIndex.nextId (%1) is smaller than the largest trace id + 1 (%2)").arg(savedNextId).arg(idx.nextId_));
    idx.nextId_ = savedNextId;
    return idx;
}

// ---- StripLayout

void StripLayout::capture(const FamilyIndex& index) {
    entries_.clear();
    entries_.reserve(index.traces().size());
    for (const auto& t : index.traces()) {
        entries_.push_back(Entry{t.id, t.stripIndex, t.yAxis, t.visible, t.selected});
    }
}

void StripLayout::applyTo(FamilyIndex& index) const {
    std::set<int> seen;
    for (const auto& e : entries_) {
        if (e.id <= 0) refuse("layout entry id must be positive");
        if (!seen.insert(e.id).second) refuse(QString("layout contains duplicate entry for trace id %1").arg(e.id));
        if (e.stripIndex < 0) refuse(QString("layout entry for trace id %1 has negative strip index %2").arg(e.id).arg(e.stripIndex));
        if (index.findById(e.id) < 0) refuse(QString("layout references unknown trace id %1").arg(e.id));
    }
    for (const auto& e : entries_) {
        FamilyTrace& t = index.mutableTraceAt(index.findById(e.id));
        t.stripIndex = e.stripIndex;
        t.yAxis = e.yAxis;
        t.visible = e.visible;
        t.selected = e.selected;
    }
}

int StripLayout::stripByFamily(FamilyIndex& index, FamilyGroupBy by) {
    groupBy_ = by;
    const auto groups = index.groupBy(by);
    int strip = 0;
    for (const auto& kv : groups) {
        for (const int idx : kv.second) index.mutableTraceAt(idx).stripIndex = strip;
        ++strip;
    }
    capture(index);
    return strip;
}

int StripLayout::splitAll(FamilyIndex& index) {
    for (int i = 0; i < index.size(); ++i) index.mutableTraceAt(i).stripIndex = i;
    capture(index);
    return index.size();
}

int StripLayout::combineSelectedStrips(FamilyIndex& index, int targetStrip) {
    const std::vector<int> sel = index.selectedIndices();
    if (sel.empty()) refuse("select at least one trace before combining strips");
    if (targetStrip == -1 && sel.size() < 2) refuse("select at least two traces to combine, or specify a target strip");
    const int nStrips = stripCount(index);
    if (targetStrip < -1 || targetStrip > nStrips)
        refuse(QString("target strip %1 is out of range (0 .. %2, or %3 for a new strip)").arg(targetStrip).arg(std::max(0, nStrips - 1)).arg(nStrips));

    int dst = targetStrip;
    if (dst == -1) {
        dst = index.traceAt(sel[0]).stripIndex;
        for (const int idx : sel) dst = std::min(dst, index.traceAt(idx).stripIndex);
    }
    for (const int idx : sel) index.mutableTraceAt(idx).stripIndex = dst;
    return compactStrips(index);
}

int StripLayout::compactStrips(FamilyIndex& index) {
    std::set<int> used;
    for (const auto& t : index.traces()) used.insert(t.stripIndex);
    for (int i = 0; i < index.size(); ++i) {
        FamilyTrace& t = index.mutableTraceAt(i);
        t.stripIndex = static_cast<int>(std::distance(used.begin(), used.find(t.stripIndex)));
    }
    capture(index);
    return static_cast<int>(used.size());
}

std::vector<StripLayout::AxisWarning> StripLayout::setTraceYAxis(FamilyIndex& index, int traceIndex, YAxis axis) {
    FamilyTrace& t = index.mutableTraceAt(traceIndex);
    t.yAxis = axis;
    const int strip = t.stripIndex;
    capture(index);
    return validateStripUnits(index, strip);
}

std::vector<StripLayout::AxisWarning> StripLayout::setSelectedYAxis(FamilyIndex& index, YAxis axis) {
    const std::vector<int> sel = index.selectedIndices();
    if (sel.empty()) refuse("select at least one trace before assigning a Y axis");
    for (const int idx : sel) index.mutableTraceAt(idx).yAxis = axis;
    capture(index);
    return validateUnits(index);
}

int StripLayout::stripCount(const FamilyIndex& index) {
    if (index.empty()) return 0;
    int maxStrip = 0;
    for (const auto& t : index.traces()) maxStrip = std::max(maxStrip, t.stripIndex);
    return maxStrip + 1;
}

std::vector<int> StripLayout::tracesInStrip(const FamilyIndex& index, int strip) {
    std::vector<int> out;
    for (int i = 0; i < index.size(); ++i) {
        if (index.traceAt(i).stripIndex == strip) out.push_back(i);
    }
    return out;
}

YAxis StripLayout::resolveAxis(const FamilyIndex& index, int traceIndex) {
    const FamilyTrace& target = index.traceAt(traceIndex);
    if (target.yAxis == YAxis::Left) return YAxis::Left;
    if (target.yAxis == YAxis::Right) return YAxis::Right;

    const int strip = target.stripIndex;
    std::optional<QString> leftAnchor;
    for (const auto& t : index.traces()) {
        if (t.stripIndex == strip && t.yAxis == YAxis::Left && !t.unit.isEmpty()) {
            leftAnchor = t.unit;
            break;
        }
    }
    if (!leftAnchor.has_value()) {
        for (const auto& t : index.traces()) {
            if (t.stripIndex == strip && t.yAxis == YAxis::Auto) {
                leftAnchor = t.unit;
                break;
            }
        }
    }
    if (!leftAnchor.has_value() || target.unit == *leftAnchor) return YAxis::Left;
    return YAxis::Right;
}

std::vector<StripLayout::AxisWarning> StripLayout::validateStripUnits(const FamilyIndex& index, int strip) {
    std::set<QString> leftUnits, rightUnits;
    for (int i = 0; i < index.size(); ++i) {
        const FamilyTrace& t = index.traceAt(i);
        if (t.stripIndex != strip || t.unit.isEmpty()) continue;
        if (resolveAxis(index, i) == YAxis::Right) rightUnits.insert(t.unit);
        else leftUnits.insert(t.unit);
    }
    std::vector<AxisWarning> out;
    if (leftUnits.size() > 1) {
        const QStringList units = sortedUnique(leftUnits);
        out.push_back(AxisWarning{strip, YAxis::Left, units,
                                  QString("Strip %1 left Y axis mixes incompatible units: %2").arg(strip + 1).arg(units.join(", "))});
    }
    if (rightUnits.size() > 1) {
        const QStringList units = sortedUnique(rightUnits);
        out.push_back(AxisWarning{strip, YAxis::Right, units,
                                  QString("Strip %1 right Y axis mixes incompatible units: %2").arg(strip + 1).arg(units.join(", "))});
    }
    return out;
}

std::vector<StripLayout::AxisWarning> StripLayout::validateUnits(const FamilyIndex& index) {
    std::set<int> strips;
    for (const auto& t : index.traces()) strips.insert(t.stripIndex);
    std::vector<AxisWarning> out;
    for (const int s : strips) {
        std::vector<AxisWarning> w = validateStripUnits(index, s);
        out.insert(out.end(), w.begin(), w.end());
    }
    return out;
}

QJsonObject StripLayout::toJson() const {
    QJsonArray arr;
    for (const auto& e : entries_) {
        arr.append(QJsonObject{
            {"id", e.id},
            {"stripIndex", e.stripIndex},
            {"yAxis", yAxisToString(e.yAxis)},
            {"visible", e.visible},
            {"selected", e.selected},
        });
    }
    return QJsonObject{{"version", 1}, {"groupBy", groupByToString(groupBy_)}, {"entries", arr}};
}

StripLayout StripLayout::fromJson(const QJsonObject& obj) {
    static const std::set<QString> kAllowed{"version", "groupBy", "entries"};
    static const std::set<QString> kEntryAllowed{"id", "stripIndex", "yAxis", "visible", "selected"};
    requireKeys(obj, kAllowed, "stripLayout");
    if (!obj.contains("version") || strictInt(obj.value("version"), "stripLayout.version") != 1)
        refuse("stripLayout.version must be 1");
    if (!obj.contains("groupBy")) refuse("stripLayout is missing required field 'groupBy'");
    if (!obj.contains("entries") || !obj.value("entries").isArray()) refuse("stripLayout.entries must be a JSON array");

    StripLayout layout;
    layout.groupBy_ = groupByFromString(strictString(obj.value("groupBy"), "stripLayout.groupBy"));
    const QJsonArray arr = obj.value("entries").toArray();
    std::set<int> seen;
    for (int i = 0; i < arr.size(); ++i) {
        if (!arr.at(i).isObject()) refuse(QString("stripLayout.entries[%1] must be an object").arg(i));
        const QJsonObject eo = arr.at(i).toObject();
        requireKeys(eo, kEntryAllowed, QString("stripLayout.entries[%1]").arg(i));
        for (const char* key : {"id", "stripIndex", "yAxis", "visible", "selected"}) {
            if (!eo.contains(key)) refuse(QString("stripLayout.entries[%1] is missing required field '%2'").arg(i).arg(key));
        }
        Entry e;
        e.id = strictInt(eo.value("id"), QString("stripLayout.entries[%1].id").arg(i));
        if (e.id <= 0) refuse(QString("stripLayout.entries[%1].id must be positive").arg(i));
        if (!seen.insert(e.id).second) refuse(QString("stripLayout contains duplicate entry for trace id %1").arg(e.id));
        e.stripIndex = strictInt(eo.value("stripIndex"), QString("stripLayout.entries[%1].stripIndex").arg(i));
        if (e.stripIndex < 0) refuse(QString("stripLayout.entries[%1].stripIndex must be 0 or greater").arg(i));
        e.yAxis = yAxisFromString(strictString(eo.value("yAxis"), QString("stripLayout.entries[%1].yAxis").arg(i)));
        e.visible = strictBool(eo.value("visible"), QString("stripLayout.entries[%1].visible").arg(i));
        e.selected = strictBool(eo.value("selected"), QString("stripLayout.entries[%1].selected").arg(i));
        layout.entries_.push_back(e);
    }
    return layout;
}

// ---- FamilyPanel

FamilyPanel::FamilyPanel(QWidget* parent) : QWidget(parent) {
    setAccessibleName("Waveform families");
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(6, 6, 6, 6);

    auto* top = new QHBoxLayout();
    top->addWidget(new QLabel("Group by", this));
    groupByCombo_ = new QComboBox(this);
    groupByCombo_->setAccessibleName("Group families by");
    groupByCombo_->addItem("Signal", static_cast<int>(FamilyGroupBy::Signal));
    groupByCombo_->addItem("Corner", static_cast<int>(FamilyGroupBy::Corner));
    groupByCombo_->addItem("Sweep", static_cast<int>(FamilyGroupBy::SweepVar));
    groupByCombo_->addItem("Run", static_cast<int>(FamilyGroupBy::Run));
    groupByCombo_->setProperty("api", "waveform_strip_by_family");
    top->addWidget(groupByCombo_, 1);
    root->addLayout(top);

    tree_ = new QTreeWidget(this);
    tree_->setAccessibleName("Trace families");
    tree_->setHeaderLabels({"Trace", "Strip", "Y Axis", "Unit", "Corner", "Sweep", "Run"});
    tree_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    tree_->setUniformRowHeights(true);
    tree_->header()->setStretchLastSection(true);
    tree_->setProperty("api", "waveform_select_family");
    root->addWidget(tree_, 1);

    auto* row1 = new QHBoxLayout();
    stripByFamilyBtn_ = new QPushButton("Strip by Family", this);
    stripByFamilyBtn_->setProperty("api", "waveform_strip_by_family");
    combineSelectedBtn_ = new QPushButton("Combine Selected", this);
    combineSelectedBtn_->setProperty("api", "waveform_combine_strips");
    swapXAxisBtn_ = new QPushButton("Swap X Axis…", this);
    swapXAxisBtn_->setProperty("api", "waveform_swap_sweep_axis");
    row1->addWidget(stripByFamilyBtn_);
    row1->addWidget(combineSelectedBtn_);
    row1->addWidget(swapXAxisBtn_);
    root->addLayout(row1);

    auto* row2 = new QHBoxLayout();
    assignLeftBtn_ = new QPushButton("Assign Left Y", this);
    assignLeftBtn_->setProperty("api", "waveform_assign_y_axis");
    assignRightBtn_ = new QPushButton("Assign Right Y", this);
    assignRightBtn_->setProperty("api", "waveform_assign_y_axis");
    row2->addWidget(assignLeftBtn_);
    row2->addWidget(assignRightBtn_);
    root->addLayout(row2);

    warning_ = new QLabel(this);
    warning_->setAccessibleName("Unit warnings");
    warning_->setWordWrap(true);
    warning_->hide();
    root->addWidget(warning_);

    status_ = new QLabel(this);
    status_->setAccessibleName("Family panel status");
    status_->setWordWrap(true);
    root->addWidget(status_);

    connect(groupByCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int idx) {
        if (refreshing_ || idx < 0) return;
        groupBy_ = static_cast<FamilyGroupBy>(groupByCombo_->itemData(idx).toInt());
        refresh();
    });
    connect(tree_, &QTreeWidget::itemSelectionChanged, this, [this] {
        if (refreshing_) return;
        syncSelectionFromTree();
    });
    connect(tree_, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* item, int col) {
        if (refreshing_ || col != 0 || !item || !item->parent()) return;
        const int idx = item->data(0, Qt::UserRole).toInt();
        if (idx < 0 || idx >= index_.size()) return;
        index_.setTraceVisible(idx, item->checkState(0) == Qt::Checked);
        layout_.capture(index_);
        emit layoutChanged();
    });
    connect(tree_, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* item) {
        if (!item || item->parent()) return;
        refreshing_ = true;
        tree_->clearSelection();
        for (int i = 0; i < item->childCount(); ++i) item->child(i)->setSelected(true);
        refreshing_ = false;
        syncSelectionFromTree();
    });

    connect(stripByFamilyBtn_, &QPushButton::clicked, this, [this] {
        runAction([this] { stripByFamily(groupBy_); });
    });
    connect(combineSelectedBtn_, &QPushButton::clicked, this, [this] {
        runAction([this] { combineSelected(-1); });
    });
    connect(swapXAxisBtn_, &QPushButton::clicked, this, [this] { openSwapDialog(); });
    connect(assignLeftBtn_, &QPushButton::clicked, this, [this] {
        runAction([this] { assignSelectedYAxis(YAxis::Left); });
    });
    connect(assignRightBtn_, &QPushButton::clicked, this, [this] {
        runAction([this] { assignSelectedYAxis(YAxis::Right); });
    });
}

void FamilyPanel::setIndex(FamilyIndex index) {
    index_ = std::move(index);
    layout_.capture(index_);
    lastSwapped_.clear();
    refresh();
    emit layoutChanged();
}

void FamilyPanel::setGroupBy(FamilyGroupBy by) {
    groupBy_ = by;
    refreshing_ = true;
    const int idx = groupByCombo_->findData(static_cast<int>(by));
    if (idx >= 0) groupByCombo_->setCurrentIndex(idx);
    refreshing_ = false;
    refresh();
}

std::vector<int> FamilyPanel::selectedTraceIndices() const { return index_.selectedIndices(); }

void FamilyPanel::refresh() {
    refreshing_ = true;
    tree_->clear();
    const auto groups = index_.groupBy(groupBy_);
    for (const auto& kv : groups) {
        auto* parent = new QTreeWidgetItem(tree_, {QString("%1 (%2)").arg(kv.first).arg(kv.second.size())});
        parent->setFlags(parent->flags() | Qt::ItemIsSelectable | Qt::ItemIsEnabled);
        for (const int idx : kv.second) {
            const FamilyTrace& t = index_.traceAt(idx);
            const YAxis resolved = StripLayout::resolveAxis(index_, idx);
            const QString sweepText = !t.sweepVar.isEmpty() && t.sweepValue.has_value()
                                          ? (t.sweepVar + "=" + formatSweep(*t.sweepValue))
                                          : t.sweepVar;
            auto* child = new QTreeWidgetItem(parent, {t.displayName(),
                                                       QString::number(t.stripIndex + 1),
                                                       axisDisplay(t.yAxis, resolved),
                                                       t.unit,
                                                       t.corner,
                                                       sweepText,
                                                       t.run});
            child->setData(0, Qt::UserRole, idx);
            child->setFlags(child->flags() | Qt::ItemIsUserCheckable | Qt::ItemIsSelectable | Qt::ItemIsEnabled);
            child->setCheckState(0, t.visible ? Qt::Checked : Qt::Unchecked);
            if (t.selected) child->setSelected(true);
        }
        parent->setExpanded(true);
    }
    refreshing_ = false;
    updateWarnings();
}

int FamilyPanel::stripByFamily(FamilyGroupBy by) {
    groupBy_ = by;
    const int n = layout_.stripByFamily(index_, by);
    refreshing_ = true;
    const int comboIdx = groupByCombo_->findData(static_cast<int>(by));
    if (comboIdx >= 0) groupByCombo_->setCurrentIndex(comboIdx);
    refreshing_ = false;
    refresh();
    status_->setText(QString("Split into %1 strip(s) by %2").arg(n).arg(groupByToString(by)));
    emit layoutChanged();
    return n;
}

int FamilyPanel::combineSelected(int targetStrip) {
    const int n = layout_.combineSelectedStrips(index_, targetStrip);
    refresh();
    status_->setText(QString("Combined selected traces; %1 strip(s) remain").arg(n));
    emit layoutChanged();
    return n;
}

std::vector<FamilyTrace> FamilyPanel::swapSweepAxis(const SweepSliceOptions& opts) {
    lastSwapped_ = index_.swapSweepAxis(opts);
    status_->setText(QString("Swapped X axis to %1 at %2 (%3 trace(s))")
                         .arg(opts.sweepVar, formatSweep(opts.x0))
                         .arg(lastSwapped_.size()));
    emit sweepAxisSwapped(lastSwapped_);
    return lastSwapped_;
}

std::vector<StripLayout::AxisWarning> FamilyPanel::assignSelectedYAxis(YAxis axis) {
    const auto warns = layout_.setSelectedYAxis(index_, axis);
    refresh();
    status_->setText(QString("Assigned selected trace(s) to %1 Y axis").arg(yAxisToString(axis)));
    emit layoutChanged();
    return warns;
}

void FamilyPanel::syncSelectionFromTree() {
    std::set<int> chosen;
    for (QTreeWidgetItem* item : tree_->selectedItems()) {
        if (item->parent()) {
            chosen.insert(item->data(0, Qt::UserRole).toInt());
        } else {
            for (int i = 0; i < item->childCount(); ++i) chosen.insert(item->child(i)->data(0, Qt::UserRole).toInt());
        }
    }
    index_.clearSelection();
    for (const int idx : chosen) {
        if (idx >= 0 && idx < index_.size()) index_.setTraceSelected(idx, true);
    }
    layout_.capture(index_);
    emit selectionChanged();
}

void FamilyPanel::openSwapDialog() {
    const QStringList params = index_.distinctSweepVars();
    if (params.isEmpty()) {
        status_->setText("✗ No sweep variable is available to swap onto the X axis");
        return;
    }
    QDialog dialog(this);
    dialog.setWindowTitle("Swap X Axis");
    auto* form = new QFormLayout(&dialog);
    auto* paramCombo = new QComboBox(&dialog);
    paramCombo->addItems(params);
    auto* xEdit = new QLineEdit(&dialog);
    xEdit->setPlaceholderText("e.g. 1.0 or 10n");
    auto* logCheck = new QCheckBox("Log X interpolation", &dialog);
    form->addRow("Sweep variable", paramCombo);
    form->addRow("Slice at X =", xEdit);
    form->addRow(QString(), logCheck);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    form->addRow(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted) return;
    runAction([&] {
        SweepSliceOptions opts;
        opts.sweepVar = paramCombo->currentText();
        opts.x0 = sim::siNumber(xEdit->text().trimmed().toStdString());
        opts.logX = logCheck->isChecked();
        swapSweepAxis(opts);
    });
}

void FamilyPanel::updateWarnings() {
    const auto warns = StripLayout::validateUnits(index_);
    if (warns.empty()) {
        warning_->clear();
        warning_->hide();
    } else {
        QStringList lines;
        for (const auto& w : warns) lines << w.message;
        warning_->setText("Warning: " + lines.join("; "));
        warning_->show();
    }
    emit warningsChanged(warns);
}

void FamilyPanel::runAction(const std::function<void()>& fn) {
    try {
        fn();
    } catch (const std::exception& e) {
        status_->setText("✗ " + QString::fromUtf8(e.what()));
    }
}

}  // namespace app
