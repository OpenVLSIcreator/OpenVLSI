#include "app/trace_info.h"
#include <QApplication>
#include <QFile>
#include <QTemporaryDir>
#include <cmath>
#include <iostream>

int main(int argc, char** argv) {
    QApplication qapp(argc, argv);
    int pass = 0, fail = 0;
    auto check = [&](bool ok, const char* msg) { if (ok) ++pass; else { ++fail; std::cerr << "FAIL: " << msg << "\n"; } };

    const auto st = app::computeTraceStats({0, 1, 2, 3}, {1, 3, 5, 7});
    check(st.count == 4 && std::fabs(st.mean - 4.0) < 1e-9 && std::fabs(st.peakToPeak - 6.0) < 1e-9, "trace stats exact");
    check(std::fabs(app::computeVswr({0.5, 0.0}) - 3.0) < 1e-9, "VSWR(|G|=0.5) == 3.0");
    check(std::isinf(app::computeVswr({1.0, 0.0})), "VSWR(|G|=1) == inf");
    const auto q1 = app::constantQCircle(1.0, true);
    check(q1.valid && std::fabs(q1.center.imag() - 1.0) < 1e-9 && std::fabs(q1.radius - std::sqrt(2.0)) < 1e-9, "Q=1 circle exact");

    app::TraceInfoWidget w;
    w.setTrace("VT(out)", {0, 1}, {0, 2});
    check(w.stateJson().value("stats").toObject().value("count").toInt() == 2, "stateJson stats populated");

    QTemporaryDir dir;
    const QString csv = dir.filePath("trace.csv");
    const QString jp = dir.filePath("stats.json");
    {
        QFile f(csv);
        check(f.open(QIODevice::WriteOnly | QIODevice::Text), "create trace csv");
        f.write("t,vout\n0,1\n1,3\n2,5\n");
    }
    check(w.loadCsvTrace(csv, 1) && std::fabs(w.stats().mean - 3.0) < 1e-9, "loadCsvTrace computes stats");
    check(w.exportStatsJson(jp), "exportStatsJson writes JSON");
    check(!w.loadCsvTrace(dir.filePath("missing.csv")), "fails closed on missing CSV");

    std::cout << "PASS=" << pass << " FAIL=" << fail << "\n";
    return fail == 0 ? 0 : 1;
}
