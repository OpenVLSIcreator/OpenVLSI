#include "app/fault_overlay.h"

#include <QApplication>
#include <QTemporaryDir>
#include <cstdio>

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    int fails = 0;
    auto check = [&](bool ok, const char* msg) {
        if (!ok) {
            std::fprintf(stderr, "FAIL: %s\n", msg);
            ++fails;
        }
    };

    app::FaultOverlayPanel p;
    p.setFaults({
        {"drc_1", "alu", "n_add", "drc", "spacing"},
        {"buf_1", "alu", "n_add", "buffer", "repeat"},
        {"flt_2", "fpu", "n_mul", "fault", "stuck-at-0"},
    });
    check(p.visibleFaults().size() == 3, "all 3 shown initially");
    p.setHideBuffers(true);
    check(p.visibleFaults().size() == 2, "hide buffers excludes buffer entry");
    p.setBlockFilter("alu");
    check(p.visibleFaults().size() == 1 && p.visibleFaults()[0].name == "drc_1", "show-block scopes to alu");
    p.setBlockFilter({});
    p.setNamedFilter("flt");
    check(p.visibleFaults().size() == 1 && p.visibleFaults()[0].name == "flt_2", "show-named matches flt_2");
    p.setNamedFilter({});
    p.expandFromNets({"n_add"});
    check(p.visibleFaults().size() == 1 && p.visibleFaults()[0].net == "n_add", "expandFromNets filters to net");

    QTemporaryDir dir;
    const QString csv = dir.filePath("faults.csv");
    check(p.exportCsv(csv), "exportCsv writes file");
    app::FaultOverlayPanel p2;
    check(p2.loadFaultsFile(csv) && p2.visibleFaults().size() == 3, "loadFaultsFile round-trips CSV");
    check(!p2.loadFaultsFile(dir.filePath("missing.csv")), "fails closed on missing CSV");

    if (fails == 0) std::puts("PASS: test_fault_overlay");
    return fails ? 1 : 0;
}
