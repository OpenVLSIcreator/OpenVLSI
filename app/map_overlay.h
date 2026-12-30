#pragma once
// Physical map overlay model, legend widget, and QPainter helper for layout maps:
// placement/pin/block-pin/power density, global-route and channel congestion, RUDY wire congestion,
// routed-wire utilization, effective site (voltage-area) utilization, and voltage drop.
// Supports configurable min/max clamp, discrete bins vs continuous ramp, warning/alert thresholds,
// layout dimming opacity, numeric per-bin counts, exact bin-to-object overlap indexing, and SelectionBus clicks.
#include "app/selection_bus.h"
#include "flow/run_facts.h"

#include <QColor>
#include <QJsonObject>
#include <QList>
#include <QPointer>
#include <QRectF>
#include <QString>
#include <QWidget>

#include <array>
#include <functional>
#include <string>
#include <vector>

class QPainter;

namespace app {

enum class MapMode {
    Density,
    Congestion,
    Rudy,
    ChannelCongestion,
    BlockPinDensity,
    EffectiveSite,
    Wires,
    Power,
    Pins,
    Drop,
};

enum class ThresholdLevel {
    None,
    Warning,
    Alert,
};

constexpr int kMapMinBinCount = 2;
constexpr int kMapMaxBinCount = 12;
constexpr double kMapMaxDimOpacity = 0.85;

// Canonical mode string ("density", "congestion", "rudy", "channel_congestion", "block_pin_density",
// "effective_site", "wires", "power", "pins", "drop"), plain-word title, and full ordered list.
QString mapModeName(MapMode mode);
QString mapModeTitle(MapMode mode);
bool parseMapMode(const QString& name, MapMode* out);
const std::vector<MapMode>& allMapModes();

struct MapOverlayConfig {
    MapMode mode = MapMode::Density;
    bool autoMin = true;
    double minValue = 0.0;
    bool autoMax = true;
    double maxValue = 0.0;
    bool discrete = false;
    int binCount = 6;  // recommended 3-12; validated in [2, 12]
    bool hasWarningThreshold = false;
    double warningThreshold = 0.0;
    bool hasAlertThreshold = false;
    double alertThreshold = 0.0;
    double dimOpacity = 0.35;  // [0.0, 0.85]
    bool showCounts = true;
    bool showZeroTiles = false;

    bool validate(QString* error = nullptr) const;
    QJsonObject toJson() const;
    // Strict fail-closed parser for {"version": 1, ...}. Rejects unknown keys, bad types, bad mode,
    // binCount outside [2, 12], dimOpacity outside [0, 0.85], non-finite/negative/reversed bounds or thresholds.
    static bool fromJson(const QJsonObject& obj, MapOverlayConfig* out, QString* error = nullptr);
};

struct MapObject {
    QString kind;   // "instance", "macro", "pin", "port", "wire"
    QString id;     // stable id within viewKey and kind
    QString label;  // plain-word display label
    flow::Box box;  // um
    QJsonObject meta;
};

struct MapBinObjects {
    int i = 0;
    int j = 0;
    int count = 0;
    std::vector<MapObject> objects;
};

struct MapComputeOptions {
    std::string layer;                    // routing layer filter (congestion, channel_congestion, wires)
    std::string direction;                // "horizontal" or "vertical" (congestion, channel_congestion, wires, rudy)
    double tileUm = 0.0;                  // 0 = auto (global router cell, or max(w, h) / 32)
    std::vector<flow::Box> voltageAreas;  // optional voltage-area boxes for effective_site (um)
    std::string rudyChannel;              // "" picks direction or "total"; else "total"/"horizontal"/"vertical"/"overflow"/"utilization"
    int rudyNx = 32;
    int rudyNy = 32;
    double rudyWireWidth = 1.0;
    bool blockIncludePorts = true;
    std::vector<std::array<double, 3>> dropNodes;  // (x_um, y_um, drop_mv) for drop mode
};

// Pure helpers kept in app/ so flow/run_facts.* stays untouched. Throw std::invalid_argument on invalid input.
// Channel congestion adjusts global-route usage, routed-wire density, or RUDY utilization by the unobstructed
// area fraction (1 - macroFrac) per tile.
// ponytail: exact track blockage from macro OBS layers would refine macroFrac when the stage exports OBS polygons.
flow::HeatMap computeChannelCongestion(const flow::Facts& f, const std::string& layer = {}, const std::string& direction = {}, double tileUm = 0.0);
// Counts macro pins (and optionally top-level ports) per um2.
flow::HeatMap computeBlockPinDensity(const flow::Facts& f, double tileUm = 0.0, bool includePorts = true);
// Computes standard-cell logic area / usable site area (%) inside core (or voltageAreas when given), excluding macros.
flow::HeatMap computeEffectiveSiteDensity(const flow::Facts& f, const std::vector<flow::Box>& voltageAreas = {}, double tileUm = 0.0);
// Bins (x_um, y_um, drop_mv) nodes onto a tile grid by worst (maximum) drop per tile in mV.
flow::HeatMap computeVoltageDropMap(const flow::Box& die, const std::vector<std::array<double, 3>>& nodes, double tileUm = 0.0);
// Unified dispatcher across all 10 MapModes.
flow::HeatMap computeMap(const flow::Facts& f, MapMode mode, const MapComputeOptions& opts = {});

// Exact overlap index mapping every tile (i, j) (row-major, index j * nx + i) to {count, objects[]}.
// Positive-area boxes require positive overlap area (shared edges do not count). Points and axis-aligned wires
// use half-open tile assignment (closed on the top/right boundary) so no object on an interior edge is double-counted.
std::vector<MapBinObjects> computeBinObjects(const std::vector<MapObject>& objects, const std::vector<double>& xs, const std::vector<double>& ys);
std::vector<MapBinObjects> computeBinObjects(const flow::Facts& f, const std::vector<double>& xs, const std::vector<double>& ys, MapMode mode, const MapComputeOptions& opts = {});

class MapOverlayModel : public QObject {
    Q_OBJECT
public:
    explicit MapOverlayModel(QObject* parent = nullptr);

    const MapOverlayConfig& config() const { return config_; }
    // Atomically validates and replaces settings; fails closed without mutating on invalid input.
    bool setConfig(const MapOverlayConfig& config, QString* error = nullptr);
    bool setConfigJson(const QJsonObject& obj, QString* error = nullptr);
    QJsonObject configJson() const { return config_.toJson(); }

    void setViewKey(const QString& viewKey);
    QString viewKey() const { return viewKey_; }
    void setTitle(const QString& title);
    QString title() const;
    void setSelectionBus(SelectionBus* bus);
    SelectionBus* selectionBus() const { return selectionBus_; }

    // Loads a precomputed HeatMap and optional bin-object index (fails closed on malformed grids or non-finite values).
    bool setHeatMap(MapMode mode, const flow::HeatMap& map, std::vector<MapBinObjects> binObjects = {}, QString* error = nullptr);
    // Computes both the HeatMap and exact bin-to-object index from flow::Facts atomically.
    bool populateFromFacts(const flow::Facts& f, MapMode mode, const MapComputeOptions& opts = {}, QString* error = nullptr);
    void clear();

    bool isEmpty() const { return values_.empty() || nx_ <= 0 || ny_ <= 0; }
    int nx() const { return nx_; }
    int ny() const { return ny_; }
    const std::vector<double>& xs() const { return xs_; }
    const std::vector<double>& ys() const { return ys_; }
    const std::vector<double>& values() const { return values_; }
    QString unit() const { return unit_; }

    double dataMin() const { return dataMin_; }
    double dataMax() const { return dataMax_; }
    double effectiveMin() const;
    double effectiveMax() const;
    std::vector<double> binEdges() const;  // length binCount + 1 when discrete, else {effectiveMin, effectiveMax}

    QRectF tileRectUm(int i, int j) const;
    double valueAt(int i, int j) const;
    int binIndexOf(double value) const;  // [0, binCount - 1] when discrete, else 0
    ThresholdLevel thresholdLevelOf(double value) const;
    ThresholdLevel thresholdLevelAt(int i, int j) const;
    QColor colorForValue(double value) const;
    int countOverWarning() const;
    int countOverAlert() const;

    const MapBinObjects* binObjectsAt(int i, int j) const;
    int objectCountAt(int i, int j) const;
    bool binAtPoint(double xUm, double yUm, int* outI, int* outJ) const;
    QString tileTooltip(int i, int j) const;

    // Emits binClicked(i, j, items) and, if a SelectionBus is attached, selects (extend=false, preserving other views)
    // or adds (extend=true) the bin's contained objects and calls requestReselect(viewKey, items).
    bool clickBin(int i, int j, bool extend = false);
    bool clickAt(double xUm, double yUm, bool extend = false);

signals:
    void changed();
    void binClicked(int i, int j, const QList<app::WorkItem>& objects);

private:
    bool validTile(int i, int j) const { return i >= 0 && i < nx_ && j >= 0 && j < ny_; }
    double normalizedValue(double value) const;
    QList<WorkItem> workItemsAt(int i, int j) const;

    MapOverlayConfig config_;
    QString viewKey_ = "layout/map";
    QString title_;
    QPointer<SelectionBus> selectionBus_;
    std::vector<double> xs_, ys_, values_;
    std::vector<MapBinObjects> binObjects_;
    QString unit_;
    int nx_ = 0, ny_ = 0;
    double dataMin_ = 0.0, dataMax_ = 0.0;
};

class MapOverlayPainter {
public:
    // 5-stop perceptually-ordered dark-to-light ramp (reads clearly even in grayscale).
    static QColor rampColor(double t);
    // Returns a high-contrast foreground ink color for text drawn on top of `fill`.
    static QColor contrastInk(const QColor& fill);
    // Draws a semi-transparent backdrop scrim to dim the underlying layout (opacity clamped to [0, 0.85]).
    static void paintDimOverlay(QPainter& p, const QRectF& viewport, double dimOpacity);
    // Draws tiles, warning/alert borders and hatch overlays, and per-bin object counts when pixel size allows.
    static void paintTiles(QPainter& p, const MapOverlayModel& model, const QRectF& viewport,
                           const std::function<QPointF(QPointF)>& worldUmToScreen, bool includeDimOverlay = true);
    // Draws a docked/inline legend panel with ramp or discrete swatches, bin edges, min/max, threshold markers, and units.
    static void paintLegend(QPainter& p, const MapOverlayModel& model, const QRectF& rect);
};

class MapLegendWidget : public QWidget {
    Q_OBJECT
public:
    explicit MapLegendWidget(MapOverlayModel* model = nullptr, QWidget* parent = nullptr);

    void setModel(MapOverlayModel* model);
    MapOverlayModel* model() const { return model_; }
    QRectF legendRect() const { return rect().adjusted(2, 2, -2, -2); }

    QSize sizeHint() const override { return {320, 96}; }
    QSize minimumSizeHint() const override { return {200, 76}; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QPointer<MapOverlayModel> model_;
};

}  // namespace app
