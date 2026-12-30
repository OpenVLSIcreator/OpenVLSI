#include "app/manual_soc_workbench.h"
#include "app/session.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QSplitter>
#include <QTableWidget>
#include <QTabWidget>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <set>

namespace app {

namespace {

QRectF blockFootprint(const ManualMacroBlock& b) {
    const bool swapped = (b.rotDeg % 180) != 0;
    return QRectF(b.xUm, b.yUm, swapped ? b.hUm : b.wUm, swapped ? b.wUm : b.hUm);
}

QPointF blockCenter(const ManualMacroBlock& b) {
    return blockFootprint(b).center();
}

double distPointToSegment(const QPointF& p, const QPointF& a, const QPointF& b) {
    const double dx = b.x() - a.x(), dy = b.y() - a.y();
    const double len2 = dx * dx + dy * dy;
    if (len2 < 1e-9) return std::hypot(p.x() - a.x(), p.y() - a.y());
    const double t = std::clamp(((p.x() - a.x()) * dx + (p.y() - a.y()) * dy) / len2, 0.0, 1.0);
    return std::hypot(p.x() - (a.x() + t * dx), p.y() - (a.y() + t * dy));
}

bool segsTooClose(const QPointF& a0, const QPointF& a1, const QPointF& b0, const QPointF& b1, double minSp) {
    const QRectF ra = QRectF(a0, a1).normalized().adjusted(-minSp, -minSp, minSp, minSp);
    const QRectF rb = QRectF(b0, b1).normalized().adjusted(-0.5, -0.5, 0.5, 0.5);
    if (!ra.intersects(rb)) return false;
    const double d = std::min({
        distPointToSegment(a0, b0, b1),
        distPointToSegment(a1, b0, b1),
        distPointToSegment(b0, a0, a1),
        distPointToSegment(b1, a0, a1)
    });
    if (d < minSp) return true;
    // Check orthogonal crossing
    const bool aHoriz = std::abs(a0.y() - a1.y()) < 1e-3;
    const bool bHoriz = std::abs(b0.y() - b1.y()) < 1e-3;
    if (aHoriz != bHoriz) {
        const QPointF& h0 = aHoriz ? a0 : b0;
        const QPointF& h1 = aHoriz ? a1 : b1;
        const QPointF& v0 = aHoriz ? b0 : a0;
        const QPointF& v1 = aHoriz ? b1 : a1;
        const double hx0 = std::min(h0.x(), h1.x()) - minSp, hx1 = std::max(h0.x(), h1.x()) + minSp;
        const double vy0 = std::min(v0.y(), v1.y()) - minSp, vy1 = std::max(v0.y(), v1.y()) + minSp;
        if (v0.x() >= hx0 && v0.x() <= hx1 && h0.y() >= vy0 && h0.y() <= vy1) return true;
    }
    return false;
}

}  // namespace

std::vector<LswLayerSpec> defaultLswLayers() {
    return {
        {"NWELL",  31, 0, "WELL", 1.20, 2.40, QColor("#386641"), true,  true},
        {"DIFF",    1, 0, "WELL", 0.30, 0.60, QColor("#2a9d8f"), true,  true},
        {"POLY",    5, 0, "V",    0.13, 0.32, QColor("#e63946"), true,  true},
        {"M1",      8, 0, "H",    0.16, 0.36, QColor("#3b82f6"), true,  true},
        {"V1",     19, 0, "VIA",  0.19, 0.42, QColor("#93c5fd"), true,  true},
        {"M2",     10, 0, "V",    0.20, 0.42, QColor("#f97316"), true,  true},
        {"V2",     29, 0, "VIA",  0.19, 0.42, QColor("#fdba74"), true,  true},
        {"M3",     30, 0, "H",    0.20, 0.42, QColor("#06b6d4"), true,  true},
        {"V3",     49, 0, "VIA",  0.19, 0.42, QColor("#67e8f9"), true,  true},
        {"M4",     50, 0, "V",    0.28, 0.56, QColor("#a855f7"), true,  true},
        {"V4",     66, 0, "VIA",  0.28, 0.56, QColor("#d8b4fe"), true,  true},
        {"M5",     67, 0, "H",    0.40, 0.84, QColor("#eab308"), true,  true},
        {"TM1",   126, 0, "PG",   2.00, 4.00, QColor("#f59e0b"), true,  true},
        {"GUARD",  14, 0, "WELL", 2.00, 4.00, QColor("#10b981"), true,  true},
        {"PAD",   134, 0, "PG",  24.00,48.00, QColor("#ec4899"), true,  true}
    };
}

std::vector<SocStageSpec> defaultManualSocStages() {
    return {
        {"arch",      "1. Architecture & Die Partitioning",       false, true, "Define die size, domains, macro halos, and I/O pad budget"},
        {"schematic", "2. Block Schematics & Symbol Entry",       false, true, "Draw transistors, SRAM, PLL, NPU/GPU cells by hand (editor_open)"},
        {"sim_pre",   "3. Pre-Layout ERC & TreeSPICE Simulation", true,  true, "Verification: schematic_check + TreeSPICE (.op/.ac/.tran/.pss)"},
        {"floorplan", "4. Hand Floorplan, Macros & Guard Rings",  false, true, "Drag/rotate macros on die canvas + stamp analog guard rings"},
        {"layout",    "5. Hand Placement & Multi-Layer Routing",  false, true, "Manhattan wire/bus/shield routing + auto-vias + power/clock"},
        {"drc_lvs",   "6. Physical Signoff (Live DRC & LVS)",     true,  true, "Verification: real-time DRC halos + KLayout verify_drc / verify_lvs"},
        {"pex_em_si", "7. RCX/PEX, 2.5D/3D MoM EM & SI Eye",      true,  true, "Verification: verify_extract + ui_layout_3d + ui_si_eye_analyzer"},
        {"tapeout",   "8. Commit OADB, Ship It & GDSII Export",   true,  true, "Commit hand canvas to OADB + ship_view + layout_export_gds"}
    };
}

ManualSocDesignState buildDefaultManualSocFloorplan() {
    ManualSocDesignState ds;
    ds.layers = defaultLswLayers();
    ds.dieWidthUm = 1600.0;
    ds.dieHeightUm = 1200.0;
    ds.coreMarginUm = 90.0;
    ds.snapUm = 10.0;

    // M1-class heterogeneous SoC starter floorplan positioned cleanly inside core (90..1510, 90..1110)
    ds.blocks = {
        {"cpu_cluster",    "Quad-Core RV32I/P-Core",  "Digital", "VDD_CORE", 130, 640, 380, 390, 0, 15, false, QColor("#2563eb"), true, true},
        {"npu_systolic",   "INT8 Systolic AI Engine", "Digital", "VDD_CORE", 560, 640, 410, 390, 0, 15, false, QColor("#7c3aed"), true, true},
        {"gpu_tile",       "Tiled Shader Rasterizer", "Digital", "VDD_CORE", 1020, 640, 420, 390, 0, 15, false, QColor("#0891b2"), true, true},
        {"sram_bank0",     "Unified L2/SLC Bank 0",   "SRAM",    "VDD_SRAM", 130, 150, 380, 410, 0, 20, false, QColor("#059669"), true, true},
        {"sram_bank1",     "Unified L2/SLC Bank 1",   "SRAM",    "VDD_SRAM", 560, 150, 410, 410, 0, 20, false, QColor("#10b981"), true, true},
        {"pll_analog",     "Type-II Charge-Pump PLL", "Analog",  "AVDD",     1030, 370, 200, 190, 0, 25, true,  QColor("#d97706"), true, true},
        {"sar_adc",        "12-bit SAR ADC + CDAC",   "Analog",  "AVDD",     1260, 370, 180, 190, 0, 25, true,  QColor("#ea580c"), true, true},
        {"audio_video",    "I2S FIR + H.264 DCT",     "Digital", "VDD_CORE", 1030, 150, 410, 170, 0, 15, false, QColor("#db2777"), true, true}
    };

    // Starter hand-routed backbone wires (NoC AXI bus + PLL clk trunk)
    ds.wires = {
        {"axi_cpu_sram0", "M3", 30, 6.0, 4, false, {{320, 640}, {320, 560}}, {{320, 600}}},
        {"axi_npu_sram1", "M4", 50, 6.0, 4, false, {{765, 640}, {765, 560}}, {{765, 600}}},
        {"clk_pll_trunk", "M5", 67, 5.0, 1, true,  {{1030, 465}, {995, 465}, {995, 605}, {765, 605}}, {{995, 465}, {995, 605}}}
    };

    // Perimeter I/O pins on die edges
    ds.pins = {
        {"VDD_CORE", "TM1", 126, {400, 1170}},
        {"VSS",      "TM1", 126, {800, 1170}},
        {"AVDD",     "TM1", 126, {1570, 465}},
        {"CLK_REF",  "M4",   50, {1570, 520}},
        {"AXI_TX",   "M3",   30, {30, 820}},
        {"UART_IO",  "M3",   30, {30, 340}},
        {"ADC_VIN",  "M4",   50, {1570, 380}},
        {"I2S_OUT",  "M3",   30, {1230, 30}}
    };

    recomputeManualSocMetricsAndDrc(ds);
    return ds;
}

void recomputeManualSocMetricsAndDrc(ManualSocDesignState& ds) {
    ds.drcIssues.clear();
    ds.ratsnest.clear();

    const QRectF coreRect(ds.coreMarginUm, ds.coreMarginUm,
                          std::max(10.0, ds.dieWidthUm - 2.0 * ds.coreMarginUm),
                          std::max(10.0, ds.dieHeightUm - 2.0 * ds.coreMarginUm));

    // 1. Macro Area Utilization & Placement DRC (Out-of-core, Overlap, Halo Violation)
    double macroArea = 0.0;
    for (size_t i = 0; i < ds.blocks.size(); ++i) {
        const auto& a = ds.blocks[i];
        const QRectF ra = blockFootprint(a);
        macroArea += ra.width() * ra.height();

        if (!coreRect.contains(ra)) {
            ds.drcIssues.push_back({
                "FP.CORE.BOUND", "ERROR", a.name,
                QStringLiteral("Macro '%1' extends outside core boundary (%2..%3, %4..%5 um)")
                    .arg(a.name).arg(coreRect.left(), 0, 'f', 0).arg(coreRect.right(), 0, 'f', 0)
                    .arg(coreRect.top(), 0, 'f', 0).arg(coreRect.bottom(), 0, 'f', 0),
                ra
            });
        }
        if (a.domain == "Analog" && !a.hasGuardRing) {
            ds.drcIssues.push_back({
                "AMS.GUARD.RING", "WARN", a.name,
                QStringLiteral("Analog block '%1' has no substrate isolation guard ring (use Guard Ring tool 'G')")
                    .arg(a.name),
                ra.adjusted(-a.haloUm, -a.haloUm, a.haloUm, a.haloUm)
            });
        }
        for (size_t j = i + 1; j < ds.blocks.size(); ++j) {
            const auto& b = ds.blocks[j];
            const QRectF rb = blockFootprint(b);
            if (ra.intersects(rb)) {
                ds.drcIssues.push_back({
                    "FP.MACRO.OVERLAP", "ERROR", a.name + " / " + b.name,
                    QStringLiteral("Hard macro overlap between '%1' and '%2'").arg(a.name, b.name),
                    ra.intersected(rb)
                });
            } else {
                const double minGap = std::max(a.haloUm, b.haloUm);
                const QRectF raH = ra.adjusted(-minGap * 0.5, -minGap * 0.5, minGap * 0.5, minGap * 0.5);
                const QRectF rbH = rb.adjusted(-minGap * 0.5, -minGap * 0.5, minGap * 0.5, minGap * 0.5);
                if (raH.intersects(rbH)) {
                    ds.drcIssues.push_back({
                        "FP.HALO.SPACE", "WARN", a.name + " / " + b.name,
                        QStringLiteral("Routing channel / halo between '%1' and '%2' is narrower than %3 um")
                            .arg(a.name, b.name).arg(minGap, 0, 'f', 0),
                        raH.intersected(rbH)
                    });
                }
            }
        }
    }
    const double coreArea = std::max(1.0, coreRect.width() * coreRect.height());
    ds.macroUtilPct = std::clamp(100.0 * macroArea / coreArea, 0.0, 100.0);

    // 2. Wire-to-Wire Same-Layer Different-Net Spacing & Short Check
    for (size_t i = 0; i < ds.wires.size(); ++i) {
        const auto& wa = ds.wires[i];
        for (size_t j = i + 1; j < ds.wires.size(); ++j) {
            const auto& wb = ds.wires[j];
            if (wa.layerName != wb.layerName || wa.net == wb.net) continue;
            const double minSp = 0.5 * (wa.widthUm + wb.widthUm) + 2.0;
            bool hit = false;
            for (size_t pa = 0; pa + 1 < wa.pointsUm.size() && !hit; ++pa) {
                for (size_t pb = 0; pb + 1 < wb.pointsUm.size() && !hit; ++pb) {
                    if (segsTooClose(wa.pointsUm[pa], wa.pointsUm[pa + 1], wb.pointsUm[pb], wb.pointsUm[pb + 1], minSp)) {
                        const QRectF box = QRectF(wa.pointsUm[pa], wa.pointsUm[pa + 1]).normalized()
                                               .united(QRectF(wb.pointsUm[pb], wb.pointsUm[pb + 1]).normalized());
                        ds.drcIssues.push_back({
                            "MET.SHORT.SPACE", "ERROR", wa.net + " / " + wb.net,
                            QStringLiteral("Same-layer (%1) short/spacing violation between nets '%2' and '%3'")
                                .arg(wa.layerName, wa.net, wb.net),
                            box
                        });
                        hit = true;
                    }
                }
            }
        }
    }

    // 3. Logical SoC Interconnect Ratsnest (Connectivity Flylines) & HPWL
    auto findBlk = [&](const QString& n) -> const ManualMacroBlock* {
        for (const auto& b : ds.blocks) if (b.name == n) return &b;
        return nullptr;
    };
    const std::vector<std::array<const char*, 3>> links = {
        {"axi_cpu_sram0", "cpu_cluster",  "sram_bank0"},
        {"axi_cpu_npu",   "cpu_cluster",  "npu_systolic"},
        {"axi_npu_sram1", "npu_systolic", "sram_bank1"},
        {"axi_npu_gpu",   "npu_systolic", "gpu_tile"},
        {"axi_gpu_sram1", "gpu_tile",     "sram_bank1"},
        {"clk_pll_trunk", "pll_analog",   "cpu_cluster"},
        {"clk_pll_npu",   "pll_analog",   "npu_systolic"},
        {"dma_av_sram1",  "audio_video",  "sram_bank1"},
        {"ams_adc_av",    "sar_adc",      "audio_video"}
    };
    std::set<QString> routedNetNames;
    for (const auto& w : ds.wires) routedNetNames.insert(w.net);

    double hpwlUm = 0.0;
    ds.routedNets = 0;
    for (const auto& lk : links) {
        const auto* b0 = findBlk(QString::fromLatin1(lk[1]));
        const auto* b1 = findBlk(QString::fromLatin1(lk[2]));
        if (!b0 || !b1) continue;
        const QPointF p0 = blockCenter(*b0), p1 = blockCenter(*b1);
        const QString netName = QString::fromLatin1(lk[0]);
        bool isRouted = routedNetNames.count(netName) > 0;
        // Also mark routed if any hand wire connects both block footprints!
        if (!isRouted) {
            const QRectF r0 = blockFootprint(*b0).adjusted(-20, -20, 20, 20);
            const QRectF r1 = blockFootprint(*b1).adjusted(-20, -20, 20, 20);
            for (const auto& w : ds.wires) {
                if (w.pointsUm.size() < 2) continue;
                const bool hit0 = r0.contains(w.pointsUm.front()) || r0.contains(w.pointsUm.back());
                const bool hit1 = r1.contains(w.pointsUm.front()) || r1.contains(w.pointsUm.back());
                if (hit0 && hit1) { isRouted = true; break; }
            }
        }
        if (isRouted) ++ds.routedNets;
        hpwlUm += std::abs(p1.x() - p0.x()) + std::abs(p1.y() - p0.y());
        ds.ratsnest.push_back({netName, b0->name, b1->name, p0, p1, isRouted});
    }
    ds.totalHpwlMm = hpwlUm / 1000.0;

    // 4. First-order Physical Estimates: Power-Grid IR Drop [mV] & Clock H-Tree Skew [ps]
    // Sheet resistance TM1 ~ 0.025 ohm/sq, current proportional to digital area & pitch
    const double strapFactor = ds.pgPitchUm / std::max(2.0, ds.pgWidthUm);
    ds.estIrDropMv = std::clamp(0.45 * strapFactor * (ds.macroUtilPct / 65.0), 4.0, 95.0);
    double minClkDist = 1e9, maxClkDist = 0.0;
    const auto* pll = findBlk("pll_analog");
    if (pll) {
        const QPointF pc = blockCenter(*pll);
        for (const auto& b : ds.blocks) {
            if (b.domain == "Digital" || b.domain == "SRAM") {
                const QPointF bc = blockCenter(b);
                const double d = std::abs(bc.x() - pc.x()) + std::abs(bc.y() - pc.y());
                minClkDist = std::min(minClkDist, d);
                maxClkDist = std::max(maxClkDist, d);
            }
        }
    }
    ds.estClkSkewPs = (maxClkDist > minClkDist) ? (maxClkDist - minClkDist) * 0.018 : 8.5;
}

bool isStageAutomationAllowed(const ManualSocFlowConfig& cfg, const QString& stageId) {
    if (cfg.policy == SocFlowPolicy::ManualOnly) return false;
    for (const auto& s : cfg.stages) {
        if (s.id == stageId) {
            if (s.verificationOnly) return false;
            return !s.manual;
        }
    }
    return false;
}

namespace {

oadb::Library& ensureLibrary(oadb::Workspace& ws, const std::string& libraryName) {
    const auto libs = ws.libraries();
    if (std::find(libs.begin(), libs.end(), libraryName) != libs.end()) {
        return ws.library(libraryName);
    }
    return ws.createLibrary(libraryName, libraryName + ".oadb");
}

}  // namespace

bool scaffoldManualSocHierarchy(oadb::Workspace& ws,
                                const std::string& libraryName,
                                const QStringList& extraBlocks,
                                QString* summaryOut) {
    if (libraryName.empty() || !oadb::validName(libraryName)) return false;
    oadb::Library& lib = ensureLibrary(ws, libraryName);
    if (!lib.libraryProp("tech").has_value()) {
        lib.setLibraryProp("tech", "\"sg13g2\"");
    }

    QStringList blocks = {
        QStringLiteral("cpu_cluster"),
        QStringLiteral("npu_systolic"),
        QStringLiteral("gpu_tile"),
        QStringLiteral("sram_bank0"),
        QStringLiteral("sram_bank1"),
        QStringLiteral("pll_analog"),
        QStringLiteral("sar_adc"),
        QStringLiteral("audio_video"),
        QStringLiteral("soc_top")
    };
    for (const QString& b : extraBlocks) {
        const QString t = b.trimmed();
        if (!t.isEmpty() && !blocks.contains(t)) blocks << t;
    }

    const auto existingCells = lib.cells();
    std::set<std::string> cellSet(existingCells.begin(), existingCells.end());
    int createdViews = 0;
    lib.change("scaffold_manual_soc", [&] {
        for (const QString& cellQ : blocks) {
            const std::string cn = cellQ.toStdString();
            if (!cellSet.count(cn)) {
                lib.createCell(cn);
                cellSet.insert(cn);
            }
            const auto views = lib.views(cn);
            bool hasSch = false, hasLay = false;
            for (const auto& vi : views) {
                if (vi.name == "schematic") hasSch = true;
                if (vi.name == "layout") hasLay = true;
            }
            if (!hasSch) {
                lib.createView(cn, "schematic", "schematic");
                lib.setProp(cn, "schematic", "build_mode", "\"manual\"");
                ++createdViews;
            }
            if (!hasLay) {
                lib.createView(cn, "layout", "layout");
                lib.setProp(cn, "layout", "build_mode", "\"manual\"");
                lib.setProp(cn, "layout", "metersPerDbu", "1e-9");
                ++createdViews;
            }
        }
    });
    ws.save();
    if (summaryOut) {
        *summaryOut = QStringLiteral("Scaffolded manual SoC library '%1' (%2 blocks, %3 new views) — 100% ready for hand build & verification.")
                          .arg(QString::fromStdString(libraryName)).arg(blocks.size()).arg(createdViews);
    }
    return true;
}

std::vector<SocBlockStatus> inspectWorkspaceSocBlocks(oadb::Workspace& ws, const std::string& libraryName) {
    std::vector<SocBlockStatus> out;
    const auto libs = ws.libraries();
    if (std::find(libs.begin(), libs.end(), libraryName) == libs.end()) return out;
    oadb::Library& lib = ws.library(libraryName);

    auto roleFor = [](const QString& name) -> QString {
        const QString lo = name.toLower();
        if (lo.contains("top") || lo.contains("chip")) return QStringLiteral("Top-Level SoC");
        if (lo.contains("cpu") || lo.contains("alu")) return QStringLiteral("CPU Cluster");
        if (lo.contains("npu") || lo.contains("mac")) return QStringLiteral("AI NPU Engine");
        if (lo.contains("gpu")) return QStringLiteral("GPU Tile");
        if (lo.contains("sram")) return QStringLiteral("Custom SRAM");
        if (lo.contains("pll") || lo.contains("adc")) return QStringLiteral("Mixed-Signal");
        if (lo.contains("audio") || lo.contains("video")) return QStringLiteral("Media DSP");
        return QStringLiteral("Custom Block");
    };

    for (const auto& cn : lib.cells()) {
        SocBlockStatus st;
        st.cell = QString::fromStdString(cn);
        st.role = roleFor(st.cell);
        for (const auto& vi : lib.views(cn)) {
            if (vi.name == "schematic") st.hasSchematic = true;
            if (vi.name == "layout") st.hasLayout = true;
        }
        out.push_back(st);
    }
    return out;
}

bool commitManualSocToWorkspace(oadb::Workspace& ws,
                                const std::string& libraryName,
                                const std::string& topCell,
                                const ManualSocDesignState& ds,
                                int* shapesWrittenOut,
                                QString* summaryOut) {
    if (libraryName.empty() || topCell.empty()) return false;
    QStringList blockNames;
    for (const auto& b : ds.blocks) blockNames << b.name;
    blockNames << QString::fromStdString(topCell);
    scaffoldManualSocHierarchy(ws, libraryName, blockNames, nullptr);

    oadb::Library& lib = ws.library(libraryName);
    // 1 um = 1000 dbu (1 nm resolution)
    auto toNm = [](double um) -> int64_t { return static_cast<int64_t>(std::llround(um * 1000.0)); };
    auto rectPoly = [&](int layer, double x0, double y0, double x1, double y1) {
        oadb::LayoutShape s;
        s.layer = layer;
        s.datatype = 0;
        s.kind = "polygon";
        s.points = {{toNm(x0), toNm(y0)}, {toNm(x1), toNm(y0)}, {toNm(x1), toNm(y1)}, {toNm(x0), toNm(y1)}};
        return s;
    };
    auto labelShape = [&](int layer, double x, double y, const QString& txt) {
        oadb::LayoutShape s;
        s.layer = layer;
        s.datatype = 0;
        s.kind = "text";
        s.points = {{toNm(x), toNm(y)}};
        s.text = txt.toStdString();
        return s;
    };

    std::vector<oadb::LayoutShape> shapes;
    std::vector<oadb::LayoutInstance> instances;
    // 1. Die prBoundary (layer 189) + Core outline (layer 189 dt=1)
    shapes.push_back(rectPoly(189, 0.0, 0.0, ds.dieWidthUm, ds.dieHeightUm));

    // 2. Hierarchical Macro Instances + Analog Guard Rings (layer 14) + Labels
    for (const auto& b : ds.blocks) {
        const QRectF r = blockFootprint(b);
        const int blockLayer = (b.domain == "Analog") ? 10 : (b.domain == "SRAM" ? 8 : 30);
        // Resolve a real hierarchical master cell in the workspace (case-insensitive match with non-empty layout preferred)
        std::string masterLib = libraryName;
        std::string masterCell = b.name.toStdString();
        bool foundExisting = false;
        for (const auto& ln : ws.libraries()) {
            if (ln == "analogLib") continue;
            auto& candLib = ws.library(ln);
            for (const auto& cn : candLib.cells()) {
                if (QString::fromStdString(cn).compare(b.name, Qt::CaseInsensitive) != 0) continue;
                bool hasLay = false;
                for (const auto& vi : candLib.views(cn))
                    if (vi.name == "layout") { hasLay = true; break; }
                if (!hasLay) continue;
                if (!candLib.layoutShapes(cn, "layout").empty() || !candLib.layoutInstances(cn, "layout").empty()) {
                    masterLib = ln;
                    masterCell = cn;
                    foundExisting = true;
                    break;
                }
            }
            if (foundExisting) break;
        }
        // Populate the scaffolded block's own layout view with its macro outline if empty
        if (!foundExisting && masterLib == libraryName && masterCell != topCell && oadb::validName(masterCell)) {
            bool hasLay = false;
            for (const auto& vi : lib.views(masterCell))
                if (vi.name == "layout") { hasLay = true; break; }
            if (hasLay && lib.layoutShapes(masterCell, "layout").empty() && lib.layoutInstances(masterCell, "layout").empty()) {
                lib.change("populate_manual_block_outline", [&] {
                    lib.setProp(masterCell, "layout", "metersPerDbu", "1e-9");
                    lib.addLayoutObjects(masterCell, "layout",
                                         {rectPoly(blockLayer, 0.0, 0.0, r.width(), r.height()),
                                          labelShape(blockLayer, r.width() * 0.5, r.height() * 0.5, b.name)},
                                         {});
                });
            }
        }
        if (masterCell != topCell && oadb::validName(masterCell)) {
            oadb::LayoutInstance inst;
            inst.lib = (masterLib == libraryName) ? "" : masterLib;
            inst.cell = masterCell;
            inst.view = "layout";
            inst.at = {toNm(r.left()), toNm(r.top())};
            inst.angle = 0.0;
            inst.mirrorX = false;
            inst.mag = 1.0;
            inst.cols = 1;
            inst.rows = 1;
            instances.push_back(inst);
        } else {
            shapes.push_back(rectPoly(blockLayer, r.left(), r.top(), r.right(), r.bottom()));
            shapes.push_back(labelShape(blockLayer, r.center().x(), r.center().y(), b.name));
        }
        if (b.hasGuardRing) {
            const double gw = 8.0;
            const double g0 = b.haloUm * 0.5;
            shapes.push_back(rectPoly(14, r.left() - g0 - gw, r.top() - g0 - gw, r.right() + g0 + gw, r.top() - g0));
            shapes.push_back(rectPoly(14, r.left() - g0 - gw, r.bottom() + g0, r.right() + g0 + gw, r.bottom() + g0 + gw));
            shapes.push_back(rectPoly(14, r.left() - g0 - gw, r.top() - g0, r.left() - g0, r.bottom() + g0));
            shapes.push_back(rectPoly(14, r.right() + g0, r.top() - g0, r.right() + g0 + gw, r.bottom() + g0));
        }
    }

    // 3. Hand-routed wires (with multi-bit bus expansion & optional ground shields) + stacked vias
    for (const auto& w : ds.wires) {
        if (w.pointsUm.size() < 2) continue;
        const int bits = std::clamp(w.busBits, 1, 16);
        const double pitch = w.widthUm * 2.0;
        for (int bit = 0; bit < bits; ++bit) {
            const double off = (bit - 0.5 * (bits - 1)) * pitch;
            oadb::LayoutShape path;
            path.layer = w.gdsLayer;
            path.datatype = 0;
            path.kind = "path";
            path.width = toNm(w.widthUm);
            for (const auto& pt : w.pointsUm) path.points.push_back({toNm(pt.x() + off), toNm(pt.y() + off)});
            shapes.push_back(path);
        }
        if (w.shielded) {
            const double sOff = 0.5 * bits * pitch + w.widthUm;
            for (double sign : {-1.0, 1.0}) {
                oadb::LayoutShape sh;
                sh.layer = w.gdsLayer;
                sh.datatype = 0;
                sh.kind = "path";
                sh.width = toNm(w.widthUm * 0.6);
                for (const auto& pt : w.pointsUm) sh.points.push_back({toNm(pt.x() + sign * sOff), toNm(pt.y() + sign * sOff)});
                shapes.push_back(sh);
            }
        }
        shapes.push_back(labelShape(w.gdsLayer, w.pointsUm.front().x(), w.pointsUm.front().y(), w.net));
        for (const auto& vp : w.viaPointsUm) {
            const double hv = std::max(1.5, w.widthUm * 0.6);
            shapes.push_back(rectPoly(19, vp.x() - hv, vp.y() - hv, vp.x() + hv, vp.y() + hv));
        }
    }

    // 4. Power ring on TM1 (layer 126)
    const double pr = ds.coreMarginUm * 0.55;
    const double pw = ds.pgWidthUm;
    shapes.push_back(rectPoly(126, pr, pr, ds.dieWidthUm - pr, pr + pw));
    shapes.push_back(rectPoly(126, pr, ds.dieHeightUm - pr - pw, ds.dieWidthUm - pr, ds.dieHeightUm - pr));
    shapes.push_back(rectPoly(126, pr, pr, pr + pw, ds.dieHeightUm - pr));
    shapes.push_back(rectPoly(126, ds.dieWidthUm - pr - pw, pr, ds.dieWidthUm - pr, ds.dieHeightUm - pr));

    // 5. Hand-placed I/O Pins
    for (const auto& p : ds.pins) {
        shapes.push_back(rectPoly(p.gdsLayer, p.atUm.x() - 12.0, p.atUm.y() - 12.0, p.atUm.x() + 12.0, p.atUm.y() + 12.0));
        shapes.push_back(labelShape(p.gdsLayer, p.atUm.x(), p.atUm.y(), p.name));
    }

    lib.change("commit_manual_soc_layout", [&] {
        // Clear previous layout shapes and instances on topCell/layout and write fresh hierarchical geometry
        const auto prev = lib.layoutShapes(topCell, "layout");
        const auto prevInst = lib.layoutInstances(topCell, "layout");
        if (!prev.empty() || !prevInst.empty()) {
            std::vector<int64_t> ids, instIds;
            ids.reserve(prev.size());
            instIds.reserve(prevInst.size());
            for (const auto& ps : prev) ids.push_back(ps.id);
            for (const auto& pi : prevInst) instIds.push_back(pi.id);
            lib.deleteLayoutObjects(topCell, "layout", ids, instIds);
        }
        lib.setProp(topCell, "layout", "metersPerDbu", "1e-9");
        lib.setProp(topCell, "layout", "build_mode", "\"manual\"");
        lib.addLayoutObjects(topCell, "layout", shapes, instances);
    });
    ws.save();
    if (shapesWrittenOut) *shapesWrittenOut = static_cast<int>(shapes.size());
    if (summaryOut) {
        *summaryOut = QStringLiteral("Committed %1 hand-built layout shapes (macros, guard rings, power ring, %2 wire routes, %3 pins) to %4/%5/layout.")
                          .arg(shapes.size()).arg(ds.wires.size()).arg(ds.pins.size())
                          .arg(QString::fromStdString(libraryName), QString::fromStdString(topCell));
    }
    return true;
}

// ── Interactive Full-Custom VLSI Die Floorplan & Hand-Routing Canvas ──

class ManualSocCanvas : public QWidget {
    Q_OBJECT
public:
    ManualSocCanvas(ManualSocDesignState& ds, int& selectedBlockIdx, int& activeLayerIdx, ManualCadTool& tool, QWidget* parent = nullptr)
        : QWidget(parent), ds_(ds), selIdx_(selectedBlockIdx), activeLayerIdx_(activeLayerIdx), tool_(tool) {
        setMinimumSize(540, 380);
        setMouseTracking(true);
        setFocusPolicy(Qt::StrongFocus);
        fitView();
    }

    bool showRatsnest = true;
    bool showPowerMesh = true;
    bool showClockTree = true;
    bool showLiveDrc = true;
    bool showCongestion = false;
    int busBits = 1;
    double wireWidthUm = 5.0;
    bool wireShielded = false;

    void fitView() {
        zoom_ = 1.0;
        panPx_ = QPointF(0, 0);
        focusBox_ = QRectF();
        update();
    }

    void zoomToBox(const QRectF& umBox) {
        focusBox_ = umBox;
        update();
    }

signals:
    void selectionChanged(int blockIdx);
    void designEdited(const QString& note);
    void layerShortcut(int layerIdx);

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.fillRect(rect(), QColor("#0b0f16"));

        const QTransform xf = worldToScreen();
        const auto mapPt = [&](const QPointF& um) { return xf.map(um); };
        const auto mapRect = [&](const QRectF& um) {
            const QPointF p0 = xf.map(QPointF(um.left(), um.bottom()));
            const QPointF p1 = xf.map(QPointF(um.right(), um.top()));
            return QRectF(p0, p1).normalized();
        };

        auto layerVis = [&](const QString& name) -> bool {
            for (const auto& l : ds_.layers) if (l.name == name) return l.visible;
            return true;
        };
        auto layerCol = [&](const QString& name) -> QColor {
            for (const auto& l : ds_.layers) if (l.name == name) return l.color;
            return QColor("#60a5fa");
        };

        // 1. Subtle Die Grid (50 um minor, 200 um major)
        const QRectF dieScreen = mapRect(QRectF(0, 0, ds_.dieWidthUm, ds_.dieHeightUm));
        p.fillRect(dieScreen, QColor("#111722"));
        p.setPen(QPen(QColor("#1c2636"), 1.0));
        for (double x = 50.0; x < ds_.dieWidthUm; x += 50.0)
            p.drawLine(mapPt({x, 0}), mapPt({x, ds_.dieHeightUm}));
        for (double y = 50.0; y < ds_.dieHeightUm; y += 50.0)
            p.drawLine(mapPt({0, y}), mapPt({ds_.dieWidthUm, y}));

        // 2. Congestion / Channel Density Map Overlay (when enabled)
        if (showCongestion) {
            const int gx = 16, gy = 12;
            const double cw = ds_.dieWidthUm / gx, ch = ds_.dieHeightUm / gy;
            for (int ix = 0; ix < gx; ++ix) {
                for (int iy = 0; iy < gy; ++iy) {
                    const QRectF cell(ix * cw, iy * ch, cw, ch);
                    int load = 0;
                    for (const auto& r : ds_.ratsnest) {
                        if (!r.routed && QRectF(r.p0Um, r.p1Um).normalized().intersects(cell)) ++load;
                    }
                    for (const auto& w : ds_.wires) {
                        for (size_t k = 0; k + 1 < w.pointsUm.size(); ++k) {
                            if (QRectF(w.pointsUm[k], w.pointsUm[k + 1]).normalized().intersects(cell)) ++load;
                        }
                    }
                    if (load > 0) {
                        const double f = std::min(1.0, load / 5.0);
                        QColor hc = QColor::fromHsvF((1.0 - f) * 0.35, 0.85, 0.9, 0.22 + 0.25 * f);
                        p.fillRect(mapRect(cell), hc);
                    }
                }
            }
        }

        // 3. Die Boundary & Core Boundary
        p.setPen(QPen(QColor("#64748b"), 2.0));
        p.drawRect(dieScreen);
        const QRectF coreUm(ds_.coreMarginUm, ds_.coreMarginUm,
                            ds_.dieWidthUm - 2.0 * ds_.coreMarginUm,
                            ds_.dieHeightUm - 2.0 * ds_.coreMarginUm);
        p.setPen(QPen(QColor("#38bdf8"), 1.3, Qt::DashLine));
        p.drawRect(mapRect(coreUm));

        // 4. Power Mesh Overlay (TM1 Ring + Straps)
        if (showPowerMesh && layerVis("TM1")) {
            QColor pgCol = layerCol("TM1");
            pgCol.setAlpha(90);
            p.setPen(QPen(pgCol, 3.0));
            const double pr = ds_.coreMarginUm * 0.55;
            p.drawRect(mapRect(QRectF(pr, pr, ds_.dieWidthUm - 2.0 * pr, ds_.dieHeightUm - 2.0 * pr)));
            pgCol.setAlpha(55);
            p.setPen(QPen(pgCol, 1.5, Qt::DotLine));
            for (double x = ds_.coreMarginUm + ds_.pgPitchUm * 0.5; x < ds_.dieWidthUm - ds_.coreMarginUm; x += ds_.pgPitchUm)
                p.drawLine(mapPt({x, pr}), mapPt({x, ds_.dieHeightUm - pr}));
            for (double y = ds_.coreMarginUm + ds_.pgPitchUm * 0.5; y < ds_.dieHeightUm - ds_.coreMarginUm; y += ds_.pgPitchUm)
                p.drawLine(mapPt({pr, y}), mapPt({ds_.dieWidthUm - pr, y}));
        }

        // 5. Hand-Placed Macro Blocks, Keepout Halos, Guard Rings & Origin Orientation Marks
        for (size_t i = 0; i < ds_.blocks.size(); ++i) {
            const auto& b = ds_.blocks[i];
            const QRectF rUm = blockFootprint(b);
            const QRectF rPx = mapRect(rUm);
            const bool selected = (static_cast<int>(i) == selIdx_);

            // Routing Halo outline
            const QRectF haloPx = mapRect(rUm.adjusted(-b.haloUm, -b.haloUm, b.haloUm, b.haloUm));
            p.setPen(QPen(QColor(148, 163, 184, 75), 1.0, Qt::DotLine));
            p.setBrush(Qt::NoBrush);
            p.drawRect(haloPx);

            // Analog Substrate Guard Ring (P+/N-Well double ring)
            if (b.hasGuardRing && layerVis("GUARD")) {
                const QRectF grPx = mapRect(rUm.adjusted(-b.haloUm * 0.65, -b.haloUm * 0.65, b.haloUm * 0.65, b.haloUm * 0.65));
                QColor grCol = layerCol("GUARD");
                p.setPen(QPen(grCol, 2.4));
                p.setBrush(Qt::NoBrush);
                p.drawRect(grPx);
            }

            // Macro fill & border
            QColor fill = b.color;
            fill.setAlpha(selected ? 115 : 72);
            p.fillRect(rPx, fill);
            p.setPen(QPen(selected ? QColor("#ffffff") : b.color.lighter(135), selected ? 2.4 : 1.4));
            p.drawRect(rPx);

            // Orientation triangle at lower-left corner (R0/R90/R180/R270 visual cue like Virtuoso)
            const double tri = std::min(12.0, std::min(rPx.width(), rPx.height()) * 0.16);
            QPolygonF origTri;
            if (b.rotDeg == 0) origTri << rPx.bottomLeft() << rPx.bottomLeft() + QPointF(tri, 0) << rPx.bottomLeft() + QPointF(0, -tri);
            else if (b.rotDeg == 90) origTri << rPx.bottomRight() << rPx.bottomRight() + QPointF(-tri, 0) << rPx.bottomRight() + QPointF(0, -tri);
            else if (b.rotDeg == 180) origTri << rPx.topRight() << rPx.topRight() + QPointF(-tri, 0) << rPx.topRight() + QPointF(0, tri);
            else origTri << rPx.topLeft() << rPx.topLeft() + QPointF(tri, 0) << rPx.topLeft() + QPointF(0, tri);
            p.setBrush(QColor("#f8fafc"));
            p.setPen(Qt::NoPen);
            p.drawPolygon(origTri);

            // Block name, domain, size & rotation label (scale-adaptive, never clips!)
            p.setPen(QColor("#f1f5f9"));
            QFont bf = font();
            bf.setBold(true);
            const double ptSz = std::clamp(rPx.width() / 13.5, 7.0, 10.5);
            bf.setPointSizeF(ptSz);
            p.setFont(bf);
            QString txt;
            if (rPx.width() < 78.0 || rPx.height() < 48.0) {
                txt = b.name;
            } else {
                txt = QString("%1\n%2 | R%3\n%4x%5 um%6")
                          .arg(b.name, b.powerDomain)
                          .arg(b.rotDeg)
                          .arg(rUm.width(), 0, 'f', 0).arg(rUm.height(), 0, 'f', 0)
                          .arg(b.hasGuardRing ? " [GR]" : "");
            }
            p.drawText(rPx.adjusted(4, 3, -4, -3), Qt::AlignCenter | Qt::TextWordWrap, txt);
        }

        // 6. Symmetric Clock H-Tree Overlay (PLL -> Digital/SRAM leaf centers)
        if (showClockTree && layerVis("M5")) {
            const ManualMacroBlock* pll = nullptr;
            for (const auto& b : ds_.blocks) if (b.name.contains("pll", Qt::CaseInsensitive)) { pll = &b; break; }
            if (pll) {
                const QPointF root = blockCenter(*pll);
                const QPointF spine(ds_.dieWidthUm * 0.5, ds_.dieHeightUm * 0.5);
                p.setPen(QPen(QColor(34, 211, 238, 175), 2.0, Qt::DashDotLine));
                p.drawLine(mapPt(root), mapPt({spine.x(), root.y()}));
                p.drawLine(mapPt({spine.x(), root.y()}), mapPt(spine));
                for (const auto& b : ds_.blocks) {
                    if (&b == pll || b.domain == "Analog") continue;
                    const QPointF bc = blockCenter(b);
                    p.drawLine(mapPt(spine), mapPt({spine.x(), bc.y()}));
                    p.drawLine(mapPt({spine.x(), bc.y()}), mapPt(bc));
                    p.setBrush(QColor("#22d3ee"));
                    p.drawEllipse(mapPt(bc), 3.0, 3.0);
                }
            }
        }

        // 7. Hand-Routed Wires, Multi-Bit Buses, Shields & Auto-Vias
        for (const auto& w : ds_.wires) {
            if (!layerVis(w.layerName) || w.pointsUm.size() < 2) continue;
            const QColor wc = layerCol(w.layerName);
            const double pxW = std::max(1.8, w.widthUm * pxPerUm());
            const int bits = std::clamp(w.busBits, 1, 8);
            const double pitchUm = w.widthUm * 1.8;
            for (int bit = 0; bit < bits; ++bit) {
                const double off = (bit - 0.5 * (bits - 1)) * pitchUm;
                p.setPen(QPen(wc, pxW, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));
                for (size_t k = 0; k + 1 < w.pointsUm.size(); ++k) {
                    p.drawLine(mapPt(w.pointsUm[k] + QPointF(off, off)),
                               mapPt(w.pointsUm[k + 1] + QPointF(off, off)));
                }
            }
            if (w.shielded) {
                const double sOff = 0.5 * bits * pitchUm + w.widthUm;
                p.setPen(QPen(QColor("#94a3b8"), std::max(1.0, pxW * 0.5), Qt::DashLine));
                for (double sgn : {-1.0, 1.0}) {
                    for (size_t k = 0; k + 1 < w.pointsUm.size(); ++k) {
                        p.drawLine(mapPt(w.pointsUm[k] + QPointF(sgn * sOff, sgn * sOff)),
                                   mapPt(w.pointsUm[k + 1] + QPointF(sgn * sOff, sgn * sOff)));
                    }
                }
            }
            // Draw via stack squares
            for (const auto& vp : w.viaPointsUm) {
                const QPointF sp = mapPt(vp);
                p.setBrush(QColor("#f8fafc"));
                p.setPen(QPen(wc.darker(140), 1.2));
                p.drawRect(QRectF(sp.x() - 3.5, sp.y() - 3.5, 7.0, 7.0));
                p.drawLine(sp + QPointF(-3, -3), sp + QPointF(3, 3));
                p.drawLine(sp + QPointF(3, -3), sp + QPointF(-3, 3));
            }
        }

        // 8. Live Interactive Wire Rubber-Band while drawing
        if (tool_ == ManualCadTool::DrawWire && !draftWire_.empty()) {
            const QColor wc = (activeLayerIdx_ >= 0 && activeLayerIdx_ < static_cast<int>(ds_.layers.size()))
                                  ? ds_.layers[static_cast<size_t>(activeLayerIdx_)].color
                                  : QColor("#38bdf8");
            p.setPen(QPen(wc, std::max(2.0, wireWidthUm * pxPerUm()), Qt::DashLine));
            for (size_t k = 0; k + 1 < draftWire_.size(); ++k)
                p.drawLine(mapPt(draftWire_[k]), mapPt(draftWire_[k + 1]));
            // Orthogonal L-preview to cursor
            const QPointF last = draftWire_.back();
            const QPointF elbow(cursorUm_.x(), last.y());
            p.drawLine(mapPt(last), mapPt(elbow));
            p.drawLine(mapPt(elbow), mapPt(cursorUm_));
        }

        // 9. Ratsnest / Flylines (Unrouted Nets)
        if (showRatsnest) {
            for (const auto& r : ds_.ratsnest) {
                if (r.routed) continue;
                p.setPen(QPen(QColor(250, 204, 21, 185), 1.3, Qt::DotLine));
                p.drawLine(mapPt(r.p0Um), mapPt(r.p1Um));
            }
        }

        // 10. Hand-Placed I/O Pins
        if (layerVis("PAD")) {
            for (const auto& pin : ds_.pins) {
                const QPointF sp = mapPt(pin.atUm);
                p.setBrush(layerCol(pin.layerName));
                p.setPen(QPen(QColor("#ffffff"), 1.0));
                p.drawRect(QRectF(sp.x() - 5, sp.y() - 5, 10, 10));
                p.setPen(QColor("#e2e8f0"));
                QFont pf = font();
                pf.setPointSizeF(std::max(7.5, pf.pointSizeF() - 2.0));
                p.setFont(pf);
                p.drawText(QRectF(sp.x() - 32, sp.y() - 18, 64, 14), Qt::AlignCenter, pin.name);
            }
        }

        // 11. Real-Time DRC Violation Markers & Focus Highlight
        if (showLiveDrc) {
            for (const auto& hit : ds_.drcIssues) {
                const QRectF hPx = mapRect(hit.boxUm).adjusted(-3, -3, 3, 3);
                const bool isErr = (hit.severity == "ERROR");
                p.setPen(QPen(isErr ? QColor("#ff3b5c") : QColor("#fbbf24"), isErr ? 2.2 : 1.6));
                p.setBrush(isErr ? QColor(255, 59, 92, 48) : QColor(251, 191, 36, 30));
                p.drawRect(hPx);
                // X cross for immediate visual recognition like Calibre RVE
                p.drawLine(hPx.topLeft(), hPx.bottomRight());
                p.drawLine(hPx.topRight(), hPx.bottomLeft());
            }
        }
        if (!focusBox_.isEmpty()) {
            const QRectF fPx = mapRect(focusBox_).adjusted(-6, -6, 6, 6);
            p.setPen(QPen(QColor("#00e5ff"), 2.5, Qt::DashLine));
            p.setBrush(Qt::NoBrush);
            p.drawRect(fPx);
        }

        // 12. Interactive CAD Ruler
        if (hasRuler_) {
            const QPointF p0 = mapPt(rulerStartUm_), p1 = mapPt(rulerEndUm_);
            p.setPen(QPen(QColor("#fde047"), 1.8));
            p.drawLine(p0, p1);
            p.drawEllipse(p0, 3.5, 3.5);
            p.drawEllipse(p1, 3.5, 3.5);
            const double dx = std::abs(rulerEndUm_.x() - rulerStartUm_.x());
            const double dy = std::abs(rulerEndUm_.y() - rulerStartUm_.y());
            const double manh = dx + dy;
            // First-order Elmore RC delay for M3 (~0.09 ohm/sq, 0.2 fF/um)
            const double elmorePs = 0.5 * (0.45 * manh) * (0.20 * manh) * 1e-3;
            const QString rTxt = QString("dX=%1 um  dY=%2 um  L_manh=%3 um  (~%4 ps)")
                                     .arg(dx, 0, 'f', 1).arg(dy, 0, 'f', 1).arg(manh, 0, 'f', 1).arg(elmorePs, 0, 'f', 1);
            const QPointF mid = 0.5 * (p0 + p1);
            p.fillRect(QRectF(mid.x() - 125, mid.y() - 22, 250, 18), QColor(15, 23, 42, 220));
            p.setPen(QColor("#fde047"));
            p.drawText(QRectF(mid.x() - 125, mid.y() - 22, 250, 18), Qt::AlignCenter, rTxt);
        }

        // 13. Top-Left Tool Mode Pill & Bottom CAD Coordinate HUD
        const char* toolNames[] = {"SELECT / MOVE (M)", "WIRE / BUS ROUTE (W)", "STAMP GUARD RING (G)", "PLACE PIN / PAD (P)", "CAD RULER (K)"};
        const QString actLayer = (activeLayerIdx_ >= 0 && activeLayerIdx_ < static_cast<int>(ds_.layers.size()))
                                     ? ds_.layers[static_cast<size_t>(activeLayerIdx_)].name
                                     : QStringLiteral("M1");
        p.fillRect(QRectF(10, 10, 340, 22), QColor(15, 23, 42, 215));
        p.setPen(QColor("#38bdf8"));
        QFont hudF = font();
        hudF.setBold(true);
        hudF.setPointSizeF(std::max(8.0, hudF.pointSizeF() - 1.5));
        p.setFont(hudF);
        p.drawText(QRectF(16, 10, 328, 22), Qt::AlignVCenter | Qt::AlignLeft,
                   QString("Tool: %1  |  Layer: %2  |  Grid: %3 um")
                       .arg(toolNames[static_cast<int>(tool_)], actLayer).arg(ds_.snapUm, 0, 'f', 0));

        p.fillRect(QRectF(0, height() - 22, width(), 22), QColor(15, 23, 42, 230));
        p.setPen(QColor("#cbd5e1"));
        p.drawText(QRectF(8, height() - 22, width() - 16, 22), Qt::AlignVCenter | Qt::AlignLeft,
                   QString("(%1, %2) um | Die %3x%4 | HPWL %5mm | Nets %6/%7 | DRC %8 | Zoom %9% | R:Rot F:Fit")
                       .arg(cursorUm_.x(), 0, 'f', 0).arg(cursorUm_.y(), 0, 'f', 0)
                       .arg(ds_.dieWidthUm, 0, 'f', 0).arg(ds_.dieHeightUm, 0, 'f', 0)
                       .arg(ds_.totalHpwlMm, 0, 'f', 2)
                       .arg(ds_.routedNets).arg(ds_.ratsnest.size())
                       .arg(ds_.drcIssues.size())
                       .arg(int(std::round(zoom_ * 100.0))));
    }

    void mousePressEvent(QMouseEvent* e) override {
        setFocus();
        const QPointF um = snap(screenToWorld(e->position()));
        cursorUm_ = um;

        if (e->button() == Qt::MiddleButton || (e->button() == Qt::RightButton && draftWire_.empty())) {
            panning_ = true;
            panLast_ = e->position();
            return;
        }
        if (e->button() == Qt::RightButton && tool_ == ManualCadTool::DrawWire && !draftWire_.empty()) {
            commitDraftWire();
            return;
        }
        if (e->button() != Qt::LeftButton) return;

        if (tool_ == ManualCadTool::SelectMove) {
            int hit = hitBlock(um);
            if (hit >= 0) {
                selIdx_ = hit;
                draggingBlock_ = true;
                dragOffsetUm_ = um - QPointF(ds_.blocks[static_cast<size_t>(hit)].xUm, ds_.blocks[static_cast<size_t>(hit)].yUm);
                emit selectionChanged(hit);
                update();
            }
        } else if (tool_ == ManualCadTool::DrawWire) {
            if (draftWire_.empty()) {
                draftWire_.push_back(um);
                draftVias_.clear();
            } else {
                const QPointF prev = draftWire_.back();
                const QPointF elbow(um.x(), prev.y());
                if (std::hypot(elbow.x() - prev.x(), elbow.y() - prev.y()) > 1.0)
                    draftWire_.push_back(elbow);
                draftWire_.push_back(um);
            }
            update();
        } else if (tool_ == ManualCadTool::GuardRing) {
            int hit = hitBlock(um);
            if (hit >= 0) {
                ds_.blocks[static_cast<size_t>(hit)].hasGuardRing = !ds_.blocks[static_cast<size_t>(hit)].hasGuardRing;
                selIdx_ = hit;
                recomputeManualSocMetricsAndDrc(ds_);
                emit selectionChanged(hit);
                emit designEdited(QStringLiteral("Toggled P+/N-Well substrate guard ring on %1").arg(ds_.blocks[static_cast<size_t>(hit)].name));
                update();
            }
        } else if (tool_ == ManualCadTool::PlacePin) {
            const auto& lay = ds_.layers[static_cast<size_t>(std::clamp(activeLayerIdx_, 0, static_cast<int>(ds_.layers.size()) - 1))];
            ds_.pins.push_back({QStringLiteral("PIN_%1").arg(ds_.pins.size() + 1), lay.name, lay.gdsLayer, um});
            emit designEdited(QStringLiteral("Placed manual pin PIN_%1 on %2 at (%3, %4) um")
                                  .arg(ds_.pins.size()).arg(lay.name).arg(um.x(), 0, 'f', 0).arg(um.y(), 0, 'f', 0));
            update();
        } else if (tool_ == ManualCadTool::Ruler) {
            rulerStartUm_ = um;
            rulerEndUm_ = um;
            hasRuler_ = true;
            draggingRuler_ = true;
            update();
        }
    }

    void mouseMoveEvent(QMouseEvent* e) override {
        if (panning_) {
            panPx_ += (e->position() - panLast_);
            panLast_ = e->position();
            update();
            return;
        }
        const QPointF um = snap(screenToWorld(e->position()));
        cursorUm_ = um;
        if (draggingBlock_ && selIdx_ >= 0 && selIdx_ < static_cast<int>(ds_.blocks.size())) {
            auto& b = ds_.blocks[static_cast<size_t>(selIdx_)];
            b.xUm = std::clamp(snapVal(um.x() - dragOffsetUm_.x()), 0.0, ds_.dieWidthUm - 40.0);
            b.yUm = std::clamp(snapVal(um.y() - dragOffsetUm_.y()), 0.0, ds_.dieHeightUm - 40.0);
            recomputeManualSocMetricsAndDrc(ds_);
            emit designEdited({});
        } else if (draggingRuler_) {
            rulerEndUm_ = um;
        }
        update();
    }

    void mouseReleaseEvent(QMouseEvent*) override {
        panning_ = false;
        if (draggingBlock_) {
            draggingBlock_ = false;
            emit designEdited(QStringLiteral("Moved macro %1").arg(ds_.blocks[static_cast<size_t>(selIdx_)].name));
        }
        draggingRuler_ = false;
    }

    void mouseDoubleClickEvent(QMouseEvent*) override {
        if (tool_ == ManualCadTool::DrawWire && draftWire_.size() >= 2) commitDraftWire();
    }

    void wheelEvent(QWheelEvent* e) override {
        const double dy = e->angleDelta().y();
        if (std::abs(dy) < 1e-3) return;
        const double factor = std::pow(1.0018, dy);
        zoom_ = std::clamp(zoom_ * factor, 0.5, 8.0);
        update();
    }

    void keyPressEvent(QKeyEvent* e) override {
        if (e->key() == Qt::Key_F) { fitView(); return; }
        if (e->key() == Qt::Key_R && selIdx_ >= 0 && selIdx_ < static_cast<int>(ds_.blocks.size())) {
            auto& b = ds_.blocks[static_cast<size_t>(selIdx_)];
            b.rotDeg = (b.rotDeg + 90) % 360;
            recomputeManualSocMetricsAndDrc(ds_);
            emit designEdited(QStringLiteral("Rotated %1 to R%2").arg(b.name).arg(b.rotDeg));
            update();
            return;
        }
        if ((e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) && tool_ == ManualCadTool::DrawWire && draftWire_.size() >= 2) {
            commitDraftWire();
            return;
        }
        if (e->key() == Qt::Key_Escape) {
            draftWire_.clear();
            draftVias_.clear();
            hasRuler_ = false;
            update();
            return;
        }
        // Quick metal layer keys 1..5 (drops auto-via if mid-wire!)
        if (e->key() >= Qt::Key_1 && e->key() <= Qt::Key_5) {
            const int mIdx = 3 + (e->key() - Qt::Key_1) * 2;  // M1=3, M2=5, M3=7, M4=9, M5=11
            if (tool_ == ManualCadTool::DrawWire && !draftWire_.empty()) draftVias_.push_back(draftWire_.back());
            emit layerShortcut(mIdx);
            return;
        }
        QWidget::keyPressEvent(e);
    }

private:
    double pxPerUm() const {
        const double pad = 28.0;
        const double topHud = 34.0;
        const double botHud = 26.0;
        const double sx = std::max(10.0, width() - 2.0 * pad) / std::max(1.0, ds_.dieWidthUm);
        const double sy = std::max(10.0, height() - topHud - botHud - pad) / std::max(1.0, ds_.dieHeightUm);
        return std::min(sx, sy) * zoom_;
    }

    QTransform worldToScreen() const {
        const double s = pxPerUm();
        const double ox = 0.5 * (width() - ds_.dieWidthUm * s) + panPx_.x();
        const double oy = 0.5 * (height() + 8.0 + ds_.dieHeightUm * s) + panPx_.y();
        QTransform xf;
        xf.translate(ox, oy);
        xf.scale(s, -s);  // Y-up standard VLSI coordinate system
        return xf;
    }

    QPointF screenToWorld(const QPointF& px) const {
        bool ok = false;
        const QTransform inv = worldToScreen().inverted(&ok);
        return ok ? inv.map(px) : QPointF();
    }

    double snapVal(double v) const {
        const double g = std::max(0.5, ds_.snapUm);
        return std::round(v / g) * g;
    }
    QPointF snap(const QPointF& p) const { return {snapVal(p.x()), snapVal(p.y())}; }

    int hitBlock(const QPointF& um) const {
        for (int i = static_cast<int>(ds_.blocks.size()) - 1; i >= 0; --i) {
            if (blockFootprint(ds_.blocks[static_cast<size_t>(i)]).contains(um)) return i;
        }
        return -1;
    }

    void commitDraftWire() {
        if (draftWire_.size() < 2) { draftWire_.clear(); return; }
        const auto& lay = ds_.layers[static_cast<size_t>(std::clamp(activeLayerIdx_, 0, static_cast<int>(ds_.layers.size()) - 1))];
        ManualWireRoute w;
        w.net = QStringLiteral("net_hand_%1").arg(ds_.wires.size() + 1);
        w.layerName = lay.name;
        w.gdsLayer = lay.gdsLayer;
        w.widthUm = wireWidthUm;
        w.busBits = busBits;
        w.shielded = wireShielded;
        w.pointsUm = draftWire_;
        w.viaPointsUm = draftVias_;
        ds_.wires.push_back(w);
        draftWire_.clear();
        draftVias_.clear();
        recomputeManualSocMetricsAndDrc(ds_);
        emit designEdited(QStringLiteral("Routed %1 (%2-bit%3) on %4")
                              .arg(w.net).arg(w.busBits).arg(w.shielded ? ", shielded" : "", w.layerName));
        update();
    }

    ManualSocDesignState& ds_;
    int& selIdx_;
    int& activeLayerIdx_;
    ManualCadTool& tool_;

    double zoom_ = 1.0;
    QPointF panPx_;
    QPointF cursorUm_;
    QRectF focusBox_;

    bool panning_ = false;
    QPointF panLast_;
    bool draggingBlock_ = false;
    QPointF dragOffsetUm_;

    std::vector<QPointF> draftWire_;
    std::vector<QPointF> draftVias_;

    bool hasRuler_ = false;
    bool draggingRuler_ = false;
    QPointF rulerStartUm_, rulerEndUm_;
};

// ── Main Heavy-UI Manual Full-Custom SoC Workbench ──

ManualSocWorkbenchWidget::ManualSocWorkbenchWidget(Session* session, QWidget* parent)
    : QWidget(parent), session_(session) {
    setAccessibleName(QStringLiteral("Manual Full-Custom SoC Builder and Verification-Only Cockpit"));
    cfg_.stages = defaultManualSocStages();
    design_ = buildDefaultManualSocFloorplan();

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(8, 8, 8, 8);
    root->setSpacing(6);

    // 1. Top CAD Toolbar Row 1: Policy, Library, Scaffold & Commit-to-OADB
    auto* topBar = new QHBoxLayout;
    policyBox_ = new QComboBox(this);
    policyBox_->addItems({
        QStringLiteral("100% Manual Build + Verification Only (Auto-PnR Locked)"),
        QStringLiteral("Hybrid Per-Stage (Manual + Selective Automation)")
    });
    libEdit_ = new QLineEdit(cfg_.library, this);
    libEdit_->setMaximumWidth(140);
    auto* scaffoldBtn = new QPushButton("Scaffold SoC Hierarchy", this);
    scaffoldBtn->setProperty("api", "ui_manual_soc_workbench");
    auto* addBlockBtn = new QPushButton("+ Add Block…", this);
    addBlockBtn->setProperty("api", "ui_manual_soc_workbench");
    auto* commitBtn   = new QPushButton("Commit Canvas → OADB Layout", this);
    commitBtn->setProperty("api", "ui_manual_soc_workbench");
    commitBtn->setStyleSheet("QPushButton { font-weight: bold; }");

    topBar->addWidget(new QLabel("Flow Mode:"));
    topBar->addWidget(policyBox_, 1);
    topBar->addWidget(new QLabel("Lib:"));
    topBar->addWidget(libEdit_);
    topBar->addWidget(scaffoldBtn);
    topBar->addWidget(addBlockBtn);
    topBar->addWidget(commitBtn);
    root->addLayout(topBar);

    // 2. Top CAD Toolbar Row 2: Direct-Manipulation Tools, Bus/Shield Controls, Grid & Visual Overlays
    auto* cadBar = new QHBoxLayout;
    cadBar->setSpacing(4);
    toolSelectBtn_ = new QPushButton("Select/Move (M)", this);
    toolWireBtn_   = new QPushButton("Wire/Bus (W)", this);
    toolGuardBtn_  = new QPushButton("Guard Ring (G)", this);
    toolPinBtn_    = new QPushButton("Pin/Pad (P)", this);
    toolRulerBtn_  = new QPushButton("Ruler (K)", this);
    for (QPushButton* b : {toolSelectBtn_, toolWireBtn_, toolGuardBtn_, toolPinBtn_, toolRulerBtn_}) {
        b->setCheckable(true);
        b->setProperty("api", "ui_manual_soc_workbench");
        cadBar->addWidget(b);
    }
    toolSelectBtn_->setChecked(true);

    cadBar->addSpacing(6);
    wireWidthSpin_ = new QDoubleSpinBox(this); wireWidthSpin_->setRange(1.0, 40.0); wireWidthSpin_->setValue(5.0); wireWidthSpin_->setSuffix(" um"); wireWidthSpin_->setMaximumWidth(86);
    busBitsSpin_   = new QSpinBox(this); busBitsSpin_->setRange(1, 8); busBitsSpin_->setValue(1); busBitsSpin_->setSuffix("b"); busBitsSpin_->setMaximumWidth(58);
    shieldCheck_   = new QCheckBox("Shield", this);
    snapBox_       = new QComboBox(this); snapBox_->addItems({"1 um", "5 um", "10 um", "25 um"}); snapBox_->setCurrentIndex(2);
    auto* fitBtn   = new QPushButton("Fit (F)", this);
    fitBtn->setProperty("api", "ui_manual_soc_workbench");

    cadBar->addWidget(new QLabel("W:")); cadBar->addWidget(wireWidthSpin_);
    cadBar->addWidget(new QLabel("Bus:")); cadBar->addWidget(busBitsSpin_);
    cadBar->addWidget(shieldCheck_);
    cadBar->addWidget(new QLabel("Grid:")); cadBar->addWidget(snapBox_);
    cadBar->addWidget(fitBtn);

    cadBar->addSpacing(6);
    ovRatsnest_   = new QCheckBox("Ratsnest", this);   ovRatsnest_->setChecked(true);
    ovPowerMesh_  = new QCheckBox("PG Mesh", this);    ovPowerMesh_->setChecked(true);
    ovClockTree_  = new QCheckBox("Clk H-Tree", this); ovClockTree_->setChecked(true);
    ovLiveDrc_    = new QCheckBox("Live DRC", this);   ovLiveDrc_->setChecked(true);
    ovCongestion_ = new QCheckBox("Congestion", this); ovCongestion_->setChecked(false);
    for (QCheckBox* c : {ovRatsnest_, ovPowerMesh_, ovClockTree_, ovLiveDrc_, ovCongestion_}) cadBar->addWidget(c);
    cadBar->addStretch(1);
    root->addLayout(cadBar);

    // 3. Main Vertical Splitter: 3-Pane CAD Cockpit (Top) + Compact RVE/Stages/Log Strip (Bottom)
    auto* vSplit = new QSplitter(Qt::Vertical, this);
    auto* hSplit = new QSplitter(Qt::Horizontal, vSplit);

    // ── LEFT DOCK: LSW Layer Selection Window + SoC Hierarchy Tree ──
    auto* leftSplit = new QSplitter(Qt::Vertical, hSplit);
    leftSplit->setMinimumWidth(220);
    leftSplit->setMaximumWidth(265);
    auto* lswWrap = new QWidget(leftSplit);
    auto* lswLay = new QVBoxLayout(lswWrap);
    lswLay->setContentsMargins(0, 0, 0, 0);
    lswLay->setSpacing(4);
    auto* lswHdr = new QHBoxLayout;
    lswHdr->setSpacing(3);
    lswHdr->addWidget(new QLabel("<b>LSW</b>"));
    auto makeLswBtn = [&](const char* txt, const char* tip) {
        auto* b = new QToolButton(lswWrap);
        b->setText(txt);
        b->setToolTip(tip);
        b->setStyleSheet("QToolButton { padding: 1px 5px; font-size: 10px; font-weight: bold; }");
        return b;
    };
    auto* avBtn = makeLswBtn("AV", "All Visible");
    auto* nvBtn = makeLswBtn("NV", "None Visible");
    auto* asBtn = makeLswBtn("AS", "All Selectable");
    auto* nsBtn = makeLswBtn("NS", "None Selectable");
    lswHdr->addStretch(1);
    lswHdr->addWidget(avBtn); lswHdr->addWidget(nvBtn); lswHdr->addWidget(asBtn); lswHdr->addWidget(nsBtn);
    lswLay->addLayout(lswHdr);

    lswTable_ = new QTableWidget(0, 4, lswWrap);
    lswTable_->setHorizontalHeaderLabels({"Layer", "Dir", "V", "S"});
    lswTable_->verticalHeader()->setVisible(false);
    lswTable_->verticalHeader()->setDefaultSectionSize(22);
    lswTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
    lswTable_->setSelectionMode(QAbstractItemView::SingleSelection);
    lswTable_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    for (int c = 1; c < 4; ++c) lswTable_->horizontalHeader()->setSectionResizeMode(c, QHeaderView::ResizeToContents);
    lswLay->addWidget(lswTable_, 1);

    auto* treeWrap = new QWidget(leftSplit);
    auto* treeLay = new QVBoxLayout(treeWrap);
    treeLay->setContentsMargins(0, 4, 0, 0);
    treeLay->setSpacing(4);
    treeLay->addWidget(new QLabel("<b>SoC Block Hierarchy</b>"));
    blockTree_ = new QTreeWidget(treeWrap);
    blockTree_->setHeaderLabels({"Block", "Dom", "W×H"});
    blockTree_->setRootIsDecorated(false);
    blockTree_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    blockTree_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    blockTree_->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    treeLay->addWidget(blockTree_, 1);
    leftSplit->addWidget(lswWrap);
    leftSplit->addWidget(treeWrap);
    leftSplit->setStretchFactor(0, 3);
    leftSplit->setStretchFactor(1, 2);

    // ── CENTER PRIMARY VIEWPORT: Interactive Manual VLSI Canvas ──
    canvas_ = new ManualSocCanvas(design_, selectedBlockIdx_, activeLayerIdx_, activeTool_, hSplit);

    // ── RIGHT DOCK: Block Inspector + Live Electrical HUD + Verification-Only Signoff Cockpit ──
    auto* rightPane = new QWidget(hSplit);
    rightPane->setMinimumWidth(295);
    rightPane->setMaximumWidth(335);
    auto* rLay = new QVBoxLayout(rightPane);
    rLay->setContentsMargins(4, 0, 0, 0);
    rLay->setSpacing(6);

    policyBanner_ = new QLabel(rightPane);
    policyBanner_->setWordWrap(true);
    rLay->addWidget(policyBanner_);

    auto* hudBox = new QGroupBox("Live Physical && Electrical HUD", rightPane);
    auto* hudLay = new QVBoxLayout(hudBox);
    hudMetricsLabel_ = new QLabel(hudBox);
    hudMetricsLabel_->setWordWrap(true);
    hudLay->addWidget(hudMetricsLabel_);
    rLay->addWidget(hudBox);

    auto* inspBox = new QGroupBox("Selected Macro Inspector", rightPane);
    auto* inspForm = new QFormLayout(inspBox);
    inspForm->setSpacing(4);
    selBlockTitle_ = new QLabel("<b>cpu_cluster</b>", inspBox);
    blkXSpin_ = new QDoubleSpinBox(inspBox); blkXSpin_->setDecimals(0); blkXSpin_->setRange(0, 4000); blkXSpin_->setSingleStep(10);
    blkYSpin_ = new QDoubleSpinBox(inspBox); blkYSpin_->setDecimals(0); blkYSpin_->setRange(0, 4000); blkYSpin_->setSingleStep(10);
    blkWSpin_ = new QDoubleSpinBox(inspBox); blkWSpin_->setDecimals(0); blkWSpin_->setRange(40, 2000); blkWSpin_->setSingleStep(10);
    blkHSpin_ = new QDoubleSpinBox(inspBox); blkHSpin_->setDecimals(0); blkHSpin_->setRange(40, 2000); blkHSpin_->setSingleStep(10);
    blkHaloSpin_ = new QDoubleSpinBox(inspBox); blkHaloSpin_->setDecimals(0); blkHaloSpin_->setRange(0, 100); blkHaloSpin_->setSingleStep(5);
    blkDomainBox_ = new QComboBox(inspBox); blkDomainBox_->addItems({"VDD_CORE", "VDD_SRAM", "AVDD", "VDD_IO"});
    blkGuardCheck_ = new QCheckBox("P+/N-Well Guard Ring", inspBox);
    auto* rotBtn = new QPushButton("Rotate 90° (R)", inspBox);
    rotBtn->setProperty("api", "ui_manual_soc_workbench");
    inspForm->addRow("Block:", selBlockTitle_);
    inspForm->addRow("X / Y (µm):", [&] {
        auto* w = new QWidget(inspBox); auto* h = new QHBoxLayout(w); h->setContentsMargins(0,0,0,0); h->setSpacing(4);
        h->addWidget(blkXSpin_); h->addWidget(blkYSpin_); return w;
    }());
    inspForm->addRow("W / H (µm):", [&] {
        auto* w = new QWidget(inspBox); auto* h = new QHBoxLayout(w); h->setContentsMargins(0,0,0,0); h->setSpacing(4);
        h->addWidget(blkWSpin_); h->addWidget(blkHSpin_); return w;
    }());
    inspForm->addRow("Halo / Pwr:", [&] {
        auto* w = new QWidget(inspBox); auto* h = new QHBoxLayout(w); h->setContentsMargins(0,0,0,0); h->setSpacing(4);
        h->addWidget(blkHaloSpin_); h->addWidget(blkDomainBox_); return w;
    }());
    inspForm->addRow(blkGuardCheck_, rotBtn);
    rLay->addWidget(inspBox);

    // Verification-Only Signoff Cockpit (always active)
    auto* verBox = new QGroupBox("Verification-Only Signoff Cockpit", rightPane);
    auto* verGrid = new QGridLayout(verBox);
    verGrid->setSpacing(4);
    auto* openSchBtn = new QPushButton("Edit Schematic", verBox); openSchBtn->setProperty("api", "editor_open");
    auto* openLayBtn = new QPushButton("Open LayoutViewer", verBox); openLayBtn->setProperty("api", "editor_open");
    auto* ercBtn     = new QPushButton("ERC Check", verBox); ercBtn->setProperty("api", "schematic_check");
    auto* connBtn    = new QPushButton("Ratsnest Check", verBox); connBtn->setProperty("api", "layout_connectivity");
    auto* drcBtn     = new QPushButton("Run DRC", verBox); drcBtn->setProperty("api", "verify_drc");
    auto* lvsBtn     = new QPushButton("Run LVS", verBox); lvsBtn->setProperty("api", "verify_lvs");
    auto* pexBtn     = new QPushButton("Extract PEX", verBox); pexBtn->setProperty("api", "verify_extract");
    auto* view3dBtn  = new QPushButton("3D Stackup && MoM", verBox); view3dBtn->setProperty("api", "ui_layout_3d");
    auto* siBtn      = new QPushButton("SI Eye / PEX", verBox); siBtn->setProperty("api", "ui_si_eye_analyzer");
    auto* shipBtn    = new QPushButton("Ship It / GDS", verBox); shipBtn->setProperty("api", "ship_view");
    verGrid->addWidget(openSchBtn, 0, 0); verGrid->addWidget(openLayBtn, 0, 1);
    verGrid->addWidget(ercBtn,     1, 0); verGrid->addWidget(connBtn,    1, 1);
    verGrid->addWidget(drcBtn,     2, 0); verGrid->addWidget(lvsBtn,     2, 1);
    verGrid->addWidget(pexBtn,     3, 0); verGrid->addWidget(view3dBtn,  3, 1);
    verGrid->addWidget(siBtn,      4, 0); verGrid->addWidget(shipBtn,    4, 1);
    rLay->addWidget(verBox);

    // Guarded Automation Strip (Locked OFF in ManualOnly mode)
    auto* autoBox = new QGroupBox("Optional Automation (Guarded)", rightPane);
    auto* autoLay = new QVBoxLayout(autoBox);
    autoLay->setSpacing(4);
    autoPlaceBtn_ = new QPushButton(autoBox); autoPlaceBtn_->setProperty("api", "layout_place_blocks");
    autoRouteBtn_ = new QPushButton(autoBox); autoRouteBtn_->setProperty("api", "layout_route");
    autoFlowBtn_  = new QPushButton(autoBox); autoFlowBtn_->setProperty("api", "ui_stage");
    autoLay->addWidget(autoPlaceBtn_);
    autoLay->addWidget(autoRouteBtn_);
    autoLay->addWidget(autoFlowBtn_);
    rLay->addWidget(autoBox);
    rLay->addStretch(1);

    hSplit->addWidget(leftSplit);
    hSplit->addWidget(canvas_);
    hSplit->addWidget(rightPane);
    hSplit->setStretchFactor(0, 0);
    hSplit->setStretchFactor(1, 1);
    hSplit->setStretchFactor(2, 0);
    hSplit->setSizes({245, 675, 310});

    // ── BOTTOM DOCK: RVE DRC/Ratsnest Browser | Manual vs Auto Stages | Signoff Log ──
    bottomTabs_ = new QTabWidget(vSplit);
    rveTable_ = new QTableWidget(0, 4, bottomTabs_);
    rveTable_->setHorizontalHeaderLabels({"Type / Rule", "Severity", "Target / Net", "Diagnostic (Click row to highlight on canvas)"});
    rveTable_->verticalHeader()->setVisible(false);
    rveTable_->verticalHeader()->setDefaultSectionSize(24);
    rveTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
    for (int c = 0; c < 3; ++c) rveTable_->horizontalHeader()->setSectionResizeMode(c, QHeaderView::ResizeToContents);
    rveTable_->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch);
    bottomTabs_->addTab(rveTable_, "Live DRC && Ratsnest Navigator (RVE)");

    stageTable_ = new QTableWidget(0, 4, bottomTabs_);
    stageTable_->setHorizontalHeaderLabels({"SoC Build / Signoff Stage", "Category", "Execution Mode", "Hand-Build & Verification Workflow"});
    stageTable_->verticalHeader()->setVisible(false);
    stageTable_->verticalHeader()->setDefaultSectionSize(30);
    for (int c = 0; c < 3; ++c) stageTable_->horizontalHeader()->setSectionResizeMode(c, QHeaderView::ResizeToContents);
    stageTable_->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch);
    bottomTabs_->addTab(stageTable_, "Manual vs. Auto Stages");

    logBox_ = new QPlainTextEdit(bottomTabs_);
    logBox_->setReadOnly(true);
    logBox_->setPlaceholderText("Manual Full-Custom SoC command & signoff verification log...");
    bottomTabs_->addTab(logBox_, "Verification && Signoff Log");

    vSplit->addWidget(hSplit);
    vSplit->addWidget(bottomTabs_);
    vSplit->setSizes({480, 165});
    root->addWidget(vSplit, 1);

    // ── Signal Connections ──
    connect(policyBox_, &QComboBox::currentIndexChanged, this, [this](int idx) {
        setPolicy(idx == 0 ? SocFlowPolicy::ManualOnly : SocFlowPolicy::HybridPerStage);
    });
    connect(libEdit_, &QLineEdit::editingFinished, this, [this] { setLibrary(libEdit_->text().trimmed()); });
    connect(scaffoldBtn, &QPushButton::clicked, this, [this] { scaffoldStarterSoc(libEdit_->text().trimmed()); });
    connect(addBlockBtn, &QPushButton::clicked, this, [this] {
        bool ok = false;
        const QString nm = QInputDialog::getText(this, "Add Custom SoC Macro", "Block name:", QLineEdit::Normal, "serdes_phy", &ok).trimmed();
        if (!ok || nm.isEmpty()) return;
        design_.blocks.push_back({nm, "Custom Hand Block", "Digital", "VDD_CORE", 160, 160, 180, 140, 0, 15, false, QColor("#0284c7"), true, true});
        selectedBlockIdx_ = static_cast<int>(design_.blocks.size()) - 1;
        recomputeManualSocMetricsAndDrc(design_);
        rebuildBlockTree();
        rebuildInspectorFromSelection();
        rebuildRveTable();
        updateHudAndPolicy();
        canvas_->update();
        appendLog(QStringLiteral("Added custom block '%1' to manual die floorplan.").arg(nm));
    });
    connect(commitBtn, &QPushButton::clicked, this, [this] {
        QString msg;
        if (commitToWorkspace(&msg)) appendLog(QStringLiteral("[COMMIT] ") + msg);
    });

    connect(toolSelectBtn_, &QPushButton::clicked, this, [this] { setTool(ManualCadTool::SelectMove); });
    connect(toolWireBtn_,   &QPushButton::clicked, this, [this] { setTool(ManualCadTool::DrawWire); });
    connect(toolGuardBtn_,  &QPushButton::clicked, this, [this] { setTool(ManualCadTool::GuardRing); });
    connect(toolPinBtn_,    &QPushButton::clicked, this, [this] { setTool(ManualCadTool::PlacePin); });
    connect(toolRulerBtn_,  &QPushButton::clicked, this, [this] { setTool(ManualCadTool::Ruler); });
    connect(wireWidthSpin_, &QDoubleSpinBox::valueChanged, this, [this](double v) { canvas_->wireWidthUm = v; });
    connect(busBitsSpin_,   &QSpinBox::valueChanged, this, [this](int v) { canvas_->busBits = v; });
    connect(shieldCheck_,   &QCheckBox::toggled, this, [this](bool on) { canvas_->wireShielded = on; });
    connect(snapBox_, &QComboBox::currentIndexChanged, this, [this](int idx) {
        const double vals[] = {1.0, 5.0, 10.0, 25.0};
        design_.snapUm = vals[std::clamp(idx, 0, 3)];
        canvas_->update();
    });
    connect(fitBtn, &QPushButton::clicked, canvas_, &ManualSocCanvas::fitView);

    connect(ovRatsnest_,   &QCheckBox::toggled, this, [this](bool on) { canvas_->showRatsnest = on; canvas_->update(); });
    connect(ovPowerMesh_,  &QCheckBox::toggled, this, [this](bool on) { canvas_->showPowerMesh = on; canvas_->update(); });
    connect(ovClockTree_,  &QCheckBox::toggled, this, [this](bool on) { canvas_->showClockTree = on; canvas_->update(); });
    connect(ovLiveDrc_,    &QCheckBox::toggled, this, [this](bool on) { canvas_->showLiveDrc = on; canvas_->update(); });
    connect(ovCongestion_, &QCheckBox::toggled, this, [this](bool on) { canvas_->showCongestion = on; canvas_->update(); });

    // LSW AV/NV/AS/NS quick buttons
    auto setAllLayers = [this](bool isVis, bool val) {
        for (auto& l : design_.layers) {
            if (isVis) l.visible = val;
            else l.selectable = val;
        }
        rebuildLswTable();
        canvas_->update();
    };
    connect(avBtn, &QToolButton::clicked, this, [=] { setAllLayers(true, true); });
    connect(nvBtn, &QToolButton::clicked, this, [=] { setAllLayers(true, false); });
    connect(asBtn, &QToolButton::clicked, this, [=] { setAllLayers(false, true); });
    connect(nsBtn, &QToolButton::clicked, this, [=] { setAllLayers(false, false); });
    connect(lswTable_, &QTableWidget::currentCellChanged, this, [this](int row, int, int, int) {
        if (row >= 0 && row < static_cast<int>(design_.layers.size())) setActiveLayer(row);
    });

    // Bi-directional cross-probe: Tree <-> Canvas <-> Inspector
    connect(blockTree_, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* item) {
        if (!item) return;
        const int idx = blockTree_->indexOfTopLevelItem(item);
        if (idx >= 0 && idx < static_cast<int>(design_.blocks.size())) {
            selectedBlockIdx_ = idx;
            rebuildInspectorFromSelection();
            canvas_->update();
        }
    });
    connect(canvas_, &ManualSocCanvas::selectionChanged, this, [this](int idx) {
        selectedBlockIdx_ = idx;
        if (idx >= 0 && idx < blockTree_->topLevelItemCount()) blockTree_->setCurrentItem(blockTree_->topLevelItem(idx));
        rebuildInspectorFromSelection();
    });
    connect(canvas_, &ManualSocCanvas::layerShortcut, this, [this](int idx) { setActiveLayer(idx); });
    connect(canvas_, &ManualSocCanvas::designEdited, this, [this](const QString& note) {
        if (!note.isEmpty()) appendLog(note);
        rebuildInspectorFromSelection();
        rebuildBlockTree();
        rebuildRveTable();
        updateHudAndPolicy();
        emit stateChanged();
    });

    // Inspector edits -> live canvas update
    auto applyInspector = [this] {
        if (syncingInspector_ || selectedBlockIdx_ < 0 || selectedBlockIdx_ >= static_cast<int>(design_.blocks.size())) return;
        auto& b = design_.blocks[static_cast<size_t>(selectedBlockIdx_)];
        b.xUm = blkXSpin_->value();
        b.yUm = blkYSpin_->value();
        b.wUm = blkWSpin_->value();
        b.hUm = blkHSpin_->value();
        b.haloUm = blkHaloSpin_->value();
        b.powerDomain = blkDomainBox_->currentText();
        b.hasGuardRing = blkGuardCheck_->isChecked();
        recomputeManualSocMetricsAndDrc(design_);
        rebuildBlockTree();
        rebuildRveTable();
        updateHudAndPolicy();
        canvas_->update();
        emit stateChanged();
    };
    for (QDoubleSpinBox* sp : {blkXSpin_, blkYSpin_, blkWSpin_, blkHSpin_, blkHaloSpin_})
        connect(sp, &QDoubleSpinBox::valueChanged, this, applyInspector);
    connect(blkDomainBox_, &QComboBox::currentIndexChanged, this, applyInspector);
    connect(blkGuardCheck_, &QCheckBox::toggled, this, applyInspector);
    connect(rotBtn, &QPushButton::clicked, this, [this] {
        if (selectedBlockIdx_ < 0 || selectedBlockIdx_ >= static_cast<int>(design_.blocks.size())) return;
        auto& b = design_.blocks[static_cast<size_t>(selectedBlockIdx_)];
        b.rotDeg = (b.rotDeg + 90) % 360;
        recomputeManualSocMetricsAndDrc(design_);
        rebuildRveTable();
        updateHudAndPolicy();
        canvas_->update();
    });

    // Click-to-highlight RVE row on canvas
    connect(rveTable_, &QTableWidget::currentCellChanged, this, [this](int row, int, int, int) {
        if (row < 0) return;
        if (row < static_cast<int>(design_.drcIssues.size())) {
            canvas_->zoomToBox(design_.drcIssues[static_cast<size_t>(row)].boxUm);
        } else {
            const int rIdx = row - static_cast<int>(design_.drcIssues.size());
            int cur = 0;
            for (const auto& r : design_.ratsnest) {
                if (r.routed) continue;
                if (cur == rIdx) {
                    canvas_->zoomToBox(QRectF(r.p0Um, r.p1Um).normalized());
                    break;
                }
                ++cur;
            }
        }
    });

    // Always-active Verification & Signoff cockpit actions
    connect(openSchBtn, &QPushButton::clicked, this, [this] {
        runSessionCmd("editor_open", {{"library", cfg_.library}, {"cell", selectedBlockName()}, {"view", "schematic"}}, "Edit Schematic");
    });
    connect(openLayBtn, &QPushButton::clicked, this, [this] {
        QString msg;
        commitToWorkspace(&msg);
        runSessionCmd("editor_open", {{"library", cfg_.library}, {"cell", cfg_.topCell}, {"view", "layout"}}, "Open LayoutViewer");
    });
    connect(ercBtn, &QPushButton::clicked, this, [this] {
        runSessionCmd("schematic_check", {{"library", cfg_.library}, {"cell", selectedBlockName()}, {"view", "schematic"}}, "ERC Check");
    });
    connect(connBtn, &QPushButton::clicked, this, [this] {
        runSessionCmd("layout_connectivity", {{"library", cfg_.library}, {"cell", cfg_.topCell}, {"view", "layout"}}, "Ratsnest / Connectivity");
    });
    connect(drcBtn, &QPushButton::clicked, this, [this] {
        QString msg;
        commitToWorkspace(&msg);
        runSessionCmd("verify_drc", {{"library", cfg_.library}, {"cell", cfg_.topCell}, {"view", "layout"}}, "DRC Verification");
    });
    connect(lvsBtn, &QPushButton::clicked, this, [this] {
        runSessionCmd("verify_lvs", {{"library", cfg_.library}, {"cell", cfg_.topCell}, {"view", "layout"}}, "LVS Verification");
    });
    connect(pexBtn, &QPushButton::clicked, this, [this] {
        runSessionCmd("verify_extract", {{"library", cfg_.library}, {"cell", cfg_.topCell}, {"view", "layout"}}, "RCX / PEX Extraction");
    });
    connect(view3dBtn, &QPushButton::clicked, this, [this] {
        QString msg;
        commitToWorkspace(&msg);
        runSessionCmd("ui_layout_3d", {{"library", cfg_.library}, {"cell", cfg_.topCell}, {"view", "layout"}, {"tab", 0}}, "2.5D/3D Layout & MoM");
    });
    connect(siBtn, &QPushButton::clicked, this, [this] {
        runSessionCmd("ui_si_eye_analyzer", {{"tab", 0}}, "SI Eye / PEX Analyzer");
    });
    connect(shipBtn, &QPushButton::clicked, this, [this] {
        QString msg;
        commitToWorkspace(&msg);
        runSessionCmd("ship_view", {{"library", cfg_.library}, {"cell", cfg_.topCell}, {"view", "layout"}}, "Ship It / GDS");
    });

    // Guarded Automation actions
    connect(autoPlaceBtn_, &QPushButton::clicked, this, [this] {
        if (!automationAllowed("floorplan")) { appendLog("BLOCKED: Auto-placement is locked in Manual-Only mode."); return; }
        runSessionCmd("layout_place_blocks", {{"library", cfg_.library}, {"cell", cfg_.topCell}, {"view", "layout"}}, "Auto-Place Blocks");
    });
    connect(autoRouteBtn_, &QPushButton::clicked, this, [this] {
        if (!automationAllowed("layout")) { appendLog("BLOCKED: Auto-routing is locked in Manual-Only mode."); return; }
        runSessionCmd("layout_route", {{"library", cfg_.library}, {"cell", cfg_.topCell}, {"view", "layout"}}, "Auto-Route Nets");
    });
    connect(autoFlowBtn_, &QPushButton::clicked, this, [this] {
        if (!automationAllowed("layout")) { appendLog("BLOCKED: OpenROAD RTL->GDS is locked in Manual-Only mode."); return; }
        runSessionCmd("ui_stage", {{"stage", "implement"}}, "Open Implement Stage");
    });
    connect(bottomTabs_, &QTabWidget::currentChanged, this, [this](int) { emit stateChanged(); });

    rebuildLswTable();
    rebuildBlockTree();
    rebuildInspectorFromSelection();
    rebuildStageTable();
    rebuildRveTable();
    updateHudAndPolicy();
}

void ManualSocWorkbenchWidget::setPolicy(SocFlowPolicy policy) {
    cfg_.policy = policy;
    if (policyBox_) {
        QSignalBlocker b(policyBox_);
        policyBox_->setCurrentIndex(policy == SocFlowPolicy::ManualOnly ? 0 : 1);
    }
    if (policy == SocFlowPolicy::ManualOnly) {
        for (auto& s : cfg_.stages) s.manual = true;
    }
    rebuildStageTable();
    updateHudAndPolicy();
    emit stateChanged();
}

void ManualSocWorkbenchWidget::setStageManual(const QString& stageId, bool manual) {
    for (auto& s : cfg_.stages) {
        if (s.id == stageId && !s.verificationOnly) {
            s.manual = (cfg_.policy == SocFlowPolicy::ManualOnly) ? true : manual;
            break;
        }
    }
    rebuildStageTable();
    updateHudAndPolicy();
    emit stateChanged();
}

void ManualSocWorkbenchWidget::setLibrary(const QString& libraryName) {
    if (libraryName.trimmed().isEmpty()) return;
    cfg_.library = libraryName.trimmed();
    if (libEdit_ && libEdit_->text() != cfg_.library) {
        QSignalBlocker b(libEdit_);
        libEdit_->setText(cfg_.library);
    }
    refreshBlocks();
    emit stateChanged();
}

void ManualSocWorkbenchWidget::setTool(ManualCadTool tool) {
    activeTool_ = tool;
    toolSelectBtn_->setChecked(tool == ManualCadTool::SelectMove);
    toolWireBtn_->setChecked(tool == ManualCadTool::DrawWire);
    toolGuardBtn_->setChecked(tool == ManualCadTool::GuardRing);
    toolPinBtn_->setChecked(tool == ManualCadTool::PlacePin);
    toolRulerBtn_->setChecked(tool == ManualCadTool::Ruler);
    canvas_->update();
    emit stateChanged();
}

void ManualSocWorkbenchWidget::setActiveLayer(int layerIndex) {
    if (design_.layers.empty()) return;
    activeLayerIdx_ = std::clamp(layerIndex, 0, static_cast<int>(design_.layers.size()) - 1);
    if (lswTable_ && lswTable_->currentRow() != activeLayerIdx_) {
        QSignalBlocker b(lswTable_);
        lswTable_->selectRow(activeLayerIdx_);
    }
    canvas_->update();
    emit stateChanged();
}

bool ManualSocWorkbenchWidget::setActiveLayerByName(const QString& name) {
    for (size_t i = 0; i < design_.layers.size(); ++i) {
        if (design_.layers[i].name.compare(name, Qt::CaseInsensitive) == 0) {
            setActiveLayer(static_cast<int>(i));
            return true;
        }
    }
    return false;
}

bool ManualSocWorkbenchWidget::moveBlock(const QString& name, double xUm, double yUm, int rotDeg) {
    for (size_t i = 0; i < design_.blocks.size(); ++i) {
        if (design_.blocks[i].name == name) {
            design_.blocks[i].xUm = xUm;
            design_.blocks[i].yUm = yUm;
            if (rotDeg >= 0) design_.blocks[i].rotDeg = (rotDeg / 90 * 90) % 360;
            selectedBlockIdx_ = static_cast<int>(i);
            recomputeManualSocMetricsAndDrc(design_);
            rebuildBlockTree();
            rebuildInspectorFromSelection();
            rebuildRveTable();
            updateHudAndPolicy();
            canvas_->update();
            emit stateChanged();
            return true;
        }
    }
    return false;
}

bool ManualSocWorkbenchWidget::toggleGuardRing(const QString& name, bool on) {
    for (size_t i = 0; i < design_.blocks.size(); ++i) {
        if (design_.blocks[i].name == name) {
            design_.blocks[i].hasGuardRing = on;
            selectedBlockIdx_ = static_cast<int>(i);
            recomputeManualSocMetricsAndDrc(design_);
            rebuildInspectorFromSelection();
            rebuildRveTable();
            updateHudAndPolicy();
            canvas_->update();
            emit stateChanged();
            return true;
        }
    }
    return false;
}

void ManualSocWorkbenchWidget::addBlock(const QString& name, const QString& domain, double xUm, double yUm, double wUm, double hUm) {
    const QString dom = domain.isEmpty() ? QStringLiteral("Digital") : domain;
    const QString pwr = (dom == "Analog") ? QStringLiteral("AVDD") : (dom == "SRAM" ? QStringLiteral("VDD_SRAM") : QStringLiteral("VDD_CORE"));
    const QColor col = (dom == "Analog") ? QColor("#ea580c") : (dom == "SRAM" ? QColor("#10b981") : QColor("#0284c7"));
    design_.blocks.push_back({name, "Custom Hand Block", dom, pwr, xUm, yUm, wUm, hUm, 0, 15.0, dom == "Analog", col, true, true});
    selectedBlockIdx_ = static_cast<int>(design_.blocks.size()) - 1;
    recomputeManualSocMetricsAndDrc(design_);
    rebuildBlockTree();
    rebuildInspectorFromSelection();
    rebuildRveTable();
    updateHudAndPolicy();
    canvas_->update();
    emit stateChanged();
}

void ManualSocWorkbenchWidget::addWire(const QString& net, const QString& layerName, double widthUm, int busBits, bool shielded, const std::vector<QPointF>& pointsUm) {
    if (pointsUm.size() < 2) return;
    int gds = 30;
    for (const auto& l : design_.layers) {
        if (l.name.compare(layerName, Qt::CaseInsensitive) == 0) { gds = l.gdsLayer; break; }
    }
    ManualWireRoute w;
    w.net = net.isEmpty() ? QStringLiteral("net_hand_%1").arg(design_.wires.size() + 1) : net;
    w.layerName = layerName.isEmpty() ? QStringLiteral("M3") : layerName;
    w.gdsLayer = gds;
    w.widthUm = std::max(1.0, widthUm);
    w.busBits = std::clamp(busBits, 1, 8);
    w.shielded = shielded;
    w.pointsUm = pointsUm;
    design_.wires.push_back(w);
    recomputeManualSocMetricsAndDrc(design_);
    rebuildRveTable();
    updateHudAndPolicy();
    canvas_->update();
    emit stateChanged();
}

void ManualSocWorkbenchWidget::addPin(const QString& name, const QString& layerName, double xUm, double yUm) {
    int gds = 30;
    for (const auto& l : design_.layers) {
        if (l.name.compare(layerName, Qt::CaseInsensitive) == 0) { gds = l.gdsLayer; break; }
    }
    design_.pins.push_back({name, layerName.isEmpty() ? QStringLiteral("M3") : layerName, gds, {xUm, yUm}});
    canvas_->update();
    emit stateChanged();
}

void ManualSocWorkbenchWidget::setOverlays(bool ratsnest, bool powerMesh, bool clockTree, bool liveDrc, bool congestion) {
    ovRatsnest_->setChecked(ratsnest);
    ovPowerMesh_->setChecked(powerMesh);
    ovClockTree_->setChecked(clockTree);
    ovLiveDrc_->setChecked(liveDrc);
    ovCongestion_->setChecked(congestion);
    emit stateChanged();
}

bool ManualSocWorkbenchWidget::scaffoldStarterSoc(const QString& libraryName) {
    if (!libraryName.trimmed().isEmpty()) cfg_.library = libraryName.trimmed();
    if (libEdit_) { QSignalBlocker b(libEdit_); libEdit_->setText(cfg_.library); }
    if (!session_) return false;
    QString msg;
    const bool ok = scaffoldManualSocHierarchy(session_->workspace(), cfg_.library.toStdString(), {}, &msg);
    if (ok) {
        appendLog(msg);
        refreshBlocks();
        emit stateChanged();
    }
    return ok;
}

bool ManualSocWorkbenchWidget::commitToWorkspace(QString* summaryOut) {
    if (!session_) return false;
    int count = 0;
    QString msg;
    const bool ok = commitManualSocToWorkspace(session_->workspace(), cfg_.library.toStdString(),
                                               cfg_.topCell.toStdString(), design_, &count, &msg);
    if (summaryOut) *summaryOut = msg;
    if (ok) {
        refreshBlocks();
        emit stateChanged();
    }
    return ok;
}

void ManualSocWorkbenchWidget::refreshBlocks() {
    if (session_) {
        const auto wsBlocks = inspectWorkspaceSocBlocks(session_->workspace(), cfg_.library.toStdString());
        for (auto& b : design_.blocks) {
            for (const auto& wb : wsBlocks) {
                if (wb.cell == b.name) {
                    b.hasSchematic = wb.hasSchematic;
                    b.hasLayout = wb.hasLayout;
                }
            }
        }
    }
    rebuildBlockTree();
}

void ManualSocWorkbenchWidget::setTab(int tabIndex) {
    bottomTabs_->setCurrentIndex(std::clamp(tabIndex, 0, bottomTabs_->count() - 1));
}

bool ManualSocWorkbenchWidget::automationAllowed(const QString& stageId) const {
    return isStageAutomationAllowed(cfg_, stageId);
}

void ManualSocWorkbenchWidget::rebuildLswTable() {
    lswTable_->setRowCount(static_cast<int>(design_.layers.size()));
    for (size_t i = 0; i < design_.layers.size(); ++i) {
        const auto& l = design_.layers[i];
        auto* nameItem = new QTableWidgetItem(QString("%1 (%2)").arg(l.name).arg(l.gdsLayer));
        QPixmap sw(12, 12);
        sw.fill(l.color);
        nameItem->setIcon(QIcon(sw));
        lswTable_->setItem(static_cast<int>(i), 0, nameItem);
        lswTable_->setItem(static_cast<int>(i), 1, new QTableWidgetItem(l.prefDir));

        auto* vCb = new QCheckBox(lswTable_);
        vCb->setChecked(l.visible);
        connect(vCb, &QCheckBox::toggled, this, [this, i](bool on) {
            design_.layers[i].visible = on;
            canvas_->update();
        });
        lswTable_->setCellWidget(static_cast<int>(i), 2, vCb);

        auto* sCb = new QCheckBox(lswTable_);
        sCb->setChecked(l.selectable);
        connect(sCb, &QCheckBox::toggled, this, [this, i](bool on) { design_.layers[i].selectable = on; });
        lswTable_->setCellWidget(static_cast<int>(i), 3, sCb);
    }
    lswTable_->selectRow(activeLayerIdx_);
}

void ManualSocWorkbenchWidget::rebuildBlockTree() {
    QSignalBlocker blk(blockTree_);
    blockTree_->clear();
    for (const auto& b : design_.blocks) {
        const QRectF r = blockFootprint(b);
        auto* item = new QTreeWidgetItem({
            b.name, b.domain, QString("%1x%2").arg(r.width(), 0, 'f', 0).arg(r.height(), 0, 'f', 0)
        });
        QPixmap sw(10, 10);
        sw.fill(b.color);
        item->setIcon(0, QIcon(sw));
        blockTree_->addTopLevelItem(item);
    }
    if (selectedBlockIdx_ >= 0 && selectedBlockIdx_ < blockTree_->topLevelItemCount())
        blockTree_->setCurrentItem(blockTree_->topLevelItem(selectedBlockIdx_));
}

void ManualSocWorkbenchWidget::rebuildInspectorFromSelection() {
    if (selectedBlockIdx_ < 0 || selectedBlockIdx_ >= static_cast<int>(design_.blocks.size())) return;
    syncingInspector_ = true;
    const auto& b = design_.blocks[static_cast<size_t>(selectedBlockIdx_)];
    selBlockTitle_->setText(QString("<b>%1</b> (R%2, %3)").arg(b.name).arg(b.rotDeg).arg(b.domain));
    blkXSpin_->setValue(b.xUm);
    blkYSpin_->setValue(b.yUm);
    blkWSpin_->setValue(b.wUm);
    blkHSpin_->setValue(b.hUm);
    blkHaloSpin_->setValue(b.haloUm);
    const int dIdx = blkDomainBox_->findText(b.powerDomain);
    if (dIdx >= 0) blkDomainBox_->setCurrentIndex(dIdx);
    blkGuardCheck_->setChecked(b.hasGuardRing);
    syncingInspector_ = false;
}

void ManualSocWorkbenchWidget::rebuildStageTable() {
    stageTable_->setRowCount(static_cast<int>(cfg_.stages.size()));
    for (size_t i = 0; i < cfg_.stages.size(); ++i) {
        const auto& s = cfg_.stages[i];
        stageTable_->setItem(static_cast<int>(i), 0, new QTableWidgetItem(s.title));
        stageTable_->setItem(static_cast<int>(i), 1, new QTableWidgetItem(s.verificationOnly ? "Verification / Signoff" : "Design / Build"));
        if (s.verificationOnly) {
            stageTable_->setItem(static_cast<int>(i), 2, new QTableWidgetItem("Verification Only (Always Active)"));
        } else if (cfg_.policy == SocFlowPolicy::ManualOnly) {
            stageTable_->setItem(static_cast<int>(i), 2, new QTableWidgetItem("Manual By Hand (Auto Locked)"));
        } else {
            auto* cb = new QComboBox(stageTable_);
            cb->addItems({"Manual (By Hand)", "Automated (Tool / OpenROAD)"});
            cb->setCurrentIndex(s.manual ? 0 : 1);
            const QString sid = s.id;
            connect(cb, &QComboBox::currentIndexChanged, this, [this, sid](int idx) { setStageManual(sid, idx == 0); });
            stageTable_->setCellWidget(static_cast<int>(i), 2, cb);
        }
        stageTable_->setItem(static_cast<int>(i), 3, new QTableWidgetItem(s.toolHint));
    }
}

void ManualSocWorkbenchWidget::rebuildRveTable() {
    int unrouted = 0;
    for (const auto& r : design_.ratsnest) if (!r.routed) ++unrouted;
    rveTable_->setRowCount(static_cast<int>(design_.drcIssues.size()) + unrouted);
    int row = 0;
    for (const auto& h : design_.drcIssues) {
        rveTable_->setItem(row, 0, new QTableWidgetItem(h.rule));
        rveTable_->setItem(row, 1, new QTableWidgetItem(h.severity));
        rveTable_->setItem(row, 2, new QTableWidgetItem(h.target));
        rveTable_->setItem(row, 3, new QTableWidgetItem(h.message));
        ++row;
    }
    for (const auto& r : design_.ratsnest) {
        if (r.routed) continue;
        const double lUm = std::abs(r.p1Um.x() - r.p0Um.x()) + std::abs(r.p1Um.y() - r.p0Um.y());
        rveTable_->setItem(row, 0, new QTableWidgetItem("OPEN.NET"));
        rveTable_->setItem(row, 1, new QTableWidgetItem("RATSNEST"));
        rveTable_->setItem(row, 2, new QTableWidgetItem(r.net));
        rveTable_->setItem(row, 3, new QTableWidgetItem(
            QStringLiteral("Unrouted flight line: %1 -> %2 (Manhattan ~%3 um) — use Wire/Bus tool (W)")
                .arg(r.fromBlock, r.toBlock).arg(lUm, 0, 'f', 0)));
        ++row;
    }
}

void ManualSocWorkbenchWidget::updateHudAndPolicy() {
    const bool allowPlace = automationAllowed("floorplan");
    const bool allowRoute = automationAllowed("layout");
    autoPlaceBtn_->setEnabled(allowPlace);
    autoRouteBtn_->setEnabled(allowRoute);
    autoFlowBtn_->setEnabled(allowRoute);
    autoPlaceBtn_->setText(allowPlace ? "Auto-Place Blocks" : "Auto-Place (Locked — Manual Mode)");
    autoRouteBtn_->setText(allowRoute ? "Auto-Route Nets" : "Auto-Route (Locked — Manual Mode)");
    autoFlowBtn_->setText(allowRoute ? "OpenROAD RTL->GDS" : "OpenROAD PnR (Locked — Manual Mode)");

    if (cfg_.policy == SocFlowPolicy::ManualOnly) {
        policyBanner_->setText(
            "<span style='color:#38bdf8;'><b>MANUAL-ONLY FULL-CUSTOM MODE</b></span> — "
            "OpenROAD &amp; auto-PnR locked OFF. All verification &amp; signoff engines remain active.");
    } else {
        policyBanner_->setText(
            "<span style='color:#fbbf24;'><b>HYBRID PER-STAGE MODE</b></span> — "
            "Mix hand-crafted macros with selective automation; signoff gates remain Verification-Only.");
    }

    int errCount = 0;
    for (const auto& h : design_.drcIssues) if (h.severity == "ERROR") ++errCount;
    const QString drcCol = errCount == 0 ? "#4ade80" : "#ff5c7a";
    hudMetricsLabel_->setText(
        QString("<b>Die:</b> %1 x %2 mm  |  <b>Macro Util:</b> %3%<br>"
                "<b>HPWL:</b> %4 mm  |  <b>Routed:</b> %5 / %6 nets<br>"
                "<b>Live DRC:</b> <span style='color:%7;'><b>%8 errors / %9 total</b></span><br>"
                "<b>Est. IR Drop:</b> %10 mV  |  <b>Clk Skew:</b> %11 ps")
            .arg(design_.dieWidthUm / 1000.0, 0, 'f', 2).arg(design_.dieHeightUm / 1000.0, 0, 'f', 2)
            .arg(design_.macroUtilPct, 0, 'f', 1)
            .arg(design_.totalHpwlMm, 0, 'f', 2)
            .arg(design_.routedNets).arg(design_.ratsnest.size())
            .arg(drcCol).arg(errCount).arg(design_.drcIssues.size())
            .arg(design_.estIrDropMv, 0, 'f', 1).arg(design_.estClkSkewPs, 0, 'f', 1));
}

QString ManualSocWorkbenchWidget::selectedBlockName() const {
    if (selectedBlockIdx_ >= 0 && selectedBlockIdx_ < static_cast<int>(design_.blocks.size()))
        return design_.blocks[static_cast<size_t>(selectedBlockIdx_)].name;
    return cfg_.topCell;
}

void ManualSocWorkbenchWidget::runSessionCmd(const QString& cmd, const QJsonObject& args, const QString& label) {
    if (!session_) { appendLog(QStringLiteral("[%1] No live workspace attached.").arg(label)); return; }
    const cmd::Result r = session_->call(cmd, args);
    if (r.ok) {
        const QString val = QString::fromUtf8(QJsonDocument::fromVariant(r.value.toVariant()).toJson(QJsonDocument::Compact));
        appendLog(QStringLiteral("[PASS] %1 (%2): %3").arg(label, cmd, val.left(240)));
    } else {
        appendLog(QStringLiteral("[INFO] %1 (%2): %3").arg(label, cmd, r.error));
    }
}

void ManualSocWorkbenchWidget::appendLog(const QString& msg) {
    if (logBox_) logBox_->appendPlainText(msg);
}

QJsonObject ManualSocWorkbenchWidget::stateJson() const {
    QJsonArray stArr;
    for (const auto& s : cfg_.stages) {
        stArr.append(QJsonObject{
            {"id", s.id},
            {"manual", s.manual},
            {"verificationOnly", s.verificationOnly},
            {"automationAllowed", isStageAutomationAllowed(cfg_, s.id)}
        });
    }
    QJsonArray drcArr;
    for (const auto& d : design_.drcIssues) drcArr.append(d.rule);
    const char* toolIds[] = {"select", "wire", "guard_ring", "pin", "ruler"};
    const QString activeLayer = (activeLayerIdx_ >= 0 && activeLayerIdx_ < static_cast<int>(design_.layers.size()))
                                    ? design_.layers[static_cast<size_t>(activeLayerIdx_)].name
                                    : QStringLiteral("M1");
    return QJsonObject{
        {"policy", cfg_.policy == SocFlowPolicy::ManualOnly ? "manual_only" : "hybrid"},
        {"library", cfg_.library},
        {"topCell", cfg_.topCell},
        {"tool", toolIds[static_cast<int>(activeTool_)]},
        {"activeLayer", activeLayer},
        {"tab", bottomTabs_ ? bottomTabs_->currentIndex() : 0},
        {"blockCount", static_cast<int>(design_.blocks.size())},
        {"wireCount", static_cast<int>(design_.wires.size())},
        {"pinCount", static_cast<int>(design_.pins.size())},
        {"routedNets", design_.routedNets},
        {"totalNets", static_cast<int>(design_.ratsnest.size())},
        {"liveDrcCount", static_cast<int>(design_.drcIssues.size())},
        {"drcRules", drcArr},
        {"hpwlMm", design_.totalHpwlMm},
        {"macroUtilPct", design_.macroUtilPct},
        {"estIrDropMv", design_.estIrDropMv},
        {"estClkSkewPs", design_.estClkSkewPs},
        {"autoPlaceAllowed", automationAllowed("floorplan")},
        {"autoRouteAllowed", automationAllowed("layout")},
        {"stages", stArr}
    };
}

}  // namespace app

#include "manual_soc_workbench.moc"
