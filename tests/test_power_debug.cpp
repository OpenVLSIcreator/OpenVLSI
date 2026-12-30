#include "app/power_debug.h"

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
    app::PowerIntentModel m;
    m.domains.append({"PD_CORE", "VDD", "VSS", {"u0"}, false, "0", false});
    m.pst.append({"RUN", {{"VDD", "on_1v2"}}, true});
    app::PowerDebugWidget w;
    w.setModel(m);
    check(w.sourceText().contains("create_power_domain PD_CORE"), "source pane displays exported UPF");
    check(w.stateJson().value("states").toInt() == 1, "stateJson reports 1 PST state");

    QTemporaryDir dir;
    const QString upfPath = dir.filePath("intent.upf");
    {
        QFile f(upfPath);
        check(f.open(QIODevice::WriteOnly | QIODevice::Text), "create temp UPF");
        f.write("# IEEE 1801 test\n"
                "create_power_domain PD_TOP\n"
                "set_domain_supply_net PD_TOP -primary_power_net VDD_TOP -primary_ground_net VSS\n"
                "create_power_domain PD_SW\n"
                "set_domain_supply_net PD_SW -primary_power_net VDD_SW -primary_ground_net VSS\n"
                "set_isolation iso_sw -domain PD_SW -isolation_power_net VDD_TOP\n"
                "set_retention ret_sw -domain PD_SW -retention_power_net VDD_TOP\n");
    }
    check(w.loadUpfFile(upfPath), "loadUpfFile parses real UPF");
    check(w.sourceText().contains("set_isolation iso_sw"), "source pane shows loaded UPF text");
    check(w.stateJson().value("domains").toInt() == 2, "stateJson reports 2 parsed domains");
    check(!w.loadUpfFile(dir.filePath("missing.upf")), "loadUpfFile fails closed on missing file");

    if (fails == 0) std::puts("PASS: test_power_debug");
    return fails ? 1 : 0;
}
