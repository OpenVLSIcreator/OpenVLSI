#pragma once
// The process kit editor: a kit's kit.json as tables and forms. Its parts on the left, the one chosen on the right (a table's rows, or a part's fields with
// what each is), what is wrong with the kit below, each problem a click from where it is. All of it is made from kits/fields.json: a field added there is here.
// Every change is a kit_set, whoever makes it, and is undone here; what comes from the kit this one extends is dim until it is changed.
#include "app/session.h"

#include <QJsonObject>
#include <QMainWindow>
#include <QStringList>

#include <vector>

class QAction;
class QLabel;
class QTableWidget;
class QTableWidgetItem;
class QTreeWidget;
class QTreeWidgetItem;

namespace kit { struct Field; struct Part; }

namespace app {

class KitView : public QMainWindow {
    Q_OBJECT
public:
    KitView(Session& session, const QString& kit, QWidget* parent = nullptr);
    QString kit() const { return kit_; }
    QStringList part() const { return part_; }          // {"layout", "metals"}; a device: {"devices", "cells", "nmos"}
    bool showPart(const QStringList& part);             // false: the kit can have no such part
    bool edit(int row, int column, const QString& text);  // a cell of the table as typed; false says why in message()
    bool addRow(const QString& name);
    bool takeRow(int row);
    bool moveRow(int row, int by);
    bool clear(int row, int column);                    // the kit's own value goes; one it inherits comes back
    bool undo(), redo();
    bool editable() const { return where_ != "built in"; }
    QString message() const;
    QString state() const;                              // sound, or how many problems; and whose it is
    QTableWidget* table() const { return table_; }
    QTreeWidget* problems() const { return problems_; }
    void refresh();
    QJsonObject shown() const;                          // for kit_view: the part, its fields and rows, the problems
    QStringList choices(int row, int column) const;     // what a cell can hold; empty: anything

private:
    struct Place { QStringList part; QString row, field; };
    const ::kit::Field* fieldAt(int row, int column) const;
    bool isForm() const;
    int newRow() const;                                 // the last one, which adds; -1: there is none
    QString rowName(int row) const;                     // a table's row: what it is known by, or its number
    bool set(const QStringList& path, const QJsonValue& value);
    bool swap(std::vector<QJsonObject>& from, std::vector<QJsonObject>& to);
    bool say(const QString& what, bool bad = true);     // returns !bad
    Place placeOf(const QString& problem) const;
    void go(const QString& problem);
    void listParts();
    void fill();
    void form(const char* command, const QJsonObject& prefill);
    void enable();

    Session& session_;
    QString kit_, where_, from_;                        // from_: the kit it extends
    QStringList part_;
    QJsonObject json_, own_, check_;
    std::vector<QJsonObject> undo_, redo_;              // the kit's own file, before each change
    bool changing_ = false, adds_ = false;
    QLabel *title_, *state_, *partTitle_, *partAbout_, *message_;
    QTreeWidget *parts_, *problems_;
    QTableWidget* table_;
    QAction *add_, *take_, *up_, *down_, *clear_, *color_, *undoAction_, *redoAction_;
};

}  // namespace app
