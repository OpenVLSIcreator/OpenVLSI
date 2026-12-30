#include "app/timing_budget.h"

#include <QApplication>
#include <QTemporaryFile>
#include <cstdio>

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    int fails = 0;
    auto check = [&](bool ok, const char* msg) {
        if (!ok) { std::fprintf(stderr, "FAIL: %s\n", msg); ++fails; }
    };
    app::TimingBudgetWidget w;
    w.setBudgets({{"cpu", 2.0, 1.8, "etm"}, {"dma", 1.5, 1.7, "ilm"}});
    check(w.overBudgetCount() == 1, "flags dma over budget");
    QTemporaryFile rpt("sta_XXXXXX.rpt");
    if (rpt.open()) {
        rpt.write("Endpoint: u_cpu/d_reg (rising edge)\n  0.25 slack (MET)\n"
                  "Endpoint: u_dma/q_reg (rising edge)\n -0.15 slack (VIOLATED)\n");
        rpt.flush();
        check(w.loadOpenRoadTimingLog(rpt.fileName(), 1.0) && w.overBudgetCount() == 1,
              "loads OpenSTA/OpenROAD slack report and flags violated endpoint");
    } else check(false, "cannot create temp STA report");
    check(!w.loadOpenRoadTimingLog("/nonexistent/sta.rpt"), "missing STA report fails closed");
    if (fails == 0) std::puts("PASS: test_timing_budget");
    return fails ? 1 : 0;
}
