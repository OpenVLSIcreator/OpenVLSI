// test_wave_strips: unit and offscreen widget checks for app/wave_strips.{h,cpp} (W3).
// Covers multi-corner x multi-sweep families, strip-by-family, select-by-family,
// selective strip combining + empty-strip compaction, exact analytic swapSweepAxis
// transpose, dual-Y assignment + mixed-unit warnings, strict fail-closed refusals,
// strict JSON round-trip, and FamilyPanel controls/signals.
#include "app/wave_strips.h"

#include <QApplication>
#include <QComboBox>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QPushButton>
#include <QTreeWidget>

#include <cmath>
#include <complex>
#include <cstdio>
#include <functional>
#include <stdexcept>
#include <string>
#include <vector>

static int g_pass = 0;
static int g_fail = 0;

static void check(bool ok, const std::string& what) {
    std::printf("  [%s] %s\n", ok ? "PASS" : "FAIL", what.c_str());
    if (ok) ++g_pass;
    else ++g_fail;
}

static bool throwsWith(const std::function<void()>& fn, const std::string& needle) {
    try {
        fn();
    } catch (const std::exception& e) {
        const std::string msg = e.what();
        return needle.empty() || msg.find(needle) != std::string::npos;
    }
    return false;
}

static bool near(double a, double b, double rel = 1e-12) {
    if (a == b) return true;
    const double scale = std::max({1e-300, std::abs(a), std::abs(b)});
    return std::abs(a - b) <= rel * scale;
}

static app::FamilyTrace makeTrace(const QString& signal, const QString& corner, const QString& sweepVar,
                                  std::optional<double> sweepVal, const QString& run, const QString& xLabel,
                                  const QString& unit, std::vector<double> x, std::vector<double> y,
                                  int strip = 0, app::YAxis axis = app::YAxis::Auto) {
    app::FamilyTrace t;
    t.signal = signal;
    t.corner = corner;
    t.sweepVar = sweepVar;
    t.sweepValue = sweepVal;
    t.run = run;
    t.xLabel = xLabel;
    t.unit = unit;
    t.stripIndex = strip;
    t.yAxis = axis;
    t.x = std::move(x);
    t.y = std::move(y);
    return t;
}

static app::SweepSliceOptions sliceOpts(const QString& sweepVar, double x0, bool logX = false) {
    app::SweepSliceOptions o;
    o.sweepVar = sweepVar;
    o.x0 = x0;
    o.logX = logX;
    return o;
}

int main(int argc, char** argv) {
    QApplication qapp(argc, argv);

    // 1. Multi-corner x multi-sweep synthetic families imported via sim::Plot
    std::printf("1. Multi-corner x multi-sweep family import\n");
    app::FamilyIndex idx;
    const std::vector<QString> corners{"tt", "ss", "ff"};
    const std::vector<double> vgs{2.0, 0.5, 1.5, 1.0};  // deliberately unsorted
    const std::vector<double> ts{0.0, 0.5, 1.0, 1.5, 2.0};
    for (const QString& corner : corners) {
        const double factor = corner == "tt" ? 1.0 : corner == "ss" ? 0.8 : 1.2;
        for (const double vg : vgs) {
            sim::Plot p;
            p.name = "Transient Analysis";
            p.complex = false;
            p.vectors = {"time", "v(out)", "i(vdd)"};
            p.data.resize(3);
            for (const double t : ts) {
                p.data[0].emplace_back(t, 0.0);
                p.data[1].emplace_back(factor * vg * std::exp(-t), 0.0);
                p.data[2].emplace_back(1e-3 * factor * vg * (2.0 * t + 1.0), 0.0);
            }
            idx.addPlot(p, corner, "Vg", vg, "Interactive.1");
        }
    }
    check(idx.size() == 24, "3 corners x 4 Vg x 2 signals = 24 traces");
    check(idx.distinctSignals() == QStringList({"i(vdd)", "v(out)"}), "distinctSignals sorted deterministically");
    check(idx.distinctCorners() == QStringList({"ff", "ss", "tt"}), "distinctCorners sorted deterministically");
    check(idx.distinctSweepVars() == QStringList({"Vg"}), "distinctSweepVars returns Vg");
    check(idx.distinctRuns() == QStringList({"Interactive.1"}), "distinctRuns returns Interactive.1");
    check(idx.traceAt(0).unit == "V" && idx.traceAt(1).unit == "A", "addPlot infers V and A units");
    check(!idx.traceAt(0).logX, "transient plot has linear X");
    check(idx.traceAt(0).toPlotTrace().name == idx.traceAt(0).displayName(), "toPlotTrace preserves displayName");

    // Complex AC plot import preserves z and magnitude y
    {
        app::FamilyIndex ac;
        sim::Plot p;
        p.name = "AC Analysis";
        p.complex = true;
        p.vectors = {"frequency", "v(out)"};
        p.data.resize(2);
        p.data[0] = {{10.0, 0.0}, {100.0, 0.0}, {1000.0, 0.0}};
        p.data[1] = {{3.0, 4.0}, {0.0, 2.0}, {-1.0, 0.0}};
        ac.addPlot(p, "tt", "C", 1e-12, "ac1");
        check(ac.size() == 1 && ac.traceAt(0).logX && ac.traceAt(0).z.size() == 3 && near(ac.traceAt(0).y[0], 5.0),
              "AC plot import sets logX, stores complex z, and uses |z| for y");
    }

    // 2. Strip by family & splitAll
    std::printf("2. Strip by family\n");
    app::StripLayout layout;
    check(layout.stripByFamily(idx, app::FamilyGroupBy::Signal) == 2, "stripByFamily(Signal) creates 2 strips");
    bool sigStripsOk = true;
    for (int i = 0; i < idx.size(); ++i) {
        const auto& t = idx.traceAt(i);
        const int want = (t.signal == "i(vdd)") ? 0 : 1;
        if (t.stripIndex != want) sigStripsOk = false;
    }
    check(sigStripsOk, "i(vdd) in strip 0 and v(out) in strip 1");

    check(layout.stripByFamily(idx, app::FamilyGroupBy::Corner) == 3, "stripByFamily(Corner) creates 3 strips");
    bool cornerStripsOk = true;
    for (int i = 0; i < idx.size(); ++i) {
        const auto& t = idx.traceAt(i);
        const int want = (t.corner == "ff") ? 0 : (t.corner == "ss") ? 1 : 2;
        if (t.stripIndex != want) cornerStripsOk = false;
    }
    check(cornerStripsOk, "ff/ss/tt mapped deterministically to strips 0/1/2");

    check(layout.splitAll(idx) == 24, "splitAll puts all 24 traces into individual strips");

    // 3. Select by family (including tiny physical-scale sweep values)
    std::printf("3. Select by family\n");
    app::FamilyFilter fSig;
    fSig.signal = QString("v(out)");
    check(idx.selectFamily(fSig, true, true) == 12 && idx.selectedIndices().size() == 12,
          "selectFamily by signal selects 12 traces exclusively");

    app::FamilyFilter fCorner;
    fCorner.corner = QString("ss");
    check(idx.selectFamily(fCorner, true, true) == 8 && idx.selectedIndices().size() == 8,
          "selectFamily by corner selects 8 traces exclusively");

    app::FamilyFilter fSweep;
    fSweep.sweepVar = QString("Vg");
    fSweep.sweepValue = 1.5;
    check(idx.selectFamily(fSweep, true, true) == 6 && idx.selectedIndices().size() == 6,
          "selectFamily by sweepVar=val selects 6 traces exclusively");

    app::FamilyFilter fCombo;
    fCombo.corner = QString("ff");
    fCombo.sweepVar = QString("Vg");
    fCombo.sweepValue = 1.0;
    check(idx.selectFamily(fCombo, true, true) == 2 && idx.selectedIndices().size() == 2,
          "selectFamily by corner + sweepVar=val selects 2 traces");

    app::FamilyFilter fDeselect;
    fDeselect.signal = QString("i(vdd)");
    check(idx.selectFamily(fDeselect, false, false) == 12 && idx.selectedIndices().size() == 1,
          "selectFamily deselect removes only matching trace");

    // Tiny capacitance sweep values (1e-12 vs 2e-12) must not collide under relative tolerance
    {
        app::FamilyIndex caps;
        caps.addTrace(makeTrace("v(a)", "tt", "C", 1e-12, "r", "time", "V", {0, 1}, {1, 2}));
        caps.addTrace(makeTrace("v(a)", "tt", "C", 2e-12, "r", "time", "V", {0, 1}, {3, 4}));
        app::FamilyFilter fc;
        fc.sweepVar = QString("C");
        fc.sweepValue = 1e-12;
        check(caps.selectFamily(fc, true, true) == 1 && caps.selectedIndices() == std::vector<int>({0}),
              "relative sweep tolerance distinguishes 1p from 2p");
    }

    // 4. Selective combine + empty-strip compaction
    std::printf("4. Selective combine and compaction\n");
    {
        app::FamilyIndex cIdx;
        cIdx.addTrace(makeTrace("a", "tt", "", std::nullopt, "r", "time", "V", {0, 1}, {0, 1}, 0));
        cIdx.addTrace(makeTrace("b", "tt", "", std::nullopt, "r", "time", "V", {0, 1}, {1, 2}, 1));
        cIdx.addTrace(makeTrace("c", "tt", "", std::nullopt, "r", "time", "V", {0, 1}, {2, 3}, 2));
        cIdx.addTrace(makeTrace("d", "tt", "", std::nullopt, "r", "time", "V", {0, 1}, {3, 4}, 3));
        cIdx.setTraceSelected(1, true);
        cIdx.setTraceSelected(3, true);
        app::StripLayout cl;
        const int rem = cl.combineSelectedStrips(cIdx, -1);
        check(rem == 3 && cIdx.traceAt(0).stripIndex == 0 && cIdx.traceAt(1).stripIndex == 1 &&
                  cIdx.traceAt(2).stripIndex == 2 && cIdx.traceAt(3).stripIndex == 1,
              "combineSelectedStrips merges only selected strips (1,3) and compacts");

        // Explicit target strip 0 merges selected into strip 0 while leaving trace 2 separate
        cIdx.clearSelection();
        cIdx.setTraceSelected(1, true);
        cIdx.setTraceSelected(3, true);
        const int rem2 = cl.combineSelectedStrips(cIdx, 0);
        check(rem2 == 2 && cIdx.traceAt(0).stripIndex == 0 && cIdx.traceAt(1).stripIndex == 0 &&
                  cIdx.traceAt(3).stripIndex == 0 && cIdx.traceAt(2).stripIndex == 1,
              "combineSelectedStrips with explicit targetStrip=0 compacts remaining strip");

        // Partial strip combine: sibling in same strip stays untouched
        app::FamilyIndex pIdx;
        pIdx.addTrace(makeTrace("s0a", "tt", "", std::nullopt, "r", "time", "V", {0, 1}, {0, 1}, 0));
        pIdx.addTrace(makeTrace("s0b", "tt", "", std::nullopt, "r", "time", "V", {0, 1}, {0, 1}, 0));
        pIdx.addTrace(makeTrace("s1a", "tt", "", std::nullopt, "r", "time", "V", {0, 1}, {0, 1}, 1));
        pIdx.setTraceSelected(1, true);
        pIdx.setTraceSelected(2, true);
        const int rem3 = cl.combineSelectedStrips(pIdx, 2);
        check(rem3 == 2 && pIdx.traceAt(0).stripIndex == 0 && pIdx.traceAt(1).stripIndex == 1 &&
                  pIdx.traceAt(2).stripIndex == 1,
              "combineSelectedStrips moves only selected sibling to new strip and compacts");
    }

    // 5. Exact analytic swapSweepAxis transpose
    std::printf("5. Analytic swapSweepAxis transpose\n");
    {
        app::SweepSliceOptions opts;
        opts.sweepVar = "Vg";
        opts.x0 = 1.0;
        opts.filter.signal = QString("v(out)");
        opts.filterActive = true;
        const auto swapped = idx.swapSweepAxis(opts);
        check(swapped.size() == 3, "swapSweepAxis produces 3 corner curves for v(out)");
        const std::vector<double> expectVg{0.5, 1.0, 1.5, 2.0};
        const std::vector<QString> expectCorner{"ff", "ss", "tt"};
        const std::vector<double> expectFactor{1.2, 0.8, 1.0};
        bool exact = true;
        for (size_t g = 0; g < swapped.size(); ++g) {
            const auto& tr = swapped[g];
            if (tr.corner != expectCorner[g] || tr.xLabel != "Vg" || tr.sweepVar != "time" ||
                !tr.sweepValue.has_value() || *tr.sweepValue != 1.0 || tr.unit != "V" || tr.x.size() != 4) {
                exact = false;
                break;
            }
            for (size_t k = 0; k < 4; ++k) {
                const double wantY = expectFactor[g] * expectVg[k] * std::exp(-1.0);
                if (!near(tr.x[k], expectVg[k], 1e-14) || !near(tr.y[k], wantY, 1e-14)) exact = false;
            }
        }
        check(exact, "y(t, Vg) = factor*Vg*exp(-t) sliced at t=1 yields exact factor*Vg*e^-1");

        // Interior linear interpolation check on y(t, Vg) = 1e-3 * factor * Vg * (2t + 1) at t = 0.73
        app::SweepSliceOptions interp;
        interp.sweepVar = "Vg";
        interp.x0 = 0.73;
        interp.filter.signal = QString("i(vdd)");
        interp.filter.corner = QString("tt");
        interp.filterActive = true;
        const auto isw = idx.swapSweepAxis(interp);
        bool interpOk = isw.size() == 1 && isw[0].x.size() == 4;
        for (size_t k = 0; interpOk && k < 4; ++k) {
            const double want = 1e-3 * expectVg[k] * (2.0 * 0.73 + 1.0);
            if (!near(isw[0].y[k], want, 1e-14)) interpOk = false;
        }
        check(interpOk, "interior linear interpolation at t=0.73 matches analytic formula to 1e-14");

        // Log-X interpolation check: y(f, C) = C * log10(f) sliced at f = 10^1.5
        app::FamilyIndex logIdx;
        for (const double c : {1e-12, 2e-12}) {
            logIdx.addTrace(makeTrace("g", "tt", "C", c, "ac", "frequency", "V", {10.0, 100.0, 1000.0},
                                      {c * 1.0, c * 2.0, c * 3.0}));
        }
        app::SweepSliceOptions logOpts;
        logOpts.sweepVar = "C";
        logOpts.x0 = std::pow(10.0, 1.5);
        logOpts.logX = true;
        const auto lsw = logIdx.swapSweepAxis(logOpts);
        check(lsw.size() == 1 && near(lsw[0].y[0], 1e-12 * 1.5, 1e-12) && near(lsw[0].y[1], 2e-12 * 1.5, 1e-12),
              "log-X interpolation at 10^1.5 yields exact C * 1.5 (and handles 1p/2p sweeps)");

        // Complex z interpolation check
        app::FamilyIndex zIdx;
        for (const double p : {1.0, 3.0}) {
            auto t = makeTrace("s11", "tt", "W", p, "sp", "frequency", "", {0.0, 2.0}, {0.0, 0.0});
            t.z = {{p, 0.0}, {p, 2.0 * p}};
            t.y = {std::abs(t.z[0]), std::abs(t.z[1])};
            zIdx.addTrace(std::move(t));
        }
        app::SweepSliceOptions zOpts;
        zOpts.sweepVar = "W";
        zOpts.x0 = 1.0;
        const auto zsw = zIdx.swapSweepAxis(zOpts);
        check(zsw.size() == 1 && zsw[0].z.size() == 2 && near(zsw[0].z[0].real(), 1.0) &&
                  near(zsw[0].z[0].imag(), 1.0) && near(zsw[0].z[1].real(), 3.0) && near(zsw[0].z[1].imag(), 3.0),
              "swapSweepAxis interpolates complex z vector accurately");
    }

    // 6. Dual-Y assignment + mixed-unit warnings
    std::printf("6. Dual-Y assignment and mixed-unit warnings\n");
    {
        app::FamilyIndex yIdx;
        yIdx.addTrace(makeTrace("v(out)", "tt", "", std::nullopt, "r", "time", "V", {0, 1}, {0, 1}, 0));
        yIdx.addTrace(makeTrace("i(vdd)", "tt", "", std::nullopt, "r", "time", "A", {0, 1}, {0, 1e-3}, 0));
        app::StripLayout yl;
        check(app::StripLayout::resolveAxis(yIdx, 0) == app::YAxis::Left &&
                  app::StripLayout::resolveAxis(yIdx, 1) == app::YAxis::Right &&
                  app::StripLayout::validateUnits(yIdx).empty(),
              "Auto separates V onto Left and A onto Right with no warnings");

        const auto autoShift = yl.setTraceYAxis(yIdx, 1, app::YAxis::Left);
        check(autoShift.empty() && app::StripLayout::resolveAxis(yIdx, 1) == app::YAxis::Left &&
                  app::StripLayout::resolveAxis(yIdx, 0) == app::YAxis::Right,
              "Explicit Left (A) shifts Auto (V) to Right without warning");

        const auto warns = yl.setTraceYAxis(yIdx, 0, app::YAxis::Left);
        check(warns.size() == 1 && warns[0].axis == app::YAxis::Left &&
                  warns[0].units == QStringList({"A", "V"}) && warns[0].message.contains("mixes incompatible units"),
              "Forcing both V and A onto Left emits mixed-unit warning");

        const auto warns2 = yl.setTraceYAxis(yIdx, 0, app::YAxis::Right);
        check(warns2.empty() && app::StripLayout::resolveAxis(yIdx, 0) == app::YAxis::Right &&
                  app::StripLayout::resolveAxis(yIdx, 1) == app::YAxis::Left,
              "Explicit Right (V) and Left (A) clears mixed-unit warning");

        yIdx.addTrace(makeTrace("gain", "tt", "", std::nullopt, "r", "time", "dB", {0, 1}, {10, 20}, 0));
        yl.setTraceYAxis(yIdx, 2, app::YAxis::Right);
        const auto warns3 = app::StripLayout::validateStripUnits(yIdx, 0);
        check(warns3.size() == 1 && warns3[0].axis == app::YAxis::Right && warns3[0].units == QStringList({"V", "dB"}),
              "Mixing V and dB on Right emits Right-axis warning");
    }

    // 7. Strict fail-closed refusals
    std::printf("7. Fail-closed refusals\n");
    {
        app::FamilyIndex bad;
        check(throwsWith([&] { bad.addTrace(makeTrace("  ", "", "", std::nullopt, "", "", "", {}, {})); }, "non-empty signal"),
              "refuses empty signal");
        check(throwsWith([&] { bad.addTrace(makeTrace("v", "", "", std::nullopt, "", "", "", {0, 1}, {0})); }, "mismatched x"),
              "refuses mismatched x/y");
        check(throwsWith([&] {
                  auto t = makeTrace("v", "", "", std::nullopt, "", "", "", {0, 1}, {0, 1});
                  t.z = {{0, 0}};
                  bad.addTrace(t);
              }, "mismatched z"),
              "refuses mismatched z/x");
        check(throwsWith([&] { bad.addTrace(makeTrace("v", "", "", std::nullopt, "", "", "", {0}, {0}, -1)); }, "negative strip"),
              "refuses negative strip index");
        check(throwsWith([&] { bad.addTrace(makeTrace("v", "", "", 1.0, "", "", "", {0}, {0})); }, "without a sweep variable"),
              "refuses sweepValue without sweepVar");
        check(throwsWith([&] { bad.addTrace(makeTrace("v", "", "Vg", std::nan(""), "", "", "", {0}, {0})); }, "non-finite sweep"),
              "refuses NaN sweepValue");
        check(throwsWith([&] { bad.addTrace(makeTrace("v", "", "", std::nullopt, "", "", "", {std::numeric_limits<double>::infinity()}, {0})); }, "non-finite x"),
              "refuses infinite x");
        {
            auto t1 = makeTrace("v", "", "", std::nullopt, "", "", "", {0}, {0});
            t1.id = 7;
            bad.addTrace(t1);
            check(throwsWith([&] { bad.addTrace(t1); }, "duplicate trace id"), "refuses duplicate trace id");
        }
        check(throwsWith([&] { sim::Plot p; p.vectors = {"time"}; p.data = {{}}; bad.addPlot(p); }, "at least a scale"),
              "addPlot refuses plot with fewer than 2 vectors");
        check(throwsWith([&] {
                  sim::Plot p;
                  p.vectors = {"time", "v(a)"};
                  p.data = {{{0, 0}, {1, 0}}, {{0, 0}}};
                  bad.addPlot(p);
              }, "expected 2"),
              "addPlot refuses mismatched vector column lengths");
        check(throwsWith([&] { bad.selectFamily(app::FamilyFilter{}); }, "at least one family criterion"),
              "selectFamily refuses empty filter");
        check(throwsWith([&] {
                  app::FamilyFilter f;
                  f.sweepValue = 1.0;
                  bad.selectFamily(f);
              }, "requires a non-empty sweepVar"),
              "selectFamily refuses sweepValue without sweepVar");
        app::StripLayout bl;
        check(throwsWith([&] { bl.combineSelectedStrips(bad); }, "select at least one"),
              "combineSelectedStrips refuses 0 selected");
        bad.setTraceSelected(0, true);
        check(throwsWith([&] { bl.combineSelectedStrips(bad, -1); }, "at least two"),
              "combineSelectedStrips refuses 1 selected with targetStrip=-1");
        check(throwsWith([&] { bl.combineSelectedStrips(bad, 5); }, "out of range"),
              "combineSelectedStrips refuses out-of-range targetStrip");
        bad.clearSelection();
        check(throwsWith([&] { bl.setSelectedYAxis(bad, app::YAxis::Right); }, "select at least one"),
              "setSelectedYAxis refuses 0 selected");
        check(throwsWith([&] { app::yAxisFromString("middle"); }, "invalid Y axis"), "refuses invalid Y axis string");
        check(throwsWith([&] { app::groupByFromString("color"); }, "invalid groupBy"), "refuses invalid groupBy string");

        // swapSweepAxis refusals
        app::FamilyIndex sw;
        sw.addTrace(makeTrace("v(a)", "tt", "Vg", 0.5, "r", "time", "V", {0, 1, 2}, {0, 1, 2}));
        sw.addTrace(makeTrace("v(a)", "tt", "Vg", 1.0, "r", "time", "V", {0, 1, 2}, {0, 2, 4}));
        sw.addTrace(makeTrace("v(a)", "ss", "Vg", 0.5, "r", "time", "V", {0, 1, 2}, {0, 1, 2}));
        sw.addTrace(makeTrace("v(a)", "ss", "Vg", 1.0, "r", "time", "V", {0, 1, 2}, {0, 2, 4}));
        sw.addTrace(makeTrace("v(a)", "ss", "Vg", 1.5, "r", "time", "V", {0, 1, 2}, {0, 3, 6}));
        check(throwsWith([&] { sw.swapSweepAxis(sliceOpts("", 1.0)); }, "non-empty sweep"), "swapSweepAxis refuses empty param");
        check(throwsWith([&] { sw.swapSweepAxis(sliceOpts("temp", 1.0)); }, "no matching traces carry") &&
                  throwsWith([&] { sw.swapSweepAxis(sliceOpts("temp", 1.0)); }, "available: Vg"),
              "swapSweepAxis refuses missing param and names available parameters");
        check(throwsWith([&] { sw.swapSweepAxis(sliceOpts("Vg", 1.0)); }, "mismatched sweep lengths"), "swapSweepAxis refuses mismatched sweep lengths");
        sw.removeTrace(4);  // now tt and ss both have {0.5, 1.0}
        check(throwsWith([&] { sw.swapSweepAxis(sliceOpts("Vg", -0.1)); }, "outside trace"), "swapSweepAxis refuses x0 below range");
        check(throwsWith([&] { sw.swapSweepAxis(sliceOpts("Vg", 2.5)); }, "outside trace"), "swapSweepAxis refuses x0 above range");
        check(throwsWith([&] { sw.swapSweepAxis(sliceOpts("Vg", 0.0, true)); }, "above 0"), "swapSweepAxis refuses x0<=0 with logX");
        sw.addTrace(makeTrace("v(a)", "tt", "Vg", 0.5, "r", "time", "V", {0, 1, 2}, {0, 1, 2}));
        check(throwsWith([&] { sw.swapSweepAxis(sliceOpts("Vg", 1.0)); }, "duplicate Vg"), "swapSweepAxis refuses duplicate sweepValue");
        sw.removeTrace(4);
        sw.mutableTraceAt(0).x = {0.0, 2.0, 1.0};
        check(throwsWith([&] { sw.swapSweepAxis(sliceOpts("Vg", 1.0)); }, "non-monotonic"), "swapSweepAxis refuses non-monotonic x");
        sw.mutableTraceAt(0).x = {0.0, 1.0, 2.0};
        sw.mutableTraceAt(1).sweepValue = 1.25;
        check(throwsWith([&] { sw.swapSweepAxis(sliceOpts("Vg", 1.0)); }, "mismatched sweep values"), "swapSweepAxis refuses mismatched sweep grid");
        sw.mutableTraceAt(1).sweepValue = 1.0;
        sw.mutableTraceAt(1).unit = "A";
        check(throwsWith([&] { sw.swapSweepAxis(sliceOpts("Vg", 1.0)); }, "mixes units"), "swapSweepAxis refuses mixed units within a sweep family");
    }

    // 8. Strict JSON round-trip
    std::printf("8. Strict JSON round-trip\n");
    {
        app::FamilyIndex src;
        auto t0 = makeTrace("v(out)", "tt", "Vg", 1.25, "r1", "time", "V", {0.0, 1.0}, {1.0, 2.0}, 0, app::YAxis::Left);
        t0.color = QColor("#ff112233");
        t0.dashed = true;
        t0.selected = true;
        t0.z = {{1.0, -0.5}, {2.0, 0.25}};
        auto t1 = makeTrace("i(vdd)", "ss", "", std::nullopt, "r2", "time", "A", {0.0, 1.0}, {0.1, 0.2}, 2, app::YAxis::Right);
        t1.visible = false;
        src.addTrace(t0);
        src.addTrace(t1);

        const QByteArray bytes = QJsonDocument(src.toJson()).toJson(QJsonDocument::Compact);
        const QJsonObject parsed = QJsonDocument::fromJson(bytes).object();
        const app::FamilyIndex rt = app::FamilyIndex::fromJson(parsed);
        bool same = rt.size() == 2 && rt.traceAt(0).id == 1 && rt.traceAt(1).id == 2 &&
                    rt.traceAt(0).signal == "v(out)" && rt.traceAt(0).corner == "tt" &&
                    rt.traceAt(0).sweepVar == "Vg" && rt.traceAt(0).sweepValue == 1.25 &&
                    rt.traceAt(0).yAxis == app::YAxis::Left && rt.traceAt(0).stripIndex == 0 &&
                    rt.traceAt(0).selected && rt.traceAt(0).dashed && rt.traceAt(0).color == QColor("#ff112233") &&
                    rt.traceAt(0).z.size() == 2 && near(rt.traceAt(0).z[1].imag(), 0.25) &&
                    !rt.traceAt(1).sweepValue.has_value() && !rt.traceAt(1).visible &&
                    rt.traceAt(1).stripIndex == 2 && rt.traceAt(1).yAxis == app::YAxis::Right;
        check(same, "FamilyIndex JSON round-trip preserves metadata, layout, color, selection, and complex z");

        app::StripLayout sl;
        sl.capture(src);
        const QJsonObject slJson = QJsonDocument::fromJson(QJsonDocument(sl.toJson()).toJson()).object();
        const app::StripLayout slRt = app::StripLayout::fromJson(slJson);
        app::FamilyIndex dst = rt;
        dst.mutableTraceAt(0).stripIndex = 5;
        dst.mutableTraceAt(0).yAxis = app::YAxis::Auto;
        dst.mutableTraceAt(0).selected = false;
        slRt.applyTo(dst);
        check(dst.traceAt(0).stripIndex == 0 && dst.traceAt(0).yAxis == app::YAxis::Left && dst.traceAt(0).selected,
              "StripLayout JSON round-trip and applyTo restore strip/axis/selection");

        // Malformed JSON refusals
        QJsonObject badVer = parsed;
        badVer["version"] = 2;
        check(throwsWith([&] { app::FamilyIndex::fromJson(badVer); }, "version must be 1"), "fromJson refuses version != 1");

        QJsonObject extra = parsed;
        extra["bogus"] = 123;
        check(throwsWith([&] { app::FamilyIndex::fromJson(extra); }, "unexpected field"), "fromJson refuses unexpected top-level field");

        QJsonObject badNext = parsed;
        badNext["nextId"] = 1;
        check(throwsWith([&] { app::FamilyIndex::fromJson(badNext); }, "smaller than"), "fromJson refuses too-small nextId");

        QJsonObject badTraceObj = parsed;
        QJsonArray tArr = badTraceObj.value("traces").toArray();
        QJsonObject tr0 = tArr.at(0).toObject();
        tr0["stripIndex"] = 1.5;
        tArr[0] = tr0;
        badTraceObj["traces"] = tArr;
        check(throwsWith([&] { app::FamilyIndex::fromJson(badTraceObj); }, "must be an integer"), "fromJson refuses non-integer stripIndex");

        QJsonObject badSl = slJson;
        QJsonArray eArr = badSl.value("entries").toArray();
        QJsonObject e0 = eArr.at(0).toObject();
        e0["id"] = 999;
        eArr[0] = e0;
        badSl["entries"] = eArr;
        check(throwsWith([&] { app::StripLayout::fromJson(badSl).applyTo(dst); }, "unknown trace id"),
              "StripLayout::applyTo refuses unknown trace id");
    }

    // 9. FamilyPanel offscreen widget assertions
    std::printf("9. FamilyPanel widget checks\n");
    {
        app::FamilyPanel panel;
        int layoutEvents = 0;
        int selEvents = 0;
        int swapEvents = 0;
        int warnCount = 0;
        QObject::connect(&panel, &app::FamilyPanel::layoutChanged, [&] { ++layoutEvents; });
        QObject::connect(&panel, &app::FamilyPanel::selectionChanged, [&] { ++selEvents; });
        QObject::connect(&panel, &app::FamilyPanel::sweepAxisSwapped, [&](const std::vector<app::FamilyTrace>& ts) {
            swapEvents += static_cast<int>(ts.size());
        });
        QObject::connect(&panel, &app::FamilyPanel::warningsChanged, [&](const std::vector<app::StripLayout::AxisWarning>& ws) {
            warnCount = static_cast<int>(ws.size());
        });

        // All interactive controls tagged with property("api", "waveform_*")
        bool apiOk = true;
        for (QWidget* w : std::vector<QWidget*>{panel.groupByCombo(), panel.tree(), panel.stripByFamilyButton(),
                                                panel.combineSelectedButton(), panel.swapXAxisButton(),
                                                panel.assignLeftYButton(), panel.assignRightYButton()}) {
            const QString api = w->property("api").toString();
            if (!api.startsWith("waveform_")) apiOk = false;
        }
        check(apiOk, "all FamilyPanel controls have property(\"api\", \"waveform_*\")");

        // No sweep vars yet: clicking Swap X Axis… refuses gracefully into statusLabel
        panel.swapXAxisButton()->click();
        check(panel.statusLabel()->text().contains("No sweep variable"),
              "Swap X Axis button refuses cleanly when no sweep variable exists");

        app::FamilyIndex pIdx;
        pIdx.addTrace(makeTrace("v(out)", "tt", "Vg", 0.5, "r1", "time", "V", {0.0, 1.0}, {0.5, 1.5}, 0));
        pIdx.addTrace(makeTrace("v(out)", "tt", "Vg", 1.0, "r1", "time", "V", {0.0, 1.0}, {1.0, 3.0}, 0));
        pIdx.addTrace(makeTrace("i(vdd)", "ss", "Vg", 0.5, "r1", "time", "A", {0.0, 1.0}, {0.1, 0.2}, 0));
        pIdx.addTrace(makeTrace("i(vdd)", "ss", "Vg", 1.0, "r1", "time", "A", {0.0, 1.0}, {0.2, 0.4}, 0));
        panel.setIndex(pIdx);
        check(panel.tree()->topLevelItemCount() == 2 &&
                  panel.tree()->topLevelItem(0)->text(0).startsWith("i(vdd)") &&
                  panel.tree()->topLevelItem(1)->text(0).startsWith("v(out)"),
              "FamilyPanel groups traces deterministically by Signal");

        panel.setGroupBy(app::FamilyGroupBy::Corner);
        check(panel.tree()->topLevelItemCount() == 2 &&
                  panel.tree()->topLevelItem(0)->text(0).startsWith("ss") &&
                  panel.tree()->topLevelItem(1)->text(0).startsWith("tt"),
              "FamilyPanel regroups cleanly by Corner");

        panel.stripByFamilyButton()->click();
        check(app::StripLayout::stripCount(panel.index()) == 2 &&
                  panel.index().traceAt(0).stripIndex == 1 && panel.index().traceAt(2).stripIndex == 0,
              "Strip by Family button separates corners into contiguous strips");

        // Select all items via tree and combine into one strip (mixing V and A on Auto -> still separated Left/Right)
        panel.tree()->selectAll();
        check(panel.selectedTraceIndices().size() == 4 && selEvents >= 1,
              "Selecting all tree items syncs FamilyIndex selection and emits selectionChanged");
        panel.combineSelectedButton()->click();
        check(app::StripLayout::stripCount(panel.index()) == 1 && warnCount == 0,
              "Combine Selected button merges selected strips cleanly with no Auto unit warning");

        // Explicitly assign all 4 traces (V + A) to Left Y -> warning label becomes visible
        panel.tree()->selectAll();
        panel.assignLeftYButton()->click();
        check(warnCount == 1 && !panel.warningLabel()->isHidden() && panel.warningLabel()->text().contains("incompatible units"),
              "Assign Left Y button triggers mixed-unit warning in FamilyPanel");

        // Select only v(out) (indices 0,1 via Corner=tt group) and assign Right Y -> clears warning
        panel.tree()->clearSelection();
        panel.tree()->topLevelItem(1)->setSelected(true);  // tt group
        panel.assignRightYButton()->click();
        check(warnCount == 0 && panel.warningLabel()->isHidden(),
              "Assign Right Y button clears mixed-unit warning once units separate");

        // Toggle visibility checkbox off on first child
        panel.tree()->topLevelItem(0)->child(0)->setCheckState(0, Qt::Unchecked);
        const int toggledIdx = panel.tree()->topLevelItem(0)->child(0)->data(0, Qt::UserRole).toInt();
        check(!panel.index().traceAt(toggledIdx).visible, "tree checkbox toggles trace visibility");

        // Programmatic swapSweepAxis emits signal and stores result
        const auto res = panel.swapSweepAxis(sliceOpts("Vg", 0.5));
        check(res.size() == 2 && swapEvents == 2 && panel.lastSwapped().size() == 2 &&
                  panel.statusLabel()->text().contains("Swapped X axis to Vg"),
              "FamilyPanel::swapSweepAxis emits sweepAxisSwapped and updates status");
        check(layoutEvents >= 4, "FamilyPanel emits layoutChanged on actions");
    }

    std::printf("\nResult: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
