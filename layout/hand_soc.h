// A chip put together by hand: its blocks on the die, the wires drawn between them, what is not joined yet or lies wrong, and the layout it is written as.
#pragma once
#include "oadb/oadb.h"

#include <QPointF>
#include <QRectF>
#include <QString>
#include <QStringList>

#include <vector>

namespace layout {

enum class SocFlowPolicy {
    ManualOnly = 0,     // 100% Manual Build; OpenROAD/Auto-PnR Locked OFF; Verification Engines Active
    HybridPerStage = 1  // Per-stage Manual vs. Auto opt-in; Verification Always Active
};

struct LswLayerSpec {
    QString name;
    int gdsLayer = 8;
    int gdsDatatype = 0;
    QString prefDir;      // "H", "V", "VIA", "WELL", "PG"
    double minWidthUm = 0.2;
    double pitchUm = 0.4;
    QString color;  // #rrggbb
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
    QString color;  // #rrggbb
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

QRectF blockFootprint(const ManualMacroBlock& b);  // as it is turned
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

}  // namespace layout
