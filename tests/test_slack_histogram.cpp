// test_slack_histogram: tests T2 SlackHistogram 0.0 boundary invariant across positive, negative,
// all-fail, all-pass, empty, and single-endpoint distributions; click and Left/Right arrow navigation
// emitting exact bin endpoint names + boxes; yellow selected-bin pixel check in QImage; fail-closed
// validation; and local-vs-global slack-skew guidance accuracy.
#include "app/slack_histogram.h"
#include "app/theme.h"

#include <QApplication>
#include <QImage>
#include <QKeyEvent>
#include <QMouseEvent>

#include <cmath>
#include <cstdio>
#include <limits>
#include <set>
#include <string>

static int g_fail = 0;
static void check(bool ok, const std::string& what) {
    std::printf("  [%s] %s\n", ok ? "PASS" : "FAIL", what.c_str());
    if (!ok) ++g_fail;
}

static bool checkZeroBoundaryInvariant(const QList<app::SlackEndpoint>& eps, int targetBins, const std::string& label) {
    QString err;
    bool ok = false;
    const QList<app::SlackBin> bins = app::buildSlackBins(eps, targetBins, &err, &ok);
    if (!ok) {
        std::printf("    buildSlackBins failed for %s: %s\n", label.c_str(), err.toUtf8().constData());
        return false;
    }
    if (eps.isEmpty()) return bins.isEmpty();

    int totalCount = 0;
    std::set<int> seen;
    for (const app::SlackBin& b : bins) {
        // 0.0 must never fall strictly inside any bin.
        if (b.fromNs < 0.0 && b.toNs > 0.0) {
            std::printf("    bin straddles zero in %s: [%g, %g)\n", label.c_str(), b.fromNs, b.toNs);
            return false;
        }
        // Contiguity/ordering check: failing iff toNs <= 0.0
        if (b.failing != (b.toNs <= 0.0)) return false;
        for (int idx : b.endpointIndices) {
            if (!seen.insert(idx).second) return false;
            const double v = eps[idx].slackNs;
            if (b.failing && !(v < 0.0)) return false;
            if (!b.failing && !(v >= 0.0)) return false;
            ++totalCount;
        }
    }
    if (totalCount != eps.size()) {
        std::printf("    endpoint count mismatch in %s: got %d expected %d\n", label.c_str(), totalCount, (int)eps.size());
        return false;
    }
    return true;
}

static int countColorNear(const QImage& img, const QColor& target, int tol = 18) {
    int count = 0;
    for (int y = 0; y < img.height(); ++y) {
        for (int x = 0; x < img.width(); ++x) {
            const QColor c = img.pixelColor(x, y);
            if (std::abs(c.red() - target.red()) <= tol &&
                std::abs(c.green() - target.green()) <= tol &&
                std::abs(c.blue() - target.blue()) <= tol) {
                ++count;
            }
        }
    }
    return count;
}

int main(int argc, char** argv) {
    QApplication qapp(argc, argv);
    app::Theme::apply(qapp, app::Theme::Mode::Dark);
    const app::Theme& dark = app::Theme::current();

    // 1. Zero-boundary invariant across every distribution shape
    check(checkZeroBoundaryInvariant({}, 20, "empty"), "empty distribution yields empty bins cleanly");
    check(checkZeroBoundaryInvariant({{"ep0", 0.0, "clk", "g", {}}}, 10, "single_zero"),
          "single endpoint at 0.0 lands in passing bin starting at 0.0");
    check(checkZeroBoundaryInvariant({{"ep0", -0.37, "clk", "g", {}}}, 10, "single_neg"),
          "single negative endpoint never crosses 0.0");
    check(checkZeroBoundaryInvariant({{"ep0", 0.42, "clk", "g", {}}}, 10, "single_pos"),
          "single positive endpoint never crosses 0.0");
    check(checkZeroBoundaryInvariant(
              {{"f1", -1.2, "clk", "g", {}}, {"f2", -0.5, "clk", "g", {}}, {"f3", -0.001, "clk", "g", {}}},
              10, "all_fail"),
          "all-fail distribution keeps all bins <= 0.0");
    check(checkZeroBoundaryInvariant(
              {{"p1", 0.001, "clk", "g", {}}, {"p2", 0.4, "clk", "g", {}}, {"p3", 2.3, "clk", "g", {}}},
              10, "all_pass"),
          "all-pass distribution keeps all bins >= 0.0");
    check(checkZeroBoundaryInvariant(
              {{"f1", -0.95, "clk", "g", {}}, {"f2", -0.02, "clk", "g", {}},
               {"p0", 0.0, "clk", "g", {}}, {"p1", 0.03, "clk", "g", {}}, {"p2", 1.15, "clk", "g", {}}},
              8, "mixed_with_zero"),
          "mixed distribution including 0.0 never mixes failing and passing endpoints");
    check(checkZeroBoundaryInvariant(
              {{"sn", -1e-10, "clk", "g", {}}, {"sp", 1e-10, "clk", "g", {}}},
              10, "sub_ns"),
          "sub-nanosecond slacks stay separated at 0.0");
    check(checkZeroBoundaryInvariant(
              {{"fn", -0.001, "clk", "g", {}}, {"pz", -0.0, "clk", "g", {}}},
              10, "neg_and_neg_zero"),
          "negative slack and -0.0 stay separated at 0.0");
    check(checkZeroBoundaryInvariant(
              {{"tiny_f", -1e-10, "clk", "g", {}}, {"big_p", 100.0, "clk", "g", {}}},
              20, "skewed_range"),
          "very skewed range [-1e-10, 100.0] keeps 0.0 as a bin boundary");

    // Verify exact 0.0 edge exists in mixed distribution
    {
        QString err;
        bool ok = false;
        const QList<app::SlackBin> mixed = app::buildSlackBins(
            {{"f1", -0.73, "c", "g", {}}, {"f2", -0.04, "c", "g", {}}, {"p1", 0.02, "c", "g", {}}, {"p2", 0.89, "c", "g", {}}},
            6, &err, &ok);
        bool hasZeroEdge = false;
        for (const app::SlackBin& b : mixed) {
            if (b.fromNs == 0.0 || b.toNs == 0.0) hasZeroEdge = true;
        }
        check(ok && hasZeroEdge, "mixed distribution explicitly places exact 0.0 as a bin boundary");
    }

    // Fail-closed validation
    {
        app::SlackHistogram hist;
        QString err;
        check(!hist.setEndpoints({{"a", 0.1, "c", "g", {}}}, 0, &err) && !err.isEmpty(), "targetBins=0 is refused");
        check(!hist.setEndpoints({{"a", 0.1, "c", "g", {}}}, 201, &err) && !err.isEmpty(), "targetBins=201 is refused");
        check(!hist.setEndpoints({{"a", std::numeric_limits<double>::quiet_NaN(), "c", "g", {}}}, 10, &err) && !err.isEmpty(),
              "NaN slack endpoint is refused");
        check(!hist.setEndpoints({{"a", std::numeric_limits<double>::infinity(), "c", "g", {}}}, 10, &err) && !err.isEmpty(),
              "Inf slack endpoint is refused");
        check(!hist.setEndpoints({{"a", 1e16, "c", "g", {}}, {"b", 1e16 + 10.0, "c", "g", {}}}, 10, &err) && !err.isEmpty(),
              "extreme offset slack range that would overflow integer bin indices is refused");
    }

    // 2. Click + Left/Right arrow navigation emits exact bin endpoints + boxes
    app::SlackHistogram hist;
    hist.resize(420, 180);
    const QList<app::SlackEndpoint> eps{
        {"ff_a/D", -0.55, "clk_fast", "reg2reg", {10, 10, 4, 4}},
        {"ff_b/D", -0.52, "clk_fast", "reg2reg", {20, 10, 4, 4}},
        {"ff_c/D", -0.48, "clk_fast", "reg2reg", {30, 10, 4, 4}},
        {"ff_d/D", -0.15, "clk_fast", "io", {40, 20, 4, 4}},
        {"ff_e/D", 0.12, "clk_slow", "reg2reg", {50, 20, 4, 4}},
        {"ff_f/D", 0.35, "clk_slow", "reg2reg", {60, 20, 4, 4}},
        {"ff_g/D", 0.42, "clk_slow", "io", {70, 20, 4, 4}},
        {"ff_h/D", 0.55, "clk_slow", "reg2reg", {80, 20, 4, 4}},
        {"ff_i/D", 0.65, "clk_slow", "reg2reg", {90, 20, 4, 4}},
        {"ff_j/D", 0.72, "clk_slow", "reg2reg", {100, 20, 4, 4}},
    };
    QString err;
    check(hist.setEndpoints(eps, 8, &err) && err.isEmpty(), "setEndpoints loads 10 endpoints");

    int lastBin = -1;
    QStringList lastNames;
    QList<QRectF> lastBoxes;
    int emitCount = 0;
    QObject::connect(&hist, &app::SlackHistogram::binEndpointsSelected,
                     [&](int bin, const QStringList& names, const QList<QRectF>& boxes) {
                         lastBin = bin;
                         lastNames = names;
                         lastBoxes = boxes;
                         ++emitCount;
                     });

    // Find the first non-empty failing bin and click its center.
    int failBin = -1;
    for (int i = 0; i < hist.binCount(); ++i) {
        if (hist.slackBins()[i].failing && hist.slackBins()[i].count() > 0) {
            failBin = i;
            break;
        }
    }
    check(failBin >= 0, "found non-empty failing bin");
    const QRect clickSlot = hist.slotRect(failBin);
    const QPointF clickPt(clickSlot.center().x(), clickSlot.center().y());
    QMouseEvent press(QEvent::MouseButtonPress, clickPt, clickPt, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&hist, &press);

    QStringList expectedNames;
    QList<QRectF> expectedBoxes;
    for (int idx : hist.slackBins()[failBin].endpointIndices) {
        expectedNames.append(eps[idx].name);
        expectedBoxes.append(eps[idx].boxUm);
    }
    check(emitCount == 1 && lastBin == failBin && lastNames == expectedNames && lastBoxes == expectedBoxes,
          "mouse click on bin emits exact endpoint names and layout boxes");

    // Local vs global skew guidance for concentrated failing cluster (4/10 failing, all clk_fast)
    const app::SlackSummary localSum = hist.summary();
    check(localSum.scope == "local" && localSum.globalFailing == 4 && localSum.localTopClock == "clk_fast" &&
              localSum.text.contains("Local") && localSum.text.contains("clk_fast") &&
              localSum.text.contains("4/10") && localSum.text.contains("40%"),
          "local-vs-global guidance detects concentrated local bottleneck on clk_fast: " + localSum.text.toStdString());

    // 3. Yellow selected-bin fill pixel check (+ failing red and passing green still present)
    QImage img(hist.size(), QImage::Format_ARGB32);
    img.fill(Qt::black);
    hist.render(&img);

    const QRect selBar = hist.barRect(failBin);
    const QColor yellow = app::SlackHistogram::selectedColor(dark);
    const QColor outline = app::SlackHistogram::selectedOutlineColor(dark);
    const int yellowPx = countColorNear(img.copy(selBar), yellow);
    const int outlinePx = countColorNear(img.copy(selBar), outline);
    const int selRedPx = countColorNear(img.copy(selBar), app::SlackHistogram::failingColor(dark));
    const int selGreenPx = countColorNear(img.copy(selBar), app::SlackHistogram::passingColor(dark));
    check(yellowPx > 10 && outlinePx > 5 && yellowPx > selRedPx && yellowPx > selGreenPx,
          "selected bin bar is filled yellow with dark contrast outline (yellow=" +
              std::to_string(yellowPx) + ", outline=" + std::to_string(outlinePx) +
              ", red=" + std::to_string(selRedPx) + ", green=" + std::to_string(selGreenPx) + ")");

    // Ensure non-selected failing bin is red and passing bin is green
    int otherFail = -1, passBin = -1;
    for (int i = 0; i < hist.binCount(); ++i) {
        if (i != failBin && hist.slackBins()[i].failing && hist.slackBins()[i].count() > 0 && otherFail < 0) otherFail = i;
        if (!hist.slackBins()[i].failing && hist.slackBins()[i].count() > 0 && passBin < 0) passBin = i;
    }
    check(otherFail >= 0 && passBin >= 0, "other failing and passing bins present");
    check(countColorNear(img.copy(hist.barRect(otherFail)), app::SlackHistogram::failingColor(dark)) > 4,
          "unselected failing bin is rendered red");
    check(countColorNear(img.copy(hist.barRect(passBin)), app::SlackHistogram::passingColor(dark)) > 4,
          "passing bin is rendered green");

    // Light theme selected-bin check
    app::Theme::apply(qapp, app::Theme::Mode::Light);
    const app::Theme& light = app::Theme::current();
    QImage lightImg(hist.size(), QImage::Format_ARGB32);
    lightImg.fill(Qt::white);
    hist.render(&lightImg);
    check(countColorNear(lightImg.copy(selBar), app::SlackHistogram::selectedColor(light)) > 10,
          "light theme selected bin is filled yellow");

    // 4. Right and Left arrow keyboard navigation
    QKeyEvent rightKey(QEvent::KeyPress, Qt::Key_Right, Qt::NoModifier);
    QApplication::sendEvent(&hist, &rightKey);
    const int afterRight = hist.chosen();
    check(afterRight == failBin + 1 && lastBin == failBin + 1, "Right arrow advances selected bin and emits");
    QStringList rightNames;
    for (int idx : hist.slackBins()[afterRight].endpointIndices) rightNames.append(eps[idx].name);
    check(lastNames == rightNames, "Right arrow emits exact endpoints for next bin");

    QKeyEvent leftKey(QEvent::KeyPress, Qt::Key_Left, Qt::NoModifier);
    QApplication::sendEvent(&hist, &leftKey);
    check(hist.chosen() == failBin && lastBin == failBin && lastNames == expectedNames,
          "Left arrow returns to previous bin and emits exact endpoints");

    QKeyEvent endKey(QEvent::KeyPress, Qt::Key_End, Qt::NoModifier);
    QApplication::sendEvent(&hist, &endKey);
    check(hist.chosen() == hist.binCount() - 1, "End key jumps to last bin");

    QKeyEvent homeKey(QEvent::KeyPress, Qt::Key_Home, Qt::NoModifier);
    QApplication::sendEvent(&hist, &homeKey);
    check(hist.chosen() == 0, "Home key jumps to first bin");

    hist.clearSelection();
    check(hist.chosen() == -1 && hist.selectedEndpointNames().isEmpty(), "clearSelection clears active bin and names");

    // Empty boxes omitted from selectedEndpointBoxes(), trimmed clock/group tags matched consistently.
    const QList<app::SlackEndpoint> mixedBoxEps{
        {"m1/D", -0.25, " clk_trim ", " g_trim ", {1, 2, 3, 4}},
        {"m2/D", -0.24, "clk_trim", "g_trim", {}},
        {"m3/D", 0.30, "clk_ok", "g_ok", {5, 6, 7, 8}},
        {"m4/D", 0.35, "clk_ok", "g_ok", {9, 10, 11, 12}},
        {"m5/D", 0.40, "clk_ok", "g_ok", {13, 14, 15, 16}},
        {"m6/D", 0.45, "clk_ok", "g_ok", {17, 18, 19, 20}},
    };
    check(hist.setEndpoints(mixedBoxEps, 6, &err), "setEndpoints loads trimmed/empty-box dataset");
    hist.choose(0);
    check(hist.selectedEndpointNames().size() == 2 && hist.selectedEndpointBoxes().size() == 1 &&
              hist.summary().scope == "local" && hist.summary().globalTopClock == "clk_trim",
          "empty layout boxes are omitted and trimmed clock tags classify local skew");

    // Global skew scenario: spread widely across multiple clocks and groups, > 60% failing
    const QList<app::SlackEndpoint> globalEps{
        {"a1/D", -0.90, "clk_a", "g1", {}},
        {"a2/D", -0.70, "clk_b", "g2", {}},
        {"a3/D", -0.50, "clk_c", "g3", {}},
        {"a4/D", -0.35, "clk_a", "g4", {}},
        {"a5/D", -0.20, "clk_b", "g1", {}},
        {"a6/D", -0.05, "clk_c", "g2", {}},
        {"a7/D", 0.10, "clk_a", "g3", {}},
        {"a8/D", 0.25, "clk_b", "g4", {}},
    };
    hist.setEndpoints(globalEps, 8, &err);
    const app::SlackSummary globSum = hist.summary();
    check(globSum.scope == "global" && globSum.globalFailing == 6 && globSum.text.contains("Global") &&
              globSum.text.contains("6/8") && globSum.text.contains("75%"),
          "local-vs-global guidance detects widespread global slack shortfall: " + globSum.text.toStdString());

    // All-passing guidance check
    hist.setEndpoints({{"p1/D", 0.20, "clk", "g", {}}, {"p2/D", 0.50, "clk", "g", {}}}, 6, &err);
    check(hist.summary().scope == "clean" && hist.guidanceText().contains("all 2 pass"),
          "all-passing distribution reports clean global guidance");

    // Legacy setBins() JSON compatibility
    hist.setBins(QJsonArray{
        QJsonObject{{"from_ns", -0.5}, {"to_ns", 0.0}, {"count", 3}},
        QJsonObject{{"from_ns", 0.0}, {"to_ns", 0.5}, {"count", 5}},
    });
    int legacyBin = -1;
    QObject::connect(&hist, &app::SlackHistogram::binChosen, [&](int b) { legacyBin = b; });
    hist.choose(1);
    check(legacyBin == 1 && hist.chosen() == 1 && hist.guidanceText().contains("3/8"),
          "legacy JSON setBins() remains compatible with RunDock");

    // Out-of-bounds click is ignored
    const int before = hist.chosen();
    QMouseEvent oob(QEvent::MouseButtonPress, QPointF(hist.width() + 50, 20), QPointF(hist.width() + 50, 20),
                    Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&hist, &oob);
    check(hist.chosen() == before, "out-of-bounds click does not corrupt selection");

    std::printf(g_fail ? "FAILED (%d)\n" : "OK\n", g_fail);
    return g_fail ? 1 : 0;
}
