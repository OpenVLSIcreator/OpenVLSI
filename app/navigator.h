#pragma once
// The side panel's trees over the workspace. Design: libraries, cells and views, with a filter (and when a ProjectStore
// is attached, the unified Libraries / Designs / HDL Libraries / Object Types tree with targeted refreshes). Simulate:
// every maestro/verifier view and its run histories. Reads go through commands; opening and editing are the shell's.
#include "app/session.h"

#include <QWidget>

#include <functional>

class QLineEdit;
class QTreeWidget;
class QTreeWidgetItem;

namespace oadb {
class ProjectStore;
enum class ChangeKind;
}  // namespace oadb

namespace app {

// What a designer starts, and the view type it is
inline constexpr std::pair<const char*, const char*> kNewViews[] = {{"Schematic", "schematic"}, {"Layout", "layout"}, {"Symbol", "symbol"}, {"Simulation", "maestro"}, {"Verilog-A Model", "veriloga"}};

class Navigator : public QWidget {
    Q_OBJECT
public:
    enum class Mode { Design, Simulate };
    struct Actions {
        std::function<void(const QString& lib, const QString& cell, const QString& view, const QString& history)> open;
        std::function<void(const QString& command, const QJsonObject& prefill)> form;
        std::function<void(const QString& type, const QJsonObject& where)> create;  // a new view of a type, in a cell or in one to be named, and opened
    };
    Navigator(Session& session, Mode mode, Actions actions, QWidget* parent = nullptr);
    ~Navigator() override;

    QTreeWidget* tree() const { return tree_; }
    void setProjectStore(oadb::ProjectStore* store);
    oadb::ProjectStore* projectStore() const { return projectStore_; }
    static bool isReferenceLibrary(const QString& name);

    void setFilter(const QString& text);
    bool select(const QString& library, const QString& cell, const QString& view);  // false: not in this panel
    QJsonObject selection() const;  // {library, cell, view} as far as the current item names them (or {root, path, kind} for non-library entries)

public slots:
    void refresh();

private:
    void onSessionChanged();
    void refreshLegacy();
    void refreshStoreAll();
    void refreshStoreSection(oadb::ChangeKind kind);
    void populateRoot(QTreeWidgetItem* rootItem, const QString& rootKey, bool applyDefaultExpand);
    QTreeWidgetItem* ensureRoot(const QString& rootKey, const QString& label, const QString& icon);
    void applyFilter();
    void contextMenu(const QPoint& at);
    Session& session_;
    Mode mode_;
    Actions actions_;
    QLineEdit* filter_;
    QTreeWidget* tree_;
    oadb::ProjectStore* projectStore_ = nullptr;
    int storeListenerId_ = 0;
    bool firstStoreLoad_ = true;
};

}  // namespace app
