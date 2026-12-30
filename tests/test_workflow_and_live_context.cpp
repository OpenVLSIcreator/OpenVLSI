#include "app/eco_buffer.h"
#include "app/flylines_panel.h"
#include "app/hierarchy_browser.h"
#include "app/lint_cockpit.h"
#include "app/phys_verify_wb.h"
#include "app/power_integrity_panel.h"
#include "app/rule_deck_panel.h"
#include "app/script_search.h"
#include "app/session.h"
#include "app/shell.h"
#include "app/timing_budget.h"
#include "app/workspace_live_context.h"

#include <QApplication>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <cstdio>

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

        app::RuleDeckPanel rd;
        app::hydratePanel(&rd, session, shell);
        check(rd.stateJson().value("ruleCount").toInt() > 0, "RuleDeckPanel hydrated with active process rules");

        app::PhysVerifyWorkbench pv;
        app::hydratePanel(&pv, session, shell);
        check(pv.stateJson().value("checks").toInt() >= 2, "PhysVerifyWorkbench hydrated with signoff rows");

        app::TimingBudgetWidget tb;
        app::hydratePanel(&tb, session, shell);
        check(tb.stateJson().value("blocks").toInt() >= 2, "TimingBudgetWidget hydrated safely with layout-only PCell present");

        app::PowerIntegrityPanel pi;
        app::hydratePanel(&pi, session, shell);
        check(pi.stateJson().value("rails").toInt() >= 2, "PowerIntegrityPanel hydrated with power rails");

        app::LintCockpitWidget lc;
        app::hydratePanel(&lc, session, shell);
        check(lc.stateJson().value("totalRules").toInt() >= 4, "LintCockpitWidget hydrated with active rules");

        app::EcoBufferWidget eb;
        app::hydratePanel(&eb, session, shell);
        check(!eb.stateJson().value("cell").toString().isEmpty(), "EcoBufferWidget hydrated with validated buffer cell");

        app::ScriptSearchWidget ss;
        app::hydratePanel(&ss, session, shell);
        check(ss.stateJson().value("totalCommands").toInt() > 100, "ScriptSearchWidget hydrated with full command registry");
    }

    std::printf("%s (%d failure%s)\n", g_fail ? "FAILED" : "OK", g_fail, g_fail == 1 ? "" : "s");
    return g_fail ? 1 : 0;
}
