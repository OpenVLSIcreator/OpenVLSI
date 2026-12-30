// test_wave_search: analog/digital waveform search, snap to transition, fixed-delta stepping, hit navigation,
// WaveSearchBar interactions, and offscreen QImage hit-tick rendering.
#include "app/wave_search.h"

#include <QApplication>
#include <QComboBox>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPushButton>

#include <cmath>
#include <cstdio>
#include <functional>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

static int g_fail = 0;

static void check(bool ok, const std::string& what) {
    std::printf("  [%s] %s\n", ok ? "PASS" : "FAIL", what.c_str());
    if (!ok) ++g_fail;
}

static bool near(double a, double b, double tol) {
    return std::abs(a - b) <= tol;
}

static bool throwsMsg(const std::function<void()>& fn, const std::string& needle = {}) {
    try {
        fn();
        return false;
    } catch (const std::exception& e) {
        return needle.empty() || std::string(e.what()).find(needle) != std::string::npos;
    }
}

static int countColorPixels(const QImage& img, const QColor& target, int manhattanTol = 60) {
    int count = 0;
    for (int y = 0; y < img.height(); ++y) {
        for (int x = 0; x < img.width(); ++x) {
            const QColor c = img.pixelColor(x, y);
            const int d = std::abs(c.red() - target.red()) + std::abs(c.green() - target.green()) + std::abs(c.blue() - target.blue());
            if (d <= manhattanTol) ++count;
        }
    }
    return count;
}

int main(int argc, char** argv) {
    QApplication qapp(argc, argv);
    const double kPi = std::acos(-1.0);

    // ── 1. Analytic sine crossings: sin(2*pi*t) over [0.05, 2.25] ──
    {
        std::vector<double> xs, ys;
        const int n = 441;  // step 0.005 (does not hit all half-integers unless sampled; tests linear interpolation)
        for (int i = 0; i < n; ++i) {
            const double t = 0.05 + 0.005 * i;
            xs.push_back(t);
            ys.push_back(std::sin(2.0 * kPi * t));
        }
        const auto rising = app::searchAnalog(xs, ys, {app::SearchMode::RisingEdge, 0.0, 0.0});
        const auto falling = app::searchAnalog(xs, ys, {app::SearchMode::FallingEdge, 0.0, 0.0});
        const auto any = app::searchAnalog(xs, ys, {app::SearchMode::AnyEdge, 0.0, 0.0});
        check(rising.count() == 2 && near(rising.hits[0].x, 1.0, 1e-4) && near(rising.hits[1].x, 2.0, 1e-4),
              "sine rising edges at t=1.0 and t=2.0");
        check(falling.count() == 2 && near(falling.hits[0].x, 0.5, 1e-4) && near(falling.hits[1].x, 1.5, 1e-4),
              "sine falling edges at t=0.5 and t=1.5");
        check(any.count() == 4 && near(any.hits[0].x, 0.5, 1e-4) && near(any.hits[1].x, 1.0, 1e-4) &&
                  near(any.hits[2].x, 1.5, 1e-4) && near(any.hits[3].x, 2.0, 1e-4),
              "sine any_edge returns all 4 sorted roots");

        // Non-zero threshold crossing: sin(2*pi*t) = 0.5 -> t = 1/12, 5/12, 13/12, 17/12, 25/12
        const auto r05 = app::searchAnalog(xs, ys, {app::SearchMode::RisingEdge, 0.5, 0.0});
        const auto f05 = app::searchAnalog(xs, ys, {app::SearchMode::FallingEdge, 0.5, 0.0});
        check(r05.count() == 3 && near(r05.hits[0].x, 1.0 / 12.0, 2e-4) &&
                  near(r05.hits[1].x, 13.0 / 12.0, 2e-4) && near(r05.hits[2].x, 25.0 / 12.0, 2e-4),
              "sine rising crossings at 0.5 match exact arcsin roots");
        check(f05.count() == 2 && near(f05.hits[0].x, 5.0 / 12.0, 2e-4) && near(f05.hits[1].x, 17.0 / 12.0, 2e-4),
              "sine falling crossings at 0.5 match exact arcsin roots");

        // Unaligned coarse grid exact interpolation check: line y = 2t - 1 crosses 0 at exact 0.5
        const auto exact = app::searchAnalog({0.0, 1.0}, {-1.0, 1.0}, {app::SearchMode::RisingEdge, 0.0, 0.0});
        check(exact.count() == 1 && exact.hits[0].x == 0.5 && exact.hits[0].y == 0.0 && exact.hits[0].kind == "rising",
              "linear crossing interpolation exact on affine segment");
    }

    // ── 2. Pulse local_min / local_max & flat plateau compression ──
    {
        const std::vector<double> xs{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
        const std::vector<double> ys{0, 0, 1, 1, 1, 0, 0, -1, -1, 0, 0.5, 0.5};
        const auto lmax = app::searchAnalog(xs, ys, {app::SearchMode::LocalMax, 0.0, 0.0});
        const auto lmin = app::searchAnalog(xs, ys, {app::SearchMode::LocalMin, 0.0, 0.0});
        check(lmax.count() == 1 && lmax.hits[0].x == 2.0 && lmax.hits[0].y == 1.0 && lmax.hits[0].kind == "local_max",
              "pulse flat-top plateau produces single local_max");
        check(lmin.count() == 1 && lmin.hits[0].x == 7.0 && lmin.hits[0].y == -1.0 && lmin.hits[0].kind == "local_min",
              "pulse flat-bottom plateau produces single local_min");

        const auto flatMax = app::searchAnalog({0, 1, 2, 3}, {2, 2, 2, 2}, {app::SearchMode::LocalMax, 0.0, 0.0});
        const auto flatMin = app::searchAnalog({0, 1, 2, 3}, {2, 2, 2, 2}, {app::SearchMode::LocalMin, 0.0, 0.0});
        const auto flatEdge = app::searchAnalog({0, 1, 2, 3}, {2, 2, 2, 2}, {app::SearchMode::AnyEdge, 2.0, 0.0});
        check(flatMax.empty() && flatMin.empty() && flatEdge.empty(), "flat trace produces zero extrema and zero edges");
    }

    // ── 3. Value comparisons & tolerance equality ──
    {
        const std::vector<double> xs{0, 1, 2, 3, 4};
        const std::vector<double> ys{0.0, 0.95, 1.0, 1.05, 2.0};
        const auto eq = app::searchAnalog(xs, ys, {app::SearchMode::Equal, 1.0, 0.05 + 1e-12});
        const auto ne = app::searchAnalog(xs, ys, {app::SearchMode::NotEqual, 1.0, 0.05 + 1e-12});
        const auto lt = app::searchAnalog(xs, ys, {app::SearchMode::Less, 1.0, 0.0});
        const auto le = app::searchAnalog(xs, ys, {app::SearchMode::LessEqual, 1.0, 0.0});
        const auto gt = app::searchAnalog(xs, ys, {app::SearchMode::Greater, 1.0, 0.0});
        const auto ge = app::searchAnalog(xs, ys, {app::SearchMode::GreaterEqual, 1.0, 0.0});
        check(eq.count() == 3 && eq.hits[0].x == 1.0 && eq.hits[1].x == 2.0 && eq.hits[2].x == 3.0,
              "== with tolerance matches inclusive band");
        check(ne.count() == 2 && ne.hits[0].x == 0.0 && ne.hits[1].x == 4.0, "!= with tolerance excludes band");
        check(lt.count() == 2 && le.count() == 3 && gt.count() == 2 && ge.count() == 3,
              "<, <=, >, >= return exact counts");
    }

    // ── 4. Safe handling of duplicate-x, non-monotonic-x, and NaN/Inf + fail-closed refusals ──
    {
        // Vertical step (duplicate x) rising edge
        const auto step = app::searchAnalog({0, 1, 1, 2}, {0, 0, 1, 1}, {app::SearchMode::RisingEdge, 0.5, 0.0});
        check(step.count() == 1 && step.hits[0].x == 1.0 && step.hits[0].y == 0.5,
              "duplicate-x vertical step finds exact rising edge");

        // Duplicate x value hits are deduplicated
        const auto dupVal = app::searchAnalog({0, 1, 1, 2}, {1.0, 1.0, 1.0, 0.0}, {app::SearchMode::Equal, 1.0, 0.0});
        check(dupVal.count() == 2 && dupVal.hits[0].x == 0.0 && dupVal.hits[1].x == 1.0,
              "duplicate-x value hits are deduplicated");

        // NaN breaks interpolation and extremum runs safely
        const double nan = std::numeric_limits<double>::quiet_NaN();
        const double inf = std::numeric_limits<double>::infinity();
        const auto nanEdge = app::searchAnalog({0, 1, 2, 3}, {-1, nan, 1, -1}, {app::SearchMode::RisingEdge, 0.0, 0.0});
        const auto nanMax = app::searchAnalog({0, 1, 2, 3, 4}, {0, 2, nan, 2, 0}, {app::SearchMode::LocalMax, 0.0, 0.0});
        const auto nanVal = app::searchAnalog({0, 1, 2, 3}, {1, nan, inf, 1}, {app::SearchMode::Equal, 1.0, 0.0});
        check(nanEdge.empty(), "NaN prevents phantom interpolated edge crossing");
        check(nanMax.empty(), "NaN splits local_max neighborhood runs");
        check(nanVal.count() == 2 && nanVal.hits[0].x == 0.0 && nanVal.hits[1].x == 3.0, "NaN/Inf skipped in value search");

        // Non-monotonic x returns sorted, deduplicated hits
        const auto nonMono = app::searchAnalog({3, 0, 2, 1}, {1, 0, 1, 0}, {app::SearchMode::Equal, 1.0, 0.0});
        check(nonMono.count() == 2 && nonMono.hits[0].x == 2.0 && nonMono.hits[1].x == 3.0,
              "non-monotonic trace returns sorted hits");

        // Fail closed
        check(throwsMsg([&] { app::searchAnalog({}, {}, {app::SearchMode::RisingEdge, 0.0, 0.0}); }, "empty"),
              "refuses empty trace");
        check(throwsMsg([&] { app::searchAnalog({0, 1}, {0}, {app::SearchMode::RisingEdge, 0.0, 0.0}); }, "match"),
              "refuses mismatched trace lengths");
        check(throwsMsg([&] { app::searchAnalog({0, 1}, {0, 1}, {app::SearchMode::RisingEdge, nan, 0.0}); }, "finite"),
              "refuses NaN threshold");
        check(throwsMsg([&] { app::searchAnalog({0, 1}, {0, 1}, {app::SearchMode::RisingEdge, inf, 0.0}); }, "finite"),
              "refuses Inf threshold");
        check(throwsMsg([&] { app::searchAnalog({0, 1}, {0, 1}, {app::SearchMode::Equal, 0.0, -0.01}); }, "negative"),
              "refuses negative tolerance");
        check(throwsMsg([&] { app::searchAnalog({0, 1}, {0, 1}, {app::SearchMode::XState, 0.0, 0.0}); }, "digital"),
              "refuses x_state on analog trace");
    }

    // ── 5. Digital VCD search: bit/hex ==, !=, x_state, z_state, rising/falling/any edge ──
    {
        flow::Vcd vcd;
        vcd.secondsPerUnit = 1e-9;
        vcd.endTime = 100;
        vcd.vars = {
            {"tb.clk", 1, "c"},
            {"tb.data", 8, "d"},
        };
        vcd.changes["c"] = {
            {0, "0"}, {10, "1"}, {20, "0"}, {30, "x"}, {40, "z"}, {50, "0"}, {60, "1"}, {70, "0"},
        };
        vcd.changes["d"] = {
            {0, "00000000"}, {15, "00001010"}, {25, "00001010"}, {35, "1111x000"}, {45, "zzzzzzzz"}, {55, "10100101"},
        };

        const auto clkRise = app::searchDigital(vcd, "tb.clk", {app::SearchMode::RisingEdge, {}});
        const auto clkFall = app::searchDigital(vcd, "tb.clk", {app::SearchMode::FallingEdge, {}});
        const auto clkAny = app::searchDigital(vcd, "tb.clk", {app::SearchMode::AnyEdge, {}});
        const auto clkX = app::searchDigital(vcd, "tb.clk", {app::SearchMode::XState, {}});
        const auto clkZ = app::searchDigital(vcd, "tb.clk", {app::SearchMode::ZState, {}});
        const auto clkOne = app::searchDigital(vcd, "tb.clk", {app::SearchMode::Equal, "1"});
        const auto clkNotOne = app::searchDigital(vcd, "tb.clk", {app::SearchMode::NotEqual, "1"});

        check(clkRise.count() == 2 && clkRise.hits[0].time == 10 && clkRise.hits[1].time == 60,
              "VCD 1-bit rising_edge returns exact timestamps");
        check(clkFall.count() == 2 && clkFall.hits[0].time == 20 && clkFall.hits[1].time == 70,
              "VCD 1-bit falling_edge returns exact timestamps");
        check(clkAny.count() == 4, "VCD 1-bit any_edge returns union of rising and falling edges");
        check(clkX.count() == 1 && clkX.hits[0].time == 30 && clkX.hits[0].kind == "x", "VCD x_state finds exact timestamp");
        check(clkZ.count() == 1 && clkZ.hits[0].time == 40 && clkZ.hits[0].kind == "z", "VCD z_state finds exact timestamp");
        check(clkOne.count() == 2 && clkOne.hits[0].time == 10 && clkOne.hits[1].time == 60, "VCD 1-bit == 1");
        check(clkNotOne.count() == 6, "VCD 1-bit != 1");

        const auto busHex = app::searchDigital(vcd, "tb.data", {app::SearchMode::Equal, "0x0A"});
        const auto busSized = app::searchDigital(vcd, "tb.data", {app::SearchMode::Equal, "8'hA5"});
        const auto busBin = app::searchDigital(vcd, "tb.data", {app::SearchMode::Equal, "0b1010"});
        const auto busX = app::searchDigital(vcd, "tb.data", {app::SearchMode::XState, {}});
        const auto busZ = app::searchDigital(vcd, "tb.data", {app::SearchMode::ZState, {}});
        const auto busAny = app::searchDigital(vcd, "tb.data", {app::SearchMode::AnyEdge, {}});
        const auto busNe = app::searchDigital(vcd, "tb.data", {app::SearchMode::NotEqual, "0x0a"});
        check(busHex.count() == 2 && busHex.hits[0].time == 15 && busHex.hits[1].time == 25,
              "VCD bus hex == 0x0A matches exact timestamps");
        check(busSized.count() == 1 && busSized.hits[0].time == 55, "VCD bus sized literal 8'hA5 matches");
        check(busBin.count() == 2 && busBin.hits[0].time == 15 && busBin.hits[1].time == 25, "VCD bus binary literal 0b1010 matches");
        check(busX.count() == 1 && busX.hits[0].time == 35, "VCD bus x_state detects partial-X nibble");
        check(busZ.count() == 1 && busZ.hits[0].time == 45, "VCD bus z_state detects high-Z");
        check(busAny.count() == 4 && busAny.hits[0].time == 15 && busAny.hits[1].time == 35 &&
                  busAny.hits[2].time == 45 && busAny.hits[3].time == 55,
              "VCD bus any_edge skips redundant equal dump at t=25");
        check(busNe.count() == 4, "VCD bus != 0x0a excludes matching entries");

        check(throwsMsg([&] { app::searchDigital(vcd, "tb.missing", {app::SearchMode::AnyEdge, {}}); }, "no signal"),
              "VCD refuses unknown signal");
        check(throwsMsg([&] { app::searchDigital(vcd, "tb.data", {app::SearchMode::RisingEdge, {}}); }, "1-bit"),
              "VCD refuses rising_edge on multi-bit bus");
        check(throwsMsg([&] { app::searchDigital(vcd, "tb.clk", {app::SearchMode::LocalMax, {}}); }, "analog"),
              "VCD refuses local_max");
        check(throwsMsg([&] { app::searchDigital(vcd, "tb.data", {app::SearchMode::Equal, "0xZZQ"}); }, "invalid"),
              "VCD refuses invalid hex literal");
        check(throwsMsg([&] { app::searchDigital(vcd, "tb.data", {app::SearchMode::Equal, ""}); }, "value"),
              "VCD refuses empty digital target");
    }

    // ── 6. Snap to transition, fixed-delta stepping, and hit navigation ──
    {
        const std::vector<double> tx{1.0, 3.0, 5.0, 10.0};
        const auto s1 = app::snapToNearestTransition(2.6, tx, 1.0);
        const auto sTieEarly = app::snapToNearestTransition(2.0, tx, 2.0, app::TieBreak::Earlier);
        const auto sTieLate = app::snapToNearestTransition(2.0, tx, 2.0, app::TieBreak::Later);
        const auto sMiss = app::snapToNearestTransition(7.5, tx, 2.0);
        const auto sEdge = app::snapToNearestTransition(7.5, tx, 2.5);
        check(s1 && *s1 == 3.0, "snap selects nearest transition inside window");
        check(sTieEarly && *sTieEarly == 1.0, "snap tie breaks toward earlier transition by default");
        check(sTieLate && *sTieLate == 3.0, "snap tie breaks toward later transition when requested");
        check(!sMiss.has_value(), "snap excludes transitions outside maxWindow");
        check(sEdge && *sEdge == 5.0, "snap includes transition at exact maxWindow boundary");
        check(throwsMsg([&] { app::snapToNearestTransition(1.0, tx, -0.1); }, "negative"), "snap refuses negative window");

        check(app::stepFixedDelta(2.0, 1.5, 0.0, 10.0, +1) == 3.5, "stepFixedDelta forward");
        check(app::stepFixedDelta(2.0, 1.5, 0.0, 10.0, -1) == 0.5, "stepFixedDelta backward");
        check(app::stepFixedDelta(9.0, 2.5, 0.0, 10.0, +1) == 10.0, "stepFixedDelta clamps at xMax");
        check(app::stepFixedDelta(0.5, 2.0, 0.0, 10.0, -1) == 0.0, "stepFixedDelta clamps at xMin");
        check(throwsMsg([&] { app::stepFixedDelta(1.0, 0.0, 0.0, 10.0, +1); }, "positive"), "stepFixedDelta refuses delta == 0");
        check(throwsMsg([&] { app::stepFixedDelta(1.0, -1.0, 0.0, 10.0, +1); }, "positive"), "stepFixedDelta refuses delta < 0");
        check(throwsMsg([&] { app::stepFixedDelta(1.0, 1.0, 0.0, 10.0, 0); }, "direction"), "stepFixedDelta refuses direction == 0");
        check(throwsMsg([&] { app::stepFixedDelta(1.0, 1.0, 10.0, 0.0, +1); }, "bounds"), "stepFixedDelta refuses xMin > xMax");

        const std::vector<app::WaveHit> hits{{1.0, 0, 0, "rising", {}}, {2.0, 0, 0, "rising", {}}, {3.0, 0, 0, "rising", {}}};
        check(app::nextHit({}, 0.0) == -1 && app::prevHit({}, 0.0) == -1, "nextHit/prevHit return -1 on empty hits");
        check(app::nextHit(hits, 0.5, true) == 0 && app::nextHit(hits, 1.0, true) == 1 && app::nextHit(hits, 3.0, true) == 0,
              "nextHit wraps around");
        check(app::nextHit(hits, 3.0, false) == 2 && app::prevHit(hits, 1.0, false) == 0,
              "nextHit/prevHit clamp when wrap is false");
        check(app::prevHit(hits, 2.5, true) == 1 && app::prevHit(hits, 1.0, true) == 2,
              "prevHit wraps around");
    }

    // ── 7. WaveSearchBar widget properties, state, and interactions ──
    {
        app::WaveSearchBar bar;
        check(bar.modeCombo()->property("api") == "waveform_search" &&
                  bar.queryEdit()->property("api") == "waveform_search" &&
                  bar.prevButton()->property("api") == "waveform_search" &&
                  bar.nextButton()->property("api") == "waveform_search" &&
                  bar.markAllButton()->property("api") == "waveform_search" &&
                  bar.snapButton()->property("api") == "waveform_snap" &&
                  bar.deltaEdit()->property("api") == "waveform_step" &&
                  bar.stepBackButton()->property("api") == "waveform_step" &&
                  bar.stepForwardButton()->property("api") == "waveform_step",
              "WaveSearchBar tags all controls with api properties");

        int prevs = 0, nexts = 0, marks = 0, stepBack = 0, stepFwd = 0, snaps = 0, searches = 0;
        bool lastSnap = false;
        QObject::connect(&bar, &app::WaveSearchBar::prevRequested, [&] { ++prevs; });
        QObject::connect(&bar, &app::WaveSearchBar::nextRequested, [&] { ++nexts; });
        QObject::connect(&bar, &app::WaveSearchBar::markAllRequested, [&] { ++marks; });
        QObject::connect(&bar, &app::WaveSearchBar::searchRequested, [&] { ++searches; });
        QObject::connect(&bar, &app::WaveSearchBar::snapToggled, [&](bool on) { ++snaps; lastSnap = on; });
        QObject::connect(&bar, &app::WaveSearchBar::stepRequested, [&](int d) { if (d < 0) ++stepBack; else ++stepFwd; });

        bar.setMode(app::SearchMode::Equal);
        bar.setQueryText("500m");
        bar.setToleranceText("10m");
        bar.setDeltaText("2.5n");
        check(bar.mode() == app::SearchMode::Equal && near(bar.parseThreshold(), 0.5, 1e-12) &&
                  near(bar.parseTolerance(), 0.01, 1e-12) && near(bar.parseDelta(), 2.5e-9, 1e-21),
              "WaveSearchBar parses SI threshold, tolerance, and delta");
        check(bar.queryEdit()->isEnabled() && !bar.toleranceEdit()->isHidden(),
              "WaveSearchBar enables query and shows tolerance in == mode");
        bar.setMode(app::SearchMode::LocalMax);
        check(!bar.queryEdit()->isEnabled() && bar.toleranceEdit()->isHidden(),
              "WaveSearchBar disables query and hides tolerance in local_max mode");

        check(bar.statusText() == "No hits", "WaveSearchBar starts with 'No hits'");
        bar.setHitStatus(1, 4);
        check(bar.statusText() == "2 of 4 hits", "WaveSearchBar formats 'N of M hits'");
        bar.setHitStatus(-1, 0);
        check(bar.statusText() == "No hits", "WaveSearchBar resets to 'No hits'");

        bar.prevButton()->click();
        bar.nextButton()->click();
        bar.markAllButton()->click();
        bar.snapButton()->click();
        bar.stepBackButton()->click();
        bar.stepForwardButton()->click();
        emit bar.queryEdit()->returnPressed();
        check(prevs == 1 && nexts == 1 && marks == 1 && snaps == 1 && lastSnap && stepBack == 1 && stepFwd == 1 && searches == 1,
              "WaveSearchBar buttons and returnPressed emit expected signals");

        bar.setDeltaText("0");
        check(throwsMsg([&] { (void)bar.parseDelta(); }, "greater than 0"), "WaveSearchBar refuses zero delta");
        bar.setQueryText("not_a_number");
        check(throwsMsg([&] { (void)bar.parseThreshold(); }), "WaveSearchBar refuses non-numeric threshold");
    }

    // ── 8. Offscreen QImage paintHits check ──
    {
        const QColor bg(20, 24, 30);
        const QColor hitColor(240, 170, 50);
        QImage blank(320, 120, QImage::Format_ARGB32);
        blank.fill(bg);
        QImage painted = blank.copy();
        {
            QPainter p(&painted);
            const std::vector<app::WaveHit> hits{{0.25, 0, 0, "rising", {}}, {0.5, 0, 0, "falling", {}}, {0.75, 0, 0, "rising", {}}};
            app::paintHits(p, QRectF(20, 10, 280, 100), 0.0, 1.0, false, hits, 1, hitColor);
        }
        const int before = countColorPixels(blank, hitColor);
        const int after = countColorPixels(painted, hitColor);
        check(before == 0 && after > 40, "paintHits renders visible hit ticks and dots onto offscreen QImage");

        QImage emptyHits = blank.copy();
        {
            QPainter p(&emptyHits);
            app::paintHits(p, QRectF(20, 10, 280, 100), 0.0, 1.0, false, {}, -1, hitColor);
        }
        check(countColorPixels(emptyHits, hitColor) == 0, "paintHits leaves image clean when hits are empty");
    }

    std::printf("\n%s (%d failure%s)\n", g_fail == 0 ? "ALL PASSED" : "FAILED", g_fail, g_fail == 1 ? "" : "s");
    return g_fail == 0 ? 0 : 1;
}
