// test_api: nothing in the window without its command. One of each tool is opened; every menu item and button in it, and in the
// shell, must name a command that exists. A new control with no API fails here. docs/api.md must list every command:
// OpenVLSI --dump-api docs/api.md regenerates it.
#include "app/ade_explorer.h"
#include "app/implement.h"
#include "app/layout_viewer.h"
#include "app/shell.h"
#include "app/test_stage.h"
#include "app/verify_stage.h"

#include <QApplication>
#include <QDockWidget>
#include <QFile>
#include <QJsonArray>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QSettings>
#include <QToolBar>
#include <QToolButton>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <unistd.h>

#ifndef OPENVLSI_SOURCE
#error "built with the source directory, for docs/api.md"
#endif

static int g_fail = 0;
static void check(bool ok, const std::string& what) {
    std::printf("  [%s] %s\n", ok ? "PASS" : "FAIL", what.c_str());
    if (!ok) ++g_fail;
}

int main(int argc, char** argv) {
    QApplication qapp(argc, argv);
    QApplication::setOrganizationName("OpenVLSI-test");
    QSettings().clear();
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / ("apitest" + std::to_string(::getpid()));
    fs::remove_all(dir);
    fs::create_directories(dir);
    fs::current_path(dir);
    {
        app::Theme::apply(qapp, app::Theme::Mode::Dark);
        app::Session session(QString::fromStdString((dir / "openvlsi.libs").string()));
        app::Shell shell(session);
        const auto must = [&](const QString& c, const QJsonObject& a) {
            const cmd::Result r = session.call(c, a);
            if (!r.ok) std::printf("  (%s: %s)\n", c.toUtf8().constData(), r.error.toUtf8().constData());
            return r.ok;
        };
        must("library_create", {{"library", "l"}, {"path", "l.oalib"}});
        must("cell_create", {{"library", "l"}, {"cell", "c"}});
        for (const auto& [view, type] : {std::pair{"schematic", "schematic"}, {"symbol", "symbol"}, {"layout", "layout"}, {"ade", "maestro"}, {"verify", "verifier"}}) {
            must("view_create", {{"library", "l"}, {"cell", "c"}, {"view", view}, {"type", type}});
            must("editor_open", {{"library", "l"}, {"cell", "c"}, {"view", view}});
        }
        // A run of each stage, so their tabs open: records written by hand, as test_implement does
        const auto writeRecord = [&](const fs::path& d, const QString& json) {
            fs::create_directories(d);
            std::ofstream(d / "run.json") << json.toStdString();
        };
        writeRecord(dir / "implementation" / "g" / "run.1", R"({"run":"g/run.1","design":"g","top":"g","platform":"ihp-sg13g2","state":"done","stage":null,"stages":[],"pid":1,"started":1})");
        writeRecord(dir / "testing" / "t" / "run.1", R"({"run":"t/run.1","name":"t","kind":"testbench","level":"rtl","state":"done","passed":true,"started":1})");
        must("flow_view", {{"run", "g/run.1"}});
        must("test_view", {{"run", "t/run.1"}});
        must("timing_view", {{"run", "g/run.1"}});
        must("power_view", {{"run", "g/run.1"}});
        std::ofstream(dir / "a.v") << "module a; endmodule\n";
        must("rtl_open", {{"file", QString::fromStdString((dir / "a.v").string())}});
        must("kit_view", {{"kit", "ihp-sg13g2"}});
        must("layout_tech_set", {{"library", "l"}, {"tech", "sg13g2"}});
        must("layout_shape_add", {{"library", "l"}, {"cell", "c"}, {"layer", "Metal1"}, {"kind", "rect"}, {"points", QJsonArray{QJsonArray{0, 0}, QJsonArray{1000, 1000}}}});
        const cmd::Result ship = session.call("ship_view", {{"library", "l"}, {"cell", "c"}});
        check(ship.ok && ship.value.toObject()["lines"].toArray().size() > 10, "Ship It opens with what is asked of a layout");
        must("ui_library_manager", {});

        // Open and exercise all 5 new Academy/Design-Flow workbenches & real-flow testing APIs
        check(must("analog_lib_install", {}), "analog_lib_install succeeds");
        const cmd::Result rPhys = session.call("ui_physics_visualizer", {
            {"arch", 2}, {"tab", 4}, {"clearLive", true},
            {"mosOp", QJsonObject{{"name", "MN1"}, {"cell", "nmos"}, {"vgs", 0.8}, {"vds", 0.9}, {"id", 0.001}, {"gm", 0.005}, {"region", "saturation"}}},
            {"flowReport", QJsonObject{{"area_um2", 120000.0}, {"power_w", 0.15}, {"wns", 0.3}, {"clock_period_ns", 2.0}, {"instances", 4000}}}
        });
        check(rPhys.ok && rPhys.value.toObject()["liveOpSource"].toString().contains("MN1") &&
                  rPhys.value.toObject()["liveFlowSource"].toString().contains("flow_report"),
              "ui_physics_visualizer testing API applies real .op and flow_report overlays");

        const cmd::Result rMan = session.call("ui_manual_soc_workbench", {
            {"policy", "manual_only"}, {"library", "api_manual_soc"}, {"scaffold", true},
            {"tool", "wire"}, {"activeLayer", "M3"},
            {"addPin", QJsonObject{{"name", "RST_N"}, {"layer", "M3"}, {"x", 30}, {"y", 600}}},
            {"addWire", QJsonObject{{"net", "axi_cpu_npu"}, {"layer", "M3"}, {"widthUm", 6}, {"busBits", 4}, {"shielded", true},
                                    {"points", QJsonArray{QJsonArray{510, 820}, QJsonArray{560, 820}}}}},
            {"commit", true}, {"tab", 0}
        });
        check(rMan.ok && rMan.value.toObject()["policy"].toString() == "manual_only" &&
                  !rMan.value.toObject()["autoPlaceAllowed"].toBool() &&
                  rMan.value.toObject()["tool"].toString() == "wire" &&
                  rMan.value.toObject()["activeLayer"].toString() == "M3" &&
                  rMan.value.toObject()["routedNets"].toInt() >= 4,
              "ui_manual_soc_workbench testing API drives tool, layer, wire/pin, commit, and enforces Manual-Only lock");

        const cmd::Result r3d = session.call("ui_layout_3d", {
            {"library", "api_manual_soc"}, {"cell", "soc_top"}, {"view", "layout"},
            {"tab", 1}, {"excitedBar", 0},
            {"exportEmDir", QString::fromStdString((dir / "em_api").string())},
            {"sendToSiLengthUm", 1000.0}
        });
        check(r3d.ok && r3d.value.toObject()["shapes3D"].toInt() >= 35 && r3d.value.toObject()["emExportOk"].toBool(),
              "ui_layout_3d testing API extrudes committed manual SoC, exports Palace EM, and hands MoM R/C to SI Eye");

        const cmd::Result rSi = session.call("si_eye_state", {});
        check(rSi.ok && rSi.value.toObject()["dataSource"].toString().contains("MoM"),
              "si_eye_state reflects live MoM R/C parasitics forwarded from ui_layout_3d");
        check(must("ui_si_eye_analyzer", {{"resetAnalytical", true}, {"zLoadOhm", 50.0}}),
              "ui_si_eye_analyzer resetAnalytical and zLoadOhm API work");

        const cmd::Result rFpga = session.call("ui_fpga_workbench", {
            {"reset", true}, {"switches", 5}, {"stepCycles", 4}, {"tab", 1},
            {"topModule", "soc_top"}, {"targetBoard", "ecp5_ulx3s"},
            {"exportDir", QString::fromStdString((dir / "fpga_api").string())}
        });
        check(rFpga.ok && rFpga.value.toObject()["cycle"].toInt() == 4 && rFpga.value.toObject()["exportOk"].toBool(),
              "ui_fpga_workbench testing API drives board reset/step and FPGA export");

        const cmd::Result locWin = session.call("ui_locate", {{"kind", "window"}, {"text", "Manual Full-Custom SoC"}});
        check(locWin.ok && locWin.value.toObject()["width"].toInt() > 500,
              "ui_locate locates floating workbench windows by title");

        const cmd::Result expProg = session.call("lesson_progress_export", {});
        check(expProg.ok && must("lesson_progress_import", {{"snapshot", expProg.value.toObject()}}),
              "lesson_progress_export/import round-trips cleanly");

        const auto audit = [&](QWidget* w, const QString& name) {
            std::set<QString> missing, unknown;
            for (QAction* a : w->findChildren<QAction*>()) {
                if (a->isSeparator() || a->text().isEmpty() || a->menu()) continue;
                // A dock's or toolbar's own show-me entry: no menu offers it, and its panel has its commands
                if (auto* dock = qobject_cast<QDockWidget*>(a->parent()); dock && a == dock->toggleViewAction()) continue;
                if (auto* bar = qobject_cast<QToolBar*>(a->parent()); bar && a == bar->toggleViewAction()) continue;
                const QString api = a->property("api").toString();
                if (api.isEmpty()) missing.insert(QString(a->text()).remove('&'));
                else if (!session.registry().find(api)) unknown.insert(api);
            }
            for (QPushButton* b : w->findChildren<QPushButton*>()) {
                if (b->text().isEmpty()) continue;
                const QString api = b->property("api").toString();
                if (api.isEmpty()) missing.insert(b->text());
                else if (!session.registry().find(api)) unknown.insert(api);
            }
            check(missing.empty(), (name + ": every control names its command" + (missing.empty() ? QString() : ": missing " + QStringList(missing.begin(), missing.end()).join(", "))).toStdString());
            check(unknown.empty(), (name + ": every command named exists" + (unknown.empty() ? QString() : ": no " + QStringList(unknown.begin(), unknown.end()).join(", "))).toStdString());
        };
        audit(&shell, "the whole window (including all 5 new workbenches)");
        // Cleanly hide floating workbenches via visible:false testing API
        for (const char* wb : {"ui_physics_visualizer", "ui_layout_3d", "ui_si_eye_analyzer", "ui_fpga_workbench", "ui_manual_soc_workbench"})
            check(must(wb, {{"visible", false}}), std::string(wb) + " visible:false hides cleanly");
        for (int k = 0; k < shell.tabs()->count(); ++k) audit(shell.tabs()->widget(k), shell.tabs()->tabText(k));
        audit(shell.ciw(), "the command window");
        check(shell.tabs()->count() >= 8, "one of each tool was open: " + std::to_string(shell.tabs()->count()) + " tabs");

        // Accessibility: every control and every canvas a screen reader meets says what it is
        QStringList unnamed;
        for (QWidget* w : shell.findChildren<QWidget*>()) {
            const auto* tool = qobject_cast<QToolButton*>(w);
            const bool custom = w->inherits("app::LayoutCanvas") || w->inherits("app::Canvas") || w->inherits("app::Plot") || w->inherits("app::DigitalWaves") || w->inherits("app::StagePipeline");
            if ((tool && tool->text().isEmpty() && !tool->objectName().startsWith("qt_") && !w->inherits("QTabBar") && !QString(w->parent()->metaObject()->className()).startsWith("QTab") && !qobject_cast<QLineEdit*>(w->parent())) || custom)
                if (w->accessibleName().isEmpty()) unnamed << QString(w->metaObject()->className());
        }
        check(unnamed.isEmpty(), ("every icon button and canvas has an accessible name" + (unnamed.isEmpty() ? QString() : ": " + unnamed.join(", "))).toStdString());

        // Each command's description and schema are what a client reads
        std::set<QString> unexplained;
        for (const auto* c : session.registry().commands())
            if (c->description.size() < 8 || c->params["type"] != "object") unexplained.insert(c->name);
        check(unexplained.empty(), "every command describes itself");

        QFile doc(QString(OPENVLSI_SOURCE) + "/docs/api.md");
        const bool readable = doc.open(QIODevice::ReadOnly);
        check(readable, "docs/api.md exists");
        const QString text = QString::fromUtf8(doc.readAll());
        QStringList absent;
        for (const auto* c : session.registry().commands())
            if (!text.contains("### `" + c->name + "`")) absent << c->name;
        check(absent.isEmpty(), ("docs/api.md lists every command (OpenVLSI --dump-api docs/api.md)" + (absent.isEmpty() ? QString() : ": missing " + absent.join(", "))).toStdString());
    }
    QSettings().clear();
    fs::current_path(fs::temp_directory_path());
    fs::remove_all(dir);
    std::printf(g_fail ? "FAILED (%d)\n" : "OK\n", g_fail);
    return g_fail ? 1 : 0;
}
