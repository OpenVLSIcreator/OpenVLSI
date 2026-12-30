#include "app/rtl_xprobe.h"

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

    app::RtlCrossProbeHub hub;
    hub.registerLink({"top/u_alu/add", "alu.v", 42, "layout"});
    app::RtlSourceLink found;
    QString jumpedFile;
    QObject::connect(&hub, &app::RtlCrossProbeHub::jumped, [&](const QString&, const QString& f, int) { jumpedFile = f; });
    check(hub.probe("top/u_alu/add", &found) && found.line == 42 && jumpedFile == "alu.v", "probe resolves symbol and emits jump");
    check(!hub.probe("missing"), "probe fails closed on unknown symbol");

    QTemporaryDir dir;
    const QString vpath = dir.filePath("top.v");
    const QString jpath = dir.filePath("links.json");
    {
        QFile f(vpath);
        check(f.open(QIODevice::WriteOnly | QIODevice::Text), "create temp Verilog");
        f.write("module core_top(\n  input wire clk,\n  output reg done\n);\nendmodule\n");
    }
    check(hub.indexVerilogDir(dir.path()) >= 2, "indexVerilogDir indexes module and signals");
    check(hub.probe("core_top", &found) && found.line == 1, "indexed core_top resolvable");
    check(hub.saveLinksJson(jpath), "saveLinksJson writes JSON");
    app::RtlCrossProbeHub hub2;
    check(hub2.loadLinksJson(jpath) && hub2.probe("core_top"), "loadLinksJson round-trips");
    check(!hub2.loadLinksJson(dir.filePath("missing.json")), "loadLinksJson fails closed");

    if (fails == 0) std::puts("PASS: test_rtl_xprobe");
    return fails ? 1 : 0;
}
