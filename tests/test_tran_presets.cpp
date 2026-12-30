#include "app/tran_presets.h"
#include "app/theme.h"

#include <QApplication>
#include <cmath>
#include <iostream>

int main(int argc, char** argv) {
    QApplication qapp(argc, argv);
    app::Theme::apply(qapp, app::Theme::Mode::Dark);
    int pass = 0, fail = 0;
    auto check = [&](bool ok, const char* msg) {
        if (ok) ++pass;
        else { ++fail; std::cerr << "FAIL: " << msg << "\n"; }
    };

    app::TranPresetWidget w;
    w.applyPreset(app::TranAccuracyPreset::Liberal);
    check(std::fabs(w.config().reltol - 1e-2) < 1e-9, "liberal reltol == 1e-2");
    check(w.optionsPreview().contains("allglobal"), "liberal relref allglobal");

    w.applyPreset(app::TranAccuracyPreset::Conservative);
    check(std::fabs(w.config().reltol - 1e-4) < 1e-9, "conservative reltol == 1e-4");
    check(w.config().method == "gear", "conservative method gear");
    check(w.tranPreview().contains(".tran "), "tran card emitted");

    QString err;
    app::TranPresetConfig rt;
    check(app::TranPresetConfig::fromJson(w.config().toJson(), &rt, &err), "JSON round-trip valid");
    check(rt.maxIterations == 10 && rt.method == "gear", "JSON round-trip fields match");

    auto bad = w.config();
    bad.reltol = 0.0;
    check(!bad.validate(&err), "zero reltol rejected");
    bad = w.config();
    bad.stop_s = bad.outputStart_s;
    check(!bad.validate(&err), "stop <= outputStart rejected");

    QJsonObject badJson{{"schemaVersion", 42}};
    check(!app::TranPresetConfig::fromJson(badJson, &rt, &err), "bad schemaVersion rejected");
    check(w.stateJson().value("valid").toBool(), "stateJson valid");

    std::cout << "PASS=" << pass << " FAIL=" << fail << "\n";
    return fail == 0 ? 0 : 1;
}
