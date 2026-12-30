#include "app/rtl_debug_cockpit.h"

#include <QApplication>
#include <QTemporaryFile>
#include <cstdio>

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    int fails = 0;
    auto check = [&](bool ok, const char* msg) {
        if (!ok) { std::fprintf(stderr, "FAIL: %s\n", msg); ++fails; }
    };
    app::RtlDebugCockpitWidget w;
    w.setHierarchy({"top", "top/u_cpu"});
    w.setSource("module top(); endmodule");
    w.addMessage("Compiled clean");
    w.setSchemaMode("Browser");
    check(w.schemaMode() == "Browser" && w.stateJson().value("instances").toInt() == 2, "cockpit state valid");
    QTemporaryFile vf("rtl_XXXXXX.v");
    if (vf.open()) {
        vf.write("module top(input logic a, output logic y); assign y = ~a; endmodule\n");
        vf.flush();
        check(w.loadVerilogFile(vf.fileName()) && w.stateJson().value("instances").toInt() == 1 &&
                  w.stateJson().value("messages").toInt() >= 1,
              "loadVerilogFile parses hierarchy and runs live lint");
    } else {
        check(false, "failed to create temp Verilog");
    }
    if (fails == 0) std::puts("PASS: test_rtl_debug_cockpit");
    return fails ? 1 : 0;
}
