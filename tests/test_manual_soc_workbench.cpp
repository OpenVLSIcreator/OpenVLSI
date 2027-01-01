#include "app/manual_soc_workbench.h"
#include "oadb/oadb.h"

#include <QApplication>
#include <QTemporaryDir>
#include <cstdio>

static int gFails = 0;
static void check(bool ok, const char* msg) {
    std::printf("  [%s] %s\n", ok ? "PASS" : "FAIL", msg);
    if (!ok) ++gFails;
}

int main(int argc, char** argv) {
    QApplication app(argc, argv);

    // 1. Default Manual-Only policy locks OpenROAD & auto-PnR OFF while loading clean 8-block M1-class die
    app::ManualSocWorkbenchWidget w(nullptr);
    const auto st0 = w.stateJson();
    check(st0["policy"].toString() == "manual_only" &&
              !st0["autoPlaceAllowed"].toBool() && !st0["autoRouteAllowed"].toBool() &&
              st0["blockCount"].toInt() == 8 && st0["liveDrcCount"].toInt() == 0,
          "Manual-Only mode locks auto-PnR OFF and initializes clean 0-DRC 8-block M1 SoC floorplan");

    // 2. Hybrid mode allows selective per-stage opt-in while Verification stages stay Verification-Only
    w.setPolicy(app::SocFlowPolicy::HybridPerStage);
    w.setStageManual("layout", false);
    w.setStageManual("drc_lvs", false);
    check(w.automationAllowed("layout") && !w.automationAllowed("floorplan") && !w.automationAllowed("drc_lvs"),
          "Hybrid mode allows per-stage opt-in while keeping verification stages strictly Verification-Only");
    w.setPolicy(app::SocFlowPolicy::ManualOnly);
    check(!w.automationAllowed("layout") && !w.automationAllowed("floorplan"),
          "Returning to Manual-Only immediately re-locks all PnR automation");

    // 3. Real-time Local DRC engine detects macro overlap, missing analog guard ring, and same-layer wire short
    auto ds = app::buildDefaultManualSocFloorplan();
    check(ds.drcIssues.empty() && ds.totalHpwlMm > 1.0 && ds.macroUtilPct > 40.0,
          "Clean starter floorplan has 0 live DRC violations, valid HPWL, and realistic macro utilization");
    auto away = ds;
    away.blocks[5].yUm += 200;
    app::recomputeManualSocMetricsAndDrc(away);
    check(ds.routedNets == 3 && away.routedNets == 2, "A block moved away from its wire is joined no more");
    // Induce macro overlap + remove analog guard ring + add crossing short on M3
    ds.blocks[0].xUm = ds.blocks[1].xUm + 10.0;
    ds.blocks[5].hasGuardRing = false;
    ds.wires.push_back({"bad_short_net", "M3", 30, 6.0, 1, false, {{300, 600}, {340, 600}}, {}});
    app::recomputeManualSocMetricsAndDrc(ds);
    bool sawOverlap = false, sawGuard = false, sawShort = false;
    for (const auto& h : ds.drcIssues) {
        if (h.rule == "FP.MACRO.OVERLAP") sawOverlap = true;
        if (h.rule == "AMS.GUARD.RING") sawGuard = true;
        if (h.rule == "MET.SHORT.SPACE") sawShort = true;
    }
    check(sawOverlap && sawGuard && sawShort,
          "Real-time DRC detects macro overlap, missing analog guard ring, and same-layer wire short");

    // 4. Workspace SoC Hierarchy Scaffolding + Direct Canvas-to-OADB Commit
    QTemporaryDir td;
    oadb::Workspace ws = oadb::Workspace::load(td.filePath("manual_soc.libs").toStdString());
    QString summary;
    check(app::scaffoldManualSocHierarchy(ws, "my_hand_soc", {"serdes_phy"}, &summary),
          "Scaffolds full-custom manual SoC hierarchy in workspace");
    const auto blocks = app::inspectWorkspaceSocBlocks(ws, "my_hand_soc");
    check(blocks.size() == 10, "Inspects all 10 manual SoC cells (9 starter + 1 custom serdes_phy)");

    int shapesWritten = 0;
    const auto cleanDs = app::buildDefaultManualSocFloorplan();
    check(app::commitManualSocToWorkspace(ws, "my_hand_soc", "soc_top", cleanDs, &shapesWritten, &summary) &&
              shapesWritten >= 35,
          "Commits hand-built macros, guard rings, power ring, multi-bit buses, vias, and pins into real OADB layout");

    // 5. A turned block lies where the plan shows it
    auto turned = cleanDs;
    turned.blocks = {cleanDs.blocks[7]};
    turned.wires.clear();
    for (const int deg : {0, 90, 180, 270}) {
        turned.blocks[0].rotDeg = deg;
        app::commitManualSocToWorkspace(ws, "turned_soc", "soc_top", turned, nullptr, nullptr);
        const auto want = app::blockFootprint(turned.blocks[0]);
        const auto& lib = ws.library("turned_soc");
        const auto at = lib.layoutInstances("soc_top", "layout").at(0);
        const double a = at.angle * 3.14159265358979 / 180, w = turned.blocks[0].wUm, h = turned.blocks[0].hUm;
        double x0 = 1e9, y0 = 1e9, x1 = -1e9, y1 = -1e9;
        for (const auto& [x, y] : {std::pair{0.0, 0.0}, {w, 0.0}, {w, h}, {0.0, h}}) {
            const double X = at.at.x * 1e-3 + x * std::cos(a) - y * std::sin(a), Y = at.at.y * 1e-3 + x * std::sin(a) + y * std::cos(a);
            x0 = std::min(x0, X), x1 = std::max(x1, X), y0 = std::min(y0, Y), y1 = std::max(y1, Y);
        }
        check(std::abs(x0 - want.left()) + std::abs(y0 - want.top()) + std::abs(x1 - want.right()) + std::abs(y1 - want.bottom()) < 0.01, qPrintable(QString("A block turned by %1 lies where the plan shows it").arg(deg)));
    }

    if (gFails == 0) std::puts("PASS: test_manual_soc_workbench");
    return gFails ? 1 : 0;
}
