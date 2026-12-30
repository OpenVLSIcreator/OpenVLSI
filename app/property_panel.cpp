#include "app/property_panel.h"

#include "app/theme.h"

#include <QComboBox>
#include <QCompleter>
#include <QGuiApplication>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QSettings>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>

namespace app {

namespace {
// once the mouse button that opened the editor is up: its release over an open list closes the list again
void openList(QComboBox* box) {
    QTimer::singleShot(QGuiApplication::mouseButtons() ? 10 : 0, box, [box] {
        if (QGuiApplication::mouseButtons()) openList(box);
        else box->showPopup();
    });
}
}  // namespace

QWidget* ValueDelegate::createEditor(QWidget* parent, const QStyleOptionViewItem&, const QModelIndex& i) const {
    const QStringList list = choices_(i.row(), i.column());
    QWidget* w;
    if (list.isEmpty()) {
        w = new QLineEdit(parent);
    } else {
        auto* box = new QComboBox(parent);
        box->setEditable(true);
        box->addItems(list);
        box->completer()->setCompletionMode(QCompleter::PopupCompletion);
        box->completer()->setFilterMode(Qt::MatchContains);
        connect(box, &QComboBox::activated, this, [this, box] {
            emit const_cast<ValueDelegate*>(this)->commitData(box);
            emit const_cast<ValueDelegate*>(this)->closeEditor(box);
        });
        openList(box);
        w = box;
    }
    w->setAccessibleName("Value");
    return w;
}

void ValueDelegate::setEditorData(QWidget* w, const QModelIndex& i) const {
    const QString now = i.data(Qt::UserRole).toString();
    if (auto* box = qobject_cast<QComboBox*>(w)) box->setCurrentText(now);
    else static_cast<QLineEdit*>(w)->setText(now);
}

void ValueDelegate::setModelData(QWidget* w, QAbstractItemModel*, const QModelIndex& i) const {
    const auto* box = qobject_cast<QComboBox*>(w);
    const QString text = box ? box->currentText() : static_cast<QLineEdit*>(w)->text();
    if (text == i.data(Qt::UserRole).toString()) return;
    QTimer::singleShot(0, this, [this, row = i.row(), column = i.column(), text] { edit_(row, column, text); });
}

std::vector<Property> inCommon(const std::vector<std::vector<Property>>& each) {
    std::vector<Property> out;
    if (each.empty()) return out;
    for (Property p : each[0]) {
        bool all = true;
        for (size_t k = 1; k < each.size() && all; ++k) {
            const auto it = std::find_if(each[k].begin(), each[k].end(), [&](const Property& q) { return q.name == p.name; });
            all = it != each[k].end();
            if (!all) break;
            p.mixed = p.mixed || it->value != p.value;
            p.standard = p.standard && it->standard;
            p.fixed = p.fixed || it->fixed;
        }
        if (!all) continue;
        if (p.mixed) p.value.clear();
        out.push_back(p);
    }
    return out;
}

PropertyPanel::PropertyPanel(QWidget* parent) : QDockWidget("Properties", parent) {
    setFeatures(QDockWidget::DockWidgetClosable);
    auto* body = new QWidget(this);
    auto* box = new QVBoxLayout(body);
    box->setContentsMargins(0, 0, 0, 0);
    box->setSpacing(0);
    what_ = new QLabel(body);
    what_->setMargin(8);
    what_->setWordWrap(true);
    table_ = new QTableWidget(0, 2, body);
    table_->setAccessibleName("Properties");
    table_->setHorizontalHeaderLabels({"Property", "Value"});
    table_->horizontalHeader()->setStretchLastSection(true);
    table_->verticalHeader()->hide();
    table_->setShowGrid(false);
    table_->setSelectionMode(QAbstractItemView::SingleSelection);
    table_->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed | QAbstractItemView::SelectedClicked);
    table_->setItemDelegate(new ValueDelegate(
        table_, [this](int row, int) { return row < (int)rows_.size() ? rows_[row].choices : QStringList(); },
        [this](int row, int, const QString& text) { if (row < (int)rows_.size()) emit edited(rows_[row].name, text); }));
    box->addWidget(what_);
    box->addWidget(table_, 1);
    body->setMinimumWidth(230);
    setWidget(body);
}

QString PropertyPanel::what() const { return what_->text(); }

void PropertyPanel::setProperties(const QString& what, std::vector<Property> rows) {
    const QString current = table_->currentRow() >= 0 && table_->currentRow() < (int)rows_.size() ? rows_[table_->currentRow()].name : QString();
    rows_ = std::move(rows);
    what_->setText(what);
    table_->setVisible(!rows_.empty());
    table_->setRowCount((int)rows_.size());
    for (int r = 0; r < (int)rows_.size(); ++r) {
        const Property& p = rows_[r];
        auto* title = new QTableWidgetItem(p.title);
        title->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
        title->setToolTip(p.about);
        auto* value = new QTableWidgetItem(p.mixed ? QString("(several)") : p.value + p.note);
        value->setData(Qt::UserRole, p.value);
        value->setToolTip(p.fixed ? p.about : p.standard ? "The cell's default: a value set here is this object's own" : p.about);
        value->setFlags(p.fixed ? Qt::ItemIsEnabled | Qt::ItemIsSelectable : Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsEditable);
        if (p.fixed || p.standard || p.mixed) value->setForeground(Theme::current().muted);
        table_->setItem(r, 0, title);
        table_->setItem(r, 1, value);
        if (p.name == current) table_->setCurrentCell(r, 1);
    }
    table_->resizeColumnToContents(0);
}

void PropertyPanel::toggle(bool shown) {
    setVisible(shown);
    QSettings().setValue("editors/properties", shown);
    emit toggled();
}

bool PropertyPanel::wanted() { return QSettings().value("editors/properties", false).toBool(); }

}  // namespace app
