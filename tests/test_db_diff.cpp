#include "layout/db_diff.h"
#include <cmath>
#include <iostream>

int main() {
    int pass = 0, fail = 0;
    auto check = [&](bool ok, const char* msg) { if (ok) ++pass; else { ++fail; std::cerr << "FAIL: " << msg << "\n"; } };

    const auto z = layout::computeStackupZ({{"L1", 0.3, 0.1, false}, {"V1", 0.5, 0.0, true}, {"L2", 0.4, 0.0, false}});
    check(z.size() == 3 && std::fabs(z[2].zTopUm - 1.3) < 1e-9, "2.5D stackup Z == 1.3 um");

    const auto d = layout::diffCellDbs(
        {{"c1", "R0", {{"vt", "lvt"}}, {"A"}}, {"onlyA", "R0", {}, {}}},
        {{"c1", "R90", {{"vt", "svt"}}, {"B"}}, {"onlyB", "R0", {}, {}}});
    check(!d.clean() && d.onlyInA.size() == 1 && d.onlyInB.size() == 1 &&
          d.transformDiffs.size() == 1 && d.propertyDiffs.size() == 1 && d.textDiffs.size() == 1,
          "structural DB diff reports all categories");
    std::cout << "PASS=" << pass << " FAIL=" << fail << "\n";
    return fail == 0 ? 0 : 1;
}
