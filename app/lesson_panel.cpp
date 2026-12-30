#include "app/lesson_panel.h"

#include "app/icons.h"
#include "app/theme.h"

#include <QApplication>
#include <QDesktopServices>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QScrollBar>
#include <QTimer>
#include <QToolButton>
#include <QToolTip>
#include <QUrl>
#include <QVBoxLayout>

#include <stdexcept>

namespace app {

namespace {

// A ring round a control, over it and letting everything through
class Outline : public QWidget {
public:
    explicit Outline(QWidget* over) : QWidget(over) {
        setObjectName("lessonOutline");
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setFocusPolicy(Qt::NoFocus);
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        QColor halo = Theme::current().via;
        halo.setAlpha(70);
        p.setPen(QPen(halo, 5));
        p.drawRoundedRect(QRectF(rect()).adjusted(3, 3, -3, -3), 5, 5);
        p.setPen(QPen(Theme::current().via, 2));
        p.drawRoundedRect(QRectF(rect()).adjusted(3, 3, -3, -3), 5, 5);
    }
};

QString noMnemonic(QString s) {
    return s.replace('&', "&&");
}

// **bold**, `code` and [[word]] or [[word|as written]], as the labels show them
QString html(const QString& marked) {
    QString t = marked.toHtmlEscaped();
    static const QRegularExpression bold("\\*\\*([^*]+)\\*\\*"), code("`([^`]+)`"), plain("\\[\\[([^\\]|]+)\\]\\]"), named("\\[\\[([^\\]|]+)\\|([^\\]]+)\\]\\]"), web("\\((https://[^)\\s]+)\\)");
    const QString a = QString("<a style=\"color:%1; text-decoration:none\" href=\"").arg(Theme::current().via.name());
    t.replace(bold, "<b>\\1</b>");
    t.replace(code, "<span style=\"font-family:Menlo\">\\1</span>");
    t.replace(plain, a + "word:\\1\">\\1</a>");
    t.replace(named, a + "word:\\1\">\\2</a>");
    t.replace(web, "(" + a + "\\1\">\\1</a>)");
    return t.replace("\n", "<br>");
}

// Where a step is done, in words: "Create > Wire", "rtl on the left, then the button New design…"
QString inWords(const QJsonArray& places) {
    QStringList out;
    for (const auto& v : places) {
        const QString kind = v.toObject().value("kind").toString(), text = v.toObject().value("text").toString();
        if (kind == "menu_item" && !out.isEmpty()) out.last() += " > " + text;
        else if (kind == "menu") out << "the menu " + text;
        else if (kind == "rail") out << text + " on the rail at the left";
        else if (kind == "tree_item") out << "“" + text + "” in the panel at the left";
        else if (kind == "button" || kind == "tab" || kind == "field") out << "the " + kind + " " + text;
        else if (kind.endsWith("_point")) out << "the drawing";
        else out << text;
    }
    return out.join(", then ");
}

}  // namespace

LessonPanel::LessonPanel(Session& session, QWidget* window) : QWidget(window), session_(session), lessons_(session), window_(window), follow_(new QTimer(this)) {
    setObjectName("lessons");
    setAttribute(Qt::WA_StyledBackground);
    setMinimumWidth(360);
    setAccessibleName("Learn");
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(0);
    auto* head = new QHBoxLayout;
    head->setContentsMargins(14, 8, 8, 0);
    title_ = new QLabel(this);
    title_->setProperty("role", "heading");
    title_->setAccessibleName("Lesson");
    head->addWidget(title_, 1);
    auto* close = new QToolButton(this);
    close->setObjectName("tabClose");
    close->setIcon(icons::get("close"));
    close->setIconSize({12, 12});
    close->setToolTip("Close. A lesson stays where it is: Help > Learn goes on");
    close->setAccessibleName("Close Learn");
    connect(close, &QToolButton::clicked, this, [this] { act("lesson_show", {{"visible", false}}); });
    connect(static_cast<ThemeNotifier*>(Theme::notifier()), &ThemeNotifier::changed, this, [this, close] { close->setIcon(icons::get("close")); render(); });
    head->addWidget(close);
    column->addLayout(head);
    auto* under = new QHBoxLayout;
    under->setContentsMargins(14, 0, 14, 6);
    progress_ = new QLabel(this);
    progress_->setProperty("role", "muted");
    progress_->setAccessibleName("Lesson progress");
    under->addWidget(progress_, 1);
    all_ = link("All lessons", "lesson_stop", this, [this] { act("lesson_stop"); });
    under->addWidget(all_);
    column->addLayout(under);
    scroll_ = new QScrollArea(this);
    scroll_->setWidgetResizable(true);
    scroll_->setFrameShape(QFrame::NoFrame);
    scroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll_->setFocusPolicy(Qt::NoFocus);
    scroll_->viewport()->setObjectName("lessonPage");
    column->addWidget(scroll_, 1);
    said_ = new QLabel(this);
    said_->setWordWrap(true);
    said_->setProperty("role", "error");
    said_->setContentsMargins(14, 6, 14, 10);
    said_->setAccessibleName("Lesson error");
    said_->hide();
    column->addWidget(said_);
    follow_->setInterval(300);
    connect(follow_, &QTimer::timeout, this, [this] { outline(); });
    connect(&lessons_, &Lessons::changed, this, &LessonPanel::render);
    addCommands();
    render();
}

QLabel* LessonPanel::text(const QString& marked, QWidget* parent, const char* role) {
    auto* l = new QLabel(html(marked), parent);
    l->setTextFormat(Qt::RichText);
    l->setWordWrap(true);
    l->setMinimumWidth(0);
    l->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::LinksAccessibleByMouse | Qt::LinksAccessibleByKeyboard);
    l->setFocusPolicy(marked.contains("[[") || marked.contains("(https://") ? Qt::StrongFocus : Qt::ClickFocus);
    l->setOpenExternalLinks(false);
    if (role) l->setProperty("role", role);
    connect(l, &QLabel::linkHovered, l, [this, l](const QString& href) {
        if (href.startsWith("word:")) QToolTip::showText(QCursor::pos(), lessons_.words().value(href.mid(5)).toString(), l);
        else QToolTip::hideText();
    });
    connect(l, &QLabel::linkActivated, this, [this](const QString& href) {
        if (!href.startsWith("word:")) return void(QDesktopServices::openUrl(QUrl(href)));
        if (!opened_.contains(href.mid(5))) opened_ << href.mid(5);
        QTimer::singleShot(0, this, &LessonPanel::render);  // the label is still handling the click
    });
    return l;
}

QPushButton* LessonPanel::link(const QString& text, const char* api, QWidget* parent, std::function<void()> press) {
    auto* b = new QPushButton(noMnemonic(text), parent);
    b->setObjectName("linkButton");
    b->setProperty("api", api);
    b->setCursor(Qt::PointingHandCursor);
    connect(b, &QPushButton::clicked, this, [press = std::move(press)] { press(); });
    return b;
}

void LessonPanel::act(const QString& command, const QJsonObject& args) {
    QTimer::singleShot(0, this, [this, command, args] {  // out of the button's click: the page it is on is made anew
        QApplication::setOverrideCursor(Qt::WaitCursor);
        const cmd::Result r = session_.call(command, args);
        QApplication::restoreOverrideCursor();
        said_->setText(r.error);
        said_->setVisible(!r.ok);
    });
}

QWidget* LessonPanel::listPage() {
    auto* page = new QWidget;
    auto* column = new QVBoxLayout(page);
    column->setContentsMargins(14, 4, 14, 14);
    column->setSpacing(2);
    column->addWidget(text("**OpenVLSI Academy** — hands-on VLSI, Apple M1-class SoC capstone, device physics, and graduate TreeSPICE solver internals.", page, "muted"));
    column->addSpacing(6);

    // Quick-launch Physics Visualizer + Track filter row
    auto* toolsRow = new QHBoxLayout;
    toolsRow->setSpacing(6);
    auto* pvBtn = new QPushButton("Physics Visualizer…", page);
    pvBtn->setProperty("api", "ui_physics_visualizer");
    connect(pvBtn, &QPushButton::clicked, this, [this] { act("ui_physics_visualizer"); });
    toolsRow->addWidget(pvBtn);
    toolsRow->addStretch(1);
    column->addLayout(toolsRow);
    column->addSpacing(6);

    auto* filterRow = new QHBoxLayout;
    filterRow->setSpacing(4);
    const std::pair<QString, QString> tracks[] = {
        {"", "All"},
        {"foundations", "Core"},
        {"soc_capstone", "M1 SoC"},
        {"treespice_grad", "Grad"}
    };
    for (const auto& [tid, label] : tracks) {
        auto* b = new QPushButton(label, page);
        b->setProperty("api", "lesson_list");
        b->setCheckable(true);
        b->setChecked(trackFilter_ == tid);
        b->setMinimumWidth(0);
        b->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        connect(b, &QPushButton::clicked, this, [this, tid = tid] {
            trackFilter_ = tid;
            render();
        });
        filterRow->addWidget(b, 1);
    }
    column->addLayout(filterRow);

    for (const auto& v : lessons_.list()) {
        const QJsonObject l = v.toObject();
        const QString track = l["track"].toString("foundations");
        if (!trackFilter_.isEmpty() && track != trackFilter_) continue;
        const QString id = l["lesson"].toString(), name = l["title"].toString();
        const bool begun = l["begun"].toBool(), done = l["done"].toBool();
        column->addSpacing(10);
        QStringList problems;
        for (const auto& p : l["problems"].toArray()) problems << p.toString();
        if (!problems.isEmpty()) {
            column->addWidget(text("**" + name + "**", page));
            column->addWidget(text("This file cannot be used yet:\n" + problems.mid(0, 5).join("\n"), page, "error"));
            continue;
        }
        auto* open = link(name, "lesson_start", page, [this, id] { act("lesson_start", {{"lesson", id}}); });
        open->setProperty("focusKey", "lesson:" + id);
        open->setAccessibleDescription(l["about"].toString());
        open->setToolTip(name);
        open->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        column->addWidget(open);
        QStringList meta;
        if (track == "soc_capstone") meta << "M1-Class SoC";
        else if (track == "treespice_grad") meta << "TreeSPICE Grad";
        else meta << "Foundations";
        if (const QString lvl = l["level"].toString(); !lvl.isEmpty()) meta << lvl;
        if (const QString tier = l["model_tier"].toString(); !tier.isEmpty()) meta << tier;
        column->addWidget(text("`" + meta.join(" · ") + "`", page, "muted"));
        column->addWidget(text(l["about"].toString(), page));
        column->addWidget(text(done ? QString("✓ Done") : begun ? QString("Step %1 of %2").arg(l["step"].toInt() + 1).arg(l["steps"].toInt()) : QString("%1 steps, about %2 minutes").arg(l["steps"].toInt()).arg(l["minutes"].toInt()), page, "muted"));
    }
    column->addStretch(1);
    return page;
}

QWidget* LessonPanel::needsPage(const QJsonObject& state) {
    auto* page = new QWidget;
    auto* column = new QVBoxLayout(page);
    column->setContentsMargins(14, 4, 14, 14);
    column->setSpacing(6);
    column->addWidget(text("**Before you start**", page));
    column->addWidget(text("This lesson needs something that is not here yet. It begins by itself once it is.", page, "muted"));
    for (const auto& v : state["needs"].toArray()) {
        const QJsonObject n = v.toObject();
        column->addSpacing(8);
        column->addWidget(text("**" + n["title"].toString() + "**", page));
        column->addWidget(text(n["how"].toString(), page));
        if (const QString button = n["button"].toString(); !button.isEmpty()) {
            auto* b = new QPushButton(button, page);
            b->setProperty("api", n["command"].toString());
            b->setProperty("focusKey", "need:" + n["need"].toString());
            connect(b, &QPushButton::clicked, this, [this, n] { emit formWanted(n["command"].toString(), n["arguments"].toObject()); });
            column->addWidget(b, 0, Qt::AlignLeft);
        }
    }
    column->addStretch(1);
    return page;
}

QWidget* LessonPanel::stepsPage(const QJsonObject& state) {
    auto* page = new QWidget;
    auto* column = new QVBoxLayout(page);
    column->setContentsMargins(14, 0, 14, 14);
    column->setSpacing(2);
    const QJsonArray steps = state["steps"].toArray();
    const QJsonObject now = state["now"].toObject();
    const int at = state["step"].toInt(), shown = now.isEmpty() ? -1 : now["index"].toInt();
    for (int k = 0; k < steps.size(); ++k) {
        const QString name = steps[k].toString(), mark = k < at ? "✓\u2002" : QString("%1\u2002").arg(k + 1);
        if (k != shown) {
            auto* row = new QPushButton(noMnemonic(mark + name), page);
            row->setObjectName("lessonStep");
            row->setProperty("api", "lesson_step");
            row->setProperty("focusKey", QString("step:%1").arg(k));
            row->setAccessibleName(QString("Step %1, %2%3").arg(k + 1).arg(name, k < at ? ", done" : ""));
            row->setToolTip(name);
            row->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
            connect(row, &QPushButton::clicked, this, [this, k] { act("lesson_step", {{"step", k}}); });
            column->addWidget(row);
            continue;
        }
        column->addSpacing(8);
        QLabel* head = text("**" + mark + name + "**", page);
        head->setProperty("role", "step");
        column->addWidget(head);
        column->addSpacing(2);
        column->addWidget(text(now["do"].toString(), page));
        const auto part = [&](const QString& title, const QString& body) {
            column->addSpacing(6);
            column->addWidget(text(title, page, "muted"));
            column->addWidget(text(body, page));
        };
        part("Why", now["why"].toString());
        if (const QString pred = now["predict"].toString(); !pred.isEmpty())
            part("Predict, then test", pred);
        part("Look for", now["look"].toString());
        if (const QString ind = now["industry"].toString(); !ind.isEmpty())
            part("Industry Equivalent (Cadence / Synopsys / Siemens)", ind);
        if (const QString math = now["math"].toString(); !math.isEmpty())
            part("Math & Solver Internals", math);
        if (now.contains("golden")) {
            const QJsonObject g = now["golden"].toObject();
            part("Golden Analytical Model",
                 QString("`%1`  →  expected **%2 %3** (±%4%)")
                     .arg(g["formula"].toString())
                     .arg(g["expected"].toDouble())
                     .arg(g["unit"].toString())
                     .arg(g["tolerance_pct"].toDouble(5.0)));
        }
        if (const QJsonArray hints = now["hints"].toArray(); !hints.isEmpty()) {
            column->addSpacing(6);
            const int shownHints = std::min(hintsShown_, int(hints.size()));
            for (int hi = 0; hi < shownHints; ++hi)
                column->addWidget(text(QString("**Hint %1:** ").arg(hi + 1) + hints[hi].toString(), page));
            if (shownHints < hints.size()) {
                auto* hb = link(QString("Reveal hint (%1/%2)").arg(shownHints + 1).arg(hints.size()), "lesson_step", page, [this] {
                    ++hintsShown_;
                    render();
                });
                column->addWidget(hb, 0, Qt::AlignLeft);
            }
        }
        if (now.contains("quiz")) {
            const QJsonObject q = now["quiz"].toObject();
            column->addSpacing(6);
            column->addWidget(text("Check Your Understanding", page, "muted"));
            column->addWidget(text(q["question"].toString(), page));
            const QJsonArray choices = q["choices"].toArray();
            const int ans = q["answer"].toInt(-1);
            for (int ci = 0; ci < choices.size(); ++ci) {
                QString prefix = (quizPicked_ == ci) ? (ci == ans ? "✓ " : "✗ ") : "• ";
                auto* cb = link(prefix + choices[ci].toString(), "lesson_step", page, [this, ci] {
                    quizPicked_ = ci;
                    render();
                });
                cb->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
                cb->setToolTip(choices[ci].toString());
                column->addWidget(cb);
            }
            if (quizPicked_ >= 0) {
                const bool ok = (quizPicked_ == ans);
                column->addWidget(text((ok ? "**Correct.** " : "**Not quite.** ") + q["explain"].toString(), page, ok ? "muted" : "error"));
            }
        }
        QJsonObject words = now["words"].toObject();
        for (const QString& w : opened_) words.insert(w, lessons_.words().value(w));
        if (!words.isEmpty()) {
            QStringList lines;
            for (auto it = words.begin(); it != words.end(); ++it) lines << "**" + it.key() + "**: " + it.value().toString();
            part(words.size() > 1 ? "New words" : "New word", lines.join("\n"));
        }
        column->addSpacing(8);
        if (k == at) {
            auto* row = new QHBoxLayout;
            row->setSpacing(6);
            auto* show = new QPushButton(pointing_ ? "Hide" : "Show me", page);
            show->setProperty("api", "lesson_point");
            show->setProperty("focusKey", "show");
            show->setToolTip("Outlines the place in the window");
            connect(show, &QPushButton::clicked, this, [this] { act("lesson_point", {{"on", !pointing_}}); });
            auto* run = new QPushButton("Do it for me", page);
            run->setProperty("api", "lesson_do");
            run->setProperty("focusKey", "do");
            run->setToolTip("Runs this step's commands. What you drew in the lesson for this step is drawn anew");
            connect(run, &QPushButton::clicked, this, [this] { act("lesson_do"); });
            row->addWidget(show), row->addWidget(run), row->addStretch(1);
            column->addLayout(row);
            if (pointing_) column->addWidget(text("It is in " + where_ + ".", page, "muted"));
            QLabel* waits = text("Not yet: " + state["not_yet"].toString(), page, "muted");
            waits->setAccessibleName("Not yet");
            column->addWidget(waits);
        } else {
            column->addWidget(link("Back to the step you are on", "lesson_step", page, [this] { act("lesson_step", {{"step", -1}}); }), 0, Qt::AlignLeft);
        }
        column->addSpacing(8);
    }
    column->addSpacing(10);
    if (state["done"].toBool()) {
        column->addWidget(text("**That was the lesson.** Everything you made is in the library `" + state["library"].toString() + "`: go on with it as you like.", page));
        const QJsonArray all = lessons_.list();
        for (int k = 0; k + 1 < all.size(); ++k)
            if (all[k].toObject()["lesson"] == state["lesson"]) {
                const QJsonObject next = all[k + 1].toObject();
                auto* b = link("Next: " + next["title"].toString(), "lesson_start", page, [this, next] { act("lesson_start", {{"lesson", next["lesson"]}}); });
                b->setProperty("focusKey", "next");
                b->setToolTip(next["title"].toString());
                b->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
                column->addSpacing(6);
                column->addWidget(b);
            }
        column->addSpacing(10);
    }
    column->addWidget(link("Start over", "lesson_start", page, [this, state] {
        const QString lib = state["library"].toString();
        if (QMessageBox::question(this, "Start over", "Start the lesson from its first step? What was made in it, the library " + lib + " and its runs, is thrown away. Your other work is not touched.",
                                  QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) == QMessageBox::Yes)
            act("lesson_start", {{"lesson", state["lesson"]}, {"again", true}});
    }), 0, Qt::AlignLeft);
    column->addStretch(1);
    return page;
}

void LessonPanel::render() {
    const QJsonObject state = lessons_.state();
    const bool running = !state["lesson"].isNull();
    const int step = running ? state["now"].toObject()["index"].toInt(-1) : -2, at = running ? state["step"].toInt() : -2;
    if (step != page_ || !running) {
        opened_.clear();
        hintsShown_ = 0;
        quizPicked_ = -1;
    }
    if (pointing_ && (!running || state["done"].toBool() || at != follow_->property("step").toInt())) point(false);
    title_->setText(running ? state["title"].toString() : "Learn");
    const int count = state["steps"].toArray().size();
    progress_->setText(!running ? QString() : state.contains("needs") ? QString("Not begun") : state["done"].toBool() ? QString("Done") : QString("Step %1 of %2").arg(at + 1).arg(count));
    progress_->setVisible(running);
    all_->setVisible(running);
    // The page is made anew: the keyboard goes back to where it was, and the view with it
    QWidget* focus = QApplication::focusWidget();
    const bool had = focus && scroll_->isAncestorOf(focus);
    const QString key = had ? focus->property("focusKey").toString() : QString();
    const int y = step == page_ ? scroll_->verticalScrollBar()->value() : -1;
    QWidget* page = !running ? listPage() : state.contains("needs") ? needsPage(state) : stepsPage(state);
    page->setObjectName("lessonPage");
    scroll_->setWidget(page);
    page_ = step;
    QWidget* again = nullptr;
    QLabel* head = nullptr;
    for (QWidget* w : scroll_->widget()->findChildren<QWidget*>()) {
        if (had && !key.isEmpty() && w->property("focusKey") == key) again = w;
        if (w->property("role") == "step") head = static_cast<QLabel*>(w);
    }
    if (had) (again ? again : static_cast<QWidget*>(scroll_))->setFocus();
    QTimer::singleShot(0, scroll_->widget(), [this, y, head] {  // once it is laid out
        if (y >= 0) scroll_->verticalScrollBar()->setValue(y);
        else if (head) scroll_->verticalScrollBar()->setValue(std::max(0, head->y() - 60));
    });
}

QJsonObject LessonPanel::point(bool on) {
    pointing_ = on;
    if (!on) {
        follow_->stop();
        delete outline_.data();
        where_.clear();
        return {{"on", false}};
    }
    const QJsonArray places = lessons_.places();  // throws when no step is being done
    follow_->setProperty("step", lessons_.state()["step"].toInt());
    lessons_.openStepsView();
    where_ = inWords(places);
    const QJsonValue at = outline();
    follow_->start();
    return {{"on", true}, {"places", places}, {"where", where_}, {"at", at}};
}

QJsonValue LessonPanel::outline() {
    QJsonArray places;
    try {
        places = lessons_.places();
    } catch (const std::exception&) {  // the step was finished
        return QJsonValue::Null;
    }
    QWidget *popup = QApplication::activePopupWidget(), *modal = QApplication::activeModalWidget();
    for (int k = int(places.size()) - 1; k >= 0; --k) {
        const QJsonObject place = places[k].toObject();
        const cmd::Result r = session_.look("ui_locate", place);
        if (!r.ok) continue;
        const QString kind = place["kind"].toString();
        QWidget* over = (kind == "menu_item" || kind == "option") && popup ? popup : kind != "menu" && kind != "rail" && kind != "tab" && modal ? modal : window_;
        const QJsonObject at = r.value.toObject();
        const QRect rect(over->mapFromGlobal(QPoint(at["x"].toInt(), at["y"].toInt())), QSize(at["width"].toInt(), at["height"].toInt()));
        if (!outline_ || outline_->parentWidget() != over) {
            delete outline_.data();
            outline_ = new Outline(over);
        }
        outline_->setGeometry(rect.adjusted(-5, -5, 5, 5).intersected(over->rect()));
        outline_->show();
        outline_->raise();
        QJsonObject out = at;
        out["place"] = place;
        return out;
    }
    if (outline_) outline_->hide();
    return QJsonValue::Null;
}

void LessonPanel::addCommands() {
    const QJsonObject kLesson = cmd::param("string", "a lesson, as lesson_list names it");
    const auto add = [this](const char* name, const char* about, const QJsonObject& params, std::function<QJsonValue(const QJsonObject&)> run, bool reads = true) {
        session_.addCommand({name, about, params, [run = std::move(run)](cmd::Context&, const QJsonObject& a) { return run(a); }, reads});
    };
    add("lesson_show", "Shows the Learn panel beside the work, or hides it.", cmd::object({}, {{"visible", cmd::param("boolean", "shown (default) or not")}}), [this](const QJsonObject& a) {
        const bool on = a["visible"].toBool(true);
        if (!on) point(false);
        if (on) render(), emit shown();
        else emit closed();
        return QJsonValue(on);
    });
    add("lesson_list", "The lessons there are, in order: each one's name, title, what it is about, how long it takes, how far it has gone in this workspace, and what is wrong with its file. They are files (docs/lessons.md): lessons/ beside the "
                       "workspace, your own (OPENVLSI_LESSONS, else ~/OpenVLSI/lessons) and those built in.",
        cmd::object({}), [this](const QJsonObject&) { return QJsonValue(lessons_.list()); });
    add("lesson_start", "Begins a lesson in the Learn panel, or goes on with it where it was left. It works in a library of its own, which it makes; what it needs that is not installed it says first. again starts over: what was made in it is "
                        "thrown away. Returns its state.",
        cmd::object({{"lesson", kLesson}}, {{"again", cmd::param("boolean", "from the first step (default false)")}}), [this](const QJsonObject& a) {
            emit shown();
            lessons_.start(a["lesson"].toString(), a["again"].toBool());
            return QJsonValue(lessons_.state());
        }, false);
    add("lesson_state", "The lesson being done: its steps, the one it is at (from 0), what to do, why and what to look for, what is not done yet, and what it needs that is not installed. lesson is null when there is none.", cmd::object({}),
        [this](const QJsonObject&) { return QJsonValue(lessons_.state()); });
    add("lesson_check", "Looks at the design now, ticks the steps that are done and moves on (the panel does so by itself). Returns the lesson's state.", cmd::object({}), [this](const QJsonObject&) {
        lessons_.look();
        return QJsonValue(lessons_.state());
    });
    add("lesson_do", "Does the current step of the lesson: runs its commands, in the lesson's own library. One that runs in the background is done when it has ended (lesson_check). Returns what the commands returned.", cmd::object({}),
        [this](const QJsonObject&) {
            lessons_.openStepsView();
            return QJsonValue(lessons_.doStep());
        }, false);
    add("lesson_point", "Outlines the place in the window where the current step is done, and follows into the menu or form it opens, until the step is done. Returns the places, them in words, and the rectangle outlined (ui_locate's).",
        cmd::object({}, {{"on", cmd::param("boolean", "false: the outline goes (default true)")}}), [this](const QJsonObject& a) {
            const QJsonObject r = point(a["on"].toBool(true));
            QTimer::singleShot(0, this, &LessonPanel::render);
            return QJsonValue(r);
        });
    add("lesson_step", "Shows a step of the lesson, to read it again; -1 is the one being done.", cmd::object({{"step", cmd::param("integer", "from 0")}}), [this](const QJsonObject& a) {
        lessons_.read(a["step"].toInt());
        return QJsonValue(lessons_.state());
    });
    add("lesson_stop", "Leaves the lesson, for the list of them. What was made in it stays, and lesson_start goes on where it was.", cmd::object({}), [this](const QJsonObject&) {
        point(false);
        lessons_.stop();
        return QJsonValue(true);
    });
    add("lesson_words", "The words the lessons explain, each with what it means.", cmd::object({}), [this](const QJsonObject&) { return QJsonValue(lessons_.words()); });
    add("lesson_file_check", "Everything wrong with a lesson's file, each with its place (steps[2].done[0].read ...). An empty list: it can be used.", cmd::object({{"file", cmd::param("string", "the file: an absolute path")}}),
        [this](const QJsonObject& a) { return QJsonValue(QJsonArray::fromStringList(lessons_.read(a["file"].toString()).problems)); });
    add("lesson_progress_export", "Exports portable Academy lesson progress JSON for the current workspace.", cmd::object({}),
        [this](const QJsonObject&) { return QJsonValue(lessons_.exportProgress()); });
    add("lesson_progress_import", "Imports a previously exported Academy lesson progress JSON snapshot.",
        cmd::object({{"snapshot", cmd::param("object", "Progress snapshot returned by lesson_progress_export")}}),
        [this](const QJsonObject& a) { return QJsonValue(lessons_.importProgress(a["snapshot"].toObject())); }, false);
}

}  // namespace app
