#include "app/power_integrity_panel.h"

#include <QApplication>
#include <QTemporaryFile>
#include <cstdio>

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    int fails = 0;
    auto check = [&](bool ok, const char* msg) {
        if (!ok) { std::fprintf(stderr, "FAIL: %s\n", msg); ++fails; }
    };
    app::PowerIntegrityPanel p;
    p.setRails({{"VDD", 20.0, 50.0, 0.8, 1.0, 2.0}, {"VDD_IO", 65.0, 50.0, 1.2, 1.0, 8.0}});
    check(p.failingRailCount() == 1, "flags VDD_IO IR/EM violation");
    QTemporaryFile csv("XXXXXX.csv");
    if (csv.open()) {
        csv.write("rail,ir_mv,max_ir_mv,current_ma,em_limit_ma,dt_c\n"
                  "VDD,12.5,50.0,0.4,1.0,1.2\n"
                  "VDD_MEM,70.0,50.0,1.5,1.0,9.0\n");
        csv.flush();
        check(p.loadIrReport(csv.fileName()) && p.failingRailCount() == 1, "loads CSV IR/EM report");
    } else {
        check(false, "failed to create temp CSV");
    }
    check(!p.loadIrReport("/nonexistent/ir.csv"), "missing IR report fails closed");
    if (fails == 0) std::puts("PASS: test_power_integrity_panel");
    return fails ? 1 : 0;
}
