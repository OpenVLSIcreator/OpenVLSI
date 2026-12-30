#pragma once
// Manual Full-Custom SoC Builder & Verification-Only Signoff Cockpit:
//   - Virtuoso EXL / Custom Compiler-grade CAD UI for building an entire SoC 100% by hand:
//     * Left Dock: LSW Layer Selection Window (AV/NV/AS/NS, color/dir/pitch) + SoC Block Hierarchy Tree
//     * Center Viewport: Interactive Zoom/Pan Die Floorplan & Hand-Routing Canvas (direct macro drag/rotate,
//       orthogonal multi-layer wire/bus/shield routing with auto-vias, guard-ring stamping, pin placement,
//       CAD ruler, live Ratsnest/HPWL, Power Mesh, Clock H-Tree, Congestion map, Real-Time DRC Halos)
//     * Right Dock: Selected Block/Wire Inspector, Live Electrical/Physical HUD, Verification-Only Signoff Cockpit
//     * Bottom Dock: RVE Live DRC & Ratsnest Navigator (click-to-zoom), 8-Stage Manual vs Auto Matrix, Signoff Log
//   - Commits the entire hand-built floorplan, guard rings, power grid, clock tree, pins, and wires directly
//     into real oadb::Workspace layout geometry (openable in LayoutViewer, 3D MoM Visualizer, DRC/LVS, GDSII).
#include "oadb/oadb.h"

#include <QColor>
#include <QJsonObject>
#include <QPointF>
#include <QRectF>
#include <QString>
#include <QStringList>
#include <QWidget>

#include <vector>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QSpinBox;
class QTableWidget;
class QTabWidget;
class QTreeWidget;

namespace app {

class Session;

enum class SocFlowPolicy {
    ManualOnly = 0,     // 100% Manual Build; OpenROAD/Auto-PnR Locked OFF; Verification Engines Active
    HybridPerStage = 1  // Per-stage Manual vs. Auto opt-in; Verification Always Active
};

enum class ManualCadTool {
    SelectMove = 0,
    DrawWire = 1,
    GuardRing = 2,
    PlacePin = 3,
    Ruler = 4
};

struct LswLayerSpec {
    QString name;
    int gdsLayer = 8;
    int gdsDatatype = 0;
    QString prefDir;      // "H", "V", "VIA", "WELL", "PG"
    double minWidthUm = 0.2;
    double pitchUm = 0.4;
    QColor color;
    bool visible = true;
    bool selectable = true;
};

struct ManualMacroBlock {
    QString name;
    QString role;
    QString domain;       // "Digital", "SRAM", "Analog", "IO"
    QString powerDomain;  // "VDD_CORE", "VDD_SRAM", "AVDD", "VDD_IO"
    double xUm = 0.0;
    double yUm = 0.0;
    double wUm = 200.0;
    double hUm = 160.0;
    int rotDeg = 0;       // 0, 90, 180, 270
    double haloUm = 15.0;
    bool hasGuardRing = false;
    QColor color;
    bool hasSchematic = false;
    bool hasLayout = false;
};

struct ManualWireRoute {
    QString net;
    QString layerName;
    int gdsLayer = 8;
    double widthUm = 4.0;
    int busBits = 1;
    bool shielded = false;
    std::vector<QPointF> pointsUm;
    std::vector<QPointF> viaPointsUm;
};

struct ManualPinMarker {
    QString name;
    QString layerName;
    int gdsLayer = 30;
    QPointF atUm;
};

struct ManualRatsnestEdge {
    QString net;
    QString fromBlock;
    QString toBlock;
    QPointF p0Um;
    QPointF p1Um;
    bool routed = false;
};

struct ManualLocalDrcIssue {
    QString rule;
    QString severity;     // "ERROR", "WARN"
    QString target;
    QString message;
    QRectF boxUm;
};

struct SocStageSpec {
    QString id;
    QString title;
    bool verificationOnly = false;
    bool manual = true;
    QString toolHint;
};

struct ManualSocDesignState {
    double dieWidthUm = 1600.0;
    double dieHeightUm = 1200.0;
    double coreMarginUm = 90.0;
    double snapUm = 10.0;
    double pgPitchUm = 160.0;
    double pgWidthUm = 10.0;
    std::vector<LswLayerSpec> layers;
    std::vector<ManualMacroBlock> blocks;
    std::vector<ManualWireRoute> wires;
    std::vector<ManualPinMarker> pins;
    std::vector<ManualRatsnestEdge> ratsnest;
    std::vector<ManualLocalDrcIssue> drcIssues;
    double totalHpwlMm = 0.0;
    double macroUtilPct = 0.0;
    double estIrDropMv = 0.0;
    double estClkSkewPs = 0.0;
    int routedNets = 0;
};

struct ManualSocFlowConfig {
    SocFlowPolicy policy = SocFlowPolicy::ManualOnly;
    QString library = QStringLiteral("manual_soc");
    QString topCell = QStringLiteral("soc_top");
    std::vector<SocStageSpec> stages;
};

struct SocBlockStatus {
    QString cell;
    QString role;
    bool hasSchematic = false;
    bool hasLayout = false;
};

// Pure geometry / DRC / HPWL / OADB helpers (unit-testable)
std::vector<LswLayerSpec> defaultLswLayers();
std::vector<SocStageSpec> defaultManualSocStages();
ManualSocDesignState buildDefaultManualSocFloorplan();
void recomputeManualSocMetricsAndDrc(ManualSocDesignState& ds);
bool isStageAutomationAllowed(const ManualSocFlowConfig& cfg, const QString& stageId);
bool scaffoldManualSocHierarchy(oadb::Workspace& ws,
                                const std::string& libraryName,
                                const QStringList& extraBlocks = {},
                                QString* summaryOut = nullptr);
std::vector<SocBlockStatus> inspectWorkspaceSocBlocks(oadb::Workspace& ws, const std::string& libraryName);
bool commitManualSocToWorkspace(oadb::Workspace& ws,
                                const std::string& libraryName,
                                const std::string& topCell,
                                const ManualSocDesignState& ds,
                                int* shapesWrittenOut = nullptr,
                                QString* summaryOut = nullptr);

class ManualSocCanvas;

class ManualSocWorkbenchWidget : public QWidget {
    Q_OBJECT
public:
    explicit ManualSocWorkbenchWidget(Session* session = nullptr, QWidget* parent = nullptr);

    void setPolicy(SocFlowPolicy policy);
    void setStageManual(const QString& stageId, bool manual);
    void setLibrary(const QString& libraryName);
    void setTool(ManualCadTool tool);
    void setActiveLayer(int layerIndex);
    bool setActiveLayerByName(const QString& name);
    bool moveBlock(const QString& name, double xUm, double yUm, int rotDeg = -1);
    bool toggleGuardRing(const QString& name, bool on);
    void addBlock(const QString& name, const QString& domain, double xUm, double yUm, double wUm, double hUm);
    void addWire(const QString& net, const QString& layerName, double widthUm, int busBits, bool shielded, const std::vector<QPointF>& pointsUm);
    void addPin(const QString& name, const QString& layerName, double xUm, double yUm);
    void setOverlays(bool ratsnest, bool powerMesh, bool clockTree, bool liveDrc, bool congestion);
    bool scaffoldStarterSoc(const QString& libraryName = {});
    bool commitToWorkspace(QString* summaryOut = nullptr);
    void refreshBlocks();
    void setTab(int tabIndex);  // 0=DRC & Ratsnest RVE, 1=Manual vs Auto Stages, 2=Signoff Log

    bool automationAllowed(const QString& stageId) const;
    const ManualSocFlowConfig& config() const { return cfg_; }
    const ManualSocDesignState& design() const { return design_; }
    QJsonObject stateJson() const;

signals:
    void stateChanged();

private:
    void rebuildLswTable();
    void rebuildBlockTree();
    void rebuildInspectorFromSelection();
    void rebuildStageTable();
    void rebuildRveTable();
    void updateHudAndPolicy();
    QString selectedBlockName() const;
    void runSessionCmd(const QString& cmd, const QJsonObject& args, const QString& label);
    void appendLog(const QString& msg);

    Session* session_ = nullptr;
    ManualSocFlowConfig cfg_;
    ManualSocDesignState design_;
    int selectedBlockIdx_ = 0;
    int activeLayerIdx_ = 3;  // M1 default
    ManualCadTool activeTool_ = ManualCadTool::SelectMove;

    QComboBox* policyBox_ = nullptr;
    QLineEdit* libEdit_ = nullptr;
    QComboBox* snapBox_ = nullptr;
    QSpinBox* busBitsSpin_ = nullptr;
    QDoubleSpinBox* wireWidthSpin_ = nullptr;
    QCheckBox* shieldCheck_ = nullptr;

    QPushButton* toolSelectBtn_ = nullptr;
    QPushButton* toolWireBtn_ = nullptr;
    QPushButton* toolGuardBtn_ = nullptr;
    QPushButton* toolPinBtn_ = nullptr;
    QPushButton* toolRulerBtn_ = nullptr;

    QCheckBox* ovRatsnest_ = nullptr;
    QCheckBox* ovPowerMesh_ = nullptr;
    QCheckBox* ovClockTree_ = nullptr;
    QCheckBox* ovLiveDrc_ = nullptr;
    QCheckBox* ovCongestion_ = nullptr;

    QTableWidget* lswTable_ = nullptr;
    QTreeWidget* blockTree_ = nullptr;
    ManualSocCanvas* canvas_ = nullptr;

    QLabel* policyBanner_ = nullptr;
    QLabel* hudMetricsLabel_ = nullptr;
    QLabel* selBlockTitle_ = nullptr;
    QDoubleSpinBox* blkXSpin_ = nullptr;
    QDoubleSpinBox* blkYSpin_ = nullptr;
    QDoubleSpinBox* blkWSpin_ = nullptr;
    QDoubleSpinBox* blkHSpin_ = nullptr;
    QDoubleSpinBox* blkHaloSpin_ = nullptr;
    QComboBox* blkDomainBox_ = nullptr;
    QCheckBox* blkGuardCheck_ = nullptr;
    bool syncingInspector_ = false;

    QPushButton* autoPlaceBtn_ = nullptr;
    QPushButton* autoRouteBtn_ = nullptr;
    QPushButton* autoFlowBtn_ = nullptr;

    QTabWidget* bottomTabs_ = nullptr;
    QTableWidget* rveTable_ = nullptr;
    QTableWidget* stageTable_ = nullptr;
    QPlainTextEdit* logBox_ = nullptr;
};

}  // namespace app
