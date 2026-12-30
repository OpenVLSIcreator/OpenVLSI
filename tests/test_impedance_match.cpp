#include "sim/impedance_match.h"
#include <cmath>
#include <iostream>

int main() {
    int pass = 0, fail = 0;
    auto check = [&](bool ok, const char* msg) { if (ok) ++pass; else { ++fail; std::cerr << "FAIL: " << msg << "\n"; } };

    // 50 -> 200 ohm at 1 GHz: Q = sqrt(4-1) = sqrt(3)
    const auto sols = sim::synthesizeLMatch(50.0, 200.0, 1e9);
    check(sols.size() == 2 && sols[0].valid, "returned LP and HP L-match solutions");
    check(std::fabs(sols[0].qFactor - std::sqrt(3.0)) < 1e-9, "Q == sqrt(3)");
    check(sols[0].lHenry > 0 && sols[0].cFarad > 0, "positive L and C");
    check(sim::synthesizeLMatch(-50.0, 200.0, 1e9).isEmpty(), "negative Rs fails closed");
    std::cout << "PASS=" << pass << " FAIL=" << fail << "\n";
    return fail == 0 ? 0 : 1;
}
