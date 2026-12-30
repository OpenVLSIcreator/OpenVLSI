#include "layout/autoroute_xl.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <queue>

namespace layout {
namespace {

inline size_t cellIdx(const XlRouterConfig& c, int x, int y, int l) {
    return (static_cast<size_t>(l) * c.height + y) * c.width + x;
}

std::vector<oadb::LayoutShape> pathToShapes(const XlRouterConfig& cfg, const std::vector<GridPoint3D>& path, int widthDbu) {
    std::vector<oadb::LayoutShape> out;
    const int64_t hw = std::max<int>(1, widthDbu / 2);
    for (size_t i = 0; i < path.size(); ++i) {
        const auto& p = path[i];
        const int64_t cx = static_cast<int64_t>(p.x) * cfg.pitchDbu;
        const int64_t cy = static_cast<int64_t>(p.y) * cfg.pitchDbu;
        if (i + 1 < path.size()) {
            const auto& q = path[i + 1];
            const int64_t qx = static_cast<int64_t>(q.x) * cfg.pitchDbu;
            const int64_t qy = static_cast<int64_t>(q.y) * cfg.pitchDbu;
            if (p.layer == q.layer) {
                oadb::LayoutShape s;
                s.layer = (p.layer < static_cast<int>(cfg.layerGds.size())) ? cfg.layerGds[p.layer] : (10 + 2 * p.layer);
                s.datatype = 0;
                s.kind = "polygon";
                const int64_t x0 = std::min(cx, qx) - hw, x1 = std::max(cx, qx) + hw;
                const int64_t y0 = std::min(cy, qy) - hw, y1 = std::max(cy, qy) + hw;
                s.points = {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}};
                out.push_back(std::move(s));
            } else {
                const int vLayer = std::min(p.layer, q.layer);
                oadb::LayoutShape v;
                v.layer = (vLayer < static_cast<int>(cfg.viaGds.size())) ? cfg.viaGds[vLayer] : (11 + 2 * vLayer);
                v.datatype = 0;
                v.kind = "polygon";
                const int64_t vw = std::max<int64_t>(1, hw / 2);
                v.points = {{cx - vw, cy - vw}, {cx + vw, cy - vw}, {cx + vw, cy + vw}, {cx - vw, cy + vw}};
                out.push_back(std::move(v));
            }
        }
    }
    return out;
}

std::vector<GridPoint3D> astarRoute(const XlRouterConfig& cfg,
                                    const XlRouteNet& net,
                                    const std::vector<int>& occ,
                                    const std::vector<double>& hist,
                                    double presentPenalty) {
    const size_t total = static_cast<size_t>(cfg.width) * cfg.height * cfg.layers;
    std::vector<double> gScore(total, std::numeric_limits<double>::infinity());
    std::vector<int> parent(total, -1);
    using QItem = std::pair<double, int>;
    std::priority_queue<QItem, std::vector<QItem>, std::greater<QItem>> pq;

    auto inBounds = [&](int x, int y, int l) {
        return x >= 0 && x < cfg.width && y >= 0 && y < cfg.height && l >= 0 && l < cfg.layers;
    };
    if (!inBounds(net.src.x, net.src.y, net.src.layer) || !inBounds(net.dst.x, net.dst.y, net.dst.layer)) return {};

    auto heur = [&](int x, int y, int l) {
        return std::abs(x - net.dst.x) + std::abs(y - net.dst.y) + cfg.viaCost * std::abs(l - net.dst.layer);
    };
    const int sIdx = static_cast<int>(cellIdx(cfg, net.src.x, net.src.y, net.src.layer));
    const int dIdx = static_cast<int>(cellIdx(cfg, net.dst.x, net.dst.y, net.dst.layer));
    gScore[sIdx] = 0.0;
    pq.push({heur(net.src.x, net.src.y, net.src.layer), sIdx});

    const int dx[6] = {1, -1, 0, 0, 0, 0};
    const int dy[6] = {0, 0, 1, -1, 0, 0};
    const int dl[6] = {0, 0, 0, 0, 1, -1};

    while (!pq.empty()) {
        const auto [f, cur] = pq.top();
        pq.pop();
        if (cur == dIdx) break;
        const int area = cfg.width * cfg.height;
        const int cl = cur / area;
        const int rem = cur % area;
        const int cy = rem / cfg.width;
        const int cx = rem % cfg.width;

        for (int dir = 0; dir < 6; ++dir) {
            const int nx = cx + dx[dir], ny = cy + dy[dir], nl = cl + dl[dir];
            if (!inBounds(nx, ny, nl)) continue;
            const int ni = static_cast<int>(cellIdx(cfg, nx, ny, nl));
            double stepCost = 1.0;
            if (dl[dir] != 0) {
                stepCost = cfg.viaCost;
            } else {
                const bool preferHoriz = (nl % 2 == 0);
                if (preferHoriz && dy[dir] != 0) stepCost = cfg.wrongWayCost;
                if (!preferHoriz && dx[dir] != 0) stepCost = cfg.wrongWayCost;
            }
            const double cong = (occ[ni] > 0 ? presentPenalty * occ[ni] : 0.0) + hist[ni];
            const double ng = gScore[cur] + stepCost + cong;
            if (ng < gScore[ni]) {
                gScore[ni] = ng;
                parent[ni] = cur;
                pq.push({ng + heur(nx, ny, nl), ni});
            }
        }
    }
    if (parent[dIdx] < 0 && sIdx != dIdx) return {};
    std::vector<GridPoint3D> path;
    for (int cur = dIdx; cur >= 0; cur = parent[cur]) {
        const int area = cfg.width * cfg.height;
        const int l = cur / area;
        const int rem = cur % area;
        path.push_back({rem % cfg.width, rem / cfg.width, l});
        if (cur == sIdx) break;
    }
    std::reverse(path.begin(), path.end());
    return path;
}

}  // namespace

XlRouteResult autorouteXl(const XlRouterConfig& cfg, const std::vector<XlRouteNet>& nets) {
    XlRouteResult res;
    if (cfg.width <= 0 || cfg.height <= 0 || cfg.layers <= 0 || nets.empty()) return res;

    std::vector<XlRouteNet> ordered = nets;
    std::stable_sort(ordered.begin(), ordered.end(), [](const XlRouteNet& a, const XlRouteNet& b) {
        return a.priority > b.priority;
    });

    const size_t total = static_cast<size_t>(cfg.width) * cfg.height * cfg.layers;
    std::vector<int> occ(total, 0);
    std::vector<double> hist(total, 0.0);
    std::vector<std::vector<GridPoint3D>> paths(ordered.size());

    auto mark = [&](const std::vector<GridPoint3D>& p, int delta) {
        for (const auto& pt : p) occ[cellIdx(cfg, pt.x, pt.y, pt.layer)] += delta;
    };

    double presentPenalty = 2.0;
    for (int iter = 1; iter <= std::max(1, cfg.maxRipupIters); ++iter) {
        res.ripupIterations = iter;
        bool missing = false;
        for (size_t i = 0; i < ordered.size(); ++i) {
            if (iter > 1) mark(paths[i], -1);
            paths[i] = astarRoute(cfg, ordered[i], occ, hist, presentPenalty);
            if (paths[i].empty()) missing = true;
            else mark(paths[i], +1);
        }
        int overlaps = 0;
        for (size_t k = 0; k < total; ++k) {
            if (occ[k] > 1) {
                ++overlaps;
                hist[k] += 2.5 * (occ[k] - 1);
            }
        }
        res.remainingOverlaps = overlaps;
        if (!missing && overlaps == 0) {
            res.allRouted = true;
            break;
        }
        presentPenalty *= 1.8;
    }

    for (size_t i = 0; i < ordered.size(); ++i) {
        XlRoutedNet rn;
        rn.name = ordered[i].name;
        rn.path = paths[i];
        int vias = 0;
        for (size_t k = 1; k < rn.path.size(); ++k) {
            if (rn.path[k].layer != rn.path[k - 1].layer) ++vias;
        }
        rn.vias = vias;
        rn.lengthGrid = rn.path.empty() ? 0 : static_cast<int>(rn.path.size()) - 1;
        rn.shapes = pathToShapes(cfg, rn.path, ordered[i].widthDbu);
        res.nets.push_back(std::move(rn));
    }
    return res;
}

DiffPairResult routeDiffPairXl(const XlRouterConfig& cfg, const std::string& name,
                               GridPoint3D srcPos, GridPoint3D dstPos, int pairOffsetY) {
    DiffPairResult dp;
    XlRouteNet p{name + "_p", srcPos, dstPos, 200, 10};
    XlRouteNet n{name + "_n",
                 {srcPos.x, srcPos.y + pairOffsetY, srcPos.layer},
                 {dstPos.x, dstPos.y + pairOffsetY, dstPos.layer}, 200, 9};
    const auto rr = autorouteXl(cfg, {p, n});
    if (!rr.allRouted || rr.nets.size() != 2) return dp;
    dp.pos = rr.nets[0];
    dp.neg = rr.nets[1];
    dp.lengthSkewGrid = std::abs(dp.pos.lengthGrid - dp.neg.lengthGrid);
    dp.ok = true;
    return dp;
}

}  // namespace layout
