#include "app/analog_assist.h"

#include <QApplication>
#include <cstdio>

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    int fails = 0;
    auto check = [&](bool ok, const char* msg) { if (!ok) { std::fprintf(stderr, "FAIL: %s\n", msg); ++fails; } };
    app::AnalogAssistPanel p;
    p.setLiveWarnings({"floating gate M3"});
    p.setSchematicDiff({"R2"}, {"R1"});
    check(p.warningCount() == 1 && p.diffCount() == 2, "ERC warning and diff counts match");
    check(!p.runSpiceErc("* bad\nV1 1 1 1\nR1 1 2 1k\nM1 2 3 0 0 missing_mod\n"),
          "SPICE ERC flags shorted source, floating node, and missing .model");
    check(p.warningCount() >= 3, "at least 3 ERC findings reported");
    check(p.runSpiceErc("* clean\nV1 1 0 1\nR1 1 2 1k\nR2 2 0 1k\n"), "clean divider passes SPICE ERC");
    p.diffNetlists("* old\nV1 1 0 1\nR1 1 2 1k\n", "* new\nV1 1 0 1\nR1 1 2 2k\n");
    check(p.diffCount() == 2, "SPICE diff reports modified element as removed+added");
    if (fails == 0) std::puts("PASS: test_analog_assist");
    return fails ? 1 : 0;
}
