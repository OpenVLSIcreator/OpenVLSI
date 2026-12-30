#pragma once
// The schematic and symbol editors (Virtuoso's): one window per view, its tools on Virtuoso's bindkeys. A tool turns
// clicks into commands (instance_add, wire_add, objects_move, ...) through the session, so each edit is one undo step,
// echoed in the CIW, and the same edit an agent could make. The editor redraws from the database after every change,
// its own or anyone's (ponytail: by reloading the whole view; per-object updates when views get large).
//
// The tools take points in database units (press / moveTo / release / doubleClick): the canvas feeds them from the
// mouse, the tests directly. Points snap to the grid.
#include "app/scene.h"
#include "sch/schematic.h"

#include <QMainWindow>

#include <optional>
#include <set>

class QLabel;

namespace app {

class Canvas;
class DeviceTable;
class PropertyPanel;
class ToolOptions;

class ViewEditor : public QMainWindow {
    Q_OBJECT
public:
    enum class Tool { Select, Move, Instance, Wire, Label, Pin, Line, Rect, Polygon, Ellipse, Text, Copy, Paste, MarkNet };
    static constexpr double kSnap = sch::kGrid;  // database units

    ViewEditor(Session& session, const QString& lib, const QString& cell, const QString& view, QWidget* parent = nullptr);
    QString library() const { return lib_; }
    QString cell() const { return cell_; }
    QString view() const { return view_; }
    bool isSchematic() const { return scene_.type() == "schematic"; }
    const Scene& scene() const { return scene_; }
    Canvas* canvas() const { return canvas_; }
    Tool tool() const { return tool_; }
    ToolOptions* options() const { return options_; }  // what Move, Wire and Copy can be told
    static QString nameOf(Tool t);
    QString prompt() const;
    QString status() const;

    // the tools
    void escape();  // ends the tool in progress (a wire or line with enough points is kept); back to selecting
    void startInstance(const QString& lib, const QString& cell, const QString& view = "symbol");
    void startWire();
    void startLabel(const QString& names);  // one label per click, in order
    void startPin(const QString& names, const QString& direction);
    void startShape(Tool kind);             // Line, Rect, Polygon, Ellipse
    void startText(const QString& text);
    void startMove();  // the selection: a reference point, then where it goes
    void startCopy();  // as Move, leaving the selection and placing its copy
    void turn(const QString& orient);  // R90, MY (left and right swapped), MX: what is being placed, else the selection: one instance about its origin, more about their middle
    void rotate() { turn("R90"); }
    void press(QPointF world, Qt::KeyboardModifiers modifiers = {});
    void moveTo(QPointF world);
    void release(QPointF world);
    void doubleClick(QPointF world);

    std::set<std::pair<QString, QString>> selection() const { return selection_; }  // (kind, key)
    // Of the view's objects, those of a kind ("" any) whose name (an instance's or its cell's, a net label's, a pin's, a text) matches, * and ? allowed;
    // mode: replace the selection, add, remove or invert. How many are selected
    // The run's operating point drawn on the schematic (app/op_view), at a transient's time when one is given; false hides it. What was said
    QString showOperatingPoint(bool shown, const QString& time = {}, const QString& run = {});
    const std::vector<Text>& operatingPointTexts() const { return op_; }
    int select(const QString& kind, const QString& name = {}, const QString& mode = "replace");
    int selectObjects(const std::set<std::pair<QString, QString>>& objects, const QString& mode = "replace");
    void deleteSelection();
    bool copy();            // the selection to the clipboard; false, and the reason in the status, when it cannot
    bool cut();
    bool startPaste();      // what the clipboard holds, on the cursor until a click places it
    PropertyPanel* panel() const { return panel_; }
    QJsonArray menuAt(QPointF world);  // what a right click there offers, after selecting what is there
    void fitSelection();
    DeviceTable* deviceTable() const { return devices_; }  // a schematic's, shown or not; a symbol has none
    void showDeviceTable(bool shown);
    // Mark Net: lights a net (and at every level above and below it, under its names there) in a colour of its own, until Clear Marks. "" or why not
    QString markNet(const QString& net);
    void markSelected();    // the selected wires', names' and pins' nets; with none, the tool: click a wire
    void clearMarks();
    QStringList markedNets() const;  // as this view names them
    bool openSimulation();  // the cell's maestro view, made when there is none
    bool goBack();          // Return: the view this one was descended from
    bool undo();
    bool redo();
    QJsonObject check();    // schematic_check
    void notYet(const QJsonObject& constraint);  // a constraint just made that cannot be drawn: why, and an offer of the sizes that would do
    bool generateSymbol();  // symbol_generate from this schematic, then opens it
    bool descend();         // opens the selected instance's master (its schematic if it has one)
    int selectNet(const QString& net);  // a schematic's wires and labels of that net, selected; how many
    bool selectInstance(const QString& name);  // that instance alone, selected (any case); false when there is none
    QStringList plotSelectedNets();     // Plot Net: each selected wire's or label's net, probed; the nets
    bool crossProbeSelection();         // Cross-Probe: highlights selected net/instance in Layout & Waveforms
    void fit();
    void setKindVisible(const QString& kind, bool visible);
    bool kindVisible(const QString& kind) const { return !hiddenKinds_.count(kind); }

public slots:
    void reload();

private:
    QPointF snap(QPointF p) const;
    double tolerance() const;
    cmd::Result call(const QString& name, QJsonObject args);  // on this view
    void setTool(Tool t);
    void finishPath();  // a wire, line or polygon in progress
    void addRouted(QPointF p);
    void redraw();
    void buildMenus();
    QJsonArray chosen() const;       // the selection, as the commands take it
    void choose(const QJsonArray& made);  // what a command made, selected
    int underPointer(QPointF world); // selects what is there unless it is selected already; what it is, for the right-click menu
    void refreshPanel();
    void setProperty(const QString& name, const QString& value);

    Session& session_;
    QString lib_, cell_, view_;
    Scene scene_;
    Canvas* canvas_;
    QLabel* status_;
    Tool tool_ = Tool::Select;
    std::set<std::pair<QString, QString>> selection_;
    std::vector<Text> op_;  // the operating point's texts, and the view they were made for
    QJsonObject opFor_;
    std::vector<QPointF> points_;  // the path or corner in progress
    QPointF cursor_;
    QStringList names_;            // labels, pins or a text still to place
    QString direction_, masterLib_, masterCell_, masterView_, orient_ = "R0";
    bool pressing_ = false, dragged_ = false, boxing_ = false, refSet_ = false;
    QPointF pressAt_, ref_;
    std::optional<std::pair<QString, QString>> clicked_;  // what of several selected was pressed
    Scene carried_;                // Paste: what is on the cursor, about ref_
    PropertyPanel* panel_;
    ToolOptions* options_;
    void askStubs();
    void light();  // which of the view's objects are on a marked net
    std::map<QString, int> marksHere() const;  // net bit -> colour
    QString netOf(const QString& kind, const QString& key) const;  // a wire's, name's or pin's net, as written
    std::map<std::pair<QString, QString>, int> lit_;
    void moveSelection(QPointF d);  // Move's, and a drag's: with the wires or without them, as the option says
    DeviceTable* devices_ = nullptr;
    std::set<std::pair<QString, QString>> panelOf_;  // what the panel shows
    bool panelStale_ = true;
    std::set<QString> hiddenKinds_;
};

}  // namespace app
