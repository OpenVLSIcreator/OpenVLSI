#include "app/implement.h"
#include "app/empty_hint.h"
#include "app/floorplan_view.h"

#include "app/icons.h"
#include "app/palette.h"
#include "app/theme.h"
#include "app/ui_commands.h"
#include "cmd/registry.h"

#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFileInfo>
#include <QFileDialog>
#include <QRegularExpression>
#include <QDir>
#include <QFontDatabase>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMouseEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QMenu>
#include <QPushButton>
#include <QScrollBar>
#include <QCheckBox>
#include <QSpinBox>
#include <QSplitter>
#include <QStatusBar>
#include <QTableWidget>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <cmath>
#include <map>
#include <set>

namespace app {

// The form for a new run, filled from `from` (flow_run's parameters: a run's record will do), else from a design recorded in the RTL stage; the run it
// started, "" when it was closed
QString newRunDialog(Session& session, QWidget* parent, const QJsonObject& from);

namespace {

QString stageTitle(const QString& stage) {
    static const std::map<QString, QString> names = {{"synth", "Synthesis"}, {"floorplan", "Floorplan"}, {"place", "Place"}, {"cts", "Clock tree"},
                                                     {"route", "Route"}, {"finish", "Finish"}, {"drc", "DRC"}, {"lvs", "LVS"}};
    const auto it = names.find(stage);
    return it == names.end() ? stage : it->second;
}

QColor stateColour(const QString& state) {
    const Theme& t = Theme::current();
    if (state == "done") return t.pass;
    if (state == "running") return t.via;
    if (state == "failed" || state == "interrupted") return t.fail;
    if (state == "stopped" || state == "unavailable" || state == "not clean") return t.warn;
    return t.muted;
}

QString duration(double seconds) {
    if (seconds < 0) return {};
    if (seconds < 60) return QString::number(seconds, 'f', seconds < 10 ? 1 : 0) + " s";
    return QString("%1 m %2 s").arg((int)(seconds / 60)).arg((int)seconds % 60);
}

// The rows of the metrics table, in reading order
struct Row { const char* key; const char* title; const char* unit; double scale; };
const Row kRows[] = {
    {"instances", "Cells", "", 1},
    {"area_um2", "Cell area", "µm²", 1},
    {"die_area_um2", "Die area", "µm²", 1},
    {"utilization", "Utilization", "%", 100},
    {"setup_slack_ns", "Setup slack", "ns", 1},
    {"wns_ns", "Worst negative slack", "ns", 1},
    {"tns_ns", "Total negative slack", "ns", 1},
    {"hold_slack_ns", "Hold slack", "ns", 1},
    {"power_w", "Power", "mW", 1e3},
    {"wirelength_um", "Wirelength", "µm", 1},
    {"vias", "Vias", "", 1},
    {"drc_errors", "Routing DRC errors", "", 1},
    {"antenna_nets", "Antenna violations", "", 1},
    {"violations", "DRC violations", "", 1},
    {"devices_layout", "Layout devices", "", 1},
    {"mismatches", "LVS mismatches", "", 1},
};

// A value's verdict where one follows from it alone: slack below zero, any violation
bool isBad(const QString& key, double value) {
    if (key == "setup_slack_ns" || key == "hold_slack_ns" || key == "wns_ns" || key == "tns_ns") return value < 0;
    if (key == "drc_errors" || key == "antenna_nets" || key == "violations" || key == "mismatches") return value > 0;
    return false;
}

}  // namespace

// ---- StagePipeline

StagePipeline::StagePipeline(QWidget* parent) : QWidget(parent) {
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setMinimumHeight(66);
    setAccessibleName("Flow stages");
    connect(static_cast<ThemeNotifier*>(Theme::notifier()), &ThemeNotifier::changed, this, [this] { update(); });
}

QSize StagePipeline::sizeHint() const { return {720, 70}; }

void StagePipeline::setStages(const QJsonArray& stages) {
    nodes_.clear();
    QStringList spoken;
    for (const auto& v : stages) {
        const QJsonObject o = v.toObject();
        nodes_.push_back({o["name"].toString(), o["state"].toString(), o.contains("elapsed_s") ? o["elapsed_s"].toDouble() : -1});
        spoken << stageTitle(o["name"].toString()) + " " + o["state"].toString();
    }
    setAccessibleDescription(spoken.join(", "));
    update();
}

QString StagePipeline::stateOf(const QString& stage) const {
    for (const auto& n : nodes_)
        if (n.name == stage) return n.state;
    return {};
}

int StagePipeline::at(const QPointF& pos) const {
    if (nodes_.empty()) return -1;
    const int n = (int)nodes_.size();
    const double margin = 46, step = n > 1 ? (width() - 2 * margin) / (n - 1) : 0;
    const int k = step > 0 ? (int)std::lround((pos.x() - margin) / step) : 0;
    return k >= 0 && k < n ? k : -1;
}

QPoint StagePipeline::nodeAt(const QString& stage) const {
    for (int k = 0; k < (int)nodes_.size(); ++k)
        if (nodes_[k].name == stage) return QPoint((int)(46 + k * (nodes_.size() > 1 ? (width() - 92.0) / (nodes_.size() - 1) : 0)), 24);
    return {};
}

void StagePipeline::select(const QString& stage) {
    selected_ = stage;
    update();
}

void StagePipeline::mouseReleaseEvent(QMouseEvent* e) {
    const int k = at(e->position());
    if (k < 0) return;
    select(nodes_[k].name);
    emit stageClicked(nodes_[k].name);
}

void StagePipeline::mouseDoubleClickEvent(QMouseEvent* e) {
    const int k = at(e->position());
    if (k >= 0 && nodes_[k].state == "done") emit stageOpened(nodes_[k].name);
}

void StagePipeline::paintEvent(QPaintEvent*) {
    if (nodes_.empty()) return;
    const Theme& t = Theme::current();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const int n = (int)nodes_.size();
    const double margin = 46, step = n > 1 ? (width() - 2 * margin) / (n - 1) : 0, y = 24, r = 7;
    QFont small = font();
    small.setPixelSize(11);
    QFont normal = font();
    normal.setPixelSize(12);
    for (int k = 0; k + 1 < n; ++k) {
        const bool passed = nodes_[k].state == "done";
        p.setPen(QPen(passed ? t.pass : t.line, 1.5));
        p.drawLine(QPointF(margin + k * step + r, y), QPointF(margin + (k + 1) * step - r, y));
    }
    for (int k = 0; k < n; ++k) {
        const Node& node = nodes_[k];
        const QPointF at(margin + k * step, y);
        const QColor c = stateColour(node.state == "stale" ? "stopped" : node.state);
        if (node.name == selected_) {
            p.setPen(QPen(t.via, 1.5));
            p.setBrush(Qt::NoBrush);
            p.drawEllipse(at, r + 4, r + 4);
        }
        if (node.state == "pending" || node.state == "skipped" || node.state == "unavailable" || node.state == "stale") {
            QPen pen(c, 1.5);
            if (node.state != "pending") pen.setStyle(Qt::DotLine);
            p.setPen(pen);
            p.setBrush(Qt::NoBrush);
            p.drawEllipse(at, r, r);
        } else {
            p.setPen(Qt::NoPen);
            p.setBrush(c);
            p.drawEllipse(at, r, r);
            // The state is its shape too, not only its colour: a tick, a cross, a bar
            p.setPen(QPen(t.dark ? t.window : QColor(Qt::white), 1.6, Qt::SolidLine, Qt::RoundCap));
            if (node.state == "done") {
                p.drawLine(at + QPointF(-3.2, 0.2), at + QPointF(-0.9, 2.6));
                p.drawLine(at + QPointF(-0.9, 2.6), at + QPointF(3.4, -2.8));
            } else if (node.state == "failed" || node.state == "interrupted") {
                p.drawLine(at + QPointF(-2.8, -2.8), at + QPointF(2.8, 2.8));
                p.drawLine(at + QPointF(-2.8, 2.8), at + QPointF(2.8, -2.8));
            } else if (node.state == "stopped") {
                p.drawLine(at + QPointF(-3, 0), at + QPointF(3, 0));
            }
        }
        p.setBrush(Qt::NoBrush);
        p.setFont(normal);
        p.setPen(node.state == "pending" ? t.muted : t.ink);
        const QRectF label(at.x() - step / 2 - 20, y + 10, step + 40, 16);
        p.drawText(label, Qt::AlignHCenter | Qt::AlignVCenter, stageTitle(node.name));
        p.setFont(small);
        p.setPen(t.muted);
        const QString under = node.state == "unavailable" ? QString("no open deck") : node.state == "skipped" || node.state == "stale" ? node.state : duration(node.elapsed);
        p.drawText(QRectF(at.x() - step / 2 - 20, y + 26, step + 40, 14), Qt::AlignHCenter | Qt::AlignVCenter, under);
    }
}

// ---- FlowRunView

FlowRunView::FlowRunView(Session& session, const QString& run, QWidget* parent)
    : QMainWindow(parent, Qt::Window), session_(session), run_(run) {
    setWindowTitle("Implement: " + run);
    auto* central = new QWidget(this);
    auto* layout = new QVBoxLayout(central);
    layout->setContentsMargins(14, 10, 14, 6);
    layout->setSpacing(8);

    auto* head = new QHBoxLayout();
    title_ = new QLabel(central);
    QFont big = title_->font();
    big.setPixelSize(15);
    big.setWeight(QFont::DemiBold);
    title_->setFont(big);
    title_->setWordWrap(true);
    verdict_ = new QLabel(central);
    verdict_->setAccessibleName("Verdict");
    verdict_->setWordWrap(true);
    head->addWidget(title_, 1);
    head->addWidget(verdict_, 1);
    layout->addLayout(head);
    // what is used often as buttons; the rest under More
    auto* top = new QHBoxLayout();
    const auto push = [&](const QString& text, const QString& tip) {
        auto* b = new QPushButton(text, central);
        b->setToolTip(tip);
        return b;
    };
    stop_ = push("Stop", "Stops this run");
    layout_ = push("Open layout", "The finished layout");
    inspect_ = push("Inspect", "Look into the layout: cells, nets and modules, maps over the die, slacks and the clock tree");
    markers_ = push("Show DRC markers", "Where the design rules are broken");
    lvs_ = push("Show LVS and ERC findings", "Where the layout differs from the netlist");
    timing_ = push("Timing", "The paths, by slack");
    power_ = push("IR drop", "The voltage the power grid loses");
    auto* more = push("More", "Equivalence, test patterns, floorplan, changes, a block of this design");
    auto* rest = new QMenu(more);
    rest->setToolTipsVisible(true);
    equivalence_ = rest->addAction("Check Equivalence");
    patterns_ = rest->addAction("Test Patterns");
    floorplan_ = rest->addAction("Floorplan");
    eco_ = rest->addAction("Change…");
    macro_ = rest->addAction("Make Block");
    chip_ = rest->addAction("Make Chip with Pads");
    chipTest_ = rest->addAction("Test Chip at Its Pads");
    chip_->setToolTip("The design in a ring of the process's pads, wired and sealed: a die to fill, check and hand in");
    more->setMenu(rest);
    more->setProperty("api", "flow_view");
    for (QWidget* w : {stop_, layout_, inspect_, timing_, power_, markers_, lvs_}) top->addWidget(w);
    top->addStretch(1);
    ship_ = push("Ship It", "What a shuttle run still asks of this layout, and the folder to hand in");
    connect(ship_, &QPushButton::clicked, this, [this] { emit shipRequested(run_); });
    top->addWidget(more);
    layout->addLayout(top);

    pipeline_ = new StagePipeline(central);
    layout->addWidget(pipeline_);
    auto* steps = new QHBoxLayout();
    stage_ = new QLabel(central);
    stage_->setAccessibleName("Stage");
    stage_->setWordWrap(true);
    runTo_ = push("Run to Here", "Builds the stages not done, up to the chosen one, and stops");
    runStage_ = push("Run This Stage…", "Runs the chosen stage alone, again if it was done, with other settings; what follows it becomes stale");
    runOn_ = push("Run On", "Builds every stage not done, to the end");
    stageLayout_ = push("Stage Layout", "The layout as this stage left it");
    steps->addWidget(stage_, 1);
    for (QWidget* w : {runTo_, runStage_, runOn_, stageLayout_}) steps->addWidget(w);
    layout->addLayout(steps);
    core_ = new QLabel(central);
    core_->setAccessibleName("Core");
    core_->setWordWrap(true);
    core_->hide();
    layout->addWidget(core_);
    again_ = push("New run…", "A new run with this one's settings");
    again_->hide();

    reasons_ = new QLabel(central);
    reasons_->setWordWrap(true);
    reasons_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    auto* below = new QHBoxLayout();
    below->addWidget(reasons_, 1);
    below->addWidget(again_, 0, Qt::AlignRight | Qt::AlignTop);
    below->addWidget(ship_, 0, Qt::AlignRight | Qt::AlignTop);
    layout->addLayout(below);

    auto* split = new QSplitter(Qt::Vertical, central);
    metrics_ = new QTableWidget(split);
    metrics_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    metrics_->setSelectionMode(QAbstractItemView::SingleSelection);
    metrics_->verticalHeader()->setDefaultSectionSize(24);
    metrics_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    log_ = new QPlainTextEdit(split);
    log_->setReadOnly(true);
    log_->setMaximumBlockCount(5000);
    log_->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    log_->setAccessibleName("Flow log");
    split->setStretchFactor(0, 3);
    split->setStretchFactor(1, 2);
    layout->addWidget(split, 1);
    setCentralWidget(central);

    connect(stop_, &QPushButton::clicked, this, [this] {
        const cmd::Result r = session_.call("flow_stop", {{"run", run_}});
        if (!r.ok) reasons_->setText(r.error);
        refresh();
    });
    connect(layout_, &QPushButton::clicked, this, [this] { emit openLayoutRequested(run_); });
    connect(inspect_, &QPushButton::clicked, this, [this] {
        const cmd::Result r = session_.call("layout_view_inspect", {{"run", run_}});
        if (!r.ok) reasons_->setText(r.error);
    });
    connect(markers_, &QPushButton::clicked, this, [this] { emit showMarkersRequested(run_, "drc"); });
    connect(lvs_, &QPushButton::clicked, this, [this] { emit showMarkersRequested(run_, "lvs"); });
    pipeline_->setToolTip("Click a stage to choose it; double-click a finished one to see the layout at that point");
    connect(pipeline_, &StagePipeline::stageClicked, this, [this](const QString& stage) { showStage(stage); });
    connect(pipeline_, &StagePipeline::stageOpened, this, [this](const QString& stage) { emit stageRequested(run_, stage); });
    connect(stageLayout_, &QPushButton::clicked, this, [this] { emit stageRequested(run_, pipeline_->selected()); });
    connect(runTo_, &QPushButton::clicked, this, [this] { act("flow_continue", {{"run", run_}, {"stop_after", pipeline_->selected()}, {"wait", false}}); });
    connect(runOn_, &QPushButton::clicked, this, [this] { act("flow_continue", {{"run", run_}, {"wait", false}}); });
    connect(runStage_, &QPushButton::clicked, this, [this] {
        const cmd::Command* c = session_.registry().find("flow_stage");
        CommandForm form(*c, {{"run", run_}, {"stage", pipeline_->selected()}, {"wait", false}}, this);
        if (form.exec() != QDialog::Accepted) return;
        QJsonObject args;
        QString error;
        if (!form.arguments(&args, &error)) return reasons_->setText(error);
        args["wait"] = false;
        act("flow_stage", args);
    });
    connect(again_, &QPushButton::clicked, this, [this] {
        QJsonObject from = status_;
        const QJsonObject change = status_["diagnosis"].toObject()["change"].toObject();
        for (auto it = change.begin(); it != change.end(); ++it) from[it.key()] = it.value();
        if (const QString made = newRunDialog(session_, this, from); !made.isEmpty()) session_.call("flow_view", {{"run", made}});
    });
    auto* kinds = new QMenu(this);
    kinds->addAction("For stuck nets", this, [this] { emit patternsRequested(run_, "stuck"); })->setProperty("api", "dft_patterns");
    kinds->addAction("For slow nets, at the run's clock", this, [this] { emit patternsRequested(run_, "transition"); })->setProperty("api", "dft_patterns");
    kinds->addAction("For shorted neighbours, by the layout", this, [this] { emit patternsRequested(run_, "bridge"); })->setProperty("api", "dft_patterns");
    patterns_->setMenu(kinds);
    connect(floorplan_, &QAction::triggered, this, [this] { emit floorplanRequested(run_); });
    connect(eco_, &QAction::triggered, this, [this] { emit ecoRequested(run_); });
    connect(equivalence_, &QAction::triggered, this, [this] { emit equivalenceRequested(run_); });
    connect(timing_, &QPushButton::clicked, this, [this] { emit signoffRequested(run_, true); });
    connect(power_, &QPushButton::clicked, this, [this] { emit signoffRequested(run_, false); });
    connect(chip_, &QAction::triggered, this, [this] {  // the fill and the checks, which take minutes, from the layout's own menus
        QApplication::setOverrideCursor(Qt::WaitCursor);
        const cmd::Result r = session_.call("flow_make_chip", {{"run", run_}, {"fill", false}, {"check", false}});
        QApplication::restoreOverrideCursor();
        if (!r.ok) return reasons_->setText(r.error);
        const QJsonObject o = r.value.toObject();
        reasons_->setText(QString("Made %1/%2: a die of %3 by %4 um with %5 pads, %6. In its layout: Create > Fill…, then the DRC and LVS of its Verify menu.")
                              .arg(o["library"].toString(), o["cell"].toString()).arg(o["die_um"][0].toDouble()).arg(o["die_um"][1].toDouble()).arg(o["pads"].toInt())
                              .arg(o["unwired"].toArray().isEmpty() ? QString("every net wired") : QString("%1 nets with no way found").arg(o["unwired"].toArray().size())));
        session_.call("editor_open", {{"library", o["library"]}, {"cell", o["cell"]}, {"view", "layout"}});
    });
    connect(chipTest_, &QAction::triggered, this, [this] {
        QApplication::setOverrideCursor(Qt::WaitCursor);
        const cmd::Result r = session_.call("flow_test_chip", {{"run", run_}});
        QApplication::restoreOverrideCursor();
        const QJsonObject o = r.value.toObject();
        reasons_->setText(!r.ok ? r.error : o["passed"].toBool() ? "The chip passes the design's own testbench, from outside at its pads." : "At its pads the chip fails its testbench: " + o["error"].toString() + " (" + o["run"].toString() + " in Simulate has its waves)");
    });
    connect(macro_, &QAction::triggered, this, [this] {
        const cmd::Result r = session_.call("flow_make_macro", {{"run", run_}});
        if (!r.ok) return reasons_->setText(r.error);
        const QJsonObject o = r.value.toObject();
        reasons_->setText(QString("Made %1/%2: %3 pins, %4 standard cells. Place it from the library like any cell.").arg(o["library"].toString(), o["cell"].toString()).arg(o["pins"].toArray().size()).arg(o["standard_cells"].toDouble()));
        session_.call("editor_open", {{"library", o["library"]}, {"cell", o["cell"]}, {"view", "layout"}});
    });
    floorplan_->setProperty("api", "floorplan_view"), eco_->setProperty("api", "flow_eco"), equivalence_->setProperty("api", "formal_equivalence"), macro_->setProperty("api", "flow_make_macro"), chip_->setProperty("api", "flow_make_chip"), chipTest_->setProperty("api", "flow_test_chip"), patterns_->setProperty("api", "dft_patterns");
    bindActions(this, {{"Stop", "flow_stop"}, {"Ship It", "ship_view"}, {"Inspect", "layout_view_inspect"}, {"Open layout", "flow_open_layout"}, {"Show DRC markers", "layout_view_markers"}, {"Show LVS and ERC findings", "layout_view_markers"}, {"Timing", "timing_view"},
                       {"IR drop", "power_view"}, {"Run to Here", "flow_continue"}, {"Run This Stage…", "flow_stage"}, {"Run On", "flow_continue"}, {"Stage Layout", "flow_stage_layout"}, {"New run…", "flow_run"}});

    poll_ = new QTimer(this);
    poll_->setInterval(1000);
    connect(poll_, &QTimer::timeout, this, [this] { refresh(); });
    connect(static_cast<ThemeNotifier*>(Theme::notifier()), &ThemeNotifier::changed, this, [this] {
        lastFingerprint_.clear();
        refresh();
    });
    refresh();
}

QString FlowRunView::verdict() const { return verdict_->text(); }
QString FlowRunView::logText() const { return log_->toPlainText(); }
QString FlowRunView::reasons() const { return reasons_->text(); }
QString FlowRunView::stageText() const { return stage_->text(); }

void FlowRunView::act(const char* command, const QJsonObject& args) {
    const cmd::Result r = session_.call(command, args);
    lastFingerprint_.clear();
    refresh();
    if (!r.ok) reasons_->setText(r.error), reasons_->setVisible(true);
}

// The chosen stage's state and what it made, and what can be done with it
void FlowRunView::showStage(const QString& stage) {
    pipeline_->select(stage);
    const QJsonArray stages = status_["stages"].toArray();
    bool before = true, after = false, done = false;  // every stage before it is done; some stage is not
    QString text;
    int k = 0;
    for (; k < stages.size() && stages[k].toObject()["name"] != stage; ++k)
        before = before && (stages[k].toObject()["state"] == "done" || stages[k].toObject()["state"] == "unavailable");
    for (const auto& v : stages) after = after || (v.toObject()["state"] != "done" && v.toObject()["state"] != "unavailable");
    if (k < stages.size()) {
        const QJsonObject st = stages[k].toObject();
        done = st["state"] == "done";
        text = stageTitle(stage) + ": " + (st["state"] == "pending" ? QString("not run yet") : st["state"] == "stale" ? QString("stale, to be built again") : st["state"].toString());
        if (st.contains("elapsed_s")) text += " in " + duration(st["elapsed_s"].toDouble());
        QStringList made;
        for (const auto& f : st["made"].toArray()) made << f.toString();
        if (!made.isEmpty()) text += ". Made " + made.join(", ");
        if (st.contains("note")) text += ". " + st["note"].toString();
    }
    stage_->setText(text);
    const bool idle = status_["state"] != "running" && !status_.contains("eco_of") && k < stages.size() && stages[k].toObject()["state"] != "unavailable";
    runTo_->setEnabled(idle && !done);
    runStage_->setEnabled(idle && before);
    runOn_->setEnabled(status_["state"] != "running" && !status_.contains("eco_of") && after);
    stageLayout_->setEnabled(done && stage != "synth" && stage != "drc" && stage != "lvs");
}

void FlowRunView::refresh() {
    const cmd::Result r = session_.call("flow_status", {{"run", run_}, {"tail", 400}});
    if (!r.ok) {
        poll_->stop();
        verdict_->setText("Unreadable");
        reasons_->setText(r.error);
        return;
    }
    const QJsonObject st = r.value.toObject();
    status_ = st;
    const QString state = st["state"].toString();
    const bool running = state == "running";
    title_->setText(QString("%1 on %2, %3 ns clock").arg(run_, st["platform"].toString()).arg(st["clock_period_ns"].toDouble()) + (st.contains("eco_of") ? ", changed from " + st["eco_of"].toString() : QString()));
    pipeline_->setStages(st["stages"].toArray());
    // the one chosen; else where the run is: the first stage not done
    QString chosen = pipeline_->selected();
    if (chosen.isEmpty()) {
        chosen = "finish";
        for (const auto& v : st["stages"].toArray())
            if (const QJsonObject o = v.toObject(); o["state"] != "done" && o["state"] != "unavailable") {
                chosen = o["name"].toString();
                break;
            }
    }
    showStage(chosen);
    const QJsonObject core = st["core"].toObject();
    core_->setVisible(!core.isEmpty());
    if (!core.isEmpty())
        core_->setText(QString(core["memories"].toBool() ? "The core is %1 by %2 um, with room for its memories and their wires: %3 % full." : "The core is %1 by %2 um, the least this power grid fits in: %3 % full.").arg(core["width_um"].toDouble(), 0, 'f', 0).arg(core["height_um"].toDouble(), 0, 'f', 0).arg(core["fill"].toDouble() * 100, 0, 'f', 0));
    stop_->setVisible(running);
    patterns_->setVisible(st["scan_chains"].toInt() > 0);

    QStringList tailLines;
    for (const auto& line : st["log_tail"].toArray()) tailLines << line.toString();
    const QString tail = tailLines.join('\n');
    QScrollBar* bar = log_->verticalScrollBar();
    const bool follow = bar->value() >= bar->maximum() - 2;
    if (log_->toPlainText() != tail) {
        const int at = bar->value();
        log_->setPlainText(tail);
        bar->setValue(follow ? bar->maximum() : at);
    }

    // A report only when something finished: reading it is several files per stage
    QString fingerprint = state;
    for (const auto& v : st["stages"].toArray()) fingerprint += v.toObject()["state"].toString();
    if (fingerprint != lastFingerprint_) {
        lastFingerprint_ = fingerprint;
        const cmd::Result rep = session_.call("flow_report", {{"run", run_}});
        if (rep.ok) fillReport(rep.value.toObject());
        else reasons_->setText(rep.error);
    }
    if (running) {
        verdict_->setText("Running" + (st["stage"].isString() ? ": " + stageTitle(st["stage"].toString()) : QString()));
        verdict_->setStyleSheet(QString("color: %1;").arg(Theme::current().via.name()));
        if (!poll_->isActive()) poll_->start();
        reasons_->clear();
    } else {
        poll_->stop();
    }
}

void FlowRunView::fillReport(const QJsonObject& report) {
    const QJsonArray stages = report["stages"].toArray();
    const Theme& t = Theme::current();
    std::vector<const Row*> rows;
    for (const Row& row : kRows)
        for (const auto& s : stages)
            if (s.toObject()["metrics"].toObject().contains(row.key)) {
                rows.push_back(&row);
                break;
            }
    metrics_->clear();
    metrics_->setColumnCount((int)stages.size());
    metrics_->setRowCount((int)rows.size());
    if (rows.empty()) {  // what goes here, while nothing has been measured
        metrics_->setRowCount(1);
        metrics_->verticalHeader()->hide();
        metrics_->setItem(0, 0, new QTableWidgetItem("Area, timing, power and checks of each stage appear here as it finishes."));
        metrics_->setSpan(0, 0, 1, std::max(1, (int)stages.size()));
    } else {
        metrics_->clearSpans();
        metrics_->verticalHeader()->show();
    }
    QStringList headers;
    for (const auto& s : stages) headers << stageTitle(s.toObject()["stage"].toString());
    metrics_->setHorizontalHeaderLabels(headers);
    QStringList titles;
    for (const Row* row : rows) titles << (QString(row->title) + (*row->unit ? QString(" (%1)").arg(row->unit) : QString()));
    metrics_->setVerticalHeaderLabels(titles);
    for (int c = 0; c < (int)stages.size(); ++c) {
        const QJsonObject m = stages[c].toObject()["metrics"].toObject();
        for (int k = 0; k < (int)rows.size(); ++k) {
            if (!m.contains(rows[k]->key)) continue;
            const double value = m[rows[k]->key].toDouble() * rows[k]->scale;
            const bool whole = value == std::floor(value) && std::abs(value) < 1e9;
            auto* item = new QTableWidgetItem(whole ? QLocale().toString((qlonglong)value) : QString::number(value, 'f', std::abs(value) < 10 ? 3 : 1));
            item->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
            if (isBad(rows[k]->key, value)) item->setForeground(t.fail);
            metrics_->setItem(k, c, item);
        }
    }
    const QString state = report["state"].toString();
    const QJsonArray why = report["not_clean"].toArray();
    bool hasGds = false;
    for (const auto& s : stages) hasGds = hasGds || s.toObject()["metrics"].toObject().contains("gds");
    int violations = 0;
    bool lvsDiffers = false;
    for (const auto& s : stages) {
        const QJsonObject m = s.toObject()["metrics"].toObject();
        if (s.toObject()["stage"] == "drc") violations = m["violations"].toInt();
        if (s.toObject()["stage"] == "lvs") lvsDiffers = (m.contains("matched") && !m["matched"].toBool()) || m["erc_violations"].toInt() > 0;
    }
    markers_->setVisible(hasGds && violations > 0);
    lvs_->setVisible(hasGds && lvsDiffers);
    // what needs the finished layout says so while there is none
    const QString why_not = hasGds ? QString() : state == "running" ? QString("The finished layout is needed: the run is still going") : QString("The finished layout is needed: this run did not get to the end (Finish)");
    for (auto [b, tip] : std::initializer_list<std::pair<QPushButton*, const char*>>{{layout_, "The finished layout"}, {inspect_, "Look into the layout: cells, nets and modules, maps over the die, slacks and the clock tree"}, {timing_, "The paths, by slack"}, {power_, "The voltage the power grid loses"}})
        b->setEnabled(hasGds), b->setToolTip(hasGds ? QString(tip) : why_not);
    for (QAction* a : {equivalence_, eco_, patterns_, macro_, chip_, chipTest_}) a->setEnabled(hasGds), a->setToolTip(why_not);
    bool planned = false;
    for (const auto& v : status_["stages"].toArray()) planned = planned || (v.toObject()["name"] == "floorplan" && v.toObject()["state"] == "done");
    floorplan_->setEnabled(planned);
    floorplan_->setToolTip(planned ? "The die and where its memories stand: move them, size it, and build again" : "The floorplan stage is not done yet");
    if (state == "running") return;
    const bool clean = report["clean"].toBool();
    // a stage that never ran has nothing to say
    std::set<QString> unrun;
    QString reached;
    for (const auto& v : status_["stages"].toArray()) {
        const QJsonObject o = v.toObject();
        if (o["state"] == "pending" || o["state"] == "skipped" || o["state"] == "stale") unrun.insert(o["name"].toString());
        else if (o["state"] == "done") reached = stageTitle(o["name"].toString());
    }
    verdict_->setText(clean ? "Clean: timing met, DRC clean, LVS matched" : state == "done" ? "Finished, not clean" : state == "paused" ? "Stopped after " + reached : "Run " + state);
    verdict_->setStyleSheet(QString("color: %1;").arg((clean ? t.pass : state == "paused" ? t.warn : t.fail).name()));
    QStringList lines;
    const QJsonObject d = status_["diagnosis"].toObject();
    if (!d.isEmpty()) {
        lines << "Stopped in " + stageTitle(d["stage"].toString()) + ": " + d["what"].toString() + " " + d["advice"].toString() << d["error"].toString();
    } else if (state == "paused") {
        lines << "Run On builds the rest.";
    }
    for (const auto& w : why) {
        const QString line = w.toString();
        if (unrun.count(line.section(':', 0, 0)) || line.startsWith("the run is ") || (!d.isEmpty() && line.section(':', 0, 0) == d["stage"].toString())) continue;
        lines << line;
    }
    reasons_->setText(lines.join("\n"));
    reasons_->setVisible(!lines.isEmpty());
    const QJsonObject change = d["change"].toObject();
    again_->setVisible(!d.isEmpty() || state == "stopped" || state == "interrupted");
    again_->setText(change.contains("core_utilization") ? QString("New run with %1 % core utilization…").arg(change["core_utilization"].toDouble()) : QString("New run…"));
    again_->setProperty("api", "flow_run");
}

// ---- A new run

namespace {

class NewRunDialog : public QDialog {
public:
    NewRunDialog(Session& session, QWidget* parent, const QJsonObject& from) : QDialog(parent), session_(session) {
        setWindowTitle("New implementation run");
        setMinimumWidth(680);  // the hints say what to type: whole
        auto* form = new QFormLayout(this);
        design_ = new QLineEdit(this);
        design_->setPlaceholderText("letters, digits and _");
        top_ = new QLineEdit(this);
        top_->setPlaceholderText("the top module");
        platform_ = new QComboBox(this);
        for (const auto& p : session_.call("flow_platforms").value.toArray()) {
            const QJsonObject o = p.toObject();
            platform_->addItem(o["name"].toString() + (o["usable"].toBool() ? "" : " (not installed)"), o["name"].toString());
        }
        clock_ = new QDoubleSpinBox(this);
        clock_->setRange(0.001, 100000);
        clock_->setDecimals(3);
        clock_->setValue(10);
        clock_->setSuffix(" ns");
        port_ = new QLineEdit("clk", this);
        util_ = new QDoubleSpinBox(this);
        util_->setRange(1, 95);
        util_->setValue(40);
        util_->setSuffix(" %");
        files_ = new QListWidget(this);
        files_->setMinimumHeight(70);
        auto* add = new QPushButton("Add Verilog…", this);
        connect(add, &QPushButton::clicked, this, [this] {
            for (const QString& f : QFileDialog::getOpenFileNames(this, "Verilog sources", {}, "Verilog (*.v *.sv);;All files (*)")) files_->addItem(f);
            if (top_->text().isEmpty() && files_->count()) top_->setText(QFileInfo(files_->item(0)->text()).baseName());
            if (design_->text().isEmpty() && files_->count()) design_->setText(QFileInfo(files_->item(0)->text()).baseName());
        });
        // A path typed or pasted: a file, or a folder's Verilog files
        path_ = new QLineEdit(this);
        path_->setPlaceholderText("or a file or folder's path, then Return");
        path_->setAccessibleName("Source path");
        connect(path_, &QLineEdit::returnPressed, this, [this] {
            const QFileInfo f(path_->text().trimmed());
            if (f.isDir()) {
                for (const QFileInfo& v : QDir(f.absoluteFilePath()).entryInfoList({"*.v", "*.sv"}, QDir::Files, QDir::Name)) files_->addItem(v.absoluteFilePath());
            } else if (f.isFile()) {
                files_->addItem(f.absoluteFilePath());
            } else {
                error_->setText("No file or folder " + path_->text());
                return;
            }
            error_->clear();
            path_->clear();
        });
        auto* sources = new QHBoxLayout;
        sources->addWidget(add);
        sources->addWidget(path_, 1);
        // the designs the RTL stage records, to start from
        recorded_ = new QComboBox(this);
        recorded_->setAccessibleName("Start from");
        recorded_->addItem("a new design");
        for (const auto& v : session_.call("rtl_design_list").value.toArray()) recorded_->addItem("the recorded design " + v.toObject()["design"].toString(), v.toObject());
        if (!from.isEmpty()) recorded_->insertItem(1, "the run " + from["run"].toString(), from);
        form->addRow("Start from", recorded_);
        form->addRow("Design", design_);
        form->addRow("Sources", files_);
        form->addRow("", sources);
        form->addRow("Top module", top_);
        form->addRow("Platform", platform_);
        form->addRow("Clock period", clock_);
        form->addRow("Clock port", port_);
        form->addRow("Core utilization", util_);
        // what is seldom needed, folded away
        fold_ = new QToolButton(this);
        fold_->setText("More options");
        fold_->setCheckable(true);
        fold_->setArrowType(Qt::RightArrow);
        fold_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        fold_->setProperty("api", "flow_run");
        form->addRow(fold_);
        auto* folded = new QWidget(this);
        auto* more = new QFormLayout(folded);
        more->setContentsMargins(0, 0, 0, 0);
        form->addRow(folded);
        folded->hide();
        connect(fold_, &QToolButton::toggled, this, [this, folded](bool open) {
            folded->setVisible(open);
            fold_->setArrowType(open ? Qt::DownArrow : Qt::RightArrow);
            adjustSize();
        });
        die_ = new QLineEdit(this);
        die_->setPlaceholderText("by the utilization; or width and height in µm: 200 150");
        die_->setAccessibleName("Die size");
        more->addRow("Die size", die_);
        scan_ = new QSpinBox(this);
        scan_->setRange(0, 64);
        scan_->setSpecialValueText("none");
        scan_->setAccessibleName("Scan chains");
        scan_->setToolTip("Scan registers in this many chains, so that the finished chips can be tested (Test Patterns)");
        more->addRow("Scan chains", scan_);
        gating_ = new QCheckBox("Stop the clock of registers while their enable is off", this);
        gating_->setAccessibleName("Clock gating");
        more->addRow("Clock gating", gating_);
        block_ = new QCheckBox("Build as a block, for other runs to place", this);
        block_->setAccessibleName("Build as a block");
        block_->setToolTip("Its wires, power grid and fill leave the top metals to the chip that places it");
        more->addRow("", block_);
        blocks_ = new QLineEdit(this);
        blocks_->setPlaceholderText("runs built as blocks, to place where the Verilog has their modules: gcd/run.1 uart/run.3");
        more->addRow("Blocks", blocks_);
        straps_ = new QLineEdit(this);
        straps_->setPlaceholderText("the platform's; or width/pitch in µm by layer: TopMetal1=5/38 TopMetal2=5/38");
        straps_->setAccessibleName("Power straps");
        more->addRow("Power straps", straps_);
        settings_ = new QLineEdit(this);
        settings_->setPlaceholderText("more ORFS settings: PLACE_DENSITY=0.6 CORE_ASPECT_RATIO=1");
        more->addRow("Settings", settings_);
        sweep_ = new QLineEdit(this);
        sweep_->setPlaceholderText("to compare: clock_period_ns=2,3,4 core_utilization=40,60 PLACE_DENSITY=0.6,0.7");
        sweep_->setToolTip("Lists of values: a run at every combination, side by side (flow_explore). They replace the clock period and utilization above.");
        more->addRow("Explore", sweep_);
        budget_ = new QSpinBox(this);
        budget_->setRange(0, 4096);
        budget_->setSpecialValueText("every combination");
        budget_->setAccessibleName("Runs");
        budget_->setToolTip("At most this many of the combinations, each chosen by what the finished ones gave: towards the best trades of speed, area and energy");
        more->addRow("Runs", budget_);
        for (auto [w, n] : std::initializer_list<std::pair<QWidget*, const char*>>{{design_, "Design"}, {top_, "Top module"}, {platform_, "Platform"}, {clock_, "Clock period"},
                                                                                {port_, "Clock port"}, {util_, "Core utilization"}, {settings_, "Settings"}, {sweep_, "Explore"}, {blocks_, "Blocks"}})
            w->setAccessibleName(n);
        error_ = new QLabel(this);
        error_->setWordWrap(true);
        error_->setStyleSheet(QString("color: %1;").arg(Theme::current().fail.name()));
        error_->setAccessibleName("Error");
        form->addRow(error_);
        auto* buttons = new QDialogButtonBox(this);
        buttons->addButton("Run", QDialogButtonBox::AcceptRole);
        buttons->addButton(QDialogButtonBox::Cancel);
        connect(buttons, &QDialogButtonBox::accepted, this, [this] { start(); });
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
        form->addRow(buttons);
        connect(recorded_, &QComboBox::currentIndexChanged, this, [this](int k) { fill(recorded_->itemData(k).toJsonObject()); });
        // the run it was asked from; else the first recorded design
        if (recorded_->count() > 1) recorded_->setCurrentIndex(1);
        else fill({});
    }
    QString started;

protected:
    // Return adds a typed path (its field's returnPressed); running is Run's click, not a key that also ends a field
    void keyPressEvent(QKeyEvent* e) override {
        if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) return;
        QDialog::keyPressEvent(e);
    }

private:
    // The fields from flow_run's parameters (a run's record, a recorded design); {} the empty form
    void fill(const QJsonObject& a) {
        const auto text = [&](const char* key) { return a[key].toString(); };
        design_->setText(text("design"));
        top_->setText(text("top"));
        files_->clear();
        for (const auto& f : a["verilog"].toArray()) files_->addItem(f.toString());
        const int at = platform_->findData(a.contains("platform") ? text("platform") : QString("ihp-sg13g2"));
        platform_->setCurrentIndex(std::max(0, at));
        clock_->setValue(a["clock_period_ns"].toDouble(10));
        port_->setText(a.contains("clock_port") ? text("clock_port") : QString("clk"));
        util_->setValue(a["core_utilization"].toDouble(40));
        const QJsonArray die = a["die_um"].toArray();
        die_->setText(die.size() == 2 ? QString("%1 %2").arg(die[0].toDouble()).arg(die[1].toDouble()) : QString());
        scan_->setValue(a["scan_chains"].toInt());
        gating_->setChecked(a["clock_gating"].toBool());
        block_->setChecked(a["block"].toBool());
        QStringList blocks, straps, settings;
        for (const auto& b : a["blocks"].toArray()) blocks << b.toString();
        const QJsonObject grid = a["power_grid"].toObject();
        for (auto it = grid.begin(); it != grid.end(); ++it)
            straps << it.key() + "=" + QString::number(it.value().toObject()["width_um"].toDouble()) + "/" + QString::number(it.value().toObject()["pitch_um"].toDouble());
        const QJsonObject more = a["settings"].toObject();
        for (auto it = more.begin(); it != more.end(); ++it) {
            const QString v = it.value().toVariant().toString();
            settings << it.key() + "=" + (v.contains(' ') ? "\"" + v + "\"" : v);
        }
        blocks_->setText(blocks.join(' '));
        straps_->setText(straps.join(' '));
        settings_->setText(settings.join(' '));
        sweep_->clear();
        fold_->setChecked(!die_->text().isEmpty() || scan_->value() || gating_->isChecked() || block_->isChecked() || !blocks.isEmpty() || !straps.isEmpty() || !settings.isEmpty());
        error_->clear();
    }
    void start() {
        QJsonArray verilog;
        for (int k = 0; k < files_->count(); ++k) verilog.append(files_->item(k)->text());
        QJsonObject settings;
        // NAME=value, a value with spaces in double quotes (DIE_AREA="0 0 860 580")
        static const QRegularExpression setting(R"re(\s*([A-Za-z_][A-Za-z0-9_]*)=("([^"]*)"|(\S*))\s*)re");
        const QString text = settings_->text();
        for (int at = 0; at < text.size();) {
            const auto m = setting.match(text, at, QRegularExpression::NormalMatch, QRegularExpression::AnchorAtOffsetMatchOption);
            if (!m.hasMatch()) {
                if (text.mid(at).trimmed().isEmpty()) break;
                error_->setText("Settings are NAME=value (in double quotes when it has spaces): " + text.mid(at).trimmed());
                return;
            }
            settings[m.captured(1)] = m.captured(3).isNull() ? m.captured(4) : m.captured(3);
            at = m.capturedEnd();
        }
        QJsonObject args{{"design", design_->text()}, {"verilog", verilog}, {"top", top_->text()}, {"platform", platform_->currentData().toString()}, {"clock_period_ns", clock_->value()},
                         {"clock_port", port_->text()}, {"core_utilization", util_->value()}, {"wait", false}};
        if (!settings.isEmpty()) args["settings"] = settings;
        if (const QStringList die = die_->text().split(QRegularExpression("[ ,x×]+"), Qt::SkipEmptyParts); !die.isEmpty()) {
            bool width = false, height = false;
            const QJsonArray size{die.value(0).toDouble(&width), die.value(1).toDouble(&height)};
            if (die.size() != 2 || !width || !height) {
                error_->setText("A die's size is its width and its height in µm: 200 150");
                return;
            }
            args["die_um"] = size;
        }
        if (scan_->value()) args["scan_chains"] = scan_->value();
        if (gating_->isChecked()) args["clock_gating"] = true;
        if (block_->isChecked()) args["block"] = true;
        QJsonObject grid;
        if (!strapsFrom(straps_->text(), &grid)) {
            error_->setText("Power straps are LAYER=width/pitch, a space between layers: TopMetal1=5/38");
            return;
        }
        if (!grid.isEmpty()) args["power_grid"] = grid;
        if (const QStringList blocks = blocks_->text().split(' ', Qt::SkipEmptyParts); !blocks.isEmpty()) args["blocks"] = QJsonArray::fromStringList(blocks);
        QJsonObject sweep;
        for (const QString& one : sweep_->text().split(' ', Qt::SkipEmptyParts)) {
            const QString name = one.section('=', 0, 0);
            QJsonArray values;
            for (const QString& v : one.section('=', 1).split(',', Qt::SkipEmptyParts)) {
                bool isNumber = false;
                const double d = v.toDouble(&isNumber);
                values.append(isNumber ? QJsonValue(d) : QJsonValue(v));
            }
            if (values.isEmpty()) {
                error_->setText("Explore is NAME=value,value,…, a space between settings: " + one);
                return;
            }
            sweep[name] = values;
        }
        if (!sweep.isEmpty()) args["sweep"] = sweep;
        if (!sweep.isEmpty() && budget_->value()) args["runs"] = budget_->value();
        const cmd::Result r = session_.call(sweep.isEmpty() ? "flow_run" : "flow_explore", args);
        if (!r.ok) {
            error_->setText(r.error);  // the form stays open, with what was wrong
            return;
        }
        started = r.value.toObject()["run"].toString();
        accept();
    }
    Session& session_;
    QLineEdit* design_;
    QLineEdit* top_;
    QLineEdit* port_;
    QLineEdit* straps_;
    QLineEdit* settings_;
    QLineEdit* sweep_;
    QLineEdit* path_;
    QComboBox* platform_;
    QDoubleSpinBox* clock_;
    QDoubleSpinBox* util_;
    QSpinBox* scan_;
    QCheckBox* gating_;
    QSpinBox* budget_;
    QCheckBox* block_;
    QLineEdit* blocks_;
    QListWidget* files_;
    QLabel* error_;
    QLineEdit* die_;
    QComboBox* recorded_;
    QToolButton* fold_;
};

}  // namespace

QString newRunDialog(Session& session, QWidget* parent, const QJsonObject& from) {
    NewRunDialog dialog(session, parent, from);
    return dialog.exec() == QDialog::Accepted ? dialog.started : QString();
}

// ---- ImplementPanel

ImplementPanel::ImplementPanel(Session& session, Actions actions, QWidget* parent)
    : QWidget(parent), session_(session), actions_(std::move(actions)) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    auto* start = new QPushButton("New run…", this);
    start->setIcon(icons::get("add"));
    connect(start, &QPushButton::clicked, this, [this] { newRun(); });
    start->setProperty("api", "flow_run");
    layout->addWidget(start);
    auto* manualSoc = new QPushButton("Manual Full-Custom SoC…", this);
    manualSoc->setToolTip("Build an entire SoC 100% by hand (schematics, floorplan, placement, routing) with OpenROAD locked OFF and verification-only signoff active.");
    connect(manualSoc, &QPushButton::clicked, this, [this] { session_.call("ui_manual_soc_workbench"); });
    manualSoc->setProperty("api", "ui_manual_soc_workbench");
    layout->addWidget(manualSoc);
    tree_ = new QTreeWidget(this);
    tree_->setHeaderHidden(true);
    tree_->setIconSize({16, 16});
    tree_->setAccessibleName("Implementation runs");
    new EmptyHint(tree_, "No runs yet. “New run…” takes a design from its Verilog to a layout, checked; each run is listed here.");
    layout->addWidget(tree_, 1);
    tools_ = new QLabel(this);
    tools_->setWordWrap(true);
    tools_->setContentsMargins(8, 6, 8, 6);
    layout->addWidget(tools_);
    connect(tree_, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* i) {
        const QString run = i->data(0, Qt::UserRole).toString();
        if (!run.isEmpty() && actions_.open) actions_.open(run);
    });
    connect(tree_, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* i) {
        const QString run = i->data(0, Qt::UserRole).toString();
        if (!run.isEmpty() && actions_.open) actions_.open(run);
    });
    poll_ = new QTimer(this);
    poll_->setInterval(3000);
    connect(poll_, &QTimer::timeout, this, [this] { if (isVisible()) refresh(); });
    poll_->start();

    QStringList missing;
    const cmd::Result found = session_.call("flow_tools");
    for (const auto& t : found.value.toArray())
        if (!t.toObject()["found"].toBool()) missing << t.toObject()["name"].toString();
    tools_->setText(missing.isEmpty() ? QString() : "Missing: " + missing.join(", ") + ". Run scripts/setup_eda_tools.sh, or set their variables.");
    tools_->setVisible(!missing.isEmpty());
    refresh();
}

QString ImplementPanel::toolsText() const { return tools_->text(); }

void ImplementPanel::refresh() {
    const QString keep = tree_->currentItem() ? tree_->currentItem()->data(0, Qt::UserRole).toString() : QString();
    const cmd::Result r = session_.call("flow_list");
    if (!r.ok) return;
    std::map<QString, QTreeWidgetItem*> designs;
    std::set<QString> open;
    for (int k = 0; k < tree_->topLevelItemCount(); ++k)
        if (!tree_->topLevelItem(k)->isExpanded()) open.insert(tree_->topLevelItem(k)->text(0));
    tree_->clear();
    QJsonArray listed = r.value.toArray();
    for (const auto& v : session_.call("flow_explore_list").value.toArray()) {
        QJsonObject o = v.toObject();
        o["run"] = o["explore"].toString();
        listed.append(o);
    }
    for (const auto& v : listed) {
        const QJsonObject o = v.toObject();
        const QString run = o["run"].toString(), design = run.section('/', 0, 0);
        auto [it, fresh] = designs.try_emplace(design, nullptr);
        if (fresh) {
            it->second = new QTreeWidgetItem(tree_, {design});
            it->second->setIcon(0, icons::get("implement"));
            it->second->setExpanded(!open.count(design));
        }
        const QString state = o["state"] == "done" && o["clean"].isBool() && !o["clean"].toBool() ? "not clean" : o["state"].toString();
        auto* item = new QTreeWidgetItem(it->second, {run.section('/', 1) + "  " + o["platform"].toString() + "  " + state});
        item->setData(0, Qt::UserRole, run);
        item->setForeground(0, stateColour(state));
        if (run == keep) tree_->setCurrentItem(item);
    }
}

void ImplementPanel::newRun() {
    // from the run in front, else the one selected (of a design selected, its latest)
    QString run = actions_.current ? actions_.current() : QString();
    if (const QTreeWidgetItem* at = tree_->currentItem(); run.isEmpty() && at) {
        run = at->data(0, Qt::UserRole).toString();
        if (run.isEmpty() && at->childCount()) run = at->child(at->childCount() - 1)->data(0, Qt::UserRole).toString();
    }
    const cmd::Result of = run.isEmpty() || run.contains("/explore.") ? cmd::Result{} : session_.call("flow_status", {{"run", run}, {"tail", 0}});
    const QString made = newRunDialog(session_, this, of.ok ? of.value.toObject() : QJsonObject{});
    if (made.isEmpty()) return;
    refresh();
    if (actions_.open) actions_.open(made);
}

}  // namespace app
