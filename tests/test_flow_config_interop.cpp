#include "app/flow_config_interop.h"

#include <QApplication>
#include <QFile>
#include <QTemporaryDir>
#include <cstdio>

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    int fails = 0;
    auto check = [&](bool ok, const char* msg) {
        if (!ok) { std::fprintf(stderr, "FAIL: %s\n", msg); ++fails; }
    };
    app::FlowConfigInterop cfg{"demo", "demo_top", "user_pdk", "tech.lef", {"cells.lef"}, {"typ.lib"}, 5.0};
    app::FlowConfigInterop back;
    QString err;
    check(app::FlowConfigInterop::fromJson(cfg.toJson(), &back, &err), "round-trip valid config");
    check(back.pdkName == "user_pdk" && back.clockPeriodNs == 5.0, "fields preserved");
    QJsonObject bad = cfg.toJson();
    bad.insert("clockPeriodNs", -1.0);
    check(!app::FlowConfigInterop::fromJson(bad, &back, &err), "rejects negative clock period");

    QTemporaryDir dir;
    const QString jsonPath = dir.filePath("flow.json");
    const QString tclPath = dir.filePath("vars.tcl");
    app::FlowConfigPanel panel;
    panel.setConfig(cfg);
    check(panel.saveConfigJson(jsonPath), "saveConfigJson writes file");
    app::FlowConfigPanel loaded;
    check(loaded.loadConfigJson(jsonPath, &err), "loadConfigJson reads back file");
    check(loaded.stateJson().value("pdkName").toString() == "user_pdk", "loaded config matches pdkName");
    check(!loaded.loadConfigJson(dir.filePath("missing.json"), &err), "loadConfigJson fails closed on missing file");
    check(loaded.exportOpenRoadVars(tclPath), "exportOpenRoadVars writes Tcl");
    QFile tf(tclPath);
    check(tf.open(QIODevice::ReadOnly | QIODevice::Text), "open exported Tcl");
    const QString tcl = QString::fromUtf8(tf.readAll());
    check(tcl.contains("set TOP_MODULE {demo_top}") && tcl.contains("set CLOCK_PERIOD_NS 5"), "Tcl exports expected vars");

    if (fails == 0) std::puts("PASS: test_flow_config_interop");
    return fails ? 1 : 0;
}
