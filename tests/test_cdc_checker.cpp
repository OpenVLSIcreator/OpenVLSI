#include "flow/cdc_checker.h"

#include <iostream>

int main() {
    int pass = 0, fail = 0;
    auto check = [&](bool ok, const char* msg) {
        if (ok) ++pass;
        else { ++fail; std::cerr << "FAIL: " << msg << "\n"; }
    };

    const QList<flow::DomainCrossing> xs = {
        {"x1", "clk_a", "clk_b", "flag", "cdc", 1, true, false, true, false},
        {"x2", "clk_a", "clk_b", "data", "cdc", 2, false, false, false, false},
        {"x3", "rst_a", "clk_b", "rst_n", "rdc", 0, false, false, false, true},
        {"x4", "clk_a", "clk_a", "local", "cdc", 0, false, false, false, false},
    };
    const auto f = flow::checkCrossings(xs, 2);
    check(f.size() == 4, "found unsynchronized + combo_before_sync + reconvergence + async_rdc");
    bool sawRdc = false, sawUnsync = false;
    for (const auto& it : f) {
        if (it.rule == "async_rdc") sawRdc = true;
        if (it.rule == "unsynchronized") sawUnsync = true;
    }
    check(sawRdc && sawUnsync, "both async_rdc and unsynchronized flagged");

    std::cout << "PASS=" << pass << " FAIL=" << fail << "\n";
    return fail == 0 ? 0 : 1;
}
