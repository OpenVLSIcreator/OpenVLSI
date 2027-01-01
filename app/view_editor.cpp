#include "app/view_editor.h"

#include "app/canvas.h"
#include "app/device_table.h"
#include "app/editor_items.h"
#include "app/op_view.h"
#include "app/pad_ring_dialog.h"
#include "app/property_panel.h"
#include "app/tool_options.h"
#include "app/wave_dialog.h"
#include "sch/schematic.h"

#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QInputDialog>
#include <QLineEdit>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QMenuBar>
#include <QMessageBox>
#include <QPushButton>
#include <QStatusBar>
#include <QTimer>

#include <cmath>

namespace app {

namespace {

QJsonArray xy(QPointF p) { return QJsonArray{std::round(p.x()), std::round(p.y())}; }

QPointF turnedPoint(const QString& orient, QPointF p) {  // half units and all: a preview's points are not always whole
    const oadb::Point x = sch::transform(orient.toStdString(), {1, 0}), y = sch::transform(orient.toStdString(), {0, 1});
    return {p.x() * x.x + p.y() * y.x, p.x() * x.y + p.y() * y.y};
}

std::map<QString, std::vector<ToolOption>> knownOptions() {
    using O = ToolOption;
    return {{"move", {{"wires", "Wires", O::Choice, "follow", "follow: they stretch and stay attached; stay: they are left where they are", {"follow", "stay"}}}},
            {"wire", {{"angle", "Angle", O::Choice, "right", "how it runs from the last point: at right angles, or any way", {"right", "any"}}}},
            {"copy", {{"copies", "Copies", O::Count, "1", "each as far from the last as the first from what is copied", {}}}}};
}

// Asks for a master symbol: library, cell, and the cell's symbol views
bool pickMaster(QWidget* parent, Session& s, QString& lib, QString& cell, QString& view) {
    QDialog d(parent);
    d.setWindowTitle("Add Instance");
    auto* form = new QFormLayout(&d);
    auto* find = new QLineEdit(&d);
    find->setAccessibleName("Find");
    find->setPlaceholderText("a part's name, in any library");
    find->setClearButtonEnabled(true);
    form->addRow("Find", find);
    auto *libs = new QComboBox(&d), *cells = new QComboBox(&d), *views = new QComboBox(&d);
    libs->setAccessibleName("Library");
    cells->setAccessibleName("Cell");
    views->setAccessibleName("View");
    form->addRow("Library", libs);
    form->addRow("Cell", cells);
    form->addRow("View", views);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &d);
    form->addRow(buttons);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &d, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    std::map<QString, QStringList> known;
    const auto placeable = [&](const QString& l) -> const QStringList& {  // the cells with a symbol
        const auto [it, fresh] = known.try_emplace(l);
        if (!fresh) return it->second;
        const QJsonObject all = s.call("library_views", {{"library", l}}).value.toObject();
        for (auto c = all.begin(); c != all.end(); ++c)
            for (const auto& v : c.value().toArray())
                if (v.toObject()["type"] == "symbol") { it->second << c.key(); break; }
        return it->second;
    };
    QObject::connect(find, &QLineEdit::textChanged, &d, [&](const QString& q) {  // a name that starts with it, else one that holds it
        if (q.isEmpty()) return;
        for (const bool start : {true, false})
            for (int k = 0; k < libs->count(); ++k)
                for (const QString& c : placeable(libs->itemText(k)))
                    if (start ? c.startsWith(q, Qt::CaseInsensitive) : c.contains(q, Qt::CaseInsensitive)) {
                        libs->setCurrentIndex(k);
                        cells->setCurrentText(c);
                        return;
                    }
    });
    auto fillViews = [&] {
        views->clear();
        for (const auto& v : s.call("view_list", {{"library", libs->currentText()}, {"cell", cells->currentText()}}).value.toArray())
            if (v.toObject()["type"] == "symbol") views->addItem(v.toObject()["view"].toString());
    };
    auto fillCells = [&] {
        cells->clear();
        for (const QString& c : placeable(libs->currentText())) cells->addItem(c);
        fillViews();
    };
    for (const auto& l : s.call("workspace_libraries").value.toArray()) libs->addItem(l.toString());
    QObject::connect(libs, &QComboBox::currentTextChanged, &d, fillCells);
    QObject::connect(cells, &QComboBox::currentTextChanged, &d, fillViews);
    libs->setCurrentText(lib);
    if (placeable(lib).isEmpty())  // nothing of one's own yet: where the parts are
        for (int k = 0; k < libs->count() && placeable(libs->currentText()).isEmpty(); ++k) libs->setCurrentIndex(k);
    fillCells();
    find->setFocus();
    if (d.exec() != QDialog::Accepted || views->currentText().isEmpty()) return false;
    lib = libs->currentText(), cell = cells->currentText(), view = views->currentText();
    return true;
}

}  // namespace

ViewEditor::ViewEditor(Session& session, const QString& lib, const QString& cell, const QString& view, QWidget* parent)
    : QMainWindow(parent, Qt::Window), session_(session), lib_(lib), cell_(cell), view_(view), canvas_(new Canvas(this)),
      status_(new QLabel(this)), panel_(new PropertyPanel(this)), options_(new ToolOptions(canvas_, knownOptions())) {
    connect(options_, &ToolOptions::refused, this, [this](const QString& why) { status_->setText("✗ " + why); });
    connect(options_, &ToolOptions::changed, this, [this] { redraw(); });
    setAttribute(Qt::WA_DeleteOnClose);
    setCentralWidget(canvas_);
    statusBar()->addWidget(status_, 1);
    canvas_->setGrid(kSnap);
    canvas_->whenEmpty = session_.workspace().library(lib_.toStdString()).viewType(cell_.toStdString(), view_.toStdString()) == "symbol"
                             ? "Empty. Create draws lines, shapes and pins. A symbol can also be made from a schematic: open it, and choose Create > Symbol from Schematic."
                             : "Empty. Press I to place a part, W to draw a wire, P to add a pin. A right click shows what else there is.";
    connect(canvas_, &Canvas::pressed, this, [this](QPointF p, Qt::KeyboardModifiers m) { press(p, m); });
    connect(canvas_, &Canvas::moved, this, &ViewEditor::moveTo);
    connect(canvas_, &Canvas::released, this, &ViewEditor::release);
    connect(canvas_, &Canvas::doubleClicked, this, &ViewEditor::doubleClick);
    connect(canvas_, &Canvas::menuRequested, this, [this](QPointF p, QPoint at) { itemsFor(this, underPointer(p))->popup(at); });
    addDockWidget(Qt::RightDockWidgetArea, panel_);
    panel_->setVisible(PropertyPanel::wanted());
    connect(panel_, &PropertyPanel::edited, this, &ViewEditor::setProperty);
    connect(panel_, &PropertyPanel::toggled, this, &ViewEditor::refreshPanel);
    setFocusProxy(canvas_);
    if (view_ != "symbol" && session.call("view_get", {{"library", lib}, {"cell", cell}, {"view", view}}).value.toObject()["type"] == "schematic") {
        devices_ = new DeviceTable(session, lib, cell, view, this);
        addDockWidget(Qt::BottomDockWidgetArea, devices_);
        devices_->hide();
        connect(devices_, &DeviceTable::chosen, this, [this](const QStringList& names) {
            std::set<std::pair<QString, QString>> objects;
            for (const QString& n : names) objects.insert({"instance", n});
            selectObjects(objects);
        });
        connect(devices_, &DeviceTable::said, this, [this](const QString& what) { status_->setText(what); });
    }
    connect(&session_, &Session::changed, this, &ViewEditor::reload);
    reload();
    setWindowTitle((isSchematic() ? "Schematic Editing: " : "Symbol Editing: ") + lib + " " + cell + " " + view);
    buildMenus();
    resize(1000, 700);
    QTimer::singleShot(0, this, &ViewEditor::fit);  // once the window is laid out
}

void ViewEditor::buildMenus() {
    // One table: the menu bar, the right-click menu (what each is for), the shortcuts and ui_actions all come of it
    const auto add = [this](QMenu* m, const QString& text, const QKeySequence& key, const char* command, int for_, std::function<void()> fn) { return addItem(this, m, text, key, command, for_, std::move(fn)); };
    const auto pins = [this] {
        const QString names = QInputDialog::getText(this, "Pin", "Pin names (one per click):");
        if (names.trimmed().isEmpty()) return;
        bool ok = false;
        const QString dir = QInputDialog::getItem(this, "Pin", "Direction:", {"input", "output", "inputOutput"}, 0, false, &ok);
        if (ok) startPin(names, dir);
    };
    const bool sch = isSchematic();
    QMenu* edit = menuBar()->addMenu("&Edit");
    add(edit, "Undo", QKeySequence("U"), "edit_undo", on::Nothing, [this] { undo(); });
    add(edit, "Redo", QKeySequence("Shift+U"), "edit_redo", on::Nothing, [this] { redo(); });
    edit->addSeparator();
    add(edit, "Move", QKeySequence("M"), "editor_tool", on::Object, [this] { startMove(); });
    add(edit, "Copy", QKeySequence("C"), "editor_tool", on::Object, [this] { startCopy(); });
    add(edit, "Rotate", sch ? QKeySequence("R") : QKeySequence("Shift+O"), "editor_rotate", on::Object | on::Tool, [this] { turn("R90"); });
    add(edit, "Flip Left to Right", sch ? QKeySequence("Shift+R") : QKeySequence(), "editor_rotate", on::Object | on::Tool, [this] { turn("MY"); });
    add(edit, "Flip Top to Bottom", sch ? QKeySequence("Ctrl+R") : QKeySequence(), "editor_rotate", on::Object | on::Tool, [this] { turn("MX"); });
    edit->addSeparator();
    add(edit, "Cut", QKeySequence::Cut, "editor_cut", on::Object, [this] { cut(); });
    add(edit, "Copy to Clipboard", QKeySequence::Copy, "editor_copy", on::Object, [this] { copy(); });
    add(edit, "Paste", QKeySequence::Paste, "editor_paste", on::Nothing, [this] { startPaste(); });
    // Both keys on one action: a hidden action's shortcut does not fire
    add(edit, "Delete", QKeySequence::Delete, "editor_delete", on::Object, [this] { deleteSelection(); })->setShortcuts({QKeySequence(Qt::Key_Delete), QKeySequence(Qt::Key_Backspace)});
    add(edit, "Properties", QKeySequence("Q"), "editor_properties", on::Object, [this] { panel_->toggle(panel_->isHidden()); });
    add(edit, "Cancel", QKeySequence(Qt::Key_Escape), "editor_escape", on::Tool, [this] { escape(); });
    if (sch) add(edit, "Tool Options", QKeySequence("F3"), "editor_options", 0, [this] { if (!options_->take()) status_->setText("Tool options: start Move, Wire or Copy first"); });

    if (sch) {
        add(edit, "Source Wave…", {}, "editor_wave", on::Instance, [this] {
            for (const auto& [kind, key] : selection_)
                if (kind == "instance") {
                    if (const QString why = openWaveDialog(session_, lib_, cell_, view_, key, this); !why.isEmpty()) status_->setText("✗ " + why);
                    return;
                }
            status_->setText("Source Wave: select a source first");
        });
        edit->addSeparator();
        const auto constrain = [this](const char* command, QJsonObject args, const QString& done) {
            QJsonArray names;
            for (const auto& [kind, key] : selection_) if (kind == "instance") names.append(key);
            args.insert("library", lib_), args.insert("cell", cell_), args.insert("view", view_), args.insert("instances", names);
            const cmd::Result r = names.isEmpty() ? cmd::Result{false, {}, "select the transistors first"} : session_.call(command, args);
            if (r.ok) reload();
            status_->setText(r.ok ? done : "✗ " + r.error);
            if (r.ok && QLatin1String(command) == QLatin1String("constraint_add")) notYet(r.value.toArray().last().toObject());
        };
        add(edit, "Match Pair", QKeySequence("Shift+M"), "constraint_add", on::Several, [constrain] { constrain("constraint_add", {{"type", "matched_pair"}}, "Matched: a generated layout draws the two as one cell, their fingers A B B A"); });
        add(edit, "Match Pair in Two Rows", {}, "constraint_add", on::Several, [constrain] { constrain("constraint_add", {{"type", "matched_pair"}, {"rows", 2}}, "Matched: a generated layout draws the two as one cell, A B B A over B A A B"); });
        add(edit, "Match Mirror", {}, "constraint_add", on::Several, [constrain] { constrain("constraint_add", {{"type", "current_mirror"}}, "Matched: a generated layout draws them as one cell, their fingers about one centre"); });
        add(edit, "Make Symmetric", {}, "constraint_add", on::Several, [constrain] { constrain("constraint_add", {{"type", "symmetry"}}, "Symmetric: a generated layout draws the two as each other's mirror image"); });
        add(edit, "Unmatch", {}, "constraint_delete", on::Several | on::Instance, [constrain] { constrain("constraint_delete", {}, "No longer matched"); });
    }

    QMenu* selectMenu = menuBar()->addMenu("&Select");
    add(selectMenu, "Select All", QKeySequence::SelectAll, "editor_select", on::Nothing, [this] { select({}); });
    add(selectMenu, "Select Nothing", QKeySequence("Ctrl+D"), "editor_select", 0, [this] { selectObjects({}); });
    add(selectMenu, "Invert Selection", {}, "editor_select", 0, [this] { select({}, {}, "invert"); });
    if (sch) {
        add(selectMenu, "All Instances", {}, "editor_select", 0, [this] { select("instance"); });
        add(selectMenu, "All Wires", {}, "editor_select", 0, [this] { select("wire"); });
        add(selectMenu, "All Wire Names", {}, "editor_select", 0, [this] { select("label"); });
    } else {
        add(selectMenu, "All Shapes", {}, "editor_select", 0, [this] { select("shape"); });
    }
    add(selectMenu, "All Pins", {}, "editor_select", 0, [this] { select("pin"); });
    add(selectMenu, "Find…", QKeySequence("Ctrl+Shift+F"), "editor_select", on::Nothing, [this] {
        const QString name = QInputDialog::getText(this, "Find", "Name of an instance, cell, net, pin or text (* for any):");
        if (name.isEmpty()) return;
        if (const int n = select({}, name)) fitSelection(), status_->setText(QString("Found %1").arg(n));
        else status_->setText("Nothing here is named " + name);
    });

    QMenu* create = menuBar()->addMenu("&Create");
    if (sch) {
        add(create, "Instance…", QKeySequence("I"), "editor_tool", on::Nothing, [this] {
            QString l = masterLib_.isEmpty() ? lib_ : masterLib_, c = masterCell_, v = masterView_;
            if (pickMaster(this, session_, l, c, v)) startInstance(l, c, v);
        });
        add(create, "Wire", QKeySequence("W"), "editor_tool", on::Nothing, [this] { startWire(); });
        add(create, "Wire Name…", QKeySequence("L"), "editor_tool", on::Nothing | on::Wire, [this] {
            const QString names = QInputDialog::getText(this, "Wire Name", "Names (one per click):");
            if (!names.trimmed().isEmpty()) startLabel(names);
        });
        add(create, "Pin…", QKeySequence("P"), "editor_tool", on::Nothing, pins);
        add(create, "Wire Stubs…", QKeySequence("Ctrl+Shift+W"), "instance_stubs", on::Instance | on::Several, [this] { askStubs(); });
        create->addSeparator();
        add(create, "Symbol from Schematic", {}, "symbol_generate", 0, [this] {
            if (!generateSymbol()) QMessageBox::warning(this, "Symbol", status_->text());
        });
        add(create, "Pads for Every Pin…", {}, "schematic_pads_add", on::Nothing, [this] {
            const cmd::Result plan = call("schematic_pads_add", {{"plan", true}});
            if (!plan.ok) return void(QMessageBox::information(this, "Pads for Every Pin", plan.error));
            PadsForPins dialog(plan.value.toObject(), this);
            if (dialog.exec() != QDialog::Accepted) return;
            const cmd::Result r = call("schematic_pads_add", {{"kinds", dialog.kinds()}});
            if (!r.ok) return void(QMessageBox::warning(this, "Pads for Every Pin", r.error));
            fit();
            status_->setText(QString("%1 pads added, joined to the chip by their nets' names").arg(r.value.toObject()["pads"].toArray().size()));
        });
        add(create, "Layout from Schematic", {}, "layout_generate", on::Nothing, [this] {
            const QJsonObject where{{"library", lib_}, {"cell", cell_}};
            QJsonObject args = where;
            args["schematic"] = view_;
            const cmd::Result r = session_.call("layout_generate", args);
            if (!r.ok) return void(QMessageBox::warning(this, "Layout from Schematic", r.error));
            session_.call("editor_open", {{"library", lib_}, {"cell", cell_}, {"view", "layout"}});
        });
        QMenu* checkMenu = menuBar()->addMenu("Chec&k");
        add(checkMenu, "Check", QKeySequence("X"), "schematic_check", on::Nothing, [this] {
            const QJsonObject r = check();
            QStringList lines;
            for (const auto& e : r["errors"].toArray()) lines << "error: " + e.toString();
            for (const auto& w : r["warnings"].toArray()) lines << "warning: " + w.toString();
            if (!lines.isEmpty()) QMessageBox::information(this, "Check", lines.join("\n"));
        });
        add(checkMenu, "Electrical Rules", QKeySequence("Shift+X"), "verify_erc", 0, [this] {
            const cmd::Result r = session_.call("verify_erc", {{"library", lib_}, {"cell", cell_}, {"schematic", view_}});
            QStringList lines;
            for (const auto& rule : r.value.toObject()["rules"].toArray())
                for (const auto& v : rule.toObject()["violations"].toArray())
                    lines << rule.toObject()["description"].toString() + (v.toObject()["net"].isNull() ? QString() : ", net " + v.toObject()["net"].toString()) + ": " + v.toObject()["detail"].toString();
            status_->setText(r.ok ? QString("Electrical rules: %1 violation(s)").arg(lines.size()) : "✗ " + r.error);
            if (!r.ok || !lines.isEmpty()) QMessageBox::information(this, "Electrical Rules", r.ok ? lines.join("\n") : r.error);
        });
        QMenu* simMenu = menuBar()->addMenu("&Simulation");
        add(simMenu, "Set Up Simulation", {}, "editor_simulation", on::Nothing, [this] { openSimulation(); });
        add(simMenu, "Plot Net", QKeySequence("Shift+V"), "editor_plot_nets", on::Wire | on::Label, [this] { plotSelectedNets(); });
        add(simMenu, "Cross-Probe in Layout && Waveforms", QKeySequence("Ctrl+Shift+P"), "cross_probe", on::Wire | on::Label | on::Instance, [this] { crossProbeSelection(); });
    } else {
        add(create, "Line", QKeySequence("L"), "editor_tool", on::Nothing, [this] { startShape(Tool::Line); });
        add(create, "Rectangle", QKeySequence("R"), "editor_tool", on::Nothing, [this] { startShape(Tool::Rect); });
        add(create, "Polygon", QKeySequence("G"), "editor_tool", on::Nothing, [this] { startShape(Tool::Polygon); });
        add(create, "Ellipse", QKeySequence("E"), "editor_tool", on::Nothing, [this] { startShape(Tool::Ellipse); });
        add(create, "Pin…", QKeySequence("P"), "editor_tool", on::Nothing, pins);
        add(create, "Label…", QKeySequence("T"), "editor_tool", on::Nothing, [this] {
            const QString text = QInputDialog::getText(this, "Label", "Text ([@instanceName], [@cellName], [@param]):");
            if (!text.isEmpty()) startText(text);
        });
    }
    QMenu* hier = menuBar()->addMenu("&Hierarchy");
    if (sch) add(hier, "Descend", QKeySequence("Shift+E"), "editor_descend", on::Instance, [this] { descend(); });
    add(hier, "Return", QKeySequence("Ctrl+E"), "editor_return", on::Nothing, [this] { goBack(); });
    QMenu* viewMenu = menuBar()->addMenu("&View");
    add(viewMenu, "Fit", QKeySequence("F"), "editor_fit", on::Nothing, [this] { fit(); });
    add(viewMenu, "Fit Selection", QKeySequence("Ctrl+T"), "editor_fit", on::Object, [this] { fitSelection(); });
    add(viewMenu, "Zoom In", QKeySequence("]"), "editor_zoom", 0, [this] { canvas_->zoomBy(2); });
    add(viewMenu, "Zoom Out", QKeySequence("["), "editor_zoom", 0, [this] { canvas_->zoomBy(0.5); });
    if (sch) {
        viewMenu->addSeparator();
        add(viewMenu, "Mark Net", QKeySequence("N"), "editor_mark_net", on::Nothing, [this] { markSelected(); });
        add(viewMenu, "Mark This Net", {}, "editor_mark_net", on::Wire | on::Label | on::Pin, [this] { markSelected(); });
        add(viewMenu, "Clear Marks", QKeySequence("Shift+N"), "editor_marks_clear", on::Nothing, [this] { clearMarks(); });
    }
    if (sch) add(viewMenu, "Device Table", QKeySequence("Ctrl+Shift+D"), "editor_device_table", on::Nothing, [this] { showDeviceTable(devices_->isHidden()); });
    if (sch) {  // the last run's operating point on the drawing, and as a table
        viewMenu->addSeparator();
        add(viewMenu, "Operating Point", QKeySequence("Ctrl+Shift+O"), "editor_operating_point", on::Nothing, [this] { showOperatingPoint(op_.empty()); });
        add(viewMenu, "Operating Point Table…", {}, "editor_op_table", on::Nothing, [this] { openOperatingPointTable(session_, {{"library", lib_}, {"cell", cell_}, {"view", view_}}, {}, {}, this); });
    }
}

QJsonArray ViewEditor::chosen() const {
    QJsonArray out;
    for (const auto& [kind, key] : selection_) out.append(QJsonObject{{"kind", kind}, {"key", key}});
    return out;
}

void ViewEditor::choose(const QJsonArray& made) {
    selection_.clear();
    for (const auto& v : made) selection_.insert({v.toObject()["kind"].toString(), v.toObject()["key"].toString()});
    redraw();
}

int ViewEditor::selectObjects(const std::set<std::pair<QString, QString>>& objects, const QString& mode) {
    std::set<std::pair<QString, QString>> next;
    for (const auto& it : scene_.items())
        if (const std::pair<QString, QString> o{it.kind, it.key}; chosenAfter(mode, selection_.count(o), objects.count(o))) next.insert(o);
    selection_ = std::move(next);
    redraw();
    return (int)selection_.size();
}

int ViewEditor::select(const QString& kind, const QString& name, const QString& mode) {
    std::set<std::pair<QString, QString>> met;
    const auto meet = [&](const char* of, const QString& key, const QStringList& names) {
        if (!kind.isEmpty() && kind != of) return;
        for (const QString& n : names)
            if (named(n, name)) return void(met.insert({of, key}));
    };
    const auto id = [](const QJsonObject& o) { return QString::number((qint64)o["id"].toDouble()); };
    const QJsonObject v = scene_.view();
    for (const auto& i : v["instances"].toArray()) meet("instance", i.toObject()["name"].toString(), {i.toObject()["name"].toString(), i.toObject()["master"].toString().section('/', 1, 1)});
    for (const auto& p : v["pins"].toArray()) meet("pin", id(p.toObject()), {p.toObject()["name"].toString()});
    for (const auto& l : v["labels"].toArray()) meet("label", id(l.toObject()), {l.toObject()["name"].toString()});
    for (const auto& s : v["shapes"].toArray()) if (name.isEmpty() || s.toObject()["kind"] == "label") meet("shape", id(s.toObject()), {s.toObject()["text"].toString()});
    if (name.isEmpty()) for (const auto& w : v["wires"].toArray()) meet("wire", id(w.toObject()), {QString()});
    return selectObjects(met, mode);
}

int ViewEditor::underPointer(QPointF world) {
    if (tool_ != Tool::Select) return on::Tool;
    const int k = scene_.hit(world, tolerance());
    if (k < 0) {
        selectObjects({});
        return on::Nothing;
    }
    const std::pair<QString, QString> key{scene_.items()[k].kind, scene_.items()[k].key};
    if (!selection_.count(key)) selectObjects({key});
    if (selection_.size() > 1) return on::Several;
    return key.first == "instance" ? on::Instance : key.first == "wire" ? on::Wire : key.first == "label" ? on::Label : key.first == "pin" ? on::Pin : on::Shape;
}

QJsonArray ViewEditor::menuAt(QPointF world) {
    const std::unique_ptr<QMenu> menu(itemsFor(this, underPointer(world)));
    return listed(*menu);
}

void ViewEditor::fitSelection() {
    QRectF box;
    for (const auto& [kind, key] : selection_)
        if (const int k = scene_.find(kind, key); k >= 0) {
            const QRectF b = scene_.items()[k].box.adjusted(-kSnap, -kSnap, kSnap, kSnap);  // a wire's has no height
            box = box.isNull() ? b : box.united(b);
        }
    if (!box.isNull()) canvas_->fit(box);
}

// ---- The clipboard

bool ViewEditor::copy() {
    if (selection_.empty()) {
        status_->setText("Copy: select something first");
        return false;
    }
    const cmd::Result r = call("view_get", {{"objects", chosen()}});
    if (!r.ok) return false;
    toClipboard("schematic", r.value.toObject());
    status_->setText(QString("Copied %1 object(s)").arg(selection_.size()));
    return true;
}

bool ViewEditor::cut() {
    if (!copy()) return false;
    deleteSelection();
    return true;
}

bool ViewEditor::startPaste() {
    QString error;
    const QJsonObject content = fromClipboard("schematic", &error);
    if (content.isEmpty()) {
        status_->setText(error);
        return false;
    }
    setTool(Tool::Select);
    carried_.setContent(session_, content);
    ref_ = snap(carried_.bounds().center());
    orient_ = "R0";
    setTool(Tool::Paste);
    return true;
}

// ---- The Properties panel

void ViewEditor::refreshPanel() {
    if (panel_->isHidden() || (!panelStale_ && panelOf_ == selection_)) return;
    panelStale_ = false;
    panelOf_ = selection_;
    static const QStringList kOrients = {"R0", "R90", "R180", "R270", "MX", "MY", "MXR90", "MYR90"};
    static const QStringList kJustify = {"upperLeft", "upperCenter", "upperRight", "centerLeft", "centerCenter", "centerRight", "lowerLeft", "lowerCenter", "lowerRight"};
    const QJsonObject v = scene_.view();
    std::map<std::pair<QString, QString>, QJsonObject> objects;
    for (const auto& [kind, list] : {std::pair{"shape", "shapes"}, {"pin", "pins"}, {"instance", "instances"}, {"wire", "wires"}, {"label", "labels"}})
        for (const auto& o : v[list].toArray()) objects[{kind, QLatin1String(kind) == QLatin1String("instance") ? o.toObject()["name"].toString() : QString::number((qint64)o.toObject()["id"].toDouble())}] = o.toObject();
    std::map<QString, QJsonObject> defaults;  // by master
    // Instances of one device whose cell has a form are asked for by it
    QString device, formTitle;
    for (const auto& key : selection_) {
        const QString master = objects[key]["master"].toString().section('/', 0, 1);
        if (key.first != "instance" || (!device.isEmpty() && device != master)) {
            device.clear();
            break;
        }
        device = master;
    }
    if (!device.isEmpty() && !session_.call("cell_prop_get", {{"library", device.section('/', 0, 0)}, {"cell", device.section('/', 1, 1)}, {"key", "form"}}).ok) device.clear();
    QString broken;
    std::vector<std::vector<Property>> each;
    std::map<QString, int> count;
    for (const auto& key : selection_) {
        const QString& kind = key.first;
        const QJsonObject o = objects[key];
        ++count[kind];
        std::vector<Property> p;
        const auto place = [&](const QJsonArray& at) {
            p.push_back({"x", "X", QString::number(at[0].toDouble(), 'f', 0), {}, "in database units"});
            p.push_back({"y", "Y", QString::number(at[1].toDouble(), 'f', 0), {}, "in database units"});
        };
        if (kind == "instance") {
            const QString master = o["master"].toString();
            if (!defaults.count(master)) {
                const cmd::Result r = session_.call("cell_prop_get", {{"library", master.section('/', 0, 0)}, {"cell", master.section('/', 1, 1)}, {"key", "params"}});
                defaults[master] = r.ok ? r.value.toObject() : QJsonObject();  // a cell without parameters has no such property
            }
            p.push_back({"name", "Name", key.second, {}, "I0<3:0> places four, I0<3> to I0<0>, each on its own bit of a bus", selection_.size() > 1});
            QJsonObject params = defaults[master];
            const QJsonObject own = o["params"].toObject();
            for (auto it = own.begin(); it != own.end(); ++it) params[it.key()] = it.value();
            if (!device.isEmpty()) {
                const cmd::Result r = session_.call("device_form", {{"library", lib_}, {"cell", cell_}, {"view", view_}, {"instance", key.second}});
                if (!r.ok) broken = r.error;
                formTitle = r.value.toObject()["title"].toString();
                for (const auto& v : r.value.toObject()["fields"].toArray()) {
                    const QJsonObject f = v.toObject();
                    const QString name = f["name"].toString(), unit = f["unit"].toString();
                    QStringList limits, choices;
                    if (f.contains("min")) limits << "at least " + f["min"].toString() + unit;
                    if (f.contains("max")) limits << "at most " + f["max"].toString() + unit;
                    if (f.contains("step")) limits << "in steps of " + f["step"].toString() + unit;
                    if (!f["default"].toString().isEmpty()) limits << "standard " + f["default"].toString();
                    for (const auto& c : f["choices"].toArray()) choices << c.toString();
                    const QString about = f["about"].toString() + (limits.isEmpty() ? QString() : (f["about"].toString().isEmpty() ? "" : "\n") + limits.join(", "));
                    Property one{"params." + name, f["title"].toString() + (unit.isEmpty() ? QString() : " (" + unit + ")"), f["value"].toString(), choices, about, f["fixed"].toBool(), f["standard"].toBool()};
                    if (f["expression"].toBool()) one.note = "  (expression)";
                    p.push_back(one);
                    params.remove(name);
                }
            }
            for (auto it = params.begin(); it != params.end(); ++it)
                p.push_back({"params." + it.key(), it.key(), it.value().toVariant().toString(), {}, own.contains(it.key()) ? "Clear it to go back to the cell's default" : "", false, !own.contains(it.key())});
            p.push_back({"params+", "New parameter", "", {}, "name = value"});
            p.push_back({"master", "Cell", master, {}, "library/cell/view of its symbol: another one replaces it"});
            p.push_back({"orient", "Orientation", o["orient"].toString(), kOrients});
            place(o["at"].toArray());
            if (o.contains("matched")) p.push_back({"matched", "Matched with", o["matched"].toString(), {}, "Edit > Unmatch takes it away", true});
            if (o.contains("not_drawable")) p.push_back({"not_drawable", "Not drawable yet", o["not_drawable"].toString(), {}, o["not_drawable"].toString() + ". Check says what would do", true});
        } else if (kind == "pin") {
            p.push_back({"name", "Name", o["name"].toString(), {}, "d<3:0> is a bus of four", selection_.size() > 1});
            p.push_back({"direction", "Direction", o["direction"].toString(), {"input", "output", "inputOutput"}});
            place(o["at"].toArray());
        } else if (kind == "label") {
            p.push_back({"name", "Net name", o["name"].toString(), {}, "A name ending in ! is one net everywhere"});
            place(o["at"].toArray());
        } else if (kind == "shape") {
            if (o["kind"] == "label") {
                p.push_back({"text", "Text", o["text"].toString(), {}, "[@instanceName], [@cellName] and [@parameter] are filled in where the symbol is placed"});
                p.push_back({"justify", "Justified", o["justify"].toString(), kJustify});
                place(o["points"].toArray()[0].toArray());
            }
            p.push_back({"layer", "Layer", o["layer"].toString(), {"device", "pin", "annotate"}});
        } else if (selection_.size() == 1) {
            const cmd::Result r = session_.call("schematic_check", {{"library", lib_}, {"cell", cell_}, {"view", view_}});
            p.push_back({"net", "Net", r.value.toObject()["wires"].toObject()[key.second].toString(), {}, "Create > Wire Name… names it", true});
        }
        each.push_back(std::move(p));
    }
    QStringList what;
    for (const auto& [kind, n] : count) what << QString("%1 %2%3").arg(n).arg(kind == "label" && isSchematic() ? QString("wire name") : kind, n > 1 ? "s" : "");
    panel_->setProperties(!broken.isEmpty() ? broken : what.isEmpty() ? QString("Select something to see its properties") : what.join(", ") + (formTitle.isEmpty() ? QString() : ": " + formTitle), inCommon(each));
}

void ViewEditor::setProperty(const QString& name, const QString& value) {
    QJsonObject values;
    if (name == "x" || name == "y") {
        bool ok = false;
        values[name] = value.trimmed().toDouble(&ok);
        if (!ok) {
            status_->setText("✗ " + value + " is not a number");
            return;
        }
    } else if (name.startsWith("params.")) {
        values["params"] = QJsonObject{{name.mid(7), value.trimmed()}};
    } else if (name == "params+") {
        const QString key = value.section('=', 0, 0).trimmed(), v = value.section('=', 1).trimmed();
        if (key.isEmpty() || v.isEmpty()) {
            status_->setText("✗ a new parameter is name = value");
            return;
        }
        values["params"] = QJsonObject{{key, v}};
    } else {
        values[name] = name == "text" ? value : value.trimmed();
    }
    const bool renamed = name == "name" && selection_.size() == 1 && selection_.begin()->first == "instance";
    const QJsonArray objects = chosen();
    if (renamed) selection_.insert({"instance", value.trimmed()});  // the redraw after the command keeps the one that is there
    const cmd::Result r = call("objects_set", {{"objects", objects}, {"values", values}});
    if (r.ok) status_->setText(prompt());
    panelStale_ = true;  // a refused value goes back to what it was
    reload();
    if (!r.ok) status_->setText("✗ " + r.error);
}

QPointF ViewEditor::snap(QPointF p) const {
    return {std::round(p.x() / kSnap) * kSnap, std::round(p.y() / kSnap) * kSnap};
}

double ViewEditor::tolerance() const { return 5 * canvas_->scale(); }

cmd::Result ViewEditor::call(const QString& name, QJsonObject args) {
    args["library"] = lib_;
    args["cell"] = cell_;
    args["view"] = view_;
    const cmd::Result r = session_.call(name, args);
    if (!r.ok) status_->setText("✗ " + r.error);
    return r;
}

// ---- Mark Net

static QStringList netsOf(const QString& wire);

namespace {

// A view's nets as schematic_check gives them: [{name, terminals: [{instance, pin} or a port's {pin}]}]
QJsonArray netsIn(Session& s, const QString& view) {
    return s.call("schematic_check", {{"library", view.section('/', 0, 0)}, {"cell", view.section('/', 1, 1)}, {"view", view.section('/', 2)}}).value.toObject()["nets"].toArray();
}

// The nets of the other level that these join through instance `by`: from a schematic to the one inside its instance, or back out
std::set<QString> across(Session& s, const QString& outer, const QString& inner, const QString& by, const std::set<QString>& nets, bool inward) {
    const QStringList instances = netsOf(by);
    const QJsonArray out = netsIn(s, outer), in = netsIn(s, inner);
    std::set<QString> pins, found;
    for (const auto& n : inward ? out : in)
        if (nets.count(n.toObject()["name"].toString()))
            for (const auto& t : n.toObject()["terminals"].toArray())
                if (const QJsonObject o = t.toObject(); inward ? instances.contains(o["instance"].toString()) : !o.contains("instance")) pins.insert(o["pin"].toString());
    for (const auto& n : inward ? in : out)
        for (const auto& t : n.toObject()["terminals"].toArray())
            if (const QJsonObject o = t.toObject(); (inward ? !o.contains("instance") : instances.contains(o["instance"].toString())) && pins.count(o["pin"].toString()))
                found.insert(n.toObject()["name"].toString());
    return found;
}

}  // namespace

QString ViewEditor::netOf(const QString& kind, const QString& key) const {
    if (kind == "pin") {
        for (const auto& p : scene_.view()["pins"].toArray())
            if (QString::number((qint64)p.toObject()["id"].toDouble()) == key) return p.toObject()["name"].toString();
    }
    const cmd::Result r = session_.call("schematic_check", {{"library", lib_}, {"cell", cell_}, {"view", view_}});
    return r.value.toObject()[kind + "s"].toObject()[key].toString();
}

QString ViewEditor::markNet(const QString& net) {
    const QStringList bits = netsOf(net);
    if (bits.isEmpty()) return "Mark Net: there is no net there";
    QString view = lib_ + "/" + cell_ + "/" + view_;
    std::set<QString> nets(bits.begin(), bits.end());
    bool here = false;
    for (const auto& n : netsIn(session_, view)) here = here || nets.count(n.toObject()["name"].toString());
    if (!here) return "Mark Net: there is no net " + net + " in this schematic";
    // kept at the highest level it reaches of those come through: going back shows it under its name there
    for (std::set<QString> seen{view}; session_.cameFrom.count(view) && session_.cameBy.count(view);) {
        const QJsonObject from = session_.cameFrom.at(view);
        const QString outer = from["library"].toString() + "/" + from["cell"].toString() + "/" + from["view"].toString();
        if (!seen.insert(outer).second) break;
        const std::set<QString> up = across(session_, outer, view, session_.cameBy.at(view), nets, false);
        if (up.empty()) break;
        nets = up, view = outer;
    }
    const QStringList kept(nets.begin(), nets.end());
    for (const auto& m : session_.netMarks)
        if (m.view == view && m.bits == kept) return {};  // marked already, its colour as it was
    session_.netMarks.push_back({view, kept, session_.marksMade++ % kMarkHues});
    emit session_.changed();  // every editor lights it
    return {};
}

void ViewEditor::markSelected() {
    QStringList nets;
    for (const auto& [kind, key] : selection_)
        if (kind == "wire" || kind == "label" || kind == "pin")
            if (const QString n = netOf(kind, key); !n.isEmpty() && !nets.contains(n)) nets << n;
    if (nets.isEmpty()) return setTool(Tool::MarkNet);
    for (const QString& n : nets)
        if (const QString why = markNet(n); !why.isEmpty()) return status_->setText("✗ " + why);
    status_->setText("Marked " + nets.join(", ") + " (Shift+N clears)");
}

void ViewEditor::clearMarks() {
    session_.netMarks.clear();
    session_.marksMade = 0;
    emit session_.changed();
}

std::map<QString, int> ViewEditor::marksHere() const {
    std::map<QString, int> out;
    if (session_.netMarks.empty() || !isSchematic()) return out;
    // the views come down through to get here, this one first
    QStringList path{lib_ + "/" + cell_ + "/" + view_};
    while (session_.cameFrom.count(path.last()) && session_.cameBy.count(path.last())) {
        const QJsonObject from = session_.cameFrom.at(path.last());
        const QString outer = from["library"].toString() + "/" + from["cell"].toString() + "/" + from["view"].toString();
        if (path.contains(outer)) break;
        path << outer;
    }
    for (const auto& m : session_.netMarks) {
        std::set<QString> nets(m.bits.begin(), m.bits.end());
        int k = path.indexOf(m.view);
        if (k < 0) {  // another branch of the design: only a global net is the same one there
            for (const QString& n : m.bits) if (n.endsWith('!')) out[n] = m.hue;
            continue;
        }
        for (; k > 0 && !nets.empty(); --k) {
            std::set<QString> inner = across(session_, path[k], path[k - 1], session_.cameBy.at(path[k - 1]), nets, true);
            for (const QString& n : nets) if (n.endsWith('!')) inner.insert(n);
            nets = std::move(inner);
        }
        for (const QString& n : nets) out[n] = m.hue;
    }
    return out;
}

QStringList ViewEditor::markedNets() const {
    QStringList out;
    for (const auto& [net, hue] : marksHere()) out << net;
    return out;
}

void ViewEditor::light() {
    lit_.clear();
    const std::map<QString, int> marks = marksHere();
    if (marks.empty()) return;
    const QJsonObject k = session_.call("schematic_check", {{"library", lib_}, {"cell", cell_}, {"view", view_}}).value.toObject();
    const auto one = [&](const char* kind, const QString& key, const QString& net) {
        for (const QString& bit : netsOf(net))
            if (const auto m = marks.find(bit); m != marks.end()) return void(lit_[{kind, key}] = m->second);
    };
    for (const char* kind : {"wire", "label"}) {
        const QJsonObject nets = k[QString(kind) + "s"].toObject();
        for (auto it = nets.begin(); it != nets.end(); ++it) one(kind, it.key(), it.value().toString());
    }
    for (const auto& p : scene_.view()["pins"].toArray()) one("pin", QString::number((qint64)p.toObject()["id"].toDouble()), p.toObject()["name"].toString());
}

void ViewEditor::reload() {
    const QString error = scene_.load(session_, lib_, cell_, view_);
    if (!error.isEmpty()) {
        status_->setText("This view cannot be read: " + error);
        selection_.clear();
        points_.clear();
        setTool(Tool::Select);
    }
    for (auto it = selection_.begin(); it != selection_.end();)  // what an undo or another editor removed
        it = scene_.find(it->first, it->second) < 0 ? selection_.erase(it) : std::next(it);
    panelStale_ = true;
    if (devices_ && !devices_->isHidden()) devices_->refresh();
    light();
    redraw();
}

void ViewEditor::showDeviceTable(bool shown) {
    if (!devices_) return;
    devices_->setVisible(shown);
    if (shown) devices_->refresh();
    redraw();
}

bool ViewEditor::openSimulation() {
    QString view;
    for (const auto& w : session_.call("view_list", {{"library", lib_}, {"cell", cell_}}).value.toArray())
        if (w.toObject()["type"] == "maestro") { view = w.toObject()["view"].toString(); break; }
    if (view.isEmpty()) {
        const cmd::Result made = session_.call("view_create", {{"library", lib_}, {"cell", cell_}, {"type", "maestro"}});
        if (!made.ok) {
            status_->setText("✗ " + made.error);
            return false;
        }
        view = "maestro";
    }
    const cmd::Result r = session_.call("editor_open", {{"library", lib_}, {"cell", cell_}, {"view", view}});
    if (!r.ok) status_->setText("✗ " + r.error);
    return r.ok;
}

void ViewEditor::fit() { canvas_->fit(scene_.bounds()); }

void ViewEditor::setTool(Tool t) {
    tool_ = t;
    points_.clear();
    refSet_ = false;
    if (t == Tool::Select) names_.clear();
    status_->setText(prompt());
    if (isSchematic() && options_->has(nameOf(t))) options_->show(nameOf(t));
    else options_->hide();
    redraw();
}

QString ViewEditor::nameOf(Tool t) {
    static const char* names[] = {"select", "move", "instance", "wire", "label", "pin", "line", "rect", "polygon", "ellipse", "text", "copy", "paste", "mark_net"};
    return names[(int)t];
}

void ViewEditor::moveSelection(QPointF d) {
    if (d.isNull()) return;
    call("objects_move", {{"objects", chosen()}, {"dx", d.x()}, {"dy", d.y()}, {"wires", isSchematic() && options_->value("move", "wires") == "follow"}});
}

QString ViewEditor::prompt() const {
    switch (tool_) {
        case Tool::Select: return "Select: click, Shift-click to add, drag a box; drag a selected object to move it";
        case Tool::Move: return refSet_ ? "Move: point at where it goes" : "Move: point at the reference point";
        case Tool::Copy: return refSet_ ? "Copy: point at where it goes" : "Copy: point at the reference point";
        case Tool::Paste: return "Paste (" + orient_ + "): point at where it goes (Edit > Rotate and Flip turn it)";
        case Tool::Instance: return "Instance " + masterLib_ + "/" + masterCell_ + " (" + orient_ + "): point at where to place it (R rotates)";
        case Tool::Wire: return points_.empty() ? "Wire: point at the first point" : "Wire: next point (ends on a pin or wire; double-click or Esc ends)";
        case Tool::Label: return "Wire name " + names_.value(0) + ": point at the wire";
        case Tool::Pin: return "Pin " + names_.value(0) + " (" + direction_ + "): point at where to place it";
        case Tool::Line: return points_.empty() ? "Line: point at the first point" : "Line: next point (double-click or Esc ends)";
        case Tool::Polygon: return points_.empty() ? "Polygon: point at the first point" : "Polygon: next point (double-click closes)";
        case Tool::Rect: return points_.empty() ? "Rectangle: point at the first corner" : "Rectangle: point at the opposite corner";
        case Tool::Ellipse: return points_.empty() ? "Ellipse: point at a corner of its box" : "Ellipse: point at the opposite corner";
        case Tool::Text: return "Label \"" + names_.value(0) + "\": point at where to place it";
        case Tool::MarkNet: return "Mark Net: click a wire, and another. Esc ends.";
    }
    return {};
}

QString ViewEditor::status() const { return status_->text(); }

void ViewEditor::escape() {
    if (tool_ == Tool::Wire || tool_ == Tool::Line || tool_ == Tool::Polygon) finishPath();
    setTool(Tool::Select);
}

void ViewEditor::startInstance(const QString& lib, const QString& cell, const QString& view) {
    masterLib_ = lib, masterCell_ = cell, masterView_ = view;
    orient_ = "R0";  // not as the last part was turned
    setTool(Tool::Instance);
}
void ViewEditor::startWire() { setTool(Tool::Wire); }
void ViewEditor::startLabel(const QString& names) {
    setTool(Tool::Select);
    names_ = names.split(' ', Qt::SkipEmptyParts);
    if (!names_.isEmpty()) setTool(Tool::Label);
}
void ViewEditor::startPin(const QString& names, const QString& direction) {
    setTool(Tool::Select);
    names_ = names.split(' ', Qt::SkipEmptyParts);
    direction_ = direction;
    if (!names_.isEmpty()) setTool(Tool::Pin);
}
void ViewEditor::startShape(Tool kind) { setTool(kind); }
void ViewEditor::startText(const QString& text) {
    setTool(Tool::Select);
    names_ = QStringList{text};
    setTool(Tool::Text);
}
void ViewEditor::startMove() {
    if (selection_.empty()) {
        status_->setText("Move: select what to move first");
        return;
    }
    setTool(Tool::Move);
}

void ViewEditor::startCopy() {
    if (selection_.empty()) {
        status_->setText("Copy: select what to copy first");
        return;
    }
    setTool(Tool::Copy);
}

void ViewEditor::askStubs() {
    QJsonArray names;
    for (const auto& [kind, key] : selection_) if (kind == "instance") names.append(key);
    if (names.isEmpty()) return status_->setText("Wire Stubs: select the instances first");
    QDialog d(this);
    d.setWindowTitle("Wire Stubs");
    auto* form = new QFormLayout(&d);
    const auto field = [&](const QString& title, const QString& value) {
        auto* line = new QLineEdit(value, &d);
        line->setAccessibleName(title);
        form->addRow(title, line);
        return line;
    };
    QLineEdit *prefix = field("Prefix", ""), *suffix = field("Suffix", ""), *length = field("Length", QString::number(4 * sch::kGrid));
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &d);
    form->addRow(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &d, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    const int answer = d.exec();
    canvas_->setFocus();  // the keys go on to the drawing
    if (answer != QDialog::Accepted) return;
    bool whole = false;
    const int n = length->text().toInt(&whole);
    if (!whole) return status_->setText("✗ Wire Stubs: the length is a whole number of database units");
    const cmd::Result r = call("instance_stubs", {{"instances", names}, {"length", n}, {"prefix", prefix->text().trimmed()}, {"suffix", suffix->text().trimmed()}});
    if (r.ok) status_->setText(QString("%1 stub(s), their nets named").arg(r.value.toArray().size()));
}

void ViewEditor::turn(const QString& by) {
    if (tool_ == Tool::Instance || tool_ == Tool::Paste) {
        orient_ = QString::fromStdString(sch::turned(orient_.toStdString(), by.toStdString()));
        status_->setText(prompt());
        redraw();
        return;
    }
    if (selection_.empty()) {
        status_->setText("Rotate and Flip: select something first");
        return;
    }
    QRectF box;
    QPointF about;
    for (const auto& [kind, key] : selection_) {
        const QRectF b = scene_.items()[scene_.find(kind, key)].box.adjusted(-1, -1, 1, 1);
        box = box.isNull() ? b : box.united(b);
        if (kind == "instance")
            for (const auto& i : scene_.view()["instances"].toArray())
                if (i.toObject()["name"] == key) about = {i.toObject()["at"].toArray()[0].toDouble(), i.toObject()["at"].toArray()[1].toDouble()};
    }
    if (selection_.size() > 1 || selection_.begin()->first != "instance") about = snap(box.center());
    call("objects_turn", {{"objects", chosen()}, {"orient", by}, {"x", about.x()}, {"y", about.y()}});
}

// The next wire point, routed: across, then up or down
void ViewEditor::addRouted(QPointF p) {
    auto add = [this](QPointF q) {
        if (!points_.empty() && points_.back() == q) return;
        const size_t n = points_.size();
        if (n >= 2) {  // straight on: extend the last segment instead of adding a corner
            const QPointF a = points_[n - 2], b = points_[n - 1];
            if ((a.x() == b.x() && b.x() == q.x()) || (a.y() == b.y() && b.y() == q.y())) {
                points_.back() = q;
                return;
            }
        }
        points_.push_back(q);
    };
    if (points_.empty()) return add(p);
    const QPointF last = points_.back();
    if (options_->value("wire", "angle") != "any" && last.x() != p.x() && last.y() != p.y()) add({p.x(), last.y()});
    add(p);
}

void ViewEditor::finishPath() {
    const std::vector<QPointF> pts = std::move(points_);
    points_.clear();
    QJsonArray a;
    for (const QPointF p : pts) a.append(xy(p));
    if (tool_ == Tool::Wire && pts.size() >= 2) call("wire_add", {{"points", a}});
    else if (tool_ == Tool::Line && pts.size() >= 2) call("shape_add", {{"kind", "line"}, {"points", a}});
    else if (tool_ == Tool::Polygon && pts.size() >= 3) call("shape_add", {{"kind", "polygon"}, {"points", a}});
    status_->setText(prompt());
}

void ViewEditor::press(QPointF world, Qt::KeyboardModifiers modifiers) {
    const QPointF p = snap(world);
    cursor_ = world;
    switch (tool_) {
        case Tool::Select: {
            pressing_ = true, dragged_ = false, pressAt_ = world;
            clicked_.reset();
            const int k = scene_.hit(world, tolerance());
            boxing_ = k < 0;
            if (k < 0) {
                if (!(modifiers & Qt::ShiftModifier)) selection_.clear();
            } else {
                const std::pair<QString, QString> key{scene_.items()[k].kind, scene_.items()[k].key};
                if (modifiers & Qt::ShiftModifier) {
                    if (!selection_.erase(key)) selection_.insert(key);
                } else if (!selection_.count(key)) {
                    selection_ = {key};
                } else {
                    clicked_ = key;  // one of several: a drag moves them all, a click chooses this one
                }
            }
            break;
        }
        case Tool::Move:
        case Tool::Copy:
            if (!refSet_) {
                ref_ = p, refSet_ = true;
                status_->setText(prompt());
            } else {
                const QPointF d = p - ref_;
                const bool moves = tool_ == Tool::Move;
                const int copies = options_->value("copy", "copies").toInt();
                setTool(Tool::Select);
                if (d.isNull()) break;
                if (moves) {
                    moveSelection(d);
                    break;
                }
                const cmd::Result r = call("objects_copy", {{"objects", chosen()}, {"dx", d.x()}, {"dy", d.y()}, {"copies", isSchematic() ? copies : 1}});
                if (r.ok) choose(r.value.toArray());
            }
            break;
        case Tool::Paste: {
            const QPointF d = p - ref_;
            const cmd::Result r = call("objects_add", {{"content", carried_.view()}, {"dx", d.x()}, {"dy", d.y()}, {"orient", orient_}, {"x", ref_.x()}, {"y", ref_.y()}});
            if (!r.ok) break;  // still on the cursor, the reason in the status
            setTool(Tool::Select);
            choose(r.value.toArray());
            break;
        }
        case Tool::Instance:
            call("instance_add", {{"master_library", masterLib_}, {"master_cell", masterCell_}, {"master_view", masterView_},
                                  {"x", p.x()}, {"y", p.y()}, {"orient", orient_}});
            break;
        case Tool::Wire: {
            const bool first = points_.empty();
            addRouted(p);
            if (!first && points_.size() >= 2 && scene_.connects(p)) finishPath();  // ended on a pin or a wire
            status_->setText(prompt());
            break;
        }
        case Tool::Line:
        case Tool::Polygon:
            if (points_.empty() || points_.back() != p) points_.push_back(p);
            status_->setText(prompt());
            break;
        case Tool::Rect:
        case Tool::Ellipse:
            if (points_.empty()) {
                points_.push_back(p);
            } else if (p.x() != points_[0].x() && p.y() != points_[0].y()) {
                const QJsonArray a{xy(points_[0]), xy(p)};
                points_.clear();
                call("shape_add", {{"kind", tool_ == Tool::Rect ? "rect" : "ellipse"}, {"points", a}});
            }
            status_->setText(prompt());
            break;
        case Tool::MarkNet: {
            const int k = scene_.hit(world, tolerance());
            const QString net = k < 0 ? QString() : netOf(scene_.items()[k].kind, scene_.items()[k].key);
            const QString why = markNet(net);
            status_->setText(why.isEmpty() ? "Marked " + net + ": click another, Esc ends" : "✗ " + why);
            break;
        }
        case Tool::Label:
        case Tool::Pin:
        case Tool::Text: {
            const QString name = names_.value(0);
            const cmd::Result r = tool_ == Tool::Label ? call("label_add", {{"name", name}, {"x", p.x()}, {"y", p.y()}})
                                  : tool_ == Tool::Pin ? call("pin_add", {{"name", name}, {"direction", direction_}, {"x", p.x()}, {"y", p.y()}})
                                                       : call("shape_add", {{"kind", "label"}, {"layer", "annotate"}, {"points", QJsonArray{xy(p)}}, {"text", name}});
            if (r.ok) names_.removeFirst();
            if (names_.isEmpty()) setTool(Tool::Select);
            else status_->setText(prompt());
            break;
        }
    }
    redraw();
}

void ViewEditor::moveTo(QPointF world) {
    cursor_ = world;
    if (pressing_ && QLineF(world, pressAt_).length() > 4 * canvas_->scale()) dragged_ = true;
    const QPointF s = snap(world);
    status_->setText(prompt() + QString("    x %1  y %2").arg(s.x()).arg(s.y()));
    redraw();
}

void ViewEditor::release(QPointF world) {
    if (tool_ != Tool::Select || !pressing_) return;
    pressing_ = false;
    if (dragged_ && boxing_) {
        for (int k : scene_.within(QRectF(pressAt_, world))) selection_.insert({scene_.items()[k].kind, scene_.items()[k].key});
    } else if (dragged_ && !selection_.empty()) {
        moveSelection(snap(world) - snap(pressAt_));
    } else if (!dragged_ && clicked_) {
        selection_ = {*clicked_};
    }
    dragged_ = boxing_ = false;
    redraw();
}

void ViewEditor::doubleClick(QPointF world) {
    press(world);  // the second click of the pair arrives as the double-click; to other tools it is just a click
    if (tool_ != Tool::Wire && tool_ != Tool::Line && tool_ != Tool::Polygon) return;
    if (points_.size() == 1) return;  // a first point, soon after a click that did something else
    finishPath();
    redraw();
}

void ViewEditor::deleteSelection() {
    if (selection_.empty()) return;
    const QJsonArray objs = chosen();
    selection_.clear();
    call("objects_delete", {{"objects", objs}});
    redraw();
}

bool ViewEditor::undo() { return session_.call("edit_undo", {{"library", lib_}}).ok; }
bool ViewEditor::redo() { return session_.call("edit_redo", {{"library", lib_}}).ok; }

// Transistors matched that cannot be drawn so as they are: said at once, with the sizes that would do as a button
void ViewEditor::notYet(const QJsonObject& constraint) {
    const QString problem = constraint["problem"].toString();
    if (problem.isEmpty()) return;
    status_->setText("Matched, but a layout cannot draw it yet: " + problem);
    if (!constraint.contains("fix")) return;
    QMessageBox ask(QMessageBox::Information, "Matched, not drawable yet", "They are matched. A layout cannot draw them so as they are:\n\n" + problem, QMessageBox::NoButton, this);
    ask.setInformativeText("It could be drawn with " + constraint["offer"].toString() + ". Left as they are, Check goes on saying it.");
    QPushButton* set = ask.addButton("Set " + constraint["offer"].toString(), QMessageBox::AcceptRole);
    set->setProperty("api", "instances_set_params");
    ask.addButton("Leave as They Are", QMessageBox::RejectRole)->setProperty("api", "instances_set_params");
    ask.exec();
    if (ask.clickedButton() != set) return;
    const cmd::Result r = call("instances_set_params", {{"changes", constraint["fix"]}});
    status_->setText(r.ok ? "Matched, with " + constraint["offer"].toString() : "✗ " + r.error);
}

QJsonObject ViewEditor::check() {
    const cmd::Result r = call("schematic_check", {});
    const QJsonObject o = r.value.toObject();
    if (r.ok)
        status_->setText(QString("Check: %1 error(s), %2 warning(s)").arg(o["errors"].toArray().size()).arg(o["warnings"].toArray().size()));
    return o;
}

bool ViewEditor::generateSymbol() {
    const cmd::Result r = session_.call("symbol_generate", {{"library", lib_}, {"cell", cell_}, {"from", view_}});
    if (!r.ok) {
        status_->setText("✗ " + r.error);
        return false;
    }
    return session_.call("editor_open", {{"library", lib_}, {"cell", cell_}, {"view", r.value.toString()}}).ok;
}

static QStringList netsOf(const QString& wire) {  // a bus's bits; a name that cannot be read is an error of the check's
    QStringList out;
    if (!wire.isEmpty()) try {
        for (const auto& b : sch::bits(wire.toStdString())) out << QString::fromStdString(b);
    } catch (const std::exception&) {}
    return out;
}

int ViewEditor::selectNet(const QString& net) {
    const QJsonObject k = check();
    selection_.clear();
    for (const char* kind : {"wire", "label"}) {
        const QJsonObject nets = k[QString(kind) + "s"].toObject();
        for (auto it = nets.begin(); it != nets.end(); ++it)
            for (QStringList mine = netsOf(it.value().toString()) << it.value().toString(); const QString& n : mine)
                if (n.compare(net, Qt::CaseInsensitive) == 0) selection_.insert({kind, it.key()});  // as SPICE, and LVS, name nets
    }
    redraw();
    return (int)selection_.size();
}

bool ViewEditor::selectInstance(const QString& name) {
    selection_.clear();
    for (const auto& i : scene_.view()["instances"].toArray())
        if (const QString n = i.toObject()["name"].toString(); n.compare(name, Qt::CaseInsensitive) == 0 || netsOf(n).contains(name, Qt::CaseInsensitive)) selection_.insert({"instance", i.toObject()["name"].toString()});  // as LVS names devices
    redraw();
    return !selection_.empty();
}

QStringList ViewEditor::plotSelectedNets() {
    const QJsonObject k = check();
    QStringList nets;
    for (const auto& [kind, key] : selection_)
        if (kind == "wire" || kind == "label")
            for (const QString& n : netsOf(k[kind + "s"].toObject()[key].toString())) if (!nets.contains(n)) nets << n;
    if (nets.isEmpty()) status_->setText("Plot Net: select a wire or a net label");
    for (const QString& n : nets) {
        const cmd::Result r = session_.call("waveform_probe", {{"library", lib_}, {"cell", cell_}, {"view", view_}, {"net", n}});
        session_.call("cross_probe", {{"library", lib_}, {"cell", cell_}, {"net", n}, {"open", false}});
        status_->setText(r.ok ? "Plotted " + r.value.toString() : "✗ " + r.error);
    }
    return nets;
}

bool ViewEditor::crossProbeSelection() {
    const QJsonObject k = check();
    for (const auto& [kind, key] : selection_) {
        if (kind == "wire" || kind == "label") {
            const QStringList nets = netsOf(k[kind + "s"].toObject()[key].toString());
            if (!nets.isEmpty()) {
                const cmd::Result r = session_.call("cross_probe", {{"library", lib_}, {"cell", cell_}, {"net", nets.front()}, {"open", false}});
                status_->setText(r.ok ? "Cross-probed net " + nets.front() : "✗ " + r.error);
                return r.ok;
            }
        } else if (kind == "instance") {
            const cmd::Result r = session_.call("cross_probe", {{"library", lib_}, {"cell", cell_}, {"instance", key}, {"open", false}});
            status_->setText(r.ok ? "Cross-probed instance " + key : "✗ " + r.error);
            return r.ok;
        }
    }
    status_->setText("Cross-Probe: select a wire, net label, or instance first");
    return false;
}

bool ViewEditor::descend() {
    if (selection_.size() != 1 || selection_.begin()->first != "instance") {
        status_->setText("Descend: select one instance");
        return false;
    }
    for (const auto& i : scene_.view()["instances"].toArray()) {
        if (i.toObject()["name"] != selection_.begin()->second) continue;
        const QStringList m = i.toObject()["master"].toString().split('/');
        QString view = m.value(2);
        for (const auto& v : session_.call("view_list", {{"library", m.value(0)}, {"cell", m.value(1)}}).value.toArray())
            if (v.toObject()["type"] == "schematic") { view = v.toObject()["view"].toString(); break; }
        const cmd::Result r = session_.call("editor_open", {{"library", m.value(0)}, {"cell", m.value(1)}, {"view", view}});
        const QString into = m.value(0) + "/" + m.value(1) + "/" + view;
        if (r.ok) {
            session_.cameFrom[into] = {{"library", lib_}, {"cell", cell_}, {"view", view_}};
            session_.cameBy[into] = i.toObject()["name"].toString();
            if (!session_.netMarks.empty()) emit session_.changed();  // a window open already lights them
        } else {
            status_->setText("✗ " + r.error);
        }
        return r.ok;
    }
    return false;
}

bool ViewEditor::goBack() {
    const auto from = session_.cameFrom.find(lib_ + "/" + cell_ + "/" + view_);
    if (from == session_.cameFrom.end()) {
        status_->setText("Return: this cell was opened by itself, not descended into");
        return false;
    }
    const cmd::Result r = session_.call("editor_open", from->second);
    if (!r.ok) status_->setText("✗ " + r.error);
    return r.ok;
}

QString ViewEditor::showOperatingPoint(bool shown, const QString& time, const QString& run) {
    QString said = "Operating point hidden";
    const auto under = [this](const QString& name) -> QPointF {
        const int k = scene_.find("instance", name);
        if (k < 0) return {};
        const Item& it = scene_.items()[(size_t)k];
        QRectF beside;
        for (const Text& t : it.geometry.texts) beside = beside.isNull() ? textBox(t) : beside.united(textBox(t));
        return beside.isNull() ? QPointF(it.box.right(), it.box.center().y()) : QPointF(beside.left(), beside.top() - 5);  // y grows upwards
    };
    op_ = shown ? operatingPointNotes(session_, {{"library", lib_}, {"cell", cell_}, {"view", view_}}, time, run, said, under) : std::vector<Text>();
    opFor_ = scene_.view();
    status_->setText(said);
    redraw();
    return said;
}

void ViewEditor::setKindVisible(const QString& kind, bool visible) {
    if (visible) hiddenKinds_.erase(kind);
    else hiddenKinds_.insert(kind);
    redraw();
}

void ViewEditor::redraw() {
    Display d;
    std::set<int> sel;
    for (const auto& [kind, key] : selection_) if (const int k = scene_.find(kind, key); k >= 0) sel.insert(k);
    scene_.draw(d, sel, hiddenKinds_);
    for (const auto& [object, hue] : lit_)  // over what is drawn, thicker: two more lines beside each
        if (const int k = scene_.find(object.first, object.second); k >= 0 && !sel.count(k)) {
            const Role role = Role((int)Role::Mark0 + hue);
            for (const auto& s : scene_.items()[k].geometry.segs) {
                const QPointF along = s.b - s.a;
                const QPointF aside = std::abs(along.x()) >= std::abs(along.y()) ? QPointF(0, 3) : QPointF(3, 0);
                for (const QPointF off : {QPointF(), aside, -aside}) d.segs.push_back({s.a + off, s.b + off, role});
            }
            for (auto t : scene_.items()[k].geometry.texts) t.role = role, d.texts.push_back(t);
        }
    auto preview = [&](const Display& g, QPointF offset) {
        for (auto s : g.segs) d.segs.push_back({s.a + offset, s.b + offset, Role::Preview});
        for (auto t : g.texts) d.texts.push_back({t.at + offset, t.text, t.justify, Role::Preview});
    };
    const QPointF c = snap(cursor_);
    auto path = [&](std::vector<QPointF> pts) {
        for (size_t k = 1; k < pts.size(); ++k) d.segs.push_back({pts[k - 1], pts[k], Role::Preview});
    };
    switch (tool_) {
        case Tool::Select:
            if (pressing_ && dragged_ && boxing_) {
                const QPointF a = pressAt_, b = cursor_;
                path({a, {b.x(), a.y()}, b, {a.x(), b.y()}, a});
            } else if (pressing_ && dragged_) {
                for (int k : sel) preview(scene_.items()[k].geometry, c - snap(pressAt_));
            }
            break;
        case Tool::Move:
        case Tool::Copy:
            if (refSet_) for (int k : sel) preview(scene_.items()[k].geometry, c - ref_);
            break;
        case Tool::Paste: {
            const auto at = [&](QPointF p) { return turnedPoint(orient_, p - ref_) + c; };
            for (const Item& it : carried_.items()) {
                for (const auto& s : it.geometry.segs) d.segs.push_back({at(s.a), at(s.b), Role::Preview});
                for (const auto& x : it.geometry.texts) d.texts.push_back({at(x.at), x.text, QString::fromStdString(sch::justified(x.justify.toStdString(), orient_.toStdString())), Role::Preview});
            }
            break;
        }
        case Tool::Instance:
            preview(scene_.placed(session_, masterLib_, masterCell_, masterView_, c, orient_, "").geometry, {});
            break;
        case Tool::Wire:
            if (!points_.empty()) {
                std::vector<QPointF> pts = points_;
                if (options_->value("wire", "angle") != "any" && pts.back().x() != c.x() && pts.back().y() != c.y()) pts.push_back({c.x(), pts.back().y()});
                pts.push_back(c);
                path(pts);
            }
            break;
        case Tool::Line:
        case Tool::Polygon:
            if (!points_.empty()) {
                std::vector<QPointF> pts = points_;
                pts.push_back(c);
                if (tool_ == Tool::Polygon && pts.size() > 2) pts.push_back(pts.front());
                path(pts);
            }
            break;
        case Tool::Rect:
        case Tool::Ellipse:
            if (!points_.empty()) {
                const QPointF a = points_[0];
                path({a, {c.x(), a.y()}, c, {a.x(), c.y()}, a});
            }
            break;
        case Tool::Label:
        case Tool::Pin:
        case Tool::Text:
            d.texts.push_back({c, names_.value(0), "lowerLeft", Role::Preview});
            break;
        case Tool::MarkNet:
            break;
    }
    if (opFor_ == scene_.view()) d.texts.insert(d.texts.end(), op_.begin(), op_.end());  // not over a drawing that has changed since
    else op_.clear();
    canvas_->setDisplay(std::move(d));
    refreshPanel();
    if (devices_ && !devices_->isHidden()) {
        QStringList names;
        for (const auto& [kind, key] : selection_) if (kind == "instance") names << key;
        QStringList there = devices_->selected();
        there.sort(), names.sort();
        if (there != names) devices_->select(names);
    }
}

}  // namespace app
