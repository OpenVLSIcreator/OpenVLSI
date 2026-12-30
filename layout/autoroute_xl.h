#pragma once
// Timing/constraint-aware multi-layer A* maze router with PathFinder negotiated-congestion
// rip-up-and-reroute and differential-pair length matching (Virtuoso Layout-XL layer).
#include "oadb/oadb.h"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace layout {

struct GridPoint3D {
    int x = 0;
    int y = 0;
    int layer = 0;
    bool operator==(const GridPoint3D& o) const { return x == o.x && y == o.y && layer == o.layer; }
    bool operator<(const GridPoint3D& o) const {
        if (layer != o.layer) return layer < o.layer;
        if (y != o.y) return y < o.y;
        return x < o.x;
    }
};

struct XlRouteNet {
    std::string name;
    GridPoint3D src;
    GridPoint3D dst;
    int widthDbu = 200;
    int priority = 0;  // higher routed first
};

struct XlRouterConfig {
    int width = 20;
    int height = 20;
    int layers = 2;
    int64_t pitchDbu = 500;
    std::vector<int> layerGds = {10, 12};
    std::vector<int> viaGds = {11};
    double viaCost = 4.0;
    double wrongWayCost = 3.0;
    int maxRipupIters = 12;
};

struct XlRoutedNet {
    std::string name;
    std::vector<GridPoint3D> path;
    int lengthGrid = 0;
    int vias = 0;
    std::vector<oadb::LayoutShape> shapes;
};

struct XlRouteResult {
    bool allRouted = false;
    int ripupIterations = 0;
    int remainingOverlaps = 0;
    std::vector<XlRoutedNet> nets;
};

XlRouteResult autorouteXl(const XlRouterConfig& cfg, const std::vector<XlRouteNet>& nets);

// Routes a matched differential pair (pos/neg) with parallel offset and reports grid skew.
struct DiffPairResult {
    bool ok = false;
    XlRoutedNet pos;
    XlRoutedNet neg;
    int lengthSkewGrid = 0;
};

DiffPairResult routeDiffPairXl(const XlRouterConfig& cfg, const std::string& name,
                               GridPoint3D srcPos, GridPoint3D dstPos, int pairOffsetY = 2);

}  // namespace layout
