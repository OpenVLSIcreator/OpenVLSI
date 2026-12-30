#include "app/layout_chrome.h"

#include <QApplication>
#include <cmath>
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

    app::LayoutChromeWidget w;
    app::LayoutChromeState st;
    st.cursorX = 3.0;
    st.cursorY = 4.0;
    st.originX = 0.0;
    st.originY = 0.0;
    st.selectionCount = 2;
    st.commandName = "move";
    st.step = 1;
    st.prompt = "Pick destination";
    w.updateState(st);

    check(w.bannerText().contains("Sel:2") && w.bannerText().contains("Dist:5.000"), "banner shows selection and Euclidean dist");
    check(w.legendText().contains("L: Select") && w.legendText().contains("M: Pan") && w.legendText().contains("R: Menu"), "legend shows L/M/R");
    check(w.visibleEditButtonCount() == 5, "all 5 edit icons visible in writable mode");

    w.setReadOnly(true);
    check(w.visibleEditButtonCount() == 0, "edit icons hidden in read-only mode");
    check(w.bannerText().contains("READ-ONLY"), "banner flags read-only mode");
    check(std::abs(w.stateJson().value("dist").toDouble() - 5.0) < 1e-9, "stateJson reports dist");

    if (fails == 0) std::puts("PASS: test_layout_chrome");
    return fails ? 1 : 0;
}
