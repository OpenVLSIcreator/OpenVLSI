#include "app/sim_launcher.h"

#include <QApplication>
#include <QDir>
#include <QTemporaryDir>
#include <cstdio>

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    int fails = 0;
    auto check = [&](bool ok, const char* msg) {
        if (!ok) {
            std::fprintf(stderr, "FAIL: %s\n", msg);
            ++fails;
        }
    };

    QTemporaryDir dir;
    check(dir.isValid(), "temp dir valid");
    const QString cfgPath = QDir(dir.path()).filePath("launcher.json");

    app::SimLauncherConfig cfg;
    cfg.inputFile = "/tmp/my deck.cir";
    cfg.title = "OTA TB";
    cfg.listingFile = "/tmp/out.lis";
    cfg.simulator = "treespice";
    cfg.version = "2026.12";
    cfg.cpuCount = 4;

    QString err;
    check(cfg.validate(&err), "valid config passes validate()");
    check(cfg.buildCommandPreview().contains("-j 4"), "preview includes cpu count");
    check(cfg.buildCommandPreview().contains("'/tmp/my deck.cir'"), "preview quotes spaces");
    check(cfg.saveToFile(cfgPath, &err), "saveToFile succeeds");

    // Persistence across fresh widget instances
    {
        app::SimLauncherWidget w1(cfgPath);
        check(w1.config().inputFile == cfg.inputFile, "restores inputFile");
        check(w1.config().cpuCount == 4, "restores cpuCount");
        check(w1.stateJson().value("valid").toBool(), "stateJson reports valid");
        app::SimLauncherConfig updated = w1.config();
        updated.simulator = "ngspice";
        updated.cpuCount = 2;
        w1.setConfig(updated);
        check(w1.persist(&err), "persist updated config");
    }
    {
        app::SimLauncherWidget w2(cfgPath);
        check(w2.config().simulator == "ngspice", "persisted simulator across sessions");
        check(w2.config().cpuCount == 2, "persisted cpuCount across sessions");
    }

    // Fail closed on invalid input / bad simulator
    app::SimLauncherConfig bad;
    bad.inputFile = "";
    check(!bad.validate(&err), "empty inputFile rejected");
    QJsonObject badObj = cfg.toJson();
    badObj.insert("simulator", "unknown");
    check(!app::SimLauncherConfig::fromJson(badObj, &bad, &err), "unknown simulator rejected");

    // Signal check
    bool sawSim = false;
    app::SimLauncherWidget w3(QDir(dir.path()).filePath("empty.json"));
    QObject::connect(&w3, &app::SimLauncherWidget::simulateRequested, [&](const app::SimLauncherConfig& emitted) {
        sawSim = (emitted.inputFile == cfg.inputFile);
    });
    w3.setConfig(cfg);
    emit w3.simulateRequested(w3.config());
    check(sawSim, "simulateRequested emitted with config");

    if (fails == 0) std::puts("PASS: test_sim_launcher");
    return fails ? 1 : 0;
}
