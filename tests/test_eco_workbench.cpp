#include "app/eco_workbench.h"

#include <QApplication>
#include <QStandardPaths>
#include <QTemporaryFile>
#include <cstdio>

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    int fails = 0;
    auto check = [&](bool ok, const char* msg) {
        if (!ok) { std::fprintf(stderr, "FAIL: %s\n", msg); ++fails; }
    };
    app::EcoWorkbenchWidget w;
    w.compare({"u1", "u2"}, {"u1", "u3"});
    check(w.nonEquivalentCount() == 2, "detects 1 removed and 1 added");
    w.compare({"u1", "u2"}, {"u1", "u2"});
    check(w.nonEquivalentCount() == 0, "identical lists yield 0 deltas");
    if (!QStandardPaths::findExecutable("yosys").isEmpty()) {
        QTemporaryFile g("gold_XXXXXX.v"), eq("eq_XXXXXX.v"), neq("neq_XXXXXX.v");
        if (g.open() && eq.open() && neq.open()) {
            g.write("module top(input a, input b, output y); assign y = a & b; endmodule\n"); g.flush();
            eq.write("module top(input a, input b, output y); assign y = ~(~a | ~b); endmodule\n"); eq.flush();
            neq.write("module top(input a, input b, output y); assign y = a | b; endmodule\n"); neq.flush();
            check(w.runYosysEquiv(g.fileName(), eq.fileName(), "top"), "Yosys proves De Morgan equivalent");
            check(!w.runYosysEquiv(g.fileName(), neq.fileName(), "top"), "Yosys flags AND vs OR non-equivalent");
        } else {
            check(false, "failed to create temp Verilog files");
        }
    }
    if (fails == 0) std::puts("PASS: test_eco_workbench");
    return fails ? 1 : 0;
}
