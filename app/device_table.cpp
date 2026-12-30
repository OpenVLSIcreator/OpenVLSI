#include "app/device_table.h"

#include "app/session.h"
#include "app/theme.h"
#include "sim/calc.h"

#include <QFileDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QLineEdit>
#include <QPushButton>
#include <QStyledItemDelegate>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <set>

namespace app {

namespace {

constexpr int kEditable = Qt::UserRole, kValue = Qt::UserRole + 1;

class Row : public QTreeWidgetItem {
public:
    using QTreeWidgetItem::QTreeWidgetItem;
    bool operator<(const QTreeWidgetItem& other) const override {  // 900n before 1u
        const int c = !parent() ? 0 : treeWidget() ? treeWidget()->sortColumn() : 0;  // the groups stay by their name
        try {
            return sim::siNumber(text(c).toStdString()) < sim::siNumber(other.text(c).toStdString());
        } catch (const std::exception&) {
            return text(c).localeAwareCompare(other.text(c)) < 0;
        }
    }
};

class Cells : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    QWidget* createEditor(QWidget* parent, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        if (!index.data(Qt::DisplayRole).isValid() || !index.sibling(index.row(), index.column()).data(kEditable).toBool()) return nullptr;
        QWidget* w = QStyledItemDelegate::createEditor(parent, option, index);
        w->setAccessibleName("Value");
        return w;
    }
};

}  // namespace

DeviceTable::DeviceTable(Session& session, const QString& lib, const QString& cell, const QString& view, QWidget* parent)
    : QDockWidget("Devices", parent), session_(session), lib_(lib), cell_(cell), view_(view) {
    setFeatures(QDockWidget::DockWidgetClosable);
    auto* body = new QWidget(this);
    auto* box = new QVBoxLayout(body);
    box->setContentsMargins(0, 0, 0, 0);
    auto* top = new QHBoxLayout;
    top->setContentsMargins(8, 4, 8, 0);
    filter_ = new QLineEdit(body);
    filter_->setPlaceholderText("Filter rows by any text");
    filter_->setAccessibleName("Filter devices");
    filter_->setClearButtonEnabled(true);
    auto* down = new QPushButton("Copy Down", body);
    down->setToolTip("The first selected row's value, in the column last clicked, to the other selected rows");
    down->setProperty("api", "editor_copy_down");
    auto* out = new QPushButton("Write CSV…", body);
    out->setProperty("api", "device_table_csv");
    top->addWidget(filter_, 1);
    top->addWidget(down);
    top->addWidget(out);
    tree_ = new QTreeWidget(body);
    tree_->setAccessibleName("Devices");
    tree_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    tree_->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed);
    tree_->setItemDelegate(new Cells(tree_));
    tree_->setSortingEnabled(true);
    tree_->sortByColumn(0, Qt::AscendingOrder);
    box->addLayout(top);
    box->addWidget(tree_, 1);
    body->setMinimumHeight(180);
    setWidget(body);
    connect(filter_, &QLineEdit::textChanged, this, &DeviceTable::setFilter);
    connect(tree_, &QTreeWidget::itemSelectionChanged, this, [this] { if (!filling_) emit chosen(selected()); });
    connect(tree_, &QTreeWidget::itemChanged, this, &DeviceTable::edited);
    connect(down, &QPushButton::clicked, this, [this] {
        const int c = tree_->currentColumn();
        const QString why = c < 1 || c > names_.size() ? QString("Copy Down: click the value to copy first") : copyDown(names_[c - 1], selected());
        emit said(why.isEmpty() ? "Copied down" : "✗ " + why);
    });
    connect(out, &QPushButton::clicked, this, [this] {
        const QString path = QFileDialog::getSaveFileName(this, "Write CSV", cell_ + "_devices.csv", "CSV (*.csv)");
        if (path.isEmpty()) return;
        const QString why = writeCsv(path);
        emit said(why.isEmpty() ? "Written to " + path : "✗ " + why);
    });
}

void DeviceTable::refresh() {
    const cmd::Result r = session_.call("device_table", {{"library", lib_}, {"cell", cell_}, {"view", view_}});
    if (!r.ok) return emit said("✗ " + r.error);
    const QStringList was = selected();
    const QString current = tree_->currentColumn() >= 1 && tree_->currentColumn() <= names_.size() ? names_[tree_->currentColumn() - 1] : QString();
    const int sorted = tree_->sortColumn();
    const Qt::SortOrder order = tree_->header()->sortIndicatorOrder();
    filling_ = true;
    tree_->setSortingEnabled(false);
    tree_->clear();
    names_.clear();
    QStringList titles{"Instance"};
    const QJsonObject table = r.value.toObject();
    for (const auto& v : table["columns"].toArray()) {
        const QJsonObject c = v.toObject();
        names_ << c["name"].toString();
        titles << c["title"].toString() + (c["unit"].toString().isEmpty() ? QString() : " (" + c["unit"].toString() + ")");
    }
    tree_->setColumnCount(titles.size());
    tree_->setHeaderLabels(titles);
    for (const auto& g : table["groups"].toArray()) {
        auto* group = new Row(tree_, {g.toObject()["title"].toString() + " (" + g.toObject()["device"].toString().section('/', 1) + ")"});
        group->setFlags(Qt::ItemIsEnabled);
        for (const auto& v : g.toObject()["rows"].toArray()) {
            const QJsonObject row = v.toObject(), values = row["values"].toObject();
            auto* item = new Row(group, {row["instance"].toString()});
            item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsEditable);
            for (int k = 0; k < names_.size(); ++k) {
                if (!values.contains(names_[k])) continue;
                const QJsonObject one = values[names_[k]].toObject();
                item->setText(k + 1, one["value"].toString());
                item->setData(k + 1, kValue, one["value"].toString());
                item->setData(k + 1, kEditable, !one["fixed"].toBool());
                if (one["standard"].toBool()) item->setForeground(k + 1, Theme::current().muted);
            }
        }
        group->setExpanded(true);
        group->setFirstColumnSpanned(true);
    }
    tree_->setSortingEnabled(true);
    tree_->sortByColumn(sorted < titles.size() ? sorted : 0, order);
    for (int c = 0; c < titles.size(); ++c) tree_->resizeColumnToContents(c);
    filling_ = false;
    select(was);
    setColumn(current);
    setFilter(filter_->text());
}

std::vector<QTreeWidgetItem*> DeviceTable::rows() const {
    std::vector<QTreeWidgetItem*> out;
    for (int g = 0; g < tree_->topLevelItemCount(); ++g)
        for (int k = 0; k < tree_->topLevelItem(g)->childCount(); ++k) out.push_back(tree_->topLevelItem(g)->child(k));
    return out;
}

QStringList DeviceTable::selected() const {
    QStringList out;
    for (auto* i : rows()) if (i->isSelected()) out << i->text(0);
    return out;
}

QStringList DeviceTable::shown() const {
    QStringList out;
    for (auto* i : rows()) if (!i->isHidden()) out << i->text(0);
    return out;
}

void DeviceTable::select(const QStringList& instances) {
    if (instances == selected()) return;
    const bool was = filling_;
    filling_ = true;
    for (auto* i : rows()) {
        i->setSelected(instances.contains(i->text(0)));
        if (!instances.isEmpty() && i->text(0) == instances.first()) tree_->scrollToItem(i);
    }
    filling_ = was;
}

void DeviceTable::setFilter(const QString& text) {
    if (filter_->text() != text) return filter_->setText(text);  // which comes back here
    for (int g = 0; g < tree_->topLevelItemCount(); ++g) {
        QTreeWidgetItem* group = tree_->topLevelItem(g);
        bool any = false;
        for (int k = 0; k < group->childCount(); ++k) {
            QTreeWidgetItem* row = group->child(k);
            QString all = group->text(0);
            for (int c = 0; c < tree_->columnCount(); ++c) all += " " + row->text(c);
            row->setHidden(!all.contains(text, Qt::CaseInsensitive));
            any = any || !row->isHidden();
        }
        group->setHidden(!any);
    }
}

int DeviceTable::columnOf(const QString& name) const { return name == "instance" || name.isEmpty() ? 0 : names_.indexOf(name) + 1; }

void DeviceTable::sortBy(const QString& column, bool descending) { tree_->sortByColumn(columnOf(column), descending ? Qt::DescendingOrder : Qt::AscendingOrder); }

void DeviceTable::setColumn(const QString& column) {
    const int c = columnOf(column);
    if (c < 1) return;
    for (auto* i : rows())
        if (i->isSelected()) return void(tree_->setCurrentItem(i, c, QItemSelectionModel::NoUpdate));
}

QString DeviceTable::set(const QStringList& instances, const QString& param, const QString& value) {
    QJsonArray changes;
    for (const QString& n : instances) changes.append(QJsonObject{{"instance", n}, {"params", QJsonObject{{param, value}}}});
    const cmd::Result r = session_.call("instances_set_params", {{"library", lib_}, {"cell", cell_}, {"view", view_}, {"changes", changes}});
    return r.ok ? QString() : r.error;
}

QString DeviceTable::copyDown(const QString& column, QStringList instances) {
    const int c = names_.indexOf(column) + 1;
    if (!c) return "there is no column " + column;
    QString value;
    QStringList to;
    for (auto* i : rows()) {  // in the order shown, those that have the parameter
        if (!instances.contains(i->text(0)) || !i->data(c, kEditable).toBool()) continue;
        if (to.isEmpty() && value.isNull()) value = i->data(c, kValue).toString();
        else to << i->text(0);
    }
    if (to.isEmpty()) return "select two rows or more that have " + column;
    return set(to, column, value);
}

QString DeviceTable::writeCsv(const QString& path) {
    const cmd::Result r = session_.call("device_table_csv", {{"library", lib_}, {"cell", cell_}, {"view", view_}, {"path", path}, {"instances", QJsonArray::fromStringList(shown())}});
    return r.ok ? QString() : r.error;
}

void DeviceTable::edited(QTreeWidgetItem* item, int column) {
    if (filling_ || column < 1 || column > names_.size()) return;
    const QString text = item->text(column).trimmed();
    if (text == item->data(column, kValue).toString()) return;
    // once the editor is closed: what the command changes reads the table again
    QTimer::singleShot(0, this, [this, name = item->text(0), param = names_[column - 1], text] {
        const QString why = set({name}, param, text);
        refresh();  // a refused value goes back to what it was
        emit said(why.isEmpty() ? name + ": " + param + " = " + text : "✗ " + why);
    });
}

}  // namespace app
