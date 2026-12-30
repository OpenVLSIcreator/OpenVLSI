// test_map_overlay: unit and offscreen QImage tests for L1 MapOverlayModel, MapOverlayPainter, MapLegendWidget,
// pure flow-map helpers (channel congestion, block pin density, effective site utilization, voltage drop),
// exact bin-to-object overlap indexing, thresholds, JSON round-trip/refusal, and SelectionBus click wiring.
#include "app/map_overlay.h"
#include "app/theme.h"
#include "flow/rudy.h"

#include <QApplication>
#include <QColor>
#include <QImage>
#include <QJsonObject>
#include <QPainter>

#include <cmath>
#include <cstdio>
#include <limits>
#include <set>
#include <string>
#include <vector>

static int g_fail = 0;

static void check(bool ok, const std::string& what) {
    std::printf("  [%s] %s\n", ok ? "PASS" : "FAIL", what.c_str());
    if (!ok) ++g_fail;
}

static bool approx(double a, double b, double eps = 1e-6) {
    return std::fabs(a - b) <= eps;
}

static int diffPixels(const QImage& a, const QImage& b) {
    if (a.size() != b.size()) return -1;
    int diff = 0;
    for (int y = 0; y < a.height(); ++y) {
        for (int x = 0; x < a.width(); ++x) {
            if (a.pixel(x, y) != b.pixel(x, y)) ++diff;
        }
    }
    return diff;
}

static bool hasColorNear(const QImage& img, const QColor& target, int tol = 45) {
    for (int y = 0; y < img.height(); ++y) {
        for (int x = 0; x < img.width(); ++x) {
            const QColor c = img.pixelColor(x, y);
            if (std::abs(c.red() - target.red()) <= tol &&
                std::abs(c.green() - target.green()) <= tol &&
                std::abs(c.blue() - target.blue()) <= tol) {
                return true;
            }
        }
    }
    return false;
}

static flow::Facts makeFixture() {
    // 40 x 40 um die, 2x2 tiles of 20 um each. Generic layer names L1 (H), L2 (V).
    flow::Facts f;
    f.die = {0.0, 0.0, 40.0, 40.0};
    f.core = {2.0, 2.0, 38.0, 38.0};
    f.layers = {{"L1", "HORIZONTAL", 1.0}, {"L2", "VERTICAL", 1.0}};
    f.gridX = {0.0, 20.0};
    f.gridY = {0.0, 20.0};
    // Usage on tile (0,0) and (1,0): same usage 10, capacity 20 (50% global route).
    // Tile (1,0) will be half-covered by macro M0 -> 100% channel congestion!
    f.usage = {
        {0, 0, 0, 20.0, 10.0},
        {0, 1, 0, 20.0, 10.0},
        {1, 0, 1, 20.0, 4.0},
        {1, 1, 1, 20.0, 16.0},
    };

    // Logic cell U0 fully inside tile (0,0)
    flow::FactInst u0;
    u0.name = "U0"; u0.cell = "CELL_A"; u0.orient = "N";
    u0.box = {4.0, 4.0, 14.0, 14.0};  // 100 um2
    u0.signalPins = 2; u0.power = 1e-4;

    // Logic cell U1 spanning tile (0,0) and (1,0) across x=20
    flow::FactInst u1;
    u1.name = "U1"; u1.cell = "CELL_A"; u1.orient = "N";
    u1.box = {18.0, 22.0, 24.0, 30.0};  // 48 um2 (2x8 in (0,1), 4x8 in (1,1))
    u1.signalPins = 2; u1.power = 2e-4;

    // Logic cell U2 touching x=20 boundary from the left (must NOT overlap tile (1,0))
    flow::FactInst u2;
    u2.name = "U2"; u2.cell = "CELL_B"; u2.orient = "N";
    u2.box = {15.0, 5.0, 20.0, 10.0};
    u2.signalPins = 2; u2.power = 5e-5;

    // Physical-only filler (signalPins == 0): excluded from density & object indexing
    flow::FactInst fill;
    fill.name = "FILL0"; fill.cell = "FILLER"; fill.orient = "N";
    fill.box = {2.0, 2.0, 3.0, 3.0};
    fill.signalPins = 0;

    // Macro M0 covering half of tile (1,0): [20, 40] x [0, 10] = 200 of 400 um2 (openFrac = 0.5)
    flow::FactInst m0;
    m0.name = "M0"; m0.cell = "SRAM_BLK"; m0.orient = "N"; m0.role = "macro";
    m0.box = {20.0, 0.0, 40.0, 10.0};
    m0.signalPins = 2; m0.power = 5e-4;

    f.instances = {u0, u1, u2, fill, m0};

    // Nets & pins
    f.nets = {{"n0", "SIGNAL", {}, {}}, {"n1", "SIGNAL", {}, {}}, {"VDD", "POWER", {}, {}}};
    // Pin 0: U0/A inside (0,0)
    f.pins.push_back({0, 0, "A", "INPUT", 5.0, 5.0});
    // Pin 1: U1/Y exactly on interior corner (20, 20) -> assigned solely to (1,1)
    f.pins.push_back({1, 0, "Y", "OUTPUT", 20.0, 20.0});
    // Pin 2: M0/CLK (macro pin) inside (1,0)
    f.pins.push_back({4, 1, "CLK", "INPUT", 30.0, 8.0});
    // Pin 3: M0/Q (macro pin) inside (1,0)
    f.pins.push_back({4, 1, "Q", "OUTPUT", 35.0, 8.0});
    // Pin 4: top-level port on top-right boundary (40, 40) -> assigned solely to (1,1)
    f.pins.push_back({-1, 1, "OUT", "OUTPUT", 40.0, 40.0});
    // Pin 5: U2/Z on power net
    f.pins.push_back({2, 2, "Z", "OUTPUT", 18.0, 8.0});
    f.nets[0].pins = {0, 1};
    f.nets[1].pins = {2, 3, 4};
    f.nets[2].pins = {5};
    f.instances[0].pins = {0};
    f.instances[1].pins = {1};
    f.instances[2].pins = {5};
    f.instances[4].pins = {2, 3};

    // Detailed wires: one horizontal wire along interior edge y=20 -> belongs to upper row j=1
    f.wires = {
        {0, "L1", 5.0, 20.0, 15.0, 20.0},
        {1, "L2", 30.0, 5.0, 30.0, 35.0},
    };
    return f;
}

static bool hasId(const app::MapBinObjects* b, const QString& id) {
    if (!b) return false;
    for (const auto& o : b->objects) {
        if (o.id == id) return true;
    }
    return false;
}

int main(int argc, char** argv) {
    QApplication qapp(argc, argv);
    app::Theme::apply(qapp, app::Theme::Mode::Dark);

    const flow::Facts f = makeFixture();
    app::MapComputeOptions opts;
    opts.tileUm = 20.0;
    opts.dropNodes = {{5.0, 5.0, 12.0}, {10.0, 10.0, 35.0}, {32.0, 28.0, 80.0}};
    opts.voltageAreas = {{2.0, 2.0, 20.0, 20.0}, {10.0, 2.0, 30.0, 20.0}};  // overlapping areas in bottom row

    std::printf("== 1. All 10 MapModes + pure helpers ==\n");
    {
        int roundTripOk = 0;
        for (app::MapMode m : app::allMapModes()) {
            app::MapMode parsed = app::MapMode::Density;
            if (app::parseMapMode(app::mapModeName(m), &parsed) && parsed == m && !app::mapModeTitle(m).isEmpty()) {
                ++roundTripOk;
            }
        }
        check(app::allMapModes().size() == 10 && roundTripOk == 10, "all 10 map modes round-trip name/title cleanly");
        check(!app::parseMapMode("bogus_mode", nullptr), "unknown map mode string is rejected");

        app::MapOverlayModel model;
        for (app::MapMode m : app::allMapModes()) {
            app::MapComputeOptions mopts = opts;
            if (m == app::MapMode::Congestion) mopts.tileUm = 0.0;  // global router cells require tileUm == 0
            QString err;
            const bool ok = model.populateFromFacts(f, m, mopts, &err);
            check(ok && !model.isEmpty() && !model.unit().isEmpty(),
                  ("populateFromFacts succeeds for mode " + app::mapModeName(m).toStdString() + (ok ? "" : ": " + err.toStdString())));
        }

        // Exact math checks on channel congestion (usage path: layer L1 only)
        const flow::HeatMap chL1 = app::computeChannelCongestion(f, "L1", "", 0.0);
        // Tile (0,0): openFrac = 1.0, usage = 10, cap = 20 -> 50%
        // Tile (1,0): openFrac = 0.5 (macro M0 covers 200/400 um2), usage = 10, cap = 20 -> 100%
        check(approx(chL1.values[0], 50.0) && approx(chL1.values[1], 100.0),
              "channel congestion (usage) scales tile (1,0) by 1/(1 - macroFrac) = 2x");

        // Channel congestion (wires fallback when usage cleared)
        flow::Facts fw = f;
        fw.usage.clear();
        const flow::HeatMap chWire = app::computeChannelCongestion(fw, "L2", "", 20.0);
        // L2 wire runs from (30,5) to (30,35): 15 um in (1,0), 15 um in (1,1).
        // Tile (1,0): area 400, tracks 1/um, openFrac 0.5 -> effTracks 200 -> 100 * 15 / 200 = 7.5%
        // Tile (1,1): area 400, tracks 1/um, openFrac 1.0 -> effTracks 400 -> 100 * 15 / 400 = 3.75%
        check(approx(chWire.values[1], 7.5) && approx(chWire.values[3], 3.75),
              "channel congestion (wire fallback) computes exact 7.5% vs 3.75%");

        // Channel congestion (RUDY fallback when usage and wires cleared)
        flow::Facts fr = fw;
        fr.wires.clear();
        const flow::HeatMap chRudy = app::computeChannelCongestion(fr, "", "horizontal", 20.0);
        check(chRudy.values.size() == 4 && chRudy.values[1] >= 0.0 && chRudy.unit == "% of channel tracks used",
              "channel congestion falls back to RUDY when usage and wires are absent");

        // Channel congestion fails closed when no usage, wires, or multi-pin nets exist
        flow::Facts fEmpty = fr;
        fEmpty.nets.clear();
        bool threw = false;
        try {
            (void)app::computeChannelCongestion(fEmpty, "L1", "", 20.0);
        } catch (const std::invalid_argument&) {
            threw = true;
        }
        check(threw, "channel congestion refuses facts with no routing demand data");

        // Block pin density: macro pins (2 in tile (1,0)) + port (1 in tile (1,1))
        const flow::HeatMap bpAll = app::computeBlockPinDensity(f, 20.0, true);
        const flow::HeatMap bpNoPorts = app::computeBlockPinDensity(f, 20.0, false);
        check(approx(bpAll.values[0], 0.0) && approx(bpAll.values[1], 2.0 / 400.0) && approx(bpAll.values[3], 1.0 / 400.0),
              "block pin density counts macro pins and ports exactly");
        check(approx(bpNoPorts.values[1], 2.0 / 400.0) && approx(bpNoPorts.values[3], 0.0),
              "block pin density with includePorts=false excludes top-level ports");
        {
            QString err;
            app::MapComputeOptions bpOpts = opts;
            bpOpts.blockIncludePorts = false;
            check(model.populateFromFacts(f, app::MapMode::BlockPinDensity, bpOpts, &err) &&
                      model.objectCountAt(1, 0) == 2 && model.objectCountAt(1, 1) == 0,
                  "populateFromFacts(BlockPinDensity) honors blockIncludePorts=false in bin objects");
        }
        {
            // Wires mode honors layer filter in bin objects
            QString err;
            app::MapComputeOptions wOpts = opts;
            wOpts.layer = "L1";
            check(model.populateFromFacts(f, app::MapMode::Wires, wOpts, &err) &&
                      model.objectCountAt(0, 1) == 1 && model.objectCountAt(1, 0) == 0 && model.objectCountAt(1, 1) == 0,
                  "populateFromFacts(Wires) filters bin objects by selected layer");
        }
        {
            // RUDY fallback in channel congestion fails closed when selected layer has zero pitch
            flow::Facts fZeroPitch = fr;
            fZeroPitch.layers[0].pitch = 0.0;
            bool zeroPitchThrew = false;
            try {
                (void)app::computeChannelCongestion(fZeroPitch, "", "horizontal", 20.0);
            } catch (const std::invalid_argument&) {
                zeroPitchThrew = true;
            }
            check(zeroPitchThrew, "channel congestion (RUDY fallback) refuses selected direction with zero pitch");
        }

        // Effective site utilization (default core, excluding macros)
        const flow::HeatMap esCore = app::computeEffectiveSiteDensity(f, {}, 20.0);
        // Tile (0,0): core overlap [2,20]x[2,20] = 324 um2, no macros, U0=100 + U2=25 -> 125/324 = 38.580247%
        // Tile (1,0): core overlap [20,38]x[2,20] = 324 um2, M0 clipped [20,38]x[2,10] = 144 um2 -> usable 180 um2, no logic -> 0%
        check(approx(esCore.values[0], 100.0 * 125.0 / 324.0, 1e-4) && approx(esCore.values[1], 0.0),
              "effective site density excludes macro area and clips to core");

        // Effective site utilization with overlapping voltage areas (union must not double count)
        const flow::HeatMap esVa = app::computeEffectiveSiteDensity(f, opts.voltageAreas, 20.0);
        // Tile (0,0): both VAs cover [2,20]x[2,20] = 324 um2 (not 648!) -> still 125/324%
        check(approx(esVa.values[0], 100.0 * 125.0 / 324.0, 1e-4) && approx(esVa.values[2], 0.0),
              "effective site density unions overlapping voltage areas without double-counting");

        // Voltage drop map takes worst (max) sample per tile and refuses bad input
        const flow::HeatMap dm = app::computeVoltageDropMap(f.die, opts.dropNodes, 20.0);
        check(approx(dm.values[0], 35.0) && approx(dm.values[3], 80.0) && approx(dm.values[1], 0.0),
              "voltage drop map keeps worst drop per tile");
        bool dropThrew = false;
        try {
            (void)app::computeVoltageDropMap(f.die, {{1.0, 1.0, -5.0}}, 20.0);
        } catch (const std::invalid_argument&) {
            dropThrew = true;
        }
        check(dropThrew, "voltage drop map refuses negative drop values");

        // RUDY mode matches flow::computeRudyFromFacts directly
        app::MapComputeOptions ro;
        ro.rudyNx = 2; ro.rudyNy = 2;
        const flow::HeatMap rMap = app::computeMap(f, app::MapMode::Rudy, ro);
        flow::RudyOptions directOpts;
        directOpts.nx = 2;
        directOpts.ny = 2;
        const flow::HeatMap rDirect = flow::computeRudyFromFacts(f, directOpts).toHeatMap("total");
        check(rMap.values == rDirect.values && rMap.unit == rDirect.unit, "rudy mode matches flow::computeRudyFromFacts");

        // Standard modes match flow::heatMap directly
        const flow::HeatMap dMap = app::computeMap(f, app::MapMode::Density, opts);
        const flow::HeatMap dDirect = flow::heatMap(f, "density", "", "", 20.0);
        check(dMap.values == dDirect.values, "density mode matches flow::heatMap");
    }

    std::printf("== 2. Exact bin-to-object overlap counts ==\n");
    {
        const std::vector<double> xs = {0.0, 20.0, 40.0};
        const std::vector<double> ys = {0.0, 20.0, 40.0};
        const auto instBins = app::computeBinObjects(f, xs, ys, app::MapMode::Density);
        // (0,0): U0, U2 (U2 touches x=20 edge on left so inside (0,0) only; FILL0 excluded)
        check(instBins[0].count == 2 && hasId(&instBins[0], "U0") && hasId(&instBins[0], "U2"),
              "tile (0,0) contains U0 and U2 (FILL0 excluded)");
        // (1,0): M0 only (U2 strictly touches x=20 edge -> must NOT be counted here!)
        check(instBins[1].count == 1 && hasId(&instBins[1], "M0") && !hasId(&instBins[1], "U2"),
              "tile (1,0) excludes edge-touching U2 and contains M0");
        // (0,1) and (1,1): U1 spans x=20 -> counted in both
        check(instBins[2].count == 1 && hasId(&instBins[2], "U1") &&
                  instBins[3].count == 1 && hasId(&instBins[3], "U1"),
              "spanning instance U1 appears in both overlapped tiles (0,1) and (1,1)");

        const auto pinBins = app::computeBinObjects(f, xs, ys, app::MapMode::Pins);
        // Pin at interior corner (20,20) goes strictly to (1,1); total instance pins = 5 (U0/A, U1/Y, M0/CLK, M0/Q, U2/Z)
        const int totalPins = pinBins[0].count + pinBins[1].count + pinBins[2].count + pinBins[3].count;
        check(totalPins == 5 && hasId(&pinBins[3], "U1/Y") && !hasId(&pinBins[0], "U1/Y"),
              "interior-edge pin U1/Y is assigned to exactly one tile (no double count)");

        const auto blockPinBins = app::computeBinObjects(f, xs, ys, app::MapMode::BlockPinDensity);
        check(blockPinBins[1].count == 2 && blockPinBins[3].count == 1 && hasId(&blockPinBins[3], "OUT"),
              "block pin bins hold M0/CLK, M0/Q in (1,0) and boundary port OUT in (1,1)");

        const auto wireBins = app::computeBinObjects(f, xs, ys, app::MapMode::Wires);
        // Horizontal wire along y=20 belongs to upper row (0,1), not (0,0)
        check(wireBins[0].count == 0 && wireBins[2].count == 1 && wireBins[1].count == 1 && wireBins[3].count == 1,
              "horizontal wire on y=20 assigns to upper tile (0,1) without double-counting");

        // Power mode includes physical-only cells when power >= 0, matching flow::heatMap("power")
        flow::Facts fp = f;
        fp.instances[3].power = 1e-5;  // FILL0 has signalPins == 0
        const auto pwrBins = app::computeBinObjects(fp, xs, ys, app::MapMode::Power);
        check(hasId(&pwrBins[0], "FILL0"),
              "power bin objects include instances with known power even when signalPins == 0");

        // Custom MapObject overload
        const std::vector<app::MapObject> custom = {
            {"shape", "S1", "S1", {5.0, 5.0, 10.0, 10.0}, {}},
            {"shape", "S2", "S2", {15.0, 5.0, 25.0, 10.0}, {}},
        };
        const auto cBins = app::computeBinObjects(custom, xs, ys);
        check(cBins[0].count == 2 && cBins[1].count == 1 && cBins[2].count == 0,
              "custom MapObject overload indexes exact overlaps");
    }

    std::printf("== 3. Thresholds, discrete vs continuous bins, invalid refusal, JSON round-trip ==\n");
    {
        app::MapOverlayModel model;
        flow::HeatMap hm{"% used", {0.0, 10.0, 20.0}, {0.0, 10.0, 20.0}, {10.0, 45.0, 75.0, 95.0}};
        QString err;
        check(model.setHeatMap(app::MapMode::Congestion, hm, {}, &err), "setHeatMap loads valid 2x2 map");

        // Continuous ramp checks
        app::MapOverlayConfig cCfg;
        cCfg.mode = app::MapMode::Congestion;
        cCfg.autoMin = false; cCfg.minValue = 0.0;
        cCfg.autoMax = false; cCfg.maxValue = 100.0;
        cCfg.discrete = false;
        cCfg.binCount = 5;
        cCfg.hasWarningThreshold = true; cCfg.warningThreshold = 60.0;
        cCfg.hasAlertThreshold = true; cCfg.alertThreshold = 90.0;
        cCfg.dimOpacity = 0.4;
        check(model.setConfig(cCfg, &err), "valid continuous config accepted");
        check(model.binEdges().size() == 2 && approx(model.binEdges()[0], 0.0) && approx(model.binEdges()[1], 100.0),
              "continuous binEdges returns {effectiveMin, effectiveMax}");
        check(model.colorForValue(10.0) != model.colorForValue(15.0),
              "continuous ramp interpolates distinct colors within same interval");
        check(model.thresholdLevelAt(0, 0) == app::ThresholdLevel::None &&
                  model.thresholdLevelAt(1, 0) == app::ThresholdLevel::None &&
                  model.thresholdLevelAt(0, 1) == app::ThresholdLevel::Warning &&
                  model.thresholdLevelAt(1, 1) == app::ThresholdLevel::Alert,
              "threshold levels classify below/warning/alert tiles accurately");
        check(model.countOverWarning() == 2 && model.countOverAlert() == 1,
              "countOverWarning and countOverAlert report exact tile counts");

        // Discrete bins checks
        app::MapOverlayConfig dCfg = cCfg;
        dCfg.discrete = true;
        dCfg.binCount = 5;
        check(model.setConfig(dCfg, &err), "valid discrete 5-bin config accepted");
        const auto edges = model.binEdges();
        check(edges.size() == 6 && approx(edges[0], 0.0) && approx(edges[1], 20.0) && approx(edges[5], 100.0),
              "discrete 5-bin config exposes 6 exact bin edges");
        check(model.binIndexOf(1.0) == 0 && model.binIndexOf(19.0) == 0 && model.binIndexOf(100.0) == 4 &&
                  model.colorForValue(1.0) == model.colorForValue(19.0) &&
                  model.colorForValue(19.0) != model.colorForValue(21.0),
              "discrete bins quantize colors per bin and jump at bin edges");
        check(model.colorForValue(-50.0) == model.colorForValue(0.0) &&
                  model.colorForValue(250.0) == model.colorForValue(100.0),
              "min/max clamp pins out-of-range values to end colors");

        // Boundary binCounts (2 and 12 accepted)
        dCfg.binCount = 2;
        check(dCfg.validate(&err), "binCount=2 is accepted");
        dCfg.binCount = 12;
        check(dCfg.validate(&err), "binCount=12 is accepted");

        // JSON round-trip
        const QJsonObject j = dCfg.toJson();
        app::MapOverlayConfig rt;
        check(app::MapOverlayConfig::fromJson(j, &rt, &err) && rt.toJson() == j,
              "MapOverlayConfig JSON round-trips exactly");

        // Fail-closed refusals
        const double qnan = std::numeric_limits<double>::quiet_NaN();
        const double inf = std::numeric_limits<double>::infinity();
        auto badBin1 = dCfg; badBin1.binCount = 1;
        auto badBin0 = dCfg; badBin0.binCount = 0;
        auto badBin13 = dCfg; badBin13.binCount = 13;
        auto badOpNeg = dCfg; badOpNeg.dimOpacity = -0.01;
        auto badOpHigh = dCfg; badOpHigh.dimOpacity = 0.86;
        auto badClamp = dCfg; badClamp.minValue = 80.0; badClamp.maxValue = 80.0;
        auto badMinNeg = dCfg; badMinNeg.minValue = -1.0;
        auto badMaxNeg = dCfg; badMaxNeg.maxValue = -1.0; badMaxNeg.autoMin = true;
        auto badWarnNeg = dCfg; badWarnNeg.warningThreshold = -1.0;
        auto badWarnNan = dCfg; badWarnNan.warningThreshold = qnan;
        auto badAlertOrder = dCfg; badAlertOrder.warningThreshold = 80.0; badAlertOrder.alertThreshold = 70.0;
        auto badAlertInf = dCfg; badAlertInf.alertThreshold = inf;

        check(!badBin0.validate(&err) && !badBin1.validate(&err) && !badBin13.validate(&err),
              "invalid binCount (0, 1, 13) is refused");
        check(!badOpNeg.validate(&err) && !badOpHigh.validate(&err),
              "invalid dimOpacity (-0.01, 0.86) is refused");
        check(!badClamp.validate(&err) && !badMinNeg.validate(&err) && !badMaxNeg.validate(&err),
              "negative, equal, and reversed min/max clamps are refused");
        check(!badWarnNeg.validate(&err) && !badWarnNan.validate(&err) && !badAlertOrder.validate(&err) && !badAlertInf.validate(&err),
              "negative, NaN, Inf, and reversed warning/alert thresholds are refused");

        // Refused JSON does not mutate model
        const QJsonObject before = model.configJson();
        QJsonObject badJson = j;
        badJson.insert("extraKey", 123);
        check(!model.setConfigJson(badJson, &err) && model.configJson() == before,
              "unknown JSON field is refused without mutating model");
        QJsonObject badModeJson = j;
        badModeJson.insert("mode", "not_a_mode");
        check(!app::MapOverlayConfig::fromJson(badModeJson, &rt, &err), "unknown JSON mode is refused");
        QJsonObject badVerJson = j;
        badVerJson.insert("version", 99);
        check(!app::MapOverlayConfig::fromJson(badVerJson, &rt, &err), "unsupported JSON version is refused");
        QJsonObject missingWarn = {{"version", 1}, {"hasWarningThreshold", true}};
        check(!app::MapOverlayConfig::fromJson(missingWarn, &rt, &err), "missing warningThreshold when enabled is refused");
        QJsonObject missingMin = {{"version", 1}, {"autoMin", false}};
        check(!app::MapOverlayConfig::fromJson(missingMin, &rt, &err), "missing minValue when autoMin=false is refused");
        QJsonObject badBinType = j;
        badBinType.insert("binCount", "6");
        check(!app::MapOverlayConfig::fromJson(badBinType, &rt, &err), "wrong type for binCount is refused");

        // Refused HeatMap does not mutate model
        const int prevNx = model.nx();
        check(!model.setHeatMap(app::MapMode::Density, {"u", {0, 1}, {0, 1}, {1, 2}}, {}, &err) && model.nx() == prevNx,
              "HeatMap with mismatched value count is refused");
        check(!model.setHeatMap(app::MapMode::Density, {"u", {0, 10, 5}, {0, 10}, {1, 2}}, {}, &err),
              "HeatMap with non-increasing edges is refused");
        check(!model.setHeatMap(app::MapMode::Density, {"u", {0, 10}, {0, 10}, {qnan}}, {}, &err),
              "HeatMap with NaN value is refused");
    }

    std::printf("== 4. SelectionBus click wiring + tooltip ==\n");
    {
        app::SelectionBus bus;
        QString err;
        // Seed an unrelated item from another view (must survive map clicks)
        check(bus.add({"lib/top/schematic", "instance", "M_SCH", "M_SCH", {}}, &err), "seed schematic item in SelectionBus");

        app::MapOverlayModel model;
        model.setViewKey("run1/place");
        model.setSelectionBus(&bus);
        check(model.populateFromFacts(f, app::MapMode::Density, opts, &err), "populate density model for click test");

        app::MapOverlayConfig cfg = model.config();
        cfg.discrete = true; cfg.binCount = 4;
        cfg.hasWarningThreshold = true; cfg.warningThreshold = 20.0;
        cfg.hasAlertThreshold = true; cfg.alertThreshold = 40.0;
        check(model.setConfig(cfg, &err), "configure discrete thresholds for tooltip");

        struct ClickedEvent {
            int i = -1;
            int j = -1;
            QList<app::WorkItem> items;
        };
        std::vector<ClickedEvent> clickedEvents;
        QObject::connect(&model, &app::MapOverlayModel::binClicked, &model,
                         [&](int i, int j, const QList<app::WorkItem>& items) {
                             clickedEvents.push_back({i, j, items});
                         });
        int reselectCount = 0;
        QString lastReselectView;
        QList<app::WorkItem> lastReselectItems;
        QObject::connect(&bus, &app::SelectionBus::reselectRequested, &bus,
                         [&](const QString& vk, const QList<app::WorkItem>& items) {
                             ++reselectCount;
                             lastReselectView = vk;
                             lastReselectItems = items;
                         });

        // Click tile (0,0) via world point (5, 5) -> selects U0, U2 while preserving M_SCH
        check(model.clickAt(5.0, 5.0, false), "clickAt(5, 5) selects tile (0,0)");
        check(clickedEvents.size() == 1 && clickedEvents[0].i == 0 && clickedEvents[0].j == 0,
              "binClicked emits (0, 0)");
        check(clickedEvents[0].items.size() == 2,
              "binClicked payload carries U0 and U2");
        check(bus.find("lib/top/schematic", "instance", "M_SCH") != nullptr &&
                  bus.find("run1/place", "instance", "U0") != nullptr &&
                  bus.find("run1/place", "instance", "U2") != nullptr &&
                  bus.count() == 3,
              "replace-click selects bin objects and preserves unrelated view items");
        check(reselectCount == 1 && lastReselectView == "run1/place" && lastReselectItems.size() == 2,
              "click triggers SelectionBus::reselectRequested");

        // Extend-click tile (0,1) -> appends U1 without removing U0, U2, M_SCH
        check(model.clickBin(0, 1, true), "extend clickBin(0, 1) succeeds");
        check(bus.count() == 4 && bus.find("run1/place", "instance", "U1") != nullptr,
              "extend-click adds U1 to SelectionBus");

        // Extend-click tile (1,1) -> also contains U1, must deduplicate cleanly
        check(model.clickBin(1, 1, true) && bus.count() == 4,
              "extend-click on overlapping bin deduplicates U1");

        // Replace-click tile (1,0) -> replaces map items with macro M0 while preserving M_SCH
        check(model.clickBin(1, 0, false) && bus.count() == 2 &&
                  bus.find("lib/top/schematic", "instance", "M_SCH") != nullptr &&
                  bus.find("run1/place", "macro", "M0") != nullptr,
              "replace-click swaps map view selection to M0");

        // Out-of-bounds click returns false without emitting
        const size_t beforeClicks = clickedEvents.size();
        check(!model.clickAt(-1.0, 5.0) && !model.clickBin(9, 0) && clickedEvents.size() == beforeClicks,
              "out-of-bounds clicks fail closed without emitting");

        const QString tip = model.tileTooltip(1, 0);
        check(tip.contains("tile (1, 0)") && tip.contains("Bin ") && tip.contains("Alert:") &&
                  tip.contains("Objects: 1") && tip.contains("M0"),
              "tooltip reports coordinates, bin range, alert status, object count, and object label");
    }

    std::printf("== 5. Offscreen QImage paint verification ==\n");
    {
        app::MapOverlayModel model;
        flow::HeatMap hm{"% tracks", {0.0, 100.0, 200.0}, {0.0, 100.0}, {15.0, 85.0}};
        std::vector<app::MapObject> objs = {
            {"instance", "A", "A", {10, 10, 20, 20}, {}},
            {"instance", "B", "B", {110, 10, 120, 20}, {}},
            {"instance", "C", "C", {130, 10, 140, 20}, {}},
            {"instance", "D", "D", {150, 10, 160, 20}, {}},
        };
        QString err;
        check(model.setHeatMap(app::MapMode::Congestion, hm, app::computeBinObjects(objs, hm.xs, hm.ys), &err),
              "load 2x1 map for offscreen paint test");

        app::MapOverlayConfig cfg;
        cfg.mode = app::MapMode::Congestion;
        cfg.autoMin = false; cfg.minValue = 0.0;
        cfg.autoMax = false; cfg.maxValue = 100.0;
        cfg.discrete = true; cfg.binCount = 5;
        cfg.hasWarningThreshold = true; cfg.warningThreshold = 50.0;
        cfg.hasAlertThreshold = true; cfg.alertThreshold = 80.0;
        cfg.dimOpacity = 0.35;
        cfg.showCounts = true;
        check(model.setConfig(cfg, &err), "apply threshold + discrete config for paint test");

        const auto mapPt = [](QPointF um) { return QPointF(um.x() * 1.2, 120.0 - um.y() * 1.2); };
        const auto renderTiles = [&](const app::MapOverlayConfig& c) {
            app::MapOverlayModel m;
            m.setHeatMap(app::MapMode::Congestion, hm, app::computeBinObjects(objs, hm.xs, hm.ys));
            m.setConfig(c);
            QImage img(240, 120, QImage::Format_ARGB32_Premultiplied);
            img.fill(QColor(250, 250, 250));
            QPainter p(&img);
            app::MapOverlayPainter::paintTiles(p, m, QRectF(0, 0, 240, 120), mapPt, true);
            p.end();
            return img;
        };

        const QImage imgWithCounts = renderTiles(cfg);
        auto cfgNoCounts = cfg; cfgNoCounts.showCounts = false;
        const QImage imgNoCounts = renderTiles(cfgNoCounts);
        auto cfgNoDim = cfg; cfgNoDim.dimOpacity = 0.0;
        const QImage imgNoDim = renderTiles(cfgNoDim);

        // Distinct center colors: left tile (below threshold, bin 0) vs right tile (alert, bin 4)
        const QColor leftPx = imgNoCounts.pixelColor(60, 60);
        const QColor rightPx = imgNoCounts.pixelColor(180, 60);
        check(leftPx != rightPx, "offscreen painted tiles have distinct colors for below vs above threshold");
        check(hasColorNear(imgNoCounts, app::Theme::current().fail, 45),
              "alert-threshold border/hatch paints fail accent color");
        check(diffPixels(imgWithCounts, imgNoCounts) > 10,
              "showCounts draws numeric per-bin counts inside sufficiently large tiles");
        check(diffPixels(imgWithCounts, imgNoDim) > 1000,
              "dimOpacity measurably dims the underlying viewport");

        // Legend widget rendering: discrete + thresholds vs continuous
        app::MapLegendWidget legend(&model);
        legend.resize(360, 96);
        QImage legDisc(legend.size(), QImage::Format_ARGB32_Premultiplied);
        legDisc.fill(Qt::transparent);
        legend.render(&legDisc);

        auto contCfg = cfg; contCfg.discrete = false;
        model.setConfig(contCfg);
        QImage legCont(legend.size(), QImage::Format_ARGB32_Premultiplied);
        legCont.fill(Qt::transparent);
        legend.render(&legCont);

        check(hasColorNear(legDisc, app::Theme::current().warn, 45) &&
                  hasColorNear(legDisc, app::Theme::current().fail, 45),
              "rendered legend includes warning and alert threshold markers");
        check(diffPixels(legDisc, legCont) > 100,
              "discrete and continuous legends render measurably different bars");

        // Guard: tiny legend rect does not crash
        QImage tiny(32, 24, QImage::Format_ARGB32_Premultiplied);
        tiny.fill(Qt::black);
        QPainter tp(&tiny);
        app::MapOverlayPainter::paintLegend(tp, model, QRectF(0, 0, 32, 24));
        tp.end();
        check(true, "paintLegend handles undersized rect safely");
    }

    std::printf("== Result: %d failure(s) ==\n", g_fail);
    return g_fail == 0 ? 0 : 1;
}
