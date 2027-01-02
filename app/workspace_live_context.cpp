#include "app/workspace_live_context.h"

#include "app/analog_assist.h"
#include "app/atpg_workbench.h"
#include "app/bus_alias_panel.h"
#include "app/cdc_views.h"
#include "app/channel_congestion.h"
#include "app/clock_lcm_view.h"
#include "app/corner_perf.h"
#include "app/design_assistant.h"
#include "app/direct_plot.h"
#include "app/eco_buffer.h"
#include "app/eco_workbench.h"
#include "app/equiv_managers.h"
#include "app/exploration_form.h"
#include "app/fault_overlay.h"
#include "app/flow_gates.h"
#include "app/flylines_panel.h"
#include "app/func_safety_panel.h"
#include "app/hierarchy_browser.h"
#include "app/issue_browser.h"
#include "app/lint_cockpit.h"
#include "app/local_drc_panel.h"
#include "app/lp_cells.h"
#include "app/metric_histogram.h"
#include "app/object_inspector.h"
#include "app/optimizer_panel.h"
#include "app/path_compare.h"
#include "app/path_delay_profile.h"
#include "app/pg_pattern_view.h"
#include "app/phys_verify_wb.h"
#include "app/power_debug.h"
#include "app/power_diagram.h"
#include "app/power_integrity_panel.h"
#include "app/power_intent.h"
#include "app/python_hooks.h"
#include "app/query_panel.h"
#include "app/retiming_view.h"
#include "app/rf_em_codesign.h"
#include "app/rf_kit_check.h"
#include "app/rtl_debug_cockpit.h"
#include "app/rule_deck_panel.h"
#include "app/scan_dft_view.h"
#include "app/script_parity.h"
#include "app/script_search.h"
#include "app/session.h"
#include "app/shell.h"
#include "app/si_delay_panel.h"
#include "app/static_erc.h"
#include "app/testbench_summary.h"
#include "app/three_dic_view.h"
#include "app/timing_budget.h"
#include "app/timing_driver.h"
#include "app/trace_info.h"
#include "app/txn_analyzer.h"
#include "app/upf_analyze.h"
#include "app/upf_violations.h"
#include "app/user_tables.h"
#include "app/verif_manager.h"
#include "app/voltage_areas.h"
#include "app/vplan_view.h"
#include "app/wave_table.h"
#include "oadb/oadb.h"
#include "sim/run.h"
#include "layout/tech.h"

#include <QAbstractItemView>
#include <QBoxLayout>
#include <QDirIterator>
#include <QFileDialog>
#include <QLabel>
#include <QMainWindow>
#include <QPushButton>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <map>
#include <set>

namespace app {

namespace {

bool isUserLib(const std::string& name) {
    if (name == "analogLib") return false;
    const QString lo = QString::fromStdString(name).toLower();
    if (lo == "sg13g2" || lo.startsWith("sg13g2_") || lo.endsWith("_pdk") || lo == "pdk" || lo.contains("stdcell"))
        return false;
    return true;
}

bool isGeneratedPrimitiveCell(const std::string& cellName) {
    const QString lo = QString::fromStdString(cellName).toLower();
    return lo == "ptap" || lo == "ntap" || lo.startsWith("nmos_w") || lo.startsWith("pmos_w") ||
           lo.startsWith("sg13_") || lo.startsWith("cap_cmim_") || lo.startsWith("rsil_") ||
           lo.startsWith("rppd_") || lo.startsWith("rhigh_") || lo.startsWith("guard_");
}


QJsonObject metricsOf(const QJsonObject& report, const char* stage) {
    for (const auto& s : report["stages"].toArray())
        if (const QJsonObject o = s.toObject(); o["stage"] == stage && o["state"] == "done") return o["metrics"].toObject();
    return {};
}

// A window shows what was computed, or says that nothing has been yet and where it comes from. Gone once something is listed in it
struct Loads { const char* command = nullptr; const char* what = nullptr; std::function<bool(const QString&)> from; };
// The file a window can show in place of what was computed here
Loads loadsOf(QWidget* w) {
    if (auto* v = qobject_cast<FuncSafetyPanel*>(w)) return {"ui_func_safety", "lines of id, category, metric in percent, target in percent", [v](const QString& f) { return v->loadFile(f); }};
    if (auto* v = qobject_cast<RetimingViewWidget*>(w)) return {"ui_retiming_view", "lines of register, from stage, to stage, area in um2, delay in ps (or the same as JSON)", [v](const QString& f) { return v->loadMovesFile(f); }};
    if (auto* v = qobject_cast<ThreeDicWidget*>(w)) return {"ui_three_dic", "JSON {keepouts: [{die, kind, x0, y0, x1, y1}], links: [{net, fromDie, toDie, x, y}]}, in um", [v](const QString& f) { return v->loadStackJson(f); }};
    if (auto* v = qobject_cast<VoltageAreasWidget*>(w)) return {"ui_voltage_areas", "JSON [{domain, stackOrder, rects: [[x0, y0, x1, y1]]}], in um", [v](const QString& f) { return v->loadAreasJson(f); }};
    if (auto* v = qobject_cast<TimingBudgetWidget*>(w)) return {"ui_timing_budget", "a timing report of OpenSTA, as text", [v](const QString& f) { return v->loadOpenRoadTimingLog(f); }};
    if (auto* v = qobject_cast<TxnAnalyzerWidget*>(w)) return {"ui_txn_analyzer", "lines of index, begin in ns, end in ns, label, row, stream (or the same as JSON)", [v](const QString& f) { return v->loadRecordsFile(f); }};
    if (auto* v = qobject_cast<PathCompareWidget*>(w)) return {"ui_path_compare", "lines of pin, delay in one analysis, delay in the other, in ns", [v](const QString& f) { return v->loadComparisonFile(f); }};
    if (auto* v = qobject_cast<RfKitCheckPanel*>(w)) return {"ui_rf_kit_check", "JSON {kitName, requiredDevices: [], availableDevices: [], maxFreqGhz, minViaDensity, actualViaDensity}", [v](const QString& f) { return v->loadKitJson(f); }};
    if (auto* v = qobject_cast<BusAliasPanel*>(w)) return {"ui_bus_alias", "JSON {alias: nets}, such as {\"AXI_WDATA\": \"wdata[31:0]\"}", [v](const QString& f) { return v->loadAliasesJson(f); }};
    if (auto* v = qobject_cast<ScriptParityPanel*>(w)) return {"ui_script_parity", "JSON [{kind: menu or toolbar, name, command}]", [v](const QString& f) { return v->loadRegistryJson(f); }};
    if (auto* v = qobject_cast<ChannelCongestionWidget*>(w)) return {"ui_channel_congestion", "JSON {blocks: [{name, x, y, w, h}], nets: [{name, blocks: []}], capacity}, in um", [v](const QString& f) { return v->loadSceneJson(f); }};
    if (auto* v = qobject_cast<PgPatternDiagramWidget*>(w)) return {"ui_pg_pattern", "JSON {stripes: [{net, layer, widthUm, pitchUm, isPower}], domains: [{name, supplyNet, groundNet}]}", [v](const QString& f) { return v->loadConfigJson(f); }};
    if (auto* v = qobject_cast<ScanDftViewWidget*>(w)) return {"ui_scan_dft_view", "a DEF file with its SCANCHAINS", [v](const QString& f) { return v->loadScanDefFile(f); }};
    if (auto* v = qobject_cast<PathDelayProfileWidget*>(w)) return {"ui_path_delay_profile", "lines of label, cell delay in ns, net delay in ns", [v](const QString& f) { return v->loadProfileFile(f); }};
    if (auto* v = qobject_cast<CornerPerfWidget*>(w)) return {"ui_corner_perf", "JSON {corners: [{name, process, voltage, tempC}], specs: [{metric, lower, upper}], values: [{corner, metric, value}]}", [v](const QString& f) { return v->loadJson(f); }};
    if (auto* v = qobject_cast<TimingDriverWidget*>(w)) return {"ui_timing_driver", "a timing report of OpenSTA, or lines of slack in ns, start point, end point, group", [v](const QString& f) { return v->loadPathsFile(f); }};
    if (auto* v = qobject_cast<FaultOverlayPanel*>(w)) return {"ui_fault_overlay", "lines of name, block, net, kind, message", [v](const QString& f) { return v->loadFaultsFile(f); }};
    if (auto* v = qobject_cast<VerifManagerWidget*>(w)) return {"ui_verif_manager", "JSON [{name, passed, failed, status}]", [v](const QString& f) { return v->loadPlanJson(f); }};
    if (auto* v = qobject_cast<LowPowerCellsWidget*>(w)) return {"ui_lp_cells", "a Liberty file (.lib)", [v](const QString& f) { return v->loadLibertyFile(f); }};
    if (auto* v = qobject_cast<RuleDeckPanel*>(w)) return {"ui_rule_deck", "lines of rule, kind, layers, value", [v](const QString& f) { return v->loadDeckFile(f); }};
    if (auto* v = qobject_cast<SiDelayPanel*>(w)) return {"ui_si_delay", "a SPEF file, as an extraction writes it", [v](const QString& f) { return v->loadSpef(f); }};
    if (auto* v = qobject_cast<PowerDiagramWidget*>(w)) return {"ui_power_diagram", "a UPF file", [v](const QString& f) { return v->loadUpfFile(f); }};
    if (auto* v = qobject_cast<PowerDebugWidget*>(w)) return {"ui_power_debug", "a UPF file", [v](const QString& f) { return v->loadUpfFile(f); }};
    if (auto* v = qobject_cast<PythonHooksPanel*>(w)) return {"ui_python_hooks", "JSON [{name, pythonSnippet, trigger}]", [v](const QString& f) { return v->loadHooksJson(f); }};
    return {};
}

void nothingYet(QWidget* w, const QString& how) {
    if (!w) return;
    auto* note = new QLabel(how, w);
    note->setObjectName("nothingYet");
    note->setWordWrap(true);
    note->setMargin(10);
    note->setTextInteractionFlags(Qt::TextSelectableByMouse);
    QWidget* all = note;
    if (const Loads l = loadsOf(w); l.command) {
        all = new QWidget(w);
        auto* row = new QHBoxLayout(all);
        row->setContentsMargins(0, 0, 10, 0);
        auto* load = new QPushButton("Load a File…", all);
        load->setProperty("api", l.command);
        load->setToolTip(QString("It can be %1").arg(l.what));
        row->addWidget(note, 1);
        row->addWidget(load);
        QObject::connect(load, &QPushButton::clicked, w, [w, note, all, l] {
            const QString file = QFileDialog::getOpenFileName(w, "Load a file to show");
            if (file.isEmpty()) return;
            if (l.from(file)) all->hide();
            else note->setText(QString("Nothing to show in %1. It has to be %2.").arg(QFileInfo(file).fileName(), l.what));
        });
    }
    QWidget* on = w;
    if (auto* window = qobject_cast<QMainWindow*>(w); window && window->centralWidget()) on = window->centralWidget();
    if (auto* box = qobject_cast<QVBoxLayout*>(on->layout())) {
        box->insertWidget(0, all);
    } else {  // above what there is, if anything
        auto* inner = on->layout() ? new QWidget(on) : nullptr;
        if (inner) inner->setLayout(on->layout());
        auto* root = new QVBoxLayout(on);
        root->addWidget(all);
        if (inner) root->addWidget(inner, 1);
        else root->addStretch(1);
    }
    for (auto* view : w->findChildren<QAbstractItemView*>())
        if (view->model()) QObject::connect(view->model(), &QAbstractItemModel::rowsInserted, note, [note, all] { note->hide(), all->hide(); });
}

QString stripQuotes(const std::optional<std::string>& prop) {
    if (!prop) return {};
    QString s = QString::fromStdString(*prop).trimmed();
    if (s.size() >= 2 && s.front() == '"' && s.back() == '"') s = s.mid(1, s.size() - 2);
    return s;
}

QRectF shapeBboxUm(const oadb::LayoutShape& s, double umPerDbu) {
    if (s.points.empty()) return {};
    double x0 = 1e18, y0 = 1e18, x1 = -1e18, y1 = -1e18;
    for (const auto& pt : s.points) {
        x0 = std::min(x0, double(pt.x) * umPerDbu);
        y0 = std::min(y0, double(pt.y) * umPerDbu);
        x1 = std::max(x1, double(pt.x) * umPerDbu);
        y1 = std::max(y1, double(pt.y) * umPerDbu);
    }
    const double hw = 0.5 * std::max<int64_t>(0, s.width) * umPerDbu;
    return QRectF(x0 - hw, y0 - hw, std::max(0.05, (x1 - x0) + 2.0 * hw), std::max(0.05, (y1 - y0) + 2.0 * hw));
}

}  // namespace

// The last implementation run that is done, or ""
QString builtRun(Session& session) {
    const QJsonArray runs = session.call("flow_list", {}).value.toArray();
    for (qsizetype i = runs.size(); i-- > 0;)
        if (const QJsonObject r = runs[i].toObject(); r["state"] == "done") return r["run"].toString();
    return {};
}

WorkspaceSnapshot captureWorkspaceSnapshot(Session& session, const Shell& shell) {
    WorkspaceSnapshot s;
    const QFileInfo wfi(session.workspaceFile());
    s.workspaceDir = wfi.absolutePath();
    const QJsonObject ctx = shell.currentContext();
    s.activeLib = ctx.value("library").toString();
    s.activeCell = ctx.value("cell").toString();
    s.activeView = ctx.value("view").toString();

    auto& ws = session.workspace();
    int bestScore = -1;
    for (const auto& ln : ws.libraries()) {
        s.libraries << QString::fromStdString(ln);
        auto& lib = ws.library(ln);
        const auto cells = lib.cells();
        if (isUserLib(ln)) s.totalCells += static_cast<int>(cells.size());
        for (const auto& cn : cells) {
            if (!isUserLib(ln)) continue;
            bool hasSch = false, hasLay = false;
            for (const auto& vi : lib.views(cn)) {
                if (vi.name == "schematic") {
                    hasSch = true;
                    ++s.totalSchematics;
                    s.totalInstances += static_cast<int>(lib.instances(cn, "schematic").size());
                    if (s.activeView.isEmpty() && QString::fromStdString(cn) == s.activeCell) s.activeView = "schematic";
                } else if (vi.name == "layout") {
                    hasLay = true;
                    ++s.totalLayouts;
                    s.totalShapes += static_cast<int>(lib.layoutShapes(cn, "layout").size());
                    if (s.activeView.isEmpty() && QString::fromStdString(cn) == s.activeCell) s.activeView = "layout";
                }
            }
            if (ctx.value("cell").toString().isEmpty()) {
                const int score = (hasSch && hasLay) ? 4 : (hasSch ? 2 : (hasLay ? 1 : 0));
                if (score > bestScore) {
                    bestScore = score;
                    s.activeLib = QString::fromStdString(ln);
                    s.activeCell = QString::fromStdString(cn);
                    s.activeView = hasSch ? "schematic" : (hasLay ? "layout" : "");
                }
            }
        }
    }
    if (!s.activeLib.isEmpty()) {
        try {
            s.activeTech = stripQuotes(ws.library(s.activeLib.toStdString()).libraryProp("tech"));
        } catch (...) {}
    }

    // Discover live workspace files (.sv/.v, .vcd, .raw, .s2p, .spef)
    if (!s.workspaceDir.isEmpty()) {
        QDirIterator it(s.workspaceDir, QDir::Files, QDirIterator::Subdirectories);
        int scanned = 0;
        while (it.hasNext() && scanned++ < 600) {
            const QString fp = it.next();
            const QString lo = fp.toLower();
            const bool generatedDir = lo.contains("/implementation/") || lo.contains("/verification/") ||
                                      lo.contains("/simulation/") || lo.contains("/formal/") || lo.contains("/dft/");
            if (!generatedDir && (lo.endsWith(".sv") || lo.endsWith(".v"))) s.rtlFiles << fp;
            else if (lo.endsWith(".vcd")) s.vcdFiles << fp;
            else if (lo.endsWith(".raw")) s.rawFiles << fp;
            else if (lo.endsWith(".s2p")) s.s2pFiles << fp;
            else if (lo.endsWith(".spef")) s.spefFiles << fp;
        }
    }

    // Grab real SPICE netlist for active schematic (or first user schematic)
    if (!s.activeLib.isEmpty() && !s.activeCell.isEmpty()) {
        const cmd::Result nr = session.call("netlist", {{"library", s.activeLib}, {"cell", s.activeCell}, {"view", "schematic"}});
        if (nr.ok) s.activeSpiceNetlist = nr.value.toString();
    }
    return s;
}

void hydratePanel(HierarchyBrowserWidget* w, Session& session, const Shell& shell) {
    if (!w) return;
    const auto snap = captureWorkspaceSnapshot(session, shell);
    QList<HierNode> nodes;
    auto& ws = session.workspace();
    for (const auto& ln : ws.libraries()) {
        if (!isUserLib(ln)) continue;
        auto& lib = ws.library(ln);
        for (const auto& cn : lib.cells()) {
            int count = 0;
            for (const auto& vi : lib.views(cn)) {
                if (vi.name == "schematic") {
                    count += static_cast<int>(lib.instances(cn, "schematic").size());
                } else if (vi.name == "layout") {
                    count += static_cast<int>(lib.layoutShapes(cn, "layout").size());
                }
            }
            nodes.append({QString::fromStdString(ln + "/" + cn), QString::fromStdString(cn), count});
        }
    }
    if (!nodes.isEmpty()) w->setData(nodes, {});
    else if (!snap.rtlFiles.isEmpty()) w->loadVerilogFile(snap.rtlFiles.first());
}

void hydratePanel(ObjectInspectorWidget* w, Session& session, const Shell& shell) {
    if (!w) return;
    const auto snap = captureWorkspaceSnapshot(session, shell);
    QMap<QString, QMap<QString, QString>> tabs;
    tabs["Workspace"]["Library"] = snap.activeLib.isEmpty() ? "(none)" : snap.activeLib;
    tabs["Workspace"]["Cell"] = snap.activeCell.isEmpty() ? "(none)" : snap.activeCell;
    tabs["Workspace"]["View"] = snap.activeView.isEmpty() ? "(none)" : snap.activeView;
    tabs["Workspace"]["Tech / PDK"] = snap.activeTech.isEmpty() ? "(unattached)" : snap.activeTech;
    tabs["Workspace"]["User Cells"] = QString::number(snap.totalCells);
    tabs["Workspace"]["Layout Shapes"] = QString::number(snap.totalShapes);
    tabs["Workspace"]["Schematic Insts"] = QString::number(snap.totalInstances);
    if (!snap.activeLib.isEmpty() && !snap.activeCell.isEmpty()) {
        try {
            auto& lib = session.workspace().library(snap.activeLib.toStdString());
            for (const auto& vi : lib.views(snap.activeCell.toStdString())) {
                tabs["Views"][QString::fromStdString(vi.name)] = QString::fromStdString(vi.type);
            }
            if (snap.activeView == "schematic") {
                for (const auto& inst : lib.instances(snap.activeCell.toStdString(), "schematic")) {
                    tabs["Instances"][QString::fromStdString(inst.name)] =
                        QString::fromStdString(inst.lib + "/" + inst.cell + " @" + std::to_string(inst.at.x) + "," + std::to_string(inst.at.y));
                }
            }
        } catch (...) {}
    }
    w->setObject(InspectObjectKind::Instance, snap.activeCell.isEmpty() ? "workspace" : snap.activeLib + "/" + snap.activeCell, tabs);
}

void hydratePanel(QueryPanelWidget* w, Session& session, const Shell& shell) {
    if (!w) return;
    QList<QMap<QString, QString>> objs;
    auto& ws = session.workspace();
    for (const auto& ln : ws.libraries()) {
        if (!isUserLib(ln)) continue;
        auto& lib = ws.library(ln);
        for (const auto& cn : lib.cells()) {
            for (const auto& vi : lib.views(cn)) {
                QMap<QString, QString> row;
                row["library"] = QString::fromStdString(ln);
                row["cell"] = QString::fromStdString(cn);
                row["view"] = QString::fromStdString(vi.name);
                row["type"] = QString::fromStdString(vi.type);
                if (vi.name == "layout") row["shapes"] = QString::number(lib.layoutShapes(cn, "layout").size());
                if (vi.name == "schematic") row["instances"] = QString::number(lib.instances(cn, "schematic").size());
                objs.append(row);
            }
        }
    }
    (void)shell;
    if (!objs.isEmpty()) w->setObjects(objs);
}

void hydratePanel(UserTablesWidget* w, Session& session, const Shell& shell) {
    if (!w) return;
    UserTableDef def;
    def.name = "Workspace Cells & Views";
    def.columns = {"Library", "Cell", "View", "Type", "Elements"};
    auto& ws = session.workspace();
    for (const auto& ln : ws.libraries()) {
        if (!isUserLib(ln)) continue;
        auto& lib = ws.library(ln);
        for (const auto& cn : lib.cells()) {
            for (const auto& vi : lib.views(cn)) {
                int n = 0;
                if (vi.name == "layout") n = static_cast<int>(lib.layoutShapes(cn, "layout").size());
                else if (vi.name == "schematic") n = static_cast<int>(lib.instances(cn, "schematic").size());
                def.rows.append({QString::fromStdString(ln), QString::fromStdString(cn),
                                 QString::fromStdString(vi.name), QString::fromStdString(vi.type), QString::number(n)});
            }
        }
    }
    (void)shell;
    if (!def.rows.isEmpty()) w->addOrReplace(def);
}

void hydratePanel(FlylinesPanel* w, Session& session, const Shell& shell) {
    if (!w) return;
    const auto snap = captureWorkspaceSnapshot(session, shell);
    QList<FlylineEdge> edges;
    if (!snap.activeLib.isEmpty() && !snap.activeCell.isEmpty()) {
        const cmd::Result r = session.call("layout_connectivity", {{"library", snap.activeLib}, {"cell", snap.activeCell}, {"view", "layout"}});
        if (r.ok) {
            for (const auto& nv : r.value.toObject().value("nets").toArray()) {
                const QJsonObject no = nv.toObject();
                const QString net = no.value("net").toString();
                for (const auto& fl : no.value("flightLines").toArray()) {
                    const QJsonArray a = fl.toArray();
                    if (a.size() >= 4) {
                        edges.append({FlylineKind::NetConnection, snap.activeCell, net,
                                      {a[0].toDouble() * 1e-3, a[1].toDouble() * 1e-3},
                                      {a[2].toDouble() * 1e-3, a[3].toDouble() * 1e-3}, net});
                    }
                }
            }
        }
    }
    if (edges.isEmpty()) return nothingYet(w, "No unrouted nets to show: none in the layout in front, or no layout yet.");
    if (!edges.isEmpty()) w->setEdges(edges);
}

void hydratePanel(ChannelCongestionWidget* w, Session& session, const Shell& shell) {
    (void)shell;
    const QString run = builtRun(session);
    if (!run.isEmpty()) {
        const cmd::Result r = session.call("flow_channel_congestion", {{"run", run}});
        if (r.ok) {
            const QJsonObject o = r.value.toObject();
            QList<FloorplanBlock> blocks;
            for (const auto& bv : o["blocks"].toArray()) {
                const QJsonObject b = bv.toObject();
                blocks.append({b["name"].toString(), QRectF(b["x"].toDouble(), b["y"].toDouble(), b["w"].toDouble(), b["h"].toDouble())});
            }
            QList<BlockNet> nets;
            for (const auto& nv : o["nets"].toArray()) {
                const QJsonObject n = nv.toObject();
                QStringList bl;
                for (const auto& x : n["blocks"].toArray()) bl.append(x.toString());
                nets.append({n["name"].toString(), bl});
            }
            if (!blocks.isEmpty()) {
                w->setWindowTitle("Channel Congestion: " + run);
                w->setScene(blocks, nets, o["capacity"].toDouble(2.0));
                return;
            }
        }
    }
    nothingYet(w, "Nothing to show yet: where the wires between the blocks of a floorplan are crowded. Build a chip in Implement, or load a scene JSON.");
}

void hydratePanel(LocalDrcPanel* w, Session& session, const Shell& shell) {
    (void)session, (void)shell;
    nothingYet(w, "Checks the spacing about an edit while you draw. For the rules of the process itself, run Verify > DRC in the layout.");
}

void hydratePanel(PhysVerifyWorkbench* w, Session& session, const Shell& shell) {
    if (!w) return;
    const auto snap = captureWorkspaceSnapshot(session, shell);
    QList<PhysVerifyCheck> checks;
    bool drc = false, lvs = false;
    for (const auto& v : session.call("verify_list", {}).value.toArray()) {
        const QJsonObject r = v.toObject();
        const QString kind = r["kind"].toString(), state = r["state"].toString();
        if (kind != "drc" && kind != "lvs") continue;
        const bool done = state == "done", good = done && r[kind == "drc" ? "clean" : "matched"].toBool();
        checks.append({kind, good ? "clean" : done ? "violations" : state.isEmpty() ? "unreadable" : state, r["violations"].toInt(), r["run"].toString()});
        (kind == "drc" ? drc : lvs) = true;
    }
    for (const auto& f : session.call("flow_list", {}).value.toArray()) {
        const QString run = f.toObject()["run"].toString();
        const QJsonObject report = session.call("flow_report", {{"run", run}}).value.toObject(), d = metricsOf(report, "drc"), l = metricsOf(report, "lvs");
        if (d["violations"].isDouble()) checks.append({"drc", d["violations"].toInt() == 0 ? "clean" : "violations", d["violations"].toInt(), run}), drc = true;
        if (l["matched"].isBool()) checks.append({"lvs", l["matched"].toBool() ? "clean" : "violations", l["mismatches"].toInt(), run}), lvs = true;
    }
    const QString cell = snap.activeCell.isEmpty() ? QString() : snap.activeLib + "/" + snap.activeCell;
    if (!drc) checks.append({"drc", "not run", 0, cell});
    if (!lvs) checks.append({"lvs", "not run", 0, cell});
    w->setChecks(checks);
}

void hydratePanel(RuleDeckPanel* w, Session& session, const Shell& shell) {
    if (!w) return;
    const auto snap = captureWorkspaceSnapshot(session, shell);
    const layout::Tech* tech = snap.activeTech.isEmpty() ? nullptr : layout::findTech(snap.activeTech.toStdString());
    if (!tech || tech->rules.empty()) return nothingYet(w, "No rules to show: the library in front has no process, or its kit lists none. Attach one with File > Install PDK…, or load a rule file.");
    QString deck = "# " + snap.activeTech + ", as its kit gives its rules, in um\n";
    for (const auto& r : tech->rules) {
        const QString on = QString::fromStdString(r.layer + (r.other.empty() ? "" : "/" + r.other)), check = QString::fromStdString(r.check);
        deck += QString("%1  %2  %3  %4\n").arg(QString::fromStdString(r.name).replace(' ', '_'), check == "width" || check == "space" || check == "area" ? "min_" + check : check, on.isEmpty() ? "-" : on).arg(r.value);
    }
    w->loadDeck(deck);
}

void hydratePanel(PowerIntegrityPanel* w, Session& session, const Shell& shell) {
    (void)shell;
    const QString run = builtRun(session);
    const QJsonObject report = run.isEmpty() ? QJsonObject() : session.call("power_report", {{"run", run}}).value.toObject();
    QList<ReliabilityRail> rails;
    for (const auto& v : report["nets"].toArray()) {
        const QJsonObject n = v.toObject(), worst = n["em"]["worst"].toObject();
        // (held to a twentieth of the supply, as is usual; its heating is not computed)
        rails.append({n["net"].toString() + ", " + run, n["worst_drop_mv"].toDouble(), 50.0 * report["supply_v"].toDouble(), worst["current_ma"].toDouble(), worst["limit_ma"].toDouble(), std::numeric_limits<double>::quiet_NaN()});
    }
    if (rails.isEmpty()) return nothingYet(w, run.isEmpty() ? "No chip has been built here yet. Once one is, its power analysis gives the voltage drop and the electromigration of its supplies."
                                                             : "The power grid of " + run + " has not been analyzed yet: Power in its Implement window does it (power_analyze).");
    w->setRails(rails);
}

void hydratePanel(TimingBudgetWidget* w, Session& session, const Shell& shell) {
    (void)shell;
    const QString run = builtRun(session);
    if (!run.isEmpty()) {
        const cmd::Result r = session.call("flow_timing_budget", {{"run", run}});
        if (r.ok) {
            QList<BlockTimingBudget> budgets;
            for (const auto& bv : r.value.toObject()["blocks"].toArray()) {
                const QJsonObject b = bv.toObject();
                budgets.append({b["block"].toString(), b["budget_ns"].toDouble(), b["actual_ns"].toDouble(), b["model"].toString()});
            }
            if (!budgets.isEmpty()) {
                w->setWindowTitle("Hierarchical Timing Budgets: " + run);
                w->setBudgets(budgets);
                return;
            }
        }
    }
    nothingYet(w, "No budgets yet: how much of a clock period each block may use, and uses. Build a chip in Implement, or load an OpenSTA timing report.");
}

void hydratePanel(SiDelayPanel* w, Session& session, const Shell& shell) {
    if (!w) return;
    const auto snap = captureWorkspaceSnapshot(session, shell);
    if (!snap.spefFiles.isEmpty()) w->loadSpef(snap.spefFiles.first());
    else nothingYet(w, "No extracted wires yet: what a neighbour's switching does to a net's delay is worked out from a SPEF file, which building a chip writes.");
}

void hydratePanel(StaticErcWidget* w, Session& session, const Shell& shell) {
    if (!w) return;
    const auto snap = captureWorkspaceSnapshot(session, shell);
    QList<ErcViolation> viols;
    if (!snap.activeLib.isEmpty() && !snap.activeCell.isEmpty()) {
        const cmd::Result r = session.call("schematic_check", {{"library", snap.activeLib}, {"cell", snap.activeCell}, {"view", "schematic"}});
        if (r.ok) {
            for (const auto& ev : r.value.toObject().value("errors").toArray())
                viols.append({"active", "schematic_erc", snap.activeCell, {}, ev.toString()});
            for (const auto& wv : r.value.toObject().value("warnings").toArray())
                viols.append({"active", "schematic_warn", snap.activeCell, {}, wv.toString()});
        }
    }
    w->setResults(viols);
}

void hydratePanel(IssueBrowserWidget* w, Session& session, const Shell& shell) {
    if (!w) return;
    const auto snap = captureWorkspaceSnapshot(session, shell);
    QList<IssueEntry> issues;
    int id = 1;
    if (!snap.activeLib.isEmpty() && !snap.activeCell.isEmpty()) {
        const cmd::Result r = session.call("schematic_check", {{"library", snap.activeLib}, {"cell", snap.activeCell}, {"view", "schematic"}});
        if (r.ok) {
            for (const auto& ev : r.value.toObject().value("errors").toArray())
                issues.append({QString("ERC-%1").arg(id++), "erc", "SCH.ERC", "error", ev.toString(), snap.activeLib + "/" + snap.activeCell});
            for (const auto& wv : r.value.toObject().value("warnings").toArray())
                issues.append({QString("ERC-%1").arg(id++), "erc", "SCH.WARN", "warning", wv.toString(), snap.activeLib + "/" + snap.activeCell});
        }
    }
    if (issues.isEmpty())
        nothingYet(w, snap.activeCell.isEmpty() ? QString("No schematic to check yet.") : "The electrical check of " + snap.activeLib + "/" + snap.activeCell + " finds nothing. The layout's own checks are in Physical Verification.");
    w->setIssues(issues);
}

void hydratePanel(DesignAssistantWidget* w, Session& session, const Shell& shell) {
    if (!w) return;
    const auto snap = captureWorkspaceSnapshot(session, shell);
    bool drc = false, lvs = false;  // both, at least once, on some layout
    for (const auto& v : session.call("verify_list", {}).value.toArray()) {
        const QJsonObject r = v.toObject();
        drc |= r["kind"] == "drc" && r["clean"].toBool(), lvs |= r["kind"] == "lvs" && r["matched"].toBool();
    }
    w->setSteps({
        {"pdk",   "1. Attach PDK / Process Kit",           "kit_install",             "Install device symbols & rules (" + (snap.activeTech.isEmpty() ? "none yet" : snap.activeTech) + ")", !snap.activeTech.isEmpty()},
        {"sch",   "2. Capture Schematics & Run ERC",       "schematic_check",         QString("%1 schematic view(s) in workspace").arg(snap.totalSchematics), snap.totalSchematics > 0},
        {"sim",   "3. Simulate Pre-Layout in TreeSPICE",   "simulate",                QString("%1 .raw waveform(s) recorded").arg(snap.rawFiles.size()), !snap.rawFiles.isEmpty()},
        {"lay",   "4. Hand Layout / Manual P&R or Flow",   "ui_manual_soc_workbench", QString("%1 layout view(s), %2 shapes").arg(snap.totalLayouts).arg(snap.totalShapes), snap.totalShapes > 0},
        {"ver",   "5. Run DRC, LVS & RCX/PEX Signoff",     "verify_drc",              "Verify layout rules, netlist match, and extracted parasitics", drc && lvs},
        {"ship",  "6. Tapeout Readiness & GDSII Export",   "ship_view",               "Complete Ship It checklist and stream out GDSII", false}
    });
}

void hydratePanel(AnalogAssistPanel* w, Session& session, const Shell& shell) {
    if (!w) return;
    const auto snap = captureWorkspaceSnapshot(session, shell);
    if (!snap.activeSpiceNetlist.isEmpty()) w->runSpiceErc(snap.activeSpiceNetlist);
    else w->setLiveWarnings({"Open a schematic with devices to run live SPICE ERC and netlist diffing."});
}

void hydratePanel(ScriptSearchWidget* w, Session& session, const Shell& shell) {
    if (!w) return;
    (void)shell;
    QStringList cmds;
    for (const auto* c : session.registry().commands()) cmds << c->name;
    cmds.sort();
    w->setCommands(cmds);
}

void hydratePanel(RtlDebugCockpitWidget* w, Session& session, const Shell& shell) {
    if (!w) return;
    const auto snap = captureWorkspaceSnapshot(session, shell);
    QString primaryRtl;
    for (const QString& f : snap.rtlFiles) {
        const QString base = QFileInfo(f).fileName().toLower();
        if (!base.startsWith("tb_") && !base.contains("testbench") && !base.contains("harness")) {
            primaryRtl = f;
            break;
        }
    }
    if (primaryRtl.isEmpty() && !snap.rtlFiles.isEmpty()) primaryRtl = snap.rtlFiles.first();
    if (!primaryRtl.isEmpty()) w->loadVerilogFile(primaryRtl);
    if (!snap.vcdFiles.isEmpty()) w->loadVcdFile(snap.vcdFiles.first());
    w->addMessage(QStringLiteral("Workspace RTL scan: %1 HDL file(s), %2 VCD file(s).").arg(snap.rtlFiles.size()).arg(snap.vcdFiles.size()));
}

void hydratePanel(LintCockpitWidget* w, Session& session, const Shell& shell) {
    if (!w) return;
    const auto snap = captureWorkspaceSnapshot(session, shell);
    const QList<LintRuleEntry> defaultRules = {
        {"Synthesis", "WIDTHEXPAND", "Bit-width expansion / truncation check", "warning", "-Wall", true},
        {"Synthesis", "BLKSEQ",      "Blocking assignment inside sequential always_ff", "error", "-Wall", true},
        {"Clocking",  "UNOPTFLAT",   "Combinational feedback loop detection", "error", "-Wall", true},
        {"Clean",     "UNUSEDSIGNAL","Unused signal or undriven wire check", "info", "-Wall", true}
    };
    if (!snap.rtlFiles.isEmpty()) w->runVerilatorLint(snap.rtlFiles.first());
    if (w->stateJson().value("totalRules").toInt() == 0) w->setRules(defaultRules);
}

void hydratePanel(AtpgWorkbenchWidget* w, Session& session, const Shell& shell) {
    if (!w) return;
    const auto snap = captureWorkspaceSnapshot(session, shell);
    if (!snap.rtlFiles.isEmpty()) {
        w->extractFaultsFromVerilog(snap.rtlFiles.first());
        return;
    }
    nothingYet(w, "No Verilog here yet. The faults to test for are those of a design's gates; a chip built with scan chains gets its patterns from dft_patterns.");
}

void hydratePanel(EcoWorkbenchWidget* w, Session& session, const Shell& shell) {
    (void)session, (void)shell;
    nothingYet(w, "Nothing to compare yet: two netlists, before a change and after it.");
}

void hydratePanel(ScanDftViewWidget* w, Session& session, const Shell& shell) {
    (void)shell;
    const QString run = builtRun(session);
    if (!run.isEmpty()) {
        const cmd::Result r = session.call("flow_scan_chains", {{"run", run}});
        if (r.ok) {
            QList<ScanChainSpec> chains;
            for (const auto& cv : r.value.toObject()["chains"].toArray()) {
                const QJsonObject c = cv.toObject();
                QStringList flops;
                for (const auto& fv : c["flops"].toArray()) flops.append(fv.toString());
                chains.append({c["name"].toString(), c["scan_in"].toString(), c["scan_out"].toString(), flops, c["external_channels"].toInt(1)});
            }
            if (!chains.isEmpty()) {
                w->setWindowTitle("Scan / DFT Chains: " + run);
                w->setChains(chains);
                return;
            }
        }
    }
    nothingYet(w, "No scan chains yet. A chip gets them when it is built with scan_chains above 0; Test Patterns… in its Implement window then makes its manufacturing test.");
}

void hydratePanel(ClockCrossingViewsWidget* w, Session& session, const Shell& shell) {
    (void)shell;
    const QString run = builtRun(session);
    QList<ClockDomainRow> domains;
    if (!run.isEmpty()) {
        const double period = session.call("flow_status", {{"run", run}}).value.toObject()["clock_period_ns"].toDouble();
        for (const auto& v : session.call("flow_clock_tree", {{"run", run}}).value.toObject()["clocks"].toArray()) {
            const QJsonObject c = v.toObject(), root = c["nodes"][0].toObject();
            domains.append({c["clock"].toString(), root["name"].toString(), int(domains.size()), root["sinks"].toInt(), period});
        }
    }
    if (domains.isEmpty()) return nothingYet(w, "No clocks to show yet: they are read from the clock tree of a chip that is built.");
    w->setData(domains, {});
    if (domains.size() > 1) nothingYet(w, "What crosses from one clock to another is not listed here: it has not been checked.");
}

void hydratePanel(PowerIntentWidget* w, Session& session, const Shell& shell) {
    (void)session, (void)shell;
    nothingYet(w, "No power intent yet: which parts of the chip have a supply of their own, and when each is off. Write it here, or load it as UPF.");
}
void hydratePanel(PowerDiagramWidget* w, Session& session, const Shell& shell) {
    (void)session, (void)shell;
    nothingYet(w, "No power intent yet: which parts of the chip have a supply of their own, and when each is off. Load or write it as UPF in Power Intent.");
}
void hydratePanel(PowerDebugWidget* w, Session& session, const Shell& shell) {
    (void)session, (void)shell;
    nothingYet(w, "No power intent yet: which parts of the chip have a supply of their own, and when each is off. Load or write it as UPF in Power Intent.");
}
void hydratePanel(UpfCheckerWindow* w, Session& session, const Shell& shell) {
    (void)session, (void)shell;
    nothingYet(w, "No power intent yet: which parts of the chip have a supply of their own, and when each is off. Load or write it as UPF in Power Intent.");
}
void hydratePanel(UpfAnalyzeWidget* w, Session& session, const Shell& shell) {
    (void)session, (void)shell;
    nothingYet(w, "No power intent yet: which parts of the chip have a supply of their own, and when each is off. Load or write it as UPF in Power Intent.");
}
void hydratePanel(VoltageAreasWidget* w, Session& session, const Shell& shell) {
    (void)session, (void)shell;
    nothingYet(w, "No voltage areas yet: where on the die each supply of its own reaches. They belong to a power intent (UPF).");
}
void hydratePanel(LowPowerCellsWidget* w, Session& session, const Shell& shell) {
    (void)shell;
    QList<LowPowerCellEntry> cells;
    static const QRegularExpression isolation("iso(buf|lat|and|or)|inputiso"), shifter("lsbuf|level_?shift|lvl"), retention("retention|_ret_|dfret"), gate("header|footer|pwr_?switch|power_?switch|sleep");
    for (const auto& ln : session.workspace().libraries()) {
        auto& lib = session.workspace().library(ln);
        for (const auto& cn : lib.cells()) {
            const QString name = QString::fromStdString(cn);
            const char* role = name.contains(isolation) ? "isolation" : name.contains(shifter) ? "level_shifter" : name.contains(retention) ? "retention" : name.contains(gate) ? "power_switch" : nullptr;
            if (!role) continue;
            QStringList pins;
            for (const auto& v : lib.views(cn)) if (v.type == "symbol") for (const auto& p : lib.pins(cn, v.name)) pins << QString::fromStdString(p.name);
            cells.append({name, role, QString::fromStdString(ln), pins.join(' ')});
        }
    }
    if (cells.isEmpty()) return nothingYet(w, "No cells for switching parts of a chip off are in this workspace. SkyWater's standard cells have some; IHP's SG13G2 has none.");
    w->setCells(cells);
}
void hydratePanel(PgPatternDiagramWidget* w, Session& session, const Shell& shell) {
    (void)shell;
    const QString run = builtRun(session);
    if (!run.isEmpty()) {
        const cmd::Result r = session.call("flow_power_grid", {{"run", run}});
        if (r.ok) {
            const QJsonObject o = r.value.toObject();
            QList<PgStripeSpec> stripes;
            for (const auto& sv : o["stripes"].toArray()) {
                const QJsonObject s = sv.toObject();
                stripes.append({s["net"].toString(), s["layer"].toString(), s["width_um"].toDouble(), s["pitch_um"].toDouble(), s["is_power"].toBool(true)});
            }
            PowerIntentModel intent;
            for (const auto& dv : o["domains"].toArray()) {
                const QJsonObject d = dv.toObject();
                intent.domains.append({d["name"].toString(), d["supply_net"].toString(), d["ground_net"].toString(), {}, false, QStringLiteral("0"), false});
            }
            if (!stripes.isEmpty() || !intent.domains.isEmpty()) {
                w->setWindowTitle("PG Pattern & Domains: " + run);
                w->setData(stripes, intent);
                return;
            }
        }
    }
    nothingYet(w, "No power grid pattern yet. A chip gets its grid as it is built; its Implement window shows it drawn, and Power what it loses.");
}

void hydratePanel(FlowGatesWidget* w, Session& session, const Shell& shell) {
    (void)shell;
    const QString run = builtRun(session);
    if (run.isEmpty()) return nothingYet(w, "No chip has been built here yet, so there is nothing to pass or fail. Implement builds one.");
    const QJsonObject report = session.call("flow_report", {{"run", run}}).value.toObject(), status = session.call("flow_status", {{"run", run}}).value.toObject();
    const QJsonObject finish = metricsOf(report, "finish"), drc = metricsOf(report, "drc"), lvs = metricsOf(report, "lvs");
    QMap<QString, double> got;  // (one that is missing fails)
    if (drc["violations"].isDouble()) got["drc_errors"] = drc["violations"].toDouble();
    if (lvs["matched"].isBool()) got["lvs_mismatches"] = lvs["matched"].toBool() ? 0 : std::max(1, lvs["mismatches"].toInt());
    if (finish["setup_slack_ns"].isDouble()) got["setup_slack_ns"] = finish["setup_slack_ns"].toDouble();
    if (finish["hold_slack_ns"].isDouble()) got["hold_slack_ns"] = finish["hold_slack_ns"].toDouble();
    QList<StepProvenance> steps;
    for (const auto& v : status["stages"].toArray()) {
        const QJsonObject o = v.toObject();
        StepProvenance step;
        const QString name = o["name"].toString();
        step.stepId = name, step.toolName = name == "synth" ? "Yosys" : name == "drc" || name == "lvs" ? "KLayout" : "OpenROAD", step.stdoutLog = "Of " + run + ": " + o["state"].toString(), step.runtimeSec = o["elapsed_s"].toDouble();
        steps.append(step);
    }
    w->setData({{"drc_errors", 0.0, false, GateMode::Gating, false, {}}, {"lvs_mismatches", 0.0, false, GateMode::Gating, false, {}}, {"setup_slack_ns", 0.0, true, GateMode::Gating, false, {}}, {"hold_slack_ns", 0.0, true, GateMode::Gating, false, {}}}, got, steps);
}

void hydratePanel(CornerPerfWidget* w, Session& session, const Shell& shell) {
    (void)shell;
    const QString run = builtRun(session);
    const QJsonArray corners = run.isEmpty() ? QJsonArray() : session.call("timing_report", {{"run", run}}).value.toObject()["corners"].toArray();
    if (corners.isEmpty()) return nothingYet(w, run.isEmpty() ? "No chip has been built here yet. Once one is, its timing at every corner of the process is listed here; a circuit's corners are in its simulation view."
                                                               : "The timing of " + run + " has not been analyzed at its corners yet: Timing in its Implement window does it (timing_analyze).");
    QList<CornerDef> defs;
    QMap<QString, QMap<QString, double>> values;
    for (const auto& v : corners) {
        const QJsonObject c = v.toObject();
        const QString name = c["corner"].toString() + (corners[0].toObject()["mode"] == c["mode"] ? QString() : " " + c["mode"].toString()), file = c["liberty"][0].toString();
        // its voltage and temperature, as the foundry's file is named: ..._slow_1p08V_125C.lib, ...__ss_n40C_1v60.lib
        static const QRegularExpression volts("(\\d)[pv](\\d+)V?"), heat("([mn]?)(\\d+)C");
        const auto u = volts.match(file), t = heat.match(file);
        const double none = std::numeric_limits<double>::quiet_NaN();
        defs.append({name, c["corner"].toString(), u.hasMatch() ? (u.captured(1) + "." + u.captured(2)).toDouble() : none, t.hasMatch() ? (t.captured(1).isEmpty() ? 1 : -1) * t.captured(2).toDouble() : none, true});
        values[name] = {{"setup_slack_ns", c["setup_slack_ns"].toDouble()}, {"hold_slack_ns", c["hold_slack_ns"].toDouble()}};
    }
    w->setData(defs, {{"setup_slack_ns", std::nullopt, 0.0, std::nullopt}, {"hold_slack_ns", std::nullopt, 0.0, std::nullopt}}, values);
}

void hydratePanel(WaveTableWidget* w, Session& session, const Shell& shell) {
    if (!w) return;
    const auto snap = captureWorkspaceSnapshot(session, shell);
    if (!snap.rawFiles.isEmpty()) {
        try {
            const auto plots = sim::readRaw(snap.rawFiles.first().toStdString());
            if (!plots.empty() && plots.front().vectors.size() >= 2 && plots.front().data.size() >= 2) {
                const auto& pl = plots.front();
                const size_t n = std::min<size_t>(200, pl.data[0].size());
                std::vector<double> x(n);
                for (size_t i = 0; i < n; ++i) x[i] = pl.data[0][i].real();
                QStringList yNames;
                std::vector<std::vector<double>> ys;
                for (size_t v = 1; v < std::min<size_t>(pl.vectors.size(), 5); ++v) {
                    yNames << QString::fromStdString(pl.vectors[v]);
                    std::vector<double> col(n);
                    for (size_t i = 0; i < n; ++i) col[i] = pl.data[v][i].real();
                    ys.push_back(std::move(col));
                }
                w->setTraces(QString::fromStdString(pl.vectors[0]), x, yNames, ys);
                return;
            }
        } catch (...) {}
    }
}

void hydratePanel(TraceInfoWidget* w, Session& session, const Shell& shell) {
    if (!w) return;
    const auto snap = captureWorkspaceSnapshot(session, shell);
    if (!snap.rawFiles.isEmpty()) {
        try {
            const auto plots = sim::readRaw(snap.rawFiles.first().toStdString());
            if (!plots.empty() && plots.front().vectors.size() >= 2 && plots.front().data.size() >= 2) {
                const auto& pl = plots.front();
                const size_t n = pl.data[0].size();
                std::vector<double> x(n), y(n);
                for (size_t i = 0; i < n; ++i) {
                    x[i] = pl.data[0][i].real();
                    y[i] = pl.data[1][i].real();
                }
                w->setTrace(QString::fromStdString(pl.vectors[1]), x, y);
            }
        } catch (...) {}
    }
}

void hydratePanel(PathCompareWidget* w, Session& session, const Shell& shell) {
    (void)shell;
    const QString run = builtRun(session);
    if (!run.isEmpty()) {
        const cmd::Result r = session.call("flow_path_compare", {{"run", run}});
        if (r.ok) {
            const QJsonObject o = r.value.toObject();
            QList<CompareStage> stages;
            for (const auto& sv : o["stages"].toArray()) {
                const QJsonObject s = sv.toObject();
                stages.append({s["pin"].toString(), s["normal_delay_ns"].toDouble(), s["recalc_delay_ns"].toDouble()});
            }
            if (!stages.isEmpty()) {
                const QString title = QStringLiteral("%1 (%2 vs %3)")
                                          .arg(o["path"].toString(), o["label_a"].toString(), o["label_b"].toString());
                w->setWindowTitle("Path Comparison: " + run);
                w->setComparison(title, o["normal_slack_ns"].toDouble(), o["recalc_slack_ns"].toDouble(), stages);
                return;
            }
        }
    }
    nothingYet(w, "Nothing to compare yet: one path as two stages, two runs, or two timing corners see it. Build a chip in Implement, or load a comparison file.");
}

void hydratePanel(PathDelayProfileWidget* w, Session& session, const Shell& shell) {
    (void)shell;
    const QString run = builtRun(session);
    const QJsonArray steps = run.isEmpty() ? QJsonArray() : session.call("flow_slacks", {{"run", run}, {"most", 1}}).value.toObject()["paths"][0]["steps"].toArray();
    QList<DelayStage> stages;
    for (qsizetype k = 1; k < steps.size(); ++k) {
        const QJsonObject from = steps[k - 1].toObject(), to = steps[k].toObject();
        const double took = to["arrival_ns"].toDouble() - from["arrival_ns"].toDouble();
        const QString at = to["instance"].toString().isEmpty() ? to["pin"].toString() : to["instance"].toString();
        if (stages.isEmpty() || stages.last().label != at) stages.append({at, 0.0, 0.0});
        (from["instance"] == to["instance"] && !to["instance"].toString().isEmpty() ? stages.last().cellDelayNs : stages.last().netDelayNs) += took;
    }
    if (stages.isEmpty()) return nothingYet(w, "No chip has been built here yet: its paths are read from its routed layout.");
    w->setWindowTitle("Path Delay Profile: the slowest path of " + run);
    w->setStages(stages);
}

void hydratePanel(MetricHistogramWidget* w, Session& session, const Shell& shell) {
    (void)shell;
    const QString run = builtRun(session);
    std::vector<double> slacks;
    if (!run.isEmpty()) for (const auto& p : session.call("flow_slacks", {{"run", run}, {"most", 2000}}).value.toObject()["paths"].toArray()) slacks.push_back(p.toObject()["slack_ns"].toDouble());
    if (slacks.empty()) return nothingYet(w, "No chip has been built here yet: its paths are read from its routed layout.");
    w->setData("Setup slack of " + run, "ns", slacks, 20);
}

void hydratePanel(TimingDriverWidget* w, Session& session, const Shell& shell) {
    (void)shell;
    const QString run = builtRun(session);
    QList<TimingDriverPath> paths;
    if (!run.isEmpty()) {
        const QJsonObject got = session.call("flow_slacks", {{"run", run}}).value.toObject();
        for (const auto& v : got["paths"].toArray()) {
            const QJsonObject p = v.toObject();
            paths.append({p["slack_ns"].toDouble(), p["startpoint"].toString(), p["endpoint"].toString(), p["group"].toString(), got["stage"].toString(), std::numeric_limits<double>::quiet_NaN()});
        }
    }
    if (paths.isEmpty()) return nothingYet(w, "No chip has been built here yet: its paths are read from its routed layout.");
    w->setPaths(paths);
}

void hydratePanel(FuncSafetyPanel* w, Session& session, const Shell& shell) {
    (void)session, (void)shell;
    nothingYet(w, "No safety analysis here. OpenVLSI does not compute one: figures from a fault campaign or an FMEDA of yours can be listed here.");
}

void hydratePanel(VerifManagerWidget* w, Session& session, const Shell& shell) {
    (void)shell;
    // Every test, proof and check that ran, by name: how many of its runs passed, and how the last one ended
    QList<RegressionSession> sessions;
    const auto count = [&](const QString& name, bool over, bool good, const QString& state) {
        auto at = std::find_if(sessions.begin(), sessions.end(), [&](const auto& x) { return x.name == name; });
        if (at == sessions.end()) at = sessions.insert(sessions.end(), {name, 0, 0, {}});
        if (over) ++(good ? at->passed : at->failed);
        at->status = !over ? state : good ? "passed" : "failed";
    };
    for (const auto& v : session.call("test_list", {}).value.toArray()) { const QJsonObject r = v.toObject(); count("Test " + r["name"].toString(), r["state"] == "done", r["passed"].toBool(), r["state"].toString()); }
    for (const auto& v : session.call("flow_list", {}).value.toArray()) { const QJsonObject r = v.toObject(); count("Build " + r["design"].toString(), r["state"] == "done", r["clean"].toBool(), r["state"].toString()); }
    for (const auto& v : session.call("formal_list", {}).value.toArray()) {
        const QJsonObject r = v.toObject();
        const bool said = r["passed"].isBool() || r["equivalent"].isBool() || r["proven"].isBool();
        count("Proof " + r["run"].toString().section('/', 0, 0), r["state"] == "done" && said, r["passed"].toBool() || r["equivalent"].toBool() || r["proven"].toBool(), r["state"].toString());
    }
    for (const auto& v : session.call("verify_list", {}).value.toArray()) {
        const QJsonObject r = v.toObject();
        if (const QString kind = r["kind"].toString(); kind == "drc" || kind == "lvs")
            count(kind.toUpper() + " " + r["library"].toString() + "/" + r["cell"].toString(), r["state"] == "done", r[kind == "drc" ? "clean" : "matched"].toBool(), r["state"].toString());
    }
    if (sessions.isEmpty()) return nothingYet(w, "Nothing has been tested, proven or checked here yet. Each test bench, build, proof, DRC and LVS that runs is counted here.");
    w->setSessions(sessions);
}

void hydratePanel(VplanWidget* w, Session& session, const Shell& shell) {
    (void)session, (void)shell;
    nothingYet(w, "No plan yet: what has to be shown to work, and how far that is. What has run already is in Verification Management.");
}

void hydratePanel(RfEmCodesignWidget* w, Session& session, const Shell& shell) {
    if (!w) return;
    const auto snap = captureWorkspaceSnapshot(session, shell);
    w->setParams(snap.activeCell.isEmpty() ? "rf_top" : snap.activeCell, 1.0, 40.0, 2);
    if (!snap.s2pFiles.isEmpty()) w->loadTouchstone(snap.s2pFiles.first());
}

void hydratePanel(RfKitCheckPanel* w, Session& session, const Shell& shell) {
    (void)session, (void)shell;
    nothingYet(w, "Nothing to check yet: a kit, with the devices it has and those a design needs.");
}

void hydratePanel(ThreeDicWidget* w, Session& session, const Shell& shell) {
    (void)session, (void)shell;
    nothingYet(w, "No stacked dies here: each die, where nothing may be placed on it, and what joins them.");
}

void hydratePanel(RetimingViewWidget* w, Session& session, const Shell& shell) {
    (void)session, (void)shell;
    nothingYet(w, "No register has been moved here: the flow does not retime. What another tool reports can be loaded.");
}

void hydratePanel(BusAliasPanel* w, Session& session, const Shell& shell) {
    (void)session, (void)shell;
    nothingYet(w, "No aliases yet: a short name for a group of nets.");
}

void hydratePanel(PythonHooksPanel* w, Session& session, const Shell& shell) {
    (void)session, (void)shell;
    nothingYet(w, "No hooks yet: a few lines of Python for after a step. They are listed here and not run by themselves.");
}

void hydratePanel(ScriptParityPanel* w, Session& session, const Shell& shell) {
    (void)session, (void)shell;
    nothingYet(w, "No menus or buttons of your own yet. A script adds them.");
}

void hydratePanel(EquivGateManagerWidget* w, Session& session, const Shell& shell) {
    (void)session, (void)shell;
    nothingYet(w, "No gates to compare yet. Formal equivalence of a built chip and its Verilog is in its Implement window (formal_equivalence).");
}

void hydratePanel(FaultOverlayPanel* w, Session& session, const Shell& shell) {
    const auto snap = captureWorkspaceSnapshot(session, shell);
    QList<SchematicFault> faults;
    if (!snap.activeCell.isEmpty()) {
        const cmd::Result r = session.call("schematic_check", {{"library", snap.activeLib}, {"cell", snap.activeCell}, {"view", "schematic"}});
        for (const auto& e : r.value.toObject()["errors"].toArray()) faults.append({QString("ERC-%1").arg(faults.size() + 1), snap.activeCell, {}, "erc", e.toString()});
    }
    if (faults.isEmpty()) return nothingYet(w, snap.activeCell.isEmpty() ? QString("No schematic to check yet.") : "The electrical check of " + snap.activeLib + "/" + snap.activeCell + " finds no fault.");
    w->setFaults(faults);
}

void hydratePanel(TxnAnalyzerWidget* w, Session& session, const Shell& shell) {
    (void)session, (void)shell;
    nothingYet(w, "No transactions yet: what goes over a bus, each from its start to its end.");
}

void hydratePanel(EcoBufferWidget* w, Session& session, const Shell& shell) {
    (void)shell;
    QStringList buffers;
    for (const auto& ln : session.workspace().libraries())
        for (const auto& cn : session.workspace().library(ln).cells())
            if (const QString name = QString::fromStdString(cn); name.contains(QRegularExpression("_(buf|inv)_\\d+$"))) buffers << name;
    if (buffers.isEmpty()) return nothingYet(w, "No buffers in this workspace yet: a process's standard cells bring them (pdk_install_cells).");
    w->setLibraryBuffers(buffers);
}

void hydratePanel(ClockLcmView* w, Session& session, const Shell& shell) {
    (void)session, (void)shell;
    if (!w || !w->canvas()) return;
    w->canvas()->setCustomPair({"clk_core", 1.0, 0.0, 0.5, 0.08, QColor("#38bdf8")}, {"clk_io", 4.0, 0.0, 0.5, 0.12, QColor("#f59e0b")});
    nothingYet(w, "An example: a clock of 1 ns and one of 4 ns. Open it from a clock graph for clocks of your own.");
}

void hydratePanel(TestbenchSummaryWidget* w, Session& session, const Shell& shell) {
    if (!w) return;
    const auto snap = captureWorkspaceSnapshot(session, shell);
    TestbenchConfig cfg;
    cfg.library = snap.activeLib, cfg.cell = snap.activeCell, cfg.view = "schematic", cfg.simulator = "treespice";
    QString setup;
    if (!snap.activeCell.isEmpty())
        for (const auto& v : session.workspace().library(snap.activeLib.toStdString()).views(snap.activeCell.toStdString())) if (v.type == "maestro") setup = QString::fromStdString(v.name);
    if (!setup.isEmpty()) {
        const QJsonObject all = session.call("ade_setup_get", {{"library", snap.activeLib}, {"cell", snap.activeCell}, {"view", setup}}).value.toObject();
        for (const auto& v : all["tests"][0]["analyses"].toArray()) {
            const QJsonObject a = v.toObject();
            QStringList rest;
            for (auto it = a.begin(); it != a.end(); ++it) if (it.key() != "type" && it.key() != "enabled") rest << it.key() + "=" + it->toVariant().toString();
            cfg.analyses.append({a["type"].toString(), rest.join(' '), a["enabled"].toBool(true)});
        }
        const QJsonObject variables = all["variables"].toObject();
        for (auto it = variables.begin(); it != variables.end(); ++it) cfg.variables.append({it.key(), it->toVariant().toString()});
        for (const auto& v : all["outputs"].toArray()) cfg.outputs.append({v.toObject()["name"].toString(), v.toObject()["expression"].toString(), "", true, true, false});
    }
    w->setConfig(cfg);
    if (cfg.analyses.isEmpty()) nothingYet(w, snap.activeCell.isEmpty() ? QString("No cell to simulate yet.") : snap.activeLib + "/" + snap.activeCell + " has no simulation set up yet: Simulate on its schematic starts one.");
}

void hydratePanel(OptimizerPanel* w, Session& session, const Shell& shell) {
    (void)session, (void)shell;
    nothingYet(w, "Nothing to optimize yet. Optimize in a simulation view does it, with its own variables and outputs.");
}

void hydratePanel(ExplorationFormWidget* w, Session& session, const Shell& shell) {
    (void)session, (void)shell;
    nothingYet(w, "No parameters yet. Sweeps and Monte Carlo are set up in a simulation view, with its own variables.");
}

void hydratePanel(DirectPlotDialog* w, Session& session, const Shell& shell) {
    if (!w || !w->panel()) return;
    const auto snap = captureWorkspaceSnapshot(session, shell);
    DirectPlotContext ctx;
    ctx.availableAnalyses = {"tran", "ac", "dc", "op", "sp"};
    if (!snap.activeLib.isEmpty() && !snap.activeCell.isEmpty()) {
        const cmd::Result erc = session.call("schematic_check", {{"library", snap.activeLib}, {"cell", snap.activeCell}, {"view", "schematic"}});
        if (erc.ok) {
            QStringList realNodes;
            for (const auto& nv : erc.value.toObject().value("nets").toArray())
                realNodes << nv.toObject().value("name").toString();
            if (!realNodes.isEmpty()) ctx.nodes = realNodes;
        }
    }
    w->panel()->setContext(ctx);
}

}  // namespace app
