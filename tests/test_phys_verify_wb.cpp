#include "app/phys_verify_wb.h"

#include <QApplication>
#include <cstdio>

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    int fails = 0;
    auto check = [&](bool ok, const char* msg) {
        if (!ok) { std::fprintf(stderr, "FAIL: %s\n", msg); ++fails; }
    };
    app::PhysVerifyWorkbench w;
    check(!w.allClean(), "empty workbench fails closed");
    w.setChecks({{"drc", "clean", 0, "drc.rdb"}, {"lvs", "violations", 2, "lvs.rpt"}});
    check(!w.allClean(), "violations fail sign-off");
    w.setChecks({{"drc", "clean", 0, "drc.rdb"}, {"lvs", "clean", 0, "lvs.rpt"}});
    check(w.allClean(), "all clean passes");
    check(!w.loadReports("/nonexistent/drc.rdb", ""), "missing DRC report fails closed");
    if (fails == 0) std::puts("PASS: test_phys_verify_wb");
    return fails ? 1 : 0;
}
