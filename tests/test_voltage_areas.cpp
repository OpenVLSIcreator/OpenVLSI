#include "app/voltage_areas.h"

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

    app::VoltageAreasWidget w;
    w.setAreas({
        {"PD_A", {QRectF(0, 0, 10, 10), QRectF(10, 0, 5, 5)}, 1},
        {"PD_B", {QRectF(8, 8, 10, 10)}, 0},
    });
    check(app::mergedVoltageBounds({"PD_A", {QRectF(0, 0, 10, 10), QRectF(10, 0, 5, 5)}, 1}) == QRectF(0, 0, 15, 10), "merged bounds unions rectilinear rects");
    check(w.overlapCount() == 1, "detects overlap between PD_A and PD_B");

    QTemporaryDir dir;
    const QString jp = dir.filePath("va.json");
    const QString tp = dir.filePath("va.tcl");
    check(w.saveAreasJson(jp), "saveAreasJson writes JSON");
    app::VoltageAreasWidget w2;
    check(w2.loadAreasJson(jp) && w2.overlapCount() == 1, "loadAreasJson round-trips");
    check(!w2.loadAreasJson(dir.filePath("missing.json")), "loadAreasJson fails closed");
    check(w2.exportOpenRoadTcl(tp), "exportOpenRoadTcl writes Tcl");
    QFile f(tp);
    check(f.open(QIODevice::ReadOnly | QIODevice::Text) && QString::fromUtf8(f.readAll()).contains("create_voltage_area -name {PD_A}"), "Tcl contains create_voltage_area");

    if (fails == 0) std::puts("PASS: test_voltage_areas");
    return fails ? 1 : 0;
}
