#include "app/kit_view.h"
#include "app/palette.h"
#include "app/property_panel.h"
#include "app/theme.h"
#include "app/ui_commands.h"
#include "kit/kit.h"

#include <QAction>
#include <QColorDialog>
#include <QComboBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QPainter>
#include <QPushButton>
#include <QRegularExpression>
#include <QSplitter>
#include <QTableWidget>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>
#include <map>

namespace app {

namespace {

using ::kit::Field;
using ::kit::Part;

QString label(const QString& field) {  // min_width_um: "min width (µm)"
    static const std::pair<const char*, const char*> units[] = {{"_ff_um2", "fF/µm²"}, {"_ff_um", "fF/µm"}, {"_um2", "µm²"}, {"_um", "µm"}, {"_v", "V"}, {"_ohm", "ohm"}};
    if (field == "um" || field == "um2") return field == "um" ? "distance (µm)" : "area (µm²)";
    for (const auto& [end, unit] : units)
        if (field.endsWith(end)) return field.chopped(int(qstrlen(end))).replace('_', ' ') + " (" + QString::fromUtf8(unit) + ")";
    return QString(field).replace('_', ' ');
}

QString compact(const QJsonValue& v) {
    const QByteArray text = QJsonDocument(QJsonArray{v}).toJson(QJsonDocument::Compact);
    return QString::fromUtf8(text.mid(1, text.size() - 2));
}

// A value as one types it, and back
QString shownAs(const Field& f, const QJsonValue& v) {
    if (v.isUndefined() || v.isNull()) return "";
    if (v.isString() && f.type != "json") {
        const QString s = v.toString();
        return s != s.trimmed() || s.contains('\n') || s.startsWith('"') ? compact(v) : s;  // in quotes, so that a line's end or a space at its edge is kept
    }
    if (v.isDouble()) return QString::number(v.toDouble(), 'g', 12);
    if (v.isBool()) return v.toBool() ? "true" : "false";
    if (f.type == "texts" && v.isArray()) {
        QStringList list;
        for (const auto& e : v.toArray()) list << e.toString();
        if (std::none_of(list.begin(), list.end(), [](const QString& s) { return s.isEmpty() || s.contains(',') || s.startsWith('['); })) return list.join(", ");
    }
    if (f.type == "map" && v.isObject()) {
        const QJsonObject o = v.toObject();
        QStringList list;
        bool plain = true;
        for (auto it = o.begin(); it != o.end(); ++it) list << it.key() + "=" + it.value().toString(), plain = plain && it.value().isString() && !it.value().toString().contains(',') && !it.key().contains('=');
        if (plain) return list.join(", ");
    }
    return compact(v);
}

QJsonValue typed(const Field& f, const QString& text) {
    const auto json = [&](const char* like) {
        QJsonParseError e;
        const QJsonDocument d = QJsonDocument::fromJson(("[" + text + "]").toUtf8(), &e);
        if (e.error != QJsonParseError::NoError || d.array().size() != 1) throw std::invalid_argument(label(f.name).toStdString() + " is written as " + like);
        return QJsonValue(d.array()[0]);
    };
    if (f.type == "number") {
        bool ok = false;
        const double v = text.toDouble(&ok);
        if (!ok) throw std::invalid_argument(label(f.name).toStdString() + " is a number, and \"" + text.toStdString() + "\" is not");
        return v;
    }
    if (f.type == "flag") {
        if (text != "true" && text != "false") throw std::invalid_argument(label(f.name).toStdString() + " is true or false");
        return text == "true";
    }
    if (f.type == "texts") {
        if (text.startsWith('[')) return json("a, b, c");
        QJsonArray list;
        for (const QString& s : text.split(',', Qt::SkipEmptyParts)) if (!s.trimmed().isEmpty()) list.append(s.trimmed());
        return list;
    }
    if (f.type == "map") {
        if (text.startsWith('{')) return json("name=value, name=value");
        QJsonObject o;
        for (const QString& s : text.split(',', Qt::SkipEmptyParts)) {
            const qsizetype at = s.indexOf('=');
            if (at < 1) throw std::invalid_argument(label(f.name).toStdString() + " is written as name=value, name=value");
            o[s.left(at).trimmed()] = s.mid(at + 1).trimmed();
        }
        return o;
    }
    if (f.type == "json") return json("JSON: a list as [1, 2]");
    if (text.startsWith('"')) return json("plain text, or in quotes with \\n for a line's end");
    return text;
}

QJsonObject rowOf(const QJsonValue& table, const QString& key, const QString& name) {
    const QJsonArray rows = table.toArray();
    if (key.isEmpty()) return rows.at(name.toInt()).toObject();
    for (const auto& r : rows) if (r.toObject().value(key).toString() == name) return r.toObject();
    return {};
}

// What is at a path of names in a kit
QJsonValue valueAt(const QJsonObject& kit, const QStringList& path) {
    QJsonValue v = kit;
    for (int k = 0; k < path.size(); ++k) {
        bool row = false;
        const Part* p = ::kit::partAt(path.mid(0, k), true, &row);
        if (p && p->table && !row) {
            const QJsonObject o = rowOf(v, p->key, path[k]);
            v = o.isEmpty() ? QJsonValue(QJsonValue::Undefined) : QJsonValue(o);
        } else {
            v = v.toObject().value(path[k]);
        }
    }
    return v;
}

// Where a path names a row that is not there: the place of its name in the path; -1 when all are there
int goneAt(const QJsonObject& kit, const QStringList& path) {
    for (int k = 1; k <= path.size(); ++k) {
        bool row = false;
        ::kit::partAt(path.mid(0, k), true, &row);
        if (row && valueAt(kit, path.mid(0, k)).isUndefined()) return k - 1;
    }
    return -1;
}

bool has(const Field& f, const QString& make) { return f.makes.isEmpty() || f.makes.contains(make); }

QIcon swatch(const QColor& c) {
    QPixmap p(24, 24);
    p.setDevicePixelRatio(2);
    p.fill(Qt::transparent);
    QPainter paint(&p);
    paint.setPen(QPen(Theme::current().line, 1));
    paint.setBrush(c);
    paint.drawRect(QRectF(0.5, 0.5, 11, 11));
    return QIcon(p);
}

QStringList splitPath(const QVariant& v) { return v.toStringList(); }

}  // namespace

KitView::KitView(Session& session, const QString& kit, QWidget* parent) : QMainWindow(parent, Qt::Window), session_(session), kit_(kit) {
    setWindowTitle(kit_ + " kit");
    auto* central = new QWidget(this);
    auto* layout = new QVBoxLayout(central);
    layout->setContentsMargins(14, 10, 14, 6);
    layout->setSpacing(6);
    const auto text = [&](const char* role, const char* name) {
        auto* l = new QLabel(central);
        l->setProperty("role", role);
        l->setWordWrap(true);
        l->setTextInteractionFlags(Qt::TextSelectableByMouse);
        l->setAccessibleName(name);
        return l;
    };
    auto* top = new QHBoxLayout();
    title_ = text("title", "Kit");
    top->addWidget(title_, 1);
    auto* mine = new QPushButton("Make Your Own…", central);
    mine->setToolTip("A kit of your own that starts from this one, and holds only what you change");
    auto* install = new QPushButton("Install Devices…", central);
    install->setToolTip("Brings its devices into the workspace, to place in a schematic");
    top->addWidget(mine);
    top->addWidget(install);
    layout->addLayout(top);
    state_ = text("muted", "Kit state");
    layout->addWidget(state_);

    auto* split = new QSplitter(Qt::Horizontal, central);
    parts_ = new QTreeWidget(split);
    parts_->setAccessibleName("Parts of the kit");
    parts_->setHeaderHidden(true);
    parts_->setColumnCount(2);
    parts_->header()->setStretchLastSection(false);
    parts_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    parts_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    auto* right = new QSplitter(Qt::Vertical, split);
    auto* page = new QWidget(right);
    auto* pageLayout = new QVBoxLayout(page);
    pageLayout->setContentsMargins(12, 0, 0, 0);
    pageLayout->setSpacing(6);
    auto* head = new QHBoxLayout();
    partTitle_ = text("heading", "Part");
    head->addWidget(partTitle_, 1);
    auto* addButton = new QPushButton("Add Row", page);
    auto* takeButton = new QPushButton("Take Out Row", page);
    head->addWidget(addButton);
    head->addWidget(takeButton);
    pageLayout->addLayout(head);
    partAbout_ = text("muted", "About the part");
    pageLayout->addWidget(partAbout_);
    table_ = new QTableWidget(page);
    table_->setAccessibleName("Values");
    table_->setItemDelegate(new ValueDelegate(this, [this](int row, int column) { return choices(row, column); }, [this](int row, int column, const QString& text) { edit(row, column, text); }));
    table_->setSelectionMode(QAbstractItemView::SingleSelection);
    table_->verticalHeader()->setVisible(false);
    table_->verticalHeader()->setDefaultSectionSize(26);
    table_->setContextMenuPolicy(Qt::CustomContextMenu);
    pageLayout->addWidget(table_, 1);
    message_ = text("muted", "Message");
    message_->setMinimumHeight(message_->fontMetrics().height() * 2);
    message_->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    pageLayout->addWidget(message_);
    problems_ = new QTreeWidget(right);
    problems_->setAccessibleName("Problems");
    problems_->setHeaderHidden(true);
    problems_->setWordWrap(true);
    problems_->setRootIsDecorated(false);
    problems_->setToolTip("What is wrong is shown first: click it to go there. Then what the kit does without");
    right->setStretchFactor(0, 4);
    right->setStretchFactor(1, 1);
    right->setSizes({560, 130});
    split->setStretchFactor(0, 0);
    split->setStretchFactor(1, 1);
    split->setSizes({230, 1000});
    split->setChildrenCollapsible(false);
    layout->addWidget(split, 1);
    setCentralWidget(central);

    QMenu* menu = menuBar()->addMenu("&Kit");
    undoAction_ = menu->addAction("Undo", QKeySequence::Undo, this, [this] { undo(); });
    redoAction_ = menu->addAction("Redo", QKeySequence::Redo, this, [this] { redo(); });
    menu->addSeparator();
    add_ = menu->addAction("Add Row", this, [this] {
        if (newRow() < 0) return;
        const Part* p = ::kit::partAt(part_);
        int column = 0;
        for (int c = 0; c < table_->columnCount(); ++c) if (const Field* f = fieldAt(newRow(), c); f && f->name == p->key) column = c;
        table_->setCurrentCell(newRow(), column);
        table_->setFocus();
        table_->editItem(table_->item(newRow(), column));
    });
    take_ = menu->addAction("Take Out Row", this, [this] { takeRow(table_->currentRow()); });
    up_ = menu->addAction("Move Row Up", QKeySequence("Alt+Up"), this, [this] { moveRow(table_->currentRow(), -1); });
    down_ = menu->addAction("Move Row Down", QKeySequence("Alt+Down"), this, [this] { moveRow(table_->currentRow(), 1); });
    menu->addSeparator();
    clear_ = menu->addAction("Clear Value", QKeySequence(Qt::Key_Backspace), this, [this] { clear(table_->currentRow(), table_->currentColumn()); });
    color_ = menu->addAction("Choose Color…", this, [this] {
        const int row = table_->currentRow(), column = table_->currentColumn();
        const QColor c = QColorDialog::getColor(QColor(table_->item(row, column)->data(Qt::UserRole).toString()), this, "Color of the layer");
        if (c.isValid()) edit(row, column, c.name());
    });
    menu->addSeparator();
    menu->addAction("Make Your Own…", mine, &QPushButton::click);
    menu->addAction("Install Devices…", install, &QPushButton::click);

    connect(addButton, &QPushButton::clicked, add_, &QAction::trigger);
    connect(takeButton, &QPushButton::clicked, take_, &QAction::trigger);
    connect(add_, &QAction::changed, this, [this, addButton, takeButton] { addButton->setVisible(add_->isEnabled()), takeButton->setVisible(add_->isEnabled()); });
    connect(mine, &QPushButton::clicked, this, [this] { form("kit_create", {{"extends", kit_}}); });
    connect(install, &QPushButton::clicked, this, [this] { form("kit_install", {{"kit", kit_}}); });
    connect(table_, &QWidget::customContextMenuRequested, this, [this](const QPoint& at) {
        if (const auto* i = table_->itemAt(at)) table_->setCurrentCell(i->row(), i->column());
        QMenu m(this);
        m.addActions({add_, take_, up_, down_});
        m.addSeparator();
        m.addActions({clear_, color_});
        m.addSeparator();
        m.addActions({undoAction_, redoAction_});
        m.exec(table_->viewport()->mapToGlobal(at));
    });
    connect(table_, &QTableWidget::currentCellChanged, this, [this](int row, int column) {
        enable();
        const Field* f = fieldAt(row, column);
        if (!f) return;
        const QString wrong = table_->item(row, column) ? table_->item(row, column)->data(Qt::UserRole + 1).toString() : "";
        if (!wrong.isEmpty()) say(wrong);
        else say(label(f->name) + ": " + f->about + ".  (" + f->name + ")", false);
    });
    connect(parts_, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* i) {
        if (i && !changing_ && splitPath(i->data(0, Qt::UserRole)) != part_) showPart(splitPath(i->data(0, Qt::UserRole)));
    });
    connect(problems_, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* i) { go(i->data(0, Qt::UserRole).toString()); });
    connect(table_, &QTableWidget::cellDoubleClicked, this, [this](int row, int) {  // a row with parts of its own opens
        if (const Part* p = ::kit::partAt(part_); !isForm() && row != newRow() && !editable() && std::any_of(p->fields.begin(), p->fields.end(), [](const Field& f) { return f.type == "part"; })) showPart(part_ + QStringList{rowName(row)});
    });
    // whoever changes the kit, or one it starts from, by whatever way
    connect(&session_, &Session::called, this, [this](const QString& name, const QJsonObject&, const cmd::Result& r, bool) {
        if (r.ok && (name == "kit_set" || name == "kit_create") && !changing_) refresh();
    });
    connect(static_cast<ThemeNotifier*>(Theme::notifier()), &ThemeNotifier::changed, this, [this] { fill(); });
    bindActions(this, {{"Undo", "kit_view_undo"}, {"Redo", "kit_view_undo"}, {"Add Row", "kit_set"}, {"Take Out Row", "kit_set"}, {"Move Row Up", "kit_set"}, {"Move Row Down", "kit_set"}, {"Clear Value", "kit_set"},
                       {"Choose Color…", "kit_set"}, {"Make Your Own…", "kit_create"}, {"Install Devices…", "kit_install"}});
    refresh();
}

QString KitView::message() const { return message_->text(); }
QString KitView::state() const { return state_->text(); }

bool KitView::say(const QString& what, bool bad) {
    message_->setText(what);
    message_->setStyleSheet(bad ? "color: " + Theme::current().fail.name() : QString());
    return !bad;
}

bool KitView::isForm() const {
    bool row = false;
    const Part* p = ::kit::partAt(part_, true, &row);
    return p && (!p->table || row);
}

// The fields shown: a part's own, or a table's columns (those only some kinds of row have are in the row's own form). What is there and should not be is
// shown too, so that it can be cleared
static std::vector<const Field*> shownFields(const Part& p, bool form, const QJsonValue& value) {
    static std::map<QString, Field> unknown;
    std::vector<const Field*> out;
    const QJsonObject o = value.toObject();
    for (const auto& f : p.fields)
        if (form ? (f.type != "part" && has(f, o.value("make").toString())) || (!has(f, o.value("make").toString()) && o.contains(f.name)) : f.type != "part" && f.makes.isEmpty()) out.push_back(&f);
    QStringList more = form ? o.keys() : QStringList();
    if (!form) for (const auto& r : value.toArray()) more << r.toObject().keys();
    more.removeDuplicates();
    for (const QString& name : more)
        if (std::none_of(p.fields.begin(), p.fields.end(), [&](const Field& f) { return f.name == name; }))
            out.push_back(&unknown.try_emplace(name, Field{name, "json", "not a field of this part: clear it", "", "", {}, {}, false}).first->second);
    return out;
}

const Field* KitView::fieldAt(int row, int column) const {
    const Part* p = ::kit::partAt(part_);
    if (!p || row < 0 || column < 0) return nullptr;
    const auto fields = shownFields(*p, isForm(), valueAt(json_, part_));
    const int at = isForm() ? row : column;
    return at < int(fields.size()) ? fields[at] : nullptr;
}

int KitView::newRow() const { return adds_ ? table_->rowCount() - 1 : -1; }

QString KitView::rowName(int row) const {
    const Part* p = ::kit::partAt(part_);
    return p->key.isEmpty() ? QString::number(row) : valueAt(json_, part_).toArray().at(row).toObject().value(p->key).toString();
}

QStringList KitView::choices(int row, int column) const {
    const Field* f = fieldAt(row, column);
    if (!f) return {};
    if (f->type == "choice") return f->values;
    if (f->type == "flag") return {"true", "false"};
    QStringList out;
    if (f->type == "layer" || f->type == "metal")
        for (const auto& r : valueAt(json_, {"layout", f->type == "layer" ? "layers" : "metals"}).toArray()) out << r.toObject().value(f->type == "layer" ? "name" : "layer").toString();
    if (row == newRow() && !isForm())  // a row there is already is not added
        for (const auto& r : valueAt(json_, part_).toArray()) out.removeAll(r.toObject().value(f->name).toString());
    return out;
}

bool KitView::set(const QStringList& path, const QJsonValue& value) {
    QJsonArray names;
    for (const QString& p : path) names.append(p);
    const cmd::Result r = session_.call("kit_set", {{"kit", kit_}, {"path", names}, {"value", value}});
    return r.ok || say(r.error);
}

bool KitView::edit(int row, int column, const QString& text) {
    const Part* p = ::kit::partAt(part_);
    const Field* f = fieldAt(row, column);
    if (!f || (isForm() && column != 1)) return false;
    if (!editable()) return say(kit_ + " is built in, so it is not changed. Make your own from it, which holds only what you change");
    if (f->fixed) return say("The " + label(f->name) + " of a kit is its folder's");
    const QString t = text.trimmed();
    if (t.isEmpty()) return clear(row, column);
    QJsonValue value;
    try {
        value = typed(*f, t);
    } catch (const std::exception& e) {
        return say(QString::fromStdString(e.what()));
    }
    if (isForm()) return set(part_ + QStringList{f->name}, value);
    if (row == newRow()) {
        if (p->key.isEmpty()) {
            QJsonArray rows = valueAt(json_, part_).toArray();
            rows.append(QJsonObject{{f->name, value}});
            return set(part_, rows);
        }
        if (f->name != p->key) return say("Give the new row its " + label(p->key) + " first");
        return addRow(t);
    }
    if (p->key.isEmpty()) {
        QJsonArray rows = valueAt(json_, part_).toArray();
        QJsonObject one = rows.at(row).toObject();
        one[f->name] = value;
        rows[row] = one;
        return set(part_, rows);
    }
    if (f->name == p->key && valueAt(json_, part_ + QStringList{t}).isObject()) return say("There is a row " + t + " already");
    return set(part_ + QStringList{rowName(row), f->name}, value);
}

bool KitView::addRow(const QString& name) {
    const Part* p = ::kit::partAt(part_);
    if (isForm() || p->key.isEmpty() || name.isEmpty()) return false;
    if (valueAt(json_, part_ + QStringList{name}).isObject()) return say("There is a row " + name + " already");
    return set(part_ + QStringList{name}, QJsonObject{{p->key, name}});
}

bool KitView::takeRow(int row) {
    const Part* p = ::kit::partAt(part_);
    QJsonArray rows = valueAt(json_, part_).toArray();
    if (isForm() || !editable() || row < 0 || row >= rows.size()) return false;
    if (!p->key.isEmpty()) return set(part_ + QStringList{rowName(row)}, QJsonValue::Null);
    rows.removeAt(row);
    return set(part_, rows);
}

bool KitView::moveRow(int row, int by) {
    QJsonArray rows = valueAt(json_, part_).toArray();
    if (isForm() || !editable() || row < 0 || row + by < 0 || row >= rows.size() || row + by >= rows.size()) return false;
    if (valueAt(own_, part_).toArray() != rows) return say("Some of these rows come from " + from_ + ", and keep the order they have there");
    const QJsonValue one = rows.takeAt(row);
    rows.insert(row + by, one);
    if (!set(part_, rows)) return false;
    table_->setCurrentCell(row + by, std::max(0, table_->currentColumn()));
    return true;
}

bool KitView::clear(int row, int column) {
    const Part* p = ::kit::partAt(part_);
    const Field* f = fieldAt(row, column);
    if (!f || !editable() || f->fixed || (!isForm() && row == newRow())) return false;
    if (!isForm() && p->key.isEmpty()) {
        QJsonArray rows = valueAt(json_, part_).toArray();
        QJsonObject one = rows.at(row).toObject();
        one.remove(f->name);
        rows[row] = one;
        return set(part_, rows);
    }
    if (!isForm() && f->name == p->key) return say("A row is known by its " + label(f->name) + ": take the row out instead");
    const QStringList path = part_ + (isForm() ? QStringList{f->name} : QStringList{rowName(row), f->name});
    if (!valueAt(own_, path).isUndefined()) return set(path, QJsonValue::Null);
    return valueAt(json_, path).isUndefined() || say("That value is " + from_ + "'s: type another in its place");
}

// The kit's own file as it was: each of its top parts that differs is set back
bool KitView::swap(std::vector<QJsonObject>& from, std::vector<QJsonObject>& to) {
    if (from.empty()) return false;
    const QJsonObject now = own_, then = from.back();
    QStringList keys = now.keys();
    for (const QString& k : then.keys()) if (!keys.contains(k)) keys << k;
    changing_ = true;
    bool ok = true;
    for (const QString& k : keys)
        if (ok && now.value(k) != then.value(k)) ok = set({k}, then.contains(k) ? then.value(k) : QJsonValue(QJsonValue::Null));
    changing_ = false;
    if (ok) {
        from.pop_back();
        to.push_back(now);
        own_ = then;  // refresh sees no change of its own
    }
    refresh();
    return ok;
}
bool KitView::undo() { return swap(undo_, redo_); }
bool KitView::redo() { return swap(redo_, undo_); }

void KitView::refresh() {
    const cmd::Result all = session_.call("kit_get", {{"kit", kit_}}), own = session_.call("kit_get", {{"kit", kit_}, {"own", true}}), check = session_.call("kit_check", {{"kit", kit_}});
    if (!check.ok || !all.ok) {
        say(check.ok ? all.error : check.error);
        table_->setRowCount(0);
        return;
    }
    if (!own_.isEmpty() && own_ != own.value.toObject()) undo_.push_back(own_), redo_.clear();
    json_ = all.value.toObject(), own_ = own.value.toObject(), check_ = check.value.toObject();
    where_ = check_.value("where").toString(), from_ = own_.value("extends").toString();
    title_->setText(json_.value("title").toString(kit_));
    const int wrong = int(check_.value("problems").toArray().size());
    const QString whose = where_ == "built in" ? "Built in: make your own from it to change anything." : QString(where_ == "workspace" ? "This workspace's" : "Yours") + ", in " + check_.value("folder").toString() + (from_.isEmpty() ? "." : ". Starts from " + from_ + ": what is dim is that kit's.");
    const QString count = wrong == 1 ? "One problem" : QString::number(wrong) + " problems";
    state_->setText((wrong == 0 ? QString("Sound. ") : check_.value("used").toBool() ? count + ". " : count + ": the kit is not used until " + (wrong == 1 ? "it is" : "they are") + " mended. ") + whose);
    state_->setStyleSheet(wrong ? "color: " + Theme::current().fail.name() : QString());
    problems_->clear();
    for (const auto& p : check_.value("problems").toArray()) {
        auto* i = new QTreeWidgetItem(problems_, {p.toString()});
        i->setForeground(0, Theme::current().fail);
        i->setData(0, Qt::UserRole, p.toString());
    }
    for (const auto& p : check_.value("without").toArray()) {
        auto* i = new QTreeWidgetItem(problems_, {"Without " + p.toObject()["part"].toString() + ": " + p.toObject()["means"].toString()});
        i->setForeground(0, Theme::current().muted);
        i->setData(0, Qt::UserRole, p.toObject()["part"].toString());
    }
    problems_->setVisible(problems_->topLevelItemCount() > 0);
    if (const int gone = goneAt(json_, part_); gone >= 0) part_ = part_.mid(0, gone);  // a row that is gone: its table
    listParts();
    fill();
}

bool KitView::showPart(const QStringList& part) {
    if (!::kit::partAt(part) || goneAt(json_, part) >= 0) return false;
    part_ = part;
    listParts();
    fill();
    return true;
}

void KitView::listParts() {
    std::vector<QStringList> wrong;
    for (const auto& p : check_.value("problems").toArray()) wrong.push_back(placeOf(p.toString()).part);
    changing_ = true;
    std::vector<QStringList> open;
    for (QTreeWidgetItemIterator i(parts_); *i; ++i) if ((*i)->isExpanded()) open.push_back(splitPath((*i)->data(0, Qt::UserRole)));
    const bool first = parts_->topLevelItemCount() == 0;
    parts_->clear();
    QTreeWidgetItem* now = nullptr;
    const std::function<void(QTreeWidgetItem*, const QStringList&, const QString&)> list = [&](QTreeWidgetItem* under, const QStringList& path, const QString& name) {
        bool row = false;
        const Part* p = ::kit::partAt(path, true, &row);
        const QJsonValue v = valueAt(json_, path);
        auto* i = under ? new QTreeWidgetItem(under) : new QTreeWidgetItem(parts_);
        i->setText(0, name);
        i->setData(0, Qt::UserRole, path);
        i->setToolTip(0, p->about);
        if (p->table && !row && v.isArray()) i->setText(1, QString::number(v.toArray().size()));
        i->setForeground(1, Theme::current().muted);
        if (v.isUndefined()) i->setForeground(0, Theme::current().muted);
        const auto within = [&](const QStringList& w) { return w.size() >= path.size() && w.mid(0, path.size()) == path && (!path.isEmpty() || w.isEmpty()); };
        if (std::any_of(wrong.begin(), wrong.end(), within)) i->setForeground(0, Theme::current().fail);
        const bool nested = std::any_of(p->fields.begin(), p->fields.end(), [](const Field& f) { return f.type == "part"; });
        if (p->table && !row) {
            if (nested) for (const auto& r : v.toArray()) list(i, path + QStringList{r.toObject().value(p->key).toString()}, r.toObject().value(p->key).toString());
        } else {
            for (const auto& f : p->fields)
                if (f.type == "part" && has(f, v.toObject().value("make").toString())) list(path.isEmpty() ? nullptr : i, path + QStringList{f.name}, f.title);
        }
        i->setExpanded(first ? path.size() < 2 && path != QStringList{"chip"} && path != QStringList{"checks"} && path != QStringList{"digital"} : std::find(open.begin(), open.end(), path) != open.end());
        if (path == part_) now = i;
    };
    list(nullptr, {}, "Process");
    if (now) {
        for (auto* p = now->parent(); p; p = p->parent()) p->setExpanded(true);
        parts_->setCurrentItem(now);
        parts_->scrollToItem(now);
    }
    changing_ = false;
}

// "layout.metals[2].min_width_um is missing": the part, the row and the field
KitView::Place KitView::placeOf(const QString& problem) const {
    static const QRegularExpression step("^([A-Za-z0-9_]+)(\\[(\\d+)\\])?$");
    Place at;
    QStringList words = problem.section(' ', 0, 0).split('.');
    for (int k = 0; k < words.size(); ++k) {
        const auto m = step.match(words[k]);
        bool row = false;
        const Part* over = ::kit::partAt(at.part, true, &row);  // under a table, not one of its rows, it is a field
        const Part* p = m.hasMatch() && !(over->table && !row) ? ::kit::partAt(at.part + QStringList{m.captured(1)}) : nullptr;
        if (!p) {
            if (m.hasMatch() && std::any_of(over->fields.begin(), over->fields.end(), [&](const Field& f) { return f.name == m.captured(1); })) at.field = m.captured(1);
            break;
        }
        at.part << m.captured(1);
        if (m.captured(3).isEmpty()) continue;
        const QString name = p->key.isEmpty() ? m.captured(3) : valueAt(json_, at.part).toArray().at(m.captured(3).toInt()).toObject().value(p->key).toString();
        const Field* field = nullptr;
        const QString next = words.value(k + 1).section('[', 0, 0);
        for (const auto& f : p->fields) if (f.name == next) field = &f;
        if (field && !name.isEmpty() && (field->type == "part" || !field->makes.isEmpty())) at.part << name;  // what only the row's own page shows
        else at.row = m.captured(3);
    }
    return at;
}

void KitView::go(const QString& problem) {
    const Place at = placeOf(problem);
    if (!showPart(at.part)) return;
    const auto fields = shownFields(*::kit::partAt(part_), isForm(), valueAt(json_, part_));
    int field = 0;
    for (int k = 0; k < int(fields.size()); ++k) if (fields[k]->name == at.field) field = k;
    table_->setFocus();
    if (isForm()) table_->setCurrentCell(field, 1);
    else table_->setCurrentCell(at.row.isEmpty() ? 0 : at.row.toInt(), field);
}

void KitView::fill() {
    const Theme& theme = Theme::current();
    bool row = false;
    const Part* p = ::kit::partAt(part_, true, &row);
    const bool form = isForm();
    const QJsonValue all = valueAt(json_, part_);
    const auto fields = shownFields(*p, form, all);
    QString title = p->title;
    if (!part_.isEmpty() && !row)
        for (const auto& f : ::kit::partAt(part_.mid(0, part_.size() - 1))->fields) if (f.name == part_.last()) title = f.title;
    for (int k = 1; k < part_.size(); ++k)  // a device's part says whose it is
        if (bool named = false; ::kit::partAt(part_.mid(0, k), true, &named), named) title = part_[k - 1] + ": " + title;
    partTitle_->setText(row ? part_.last() : title);
    partAbout_->setText(p->about);
    const int wasRow = table_->currentRow(), wasColumn = table_->currentColumn();
    const QString was = table_->property("part").toString(), is = part_.join('/');
    std::map<QString, QString> wrong;  // by row/field
    for (const auto& v : check_.value("problems").toArray())
        if (const Place at = placeOf(v.toString()); at.part == part_) wrong[at.row + "/" + at.field] = v.toString();
    std::map<QString, QColor> colors;
    for (const auto& l : valueAt(json_, {"layout", "layers"}).toArray()) colors[l.toObject().value("name").toString()] = QColor(l.toObject().value("color").toString());

    const QSignalBlocker quiet(table_);
    adds_ = !form && editable();
    table_->clear();
    table_->setShowGrid(!form);
    table_->setEditTriggers(editable() ? QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed | QAbstractItemView::AnyKeyPressed : QAbstractItemView::NoEditTriggers);
    const auto put = [&](int r, int c, const Field& f, const QJsonValue& value, const QJsonValue& own, bool locked) {
        const QString text = shownAs(f, value);
        auto* i = new QTableWidgetItem(text);
        i->setData(Qt::UserRole, text);
        const bool theirs = !from_.isEmpty() && own.isUndefined() && !value.isUndefined();
        i->setToolTip(theirs ? "From " + from_ : f.about);
        if (theirs) i->setForeground(theme.muted);
        if (f.type == "number") i->setTextAlignment(Qt::AlignVCenter | (form ? Qt::AlignLeft : Qt::AlignRight));
        if (f.type == "color" && QColor(text).isValid()) i->setIcon(swatch(QColor(text)));
        if ((f.type == "layer" || f.type == "metal") && colors.count(text)) i->setIcon(swatch(colors[text]));
        if (part_ == QStringList{"layout", "layers"} && f.name == "name" && colors.count(text)) i->setIcon(swatch(colors[text]));
        const auto bad = wrong.find((form ? QString() : QString::number(r)) + "/" + f.name);
        if (bad != wrong.end()) {
            i->setData(Qt::UserRole + 1, bad->second);
            i->setToolTip(bad->second);
            i->setForeground(theme.fail);
            QColor tint = theme.fail;
            tint.setAlpha(50);
            i->setBackground(tint);
            if (text.isEmpty()) i->setText("missing");
        }
        i->setFlags(locked ? Qt::ItemIsSelectable | Qt::ItemIsEnabled : Qt::ItemIsSelectable | Qt::ItemIsEnabled | Qt::ItemIsEditable);
        table_->setItem(r, c, i);
    };
    if (form) {
        table_->setColumnCount(3);
        table_->setRowCount(int(fields.size()));
        table_->setHorizontalHeaderLabels({"Field", "Value", "What it is"});
        const QJsonValue mine = valueAt(own_, part_);
        for (int r = 0; r < int(fields.size()); ++r) {
            const Field& f = *fields[r];
            auto* name = new QTableWidgetItem(label(f.name));
            name->setToolTip(f.name);
            name->setFlags(Qt::ItemIsEnabled);
            auto* about = new QTableWidgetItem(f.about);
            about->setToolTip(f.about);
            about->setForeground(theme.muted);
            about->setFlags(Qt::ItemIsEnabled);
            table_->setItem(r, 0, name);
            table_->setItem(r, 2, about);
            const bool known = row && f.name == ::kit::partAt(part_.mid(0, part_.size() - 1))->key && valueAt(own_, part_).isUndefined();
            put(r, 1, f, all.toObject().value(f.name), mine.toObject().value(f.name), !editable() || f.fixed || known);
        }
        table_->resizeColumnToContents(0);
        table_->resizeColumnToContents(1);
        table_->setColumnWidth(1, std::clamp(table_->columnWidth(1) + 24, 220, 460));
        table_->horizontalHeader()->setStretchLastSection(true);
    } else {
        QStringList heads;
        for (const Field* f : fields) heads << label(f->name);
        const QJsonArray rows = all.toArray(), mine = valueAt(own_, part_).toArray();
        table_->setColumnCount(int(fields.size()));
        table_->setRowCount(int(rows.size()) + (adds_ ? 1 : 0));
        table_->setHorizontalHeaderLabels(heads);
        for (int c = 0; c < int(fields.size()); ++c) {
            const Field& f = *fields[c];
            table_->horizontalHeaderItem(c)->setToolTip(f.about + "  (" + f.name + ")");
            for (int r = 0; r < rows.size(); ++r) {
                const QJsonObject own = p->key.isEmpty() ? (mine == rows ? rows[r].toObject() : QJsonObject()) : rowOf(mine, p->key, rows[r].toObject().value(p->key).toString());
                put(r, c, f, rows[r].toObject().value(f.name), own.value(f.name), !editable() || (f.name == p->key && own.isEmpty()));
            }
            if (!adds_) continue;
            const bool first = p->key.isEmpty() ? c == 0 : f.name == p->key;
            auto* i = new QTableWidgetItem(first ? "add…" : "");
            i->setForeground(theme.muted);
            i->setFlags(first ? Qt::ItemIsSelectable | Qt::ItemIsEnabled | Qt::ItemIsEditable : Qt::ItemIsEnabled);
            table_->setItem(int(rows.size()), c, i);
        }
        table_->horizontalHeader()->setStretchLastSection(false);
        table_->resizeColumnsToContents();
        for (int c = 0; c < table_->columnCount(); ++c) table_->setColumnWidth(c, std::clamp(table_->columnWidth(c) + 10, 70, 320));
    }
    table_->setProperty("part", is);
    if (was == is && wasRow >= 0) table_->setCurrentCell(std::min(wasRow, table_->rowCount() - 1), wasColumn);
    if (was != is) say(form ? "" : editable() ? "Double-click a value to change it. The last row adds one." : "", false);
    else if (message_->styleSheet().size()) say("", false);
    enable();
}

void KitView::enable() {
    const bool list = !isForm() && editable();
    const int row = table_->currentRow(), rows = table_->rowCount() - (adds_ ? 1 : 0);
    const Field* f = fieldAt(row, table_->currentColumn());
    add_->setEnabled(list);
    take_->setEnabled(list && row >= 0 && row < rows);
    up_->setEnabled(list && row > 0 && row < rows);
    down_->setEnabled(list && row >= 0 && row + 1 < rows);
    clear_->setEnabled(editable() && f && !f->fixed && !(list && row >= rows));
    color_->setEnabled(editable() && f && f->type == "color" && !(list && row >= rows));
    undoAction_->setEnabled(!undo_.empty());
    redoAction_->setEnabled(!redo_.empty());
}

void KitView::form(const char* command, const QJsonObject& prefill) {
    CommandForm f(*session_.registry().find(command), prefill, this);
    QJsonObject args;
    QString error;
    if (f.exec() != QDialog::Accepted || !f.arguments(&args, &error)) return;
    const cmd::Result r = session_.call(command, args);
    if (!r.ok) say(r.error);
    else if (QString(command) == "kit_create") session_.call("kit_view", {{"kit", args["kit"]}});
    else say("Its devices are in the library " + r.value.toObject()["library"].toString() + ".", false);
}

QJsonObject KitView::shown() const {
    QJsonArray part;
    for (const QString& p : part_) part.append(p);
    const Part* p = ::kit::partAt(part_);
    QJsonArray fields;
    for (const Field* f : shownFields(*p, isForm(), valueAt(json_, part_))) fields.append(f->name);
    const QJsonValue v = valueAt(json_, part_);
    return {{"kit", kit_}, {"part", part}, {"title", partTitle_->text()}, {"fields", fields}, {"value", v.isUndefined() ? QJsonValue() : v}, {"changeable", editable()}, {"problems", check_.value("problems")}, {"undo", int(undo_.size())}, {"redo", int(redo_.size())}};
}

}  // namespace app
