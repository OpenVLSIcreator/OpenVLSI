#include "app/clock_graph.h"
#include "app/selection_bus.h"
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

QJsonObject buildSampleGraph() {
    QJsonArray nodes;
    auto addNode = [&](const QString& id, const QString& kind, const QString& cell,
                       const QString& dom, const QString& parent, double arr, double slew) {
        nodes.append(QJsonObject{
            {"id", id}, {"name", id}, {"kind", kind}, {"cellType", cell},
            {"domain", dom}, {"parentId", parent}, {"arrival_ns", arr}, {"slew_ns", slew},
        });
    };
    // clk_core (10 ns): root -> buf -> icg -> 8 identical sinks + mux -> 2 sinks
    addNode("core_root", "root", "CLKSRC", "clk_core", "", 0.0, 0.05);
    addNode("core_b1", "buffer", "CLKBUF", "clk_core", "core_root", 0.20, 0.06);
    addNode("core_icg", "gate", "ICG", "clk_core", "core_b1", 0.35, 0.07);
    for (int i = 0; i < 8; ++i) {
        addNode(QString("core_ff_%1").arg(i), "sink", "DFF", "clk_core", "core_icg", 0.50 + i * 0.01, 0.04);
    }
    addNode("core_mux", "mux", "CLKMUX", "clk_core", "core_b1", 0.42, 0.08);
    addNode("core_crit", "sink", "DFF", "clk_core", "core_mux", 0.65, 0.05);
    addNode("core_alt", "sink", "DFF", "clk_core", "core_mux", 0.61, 0.05);

    // clk_div2 (20 ns generated)
    addNode("div_root", "divider", "CLKDIV2", "clk_div2", "", 0.15, 0.06);
    for (int i = 0; i < 4; ++i) {
        addNode(QString("div_ff_%1").arg(i), "sink", "DFF", "clk_div2", "div_root", 0.40 + i * 0.02, 0.05);
    }

    // clk_io (13.333 ns async)
    addNode("io_root", "root", "IOPAD", "clk_io", "", 0.0, 0.09);
    addNode("io_ff_0", "sink", "DFF", "clk_io", "io_root", 0.30, 0.07);

    QJsonArray domains{
        QJsonObject{{"name", "clk_core"}, {"period_ns", 10.0}},
        QJsonObject{{"name", "clk_div2"}, {"period_ns", 20.0}, {"masterDomain", "clk_core"}, {"divideBy", 2}},
        QJsonObject{{"name", "clk_io"}, {"period_ns", 13.333}},
    };
    QJsonArray crossings{
        QJsonObject{{"from", "clk_core"}, {"to", "clk_div2"}, {"pathCount", 42}, {"worstSlack_ns", 0.45}, {"relation", "generated"}, {"isSafe", true}},
        QJsonObject{{"from", "clk_core"}, {"to", "clk_io"}, {"pathCount", 12}, {"worstSlack_ns", -0.18}, {"relation", "asynchronous"}, {"isSafe", false}},
    };
    return QJsonObject{
        {"schemaVersion", 1},
        {"domains", domains},
        {"nodes", nodes},
        {"matrix", QJsonObject{{"domains", QJsonArray{"clk_core", "clk_div2", "clk_io"}}, {"crossings", crossings}}},
    };
}

}  // namespace

int main(int argc, char** argv) {
    QApplication qapp(argc, argv);
    app::Theme::apply(qapp, app::Theme::Mode::Dark);

    // 1. Model validation, metrics, cycle & non-finite rejection, JSON round-trip
    {
        app::ClockGraphModel m;
        QString err;
        check(m.fromJson(buildSampleGraph(), &err), "load sample graph: " + err);
        check(m.domains().size() == 3, "3 domains loaded");
        check(m.originalNodeCount() == 21, "21 original nodes loaded");
        check(m.sinkCount() == 15, "15 total sinks");
        const auto* core = m.findDomain("clk_core");
        check(core && std::fabs(core->minLatency_ns - 0.50) < 1e-9, "clk_core minLatency == 0.50");
        check(core && std::fabs(core->maxLatency_ns - 0.65) < 1e-9, "clk_core maxLatency == 0.65");
        check(core && std::fabs(core->skew_ns - 0.15) < 1e-9, "clk_core skew == 0.15");

        // Round-trip
        app::ClockGraphModel m2;
        check(m2.fromJson(m.toJson(), &err), "JSON round-trip: " + err);
        check(m2.originalNodeCount() == m.originalNodeCount(), "round-trip node count matches");

        // Cycle rejection
        app::ClockNode a, b;
        a.id = "a"; a.parentId = "b"; a.domain = "d";
        b.id = "b"; b.parentId = "a"; b.domain = "d";
        check(!m2.setGraph({a, b}, {}, {}, &err), "cycle rejected");
        check(m2.originalNodeCount() == 21, "failed setGraph leaves model intact");

        // Non-finite rejection
        app::ClockNode bad;
        bad.id = "bad"; bad.domain = "d"; bad.arrival_ns = std::numeric_limits<double>::quiet_NaN();
        check(!m2.setGraph({bad}, {}, {}, &err), "NaN arrival rejected");

        // flow_clock_tree format compatibility
        QJsonObject fct{{"clocks", QJsonArray{
            QJsonObject{{"clock", "sys"}, {"period_ns", 5.0}, {"nodes", QJsonArray{
                QJsonObject{{"name", "r"}, {"arrival_ns", 0.0}},
                QJsonObject{{"name", "f1"}, {"parent", 0}, {"arrival_ns", 0.3}, {"sink", true}},
                QJsonObject{{"name", "f2"}, {"parent", 0}, {"arrival_ns", 0.4}, {"sink", true}},
            }}}
        }}};
        app::ClockGraphModel mf;
        check(mf.fromFlowClockTreeJson(fct, &err), "fromFlowClockTreeJson: " + err);
        check(mf.sinkCount() == 2 && std::fabs(mf.findDomain("sys")->skew_ns - 0.1) < 1e-9, "flow_clock_tree skew == 0.1");
    }

    // 2. MetaCell collapse, expand, side-branch collapse, and period ratio helper
    {
        app::ClockGraphModel m;
        QString err;
        m.fromJson(buildSampleGraph(), &err);
        const int metaCount = m.collapseMetaCells(2);
        check(metaCount >= 3, QString("collapseMetaCells created >=3 groups, got %1").arg(metaCount));
        check(m.visibleNodeCount() < m.originalNodeCount(), "visible node count reduced after collapse");
        m.expandAll();
        check(m.visibleNodeCount() == m.originalNodeCount(), "expandAll restores exact original node count");

        check(m.collapseSideBranches("core_crit", &err), "collapseSideBranches on core_crit: " + err);
        check(m.isNodeVisible("core_root") && m.isNodeVisible("core_b1") && m.isNodeVisible("core_mux") && m.isNodeVisible("core_crit"),
              "spine stays visible");
        check(!m.isNodeVisible("core_ff_0"), "off-spine branch hidden");
        m.expandAll();

        const auto harm = m.computeDomainRatio("clk_core", "clk_div2");
        check(harm.valid && harm.isHarmonic && harm.ratioA == 2 && harm.ratioB == 1, "10ns/20ns harmonic 2:1");
        const auto asyncR = m.computeDomainRatio("clk_core", "clk_io");
        check(asyncR.valid && asyncR.isAsynchronous, "clk_core->clk_io declared async");
        const auto zeroR = app::ClockGraphModel::computePeriodRatio(0.0, 10.0);
        check(!zeroR.valid, "zero period rejected cleanly");
    }

    // 3. ClockGraphPanel UI, SelectionBus, offscreen renders, and SVG XML validation
    {
        app::SelectionBus bus;
        app::ClockGraphPanel panel;
        panel.setSelectionBus(&bus, "cts_run");
        QString err;
        check(panel.loadJson(buildSampleGraph(), &err), "panel.loadJson: " + err);
        panel.resize(1100, 720);
        panel.show();
        qapp.processEvents();

        check(panel.matrixWidget()->domainCount() == 3, "matrix shows 3 domains");
        panel.selectNode("core_crit");
        check(bus.count() >= 1 && bus.items().first().id == "core_crit", "SelectionBus received core_crit");

        QImage darkExpanded(panel.size(), QImage::Format_ARGB32);
        panel.render(&darkExpanded);
        check(nonBgPixels(darkExpanded) > 5000, "dark expanded render non-blank");

        panel.collapseMetaCells(2);
        qapp.processEvents();
        QImage darkCollapsed(panel.size(), QImage::Format_ARGB32);
        panel.render(&darkCollapsed);
        check(diffPixels(darkExpanded, darkCollapsed) > 500, "expanded vs collapsed renders differ");

        panel.setShowFlylines(false);
        qapp.processEvents();
        QImage noFly(panel.size(), QImage::Format_ARGB32);
        panel.render(&noFly);
        check(diffPixels(darkCollapsed, noFly) > 200, "flylines on vs off renders differ");

        app::Theme::apply(qapp, app::Theme::Mode::Light);
        panel.setShowFlylines(true);
        qapp.processEvents();
        QImage lightImg(panel.size(), QImage::Format_ARGB32);
        panel.render(&lightImg);
        check(diffPixels(darkCollapsed, lightImg) > 5000, "light vs dark renders differ");

        // SVG export + XML parse check
        QTemporaryDir dir;
        const QString svgPath = dir.filePath("clock_graph.svg");
        check(panel.saveSvgFile(svgPath, &err), "saveSvgFile: " + err);
        QProcess py;
        py.start("python3", {"-c", QString("import xml.etree.ElementTree as ET; ET.parse(%1)").arg("\"" + svgPath + "\"")});
        py.waitForFinished(5000);
        check(py.exitCode() == 0, "exported SVG parses as valid XML");
    }

    std::cout << "PASS=" << g_pass << " FAIL=" << g_fail << "\n";
    return g_fail == 0 ? 0 : 1;
}
