#include "app/flylines_panel.h"

#include <QApplication>
#include <QTemporaryDir>
#include <cstdio>

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    int fails = 0;
    auto check = [&](bool ok, const char* msg) {
        if (!ok) {
            std::fprintf(stderr, "FAIL: %s\n", msg);
            ++fails;
        }
    };

    app::FlylinesPanel p;
    p.setEdges({
        {app::FlylineKind::NetConnection, "u1", "u2", {0, 0}, {10, 0}, "n1"},
        {app::FlylineKind::RegisterTrace, "r1", "r2", {0, 5}, {20, 5}, "q"},
        {app::FlylineKind::ClockTrunk, "clk", "r1", {5, 10}, {0, 5}, "clk"},
    });
    check(p.visibleEdges().size() == 1, "only net connections enabled initially");
    p.setEnabled(app::FlylineKind::RegisterTrace, true);
    check(p.visibleEdges().size() == 2, "register trace toggle enables edge");
    p.setSelectedObject("r1");
    check(p.visibleEdges().size() == 1, "selection filter scopes visible flylines");
    p.setEnabled(app::FlylineKind::ClockTrunk, true);
    check(p.visibleEdges().size() == 2, "clock trunk toggle adds clock edge touching r1");
    check(p.stateJson().value("visible").toInt() == 2, "stateJson reports visible count");

    QTemporaryDir dir;
    const QString jp = dir.filePath("edges.json");
    check(p.saveEdgesJson(jp), "saveEdgesJson writes JSON");
    app::FlylinesPanel p2;
    check(p2.loadEdgesJson(jp) && p2.stateJson().value("total").toInt() == 3, "loadEdgesJson round-trips");
    check(!p2.loadEdgesJson(dir.filePath("missing.json")), "fails closed on missing JSON");

    if (fails == 0) std::puts("PASS: test_flylines_panel");
    return fails ? 1 : 0;
}
