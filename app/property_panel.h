#pragma once
// The Properties panel of the schematic and layout editors: what the selected objects have in common, a row each, changed on all of them at once. The
// editor says what the rows are and turns an edit into its command.
#include <QDockWidget>
#include <QStringList>
#include <QStyledItemDelegate>

#include <functional>
#include <vector>

class QTableWidget;
class QLabel;

namespace app {

// Edits a table's cell as a text, or by a list to choose from; the edit is handed over once the editor is closed, and only when it changed something.
// The cell's own text to edit is in Qt::UserRole (what is shown may say more).
class ValueDelegate : public QStyledItemDelegate {
    Q_OBJECT
public:
    using Choices = std::function<QStringList(int row, int column)>;
    using Edit = std::function<void(int row, int column, const QString& text)>;
    ValueDelegate(QObject* parent, Choices choices, Edit edit) : QStyledItemDelegate(parent), choices_(std::move(choices)), edit_(std::move(edit)) {}
    QWidget* createEditor(QWidget* parent, const QStyleOptionViewItem& option, const QModelIndex& index) const override;
    void setEditorData(QWidget* editor, const QModelIndex& index) const override;
    void setModelData(QWidget* editor, QAbstractItemModel* model, const QModelIndex& index) const override;

private:
    Choices choices_;
    Edit edit_;
};

struct Property {
    QString name, title, value;
    QStringList choices;     // what it can be, when that is a list
    QString about;           // its tooltip
    bool fixed = false;      // shown, not changed
    bool standard = false;   // not set on the object: its cell's own default
    bool mixed = false;      // the objects differ
    QString note = {};       // shown after the value, not part of it
};

// The properties every object has, in the first one's order
std::vector<Property> inCommon(const std::vector<std::vector<Property>>& each);

class PropertyPanel : public QDockWidget {
    Q_OBJECT
public:
    explicit PropertyPanel(QWidget* parent);
    void setProperties(const QString& what, std::vector<Property> rows);
    const std::vector<Property>& properties() const { return rows_; }
    QTableWidget* table() const { return table_; }
    QString what() const;
    void toggle(bool shown);  // and remembered for the next editor that opens
    static bool wanted();

signals:
    void edited(const QString& name, const QString& value);
    void toggled();  // shown or hidden: the editor fills it while it shows

private:
    std::vector<Property> rows_;
    QLabel* what_;
    QTableWidget* table_;
};

}  // namespace app
