#pragma once
// Selection List / Work List panel: gathers objects from several views, keeps them across tab switches, filters them,
// and lets a person jump back to any item, reselect them in their views, or run a command on the chosen set.
#include "app/selection_bus.h"

#include <QPointer>
#include <QWidget>

#include <functional>

class QLabel;
class QLineEdit;
class QPushButton;
class QTreeWidget;

namespace app {

class Session;

class WorkList : public QWidget {
    Q_OBJECT
public:
    using SelectionProvider = std::function<QList<WorkItem>()>;
    using CommandRunner = std::function<QString(const QString& cmd, const QList<WorkItem>& items)>;

    explicit WorkList(SelectionBus* bus, QWidget* parent = nullptr);

    SelectionBus* bus() const { return bus_; }
    QTreeWidget* tree() const { return tree_; }
    QLineEdit* filterEdit() const { return filter_; }
    QLabel* countLabel() const { return count_; }
    QLabel* statusLabel() const { return status_; }

    void setSelectionProvider(SelectionProvider provider) { selectionProvider_ = std::move(provider); }
    void setCommandRunner(CommandRunner runner) { commandRunner_ = std::move(runner); }
    bool hasCommandRunner() const { return static_cast<bool>(commandRunner_); }

    QString filterText() const;
    void setFilterText(const QString& text);
    int visibleCount() const;
    QList<WorkItem> selectedItems() const;  // rows currently selected in the table
    QList<WorkItem> targetItems() const;    // selected rows if any, otherwise all visible rows
    void selectKeys(const QList<SelectionBus::Key>& keys);

    int addCurrentSelection();
    int removeSelected();
    void clearAll();
    int selectInView();
    QString runCommand(const QString& cmd);
    QString runCommandOn(const QString& cmd, const QList<WorkItem>& items);

public slots:
    void refresh();

private:
    void applyFilter();
    void updateBadgeAndButtons();
    void askAndRunCommand();
    QString formatDetail(const WorkItem& item) const;

    QPointer<SelectionBus> bus_;
    SelectionProvider selectionProvider_;
    CommandRunner commandRunner_;
    QLineEdit* filter_ = nullptr;
    QLabel* count_ = nullptr;
    QTreeWidget* tree_ = nullptr;
    QLabel* status_ = nullptr;
    QPushButton* addBtn_ = nullptr;
    QPushButton* removeBtn_ = nullptr;
    QPushButton* clearBtn_ = nullptr;
    QPushButton* selectBtn_ = nullptr;
    QPushButton* runBtn_ = nullptr;
    bool filling_ = false;
};

// Registers worklist_list (readOnly), worklist_add, worklist_remove, worklist_clear, worklist_select,
// worklist_export, worklist_import, and worklist_run on `session`. `bus` must not be null; `panel` may be null.
void addWorkListCommands(Session& s, SelectionBus* bus, WorkList* panel = nullptr);

}  // namespace app
