#include "app/clock_lcm_view.h"
#include "app/theme.h"

#include <QApplication>
#include <QImage>
#include <QJsonArray>
#include <QJsonObject>
#include <QProcess>
#include <QTemporaryDir>

#include <cmath>
#include <iostream>

namespace {

int g_pass = 0;
int g_fail = 0;
void check(bool cond, const QString& msg) {
    if (cond) ++g_pass;
    else { ++g_fail; std::cerr << "FAIL: " << msg.toStdString() << "\n"; }
}

int nonBgPixels(const QImage& img) {
    if (img.isNull()) return 0;
    const QRgb bg = img.pixel(0, 0);
    int n = 0;
    for (int y = 0; y < img.height(); ++y) {
        const QRgb* r = reinterpret_cast<const QRgb*>(img.constScanLine(y));
        for (int x = 0; x < img.width(); ++x) if (r[x] != bg) ++n;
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

}  // namespace

int main(int argc, char** argv) {
    QApplication qapp(argc, argv);
    app::Theme::apply(qapp, app::Theme::Mode::Dark);

    // 1. Exact alignment math: 4 ns vs 6 ns => LCM = 12 ns, tightest setup window = 2.0 ns
    {
        app::ClockWaveformSpec a{"clk4", 4.0, 0.0, 0.5, 0.0, {}};
        app::ClockWaveformSpec b{"clk6", 6.0, 0.0, 0.5, 0.0, {}};
        const auto al = app::analyzeClockAlignment(a, b, 12.0);
        check(al.valid && std::fabs(al.setupWindow_ns - 2.0) < 1e-9, "4ns vs 6ns tightest window == 2.0ns");
    }

    // 2. ClockLcmView with ClockGraphModel (harmonic + async pairs) + SVG XML check + dark/light render
    {
        app::ClockGraphModel model;
        QString err;
        QJsonObject json{
            {"schemaVersion", 1},
            {"domains", QJsonArray{
                QJsonObject{{"name", "clk_a"}, {"period_ns", 10.0}},
                QJsonObject{{"name", "clk_b"}, {"period_ns", 15.0}},
                QJsonObject{{"name", "clk_async"}, {"period_ns", 13.333}},
            }},
            {"nodes", QJsonArray{
                QJsonObject{{"id", "ra"}, {"domain", "clk_a"}, {"kind", "root"}, {"arrival_ns", 0.0}},
                QJsonObject{{"id", "fa"}, {"domain", "clk_a"}, {"kind", "sink"}, {"parentId", "ra"}, {"arrival_ns", 0.5}},
                QJsonObject{{"id", "rb"}, {"domain", "clk_b"}, {"kind", "root"}, {"arrival_ns", 0.0}},
                QJsonObject{{"id", "fb"}, {"domain", "clk_b"}, {"kind", "sink"}, {"parentId", "rb"}, {"arrival_ns", 0.7}},
                QJsonObject{{"id", "rc"}, {"domain", "clk_async"}, {"kind", "root"}, {"arrival_ns", 0.0}},
                QJsonObject{{"id", "fc"}, {"domain", "clk_async"}, {"kind", "sink"}, {"parentId", "rc"}, {"arrival_ns", 0.3}},
            }},
            {"matrix", QJsonObject{
                {"domains", QJsonArray{"clk_a", "clk_b", "clk_async"}},
                {"crossings", QJsonArray{
                    QJsonObject{{"from", "clk_a"}, {"to", "clk_async"}, {"relation", "asynchronous"}, {"pathCount", 5}, {"isSafe", false}},
                }},
            }},
        };
        check(model.fromJson(json, &err), "model loaded: " + err);

        app::ClockLcmView view;
        view.setModel(&model);
        view.resize(820, 360);
        view.show();
        qapp.processEvents();

        view.selectPair("clk_a", "clk_b");
        check(!view.canvas()->ratio().isAsynchronous, "10ns/15ns is synchronous");
        check(std::fabs(view.canvas()->spanNs() - 30.0) < 1e-6, "LCM(10, 15) == 30ns");

        QImage darkImg(view.size(), QImage::Format_ARGB32);
        view.render(&darkImg);
        check(nonBgPixels(darkImg) > 4000, "dark render non-blank");

        view.selectPair("clk_a", "clk_async");
        check(view.canvas()->ratio().isAsynchronous, "clk_a/clk_async flagged asynchronous");
        check(view.stateJson().value("asynchronous").toBool(), "stateJson asynchronous=true");

        app::Theme::apply(qapp, app::Theme::Mode::Light);
        qapp.processEvents();
        QImage lightImg(view.size(), QImage::Format_ARGB32);
        view.render(&lightImg);
        check(diffPixels(darkImg, lightImg) > 4000, "light vs dark renders differ");

        QTemporaryDir dir;
        const QString svgPath = dir.filePath("lcm.svg");
        check(view.canvas()->saveSvgFile(svgPath, &err), "saveSvgFile: " + err);
        QProcess py;
        py.start("python3", {"-c", QString("import xml.etree.ElementTree as ET; ET.parse(\"%1\")").arg(svgPath)});
        py.waitForFinished(5000);
        check(py.exitCode() == 0, "exported LCM SVG parses as valid XML");
    }

    std::cout << "PASS=" << g_pass << " FAIL=" << g_fail << "\n";
    return g_fail == 0 ? 0 : 1;
}
