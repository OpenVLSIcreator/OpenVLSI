#include "app/local_drc_panel.h"

#include <QApplication>
#include <cstdio>

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    int fails = 0;
    auto check = [&](bool ok, const char* msg) {
        if (!ok) { std::fprintf(stderr, "FAIL: %s\n", msg); ++fails; }
    };
    const QList<app::LocalShape> shapes = {
        {"s1", "M1", "n1", QRectF(0, 0, 5, 2)},
        {"s2", "M1", "n2", QRectF(4, 0, 5, 2)},
        {"s3", "M2", "n3", QRectF(0, 0, 5, 2)},
        {"s4", "M1", "n4", QRectF(50, 50, 5, 2)},
        {"s5", "M1", "n5", QRectF(50, 50, 5, 2)},
    };
    const auto hits = app::runLocalDrc(shapes, QRectF(0, 0, 10, 10), {"M1"}, 0.2);
    check(hits.size() == 1 && hits[0].rule == "SHORT", "scopes to dirty region and layer and catches short");
    app::LocalDrcPanel p;
    p.run(shapes, QRectF(0, 0, 10, 10), {"M1"}, 0.2);
    check(p.hitCount() == 1, "panel shows 1 hit");
    check(!p.runKLayoutLocalDrc("/nonexistent.gds", "/nonexistent.drc", QRectF(0, 0, 10, 10)),
          "missing GDS/deck fails closed");
    if (fails == 0) std::puts("PASS: test_local_drc_panel");
    return fails ? 1 : 0;
}
