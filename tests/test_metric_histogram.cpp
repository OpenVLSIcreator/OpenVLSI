#include "app/metric_histogram.h"
#include "app/theme.h"
#include <QApplication>
#include <QFile>
#include <QTemporaryDir>
#include <iostream>

int main(int argc, char** argv) {
    QApplication qapp(argc, argv);
    app::Theme::apply(qapp, app::Theme::Mode::Dark);
    int pass = 0, fail = 0;
    auto check = [&](bool ok, const char* msg) { if (ok) ++pass; else { ++fail; std::cerr << "FAIL: " << msg << "\n"; } };

    const auto bins = app::binMetricValues({1, 2, 3, 4, 5, 6, 7, 8, 9, 10}, 5);
    int sum = 0;
    for (const auto& b : bins) sum += b.count;
    check(bins.size() == 5 && sum == 10, "5 bins preserve all 10 samples");

    app::MetricHistogramWidget w;
    w.setData("Slew", "ps", {10, 20, 25, 40, 55}, 4);
    check(w.stateJson().value("total").toInt() == 5, "stateJson total == 5");

    QTemporaryDir dir;
    const QString csv = dir.filePath("slew.csv");
    const QString out = dir.filePath("bins.csv");
    {
        QFile f(csv);
        check(f.open(QIODevice::WriteOnly | QIODevice::Text), "create slew csv");
        f.write("net,slew_ps\nn0,12\nn1,24\nn2,36\nn3,48\n");
    }
    check(w.loadCsvColumn(csv, "slew_ps", "ps", 2) && w.stateJson().value("total").toInt() == 4, "loadCsvColumn bins CSV");
    check(w.exportBinsCsv(out), "exportBinsCsv writes file");
    check(!w.loadCsvColumn(dir.filePath("missing.csv"), "slew_ps"), "fails closed on missing CSV");

    std::cout << "PASS=" << pass << " FAIL=" << fail << "\n";
    return fail == 0 ? 0 : 1;
}
