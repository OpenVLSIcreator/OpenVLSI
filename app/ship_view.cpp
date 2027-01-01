#include "app/ship_view.h"

#include "app/theme.h"
#include "app/tt_check.h"
#include "app/ui_commands.h"

#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QDesktopServices>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSplitter>
#include <QTabWidget>
#include <QTimer>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>

#include <map>

namespace app {

namespace {

enum Column { State, Asked, FoundText, Mend, ColumnCount };

QColor colourOf(const QString& state, bool required) {
    const Theme& t = Theme::current();
    if (state == "met") return t.pass;
    if (state == "does not apply") return t.muted;
    if (state == "not met") return required ? t.fail : t.warn;
    return t.warn;
}

// Several lines that are kept when the keyboard leaves them
class Lines : public QPlainTextEdit {
public:
    std::function<void()> left;
protected:
    void focusOutEvent(QFocusEvent* e) override {
        QPlainTextEdit::focusOutEvent(e);
        if (left) left();
    }
};

}  // namespace

ShipView::ShipView(Session& session, const QJsonObject& of, QWidget* parent) : QMainWindow(parent, Qt::Window), session_(session), of_(of) {
    setWindowTitle("Ship it: " + name());
    auto* central = new QWidget(this);
    auto* layout = new QVBoxLayout(central);
    layout->setContentsMargins(14, 12, 14, 10);
    layout->setSpacing(8);

    auto* top = new QHBoxLayout();
    auto* title = new QLabel(name(), central);
    title->setProperty("role", "heading");
    shuttles_ = new QComboBox(central);
    shuttles_->setAccessibleName("Shuttle");
    shuttles_->setToolTip("Which run it is to go on: each is a file that says what is asked, and where that was read");
    verdict_ = new QLabel(central);
    verdict_->setAccessibleName("Verdict");
    auto* again = new QPushButton("Check Again", central);
    again->setToolTip("Reads the reports of the checks again");
    auto* draft = new QPushButton("Write Draft", central);
    draft->setToolTip("The folder as it would be now, marked as a draft in its files");
    auto* pack = new QPushButton("Write Package", central);
    pack->setToolTip("The folder to hand in. Nothing is sent: that is yours to do");
    top->addWidget(title);
    top->addSpacing(12);
    top->addWidget(new QLabel("for", central));
    top->addWidget(shuttles_);
    top->addSpacing(12);
    top->addWidget(verdict_);
    top->addStretch(1);
    for (auto* b : {again, draft, pack}) top->addWidget(b);
    layout->addLayout(top);
    about_ = new QLabel(central);
    about_->setWordWrap(true);
    about_->setProperty("role", "muted");
    layout->addWidget(about_);

    pages_ = new QTabWidget(central);
    pages_->setDocumentMode(true);
    auto* split = new QSplitter(Qt::Vertical, pages_);
    lines_ = new QTreeWidget(split);
    lines_->setAccessibleName("What the shuttle asks");
    lines_->setColumnCount(ColumnCount);
    lines_->setHeaderLabels({"State", "Asked", "Found", "Action"});
    lines_->setRootIsDecorated(false);
    lines_->setUniformRowHeights(true);
    lines_->header()->setStretchLastSection(false);
    lines_->header()->setSectionResizeMode(FoundText, QHeaderView::Stretch);
    lines_->setColumnWidth(State, 110);
    lines_->setColumnWidth(Asked, 310);
    lines_->setColumnWidth(Mend, 190);
    lines_->setColumnHidden(Mend, true);
    detail_ = new QLabel(split);
    detail_->setTextFormat(Qt::RichText);
    detail_->setWordWrap(true);
    detail_->setAlignment(Qt::AlignTop);
    detail_->setContentsMargins(8, 8, 8, 8);
    detail_->setTextInteractionFlags(Qt::TextBrowserInteraction);
    detail_->setOpenExternalLinks(true);
    split->setStretchFactor(0, 5);
    split->setStretchFactor(1, 1);
    pages_->addTab(split, "Checklist");
    project_ = new QScrollArea(pages_);
    project_->setWidgetResizable(true);
    project_->setFrameShape(QFrame::NoFrame);
    pages_->addTab(project_, "The Project");
    check_ = new TtCheck(session_, of_, pages_);
    pages_->addTab(check_, "Tiny Tapeout's Check");
    pages_->setTabVisible(2, false);
    layout->addWidget(pages_, 1);
    message_ = new QLabel(central);
    message_->setWordWrap(true);
    message_->setTextInteractionFlags(Qt::TextBrowserInteraction);
    connect(message_, &QLabel::linkActivated, this, [](const QString& link) { QDesktopServices::openUrl(QUrl(link)); });
    layout->addWidget(message_);
    setCentralWidget(central);

    QMenu* menu = menuBar()->addMenu("&Ship");
    menu->addAction("Check Again", QKeySequence("F5"), this, [this] { check(); });
    menu->addSeparator();
    menu->addAction("Write Package", this, [this] { write(false); });
    menu->addAction("Write Draft", this, [this] { write(true); });
    menu->addSeparator();
    menu->addAction("Shuttle File of Your Own…", this, [this] {
        if (form_ && form_("shuttle_save", {{"from", shuttle_}})) say("The copy is a file to edit; it is read again each time the list is (docs/shuttles.md says what may be in it)."), later();
    });
    menu->addSeparator();
    menu->addAction("Tiny Tapeout's Check", this, [this] {
        if (!shuttleCheck()) say("That is for Tiny Tapeout's runs: choose one of them above.", true);
    });
    menu->addAction("Export Free TT gds.yaml…", this, [this] {
        if (form_) form_("tt_export_workflow", {{"pdk", shuttle_.contains("ihp", Qt::CaseInsensitive) ? QString("ihp-sg13g2") : QString("sky130A")}});
    });
    connect(again, &QPushButton::clicked, this, [this] { check(); });
    connect(draft, &QPushButton::clicked, this, [this] { write(true); });
    connect(pack, &QPushButton::clicked, this, [this] { write(false); });
    bindActions(this, {{"Check Again", "ship_checklist"}, {"Write Package", "ship_package"}, {"Write Draft", "ship_package"},
                       {"Shuttle File of Your Own…", "shuttle_save"}, {"Tiny Tapeout's Check", "ship_view"},
                       {"Export Free TT gds.yaml…", "tt_export_workflow"}});

    connect(shuttles_, &QComboBox::activated, this, [this](int k) { chooseShuttle(shuttles_->itemData(k).toString()); });
    connect(lines_, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* i) { detail_->setText(i ? i->data(State, Qt::UserRole + 1).toString() : QString()); });
    connect(lines_, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* i) { mend(i->data(State, Qt::UserRole).toString()); });
    connect(pages_, &QTabWidget::currentChanged, this, [this](int page) {
        if (page == 0 && dirty_) check();
        if (page == 1) fillForm();
        if (page == 2) check_->look();
    });
    connect(&session_, &Session::changed, this, [this] { later(); });
    connect(static_cast<ThemeNotifier*>(Theme::notifier()), &ThemeNotifier::changed, this, [this] { later(); });
    once_ = new QTimer(this);
    once_->setSingleShot(true);
    once_->setInterval(300);  // several changes in a row are looked at once
    connect(once_, &QTimer::timeout, this, [this] { if (isVisible() && pages_->currentIndex() == 0 && dirty_) check(); });
    poll_ = new QTimer(this);
    poll_->setInterval(2000);
    connect(poll_, &QTimer::timeout, this, [this] { if (isVisible() && pages_->currentIndex() == 0 && !dirty_ && marks() != seen_) say(""), check(); });
    poll_->start();

    // of the shuttles that take this process, one's own before those built in
    QString first;
    for (const auto& v : session_.call("shuttle_list", of_.contains("run") ? QJsonObject{{"run", of_["run"]}} : QJsonObject{{"library", of_["library"]}}).value.toArray()) {
        const QJsonObject o = v.toObject();
        if (first.isEmpty() || (o["where"] != "built in" && o["problems"].toArray().isEmpty())) first = o["name"].toString();
    }
    shuttle_ = first;
}

QString ShipView::name() const { return of_.contains("run") ? of_["run"].toString() : of_["library"].toString() + "/" + of_["cell"].toString(); }

bool ShipView::say(const QString& what, bool bad) {
    message_->setText(what);
    message_->setStyleSheet(bad ? "color: " + Theme::current().fail.name() : QString());
    return !bad;
}

void ShipView::later() {
    dirty_ = true;
    once_->start();
}

void ShipView::showEvent(QShowEvent* e) {
    QMainWindow::showEvent(e);
    if (dirty_) once_->start();
}

QString ShipView::marks() const {
    QString out;
    for (const auto& v : session_.call("jobs_list").value.toArray()) out += v.toObject()["job"].toString() + v.toObject()["state"].toString() + ";";
    for (const auto& v : last_["lines"].toArray())  // a timing analysis is no job of its own
        if (const QJsonObject fix = v.toObject()["fix"].toObject(); fix["command"] == "timing_analyze") out += session_.call("timing_report", {{"run", fix["args"].toObject()["run"]}}).value.toObject()["state"].toString();
    return out;
}

bool ShipView::chooseShuttle(const QString& name) {
    const QString before = shuttle_;
    shuttle_ = name;
    check();
    if (last_["shuttle"] == name) return pages_->currentIndex() == 1 ? (fillForm(), true) : true;
    const QString why = message_->text();
    shuttle_ = before;
    check();
    return say(why, true);
}

void ShipView::showPage(bool project) {
    pages_->setCurrentIndex(project ? 1 : 0);
}

TtCheck* ShipView::shuttleCheck() {
    if (!shuttle_.startsWith("tinytapeout")) return nullptr;
    check_->setShuttle(shuttle_);
    pages_->setTabVisible(2, true);
    pages_->setCurrentIndex(2);
    return check_;
}

void ShipView::check() {
    dirty_ = false;
    QJsonObject args = of_;
    args["shuttle"] = shuttle_;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    seen_ = marks();
    shuttles_->clear();
    QString about;
    for (const auto& v : session_.call("shuttle_list", of_.contains("run") ? QJsonObject{{"run", of_["run"]}} : QJsonObject{{"library", of_["library"]}}).value.toArray()) {
        const QJsonObject o = v.toObject();
        const QString title = o["title"].toString();
        shuttles_->addItem(title.isEmpty() ? o["name"].toString() : title, o["name"]);
        if (o["name"] == shuttle_) shuttles_->setCurrentIndex(shuttles_->count() - 1), about = o["about"].toString();
    }
    const cmd::Result r = session_.call("ship_checklist", args);
    QApplication::restoreOverrideCursor();
    about_->setText(about);
    check_->setShuttle(shuttle_);
    pages_->setTabVisible(2, shuttle_.startsWith("tinytapeout"));
    const QString keep = lines_->currentItem() ? lines_->currentItem()->data(State, Qt::UserRole).toString() : QString();
    lines_->clear();
    detail_->clear();
    last_ = r.value.toObject();
    if (!r.ok) {
        verdict_->clear();
        say(r.error, true);
        return;
    }
    std::map<QString, int> count;
    bool anyFix = false;
    for (const auto& v : last_["lines"].toArray()) {
        const QJsonObject o = v.toObject(), source = o["source"].toObject(), fix = o["fix"].toObject();
        const QString id = o["id"].toString(), state = o["state"].toString(), title = o["title"].toString();
        const bool required = o["required"].toBool();
        if (required) ++count[state];
        auto* item = new QTreeWidgetItem(lines_, {state, title + (required ? "" : " (advice)"), o["found"].toString()});
        item->setData(State, Qt::UserRole, id);
        item->setForeground(State, colourOf(state, required));
        item->setToolTip(Asked, title);
        item->setToolTip(FoundText, o["found"].toString());
        item->setSizeHint(State, {0, 30});
        QString text = "<b>" + title.toHtmlEscaped() + "</b><br>" + state.left(1).toUpper() + state.mid(1) + ": " + o["found"].toString().toHtmlEscaped();
        if (o.contains("note")) text += "<br>" + o["note"].toString().toHtmlEscaped();
        const QString url = source["url"].toString(), read = source["title"].toString().toHtmlEscaped();
        text += "<br><span style='color:" + Theme::current().muted.name() + "'>Asked by: " + (url.isEmpty() ? read : "<a href='" + url.toHtmlEscaped() + "'>" + read + "</a>, read on " + source["read"].toString()) + "</span>";
        item->setData(State, Qt::UserRole + 1, text);
        if (fix.isEmpty() && !fix.contains("fact")) continue;
        auto* cell = new QWidget(lines_);
        auto* row = new QHBoxLayout(cell);
        row->setContentsMargins(4, 2, 4, 2);
        const auto button = [&](const QString& what, const QString& api, bool explain) {
            auto* b = new QPushButton(what, cell);
            b->setAccessibleName(what + ": " + title);  // there are many alike
            b->setProperty("api", api);
            connect(b, &QPushButton::clicked, this, [this, id, explain] { mend(id, explain); }, Qt::QueuedConnection);  // the list may be made anew, this button with it
            row->addWidget(b);
        };
        button(fix["title"].toString(), fix["command"].toString(), false);
        if (fix["command"] != "project_set" && fix.contains("fact")) button("Explain…", "project_set", true);
        row->addStretch(1);
        lines_->setItemWidget(item, Mend, cell);
        anyFix = true;
        if (id == keep) lines_->setCurrentItem(item);
    }
    lines_->setColumnHidden(Mend, !anyFix);
    if (!lines_->currentItem())  // the first that stands in the way
        for (int k = 0; k < lines_->topLevelItemCount(); ++k)
            if (const QString st = lines_->topLevelItem(k)->text(State); st == "not met" || st == "not checked") {
                lines_->setCurrentItem(lines_->topLevelItem(k));
                break;
            }
    const bool ready = last_["ready"].toBool();
    verdict_->setText(ready ? QString("Ready to hand in") : QString("%1 met, %2 not met, %3 not checked").arg(count["met"]).arg(count["not met"]).arg(count["not checked"]));
    verdict_->setStyleSheet("color: " + (ready ? Theme::current().pass : Theme::current().warn).name());
}

bool ShipView::mend(const QString& id, bool explain) {
    for (const auto& v : last_["lines"].toArray()) {
        const QJsonObject o = v.toObject(), fix = o["fix"].toObject();
        if (o["id"] != id) continue;
        if (fix.isEmpty()) return say("There is nothing to be done here for it: " + o["found"].toString(), true);
        const QString command = fix["command"].toString();
        if (explain && !fix.contains("fact")) return say("There is no finding here to explain", true);
        if (command == "project_set" || explain) {
            goTo(fix["fact"].toString(), fix["key"].toString());
            return say("");
        }
        const QJsonObject args = fix["args"].toObject();
        if (fix["form"].toBool() && form_) {
            if (form_(command, args)) {
                if (command == "cell_rename") say("The cell has a new name: open Ship It on that one.");  // this tab is of a cell that is no more
                later();
            }
            return true;
        }
        const cmd::Result r = session_.call(command, args);
        if (!r.ok) return say(r.error, true);
        const bool runs = args.contains("wait");
        if (runs) check();
        return say(runs ? "It runs now: the line changes when it is done, and the Jobs tab follows it." : "");
    }
    return say("There is no line " + id, true);
}

bool ShipView::write(bool draft) {
    QJsonObject args = of_;
    args["shuttle"] = shuttle_;
    if (draft) args["draft"] = true;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const cmd::Result r = session_.call("ship_package", args);
    QApplication::restoreOverrideCursor();
    if (!r.ok) return say(r.error.toHtmlEscaped(), true);
    const QString folder = r.value.toObject()["folder"].toString();
    return say(QString(draft ? "A draft, and marked so" : "Ready to hand in") + ": <a href='" + QUrl::fromLocalFile(folder).toString() + "'>" + folder.toHtmlEscaped() + "</a>, " + QString::number(r.value.toObject()["files"].toArray().size()) + " files. Its README says how to hand it in; nothing has been sent.");
}

void ShipView::set(const QString& fact, const QJsonValue& value) {
    if (filling_) return;
    const cmd::Result r = session_.call("project_set", {{"facts", QJsonObject{{fact, value}}}});
    say(r.ok ? QString() : r.error, !r.ok);
}

// The facts as a form: what the shuttle wants of them, each kept as it is left
void ShipView::fillForm() {
    const cmd::Result got = session_.call("project_get", {{"shuttle", shuttle_}});
    if (!got.ok) return void(say(got.error, true));
    const QJsonObject facts = got.value.toObject()["facts"].toObject(), asks = session_.call("shuttle_get", {{"shuttle", shuttle_}}).value.toObject()["content"].toObject();
    if (last_.isEmpty()) check();
    filling_ = true;
    auto* page = new QWidget;
    auto* outer = new QHBoxLayout(page);
    auto* column = new QWidget(page);
    column->setMaximumWidth(820);
    auto* form = new QFormLayout(column);
    form->setFieldGrowthPolicy(QFormLayout::ExpandingFieldsGrow);
    form->setLabelAlignment(Qt::AlignLeft);
    form->setHorizontalSpacing(18);
    outer->addWidget(column, 1);
    outer->addStretch(0);
    const auto heading = [&](const QString& text, const QString& about) {
        auto* l = new QLabel(text, column);
        l->setProperty("role", "heading");
        form->addRow(l);
        auto* a = new QLabel(about, column);
        a->setProperty("role", "muted");
        a->setWordWrap(true);
        form->addRow(a);
    };
    const auto named = [&](QWidget* w, const QString& label, const QString& about, const QString& fact, const QString& key) {
        w->setAccessibleName(label);
        w->setToolTip(about);
        w->setProperty("fact", fact);
        w->setProperty("key", key);
        auto* l = new QLabel(label, column);
        l->setWordWrap(true);
        l->setFixedWidth(230);
        l->setToolTip(about);
        form->addRow(l, w);
    };
    const auto line = [&](const QString& label, const QString& about, const QString& fact, const QString& key, const QString& text, std::function<QJsonValue(const QString&)> read) {
        auto* e = new QLineEdit(text, column);
        e->setPlaceholderText(about);
        connect(e, &QLineEdit::editingFinished, this, [this, e, fact, key, read, had = text]() mutable {
            if (e->text() == had) return;
            had = e->text();
            const QJsonValue v = read(had.trimmed());
            set(fact, key.isEmpty() ? v : QJsonValue(QJsonObject{{key, v}}));
        });
        named(e, label, about, fact, key);
    };
    const auto plain = [](const QString& t) { return t.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(t); };

    heading("What it is", "These go on the shuttle's own form and data sheet, and into the package.");
    for (const auto& v : got.value.toObject()["known"].toArray()) {
        const QJsonObject f = v.toObject();
        const QString fact = f["name"].toString(), type = f["type"].toString(), label = f["title"].toString(), about = f["about"].toString();
        const QJsonValue now = facts[fact];
        if (type == "map") continue;  // below
        if (type == "lines") {
            auto* e = new Lines;
            e->setPlainText(now.toString());
            e->setPlaceholderText(about);
            e->setFixedHeight(76);
            e->setTabChangesFocus(true);
            e->left = [this, e, fact, had = now.toString()]() mutable {
                if (e->toPlainText() == had) return;
                had = e->toPlainText();
                set(fact, had.trimmed().isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(had));
            };
            named(e, label, about, fact, "");
        } else if (type == "choice") {
            auto* e = new QComboBox(column);
            e->addItem("");
            for (const auto& c : f["choices"].toArray()) e->addItem(c.toString());
            e->setCurrentText(now.toString());
            connect(e, &QComboBox::activated, this, [this, e, fact, plain] { set(fact, plain(e->currentText())); });
            named(e, label, about, fact, "");
        } else if (type == "number") {
            line(label, about, fact, "", now.isDouble() ? QString::number(now.toDouble(), 'g', 12) : QString(), [plain](const QString& t) {
                bool ok = false;
                const double n = t.toDouble(&ok);
                return ok ? QJsonValue(n) : plain(t);  // which is refused, with why
            });
        } else if (type == "texts") {
            QStringList all;
            for (const auto& e : now.toArray()) all << e.toString();
            line(label, about + " (between commas)", fact, "", all.join(", "), [](const QString& t) {
                QJsonArray list;
                for (const QString& e : t.split(',', Qt::SkipEmptyParts)) if (!e.trimmed().isEmpty()) list.append(e.trimmed());
                return list.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(list);
            });
        } else {
            line(label, about, fact, "", now.toString(), plain);
        }
    }
    if (const QJsonArray sizes = asks["sizes"].toArray(); !sizes.isEmpty()) {
        auto* e = new QComboBox(column);
        e->addItem("Whichever it fits", "");
        const QString chosen = facts["slots"].toObject()[shuttle_].toString();
        for (const auto& s : sizes) {
            const QJsonObject o = s.toObject();
            e->addItem(QString("%1: %2 x %3 um").arg(o["name"].toString()).arg(o["width_um"].toDouble()).arg(o["height_um"].toDouble()), o["name"]);
            if (o["name"] == chosen) e->setCurrentIndex(e->count() - 1);
        }
        connect(e, &QComboBox::activated, this, [this, e, plain] { set("slots", QJsonObject{{shuttle_, plain(e->currentData().toString())}}); });
        named(e, "Size taken", "Of those the shuttle offers", "slots", shuttle_);
    }
    // a table of names, each with a text: what there is, and what has been said of others
    const auto table = [&](const QString& fact, QStringList names, const QString& about) {
        const QJsonObject said = facts[fact].toObject();
        for (const QString& k : said.keys()) if (!names.contains(k)) names << k;
        for (const QString& k : names) line(k, about, fact, k, said[k].toString(), plain);
    };
    const auto list = [&](const char* key) { QStringList l; for (const auto& e : last_[key].toArray()) l << e.toString(); return l; };
    bool own = false;  // the shuttle has pin names of its own: ui[0]
    QStringList pins = list("pins");
    for (const auto& p : asks["requirements"].toArray()) own = own || p.toObject()["fact"] == "pins";
    if (own) {
        pins.clear();
        const std::function<void(const QJsonValue&)> look = [&](const QJsonValue& v) {
            if (v.isObject()) for (const auto& e : v.toObject()) look(e);
            else if (v.isArray()) for (const auto& e : v.toArray()) look(e);
            else if (const QString t = v.toString(); t.startsWith("{pin:") && t.endsWith("}")) pins << t.mid(5).chopped(1);
        };
        for (const auto& p : asks["package"].toArray()) look(p.toObject()["content"]);
        pins.sort();
    }
    heading("What each pin is for", pins.isEmpty() ? "Its schematic, or its symbol, has no pins yet." : own ? "By the shuttle's own names for its pins; those not used stay empty." : "Every pin of the chip, as its schematic names it.");
    table("pins", pins, "What it is for");
    QStringList rules = list("broken");
    if (!rules.isEmpty() || !facts["explained"].toObject().isEmpty()) {
        heading("Design rules broken on purpose", "Why each is right as it is. It goes into the package with the finding.");
        table("explained", rules, "Why this is right");
    }
    bool any = false;
    for (const auto& v : asks["requirements"].toArray()) {
        const QJsonObject o = v.toObject();
        if (o["check"] != "ask") continue;
        if (!any) heading("What only the shuttle knows", "Ask it, and write what it said, and when: the list then takes your word for it, and says so.");
        any = true;
        const QString key = shuttle_ + "/" + o["id"].toString();
        line(o["title"].toString(), o["where"].toString(), "answers", key, facts["answers"].toObject()[key].toString(), plain);
    }
    project_->setWidget(page);
    filling_ = false;
}

void ShipView::goTo(const QString& fact, const QString& key) {
    if (pages_->currentIndex() == 1) fillForm();
    else pages_->setCurrentIndex(1);
    for (QWidget* w : project_->widget()->findChildren<QWidget*>())
        if (w->property("fact") == fact && (key.isEmpty() || w->property("key") == key)) {
            QTimer::singleShot(0, w, [this, w] { project_->ensureWidgetVisible(w, 0, 120); });  // once it is laid out
            w->setFocus(Qt::OtherFocusReason);
            return;
        }
}

QJsonObject ShipView::shown() const {
    QJsonArray lines;
    for (int k = 0; k < lines_->topLevelItemCount(); ++k) {
        const auto* i = lines_->topLevelItem(k);
        lines.append(QJsonObject{{"id", i->data(State, Qt::UserRole).toString()}, {"state", i->text(State)}, {"asked", i->text(Asked)}, {"found", i->text(FoundText)}});
    }
    QJsonObject out = of_;
    out["shuttle"] = shuttle_, out["page"] = pages_->currentIndex() == 2 ? "check" : pages_->currentIndex() == 1 ? "project" : "checklist", out["verdict"] = verdict_->text(), out["lines"] = lines, out["message"] = message_->text();
    if (shuttle_.startsWith("tinytapeout")) out["check"] = check_->shown();
    return out;
}

}  // namespace app
