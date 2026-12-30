#include "app/timing_diagram.h"

#include <QFont>
#include <QFontMetricsF>
#include <QHelpEvent>
#include <QLineF>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPolygonF>
#include <QSaveFile>
#include <QSet>
#include <QStringList>
#include <QToolTip>

#include <QJsonArray>

#include <algorithm>
#include <cmath>
#include <limits>
#include <set>
#include <vector>

namespace app {

namespace {

constexpr double kTimeEps = 1e-9;
constexpr int kMaxClockCycles = 500;

QString fmtNs(double value) {
    if (std::fabs(value) < 1e-12) return "0";
    return QString::number(value, 'g', 4);
}

QString fmtSignedNs(double value) {
    if (std::fabs(value) < 1e-12) return "+0";
    return (value > 0.0 ? "+" : "") + QString::number(value, 'g', 4);
}

QString escapeXml(const QString& text) {
    QString out;
    out.reserve(text.size() + 16);
    for (QChar ch : text) {
        if (ch == '&') out += "&amp;";
        else if (ch == '<') out += "&lt;";
        else if (ch == '>') out += "&gt;";
        else if (ch == '"') out += "&quot;";
        else if (ch == '\'') out += "&apos;";
        else out += ch;
    }
    return out;
}

QColor shiftHue(const QColor& base, int degrees) {
    int h = 0, s = 0, v = 0, a = 0;
    base.getHsv(&h, &s, &v, &a);
    if (h < 0) h = 0;
    h = (h + degrees) % 360;
    if (h < 0) h += 360;
    return QColor::fromHsv(h, std::max(s, 90), v, a);
}

QColor withAlpha(const QColor& c, int alpha) {
    QColor out = c;
    out.setAlpha(alpha);
    return out;
}

QString svgColor(const QColor& c) {
    return c.name(QColor::HexRgb);
}

QString svgOpacity(const QColor& c) {
    return QString::number(c.alphaF(), 'f', 3);
}

bool checkOnlyKeys(const QJsonObject& obj, const QSet<QString>& allowed, const QString& where, QString* error) {
    for (auto it = obj.constBegin(); it != obj.constEnd(); ++it) {
        if (!allowed.contains(it.key())) {
            if (error) *error = QString("Unknown key '%1' in %2.").arg(it.key(), where);
            return false;
        }
    }
    return true;
}

bool readFiniteNonNegDouble(const QJsonObject& obj,
                            const QString& key,
                            const QString& where,
                            double* out,
                            QString* error) {
    if (!obj.contains(key)) {
        if (error) *error = QString("Missing required field '%1' in %2.").arg(key, where);
        return false;
    }
    const QJsonValue v = obj.value(key);
    if (!v.isDouble()) {
        if (error) *error = QString("Field '%1' in %2 must be a number.").arg(key, where);
        return false;
    }
    const double d = v.toDouble();
    if (!std::isfinite(d) || d < 0.0) {
        if (error) *error = QString("Field '%1' in %2 must be a finite number >= 0.").arg(key, where);
        return false;
    }
    *out = d;
    return true;
}

bool isLogicToken(const QString& value) {
    const QString lower = value.trimmed().toLower();
    return lower == "0" || lower == "1" || lower == "x" || lower == "z";
}

bool isXValue(const QString& value) {
    const QString lower = value.trimmed().toLower();
    return lower == "x" || lower == "invalid";
}

bool isZValue(const QString& value) {
    return value.trimmed().toLower() == "z";
}

double niceTickStep(double rawStep) {
    const double safe = std::max(rawStep, 1e-9);
    const double ten = std::pow(10.0, std::floor(std::log10(safe)));
    for (double m : {1.0, 2.0, 5.0, 10.0}) {
        if (m * ten >= safe) return m * ten;
    }
    return 10.0 * ten;
}

QFont makeFont(int pixelSize, bool bold = false) {
    QFont f;
    f.setPixelSize(pixelSize);
    f.setBold(bold);
    return f;
}

QString formatArrowTooltip(const TimingArrow& a) {
    const double dt = a.toTimeNs - a.fromTimeNs;
    QString head = timingRoleLabel(a.role);
    if (a.pass.has_value()) head += *a.pass ? " (PASS)" : " (FAIL)";
    if (!a.label.trimmed().isEmpty()) head += ": " + a.label.trimmed();
    return QString("%1\n%2 @ %3 ns -> %4 @ %5 ns (delta %6 ns)")
        .arg(head, a.fromLane, fmtNs(a.fromTimeNs), a.toLane, fmtNs(a.toTimeNs), fmtSignedNs(dt));
}

QString formatRegionTooltip(const TimingRegion& r) {
    const double width = r.endNs - r.startNs;
    QString head = timingRoleLabel(r.role);
    if (!r.label.trimmed().isEmpty()) head += ": " + r.label.trimmed();
    return QString("%1\n%2: [%3, %4] ns (width %5 ns)")
        .arg(head, r.lane, fmtNs(r.startNs), fmtNs(r.endNs), fmtNs(width));
}

QString formatArrowDisplayLabel(const TimingArrow& a) {
    QString text = a.label.trimmed();
    if (text.isEmpty()) text = timingRoleLabel(a.role);
    if (a.pass.has_value()) {
        const QString tag = *a.pass ? "PASS" : "FAIL";
        if (!text.contains(tag, Qt::CaseInsensitive)) text += " [" + tag + "]";
    }
    return text;
}

// ---- Shared geometry layout engine (drives QPainter, SVG export, and hover hit-testing)

struct RegionGeom {
    int index = -1;
    QRectF rect;
    QColor color;
    QString label;
    QString tooltip;
    TimingRole role = TimingRole::Setup;
    bool zeroWidth = false;
};

struct ArrowGeom {
    int index = -1;
    QPointF startAnchor;
    QPointF endAnchor;
    QPointF shaftStart;
    QPointF shaftEnd;
    QRectF labelRect;
    QString label;
    QString tooltip;
    QColor color;
    TimingRole role = TimingRole::Delay;
    std::optional<bool> pass;
    bool doubleEnded = false;
    bool dashed = false;
    bool crossLane = false;
};

struct LaneGeom {
    int index = -1;
    QString name;
    QString kindText;
    double yTop = 0.0;
    double yWaveTop = 0.0;
    double yWaveMid = 0.0;
    double yWaveBot = 0.0;
    double yBottom = 0.0;
    QRectF labelRect;
};

struct LegendEntry {
    QString text;
    QColor color;
    bool dashed = false;
};

struct DiagramLayout {
    QSize size;
    QRectF plotRect;
    double durationNs = 1.0;
    double headerHeight = 0.0;
    QRectF titleRect;
    QRectF equationRect;
    QList<double> ticksNs;
    QList<LaneGeom> lanes;
    QList<RegionGeom> regions;
    QList<ArrowGeom> arrows;
    QList<LegendEntry> legend;
    double axisY = 0.0;
    double legendY = 0.0;

    double timeToX(double t) const {
        if (durationNs <= 0.0 || plotRect.width() <= 0.0) return plotRect.left();
        return plotRect.left() + (t / durationNs) * plotRect.width();
    }
};

double pointToSegmentDist(const QPointF& p, const QPointF& a, const QPointF& b) {
    const QPointF ab = b - a;
    const double len2 = ab.x() * ab.x() + ab.y() * ab.y();
    if (len2 <= 1e-9) return QLineF(p, a).length();
    const double t = std::clamp(((p.x() - a.x()) * ab.x() + (p.y() - a.y()) * ab.y()) / len2, 0.0, 1.0);
    const QPointF proj(a.x() + t * ab.x(), a.y() + t * ab.y());
    return QLineF(p, proj).length();
}

DiagramLayout computeLayout(const TimingDiagramSpec& spec, const QSize& size, const Theme& theme) {
    DiagramLayout lay;
    lay.size = size;
    lay.durationNs = std::max(spec.effectiveDurationNs(), 1e-6);

    const double pad = 14.0;
    const QFont titleFont = makeFont(13, true);
    const QFont eqFont = makeFont(11, false);
    const QFont nameFont = makeFont(11, true);
    const QFont labelFont = makeFont(10, false);
    const QFontMetricsF titleFm(titleFont);
    const QFontMetricsF eqFm(eqFont);
    const QFontMetricsF nameFm(nameFont);
    const QFontMetricsF labelFm(labelFont);

    double curY = pad;
    if (!spec.title.trimmed().isEmpty()) {
        lay.titleRect = QRectF(pad, curY, std::max(40.0, size.width() - 2 * pad), titleFm.height());
        curY = lay.titleRect.bottom() + 2.0;
    }
    if (!spec.equation.trimmed().isEmpty()) {
        lay.equationRect = QRectF(pad, curY, std::max(40.0, size.width() - 2 * pad), eqFm.height());
        curY = lay.equationRect.bottom() + 4.0;
    }
    if (curY > pad) curY += 4.0;
    lay.headerHeight = curY;

    // Build legend entries for roles actually used
    std::set<int> usedRoles;
    bool sawFail = false;
    bool sawPass = false;
    for (const TimingRegion& r : spec.regions) usedRoles.insert(static_cast<int>(r.role));
    for (const TimingArrow& a : spec.arrows) {
        usedRoles.insert(static_cast<int>(a.role));
        if (a.pass.has_value()) {
            if (*a.pass) sawPass = true;
            else sawFail = true;
        }
    }
    for (int roleInt : usedRoles) {
        const auto role = static_cast<TimingRole>(roleInt);
        if (role == TimingRole::Slack) continue;  // shown via Slack pass/fail entries below
        lay.legend.append({timingRoleLabel(role), timingRoleColor(role, std::nullopt, theme),
                           role == TimingRole::Uncertainty});
    }
    if (usedRoles.count(static_cast<int>(TimingRole::Slack))) {
        if (sawPass || !sawFail) lay.legend.append({"Slack (pass)", timingRoleColor(TimingRole::Slack, true, theme), false});
        if (sawFail) lay.legend.append({"Slack (fail)", timingRoleColor(TimingRole::Slack, false, theme), true});
    }

    const double legendH = lay.legend.isEmpty() ? 0.0 : 20.0;
    const double axisH = 26.0;
    const double plotTop = curY + 4.0;
    const double plotBottom = std::max(plotTop + 48.0, size.height() - pad - legendH - axisH);

    double gutterW = 84.0;
    for (const SignalLane& lane : spec.lanes) {
        gutterW = std::max(gutterW, nameFm.horizontalAdvance(lane.name) + 18.0);
    }
    gutterW = std::min(gutterW, std::max(84.0, size.width() * 0.28));

    const double plotLeft = pad + gutterW;
    const double plotRight = std::max(plotLeft + 60.0, size.width() - pad - 10.0);
    lay.plotRect = QRectF(plotLeft, plotTop, plotRight - plotLeft, plotBottom - plotTop);
    lay.axisY = plotBottom;
    lay.legendY = plotBottom + axisH + 2.0;

    // Auto round ticks
    const int targetTicks = std::clamp(static_cast<int>(lay.plotRect.width() / 78.0), 3, 12);
    const double step = niceTickStep(lay.durationNs / targetTicks);
    for (int k = 0; k <= 50; ++k) {
        const double t = k * step;
        if (t > lay.durationNs + step * 0.001) break;
        lay.ticksNs.append(std::fabs(t) < 1e-12 ? 0.0 : t);
    }
    if (lay.ticksNs.isEmpty() || lay.ticksNs.last() < lay.durationNs - step * 0.05) {
        if (lay.ticksNs.isEmpty() || (lay.durationNs - lay.ticksNs.last()) > step * 0.15) {
            lay.ticksNs.append(lay.durationNs);
        }
    }

    // Lane vertical bands
    const int nLanes = spec.lanes.size();
    const double rowH = nLanes > 0 ? lay.plotRect.height() / nLanes : lay.plotRect.height();
    lay.lanes.reserve(nLanes);
    for (int i = 0; i < nLanes; ++i) {
        LaneGeom lg;
        lg.index = i;
        lg.name = spec.lanes[i].name;
        lg.kindText = signalKindName(spec.lanes[i].kind);
        lg.yTop = lay.plotRect.top() + i * rowH;
        lg.yBottom = lg.yTop + rowH;
        // Reserve generous upper strip for arrows/labels and bottom strip for region captions
        const double botPad = std::clamp(rowH * 0.20, 11.0, 16.0);
        const double waveH = std::clamp(rowH * 0.36, 16.0, 30.0);
        const double topPad = std::max(16.0, rowH - waveH - botPad);
        lg.yWaveTop = lg.yTop + topPad;
        lg.yWaveBot = lg.yWaveTop + waveH;
        lg.yWaveMid = 0.5 * (lg.yWaveTop + lg.yWaveBot);
        lg.labelRect = QRectF(pad, lg.yWaveTop - 4.0, gutterW - 8.0, waveH + 8.0);
        lay.lanes.append(lg);
    }

    // Regions
    lay.regions.reserve(spec.regions.size());
    for (int i = 0; i < spec.regions.size(); ++i) {
        const TimingRegion& r = spec.regions[i];
        const int laneIdx = spec.findLane(r.lane);
        if (laneIdx < 0) continue;
        const LaneGeom& lg = lay.lanes[laneIdx];
        const double x0 = lay.timeToX(r.startNs);
        const double x1 = lay.timeToX(r.endNs);
        const bool zeroW = std::fabs(x1 - x0) < 1.5;
        RegionGeom rg;
        rg.index = i;
        rg.role = r.role;
        rg.color = timingRoleColor(r.role, std::nullopt, theme);
        rg.label = r.label.trimmed();
        rg.tooltip = formatRegionTooltip(r);
        rg.zeroWidth = zeroW;
        const double rTop = std::max(lg.yTop + 2.0, lg.yWaveTop - 3.0);
        const double rBot = std::min(lg.yBottom - 1.0, lg.yWaveBot + 12.0);
        rg.rect = zeroW
                      ? QRectF(x0 - 2.0, rTop, 4.0, rBot - rTop)
                      : QRectF(x0, rTop, x1 - x0, rBot - rTop);
        lay.regions.append(rg);
    }

    // Arrows with simple vertical de-overlap packing for labels
    QList<QRectF> placedLabels;
    lay.arrows.reserve(spec.arrows.size());
    for (int i = 0; i < spec.arrows.size(); ++i) {
        const TimingArrow& a = spec.arrows[i];
        const int fromIdx = spec.findLane(a.fromLane);
        const int toIdx = spec.findLane(a.toLane);
        if (fromIdx < 0 || toIdx < 0) continue;

        const LaneGeom& lf = lay.lanes[fromIdx];
        const LaneGeom& lt = lay.lanes[toIdx];
        const double x0 = lay.timeToX(a.fromTimeNs);
        const double x1 = lay.timeToX(a.toTimeNs);
        const bool cross = (fromIdx != toIdx);

        ArrowGeom ag;
        ag.index = i;
        ag.role = a.role;
        ag.pass = a.pass;
        ag.color = timingRoleColor(a.role, a.pass, theme);
        ag.label = formatArrowDisplayLabel(a);
        ag.tooltip = formatArrowTooltip(a);
        ag.crossLane = cross;
        ag.dashed = (a.role == TimingRole::Uncertainty) || (a.role == TimingRole::Slack && a.pass.has_value() && !*a.pass);
        const bool failBackwardSlack = (a.role == TimingRole::Slack && a.toTimeNs < a.fromTimeNs);
        ag.doubleEnded = (a.role != TimingRole::Delay) && !failBackwardSlack && (std::fabs(x1 - x0) >= 4.0);

        double shaftY = 0.0;
        if (!cross) {
            ag.startAnchor = QPointF(x0, lf.yWaveTop);
            ag.endAnchor = QPointF(x1, lf.yWaveTop);
            shaftY = lf.yWaveTop - 11.0;
        } else {
            const bool downward = fromIdx < toIdx;
            ag.startAnchor = QPointF(x0, downward ? lf.yWaveBot : lf.yWaveTop);
            ag.endAnchor = QPointF(x1, downward ? lt.yWaveTop : lt.yWaveBot);
            shaftY = downward ? (lt.yWaveTop - 12.0) : (lf.yWaveTop - 12.0);
        }

        // Pack against existing labels on nearby y levels
        const double textW = labelFm.horizontalAdvance(ag.label) + 10.0;
        const double textH = labelFm.height() + 2.0;
        const double midX = 0.5 * (x0 + x1);
        for (int attempt = 0; attempt < 4; ++attempt) {
            const double lx = std::clamp(midX - 0.5 * textW, lay.plotRect.left() + 1.0,
                                         std::max(lay.plotRect.left() + 1.0, lay.plotRect.right() - textW - 1.0));
            const QRectF cand(lx, shaftY - textH - 2.0, textW, textH);
            bool hit = false;
            for (const QRectF& prev : placedLabels) {
                if (cand.adjusted(-2, -1, 2, 1).intersects(prev)) {
                    hit = true;
                    break;
                }
            }
            if (!hit || shaftY - 14.0 < lay.plotRect.top() + 8.0) {
                ag.labelRect = cand;
                break;
            }
            shaftY -= 14.0;
        }
        shaftY = std::clamp(shaftY, lay.plotRect.top() + textH + 2.0, lay.plotRect.bottom() - 4.0);
        ag.shaftStart = QPointF(x0, shaftY);
        ag.shaftEnd = QPointF(x1, shaftY);
        if (ag.labelRect.isEmpty()) {
            const double lx = std::clamp(midX - 0.5 * textW, lay.plotRect.left() + 1.0,
                                         std::max(lay.plotRect.left() + 1.0, lay.plotRect.right() - textW - 1.0));
            ag.labelRect = QRectF(lx, std::max(lay.plotRect.top() + 1.0, shaftY - textH - 2.0), textW, textH);
        }
        placedLabels.append(ag.labelRect);
        lay.arrows.append(ag);
    }

    return lay;
}

QPolygonF arrowHeadPoly(const QPointF& tip, const QPointF& from, double len = 7.0, double halfW = 3.5) {
    const double dx = tip.x() - from.x();
    const double dy = tip.y() - from.y();
    const double d = std::hypot(dx, dy);
    if (d <= 1e-6) return {};
    const double ux = dx / d;
    const double uy = dy / d;
    const QPointF base(tip.x() - ux * len, tip.y() - uy * len);
    const QPointF n(-uy * halfW, ux * halfW);
    return QPolygonF{tip, base + n, base - n};
}

// ---- Segment extraction for bus / valid_window / clock / bit waveforms
struct SpanSegment {
    double startNs = 0.0;
    double endNs = 0.0;
    QString value;
};

QList<SpanSegment> buildLaneSpans(const SignalLane& lane, double durationNs) {
    QList<SpanSegment> segs;
    const auto& tr = lane.transitions;
    if (tr.isEmpty()) return segs;
    for (int i = 0; i < tr.size(); ++i) {
        const double t0 = tr[i].timeNs;
        const double t1 = (i + 1 < tr.size()) ? tr[i + 1].timeNs : durationNs;
        if (t0 >= durationNs) break;
        const double clampedEnd = std::min(t1, durationNs);
        if (clampedEnd > t0 - kTimeEps) {
            segs.append({t0, std::max(t0, clampedEnd), tr[i].value});
        }
    }
    return segs;
}

// ---- QPainter renderer

void paintHatchRect(QPainter& p, const QRectF& r, const QColor& lineColor, bool oppositeSlope) {
    p.save();
    p.setClipRect(r, Qt::IntersectClip);
    p.setPen(QPen(lineColor, 1.0));
    const double step = 6.0;
    const double h = r.height();
    for (double x = r.left() - h; x < r.right() + h; x += step) {
        if (!oppositeSlope) {
            p.drawLine(QPointF(x, r.bottom()), QPointF(x + h, r.top()));
        } else {
            p.drawLine(QPointF(x, r.top()), QPointF(x + h, r.bottom()));
        }
    }
    p.restore();
}

void paintWaveform(QPainter& p,
                   const SignalLane& lane,
                   const LaneGeom& lg,
                   const DiagramLayout& lay,
                   const Theme& theme) {
    const QColor waveColor = theme.canvasInk;
    const QColor xFill = withAlpha(theme.fail, theme.dark ? 45 : 35);
    const QColor xHatch = withAlpha(theme.fail, theme.dark ? 155 : 135);
    const QColor zHatch = withAlpha(theme.muted, theme.dark ? 140 : 120);
    const QColor busFill = withAlpha(theme.raised, theme.dark ? 140 : 185);
    const QColor validFill = withAlpha(theme.pass, theme.dark ? 38 : 30);

    const QList<SpanSegment> spans = buildLaneSpans(lane, lay.durationNs);
    if (spans.isEmpty()) {
        p.setPen(QPen(theme.muted, 1.0, Qt::DotLine));
        p.drawLine(QPointF(lay.plotRect.left(), lg.yWaveMid), QPointF(lay.plotRect.right(), lg.yWaveMid));
        return;
    }

    p.save();
    p.setClipRect(lay.plotRect.adjusted(-2, -6, 2, 6));

    if (lane.kind == SignalKind::Clock || lane.kind == SignalKind::Bit) {
        // Optional subtle high-pulse tint on clocks for quick edge scanning
        if (lane.kind == SignalKind::Clock) {
            for (const SpanSegment& s : spans) {
                if (s.value == "1") {
                    const double x0 = lay.timeToX(s.startNs);
                    const double x1 = lay.timeToX(s.endNs);
                    p.fillRect(QRectF(x0, lg.yWaveTop, std::max(0.0, x1 - x0), lg.yWaveBot - lg.yWaveTop),
                               withAlpha(theme.canvasInk, theme.dark ? 14 : 10));
                }
            }
        }
        QString prevVal;
        double prevY = lg.yWaveMid;
        for (const SpanSegment& s : spans) {
            const double x0 = lay.timeToX(s.startNs);
            const double x1 = lay.timeToX(s.endNs);
            const QString lv = s.value.trimmed().toLower();
            if (lv == "x") {
                const QRectF r(x0, lg.yWaveTop, std::max(1.0, x1 - x0), lg.yWaveBot - lg.yWaveTop);
                p.fillRect(r, xFill);
                paintHatchRect(p, r, xHatch, false);
                p.setPen(QPen(theme.fail, 1.4));
                p.drawLine(QPointF(x0, lg.yWaveTop), QPointF(x1, lg.yWaveTop));
                p.drawLine(QPointF(x0, lg.yWaveBot), QPointF(x1, lg.yWaveBot));
                if (!prevVal.isEmpty() && prevVal != "x") {
                    p.setPen(QPen(waveColor, 1.4));
                    p.drawLine(QPointF(x0, lg.yWaveTop), QPointF(x0, lg.yWaveBot));
                }
                prevVal = lv;
                prevY = lg.yWaveMid;
            } else if (lv == "z") {
                const QRectF r(x0, lg.yWaveMid - 4.0, std::max(1.0, x1 - x0), 8.0);
                paintHatchRect(p, r, zHatch, true);
                p.setPen(QPen(theme.muted, 1.6, Qt::DashLine));
                p.drawLine(QPointF(x0, lg.yWaveMid), QPointF(x1, lg.yWaveMid));
                if (!prevVal.isEmpty() && prevVal != "z") {
                    p.setPen(QPen(waveColor, 1.4));
                    p.drawLine(QPointF(x0, prevY), QPointF(x0, lg.yWaveMid));
                }
                prevVal = lv;
                prevY = lg.yWaveMid;
            } else {
                const double y = (lv == "1") ? lg.yWaveTop : lg.yWaveBot;
                p.setPen(QPen(waveColor, 1.8));
                if (!prevVal.isEmpty() && prevVal != lv) {
                    p.drawLine(QPointF(x0, prevY), QPointF(x0, y));
                    // Small rising-edge indicator caret on clock lanes
                    if (lane.kind == SignalKind::Clock && lv == "1") {
                        const QPolygonF tri{{x0, lg.yWaveMid - 3.5}, {x0 - 3.0, lg.yWaveMid + 2.0}, {x0 + 3.0, lg.yWaveMid + 2.0}};
                        p.setBrush(waveColor);
                        p.drawPolygon(tri);
                    }
                }
                p.drawLine(QPointF(x0, y), QPointF(x1, y));
                prevVal = lv;
                prevY = y;
            }
        }
    } else {
        // Bus / ValidWindow: hexagonal diamond segments with centered labels and x/z hatching
        const QFont valFont = makeFont(10, false);
        const QFontMetricsF valFm(valFont);
        p.setFont(valFont);
        for (int i = 0; i < spans.size(); ++i) {
            const SpanSegment& s = spans[i];
            const double x0 = lay.timeToX(s.startNs);
            const double x1 = lay.timeToX(s.endNs);
            const double w = x1 - x0;
            if (w <= 0.5) continue;
            const double slant = std::min(lane.kind == SignalKind::ValidWindow ? 7.0 : 6.0, w * 0.25);
            const bool isFirst = (i == 0);
            const bool isLast = (i + 1 == spans.size());
            const double leftSlant = isFirst ? 0.0 : slant;
            const double rightSlant = isLast ? 0.0 : slant;

            if (isZValue(s.value)) {
                const QRectF r(x0, lg.yWaveMid - 4.0, w, 8.0);
                paintHatchRect(p, r, zHatch, true);
                p.setPen(QPen(theme.muted, 1.5, Qt::DashLine));
                p.drawLine(QPointF(x0, lg.yWaveMid), QPointF(x1, lg.yWaveMid));
                if (w >= 20.0) {
                    p.setPen(theme.muted);
                    p.drawText(QRectF(x0, lg.yWaveTop, w, lg.yWaveBot - lg.yWaveTop), Qt::AlignCenter, "Z");
                }
                continue;
            }

            QPolygonF poly;
            poly << QPointF(x0, lg.yWaveMid)
                 << QPointF(x0 + leftSlant, lg.yWaveTop)
                 << QPointF(x1 - rightSlant, lg.yWaveTop)
                 << QPointF(x1, lg.yWaveMid)
                 << QPointF(x1 - rightSlant, lg.yWaveBot)
                 << QPointF(x0 + leftSlant, lg.yWaveBot);

            const bool hatchedX = isXValue(s.value);
            p.setPen(QPen(hatchedX ? theme.fail : (lane.kind == SignalKind::ValidWindow ? theme.pass : waveColor), 1.5));
            p.setBrush(hatchedX ? xFill : (lane.kind == SignalKind::ValidWindow ? validFill : busFill));
            p.drawPolygon(poly);

            if (hatchedX) {
                p.save();
                QPainterPath clipPath;
                clipPath.addPolygon(poly);
                p.setClipPath(clipPath, Qt::IntersectClip);
                paintHatchRect(p, poly.boundingRect(), xHatch, false);
                p.restore();
            }

            const double textAvail = w - leftSlant - rightSlant - 6.0;
            if (textAvail >= 12.0) {
                const QString shown = valFm.elidedText(s.value, Qt::ElideRight, textAvail);
                p.setPen(hatchedX ? theme.fail : theme.ink);
                p.drawText(QRectF(x0 + leftSlant + 3.0, lg.yWaveTop, textAvail, lg.yWaveBot - lg.yWaveTop),
                           Qt::AlignCenter, shown);
            }
        }
    }

    p.restore();
}

void paintDiagram(QPainter& p,
                  const TimingDiagramSpec& spec,
                  const DiagramLayout& lay,
                  const Theme& theme,
                  const TimingHit& hovered) {
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);

    p.fillRect(QRectF(QPointF(0, 0), lay.size), theme.canvas);
    p.setPen(QPen(theme.line, 1.0));
    p.drawRect(QRectF(0.5, 0.5, lay.size.width() - 1.0, lay.size.height() - 1.0));

    // Title & equation header
    if (!lay.titleRect.isEmpty()) {
        p.setFont(makeFont(13, true));
        p.setPen(theme.ink);
        p.drawText(lay.titleRect, Qt::AlignLeft | Qt::AlignVCenter, spec.title);
    }
    if (!lay.equationRect.isEmpty()) {
        p.setFont(makeFont(11, false));
        p.setPen(theme.muted);
        const QString elidedEq = p.fontMetrics().elidedText(spec.equation, Qt::ElideRight, static_cast<int>(lay.equationRect.width()));
        p.drawText(lay.equationRect, Qt::AlignLeft | Qt::AlignVCenter, elidedEq);
    }

    // Plot grid & frame
    p.setPen(QPen(theme.canvasGrid, 1.0));
    for (double t : lay.ticksNs) {
        const double x = lay.timeToX(t);
        p.drawLine(QPointF(x, lay.plotRect.top()), QPointF(x, lay.axisY));
    }

    // Horizontal lane dividers
    p.setPen(QPen(withAlpha(theme.line, 90), 1.0, Qt::DotLine));
    for (int i = 1; i < lay.lanes.size(); ++i) {
        const double y = lay.lanes[i].yTop;
        p.drawLine(QPointF(lay.plotRect.left(), y), QPointF(lay.plotRect.right(), y));
    }

    // Regions (behind waveforms)
    for (const RegionGeom& rg : lay.regions) {
        const bool isHov = (hovered.kind == TimingHit::Kind::Region && hovered.index == rg.index);
        p.fillRect(rg.rect, withAlpha(rg.color, isHov ? (theme.dark ? 82 : 70) : (theme.dark ? 48 : 38)));
        p.setPen(QPen(rg.color, isHov ? 1.8 : 1.0, rg.role == TimingRole::Uncertainty ? Qt::DashLine : Qt::SolidLine));
        p.drawRect(rg.rect);
        if (!rg.label.isEmpty() && rg.rect.width() >= 24.0) {
            p.setFont(makeFont(9, false));
            const QFontMetricsF fm(p.font());
            const QString elided = fm.elidedText(rg.label, Qt::ElideRight, rg.rect.width() - 4.0);
            p.setPen(rg.color);
            p.drawText(QRectF(rg.rect.left() + 2.0, rg.rect.bottom() - fm.height() - 1.0, rg.rect.width() - 4.0, fm.height()),
                       Qt::AlignCenter, elided);
        }
    }

    // Lane labels + waveforms
    for (int i = 0; i < spec.lanes.size(); ++i) {
        const LaneGeom& lg = lay.lanes[i];
        p.setFont(makeFont(11, true));
        p.setPen(theme.ink);
        p.drawText(QRectF(lg.labelRect.left(), lg.labelRect.top(), lg.labelRect.width(), lg.labelRect.height() * 0.6),
                   Qt::AlignRight | Qt::AlignVCenter,
                   p.fontMetrics().elidedText(lg.name, Qt::ElideMiddle, static_cast<int>(lg.labelRect.width())));
        p.setFont(makeFont(9, false));
        p.setPen(theme.muted);
        p.drawText(QRectF(lg.labelRect.left(), lg.labelRect.top() + lg.labelRect.height() * 0.55,
                          lg.labelRect.width(), lg.labelRect.height() * 0.45),
                   Qt::AlignRight | Qt::AlignVCenter, lg.kindText);
        paintWaveform(p, spec.lanes[i], lg, lay, theme);
    }

    // Arrows + extension guides + label pills
    for (const ArrowGeom& ag : lay.arrows) {
        const bool isHov = (hovered.kind == TimingHit::Kind::Arrow && hovered.index == ag.index);
        // Extension lines
        p.setPen(QPen(withAlpha(ag.color, isHov ? 220 : 145), 1.0, Qt::DashLine));
        p.drawLine(ag.startAnchor, ag.shaftStart);
        p.drawLine(ag.endAnchor, ag.shaftEnd);

        // Shaft
        const double strokeW = isHov ? 2.6 : (ag.role == TimingRole::Slack ? 2.1 : 1.7);
        p.setPen(QPen(ag.color, strokeW, ag.dashed ? Qt::DashLine : Qt::SolidLine));
        p.drawLine(ag.shaftStart, ag.shaftEnd);

        // Arrowheads
        p.setBrush(ag.color);
        p.setPen(Qt::NoPen);
        const QPolygonF endHead = arrowHeadPoly(ag.shaftEnd, ag.shaftStart);
        if (!endHead.isEmpty()) p.drawPolygon(endHead);
        if (ag.doubleEnded) {
            const QPolygonF startHead = arrowHeadPoly(ag.shaftStart, ag.shaftEnd);
            if (!startHead.isEmpty()) p.drawPolygon(startHead);
        }

        // Label pill
        p.setFont(makeFont(10, isHov || ag.role == TimingRole::Slack));
        p.setBrush(withAlpha(theme.canvas, 232));
        p.setPen(QPen(withAlpha(ag.color, isHov ? 255 : 180), isHov ? 1.5 : 0.9));
        p.drawRoundedRect(ag.labelRect, 3.0, 3.0);
        p.setPen(ag.color);
        p.drawText(ag.labelRect, Qt::AlignCenter, ag.label);
    }

    // Time axis + ticks
    p.setPen(QPen(theme.line, 1.2));
    p.drawLine(QPointF(lay.plotRect.left(), lay.axisY), QPointF(lay.plotRect.right(), lay.axisY));
    p.setFont(makeFont(10, false));
    p.setPen(theme.muted);
    for (double t : lay.ticksNs) {
        const double x = lay.timeToX(t);
        p.drawLine(QPointF(x, lay.axisY), QPointF(x, lay.axisY + 4.0));
        p.drawText(QRectF(x - 24.0, lay.axisY + 5.0, 48.0, 14.0), Qt::AlignCenter, fmtNs(t));
    }
    p.setFont(makeFont(9, false));
    p.drawText(QRectF(lay.plotRect.left() - 64.0, lay.axisY + 5.0, 58.0, 14.0),
               Qt::AlignRight | Qt::AlignVCenter, "Time (ns)");

    // Legend
    if (!lay.legend.isEmpty()) {
        p.setFont(makeFont(10, false));
        const QFontMetricsF fm(p.font());
        double lx = lay.plotRect.left();
        for (const LegendEntry& item : lay.legend) {
            const double itemW = 18.0 + fm.horizontalAdvance(item.text) + 12.0;
            if (lx + itemW > lay.size.width() - 10.0) break;
            p.setPen(QPen(item.color, 2.0, item.dashed ? Qt::DashLine : Qt::SolidLine));
            p.drawLine(QPointF(lx, lay.legendY + 7.0), QPointF(lx + 14.0, lay.legendY + 7.0));
            p.setPen(theme.muted);
            p.drawText(QRectF(lx + 18.0, lay.legendY, itemW - 18.0, 15.0), Qt::AlignLeft | Qt::AlignVCenter, item.text);
            lx += itemW;
        }
    }
}

// ---- Standalone SVG XML generator (same DiagramLayout geometry as QPainter, zero Qt6Svg dependency)

QString emitSvg(const TimingDiagramSpec& spec, const DiagramLayout& lay, const Theme& theme) {
    QString s;
    s.reserve(8192);
    const int W = lay.size.width();
    const int H = lay.size.height();
    const QString aria = spec.title.trimmed().isEmpty() ? QString("Timing diagram") : spec.title.trimmed();

    s += "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n";
    s += QString("<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"%1\" height=\"%2\" viewBox=\"0 0 %1 %2\" "
                 "role=\"img\" aria-label=\"%3\">\n")
             .arg(W)
             .arg(H)
             .arg(escapeXml(aria));

    s += "<defs>\n";
    s += QString("  <clipPath id=\"plotClip\"><rect x=\"%1\" y=\"%2\" width=\"%3\" height=\"%4\"/></clipPath>\n")
             .arg(lay.plotRect.left() - 2.0, 0, 'f', 2)
             .arg(lay.plotRect.top() - 6.0, 0, 'f', 2)
             .arg(lay.plotRect.width() + 4.0, 0, 'f', 2)
             .arg(lay.plotRect.height() + 12.0, 0, 'f', 2);
    const QColor xHatch = withAlpha(theme.fail, theme.dark ? 155 : 135);
    const QColor zHatch = withAlpha(theme.muted, theme.dark ? 140 : 120);
    s += QString("  <pattern id=\"hatchX\" width=\"6\" height=\"6\" patternUnits=\"userSpaceOnUse\" patternTransform=\"rotate(45)\">"
                 "<line x1=\"0\" y1=\"0\" x2=\"0\" y2=\"6\" stroke=\"%1\" stroke-opacity=\"%2\" stroke-width=\"1.2\"/></pattern>\n")
             .arg(svgColor(xHatch), svgOpacity(xHatch));
    s += QString("  <pattern id=\"hatchZ\" width=\"6\" height=\"6\" patternUnits=\"userSpaceOnUse\" patternTransform=\"rotate(-45)\">"
                 "<line x1=\"0\" y1=\"0\" x2=\"0\" y2=\"6\" stroke=\"%1\" stroke-opacity=\"%2\" stroke-width=\"1.2\"/></pattern>\n")
             .arg(svgColor(zHatch), svgOpacity(zHatch));
    s += "</defs>\n";

    // Background + border
    s += QString("<rect x=\"0\" y=\"0\" width=\"%1\" height=\"%2\" fill=\"%3\"/>\n")
             .arg(W)
             .arg(H)
             .arg(svgColor(theme.canvas));
    s += QString("<rect x=\"0.5\" y=\"0.5\" width=\"%1\" height=\"%2\" fill=\"none\" stroke=\"%3\" stroke-width=\"1\"/>\n")
             .arg(W - 1.0, 0, 'f', 1)
             .arg(H - 1.0, 0, 'f', 1)
             .arg(svgColor(theme.line));

    const QString fontFamily = "system-ui, -apple-system, BlinkMacSystemFont, sans-serif";

    if (!lay.titleRect.isEmpty()) {
        s += QString("<text x=\"%1\" y=\"%2\" fill=\"%3\" font-family=\"%4\" font-size=\"13\" font-weight=\"600\">%5</text>\n")
                 .arg(lay.titleRect.left(), 0, 'f', 1)
                 .arg(lay.titleRect.center().y() + 4.5, 0, 'f', 1)
                 .arg(svgColor(theme.ink), fontFamily, escapeXml(spec.title));
    }
    if (!lay.equationRect.isEmpty()) {
        s += QString("<text x=\"%1\" y=\"%2\" fill=\"%3\" font-family=\"%4\" font-size=\"11\">%5</text>\n")
                 .arg(lay.equationRect.left(), 0, 'f', 1)
                 .arg(lay.equationRect.center().y() + 4.0, 0, 'f', 1)
                 .arg(svgColor(theme.muted), fontFamily, escapeXml(spec.equation));
    }

    // Gridlines
    for (double t : lay.ticksNs) {
        const double x = lay.timeToX(t);
        s += QString("<line x1=\"%1\" y1=\"%2\" x2=\"%1\" y2=\"%3\" stroke=\"%4\" stroke-width=\"1\"/>\n")
                 .arg(x, 0, 'f', 2)
                 .arg(lay.plotRect.top(), 0, 'f', 2)
                 .arg(lay.axisY, 0, 'f', 2)
                 .arg(svgColor(theme.canvasGrid));
    }

    // Lane dividers
    for (int i = 1; i < lay.lanes.size(); ++i) {
        const double y = lay.lanes[i].yTop;
        s += QString("<line x1=\"%1\" y1=\"%2\" x2=\"%3\" y2=\"%2\" stroke=\"%4\" stroke-opacity=\"0.35\" stroke-dasharray=\"2,3\"/>\n")
                 .arg(lay.plotRect.left(), 0, 'f', 2)
                 .arg(y, 0, 'f', 2)
                 .arg(lay.plotRect.right(), 0, 'f', 2)
                 .arg(svgColor(theme.line));
    }

    // Regions
    for (const RegionGeom& rg : lay.regions) {
        const double fillAlpha = theme.dark ? 0.19 : 0.15;
        const QString dash = rg.role == TimingRole::Uncertainty ? " stroke-dasharray=\"4,3\"" : "";
        s += QString("<g><title>%1</title>"
                     "<rect x=\"%2\" y=\"%3\" width=\"%4\" height=\"%5\" fill=\"%6\" fill-opacity=\"%7\" stroke=\"%6\" stroke-width=\"1\"%8/>")
                 .arg(escapeXml(rg.tooltip))
                 .arg(rg.rect.left(), 0, 'f', 2)
                 .arg(rg.rect.top(), 0, 'f', 2)
                 .arg(rg.rect.width(), 0, 'f', 2)
                 .arg(rg.rect.height(), 0, 'f', 2)
                 .arg(svgColor(rg.color))
                 .arg(fillAlpha, 0, 'f', 3)
                 .arg(dash);
        if (!rg.label.isEmpty() && rg.rect.width() >= 24.0) {
            s += QString("<text x=\"%1\" y=\"%2\" text-anchor=\"middle\" fill=\"%3\" font-family=\"%4\" font-size=\"9\">%5</text>")
                     .arg(rg.rect.center().x(), 0, 'f', 2)
                     .arg(rg.rect.bottom() - 3.5, 0, 'f', 2)
                     .arg(svgColor(rg.color), fontFamily, escapeXml(rg.label));
        }
        s += "</g>\n";
    }

    // Lane labels + waveforms
    s += "<g clip-path=\"url(#plotClip)\">\n";
    const QColor waveColor = theme.canvasInk;
    const QColor xFill = withAlpha(theme.fail, theme.dark ? 45 : 35);
    const QColor busFill = withAlpha(theme.raised, theme.dark ? 140 : 185);
    const QColor validFill = withAlpha(theme.pass, theme.dark ? 38 : 30);

    for (int i = 0; i < spec.lanes.size(); ++i) {
        const SignalLane& lane = spec.lanes[i];
        const LaneGeom& lg = lay.lanes[i];
        const QList<SpanSegment> spans = buildLaneSpans(lane, lay.durationNs);
        if (spans.isEmpty()) {
            s += QString("  <line x1=\"%1\" y1=\"%2\" x2=\"%3\" y2=\"%2\" stroke=\"%4\" stroke-dasharray=\"2,3\"/>\n")
                     .arg(lay.plotRect.left(), 0, 'f', 2)
                     .arg(lg.yWaveMid, 0, 'f', 2)
                     .arg(lay.plotRect.right(), 0, 'f', 2)
                     .arg(svgColor(theme.muted));
            continue;
        }
        if (lane.kind == SignalKind::Clock || lane.kind == SignalKind::Bit) {
            QString prevVal;
            double prevY = lg.yWaveMid;
            for (const SpanSegment& sp : spans) {
                const double x0 = lay.timeToX(sp.startNs);
                const double x1 = lay.timeToX(sp.endNs);
                const QString lv = sp.value.trimmed().toLower();
                if (lv == "x") {
                    s += QString("  <rect x=\"%1\" y=\"%2\" width=\"%3\" height=\"%4\" fill=\"%5\" fill-opacity=\"%6\"/>\n")
                             .arg(x0, 0, 'f', 2)
                             .arg(lg.yWaveTop, 0, 'f', 2)
                             .arg(std::max(1.0, x1 - x0), 0, 'f', 2)
                             .arg(lg.yWaveBot - lg.yWaveTop, 0, 'f', 2)
                             .arg(svgColor(xFill), svgOpacity(xFill));
                    s += QString("  <rect x=\"%1\" y=\"%2\" width=\"%3\" height=\"%4\" fill=\"url(#hatchX)\" stroke=\"%5\" stroke-width=\"1.2\"/>\n")
                             .arg(x0, 0, 'f', 2)
                             .arg(lg.yWaveTop, 0, 'f', 2)
                             .arg(std::max(1.0, x1 - x0), 0, 'f', 2)
                             .arg(lg.yWaveBot - lg.yWaveTop, 0, 'f', 2)
                             .arg(svgColor(theme.fail));
                    prevVal = lv;
                    prevY = lg.yWaveMid;
                } else if (lv == "z") {
                    s += QString("  <rect x=\"%1\" y=\"%2\" width=\"%3\" height=\"8\" fill=\"url(#hatchZ)\"/>\n")
                             .arg(x0, 0, 'f', 2)
                             .arg(lg.yWaveMid - 4.0, 0, 'f', 2)
                             .arg(std::max(1.0, x1 - x0), 0, 'f', 2);
                    s += QString("  <line x1=\"%1\" y1=\"%2\" x2=\"%3\" y2=\"%2\" stroke=\"%4\" stroke-width=\"1.5\" stroke-dasharray=\"4,3\"/>\n")
                             .arg(x0, 0, 'f', 2)
                             .arg(lg.yWaveMid, 0, 'f', 2)
                             .arg(x1, 0, 'f', 2)
                             .arg(svgColor(theme.muted));
                    prevVal = lv;
                    prevY = lg.yWaveMid;
                } else {
                    const double y = (lv == "1") ? lg.yWaveTop : lg.yWaveBot;
                    if (!prevVal.isEmpty() && prevVal != lv) {
                        s += QString("  <line x1=\"%1\" y1=\"%2\" x2=\"%1\" y2=\"%3\" stroke=\"%4\" stroke-width=\"1.8\"/>\n")
                                 .arg(x0, 0, 'f', 2)
                                 .arg(prevY, 0, 'f', 2)
                                 .arg(y, 0, 'f', 2)
                                 .arg(svgColor(waveColor));
                    }
                    s += QString("  <line x1=\"%1\" y1=\"%2\" x2=\"%3\" y2=\"%2\" stroke=\"%4\" stroke-width=\"1.8\"/>\n")
                             .arg(x0, 0, 'f', 2)
                             .arg(y, 0, 'f', 2)
                             .arg(x1, 0, 'f', 2)
                             .arg(svgColor(waveColor));
                    prevVal = lv;
                    prevY = y;
                }
            }
        } else {
            for (int k = 0; k < spans.size(); ++k) {
                const SpanSegment& sp = spans[k];
                const double x0 = lay.timeToX(sp.startNs);
                const double x1 = lay.timeToX(sp.endNs);
                const double w = x1 - x0;
                if (w <= 0.5) continue;
                if (isZValue(sp.value)) {
                    s += QString("  <rect x=\"%1\" y=\"%2\" width=\"%3\" height=\"8\" fill=\"url(#hatchZ)\"/>\n")
                             .arg(x0, 0, 'f', 2)
                             .arg(lg.yWaveMid - 4.0, 0, 'f', 2)
                             .arg(w, 0, 'f', 2);
                    s += QString("  <line x1=\"%1\" y1=\"%2\" x2=\"%3\" y2=\"%2\" stroke=\"%4\" stroke-width=\"1.5\" stroke-dasharray=\"4,3\"/>\n")
                             .arg(x0, 0, 'f', 2)
                             .arg(lg.yWaveMid, 0, 'f', 2)
                             .arg(x1, 0, 'f', 2)
                             .arg(svgColor(theme.muted));
                    continue;
                }
                const double slant = std::min(lane.kind == SignalKind::ValidWindow ? 7.0 : 6.0, w * 0.25);
                const double ls = (k == 0) ? 0.0 : slant;
                const double rs = (k + 1 == spans.size()) ? 0.0 : slant;
                const QString pts = QString("%1,%2 %3,%4 %5,%4 %6,%2 %5,%7 %3,%7")
                                        .arg(x0, 0, 'f', 2)
                                        .arg(lg.yWaveMid, 0, 'f', 2)
                                        .arg(x0 + ls, 0, 'f', 2)
                                        .arg(lg.yWaveTop, 0, 'f', 2)
                                        .arg(x1 - rs, 0, 'f', 2)
                                        .arg(x1, 0, 'f', 2)
                                        .arg(lg.yWaveBot, 0, 'f', 2);
                const bool hatchedX = isXValue(sp.value);
                const QColor strokeC = hatchedX ? theme.fail : (lane.kind == SignalKind::ValidWindow ? theme.pass : waveColor);
                const QColor fillC = hatchedX ? xFill : (lane.kind == SignalKind::ValidWindow ? validFill : busFill);
                s += QString("  <polygon points=\"%1\" fill=\"%2\" fill-opacity=\"%3\" stroke=\"%4\" stroke-width=\"1.5\"/>\n")
                         .arg(pts, svgColor(fillC), svgOpacity(fillC), svgColor(strokeC));
                if (hatchedX) {
                    s += QString("  <polygon points=\"%1\" fill=\"url(#hatchX)\" stroke=\"none\"/>\n").arg(pts);
                }
                if (w - ls - rs >= 18.0) {
                    s += QString("  <text x=\"%1\" y=\"%2\" text-anchor=\"middle\" fill=\"%3\" font-family=\"%4\" font-size=\"10\">%5</text>\n")
                             .arg(0.5 * (x0 + ls + x1 - rs), 0, 'f', 2)
                             .arg(lg.yWaveMid + 3.5, 0, 'f', 2)
                             .arg(svgColor(hatchedX ? theme.fail : theme.ink), fontFamily, escapeXml(sp.value));
                }
            }
        }
    }
    s += "</g>\n";

    // Lane labels outside clip
    for (const LaneGeom& lg : lay.lanes) {
        s += QString("<text x=\"%1\" y=\"%2\" text-anchor=\"end\" fill=\"%3\" font-family=\"%4\" font-size=\"11\" font-weight=\"600\">%5</text>\n")
                 .arg(lg.labelRect.right(), 0, 'f', 2)
                 .arg(lg.labelRect.top() + lg.labelRect.height() * 0.35 + 3.5, 0, 'f', 2)
                 .arg(svgColor(theme.ink), fontFamily, escapeXml(lg.name));
        s += QString("<text x=\"%1\" y=\"%2\" text-anchor=\"end\" fill=\"%3\" font-family=\"%4\" font-size=\"9\">%5</text>\n")
                 .arg(lg.labelRect.right(), 0, 'f', 2)
                 .arg(lg.labelRect.top() + lg.labelRect.height() * 0.78 + 2.5, 0, 'f', 2)
                 .arg(svgColor(theme.muted), fontFamily, escapeXml(lg.kindText));
    }

    // Arrows
    for (const ArrowGeom& ag : lay.arrows) {
        const double sw = ag.role == TimingRole::Slack ? 2.1 : 1.7;
        const QString dash = ag.dashed ? " stroke-dasharray=\"5,3\"" : "";
        s += QString("<g><title>%1</title>").arg(escapeXml(ag.tooltip));
        s += QString("<line x1=\"%1\" y1=\"%2\" x2=\"%3\" y2=\"%4\" stroke=\"%5\" stroke-opacity=\"0.58\" stroke-dasharray=\"3,3\"/>")
                 .arg(ag.startAnchor.x(), 0, 'f', 2)
                 .arg(ag.startAnchor.y(), 0, 'f', 2)
                 .arg(ag.shaftStart.x(), 0, 'f', 2)
                 .arg(ag.shaftStart.y(), 0, 'f', 2)
                 .arg(svgColor(ag.color));
        s += QString("<line x1=\"%1\" y1=\"%2\" x2=\"%3\" y2=\"%4\" stroke=\"%5\" stroke-opacity=\"0.58\" stroke-dasharray=\"3,3\"/>")
                 .arg(ag.endAnchor.x(), 0, 'f', 2)
                 .arg(ag.endAnchor.y(), 0, 'f', 2)
                 .arg(ag.shaftEnd.x(), 0, 'f', 2)
                 .arg(ag.shaftEnd.y(), 0, 'f', 2)
                 .arg(svgColor(ag.color));
        s += QString("<line x1=\"%1\" y1=\"%2\" x2=\"%3\" y2=\"%4\" stroke=\"%5\" stroke-width=\"%6\"%7/>")
                 .arg(ag.shaftStart.x(), 0, 'f', 2)
                 .arg(ag.shaftStart.y(), 0, 'f', 2)
                 .arg(ag.shaftEnd.x(), 0, 'f', 2)
                 .arg(ag.shaftEnd.y(), 0, 'f', 2)
                 .arg(svgColor(ag.color))
                 .arg(sw, 0, 'f', 1)
                 .arg(dash);
        const auto emitHead = [&](const QPolygonF& head) {
            if (head.isEmpty()) return;
            s += QString("<polygon points=\"%1,%2 %3,%4 %5,%6\" fill=\"%7\"/>")
                     .arg(head[0].x(), 0, 'f', 2)
                     .arg(head[0].y(), 0, 'f', 2)
                     .arg(head[1].x(), 0, 'f', 2)
                     .arg(head[1].y(), 0, 'f', 2)
                     .arg(head[2].x(), 0, 'f', 2)
                     .arg(head[2].y(), 0, 'f', 2)
                     .arg(svgColor(ag.color));
        };
        emitHead(arrowHeadPoly(ag.shaftEnd, ag.shaftStart));
        if (ag.doubleEnded) emitHead(arrowHeadPoly(ag.shaftStart, ag.shaftEnd));
        s += QString("<rect x=\"%1\" y=\"%2\" width=\"%3\" height=\"%4\" rx=\"3\" fill=\"%5\" fill-opacity=\"0.91\" stroke=\"%6\" stroke-width=\"0.9\"/>")
                 .arg(ag.labelRect.left(), 0, 'f', 2)
                 .arg(ag.labelRect.top(), 0, 'f', 2)
                 .arg(ag.labelRect.width(), 0, 'f', 2)
                 .arg(ag.labelRect.height(), 0, 'f', 2)
                 .arg(svgColor(theme.canvas), svgColor(ag.color));
        s += QString("<text x=\"%1\" y=\"%2\" text-anchor=\"middle\" fill=\"%3\" font-family=\"%4\" font-size=\"10\">%5</text>")
                 .arg(ag.labelRect.center().x(), 0, 'f', 2)
                 .arg(ag.labelRect.center().y() + 3.5, 0, 'f', 2)
                 .arg(svgColor(ag.color), fontFamily, escapeXml(ag.label));
        s += "</g>\n";
    }

    // Time axis
    s += QString("<line x1=\"%1\" y1=\"%2\" x2=\"%3\" y2=\"%2\" stroke=\"%4\" stroke-width=\"1.2\"/>\n")
             .arg(lay.plotRect.left(), 0, 'f', 2)
             .arg(lay.axisY, 0, 'f', 2)
             .arg(lay.plotRect.right(), 0, 'f', 2)
             .arg(svgColor(theme.line));
    for (double t : lay.ticksNs) {
        const double x = lay.timeToX(t);
        s += QString("<line x1=\"%1\" y1=\"%2\" x2=\"%1\" y2=\"%3\" stroke=\"%4\"/>\n")
                 .arg(x, 0, 'f', 2)
                 .arg(lay.axisY, 0, 'f', 2)
                 .arg(lay.axisY + 4.0, 0, 'f', 2)
                 .arg(svgColor(theme.muted));
        s += QString("<text x=\"%1\" y=\"%2\" text-anchor=\"middle\" fill=\"%3\" font-family=\"%4\" font-size=\"10\">%5</text>\n")
                 .arg(x, 0, 'f', 2)
                 .arg(lay.axisY + 16.0, 0, 'f', 2)
                 .arg(svgColor(theme.muted), fontFamily, escapeXml(fmtNs(t)));
    }
    s += QString("<text x=\"%1\" y=\"%2\" text-anchor=\"end\" fill=\"%3\" font-family=\"%4\" font-size=\"9\">Time (ns)</text>\n")
             .arg(lay.plotRect.left() - 8.0, 0, 'f', 2)
             .arg(lay.axisY + 16.0, 0, 'f', 2)
             .arg(svgColor(theme.muted), fontFamily);

    // Legend
    if (!lay.legend.isEmpty()) {
        double lx = lay.plotRect.left();
        const QFontMetricsF fm(makeFont(10, false));
        for (const LegendEntry& item : lay.legend) {
            const double itemW = 18.0 + fm.horizontalAdvance(item.text) + 12.0;
            if (lx + itemW > W - 10.0) break;
            const QString dash = item.dashed ? " stroke-dasharray=\"4,3\"" : "";
            s += QString("<line x1=\"%1\" y1=\"%2\" x2=\"%3\" y2=\"%2\" stroke=\"%4\" stroke-width=\"2\"%5/>"
                         "<text x=\"%6\" y=\"%7\" fill=\"%8\" font-family=\"%9\" font-size=\"10\">%10</text>\n")
                     .arg(lx, 0, 'f', 2)
                     .arg(lay.legendY + 7.0, 0, 'f', 2)
                     .arg(lx + 14.0, 0, 'f', 2)
                     .arg(svgColor(item.color))
                     .arg(dash)
                     .arg(lx + 18.0, 0, 'f', 2)
                     .arg(lay.legendY + 10.5, 0, 'f', 2)
                     .arg(svgColor(theme.muted), fontFamily, escapeXml(item.text));
            lx += itemW;
        }
    }

    s += "</svg>\n";
    return s;
}

bool checkExportInputs(const TimingDiagramSpec& spec, const QSize& size, QString* error) {
    if (!spec.validate(error)) return false;
    if (size.width() <= 0 || size.height() <= 0) {
        if (error) *error = QString("Export size %1x%2 is invalid. Both width and height must be positive.")
                                .arg(size.width())
                                .arg(size.height());
        return false;
    }
    return true;
}

bool validateClockParams(double periodNs, double dutyCycle, double phaseNs, QString* error) {
    if (!std::isfinite(periodNs) || periodNs <= 0.0) {
        if (error) *error = "Clock period must be a finite number > 0 ns.";
        return false;
    }
    if (!std::isfinite(dutyCycle) || dutyCycle <= 0.0 || dutyCycle >= 1.0) {
        if (error) *error = "Clock duty cycle must be a finite number strictly between 0 and 1.";
        return false;
    }
    if (!std::isfinite(phaseNs) || phaseNs < 0.0) {
        if (error) *error = "Clock phase must be a finite number >= 0 ns.";
        return false;
    }
    return true;
}

bool validateNonNegFinite(double value, const char* label, QString* error) {
    if (!std::isfinite(value) || value < 0.0) {
        if (error) *error = QString("%1 must be a finite number >= 0 ns.").arg(label);
        return false;
    }
    return true;
}

}  // namespace

// ---- Enum helpers

QString signalKindName(SignalKind kind) {
    switch (kind) {
        case SignalKind::Clock: return "clock";
        case SignalKind::Bit: return "bit";
        case SignalKind::Bus: return "bus";
        case SignalKind::ValidWindow: return "valid_window";
    }
    return "bit";
}

bool parseSignalKind(const QString& text, SignalKind* out) {
    if (text == "clock") *out = SignalKind::Clock;
    else if (text == "bit") *out = SignalKind::Bit;
    else if (text == "bus") *out = SignalKind::Bus;
    else if (text == "valid_window") *out = SignalKind::ValidWindow;
    else return false;
    return true;
}

QString timingRoleName(TimingRole role) {
    switch (role) {
        case TimingRole::Setup: return "setup";
        case TimingRole::Hold: return "hold";
        case TimingRole::Delay: return "delay";
        case TimingRole::Slack: return "slack";
        case TimingRole::Uncertainty: return "uncertainty";
        case TimingRole::Multicycle: return "multicycle";
    }
    return "delay";
}

QString timingRoleLabel(TimingRole role) {
    switch (role) {
        case TimingRole::Setup: return "Setup";
        case TimingRole::Hold: return "Hold";
        case TimingRole::Delay: return "Delay";
        case TimingRole::Slack: return "Slack";
        case TimingRole::Uncertainty: return "Uncertainty";
        case TimingRole::Multicycle: return "Multicycle";
    }
    return "Delay";
}

bool parseTimingRole(const QString& text, TimingRole* out) {
    if (text == "setup") *out = TimingRole::Setup;
    else if (text == "hold") *out = TimingRole::Hold;
    else if (text == "delay") *out = TimingRole::Delay;
    else if (text == "slack") *out = TimingRole::Slack;
    else if (text == "uncertainty") *out = TimingRole::Uncertainty;
    else if (text == "multicycle") *out = TimingRole::Multicycle;
    else return false;
    return true;
}

QColor timingRoleColor(TimingRole role, std::optional<bool> pass, const Theme& theme) {
    if (pass.has_value()) {
        return *pass ? theme.pass : theme.fail;
    }
    switch (role) {
        case TimingRole::Setup: return theme.via;
        case TimingRole::Hold: return theme.warn;
        case TimingRole::Delay: return shiftHue(theme.via, 45);
        case TimingRole::Slack: return theme.pass;
        case TimingRole::Uncertainty: return shiftHue(theme.fail, -55);
        case TimingRole::Multicycle: return shiftHue(theme.warn, -20);
    }
    return theme.ink;
}

// ---- TimingDiagramSpec

int TimingDiagramSpec::findLane(const QString& name) const {
    for (int i = 0; i < lanes.size(); ++i) {
        if (lanes[i].name == name) return i;
    }
    return -1;
}

double TimingDiagramSpec::effectiveDurationNs() const {
    if (durationNs.has_value() && std::isfinite(*durationNs) && *durationNs > 0.0) {
        return *durationNs;
    }
    double maxT = 1.0;
    for (const SignalLane& l : lanes) {
        for (const SignalTransition& tr : l.transitions) maxT = std::max(maxT, tr.timeNs);
    }
    for (const TimingRegion& r : regions) maxT = std::max(maxT, std::max(r.startNs, r.endNs));
    for (const TimingArrow& a : arrows) maxT = std::max(maxT, std::max(a.fromTimeNs, a.toTimeNs));
    return maxT;
}

bool TimingDiagramSpec::validate(QString* error) const {
    if (version != kSchemaVersion) {
        if (error) *error = QString("Unsupported timing diagram schema version %1. Expected version %2.")
                                .arg(version)
                                .arg(kSchemaVersion);
        return false;
    }
    if (lanes.isEmpty()) {
        if (error) *error = "Timing diagram has no signal lanes. Add at least one lane.";
        return false;
    }
    QSet<QString> seenNames;
    double latestTime = 0.0;
    for (int i = 0; i < lanes.size(); ++i) {
        const SignalLane& lane = lanes[i];
        if (lane.name.trimmed().isEmpty()) {
            if (error) *error = QString("Lane %1 has an empty name. Provide a unique signal name.").arg(i);
            return false;
        }
        if (seenNames.contains(lane.name)) {
            if (error) *error = QString("Duplicate lane name '%1'. Lane names must be unique.").arg(lane.name);
            return false;
        }
        seenNames.insert(lane.name);

        double prevT = -1.0;
        for (int j = 0; j < lane.transitions.size(); ++j) {
            const SignalTransition& tr = lane.transitions[j];
            if (!std::isfinite(tr.timeNs) || tr.timeNs < 0.0) {
                if (error) *error = QString("Lane '%1' transition %2 has invalid time %3 ns. Time must be finite and >= 0.")
                                        .arg(lane.name)
                                        .arg(j)
                                        .arg(tr.timeNs);
                return false;
            }
            if (j > 0 && tr.timeNs <= prevT) {
                if (error) *error = QString("Lane '%1' transitions must have strictly increasing times (%2 ns after %3 ns).")
                                        .arg(lane.name)
                                        .arg(fmtNs(tr.timeNs), fmtNs(prevT));
                return false;
            }
            if (tr.value.trimmed().isEmpty()) {
                if (error) *error = QString("Lane '%1' transition at %2 ns has an empty value.").arg(lane.name, fmtNs(tr.timeNs));
                return false;
            }
            if ((lane.kind == SignalKind::Clock || lane.kind == SignalKind::Bit) && !isLogicToken(tr.value)) {
                if (error) *error = QString("Lane '%1' (%2) transition at %3 ns has invalid value '%4'. Expected 0, 1, x, or z.")
                                        .arg(lane.name, signalKindName(lane.kind), fmtNs(tr.timeNs), tr.value);
                return false;
            }
            prevT = tr.timeNs;
            latestTime = std::max(latestTime, tr.timeNs);
        }
    }

    for (int i = 0; i < regions.size(); ++i) {
        const TimingRegion& r = regions[i];
        if (!seenNames.contains(r.lane)) {
            if (error) *error = QString("Region %1 references unknown lane '%2'.").arg(i).arg(r.lane);
            return false;
        }
        if (!std::isfinite(r.startNs) || r.startNs < 0.0 || !std::isfinite(r.endNs) || r.endNs < 0.0) {
            if (error) *error = QString("Region %1 on lane '%2' has negative or non-finite time bounds.").arg(i).arg(r.lane);
            return false;
        }
        if (r.endNs < r.startNs) {
            if (error) *error = QString("Region %1 on lane '%2' ends before it starts (%3 ns < %4 ns).")
                                    .arg(i)
                                    .arg(r.lane, fmtNs(r.endNs), fmtNs(r.startNs));
            return false;
        }
        latestTime = std::max(latestTime, r.endNs);
    }

    for (int i = 0; i < arrows.size(); ++i) {
        const TimingArrow& a = arrows[i];
        if (!seenNames.contains(a.fromLane)) {
            if (error) *error = QString("Arrow %1 references unknown source lane '%2'.").arg(i).arg(a.fromLane);
            return false;
        }
        if (!seenNames.contains(a.toLane)) {
            if (error) *error = QString("Arrow %1 references unknown target lane '%2'.").arg(i).arg(a.toLane);
            return false;
        }
        if (!std::isfinite(a.fromTimeNs) || a.fromTimeNs < 0.0 || !std::isfinite(a.toTimeNs) || a.toTimeNs < 0.0) {
            if (error) *error = QString("Arrow %1 has negative or non-finite time endpoint.").arg(i);
            return false;
        }
        latestTime = std::max(latestTime, std::max(a.fromTimeNs, a.toTimeNs));
    }

    if (durationNs.has_value()) {
        if (!std::isfinite(*durationNs) || *durationNs <= 0.0) {
            if (error) *error = "Diagram duration_ns must be a finite number > 0.";
            return false;
        }
        if (*durationNs + kTimeEps < latestTime) {
            if (error) *error = QString("Diagram duration_ns (%1 ns) is shorter than the latest event (%2 ns). "
                                        "Increase duration_ns or omit it to auto-scale.")
                                    .arg(fmtNs(*durationNs), fmtNs(latestTime));
            return false;
        }
    }

    return true;
}

QJsonObject TimingDiagramSpec::toJson() const {
    QJsonObject obj;
    obj.insert("version", version);
    if (!title.isEmpty()) obj.insert("title", title);
    if (!equation.isEmpty()) obj.insert("equation", equation);
    if (durationNs.has_value()) obj.insert("duration_ns", *durationNs);

    QJsonArray lanesArr;
    for (const SignalLane& lane : lanes) {
        QJsonObject lo;
        lo.insert("name", lane.name);
        lo.insert("kind", signalKindName(lane.kind));
        QJsonArray trArr;
        for (const SignalTransition& tr : lane.transitions) {
            QJsonObject to;
            to.insert("time_ns", tr.timeNs);
            to.insert("value", tr.value);
            trArr.append(to);
        }
        lo.insert("transitions", trArr);
        lanesArr.append(lo);
    }
    obj.insert("lanes", lanesArr);

    QJsonArray regionsArr;
    for (const TimingRegion& r : regions) {
        QJsonObject ro;
        ro.insert("lane", r.lane);
        ro.insert("start_ns", r.startNs);
        ro.insert("end_ns", r.endNs);
        if (!r.label.isEmpty()) ro.insert("label", r.label);
        ro.insert("role", timingRoleName(r.role));
        regionsArr.append(ro);
    }
    if (!regionsArr.isEmpty()) obj.insert("regions", regionsArr);

    QJsonArray arrowsArr;
    for (const TimingArrow& a : arrows) {
        QJsonObject ao;
        ao.insert("from_lane", a.fromLane);
        ao.insert("from_time_ns", a.fromTimeNs);
        ao.insert("to_lane", a.toLane);
        ao.insert("to_time_ns", a.toTimeNs);
        if (!a.label.isEmpty()) ao.insert("label", a.label);
        ao.insert("role", timingRoleName(a.role));
        if (a.pass.has_value()) ao.insert("pass", *a.pass);
        arrowsArr.append(ao);
    }
    if (!arrowsArr.isEmpty()) obj.insert("arrows", arrowsArr);

    return obj;
}

bool TimingDiagramSpec::fromJson(const QJsonObject& obj, TimingDiagramSpec* out, QString* error) {
    if (!out) {
        if (error) *error = "Output spec pointer is null.";
        return false;
    }
    static const QSet<QString> kTopKeys{"version", "title", "equation", "duration_ns", "lanes", "regions", "arrows"};
    static const QSet<QString> kLaneKeys{"name", "kind", "transitions"};
    static const QSet<QString> kTransKeys{"time_ns", "value"};
    static const QSet<QString> kRegionKeys{"lane", "start_ns", "end_ns", "label", "role"};
    static const QSet<QString> kArrowKeys{"from_lane", "from_time_ns", "to_lane", "to_time_ns", "label", "role", "pass"};

    if (!checkOnlyKeys(obj, kTopKeys, "timing diagram", error)) return false;

    if (!obj.contains("version") || !obj.value("version").isDouble()) {
        if (error) *error = "Timing diagram requires an integer 'version' field equal to 1.";
        return false;
    }
    const double rawVer = obj.value("version").toDouble();
    if (!std::isfinite(rawVer) || std::floor(rawVer) != rawVer || static_cast<int>(rawVer) != kSchemaVersion) {
        if (error) *error = QString("Unsupported timing diagram schema version '%1'. Expected version %2.")
                                .arg(rawVer)
                                .arg(kSchemaVersion);
        return false;
    }

    TimingDiagramSpec spec;
    spec.version = kSchemaVersion;

    if (obj.contains("title")) {
        const QJsonValue v = obj.value("title");
        if (!v.isString()) {
            if (error) *error = "Field 'title' in timing diagram must be a string.";
            return false;
        }
        spec.title = v.toString();
    }
    if (obj.contains("equation")) {
        const QJsonValue v = obj.value("equation");
        if (!v.isString()) {
            if (error) *error = "Field 'equation' in timing diagram must be a string.";
            return false;
        }
        spec.equation = v.toString();
    }
    if (obj.contains("duration_ns")) {
        const QJsonValue v = obj.value("duration_ns");
        if (!v.isDouble() || !std::isfinite(v.toDouble()) || v.toDouble() <= 0.0) {
            if (error) *error = "Field 'duration_ns' in timing diagram must be a finite number > 0.";
            return false;
        }
        spec.durationNs = v.toDouble();
    }

    if (!obj.contains("lanes") || !obj.value("lanes").isArray()) {
        if (error) *error = "Timing diagram requires a 'lanes' array.";
        return false;
    }
    const QJsonArray lanesArr = obj.value("lanes").toArray();
    for (int i = 0; i < lanesArr.size(); ++i) {
        if (!lanesArr[i].isObject()) {
            if (error) *error = QString("Lane %1 must be a JSON object.").arg(i);
            return false;
        }
        const QJsonObject lo = lanesArr[i].toObject();
        const QString where = QString("lane %1").arg(i);
        if (!checkOnlyKeys(lo, kLaneKeys, where, error)) return false;

        if (!lo.contains("name") || !lo.value("name").isString()) {
            if (error) *error = QString("Missing or non-string 'name' in %1.").arg(where);
            return false;
        }
        if (!lo.contains("kind") || !lo.value("kind").isString()) {
            if (error) *error = QString("Missing or non-string 'kind' in %1.").arg(where);
            return false;
        }
        SignalLane lane;
        lane.name = lo.value("name").toString();
        if (!parseSignalKind(lo.value("kind").toString(), &lane.kind)) {
            if (error) *error = QString("Unknown signal kind '%1' in %2. Expected clock, bit, bus, or valid_window.")
                                    .arg(lo.value("kind").toString(), where);
            return false;
        }
        if (!lo.contains("transitions") || !lo.value("transitions").isArray()) {
            if (error) *error = QString("Missing or non-array 'transitions' in %1.").arg(where);
            return false;
        }
        const QJsonArray trArr = lo.value("transitions").toArray();
        for (int j = 0; j < trArr.size(); ++j) {
            if (!trArr[j].isObject()) {
                if (error) *error = QString("Transition %1 in %2 must be a JSON object.").arg(j).arg(where);
                return false;
            }
            const QJsonObject to = trArr[j].toObject();
            const QString tWhere = QString("lane '%1' transition %2").arg(lane.name).arg(j);
            if (!checkOnlyKeys(to, kTransKeys, tWhere, error)) return false;
            SignalTransition tr;
            if (!readFiniteNonNegDouble(to, "time_ns", tWhere, &tr.timeNs, error)) return false;
            if (!to.contains("value") || !to.value("value").isString()) {
                if (error) *error = QString("Missing or non-string 'value' in %1.").arg(tWhere);
                return false;
            }
            tr.value = to.value("value").toString();
            lane.transitions.append(tr);
        }
        spec.lanes.append(lane);
    }

    if (obj.contains("regions")) {
        if (!obj.value("regions").isArray()) {
            if (error) *error = "Field 'regions' in timing diagram must be an array.";
            return false;
        }
        const QJsonArray regionsArr = obj.value("regions").toArray();
        for (int i = 0; i < regionsArr.size(); ++i) {
            if (!regionsArr[i].isObject()) {
                if (error) *error = QString("Region %1 must be a JSON object.").arg(i);
                return false;
            }
            const QJsonObject ro = regionsArr[i].toObject();
            const QString where = QString("region %1").arg(i);
            if (!checkOnlyKeys(ro, kRegionKeys, where, error)) return false;
            TimingRegion r;
            if (!ro.contains("lane") || !ro.value("lane").isString()) {
                if (error) *error = QString("Missing or non-string 'lane' in %1.").arg(where);
                return false;
            }
            r.lane = ro.value("lane").toString();
            if (!readFiniteNonNegDouble(ro, "start_ns", where, &r.startNs, error)) return false;
            if (!readFiniteNonNegDouble(ro, "end_ns", where, &r.endNs, error)) return false;
            if (ro.contains("label")) {
                if (!ro.value("label").isString()) {
                    if (error) *error = QString("Field 'label' in %1 must be a string.").arg(where);
                    return false;
                }
                r.label = ro.value("label").toString();
            }
            if (!ro.contains("role") || !ro.value("role").isString()) {
                if (error) *error = QString("Missing or non-string 'role' in %1.").arg(where);
                return false;
            }
            if (!parseTimingRole(ro.value("role").toString(), &r.role)) {
                if (error) *error = QString("Unknown timing role '%1' in %2. Expected setup, hold, delay, slack, uncertainty, or multicycle.")
                                        .arg(ro.value("role").toString(), where);
                return false;
            }
            spec.regions.append(r);
        }
    }

    if (obj.contains("arrows")) {
        if (!obj.value("arrows").isArray()) {
            if (error) *error = "Field 'arrows' in timing diagram must be an array.";
            return false;
        }
        const QJsonArray arrowsArr = obj.value("arrows").toArray();
        for (int i = 0; i < arrowsArr.size(); ++i) {
            if (!arrowsArr[i].isObject()) {
                if (error) *error = QString("Arrow %1 must be a JSON object.").arg(i);
                return false;
            }
            const QJsonObject ao = arrowsArr[i].toObject();
            const QString where = QString("arrow %1").arg(i);
            if (!checkOnlyKeys(ao, kArrowKeys, where, error)) return false;
            TimingArrow a;
            if (!ao.contains("from_lane") || !ao.value("from_lane").isString()) {
                if (error) *error = QString("Missing or non-string 'from_lane' in %1.").arg(where);
                return false;
            }
            if (!ao.contains("to_lane") || !ao.value("to_lane").isString()) {
                if (error) *error = QString("Missing or non-string 'to_lane' in %1.").arg(where);
                return false;
            }
            a.fromLane = ao.value("from_lane").toString();
            a.toLane = ao.value("to_lane").toString();
            if (!readFiniteNonNegDouble(ao, "from_time_ns", where, &a.fromTimeNs, error)) return false;
            if (!readFiniteNonNegDouble(ao, "to_time_ns", where, &a.toTimeNs, error)) return false;
            if (ao.contains("label")) {
                if (!ao.value("label").isString()) {
                    if (error) *error = QString("Field 'label' in %1 must be a string.").arg(where);
                    return false;
                }
                a.label = ao.value("label").toString();
            }
            if (!ao.contains("role") || !ao.value("role").isString()) {
                if (error) *error = QString("Missing or non-string 'role' in %1.").arg(where);
                return false;
            }
            if (!parseTimingRole(ao.value("role").toString(), &a.role)) {
                if (error) *error = QString("Unknown timing role '%1' in %2. Expected setup, hold, delay, slack, uncertainty, or multicycle.")
                                        .arg(ao.value("role").toString(), where);
                return false;
            }
            if (ao.contains("pass")) {
                if (!ao.value("pass").isBool()) {
                    if (error) *error = QString("Field 'pass' in %1 must be a boolean.").arg(where);
                    return false;
                }
                a.pass = ao.value("pass").toBool();
            }
            spec.arrows.append(a);
        }
    }

    if (!spec.validate(error)) return false;
    *out = spec;
    return true;
}

// ---- Clock shorthand generator

QList<SignalTransition> makeClockTransitions(double periodNs,
                                             double durationNs,
                                             double dutyCycle,
                                             double phaseNs,
                                             bool startHigh,
                                             QString* error,
                                             bool* ok) {
    if (ok) *ok = false;
    if (error) error->clear();
    if (!validateClockParams(periodNs, dutyCycle, phaseNs, error)) return {};
    if (!std::isfinite(durationNs) || durationNs <= 0.0) {
        if (error) *error = "Clock duration must be a finite number > 0 ns.";
        return {};
    }
    if (durationNs / periodNs > kMaxClockCycles) {
        if (error) *error = QString("Clock duration spans more than %1 cycles; shorten durationNs or increase periodNs.")
                                .arg(kMaxClockCycles);
        return {};
    }

    const double highDur = periodNs * dutyCycle;
    const auto levelAt = [&](double t) -> QString {
        double mod = std::fmod(t - phaseNs, periodNs);
        if (mod < 0.0) mod += periodNs;
        if (std::fabs(mod - periodNs) < kTimeEps) mod = 0.0;
        const bool isHigh = (mod < highDur - kTimeEps);
        return (isHigh != startHigh) ? "1" : "0";
    };

    QList<SignalTransition> out;
    out.append({0.0, levelAt(0.0)});

    const int kMin = static_cast<int>(std::floor((-phaseNs) / periodNs)) - 1;
    const int kMax = static_cast<int>(std::ceil((durationNs - phaseNs) / periodNs)) + 1;
    for (int k = kMin; k <= kMax; ++k) {
        const double rise = phaseNs + k * periodNs;
        const double fall = rise + highDur;
        for (double edge : {rise, fall}) {
            if (edge <= kTimeEps || edge >= durationNs - kTimeEps) continue;
            const QString val = (edge == rise) ? (startHigh ? "0" : "1") : (startHigh ? "1" : "0");
            if (edge <= out.last().timeNs + kTimeEps) continue;
            if (out.last().value == val) continue;
            out.append({edge, val});
        }
    }
    if (ok) *ok = true;
    return out;
}

// ---- Constraint-driven preset builders

std::optional<TimingDiagramSpec> makeSetupDiagram(const SetupDiagramParams& params, QString* error) {
    if (!validateClockParams(params.periodNs, params.dutyCycle, params.launchPhaseNs, error)) return std::nullopt;
    if (!validateNonNegFinite(params.capturePhaseNs, "Capture phase", error)) return std::nullopt;
    if (!validateNonNegFinite(params.launchClkDelayNs, "Launch clock delay", error)) return std::nullopt;
    if (!validateNonNegFinite(params.captureClkDelayNs, "Capture clock delay", error)) return std::nullopt;
    if (!validateNonNegFinite(params.dataDelayNs, "Data delay", error)) return std::nullopt;
    if (!validateNonNegFinite(params.setupTimeNs, "Setup time", error)) return std::nullopt;
    if (!validateNonNegFinite(params.uncertaintyNs, "Uncertainty", error)) return std::nullopt;

    const double launchEdge = params.launchPhaseNs;
    double captureEdge = params.capturePhaseNs;
    while (captureEdge <= launchEdge + kTimeEps) captureEdge += params.periodNs;

    const double launchCkPin = launchEdge + params.launchClkDelayNs;
    const double captureCkPin = captureEdge + params.captureClkDelayNs;
    const double arrival = launchCkPin + params.dataDelayNs;
    const double required = captureCkPin - params.setupTimeNs - params.uncertaintyNs;
    if (required < 0.0) {
        if (error) *error = QString("Setup required time (%1 ns) is negative. Reduce setup time or uncertainty.").arg(fmtNs(required));
        return std::nullopt;
    }
    const double slack = required - arrival;
    const bool pass = slack >= -kTimeEps;

    const double duration = std::max({captureEdge + params.periodNs * 0.65,
                                      captureCkPin + params.periodNs * 0.45,
                                      arrival + params.periodNs * 0.25});

    bool ok = false;
    const QList<SignalTransition> launchClkTr =
        makeClockTransitions(params.periodNs, duration, params.dutyCycle, params.launchPhaseNs, false, error, &ok);
    if (!ok) return std::nullopt;

    const bool separateCapture = (params.captureClockName != params.launchClockName) ||
                                 (std::fabs(params.capturePhaseNs - params.launchPhaseNs) > kTimeEps) ||
                                 (std::fabs(params.captureClkDelayNs - params.launchClkDelayNs) > kTimeEps);
    const QString capLaneName = (separateCapture && params.captureClockName == params.launchClockName)
                                    ? params.captureClockName + " (capture)"
                                    : params.captureClockName;

    TimingDiagramSpec spec;
    spec.durationNs = duration;
    spec.title = QString("Setup Check: %1 -> %2").arg(params.launchClockName, params.captureClockName);
    spec.equation = QString("req = %1 - %2 - %3 = %4 ns  |  arr = %5 ns  |  slack = %6 ns (%7)")
                        .arg(fmtNs(captureCkPin), fmtNs(params.setupTimeNs), fmtNs(params.uncertaintyNs),
                             fmtNs(required), fmtNs(arrival), fmtSignedNs(slack), pass ? "PASS" : "FAIL");

    spec.lanes.append({params.launchClockName, SignalKind::Clock, launchClkTr});
    if (separateCapture) {
        const QList<SignalTransition> capClkTr =
            makeClockTransitions(params.periodNs, duration, params.dutyCycle, params.capturePhaseNs, false, error, &ok);
        if (!ok) return std::nullopt;
        spec.lanes.append({capLaneName, SignalKind::Clock, capClkTr});
    }

    QList<SignalTransition> dataTr;
    if (launchCkPin > kTimeEps) dataTr.append({0.0, "prev"});
    if (arrival > launchCkPin + kTimeEps) {
        dataTr.append({launchCkPin, "x"});
        dataTr.append({arrival, "D(n)"});
    } else {
        dataTr.append({arrival, "D(n)"});
    }
    spec.lanes.append({params.dataName, SignalKind::Bus, dataTr});

    if (params.setupTimeNs > kTimeEps) {
        spec.regions.append({params.dataName, captureCkPin - params.setupTimeNs, captureCkPin, "setup", TimingRole::Setup});
    }
    if (params.uncertaintyNs > kTimeEps) {
        spec.regions.append({params.dataName, required, captureCkPin - params.setupTimeNs, "unc", TimingRole::Uncertainty});
    }

    spec.arrows.append({params.launchClockName, launchEdge, params.dataName, arrival,
                        QString("data = %1 ns").arg(fmtNs(params.dataDelayNs)), TimingRole::Delay, std::nullopt});
    spec.arrows.append({params.dataName, captureCkPin - params.setupTimeNs, separateCapture ? capLaneName : params.launchClockName,
                        captureEdge, QString("setup %1 ns").arg(fmtNs(params.setupTimeNs)), TimingRole::Setup, std::nullopt});
    spec.arrows.append({params.dataName, required, params.dataName, arrival,
                        QString("slack %1 ns").arg(fmtSignedNs(slack)), TimingRole::Slack, pass});

    if (!spec.validate(error)) return std::nullopt;
    return spec;
}

std::optional<TimingDiagramSpec> makeHoldDiagram(const HoldDiagramParams& params, QString* error) {
    if (!validateClockParams(params.periodNs, params.dutyCycle, params.launchPhaseNs, error)) return std::nullopt;
    if (!validateNonNegFinite(params.capturePhaseNs, "Capture phase", error)) return std::nullopt;
    if (!validateNonNegFinite(params.launchClkDelayNs, "Launch clock delay", error)) return std::nullopt;
    if (!validateNonNegFinite(params.captureClkDelayNs, "Capture clock delay", error)) return std::nullopt;
    if (!validateNonNegFinite(params.dataDelayNs, "Data delay", error)) return std::nullopt;
    if (!validateNonNegFinite(params.holdTimeNs, "Hold time", error)) return std::nullopt;
    if (!validateNonNegFinite(params.uncertaintyNs, "Uncertainty", error)) return std::nullopt;

    const double launchEdge = params.launchPhaseNs;
    const double captureEdge = params.capturePhaseNs;
    const double launchCkPin = launchEdge + params.launchClkDelayNs;
    const double captureCkPin = captureEdge + params.captureClkDelayNs;
    const double arrival = launchCkPin + params.dataDelayNs;
    const double required = captureCkPin + params.holdTimeNs + params.uncertaintyNs;
    const double slack = arrival - required;
    const bool pass = slack >= -kTimeEps;

    const double duration = std::max({params.periodNs * 1.15, required + params.periodNs * 0.45, arrival + params.periodNs * 0.35});

    bool ok = false;
    const QList<SignalTransition> launchClkTr =
        makeClockTransitions(params.periodNs, duration, params.dutyCycle, params.launchPhaseNs, false, error, &ok);
    if (!ok) return std::nullopt;

    const bool separateCapture = (params.captureClockName != params.launchClockName) ||
                                 (std::fabs(params.capturePhaseNs - params.launchPhaseNs) > kTimeEps) ||
                                 (std::fabs(params.captureClkDelayNs - params.launchClkDelayNs) > kTimeEps);
    const QString capLaneName = (separateCapture && params.captureClockName == params.launchClockName)
                                    ? params.captureClockName + " (capture)"
                                    : params.captureClockName;

    TimingDiagramSpec spec;
    spec.durationNs = duration;
    spec.title = QString("Hold Check: %1 -> %2").arg(params.launchClockName, params.captureClockName);
    spec.equation = QString("arr = %1 ns  |  req = %2 + %3 + %4 = %5 ns  |  slack = %6 ns (%7)")
                        .arg(fmtNs(arrival), fmtNs(captureCkPin), fmtNs(params.holdTimeNs),
                             fmtNs(params.uncertaintyNs), fmtNs(required), fmtSignedNs(slack), pass ? "PASS" : "FAIL");

    spec.lanes.append({params.launchClockName, SignalKind::Clock, launchClkTr});
    if (separateCapture) {
        const QList<SignalTransition> capClkTr =
            makeClockTransitions(params.periodNs, duration, params.dutyCycle, params.capturePhaseNs, false, error, &ok);
        if (!ok) return std::nullopt;
        spec.lanes.append({capLaneName, SignalKind::Clock, capClkTr});
    }

    QList<SignalTransition> dataTr;
    if (arrival > kTimeEps) {
        dataTr.append({0.0, "D(n-1)"});
        dataTr.append({arrival, "x"});
        const double settled = std::min(duration - 0.1, arrival + std::max(0.2, params.periodNs * 0.08));
        if (settled > arrival + kTimeEps) dataTr.append({settled, "D(n)"});
    } else {
        dataTr.append({0.0, "D(n)"});
    }
    spec.lanes.append({params.dataName, SignalKind::Bus, dataTr});

    if (params.holdTimeNs > kTimeEps) {
        spec.regions.append({params.dataName, captureCkPin, captureCkPin + params.holdTimeNs, "hold", TimingRole::Hold});
    }
    if (params.uncertaintyNs > kTimeEps) {
        spec.regions.append({params.dataName, captureCkPin + params.holdTimeNs, required, "unc", TimingRole::Uncertainty});
    }

    spec.arrows.append({params.launchClockName, launchEdge, params.dataName, arrival,
                        QString("min delay = %1 ns").arg(fmtNs(params.dataDelayNs)), TimingRole::Delay, std::nullopt});
    spec.arrows.append({separateCapture ? capLaneName : params.launchClockName, captureEdge,
                        params.dataName, captureCkPin + params.holdTimeNs,
                        QString("hold %1 ns").arg(fmtNs(params.holdTimeNs)), TimingRole::Hold, std::nullopt});
    spec.arrows.append({params.dataName, required, params.dataName, arrival,
                        QString("slack %1 ns").arg(fmtSignedNs(slack)), TimingRole::Slack, pass});

    if (!spec.validate(error)) return std::nullopt;
    return spec;
}

std::optional<TimingDiagramSpec> makeMulticycleDiagram(const MulticycleDiagramParams& params, QString* error) {
    if (!validateClockParams(params.periodNs, params.dutyCycle, 0.0, error)) return std::nullopt;
    if (params.setupCycles < 1 || params.setupCycles > 16) {
        if (error) *error = "Multicycle setupCycles must be between 1 and 16.";
        return std::nullopt;
    }
    if (params.holdCycles < 0 || params.holdCycles > params.setupCycles) {
        if (error) *error = "Multicycle holdCycles must be between 0 and setupCycles.";
        return std::nullopt;
    }
    if (!validateNonNegFinite(params.dataDelayNs, "Data delay", error)) return std::nullopt;
    if (!validateNonNegFinite(params.setupTimeNs, "Setup time", error)) return std::nullopt;
    if (!validateNonNegFinite(params.holdTimeNs, "Hold time", error)) return std::nullopt;
    if (!validateNonNegFinite(params.uncertaintyNs, "Uncertainty", error)) return std::nullopt;

    const double launchEdge = 0.0;
    const double setupCapEdge = params.setupCycles * params.periodNs;
    const double holdCapEdge = (params.setupCycles - 1 - params.holdCycles) * params.periodNs;
    if (holdCapEdge < 0.0) {
        if (error) *error = "holdCycles moves the hold capture edge before launch time 0 ns.";
        return std::nullopt;
    }
    const double arrival = launchEdge + params.dataDelayNs;
    const double setupReq = setupCapEdge - params.setupTimeNs - params.uncertaintyNs;
    if (setupReq < 0.0) {
        if (error) *error = "Multicycle setup required time is negative. Reduce setup time or uncertainty.";
        return std::nullopt;
    }
    const double setupSlack = setupReq - arrival;
    const bool pass = setupSlack >= -kTimeEps;
    const double duration = std::max(setupCapEdge + params.periodNs * 0.7, arrival + params.periodNs * 0.35);

    bool ok = false;
    const QList<SignalTransition> clkTr =
        makeClockTransitions(params.periodNs, duration, params.dutyCycle, 0.0, false, error, &ok);
    if (!ok) return std::nullopt;

    TimingDiagramSpec spec;
    spec.durationNs = duration;
    spec.title = QString("Multicycle Path: setup=%1, hold=%2").arg(params.setupCycles).arg(params.holdCycles);
    spec.equation = QString("setup_cap = %1T (%2 ns), hold_cap = %3T (%4 ns)  |  req = %5 ns, arr = %6 ns  |  slack = %7 ns (%8)")
                        .arg(params.setupCycles)
                        .arg(fmtNs(setupCapEdge))
                        .arg(params.setupCycles - 1 - params.holdCycles)
                        .arg(fmtNs(holdCapEdge))
                        .arg(fmtNs(setupReq), fmtNs(arrival), fmtSignedNs(setupSlack), pass ? "PASS" : "FAIL");

    spec.lanes.append({params.launchClockName, SignalKind::Clock, clkTr});
    const QString capLaneName = (params.captureClockName == params.launchClockName)
                                    ? params.captureClockName + " (capture)"
                                    : params.captureClockName;
    spec.lanes.append({capLaneName, SignalKind::Clock, clkTr});
    spec.lanes.append({params.dataName, SignalKind::Bus, {{0.0, "x"}, {arrival, "D(n)"}}});

    if (params.setupTimeNs > kTimeEps) {
        spec.regions.append({params.dataName, setupCapEdge - params.setupTimeNs, setupCapEdge, "setup", TimingRole::Setup});
    }
    if (params.holdTimeNs > kTimeEps) {
        spec.regions.append({params.dataName, holdCapEdge, holdCapEdge + params.holdTimeNs, "hold", TimingRole::Hold});
    }

    spec.arrows.append({params.launchClockName, launchEdge, capLaneName, setupCapEdge,
                        QString("%1 cycles (%2 ns)").arg(params.setupCycles).arg(fmtNs(setupCapEdge)),
                        TimingRole::Multicycle, std::nullopt});
    spec.arrows.append({params.launchClockName, launchEdge, params.dataName, arrival,
                        QString("data %1 ns").arg(fmtNs(params.dataDelayNs)), TimingRole::Delay, std::nullopt});
    spec.arrows.append({params.dataName, setupReq, params.dataName, arrival,
                        QString("slack %1 ns").arg(fmtSignedNs(setupSlack)), TimingRole::Slack, pass});

    if (!spec.validate(error)) return std::nullopt;
    return spec;
}

std::optional<TimingDiagramSpec> makeFalsePathDiagram(const FalsePathDiagramParams& params, QString* error) {
    if (!validateClockParams(params.fromPeriodNs, 0.5, 0.0, error)) return std::nullopt;
    if (!validateClockParams(params.toPeriodNs, 0.5, params.toPhaseNs, error)) return std::nullopt;
    if (!validateNonNegFinite(params.dataDelayNs, "Data delay", error)) return std::nullopt;
    if (params.fromClockName.trimmed().isEmpty() || params.toClockName.trimmed().isEmpty() || params.dataName.trimmed().isEmpty()) {
        if (error) *error = "Clock and data lane names must not be empty.";
        return std::nullopt;
    }

    const double duration = std::max({params.fromPeriodNs * 1.5, params.toPeriodNs * 2.0 + params.toPhaseNs,
                                      params.dataDelayNs + params.toPeriodNs * 0.6});
    bool ok = false;
    const QList<SignalTransition> srcClk =
        makeClockTransitions(params.fromPeriodNs, duration, 0.5, 0.0, false, error, &ok);
    if (!ok) return std::nullopt;
    const QList<SignalTransition> dstClk =
        makeClockTransitions(params.toPeriodNs, duration, 0.5, params.toPhaseNs, false, error, &ok);
    if (!ok) return std::nullopt;

    const QString toLane = (params.toClockName == params.fromClockName)
                               ? params.toClockName + " (to)"
                               : params.toClockName;

    TimingDiagramSpec spec;
    spec.durationNs = duration;
    spec.title = QString("False Path: %1 -> %2 (excluded)").arg(params.fromClockName, params.toClockName);
    spec.equation = QString("set_false_path -from [get_clocks %1] -to [get_clocks %2]%3")
                        .arg(params.fromClockName, params.toClockName,
                             params.reason.trimmed().isEmpty() ? QString() : QString("  # %1").arg(params.reason.trimmed()));

    spec.lanes.append({params.fromClockName, SignalKind::Clock, srcClk});
    spec.lanes.append({toLane, SignalKind::Clock, dstClk});
    spec.lanes.append({params.dataName, SignalKind::ValidWindow,
                       {{0.0, "x"}, {params.dataDelayNs, "CDC data"}, {std::min(duration, params.dataDelayNs + params.fromPeriodNs * 0.55), "x"}}});

    const double nextDstEdge = params.toPhaseNs + params.toPeriodNs;
    spec.regions.append({params.dataName, params.toPhaseNs, std::min(duration, nextDstEdge), "no check", TimingRole::Uncertainty});
    spec.arrows.append({params.fromClockName, 0.0, params.dataName, params.dataDelayNs,
                        "excluded path", TimingRole::Delay, std::nullopt});
    spec.arrows.append({params.dataName, params.dataDelayNs, toLane, params.toPhaseNs + params.toPeriodNs,
                        "ignored (false path)", TimingRole::Uncertainty, std::nullopt});

    if (!spec.validate(error)) return std::nullopt;
    return spec;
}

std::optional<TimingDiagramSpec> makeInputOutputDelayDiagram(const InputOutputDelayDiagramParams& params, QString* error) {
    if (!validateClockParams(params.periodNs, params.dutyCycle, 0.0, error)) return std::nullopt;
    if (!validateNonNegFinite(params.inputDelayMinNs, "Input delay min", error)) return std::nullopt;
    if (!validateNonNegFinite(params.inputDelayMaxNs, "Input delay max", error)) return std::nullopt;
    if (!validateNonNegFinite(params.inToRegDelayNs, "Input-to-reg delay", error)) return std::nullopt;
    if (!validateNonNegFinite(params.regToOutDelayNs, "Reg-to-output delay", error)) return std::nullopt;
    if (!validateNonNegFinite(params.outputDelayMaxNs, "Output delay max", error)) return std::nullopt;
    if (params.inputDelayMaxNs < params.inputDelayMinNs) {
        if (error) *error = "inputDelayMaxNs must be >= inputDelayMinNs.";
        return std::nullopt;
    }
    if (params.outputDelayMaxNs > params.periodNs) {
        if (error) *error = QString("outputDelayMaxNs (%1 ns) exceeds periodNs (%2 ns); required time would be negative.")
                                .arg(fmtNs(params.outputDelayMaxNs), fmtNs(params.periodNs));
        return std::nullopt;
    }

    const double inArrival = params.inputDelayMaxNs + params.inToRegDelayNs;
    const double inSlack = params.periodNs - inArrival;
    const double outReq = params.periodNs - params.outputDelayMaxNs;
    const double outSlack = outReq - params.regToOutDelayNs;
    const bool inPass = inSlack >= -kTimeEps;
    const bool outPass = outSlack >= -kTimeEps;

    const double duration = std::max({params.periodNs * 1.4, inArrival + params.periodNs * 0.25,
                                      params.regToOutDelayNs + params.periodNs * 0.3});
    bool ok = false;
    const QList<SignalTransition> clkTr =
        makeClockTransitions(params.periodNs, duration, params.dutyCycle, 0.0, false, error, &ok);
    if (!ok) return std::nullopt;

    TimingDiagramSpec spec;
    spec.durationNs = duration;
    spec.title = QString("I/O Delays relative to %1 (T = %2 ns)").arg(params.clockName, fmtNs(params.periodNs));
    spec.equation = QString("in_slack = %1 - (%2 + %3) = %4 ns (%5)  |  out_slack = (%1 - %6) - %7 = %8 ns (%9)")
                        .arg(fmtNs(params.periodNs), fmtNs(params.inputDelayMaxNs), fmtNs(params.inToRegDelayNs),
                             fmtSignedNs(inSlack), inPass ? "PASS" : "FAIL",
                             fmtNs(params.outputDelayMaxNs), fmtNs(params.regToOutDelayNs),
                             fmtSignedNs(outSlack), outPass ? "PASS" : "FAIL");

    spec.lanes.append({params.clockName, SignalKind::Clock, clkTr});
    QList<SignalTransition> inTr;
    if (params.inputDelayMinNs > kTimeEps) inTr.append({0.0, "prev"});
    inTr.append({params.inputDelayMinNs, "x"});
    if (params.inputDelayMaxNs > params.inputDelayMinNs + kTimeEps) {
        inTr.append({params.inputDelayMaxNs, "IN valid"});
    } else {
        inTr.last().value = "IN valid";
    }
    spec.lanes.append({params.inputPortName, SignalKind::ValidWindow, inTr});

    QList<SignalTransition> outTr;
    if (params.regToOutDelayNs > kTimeEps) outTr.append({0.0, "x"});
    outTr.append({params.regToOutDelayNs, "OUT valid"});
    spec.lanes.append({params.outputPortName, SignalKind::ValidWindow, outTr});

    spec.regions.append({params.inputPortName, params.inputDelayMinNs, params.inputDelayMaxNs, "in_delay", TimingRole::Uncertainty});
    spec.regions.append({params.outputPortName, outReq, params.periodNs, "out_delay", TimingRole::Setup});

    spec.arrows.append({params.clockName, 0.0, params.inputPortName, params.inputDelayMaxNs,
                        QString("in_dly max %1").arg(fmtNs(params.inputDelayMaxNs)), TimingRole::Delay, std::nullopt});
    spec.arrows.append({params.inputPortName, params.periodNs, params.inputPortName, inArrival,
                        QString("in slack %1").arg(fmtSignedNs(inSlack)), TimingRole::Slack, inPass});
    spec.arrows.append({params.outputPortName, outReq, params.outputPortName, params.regToOutDelayNs,
                        QString("out slack %1").arg(fmtSignedNs(outSlack)), TimingRole::Slack, outPass});

    if (!spec.validate(error)) return std::nullopt;
    return spec;
}

// ---- Pure rendering / export functions

QImage renderTimingDiagram(const TimingDiagramSpec& spec, const QSize& size, const Theme& theme, QString* error) {
    if (!checkExportInputs(spec, size, error)) return {};
    const DiagramLayout lay = computeLayout(spec, size, theme);
    QImage img(size, QImage::Format_ARGB32);
    img.fill(theme.canvas);
    QPainter p(&img);
    paintDiagram(p, spec, lay, theme, {});
    return img;
}

QString timingDiagramToSvg(const TimingDiagramSpec& spec, const QSize& size, const Theme& theme, QString* error) {
    if (!checkExportInputs(spec, size, error)) return {};
    const DiagramLayout lay = computeLayout(spec, size, theme);
    return emitSvg(spec, lay, theme);
}

bool exportTimingDiagramSvg(const TimingDiagramSpec& spec,
                            const QString& path,
                            const QSize& size,
                            const Theme& theme,
                            QString* error) {
    if (path.trimmed().isEmpty()) {
        if (error) *error = "SVG export path is empty.";
        return false;
    }
    const QString svg = timingDiagramToSvg(spec, size, theme, error);
    if (svg.isEmpty()) return false;

    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (error) *error = QString("Could not open '%1' for writing: %2").arg(path, file.errorString());
        return false;
    }
    const QByteArray utf8 = svg.toUtf8();
    if (file.write(utf8) != utf8.size()) {
        file.cancelWriting();
        if (error) *error = QString("Failed writing SVG data to '%1': %2").arg(path, file.errorString());
        return false;
    }
    if (!file.commit()) {
        if (error) *error = QString("Could not commit SVG file '%1': %2").arg(path, file.errorString());
        return false;
    }
    return true;
}

bool exportTimingDiagramPng(const TimingDiagramSpec& spec,
                            const QString& path,
                            const QSize& size,
                            const Theme& theme,
                            QString* error) {
    if (path.trimmed().isEmpty()) {
        if (error) *error = "PNG export path is empty.";
        return false;
    }
    const QImage img = renderTimingDiagram(spec, size, theme, error);
    if (img.isNull()) return false;

    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (error) *error = QString("Could not open '%1' for writing: %2").arg(path, file.errorString());
        return false;
    }
    if (!img.save(&file, "PNG")) {
        file.cancelWriting();
        if (error) *error = QString("Failed encoding PNG image to '%1'.").arg(path);
        return false;
    }
    if (!file.commit()) {
        if (error) *error = QString("Could not commit PNG file '%1': %2").arg(path, file.errorString());
        return false;
    }
    return true;
}

// ---- TimingDiagramWidget

TimingDiagramWidget::TimingDiagramWidget(QWidget* parent) : QWidget(parent) {
    setMouseTracking(true);
    setAccessibleName("Timing diagram");
    setMinimumSize(minimumSizeHint());
    connect(Theme::notifier(), SIGNAL(changed()), this, SLOT(update()));
}

bool TimingDiagramWidget::setSpec(const TimingDiagramSpec& spec, QString* error) {
    QString err;
    if (!spec.validate(&err)) {
        lastError_ = err;
        if (error) *error = err;
        return false;
    }
    spec_ = spec;
    hasSpec_ = true;
    lastError_.clear();
    hovered_ = {};
    update();
    return true;
}

void TimingDiagramWidget::clear() {
    spec_ = TimingDiagramSpec{};
    hasSpec_ = false;
    lastError_.clear();
    hovered_ = {};
    setToolTip({});
    update();
}

TimingHit TimingDiagramWidget::hitTest(const QPointF& pos) const {
    if (!hasSpec_ || width() <= 0 || height() <= 0) return {};
    const DiagramLayout lay = computeLayout(spec_, size(), Theme::current());
    // Prefer arrow labels and shafts over background regions
    for (const ArrowGeom& ag : lay.arrows) {
        if (ag.labelRect.adjusted(-2, -2, 2, 2).contains(pos) ||
            pointToSegmentDist(pos, ag.shaftStart, ag.shaftEnd) <= 7.0) {
            return {TimingHit::Kind::Arrow, ag.index, ag.tooltip};
        }
    }
    for (const RegionGeom& rg : lay.regions) {
        if (rg.rect.adjusted(-2, -2, 2, 2).contains(pos)) {
            return {TimingHit::Kind::Region, rg.index, rg.tooltip};
        }
    }
    return {};
}

QString TimingDiagramWidget::tooltipAt(const QPointF& pos) const {
    return hitTest(pos).tooltip;
}

QSize TimingDiagramWidget::resolveExportSize(const QSize& requested, QString* error) const {
    if (!requested.isNull()) {
        if (requested.width() <= 0 || requested.height() <= 0) {
            if (error) *error = QString("Export size %1x%2 is invalid. Both width and height must be positive.")
                                    .arg(requested.width())
                                    .arg(requested.height());
            return {};
        }
        return requested;
    }
    if (width() > 0 && height() > 0) return size();
    return sizeHint();
}

QImage TimingDiagramWidget::renderToImage(const QSize& size) const {
    const QSize target = (!size.isNull() && size.width() > 0 && size.height() > 0)
                             ? size
                             : ((width() > 0 && height() > 0) ? this->size() : sizeHint());
    const Theme& t = Theme::current();
    if (!hasSpec_) {
        QImage blank(target, QImage::Format_ARGB32);
        blank.fill(t.canvas);
        QPainter p(&blank);
        p.setPen(t.muted);
        p.drawText(blank.rect(), Qt::AlignCenter, "No timing diagram");
        return blank;
    }
    return renderTimingDiagram(spec_, target, t, nullptr);
}

bool TimingDiagramWidget::exportSvg(const QString& path, const QSize& size, QString* error) const {
    if (!hasSpec_) {
        if (error) *error = "No timing diagram is loaded to export.";
        return false;
    }
    const QSize target = resolveExportSize(size, error);
    if (!target.isValid()) return false;
    return exportTimingDiagramSvg(spec_, path, target, Theme::current(), error);
}

bool TimingDiagramWidget::exportPng(const QString& path, const QSize& size, QString* error) const {
    if (!hasSpec_) {
        if (error) *error = "No timing diagram is loaded to export.";
        return false;
    }
    const QSize target = resolveExportSize(size, error);
    if (!target.isValid()) return false;
    return exportTimingDiagramPng(spec_, path, target, Theme::current(), error);
}

bool TimingDiagramWidget::event(QEvent* ev) {
    if (ev->type() == QEvent::ToolTip) {
        auto* he = static_cast<QHelpEvent*>(ev);
        const QString tip = tooltipAt(he->pos());
        if (!tip.isEmpty()) QToolTip::showText(he->globalPos(), tip, this);
        else QToolTip::hideText();
        ev->accept();
        return true;
    }
    return QWidget::event(ev);
}

void TimingDiagramWidget::paintEvent(QPaintEvent*) {
    const Theme& t = Theme::current();
    QPainter p(this);
    if (!hasSpec_) {
        p.fillRect(rect(), t.canvas);
        p.setPen(t.muted);
        p.drawText(rect(), Qt::AlignCenter, "No timing diagram");
        return;
    }
    const DiagramLayout lay = computeLayout(spec_, size(), t);
    paintDiagram(p, spec_, lay, t, hovered_);
}

void TimingDiagramWidget::mouseMoveEvent(QMouseEvent* ev) {
    const TimingHit hit = hitTest(ev->position());
    if (hit.kind != hovered_.kind || hit.index != hovered_.index) {
        hovered_ = hit;
        setToolTip(hit.tooltip);
        if (!hit.tooltip.isEmpty()) {
            QToolTip::showText(ev->globalPosition().toPoint(), hit.tooltip, this);
        } else {
            QToolTip::hideText();
        }
        update();
    }
    QWidget::mouseMoveEvent(ev);
}

void TimingDiagramWidget::leaveEvent(QEvent* ev) {
    if (hovered_.kind != TimingHit::Kind::None) {
        hovered_ = {};
        QToolTip::hideText();
        update();
    }
    QWidget::leaveEvent(ev);
}

}  // namespace app
