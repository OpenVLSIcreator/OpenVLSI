// test_inspect: looking into a run (flow_inspect, flow_modules, flow_heat_map, flow_slacks, flow_clock_tree), against what OpenROAD and OpenSTA report themselves.
// The run is a design of 32 flip-flops made here by OpenROAD (placed, clock tree, routed, extracted), a few seconds; without the tools it skips.
// First, with no tools: the facts file's reader, the module names, the name patterns and the maps against sums made by hand.
#include "cmd/registry.h"
#include "flow/rtl_flow.h"
#include "flow/run_facts.h"
#include "oadb/oadb.h"

#include <QJsonDocument>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <regex>
#include <set>
#include <unistd.h>

namespace fs = std::filesystem;
using namespace acutesim::compute::orchestration;

static int g_fail = 0;
static void check(bool ok, const std::string& what) {
    std::printf("  [%s] %s\n", ok ? "PASS" : "FAIL", what.c_str());
    if (!ok) ++g_fail;
}
static bool near(double a, double b, double within = 1e-6) { return std::fabs(a - b) <= within; }
static std::string slurp(const fs::path& p) {
    std::ifstream f(p);
    return {std::istreambuf_iterator<char>(f), {}};
}
static double sumOf(const std::vector<double>& v) {
    double s = 0;
    for (double x : v) s += x;
    return s;
}

static void unit(const fs::path& dir) {
    std::ofstream(dir / "facts.tsv") << "D\t0\t0\t20\t10\nL\tMetal2\tVERTICAL\t0.5\nL\tMetal3\tHORIZONTAL\t0.5\nN\tn\tSIGNAL\n"
                                        "W\t0\tMetal3\t5\t2\t15\t2\nI\ta/u1\tX\tR0\t8\t0\t12\t10\t\t2\nP\t0\tA\t0\tINPUT\t9\t1\nI\tfill\tF\tR0\t0\t0\t8\t10\t\t0\nEND\n";
    const flow::Facts f = flow::readFacts((dir / "facts.tsv").string(), 1);
    check(f.instances.size() == 2 && f.pinName(0) == "a/u1/A" && f.nets[0].pins.size() == 1 && f.nets[0].wires.size() == 1, "a facts file reads");
    const flow::HeatMap d = flow::heatMap(f, "density", "", "", 10);
    check(d.values.size() == 2 && near(d.values[0], 20) && near(d.values[1], 20), "a cell across two tiles counts in each by the area in it; fill does not");
    const flow::HeatMap w = flow::heatMap(f, "wires", "Metal3", "", 10);
    check(near(w.values[0], 100 * 5 / (100 / 0.5)) && near(w.values[1], 100 * 5 / (100 / 0.5)), "a wire across two tiles counts in each by its length in it, over the tracks' length");
    check(near(sumOf(flow::heatMap(f, "pins", "", "", 10).values), 0.01), "a pin counts once, in its tile");
    for (const auto& [kind, layer, direction, tile] : {std::tuple{"heat", "", "", 0.0}, {"wires", "Metal9", "", 0.0}, {"density", "Metal2", "", 0.0}, {"wires", "Metal2", "vertical", 0.0},
                                                       {"congestion", "", "", 0.0}, {"power", "", "", 0.0}, {"density", "", "", 0.001}}) {
        bool threw = false;
        try { flow::heatMap(f, kind, layer, direction, tile); } catch (const std::invalid_argument&) { threw = true; }
        check(threw, std::string("a map is refused: ") + kind + " " + layer + " " + direction);
    }
    std::ofstream(dir / "short.tsv") << "D\t0\t0\t20\t10\n";
    bool threw = false;
    try { flow::readFacts((dir / "short.tsv").string(), 1); } catch (const std::exception&) { threw = true; }
    check(threw, "a file cut short is refused");
    check(flow::moduleOf("ctrl/state/out[0]$_DFF_") == "ctrl/state" && flow::moduleOf("dp.rf.rf[22][11]$_DFFE.PP_") == "dp/rf" && flow::moduleOf("clkbuf_0").empty(), "the module a cell's name keeps");
    check(flow::nameMatches("a*/r[1]?", "a/x/r[1]0") && !flow::nameMatches("r[1]", "r1") && !flow::nameMatches("a?", "a") && flow::nameMatches("*", ""), "a pattern: * and ?, brackets as they are");
}

int main() {
    const fs::path dir = fs::temp_directory_path() / ("inspect_" + std::to_string(::getpid()));
    fs::remove_all(dir);
    fs::create_directories(dir);
    unit(dir);

    const RtlFlowTools tools = RtlFlowTools::detect();
    const fs::path pdk = fs::path(tools.flowDir) / "platforms" / "ihp-sg13g2";
    if (tools.openroad.empty() || tools.flowDir.empty() || !fs::exists(pdk / "rcx_patterns.rules")) {
        std::printf("  SKIP: no OpenROAD or no ihp-sg13g2 platform\n");
        fs::remove_all(dir);
        return g_fail ? 1 : 0;
    }
    const fs::path run = dir / "implementation" / "t" / "run.1", results = run / "results" / "ihp-sg13g2" / "t" / "base";
    fs::create_directories(results);
    {
        std::ofstream v(dir / "t.v");
        v << "module t(input clk, input rst_n, input en, input d, output q0, output q1);\n";
        for (const char* blk : {"a", "b"})
            for (int k = 0; k < 16; ++k) v << "  wire " << blk << k << "_d, " << blk << k << "_q;\n";
        for (const std::string blk : {"a", "b"})
            for (int k = 0; k < 16; ++k) {
                v << "  sg13g2_nand2_1 \\" << blk << "/g" << k << " (.A(" << (k ? blk + std::to_string(k - 1) + "_q" : std::string("d")) << "), .B(en), .Y(" << blk << k << "_d));\n";
                v << "  sg13g2_dfrbpq_1 \\" << blk << "/r" << k << " (.D(" << blk << k << "_d), .CLK(clk), .RESET_B(rst_n), .Q(" << blk << k << "_q));\n";
            }
        v << "  assign q0 = a15_q;\n  assign q1 = b15_q;\nendmodule\n";
    }
    const std::string liberty = (pdk / "lib" / "sg13g2_stdcell_typ_1p20V_25C.lib").string(), p = pdk.string();
    std::ofstream(dir / "make.tcl") << "read_lef " << p << "/lef/sg13g2_tech.lef\nread_lef " << p << "/lef/sg13g2_stdcell.lef\nread_liberty " << liberty << "\nread_verilog " << (dir / "t.v").string()
        << "\nlink_design t\ncreate_clock -name clk -period 3 [get_ports clk]\nset_input_delay 0.5 -clock clk [get_ports {d en rst_n}]\nset_output_delay 0.5 -clock clk [all_outputs]\n"
           "initialize_floorplan -die_area {0 0 100 100} -core_area {5 5 95 95} -site CoreSite\nsource " << p << "/make_tracks.tcl\nplace_pins -hor_layers Metal3 -ver_layers Metal2\n"
           "global_placement -density 0.5\ndetailed_placement\nsource " << p << "/setRC.tcl\nestimate_parasitics -placement\n"
           "clock_tree_synthesis -root_buf sg13g2_buf_4 -buf_list {sg13g2_buf_2 sg13g2_buf_4} -sink_clustering_enable -sink_clustering_size 8\nset_propagated_clock [all_clocks]\ndetailed_placement\n"
           "set_routing_layers -signal Metal2-Metal5 -clock Metal2-Metal5\nglobal_route\ndetailed_route\nwrite_db " << (results / "6_final.odb").string() << "\nwrite_sdc " << (results / "6_final.sdc").string()
        << "\nextract_parasitics -ext_model_file " << p << "/rcx_patterns.rules\nwrite_spef " << (results / "6_final.spef").string() << "\n";
    const auto openroad = [&](const std::string& script, const std::string& log) {
        return std::system((tools.openroad + " -no_init -no_splash -threads 2 -exit " + (dir / script).string() + " > " + (dir / log).string() + " 2>&1").c_str()) == 0;
    };
    const bool made = openroad("make.tcl", "make.log") && fs::exists(results / "6_final.spef");
    check(made, "OpenROAD makes the design");
    if (!made) return 1;
    std::ofstream(run / "run.json") << R"({"run":"t/run.1","design":"t","top":"t","platform":"ihp-sg13g2","state":"done","stages":[]})";

    // What OpenROAD and OpenSTA say of it themselves
    std::ofstream(dir / "say.tcl") << "read_liberty " << liberty << "\nread_db " << (results / "6_final.odb").string() << "\nread_sdc " << (results / "6_final.sdc").string() << "\nsource " << p << "/setRC.tcl\nread_spef "
        << (results / "6_final.spef").string() << R"TCL(
report_clock_latency -digits 6
report_worst_slack -max -digits 6
report_worst_slack -min -digits 6
puts ENDS_max
report_checks -path_delay max -format end -endpoint_path_count 1 -group_path_count 100000
puts ENDS_
set b [ord::get_db_block]
set u [expr { double([$b getDbUnitsPerMicron]) }]
set sum 0
foreach i [$b getInsts] {
  set signal 0
  foreach t [$i getITerms] { if { [$t getSigType] ne "POWER" && [$t getSigType] ne "GROUND" } { set signal 1 } }
  if { !$signal } { continue }
  set r [$i getBBox]
  set w [expr { min([$r xMax] / $u, 60) - max([$r xMin] / $u, 40) }]
  set h [expr { min([$r yMax] / $u, 60) - max([$r yMin] / $u, 40) }]
  if { $w > 0 && $h > 0 } { set sum [expr { $sum + $w * $h }] }
}
puts "TILE $sum"
foreach i [$b getInsts] { if { [string map {"\\" ""} [$i getName]] eq "a/r3" } { set r [$i getBBox] } }
puts "R3 [expr { [$r xMin] / $u }] [expr { [$r yMin] / $u }] [expr { [$r xMax] / $u }] [expr { [$r yMax] / $u }]"
)TCL";
    check(openroad("say.tcl", "say.log"), "and reports on it");
    const std::string said = slurp(dir / "say.log");
    const auto number = [&](const std::string& re, int group = 1) {
        std::smatch m;
        return std::regex_search(said, m, std::regex(re)) ? std::stod(m[group]) : std::nan("");
    };

    auto ws = oadb::Workspace::load((dir / "w.libs").string());
    cmd::Registry reg;
    cmd::addFlowCommands(reg);
    auto ctx = std::make_unique<cmd::Context>(cmd::Context{ws, ""});
    const auto call = [&](const char* name, QJsonObject a) {
        a["run"] = "t/run.1";
        const cmd::Result r = reg.call(*ctx, name, a);
        if (!r.ok) std::printf("    %s: %s\n", name, r.error.toUtf8().constData());
        return r.value.toObject();
    };
    const auto refused = [&](const char* name, const QJsonObject& a, const char* why, const std::string& what) {
        const cmd::Result r = reg.call(*ctx, name, a);
        check(!r.ok && r.error.contains(why), what + ": " + r.error.toStdString());
    };

    // The inspector
    const QJsonObject r3 = call("flow_inspect", {{"name", "a/r3"}})["object"].toObject();
    const QJsonArray box = r3["box_um"].toArray();
    check(r3["cell"] == "sg13g2_dfrbpq_1" && r3["module"] == "a" && near(box[0].toDouble(), number("R3 (\\S+) (\\S+) (\\S+) (\\S+)", 1)) && near(box[3].toDouble(), number("R3 (\\S+) (\\S+) (\\S+) (\\S+)", 4)),
          "a cell's master, module and place");
    std::set<std::string> nets;
    for (const auto& pin : r3["pins"].toArray()) nets.insert(pin.toObject()["pin"].toString().toStdString() + "=" + pin.toObject()["net"].toString().toStdString());
    check(nets.count("D=a3_d") && nets.count("Q=a3_q") && nets.count("RESET_B=rst_n") && nets.size() == 4, "its pins with their nets, as the netlist has them");
    check(r3["power_w"].toDouble() > 0 && r3["slack_setup_ns"].isDouble() && r3["area_um2"].toDouble() > 40, "its power, slack and area");
    const QJsonObject net = call("flow_inspect", {{"name", "a3_q"}, {"kind", "net"}})["object"].toObject();
    check(net["drivers"] == QJsonArray{"a/r3/Q"} && net["loads"] == QJsonArray{"a/g4/A"} && net["fanout"] == 1, "a net's driver and load");
    double wired = 0;  // every net's: the router's own total, which it prints in whole um
    for (const auto& n : call("flow_inspect", {{"name", "*"}, {"kind", "net"}, {"most", 1000}})["matches"].toArray())
        wired += call("flow_inspect", {{"name", n.toObject()["name"]}, {"kind", "net"}})["object"].toObject()["length_um"].toDouble();
    const std::string route = slurp(dir / "make.log");
    std::smatch total;
    const std::regex totals("Total wire length = ([0-9]+) um");
    double drt = -1;
    for (std::sregex_iterator it(route.begin(), route.end(), totals), end; it != end; ++it) drt = std::stod((*it)[1]);
    check(near(wired, drt, 2), "the lengths add up to the router's total: " + std::to_string(wired) + " against " + std::to_string(drt));
    double layers = 0;
    for (const auto& v : net["length_by_layer_um"].toObject()) layers += v.toDouble();
    check(near(layers, net["length_um"].toDouble()) && net["wire_capacitance_pf"].toDouble() > 0 && net["resistance_ohm"].toDouble() > 0 && net["capacitance_pf"].toDouble() > net["wire_capacitance_pf"].toDouble(),
          "by layer, with capacitance and resistance");
    const QJsonObject all = call("flow_inspect", {{"name", "a/r*"}, {"kind", "instance"}});
    check(all["total"] == 16 && all["object"].isNull(), "a pattern lists what it matches, and picks none of several");
    const QJsonObject pin = call("flow_inspect", {{"name", "a/r3/Q"}})["object"].toObject();
    check(pin["net"] == "a3_q" && pin["instance"] == "a/r3" && pin["direction"] == "OUTPUT", "a pin by name");
    check(call("flow_inspect", {{"at_um", QJsonArray{pin["x_um"], pin["y_um"]}}})["object"].toObject()["name"] == "a/r3/Q", "a click on a pin picks it");
    check(call("flow_inspect", {{"at_um", QJsonArray{(box[0].toDouble() + box[2].toDouble()) / 2, (box[1].toDouble() + box[3].toDouble()) / 2}}, {"kind", "instance"}})["object"].toObject()["name"] == "a/r3", "a click on a cell picks it");
    const QJsonArray wire = net["wires"].toArray()[0].toArray();
    check(call("flow_inspect", {{"at_um", QJsonArray{(wire[1].toDouble() + wire[3].toDouble()) / 2, (wire[2].toDouble() + wire[4].toDouble()) / 2}}, {"kind", "net"}, {"within_um", 0.0}})["total"] == 1, "a click on a wire picks a net");
    check(call("flow_inspect", {{"at_um", QJsonArray{1.0, 1.0}}})["object"].isNull(), "nothing where nothing is");
    refused("flow_inspect", {{"run", "t/run.1"}}, "name what", "neither a name nor a point");
    refused("flow_inspect", {{"run", "t/run.1"}, {"name", "a"}, {"kind", "cell"}}, "kind is", "an unknown kind");
    refused("flow_inspect", {{"run", "t/run.9"}, {"name", "a"}}, "no implementation run", "a run there is not");
    refused("flow_inspect", {{"run", "../x"}, {"name", "a"}}, "<design>/run.N", "a path");
    refused("flow_inspect", {{"run", "t/run.1"}, {"name", "a"}, {"stage", "place"}}, "no place stage", "a stage the run has not");

    // Modules
    const QJsonObject mods = call("flow_modules", {{"module", "b"}});
    std::map<QString, QJsonObject> of;
    for (const auto& m : mods["modules"].toArray()) of[m.toObject()["module"].toString()] = m.toObject();
    check(of["a"]["cells"] == 32 && of["b"]["cells"] == 32 && of[""]["cells"].toInt() >= 64 && of[""]["area_um2"].toDouble() > of["a"]["area_um2"].toDouble() + of["b"]["area_um2"].toDouble() && of["a"]["power_w"].toDouble() > 0,
          "the modules, with their cells, area and power");
    check(mods["cells"].toArray().size() == 32, "and a module's cells");
    refused("flow_modules", {{"run", "t/run.1"}, {"module", "c"}}, "no module", "a module there is not");

    // Heat maps, one tile against a direct count: from 40 to 60 um each way
    const QJsonObject density = call("flow_heat_map", {{"kind", "density"}, {"tile_um", 20}});
    const int nx = density["x_um"].toArray().size() - 1;
    check(nx == 5 && near(density["values"].toArray()[2 * nx + 2].toDouble(), number("TILE (\\S+)") / 400 * 100, 1e-3), "the density of a tile is the logic cells' area in it over the tile's: " + std::to_string(density["values"].toArray()[2 * nx + 2].toDouble()));
    for (const char* kind : {"pins", "power", "wires", "congestion"}) {
        const QJsonObject m = call("flow_heat_map", {{"kind", kind}});
        check(m["max"].toDouble() > 0 && !m["unit"].toString().isEmpty(), std::string("a map of ") + kind);
    }
    check(call("flow_heat_map", {{"kind", "wires"}, {"direction", "vertical"}})["max"].toDouble() > 0 && call("flow_heat_map", {{"kind", "wires"}, {"layer", "Metal5"}})["max"].toDouble() < call("flow_heat_map", {{"kind", "wires"}})["max"].toDouble() * 10, "by direction and layer");

    // Slacks: the end points and the worst as OpenSTA says
    const QJsonObject setup = call("flow_slacks", {});
    const std::string ends = said.substr(said.find("ENDS_max"), said.find("ENDS_\n") - said.find("ENDS_max"));
    size_t listed = 0;
    for (size_t at = 0; (at = ends.find("(MET)", at)) != std::string::npos; ++at) ++listed;
    for (size_t at = 0; (at = ends.find("(VIOLATED)", at)) != std::string::npos; ++at) ++listed;
    check(setup["endpoints"].toInt() == (int)listed && listed > 30, "as many end points as OpenSTA's report: " + std::to_string(listed));
    // OpenSTA's JSON keeps four figures
    check(near(setup["worst_slack_ns"].toDouble(), number("worst slack max (\\S+)"), 5e-4) && near(call("flow_slacks", {{"check", "hold"}})["worst_slack_ns"].toDouble(), number("worst slack min (\\S+)"), 5e-4), "the worst slacks are OpenSTA's");
    int counted = 0;
    for (const auto& b : setup["bins"].toArray()) counted += b.toObject()["count"].toInt();
    check(counted == setup["paths"].toArray().size(), "every path is in one bin");
    const QJsonObject bin = setup["bins"].toArray()[0].toObject();
    const QJsonObject in = call("flow_slacks", {{"from_ns", bin["from_ns"]}, {"to_ns", bin["to_ns"]}});
    check(in["in_range"] == bin["count"] && in["paths"].toArray()[0].toObject()["slack_ns"] == setup["worst_slack_ns"] && !in["paths"].toArray()[0].toObject()["steps"].toArray().isEmpty(), "a bin lists its paths, with their steps");
    refused("flow_slacks", {{"run", "t/run.1"}, {"check", "both"}}, "setup or hold", "an unknown check");
    refused("flow_slacks", {{"run", "t/run.1"}, {"group", "none"}}, "no path group", "an unknown group");
    refused("flow_slacks", {{"run", "t/run.1"}, {"bins", 0}}, "bins", "no bins");

    // The clock tree: skew and latency as OpenSTA says
    const QJsonObject tree = call("flow_clock_tree", {})["clocks"].toArray()[0].toObject();
    const std::string latency = "([0-9.]+) ([0-9.]+) latency";
    check(tree["sinks"] == 32 && tree["buffers"].toInt() >= 4, "the tree reaches every flip-flop through its buffers");
    check(near(tree["latency_min_ns"].toDouble(), number(latency, 1), 2e-6) && near(tree["latency_max_ns"].toDouble(), number(latency, 2), 2e-6) && near(tree["skew_ns"].toDouble(), number("([0-9.]+) skew"), 2e-6),
          "its latency and skew are report_clock_latency's: " + std::to_string(tree["skew_ns"].toDouble()));
    refused("flow_clock_tree", {{"run", "t/run.1"}, {"clock", "other"}}, "no clock", "an unknown clock");

    // The facts are kept, and made again when the database is newer
    const fs::path facts = run / "facts" / ("v" + std::to_string(flow::kFactsVersion) + "-finish") / "facts.tsv";
    const auto first = fs::last_write_time(facts);
    call("flow_modules", {});
    check(fs::last_write_time(facts) == first, "the facts of a stage are made once");
    fs::last_write_time(results / "6_final.odb", fs::file_time_type::clock::now() + std::chrono::seconds(5));
    call("flow_modules", {});
    check(fs::last_write_time(facts) > first, "and again when the database is newer");
    std::ofstream(results / "6_final.odb") << "not a database";
    fs::last_write_time(results / "6_final.odb", fs::file_time_type::clock::now() + std::chrono::seconds(10));
    refused("flow_modules", {{"run", "t/run.1"}}, "OpenROAD does not read", "a database OpenROAD cannot read is the command's error");

    fs::remove_all(dir);
    std::printf(g_fail ? "FAIL: %d\n" : "PASS\n", g_fail);
    return g_fail ? 1 : 0;
}
