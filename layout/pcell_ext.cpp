#include "layout/pcell_ext.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace layout {
namespace {

oadb::LayoutShape makeRect(int layer, int dt, int64_t x0, int64_t y0, int64_t x1, int64_t y1) {
    oadb::LayoutShape s;
    s.layer = layer;
    s.datatype = dt;
    s.kind = "polygon";
    const int64_t lx = std::min(x0, x1), rx = std::max(x0, x1);
    const int64_t ly = std::min(y0, y1), ry = std::max(y0, y1);
    s.points = {{lx, ly}, {rx, ly}, {rx, ry}, {lx, ry}};
    return s;
}

}  // namespace

SpiralInductorResult spiralInductorCell(const SpiralInductorSpec& sp) {
    if (sp.turns < 1 || sp.innerRadiusDbu <= 0 || sp.traceWidthDbu <= 0 || sp.traceSpaceDbu <= 0)
        throw std::invalid_argument("spiralInductorCell: invalid dimensions");
    SpiralInductorResult res;
    const int64_t pitch = sp.traceWidthDbu + sp.traceSpaceDbu;
    const int64_t w = sp.traceWidthDbu;

    // Build square spiral outward from inner corner (-r, -r)
    int64_t x = -sp.innerRadiusDbu;
    int64_t y = -sp.innerRadiusDbu;
    const int64_t portInX = x, portInY = y;
    int64_t maxR = sp.innerRadiusDbu;
    for (int t = 0; t < sp.turns; ++t) {
        const int64_t span = 2 * sp.innerRadiusDbu + (2 * t) * pitch;
        const int64_t nextSpan = span + pitch;
        // East
        res.layout.shapes.push_back(makeRect(sp.topLayer, sp.datatype, x, y - w / 2, x + span, y + w / 2));
        x += span;
        // North
        res.layout.shapes.push_back(makeRect(sp.topLayer, sp.datatype, x - w / 2, y - w / 2, x + w / 2, y + span));
        y += span;
        // West
        res.layout.shapes.push_back(makeRect(sp.topLayer, sp.datatype, x - nextSpan, y - w / 2, x + w / 2, y + w / 2));
        x -= nextSpan;
        // South (leaves one pitch outward step for next turn)
        res.layout.shapes.push_back(makeRect(sp.topLayer, sp.datatype, x - w / 2, y - nextSpan, x + w / 2, y + w / 2));
        y -= nextSpan;
        maxR = std::max({maxR, std::abs(x), std::abs(y)});
    }
    // Underpass bridge from inner tap to outer west edge
    const int64_t outerExitX = -maxR - 2 * pitch;
    res.layout.shapes.push_back(makeRect(sp.viaLayer, sp.datatype, portInX - w / 4, portInY - w / 4, portInX + w / 4, portInY + w / 4));
    res.layout.shapes.push_back(makeRect(sp.underpassLayer, sp.datatype, outerExitX, portInY - w / 2, portInX + w / 2, portInY + w / 2));

    res.layout.terminals["PORT1"].push_back({sp.topLayer, {x - w / 2, y - w / 2, x + w / 2, y + w / 2}});
    res.layout.terminals["PORT2"].push_back({sp.underpassLayer, {outerExitX, portInY - w / 2, outerExitX + w, portInY + w / 2}});

    // Modified Wheeler formula for square planar spiral (K1 = 2.34, K2 = 2.75)
    const double dIn = 2.0 * static_cast<double>(sp.innerRadiusDbu) * 1e-9;
    const double dOut = 2.0 * static_cast<double>(maxR) * 1e-9;
    const double dAvg = 0.5 * (dIn + dOut);
    const double rho = (dOut - dIn) / std::max(1e-12, dOut + dIn);
    constexpr double kMu0 = 4.0 * M_PI * 1e-7;
    const double lHenry = 2.34 * kMu0 * (sp.turns * sp.turns * dAvg) / (1.0 + 2.75 * rho);
    res.estInductanceNh = lHenry * 1e9;
    res.outerWidthUm = dOut * 1e6;
    return res;
}

MomCapResult momFringeCapCell(const MomCapSpec& sp) {
    if (sp.fingers < 2 || sp.fingerLenDbu <= 0 || sp.fingerWidthDbu <= 0 || sp.fingerSpaceDbu <= 0)
        throw std::invalid_argument("momFringeCapCell: invalid dimensions");
    MomCapResult res;
    const int64_t pitch = sp.fingerWidthDbu + sp.fingerSpaceDbu;
    const int64_t totalW = sp.fingers * sp.fingerWidthDbu + (sp.fingers - 1) * sp.fingerSpaceDbu;
    const int64_t gap = sp.fingerSpaceDbu;
    const int64_t busTopY0 = sp.fingerLenDbu + gap;
    const int64_t busBotY1 = -gap;

    // Bottom bus = PLUS, Top bus = MINUS
    res.layout.shapes.push_back(makeRect(sp.metalLayer, sp.datatype, 0, busBotY1 - sp.busWidthDbu, totalW, busBotY1));
    res.layout.shapes.push_back(makeRect(sp.metalLayer, sp.datatype, 0, busTopY0, totalW, busTopY0 + sp.busWidthDbu));

    for (int i = 0; i < sp.fingers; ++i) {
        const int64_t x0 = i * pitch;
        if ((i & 1) == 0) {
            res.layout.shapes.push_back(makeRect(sp.metalLayer, sp.datatype, x0, busBotY1, x0 + sp.fingerWidthDbu, sp.fingerLenDbu));
        } else {
            res.layout.shapes.push_back(makeRect(sp.metalLayer, sp.datatype, x0, 0, x0 + sp.fingerWidthDbu, busTopY0));
        }
    }
    res.layout.terminals["PLUS"].push_back({sp.metalLayer, {0, busBotY1 - sp.busWidthDbu, totalW, busBotY1}});
    res.layout.terminals["MINUS"].push_back({sp.metalLayer, {0, busTopY0, totalW, busTopY0 + sp.busWidthDbu}});

    // First-order parallel-sidewall fringe capacitance (SiO2 eps_r=3.9, assumed thickness 0.4 um)
    const double eps = 3.9 * 8.854187817e-12;
    const double cPerGap = eps * (0.4e-6 * static_cast<double>(sp.fingerLenDbu) * 1e-9) /
                           (static_cast<double>(sp.fingerSpaceDbu) * 1e-9);
    res.estCapFf = (sp.fingers - 1) * cPerGap * 1e15;
    return res;
}

Generated dogboneMosCell(const DogboneMosSpec& sp) {
    if (sp.channelWidthDbu <= 0 || sp.gateLengthDbu <= 0 || sp.contactSizeDbu <= 0)
        throw std::invalid_argument("dogboneMosCell: invalid dimensions");
    Generated g;
    const int64_t padW = sp.contactSizeDbu + 2 * sp.enclosureDbu;
    const int64_t sPadX0 = 0;
    const int64_t sPadX1 = padW;
    const int64_t gateX0 = sPadX1 + sp.sToGateSpaceDbu;
    const int64_t gateX1 = gateX0 + sp.gateLengthDbu;
    const int64_t dPadX0 = gateX1 + sp.sToGateSpaceDbu;
    const int64_t dPadX1 = dPadX0 + padW;

    const int64_t cy = padW / 2;
    const int64_t chY0 = cy - sp.channelWidthDbu / 2;
    const int64_t chY1 = chY0 + sp.channelWidthDbu;

    // Dogbone landing pads (wide active for contact) + narrow channel active bridge
    g.shapes.push_back(makeRect(sp.activeLayer, sp.datatype, sPadX0, 0, sPadX1, padW));
    g.shapes.push_back(makeRect(sp.activeLayer, sp.datatype, sPadX1, chY0, dPadX0, chY1));
    g.shapes.push_back(makeRect(sp.activeLayer, sp.datatype, dPadX0, 0, dPadX1, padW));

    // Gate poly running cleanly across the narrow channel
    g.shapes.push_back(makeRect(sp.polyLayer, sp.datatype, gateX0, chY0 - sp.gatePolyExtDbu, gateX1, chY1 + sp.gatePolyExtDbu));

    // Centered contacts & Metal1 terminals in each dogbone pad
    const int64_t enc = sp.enclosureDbu;
    g.shapes.push_back(makeRect(sp.contactLayer, sp.datatype, sPadX0 + enc, enc, sPadX1 - enc, padW - enc));
    g.shapes.push_back(makeRect(sp.contactLayer, sp.datatype, dPadX0 + enc, enc, dPadX1 - enc, padW - enc));
    g.shapes.push_back(makeRect(sp.metal1Layer, sp.datatype, sPadX0, 0, sPadX1, padW));
    g.shapes.push_back(makeRect(sp.metal1Layer, sp.datatype, dPadX0, 0, dPadX1, padW));

    g.terminals["S"].push_back({sp.metal1Layer, {sPadX0, 0, sPadX1, padW}});
    g.terminals["D"].push_back({sp.metal1Layer, {dPadX0, 0, dPadX1, padW}});
    g.terminals["G"].push_back({sp.polyLayer, {gateX0, chY0 - sp.gatePolyExtDbu, gateX1, chY1 + sp.gatePolyExtDbu}});
    return g;
}

}  // namespace layout
