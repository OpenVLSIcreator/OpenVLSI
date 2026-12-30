#include "layout/autoroute_xl.h"
#include "layout/gds.h"
#include "layout/pcell_ext.h"
#include "layout/rule_compiler.h"

#include <cstdio>
#include <filesystem>
#include <unistd.h>

namespace fs = std::filesystem;

static int gFails = 0;
static void check(bool ok, const char* msg) {
    std::printf("  [%s] %s\n", ok ? "PASS" : "FAIL", msg);
    if (!ok) ++gFails;
}

int main() {
    // 1. Planar spiral inductor PCell + Wheeler inductance sanity check
    layout::SpiralInductorSpec sp;
    sp.turns = 4;
    sp.innerRadiusDbu = 25000;
    sp.traceWidthDbu = 3000;
    sp.traceSpaceDbu = 2000;
    const auto ind = layout::spiralInductorCell(sp);
    std::printf("  [info] Spiral inductor: shapes=%zu outer=%.1f um L=%.3f nH\n",
                ind.layout.shapes.size(), ind.outerWidthUm, ind.estInductanceNh);
    check(ind.layout.shapes.size() >= 18 && ind.estInductanceNh > 0.5 && ind.estInductanceNh < 20.0,
          "Spiral inductor generates geometry with realistic nH inductance");

    // 2. Interdigitated MOM fringe cap PCell
    layout::MomCapSpec mc;
    mc.fingers = 10;
    mc.fingerLenDbu = 15000;
    const auto cap = layout::momFringeCapCell(mc);
    std::printf("  [info] MOM fringe cap: shapes=%zu C=%.2f fF\n", cap.layout.shapes.size(), cap.estCapFf);
    check(cap.layout.shapes.size() == 12 && cap.estCapFf > 1.0, "MOM cap generates interdigitated fingers & realistic fF");

    // 3. Dogbone narrow-finger MOSFET PCell + real KLayout DRC verification via Step 4 rule compiler!
    layout::DogboneMosSpec dm;
    const auto mos = layout::dogboneMosCell(dm);
    check(mos.terminals.count("S") && mos.terminals.count("D") && mos.terminals.count("G"),
          "Dogbone MOSFET emits S/D/G terminals for sub-contact narrow channel");

    const auto deck = layout::compileRuleDeck(R"(
LAYER ACT 1/0
LAYER POLY 2/0
LAYER CNT 3/0
LAYER M1 4/0
RULE M1_MIN_W {
  @ M1 width
  WIDTH M1 < 0.20;
}
RULE CNT_ENC_M1 {
  @ M1 encloses CNT
  ENCLOSURE CNT M1 < 0.05;
}
RULE CNT_ENC_ACT {
  @ ACT encloses CNT
  ENCLOSURE CNT ACT < 0.05;
}
)");
    const fs::path dir = fs::temp_directory_path() / ("ov_lxl_" + std::to_string(::getpid()));
    fs::create_directories(dir);
    layout::GdsLibrary lib;
    lib.name = "pcells";
    layout::GdsCell cell;
    cell.name = "DOGBONE_MOS";
    cell.shapes = mos.shapes;
    lib.cells.push_back(cell);
    const fs::path gds = dir / "dogbone.gds";
    layout::writeGds(gds.string(), lib);
    const auto drc = layout::runCompiledRuleDeck(deck, gds.string(), (dir / "drc").string());
    if (!drc.executed && drc.error.find("not found") != std::string::npos) {
        std::puts("  [SKIP] klayout not installed; skipping dogbone live DRC check");
    } else {
        std::printf("  [info] dogbone DRC executed=%d violations=%d err=%s\n",
                    drc.executed ? 1 : 0, drc.violationCount, drc.error.c_str());
        for (const auto& [k, v] : drc.byRule) std::printf("    %s: %d\n", k.c_str(), v);
        check(drc.executed && drc.violationCount == 0, "Dogbone MOSFET passes KLayout compiled DRC with 0 violations");
    }

    // 4. Multi-layer PathFinder rip-up-and-reroute crossing bus (4 nets)
    layout::XlRouterConfig cfg;
    cfg.width = 16;
    cfg.height = 16;
    cfg.layers = 2;
    const auto routed = layout::autorouteXl(cfg, {
        {"n0", {1, 4, 0}, {14, 10, 0}, 200, 1},
        {"n1", {1, 10, 0}, {14, 4, 0}, 200, 1},
        {"n2", {5, 1, 1}, {10, 14, 1}, 200, 2},
        {"n3", {10, 1, 1}, {5, 14, 1}, 200, 2},
    });
    std::printf("  [info] autorouteXl: allRouted=%d iters=%d overlaps=%d\n",
                routed.allRouted ? 1 : 0, routed.ripupIterations, routed.remainingOverlaps);
    check(routed.allRouted && routed.remainingOverlaps == 0, "Multi-layer rip-up router routes 4 crossing nets conflict-free");

    // 5. Differential pair matched routing
    const auto dp = layout::routeDiffPairXl(cfg, "clk_diff", {1, 6, 0}, {14, 6, 0}, 2);
    std::printf("  [info] diffPair: ok=%d lenP=%d lenN=%d skew=%d\n",
                dp.ok ? 1 : 0, dp.pos.lengthGrid, dp.neg.lengthGrid, dp.lengthSkewGrid);
    check(dp.ok && dp.lengthSkewGrid == 0, "Differential pair routed with 0 grid skew");

    std::error_code ec;
    fs::remove_all(dir, ec);
    if (gFails == 0) std::puts("PASS: test_layout_xl");
    return gFails ? 1 : 0;
}
