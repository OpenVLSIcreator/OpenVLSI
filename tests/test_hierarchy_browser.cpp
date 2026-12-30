#include "app/hierarchy_browser.h"

#include <QApplication>
#include <QFile>
#include <QTemporaryDir>
#include <cstdio>

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    int fails = 0;
    auto check = [&](bool ok, const char* msg) {
        if (!ok) { std::fprintf(stderr, "FAIL: %s\n", msg); ++fails; }
    };

    app::HierarchyBrowserWidget w;
    w.setData({{"top/alu", "alu", 120}, {"top/fpu", "fpu", 240}}, {{"clk", "north", "Metal3", 0}});
    check(w.visibleNodeCount() == 2, "shows 2 nodes");
    w.setNameFilter("alu");
    check(w.visibleNodeCount() == 1, "name filter keeps top/alu");
    check(w.stateJson().value("pinConstraints").toInt() == 1, "reports 1 pin constraint");

    QTemporaryDir dir;
    const QString vp = dir.filePath("design.v");
    const QString cp = dir.filePath("pins.csv");
    {
        QFile f(vp);
        check(f.open(QIODevice::WriteOnly | QIODevice::Text), "create temp Verilog");
        f.write("module top(input wire clk, output wire q);\n  leaf u0(.a(clk), .y(q));\nendmodule\n");
    }
    app::HierarchyBrowserWidget w2;
    check(w2.loadVerilogFile(vp) && w2.visibleNodeCount() == 2, "loadVerilogFile builds module+inst hierarchy");
    check(w2.exportPinsCsv(cp), "exportPinsCsv writes pins CSV");
    check(!w2.loadVerilogFile(dir.filePath("missing.v")), "loadVerilogFile fails closed");

    if (fails == 0) std::puts("PASS: test_hierarchy_browser");
    return fails ? 1 : 0;
}
