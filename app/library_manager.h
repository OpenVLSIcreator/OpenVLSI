#pragma once
// The Library Manager (Virtuoso's): libraries, their cells, a cell's views, in three columns. When a ProjectStore is
// attached, an additional Project Tree tab exposes Libraries, Designs, HDL Libraries, and Object Types with targeted
// refreshes (reference libraries such as analogLib collapsed by default). Every action is a command through the session
// (reads too), so an agent can do the same and the CIW echoes the changes. The dialog slots only gather names; the
// actions below are what they (and the tests) call.
#include "app/session.h"

#include <QWidget>

class QListWidget;
class QTabWidget;
class QTreeWidget;
class QTreeWidgetItem;

namespace oadb {
class ProjectStore;
enum class ChangeKind;
}  // namespace oadb

namespace app {

class LibraryManager : public QWidget {
    Q_OBJECT
public:
    explicit LibraryManager(Session& session, QWidget* parent = nullptr);
    ~LibraryManager() override;

    // Optional unified project store binding (hidden tab stays hidden until attached)
    void setProjectStore(oadb::ProjectStore* store);
    oadb::ProjectStore* projectStore() const { return projectStore_; }
    QTreeWidget* projectTree() const { return projectTree_; }
    static bool isReferenceLibrary(const QString& name);
    bool isLibraryExpanded(const QString& name) const;

    // the actions: true when the command succeeded
    bool createLibrary(const QString& name, const QString& path);
    bool defineLibrary(const QString& name, const QString& path);
    bool createCell(const QString& name);                          // in the selected library
    bool createView(const QString& name, const QString& type);    // in the selected cell
    bool renameCell(const QString& to);                           // the selected cell
    bool copyCell(const QString& to);
    bool deleteSelected();                                        // the selected view, else the selected cell
    bool openSelected();                                          // the selected view's editor (a double-click)
    bool undo();                                                  // in the selected library
    bool redo();

    void select(const QString& library, const QString& cell = {}, const QString& view = {});
    QString selectedLibrary() const;
    QString selectedCell() const;
    QString selectedView() const;
    QStringList libraries() const;
    QStringList cells() const;
    QStringList views() const;  // "name (type)"

public slots:
    void refresh();  // from the database (another process may have changed it)

protected:
    void changeEvent(QEvent* e) override;

private:
    void fillCells();
    void fillViews();
    void refreshProjectAll();
    void refreshProjectSection(oadb::ChangeKind kind);
    void populateProjectRoot(QTreeWidgetItem* rootItem, const QString& rootKey, bool applyDefaultExpand);
    QTreeWidgetItem* ensureProjectRoot(const QString& rootKey, const QString& label);
    static QStringList items(const QListWidget* w);
    static QString current(const QListWidget* w);
    Session& session_;
    QTabWidget* tabs_ = nullptr;
    QListWidget *libs_, *cells_, *views_;
    QTreeWidget* projectTree_ = nullptr;
    oadb::ProjectStore* projectStore_ = nullptr;
    int storeListenerId_ = 0;
    bool firstStoreLoad_ = true;
    bool filling_ = false;
};

}  // namespace app
