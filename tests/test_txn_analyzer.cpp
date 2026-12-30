#include "app/txn_analyzer.h"

#include <QApplication>
#include <QTemporaryDir>
#include <cmath>
#include <cstdio>

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    int fails = 0;
    auto check = [&](bool ok, const char* msg) {
        if (!ok) { std::fprintf(stderr, "FAIL: %s\n", msg); ++fails; }
    };
    app::TxnAnalyzerWidget w;
    w.setRecords({{0, 1.0, 3.0, "READ 0x10", 0, "axi"}, {1, 4.0, 8.0, "TX 0xAA", 1, "spi"}});
    check(w.visibleCount() == 2, "shows 2 transactions");
    w.setFilter("spi");
    check(w.visibleCount() == 1, "filter scopes to spi");
    check(std::abs(w.averageLatencyNs() - 3.0) < 1e-6 && std::abs(w.maxLatencyNs() - 4.0) < 1e-6, "latency stats");

    QTemporaryDir dir;
    const QString csv = dir.filePath("txns.csv");
    check(w.exportCsv(csv), "exportCsv writes file");
    app::TxnAnalyzerWidget w2;
    check(w2.loadRecordsFile(csv) && w2.visibleCount() == 2, "loadRecordsFile round-trips CSV");
    check(!w2.loadRecordsFile(dir.filePath("missing.csv")), "loadRecordsFile fails closed");

    if (fails == 0) std::puts("PASS: test_txn_analyzer");
    return fails ? 1 : 0;
}
