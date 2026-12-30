#include "app/visual_modes.h"

#include <QApplication>
#include <QTemporaryDir>
#include <cstdio>

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    int fails = 0;
    auto check = [&](bool ok, const char* msg) {
        if (!ok) { std::fprintf(stderr, "FAIL: %s\n", msg); ++fails; }
    };

    app::VisualModesPanel p;
    app::VisualModeKind m;
    check(app::parseVisualMode("cell_slack", &m) && m == app::VisualModeKind::CellSlack, "parses cell_slack");
    check(!app::parseVisualMode("invalid_mode", &m), "rejects invalid mode");
    p.setMode(app::VisualModeKind::ClockTree);
    check(p.mode() == app::VisualModeKind::ClockTree, "mode updated");
    check(app::visualModeLegend(p.mode()).size() == 3, "clock_tree legend has 3 entries");

    QTemporaryDir dir;
    const QString jp = dir.filePath("mode.json");
    check(p.saveModeJson(jp), "saveModeJson writes JSON");
    app::VisualModesPanel p2;
    check(p2.loadModeJson(jp) && p2.mode() == app::VisualModeKind::ClockTree, "loadModeJson round-trips");
    check(!p2.loadModeJson(dir.filePath("missing.json")), "fails closed on missing JSON");

    if (fails == 0) std::puts("PASS: test_visual_modes");
    return fails ? 1 : 0;
}
