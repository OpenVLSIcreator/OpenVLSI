#include "app/wave_search.h"

#include "app/theme.h"
#include "sim/calc.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPushButton>
#include <QVariant>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace app {

namespace {

[[noreturn]] void refuse(const std::string& why) { throw std::runtime_error(why); }

bool sameX(double a, double b) {
    const double scale = std::max(std::abs(a), std::abs(b));
    return std::abs(a - b) <= 64.0 * std::numeric_limits<double>::epsilon() * scale;
}

bool usesThreshold(SearchMode m) {
    return m != SearchMode::LocalMin && m != SearchMode::LocalMax && m != SearchMode::XState && m != SearchMode::ZState;
}

bool usesTolerance(SearchMode m) {
    return m == SearchMode::Equal || m == SearchMode::NotEqual;
}

double parseFiniteSi(const QString& text, const char* what) {
    const std::string raw = text.trimmed().toStdString();
    if (raw.empty()) refuse(std::string(what) + " is empty; enter a finite number");
    const double v = sim::siNumber(raw);
    if (!std::isfinite(v)) refuse(std::string(what) + " must be a finite number");
    return v;
}

void sortAndDeduplicateAnalog(std::vector<WaveHit>& hits) {
    std::stable_sort(hits.begin(), hits.end(), [](const WaveHit& a, const WaveHit& b) { return a.x < b.x; });
    std::vector<WaveHit> unique;
    unique.reserve(hits.size());
    for (const WaveHit& h : hits) {
        if (!unique.empty() && sameX(unique.back().x, h.x)) continue;
        unique.push_back(h);
    }
    hits.swap(unique);
}

void sortAndDeduplicateDigital(std::vector<WaveHit>& hits) {
    std::stable_sort(hits.begin(), hits.end(), [](const WaveHit& a, const WaveHit& b) { return a.time < b.time; });
    std::vector<WaveHit> unique;
    unique.reserve(hits.size());
    for (const WaveHit& h : hits) {
        if (!unique.empty() && unique.back().time == h.time) continue;
        unique.push_back(h);
    }
    hits.swap(unique);
}

struct ParsedDigitalValue {
    enum class Base { Bits, Hex, Real };
    Base base = Base::Bits;
    std::string normalized;
};

std::string stripLeadingZeros(const std::string& s) {
    size_t pos = 0;
    while (pos + 1 < s.size() && s[pos] == '0') ++pos;
    return s.substr(pos);
}

bool allCharsIn(const std::string& s, const char* allowed) {
    if (s.empty()) return false;
    for (char c : s) {
        bool ok = false;
        for (const char* p = allowed; *p; ++p) {
            if (c == *p) { ok = true; break; }
        }
        if (!ok) return false;
    }
    return true;
}

ParsedDigitalValue parseDigitalTarget(const QString& rawInput, int width) {
    std::string s = rawInput.trimmed().toStdString();
    if (s.empty()) refuse("value search needs a bit or hex value");
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));

    if (s[0] == 'r') {
        if (s.size() == 1) refuse("real value literal after 'r' is empty");
        return {ParsedDigitalValue::Base::Real, s};
    }

    // Verilog-style sized literal: e.g. 4'hA, 8'b01010101
    const size_t tick = s.find('\'');
    if (tick != std::string::npos) {
        if (tick == 0 || tick + 2 >= s.size()) refuse("malformed sized literal '" + s + "'; use e.g. 4'hA or 4'b1010");
        for (size_t i = 0; i < tick; ++i) {
            if (!std::isdigit(static_cast<unsigned char>(s[i]))) refuse("literal width must be digits in '" + s + "'");
        }
        const int litWidth = std::stoi(s.substr(0, tick));
        if (litWidth <= 0) refuse("literal width must be positive in '" + s + "'");
        const char base = s[tick + 1];
        std::string digits = s.substr(tick + 2);
        digits.erase(std::remove(digits.begin(), digits.end(), '_'), digits.end());
        if (base == 'h') {
            if (!allCharsIn(digits, "0123456789abcdefxz")) refuse("invalid hex literal '" + s + "'");
            return {ParsedDigitalValue::Base::Hex, stripLeadingZeros(digits)};
        }
        if (base == 'b') {
            if (!allCharsIn(digits, "01xz")) refuse("invalid binary literal '" + s + "'");
            return {ParsedDigitalValue::Base::Bits, stripLeadingZeros(digits)};
        }
        refuse("unsupported literal base in '" + s + "'; use 'b for binary or 'h for hex");
    }

    if (s.size() >= 2 && s[0] == '0' && s[1] == 'x') {
        std::string digits = s.substr(2);
        digits.erase(std::remove(digits.begin(), digits.end(), '_'), digits.end());
        if (!allCharsIn(digits, "0123456789abcdefxz")) refuse("invalid hex literal '" + s + "'");
        return {ParsedDigitalValue::Base::Hex, stripLeadingZeros(digits)};
    }
    if (s.size() >= 2 && s[0] == '0' && s[1] == 'b') {
        std::string digits = s.substr(2);
        digits.erase(std::remove(digits.begin(), digits.end(), '_'), digits.end());
        if (!allCharsIn(digits, "01xz")) refuse("invalid binary literal '" + s + "'");
        return {ParsedDigitalValue::Base::Bits, stripLeadingZeros(digits)};
    }

    s.erase(std::remove(s.begin(), s.end(), '_'), s.end());
    if (static_cast<int>(s.size()) == width && allCharsIn(s, "01xz")) {
        return {ParsedDigitalValue::Base::Bits, stripLeadingZeros(s)};
    }
    if (allCharsIn(s, "0123456789abcdefxz")) {
        return {ParsedDigitalValue::Base::Hex, stripLeadingZeros(s)};
    }
    refuse("invalid digital value '" + s + "'; use 0/1/x/z bits (0b...) or hex digits (0x...)");
}

bool digitalValueMatches(const std::string& vcdValue, const ParsedDigitalValue& target) {
    if (vcdValue.empty()) return false;
    if (target.base == ParsedDigitalValue::Base::Real) return vcdValue == target.normalized;
    if (vcdValue[0] == 'r') return false;
    if (target.base == ParsedDigitalValue::Base::Bits) return stripLeadingZeros(vcdValue) == target.normalized;
    return stripLeadingZeros(flow::toHex(vcdValue)) == target.normalized;
}

}  // namespace

QString searchModeName(SearchMode mode) {
    switch (mode) {
        case SearchMode::Equal: return "==";
        case SearchMode::NotEqual: return "!=";
        case SearchMode::Less: return "<";
        case SearchMode::LessEqual: return "<=";
        case SearchMode::Greater: return ">";
        case SearchMode::GreaterEqual: return ">=";
        case SearchMode::RisingEdge: return "rising_edge";
        case SearchMode::FallingEdge: return "falling_edge";
        case SearchMode::AnyEdge: return "any_edge";
        case SearchMode::LocalMin: return "local_min";
        case SearchMode::LocalMax: return "local_max";
        case SearchMode::XState: return "x_state";
        case SearchMode::ZState: return "z_state";
    }
    refuse("unknown search mode");
}

SearchMode parseSearchMode(const QString& text) {
    const QString k = text.trimmed().toLower();
    if (k == "==" || k == "eq") return SearchMode::Equal;
    if (k == "!=" || k == "ne") return SearchMode::NotEqual;
    if (k == "<" || k == "lt") return SearchMode::Less;
    if (k == "<=" || k == "le") return SearchMode::LessEqual;
    if (k == ">" || k == "gt") return SearchMode::Greater;
    if (k == ">=" || k == "ge") return SearchMode::GreaterEqual;
    if (k == "rising_edge" || k == "rising") return SearchMode::RisingEdge;
    if (k == "falling_edge" || k == "falling") return SearchMode::FallingEdge;
    if (k == "any_edge" || k == "either") return SearchMode::AnyEdge;
    if (k == "local_min") return SearchMode::LocalMin;
    if (k == "local_max") return SearchMode::LocalMax;
    if (k == "x_state" || k == "x") return SearchMode::XState;
    if (k == "z_state" || k == "z") return SearchMode::ZState;
    refuse("unknown search mode '" + text.toStdString() + "'");
}

WaveSearchResult searchAnalog(const std::vector<double>& xs, const std::vector<double>& ys, const AnalogSearchQuery& query) {
    if (xs.empty() || ys.empty()) refuse("cannot search an empty trace");
    if (xs.size() != ys.size()) refuse("trace x and y lengths do not match");
    if (query.mode == SearchMode::XState || query.mode == SearchMode::ZState) {
        refuse("x_state and z_state apply only to digital signals, not analog traces");
    }
    if (usesThreshold(query.mode) && !std::isfinite(query.threshold)) {
        refuse("search threshold must be a finite number");
    }
    if (!std::isfinite(query.tolerance) || query.tolerance < 0.0) {
        refuse("search tolerance must be a finite number and not negative");
    }

    WaveSearchResult out;
    const double thr = query.threshold;
    const double tol = query.tolerance;

    switch (query.mode) {
        case SearchMode::Equal:
        case SearchMode::NotEqual:
        case SearchMode::Less:
        case SearchMode::LessEqual:
        case SearchMode::Greater:
        case SearchMode::GreaterEqual: {
            for (size_t k = 0; k < xs.size(); ++k) {
                const double x = xs[k], y = ys[k];
                if (!std::isfinite(x) || !std::isfinite(y)) continue;
                bool match = false;
                if (query.mode == SearchMode::Equal) match = std::abs(y - thr) <= tol;
                else if (query.mode == SearchMode::NotEqual) match = std::abs(y - thr) > tol;
                else if (query.mode == SearchMode::Less) match = y < thr;
                else if (query.mode == SearchMode::LessEqual) match = y <= thr;
                else if (query.mode == SearchMode::Greater) match = y > thr;
                else if (query.mode == SearchMode::GreaterEqual) match = y >= thr;
                if (match) out.hits.push_back({x, y, 0, "value", {}});
            }
            break;
        }
        case SearchMode::RisingEdge:
        case SearchMode::FallingEdge:
        case SearchMode::AnyEdge: {
            for (size_t k = 1; k < xs.size(); ++k) {
                const double x0 = xs[k - 1], x1 = xs[k], y0 = ys[k - 1], y1 = ys[k];
                if (!std::isfinite(x0) || !std::isfinite(x1) || !std::isfinite(y0) || !std::isfinite(y1)) continue;
                // Same crossing convention as Plot::markerInfo (app/plot.cpp).
                const double a = y0 - thr, b = y1 - thr;
                const bool rising = a < 0.0 && b >= 0.0;
                const bool falling = a > 0.0 && b <= 0.0;
                if (!((rising && query.mode != SearchMode::FallingEdge) || (falling && query.mode != SearchMode::RisingEdge))) continue;
                double hx = x0;
                if (x1 != x0) {
                    const double denom = a - b;
                    const double frac = std::isfinite(denom) ? (a / denom) : ((0.5 * a) / (0.5 * a - 0.5 * b));
                    hx = x0 + (x1 - x0) * std::clamp(frac, 0.0, 1.0);
                }
                if (std::isfinite(hx)) out.hits.push_back({hx, thr, 0, rising ? "rising" : "falling", {}});
            }
            break;
        }
        case SearchMode::LocalMin:
        case SearchMode::LocalMax: {
            // Split on non-finite samples so NaN/Inf never fabricates an extremum; compress flat plateaus to one hit.
            const bool wantMax = query.mode == SearchMode::LocalMax;
            struct Sample { double x, y; };
            std::vector<Sample> run;
            auto flushRun = [&] {
                for (size_t i = 0; i < run.size();) {
                    size_t j = i;
                    while (j + 1 < run.size() && run[j + 1].y == run[i].y) ++j;
                    if (i > 0 && j + 1 < run.size()) {
                        const bool hit = wantMax ? (run[i - 1].y < run[i].y && run[j + 1].y < run[j].y)
                                                 : (run[i - 1].y > run[i].y && run[j + 1].y > run[j].y);
                        if (hit) out.hits.push_back({run[i].x, run[i].y, 0, wantMax ? "local_max" : "local_min", {}});
                    }
                    i = j + 1;
                }
                run.clear();
            };
            for (size_t k = 0; k < xs.size(); ++k) {
                if (!std::isfinite(xs[k]) || !std::isfinite(ys[k])) flushRun();
                else run.push_back({xs[k], ys[k]});
            }
            flushRun();
            break;
        }
        case SearchMode::XState:
        case SearchMode::ZState:
            break;
    }

    sortAndDeduplicateAnalog(out.hits);
    return out;
}

WaveSearchResult searchDigital(const flow::Vcd& vcd, const std::string& signalName, const DigitalSearchQuery& query) {
    const flow::VcdSignal* sig = nullptr;
    for (const auto& s : vcd.vars) {
        if (s.name == signalName) { sig = &s; break; }
    }
    if (!sig) refuse("no signal '" + signalName + "' in VCD");

    const bool supported = query.mode == SearchMode::Equal || query.mode == SearchMode::NotEqual ||
                           query.mode == SearchMode::XState || query.mode == SearchMode::ZState ||
                           query.mode == SearchMode::RisingEdge || query.mode == SearchMode::FallingEdge ||
                           query.mode == SearchMode::AnyEdge;
    if (!supported) {
        refuse("mode '" + searchModeName(query.mode).toStdString() + "' applies only to analog traces");
    }
    if (sig->width > 1 && (query.mode == SearchMode::RisingEdge || query.mode == SearchMode::FallingEdge)) {
        refuse("rising_edge and falling_edge apply only to 1-bit signals; use any_edge or a value search for buses");
    }

    std::optional<ParsedDigitalValue> target;
    if (query.mode == SearchMode::Equal || query.mode == SearchMode::NotEqual) {
        target = parseDigitalTarget(query.value, sig->width);
    }

    WaveSearchResult out;
    const auto it = vcd.changes.find(sig->code);
    if (it == vcd.changes.end() || it->second.empty()) return out;

    // Work on a timestamp-ordered view without mutating the caller's VCD.
    std::vector<const flow::VcdChange*> ordered;
    ordered.reserve(it->second.size());
    for (const auto& c : it->second) ordered.push_back(&c);
    std::stable_sort(ordered.begin(), ordered.end(), [](const flow::VcdChange* a, const flow::VcdChange* b) { return a->time < b->time; });

    auto makeHit = [&](const flow::VcdChange& c, const QString& kind) {
        double y = std::numeric_limits<double>::quiet_NaN();
        if (sig->width == 1 && (c.value == "0" || c.value == "1")) y = (c.value == "1") ? 1.0 : 0.0;
        const QString text = QString::fromStdString((!c.value.empty() && c.value[0] == 'r') ? c.value : flow::toHex(c.value));
        return WaveHit{static_cast<double>(c.time), y, c.time, kind, text};
    };

    for (size_t k = 0; k < ordered.size(); ++k) {
        const flow::VcdChange& c = *ordered[k];
        if (query.mode == SearchMode::Equal) {
            if (digitalValueMatches(c.value, *target)) out.hits.push_back(makeHit(c, "value"));
        } else if (query.mode == SearchMode::NotEqual) {
            if (!digitalValueMatches(c.value, *target)) out.hits.push_back(makeHit(c, "value"));
        } else if (query.mode == SearchMode::XState) {
            if (!c.value.empty() && c.value[0] != 'r' && c.value.find('x') != std::string::npos) out.hits.push_back(makeHit(c, "x"));
        } else if (query.mode == SearchMode::ZState) {
            if (!c.value.empty() && c.value[0] != 'r' && c.value.find('z') != std::string::npos) out.hits.push_back(makeHit(c, "z"));
        } else if (k > 0) {
            const std::string& prev = ordered[k - 1]->value;
            const std::string& cur = c.value;
            if (sig->width == 1) {
                const bool rising = prev == "0" && cur == "1";
                const bool falling = prev == "1" && cur == "0";
                if ((rising && query.mode != SearchMode::FallingEdge) || (falling && query.mode != SearchMode::RisingEdge)) {
                    out.hits.push_back(makeHit(c, rising ? "rising" : "falling"));
                }
            } else if (query.mode == SearchMode::AnyEdge) {
                const bool isRealPrev = !prev.empty() && prev[0] == 'r';
                const bool isRealCur = !cur.empty() && cur[0] == 'r';
                const bool changed = (isRealPrev || isRealCur) ? (prev != cur) : (stripLeadingZeros(prev) != stripLeadingZeros(cur));
                if (changed) out.hits.push_back(makeHit(c, "edge"));
            }
        }
    }

    sortAndDeduplicateDigital(out.hits);
    return out;
}

std::optional<double> snapToNearestTransition(double cursor, const std::vector<double>& transitions, double maxWindow, TieBreak tieBreak) {
    if (!std::isfinite(cursor)) refuse("cursor position must be a finite number");
    if (std::isnan(maxWindow) || maxWindow < 0.0) refuse("snap window must not be negative");

    std::optional<double> best;
    double bestDist = 0.0;
    for (const double t : transitions) {
        if (!std::isfinite(t)) continue;
        const double d = std::abs(t - cursor);
        if (d > maxWindow) continue;
        if (!best || d < bestDist || (d == bestDist && (tieBreak == TieBreak::Earlier ? t < *best : t > *best))) {
            best = t;
            bestDist = d;
        }
    }
    return best;
}

double stepFixedDelta(double cursor, double delta, double xMin, double xMax, int direction) {
    if (!std::isfinite(cursor)) refuse("cursor position must be a finite number");
    if (!std::isfinite(delta) || delta <= 0.0) refuse("step size must be a finite positive number");
    if (!std::isfinite(xMin) || !std::isfinite(xMax) || xMin > xMax) refuse("step bounds must be finite with xMin <= xMax");
    if (direction == 0) refuse("step direction must be negative or positive");
    const double next = cursor + (direction > 0 ? delta : -delta);
    return std::clamp(next, xMin, xMax);
}

int nextHit(const std::vector<WaveHit>& hits, double cursor, bool wrap) {
    if (!std::isfinite(cursor)) refuse("cursor position must be a finite number");
    if (hits.empty()) return -1;
    const auto it = std::upper_bound(hits.begin(), hits.end(), cursor, [](double c, const WaveHit& h) { return c < h.x; });
    if (it != hits.end()) return static_cast<int>(it - hits.begin());
    return wrap ? 0 : static_cast<int>(hits.size() - 1);
}

int prevHit(const std::vector<WaveHit>& hits, double cursor, bool wrap) {
    if (!std::isfinite(cursor)) refuse("cursor position must be a finite number");
    if (hits.empty()) return -1;
    const auto it = std::lower_bound(hits.begin(), hits.end(), cursor, [](const WaveHit& h, double c) { return h.x < c; });
    if (it != hits.begin()) return static_cast<int>(std::prev(it) - hits.begin());
    return wrap ? static_cast<int>(hits.size() - 1) : 0;
}

void paintHits(QPainter& p, const QRectF& stripRect, double x0, double x1, bool logX,
               const std::vector<WaveHit>& hits, int activeIndex, const QColor& color) {
    if (!stripRect.isValid() || !(x1 > x0) || hits.empty()) return;
    if (logX && (x0 <= 0.0 || x1 <= 0.0)) return;
    const double u0 = logX ? std::log10(x0) : x0;
    const double u1 = logX ? std::log10(x1) : x1;
    const double span = u1 - u0;
    if (!(span > 0.0) || !std::isfinite(span)) return;

    QColor base = color.isValid() ? color : Theme::current().warn;
    if (!base.isValid()) base = QColor("#d9a441");
    QColor subtle = base;
    subtle.setAlpha(185);
    QColor guide = base;
    guide.setAlpha(95);

    p.save();
    p.setClipRect(stripRect);
    const double tickLen = std::min(8.0, stripRect.height() * 0.25);
    for (size_t i = 0; i < hits.size(); ++i) {
        const double x = hits[i].x;
        if (!std::isfinite(x) || x < x0 || x > x1 || (logX && x <= 0.0)) continue;
        const double u = logX ? std::log10(x) : x;
        const double px = stripRect.left() + (u - u0) / span * stripRect.width();
        const bool active = static_cast<int>(i) == activeIndex;
        if (active) {
            p.setPen(QPen(guide, 1.0, Qt::DashLine));
            p.drawLine(QPointF(px, stripRect.top()), QPointF(px, stripRect.bottom()));
        }
        p.setPen(QPen(active ? base : subtle, active ? 2.0 : 1.2));
        p.drawLine(QPointF(px, stripRect.top()), QPointF(px, stripRect.top() + tickLen));
        p.drawLine(QPointF(px, stripRect.bottom() - tickLen), QPointF(px, stripRect.bottom()));
        p.setPen(Qt::NoPen);
        p.setBrush(active ? base : subtle);
        const double r = active ? 3.5 : 2.3;
        p.drawEllipse(QPointF(px, stripRect.top() + tickLen * 0.5), r, r);
    }
    p.restore();
}

// ---- WaveSearchBar

WaveSearchBar::WaveSearchBar(QWidget* parent) : QWidget(parent) {
    setAccessibleName("Waveform search bar");
    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(4, 2, 4, 2);
    layout->setSpacing(4);

    modeCombo_ = new QComboBox(this);
    modeCombo_->setAccessibleName("Search mode");
    modeCombo_->setProperty("api", "waveform_search");
    struct ModeItem { const char* label; SearchMode mode; };
    static const ModeItem kModes[] = {
        {"Rising edge", SearchMode::RisingEdge},
        {"Falling edge", SearchMode::FallingEdge},
        {"Any edge", SearchMode::AnyEdge},
        {"Equals (==)", SearchMode::Equal},
        {"Not equal (!=)", SearchMode::NotEqual},
        {"Less (<)", SearchMode::Less},
        {"Less or equal (<=)", SearchMode::LessEqual},
        {"Greater (>)", SearchMode::Greater},
        {"Greater or equal (>=)", SearchMode::GreaterEqual},
        {"Local min", SearchMode::LocalMin},
        {"Local max", SearchMode::LocalMax},
        {"X state", SearchMode::XState},
        {"Z state", SearchMode::ZState},
    };
    for (const ModeItem& item : kModes) {
        modeCombo_->addItem(QString::fromLatin1(item.label), static_cast<int>(item.mode));
    }

    queryEdit_ = new QLineEdit(this);
    queryEdit_->setAccessibleName("Search threshold or value");
    queryEdit_->setPlaceholderText("Threshold or value (e.g. 0.5, 0xA)");
    queryEdit_->setProperty("api", "waveform_search");

    tolEdit_ = new QLineEdit("0", this);
    tolEdit_->setAccessibleName("Search tolerance");
    tolEdit_->setPlaceholderText("Tol");
    tolEdit_->setMaximumWidth(64);
    tolEdit_->setProperty("api", "waveform_search");

    prevButton_ = new QPushButton("Prev", this);
    prevButton_->setAccessibleName("Previous hit");
    prevButton_->setProperty("api", "waveform_search");

    nextButton_ = new QPushButton("Next", this);
    nextButton_->setAccessibleName("Next hit");
    nextButton_->setProperty("api", "waveform_search");

    markAllButton_ = new QPushButton("Mark All", this);
    markAllButton_->setAccessibleName("Mark all hits");
    markAllButton_->setProperty("api", "waveform_search");

    countLabel_ = new QLabel("No hits", this);
    countLabel_->setAccessibleName("Hit count");
    countLabel_->setMinimumWidth(84);

    snapButton_ = new QPushButton("Snap", this);
    snapButton_->setCheckable(true);
    snapButton_->setAccessibleName("Snap to transition");
    snapButton_->setProperty("api", "waveform_snap");

    deltaEdit_ = new QLineEdit(this);
    deltaEdit_->setAccessibleName("Step delta");
    deltaEdit_->setPlaceholderText(QString::fromUtf8("\u0394t"));
    deltaEdit_->setMaximumWidth(72);
    deltaEdit_->setProperty("api", "waveform_step");

    stepBackButton_ = new QPushButton(QString::fromUtf8("-\u0394"), this);
    stepBackButton_->setAccessibleName("Step backward");
    stepBackButton_->setProperty("api", "waveform_step");

    stepFwdButton_ = new QPushButton(QString::fromUtf8("+\u0394"), this);
    stepFwdButton_->setAccessibleName("Step forward");
    stepFwdButton_->setProperty("api", "waveform_step");

    layout->addWidget(modeCombo_);
    layout->addWidget(queryEdit_, 1);
    layout->addWidget(tolEdit_);
    layout->addWidget(prevButton_);
    layout->addWidget(nextButton_);
    layout->addWidget(markAllButton_);
    layout->addWidget(countLabel_);
    layout->addSpacing(6);
    layout->addWidget(snapButton_);
    layout->addWidget(deltaEdit_);
    layout->addWidget(stepBackButton_);
    layout->addWidget(stepFwdButton_);

    connect(modeCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) { syncFieldStates(); });
    connect(queryEdit_, &QLineEdit::returnPressed, this, &WaveSearchBar::searchRequested);
    connect(tolEdit_, &QLineEdit::returnPressed, this, &WaveSearchBar::searchRequested);
    connect(prevButton_, &QPushButton::clicked, this, &WaveSearchBar::prevRequested);
    connect(nextButton_, &QPushButton::clicked, this, &WaveSearchBar::nextRequested);
    connect(markAllButton_, &QPushButton::clicked, this, &WaveSearchBar::markAllRequested);
    connect(snapButton_, &QPushButton::toggled, this, &WaveSearchBar::snapToggled);
    connect(stepBackButton_, &QPushButton::clicked, this, [this] { emit stepRequested(-1); });
    connect(stepFwdButton_, &QPushButton::clicked, this, [this] { emit stepRequested(1); });

    syncFieldStates();
}

void WaveSearchBar::syncFieldStates() {
    const SearchMode m = mode();
    queryEdit_->setEnabled(usesThreshold(m));
    tolEdit_->setVisible(usesTolerance(m));
}

SearchMode WaveSearchBar::mode() const {
    return static_cast<SearchMode>(modeCombo_->currentData().toInt());
}

void WaveSearchBar::setMode(SearchMode mode) {
    const int idx = modeCombo_->findData(static_cast<int>(mode));
    if (idx >= 0) modeCombo_->setCurrentIndex(idx);
    syncFieldStates();
}

QString WaveSearchBar::queryText() const { return queryEdit_->text(); }
void WaveSearchBar::setQueryText(const QString& text) { queryEdit_->setText(text); }

QString WaveSearchBar::toleranceText() const { return tolEdit_->text(); }
void WaveSearchBar::setToleranceText(const QString& text) { tolEdit_->setText(text); }

QString WaveSearchBar::deltaText() const { return deltaEdit_->text(); }
void WaveSearchBar::setDeltaText(const QString& text) { deltaEdit_->setText(text); }

bool WaveSearchBar::snapEnabled() const { return snapButton_->isChecked(); }
void WaveSearchBar::setSnapEnabled(bool on) { snapButton_->setChecked(on); }

void WaveSearchBar::setHitStatus(int activeIndex, int totalHits) {
    if (totalHits <= 0) {
        countLabel_->setText("No hits");
    } else if (activeIndex >= 0 && activeIndex < totalHits) {
        countLabel_->setText(QString("%1 of %2 hits").arg(activeIndex + 1).arg(totalHits));
    } else {
        countLabel_->setText(QString("0 of %1 hits").arg(totalHits));
    }
}

void WaveSearchBar::setError(const QString& message) {
    countLabel_->setText(QString::fromUtf8("\u2717 ") + message);
}

QString WaveSearchBar::statusText() const { return countLabel_->text(); }

double WaveSearchBar::parseThreshold() const {
    return parseFiniteSi(queryEdit_->text(), "search threshold");
}

double WaveSearchBar::parseTolerance() const {
    const double tol = parseFiniteSi(tolEdit_->text(), "search tolerance");
    if (tol < 0.0) refuse("search tolerance must not be negative");
    return tol;
}

double WaveSearchBar::parseDelta() const {
    const double delta = parseFiniteSi(deltaEdit_->text(), "step size");
    if (delta <= 0.0) refuse("step size must be greater than 0");
    return delta;
}

}  // namespace app
