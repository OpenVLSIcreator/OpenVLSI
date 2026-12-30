#pragma once
// The layout viewer: a view's geometry through its hierarchy on a QRhi canvas, a layer panel, levels, rulers and
// selection. Geometry goes to the GPU once; panning and zooming change one matrix, so a routed block moves smoothly.
#include "app/map_overlay.h"
#include "app/path_inspector.h"
#include "app/session.h"
#include "layout/pcell.h"
#include "layout/flatten.h"

#include <QMainWindow>
#include <QPointer>
#include <QRhiWidget>
#include <QJsonObject>

#include <array>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>

class QAction;
class QLabel;
class QLineEdit;
class QDockWidget;
class QTreeWidget;
class QRhi;
class QMenu;
class QRhiBuffer;
class QRhiGraphicsPipeline;
class QRhiShaderResourceBindings;

namespace app {

struct LayerStyle {
    QString name;
    QColor color;
    bool visible = true;
};

class LayoutOverlay;
class PropertyPanel;
class ToolOptions;

class LayoutCanvas : public QRhiWidget {
    Q_OBJECT
public:
    explicit LayoutCanvas(QWidget* parent = nullptr);
    ~LayoutCanvas() override;
    void setScene(const layout::Flat* flat, const std::vector<LayerStyle>* styles);
    void geometryChanged();          // colours or the scene: re-upload
    void visibilityChanged();
    void fit();
    void zoomTo(double x0, double y0, double x1, double y1);  // absolute database units
    QPointF toWorld(QPointF px) const;  // relative to the scene's origin
    QPointF toScreen(QPointF world) const;
    double scale() const { return scale_; }  // pixels per database unit
    void zoomBy(double factor, QPointF aboutPx);
    void panBy(QPointF px);
    const layout::Flat* flat() const { return flat_; }
    const std::vector<LayerStyle>* styles() const { return styles_; }
    std::vector<QRectF> selectedBoxes;                    // world: one per selected object
    std::vector<std::pair<QPointF, QPointF>> flightLines; // world: what remains to route
    std::vector<QRectF> markers;                          // world: what a check found, each a box
    std::vector<QPointF> pathOverlay;                     // world: a timing path, pin to pin
    QList<PathOverlaySeg> pathOverlaySegs;                // microns: role-coloured data/launch/capture/CRP overlay
    QPointer<MapOverlayModel> mapOverlayModel;            // optional rich map overlay model (microns)
    struct HeatPoint { QPointF at; float share; };        // world; 0 no drop to 1 the worst
    std::vector<HeatPoint> heat;
    std::vector<std::pair<QRectF, float>> tiles;          // world: a map over the die, each tile's share of the most, 0 to 1
    QString scaleLow, scaleHigh;                          // what the ends of the map's scale are, with units
    static QColor mapColour(float share);                 // the map's ramp, dark to light
    QString overlayTitle;
    struct Around { layout::LayerKey key; QColor color; std::vector<float> tri, line; };
    std::vector<Around> around;                           // world: what surrounds a cell edited in place, drawn dim and not to be selected
    std::function<bool(const layout::LayerKey&)> layerShown;
    QString placeTitle;                                   // and where that is
    struct Mark { QColor color; std::vector<QRectF> boxes; };
    std::vector<Mark> marks;                              // world: nets lit up
    void lookAt(QPointF absolute, double scale);          // database units, and pixels for each
    int currentMarker = -1;
    enum class Rubber { None, Box, Line, Closed, Ghost };
    Rubber rubber = Rubber::None;                         // what the tool in progress draws to the cursor
    std::vector<QPointF> rubberPoints;
    std::vector<QRectF> ghost;                            // Ghost: boxes that follow the cursor from rubberPoints[0]
    bool ghostLine = true;                                // and a line from there: a move's; what is only being placed has none
    void refreshOverlay();
    std::vector<std::pair<QPointF, QPointF>> rulers;
    std::optional<QPointF> rulerStart;
    QPointF cursor;
    double micronsPerDbu = 1e-3;
    bool dragSelects = true;  // a drag with the left button draws a box (boxed); false: it moves the window, as the middle button's always does

signals:
    void clicked(QPointF world, bool extend);
    void doubleClicked(QPointF world, bool extend);
    void moved(QPointF world);
    void boxed(QRectF world, bool extend);
    void menuRequested(QPointF world, QPoint global);  // a right click

protected:
    void contextMenuEvent(QContextMenuEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;
    void initialize(QRhiCommandBuffer* cb) override;
    void render(QRhiCommandBuffer* cb) override;
    void releaseResources() override;
    void resizeEvent(QResizeEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void mouseDoubleClickEvent(QMouseEvent* e) override;
    void wheelEvent(QWheelEvent* e) override;
    bool event(QEvent* e) override;

private:
    void changed();
    const layout::Flat* flat_ = nullptr;
    const std::vector<LayerStyle>* styles_ = nullptr;
    QRhi* rhi_ = nullptr;
    std::unique_ptr<QRhiBuffer> ubuf_, lineBuf_, vbuf_;
    std::unique_ptr<QRhiShaderResourceBindings> srb_, lineSrb_;
    std::unique_ptr<QRhiGraphicsPipeline> lines_, triangles_;
    struct Range { quint32 first = 0, count = 0; };
    std::vector<Range> fills_, outlines_, aroundFills_, aroundLines_;
    bool dirty_ = true, moved_ = false;
    double scale_ = 1, cx_ = 0, cy_ = 0;
    double originX_ = 0, originY_ = 0;
    bool hasOrigin_ = false;
    std::optional<QPoint> dragFrom_;
    Qt::MouseButton button_ = Qt::NoButton;  // which one is down
    QPoint pressAt_;
    bool dragged_ = false, swallowRelease_ = false;
    LayoutOverlay* overlay_;
};

class LayoutViewer : public QMainWindow {
    Q_OBJECT
public:
    LayoutViewer(Session& session, const QString& lib, const QString& cell, const QString& view, QWidget* parent = nullptr);
    ~LayoutViewer() override;
    QString library() const { return lib_; }
    QString cell() const { return cell_; }
    QString view() const { return view_; }
    LayoutCanvas* canvas() const { return canvas_; }
    const layout::Flat& flat() const { return flat_; }

    bool setLayerVisible(int layer, int datatype, bool visible);  // false: the design has no such layer
    bool setLayerColor(int layer, int datatype, const QColor& color);
    QColor layerColor(int layer, int datatype) const;
    void setLevels(int levels);                                   // how deep shapes are drawn; 0 the top cell
    int levels() const { return levels_; }
    QJsonObject selectAt(QPointF world, bool extend = false);     // top coordinates relative to the origin; {} when nothing is there
    QJsonObject selectAtDbu(double x, double y);                  // in database units, absolute
    void zoomToMicrons(double x0, double y0, double x1, double y1);
    void startRuler();
    void clearRulers();

    // Editing: each tool gathers its clicks, snaps them to the process's grid and calls a command
    enum class Tool { Select, Ruler, Rect, Path, Polygon, Label, Pin, Via, Instance, Move, Copy, Stretch, Paste, MarkNet, MarkPath };
    void startTool(Tool t);
    Tool tool() const { return tool_; }
    static QString nameOf(Tool t);
    void setToolText(const QString& text);                       // what Label writes, what Pin names
    ToolOptions* options() const { return options_; }            // what the tools can be told
    void setInstanceMaster(const QString& cell, const QString& library = {}) { instanceMaster_ = cell; instanceLib_ = library; }
    void setCurrentLayer(int layer, int datatype);
    void clickDbu(double x, double y, bool extend = false);      // what a click there does, in the current tool
    void finishTool();                                           // Enter: ends a path or a polygon
    void cancelTool();                                           // Esc
    void deleteSelection();
    bool turn(const QString& orient);                            // R90, MY (left and right swapped), MX: what is being placed, else the selection, about its middle
    // Of what is drawn on visible layers, those of a kind ("" any; instance, shape, text) that a name fits (an instance's cell, a text), on a layer, whole in a window
    int select(const QString& kind, const QString& name = {}, std::optional<layout::LayerKey> layer = {}, std::optional<QRectF> window = {}, const QString& mode = "replace");
    int selectIds(const std::set<int64_t>& ids, const QString& mode = "replace");
    bool copy();                                                 // to the clipboard; each false with its reason in the status
    bool cut();
    bool startPaste();
    bool descend(bool inPlace = false);                          // into the cell selected; in place: its surroundings drawn around it
    // The net at a point (database units), lit up; with to, the way from one point to the other. "" metal: the highest one shown there
    QJsonObject markNet(oadb::Point at, QString metal = {}, std::optional<oadb::Point> to = {}, const QString& toMetal = {});
    void clearMarks();
    int highlightNetByName(const QString& net, bool zoom = true);
    bool highlightInstanceByName(const QString& inst, bool zoom = true);
    void crossProbeSelection();
    bool goBack();
    void fitSelection();
    PropertyPanel* panel() const { return panel_; }
    QJsonArray menuAt(QPointF world);                            // what a right click there offers, after selecting what is there
    void undo();
    void redo();
    std::set<int64_t> selection() const { return selection_; }   // shape ids; an instance's as minus its id
    QString lastError() const { return lastError_; }
    int flightLineCount() const { return (int)canvas_->flightLines.size(); }
    void setFlightLinesShown(bool on);
    void setAllLayersVisible(bool on);
    double addRuler(double x0, double y0, double x1, double y1);  // database units, absolute; its length in microns
    QJsonObject state() const;

    // What a DRC found (verify_markers), walked in a panel: choosing one shows it. Returns how many landed on this layout.
    int setMarkers(const QJsonObject& report);
    QTreeWidget* markerTree() const { return markerTree_; }
    void showMarker(int index);
    QRectF markerWindow(int index) const;
    // A timing path's pins, and an IR map, in microns: drawn over the layout. Empty clears.
    void setPathOverlay(const std::vector<QPointF>& microns, const QString& title);
    void setPathOverlaySegments(const QList<PathOverlaySeg>& segments, const QString& title = {});
    void setHeatOverlay(const std::vector<std::array<double, 3>>& nodes, double worst, const QString& title);  // x, y microns; drop
    // A map's tiles in microns, each with its share of the most, and the two ends of the scale; empty clears
    void setMapOverlay(const std::vector<std::pair<QRectF, float>>& microns, const QString& title, const QString& low, const QString& high);
    void setMapOverlayModel(MapOverlayModel* model);
    MapOverlayModel* mapOverlayModel() const { return canvas_->mapOverlayModel.data(); }
    QTreeWidget* layerTree() const { return layerTree_; }
    QString status() const;

private:
    void reload();
    void reloadIfChanged();
    void placeMarkers();
    void fillLayers();
    void buildStyles();
    void click(QPointF world, bool extend);
    void toolPoint(oadb::Point at);
    oadb::Point snapped(QPointF world) const;
    QPointF worldOf(oadb::Point p) const;
    void refreshSelection();
    void refreshFlightLines();
    bool run(const QString& command, QJsonObject args, QJsonValue* value = nullptr);  // the view's names added; false and lastError on a refusal
    void hint(const QString& text);
    bool currentIsMetal(QString* name) const;
    QString currentLayerName() const;
    void askPlaceInstance();
    void askDevice(const QString& command, const QJsonObject& prefill);
    std::optional<layout::Rect> boundaryOf(const QString& lib, const QString& cell) const;  // "" lib: this one
    oadb::Point abutted(oadb::Point at) const;  // an instance's origin, snapped so its boundary abuts a neighbour's
    void askLabel(Tool t);
    void buildMenus();
    void setTool(Tool t);
    QString key() const { return lib_ + "/" + cell_ + "/" + view_; }
    oadb::Point held(oadb::Point at) const;  // at the angle from the last point that the tool is told to keep
    void carryInstance();
    QString surround();                      // what is around a cell edited in place, read again; "", or why there is none any more
    void lightMarks();
    bool covers(const layout::FlatShape& s, float x, float y) const;
    QString metalAt(QPointF world) const;    // the highest metal shown there, or ""
    QJsonObject chosen() const;  // {shapes, instances}, as the commands take them
    void choose(const QJsonObject& made);  // what a command made, selected
    int underPointer(QPointF world);
    void refreshPanel();
    void setProperty(const QString& name, const QString& value);
    std::map<int64_t, QRectF> objectBoxes() const;  // world: each object's, the union of what it draws on visible layers
    void carry(const QJsonObject& content, oadb::Point at);  // on the cursor, held at a point of it
    bool change(const char* command, QJsonObject args);          // a command on this layout; what it made is selected, or its error shown
    std::optional<layout::LayerKey> layerSelected() const;   // the one the first selected shape is on
    Session& session_;
    QString lib_, cell_, view_;
    std::unique_ptr<layout::Hierarchy> hierarchy_;
    layout::Flat flat_;
    std::vector<LayerStyle> styles_;
    LayoutCanvas* canvas_;
    QTreeWidget* layerTree_;
    QTreeWidget* markerTree_;
    QDockWidget* markerDock_;
    QJsonObject markerReport_;
    std::vector<int> markerOfItem_;
    QLineEdit* layerFilter_;
    QLabel* status_;
    QLabel* position_;
    int levels_ = 1 << 30;
    bool rulerMode_ = false;
    Tool tool_ = Tool::Select;
    std::vector<oadb::Point> points_;      // the tool's clicks so far
    std::set<int64_t> selection_;
    std::map<layout::LayerKey, bool> shown_;
    std::optional<layout::LayerKey> current_;
    QString instanceMaster_, instanceLib_, lastError_;  // instanceLib_: the master's library, when not this one
    int64_t grid_ = 1, lastRevision_ = -1;
    bool flightShown_ = true;
    std::vector<int64_t> stretchShapes_;
    std::array<int64_t, 4> stretchWindow_{};
    bool stretchX_ = true, stretchY_ = true;
    QString orient_ = "R0";        // of what is being placed
    QJsonObject carried_;          // Paste: what is on the cursor
    oadb::Point carriedAt_;        // the point of it the cursor holds
    PropertyPanel* panel_;
    ToolOptions* options_;
    QJsonArray around_;            // as drawn
    struct NetMark { oadb::Point at; QString metal; std::optional<oadb::Point> to; QString toMetal; QColor color; };
    std::vector<NetMark> netMarks_;
    QMetaObject::Connection mapModelConn_;
    std::optional<oadb::Point> lastAt_;  // the last point something was chosen at
    QAction* finish_ = nullptr;
    std::set<int64_t> panelOf_;
    bool panelStale_ = true;
};

}  // namespace app
