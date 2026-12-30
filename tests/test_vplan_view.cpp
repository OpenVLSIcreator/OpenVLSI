#include "app/vplan_view.h"

#include <QApplication>
#include <QTemporaryFile>
#include <cmath>
#include <cstdio>

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    int fails = 0;
    auto check = [&](bool ok, const char* msg) { if (!ok) { std::fprintf(stderr, "FAIL: %s\n", msg); ++fails; } };
    app::VplanWidget w;
    w.setSections({{"reset", 100.0, 0}, {"alu", 80.0, 2}});
    check(std::abs(w.averageGradePct() - 90.0) < 1e-6 && w.totalUnreachable() == 2, "grade 90% and 2 unreachable");
    QTemporaryFile cov("cov_XXXXXX.dat");
    if (cov.open()) {
        cov.write("# SystemC::Coverage-3\n"
                  "C '\x01" "t\x02" "line\x01" "f\x02" "alu.v\x01" "l\x02" "10\x01' 5\n"
                  "C '\x01" "t\x02" "line\x01" "f\x02" "alu.v\x01" "l\x02" "11\x01' 0\n");
        cov.flush();
        check(w.loadCoverageFiles({cov.fileName()}) && std::abs(w.averageGradePct() - 50.0) < 1e-6 &&
                  w.totalUnreachable() == 1,
              "loads Verilator coverage.dat via flow::readCoverage (50%, 1 miss)");
    } else check(false, "cannot create temp coverage.dat");
    check(!w.loadCoverageFiles({"/nonexistent/cov.dat"}), "missing coverage file fails closed");
    if (fails == 0) std::puts("PASS: test_vplan_view");
    return fails ? 1 : 0;
}
