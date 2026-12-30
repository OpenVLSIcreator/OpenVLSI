#include "app/wave_table.h"
#include <QApplication>
#include <QTemporaryDir>
#include <iostream>

int main(int argc, char** argv) {
    QApplication qapp(argc, argv);
    int pass = 0, fail = 0;
    auto check = [&](bool ok, const char* msg) { if (ok) ++pass; else { ++fail; std::cerr << "FAIL: " << msg << "\n"; } };

    app::WaveTableWidget w;
    w.setTraces("time", {0.0, 1e-9, 2e-9}, {"v(out)"}, {{0.0, 0.5, 1.0}});
    check(w.rowCount() == 3, "3 table rows");
    const QString csv = w.exportCsv();
    check(csv.contains("time,v(out)") && csv.contains("0.5"), "CSV matches traces");

    QTemporaryDir dir;
    const QString path = dir.filePath("wave.csv");
    check(w.saveCsvFile(path), "saveCsvFile writes CSV");
    app::WaveTableWidget w2;
    check(w2.loadCsvFile(path) && w2.rowCount() == 3, "loadCsvFile reloads 3 rows");
    check(!w2.loadCsvFile(dir.filePath("missing.csv")), "loadCsvFile fails closed");

    std::cout << "PASS=" << pass << " FAIL=" << fail << "\n";
    return fail == 0 ? 0 : 1;
}
