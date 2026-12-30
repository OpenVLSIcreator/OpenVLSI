#pragma once
// The Verify stage: DRC and LVS runs of layouts. A DRC opens on its layout with its markers; an LVS says what it compared, and one
// that differs, or whose netlists break an electrical rule, opens on its layout with those marked.
#include "app/session.h"

#include <QJsonObject>
#include <QWidget>

#include <functional>

class QLabel;
class QLineEdit;
class QPushButton;
class QTimer;
class QTreeWidget;

namespace app {

class VerifyPanel : public QWidget {
    Q_OBJECT
public:
    struct Actions {
        std::function<void(const QString& command)> form;  // starts a run: a form, prefilled from the selection
    };
    VerifyPanel(Session& session, Actions actions, QWidget* parent = nullptr);
    void refresh();
    QTreeWidget* runs() const { return tree_; }
    QString details() const;
    bool open(const QString& run);  // a DRC on its layout, an LVS's summary
    bool extract(const QString& run, bool resistance = false, bool coupling = false);  // a matched LVS's layout into an extracted view; what it found, in words
    void simulateLayout();  // the selected cell's: on its only test bench, or asks which
    bool simulateLayout(const QString& library, const QString& cell, const QJsonObject& bench);  // {}: the one last simulated. ade_layout_compare, its result followed in ADE

private:
    void applyFilter();
    Session& session_;
    Actions actions_;
    QLineEdit* filter_;
    QTreeWidget* tree_;
    QLabel* details_;
    QTimer* poll_;
    QPushButton* simulate_;
};

}  // namespace app
