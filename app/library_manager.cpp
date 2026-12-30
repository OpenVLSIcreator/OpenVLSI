#include "app/library_manager.h"
#include "app/icons.h"
#include "app/ui_commands.h"
#include "oadb/project_store.h"

#include <QEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QSet>
#include <QTabBar>
#include <QTabWidget>
#include <QToolBar>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <functional>

namespace app {

namespace {
enum TreeRole { kLib = Qt::UserRole, kCell, kView, kRoot, kKind, kPath };

QListWidget* column(QHBoxLayout* row, const QString& title, QWidget* parent) {
    auto* box = new QVBoxLayout;
    box->addWidget(new QLabel("<b>" + title + "</b>", parent));
    auto* list = new QListWidget(parent);
    box->addWidget(list);
    row->addLayout(box);
    return list;
}

QString qs(const std::string& s) { return QString::fromStdString(s); }

QString itemKey(const QTreeWidgetItem* i) {
    const QString root = i->data(0, kRoot).toString();
    if (!root.isEmpty()) return root + ":" + i->data(0, kKind).toString() + ":" + i->data(0, kPath).toString();
    return i->data(0, kLib).toString() + "/" + i->data(0, kCell).toString() + "/" + i->data(0, kView).toString();
}

void collectExpanded(QTreeWidgetItem* i, QSet<QString>& open) {
    if (i->isExpanded()) open.insert(itemKey(i));
    for (int k = 0; k < i->childCount(); ++k) collectExpanded(i->child(k), open);
}

void restoreExpanded(QTreeWidgetItem* i, const QSet<QString>& open) {
    if (open.contains(itemKey(i))) i->setExpanded(true);
    for (int k = 0; k < i->childCount(); ++k) restoreExpanded(i->child(k), open);
}

QString iconForCategory(const std::string& category) {
    if (category == "implementation") return "implement";
    if (category == "simulation") return "maestro";
    if (category == "testing") return "test";
    if (category == "verification") return "verify";
    return "design";
}
}  // namespace

LibraryManager::LibraryManager(Session& session, QWidget* parent) : QWidget(parent, Qt::Window), session_(session) {
    setWindowTitle("Library Manager");
    auto* outer = new QVBoxLayout(this);
    auto* bar = new QToolBar(this);
    outer->addWidget(bar);

    tabs_ = new QTabWidget(this);
    tabs_->setDocumentMode(true);
    auto* columnsPage = new QWidget(tabs_);
    auto* row = new QHBoxLayout(columnsPage);
    row->setContentsMargins(0, 0, 0, 0);
    libs_ = column(row, "Library", columnsPage);
    cells_ = column(row, "Cell", columnsPage);
    views_ = column(row, "View", columnsPage);
    tabs_->addTab(columnsPage, "Libraries");

    projectTree_ = new QTreeWidget(tabs_);
    projectTree_->setHeaderHidden(true);
    projectTree_->setIconSize({16, 16});
    projectTree_->setIndentation(14);
    tabs_->addTab(projectTree_, "Project Tree");
    tabs_->tabBar()->hide();
    outer->addWidget(tabs_);

    // the dialogs gather names; the actions run the commands
    bar->addAction("New Library…", this, [this] {
        const QString name = QInputDialog::getText(this, "New Library", "Library name:");
        if (name.isEmpty()) return;
        const QString dir = QFileInfo(session_.workspaceFile()).absolutePath();
        const QString path = QFileDialog::getSaveFileName(this, "Library file", dir + "/" + name + ".oalib", "Libraries (*.oalib)");
        if (!path.isEmpty()) createLibrary(name, path);
    });
    bar->addAction("Define Library…", this, [this] {
        const QString path = QFileDialog::getOpenFileName(this, "Library file", {}, "Libraries (*.oalib)");
        if (path.isEmpty()) return;
        const QString name = QInputDialog::getText(this, "Define Library", "Library name:", QLineEdit::Normal, QFileInfo(path).baseName());
        if (!name.isEmpty()) defineLibrary(name, path);
    });
    bar->addSeparator();
    bar->addAction("New Cell…", this, [this] {
        const QString name = QInputDialog::getText(this, "New Cell", "Cell name in " + selectedLibrary() + ":");
        if (!name.isEmpty()) createCell(name);
    });
    bar->addAction("New View…", this, [this] {
        const QString name = QInputDialog::getText(this, "New View", "View name:", QLineEdit::Normal, "schematic");
        if (name.isEmpty()) return;
        bool ok = false;
        const QString type = QInputDialog::getItem(this, "New View", "Type:", {"schematic", "symbol", "config", "maestro", "veriloga"}, 0, false, &ok);
        if (ok) createView(name, type);
    });
    bar->addAction("Copy…", this, [this] {
        const QString to = QInputDialog::getText(this, "Copy Cell", "Name for the copy of " + selectedCell() + ":", QLineEdit::Normal, selectedCell() + "_copy");
        if (!to.isEmpty()) copyCell(to);
    });
    bar->addAction("Rename…", this, [this] {
        const QString to = QInputDialog::getText(this, "Rename Cell", "New name for " + selectedCell() + ":", QLineEdit::Normal, selectedCell());
        if (!to.isEmpty() && to != selectedCell()) renameCell(to);
    });
    bar->addAction("Delete", this, [this] {
        const QString what = selectedView().isEmpty() ? "cell " + selectedCell() : "view " + selectedCell() + "/" + selectedView();
        if (QMessageBox::question(this, "Delete", "Delete " + what + "? (Undo brings it back)") == QMessageBox::Yes) deleteSelected();
    });
    bar->addSeparator();
    bar->addAction("Undo", this, [this] { undo(); });
    bar->addAction("Redo", this, [this] { redo(); });
    bindActions(this, {{"New Library…", "library_create"}, {"Define Library…", "library_define"}, {"New Cell…", "cell_create"}, {"New View…", "view_create"}, {"Copy…", "cell_copy"}, {"Rename…", "cell_rename"},
                       {"Delete", "cell_delete"}, {"Undo", "edit_undo"}, {"Redo", "edit_redo"}});

    connect(libs_, &QListWidget::currentTextChanged, this, [this] { if (!filling_) fillCells(); });
    connect(cells_, &QListWidget::currentTextChanged, this, [this] { if (!filling_) fillViews(); });
    connect(views_, &QListWidget::itemDoubleClicked, this, [this] { openSelected(); });
    connect(projectTree_, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* item) {
        const QString view = item->data(0, kView).toString();
        if (!view.isEmpty())
            session_.call("editor_open", {{"library", item->data(0, kLib).toString()}, {"cell", item->data(0, kCell).toString()}, {"view", view}});
    });
    connect(&session_, &Session::changed, this, &LibraryManager::refresh);
    resize(640, 420);
    refresh();
}

LibraryManager::~LibraryManager() {
    if (projectStore_ && storeListenerId_ != 0) projectStore_->removeChangeListener(storeListenerId_);
}

bool LibraryManager::isReferenceLibrary(const QString& name) {
    return oadb::ProjectStore::isReferenceLibraryName(name);
}

void LibraryManager::setProjectStore(oadb::ProjectStore* store) {
    if (projectStore_ == store) return;
    if (projectStore_ && storeListenerId_ != 0) {
        projectStore_->removeChangeListener(storeListenerId_);
        storeListenerId_ = 0;
    }
    projectStore_ = store;
    firstStoreLoad_ = true;
    if (projectStore_) {
        tabs_->tabBar()->show();
        storeListenerId_ = projectStore_->addChangeListener([this](oadb::ChangeKind kind) { refreshProjectSection(kind); });
        refreshProjectAll();
    } else {
        tabs_->setCurrentIndex(0);
        tabs_->tabBar()->hide();
        projectTree_->clear();
    }
}

bool LibraryManager::isLibraryExpanded(const QString& name) const {
    for (int k = 0; k < projectTree_->topLevelItemCount(); ++k) {
        const QTreeWidgetItem* root = projectTree_->topLevelItem(k);
        if (root->data(0, kRoot).toString() != "libraries") continue;
        for (int j = 0; j < root->childCount(); ++j) {
            const QTreeWidgetItem* lib = root->child(j);
            if (lib->data(0, kLib).toString() == name) return lib->isExpanded();
        }
    }
    return false;
}

void LibraryManager::changeEvent(QEvent* e) {
    if (e->type() == QEvent::ActivationChange && isActiveWindow()) refresh();  // another process may have written
    QWidget::changeEvent(e);
}

QStringList LibraryManager::items(const QListWidget* w) {
    QStringList out;
    for (int i = 0; i < w->count(); ++i) out << w->item(i)->text();
    return out;
}

QString LibraryManager::current(const QListWidget* w) { return w->currentItem() ? w->currentItem()->text() : QString(); }

QString LibraryManager::selectedLibrary() const { return current(libs_); }
QString LibraryManager::selectedCell() const { return current(cells_); }
QString LibraryManager::selectedView() const {
    const QString v = current(views_);
    return v.left(v.indexOf(" ("));
}
QStringList LibraryManager::libraries() const { return items(libs_); }
QStringList LibraryManager::cells() const { return items(cells_); }
QStringList LibraryManager::views() const { return items(views_); }

// One list refilled from a command's result, keeping the selection when the entry is still there
static void fill(QListWidget* w, const QStringList& entries, const QString& keep) {
    w->clear();
    w->addItems(entries);
    const auto found = w->findItems(keep, Qt::MatchExactly);
    if (!found.isEmpty()) w->setCurrentItem(found.first());
}

void LibraryManager::refresh() {
    const QString lib = selectedLibrary();
    QStringList names;
    for (const auto& v : session_.call("workspace_libraries").value.toArray()) names << v.toString();
    filling_ = true;
    fill(libs_, names, lib);
    filling_ = false;
    fillCells();
    if (projectStore_) refreshProjectAll();
}

void LibraryManager::fillCells() {
    const QString keep = selectedCell();
    QStringList names;
    if (!selectedLibrary().isEmpty())
        for (const auto& v : session_.call("cell_list", {{"library", selectedLibrary()}}).value.toArray()) names << v.toString();
    filling_ = true;
    fill(cells_, names, keep);
    filling_ = false;
    fillViews();
}

void LibraryManager::fillViews() {
    const QString keep = current(views_);
    QStringList names;
    if (!selectedCell().isEmpty())
        for (const auto& v : session_.call("view_list", {{"library", selectedLibrary()}, {"cell", selectedCell()}}).value.toArray()) {
            const QJsonObject vo = v.toObject();
            names << vo.value("view").toString() + " (" + vo.value("type").toString() + ")";
        }
    filling_ = true;
    fill(views_, names, keep);
    filling_ = false;
}

QTreeWidgetItem* LibraryManager::ensureProjectRoot(const QString& rootKey, const QString& label) {
    for (int k = 0; k < projectTree_->topLevelItemCount(); ++k) {
        QTreeWidgetItem* top = projectTree_->topLevelItem(k);
        if (top->data(0, kRoot).toString() == rootKey) {
            top->setText(0, label);
            return top;
        }
    }
    auto* top = new QTreeWidgetItem(projectTree_);
    top->setText(0, label);
    top->setData(0, kRoot, rootKey);
    top->setData(0, kKind, "root");
    top->setData(0, kPath, rootKey);
    const QString icon = rootKey == "libraries" ? "library" : rootKey == "designs" ? "implement" : rootKey == "hdl_libraries" ? "rtl" : "view";
    top->setIcon(0, icons::get(icon));
    return top;
}

void LibraryManager::populateProjectRoot(QTreeWidgetItem* rootItem, const QString& rootKey, bool applyDefaultExpand) {
    if (!projectStore_ || !rootItem) return;
    QSet<QString> open;
    const bool rootWasExpanded = rootItem->isExpanded();
    for (int k = 0; k < rootItem->childCount(); ++k) collectExpanded(rootItem->child(k), open);
    while (rootItem->childCount() > 0) delete rootItem->takeChild(0);

    if (rootKey == "libraries") {
        for (const auto& lib : projectStore_->libraries()) {
            const QString libName = qs(lib.name);
            auto* libItem = new QTreeWidgetItem(rootItem);
            libItem->setText(0, lib.error.empty() ? libName : libName + " [error]");
            libItem->setIcon(0, icons::get("library"));
            libItem->setData(0, kLib, libName);
            if (!lib.error.empty()) libItem->setToolTip(0, qs(lib.error));
            for (const auto& cell : lib.cells) {
                const QString cellName = qs(cell.name);
                auto* cellItem = new QTreeWidgetItem(libItem);
                cellItem->setText(0, cellName);
                cellItem->setIcon(0, icons::get("cell"));
                cellItem->setData(0, kLib, libName);
                cellItem->setData(0, kCell, cellName);
                for (const auto& view : cell.views) {
                    const QString viewName = qs(view.name), viewType = qs(view.type);
                    auto* viewItem = new QTreeWidgetItem(cellItem);
                    viewItem->setText(0, viewName + " (" + viewType + ")");
                    viewItem->setIcon(0, icons::get(viewType));
                    viewItem->setData(0, kLib, libName);
                    viewItem->setData(0, kCell, cellName);
                    viewItem->setData(0, kView, viewName);
                }
            }
            // Keep reference/built-in libraries (e.g. analogLib) collapsed on initial load.
            if (applyDefaultExpand) libItem->setExpanded(!lib.reference);
            else if (open.contains(itemKey(libItem))) libItem->setExpanded(true);
            for (int k = 0; k < libItem->childCount(); ++k) restoreExpanded(libItem->child(k), open);
        }
        rootItem->setExpanded(applyDefaultExpand ? true : rootWasExpanded);
    } else if (rootKey == "designs") {
        for (const auto& grp : projectStore_->designs()) {
            const QString grpLabel = qs(grp.category) + "/" + qs(grp.name);
            auto* grpItem = new QTreeWidgetItem(rootItem);
            grpItem->setText(0, grpLabel);
            grpItem->setIcon(0, icons::get(iconForCategory(grp.category)));
            grpItem->setData(0, kRoot, "designs");
            grpItem->setData(0, kKind, "design");
            grpItem->setData(0, kPath, grpLabel);
            for (const auto& run : grp.runs) {
                auto* runItem = new QTreeWidgetItem(grpItem);
                runItem->setText(0, qs(run.name) + (run.state.empty() ? QString() : " (" + qs(run.state) + ")"));
                runItem->setIcon(0, icons::get(run.category == "simulation" ? "waveform" : iconForCategory(run.category)));
                runItem->setData(0, kRoot, "designs");
                runItem->setData(0, kKind, "run");
                runItem->setData(0, kPath, qs(run.path));
                if (!run.error.empty()) runItem->setToolTip(0, "Error: " + qs(run.error));
                else if (!run.summary.empty()) runItem->setToolTip(0, qs(run.summary));
            }
            restoreExpanded(grpItem, open);
        }
        rootItem->setExpanded(applyDefaultExpand ? !projectStore_->designs().empty() : rootWasExpanded);
    } else if (rootKey == "hdl_libraries") {
        for (const auto& grp : projectStore_->hdlLibraries()) {
            const QString grpPath = qs(grp.sourceRoot) + "/" + qs(grp.name);
            auto* grpItem = new QTreeWidgetItem(rootItem);
            grpItem->setText(0, grp.error.empty() ? grpPath : grpPath + " [error]");
            grpItem->setIcon(0, icons::get("rtl"));
            grpItem->setData(0, kRoot, "hdl_libraries");
            grpItem->setData(0, kKind, "hdl_library");
            grpItem->setData(0, kPath, grpPath);
            if (!grp.error.empty()) grpItem->setToolTip(0, qs(grp.error));
            for (const auto& fe : grp.files) {
                const QString fp = qs(fe.path);
                auto* fileItem = new QTreeWidgetItem(grpItem);
                fileItem->setText(0, fp.section('/', -1) + (fe.error.empty() ? " (" + qs(fe.role) + ")" : " [missing]"));
                fileItem->setIcon(0, icons::get(fe.role == "testbench" ? "test" : "rtl"));
                fileItem->setData(0, kRoot, "hdl_libraries");
                fileItem->setData(0, kKind, "hdl_file");
                fileItem->setData(0, kPath, fp);
                if (!fe.error.empty()) fileItem->setToolTip(0, qs(fe.error));
            }
            restoreExpanded(grpItem, open);
        }
        rootItem->setExpanded(applyDefaultExpand ? !projectStore_->hdlLibraries().empty() : rootWasExpanded);
    } else if (rootKey == "object_types") {
        for (const auto& ot : projectStore_->objectTypes()) {
            const QString kind = qs(ot.kind);
            auto* otItem = new QTreeWidgetItem(rootItem);
            otItem->setText(0, kind + " (" + qs(ot.category) + ")");
            otItem->setIcon(0, icons::get(kind));
            otItem->setData(0, kRoot, "object_types");
            otItem->setData(0, kKind, "object_type");
            otItem->setData(0, kPath, "object_types/" + kind);
            otItem->setToolTip(0, qs(ot.description));
        }
        rootItem->setExpanded(applyDefaultExpand ? false : rootWasExpanded);
    }
}

void LibraryManager::refreshProjectAll() {
    if (!projectStore_) return;
    if (firstStoreLoad_) projectTree_->clear();
    const bool applyDefault = firstStoreLoad_;
    populateProjectRoot(ensureProjectRoot("libraries", "Libraries"), "libraries", applyDefault);
    populateProjectRoot(ensureProjectRoot("designs", "Designs"), "designs", applyDefault);
    populateProjectRoot(ensureProjectRoot("hdl_libraries", "HDL Libraries"), "hdl_libraries", applyDefault);
    populateProjectRoot(ensureProjectRoot("object_types", "Object Types"), "object_types", applyDefault);
    firstStoreLoad_ = false;
}

void LibraryManager::refreshProjectSection(oadb::ChangeKind kind) {
    if (!projectStore_) return;
    if (firstStoreLoad_ || kind == oadb::ChangeKind::All) {
        refreshProjectAll();
        return;
    }
    switch (kind) {
        case oadb::ChangeKind::Libraries: {
            const QString lib = selectedLibrary();
            QStringList names;
            for (const auto& v : session_.call("workspace_libraries").value.toArray()) names << v.toString();
            filling_ = true;
            fill(libs_, names, lib);
            filling_ = false;
            fillCells();
            populateProjectRoot(ensureProjectRoot("libraries", "Libraries"), "libraries", false);
            break;
        }
        case oadb::ChangeKind::Designs:
            populateProjectRoot(ensureProjectRoot("designs", "Designs"), "designs", false);
            break;
        case oadb::ChangeKind::Hdl:
            populateProjectRoot(ensureProjectRoot("hdl_libraries", "HDL Libraries"), "hdl_libraries", false);
            break;
        case oadb::ChangeKind::ObjectTypes:
            populateProjectRoot(ensureProjectRoot("object_types", "Object Types"), "object_types", false);
            break;
        case oadb::ChangeKind::All:
            break;
    }
}

void LibraryManager::select(const QString& library, const QString& cell, const QString& view) {
    auto pick = [](QListWidget* w, const QString& text, bool prefix) {
        for (int i = 0; i < w->count(); ++i)
            if (prefix ? w->item(i)->text().startsWith(text + " (") : w->item(i)->text() == text) { w->setCurrentRow(i); return; }
        w->setCurrentItem(nullptr);
    };
    pick(libs_, library, false);
    pick(cells_, cell, false);
    pick(views_, view, true);
}

bool LibraryManager::createLibrary(const QString& name, const QString& path) {
    const bool ok = session_.call("library_create", {{"library", name}, {"path", path}}).ok;
    if (ok) select(name);
    return ok;
}

bool LibraryManager::defineLibrary(const QString& name, const QString& path) {
    const bool ok = session_.call("library_define", {{"library", name}, {"path", path}}).ok;
    if (ok) select(name);
    return ok;
}

bool LibraryManager::createCell(const QString& name) {
    const QString lib = selectedLibrary();
    const bool ok = session_.call("cell_create", {{"library", lib}, {"cell", name}}).ok;
    if (ok) select(lib, name);
    return ok;
}

bool LibraryManager::createView(const QString& name, const QString& type) {
    const QString lib = selectedLibrary(), cell = selectedCell();
    const bool ok = session_.call("view_create", {{"library", lib}, {"cell", cell}, {"view", name}, {"type", type}}).ok;
    if (ok) select(lib, cell, name);
    return ok;
}

bool LibraryManager::renameCell(const QString& to) {
    const QString lib = selectedLibrary();
    const bool ok = session_.call("cell_rename", {{"library", lib}, {"cell", selectedCell()}, {"to", to}}).ok;
    if (ok) select(lib, to);
    return ok;
}

bool LibraryManager::copyCell(const QString& to) {
    const QString lib = selectedLibrary();
    const bool ok = session_.call("cell_copy", {{"library", lib}, {"cell", selectedCell()}, {"to", to}}).ok;
    if (ok) select(lib, to);
    return ok;
}

bool LibraryManager::deleteSelected() {
    const QString lib = selectedLibrary(), cell = selectedCell(), view = selectedView();
    if (!view.isEmpty()) return session_.call("view_delete", {{"library", lib}, {"cell", cell}, {"view", view}}).ok;
    return session_.call("cell_delete", {{"library", lib}, {"cell", cell}}).ok;
}

bool LibraryManager::openSelected() {
    return session_.call("editor_open", {{"library", selectedLibrary()}, {"cell", selectedCell()}, {"view", selectedView()}}).ok;
}

bool LibraryManager::undo() { return session_.call("edit_undo", {{"library", selectedLibrary()}}).ok; }
bool LibraryManager::redo() { return session_.call("edit_redo", {{"library", selectedLibrary()}}).ok; }

}  // namespace app
