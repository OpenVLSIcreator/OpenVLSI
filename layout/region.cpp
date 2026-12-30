#include "layout/region.h"

#include "layout/flatten.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <set>

namespace layout {

namespace {

using P = std::pair<int64_t, int64_t>;
struct Side { int64_t x, y0, y1; int wind; bool second; };  // an upright edge: what crossing it to the right adds

// From the bottom up, one strip between two heights where anything changes at a time
Region sweep(std::vector<Side> sides, const std::function<bool(int, int)>& inside) {
    std::sort(sides.begin(), sides.end(), [](const Side& a, const Side& b) { return a.y0 < b.y0; });
    std::set<int64_t> heights;
    for (const Side& s : sides) heights.insert({s.y0, s.y1});
    Region out;
    std::map<P, int64_t> open;  // a run of x -> since which height it is there
    std::vector<Side> now;
    size_t next = 0;
    for (auto h = heights.begin(); h != heights.end(); ++h) {
        now.erase(std::remove_if(now.begin(), now.end(), [&](const Side& s) { return s.y1 <= *h; }), now.end());
        for (; next < sides.size() && sides[next].y0 == *h; ++next)
            now.insert(std::upper_bound(now.begin(), now.end(), sides[next], [](const Side& a, const Side& b) { return a.x < b.x; }), sides[next]);
        std::map<P, int64_t> still;
        int a = 0, b = 0;
        int64_t from = 0;
        for (size_t k = 0; k < now.size();) {
            const bool was = inside(a, b);
            const int64_t x = now[k].x;
            for (; k < now.size() && now[k].x == x; ++k) (now[k].second ? b : a) += now[k].wind;
            const bool is = inside(a, b);
            if (is && !was) from = x;
            if (was && !is) {
                const auto it = open.find({from, x});
                still[{from, x}] = it == open.end() ? *h : it->second;
            }
        }
        for (const auto& [run, since] : open)
            if (const auto it = still.find(run); it == still.end() || it->second != since) out.push_back({run.first, since, run.second, *h});
        open = std::move(still);
    }
    return out;
}

void add(std::vector<Side>& to, const Region& r, bool second) {
    for (const Rect& b : r) {
        if (b.x0 >= b.x1 || b.y0 >= b.y1) continue;
        to.push_back({b.x0, b.y0, b.y1, 1, second});
        to.push_back({b.x1, b.y0, b.y1, -1, second});
    }
}

// The pieces of a region that hang together by a side, not by a corner
std::vector<Region> pieces(const Region& r) {
    std::vector<int> root(r.size());
    for (size_t k = 0; k < r.size(); ++k) root[k] = (int)k;
    const auto find = [&](int k) {
        while (root[k] != k) k = root[k] = root[root[k]];
        return k;
    };
    std::map<int64_t, std::pair<std::vector<int>, std::vector<int>>> at;  // a height -> what ends there, what starts
    for (size_t k = 0; k < r.size(); ++k) at[r[k].y1].first.push_back((int)k), at[r[k].y0].second.push_back((int)k);
    for (auto& [y, both] : at) {
        auto& [under, over] = both;
        const auto byX = [&](int a, int b) { return r[a].x0 < r[b].x0; };
        std::sort(under.begin(), under.end(), byX);
        std::sort(over.begin(), over.end(), byX);
        for (size_t u = 0, o = 0; u < under.size() && o < over.size();) {
            const Rect &a = r[under[u]], &b = r[over[o]];
            if (std::max(a.x0, b.x0) < std::min(a.x1, b.x1)) root[find(under[u])] = find(over[o]);
            a.x1 < b.x1 ? ++u : ++o;
        }
    }
    std::map<int, Region> byRoot;
    for (size_t k = 0; k < r.size(); ++k) byRoot[find((int)k)].push_back(r[k]);
    std::vector<Region> out;
    for (auto& [k, piece] : byRoot) out.push_back(std::move(piece));
    return out;
}

// The closed lines around a piece, the area on their left: the outer one, and one a hole
std::vector<std::vector<P>> lines(const Region& r) {
    std::multimap<P, P> from;
    std::map<int64_t, std::map<int64_t, int>> level;
    for (const Rect& b : r) {
        from.insert({{b.x1, b.y0}, {b.x1, b.y1}});
        from.insert({{b.x0, b.y1}, {b.x0, b.y0}});
        ++level[b.y0][b.x0], --level[b.y0][b.x1];
        --level[b.y1][b.x0], ++level[b.y1][b.x1];
    }
    for (const auto& [y, steps] : level) {
        int sum = 0;
        int64_t since = 0;
        for (const auto& [x, step] : steps) {
            if (sum > 0) from.insert({{since, y}, {x, y}});
            if (sum < 0) from.insert({{x, y}, {since, y}});
            sum += step;
            since = x;
        }
    }
    std::vector<std::vector<P>> out;
    while (!from.empty()) {
        std::vector<P> line;
        const P start = from.begin()->first;
        P at = start, way{0, 0};
        do {
            auto [it, end] = from.equal_range(at);
            auto take = it;
            for (; it != end; ++it)  // where two corners meet, the left turn stays with its own
                if (way.first * (it->second.second - at.second) - way.second * (it->second.first - at.first) > 0) take = it;
            const P to = take->second, dir{(to.first > at.first) - (to.first < at.first), (to.second > at.second) - (to.second < at.second)};
            if (line.empty() || dir != way) line.push_back(at);
            way = dir;
            from.erase(take);
            at = to;
        } while (at != start);
        // the start may lie within a side
        if (line.size() > 2 && ((line[0].first == line[1].first && line[0].first == line.back().first) || (line[0].second == line[1].second && line[0].second == line.back().second))) line.erase(line.begin());
        out.push_back(std::move(line));
    }
    return out;
}

}  // namespace

std::optional<Region> regionOf(const oadb::LayoutShape& s) {
    if (s.kind == "path") {
        if (s.pathType == 1) return std::nullopt;
        Region out;
        const std::vector<double> q = pathQuads(s.points, s.width, s.pathType);
        for (size_t k = 0; k + 8 <= q.size(); k += 8) {
            const auto [x0, x1] = std::minmax({q[k], q[k + 2], q[k + 4], q[k + 6]});
            const auto [y0, y1] = std::minmax({q[k + 1], q[k + 3], q[k + 5], q[k + 7]});
            for (int c = 0; c < 8; c += 2)  // each corner of it one of its box
                if ((q[k + c] != x0 && q[k + c] != x1) || (q[k + c + 1] != y0 && q[k + c + 1] != y1)) return std::nullopt;
            for (const double v : {x0, x1, y0, y1})
                if (v != std::floor(v)) return std::nullopt;  // an odd width: its sides lie between two units
            out.push_back({(int64_t)x0, (int64_t)y0, (int64_t)x1, (int64_t)y1});
        }
        if (out.empty()) return std::nullopt;
        return combine(out, {}, Op::Or);
    }
    if (s.kind != "polygon" || s.points.size() < 4) return std::nullopt;
    std::vector<Side> sides;
    for (size_t k = 0; k < s.points.size(); ++k) {
        const auto &a = s.points[k], &b = s.points[(k + 1) % s.points.size()];
        if (a.x != b.x && a.y != b.y) return std::nullopt;
        if (a.y != b.y) sides.push_back({a.x, std::min(a.y, b.y), std::max(a.y, b.y), a.y > b.y ? 1 : -1, false});
    }
    return sweep(std::move(sides), [](int a, int) { return a != 0; });
}

Region combine(const Region& a, const Region& b, Op op) {
    std::vector<Side> sides;
    add(sides, a, false);
    add(sides, b, true);
    return sweep(std::move(sides), [op](int na, int nb) {
        const bool ia = na > 0, ib = nb > 0;
        return op == Op::And ? ia && ib : op == Op::Or ? ia || ib : op == Op::Not ? ia && !ib : ia != ib;
    });
}

Region sized(const Region& r, int64_t by) {
    if (r.empty()) return {};
    const auto grown = [](Region g, int64_t d) {
        for (Rect& b : g) b = {b.x0 - d, b.y0 - d, b.x1 + d, b.y1 + d};
        return g;
    };
    if (by >= 0) return combine(grown(r, by), {}, Op::Or);
    // in: what is outside, grown, taken away
    Rect all = r[0];
    for (const Rect& b : r) all = {std::min(all.x0, b.x0), std::min(all.y0, b.y0), std::max(all.x1, b.x1), std::max(all.y1, b.y1)};
    const Region outside = combine(grown({all}, 1 - by), r, Op::Not);
    return combine(r, grown(outside, -by), Op::Not);
}

std::vector<oadb::LayoutShape> shapesOf(const Region& r, const LayerKey& layer) {
    std::vector<oadb::LayoutShape> out;
    std::vector<Region> todo = pieces(combine(r, {}, Op::Or));
    while (!todo.empty()) {
        const Region piece = std::move(todo.back());
        todo.pop_back();
        const auto around = lines(piece);
        // Where it must be cut: at a hole's left side, at a point it passes twice, or half way when it has more points than GDS and its readers like
        std::vector<int64_t> cuts;
        for (const auto& line : around) {
            double area = 0;
            int64_t left = line[0].first;
            for (size_t k = 0; k < line.size(); ++k) {
                const P &a = line[k], &b = line[(k + 1) % line.size()];
                area += (double)(a.first - line[0].first) * (double)(b.second - line[0].second) - (double)(b.first - line[0].first) * (double)(a.second - line[0].second);
                left = std::min(left, a.first);
            }
            if (area < 0) cuts.push_back(left);
            std::vector<P> sorted = line;
            std::sort(sorted.begin(), sorted.end());
            for (size_t k = 1; k < sorted.size(); ++k)
                if (sorted[k] == sorted[k - 1]) cuts.push_back(sorted[k].first);
            if (line.size() > 4000 && sorted[sorted.size() / 2].first > sorted[0].first && sorted[sorted.size() / 2].first < sorted.back().first) cuts.push_back(sorted[sorted.size() / 2].first);
        }
        if (!cuts.empty()) {
            std::nth_element(cuts.begin(), cuts.begin() + cuts.size() / 2, cuts.end());
            const int64_t x = cuts[cuts.size() / 2];
            Region halves[2];
            for (const Rect& b : piece) {
                if (b.x0 < x) halves[0].push_back({b.x0, b.y0, std::min(b.x1, x), b.y1});
                if (b.x1 > x) halves[1].push_back({std::max(b.x0, x), b.y0, b.x1, b.y1});
            }
            for (const Region& h : halves)
                for (Region& p : pieces(combine(h, {}, Op::Or))) todo.push_back(std::move(p));
            continue;
        }
        const auto& line = around.at(0);
        if (line.size() == 4) {
            const auto [x0, x1] = std::minmax({line[0].first, line[1].first, line[2].first});
            const auto [y0, y1] = std::minmax({line[0].second, line[1].second, line[2].second});
            out.push_back(rectShape(layer, {x0, y0, x1, y1}));
            continue;
        }
        oadb::LayoutShape s;
        s.layer = layer.first, s.datatype = layer.second, s.kind = "polygon";
        for (const P& p : line) s.points.push_back({p.first, p.second});
        s.points.push_back(s.points.front());
        out.push_back(std::move(s));
    }
    return out;
}

}  // namespace layout
