// layout/chip_route by brute force: random blocks, turned every way, in a ring of pads; then every wire against every other, and what is joined against what was asked.
#include "layout/chip_route.h"
#include "layout/pcell.h"
#include "layout/region.h"

#include <algorithm>
#include <cstdio>
#include <map>
#include <random>
#include <set>
#include <stdexcept>
#include <string>

using namespace layout;

namespace {

int failures = 0;
void check(bool ok, const std::string& what) {
    std::printf("  [%s] %s\n", ok ? "PASS" : "FAIL", what.c_str());
    if (!ok) ++failures;
}

int64_t apart(int64_t a0, int64_t a1, int64_t b0, int64_t b1) { return std::max<int64_t>({0, b0 - a1, a0 - b1}); }
constexpr int64_t um = 1000;

struct Made { ChipPlan plan; std::vector<Metal> blocks; };  // blocks: all the metal they have, whose each is

// Pads all round with a rail of each supply, and blocks: large ones with rings on the thick metals, small ones with every pin on the first
Made random(const Tech& tech, std::mt19937& dice) {
    const auto roll = [&](int64_t a, int64_t b) { return std::uniform_int_distribution<int64_t>(a, b)(dice); };
    Made out;
    ChipPlan& p = out.plan;
    const int64_t size = 10 * um * roll(60, 90);
    p.core = {320 * um, 320 * um, 320 * um + size, 320 * um + size};
    p.wires = *tech.chipWires;
    std::map<std::string, ChipNet> nets;
    const auto add = [&](const std::string& net, bool supply, const std::string& name, const std::vector<ChipPort>& ports) {
        nets[net].name = net, nets[net].supply = nets[net].supply || supply;
        nets[net].terminals.push_back({name, ports});
    };
    const int m1 = metalIndex(tech, "Metal1"), m2 = m1 + 1, m3 = m1 + 2, top = metalIndex(tech, "TopMetal1");
    const Rect& c = p.core;
    std::vector<ChipPort> vdd, vss;
    for (const auto& [ports, metal] : {std::pair{&vdd, m3}, {&vss, top}}) {
        ports->push_back({metal, {c.x0, c.y0 - 20 * um, c.x1, c.y0 - 2 * um}, 2, c.y0}), ports->push_back({metal, {c.x0, c.y1 + 2 * um, c.x1, c.y1 + 20 * um}, 0, c.y1});
        ports->push_back({metal, {c.x0 - 20 * um, c.y0, c.x0 - 2 * um, c.y1}, 1, c.x0}), ports->push_back({metal, {c.x1 + 2 * um, c.y0, c.x1 + 20 * um, c.y1}, 3, c.x1});
    }
    add("vdd", true, "rail vdd", vdd), add("vss", true, "rail vss", vss);
    std::vector<std::pair<std::string, std::vector<ChipPort>>> open;  // signals' ends, to be paired at random
    for (int side = 0; side < 4; ++side)
        for (int k = 0, n = int(roll(1, 4)); k < n; ++k) {
            const int64_t at = (side % 2 ? c.y0 : c.x0) + size * (k + 1) / (n + 1) / 5 * 5, half = roll(0, 1) ? 145 : 1855;
            const Rect r = side == 0 ? Rect{at - half, c.y0 - 13 * um, at + half, c.y0} : side == 1 ? Rect{c.x1, at - half, c.x1 + 13 * um, at + half} : side == 2 ? Rect{at - half, c.y1, at + half, c.y1 + 13 * um} : Rect{c.x0 - 13 * um, at - half, c.x0, at + half};
            open.push_back({"pad" + std::to_string(side) + std::to_string(k), {{m2, r, side == 0 ? 2 : side == 1 ? 3 : side == 2 ? 0 : 1, side == 0 ? c.y0 : side == 1 ? c.x1 : side == 2 ? c.y1 : c.x0}}});
        }
    for (int k = 0, n = int(roll(2, 4)), tries = 0; k < n && tries < 500; ++tries) {
        const bool large = k == 0 || roll(0, 2) == 0;
        const int64_t w = large ? 10 * um * roll(8, 20) : um * roll(8, 30), h = large ? 10 * um * roll(8, 20) : um * roll(8, 30);
        oadb::LayoutInstance i;
        i.angle = 90.0 * double(roll(0, 3)), i.mirrorX = roll(0, 1);
        i.at = {5 * roll(c.x0 / 5, c.x1 / 5), 5 * roll(c.y0 / 5, c.y1 / 5)};
        const Rect box = placed(i, {0, 0, w, h});
        const auto far = [](const Rect& a, const Rect& b, int64_t by) { return apart(a.x0, a.x1, b.x0, b.x1) >= by || apart(a.y0, a.y1, b.y0, b.y1) >= by; };
        if (box.x0 < c.x0 + 60 * um || box.y0 < c.y0 + 60 * um || box.x1 > c.x1 - 60 * um || box.y1 > c.y1 - 60 * um || !std::all_of(p.blocks.begin(), p.blocks.end(), [&](const ChipBlock& b) { return far(b.box, box, 60 * um); })) continue;
        ChipBlock b{"U" + std::to_string(k), box, {}, false};
        const auto pin = [&](const std::string& name, int metal, const Rect& own, bool supply) {
            const Rect r = placed(i, own);
            std::vector<ChipPort> ports;
            if (r.x0 == box.x0) ports.push_back({metal, r, 3, box.x0});
            if (r.x1 == box.x1) ports.push_back({metal, r, 1, box.x1});
            if (r.y0 == box.y0) ports.push_back({metal, r, 0, box.y0});
            if (r.y1 == box.y1) ports.push_back({metal, r, 2, box.y1});
            if (ports.empty()) ports.push_back({metal, r, -1, 0});
            if (ports[0].side < 0 && !supply) b.open = true;
            if (supply) add(name, true, b.name + "." + name, ports);
            else open.push_back({b.name + "." + name, ports});
            out.blocks.push_back({false, metal, r, 0});
        };
        if (large) {
            for (int s = 0; s < 4; ++s)  // pins at the edges as the flow leaves them, 0.84 um apart at the nearest
                for (int64_t q = 0, at = um * roll(20, 40), many = roll(1, 5); q < many; ++q, at += 840 * roll(1, 4))
                    pin("s" + std::to_string(s) + std::to_string(q), s % 2 ? m3 : m2, s == 0 ? Rect{at, 0, at + 200, 720} : s == 1 ? Rect{w - 720, at, w, at + 200} : s == 2 ? Rect{at, h - 720, at + 200, h} : Rect{0, at, 720, at + 200}, false);
            // two rings, one in the other: up its sides on one thick metal, along its ends on the next, joined by 2x2 vias at each corner
            const int topVia = int(std::find_if(tech.vias.begin(), tech.vias.end(), [&](const TechVia& v) { return v.lower == top && v.upper == top + 1; }) - tech.vias.begin());
            for (const auto& [name, in] : {std::pair{"vdd", int64_t(3660)}, {"vss", int64_t(10660)}}) {
                const Rect left{in, in, in + 5 * um, h - in}, right{w - in - 5 * um, in, w - in, h - in}, low{in, in, w - in, in + 5 * um}, high{in, h - in - 5 * um, w - in, h - in};
                for (const auto& [m, r] : {std::pair{top, left}, {top, right}, {top + 1, low}, {top + 1, high}}) b.metal.push_back({false, m, placed(i, r), -1});
                for (const int64_t cx : {in + 2500, w - in - 2500})
                    for (const int64_t cy : {in + 2500, h - in - 2500})
                        for (const auto& s : viaShapes(tech, topVia, cx, cy, 2, 2))
                            if (LayerKey{s.layer, s.datatype} == tech.vias[size_t(topVia)].cutLayer) b.metal.push_back({true, topVia, placed(i, *rectangleOf(s)), -1});
                pin(name, top, left, true);
            }
            for (const Metal& x : b.metal) out.blocks.push_back(x);
        } else {
            const bool inside = roll(0, 3) == 0;  // a pin of a drawing by hand may be anywhere
            int64_t at = um * roll(1, 3);
            for (const char* name : {"a", "b", "vdd", "y", "vss"}) {
                const bool supply = name[0] == 'v';
                pin(name, m1, inside && !supply ? Rect{3 * um, at, 3 * um + 300, at + 350} : Rect{0, at, 260, at + 350}, supply);
                at += 700;
            }
            const Rect gate = placed(i, {w / 2 / 5 * 5, um, w / 2 / 5 * 5 + 400, h - um});  // some metal of its own
            b.metal.push_back({false, m1, gate, -1}), out.blocks.push_back({false, m1, gate, -1});
        }
        p.blocks.push_back(b);
        ++k;
    }
    std::shuffle(open.begin(), open.end(), dice);
    for (size_t k = 0, n = 0; k + 1 < open.size(); ++n) {
        const size_t many = std::min<size_t>(open.size() - k, size_t(roll(0, 4) ? 2 : 3));
        for (size_t j = 0; j < many; ++j, ++k) add("n" + std::to_string(n), false, open[k].first, open[k].second);
    }
    for (auto& [name, n] : nets) p.nets.push_back(n);
    return out;
}

// "" when it is right
std::string wrong(const Tech& tech, const Made& made, const ChipRouted& got) {
    std::vector<Metal> all;
    std::map<LayerKey, std::pair<bool, int>> what;
    for (size_t m = 0; m < tech.metals.size(); ++m) what[tech.metals[m].layer] = {false, int(m)};
    for (size_t v = 0; v < tech.vias.size(); ++v) what[tech.vias[v].cutLayer] = {true, int(v)};
    std::set<std::string> failed;
    for (const auto& [name, why] : got.failed) failed.insert(name);
    const auto number = [&](const std::string& name) { return int(std::find_if(made.plan.nets.begin(), made.plan.nets.end(), [&](const auto& n) { return n.name == name; }) - made.plan.nets.begin()) + 1; };
    for (const auto& n : got.nets)
        for (const auto& s : n.shapes) {
            const auto r = rectangleOf(s);
            const auto [cut, index] = what.at({s.layer, s.datatype});
            if (!r) return "a wire that is no rectangle";
            if (r->x0 % tech.grid || r->y0 % tech.grid || r->x1 % tech.grid || r->y1 % tech.grid) return n.name + " is off the grid";
            if (!cut && std::min(r->x1 - r->x0, r->y1 - r->y0) < tech.metals[size_t(index)].minWidth) return n.name + " is too narrow on " + tech.metals[size_t(index)].name;
            all.push_back({cut, index, *r, number(n.name)});
        }
    const size_t wires = all.size();
    struct Pin { int net; size_t first, end; };
    std::vector<Pin> pins;  // by terminal: its ports in `all`
    for (const auto& n : made.plan.nets)
        for (const auto& t : n.terminals) {
            pins.push_back({number(n.name), all.size(), all.size() + t.ports.size()});
            for (const auto& p : t.ports) all.push_back({false, p.metal, p.r, number(n.name)});
        }
    for (const Metal& b : made.blocks) if (b.net < 0) {
        Metal x = b;  // a ring's own: its pin's net, where it is that
        for (size_t k = wires; k < all.size(); ++k) if (all[k].index == x.index && all[k].r.x0 == x.r.x0 && all[k].r.y0 == x.r.y0 && all[k].r.x1 == x.r.x1) x.net = all[k].net;
        all.push_back(x);
    }
    // too close: of two nets anywhere, of one where a gap is left between two sides that face each other
    for (size_t a = 0; a < wires; ++a)
        for (size_t b = 0; b < all.size(); ++b) {
            const Metal &x = all[a], &y = all[b];
            if (a == b || x.cut != y.cut || x.index != y.index) continue;
            const int64_t dx = apart(x.r.x0, x.r.x1, y.r.x0, y.r.x1), dy = apart(x.r.y0, x.r.y1, y.r.y0, y.r.y1);
            const auto across = [](const Rect& r) { return std::min(r.x1 - r.x0, r.y1 - r.y0); };
            const auto& m = tech.metals[size_t(x.index)];
            const int64_t s = x.cut ? tech.vias[size_t(x.index)].space : m.wideOver && std::max(across(x.r), across(y.r)) > m.wideOver ? m.wideSpace : m.minSpace;
            const std::string at = (x.cut ? tech.vias[size_t(x.index)].name : m.name) + " at " + std::to_string(x.r.x0) + "," + std::to_string(x.r.y0) + " and " + std::to_string(y.r.x0) + "," + std::to_string(y.r.y0);
            if (x.net != y.net && dx < s && dy < s) return "net " + std::to_string(x.net) + " is too near net " + std::to_string(y.net) + " on " + at;
            if (x.cut && dx < s && dy < s && (dx || dy || x.r.x0 != y.r.x0 || x.r.y0 != y.r.y0 || x.r.x1 != y.r.x1 || x.r.y1 != y.r.y1)) return "two cuts of one net too near or overlapping: " + at;
            if (!x.cut && x.net == y.net && (dx == 0) != (dy == 0) && std::max(dx, dy) < m.minSpace) {  // unless filled
                const Rect gap{dx ? std::min(x.r.x1, y.r.x1) : std::max(x.r.x0, y.r.x0), dy ? std::min(x.r.y1, y.r.y1) : std::max(x.r.y0, y.r.y0), dx ? std::max(x.r.x0, y.r.x0) : std::min(x.r.x1, y.r.x1), dy ? std::max(x.r.y0, y.r.y0) : std::min(x.r.y1, y.r.y1)};
                Region cover;
                for (const Metal& z : all) if (!z.cut && z.index == x.index && z.net == x.net) cover = combine(cover, {z.r}, Op::Or);
                if (gap.x0 < gap.x1 && gap.y0 < gap.y1 && !combine({gap}, cover, Op::Not).empty()) return "a notch in net " + std::to_string(x.net) + " on " + at;
            }
        }
    // over a block only on the thick metals, but for what goes to its pins
    for (size_t a = 0; a < wires; ++a)
        for (const auto& b : made.plan.blocks) {
            const Rect in{b.box.x0 + 2 * um, b.box.y0 + 2 * um, b.box.x1 - 2 * um, b.box.y1 - 2 * um}, &r = all[a].r;
            if (!b.open && !all[a].cut && all[a].index < made.plan.wires.supplyFrom && r.x0 < in.x1 && in.x0 < r.x1 && r.y0 < in.y1 && in.y0 < r.y1) return "a wire runs through " + b.name;
        }
    const std::vector<size_t> joined = joinedMetal(tech, all);
    std::map<int, size_t> of;
    std::map<size_t, int> whose;
    std::vector<size_t> root = joined;
    for (const Pin& p : pins)  // the ports of one terminal are one inside
        for (size_t j = p.first; j < p.end; ++j) if (const size_t from = root[j], to = root[p.first]; from != to) std::replace(root.begin(), root.end(), from, to);
    for (const Pin& p : pins) {
        const std::string& name = made.plan.nets[size_t(p.net - 1)].name;
        const auto [w, one] = whose.emplace(root[p.first], p.net);
        if (!one && w->second != p.net) return name + " and " + made.plan.nets[size_t(w->second - 1)].name + " are joined";
        if (failed.count(name)) continue;
        const auto [o, first] = of.emplace(p.net, root[p.first]);
        if (!first && o->second != root[p.first]) return name + " is said to be joined, and is not";
    }
    return "";
}

}  // namespace

int main(int argc, char** argv) {
    const Tech& tech = needTechNamed("sg13g2");
    const int chips = argc > 1 ? std::atoi(argv[1]) : 60;
    int right = 0, nets = 0, missed = 0;
    for (int seed = 1; seed <= chips; ++seed) {
        std::mt19937 dice{unsigned(seed)};
        const Made made = random(tech, dice);
        const ChipRouted got = routeChip(tech, made.plan);
        const std::string why = wrong(tech, made, got);
        nets += int(made.plan.nets.size()), missed += int(got.failed.size());
        for (const auto& [n, w] : got.failed) std::printf("    chip %d: %s: %s\n", seed, n.c_str(), w.c_str());
        if (why.empty()) ++right;
        else std::printf("    chip %d: %s\n", seed, why.c_str());
        // Once more with those wires there: nothing is left to do
        ChipPlan again = made.plan;
        for (const auto& n : got.nets)
            for (const auto& s : n.shapes) {
                for (size_t m = 0; m < tech.metals.size(); ++m) if (tech.metals[m].layer == LayerKey{s.layer, s.datatype}) again.drawn.push_back({false, int(m), *rectangleOf(s), -1});
                for (size_t v = 0; v < tech.vias.size(); ++v) if (tech.vias[v].cutLayer == LayerKey{s.layer, s.datatype}) again.drawn.push_back({true, int(v), *rectangleOf(s), -1});
            }
        if (seed > 5 || !got.failed.empty()) continue;
        const ChipRouted second = routeChip(tech, again);
        check(second.nets.empty() && second.failed.empty() && second.already.size() == made.plan.nets.size(), "chip " + std::to_string(seed) + " wired a second time: all of it is there");
    }
    check(right == chips, std::to_string(right) + " of " + std::to_string(chips) + " random chips: every net joined whole, to nothing else, and no two wires too near");
    check(missed * 200 <= nets, std::to_string(missed) + " of " + std::to_string(nets) + " nets found no way");

    // Refused, or said: two nets joined already; no room for a supply
    std::mt19937 dice{7};
    Made made = random(tech, dice);
    const auto& a = made.plan.nets[0].terminals[0].ports[0];
    made.plan.drawn = {{false, a.metal, a.r, -1}};
    ChipPort b = made.plan.nets[1].terminals[0].ports[0];
    b.metal = a.metal, b.r = a.r;
    made.plan.nets[1].terminals[0].ports.push_back(b);
    try {
        routeChip(tech, made.plan);
        check(false, "two nets that are joined already are refused");
    } catch (const std::invalid_argument& e) {
        check(std::string(e.what()).find("already join") != std::string::npos, std::string("two nets that are joined already are refused: ") + e.what());
    }
    // a pad walled in, on every metal a signal may take
    dice.seed(7);
    made = random(tech, dice);
    std::string walled;
    for (const auto& n : made.plan.nets)
        for (const auto& t : n.terminals)
            if (walled.empty() && t.name.rfind("pad0", 0) == 0) {
                walled = n.name;
                const Rect& pin = t.ports[0].r;
                for (int m = 0; m < made.plan.wires.supplyFrom; ++m) made.plan.others.push_back({false, m, {pin.x0 - 9 * um, pin.y1 + um / 2, pin.x1 + 9 * um, pin.y1 + 3 * um}, -1});
            }
    const ChipRouted got = routeChip(tech, made.plan);
    check(got.failed.size() == 1 && got.failed[0].first == walled && !got.failed[0].second.empty() && std::none_of(got.nets.begin(), got.nets.end(), [&](const auto& n) { return n.name == walled; }) && got.nets.size() + 1 == made.plan.nets.size(),
          "a pad with a wall before it: its net is not drawn, and it says why: " + (got.failed.empty() ? std::string("nothing") : got.failed[0].first + ": " + got.failed[0].second));
    std::printf("%s\n", failures ? "FAILED" : "OK");
    return failures ? 1 : 0;
}
