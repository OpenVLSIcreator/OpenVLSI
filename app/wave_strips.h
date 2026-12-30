#pragma once
// Waveform strips and trace families: groups flat sim::Plot / multi-run / ADE sweep traces by
// (signal, sweepVar, sweepValue, corner, run) with explicit dual-Y axis assignment (Auto/Left/Right),
// strip-by-family, select-by-family, selective strip combining with empty-strip compaction,
// outer-sweep X-axis swapping (transposing curves at a fixed primary x0), strict JSON round-trip,
// and a QWidget FamilyPanel for interactive control.
#include "app/plot.h"
#include "sim/run.h"

#include <QColor>
#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QWidget>

#include <complex>
#include <functional>
#include <map>
#include <optional>
#include <vector>

class QCheckBox;
class QComboBox;
class QLabel;
class QPushButton;
class QTreeWidget;

namespace app {

enum class YAxis {
    Auto,
    Left,
    Right,
};

enum class FamilyGroupBy {
    Signal,
    Corner,
    SweepVar,
    Run,
};

QString yAxisToString(YAxis axis);
YAxis yAxisFromString(const QString& text);  // throws on anything other than "auto", "left", "right"
QString groupByToString(FamilyGroupBy by);
FamilyGroupBy groupByFromString(const QString& text);  // throws on anything else

struct FamilyTrace {
    int id = 0;  // unique positive identifier assigned by FamilyIndex (0: unassigned)
    QString signal;
    QString sweepVar;
    std::optional<double> sweepValue;
    QString corner;
    QString run;
    QString xLabel;
    QString unit;
    bool logX = false;

    YAxis yAxis = YAxis::Auto;
    int stripIndex = 0;
    bool visible = true;
    bool selected = false;
    QColor color;
    bool dashed = false;

    std::vector<double> x;
    std::vector<double> y;
    std::vector<std::complex<double>> z;

    QString displayName() const;
    PlotTrace toPlotTrace() const;
    QJsonObject toJson() const;
    static FamilyTrace fromJson(const QJsonObject& obj);  // strict fail-closed
    static QString inferUnit(const QString& signal);
};

struct FamilyFilter {
    std::optional<QString> signal;
    std::optional<QString> corner;
    std::optional<QString> sweepVar;
    std::optional<double> sweepValue;  // requires sweepVar
    std::optional<QString> run;
    double sweepTol = 1e-12;
};

struct SweepSliceOptions {
    QString sweepVar;  // outer sweep parameter to place on the X axis
    double x0 = 0.0;   // fixed primary X coordinate at which to slice each curve
    FamilyFilter filter;
    bool filterActive = false;  // when true, apply `filter` to narrow traces before slicing
    bool logX = false;          // interpolate along log10(x)
    bool selectedOnly = false;
};

class FamilyIndex {
public:
    // Validates and appends a trace; assigns a unique positive id when trace.id <= 0.
    // Returns the assigned trace id.
    int addTrace(FamilyTrace trace);
    // Imports all non-scale vectors from a sim::Plot (vectors[0] is the X scale).
    // Returns the assigned trace ids.
    std::vector<int> addPlot(const sim::Plot& plot, const QString& corner = {}, const QString& sweepVar = {},
                             std::optional<double> sweepValue = std::nullopt, const QString& run = {},
                             const QString& unitOverride = {});
    void removeTrace(int index);
    void clear();

    const std::vector<FamilyTrace>& traces() const { return traces_; }
    const FamilyTrace& traceAt(int index) const;
    FamilyTrace& mutableTraceAt(int index);
    int findById(int id) const;  // returns index, or -1 if absent
    int size() const { return static_cast<int>(traces_.size()); }
    bool empty() const { return traces_.empty(); }

    QStringList distinctSignals() const;
    QStringList distinctCorners() const;
    QStringList distinctSweepVars() const;
    QStringList distinctRuns() const;

    std::vector<int> matching(const FamilyFilter& filter) const;
    std::map<QString, std::vector<int>> groupBy(FamilyGroupBy by) const;

    // Selects or deselects traces matching `filter` (at least one criterion required).
    // When exclusive is true, non-matching traces are deselected. Returns matched count.
    int selectFamily(const FamilyFilter& filter, bool selected = true, bool exclusive = false);
    void setTraceSelected(int index, bool selected);
    void clearSelection();
    std::vector<int> selectedIndices() const;
    void setTraceVisible(int index, bool visible);

    // Transposes curves over outer sweep parameter `opts.sweepVar` by slicing at `opts.x0`
    // (interpolating along linear or log10 primary X). Fails closed on missing parameter,
    // mismatched sweep lengths or parameter grids across groups, duplicate sweep points,
    // non-monotonic primary X, non-finite values, incompatible units within a group, or out-of-range x0.
    std::vector<FamilyTrace> swapSweepAxis(const SweepSliceOptions& opts) const;

    QJsonObject toJson() const;
    static FamilyIndex fromJson(const QJsonObject& obj);  // strict fail-closed

private:
    std::vector<FamilyTrace> traces_;
    int nextId_ = 1;
};

class StripLayout {
public:
    struct Entry {
        int id = 0;
        int stripIndex = 0;
        YAxis yAxis = YAxis::Auto;
        bool visible = true;
        bool selected = false;
    };

    struct AxisWarning {
        int strip = 0;
        YAxis axis = YAxis::Left;  // always Left or Right
        QStringList units;
        QString message;
    };

    FamilyGroupBy groupBy() const { return groupBy_; }
    const std::vector<Entry>& entries() const { return entries_; }

    // Captures current strip/axis/visibility/selection assignments from `index`.
    void capture(const FamilyIndex& index);
    // Applies captured layout entries back onto `index` (fails closed on unknown/duplicate ids).
    void applyTo(FamilyIndex& index) const;

    // Assigns each distinct family (sorted deterministically) to its own contiguous strip 0..K-1.
    int stripByFamily(FamilyIndex& index, FamilyGroupBy by = FamilyGroupBy::Signal);
    // Places every trace in its own strip 0..N-1.
    int splitAll(FamilyIndex& index);
    // Moves ONLY the selected traces into `targetStrip` (-1: minimum strip among selected traces;
    // stripCount: a new strip below) and compacts empty strip indices. Fails closed if nothing
    // is selected, only 1 trace is selected with targetStrip == -1, or targetStrip is out of range.
    int combineSelectedStrips(FamilyIndex& index, int targetStrip = -1);
    // Remaps distinct used strip indices to contiguous 0..K-1 preserving relative order.
    int compactStrips(FamilyIndex& index);

    // Sets a single trace's Y-axis assignment and returns any unit-mixing warnings for its strip.
    std::vector<AxisWarning> setTraceYAxis(FamilyIndex& index, int traceIndex, YAxis axis);
    // Sets all selected traces' Y-axis assignment (fails closed if none selected) and returns warnings.
    std::vector<AxisWarning> setSelectedYAxis(FamilyIndex& index, YAxis axis);

    static int stripCount(const FamilyIndex& index);
    static std::vector<int> tracesInStrip(const FamilyIndex& index, int strip);
    // Resolves Auto to Left or Right (explicit Left anchors Left, else first Auto trace in strip).
    static YAxis resolveAxis(const FamilyIndex& index, int traceIndex);
    static std::vector<AxisWarning> validateStripUnits(const FamilyIndex& index, int strip);
    static std::vector<AxisWarning> validateUnits(const FamilyIndex& index);

    QJsonObject toJson() const;
    static StripLayout fromJson(const QJsonObject& obj);  // strict fail-closed

private:
    FamilyGroupBy groupBy_ = FamilyGroupBy::Signal;
    std::vector<Entry> entries_;
};

class FamilyPanel : public QWidget {
    Q_OBJECT
public:
    explicit FamilyPanel(QWidget* parent = nullptr);

    void setIndex(FamilyIndex index);
    const FamilyIndex& index() const { return index_; }
    const StripLayout& layout() const { return layout_; }

    void setGroupBy(FamilyGroupBy by);
    FamilyGroupBy groupBy() const { return groupBy_; }

    QTreeWidget* tree() const { return tree_; }
    QComboBox* groupByCombo() const { return groupByCombo_; }
    QPushButton* stripByFamilyButton() const { return stripByFamilyBtn_; }
    QPushButton* combineSelectedButton() const { return combineSelectedBtn_; }
    QPushButton* swapXAxisButton() const { return swapXAxisBtn_; }
    QPushButton* assignLeftYButton() const { return assignLeftBtn_; }
    QPushButton* assignRightYButton() const { return assignRightBtn_; }
    QLabel* statusLabel() const { return status_; }
    QLabel* warningLabel() const { return warning_; }

    std::vector<int> selectedTraceIndices() const;
    const std::vector<FamilyTrace>& lastSwapped() const { return lastSwapped_; }

    void refresh();
    int stripByFamily(FamilyGroupBy by);
    int combineSelected(int targetStrip = -1);
    std::vector<FamilyTrace> swapSweepAxis(const SweepSliceOptions& opts);
    std::vector<StripLayout::AxisWarning> assignSelectedYAxis(YAxis axis);

signals:
    void layoutChanged();
    void selectionChanged();
    void sweepAxisSwapped(const std::vector<app::FamilyTrace>& traces);
    void warningsChanged(const std::vector<app::StripLayout::AxisWarning>& warnings);

private:
    void syncSelectionFromTree();
    void openSwapDialog();
    void updateWarnings();
    void runAction(const std::function<void()>& fn);

    FamilyIndex index_;
    StripLayout layout_;
    FamilyGroupBy groupBy_ = FamilyGroupBy::Signal;
    std::vector<FamilyTrace> lastSwapped_;
    bool refreshing_ = false;

    QComboBox* groupByCombo_ = nullptr;
    QTreeWidget* tree_ = nullptr;
    QPushButton* stripByFamilyBtn_ = nullptr;
    QPushButton* combineSelectedBtn_ = nullptr;
    QPushButton* swapXAxisBtn_ = nullptr;
    QPushButton* assignLeftBtn_ = nullptr;
    QPushButton* assignRightBtn_ = nullptr;
    QLabel* warning_ = nullptr;
    QLabel* status_ = nullptr;
};

}  // namespace app
