#include "app/testbench_summary.h"

#include <QApplication>
#include <QTableWidget>
#include <iostream>

int main(int argc, char** argv) {
    QApplication qapp(argc, argv);
    int pass = 0, fail = 0;
    auto check = [&](bool ok, const char* msg) {
        if (ok) ++pass;
        else { ++fail; std::cerr << "FAIL: " << msg << "\n"; }
    };

    app::TestbenchConfig cfg;
    cfg.library = "analog";
    cfg.cell = "ota";
    cfg.view = "tb";
    cfg.temperatureC = 85.0;
    cfg.plotMode = "append";
    cfg.analyses.append({"ac", "dec 20 1 1g", true});
    cfg.analyses.append({"tran", "1n 100n", false});
    cfg.variables.append(app::TbVariableRow{"vdd", "1.2"});
    cfg.outputs.append({"gain", "dB20(VF(out))", "42 dB", true, true, false});

    QString err;
    app::TestbenchSummaryWidget w;
    check(w.setConfig(cfg, &err), "setConfig valid");
    check(w.analysesTable()->rowCount() == 2, "2 analyses rows");
    check(w.variablesTable()->rowCount() == 1, "1 variable row");
    check(w.outputsTable()->rowCount() == 1, "1 output row");

    w.outputsTable()->item(0, 4)->setCheckState(Qt::Unchecked);
    qapp.processEvents();
    check(!w.config().outputs.first().plot, "plot toggle updates config");

    const QString deck = w.config().toSpiceDeckFragment(&err);
    check(deck.contains(".ac dec 20 1 1g") && !deck.contains(".tran "), "enabled/disabled analyses reflected in deck");
    check(deck.contains(".param vdd=1.2") && deck.contains(".temp 85"), "params and temp emitted");

    app::TestbenchConfig rt;
    check(app::TestbenchConfig::fromJson(w.config().toJson(), &rt, &err), "JSON round-trip valid");
    check(rt.plotMode == "append" && !rt.outputs.first().plot, "JSON round-trip preserved");

    auto bad = cfg;
    bad.temperatureC = -999.0;
    check(!bad.validate(&err), "absurd temperature rejected");

    std::cout << "PASS=" << pass << " FAIL=" << fail << "\n";
    return fail == 0 ? 0 : 1;
}
