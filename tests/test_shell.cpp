// test_shell: the one window, offscreen. Tools open as tabs, not windows; only the active tool's menus and keys are live;
// the palette finds every command and view; a schema form runs a command and refuses a bad value; the theme is a command.
#include "app/navigator.h"
#include "app/palette.h"
#include "app/kit_view.h"
#include "app/netlist_view.h"
#include "app/shell.h"
#include "app/view_editor.h"

#include <QMenu>
#include <QApplication>
#include <QAbstractButton>
#include <QMessageBox>
#include <QTimer>
#include <QComboBox>
#include <QJsonArray>
#include <QLineEdit>
#include <QPushButton>
#include <QLabel>
#include <QLineEdit>
#include <QKeyEvent>
#include <QStatusBar>
#include <QToolButton>
#include <QSettings>
#include <QJsonDocument>
#include <QTreeWidgetItemIterator>
#include <QTableWidget>
#include <QTabWidget>
#include <QTreeWidget>

#include <cstdio>
#include <filesystem>
#include <string>
#include <tuple>
#include <unistd.h>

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
    const fs::path dir = fs::temp_directory_path() / ("shell test " + std::to_string(::getpid()));
    fs::remove_all(dir);
    fs::create_directories(dir);
    {
        app::Theme::apply(qapp, app::Theme::Mode::Dark);
        app::Session session(QString::fromStdString((dir / "openvlsi.libs").string()));
        app::Shell shell(session);
        check(shell.tabTitles() == QStringList{"Start"} && !shell.current(), "a session begins on the start page");

        const auto call = [&](const QString& c, QJsonObject a = {}) { return session.call(c, a); };
        check(call("library_create", {{"library", "analog"}, {"path", QString::fromStdString((dir / "analog.oadb").string())}}).ok, "library_create");
        check(call("cell_create", {{"library", "analog"}, {"cell", "amp"}}).ok && call("cell_create", {{"library", "analog"}, {"cell", "tb"}}).ok, "cell_create");
        for (const auto& [cell, view, type] : {std::tuple{"amp", "schematic", "schematic"}, {"tb", "schematic", "schematic"}, {"tb", "maestro", "maestro"}})
            check(call("view_create", {{"library", "analog"}, {"cell", cell}, {"view", view}, {"type", type}}).ok, std::string("view_create ") + cell + " " + view);

        QTreeWidget* tree = shell.navigator()->tree();
        QTreeWidgetItem* libsRoot = tree->topLevelItemCount() >= 4 ? tree->topLevelItem(0) : nullptr;
        QTreeWidgetItem* analogItem = libsRoot && libsRoot->childCount() == 1 ? libsRoot->child(0) : nullptr;
        check(libsRoot && libsRoot->text(0) == "Libraries" && analogItem && analogItem->text(0) == "analog" && analogItem->childCount() == 2,
              "the navigator follows the database");
        shell.navigator()->setFilter("tb");
        check(analogItem && analogItem->child(0)->isHidden() && !analogItem->child(1)->isHidden(), "the filter hides what does not match");
        shell.navigator()->setFilter("");
        check(shell.simulations()->tree()->topLevelItemCount() == 1, "the simulate panel lists the maestro view");
        check(shell.projectStore() && shell.workList() && shell.selectionBus() && shell.commandJournal(), "Batch C1 services are wired into the shell");

        // Tools open in tabs, inside the one window
        check(call("editor_open", {{"library", "analog"}, {"cell", "amp"}, {"view", "schematic"}}).ok, "editor_open amp");
        check(shell.tabTitles() == QStringList({"Start", "amp schematic"}), "a tool opens as a tab");
        auto* amp = qobject_cast<app::ViewEditor*>(shell.current());
        check(amp && !amp->isWindow(), "the tool is not a window of its own");
        const QStringList ampMenus = shell.menuTitles();
        {   // every menu's text, at any depth, as it was written: no UTF-8 read as Latin-1, and an & that is meant to be seen
            QStringList wrong;
            for (const auto* m : shell.findChildren<QMenu*>())
                for (const auto* x : m->actions())
                    if (x->text().contains(QChar(0xe2)) || x->text().contains(" & ")) wrong << x->text();
            check(wrong.isEmpty(), "the menus read as written: " + wrong.join(", ").toStdString());
        }
        check(ampMenus.first() == "&File" && ampMenus.contains("&Create") && ampMenus.contains("&Window") && ampMenus.last() == "&Help", "the active tool's menus join the bar");
        check(call("editor_open", {{"library", "analog"}, {"cell", "tb"}, {"view", "maestro"}}).ok, "editor_open tb maestro");
        check(shell.tabTitles().size() == 3 && !shell.menuTitles().contains("&Create"), "another tool's menus replace them");
        check(call("editor_open", {{"library", "analog"}, {"cell", "amp"}, {"view", "schematic"}}).ok && shell.current() == amp && shell.tabTitles().size() == 3,
              "opening an open view goes to its tab");
        int ctxOk = 0, withKeys = 0;
        for (QAction* a : amp->findChildren<QAction*>())
            if (!a->shortcut().isEmpty()) { ++withKeys; ctxOk += a->shortcutContext() == Qt::WidgetWithChildrenShortcut; }
        check(withKeys > 5 && ctxOk == withKeys, "a tool's keys are scoped to its tab");
        check(shell.recentViews().first() == "analog/tb/maestro" && shell.recentViews().contains("analog/amp/schematic"), "opened views are remembered");

        // The palette: commands and views, best match first
        auto* palette = shell.newPalette();
        check(palette->shown().contains("amp schematic") && palette->shown().contains("cell_create") && palette->shown().contains("ui_theme"), "the palette lists views and commands");
        palette->setQuery("celcre");
        check(palette->shown().value(0) == "cell_create", "it matches a subsequence");
        palette->setQuery("zzzz");
        check(palette->shown().isEmpty(), "and nothing when nothing matches");
        palette->setQuery("tb maestro");
        palette->activateCurrent();
        check(shell.tabs()->tabText(shell.tabs()->currentIndex()) == "tb maestro", "activating a view opens it");
        delete palette;
        check(app::fuzzyScore("cc", "cell_create") > app::fuzzyScore("cc", "xcxxcx") && app::fuzzyScore("q", "abc") < 0, "the score favours word starts");

        // A form is generated from the schema, and refuses what the schema refuses
        const cmd::Command* create = session.registry().find("view_create");
        {
            app::CommandForm form(*create, {{"library", "analog"}, {"cell", "amp"}});
            check(static_cast<QLineEdit*>(form.field("library"))->text() == "analog", "a form prefills from the selection");
            QJsonObject args;
            QString error;
            static_cast<QLineEdit*>(form.field("cell"))->clear();
            check(!form.arguments(&args, &error) && error.contains("cell"), "a missing required field is refused (" + error.toStdString() + ")");
            static_cast<QLineEdit*>(form.field("cell"))->setText("amp");
            static_cast<QLineEdit*>(form.field("view"))->setText("symbol");
            if (auto* t = qobject_cast<QLineEdit*>(form.field("type"))) t->setText("symbol");
            else static_cast<QComboBox*>(form.field("type"))->setCurrentText("symbol");
            check(form.arguments(&args, &error) && args["view"] == "symbol", "a complete form gives its arguments");
            // What went wrong is said in the form, and what was typed stays
            int tries = 0;
            form.setRun([&](const QJsonObject&) { return ++tries == 1 ? QString("no such cell") : QString(); });
            const auto run = [&] { for (auto* b : form.findChildren<QPushButton*>()) if (b->text() == "Run") b->click(); };
            form.show();
            run();
            bool said = false;
            for (auto* l : form.findChildren<QLabel*>()) said = said || (l->text() == "no such cell" && l->isVisibleTo(&form));
            check(said && form.isVisible() && static_cast<QLineEdit*>(form.field("cell"))->text() == "amp", "a command that fails keeps its form open, with the reason");
            run();
            check(!form.isVisible() && tries == 2, "and closes it when it works");
        }
        check(!shell.runForm("no_such_command"), "an unknown command does nothing");

        // The theme is a command, and the tokens follow
        check(call("ui_theme", {{"mode", "light"}}).ok && !app::Theme::current().dark && qApp->palette().color(QPalette::Window) == app::Theme::current().window, "ui_theme light");
        check(call("ui_theme", {{"mode", "dark"}}).ok && app::Theme::current().dark, "ui_theme dark");
        check(!call("ui_theme", {{"mode", "sepia"}}).ok, "an unknown theme is refused");
        check(call("ui_tabs").value.toObject()["tabs"].toArray().size() == 3, "ui_tabs");

        // What a typed command reads for itself stays out of the log
        const qsizetype logged = shell.ciw()->logText().size();
        check(shell.ciw()->runLine("ui_theme {\"mode\":\"dark\"}") && !shell.ciw()->logText().mid(logged).contains("cell_list"), "a command's own reads are not echoed");

        // A Verilog-A view: text to edit, saved whether it compiles or not, and never lost with its tab
        {
            check(call("view_create", {{"library", "analog"}, {"cell", "amp"}, {"view", "veriloga"}, {"type", "veriloga"}}).ok && call("editor_open", {{"library", "analog"}, {"cell", "amp"}, {"view", "veriloga"}}).value == "veriloga", "a veriloga view opens");
            auto* va = shell.ciw()->netlistView("analog", "amp", "veriloga");
            check(va && va->text().contains("module amp(in, out)") && !va->modified(), "a new one holds an example");
            va->setText("module amp(a, b); input a; output b; oops");
            const int open = shell.tabs()->count(), at = shell.tabs()->indexOf(va);
            check(!call("ui_tab_close").ok && shell.tabs()->count() == open, "a script cannot close it unsaved");
            const auto answer = [&](QMessageBox::StandardButton with) {
                QTimer::singleShot(0, [with] { if (auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) box->button(with)->click(); });
                emit shell.tabs()->tabCloseRequested(at);
            };
            answer(QMessageBox::Cancel);
            check(shell.tabs()->count() == open && va->modified(), "closing it asks, and Cancel stays");
            answer(QMessageBox::Save);
            check(shell.tabs()->count() == open - 1 && call("veriloga_get", {{"library", "analog"}, {"cell", "amp"}}).value.toString().endsWith("oops"), "Save keeps what was typed, though it does not compile");
            check(call("view_delete", {{"library", "analog"}, {"cell", "amp"}, {"view", "veriloga"}}).ok, "and it can be deleted");
        }

        // Closing a tab frees the tool; opening it again makes a new one
        const int n = shell.tabs()->count();
        emit shell.tabs()->tabCloseRequested(shell.tabs()->indexOf(amp));
        check(shell.tabs()->count() == n - 1, "closing a tab removes it");
        emit shell.tabs()->tabCloseRequested(0);
        check(shell.tabs()->tabText(0) == "Start" && shell.tabs()->count() == n - 1, "the start page stays");
        qapp.processEvents();
        check(call("editor_open", {{"library", "analog"}, {"cell", "amp"}, {"view", "schematic"}}).ok && shell.tabs()->count() == n, "a closed view opens again");

        check(!shell.consoleVisible(), "a first look at the app has no command window open");
        shell.showConsole(true);
        check(!shell.ciw()->isWindow() && shell.consoleVisible(), "the command window sits in the shell");
        shell.showConsole(false);
        check(!shell.consoleVisible(), "and can be hidden");

        // The hierarchy editor: a config view's top, view list and bindings, and an extracted view read only
        const auto ok = [&](const QString& c, QJsonObject a) {
            const cmd::Result r = session.call(c, a);
            if (!r.ok) std::printf("    %s: %s\n", qPrintable(c), qPrintable(r.error));
            return r.ok;
        };
        bool built = ok("cell_create", {{"library", "analog"}, {"cell", "r"}}) && ok("view_create", {{"library", "analog"}, {"cell", "r"}, {"view", "symbol"}, {"type", "symbol"}});
        for (auto [pin, y] : {std::pair{"P", 100}, std::pair{"N", -100}})
            built = built && ok("pin_add", {{"library", "analog"}, {"cell", "r"}, {"view", "symbol"}, {"name", pin}, {"direction", "inputOutput"}, {"x", 0}, {"y", y}});
        built = built && ok("cell_prop_set", {{"library", "analog"}, {"cell", "r"}, {"key", "spice"}, {"value", QJsonObject{{"prefix", "R"}, {"template", "[|P] [|N] 1k"}}}});
        built = built && ok("cell_create", {{"library", "analog"}, {"cell", "div"}}) && ok("view_create", {{"library", "analog"}, {"cell", "div"}, {"view", "schematic"}, {"type", "schematic"}});
        for (auto [name, y, top, bottom] : {std::tuple{"R1", 300, "a", "m"}, std::tuple{"R2", -300, "m", "b"}}) {
            built = built && ok("instance_add", {{"library", "analog"}, {"cell", "div"}, {"view", "schematic"}, {"master_library", "analog"}, {"master_cell", "r"}, {"name", name}, {"x", 0}, {"y", y}});
            built = built && ok("label_add", {{"library", "analog"}, {"cell", "div"}, {"view", "schematic"}, {"name", top}, {"x", 0}, {"y", y + 100}});
            built = built && ok("label_add", {{"library", "analog"}, {"cell", "div"}, {"view", "schematic"}, {"name", bottom}, {"x", 0}, {"y", y - 100}});
        }
        for (auto [pin, y] : {std::pair{"a", 600}, std::pair{"b", -600}})
            built = built && ok("pin_add", {{"library", "analog"}, {"cell", "div"}, {"view", "schematic"}, {"name", pin}, {"direction", "inputOutput"}, {"x", -500}, {"y", y}});
        built = built && ok("symbol_generate", {{"library", "analog"}, {"cell", "div"}});
        built = built && ok("cell_create", {{"library", "analog"}, {"cell", "bench"}}) && ok("view_create", {{"library", "analog"}, {"cell", "bench"}, {"view", "schematic"}, {"type", "schematic"}});
        built = built && ok("instance_add", {{"library", "analog"}, {"cell", "bench"}, {"view", "schematic"}, {"master_library", "analog"}, {"master_cell", "div"}, {"name", "X1"}, {"x", 0}, {"y", 0}});
        for (const auto& p : session.call("view_get", {{"library", "analog"}, {"cell", "div"}, {"view", "symbol"}}).value.toObject()["pins"].toArray())
            built = built && ok("label_add", {{"library", "analog"}, {"cell", "bench"}, {"view", "schematic"}, {"name", "n_" + p.toObject()["name"].toString()},
                                              {"x", p.toObject()["at"].toArray()[0]}, {"y", p.toObject()["at"].toArray()[1]}});
        built = built && ok("view_create", {{"library", "analog"}, {"cell", "bench"}, {"view", "config"}, {"type", "config"}});
        check(built, "a two-level bench and an empty config for it");
        check(call("editor_open", {{"library", "analog"}, {"cell", "bench"}, {"view", "config"}}).value == "config", "editor_open on a config view");
        auto* hier = shell.ciw()->netlistView("analog", "bench", "config");
        check(hier && shell.current() == hier && hier->isConfig() && shell.tabs()->tabText(shell.tabs()->currentIndex()) == "bench config", "opens the hierarchy editor as a tab");
        check(hier && hier->status().contains("no top yet") && hier->top()->text() == "analog/bench/schematic" && hier->viewList()->text() == "spice schematic" && hier->table()->rowCount() == 0,
              "a new config offers its own cell's schematic as the top, and holds nothing until applied");
        const auto rowOf = [&](const QString& name) {
            for (int k = 0; hier && k < hier->table()->rowCount(); ++k)
                if (hier->table()->item(k, 0)->text() == name) return k;
            return -1;
        };
        check(hier && hier->apply() && hier->table()->rowCount() == 2 && hier->table()->item(rowOf("analog/div"), 2)->text() == "schematic" &&
                  hier->table()->item(rowOf("analog/r"), 2)->text() == "spice" && hier->table()->item(rowOf("analog/r"), 1)->text() == "2",
              "Apply writes it: the bench's cells, each with the view it gets (" + (hier ? hier->status().toStdString() : "") + ")");
        check(hier && hier->showNetlist() && hier->text().contains(".subckt div a b") && hier->text().contains("R1 a m 1k"), "Netlist shows what it simulates");
        // An extraction of div, by hand, and the config bound to it
        built = ok("view_create", {{"library", "analog"}, {"cell", "div"}, {"view", "extracted"}, {"type", "extracted"}});
        for (auto [key, value] : {std::pair{"ports", QJsonValue(QJsonArray{"a", "b"})}, std::pair{"netlist", QJsonValue("Rlayout a b 2.2k\nCpar1 a 0 1.5f\n")},
                                  std::pair{"extraction", QJsonValue(QJsonObject{{"run", "analog_div/lvs.1"}, {"devices", 2}, {"metals", QJsonArray{"Metal1"}}, {"total_ff", 1.5}, {"method", "by hand"},
                                                                                 {"nets", QJsonArray{QJsonObject{{"name", "a"}, {"c_ff", 1.5}, {"layers", QJsonObject{{"Metal1", QJsonObject{{"c_ff", 1.5}}}}}}}}})}})
            built = built && ok("prop_set", {{"library", "analog"}, {"cell", "div"}, {"view", "extracted"}, {"key", key}, {"value", value}});
        check(built && hier && hier->bind(rowOf("analog/div"), "extracted") && hier->table()->item(rowOf("analog/div"), 2)->text() == "extracted" && hier->table()->rowCount() == 1,
              "Bind to puts a cell on its extracted view, and the cells under its schematic leave the hierarchy");
        check(hier && hier->showNetlist() && hier->text().contains("Rlayout a b 2.2k") && !hier->text().contains("R1 a m 1k"), "and the netlist is the layout's");
        check(hier && hier->bind(rowOf("analog/div"), "layout") && hier->table()->item(rowOf("analog/div"), 2)->text() == "none" && hier->status().contains("get no view") && !hier->showNetlist(),
              "a cell bound to a view it lacks shows as having none, and the netlist fails with why");
        check(hier && hier->bind(rowOf("analog/div"), "") && hier->table()->item(rowOf("analog/div"), 2)->text() == "schematic" && hier->table()->rowCount() == 2, "unbound, the view list decides again");
        check(call("edit_undo", {{"library", "analog"}}).ok && hier->table()->item(rowOf("analog/div"), 2)->text() == "none", "each change is an undo step");
        const QString placed = call("view_get", {{"library", "analog"}, {"cell", "bench"}, {"view", "schematic"}}).value.toObject()["instances"].toArray()[0].toObject()["name"].toString();
        if (hier) hier->bind(rowOf("analog/div"), ""), hier->instances()->setText(placed + "=extracted");  // (the undo brought the wrong binding back)
        const bool one = hier && hier->apply() && hier->instances()->text() == placed + "=extracted" && hier->showNetlist() && hier->text().contains("Rlayout a b 2.2k") && hier->table()->item(rowOf("analog/div"), 2)->text() == "schematic";
        if (hier) hier->instances()->setText(placed);
        const bool refused = hier && !hier->apply() && hier->status().contains("is not");
        if (hier) hier->instances()->clear();
        check(one && refused && hier->apply() && hier->showNetlist() && !hier->text().contains("Rlayout"), "Instances binds one instance by its name, refuses one with no view, and cleared, lets it go (" + placed.toStdString() + ")");
        call("edit_redo", {{"library", "analog"}});
        check(call("editor_open", {{"library", "analog"}, {"cell", "div"}, {"view", "extracted"}}).value == "extracted", "editor_open on an extracted view");
        auto* ext = shell.ciw()->netlistView("analog", "div", "extracted");
        check(ext && !ext->isConfig() && ext->table()->rowCount() == 1 && ext->table()->item(0, 0)->text() == "a" && ext->table()->item(0, 1)->text() == "1.500" &&
                  ext->text().contains("Rlayout a b 2.2k") && ext->status().contains("analog_div/lvs.1"),
              "shows its nets' capacitance and its netlist");
    }
    {
        std::printf("The process kit editor\n");
        qputenv("OPENVLSI_KITS", QByteArray::fromStdString((dir / "kits").string()));
        app::Session session(QString::fromStdString((dir / "openvlsi.libs").string()));
        app::Shell shell(session);
        const auto call = [&](const QString& c, const QJsonObject& a) { return session.call(c, a); };
        const auto view = [&](const char* kit) {
            for (auto* v : shell.findChildren<app::KitView*>()) if (v->kit() == kit) return v;
            return static_cast<app::KitView*>(nullptr);
        };
        // every part of every kit built in shows, and every value there is reads back as what it was
        int parts = 0, cells = 0, off = 0;
        for (const char* kit : {"ihp-sg13g2", "sky130hd", "asap7"}) {
            check(call("kit_view", {{"kit", kit}}).ok && shell.current() == view(kit) && !view(kit)->editable() && view(kit)->state().startsWith("Sound. Built in"), std::string(kit) + " opens, sound, not to be changed");
            check(call("kit_create", {{"kit", QString(kit) + "_mine"}, {"extends", kit}}).ok && call("kit_view", {{"kit", QString(kit) + "_mine"}}).ok, "one that extends it");
            app::KitView* v = view((std::string(kit) + "_mine").c_str());
            const QJsonObject before = call("kit_get", {{"kit", v->kit()}}).value.toObject();
            auto* tree = v->findChild<QTreeWidget*>();
            std::vector<QStringList> all;
            for (QTreeWidgetItemIterator i(tree); *i; ++i) all.push_back((*i)->data(0, Qt::UserRole).toStringList());
            for (const auto& part : all) {
                ++parts;
                if (!v->showPart(part) || v->part() != part) { ++off; std::printf("  %s does not show\n", part.join('/').toUtf8().constData()); continue; }
                const bool form = v->table()->columnCount() == 3 && v->table()->horizontalHeaderItem(0)->text() == "Field";
                if (std::string(kit) != "sky130hd") continue;  // typed in again, one kit's: a kit_set each
                for (int r = 0; r < v->table()->rowCount(); ++r)
                    for (int c = form ? 1 : 0; c < (form ? 2 : v->table()->columnCount()); ++c) {
                        const QString text = v->table()->item(r, c) ? v->table()->item(r, c)->data(Qt::UserRole).toString() : "";
                        if (text.isEmpty() || !(v->table()->item(r, c)->flags() & Qt::ItemIsEditable) || part.isEmpty()) continue;
                        ++cells;
                        if (!v->edit(r, c, text)) ++off, std::printf("  %s row %d column %d: %s\n", part.join('/').toUtf8().constData(), r, c, v->message().toUtf8().constData());
                    }
            }
            check(call("kit_get", {{"kit", v->kit()}}).value.toObject() == before, "typing every value again as it is shown changes nothing");
        }
        check(parts > 100 && cells > 200 && !off, "every part of the three kits shows (" + std::to_string(parts) + " parts, " + std::to_string(cells) + " values typed again, " + std::to_string(off) + " wrong)");

        // a process of one's own, from a small start
        check(call("kit_create", {{"kit", "tubes"}, {"title", "Nanotubes"}}).ok && call("kit_view", {{"kit", "tubes"}, {"part", QJsonArray{"layout", "metals"}}}).ok, "a new kit opens at its metals");
        app::KitView* v = view("tubes");
        const auto metals = [&] { QStringList out; for (const auto& m : call("kit_get", {{"kit", "tubes"}}).value.toObject()["layout"].toObject()["metals"].toArray()) out << m.toObject()["layer"].toString() + ":" + QString::number(m.toObject()["min_width_um"].toDouble()); return out; };
        const auto column = [&](const QString& head) { for (int c = 0; c < v->table()->columnCount(); ++c) if (v->table()->horizontalHeaderItem(c)->text() == head) return c; return -1; };
        const int width = column("min width (µm)");
        check(v->table()->rowCount() == 3 && width > 0 && v->table()->item(2, 0)->text() == "add…", "two rows and one to add");
        check(v->edit(0, width, "0.3") && metals() == QStringList{"Metal1:0.3", "Metal2:0.2"}, "a value typed is in the file");
        check(!v->edit(0, width, "wide") && v->message().contains("is a number") && metals()[0] == "Metal1:0.3", "a word for a number is refused, and says so (" + v->message().toStdString() + ")");
        check(v->edit(0, width, "0.302") && v->state().startsWith("One problem") && v->table()->item(0, width)->data(Qt::UserRole + 1).toString().contains("grid"), "a width off the grid is marked where it is, and the kit says it is not used");
        v->showPart({"layout", "layers"});
        emit v->problems()->itemClicked(v->problems()->topLevelItem(0), 0);
        check(v->part() == QStringList({"layout", "metals"}) && v->table()->currentRow() == 0 && v->table()->currentColumn() == width, "clicking the problem goes to it");
        check(call("kit_view_undo", {{"kit", "tubes"}}).ok && metals()[0] == "Metal1:0.3" && v->state().startsWith("Sound") && v->undo() && metals()[0] == "Metal1:0.2" && !v->undo(), "undo takes both back, and there is no more");
        check(v->redo() && metals()[0] == "Metal1:0.3", "redo");
        check(call("kit_set", {{"kit", "tubes"}, {"path", QJsonArray{"layout", "metals", "Metal2", "min_width_um"}}, {"value", 0.5}}).ok && v->table()->item(1, width)->text() == "0.5" && v->undo() && metals()[1] == "Metal2:0.2", "a script's change shows, and is undone here too");
        v->showPart({"layout", "layers"});
        check(v->edit(3, 0, "Tube") && v->table()->rowCount() == 5 && v->state().contains("problem") && v->table()->item(3, 1)->text() == "missing" && v->edit(3, 1, "30/0") && v->state().startsWith("Sound"), "a layer added asks for its numbers, and has them");
        check(!v->edit(4, 0, "Tube") && v->table()->rowCount() == 5, "the same name twice is refused");
        check(v->moveRow(3, -1) && v->table()->item(2, 0)->text() == "Tube" && v->takeRow(2) && v->table()->rowCount() == 4, "a row moves, and goes");
        v->showPart({"layout", "metals"});
        check(v->choices(2, 0) == QStringList{"Via1"}, "a metal is one of the layers that are none yet");
        v->showPart({"devices", "cells"});
        check(v->edit(0, 0, "ring") && v->edit(0, 1, "resistor") && v->showPart({"devices", "cells", "ring"}), "a device, whose page has its own fields");
        const auto field = [&](const QString& name) { for (int r = 0; r < v->table()->rowCount(); ++r) if (v->table()->item(r, 0)->toolTip() == name) return r; return -1; };
        check(field("contact_gap_um") > 0 && field("plate") < 0 && field("script") < 0, "a resistor's are not a capacitor's");
        check(v->edit(field("params"), 1, "w=1u, turns=3") && call("kit_get", {{"kit", "tubes"}}).value.toObject()["devices"].toObject()["cells"].toArray()[0].toObject()["params"] == QJsonObject{{"w", "1u"}, {"turns", "3"}}, "its parameters are typed as name=value");
        check(v->edit(field("contact_gap_um"), 1, "0.1") && v->edit(field("make"), 1, "script") && field("contact_gap_um") > 0 && v->clear(field("contact_gap_um"), 1) && field("contact_gap_um") < 0, "made another way, what no longer belongs is shown until cleared");
        // one that extends another
        app::KitView* mine = view("ihp-sg13g2_mine");
        mine->showPart({"layout", "metals"});
        const auto own = [&] { return call("kit_get", {{"kit", "ihp-sg13g2_mine"}, {"own", true}}).value.toObject()["layout"].toObject(); };
        v = mine;
        const int w = column("min width (µm)");
        const QString was = v->table()->item(1, w)->text();
        check(v->table()->item(1, w)->toolTip() == "From ihp-sg13g2" && v->edit(1, w, "0.4") && own()["metals"].toArray() == QJsonArray{QJsonObject{{"layer", "Metal2"}, {"min_width_um", 0.4}}} && v->table()->item(1, w)->toolTip() != "From ihp-sg13g2", "a kit that extends another holds only what was changed");
        check(v->clear(1, w) && v->table()->item(1, w)->text() == was && !v->clear(1, w) && v->message().contains("ihp-sg13g2"), "cleared, the other's value is back, and that one cannot be cleared");
        check(!v->moveRow(1, 1) && !v->edit(1, 0, "Metal9") && !call("kit_set", {{"kit", "ihp-sg13g2_mine"}, {"path", QJsonArray{"layout", "metals", "Metal2", "layer"}}, {"value", "Metal9"}}).ok, "its rows keep their order and their names");
        check(!view("ihp-sg13g2")->edit(0, 1, "x") && view("ihp-sg13g2")->message().contains("built in"), "one built in says why it does not change");
        check(call("kit_set", {{"kit", "ihp-sg13g2_mine"}, {"path", QJsonArray{"chip", "seal_ring", "layers", "Metal1", "from_um"}}, {"value", 33.2}}).ok &&
                  call("kit_get", {{"kit", "ihp-sg13g2_mine"}, {"own", true}}).value.toObject()["chip"].toObject()["seal_ring"].toObject()["layers"].toArray() == QJsonArray{QJsonObject{{"layer", "Metal1"}, {"from_um", 33.2}}},
              "a row of the seal ring goes by its layer");
        if (const QByteArray shot = qgetenv("OPENVLSI_GRAB"); !shot.isEmpty()) {
            shell.resize(1360, 860);
            shell.show();
            for (const auto& [kit, part, name] : {std::tuple{"ihp-sg13g2_mine", QJsonArray{"layout", "metals"}, "metals"}, {"tubes", QJsonArray{"devices", "cells", "ring"}, "device"}}) {
                call("kit_view", {{"kit", kit}, {"part", part}});
                qapp.processEvents();
                shell.grab().save(QString::fromUtf8(shot) + "/kit_" + name + ".png");
            }
        }

        // Shell UX upgrades: status bar pills, layout reset, and CIW command history/completer
        {
            const auto findStatusBtn = [&](const char* accessible) -> QToolButton* {
                for (auto* b : shell.statusBar()->findChildren<QToolButton*>())
                    if (b->accessibleName() == QLatin1String(accessible)) return b;
                return nullptr;
            };
            QToolButton* cmdBtn = findStatusBtn("Last command status");
            QToolButton* jobsBtn = findStatusBtn("Running jobs status");
            QToolButton* apiBtn = findStatusBtn("API endpoint status");
            check(cmdBtn && jobsBtn && apiBtn && apiBtn->text().contains("API:"),
                  "status bar exposes live command, jobs, and API endpoint pills");

            shell.setSidePanelVisible(false);
            shell.showConsole(false);
            const cmd::Result rst = call("ui_layout_reset", {});
            check(rst.ok && shell.sidePanelVisible() && shell.consoleVisible(),
                  "ui_layout_reset restores default side panel and command window visibility");

            QLineEdit* ciwInput = shell.ciw()->findChild<QLineEdit*>();
            check(ciwInput && ciwInput->completer() != nullptr, "CIW command line attaches a command completer");
            if (ciwInput) {
                ciwInput->setText("workspace_libraries");
                QKeyEvent enter1(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
                QApplication::sendEvent(ciwInput, &enter1);
                ciwInput->setText("ui_tabs");
                QKeyEvent enter2(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
                QApplication::sendEvent(ciwInput, &enter2);
                QKeyEvent up1(QEvent::KeyPress, Qt::Key_Up, Qt::NoModifier);
                QApplication::sendEvent(ciwInput, &up1);
                const QString h1 = ciwInput->text();
                QKeyEvent up2(QEvent::KeyPress, Qt::Key_Up, Qt::NoModifier);
                QApplication::sendEvent(ciwInput, &up2);
                const QString h2 = ciwInput->text();
                QKeyEvent dn1(QEvent::KeyPress, Qt::Key_Down, Qt::NoModifier);
                QApplication::sendEvent(ciwInput, &dn1);
                const QString h3 = ciwInput->text();
                check(shell.ciw()->commandHistory().size() >= 2 && h1 == "ui_tabs" && h2 == "workspace_libraries" && h3 == "ui_tabs",
                      "CIW Up/Down recalls typed command history cleanly");
            }
        }
    }
    QSettings().clear();
    fs::remove_all(dir);
    std::printf(g_fail ? "FAILED (%d)\n" : "OK\n", g_fail);
    return g_fail ? 1 : 0;
}
