#include "app/verif_manager.h"

#include <QStandardPaths>
#include <QApplication>
#include <QTemporaryDir>
#include <cmath>
#include <cstdio>

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    int fails = 0;
    auto check = [&](bool ok, const char* msg) { if (!ok) { std::fprintf(stderr, "FAIL: %s\n", msg); ++fails; } };
    app::VerifManagerWidget w;
    w.setSessions({{"nightly", 9, 1, "done"}, {"smoke", 10, 0, "done"}});
    check(std::abs(w.overallPassPct() - 95.0) < 1e-6, "pass rate 95%");

    QTemporaryDir dir;
    const QString plan = dir.filePath("plan.json");
    check(w.savePlanJson(plan), "savePlanJson writes plan");
    app::VerifManagerWidget w2;
    check(w2.loadPlanJson(plan) && std::abs(w2.overallPassPct() - 95.0) < 1e-6, "loadPlanJson round-trips");
    check(!w2.loadPlanJson(dir.filePath("missing.json")), "loadPlanJson fails closed");
    check(w2.runSession("echo_smoke", QStandardPaths::findExecutable("sh"), {"-c", "echo '3 tests passed'"}), "runSession executes live process");
    check(w2.stateJson().value("sessions").toInt() == 3, "runSession appended session");
    check(!w2.runSession("bad", "/no/such/program_xyz", {}), "runSession fails closed on missing executable");

    if (fails == 0) std::puts("PASS: test_verif_manager");
    return fails ? 1 : 0;
}
