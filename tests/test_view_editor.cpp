// test_view_editor: the schematic and symbol editors, offscreen, driven through their tools in database units. Each
// tool's clicks become the right command (snapped to the grid); a wire routes across-then-up and ends itself on a pin;
// selection picks, adds, boxes, drags and deletes as single undo steps; the editor follows the database whoever
// changes it; editor_open, descend and symbol generation open the right windows; the canvas draws (when the platform
// gives it a GPU).
#include "app/canvas.h"
#include "app/ciw.h"
#include "app/device_table.h"
#include "app/property_panel.h"
#include "app/tool_options.h"
#include "app/view_editor.h"

#include <QApplication>
#include <QClipboard>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTreeWidget>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <unistd.h>

static int g_fail = 0;
static void check(bool ok, const std::string& what) {
    std::printf("  [%s] %s\n", ok ? "PASS" : "FAIL", what.c_str());
    if (!ok) ++g_fail;
}
static std::string str(const QJsonValue& v) { return QJsonDocument(QJsonArray{v}).toJson(QJsonDocument::Compact).toStdString(); }
static QJsonArray xy(double x, double y) { return QJsonArray{x, y}; }

int main(int argc, char** argv) {
    QApplication qapp(argc, argv);
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / ("editor test " + std::to_string(::getpid()));
    fs::remove_all(dir);
    fs::create_directories(dir);
    const QString ws = QString::fromStdString((dir / "openvlsi.libs").string());
    using Tool = app::ViewEditor::Tool;
    {
        app::Session session(ws);
        app::Ciw ciw(session);
        auto must = [&](const char* name, const QJsonObject& a) {
            const cmd::Result r = session.call(name, a);
            if (!r.ok) check(false, std::string(name) + " must succeed: " + r.error.toStdString());
            return r.value;
        };
        auto view = [&](const char* cell, const char* v) { return must("view_get", {{"library", "analog"}, {"cell", cell}, {"view", v}}).toObject(); };
        auto exported = [&] { return must("library_export", {{"library", "analog"}}).toString(); };
        must("library_create", {{"library", "analog"}, {"path", QString::fromStdString((dir / "analog.oalib").string())}});
        for (const char* c : {"buf", "top"}) must("cell_create", {{"library", "analog"}, {"cell", c}});
        must("view_create", {{"library", "analog"}, {"cell", "buf"}, {"view", "symbol"}, {"type", "symbol"}});
        must("view_create", {{"library", "analog"}, {"cell", "top"}, {"view", "schematic"}, {"type", "schematic"}});

        // ── the symbol editor ──
        check(must("editor_open", {{"library", "analog"}, {"cell", "buf"}, {"view", "symbol"}}).toString() == "symbol",
              "editor_open opens a symbol view");
        app::ViewEditor* sym = ciw.editor("analog", "buf", "symbol");
        check(sym && !sym->isSchematic() && sym->windowTitle() == "Symbol Editing: analog buf symbol", "the symbol editor's window");
        sym->startShape(Tool::Rect);
        sym->press({0, 0});
        sym->press({0, 100});  // no area: not a rectangle yet
        sym->press({200, 210});
        sym->startShape(Tool::Line);
        sym->press({-100, 100});
        sym->doubleClick({0, 100});
        sym->startPin("A", "input");
        sym->press({-103, 98});
        sym->startText("[@instanceName]");
        sym->press({0, 250});
        auto s = view("buf", "symbol");
        const auto shapes = s["shapes"].toArray();
        check(shapes.size() == 3 && shapes[0].toObject()["kind"] == "rect" &&
                  shapes[0].toObject()["points"].toArray() == QJsonArray{xy(0, 0), xy(200, 200)} &&
                  shapes[1].toObject()["points"].toArray() == QJsonArray{xy(-100, 100), xy(0, 100)} &&
                  shapes[2].toObject()["text"] == "[@instanceName]" && shapes[2].toObject()["justify"] == "centerLeft",
              "rectangle (a zero-area corner ignored), line (double-click ends) and label, snapped to the grid (" + str(shapes) + ")");
        check(s["pins"].toArray().size() == 1 && s["pins"].toArray()[0].toObject()["at"].toArray() == xy(-100, 100) &&
                  sym->tool() == Tool::Select,
              "the pin snaps to (-100, 100); placing the last name ends the tool");
        check(sym->undo() && view("buf", "symbol")["shapes"].toArray().size() == 2 && sym->scene().items().size() == 3 && sym->redo() &&
                  sym->scene().items().size() == 4,
              "undo and redo, and the editor follows each");

        // ── the schematic editor ──
        must("editor_open", {{"library", "analog"}, {"cell", "top"}, {"view", "schematic"}});
        app::ViewEditor* top = ciw.editor("analog", "top", "schematic");
        QCoreApplication::processEvents();
        top->canvas()->fit(QRectF(-500, -500, 3000, 3000));
        check(top && top->isSchematic() && top->canvas()->scale() > 1 && top->canvas()->scale() < 20,
              "the schematic editor is open, its canvas laid out");

        top->startInstance("analog", "buf");
        top->press({1000, 0});
        top->press({1000, 600});
        top->rotate();
        top->press({1610, -5});
        top->escape();
        QStringList placed;
        for (const auto& i : view("top", "schematic")["instances"].toArray())
            placed << i.toObject()["name"].toString() + "@" + QString::fromStdString(str(i.toObject()["at"])) + i.toObject()["orient"].toString();
        check(placed == QStringList{"I0@[[1000,0]]R0", "I1@[[1000,600]]R0", "I2@[[1600,0]]R90"},
              "Instance places, names and rotates (R), snapped (" + placed.join(" ").toStdString() + ")");

        top->startWire();
        top->press({600, 300});
        top->press({900, 100});  // I0's pin A: (1000, 0) + (-100, 100)
        auto wires = view("top", "schematic")["wires"].toArray();
        check(wires.size() == 1 && wires[0].toObject()["points"].toArray() == QJsonArray{xy(600, 300), xy(900, 300), xy(900, 100)} &&
                  top->tool() == Tool::Wire && top->prompt().contains("first point"),
              "a wire routes across then up, and ends itself on a pin (" + str(wires) + ")");
        top->press({600, 300});
        top->press({600, 400});
        top->press({600, 500});  // straight on: one segment, not two
        top->escape();
        wires = view("top", "schematic")["wires"].toArray();
        check(wires.size() == 2 && wires[1].toObject()["points"].toArray() == QJsonArray{xy(600, 300), xy(600, 500)},
              "Esc keeps a wire in progress; a straight run stays one segment");

        top->startLabel("in");
        top->press({600, 300});
        bool in = false;
        for (const auto& n : must("schematic_check", {{"library", "analog"}, {"cell", "top"}, {"view", "schematic"}}).toObject()["nets"].toArray())
            in = in || (n.toObject()["name"] == "in" && str(n.toObject()["terminals"]).find("\"I0\"") != std::string::npos);
        check(in && top->tool() == Tool::Select, "a wire name labels the net that reaches I0's pin");
        QStringList texts;
        for (const auto& t : top->canvas()->display().texts) texts << t.text;
        check(texts.contains("I0") && texts.contains("I2") && texts.contains("in"), "the canvas shows instance names and the label");

        const QString wire0 = QString::number((qint64)wires[0].toObject()["id"].toDouble());
        top->press({750, 300});
        top->release({750, 300});
        check(top->selection() == std::set<std::pair<QString, QString>>{{"wire", wire0}}, "a click selects the wire under it");
        top->press({610, 320}, Qt::ShiftModifier);  // the label's text, above its point
        top->release({610, 320});
        check(top->selection().size() == 2 && top->selection().count({"label", "1"}), "Shift-click adds the label");
        const QString beforeMove = exported();
        top->press({750, 300});
        top->moveTo({750, 200});
        top->release({752, 198});
        const auto moved = view("top", "schematic");
        check(moved["wires"].toArray()[0].toObject()["points"].toArray() == QJsonArray{xy(600, 200), xy(900, 200), xy(900, 0)} &&
                  moved["labels"].toArray()[0].toObject()["at"].toArray() == xy(600, 200),
              "dragging the selection moves both, snapped");
        check(top->undo() && exported() == beforeMove, "one undo puts both back");

        top->press({-2000, -2000});
        top->moveTo({5000, 5000});
        top->release({5000, 5000});
        check(top->selection().size() == top->scene().items().size() && top->selection().size() == 6,
              "a box selects all it encloses (" + std::to_string(top->selection().size()) + " of " + std::to_string(top->scene().items().size()) + ")");
        top->deleteSelection();
        const auto empty = view("top", "schematic");
        check(empty["instances"].toArray().isEmpty() && empty["wires"].toArray().isEmpty() && top->scene().items().empty(),
              "Delete removes the selection");
        check(top->undo() && exported() == beforeMove && top->selection().empty(), "one undo brings it all back");

        top->press({1100, 100});  // inside I0's box
        top->release({1100, 100});
        top->rotate();
        top->startMove();
        top->press({1000, 0});
        top->press({1100, -100});
        QJsonObject i0;
        for (const auto& i : view("top", "schematic")["instances"].toArray()) if (i.toObject()["name"] == "I0") i0 = i.toObject();
        check(i0["orient"] == "R90" && i0["at"].toArray() == xy(1100, -100), "rotate the selected instance; Move: reference, then target");

        check(top->descend() && ciw.editor("analog", "buf", "symbol") == sym, "descend opens the master (the symbol: buf has no schematic)");
        top->startPin("vin vout", "input");
        top->press({0, 0});
        check(top->tool() == Tool::Pin && top->prompt().contains("vout"), "pins: one name per click");
        top->press({0, -200});
        check(view("top", "schematic")["pins"].toArray().size() == 2 && top->generateSymbol() && ciw.editor("analog", "top", "symbol"),
              "Symbol from Schematic generates the symbol and opens it");
        check(top->check().contains("warnings") && !top->generateSymbol(), "check returns the report; a second generate fails");

        const size_t n = top->scene().items().size();
        {
            auto other = oadb::Workspace::load(ws.toStdString());  // another process
            other.library("analog").addWire("top", "schematic", {0, {{-500, -500}, {-400, -500}}});
        }
        top->reload();
        check(top->scene().items().size() == n + 1, "reload shows another writer's wire");
        ciw.runLine(R"(wire_add {"library": "analog", "cell": "top", "view": "schematic", "points": [[-500, -600], [-400, -600]]})");
        check(top->scene().items().size() == n + 2, "a change typed in the CIW redraws the editor");

        must("view_create", {{"library", "analog"}, {"cell", "top"}, {"view", "notes"}, {"type", "notes"}});
        check(!session.call("editor_open", {{"library", "analog"}, {"cell", "top"}, {"view", "notes"}}).ok &&
                  !session.call("editor_open", {{"library", "analog"}, {"cell", "top"}, {"view", "nope"}}).ok,
              "editor_open refuses a view with no tool and a missing view");

        // A bus: an instance made an array in its Properties, its input wire named, both drawn and found by one of its bits
        {
            must("cell_create", {{"library", "analog"}, {"cell", "bus"}});
            must("view_create", {{"library", "analog"}, {"cell", "bus"}, {"view", "schematic"}, {"type", "schematic"}});
            must("editor_open", {{"library", "analog"}, {"cell", "bus"}, {"view", "schematic"}});
            app::ViewEditor* e = ciw.editor("analog", "bus", "schematic");
            e->startInstance("analog", "buf");
            e->press({0, 0});
            e->startWire();
            e->press({-1000, 100});
            e->doubleClick({-100, 100});
            e->escape();
            const size_t thin = e->canvas()->display().segs.size();
            e->startLabel("d<3:0>");
            e->press({-600, 100});
            const size_t thick = e->canvas()->display().segs.size();
            e->escape();
            e->press({100, 100});
            e->release({100, 100});
            emit e->panel()->edited("name", "I0<3:0>");
            const auto checked = must("schematic_check", {{"library", "analog"}, {"cell", "bus"}, {"view", "schematic"}}).toObject();
            check(e->selection() == std::set<std::pair<QString, QString>>{{"instance", "I0<3:0>"}} && checked["ok"].toBool() && checked["nets"].toArray().size() == 4, "Properties renames an instance to an array of four, on the bus's four nets");
            check(e->selectNet("d<2>") == 2 && e->selectInstance("i0<1>"), "a bit's name finds its bus's wire and label, one of an array the array");
            check(thick == thin + 4, "the bus's wire is drawn thick once it is named (" + std::to_string(thin) + " strokes, then " + std::to_string(thick) + ")");
        }

        {   // Selecting, the clipboard, turning, the right-click menu and the Properties panel
            using Chosen = std::set<std::pair<QString, QString>>;
            for (const char* c : {"src", "dst"}) {
                must("cell_create", {{"library", "analog"}, {"cell", c}});
                must("view_create", {{"library", "analog"}, {"cell", c}, {"view", "schematic"}, {"type", "schematic"}});
            }
            must("cell_prop_set", {{"library", "analog"}, {"cell", "buf"}, {"key", "params"}, {"value", QJsonObject{{"w", "1u"}, {"m", "1"}}}});
            must("editor_open", {{"library", "analog"}, {"cell", "src"}, {"view", "schematic"}});
            app::ViewEditor* e = ciw.editor("analog", "src", "schematic");
            e->startInstance("analog", "buf");
            e->press({0, 0});
            e->press({1000, 0});
            e->startWire();
            e->press({-600, 100});
            e->doubleClick({-100, 100});
            e->startLabel("in");
            e->press({-600, 100});
            e->escape();
            check(e->select({}) == 4 && e->select("instance") == 2 && e->select({}, "i1") == 1 && e->selection() == Chosen{{"instance", "I1"}}, "everything, a kind, or a name in any case");
            check(e->select({}, "BU*", "add") == 2 && e->select("instance", {}, "invert") == 0 && e->select({}, {}, "invert") == 4 && e->select("wire", {}, "remove") == 3, "a cell's name with a *; adding, inverting, taking away");
            check(e->select({}, "nothing*") == 0, "a name nothing has selects nothing");

            const auto texts = [&](QPointF at) {
                QStringList out;
                for (const auto& i : e->menuAt(at)) out << i.toObject()["text"].toString();
                return out;
            };
            QStringList m = texts({100, 100});
            check(e->selection() == Chosen{{"instance", "I0"}} && m.contains("Descend") && m.contains("Rotate") && m.contains("Properties") && !m.contains("Plot Net") && !m.contains("Paste"), "a right click selects the instance there, and offers what is done to one: " + m.join(", ").toStdString());
            m = texts({-300, 100});
            check(e->selection().begin()->first == "wire" && m.contains("Plot Net") && m.contains("Wire Name…") && !m.contains("Descend"), "on a wire, a wire's");
            e->select("instance");
            m = texts({100, 100});
            check(e->selection().size() == 2 && m.contains("Match Pair"), "on one of several selected, they stay, and what is done to several is offered");
            m = texts({5000, 5000});
            check(e->selection().empty() && m.contains("Paste") && m.contains("Select All") && !m.contains("Delete"), "on nothing, what starts something");
            e->startWire();
            m = texts({100, 100});
            check(m.contains("Cancel") && !m.contains("Delete"), "and in a tool, the tool's");
            e->escape();
            e->select("instance");
            e->press({100, 100});
            e->release({100, 100});
            check(e->selection() == Chosen{{"instance", "I0"}}, "a click on one of several selected chooses it alone");
            e->rotate();
            e->startInstance("analog", "buf");
            e->rotate();
            e->startInstance("analog", "buf");
            check(e->prompt().contains("(R0)"), "a part starts as it is drawn, not as the last one was turned: " + e->prompt().toStdString());
            e->escape();
            check(e->undo(), "the turn of I0 is undone");
            const size_t dots = e->canvas()->display().dots.size();
            must("wire_add", {{"library", "analog"}, {"cell", "src"}, {"view", "schematic"}, {"points", QJsonArray{xy(5000, 0), xy(5000, 500), xy(5500, 500)}}});
            must("wire_add", {{"library", "analog"}, {"cell", "src"}, {"view", "schematic"}, {"points", QJsonArray{xy(5000, 900), xy(5000, 500)}}});
            check(e->canvas()->display().dots.size() == dots + 1, "a wire that ends on another's corner has a junction's dot");
            check(e->undo() && e->undo(), "both wires undone");

            // Two instances, together
            e->select("instance");
            e->panel()->setVisible(true);
            e->reload();
            const auto row = [&](const char* name) {
                for (const auto& p : e->panel()->properties()) if (p.name == name) return p;
                return app::Property{"none", "", ""};
            };
            check(e->panel()->what() == "2 instances" && row("params.w").value == "1u" && row("params.w").standard && row("x").mixed && !row("orient").mixed && row("name").fixed, "the panel shows what they share, a cell's defaults, and where they differ");
            emit e->panel()->edited("params.w", "5u");
            auto insts = view("src", "schematic")["instances"].toArray();
            check(insts[0].toObject()["params"].toObject()["w"] == "5u" && insts[1].toObject()["params"].toObject()["w"] == "5u" && row("params.w").value == "5u" && !row("params.w").standard, "a value typed there is set on both");
            emit e->panel()->edited("x", "far");
            check(view("src", "schematic")["instances"].toArray() == insts && e->status().contains("not a number"), "one that is no number is refused, with why");
            emit e->panel()->edited("params+", "nf = 2");
            check(row("params.nf").value == "2" && e->undo() && row("params.nf").name == "none", "a new parameter, and an undo, show there");

            // Copy in the cell; copy, cut and paste between cells
            e->startCopy();
            e->press({0, 0});
            e->press({0, 1000});
            check(e->selection() == Chosen{{"instance", "I2"}, {"instance", "I3"}} && view("src", "schematic")["instances"].toArray().size() == 4, "Copy places copies and selects them");
            e->turn("MY");
            insts = view("src", "schematic")["instances"].toArray();
            check(insts[2].toObject()["orient"] == "MY" && insts[2].toObject()["at"].toArray()[0].toDouble() > insts[3].toObject()["at"].toArray()[0].toDouble(), "Flip turns several over their middle: they change places");
            check(e->cut() && view("src", "schematic")["instances"].toArray().size() == 2, "Cut takes them away");
            must("editor_open", {{"library", "analog"}, {"cell", "dst"}, {"view", "schematic"}});
            app::ViewEditor* d = ciw.editor("analog", "dst", "schematic");
            check(d->startPaste() && d->tool() == Tool::Paste && d->menuAt({0, 0}).size() == 4, "another cell's editor takes them from the clipboard");
            d->turn("R90");
            d->moveTo({500, 500});
            check(!d->canvas()->display().segs.empty(), "they are drawn at the cursor");
            d->press({500, 500});
            insts = view("dst", "schematic")["instances"].toArray();
            check(insts.size() == 2 && insts[0].toObject()["orient"] == "MYR90" && d->selection().size() == 2 && d->tool() == Tool::Select, "a click places them, turned, and selects them: " + str(insts));
            check(std::fmod(insts[0].toObject()["at"].toArray()[0].toDouble(), 25) == 0, "on the grid");
            QGuiApplication::clipboard()->setText("not a design");
            check(!d->startPaste() && d->tool() == Tool::Select && d->status().contains("copy it first"), "a clipboard that holds something else says so");

            // Down and back
            e->press({100, 100});
            e->release({100, 100});
            check(e->descend() && sym->goBack() && !e->goBack(), "Return goes back to the cell one descended from, and says so where there was none");
        }

        app::Scene scene;
        scene.load(session, "analog", "top", "schematic");
        const app::Item mirrored = scene.placed(session, "analog", "buf", "symbol", {0, 0}, "MY", "X");
        QString justify;
        for (const auto& t : mirrored.geometry.texts) if (t.text == "X") justify = t.justify;
        check(justify == "centerRight", "a mirrored instance's left-justified label is right-justified (" + justify.toStdString() + ")");

        const QImage frame = top->canvas()->grabFramebuffer();
        if (const char* to = std::getenv("OPENVLSI_GRAB")) top->grab().save(to);  // the window, texts included, to look at
        if (frame.isNull()) {
            std::printf("  [SKIP] the canvas has no GPU on this platform: nothing to grab\n");
        } else {
            int wire = 0;
            for (int y = 0; y < frame.height(); ++y)
                for (int x = 0; x < frame.width(); ++x) {
                    const QColor c = frame.pixelColor(x, y);
                    wire += c.blue() > 200 && c.red() < 120;
                }
            check(wire > 50, "the canvas draws the wires (" + std::to_string(wire) + " wire-coloured pixels)");
        }

        // ── the form in the Properties panel, and the table of all devices ──
        {
            must("kit_install", {{"kit", "ihp-sg13g2"}});
            must("cell_create", {{"library", "analog"}, {"cell", "amp"}});
            const QJsonObject amp{{"library", "analog"}, {"cell", "amp"}, {"view", "schematic"}};
            const auto with = [&](QJsonObject a) {
                for (auto it = amp.begin(); it != amp.end(); ++it) a[it.key()] = it.value();
                return a;
            };
            must("view_create", with({{"type", "schematic"}}));
            for (const auto& [name, cell, w] : {std::tuple{"M1", "sg13_lv_nmos", "10u"}, {"M2", "sg13_lv_nmos", "900n"}, {"R1", "rsil", "2u"}})
                must("instance_add", with({{"master_library", "sg13g2"}, {"master_cell", cell}, {"name", name}, {"x", name[0] == 'R' ? 800 : name[1] == '2' ? 400 : 0}, {"y", 0}, {"params", QJsonObject{{"w", w}}}}));
            must("editor_open", amp);
            app::ViewEditor* e = ciw.editor("analog", "amp", "schematic");
            e->panel()->toggle(true);
            const auto row = [&](const QString& name) {
                for (const auto& p : e->panel()->properties())
                    if (p.name == name) return p;
                return app::Property{};
            };
            e->select("instance", "M1");
            check(e->panel()->what().contains("N-channel transistor") && e->panel()->properties()[1].title == "Gate length (m)" && row("params.wf").value == "10u" && row("params.effective").fixed && row("params.l").about.contains("at least 130n"),
                  "one transistor: the Properties panel is its device's form, titles, units and limits (" + e->panel()->what().toStdString() + ")");
            e->select("instance", "M?");
            check(row("params.w").mixed && !row("params.l").mixed, "two of one device: what differs says so");
            e->select({}, {});
            check(row("params.wf").name.isEmpty(), "different things together: names and values only");

            app::DeviceTable* t = e->deviceTable();
            e->showDeviceTable(true);
            check(t && t->shown() == QStringList{"M1", "M2", "R1"} && t->columns().contains("wf"), "the table: a row an instance, grouped by device (" + t->shown().join(' ').toStdString() + ")");
            t->sortBy("w", false);
            check(t->shown() == QStringList{"M2", "M1", "R1"}, "sorted by number, not by letters: 900n before 10u (" + t->shown().join(' ').toStdString() + ")");
            t->setFilter("900n");
            check(t->shown() == QStringList{"M2"}, "filtered by any text");
            t->setFilter("");
            t->select({"M1", "M2"});
            e->select("instance", "R1");
            check(t->selected() == QStringList{"R1"}, "selecting in the drawing selects the row");
            t->tree()->topLevelItem(0)->child(0)->setSelected(true);
            check(e->selection().size() == 2, "and the other way round");
            const auto w = [&](int k) { return must("view_get", amp).toObject()["instances"].toArray()[k].toObject()["params"].toObject()["w"].toString(); };
            t->sortBy("instance", false);
            check(t->copyDown("w", {"M1", "M2"}).isEmpty() && w(1) == "10u", "a value copied down");
            must("edit_undo", {{"library", "analog"}});
            check(w(1) == "900n", "as one undo step");
            QTreeWidgetItem* cell = t->tree()->topLevelItem(0)->child(1);
            const int column = t->columns().indexOf("l") + 1;
            cell->setText(column, "0.1u");  // as the cell's editor does when it closes
            qapp.processEvents();
            check(e->status().contains("under the least") && t->tree()->topLevelItem(0)->child(1)->text(column) == "0.13u", "a cell typed outside the limits is refused and goes back (" + e->status().toStdString() + ")");
            t->tree()->topLevelItem(0)->child(1)->setText(column, "0.2u");
            qapp.processEvents();
            check(must("view_get", amp).toObject()["instances"].toArray()[1].toObject()["params"].toObject()["l"] == "0.2u", "and one inside them is kept");
            check(t->copyDown("w", {"M1"}).contains("two rows"), "one row is nothing to copy to");
            e->showDeviceTable(false);
            e->panel()->toggle(false);
        }

        // ── Move keeps the wires attached: the netlist is what it was ──
        {
            must("cell_create", {{"library", "analog"}, {"cell", "drag"}});
            const QJsonObject drag{{"library", "analog"}, {"cell", "drag"}, {"view", "schematic"}};
            const auto with = [&](QJsonObject a) {
                for (auto it = drag.begin(); it != drag.end(); ++it) a[it.key()] = it.value();
                return a;
            };
            must("view_create", with({{"type", "schematic"}}));
            // a transistor with a wire on each pin, a second one below whose drain is wired to the first's source, and a wire that tees into that
            for (const auto& [name, y] : {std::pair{"M1", 0}, {"M2", -600}})
                must("instance_add", with({{"master_library", "sg13g2"}, {"master_cell", "sg13_lv_nmos"}, {"name", name}, {"x", 0}, {"y", y}}));
            const auto wire = [&](QJsonArray pts) { must("wire_add", with({{"points", pts}})); };
            const auto label = [&](const char* n, int x, int y) { must("label_add", with({{"name", n}, {"x", x}, {"y", y}})); };
            wire({xy(0, 100), xy(0, 300)}), label("out", 0, 300);
            wire({xy(-100, 0), xy(-400, 0)}), label("in", -400, 0);
            wire({xy(100, 0), xy(300, 0), xy(300, -600), xy(100, -600)}), label("body", 300, -300);
            wire({xy(0, -100), xy(0, -500)}), label("mid", 0, -200);
            wire({xy(0, -300), xy(-400, -300)}), label("mid", -400, -300);
            wire({xy(-100, -600), xy(-400, -600)}), label("in2", -400, -600);
            wire({xy(0, -700), xy(0, -800)}), label("gnd!", 0, -800);
            const auto nets = [&] {
                QStringList out;
                for (const auto& n : must("schematic_check", drag).toObject()["nets"].toArray()) {
                    QStringList t;
                    for (const auto& x : n.toObject()["terminals"].toArray()) t << x.toObject()["instance"].toString() + "." + x.toObject()["pin"].toString();
                    out << n.toObject()["name"].toString() + ": " + t.join(' ');
                }
                return out.join("; ");
            };
            const QString whole = nets();
            check(must("schematic_check", drag).toObject()["errors"].toArray().isEmpty() && whole.contains("mid: M1.S M2.D"), "the circuit to drag about (" + whole.toStdString() + ")");
            const auto move = [&](const char* name, int dx, int dy, bool wires = true) {
                return session.call("objects_move", with({{"objects", QJsonArray{QJsonObject{{"kind", "instance"}, {"key", name}}}}, {"dx", dx}, {"dy", dy}, {"wires", wires}}));
            };
            const QString drawn = QString::fromStdString(str(must("view_get", drag)));
            must("cell_prop_set", {{"library", "sg13g2"}, {"cell", "sg13_lv_nmos"}, {"key", "spice"}, {"value", QJsonObject{{"prefix", "X"}, {"template", "[|D] [|G] [|S] [|B] sg13_lv_nmos w=[@w] l=[@l]"}}}});
            const QString netlist = must("netlist", drag).toString();
            for (const auto& [name, dx, dy] : {std::tuple{"M1", 200, 0}, {"M1", 0, 150}, {"M1", -225, 75}, {"M2", 150, -125}, {"M2", -50, 50}, {"M1", -150, -50}}) {
                const cmd::Result r = move(name, dx, dy);
                const QJsonObject c = must("schematic_check", drag).toObject();
                bool square = true;
                for (const auto& w : must("view_get", drag).toObject()["wires"].toArray()) {
                    const QJsonArray p = w.toObject()["points"].toArray();
                    for (int k = 1; k < p.size(); ++k) square = square && (p[k][0] == p[k - 1][0] || p[k][1] == p[k - 1][1]);
                }
                check(r.ok && nets() == whole && must("netlist", drag).toString() == netlist && netlist.contains("XM2 mid in2 0 body") && c["errors"].toArray().isEmpty() && square, std::string("moved with its wires, ") + name + " by " + std::to_string(dx) + ", " + std::to_string(dy) + ": the netlist is the same, the wires at right angles (" + (r.ok ? nets() : r.error).toStdString() + ")");
                must("edit_undo", {{"library", "analog"}});
                check(QString::fromStdString(str(must("view_get", drag))) == drawn, "one undo puts it all back");
            }
            check(move("M1", 200, 0, false).ok && nets() != whole, "without the wires, they stay and the pins leave them");
            must("edit_undo", {{"library", "analog"}});
            // among M2's wires, where every way of drawing its own runs into one of them
            const cmd::Result shorted = move("M1", 600, -200);
            check(!shorted.ok && shorted.error.contains("would change what is connected") && nets() == whole, "a move that would short two nets is refused, and nothing changed: " + shorted.error.toStdString());

            // unnamed nets are numbered by where they lie: compare who is with whom
            const auto joined = [&] {
                QStringList out;
                for (const QString& n : nets().split("; ")) out << n.section(": ", 1);
                out.sort();
                return out.join("; ");
            };
            // pin on pin with no wire between: parting them draws one
            for (const auto& [name, y] : {std::pair{"M3", -2000}, {"M4", -2200}})
                must("instance_add", with({{"master_library", "sg13g2"}, {"master_cell", "sg13_lv_nmos"}, {"name", name}, {"x", 0}, {"y", y}}));
            const QString abutted = joined();
            const int before = must("view_get", drag).toObject()["wires"].toArray().size();
            check(abutted.contains("M3.S M4.D") && move("M3", 300, 200).ok && joined() == abutted && must("view_get", drag).toObject()["wires"].toArray().size() == before + 1, "pins that abut are joined by a new wire when parted");
            // a wire moved along with nothing else keeps what tees into it, and its own ends' pins
            const QJsonValue mid = must("view_get", drag).toObject()["wires"].toArray()[3].toObject()["id"];
            const cmd::Result slid = session.call("objects_move", with({{"objects", QJsonArray{QJsonObject{{"kind", "wire"}, {"key", mid}}}}, {"dx", -100}, {"dy", 0}, {"wires", true}}));
            check(slid.ok && joined() == abutted, "a wire moved by itself stays joined to what it joined (" + (slid.ok ? joined() : slid.error).toStdString() + ")");
            must("edit_undo", {{"library", "analog"}});
            must("edit_undo", {{"library", "analog"}});
            must("edit_undo", {{"library", "analog"}});
            must("edit_undo", {{"library", "analog"}});

            // stubs on the open pins: the netlist has each pin on a net of its name
            {
                const QJsonObject s{{"library", "analog"}, {"cell", "stubs"}, {"view", "schematic"}};
                const auto there = [&](QJsonObject a) {
                    for (auto it = s.begin(); it != s.end(); ++it) a[it.key()] = it.value();
                    return a;
                };
                must("cell_create", {{"library", "analog"}, {"cell", "stubs"}});
                must("view_create", there({{"type", "schematic"}}));
                must("instance_add", there({{"master_library", "sg13g2"}, {"master_cell", "sg13_lv_nmos"}, {"name", "M1"}, {"x", 0}, {"y", 0}, {"orient", "R90"}}));
                must("instance_add", there({{"master_library", "sg13g2"}, {"master_cell", "sg13_lv_nmos"}, {"name", "M2"}, {"x", 800}, {"y", 0}}));
                const auto make = [&](QJsonObject more) {
                    more["instances"] = QJsonArray{"M1"};
                    return session.call("instance_stubs", there(more));
                };
                const cmd::Result r = make({});
                check(r.ok && r.value.toArray().size() == 4 && must("netlist", s).toString().contains("XM1 D G S B sg13_lv_nmos"), "a stub and the pin's name on each of its four pins (" + (r.ok ? must("netlist", s).toString() : r.error).toStdString() + ")");
                check(!make({}).ok, "nothing is open any more: refused");
                const cmd::Result two = session.call("instance_stubs", there({{"instances", QJsonArray{"M2"}}, {"prefix", "a_"}, {"suffix", "2"}, {"length", 50}}));
                check(two.ok && must("netlist", s).toString().contains("XM2 a_D2 a_G2 a_S2 a_B2"), "with a prefix and a suffix");
                const QString stubbed = must("netlist", s).toString();
                const cmd::Result carried = session.call("objects_move", there({{"objects", QJsonArray{QJsonObject{{"kind", "instance"}, {"key", "M2"}}}}, {"dx", 300}, {"dy", 200}, {"wires", true}}));
                check(carried.ok && must("netlist", s).toString() == stubbed && must("view_get", s).toObject()["wires"].toArray().size() == 8 && str(must("view_get", s).toObject()["wires"]).find("[[1200,200],[1250,200]]") != std::string::npos,
                      "stubs with names travel with their part, whole: " + (carried.ok ? str(must("view_get", s).toObject()["wires"]) : carried.error.toStdString()));
                must("edit_undo", {{"library", "analog"}});
                must("edit_undo", {{"library", "analog"}});
                check(must("view_get", s).toObject()["wires"].toArray().size() == 4 && must("view_get", s).toObject()["labels"].toArray().size() == 4, "one undo takes an instance's stubs away");
                check(!make({{"instances", QJsonArray{"M9"}}}).ok && !session.call("instance_stubs", there({{"instances", QJsonArray{"M2"}}, {"length", 30}})).ok, "no such instance, or a length off the grid: refused");
                // a wire's end where M2's stub would reach
                must("wire_add", there({{"points", QJsonArray{xy(800, 200), xy(1000, 200)}}}));
                const cmd::Result hit = session.call("instance_stubs", there({{"instances", QJsonArray{"M2"}}}));
                check(!hit.ok && must("view_get", s).toObject()["labels"].toArray().size() == 4, "a stub that would run into another wire is refused, and nothing is drawn: " + hit.error.toStdString());
            }

            // ── Mark Net through two levels ──
            {
                const auto in = [](const char* cell) { return QJsonObject{{"library", "analog"}, {"cell", cell}, {"view", "schematic"}}; };
                const auto run = [&](const char* name, const char* cell, QJsonObject a) {
                    const QJsonObject at = in(cell);
                    for (auto it = at.begin(); it != at.end(); ++it) a[it.key()] = it.value();
                    return must(name, a);
                };
                for (const char* c : {"cellin", "cellout"}) must("cell_create", {{"library", "analog"}, {"cell", c}}), run("view_create", c, {{"type", "schematic"}});
                run("pin_add", "cellin", {{"name", "A"}, {"direction", "input"}, {"x", -500}, {"y", 0}});
                run("pin_add", "cellin", {{"name", "Y"}, {"direction", "output"}, {"x", 500}, {"y", 0}});
                run("wire_add", "cellin", {{"points", QJsonArray{xy(-500, 0), xy(-300, 0)}}});
                run("wire_add", "cellin", {{"points", QJsonArray{xy(500, 0), xy(300, 0)}}});
                must("symbol_generate", {{"library", "analog"}, {"cell", "cellin"}});
                run("instance_add", "cellout", {{"master_library", "analog"}, {"master_cell", "cellin"}, {"name", "I7"}, {"x", 0}, {"y", 0}});
                run("instance_stubs", "cellout", {{"instances", QJsonArray{"I7"}}, {"prefix", "top_"}});
                must("editor_open", in("cellout"));
                app::ViewEditor* top = ciw.editor("analog", "cellout", "schematic");
                const auto lit = [](app::ViewEditor* e, int hue) {
                    int n = 0;
                    for (const auto& s : e->canvas()->display().segs) n += s.role == app::Role((int)app::Role::Mark0 + hue);
                    return n;
                };
                check(top->markNet("top_A").isEmpty() && top->markedNets() == QStringList{"top_A"} && lit(top, 0) > 0 && !top->markNet("nothing").isEmpty(), "a net marked is lit; one that is not there is said so");
                top->select("instance", "I7");
                check(top->descend(), "descended");
                app::ViewEditor* in7 = ciw.editor("analog", "cellin", "schematic");
                check(in7 && in7->markedNets() == QStringList{"A"} && lit(in7, 0) > 0, "inside, the same net under its inner name: " + in7->markedNets().join(' ').toStdString());
                check(in7->markNet("Y").isEmpty() && in7->markedNets() == QStringList{"A", "Y"} && lit(in7, 1) > 0, "another, marked inside, in a colour of its own");
                in7->goBack();
                check(top->markedNets() == QStringList{"top_A", "top_Y"} && lit(top, 1) > 0, "and back outside it goes by its outer name: " + top->markedNets().join(' ').toStdString());
                in7->clearMarks();
                check(top->markedNets().isEmpty() && lit(top, 0) == 0 && lit(in7, 0) == 0, "cleared, everywhere");
                top->selectObjects({});
                top->markSelected();
                check(top->tool() == Tool::MarkNet, "with nothing chosen, Mark Net waits for a wire");
                const QJsonObject w = run("view_get", "cellout", {}).toObject()["wires"].toArray()[0].toObject();
                const QJsonArray p0 = w["points"].toArray()[0].toArray(), p1 = w["points"].toArray()[1].toArray();
                top->press({(p0[0].toDouble() + p1[0].toDouble()) / 2, (p0[1].toDouble() + p1[1].toDouble()) / 2});
                check(top->markedNets().size() == 1, "clicked, marked: " + top->status().toStdString());
                top->escape();
                top->clearMarks();
            }

            must("editor_open", drag);
            app::ViewEditor* e = ciw.editor("analog", "drag", "schematic");
            e->select("instance", "M1");
            e->startMove();
            e->press({0, 0});
            e->press({200, 100});
            check(e->options()->value("move", "wires") == "follow" && nets() == whole, "the Move tool's default keeps them: " + e->status().toStdString());
            e->undo();
            check(e->options()->set("move", "wires", "stay").isEmpty() && !e->options()->set("move", "wires", "maybe").isEmpty(), "its option: follow or stay, nothing else");
            e->startMove();
            e->press({0, 0});
            e->press({200, 100});
            check(nets() != whole, "stay: they are left");
            e->undo();
            e->options()->set("move", "wires", "follow");
            e->options()->set("copy", "copies", "3");
            e->select("instance", "M1");
            e->startCopy();
            e->press({0, 0});
            e->press({800, 0});
            check(must("view_get", drag).toObject()["instances"].toArray().size() == 5 && e->selection().size() == 3, "Copy makes as many as asked, each as far from the last");
            e->undo();
            check(must("view_get", drag).toObject()["instances"].toArray().size() == 2, "as one undo step");
            e->options()->set("copy", "copies", "1");
            e->options()->set("wire", "angle", "any");
            e->startWire();
            e->press({1000, 1000});
            e->doubleClick({1100, 1200});
            e->escape();
            const QJsonArray wires = must("view_get", drag).toObject()["wires"].toArray();
            check(wires.last().toObject()["points"].toArray() == QJsonArray{xy(1000, 1000), xy(1100, 1200)}, "a wire at any angle goes straight");
            e->options()->set("wire", "angle", "right");
        }
    }
    fs::remove_all(dir);
    std::printf("%s (%d failure%s)\n", g_fail ? "FAILED" : "OK", g_fail, g_fail == 1 ? "" : "s");
    return g_fail ? 1 : 0;
}
