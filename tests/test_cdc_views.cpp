#include "app/cdc_views.h"

#include <QApplication>
#include <cstdio>

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    int fails = 0;
    auto check = [&](bool ok, const char* msg) {
        if (!ok) { std::fprintf(stderr, "FAIL: %s\n", msg); ++fails; }
    };

    app::ClockCrossingViewsWidget w;
    w.setData(
        {{"clk_a", "clk_a_port", 1, 128, 2.0}, {"clk_b", "clk_b_port", 2, 64, 5.0}},
        {{"clk_a", "clk_b", 4, "unsync"}, {"clk_b", "clk_a", 2, "cdc_sync"}});
    check(w.totalFlops() == 192, "totalFlops sums across domains");
    check(w.unsyncedCrossings() == 1, "unsyncedCrossings counts unsync rows");
    check(w.stateJson().value("crossingCount").toInt() == 2, "stateJson reports crossingCount");
    const int nFind = w.loadAndCheckCrossings({
        {"c1", "clk_a", "clk_b", "sig_bad", "cdc", 0, false, false, false, false},
        {"c2", "clk_a", "clk_b", "sig_ok", "cdc", 2, false, false, false, false},
    }, 2);
    check(nFind == 1 && w.unsyncedCrossings() == 1, "flow::checkCrossings flags unsynced CDC");

    if (fails == 0) std::puts("PASS: test_cdc_views");
    return fails ? 1 : 0;
}
