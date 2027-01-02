#pragma once
// Timing path inspector (P1 gap T1): structured timing path model, strict wildcard filtering
// (from/through/to/kind/clock), colour-coded schematic widget for data, launch clock, capture
// clock, and clock reconvergence point (CRP), summary/clock/data tabs, and follow-selection.
#include "app/selection_bus.h"
#include "app/theme.h"

#include <QColor>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QPointF>
#include <QRectF>
#include <QRegularExpression>
#include <QString>
#include <QWidget>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QTableWidget;
class QTabWidget;
class QTreeWidget;

namespace app {

enum class PathRole { Data, LaunchClock, CaptureClock, Crp };

QString pathRoleName(PathRole role);
QColor pathRoleColor(PathRole role, const Theme& theme = Theme::current());

struct PathPoint {
    QString instance;
    QString cell;
    QString pin;
    QString net;
    double xUm = 0.0;
    double yUm = 0.0;
    double arrivalNs = 0.0;
    double incrNs = 0.0;
    double slewNs = 0.0;
    double capPf = -1.0;  // < 0: not reported
    QString edge;         // "r", "f", or empty
    PathRole role = PathRole::Data;
    bool isCrp = false;

    QString displayName() const;
    QJsonObject toJson() const;
    static bool fromJson(const QJsonObject& obj, PathPoint* out, QString* error = nullptr);
};

struct PathSegment {
    QString fromName;
    QString toName;
    QString net;
    QPointF fromUm;
    QPointF toUm;
    double delayNs = 0.0;
    bool isNet = false;  // false: cell/arc delay, true: wire/net delay
    PathRole role = PathRole::Data;

    QJsonObject toJson() const;
    static bool fromJson(const QJsonObject& obj, PathSegment* out, QString* error = nullptr);
};

struct PathOverlaySeg {
    QPointF fromUm;
    QPointF toUm;
    PathRole role = PathRole::Data;
    QColor color;
    QString label;
    double delayNs = 0.0;
    bool isCrpMarker = false;
};

struct TimingPath {
    QString id;
    QString kind = "setup";  // "setup" or "hold"
    QString group;
    QString startpoint;
    QString endpoint;
    QString launchClock;
    QString captureClock;
    QString delayType;  // e.g. "max" or "min"
    double slackNs = 0.0;
    double arrivalNs = 0.0;
    double requiredNs = 0.0;
    double crpNs = 0.0;
    QString crpPoint;  // empty when no common reconvergence point is present
    QList<PathSegment> launchClockSegs;
    QList<PathSegment> captureClockSegs;
    QList<PathSegment> dataSegs;
    QList<PathPoint> points;

    bool hasCrp() const;
    // Builds multi-colour overlay segments (launch clock, capture clock, data, and CRP marker) for LayoutViewer.
    QList<PathOverlaySeg> overlaySegments(const Theme& theme = Theme::current()) const;
    QJsonObject toJson() const;
    // Accepts both rich PathInspector JSON and flow_slacks' shownPath() JSON. Fails closed on bad fields or non-finite numbers.
    static bool fromJson(const QJsonObject& obj, TimingPath* out, QString* error = nullptr);
};

// Finds the deepest shared clock node between launch and capture clock segments (excluding a lone root port unless depth >= 2).
// Returns empty string when launch and capture clocks do not share an internal branch.
QString detectCrpPoint(const TimingPath& path, QPointF* whereUm = nullptr);

// Fail-closed anchored wildcard filter (QRegularExpression::NonPathWildcardConversion).
// kind: "", "setup", or "hold". Any invalid kind or wildcard regex sets *ok=false (if provided),
// writes a plain-word explanation to *error (if provided), and returns an empty list.
QList<TimingPath> filterPaths(const QList<TimingPath>& paths,
                              const QString& fromGlob = {},
                              const QString& throughGlob = {},
                              const QString& toGlob = {},
                              const QString& kind = {},
                              const QString& clock = {},
                              QString* error = nullptr,
                              bool* ok = nullptr);

// Colour-coded timing path schematic widget: launch clock, data path, capture clock, and CRP marker.
class PathDiagramWidget : public QWidget {
    Q_OBJECT
public:
    explicit PathDiagramWidget(QWidget* parent = nullptr);

    void setPath(const TimingPath& path);
    void clear();
    bool hasPath() const { return hasPath_; }
    const TimingPath& path() const { return path_; }
    bool hasCrpMarker() const { return hasCrpMarker_; }
    QPointF crpMarkerPos() const { return crpMarkerPos_; }
    QString tooltipAt(const QPointF& pos) const;

    QSize sizeHint() const override { return {520, 220}; }
    QSize minimumSizeHint() const override { return {260, 150}; }

signals:
    void nodeClicked(const QString& name, PathRole role);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    struct HitItem {
        QRectF area;
        QString name;
        QString tooltip;
        PathRole role = PathRole::Data;
    };

    void rebuildAndPaint(QPainter* painter);

    TimingPath path_;
    bool hasPath_ = false;
    bool hasCrpMarker_ = false;
    QPointF crpMarkerPos_;
    QList<HitItem> hitItems_;
    int hovered_ = -1;
};

class PathInspector : public QWidget {
    Q_OBJECT
public:
    explicit PathInspector(QWidget* parent = nullptr);

    void setPaths(const QList<TimingPath>& paths);
    const QList<TimingPath>& allPaths() const { return allPaths_; }
    const QList<TimingPath>& filteredPaths() const { return filteredPaths_; }

    void setFilters(const QString& fromGlob,
                    const QString& throughGlob,
                    const QString& toGlob,
                    const QString& kind = {},
                    const QString& clock = {});
    bool applyFilter(QString* error = nullptr);
    void clearFilters();

    bool selectPath(int filteredIndex);
    bool selectPathById(const QString& id);
    const TimingPath* currentPath() const;

    void setFollowSelection(bool on);
    bool followSelection() const;

    QTabWidget* tabs() const { return tabs_; }
    QTreeWidget* summaryTree() const { return summaryTree_; }
    QTreeWidget* clockTree() const { return clockTree_; }
    QTreeWidget* dataTree() const { return dataTree_; }
    QTableWidget* pathTable() const { return pathTable_; }
    PathDiagramWidget* diagram() const { return diagram_; }
    QLabel* errorLabel() const { return errorLabel_; }
    QLineEdit* fromEdit() const { return fromEdit_; }
    QLineEdit* throughEdit() const { return throughEdit_; }
    QLineEdit* toEdit() const { return toEdit_; }
    QComboBox* kindCombo() const { return kindCombo_; }
    QLineEdit* clockEdit() const { return clockEdit_; }
    QCheckBox* followCheck() const { return followCheck_; }

    QJsonObject state() const;

public slots:
    void onSelectionChanged(const WorkItem& item);
    void onSelectionName(const QString& name);

signals:
    void pathSelected(const TimingPath& path);
    void layoutHighlightRequested(const QList<PathOverlaySeg>& segments);
    void followSelectionChanged(bool enabled);
    void filterError(const QString& message);

private:
    void populateTable();
    void populateDetails(const TimingPath* path);
    void showError(const QString& message);
    void clearSelectionDetails();

    QList<TimingPath> allPaths_;
    QList<TimingPath> filteredPaths_;
    int currentIndex_ = -1;
    bool quiet_ = false;

    QLineEdit* fromEdit_ = nullptr;
    QLineEdit* throughEdit_ = nullptr;
    QLineEdit* toEdit_ = nullptr;
    QComboBox* kindCombo_ = nullptr;
    QLineEdit* clockEdit_ = nullptr;
    QCheckBox* followCheck_ = nullptr;
    QLabel* errorLabel_ = nullptr;
    QTableWidget* pathTable_ = nullptr;
    PathDiagramWidget* diagram_ = nullptr;
    QTabWidget* tabs_ = nullptr;
    QTreeWidget* summaryTree_ = nullptr;
    QTreeWidget* clockTree_ = nullptr;
    QTreeWidget* dataTree_ = nullptr;
};

}  // namespace app
