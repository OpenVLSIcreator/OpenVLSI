#include "app/timing_driver.h"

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

    app::TimingDriverWidget w;
    w.setPaths({
        {0.50, "r1/Q", "r2/D", "core", "setup", 0.02},
        {-0.15, "r3/Q", "r4/D", "core", "setup", -0.04},
        {-0.05, "in_a", "r5/D", "io", "setup", 0.01},
    });
    check(w.visibleRowCount() == 3, "all 3 paths shown");
    w.setGroupFilter("core");
    check(w.visibleRowCount() == 2, "group filter scopes to core");
    w.setMaxPaths(1);
    check(w.visibleRowCount() == 1, "maxPaths caps visible rows");

    QTemporaryDir dir;
    const QString rpt = dir.filePath("sta.rpt");
    const QString csv = dir.filePath("paths.csv");
    {
        QFile f(rpt);
        check(f.open(QIODevice::WriteOnly | QIODevice::Text), "create sta report");
        f.write("Startpoint: rA\nEndpoint: rB\nPath Group: clk\n  -0.12 slack (VIOLATED)\n");
    }
    app::TimingDriverWidget w2;
    check(w2.loadPathsFile(rpt) && w2.visibleRowCount() == 1, "loadPathsFile parses OpenSTA report");
    check(w2.exportCsv(csv), "exportCsv writes CSV");
    check(!w2.loadPathsFile(dir.filePath("missing.rpt")), "fails closed on missing file");

    if (fails == 0) std::puts("PASS: test_timing_driver");
    return fails ? 1 : 0;
}
