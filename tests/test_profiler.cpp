#include "sim/profiler.h"
#include <cmath>
#include <iostream>

int main() {
    int pass = 0, fail = 0;
    auto check = [&](bool ok, const char* msg) { if (ok) ++pass; else { ++fail; std::cerr << "FAIL: " << msg << "\n"; } };

    const auto s = sim::summarizeProfile({{"stamp", 25.0, 100, 0}, {"lu", 75.0, 100, 0}});
    check(std::fabs(s.totalMs - 100.0) < 1e-9, "totalMs == 100");
    check(s.hotspots.first().scope == "lu" && std::fabs(s.hotspots.first().sharePct - 75.0) < 1e-9, "lu ranked #1 at 75%");
    std::cout << "PASS=" << pass << " FAIL=" << fail << "\n";
    return fail == 0 ? 0 : 1;
}
