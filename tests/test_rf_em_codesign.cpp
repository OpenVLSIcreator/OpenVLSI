#include "app/rf_em_codesign.h"

#include <QApplication>
#include <QFile>
#include <QTemporaryDir>
#include <QTemporaryFile>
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
        tf.write("! sample 2-port\n# GHz S DB R 50\n"
                 "1.0 -20 0 -1 -45 -1 -45 -20 0\n"
                 "10.0 -15 10 -2 -90 -2 -90 -15 10\n");
        tf.flush();
        check(w.loadTouchstone(tf.fileName()), "valid Touchstone .s2p loaded");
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
    check(pf.open(QIODevice::ReadOnly | QIODevice::Text) && QString::fromUtf8(pf.readAll()).contains("\"LumpedPort\""), "Palace JSON has LumpedPort");
    QString pout;
    // Fails closed if palace binary is absent on PATH.
    check(!w.runPalace(dir.filePath("missing.json"), &pout), "runPalace fails closed");

    if (fails == 0) std::puts("PASS: test_rf_em_codesign");
    return fails ? 1 : 0;
}
