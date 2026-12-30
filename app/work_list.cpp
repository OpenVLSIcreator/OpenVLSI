#include "app/work_list.h"

#include "app/empty_hint.h"
#include "app/session.h"
#include "cmd/registry.h"

#include <QFile>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSaveFile>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <exception>
#include <set>
#include <stdexcept>

namespace app {

namespace {

constexpr int kViewRole = Qt::UserRole;
constexpr int kKindRole = Qt::UserRole + 1;
constexpr int kIdRole = Qt::UserRole + 2;
constexpr int kVersion = 1;

[[noreturn]] void refuse(const QString& why) { throw std::runtime_error(why.toStdString()); }

void setErr(QString* out, const QString& msg) {
    if (out) *out = msg;
}

QString formatValue(const QJsonValue& v) {
    if (v.isString()) return v.toString();
    if (v.isBool()) return v.toBool() ? "true" : "false";
    if (v.isDouble()) return QString::number(v.toDouble());
    if (v.isNull()) return "null";
    if (v.isObject()) return QString::fromUtf8(QJsonDocument(v.toObject()).toJson(QJsonDocument::Compact));
    if (v.isArray()) return QString::fromUtf8(QJsonDocument(v.toArray()).toJson(QJsonDocument::Compact));
    return {};
}

QString detailOf(const WorkItem& item) {
    const QJsonValue explicitDetail = item.meta.value("detail");
    if (explicitDetail.isString() && !explicitDetail.toString().isEmpty()) return explicitDetail.toString();
    QStringList parts;
    QStringList keys = item.meta.keys();
    keys.sort();
    for (const QString& k : keys) parts << (k + "=" + formatValue(item.meta.value(k)));
    return parts.join(", ");
}

bool matchesFilter(const WorkItem& item, const QString& filter) {
    if (filter.isEmpty()) return true;
    return item.viewKey.contains(filter, Qt::CaseInsensitive) || item.kind.contains(filter, Qt::CaseInsensitive) ||
           item.id.contains(filter, Qt::CaseInsensitive) || item.label.contains(filter, Qt::CaseInsensitive) ||
           detailOf(item).contains(filter, Qt::CaseInsensitive);
}

bool parseKeyObject(const QJsonObject& obj, SelectionBus::Key* out, QString* error) {
    for (auto it = obj.begin(); it != obj.end(); ++it) {
        if (it.key() != "viewKey" && it.key() != "kind" && it.key() != "id") {
            setErr(error, "Unknown field '" + it.key() + "' in work item key (expected viewKey, kind, and id).");
            return false;
        }
    }
    const auto needText = [&](const char* field, QString* dst) {
        if (!obj.contains(field)) {
            setErr(error, QString("Work item key is missing '%1'.").arg(field));
            return false;
        }
        const QJsonValue v = obj.value(field);
        if (!v.isString() || v.toString().trimmed().isEmpty()) {
            setErr(error, QString("Work item key field '%1' must be a non-empty string.").arg(field));
            return false;
        }
        *dst = v.toString();
        return true;
    };
    QString viewKey, kind, id;
    if (!needText("viewKey", &viewKey) || !needText("kind", &kind) || !needText("id", &id)) return false;
    if (out) *out = {viewKey, kind, id};
    return true;
}

QJsonArray itemsToJsonArray(const QList<WorkItem>& items) {
    QJsonArray out;
    for (const WorkItem& item : items) out.append(item.toJson());
    return out;
}

QJsonArray stringsToJsonArray(const QStringList& values) {
    QJsonArray out;
    for (const QString& s : values) out.append(s);
    return out;
}

QJsonObject itemSchema() {
    return cmd::object(
        {{"viewKey", cmd::param("string", "view key, such as library/cell/view")},
         {"kind", cmd::param("string", "object kind, such as instance, wire, label, pin, shape, or net")},
         {"id", cmd::param("string", "stable object identifier within the view and kind")}},
        {{"label", cmd::param("string", "optional display label")},
         {"meta", cmd::param("object", "optional metadata object")}});
}

QJsonObject keySchema() {
    return cmd::object(
        {{"viewKey", cmd::param("string", "view key")},
         {"kind", cmd::param("string", "object kind")},
         {"id", cmd::param("string", "object identifier")}});
}

QList<WorkItem> resolveKeys(const SelectionBus& bus, const QJsonArray& arr, const char* what) {
    QList<WorkItem> out;
    std::set<SelectionBus::Key> seen;
    for (int i = 0; i < arr.size(); ++i) {
        if (!arr.at(i).isObject()) refuse(QString("%1[%2]: expected an object with viewKey, kind, and id.").arg(what).arg(i));
        SelectionBus::Key key;
        QString err;
        if (!parseKeyObject(arr.at(i).toObject(), &key, &err)) refuse(QString("%1[%2]: %3").arg(what).arg(i).arg(err));
        const auto& [vk, kind, id] = key;
        const WorkItem* found = bus.find(vk, kind, id);
        if (!found) refuse(QString("%1[%2]: no work list item for (%3, %4, %5).").arg(what).arg(i).arg(vk, kind, id));
        if (seen.insert(key).second) out.append(*found);
    }
    return out;
}

}  // namespace

// ---- WorkItem

QJsonObject WorkItem::toJson() const {
    QJsonObject obj{{"viewKey", viewKey}, {"kind", kind}, {"id", id}};
    if (!label.isEmpty()) obj.insert("label", label);
    if (!meta.isEmpty()) obj.insert("meta", meta);
    return obj;
}

bool WorkItem::fromJson(const QJsonObject& obj, WorkItem* out, QString* error) {
    setErr(error, {});
    for (auto it = obj.begin(); it != obj.end(); ++it) {
        const QString& k = it.key();
        if (k != "viewKey" && k != "kind" && k != "id" && k != "label" && k != "meta") {
            setErr(error, "Unknown field '" + k + "' in work item (allowed: viewKey, kind, id, label, meta).");
            return false;
        }
    }
    WorkItem parsed;
    const auto readRequired = [&](const char* field, QString* dst) {
        if (!obj.contains(field)) {
            setErr(error, QString("Work item is missing required field '%1'.").arg(field));
            return false;
        }
        const QJsonValue v = obj.value(field);
        if (!v.isString() || v.toString().trimmed().isEmpty()) {
            setErr(error, QString("Work item field '%1' must be a non-empty string.").arg(field));
            return false;
        }
        *dst = v.toString();
        return true;
    };
    if (!readRequired("viewKey", &parsed.viewKey) || !readRequired("kind", &parsed.kind) || !readRequired("id", &parsed.id)) return false;
    if (obj.contains("label")) {
        const QJsonValue v = obj.value("label");
        if (!v.isString()) {
            setErr(error, "Work item field 'label' must be a string.");
            return false;
        }
        parsed.label = v.toString();
    }
    if (obj.contains("meta")) {
        const QJsonValue v = obj.value("meta");
        if (!v.isObject()) {
            setErr(error, "Work item field 'meta' must be an object.");
            return false;
        }
        parsed.meta = v.toObject();
    }
    if (out) *out = std::move(parsed);
    return true;
}

// ---- SelectionBus

SelectionBus::SelectionBus(QObject* parent) : QObject(parent) {}

bool SelectionBus::validateItem(const WorkItem& item, QString* error) {
    if (item.viewKey.trimmed().isEmpty()) {
        setErr(error, "Work item is missing viewKey (expected a view identifier such as library/cell/view).");
        return false;
    }
    if (item.kind.trimmed().isEmpty()) {
        setErr(error, "Work item is missing kind (expected an object kind such as instance, wire, pin, or shape).");
        return false;
    }
    if (item.id.trimmed().isEmpty()) {
        setErr(error, "Work item is missing id (expected a non-empty object identifier).");
        return false;
    }
    return true;
}

bool SelectionBus::add(const WorkItem& item, QString* error) {
    setErr(error, {});
    if (!validateItem(item, error)) return false;
    if (indexOf(item.viewKey, item.kind, item.id) >= 0) return false;
    items_.append(item);
    emit changed();
    return true;
}

bool SelectionBus::addMany(const QList<WorkItem>& items, int* added, QString* error) {
    setErr(error, {});
    if (added) *added = 0;
    for (int i = 0; i < items.size(); ++i) {
        QString err;
        if (!validateItem(items.at(i), &err)) {
            setErr(error, QString("Item %1: %2").arg(i).arg(err));
            return false;
        }
    }
    int countAdded = 0;
    std::set<Key> seen;
    for (const WorkItem& existing : items_) seen.insert(existing.key());
    for (const WorkItem& item : items) {
        if (!seen.insert(item.key()).second) continue;
        items_.append(item);
        ++countAdded;
    }
    if (added) *added = countAdded;
    if (countAdded > 0) emit changed();
    return true;
}

bool SelectionBus::remove(const Key& key) {
    const auto& [viewKey, kind, id] = key;
    return remove(viewKey, kind, id);
}

bool SelectionBus::remove(const QString& viewKey, const QString& kind, const QString& id) {
    const int idx = indexOf(viewKey, kind, id);
    if (idx < 0) return false;
    items_.removeAt(idx);
    emit changed();
    return true;
}

int SelectionBus::removeAt(const QList<int>& rows) {
    std::set<int, std::greater<int>> unique;
    for (int r : rows) {
        if (r >= 0 && r < (int)items_.size()) unique.insert(r);
    }
    if (unique.empty()) return 0;
    for (int r : unique) items_.removeAt(r);
    emit changed();
    return (int)unique.size();
}

void SelectionBus::clear() {
    if (items_.isEmpty()) return;
    items_.clear();
    emit changed();
}

bool SelectionBus::replaceAll(const QList<WorkItem>& items, QString* error) {
    setErr(error, {});
    QList<WorkItem> next;
    std::set<Key> seen;
    for (int i = 0; i < items.size(); ++i) {
        QString err;
        if (!validateItem(items.at(i), &err)) {
            setErr(error, QString("Item %1: %2").arg(i).arg(err));
            return false;
        }
        if (!seen.insert(items.at(i).key()).second) continue;
        next.append(items.at(i));
    }
    if (next == items_) return true;
    items_ = std::move(next);
    emit changed();
    return true;
}

int SelectionBus::indexOf(const QString& viewKey, const QString& kind, const QString& id) const {
    for (int i = 0; i < items_.size(); ++i) {
        const WorkItem& it = items_.at(i);
        if (it.viewKey == viewKey && it.kind == kind && it.id == id) return i;
    }
    return -1;
}

const WorkItem* SelectionBus::find(const QString& viewKey, const QString& kind, const QString& id) const {
    const int idx = indexOf(viewKey, kind, id);
    return idx < 0 ? nullptr : &items_.at(idx);
}

void SelectionBus::requestFocus(const WorkItem& item) { emit focusRequested(item); }

void SelectionBus::requestReselect(const QString& viewKey, const QList<WorkItem>& items) { emit reselectRequested(viewKey, items); }

QStringList SelectionBus::requestReselectGrouped(const QList<WorkItem>& items) {
    QStringList order;
    QMap<QString, QList<WorkItem>> byView;
    for (const WorkItem& item : items) {
        if (!byView.contains(item.viewKey)) order.append(item.viewKey);
        byView[item.viewKey].append(item);
    }
    for (const QString& viewKey : order) emit reselectRequested(viewKey, byView.value(viewKey));
    return order;
}

QJsonObject SelectionBus::toJson() const {
    return QJsonObject{{"version", kVersion}, {"items", itemsToJsonArray(items_)}};
}

bool SelectionBus::fromJson(const QJsonObject& obj, QString* error) {
    setErr(error, {});
    for (auto it = obj.begin(); it != obj.end(); ++it) {
        if (it.key() != "version" && it.key() != "items") {
            setErr(error, "Unknown field '" + it.key() + "' in work list JSON (allowed: version, items).");
            return false;
        }
    }
    if (obj.contains("version")) {
        const QJsonValue v = obj.value("version");
        if (!v.isDouble() || v.toDouble() != double(kVersion)) {
            setErr(error, QString("Unsupported work list version; expected %1.").arg(kVersion));
            return false;
        }
    }
    if (!obj.contains("items") || !obj.value("items").isArray()) {
        setErr(error, "Work list JSON must include an 'items' array.");
        return false;
    }
    const QJsonArray arr = obj.value("items").toArray();
    QList<WorkItem> parsed;
    std::set<Key> seen;
    for (int i = 0; i < arr.size(); ++i) {
        if (!arr.at(i).isObject()) {
            setErr(error, QString("Work list entry %1 must be a JSON object.").arg(i));
            return false;
        }
        WorkItem item;
        QString err;
        if (!WorkItem::fromJson(arr.at(i).toObject(), &item, &err)) {
            setErr(error, QString("Work list entry %1: %2").arg(i).arg(err));
            return false;
        }
        if (!seen.insert(item.key()).second) continue;
        parsed.append(std::move(item));
    }
    if (parsed != items_) {
        items_ = std::move(parsed);
        emit changed();
    }
    return true;
}

// ---- WorkList

WorkList::WorkList(SelectionBus* bus, QWidget* parent) : QWidget(parent), bus_(bus) {
    if (!bus_) throw std::invalid_argument("WorkList requires a SelectionBus");
    setObjectName("workList");

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(6, 4, 6, 4);
    layout->setSpacing(4);

    auto* top = new QHBoxLayout;
    top->setSpacing(6);
    filter_ = new QLineEdit(this);
    filter_->setPlaceholderText("Filter by view, kind, item, or detail");
    filter_->setAccessibleName("Filter work list");
    filter_->setClearButtonEnabled(true);
    count_ = new QLabel(this);
    count_->setProperty("role", "muted");
    count_->setAccessibleName("Work list item count");
    top->addWidget(filter_, 1);
    top->addWidget(count_);
    layout->addLayout(top);

    auto* actions = new QHBoxLayout;
    actions->setSpacing(6);
    addBtn_ = new QPushButton("Add Selection", this);
    addBtn_->setProperty("api", "worklist_add");
    addBtn_->setToolTip("Add the active view's selected objects to the work list");
    removeBtn_ = new QPushButton("Remove", this);
    removeBtn_->setProperty("api", "worklist_remove");
    removeBtn_->setToolTip("Remove the selected rows from the work list");
    clearBtn_ = new QPushButton("Clear", this);
    clearBtn_->setProperty("api", "worklist_clear");
    clearBtn_->setToolTip("Remove all items from the work list");
    selectBtn_ = new QPushButton("Select in View", this);
    selectBtn_->setProperty("api", "worklist_select");
    selectBtn_->setToolTip("Reselect the chosen rows (or all visible rows) in their views");
    runBtn_ = new QPushButton("Run Command…", this);
    runBtn_->setProperty("api", "worklist_run");
    runBtn_->setToolTip("Run a command over the chosen rows (or all visible rows); use {worklist} as a placeholder");
    for (QPushButton* b : {addBtn_, removeBtn_, clearBtn_, selectBtn_, runBtn_}) actions->addWidget(b);
    actions->addStretch(1);
    layout->addLayout(actions);

    tree_ = new QTreeWidget(this);
    tree_->setHeaderLabels({"View", "Kind", "Item", "Detail"});
    tree_->setRootIsDecorated(false);
    tree_->setUniformRowHeights(true);
    tree_->setAlternatingRowColors(true);
    tree_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    tree_->setAccessibleName("Work list items");
    tree_->setMinimumHeight(64);
    tree_->header()->setStretchLastSection(true);
    new EmptyHint(tree_, "Gather objects from any view with Add Selection. Items stay here as you switch tabs.");
    layout->addWidget(tree_, 1);

    status_ = new QLabel(this);
    status_->setProperty("role", "muted");
    status_->setWordWrap(true);
    status_->setAccessibleName("Work list status");
    layout->addWidget(status_);

    connect(bus_, &SelectionBus::changed, this, &WorkList::refresh);
    connect(filter_, &QLineEdit::textChanged, this, &WorkList::applyFilter);
    connect(tree_, &QTreeWidget::itemSelectionChanged, this, [this] {
        if (!filling_) updateBadgeAndButtons();
    });
    connect(tree_, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* item, int) {
        if (!bus_ || !item) return;
        const WorkItem* found = bus_->find(item->data(0, kViewRole).toString(), item->data(0, kKindRole).toString(), item->data(0, kIdRole).toString());
        if (found) {
            bus_->requestFocus(*found);
            status_->setText("Focused " + (found->label.isEmpty() ? found->id : found->label) + " in " + found->viewKey + ".");
        }
    });
    connect(addBtn_, &QPushButton::clicked, this, [this] { addCurrentSelection(); });
    connect(removeBtn_, &QPushButton::clicked, this, [this] { removeSelected(); });
    connect(clearBtn_, &QPushButton::clicked, this, [this] { clearAll(); });
    connect(selectBtn_, &QPushButton::clicked, this, [this] { selectInView(); });
    connect(runBtn_, &QPushButton::clicked, this, [this] { askAndRunCommand(); });

    refresh();
}

QString WorkList::filterText() const { return filter_->text(); }

void WorkList::setFilterText(const QString& text) { filter_->setText(text); }

int WorkList::visibleCount() const {
    int shown = 0;
    for (int i = 0; i < tree_->topLevelItemCount(); ++i)
        if (!tree_->topLevelItem(i)->isHidden()) ++shown;
    return shown;
}

QList<WorkItem> WorkList::selectedItems() const {
    QList<WorkItem> out;
    if (!bus_) return out;
    for (int i = 0; i < tree_->topLevelItemCount(); ++i) {
        QTreeWidgetItem* row = tree_->topLevelItem(i);
        if (row->isHidden() || !row->isSelected()) continue;
        if (const WorkItem* found = bus_->find(row->data(0, kViewRole).toString(), row->data(0, kKindRole).toString(), row->data(0, kIdRole).toString()))
            out.append(*found);
    }
    return out;
}

QList<WorkItem> WorkList::targetItems() const {
    const QList<WorkItem> selected = selectedItems();
    if (!selected.isEmpty()) return selected;
    QList<WorkItem> visible;
    if (!bus_) return visible;
    for (int i = 0; i < tree_->topLevelItemCount(); ++i) {
        QTreeWidgetItem* row = tree_->topLevelItem(i);
        if (row->isHidden()) continue;
        if (const WorkItem* found = bus_->find(row->data(0, kViewRole).toString(), row->data(0, kKindRole).toString(), row->data(0, kIdRole).toString()))
            visible.append(*found);
    }
    return visible;
}

void WorkList::selectKeys(const QList<SelectionBus::Key>& keys) {
    std::set<SelectionBus::Key> wanted(keys.begin(), keys.end());
    const bool was = filling_;
    filling_ = true;
    for (int i = 0; i < tree_->topLevelItemCount(); ++i) {
        QTreeWidgetItem* row = tree_->topLevelItem(i);
        const SelectionBus::Key k{row->data(0, kViewRole).toString(), row->data(0, kKindRole).toString(), row->data(0, kIdRole).toString()};
        row->setSelected(wanted.count(k) > 0);
    }
    filling_ = was;
    updateBadgeAndButtons();
}

int WorkList::addCurrentSelection() {
    if (!bus_) return 0;
    if (!selectionProvider_) {
        status_->setText("No active view is connected to supply a selection.");
        return 0;
    }
    const QList<WorkItem> picked = selectionProvider_();
    if (picked.isEmpty()) {
        status_->setText("Nothing is selected in the active view.");
        return 0;
    }
    int added = 0;
    QString err;
    if (!bus_->addMany(picked, &added, &err)) {
        status_->setText("Could not add selection: " + err);
        return 0;
    }
    const int skipped = (int)picked.size() - added;
    if (added == 0) status_->setText(QString("All %1 selected item(s) are already in the work list.").arg(skipped));
    else if (skipped == 0) status_->setText(QString("Added %1 item(s) to the work list.").arg(added));
    else status_->setText(QString("Added %1 item(s); %2 already listed.").arg(added).arg(skipped));
    return added;
}

int WorkList::removeSelected() {
    if (!bus_) return 0;
    const QList<WorkItem> chosen = selectedItems();
    if (chosen.isEmpty()) {
        status_->setText("Select one or more rows to remove.");
        return 0;
    }
    QList<int> rows;
    for (const WorkItem& item : chosen) {
        const int idx = bus_->indexOf(item.viewKey, item.kind, item.id);
        if (idx >= 0) rows.append(idx);
    }
    const int removed = bus_->removeAt(rows);
    status_->setText(QString("Removed %1 item(s).").arg(removed));
    return removed;
}

void WorkList::clearAll() {
    if (!bus_) return;
    if (bus_->isEmpty()) {
        status_->setText("The work list is already empty.");
        return;
    }
    const int prev = bus_->count();
    bus_->clear();
    status_->setText(QString("Cleared %1 item(s).").arg(prev));
}

int WorkList::selectInView() {
    if (!bus_) return 0;
    const QList<WorkItem> targets = targetItems();
    if (targets.isEmpty()) {
        status_->setText(bus_->isEmpty() ? "The work list is empty." : "No work list items match the filter.");
        return 0;
    }
    const QStringList views = bus_->requestReselectGrouped(targets);
    status_->setText(QString("Selected %1 item(s) across %2 view(s).").arg(targets.size()).arg(views.size()));
    return (int)targets.size();
}

QString WorkList::runCommand(const QString& cmd) { return runCommandOn(cmd, targetItems()); }

QString WorkList::runCommandOn(const QString& cmd, const QList<WorkItem>& items) {
    const QString trimmed = cmd.trimmed();
    if (trimmed.isEmpty()) {
        const QString msg = "Command cannot be empty.";
        status_->setText(msg);
        return msg;
    }
    if (!commandRunner_) {
        const QString msg = "No command handler is connected for the work list.";
        status_->setText(msg);
        return msg;
    }
    try {
        const QString out = commandRunner_(trimmed, items);
        status_->setText(out.isEmpty() ? QString("Ran command on %1 item(s).").arg(items.size()) : out);
        return out;
    } catch (const std::exception& e) {
        const QString msg = QString::fromUtf8(e.what());
        status_->setText(msg);
        return msg;
    }
}

void WorkList::askAndRunCommand() {
    const QList<WorkItem> targets = targetItems();
    if (targets.isEmpty()) {
        status_->setText(bus_ && !bus_->isEmpty() ? "No work list items match the filter." : "Add items to the work list before running a command.");
        return;
    }
    bool ok = false;
    const QString cmd = QInputDialog::getText(this, "Run Command on Work List",
                                              QString("Command to run on %1 item(s) (use {worklist} for the set):").arg(targets.size()),
                                              QLineEdit::Normal, {}, &ok);
    if (!ok) return;
    runCommandOn(cmd, targets);
}

QString WorkList::formatDetail(const WorkItem& item) const { return detailOf(item); }

void WorkList::refresh() {
    std::set<SelectionBus::Key> wasSelected;
    for (int i = 0; i < tree_->topLevelItemCount(); ++i) {
        QTreeWidgetItem* row = tree_->topLevelItem(i);
        if (row->isSelected())
            wasSelected.insert({row->data(0, kViewRole).toString(), row->data(0, kKindRole).toString(), row->data(0, kIdRole).toString()});
    }
    filling_ = true;
    tree_->clear();
    if (bus_) {
        for (const WorkItem& item : bus_->items()) {
            const QString display = item.label.isEmpty() ? item.id : item.label;
            const QString detail = formatDetail(item);
            auto* row = new QTreeWidgetItem(tree_, {item.viewKey, item.kind, display, detail});
            row->setData(0, kViewRole, item.viewKey);
            row->setData(0, kKindRole, item.kind);
            row->setData(0, kIdRole, item.id);
            const QString tip = item.viewKey + " · " + item.kind + " · " + item.id + (detail.isEmpty() ? QString() : "\n" + detail);
            for (int c = 0; c < 4; ++c) row->setToolTip(c, tip);
            if (wasSelected.count(item.key()) > 0) row->setSelected(true);
        }
    }
    filling_ = false;
    applyFilter();
}

void WorkList::applyFilter() {
    const QString text = filter_->text().trimmed();
    if (bus_) {
        const QList<WorkItem>& all = bus_->items();
        for (int i = 0; i < tree_->topLevelItemCount() && i < (int)all.size(); ++i)
            tree_->topLevelItem(i)->setHidden(!matchesFilter(all.at(i), text));
    }
    updateBadgeAndButtons();
}

void WorkList::updateBadgeAndButtons() {
    const int total = bus_ ? bus_->count() : 0;
    const int shown = visibleCount();
    const bool filtering = !filter_->text().trimmed().isEmpty();
    const QString noun = total == 1 ? QString("item") : QString("items");
    count_->setText(filtering ? QString("%1 of %2 %3").arg(shown).arg(total).arg(noun) : QString("%1 %2").arg(total).arg(noun));
    const int selected = selectedItems().size();
    removeBtn_->setEnabled(selected > 0);
    clearBtn_->setEnabled(total > 0);
    selectBtn_->setEnabled(selected > 0 || shown > 0);
    runBtn_->setEnabled(selected > 0 || shown > 0);
}

// ---- Commands

void addWorkListCommands(Session& s, SelectionBus* bus, WorkList* panel) {
    if (!bus) throw std::invalid_argument("addWorkListCommands requires a SelectionBus");
    Session* session = &s;
    QPointer<SelectionBus> safeBus(bus);
    QPointer<WorkList> safePanel(panel);
    const auto add = [session](cmd::Command c) {
        c.readOnly = true;  // operates on the cross-view work list, not the design database
        session->addCommand(std::move(c));
    };
    const auto needBus = [safeBus]() -> SelectionBus* {
        if (!safeBus) refuse("The work list is no longer available.");
        return safeBus.data();
    };

    add({"worklist_list", "Lists items in the cross-view work list, optionally filtered by viewKey, kind, or text. Returns version, total, count, and items.",
         cmd::object({}, {{"viewKey", cmd::param("string", "keep only items from this view key")},
                          {"kind", cmd::param("string", "keep only items of this kind")},
                          {"filter", cmd::param("string", "case-insensitive substring filter")}}),
         [needBus](cmd::Context&, const QJsonObject& a) {
             SelectionBus* b = needBus();
             const QString viewKey = a.value("viewKey").toString();
             const QString kind = a.value("kind").toString();
             const QString filter = a.value("filter").toString().trimmed();
             QList<WorkItem> matched;
             for (const WorkItem& item : b->items()) {
                 if (a.contains("viewKey") && item.viewKey != viewKey) continue;
                 if (a.contains("kind") && item.kind != kind) continue;
                 if (!matchesFilter(item, filter)) continue;
                 matched.append(item);
             }
             return QJsonValue(QJsonObject{{"version", kVersion}, {"total", b->count()}, {"count", (int)matched.size()}, {"items", itemsToJsonArray(matched)}});
         }});

    add({"worklist_add", "Adds one item (viewKey, kind, id) or an items array to the work list, deduplicating by (viewKey, kind, id). Fails closed on invalid entries.",
         cmd::object({}, {{"items", QJsonObject{{"type", "array"}, {"items", itemSchema()}, {"description", "work items to add"}}},
                          {"viewKey", cmd::param("string", "view key for a single item")},
                          {"kind", cmd::param("string", "object kind for a single item")},
                          {"id", cmd::param("string", "object id for a single item")},
                          {"label", cmd::param("string", "optional display label for a single item")},
                          {"meta", cmd::param("object", "optional metadata for a single item")}}),
         [needBus](cmd::Context&, const QJsonObject& a) {
             SelectionBus* b = needBus();
             const bool hasList = a.contains("items");
             const bool hasSingle = a.contains("viewKey") || a.contains("kind") || a.contains("id") || a.contains("label") || a.contains("meta");
             if (hasList && hasSingle) refuse("Provide either 'items' or single-item fields (viewKey, kind, id), not both.");
             if (!hasList && !hasSingle) refuse("Provide either an 'items' array or single-item fields (viewKey, kind, id).");

             QList<WorkItem> toAdd;
             if (hasList) {
                 const QJsonArray arr = a.value("items").toArray();
                 for (int i = 0; i < arr.size(); ++i) {
                     WorkItem item;
                     QString err;
                     if (!WorkItem::fromJson(arr.at(i).toObject(), &item, &err)) refuse(QString("items[%1]: %2").arg(i).arg(err));
                     toAdd.append(std::move(item));
                 }
             } else {
                 WorkItem item;
                 QString err;
                 if (!WorkItem::fromJson(a, &item, &err)) refuse(err);
                 toAdd.append(std::move(item));
             }
             int added = 0;
             QString err;
             if (!b->addMany(toAdd, &added, &err)) refuse(err);
             return QJsonValue(QJsonObject{{"added", added}, {"count", b->count()}, {"items", itemsToJsonArray(b->items())}});
         }});

    add({"worklist_remove", "Removes items from the work list by keys array, by row indices, or by a single (viewKey, kind, id) key.",
         cmd::object({}, {{"items", QJsonObject{{"type", "array"}, {"items", keySchema()}, {"description", "keys to remove"}}},
                          {"rows", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "integer"}}}, {"description", "0-based row indices to remove"}}},
                          {"viewKey", cmd::param("string", "view key for a single item")},
                          {"kind", cmd::param("string", "object kind for a single item")},
                          {"id", cmd::param("string", "object id for a single item")}}),
         [needBus](cmd::Context&, const QJsonObject& a) {
             SelectionBus* b = needBus();
             const bool hasItems = a.contains("items"), hasRows = a.contains("rows");
             const bool hasSingle = a.contains("viewKey") || a.contains("kind") || a.contains("id");
             const int forms = (hasItems ? 1 : 0) + (hasRows ? 1 : 0) + (hasSingle ? 1 : 0);
             if (forms != 1) refuse("Provide exactly one of 'items', 'rows', or single-key fields (viewKey, kind, id).");

             int removed = 0;
             if (hasRows) {
                 const QJsonArray arr = a.value("rows").toArray();
                 QList<int> rows;
                 for (int i = 0; i < arr.size(); ++i) {
                     const int r = arr.at(i).toInt();
                     if (r < 0 || r >= b->count()) refuse(QString("rows[%1]: row index %2 is out of range (0 to %3).").arg(i).arg(r).arg(b->count() - 1));
                     rows.append(r);
                 }
                 removed = b->removeAt(rows);
             } else if (hasItems) {
                 const QJsonArray arr = a.value("items").toArray();
                 QList<SelectionBus::Key> keys;
                 for (int i = 0; i < arr.size(); ++i) {
                     SelectionBus::Key key;
                     QString err;
                     if (!parseKeyObject(arr.at(i).toObject(), &key, &err)) refuse(QString("items[%1]: %2").arg(i).arg(err));
                     keys.append(key);
                 }
                 QList<int> rows;
                 for (const SelectionBus::Key& k : keys) {
                     const auto& [vk, kind, id] = k;
                     const int idx = b->indexOf(vk, kind, id);
                     if (idx >= 0) rows.append(idx);
                 }
                 removed = b->removeAt(rows);
             } else {
                 SelectionBus::Key key;
                 QString err;
                 if (!parseKeyObject(a, &key, &err)) refuse(err);
                 if (b->remove(key)) removed = 1;
             }
             return QJsonValue(QJsonObject{{"removed", removed}, {"count", b->count()}});
         }});

    add({"worklist_clear", "Removes every item from the work list.",
         cmd::object({}),
         [needBus](cmd::Context&, const QJsonObject&) {
             SelectionBus* b = needBus();
             const int prev = b->count();
             b->clear();
             return QJsonValue(QJsonObject{{"removed", prev}, {"count", 0}});
         }});

    add({"worklist_select", "Requests reselection in the items' views for the chosen keys, for one viewKey, or for the panel's current target items.",
         cmd::object({}, {{"viewKey", cmd::param("string", "only reselect items belonging to this view key")},
                          {"items", QJsonObject{{"type", "array"}, {"items", keySchema()}, {"description", "subset of work list keys to reselect"}}}}),
         [needBus, safePanel](cmd::Context&, const QJsonObject& a) {
             SelectionBus* b = needBus();
             QList<WorkItem> targets;
             if (a.contains("items")) targets = resolveKeys(*b, a.value("items").toArray(), "items");
             else if (safePanel) targets = safePanel->targetItems();
             else targets = b->items();
             if (a.contains("viewKey")) {
                 const QString vk = a.value("viewKey").toString();
                 QList<WorkItem> filtered;
                 for (const WorkItem& item : targets)
                     if (item.viewKey == vk) filtered.append(item);
                 targets = std::move(filtered);
             }
             const QStringList views = b->requestReselectGrouped(targets);
             return QJsonValue(QJsonObject{{"count", (int)targets.size()}, {"views", stringsToJsonArray(views)}});
         }});

    add({"worklist_export", "Exports the work list as versioned JSON, or writes it to path when given.",
         cmd::object({}, {{"path", cmd::param("string", "optional file path to write the JSON work list to")}}),
         [needBus](cmd::Context&, const QJsonObject& a) {
             SelectionBus* b = needBus();
             const QJsonObject data = b->toJson();
             if (!a.contains("path")) return QJsonValue(data);
             const QString path = a.value("path").toString().trimmed();
             if (path.isEmpty()) refuse("Export path cannot be empty.");
             QSaveFile out(path);
             if (!out.open(QIODevice::WriteOnly | QIODevice::Text)) refuse("Could not open '" + path + "' for writing: " + out.errorString());
             out.write(QJsonDocument(data).toJson(QJsonDocument::Indented));
             if (!out.commit()) refuse("Could not finish writing '" + path + "': " + out.errorString());
             return QJsonValue(QJsonObject{{"path", path}, {"count", b->count()}});
         }});

    add({"worklist_import", "Imports a work list from a JSON object or file path, failing closed without changing the list on any invalid entry.",
         cmd::object({}, {{"worklist", cmd::param("object", "inline work list JSON object with version and items")},
                          {"path", cmd::param("string", "file path to read the JSON work list from")},
                          {"merge", cmd::param("boolean", "true to merge into existing items; false (default) replaces all items")}}),
         [needBus](cmd::Context&, const QJsonObject& a) {
             SelectionBus* b = needBus();
             const bool hasObj = a.contains("worklist"), hasPath = a.contains("path");
             if (hasObj == hasPath) refuse("Provide exactly one of 'worklist' or 'path'.");
             QJsonObject root;
             if (hasPath) {
                 const QString path = a.value("path").toString().trimmed();
                 if (path.isEmpty()) refuse("Import path cannot be empty.");
                 QFile file(path);
                 if (!file.open(QIODevice::ReadOnly)) refuse("Could not open '" + path + "' for reading: " + file.errorString());
                 QJsonParseError parseErr;
                 const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &parseErr);
                 if (parseErr.error != QJsonParseError::NoError)
                     refuse("File '" + path + "' is not valid JSON: " + parseErr.errorString());
                 if (!doc.isObject())
                     refuse("File '" + path + "' must contain a JSON object with an 'items' array.");
                 root = doc.object();
             } else {
                 root = a.value("worklist").toObject();
             }

             SelectionBus staging;
             QString err;
             if (!staging.fromJson(root, &err)) refuse(err);
             const bool merge = a.value("merge").toBool(false);
             int added = 0;
             if (merge) {
                 if (!b->addMany(staging.items(), &added, &err)) refuse(err);
             } else {
                 if (!b->replaceAll(staging.items(), &err)) refuse(err);
                 added = b->count();
             }
             return QJsonValue(QJsonObject{{"count", b->count()}, {"added", added}, {"items", itemsToJsonArray(b->items())}});
         }});

    add({"worklist_run", "Runs a command callback over the selected work list items (or all visible items, or the specified items keys).",
         cmd::object({{"command", cmd::param("string", "command text; {worklist} may be used as a placeholder")}},
                     {{"items", QJsonObject{{"type", "array"}, {"items", keySchema()}, {"description", "subset of work list keys to act on"}}}}),
         [needBus, safePanel](cmd::Context&, const QJsonObject& a) {
             SelectionBus* b = needBus();
             if (!safePanel) refuse("No work list panel is attached to run commands.");
             if (!safePanel->hasCommandRunner()) refuse("No command handler is connected for the work list.");
             const QString cmdText = a.value("command").toString().trimmed();
             if (cmdText.isEmpty()) refuse("Command cannot be empty.");
             const QList<WorkItem> targets = a.contains("items") ? resolveKeys(*b, a.value("items").toArray(), "items") : safePanel->targetItems();
             const QString output = safePanel->runCommandOn(cmdText, targets);
             return QJsonValue(QJsonObject{{"command", cmdText}, {"count", (int)targets.size()}, {"output", output}});
         }});
}

}  // namespace app
