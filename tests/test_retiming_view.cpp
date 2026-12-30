#include "app/retiming_view.h"

#include <QApplication>
#include <QTemporaryDir>
#include <cmath>
#include <cstdio>

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    int fails = 0;
    auto check = [&](bool ok, const char* msg) {
        if (!ok) { std::fprintf(stderr, "FAIL: %s\n", msg); ++fails; }
    };
    app::RetimingViewWidget w;
    w.setMoves({{"r0", "s1", "s2", 2.5, -40.0}, {"r1", "s2", "s3", -1.0, -15.0}});
    check(std::abs(w.totalAreaDelta() - 1.5) < 1e-6, "area delta summed");
    check(std::abs(w.totalDelayDelta() + 55.0) < 1e-6, "delay delta summed");

    QTemporaryDir dir;
    const QString csv = dir.filePath("retime.csv");
    check(w.exportCsv(csv), "exportCsv writes file");
    app::RetimingViewWidget w2;
    check(w2.loadMovesFile(csv) && std::abs(w2.totalDelayDelta() + 55.0) < 1e-6, "loadMovesFile round-trips CSV");
    check(!w2.loadMovesFile(dir.filePath("missing.csv")), "loadMovesFile fails closed");

    if (fails == 0) std::puts("PASS: test_retiming_view");
    return fails ? 1 : 0;
}
