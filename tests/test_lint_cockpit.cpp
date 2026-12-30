#include "app/lint_cockpit.h"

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
    app::LintCockpitWidget w;
    w.setRules({{"CDC", "CDC-01", "Unsynchronized crossing", "error", "", true}, {"Style", "STY-04", "Unused wire", "warning", "", true}});
    check(w.enabledCount() == 2, "2 enabled initially");
    check(w.setRuleEnabled("STY-04", false) && w.enabledCount() == 1, "toggle disables rule");
    check(!w.setRuleEnabled("MISSING", true), "unknown rule fails closed");
    if (!QStandardPaths::findExecutable("verilator").isEmpty()) {
        QTemporaryFile vf("lint_XXXXXX.v");
        if (vf.open()) {
            vf.write("module m(input wire a, input wire unused_sig, output wire y); assign y = a; endmodule\n");
            vf.flush();
            check(w.runVerilatorLint(vf.fileName()) && w.stateJson().value("totalRules").toInt() >= 1,
                  "live verilator lint reports structured rule entries");
        } else {
            check(false, "failed to create temp lint file");
        }
    }
    if (fails == 0) std::puts("PASS: test_lint_cockpit");
    return fails ? 1 : 0;
}
