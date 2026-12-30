#include "app/object_inspector.h"

#include <QApplication>
#include <QTemporaryDir>
#include <cstdio>

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    int fails = 0;
    auto check = [&](bool ok, const char* msg) {
        if (!ok) { std::fprintf(stderr, "FAIL: %s\n", msg); ++fails; }
    };

    app::ObjectInspectorWidget w;
    w.setObject(app::InspectObjectKind::Path, "p0", {{"Summary", {{"slack", "-0.12 ns"}}}});
    check(w.currentTabs() == QStringList({"Summary", "Clock", "Data", "Schematic"}), "path tabs match");
    w.setObject(app::InspectObjectKind::Net, "clk", {{"RC", {{"c_ff", "4.2"}}}});
    check(w.currentTabs() == QStringList({"Summary", "Fanout", "RC", "Constraints"}), "net tabs match");

    QTemporaryDir dir;
    const QString jp = dir.filePath("obj.json");
    check(w.exportObjectJson(jp), "exportObjectJson writes JSON");
    app::ObjectInspectorWidget w2;
    check(w2.loadObjectJson(jp) && w2.currentTabs() == QStringList({"Summary", "Fanout", "RC", "Constraints"}), "loadObjectJson round-trips");
    check(!w2.loadObjectJson(dir.filePath("missing.json")), "loadObjectJson fails closed");

    w.setObject(app::InspectObjectKind::Instance, "u_alu");
    check(w.currentTabs() == QStringList({"Summary", "Pins", "Params", "Power"}), "instance tabs match");

    if (fails == 0) std::puts("PASS: test_object_inspector");
    return fails ? 1 : 0;
}
