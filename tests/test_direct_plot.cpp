#include "app/direct_plot.h"
#include "app/theme.h"
#include "sim/calc.h"

#include <QApplication>
#include <QImage>
#include <QLineEdit>
#include <QPushButton>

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

std::vector<sim::Plot> makeGoldenPlots() {
    std::vector<sim::Plot> ps;
    auto cvec = [](std::initializer_list<double> xs) {
        std::vector<std::complex<double>> v;
        for (double x : xs) v.emplace_back(x, 0.0);
        return v;
    };
    auto mk = [](const char* n, bool c, std::vector<std::string> vs, std::vector<std::vector<std::complex<double>>> d) {
        sim::Plot p;
        p.name = n;
        p.complex = c;
        p.vectors = std::move(vs);
        p.data = std::move(d);
        return p;
    };
    // Operating Point
    ps.push_back(mk("Operating Point", false, {"v(out)", "i(vdd)"}, {cvec({1.2}), cvec({-0.002})}));
    // DC
    ps.push_back(mk("DC transfer characteristic", false, {"v-sweep", "v(out)", "i(vdd)"}, {cvec({0, 1, 2}), cvec({0.1, 0.9, 1.8}), cvec({0, -1e-3, -2e-3})}));
    // Transient (16 points rising step v(out) + falling step v(fall_out))
    sim::Plot tr;
    tr.name = "Transient Analysis";
    tr.vectors = {"time", "v(out)", "v(fall_out)", "i(vdd)"};
    tr.data.resize(4);
    for (int i = 0; i < 16; ++i) {
        const double t = i * 1e-9;
        const double rise = i < 3 ? 0.0 : (i > 12 ? 1.0 : (i - 3) / 9.0);
        tr.data[0].emplace_back(t, 0);
        tr.data[1].emplace_back(rise, 0);
        tr.data[2].emplace_back(1.0 - rise, 0);
        tr.data[3].emplace_back(1e-3 * (i + 1), 0);
    }
    ps.push_back(tr);
    // AC
    ps.push_back(mk("AC Analysis", true, {"frequency", "v(out)", "v(in)", "i(vdd)"},
                  {cvec({100, 1e3, 1e4, 1e5, 1e6}),
                   {{10, 0}, {9, -2}, {5, -5}, {1, -1}, {0.1, -0.2}},
                   cvec({1, 1, 1, 1, 1}),
                   cvec({1e-3, 1e-3, 5e-4, 2e-4, 1e-4})}));
    // Noise
    ps.push_back(mk("Noise Spectral Density Curves", false, {"frequency", "onoise_spectrum", "inoise_spectrum"}, {cvec({1e3, 1e4}), cvec({1e-8, 5e-9}), cvec({2e-9, 1e-9})}));
    ps.push_back(mk("Integrated Noise", false, {"v(onoise_total)", "v(inoise_total)"}, {cvec({1e-6}), cvec({2e-7})}));
    // STB (crosses 0 dB around 1 MHz and -180 deg before 10 MHz)
    ps.push_back(mk("Stability Analysis", true, {"frequency", "loopgain"},
                  {cvec({1e2, 1e4, 1e6, 5e6, 1e7}), {{100, 0}, {10, -10}, {1, -1}, {-0.5, -0.1}, {-0.2, 0.05}}}));
    // SP
    ps.push_back(mk("SP Analysis", true, {"frequency", "s_1_1", "y_1_1", "z_1_1", "nf", "nfmin", "rn", "sopt"},
                  {cvec({1e9, 2e9}), {{0.2, -0.1}, {0.3, -0.2}}, {{0.02, 0.01}, {0.03, 0.02}},
                   {{50, 10}, {45, 15}}, cvec({1.8, 2.1}), cvec({1.2, 1.4}), cvec({15, 16}),
                   {{0.1, 0.05}, {0.12, 0.06}}}));
    // PZ
    ps.push_back(mk("Pole-Zero Analysis", true, {"pole(1)", "pole(2)", "zero(1)"},
                  {cvec({-6.283e6}), cvec({-6.283e7}), cvec({6.283e7})}));
    // PSS
    ps.push_back(mk("Periodic Steady State", false, {"time", "v(out)"}, {cvec({0, 1e-9, 2e-9}), cvec({0.0, 1.0, 0.0})}));
    ps.push_back(mk("PSS Harmonics", true, {"frequency", "v(out)"}, {cvec({0, 1e9, 2e9}), {{0.5, 0}, {1.0, 0}, {0.1, 0}}}));
    // PAC sideband 0
    ps.push_back(mk("PAC Sideband 0", true, {"frequency", "v(out)"}, {cvec({1e6, 2e6}), {{0.8, -0.1}, {0.6, -0.2}}}));
    // PNoise
    ps.push_back(mk("Periodic Noise", false, {"frequency", "onoise_spectrum"}, {cvec({1e3, 1e4}), cvec({3e-8, 2e-8})}));
    // HB
    ps.push_back(mk("HB Spectrum", true, {"frequency", "v(out)"}, {cvec({0, 1e9, 2e9}), {{0.5, 0}, {0.9, 0.1}, {0.05, 0}}}));
    ps.push_back(mk("HB Time", false, {"time", "v(out)"}, {cvec({0, 5e-10, 1e-9}), cvec({0.0, 0.9, 0.0})}));
    return ps;
}

}  // namespace

int main(int argc, char** argv) {
    QApplication qapp(argc, argv);
    app::Theme::apply(qapp, app::Theme::Mode::Dark);

    const std::vector<sim::Plot> plots = makeGoldenPlots();
    const sim::Lookup lookup = sim::resultsLookup(plots);

    // 1. Every function in EVERY analysis emits an expression evaluable by sim::evaluate()
    for (const QString& ana : app::directPlotAnalyses()) {
        const auto funcs = app::directPlotFunctionsFor(ana);
        check(!funcs.isEmpty(), QString("analysis %1 has valid functions").arg(ana));
        for (const app::DirectPlotFunction& f : funcs) {
            app::DirectPlotRequest r;
            r.analysisType = ana;
            r.functionId = f.id;
            r.modifier = f.defaultModifier;
            r.portI = 1;
            r.portJ = 1;
            r.harmonic = 1;
            r.sideband = 0;
            r.paramA = f.paramADefault;
            if (f.id == "stb_loop" || f.id == "stb_pm" || f.id == "stb_gm") r.primaryTarget = "loopgain";
            else if (f.id == "vn_density" || f.id == "vn_total") r.primaryTarget = "out";
            else if (f.id == "sp_noise") r.primaryTarget = "nf";
            else if (f.id == "pz_all") r.primaryTarget = "pole";
            else if (f.id == "tran_fall") r.primaryTarget = "fall_out";
            else if (f.targetIsSource) r.primaryTarget = "vdd";
            else r.primaryTarget = "out";
            if (f.needsSecondTarget) r.secondaryTarget = "in";

            QString expr, err;
            const bool built = app::buildDirectPlotExpression(r, &expr, &err);
            check(built, QString("build %1/%2: %3").arg(ana, f.id, err));
            if (!built) continue;
            try {
                const sim::Wave w = sim::evaluate(expr.toStdString(), lookup);
                check(!w.y.empty() && std::isfinite(std::abs(w.y.front())), QString("eval %1 => finite").arg(expr));
            } catch (const std::exception& ex) {
                check(false, QString("sim::evaluate(%1) threw: %2").arg(expr, ex.what()));
            }
            // JSON round-trip check
            app::DirectPlotRequest rt;
            check(app::DirectPlotRequest::fromJson(r.toJson(), &rt, &err), QString("JSON round-trip %1: %2").arg(f.id, err));
        }
    }

    // 2. Fail-closed cross-analysis misuse checks
    {
        QString expr, err;
        app::DirectPlotRequest bad;
        bad.analysisType = "tran";
        bad.functionId = "sp_param";
        check(!app::buildDirectPlotExpression(bad, &expr, &err), "SP rejected on tran");

        bad.analysisType = "dc";
        bad.functionId = "stb_pm";
        bad.primaryTarget = "loopgain";
        check(!app::buildDirectPlotExpression(bad, &expr, &err), "phaseMargin rejected on dc");

        bad.analysisType = "pss";
        bad.functionId = "pss_harm_k";
        bad.primaryTarget = "out";
        bad.harmonic = -1;
        check(!app::buildDirectPlotExpression(bad, &expr, &err), "negative harmonic rejected");
    }

    // 3. DirectPlotPanel UI, dynamic filtering, signal emission, dark+light renders
    {
        app::DirectPlotPanel panel;
        app::DirectPlotContext ctx;
        ctx.availableAnalyses = {"ac", "tran", "sp", "stb"};
        ctx.nodes = {"out", "in"};
        ctx.sources = {"vdd"};
        panel.setContext(ctx);
        panel.resize(760, 620);
        panel.show();
        qapp.processEvents();

        panel.setAnalysis("sp");
        const QStringList spIds = panel.visibleFunctionIds();
        check(spIds.contains("sp_param") && !spIds.contains("tran_rise"), "SP shows sp_param and hides tran_rise");

        panel.setAnalysis("ac");
        const QStringList acIds = panel.visibleFunctionIds();
        check(acIds.contains("v_ac") && !acIds.contains("sp_param"), "AC shows v_ac and hides sp_param");

        panel.primaryTargetEdit()->setText("");
        qapp.processEvents();
        check(!panel.plotButton()->isEnabled() && !panel.addOutputButton()->isEnabled(), "blank target disables Plot and Add");

        QString gotExpr, gotOut;
        app::DirectPlotMode gotMode = app::DirectPlotMode::Replace;
        QObject::connect(&panel, &app::DirectPlotPanel::plotRequested, [&](const QString& e, app::DirectPlotMode m, const app::DirectPlotRequest&) {
            gotExpr = e;
            gotMode = m;
        });
        QObject::connect(&panel, &app::DirectPlotPanel::addOutputRequested, [&](const QString& n, const QString& e, const app::DirectPlotRequest&) {
            gotOut = n + "=" + e;
        });
        panel.primaryTargetEdit()->setText("out");
        panel.outputNameEdit()->setText("gain_db");
        qapp.processEvents();
        check(panel.plotButton()->isEnabled(), "valid target re-enables Plot");
        panel.plotButton()->click();
        panel.addOutputButton()->click();
        check(gotExpr.contains("VF(out)") && gotMode == app::DirectPlotMode::Append, "plotRequested emitted VF(out)");
        check(gotOut.startsWith("gain_db="), "addOutputRequested emitted gain_db");

        const QJsonObject st = panel.stateJson();
        check(st.value("valid").toBool(), "stateJson valid=true");

        QImage darkImg(panel.size(), QImage::Format_ARGB32);
        panel.render(&darkImg);
        check(nonBgPixels(darkImg) > 5000, "dark render non-blank");

        app::Theme::apply(qapp, app::Theme::Mode::Light);
        qapp.processEvents();
        QImage lightImg(panel.size(), QImage::Format_ARGB32);
        panel.render(&lightImg);
        check(diffPixels(darkImg, lightImg) > 5000, "dark and light renders differ");
    }

    std::cout << "PASS=" << g_pass << " FAIL=" << g_fail << "\n";
    return g_fail == 0 ? 0 : 1;
}
