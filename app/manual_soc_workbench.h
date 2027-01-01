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
#include "layout/hand_soc.h"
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

using layout::SocFlowPolicy;
using layout::LswLayerSpec;
using layout::ManualMacroBlock;
using layout::ManualWireRoute;
using layout::ManualPinMarker;
using layout::ManualRatsnestEdge;
using layout::ManualLocalDrcIssue;
using layout::SocStageSpec;
using layout::ManualSocDesignState;
using layout::ManualSocFlowConfig;
using layout::SocBlockStatus;
using layout::blockFootprint;
using layout::defaultLswLayers;
using layout::defaultManualSocStages;
using layout::buildDefaultManualSocFloorplan;
using layout::recomputeManualSocMetricsAndDrc;
using layout::isStageAutomationAllowed;
using layout::scaffoldManualSocHierarchy;
using layout::inspectWorkspaceSocBlocks;
using layout::commitManualSocToWorkspace;

enum class ManualCadTool {
    SelectMove = 0,
    DrawWire = 1,
    GuardRing = 2,
    PlacePin = 3,
    Ruler = 4
};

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
