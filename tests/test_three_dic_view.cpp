#include "app/three_dic_view.h"

#include <QApplication>
#include <QTemporaryDir>
#include <cstdio>

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    int fails = 0;
    auto check = [&](bool ok, const char* msg) {
        if (!ok) { std::fprintf(stderr, "FAIL: %s\n", msg); ++fails; }
    };
    app::ThreeDicWidget w;
    w.setData({{"die0", "passivation_front", QRectF(0, 0, 10, 10)}}, {{"n_tsv", "die0", "die1", 5, 5}, {"n_ok", "die0", "die1", 20, 20}});
    check(w.hitsKeepout("die0", 5, 5), "detects TSV inside keepout");
    check(!w.hitsKeepout("die0", 20, 20), "clears point outside keepout");
    check(w.keepoutViolations().size() == 1 && w.keepoutViolations()[0] == "n_tsv", "keepoutViolations reports n_tsv");

    QTemporaryDir dir;
    const QString path = dir.filePath("stack.json");
    check(w.saveStackJson(path), "saveStackJson writes JSON");
    app::ThreeDicWidget w2;
    check(w2.loadStackJson(path) && w2.keepoutViolations().size() == 1, "loadStackJson round-trips");
    check(!w2.loadStackJson(dir.filePath("missing.json")), "loadStackJson fails closed");

    if (fails == 0) std::puts("PASS: test_three_dic_view");
    return fails ? 1 : 0;
}
