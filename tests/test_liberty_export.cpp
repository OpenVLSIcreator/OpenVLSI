#include "flow/liberty_export.h"
#include <iostream>

int main() {
    int pass = 0, fail = 0;
    auto check = [&](bool ok, const char* msg) { if (ok) ++pass; else { ++fail; std::cerr << "FAIL: " << msg << "\n"; } };

    flow::BlockLibertyModel m{"my_blk_lib", "alu_mb", 1.2, 25.0,
                              {{"D", "input", 0.004, 4}, {"Q", "output", 0.008, 4}},
                              {{"D", "Q", 0.06, 0.05, 0.02}}};
    QString err;
    const QString lib = m.exportLiberty(&err);
    check(!lib.isEmpty() && err.isEmpty(), "Liberty exported cleanly");
    check(lib.contains("library (my_blk_lib)") && lib.contains("multibit_width : 4;") && lib.contains("cell_rise"), "Liberty contains multibit & arcs");
    std::cout << "PASS=" << pass << " FAIL=" << fail << "\n";
    return fail == 0 ? 0 : 1;
}
