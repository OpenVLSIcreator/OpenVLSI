#include "app/path_delay_profile.h"
#include "app/theme.h"
#include <QApplication>
#include <QImage>
#include <QTemporaryDir>
#include <cmath>
#include <iostream>

int main(int argc, char** argv) {
    QApplication qapp(argc, argv);
    app::Theme::apply(qapp, app::Theme::Mode::Dark);
    int pass = 0, fail = 0;
    auto check = [&](bool ok, const char* msg) { if (ok) ++pass; else { ++fail; std::cerr << "FAIL: " << msg << "\n"; } };

    app::PathDelayProfileWidget w;
    w.setStages({{"u1", 0.2, 0.1}, {"u2", 0.3, 0.4}});
    check(std::fabs(w.stats().totalCellNs - 0.5) < 1e-9 && std::fabs(w.stats().totalNetNs - 0.5) < 1e-9, "cell/net totals == 0.5");
    check(std::fabs(w.stats().netSharePct - 50.0) < 1e-9, "net share == 50%");
    w.resize(640, 260);
    QImage img(w.size(), QImage::Format_ARGB32);
    w.render(&img);
    check(img.pixel(200, 35) != img.pixel(0, 0), "bar rendered");

    QTemporaryDir dir;
    const QString csv = dir.filePath("prof.csv");
    check(w.exportCsv(csv), "exportCsv writes file");
    app::PathDelayProfileWidget w2;
    check(w2.loadProfileFile(csv) && std::fabs(w2.stats().netSharePct - 50.0) < 1e-9, "loadProfileFile round-trips CSV");
    check(!w2.loadProfileFile(dir.filePath("missing.csv")), "loadProfileFile fails closed");

    std::cout << "PASS=" << pass << " FAIL=" << fail << "\n";
    return fail == 0 ? 0 : 1;
}
