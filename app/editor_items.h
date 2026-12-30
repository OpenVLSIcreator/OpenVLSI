#pragma once
// What the schematic, symbol and layout editors share: one table of menu items, the clipboard, and picking by a name.
//
// An item is written once (addItem): its text, its key, the command that does the same, and what it is for. The menu bar has them all; a right
// click shows those for what is under the pointer; the shortcuts and ui_actions read the same actions.
#include <QJsonObject>
#include <QKeySequence>
#include <QMainWindow>
#include <QMenu>

#include <functional>

namespace app {

namespace on {  // what an item is for, or-ed together
enum : int { Instance = 1, Wire = 2, Label = 4, Pin = 8, Shape = 16, Several = 32, Nothing = 64, Tool = 128 };
constexpr int Object = Instance | Wire | Label | Pin | Shape | Several;
}  // namespace on

// `for_` 0: in the menu bar only
QAction* addItem(QMainWindow* tool, QMenu* menu, const QString& text, const QKeySequence& key, const char* command, int for_, std::function<void()> run);

// The right-click menu on something: the tool's items for it, a line between those of different menus, and the person's own (menu_item_set, menu "Right-click")
QMenu* itemsFor(QMainWindow* tool, int what);
QJsonArray listed(const QMenu& menu);  // [{text, key, command}]

// The clipboard holds objects as text, {"openvlsi": kind, "content": ...}: from one cell, window or workspace to another
void toClipboard(const QString& kind, const QJsonObject& content);
QJsonObject fromClipboard(const QString& kind, QString* error);  // {} and why

// `*` for any text and `?` for any one character, in any case; "" matches everything
bool named(const QString& name, const QString& pattern);

// replace, add, remove or invert: whether something chosen before stays chosen, when the asked for (`met`) or not
bool chosenAfter(const QString& mode, bool before, bool met);

}  // namespace app
