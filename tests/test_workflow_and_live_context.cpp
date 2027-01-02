#include "app/channel_congestion.h"
#include "app/eco_buffer.h"
#include "app/flylines_panel.h"
#include "app/hierarchy_browser.h"
#include "app/lint_cockpit.h"
#include "app/path_compare.h"
#include "app/pg_pattern_view.h"
#include "app/phys_verify_wb.h"
#include "app/power_integrity_panel.h"
#include "app/rule_deck_panel.h"
#include "app/script_search.h"
#include "app/session.h"
#include "app/shell.h"
#include "app/timing_budget.h"
#include "app/corner_perf.h"
#include "app/equiv_managers.h"
#include "app/flow_gates.h"
#include "app/func_safety_panel.h"
#include "app/metric_histogram.h"
#include "app/retiming_view.h"
#include "app/rf_kit_check.h"
#include "app/scan_dft_view.h"
#include "app/timing_driver.h"
#include "app/verif_manager.h"
#include "app/workspace_live_context.h"
#include "layout/tech.h"

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QLabel>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <cstdio>
#include <filesystem>
#include <fstream>

static int g_fail = 0;
static void check(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++g_fail;
    }
}

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    QTemporaryDir tmp;
    check(tmp.isValid(), "temp dir valid");
    const QString wsPath = tmp.filePath("openvlsi.libs");

    app::Session session(wsPath);
    app::Shell shell(session);

    // 1. Workflow templates & validation
    {
        const auto tpls = session.call("workflow_templates", {});
        check(tpls.ok && tpls.value.toArray().size() >= 3, "workflow_templates returns >= 3 blueprints");

        QJsonObject badWf{
            {"name", "bad_wf"},
            {"policy", "manual_only"},
            {"steps", QJsonArray{
                QJsonObject{{"id", "s1"}, {"kind", "verify"}, {"command", "no_such_command_xyz"}},
                QJsonObject{{"id", "s2"}, {"kind", "verify"}, {"command", "cell_list"}, {"depends_on", QJsonArray{"missing_dep"}}}
            }}
        };
        const auto badRes = session.call("workflow_validate", {{"workflow", badWf}});
        check(badRes.ok && !badRes.value.toObject().value("valid").toBool() &&
                  badRes.value.toObject().value("errors").toArray().size() >= 2,
              "workflow_validate rejects unknown command and unknown dependency");
    }

    // 2. Build a real library + schematic + layout-only PCell + custom workflow run with manual_only auto guard
    {
        const QString reportPath = tmp.filePath("wf_report.json");
        QJsonObject customWf{
            {"name", "unit_manual_wf"},
            {"policy", "manual_only"},
            {"vars", QJsonObject{{"lib", "unit_lib"}, {"cell", "amp_top"}}},
            {"steps", QJsonArray{
                QJsonObject{{"id", "mklib"}, {"kind", "manual"}, {"command", "library_create"},
                            {"arguments", QJsonObject{{"library", "${lib}"}, {"path", "unit_lib.oadb"}}}},
                QJsonObject{{"id", "mkcell"}, {"kind", "manual"}, {"command", "cell_create"},
                            {"arguments", QJsonObject{{"library", "${lib}"}, {"cell", "${cell}"}}},
                            {"depends_on", QJsonArray{"mklib"}}},
                QJsonObject{{"id", "mksch"}, {"kind", "manual"}, {"command", "view_create"},
                            {"arguments", QJsonObject{{"library", "${lib}"}, {"cell", "${cell}"}, {"view", "schematic"}, {"type", "schematic"}}},
                            {"depends_on", QJsonArray{"mkcell"}}},
                QJsonObject{{"id", "mklay"}, {"kind", "manual"}, {"command", "view_create"},
                            {"arguments", QJsonObject{{"library", "${lib}"}, {"cell", "${cell}"}, {"view", "layout"}, {"type", "layout"}}},
                            {"depends_on", QJsonArray{"mkcell"}}},
                QJsonObject{{"id", "auto_skip"}, {"kind", "auto"}, {"command", "cell_list"},
                            {"arguments", QJsonObject{{"library", "${lib}"}}},
                            {"depends_on", QJsonArray{"mksch"}}},
                QJsonObject{{"id", "erc"}, {"kind", "verify"}, {"command", "schematic_check"},
                            {"arguments", QJsonObject{{"library", "${lib}"}, {"cell", "${cell}"}, {"view", "schematic"}}},
                            {"depends_on", QJsonArray{"mksch"}}}
            }}
        };
        const auto val = session.call("workflow_validate", {{"workflow", customWf}});
        check(val.ok && val.value.toObject().value("valid").toBool(), "custom workflow validates cleanly");

        const auto run = session.call("workflow_run", {{"workflow", customWf}, {"reportFile", reportPath}});
        const QJsonObject rep = run.value.toObject();
        check(run.ok && rep.value("ok").toBool() && rep.value("passed").toInt() == 5 &&
                  rep.value("skipped").toInt() == 1 && rep.value("failed").toInt() == 0,
              "workflow_run executes manual/verify steps with ${var} interpolation and skips auto step under manual_only");
        check(QFile::exists(reportPath), "workflow_run writes JSON reportFile");

        // Also add a layout-only PCell cell to verify WorkspaceLiveContext prefers amp_top (sch+lay) and never throws on layout-only cells!
        session.call("cell_create", {{"library", "unit_lib"}, {"cell", "z_ptap_only"}});
        session.call("view_create", {{"library", "unit_lib"}, {"cell", "z_ptap_only"}, {"view", "layout"}, {"type", "layout"}});
        session.call("pin_add", {{"library", "unit_lib"}, {"cell", "amp_top"}, {"view", "schematic"}, {"name", "in"}, {"direction", "input"}, {"x", 0}, {"y", 0}});
        session.call("pin_add", {{"library", "unit_lib"}, {"cell", "amp_top"}, {"view", "schematic"}, {"name", "out"}, {"direction", "output"}, {"x", 200}, {"y", 0}});
        session.call("pin_add", {{"library", "unit_lib"}, {"cell", "amp_top"}, {"view", "schematic"}, {"name", "vdd"}, {"direction", "inputOutput"}, {"x", 100}, {"y", 200}});
        session.call("pin_add", {{"library", "unit_lib"}, {"cell", "amp_top"}, {"view", "schematic"}, {"name", "vss"}, {"direction", "inputOutput"}, {"x", 100}, {"y", -200}});
    }

    // 3. WorkspaceLiveContext snapshot & live panel hydration
    {
        const auto snap = app::captureWorkspaceSnapshot(session, shell);
        check(snap.activeLib == "unit_lib" && snap.activeCell == "amp_top",
              "captureWorkspaceSnapshot prefers design cell with schematic+layout over layout-only PCell");

        app::HierarchyBrowserWidget hb;
        app::hydratePanel(&hb, session, shell);
        check(hb.stateJson().value("totalNodes").toInt() >= 2, "HierarchyBrowserWidget hydrated with real cells");

        // Nothing was built, checked, tested or analyzed in this workspace: no window may say otherwise
        app::RuleDeckPanel rd;
        app::hydratePanel(&rd, session, shell);
        check(rd.stateJson().value("ruleCount").toInt() == 0, "no rules are shown for a library with no process");
        session.workspace().library("unit_lib").setLibraryProp("tech", "\"sg13g2\"");
        app::RuleDeckPanel rules;
        app::hydratePanel(&rules, session, shell);
        const layout::Tech* tech = layout::findTech("sg13g2");
        check(tech && rules.stateJson().value("ruleCount").toInt() == (int)tech->rules.size() && rules.stateJson().value("errorCount").toInt() == 0, "with one, its kit's own rules are, each readable");

        app::PhysVerifyWorkbench pv;
        app::hydratePanel(&pv, session, shell);
        check(pv.stateJson().value("checks").toInt() == 2 && !pv.allClean(), "DRC and LVS that never ran are not clean");

        const auto empty = [&](auto&& w, const char* key, const char* what) {
            app::hydratePanel(&w, session, shell);
            const auto* note = w.template findChild<QLabel*>("nothingYet");
            check(w.stateJson().value(key).toInt() == 0 && note && !note->text().isEmpty(), what);
        };
        empty(app::TimingBudgetWidget(), "blocks", "no timing budgets are made up");
        empty(app::PowerIntegrityPanel(), "rails", "no voltage drops are made up");
        empty(app::EquivGateManagerWidget(), "pairs", "no gates are said to be equal");
        empty(app::FuncSafetyPanel(), "items", "no safety figures are made up");
        empty(app::MetricHistogramWidget(), "total", "no slacks are made up");
        empty(app::TimingDriverWidget(), "totalPaths", "no timing paths are made up");
        empty(app::CornerPerfWidget(), "corners", "no corners are said to pass");
        empty(app::RfKitCheckPanel(), "checks", "no kit is said to pass its checks");
        empty(app::RetimingViewWidget(), "moves", "no registers are said to have moved");
        empty(app::ScanDftViewWidget(), "chains", "no scan chains are made up");
        empty(app::VerifManagerWidget(), "sessions", "nothing is said to have been tested");
        app::FlowGatesWidget gates;
        check(!gates.allPassing(), "no gates at all do not pass");
        empty(gates, "gates", "no flow gates are said to pass");
        check(!gates.stateJson().value("allGatingPass").toBool(), "and the whole does not either");

        app::LintCockpitWidget lc;
        app::hydratePanel(&lc, session, shell);
        check(lc.stateJson().value("totalRules").toInt() >= 4, "LintCockpitWidget hydrated with active rules");

        // What is loaded afterwards is shown, and the note is gone
        app::PowerIntegrityPanel pi;
        app::hydratePanel(&pi, session, shell);
        pi.setRails({{"VDD", 1.0, 60.0, 0.1, 1.0, 0.0}});
        check(pi.findChild<QLabel*>("nothingYet")->isHidden(), "the note goes when there is something to show");

        app::ScriptSearchWidget ss;
        app::hydratePanel(&ss, session, shell);
        check(ss.stateJson().value("totalCommands").toInt() > 100, "ScriptSearchWidget hydrated with full command registry");

        // 5 Row-1 desktop windows hydrated from a real chip run (facts + PDN + scan chains + 2 stages)
        namespace fs = std::filesystem;
        const fs::path runDir = fs::path(tmp.path().toStdString()) / "implementation" / "demo" / "run.1";
        const fs::path resDir = runDir / "results" / "ihp-sg13g2" / "demo" / "base";
        const fs::path fPlace = runDir / "facts" / "v1-place";
        const fs::path fFin = runDir / "facts" / "v1-finish";
        fs::create_directories(runDir / "src");
        fs::create_directories(resDir);
        fs::create_directories(fPlace);
        fs::create_directories(fFin);
        std::ofstream(runDir / "run.json") << R"({"run":"demo/run.1","design":"demo","platform":"ihp-sg13g2","state":"done","stages":[],"clean":true,"clock_period_ns":10.0,"scan_chains":1,"power_grid":{"TopMetal1":{"width_um":2.2,"pitch_um":40.0,"offset_um":5.0}}})";
        std::ofstream(runDir / "src" / "straps.tcl") << "add_global_connection -net {VDD} -pin_pattern {^VDD$} -power\nadd_global_connection -net {VSS} -pin_pattern {^VSS$} -ground\nadd_pdn_stripe -grid stdcell_grid -layer {Metal1} -width {0.44} -pitch {3.78} -followpins\nadd_pdn_stripe -grid stdcell_grid -layer {TopMetal1} -width {2.2} -pitch {40.0} -offset {5.0}\n";
        std::ofstream(resDir / "3_place.odb") << "stub";
        std::ofstream(resDir / "6_final.odb") << "stub";
        const char* factsBody =
            "D\t0\t0\t100\t100\n"
            "C\t10\t10\t90\t90\n"
            "L\tMetal2\tHORIZONTAL\t0.42\n"
            "L\tMetal3\tVERTICAL\t0.42\n"
            "N\tscan_in_0\tSIGNAL\n"
            "N\tn_q0\tSIGNAL\n"
            "N\tscan_out_0\tSIGNAL\n"
            "I\talu/ff0\tsg13g2_sdfrbpq_1\tR0\t15\t15\t25\t25\tsequential\t4\n"
            "I\tmem/ff1\tsg13g2_sdfrbpq_1\tR0\t65\t65\t75\t75\tsequential\t4\n"
            "T\tscan_in_0\t0\tINPUT\t0\t20\n"
            "P\t0\tSCD\t0\tINPUT\t16\t20\n"
            "P\t0\tQ\t1\tOUTPUT\t24\t20\n"
            "P\t1\tSCD\t1\tINPUT\t66\t70\n"
            "P\t1\tQ\t2\tOUTPUT\t74\t70\n"
            "T\tscan_out_0\t2\tOUTPUT\t100\t70\n"
            "END\n";
        const char* setupPlace = R"({"checks":[{"startpoint":"alu/ff0/Q","endpoint":"mem/ff1/D","path_group":"clk","target_clock":"clk","slack":7.5e-9,"data_arrival_time":2.5e-9,"required_time":10.0e-9,"source_path":[{"instance":"alu/ff0","cell":"sg13g2_sdfrbpq_1","pin":"Q","net":"n_q0","x":24e-6,"y":20e-6,"arrival":0.4e-9,"slew":0.05e-9},{"instance":"mem/ff1","cell":"sg13g2_sdfrbpq_1","pin":"D","net":"n_q0","x":66e-6,"y":70e-6,"arrival":2.5e-9,"slew":0.08e-9}]},{"startpoint":"mem/ff1/Q","endpoint":"alu/ff0/D","path_group":"clk","target_clock":"clk","slack":8.2e-9,"data_arrival_time":1.8e-9,"required_time":10.0e-9,"source_path":[{"instance":"mem/ff1","cell":"sg13g2_sdfrbpq_1","pin":"Q","net":"scan_out_0","x":74e-6,"y":70e-6,"arrival":0.3e-9,"slew":0.05e-9},{"instance":"alu/ff0","cell":"sg13g2_sdfrbpq_1","pin":"D","net":"scan_out_0","x":16e-6,"y":20e-6,"arrival":1.8e-9,"slew":0.07e-9}]}]})";
        const char* setupFin = R"({"checks":[{"startpoint":"alu/ff0/Q","endpoint":"mem/ff1/D","path_group":"clk","target_clock":"clk","slack":7.0e-9,"data_arrival_time":3.0e-9,"required_time":10.0e-9,"source_path":[{"instance":"alu/ff0","cell":"sg13g2_sdfrbpq_1","pin":"Q","net":"n_q0","x":24e-6,"y":20e-6,"arrival":0.45e-9,"slew":0.05e-9},{"instance":"mem/ff1","cell":"sg13g2_sdfrbpq_1","pin":"D","net":"n_q0","x":66e-6,"y":70e-6,"arrival":3.0e-9,"slew":0.09e-9}]},{"startpoint":"mem/ff1/Q","endpoint":"alu/ff0/D","path_group":"clk","target_clock":"clk","slack":8.0e-9,"data_arrival_time":2.0e-9,"required_time":10.0e-9,"source_path":[{"instance":"mem/ff1","cell":"sg13g2_sdfrbpq_1","pin":"Q","net":"scan_out_0","x":74e-6,"y":70e-6,"arrival":0.35e-9,"slew":0.05e-9},{"instance":"alu/ff0","cell":"sg13g2_sdfrbpq_1","pin":"D","net":"scan_out_0","x":16e-6,"y":20e-6,"arrival":2.0e-9,"slew":0.07e-9}]}]})";
        for (const auto& fd : {fPlace, fFin}) {
            std::ofstream(fd / "facts.tsv") << factsBody;
            std::ofstream(fd / "power.json") << "[]";
            std::ofstream(fd / "hold.json") << R"({"checks":[]})";
            // Ensure facts.tsv timestamp is strictly newer than stub .odb so look() reads cached facts without launching OpenROAD
            fs::last_write_time(fd / "facts.tsv", fs::file_time_type::clock::now() + std::chrono::seconds(10));
        }
        std::ofstream(fPlace / "setup.json") << setupPlace;
        std::ofstream(fFin / "setup.json") << setupFin;

        app::ScanDftViewWidget scanW;
        app::hydratePanel(&scanW, session, shell);
        check(scanW.stateJson().value("chains").toInt() == 1 && scanW.totalFlops() == 2, "ScanDftViewWidget hydrated real scan chain from run facts");
        check(!scanW.findChild<QLabel*>("nothingYet"), "ScanDftViewWidget has no nothingYet banner when hydrated");

        app::PgPatternDiagramWidget pgW;
        app::hydratePanel(&pgW, session, shell);
        check(pgW.stateJson().value("stripes").toArray().size() >= 4, "PgPatternDiagramWidget hydrated real PDN stripes from run");
        check(!pgW.findChild<QLabel*>("nothingYet"), "PgPatternDiagramWidget has no nothingYet banner when hydrated");

        app::ChannelCongestionWidget ccW;
        app::hydratePanel(&ccW, session, shell);
        check(ccW.stateJson().value("blocks").toArray().size() == 2 && ccW.summary().hpwlUm > 50.0, "ChannelCongestionWidget hydrated real module blocks and HPWL");
        check(!ccW.findChild<QLabel*>("nothingYet"), "ChannelCongestionWidget has no nothingYet banner when hydrated");

        app::TimingBudgetWidget tbW;
        app::hydratePanel(&tbW, session, shell);
        check(tbW.stateJson().value("blocks").toInt() == 2 && tbW.overBudgetCount() == 0, "TimingBudgetWidget hydrated real module timing budgets");
        check(!tbW.findChild<QLabel*>("nothingYet"), "TimingBudgetWidget has no nothingYet banner when hydrated");

        app::PathCompareWidget pcW;
        app::hydratePanel(&pcW, session, shell);
        check(pcW.stateJson().value("stages").toInt() == 2 && std::abs(pcW.slackDeltaNs() - (-0.5)) < 1e-6, "PathCompareWidget hydrated real place vs finish path delta (-0.5 ns)");
        check(!pcW.findChild<QLabel*>("nothingYet"), "PathCompareWidget has no nothingYet banner when hydrated");
    }

    std::printf("%s (%d failure%s)\n", g_fail ? "FAILED" : "OK", g_fail, g_fail == 1 ? "" : "s");
    return g_fail ? 1 : 0;
}
