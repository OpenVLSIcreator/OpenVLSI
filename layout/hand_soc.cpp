#include "layout/hand_soc.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <set>

namespace layout {

QRectF blockFootprint(const ManualMacroBlock& b) {
    const bool swapped = (b.rotDeg % 180) != 0;
    return QRectF(b.xUm, b.yUm, swapped ? b.hUm : b.wUm, swapped ? b.wUm : b.hUm);
}

namespace {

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
        {"NWELL",  31, 0, "WELL", 1.20, 2.40, "#386641", true,  true},
        {"DIFF",    1, 0, "WELL", 0.30, 0.60, "#2a9d8f", true,  true},
        {"POLY",    5, 0, "V",    0.13, 0.32, "#e63946", true,  true},
        {"M1",      8, 0, "H",    0.16, 0.36, "#3b82f6", true,  true},
        {"V1",     19, 0, "VIA",  0.19, 0.42, "#93c5fd", true,  true},
        {"M2",     10, 0, "V",    0.20, 0.42, "#f97316", true,  true},
        {"V2",     29, 0, "VIA",  0.19, 0.42, "#fdba74", true,  true},
        {"M3",     30, 0, "H",    0.20, 0.42, "#06b6d4", true,  true},
        {"V3",     49, 0, "VIA",  0.19, 0.42, "#67e8f9", true,  true},
        {"M4",     50, 0, "V",    0.28, 0.56, "#a855f7", true,  true},
        {"V4",     66, 0, "VIA",  0.28, 0.56, "#d8b4fe", true,  true},
        {"M5",     67, 0, "H",    0.40, 0.84, "#eab308", true,  true},
        {"TM1",   126, 0, "PG",   2.00, 4.00, "#f59e0b", true,  true},
        {"GUARD",  14, 0, "WELL", 2.00, 4.00, "#10b981", true,  true},
        {"PAD",   134, 0, "PG",  24.00,48.00, "#ec4899", true,  true}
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
        {"cpu_cluster",    "Quad-Core RV32I/P-Core",  "Digital", "VDD_CORE", 130, 640, 380, 390, 0, 15, false, "#2563eb", true, true},
        {"npu_systolic",   "INT8 Systolic AI Engine", "Digital", "VDD_CORE", 560, 640, 410, 390, 0, 15, false, "#7c3aed", true, true},
        {"gpu_tile",       "Tiled Shader Rasterizer", "Digital", "VDD_CORE", 1020, 640, 420, 390, 0, 15, false, "#0891b2", true, true},
        {"sram_bank0",     "Unified L2/SLC Bank 0",   "SRAM",    "VDD_SRAM", 130, 150, 380, 410, 0, 20, false, "#059669", true, true},
        {"sram_bank1",     "Unified L2/SLC Bank 1",   "SRAM",    "VDD_SRAM", 560, 150, 410, 410, 0, 20, false, "#10b981", true, true},
        {"pll_analog",     "Type-II Charge-Pump PLL", "Analog",  "AVDD",     1030, 370, 200, 190, 0, 25, true,  "#d97706", true, true},
        {"sar_adc",        "12-bit SAR ADC + CDAC",   "Analog",  "AVDD",     1260, 370, 180, 190, 0, 25, true,  "#ea580c", true, true},
        {"audio_video",    "I2S FIR + H.264 DCT",     "Digital", "VDD_CORE", 1030, 150, 410, 170, 0, 15, false, "#db2777", true, true}
    };

    // Starter hand-routed backbone wires (NoC AXI bus + PLL clk trunk)
    ds.wires = {
        {"axi_cpu_sram0", "M3", 30, 6.0, 4, false, {{320, 640}, {320, 560}}, {{320, 600}}},
        {"axi_npu_sram1", "M4", 50, 6.0, 4, false, {{765, 640}, {765, 560}}, {{765, 600}}},
        {"clk_pll_npu",   "M5", 67, 5.0, 1, true,  {{1030, 465}, {995, 465}, {995, 605}, {700, 605}, {700, 640}}, {{995, 465}, {995, 605}}}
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

    double hpwlUm = 0.0;
    ds.routedNets = 0;
    for (const auto& lk : links) {
        const auto* b0 = findBlk(QString::fromLatin1(lk[1]));
        const auto* b1 = findBlk(QString::fromLatin1(lk[2]));
        if (!b0 || !b1) continue;
        const QPointF p0 = blockCenter(*b0), p1 = blockCenter(*b1);
        const QString netName = QString::fromLatin1(lk[0]);
        // Joined by a wire that ends at both, wherever they lie now; ponytail: one wire from end to end, not several that meet
        const QRectF r0 = blockFootprint(*b0).adjusted(-20, -20, 20, 20), r1 = blockFootprint(*b1).adjusted(-20, -20, 20, 20);
        const bool isRouted = std::any_of(ds.wires.begin(), ds.wires.end(), [&](const ManualWireRoute& w) {
            if (w.pointsUm.size() < 2) return false;
            const QPointF a = w.pointsUm.front(), b = w.pointsUm.back();
            return (r0.contains(a) && r1.contains(b)) || (r0.contains(b) && r1.contains(a));
        });
        if (isRouted) ++ds.routedNets;
        hpwlUm += std::abs(p1.x() - p0.x()) + std::abs(p1.y() - p0.y());
        ds.ratsnest.push_back({netName, b0->name, b1->name, p0, p1, isRouted});
    }
    ds.totalHpwlMm = hpwlUm / 1000.0;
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
        *summaryOut = QStringLiteral("Scaffolded manual SoC library '%1' (%2 blocks, %3 new views), ready to be drawn by hand and checked.")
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
                                         {rectPoly(blockLayer, 0.0, 0.0, b.wUm, b.hUm),
                                          labelShape(blockLayer, b.wUm * 0.5, b.hUm * 0.5, b.name)},
                                         {});
                });
            }
        }
        if (masterCell != topCell && oadb::validName(masterCell)) {
            oadb::LayoutInstance inst;
            inst.lib = (masterLib == libraryName) ? "" : masterLib;
            inst.cell = masterCell;
            inst.view = "layout";
            // Turned about its origin, its corner is elsewhere: put where the block's lower left is then
            const int turn = ((b.rotDeg % 360) + 360) % 360;
            inst.at = {toNm(turn == 90 || turn == 180 ? r.right() : r.left()), toNm(turn == 180 || turn == 270 ? r.bottom() : r.top())};
            inst.angle = turn;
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

}  // namespace layout
