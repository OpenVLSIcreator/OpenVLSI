#include "app/rf_kit_check.h"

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
    app::RfKitCheckPanel p;
    p.evaluate({"custom_rf", {"hbt", "mim"}, {"hbt"}, 120.0, 0.1, 0.05});
    check(p.failureCount() == 2, "flags missing mim and low via density");
    p.evaluate({"custom_rf", {"hbt", "mim"}, {"hbt", "mim"}, 120.0, 0.1, 0.2});
    check(p.failureCount() == 0, "passes when kit satisfies all rules");

    QTemporaryDir dir;
    const QString sp = dir.filePath("kit.sp");
    const QString jp = dir.filePath("kit.json");
    {
        QFile f(sp);
        check(f.open(QIODevice::WriteOnly | QIODevice::Text), "create temp SPICE");
        f.write(".model hbt NPN\n.subckt mim p n\n.ends\n");
    }
    app::RfKitSpec spec{"temp_kit", {"hbt", "mim"}, {}, 90.0, 0.1, 0.15};
    check(p.loadAvailableDevicesFromSpice(sp, &spec), "loads models from SPICE");
    p.evaluate(spec);
    check(p.failureCount() == 0, "SPICE-discovered models satisfy kit");
    {
        QFile f(jp);
        check(f.open(QIODevice::WriteOnly | QIODevice::Text), "create temp kit json");
        f.write("{\"kitName\":\"rf1\",\"requiredDevices\":[\"ind\"],\"availableDevices\":[\"ind\"],\"maxFreqGhz\":60,\"minViaDensity\":0.1,\"actualViaDensity\":0.2}");
    }
    check(p.loadKitJson(jp) && p.failureCount() == 0, "loadKitJson evaluates kit");
    check(!p.loadKitJson(dir.filePath("missing.json")), "loadKitJson fails closed");

    if (fails == 0) std::puts("PASS: test_rf_kit_check");
    return fails ? 1 : 0;
}
