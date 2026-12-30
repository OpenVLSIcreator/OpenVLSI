#pragma once
// User Tables (P2 gap F7): save named reusable filtered views over tabular data (columns, sort, filter, row snapshots),
// atomic JSON persistence, CSV export, and compact viewer/editor widget.
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>
#include <QWidget>

class QComboBox;
class QLabel;
class QLineEdit;
class QTableWidget;

namespace app {

struct UserTableDef {
    QString name;
    QStringList columns;
    QList<QStringList> rows;
    QString filterText;
    int sortColumn = -1;
    bool sortDescending = false;

    QJsonObject toJson() const;
    static bool fromJson(const QJsonObject& obj, UserTableDef* out, QString* error = nullptr);
    QString toCsv() const;
};

class UserTablesWidget : public QWidget {
    Q_OBJECT
public:
    explicit UserTablesWidget(QWidget* parent = nullptr);

    bool addOrReplace(const UserTableDef& def, QString* error = nullptr);
    bool selectTable(const QString& name);
    bool removeTable(const QString& name);
    QStringList tableNames() const;
    QString activeCsv() const;
    QJsonObject toJson() const;
    bool fromJson(const QJsonObject& obj, QString* error = nullptr);
    QJsonObject stateJson() const;

    QSize sizeHint() const override { return {820, 460}; }

private:
    void refreshPicker();
    void refreshTable();

    QList<UserTableDef> defs_;
    int activeIdx_ = -1;
    QComboBox* picker_ = nullptr;
    QLineEdit* filterEdit_ = nullptr;
    QTableWidget* table_ = nullptr;
    QLabel* status_ = nullptr;
};

}  // namespace app
