#include "app/func_safety_panel.h"

#include <QApplication>
#include <QTemporaryDir>
#include <cmath>
#include <cstdio>

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    int fails = 0;
    auto check = [&](bool ok, const char* msg) { if (!ok) { std::fprintf(stderr, "FAIL: %s\n", msg); ++fails; } };
    app::FuncSafetyPanel w;
    w.setItems({{"S1", "fmeda", 95.0, 90.0}, {"S2", "fault_campaign", 82.0, 90.0}});
    check(w.failingCount() == 1, "flags S2 below target");

    const auto fm = app::FuncSafetyPanel::computeFmeda(100.0, 1.0, 0.0, 0.99);
    check(std::abs(fm.spfmPct - 99.0) < 1e-6 && std::abs(fm.lfmPct - 99.0) < 1e-6 && std::abs(fm.pmhfFit - 1.99) < 1e-6,
          "ISO 26262 FMEDA SPFM/LFM/PMHF");
    QTemporaryDir dir;
    const QString csv = dir.filePath("fmeda.csv");
    check(w.exportCsv(csv), "exportCsv writes file");
    app::FuncSafetyPanel w2;
    check(w2.loadFile(csv) && w2.failingCount() == 1 && w2.stateJson().value("items").toInt() == 2, "loadFile round-trips CSV");
    check(!w2.loadFile(dir.filePath("missing.csv")), "loadFile fails closed");

    if (fails == 0) std::puts("PASS: test_func_safety_panel");
    return fails ? 1 : 0;
}
