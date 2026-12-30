#include "flow/sta_pba.h"

#include <cmath>
#include <cstdio>

static int gFails = 0;
static void check(bool ok, const char* msg) {
    std::printf("  [%s] %s\n", ok ? "PASS" : "FAIL", msg);
    if (!ok) ++gFails;
}

int main() {
    // 1. NLDM 2D bilinear interpolation exact midpoint check
    flow::TimingLut2D lut{{0.05, 0.25}, {0.01, 0.09}, {{0.10, 0.30}, {0.20, 0.60}}};
    const double mid = lut.eval(0.15, 0.05);
    check(std::abs(mid - 0.30) < 1e-12, "2D NLDM bilinear midpoint == 0.30 ns");

    // 2. CCS effective-capacitance resistive shielding check
    double ratio = 0.0;
    const double cEff = flow::computeEffectiveCapPf({0.01, 500.0, 0.10}, 0.04, &ratio);
    std::printf("  [info] pi-load Ctot=0.110 pF -> Ceff=%.5f pF (ratio=%.3f)\n", cEff, ratio);
    check(cEff > 0.01 && cEff < 0.11 && ratio < 0.9, "CCS Ceff exhibits resistive shielding");

    // 3. GBA vs PBA slack recovery + SI crosstalk delta-delay
    flow::CellTimingModel inv;
    inv.name = "INV";
    inv.delay = {{0.05, 0.40}, {0.01, 0.20}, {{0.05, 0.15}, {0.18, 0.45}}};
    inv.slew  = {{0.05, 0.40}, {0.01, 0.20}, {{0.04, 0.12}, {0.14, 0.40}}};
    std::map<std::string, flow::CellTimingModel> lib{{"INV", inv}};

    // Fast path: n0 -> n1 -> n2 (late arrival via n1 due to wire delay, but fast slew!)
    // Slow-slew early path: n0 -> n1 (heavy load gives huge slew merged at n1 in GBA!)
    std::vector<flow::StaArc> arcs = {
        {"a_fast", "INV", "n0", "n1", "net_fast", {0.01, 50.0, 0.01}, 0.20, 0.0},
        {"a_slow", "INV", "n0", "n1", "net_slow", {0.05, 50.0, 0.15}, 0.00, 0.0},
        {"a_tail", "INV", "n1", "n2", "net_tail", {0.01, 50.0, 0.01}, 0.00, 0.0},
        {"a_agg",  "INV", "n0", "m1", "net_agg",  {0.01, 10.0, 0.01}, 0.00, 0.0},
    };
    std::vector<flow::CouplingEdge> couplings = {
        {"net_tail", "net_agg", 0.08, 1.0},
    };
    // First confirm non-overlapping aggressor adds zero SI penalty
    flow::StaConfig cfg;
    cfg.requiredTimeNs = 1.0;
    cfg.inputSlewNs = 0.05;
    cfg.enableCeff = true;
    cfg.enableSi = false;
    const auto noSi = flow::runStaPbaSi(lib, arcs, couplings, "n0", "n2", cfg);

    cfg.enableSi = true;
    const auto noOverlap = flow::runStaPbaSi(lib, arcs, couplings, "n0", "n2", cfg);
    check(std::abs(noOverlap.siPenaltyNs) < 1e-12, "Non-overlapping aggressor adds 0 SI delta-delay");

    // Shift aggressor switching window to overlap net_tail (0.25..0.34 ns)
    arcs[3].wireDelayNs = 0.25;
    const auto withSi = flow::runStaPbaSi(lib, arcs, couplings, "n0", "n2", cfg);
    std::printf("  [info] noSI: GBA_arr=%.4f PBA_arr=%.4f (recovery=%.4f ns)\n",
                noSi.gbaArrivalNs, noSi.pbaArrivalNs, noSi.pbaSlackNs - noSi.gbaSlackNs);
    std::printf("  [info] withSI: GBA_arr=%.4f PBA_arr=%.4f siPenalty=%.4f ns iters=%d\n",
                withSi.gbaArrivalNs, withSi.pbaArrivalNs, withSi.siPenaltyNs, withSi.siIterations);
    check(noSi.pbaSlackNs > noSi.gbaSlackNs, "PBA recovers slack over pessimistic GBA slew merging");
    check(withSi.siPenaltyNs > 0.0 && withSi.gbaArrivalNs > noSi.gbaArrivalNs, "SI coupling adds positive delta-delay");
    check(!flow::formatPathCompareCsv(withSi).empty(), "path_compare CSV export populated");

    if (gFails == 0) std::puts("PASS: test_sta_pba");
    return gFails ? 1 : 0;
}
