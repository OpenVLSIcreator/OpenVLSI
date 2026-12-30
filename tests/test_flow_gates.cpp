#include "app/flow_gates.h"
#include "app/theme.h"

#include <QApplication>
#include <QPlainTextEdit>
#include <iostream>

int main(int argc, char** argv) {
    QApplication qapp(argc, argv);
    app::Theme::apply(qapp, app::Theme::Mode::Dark);
    int pass = 0, fail = 0;
    auto check = [&](bool ok, const char* msg) {
        if (ok) ++pass;
        else { ++fail; std::cerr << "FAIL: " << msg << "\n"; }
    };

    const QList<app::GateRule> rules = {
        {"drc_errors", 0.0, false, app::GateMode::Gating, false, ""},
        {"wns_ns", 0.0, true, app::GateMode::Gating, false, ""},
        {"antenna", 0.0, false, app::GateMode::Gating, true, "IO pad exempt per signoff #12"},
        {"density", 50.0, true, app::GateMode::Advisory, false, ""},
    };
    const QMap<QString, double> metrics = {{"drc_errors", 0}, {"wns_ns", 0.15}, {"antenna", 2}, {"density", 44.0}};
    const auto evals = app::evaluateGates(rules, metrics);
    check(app::allGatingPass(evals), "all gating checks pass with waived antenna and advisory density");
    check(evals[2].verdict == app::GateVerdict::Waived, "waived antenna flagged Waived");
    check(evals[3].verdict == app::GateVerdict::Warn, "advisory density flagged Warn");

    auto failMetrics = metrics;
    failMetrics["drc_errors"] = 3;
    check(!app::allGatingPass(app::evaluateGates(rules, failMetrics)), "unwaived gating DRC fail blocks");

    app::StepProvenance s1{"synth", "yosys", "0.48", "yosys -s synth.tcl", {{"rtl.v", "abc123"}}, {{"opt", "2"}}, {"net.v"}, "ok", "", 4.2, 180.5};
    app::StepProvenance p1{"synth", "yosys", "0.47", "yosys -s synth.tcl", {{"rtl.v", "abc123"}}, {{"opt", "1"}}, {"net.v"}, "ok", "", 3.9, 175.0};
    const auto diffs = app::diffConfigs(p1.config, s1.config);
    check(diffs.size() == 1 && diffs[0].contains("opt: 1 -> 2"), "config diff detects opt change");

    app::StepProvenance rt;
    QString err;
    check(app::StepProvenance::fromJson(s1.toJson(), &rt, &err) && rt.toolVersion == "0.48", "provenance JSON round-trip");

    app::FlowGatesWidget w;
    w.setData(rules, metrics, {s1}, {p1});
    check(w.allPassing(), "widget reports passing");
    check(w.provenanceView()->toPlainText().contains("abc123") && w.provenanceView()->toPlainText().contains("opt: 1 -> 2"),
          "provenance view displays hash and config diff");
    check(w.stateJson().value("allGatingPass").toBool(), "bundle JSON allGatingPass=true");

    std::cout << "PASS=" << pass << " FAIL=" << fail << "\n";
    return fail == 0 ? 0 : 1;
}
