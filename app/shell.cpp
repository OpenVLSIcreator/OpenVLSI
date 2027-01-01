#include "app/shell.h"

#include "app/console.h"
#include "app/jobs_panel.h"
#include "app/lesson_panel.h"
#include "app/onboarding_widget.h"
#include "app/updater.h"

#include "app/action_echo.h"
#include "app/ade_explorer.h"
#include "app/command_journal.h"
#include "app/icons.h"
#include "app/explore.h"
#include "app/formal_view.h"
#include "app/implement.h"
#include "app/coverage_view.h"
#include "app/floorplan_view.h"
#include "app/patterns_view.h"
#include "app/layout_viewer.h"
#include "app/rtl_stage.h"
#include "app/test_stage.h"
#include "app/api_server.h"
#include "app/ui_commands.h"
#include "app/verify_stage.h"
#include "app/kit_view.h"
#include "app/netlist_view.h"
#include "app/verifier.h"
#include "app/ship_view.h"
#include "app/library_manager.h"
#include "app/navigator.h"
#include "app/palette.h"
#include "app/selection_bus.h"
#include "app/view_editor.h"
#include "app/view_settings.h"
#include "app/waveform_viewer.h"
#include "app/work_list.h"
#include "oadb/project_store.h"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QClipboard>
#include <QCloseEvent>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QMouseEvent>
#include <QScrollArea>
#include <QMenu>
#include <QMenuBar>
#include <QInputDialog>
#include <QMessageBox>
#include <QPixmap>
#include <QPainter>
#include <QPushButton>
#include <QSaveFile>
#include <QScreen>
#include <QSettings>
#include <QTimer>
#include <QSplitter>
#include <QStackedWidget>
#include <QStatusBar>
#include <QStyle>
#include <QTabBar>
#include <QTabWidget>
#include <QToolBar>
#include <QToolButton>
#include <QTreeWidget>
#include <QRegularExpression>
#include <QFile>
#include <QTextBrowser>
#include <QVBoxLayout>

namespace app {

static const QStringList kStageNames{"design", "rtl", "simulate", "implement", "verify", "test"};

namespace {
QString iconOf(QWidget* tool) {
    if (auto* e = qobject_cast<ViewEditor*>(tool)) return e->isSchematic() ? "schematic" : "symbol";
    if (qobject_cast<AdeExplorer*>(tool)) return "maestro";
    if (qobject_cast<WaveformViewer*>(tool)) return "waveform";
    if (qobject_cast<LayoutViewer*>(tool)) return "layout";
    if (qobject_cast<Verifier*>(tool) || qobject_cast<ShipView*>(tool)) return "verifier";
    if (qobject_cast<FlowRunView*>(tool) || qobject_cast<ExploreView*>(tool) || qobject_cast<FloorplanView*>(tool)) return "implement";
    if (qobject_cast<FormalView*>(tool)) return "verify";
    if (qobject_cast<PatternsView*>(tool) || qobject_cast<CoverageView*>(tool)) return "test";
    if (qobject_cast<TestRunView*>(tool)) return "test";
    if (qobject_cast<SignoffView*>(tool)) return "verify";
    if (qobject_cast<RtlEditor*>(tool)) return "rtl";
    if (qobject_cast<KitView*>(tool)) return "layout";
    return "view";
}

QString tabTitle(QWidget* tool) {
    if (auto* e = qobject_cast<ViewEditor*>(tool)) return e->cell() + " " + e->view();
    if (auto* a = qobject_cast<AdeExplorer*>(tool)) return a->cell() + " " + a->view();
    if (auto* w = qobject_cast<WaveformViewer*>(tool)) return w->label();
    if (auto* l = qobject_cast<LayoutViewer*>(tool)) return l->cell() + " " + l->view();
    if (auto* r = qobject_cast<Verifier*>(tool)) return r->cell() + " " + r->view();
    if (auto* n = qobject_cast<NetlistView*>(tool)) return n->cell() + " " + n->view();
    if (auto* f = qobject_cast<FlowRunView*>(tool)) return f->run().replace('/', ' ');
    if (auto* x = qobject_cast<ExploreView*>(tool)) return x->name().replace('/', ' ');
    if (auto* v = qobject_cast<FormalView*>(tool)) return v->run().replace('/', ' ');
    if (auto* v = qobject_cast<PatternsView*>(tool)) return v->run().replace('/', ' ') + " patterns";
    if (auto* v = qobject_cast<FloorplanView*>(tool)) return v->run().replace('/', ' ') + " floorplan";
    if (auto* v = qobject_cast<CoverageView*>(tool)) return v->runs().value(0).replace('/', ' ') + " coverage";
    if (auto* v = qobject_cast<TestRunView*>(tool)) return v->run().replace('/', ' ');
    if (auto* e = qobject_cast<RtlEditor*>(tool)) return QFileInfo(e->file()).fileName();
    if (auto* o = qobject_cast<SignoffView*>(tool)) return o->run().section('/', 0, 0) + (o->kind() == SignoffView::Kind::Timing ? " timing" : " power");
    if (auto* k = qobject_cast<KitView*>(tool)) return k->kit() + " kit";
    if (auto* s = qobject_cast<ShipView*>(tool)) return "Ship " + s->name();
    return tool->windowTitle();
}

QString crumbOf(QWidget* tool) {
    if (auto* e = qobject_cast<ViewEditor*>(tool)) return e->library() + "  ›  " + e->cell() + "  ›  " + e->view();
    if (auto* a = qobject_cast<AdeExplorer*>(tool)) return a->library() + "  ›  " + a->cell() + "  ›  " + a->view();
    if (auto* w = qobject_cast<WaveformViewer*>(tool)) return (w->design().isEmpty() ? QString() : w->design() + "  ›  ") + w->label();
    if (auto* l = qobject_cast<LayoutViewer*>(tool)) return l->library() + "  ›  " + l->cell() + "  ›  " + l->view();
    if (auto* r = qobject_cast<Verifier*>(tool)) return r->library() + "  ›  " + r->cell() + "  ›  " + r->view();
    if (auto* n = qobject_cast<NetlistView*>(tool)) return n->library() + "  ›  " + n->cell() + "  ›  " + n->view();
    if (auto* v = qobject_cast<PatternsView*>(tool)) return "Test  ›  " + v->run().section('/', 0, 0) + "  ›  manufacturing patterns  ›  " + v->run().section('/', 1);
    if (auto* v = qobject_cast<FormalView*>(tool)) return "Verify  ›  " + v->run().section('/', 0, 0) + "  ›  " + v->run().section('/', 1);
    if (auto* x = qobject_cast<ExploreView*>(tool)) return "Implement  ›  " + x->name().section('/', 0, 0) + "  ›  " + x->name().section('/', 1);
    if (auto* f = qobject_cast<FlowRunView*>(tool)) return "Implement  ›  " + f->design() + "  ›  " + f->run().section('/', 1);
    if (auto* v = qobject_cast<FloorplanView*>(tool)) return "Implement  ›  " + v->run().section('/', 0, 0) + "  ›  " + v->run().section('/', 1) + "  ›  floorplan";
    if (auto* v = qobject_cast<CoverageView*>(tool)) return "Test  ›  " + v->runs().value(0).section('/', 0, 0) + "  ›  coverage";
    if (auto* v = qobject_cast<TestRunView*>(tool)) return "Test  ›  " + v->run().section('/', 0, 0) + "  ›  " + v->run().section('/', 1);
    if (auto* e = qobject_cast<RtlEditor*>(tool)) return "RTL  ›  " + (e->design().isEmpty() ? QString() : e->design() + "  ›  ") + QFileInfo(e->file()).fileName();
    if (auto* o = qobject_cast<SignoffView*>(tool)) return "Sign-off  ›  " + o->run().section('/', 0, 0) + "  ›  " + o->run().section('/', 1) + (o->kind() == SignoffView::Kind::Timing ? "  ›  timing" : "  ›  power");
    if (auto* k = qobject_cast<KitView*>(tool)) return "Process kits  ›  " + k->kit();
    if (auto* s = qobject_cast<ShipView*>(tool)) return "Ship it  ›  " + s->name().replace("/", "  ›  ");
    return {};
}

template <class T>
T* findOpenTool(const Shell& shell) {
    if (auto* cur = qobject_cast<T*>(shell.current())) return cur;
    for (QTabWidget* tw : {shell.tabs(), shell.splitTabs()}) {
        if (!tw) continue;
        for (int k = 0; k < tw->count(); ++k)
            if (auto* hit = qobject_cast<T*>(tw->widget(k))) return hit;
    }
    return nullptr;
}

// What kind of view a command's parameter names; "": any
static QString viewType(const QString& command, const QString& param) {
    if (param == "schematic") return "schematic";
    if (param != "view") return {};
    return command.startsWith("verify_") || command.startsWith("layout_") ? "layout" : command.startsWith("schematic_") ? "schematic" : command.startsWith("lib_") ? "extracted" : QString();
}

class LayoutViewTarget final : public ViewSettingsTarget {
public:
    explicit LayoutViewTarget(Shell& shell) : shell_(shell) {}
    QString canvasId() const override { return "layout"; }
    std::vector<ViewSettingRow> readRows() const override {
        auto* lv = findOpenTool<LayoutViewer>(shell_);
        if (!lv) return {};
        std::vector<ViewSettingRow> rows;
        QTreeWidget* tree = lv->layerTree();
        for (int k = 0; k < tree->topLevelItemCount(); ++k) {
            const QTreeWidgetItem* item = tree->topLevelItem(k);
            const QPoint key = item->data(0, Qt::UserRole).toPoint();
            const QString id = QString("%1/%2").arg(key.x()).arg(key.y());
            QColor col = lv->layerColor(key.x(), key.y());
            if (!col.isValid()) col = Theme::current().muted;
            ViewSettingRow r;
            r.canvas = "layout";
            r.kind = "layer";
            r.id = id;
            r.label = item->text(0);
            r.visible = item->checkState(0) == Qt::Checked;
            r.selectable = true;
            r.color = col;
            r.brightness = 100;
            r.hierarchyLevel = std::max(0, lv->levels());
            rows.push_back(std::move(r));
        }
        return rows;
    }
    bool applyRow(const ViewSettingRow& row, QString* error = nullptr) override {
        auto* lv = findOpenTool<LayoutViewer>(shell_);
        if (!lv) {
            if (error) *error = "Open a layout view first.";
            return false;
        }
        const QStringList parts = row.id.split('/');
        if (parts.size() != 2) {
            if (error) *error = "Layout layer id must be '<layer>/<datatype>'.";
            return false;
        }
        bool okL = false, okD = false;
        const int layer = parts[0].toInt(&okL), dt = parts[1].toInt(&okD);
        if (!okL || !okD) {
            if (error) *error = "Layout layer id must contain integer layer and datatype.";
            return false;
        }
        if (!lv->setLayerVisible(layer, dt, row.visible)) {
            if (error) *error = "No shapes or layer entry for " + row.id + " in the open layout.";
            return false;
        }
        if (row.color.isValid()) lv->setLayerColor(layer, dt, applyViewSettingBrightness(row.color, row.brightness));
        if (row.hierarchyLevel != lv->levels() && row.hierarchyLevel >= 0) lv->setLevels(row.hierarchyLevel);
        return true;
    }
private:
    Shell& shell_;
};

class SchematicViewTarget final : public ViewSettingsTarget {
public:
    explicit SchematicViewTarget(Shell& shell) : shell_(shell) {}
    QString canvasId() const override { return "schematic"; }
    std::vector<ViewSettingRow> readRows() const override {
        auto* ve = findOpenTool<ViewEditor>(shell_);
        if (!ve) return {};
        const Theme& t = Theme::current();
        const std::pair<const char*, QColor> kinds[] = {
            {"instance", t.ink}, {"wire", t.pass}, {"label", t.via}, {"pin", t.warn}, {"shape", t.muted}};
        std::vector<ViewSettingRow> rows;
        for (const auto& [kind, color] : kinds) {
            ViewSettingRow r;
            r.canvas = "schematic";
            r.kind = "object";
            r.id = kind;
            r.label = QString(kind).left(1).toUpper() + QString(kind).mid(1) + "s";
            r.visible = ve->kindVisible(kind);
            r.selectable = true;
            r.color = color;
            r.brightness = 100;
            r.hierarchyLevel = 0;
            rows.push_back(std::move(r));
        }
        return rows;
    }
    bool applyRow(const ViewSettingRow& row, QString* error = nullptr) override {
        auto* ve = findOpenTool<ViewEditor>(shell_);
        if (!ve) {
            if (error) *error = "Open a schematic or symbol view first.";
            return false;
        }
        static const QStringList known{"instance", "wire", "label", "pin", "shape"};
        if (!known.contains(row.id)) {
            if (error) *error = "Unknown schematic object kind '" + row.id + "'.";
            return false;
        }
        ve->setKindVisible(row.id, row.visible);
        return true;
    }
private:
    Shell& shell_;
};

class WaveformViewTarget final : public ViewSettingsTarget {
public:
    explicit WaveformViewTarget(Shell& shell) : shell_(shell) {}
    QString canvasId() const override { return "waveform"; }
    std::vector<ViewSettingRow> readRows() const override {
        auto* wv = findOpenTool<WaveformViewer>(shell_);
        if (!wv) return {};
        std::vector<ViewSettingRow> rows;
        const auto& traces = wv->plot()->traces();
        const QStringList exprs = wv->expressions();
        for (size_t k = 0; k < traces.size(); ++k) {
            ViewSettingRow r;
            r.canvas = "waveform";
            r.kind = "trace";
            r.id = QString::number(k);
            r.label = k < (size_t)exprs.size() ? exprs[(int)k] : traces[k].name;
            r.visible = true;
            r.selectable = true;
            r.color = traces[k].color.isValid() ? traces[k].color : Theme::current().via;
            r.brightness = 100;
            r.hierarchyLevel = std::max(0, traces[k].strip);
            rows.push_back(std::move(r));
        }
        return rows;
    }
    bool applyRow(const ViewSettingRow& row, QString* error = nullptr) override {
        auto* wv = findOpenTool<WaveformViewer>(shell_);
        if (!wv) {
            if (error) *error = "Open a waveform viewer first.";
            return false;
        }
        bool ok = false;
        const int idx = row.id.toInt(&ok);
        if (!ok || idx < 0 || idx >= (int)wv->plot()->traces().size()) {
            if (error) *error = "No trace at index '" + row.id + "'.";
            return false;
        }
        if (row.hierarchyLevel >= 0 && row.hierarchyLevel <= wv->plot()->strips()) {
            try {
                wv->moveTrace(idx, row.hierarchyLevel);
            } catch (const std::exception& e) {
                if (error) *error = QString::fromUtf8(e.what());
                return false;
            }
        }
        return true;
    }
private:
    Shell& shell_;
};
}  // namespace

Shell::Shell(Session& session, QWidget* parent) : QMainWindow(parent), session_(session) {
    ciw_ = new Ciw(session_);
    journal_ = new CommandJournal(this);
    journal_->attachSession(&session_);
    ciw_->setJournal(journal_);
    ciw_->setWindowFlags(Qt::Widget);
    ciw_->menuBar()->setNativeMenuBar(false);
    ciw_->menuBar()->hide();
    ciw_->setHost([this](QWidget* tool) { host(tool); });
    ciw_->setForms([this](const QString& command, const QJsonObject& prefill) { return runForm(command, prefill); });

    // The rail: the stages of a design, in the order a chip goes through them
    auto* rail = new QWidget(this);
    rail->setObjectName("rail");
    rail->setAttribute(Qt::WA_StyledBackground);
    rail->setFixedWidth(64);
    auto* railLayout = new QVBoxLayout(rail);
    railLayout->setContentsMargins(0, 6, 0, 6);
    railLayout->setSpacing(0);
    const QString named[] = {"Design", "Verilog", "Simulate", "Implement", "Verify", "Test"};
    const std::pair<QString, QString> stages[] = {{"design", "Design: libraries, cells and views"},
                                                  {"rtl", "RTL: digital designs and their Verilog"},
                                                  {"maestro", "Simulate: tests and their runs"},
                                                  {"implement", "Implement: Verilog to GDS"},
                                                  {"verify", "Verify: DRC and LVS"},
                                                  {"test", "Test: the chip under its testbenches and firmware"}};
    for (int k = 0; k < (int)std::size(stages); ++k) {
        auto* b = new QToolButton(rail);
        b->setObjectName("railButton");
        b->setCheckable(true);
        b->setIconSize({24, 24});
        b->setToolTip(stages[k].second);
        b->setAccessibleName(stages[k].second);
        b->setProperty("glyph", stages[k].first);
        b->setText(named[k]);
        b->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
        b->setFixedWidth(64);
        connect(b, &QToolButton::clicked, this, [this, k] { showStage(k); });
        railLayout->addWidget(b);
        stages_.push_back(b);
    }
    railLayout->addStretch(1);
    consoleButton_ = new QToolButton(rail);
    consoleButton_->setObjectName("railButton");
    consoleButton_->setCheckable(true);
    consoleButton_->setIconSize({24, 24});
    consoleButton_->setToolTip("Command window (Ctrl+J)");
    consoleButton_->setAccessibleName("Command window");
    consoleButton_->setProperty("glyph", "console");
    consoleButton_->setText("Commands");
    consoleButton_->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
    consoleButton_->setFixedWidth(64);
    connect(consoleButton_, &QToolButton::clicked, this, [this](bool on) { showConsole(on); });
    railLayout->addWidget(consoleButton_);

    const auto open = [this](const QString& lib, const QString& cell, const QString& view, const QString& history) {
        const cmd::Result r = session_.call("editor_open", {{"library", lib}, {"cell", cell}, {"view", view}});
        if (!r.ok) {
            ciw_->runLine("editor_open " + QString::fromUtf8(QJsonDocument(QJsonObject{{"library", lib}, {"cell", cell}, {"view", view}}).toJson(QJsonDocument::Compact)));
            showConsole(true);
            return;
        }
        if (!history.isEmpty())
            if (auto* a = ciw_->explorer(lib, cell, view)) a->select(history);
    };
    const auto form = [this](const QString& c, const QJsonObject& p) { runForm(c, p); };
    panels_ = new QStackedWidget(this);
    design_ = new Navigator(session_, Navigator::Mode::Design, {open, form, [this](const QString& type, const QJsonObject& where) { newView(type, where); }}, panels_);
    simulate_ = new Navigator(session_, Navigator::Mode::Simulate, {open, form}, panels_);
    projectStore_ = std::make_unique<oadb::ProjectStore>(session_.workspace());
    projectStore_->refresh(oadb::ChangeKind::All, false);
    design_->setProjectStore(projectStore_.get());
    simulate_->setProjectStore(projectStore_.get());
    ciw_->libraryManager()->setProjectStore(projectStore_.get());
    panels_->addWidget(design_);
    rtl_ = new RtlPanel(session_, {[this](const QString& file, const QString& design) { session_.call("rtl_open", {{"file", file}, {"design", design}}); },
                                   [this] { runForm("rtl_design_set", {}); }}, panels_);
    panels_->addWidget(rtl_);
    panels_->addWidget(simulate_);
    implement_ = new ImplementPanel(session_, {[this](const QString& run) {
        const bool explore = run.contains("/explore.");
        session_.call(explore ? "flow_explore_view" : "flow_view", {{explore ? "explore" : "run", run}});
    }, [this] {
        const auto* view = qobject_cast<FlowRunView*>(current());
        return view ? view->run() : QString();
    }}, panels_);
    panels_->addWidget(implement_);
    verify_ = new VerifyPanel(session_, {[this](const QString& command) { runForm(command, context()); }}, panels_);
    panels_->addWidget(verify_);
    test_ = new TestPanel(session_, {[this](const QString& run) { session_.call(run.startsWith("patterns:") ? "dft_view" : "test_view", {{"run", run.section(':', -1)}}); }, [this] { runForm("test_shmoo", {}); }}, panels_);
    panels_->addWidget(test_);

    auto configureTabWidget = [this](QTabWidget* tw) {
        tw->setDocumentMode(true);
        tw->setTabsClosable(true);
        tw->setMovable(true);
        tw->setElideMode(Qt::ElideMiddle);
        tw->tabBar()->setContextMenuPolicy(Qt::CustomContextMenu);
        tw->tabBar()->installEventFilter(this);
        connect(tw, &QTabWidget::tabCloseRequested, this, [this, tw](int idx) { closeTabIn(tw, idx); });
        connect(tw->tabBar(), &QWidget::customContextMenuRequested, this, [this, tw](const QPoint& pos) { showTabContextMenu(tw, pos); });
    };
    tabSplit_ = new QSplitter(Qt::Horizontal, this);
    tabSplit_->setChildrenCollapsible(false);
    tabs_ = new QTabWidget(tabSplit_);
    configureTabWidget(tabs_);
    splitTabs_ = new QTabWidget(tabSplit_);
    configureTabWidget(splitTabs_);
    splitTabs_->hide();
    activeTabs_ = tabs_;
    tabSplit_->addWidget(tabs_);
    tabSplit_->addWidget(splitTabs_);
    tabSplit_->setStretchFactor(0, 1);
    tabSplit_->setStretchFactor(1, 1);

    // The start page: where a session begins, with quick actions, recent views, and in-app onboarding
    auto* startScroll = new QScrollArea(tabs_);
    startScroll->setWidgetResizable(true);
    startScroll->setFrameShape(QFrame::NoFrame);
    auto* startBody = new QWidget(startScroll);
    startScroll->setWidget(startBody);
    start_ = startScroll;
    auto* startOuter = new QHBoxLayout(startBody);
    startOuter->setContentsMargins(36, 22, 36, 22);
    startOuter->setSpacing(32);
    auto* startColumn = new QVBoxLayout;
    startColumn->setSpacing(4);
    auto heading = [&](const QString& text, const char* role) {
        auto* l = new QLabel(text, startBody);
        l->setProperty("role", role);
        startColumn->addWidget(l);
        return l;
    };
    heading("OpenVLSI", "title");
    startWorkspace_ = heading(QString(), "muted");
    startWorkspace_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    startWorkspace_->setMinimumWidth(1);  // a long path does not hold the window wide
    startColumn->addSpacing(24);
    heading("Start", "heading");
    const std::pair<QString, std::function<void()>> starts[] = {
        {"Learn: draw, simulate and build a first circuit", [this] { session_.call("lesson_show"); }},
        {"Create a library", [this] { runForm("library_create"); }},
        {"Install a PDK", [this] { runForm("pdk_install"); }},
        {"Find a command", [this] { openPalette(); }}};
    for (const auto& [text, fn] : starts) {
        auto* b = new QPushButton(text, startBody);
        b->setProperty("api", text.startsWith("Learn") ? "lesson_show" : text == QLatin1String("Create a library") ? "library_create" : text == QLatin1String("Install a PDK") ? "pdk_install" : "api_list");
        b->setObjectName("linkButton");
        b->setCursor(Qt::PointingHandCursor);
        connect(b, &QPushButton::clicked, this, fn);
        startColumn->addWidget(b, 0, Qt::AlignLeft);
    }
    startColumn->addSpacing(24);
    heading("Recent", "heading");
    recentList_ = new QVBoxLayout;
    recentList_->setSpacing(2);
    startColumn->addLayout(recentList_);
    startColumn->addStretch(1);
    startOuter->addLayout(startColumn, 0);
    tabs_->addTab(start_, "Start");
    tabs_->tabBar()->setTabButton(0, QTabBar::RightSide, nullptr);
    tabs_->tabBar()->setTabButton(0, QTabBar::LeftSide, nullptr);

    inner_ = new QSplitter(Qt::Vertical, this);
    inner_->addWidget(tabSplit_);
    // Below: what was run, what is running, and the cross-view work list
    bottom_ = new QTabWidget(this);
    bottom_->setDocumentMode(true);
    bottom_->setAccessibleName("Commands, jobs and work list");
    jobs_ = new JobsPanel(session_, [this](const QString& text, bool bad) { ciw_->note(text, bad); }, bottom_);
    selectionBus_ = new SelectionBus(this);
    workList_ = new WorkList(selectionBus_, bottom_);
    workList_->setSelectionProvider([this] {
        QList<WorkItem> out;
        if (auto* e = qobject_cast<ViewEditor*>(current())) {
            const QString vk = e->library() + "/" + e->cell() + "/" + e->view();
            for (const auto& [kind, key] : e->selection()) {
                QJsonObject meta;
                if (kind == "instance" || kind == "wire" || kind == "label" || kind == "pin") meta.insert("view_type", e->isSchematic() ? "schematic" : "symbol");
                out.append(WorkItem{vk, kind, key, key, meta});
            }
        } else if (auto* l = qobject_cast<LayoutViewer*>(current())) {
            const QString vk = l->library() + "/" + l->cell() + "/" + l->view();
            for (const int64_t id : l->selection()) {
                const bool isInst = id < 0;
                const QString idStr = QString::number(std::abs(id));
                out.append(WorkItem{vk, isInst ? "instance" : "shape", idStr, (isInst ? "inst " : "shape ") + idStr, QJsonObject{{"view_type", "layout"}}});
            }
        }
        return out;
    });
    workList_->setCommandRunner([this](const QString& cmdText, const QList<WorkItem>& items) -> QString {
        QJsonArray arr;
        for (const WorkItem& it : items) arr.append(it.toJson());
        const QString json = QString::fromUtf8(QJsonDocument(arr).toJson(QJsonDocument::Compact));
        QString line = cmdText;
        line.replace("{worklist}", json);
        QString lastError;
        const auto conn = connect(&session_, &Session::called, this, [&](const QString&, const QJsonObject&, const cmd::Result& r, bool) {
            if (!r.ok) lastError = r.error;
        });
        const bool ok = ciw_->runLine(line);
        disconnect(conn);
        if (!ok) return lastError.isEmpty() ? QString("Command failed; see Commands tab.") : lastError;
        return QString("Ran %1 on %2 item(s).").arg(cmdText.section(' ', 0, 0)).arg(items.size());
    });
    const auto reselectInView = [this](const QString& viewKey, const QList<WorkItem>& items) {
        const QStringList parts = viewKey.split('/');
        if (parts.size() != 3) return;
        const cmd::Result opened = session_.call("editor_open", {{"library", parts[0]}, {"cell", parts[1]}, {"view", parts[2]}});
        if (!opened.ok) return;
        if (auto* e = ciw_->editor(parts[0], parts[1], parts[2])) {
            std::set<std::pair<QString, QString>> objs;
            for (const WorkItem& it : items)
                if (e->scene().find(it.kind, it.id) >= 0) objs.insert({it.kind, it.id});
            if (!objs.empty()) e->selectObjects(objs, "replace");
        } else if (auto* l = ciw_->layout(parts[0], parts[1], parts[2])) {
            std::set<int64_t> ids;
            for (const WorkItem& it : items) {
                bool ok = false;
                const qint64 num = it.id.toLongLong(&ok);
                if (ok && num > 0) ids.insert(it.kind == "instance" ? -num : num);
            }
            if (!ids.empty()) l->selectIds(ids, "replace");
        }
    };
    connect(selectionBus_, &SelectionBus::focusRequested, this, [reselectInView](const WorkItem& item) {
        reselectInView(item.viewKey, {item});
    });
    connect(selectionBus_, &SelectionBus::reselectRequested, this, reselectInView);
    bottom_->addTab(ciw_, "Commands");
    bottom_->addTab(jobs_, "Jobs");
    bottom_->addTab(workList_, "Work List");
    connect(jobs_, &JobsPanel::runningChanged, this, [this](int n) { bottom_->setTabText(1, n ? QString("Jobs (%1 running)").arg(n) : QString("Jobs")); });
    connect(jobs_, &JobsPanel::opened, this, [this](const QString& job) {
        const QString root = job.section('/', 0, 0), run = job.section('/', 1);
        if (root == "implementation") session_.call("flow_view", {{"run", run}});
        if (root == "testing") session_.call("test_view", {{"run", run}});
    });
    inner_->addWidget(bottom_);
    inner_->setStretchFactor(0, 1);
    inner_->setStretchFactor(1, 0);
    inner_->setChildrenCollapsible(false);
    outer_ = new QSplitter(Qt::Horizontal, this);
    outer_->addWidget(panels_);
    outer_->addWidget(inner_);
    learn_ = new LessonPanel(session_, this);
    learn_->hide();
    onboarding_ = new OnboardingWidget(session_, &learn_->lessons(), startBody);
    onboarding_->setMaximumWidth(640);
    startOuter->addWidget(onboarding_, 1);
    connect(&learn_->lessons(), &Lessons::changed, this, [this] {
        if (onboarding_) onboarding_->refresh();
    });
    outer_->addWidget(learn_);
    outer_->setStretchFactor(0, 0);
    outer_->setStretchFactor(1, 1);
    outer_->setStretchFactor(2, 0);
    connect(learn_, &LessonPanel::shown, this, [this] {
        if (!learn_->isHidden()) return;
        QList<int> sizes = outer_->sizes();
        learn_->show();
        sizes[1] -= 340, sizes[2] = 340;
        outer_->setSizes(sizes);
    });
    connect(learn_, &LessonPanel::closed, learn_, &QWidget::hide);
    connect(learn_, &LessonPanel::formWanted, this, [this](const QString& command, const QJsonObject& prefill) { runForm(command, prefill); });
    connect(&learn_->lessons(), &Lessons::discarding, this, [this](const QString& name) {  // a lesson's library or design goes: what shows it with it
        for (int k = tabs_->count() - 1; k > 0; --k)
            for (const QString& part : crumbOf(tabs_->widget(k)).split("  ›  "))
                if (part == name || part.startsWith(name + "/") || part == name + "_rtl") {
                    closeTabAt(k, true);
                    break;
                }
    });
    outer_->setSizes({250, 1000});
    inner_->setSizes({640, 170});

    auto* central = new QWidget(this);
    auto* centralLayout = new QHBoxLayout(central);
    centralLayout->setContentsMargins(0, 0, 0, 0);
    centralLayout->setSpacing(0);
    centralLayout->addWidget(rail);
    centralLayout->addWidget(outer_, 1);
    setCentralWidget(central);

    // The top bar: where you are, and the way to everything else
    auto* bar = addToolBar("Location");
    bar->setMovable(false);
    bar->setFloatable(false);
    bar->setContextMenuPolicy(Qt::PreventContextMenu);
    crumb_ = new QLabel(bar);
    crumb_->setContentsMargins(10, 0, 0, 0);
    bar->addWidget(crumb_);
    auto* spring = new QWidget(bar);
    spring->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    bar->addWidget(spring);
    search_ = new QToolButton(bar);
    search_->setObjectName("searchButton");
    search_->setText("Find a command   ⌘K");
    search_->setProperty("api", "api_list");
    search_->setAccessibleName("Find a command");
    search_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    connect(search_, &QToolButton::clicked, this, &Shell::openPalette);
    bar->addWidget(search_);

    // The menus every tool shares, in the order a Cadence tool has them: File, the tool's own, Tools, Options, Window, Help
    fileMenu_ = new QMenu("&File", this);
    for (const auto& [text, type] : kNewViews) fileMenu_->addAction(QString("New %1…").arg(text), this, [this, type = QString(type)] { newView(type, context()); })->setProperty("api", "cell_create");
    fileMenu_->addSeparator();
    fileMenu_->addAction("New Library…", this, [this] { runForm("library_create"); });
    fileMenu_->addAction("New Cell…", this, [this] { runForm("cell_create", context()); });
    fileMenu_->addAction("New View…", this, [this] { runForm("view_create", context()); });
    fileMenu_->addAction("Open Cellview…", QKeySequence::Open, this, [this] { runForm("editor_open", context()); });
    fileMenu_->addSeparator();
    fileMenu_->addAction("Import Netlist…", this, [this] { runForm("netlist_import", context()); });
    fileMenu_->addAction("Import GDS…", this, [this] { runForm("layout_import_gds", context()); });
    fileMenu_->addAction("Export GDS…", this, [this] { runForm("layout_export_gds", context()); });
    fileMenu_->addSeparator();
    fileMenu_->addAction("Install PDK…", this, [this] { runForm("pdk_install"); });
    fileMenu_->addAction("Install PDK Cells…", this, [this] { runForm("pdk_install_cells"); });
    fileMenu_->addSeparator();
    fileMenu_->addAction("Install Kit Devices…", this, [this] { runForm("kit_install"); });
    fileMenu_->addAction("New Process Kit…", this, [this] {
        QString made;  // its editor opens on it
        const auto noted = connect(&session_, &Session::called, this, [&made](const QString& name, const QJsonObject& a) { if (name == "kit_create") made = a["kit"].toString(); });
        const bool ok = runForm("kit_create");
        disconnect(noted);
        if (ok) session_.call("kit_view", {{"kit", made}});
    });
    fileMenu_->addAction("Edit Process Kit…", this, [this] { runForm("kit_view"); });
    fileMenu_->addAction("Check Process Kit…", this, [this] { runForm("kit_check"); });
    fileMenu_->addSeparator();
    fileMenu_->addAction("Close Tab", QKeySequence::Close, this, [this] {
        QTabWidget* tw = activeTabs_ ? activeTabs_ : tabs_;
        closeTabIn(tw, tw->currentIndex());
    });
    fileMenu_->addAction("Quit", QKeySequence::Quit, qApp, &QApplication::quit);
    toolsMenu_ = new QMenu("&Tools", this);
    toolsMenu_->addAction("Library Manager", this, [this] { showLibraryManager(); });
    toolsMenu_->addAction("Command Palette", QKeySequence("Ctrl+K"), this, &Shell::openPalette);
    toolsMenu_->addAction("Command Window", QKeySequence("Ctrl+J"), this, [this] { showConsole(!consoleVisible()); });
    toolsMenu_->addAction("Jobs", QKeySequence("Ctrl+Shift+J"), this, [this] { showJobs(); });
    toolsMenu_->addAction("Tcl Console", this, [this] { session_.call("console_open", {{"language", "tcl"}}); });
    toolsMenu_->addAction("Python Console", this, [this] { session_.call("console_open", {{"language", "python"}}); });
    toolsMenu_->addSeparator();
    toolsMenu_->addAction("Run DRC…", this, [this] { runForm("verify_drc", context()); });
    toolsMenu_->addAction("Run LVS…", this, [this] { runForm("verify_lvs", context()); });
    toolsMenu_->addAction("Ship It…", this, [this] {  // on what is in front, a layout or a run; else the form asks
        QJsonObject of = context();
        if (auto* f = qobject_cast<FlowRunView*>(current())) of = {{"run", f->run()}};
        else if (of.contains("cell")) {
            QString view;
            for (const auto& v : session_.call("view_list", {{"library", of["library"]}, {"cell", of["cell"]}}).value.toArray())
                if (const QJsonObject o = v.toObject(); o["type"] == "layout" && (view.isEmpty() || o["view"] == of["view"])) view = o["view"].toString();
            of["view"] = view;
        }
        const bool ready = of.contains("run") || !of["view"].toString().isEmpty();
        if (of["view"].toString().isEmpty()) of.remove("view");
        if (!ready || !session_.call("ship_view", of).ok) runForm("ship_view", of);
    });
    toolsMenu_->addSeparator();
    // Core views promoted to the top of Tools; specialized workbenches stay organized under More Workbenches.
    const auto addCoreTool = [this](const char* label, const char* cmd) {
        QAction* a = toolsMenu_->addAction(QString::fromUtf8(label).replace("&", "&&"), this, [this, cmd] { session_.call(cmd); });
        a->setProperty("api", cmd);
    };
    addCoreTool("Simulator Launcher (TreeSPICE)…", "ui_sim_launcher");
    addCoreTool("Physical Verification Workbench…", "ui_phys_verify_wb");
    addCoreTool("2.5D / 3D Layout & EM Visualizer…", "ui_layout_3d");
    addCoreTool("SI Eye, TDR & Pre/Post PEX…", "ui_si_eye_analyzer");
    addCoreTool("Physics Visualizer…", "ui_physics_visualizer");
    addCoreTool("Manual Full-Custom SoC Builder…", "ui_manual_soc_workbench");
    toolsMenu_->addSeparator();
    toolsMenu_->addAction("Netlist as Verilog…", this, [this] { runForm("netlist_verilog", context()); });
    toolsMenu_->addAction("Characterize Cell…", this, [this] { runForm("lib_characterize", context()); });
    toolsMenu_->addAction("Characterize Variation…", this, [this] { runForm("lib_variation", context()); });
    toolsMenu_->addSeparator();
    QMenu* moreWorkbenches = toolsMenu_->addMenu("More Workbenches");
    const auto addToolSubmenu = [this, moreWorkbenches](const char* title, std::initializer_list<std::pair<const char*, const char*>> items) {
        QMenu* sub = moreWorkbenches->addMenu(QString::fromUtf8(title).replace("&", "&&"));
        for (const auto& [label, cmdName] : items) {
            const char* cmd = cmdName;
            QAction* a = sub->addAction(QString::fromUtf8(label).replace("&", "&&"), this, [this, cmd] { session_.call(cmd); });
            a->setProperty("api", cmd);
        }
    };
    addToolSubmenu("Analog & Simulation", {
        {"Simulator Launcher…", "ui_sim_launcher"},
        {"Direct Plot…", "ui_direct_plot"},
        {"Full Calculator…", "ui_calculator"},
        {"Transient Presets…", "ui_tran_presets"},
        {"Testbench Summary…", "ui_testbench_summary"},
        {"Corner Performance…", "ui_corner_perf"},
        {"Optimizer…", "ui_optimizer"},
        {"Exploration & Variations…", "ui_exploration_form"},
        {"Trace Info & RF Circles…", "ui_trace_info"},
        {"Wave Table…", "ui_wave_table"},
        {"RF / EM Co-Design…", "ui_rf_em_codesign"},
        {"2.5D / 3D Layout & EM Visualizer…", "ui_layout_3d"},
        {"SI Eye, TDR & Pre/Post PEX…", "ui_si_eye_analyzer"},
        {"Physics Visualizer…", "ui_physics_visualizer"},
        {"Analog Schematic Assist…", "ui_analog_assist"},
        {"BiCMOS / RF Kit Checks…", "ui_rf_kit_check"},
    });
    addToolSubmenu("Timing & Constraints", {
        {"SDC Constraint Form…", "ui_constraint_form"},
        {"SDC Constraints Table…", "ui_constraint_table"},
        {"Path Categories…", "ui_path_categories"},
        {"Timing Diagram…", "ui_timing_diagram"},
        {"Clock Graph…", "ui_clock_graph"},
        {"Cross-Domain LCM Axis…", "ui_clock_lcm"},
        {"Path Comparison (GBA vs PBA)…", "ui_path_compare"},
        {"Path Delay Profile…", "ui_path_delay_profile"},
        {"Metric Histogram…", "ui_metric_histogram"},
        {"MMMC Configuration…", "ui_mmmc_editor"},
        {"Timing Analysis Driver…", "ui_timing_driver"},
        {"Clock & Crossing Views…", "ui_cdc_views"},
        {"Hierarchical Timing Budgets…", "ui_timing_budget"},
        {"SI & Waveform-Aware Delay…", "ui_si_delay"},
        {"Retiming & Boundary Opt…", "ui_retiming_view"},
    });
    addToolSubmenu("Physical & Floorplan", {
        {"Layout Canvas Chrome…", "ui_layout_chrome"},
        {"Visual Modes…", "ui_visual_modes"},
        {"Flylines…", "ui_flylines"},
        {"Channel Congestion…", "ui_channel_congestion"},
        {"Hierarchy Browser…", "ui_hierarchy_browser"},
        {"Manual Full-Custom SoC Builder…", "ui_manual_soc_workbench"},
        {"2.5D / 3D Layout & EM Visualizer…", "ui_layout_3d"},
        {"RTL Cross-Probe…", "ui_rtl_xprobe"},
        {"Placement Assistant…", "ui_placement_assist"},
        {"Manual ECO Buffer…", "ui_eco_buffer"},
        {"3D-IC Stacking & Keep-Outs…", "ui_three_dic"},
        {"Shift-Left Local DRC…", "ui_local_drc"},
        {"Rule Deck Editor & Diff…", "ui_rule_deck"},
        {"Power Integrity & EM…", "ui_power_integrity"},
        {"Physical Verification Workbench…", "ui_phys_verify_wb"},
        {"Open PDK Flow Config…", "ui_flow_config"},
    });
    addToolSubmenu("Power & UPF", {
        {"Power Intent & PST…", "ui_power_intent"},
        {"Power-Intent Diagram…", "ui_power_diagram"},
        {"PG Pattern & UPF View…", "ui_pg_pattern"},
        {"Voltage Areas…", "ui_voltage_areas"},
        {"Low-Power Cell Kit…", "ui_lp_cells"},
        {"Low-Power Rule Checker…", "ui_upf_violations"},
        {"Low-Power Connectivity Analyze…", "ui_upf_analyze"},
        {"Power-Aware Debug…", "ui_power_debug"},
        {"Low-Power Optimization…", "ui_lp_opt"},
    });
    addToolSubmenu("Verification & Debug", {
        {"Issue & Waiver Browser…", "ui_issue_browser"},
        {"Static ERC…", "ui_static_erc"},
        {"Flow Gates…", "ui_flow_gates"},
        {"Equivalence Debug…", "ui_equiv_debug"},
        {"Equivalence Gate Manager…", "ui_equiv_managers"},
        {"Schematic Fault Overlay…", "ui_fault_overlay"},
        {"Scan / DFT View…", "ui_scan_dft_view"},
        {"ATPG Workbench…", "ui_atpg_workbench"},
        {"ECO Workbench…", "ui_eco_workbench"},
        {"RTL Debug Cockpit…", "ui_rtl_debug_cockpit"},
        {"Virtual FPGA Workbench…", "ui_fpga_workbench"},
        {"Lint Cockpit…", "ui_lint_cockpit"},
        {"Transaction Analyzer…", "ui_txn_analyzer"},
        {"Protocol Decoders…", "ui_protocol_decoder"},
        {"Functional Safety…", "ui_func_safety"},
        {"Verification Manager…", "ui_verif_manager"},
        {"Verification Plan (vPlan)…", "ui_vplan"},
    });
    addToolSubmenu("Automation & Workspace", {
        {"Design Assistant…", "ui_design_assistant"},
        {"Object Property Inspector…", "ui_object_inspector"},
        {"Bus Alias Manager…", "ui_bus_alias"},
        {"User Tables…", "ui_user_tables"},
        {"Query Panel…", "ui_query_panel"},
        {"Script Editor & Command Search…", "ui_script_search"},
        {"Scripting Extension Registry…", "ui_script_parity"},
        {"Python API Hooks…", "ui_python_hooks"},
    });
    optionsMenu_ = new QMenu("&Options", this);
    themeMenu_ = optionsMenu_->addMenu("Appearance");
    auto* group = new QActionGroup(this);
    for (Theme::Mode m : {Theme::Mode::Auto, Theme::Mode::Light, Theme::Mode::Dark}) {
        const QString name = Theme::modeName(m);
        QAction* a = themeMenu_->addAction(name == "auto" ? "Match the system" : name == "light" ? "Light" : "Dark", this, [this, name] {
            session_.call("ui_theme", {{"mode", name}});
        });
        a->setCheckable(true);
        a->setData(name);
        a->setChecked(m == Theme::mode());
        group->addAction(a);
    }
    optionsMenu_->addAction("EDA Tools…", this, [this] { session_.call("ui_help", {{"topic", "tools"}}); });
    optionsMenu_->addAction("Keyboard Shortcuts…", this, [this] { session_.call("ui_shortcuts", {{"show", true}}); });
    viewMenu_ = new QMenu("&Window", this);
    viewMenu_->addAction("Side Panel", QKeySequence("Ctrl+B"), this, [this] { panels_->setVisible(!panels_->isVisible()); });
    viewMenu_->addAction("View Settings…", this, [this] { showViewSettings(); });
    viewMenu_->addAction("Next Tab", QKeySequence("Ctrl+]"), this, [this] {
        if (tabs_->count() > 1) tabs_->setCurrentIndex((tabs_->currentIndex() + 1) % tabs_->count());
    });
    viewMenu_->addAction("Previous Tab", QKeySequence("Ctrl+["), this, [this] {
        if (tabs_->count() > 1) tabs_->setCurrentIndex((tabs_->currentIndex() + tabs_->count() - 1) % tabs_->count());
    });
    viewMenu_->addAction("Move Tab to Other Split", QKeySequence("Ctrl+\\"), this, [this] {
        QTabWidget* tw = activeTabs_ ? activeTabs_ : tabs_;
        moveTabToSplit(tw, tw->currentIndex());
    });
    viewMenu_->addAction("Unsplit", this, [this] { unsplit(); });
    viewMenu_->addAction("Reset Layout", this, [this] { resetLayout(); });
    viewMenu_->addSeparator();
    for (int k = 0; k < (int)kStageNames.size(); ++k) {
        const QString name = kStageNames[k];
        viewMenu_->addAction(k == 1 ? QString("RTL") : name.left(1).toUpper() + name.mid(1), QKeySequence(QString("Ctrl+%1").arg(k + 1)), this, [this, k] { showStage(k); });
    }
    helpMenu_ = new QMenu("&Help", this);
    helpMenu_->addAction("Welcome and Starter Projects", this, [this] { session_.call("ui_onboarding", {{"show_banner", true}}); });
    helpMenu_->addAction("Learn", this, [this] { session_.call("lesson_show"); });
    helpMenu_->addAction("Physics Visualizer…", this, [this] { session_.call("ui_physics_visualizer"); });
    helpMenu_->addAction("2.5D / 3D Layout Visualizer…", this, [this] { session_.call("ui_layout_3d"); });
    helpMenu_->addAction("SI Eye, TDR, PEX Analyzer…", this, [this] { session_.call("ui_si_eye_analyzer"); });
    helpMenu_->addAction("Virtual FPGA Workbench…", this, [this] { session_.call("ui_fpga_workbench"); });
    helpMenu_->addAction("Manual Full-Custom SoC Builder…", this, [this] { session_.call("ui_manual_soc_workbench"); });
    helpMenu_->addAction("User Guide", this, [this] { session_.call("ui_help", {{"topic", "guide"}}); });
    helpMenu_->addAction("Command Reference", this, [this] { session_.call("ui_help", {{"topic", "api"}}); });
    helpMenu_->addSeparator();
    helpMenu_->addAction("Check for Updates…", this, [this] { session_.call("ui_update_check", {{"check", true}}); });
    helpMenu_->addAction("About OpenVLSI", this, [this] { session_.call("ui_help", {{"topic", "about"}}); });
    goMenu_ = nullptr;

    viewSettingsStore_ = std::make_unique<ViewSettingsStore>(ViewSettingsStore::fromWorkspaceFile(session_.workspaceFile()));
    viewSettingsDialog_ = new QDialog(this);
    viewSettingsDialog_->setWindowTitle("View Settings");
    viewSettingsDialog_->resize(820, 480);
    auto* vsLayout = new QVBoxLayout(viewSettingsDialog_);
    vsLayout->setContentsMargins(6, 6, 6, 6);
    viewSettings_ = new ViewSettingsPanel(viewSettingsStore_.get(), viewSettingsDialog_);
    viewSettings_->setSession(&session_);
    vsLayout->addWidget(viewSettings_);
    viewTargets_.push_back(std::make_unique<LayoutViewTarget>(*this));
    viewTargets_.push_back(std::make_unique<SchematicViewTarget>(*this));
    viewTargets_.push_back(std::make_unique<WaveformViewTarget>(*this));
    for (auto& target : viewTargets_) viewSettings_->registerTarget(target.get());
    addViewSettingsCommands(session_, viewSettingsStore_.get(), viewSettings_);
    session_.addCommand({"view_settings_show", "Opens the unified View Settings panel, optionally selecting a canvas.",
                         cmd::object({}, {{"canvas", cmd::param("string", "canvas id: layout, schematic, or waveform")}}),
                         [this](cmd::Context&, const QJsonObject& a) {
                             showViewSettings(a.value("canvas").toString());
                             return QJsonValue(viewSettings_->activeCanvas());
                         },
                         true});
    session_.addCommand({"ui_onboarding", "Focuses the Start tab's onboarding and starter projects view; optionally resets or dismisses the first-run welcome banner.",
                         cmd::object({}, {{"show_banner", cmd::param("boolean", "true to show the welcome banner, false to dismiss it")}}),
                         [this](cmd::Context&, const QJsonObject& a) {
                             tabs_->setCurrentWidget(start_);
                             if (onboarding_) {
                                 if (a.contains("show_banner")) onboarding_->setBannerDismissed(!a.value("show_banner").toBool());
                                 onboarding_->refresh();
                             }
                             return session_.call("onboarding_status").value;
                         },
                         true});

    session_.addCommand({"ui_layout_reset", "Resets the main window splitters and side/bottom panels to their default layout.",
                         cmd::object({}),
                         [this](cmd::Context&, const QJsonObject&) {
                             resetLayout();
                             return QJsonValue(true);
                         },
                         true});
    session_.addCommand({"ui_split_view", "Moves an open tab into the side-by-side split pane (or back to the primary pane, or unsplits all tabs) so Schematic, Layout, and Waveforms can be viewed together.",
                         cmd::object({}, {{"tab", cmd::param("string", "tab title (substring match) or 0-based index; default active tab")},
                                          {"side", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"right", "left", "unsplit"}}, {"description", "target split pane: right, left, or unsplit (default right)"}}}}),
                         [this](cmd::Context&, const QJsonObject& a) {
                             const QString side = a.value("side").toString("right");
                             if (side == "unsplit") {
                                 unsplit();
                                 return QJsonValue(QJsonObject{{"split", false}, {"left_tabs", tabs_->count()}, {"right_tabs", splitTabs_->count()}});
                             }
                             QTabWidget* src = side == "left" ? splitTabs_ : tabs_;
                             int idx = src->currentIndex();
                             if (a.contains("tab")) {
                                 const QString q = a["tab"].toString();
                                 bool okInt = false;
                                 const int asInt = q.toInt(&okInt);
                                 if (okInt && asInt >= 0 && asInt < src->count()) {
                                     idx = asInt;
                                 } else {
                                     idx = -1;
                                     for (int k = 0; k < src->count(); ++k)
                                         if (src->tabText(k).contains(q, Qt::CaseInsensitive)) { idx = k; break; }
                                 }
                             }
                             if (idx < 0 || !moveTabToSplit(src, idx))
                                 throw std::runtime_error("cannot move that tab to the " + side.toStdString() + " split");
                             return QJsonValue(QJsonObject{{"split", isSplit()}, {"left_tabs", tabs_->count()}, {"right_tabs", splitTabs_->count()}});
                         },
                         true});
    addUiCommands(session_, *this);
    api_ = new ApiServer(session_, this);
    if (!api_->listening()) qWarning("OpenVLSI API: %s", qPrintable(api_->error()));

    // Compact live status bar: last command outcome, running jobs counter, and local API endpoint
    statusBar()->setSizeGripEnabled(false);
    auto makeStatusButton = [this](const QString& text, const QString& tip) {
        auto* b = new QToolButton(statusBar());
        b->setAutoRaise(true);
        b->setText(text);
        b->setToolTip(tip);
        b->setCursor(Qt::PointingHandCursor);
        return b;
    };
    statusCmd_ = makeStatusButton("Ready", "Last command outcome (click to open Commands)");
    statusCmd_->setAccessibleName("Last command status");
    connect(statusCmd_, &QToolButton::clicked, this, [this] {
        showConsole(true);
        bottom_->setCurrentWidget(ciw_);
    });
    statusJobs_ = makeStatusButton("Jobs: idle", "Background EDA jobs (click to open Jobs)");
    statusJobs_->setAccessibleName("Running jobs status");
    connect(statusJobs_, &QToolButton::clicked, this, [this] { showJobs(); });
    const QString apiShort = api_->listening() ? QFileInfo(api_->endpoint()).fileName() : QString("off");
    statusApi_ = makeStatusButton("API: " + apiShort,
                                  api_->listening() ? ("Local JSON/MCP socket: " + api_->endpoint() + " (click to copy)") : QString("Local API server is not listening"));
    statusApi_->setAccessibleName("API endpoint status");
    connect(statusApi_, &QToolButton::clicked, this, [this] {
        if (!api_ || !api_->listening()) return;
        if (QClipboard* cb = QGuiApplication::clipboard()) cb->setText(api_->endpoint());
        statusBar()->showMessage("Copied API endpoint: " + api_->endpoint(), 2500);
    });
    statusUpdate_ = makeStatusButton("", "A newer OpenVLSI release is available (click to review and install)");
    statusUpdate_->setAccessibleName("Update available");
    statusUpdate_->setProperty("api", "ui_update_check");
    statusUpdate_->setVisible(false);
    connect(statusUpdate_, &QToolButton::clicked, this, [this] { session_.call("ui_update_check", {{"visible", true}, {"check", false}}); });
    statusBar()->addWidget(statusCmd_, 1);
    statusBar()->addPermanentWidget(statusUpdate_);
    statusBar()->addPermanentWidget(statusJobs_);
    statusBar()->addPermanentWidget(statusApi_);

    updater_ = new Updater(this);
    updateDialog_ = new UpdateDialog(updater_, &session_, this);
    const auto syncUpdatePill = [this] {
        if (!statusUpdate_ || !updater_) return;
        const ReleaseInfo& rel = updater_->latestRelease();
        const bool show = updater_->updateAvailable() && rel.found &&
                          Updater::compareVersions(rel.version, updater_->skippedVersion()) != 0;
        if (show) {
            const Theme& t = Theme::current();
            statusUpdate_->setText("Update " + rel.tagName);
            statusUpdate_->setStyleSheet(QString("QToolButton { border: none; padding: 1px 8px; font-weight: 600; color: %1; }").arg(t.via.name()));
        }
        statusUpdate_->setVisible(show);
    };
    connect(updater_, &Updater::checkFinished, this, [syncUpdatePill](bool, const ReleaseInfo&, const QString&) { syncUpdatePill(); });
    if (updater_->shouldAutoCheckNow()) {
        QTimer::singleShot(3000, this, [this] {
            if (updater_) updater_->checkForUpdates(false);
        });
    }
    connect(&session_, &Session::called, this, [this](const QString& name, const QJsonObject&, const cmd::Result& r, bool readOnly) {
        if (!statusCmd_ || (readOnly && session_.depth() > 0)) return;
        const Theme& t = Theme::current();
        if (r.ok) {
            statusCmd_->setText("✓ " + name);
            statusCmd_->setStyleSheet(QString("color: %1;").arg(t.muted.name()));
        } else {
            QString err = r.error;
            if (err.size() > 90) err = err.left(87) + "…";
            statusCmd_->setText("✗ " + name + ": " + err);
            statusCmd_->setStyleSheet(QString("color: %1;").arg(t.fail.name()));
        }
    });
    connect(jobs_, &JobsPanel::runningChanged, this, [this](int n) {
        if (!statusJobs_) return;
        const Theme& t = Theme::current();
        statusJobs_->setText(n ? QString("Jobs: %1 running").arg(n) : QString("Jobs: idle"));
        statusJobs_->setStyleSheet(QString("color: %1;").arg(n ? t.via.name() : t.muted.name()));
    });
    bindActions(this, {{"New Library…", "library_create"}, {"New Cell…", "cell_create"}, {"New View…", "view_create"}, {"Open Cellview…", "editor_open"},
                       {"Import Netlist…", "netlist_import"}, {"Import GDS…", "layout_import_gds"}, {"Export GDS…", "layout_export_gds"}, {"Install PDK…", "pdk_install"}, {"Install PDK Cells…", "pdk_install_cells"},
                       {"Install Kit Devices…", "kit_install"}, {"New Process Kit…", "kit_create"}, {"Edit Process Kit…", "kit_view"}, {"Check Process Kit…", "kit_check"},
                       {"Close Tab", "ui_tab_close"}, {"Quit", "ui_quit"}, {"Command Palette", "api_list"}, {"Command Window", "ui_console"}, {"Jobs", "ui_jobs"}, {"Tcl Console", "console_open"}, {"Python Console", "console_open"}, {"Run DRC…", "verify_drc"},
                       {"Run LVS…", "verify_lvs"}, {"Ship It…", "ship_view"}, {"Netlist as Verilog…", "netlist_verilog"}, {"Characterize Cell…", "lib_characterize"}, {"Characterize Variation…", "lib_variation"}, {"EDA Tools…", "ui_help"}, {"Keyboard Shortcuts…", "ui_shortcuts"},
                       {"Welcome and Starter Projects", "ui_onboarding"}, {"Learn", "lesson_show"}, {"Physics Visualizer…", "ui_physics_visualizer"}, {"2.5D / 3D Layout Visualizer…", "ui_layout_3d"}, {"SI Eye, TDR, PEX Analyzer…", "ui_si_eye_analyzer"}, {"Virtual FPGA Workbench…", "ui_fpga_workbench"}, {"Manual Full-Custom SoC Builder…", "ui_manual_soc_workbench"}, {"User Guide", "ui_help"}, {"Command Reference", "ui_help"}, {"Check for Updates…", "ui_update_check"}, {"About OpenVLSI", "ui_help"}, {"Side Panel", "ui_panel"}, {"View Settings…", "view_settings_show"}, {"Next Tab", "ui_tab_select"}, {"Previous Tab", "ui_tab_select"}, {"Move Tab to Other Split", "ui_split_view"}, {"Unsplit", "ui_split_view"}, {"Reset Layout", "ui_layout_reset"}, {"Design", "ui_stage"},
                       {"RTL", "ui_stage"}, {"Simulate", "ui_stage"}, {"Implement", "ui_stage"}, {"Verify", "ui_stage"}, {"Test", "ui_stage"}, {"Library Manager", "ui_library_manager"},
                       {"Match the system", "ui_theme"}, {"Light", "ui_theme"}, {"Dark", "ui_theme"}});
    // A document in a tab of its own (the guide, the command reference, ...): one tab a title, shown again when asked again
    const auto showDocument = [this](const QString& title, const QString& markdown) {
        for (int k = 0; k < tabs_->count(); ++k)
            if (tabs_->widget(k)->objectName() == "document:" + title) {
                static_cast<QTextBrowser*>(tabs_->widget(k))->setMarkdown(markdown);
                tabs_->setCurrentIndex(k);
                return;
            }
        auto* doc = new QTextBrowser(this);
        doc->setObjectName("document:" + title);
        doc->setOpenExternalLinks(true);
        doc->setMarkdown(markdown);
        const int at = tabs_->addTab(doc, icons::get("view"), title);
        wireTabCloseButton(tabs_, at, doc);
        tabs_->setCurrentIndex(at);
    };
    session_.addCommand({"ui_help", "Shows a document in a tab: the user guide, the command reference (every command and its parameters), about (the "
                                    "version and the EDA tools it found) or tools (the tools alone, where each was found). Returns its title.",
                         cmd::object({{"topic", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"guide", "api", "about", "tools"}}, {"description", "which"}}}}),
                         [this, showDocument](cmd::Context&, const QJsonObject& a) {
                             const QString topic = a["topic"].toString();
                             QString title, text;
                             if (topic == "guide") {
                                 QFile f(":/docs/guide.md");
                                 if (!f.open(QIODevice::ReadOnly)) throw std::runtime_error("this build carries no user guide (docs/guide.md)");
                                 title = "User Guide", text = QString::fromUtf8(f.readAll());
                             } else if (topic == "api") {
                                 title = "Command Reference", text = apiReference(session_);
                             } else {
                                 QString tools = "| Tool | What it does | Version | Found at |\n|---|---|---|---|\n";
                                 for (const auto& t : session_.call("flow_tools", {{"testing", true}}).value.toArray()) {
                                     const QJsonObject o = t.toObject();
                                     tools += "| " + o["name"].toString() + " | " + o["about"].toString() + " | " + o["version"].toString().section('\n', 0, 0).left(40) + " | " + (o["found"].toBool() ? "`" + o["path"].toString() + "`" : QString("**not found**")) + " |\n";
                                 }
                                 title = topic == "about" ? "About OpenVLSI" : "EDA Tools";
                                 text = topic == "about" ? "# OpenVLSI v" + Updater::currentVersion() + "\n\nOpen-source analog, digital, and mixed-signal VLSI CAD suite: TreeSPICE simulates, and Yosys, OpenROAD, "
                                                           "KLayout, Verilator, and Icarus are its backends.\n\nInstall mode: `" + Updater::detectInstallMode() + "` (" + Updater::currentPlatform() + "/" + Updater::currentArch() + ")\n\nWorkspace: `" + QString::fromStdString(session_.workspace().file()) +
                                                           "`\n\n## EDA tools\n\n" + tools
                                                         : "# EDA tools\n\nWhere OpenVLSI found each tool (`scripts/setup_eda_tools.sh` installs them under ~/eda).\n\n" + tools;
                             }
                             showDocument(title, text);
                             return QJsonValue(title);
                         }});
    session_.addCommand({"update_status", "Returns current app version, install mode, update preferences, and latest known GitHub release.",
                         cmd::object({}, {}),
                         [this](cmd::Context&, const QJsonObject&) { return updater_->statusJson(); }, true});
    session_.addCommand({"update_prefs", "Configures automatic update checks, pre-release channel inclusion, or a skipped version.",
                         cmd::object({}, {
                             {"auto_check", cmd::param("boolean", "check GitHub Releases on startup (max once per 24h)")},
                             {"include_prereleases", cmd::param("boolean", "include GitHub pre-releases in update checks")},
                             {"skipped_version", cmd::param("string", "version string to mute in the status bar pill (empty to clear)")},
                         }),
                         [this, syncUpdatePill](cmd::Context&, const QJsonObject& a) {
                             if (a.contains("auto_check")) updater_->setAutoCheckEnabled(a["auto_check"].toBool());
                             if (a.contains("include_prereleases")) updater_->setIncludePrereleases(a["include_prereleases"].toBool());
                             if (a.contains("skipped_version")) updater_->setSkippedVersion(a["skipped_version"].toString());
                             if (updateDialog_) updateDialog_->refreshUi();
                             syncUpdatePill();
                             return updater_->statusJson();
                         }, true});
    session_.addCommand({"update_check", "Checks GitHub Releases for a newer OpenVLSI version (or evaluates inline releases_json offline).",
                         cmd::object({}, {
                             {"releases_json", cmd::param("string", "optional GitHub Releases JSON payload for offline evaluation")},
                             {"include_prereleases", cmd::param("boolean", "override pre-release channel setting for this check")},
                             {"platform", cmd::param("string", "optional target platform override (macos, linux)")},
                             {"arch", cmd::param("string", "optional target architecture override (arm64, x86_64)")},
                             {"feed_url", cmd::param("string", "optional HTTPS GitHub Releases API URL")},
                         }),
                         [this, syncUpdatePill](cmd::Context&, const QJsonObject& a) {
                             const bool pre = a.contains("include_prereleases") ? a["include_prereleases"].toBool() : updater_->includePrereleases();
                             if (a.contains("releases_json")) {
                                 const QString plat = a.contains("platform") ? a["platform"].toString() : Updater::currentPlatform();
                                 const QString arch = a.contains("arch") ? a["arch"].toString() : Updater::currentArch();
                                 const QJsonObject out = updater_->evaluateFeedJson(a["releases_json"].toString().toUtf8(), pre, plat, arch);
                                 if (updateDialog_) updateDialog_->refreshUi();
                                 syncUpdatePill();
                                 return QJsonValue(out);
                             }
                             updater_->checkForUpdates(true, a["feed_url"].toString());
                             return QJsonValue(updater_->statusJson());
                         }, true});
    session_.addCommand({"ui_update_check", "Opens or hides the Check for Updates dialog (optionally starting a live GitHub Releases check).",
                         cmd::object({}, {
                             {"visible", cmd::param("boolean", "show (default true) or hide the update dialog")},
                             {"check", cmd::param("boolean", "trigger a live update check when opening (default false)")},
                         }),
                         [this](cmd::Context&, const QJsonObject& a) {
                             const bool vis = !a.contains("visible") || a["visible"].toBool();
                             if (!vis) {
                                 if (updateDialog_) updateDialog_->hide();
                                 return QJsonValue(updater_->statusJson());
                             }
                             if (updateDialog_) {
                                 updateDialog_->refreshUi();
                                 updateDialog_->show();
                                 updateDialog_->raise();
                                 if (a["check"].toBool()) updateDialog_->triggerCheck();
                             }
                             return QJsonValue(updater_->statusJson());
                         }, true});
    session_.addCommand({"ui_shortcuts", "Every menu item with a keyboard shortcut in the menus now shown (the shared ones and the active tool's): menu, item, keys. "
                                         "show puts them in a tab too.",
                         cmd::object({}, {{"show", cmd::param("boolean", "show them in a tab (default false)")}}),
                         [this, showDocument](cmd::Context&, const QJsonObject& a) {
                             QJsonArray out;
                             QString table = "# Keyboard shortcuts\n\n| Menu | Item | Keys |\n|---|---|---|\n";
                             std::function<void(QMenu*, const QString&)> walk = [&](QMenu* m, const QString& path) {
                                 for (QAction* act : m->actions()) {
                                     if (act->menu()) {
                                         walk(act->menu(), path + " > " + act->text().remove('&'));
                                     } else if (!act->shortcut().isEmpty()) {
                                         const QString keys = act->shortcut().toString(QKeySequence::NativeText);
                                         out.append(QJsonObject{{"menu", path}, {"item", act->text()}, {"keys", keys}});
                                         table += "| " + path + " | " + act->text() + " | " + keys + " |\n";
                                     }
                                 }
                             };
                             for (QAction* act : menuBar()->actions())
                                 if (act->menu()) walk(act->menu(), act->text().remove('&'));
                             if (a["show"].toBool(false)) showDocument("Keyboard Shortcuts", table);
                             return QJsonValue(out);
                         },
                         true});
    // Script consoles, a tab each: Tcl inside the app, Python as the user's python3 on the app's socket
    const auto console = [this](const QString& language) {
        QPointer<Console>& c = consoles_[language];
        if (!c) c = new Console(session_, language, this);  // throws when it cannot start
        host(c);
        return c.data();
    };
    const QJsonObject kLanguage{{"type", "string"}, {"enum", QJsonArray{"tcl", "python"}}, {"description", "tcl or python"}};
    session_.addCommand({"console_open", "Opens a script console as a tab: Tcl (every command as `name -param value`, results as dicts and lists) or "
                                         "Python (`ov`, this app, every command a method). Returns the language.",
                         QJsonObject{{"type", "object"}, {"properties", QJsonObject{{"language", kLanguage}}}, {"required", QJsonArray{"language"}}},
                         [console](cmd::Context&, const QJsonObject& a) {
                             console(a["language"].toString());
                             return a["language"];
                         },
                         true});
    session_.addCommand({"console_eval", "Runs code in a script console (opened if need be), as if typed: returns what it printed and, in Tcl, its result; "
                                         "an error is the command's error.",
                         QJsonObject{{"type", "object"},
                                     {"properties", QJsonObject{{"language", kLanguage}, {"code", cmd::param("string", "the code; it may span lines")}}},
                                     {"required", QJsonArray{"language", "code"}}},
                         [console](cmd::Context&, const QJsonObject& a) { return QJsonValue(console(a["language"].toString())->evaluate(a["code"].toString())); }});
    // Every form's fields offer the workspace's values for them (a right click, completion): by the parameter's name, and its description
    // for files and folders
    CommandForm::setChoiceSource([this](const QString& command, const QString& param, const QJsonObject& schema, const QJsonObject& cur) {
        FieldChoices out;
        const auto names = [](const cmd::Result& r, const char* key = nullptr) {
            QStringList v;
            if (r.value.isObject()) v = r.value.toObject().keys();
            for (const auto& x : r.value.toArray()) v << (key ? x.toObject()[key].toString() : x.toString());
            v.removeAll(QString());
            v.removeDuplicates();
            return v;
        };
        const auto lib = [&](std::initializer_list<const char*> keys) {
            for (const char* k : keys)
                if (!cur[k].toString().isEmpty()) return cur[k].toString();
            return QString();
        };
        static const QStringList libraries = {"library", "masterLibrary", "master_library", "mapLibrary"};
        if (libraries.contains(param)) {
            out.values = names(session_.call("workspace_libraries"));
        } else if (param == "cell" || param == "mapCell") {
            if (const QString l = lib({param == "mapCell" ? "mapLibrary" : "library"}); !l.isEmpty()) out.values = names(session_.call("library_views", {{"library", l}}));
        } else if (param == "master" || param == "master_cell") {
            if (const QString l = lib({"masterLibrary", "master_library", "library"}); !l.isEmpty()) out.values = names(session_.call("library_views", {{"library", l}}));
        } else if ((param == "view" || param == "masterView" || param == "master_view" || param == "schematic") && !cur["cell"].toString().isEmpty()) {
            const QString l = param.startsWith("master") ? lib({"masterLibrary", "master_library", "library"}) : lib({"library"});
            const QString c = param.startsWith("master") ? cur[param == "masterView" ? "master" : "master_cell"].toString() : cur["cell"].toString();
            const QString type = viewType(command, param);
            for (const auto& v : session_.call("library_views", {{"library", l}}).value.toObject()[c].toArray())
                if (const QJsonObject o = v.toObject(); type.isEmpty() || o["type"] == type) out.values << o["view"].toString();
        } else if (param == "design") {
            out.values = names(session_.call("rtl_design_list"), "design");
        } else if (param == "flow_run") {
            out.values = names(session_.call("flow_list"), "run");
        } else if (param == "run") {
            const char* src = command.startsWith("test_") ? "test_list"
                            : command.startsWith("formal_") ? "formal_list"
                            : command == "dft_patterns" ? "flow_list"
                            : command.startsWith("dft_") ? "dft_list"
                            : command.startsWith("ship_") ? "flow_list"
                            : "verify_list";
            out.values = names(session_.call(src), "run");
        } else if ((param == "device" || (param == "type" && command.startsWith("layout_pcell_"))) && !cur["library"].toString().isEmpty()) {
            const QString make = command == "layout_pcell_res" ? "resistor" : command == "layout_pcell_cap" ? "capacitor" : command == "layout_device" ? QString() : "transistor";
            for (const auto& d : session_.call("layout_devices", {{"library", cur["library"].toString()}}).value.toArray())
                if (make.isEmpty() || d.toObject()["make"] == make) out.values << d.toObject()["name"].toString();
        } else if (param == "tech" || (param == "process" && command == "library_create")) {
            out.values = names(session_.call("layout_tech_get"));
        } else if (param == "kit" || param == "extends") {
            for (const auto& k : session_.call("kit_list").value.toArray())
                if (command != "kit_set" || k.toObject()["where"] != "built in") out.values << k.toObject()["name"].toString();
        } else if (param == "shuttle" || (param == "from" && command == "shuttle_save")) {
            out.values = names(session_.call("shuttle_list"), "name");
        } else if (param == "platform") {
            out.values = names(session_.call("flow_platforms"), "name");
        } else if ((param == "layer" || param == "metal" || param == "from") && !cur["library"].toString().isEmpty()) {
            out.values = names(session_.call("layout_layers", {{"library", cur["library"].toString()}}), "name");
        }
        static const QRegularExpression fileish(R"(\b(file|files|path|paths|directory|folder|gds|hex)\b)", QRegularExpression::CaseInsensitiveOption);
        if (out.values.isEmpty() && fileish.match(schema["description"].toString()).hasMatch()) {
            out.folder = schema["description"].toString().contains(QRegularExpression(R"(\b(directory|folder)\b)", QRegularExpression::CaseInsensitiveOption));
            out.file = !out.folder;
        }
        return out;
    });
    session_.addCommand({"ui_theme", "Sets the app's appearance: auto follows the system, or light or dark; returns the mode now in effect.",
                         cmd::object({{"mode", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"auto", "light", "dark"}}, {"description", "the appearance"}}}}),
                         [this](cmd::Context&, const QJsonObject& a) {
                             Theme::Mode m = Theme::Mode::Auto;
                             Theme::parseMode(a["mode"].toString(), &m);
                             Theme::apply(*qApp, m);
                             QSettings().setValue("theme", Theme::modeName(m));
                             for (QAction* action : themeMenu_->actions()) action->setChecked(action->data() == a["mode"].toString());
                             return QJsonValue(Theme::modeName(m));
                         },
                         true});
    session_.addCommand({"ui_tabs", "Lists the shell's open tabs in order, with the active one's index.", cmd::object({}),
                         [this](cmd::Context&, const QJsonObject&) {
                             QJsonArray titles;
                             for (const QString& t : tabTitles()) titles.append(t);
                             return QJsonValue(QJsonObject{{"tabs", titles}, {"active", tabs_->currentIndex()}});
                         },
                         true});
    session_.addCommand({"ui_show", "Shows a part of the window: the design or simulate panel, or the command window.",
                         cmd::object({{"part", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"design", "simulate", "console"}}, {"description", "what to show"}}}}),
                         [this](cmd::Context&, const QJsonObject& a) {
                             const QString p = a["part"].toString();
                             if (p == "console") showConsole(true);
                             else showStage(stageIndex(p));
                             return a["part"];
                         },
                         true});

    session_.addCommand({"ui_grab", "Saves a picture of the window to a PNG file, or of the dialog open in front of it, with the menu that is open; or of another window of the app's. Returns its size in pixels.",
                         cmd::object({{"path", cmd::param("string", "the PNG file to write")}}, {{"window", cmd::param("string", "part of that window's title")}}),
                         [this](cmd::Context&, const QJsonObject& a) {
                             QWidget* dialog = QApplication::activeModalWidget();
                             if (a.contains("window")) {
                                 dialog = nullptr;
                                 for (QWidget* w : QApplication::topLevelWidgets()) if (w->isVisible() && w->windowTitle().contains(a["window"].toString(), Qt::CaseInsensitive)) dialog = w;
                                 if (!dialog) throw std::invalid_argument("no window called " + a["window"].toString().toStdString());
                             }
                             QPixmap shot = dialog ? dialog->grab() : grab();
                             if (QWidget* menu = QApplication::activePopupWidget()) {  // an open menu is a window of its own, over it
                                 QPainter p(&shot);
                                 p.drawPixmap((dialog ? dialog : this)->mapFromGlobal(menu->mapToGlobal(QPoint(0, 0))), menu->grab());
                             }
                             if (!shot.save(a["path"].toString(), "PNG")) throw std::runtime_error("cannot write " + a["path"].toString().toStdString());
                             return QJsonValue(QJsonArray{shot.width(), shot.height()});
                         },
                         true});

    connect(Theme::notifier(), SIGNAL(changed()), this, SLOT(update()));
    connect(static_cast<ThemeNotifier*>(Theme::notifier()), &ThemeNotifier::changed, this, [this] { refreshIcons(); });
    connect(&session_, &Session::changed, this, [this] {
        if (projectStore_) projectStore_->refreshLibraries(true);
        refreshStart();
    });

    auto onTabChanged = [this](QTabWidget* tw) {
        activeTabs_ = tw;
        if (QWidget* tool = tw->currentWidget()) tool->setFocus(Qt::TabFocusReason);  // its keys work at once, without a click first
        rebuildMenus();
        updateCrumb();
        if (auto* m = qobject_cast<QMainWindow*>(current()); m && m->centralWidget()) m->centralWidget()->setFocus();
    };
    connect(tabs_, &QTabWidget::currentChanged, this, [onTabChanged, this] { onTabChanged(tabs_); });
    connect(splitTabs_, &QTabWidget::currentChanged, this, [onTabChanged, this] { if (splitTabs_->count() > 0) onTabChanged(splitTabs_); });
    connect(tabs_, &QTabWidget::tabBarClicked, this, [onTabChanged, this] { onTabChanged(tabs_); });
    connect(splitTabs_, &QTabWidget::tabBarClicked, this, [onTabChanged, this] { if (splitTabs_->count() > 0) onTabChanged(splitTabs_); });
    setWindowTitle("OpenVLSI");
    startWorkspace_->setText(session_.workspaceFile());
    // Qt's offscreen plugin reports a dummy 800x800 screen, narrower than the layout menus and waveform docks; size as a desktop.
    const QSize avail = QGuiApplication::platformName() == QLatin1String("offscreen") || !screen() ? QSize(1440, 900) : screen()->availableSize();
    resize(std::min(1360, avail.width()), std::min(860, avail.height()));
    showStage(0);
    showConsole(QSettings().value("console", false).toBool());  // (its button is on the rail; a first look at the app is not of a console)
    restoreLayout();
    refreshIcons();
    refreshStart();
    rebuildMenus();
    loadMenuItems();
    updateCrumb();
}

Shell::~Shell() {
    if (viewSettings_) {
        for (const auto& t : viewTargets_) viewSettings_->unregisterTarget(t->canvasId());
        viewSettings_->setStore(nullptr);
        viewSettings_->setSession(nullptr);
    }
    viewTargets_.clear();
    viewSettingsStore_.reset();
    if (design_) design_->setProjectStore(nullptr);
    if (simulate_) simulate_->setProjectStore(nullptr);
    if (ciw_) ciw_->libraryManager()->setProjectStore(nullptr);
    projectStore_.reset();
}

void Shell::showViewSettings(const QString& canvas) {
    if (!viewSettings_ || !viewSettingsDialog_) return;
    if (!canvas.isEmpty()) {
        QString err;
        if (!viewSettings_->setCanvas(canvas, &err)) ciw_->note(err, true);
    } else if (qobject_cast<ViewEditor*>(current())) {
        viewSettings_->setCanvas("schematic");
    } else if (qobject_cast<WaveformViewer*>(current())) {
        viewSettings_->setCanvas("waveform");
    } else if (qobject_cast<LayoutViewer*>(current())) {
        viewSettings_->setCanvas("layout");
    }
    viewSettings_->reload();
    viewSettingsDialog_->show();
    viewSettingsDialog_->raise();
    viewSettingsDialog_->activateWindow();
}

QWidget* Shell::current() const {
    QTabWidget* tw = (activeTabs_ && activeTabs_->count() > 0 && !activeTabs_->isHidden()) ? activeTabs_ : tabs_;
    QWidget* w = tw->currentWidget();
    return w == start_ ? nullptr : w;
}

bool Shell::isSplit() const { return splitTabs_ && !splitTabs_->isHidden() && splitTabs_->count() > 0; }

QStringList Shell::tabTitles() const {
    QStringList out;
    for (int k = 0; k < tabs_->count(); ++k) out << tabs_->tabText(k);
    if (splitTabs_)
        for (int k = 0; k < splitTabs_->count(); ++k) out << splitTabs_->tabText(k);
    return out;
}

QStringList Shell::menuTitles() const {
    QStringList out;
    for (QAction* a : menuBar()->actions()) out << a->text();
    return out;
}

void Shell::adopt(QWidget* tool) {
    auto* m = qobject_cast<QMainWindow*>(tool);
    if (!m) return;
    m->menuBar()->setNativeMenuBar(false);
    m->menuBar()->hide();
    m->statusBar()->setSizeGripEnabled(false);
    // A tool's keys work while its tab is the active one (a key like W belongs to whichever schematic you are in)
    for (QAction* a : m->findChildren<QAction*>()) {
        if (a->shortcut().isEmpty()) continue;
        a->setShortcutContext(Qt::WidgetWithChildrenShortcut);
        tool->addAction(a);
    }
}

void Shell::wireTabCloseButton(QTabWidget* bar, int index, QWidget* tool) {
    auto* close = new QToolButton(bar->tabBar());
    close->setObjectName("tabClose");
    close->setIcon(icons::get("close"));
    close->setIconSize({12, 12});
    close->setToolTip("Close this tab");
    close->setAccessibleName("Close " + bar->tabText(index));
    connect(close, &QToolButton::clicked, this, [this, bar, tool] { closeTabIn(bar, bar->indexOf(tool)); });
    bar->tabBar()->setTabButton(index, QTabBar::RightSide, close);
}

void Shell::host(QWidget* tool) {
    if (const int at = tabs_->indexOf(tool); at >= 0) {
        activeTabs_ = tabs_;
        tabs_->setCurrentIndex(at);
        return;
    }
    if (splitTabs_) {
        if (const int at = splitTabs_->indexOf(tool); at >= 0) {
            activeTabs_ = splitTabs_;
            splitTabs_->setCurrentIndex(at);
            return;
        }
    }
    if (qobject_cast<LibraryManager*>(tool)) {  // a floating palette of its own
        tool->show();
        tool->raise();
        return;
    }
    adopt(tool);
    tool->setProperty("glyph", iconOf(tool));
    const int index = tabs_->addTab(tool, icons::get(iconOf(tool)), tabTitle(tool));
    tabs_->setTabToolTip(index, crumbOf(tool));
    wireTabCloseButton(tabs_, index, tool);
    activeTabs_ = tabs_;
    tabs_->setCurrentIndex(index);
    if (qobject_cast<FlowRunView*>(tool) || qobject_cast<ExploreView*>(tool) || qobject_cast<FloorplanView*>(tool)) showStage(stageIndex("implement"));
    if (qobject_cast<FormalView*>(tool)) showStage(stageIndex("verify"));
    if (qobject_cast<PatternsView*>(tool) || qobject_cast<CoverageView*>(tool)) showStage(stageIndex("test"));
    if (qobject_cast<TestRunView*>(tool)) showStage(stageIndex("test"));
    if (qobject_cast<RtlEditor*>(tool)) showStage(stageIndex("rtl"));
    if (auto* e = qobject_cast<ViewEditor*>(tool)) noteRecent(e->library() + "/" + e->cell() + "/" + e->view());
    if (auto* a = qobject_cast<AdeExplorer*>(tool)) noteRecent(a->library() + "/" + a->cell() + "/" + a->view());
    if (auto* l = qobject_cast<LayoutViewer*>(tool)) noteRecent(l->library() + "/" + l->cell() + "/" + l->view());
    if (auto* r = qobject_cast<Verifier*>(tool)) noteRecent(r->library() + "/" + r->cell() + "/" + r->view());
    if (auto* n = qobject_cast<NetlistView*>(tool)) noteRecent(n->library() + "/" + n->cell() + "/" + n->view());
}

// Text typed and not saved: saved or let go, as the person says; false to stay
bool Shell::unsaved(QWidget* tool) {
    auto* rtl = qobject_cast<RtlEditor*>(tool);
    auto* text = qobject_cast<NetlistView*>(tool);
    return (rtl && rtl->modified()) || (text && text->modified());
}

bool Shell::mayClose(QWidget* tool) {
    if (discard_ || !unsaved(tool)) return true;
    auto* rtl = qobject_cast<RtlEditor*>(tool);
    auto* text = qobject_cast<NetlistView*>(tool);
    const auto answer = QMessageBox::question(this, "Unsaved text", tabTitle(tool) + " has changes that are not saved.", QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
    if (answer == QMessageBox::Save) {
        if (rtl) return rtl->save();
        text->save();  // saved, whether it compiles or not
    }
    return answer != QMessageBox::Cancel;
}

void Shell::closeTab(int index) { closeTabIn(tabs_, index); }

void Shell::closeTabIn(QTabWidget* bar, int index) {
    if (!bar) return;
    QWidget* w = bar->widget(index);
    if (!w || w == start_ || !mayClose(w)) return;
    bar->removeTab(index);
    w->deleteLater();
    if (bar == splitTabs_ && splitTabs_->count() == 0) {
        splitTabs_->hide();
        activeTabs_ = tabs_;
        rebuildMenus();
        updateCrumb();
    }
}

bool Shell::moveTabToSplit(QTabWidget* from, int index) {
    if (!from || !splitTabs_) return false;
    QWidget* w = from->widget(index);
    if (!w || w == start_) return false;
    QTabWidget* to = (from == tabs_) ? splitTabs_ : tabs_;
    const QIcon ic = from->tabIcon(index);
    const QString title = from->tabText(index);
    const QString tip = from->tabToolTip(index);
    from->removeTab(index);
    const int newIdx = to->addTab(w, ic, title);
    to->setTabToolTip(newIdx, tip);
    wireTabCloseButton(to, newIdx, w);
    if (to == splitTabs_) {
        const bool wasHidden = splitTabs_->isHidden();
        splitTabs_->show();
        if (wasHidden && tabSplit_) {
            const int total = std::max(800, tabSplit_->width());
            tabSplit_->setSizes({total / 2, total / 2});
        }
    } else if (splitTabs_->count() == 0) {
        splitTabs_->hide();
    }
    activeTabs_ = to;
    to->setCurrentIndex(newIdx);
    rebuildMenus();
    updateCrumb();
    return true;
}

void Shell::unsplit() {
    if (!splitTabs_) return;
    while (splitTabs_->count() > 0) moveTabToSplit(splitTabs_, 0);
    splitTabs_->hide();
    activeTabs_ = tabs_;
    rebuildMenus();
    updateCrumb();
}

void Shell::showTabContextMenu(QTabWidget* bar, const QPoint& pos) {
    if (!bar) return;
    const int idx = bar->tabBar()->tabAt(pos);
    if (idx < 0) return;
    const bool isStart = bar->widget(idx) == start_;
    QMenu menu(this);
    if (!isStart) {
        menu.addAction(bar == tabs_ ? "Move to Right Split" : "Move to Left Split", this, [this, bar, idx] { moveTabToSplit(bar, idx); });
        if (isSplit()) menu.addAction("Unsplit", this, [this] { unsplit(); });
        menu.addSeparator();
    }
    QAction* closeOne = menu.addAction("Close Tab", this, [this, bar, idx] { closeTabIn(bar, idx); });
    closeOne->setEnabled(!isStart);
    const int minClose = bar == tabs_ ? 1 : 0;
    QAction* closeOthers = menu.addAction("Close Other Tabs", this, [this, bar, idx, minClose] {
        for (int k = bar->count() - 1; k >= minClose; --k)
            if (k != idx) closeTabIn(bar, k);
    });
    closeOthers->setEnabled(bar->count() > (isStart ? 1 : minClose + 1));
    QAction* closeRight = menu.addAction("Close Tabs to the Right", this, [this, bar, idx] {
        for (int k = bar->count() - 1; k > idx; --k) closeTabIn(bar, k);
    });
    closeRight->setEnabled(idx + 1 < bar->count());
    QAction* closeAll = menu.addAction("Close All Tabs", this, [this, bar, minClose] {
        for (int k = bar->count() - 1; k >= minClose; --k) closeTabIn(bar, k);
    });
    closeAll->setEnabled(bar->count() > minClose);
    const QString crumb = !isStart ? crumbOf(bar->widget(idx)) : session_.workspaceFile();
    if (!crumb.isEmpty()) {
        menu.addSeparator();
        menu.addAction("Copy Path", this, [crumb] {
            if (QClipboard* cb = QGuiApplication::clipboard()) cb->setText(crumb);
        });
    }
    menu.exec(bar->tabBar()->mapToGlobal(pos));
}

bool Shell::eventFilter(QObject* obj, QEvent* event) {
    for (QTabWidget* bar : {tabs_, splitTabs_}) {
        if (!bar || obj != bar->tabBar()) continue;
        if (event->type() == QEvent::MouseButtonRelease) {
            auto* me = static_cast<QMouseEvent*>(event);
            if (me->button() == Qt::MiddleButton) {
                const int idx = bar->tabBar()->tabAt(me->pos());
                if (idx >= 0 && bar->widget(idx) != start_) {
                    closeTabIn(bar, idx);
                    return true;
                }
            }
        }
    }
    return QMainWindow::eventFilter(obj, event);
}

void Shell::saveLayout() {
    if (QGuiApplication::platformName() == QLatin1String("offscreen")) return;
    QSettings s;
    s.setValue("shell/geometry", saveGeometry());
    if (outer_) s.setValue("shell/outerSplitter", outer_->saveState());
    if (inner_) s.setValue("shell/innerSplitter", inner_->saveState());
    if (panels_) s.setValue("shell/sidePanel", !panels_->isHidden());
}

void Shell::restoreLayout() {
    if (QGuiApplication::platformName() == QLatin1String("offscreen")) return;
    QSettings s;
    if (const QByteArray geom = s.value("shell/geometry").toByteArray(); !geom.isEmpty()) restoreGeometry(geom);
    if (outer_)
        if (const QByteArray st = s.value("shell/outerSplitter").toByteArray(); !st.isEmpty()) outer_->restoreState(st);
    if (inner_)
        if (const QByteArray st = s.value("shell/innerSplitter").toByteArray(); !st.isEmpty()) inner_->restoreState(st);
    if (panels_ && s.contains("shell/sidePanel")) panels_->setVisible(s.value("shell/sidePanel", true).toBool());
}

void Shell::resetLayout() {
    unsplit();
    if (panels_) panels_->show();
    if (learn_) learn_->hide();
    showConsole(true);
    if (outer_) outer_->setSizes({250, 1000, 0});
    if (inner_) inner_->setSizes({640, 170});
    QSettings s;
    s.remove("shell/geometry");
    s.remove("shell/outerSplitter");
    s.remove("shell/innerSplitter");
    s.remove("shell/sidePanel");
}

void Shell::rebuildMenus() {
    menuBar()->clear();
    menuBar()->addMenu(fileMenu_);
    if (auto* m = qobject_cast<QMainWindow*>(current()))
        for (QAction* a : m->menuBar()->actions()) menuBar()->addAction(a);
    for (const auto& m : ownMenus_) if (m) menuBar()->addMenu(m);
    menuBar()->addMenu(toolsMenu_);
    menuBar()->addMenu(optionsMenu_);
    menuBar()->addMenu(viewMenu_);
    menuBar()->addMenu(helpMenu_);
}

static QString menuFile(const QString& workspace) { return QFileInfo(workspace).absolutePath() + "/" + QFileInfo(workspace).completeBaseName() + ".menus.json"; }

void Shell::loadMenuItems() {
    QFile f(menuFile(session_.workspaceFile()));
    if (!f.exists()) return;
    QJsonParseError e;
    const QJsonDocument d = f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll(), &e) : QJsonDocument();
    if (!d.isArray()) {
        ciw_->note(f.fileName() + " does not read: your own menu items are not shown", true);
        return;
    }
    menuItems_ = d.array();
    addMenuItems();
}

void Shell::saveMenuItems() {
    QSaveFile f(menuFile(session_.workspaceFile()));
    const QByteArray text = QJsonDocument(menuItems_).toJson();
    if (!f.open(QIODevice::WriteOnly) || f.write(text) != text.size() || !f.commit()) throw std::runtime_error("cannot write " + f.fileName().toStdString());
}

void Shell::addMenuItems() {
    for (const auto& a : menuActions_) delete a.data();
    menuActions_.clear();
    std::vector<QPointer<QMenu>> before;
    before.swap(ownMenus_);
    const std::map<QString, QMenu*> ours = {{"File", fileMenu_}, {"Tools", toolsMenu_}, {"Options", optionsMenu_}, {"Window", viewMenu_}, {"Help", helpMenu_}};
    for (const auto& v : menuItems_) {
        const QJsonObject item = v.toObject();
        const QString title = item["menu"].toString();
        if (title == "Right-click") {  // the window's, for the editors' right-click menus to take (itemsFor)
            auto* a = new QAction(item["text"].toString(), this);
            connect(a, &QAction::triggered, this, [this, item] { runMenuItem(item); });
            a->setProperty("rightClick", true);
            a->setProperty("api", item["command"]);
            if (!item["key"].toString().isEmpty()) a->setShortcut(QKeySequence(item["key"].toString()));
            addAction(a);
            menuActions_.push_back(a);
            continue;
        }
        QMenu* menu = ours.count(title) ? ours.at(title) : nullptr;
        for (const auto& m : ownMenus_) if (!menu && m->title() == title) menu = m;
        if (!menu) {
            menu = new QMenu(title, this);
            ownMenus_.push_back(menu);
        }
        QAction* a = menu->addAction(item["text"].toString(), this, [this, item] { runMenuItem(item); });
        a->setProperty("api", item["command"]);
        a->setToolTip(item["command"].toString() + " " + QString::fromUtf8(QJsonDocument(item["arguments"].toObject()).toJson(QJsonDocument::Compact)));
        if (!item["key"].toString().isEmpty()) a->setShortcut(QKeySequence(item["key"].toString()));
        menuActions_.push_back(a);
    }
    rebuildMenus();
    for (const auto& m : before) if (m) m->deleteLater();
}

void Shell::setMenuItem(const QJsonObject& item) {
    const auto refuse = [](const QString& why) { throw std::invalid_argument(why.toStdString()); };
    const QString menu = item["menu"].toString().trimmed(), text = item["text"].toString().trimmed(), key = item["key"].toString();
    if (menu.isEmpty() || text.isEmpty()) refuse("an item needs its menu's title and its own text");
    const cmd::Command* c = session_.registry().find(item["command"].toString());
    if (!c) refuse("no command '" + item["command"].toString() + "'");
    const QJsonObject known = c->params["properties"].toObject();
    for (const QString& k : item["arguments"].toObject().keys())
        if (!known.contains(k)) refuse(c->name + " takes no '" + k + "'");
    if (!key.isEmpty() && (QKeySequence(key).isEmpty() || QKeySequence(key)[0].key() == Qt::Key_unknown)) refuse("'" + key + "' is not a key, as Ctrl+Shift+1");
    QJsonArray next;
    bool placed = false;
    for (const auto& v : menuItems_) {
        const QJsonObject o = v.toObject();
        const bool same = o["menu"] == menu && o["text"] == text;
        if (!same && !key.isEmpty() && QKeySequence(o["key"].toString()) == QKeySequence(key)) refuse("'" + key + "' is " + o["menu"].toString() + " > " + o["text"].toString() + "'s");
        next.append(same ? item : o);
        placed = placed || same;
    }
    if (!placed) next.append(item);
    if (!key.isEmpty())
        for (QAction* a : findChildren<QAction*>())
            if (a->shortcut() == QKeySequence(key) && std::none_of(menuActions_.begin(), menuActions_.end(), [&](const auto& m) { return m == a; })) refuse("'" + key + "' is already " + QString(a->text()).remove('&') + "'s");
    menuItems_ = next;
    saveMenuItems();
    addMenuItems();
}

void Shell::removeMenuItem(const QString& menu, const QString& text) {
    QJsonArray next;
    for (const auto& v : menuItems_)
        if (v.toObject()["menu"] != menu || v.toObject()["text"] != text) next.append(v);
    if (next.size() == menuItems_.size()) throw std::invalid_argument("no item of yours '" + (menu + " > " + text).toStdString() + "'");
    menuItems_ = next;
    saveMenuItems();
    addMenuItems();
}

void Shell::runMenuItem(const QJsonObject& item) {
    // {library}, {cell} and {view} are the open cellview's, or the navigator's selection; {selection}, {instances} and {shapes} what is selected in it
    const QJsonObject here = context();
    const std::map<QString, QJsonArray> chosen = [&] {
        std::map<QString, QJsonArray> out{{"{selection}", {}}, {"{instances}", {}}, {"{shapes}", {}}};
        if (auto* e = qobject_cast<ViewEditor*>(current()))
            for (const auto& [kind, key] : e->selection()) {
                out["{selection}"].append(QJsonObject{{"kind", kind}, {"key", key}});
                if (kind == "instance") out["{instances}"].append(key);
            }
        if (auto* l = qobject_cast<LayoutViewer*>(current()))
            for (const int64_t id : l->selection()) out[id < 0 ? "{instances}" : "{shapes}"].append((double)std::abs(id));
        return out;
    }();
    QJsonObject args = item["arguments"].toObject();
    for (auto it = args.begin(); it != args.end(); ++it) {
        if (!it.value().isString()) continue;
        QString s = it.value().toString();
        if (const auto c = chosen.find(s); c != chosen.end()) {
            it.value() = c->second;
            continue;
        }
        for (const char* k : {"library", "cell", "view"}) s.replace("{" + QString(k) + "}", here[k].toString());
        it.value() = s;
    }
    const QString command = item["command"].toString();
    const cmd::Command* c = session_.registry().find(command);
    if (!c) return ciw_->note("no command '" + command + "'", true);
    bool lacks = false;
    for (const auto& r : c->params["required"].toArray()) lacks = lacks || !args.contains(r.toString()) || args[r.toString()] == "";
    if (item["form"].toBool() || lacks) {
        runForm(command, args);
        return;
    }
    if (c->params["properties"].toObject().contains("wait") && !args.contains("wait")) args["wait"] = false;
    if (!ciw_->runLine(command + " " + QString::fromUtf8(QJsonDocument(args).toJson(QJsonDocument::Compact)))) showConsole(true);
}

void Shell::refreshIcons() {
    for (int k = 0; k < (int)stages_.size(); ++k)
        stages_[k]->setIcon(icons::get(stages_[k]->property("glyph").toString(), stages_[k]->isChecked()));
    consoleButton_->setIcon(icons::get("console", consoleButton_->isChecked()));
    search_->setIcon(icons::get("command"));
    for (int k = 0; k < tabs_->count(); ++k)
        if (tabs_->widget(k) != start_) {
            tabs_->setTabIcon(k, icons::get(iconOf(tabs_->widget(k))));
            if (auto* b = qobject_cast<QToolButton*>(tabs_->tabBar()->tabButton(k, QTabBar::RightSide))) b->setIcon(icons::get("close"));
        }
    for (QWidget* w : findChildren<QWidget*>())  // what the stylesheet role changes on labels needs
        if (w->property("role").isValid()) { w->style()->unpolish(w); w->style()->polish(w); }
}

void Shell::noteRecent(const QString& path) {
    QSettings s;
    QStringList r = s.value("recent").toStringList();
    r.removeAll(path);
    r.prepend(path);
    while (r.size() > 8) r.removeLast();
    s.setValue("recent", r);
    refreshStart();
}

QStringList Shell::recentViews() const { return QSettings().value("recent").toStringList(); }

void Shell::refreshStart() {
    while (QLayoutItem* i = recentList_->takeAt(0)) {
        delete i->widget();
        delete i;
    }
    int shown = 0;
    for (const QString& path : recentViews()) {
        const QStringList p = path.split('/');
        if (p.size() != 3) continue;
        if (!session_.call("view_list", {{"library", p[0]}, {"cell", p[1]}}).ok) continue;  // gone from this workspace
        auto* b = new QPushButton(p[1] + " " + p[2] + "   " + p[0], start_);
        b->setProperty("api", "editor_open");
        b->setObjectName("linkButton");
        b->setCursor(Qt::PointingHandCursor);
        connect(b, &QPushButton::clicked, this, [this, p] {
            session_.call("editor_open", {{"library", p[0]}, {"cell", p[1]}, {"view", p[2]}});
        });
        recentList_->addWidget(b, 0, Qt::AlignLeft);
        ++shown;
    }
    if (!shown) {
        auto* none = new QLabel("The views you open appear here.", start_);
        none->setProperty("role", "muted");
        recentList_->addWidget(none);
    }
    if (onboarding_) onboarding_->refresh();
}

void Shell::updateCrumb() {
    QWidget* tool = current();
    crumb_->setText(tool ? crumbOf(tool) : QString());
    setWindowTitle(tool ? tabTitle(tool) + " — OpenVLSI" : "OpenVLSI");
}

void Shell::showStage(int stage) {
    panels_->setCurrentIndex(stage);
    panels_->show();
    if (stage == stageIndex("rtl")) rtl_->refresh();
    if (stage == stageIndex("implement")) implement_->refresh();
    if (stage == stageIndex("verify")) verify_->refresh();
    if (stage == stageIndex("test")) test_->refresh();
    for (int k = 0; k < (int)stages_.size(); ++k) stages_[k]->setChecked(k == stage);
    refreshIcons();
}

int Shell::stageIndex(const QString& name) const { return (int)kStageNames.indexOf(name); }

QString Shell::stageName() const { return kStageNames.value(panels_->currentIndex()); }

bool Shell::sidePanelVisible() const { return !panels_->isHidden(); }

void Shell::setSidePanelVisible(bool on) { panels_->setVisible(on); }

void Shell::showLibraryManager() {
    ciw_->libraryManager()->show();
    ciw_->libraryManager()->raise();
}

QWidget* Shell::railButton(const QString& stage) const {
    const int at = stageIndex(stage);
    return at < 0 || at >= (int)stages_.size() ? nullptr : stages_[at];
}

QWidget* Shell::consoleRailButton() const { return consoleButton_; }

QString Shell::apiEndpoint() const { return api_ && api_->listening() ? api_->endpoint() : QString(); }

void Shell::showConsole(bool on) {
    bottom_->setVisible(on);
    consoleButton_->setChecked(on);
    consoleButton_->setIcon(icons::get("console", on));
    QSettings().setValue("console", on);
}

bool Shell::consoleVisible() const { return !bottom_->isHidden(); }

void Shell::showJobs(const QString& job) {
    showConsole(true);
    bottom_->setCurrentWidget(jobs_);
    if (!job.isEmpty() && !jobs_->select(job)) throw std::invalid_argument("no job " + job.toStdString() + " among the latest");
}

QJsonObject Shell::context() const {
    QJsonObject c = design_->selection();
    if (auto* e = qobject_cast<ViewEditor*>(current())) c = {{"library", e->library()}, {"cell", e->cell()}, {"view", e->view()}};
    if (auto* a = qobject_cast<AdeExplorer*>(current())) c = {{"library", a->library()}, {"cell", a->cell()}, {"view", a->view()}};
    if (auto* l = qobject_cast<LayoutViewer*>(current())) c = {{"library", l->library()}, {"cell", l->cell()}, {"view", l->view()}};
    if (auto* r = qobject_cast<Verifier*>(current())) c = {{"library", r->library()}, {"cell", r->cell()}, {"view", r->view()}};
    if (auto* n = qobject_cast<NetlistView*>(current())) c = {{"library", n->library()}, {"cell", n->cell()}, {"view", n->view()}};
    if (auto* s = qobject_cast<ShipView*>(current()); s && s->of().contains("cell")) c = s->of();
    return c;
}

// Asks for the cell's name, offering the one chosen; makes the cell when there is none, the view, and opens it
void Shell::newView(const QString& type, const QJsonObject& where) {
    const QString lib = where["library"].toString();
    if (lib.isEmpty()) return void(QMessageBox::information(this, "New", "Choose a library in the Design panel first, or make one: File > New Library…"));
    bool ok = false;
    const QString cell = QInputDialog::getText(this, "New " + type + " in " + lib, "Cell:", QLineEdit::Normal, where["cell"].toString(), &ok).trimmed();
    if (!ok || cell.isEmpty()) return;
    const bool there = session_.call("cell_list", {{"library", lib}}).value.toArray().contains(cell);
    const cmd::Result r = there ? session_.call("view_create", {{"library", lib}, {"cell", cell}, {"type", type}}) : session_.call("cell_create", {{"library", lib}, {"cell", cell}, {"type", type}});
    if (!r.ok) return void(QMessageBox::warning(this, "New", r.error));
    session_.call("editor_open", {{"library", lib}, {"cell", cell}, {"view", type}});
}

bool Shell::runForm(const QString& command, const QJsonObject& offered) {
    const cmd::Command* c = session_.registry().find(command);
    if (!c) return false;
    QJsonObject prefill = offered;
    // The view in front may not be of the kind this works on (a check runs on a layout, asked for from the schematic): the cell's that is
    if (const QString type = viewType(command, "view"); prefill.contains("view") && !type.isEmpty()) {
        QStringList like;
        for (const auto& v : session_.call("library_views", {{"library", prefill["library"]}}).value.toObject()[prefill["cell"].toString()].toArray())
            if (const QJsonObject o = v.toObject(); o["type"] == type) like << o["view"].toString();
        if (!like.contains(prefill["view"].toString())) prefill["view"] = like.value(0);
    }
    // The workspace's only digital design, and its only built run, where one is asked for
    for (const auto& [param, list, key] : {std::tuple{"design", "rtl_design_list", "design"}, {"flow_run", "flow_list", "run"}}) {
        if (!c->readOnly && c->params["properties"].toObject().contains(param) && !prefill.contains(param) && !command.startsWith("rtl_design"))
            if (const QJsonArray all = session_.call(list).value.toArray(); all.size() == 1) {
                prefill[param] = all[0].toObject()[key];
                break;  // (one or the other)
            }
    }
    QJsonObject args;
    if (!c->params["properties"].toObject().isEmpty()) {
        CommandForm form(*c, prefill, this);
        auto* echo = new ActionEchoBar(ciw_->echoFormat(), &form);
        const auto syncEcho = [echo, command, &form] { echo->setCommand(command, form.previewArguments()); };
        connect(&form, &CommandForm::fieldsChanged, echo, syncEcho);
        connect(echo, &ActionEchoBar::formatChanged, ciw_, &Ciw::setEchoFormat);
        connect(ciw_, &Ciw::echoFormatChanged, echo, &ActionEchoBar::setFormat);
        syncEcho();
        form.setFooterWidget(echo);
        form.setRun([&](QJsonObject given) {
            // a run goes to the background (the Jobs tab follows it) unless the form says otherwise: waiting freezes the window
            if (c->params["properties"].toObject().contains("wait") && !given.contains("wait")) given["wait"] = false;
            QString error;
            const auto heard = connect(&session_, &Session::called, this, [&](const QString& name, const QJsonObject&, const cmd::Result& r, bool) { if (name == command) error = r.error; });
            QApplication::setOverrideCursor(Qt::WaitCursor);
            const bool ok = ciw_->runLine(command + " " + QString::fromUtf8(QJsonDocument(given).toJson(QJsonDocument::Compact)));
            QApplication::restoreOverrideCursor();
            disconnect(heard);
            return ok ? QString() : error.isEmpty() ? QString("it did not run: see Commands below") : error;
        });
        return form.exec() == QDialog::Accepted;
    }
    const bool ok = ciw_->runLine(command + " " + QString::fromUtf8(QJsonDocument(args).toJson(QJsonDocument::Compact)));
    if (!ok) showConsole(true);
    return ok;
}

CommandPalette* Shell::newPalette() {
    std::vector<CommandPalette::Entry> entries;
    for (const auto& l : session_.call("workspace_libraries").value.toArray()) {
        const QString lib = l.toString();
        const QJsonObject all = session_.call("library_views", {{"library", lib}}).value.toObject();
        entries.push_back(CommandPalette::Entry::object(lib, QString("library (%1 cells)").arg(all.size()), [this, lib] {
            showStage(stageIndex("design"));
            design_->select(lib, {}, {});
        }, "library"));
        for (auto c = all.begin(); c != all.end(); ++c) {
            const QString cell = c.key();
            entries.push_back(CommandPalette::Entry::object(cell, lib + "/" + cell + " (cell)", [this, lib, cell] {
                showStage(stageIndex("design"));
                design_->select(lib, cell, {});
            }, "cell"));
            for (const auto& v : c.value().toArray()) {
                const QString view = v.toObject()["view"].toString(), type = v.toObject()["type"].toString();
                if (type != "schematic" && type != "symbol" && type != "maestro" && type != "layout" && type != "verifier" && type != "config" && type != "extracted" && type != "veriloga") continue;
                entries.push_back(CommandPalette::Entry::view(cell + " " + view, lib + "/" + cell + "/" + view + " (" + type + ")", [this, lib, cell, view] {
                                       session_.call("editor_open", {{"library", lib}, {"cell", cell}, {"view", view}});
                                   }, type));
            }
        }
    }
    for (const cmd::Command* c : session_.registry().commands()) {
        const QString name = c->name;
        entries.push_back(CommandPalette::Entry::command(name, c->description, [this, name] { runForm(name, context()); }));
    }
    entries.push_back(CommandPalette::Entry::doc("User Guide", "Open the OpenVLSI user guide (Help > User Guide)", [this] { session_.call("ui_help", {{"topic", "guide"}}); }));
    entries.push_back(CommandPalette::Entry::doc("Command Reference", "Open the API reference for every command (Help > Command Reference)", [this] { session_.call("ui_help", {{"topic", "api"}}); }));
    entries.push_back(CommandPalette::Entry::doc("EDA Tools", "Show detected external EDA tools and paths", [this] { session_.call("ui_help", {{"topic", "tools"}}); }));
    entries.push_back(CommandPalette::Entry::doc("About OpenVLSI", "Version, workspace path, and detected EDA tools", [this] { session_.call("ui_help", {{"topic", "about"}}); }));
    entries.push_back(CommandPalette::Entry::doc("Check for Updates", "Check GitHub Releases for a newer OpenVLSI version", [this] { session_.call("ui_update_check", {{"visible", true}, {"check", true}}); }));
    entries.push_back(CommandPalette::Entry::doc("Keyboard Shortcuts", "List all active menu keyboard shortcuts", [this] { session_.call("ui_shortcuts", {{"show", true}}); }));
    entries.push_back(CommandPalette::Entry::setting("Appearance: Match the system", "Follow the system light/dark appearance", [this] { session_.call("ui_theme", {{"mode", "auto"}}); }));
    entries.push_back(CommandPalette::Entry::setting("Appearance: Light", "Switch to the light theme", [this] { session_.call("ui_theme", {{"mode", "light"}}); }));
    entries.push_back(CommandPalette::Entry::setting("Appearance: Dark", "Switch to the dark theme", [this] { session_.call("ui_theme", {{"mode", "dark"}}); }));
    entries.push_back(CommandPalette::Entry::setting("Toggle Side Panel", "Show or hide the left stage navigator", [this] { session_.call("ui_panel", {{"visible", !sidePanelVisible()}}); }));
    entries.push_back(CommandPalette::Entry::setting("Toggle Command Window", "Show or hide the bottom Commands, Jobs, and Work List panel", [this] { session_.call("ui_console", {{"visible", !consoleVisible()}}); }));
    entries.push_back(CommandPalette::Entry::setting("View Settings", "Configure visibility, selectability, colour, brightness, and hierarchy levels", [this] { session_.call("view_settings_show"); }));
    entries.push_back(CommandPalette::Entry::setting("Reset Layout", "Restore default side panel, tab area, and command window proportions", [this] { session_.call("ui_layout_reset"); }));
    entries.push_back(CommandPalette::Entry::setting("Split View Right", "Move the current tab to a side-by-side split pane for cross-probing", [this] { session_.call("ui_split_view", {{"side", "right"}}); }));
    entries.push_back(CommandPalette::Entry::setting("Unsplit View", "Merge side-by-side split tabs back into one tab bar", [this] { session_.call("ui_split_view", {{"side", "unsplit"}}); }));
    return new CommandPalette(std::move(entries), this);
}

void Shell::openPalette() {
    CommandPalette* p = newPalette();
    p->setAttribute(Qt::WA_DeleteOnClose);
    const QPoint top = mapToGlobal(QPoint((width() - p->width()) / 2, 60));
    p->move(top);
    p->show();
}

void Shell::closeEvent(QCloseEvent* e) {
    for (QTabWidget* tw : {tabs_, splitTabs_}) {
        if (!tw) continue;
        for (int k = 0; k < tw->count(); ++k)
            if (!mayClose(tw->widget(k))) return e->ignore();
    }
    saveLayout();
    QMainWindow::closeEvent(e);
    qApp->quit();
}

}  // namespace app
