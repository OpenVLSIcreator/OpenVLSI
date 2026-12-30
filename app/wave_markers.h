#pragma once
// Complete waveform marker model, evaluation, intercepts, bindkey hints, versioned JSON persistence, and creation dialog.
// Extends Plot's Marker (point, vertical, horizontal, delta, edge, spec) with circular (polar/Smith/XY) and ab_delta
// (between two distinct traces or two distinct x positions), position-by-mode resolution, label token formatting,
// and an intercepts table builder across vertical and horizontal markers.
#include "app/plot.h"

#include <QDialog>
#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <QStringList>

#include <optional>
#include <vector>

class QCheckBox;
class QComboBox;
class QDialogButtonBox;
class QLabel;
class QLineEdit;
class QSpinBox;

namespace app {

constexpr int kWaveMarkerSchemaVersion = 1;

enum class MarkerKind {
    Point,
    Vertical,
    Horizontal,
    Delta,
    Edge,
    Spec,
    Circular,
    AbDelta,
};

enum class PositionMode {
    X,
    YCrossing,
    CursorA,
    CursorB,
    Min,
    Max,
};

const std::vector<MarkerKind>& allMarkerKinds();
const std::vector<PositionMode>& allPositionModes();

QString markerKindName(MarkerKind kind);         // "point", "vertical", ..., "circular", "ab_delta"
MarkerKind parseMarkerKind(const QString& name); // throws with plain-word message on unknown name
QString markerKindLabel(MarkerKind kind);        // "Point", "Vertical", ..., "Circular", "AB Delta"

QString positionModeName(PositionMode mode);         // "x", "y_crossing", "cursor_a", "cursor_b", "min", "max"
PositionMode parsePositionMode(const QString& name); // throws with plain-word message on unknown name
QString positionModeLabel(PositionMode mode);        // "Explicit X", "Y Crossing", "Cursor A", "Cursor B", "Trace Min", "Trace Max"

QString markerBindkey(MarkerKind kind);       // "M", "V", "H", "D", "C", "A" ("" for edge/spec)
QString markerTooltip(MarkerKind kind);       // crisp hover hint including the bindkey when defined
QString defaultLabelTemplate(MarkerKind kind);

struct MarkerContext {
    std::optional<double> cursorA;
    std::optional<double> cursorB;
    bool logX = false;
    int maxStrip = 0;  // 0 if unknown; otherwise clamps/validates strip range
};

// Full marker definition (versioned JSON round-trip, convertible to/from Plot's legacy Marker).
struct WaveMarker {
    QString name;
    MarkerKind kind = MarkerKind::Point;
    int trace = -1;            // primary trace (trace A for ab_delta)
    int traceB = -1;           // secondary trace (for ab_delta)
    double x = 0.0;            // explicit x (or position value for mode X)
    double x2 = 0.0;           // second explicit x (delta, ab_delta, circular with hasSecondPoint)
    double y = 0.0;            // level y (horizontal, edge, spec, or y_crossing threshold)
    double y2 = 0.0;           // second y_crossing threshold (delta, ab_delta, circular)
    int n = 1;                 // 1-based crossing index for endpoint 1
    int n2 = 1;                // 1-based crossing index for endpoint 2
    int strip = 0;
    int axis = 0;              // 0 left, 1 right
    QString edge = "either";   // "rising", "falling", or "either"
    QString edge2 = "either";  // second crossing direction
    QString sense = "max";     // spec: "max" (stay under) or "min" (stay over)
    PositionMode mode = PositionMode::X;
    PositionMode mode2 = PositionMode::X;
    double centerX = 0.0;      // circular center X (polar/Smith/XY)
    double centerY = 0.0;      // circular center Y
    double radius = 0.0;       // standalone circular radius (when trace < 0; must be > 0)
    double angleDeg = 0.0;     // standalone circular angle 1 (degrees)
    double angle2Deg = 0.0;    // standalone circular angle 2 (degrees, for arc/chord)
    bool hasSecondPoint = false;
    QString labelTemplate;     // empty uses defaultLabelTemplate(kind)

    void validate() const;                  // throws on invalid enum strings, negative radius, non-finite coords, etc.
    QJsonObject toJson() const;             // throws if non-finite or invalid
    static WaveMarker fromJson(const QJsonObject& obj);  // strict fail-closed validation (version == 1)

    Marker toLegacyMarker() const;          // throws if kind is circular or ab_delta (not representable in legacy Marker)
    static WaveMarker fromLegacyMarker(const Marker& m);
};

// Computed readout for an evaluated marker (matches Plot::markerInfo keys, plus circular/ab_delta fields).
struct MarkerReadout {
    QString name;
    MarkerKind kind = MarkerKind::Point;
    int trace = -1;
    QString traceName;
    int traceB = -1;
    QString traceBName;
    std::optional<double> x, y, x2, y2;
    std::optional<double> dx, dy, slope, ratioDb;  // ratioDb = 20*log10(|y2/y|) when both nonzero finite
    std::optional<double> centerX, centerY, radius, radius2, angleDeg, angle2Deg, dAngleDeg, arc, chord;
    std::optional<double> real, imag;              // complex trace point at endpoint 1
    std::optional<int> crossing;                   // 1-based crossing index found
    QString crossingEdge;                          // "rising" or "falling"
    std::optional<bool> pass;                      // spec verdict
    QString note;
    QString label;                                 // formatted label text
    QStringList unknownTokens;                     // any unrecognized %tokens preserved in labelTemplate

    QJsonObject toJson() const;
};

// Trace interpolation and crossing helpers (shared with computeIntercepts and evaluation).
int axisOfTrace(const std::vector<PlotTrace>& traces, int trace);
std::optional<double> valueAtTrace(const PlotTrace& trace, double x, bool logX = false);
std::optional<std::complex<double>> complexAtTrace(const PlotTrace& trace, double x, bool logX = false);

struct TraceCrossing {
    double x = 0.0;
    QString edge;  // "rising" or "falling"
};
std::vector<TraceCrossing> findCrossings(const PlotTrace& trace, double level, const QString& edge = "either", bool logX = false);

// Evaluates a marker against traces and context; throws with a plain-word error on any invalid/missing data.
MarkerReadout evaluateMarker(const WaveMarker& m, const std::vector<PlotTrace>& traces, const MarkerContext& ctx = {});

// Replaces %name, %trace, %x, %y, %dx, %dy, %slope, %radius, %angle and %% (literal %).
// Unknown %ident tokens are preserved literally and appended to unknownTokens when non-null.
QString formatMarkerLabel(const QString& tmpl, const WaveMarker& m, const MarkerReadout& r,
                          int digits = 6, QStringList* unknownTokens = nullptr);

// Intercept row: a trace's value at a vertical marker's x, or a crossing of a horizontal marker's y.
struct MarkerIntercept {
    QString markerName;
    MarkerKind markerKind = MarkerKind::Vertical;
    int trace = -1;
    QString traceName;
    double x = 0.0;
    double y = 0.0;
    int crossing = 0;   // 0 for vertical lookup, 1..N for horizontal crossings on this trace
    QString edge;       // "" for vertical, "rising" or "falling" for horizontal
    int strip = 0;
    int axis = 0;
};

// Computes every trace's interpolated value at every vertical marker's x and every horizontal marker's crossing(s) at y.
// Unresolvable markers are skipped and reported in warnings when non-null.
std::vector<MarkerIntercept> computeIntercepts(const std::vector<WaveMarker>& markers,
                                               const std::vector<PlotTrace>& traces,
                                               const MarkerContext& ctx = {},
                                               QStringList* warnings = nullptr);
QJsonArray interceptsToJson(const std::vector<MarkerIntercept>& intercepts);

// Manages a unique-named collection of WaveMarkers with atomic JSON load/save.
class MarkerStore {
public:
    const std::vector<WaveMarker>& markers() const { return markers_; }
    const WaveMarker* find(const QString& name) const;
    bool empty() const { return markers_.empty(); }
    size_t size() const { return markers_.size(); }

    // Auto-names M1, M2, ... when m.name is empty. Throws on duplicate name or invalid marker.
    QString add(WaveMarker m);
    // Also evaluates against traces/ctx before storing (fail closed).
    QString add(WaveMarker m, const std::vector<PlotTrace>& traces, const MarkerContext& ctx = {});

    void update(const QString& name, WaveMarker to);
    void update(const QString& name, WaveMarker to, const std::vector<PlotTrace>& traces, const MarkerContext& ctx = {});

    bool remove(const QString& name);  // empty name clears all
    void forgetTrace(int removed);     // drops markers referencing removed trace; shifts later indices down

    std::vector<MarkerIntercept> intercepts(const std::vector<PlotTrace>& traces,
                                            const MarkerContext& ctx = {},
                                            QStringList* warnings = nullptr) const;

    QJsonObject toJson() const;              // {"version": 1, "markers": [...]}
    void loadJson(const QJsonObject& obj);   // atomic, strict fail-closed validation
    static MarkerStore fromJson(const QJsonObject& obj);

private:
    QString nextName() const;
    std::vector<WaveMarker> markers_;
};

// Dialog for creating any of the 8 marker kinds with live evaluated label preview.
class MarkerCreateDialog : public QDialog {
    Q_OBJECT
public:
    explicit MarkerCreateDialog(const std::vector<PlotTrace>& traces,
                                const MarkerContext& ctx = {},
                                QWidget* parent = nullptr);

    WaveMarker marker() const;     // builds and validates; throws if current form is invalid
    QString previewText() const;
    bool isValid() const { return valid_; }

    void setName(const QString& name);
    void setKind(MarkerKind kind);
    void setTraceA(int traceIndex);
    void setTraceB(int traceIndex);
    void setStrip(int strip);
    void setAxis(int axis);
    void setPositionMode(PositionMode mode);
    void setPositionValue(const QString& text);
    void setSecondPositionMode(PositionMode mode);
    void setSecondPositionValue(const QString& text);
    void setEdge(const QString& edge, int n = 1);
    void setSpecSense(const QString& sense);
    void setCenter(double cx, double cy);
    void setRadius(double r);
    void setAngles(double angle1Deg, double angle2Deg, bool useSecondPoint = false);
    void setLabelTemplate(const QString& tmpl);

private:
    void updateFieldVisibility();
    void updatePreview();
    WaveMarker buildUnchecked() const;

    std::vector<PlotTrace> traces_;
    MarkerContext ctx_;
    bool valid_ = false;
    bool templateCustom_ = false;

    QLineEdit* name_ = nullptr;
    QComboBox* kind_ = nullptr;
    QLabel* bindkeyHint_ = nullptr;
    QComboBox* traceA_ = nullptr;
    QComboBox* traceB_ = nullptr;
    QSpinBox* strip_ = nullptr;
    QComboBox* axis_ = nullptr;
    QComboBox* mode_ = nullptr;
    QLabel* posLabel_ = nullptr;
    QLineEdit* posValue_ = nullptr;
    QComboBox* mode2_ = nullptr;
    QLabel* pos2Label_ = nullptr;
    QLineEdit* pos2Value_ = nullptr;
    QComboBox* edge_ = nullptr;
    QSpinBox* crossingN_ = nullptr;
    QComboBox* sense_ = nullptr;
    QLineEdit* centerX_ = nullptr;
    QLineEdit* centerY_ = nullptr;
    QLineEdit* radius_ = nullptr;
    QLineEdit* angle1_ = nullptr;
    QLineEdit* angle2_ = nullptr;
    QCheckBox* secondPoint_ = nullptr;
    QLineEdit* labelTemplate_ = nullptr;
    QLabel* preview_ = nullptr;
    QDialogButtonBox* buttons_ = nullptr;
};

}  // namespace app
