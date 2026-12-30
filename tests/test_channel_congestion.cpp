#include "app/channel_congestion.h"

#include <QApplication>
#include <QTemporaryDir>
#include <cmath>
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

    app::ChannelCongestionWidget w;
    w.setScene({{"A", QRectF(0, 0, 10, 10)}, {"B", QRectF(50, 0, 10, 10)}},
               {{"n0", {"A", "B"}}, {"n1", {"A", "B"}}, {"n2", {"A", "B"}}},
               2.0);
    const double before = w.summary().hpwlUm;
    check(std::abs(before - 150.0) < 1e-6, "initial HPWL is 150 um (3 nets x 50 um)");
    check(w.summary().congestedChannels >= 1, "3 nets over cap 2 flags congestion");

    check(w.moveBlock("B", -25.0, 0.0), "moveBlock returns true for existing block");
    check(std::abs(w.summary().hpwlUm - 75.0) < 1e-6, "what-if move updates HPWL immediately (3 nets x 25 um)");
    check(!w.moveBlock("NO_SUCH", 1.0, 1.0), "moveBlock fails closed on unknown block");

    check(w.currentScope() == "top", "initial scope is top");
    w.pushHierarchy("A");
    check(w.currentScope() == "top/A", "pushHierarchy descends");
    check(w.popHierarchy(), "popHierarchy returns true");
    check(w.currentScope() == "top", "popHierarchy restores top");
    check(!w.popHierarchy(), "popHierarchy refuses popping past top");

    QTemporaryDir dir;
    const QString jp = dir.filePath("scene.json");
    check(w.saveSceneJson(jp), "saveSceneJson writes JSON");
    app::ChannelCongestionWidget w2;
    check(w2.loadSceneJson(jp) && std::abs(w2.summary().hpwlUm - 75.0) < 1e-6, "loadSceneJson round-trips");
    check(!w2.loadSceneJson(dir.filePath("missing.json")), "fails closed on missing JSON");

    if (fails == 0) std::puts("PASS: test_channel_congestion");
    return fails ? 1 : 0;
}
