#pragma once
// Abstract clock graph view: hierarchical clock tree with collapsible MetaCells, side-branch collapse, cross-domain
// flylines, arrival-vs-depth latency plot, N×N domain relationship matrix, LCM period-ratio utility for T13, and
// standalone SVG/JSON export. Cell names, domains, delays, and crossings come solely from input JSON or the model.
#include <QColor>
#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QPointF>
#include <QRectF>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>
#include <QWidget>

#include <cstdint>

class QCheckBox;
class QComboBox;
class QLabel;
class QPushButton;
class QSplitter;
class QTableWidget;

namespace app {

class SelectionBus;
struct Theme;

enum class ClockNodeKind {
    Root,
    Buffer,
    Inverter,
    Gate,
    Mux,
    Divider,
    Sink,
    MetaCell
};

QString clockNodeKindName(ClockNodeKind kind);
bool parseClockNodeKind(const QString& text, ClockNodeKind* out);

enum class ClockRelation {
    Same,
    Synchronous,
    Generated,
    Asynchronous,
    Exclusive,
    Unknown
};

QString clockRelationName(ClockRelation rel);
bool parseClockRelation(const QString& text, ClockRelation* out);

struct ClockNode {
    QString id;
    QString name;
    QString cellType;
    ClockNodeKind kind = ClockNodeKind::Sink;
    QString domain;
    QString parentId;
    QStringList children;
    int depth = 0;
    double arrival_ns = 0.0;
    double arrivalDelta_ns = 0.0;
    double slew_ns = 0.0;
    int fanout = 0;
    bool isCollapsed = false;
    int collapsedCount = 0;
    double minArrival_ns = 0.0;
    double maxArrival_ns = 0.0;
    double avgArrival_ns = 0.0;
    QStringList memberIds;
    QPointF diePos_um;
    bool hasDiePos = false;
};

struct ClockCrossing {
    QString fromDomain;
    QString toDomain;
    int pathCount = 0;
    double worstSlack_ns = 0.0;
    bool hasSlack = false;
    ClockRelation relation = ClockRelation::Unknown;
    bool isSafe = true;
    QStringList endpointIds;

    bool isFailing() const { return !isSafe || (hasSlack && worstSlack_ns < 0.0); }
    bool hasData() const { return pathCount > 0 || (relation != ClockRelation::Unknown && relation != ClockRelation::Same); }
};

struct ClockDomainInfo {
    QString name;
    double period_ns = 0.0;  // 0 means unspecified; negative rejected
    QString sourceNodeId;
    QString masterDomain;
    int multiplyBy = 1;
    int divideBy = 1;
    double phaseOffset_ns = 0.0;
    double minLatency_ns = 0.0;
    double maxLatency_ns = 0.0;
    double skew_ns = 0.0;
    int sinkCount = 0;
    QColor color;  // invalid => derived deterministically from Theme
};

// Shared period-ratio / LCM helper for cross-domain clock axes (T13).
struct ClockDomainRatio {
    bool valid = false;
    QString domainA;
    QString domainB;
    double periodA_ns = 0.0;
    double periodB_ns = 0.0;
    int64_t ratioA = 0;          // ratioA * periodA_ns ~= commonPeriod_ns
    int64_t ratioB = 0;          // ratioB * periodB_ns ~= commonPeriod_ns
    double commonPeriod_ns = 0.0;
    double relativeError = 0.0;
    bool isHarmonic = false;
    bool isAsynchronous = false;
    QString reason;
};

struct ClockDomainMatrix {
    QStringList domains;
    QVector<QVector<ClockCrossing>> cells;  // [fromIdx][toIdx]

    int size() const { return (int)domains.size(); }
    int indexOf(const QString& domain) const;
    void resizeForDomains(const QStringList& domainNames);
    const ClockCrossing* crossing(const QString& fromDomain, const QString& toDomain) const;
    ClockCrossing* mutableCrossing(const QString& fromDomain, const QString& toDomain);
    void setCrossing(const ClockCrossing& c, bool symmetric = false);

    QJsonObject toJson() const;
    static bool fromJson(const QJsonObject& obj, ClockDomainMatrix* out, QString* error = nullptr);
};

class ClockGraphModel {
public:
    static constexpr int kSchemaVersion = 1;

    void clear();
    bool isEmpty() const { return originalNodes_.isEmpty() && domains_.isEmpty(); }

    // Atomic replacement: validates everything before mutating *this.
    bool setGraph(const QVector<ClockNode>& nodes,
                  const QVector<ClockDomainInfo>& domains,
                  const QVector<ClockCrossing>& crossings,
                  QString* error = nullptr);

    // Parses either a full flow_clock_tree result ({"clocks": [...]}) or a single clock tree object ({"clock": ..., "nodes": [...]}).
    bool fromFlowClockTreeJson(const QJsonObject& json, QString* error = nullptr);

    // Schema v1 round-trip serialization.
    bool fromJson(const QJsonObject& json, QString* error = nullptr);
    QJsonObject toJson() const;

    // Deterministic graph compression (rebuilds active view without altering real domain skew metrics).
    int collapseMetaCells(int minGroupSize = 2);
    bool expandMetaCell(const QString& metaId);
    bool collapseSubtree(const QString& nodeId, bool collapsed);
    bool collapseSideBranches(const QString& focusNodeId, QString* error = nullptr);
    void expandAll();

    // Active (compressed) nodes and canonical (uncompressed) nodes.
    const QVector<ClockNode>& nodes() const { return nodes_; }
    const QVector<ClockNode>& originalNodes() const { return originalNodes_; }
    const ClockNode* findNode(const QString& id) const;
    const ClockNode* findOriginalNode(const QString& id) const;
    QVector<ClockNode> nodesInDomain(const QString& domain) const;

    const QVector<ClockDomainInfo>& domains() const { return domains_; }
    const ClockDomainInfo* findDomain(const QString& name) const;
    const ClockDomainMatrix& matrix() const { return matrix_; }
    QVector<ClockCrossing> crossings() const;

    int sinkCount() const;
    int visibleNodeCount() const { return (int)nodes_.size(); }
    int originalNodeCount() const { return (int)originalNodes_.size(); }
    int hiddenNodeCount() const;
    int metaCellCount() const { return (int)metaGroups_.size(); }
    bool isNodeVisible(const QString& id) const;
    bool isMetaCell(const QString& nodeId) const;
    QStringList metaMemberIds(const QString& metaId) const;
    QSet<QString> spineOf(const QString& nodeId) const;

    // Overflow-guarded rational period ratio / LCM computation for T13.
    ClockDomainRatio computeDomainRatio(const QString& domainA, const QString& domainB,
                                        int maxCycles = 1024, double relTol = 1e-6) const;
    static ClockDomainRatio computePeriodRatio(double periodA_ns, double periodB_ns,
                                               int maxCycles = 1024, double relTol = 1e-6);

    static QColor domainColor(const QString& domainName, const Theme& theme, int domainIndex = -1);
    QColor resolvedDomainColor(const QString& domainName, const Theme& theme) const;

private:
    struct MetaGroup {
        QString id;
        QString parentId;
        QString domain;
        QString cellType;
        ClockNodeKind kind = ClockNodeKind::Sink;
        QStringList memberIds;
        QStringList hiddenIds;
    };

    void recomputeMetrics();
    void rebuildView();
    bool hasHiddenSubtree(const QString& realNodeId) const;
    QString linearRoleSignature(const QString& realNodeId, QStringList* subtreeIds) const;

    QVector<ClockNode> originalNodes_;
    QHash<QString, int> originalIndex_;
    QVector<ClockNode> nodes_;
    QHash<QString, int> nodeIndex_;
    QVector<ClockDomainInfo> domains_;
    QHash<QString, int> domainIndex_;
    ClockDomainMatrix matrix_;
    QSet<QString> collapsedSubtreeIds_;
    QVector<MetaGroup> metaGroups_;
    int nextMetaSeq_ = 1;
};

class ClockGraphCanvas : public QWidget {
    Q_OBJECT
public:
    explicit ClockGraphCanvas(QWidget* parent = nullptr);

    void setModel(ClockGraphModel* model);
    ClockGraphModel* model() const { return model_; }
    void refresh();

    void setDomainFilter(const QString& domain);
    QString domainFilter() const { return domainFilter_; }

    void setShowFlylines(bool show);
    bool showFlylines() const { return showFlylines_; }

    void setOrientation(Qt::Orientation orientation);
    Qt::Orientation orientation() const { return orientation_; }

    void setSelectedNode(const QString& nodeId);
    QString selectedNode() const { return selectedNodeId_; }

    void fitToView();
    void zoomBy(double factor, const QPointF& anchor = QPointF());
    double zoom() const { return zoom_; }

    QString nodeAt(const QPointF& widgetPos) const;
    QRectF nodeRectInWidget(const QString& nodeId) const;

    bool exportSvg(QString* out, QString* error = nullptr) const;
    bool saveSvgFile(const QString& path, QString* error = nullptr) const;

    QSize sizeHint() const override { return {760, 420}; }

signals:
    void nodeSelected(const QString& nodeId);
    void metaCellToggled(const QString& metaId);
    void crossingSelected(const QString& fromDomain, const QString& toDomain);

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;

private:
    struct LayoutNode {
        QString id;
        QString domain;
        QRectF rect;  // scene coordinates
    };
    struct LayoutLane {
        QString domain;
        QRectF rect;
        QPointF anchor;
        QString label;
        QColor color;
    };
    struct FlylineInfo {
        ClockCrossing crossing;
        QPointF p0, c1, c2, p1;
        QPointF labelPos;
        QString label;
    };

    void rebuildLayout();
    QPointF sceneToWidget(const QPointF& scenePt) const;
    QPointF widgetToScene(const QPointF& widgetPt) const;
    QRectF sceneToWidget(const QRectF& sceneRect) const;
    QString nodeTooltip(const ClockNode& node) const;
    QString crossingAt(const QPointF& widgetPos, QString* fromDomain, QString* toDomain) const;
    void applyFit();

    ClockGraphModel* model_ = nullptr;
    QString domainFilter_;
    bool showFlylines_ = true;
    Qt::Orientation orientation_ = Qt::Horizontal;
    QString selectedNodeId_;
    QString hoveredNodeId_;

    QVector<LayoutNode> layoutNodes_;
    QHash<QString, int> layoutIndex_;
    QVector<LayoutLane> layoutLanes_;
    QVector<FlylineInfo> flylines_;
    QRectF sceneBounds_;

    double zoom_ = 1.0;
    QPointF pan_;  // widget-space translation applied after zoom
    bool pendingFit_ = true;
    bool panning_ = false;
    QPointF lastPanPos_;
};

class ClockLatencyPlot : public QWidget {
    Q_OBJECT
public:
    explicit ClockLatencyPlot(QWidget* parent = nullptr);

    void setModel(ClockGraphModel* model);
    void refresh();
    void setDomainFilter(const QString& domain);
    void setSelectedNode(const QString& nodeId);
    QString selectedNode() const { return selectedNodeId_; }

    QString nodeAt(const QPointF& widgetPos) const;
    QPointF nodePosInWidget(const QString& nodeId) const;

    QSize sizeHint() const override { return {420, 220}; }

signals:
    void nodeSelected(const QString& nodeId);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;

private:
    QRectF plotRect() const;
    void computeRanges(int* maxDepth, double* minArr, double* maxArr) const;
    QPointF pointFor(const ClockNode& node, const QRectF& pr, int maxDepth, double minArr, double maxArr) const;
    double yForArrival(double arrival_ns, const QRectF& pr, double minArr, double maxArr) const;
    QVector<ClockNode> visibleNodes() const;

    ClockGraphModel* model_ = nullptr;
    QString domainFilter_;
    QString selectedNodeId_;
    QString hoveredNodeId_;
};

class ClockDomainMatrixWidget : public QWidget {
    Q_OBJECT
public:
    explicit ClockDomainMatrixWidget(QWidget* parent = nullptr);

    void setModel(ClockGraphModel* model);
    void refresh();
    void selectCrossing(const QString& fromDomain, const QString& toDomain);
    int domainCount() const;
    QTableWidget* table() const { return table_; }

    QSize sizeHint() const override { return {420, 220}; }

signals:
    void crossingSelected(const QString& fromDomain, const QString& toDomain);

private:
    void applyTheme();

    ClockGraphModel* model_ = nullptr;
    QLabel* title_ = nullptr;
    QTableWidget* table_ = nullptr;
    bool updating_ = false;
};

class ClockGraphPanel : public QWidget {
    Q_OBJECT
public:
    explicit ClockGraphPanel(QWidget* parent = nullptr);

    ClockGraphModel* model() { return &model_; }
    const ClockGraphModel* model() const { return &model_; }

    void setSelectionBus(SelectionBus* bus, const QString& viewKey = QStringLiteral("clock_graph"));
    SelectionBus* selectionBus() const { return selectionBus_; }

    bool loadJson(const QJsonObject& json, QString* error = nullptr);
    bool loadFlowClockTreeJson(const QJsonObject& json, QString* error = nullptr);
    void setDomainFilter(const QString& domain);
    void setShowFlylines(bool show);
    void collapseMetaCells(int minGroupSize = 2);
    bool collapseSideBranches(const QString& focusNodeId = QString(), QString* error = nullptr);
    void expandAll();
    void selectNode(const QString& nodeId);
    void fitToView();

    bool exportSvg(QString* out, QString* error = nullptr) const;
    bool saveSvgFile(const QString& path, QString* error = nullptr) const;
    bool exportJson(QJsonObject* out, QString* error = nullptr) const;
    bool saveJsonFile(const QString& path, QString* error = nullptr) const;

    ClockGraphCanvas* canvas() const { return canvas_; }
    ClockLatencyPlot* latencyPlot() const { return latencyPlot_; }
    ClockDomainMatrixWidget* matrixWidget() const { return matrixWidget_; }
    QString statusText() const;

    QSize sizeHint() const override { return {1100, 720}; }

signals:
    void nodeSelected(const QString& nodeId);
    void crossingSelected(const QString& fromDomain, const QString& toDomain);

private:
    void refreshAll(bool fit = false);
    void rebuildDomainCombo();
    void updateStatusForNode(const QString& nodeId);
    void updateStatusForCrossing(const QString& fromDomain, const QString& toDomain);
    void updateStatusDefault();
    void emitSelectionToBus(const ClockNode& node);
    void emitCrossingToBus(const QString& fromDomain, const QString& toDomain);
    void applyTheme();

    ClockGraphModel model_;
    SelectionBus* selectionBus_ = nullptr;
    QString viewKey_ = QStringLiteral("clock_graph");
    bool quiet_ = false;

    QWidget* toolbar_ = nullptr;
    QComboBox* domainCombo_ = nullptr;
    QPushButton* collapseMetaBtn_ = nullptr;
    QPushButton* collapseSideBtn_ = nullptr;
    QPushButton* expandAllBtn_ = nullptr;
    QCheckBox* flylinesCheck_ = nullptr;
    QPushButton* fitBtn_ = nullptr;
    QPushButton* exportSvgBtn_ = nullptr;
    QPushButton* exportJsonBtn_ = nullptr;

    QSplitter* mainSplitter_ = nullptr;
    QSplitter* bottomSplitter_ = nullptr;
    ClockGraphCanvas* canvas_ = nullptr;
    ClockLatencyPlot* latencyPlot_ = nullptr;
    ClockDomainMatrixWidget* matrixWidget_ = nullptr;
    QLabel* statusLabel_ = nullptr;
};

}  // namespace app
