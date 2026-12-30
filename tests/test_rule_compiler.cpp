#include "layout/rule_compiler.h"
#include "layout/gds.h"

#include <cstdio>
#include <filesystem>
#include <unistd.h>

namespace fs = std::filesystem;

static int gFails = 0;
static void check(bool ok, const char* msg) {
    std::printf("  [%s] %s\n", ok ? "PASS" : "FAIL", msg);
    if (!ok) ++gFails;
}

static oadb::LayoutShape box(int layer, int dt, int64_t x0, int64_t y0, int64_t x1, int64_t y1) {
    oadb::LayoutShape s;
    s.layer = layer;
    s.datatype = dt;
    s.kind = "polygon";
    s.points = {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}};
    return s;
}

int main() {
    const char* deckText = R"(
// Neutral SVRF/ICV-style test deck
VARIABLE MIN_W 0.20
VARIABLE MIN_S 0.20
VARIABLE CHECK_AREA 1

LAYER M1 10/0
LAYER VIA1 11/0
LAYER M2 12/0
M1_WIDE = SIZE M1 BY 0.05
M1_OVER_M2 = M1 AND M2
CONNECT M2 M1 BY VIA1

RULE M1_WIDTH {
  @ Metal 1 minimum width
  WIDTH M1 < MIN_W;
}
RULE M1_SPACE {
  @ Metal 1 minimum space
  SPACE M1 < MIN_S;
}
RULE VIA_ENC {
  @ M1 encloses VIA1
  ENCLOSURE VIA1 M1 < 0.05;
}
IF (CHECK_AREA == 1)
RULE M1_AREA {
  @ Metal 1 minimum area
  AREA M1 < 0.10;
}
ENDIF
)";

    const auto compiled = layout::compileRuleDeck(deckText);
    if (!compiled.ok) {
        for (const auto& e : compiled.errors) std::fprintf(stderr, "ERR: %s\n", e.c_str());
    }
    check(compiled.ok, "SVRF/ICV subset deck compiles cleanly");
    check(compiled.rules.size() == 4, "4 rules emitted (incl. conditional IF block)");
    check(compiled.connects.size() == 1, "CONNECT statement recorded");

    // Semantic error check (undefined layer fails closed)
    const auto bad = layout::compileRuleDeck("RULE R1 {\n  WIDTH NO_SUCH < 0.1;\n}\n");
    check(!bad.ok && !bad.errors.empty(), "undefined layer fails closed");

    // Wave A: SVRF numeric LAYER MAP resolution + Ruby interpolation escaping + DENSITY/ENCLOSURE/space2 checks
    const auto svrfMap = layout::compileRuleDeck(R"(
LAYER MAP 10 DATATYPE 0 800
LAYER M1 800
LAYER M2 12/0
RULE R_INJ {
  @ Check #{system("echo pwn")} safely
  SPACE M1 M2 < 0.20;
}
RULE R_DENS {
  @ Min metal density
  DENSITY M1 < 0.20;
}
)");
    check(svrfMap.ok, "SVRF numeric LAYER MAP compiles cleanly");
    check(svrfMap.klayoutRuby.find("input(10, 0)") != std::string::npos &&
          svrfMap.klayoutRuby.find("input(800, 0)") == std::string::npos,
          "SVRF LAYER MAP resolves internal layer 800 -> GDS 10/0 (not vacuous 800/0)");
    check(svrfMap.klayoutRuby.find("\\#{") != std::string::npos,
          "Ruby string interpolation #{...} is escaped in rule messages");
    check(svrfMap.klayoutRuby.find("(m1 & m2).output") != std::string::npos,
          "Two-layer SPACE also checks overlapping shapes");
    check(svrfMap.klayoutRuby.find("m1.area > 0") == std::string::npos &&
          svrfMap.klayoutRuby.find("source.extent.area > 0") != std::string::npos,
          "DENSITY does not skip empty 0%-density layers");
    check(compiled.klayoutRuby.find("(via1 - m1).output") != std::string::npos,
          "ENCLOSURE also flags inner shapes overhanging outside outer layer");

    const fs::path dir = fs::temp_directory_path() / ("ov_rule_comp_" + std::to_string(::getpid()));
    fs::create_directories(dir);

    // Clean GDS (1 dbu = 1 nm): 500x500 nm M1 rect + centered 100x100 nm VIA1
    layout::GdsLibrary cleanLib;
    cleanLib.name = "clean";
    layout::GdsCell cleanCell;
    cleanCell.name = "TOP";
    cleanCell.shapes.push_back(box(10, 0, 0, 0, 500, 500));
    cleanCell.shapes.push_back(box(11, 0, 200, 200, 300, 300));
    cleanLib.cells.push_back(cleanCell);
    const fs::path cleanGds = dir / "clean.gds";
    layout::writeGds(cleanGds.string(), cleanLib);

    const auto rClean = layout::runCompiledRuleDeck(compiled, cleanGds.string(), (dir / "clean_out").string());
    if (!rClean.executed && rClean.error.find("not found") != std::string::npos) {
        std::puts("  [SKIP] klayout not installed; skipping live DRC execution checks");
    } else {
        if (!rClean.executed) std::fprintf(stderr, "CLEAN LOG:\n%s\nERR: %s\n", rClean.log.c_str(), rClean.error.c_str());
        check(rClean.executed && rClean.violationCount == 0, "KLayout reports 0 violations on clean GDS");

        // Violating GDS: narrow 100 nm M1 strip (violates MIN_W 200 nm & AREA 0.10 um2)
        // plus a second M1 rect 100 nm away (violates MIN_S 200 nm)
        layout::GdsLibrary badLib;
        badLib.name = "dirty";
        layout::GdsCell badCell;
        badCell.name = "TOP";
        badCell.shapes.push_back(box(10, 0, 0, 0, 100, 500));
        badCell.shapes.push_back(box(10, 0, 200, 0, 600, 500));
        badCell.shapes.push_back(box(11, 0, 210, 200, 310, 300));  // only 10 nm M1 enclosure (needs 50 nm)
        badLib.cells.push_back(badCell);
        const fs::path badGds = dir / "dirty.gds";
        layout::writeGds(badGds.string(), badLib);

        const auto rBad = layout::runCompiledRuleDeck(compiled, badGds.string(), (dir / "bad_out").string());
        if (!rBad.executed) std::fprintf(stderr, "BAD LOG:\n%s\nERR: %s\n", rBad.log.c_str(), rBad.error.c_str());
        std::printf("  [info] dirty GDS violations=%d (width=%d space=%d enc=%d area=%d)\n",
                    rBad.violationCount,
                    rBad.byRule.count("M1_WIDTH") ? rBad.byRule.at("M1_WIDTH") : 0,
                    rBad.byRule.count("M1_SPACE") ? rBad.byRule.at("M1_SPACE") : 0,
                    rBad.byRule.count("VIA_ENC") ? rBad.byRule.at("VIA_ENC") : 0,
                    rBad.byRule.count("M1_AREA") ? rBad.byRule.at("M1_AREA") : 0);
        check(rBad.executed && rBad.violationCount >= 4, "KLayout catches width, space, enclosure, and area violations");
    }

    std::error_code ec;
    fs::remove_all(dir, ec);
    if (gFails == 0) std::puts("PASS: test_rule_compiler");
    return gFails ? 1 : 0;
}
