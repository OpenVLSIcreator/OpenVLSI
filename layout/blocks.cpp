#include "layout/blocks.h"

#include "layout/flatten.h"
#include "layout/pcell_ext.h"
#include "layout/stack.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <set>

namespace layout {

static QString defaultMetalColor(int metalIndex, bool isVia) {
    if (isVia) return "#f5d76e";
    static const std::array<const char*, 7> kCols = {
        "#5b9bd5", "#e07a5f", "#52b788", "#c77dff", "#f4a261", "#4cc9f0", "#f72585"
    };
    if (metalIndex < 0) return "#8f7ae6";
    return QString(kCols[static_cast<size_t>(metalIndex) % kCols.size()]);
}

std::vector<Box3D> buildPreset3DLayout(int presetIndex) {
    std::vector<Box3D> out;
    if (presetIndex == 1) {
        // Planar spiral inductor (uses real spiralInductorCell PCell!)
        SpiralInductorSpec sp;
        sp.turns = 3;
        sp.innerRadiusDbu = 12000;
        sp.traceWidthDbu = 2500;
        sp.traceSpaceDbu = 2000;
        const auto ind = spiralInductorCell(sp);
        for (size_t i = 0; i < ind.layout.shapes.size(); ++i) {
            const auto& sh = ind.layout.shapes[i];
            if (sh.points.size() < 4) continue;
            int64_t x0 = sh.points[0].x, x1 = x0, y0 = sh.points[0].y, y1 = y0;
            for (const auto& pt : sh.points) {
                x0 = std::min(x0, pt.x); x1 = std::max(x1, pt.x);
                y0 = std::min(y0, pt.y); y1 = std::max(y1, pt.y);
            }
            const bool isTop = (sh.layer == sp.topLayer);
            const bool isUnder = (sh.layer == sp.underpassLayer);
            const double z0 = isTop ? 4.2 : (isUnder ? 2.6 : 3.4);
            const double z1 = isTop ? 5.6 : (isUnder ? 3.4 : 4.2);
            const int mIdx = isTop ? 4 : (isUnder ? 2 : 3);
            out.push_back({QString("IND_%1").arg(i), isTop ? "TopMetal" : (isUnder ? "Underpass" : "Via"),
                           mIdx, !isTop && !isUnder,
                           x0 * 1e-3, y0 * 1e-3, x1 * 1e-3, y1 * 1e-3, z0, z1, isTop ? 0.015 : 0.05,
                           defaultMetalColor(mIdx, !isTop && !isUnder)});
        }
        return out;
    }
    if (presetIndex == 2) {
        // Interdigitated MOM fringe capacitor (uses real momFringeCapCell PCell!)
        MomCapSpec mc;
        mc.fingers = 8;
        mc.fingerWidthDbu = 400;
        mc.fingerSpaceDbu = 400;
        mc.fingerLenDbu = 8000;
        const auto cap = momFringeCapCell(mc);
        for (size_t i = 0; i < cap.layout.shapes.size(); ++i) {
            const auto& sh = cap.layout.shapes[i];
            if (sh.points.size() < 4) continue;
            int64_t x0 = sh.points[0].x, x1 = x0, y0 = sh.points[0].y, y1 = y0;
            for (const auto& pt : sh.points) {
                x0 = std::min(x0, pt.x); x1 = std::max(x1, pt.x);
                y0 = std::min(y0, pt.y); y1 = std::max(y1, pt.y);
            }
            const int netParity = static_cast<int>(i % 2);
            out.push_back({QString("MOM_%1").arg(i), netParity ? "M3_N" : "M3_P", 2, false,
                           x0 * 1e-3, y0 * 1e-3, x1 * 1e-3, y1 * 1e-3, 2.2, 3.0, 0.06,
                           netParity ? "#e07a5f" : "#4cc9f0"});
        }
        return out;
    }
    if (presetIndex == 3) {
        // Coupled Differential Microstrip Pair over Ground Shield (Signal Integrity / EM)
        out.push_back({"Shield_M1", "M1", 0, false, 0.0, 0.0, 12.0, 14.0, 0.8, 1.15, 0.09, "#5b9bd5"});
        out.push_back({"Diff_P", "M4", 3, false, 3.2, 0.0, 4.8, 14.0, 3.4, 4.25, 0.03, "#4cc9f0"});
        out.push_back({"Diff_N", "M4", 3, false, 6.2, 0.0, 7.8, 14.0, 3.4, 4.25, 0.03, "#ff7b6b"});
        out.push_back({"Guard_L", "M4", 3, false, 0.8, 0.0, 1.8, 14.0, 3.4, 4.25, 0.03, "#52b788"});
        out.push_back({"Guard_R", "M4", 3, false, 9.2, 0.0, 10.2, 14.0, 3.4, 4.25, 0.03, "#52b788"});
        return out;
    }

    // Default Preset 0: Multi-layer M1-M3 Crossing Interconnect Bus + Vias (SKY130/SG13G2-like Z-stack)
    out.push_back({"M1_GND",  "M1", 0, false, 0.0, 0.0, 10.0, 1.2, 0.90, 1.26, 0.12, defaultMetalColor(0, false)});
    out.push_back({"M1_SIGA", "M1", 0, false, 0.0, 2.2, 10.0, 3.4, 0.90, 1.26, 0.12, defaultMetalColor(0, false)});
    out.push_back({"M1_VDD",  "M1", 0, false, 0.0, 4.6, 10.0, 5.8, 0.90, 1.26, 0.12, defaultMetalColor(0, false)});
    out.push_back({"VIA1_A",  "V1", 0, true,  4.4, 2.5, 5.0,  3.1, 1.26, 1.95, 2.50, defaultMetalColor(0, true)});
    out.push_back({"M2_CLK",  "M2", 1, false, 1.6, 0.0, 2.8,  6.2, 1.95, 2.35, 0.09, defaultMetalColor(1, false)});
    out.push_back({"M2_SIGA", "M2", 1, false, 4.1, 0.0, 5.3,  6.2, 1.95, 2.35, 0.09, defaultMetalColor(1, false)});
    out.push_back({"M2_BUS",  "M2", 1, false, 6.8, 0.0, 8.0,  6.2, 1.95, 2.35, 0.09, defaultMetalColor(1, false)});
    out.push_back({"VIA2_A",  "V2", 1, true,  4.4, 4.8, 5.0,  5.4, 2.35, 3.05, 1.80, defaultMetalColor(1, true)});
    out.push_back({"M3_PWR",  "M3", 2, false, 0.0, 4.2, 10.0, 6.0, 3.05, 3.90, 0.04, defaultMetalColor(2, false)});
    return out;
}

// A shape's triangles as upright rectangles, so that an L stays an L: cut at each corner's height, what the triangles cover between two of them
// ponytail: a slanted side becomes a stair of its own corners; the page draws the outline itself (web/studio/solid.js)
static std::vector<std::array<float, 4>> slabsOf(const float* tri, size_t count) {
    std::set<float> ys;
    for (size_t k = 0; k < count; ++k) ys.insert(tri[2 * k + 1]);
    std::vector<std::array<float, 4>> out;
    for (auto lo = ys.begin(), hi = lo == ys.end() ? lo : std::next(lo); hi != ys.end(); lo = hi, ++hi) {
        const float mid = 0.5f * (*lo + *hi);
        std::vector<std::pair<float, float>> runs;
        for (size_t t = 0; t + 2 < count; t += 3) {
            float a = INFINITY, b = -INFINITY;
            for (int e = 0; e < 3; ++e) {
                const float *p = tri + 2 * (t + e), *q = tri + 2 * (t + (e + 1) % 3);
                if ((p[1] > mid) == (q[1] > mid)) continue;
                const float x = p[0] + (mid - p[1]) * (q[0] - p[0]) / (q[1] - p[1]);
                a = std::min(a, x), b = std::max(b, x);
            }
            if (a < b) runs.push_back({a, b});
        }
        std::sort(runs.begin(), runs.end());
        for (size_t k = 0; k < runs.size();) {
            auto [a, b] = runs[k];
            for (++k; k < runs.size() && runs[k].first <= b + 0.5f; ++k) b = std::max(b, runs[k].second);
            const auto above = std::find_if(out.begin(), out.end(), [&, a = a, b = b](const auto& r) { return r[3] == *lo && std::abs(r[0] - a) < 0.5f && std::abs(r[2] - b) < 0.5f; });
            if (above != out.end()) (*above)[3] = *hi;
            else out.push_back({a, *lo, b, *hi});
        }
    }
    return out;
}

std::vector<Box3D> extrudeCellView3D(oadb::Workspace& ws,
                                     const std::string& lib,
                                     const std::string& cell,
                                     const std::string& view,
                                     const Tech* tech) {
    std::vector<Box3D> out;
    Hierarchy hier(ws, lib, cell, view);
    const Flat flat = hier.flatten();
    const double umPerDbu = tech ? (tech->metersPerDbu * 1e6) : (hier.metersPerDbu() * 1e6);

    // Map layerKey -> (z0, z1, metalIndex, isVia, ohms, name, color)
    struct LayerZ { double z0, z1; int mIdx; bool isVia; double ohms; QString name, col; };
    std::map<LayerKey, LayerZ> zmap;
    if (tech)
        for (const auto& [key, l] : stackOf(*tech)) {
            const bool cut = l.kind == Level::kCut;
            double ohms = cut ? 2.0 : 0.08;
            if (!cut && l.metal >= 0 && tech->metals[(size_t)l.metal].ohms > 0) ohms = tech->metals[(size_t)l.metal].ohms;
            if (cut) for (const auto& v : tech->vias) if (v.cutLayer == key && v.ohms > 0) ohms = v.ohms;
            QString col = defaultMetalColor(std::max(0, l.metal), cut);
            if (l.kind == Level::kSilicon || l.kind == Level::kGate)
                for (const auto& x : tech->layers) if (x.layer == key.first && x.datatype == key.second && !x.color.empty()) col = QString::fromStdString(x.color);
            zmap[key] = {l.z0, l.z1, std::max(0, l.metal), cut, ohms, QString::fromStdString(l.name), col};
        }

    int autoLayerOrd = 0;
    std::map<LayerKey, LayerZ> resolved;
    for (const auto& fl : flat.layers) {
        const auto it = zmap.find(fl.key);
        if (it != zmap.end()) resolved[fl.key] = it->second;
        else if (!tech) {  // (with a process, a layer that is not in its stack has no thickness: an implant, a marker, a text)
            QString lname = QString("L%1/%2").arg(fl.key.first).arg(fl.key.second);
            if (tech) {
                for (const auto& lyr : tech->layers) {
                    if ((lyr.layer == fl.key.first && lyr.datatype == fl.key.second) || lyr.layer == fl.key.first) {
                        lname = QString::fromStdString(lyr.name);
                        break;
                    }
                }
            }
            const double z0 = 0.5 + autoLayerOrd * 0.65;
            resolved[fl.key] = {z0, z0 + 0.35, autoLayerOrd, false, 0.08,
                                lname,
                                defaultMetalColor(autoLayerOrd, false)};
            ++autoLayerOrd;
        }
    }
    for (size_t si = 0; si < flat.shapes.size() && out.size() < 4000; ++si) {
        const auto& sh = flat.shapes[si];
        if (sh.layer >= flat.layers.size()) continue;
        const auto is = resolved.find(flat.layers[sh.layer].key);
        if (is == resolved.end()) continue;
        const LayerZ& lz = is->second;
        int part = 0;
        for (const auto& [ax, ay, bx, by] : slabsOf(flat.layers[sh.layer].tri.data() + 2 * size_t(sh.tri), sh.triCount)) {
            const double x0 = (flat.originX + ax) * umPerDbu, y0 = (flat.originY + ay) * umPerDbu, x1 = (flat.originX + bx) * umPerDbu, y1 = (flat.originY + by) * umPerDbu;
            if (x1 <= x0 || y1 <= y0) continue;
            out.push_back({QString("%1_%2").arg(lz.name).arg(si) + (part ? "." + QString::number(part) : QString()), lz.name, lz.mIdx, lz.isVia, x0, y0, x1, y1, lz.z0, lz.z1, lz.ohms, lz.col});
            ++part;
        }
    }
    return out;
}

CutSliceResult sliceAndSolveCrossSection(const std::vector<Box3D>& boxes,
                                         double cutFrac01,
                                         bool cutAlongX,
                                         double epsR,
                                         int excitedBar) {
    CutSliceResult res;
    res.cutAlongX = cutAlongX;
    if (boxes.empty()) {
        res.error = "No 3D shapes loaded";
        return res;
    }
    double lo = cutAlongX ? boxes[0].y0 : boxes[0].x0;
    double hi = cutAlongX ? boxes[0].y1 : boxes[0].x1;
    for (const auto& b : boxes) {
        lo = std::min(lo, cutAlongX ? b.y0 : b.x0);
        hi = std::max(hi, cutAlongX ? b.y1 : b.x1);
    }
    res.cutCoordUm = lo + std::clamp(cutFrac01, 0.0, 1.0) * (hi - lo);

    for (const auto& b : boxes) {
        if (b.isVia || b.z0 <= 0.0 || b.z1 <= b.z0) continue;
        const double a0 = cutAlongX ? b.y0 : b.x0;
        const double a1 = cutAlongX ? b.y1 : b.x1;
        if (res.cutCoordUm < a0 || res.cutCoordUm > a1) continue;
        const double left = cutAlongX ? b.x0 : b.y0;
        const double right = cutAlongX ? b.x1 : b.y1;
        if (right <= left) continue;
        // Skip overlapping bar duplicates to keep MoM nonsingular
        bool overlaps = false;
        for (const auto& ex : res.bars) {
            if (!(right <= ex.left + 1e-4 || left >= ex.right - 1e-4 || b.z1 <= ex.bottom + 1e-4 || b.z0 >= ex.top - 1e-4)) {
                overlaps = true;
                break;
            }
        }
        if (overlaps) continue;
        if (res.bars.size() >= 12) {  // ponytail: dense matrix; twelve solve in under 5 ms
            ++res.more;
            continue;
        }
        res.bars.push_back({left, right, b.z0, b.z1});
        res.barLabels.push_back(b.label);
        res.barSheetOhm.push_back(b.sheetOhm);
        res.barColors.push_back(b.color);
    }
    if (res.bars.empty()) {
        res.error = "Cut plane intersects 0 metal conductors; move A-A' slider";
        return res;
    }
    try {
        res.field = solveCrossSectionField(res.bars, epsR, excitedBar, 48, 32);
    } catch (const std::exception& e) {
        res.error = QString::fromUtf8(e.what());
    }
    return res;
}

std::vector<Box3D> packageBlocks(int mode) {
    std::vector<Box3D> parts;
    // Package substrate + solder balls
    parts.push_back({"Package Substrate", "PkgSub", 0, false, -9, -7, 9, 7, 0.0, 1.0, 0.0, "#2d6a4f"});
    for (double bx : {-6.5, -3.5, 0.0, 3.5, 6.5})
        parts.push_back({"C4 Bump", "C4", 1, true, bx - 0.4, -4.0, bx + 0.4, -3.2, 1.0, 1.5, 0.0, "#d9e2ec"});

    if (mode == 0) {
        // Flip-Chip BGA
        parts.push_back({"Logic SoC Die", "Die", 2, false, -5.5, -4.5, 5.5, 4.5, 1.6, 2.8, 0.0, "#5b9bd5"});
        parts.push_back({"Heat Spreader", "IHS", 3, false, -8.0, -6.0, 8.0, 6.0, 3.0, 3.8, 0.0, "#8d99ae"});
    } else if (mode == 1) {
        // 2.5D Silicon Interposer + Logic SoC + 2x 4-Hi HBM Stacks + TSVs
        parts.push_back({"Silicon Interposer (RDL)", "Interposer", 2, false, -8.0, -6.0, 8.0, 6.0, 1.5, 2.2, 0.0, "#457b9d"});
        parts.push_back({"Logic SoC Die", "SoC", 3, false, -3.2, -4.0, 3.2, 4.0, 2.4, 3.5, 0.0, "#4cc9f0"});
        for (int side : {-1, 1}) {
            const double hx0 = side < 0 ? -7.4 : 4.0;
            const double hx1 = side < 0 ? -4.0 : 7.4;
            parts.push_back({"HBM Base Die", "HBM_Base", 3, false, hx0, -3.6, hx1, 3.6, 2.3, 2.7, 0.0, "#e07a5f"});
            for (int hi = 0; hi < 4; ++hi) {
                const double z = 2.8 + hi * 0.55;
                parts.push_back({"HBM DRAM Die", "HBM", 4 + hi, false, hx0, -3.4, hx1, 3.4, z, z + 0.42, 0.0, "#f4a261"});
            }
            // Copper TSV pillars
            for (double ty : {-2.0, 0.0, 2.0})
                parts.push_back({"TSV Copper", "TSV", 4, true, (hx0 + hx1) * 0.5 - 0.18, ty - 0.18,
                                 (hx0 + hx1) * 0.5 + 0.18, ty + 0.18, 1.5, 4.8, 0.0, "#f5d76e"});
        }
    } else if (mode == 2) {
        // 3D HBM 8-Hi TSV Stack
        parts.push_back({"HBM Base Logic Die", "Base", 2, false, -4.5, -4.5, 4.5, 4.5, 1.5, 2.1, 0.0, "#e07a5f"});
        for (int hi = 0; hi < 6; ++hi) {
            const double z = 2.2 + hi * 0.52;
            parts.push_back({"DRAM Tier", "DRAM", 3 + hi, false, -4.2, -4.2, 4.2, 4.2, z, z + 0.38, 0.0, "#f4a261"});
        }
        for (double tx : {-2.4, 0.0, 2.4})
            parts.push_back({"Cu TSV", "TSV", 5, true, tx - 0.22, -0.22, tx + 0.22, 0.22, 1.5, 5.2, 0.0, "#f5d76e"});
    } else {
        // 3D Face-to-Face Cu-Cu Hybrid Bonding (Bottom Compute + Top SRAM/Cache Die)
        parts.push_back({"Bottom Logic Die (CPU/NPU)", "Die0", 2, false, -5.5, -4.5, 5.5, 4.5, 1.5, 2.7, 0.0, "#5b9bd5"});
        for (double bx = -4.0; bx <= 4.0; bx += 1.6)
            parts.push_back({"Cu-Cu Hybrid Bond Pad", "Bond", 3, true, bx - 0.25, -0.25, bx + 0.25, 0.25, 2.75, 3.05, 0.0, "#ffbe0b"});
        parts.push_back({"Top 3D V-Cache / SRAM Die", "Die1", 4, false, -5.0, -4.0, 5.0, 4.0, 3.1, 4.2, 0.0, "#c77dff"});
    }
    return parts;
}

}  // namespace layout
