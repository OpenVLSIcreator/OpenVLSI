#include "app/path_compare.h"
#include "app/theme.h"
#include <QApplication>
#include <QTemporaryDir>
#include <cmath>
#include <iostream>

int main(int argc, char** argv) {
    QApplication qapp(argc, argv);
    app::Theme::apply(qapp, app::Theme::Mode::Dark);
    int pass = 0, fail = 0;
    auto check = [&](bool ok, const char* msg) { if (ok) ++pass; else { ++fail; std::cerr << "FAIL: " << msg << "\n"; } };

    app::PathCompareWidget w;
    w.setComparison("r1->r2", -0.15, -0.05, {{"u1/Q", 0.20, 0.18}, {"u2/Q", 0.35, 0.27}});
    check(std::fabs(w.slackDeltaNs() - 0.10) < 1e-9, "slack delta == +0.10");
    check(w.worstDeltaRow() == 1, "u2/Q is worst delta stage");

    QTemporaryDir dir;
    const QString csv = dir.filePath("cmp.csv");
    check(w.exportCsv(csv), "exportCsv writes file");
    app::PathCompareWidget w2;
    check(w2.loadComparisonFile(csv) && w2.worstDeltaRow() == 1, "loadComparisonFile round-trips CSV");
    check(!w2.loadComparisonFile(dir.filePath("missing.csv")), "loadComparisonFile fails closed");

    std::cout << "PASS=" << pass << " FAIL=" << fail << "\n";
    return fail == 0 ? 0 : 1;
}
