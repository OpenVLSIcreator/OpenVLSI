#include "app/eco_buffer.h"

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

    app::EcoBufferWidget w;
    w.setLibraryBuffers({"buf_x2", "buf_x4"});
    w.setKeepouts({QRectF(10, 10, 20, 20)});
    check(!w.validateSelection("n1", {15, 15}).legal, "rejects keep-out coordinate");
    check(w.validateSelection("n1", {5, 5}).legal, "accepts legal coordinate");

    QTemporaryDir dir;
    const QString lib = dir.filePath("buf.lib");
    const QString tcl = dir.filePath("eco.tcl");
    {
        QFile f(lib);
        check(f.open(QIODevice::WriteOnly | QIODevice::Text), "create lib");
        f.write("library(d){ cell(CLKBUF_X2) {} cell(INV_X1) {} cell(BUF_X4) {} }\n");
    }
    check(w.loadBuffersFromLiberty(lib), "loadBuffersFromLiberty finds buffers");
    check(w.validateSelection("n1", {5, 5}).legal && w.exportEcoTcl(tcl), "exportEcoTcl writes insert_buffer");
    QFile tf(tcl);
    check(tf.open(QIODevice::ReadOnly | QIODevice::Text) && QString::fromUtf8(tf.readAll()).contains("insert_buffer -net {n1}"), "ECO Tcl valid");
    check(!w.loadBuffersFromLiberty(dir.filePath("missing.lib")), "fails closed on missing lib");

    if (fails == 0) std::puts("PASS: test_eco_buffer");
    return fails ? 1 : 0;
}
