#include "app/lp_opt_form.h"

#include <QApplication>
#include <QFile>
#include <QTemporaryDir>
#include <cstdio>

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    int fails = 0;
    auto check = [&](bool ok, const char* msg) { if (!ok) { std::fprintf(stderr, "FAIL: %s\n", msg); ++fails; } };
    app::LowPowerOptForm w;
    w.setOptions("latch_free", 3, false);
    const auto st = w.stateJson();
    check(st.value("style").toString() == "latch_free" && st.value("stages").toInt() == 3 && !st.value("integratedCell").toBool(), "options round-trip");

    QTemporaryDir dir;
    const QString cfgPath = dir.filePath("lp.json");
    const QString tclPath = dir.filePath("lp.tcl");
    check(w.saveConfigJson(cfgPath), "saveConfigJson writes JSON");
    app::LowPowerOptForm w2;
    check(w2.loadConfigJson(cfgPath), "loadConfigJson loads JSON");
    check(w2.stateJson().value("style").toString() == "latch_free" && w2.stateJson().value("stages").toInt() == 3, "reloaded options match");
    check(!w2.loadConfigJson(dir.filePath("missing.json")), "loadConfigJson fails closed");
    check(w2.exportOpenRoadTcl(tclPath, "ICG_*"), "exportOpenRoadTcl writes Tcl");
    QFile f(tclPath);
    check(f.open(QIODevice::ReadOnly | QIODevice::Text), "open exported Tcl");
    const QString tcl = QString::fromUtf8(f.readAll());
    check(tcl.contains("set LP_CG_STYLE {latch_free}") && tcl.contains("set LP_ICG_PATTERN {ICG_*}"), "Tcl contains expected LP vars");

    if (fails == 0) std::puts("PASS: test_lp_opt_form");
    return fails ? 1 : 0;
}
