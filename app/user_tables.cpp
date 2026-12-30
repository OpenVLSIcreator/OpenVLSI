#include "app/user_tables.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>

namespace app {
namespace {

QString csvEscape(const QString& s) {
    if (!s.contains(',') && !s.contains('"') && !s.contains('\n')) return s;
    QString out = s;
    out.replace('"', "\"\"");
    return "\"" + out + "\"";
}

}  // namespace

QJsonObject UserTableDef::toJson() const {
    QJsonArray rowArr;
    for (const QStringList& r : rows) rowArr.append(QJsonArray::fromStringList(r));
    return QJsonObject{
        {"name", name}, {"columns", QJsonArray::fromStringList(columns)},
        {"rows", rowArr}, {"filterText", filterText},
        {"sortColumn", sortColumn}, {"sortDescending", sortDescending},
    };
}

bool UserTableDef::fromJson(const QJsonObject& obj, UserTableDef* out, QString* error) {
    if (!out) return false;
    const QString nm = obj.value("name").toString().trimmed();
    if (nm.isEmpty()) {
        if (error) *error = QStringLiteral("User table name cannot be empty.");
        return false;
    }
    UserTableDef d;
    d.name = nm;
    for (const QJsonValue& c : obj.value("columns").toArray()) d.columns.append(c.toString());
    for (const QJsonValue& rv : obj.value("rows").toArray()) {
        QStringList row;
        for (const QJsonValue& cell : rv.toArray()) row.append(cell.toString());
        d.rows.append(row);
    }
    d.filterText = obj.value("filterText").toString();
    d.sortColumn = obj.value("sortColumn").toInt(-1);
    d.sortDescending = obj.value("sortDescending").toBool(false);
    *out = std::move(d);
    return true;
}

QString UserTableDef::toCsv() const {
    QStringList lines;
    QStringList hdr;
    for (const QString& c : columns) hdr.append(csvEscape(c));
    lines.append(hdr.join(','));
    for (const QStringList& r : rows) {
        QStringList cells;
        for (int i = 0; i < columns.size(); ++i) cells.append(csvEscape(i < r.size() ? r[i] : QString()));
        lines.append(cells.join(','));
    }
    return lines.join('\n');
}

UserTablesWidget::UserTablesWidget(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("User tables"));
    auto* root = new QVBoxLayout(this);
    auto* top = new QHBoxLayout();
    picker_ = new QComboBox(this);
    filterEdit_ = new QLineEdit(this);
    filterEdit_->setPlaceholderText("Filter rows...");
    status_ = new QLabel("0 tables", this);
    top->addWidget(new QLabel("Table:", this));
    top->addWidget(picker_);
    top->addWidget(filterEdit_, 1);
    top->addWidget(status_);
    root->addLayout(top);

    table_ = new QTableWidget(0, 0, this);
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    root->addWidget(table_, 1);

    connect(picker_, &QComboBox::currentIndexChanged, this, [this](int idx) { activeIdx_ = idx; refreshTable(); });
    connect(filterEdit_, &QLineEdit::textChanged, this, [this] { refreshTable(); });
}

bool UserTablesWidget::addOrReplace(const UserTableDef& def, QString* error) {
    if (def.name.trimmed().isEmpty()) {
        if (error) *error = QStringLiteral("User table name cannot be empty.");
        return false;
    }
    for (int i = 0; i < defs_.size(); ++i) {
        if (defs_[i].name == def.name) {
            defs_[i] = def;
            activeIdx_ = i;
            refreshPicker();
            return true;
        }
    }
    defs_.append(def);
    activeIdx_ = defs_.size() - 1;
    refreshPicker();
    return true;
}

bool UserTablesWidget::selectTable(const QString& name) {
    for (int i = 0; i < defs_.size(); ++i) {
        if (defs_[i].name == name) { activeIdx_ = i; picker_->setCurrentIndex(i); refreshTable(); return true; }
    }
    return false;
}

bool UserTablesWidget::removeTable(const QString& name) {
    for (int i = 0; i < defs_.size(); ++i) {
        if (defs_[i].name == name) {
            defs_.removeAt(i);
            activeIdx_ = defs_.isEmpty() ? -1 : std::min(activeIdx_, static_cast<int>(defs_.size()) - 1);
            refreshPicker();
            return true;
        }
    }
    return false;
}

QStringList UserTablesWidget::tableNames() const {
    QStringList out;
    for (const UserTableDef& d : defs_) out.append(d.name);
    return out;
}

QString UserTablesWidget::activeCsv() const {
    return (activeIdx_ >= 0 && activeIdx_ < defs_.size()) ? defs_[activeIdx_].toCsv() : QString();
}

QJsonObject UserTablesWidget::toJson() const {
    QJsonArray arr;
    for (const UserTableDef& d : defs_) arr.append(d.toJson());
    return QJsonObject{{"schemaVersion", 1}, {"tables", arr}};
}

bool UserTablesWidget::fromJson(const QJsonObject& obj, QString* error) {
    if (obj.value("schemaVersion").toInt(-1) != 1) {
        if (error) *error = QStringLiteral("Unsupported user tables schemaVersion.");
        return false;
    }
    QList<UserTableDef> tmp;
    for (const QJsonValue& v : obj.value("tables").toArray()) {
        UserTableDef d;
        if (!UserTableDef::fromJson(v.toObject(), &d, error)) return false;
        tmp.append(std::move(d));
    }
    defs_ = std::move(tmp);
    activeIdx_ = defs_.isEmpty() ? -1 : 0;
    refreshPicker();
    return true;
}

void UserTablesWidget::refreshPicker() {
    picker_->blockSignals(true);
    picker_->clear();
    for (const UserTableDef& d : defs_) picker_->addItem(d.name);
    if (activeIdx_ >= 0) picker_->setCurrentIndex(activeIdx_);
    picker_->blockSignals(false);
    refreshTable();
}

void UserTablesWidget::refreshTable() {
    table_->clear();
    if (activeIdx_ < 0 || activeIdx_ >= defs_.size()) {
        table_->setRowCount(0); table_->setColumnCount(0);
        status_->setText("0 tables");
        return;
    }
    const UserTableDef& d = defs_[activeIdx_];
    const QString f = filterEdit_->text().trimmed().toLower();
    QList<QStringList> vis;
    for (const QStringList& r : d.rows) {
        if (!f.isEmpty() && !r.join(' ').toLower().contains(f)) continue;
        vis.append(r);
    }
    table_->setColumnCount(d.columns.size());
    table_->setHorizontalHeaderLabels(d.columns);
    table_->setRowCount(vis.size());
    for (int i = 0; i < vis.size(); ++i) {
        for (int c = 0; c < d.columns.size(); ++c) {
            table_->setItem(i, c, new QTableWidgetItem(c < vis[i].size() ? vis[i][c] : QString()));
        }
    }
    status_->setText(QStringLiteral("%1 row(s) shown / %2").arg(vis.size()).arg(d.rows.size()));
}

QJsonObject UserTablesWidget::stateJson() const {
    return QJsonObject{{"tableCount", defs_.size()}, {"active", activeIdx_ >= 0 ? defs_[activeIdx_].name : QString()},
                       {"visibleRows", table_->rowCount()}};
}

}  // namespace app
