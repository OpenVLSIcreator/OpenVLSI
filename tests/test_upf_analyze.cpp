#include "app/upf_analyze.h"

#include <QApplication>
#include <cstdio>

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    int fails = 0;
    auto check = [&](bool ok, const char* msg) {
        if (!ok) {
            std::fprintf(stderr, "FAIL: %s\n", msg);
            ++fails;
        }
    };

    const auto missLs = app::analyzeLowPowerPath(app::UpfAnalysisKind::LevelShifter, "u1/Q", "u2/D", "n_cross",
                                                 "PD_LOW", "PD_HIGH", false, true);
    check(!missLs.clean, "flags missing level shifter across domains");
    check(missLs.highlightedObjects.size() == 3, "highlights from, net, and to");

    const auto okLs = app::analyzeLowPowerPath(app::UpfAnalysisKind::LevelShifter, "u1/Q", "u2/D", "n_cross",
                                               "PD_LOW", "PD_HIGH", true, true);
    check(okLs.clean, "passes when level shifter present");

    const auto badAo = app::analyzeLowPowerPath(app::UpfAnalysisKind::AlwaysOn, "u_aon/Q", "u_top/D", "n_aon",
                                                "PD_AON", "PD_AON", true, false);
    check(!badAo.clean, "flags always-on path through switchable domain");

    app::UpfAnalyzeWidget w;
    w.setCandidates({"u1/Q", "u2/D"}, {"n_cross"});
    w.setSelection(app::UpfAnalysisKind::LevelShifter, "u1/Q", "u2/D", "n_cross");
    const auto rep = w.runAnalysis("PD_LOW", "PD_HIGH", false, true);
    check(!rep.clean, "widget runAnalysis emits violation");
    check(w.stateJson().value("kind").toString() == "level_shifter", "stateJson serializes kind");

    app::PowerIntentModel pm;
    pm.domains.append({"PD_A", "VDD_A", "VSS", {"u0"}, false, "0", false});
    pm.domains.append({"PD_B", "VDD_B", "VSS", {"u1"}, false, "0", false});
    pm.domains.append({"PD_ISO", "VDD_B", "VSS", {"u2"}, true, "0", false});
    check(!w.analyzeModelPath(pm, "PD_A", "PD_B", "n_ab").clean, "missing isolation flagged from model");
    check(w.analyzeModelPath(pm, "PD_A", "PD_ISO", "n_ai").clean, "isolation in dst passes from model");
    check(!w.analyzeModelPath(pm, "PD_A", "PD_MISSING", "n_x").clean, "missing domain fails closed");

    if (fails == 0) std::puts("PASS: test_upf_analyze");
    return fails ? 1 : 0;
}
