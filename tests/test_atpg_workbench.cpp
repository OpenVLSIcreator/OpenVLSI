#include "app/atpg_workbench.h"

#include <QApplication>
#include <QStandardPaths>
#include <QTemporaryFile>
#include <cmath>
#include <cstdio>

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    int fails = 0;
    auto check = [&](bool ok, const char* msg) {
        if (!ok) { std::fprintf(stderr, "FAIL: %s\n", msg); ++fails; }
    };
    app::AtpgWorkbenchWidget w;
    w.setFaults({{"u1/A", "sa0", true}, {"u1/Y", "sa1", true}, {"u2/B", "sa0", true}, {"u3/Z", "sa1", false}});
    check(std::abs(w.faultCoveragePct() - 75.0) < 1e-6, "fault coverage 75%");
    if (!QStandardPaths::findExecutable("iverilog").isEmpty() && !QStandardPaths::findExecutable("vvp").isEmpty()) {
        QTemporaryFile dut("dut_XXXXXX.v"), tb("tb_XXXXXX.v");
        if (dut.open() && tb.open()) {
            dut.write("module inv(input a, output y); assign y = ~a; endmodule\n"); dut.flush();
            tb.write("module tb; reg a; wire y; inv u(.a(a), .y(y)); "
                     "initial begin a=0; #1; if (y !== 1'b1) $fatal(1, \"f0\"); "
                     "a=1; #1; if (y !== 1'b0) $fatal(1, \"f1\"); $finish; end endmodule\n");
            tb.flush();
            check(w.extractFaultsFromVerilog(dut.fileName()), "extracted faults from Verilog");
            check(w.runFaultSim(dut.fileName(), tb.fileName(), "tb.u", 8) && w.faultCoveragePct() == 100.0,
                  "iverilog/vvp stuck-at fault sim achieves 100% on tested inverter");
        } else {
            check(false, "failed to create temp ATPG files");
        }
    }
    if (fails == 0) std::puts("PASS: test_atpg_workbench");
    return fails ? 1 : 0;
}
