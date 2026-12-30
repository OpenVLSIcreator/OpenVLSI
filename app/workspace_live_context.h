#pragma once
// WorkspaceLiveContext: modular live workspace introspection & panel hydration service.
// Extracts real data from the active oadb::Workspace, Shell context, TreeSPICE runs,
// verification runs, RTL/VCD/SPEF/Touchstone workspace files, and command registry
// so every engineering panel opens populated with real chip data instead of blank tables.
#include <QJsonObject>
#include <QString>
#include <QStringList>

namespace app {

class Session;
class Shell;

class HierarchyBrowserWidget;
class ObjectInspectorWidget;
class QueryPanelWidget;
class UserTablesWidget;
class FlylinesPanel;
class ChannelCongestionWidget;
class LocalDrcPanel;
class PhysVerifyWorkbench;
class RuleDeckPanel;
class PowerIntegrityPanel;
class TimingBudgetWidget;
class SiDelayPanel;
class StaticErcWidget;
class IssueBrowserWidget;
class DesignAssistantWidget;
class AnalogAssistPanel;
class ScriptSearchWidget;
class RtlDebugCockpitWidget;
class LintCockpitWidget;
class AtpgWorkbenchWidget;
class EcoWorkbenchWidget;
class ScanDftViewWidget;
class ClockCrossingViewsWidget;
class PowerIntentWidget;
class PowerDiagramWidget;
class PowerDebugWidget;
class UpfCheckerWindow;
class UpfAnalyzeWidget;
class VoltageAreasWidget;
class LowPowerCellsWidget;
class PgPatternDiagramWidget;
class FlowGatesWidget;
class CornerPerfWidget;
class WaveTableWidget;
class TraceInfoWidget;
class PathCompareWidget;
class PathDelayProfileWidget;
class MetricHistogramWidget;
class TimingDriverWidget;
class FuncSafetyPanel;
class VerifManagerWidget;
class VplanWidget;
class RfEmCodesignWidget;
class RfKitCheckPanel;
class ThreeDicWidget;
class RetimingViewWidget;
class BusAliasPanel;
class PythonHooksPanel;
class ScriptParityPanel;
class EquivGateManagerWidget;
class FaultOverlayPanel;
class TxnAnalyzerWidget;
class EcoBufferWidget;
class ClockLcmView;
class TestbenchSummaryWidget;
class OptimizerPanel;
class ExplorationFormWidget;
class DirectPlotDialog;

struct WorkspaceSnapshot {
    QString workspaceDir;
    QString activeLib;
    QString activeCell;
    QString activeView;
    QString activeTech;
    QStringList libraries;
    QStringList rtlFiles;
    QStringList vcdFiles;
    QStringList rawFiles;
    QStringList s2pFiles;
    QStringList spefFiles;
    int totalCells = 0;
    int totalSchematics = 0;
    int totalLayouts = 0;
    int totalShapes = 0;
    int totalInstances = 0;
    QString activeSpiceNetlist;
};

WorkspaceSnapshot captureWorkspaceSnapshot(Session& session, const Shell& shell);

void hydratePanel(HierarchyBrowserWidget* w, Session& session, const Shell& shell);
void hydratePanel(ObjectInspectorWidget* w, Session& session, const Shell& shell);
void hydratePanel(QueryPanelWidget* w, Session& session, const Shell& shell);
void hydratePanel(UserTablesWidget* w, Session& session, const Shell& shell);
void hydratePanel(FlylinesPanel* w, Session& session, const Shell& shell);
void hydratePanel(ChannelCongestionWidget* w, Session& session, const Shell& shell);
void hydratePanel(LocalDrcPanel* w, Session& session, const Shell& shell);
void hydratePanel(PhysVerifyWorkbench* w, Session& session, const Shell& shell);
void hydratePanel(RuleDeckPanel* w, Session& session, const Shell& shell);
void hydratePanel(PowerIntegrityPanel* w, Session& session, const Shell& shell);
void hydratePanel(TimingBudgetWidget* w, Session& session, const Shell& shell);
void hydratePanel(SiDelayPanel* w, Session& session, const Shell& shell);
void hydratePanel(StaticErcWidget* w, Session& session, const Shell& shell);
void hydratePanel(IssueBrowserWidget* w, Session& session, const Shell& shell);
void hydratePanel(DesignAssistantWidget* w, Session& session, const Shell& shell);
void hydratePanel(AnalogAssistPanel* w, Session& session, const Shell& shell);
void hydratePanel(ScriptSearchWidget* w, Session& session, const Shell& shell);
void hydratePanel(RtlDebugCockpitWidget* w, Session& session, const Shell& shell);
void hydratePanel(LintCockpitWidget* w, Session& session, const Shell& shell);
void hydratePanel(AtpgWorkbenchWidget* w, Session& session, const Shell& shell);
void hydratePanel(EcoWorkbenchWidget* w, Session& session, const Shell& shell);
void hydratePanel(ScanDftViewWidget* w, Session& session, const Shell& shell);
void hydratePanel(ClockCrossingViewsWidget* w, Session& session, const Shell& shell);
void hydratePanel(PowerIntentWidget* w, Session& session, const Shell& shell);
void hydratePanel(PowerDiagramWidget* w, Session& session, const Shell& shell);
void hydratePanel(PowerDebugWidget* w, Session& session, const Shell& shell);
void hydratePanel(UpfCheckerWindow* w, Session& session, const Shell& shell);
void hydratePanel(UpfAnalyzeWidget* w, Session& session, const Shell& shell);
void hydratePanel(VoltageAreasWidget* w, Session& session, const Shell& shell);
void hydratePanel(LowPowerCellsWidget* w, Session& session, const Shell& shell);
void hydratePanel(PgPatternDiagramWidget* w, Session& session, const Shell& shell);
void hydratePanel(FlowGatesWidget* w, Session& session, const Shell& shell);
void hydratePanel(CornerPerfWidget* w, Session& session, const Shell& shell);
void hydratePanel(WaveTableWidget* w, Session& session, const Shell& shell);
void hydratePanel(TraceInfoWidget* w, Session& session, const Shell& shell);
void hydratePanel(PathCompareWidget* w, Session& session, const Shell& shell);
void hydratePanel(PathDelayProfileWidget* w, Session& session, const Shell& shell);
void hydratePanel(MetricHistogramWidget* w, Session& session, const Shell& shell);
void hydratePanel(TimingDriverWidget* w, Session& session, const Shell& shell);
void hydratePanel(FuncSafetyPanel* w, Session& session, const Shell& shell);
void hydratePanel(VerifManagerWidget* w, Session& session, const Shell& shell);
void hydratePanel(VplanWidget* w, Session& session, const Shell& shell);
void hydratePanel(RfEmCodesignWidget* w, Session& session, const Shell& shell);
void hydratePanel(RfKitCheckPanel* w, Session& session, const Shell& shell);
void hydratePanel(ThreeDicWidget* w, Session& session, const Shell& shell);
void hydratePanel(RetimingViewWidget* w, Session& session, const Shell& shell);
void hydratePanel(BusAliasPanel* w, Session& session, const Shell& shell);
void hydratePanel(PythonHooksPanel* w, Session& session, const Shell& shell);
void hydratePanel(ScriptParityPanel* w, Session& session, const Shell& shell);
void hydratePanel(EquivGateManagerWidget* w, Session& session, const Shell& shell);
void hydratePanel(FaultOverlayPanel* w, Session& session, const Shell& shell);
void hydratePanel(TxnAnalyzerWidget* w, Session& session, const Shell& shell);
void hydratePanel(EcoBufferWidget* w, Session& session, const Shell& shell);
void hydratePanel(ClockLcmView* w, Session& session, const Shell& shell);
void hydratePanel(TestbenchSummaryWidget* w, Session& session, const Shell& shell);
void hydratePanel(OptimizerPanel* w, Session& session, const Shell& shell);
void hydratePanel(ExplorationFormWidget* w, Session& session, const Shell& shell);
void hydratePanel(DirectPlotDialog* w, Session& session, const Shell& shell);

}  // namespace app
