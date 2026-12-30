// test_rudy: closed-form verification of RUDY demand conservation, degenerate 1D nets, filtering, overflow,
// Facts/DEF entry points, invalid-input refusals, 5,000-net runtime, and ::gui:: Tcl namespace aliases.
#include "app/console.h"
#include "app/session.h"
#include "flow/rudy.h"

#include <QApplication>
#include <QJsonArray>
#include <QJsonObject>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <limits>
#include <random>
#include <stdexcept>
#include <string>
#include <unistd.h>
#include <vector>

namespace fs = std::filesystem;

static int g_fail = 0;

static void check(bool ok, const std::string& what) {
    std::printf("  [%s] %s\n", ok ? "PASS" : "FAIL", what.c_str());
    if (!ok) ++g_fail;
}

static bool near(double a, double b, double tol = 1e-9) {
    return std::fabs(a - b) <= tol;
}

static double sumGrid(const std::vector<double>& g) {
    double s = 0.0;
    for (double v : g) s += v;
    return s;
}

template <typename Fn>
static void checkThrows(Fn&& fn, const std::string& what) {
    bool threw = false;
    try {
        fn();
    } catch (const std::invalid_argument&) {
        threw = true;
    } catch (const std::runtime_error&) {
        threw = true;
    }
    check(threw, what);
}

static void testAnalyticDiagonal() {
    // Non-aligned 2-pin diagonal net crossing multiple tile boundaries.
    const double x0 = 1.3, y0 = 2.7, x1 = 17.9, y1 = 14.2;
    const double w = 0.6;
    flow::RudyOptions opts;
    opts.nx = 8;
    opts.ny = 6;
    opts.wireWidth = w;
    opts.minSpan = 0.2;
    const flow::RudyResult r = flow::computeRudy(20.0, 18.0, {{"diag", {{x0, y0}, {x1, y1}}}}, opts);

    const double tileArea = r.dx * r.dy;
    const double hInt = sumGrid(r.horizontal) * tileArea;
    const double vInt = sumGrid(r.vertical) * tileArea;
    const double tInt = sumGrid(r.total) * tileArea;
    const double expectedH = (x1 - x0) * w;
    const double expectedV = (y1 - y0) * w;
    const double expectedT = expectedH + expectedV;
    std::printf("    diag integral: h=%.9f (exp %.9f) v=%.9f (exp %.9f) total=%.9f (exp %.9f)\n",
                hInt, expectedH, vInt, expectedV, tInt, expectedT);

    check(near(hInt, expectedH, 1e-9), "diagonal net conserves horizontal demand integral");
    check(near(vInt, expectedV, 1e-9), "diagonal net conserves vertical demand integral");
    check(near(tInt, expectedT, 1e-9), "diagonal net conserves total HPWL*w integral");
    check(r.netCount == 1 && r.skippedNets == 0, "diagonal net counts 1 active, 0 skipped");
    check(near(r.totalHpwl, (x1 - x0) + (y1 - y0), 1e-9), "totalHpwl matches exact HPWL");
    check(near(r.mean * (20.0 * 18.0), expectedT, 1e-9), "mean matches area-averaged total demand");
    check(r.overflow.empty(), "overflow stays empty when capacity is unset");

    // Verify exact heat map and JSON schema parity with flow::heatMap().
    const flow::HeatMap hm = r.toHeatMap("total");
    check(hm.xs.size() == 9 && hm.ys.size() == 7 && hm.values.size() == 48 && !hm.unit.empty(),
          "toHeatMap matches flow::HeatMap dimensions and unit");
    const QJsonObject j = r.toJson("demo/run.1", "place", {"L1", "L2"});
    check(j.value("kind").toString() == "rudy" && j.value("x_um").toArray().size() == 9 &&
              j.value("y_um").toArray().size() == 7 && j.value("values").toArray().size() == 48 &&
              j.value("layers").toArray().size() == 2 && j.value("run").toString() == "demo/run.1" &&
              j.value("stage").toString() == "place" && j.value("min").isDouble() && j.value("max").isDouble() &&
              j.value("net_count").toInt() == 1 && j.value("skipped_nets").toInt() == 0,
          "toJson emits flow_heat_map schema plus RUDY summary fields");
    checkThrows([&] { (void)r.toHeatMap("overflow"); }, "toHeatMap(overflow) refused without capacity");
    checkThrows([&] { (void)r.toHeatMap("utilization"); }, "toHeatMap(utilization) refused without capacity");
    checkThrows([&] { (void)r.toHeatMap("bogus"); }, "toHeatMap(bogus) refused");
}

static void testDegenerate1DAndFiltering() {
    flow::RudyOptions opts;
    opts.nx = 5;
    opts.ny = 4;
    opts.wireWidth = 0.5;
    opts.minSpan = 0.4;
    opts.skipPowerGround = true;

    // 1D horizontal net lying directly on top die edge (y == 20.0) must remain finite and conserve demand.
    const flow::RudyResult hRes = flow::computeRudy(20.0, 20.0, {{"h1d", {{2.0, 20.0}, {18.0, 20.0}}}}, opts);
    const double hArea = hRes.dx * hRes.dy;
    check(std::isfinite(hRes.peak) && hRes.peak > 0.0 && near(sumGrid(hRes.horizontal) * hArea, 16.0 * 0.5, 1e-9) &&
              near(sumGrid(hRes.vertical) * hArea, 0.0, 1e-12),
          "1D horizontal boundary net stays finite and conserves exact demand");

    // 1D vertical net.
    const flow::RudyResult vRes = flow::computeRudy(20.0, 20.0, {{"v1d", {{5.0, 1.0}, {5.0, 11.0}}}}, opts);
    check(std::isfinite(vRes.peak) && vRes.peak > 0.0 && near(sumGrid(vRes.vertical) * hArea, 10.0 * 0.5, 1e-9) &&
              near(sumGrid(vRes.horizontal) * hArea, 0.0, 1e-12),
          "1D vertical net stays finite and conserves exact demand");

    // Filtering: power/ground, single-pin, empty, and coincident multi-pin nets skipped.
    const std::vector<flow::RudyNet> mixed = {
        {"vdd", {{0.0, 0.0}, {20.0, 20.0}}, true},
        {"gnd", {{0.0, 20.0}, {20.0, 0.0}}, true},
        {"one_pin", {{4.0, 4.0}}, false},
        {"empty_net", {}, false},
        {"zero_span", {{7.0, 7.0}, {7.0, 7.0}}, false},
        {"sig", {{0.0, 0.0}, {10.0, 10.0}}, false},
    };
    const flow::RudyResult mRes = flow::computeRudy(20.0, 20.0, mixed, opts);
    check(mRes.netCount == 1 && mRes.skippedNets == 5 &&
              near(sumGrid(mRes.total) * hArea, 20.0 * 0.5, 1e-9),
          "power/ground, single-pin, empty, and zero-span nets skipped cleanly");

    // Explicit caller flag skipPowerGround = false includes them.
    opts.skipPowerGround = false;
    const flow::RudyResult incRes = flow::computeRudy(20.0, 20.0, mixed, opts);
    check(incRes.netCount == 3 && incRes.skippedNets == 3, "skipPowerGround=false includes flagged PG nets");
}

static void testOverflowMath() {
    // One 2D net filling the whole 10x10 die with wireWidth = 2.0:
    // dh = 2.0 / 10.0 = 0.2, dv = 2.0 / 10.0 = 0.2, total = 0.4 everywhere.
    flow::RudyOptions opts;
    opts.nx = 2;
    opts.ny = 2;
    opts.wireWidth = 2.0;
    opts.hCapPerTile = 0.12;
    opts.vCapPerTile = 0.25;
    const flow::RudyResult r = flow::computeRudy(10.0, 10.0, {{"full", {{0.0, 0.0}, {10.0, 10.0}}}}, opts);
    check(r.overflow.size() == 4, "overflow grid populated when capacity > 0");
    bool allExact = true;
    for (size_t k = 0; k < 4; ++k) {
        allExact = allExact && near(r.horizontal[k], 0.2) && near(r.vertical[k], 0.2) &&
                   near(r.total[k], 0.4) && near(r.overflow[k], 0.08);
    }
    check(allExact, "overflow matches max(0, h - hCap) + max(0, v - vCap) exactly");
    const flow::HeatMap util = r.toHeatMap("utilization");
    check(near(util.values[0], 100.0 * 0.4 / 0.37), "utilization heat map matches total / (hCap + vCap)");
    const QJsonObject j = r.toJson();
    check(j.contains("overflow") && j.value("overflow").toArray().size() == 4, "toJson includes overflow when present");
}

static void testInvalidInputs() {
    const std::vector<flow::RudyNet> okNet = {{"n", {{0.0, 0.0}, {5.0, 5.0}}}};
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();

    checkThrows([&] { (void)flow::computeRudy(0.0, 10.0, okNet); }, "zero die width refused");
    checkThrows([&] { (void)flow::computeRudy(10.0, -5.0, okNet); }, "negative die height refused");
    checkThrows([&] { (void)flow::computeRudy({0.0, 0.0, nan, 10.0}, okNet); }, "NaN die bound refused");
    checkThrows([&] { flow::RudyOptions o; o.nx = 0; (void)flow::computeRudy(10.0, 10.0, okNet, o); }, "nx=0 refused");
    checkThrows([&] { flow::RudyOptions o; o.ny = -2; (void)flow::computeRudy(10.0, 10.0, okNet, o); }, "ny<0 refused");
    checkThrows([&] { flow::RudyOptions o; o.nx = 2001; (void)flow::computeRudy(10.0, 10.0, okNet, o); }, "nx>2000 refused");
    checkThrows([&] { flow::RudyOptions o; o.wireWidth = 0.0; (void)flow::computeRudy(10.0, 10.0, okNet, o); }, "wireWidth=0 refused");
    checkThrows([&] { flow::RudyOptions o; o.minSpan = -1.0; (void)flow::computeRudy(10.0, 10.0, okNet, o); }, "minSpan<0 refused");
    checkThrows([&] { flow::RudyOptions o; o.hCapPerTile = -0.1; (void)flow::computeRudy(10.0, 10.0, okNet, o); }, "negative hCap refused");
    checkThrows([&] { flow::RudyOptions o; o.vCapPerTile = inf; (void)flow::computeRudy(10.0, 10.0, okNet, o); }, "infinite vCap refused");
    checkThrows([&] { (void)flow::computeRudy(10.0, 10.0, {{"bad", {{1.0, nan}, {2.0, 3.0}}}}); }, "NaN pin coord refused");
    checkThrows([&] { (void)flow::computeRudy(10.0, 10.0, {{"bad", {{inf, 1.0}, {2.0, 3.0}}}}); }, "Inf pin coord refused");
}

static void testFactsAndDef(const fs::path& dir) {
    // Facts round-trip with derived capacities and PG skipping.
    flow::Facts f;
    f.die = {0.0, 0.0, 20.0, 20.0};
    f.layers = {{"L_H", "HORIZONTAL", 0.5}, {"L_V", "VERTICAL", 1.0}};
    f.pins = {
        {0, 0, "A", "OUTPUT", 2.0, 4.0},
        {1, 0, "B", "INPUT", 18.0, 14.0},
        {0, 1, "VP", "INOUT", 0.0, 0.0},
        {1, 1, "VP", "INOUT", 20.0, 20.0},
    };
    f.nets = {
        {"sig", "SIGNAL", {0, 1}, {}},
        {"pwr", "POWER", {2, 3}, {}},
    };
    flow::RudyOptions fOpts;
    fOpts.nx = 4;
    fOpts.ny = 4;
    fOpts.wireWidth = 0.5;
    const flow::RudyResult fr = flow::computeRudyFromFacts(f, fOpts);
    check(near(fr.hCapPerTile, 1.0) && near(fr.vCapPerTile, 0.5) && near(fr.minSpan, 0.5) &&
              fr.netCount == 1 && fr.skippedNets == 1 &&
              near(sumGrid(fr.total) * fr.dx * fr.dy, (16.0 + 10.0) * 0.5, 1e-9),
          "computeRudyFromFacts derives capacities/pitch from layers and skips PG nets");

    // DEF round-trip reusing DEFParser.
    const fs::path defFile = dir / "block.def";
    std::ofstream(defFile) <<
        "VERSION 5.8 ;\n"
        "DESIGN tiny ;\n"
        "UNITS DISTANCE MICRONS 1000 ;\n"
        "DIEAREA ( 0 0 ) ( 20000 20000 ) ;\n"
        "TRACKS X 250 DO 40 STEP 500 LAYER L_V ;\n"
        "TRACKS Y 500 DO 20 STEP 1000 LAYER L_H ;\n"
        "COMPONENTS 2 ;\n"
        "- u1 cellA + PLACED ( 2000 4000 ) N ;\n"
        "- u2 cellB + FIXED ( 18000 14000 ) N ;\n"
        "END COMPONENTS\n"
        "PINS 1 ;\n"
        "- p_in + NET n1 + DIRECTION INPUT + PLACED ( 0 4000 ) N ;\n"
        "END PINS\n"
        "NETS 2 ;\n"
        "- n1 ( u1 Y ) ( u2 A ) ( PIN p_in ) + USE SIGNAL ;\n"
        "- vdd ( u1 VP ) ( u2 VP ) + USE POWER ;\n"
        "END NETS\n"
        "END DESIGN\n";
    flow::RudyOptions dOpts;
    dOpts.nx = 4;
    dOpts.ny = 4;
    dOpts.wireWidth = 0.5;
    const flow::RudyResult dr = flow::computeRudyFromDef(defFile.string(), dOpts);
    // n1 bbox: [0, 18] x [4, 14] => HPWL = 28 um
    check(near(dr.hCapPerTile, 0.5) && near(dr.vCapPerTile, 1.0) && near(dr.minSpan, 0.5) &&
              dr.netCount == 1 && dr.skippedNets == 1 &&
              near(sumGrid(dr.total) * dr.dx * dr.dy, 28.0 * 0.5, 1e-9),
          "computeRudyFromDef parses DIEAREA/TRACKS/COMPONENTS/PINS/NETS and conserves demand");

    checkThrows([&] { (void)flow::computeRudyFromDef((dir / "missing.def").string(), dOpts); },
                "missing DEF file refused");

    const fs::path badDef = dir / "bad.def";
    std::ofstream(badDef) <<
        "VERSION 5.8 ;\nDESIGN bad ;\nUNITS DISTANCE MICRONS 1000 ;\n"
        "DIEAREA ( 0 0 ) ( 10000 10000 ) ;\nCOMPONENTS 1 ;\n- u1 cellA + UNPLACED ;\nEND COMPONENTS\n"
        "NETS 1 ;\n- n1 ( u1 A ) ( u2 B ) ;\nEND NETS\nEND DESIGN\n";
    checkThrows([&] { (void)flow::computeRudyFromDef(badDef.string(), dOpts); },
                "DEF net referencing unplaced/missing component refused");
}

static void testPerformance5kNets() {
    std::mt19937 rng(42);
    std::uniform_real_distribution<double> pos(0.0, 1000.0);
    std::uniform_int_distribution<int> pinCount(2, 5);
    std::vector<flow::RudyNet> nets;
    nets.reserve(5000);
    double expectedTotal = 0.0;
    const double w = 0.5;
    for (int i = 0; i < 5000; ++i) {
        flow::RudyNet n;
        n.name = "n" + std::to_string(i);
        const int np = pinCount(rng);
        double x0 = 1e9, x1 = -1e9, y0 = 1e9, y1 = -1e9;
        for (int p = 0; p < np; ++p) {
            const double x = pos(rng), y = pos(rng);
            n.pins.push_back({x, y});
            x0 = std::min(x0, x), x1 = std::max(x1, x);
            y0 = std::min(y0, y), y1 = std::max(y1, y);
        }
        expectedTotal += ((x1 - x0) + (y1 - y0)) * w;
        nets.push_back(std::move(n));
    }
    flow::RudyOptions opts;
    opts.nx = 64;
    opts.ny = 64;
    opts.wireWidth = w;
    opts.minSpan = 0.2;
    const auto t0 = std::chrono::steady_clock::now();
    const flow::RudyResult r = flow::computeRudy(1000.0, 1000.0, nets, opts);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    const double actualTotal = sumGrid(r.total) * r.dx * r.dy;
    std::printf("    5k nets (64x64): %.3f ms, total=%.6f (exp %.6f)\n", ms, actualTotal, expectedTotal);
    check(ms < 100.0, "5,000-net RUDY completes well under 100 ms");
    check(near(actualTotal, expectedTotal, 1e-4), "5,000-net RUDY conserves total demand");
}

static void testGuiTclAliases(const fs::path& dir) {
    const fs::path ws = dir / "gui.libs";
    std::ofstream(ws) << "";
    app::Session session(QString::fromStdString(ws.string()));

    // Register a mock subset: layout_view_heat and ui_grab only (leave others unregistered).
    QString lastHeatKind;
    QString lastHeatRun;
    session.addCommand({
        "layout_view_heat",
        "Mock heat map command.",
        cmd::object({{"run", cmd::param("string", "run")}, {"kind", cmd::param("string", "kind")}}),
        [&](cmd::Context&, const QJsonObject& a) {
            lastHeatRun = a.value("run").toString();
            lastHeatKind = a.value("kind").toString();
            return QJsonValue(QJsonObject{{"ok_kind", lastHeatKind}, {"ok_run", lastHeatRun}});
        },
        true,
    });
    session.addCommand({
        "ui_grab",
        "Mock grab command.",
        cmd::object({{"path", cmd::param("string", "path")}}),
        [](cmd::Context&, const QJsonObject& a) { return QJsonValue(QJsonArray{a.value("path").toString(), 64}); },
        true,
    });

    app::Console console(session, "tcl");
    const QString listed = console.evaluate("::gui::list_commands");
    check(listed.contains("::gui::show_heatmap") && listed.contains("layout_view_heat") &&
              listed.contains("::gui::clear_heatmap") && listed.contains("::gui::dump_image") &&
              !listed.contains("::gui::highlight_clock") && !listed.contains("::gui::select") &&
              !listed.contains("::gui::fit"),
          "::gui::list_commands lists only aliases with registered target commands");

    const QString shown = console.evaluate("::gui::show_heatmap -run demo/run.1 -kind density");
    check(lastHeatRun == "demo/run.1" && lastHeatKind == "density" && shown.contains("density"),
          "::gui::show_heatmap forwards to layout_view_heat");

    const QString cleared = console.evaluate("::gui::clear_heatmap -run demo/run.1");
    check(lastHeatRun == "demo/run.1" && lastHeatKind == "none" && cleared.contains("none"),
          "::gui::clear_heatmap forwards kind=none to layout_view_heat");

    const QString grabbed = console.evaluate("::gui::dump_image -path /tmp/mock.png");
    check(grabbed.contains("/tmp/mock.png"), "::gui::dump_image forwards to ui_grab");

    // Existing ::ov:: and global invocation remain intact.
    const QString ovRes = console.evaluate("::ov::layout_view_heat -run demo/run.2 -kind pins");
    check(lastHeatRun == "demo/run.2" && lastHeatKind == "pins" && ovRes.contains("pins"),
          "::ov:: namespace remains intact");

    // Unregistered alias target fails cleanly with a clear error message.
    bool failed = false;
    std::string errMsg;
    try {
        (void)console.evaluate("::gui::highlight_clock -run demo/run.1");
    } catch (const std::exception& e) {
        failed = true;
        errMsg = e.what();
    }
    check(failed && errMsg.find("highlight_clock") != std::string::npos &&
              errMsg.find("layout_view_clock") != std::string::npos,
          "unregistered ::gui:: alias fails closed naming alias and missing target");

    // Trying to override fixed -kind on ::gui::clear_heatmap fails closed.
    bool overrideFailed = false;
    try {
        (void)console.evaluate("::gui::clear_heatmap -run demo/run.1 -kind density");
    } catch (const std::exception&) {
        overrideFailed = true;
    }
    check(overrideFailed, "::gui::clear_heatmap refuses overriding -kind");
}

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    const fs::path dir = fs::temp_directory_path() / ("rudy_test_" + std::to_string(::getpid()));
    fs::remove_all(dir);
    fs::create_directories(dir);

    testAnalyticDiagonal();
    testDegenerate1DAndFiltering();
    testOverflowMath();
    testInvalidInputs();
    testFactsAndDef(dir);
    testPerformance5kNets();
    testGuiTclAliases(dir);

    fs::remove_all(dir);
    std::printf(g_fail ? "FAIL: %d\n" : "PASS\n", g_fail);
    return g_fail ? 1 : 0;
}
