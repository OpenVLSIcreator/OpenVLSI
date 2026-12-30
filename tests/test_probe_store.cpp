#include "sch/probe_store.h"

#include <iostream>

int main() {
    int pass = 0, fail = 0;
    auto check = [&](bool ok, const char* msg) {
        if (ok) ++pass;
        else { ++fail; std::cerr << "FAIL: " << msg << "\n"; }
    };

    sch::ProbeStore ps;
    check(ps.pinPushProbe("p1", "VT(out)", "out", true), "pin push probe p1");
    check(!ps.pinPushProbe("p2", "VT(out)", "out", true), "duplicate expression rejected");
    ps.setPullProbe("VT(clk)", "clk");
    check(ps.hasPullProbe() && ps.pullProbe().expression == "VT(clk)", "pull probe set");
    ps.setPullProbe("VT(rst)", "rst");
    check(ps.pullProbe().expression == "VT(rst)" && ps.pushProbes().size() == 1, "pull probe replaces preview without altering push probes");

    QString err;
    sch::ProbeStore rt;
    check(rt.fromJson(ps.toJson(), &err) && rt.pushProbes().size() == 1 && !rt.hasPullProbe(), "JSON persists only push probes");

    std::cout << "PASS=" << pass << " FAIL=" << fail << "\n";
    return fail == 0 ? 0 : 1;
}
