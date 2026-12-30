#include "sch/stretch.h"

#include "sch/schematic.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>
#include <set>

namespace sch {

namespace {

using oadb::Point;
using Path = std::vector<Point>;

bool onSegment(Point p, Point a, Point b) {
    return (b.x - a.x) * (p.y - a.y) == (b.y - a.y) * (p.x - a.x) && p.x >= std::min(a.x, b.x) && p.x <= std::max(a.x, b.x) && p.y >= std::min(a.y, b.y) && p.y <= std::max(a.y, b.y);
}
bool on(Point p, const Path& path) {
    for (size_t k = 1; k < path.size(); ++k)
        if (onSegment(p, path[k - 1], path[k])) return true;
    return false;
}

// Without points twice, or in the middle of a straight run
Path tidied(const Path& in) {
    Path out;
    for (const Point p : in) {
        if (!out.empty() && out.back() == p) continue;
        while (out.size() >= 2) {
            const Point a = out[out.size() - 2], b = out.back();
            if (!((a.x == b.x && b.x == p.x) || (a.y == b.y && b.y == p.y)) || !onSegment(b, a, p)) break;
            out.pop_back();
        }
        out.push_back(p);
    }
    return out;
}

// The first point moved to q, the run next to it kept at its right angle
void pull(Path& p, Point q) {
    const Point a = p[0], b = p[1];
    const bool across = a.y == b.y, up = a.x == b.x;
    if ((across && q.y != a.y) || (up && q.x != a.x)) {
        const bool corner = p.size() > 2 && (across ? b.x == p[2].x : b.y == p[2].y);
        if (corner) (across ? p[1].y : p[1].x) = across ? q.y : q.x;
        else p.insert(p.begin() + 1, across ? Point{b.x, q.y} : Point{q.x, b.y});
    }
    p[0] = q;
}

// Which terminals (and labels) are on one net
std::vector<std::vector<std::string>> nets(const Connectivity& c) {
    std::map<std::string, std::vector<std::string>> by;
    for (const auto& n : c.nets)
        for (const auto& t : n.terminals) by[n.name].push_back(t.instance + "." + t.pin);
    for (const auto& [id, name] : c.labelNets) by[name].push_back("label " + std::to_string(id));
    std::vector<std::vector<std::string>> out;
    for (auto& [name, all] : by) out.push_back(std::move(all));
    return out;
}

// Every net of before still one, and nothing joined that the plain move does not join
bool keeps(const std::vector<std::vector<std::string>>& before, const std::vector<std::vector<std::string>>& plain, const std::vector<std::vector<std::string>>& after) {
    std::map<std::string, std::string> up;
    const auto find = [&](std::string x) {
        while (up.count(x) && up[x] != x) x = up[x];
        return x;
    };
    for (const auto* some : {&before, &plain})
        for (const auto& n : *some)
            for (const auto& t : n) {
                const std::string a = find(t), b = find(n[0]);
                up[a] = b;
                if (!up.count(b)) up[b] = b;
            }
    std::map<std::string, size_t> at;
    for (size_t k = 0; k < after.size(); ++k)
        for (const auto& t : after[k]) at[t] = k;
    for (const auto& n : before)
        for (const auto& t : n)
            if (!at.count(t) || at[t] != at[n[0]]) return false;
    for (const auto& n : after)
        for (const auto& t : n)
            if (find(t) != find(n[0])) return false;
    return true;
}

struct Rollback {};

}  // namespace

void moveStretched(oadb::Workspace& ws, const std::string& libName, const std::string& cell, const std::string& view,
                   const std::vector<std::pair<std::string, std::string>>& objects, int64_t dx, int64_t dy) {
    oadb::Library& l = ws.library(libName);
    const std::set<std::pair<std::string, std::string>> chosen(objects.begin(), objects.end());
    const auto picked = [&](const char* kind, const std::string& key) { return chosen.count({kind, key}) > 0; };
    const Point d{dx, dy};
    const auto moved = [&](Point p) { return Point{p.x + d.x, p.y + d.y}; };

    // What is where, before
    std::set<Point> pins, stillPins;  // of what moves, and of what stays
    for (const auto& i : l.instances(cell, view)) {
        std::vector<oadb::Pin> of;
        try { of = ws.library(i.lib).pins(i.cell, i.view); } catch (const oadb::Error&) {}  // a missing master has no pins to hold on to
        for (const auto& p : of) (picked("instance", i.name) ? pins : stillPins).insert(place(i, p.at));
    }
    for (const auto& p : l.pins(cell, view)) (picked("pin", std::to_string(p.id)) ? pins : stillPins).insert(p.at);
    std::vector<oadb::Wire> moving, staying;
    for (const auto& w : l.wires(cell, view)) (picked("wire", std::to_string(w.id)) ? moving : staying).push_back(w);
    const auto taken = [&](Point p) { return pins.count(p) || std::any_of(moving.begin(), moving.end(), [&](const auto& w) { return on(p, w.points); }); };
    std::set<Point> extend;  // joints no wire's end can be pulled from: an extension is drawn
    for (const Point p : pins) if (stillPins.count(p)) extend.insert(p);
    for (const auto& w : moving)
        for (const Point e : {w.points.front(), w.points.back()})
            if (stillPins.count(e) || std::any_of(staying.begin(), staying.end(), [&](const auto& s) { return on(e, s.points) && !(e == s.points.front()) && !(e == s.points.back()); })) extend.insert(e);
    const auto labels = l.labels(cell, view);
    // A wire held at one end alone, a stub with its net's name, goes with what holds it
    std::set<int64_t> loose;
    for (const auto& w : staying) {
        const bool head = taken(w.points.front()), tail = taken(w.points.back());
        const Point other = head ? w.points.back() : w.points.front();
        if (head == tail || stillPins.count(other)) continue;
        const bool met = std::any_of(staying.begin(), staying.end(), [&](const auto& s) { return s.id != w.id && (on(other, s.points) || on(s.points.front(), w.points) || on(s.points.back(), w.points)); });
        if (!met) loose.insert(w.id);
    }

    const auto move = [&] {
        for (const auto& [kind, key] : objects) l.moveObject(cell, view, kind, key, d.x, d.y);
    };
    const auto before = nets(extract(ws, libName, cell, view));
    std::vector<std::vector<std::string>> plain;
    try {
        l.change("plain move", [&] {
            move();
            plain = nets(extract(ws, libName, cell, view));
            throw Rollback{};
        });
    } catch (const Rollback&) {}

    const std::string label = "move " + std::to_string(objects.size()) + " object(s), wires attached";
    // 0: the wires' own ends are pulled; 1, 2: they stay and a new wire goes across then up, or up then across. Failing those with the stubs carried
    // along, the same with them held like any wire
    for (const int attempt : {0, 1, 2, 3, 4, 5}) {
        const int way = attempt % 3;
        if (attempt == 3) loose.clear();
        try {
            l.change(label, [&] {
                move();
                std::map<int64_t, Path> redrawn;  // of the wires that stay, those that changed
                std::set<Point> from = extend;
                for (const auto& w : staying) {
                    const bool head = taken(w.points.front()), tail = taken(w.points.back());
                    if (!head && !tail) continue;
                    if (way && !loose.count(w.id)) {
                        if (head) from.insert(w.points.front());
                        if (tail) from.insert(w.points.back());
                        continue;
                    }
                    Path p = w.points;
                    if ((head && tail) || loose.count(w.id)) {
                        for (auto& q : p) q = moved(q);
                    } else {
                        if (tail) std::reverse(p.begin(), p.end());
                        pull(p, moved(p[0]));
                    }
                    p = tidied(p);
                    if (p.size() < 2) l.deleteObject(cell, view, "wire", std::to_string(w.id));
                    else l.replace(cell, view, oadb::Wire{w.id, p});
                    redrawn[w.id] = p;
                }
                for (const Point o : from) {
                    const Point q = moved(o);
                    const Path p = tidied({o, way == 2 ? Point{o.x, q.y} : Point{q.x, o.y}, q});
                    if (p.size() >= 2) l.addWire(cell, view, {0, p});
                }
                // Labels go with what they name
                for (auto n : labels) {
                    if (picked("label", std::to_string(n.id))) continue;
                    if (taken(n.at) || std::any_of(staying.begin(), staying.end(), [&](const auto& w) { return loose.count(w.id) && on(n.at, w.points); })) {
                        n.at = moved(n.at), l.replace(cell, view, n);
                        continue;
                    }
                    for (const auto& w : staying) {
                        const auto it = redrawn.find(w.id);
                        if (it == redrawn.end() || !on(n.at, w.points)) continue;
                        const Path& p = it->second;
                        if (on(n.at, p) || p.size() < 2) break;
                        double best = -1;
                        Point to = n.at;
                        for (size_t k = 1; k < p.size(); ++k) {  // the nearest point of the new drawing
                            const Point a = p[k - 1], b = p[k];
                            const double vx = double(b.x - a.x), vy = double(b.y - a.y), t = std::clamp((double(n.at.x - a.x) * vx + double(n.at.y - a.y) * vy) / (vx * vx + vy * vy), 0.0, 1.0);
                            const Point c = a.x == b.x || a.y == b.y ? Point{a.x + std::llround(t * vx), a.y + std::llround(t * vy)} : a;
                            const double away = std::hypot(double(c.x - n.at.x), double(c.y - n.at.y));
                            if (best < 0 || away < best) best = away, to = c;
                        }
                        n.at = to;
                        l.replace(cell, view, n);
                        break;
                    }
                }
                if (!keeps(before, plain, nets(extract(ws, libName, cell, view)))) throw Rollback{};
            });
            return;
        } catch (const Rollback&) {}
    }
    throw oadb::Error("sch: moving there with the wires attached would change what is connected (a wire would run into another net); move it elsewhere, or with the wires left (Move's option Wires: stay)");
}

}  // namespace sch
