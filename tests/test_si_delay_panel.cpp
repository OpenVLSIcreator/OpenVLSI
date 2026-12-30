#include "app/si_delay_panel.h"

#include <QApplication>
#include <QTemporaryFile>
#include <cmath>
#include <cstdio>

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    int fails = 0;
    auto check = [&](bool ok, const char* msg) { if (!ok) { std::fprintf(stderr, "FAIL: %s\n", msg); ++fails; } };
    app::SiDelayPanel p;
    p.setRows({{"n0", 10.0, 12.0, 3.0}});
    check(std::abs(p.worstEffectiveDelayPs() - 15.0) < 1e-6, "EWM on uses CCS+xtalk");
    p.setEwmEnabled(false);
    check(std::abs(p.worstEffectiveDelayPs() - 13.0) < 1e-6, "EWM off uses NLDM+xtalk");
    p.setEwmEnabled(true);
    QTemporaryFile sp("XXXXXX.spef");
    if (sp.open()) {
        sp.write("*SPEF \"IEEE 1481-1998\"\n*C_UNIT 1 FF\n*R_UNIT 1 KOHM\n"
                 "*NAME_MAP\n*1 nA\n*2 nB\n\n"
                 "*D_NET *1 5\n*CONN\n*P *1 I\n*CAP\n1 *1:0 2\n2 *1:1 *2:1 3\n*RES\n1 *1:0 *1:1 0.1\n*END\n\n"
                 "*D_NET *2 4\n*CONN\n*P *2 I\n*CAP\n1 *2:0 1\n2 *2:1 *1:1 3\n*RES\n*END\n");
        sp.flush();
        check(p.loadSpef(sp.fileName(), 500.0) && p.worstEffectiveDelayPs() > 0.0, "loads SPEF coupling delay");
    } else {
        check(false, "failed to create temp SPEF");
    }
    check(!p.loadSpef("/nonexistent/x.spef"), "missing SPEF fails closed");
    if (fails == 0) std::puts("PASS: test_si_delay_panel");
    return fails ? 1 : 0;
}
