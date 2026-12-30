#include "app/placement_assist.h"

#include <QApplication>
#include <QFile>
#include <QTemporaryDir>
#include <cmath>
#include <cstdio>

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    int fails = 0;
    auto check = [&](bool ok, const char* msg) {
        if (!ok) { std::fprintf(stderr, "FAIL: %s\n", msg); ++fails; }
    };

    app::PlacementAssistWidget w;
    w.setConfig({"perimeter", "analog_symmetric", 0.75, false, 1.2});
    const auto c = w.config();
    check(c.pinEdge == "perimeter" && c.style == "analog_symmetric", "edge and style stored");
    check(std::abs(c.targetDensity - 0.75) < 1e-6 && !c.showOrientation, "density and orient stored");

    QTemporaryDir dir;
    const QString jp = dir.filePath("place.json");
    const QString tp = dir.filePath("place.tcl");
    check(w.saveConfigJson(jp), "saveConfigJson writes file");
    app::PlacementAssistWidget w2;
    check(w2.loadConfigJson(jp) && std::abs(w2.config().targetDensity - 0.75) < 1e-6, "loadConfigJson round-trips");
    check(!w2.loadConfigJson(dir.filePath("missing.json")), "loadConfigJson fails closed");
    check(w2.exportOpenRoadTcl(tp), "exportOpenRoadTcl writes Tcl");
    QFile f(tp);
    check(f.open(QIODevice::ReadOnly | QIODevice::Text) && QString::fromUtf8(f.readAll()).contains("set PLACE_DENSITY 0.750"), "Tcl contains PLACE_DENSITY");

    if (fails == 0) std::puts("PASS: test_placement_assist");
    return fails ? 1 : 0;
}
