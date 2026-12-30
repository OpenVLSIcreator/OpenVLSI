#include "app/bus_alias_panel.h"

#include <QApplication>
#include <QTemporaryDir>
#include <cstdio>

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    int fails = 0;
    auto check = [&](bool ok, const char* msg) {
        if (!ok) { std::fprintf(stderr, "FAIL: %s\n", msg); ++fails; }
    };
    const QMap<QString, QString> aliases = {
        {"ctrl", "clk, rst_n"},
        {"axi", "ctrl, data[3:0]"},
        {"cyc_a", "cyc_b"},
        {"cyc_b", "cyc_a"},
    };
    QString err;
    const auto exp = app::expandBusAlias("axi", aliases, &err);
    check(exp == QStringList({"clk", "rst_n", "data[3]", "data[2]", "data[1]", "data[0]"}), "nested descending range expanded");
    check(app::expandBusAlias("cyc_a", aliases, &err).isEmpty() && err.contains("Cyclic"), "rejects cyclic alias");

    QTemporaryDir dir;
    const QString jp = dir.filePath("aliases.json");
    app::BusAliasPanel p;
    p.setAliases(aliases);
    check(p.saveAliasesJson(jp), "saveAliasesJson writes JSON");
    app::BusAliasPanel p2;
    check(p2.loadAliasesJson(jp) && p2.stateJson().value("aliasCount").toInt() == 4, "loadAliasesJson round-trips");
    check(!p2.loadAliasesJson(dir.filePath("missing.json")), "fails closed on missing JSON");

    if (fails == 0) std::puts("PASS: test_bus_alias_panel");
    return fails ? 1 : 0;
}
