// test_lessons: the lessons work. Each one is done from an empty workspace by its own "Do it for me": every step reads as not done before and done after, and its places are in the
// window. Whoever does a step another way has done it. A lesson touches nothing but its own library, and each kind of mistake in a lesson's file is refused with its place.
// `test_lessons flow` does those that run the digital flow; without the PDK (datasets/) or the tools (~/eda) what needs them is skipped, and says so.
#include "app/lesson_panel.h"
#include "app/shell.h"
#include "app/theme.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMenu>
#include <QMenuBar>
#include <QPushButton>
#include <QSettings>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <unistd.h>

namespace fs = std::filesystem;

static int g_fail = 0;
static void check(bool ok, const QString& what) {
    std::printf("  [%s] %s\n", ok ? "PASS" : "FAIL", what.toUtf8().constData());
    std::fflush(stdout);
    if (!ok) ++g_fail;
}

struct Window {
    explicit Window(const fs::path& dir) : session(QString::fromStdString((dir / "openvlsi.libs").string())), shell(session) { shell.show(); }
    QJsonValue operator()(const char* command, const QJsonObject& args = {}) {
        const cmd::Result r = session.call(command, args);
        if (!r.ok) check(false, QString(command) + ": " + r.error);
        return r.value;
    }
    QString refused(const char* command, const QJsonObject& args = {}) { return session.call(command, args).error; }
    QJsonObject state() { return (*this)("lesson_check").toObject(); }
    app::Session session;
    app::Shell shell;
};

static bool until(int seconds, const std::function<bool()>& what) {
    QElapsedTimer t;
    for (t.start(); t.elapsed() < seconds * 1000;) {
        if (what()) return true;
        QApplication::processEvents(QEventLoop::AllEvents, 50);
        ::usleep(20000);
    }
    return what();
}

// The menu the places name holds the item they name, and the outline goes from the one to the other as it opens
static QString placesProblem(Window& w, const QJsonArray& places) {
    const QJsonObject at = w("lesson_point").toObject();
    if (at["at"].isNull()) return "nothing of " + QString::fromUtf8(QJsonDocument(places).toJson(QJsonDocument::Compact)) + " is in the window";
    for (int k = 0; k + 1 < places.size(); ++k) {
        if (places[k].toObject()["kind"] != "menu" || places[k + 1].toObject()["kind"] != "menu_item") continue;
        const QString title = places[k].toObject()["text"].toString(), item = places[k + 1].toObject()["text"].toString();
        QMenu* menu = nullptr;
        for (QAction* a : w.shell.menuBar()->actions()) if (QString(a->text()).remove('&') == title) menu = a->menu();
        if (!menu) return "there is no menu " + title;
        menu->popup(w.shell.mapToGlobal(QPoint(50, 50)));
        const QJsonObject open = w("lesson_point").toObject()["at"].toObject();
        menu->close();
        if (open["place"].toObject()["text"] != item) return "the menu " + title + " has no " + item + " to be outlined";
    }
    return {};
}

static void whole(Window& w, const QString& id) {
    std::printf("%s, by its own commands\n", id.toUtf8().constData());
    QJsonObject s = w("lesson_start", {{"lesson", id}}).toObject();
    if (s.contains("needs")) {
        QStringList lacks;
        for (const auto& n : s["needs"].toArray()) lacks << n.toObject()["say"].toString();
        std::printf("  SKIP: %s\n", lacks.join("; ").toUtf8().constData());
        w("lesson_stop");
        return;
    }
    const QJsonArray titles = s["steps"].toArray();
    for (int k = 0; k < titles.size(); ++k) {
        s = w.state();
        const QString before = s["not_yet"].toString();
        if (!(s["step"].toInt() == k && !before.isEmpty())) return check(false, QString("step %1, %2, reads as not done before: the lesson is at %3").arg(k + 1).arg(titles[k].toString()).arg(s["step"].toInt()));
        const QString lost = placesProblem(w, w.shell.learn()->lessons().places());
        if (!lost.isEmpty()) check(false, titles[k].toString() + ": " + lost);
        const cmd::Result done = w.session.call("lesson_do");
        const bool moved = done.ok && until(120, [&] { return w.state()["step"].toInt() > k; });
        check(moved && w.state()["step"].toInt() == k + 1, QString("%1. %2: not done (%3), then done %4").arg(k + 1).arg(titles[k].toString(), before, done.ok ? moved ? "" : "is still not: " + w.state()["not_yet"].toString() : done.error));
        if (!moved) return;
    }
    check(w.state()["done"].toBool(), "the lesson is done");
    w("lesson_stop");
}

// ── Mistakes in a file, each refused with its place ──
static void mistakes(Window& w, const fs::path& dir) {
    std::printf("A lesson's file, and what may be wrong with it\n");
    const QJsonObject good = QJsonDocument::fromJson(R"({
        "title": "Small", "about": "A cell and a [[net]].", "minutes": 1, "library": "lesson_small", "process": "sg13g2", "words": {"stub": "a short wire"},
        "names": {"cells": {"read": "cell_list", "arguments": {"library": "{library}"}, "at": [0]}},
        "drawings": {"part": {"instances": [{"name": "R1", "master": "analogLib/res/symbol", "at": [0, 0]}]}},
        "steps": [
            {"title": "One", "do": "Make a cell.", "why": "A [[stub]].", "look": "It is there.", "view": "a/schematic",
             "show": [{"kind": "menu", "text": "File"}],
             "done": [{"read": "cell_list", "arguments": {"library": "{library}"}, "holds": "a", "say": "there is no cell a."}],
             "run": [{"command": "cell_create", "arguments": {"library": "{library}", "cell": "a", "type": "schematic"}}]},
            {"title": "Two", "do": "Draw.", "why": "So.", "look": "There.",
             "show": [{"kind": "menu", "text": "File"}],
             "done": [{"circuit": {"view": "a/schematic", "devices": [{"cell": "res", "joins": {"PLUS": "x"}, "params": {"r": ["1", "2k"]}}], "named": ["x"]}, "say": "no resistor"}],
             "run": [{"draw": "a/schematic", "parts": ["part"]}, {"clear": "a/schematic"}]}]})").object();
    fs::create_directories(dir / "elsewhere");
    const fs::path file = dir / "elsewhere" / "small.json";
    const auto problems = [&](const QByteArray& text) {
        std::ofstream(file) << text.toStdString();
        QStringList out;
        for (const auto& p : w("lesson_file_check", {{"file", QString::fromStdString(file.string())}}).toArray()) out << p.toString();
        return out;
    };
    const QStringList none = problems(QJsonDocument(good).toJson());
    check(none.isEmpty(), "a small lesson has none: " + none.join(" | "));

    // {the place of a value, what it becomes (undefined: taken out), what is said}
    using Way = std::vector<QVariant>;
    struct Mistake { Way at; QJsonValue value; QString said; };
    const QJsonValue gone = QJsonValue::Undefined;
    const std::vector<Mistake> all = {
        {{"title"}, gone, "title is missing"},
        {{"tittle"}, "x", "tittle is not known here"},
        {{"minutes"}, "ten", "minutes is not a number"},
        {{"library"}, "my library", "library is a name of letters, digits and _"},
        {{"design"}, "9x", "design is a name of letters"},
        {{"needs"}, QJsonArray{"a-kiln"}, "needs names a-kiln, which needs.json does not say"},
        {{"about"}, "A [[flux]].", "about marks [[flux]], which no words explain"},
        {{"names", "cells", "read"}, "cell_lst", "names.cells.read is cell_lst, and there is no such command"},
        {{"names", "cells", "arguments", "library"}, "{cells}", "names.cells is found by way of itself"},
        {{"drawings", "part", "shapes"}, QJsonArray(), "drawings.part.shapes is not known here"},
        {{"steps"}, gone, "steps is missing"},
        {{"steps"}, QJsonArray(), "steps has none"},
        {{"steps", 0, "why"}, gone, "steps[0].why is missing"},
        {{"steps", 0, "view"}, "a", "steps[0].view is a cell and its view"},
        {{"steps", 0, "show"}, gone, "steps[0].show is missing"},
        {{"steps", 0, "show", 0, "kind"}, "knob", "steps[0].show[0].kind is knob (known: "},
        {{"steps", 0, "show", 0, "text"}, gone, "steps[0].show[0].text is missing"},
        {{"steps", 0, "show", 0, "kind"}, "editor_point", "steps[0].show[0].x is missing"},
        {{"steps", 0, "done"}, gone, "steps[0].done is missing"},
        {{"steps", 0, "done", 0, "say"}, gone, "steps[0].done[0].say is missing"},
        {{"steps", 0, "done", 0, "read"}, "cell_delete", "steps[0].done[0].read is cell_delete, which does something"},
        {{"steps", 0, "done", 0, "read"}, "editor_state", "steps[0].done[0].read is editor_state, which does something"},
        {{"steps", 0, "done", 0, "read"}, gone, "steps[0].done[0] is a read or a circuit"},
        {{"steps", 0, "done", 0, "arguments", "library"}, gone, "steps[0].done[0].arguments.library: required (cell_list)"},
        {{"steps", 0, "done", 0, "arguments", "libary"}, "x", "steps[0].done[0].arguments.libary: unknown parameter"},
        {{"steps", 0, "done", 0, "arguments", "library"}, "{libary}", "steps[0].done[0].arguments has {libary}, which is not known (known: library, cells)"},
        {{"steps", 0, "done", 0, "at"}, "x", "steps[0].done[0].at is not a list"},
        {{"steps", 0, "done", 0, "at"}, QJsonArray{true}, "steps[0].done[0].at holds a name, a number"},
        {{"steps", 0, "done", 0, "is"}, 1, "steps[0].done[0] asks one thing"},
        {{"steps", 0, "done", 0, "holds"}, gone, "steps[0].done[0] asks one thing"},
        {{"steps", 0, "run"}, gone, "steps[0].run is missing"},
        {{"steps", 0, "run", 0, "command"}, "cell_make", "steps[0].run[0].command is cell_make, and there is no such command"},
        {{"steps", 0, "run", 0, "command"}, "lesson_do", "steps[0].run[0].command is a lesson's own"},
        {{"steps", 0, "run", 0, "arguments", "cell"}, 5, "steps[0].run[0].arguments.cell: expected string (cell_create)"},
        {{"steps", 0, "run", 0, "try"}, "yes", "steps[0].run[0].try is not true or false"},
        {{"steps", 0, "run", 0, "clear"}, "a/schematic", "steps[0].run[0] is a command, a draw or a clear"},
        {{"steps", 1, "done", 0, "circuit", "view"}, "a", "steps[1].done[0].circuit.view is a cell and its view"},
        {{"steps", 1, "done", 0, "circuit", "devices"}, gone, "steps[1].done[0].circuit.devices is missing"},
        {{"steps", 1, "done", 0, "circuit", "devices", 0, "cell"}, gone, "steps[1].done[0].circuit.devices[0].cell is missing"},
        {{"steps", 1, "done", 0, "circuit", "devices", 0, "swap"}, QJsonArray{"A", "B"}, "steps[1].done[0].circuit.devices[0].swap is two of its pins"},
        {{"steps", 1, "done", 0, "circuit", "devices", 0, "params", "r"}, "1k", "steps[1].done[0].circuit.devices[0].params gives r a least and a most"},
        {{"steps", 1, "done", 0, "circuit", "named"}, QJsonArray{"y"}, "steps[1].done[0].circuit.named has y, which none of its devices joins"},
        {{"steps", 1, "run", 0, "parts"}, QJsonArray{"wires"}, "steps[1].run[0].parts has wires, which drawings does not"},
        {{"steps", 1, "run", 1, "clear"}, "a", "steps[1].run[1].clear is a cell and its view"},
    };
    std::function<QJsonValue(const QJsonValue&, const Way&, size_t, const QJsonValue&)> put = [&](const QJsonValue& v, const Way& way, size_t k, const QJsonValue& to) -> QJsonValue {
        if (k == way.size()) return to;
        if (way[k].typeId() == QMetaType::Int) {
            QJsonArray a = v.toArray();
            a[way[k].toInt()] = put(a[way[k].toInt()], way, k + 1, to);
            return a;
        }
        QJsonObject o = v.toObject();
        o.insert(way[k].toString(), put(o.value(way[k].toString()), way, k + 1, to));  // an undefined value takes it out
        return o;
    };
    int caught = 0;
    for (const Mistake& m : all) {
        const QStringList said = problems(QJsonDocument(put(good, m.at, 0, m.value).toObject()).toJson());
        const bool right = std::any_of(said.begin(), said.end(), [&](const QString& s) { return s.startsWith(m.said); });
        caught += right;
        if (!right) check(false, "wanted: " + m.said + "; said: " + (said.isEmpty() ? QString("nothing") : said.join(" | ")));
    }
    check(caught == int(all.size()), QString("%1 kinds of mistake, each refused with its place").arg(caught));
    const QStringList text = problems("{\n  \"title\": \"Small\",\n  \"about\" \"x\"\n}\n");
    check(text.size() == 1 && text[0].startsWith("small.json line 3, column "), "text that is not JSON, with its line: " + text.join(" | "));

    // One in the workspace's own folder is a lesson as any other, and one with a mistake is listed and not begun
    fs::create_directories(dir / "lessons");
    std::ofstream(dir / "lessons" / "small.json") << QJsonDocument(good).toJson().toStdString();
    std::ofstream(dir / "lessons" / "broken.json") << QJsonDocument(put(good, {"steps", 0, "why"}, 0, gone).toObject()).toJson().toStdString();
    QJsonObject small, broken;
    for (const auto& l : w("lesson_list").toArray()) (l.toObject()["lesson"] == "small" ? small : l.toObject()["lesson"] == "broken" ? broken : *std::make_unique<QJsonObject>()) = l.toObject();
    check(small["where"] == "workspace" && small["problems"].toArray().isEmpty() && broken["problems"].toArray().size() == 1, "lessons/ beside the workspace is read, and what is wrong with one is in the list");
    check(w.refused("lesson_start", {{"lesson", "broken"}}).contains("steps[0].why is missing") && w.refused("lesson_start", {{"lesson", "nope"}}).contains("no lesson nope"), "one with a mistake is not begun, and says why");
    check(w.refused("lesson_do").contains("no lesson is open"), "nothing is done without a lesson");
}

// ── Done another way, begun again, and everyone else's work ──
static void otherwise(Window& w) {
    std::printf("Another way, from the start again, and other libraries\n");
    w("library_create", {{"library", "mine"}, {"process", "sg13g2"}});
    w("cell_create", {{"library", "mine"}, {"cell", "inv"}, {"type", "schematic"}});
    const QString mine = w("library_export", {{"library", "mine"}}).toString();
    w("lesson_start", {{"lesson", "inverter"}});
    w("lesson_do");
    const QJsonObject inv{{"library", "lesson_inverter"}, {"cell", "inv"}, {"view", "schematic"}};
    const auto add = [&](const char* command, QJsonObject args) {
        for (auto it = inv.begin(); it != inv.end(); ++it) args.insert(it.key(), it.value());
        w(command, args);
    };
    // The P-channel one first and below, the other on its back with source and drain changed over, everything joined by names alone
    add("instance_add", {{"master_library", "sg13g2"}, {"master_cell", "sg13_lv_pmos"}, {"name", "Mup"}, {"x", 0}, {"y", -1000}});
    add("instance_add", {{"master_library", "sg13g2"}, {"master_cell", "sg13_lv_nmos"}, {"name", "Q7"}, {"x", 1000}, {"y", 0}, {"orient", "MX"}});
    check(w.state()["step"].toInt() == 2, "two transistors under other names, elsewhere: placed");
    const auto name = [&](const char* net, int x, int y) { add("label_add", {{"name", net}, {"x", x}, {"y", y}}); };
    name("in", -100, -1000), name("in", 900, 0);
    name("out", 0, -900);  // the P-channel one's D
    name("vdd", 0, -1100), name("vdd", 100, -1000);
    name("out", 1000, 100);  // the N-channel one's S, upside down: it works the same
    name("vss", 1000, -100), name("vss", 1100, 0);
    check(w.state()["step"].toInt() == 3, QString("joined by names alone, source and drain changed over: wired (at step %1: %2)").arg(w.state()["step"].toInt() + 1).arg(w.state()["not_yet"].toString()));
    for (const auto& [pin, direction, x, y] : {std::tuple{"in", "output", 900, 0}, {"out", "input", 0, -900}, {"vdd", "inputOutput", 0, -1100}}) add("pin_add", {{"name", pin}, {"direction", direction}, {"x", x}, {"y", y}});
    check(w.state()["step"].toInt() == 3, "three pins of four: not done");
    add("pin_add", {{"name", "vss"}, {"direction", "inputOutput"}, {"x", 1000}, {"y", -100}});
    check(w.state()["step"].toInt() == 4, "the fourth: done");
    add("instance_set_params", {{"instance", "Mup"}, {"params", QJsonObject{{"w", "10u"}}}});
    check(w.state()["step"].toInt() == 4, "ten times as wide is not about twice");
    add("instance_set_params", {{"instance", "Mup"}, {"params", QJsonObject{{"w", "2.2u"}, {"ng", "2"}}}});
    check(w.state()["step"].toInt() == 5, "2.2u in two fingers is");

    // Half done by hand under the names the step's own commands use: they finish it all the same
    w("lesson_start", {{"lesson", "inverter"}, {"again", true}});
    check(w.state()["step"].toInt() == 0 && w("cell_list", {{"library", "lesson_inverter"}}).toArray().isEmpty(), "again: from the first step, and its library empty");
    w("lesson_do");
    add("instance_add", {{"master_library", "sg13g2"}, {"master_cell", "sg13_lv_nmos"}, {"name", "M1"}, {"x", 300}, {"y", 300}});
    w("lesson_do");
    check(w.state()["step"].toInt() == 2, "half of a step drawn by hand does not stand in the way of Do it for me");
    w("lesson_stop");
    check(w("lesson_state").toObject()["lesson"].isNull(), "left");
    check(w("lesson_start", {{"lesson", "inverter"}}).toObject()["step"].toInt() == 2, "and gone on with where it was");
    w("lesson_step", {{"step", 0}});
    check(w("lesson_state").toObject()["now"].toObject()["title"] == "A new schematic" && w("lesson_state").toObject()["step"].toInt() == 2, "an earlier step read again");
    w("lesson_stop");
    check(w("library_export", {{"library", "mine"}}).toString() == mine, "a library that is not the lesson's is as it was");

    w("library_create", {{"library", "lesson_layout"}});
    check(w.refused("lesson_start", {{"lesson", "layout"}}).contains("that this lesson did not make") && w.refused("lesson_start", {{"lesson", "layout"}, {"again", true}}).contains("that this lesson did not make"), "a library of a person's own under a lesson's name is not drawn over");
    w("library_undefine", {{"library", "lesson_layout"}});
    check(w.refused("lesson_start", {{"lesson", "layout"}}).contains("lesson_layout.oalib"), "nor is its file");
}

int main(int argc, char** argv) {
    QApplication qapp(argc, argv);
    QCoreApplication::setAttribute(Qt::AA_DontUseNativeMenuBar);
    QApplication::setOrganizationName("OpenVLSI-test");
    const bool flow = argc > 1 && std::string(argv[1]) == "flow";
    const fs::path dir = fs::temp_directory_path() / ("lessons" + std::to_string(::getpid()));  // no space: the flow's make
    fs::remove_all(dir);
    fs::create_directories(dir);
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, QString::fromStdString(dir.string()));
    qputenv("OPENVLSI_LESSONS", QByteArray::fromStdString((dir / "yours").string()));
    app::Theme::apply(qapp, app::Theme::Mode::Dark);
    const fs::path pdk = fs::path(SOC_DATASETS) / "pdk" / "ihp" / "ihp-sg13g2", osdi = fs::path(SOC_DATASETS) / "osdi" / "psp103.osdi";
    const bool devices = fs::exists(pdk / "libs.tech") && fs::exists(osdi);
    const QJsonObject install{{"pdk", "ihp-sg13g2"}, {"root", QString::fromStdString(pdk.string())}, {"osdi", QString::fromStdString(osdi.string())}};
    {
        Window w(dir);
        QStringList built;
        for (const auto& l : w("lesson_list").toArray()) {
            QStringList problems;
            for (const auto& p : l.toObject()["problems"].toArray()) problems << p.toString();
            if (!problems.isEmpty()) check(false, l.toObject()["lesson"].toString() + ": " + problems.join(" | "));
            built << l.toObject()["lesson"].toString();
        }
        check(built == QStringList{"inverter", "layout", "counter", "amplifier",
                                   "physics_mosfet", "scripting_tcl_python",
                                   "layout_3d_em", "si_eye_pex",
                                   "soc_m1_architecture", "soc_m1_mixed_signal", "fpga_glassbox_m1",
                                   "manual_soc_by_hand",
                                   "treespice_grad_mna_lu", "treespice_grad_rf_scale"},
              "the lessons that come with the app, in order, with nothing wrong in them: " + built.join(", "));
        if (flow) {
            whole(w, "counter");
        } else {
            mistakes(w, dir);
            std::printf("What is not installed\n");
            const QJsonObject lacks = w("lesson_start", {{"lesson", "inverter"}}).toObject();
            check(lacks["needs"].toArray().size() == 1 && lacks["needs"].toArray()[0].toObject()["how"].toString().contains("IHP-Open-PDK") && w("workspace_libraries").toArray().isEmpty(), "said before the lesson makes anything, with how to get it");
            check(w.refused("lesson_do").contains("cannot begin yet"), "and nothing is done until it is there");
            w("lesson_stop");
            // Run all 10 PDK-free OpenVLSI Academy lessons end-to-end
            for (const char* id : {"physics_mosfet", "scripting_tcl_python", "layout_3d_em", "si_eye_pex",
                                   "soc_m1_architecture", "soc_m1_mixed_signal", "fpga_glassbox_m1",
                                   "manual_soc_by_hand",
                                   "treespice_grad_mna_lu", "treespice_grad_rf_scale"}) {
                whole(w, id);
            }
            const QJsonObject exported = w("lesson_progress_export").toObject();
            const QJsonObject imported = w("lesson_progress_import", {{"snapshot", exported}}).toObject();
            check(exported["progress"].toObject().size() >= 9 && imported["imported"].toInt() >= 9,
                  "Academy progress export/import preserves completed lessons");
            if (!devices) {
                std::printf("  SKIP: no SG13G2 PDK in datasets/: the lessons that draw with it are not done\n");
            } else {
                w("lesson_start", {{"lesson", "inverter"}});
                w("pdk_install", install);
                check(until(10, [&] { return !w("lesson_state").toObject().contains("needs"); }), "once it is, the lesson begins by itself");
                w("lesson_stop");
                otherwise(w);
            }
        }
    }
    if (!flow && devices) {
        Window w(dir);  // another start of the app
        check(w("lesson_start", {{"lesson", "inverter"}}).toObject()["step"].toInt() == 2, "how far a lesson went is kept from one start of the app to the next");
        w("lesson_start", {{"lesson", "inverter"}, {"again", true}});
        w("lesson_stop");
        fs::remove(dir / "lesson_layout.oalib");
        // the example in docs/lessons.md is a lesson that works
        std::ifstream doc(OPENVLSI_SOURCE "/docs/lessons.md");
        const std::string text((std::istreambuf_iterator<char>(doc)), {});
        const size_t from = text.find("```json\n") + 8;
        std::ofstream(dir / "lessons" / "divider.json") << text.substr(from, text.find("```", from) - from);
        for (const char* id : {"divider", "inverter", "layout", "amplifier"}) whole(w, id);
    }
    fs::remove_all(dir);
    std::printf(g_fail ? "FAILED (%d)\n" : "OK\n", g_fail);
    return g_fail ? 1 : 0;
}
