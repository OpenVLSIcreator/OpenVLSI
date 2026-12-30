#include "app/design_assistant.h"

#include <QApplication>
#include <QTemporaryDir>
#include <cstdio>

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    int fails = 0;
    auto check = [&](bool ok, const char* msg) {
        if (!ok) { std::fprintf(stderr, "FAIL: %s\n", msg); ++fails; }
    };

    app::DesignAssistantWidget w;
    w.setSteps({
        {"rtl", "Load RTL", "rtl_design_set", "Register Verilog sources", false},
        {"sdc", "Constraints", "ui_constraint_table", "Review SDC clocks", false},
    });
    check(w.completedCount() == 0 && w.totalCount() == 2, "initial 0/2");
    check(w.markDone("rtl", true), "markDone returns true");
    check(!w.markDone("missing", true), "markDone fails closed on unknown id");
    check(w.completedCount() == 1, "completed count updated");
    QString launchedCmd;
    QObject::connect(&w, &app::DesignAssistantWidget::stepLaunched, [&](const QString&, const QString& cmd) { launchedCmd = cmd; });
    w.launchStep("sdc");
    check(launchedCmd == "ui_constraint_table", "launchStep emits command");

    QTemporaryDir dir;
    const QString jp = dir.filePath("checklist.json");
    check(w.saveChecklistJson(jp), "saveChecklistJson writes JSON");
    app::DesignAssistantWidget w2;
    check(w2.loadChecklistJson(jp) && w2.completedCount() == 1 && w2.totalCount() == 2, "loadChecklistJson round-trips");
    check(!w2.loadChecklistJson(dir.filePath("missing.json")), "fails closed on missing JSON");

    if (fails == 0) std::puts("PASS: test_design_assistant");
    return fails ? 1 : 0;
}
