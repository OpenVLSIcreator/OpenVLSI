#include "app/tt_check.h"

#include "app/theme.h"

#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontDatabase>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QSettings>
#include <QSplitter>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#ifdef Q_OS_UNIX
#include <csignal>
#include <unistd.h>
#endif

namespace app {

namespace {
constexpr int kState = Qt::UserRole, kText = Qt::UserRole + 1, kName = Qt::UserRole + 2;
const char* const kTurning[] = {"◐", "◓", "◑", "◒"};
const char* const kStates[] = {"waiting", "running", "passed", "failed", "skipped"};
QString took(double seconds) { return seconds < 0 ? QString() : seconds < 60 ? QString::number(seconds, 'f', 1) + " s" : QString("%1 min %2 s").arg(int(seconds) / 60).arg(int(seconds) % 60); }
}  // namespace

TtCheck::TtCheck(Session& session, const QJsonObject& of, QWidget* parent) : QWidget(parent), session_(session), of_(of) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(4, 10, 4, 4);
    layout->setSpacing(8);
    auto* top = new QHBoxLayout();
    verdict_ = new QLabel(this);
    verdict_->setProperty("role", "heading");
    verdict_->setAccessibleName("Verdict of Tiny Tapeout's check");
    now_ = new QLabel(this);
    now_->setProperty("role", "muted");
    whereButton_ = new QToolButton(this);
    whereButton_->setText("Where things are");
    whereButton_->setCheckable(true);
    whereButton_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    whereButton_->setArrowType(Qt::RightArrow);
    whereButton_->setProperty("api", "ship_view_check");
    run_ = new QPushButton("Run Check", this);
    run_->setToolTip("Runs Tiny Tapeout's own check on this computer. Nothing is sent anywhere");
    run_->setProperty("api", "ship_view_check");
    top->addWidget(verdict_);
    top->addSpacing(10);
    top->addWidget(now_, 1);
    top->addWidget(whereButton_);
    top->addWidget(run_);
    layout->addLayout(top);

    where_ = new QWidget(this);
    auto* grid = new QGridLayout(where_);
    grid->setContentsMargins(0, 0, 0, 0);
    const struct { const char *key, *title, *empty; } fields[] = {
        {"project_dir", "Project folder", "this chip, as Ship It writes it"},
        {"tt_tools_dir", "Tiny Tapeout's tools", "looked for: the project's tt folder, or TT_TOOLS"},
        {"python", "Python", "looked for: a venv beside the tools, or python3"},
        {"pdk_root", "Process files", "looked for: PDK_ROOT, ~/.ciel, ~/.volare"},
        {"programs", "KLayout and Magic", "looked for on the PATH"},
    };
    int row = 0;
    for (const auto& f : fields) {
        auto* line = new QLineEdit(where_);
        line->setPlaceholderText(f.empty);
        line->setAccessibleName(f.title);
        const QString key = f.key;
        if (key != "project_dir") line->setText(QSettings().value("tt_check/" + key).toString());  // (this computer's, and the same for every chip)
        auto* browse = new QPushButton("Browse…", where_);
        browse->setAccessibleName(QString("Browse… ") + f.title);
        browse->setProperty("api", "ship_view_check");
        connect(browse, &QPushButton::clicked, this, [this, line, key] {
            const QString got = key == "python" ? QFileDialog::getOpenFileName(this, "Python", line->text()) : QFileDialog::getExistingDirectory(this, line->accessibleName(), line->text());
            if (!got.isEmpty()) line->setText(got), emit line->editingFinished();
        });
        connect(line, &QLineEdit::editingFinished, this, [this, line, key] {
            if (!line->isModified() && !line->hasFocus() && QSettings().value("tt_check/" + key).toString() == line->text()) return;
            line->setModified(false);
            if (key != "project_dir") QSettings().setValue("tt_check/" + key, line->text().trimmed());
            if (!running()) look();
        });
        grid->addWidget(new QLabel(f.title, where_), row, 0);
        grid->addWidget(line, row, 1);
        grid->addWidget(browse, row++, 2);
        places_.append({key, line});
    }
    where_->hide();
    connect(whereButton_, &QToolButton::toggled, this, [this](bool on) { where_->setVisible(on), whereButton_->setArrowType(on ? Qt::DownArrow : Qt::RightArrow); });
    layout->addWidget(where_);

    auto* split = new QSplitter(Qt::Horizontal, this);
    steps_ = new QTreeWidget(split);
    steps_->setAccessibleName("Steps of the check");
    steps_->setHeaderHidden(true);
    steps_->setColumnCount(2);
    steps_->setIndentation(18);
    steps_->setUniformRowHeights(true);
    steps_->header()->setStretchLastSection(false);
    steps_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    steps_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    const auto step = [this](const QString& title, const QString& about) {
        auto* i = new QTreeWidgetItem(steps_);
        i->setData(0, kName, title);
        i->setData(0, kText, about);
        QFont f = i->font(0);
        f.setBold(true);
        i->setFont(0, f);
        i->setSizeHint(0, {0, 30});
        mark(i, Waiting);
        return i;
    };
    computer_ = step("This computer", "The programs and files Tiny Tapeout's check needs.");
    project_ = step("Your project", "What is handed in: info.yaml, the layout, its outline and its netlist.");
    checks_ = step("Tiny Tapeout's checks", "Their own program, the one their servers run on what is handed in. It takes a minute or so.");
    auto* right = new QWidget(split);
    auto* rightLayout = new QVBoxLayout(right);
    rightLayout->setContentsMargins(8, 0, 0, 0);
    title_ = new QLabel(right);
    title_->setProperty("role", "heading");
    said_ = new QPlainTextEdit(right);
    said_->setReadOnly(true);
    said_->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    said_->setAccessibleName("What the step said");
    said_->setMaximumBlockCount(20000);
    rightLayout->addWidget(title_);
    rightLayout->addWidget(said_, 1);
    split->setStretchFactor(0, 2);
    split->setStretchFactor(1, 3);
    layout->addWidget(split, 1);

    connect(steps_, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* i) { show(i); });
    connect(run_, &QPushButton::clicked, this, [this] { running() ? stop() : void(start({})); });
    connect(static_cast<ThemeNotifier*>(Theme::notifier()), &ThemeNotifier::changed, this, [this] { paint(); });
    connect(&session_, &Session::changed, this, [this] {
        if ((state_ == Passed || state_ == Failed) && place("project_dir").isEmpty() && checks_->childCount()) now_->setText("The design may have changed since: run it again before handing in");
    });
    tick_ = new QTimer(this);
    tick_->setInterval(200);
    connect(tick_, &QTimer::timeout, this, [this] {
        ++turn_;
        mark(checks_, Running, since_.elapsed() / 1000.0);
    });
    verdict("Not run yet", Waiting);
    steps_->setCurrentItem(checks_);
}

TtCheck::~TtCheck() {
    if (!process_) return;
    process_->disconnect(this);
    stop();
    process_->waitForFinished(2000);
}

QString TtCheck::place(const QString& key) const {
    for (const auto& p : places_) if (p.key == key) return p.line->text().trimmed();
    return {};
}

void TtCheck::setShuttle(const QString& shuttle) {
    if (shuttle == shuttle_ || running()) return;
    shuttle_ = shuttle;
    for (auto* s : {computer_, project_, checks_}) qDeleteAll(s->takeChildren()), mark(s, Waiting);
    verdict("Not run yet", Waiting);
    now_->clear();
}

void TtCheck::mark(QTreeWidgetItem* item, State state, double seconds) {
    const Theme& t = Theme::current();
    const QString glyph = state == Running ? kTurning[turn_ % 4] : state == Passed ? "✓" : state == Failed ? "✗" : state == Skipped ? "–" : "○";
    item->setData(0, kState, state);
    item->setText(0, glyph + "  " + item->data(0, kName).toString());
    item->setForeground(0, state == Passed ? t.pass : state == Failed ? t.fail : state == Running ? t.via : t.muted);
    item->setText(1, took(seconds));
    item->setForeground(1, t.muted);
}

void TtCheck::paint() {
    for (auto* s : {computer_, project_, checks_}) {
        const QString time = s->text(1);
        mark(s, State(s->data(0, kState).toInt()));
        s->setText(1, time);
        for (int k = 0; k < s->childCount(); ++k) {
            const QString own = s->child(k)->text(1);
            mark(s->child(k), State(s->child(k)->data(0, kState).toInt()));
            s->child(k)->setText(1, own);
        }
    }
    verdict(verdict_->text(), state_);
}

void TtCheck::verdict(const QString& text, State state) {
    const Theme& t = Theme::current();
    state_ = state;
    verdict_->setText(text);
    verdict_->setStyleSheet("color: " + (state == Passed ? t.pass : state == Failed ? t.fail : state == Running ? t.via : t.ink).name());
}

void TtCheck::show(QTreeWidgetItem* item) {
    if (!item) return;
    title_->setText(item->data(0, kName).toString());
    said_->setPlainText(item == checks_ && !log_.isEmpty() ? log_ : item->data(0, kText).toString());
    if (item == checks_) said_->moveCursor(QTextCursor::End);
}

void TtCheck::fill(QTreeWidgetItem* step, const QList<flow::TtCheckItem>& items) {
    qDeleteAll(step->takeChildren());
    bool all = !items.isEmpty();
    for (const auto& i : items) {
        auto* child = new QTreeWidgetItem(step);
        child->setData(0, kName, i.name);
        QString says = i.detail.isEmpty() ? QString(i.pass ? "Passed." : "Failed.") : i.detail;
        says.replace(". Get them with: ", ".\n\nGet them with:\n").replace(", then ", ", then\n");
        child->setData(0, kText, says);
        child->setToolTip(0, i.detail);
        mark(child, i.pass ? Passed : Failed, i.seconds);
        all = all && i.pass;
    }
    mark(step, all ? Passed : Failed);
    step->setExpanded(!all || step == checks_);
}

flow::TtPrecheck TtCheck::plan(const QString& project) {
    const auto p = flow::planTtPrecheck(project, shuttle_.contains("ihp") ? "ihp-sg13g2" : "sky130A", {place("tt_tools_dir"), place("python"), place("pdk_root"), place("programs")});
    fill(computer_, p.computer);
    if (!project.isEmpty()) fill(project_, p.project);
    return p;
}

void TtCheck::look() {
    if (running()) return;
    plan(place("project_dir"));
    int missing = 0;
    for (auto* s : {computer_, project_}) for (int k = 0; k < s->childCount(); ++k) missing += s->child(k)->data(0, kState).toInt() == Failed;
    qDeleteAll(checks_->takeChildren());
    log_.clear();
    mark(checks_, Waiting);
    now_->clear();
    verdict(missing ? QString("Not ready: %1 missing").arg(missing) : "Ready to run", Waiting);
    if (computer_->data(0, kState).toInt() == Failed) {
        whereButton_->setChecked(true);
        for (int k = 0; k < computer_->childCount(); ++k)
            if (computer_->child(k)->data(0, kState).toInt() == Failed) { steps_->setCurrentItem(computer_->child(k)); break; }
    }
}

// The check looks for <top>.gds with its netlist beside it, its outline beside it or in lef, and info.yaml above
QString TtCheck::written(QString* error) {
    const QString base = QFileInfo(session_.call("api_info").value.toObject()["workspace"].toString()).absolutePath(), folder = base + "/shipping/" + shuttle_ + "_check", ours = folder + "/.checked-by-openvlsi";
    if (QFileInfo::exists(folder)) {
        if (!QFileInfo::exists(ours)) return *error = folder + " is there, and was not made by this check: move it, or give a project folder", QString();
        QDir(folder).removeRecursively();
    }
    QJsonObject args = of_;
    args["shuttle"] = shuttle_, args["draft"] = true, args["folder"] = folder;
    const cmd::Result r = session_.call("ship_package", args);
    if (!r.ok) return *error = r.error, QString();
    QFile sign(ours);
    (void)sign.open(QIODevice::WriteOnly);
    for (const QFileInfo& gds : QDir(folder + "/gds").entryInfoList({"*.gds"}, QDir::Files)) QFile::copy(folder + "/netlist/" + gds.completeBaseName() + ".v", folder + "/gds/" + gds.completeBaseName() + ".v");
    return folder;
}

bool TtCheck::start(const QJsonObject& places) {
    if (running()) return true;
    for (const auto& p : places_) {
        if (!places.contains(p.key)) continue;
        p.line->setText(places[p.key].toString());
        if (p.key != "project_dir") QSettings().setValue("tt_check/" + p.key, p.line->text());
    }
    qDeleteAll(checks_->takeChildren());
    log_.clear();
    now_->clear();
    mark(checks_, Waiting);
    QString project = place("project_dir"), error;
    if (project.isEmpty()) project = written(&error);
    const auto p = plan(project);
    if (!error.isEmpty()) {  // there is no folder to look into
        fill(project_, {{"The chip's files", false, error}});
    }
    if (!error.isEmpty() || !p.ready()) {
        mark(checks_, Skipped);
        int missing = 0;
        QTreeWidgetItem* first = nullptr;
        for (auto* s : {computer_, project_})
            for (int k = 0; k < s->childCount(); ++k)
                if (s->child(k)->data(0, kState).toInt() == Failed) ++missing, first = first ? first : s->child(k);
        verdict(QString("It cannot run yet: %1 missing").arg(missing), Failed);
        if (computer_->data(0, kState).toInt() == Failed) whereButton_->setChecked(true);
        if (first) steps_->setCurrentItem(first);
        return false;
    }
    whereButton_->setChecked(false);
    // whose verdict it will be: a folder given need not be this chip
    whose_ = place("project_dir").isEmpty() ? QString() : "of " + QFileInfo(p.project.at(1).detail).completeBaseName() + " in the folder given, not of the chip above";
    results_ = p.results;
    began_ = QDateTime::currentDateTime().addSecs(-1);  // (a file's time may be in whole seconds)
    stopping_ = false;
    process_ = new QProcess(this);
    QProcessEnvironment e = QProcessEnvironment::systemEnvironment();
    for (auto it = p.env.begin(); it != p.env.end(); ++it) e.insert(it.key(), it.value());
    process_->setProcessEnvironment(e);
    process_->setWorkingDirectory(p.command.workDir);
    process_->setProcessChannelMode(QProcess::MergedChannels);
#ifdef Q_OS_UNIX
    process_->setChildProcessModifier([] { ::setpgid(0, 0); });  // Stop ends KLayout and Magic with it
#endif
    connect(process_, &QProcess::readyRead, this, [this] { read(); });
    connect(process_, &QProcess::finished, this, [this] { finished(stopping_); });
    connect(process_, &QProcess::errorOccurred, this, [this](QProcess::ProcessError why) { if (why == QProcess::FailedToStart) log_ += process_->errorString() + "\n", finished(false); });
    run_->setText("Stop");
    verdict("Running", Running);
    since_.start();
    mark(checks_, Running, 0);
    steps_->setCurrentItem(checks_);
    log_ = p.command.displayLine() + "\n\n";
    show(checks_);
    tick_->start();
    process_->start(p.command.program, p.command.args);
    return true;
}

void TtCheck::stop() {
    if (!process_) return;
    stopping_ = true;
#ifdef Q_OS_UNIX
    if (const auto pid = process_->processId(); pid > 0) ::kill(-pid_t(pid), SIGTERM);
#elif defined(Q_OS_WIN)
    QProcess::execute("taskkill", {"/T", "/F", "/PID", QString::number(process_->processId())});  // (a program without a window does not hear terminate)
#endif
    process_->terminate();
}

void TtCheck::read() {
    const QString more = QString::fromUtf8(process_->readAll());
    log_ += more;
    for (const QString& l : more.split('\n'))  // what it says it does now
        if (l.startsWith("INFO: Running") || l.startsWith("INFO: Reading")) now_->setText(l.mid(6).section(" on /", 0, 0).section(" /", 0, 0));
    if (steps_->currentItem() == checks_) {
        said_->moveCursor(QTextCursor::End);
        said_->insertPlainText(more);
        said_->moveCursor(QTextCursor::End);
    }
}

void TtCheck::finished(bool stopped) {
    if (!process_) return;
    read();
    tick_->stop();
    const double seconds = since_.elapsed() / 1000.0;
    process_->deleteLater();
    process_ = nullptr;
    run_->setText("Run Check");
    now_->clear();
    if (stopped) {
        mark(checks_, Skipped, seconds);
        return verdict("Stopped", Waiting);
    }
    const auto found = flow::readTtResults(results_, began_);
    if (found.isEmpty()) {  // it never got to its verdicts
        mark(checks_, Failed, seconds);
        steps_->setCurrentItem(checks_);
        show(checks_);
        return verdict("It ended before it had checked anything: its last lines say why", Failed);
    }
    fill(checks_, found);
    const int failed = int(std::count_if(found.begin(), found.end(), [](const auto& i) { return !i.pass; }));
    mark(checks_, failed ? Failed : Passed, seconds);
    now_->setText(whose_);
    verdict(failed ? QString("%1 of %2 checks failed").arg(failed).arg(found.size()) : QString("All %1 checks passed").arg(found.size()), failed ? Failed : Passed);
    if (!failed) return steps_->setCurrentItem(checks_), show(checks_);
    for (int k = 0; k < checks_->childCount(); ++k)
        if (checks_->child(k)->data(0, kState).toInt() == Failed) return steps_->setCurrentItem(checks_->child(k));
}

QJsonObject TtCheck::shown() const {
    QJsonArray steps;
    for (const auto* s : {computer_, project_, checks_}) {
        QJsonArray items;
        for (int k = 0; k < s->childCount(); ++k) {
            const auto* i = s->child(k);
            items.append(QJsonObject{{"name", i->data(0, kName).toString()}, {"state", kStates[i->data(0, kState).toInt()]}, {"detail", i->data(0, kText).toString()}, {"time", i->text(1)}});
        }
        steps.append(QJsonObject{{"name", s->data(0, kName).toString()}, {"state", kStates[s->data(0, kState).toInt()]}, {"time", s->text(1)}, {"items", items}});
    }
    return {{"running", running()}, {"verdict", verdict_->text()}, {"note", now_->text()}, {"steps", steps}, {"log", log_.right(4000)}};
}

}  // namespace app
