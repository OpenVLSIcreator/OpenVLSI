#include "app/path_categories.h"

#include <QAbstractItemView>
#include <QCheckBox>
#include <QComboBox>
#include <QFile>
#include <QFileInfo>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QIcon>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QSpinBox>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <limits>

namespace app {

namespace {

struct CompiledGlob {
    bool active = false;
    bool negated = false;
    QRegularExpression regex;

    bool matches(const QString& value) const {
        if (!active) return true;
        if (negated) return !value.isEmpty() && !regex.match(value).hasMatch();
        return regex.match(value).hasMatch();
    }
};

struct CompiledRule {
    int ruleIndex = -1;
    bool catchAll = false;
    QString normKind;
    CompiledGlob fromRe;
    CompiledGlob throughRe;
    CompiledGlob toRe;
    CompiledGlob launchClockRe;
    CompiledGlob captureClockRe;
};

bool hasControlChars(const QString& s) {
    for (QChar ch : s) {
        if (ch.unicode() < 0x20 || ch.unicode() == 0x7f) return true;
    }
    return false;
}

bool isValidKind(const QString& normKind) {
    return normKind.isEmpty() || normKind == "setup" || normKind == "hold";
}

bool compileGlob(const QString& fieldName, const QString& raw, CompiledGlob* out, QString* error) {
    const QString trimmed = raw.trimmed();
    if (trimmed.isEmpty()) {
        *out = CompiledGlob{};
        return true;
    }
    if (trimmed.contains(QChar('\0'))) {
        if (error) *error = QString("Invalid '%1' pattern: contains a null character.").arg(fieldName);
        return false;
    }
    bool negated = false;
    QString glob = trimmed;
    if (glob.startsWith('!')) {
        negated = true;
        glob = glob.mid(1);
        if (glob.isEmpty()) {
            if (error) *error = QString("Invalid '%1' pattern '!': enter a wildcard after '!'.").arg(fieldName);
            return false;
        }
    }
    const QString rxStr = QRegularExpression::wildcardToRegularExpression(glob, QRegularExpression::NonPathWildcardConversion);
    const QRegularExpression re(rxStr);
    if (!re.isValid()) {
        if (error) *error = QString("Invalid '%1' wildcard '%2': %3.").arg(fieldName, raw, re.errorString());
        return false;
    }
    out->active = true;
    out->negated = negated;
    out->regex = re;
    return true;
}

bool matchesAnyThrough(const TimingPath& p, const CompiledGlob& glob) {
    if (!glob.active) return true;
    const auto hit = [&glob](const QString& s) { return !s.isEmpty() && glob.regex.match(s).hasMatch(); };
    bool found = hit(p.startpoint) || hit(p.endpoint) || hit(p.crpPoint);
    if (!found) {
        for (const PathPoint& pt : p.points) {
            if (hit(pt.displayName()) || hit(pt.instance) || hit(pt.pin) || hit(pt.net)) {
                found = true;
                break;
            }
        }
    }
    if (!found) {
        for (const QList<PathSegment>* list : {&p.launchClockSegs, &p.captureClockSegs, &p.dataSegs}) {
            for (const PathSegment& seg : *list) {
                if (hit(seg.fromName) || hit(seg.toName) || hit(seg.net)) {
                    found = true;
                    break;
                }
            }
            if (found) break;
        }
    }
    return glob.negated ? !found : found;
}

bool compileRule(const PathCategoryRule& rule, int index, CompiledRule* out, QString* error) {
    if (!rule.validate(error)) return false;
    CompiledRule c;
    c.ruleIndex = index;
    c.catchAll = rule.isCatchAll();
    c.normKind = rule.kind.trimmed().toLower();
    if (!compileGlob("from_glob", rule.fromGlob, &c.fromRe, error) ||
        !compileGlob("through_glob", rule.throughGlob, &c.throughRe, error) ||
        !compileGlob("to_glob", rule.toGlob, &c.toRe, error) ||
        !compileGlob("launch_clock_glob", rule.launchClockGlob, &c.launchClockRe, error) ||
        !compileGlob("capture_clock_glob", rule.captureClockGlob, &c.captureClockRe, error)) {
        return false;
    }
    *out = std::move(c);
    return true;
}

bool matchesCompiled(const PathCategoryRule& rule, const CompiledRule& c, const TimingPath& path) {
    if (!c.normKind.isEmpty() && path.kind.trimmed().compare(c.normKind, Qt::CaseInsensitive) != 0) return false;
    if (rule.crossDomainOnly && !isCrossDomainPath(path)) return false;
    if (rule.failingOnly && !(path.slackNs < 0.0)) return false;
    if (rule.minSlackNs.has_value() && path.slackNs < *rule.minSlackNs) return false;
    if (rule.maxSlackNs.has_value() && path.slackNs > *rule.maxSlackNs) return false;
    if (rule.minLevels.has_value() || rule.maxLevels.has_value()) {
        const int lv = pathLogicLevels(path);
        if (rule.minLevels.has_value() && lv < *rule.minLevels) return false;
        if (rule.maxLevels.has_value() && lv > *rule.maxLevels) return false;
    }
    if (!c.fromRe.matches(path.startpoint)) return false;
    if (!c.toRe.matches(path.endpoint)) return false;
    if (!c.launchClockRe.matches(path.launchClock)) return false;
    if (!c.captureClockRe.matches(path.captureClock)) return false;
    if (!matchesAnyThrough(path, c.throughRe)) return false;
    return true;
}

bool readStrictInt(const QJsonObject& obj, const QString& key, int* out, QString* error) {
    const QJsonValue v = obj.value(key);
    if (!v.isDouble()) {
        if (error) *error = QString("Field '%1' must be an integer.").arg(key);
        return false;
    }
    const double d = v.toDouble();
    if (!std::isfinite(d) || std::floor(d) != d ||
        d < double(std::numeric_limits<int>::min()) || d > double(std::numeric_limits<int>::max())) {
        if (error) *error = QString("Field '%1' must be an integer.").arg(key);
        return false;
    }
    *out = static_cast<int>(d);
    return true;
}

bool readStrictDouble(const QJsonObject& obj, const QString& key, double* out, QString* error) {
    const QJsonValue v = obj.value(key);
    if (!v.isDouble() || !std::isfinite(v.toDouble())) {
        if (error) *error = QString("Field '%1' must be a finite number.").arg(key);
        return false;
    }
    *out = v.toDouble();
    return true;
}

bool readStrictString(const QJsonObject& obj, const QString& key, QString* out, QString* error) {
    const QJsonValue v = obj.value(key);
    if (!v.isString()) {
        if (error) *error = QString("Field '%1' must be a string.").arg(key);
        return false;
    }
    *out = v.toString();
    return true;
}

bool readStrictBool(const QJsonObject& obj, const QString& key, bool* out, QString* error) {
    const QJsonValue v = obj.value(key);
    if (!v.isBool()) {
        if (error) *error = QString("Field '%1' must be true or false.").arg(key);
        return false;
    }
    *out = v.toBool();
    return true;
}

QColor mixColors(const QColor& a, const QColor& b, double t) {
    const double s = 1.0 - t;
    return QColor::fromRgbF(a.redF() * s + b.redF() * t,
                            a.greenF() * s + b.greenF() * t,
                            a.blueF() * s + b.blueF() * t);
}

QColor shiftHue(const QColor& base, int degrees) {
    int h = 0, s = 0, l = 0, a = 0;
    base.getHsl(&h, &s, &l, &a);
    if (h < 0) h = 0;
    return QColor::fromHsl((h + degrees + 360) % 360, std::max(s, 96), l, a);
}

QIcon makeSwatchIcon(const QColor& color, bool enabled, const Theme& theme) {
    QPixmap pm(12, 12);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    const QRectF r(1.0, 1.0, 10.0, 10.0);
    if (enabled) {
        p.setBrush(color);
        p.setPen(QPen(theme.dark ? theme.field : theme.ink, 1.0));
    } else {
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(color, 1.5, Qt::DashLine));
    }
    p.drawRoundedRect(r, 2.0, 2.0);
    return QIcon(pm);
}

bool parseOptionalDouble(const QString& text, const QString& fieldName, std::optional<double>* out, QString* error) {
    const QString t = text.trimmed();
    if (t.isEmpty()) {
        out->reset();
        return true;
    }
    bool ok = false;
    const double v = t.toDouble(&ok);
    if (!ok || !std::isfinite(v)) {
        if (error) *error = QString("'%1' must be a finite number (or blank).").arg(fieldName);
        return false;
    }
    *out = v;
    return true;
}

bool parseOptionalInt(const QString& text, const QString& fieldName, std::optional<int>* out, QString* error) {
    const QString t = text.trimmed();
    if (t.isEmpty()) {
        out->reset();
        return true;
    }
    bool ok = false;
    const int v = t.toInt(&ok);
    if (!ok || v < 0) {
        if (error) *error = QString("'%1' must be a non-negative integer (or blank).").arg(fieldName);
        return false;
    }
    *out = v;
    return true;
}

QString fmtSlackCell(bool hasSlack, double value) {
    if (!hasSlack) return QStringLiteral("—");
    return QString::number(value, 'f', 3);
}

QString uniqueFallbackName(const QList<PathCategorySummary>& summaries) {
    const auto taken = [&summaries](const QString& candidate) {
        for (const PathCategorySummary& s : summaries) {
            if (s.name.compare(candidate, Qt::CaseInsensitive) == 0) return true;
        }
        return false;
    };
    if (!taken("Uncategorized")) return "Uncategorized";
    if (!taken("Uncategorized (other)")) return "Uncategorized (other)";
    int k = 2;
    while (taken(QString("Uncategorized (%1)").arg(k))) ++k;
    return QString("Uncategorized (%1)").arg(k);
}

void populateSummaryStats(PathCategorySummary* summary, const QList<TimingPath>& paths, int maxTopEndpoints) {
    summary->count = (int)summary->pathIndices.size();
    summary->failingCount = 0;
    summary->hasSlack = false;
    summary->worstSlackNs = 0.0;
    summary->tnsNs = 0.0;
    summary->topEndpoints.clear();
    if (summary->pathIndices.isEmpty()) return;

    // Exact negative-only TNS accumulation in input order; WNS is minimum slack.
    QList<int> inputOrder = summary->pathIndices;
    std::sort(inputOrder.begin(), inputOrder.end());
    for (int idx : inputOrder) {
        const double sl = paths[idx].slackNs;
        if (!summary->hasSlack || sl < summary->worstSlackNs) {
            summary->worstSlackNs = sl;
            summary->hasSlack = true;
        }
        if (sl < 0.0) {
            ++summary->failingCount;
            summary->tnsNs += sl;
        }
    }

    // Order matched paths worst-slack-first (deterministic tie-break by input index).
    std::sort(summary->pathIndices.begin(), summary->pathIndices.end(), [&paths](int a, int b) {
        if (paths[a].slackNs != paths[b].slackNs) return paths[a].slackNs < paths[b].slackNs;
        return a < b;
    });

    if (maxTopEndpoints > 0) {
        QSet<QString> seen;
        for (int idx : summary->pathIndices) {
            const QString ep = paths[idx].endpoint.trimmed();
            if (ep.isEmpty() || seen.contains(ep)) continue;
            seen.insert(ep);
            summary->topEndpoints.append(ep);
            if (summary->topEndpoints.size() >= maxTopEndpoints) break;
        }
    }
}

bool doubleOptEqual(const std::optional<double>& a, const std::optional<double>& b) {
    if (a.has_value() != b.has_value()) return false;
    return !a.has_value() || (*a == *b);
}

QPushButton* makeApiButton(const QString& text, const char* api, const QString& accessible, const QString& tip = {}) {
    auto* b = new QPushButton(text);
    b->setProperty("api", QString::fromLatin1(api));
    b->setAutoDefault(false);
    b->setAccessibleName(accessible);
    if (!tip.isEmpty()) b->setToolTip(tip);
    return b;
}

}  // namespace

int pathLogicLevels(const TimingPath& path) {
    if (!path.dataSegs.isEmpty()) {
        int levels = 0;
        for (const PathSegment& seg : path.dataSegs) {
            if (!seg.isNet) ++levels;
        }
        return levels;
    }
    if (path.points.size() < 2) return 0;
    int levels = 0;
    for (int i = 0; i + 1 < path.points.size(); ++i) {
        const PathPoint& a = path.points[i];
        const PathPoint& b = path.points[i + 1];
        const bool isNet = (!a.net.isEmpty() && a.net == b.net);
        if (!isNet) ++levels;
    }
    return levels;
}

bool isCrossDomainPath(const TimingPath& path) {
    const QString launch = path.launchClock.trimmed();
    const QString capture = path.captureClock.trimmed();
    return !launch.isEmpty() && !capture.isEmpty() && launch != capture;
}

// ---- PathCategoryRule

bool PathCategoryRule::isCatchAll() const {
    return kind.trimmed().isEmpty() &&
           fromGlob.trimmed().isEmpty() &&
           throughGlob.trimmed().isEmpty() &&
           toGlob.trimmed().isEmpty() &&
           launchClockGlob.trimmed().isEmpty() &&
           captureClockGlob.trimmed().isEmpty() &&
           !crossDomainOnly &&
           !failingOnly &&
           !minSlackNs.has_value() &&
           !maxSlackNs.has_value() &&
           !minLevels.has_value() &&
           !maxLevels.has_value();
}

bool PathCategoryRule::validate(QString* error) const {
    const QString trimmedName = name.trimmed();
    if (trimmedName.isEmpty()) {
        if (error) *error = "Category rule name cannot be blank.";
        return false;
    }
    if (hasControlChars(trimmedName)) {
        if (error) *error = QString("Category rule name '%1' contains a control character.").arg(trimmedName);
        return false;
    }
    const QString trimmedColor = color.trimmed();
    if (!trimmedColor.isEmpty() && !QColor::isValidColorName(trimmedColor)) {
        if (error) *error = QString("Category '%1' has invalid colour '%2'. Use a hex code like '#4fb6c8' or leave blank.").arg(trimmedName, trimmedColor);
        return false;
    }
    const QString normKind = kind.trimmed().toLower();
    if (!isValidKind(normKind)) {
        if (error) *error = QString("Category '%1' has invalid kind '%2'. Use 'setup', 'hold', or leave blank.").arg(trimmedName, kind);
        return false;
    }
    if (minSlackNs.has_value() && !std::isfinite(*minSlackNs)) {
        if (error) *error = QString("Category '%1' has non-finite min slack.").arg(trimmedName);
        return false;
    }
    if (maxSlackNs.has_value() && !std::isfinite(*maxSlackNs)) {
        if (error) *error = QString("Category '%1' has non-finite max slack.").arg(trimmedName);
        return false;
    }
    if (minSlackNs.has_value() && maxSlackNs.has_value() && *minSlackNs > *maxSlackNs) {
        if (error) *error = QString("Category '%1' has reversed slack bounds: min (%2 ns) is greater than max (%3 ns).")
                                .arg(trimmedName).arg(*minSlackNs).arg(*maxSlackNs);
        return false;
    }
    if (minLevels.has_value() && *minLevels < 0) {
        if (error) *error = QString("Category '%1' has negative min logic levels (%2). Use 0 or greater.").arg(trimmedName).arg(*minLevels);
        return false;
    }
    if (maxLevels.has_value() && *maxLevels < 0) {
        if (error) *error = QString("Category '%1' has negative max logic levels (%2). Use 0 or greater.").arg(trimmedName).arg(*maxLevels);
        return false;
    }
    if (minLevels.has_value() && maxLevels.has_value() && *minLevels > *maxLevels) {
        if (error) *error = QString("Category '%1' has reversed logic-level bounds: min (%2) is greater than max (%3).")
                                .arg(trimmedName).arg(*minLevels).arg(*maxLevels);
        return false;
    }
    CompiledGlob dummy;
    if (!compileGlob("from_glob", fromGlob, &dummy, error) ||
        !compileGlob("through_glob", throughGlob, &dummy, error) ||
        !compileGlob("to_glob", toGlob, &dummy, error) ||
        !compileGlob("launch_clock_glob", launchClockGlob, &dummy, error) ||
        !compileGlob("capture_clock_glob", captureClockGlob, &dummy, error)) {
        return false;
    }
    return true;
}

bool PathCategoryRule::matches(const TimingPath& path, QString* error, bool* ok) const {
    if (ok) *ok = false;
    if (error) error->clear();
    if (!std::isfinite(path.slackNs)) {
        if (error) *error = QString("Timing path '%1' has a non-finite slack value.").arg(path.id.isEmpty() ? path.endpoint : path.id);
        return false;
    }
    CompiledRule c;
    if (!compileRule(*this, 0, &c, error)) return false;
    if (ok) *ok = true;
    return matchesCompiled(*this, c, path);
}

QString PathCategoryRule::ruleSummary() const {
    QStringList parts;
    if (!kind.trimmed().isEmpty()) parts.append(QString("kind=%1").arg(kind.trimmed().toLower()));
    if (failingOnly) parts.append("slack<0");
    if (crossDomainOnly) parts.append("cross-domain");
    if (!fromGlob.trimmed().isEmpty()) parts.append(QString("from %1").arg(fromGlob.trimmed()));
    if (!throughGlob.trimmed().isEmpty()) parts.append(QString("through %1").arg(throughGlob.trimmed()));
    if (!toGlob.trimmed().isEmpty()) parts.append(QString("to %1").arg(toGlob.trimmed()));
    if (!launchClockGlob.trimmed().isEmpty()) parts.append(QString("launch %1").arg(launchClockGlob.trimmed()));
    if (!captureClockGlob.trimmed().isEmpty()) parts.append(QString("capture %1").arg(captureClockGlob.trimmed()));
    if (minSlackNs.has_value() || maxSlackNs.has_value()) {
        const QString lo = minSlackNs.has_value() ? QString::number(*minSlackNs, 'g', 6) : QStringLiteral("-inf");
        const QString hi = maxSlackNs.has_value() ? QString::number(*maxSlackNs, 'g', 6) : QStringLiteral("+inf");
        parts.append(QString("slack [%1, %2] ns").arg(lo, hi));
    }
    if (minLevels.has_value() || maxLevels.has_value()) {
        const QString lo = minLevels.has_value() ? QString::number(*minLevels) : QStringLiteral("0");
        const QString hi = maxLevels.has_value() ? QString::number(*maxLevels) : QStringLiteral("+inf");
        parts.append(QString("levels [%1, %2]").arg(lo, hi));
    }
    if (parts.isEmpty()) return "fallback (all unmatched paths)";
    return parts.join(", ");
}

QColor PathCategoryRule::displayColor(const Theme& theme) const {
    const QString c = color.trimmed();
    if (!c.isEmpty() && QColor::isValidColorName(c)) return QColor(c);
    return isCatchAll() ? theme.muted : theme.via;
}

QJsonObject PathCategoryRule::toJson() const {
    QJsonObject obj{
        {"name", name.trimmed()},
        {"priority", priority},
        {"enabled", enabled},
        {"color", color.trimmed()},
        {"kind", kind.trimmed().toLower()},
        {"from_glob", fromGlob.trimmed()},
        {"through_glob", throughGlob.trimmed()},
        {"to_glob", toGlob.trimmed()},
        {"launch_clock_glob", launchClockGlob.trimmed()},
        {"capture_clock_glob", captureClockGlob.trimmed()},
        {"cross_domain_only", crossDomainOnly},
        {"failing_only", failingOnly},
    };
    if (minSlackNs.has_value()) obj.insert("min_slack_ns", *minSlackNs);
    if (maxSlackNs.has_value()) obj.insert("max_slack_ns", *maxSlackNs);
    if (minLevels.has_value()) obj.insert("min_levels", *minLevels);
    if (maxLevels.has_value()) obj.insert("max_levels", *maxLevels);
    return obj;
}

bool PathCategoryRule::fromJson(const QJsonObject& obj, PathCategoryRule* out, QString* error) {
    if (!out) return false;
    static const QSet<QString> kAllowedKeys{
        "name", "priority", "enabled", "color", "kind",
        "from_glob", "through_glob", "to_glob",
        "launch_clock_glob", "capture_clock_glob",
        "cross_domain_only", "failing_only",
        "min_slack_ns", "max_slack_ns", "min_levels", "max_levels",
    };
    for (auto it = obj.constBegin(); it != obj.constEnd(); ++it) {
        if (!kAllowedKeys.contains(it.key())) {
            if (error) *error = QString("Unknown category rule field '%1'.").arg(it.key());
            return false;
        }
    }
    if (!obj.contains("name")) {
        if (error) *error = "Category rule is missing required field 'name'.";
        return false;
    }
    PathCategoryRule r;
    if (!readStrictString(obj, "name", &r.name, error)) return false;
    r.name = r.name.trimmed();
    if (obj.contains("priority") && !readStrictInt(obj, "priority", &r.priority, error)) return false;
    if (obj.contains("enabled") && !readStrictBool(obj, "enabled", &r.enabled, error)) return false;
    if (obj.contains("color") && !readStrictString(obj, "color", &r.color, error)) return false;
    if (obj.contains("kind") && !readStrictString(obj, "kind", &r.kind, error)) return false;
    r.kind = r.kind.trimmed().toLower();
    if (obj.contains("from_glob") && !readStrictString(obj, "from_glob", &r.fromGlob, error)) return false;
    if (obj.contains("through_glob") && !readStrictString(obj, "through_glob", &r.throughGlob, error)) return false;
    if (obj.contains("to_glob") && !readStrictString(obj, "to_glob", &r.toGlob, error)) return false;
    if (obj.contains("launch_clock_glob") && !readStrictString(obj, "launch_clock_glob", &r.launchClockGlob, error)) return false;
    if (obj.contains("capture_clock_glob") && !readStrictString(obj, "capture_clock_glob", &r.captureClockGlob, error)) return false;
    if (obj.contains("cross_domain_only") && !readStrictBool(obj, "cross_domain_only", &r.crossDomainOnly, error)) return false;
    if (obj.contains("failing_only") && !readStrictBool(obj, "failing_only", &r.failingOnly, error)) return false;
    if (obj.contains("min_slack_ns")) {
        double v = 0.0;
        if (!readStrictDouble(obj, "min_slack_ns", &v, error)) return false;
        r.minSlackNs = v;
    }
    if (obj.contains("max_slack_ns")) {
        double v = 0.0;
        if (!readStrictDouble(obj, "max_slack_ns", &v, error)) return false;
        r.maxSlackNs = v;
    }
    if (obj.contains("min_levels")) {
        int v = 0;
        if (!readStrictInt(obj, "min_levels", &v, error)) return false;
        r.minLevels = v;
    }
    if (obj.contains("max_levels")) {
        int v = 0;
        if (!readStrictInt(obj, "max_levels", &v, error)) return false;
        r.maxLevels = v;
    }
    if (!r.validate(error)) return false;
    *out = std::move(r);
    return true;
}

bool PathCategoryRule::operator==(const PathCategoryRule& other) const {
    return name == other.name &&
           priority == other.priority &&
           enabled == other.enabled &&
           color == other.color &&
           kind == other.kind &&
           fromGlob == other.fromGlob &&
           throughGlob == other.throughGlob &&
           toGlob == other.toGlob &&
           launchClockGlob == other.launchClockGlob &&
           captureClockGlob == other.captureClockGlob &&
           crossDomainOnly == other.crossDomainOnly &&
           failingOnly == other.failingOnly &&
           doubleOptEqual(minSlackNs, other.minSlackNs) &&
           doubleOptEqual(maxSlackNs, other.maxSlackNs) &&
           minLevels == other.minLevels &&
           maxLevels == other.maxLevels;
}

// ---- PathCategorySummary

QJsonObject PathCategorySummary::toJson() const {
    QJsonArray eps;
    for (const QString& ep : topEndpoints) eps.append(ep);
    QJsonArray idxs;
    for (int i : pathIndices) idxs.append(i);
    QJsonObject obj{
        {"name", name},
        {"color", color},
        {"rule", ruleSummary},
        {"enabled", enabled},
        {"is_fallback", isFallback},
        {"count", count},
        {"failing_count", failingCount},
        {"has_slack", hasSlack},
        {"worst_slack_ns", hasSlack ? worstSlackNs : 0.0},
        {"tns_ns", tnsNs},
        {"top_endpoints", eps},
        {"path_indices", idxs},
    };
    return obj;
}

// ---- Default presets, validation, classification

QList<PathCategoryRule> defaultPathCategories(const Theme& theme) {
    const QColor setupCol = theme.fail;
    const QColor holdCol = mixColors(theme.fail, theme.warn, 0.52);
    const QColor xdomCol = theme.warn;
    const QColor reg2regCol = theme.via;
    const QColor in2regCol = theme.pass;
    const QColor reg2outCol = shiftHue(theme.via, 42);
    const QColor feedCol = shiftHue(theme.via, 105);
    const QColor uncatCol = theme.muted;

    PathCategoryRule violSetup;
    violSetup.name = "Violating Setup";
    violSetup.priority = 10;
    violSetup.color = setupCol.name();
    violSetup.kind = "setup";
    violSetup.failingOnly = true;

    PathCategoryRule violHold;
    violHold.name = "Violating Hold";
    violHold.priority = 20;
    violHold.color = holdCol.name();
    violHold.kind = "hold";
    violHold.failingOnly = true;

    PathCategoryRule xdom;
    xdom.name = "Cross-Domain";
    xdom.priority = 30;
    xdom.color = xdomCol.name();
    xdom.crossDomainOnly = true;

    // Leading '!' negates a non-empty anchored wildcard: ports have no '/', instance pins do.
    PathCategoryRule reg2reg;
    reg2reg.name = "Reg-to-Reg";
    reg2reg.priority = 40;
    reg2reg.color = reg2regCol.name();
    reg2reg.fromGlob = "*/*";
    reg2reg.toGlob = "*/*";

    PathCategoryRule in2reg;
    in2reg.name = "Input-to-Reg";
    in2reg.priority = 50;
    in2reg.color = in2regCol.name();
    in2reg.fromGlob = "!*/*";
    in2reg.toGlob = "*/*";

    PathCategoryRule reg2out;
    reg2out.name = "Reg-to-Output";
    reg2out.priority = 60;
    reg2out.color = reg2outCol.name();
    reg2out.fromGlob = "*/*";
    reg2out.toGlob = "!*/*";

    PathCategoryRule feedthrough;
    feedthrough.name = "Feedthrough";
    feedthrough.priority = 70;
    feedthrough.color = feedCol.name();
    feedthrough.fromGlob = "!*/*";
    feedthrough.toGlob = "!*/*";

    PathCategoryRule uncat;
    uncat.name = "Uncategorized";
    uncat.priority = 1000;
    uncat.color = uncatCol.name();

    return {violSetup, violHold, xdom, reg2reg, in2reg, reg2out, feedthrough, uncat};
}

bool validatePathCategoryRules(const QList<PathCategoryRule>& rules, QString* error) {
    QSet<QString> seenNames;
    for (const PathCategoryRule& rule : rules) {
        if (!rule.validate(error)) return false;
        const QString key = rule.name.trimmed().toLower();
        if (seenNames.contains(key)) {
            if (error) *error = QString("Duplicate category rule name '%1'. Every rule must have a unique name.").arg(rule.name.trimmed());
            return false;
        }
        seenNames.insert(key);
    }
    return true;
}

PathCategorizationResult categorizePaths(const QList<TimingPath>& paths,
                                         const QList<PathCategoryRule>& rules,
                                         bool multiTag,
                                         int maxTopEndpoints,
                                         QString* error,
                                         bool* ok) {
    if (ok) *ok = false;
    if (error) error->clear();

    if (maxTopEndpoints < 0) {
        if (error) *error = "maxTopEndpoints must be 0 or greater.";
        return {};
    }
    if (!validatePathCategoryRules(rules, error)) return {};
    for (int i = 0; i < paths.size(); ++i) {
        if (!std::isfinite(paths[i].slackNs)) {
            const QString id = paths[i].id.isEmpty() ? paths[i].endpoint : paths[i].id;
            if (error) *error = QString("Timing path '%1' has a non-finite slack value.").arg(id);
            return {};
        }
    }

    // Build deterministic evaluation order: (priority ascending, original index ascending).
    QList<int> order;
    order.reserve(rules.size());
    for (int i = 0; i < rules.size(); ++i) order.append(i);
    std::stable_sort(order.begin(), order.end(), [&rules](int a, int b) {
        return rules[a].priority < rules[b].priority;
    });

    QList<CompiledRule> compiled;
    compiled.reserve(order.size());
    for (int idx : order) {
        CompiledRule c;
        if (!compileRule(rules[idx], idx, &c, error)) return {};
        compiled.append(std::move(c));
    }

    const Theme& theme = Theme::current();
    PathCategorizationResult result;
    result.totalPaths = (int)paths.size();
    result.pathCategories.resize(paths.size());
    result.summaries.reserve(order.size() + 1);
    for (int idx : order) {
        const PathCategoryRule& r = rules[idx];
        PathCategorySummary s;
        s.name = r.name.trimmed();
        s.color = r.displayColor(theme).name();
        s.ruleSummary = r.ruleSummary();
        s.enabled = r.enabled;
        s.isFallback = false;
        result.summaries.append(std::move(s));
    }

    PathCategorySummary synthetic;
    synthetic.isFallback = true;
    synthetic.color = theme.muted.name();
    synthetic.ruleSummary = "unmatched paths";
    synthetic.enabled = true;

    for (int pi = 0; pi < paths.size(); ++pi) {
        const TimingPath& path = paths[pi];
        bool matchedAny = false;
        if (!multiTag) {
            for (int si = 0; si < compiled.size(); ++si) {
                const PathCategoryRule& rule = rules[compiled[si].ruleIndex];
                if (!rule.enabled) continue;
                if (matchesCompiled(rule, compiled[si], path)) {
                    result.summaries[si].pathIndices.append(pi);
                    result.pathCategories[pi].append(result.summaries[si].name);
                    matchedAny = true;
                    break;
                }
            }
        } else {
            // In multi-tag mode, apply all matching non-catch-all rules first; catch-all rules apply only if none matched.
            for (int si = 0; si < compiled.size(); ++si) {
                if (compiled[si].catchAll) continue;
                const PathCategoryRule& rule = rules[compiled[si].ruleIndex];
                if (!rule.enabled) continue;
                if (matchesCompiled(rule, compiled[si], path)) {
                    result.summaries[si].pathIndices.append(pi);
                    result.pathCategories[pi].append(result.summaries[si].name);
                    matchedAny = true;
                }
            }
            if (!matchedAny) {
                for (int si = 0; si < compiled.size(); ++si) {
                    if (!compiled[si].catchAll) continue;
                    const PathCategoryRule& rule = rules[compiled[si].ruleIndex];
                    if (!rule.enabled) continue;
                    result.summaries[si].pathIndices.append(pi);
                    result.pathCategories[pi].append(result.summaries[si].name);
                    matchedAny = true;
                }
            }
        }
        if (!matchedAny) {
            synthetic.pathIndices.append(pi);
            ++result.uncategorizedCount;
        }
    }

    for (PathCategorySummary& s : result.summaries) {
        populateSummaryStats(&s, paths, maxTopEndpoints);
    }
    if (!synthetic.pathIndices.isEmpty()) {
        synthetic.name = uniqueFallbackName(result.summaries);
        populateSummaryStats(&synthetic, paths, maxTopEndpoints);
        for (int pi : synthetic.pathIndices) {
            result.pathCategories[pi].append(synthetic.name);
        }
        result.summaries.append(std::move(synthetic));
    }

    if (ok) *ok = true;
    return result;
}

// ---- PathCategoryStore

PathCategoryStore::PathCategoryStore(QList<PathCategoryRule> rules, bool multiTag)
    : multiTag_(multiTag) {
    QString err;
    if (validatePathCategoryRules(rules, &err)) {
        rules_ = std::move(rules);
        sortByPriority();
    }
}

int PathCategoryStore::indexOf(const QString& name) const {
    const QString key = name.trimmed().toLower();
    if (key.isEmpty()) return -1;
    for (int i = 0; i < rules_.size(); ++i) {
        if (rules_[i].name.trimmed().toLower() == key) return i;
    }
    return -1;
}

const PathCategoryRule* PathCategoryStore::find(const QString& name) const {
    const int idx = indexOf(name);
    return idx >= 0 ? &rules_[idx] : nullptr;
}

void PathCategoryStore::sortByPriority() {
    std::stable_sort(rules_.begin(), rules_.end(), [](const PathCategoryRule& a, const PathCategoryRule& b) {
        return a.priority < b.priority;
    });
}

void PathCategoryStore::normalizePriorities() {
    for (int i = 0; i < rules_.size(); ++i) {
        rules_[i].priority = (i + 1) * 10;
    }
}

bool PathCategoryStore::replaceAll(const QList<PathCategoryRule>& rules, QString* error) {
    if (!validatePathCategoryRules(rules, error)) return false;
    QList<PathCategoryRule> copy;
    copy.reserve(rules.size());
    for (PathCategoryRule r : rules) {
        r.name = r.name.trimmed();
        r.color = r.color.trimmed();
        r.kind = r.kind.trimmed().toLower();
        copy.append(std::move(r));
    }
    rules_ = std::move(copy);
    sortByPriority();
    return true;
}

bool PathCategoryStore::addRule(const PathCategoryRule& rule, QString* error) {
    if (!rule.validate(error)) return false;
    if (indexOf(rule.name) >= 0) {
        if (error) *error = QString("Category rule '%1' already exists. Choose a different name.").arg(rule.name.trimmed());
        return false;
    }
    PathCategoryRule clean = rule;
    clean.name = clean.name.trimmed();
    clean.color = clean.color.trimmed();
    clean.kind = clean.kind.trimmed().toLower();
    rules_.append(std::move(clean));
    sortByPriority();
    return true;
}

bool PathCategoryStore::updateRule(const QString& existingName, const PathCategoryRule& updated, QString* error) {
    const int idx = indexOf(existingName);
    if (idx < 0) {
        if (error) *error = QString("Category rule '%1' was not found.").arg(existingName);
        return false;
    }
    if (!updated.validate(error)) return false;
    const int clash = indexOf(updated.name);
    if (clash >= 0 && clash != idx) {
        if (error) *error = QString("Category rule '%1' already exists. Choose a different name.").arg(updated.name.trimmed());
        return false;
    }
    PathCategoryRule clean = updated;
    clean.name = clean.name.trimmed();
    clean.color = clean.color.trimmed();
    clean.kind = clean.kind.trimmed().toLower();
    rules_[idx] = std::move(clean);
    sortByPriority();
    return true;
}

bool PathCategoryStore::removeRule(const QString& name, QString* error) {
    const int idx = indexOf(name);
    if (idx < 0) {
        if (error) *error = QString("Category rule '%1' was not found.").arg(name);
        return false;
    }
    rules_.removeAt(idx);
    return true;
}

bool PathCategoryStore::setRuleEnabled(const QString& name, bool enabled, QString* error) {
    const int idx = indexOf(name);
    if (idx < 0) {
        if (error) *error = QString("Category rule '%1' was not found.").arg(name);
        return false;
    }
    rules_[idx].enabled = enabled;
    return true;
}

bool PathCategoryStore::moveRule(const QString& name, int delta, QString* error) {
    const int idx = indexOf(name);
    if (idx < 0) {
        if (error) *error = QString("Category rule '%1' was not found.").arg(name);
        return false;
    }
    if (delta == 0) return true;
    const int target = idx + (delta < 0 ? -1 : 1);
    if (target < 0) {
        if (error) *error = QString("Category rule '%1' is already first.").arg(rules_[idx].name);
        return false;
    }
    if (target >= rules_.size()) {
        if (error) *error = QString("Category rule '%1' is already last.").arg(rules_[idx].name);
        return false;
    }
    rules_.swapItemsAt(idx, target);
    normalizePriorities();
    return true;
}

void PathCategoryStore::loadDefaults(const Theme& theme) {
    rules_ = defaultPathCategories(theme);
    sortByPriority();
}

PathCategorizationResult PathCategoryStore::categorize(const QList<TimingPath>& paths,
                                                       int maxTopEndpoints,
                                                       QString* error,
                                                       bool* ok) const {
    return categorizePaths(paths, rules_, multiTag_, maxTopEndpoints, error, ok);
}

QJsonObject PathCategoryStore::toJson() const {
    QJsonArray arr;
    for (const PathCategoryRule& r : rules_) arr.append(r.toJson());
    return {
        {"version", kPathCategorySchemaVersion},
        {"multi_tag", multiTag_},
        {"rules", arr},
    };
}

bool PathCategoryStore::fromJson(const QJsonObject& obj, QString* error) {
    static const QSet<QString> kTopKeys{"version", "multi_tag", "rules"};
    for (auto it = obj.constBegin(); it != obj.constEnd(); ++it) {
        if (!kTopKeys.contains(it.key())) {
            if (error) *error = QString("Unknown path category preset field '%1'.").arg(it.key());
            return false;
        }
    }
    if (!obj.contains("version")) {
        if (error) *error = "Path category preset is missing required field 'version'.";
        return false;
    }
    int version = 0;
    if (!readStrictInt(obj, "version", &version, error)) return false;
    if (version != kPathCategorySchemaVersion) {
        if (error) *error = QString("Unsupported path category preset version %1. Expected version %2.")
                                .arg(version).arg(kPathCategorySchemaVersion);
        return false;
    }
    bool multi = false;
    if (obj.contains("multi_tag") && !readStrictBool(obj, "multi_tag", &multi, error)) return false;
    if (!obj.contains("rules") || !obj.value("rules").isArray()) {
        if (error) *error = "Path category preset field 'rules' must be a JSON array.";
        return false;
    }
    const QJsonArray arr = obj.value("rules").toArray();
    QList<PathCategoryRule> parsed;
    parsed.reserve(arr.size());
    for (int i = 0; i < arr.size(); ++i) {
        if (!arr[i].isObject()) {
            if (error) *error = QString("Category rule entry %1 must be a JSON object.").arg(i);
            return false;
        }
        PathCategoryRule rule;
        if (!PathCategoryRule::fromJson(arr[i].toObject(), &rule, error)) return false;
        parsed.append(std::move(rule));
    }
    if (!validatePathCategoryRules(parsed, error)) return false;
    rules_ = std::move(parsed);
    sortByPriority();
    multiTag_ = multi;
    return true;
}

bool PathCategoryStore::saveToFile(const QString& filePath, QString* error) const {
    const QString clean = filePath.trimmed();
    if (clean.isEmpty()) {
        if (error) *error = "Preset file path cannot be blank.";
        return false;
    }
    if (!validatePathCategoryRules(rules_, error)) return false;
    const QByteArray payload = QJsonDocument(toJson()).toJson(QJsonDocument::Indented);
    QSaveFile out(clean);
    if (!out.open(QIODevice::WriteOnly)) {
        if (error) *error = QString("Could not open '%1' for writing: %2.").arg(clean, out.errorString());
        return false;
    }
    if (out.write(payload) != payload.size()) {
        const QString why = out.errorString();
        out.cancelWriting();
        if (error) *error = QString("Could not write preset '%1': %2.").arg(clean, why);
        return false;
    }
    if (!out.commit()) {
        if (error) *error = QString("Could not save preset '%1': %2.").arg(clean, out.errorString());
        return false;
    }
    return true;
}

bool PathCategoryStore::loadFromFile(const QString& filePath, QString* error) {
    const QString clean = filePath.trimmed();
    if (clean.isEmpty()) {
        if (error) *error = "Preset file path cannot be blank.";
        return false;
    }
    if (QFileInfo(clean).isDir()) {
        if (error) *error = QString("Preset path '%1' is a directory, not a file.").arg(clean);
        return false;
    }
    QFile in(clean);
    if (!in.open(QIODevice::ReadOnly)) {
        if (error) *error = QString("Could not open preset '%1': %2.").arg(clean, in.errorString());
        return false;
    }
    const QByteArray data = in.readAll();
    QJsonParseError pe;
    const QJsonDocument doc = QJsonDocument::fromJson(data, &pe);
    if (pe.error != QJsonParseError::NoError || !doc.isObject()) {
        const QString reason = pe.error != QJsonParseError::NoError ? pe.errorString() : "root value must be a JSON object";
        if (error) *error = QString("Invalid JSON in preset '%1': %2.").arg(clean, reason);
        return false;
    }
    PathCategoryStore temp;
    if (!temp.fromJson(doc.object(), error)) return false;
    *this = std::move(temp);
    return true;
}

// ---- PathCategoriesPanel

PathCategoriesPanel::PathCategoriesPanel(QWidget* parent) : QWidget(parent) {
    setAccessibleName("Path categories");
    store_.loadDefaults(Theme::current());

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(4, 4, 4, 4);
    root->setSpacing(4);

    // Toolbar
    auto* bar = new QHBoxLayout;
    bar->setContentsMargins(0, 0, 0, 0);
    bar->setSpacing(4);

    addBtn_ = makeApiButton("Add", "timing_category_add", "Add category rule", "Add a custom timing path category rule.");
    editBtn_ = makeApiButton("Edit", "timing_category_edit", "Edit category rule", "Edit the selected category rule.");
    deleteBtn_ = makeApiButton("Delete", "timing_category_delete", "Delete category rule", "Delete the selected category rule.");
    moveUpBtn_ = makeApiButton("Up", "timing_category_move", "Move rule up", "Give the selected rule higher priority.");
    moveDownBtn_ = makeApiButton("Down", "timing_category_move", "Move rule down", "Give the selected rule lower priority.");
    toggleBtn_ = makeApiButton("Disable", "timing_category_toggle", "Toggle category rule", "Enable or disable the selected rule.");
    defaultsBtn_ = makeApiButton("Defaults", "timing_category_defaults", "Load default categories", "Reset rules to the built-in starter categories.");

    multiTagCheck_ = new QCheckBox("Multi-tag");
    multiTagCheck_->setProperty("api", "timing_category_mode");
    multiTagCheck_->setAccessibleName("Multi-tag mode");
    multiTagCheck_->setToolTip("When enabled, each path joins every matching rule instead of stopping at the first match.");

    for (QWidget* w : {static_cast<QWidget*>(addBtn_), static_cast<QWidget*>(editBtn_), static_cast<QWidget*>(deleteBtn_),
                       static_cast<QWidget*>(moveUpBtn_), static_cast<QWidget*>(moveDownBtn_),
                       static_cast<QWidget*>(toggleBtn_), static_cast<QWidget*>(defaultsBtn_)}) {
        bar->addWidget(w);
    }
    bar->addStretch(1);
    bar->addWidget(multiTagCheck_);
    root->addLayout(bar);

    errorLabel_ = new QLabel;
    errorLabel_->setProperty("role", "error");
    errorLabel_->setWordWrap(true);
    errorLabel_->hide();
    root->addWidget(errorLabel_);

    table_ = new QTableWidget(0, 6);
    table_->setAccessibleName("Path categories table");
    table_->setHorizontalHeaderLabels({"Category", "Count", "Failing", "WNS", "TNS", "Rule"});
    table_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    table_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    table_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    table_->horizontalHeader()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    table_->horizontalHeader()->setSectionResizeMode(4, QHeaderView::ResizeToContents);
    table_->horizontalHeader()->setStretchLastSection(true);
    table_->verticalHeader()->hide();
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::SingleSelection);
    table_->setAlternatingRowColors(true);
    table_->setIconSize(QSize(12, 12));
    root->addWidget(table_, 1);

    // Inline rule editor (hidden until Add or Edit)
    editor_ = new QWidget;
    editor_->setAccessibleName("Category rule editor");
    auto* grid = new QGridLayout(editor_);
    grid->setContentsMargins(0, 4, 0, 0);
    grid->setSpacing(4);

    nameEdit_ = new QLineEdit;
    nameEdit_->setPlaceholderText("Category name");
    nameEdit_->setAccessibleName("Rule name");

    prioritySpin_ = new QSpinBox;
    prioritySpin_->setRange(-100000, 100000);
    prioritySpin_->setValue(50);
    prioritySpin_->setAccessibleName("Rule priority");

    colorEdit_ = new QLineEdit;
    colorEdit_->setPlaceholderText("#4fb6c8 (optional)");
    colorEdit_->setAccessibleName("Rule colour");

    kindCombo_ = new QComboBox;
    kindCombo_->addItems({"any", "setup", "hold"});
    kindCombo_->setAccessibleName("Rule check kind");

    fromEdit_ = new QLineEdit;
    fromEdit_->setPlaceholderText("from glob (*, ?, !)");
    fromEdit_->setAccessibleName("From glob");

    throughEdit_ = new QLineEdit;
    throughEdit_->setPlaceholderText("through glob");
    throughEdit_->setAccessibleName("Through glob");

    toEdit_ = new QLineEdit;
    toEdit_->setPlaceholderText("to glob (*, ?, !)");
    toEdit_->setAccessibleName("To glob");

    launchClockEdit_ = new QLineEdit;
    launchClockEdit_->setPlaceholderText("launch clock glob");
    launchClockEdit_->setAccessibleName("Launch clock glob");

    captureClockEdit_ = new QLineEdit;
    captureClockEdit_->setPlaceholderText("capture clock glob");
    captureClockEdit_->setAccessibleName("Capture clock glob");

    crossDomainCheck_ = new QCheckBox("Cross-domain only");
    crossDomainCheck_->setAccessibleName("Cross-domain only");

    failingOnlyCheck_ = new QCheckBox("Failing only (< 0 ns)");
    failingOnlyCheck_->setAccessibleName("Failing only");

    minSlackEdit_ = new QLineEdit;
    minSlackEdit_->setPlaceholderText("min ns");
    minSlackEdit_->setAccessibleName("Min slack ns");

    maxSlackEdit_ = new QLineEdit;
    maxSlackEdit_->setPlaceholderText("max ns");
    maxSlackEdit_->setAccessibleName("Max slack ns");

    minLevelsEdit_ = new QLineEdit;
    minLevelsEdit_->setPlaceholderText("min levels");
    minLevelsEdit_->setAccessibleName("Min logic levels");

    maxLevelsEdit_ = new QLineEdit;
    maxLevelsEdit_->setPlaceholderText("max levels");
    maxLevelsEdit_->setAccessibleName("Max logic levels");

    saveRuleBtn_ = makeApiButton("Save rule", "timing_category_save", "Save category rule");
    cancelRuleBtn_ = makeApiButton("Cancel", "timing_category_edit", "Cancel rule edit");

    grid->addWidget(new QLabel("Name"), 0, 0);
    grid->addWidget(nameEdit_, 0, 1);
    grid->addWidget(new QLabel("Priority"), 0, 2);
    grid->addWidget(prioritySpin_, 0, 3);
    grid->addWidget(new QLabel("Colour"), 0, 4);
    grid->addWidget(colorEdit_, 0, 5);

    grid->addWidget(new QLabel("Kind"), 1, 0);
    grid->addWidget(kindCombo_, 1, 1);
    grid->addWidget(crossDomainCheck_, 1, 2, 1, 2);
    grid->addWidget(failingOnlyCheck_, 1, 4, 1, 2);

    grid->addWidget(new QLabel("From"), 2, 0);
    grid->addWidget(fromEdit_, 2, 1);
    grid->addWidget(new QLabel("Through"), 2, 2);
    grid->addWidget(throughEdit_, 2, 3);
    grid->addWidget(new QLabel("To"), 2, 4);
    grid->addWidget(toEdit_, 2, 5);

    grid->addWidget(new QLabel("Launch clk"), 3, 0);
    grid->addWidget(launchClockEdit_, 3, 1);
    grid->addWidget(new QLabel("Capture clk"), 3, 2);
    grid->addWidget(captureClockEdit_, 3, 3);
    auto* slackRow = new QHBoxLayout;
    slackRow->setContentsMargins(0, 0, 0, 0);
    slackRow->addWidget(minSlackEdit_);
    slackRow->addWidget(maxSlackEdit_);
    grid->addWidget(new QLabel("Slack ns"), 3, 4);
    grid->addLayout(slackRow, 3, 5);

    auto* levelsRow = new QHBoxLayout;
    levelsRow->setContentsMargins(0, 0, 0, 0);
    levelsRow->addWidget(minLevelsEdit_);
    levelsRow->addWidget(maxLevelsEdit_);
    grid->addWidget(new QLabel("Levels"), 4, 0);
    grid->addLayout(levelsRow, 4, 1);

    auto* editBtns = new QHBoxLayout;
    editBtns->addStretch(1);
    editBtns->addWidget(saveRuleBtn_);
    editBtns->addWidget(cancelRuleBtn_);
    grid->addLayout(editBtns, 4, 2, 1, 4);

    editor_->hide();
    root->addWidget(editor_);

    connect(addBtn_, &QPushButton::clicked, this, [this] { openAddEditor(); });
    connect(editBtn_, &QPushButton::clicked, this, [this] { openEditEditor(); });
    connect(deleteBtn_, &QPushButton::clicked, this, [this] { deleteSelectedRule(); });
    connect(moveUpBtn_, &QPushButton::clicked, this, [this] { moveSelectedRule(-1); });
    connect(moveDownBtn_, &QPushButton::clicked, this, [this] { moveSelectedRule(1); });
    connect(toggleBtn_, &QPushButton::clicked, this, [this] { toggleSelectedRule(); });
    connect(defaultsBtn_, &QPushButton::clicked, this, [this] { loadDefaultRules(); });
    connect(saveRuleBtn_, &QPushButton::clicked, this, [this] { commitEditor(); });
    connect(cancelRuleBtn_, &QPushButton::clicked, this, [this] { closeEditor(); });
    connect(multiTagCheck_, &QCheckBox::toggled, this, [this](bool on) {
        if (!quiet_) setMultiTag(on);
    });
    connect(table_, &QTableWidget::currentCellChanged, this, [this](int row) {
        if (!quiet_ && row >= 0) {
            updateActionStates();
            emitCurrentSelection();
        }
    });
    connect(table_, &QTableWidget::cellClicked, this, [this](int row) {
        if (!quiet_ && row >= 0) {
            updateActionStates();
            emitCurrentSelection();
        }
    });
    connect(static_cast<ThemeNotifier*>(Theme::notifier()), &ThemeNotifier::changed, this, [this] {
        refreshTable(selectedCategory());
        update();
    });

    refreshTable();
}

void PathCategoriesPanel::setPaths(const QList<TimingPath>& paths) {
    paths_ = paths;
    refreshTable(selectedCategory());
}

bool PathCategoriesPanel::setRules(const QList<PathCategoryRule>& rules, QString* error) {
    QString err;
    if (!store_.replaceAll(rules, &err)) {
        if (error) *error = err;
        showError(err);
        emit validationError(err);
        return false;
    }
    clearError();
    refreshTable(selectedCategory());
    emit rulesChanged();
    return true;
}

void PathCategoriesPanel::loadDefaultRules() {
    store_.loadDefaults(Theme::current());
    closeEditor();
    clearError();
    refreshTable();
    emit rulesChanged();
}

void PathCategoriesPanel::setMultiTag(bool on) {
    store_.setMultiTag(on);
    quiet_ = true;
    multiTagCheck_->setChecked(on);
    quiet_ = false;
    refreshTable(selectedCategory());
    emit rulesChanged();
}

bool PathCategoriesPanel::savePreset(const QString& filePath, QString* error) const {
    return store_.saveToFile(filePath, error);
}

bool PathCategoriesPanel::loadPreset(const QString& filePath, QString* error) {
    QString err;
    if (!store_.loadFromFile(filePath, &err)) {
        if (error) *error = err;
        showError(err);
        emit validationError(err);
        return false;
    }
    quiet_ = true;
    multiTagCheck_->setChecked(store_.multiTag());
    quiet_ = false;
    closeEditor();
    clearError();
    refreshTable();
    emit rulesChanged();
    return true;
}

bool PathCategoriesPanel::selectCategory(const QString& name) {
    const QString key = name.trimmed().toLower();
    for (int i = 0; i < table_->rowCount(); ++i) {
        const QTableWidgetItem* item = table_->item(i, 0);
        if (item && item->text().trimmed().toLower() == key) {
            quiet_ = true;
            table_->selectRow(i);
            table_->setCurrentCell(i, 0);
            quiet_ = false;
            updateActionStates();
            emitCurrentSelection();
            return true;
        }
    }
    return false;
}

QString PathCategoriesPanel::selectedCategory() const {
    const int row = table_->currentRow();
    if (row < 0 || row >= table_->rowCount()) return {};
    const QTableWidgetItem* item = table_->item(row, 0);
    return item ? item->text() : QString();
}

QList<TimingPath> PathCategoriesPanel::pathsInCategory(const QString& name) const {
    const QString key = name.trimmed().toLower();
    QList<TimingPath> out;
    for (const PathCategorySummary& s : result_.summaries) {
        if (s.name.trimmed().toLower() == key) {
            out.reserve(s.pathIndices.size());
            for (int idx : s.pathIndices) {
                if (idx >= 0 && idx < paths_.size()) out.append(paths_[idx]);
            }
            return out;
        }
    }
    return out;
}

void PathCategoriesPanel::openAddEditor() {
    editingName_.clear();
    nameEdit_->clear();
    prioritySpin_->setValue((store_.count() + 1) * 10);
    colorEdit_->clear();
    kindCombo_->setCurrentIndex(0);
    fromEdit_->clear();
    throughEdit_->clear();
    toEdit_->clear();
    launchClockEdit_->clear();
    captureClockEdit_->clear();
    crossDomainCheck_->setChecked(false);
    failingOnlyCheck_->setChecked(false);
    minSlackEdit_->clear();
    maxSlackEdit_->clear();
    minLevelsEdit_->clear();
    maxLevelsEdit_->clear();
    clearError();
    editor_->show();
    nameEdit_->setFocus();
}

void PathCategoriesPanel::openEditEditor() {
    const QString sel = selectedCategory();
    const PathCategoryRule* r = store_.find(sel);
    if (!r) {
        showError("Select a configurable category rule to edit.");
        return;
    }
    editingName_ = r->name;
    nameEdit_->setText(r->name);
    prioritySpin_->setValue(r->priority);
    colorEdit_->setText(r->color);
    const QString k = r->kind.trimmed().toLower();
    kindCombo_->setCurrentIndex(k == "setup" ? 1 : (k == "hold" ? 2 : 0));
    fromEdit_->setText(r->fromGlob);
    throughEdit_->setText(r->throughGlob);
    toEdit_->setText(r->toGlob);
    launchClockEdit_->setText(r->launchClockGlob);
    captureClockEdit_->setText(r->captureClockGlob);
    crossDomainCheck_->setChecked(r->crossDomainOnly);
    failingOnlyCheck_->setChecked(r->failingOnly);
    minSlackEdit_->setText(r->minSlackNs.has_value() ? QString::number(*r->minSlackNs, 'g', 10) : QString());
    maxSlackEdit_->setText(r->maxSlackNs.has_value() ? QString::number(*r->maxSlackNs, 'g', 10) : QString());
    minLevelsEdit_->setText(r->minLevels.has_value() ? QString::number(*r->minLevels) : QString());
    maxLevelsEdit_->setText(r->maxLevels.has_value() ? QString::number(*r->maxLevels) : QString());
    clearError();
    editor_->show();
    nameEdit_->setFocus();
}

void PathCategoriesPanel::closeEditor() {
    editingName_.clear();
    editor_->hide();
}

bool PathCategoriesPanel::readEditorRule(PathCategoryRule* out, QString* error) const {
    PathCategoryRule r;
    r.name = nameEdit_->text().trimmed();
    r.priority = prioritySpin_->value();
    r.color = colorEdit_->text().trimmed();
    r.kind = kindCombo_->currentIndex() == 0 ? QString() : kindCombo_->currentText().toLower();
    r.fromGlob = fromEdit_->text().trimmed();
    r.throughGlob = throughEdit_->text().trimmed();
    r.toGlob = toEdit_->text().trimmed();
    r.launchClockGlob = launchClockEdit_->text().trimmed();
    r.captureClockGlob = captureClockEdit_->text().trimmed();
    r.crossDomainOnly = crossDomainCheck_->isChecked();
    r.failingOnly = failingOnlyCheck_->isChecked();
    if (const PathCategoryRule* existing = editingName_.isEmpty() ? nullptr : store_.find(editingName_)) {
        r.enabled = existing->enabled;
    }
    if (!parseOptionalDouble(minSlackEdit_->text(), "Min slack ns", &r.minSlackNs, error) ||
        !parseOptionalDouble(maxSlackEdit_->text(), "Max slack ns", &r.maxSlackNs, error) ||
        !parseOptionalInt(minLevelsEdit_->text(), "Min logic levels", &r.minLevels, error) ||
        !parseOptionalInt(maxLevelsEdit_->text(), "Max logic levels", &r.maxLevels, error)) {
        return false;
    }
    if (!r.validate(error)) return false;
    *out = std::move(r);
    return true;
}

bool PathCategoriesPanel::commitEditor() {
    PathCategoryRule rule;
    QString err;
    if (!readEditorRule(&rule, &err)) {
        showError(err);
        emit validationError(err);
        return false;
    }
    const bool ok = editingName_.isEmpty()
                        ? store_.addRule(rule, &err)
                        : store_.updateRule(editingName_, rule, &err);
    if (!ok) {
        showError(err);
        emit validationError(err);
        return false;
    }
    const QString keep = rule.name;
    closeEditor();
    clearError();
    refreshTable(keep);
    emit rulesChanged();
    return true;
}

void PathCategoriesPanel::deleteSelectedRule() {
    const QString sel = selectedCategory();
    QString err;
    if (!store_.removeRule(sel, &err)) {
        showError(err);
        emit validationError(err);
        return;
    }
    if (editingName_.compare(sel, Qt::CaseInsensitive) == 0) closeEditor();
    clearError();
    refreshTable();
    emit rulesChanged();
}

void PathCategoriesPanel::moveSelectedRule(int delta) {
    const QString sel = selectedCategory();
    QString err;
    if (!store_.moveRule(sel, delta, &err)) {
        showError(err);
        emit validationError(err);
        return;
    }
    clearError();
    refreshTable(sel);
    emit rulesChanged();
}

void PathCategoriesPanel::toggleSelectedRule() {
    const QString sel = selectedCategory();
    const PathCategoryRule* r = store_.find(sel);
    if (!r) {
        showError("Select a configurable category rule to enable or disable.");
        return;
    }
    QString err;
    if (!store_.setRuleEnabled(sel, !r->enabled, &err)) {
        showError(err);
        emit validationError(err);
        return;
    }
    clearError();
    refreshTable(sel);
    emit rulesChanged();
}

void PathCategoriesPanel::refreshTable(const QString& keepSelected) {
    QString err;
    bool ok = false;
    result_ = store_.categorize(paths_, 5, &err, &ok);
    if (!ok) {
        showError(err);
        emit validationError(err);
        quiet_ = true;
        table_->setRowCount(0);
        quiet_ = false;
        updateActionStates();
        return;
    }

    const Theme& theme = Theme::current();
    quiet_ = true;
    table_->setRowCount((int)result_.summaries.size());
    int selectRow = -1;
    for (int i = 0; i < result_.summaries.size(); ++i) {
        const PathCategorySummary& s = result_.summaries[i];
        const QColor swatchColor(s.color);

        auto* catItem = new QTableWidgetItem(makeSwatchIcon(swatchColor.isValid() ? swatchColor : theme.muted, s.enabled, theme), s.name);
        catItem->setData(Qt::UserRole, s.isFallback);
        if (!s.enabled) catItem->setForeground(theme.muted);

        auto* countItem = new QTableWidgetItem(QString::number(s.count));
        countItem->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        if (!s.enabled) countItem->setForeground(theme.muted);

        auto* failItem = new QTableWidgetItem(QString::number(s.failingCount));
        failItem->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        if (s.failingCount > 0) failItem->setForeground(theme.fail);
        else if (!s.enabled) failItem->setForeground(theme.muted);

        auto* wnsItem = new QTableWidgetItem(fmtSlackCell(s.hasSlack, s.worstSlackNs));
        wnsItem->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        if (s.hasSlack) wnsItem->setForeground(s.worstSlackNs < 0.0 ? theme.fail : theme.pass);
        else wnsItem->setForeground(theme.muted);

        auto* tnsItem = new QTableWidgetItem(QString::number(s.tnsNs, 'f', 3));
        tnsItem->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        if (s.tnsNs < 0.0) tnsItem->setForeground(theme.fail);
        else if (!s.enabled) tnsItem->setForeground(theme.muted);

        const QString ruleText = s.enabled ? s.ruleSummary : QString("%1 [off]").arg(s.ruleSummary);
        auto* ruleItem = new QTableWidgetItem(ruleText);
        if (!s.enabled) ruleItem->setForeground(theme.muted);
        const QString tip = s.topEndpoints.isEmpty()
                                ? ruleText
                                : QString("%1\nTop endpoints: %2").arg(ruleText, s.topEndpoints.join(", "));
        catItem->setToolTip(tip);
        ruleItem->setToolTip(tip);

        table_->setItem(i, 0, catItem);
        table_->setItem(i, 1, countItem);
        table_->setItem(i, 2, failItem);
        table_->setItem(i, 3, wnsItem);
        table_->setItem(i, 4, tnsItem);
        table_->setItem(i, 5, ruleItem);

        if (!keepSelected.isEmpty() && s.name.compare(keepSelected, Qt::CaseInsensitive) == 0) {
            selectRow = i;
        }
    }
    if (selectRow < 0 && table_->rowCount() > 0) selectRow = 0;
    if (selectRow >= 0) {
        table_->selectRow(selectRow);
        table_->setCurrentCell(selectRow, 0);
    }
    quiet_ = false;
    updateActionStates();
}

void PathCategoriesPanel::updateActionStates() {
    const QString sel = selectedCategory();
    const int idx = store_.indexOf(sel);
    const bool editable = idx >= 0;
    editBtn_->setEnabled(editable);
    deleteBtn_->setEnabled(editable);
    toggleBtn_->setEnabled(editable);
    moveUpBtn_->setEnabled(editable && idx > 0);
    moveDownBtn_->setEnabled(editable && idx + 1 < store_.count());
    if (editable) {
        toggleBtn_->setText(store_.rules()[idx].enabled ? "Disable" : "Enable");
    } else {
        toggleBtn_->setText("Disable");
    }
}

void PathCategoriesPanel::emitCurrentSelection() {
    const QString sel = selectedCategory();
    if (sel.isEmpty()) return;
    emit categorySelected(sel, pathsInCategory(sel));
}

void PathCategoriesPanel::showError(const QString& message) {
    errorLabel_->setText(message);
    errorLabel_->setVisible(!message.isEmpty());
}

void PathCategoriesPanel::clearError() {
    errorLabel_->clear();
    errorLabel_->hide();
}

QJsonObject PathCategoriesPanel::state() const {
    return {
        {"total_paths", (int)paths_.size()},
        {"rule_count", store_.count()},
        {"multi_tag", store_.multiTag()},
        {"selected_category", selectedCategory()},
        {"uncategorized_count", result_.uncategorizedCount},
        {"error", errorLabel_->isHidden() ? QString() : errorLabel_->text()},
    };
}

}  // namespace app
