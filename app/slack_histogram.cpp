#include "app/slack_histogram.h"

#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>

namespace app {

namespace {

// Returns the clock/group contributing the most failing endpoints (or most endpoints when none fail),
// breaking ties by worst slack, then alphabetically.
QString dominantTag(const QList<SlackEndpoint>& endpoints,
                    const QList<int>& indices,
                    bool byClock) {
    struct Stats {
        int failing = 0;
        int total = 0;
        double worst = std::numeric_limits<double>::infinity();
    };
    std::map<QString, Stats> table;
    for (int idx : indices) {
        const SlackEndpoint& ep = endpoints[idx];
        const QString tag = (byClock ? ep.clock : ep.group).trimmed();
        if (tag.isEmpty()) continue;
        Stats& st = table[tag];
        ++st.total;
        if (ep.slackNs < 0.0) ++st.failing;
        st.worst = std::min(st.worst, ep.slackNs);
    }
    if (table.empty()) return {};
    bool anyFail = false;
    for (const auto& [k, st] : table) {
        if (st.failing > 0) {
            anyFail = true;
            break;
        }
    }
    QString best;
    Stats bestStats;
    for (const auto& [k, st] : table) {
        if (best.isEmpty()) {
            best = k;
            bestStats = st;
            continue;
        }
        if (anyFail) {
            if (st.failing != bestStats.failing) {
                if (st.failing > bestStats.failing) {
                    best = k;
                    bestStats = st;
                }
                continue;
            }
        } else if (st.total != bestStats.total) {
            if (st.total > bestStats.total) {
                best = k;
                bestStats = st;
            }
            continue;
        }
        if (st.worst < bestStats.worst - 1e-12) {
            best = k;
            bestStats = st;
        }
    }
    return best;
}

double roundStep(double rawStep) {
    const double safe = std::max(rawStep, 1e-9);
    const double ten = std::pow(10.0, std::floor(std::log10(safe)));
    for (double m : {1.0, 2.0, 5.0, 10.0}) {
        if (m * ten >= safe) return m * ten;
    }
    return 10.0 * ten;
}

double cleanEdge(int64_t k, double step) {
    return k == 0 ? 0.0 : double(k) * step;
}

int64_t floorDiv(double value, double step) {
    return static_cast<int64_t>(std::floor(value / step));
}

QString fmtPct(double pct) {
    return QString::number(pct, 'f', pct >= 10.0 || pct == 0.0 ? 0 : 1) + "%";
}

}  // namespace

QJsonObject SlackBin::toJson() const {
    return {
        {"from_ns", fromNs},
        {"to_ns", toNs},
        {"count", count()},
        {"failing", failing},
    };
}

QList<SlackBin> buildSlackBins(const QList<SlackEndpoint>& endpoints,
                               int targetBins,
                               QString* error,
                               bool* ok) {
    if (ok) *ok = false;
    if (error) error->clear();

    if (targetBins < 1 || targetBins > 200) {
        if (error) *error = QString("Bin count %1 is out of range. Choose between 1 and 200 bins.").arg(targetBins);
        return {};
    }
    if (endpoints.isEmpty()) {
        if (ok) *ok = true;
        return {};
    }

    double low = endpoints.first().slackNs;
    double high = low;
    for (const SlackEndpoint& ep : endpoints) {
        if (!std::isfinite(ep.slackNs)) {
            if (error) *error = QString("Endpoint '%1' has a non-finite slack value.").arg(ep.name);
            return {};
        }
        low = std::min(low, ep.slackNs);
        high = std::max(high, ep.slackNs);
    }

    // Choose a round step in {1, 2, 5, 10} * 10^n. Because every edge is an integer multiple k * step,
    // k = 0 gives exact 0.0, so failing (< 0) and passing (>= 0) endpoints never share a bin.
    double span = high - low;
    if (span <= 0.0) {
        span = std::max(std::fabs(low) * 0.2, 0.1);
    }
    double step = roundStep(span / targetBins);
    if (!std::isfinite(step) || std::fabs(low / step) > 1e15 || std::fabs(high / step) > 1e15) {
        if (error) *error = "Slack range is too far from zero to build exact zero-aligned bins.";
        return {};
    }

    int64_t kMin = floorDiv(low, step);
    int64_t kMax = floorDiv(high, step) + 1;
    // Keep all-fail distributions bounded at 0.0 (never inventing a positive-slack edge above 0.0).
    if (high < 0.0 && kMax > 0) kMax = 0;
    // Guard against pathological range compression producing huge empty bin arrays.
    while (kMax - kMin > 240) {
        step = roundStep(step * 2.0);
        kMin = floorDiv(low, step);
        kMax = floorDiv(high, step) + 1;
        if (high < 0.0 && kMax > 0) kMax = 0;
    }
    if (kMax <= kMin) kMax = kMin + 1;
    // Single edge check: guarantee strict containment of all points, with 0.0 never straddled.
    while (cleanEdge(kMin, step) > low) --kMin;
    while (cleanEdge(kMax, step) <= high && !(high < 0.0 && kMax == 0)) ++kMax;

    QList<SlackBin> bins;
    bins.reserve(static_cast<int>(kMax - kMin));
    for (int64_t k = kMin; k < kMax; ++k) {
        SlackBin b;
        b.fromNs = cleanEdge(k, step);
        b.toNs = cleanEdge(k + 1, step);
        b.failing = (b.toNs <= 0.0);
        bins.append(b);
    }

    for (int i = 0; i < endpoints.size(); ++i) {
        const double v = endpoints[i].slackNs;
        int placed = -1;
        if (v < 0.0) {
            int lastFail = -1;
            for (int b = 0; b < bins.size(); ++b) {
                if (!bins[b].failing) break;
                lastFail = b;
                if (v >= bins[b].fromNs && v < bins[b].toNs) {
                    placed = b;
                    break;
                }
            }
            if (placed < 0 && lastFail >= 0) placed = lastFail;
        } else {
            int lastPass = -1;
            for (int b = 0; b < bins.size(); ++b) {
                if (bins[b].failing) continue;
                lastPass = b;
                if (v >= bins[b].fromNs && v < bins[b].toNs) {
                    placed = b;
                    break;
                }
            }
            if (placed < 0 && lastPass >= 0) placed = lastPass;
        }
        if (placed >= 0) bins[placed].endpointIndices.append(i);
    }

    if (ok) *ok = true;
    return bins;
}

SlackSummary summarizeSlackSkew(const QList<SlackEndpoint>& endpoints,
                                const QList<SlackBin>& bins,
                                int selectedBin) {
    SlackSummary s;
    if (endpoints.isEmpty()) {
        s.scope = "none";
        s.text = "No constrained endpoints.";
        return s;
    }

    QList<int> allIndices;
    allIndices.reserve(endpoints.size());
    double worst = endpoints.first().slackNs;
    double best = worst;
    int failing = 0;
    for (int i = 0; i < endpoints.size(); ++i) {
        const double v = endpoints[i].slackNs;
        allIndices.append(i);
        worst = std::min(worst, v);
        best = std::max(best, v);
        if (v < 0.0) ++failing;
    }
    s.globalCount = endpoints.size();
    s.globalFailing = failing;
    s.globalFailPct = 100.0 * double(failing) / double(s.globalCount);
    s.globalWorstNs = worst;
    s.globalBestNs = best;
    s.globalSpreadNs = best - worst;
    s.globalTopClock = dominantTag(endpoints, allIndices, true);
    s.globalTopGroup = dominantTag(endpoints, allIndices, false);

    // Count how many endpoints share the global top clock/group among failing endpoints (to distinguish local vs global skew).
    int topClockFail = 0, topGroupFail = 0;
    int failingBins = 0;
    for (const SlackBin& b : bins) {
        if (b.failing && b.count() > 0) ++failingBins;
    }
    for (const SlackEndpoint& ep : endpoints) {
        if (ep.slackNs >= 0.0) continue;
        if (!s.globalTopClock.isEmpty() && ep.clock.trimmed() == s.globalTopClock) ++topClockFail;
        if (!s.globalTopGroup.isEmpty() && ep.group.trimmed() == s.globalTopGroup) ++topGroupFail;
    }

    const QString topParts = [&s] {
        QStringList parts;
        if (!s.globalTopClock.isEmpty()) parts << QString("clock %1").arg(s.globalTopClock);
        if (!s.globalTopGroup.isEmpty()) parts << QString("group %1").arg(s.globalTopGroup);
        return parts.join(" / ");
    }();

    if (selectedBin >= 0 && selectedBin < bins.size()) {
        const SlackBin& b = bins[selectedBin];
        s.hasLocal = true;
        s.localBin = selectedBin;
        s.localFromNs = b.fromNs;
        s.localToNs = b.toNs;
        s.localCount = b.count();
        int lFail = 0;
        double lMin = std::numeric_limits<double>::infinity();
        double lMax = -std::numeric_limits<double>::infinity();
        for (int idx : b.endpointIndices) {
            const double v = endpoints[idx].slackNs;
            if (v < 0.0) ++lFail;
            lMin = std::min(lMin, v);
            lMax = std::max(lMax, v);
        }
        s.localFailing = lFail;
        s.localFailPct = s.localCount > 0 ? (100.0 * double(lFail) / double(s.localCount)) : 0.0;
        s.localSpreadNs = s.localCount > 0 ? (lMax - lMin) : 0.0;
        s.localTopClock = dominantTag(endpoints, b.endpointIndices, true);
        s.localTopGroup = dominantTag(endpoints, b.endpointIndices, false);
    }

    if (failing == 0) {
        s.scope = "clean";
        if (s.hasLocal) {
            const QString localTag = !s.localTopClock.isEmpty() ? s.localTopClock
                                     : (!s.localTopGroup.isEmpty() ? s.localTopGroup : QString("none"));
            s.text = QString("Global: 0% failing (%1 pts, spread %2 ns). Local bin [%3, %4): %5 pts, spread %6 ns, top %7.")
                         .arg(s.globalCount)
                         .arg(s.globalSpreadNs, 0, 'f', 3)
                         .arg(s.localFromNs, 0, 'g', 4)
                         .arg(s.localToNs, 0, 'g', 4)
                         .arg(s.localCount)
                         .arg(s.localSpreadNs, 0, 'f', 3)
                         .arg(localTag);
        } else {
            s.text = QString("Global: all %1 pass (worst %2 ns, best %3 ns, spread %4 ns%5).")
                         .arg(s.globalCount)
                         .arg(s.globalWorstNs, 0, 'f', 3)
                         .arg(s.globalBestNs, 0, 'f', 3)
                         .arg(s.globalSpreadNs, 0, 'f', 3)
                         .arg(topParts.isEmpty() ? QString() : QString(", tightest %1").arg(topParts));
        }
        return s;
    }

    const bool localBinHoldsHalf = s.hasLocal && s.localFailing > 0 && (s.localFailing * 2 >= failing);
    const bool singleClockDominates = !s.globalTopClock.isEmpty() && (topClockFail * 5 >= failing * 3) && (topClockFail < failing || failingBins <= 2);
    const bool singleGroupDominates = !s.globalTopGroup.isEmpty() && (topGroupFail * 5 >= failing * 3);
    const bool concentrated = localBinHoldsHalf || (failingBins == 1) || (s.globalFailPct <= 35.0 && (singleClockDominates || singleGroupDominates));

    s.scope = concentrated ? "local" : "global";
    if (s.hasLocal) {
        const QString localTop = [&s] {
            QStringList parts;
            if (!s.localTopClock.isEmpty()) parts << QString("clock %1").arg(s.localTopClock);
            if (!s.localTopGroup.isEmpty()) parts << QString("group %1").arg(s.localTopGroup);
            return parts.isEmpty() ? QString("no tag") : parts.join(" / ");
        }();
        s.text = QString("%1 skew: bin [%2, %3) has %4/%5 (%6 failing, spread %7 ns, %8); global %9/%10 (%11 failing, spread %12 ns%13).")
                     .arg(concentrated ? "Local" : "Global")
                     .arg(s.localFromNs, 0, 'g', 4)
                     .arg(s.localToNs, 0, 'g', 4)
                     .arg(s.localCount)
                     .arg(s.globalCount)
                     .arg(fmtPct(s.localFailPct))
                     .arg(s.localSpreadNs, 0, 'f', 3)
                     .arg(localTop)
                     .arg(s.globalFailing)
                     .arg(s.globalCount)
                     .arg(fmtPct(s.globalFailPct))
                     .arg(s.globalSpreadNs, 0, 'f', 3)
                     .arg(topParts.isEmpty() ? QString() : QString(", top %1").arg(topParts));
    } else {
        s.text = QString("%1 skew: %2/%3 failing (%4, spread %5 ns%6). Click a bin to compare local vs global.")
                     .arg(concentrated ? "Local" : "Global")
                     .arg(s.globalFailing)
                     .arg(s.globalCount)
                     .arg(fmtPct(s.globalFailPct))
                     .arg(s.globalSpreadNs, 0, 'f', 3)
                     .arg(topParts.isEmpty() ? QString() : QString(", top %1").arg(topParts));
    }
    return s;
}

// ---- SlackHistogram widget

SlackHistogram::SlackHistogram(QWidget* parent) : QWidget(parent) {
    setFocusPolicy(Qt::StrongFocus);
    setAccessibleName("Slack histogram");
    setToolTip("End points by slack. Click a bar, or use Left/Right arrows, to select its endpoints.");
    setMinimumHeight(128);
    connect(Theme::notifier(), SIGNAL(changed()), this, SLOT(update()));
}

QColor SlackHistogram::failingColor(const Theme& theme) {
    return theme.fail;
}

QColor SlackHistogram::passingColor(const Theme& theme) {
    return theme.pass;
}

QColor SlackHistogram::selectedColor(const Theme& theme) {
    // Yellow fill derived from theme.warn so it adapts cleanly to dark and light themes.
    return theme.dark ? theme.warn : theme.warn.lighter(145);
}

QColor SlackHistogram::selectedOutlineColor(const Theme& theme) {
    return theme.dark ? theme.window.darker(200) : theme.ink;
}

bool SlackHistogram::setEndpoints(const QList<SlackEndpoint>& endpoints, int targetBins, QString* error) {
    QString err;
    bool ok = false;
    const QList<SlackBin> built = buildSlackBins(endpoints, targetBins, &err, &ok);
    if (!ok) {
        lastError_ = err;
        if (error) *error = err;
        return false;
    }
    lastError_.clear();
    endpoints_ = endpoints;
    slackBins_ = built;
    bins_ = QJsonArray();
    for (const SlackBin& b : slackBins_) bins_.append(b.toJson());
    chosen_ = -1;
    refreshSummary();
    update();
    return true;
}

void SlackHistogram::setBins(const QJsonArray& bins) {
    endpoints_.clear();
    slackBins_.clear();
    bins_ = bins;
    lastError_.clear();
    for (const QJsonValue& v : bins) {
        const QJsonObject o = v.toObject();
        SlackBin b;
        b.fromNs = o.value("from_ns").toDouble();
        b.toNs = o.value("to_ns").toDouble();
        b.failing = (b.toNs <= 1e-12);
        const QJsonArray eps = o.value("endpoints").toArray();
        for (const QJsonValue& ev : eps) {
            if (!ev.isObject()) continue;
            const QJsonObject eo = ev.toObject();
            SlackEndpoint ep;
            ep.name = eo.value("name").toString();
            ep.slackNs = eo.value("slack_ns").toDouble();
            ep.clock = eo.value("clock").toString();
            ep.group = eo.value("group").toString();
            b.endpointIndices.append(endpoints_.size());
            endpoints_.append(ep);
        }
        slackBins_.append(b);
    }
    chosen_ = -1;
    refreshSummary();
    update();
}

int SlackHistogram::plotBottom() const {
    return height() - 36;
}

int SlackHistogram::plotHeight() const {
    return std::max(24, height() - 54);
}

QRect SlackHistogram::slotRect(int bin) const {
    if (bin < 0 || bin >= bins_.size()) return {};
    const int n = std::max<int>(1, bins_.size());
    const int w = std::max(1, (width() - 8) / n);
    const int h = plotHeight();
    return {4 + bin * w, plotBottom() - h, std::max(1, w - 2), h};
}

QRect SlackHistogram::barRect(int bin) const {
    if (bin < 0 || bin >= bins_.size()) return {};
    int most = 1;
    for (const QJsonValue& v : bins_) most = std::max(most, v.toObject().value("count").toInt());
    const QRect slot = slotRect(bin);
    const int count = bins_[bin].toObject().value("count").toInt();
    const int tall = count > 0 ? std::max(4, slot.height() * count / most) : 0;
    return {slot.left(), slot.bottom() - tall + 1, slot.width(), tall};
}

int SlackHistogram::binAtX(double x) const {
    if (bins_.isEmpty()) return -1;
    const int n = bins_.size();
    const int w = std::max(1, (width() - 8) / n);
    const int idx = static_cast<int>(std::floor((x - 4.0) / w));
    if (idx < 0 || idx >= n) return -1;
    return idx;
}

void SlackHistogram::choose(int bin) {
    if (bin < 0 || bin >= bins_.size()) return;
    chosen_ = bin;
    refreshSummary();
    update();
    emit binChosen(bin);
    emit binEndpointsSelected(bin, selectedEndpointNames(), selectedEndpointBoxes());
}

void SlackHistogram::clearSelection() {
    if (chosen_ == -1) return;
    chosen_ = -1;
    refreshSummary();
    update();
}

QStringList SlackHistogram::selectedEndpointNames() const {
    QStringList names;
    if (chosen_ < 0 || chosen_ >= slackBins_.size()) return names;
    for (int idx : slackBins_[chosen_].endpointIndices) {
        if (idx >= 0 && idx < endpoints_.size()) names.append(endpoints_[idx].name);
    }
    return names;
}

QList<QRectF> SlackHistogram::selectedEndpointBoxes() const {
    QList<QRectF> boxes;
    if (chosen_ < 0 || chosen_ >= slackBins_.size()) return boxes;
    for (int idx : slackBins_[chosen_].endpointIndices) {
        if (idx >= 0 && idx < endpoints_.size()) {
            const QRectF& b = endpoints_[idx].boxUm;
            if (!b.isEmpty() && b.isValid()) boxes.append(b);
        }
    }
    return boxes;
}

void SlackHistogram::refreshSummary() {
    if (!endpoints_.isEmpty()) {
        summary_ = summarizeSlackSkew(endpoints_, slackBins_, chosen_);
    } else if (bins_.isEmpty()) {
        summary_ = SlackSummary();
        summary_.text = "No constrained endpoints.";
    } else {
        int total = 0, failing = 0;
        for (const QJsonValue& v : bins_) {
            const QJsonObject o = v.toObject();
            const int c = o.value("count").toInt();
            total += c;
            if (o.value("to_ns").toDouble() <= 1e-12) failing += c;
        }
        summary_ = SlackSummary();
        summary_.globalCount = total;
        summary_.globalFailing = failing;
        summary_.globalFailPct = total > 0 ? (100.0 * failing / total) : 0.0;
        summary_.globalWorstNs = bins_.first().toObject().value("from_ns").toDouble();
        summary_.globalBestNs = bins_.last().toObject().value("to_ns").toDouble();
        summary_.globalSpreadNs = summary_.globalBestNs - summary_.globalWorstNs;
        summary_.scope = failing == 0 ? "clean" : "global";
        summary_.text = chosen_ >= 0 && chosen_ < bins_.size()
                            ? QString("Bin [%1, %2) ns: %3 endpoints; global %4/%5 failing.")
                                  .arg(bins_[chosen_].toObject().value("from_ns").toDouble(), 0, 'g', 4)
                                  .arg(bins_[chosen_].toObject().value("to_ns").toDouble(), 0, 'g', 4)
                                  .arg(bins_[chosen_].toObject().value("count").toInt())
                                  .arg(failing)
                                  .arg(total)
                            : QString("Global: %1/%2 failing (%3). Click a bar to inspect.")
                                  .arg(failing)
                                  .arg(total)
                                  .arg(fmtPct(summary_.globalFailPct));
    }
    setToolTip(summary_.text);
    emit guidanceChanged(summary_.text);
}

void SlackHistogram::paintEvent(QPaintEvent*) {
    const Theme& t = Theme::current();
    QPainter p(this);
    p.fillRect(rect(), t.field);
    QFont f = font();
    f.setPixelSize(10);
    p.setFont(f);

    if (bins_.isEmpty()) {
        p.setPen(t.muted);
        p.drawText(rect(), Qt::AlignCenter, "No constrained endpoints");
        return;
    }

    const QColor failCol = failingColor(t);
    const QColor passCol = passingColor(t);
    const QColor selCol = selectedColor(t);
    const QColor selOutline = selectedOutlineColor(t);
    const int bottom = plotBottom();
    const int top = bottom - plotHeight();

    // Draw bars
    for (int k = 0; k < bins_.size(); ++k) {
        const QJsonObject b = bins_[k].toObject();
        const QRect slot = slotRect(k);
        const QRect r = barRect(k);
        const bool fails = b.value("to_ns").toDouble() <= 1e-12;
        const bool selected = (k == chosen_);
        const int count = b.value("count").toInt();

        if (r.height() > 0) {
            p.fillRect(r, selected ? selCol : (fails ? failCol : passCol));
            if (selected) {
                p.setPen(QPen(selOutline, 2));
                p.drawRect(r.adjusted(0, 0, -1, -1));
            } else if (fails && r.height() > 4) {
                // Non-colour cue: cap failing bars with ink line.
                p.fillRect(r.adjusted(0, 0, 0, -r.height() + 3), t.ink);
            }
        }
        if (selected) {
            p.setPen(QPen(selOutline, 1, Qt::DashLine));
            p.drawRect(slot.adjusted(0, 0, -1, -1));
        }
        if (count > 0 && slot.width() >= 12) {
            p.setPen(t.ink);
            p.drawText(QRect(slot.left() - 6, std::max(0, r.top() - 14), slot.width() + 12, 13),
                       Qt::AlignCenter, QString::number(count));
        }
    }

    // Highlight the exact 0.0 ns boundary when present between two bins
    for (int k = 0; k < bins_.size(); ++k) {
        const QJsonObject b = bins_[k].toObject();
        const double fromNs = b.value("from_ns").toDouble();
        const double toNs = b.value("to_ns").toDouble();
        if (std::fabs(fromNs) <= 1e-12) {
            const int zx = slotRect(k).left() - 1;
            p.setPen(QPen(t.ink, 1, Qt::DashLine));
            p.drawLine(zx, top, zx, bottom);
            if (width() >= 160) {
                p.drawText(QRect(zx - 18, bottom + 2, 36, 13), Qt::AlignCenter, "0 ns");
            }
            break;
        }
        if (k + 1 == bins_.size() && std::fabs(toNs) <= 1e-12) {
            const int zx = slotRect(k).right() + 1;
            p.setPen(QPen(t.ink, 1, Qt::DashLine));
            p.drawLine(zx, top, zx, bottom);
            break;
        }
    }

    // Worst / best axis labels
    p.setPen(t.muted);
    const QRect scale(4, bottom + 2, width() - 8, 14);
    const double minEdge = bins_.first().toObject().value("from_ns").toDouble();
    const double maxEdge = bins_.last().toObject().value("to_ns").toDouble();
    p.drawText(scale, Qt::AlignLeft, QString::number(minEdge, 'g', 4) + " ns (worst)");
    p.drawText(scale, Qt::AlignRight, QString::number(maxEdge, 'g', 4) + " ns (best)");

    // Local vs global slack-skew guidance strip
    if (!summary_.text.isEmpty()) {
        p.setPen(summary_.scope == "local" ? t.warn : (summary_.scope == "clean" ? t.pass : t.ink));
        const QString elided = p.fontMetrics().elidedText(summary_.text, Qt::ElideRight, width() - 8);
        p.drawText(QRect(4, height() - 17, width() - 8, 15), Qt::AlignLeft | Qt::AlignVCenter, elided);
    }
}

void SlackHistogram::mousePressEvent(QMouseEvent* e) {
    const int bin = binAtX(e->position().x());
    if (bin >= 0) choose(bin);
}

void SlackHistogram::keyPressEvent(QKeyEvent* e) {
    if (bins_.isEmpty()) {
        QWidget::keyPressEvent(e);
        return;
    }
    if (e->key() == Qt::Key_Left) {
        choose(chosen_ < 0 ? 0 : std::max(0, chosen_ - 1));
    } else if (e->key() == Qt::Key_Right) {
        choose(chosen_ < 0 ? 0 : std::min(static_cast<int>(bins_.size()) - 1, chosen_ + 1));
    } else if (e->key() == Qt::Key_Home) {
        choose(0);
    } else if (e->key() == Qt::Key_End) {
        choose(static_cast<int>(bins_.size()) - 1);
    } else {
        QWidget::keyPressEvent(e);
    }
}

}  // namespace app
