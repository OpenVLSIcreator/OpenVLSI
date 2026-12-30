#include "app/scan_dft_view.h"

#include <QApplication>
#include <QFile>
#include <QTemporaryDir>
#include <cmath>
#include <cstdio>

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    int fails = 0;
    auto check = [&](bool ok, const char* msg) {
        if (!ok) { std::fprintf(stderr, "FAIL: %s\n", msg); ++fails; }
    };
    app::ScanDftViewWidget w;
    w.setChains({{"sc0", "si0", "so0", {"f0", "f1", "f2", "f3"}, 1}, {"sc1", "si1", "so1", {"f4", "f5"}, 1}});
    check(w.totalFlops() == 6, "6 total flops");
    check(std::abs(w.compressionRatio() - 3.0) < 1e-6, "compression ratio 3.0x");

    QTemporaryDir dir;
    const QString defPath = dir.filePath("scan.def");
    {
        QFile f(defPath);
        check(f.open(QIODevice::WriteOnly | QIODevice::Text), "create temp scan DEF");
        f.write("VERSION 5.8 ;\n"
                "SCANCHAINS 2 ;\n"
                "- chain0 + START PIN si0 + FLOATING ff_a ( IN SI ) ( OUT Q ) + ORDERED ff_b ( IN SI ) ( OUT Q ) + STOP PIN so0 ;\n"
                "- chain1 + START PIN si1 + ORDERED ff_c ( IN SI ) ( OUT Q ) + STOP PIN so1 ;\n"
                "END SCANCHAINS\n");
    }
    check(w.loadScanDefFile(defPath), "loadScanDefFile parses DEF SCANCHAINS");
    check(w.totalFlops() == 3, "parsed 3 flops across 2 chains");
    check(std::abs(w.compressionRatio() - 1.5) < 1e-6, "parsed compression ratio 1.5x");
    check(!w.loadScanDefFile(dir.filePath("missing.def")), "loadScanDefFile fails closed on missing file");

    if (fails == 0) std::puts("PASS: test_scan_dft_view");
    return fails ? 1 : 0;
}
