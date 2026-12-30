#include "app/run_dock.h"

#include "app/ciw.h"
#include "app/clock_graph.h"
#include "app/clock_lcm_view.h"
#include "app/empty_hint.h"
#include "app/layout_viewer.h"
#include "app/path_categories.h"
#include "app/shell.h"
#include "app/theme.h"
#include "app/ui_commands.h"
#include "cmd/registry.h"

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QSplitter>
#include <QTabWidget>
#include <QTableWidget>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <cmath>
#include <map>
#include <stdexcept>

namespace app {

// ---- The clock's arrivals

ClockPlot::ClockPlot(QWidget* parent) : QWidget(parent) {
    setAccessibleName("Clock arrivals");
    setToolTip("When the clock reaches each node, against the cells it has passed. Click one.");
    setMinimumHeight(130);
}

void ClockPlot::setNodes(const QJsonArray& nodes) {
    nodes_ = nodes;
    chosen_ = -1;
    update();
}

void ClockPlot::choose(int node) {
    chosen_ = node;
    update();
}

// The root on the left; each cell passed a step right; a leaf one step past the last
QPointF ClockPlot::place(int node) const {
    int deepest = 1;
    double latest = 1e-9;
    for (const auto& v : nodes_) deepest = std::max(deepest, v.toObject()["depth"].toInt() + 1), latest = std::max(latest, v.toObject()["arrival_ns"].toDouble());
    const QJsonObject n = nodes_[node].toObject();
    const int column = n["kind"] == "root" ? 0 : n["depth"].toInt() + 1;
    return {40 + (width() - 52.0) * column / deepest, height() - 20 - (height() - 32.0) * n["arrival_ns"].toDouble() / latest};
}

void ClockPlot::paintEvent(QPaintEvent*) {
    const Theme& t = Theme::current();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(rect(), t.field);
    if (nodes_.isEmpty()) return;
    double latest = 0;
    for (int k = 0; k < nodes_.size(); ++k) {
        const QJsonObject n = nodes_[k].toObject();
        latest = std::max(latest, n["arrival_ns"].toDouble());
        if (const int up = n["parent"].toInt(); up >= 0) p.setPen(QPen(t.muted, 1)), p.drawLine(place(up), place(k));
    }
    for (int k = 0; k < nodes_.size(); ++k) {
        const bool leaf = nodes_[k].toObject()["kind"] == "leaf";
        p.setPen(Qt::NoPen);
        p.setBrush(k == chosen_ ? t.via : leaf ? t.pass : t.ink);
        const double r = k == chosen_ ? 5 : leaf ? 2 : 3.5;
        if (leaf) p.drawEllipse(place(k), r, r);
        else p.drawRect(QRectF(place(k) - QPointF(r, r), QSizeF(2 * r, 2 * r)));
    }
    QFont f = font();
    f.setPixelSize(10);
    p.setFont(f);
    p.setPen(t.muted);
    p.drawText(QRect(2, 2, 80, 12), Qt::AlignLeft, QString::number(latest, 'g', 3) + " ns");
    p.drawText(QRect(2, height() - 14, width() - 4, 12), Qt::AlignRight, "cells from the root");
}

void ClockPlot::mousePressEvent(QMouseEvent* e) {
    int best = -1;
    double nearest = 12;
    for (int k = 0; k < nodes_.size(); ++k)
        if (const double d = QLineF(place(k), e->position()).length(); d < nearest) nearest = d, best = k;
    if (best >= 0) emit nodeChosen(best);
}

// ---- The dock

namespace {

constexpr int kKind = Qt::UserRole, kName = Qt::UserRole + 1;

QString number(const QJsonValue& v, const QString& unit, int digits = 4) { return v.isDouble() ? QString::number(v.toDouble(), 'g', digits) + " " + unit : QString("not known"); }
QString slack(const QJsonValue& v) { return v.isDouble() ? QString::number(v.toDouble(), 'f', 3) + " ns" : QString("no constraint through it"); }

QPushButton* button(const QString& text, const char* api, QLayout* into) {
    auto* b = new QPushButton(text);
    b->setProperty("api", api);
    b->setAutoDefault(false);
    into->addWidget(b);
    return b;
}

QTreeWidget* tree(const QStringList& headings, const char* name) {
    auto* t = new QTreeWidget;
    t->setHeaderLabels(headings);
    t->setAccessibleName(name);
    t->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    return t;
}

}  // namespace

cmd::Result RunDock::call(const char* command, QJsonObject args) {
    args["run"] = run_;
    cmd::Result r = session_.call(command, args);
    status_->setText(r.ok ? QString() : r.error);
    status_->setVisible(!r.ok);
    return r;
}

RunDock::RunDock(Session& session, LayoutViewer* viewer, const QString& run) : QDockWidget("Run " + run, viewer), session_(session), viewer_(viewer), run_(run) {
    setObjectName("rundock");
    setFeatures(QDockWidget::DockWidgetMovable | QDockWidget::DockWidgetClosable);
    auto* body = new QWidget;
    auto* all = new QVBoxLayout(body);
    all->setContentsMargins(4, 4, 4, 4);
    tabs_ = new QTabWidget;
    tabs_->setUsesScrollButtons(true);
    tabs_->setStyleSheet("QTabBar::tab { padding: 4px 7px; }");
    status_ = new QLabel;
    status_->setWordWrap(true);
    status_->hide();
    all->addWidget(tabs_);
    all->addWidget(status_);
    setWidget(body);
    setMinimumWidth(340);
    const auto page = [this](const QString& title) {
        auto* w = new QWidget;
        auto* v = new QVBoxLayout(w);
        v->setContentsMargins(2, 4, 2, 2);
        tabs_->addTab(w, title);
        return v;
    };

    {  // the inspector
        auto* v = page("Inspect");
        auto* searchRow = new QHBoxLayout;
        find_ = new QLineEdit;
        find_->setPlaceholderText("Name (* or ?)");
        find_->setAccessibleName("Find object");
        searchRow->addWidget(find_, 1);
        auto* go = button("Find", "layout_view_inspect", searchRow);
        v->addLayout(searchRow);
        auto* filterRow = new QHBoxLayout;
        auto* back = button("Back", "layout_view_inspect", filterRow);
        kind_ = new QComboBox;
        kind_->addItems({"anything", "instance", "net", "pin", "port"});
        kind_->setAccessibleName("Kind of object");
        filterRow->addWidget(kind_, 1);
        filterRow->addStretch(1);
        v->addLayout(filterRow);
        matches_ = tree({"Matches"}, "Matches");
        matches_->setRootIsDecorated(false);
        matches_->setMaximumHeight(110);
        matches_->hide();
        v->addWidget(matches_);
        facts_ = tree({"What", "Value"}, "Facts");
        new EmptyHint(facts_, "Click a cell or wire, or type a name above.");
        v->addWidget(facts_, 1);
        const auto search = [this] {
            QJsonObject q{{"name", find_->text()}};
            if (kind_->currentIndex()) q["kind"] = kind_->currentText();
            if (!find_->text().isEmpty()) inspect(q);
        };
        connect(go, &QPushButton::clicked, this, search);
        connect(find_, &QLineEdit::returnPressed, this, search);
        const auto follow = [this](QTreeWidgetItem* item, int column) {
            const QString k = item->data(column, kKind).toString(), name = item->data(column, kName).toString();
            if (k == "module") modules(&name);
            else if (!k.isEmpty()) inspect({{"name", name}, {"kind", k}});
        };
        connect(facts_, &QTreeWidget::itemClicked, this, follow);
        connect(facts_, &QTreeWidget::itemActivated, this, follow);
        connect(matches_, &QTreeWidget::itemClicked, this, follow);
        connect(matches_, &QTreeWidget::itemActivated, this, follow);
        connect(back, &QPushButton::clicked, this, [this] {
            if (history_.size() < 2) return;
            history_.removeLast();
            const QJsonObject before = history_.takeLast();
            inspect({{"name", before["name"]}, {"kind", before["kind"]}});
        });
    }
    {  // the modules
        auto* v = page("Modules");
        modules_ = tree({"Module", "Cells", "Area um2", "Power uW"}, "Modules");
        modules_->setToolTip("The design's modules, with their cells, area and power. A module chosen is lit on the layout.");
        v->addWidget(modules_);
        connect(modules_, &QTreeWidget::itemSelectionChanged, this, [this] {
            if (quiet_ || modules_->selectedItems().isEmpty()) return;
            const QString path = modules_->selectedItems().first()->data(0, kName).toString();
            modules(&path);
        });
    }
    {  // the maps
        auto* v = page("Maps");
        auto* form = new QFormLayout;
        map_ = new QComboBox;
        map_->setAccessibleName("Map of");
        for (const auto& [title, kind] : {std::pair{"Placement density", "density"}, {"Pre-route congestion (RUDY)", "rudy"}, {"Routing congestion (global route)", "congestion"}, {"Routed wires", "wires"}, {"Power density", "power"}, {"Pin density", "pins"}, {"Voltage drop", "drop"}})
            map_->addItem(title, kind);
        layers_ = new QComboBox;
        layers_->setAccessibleName("Layers");
        layers_->addItems({"all layers", "horizontal", "vertical"});
        tile_ = new QDoubleSpinBox;
        tile_->setRange(0, 1000);
        tile_->setSpecialValueText("the router's cell");
        tile_->setSuffix(" um");
        tile_->setAccessibleName("Tile");
        form->addRow("Map of", map_);
        form->addRow("Layers", layers_);
        form->addRow("Tile", tile_);
        v->addLayout(form);
        auto* row = new QHBoxLayout;
        auto* show = button("Show Map", "layout_view_heat", row);
        auto* clear = button("Clear Map", "layout_view_heat", row);
        v->addLayout(row);
        mapSaid_ = new QLabel;
        mapSaid_->setWordWrap(true);
        v->addWidget(mapSaid_);
        mapOverlayModel_ = new MapOverlayModel(this);
        mapLegend_ = new MapLegendWidget(mapOverlayModel_, body);
        v->addWidget(mapLegend_);
        viewer_->setMapOverlayModel(mapOverlayModel_);
        v->addStretch(1);
        const auto enable = [this] {
            const QString kind = map_->currentData().toString();
            layers_->setEnabled(kind == "congestion" || kind == "wires" || kind == "rudy");
            tile_->setEnabled(kind != "congestion" && kind != "drop");
        };
        connect(map_, &QComboBox::currentIndexChanged, this, enable);
        enable();
        connect(show, &QPushButton::clicked, this, [this] {
            QJsonObject q{{"kind", map_->currentData().toString()}};
            if (layers_->isEnabled() && layers_->currentIndex())
                q[layers_->currentText() == "horizontal" || layers_->currentText() == "vertical" ? "direction" : "layer"] = layers_->currentText();
            if (tile_->isEnabled() && tile_->value() > 0) q["tile_um"] = tile_->value();
            heat(q);
        });
        connect(clear, &QPushButton::clicked, this, [this] { heat({{"kind", "none"}}); });
    }
    {  // the slacks
        auto* v = page("Timing");
        auto* row = new QHBoxLayout;
        check_ = new QComboBox;
        check_->addItems({"setup", "hold"});
        check_->setAccessibleName("Check");
        group_ = new QComboBox;
        group_->setAccessibleName("Path group");
        capture_ = new QComboBox;
        capture_->setAccessibleName("Clock");
        group_->addItem("all groups");
        capture_->addItem("all clocks");
        row->addWidget(check_);
        row->addWidget(group_, 1);
        row->addWidget(capture_, 1);
        auto* catBtn = new QPushButton("Categories…");
        catBtn->setProperty("api", "ui_path_categories");
        connect(catBtn, &QPushButton::clicked, this, [this] {
            session_.call("ui_path_categories", {});
        });
        row->addWidget(catBtn);
        v->addLayout(row);
        histogram_ = new SlackHistogram;
        v->addWidget(histogram_);
        slackSaid_ = new QLabel("The paths of the bar chosen are listed below; a path chosen is drawn on the layout.");
        slackSaid_->setWordWrap(true);
        v->addWidget(slackSaid_);
        auto* split = new QSplitter(Qt::Vertical);
        paths_ = new QTableWidget(0, 3);
        paths_->setAccessibleName("Paths");
        paths_->setHorizontalHeaderLabels({"Slack ns", "Endpoint", "Startpoint"});
        paths_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
        paths_->verticalHeader()->hide();
        paths_->setEditTriggers(QAbstractItemView::NoEditTriggers);
        paths_->setSelectionBehavior(QAbstractItemView::SelectRows);
        paths_->setSelectionMode(QAbstractItemView::SingleSelection);
        pathInspector_ = new PathInspector(body);
        split->addWidget(paths_);
        split->addWidget(pathInspector_);
        split->setStretchFactor(0, 1);
        split->setStretchFactor(1, 2);
        v->addWidget(split, 1);
        const auto again = [this] {
            if (quiet_) return;
            QJsonObject q{{"check", check_->currentText()}};
            if (group_->currentIndex()) q["group"] = group_->currentText();
            if (capture_->currentIndex()) q["clock"] = capture_->currentText();
            slacks(q);
        };
        for (QComboBox* c : {check_, group_, capture_}) connect(c, &QComboBox::currentIndexChanged, this, again);
        connect(histogram_, &SlackHistogram::binEndpointsSelected, this, [this](int, const QStringList&, const QList<QRectF>& boxes) {
            if (quiet_) return;
            if (!boxes.isEmpty()) light(std::vector<QRectF>(boxes.begin(), boxes.end()));
            const QString g = histogram_->guidanceText();
            if (!g.isEmpty()) slackSaid_->setText(g);
        });
        connect(histogram_, &SlackHistogram::binChosen, this, [this](int k) {
            if (quiet_) return;
            if (!bins_.isEmpty() && k >= 0 && k < bins_.size()) {
                const QJsonObject b = bins_[k].toObject();
                QJsonObject q{{"check", check_->currentText()}, {"from_ns", b["from_ns"]}, {"to_ns", b["to_ns"]}};
                if (group_->currentIndex()) q["group"] = group_->currentText();
                if (capture_->currentIndex()) q["clock"] = capture_->currentText();
                slacks(q);
            }
        });
        connect(pathInspector_, &PathInspector::layoutHighlightRequested, this, [this](const QList<PathOverlaySeg>& segs) {
            const TimingPath* cur = pathInspector_->currentPath();
            const QString title = cur ? QString("%1 to %2, slack %3 ns").arg(cur->startpoint, cur->endpoint).arg(cur->slackNs, 0, 'f', 3) : QString();
            light({});
            viewer_->setPathOverlaySegments(segs, title);
        });
        connect(paths_, &QTableWidget::currentCellChanged, this, [this](int row) { if (!quiet_) drawPath(row); });
        connect(paths_, &QTableWidget::cellClicked, this, [this](int row) { drawPath(row); });
    }
    {  // the clock trees
        auto* v = page("Clock");
        clocks_ = new QComboBox;
        clocks_->setAccessibleName("Clock tree");
        auto* clkRow = new QHBoxLayout;
        clkRow->addWidget(clocks_, 1);
        auto* graphBtn = new QPushButton("Graph…");
        graphBtn->setProperty("api", "ui_clock_graph");
        auto* lcmBtn = new QPushButton("LCM Axis…");
        lcmBtn->setProperty("api", "ui_clock_lcm");
        connect(graphBtn, &QPushButton::clicked, this, [this] {
            const cmd::Result r = call("flow_clock_tree", {});
            if (r.ok) session_.call("ui_clock_graph", {{"flow_clock_tree", r.value.toObject()}});
            else session_.call("ui_clock_graph", {});
        });
        connect(lcmBtn, &QPushButton::clicked, this, [this] {
            session_.call("ui_clock_lcm", {});
        });
        clkRow->addWidget(graphBtn);
        clkRow->addWidget(lcmBtn);
        v->addLayout(clkRow);
        clockSaid_ = new QLabel("The clock's tree appears here: its delay by branch, its skew.");
        clockSaid_->setWordWrap(true);
        v->addWidget(clockSaid_);
        plot_ = new ClockPlot;
        v->addWidget(plot_);
        tree_ = tree({"Node", "Kind", "Arrives ns", "Leaves", "Latest - earliest ps"}, "Clock nodes");
        v->addWidget(tree_, 1);
        connect(clocks_, &QComboBox::currentTextChanged, this, [this](const QString& name) { if (!quiet_ && !name.isEmpty()) clock(name, {}); });
        connect(plot_, &ClockPlot::nodeChosen, this, [this](int k) { chooseNode(k); });
        connect(tree_, &QTreeWidget::itemSelectionChanged, this, [this] {
            if (!quiet_ && !tree_->selectedItems().isEmpty()) chooseNode(tree_->selectedItems().first()->data(0, kName).toInt());
        });
    }
    // a tab not yet read is read when first shown
    connect(tabs_, &QTabWidget::currentChanged, this, [this](int k) {
        if (quiet_) return;
        if (k == 1 && !modules_->topLevelItemCount()) modules(nullptr);
        else if (k == 3 && bins_.isEmpty()) slacks({});
        else if (k == 4 && nodes_.isEmpty()) clock({}, {});
    });
    connect(viewer_->canvas(), &LayoutCanvas::clicked, this, [this](QPointF world, bool) { clickedAt(world); });
}

QRectF RunDock::toWorld(const QRectF& um) const {
    const double k = 1.0 / viewer_->canvas()->micronsPerDbu;
    return {um.x() * k - viewer_->flat().originX, um.y() * k - viewer_->flat().originY, um.width() * k, um.height() * k};
}

void RunDock::light(const std::vector<QRectF>& um) {
    LayoutCanvas::Mark mark{Theme::current().via, {}};
    for (const QRectF& r : um) mark.boxes.push_back(toWorld(r));
    viewer_->canvas()->marks = {mark};
    viewer_->canvas()->refreshOverlay();
}

// A click on the layout: what is there, on the tab that is open
void RunDock::clickedAt(QPointF world) {
    if (!isVisible() || viewer_->tool() != LayoutViewer::Tool::Select) return;
    const double um = viewer_->canvas()->micronsPerDbu;
    const double x = (world.x() + viewer_->flat().originX) * um, y = (world.y() + viewer_->flat().originY) * um;
    const double within = std::max(0.15, 4 * um / viewer_->canvas()->scale());  // four pixels
    const int tab = tabs_->currentIndex();
    if (tab == 0) {
        inspect({{"at_um", QJsonArray{x, y}}, {"within_um", within}});
    } else if (tab == 2 && mapOverlayModel_ && !mapOverlayModel_->isEmpty()) {
        mapOverlayModel_->clickAt(x, y);
    } else if (tab == 1 || tab == 4) {
        const cmd::Result r = call("flow_inspect", {{"at_um", QJsonArray{x, y}}, {"kind", "instance"}});
        const QJsonObject o = r.value.toObject()["object"].toObject();
        if (o.isEmpty()) return;
        if (tab == 1) {
            const QString module = o["module"].toString();
            modules(&module);
        } else {
            for (int k = 0; k < nodes_.size(); ++k)
                if (nodes_[k].toObject()["name"] == o["name"]) return chooseNode(k);
        }
    }
}

void RunDock::showObject(const QJsonObject& o) {
    object_ = o;
    facts_->clear();
    if (o.isEmpty()) return light({});
    const QString kind = o["kind"].toString(), name = o["name"].toString();
    if (history_.isEmpty() || history_.last()["name"] != name || history_.last()["kind"] != kind) history_.append(o);
    const auto row = [&](const QString& what, const QString& value, QTreeWidgetItem* under = nullptr) {
        auto* item = under ? new QTreeWidgetItem(under) : new QTreeWidgetItem(facts_);
        item->setText(0, what), item->setText(1, value), item->setToolTip(1, value);
        return item;
    };
    // a name that leads on: underlined, in the colour of a link
    const auto link = [&](QTreeWidgetItem* item, int column, const QString& to, const QString& target) {
        item->setData(column, kKind, to), item->setData(column, kName, target);
        QFont f = item->font(column);
        f.setUnderline(true);
        item->setFont(column, f);
        item->setForeground(column, Theme::current().via);
    };
    const auto group = [&](const QString& title) {
        auto* item = row(title, {});
        item->setExpanded(true);
        return item;
    };
    row("Name", name);
    row("Kind", kind);
    std::vector<QRectF> lit;
    const auto boxOf = [](const QJsonArray& b) { return QRectF(QPointF(b[0].toDouble(), b[1].toDouble()), QPointF(b[2].toDouble(), b[3].toDouble())); };
    const auto dot = [](const QJsonObject& p) { return QRectF(p["x_um"].toDouble() - 0.15, p["y_um"].toDouble() - 0.15, 0.3, 0.3); };
    if (kind == "instance") {
        row("Cell", o["cell"].toString());
        const QString module = o["module"].toString();
        link(row("Module", module.isEmpty() ? "(top)" : module), 1, "module", module);
        if (!o["role"].toString().isEmpty()) row("Role", o["role"].toString());
        const QRectF box = boxOf(o["box_um"].toArray());
        row("Place", QString("%1, %2 um, %3").arg(box.left()).arg(box.top()).arg(o["orient"].toString()));
        row("Area", number(o["area_um2"], "um2", 6));
        row("Power", number(o["power_w"], "W"));
        row("  internal", number(o["power_internal_w"], "W"));
        row("  switching", number(o["power_switching_w"], "W"));
        row("  leakage", number(o["power_leakage_w"], "W"));
        row("Setup slack", slack(o["slack_setup_ns"]));
        row("Hold slack", slack(o["slack_hold_ns"]));
        auto* pins = group("Pins (net)");
        for (const auto& v : o["pins"].toArray()) {
            const QJsonObject p = v.toObject();
            auto* item = row(p["pin"].toString(), p["net"].isString() ? p["net"].toString() : "unconnected", pins);
            link(item, 0, "pin", p["name"].toString());
            if (p["net"].isString()) link(item, 1, "net", p["net"].toString());
        }
        lit = {box};
    } else if (kind == "net") {
        row("Type", o["type"].toString());
        for (const char* side : {"drivers", "loads"}) {
            auto* g = group(side == QString("drivers") ? "Driver" : QString("Loads (%1)").arg(o["fanout"].toInt()));
            for (const auto& v : o[side].toArray()) link(row(v.toString(), {}, g), 0, v.toString().contains('/') ? "pin" : "port", v.toString());
        }
        auto* length = row("Length", number(o["length_um"], "um"));
        const QJsonObject by = o["length_by_layer_um"].toObject();
        for (auto it = by.begin(); it != by.end(); ++it) row(it.key(), number(it.value(), "um"), length);
        length->setExpanded(true);
        row("Capacitance", number(o["capacitance_pf"], "pF"));
        row("  wire", number(o["wire_capacitance_pf"], "pF"));
        row("  pins", number(o["pin_capacitance_pf"], "pF"));
        row("Resistance", number(o["resistance_ohm"], "ohm"));
        row("Setup slack", slack(o["slack_setup_ns"]));
        row("Hold slack", slack(o["slack_hold_ns"]));
        for (const auto& v : o["wires"].toArray()) {
            const QJsonArray w = v.toArray();
            lit.push_back(QRectF(QPointF(w[1].toDouble(), w[2].toDouble()), QPointF(w[3].toDouble(), w[4].toDouble())).normalized().adjusted(-0.12, -0.12, 0.12, 0.12));
        }
        for (const char* side : {"drivers", "loads"})
            for (const auto& v : o[side].toArray()) {
                const cmd::Result p = call("flow_inspect", {{"name", v.toString()}, {"kind", v.toString().contains('/') ? "pin" : "port"}});
                if (const QJsonObject pin = p.value.toObject()["object"].toObject(); !pin.isEmpty()) lit.push_back(dot(pin));
                if (lit.size() > 2000) break;  // ponytail: a supply or reset of thousands lights its wires, not every pin
            }
    } else {
        if (kind == "pin") {
            link(row("Instance", o["instance"].toString()), 1, "instance", o["instance"].toString());
            row("Cell", o["cell"].toString());
            row("Pin", o["pin"].toString());
        }
        if (o["net"].isString()) link(row("Net", o["net"].toString()), 1, "net", o["net"].toString());
        else row("Net", "unconnected");
        row("Direction", o["direction"].toString().toLower());
        row("Place", QString("%1, %2 um").arg(o["x_um"].toDouble()).arg(o["y_um"].toDouble()));
        row("Setup slack", slack(o["slack_setup_ns"]));
        row("Hold slack", slack(o["slack_hold_ns"]));
        if (o.contains("arrival_rise_ns")) row("Arrives", QString("rise %1, fall %2").arg(number(o["arrival_rise_ns"], "ns"), number(o["arrival_fall_ns"], "ns")));
        if (o.contains("load_pf")) row("Load", number(o["load_pf"], "pF"));
        lit = {dot(o)};
    }
    light(lit);
}

cmd::Result RunDock::inspect(const QJsonObject& what) {
    tabs_->setCurrentIndex(0);
    if (what.isEmpty()) return {true, {}, {}};
    cmd::Result r = call("flow_inspect", what);
    if (!r.ok) return r;
    const QJsonObject found = r.value.toObject();
    matches_->clear();
    for (const auto& v : found["matches"].toArray()) {
        auto* item = new QTreeWidgetItem(matches_, {v.toObject()["name"].toString() + "  (" + v.toObject()["kind"].toString() + ")"});
        item->setData(0, kKind, v.toObject()["kind"].toString()), item->setData(0, kName, v.toObject()["name"].toString());
    }
    matches_->setVisible(found["total"].toInt() > 1);
    matches_->setHeaderLabels({QString("%1 matches").arg(found["total"].toInt())});
    showObject(found["object"].toObject());
    if (found["total"].toInt() == 0) status_->setText("Nothing of that name or at that place"), status_->show();
    return r;
}

cmd::Result RunDock::modules(const QString* module) {
    quiet_ = true;
    tabs_->setCurrentIndex(1);
    quiet_ = false;
    cmd::Result r = call("flow_modules", module ? QJsonObject{{"module", *module}} : QJsonObject{});
    if (!r.ok) return r;
    const QJsonObject o = r.value.toObject();
    quiet_ = true;
    modules_->clear();
    std::map<QString, QTreeWidgetItem*> at;
    for (const auto& v : o["modules"].toArray()) {
        const QJsonObject m = v.toObject();
        const QString path = m["module"].toString();
        QTreeWidgetItem* up = path.contains('/') ? at[path.section('/', 0, -2)] : at[""];
        auto* item = path.isEmpty() ? new QTreeWidgetItem(modules_) : up ? new QTreeWidgetItem(up) : new QTreeWidgetItem(modules_);
        item->setText(0, path.isEmpty() ? "(top)" : path.section('/', -1));
        item->setText(1, QString::number(m["cells"].toInt()));
        item->setText(2, QString::number(m["area_um2"].toDouble(), 'f', 1));
        item->setText(3, QString::number(m["power_w"].toDouble() * 1e6, 'f', 2));
        item->setData(0, kName, path);
        item->setExpanded(true);
        at[path] = item;
    }
    const QJsonObject physical = o["physical_only"].toObject();
    new QTreeWidgetItem(modules_, {"fill, decap, tap", QString::number(physical["cells"].toInt()), QString::number(physical["area_um2"].toDouble(), 'f', 1)});
    if (module && at.count(*module)) modules_->setCurrentItem(at[*module]);
    quiet_ = false;
    std::vector<QRectF> lit;
    for (const auto& v : o["cells"].toArray()) {
        const QJsonArray b = v.toObject()["box_um"].toArray();
        lit.push_back(QRectF(QPointF(b[0].toDouble(), b[1].toDouble()), QPointF(b[2].toDouble(), b[3].toDouble())));
    }
    if (module) light(lit);
    return r;
}

cmd::Result RunDock::heat(const QJsonObject& map) {
    tabs_->setCurrentIndex(2);
    const QString kind = map["kind"].toString();
    if (kind == "none") {
        if (mapOverlayModel_) mapOverlayModel_->clear();
        viewer_->setMapOverlay({}, {}, {}, {});
        mapSaid_->clear();
        return {true, {}, {}};
    }
    if (const int k = map_->findData(kind); k >= 0) map_->setCurrentIndex(k);
    if (kind == "drop") {
        const cmd::Result r = call("layout_view_power", {{"library", viewer_->library()}, {"cell", viewer_->cell()}, {"view", viewer_->view()}, {"net", "VDD"}});
        mapSaid_->setText(r.ok ? QString("Worst drop %1 mV").arg(r.value.toDouble(), 0, 'f', 2) : r.error);
        return r;
    }
    cmd::Result r = call("flow_heat_map", map);
    if (!r.ok) {
        mapSaid_->setText(r.error);
        return r;
    }
    const QJsonObject o = r.value.toObject();
    const QString chosen = map.contains("layer") ? map["layer"].toString() : map["direction"].toString();
    light({});  // one thing on the layout at a time
    const QJsonArray xs = o["x_um"].toArray(), ys = o["y_um"].toArray(), values = o["values"].toArray(), layers = o["layers"].toArray();
    if (layers_->count() == 3)
        for (const auto& l : layers) layers_->addItem(l.toString());
    layers_->setCurrentText(chosen.isEmpty() ? "all layers" : chosen);
    if (map.contains("tile_um")) tile_->setValue(map["tile_um"].toDouble());
    const double most = o["max"].toDouble();
    const int nx = xs.size() - 1;
    const QString title = map_->currentText() + (map.contains("layer") ? " on " + map["layer"].toString() : map.contains("direction") ? ", " + map["direction"].toString() + " layers" : QString());
    MapMode parsedMode = MapMode::Density;
    bool usedModel = false;
    if (mapOverlayModel_ && parseMapMode(kind, &parsedMode) && xs.size() >= 2 && ys.size() >= 2) {
        flow::HeatMap hm;
        hm.unit = o["unit"].toString().toStdString();
        for (const auto& xv : xs) hm.xs.push_back(xv.toDouble());
        for (const auto& yv : ys) hm.ys.push_back(yv.toDouble());
        for (const auto& vv : values) hm.values.push_back(vv.toDouble());
        QString err;
        mapOverlayModel_->setTitle(title);
        if (mapOverlayModel_->setHeatMap(parsedMode, hm, {}, &err)) {
            viewer_->setMapOverlayModel(mapOverlayModel_);
            usedModel = true;
        }
    }
    if (!usedModel) {
        std::vector<std::pair<QRectF, float>> tiles;
        for (int k = 0; k < values.size(); ++k)
            if (values[k].toDouble() > 0)  // nothing there: the layout shows through
                tiles.push_back({QRectF(QPointF(xs[k % nx].toDouble(), ys[k / nx].toDouble()), QPointF(xs[k % nx + 1].toDouble(), ys[k / nx + 1].toDouble())), float(values[k].toDouble() / most)});
        viewer_->setMapOverlay(tiles, title, "0", QString::number(most, 'g', 3) + " " + o["unit"].toString());
    }
    QString summary = QString("%1 by %2 tiles. Most: %3 %4.").arg(nx).arg(ys.size() - 1).arg(most, 0, 'g', 4).arg(o["unit"].toString());
    if (kind == "rudy" && o.contains("net_count"))
        summary += QString(" (%1 nets, HPWL %2 um.)").arg(o["net_count"].toInteger()).arg(o["total_hpwl_um"].toDouble(), 0, 'g', 4);
    mapSaid_->setText(summary);
    return r;
}

cmd::Result RunDock::slacks(QJsonObject query, int path) {
    quiet_ = true;
    tabs_->setCurrentIndex(3);
    quiet_ = false;
    cmd::Result r = call("flow_slacks", query);
    if (!r.ok) {
        slackSaid_->setText(r.error);
        return r;
    }
    const QJsonObject o = r.value.toObject();
    quiet_ = true;
    check_->setCurrentText(o["check"].toString());
    const auto fill = [](QComboBox* box, const QString& all, const QJsonArray& names, const QString& chosen) {
        box->clear();
        box->addItem(all);
        for (const auto& n : names) box->addItem(n.toString());
        if (!chosen.isEmpty()) box->setCurrentText(chosen);
    };
    fill(group_, "all groups", o["groups"].toArray(), query["group"].toString());
    fill(capture_, "all clocks", o["clocks"].toArray(), query["clock"].toString());
    bins_ = o["bins"].toArray();
    histogram_->setBins(bins_);
    for (int k = 0; k < bins_.size(); ++k)
        if (query.contains("from_ns") && bins_[k].toObject()["from_ns"] == query["from_ns"]) histogram_->choose(k);
    listed_ = o["paths"].toArray();
    paths_->setRowCount(listed_.size());
    QList<TimingPath> parsedPaths;
    for (int k = 0; k < listed_.size(); ++k) {
        const QJsonObject p = listed_[k].toObject();
        paths_->setItem(k, 0, new QTableWidgetItem(QString::number(p["slack_ns"].toDouble(), 'f', 3)));
        paths_->setItem(k, 1, new QTableWidgetItem(p["endpoint"].toString()));
        paths_->setItem(k, 2, new QTableWidgetItem(p["startpoint"].toString()));
        if (p["slack_ns"].toDouble() < 0) paths_->item(k, 0)->setForeground(Theme::current().fail);
        TimingPath tp;
        if (TimingPath::fromJson(p, &tp)) parsedPaths.append(tp);
    }
    if (pathInspector_) pathInspector_->setPaths(parsedPaths);
    slackSaid_->setText(o["endpoints"].toInt() ? QString("%1 end points, worst %2 ns. Listed: %3 of %4.").arg(o["endpoints"].toInt()).arg(o["worst_slack_ns"].toDouble(), 0, 'f', 3).arg(listed_.size()).arg(o["in_range"].toInt())
                                                : QString("No constrained end points"));
    quiet_ = false;
    if (path >= 0) {
        if (path >= listed_.size()) return {false, {}, "no such path listed (there are " + QString::number(listed_.size()) + ")"};
        paths_->selectRow(path);
        drawPath(path);
    }
    return r;
}

void RunDock::drawPath(int row) {
    if (row < 0 || row >= listed_.size()) return;
    if (pathInspector_ && row < pathInspector_->filteredPaths().size() && pathInspector_->selectPath(row)) return;
    const QJsonObject path = listed_[row].toObject();
    std::vector<QPointF> points;
    for (const auto& s : path["steps"].toArray()) points.push_back({s.toObject()["x_um"].toDouble(), s.toObject()["y_um"].toDouble()});
    light({});
    viewer_->setPathOverlay(points, QString("%1 to %2, slack %3 ns").arg(path["startpoint"].toString(), path["endpoint"].toString()).arg(path["slack_ns"].toDouble(), 0, 'f', 3));
}

cmd::Result RunDock::clock(const QString& clock, const QString& node) {
    quiet_ = true;
    tabs_->setCurrentIndex(4);
    quiet_ = false;
    cmd::Result r = call("flow_clock_tree", clock.isEmpty() ? QJsonObject{} : QJsonObject{{"clock", clock}});
    if (!r.ok) {
        clockSaid_->setText(r.error);
        return r;
    }
    const QJsonArray all = r.value.toObject()["clocks"].toArray();
    const QJsonObject t = all[0].toObject();
    quiet_ = true;
    if (clock.isEmpty()) {
        clocks_->clear();
        for (const auto& c : all) clocks_->addItem(c.toObject()["clock"].toString());
    } else {
        clocks_->setCurrentText(clock);
    }
    nodes_ = t["nodes"].toArray();
    drawn_ = -1;
    clockSaid_->setText(QString("Latency %1 to %2 ns, skew %3 ps. %4 leaves behind %5 cells, at most %6 deep.").arg(t["latency_min_ns"].toDouble(), 0, 'f', 3).arg(t["latency_max_ns"].toDouble(), 0, 'f', 3)
                            .arg(t["skew_ns"].toDouble() * 1e3, 0, 'f', 1).arg(t["sinks"].toInt()).arg(t["buffers"].toInt()).arg(t["levels"].toInt()));
    plot_->setNodes(nodes_);
    tree_->clear();
    std::vector<QTreeWidgetItem*> items;
    for (const auto& v : nodes_) {
        const QJsonObject n = v.toObject();
        const int up = n["parent"].toInt();
        auto* item = up < 0 ? new QTreeWidgetItem(tree_) : new QTreeWidgetItem(items[(size_t)up]);
        item->setText(0, n["name"].toString());
        item->setText(1, n["kind"].toString());
        item->setText(2, QString::number(n["arrival_ns"].toDouble(), 'f', 4));
        item->setText(3, QString::number(n["sinks"].toInt()));
        item->setText(4, n["kind"] == "leaf" ? QString() : QString::number((n["latest_ns"].toDouble() - n["earliest_ns"].toDouble()) * 1e3, 'f', 1));
        item->setData(0, kName, n["id"].toInt());
        item->setExpanded(n["kind"] != "leaf");
        items.push_back(item);
    }
    quiet_ = false;
    if (!node.isEmpty()) {
        for (int k = 0; k < nodes_.size(); ++k)
            if (nodes_[k].toObject()["name"] == node) {
                chooseNode(k);
                return r;
            }
        return {false, {}, "no node '" + node + "' in that clock's tree"};
    }
    chooseNode(0);
    return r;
}

// A node: what is below it lit, the way to it from the root drawn
void RunDock::chooseNode(int node) {
    if (node < 0 || node >= nodes_.size()) return;
    drawn_ = node;
    quiet_ = true;
    for (QTreeWidgetItemIterator it(tree_); *it; ++it)
        if ((*it)->data(0, kName).toInt() == node) {
            tree_->setCurrentItem(*it);
            tree_->scrollToItem(*it);
        }
    quiet_ = false;
    plot_->choose(node);
    std::vector<char> below(nodes_.size(), 0);
    std::vector<QRectF> lit;
    for (int k = 0; k < nodes_.size(); ++k) {  // children come after their parents
        const QJsonObject n = nodes_[k].toObject();
        below[k] = k == node || (n["parent"].toInt() >= 0 && below[n["parent"].toInt()]);
        const QJsonArray b = n["box_um"].toArray();
        if (below[k]) lit.push_back(QRectF(QPointF(b[0].toDouble(), b[1].toDouble()), QPointF(b[2].toDouble(), b[3].toDouble())).adjusted(-0.2, -0.2, 0.2, 0.2));
    }
    std::vector<QPointF> way;
    for (int k = node; k >= 0; k = nodes_[k].toObject()["parent"].toInt()) way.insert(way.begin(), {nodes_[k].toObject()["x_um"].toDouble(), nodes_[k].toObject()["y_um"].toDouble()});
    const QJsonObject n = nodes_[node].toObject();
    viewer_->setPathOverlay(way.size() > 1 ? way : std::vector<QPointF>{}, QString("Clock at %1: %2 ns").arg(n["name"].toString()).arg(n["arrival_ns"].toDouble(), 0, 'f', 4));
    light(lit);
}

QJsonObject RunDock::shown() const {
    int rows = 0;
    for (QTreeWidgetItemIterator it(facts_); *it; ++it) ++rows;
    return {{"run", run_}, {"tab", tabs_->tabText(tabs_->currentIndex())}, {"object", object_["name"]}, {"kind", object_["kind"]}, {"fact_rows", rows}, {"module", modules_->selectedItems().isEmpty() ? QString() : modules_->selectedItems().first()->data(0, kName).toString()},
            {"map", mapSaid_->text()}, {"paths_listed", paths_->rowCount()}, {"slacks", slackSaid_->text()}, {"clock", clockSaid_->text()}, {"clock_node", drawn_ < 0 ? QString() : nodes_[drawn_].toObject()["name"].toString()}, {"message", status_->isHidden() ? QString() : status_->text()}};
}

// ---- The commands

void addRunViewCommands(Session& session, Shell& shell) {
    Session* s = &session;
    Shell* sh = &shell;
    const auto add = [s](cmd::Command c) {
        c.readOnly = true;
        s->addCommand(std::move(c));
    };
    // The run's layout, opened as a tab, with its dock
    const auto dockOf = [s, sh](const QString& run) -> RunDock* {
        const cmd::Result at = s->call("flow_open_layout", {{"run", run}});
        if (!at.ok) throw std::runtime_error(at.error.toStdString());
        const QJsonObject o = at.value.toObject();
        LayoutViewer* v = sh->ciw()->layout(o["library"].toString(), o["cell"].toString(), o["view"].toString());
        if (!v) throw std::runtime_error("the run's layout did not open");
        auto* dock = v->findChild<RunDock*>("rundock", Qt::FindDirectChildrenOnly);
        if (dock && dock->run() != run) delete dock, dock = nullptr;
        if (!dock) {
            dock = new RunDock(*s, v, run);
            v->addDockWidget(Qt::LeftDockWidgetArea, dock);  // the layers keep the right
        }
        dock->show();
        dock->raise();
        return dock;
    };
    const auto told = [](const cmd::Result& r) {
        if (!r.ok) throw std::runtime_error(r.error.toStdString());
        return r.value;
    };
    const QJsonObject run = cmd::param("string", "an implementation run: <design>/run.N");
    add({"layout_view_inspect", "Opens a run's layout with its inspector, and shows a cell, net, pin or port there, lit up: by name (* and ?) or by a point. Returns what flow_inspect does.",
         cmd::object({{"run", run}}, {{"name", cmd::param("string", "a name; a pin's is instance/pin")}, {"kind", cmd::param("string", "instance, net, pin or port")},
                                      {"at_um", QJsonObject{{"type", "array"}, {"description", "a point of the layout, um"}, {"items", QJsonObject{{"type", "number"}}}}}}),
         [dockOf, told](cmd::Context&, const QJsonObject& a) {
             QJsonObject what = a;
             what.remove("run");
             return told(dockOf(a["run"].toString())->inspect(what));
         }});
    add({"layout_view_modules", "Shows a run's tree of modules beside its layout; with module, lights its cells. Returns what flow_modules does.",
         cmd::object({{"run", run}}, {{"module", cmd::param("string", "a module's path, \"\" the top")}}),
         [dockOf, told](cmd::Context&, const QJsonObject& a) {
             const QString module = a["module"].toString();
             return told(dockOf(a["run"].toString())->modules(a.contains("module") ? &module : nullptr));
         }});
    add({"layout_view_heat", "Lays a map over a run's layout with its scale: density, pins, power, congestion, wires, rudy (pre-route congestion), or drop (voltage, after power_analyze); none clears. Returns what flow_heat_map does.",
         cmd::object({{"run", run}, {"kind", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"density", "pins", "power", "congestion", "wires", "rudy", "drop", "none"}}, {"description", "density, pins, power, congestion, wires, rudy, drop or none"}}}},
                     {{"layer", cmd::param("string", "congestion, wires: one routing layer")}, {"direction", cmd::param("string", "congestion, wires, rudy: horizontal or vertical")}, {"tile_um", cmd::param("number", "a tile's side")}}),
         [dockOf, told](cmd::Context&, const QJsonObject& a) {
             QJsonObject map = a;
             map.remove("run");
             return told(dockOf(a["run"].toString())->heat(map));
         }});
    add({"layout_view_slacks", "Shows a run's slack histogram beside its layout, lists the paths of a range, and draws one of them. Returns what flow_slacks does.",
         cmd::object({{"run", run}}, {{"check", cmd::param("string", "setup or hold")}, {"group", cmd::param("string", "a path group")}, {"clock", cmd::param("string", "a capturing clock")},
                                      {"from_ns", cmd::param("number", "paths with at least this slack")}, {"to_ns", cmd::param("number", "and under this")}, {"path", cmd::param("integer", "draw this one of those listed, from 0")}}),
         [dockOf, told](cmd::Context&, const QJsonObject& a) {
             QJsonObject query = a;
             query.remove("run");
             query.remove("path");
             return told(dockOf(a["run"].toString())->slacks(query, a.contains("path") ? a["path"].toInt() : -1));
         }});
    add({"layout_view_clock", "Shows a run's clock tree beside its layout; a node's subtree lit and the way to it drawn. Returns what flow_clock_tree does.",
         cmd::object({{"run", run}}, {{"clock", cmd::param("string", "a clock")}, {"node", cmd::param("string", "a cell of the tree")}}),
         [dockOf, told](cmd::Context&, const QJsonObject& a) { return told(dockOf(a["run"].toString())->clock(a["clock"].toString(), a["node"].toString())); }});
    add({"layout_view_run_state", "What a run's dock beside its layout shows.", cmd::object({{"run", run}}),
         [dockOf](cmd::Context&, const QJsonObject& a) { return QJsonValue(dockOf(a["run"].toString())->shown()); }});
}

}  // namespace app
