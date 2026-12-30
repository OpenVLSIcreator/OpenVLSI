#include "app/calculator_panel.h"
#include "app/theme.h"
#include "sim/calc.h"

#include <QApplication>
#include <QImage>
#include <QJsonObject>
#include <QTemporaryDir>

#include <cmath>
#include <iostream>
#include <vector>

namespace {

int g_pass = 0;
int g_fail = 0;

void check(bool cond, const QString& msg) {
    if (cond) ++g_pass;
    else {
        ++g_fail;
        std::cerr << "FAIL: " << msg.toStdString() << "\n";
    }
}

int nonBgPixels(const QImage& img) {
    if (img.isNull()) return 0;
    const QRgb bg = img.pixel(0, 0);
    int n = 0;
    for (int y = 0; y < img.height(); ++y) {
        const QRgb* row = reinterpret_cast<const QRgb*>(img.constScanLine(y));
        for (int x = 0; x < img.width(); ++x) if (row[x] != bg) ++n;
    }
    return n;
}

int diffPixels(const QImage& a, const QImage& b) {
    if (a.size() != b.size()) return a.width() * a.height();
    int n = 0;
    for (int y = 0; y < a.height(); ++y) {
        const QRgb* ra = reinterpret_cast<const QRgb*>(a.constScanLine(y));
        const QRgb* rb = reinterpret_cast<const QRgb*>(b.constScanLine(y));
        for (int x = 0; x < a.width(); ++x) if (ra[x] != rb[x]) ++n;
    }
    return n;
}

std::vector<sim::Plot> makePlots() {
    auto cvec = [](std::initializer_list<double> xs) {
        std::vector<std::complex<double>> v;
        for (double x : xs) v.emplace_back(x, 0.0);
        return v;
    };
    sim::Plot tr;
    tr.name = "Transient Analysis";
    tr.vectors = {"time", "v(out)"};
    tr.data.resize(2);
    for (int i = 0; i < 16; ++i) {
        tr.data[0].emplace_back(i * 1e-9, 0);
        tr.data[1].emplace_back(i < 3 ? 0.0 : (i > 12 ? 1.0 : (i - 3) / 9.0), 0);
    }
    sim::Plot ac;
    ac.name = "AC Analysis";
    ac.complex = true;
    ac.vectors = {"frequency", "v(out)"};
    ac.data = {cvec({1e2, 1e3, 1e4, 1e5}), {{10, 0}, {9, -2}, {5, -5}, {1, -1}}};
    sim::Plot sp;
    sp.name = "SP Analysis";
    sp.complex = true;
    sp.vectors = {"frequency", "s_1_1"};
    sp.data = {cvec({1e9, 2e9}), {{0.2, -0.1}, {0.3, -0.2}}};
    return {tr, ac, sp};
}

}  // namespace

int main(int argc, char** argv) {
    QApplication qapp(argc, argv);
    app::Theme::apply(qapp, app::Theme::Mode::Dark);

    const std::vector<sim::Plot> plots = makePlots();
    const sim::Lookup directLookup = sim::resultsLookup(plots);

    app::CalculatorPanel panel;
    panel.setPlots(plots, "golden_run");
    panel.resize(920, 620);
    panel.show();
    qapp.processEvents();

    // 1. All sim::functions() present and searchable
    check(panel.visibleFunctionCount() == static_cast<int>(sim::functions().size()),
          QString("all %1 functions visible").arg(sim::functions().size()));
    panel.setFunctionFilter("phaseMargin");
    check(panel.visibleFunctionCount() == 1, "filter narrows to phaseMargin");
    panel.setFunctionFilter("Spectrum");
    check(panel.visibleFunctionCount() >= 3, "group filter narrows to Spectrum");
    panel.setFunctionFilter("");
    check(panel.visibleFunctionCount() == static_cast<int>(sim::functions().size()), "clearing filter restores all");

    // 2. Exact CLI parity against sim::evaluate()
    const QStringList exprs = {
        "1.5k + 500",
        "riseTime(VT(out))",
        "ymax(VT(out))",
        "average(VT(out))",
        "rms(VT(out))",
        "dB20(mag(VF(out)))",
        "SP(1, 1)",
    };
    for (const QString& e : exprs) {
        sim::Wave wPanel;
        QString txt, err;
        check(panel.evaluateExpression(e, true, &wPanel, &txt, &err), QString("panel eval %1: %2").arg(e, err));
        const sim::Wave wDirect = sim::evaluate(e.toStdString(), directLookup);
        check(wPanel.y.size() == wDirect.y.size() &&
                  std::abs(wPanel.y.front() - wDirect.y.front()) == 0.0,
              QString("bit-identical parity for %1").arg(e));
    }

    // 3. Memories + circular reference rejection + persistence
    {
        QString err;
        check(panel.store()->setMemory("gain", "20", "base gain", "20", &err), "setMemory gain");
        sim::Wave w;
        check(panel.evaluateExpression("@gain + 3", true, &w, nullptr, &err), "eval @gain + 3: " + err);
        check(std::fabs(w.y.front().real() - 23.0) < 1e-12, "@gain + 3 == 23");

        check(!panel.store()->setMemory("a", "@b + 1", "", "", &err), "unknown memory ref rejected fail-closed");
        check(panel.store()->setMemory("x", "1", "", "", &err), "setMemory x");
        check(panel.store()->setMemory("y", "@x + 2", "", "", &err), "setMemory y -> @x + 2");
        check(!panel.store()->setMemory("x", "@y + 3", "", "", &err), "circular x->y->x rejected fail-closed");

        QTemporaryDir dir;
        const QString path = dir.filePath("calc.json");
        check(panel.store()->saveJsonFile(path, &err), "saveJsonFile: " + err);
        app::CalculatorStore loaded;
        check(loaded.loadJsonFile(path, &err), "loadJsonFile: " + err);
        check(loaded.findMemory("y") != nullptr, "memory y persisted");
        QJsonObject bad{{"schemaVersion", 99}};
        check(!loaded.fromJson(bad, &err), "wrong schemaVersion rejected");
    }

    // 4. Stack ops, paren balance warning, signals, dark+light renders
    {
        auto* st = panel.store();
        st->clearStack();
        st->push("VT(out)");
        st->push("2");
        st->dup();
        st->pop();
        st->swap();
        QString err;
        check(st->combineBinaryOp("+", &err), "combineBinaryOp +");
        check(st->applyUnaryFunc("rms", &err), "applyUnaryFunc rms");
        check(st->stack().size() == 1 && st->stack().first().startsWith("rms("), "stack holds rms(...)");

        panel.setExpression("dB20(VF(out)");
        check(!panel.parenBalanceWarning().isEmpty(), "unclosed paren flagged");

        QString gotPlot, gotOut;
        QObject::connect(&panel, &app::CalculatorPanel::plotRequested, [&](const QString& e) { gotPlot = e; });
        QObject::connect(&panel, &app::CalculatorPanel::addOutputRequested, [&](const QString& n, const QString& e) { gotOut = n + "=" + e; });
        panel.setExpression("ymax(VT(out))");
        emit panel.plotRequested("ymax(VT(out))");
        emit panel.addOutputRequested("v_max", "ymax(VT(out))");
        check(gotPlot == "ymax(VT(out))" && gotOut == "v_max=ymax(VT(out))", "signals fire");

        const QJsonObject state = panel.stateJson();
        check(state.value("visible_functions").toInt() == static_cast<int>(sim::functions().size()), "stateJson valid");

        QImage darkImg(panel.size(), QImage::Format_ARGB32);
        panel.render(&darkImg);
        check(nonBgPixels(darkImg) > 5000, "dark render non-blank");

        app::Theme::apply(qapp, app::Theme::Mode::Light);
        qapp.processEvents();
        QImage lightImg(panel.size(), QImage::Format_ARGB32);
        panel.render(&lightImg);
        check(diffPixels(darkImg, lightImg) > 5000, "light and dark renders differ");
    }

    std::cout << "PASS=" << g_pass << " FAIL=" << g_fail << "\n";
    return g_fail == 0 ? 0 : 1;
}
