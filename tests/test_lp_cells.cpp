#include "app/lp_cells.h"

#include <QApplication>
#include <QFile>
#include <QTemporaryDir>
#include <cstdio>

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    int fails = 0;
    auto check = [&](bool ok, const char* msg) {
        if (!ok) { std::fprintf(stderr, "FAIL: %s\n", msg); ++fails; }
    };

    app::LowPowerCellsWidget w;
    w.setCells({
        {"ls_lh", "level_shifter", "PD_IO", "A,Y,VDDL,VDDH"},
        {"iso_lo", "isolation", "PD_SW", "A,ISO,Y"},
    });
    check(w.visibleCount() == 2, "shows all 2 cells");
    w.setRoleFilter("isolation");
    check(w.visibleCount() == 1, "role filter keeps isolation cell");

    QTemporaryDir dir;
    const QString libPath = dir.filePath("lp.lib");
    const QString jsonPath = dir.filePath("lp.json");
    {
        QFile f(libPath);
        check(f.open(QIODevice::WriteOnly | QIODevice::Text), "create temp liberty");
        f.write("library(demo) {\n"
                "  cell(LS_CELL) { is_level_shifter : true; pin(A) {} pin(Y) {} }\n"
                "  cell(ISO_CELL) { is_isolation_cell : true; pin(A) {} pin(ISO) {} pin(Y) {} }\n"
                "  cell(INV_CELL) { pin(A) {} pin(Y) {} }\n"
                "}\n");
    }
    app::LowPowerCellsWidget w2;
    check(w2.loadLibertyFile(libPath) && w2.visibleCount() == 2, "loadLibertyFile classifies LP cells");
    check(w2.saveCatalogJson(jsonPath), "saveCatalogJson writes JSON");
    check(!w2.loadLibertyFile(dir.filePath("missing.lib")), "loadLibertyFile fails closed");

    if (fails == 0) std::puts("PASS: test_lp_cells");
    return fails ? 1 : 0;
}
