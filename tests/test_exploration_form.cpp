#include "app/exploration_form.h"

#include <QApplication>
#include <cstdio>

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    int fails = 0;
    auto check = [&](bool ok, const char* msg) { if (!ok) { std::fprintf(stderr, "FAIL: %s\n", msg); ++fails; } };
    app::ExplorationFormWidget w;
    w.setParams({{"W", 1.0, 4.0, 4}, {"L", 0.13, 0.5, 3}}, 250);
    check(w.totalSweepPoints() == 12 && w.stateJson().value("mcSamples").toInt() == 250, "sweep grid 4x3=12 and MC=250");
    const auto cart = w.generateCartesian();
    check(cart.size() == 12 && cart.first().value("W") == 1.0 && cart.last().value("W") == 4.0,
          "Cartesian generator spans exact bounds");
    const auto lhs = w.generateLhs(10, 7);
    check(lhs.size() == 10, "LHS generates requested sample count");
    for (const auto& pt : lhs) {
        if (pt.value("W") < 1.0 || pt.value("W") > 4.0 || pt.value("L") < 0.13 || pt.value("L") > 0.5)
            check(false, "LHS point out of bounds");
    }
    if (fails == 0) std::puts("PASS: test_exploration_form");
    return fails ? 1 : 0;
}
