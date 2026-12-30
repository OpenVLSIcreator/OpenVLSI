#include "app/script_search.h"

#include <QApplication>
#include <QFile>
#include <QTemporaryDir>
#include <cstdio>

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    int fails = 0;
    auto check = [&](bool ok, const char* msg) { if (!ok) { std::fprintf(stderr, "FAIL: %s\n", msg); ++fails; } };
    app::ScriptSearchWidget w;
    w.setCommands({"verify_drc", "verify_lvs", "sim_impedance_match"});
    w.setSearch("verify");
    check(w.matchCount() == 2, "search matches 2 verify commands");
    w.setScript("verify_drc");
    check(w.script() == "verify_drc", "script editor stores script");

    QTemporaryDir dir;
    const QString cmdPath = dir.filePath("cmds.txt");
    const QString scrPath = dir.filePath("run.tcl");
    {
        QFile f(cmdPath);
        check(f.open(QIODevice::WriteOnly | QIODevice::Text), "create cmd file");
        f.write("# cmds\nverify_drc\nverify_pex\n");
    }
    check(w.loadCommandsFile(cmdPath) && w.matchCount() == 2, "loadCommandsFile loads commands");
    check(w.saveScriptFile(scrPath), "saveScriptFile writes script");
    app::ScriptSearchWidget w2;
    check(w2.loadScriptFile(scrPath) && w2.script() == "verify_drc", "loadScriptFile reads script");
    const QStringList hits = w2.searchFiles(dir.path(), "verify_[a-z]+", true);
    check(hits.size() == 1 && hits[0].contains("run.tcl:1"), "searchFiles regex finds script line");
    check(!w2.loadScriptFile(dir.filePath("missing.tcl")), "loadScriptFile fails closed");

    if (fails == 0) std::puts("PASS: test_script_search");
    return fails ? 1 : 0;
}
