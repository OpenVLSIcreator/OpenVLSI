#include "app/editor_items.h"

#include <QAction>
#include <QClipboard>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMenuBar>
#include <QRegularExpression>

namespace app {

QAction* addItem(QMainWindow* tool, QMenu* menu, const QString& text, const QKeySequence& key, const char* command, int for_, std::function<void()> run) {
    QAction* a = menu->addAction(text, tool, std::move(run));
    a->setShortcut(key);
    a->setShortcutContext(Qt::WindowShortcut);
    a->setShortcutVisibleInContextMenu(true);  // macOS hides them there: this is where they are learned
    a->setProperty("api", command);
    a->setProperty("on", for_);
    return a;
}

QMenu* itemsFor(QMainWindow* tool, int what) {
    auto* menu = new QMenu(tool);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    bool line = false;  // one is due before the next item: another menu's, or past a line of its own menu
    const auto offer = [&](QAction* a) {
        if (line && !menu->isEmpty()) menu->addSeparator();
        line = false;
        menu->addAction(a);
    };
    for (QAction* top : tool->menuBar()->actions()) {
        line = true;
        for (QAction* a : top->menu() ? top->menu()->actions() : QList<QAction*>()) {
            if (a->isSeparator()) line = true;
            else if (a->property("on").toInt() & what) offer(a);
        }
    }
    line = true;
    for (QAction* a : tool->window()->actions())
        if (a->property("rightClick").toBool() && !(what & on::Tool)) offer(a);
    return menu;
}

QJsonArray listed(const QMenu& menu) {
    QJsonArray out;
    for (const QAction* a : menu.actions())
        if (!a->isSeparator()) out.append(QJsonObject{{"text", QString(a->text()).remove('&')}, {"key", a->shortcut().toString()}, {"command", a->property("api").toString()}});
    return out;
}

void toClipboard(const QString& kind, const QJsonObject& content) {
    QGuiApplication::clipboard()->setText(QString::fromUtf8(QJsonDocument(QJsonObject{{"openvlsi", kind}, {"content", content}}).toJson(QJsonDocument::Compact)));
}

QJsonObject fromClipboard(const QString& kind, QString* error) {
    const QJsonObject o = QJsonDocument::fromJson(QGuiApplication::clipboard()->text().toUtf8()).object();
    if (o["openvlsi"].toString() == kind && o["content"].isObject()) return o["content"].toObject();
    *error = o.contains("openvlsi") ? "What was copied is from a " + o["openvlsi"].toString() + ", and this is a " + kind : QString("Nothing copied from a %1 is on the clipboard: select something and copy it first").arg(kind);
    return {};
}

bool named(const QString& name, const QString& pattern) {
    if (pattern.isEmpty()) return true;
    return QRegularExpression(QRegularExpression::wildcardToRegularExpression(pattern, QRegularExpression::NonPathWildcardConversion), QRegularExpression::CaseInsensitiveOption).match(name).hasMatch();
}

bool chosenAfter(const QString& mode, bool before, bool met) {
    if (mode == "add") return before || met;
    if (mode == "remove") return before && !met;
    if (mode == "invert") return met ? !before : before;
    return met;
}

}  // namespace app
