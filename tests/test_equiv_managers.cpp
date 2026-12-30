#include "app/equiv_managers.h"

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
    app::EquivGateManagerWidget w;
    w.setPairs({
        {"g_u1", "r_u1", {"a", "b"}, {"a", "b"}, true},
        {"g_u2", "r_u2", {"a", "c"}, {"a", "d"}, false},
    });
    check(w.nonEquivalentCount() == 1, "counts 1 non-equivalent pair");
    if (!QStandardPaths::findExecutable("yosys").isEmpty()) {
        QTemporaryFile g("eg_XXXXXX.v"), r("er_XXXXXX.v");
        if (g.open() && r.open()) {
            g.write("module top(input a, input b, output y); assign y = a & b; endmodule\n"); g.flush();
            r.write("module top(input a, input b, output y); assign y = ~(~a | ~b); endmodule\n"); r.flush();
            check(w.compareVerilogFiles(g.fileName(), r.fileName(), "top") && w.nonEquivalentCount() == 0,
                  "compareVerilogFiles extracts fanin and proves equivalence via Yosys");
        } else check(false, "cannot create temp equiv Verilog");
    }
    if (fails == 0) std::puts("PASS: test_equiv_managers");
    return fails ? 1 : 0;
}
