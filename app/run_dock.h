#pragma once
// Looking into a run beside its layout: a cell, net or pin and all there is about it, the tree of modules, maps over the die, the slacks of its end points and
// its clock trees. Each shows what a flow_* command reads (cmd/inspect_commands.cpp) and lights it up on the layout; a layout_view_* command does the same.
#include "app/map_overlay.h"
#include "app/path_inspector.h"
#include "app/session.h"
#include "app/slack_histogram.h"

#include <QDockWidget>
#include <QJsonArray>
#include <QJsonObject>

class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QTableWidget;
class QTabWidget;
class QTreeWidget;
class QTreeWidgetItem;

namespace app {

class LayoutViewer;
class Shell;

// A clock tree's arrivals against depth: a line from each node to what it drives
class ClockPlot : public QWidget {
    Q_OBJECT
public:
    explicit ClockPlot(QWidget* parent = nullptr);
    void setNodes(const QJsonArray& nodes);  // of flow_clock_tree
    void choose(int node);
    QPointF place(int node) const;
    QSize sizeHint() const override { return {320, 180}; }

signals:
    void nodeChosen(int node);

protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent* e) override;

private:
    QJsonArray nodes_;
    int chosen_ = -1;
};

class RunDock : public QDockWidget {
    Q_OBJECT
public:
    RunDock(Session& session, LayoutViewer* viewer, const QString& run);
    QString run() const { return run_; }
    // What the commands and the controls do; each returns what the read-only command said
    cmd::Result inspect(const QJsonObject& what);  // flow_inspect's name, kind or at_um; {} only shows the tab
    cmd::Result modules(const QString* module);    // the tree; with a module, that one lit
    cmd::Result heat(const QJsonObject& map);      // flow_heat_map's; kind "none" clears
    cmd::Result slacks(QJsonObject query, int path = -1);  // flow_slacks'; path: that one of those listed, drawn
    cmd::Result clock(const QString& clock, const QString& node);
    QJsonObject shown() const;                     // what the dock has on it

private:
    void clickedAt(QPointF world);
    void showObject(const QJsonObject& object);
    void light(const std::vector<QRectF>& microns);
    QRectF toWorld(const QRectF& microns) const;
    cmd::Result call(const char* command, QJsonObject args);
    void chooseNode(int node);
    void drawPath(int row);

    Session& session_;
    LayoutViewer* viewer_;
    QString run_;
    QTabWidget* tabs_;
    QLabel* status_;
    // inspect
    QLineEdit* find_;
    QComboBox* kind_;
    QTreeWidget* matches_;
    QTreeWidget* facts_;
    QList<QJsonObject> history_;
    QJsonObject object_;
    // modules, maps, timing, clock
    QTreeWidget* modules_;
    QComboBox* map_;
    QComboBox* layers_;
    QDoubleSpinBox* tile_;
    QLabel* mapSaid_;
    MapOverlayModel* mapOverlayModel_ = nullptr;
    MapLegendWidget* mapLegend_ = nullptr;
    QComboBox* check_;
    QComboBox* group_;
    QComboBox* capture_;
    SlackHistogram* histogram_;
    QTableWidget* paths_;
    PathInspector* pathInspector_ = nullptr;
    QLabel* slackSaid_;
    QJsonArray listed_, bins_;
    QComboBox* clocks_;
    QLabel* clockSaid_;
    ClockPlot* plot_;
    QTreeWidget* tree_;
    QJsonArray nodes_;
    int drawn_ = -1;
    bool quiet_ = false;  // the controls are being set from what was read: no new read for it
};

// layout_view_inspect, layout_view_modules, layout_view_heat, layout_view_slacks, layout_view_clock, layout_view_run_state
void addRunViewCommands(Session& session, Shell& shell);

}  // namespace app
