#include "app/optimizer_panel.h"

#include <QApplication>
#include <cmath>
#include <iostream>

int main(int argc, char** argv) {
    QApplication qapp(argc, argv);
    int pass = 0, fail = 0;
    auto check = [&](bool ok, const char* msg) {
        if (ok) ++pass;
        else { ++fail; std::cerr << "FAIL: " << msg << "\n"; }
    };

    QList<app::OptVariable> vars = {{"w", 1.0, 1.0, 1.0, 0.5, 5.0}};
    QList<app::OptGoal> goals = {{"gain", 9.0, 1.0, 0.0, 0.0, 0.0}};
    auto eval = [](const QMap<QString, double>& p) {
        return QMap<QString, double>{{"gain", 3.0 * p.value("w")}};
    };

    app::OptimizerPanel panel;
    panel.setProblem(vars, goals, eval);
    panel.runIterations(30);
    check(std::fabs(panel.variables().first().current - 3.0) < 0.05, "optimizer converges w -> 3.0");
    check(panel.currentCost() < 0.05, "optimizer drives cost near 0");

    QString err;
    app::OptimizerPanel loaded;
    check(loaded.fromJson(panel.toJson(), &err), "optimizer JSON round-trip");
    check(loaded.variables().size() == 1 && loaded.goals().size() == 1, "round-trip sizes match");

    std::cout << "PASS=" << pass << " FAIL=" << fail << "\n";
    return fail == 0 ? 0 : 1;
}
