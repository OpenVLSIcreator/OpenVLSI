#include "app/constraint_forms.h"

#include "app/action_echo.h"

#include <QBrush>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFont>
#include <QFontMetricsF>
#include <QFormLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSet>
#include <QStackedWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <limits>

namespace app {

namespace {

void setErr(QString* error, const QString& msg) {
    if (error) *error = msg;
}

bool isFiniteDouble(double v) { return std::isfinite(v); }

bool isCleanName(const QString& s) {
    return !s.trimmed().isEmpty() && !s.contains(QChar('\0'));
}

bool validateNameList(const QStringList& items, const QString& what, bool required, QString* error) {
    if (items.isEmpty()) {
        if (required) {
            setErr(error, QString("%1 must contain at least one name.").arg(what));
            return false;
        }
        return true;
    }
    for (int i = 0; i < items.size(); ++i) {
        if (!isCleanName(items[i])) {
            setErr(error, QString("%1 entry %2 is blank or contains a null character.").arg(what).arg(i + 1));
            return false;
        }
    }
    return true;
}

bool isSimpleSdcWord(const QString& text) {
    if (text.isEmpty() || text[0] == '-' || text.contains("::")) return false;
    for (const QChar ch : text) {
        const ushort u = ch.unicode();
        const bool alpha = (u >= 'a' && u <= 'z') || (u >= 'A' && u <= 'Z');
        const bool digit = (u >= '0' && u <= '9');
        if (alpha || digit || ch == '_' || ch == '.' || ch == '/' || ch == ':') continue;
        return false;
    }
    return true;
}

bool isBraceSafeSdcItem(const QString& text) {
    if (text.isEmpty() || text[0] == '-') return false;
    int depth = 0;
    for (const QChar ch : text) {
        const ushort u = ch.unicode();
        if (u <= 0x20 || u == 0x7f || ch == '\\' || ch == '$' || ch == '"' || ch == ';') return false;
        if (ch == '{') {
            ++depth;
        } else if (ch == '}') {
            --depth;
            if (depth < 0) return false;
        }
    }
    return depth == 0;
}

QString quoteSdcWord(const QString& text) {
    return isSimpleSdcWord(text) ? text : ActionEcho::formatTclString(text);
}

QString formatSdcList(const QStringList& items) {
    bool allBraceSafe = !items.isEmpty();
    for (const QString& item : items) {
        if (!isBraceSafeSdcItem(item)) {
            allBraceSafe = false;
            break;
        }
    }
    if (allBraceSafe) return "{" + items.join(' ') + "}";
    QStringList quoted;
    quoted.reserve(items.size());
    for (const QString& item : items) quoted << ActionEcho::formatTclString(item);
    return "[list " + quoted.join(' ') + "]";
}

QString formatSdcNumber(double v) {
    const double clean = (v == 0.0) ? 0.0 : v;
    return QString::number(clean, 'g', 12);
}

QString formatGetter(PathObjectKind kind, const QStringList& items) {
    return "[" + pathObjectGetter(kind) + " " + formatSdcList(items) + "]";
}

void appendPathFilters(const TimingConstraint& c, QStringList* parts) {
    if (!c.from.isEmpty()) *parts << "-from" << formatGetter(c.fromKind, c.from);
    if (!c.through.isEmpty()) *parts << "-through" << formatGetter(c.throughKind, c.through);
    if (!c.to.isEmpty()) *parts << "-to" << formatGetter(c.toKind, c.to);
}

QJsonArray toJsonArray(const QStringList& list) {
    QJsonArray arr;
    for (const QString& s : list) arr.append(s);
    return arr;
}

bool checkAllowedKeys(const QJsonObject& obj, const QSet<QString>& allowed, QString* error) {
    for (auto it = obj.constBegin(); it != obj.constEnd(); ++it) {
        if (!allowed.contains(it.key())) {
            setErr(error, QString("Unknown constraint field '%1'.").arg(it.key()));
            return false;
        }
    }
    return true;
}

bool readStrictInt(const QJsonObject& obj, const QString& key, int* out, QString* error) {
    const QJsonValue v = obj.value(key);
    if (!v.isDouble()) {
        setErr(error, QString("Field '%1' must be a whole number.").arg(key));
        return false;
    }
    const double d = v.toDouble();
    if (!isFiniteDouble(d) || std::floor(d) != d || d < -2147483648.0 || d > 2147483647.0) {
        setErr(error, QString("Field '%1' must be a finite whole number.").arg(key));
        return false;
    }
    *out = static_cast<int>(d);
    return true;
}

bool readStrictDouble(const QJsonObject& obj, const QString& key, double* out, QString* error) {
    const QJsonValue v = obj.value(key);
    if (!v.isDouble()) {
        setErr(error, QString("Field '%1' must be a number.").arg(key));
        return false;
    }
    const double d = v.toDouble();
    if (!isFiniteDouble(d)) {
        setErr(error, QString("Field '%1' must be a finite number.").arg(key));
        return false;
    }
    *out = d;
    return true;
}

bool readStrictBool(const QJsonObject& obj, const QString& key, bool* out, QString* error) {
    const QJsonValue v = obj.value(key);
    if (!v.isBool()) {
        setErr(error, QString("Field '%1' must be true or false.").arg(key));
        return false;
    }
    *out = v.toBool();
    return true;
}

bool readStrictString(const QJsonObject& obj, const QString& key, QString* out, QString* error) {
    const QJsonValue v = obj.value(key);
    if (!v.isString()) {
        setErr(error, QString("Field '%1' must be text.").arg(key));
        return false;
    }
    *out = v.toString();
    return true;
}

bool readStrictStringList(const QJsonObject& obj, const QString& key, QStringList* out, QString* error) {
    const QJsonValue v = obj.value(key);
    if (!v.isArray()) {
        setErr(error, QString("Field '%1' must be a list of names.").arg(key));
        return false;
    }
    QStringList list;
    const QJsonArray arr = v.toArray();
    for (int i = 0; i < arr.size(); ++i) {
        if (!arr[i].isString()) {
            setErr(error, QString("Field '%1' entry %2 must be text.").arg(key).arg(i + 1));
            return false;
        }
        list.append(arr[i].toString());
    }
    *out = list;
    return true;
}

bool readOptionalPathFilters(const QJsonObject& obj, TimingConstraint* c, QString* error) {
    if (obj.contains("from")) {
        if (!readStrictStringList(obj, "from", &c->from, error)) return false;
    }
    if (obj.contains("from_kind")) {
        QString s;
        if (!readStrictString(obj, "from_kind", &s, error)) return false;
        if (!parsePathObjectKind(s, &c->fromKind)) {
            setErr(error, QString("Unknown object kind '%1' in 'from_kind'.").arg(s));
            return false;
        }
    }
    if (obj.contains("through")) {
        if (!readStrictStringList(obj, "through", &c->through, error)) return false;
    }
    if (obj.contains("through_kind")) {
        QString s;
        if (!readStrictString(obj, "through_kind", &s, error)) return false;
        if (!parsePathObjectKind(s, &c->throughKind)) {
            setErr(error, QString("Unknown object kind '%1' in 'through_kind'.").arg(s));
            return false;
        }
    }
    if (obj.contains("to")) {
        if (!readStrictStringList(obj, "to", &c->to, error)) return false;
    }
    if (obj.contains("to_kind")) {
        QString s;
        if (!readStrictString(obj, "to_kind", &s, error)) return false;
        if (!parsePathObjectKind(s, &c->toKind)) {
            setErr(error, QString("Unknown object kind '%1' in 'to_kind'.").arg(s));
            return false;
        }
    }
    return true;
}

void writePathFilters(const TimingConstraint& c, QJsonObject* obj) {
    if (!c.from.isEmpty()) {
        obj->insert("from", toJsonArray(c.from));
        obj->insert("from_kind", pathObjectKindName(c.fromKind));
    }
    if (!c.through.isEmpty()) {
        obj->insert("through", toJsonArray(c.through));
        obj->insert("through_kind", pathObjectKindName(c.throughKind));
    }
    if (!c.to.isEmpty()) {
        obj->insert("to", toJsonArray(c.to));
        obj->insert("to_kind", pathObjectKindName(c.toKind));
    }
}

QStringList splitCommaList(const QString& text) {
    if (text.trimmed().isEmpty()) return {};
    const QStringList raw = text.split(',');
    QStringList out;
    out.reserve(raw.size());
    for (const QString& part : raw) out << part.trimmed();
    return out;
}

bool parseDoubleField(const QString& text, const QString& label, double* out, QString* error) {
    const QString trimmed = text.trimmed();
    if (trimmed.isEmpty()) {
        setErr(error, QString("%1 is required.").arg(label));
        return false;
    }
    bool ok = false;
    const double v = trimmed.toDouble(&ok);
    if (!ok || !isFiniteDouble(v)) {
        setErr(error, QString("%1 must be a finite number (got '%2').").arg(label, trimmed));
        return false;
    }
    *out = v;
    return true;
}

bool parseIntField(const QString& text, const QString& label, int* out, QString* error) {
    const QString trimmed = text.trimmed();
    if (trimmed.isEmpty()) {
        setErr(error, QString("%1 is required.").arg(label));
        return false;
    }
    bool ok = false;
    const int v = trimmed.toInt(&ok);
    if (!ok) {
        setErr(error, QString("%1 must be a whole number (got '%2').").arg(label, trimmed));
        return false;
    }
    *out = v;
    return true;
}

QString shortListLabel(const QStringList& items, int maxItems = 2) {
    if (items.isEmpty()) return "-";
    if (items.size() <= maxItems) return items.join(", ");
    return items.mid(0, maxItems).join(", ") + QString(" +%1").arg(items.size() - maxItems);
}

QColor blendColor(const QColor& a, const QColor& b, double t) {
    const double u = std::clamp(t, 0.0, 1.0);
    return QColor::fromRgbF(a.redF() + (b.redF() - a.redF()) * u,
                            a.greenF() + (b.greenF() - a.greenF()) * u,
                            a.blueF() + (b.blueF() - a.blueF()) * u,
                            a.alphaF() + (b.alphaF() - a.alphaF()) * u);
}

void drawArrowHead(QPainter& p, const QPointF& tip, double dirX, double dirY, double size, const QColor& color) {
    const double len = std::hypot(dirX, dirY);
    if (len < 1e-6) return;
    const double ux = dirX / len, uy = dirY / len;
    const double px = -uy, py = ux;
    QPolygonF tri;
    tri << tip
        << QPointF(tip.x() - ux * size + px * size * 0.45, tip.y() - uy * size + py * size * 0.45)
        << QPointF(tip.x() - ux * size - px * size * 0.45, tip.y() - uy * size - py * size * 0.45);
    p.save();
    p.setPen(Qt::NoPen);
    p.setBrush(color);
    p.drawPolygon(tri);
    p.restore();
}

void drawDimBracket(QPainter& p, double x1, double x2, double y, const QString& label, const QColor& color, const QFont& font) {
    const double lo = std::min(x1, x2), hi = std::max(x1, x2);
    p.save();
    p.setPen(QPen(color, 1.4));
    p.drawLine(QPointF(lo, y), QPointF(hi, y));
    p.drawLine(QPointF(lo, y - 4), QPointF(lo, y + 4));
    p.drawLine(QPointF(hi, y - 4), QPointF(hi, y + 4));
    if (hi - lo > 16.0) {
        drawArrowHead(p, QPointF(x2, y), x2 >= x1 ? 1.0 : -1.0, 0.0, 6.5, color);
        if (std::abs(x2 - x1) > 28.0) drawArrowHead(p, QPointF(x1, y), x2 >= x1 ? -1.0 : 1.0, 0.0, 6.5, color);
    }
    p.setFont(font);
    const QFontMetricsF fm(font);
    const double tw = fm.horizontalAdvance(label) + 8.0;
    const double mid = (lo + hi) * 0.5;
    const QRectF badge(mid - tw * 0.5, y - fm.height() - 4.0, tw, fm.height() + 2.0);
    p.setPen(Qt::NoPen);
    p.setBrush(Theme::current().canvas);
    p.drawRoundedRect(badge, 3, 3);
    p.setPen(color);
    p.drawText(badge, Qt::AlignCenter, label);
    p.restore();
}

void drawClockWave(QPainter& p, const QRectF& rect, double totalTime, double period, double riseOffset, double fallOffset,
                   bool inverted, const QColor& color, double width = 2.0) {
    if (period <= 0.0 || totalTime <= 0.0 || rect.width() <= 1.0) return;
    auto xOf = [&](double t) { return rect.left() + (t / totalTime) * rect.width(); };
    const double yHigh = rect.top() + 3.0;
    const double yLow = rect.bottom() - 3.0;
    auto levelY = [&](bool hi) { return (hi != inverted) ? yHigh : yLow; };

    const int startK = static_cast<int>(std::floor(-fallOffset / period)) - 1;
    const int endK = static_cast<int>(std::ceil(totalTime / period)) + 1;
    std::vector<std::pair<double, bool>> transitions;
    for (int k = startK; k <= endK; ++k) {
        transitions.push_back({k * period + riseOffset, true});
        transitions.push_back({k * period + fallOffset, false});
    }
    std::sort(transitions.begin(), transitions.end(),
              [](const auto& a, const auto& b) { return a.first < b.first; });

    bool state = false;
    for (const auto& [t, next] : transitions) {
        if (t <= 0.0) state = next;
    }

    QPainterPath path;
    double curT = 0.0;
    path.moveTo(xOf(0.0), levelY(state));
    for (const auto& [t, next] : transitions) {
        if (t <= 0.0) continue;
        if (t >= totalTime) break;
        const double x = xOf(t);
        path.lineTo(x, levelY(state));
        state = next;
        path.lineTo(x, levelY(state));
        curT = t;
    }
    if (curT < totalTime) path.lineTo(xOf(totalTime), levelY(state));

    p.save();
    p.setClipRect(rect.adjusted(-2, -2, 2, 2));
    p.setPen(QPen(color, width, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));
    p.setBrush(Qt::NoBrush);
    p.drawPath(path);
    p.restore();
}

void drawDataEnvelope(QPainter& p, const QRectF& rect, double transX, bool validAfter, const QColor& color, const QString& label, const QFont& font) {
    const double yTop = rect.top() + 3.0;
    const double yBot = rect.bottom() - 3.0;
    const double yMid = (yTop + yBot) * 0.5;
    const double bevel = 6.0;
    const double x = std::clamp(transX, rect.left() + bevel, rect.right() - bevel);

    const QRectF leftBox(rect.left(), yTop, std::max(0.0, x - rect.left() - bevel), yBot - yTop);
    const QRectF rightBox(x + bevel, yTop, std::max(0.0, rect.right() - (x + bevel)), yBot - yTop);

    p.save();
    const QRectF invalidBox = validAfter ? leftBox : rightBox;
    const QRectF validBox = validAfter ? rightBox : leftBox;

    if (invalidBox.width() > 2.0) {
        QBrush hatch(color, Qt::BDiagPattern);
        QColor soft = color;
        soft.setAlphaF(0.28);
        hatch.setColor(soft);
        p.setPen(Qt::NoPen);
        p.setBrush(hatch);
        p.drawRect(invalidBox);
    }
    if (validBox.width() > 2.0) {
        QColor fill = color;
        fill.setAlphaF(0.14);
        p.setPen(Qt::NoPen);
        p.setBrush(fill);
        p.drawRect(validBox);
    }

    p.setPen(QPen(color, 1.8));
    p.drawLine(QPointF(rect.left(), yTop), QPointF(x - bevel, yTop));
    p.drawLine(QPointF(rect.left(), yBot), QPointF(x - bevel, yBot));
    p.drawLine(QPointF(x - bevel, yTop), QPointF(x, yMid));
    p.drawLine(QPointF(x - bevel, yBot), QPointF(x, yMid));
    p.drawLine(QPointF(x, yMid), QPointF(x + bevel, yTop));
    p.drawLine(QPointF(x, yMid), QPointF(x + bevel, yBot));
    p.drawLine(QPointF(x + bevel, yTop), QPointF(rect.right(), yTop));
    p.drawLine(QPointF(x + bevel, yBot), QPointF(rect.right(), yBot));

    if (!label.isEmpty() && validBox.width() > 36.0) {
        p.setFont(font);
        p.setPen(Theme::current().canvasInk);
        p.drawText(validBox.adjusted(4, 0, -4, 0), Qt::AlignCenter, label);
    }
    p.restore();
}

void drawBadge(QPainter& p, const QPointF& center, const QString& text, const QColor& fg, const QColor& bg, const QFont& font) {
    p.save();
    p.setFont(font);
    const QFontMetricsF fm(font);
    const QRectF r(center.x() - fm.horizontalAdvance(text) * 0.5 - 7.0,
                   center.y() - fm.height() * 0.5 - 3.0,
                   fm.horizontalAdvance(text) + 14.0,
                   fm.height() + 6.0);
    p.setPen(QPen(fg, 1.2));
    p.setBrush(bg);
    p.drawRoundedRect(r, 4, 4);
    p.setPen(fg);
    p.drawText(r, Qt::AlignCenter, text);
    p.restore();
}

void populateObjectKinds(QComboBox* box) {
    for (PathObjectKind k : {PathObjectKind::Clocks, PathObjectKind::Ports, PathObjectKind::Pins, PathObjectKind::Cells, PathObjectKind::Nets}) {
        box->addItem(pathObjectKindLabel(k), static_cast<int>(k));
    }
}

void setComboData(QComboBox* box, int value) {
    const int idx = box->findData(value);
    if (idx >= 0) box->setCurrentIndex(idx);
}

QLineEdit* makeLine(QWidget* parent, const QString& accessName, const QString& placeholder) {
    auto* e = new QLineEdit(parent);
    e->setAccessibleName(accessName);
    e->setPlaceholderText(placeholder);
    return e;
}

}  // namespace

const std::vector<ConstraintKind>& allConstraintKinds() {
    static const std::vector<ConstraintKind> kAll = {
        ConstraintKind::CreateClock,
        ConstraintKind::GeneratedClock,
        ConstraintKind::InputDelay,
        ConstraintKind::OutputDelay,
        ConstraintKind::FalsePath,
        ConstraintKind::MulticyclePath,
        ConstraintKind::MaxDelay,
        ConstraintKind::MinDelay,
        ConstraintKind::ClockGroups,
        ConstraintKind::ClockUncertainty,
    };
    return kAll;
}

QString constraintKindName(ConstraintKind kind) {
    switch (kind) {
    case ConstraintKind::CreateClock: return "create_clock";
    case ConstraintKind::GeneratedClock: return "generated_clock";
    case ConstraintKind::InputDelay: return "input_delay";
    case ConstraintKind::OutputDelay: return "output_delay";
    case ConstraintKind::FalsePath: return "false_path";
    case ConstraintKind::MulticyclePath: return "multicycle_path";
    case ConstraintKind::MaxDelay: return "max_delay";
    case ConstraintKind::MinDelay: return "min_delay";
    case ConstraintKind::ClockGroups: return "clock_groups";
    case ConstraintKind::ClockUncertainty: return "clock_uncertainty";
    }
    return "create_clock";
}

QString constraintKindLabel(ConstraintKind kind) {
    switch (kind) {
    case ConstraintKind::CreateClock: return "Clock";
    case ConstraintKind::GeneratedClock: return "Generated Clock";
    case ConstraintKind::InputDelay: return "Input Delay";
    case ConstraintKind::OutputDelay: return "Output Delay";
    case ConstraintKind::FalsePath: return "False Path";
    case ConstraintKind::MulticyclePath: return "Multicycle Path";
    case ConstraintKind::MaxDelay: return "Max Delay";
    case ConstraintKind::MinDelay: return "Min Delay";
    case ConstraintKind::ClockGroups: return "Clock Groups";
    case ConstraintKind::ClockUncertainty: return "Clock Uncertainty";
    }
    return "Clock";
}

QString constraintKindSummary(ConstraintKind kind) {
    switch (kind) {
    case ConstraintKind::CreateClock: return "Define a primary clock period and rising/falling edges on input ports.";
    case ConstraintKind::GeneratedClock: return "Define a divided or multiplied clock derived from a source pin or port.";
    case ConstraintKind::InputDelay: return "Time after a clock edge when external data arrives at an input port.";
    case ConstraintKind::OutputDelay: return "Time before a capture clock edge when output data must be stable (external check).";
    case ConstraintKind::FalsePath: return "Exclude a timing path that can never activate during normal operation.";
    case ConstraintKind::MulticyclePath: return "Allow extra setup cycles and adjust the hold edge for slow paths.";
    case ConstraintKind::MaxDelay: return "Set an upper bound on delay from a startpoint to an endpoint.";
    case ConstraintKind::MinDelay: return "Set a lower bound on delay from a startpoint to an endpoint.";
    case ConstraintKind::ClockGroups: return "Mark groups of clocks as asynchronous or mutually exclusive.";
    case ConstraintKind::ClockUncertainty: return "Reserve setup and hold margin for jitter and clock skew.";
    }
    return {};
}

bool parseConstraintKind(const QString& text, ConstraintKind* out) {
    const QString key = text.trimmed().toLower();
    for (ConstraintKind k : allConstraintKinds()) {
        if (key == constraintKindName(k)) {
            if (out) *out = k;
            return true;
        }
    }
    return false;
}

QString clockEdgeName(ClockEdge edge) { return edge == ClockEdge::Fall ? "fall" : "rise"; }

bool parseClockEdge(const QString& text, ClockEdge* out) {
    const QString key = text.trimmed().toLower();
    if (key == "rise") { if (out) *out = ClockEdge::Rise; return true; }
    if (key == "fall") { if (out) *out = ClockEdge::Fall; return true; }
    return false;
}

QString delayBoundName(DelayBound bound) {
    switch (bound) {
    case DelayBound::Both: return "both";
    case DelayBound::Max: return "max";
    case DelayBound::Min: return "min";
    }
    return "both";
}

bool parseDelayBound(const QString& text, DelayBound* out) {
    const QString key = text.trimmed().toLower();
    if (key == "both") { if (out) *out = DelayBound::Both; return true; }
    if (key == "max") { if (out) *out = DelayBound::Max; return true; }
    if (key == "min") { if (out) *out = DelayBound::Min; return true; }
    return false;
}

QString pathObjectKindName(PathObjectKind kind) {
    switch (kind) {
    case PathObjectKind::Ports: return "ports";
    case PathObjectKind::Pins: return "pins";
    case PathObjectKind::Clocks: return "clocks";
    case PathObjectKind::Cells: return "cells";
    case PathObjectKind::Nets: return "nets";
    }
    return "ports";
}

QString pathObjectKindLabel(PathObjectKind kind) {
    switch (kind) {
    case PathObjectKind::Ports: return "Ports";
    case PathObjectKind::Pins: return "Pins";
    case PathObjectKind::Clocks: return "Clocks";
    case PathObjectKind::Cells: return "Cells";
    case PathObjectKind::Nets: return "Nets";
    }
    return "Ports";
}

QString pathObjectGetter(PathObjectKind kind) {
    switch (kind) {
    case PathObjectKind::Ports: return "get_ports";
    case PathObjectKind::Pins: return "get_pins";
    case PathObjectKind::Clocks: return "get_clocks";
    case PathObjectKind::Cells: return "get_cells";
    case PathObjectKind::Nets: return "get_nets";
    }
    return "get_ports";
}

bool parsePathObjectKind(const QString& text, PathObjectKind* out) {
    const QString key = text.trimmed().toLower();
    for (PathObjectKind k : {PathObjectKind::Ports, PathObjectKind::Pins, PathObjectKind::Clocks, PathObjectKind::Cells, PathObjectKind::Nets}) {
        if (key == pathObjectKindName(k)) {
            if (out) *out = k;
            return true;
        }
    }
    return false;
}

QString clockGroupRelationName(ClockGroupRelation rel) {
    switch (rel) {
    case ClockGroupRelation::Asynchronous: return "asynchronous";
    case ClockGroupRelation::LogicallyExclusive: return "logically_exclusive";
    case ClockGroupRelation::PhysicallyExclusive: return "physically_exclusive";
    }
    return "asynchronous";
}

QString clockGroupRelationLabel(ClockGroupRelation rel) {
    switch (rel) {
    case ClockGroupRelation::Asynchronous: return "Asynchronous";
    case ClockGroupRelation::LogicallyExclusive: return "Logically exclusive";
    case ClockGroupRelation::PhysicallyExclusive: return "Physically exclusive";
    }
    return "Asynchronous";
}

QString clockGroupRelationFlag(ClockGroupRelation rel) {
    switch (rel) {
    case ClockGroupRelation::Asynchronous: return "-asynchronous";
    case ClockGroupRelation::LogicallyExclusive: return "-logically_exclusive";
    case ClockGroupRelation::PhysicallyExclusive: return "-physically_exclusive";
    }
    return "-asynchronous";
}

bool parseClockGroupRelation(const QString& text, ClockGroupRelation* out) {
    const QString key = text.trimmed().toLower();
    for (ClockGroupRelation r : {ClockGroupRelation::Asynchronous, ClockGroupRelation::LogicallyExclusive, ClockGroupRelation::PhysicallyExclusive}) {
        if (key == clockGroupRelationName(r)) {
            if (out) *out = r;
            return true;
        }
    }
    return false;
}

QString multicycleEdgeName(MulticycleEdge edge) {
    switch (edge) {
    case MulticycleEdge::Default: return "default";
    case MulticycleEdge::Start: return "start";
    case MulticycleEdge::End: return "end";
    }
    return "default";
}

bool parseMulticycleEdge(const QString& text, MulticycleEdge* out) {
    const QString key = text.trimmed().toLower();
    if (key == "default") { if (out) *out = MulticycleEdge::Default; return true; }
    if (key == "start") { if (out) *out = MulticycleEdge::Start; return true; }
    if (key == "end") { if (out) *out = MulticycleEdge::End; return true; }
    return false;
}

TimingConstraint TimingConstraint::makeDefault(ConstraintKind kind) {
    TimingConstraint c;
    c.kind = kind;
    switch (kind) {
    case ConstraintKind::CreateClock:
        c.name = "clk";
        c.ports = {"clk"};
        c.period = 10.0;
        c.useWaveform = true;
        c.riseEdge = 0.0;
        c.fallEdge = 5.0;
        break;
    case ConstraintKind::GeneratedClock:
        c.name = "clk_div2";
        c.sourceKind = PathObjectKind::Ports;
        c.sourcePin = "clk";
        c.targetKind = PathObjectKind::Pins;
        c.ports = {"u_div/Q"};
        c.hasDivideBy = true;
        c.divideBy = 2;
        break;
    case ConstraintKind::InputDelay:
        c.clock = "clk";
        c.ports = {"din"};
        c.delay = 2.0;
        c.delayBound = DelayBound::Max;
        break;
    case ConstraintKind::OutputDelay:
        c.clock = "clk";
        c.ports = {"dout"};
        c.delay = 2.0;
        c.delayBound = DelayBound::Max;
        break;
    case ConstraintKind::FalsePath:
        c.fromKind = PathObjectKind::Clocks;
        c.from = {"clk_a"};
        c.toKind = PathObjectKind::Clocks;
        c.to = {"clk_b"};
        break;
    case ConstraintKind::MulticyclePath:
        c.fromKind = PathObjectKind::Clocks;
        c.from = {"clk_a"};
        c.toKind = PathObjectKind::Clocks;
        c.to = {"clk_b"};
        c.hasSetupCycles = true;
        c.setupCycles = 2;
        c.hasHoldCycles = true;
        c.holdCycles = 1;
        break;
    case ConstraintKind::MaxDelay:
        c.fromKind = PathObjectKind::Ports;
        c.from = {"din"};
        c.toKind = PathObjectKind::Ports;
        c.to = {"dout"};
        c.delay = 4.5;
        break;
    case ConstraintKind::MinDelay:
        c.fromKind = PathObjectKind::Ports;
        c.from = {"din"};
        c.toKind = PathObjectKind::Ports;
        c.to = {"dout"};
        c.delay = 1.0;
        break;
    case ConstraintKind::ClockGroups:
        c.groupRelation = ClockGroupRelation::Asynchronous;
        c.clockGroups = {{"clk_a"}, {"clk_b"}};
        break;
    case ConstraintKind::ClockUncertainty:
        c.clocks = {"clk"};
        c.hasSetupUncertainty = true;
        c.setupUncertainty = 0.15;
        c.hasHoldUncertainty = true;
        c.holdUncertainty = 0.05;
        break;
    }
    return c;
}

bool TimingConstraint::validate(QString* error) const {
    if (error) error->clear();

    auto validatePathSpec = [&](bool requireAny) -> bool {
        if (requireAny && from.isEmpty() && through.isEmpty() && to.isEmpty()) {
            setErr(error, "Specify at least one From, Through, or To target.");
            return false;
        }
        if (!validateNameList(from, "From targets", false, error)) return false;
        if (!validateNameList(through, "Through targets", false, error)) return false;
        if (!validateNameList(to, "To targets", false, error)) return false;
        if (!through.isEmpty() && throughKind == PathObjectKind::Clocks) {
            setErr(error, "Through targets cannot be clocks. Choose pins, ports, cells, or nets.");
            return false;
        }
        return true;
    };

    switch (kind) {
    case ConstraintKind::CreateClock:
        if (!isCleanName(name)) {
            setErr(error, "Clock name must not be blank.");
            return false;
        }
        if (!validateNameList(ports, "Clock ports", true, error)) return false;
        if (!isFiniteDouble(period) || period <= 0.0) {
            setErr(error, "Clock period must be a finite number greater than 0.");
            return false;
        }
        if (useWaveform) {
            if (!isFiniteDouble(riseEdge) || !isFiniteDouble(fallEdge)) {
                setErr(error, "Waveform rising and falling edges must be finite numbers.");
                return false;
            }
            if (riseEdge < 0.0) {
                setErr(error, "Waveform rising edge must be 0 or later.");
                return false;
            }
            if (fallEdge <= riseEdge) {
                setErr(error, "Waveform falling edge must be strictly after the rising edge.");
                return false;
            }
            if (fallEdge > period || (fallEdge - riseEdge) >= period) {
                setErr(error, "Waveform edges must fit inside one period with non-zero high and low time.");
                return false;
            }
        }
        return true;

    case ConstraintKind::GeneratedClock:
        if (!isCleanName(name)) {
            setErr(error, "Generated clock name must not be blank.");
            return false;
        }
        if (!isCleanName(sourcePin)) {
            setErr(error, "Source pin or port must not be blank.");
            return false;
        }
        if (sourceKind != PathObjectKind::Pins && sourceKind != PathObjectKind::Ports) {
            setErr(error, "Generated clock source must be a pin or port.");
            return false;
        }
        if (targetKind != PathObjectKind::Pins && targetKind != PathObjectKind::Ports) {
            setErr(error, "Generated clock target must be a pin or port.");
            return false;
        }
        if (!validateNameList(ports, "Generated clock targets", true, error)) return false;
        if (!masterClock.isEmpty() && !isCleanName(masterClock)) {
            setErr(error, "Master clock name must not be blank whitespace or contain a null character.");
            return false;
        }
        if (!hasDivideBy && !hasMultiplyBy) {
            setErr(error, "Enable Divide by or Multiply by (or both) with a positive whole number.");
            return false;
        }
        if (hasDivideBy && divideBy <= 0) {
            setErr(error, "Divide by must be a whole number greater than 0.");
            return false;
        }
        if (hasMultiplyBy && multiplyBy <= 0) {
            setErr(error, "Multiply by must be a whole number greater than 0.");
            return false;
        }
        return true;

    case ConstraintKind::InputDelay:
    case ConstraintKind::OutputDelay:
        if (!isCleanName(clock)) {
            setErr(error, "Reference clock name must not be blank.");
            return false;
        }
        if (!validateNameList(ports, kind == ConstraintKind::InputDelay ? "Input ports" : "Output ports", true, error)) {
            return false;
        }
        if (!isFiniteDouble(delay)) {
            setErr(error, "Delay value must be a finite number.");
            return false;
        }
        return true;

    case ConstraintKind::FalsePath:
        return validatePathSpec(true);

    case ConstraintKind::MulticyclePath:
        if (!hasSetupCycles && !hasHoldCycles) {
            setErr(error, "Enable Setup cycles or Hold cycles (or both).");
            return false;
        }
        if (hasSetupCycles && setupCycles <= 0) {
            setErr(error, "Setup cycles must be a whole number greater than 0.");
            return false;
        }
        if (hasHoldCycles && holdCycles <= 0) {
            setErr(error, "Hold cycles must be a whole number greater than 0.");
            return false;
        }
        return validatePathSpec(true);

    case ConstraintKind::MaxDelay:
    case ConstraintKind::MinDelay:
        if (!isFiniteDouble(delay) || delay < 0.0) {
            setErr(error, QString("%1 value must be a finite number that is 0 or greater.")
                              .arg(kind == ConstraintKind::MaxDelay ? "Max delay" : "Min delay"));
            return false;
        }
        return validatePathSpec(true);

    case ConstraintKind::ClockGroups: {
        if (!name.isEmpty() && !isCleanName(name)) {
            setErr(error, "Clock group name must not be blank whitespace or contain a null character.");
            return false;
        }
        if (clockGroups.size() < 2) {
            setErr(error, "Clock groups need at least 2 groups of clocks.");
            return false;
        }
        QSet<QString> seen;
        for (int g = 0; g < clockGroups.size(); ++g) {
            if (!validateNameList(clockGroups[g], QString("Clock group %1").arg(g + 1), true, error)) return false;
            for (const QString& clk : clockGroups[g]) {
                if (seen.contains(clk)) {
                    setErr(error, QString("Clock '%1' appears in more than one group. List each clock only once.").arg(clk));
                    return false;
                }
                seen.insert(clk);
            }
        }
        return true;
    }

    case ConstraintKind::ClockUncertainty:
        if (!hasSetupUncertainty && !hasHoldUncertainty) {
            setErr(error, "Enable Setup or Hold uncertainty (or both).");
            return false;
        }
        if (hasSetupUncertainty && (!isFiniteDouble(setupUncertainty) || setupUncertainty <= 0.0)) {
            setErr(error, "Setup uncertainty must be a finite number greater than 0.");
            return false;
        }
        if (hasHoldUncertainty && (!isFiniteDouble(holdUncertainty) || holdUncertainty <= 0.0)) {
            setErr(error, "Hold uncertainty must be a finite number greater than 0.");
            return false;
        }
        if (interClock) {
            if (!validateNameList(from, "From clocks", true, error)) return false;
            if (!validateNameList(to, "To clocks", true, error)) return false;
        } else {
            if (!validateNameList(clocks, "Target clocks", true, error)) return false;
        }
        return true;
    }
    setErr(error, "Unknown constraint kind.");
    return false;
}

QString TimingConstraint::toSdc(QString* error) const {
    if (!validate(error)) return {};

    switch (kind) {
    case ConstraintKind::CreateClock: {
        QStringList parts{"create_clock", "-name", quoteSdcWord(name), "-period", formatSdcNumber(period)};
        if (useWaveform) {
            parts << "-waveform" << QString("{%1 %2}").arg(formatSdcNumber(riseEdge), formatSdcNumber(fallEdge));
        }
        parts << formatGetter(PathObjectKind::Ports, ports);
        return parts.join(' ');
    }
    case ConstraintKind::GeneratedClock: {
        QStringList parts{"create_generated_clock", "-name", quoteSdcWord(name),
                          "-source", formatGetter(sourceKind, {sourcePin})};
        if (!masterClock.isEmpty()) parts << "-master_clock" << quoteSdcWord(masterClock);
        if (hasDivideBy) parts << "-divide_by" << QString::number(divideBy);
        if (hasMultiplyBy) parts << "-multiply_by" << QString::number(multiplyBy);
        if (invert) parts << "-invert";
        parts << formatGetter(targetKind, ports);
        return parts.join(' ');
    }
    case ConstraintKind::InputDelay:
    case ConstraintKind::OutputDelay: {
        QStringList parts{kind == ConstraintKind::InputDelay ? "set_input_delay" : "set_output_delay",
                          "-clock", quoteSdcWord(clock)};
        if (clockEdge == ClockEdge::Fall) parts << "-clock_fall";
        if (delayBound == DelayBound::Max) parts << "-max";
        if (delayBound == DelayBound::Min) parts << "-min";
        if (addDelay) parts << "-add_delay";
        parts << formatSdcNumber(delay) << formatGetter(PathObjectKind::Ports, ports);
        return parts.join(' ');
    }
    case ConstraintKind::FalsePath: {
        QStringList parts{"set_false_path"};
        appendPathFilters(*this, &parts);
        return parts.join(' ');
    }
    case ConstraintKind::MulticyclePath: {
        QStringList lines;
        auto emitOne = [&](bool isSetup, int cycles) {
            QStringList parts{"set_multicycle_path", isSetup ? "-setup" : "-hold"};
            if (referenceEdge == MulticycleEdge::Start) parts << "-start";
            if (referenceEdge == MulticycleEdge::End) parts << "-end";
            appendPathFilters(*this, &parts);
            parts << QString::number(cycles);
            lines << parts.join(' ');
        };
        if (hasSetupCycles) emitOne(true, setupCycles);
        if (hasHoldCycles) emitOne(false, holdCycles);
        return lines.join('\n');
    }
    case ConstraintKind::MaxDelay:
    case ConstraintKind::MinDelay: {
        QStringList parts{kind == ConstraintKind::MaxDelay ? "set_max_delay" : "set_min_delay"};
        if (ignoreClockLatency) parts << "-ignore_clock_latency";
        appendPathFilters(*this, &parts);
        parts << formatSdcNumber(delay);
        return parts.join(' ');
    }
    case ConstraintKind::ClockGroups: {
        QStringList parts{"set_clock_groups"};
        if (!name.isEmpty()) parts << "-name" << quoteSdcWord(name);
        parts << clockGroupRelationFlag(groupRelation);
        if (allowPaths) parts << "-allow_paths";
        for (const QStringList& group : clockGroups) {
            parts << "-group" << formatGetter(PathObjectKind::Clocks, group);
        }
        return parts.join(' ');
    }
    case ConstraintKind::ClockUncertainty: {
        QStringList lines;
        auto emitOne = [&](bool isSetup, double value) {
            QStringList parts{"set_clock_uncertainty", isSetup ? "-setup" : "-hold", formatSdcNumber(value)};
            if (interClock) {
                parts << "-from" << formatGetter(PathObjectKind::Clocks, from)
                      << "-to" << formatGetter(PathObjectKind::Clocks, to);
            } else {
                parts << formatGetter(PathObjectKind::Clocks, clocks);
            }
            lines << parts.join(' ');
        };
        if (hasSetupUncertainty) emitOne(true, setupUncertainty);
        if (hasHoldUncertainty) emitOne(false, holdUncertainty);
        return lines.join('\n');
    }
    }
    setErr(error, "Unknown constraint kind.");
    return {};
}

QJsonObject TimingConstraint::toJson(QString* error) const {
    if (!validate(error)) return {};
    QJsonObject obj{{"version", kConstraintSchemaVersion}, {"kind", constraintKindName(kind)}};

    switch (kind) {
    case ConstraintKind::CreateClock:
        obj.insert("name", name);
        obj.insert("ports", toJsonArray(ports));
        obj.insert("period", period == 0.0 ? 0.0 : period);
        if (useWaveform) {
            obj.insert("waveform", QJsonArray{riseEdge == 0.0 ? 0.0 : riseEdge, fallEdge == 0.0 ? 0.0 : fallEdge});
        }
        break;
    case ConstraintKind::GeneratedClock:
        obj.insert("name", name);
        obj.insert("source", sourcePin);
        obj.insert("source_kind", pathObjectKindName(sourceKind));
        obj.insert("targets", toJsonArray(ports));
        obj.insert("target_kind", pathObjectKindName(targetKind));
        if (!masterClock.isEmpty()) obj.insert("master_clock", masterClock);
        if (hasDivideBy) obj.insert("divide_by", divideBy);
        if (hasMultiplyBy) obj.insert("multiply_by", multiplyBy);
        obj.insert("invert", invert);
        break;
    case ConstraintKind::InputDelay:
    case ConstraintKind::OutputDelay:
        obj.insert("clock", clock);
        obj.insert("ports", toJsonArray(ports));
        obj.insert("delay", delay == 0.0 ? 0.0 : delay);
        obj.insert("bound", delayBoundName(delayBound));
        obj.insert("clock_edge", clockEdgeName(clockEdge));
        obj.insert("add_delay", addDelay);
        break;
    case ConstraintKind::FalsePath:
        writePathFilters(*this, &obj);
        break;
    case ConstraintKind::MulticyclePath:
        if (hasSetupCycles) obj.insert("setup_cycles", setupCycles);
        if (hasHoldCycles) obj.insert("hold_cycles", holdCycles);
        obj.insert("reference_edge", multicycleEdgeName(referenceEdge));
        writePathFilters(*this, &obj);
        break;
    case ConstraintKind::MaxDelay:
    case ConstraintKind::MinDelay:
        obj.insert("delay", delay == 0.0 ? 0.0 : delay);
        obj.insert("ignore_clock_latency", ignoreClockLatency);
        writePathFilters(*this, &obj);
        break;
    case ConstraintKind::ClockGroups: {
        if (!name.isEmpty()) obj.insert("name", name);
        obj.insert("relation", clockGroupRelationName(groupRelation));
        obj.insert("allow_paths", allowPaths);
        QJsonArray groups;
        for (const QStringList& g : clockGroups) groups.append(toJsonArray(g));
        obj.insert("groups", groups);
        break;
    }
    case ConstraintKind::ClockUncertainty:
        obj.insert("inter_clock", interClock);
        if (interClock) {
            obj.insert("from", toJsonArray(from));
            obj.insert("to", toJsonArray(to));
        } else {
            obj.insert("clocks", toJsonArray(clocks));
        }
        if (hasSetupUncertainty) obj.insert("setup", setupUncertainty);
        if (hasHoldUncertainty) obj.insert("hold", holdUncertainty);
        break;
    }
    return obj;
}

bool TimingConstraint::fromJson(const QJsonObject& obj, TimingConstraint* out, QString* error) {
    if (error) error->clear();
    if (!out) {
        setErr(error, "Output constraint pointer is null.");
        return false;
    }
    int version = 0;
    if (!readStrictInt(obj, "version", &version, error)) return false;
    if (version != kConstraintSchemaVersion) {
        setErr(error, QString("Unsupported constraint schema version %1 (expected %2).").arg(version).arg(kConstraintSchemaVersion));
        return false;
    }
    QString kindStr;
    if (!readStrictString(obj, "kind", &kindStr, error)) return false;
    ConstraintKind kind = ConstraintKind::CreateClock;
    if (!parseConstraintKind(kindStr, &kind)) {
        setErr(error, QString("Unknown constraint kind '%1'.").arg(kindStr));
        return false;
    }

    TimingConstraint c;
    c.kind = kind;

    switch (kind) {
    case ConstraintKind::CreateClock: {
        static const QSet<QString> kKeys{"version", "kind", "name", "ports", "period", "waveform"};
        if (!checkAllowedKeys(obj, kKeys, error)) return false;
        if (!readStrictString(obj, "name", &c.name, error)) return false;
        if (!readStrictStringList(obj, "ports", &c.ports, error)) return false;
        if (!readStrictDouble(obj, "period", &c.period, error)) return false;
        if (obj.contains("waveform")) {
            const QJsonValue wv = obj.value("waveform");
            if (!wv.isArray() || wv.toArray().size() != 2) {
                setErr(error, "Field 'waveform' must be a two-number array [rise, fall].");
                return false;
            }
            const QJsonArray arr = wv.toArray();
            if (!arr[0].isDouble() || !arr[1].isDouble()) {
                setErr(error, "Field 'waveform' entries must both be numbers.");
                return false;
            }
            c.useWaveform = true;
            c.riseEdge = arr[0].toDouble();
            c.fallEdge = arr[1].toDouble();
        }
        break;
    }
    case ConstraintKind::GeneratedClock: {
        static const QSet<QString> kKeys{"version", "kind", "name", "source", "source_kind", "targets",
                                         "target_kind", "master_clock", "divide_by", "multiply_by", "invert"};
        if (!checkAllowedKeys(obj, kKeys, error)) return false;
        if (!readStrictString(obj, "name", &c.name, error)) return false;
        if (!readStrictString(obj, "source", &c.sourcePin, error)) return false;
        if (obj.contains("source_kind")) {
            QString s;
            if (!readStrictString(obj, "source_kind", &s, error)) return false;
            if (!parsePathObjectKind(s, &c.sourceKind)) {
                setErr(error, QString("Unknown object kind '%1' in 'source_kind'.").arg(s));
                return false;
            }
        }
        if (!readStrictStringList(obj, "targets", &c.ports, error)) return false;
        if (obj.contains("target_kind")) {
            QString s;
            if (!readStrictString(obj, "target_kind", &s, error)) return false;
            if (!parsePathObjectKind(s, &c.targetKind)) {
                setErr(error, QString("Unknown object kind '%1' in 'target_kind'.").arg(s));
                return false;
            }
        }
        if (obj.contains("master_clock") && !readStrictString(obj, "master_clock", &c.masterClock, error)) return false;
        if (obj.contains("divide_by")) {
            c.hasDivideBy = true;
            if (!readStrictInt(obj, "divide_by", &c.divideBy, error)) return false;
        }
        if (obj.contains("multiply_by")) {
            c.hasMultiplyBy = true;
            if (!readStrictInt(obj, "multiply_by", &c.multiplyBy, error)) return false;
        }
        if (obj.contains("invert") && !readStrictBool(obj, "invert", &c.invert, error)) return false;
        break;
    }
    case ConstraintKind::InputDelay:
    case ConstraintKind::OutputDelay: {
        static const QSet<QString> kKeys{"version", "kind", "clock", "ports", "delay", "bound", "clock_edge", "add_delay"};
        if (!checkAllowedKeys(obj, kKeys, error)) return false;
        if (!readStrictString(obj, "clock", &c.clock, error)) return false;
        if (!readStrictStringList(obj, "ports", &c.ports, error)) return false;
        if (!readStrictDouble(obj, "delay", &c.delay, error)) return false;
        if (obj.contains("bound")) {
            QString s;
            if (!readStrictString(obj, "bound", &s, error)) return false;
            if (!parseDelayBound(s, &c.delayBound)) {
                setErr(error, QString("Unknown delay bound '%1' (use both, max, or min).").arg(s));
                return false;
            }
        }
        if (obj.contains("clock_edge")) {
            QString s;
            if (!readStrictString(obj, "clock_edge", &s, error)) return false;
            if (!parseClockEdge(s, &c.clockEdge)) {
                setErr(error, QString("Unknown clock edge '%1' (use rise or fall).").arg(s));
                return false;
            }
        }
        if (obj.contains("add_delay") && !readStrictBool(obj, "add_delay", &c.addDelay, error)) return false;
        break;
    }
    case ConstraintKind::FalsePath: {
        static const QSet<QString> kKeys{"version", "kind", "from", "from_kind", "through", "through_kind", "to", "to_kind"};
        if (!checkAllowedKeys(obj, kKeys, error)) return false;
        if (!readOptionalPathFilters(obj, &c, error)) return false;
        break;
    }
    case ConstraintKind::MulticyclePath: {
        static const QSet<QString> kKeys{"version", "kind", "setup_cycles", "hold_cycles", "reference_edge",
                                         "from", "from_kind", "through", "through_kind", "to", "to_kind"};
        if (!checkAllowedKeys(obj, kKeys, error)) return false;
        if (obj.contains("setup_cycles")) {
            c.hasSetupCycles = true;
            if (!readStrictInt(obj, "setup_cycles", &c.setupCycles, error)) return false;
        }
        if (obj.contains("hold_cycles")) {
            c.hasHoldCycles = true;
            if (!readStrictInt(obj, "hold_cycles", &c.holdCycles, error)) return false;
        }
        if (obj.contains("reference_edge")) {
            QString s;
            if (!readStrictString(obj, "reference_edge", &s, error)) return false;
            if (!parseMulticycleEdge(s, &c.referenceEdge)) {
                setErr(error, QString("Unknown reference edge '%1' (use default, start, or end).").arg(s));
                return false;
            }
        }
        if (!readOptionalPathFilters(obj, &c, error)) return false;
        break;
    }
    case ConstraintKind::MaxDelay:
    case ConstraintKind::MinDelay: {
        static const QSet<QString> kKeys{"version", "kind", "delay", "ignore_clock_latency",
                                         "from", "from_kind", "through", "through_kind", "to", "to_kind"};
        if (!checkAllowedKeys(obj, kKeys, error)) return false;
        if (!readStrictDouble(obj, "delay", &c.delay, error)) return false;
        if (obj.contains("ignore_clock_latency") && !readStrictBool(obj, "ignore_clock_latency", &c.ignoreClockLatency, error)) {
            return false;
        }
        if (!readOptionalPathFilters(obj, &c, error)) return false;
        break;
    }
    case ConstraintKind::ClockGroups: {
        static const QSet<QString> kKeys{"version", "kind", "name", "relation", "allow_paths", "groups"};
        if (!checkAllowedKeys(obj, kKeys, error)) return false;
        if (obj.contains("name") && !readStrictString(obj, "name", &c.name, error)) return false;
        QString relStr;
        if (!readStrictString(obj, "relation", &relStr, error)) return false;
        if (!parseClockGroupRelation(relStr, &c.groupRelation)) {
            setErr(error, QString("Unknown clock group relation '%1'.").arg(relStr));
            return false;
        }
        if (obj.contains("allow_paths") && !readStrictBool(obj, "allow_paths", &c.allowPaths, error)) return false;
        const QJsonValue gv = obj.value("groups");
        if (!gv.isArray()) {
            setErr(error, "Field 'groups' must be a list of clock lists.");
            return false;
        }
        const QJsonArray groups = gv.toArray();
        for (int g = 0; g < groups.size(); ++g) {
            if (!groups[g].isArray()) {
                setErr(error, QString("Clock group %1 must be a list of clock names.").arg(g + 1));
                return false;
            }
            QStringList names;
            const QJsonArray arr = groups[g].toArray();
            for (int i = 0; i < arr.size(); ++i) {
                if (!arr[i].isString()) {
                    setErr(error, QString("Clock group %1 entry %2 must be text.").arg(g + 1).arg(i + 1));
                    return false;
                }
                names << arr[i].toString();
            }
            c.clockGroups.append(names);
        }
        break;
    }
    case ConstraintKind::ClockUncertainty: {
        static const QSet<QString> kKeys{"version", "kind", "inter_clock", "clocks", "from", "to", "setup", "hold"};
        if (!checkAllowedKeys(obj, kKeys, error)) return false;
        if (obj.contains("inter_clock") && !readStrictBool(obj, "inter_clock", &c.interClock, error)) return false;
        if (c.interClock) {
            if (obj.contains("clocks")) {
                setErr(error, "Inter-clock uncertainty uses 'from' and 'to', not 'clocks'.");
                return false;
            }
            if (!readStrictStringList(obj, "from", &c.from, error)) return false;
            if (!readStrictStringList(obj, "to", &c.to, error)) return false;
        } else {
            if (obj.contains("from") || obj.contains("to")) {
                setErr(error, "Single-clock uncertainty uses 'clocks', not 'from'/'to'.");
                return false;
            }
            if (!readStrictStringList(obj, "clocks", &c.clocks, error)) return false;
        }
        if (obj.contains("setup")) {
            c.hasSetupUncertainty = true;
            if (!readStrictDouble(obj, "setup", &c.setupUncertainty, error)) return false;
        }
        if (obj.contains("hold")) {
            c.hasHoldUncertainty = true;
            if (!readStrictDouble(obj, "hold", &c.holdUncertainty, error)) return false;
        }
        break;
    }
    }

    if (!c.validate(error)) return false;
    *out = c;
    return true;
}

bool TimingConstraint::operator==(const TimingConstraint& o) const {
    if (kind != o.kind) return false;
    switch (kind) {
    case ConstraintKind::CreateClock:
        return name == o.name && ports == o.ports && period == o.period && useWaveform == o.useWaveform &&
               (!useWaveform || (riseEdge == o.riseEdge && fallEdge == o.fallEdge));
    case ConstraintKind::GeneratedClock:
        return name == o.name && sourcePin == o.sourcePin && sourceKind == o.sourceKind &&
               targetKind == o.targetKind && ports == o.ports && masterClock == o.masterClock &&
               hasDivideBy == o.hasDivideBy && (!hasDivideBy || divideBy == o.divideBy) &&
               hasMultiplyBy == o.hasMultiplyBy && (!hasMultiplyBy || multiplyBy == o.multiplyBy) &&
               invert == o.invert;
    case ConstraintKind::InputDelay:
    case ConstraintKind::OutputDelay:
        return clock == o.clock && ports == o.ports && delay == o.delay && delayBound == o.delayBound &&
               clockEdge == o.clockEdge && addDelay == o.addDelay;
    case ConstraintKind::FalsePath:
        return from == o.from && fromKind == o.fromKind && through == o.through && throughKind == o.throughKind &&
               to == o.to && toKind == o.toKind;
    case ConstraintKind::MulticyclePath:
        return hasSetupCycles == o.hasSetupCycles && (!hasSetupCycles || setupCycles == o.setupCycles) &&
               hasHoldCycles == o.hasHoldCycles && (!hasHoldCycles || holdCycles == o.holdCycles) &&
               referenceEdge == o.referenceEdge && from == o.from && fromKind == o.fromKind &&
               through == o.through && throughKind == o.throughKind && to == o.to && toKind == o.toKind;
    case ConstraintKind::MaxDelay:
    case ConstraintKind::MinDelay:
        return delay == o.delay && ignoreClockLatency == o.ignoreClockLatency &&
               from == o.from && fromKind == o.fromKind && through == o.through && throughKind == o.throughKind &&
               to == o.to && toKind == o.toKind;
    case ConstraintKind::ClockGroups:
        return name == o.name && groupRelation == o.groupRelation && allowPaths == o.allowPaths &&
               clockGroups == o.clockGroups;
    case ConstraintKind::ClockUncertainty:
        return interClock == o.interClock &&
               (interClock ? (from == o.from && to == o.to) : (clocks == o.clocks)) &&
               hasSetupUncertainty == o.hasSetupUncertainty &&
               (!hasSetupUncertainty || setupUncertainty == o.setupUncertainty) &&
               hasHoldUncertainty == o.hasHoldUncertainty &&
               (!hasHoldUncertainty || holdUncertainty == o.holdUncertainty);
    }
    return false;
}

// ── ConstraintWaveformWidget ──────────────────────────────────────────────────────────────────────────────────────

ConstraintWaveformWidget::ConstraintWaveformWidget(QWidget* parent) : QWidget(parent) {
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    setAccessibleName("Timing waveform preview");
    constraint_ = TimingConstraint::makeDefault(ConstraintKind::CreateClock);
    valid_ = constraint_.validate(&error_);
    connect(Theme::notifier(), SIGNAL(changed()), this, SLOT(update()));
}

void ConstraintWaveformWidget::setConstraint(const TimingConstraint& constraint) {
    constraint_ = constraint;
    valid_ = constraint_.validate(&error_);
    update();
}

void ConstraintWaveformWidget::setReferencePeriod(double period) {
    if (!isFiniteDouble(period) || period <= 0.0) return;
    referencePeriod_ = period;
    update();
}

void ConstraintWaveformWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const Theme& t = Theme::current();
    const QRectF frame = rect().adjusted(1, 1, -1, -1);
    p.setPen(QPen(t.line, 1.0));
    p.setBrush(t.canvas);
    p.drawRoundedRect(frame, 8, 8);

    QFont titleFont = font();
    titleFont.setBold(true);
    titleFont.setPointSizeF(std::max(10.0, font().pointSizeF()));
    QFont smallFont = font();
    smallFont.setPointSizeF(std::max(9.0, font().pointSizeF() - 1.0));
    QFont monoFont("Menlo");
    monoFont.setPointSizeF(std::max(9.0, font().pointSizeF() - 1.0));

    const double labelW = std::min(116.0, frame.width() * 0.24);
    const double padR = 20.0;
    const double headerH = 30.0;
    const double footerH = 26.0;
    const QRectF plot(frame.left() + labelW, frame.top() + headerH,
                      std::max(60.0, frame.width() - labelW - padR),
                      std::max(60.0, frame.height() - headerH - footerH));

    // Header band
    p.setPen(QPen(t.line, 1.0));
    p.drawLine(QPointF(frame.left() + 8, frame.top() + headerH - 4),
               QPointF(frame.right() - 8, frame.top() + headerH - 4));
    p.setFont(titleFont);
    p.setPen(t.canvasInk);
    p.drawText(QRectF(frame.left() + 12, frame.top() + 3, frame.width() * 0.45, headerH - 6),
               Qt::AlignVCenter | Qt::AlignLeft, constraintKindLabel(constraint_.kind));

    if (!valid_) {
        p.setFont(smallFont);
        p.setPen(t.fail);
        p.drawText(frame.adjusted(18, headerH, -18, -10), Qt::AlignCenter | Qt::TextWordWrap,
                   "Fix input to preview waveform:\n" + error_);
        return;
    }

    auto drawRowLabel = [&](const QRectF& row, const QString& text, const QColor& color) {
        p.setFont(smallFont);
        p.setPen(color);
        p.drawText(QRectF(frame.left() + 10, row.top(), labelW - 18, row.height()),
                   Qt::AlignVCenter | Qt::AlignRight, text);
    };

    auto drawHeaderStat = [&](const QString& text, const QColor& color) {
        p.setFont(monoFont);
        p.setPen(color);
        p.drawText(QRectF(frame.left() + frame.width() * 0.35, frame.top() + 3, frame.width() * 0.65 - 12, headerH - 6),
                   Qt::AlignVCenter | Qt::AlignRight, text);
    };

    auto drawGridAndTicks = [&](double totalTime, double step, const QString& unitSuffix) {
        if (totalTime <= 0.0 || step <= 0.0) return;
        p.save();
        p.setFont(monoFont);
        const int count = std::min(16, static_cast<int>(std::floor(totalTime / step + 1e-6)));
        for (int i = 0; i <= count; ++i) {
            const double val = i * step;
            const double x = plot.left() + (val / totalTime) * plot.width();
            p.setPen(QPen(t.canvasGrid, 1.0, i == 0 ? Qt::SolidLine : Qt::DashLine));
            p.drawLine(QPointF(x, plot.top()), QPointF(x, plot.bottom()));
            p.setPen(t.muted);
            const QString lbl = formatSdcNumber(val) + unitSuffix;
            p.drawText(QRectF(x - 26, plot.bottom() + 4, 52, 18), Qt::AlignCenter, lbl);
        }
        p.restore();
    };

    const QColor clkColor = t.via;
    const QColor genColor = t.pass;
    const QColor warnColor = t.warn;
    const QColor failColor = t.fail;
    const QColor inkColor = t.canvasInk;

    const ConstraintKind k = constraint_.kind;
    if (k == ConstraintKind::CreateClock) {
        const double P = constraint_.period;
        const double r = constraint_.useWaveform ? constraint_.riseEdge : 0.0;
        const double f = constraint_.useWaveform ? constraint_.fallEdge : P * 0.5;
        const double duty = ((f - r) / P) * 100.0;
        drawHeaderStat(QString("T = %1   rise %2 / fall %3   duty %4%")
                           .arg(formatSdcNumber(P), formatSdcNumber(r), formatSdcNumber(f),
                                QString::number(duty, 'f', 1)),
                       clkColor);
        const double total = P * 2.5;
        drawGridAndTicks(total, P * 0.5, "");

        const QRectF wave(plot.left(), plot.top() + plot.height() * 0.34, plot.width(), plot.height() * 0.44);
        drawRowLabel(wave, constraint_.name, inkColor);
        drawClockWave(p, wave, total, P, r, f, false, clkColor, 2.2);

        const double xR = plot.left() + (r / total) * plot.width();
        const double xF = plot.left() + (f / total) * plot.width();
        const double xNextR = plot.left() + ((r + P) / total) * plot.width();

        p.save();
        p.setPen(QPen(genColor, 1.2, Qt::DotLine));
        p.drawLine(QPointF(xR, wave.top() - 18), QPointF(xR, wave.bottom() + 6));
        p.drawLine(QPointF(xNextR, wave.top() - 18), QPointF(xNextR, wave.bottom() + 6));
        p.setPen(QPen(warnColor, 1.2, Qt::DotLine));
        p.drawLine(QPointF(xF, wave.top() - 4), QPointF(xF, wave.bottom() + 14));
        p.restore();

        drawDimBracket(p, xR, xNextR, wave.top() - 12, "T = " + formatSdcNumber(P), clkColor, monoFont);
        drawDimBracket(p, xR, xF, wave.bottom() + 16, QString("high %1%").arg(QString::number(duty, 'f', 0)),
                       warnColor, monoFont);
        return;
    }

    if (k == ConstraintKind::GeneratedClock) {
        const double div = constraint_.hasDivideBy ? constraint_.divideBy : 1.0;
        const double mul = constraint_.hasMultiplyBy ? constraint_.multiplyBy : 1.0;
        const double ratio = mul / div;
        QString ratioText;
        if (constraint_.hasMultiplyBy && constraint_.hasDivideBy) {
            ratioText = QString("x%1 /%2").arg(constraint_.multiplyBy).arg(constraint_.divideBy);
        } else if (constraint_.hasDivideBy) {
            ratioText = QString("/%1").arg(constraint_.divideBy);
        } else {
            ratioText = QString("x%1").arg(constraint_.multiplyBy);
        }
        if (constraint_.invert) ratioText += " inv";
        drawHeaderStat(QString("%1  (%2)").arg(constraint_.name, ratioText), genColor);

        const double srcP = referencePeriod_;
        const double genP = srcP / ratio;
        const double rawSpan = std::max(srcP * 4.0, genP * 2.0);
        const double maxSpan = std::min(rawSpan, srcP * 8.0);
        const bool clamped = rawSpan > maxSpan + 1e-9;
        drawGridAndTicks(maxSpan, srcP, "");

        const QRectF srcRow(plot.left(), plot.top() + plot.height() * 0.14, plot.width(), plot.height() * 0.28);
        const QRectF genRow(plot.left(), plot.top() + plot.height() * 0.60, plot.width(), plot.height() * 0.28);
        drawRowLabel(srcRow, constraint_.masterClock.isEmpty() ? constraint_.sourcePin : constraint_.masterClock, inkColor);
        drawRowLabel(genRow, constraint_.name, genColor);

        const double visGenP = clamped ? (maxSpan * 0.5) : genP;
        drawClockWave(p, srcRow, maxSpan, srcP, 0.0, srcP * 0.5, false, clkColor, 2.0);
        drawClockWave(p, genRow, maxSpan, visGenP, 0.0, visGenP * 0.5, constraint_.invert, genColor, 2.2);

        // Edge alignment links
        p.save();
        p.setPen(QPen(t.muted, 1.1, Qt::DashLine));
        const int edges = std::min(6, static_cast<int>(std::floor(maxSpan / std::max(srcP, visGenP))) + 1);
        for (int i = 0; i < edges; ++i) {
            const double x = plot.left() + ((i * std::max(srcP, visGenP)) / maxSpan) * plot.width();
            if (x > plot.right() - 2) break;
            p.drawLine(QPointF(x, srcRow.bottom()), QPointF(x, genRow.top()));
            drawArrowHead(p, QPointF(x, genRow.top()), 0, 1, 5.5, genColor);
        }
        p.restore();
        drawBadge(p, QPointF(plot.center().x(), (srcRow.bottom() + genRow.top()) * 0.5),
                  clamped ? (ratioText + " (scaled)") : ratioText, genColor, t.canvas, monoFont);
        return;
    }

    if (k == ConstraintKind::InputDelay || k == ConstraintKind::OutputDelay) {
        const bool isIn = (k == ConstraintKind::InputDelay);
        const QString boundTag = (constraint_.delayBound == DelayBound::Both) ? "min & max" : delayBoundName(constraint_.delayBound);
        const QColor accent = (constraint_.delayBound == DelayBound::Min) ? clkColor
                                                                          : ((constraint_.delayBound == DelayBound::Max) ? warnColor : genColor);
        drawHeaderStat(QString("%1  delay = %2  (%3%4)")
                           .arg(constraint_.clock, formatSdcNumber(constraint_.delay), boundTag,
                                constraint_.clockEdge == ClockEdge::Fall ? ", fall" : ""),
                       accent);

        const double P = std::max(referencePeriod_, std::abs(constraint_.delay) * 2.2);
        const double total = P * 2.0;
        const double activeT = P * (constraint_.clockEdge == ClockEdge::Fall ? 1.5 : 1.0);
        const double refT = P * (constraint_.clockEdge == ClockEdge::Fall ? 0.5 : 0.0);
        const double eventT = isIn ? (refT + constraint_.delay) : (activeT - constraint_.delay);
        const double viewMin = std::min(0.0, eventT) - P * 0.12;
        const double viewMax = std::max(total, eventT) + P * 0.12;
        const double viewSpan = viewMax - viewMin;
        auto xOf = [&](double tVal) { return plot.left() + ((tVal - viewMin) / viewSpan) * plot.width(); };

        drawGridAndTicks(viewSpan, P * 0.5, "");

        const QRectF clkRow = isIn ? QRectF(plot.left(), plot.top() + plot.height() * 0.14, plot.width(), plot.height() * 0.26)
                                   : QRectF(plot.left(), plot.top() + plot.height() * 0.60, plot.width(), plot.height() * 0.26);
        const QRectF dataRow = isIn ? QRectF(plot.left(), plot.top() + plot.height() * 0.60, plot.width(), plot.height() * 0.26)
                                    : QRectF(plot.left(), plot.top() + plot.height() * 0.14, plot.width(), plot.height() * 0.26);
        drawRowLabel(clkRow, constraint_.clock, clkColor);
        drawRowLabel(dataRow, shortListLabel(constraint_.ports), inkColor);

        // Draw clock shifted by viewMin cleanly
        auto modPos = [](double a, double m) {
            const double r = std::fmod(a, m);
            return r < 0.0 ? r + m : r;
        };
        drawClockWave(p, clkRow, viewSpan, P,
                      modPos(-viewMin, P),
                      modPos(-viewMin + P * 0.5, P),
                      false, clkColor, 2.0);
        const double xEdge = xOf(isIn ? refT : activeT);
        const double xData = xOf(eventT);

        drawDataEnvelope(p, dataRow, xData, isIn, accent, isIn ? "valid in" : "valid out", smallFont);

        p.save();
        p.setPen(QPen(clkColor, 1.4, Qt::DashLine));
        p.drawLine(QPointF(xEdge, clkRow.top() - 4), QPointF(xEdge, dataRow.bottom() + 4));
        drawArrowHead(p, QPointF(xEdge, clkRow.center().y()),
                      0, constraint_.clockEdge == ClockEdge::Fall ? 1.0 : -1.0, 6.5, accent);
        p.restore();

        const double bracketY = (clkRow.bottom() + dataRow.top()) * 0.5;
        const QString lbl = QString("%1 %2").arg(isIn ? "Tin" : "Tout", formatSdcNumber(constraint_.delay));
        drawDimBracket(p, xEdge, xData, bracketY, lbl, accent, monoFont);
        return;
    }

    if (k == ConstraintKind::FalsePath) {
        drawHeaderStat("Path excluded from timing analysis", failColor);
        const QRectF fromRow(plot.left(), plot.top() + plot.height() * 0.14, plot.width(), plot.height() * 0.25);
        const QRectF toRow(plot.left(), plot.top() + plot.height() * 0.62, plot.width(), plot.height() * 0.25);
        drawRowLabel(fromRow, shortListLabel(constraint_.from), clkColor);
        drawRowLabel(toRow, shortListLabel(constraint_.to), warnColor);
        drawGridAndTicks(20.0, 5.0, "");

        drawClockWave(p, fromRow, 20.0, 10.0, 0.0, 5.0, false, clkColor, 1.9);
        drawClockWave(p, toRow, 20.0, 8.0, 1.0, 5.0, false, warnColor, 1.9);

        const QPointF p0(plot.left() + plot.width() * 0.16, fromRow.bottom() - 2);
        const QPointF p1(plot.left() + plot.width() * 0.80, toRow.top() + 2);
        const QPointF ctrl((p0.x() + p1.x()) * 0.5, (p0.y() + p1.y()) * 0.5 - 12);

        QPainterPath arc;
        arc.moveTo(p0);
        arc.quadTo(ctrl, p1);
        p.save();
        p.setPen(QPen(failColor, 2.2, Qt::DashLine));
        p.drawPath(arc);
        drawArrowHead(p, p1, p1.x() - ctrl.x(), p1.y() - ctrl.y(), 8.0, failColor);

        const QPointF mid = arc.pointAtPercent(0.5);
        if (!constraint_.through.isEmpty()) {
            drawBadge(p, QPointF(mid.x() - 78, mid.y()), "thru " + shortListLabel(constraint_.through, 1),
                      t.muted, t.canvas, monoFont);
        }
        // Bold crossed-out X mark
        p.setPen(QPen(failColor, 3.0, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(mid.x() - 12, mid.y() - 12), QPointF(mid.x() + 12, mid.y() + 12));
        p.drawLine(QPointF(mid.x() - 12, mid.y() + 12), QPointF(mid.x() + 12, mid.y() - 12));
        p.restore();
        drawBadge(p, QPointF(mid.x() + 58, mid.y()), "FALSE PATH", failColor, t.canvas, monoFont);
        return;
    }

    if (k == ConstraintKind::MulticyclePath) {
        const int setupN = constraint_.hasSetupCycles ? constraint_.setupCycles : 1;
        const int holdM = constraint_.hasHoldCycles ? constraint_.holdCycles : 0;
        const int holdEdge = setupN - 1 - holdM;
        QString stat;
        if (constraint_.hasSetupCycles) stat += QString("setup x%1  ").arg(constraint_.setupCycles);
        if (constraint_.hasHoldCycles) stat += QString("hold -%1 (edge %2)").arg(constraint_.holdCycles).arg(holdEdge);
        if (constraint_.referenceEdge != MulticycleEdge::Default) {
            stat += QString("  [%1]").arg(multicycleEdgeName(constraint_.referenceEdge));
        }
        drawHeaderStat(stat.trimmed(), clkColor);

        const int cycles = std::clamp(std::max(setupN + 1, 3), 3, 7);
        const bool clamped = (setupN + 1) > 7;
        const double total = cycles * 1.0;
        drawGridAndTicks(total, 1.0, "T");

        const QRectF launchRow(plot.left(), plot.top() + plot.height() * 0.16, plot.width(), plot.height() * 0.25);
        const QRectF capRow(plot.left(), plot.top() + plot.height() * 0.62, plot.width(), plot.height() * 0.25);
        drawRowLabel(launchRow, constraint_.from.isEmpty() ? "Launch" : shortListLabel(constraint_.from, 1), clkColor);
        drawRowLabel(capRow, constraint_.to.isEmpty() ? "Capture" : shortListLabel(constraint_.to, 1), genColor);

        drawClockWave(p, launchRow, total, 1.0, 0.0, 0.5, false, clkColor, 2.0);
        drawClockWave(p, capRow, total, 1.0, 0.0, 0.5, false, genColor, 2.0);

        auto xEdge = [&](int idx) {
            return plot.left() + (std::clamp(static_cast<double>(idx), -0.4, total) / total) * plot.width();
        };
        const int launchIdx = (!constraint_.hasSetupCycles && constraint_.hasHoldCycles) ? std::min(holdM, 2) : 0;
        const int setupTargetIdx = std::min(launchIdx + setupN, cycles - 1);
        const int holdTargetIdx = std::clamp(launchIdx + holdEdge, 0, cycles - 1);
        const QPointF pLaunch(xEdge(launchIdx), launchRow.bottom());

        if (constraint_.hasSetupCycles) {
            const QPointF pCap(xEdge(clamped ? (cycles - 1) : setupTargetIdx), capRow.top());
            QPainterPath arc;
            arc.moveTo(pLaunch);
            arc.cubicTo(QPointF(pLaunch.x() + 20, launchRow.bottom() + 28),
                        QPointF(pCap.x() - 20, capRow.top() - 28), pCap);
            p.save();
            p.setPen(QPen(genColor, 2.2));
            p.drawPath(arc);
            drawArrowHead(p, pCap, 0.3, 1.0, 7.5, genColor);
            p.restore();
            drawBadge(p, arc.pointAtPercent(0.55), QString("setup %1T").arg(setupN), genColor, t.canvas, monoFont);
        }
        if (constraint_.hasHoldCycles) {
            const QPointF pHold(xEdge(holdTargetIdx), capRow.top());
            QPainterPath arc;
            arc.moveTo(pLaunch);
            arc.quadTo(QPointF((pLaunch.x() + pHold.x()) * 0.5 + 14, (pLaunch.y() + pHold.y()) * 0.5 - 6), pHold);
            p.save();
            p.setPen(QPen(warnColor, 1.8, Qt::DashLine));
            p.drawPath(arc);
            drawArrowHead(p, pHold, 0.1, 1.0, 7.0, warnColor);
            p.restore();
            drawBadge(p, QPointF(pHold.x() + 2, capRow.top() - 18),
                      QString("hold -%1").arg(holdM), warnColor, t.canvas, monoFont);
        }
        return;
    }

    if (k == ConstraintKind::MaxDelay || k == ConstraintKind::MinDelay) {
        const bool isMax = (k == ConstraintKind::MaxDelay);
        const QColor accent = isMax ? warnColor : genColor;
        drawHeaderStat(QString("%1 %2%3")
                           .arg(isMax ? "delay <=" : "delay >=", formatSdcNumber(constraint_.delay),
                                constraint_.ignoreClockLatency ? "  (ignore latency)" : ""),
                       accent);

        const double span = std::max({referencePeriod_, constraint_.delay * 1.6, 1.0});
        const double xStart = plot.left() + plot.width() * 0.10;
        const double xBound = plot.left() + plot.width() * (0.10 + 0.72 * (constraint_.delay / span));
        drawGridAndTicks(span, span * 0.25, "");

        const QRectF startRow(plot.left(), plot.top() + plot.height() * 0.16, plot.width(), plot.height() * 0.24);
        const QRectF endRow(plot.left(), plot.top() + plot.height() * 0.58, plot.width(), plot.height() * 0.26);
        drawRowLabel(startRow, constraint_.from.isEmpty() ? "Start" : shortListLabel(constraint_.from, 1), clkColor);
        drawRowLabel(endRow, constraint_.to.isEmpty() ? "End" : shortListLabel(constraint_.to, 1), accent);

        // Startpoint edge pulse
        p.save();
        p.setPen(QPen(clkColor, 2.0));
        const double syTop = startRow.top() + 3, syBot = startRow.bottom() - 3;
        p.drawLine(QPointF(plot.left(), syBot), QPointF(xStart, syBot));
        p.drawLine(QPointF(xStart, syBot), QPointF(xStart, syTop));
        p.drawLine(QPointF(xStart, syTop), QPointF(plot.right(), syTop));

        // Forbidden region hatching: late for MaxDelay, early for MinDelay
        const QRectF badRect = isMax ? QRectF(xBound, endRow.top(), std::max(0.0, plot.right() - xBound), endRow.height())
                                     : QRectF(xStart, endRow.top(), std::max(0.0, xBound - xStart), endRow.height());
        QColor badFill = isMax ? failColor : warnColor;
        badFill.setAlphaF(0.28);
        p.setPen(Qt::NoPen);
        p.setBrush(QBrush(badFill, isMax ? Qt::FDiagPattern : Qt::BDiagPattern));
        p.drawRect(badRect);

        // Bound wall
        p.setPen(QPen(accent, 2.6));
        p.drawLine(QPointF(xBound, endRow.top() - 8), QPointF(xBound, endRow.bottom() + 4));
        p.setPen(QPen(clkColor, 1.2, Qt::DashLine));
        p.drawLine(QPointF(xStart, startRow.top()), QPointF(xStart, endRow.bottom() + 4));

        // Endpoint allowed region label
        p.setFont(smallFont);
        p.setPen(t.canvasInk);
        if (badRect.width() > 48.0) p.drawText(badRect, Qt::AlignCenter, isMax ? "too late" : "too early");
        p.restore();

        drawDimBracket(p, xStart, xBound, (startRow.bottom() + endRow.top()) * 0.5,
                       QString("%1 %2").arg(isMax ? "max" : "min", formatSdcNumber(constraint_.delay)), accent, monoFont);
        return;
    }

    if (k == ConstraintKind::ClockGroups) {
        const QString relLbl = clockGroupRelationLabel(constraint_.groupRelation);
        drawHeaderStat(QString("%1 groups  (%2%3)")
                           .arg(constraint_.clockGroups.size())
                           .arg(relLbl, constraint_.allowPaths ? ", allow paths" : ""),
                       warnColor);

        const int showCount = std::min(4, static_cast<int>(constraint_.clockGroups.size()));
        const QColor palette[4] = {clkColor, warnColor, genColor, failColor};
        const double slotH = plot.height() / std::max(1, showCount);
        drawGridAndTicks(20.0, 5.0, "");

        for (int g = 0; g < showCount; ++g) {
            const QColor col = palette[g % 4];
            const QRectF slot(plot.left(), plot.top() + g * slotH + 5, plot.width(), slotH - 10);
            const QColor bg = blendColor(t.canvas, col, 0.10);
            p.save();
            p.setPen(QPen(col, 1.2));
            p.setBrush(bg);
            p.drawRoundedRect(slot, 6, 6);
            p.restore();

            drawRowLabel(slot, QString("G%1: %2").arg(g + 1).arg(shortListLabel(constraint_.clockGroups[g], 1)), col);
            const double pLen = 7.0 + g * 2.3;
            const double phase = std::fmod(g * 1.9, pLen);
            drawClockWave(p, slot.adjusted(6, 4, -6, -4), 20.0, pLen, phase, std::fmod(phase + pLen * 0.5, pLen),
                          false, col, 1.9);

            if (g + 1 < showCount) {
                const double divY = slot.bottom() + 5;
                QString tag = (constraint_.groupRelation == ClockGroupRelation::Asynchronous)
                                  ? "|| ASYNC"
                                  : ((constraint_.groupRelation == ClockGroupRelation::LogicallyExclusive) ? "X LOGICAL EXCL" : "X PHYSICAL EXCL");
                drawBadge(p, QPointF(plot.right() - 62, divY), tag, failColor, t.canvas, monoFont);
            }
        }
        return;
    }

    if (k == ConstraintKind::ClockUncertainty) {
        QString stat;
        if (constraint_.hasSetupUncertainty) stat += QString("setup %1  ").arg(formatSdcNumber(constraint_.setupUncertainty));
        if (constraint_.hasHoldUncertainty) stat += QString("hold %1").arg(formatSdcNumber(constraint_.holdUncertainty));
        if (constraint_.interClock) stat += "  (inter-clock)";
        drawHeaderStat(stat.trimmed(), warnColor);

        const double sVal = constraint_.hasSetupUncertainty ? constraint_.setupUncertainty : 0.0;
        const double hVal = constraint_.hasHoldUncertainty ? constraint_.holdUncertainty : 0.0;
        const double P = std::max({referencePeriod_, (sVal + hVal) * 2.6, 1.0});
        const double total = P * 2.0;
        drawGridAndTicks(total, P * 0.5, "");

        const QRectF clkRow(plot.left(), plot.top() + plot.height() * 0.16, plot.width(), plot.height() * 0.25);
        const QRectF bandRow(plot.left(), plot.top() + plot.height() * 0.56, plot.width(), plot.height() * 0.28);
        drawRowLabel(clkRow, constraint_.interClock ? shortListLabel(constraint_.from, 1) : shortListLabel(constraint_.clocks, 1), clkColor);
        drawRowLabel(bandRow, constraint_.interClock ? shortListLabel(constraint_.to, 1) : "Guard band", warnColor);

        drawClockWave(p, clkRow, total, P, 0.0, P * 0.5, false, clkColor, 2.0);
        const double xCenter = plot.left() + plot.width() * 0.5;
        const double pxPerUnit = plot.width() / total;
        const double sPx = constraint_.hasSetupUncertainty ? std::max(14.0, sVal * pxPerUnit) : 0.0;
        const double hPx = constraint_.hasHoldUncertainty ? std::max(14.0, hVal * pxPerUnit) : 0.0;

        p.save();
        // Uncertainty window on the clock edge itself
        const QRectF clkJitter(xCenter - sPx * 0.5, clkRow.top(), (sPx + hPx) * 0.5, clkRow.height());
        QColor jitterFill = warnColor;
        jitterFill.setAlphaF(0.22);
        p.setPen(Qt::NoPen);
        p.setBrush(jitterFill);
        p.drawRect(clkJitter);

        if (constraint_.hasSetupUncertainty) {
            const QRectF setupBox(xCenter - sPx, bandRow.top(), sPx, bandRow.height());
            QColor col = warnColor;
            col.setAlphaF(0.32);
            p.setBrush(QBrush(col, Qt::BDiagPattern));
            p.setPen(QPen(warnColor, 1.4));
            p.drawRect(setupBox);
        }
        if (constraint_.hasHoldUncertainty) {
            const QRectF holdBox(xCenter, bandRow.top(), hPx, bandRow.height());
            QColor col = failColor;
            col.setAlphaF(0.30);
            p.setBrush(QBrush(col, Qt::FDiagPattern));
            p.setPen(QPen(failColor, 1.4));
            p.drawRect(holdBox);
        }

        // Capture edge reference line
        p.setPen(QPen(clkColor, 2.0, Qt::DashLine));
        p.drawLine(QPointF(xCenter, clkRow.top() - 4), QPointF(xCenter, bandRow.bottom() + 4));
        p.restore();

        if (constraint_.hasSetupUncertainty) {
            drawDimBracket(p, xCenter - sPx, xCenter, bandRow.top() + bandRow.height() * 0.35,
                           "setup " + formatSdcNumber(sVal), warnColor, monoFont);
        }
        if (constraint_.hasHoldUncertainty) {
            drawDimBracket(p, xCenter, xCenter + hPx, bandRow.top() + bandRow.height() * 0.72,
                           "hold " + formatSdcNumber(hVal), failColor, monoFont);
        }
    }
}

// ── ConstraintFormDialog ──────────────────────────────────────────────────────────────────────────────────────────

ConstraintFormDialog::ConstraintFormDialog(QWidget* parent) : QDialog(parent) {
    buildUi();
    setConstraint(TimingConstraint::makeDefault(ConstraintKind::CreateClock));
}

ConstraintFormDialog::ConstraintFormDialog(const TimingConstraint& initial, QWidget* parent) : QDialog(parent) {
    buildUi();
    setConstraint(initial);
}

void ConstraintFormDialog::buildUi() {
    setWindowTitle("Timing Constraint");
    resize(680, 620);

    auto* root = new QVBoxLayout(this);
    root->setSpacing(10);

    auto* kindRow = new QHBoxLayout;
    auto* kindLabel = new QLabel("Constraint", this);
    kindBox_ = new QComboBox(this);
    kindBox_->setAccessibleName("Constraint kind");
    for (ConstraintKind k : allConstraintKinds()) {
        kindBox_->addItem(constraintKindLabel(k), static_cast<int>(k));
    }
    kindSummary_ = new QLabel(this);
    kindSummary_->setWordWrap(true);
    kindSummary_->setProperty("role", "muted");
    kindRow->addWidget(kindLabel);
    kindRow->addWidget(kindBox_);
    kindRow->addWidget(kindSummary_, 1);
    root->addLayout(kindRow);

    waveform_ = new ConstraintWaveformWidget(this);
    waveform_->setMinimumHeight(210);
    root->addWidget(waveform_);

    pages_ = new QStackedWidget(this);
    buildPages();
    root->addWidget(pages_);

    errorBanner_ = new QLabel(this);
    errorBanner_->setWordWrap(true);
    errorBanner_->setAccessibleName("Constraint validation error");
    errorBanner_->setVisible(false);
    root->addWidget(errorBanner_);

    // Live copyable SDC preview (supports 1-line and 2-line commands such as setup+hold multicycle/uncertainty)
    auto* sdcRow = new QHBoxLayout;
    auto* sdcLabel = new QLabel("SDC", this);
    sdcLabel->setProperty("role", "muted");
    sdcPreview_ = new QPlainTextEdit(this);
    sdcPreview_->setReadOnly(true);
    sdcPreview_->setFont(QFont("Menlo"));
    sdcPreview_->setFixedHeight(52);
    sdcPreview_->setPlaceholderText("Valid SDC command appears here");
    sdcPreview_->setAccessibleName("SDC preview");
    copyButton_ = new QPushButton("Copy SDC", this);
    copyButton_->setAutoDefault(false);
    copyButton_->setAccessibleName("Copy SDC");
    sdcRow->addWidget(sdcLabel, 0, Qt::AlignTop);
    sdcRow->addWidget(sdcPreview_, 1);
    sdcRow->addWidget(copyButton_, 0, Qt::AlignTop);
    root->addLayout(sdcRow);

    buttons_ = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons_, &QDialogButtonBox::accepted, this, &ConstraintFormDialog::accept);
    connect(buttons_, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(copyButton_, &QPushButton::clicked, this, [this] { copySdc(); });
    root->addWidget(buttons_);

    connect(kindBox_, &QComboBox::currentIndexChanged, this, [this](int index) {
        if (updating_ || index < 0) return;
        const auto nextKind = static_cast<ConstraintKind>(kindBox_->itemData(index).toInt());
        pages_->setCurrentIndex(index);
        kindSummary_->setText(constraintKindSummary(nextKind));
        refresh();
    });
    connect(Theme::notifier(), SIGNAL(changed()), this, SLOT(update()));
}

void ConstraintFormDialog::buildPages() {
    auto wireEdit = [this](QLineEdit* e) {
        connect(e, &QLineEdit::textChanged, this, [this] { if (!updating_) refresh(); });
    };
    auto wireText = [this](QPlainTextEdit* e) {
        connect(e, &QPlainTextEdit::textChanged, this, [this] { if (!updating_) refresh(); });
    };
    auto wireCheck = [this](QCheckBox* c) {
        connect(c, &QCheckBox::toggled, this, [this] { if (!updating_) refresh(); });
    };
    auto wireCombo = [this](QComboBox* b) {
        connect(b, &QComboBox::currentIndexChanged, this, [this] { if (!updating_) refresh(); });
    };
    auto addFilterRow = [&](QFormLayout* form, QWidget* page, const QString& label,
                            QComboBox** kindOut, QLineEdit** editOut) {
        auto* row = new QHBoxLayout;
        *kindOut = new QComboBox(page);
        (*kindOut)->setAccessibleName(label + " object kind");
        populateObjectKinds(*kindOut);
        *editOut = makeLine(page, label + " targets", "Comma-separated names (optional)");
        row->addWidget(*kindOut);
        row->addWidget(*editOut, 1);
        wireCombo(*kindOut);
        wireEdit(*editOut);
        form->addRow(label, row);
    };

    // 0: CreateClock
    {
        auto* page = new QWidget(this);
        auto* form = new QFormLayout(page);
        ccName_ = makeLine(page, "Clock name", "e.g. clk");
        ccPorts_ = makeLine(page, "Clock ports", "Comma-separated, e.g. clk");
        ccPeriod_ = makeLine(page, "Clock period", "e.g. 10");
        ccUseWave_ = new QCheckBox("Specify rising and falling edges", page);
        ccRise_ = makeLine(page, "Rising edge", "e.g. 0");
        ccFall_ = makeLine(page, "Falling edge", "e.g. 5");
        auto* edgeRow = new QHBoxLayout;
        edgeRow->addWidget(new QLabel("Rise", page));
        edgeRow->addWidget(ccRise_);
        edgeRow->addWidget(new QLabel("Fall", page));
        edgeRow->addWidget(ccFall_);
        form->addRow("Name", ccName_);
        form->addRow("Ports", ccPorts_);
        form->addRow("Period", ccPeriod_);
        form->addRow(ccUseWave_);
        form->addRow("Waveform", edgeRow);
        wireEdit(ccName_); wireEdit(ccPorts_); wireEdit(ccPeriod_);
        wireCheck(ccUseWave_); wireEdit(ccRise_); wireEdit(ccFall_);
        connect(ccUseWave_, &QCheckBox::toggled, this, [this](bool on) {
            ccRise_->setEnabled(on);
            ccFall_->setEnabled(on);
        });
        pages_->addWidget(page);
    }

    // 1: GeneratedClock
    {
        auto* page = new QWidget(this);
        auto* form = new QFormLayout(page);
        gcName_ = makeLine(page, "Generated clock name", "e.g. clk_div2");
        gcSourceKind_ = new QComboBox(page);
        gcSourceKind_->addItem("Pins", static_cast<int>(PathObjectKind::Pins));
        gcSourceKind_->addItem("Ports", static_cast<int>(PathObjectKind::Ports));
        gcSource_ = makeLine(page, "Source pin or port", "e.g. clk");
        auto* srcRow = new QHBoxLayout;
        srcRow->addWidget(gcSourceKind_);
        srcRow->addWidget(gcSource_, 1);
        gcTargetKind_ = new QComboBox(page);
        gcTargetKind_->addItem("Pins", static_cast<int>(PathObjectKind::Pins));
        gcTargetKind_->addItem("Ports", static_cast<int>(PathObjectKind::Ports));
        gcTargets_ = makeLine(page, "Generated clock targets", "Comma-separated, e.g. u_div/Q");
        auto* tgtRow = new QHBoxLayout;
        tgtRow->addWidget(gcTargetKind_);
        tgtRow->addWidget(gcTargets_, 1);
        gcMaster_ = makeLine(page, "Master clock", "Optional");
        gcUseDiv_ = new QCheckBox("Divide by", page);
        gcDiv_ = makeLine(page, "Divide by value", "e.g. 2");
        gcUseMul_ = new QCheckBox("Multiply by", page);
        gcMul_ = makeLine(page, "Multiply by value", "e.g. 2");
        auto* ratioRow = new QHBoxLayout;
        ratioRow->addWidget(gcUseDiv_);
        ratioRow->addWidget(gcDiv_);
        ratioRow->addWidget(gcUseMul_);
        ratioRow->addWidget(gcMul_);
        gcInvert_ = new QCheckBox("Invert generated clock", page);
        form->addRow("Name", gcName_);
        form->addRow("Source", srcRow);
        form->addRow("Targets", tgtRow);
        form->addRow("Master clock", gcMaster_);
        form->addRow("Ratio", ratioRow);
        form->addRow(gcInvert_);
        wireEdit(gcName_); wireCombo(gcSourceKind_); wireEdit(gcSource_);
        wireCombo(gcTargetKind_); wireEdit(gcTargets_); wireEdit(gcMaster_);
        wireCheck(gcUseDiv_); wireEdit(gcDiv_); wireCheck(gcUseMul_); wireEdit(gcMul_); wireCheck(gcInvert_);
        connect(gcUseDiv_, &QCheckBox::toggled, this, [this](bool on) { gcDiv_->setEnabled(on); });
        connect(gcUseMul_, &QCheckBox::toggled, this, [this](bool on) { gcMul_->setEnabled(on); });
        pages_->addWidget(page);
    }

    // 2 & 3: InputDelay & OutputDelay
    auto buildIoDelayPage = [&](bool isInput) {
        auto* page = new QWidget(this);
        auto* form = new QFormLayout(page);
        QLineEdit*& clk = isInput ? idClock_ : odClock_;
        QLineEdit*& ports = isInput ? idPorts_ : odPorts_;
        QLineEdit*& delay = isInput ? idDelay_ : odDelay_;
        QComboBox*& bound = isInput ? idBound_ : odBound_;
        QComboBox*& edge = isInput ? idEdge_ : odEdge_;
        QCheckBox*& addD = isInput ? idAddDelay_ : odAddDelay_;
        clk = makeLine(page, isInput ? "Input delay clock" : "Output delay clock", "e.g. clk");
        ports = makeLine(page, isInput ? "Input ports" : "Output ports", isInput ? "Comma-separated, e.g. din" : "Comma-separated, e.g. dout");
        delay = makeLine(page, isInput ? "Input delay value" : "Output delay value", "e.g. 2.0");
        bound = new QComboBox(page);
        bound->setAccessibleName(isInput ? "Input delay bound" : "Output delay bound");
        bound->addItem("Both min and max", static_cast<int>(DelayBound::Both));
        bound->addItem("Max (setup)", static_cast<int>(DelayBound::Max));
        bound->addItem("Min (hold)", static_cast<int>(DelayBound::Min));
        edge = new QComboBox(page);
        edge->setAccessibleName(isInput ? "Input delay clock edge" : "Output delay clock edge");
        edge->addItem("Rising edge", static_cast<int>(ClockEdge::Rise));
        edge->addItem("Falling edge", static_cast<int>(ClockEdge::Fall));
        addD = new QCheckBox("Add to existing delay (-add_delay)", page);
        form->addRow("Clock", clk);
        form->addRow("Ports", ports);
        form->addRow("Delay", delay);
        form->addRow("Bound", bound);
        form->addRow("Clock edge", edge);
        form->addRow(addD);
        wireEdit(clk); wireEdit(ports); wireEdit(delay);
        wireCombo(bound); wireCombo(edge); wireCheck(addD);
        pages_->addWidget(page);
    };
    buildIoDelayPage(true);
    buildIoDelayPage(false);

    // 4: FalsePath
    {
        auto* page = new QWidget(this);
        auto* form = new QFormLayout(page);
        addFilterRow(form, page, "From", &fpFromKind_, &fpFrom_);
        addFilterRow(form, page, "Through", &fpThroughKind_, &fpThrough_);
        addFilterRow(form, page, "To", &fpToKind_, &fpTo_);
        pages_->addWidget(page);
    }

    // 5: MulticyclePath
    {
        auto* page = new QWidget(this);
        auto* form = new QFormLayout(page);
        mcUseSetup_ = new QCheckBox("Setup cycles", page);
        mcSetup_ = makeLine(page, "Setup cycles", "e.g. 2");
        mcUseHold_ = new QCheckBox("Hold cycles", page);
        mcHold_ = makeLine(page, "Hold cycles", "e.g. 1");
        auto* cycRow = new QHBoxLayout;
        cycRow->addWidget(mcUseSetup_);
        cycRow->addWidget(mcSetup_);
        cycRow->addWidget(mcUseHold_);
        cycRow->addWidget(mcHold_);
        mcRefEdge_ = new QComboBox(page);
        mcRefEdge_->setAccessibleName("Multicycle reference edge");
        mcRefEdge_->addItem("Default", static_cast<int>(MulticycleEdge::Default));
        mcRefEdge_->addItem("Start clock (-start)", static_cast<int>(MulticycleEdge::Start));
        mcRefEdge_->addItem("End clock (-end)", static_cast<int>(MulticycleEdge::End));
        form->addRow("Cycles", cycRow);
        form->addRow("Reference edge", mcRefEdge_);
        addFilterRow(form, page, "From", &mcFromKind_, &mcFrom_);
        addFilterRow(form, page, "Through", &mcThroughKind_, &mcThrough_);
        addFilterRow(form, page, "To", &mcToKind_, &mcTo_);
        wireCheck(mcUseSetup_); wireEdit(mcSetup_); wireCheck(mcUseHold_); wireEdit(mcHold_); wireCombo(mcRefEdge_);
        connect(mcUseSetup_, &QCheckBox::toggled, this, [this](bool on) { mcSetup_->setEnabled(on); });
        connect(mcUseHold_, &QCheckBox::toggled, this, [this](bool on) { mcHold_->setEnabled(on); });
        pages_->addWidget(page);
    }

    // 6 & 7: MaxDelay & MinDelay
    auto buildMinMaxPage = [&](bool isMax) {
        auto* page = new QWidget(this);
        auto* form = new QFormLayout(page);
        QLineEdit*& delay = isMax ? maxDelay_ : minDelay_;
        QCheckBox*& ign = isMax ? maxIgnoreLat_ : minIgnoreLat_;
        QComboBox*& fk = isMax ? maxFromKind_ : minFromKind_;
        QLineEdit*& fe = isMax ? maxFrom_ : minFrom_;
        QComboBox*& tk = isMax ? maxThroughKind_ : minThroughKind_;
        QLineEdit*& te = isMax ? maxThrough_ : minThrough_;
        QComboBox*& ok = isMax ? maxToKind_ : minToKind_;
        QLineEdit*& oe = isMax ? maxTo_ : minTo_;
        delay = makeLine(page, isMax ? "Max delay" : "Min delay", isMax ? "e.g. 4.5" : "e.g. 1.0");
        ign = new QCheckBox("Ignore clock latency (-ignore_clock_latency)", page);
        form->addRow(isMax ? "Max delay" : "Min delay", delay);
        form->addRow(ign);
        addFilterRow(form, page, "From", &fk, &fe);
        addFilterRow(form, page, "Through", &tk, &te);
        addFilterRow(form, page, "To", &ok, &oe);
        wireEdit(delay); wireCheck(ign);
        pages_->addWidget(page);
    };
    buildMinMaxPage(true);
    buildMinMaxPage(false);

    // 8: ClockGroups
    {
        auto* page = new QWidget(this);
        auto* form = new QFormLayout(page);
        cgName_ = makeLine(page, "Clock groups name", "Optional");
        cgRelation_ = new QComboBox(page);
        cgRelation_->setAccessibleName("Clock group relation");
        for (ClockGroupRelation r : {ClockGroupRelation::Asynchronous, ClockGroupRelation::LogicallyExclusive, ClockGroupRelation::PhysicallyExclusive}) {
            cgRelation_->addItem(clockGroupRelationLabel(r), static_cast<int>(r));
        }
        cgAllowPaths_ = new QCheckBox("Allow timed paths (-allow_paths)", page);
        cgGroups_ = new QPlainTextEdit(page);
        cgGroups_->setAccessibleName("Clock groups");
        cgGroups_->setPlaceholderText("One group per line, comma-separated\nclk_a\nclk_b");
        cgGroups_->setFixedHeight(78);
        form->addRow("Name", cgName_);
        form->addRow("Relation", cgRelation_);
        form->addRow(cgAllowPaths_);
        form->addRow("Groups", cgGroups_);
        wireEdit(cgName_); wireCombo(cgRelation_); wireCheck(cgAllowPaths_); wireText(cgGroups_);
        pages_->addWidget(page);
    }

    // 9: ClockUncertainty
    {
        auto* page = new QWidget(this);
        auto* form = new QFormLayout(page);
        cuInterClock_ = new QCheckBox("Inter-clock (-from / -to)", page);
        cuClocks_ = makeLine(page, "Target clocks", "Comma-separated, e.g. clk");
        cuFrom_ = makeLine(page, "From clocks", "Comma-separated, e.g. clk_a");
        cuTo_ = makeLine(page, "To clocks", "Comma-separated, e.g. clk_b");
        cuUseSetup_ = new QCheckBox("Setup", page);
        cuSetup_ = makeLine(page, "Setup uncertainty", "e.g. 0.15");
        cuUseHold_ = new QCheckBox("Hold", page);
        cuHold_ = makeLine(page, "Hold uncertainty", "e.g. 0.05");
        auto* uncRow = new QHBoxLayout;
        uncRow->addWidget(cuUseSetup_);
        uncRow->addWidget(cuSetup_);
        uncRow->addWidget(cuUseHold_);
        uncRow->addWidget(cuHold_);
        form->addRow(cuInterClock_);
        form->addRow("Clocks", cuClocks_);
        form->addRow("From clocks", cuFrom_);
        form->addRow("To clocks", cuTo_);
        form->addRow("Uncertainty", uncRow);
        wireCheck(cuInterClock_); wireEdit(cuClocks_); wireEdit(cuFrom_); wireEdit(cuTo_);
        wireCheck(cuUseSetup_); wireEdit(cuSetup_); wireCheck(cuUseHold_); wireEdit(cuHold_);
        connect(cuInterClock_, &QCheckBox::toggled, this, [this](bool inter) {
            cuClocks_->setEnabled(!inter);
            cuFrom_->setEnabled(inter);
            cuTo_->setEnabled(inter);
        });
        connect(cuUseSetup_, &QCheckBox::toggled, this, [this](bool on) { cuSetup_->setEnabled(on); });
        connect(cuUseHold_, &QCheckBox::toggled, this, [this](bool on) { cuHold_->setEnabled(on); });
        pages_->addWidget(page);
    }

    // Seed every page with sensible generic defaults so switching kinds immediately previews cleanly.
    const bool prev = updating_;
    updating_ = true;
    for (ConstraintKind k : allConstraintKinds()) {
        loadIntoPage(TimingConstraint::makeDefault(k));
    }
    updating_ = prev;
}

void ConstraintFormDialog::loadIntoPage(const TimingConstraint& c) {
    switch (c.kind) {
    case ConstraintKind::CreateClock:
        ccName_->setText(c.name);
        ccPorts_->setText(c.ports.join(", "));
        ccPeriod_->setText(formatSdcNumber(c.period));
        ccUseWave_->setChecked(c.useWaveform);
        ccRise_->setText(formatSdcNumber(c.riseEdge));
        ccFall_->setText(formatSdcNumber(c.fallEdge));
        ccRise_->setEnabled(c.useWaveform);
        ccFall_->setEnabled(c.useWaveform);
        break;
    case ConstraintKind::GeneratedClock:
        gcName_->setText(c.name);
        setComboData(gcSourceKind_, static_cast<int>(c.sourceKind));
        gcSource_->setText(c.sourcePin);
        setComboData(gcTargetKind_, static_cast<int>(c.targetKind));
        gcTargets_->setText(c.ports.join(", "));
        gcMaster_->setText(c.masterClock);
        gcUseDiv_->setChecked(c.hasDivideBy);
        gcDiv_->setText(QString::number(c.divideBy));
        gcDiv_->setEnabled(c.hasDivideBy);
        gcUseMul_->setChecked(c.hasMultiplyBy);
        gcMul_->setText(QString::number(c.multiplyBy));
        gcMul_->setEnabled(c.hasMultiplyBy);
        gcInvert_->setChecked(c.invert);
        break;
    case ConstraintKind::InputDelay:
        idClock_->setText(c.clock);
        idPorts_->setText(c.ports.join(", "));
        idDelay_->setText(formatSdcNumber(c.delay));
        setComboData(idBound_, static_cast<int>(c.delayBound));
        setComboData(idEdge_, static_cast<int>(c.clockEdge));
        idAddDelay_->setChecked(c.addDelay);
        break;
    case ConstraintKind::OutputDelay:
        odClock_->setText(c.clock);
        odPorts_->setText(c.ports.join(", "));
        odDelay_->setText(formatSdcNumber(c.delay));
        setComboData(odBound_, static_cast<int>(c.delayBound));
        setComboData(odEdge_, static_cast<int>(c.clockEdge));
        odAddDelay_->setChecked(c.addDelay);
        break;
    case ConstraintKind::FalsePath:
        setComboData(fpFromKind_, static_cast<int>(c.fromKind));
        fpFrom_->setText(c.from.join(", "));
        setComboData(fpThroughKind_, static_cast<int>(c.throughKind));
        fpThrough_->setText(c.through.join(", "));
        setComboData(fpToKind_, static_cast<int>(c.toKind));
        fpTo_->setText(c.to.join(", "));
        break;
    case ConstraintKind::MulticyclePath:
        mcUseSetup_->setChecked(c.hasSetupCycles);
        mcSetup_->setText(QString::number(c.setupCycles));
        mcSetup_->setEnabled(c.hasSetupCycles);
        mcUseHold_->setChecked(c.hasHoldCycles);
        mcHold_->setText(QString::number(c.holdCycles));
        mcHold_->setEnabled(c.hasHoldCycles);
        setComboData(mcRefEdge_, static_cast<int>(c.referenceEdge));
        setComboData(mcFromKind_, static_cast<int>(c.fromKind));
        mcFrom_->setText(c.from.join(", "));
        setComboData(mcThroughKind_, static_cast<int>(c.throughKind));
        mcThrough_->setText(c.through.join(", "));
        setComboData(mcToKind_, static_cast<int>(c.toKind));
        mcTo_->setText(c.to.join(", "));
        break;
    case ConstraintKind::MaxDelay:
        maxDelay_->setText(formatSdcNumber(c.delay));
        maxIgnoreLat_->setChecked(c.ignoreClockLatency);
        setComboData(maxFromKind_, static_cast<int>(c.fromKind));
        maxFrom_->setText(c.from.join(", "));
        setComboData(maxThroughKind_, static_cast<int>(c.throughKind));
        maxThrough_->setText(c.through.join(", "));
        setComboData(maxToKind_, static_cast<int>(c.toKind));
        maxTo_->setText(c.to.join(", "));
        break;
    case ConstraintKind::MinDelay:
        minDelay_->setText(formatSdcNumber(c.delay));
        minIgnoreLat_->setChecked(c.ignoreClockLatency);
        setComboData(minFromKind_, static_cast<int>(c.fromKind));
        minFrom_->setText(c.from.join(", "));
        setComboData(minThroughKind_, static_cast<int>(c.throughKind));
        minThrough_->setText(c.through.join(", "));
        setComboData(minToKind_, static_cast<int>(c.toKind));
        minTo_->setText(c.to.join(", "));
        break;
    case ConstraintKind::ClockGroups: {
        cgName_->setText(c.name);
        setComboData(cgRelation_, static_cast<int>(c.groupRelation));
        cgAllowPaths_->setChecked(c.allowPaths);
        QStringList lines;
        for (const QStringList& g : c.clockGroups) lines << g.join(", ");
        cgGroups_->setPlainText(lines.join('\n'));
        break;
    }
    case ConstraintKind::ClockUncertainty:
        cuInterClock_->setChecked(c.interClock);
        cuClocks_->setText(c.clocks.join(", "));
        cuFrom_->setText(c.from.join(", "));
        cuTo_->setText(c.to.join(", "));
        cuClocks_->setEnabled(!c.interClock);
        cuFrom_->setEnabled(c.interClock);
        cuTo_->setEnabled(c.interClock);
        cuUseSetup_->setChecked(c.hasSetupUncertainty);
        cuSetup_->setText(formatSdcNumber(c.setupUncertainty));
        cuSetup_->setEnabled(c.hasSetupUncertainty);
        cuUseHold_->setChecked(c.hasHoldUncertainty);
        cuHold_->setText(formatSdcNumber(c.holdUncertainty));
        cuHold_->setEnabled(c.hasHoldUncertainty);
        break;
    }
}

TimingConstraint ConstraintFormDialog::buildFromUi(QString* parseError) const {
    if (parseError) parseError->clear();
    TimingConstraint c;
    c.kind = kind();

    switch (c.kind) {
    case ConstraintKind::CreateClock:
        c.name = ccName_->text().trimmed();
        c.ports = splitCommaList(ccPorts_->text());
        if (!parseDoubleField(ccPeriod_->text(), "Clock period", &c.period, parseError)) return c;
        c.useWaveform = ccUseWave_->isChecked();
        if (c.useWaveform) {
            if (!parseDoubleField(ccRise_->text(), "Waveform rising edge", &c.riseEdge, parseError)) return c;
            if (!parseDoubleField(ccFall_->text(), "Waveform falling edge", &c.fallEdge, parseError)) return c;
        }
        break;
    case ConstraintKind::GeneratedClock:
        c.name = gcName_->text().trimmed();
        c.sourceKind = static_cast<PathObjectKind>(gcSourceKind_->currentData().toInt());
        c.sourcePin = gcSource_->text().trimmed();
        c.targetKind = static_cast<PathObjectKind>(gcTargetKind_->currentData().toInt());
        c.ports = splitCommaList(gcTargets_->text());
        c.masterClock = gcMaster_->text().trimmed();
        c.hasDivideBy = gcUseDiv_->isChecked();
        if (c.hasDivideBy && !parseIntField(gcDiv_->text(), "Divide by", &c.divideBy, parseError)) return c;
        c.hasMultiplyBy = gcUseMul_->isChecked();
        if (c.hasMultiplyBy && !parseIntField(gcMul_->text(), "Multiply by", &c.multiplyBy, parseError)) return c;
        c.invert = gcInvert_->isChecked();
        break;
    case ConstraintKind::InputDelay:
        c.clock = idClock_->text().trimmed();
        c.ports = splitCommaList(idPorts_->text());
        if (!parseDoubleField(idDelay_->text(), "Input delay", &c.delay, parseError)) return c;
        c.delayBound = static_cast<DelayBound>(idBound_->currentData().toInt());
        c.clockEdge = static_cast<ClockEdge>(idEdge_->currentData().toInt());
        c.addDelay = idAddDelay_->isChecked();
        break;
    case ConstraintKind::OutputDelay:
        c.clock = odClock_->text().trimmed();
        c.ports = splitCommaList(odPorts_->text());
        if (!parseDoubleField(odDelay_->text(), "Output delay", &c.delay, parseError)) return c;
        c.delayBound = static_cast<DelayBound>(odBound_->currentData().toInt());
        c.clockEdge = static_cast<ClockEdge>(odEdge_->currentData().toInt());
        c.addDelay = odAddDelay_->isChecked();
        break;
    case ConstraintKind::FalsePath:
        c.fromKind = static_cast<PathObjectKind>(fpFromKind_->currentData().toInt());
        c.from = splitCommaList(fpFrom_->text());
        c.throughKind = static_cast<PathObjectKind>(fpThroughKind_->currentData().toInt());
        c.through = splitCommaList(fpThrough_->text());
        c.toKind = static_cast<PathObjectKind>(fpToKind_->currentData().toInt());
        c.to = splitCommaList(fpTo_->text());
        break;
    case ConstraintKind::MulticyclePath:
        c.hasSetupCycles = mcUseSetup_->isChecked();
        if (c.hasSetupCycles && !parseIntField(mcSetup_->text(), "Setup cycles", &c.setupCycles, parseError)) return c;
        c.hasHoldCycles = mcUseHold_->isChecked();
        if (c.hasHoldCycles && !parseIntField(mcHold_->text(), "Hold cycles", &c.holdCycles, parseError)) return c;
        c.referenceEdge = static_cast<MulticycleEdge>(mcRefEdge_->currentData().toInt());
        c.fromKind = static_cast<PathObjectKind>(mcFromKind_->currentData().toInt());
        c.from = splitCommaList(mcFrom_->text());
        c.throughKind = static_cast<PathObjectKind>(mcThroughKind_->currentData().toInt());
        c.through = splitCommaList(mcThrough_->text());
        c.toKind = static_cast<PathObjectKind>(mcToKind_->currentData().toInt());
        c.to = splitCommaList(mcTo_->text());
        break;
    case ConstraintKind::MaxDelay:
        if (!parseDoubleField(maxDelay_->text(), "Max delay", &c.delay, parseError)) return c;
        c.ignoreClockLatency = maxIgnoreLat_->isChecked();
        c.fromKind = static_cast<PathObjectKind>(maxFromKind_->currentData().toInt());
        c.from = splitCommaList(maxFrom_->text());
        c.throughKind = static_cast<PathObjectKind>(maxThroughKind_->currentData().toInt());
        c.through = splitCommaList(maxThrough_->text());
        c.toKind = static_cast<PathObjectKind>(maxToKind_->currentData().toInt());
        c.to = splitCommaList(maxTo_->text());
        break;
    case ConstraintKind::MinDelay:
        if (!parseDoubleField(minDelay_->text(), "Min delay", &c.delay, parseError)) return c;
        c.ignoreClockLatency = minIgnoreLat_->isChecked();
        c.fromKind = static_cast<PathObjectKind>(minFromKind_->currentData().toInt());
        c.from = splitCommaList(minFrom_->text());
        c.throughKind = static_cast<PathObjectKind>(minThroughKind_->currentData().toInt());
        c.through = splitCommaList(minThrough_->text());
        c.toKind = static_cast<PathObjectKind>(minToKind_->currentData().toInt());
        c.to = splitCommaList(minTo_->text());
        break;
    case ConstraintKind::ClockGroups: {
        c.name = cgName_->text().trimmed();
        c.groupRelation = static_cast<ClockGroupRelation>(cgRelation_->currentData().toInt());
        c.allowPaths = cgAllowPaths_->isChecked();
        const QStringList lines = cgGroups_->toPlainText().split('\n');
        for (const QString& line : lines) {
            if (line.trimmed().isEmpty()) continue;
            c.clockGroups.append(splitCommaList(line));
        }
        break;
    }
    case ConstraintKind::ClockUncertainty:
        c.interClock = cuInterClock_->isChecked();
        c.clocks = splitCommaList(cuClocks_->text());
        c.from = splitCommaList(cuFrom_->text());
        c.to = splitCommaList(cuTo_->text());
        c.hasSetupUncertainty = cuUseSetup_->isChecked();
        if (c.hasSetupUncertainty && !parseDoubleField(cuSetup_->text(), "Setup uncertainty", &c.setupUncertainty, parseError)) return c;
        c.hasHoldUncertainty = cuUseHold_->isChecked();
        if (c.hasHoldUncertainty && !parseDoubleField(cuHold_->text(), "Hold uncertainty", &c.holdUncertainty, parseError)) return c;
        break;
    }
    return c;
}

void ConstraintFormDialog::setConstraint(const TimingConstraint& constraint) {
    updating_ = true;
    const int idx = kindBox_->findData(static_cast<int>(constraint.kind));
    if (idx >= 0) {
        kindBox_->setCurrentIndex(idx);
        pages_->setCurrentIndex(idx);
    }
    kindSummary_->setText(constraintKindSummary(constraint.kind));
    loadIntoPage(constraint);
    updating_ = false;
    refresh();
}

TimingConstraint ConstraintFormDialog::constraint() const { return current_; }

void ConstraintFormDialog::setKind(ConstraintKind kind) {
    const int idx = kindBox_->findData(static_cast<int>(kind));
    if (idx >= 0) kindBox_->setCurrentIndex(idx);
}

ConstraintKind ConstraintFormDialog::kind() const {
    return static_cast<ConstraintKind>(kindBox_->currentData().toInt());
}

void ConstraintFormDialog::setReferencePeriod(double period) {
    waveform_->setReferencePeriod(period);
}

QString ConstraintFormDialog::sdcPreview() const { return sdcPreview_->toPlainText(); }

bool ConstraintFormDialog::copySdc() {
    const QString text = sdcPreview_->toPlainText();
    if (text.isEmpty()) return false;
    QClipboard* cb = QGuiApplication::clipboard();
    if (!cb) return false;
    cb->setText(text);
    return true;
}

QPushButton* ConstraintFormDialog::okButton() const {
    return buttons_ ? buttons_->button(QDialogButtonBox::Ok) : nullptr;
}

void ConstraintFormDialog::accept() {
    if (!valid_) return;
    QDialog::accept();
}

void ConstraintFormDialog::refresh() {
    QString parseErr;
    TimingConstraint built = buildFromUi(&parseErr);
    QString valErr;
    bool ok = parseErr.isEmpty() && built.validate(&valErr);
    error_ = !parseErr.isEmpty() ? parseErr : valErr;
    valid_ = ok;
    current_ = built;

    if (ok) {
        QString sdcErr;
        const QString sdc = built.toSdc(&sdcErr);
        sdcPreview_->setPlainText(sdc);
        copyButton_->setEnabled(!sdc.isEmpty());
        errorBanner_->setVisible(false);
        errorBanner_->clear();
        waveform_->setConstraint(built);
    } else {
        sdcPreview_->clear();
        copyButton_->setEnabled(false);
        const Theme& t = Theme::current();
        errorBanner_->setStyleSheet(QString("color: %1; background: %2; border: 1px solid %1; border-radius: 5px; padding: 6px 8px;")
                                        .arg(t.fail.name(), blendColor(t.panel, t.fail, 0.12).name()));
        errorBanner_->setText(error_);
        errorBanner_->setVisible(true);
        // Feed an invalid copy into the waveform so it shows the clear invalid overlay instead of stale geometry.
        TimingConstraint invalid = built;
        if (!parseErr.isEmpty()) {
            // Ensure waveform does not render a partially parsed number as valid.
            if (invalid.kind == ConstraintKind::CreateClock) invalid.period = -1.0;
            else if (invalid.kind == ConstraintKind::GeneratedClock) { invalid.hasDivideBy = false; invalid.hasMultiplyBy = false; }
            else if (invalid.kind == ConstraintKind::InputDelay || invalid.kind == ConstraintKind::OutputDelay) invalid.delay = std::numeric_limits<double>::quiet_NaN();
            else if (invalid.kind == ConstraintKind::MulticyclePath) { invalid.hasSetupCycles = false; invalid.hasHoldCycles = false; }
            else if (invalid.kind == ConstraintKind::MaxDelay || invalid.kind == ConstraintKind::MinDelay) invalid.delay = -1.0;
            else if (invalid.kind == ConstraintKind::ClockUncertainty) { invalid.hasSetupUncertainty = false; invalid.hasHoldUncertainty = false; }
        }
        waveform_->setConstraint(invalid);
    }
    if (QPushButton* okBtn = okButton()) okBtn->setEnabled(ok);
    emit constraintChanged(current_, valid_);
}

}  // namespace app
