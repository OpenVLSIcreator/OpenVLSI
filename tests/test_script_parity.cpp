#include "app/script_parity.h"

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
    app::ScriptParityPanel p;
    QString err;
    check(p.registerExtension({"menu", "Export CSV", "wave_export_csv"}, &err), "registers menu");
    check(p.registerExtension({"toolbar", "Run DRC", "verify_drc"}, &err), "registers toolbar");
    check(!p.registerExtension({"bogus", "x", "y"}, &err), "rejects invalid kind");
    check(p.countByKind("menu") == 1 && p.stateJson().value("total").toInt() == 2, "counts match");

    QTemporaryDir dir;
    const QString reg = dir.filePath("ext.json");
    const QString ref = dir.filePath("req.txt");
    check(p.saveRegistryJson(reg), "saveRegistryJson writes file");
    app::ScriptParityPanel p2;
    check(p2.loadRegistryJson(reg, &err) && p2.stateJson().value("total").toInt() == 2, "loadRegistryJson round-trips");
    check(!p2.loadRegistryJson(dir.filePath("missing.json"), &err), "loadRegistryJson fails closed");
    {
        QFile f(ref);
        check(f.open(QIODevice::WriteOnly | QIODevice::Text), "create req list");
        f.write("# required\nverify_drc\nwave_export_csv\nmissing_cmd\n");
    }
    bool ok = false;
    const QStringList miss = p2.diffAgainstFile(ref, &ok);
    check(ok && miss.size() == 1 && miss[0] == "missing_cmd", "diffAgainstFile flags missing_cmd");

    if (fails == 0) std::puts("PASS: test_script_parity");
    return fails ? 1 : 0;
}
