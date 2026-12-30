#pragma once
// The table of all of a schematic's devices: a row an instance, a column a parameter, grouped by device (device_table). A cell is edited in place, a
// value copied down the selected rows, the whole written as CSV: each through its command, so the limits and undo are the commands'.
#include <QDockWidget>
#include <QStringList>

class QLineEdit;
class QTreeWidget;
class QTreeWidgetItem;

namespace app {

class Session;

class DeviceTable : public QDockWidget {
    Q_OBJECT
public:
    DeviceTable(Session& session, const QString& lib, const QString& cell, const QString& view, QWidget* parent);
    void refresh();                                  // read again, keeping the selection, filter and order
    void select(const QStringList& instances);      // those rows, as the drawing has them
    QStringList selected() const;                    // in the order shown
    QStringList shown() const;                       // the rows the filter leaves, in the order shown
    QStringList columns() const { return names_; }   // the parameters
    void setFilter(const QString& text);
    void sortBy(const QString& column, bool descending);  // "" or "instance": by name
    void setColumn(const QString& column);           // where Copy Down and typing act
    QString copyDown(const QString& column, QStringList instances);  // "" or why not: the first one's value to the others, one undo step
    QString writeCsv(const QString& path);           // "" or why not: the rows shown
    QTreeWidget* tree() const { return tree_; }

signals:
    void chosen(const QStringList& instances);  // rows selected by hand
    void said(const QString& what);             // for the editor's status line

private:
    void edited(QTreeWidgetItem* item, int column);
    QString set(const QStringList& instances, const QString& param, const QString& value);
    int columnOf(const QString& name) const;
    std::vector<QTreeWidgetItem*> rows() const;  // every instance's, in the order shown

    Session& session_;
    QString lib_, cell_, view_;
    QStringList names_;
    QLineEdit* filter_;
    QTreeWidget* tree_;
    bool filling_ = false;
};

}  // namespace app
