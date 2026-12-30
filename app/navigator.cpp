#include "app/navigator.h"

#include "app/empty_hint.h"
#include "app/icons.h"
#include "app/theme.h"
#include "oadb/project_store.h"

#include <QHeaderView>
#include <QJsonArray>
#include <QLineEdit>
#include <QMenu>
#include <QSet>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace app {

namespace {
enum Role { kLib = Qt::UserRole, kCell, kView, kHistory, kRoot, kKind, kPath };

QString pathOf(const QTreeWidgetItem* i) {
    const QString root = i->data(0, kRoot).toString();
    const QString path = i->data(0, kPath).toString();
    if (!root.isEmpty() || !path.isEmpty()) return root + ":" + i->data(0, kKind).toString() + ":" + path;
    return i->data(0, kLib).toString() + "/" + i->data(0, kCell).toString() + "/" + i->data(0, kView).toString() + "/" + i->data(0, kHistory).toString();
}

QTreeWidgetItem* node(QTreeWidgetItem* parent, QTreeWidget* tree, const QString& text, const QString& icon, const QString& lib,
                      const QString& cell = {}, const QString& view = {}, const QString& history = {}) {
    auto* i = parent ? new QTreeWidgetItem(parent) : new QTreeWidgetItem(tree);
    i->setText(0, text);
    i->setIcon(0, icons::get(icon));
    i->setData(0, kLib, lib);
    i->setData(0, kCell, cell);
    i->setData(0, kView, view);
    i->setData(0, kHistory, history);
    return i;
}

QTreeWidgetItem* metaNode(QTreeWidgetItem* parent, const QString& text, const QString& icon, const QString& root,
                          const QString& kind, const QString& path) {
    auto* i = new QTreeWidgetItem(parent);
    i->setText(0, text);
    i->setIcon(0, icons::get(icon));
    i->setData(0, kRoot, root);
    i->setData(0, kKind, kind);
    i->setData(0, kPath, path);
    return i;
}

void collectExpanded(QTreeWidgetItem* i, QSet<QString>& open) {
    if (i->isExpanded()) open.insert(pathOf(i));
    for (int k = 0; k < i->childCount(); ++k) collectExpanded(i->child(k), open);
}

void restoreExpanded(QTreeWidget* tree, QTreeWidgetItem* i, const QSet<QString>& open, const QString& current) {
    const QString p = pathOf(i);
    if (open.contains(p)) i->setExpanded(true);
    if (!current.isEmpty() && p == current) tree->setCurrentItem(i);
    for (int k = 0; k < i->childCount(); ++k) restoreExpanded(tree, i->child(k), open, current);
}

QString iconForCategory(const std::string& category) {
    if (category == "implementation") return "implement";
    if (category == "simulation") return "maestro";
    if (category == "testing") return "test";
    if (category == "verification") return "verify";
    return "design";
}

QString qs(const std::string& s) { return QString::fromStdString(s); }
}  // namespace

Navigator::Navigator(Session& session, Mode mode, Actions actions, QWidget* parent)
    : QWidget(parent), session_(session), mode_(mode), actions_(std::move(actions)) {
    setObjectName("navigator");
    setAttribute(Qt::WA_StyledBackground);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    filter_ = new QLineEdit(this);
    filter_->setPlaceholderText(mode == Mode::Design ? "Filter libraries, cells and views" : "Filter simulations");
    filter_->setClearButtonEnabled(true);
    tree_ = new QTreeWidget(this);
    tree_->setHeaderHidden(true);
    new EmptyHint(tree_, mode_ == Mode::Design ? "No libraries yet. A right click makes one, or brings in a process: File > Install PDK… gives you its transistors to draw with." : "No simulations yet. Open a schematic and choose Simulation > Set Up Simulation.");
    tree_->setIconSize({16, 16});
    tree_->setIndentation(14);
    tree_->setContextMenuPolicy(Qt::CustomContextMenu);
    layout->addWidget(filter_);
    layout->addWidget(tree_, 1);
    connect(filter_, &QLineEdit::textChanged, this, [this] { applyFilter(); });
    connect(tree_, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* i) {
        if (!i->data(0, kView).toString().isEmpty())
            actions_.open(i->data(0, kLib).toString(), i->data(0, kCell).toString(), i->data(0, kView).toString(), i->data(0, kHistory).toString());
    });
    connect(tree_, &QWidget::customContextMenuRequested, this, &Navigator::contextMenu);
    connect(&session_, &Session::changed, this, &Navigator::onSessionChanged);
    connect(Theme::notifier(), SIGNAL(changed()), this, SLOT(refresh()));
    refresh();
}

Navigator::~Navigator() {
    if (projectStore_ && storeListenerId_ != 0) projectStore_->removeChangeListener(storeListenerId_);
}

bool Navigator::isReferenceLibrary(const QString& name) {
    return oadb::ProjectStore::isReferenceLibraryName(name);
}

void Navigator::setProjectStore(oadb::ProjectStore* store) {
    if (projectStore_ == store) return;
    if (projectStore_ && storeListenerId_ != 0) {
        projectStore_->removeChangeListener(storeListenerId_);
        storeListenerId_ = 0;
    }
    projectStore_ = store;
    firstStoreLoad_ = true;
    if (projectStore_) {
        filter_->setPlaceholderText(mode_ == Mode::Design ? "Filter libraries, designs, HDL and types" : "Filter simulations");
        storeListenerId_ = projectStore_->addChangeListener([this](oadb::ChangeKind kind) {
            if (mode_ == Mode::Design) refreshStoreSection(kind);
            else if (kind == oadb::ChangeKind::All || kind == oadb::ChangeKind::Libraries || kind == oadb::ChangeKind::Designs) refreshLegacy();
        });
    } else {
        filter_->setPlaceholderText(mode_ == Mode::Design ? "Filter libraries, cells and views" : "Filter simulations");
    }
    refresh();
}

void Navigator::setFilter(const QString& text) { filter_->setText(text); }

bool Navigator::select(const QString& library, const QString& cell, const QString& view) {
    QStringList want{library};
    if (!cell.isEmpty()) want << cell;
    if (!view.isEmpty()) want << view;
    QTreeWidgetItem* searchRoot = nullptr;
    if (projectStore_ && mode_ == Mode::Design) {
        for (int k = 0; k < tree_->topLevelItemCount(); ++k) {
            QTreeWidgetItem* top = tree_->topLevelItem(k);
            if (top->data(0, kRoot).toString() == "libraries") {
                searchRoot = top;
                break;
            }
        }
        if (!searchRoot) return false;
    }
    const std::function<QTreeWidgetItem*(QTreeWidgetItem*, int)> find = [&](QTreeWidgetItem* at, int depth) -> QTreeWidgetItem* {
        for (int k = 0; k < (at ? at->childCount() : tree_->topLevelItemCount()); ++k) {
            QTreeWidgetItem* i = at ? at->child(k) : tree_->topLevelItem(k);
            if (i->text(0) != want[depth]) continue;
            if (depth + 1 == want.size()) return i;
            if (QTreeWidgetItem* below = find(i, depth + 1)) return below;
        }
        return nullptr;
    };
    QTreeWidgetItem* item = find(searchRoot, 0);
    if (!item) return false;
    for (QTreeWidgetItem* up = item->parent(); up; up = up->parent()) up->setExpanded(true);
    tree_->setCurrentItem(item);
    return true;
}

QJsonObject Navigator::selection() const {
    QJsonObject o;
    if (const auto* i = tree_->currentItem()) {
        for (const auto& [key, role] : {std::pair{"library", kLib}, {"cell", kCell}, {"view", kView}})
            if (const QString v = i->data(0, role).toString(); !v.isEmpty()) o.insert(key, v);
        if (o.isEmpty()) {
            for (const auto& [key, role] : {std::pair{"root", kRoot}, {"kind", kKind}, {"path", kPath}})
                if (const QString v = i->data(0, role).toString(); !v.isEmpty()) o.insert(key, v);
        }
    }
    return o;
}

void Navigator::onSessionChanged() {
    if (projectStore_) return;  // Shell refreshes projectStore_, which notifies us with the updated store
    refresh();
}

void Navigator::refresh() {
    if (projectStore_ && mode_ == Mode::Design) refreshStoreAll();
    else refreshLegacy();
}

void Navigator::refreshLegacy() {
    // Keep what is expanded and selected across the rebuild
    QSet<QString> open;
    const QString current = tree_->currentItem() ? pathOf(tree_->currentItem()) : QString();
    for (int k = 0; k < tree_->topLevelItemCount(); ++k) collectExpanded(tree_->topLevelItem(k), open);
    const bool first = tree_->topLevelItemCount() == 0;

    tree_->clear();
    for (const auto& l : session_.call("workspace_libraries").value.toArray()) {
        const QString lib = l.toString();
        QTreeWidgetItem* libItem = mode_ == Mode::Design ? node(nullptr, tree_, lib, "library", lib) : nullptr;
        // One call a library: a navigator refreshes after every write, and the PDK's libraries hold a thousand cells
        const QJsonObject all = session_.call("library_views", {{"library", lib}}).value.toObject();
        for (auto c = all.begin(); c != all.end(); ++c) {
            const QString cell = c.key();
            QTreeWidgetItem* cellItem = mode_ == Mode::Design ? node(libItem, tree_, cell, "cell", lib, cell) : nullptr;
            for (const auto& v : c.value().toArray()) {
                const QJsonObject vo = v.toObject();
                const QString view = vo.value("view").toString(), type = vo.value("type").toString();
                if (mode_ == Mode::Design) {
                    node(cellItem, tree_, view, type, lib, cell, view);
                } else if (type == "maestro" || type == "verifier") {
                    auto* item = node(nullptr, tree_, cell + " " + view, type, lib, cell, view);
                    item->setToolTip(0, lib + "/" + cell + "/" + view);
                    for (const auto& h : session_.call("ade_history_list", {{"library", lib}, {"cell", cell}, {"view", view}}).value.toArray())
                        node(item, tree_, h.toString(), "waveform", lib, cell, view, h.toString());
                }
            }
        }
    }
    const std::function<void(QTreeWidgetItem*)> restore = [&](QTreeWidgetItem* i) {
        const QString p = pathOf(i);
        const bool isLib = i->parent() == nullptr && mode_ == Mode::Design;
        // Keep reference/built-in libraries (e.g. analogLib) collapsed on initial load so user libraries stay visible.
        const bool defaultOpen = first && isLib && !isReferenceLibrary(i->data(0, kLib).toString());
        if (open.contains(p) || defaultOpen) i->setExpanded(true);
        if (!current.isEmpty() && p == current) tree_->setCurrentItem(i);
        for (int k = 0; k < i->childCount(); ++k) restore(i->child(k));
    };
    for (int k = 0; k < tree_->topLevelItemCount(); ++k) restore(tree_->topLevelItem(k));
    applyFilter();
}

QTreeWidgetItem* Navigator::ensureRoot(const QString& rootKey, const QString& label, const QString& icon) {
    for (int k = 0; k < tree_->topLevelItemCount(); ++k) {
        QTreeWidgetItem* top = tree_->topLevelItem(k);
        if (top->data(0, kRoot).toString() == rootKey) {
            top->setText(0, label);
            top->setIcon(0, icons::get(icon));
            return top;
        }
    }
    auto* root = new QTreeWidgetItem(tree_);
    root->setText(0, label);
    root->setIcon(0, icons::get(icon));
    root->setData(0, kRoot, rootKey);
    root->setData(0, kKind, "root");
    root->setData(0, kPath, rootKey);
    return root;
}

void Navigator::populateRoot(QTreeWidgetItem* rootItem, const QString& rootKey, bool applyDefaultExpand) {
    if (!projectStore_ || !rootItem) return;
    QSet<QString> open;
    QString current;
    const bool rootWasExpanded = rootItem->isExpanded();
    if (tree_->currentItem()) {
        for (QTreeWidgetItem* up = tree_->currentItem(); up; up = up->parent()) {
            if (up == rootItem) {
                current = pathOf(tree_->currentItem());
                break;
            }
        }
    }
    for (int k = 0; k < rootItem->childCount(); ++k) collectExpanded(rootItem->child(k), open);
    while (rootItem->childCount() > 0) delete rootItem->takeChild(0);

    if (rootKey == "libraries") {
        for (const auto& lib : projectStore_->libraries()) {
            const QString libName = qs(lib.name);
            auto* libItem = node(rootItem, tree_, lib.error.empty() ? libName : libName + " [error]", "library", libName);
            if (!lib.error.empty()) libItem->setToolTip(0, qs(lib.error));
            for (const auto& cell : lib.cells) {
                const QString cellName = qs(cell.name);
                auto* cellItem = node(libItem, tree_, cellName, "cell", libName, cellName);
                for (const auto& view : cell.views) {
                    const QString viewName = qs(view.name), viewType = qs(view.type);
                    node(cellItem, tree_, viewName, viewType, libName, cellName, viewName);
                }
            }
            if (applyDefaultExpand) libItem->setExpanded(!lib.reference);
            else if (open.contains(pathOf(libItem))) libItem->setExpanded(true);
            for (int k = 0; k < libItem->childCount(); ++k) restoreExpanded(tree_, libItem->child(k), open, current);
            if (!current.isEmpty() && pathOf(libItem) == current) tree_->setCurrentItem(libItem);
        }
        rootItem->setExpanded(applyDefaultExpand ? true : rootWasExpanded);
    } else if (rootKey == "designs") {
        for (const auto& grp : projectStore_->designs()) {
            const QString grpLabel = qs(grp.category) + "/" + qs(grp.name);
            auto* grpItem = metaNode(rootItem, grpLabel, iconForCategory(grp.category), "designs", "design", grpLabel);
            for (const auto& run : grp.runs) {
                QString text = qs(run.name);
                if (!run.state.empty()) text += " (" + qs(run.state) + ")";
                auto* runItem = metaNode(grpItem, text, run.category == "simulation" ? "waveform" : iconForCategory(run.category),
                                         "designs", "run", qs(run.path));
                QStringList tips;
                if (!run.summary.empty()) tips << qs(run.summary);
                if (!run.timestamp.empty()) tips << qs(run.timestamp);
                if (!run.error.empty()) tips << ("Error: " + qs(run.error));
                if (!tips.isEmpty()) runItem->setToolTip(0, tips.join("\n"));
            }
            restoreExpanded(tree_, grpItem, open, current);
        }
        rootItem->setExpanded(applyDefaultExpand ? !projectStore_->designs().empty() : rootWasExpanded);
    } else if (rootKey == "hdl_libraries") {
        for (const auto& grp : projectStore_->hdlLibraries()) {
            const QString grpPath = qs(grp.sourceRoot) + "/" + qs(grp.name);
            const QString label = grp.error.empty() ? grpPath : grpPath + " [error]";
            auto* grpItem = metaNode(rootItem, label, "rtl", "hdl_libraries", "hdl_library", grpPath);
            QStringList grpTips;
            if (!grp.top.empty()) grpTips << ("top: " + qs(grp.top));
            if (!grp.platform.empty()) grpTips << ("platform: " + qs(grp.platform));
            if (!grp.error.empty()) grpTips << ("Error: " + qs(grp.error));
            if (!grpTips.isEmpty()) grpItem->setToolTip(0, grpTips.join("\n"));
            for (const auto& fe : grp.files) {
                const QString fp = qs(fe.path);
                const QString leaf = fp.section('/', -1);
                const QString text = fe.error.empty() ? leaf + " (" + qs(fe.role) + ")" : leaf + " [missing]";
                auto* fileItem = metaNode(grpItem, text, fe.role == "testbench" ? "test" : "rtl", "hdl_libraries", "hdl_file", fp);
                fileItem->setToolTip(0, fe.error.empty() ? fp : fp + "\nError: " + qs(fe.error));
            }
            restoreExpanded(tree_, grpItem, open, current);
        }
        rootItem->setExpanded(applyDefaultExpand ? !projectStore_->hdlLibraries().empty() : rootWasExpanded);
    } else if (rootKey == "object_types") {
        for (const auto& ot : projectStore_->objectTypes()) {
            const QString kind = qs(ot.kind);
            auto* otItem = metaNode(rootItem, kind + " (" + qs(ot.category) + ")", kind, "object_types", "object_type", "object_types/" + kind);
            QStringList tips;
            if (!ot.description.empty()) tips << qs(ot.description);
            if (!ot.extensions.empty()) {
                QStringList exts;
                for (const auto& e : ot.extensions) exts << qs(e);
                tips << ("extensions: " + exts.join(", "));
            }
            if (!ot.actions.empty()) {
                QStringList acts;
                for (const auto& a : ot.actions) acts << qs(a);
                tips << ("actions: " + acts.join(", "));
            }
            otItem->setToolTip(0, tips.join("\n"));
        }
        rootItem->setExpanded(applyDefaultExpand ? false : rootWasExpanded);
    }
    if (!current.isEmpty() && pathOf(rootItem) == current) tree_->setCurrentItem(rootItem);
}

void Navigator::refreshStoreAll() {
    if (!projectStore_) return;
    if (firstStoreLoad_) tree_->clear();
    const bool applyDefault = firstStoreLoad_;
    populateRoot(ensureRoot("libraries", "Libraries", "library"), "libraries", applyDefault);
    populateRoot(ensureRoot("designs", "Designs", "implement"), "designs", applyDefault);
    populateRoot(ensureRoot("hdl_libraries", "HDL Libraries", "rtl"), "hdl_libraries", applyDefault);
    populateRoot(ensureRoot("object_types", "Object Types", "view"), "object_types", applyDefault);
    firstStoreLoad_ = false;
    applyFilter();
}

void Navigator::refreshStoreSection(oadb::ChangeKind kind) {
    if (!projectStore_) return;
    if (firstStoreLoad_ || kind == oadb::ChangeKind::All) {
        refreshStoreAll();
        return;
    }
    switch (kind) {
        case oadb::ChangeKind::Libraries:
            populateRoot(ensureRoot("libraries", "Libraries", "library"), "libraries", false);
            break;
        case oadb::ChangeKind::Designs:
            populateRoot(ensureRoot("designs", "Designs", "implement"), "designs", false);
            break;
        case oadb::ChangeKind::Hdl:
            populateRoot(ensureRoot("hdl_libraries", "HDL Libraries", "rtl"), "hdl_libraries", false);
            break;
        case oadb::ChangeKind::ObjectTypes:
            populateRoot(ensureRoot("object_types", "Object Types", "view"), "object_types", false);
            break;
        case oadb::ChangeKind::All:
            break;
    }
    applyFilter();
}

void Navigator::applyFilter() {
    const QString q = filter_->text().trimmed();
    const std::function<bool(QTreeWidgetItem*)> apply = [&](QTreeWidgetItem* i) {
        bool any = q.isEmpty() || i->text(0).contains(q, Qt::CaseInsensitive);
        const bool self = any;
        for (int k = 0; k < i->childCount(); ++k) {
            // a matching cell shows all its views; otherwise only matching children stay
            const bool child = apply(i->child(k));
            if (self) i->child(k)->setHidden(false);
            any = any || child;
        }
        i->setHidden(!any);
        if (!q.isEmpty() && any && !self) i->setExpanded(true);
        return any;
    };
    for (int k = 0; k < tree_->topLevelItemCount(); ++k) apply(tree_->topLevelItem(k));
}

void Navigator::contextMenu(const QPoint& at) {
    QMenu menu(this);
    const QJsonObject s = [&] {
        if (auto* i = tree_->itemAt(at)) tree_->setCurrentItem(i);
        else tree_->setCurrentItem(nullptr);
        return selection();
    }();
    const bool hasLib = s.contains("library"), hasCell = s.contains("cell"), hasView = s.contains("view");
    if (mode_ == Mode::Design) {
        if (hasLib && actions_.create)
            for (const auto& [text, type] : kNewViews) menu.addAction(QString("New %1…").arg(text), this, [this, s, type = QString(type)] { actions_.create(type, s); });
        if (hasLib) menu.addSeparator();
        menu.addAction("Create library…", this, [this] { actions_.form("library_create", {}); });
        if (hasLib) menu.addAction("Create cell…", this, [this, s] { actions_.form("cell_create", s); });
        if (hasLib && !hasCell) menu.addAction("Attach Process…", this, [this, s] { actions_.form("layout_tech_set", s); });
        if (hasCell) menu.addAction("Create view…", this, [this, s] { actions_.form("view_create", s); });
        if (hasCell && !hasView) {
            menu.addSeparator();
            menu.addAction("Copy cell…", this, [this, s] { actions_.form("cell_copy", s); });
            menu.addAction("Rename cell…", this, [this, s] { actions_.form("cell_rename", s); });
            menu.addAction("Delete cell…", this, [this, s] { actions_.form("cell_delete", s); });
        }
        if (hasView) {
            menu.addSeparator();
            menu.addAction("Copy view…", this, [this, s] { actions_.form("view_copy", s); });
            menu.addAction("Delete view…", this, [this, s] { actions_.form("view_delete", s); });
        }
    }
    if (hasView) {
        const QString lib = s.value("library").toString(), cell = s.value("cell").toString(), view = s.value("view").toString();
        menu.insertAction(menu.actions().value(0), menu.addAction("Open", this, [this, lib, cell, view] { actions_.open(lib, cell, view, {}); }));
    }
    if (!menu.isEmpty()) menu.exec(tree_->viewport()->mapToGlobal(at));
}

}  // namespace app
