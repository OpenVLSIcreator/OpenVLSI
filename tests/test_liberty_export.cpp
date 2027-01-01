#include "flow/liberty.h"
#include "flow/liberty_export.h"
#include <iostream>

int main() {
    int pass = 0, fail = 0;
    auto check = [&](bool ok, const char* msg) { if (ok) ++pass; else { ++fail; std::cerr << "FAIL: " << msg << "\n"; } };

    // Multi-quoted Liberty group arguments (e.g. SkyWater sky130hd ff ("IQ","IQ_N"))
    check(flow::LibReader::unquote("\"IQ\"") == "IQ", "unquote strips single quoted string");
    check(flow::LibReader::unquote("\"IQ\",\"IQ_N\"") == "\"IQ\",\"IQ_N\"", "unquote preserves multi-quoted arg list");
    check(flow::LibReader::unquote("   ").empty(), "unquote handles whitespace-only string");
    bool outside = false;
    try { flow::logic("(D * !Q_N)", {{"D", true}}); } catch (const std::out_of_range&) { outside = true; }
    check(outside, "a condition on a pin the state does not have says so as the characterizer expects (a flip-flop with two outputs)");
    const std::string skyCell = "cell (\"sky130_fd_sc_hd__sdfxtp_1\") { ff (\"IQ\",\"IQ_N\") { clocked_on : \"CLK\"; next_state : \"D\"; } pin (\"Q\") { direction : \"output\"; function : \"IQ\"; } }";
    const flow::LibGroup cg = flow::LibReader{skyCell, 0}.group();
    check(cg.arg == "sky130_fd_sc_hd__sdfxtp_1" && cg.groups.size() == 2 && cg.groups[0].arg == "\"IQ\",\"IQ_N\"", "LibReader parses Sky130 multi-quoted ff header");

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
