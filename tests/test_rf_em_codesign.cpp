#include "app/rf_em_codesign.h"

#include <QApplication>
#include <QFile>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <cmath>
#include <cstdio>

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    int fails = 0;
    auto check = [&](bool ok, const char* msg) { if (!ok) { std::fprintf(stderr, "FAIL: %s\n", msg); ++fails; } };
    app::RfEmCodesignWidget w;
    w.setParams("ind.s2p", 1.0, 28.0, 2);
    check(w.stateJson().value("valid").toBool(), "valid range accepted");
    w.setParams("ind.s2p", 30.0, 10.0, 2);
    check(!w.stateJson().value("valid").toBool(), "inverted range rejected");
    QTemporaryFile tf("XXXXXX.s2p");
    if (tf.open()) {
        // Non-reciprocal 2-port: Touchstone order is freq S11 S21 S12 S22
        // S11=-20 dB (0.1), S21=+10 dB (3.162), S12=-30 dB (0.0316), S22=-15 dB
        tf.write("! sample non-reciprocal 2-port\n# GHz S DB R 50\n"
                 "1.0 -20 0 10 0 -30 0 -15 0\n"
                 "10.0 -15 10 6 -90 -25 -90 -20 0\n");
        tf.flush();
        check(w.loadTouchstone(tf.fileName()), "valid Touchstone .s2p loaded");
        const auto ts = app::parseTouchstoneFile(tf.fileName());
        check(ts.valid && ts.sMatrixFirst.size() == 2 &&
                  std::abs(std::abs(ts.sMatrixFirst[1][0]) - std::pow(10.0, 10.0 / 20.0)) < 1e-6 &&
                  std::abs(std::abs(ts.sMatrixFirst[0][1]) - std::pow(10.0, -30.0 / 20.0)) < 1e-6,
              "Touchstone .s2p maps S21->[1][0] and S12->[0][1] per Touchstone spec");
        const auto st = w.stateJson();
        check(st.value("touchstoneLoaded").toBool() && st.value("freqPoints").toInt() == 2 &&
                  st.value("ports").toInt() == 2,
              "Touchstone metadata populated");
    } else {
        check(false, "failed to create temp .s2p");
    }
    QTemporaryDir dir;
    const QString pc = dir.filePath("palace.json");
    check(w.exportPalaceConfigJson(pc, "ind.msh", 2), "exportPalaceConfigJson writes Palace config");
    QFile pf(pc);
    const QString ptxt = pf.open(QIODevice::ReadOnly | QIODevice::Text) ? QString::fromUtf8(pf.readAll()) : QString();
    check(ptxt.contains("\"Domains\"") && ptxt.contains("\"Materials\"") &&
              ptxt.contains("\"PEC\"") && ptxt.contains("\"LumpedPort\"") &&
              ptxt.contains("\"Excitation\"") && ptxt.contains("\"Linear\""),
          "Palace Driven JSON contains required Domains/Materials/PEC/LumpedPort/Excitation/Linear blocks");
    QString pout;
    // Fails closed if palace binary is absent on PATH.
    check(!w.runPalace(dir.filePath("missing.json"), &pout), "runPalace fails closed");

    if (fails == 0) std::puts("PASS: test_rf_em_codesign");
    return fails ? 1 : 0;
}
