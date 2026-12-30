#include "sim/meas_engine.h"

#include <cmath>
#include <iostream>
#include <vector>

int main() {
    int pass = 0, fail = 0;
    auto check = [&](bool ok, const char* msg) {
        if (ok) ++pass;
        else { ++fail; std::cerr << "FAIL: " << msg << "\n"; }
    };

    auto cvec = [](std::initializer_list<double> xs) {
        std::vector<std::complex<double>> v;
        for (double x : xs) v.emplace_back(x, 0.0);
        return v;
    };
    sim::Plot ac;
    ac.name = "AC Analysis";
    ac.complex = true;
    ac.vectors = {"frequency", "v(out)", "v(in)"};
    ac.data = {cvec({1e2, 1e3, 1e4, 1e5}), {{10, 0}, {9, -2}, {5, -5}, {1, -1}}, cvec({1, 1, 1, 1})};
    const std::vector<sim::Plot> plots{ac};
    const sim::Lookup lk = sim::resultsLookup(plots);

    // Single spec parity
    const auto r1 = sim::evaluateMeasSpec({"dc_gain", "dB20(mag(VF(out)))", 10.0, 30.0, false}, lk);
    check(r1.ok && !r1.isScalar, "vector measurement evaluates");

    // Mini MDL script: param, macro, alias, foreach, if, autostop
    const QString script =
        "param scale = 2\n"
        "macro gval(n, f) = value(mag(VF(n)), f)\n"
        "meas g0 = gval(out, 100) * @scale min=10 max=30\n"
        "if (@g0) {\n"
        "  meas doubled = @g0 * 2\n"
        "}\n"
        "foreach f in 100,1000 {\n"
        "  meas gf = gval(out, @f)\n"
        "}\n";
    const auto prog = sim::runMeasScript(script, lk);
    check(prog.ok, "MDL script succeeded");
    check(prog.results.size() == 4, "script produced 4 results (g0, doubled, gf x2)");
    check(std::fabs(prog.results[0].value - 20.0) < 1e-9 && prog.results[0].specPass, "g0 == 20 passes spec");
    check(std::fabs(prog.results[1].value - 40.0) < 1e-9, "doubled == 40 via alias inside if");

    // Autostop stops immediately on spec failure
    const QString stopScript =
        "meas bad = 5 min=10 autostop\n"
        "meas never_run = 99\n";
    const auto sp = sim::runMeasScript(stopScript, lk);
    check(sp.autostopped && sp.results.size() == 1, "autostop halted after failing meas");

    // Monte Carlo aggregation
    const auto mc = sim::aggregateMonteCarlo("gain", {10.0, 12.0, 14.0, 8.0}, 9.0, 15.0);
    check(mc.n == 4 && mc.passed == 3 && std::fabs(mc.yieldPct - 75.0) < 1e-9, "MC yield == 75%");
    check(std::fabs(mc.mean - 11.0) < 1e-9, "MC mean == 11");

    std::cout << "PASS=" << pass << " FAIL=" << fail << "\n";
    return fail == 0 ? 0 : 1;
}
