#include "app/ade_explorer.h"
#include "app/analysis_dialog.h"
#include "app/editor_items.h"
#include "app/theme.h"
#include "app/ui_commands.h"

#include "sim/ade.h"
#include "sim/analyses.h"
#include "sim/calc.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QCompleter>
#include <QDialog>
#include <QContextMenuEvent>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHelpEvent>
#include <QMenuBar>
#include <QRegularExpression>
#include <QScrollArea>
#include <QScrollBar>
#include <QStyledItemDelegate>
#include <QFormLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSplitter>
#include <QStatusBar>
#include <QTabWidget>
#include <QTableWidget>
#include <QTimer>
#include <QToolBar>
#include <QToolTip>
#include <QVBoxLayout>

namespace app {

namespace {

QTableWidget* table(const QStringList& headers, QWidget* parent) {
    auto* t = new QTableWidget(0, (int)headers.size(), parent);
    t->setHorizontalHeaderLabels(headers);
    t->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    t->verticalHeader()->hide();
    t->verticalHeader()->setDefaultSectionSize(26);
    t->setWordWrap(false);
    return t;
}

// A table's column widths: each as wide as what it holds, and the room left over (or missing) shared by the columns of long texts. They
// move only when something no longer fits, or the table is another size; a width set by hand stays
class Columns : public QObject {
public:
    Columns(QTableWidget* t, std::map<int, int> shares) : QObject(t), t_(t), shares_(std::move(shares)) {
        t->viewport()->installEventFilter(this);
        connect(t->horizontalHeader(), &QHeaderView::sectionResized, this, [this](int c) { if (!fitting_) byHand_.insert(c); });
        connect(t->model(), &QAbstractItemModel::columnsInserted, this, [this] { fit(); });
        connect(t->model(), &QAbstractItemModel::columnsRemoved, this, [this] { fit(); });
        connect(t->model(), &QAbstractItemModel::dataChanged, this, [this] { fit(); });
        connect(t->model(), &QAbstractItemModel::rowsInserted, this, [this] { fit(); });
    }
    bool eventFilter(QObject*, QEvent* e) override {
        if (e->type() == QEvent::Resize) fit();
        return false;
    }

private:
    QTableWidget* t_;
    std::map<int, int> shares_;
    std::set<int> byHand_;
    bool fitting_ = false, due_ = false;

    void fit() {  // once what is going on is done: a click under way finds its cell where it was
        if (due_) return;
        due_ = true;
        QTimer::singleShot(0, this, [this] { due_ = false, apply(); });
    }
    void apply() {
        const int room = t_->viewport()->width(), n = t_->columnCount();
        if (!t_->isVisible() || room <= 0 || !n) return;
        std::vector<int> width((size_t)n), least((size_t)n), effShare((size_t)n, 0);
        int sum = 0, shares = 0, now = 0, nonEmptyShares = 0;
        bool fits = true;
        for (int c = 0; c < n; ++c) {
            if (!shares_.count(c) || byHand_.count(c)) continue;
            bool hasContent = false;
            for (int r = 0; r < t_->rowCount() && !hasContent; ++r)
                if (t_->item(r, c) && !t_->item(r, c)->text().trimmed().isEmpty()) hasContent = true;
            if (hasContent) nonEmptyShares += shares_[c];
        }
        for (int c = 0; c < n; ++c) {
            const int head = t_->horizontalHeader()->sectionSizeHint(c), held = static_cast<QAbstractItemView*>(t_)->sizeHintForColumn(c) + 12;
            const int baseShare = shares_.count(c) ? shares_[c] : 0;
            bool hasContent = false;
            for (int r = 0; r < t_->rowCount() && !hasContent; ++r)
                if (t_->item(r, c) && !t_->item(r, c)->text().trimmed().isEmpty()) hasContent = true;
            const int share = (baseShare && (hasContent || nonEmptyShares == 0)) ? baseShare : 0;
            effShare[(size_t)c] = share;
            least[(size_t)c] = byHand_.count(c) ? t_->columnWidth(c) : share ? std::min(std::max(head, 90), std::max(head, held)) : std::max(head, hasContent ? held : head + 4);
            width[(size_t)c] = byHand_.count(c) ? t_->columnWidth(c) : std::max(head, hasContent ? held : head + 4);
            fits = fits && t_->columnWidth(c) >= width[(size_t)c];
            sum += width[(size_t)c], now += t_->columnWidth(c);
            if (!byHand_.count(c)) shares += share;
        }
        if (fits && now == room) return;
        if (sum <= room && shares) {
            int left = room - sum;
            for (const auto& [c, base] : shares_) {
                (void)base;
                const int share = c < n ? effShare[(size_t)c] : 0;
                if (share && !byHand_.count(c)) {
                    const int more = shares == share ? left : left * share / shares;
                    width[(size_t)c] += more, left -= more, shares -= share;
                }
            }
        } else {  // too much: the longest texts are cut first, none below its heading
            for (int over = sum - room; over > 0;) {
                int most = -1;
                for (const auto& [c, base] : shares_) {
                    (void)base;
                    if (c < n && width[(size_t)c] > least[(size_t)c] && (most < 0 || width[(size_t)c] > width[(size_t)most])) most = c;
                }
                if (most < 0) break;  // the rest is scrolled to
                const int cut = std::min({over, 8, width[(size_t)most] - least[(size_t)most]});
                width[(size_t)most] -= cut, over -= cut;
            }
        }
        fitting_ = true;
        for (int c = 0; c < n; ++c) t_->setColumnWidth(c, width[(size_t)c]);
        fitting_ = false;
    }
};

// What a right-click item is for, in the terms of app/editor_items.h: a row of one of the tables
constexpr int kTest = on::Instance, kVariable = on::Pin, kCorner = on::Shape, kOutput = on::Label, kNoRow = on::Nothing;
constexpr int kAnyRow = kTest | kVariable | kCorner | kOutput;
QString text(const QTableWidget* t, int row, int col) { return t->item(row, col) ? t->item(row, col)->text().trimmed() : QString(); }
bool ticked(const QTableWidget* t, int row) { return !t->item(row, 0) || !(t->item(row, 0)->flags() & Qt::ItemIsUserCheckable) || t->item(row, 0)->checkState() == Qt::Checked; }
void put(QTableWidget* t, int row, int col, const QString& v) { t->setItem(row, col, new QTableWidgetItem(v)); }
void check(QTableWidget* t, int row, bool v) {
    auto* i = new QTableWidgetItem;
    i->setFlags(Qt::ItemIsUserCheckable | Qt::ItemIsEnabled | Qt::ItemIsSelectable);
    i->setCheckState(v ? Qt::Checked : Qt::Unchecked);
    t->setItem(row, 0, i);
}
void blankCheck(QTableWidget* t, int row) {
    auto* i = new QTableWidgetItem;
    i->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
    t->setItem(row, 0, i);
}

// "k=v k2=v2"
QString pairs(const QJsonObject& o) {
    QStringList out;
    for (auto it = o.begin(); it != o.end(); ++it) out << it.key() + "=" + it.value().toString();
    return out.join(' ');
}
QJsonObject parsePairs(const QString& t, QString& error) {
    QJsonObject o;
    for (const QString& w : t.split(' ', Qt::SkipEmptyParts)) {
        const qsizetype eq = w.indexOf('=');
        if (eq <= 0 || eq == w.size() - 1) error = "'" + w + "' is not name=value";
        else o[w.left(eq)] = w.mid(eq + 1);
    }
    return o;
}
// "models.lib:tt; other.lib"
QString modelsText(const QJsonArray& ms) {
    QStringList out;
    for (const auto& v : ms) {
        const QJsonObject m = v.toObject();
        out << (m["section"].toString().isEmpty() ? m["file"].toString() : m["file"].toString() + ":" + m["section"].toString());
    }
    return out.join("; ");
}
QJsonArray parseModels(const QString& t) {
    QJsonArray out;
    for (const QString& part : t.split(';', Qt::SkipEmptyParts)) {
        const QString p = part.trimmed();
        if (p.isEmpty()) continue;
        const qsizetype colon = p.lastIndexOf(':');
        out.append(colon < 0 ? QJsonObject{{"file", p}} : QJsonObject{{"file", p.left(colon)}, {"section", p.mid(colon + 1)}});
    }
    return out;
}

QString shown(const QJsonValue& v) {
    const auto si = [](double x) { return QString::fromStdString(sim::si(x, 6)); };  // as a limit beside it is typed
    if (v.isDouble()) return si(v.toDouble());
    const QJsonObject o = v.toObject();
    if (o.contains("wave")) return QString("wave (%1 points)").arg(o["wave"].toInt());
    return QString("%1 %2 j%3").arg(si(o["re"].toDouble()), o["im"].toDouble() < 0 ? "-" : "+", si(std::abs(o["im"].toDouble())));
}

}  // namespace

AdeExplorer::AdeExplorer(Session& session, const QString& lib, const QString& cell, const QString& view, QWidget* parent)
    : QMainWindow(parent, Qt::Window), session_(session), lib_(lib), cell_(cell), view_(view), poll_(new QTimer(this)) {
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowTitle("ADE Explorer Editing: " + lib + " " + cell + " " + view);
    tests_ = table({"On", "Name", "Design (lib/cell/view)", "Analyses", "Models (file:section)", "Options", "Variables", "Acceleration"}, this);
    tests_->horizontalHeaderItem(7)->setToolTip("threads=4: how many threads a point takes; array=1: identical instances are solved as one; fast=1: transients of large transistor circuits on the GPU, or on every core, within about a picosecond of the general solver");
    vars_ = table({"Name", "Value (a list sweeps)"}, this);
    corners_ = table({"On", "Name", "Temperature", "Variables", "Models (file:section)"}, this);
    outputs_ = table({"Test", "Name", "Expression", "Min", "Max"}, this);
    mc_ = table({"Samples", "Seed", "Temperature", "Variables", "Models (file:section)", "Sampling (random or lhs)"}, this);
    mc_->setRowCount(1);
    for (auto [t, name] : {std::pair{tests_, "Tests"}, {vars_, "Variables"}, {corners_, "Corners"}, {outputs_, "Outputs"}, {mc_, "Monte Carlo"}}) t->setAccessibleName(name);
    notice_ = new QLabel(this);
    notice_->setAccessibleName("Setup notice");
    notice_->setWordWrap(true);
    // Two lines under the tables, always: nothing it says moves a row away from under the pointer
    notice_->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    notice_->setFixedHeight(2 * notice_->fontMetrics().lineSpacing() + 4);
    notice_->setMargin(2);
    temperature_ = new QLineEdit(this);
    accuracy_ = new QComboBox(this);
    accuracy_->setAccessibleName("Accuracy");
    accuracy_->setToolTip("The simulator's tolerances for every test: liberal is quick, conservative takes about three times the time steps; a test's own options win");
    accuracy_->setProperty("api", "ade_setup_set");
    accuracy_->addItems({"liberal", "moderate", "conservative"});
    nominal_ = new QCheckBox("Run the nominal corner", this);

    auto* setup = new QTabWidget(this);
    setup->addTab(tests_, "Tests");
    auto* varPage = new QWidget(this);
    auto* varLayout = new QFormLayout(varPage);
    varLayout->addRow("Temperature", temperature_);
    varLayout->addRow("Accuracy", accuracy_);
    varLayout->addRow(vars_);
    setup->addTab(varPage, "Variables");
    auto* cornerPage = new QWidget(this);
    auto* cornerLayout = new QVBoxLayout(cornerPage);
    cornerLayout->addWidget(nominal_);
    cornerLayout->addWidget(corners_);
    setup->addTab(cornerPage, "Corners");
    setup->addTab(mc_, "Monte Carlo");
    derivation_ = new QPlainTextEdit(this);
    derivation_->setReadOnly(true);
    derivation_->setFont(QFont("Menlo"));
    derivation_->setPlaceholderText("Select a result to see how it was computed: its equation, the parameters its point ran with, each step.");
    auto* split = new QSplitter(Qt::Vertical, this);
    auto* above = new QWidget(this);
    auto* aboveLayout = new QVBoxLayout(above);
    aboveLayout->setContentsMargins(0, 0, 0, 0);
    aboveLayout->setSpacing(0);
    aboveLayout->addWidget(setup, 1);
    aboveLayout->addWidget(notice_);
    split->addWidget(above);
    hints_ = new QWidget(this);
    hints_->setAccessibleName("Hints");
    new QVBoxLayout(hints_);
    // the results: each point (Detail), Assembler's spec sheet (Summary), and a comparison with another history
    summary_ = table({"Test", "Output", "Spec", "n", "Min", "Max", "Pass", "Worst point", "Margin"}, this);
    compare_ = table({"Point", "Output", "This", "Other", "Change", "Relative", "Spec"}, this);
    for (QTableWidget* t : {summary_, compare_}) t->setEditTriggers(QAbstractItemView::NoEditTriggers), chooseFor(t);
    summary_->setAccessibleName("Results");
    compare_->setAccessibleName("Comparison");
    yield_ = new QLabel(this);
    against_ = new QComboBox(this);
    against_->setAccessibleName("Compare with");
    against_->setProperty("api", "ade_view_compare");
    changeIs_ = new QLabel(this);
    changeIs_->setAccessibleName("What a change is");
    changeIs_->setWordWrap(true);
    results_ = new QTabWidget(this);
    auto* results = results_;
    results->addTab(outputs_, "Detail");
    auto* sumPage = new QWidget(this);
    auto* sumLayout = new QVBoxLayout(sumPage);
    sumLayout->addWidget(yield_);
    sumLayout->addWidget(summary_);
    results->addTab(sumPage, "Summary");
    auto* cmpPage = new QWidget(this);
    auto* cmpLayout = new QVBoxLayout(cmpPage);
    cmpLayout->setContentsMargins(6, 4, 0, 0);
    cmpLayout->setSpacing(4);
    auto* cmpRow = new QHBoxLayout;
    cmpRow->addWidget(new QLabel("Compare with", this));
    cmpRow->addWidget(against_, 1);
    cmpLayout->addLayout(cmpRow);
    cmpLayout->addWidget(changeIs_);
    cmpLayout->addWidget(compare_, 1);
    results->addTab(cmpPage, "Compare");
    split->addWidget(results);
    // How a result came about, and what is wrong with a run: a pane of one size, whatever is in it
    about_ = new QTabWidget(this);
    about_->setDocumentMode(true);
    about_->addTab(derivation_, "Derivation");
    auto* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidget(hints_);
    about_->addTab(scroll, "Hints");
    split->addWidget(about_);
    split->setChildrenCollapsible(false);
    outputs_->setMinimumHeight(180);
    split->setSizes({160, 350, 105});
    for (const auto& [k, part] : {std::pair{0, 1}, {1, 5}, {2, 1}}) split->setStretchFactor(k, part);
    derivation_->setMinimumHeight(48);
    setCentralWidget(split);
    new Columns(tests_, {{2, 2}, {3, 3}, {4, 3}, {5, 1}, {6, 1}});
    new Columns(vars_, {{1, 1}});
    new Columns(corners_, {{3, 1}, {4, 2}});
    new Columns(outputs_, {{1, 1}, {2, 4}});
    new Columns(mc_, {{3, 1}, {4, 2}});
    new Columns(summary_, {{1, 1}, {7, 2}});
    new Columns(compare_, {{0, 2}, {1, 1}});

    QMenu* rows = menuBar()->addMenu("&Setup");
    addItem(this, rows, "Copy Row", QKeySequence("Ctrl+D"), "ade_row_copy", kAnyRow, [this] { rowAction("copy"); })->setToolTip("A test's copy has its models, options and outputs: change its design, and the two can be compared");
    addItem(this, rows, "Delete Row", QKeySequence("Ctrl+Backspace"), "ade_row_delete", kAnyRow, [this] { rowAction("delete"); });
    addItem(this, rows, "Turn On or Off", QKeySequence("Ctrl+T"), "ade_row_enable", kTest | kCorner, [this] { rowAction("enable"); });
    addItem(this, rows, "Move Up", QKeySequence("Alt+Up"), "ade_row_move", kTest | kCorner | kOutput, [this] { rowAction("up"); });
    addItem(this, rows, "Move Down", QKeySequence("Alt+Down"), "ade_row_move", kTest | kCorner | kOutput, [this] { rowAction("down"); });
    rows->addSeparator();
    addItem(this, rows, "Put Back What Was Saved", {}, "ade_view_revert", kAnyRow, [this] { rowAction("revert"); });
    addItem(this, rows, "Undo", QKeySequence::Undo, "edit_undo", kAnyRow | kNoRow, [this] { step("edit_undo"); });
    addItem(this, rows, "Redo", QKeySequence::Redo, "edit_redo", kAnyRow | kNoRow, [this] { step("edit_redo"); });
    active_ = tests_;
    for (auto [t, what] : {std::pair{tests_, kTest}, {vars_, kVariable}, {corners_, kCorner}, {outputs_, kOutput}}) {
        t->installEventFilter(this);
        t->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(t, &QTableWidget::customContextMenuRequested, this, [this, t = t, what = what](const QPoint& at) {
            active_ = t;
            const int row = t->rowAt(at.y());
            if (row >= 0) t->setCurrentCell(row, std::max(0, t->columnAt(at.x())));
            itemsFor(this, row >= 0 && row < t->rowCount() - 1 ? what : kNoRow)->popup(t->viewport()->mapToGlobal(at));
        });
    }

    QToolBar* bar = addToolBar("ADE");
    bar->addAction("Analyses…", this, [this] { editAnalyses(); })->setToolTip("The selected test's analyses, as forms (also: double-click its Analyses)");
    bar->addSeparator();
    bar->addAction("Run", this, [this] { run(); });
    bar->addAction("Run Monte Carlo", this, [this] { run("montecarlo"); });
    bar->addAction("High Sigma", this, [this] { highSigma(); })->setToolTip("How often the selected output misses its spec, down to one sample in a billion, by some 3,000 simulations of the Monte Carlo setup");
    bar->addAction("Run Plan", this, &AdeExplorer::runPlan);
    bar->addAction("Stop", this, &AdeExplorer::stop);
    bindActions(this, {{"Analyses…", "ade_view_analyses"}, {"Run", "ade_view_run"}, {"Run Monte Carlo", "ade_view_run"}, {"High Sigma", "ade_view_high_sigma"}, {"Run Plan", "ade_view_run_plan"}, {"Stop", "ade_view_stop"}});
    bar->addSeparator();
    bar->addWidget(new QLabel(" History ", this));
    history_ = new QComboBox(this);
    history_->setMinimumContentsLength(14);
    bar->addWidget(history_);
    status_ = new QLabel(this);
    statusBar()->addWidget(status_, 1);

    for (QTableWidget* t : {tests_, vars_, corners_, outputs_, mc_}) {
        connect(t, &QTableWidget::itemChanged, this, [this](QTableWidgetItem* i) {
            if (loading_) return;
            QTableWidget* tw = i->tableWidget();
            if ((tw == tests_ || tw == corners_) && i->column() > 0 && !i->text().trimmed().isEmpty()) {
                QTableWidgetItem* box = tw->item(i->row(), 0);
                if (!box || !(box->flags() & Qt::ItemIsUserCheckable)) {
                    loading_ = true;
                    check(tw, i->row(), true);
                    loading_ = false;
                }
            }
            // a test renamed: its outputs follow it
            const QString old = i->tableWidget() == tests_ && i->column() == 1 && tests_->item(i->row(), 0) ? tests_->item(i->row(), 0)->data(Qt::UserRole).toJsonObject()["name"].toString() : QString();
            if (!old.isEmpty() && !i->text().trimmed().isEmpty() && i->text().trimmed() != old) {
                loading_ = true;
                for (int k = 0; k < outputs_->rowCount(); ++k)
                    if (text(outputs_, k, 0) == old) outputs_->item(k, 0)->setText(i->text().trimmed());
                loading_ = false;
            }
            commit();
        });
        chooseFor(t);
    }
    // A double click on a test's analyses opens their forms; typing still edits the text
    tests_->setEditTriggers(QAbstractItemView::EditKeyPressed | QAbstractItemView::AnyKeyPressed);
    connect(tests_, &QTableWidget::cellDoubleClicked, this, [this](int row, int col) {
        if (col == 3) editAnalyses(text(tests_, row, 1));
        else if (tests_->item(row, col)) tests_->editItem(tests_->item(row, col));
    });
    connect(temperature_, &QLineEdit::editingFinished, this, [this] { if (!loading_) commit(); });
    connect(accuracy_, &QComboBox::currentTextChanged, this, [this] { if (!loading_) commit(); });
    connect(nominal_, &QCheckBox::toggled, this, [this] { if (!loading_) commit(); });
    connect(history_, &QComboBox::currentTextChanged, this, [this](const QString& h) { if (!loading_) showHistory(h); });
    connect(poll_, &QTimer::timeout, this, &AdeExplorer::poll);
    rarePoll_ = new QTimer(this);
    rarePoll_->setInterval(400);
    connect(rarePoll_, &QTimer::timeout, this, &AdeExplorer::followHighSigma);
    connect(against_, &QComboBox::currentTextChanged, this, [this] { if (!loading_) fillComparison(); });
    connect(summary_, &QTableWidget::currentCellChanged, this, [this](int row) {
        if (row >= 0 && summary_->item(row, 8)) derivation_->setPlainText(summary_->item(row, 8)->toolTip());
    });
    connect(outputs_, &QTableWidget::cellDoubleClicked, this, [this](int row, int col) { openResult(row, col); });
    connect(outputs_, &QTableWidget::currentCellChanged, this, [this](int row, int col) {
        derivation_->setPlainText(derivation(row, col));
        if (!derivation_->toPlainText().isEmpty() && !loading_) about_->setCurrentIndex(0);
    });
    connect(&session_, &Session::changed, this, [this] { if (!loading_) load(); });
    connect(&session_, &Session::called, this, [this](const QString& name, const QJsonObject& a, const cmd::Result& r, bool) {  // a run of this view that a script made, or an assistant
        const QJsonObject mine = args(), run = r.value.toObject();
        if (name == "ade_run" && r.ok && running_.isEmpty() && run["points"].isArray() && a["library"] == mine["library"] && a["cell"] == mine["cell"] && a["view"] == mine["view"]) select(run["name"].toString());
    });
    load();
    resize(1100, 700);
}

AnalysisDialog* AdeExplorer::editAnalyses(QString test, const QString& type) {
    if (test.isEmpty()) test = text(tests_, std::max(0, tests_->currentRow()), 1);
    commit(true);  // the form starts from the setup as shown, a new simulation's starting test with it
    adopting_ = test;  // a test half typed in the table: the form's replaces it
    auto* d = new AnalysisDialog(session_, args(), test, type, this);
    connect(d, &QDialog::finished, this, [this] { adopting_.clear(); });
    d->open();
    return d;
}

QJsonObject AdeExplorer::args() const { return {{"library", lib_}, {"cell", cell_}, {"view", view_}}; }
QString AdeExplorer::status() const { return status_->text(); }

QStringList AdeExplorer::histories() const {
    QStringList out;
    for (int k = 0; k < history_->count(); ++k) out << history_->itemText(k);
    return out;
}

void AdeExplorer::load() {
    const cmd::Result r = session_.call("ade_setup_get", args());
    if (!r.ok) {
        status_->setText("✗ " + r.error);
        return;
    }
    QJsonObject s = r.value.toObject();
    proposed_ = s.isEmpty();
    QString notice;
    if (proposed_) {  // a new simulation: one test filled in, written only once it is changed or run
        const QJsonObject start = session_.call("ade_setup_suggest", args()).value.toObject();
        s = start["setup"].toObject();
        notice = start["notice"].toString();
    }
    // Rows not saved yet are kept as typed, over what the database holds
    struct Kept { QTableWidget* table; QJsonObject saved; QStringList cells; Qt::CheckState checked; };
    std::vector<Kept> kept;
    for (QTableWidget* t : {tests_, vars_, corners_, outputs_, mc_})
        for (int row = 0; row < t->rowCount(); ++row) {
            if (!t->item(row, 0) || t->item(row, 0)->data(Qt::UserRole + 1).toString().isEmpty()) continue;
            Kept k{t, t->item(row, 0)->data(Qt::UserRole).toJsonObject(), {}, t->item(row, 0)->checkState()};
            for (int c = 0; c < (t == outputs_ ? 5 : t->columnCount()); ++c) k.cells << text(t, row, c);
            kept.push_back(k);
        }

    // and each table stays where it is, its current cell and what is scrolled to
    struct Place { QTableWidget* table; int row, column, x, y; };
    std::vector<Place> places;
    for (QTableWidget* t : {tests_, vars_, corners_, outputs_, mc_}) places.push_back({t, t->currentRow(), t->currentColumn(), t->horizontalScrollBar()->value(), t->verticalScrollBar()->value()});

    loading_ = true;
    const auto saved = [](QTableWidget* t, int row, const QJsonObject& o) {
        if (!t->item(row, 0)) put(t, row, 0, "");
        t->item(row, 0)->setData(Qt::UserRole, o);
    };
    const QJsonArray ts = s["tests"].toArray(), cs = s["corners"].toArray(), os = s["outputs"].toArray();
    const QJsonObject vs = s["variables"].toObject();
    tests_->setRowCount(0);
    tests_->setRowCount((int)ts.size() + 1);
    for (int k = 0; k <= ts.size(); ++k) {
        const QJsonObject t = k < ts.size() ? ts[k].toObject() : QJsonObject();
        if (k < ts.size()) check(tests_, k, t["enabled"].toBool(true));
        else blankCheck(tests_, k);
        put(tests_, k, 1, t["name"].toString());
        put(tests_, k, 2, t["design"].toString());
        put(tests_, k, 3, sim::analysesText(t["analyses"].toArray()));
        put(tests_, k, 4, modelsText(t["models"].toArray()));
        put(tests_, k, 5, pairs(t["options"].toObject()));
        put(tests_, k, 6, pairs(t["variables"].toObject()));
        put(tests_, k, 7, pairs(t["acceleration"].toObject()));
        if (k < ts.size()) saved(tests_, k, t);
    }
    vars_->setRowCount(0);
    vars_->setRowCount((int)vs.size() + 1);
    int row = 0;
    for (auto it = vs.begin(); it != vs.end(); ++it, ++row) {
        put(vars_, row, 0, it.key()), put(vars_, row, 1, it.value().toString());
        saved(vars_, row, {{"name", it.key()}, {"value", it.value()}});
    }
    put(vars_, row, 0, ""), put(vars_, row, 1, "");
    corners_->setRowCount(0);
    corners_->setRowCount((int)cs.size() + 1);
    for (int k = 0; k <= cs.size(); ++k) {
        const QJsonObject c = k < cs.size() ? cs[k].toObject() : QJsonObject();
        if (k < cs.size()) check(corners_, k, c["enabled"].toBool(true));
        else blankCheck(corners_, k);
        put(corners_, k, 1, c["name"].toString());
        put(corners_, k, 2, c["temperature"].toString());
        put(corners_, k, 3, pairs(c["variables"].toObject()));
        put(corners_, k, 4, modelsText(c["models"].toArray()));
        if (k < cs.size()) saved(corners_, k, c);
    }
    outputs_->setRowCount(0);
    outputs_->setRowCount((int)os.size() + 1);
    for (int k = 0; k <= os.size(); ++k) {
        const QJsonObject o = k < os.size() ? os[k].toObject() : QJsonObject();
        int c = 0;
        for (const char* key : {"test", "name", "expression", "min", "max"}) put(outputs_, k, c++, o[key].toString());
        if (k < os.size()) saved(outputs_, k, o);
    }
    const QJsonObject mcs = s["montecarlo"].toObject();
    put(mc_, 0, 0, mcs.contains("samples") ? QString::number(mcs["samples"].toInt()) : QString());
    put(mc_, 0, 1, mcs.contains("seed") ? QString::number(mcs["seed"].toInt()) : QString());
    put(mc_, 0, 2, mcs["temperature"].toString());
    put(mc_, 0, 3, pairs(mcs["variables"].toObject()));
    put(mc_, 0, 4, modelsText(mcs["models"].toArray()));
    put(mc_, 0, 5, mcs["sampling"].toString());
    saved(mc_, 0, mcs);
    temperature_->setText(s["temperature"].toString());
    accuracy_->setCurrentText(s["accuracy"].toString("moderate"));
    nominal_->setChecked(s["nominal"].toBool(true));

    for (const Kept& k : kept) {
        QTableWidget* t = k.table;
        if (t == tests_ && k.saved.isEmpty() && !adopting_.isEmpty() && k.cells.value(1) == adopting_) continue;
        const QString name = k.saved["name"].toString();
        int at = t == mc_ ? 0 : -1;
        for (int i = 0; i < t->rowCount() && at < 0; ++i)
            if (!name.isEmpty() && t->item(i, 0) && t->item(i, 0)->data(Qt::UserRole).toJsonObject()["name"].toString() == name) at = i;
        if (at < 0) {  // before the blank row
            at = t->rowCount() - 1;
            t->insertRow(at);
        }
        for (int c = 0; c < k.cells.size(); ++c) {
            if (c == 0 && (t == tests_ || t == corners_)) check(t, at, k.checked == Qt::Checked);
            else put(t, at, c, k.cells[c]);
        }
        saved(t, at, k.saved);
    }
    const QString current = history_->currentText();
    history_->clear();
    for (const auto& h : session_.call("ade_history_list", args()).value.toArray()) history_->addItem(h.toString());
    history_->setCurrentText(current.isEmpty() ? history_->itemText(history_->count() - 1) : current);
    std::vector<Reason> why;
    baseline_ = collect(why);
    mark(why);
    if (!notice.isEmpty()) say(notice);
    loading_ = false;
    showHistory(history_->currentText());
    for (const Place& p : places) {
        if (p.row >= 0 && p.row < p.table->rowCount() && p.column < p.table->columnCount()) p.table->setCurrentCell(p.row, p.column);
        p.table->horizontalScrollBar()->setValue(p.x), p.table->verticalScrollBar()->setValue(p.y);
    }
}

QJsonObject AdeExplorer::collect(std::vector<Reason>& why) {
    QJsonObject s{{"tests", QJsonArray()}, {"variables", QJsonObject()}, {"corners", QJsonArray()}, {"outputs", QJsonArray()}, {"nominal", nominal_->isChecked()}};
    if (!temperature_->text().trimmed().isEmpty()) s["temperature"] = temperature_->text().trimmed();
    if (accuracy_->currentText() != "moderate") s["accuracy"] = accuracy_->currentText();
    // "" and the setup takes it, else what the simulator's reading of it says is wrong
    const auto take = [&s](const QJsonObject& with) -> QString {
        try {
            sim::validateSetup(with);
        } catch (const std::exception& e) {
            static const QRegularExpression where("^setup: (\\w+(\\[\\d+\\])?\\.?)?");
            return QString::fromUtf8(e.what()).remove(where);
        }
        s = with;
        return {};
    };
    const auto append = [&s, &take](const char* list, const QJsonObject& o) {
        QJsonObject with = s;
        QJsonArray a = with[list].toArray();
        a.append(o);
        with[list] = a;
        return take(with);
    };
    if (const QString e = take(s); !e.isEmpty()) {
        why.push_back({nullptr, -1, "temperature: " + e, true});
        s.remove("temperature");
        if (baseline_.contains("temperature")) s["temperature"] = baseline_["temperature"];
    }
    const auto last = [](const QTableWidget* t, int row) { return t->item(row, 0) ? t->item(row, 0)->data(Qt::UserRole).toJsonObject() : QJsonObject(); };
    const auto boxed = [](QJsonObject o, bool yes) {  // its box is taken at its word, whatever else is not right yet
        o["enabled"] = yes;
        return o;
    };
    const auto touched = [](const QTableWidget* t, int row, int from, int to) {
        for (int c = from; c < to; ++c)
            if (!text(t, row, c).isEmpty()) return true;
        return false;
    };
    const auto lacks = [](std::initializer_list<std::pair<bool, const char*>> needs) {
        QStringList out;
        for (const auto& [missing, what] : needs)
            if (missing) out << what;
        return out.isEmpty() ? QString() : "needs " + out.join(", ");
    };

    for (int k = 0; k < tests_->rowCount(); ++k) {
        const QJsonObject before = last(tests_, k);
        QString e = lacks({{text(tests_, k, 1).isEmpty(), "a name"}, {text(tests_, k, 2).isEmpty(), "a design (lib/cell/view)"}, {text(tests_, k, 3).isEmpty(), "an analysis (Analyses…)"}});
        if (text(tests_, k, 1).isEmpty() && !before.isEmpty()) {  // a cleared name removes it, unless an output still measures it
            bool measured = false;
            for (int o = 0; o < outputs_->rowCount(); ++o) measured = measured || (!text(outputs_, o, 1).isEmpty() && text(outputs_, o, 0) == before["name"].toString());
            if (measured) why.push_back({tests_, k, "outputs still measure " + before["name"].toString() + ": clear their names first", true}), append("tests", before);
            continue;
        }
        if (!touched(tests_, k, 1, 8)) continue;
        QString parse;
        QJsonObject t{{"name", text(tests_, k, 1)}, {"design", text(tests_, k, 2)}, {"enabled", ticked(tests_, k)}, {"analyses", sim::parseAnalyses(text(tests_, k, 3), parse)}};
        if (const QJsonArray m = parseModels(text(tests_, k, 4)); !m.isEmpty()) t["models"] = m;
        if (const QJsonObject o = parsePairs(text(tests_, k, 5), parse); !o.isEmpty()) t["options"] = o;
        if (const QJsonObject v = parsePairs(text(tests_, k, 6), parse); !v.isEmpty()) t["variables"] = v;
        if (const QJsonObject x = parsePairs(text(tests_, k, 7), parse); !x.isEmpty()) t["acceleration"] = x;
        if (e.isEmpty()) e = parse;
        if (e.isEmpty()) e = append("tests", t);
        if (e.isEmpty()) continue;
        why.push_back({tests_, k, e, !before.isEmpty() && ticked(tests_, k)});
        if (!before.isEmpty()) append("tests", boxed(before, ticked(tests_, k)));
    }
    for (int k = 0; k < vars_->rowCount(); ++k) {
        const QJsonObject before = last(vars_, k);
        const QString name = text(vars_, k, 0), value = text(vars_, k, 1);
        if ((name.isEmpty() && !before.isEmpty()) || !touched(vars_, k, 0, 2)) continue;
        QString e = lacks({{name.isEmpty(), "a name"}, {value.isEmpty(), "a value"}});
        if (e.isEmpty() && s["variables"].toObject().contains(name)) e = "another row has this name";
        if (e.isEmpty()) {
            QJsonObject with = s, v = s["variables"].toObject();
            v[name] = value;
            with["variables"] = v;
            e = take(with);
        }
        if (e.isEmpty()) continue;
        why.push_back({vars_, k, e, !before.isEmpty()});
        if (!before.isEmpty()) {
            QJsonObject v = s["variables"].toObject();
            v[before["name"].toString()] = before["value"];
            s["variables"] = v;
        }
    }
    for (int k = 0; k < corners_->rowCount(); ++k) {
        const QJsonObject before = last(corners_, k);
        if ((text(corners_, k, 1).isEmpty() && !before.isEmpty()) || !touched(corners_, k, 1, 5)) continue;
        QString parse;
        QJsonObject c{{"name", text(corners_, k, 1)}, {"enabled", ticked(corners_, k)}};
        if (!text(corners_, k, 2).isEmpty()) c["temperature"] = text(corners_, k, 2);
        if (const QJsonObject v = parsePairs(text(corners_, k, 3), parse); !v.isEmpty()) c["variables"] = v;
        if (const QJsonArray m = parseModels(text(corners_, k, 4)); !m.isEmpty()) c["models"] = m;
        QString e = lacks({{text(corners_, k, 1).isEmpty(), "a name"}});
        if (e.isEmpty()) e = parse;
        if (e.isEmpty()) e = append("corners", c);
        if (e.isEmpty()) continue;
        why.push_back({corners_, k, e, !before.isEmpty() && ticked(corners_, k)});
        if (!before.isEmpty()) append("corners", boxed(before, ticked(corners_, k)));
    }
    const QJsonArray tests = s["tests"].toArray();
    for (int k = 0; k < outputs_->rowCount(); ++k) {
        const QJsonObject before = last(outputs_, k);
        if ((text(outputs_, k, 1).isEmpty() && !before.isEmpty()) || !touched(outputs_, k, 0, 5)) continue;
        if (text(outputs_, k, 0).isEmpty() && tests.size() == 1) outputs_->item(k, 0)->setText(tests[0].toObject()["name"].toString());  // the only test there is
        QJsonObject o{{"test", text(outputs_, k, 0)}, {"name", text(outputs_, k, 1)}, {"expression", text(outputs_, k, 2)}};
        if (!text(outputs_, k, 3).isEmpty()) o["min"] = text(outputs_, k, 3);
        if (!text(outputs_, k, 4).isEmpty()) o["max"] = text(outputs_, k, 4);
        QString e = lacks({{text(outputs_, k, 0).isEmpty(), "a test"}, {text(outputs_, k, 1).isEmpty(), "a name"}, {text(outputs_, k, 2).isEmpty(), "an expression"}});
        if (e.isEmpty()) e = append("outputs", o);
        if (e.isEmpty()) continue;
        why.push_back({outputs_, k, e, !before.isEmpty()});
        if (!before.isEmpty()) append("outputs", before);
    }
    if (touched(mc_, 0, 0, 6)) {  // a Monte Carlo section once it has a sample count
        QString e = lacks({{text(mc_, 0, 0).isEmpty(), "the number of samples"}});
        bool ok = false;
        QJsonObject mc{{"samples", text(mc_, 0, 0).toInt(&ok)}};
        if (e.isEmpty() && !ok) e = "Monte Carlo samples: '" + text(mc_, 0, 0) + "' is not a whole number";
        if (!text(mc_, 0, 1).isEmpty()) {
            mc["seed"] = text(mc_, 0, 1).toInt(&ok);
            if (e.isEmpty() && !ok) e = "Monte Carlo seed: '" + text(mc_, 0, 1) + "' is not a whole number";
        }
        if (!text(mc_, 0, 2).isEmpty()) mc["temperature"] = text(mc_, 0, 2);
        QString parse;
        if (const QJsonObject v = parsePairs(text(mc_, 0, 3), parse); !v.isEmpty()) mc["variables"] = v;
        if (const QJsonArray m = parseModels(text(mc_, 0, 4)); !m.isEmpty()) mc["models"] = m;
        if (!text(mc_, 0, 5).isEmpty()) mc["sampling"] = text(mc_, 0, 5);
        if (e.isEmpty()) e = parse;
        if (e.isEmpty()) {
            QJsonObject with = s;
            with["montecarlo"] = mc;
            e = take(with);
        }
        if (!e.isEmpty()) {
            const QJsonObject before = last(mc_, 0);
            why.push_back({mc_, 0, e, true});  // a Monte Carlo run is of this row, saved before or not
            if (!before.isEmpty()) s["montecarlo"] = before;
        }
    }
    return s;
}

void AdeExplorer::mark(const std::vector<Reason>& why) {
    const bool was = loading_;
    loading_ = true;
    QStringList lines;
    for (QTableWidget* t : {tests_, vars_, corners_, outputs_, mc_}) {
        for (int row = 0; row < t->rowCount(); ++row) {
            QString e;
            for (const Reason& r : why)
                if (r.table == t && r.row == row) e = r.why;
            for (int c = 0; c < (t == outputs_ ? 5 : t->columnCount()); ++c) {
                if (!t->item(row, c)) put(t, row, c, "");
                QColor tint = Theme::current().fail;
                tint.setAlpha(60);
                t->item(row, c)->setBackground(e.isEmpty() ? QBrush() : QBrush(tint));
                t->item(row, c)->setToolTip(e.isEmpty() ? QString() : "Not saved: " + e);
            }
            t->item(row, 0)->setData(Qt::UserRole + 1, e);
        }
        // a blank row to add to, always
        if (t == mc_) continue;
        bool blank = t->rowCount() > 0;
        for (int c = t == tests_ || t == corners_ ? 1 : 0; blank && c < (t == outputs_ ? 5 : t->columnCount()); ++c) blank = text(t, t->rowCount() - 1, c).isEmpty();
        if (!blank) {
            const int row = t->rowCount();
            t->insertRow(row);
            for (int c = 0; c < (t == outputs_ ? 5 : t->columnCount()); ++c) put(t, row, c, "");
            if (t == tests_ || t == corners_) blankCheck(t, row);
        }
    }
    for (const Reason& r : why) lines << called(r) + ": " + r.why;
    say(lines.isEmpty() ? QString() : "Not saved yet — " + lines.join("; "));
    if (!lines.isEmpty()) status_->setText("✗ " + lines.join("; "));
    loading_ = was;
}

QString AdeExplorer::called(const Reason& r) {
    if (!r.table) return "Variables";
    const QString name = text(r.table, r.row, r.table == tests_ || r.table == corners_ || r.table == outputs_ ? 1 : 0);
    return r.table->accessibleName() + " row " + QString::number(r.row + 1) + (r.table == mc_ || name.isEmpty() ? QString() : " (" + name + ")");
}

void AdeExplorer::say(const QString& notice) {
    notice_->setText(notice.isEmpty() ? "Right-click a row to copy it, move it, turn it off or delete it." : notice);
    notice_->setToolTip(notice);  // two lines may not hold it all
    notice_->setEnabled(!notice.isEmpty());
}

bool AdeExplorer::commit(bool always) {
    std::vector<Reason> why;
    const QJsonObject setup = collect(why);
    mark(why);
    if (setup == baseline_ && !(always && proposed_)) {
        if (why.empty()) status_->setText("Setup saved");
        return true;
    }
    QJsonObject a = args();
    a["setup"] = setup;
    const cmd::Result r = session_.call("ade_setup_set", a);
    if (!r.ok) {
        status_->setText("✗ " + r.error);
        say("Not saved — " + r.error);
        return false;
    }
    baseline_ = setup;
    proposed_ = false;
    if (why.empty()) status_->setText("Setup saved");
    return true;
}

QStringList AdeExplorer::choices(const QTableWidget* t, int row, int col) const {
    QStringList out;
    const QString column = t->horizontalHeaderItem(col)->text();
    const auto designs = [this] {
        QStringList d;
        for (const auto& l : session_.call("workspace_libraries").value.toArray()) {
            const QJsonObject cells = session_.call("library_views", {{"library", l}}).value.toObject();
            for (auto c = cells.begin(); c != cells.end(); ++c)
                for (const auto& v : c.value().toArray())
                    if (v.toObject()["type"] == "schematic" || v.toObject()["type"] == "config") d << l.toString() + "/" + c.key() + "/" + v.toObject()["view"].toString();
        }
        return d;
    };
    if (t == tests_ && col == 2) {  // the other views of the design there first (its config beside its schematic), then this cell's, then all
        QStringList all = designs();
        const QString now = text(t, row, col).section('/', 0, 1) + "/", own = lib_ + "/" + cell_ + "/";
        std::stable_sort(all.begin(), all.end(), [&](const QString& a, const QString& b) {
            const auto rank = [&](const QString& d) { return now.size() > 1 && d.startsWith(now) ? 0 : d.startsWith(own) ? 1 : 2; };
            return rank(a) < rank(b);
        });
        return all;
    }
    if (t == outputs_ && col == 0) {
        for (int k = 0; k < tests_->rowCount(); ++k)
            if (!text(tests_, k, 1).isEmpty()) out << text(tests_, k, 1);
    } else if (t == outputs_ && col == 2) {  // a voltage at a net or a part's terminal, a source's current, by what the test runs
        const QString test = text(outputs_, row, 0);
        for (int k = 0; k < tests_->rowCount(); ++k) {
            if (text(tests_, k, 1) != test && !(test.isEmpty() && k == 0)) continue;
            const QStringList d = text(tests_, k, 2).split('/');
            if (d.size() != 3) continue;
            const QJsonObject a{{"library", d[0]}, {"cell", d[1]}, {"view", d[2]}};
            const QJsonObject names = session_.call("analysis_names", a).value.toObject();
            QStringList kinds;
            QString error;
            for (const auto& x : sim::parseAnalyses(text(tests_, k, 3), error)) {
                const QString type = x.toObject()["type"].toString();
                const QString kind = type == "tran" ? "T" : type == "ac" ? "F" : type == "dc" ? "DC" : type == "op" ? "OP" : "";
                if (!kind.isEmpty()) kinds << kind;
            }
            for (const QString& kind : kinds) {
                for (const auto& n : names["nets"].toArray())
                    if (n.toString() != "0") out << "V" + kind + "(" + n.toString() + ")";
                for (const auto& v : names["vsources"].toArray()) out << "I" + kind + "(" + v.toString() + ")";
                for (const auto& p : names["terminals"].toArray()) out << "V" + kind + "(" + p.toObject()["net"].toString() + ")  at " + p.toObject()["terminal"].toString();
            }
        }
    } else if (column.startsWith("Models")) {  // the sections of the model files in the cell, or in the first test's: each choice swaps one
        QString now = text(t, row, col);
        if (now.isEmpty() && tests_->rowCount()) now = text(tests_, 0, 4);
        const QJsonArray models = parseModels(now);
        const QString base = QFileInfo(session_.workspaceFile()).absolutePath();
        for (int m = 0; m < models.size(); ++m) {
            const QString file = models[m].toObject()["file"].toString();
            QFile f(QDir(base).absoluteFilePath(file));
            if (!f.open(QIODevice::ReadOnly)) continue;
            static const QRegularExpression section("^\\s*\\.lib\\s+([A-Za-z0-9_]+)\\s*$", QRegularExpression::CaseInsensitiveOption | QRegularExpression::MultilineOption);
            for (auto i = section.globalMatch(QString::fromUtf8(f.readAll())); i.hasNext();) {
                QJsonArray with = models;
                with[m] = QJsonObject{{"file", file}, {"section", i.next().captured(1)}};
                out << modelsText(with);
            }
        }
    }
    out.removeDuplicates();
    return out;
}

namespace {
// A cell that names something of the design: typed, or picked from a list that opens with it
class Chooser : public QStyledItemDelegate {
public:
    Chooser(std::function<QStringList(int, int)> list, QObject* parent) : QStyledItemDelegate(parent), list_(std::move(list)) {}
    QWidget* createEditor(QWidget* parent, const QStyleOptionViewItem& o, const QModelIndex& i) const override {
        const QStringList items = list_(i.row(), i.column());
        if (items.isEmpty()) return QStyledItemDelegate::createEditor(parent, o, i);
        auto* box = new QComboBox(parent);
        box->setEditable(true);
        box->setInsertPolicy(QComboBox::NoInsert);
        box->addItems(items);
        box->setAccessibleName("choice");
        // Typing any part of a name narrows the list to those that hold it
        box->completer()->setCompletionMode(QCompleter::PopupCompletion);
        box->completer()->setFilterMode(Qt::MatchContains);
        box->completer()->setCaseSensitivity(Qt::CaseInsensitive);
        return box;
    }
    void updateEditorGeometry(QWidget* w, const QStyleOptionViewItem& o, const QModelIndex& i) const override {  // as wide as its text, over the cells beside it
        QStyledItemDelegate::updateEditorGeometry(w, o, i);
        const QRect cell = w->geometry(), room = w->parentWidget()->rect();
        const int wide = std::min(std::max(cell.width(), w->fontMetrics().horizontalAdvance(i.data().toString()) + 60), room.width());
        w->setGeometry(std::max(0, std::min(cell.x(), room.right() + 1 - wide)), cell.y(), wide, cell.height());
    }
    bool helpEvent(QHelpEvent* e, QAbstractItemView* view, const QStyleOptionViewItem& o, const QModelIndex& i) override {  // a text cut short shows whole
        const QString text = i.data().toString();
        if (e->type() != QEvent::ToolTip || !i.data(Qt::ToolTipRole).toString().isEmpty() || o.fontMetrics.horizontalAdvance(text) + 8 <= o.rect.width()) return QStyledItemDelegate::helpEvent(e, view, o, i);
        QToolTip::showText(e->globalPos(), text, view);
        return true;
    }
    void setEditorData(QWidget* w, const QModelIndex& i) const override {
        if (auto* box = qobject_cast<QComboBox*>(w)) box->setCurrentText(i.data().toString());
        else QStyledItemDelegate::setEditorData(w, i);
    }
    void setModelData(QWidget* w, QAbstractItemModel* m, const QModelIndex& i) const override {
        if (auto* box = qobject_cast<QComboBox*>(w)) m->setData(i, box->currentText().section("  at ", 0, 0));
        else QStyledItemDelegate::setModelData(w, m, i);
    }

private:
    std::function<QStringList(int, int)> list_;
};
}  // namespace

void AdeExplorer::chooseFor(QTableWidget* t) {
    t->setItemDelegate(new Chooser([this, t](int row, int col) { return choices(t, row, col); }, t));
}

QString AdeExplorer::derivation(int row, int column) const {
    if (shownMode_ == "montecarlo") {  // how each statistic came about
        const QJsonObject st = shownStats_[text(outputs_, row, 1)].toObject();
        if (row < 0 || column < 5 || st.isEmpty()) return {};
        int first = 0, last = 0;
        QStringList params;
        for (const auto& pv : shownPoints_) {
            const QJsonObject pt = pv.toObject();
            if (pt["test"].toString() != text(outputs_, row, 0)) continue;
            if (!first) {
                first = pt["seed"].toInt();
                QStringList models;
                for (const auto& m : pt["models"].toArray()) models << m.toString();
                QStringList vars;
                const QJsonObject v = pt["variables"].toObject();
                for (auto it = v.begin(); it != v.end(); ++it) vars << it.key() + " = " + it.value().toString();
                params << "  design       " + pt["design"].toString() << "  temperature  " + pt["temperature"].toString() + " °C"
                       << "  variables    " + (vars.isEmpty() ? "none" : vars.join(", ")) << "  models       " + (models.isEmpty() ? "none" : models.join("\n               "))
                       << "  analyses     " + pt["analyses"].toString().replace('\n', "; ");
            }
            last = pt["seed"].toInt();
        }
        QStringList out;
        out << text(outputs_, row, 1) + " — Monte Carlo over " + QString::number(st["n"].toInt()) + " samples (seeds " + QString::number(first) + " .. " +
                   QString::number(last) + "; " + QString::number(st["errors"].toInt()) + " without a value)";
        out << "Expression  " + text(outputs_, row, 2) << "" << "Parameters (each sample: .options seed = its seed; the PDK's statistics draw)" << params << "";
        out << "Statistics";
        out << "  mean = Σx / n                   = " + QString::fromStdString(sim::si(st["mean"].toDouble()));
        out << "  σ    = √(Σ(x − mean)² / (n − 1)) = " + QString::fromStdString(sim::si(st["sd"].toDouble()));
        out << "  min  = " + QString::fromStdString(sim::si(st["min"].toDouble())) + ", max = " + QString::fromStdString(sim::si(st["max"].toDouble()));
        if (st.contains("yield"))
            out << "  yield = pass / (pass + fail) = " + QString::number(st["pass"].toInt()) + " / " + QString::number(st["pass"].toInt() + st["fail"].toInt()) + " = " +
                       QString::number(st["yield"].toDouble() * 100, 'g', 4) + "%   (spec " + (text(outputs_, row, 3).isEmpty() ? "" : text(outputs_, row, 3) + " <= ") +
                       "x" + (text(outputs_, row, 4).isEmpty() ? "" : " <= " + text(outputs_, row, 4)) + ")";
        out << "" << "Each sample's own derivation is in its point's history (ade_history_get).";
        return out.join('\n');
    }
    const int p = column - 5;
    if (row < 0 || p < 0 || p >= shownPoints_.size() || text(outputs_, row, 0) != shownPoints_[p].toObject()["test"].toString()) return {};
    const QJsonObject pt = shownPoints_[p].toObject(), o = pt["outputs"].toObject()[text(outputs_, row, 1)].toObject();
    QStringList out;
    out << text(outputs_, row, 1) + " — test " + pt["test"].toString() + ", point " + QString::number(pt["index"].toInt()) + " (" + pt["status"].toString() + ")";
    out << "Equation    " + (o.contains("equation") ? o["equation"].toString() : text(outputs_, row, 2));
    out << "";
    out << "Parameters";
    out << "  design       " + pt["design"].toString();
    out << "  corner       " + pt["corner"].toString() + ", temperature " + pt["temperature"].toString() + " °C";
    QStringList vars;
    const QJsonObject v = pt["variables"].toObject();
    for (auto it = v.begin(); it != v.end(); ++it) vars << it.key() + " = " + it.value().toString();
    out << "  variables    " + (vars.isEmpty() ? "none" : vars.join(", "));
    QStringList models;
    for (const auto& m : pt["models"].toArray()) models << m.toString();
    out << "  models       " + (models.isEmpty() ? "none" : models.join("\n               "));
    QStringList opts;
    const QJsonObject op = pt["options"].toObject();
    for (auto it = op.begin(); it != op.end(); ++it) opts << it.key() + "=" + it.value().toString();
    out << "  options      " + (opts.isEmpty() ? "none" : opts.join(" "));
    out << "  analyses     " + pt["analyses"].toString().replace('\n', "; ");
    out << "  netlist      " + pt["dir"].toString() + "/input.cir";
    out << "";
    if (o.contains("error")) out << "Error       " + o["error"].toString();
    else if (pt["status"] != "done") out << "Status      " + pt["status"].toString() + (pt["error"].toString().isEmpty() ? "" : ": " + pt["error"].toString());
    if (!o["steps"].toArray().isEmpty()) {
        out << "Steps";
        int n = 0;
        for (const auto& s : o["steps"].toArray())
            out << (s.toString().startsWith("  ") ? "      " + s.toString().trimmed() : QString("  %1. ").arg(++n) + s.toString());
    }
    if (o.contains("spec")) out << "" << "Spec        " + o["spec"].toString();
    return out.join('\n');
}

bool AdeExplorer::openResult(int row, int column, QStringList* curves) {
    const auto no = [this](const QString& why) {
        status_->setText("✗ " + why);
        return false;
    };
    const int p = column - 5;
    if (shownMode_ == "montecarlo") return p >= 0 && no("a statistic is over many runs: there is no one curve behind it");
    if (p < 0 || p >= shownPoints_.size()) return false;
    const QJsonObject pt = shownPoints_[p].toObject();
    const QString name = text(outputs_, row, 1);
    if (name.isEmpty() || text(outputs_, row, 0) != pt["test"].toString()) return false;
    if (pt["status"] != "done") return no("this point has no results: " + pt["status"].toString());
    QString expression = text(outputs_, row, 2);  // as it was when it ran
    for (const auto& o : shownSetup_["outputs"].toArray()) if (o.toObject()["name"] == name) expression = o.toObject()["expression"].toString();
    const cmd::Result r = session_.call("wave_behind", {{"run", pt["dir"]}, {"expression", expression}});
    if (!r.ok) return no(name + ": " + r.error);
    const QJsonArray places = r.value.toObject()["places"].toArray();
    QStringList waves;
    for (const auto& w : r.value.toObject()["waves"].toArray()) waves << w.toString();
    if (waves.isEmpty()) return no(name + " = " + expression + " is read from an operating point: there is no curve behind it");
    // Beside the curves already there; over another scale (time, frequency) these take their place
    const auto plot = [&](const QString& w) { return session_.call("waveform_add", {{"run", pt["dir"]}, {"expression", w}}); };
    const cmd::Result opened = session_.call("waveform_open", {{"run", pt["dir"]}});
    if (!opened.ok) return no(opened.error);
    const QJsonArray there = session_.call("waveform_state", {{"run", pt["dir"]}}).value.toObject()["traces"].toArray();
    QStringList shown, apart;
    for (const QString& w : waves) {
        cmd::Result one = there.contains(w) ? cmd::Result{true, {}, {}} : plot(w);
        if (!one.ok && shown.isEmpty() && session_.call("waveform_clear", {{"run", pt["dir"]}}).ok) one = plot(w);
        (one.ok ? shown : apart) << w;
    }
    if (shown.isEmpty()) return no(name + ": its curve cannot be plotted: " + apart.join(", "));
    // A marker by the output's name on each place it was read, those of an earlier look taken away
    const QJsonObject now = session_.call("waveform_state", {{"run", pt["dir"]}}).value.toObject();
    const QJsonArray traces = now["traces"].toArray();
    for (const auto& m : now["markers"].toArray())
        if (const QString old = m.toObject()["name"].toString(); old == name || old.startsWith(name + " #")) session_.call("waveform_marker_remove", {{"run", pt["dir"]}, {"name", old}});
    QStringList where;
    for (int k = 0; k < places.size(); ++k) {
        const QJsonObject at = places[k].toObject();
        int trace = 0;
        while (trace < traces.size() && traces[trace] != at["wave"]) ++trace;
        if (trace == traces.size()) continue;
        if (session_.call("waveform_marker_add", {{"run", pt["dir"]}, {"kind", "point"}, {"trace", trace}, {"x", at["x"]}, {"name", where.isEmpty() ? name : name + " #" + QString::number(where.size() + 1)}}).ok)
            where << QString::fromStdString(sim::si(at["x"].toDouble(), 6));
    }
    where.removeDuplicates();
    status_->setText(name + ": " + shown.join(", ") + (where.isEmpty() ? QString() : ", marked where it was read, at " + where.join(" and ")) + (apart.isEmpty() ? QString() : ". On another scale: " + apart.join(", ")));
    if (curves) *curves = shown;
    return true;
}

// Whether what a run would take is what the tables show. A new row that is not whole is left out, and said; one that was saved and is not right now stops the run:
// it would go by what the row held before, beside what it shows
bool AdeExplorer::ready(bool monteCarlo, QString& without) {
    if (!commit(true)) return false;  // the starting setup is written by running it
    std::vector<Reason> why;
    collect(why);
    QStringList stops, left;
    for (const Reason& r : why) {
        if (r.table == mc_ && !monteCarlo) continue;
        (r.standsIn ? stops : left) << called(r) + ": " + r.why;
    }
    without = left.join("; ");
    if (stops.isEmpty()) return true;
    say("Not run: what is shown here is not what would run. " + stops.join("; ") + ". Put it right, or right-click it: Put Back What Was Saved.");
    status_->setText("✗ Not run: " + stops.join("; "));
    return false;
}

bool AdeExplorer::run(const QString& mode) {
    if (running()) poll();  // it may have ended since the last look
    if (running()) return status_->setText("✗ " + running_ + " is still running: stop it, or let it finish"), false;
    QString without;
    if (!ready(mode == "montecarlo", without)) return false;
    QJsonObject a = args();
    a["wait"] = false;
    a["mode"] = mode;
    const cmd::Result r = session_.call("ade_run", a);
    if (!r.ok) {
        status_->setText("✗ " + r.error);
        std::vector<Reason> why;
        const QJsonObject setup = collect(why);
        const auto enabled = [](const QJsonArray& a) { return std::any_of(a.begin(), a.end(), [](const QJsonValue& v) { return v.toObject()["enabled"].toBool(true); }); };
        QString next = r.error;
        if (setup["tests"].toArray().isEmpty()) next = without.isEmpty() ? "Nothing to run yet: add a test with Analyses… in the toolbar (or type Name, Design and Analyses in the blank row of Tests)." : "Nothing to run yet. " + without;
        else if (!enabled(setup["tests"].toArray())) next = "Nothing to run: tick the On box of a test in the Tests table.";
        else if (!setup["nominal"].toBool(true) && !enabled(setup["corners"].toArray())) next = "Nothing to run: tick “Run the nominal corner”, or add or tick a corner, on the Corners tab.";
        say(next);
        return false;
    }
    follow(r.value.toObject()["name"].toString(), without);
    return true;
}

void AdeExplorer::follow(const QString& history, const QString& without) {
    running_ = history;
    without_ = without;
    loading_ = true;
    if (history_->findText(running_) < 0) history_->addItem(running_);
    history_->setCurrentText(running_);
    loading_ = false;
    status_->setText("Running " + running_);
    if (!without.isEmpty()) say(running_ + " runs without " + without + ".");
    poll_->start(300);
    poll();
}

void AdeExplorer::rowAction(const QString& what) {
    QTableWidget* t = active_;
    if (QWidget* w = QApplication::focusWidget(); w && w != t && t->isAncestorOf(w)) return;  // the key is the text's being typed
    const auto said = [this](const QString& e) { status_->setText("✗ " + e); };
    const auto forget = [this, t](int row) {  // what is typed in it: the next load shows what is saved
        loading_ = true;
        t->item(row, 0)->setData(Qt::UserRole + 1, "");
        loading_ = false;
    };
    commit(true);  // the rows are those of a setup that is there
    const int row = t->currentRow();
    if (row < 0 || row >= t->rowCount() - 1) return said("Select a row of " + t->accessibleName() + " first");
    const QString why = t->item(row, 0)->data(Qt::UserRole + 1).toString(), name = t->item(row, 0)->data(Qt::UserRole).toJsonObject()["name"].toString();
    const QString table = t == tests_ ? "tests" : t == vars_ ? "variables" : t == corners_ ? "corners" : "outputs";
    if (what == "revert" || (what == "delete" && name.isEmpty())) {
        if (why.isEmpty()) return said("This row is saved as it is shown");
        forget(row);
        load();  // without it: as it was saved, or gone if it never was
        return status_->setText(name.isEmpty() ? "Taken out: it was not saved" : name + " is as it was saved");
    }
    if (!why.isEmpty() && what != "delete") return said("This row is not saved yet (" + why + "): put it right first");
    forget(row);
    QJsonObject a = args();
    a["table"] = table, a["name"] = name;
    QString command = "ade_row_" + what, done;
    if (what == "delete") {
        QStringList measured;
        for (int k = 0; t == tests_ && k < outputs_->rowCount(); ++k)
            if (outputs_->item(k, 0) && outputs_->item(k, 0)->data(Qt::UserRole).toJsonObject()["test"] == name) measured << text(outputs_, k, 1);
        if (!measured.isEmpty()) a["outputs"] = true;
        done = "Deleted " + name + (measured.isEmpty() ? QString() : " and what measured it, " + measured.join(", ")) + ". Undo brings it back";
    } else if (what == "enable") {
        a["on"] = !ticked(t, row);
        done = name + (ticked(t, row) ? " is off: it stays, and does not run" : " is on");
    } else if (what == "up" || what == "down") {
        command = "ade_row_move";
        a["by"] = what == "up" ? -1 : 1;
        done = "Moved " + name;
    }
    const cmd::Result r = session_.call(command, a);
    if (!r.ok) return said(r.error);
    const int to = what == "copy" ? row + 1 : what == "up" ? row - 1 : what == "down" ? row + 1 : row;
    if (what == "copy") {
        const QString made = r.value.toString();
        done = "Copied " + name + " as " + made + (t == tests_ ? ", with its models and outputs: change its design to compare the two" : "");
        for (int k = 0; k < t->rowCount(); ++k) if (t->item(k, 0)->data(Qt::UserRole).toJsonObject()["name"] == made) t->setCurrentCell(k, std::max(0, t->currentColumn()));
    } else t->setCurrentCell(std::min(to, t->rowCount() - 1), std::max(0, t->currentColumn()));
    status_->setText(done);
}

void AdeExplorer::step(const char* command) {
    const cmd::Result r = session_.call(command, {{"library", lib_}});
    status_->setText(r.ok ? QString(QLatin1String(command) == QLatin1String("edit_undo") ? "Undone" : "Done again") : "✗ " + r.error);
}

QString AdeExplorer::revert(const QString& table, int row) {
    for (QTableWidget* t : {tests_, vars_, corners_, outputs_})
        if (t->accessibleName().toLower() == table) {
            if (row < 0 || row >= t->rowCount()) return "the " + table + " have no row " + QString::number(row);
            active_ = t;
            t->setCurrentCell(row, 0);
            rowAction("revert");
            return status_->text().startsWith("✗") ? status_->text().mid(2) : QString();
        }
    return "no table " + table;
}

bool AdeExplorer::eventFilter(QObject* o, QEvent* e) {
    if (e->type() == QEvent::FocusIn) active_ = static_cast<QTableWidget*>(o);
    return QMainWindow::eventFilter(o, e);
}

bool AdeExplorer::highSigma(const QString& output) {
    if (!rare_.isEmpty()) return false;
    QJsonObject a = args();
    a["output"] = !output.isEmpty() ? output : text(outputs_, outputs_->currentRow(), 1);
    if (a["output"].toString().isEmpty()) {
        status_->setText("High Sigma: select an output that has a min or a max");
        return false;
    }
    QString without;
    if (!ready(true, without)) return false;
    a["wait"] = false;
    const cmd::Result r = session_.call("ade_high_sigma", a);
    if (!r.ok) {
        status_->setText("✗ " + r.error);
        return false;
    }
    rare_ = r.value.toObject()["name"].toString();
    rarePoll_->start();
    followHighSigma();
    return true;
}

void AdeExplorer::followHighSigma() {
    QJsonObject a = args();
    a["run"] = rare_;
    const cmd::Result r = session_.call("ade_high_sigma_result", a);
    const QJsonObject o = r.value.toObject();
    if (r.ok && o["state"] == "running") return status_->setText(rare_ + " (" + o["output"].toString() + "): " + o["stage"].toString("starting"));
    rarePoll_->stop();
    about_->setCurrentIndex(0);
    if (!r.ok || o["state"] != "done") {
        status_->setText(rare_ + ": " + (r.ok ? o["error"].toString(o["state"].toString()) : r.error));
        return rare_.clear();
    }
    const auto number = [](const QJsonValue& v) { return QString::fromStdString(sim::si(v.toDouble())); };
    const auto rate = [](const QJsonValue& v) { return QString::number(v.toDouble(), 'g', 3); };
    const QLocale l;
    const QString name = o["output"].toString(), spec = (o.contains("min") ? o["min"].toString() + " <= " : QString()) + name + (o.contains("max") ? " <= " + o["max"].toString() : QString());
    QString t = QString("%1 misses its spec, %2, in %3 of all samples: one in %4, or %5 sigma\n").arg(name, spec, rate(o["probability"]), l.toString(1 / o["probability"].toDouble(), 'f', 0)).arg(o["sigma"].toDouble(), 0, 'f', 2);
    t += QString("  95 % sure to be between %1 and %2; nominally %3 = %4\n").arg(rate(o["low"]), rate(o["high"]), name, number(o["nominal"]));
    t += QString("  %1 simulations over %2 random variables. In the last round %3 failed, drawn about %4; each counts as often as it would come up by itself\n")
             .arg(l.toString(o["runs"].toInt()), l.toString(o["variables"].toInt()), l.toString(o["failures"].toInt()), o["ways"].toInt() == 1 ? "the likeliest way to fail" : QString("the %1 likeliest ways to fail").arg(o["ways"].toInt()));
    if (o["errors"].toInt()) t += QString("  %1 samples gave no value and count as failures; the first: %2\n").arg(o["errors"].toInt()).arg(o["first_error"].toString());
    t += QString("  The likeliest failing sample is %1 sigma out%2. What it draws, in sigmas:\n").arg(o["distance"].toDouble(), 0, 'f', 2).arg(o.contains("worst_value") ? ", at " + name + " = " + number(o["worst_value"]) : QString());
    for (const auto& w : o["worst"].toArray()) t += QString("    %1  %2\n").arg(w.toObject()["sigmas"].toDouble(), 6, 'f', 2).arg(w.toObject()["draw"].toString());
    t += "  Its run, to open in the waveform viewer: " + o["worst_dir"].toString();
    derivation_->setPlainText(t);
    status_->setText(rare_ + ": done");
    rare_.clear();
}

void AdeExplorer::stop() {
    if (!rare_.isEmpty()) session_.call("job_stop", {{"job", "simulation/" + lib_ + "/" + cell_ + "/" + view_ + "/" + rare_}});
    if (!running()) return;
    QJsonObject a = args();
    a["history"] = running_;
    session_.call("ade_stop", a);
}

void AdeExplorer::poll() {
    if (!running()) return poll_->stop();
    showHistory(running_);
    QJsonObject a = args();
    a["history"] = running_;
    const QJsonObject h = session_.call("ade_history_get", a).value.toObject();
    if (h["status"] != "running") {
        poll_->stop();
        const QString done = running_;
        running_.clear();
        showHistory(done);  // as finished: a Monte Carlo run's statistics exist only now
        status_->setText(done + ": " + h["status"].toString() + (without_.isEmpty() ? QString() : ", without " + without_));
        if (!queue_.isEmpty()) {  // a run plan's next run (already started in the background): watched now
            running_ = queue_.takeFirst();
            loading_ = true;
            history_->setCurrentText(running_);
            loading_ = false;
            poll_->start(300);
        }
    }
}

bool AdeExplorer::runPlan() {
    if (running()) return false;
    std::vector<Reason> why;
    const bool monteCarlo = collect(why).contains("montecarlo");
    QString without;
    if (!ready(monteCarlo, without)) return false;
    QJsonObject a = args();
    a["modes"] = monteCarlo ? QJsonArray{"corners", "montecarlo"} : QJsonArray{"corners"};
    a["wait"] = false;
    const cmd::Result r = session_.call("ade_run_plan", a);
    if (!r.ok) {
        status_->setText("✗ " + r.error);
        return false;
    }
    queue_.clear();
    loading_ = true;
    for (const auto& h : r.value.toArray()) {
        queue_ << h.toObject()["name"].toString();
        history_->addItem(queue_.last());
    }
    loading_ = false;
    follow(queue_.takeFirst(), without);  // watched in turn: poll() moves to the next when one is done
    if (running()) status_->setText("Running " + running_ + " (run plan)");
    return true;
}

QString AdeExplorer::yield() const { return yield_->text(); }

void AdeExplorer::select(const QString& history) {
    if (!history.isEmpty() && history_->findText(history) < 0) {
        loading_ = true;
        history_->addItem(history);
        loading_ = false;
    }
    const bool there = history_->currentText() == history;  // (the first of a list is current as it is added, and nobody heard of it)
    history_->setCurrentText(history);
    if (there) showHistory(history);
    showSummary(history);
}

void AdeExplorer::showSummary(const QString& history) {
    summary_->setRowCount(0);
    yield_->clear();
    if (history.isEmpty()) return;
    QJsonObject a = args();
    a["history"] = history;
    const cmd::Result r = session_.call("ade_summary", a);
    if (!r.ok) return;
    const QJsonObject s = r.value.toObject();
    auto num = [](const QJsonValue& v) { return QString::fromStdString(sim::si(v.toDouble())); };
    auto point = [](const QJsonObject& p) {
        QStringList vars;
        const QJsonObject v = p["variables"].toObject();
        for (auto it = v.begin(); it != v.end(); ++it) vars << it.key() + "=" + it.value().toString();
        return p["corner"].toString() + " " + p["temperature"].toString() + "°C" + (vars.isEmpty() ? "" : " " + vars.join(" ")) +
               (p.contains("sample") ? " sample " + QString::number(p["sample"].toInt()) : "");
    };
    const QJsonArray outs = s["outputs"].toArray();
    summary_->setRowCount((int)outs.size());
    for (int k = 0; k < outs.size(); ++k) {
        const QJsonObject e = outs[k].toObject(), w = e["worst"].toObject();
        const QString spec = (e.contains("min_spec") ? e["min_spec"].toString() + " <= " : "") + (e.contains("min_spec") || e.contains("max_spec") ? "x" : "") +
                             (e.contains("max_spec") ? " <= " + e["max_spec"].toString() : "");
        const QStringList cells = {e["test"].toString(), e["output"].toString(), spec, QString::number(e["n"].toInt()),
                                   e.contains("min") ? num(e["min"]) : "", e.contains("max") ? num(e["max"]) : "",
                                   e.contains("pass") ? QString("%1 / %2").arg(e["pass"].toInt()).arg(e["pass"].toInt() + e["fail"].toInt()) : "",
                                   w.isEmpty() ? "" : point(w), w.isEmpty() ? "" : num(w["margin"])};
        for (int c = 0; c < cells.size(); ++c) {
            auto* item = new QTableWidgetItem(cells[c]);
            if (c >= 6 && !w.isEmpty()) item->setForeground(w["margin"].toDouble() < 0 ? Theme::current().fail : Theme::current().pass);
            if (c == 8 && !w.isEmpty())
                item->setToolTip(e["output"].toString() + " (" + e["expression"].toString() + "): worst at point " + QString::number(w["index"].toInt()) + ", " +
                                 point(w) + ", value " + num(w["value"]) + "\n" + w["derivation"].toString());
            summary_->setItem(k, c, item);
        }
    }
    if (s.contains("yield")) {
        const QJsonObject y = s["yield"].toObject();
        yield_->setText(QString("Yield %1% — %2").arg(y["yield"].toDouble() * 100, 0, 'g', 4).arg(y["derivation"].toString()));
    }
}

bool AdeExplorer::compareWith(const QString& history, const QString& test, const QString& against) {
    for (int k = 0; k < against_->count(); ++k) {
        const QStringList of = against_->itemData(k).toStringList();
        if (of != (test.isEmpty() ? QStringList{history} : QStringList{history, test, against})) continue;
        against_->setCurrentIndex(k);
        fillComparison();
        results_->setCurrentIndex(2);
        return true;
    }
    return false;
}

void AdeExplorer::fillComparison() {
    compare_->setRowCount(0);
    changeIs_->setText("Choose another run, or two tests of this one.");
    const QString shown = history_->currentText();
    const QStringList with = against_->currentData().toStringList();
    if (with.isEmpty() || shown.isEmpty()) return;
    QJsonObject a = args();
    a["history"] = shown;
    a["against"] = with[0];
    if (with.size() > 2) a["test"] = with[1], a["against_test"] = with[2];
    const cmd::Result r = session_.call("ade_compare", a);
    if (!r.ok) return changeIs_->setText("✗ " + r.error);
    const QString mine = with.size() > 2 ? with[1] : shown, other = with.size() > 2 ? with[2] : with[0];
    compare_->setHorizontalHeaderLabels({"Point", "Output", mine, other, "Change", "Relative", "Spec"});
    const QJsonArray rows = r.value.toObject()["rows"].toArray();
    int worse = 0, better = 0;
    compare_->setRowCount((int)rows.size());
    for (int k = 0; k < rows.size(); ++k) {
        const QJsonObject row = rows[k].toObject(), p = row["point"].toObject();
        QStringList vars;
        const QJsonObject v = p["variables"].toObject();
        for (auto it = v.begin(); it != v.end(); ++it) vars << it.key() + "=" + it.value().toString();
        const auto num = [](const QJsonValue& x) { return x.isDouble() ? QString::fromStdString(sim::si(x.toDouble())) : QString("—"); };
        const auto change = [&](const QJsonValue& x, const QString& text) { return (x.toDouble() > 0 ? "+" : "") + text; };
        const bool specified = row.contains("a_pass"), a_ok = row["a_pass"].toBool(), b_ok = row["b_pass"].toBool(), flipped = specified && a_ok != b_ok;
        worse += flipped && b_ok, better += flipped && a_ok;
        const QStringList cells = {(with.size() > 2 ? QString() : p["test"].toString() + " · ") + p["corner"].toString() + " " + p["temperature"].toString() + "°C " + vars.join(" "),
                                   row["output"].toString(), num(row["a"]), num(row["b"]), row.contains("change") ? change(row["change"], num(row["change"])) : QString("—"),
                                   row.contains("relative") ? change(row["relative"], QString::number(row["relative"].toDouble() * 100, 'g', 3) + "%") : "",
                                   !specified ? QString() : flipped ? (a_ok ? "passes, not in " : "fails, not in ") + other : a_ok ? "both pass" : "both fail"};
        for (int c = 0; c < cells.size(); ++c) {
            auto* item = new QTableWidgetItem(cells[c]);
            if (c >= 2 && c <= 5) item->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
            if (specified && c == 2) item->setForeground(a_ok ? Theme::current().pass : Theme::current().fail);
            if (specified && c == 3) item->setForeground(b_ok ? Theme::current().pass : Theme::current().fail);
            if (specified && c == 6) item->setForeground(a_ok ? Theme::current().pass : Theme::current().fail);
            if (flipped) {
                QColor tint = a_ok ? Theme::current().pass : Theme::current().fail;
                tint.setAlpha(50);
                item->setBackground(tint);
            }
            compare_->setItem(k, c, item);
        }
    }
    const auto count = [](int n) { return QString::number(n) + (n > 1 ? " specifications are" : " specification is"); };
    changeIs_->setText("A change is " + mine + " less " + other + ": + it is higher in " + mine + ", - it is lower." +
                       (worse ? QString(" %1 met in %2 and not in %3.").arg(count(worse), other, mine) : QString()) + (better ? QString(" %1 met in %2 and not in %3.").arg(count(better), mine, other) : QString()) + (rows.isEmpty() ? " They have no point in common." : ""));
}

void AdeExplorer::showHints(const QJsonArray& points) {
    for (int k = hints_->layout()->count() - 1; k >= 0; --k)
        if (hints_->layout()->itemAt(k)->spacerItem()) delete hints_->layout()->takeAt(k);
    for (QWidget* w : hints_->findChildren<QWidget*>(Qt::FindDirectChildrenOnly)) {
        w->hide();
        w->deleteLater();
    }
    about_->setTabText(1, "Hints");
    about_->setTabEnabled(1, false);
    if (running()) return;
    // the first point that failed, else the first: what its netlist shows holds for the others
    QJsonObject point = points.at(0).toObject();
    for (const auto& p : points)
        if (p.toObject()["status"] == "error") {
            point = p.toObject();
            break;
        }
    if (point["status"] != "error" && point["status"] != "done") return;
    const QJsonArray found = session_.call("run_hints", {{"run", point["dir"]}}).value.toArray();
    const bool failed = point["status"] == "error";
    if (found.isEmpty() && !failed) return;
    const auto line = [this](const QString& text, const char* name) {
        auto* l = new QLabel(text, hints_);
        l->setWordWrap(true);
        l->setTextInteractionFlags(Qt::TextSelectableByMouse);
        l->setAccessibleName(name);
        hints_->layout()->addWidget(l);
    };
    if (failed)
        line("Point " + QString::number(point["index"].toInt()) + " of test " + point["test"].toString() + " failed: " + point["error"].toString().section('\n', -1), "failure");
    for (const auto& h : found) {
        const QJsonObject o = h.toObject(), option = o["option"].toObject();
        line("<b>" + o["title"].toString().toHtmlEscaped() + ".</b> " + o["text"].toString().toHtmlEscaped(), "hint");
        if (option.isEmpty()) continue;
        const QString test = point["test"].toString(), key = option["name"].toString(), value = option["value"].toString();
        auto* set = new QPushButton("Set " + key + "=" + value, hints_);
        set->setToolTip("Adds it to the options of test " + test + "; run again to see");
        set->setProperty("api", "ade_setup_set");
        static_cast<QVBoxLayout*>(hints_->layout())->addWidget(set, 0, Qt::AlignLeft);
        connect(set, &QPushButton::clicked, this, [this, test, key, value] {
            for (int k = 0; k < tests_->rowCount(); ++k) {
                if (text(tests_, k, 1) != test) continue;
                QString error;
                QJsonObject o = parsePairs(text(tests_, k, 5), error);
                o[key] = value;
                tests_->item(k, 5)->setText(pairs(o));
                status_->setText("Test " + test + " now has " + key + "=" + value + ": run again");
                return;
            }
        });
    }
    static_cast<QVBoxLayout*>(hints_->layout())->addStretch(1);
    about_->setTabEnabled(1, true);
    about_->setTabText(1, failed ? "Why It Failed" : "Hints (" + QString::number(found.size()) + ")");
    about_->setCurrentIndex(1);
}

void AdeExplorer::showHistory(const QString& name) {
    showSummary(name);
    QJsonObject a = args();
    a["history"] = name;
    const cmd::Result r = name.isEmpty() ? cmd::Result{} : session_.call("ade_history_get", a);
    const QJsonArray points = r.value.toObject()["points"].toArray();
    shownPoints_ = points;
    shownSetup_ = r.value.toObject()["setup"].toObject();
    if (!loading_) {  // what to compare with: every other history, and one test of this one with another that measures the same
        const QString keep = against_->currentText();
        against_->blockSignals(true);
        against_->clear();
        against_->addItem("");
        QStringList tests;
        std::map<QString, std::set<QString>> measures;
        for (const auto& p : points) if (!tests.contains(p.toObject()["test"].toString())) tests << p.toObject()["test"].toString();
        for (const auto& o : shownSetup_["outputs"].toArray()) measures[o.toObject()["test"].toString()].insert(o.toObject()["expression"].toString());
        for (const QString& other : tests)
            for (const QString& one : tests)
                if (one != other && std::any_of(measures[one].begin(), measures[one].end(), [&](const QString& e) { return measures[other].count(e) > 0; }))
                    against_->addItem(one + " against " + other + ", in this run", QStringList{name, one, other});
        for (int k = 0; k < history_->count(); ++k) if (history_->itemText(k) != name) against_->addItem(history_->itemText(k), QStringList{history_->itemText(k)});
        against_->setCurrentIndex(std::max(0, against_->findText(keep)));
        against_->blockSignals(false);
        fillComparison();
    }
    if (points.isEmpty() || !r.ok) outputs_->setColumnCount(5);
    if (name.isEmpty()) return showHints({});
    if (!r.ok) return;
    showHints(points);
    shownMode_ = r.value.toObject()["mode"].toString();
    shownStats_ = r.value.toObject()["statistics"].toObject();
    if (shownMode_ == "montecarlo") {  // a column per statistic, not per sample
        static const QStringList cols = {"n", "mean", "σ", "min", "max", "yield"};
        loading_ = true;
        outputs_->setColumnCount(5 + (int)cols.size());
        for (int c = 0; c < cols.size(); ++c) outputs_->setHorizontalHeaderItem(5 + c, new QTableWidgetItem("MC " + cols[c]));
        int done = 0;
        for (const auto& p : points) done += p.toObject()["status"] != "pending" && p.toObject()["status"] != "running";
        for (int row = 0; row < outputs_->rowCount(); ++row) {
            const QJsonObject st = shownStats_[text(outputs_, row, 1)].toObject();
            for (int c = 0; c < cols.size(); ++c) {
                auto* item = new QTableWidgetItem;
                item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
                if (!st.isEmpty()) {
                    const char* key[] = {"n", "mean", "sd", "min", "max", "yield"};
                    if (st.contains(key[c])) item->setText(c == 0 ? QString::number(st["n"].toInt()) : c == 5 ? QString::number(st["yield"].toDouble() * 100, 'g', 4) + "%"
                                                                                                    : QString::fromStdString(sim::si(st[key[c]].toDouble())));
                }
                outputs_->setItem(row, 5 + c, item);
            }
        }
        loading_ = false;
        if (running()) status_->setText(QString("Running %1 (Monte Carlo): %2 of %3 samples").arg(running_).arg(done).arg(points.size()));
        return;
    }
    loading_ = true;
    outputs_->setColumnCount(5 + (int)points.size());
    int done = 0;
    for (int p = 0; p < points.size(); ++p) {
        const QJsonObject pt = points[p].toObject();
        QStringList vars;
        const QJsonObject v = pt["variables"].toObject();
        for (auto it = v.begin(); it != v.end(); ++it) vars << it.key() + "=" + it.value().toString();
        outputs_->setHorizontalHeaderItem(5 + p, new QTableWidgetItem(pt["test"].toString() + " · " + pt["corner"].toString() +
                                                                       (vars.isEmpty() ? "" : "\n" + vars.join(" "))));
        done += pt["status"] != "pending" && pt["status"] != "running";
        const QJsonObject outs = pt["outputs"].toObject();
        for (int row = 0; row < outputs_->rowCount(); ++row) {
            auto* item = new QTableWidgetItem;
            item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);  // results are read-only
            const QString out = text(outputs_, row, 1);
            if (text(outputs_, row, 0) != pt["test"].toString() || out.isEmpty()) {
            } else if (pt["status"] != "done") {
                item->setText(pt["status"].toString());
                item->setToolTip(pt["error"].toString());
            } else if (const QJsonObject o = outs[out].toObject(); o.contains("error")) {
                item->setText("error");
                item->setToolTip(o["error"].toString());
                item->setForeground(Theme::current().fail);
            } else {
                item->setText(shown(o["value"]));
                if (o.contains("pass")) item->setForeground(o["pass"].toBool() ? Theme::current().pass : Theme::current().fail);
            }
            outputs_->setItem(row, 5 + p, item);
        }
    }
    loading_ = false;
    if (running()) status_->setText(QString("Running %1: %2 of %3 points").arg(running_).arg(done).arg(points.size()));
}

}  // namespace app
