// A chip's top is a few blocks and a ring of pads with a millimetre between them, where layout/route's grid of 50 nm would have a billion places. So the lines
// wires may run on are not even: a track every few widths, and one through the middle of every pin. As two lines may be far apart, what is in the way is
// asked of each piece of a line, not of its ends alone. Two mazes of that kind, one after the other: the supplies, wide, on the thick metals; then the
// signals, on the metals below, round the supplies' vias. In each, all nets are laid at once, over one another where that is shortest, and those that
// meet are laid again and again at a rising price for sharing, until none does (McMurchie and Ebeling's negotiated congestion, 1995).
// A supply's wire lands whole on a pad ring's rail, a block's ring, or any pin that is wide enough. For a small pin a square of vias comes down beside the
// block, and a signal's wire joins the two over the last few microns.
//
// ponytail: right angles; one connection of each supply to a block; long wires on one metal may gather charge while a chip is made (antenna rules): nothing here
// measures that, and the upgrade is a hop to the metal above beside the gate.
#include "layout/chip_route.h"

#include <QString>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <map>
#include <numeric>
#include <queue>
#include <set>
#include <stdexcept>
#include <unordered_map>

namespace layout {

namespace {

int64_t up(int64_t v, int64_t grid) { return v >= 0 ? (v + grid - 1) / grid * grid : -(-v / grid * grid); }
int64_t down(int64_t v, int64_t grid) { return -up(-v, grid); }
int64_t gap(int64_t a0, int64_t a1, int64_t b0, int64_t b1) { return std::max<int64_t>({0, b0 - a1, a0 - b1}); }
Rect grown(const Rect& r, int64_t by) { return {r.x0 - by, r.y0 - by, r.x1 + by, r.y1 + by}; }
Rect about(int64_t x, int64_t y, int64_t half) { return {x - half, y - half, x + half, y + half}; }
bool overlap(const Rect& a, const Rect& b) { return a.x0 < b.x1 && b.x0 < a.x1 && a.y0 < b.y1 && b.y0 < a.y1; }
bool touching(const Rect& a, const Rect& b) { return a.x0 <= b.x1 && b.x0 <= a.x1 && a.y0 <= b.y1 && b.y0 <= a.y1; }

int64_t spaceOf(const Tech& t, int m, int64_t a, int64_t b) {  // between two shapes so wide
    const TechMetal& k = t.metals[size_t(m)];
    return k.wideOver && std::max(a, b) > k.wideOver ? std::max(k.minSpace, k.wideSpace) : k.minSpace;
}
int64_t widthOf(const Rect& r) { return std::min(r.x1 - r.x0, r.y1 - r.y0); }
int64_t beyondCut(const TechVia& v) { return std::max({v.enclosureLower, v.endcapLower, v.enclosureUpper, v.endcapUpper}); }

// As many cuts of a via as a rectangle holds, ten each way at most. False: not one
bool cutsIn(const Tech& t, int via, const Rect& r, int net, std::vector<Metal>& out) {
    const TechVia& v = t.vias[size_t(via)];
    const int64_t e = beyondCut(v), w = r.x1 - r.x0 - 2 * e, h = r.y1 - r.y0 - 2 * e;
    const int cols = int(std::min<int64_t>(10, w < v.cut ? 0 : (w + v.space) / (v.cut + v.space))), space = int(std::max(v.space, v.arraySpace));
    const int rows = int(std::min<int64_t>(10, h < v.cut ? 0 : (h + space) / (v.cut + space)));
    if (cols < 1 || rows < 1) return false;
    const auto shapes = viaShapes(t, via, (r.x0 + r.x1) / 2, (r.y0 + r.y1) / 2, cols, rows);
    for (int k = 0; k < cols * rows; ++k) out.push_back({true, via, *rectangleOf(shapes[size_t(k)]), net});
    return true;
}
// A rectangle on every metal from one to another, with the cuts between
bool stack(const Tech& t, int from, int to, const Rect& r, int net, std::vector<Metal>& out) {
    for (int m = from; m <= to; ++m) out.push_back({false, m, r, net});
    for (int v = from; v < to; ++v) if (!cutsIn(t, v, r, net, out)) return false;
    return true;
}

struct Port {
    int group = 0, m = 0;
    int64_t x = 0, y = 0;
    int axis = 0;                 // 1, 2: reached along x, along y alone, as a wire onto a rail
    int64_t end = 0;              // then: how far the wire goes past the port's middle
    std::vector<Metal> shapes;    // drawn when it is used
    float price = 0;
};
struct Element { uint8_t map; uint32_t at; };
struct Way { std::vector<Metal> shapes; std::vector<Element> path; double length = 0; };
struct Job {
    int net = 0;
    std::vector<std::string> names;   // of its groups
    std::vector<Port> ports;
    Way way;
    bool ok = false;
    std::string why;
};

struct Maze {
    enum { kNode, kEast, kNorth, kUp };  // a wire's square at a place, the piece of a line to the next place along x and along y, a via to the metal above
    const Tech& tech;
    const int lo, hi, from, to;          // the metals there are, and those wires run on: pins may be below or above
    const int64_t half;                  // of a wire's width
    const std::atomic<bool>* cancel;
    std::vector<int64_t> xs, ys, pad;    // pad: by metal from lo, half of a via's square
    std::vector<int16_t> owner[4];       // 0 free, a net's number: free to that one, -1 to none
    std::vector<uint8_t> used[4], worn[4];
    std::vector<uint8_t> over;           // a place over a block: dear
    size_t nx = 0, ny = 0, nodes = 0;
    float share = 0;                     // what a place someone else has costs; below 0: it cannot be had
    std::vector<float> cost;
    std::vector<uint32_t> prev, seen;
    uint32_t round = 0;

    Maze(const Tech& t, int lo_, int hi_, int from_, int to_, int64_t width, const std::atomic<bool>* c) : tech(t), lo(lo_), hi(hi_), from(from_), to(to_), half(width / 2), cancel(c) {
        for (int m = lo; m <= hi; ++m) {
            int64_t p = std::max(half, int64_t(std::ceil(std::sqrt(double(t.metals[size_t(m)].minArea)) / 2)));  // a square with no wire on it is large enough by itself
            for (const int v : {m - 1, m})
                if (v >= lo && v < hi) p = std::max(p, t.vias[size_t(v)].cut / 2 + beyondCut(t.vias[size_t(v)]) + t.grid);
            pad.push_back(up(p, t.grid));
        }
    }
    int64_t clearance() const {  // from anything to the middle of a wire or a via
        int64_t s = 0;
        for (int m = lo; m <= hi; ++m) s = std::max(s, spaceOf(tech, m, 2 * pad[size_t(m - lo)], INT64_MAX) + pad[size_t(m - lo)]);
        return up(s, tech.grid);
    }
    size_t place(int m, size_t x, size_t y) const { return (size_t(m - lo) * ny + y) * nx + x; }
    void ready() {
        for (auto* v : {&xs, &ys}) std::sort(v->begin(), v->end()), v->erase(std::unique(v->begin(), v->end()), v->end());
        nx = xs.size(), ny = ys.size(), nodes = size_t(hi - lo + 1) * nx * ny;
        for (int k = 0; k < 4; ++k) owner[k].assign(nodes, 0), used[k].assign(nodes, 0), worn[k].assign(nodes, 0);
        over.assign(nx * ny, 1);
        cost.resize(nodes), prev.resize(nodes), seen.assign(nodes, 0);
    }
    size_t indexOf(const std::vector<int64_t>& v, int64_t c) const { return size_t(std::lower_bound(v.begin(), v.end(), c) - v.begin()); }

    // Every place, piece and via that would come too close to a rectangle
    template <class F> void each(const Metal& p, F f) const {
        const auto span = [](const std::vector<int64_t>& v, int64_t a, int64_t b) {  // strictly between
            return std::pair{size_t(std::upper_bound(v.begin(), v.end(), a) - v.begin()), size_t(std::lower_bound(v.begin(), v.end(), b) - v.begin())};
        };
        const auto fill = [&](int map, int m, const Rect& r, int64_t bx, int64_t by, size_t backX, size_t backY) {
            auto [x0, x1] = span(xs, r.x0 - bx, r.x1 + bx);
            auto [y0, y1] = span(ys, r.y0 - by, r.y1 + by);
            // a piece of a line reaches to the next one: that before the first counts too, and where none is within, the one across
            if (backX) x0 = x0 ? x0 - 1 : 0, x1 = std::min(x1, nx - 1);
            if (backY) y0 = y0 ? y0 - 1 : 0, y1 = std::min(y1, ny - 1);
            for (size_t y = y0; y < y1; ++y) for (size_t x = x0; x < x1; ++x) f(map, place(m, x, y));
        };
        if (p.cut) {
            if (p.index < lo || p.index >= hi) return;
            const int64_t s = pad[size_t(p.index - lo)] + tech.vias[size_t(p.index)].space;
            return fill(kUp, p.index, p.r, s, s, 0, 0);
        }
        if (p.index < lo || p.index > hi) return;
        const int64_t s = spaceOf(tech, p.index, 2 * half, widthOf(p.r)), q = pad[size_t(p.index - lo)], s2 = spaceOf(tech, p.index, 2 * q, widthOf(p.r));
        fill(kNode, p.index, p.r, half + s, half + s, 0, 0);
        fill(kEast, p.index, p.r, s, half + s, 1, 0);
        fill(kNorth, p.index, p.r, half + s, s, 0, 1);
        if (p.index < hi) fill(kUp, p.index, p.r, q + s2, q + s2, 0, 0);
        if (p.index > lo) fill(kUp, p.index - 1, p.r, q + s2, q + s2, 0, 0);
    }
    void put(const Metal& p) {
        const int16_t who = p.cut || p.net < 1 ? int16_t(-1) : int16_t(p.net);  // cuts keep apart whoever's they are
        each(p, [&](int map, size_t at) { int16_t& o = owner[map][at]; o = !o || o == who ? who : int16_t(-1); });
    }
    void lay(const Way& w, int by) {
        for (const Metal& p : w.shapes)
            if (!p.cut) each(p, [&](int map, size_t at) { used[map][at] = uint8_t(used[map][at] + by); });  // ponytail: 255 nets over one place, far beyond any
    }
    bool shares(const Way& w) const { return std::any_of(w.path.begin(), w.path.end(), [&](const Element& e) { return used[e.map][e.at] > 0; }); }

    bool pay(int net, int map, size_t at, float& c) const {
        const int16_t o = owner[map][at];
        if (o && o != net) return false;
        if (used[map][at] && share < 0) return false;
        c += float(40 * half) * (float(used[map][at]) * std::max(0.f, share) + 0.5f * float(worn[map][at]));
        return true;
    }

    // All groups of a net's ports joined, each by the shortest way from what is joined so far
    bool join(Job& job) {
        job.way = {};
        const size_t groups = job.names.size();
        std::vector<int> parent(groups);
        std::iota(parent.begin(), parent.end(), 0);
        cost.resize(std::max(cost.size(), nodes + job.ports.size())), prev.resize(cost.size()), seen.resize(cost.size(), 0);
        std::unordered_map<size_t, std::vector<uint32_t>> at;  // place -> the ports there
        struct Spot { size_t x, y; };
        std::vector<Spot> spot;
        for (size_t k = 0; k < job.ports.size(); ++k) {
            const Port& p = job.ports[k];
            spot.push_back({indexOf(xs, p.x), indexOf(ys, p.y)});
            at[place(p.m, spot[k].x, spot[k].y)].push_back(uint32_t(k));
        }
        std::vector<uint32_t> tree;   // places joined
        std::set<uint32_t> drawn;     // ports used
        const size_t layer = nx * ny;
        const float viaCost = float(10 * pad[0]);
        for (;;) {
            const int here = parent[0];
            Rect aim{INT64_MAX, INT64_MAX, INT64_MIN, INT64_MIN};
            for (const Port& p : job.ports)
                if (parent[size_t(p.group)] != here) aim = {std::min(aim.x0, p.x), std::min(aim.y0, p.y), std::max(aim.x1, p.x), std::max(aim.y1, p.y)};
            const auto lone = std::find_if(parent.begin(), parent.end(), [&](int g) { return g != here; });
            if (lone == parent.end()) return true;
            if (aim.x0 > aim.x1) return job.why = "nothing can come near " + job.names[size_t(lone - parent.begin())], false;
            if (!++round) std::fill(seen.begin(), seen.end(), 0), round = 1;
            using Entry = std::pair<float, uint32_t>;
            std::priority_queue<Entry, std::vector<Entry>, std::greater<>> queue;
            const auto where = [&](uint32_t id) { return id >= nodes ? place(job.ports[id - nodes].m, spot[id - nodes].x, spot[id - nodes].y) : size_t(id); };
            const auto ahead = [&](uint32_t id) {
                const size_t n = where(id) % layer;
                const int64_t x = xs[n % nx], y = ys[n / nx];
                return float(gap(x, x, aim.x0, aim.x1) + gap(y, y, aim.y0, aim.y1));
            };
            const auto reach = [&](uint32_t id, float c, uint32_t by) {
                if (seen[id] == round && cost[id] <= c) return;
                seen[id] = round, cost[id] = c, prev[id] = by;
                queue.push({c + ahead(id), id});
            };
            for (size_t k = 0; k < job.ports.size(); ++k) if (parent[size_t(job.ports[k].group)] == here) reach(uint32_t(nodes + k), job.ports[k].price, UINT32_MAX);
            for (const uint32_t n : tree) {
                reach(n, 0, UINT32_MAX);
                if (const auto ports = at.find(n); ports != at.end())
                    for (const uint32_t k : ports->second) if (parent[size_t(job.ports[k].group)] != here && !job.ports[k].axis) reach(uint32_t(nodes + k), 0, n);
            }
            uint32_t found = UINT32_MAX;
            size_t steps = 0;
            while (!queue.empty()) {
                const auto [estimate, id] = queue.top();
                queue.pop();
                if (estimate > cost[id] + ahead(id) + 1.f) continue;
                if (id >= nodes && parent[size_t(job.ports[id - nodes].group)] != here) {
                    found = id;
                    break;
                }
                if (!(++steps & 0xffff) && cancel && *cancel) throw std::runtime_error("stopped");
                const size_t n = where(id), x = n % layer % nx, y = n % layer / nx;
                const int m = lo + int(n / layer), axis = id >= nodes ? job.ports[id - nodes].axis : 0;
                // one step: over a piece of a line or through a via, onto a place or into a port there
                const auto go = [&](int map, size_t piece, size_t next, float price, int along) {
                    float c = cost[id] + price;
                    if (!pay(job.net, map, piece, c)) return;
                    if (const auto ports = at.find(next); ports != at.end())
                        for (const uint32_t k : ports->second) {
                            const Port& p = job.ports[k];
                            float in = c;
                            if (parent[size_t(p.group)] == here || (p.axis && p.axis != along) || (!p.axis && along && !pay(job.net, kNode, next, in))) continue;
                            reach(uint32_t(nodes + k), in + p.price, id);
                        }
                    if (along && !pay(job.net, kNode, next, c)) return;
                    reach(uint32_t(next), c, id);
                };
                if (m >= from && m <= to) {
                    // even metals along x, odd ones along y, by habit: two wires that cross are then on two metals
                    const float ax = float(over[n % layer]) * (m % 2 ? 2.f : 1.f), ay = float(over[n % layer]) * (m % 2 ? 1.f : 2.f);
                    if (axis != 2 && x + 1 < nx) go(kEast, n, n + 1, ax * float(xs[x + 1] - xs[x]), 1);
                    if (axis != 2 && x > 0) go(kEast, n - 1, n - 1, ax * float(xs[x] - xs[x - 1]), 1);
                    if (axis != 1 && y + 1 < ny) go(kNorth, n, n + nx, ay * float(ys[y + 1] - ys[y]), 2);
                    if (axis != 1 && y > 0) go(kNorth, n - nx, n - nx, ay * float(ys[y] - ys[y - 1]), 2);
                }
                if (axis) continue;
                if (m < hi) go(kUp, n, n + layer, viaCost, 0);
                if (m > lo) go(kUp, n - layer, n - layer, viaCost, 0);
            }
            if (found == UINT32_MAX) return job.why = "there is no way from " + job.names[0] + " to " + job.names[size_t(lone - parent.begin())], false;
            std::vector<uint32_t> way{found};
            while (prev[way.back()] != UINT32_MAX) way.push_back(prev[way.back()]);
            std::reverse(way.begin(), way.end());
            draw(job, way, [&](uint32_t id) { return where(id); });
            for (const uint32_t id : {way.front(), way.back()})
                if (id >= nodes && drawn.insert(id).second) job.way.shapes.insert(job.way.shapes.end(), job.ports[id - nodes].shapes.begin(), job.ports[id - nodes].shapes.end());
            for (const uint32_t id : way) if (id < nodes) tree.push_back(id);
            const int joined = parent[size_t(job.ports[found - nodes].group)];
            for (int& g : parent) if (g == joined) g = here;
        }
    }

    template <class F> void draw(Job& job, const std::vector<uint32_t>& way, F where) {
        const size_t layer = nx * ny;
        const auto end = [&](size_t k) { return way[k] >= nodes && job.ports[way[k] - nodes].axis ? job.ports[way[k] - nodes].end : half; };
        const auto metal = [&](size_t n) { return lo + int(n / layer); };
        for (size_t k = 0; k + 1 < way.size();) {
            const size_t a = where(way[k]), b = where(way[k + 1]);
            if (a == b) {
                ++k;
                continue;
            }
            const int64_t ax = xs[a % layer % nx], ay = ys[a % layer / nx];
            if (metal(a) != metal(b)) {
                const int v = std::min(metal(a), metal(b));
                const int64_t low = pad[size_t(v - lo)], high = pad[size_t(v + 1 - lo)];
                job.way.shapes.push_back({false, v, about(ax, ay, low), job.net});
                job.way.shapes.push_back({false, v + 1, about(ax, ay, high), job.net});
                cutsIn(tech, v, about(ax, ay, std::min(low, high)), job.net, job.way.shapes);
                job.way.path.push_back({kUp, uint32_t(std::min(a, b))});
                ++k;
                continue;
            }
            const auto stride = int64_t(b) - int64_t(a);
            size_t last = k + 1;
            while (last + 1 < way.size() && int64_t(where(way[last + 1])) - int64_t(where(way[last])) == stride) ++last;
            const bool alongX = std::abs(stride) == 1 && nx > 1;
            for (size_t j = k; j <= last; ++j) {
                const size_t n = where(way[j]);
                if (j < last) job.way.path.push_back({uint8_t(alongX ? kEast : kNorth), uint32_t(std::min(n, where(way[j + 1])))});
                if (way[j] < nodes || !job.ports[way[j] - nodes].axis) job.way.path.push_back({kNode, uint32_t(n)});
            }
            const size_t c = where(way[last]);
            const int64_t cx = xs[c % layer % nx], cy = ys[c % layer / nx], ea = end(k), ec = end(last);
            Rect r = alongX ? Rect{std::min(ax - ea, cx - ec), ay - half, std::max(ax + ea, cx + ec), ay + half} : Rect{ax - half, std::min(ay - ea, cy - ec), ax + half, std::max(ay + ea, cy + ec)};
            job.way.shapes.push_back({false, metal(a), r, job.net});
            job.way.length += double(std::abs(cx - ax) + std::abs(cy - ay));
            k = last;
        }
    }

    // All of them, laid until none is on another's place
    void lay(std::vector<Job>& jobs) {
        std::vector<size_t> order(jobs.size());
        std::iota(order.begin(), order.end(), size_t(0));
        std::vector<int64_t> size;
        for (const Job& j : jobs) {
            Rect b{INT64_MAX, INT64_MAX, INT64_MIN, INT64_MIN};
            for (const Port& p : j.ports) b = {std::min(b.x0, p.x), std::min(b.y0, p.y), std::max(b.x1, p.x), std::max(b.y1, p.y)};
            size.push_back(j.ports.empty() ? 0 : b.x1 - b.x0 + b.y1 - b.y0);
        }
        std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return size[a] < size[b]; });
        const auto shared = [&](Job& j) {
            lay(j.way, -1);
            const bool any = shares(j.way);
            if (any) for (const Element& e : j.way.path) if (used[e.map][e.at]) worn[e.map][e.at] = uint8_t(std::min(250, worn[e.map][e.at] + 1));
            lay(j.way, 1);
            return any;
        };
        std::set<size_t> again(order.begin(), order.end());
        share = 0.5f;
        for (int turn = 0; turn < 40 && !again.empty(); ++turn, share *= 1.5f) {
            for (const size_t k : order) {
                if (!again.count(k)) continue;
                if (turn) lay(jobs[k].way, -1);
                jobs[k].ok = join(jobs[k]);
                if (!jobs[k].ok) jobs[k].way = {};
                lay(jobs[k].way, 1);
            }
            again.clear();
            for (const size_t k : order) if (jobs[k].ok && shared(jobs[k])) again.insert(k);
        }
        // Those that never gave way: the shortest stay, and the others take what is left
        share = -1;
        for (const size_t k : std::vector<size_t>(again.rbegin(), again.rend())) lay(jobs[k].way, -1), jobs[k].way = {};
        for (const size_t k : order) {
            if (!again.count(k)) continue;
            jobs[k].ok = join(jobs[k]);
            if (!jobs[k].ok) jobs[k].way = {}, jobs[k].why += " beside the others' wires";
            lay(jobs[k].way, 1);
        }
    }
};

struct Router {
    const Tech& tech;
    const ChipPlan& plan;
    std::vector<Metal> fixed;             // with whose they are, by number: a net's place in plan.nets and one more; -1 no net's
    std::vector<Rect> boxes;              // the blocks'
    std::vector<std::vector<int>> group;  // by net, by terminal: those with one number are joined

    int64_t signal() const { return plan.wires.signal; }
    int64_t supply() const { return plan.wires.supply; }

    bool clear(const Metal& p, bool inBlock = false) const {  // of all that is another's
        if (p.cut) {
            const TechVia& v = tech.vias[size_t(p.index)];
            const int64_t s = std::max(v.space, v.arraySpace);
            return std::none_of(fixed.begin(), fixed.end(), [&](const Metal& o) {
                return o.cut && o.index == p.index && gap(p.r.x0, p.r.x1, o.r.x0, o.r.x1) < s && gap(p.r.y0, p.r.y1, o.r.y0, o.r.y1) < s;
            });
        }
        const int64_t w = widthOf(p.r);
        for (const Metal& o : fixed) {
            if (o.cut || o.index != p.index || (o.net == p.net && p.net > 0)) continue;
            const int64_t s = spaceOf(tech, p.index, w, widthOf(o.r));
            if (gap(p.r.x0, p.r.x1, o.r.x0, o.r.x1) < s && gap(p.r.y0, p.r.y1, o.r.y0, o.r.y1) < s) return false;
        }
        return inBlock || std::none_of(boxes.begin(), boxes.end(), [&](const Rect& b) { return overlap(grown(b, spaceOf(tech, p.index, w, INT64_MAX)), p.r); });
    }
    bool clear(const std::vector<Metal>& shapes, bool inBlock = false) const { return std::all_of(shapes.begin(), shapes.end(), [&](const Metal& p) { return clear(p, inBlock); }); }

    // What a net's own shapes would break among themselves: cuts of two vias that overlap, of which some go; and gaps too narrow between two sides, which are filled
    void tidy(std::vector<Metal>& shapes, int net) const {
        std::vector<Metal> out, metal;
        for (const Metal& p : fixed) if (p.net == net && !p.cut) metal.push_back(p);
        const size_t had = metal.size();
        for (const Metal& p : shapes) {
            if (!p.cut) metal.push_back(p);
            else if (const int64_t s = tech.vias[size_t(p.index)].space; std::none_of(out.begin(), out.end(), [&](const Metal& o) { return o.index == p.index && gap(p.r.x0, p.r.x1, o.r.x0, o.r.x1) < s && gap(p.r.y0, p.r.y1, o.r.y0, o.r.y1) < s; })) out.push_back(p);
        }
        for (size_t a = had; a < metal.size() && metal.size() < had + 4 * shapes.size() + 100; ++a)
            for (size_t b = 0; b < metal.size(); ++b) {
                const Metal x = metal[a], y = metal[b];
                if (a == b || x.index != y.index) continue;
                const int64_t dx = gap(x.r.x0, x.r.x1, y.r.x0, y.r.x1), dy = gap(x.r.y0, x.r.y1, y.r.y0, y.r.y1), least = tech.metals[size_t(x.index)].minWidth;
                if ((dx > 0) == (dy > 0) || std::max(dx, dy) >= spaceOf(tech, x.index, widthOf(x.r), widthOf(y.r))) continue;
                Metal f{false, x.index, dx ? Rect{std::min(x.r.x1, y.r.x1), std::max(x.r.y0, y.r.y0), std::max(x.r.x0, y.r.x0), std::min(x.r.y1, y.r.y1)}
                                           : Rect{std::max(x.r.x0, y.r.x0), std::min(x.r.y1, y.r.y1), std::min(x.r.x1, y.r.x1), std::max(x.r.y0, y.r.y0)}, net};
                for (const auto& [lo, hi] : {std::pair{&f.r.x0, &f.r.x1}, {&f.r.y0, &f.r.y1}})  // no narrower than a wire itself: over the two, or on along them
                    if (const int64_t lack = least - (*hi - *lo); lack > 0) *lo -= up(lack / 2 + 1, tech.grid), *hi += up(lack / 2 + 1, tech.grid);
                const auto holds = [&](const Metal& m) { return m.index == f.index && m.r.x0 <= f.r.x0 && m.r.y0 <= f.r.y0 && m.r.x1 >= f.r.x1 && m.r.y1 >= f.r.y1; };
                if (std::none_of(metal.begin(), metal.end(), holds) && clear(f, true)) metal.push_back(f);
            }
        out.insert(out.end(), metal.begin() + long(had), metal.end());
        shapes = std::move(out);
    }

    static bool alongY(int side) { return side == 0 || side == 2; }  // the way out of that side
    static int outward(int side) { return side == 0 || side == 3 ? -1 : 1; }
    // From inside a pin at a cell's edge, straight out to `to`: `width` of it, about `middle`
    Metal stub(const ChipPort& p, int net, int64_t middle, int64_t width, int64_t to, int64_t in) const {
        const Rect& r = p.r;
        if (alongY(p.side)) {
            const int64_t start = p.side == 0 ? std::min(r.y1, r.y0 + in) : std::max(r.y0, r.y1 - in);
            return {false, p.metal, width >= r.x1 - r.x0 ? Rect{r.x0, std::min(start, to), r.x1, std::max(start, to)} : Rect{middle - width / 2, std::min(start, to), middle + width / 2, std::max(start, to)}, net};
        }
        const int64_t start = p.side == 3 ? std::min(r.x1, r.x0 + in) : std::max(r.x0, r.x1 - in);
        return {false, p.metal, width >= r.y1 - r.y0 ? Rect{std::min(start, to), r.y0, std::max(start, to), r.y1} : Rect{std::min(start, to), middle - width / 2, std::max(start, to), middle + width / 2}, net};
    }
    static int64_t across(const ChipPort& p) { return alongY(p.side) ? p.r.x1 - p.r.x0 : p.r.y1 - p.r.y0; }  // a pin's width, along its cell's edge
    int64_t middleOf(const ChipPort& p) const { return down(alongY(p.side) ? (p.r.x0 + p.r.x1) / 2 : (p.r.y0 + p.r.y1) / 2, tech.grid); }

    // A pin as a signal's wire reaches it: just outside its cell at the end of a stub, or in its middle
    Port escape(const ChipPort& p, int net, int group_, int64_t clearance) const {
        Port o;
        o.group = group_, o.m = p.metal, o.end = signal() / 2;
        if (p.side < 0) return o.x = down((p.r.x0 + p.r.x1) / 2, tech.grid), o.y = down((p.r.y0 + p.r.y1) / 2, tech.grid), o;
        const int64_t c = middleOf(p), to = p.edge + outward(p.side) * clearance;
        o.shapes.push_back(stub(p, net, c, signal(), to, 4 * signal()));
        (alongY(p.side) ? o.x : o.y) = c, (alongY(p.side) ? o.y : o.x) = to;
        return o;
    }
    // Those of a terminal's ports that wires of these metals reach without a via, if it has any
    static std::vector<ChipPort> within(const ChipTerminal& t, int from, int to) {
        std::vector<ChipPort> some;
        for (const ChipPort& p : t.ports) if (p.metal >= from && p.metal <= to) some.push_back(p);
        return some.empty() ? t.ports : some;
    }
    std::vector<int64_t> tracks(int64_t a, int64_t b, int64_t pitch, const std::vector<int64_t>& through, int64_t apart) const {  // even ones, but where a line is needed
        std::vector<int64_t> out = through;
        std::sort(out.begin(), out.end());
        const std::vector<int64_t> pins = out;
        for (int64_t at = up(a, tech.grid); at <= b; at += pitch) {
            const auto next = std::lower_bound(pins.begin(), pins.end(), at);
            if ((next == pins.end() || *next - at >= apart || *next == at) && (next == pins.begin() || at - *std::prev(next) >= apart)) out.push_back(at);
        }
        out.erase(std::remove_if(out.begin(), out.end(), [&](int64_t v) { return v < a || v > b; }), out.end());
        return out;
    }

    void start();
    void broad(ChipRouted& out, std::vector<std::vector<size_t>>& small, std::vector<ChipWired>& wired);
    void thin(ChipRouted& out, const std::vector<std::vector<size_t>>& small, std::vector<ChipWired>& wired);
};

// Whose the metal is that is there, and which terminals it joins already
void Router::start() {
    std::vector<Metal> all = plan.drawn;
    struct Pin { int net; size_t terminal; };
    std::vector<Pin> pins;
    for (size_t n = 0; n < plan.nets.size(); ++n)
        for (size_t t = 0; t < plan.nets[n].terminals.size(); ++t)
            for (const ChipPort& p : plan.nets[n].terminals[t].ports) all.push_back({false, p.metal, p.r, int(n) + 1}), pins.push_back({int(n) + 1, t});
    group.resize(plan.nets.size());
    for (size_t n = 0; n < group.size(); ++n) group[n].resize(plan.nets[n].terminals.size()), std::iota(group[n].begin(), group[n].end(), 0);
    if (!plan.drawn.empty()) {  // (pins alone join nothing)
        const std::vector<size_t> joined = joinedMetal(tech, all);
        std::map<size_t, Pin> first;
        for (size_t k = 0; k < pins.size(); ++k) {
            const auto [it, fresh] = first.emplace(joined[plan.drawn.size() + k], pins[k]);
            if (fresh) continue;
            if (it->second.net != pins[k].net)
                throw std::invalid_argument("wires that are there already join " + plan.nets[size_t(it->second.net - 1)].name + " to " + plan.nets[size_t(pins[k].net - 1)].name + ": take them out first");
            std::vector<int>& g = group[size_t(pins[k].net - 1)];
            const int from = g[pins[k].terminal], to = g[it->second.terminal];
            for (int& v : g) if (v == from) v = to;
        }
        for (size_t k = 0; k < plan.drawn.size(); ++k) {
            const auto whose = first.find(joined[k]);
            all[k].net = whose == first.end() ? -1 : whose->second.net;
        }
    }
    fixed = std::move(all);
    fixed.insert(fixed.end(), plan.others.begin(), plan.others.end());
    for (const ChipBlock& b : plan.blocks) {
        boxes.push_back(b.box);
        std::vector<const Metal*> own;
        for (size_t k = plan.drawn.size(); k < plan.drawn.size() + pins.size(); ++k) if (overlap(fixed[k].r, b.box)) own.push_back(&fixed[k]);
        std::vector<Metal> metal = b.metal;
        for (Metal& p : metal) {
            p.net = -1;
            for (const Metal* o : own) if (!p.cut && o->index == p.index && touching(o->r, p.r)) p.net = o->net;
        }
        fixed.insert(fixed.end(), metal.begin(), metal.end());
    }
}

// Each supply's rails, rings and wide pins on the thick metals; small: by net, the terminals that are left to a signal's wire
void Router::broad(ChipRouted& out, std::vector<std::vector<size_t>>& small, std::vector<ChipWired>& wired) {
    const ChipWires& w = plan.wires;
    const int64_t W = supply(), half = W / 2;
    Maze maze(tech, w.supplyFrom, w.supplyTo, w.supplyFrom, w.supplyTo, W, plan.cancel);
    int64_t apart = 0;
    for (int m = std::min(w.signalFrom, w.supplyFrom); m <= w.supplyTo; ++m) apart = std::max(apart, spaceOf(tech, m, W, W));
    apart = up(apart, tech.grid);
    const int64_t away = apart + half;  // of a wire's middle from an edge
    const Rect room = grown(plan.core, -away);
    if (room.x0 > room.x1 || room.y0 > room.y1) throw std::invalid_argument("there is no room between the pads for a supply's wire");
    // A pin at an edge is kept free as far as a signal needs to leave it
    const int64_t leave = up(4 * (signal() + tech.metals[size_t(w.signalFrom)].minSpace) + 2 * apart, tech.grid);
    std::vector<Metal> ways;
    for (size_t n = 0; n < plan.nets.size(); ++n)
        for (const ChipTerminal& t : plan.nets[n].terminals)
            for (const ChipPort& p : t.ports)
                if (p.side >= 0 && across(p) < 4 * signal()) ways.push_back({false, p.metal, grown(stub(p, int(n) + 1, middleOf(p), across(p), p.edge + outward(p.side) * leave, 0).r, signal()), int(n) + 1});

    std::vector<int64_t> xs, ys;
    struct Landing { int64_t x, y, half; std::vector<Metal> shapes; std::vector<std::string> for_; };
    std::vector<std::vector<Landing>> landings(plan.nets.size());
    std::vector<std::string> trouble(plan.nets.size());
    const auto isBroad = [&](const ChipPort& p) {
        return p.side >= 0 ? across(p) >= 4 * signal() : widthOf(p.r) >= std::max(W / 4, tech.metals[size_t(std::clamp(p.metal, w.supplyFrom, w.supplyTo))].minWidth);
    };
    const auto land = [&](size_t n, const ChipTerminal& t) {  // a square of vias near a small pin
        const int net = int(n) + 1;
        std::vector<Port> exits;
        for (const ChipPort& p : within(t, w.signalFrom, w.signalTo)) if (Port o = escape(p, net, 0, apart + signal()); clear(o.shapes, true)) exits.push_back(o);
        if (exits.empty()) return trouble[n] = t.name + " cannot be reached: other metal is in the way out of it", false;
        const Port q = exits.front();
        for (Landing& l : landings[n]) if (std::abs(l.x - q.x) + std::abs(l.y - q.y) <= 3 * W) return l.for_.push_back(t.name), true;
        for (const int64_t h : {half, up(half / 2, tech.grid)}) {
            const int64_t step = up(W / 8, tech.grid);
            Landing best{0, 0, h, {}, {t.name}};
            int64_t least = INT64_MAX;
            for (int64_t dx = -5 * W; dx <= 5 * W; dx += step)
                for (int64_t dy = -5 * W; dy <= 5 * W; dy += step) {
                    const int64_t x = down(q.x + dx, tech.grid), y = down(q.y + dy, tech.grid), far = std::abs(dx) + std::abs(dy);
                    if (far >= least || x < room.x0 || x > room.x1 || y < room.y0 || y > room.y1) continue;
                    const Rect r = about(x, y, h);
                    if (std::any_of(ways.begin(), ways.end(), [&](const Metal& o) { return overlap(o.r, grown(r, tech.metals[size_t(w.signalFrom)].minSpace)); })) continue;
                    std::vector<Metal> shapes;
                    if (!stack(tech, std::min(w.signalFrom, w.supplyFrom), w.supplyFrom, r, net, shapes) || !clear(shapes)) continue;
                    // and with room for its supply's wire to come
                    if (!clear(Metal{false, w.supplyFrom, about(x, y, half), net})) continue;
                    least = far, best.x = x, best.y = y, best.shapes = std::move(shapes);
                }
            if (least == INT64_MAX) continue;
            fixed.insert(fixed.end(), best.shapes.begin(), best.shapes.end());
            xs.push_back(best.x), ys.push_back(best.y);
            landings[n].push_back(std::move(best));
            return true;
        }
        return false;
    };
    // The ports of a broad terminal, wherever a line of the maze meets it
    const auto portsOf = [&](size_t n, const ChipTerminal& t, int g, std::vector<Port>& ports) {
        const int net = int(n) + 1;
        const size_t had = ports.size();
        for (const ChipPort& p : t.ports) {
            if (!isBroad(p)) continue;
            const int target = std::clamp(p.metal, w.supplyFrom, w.supplyTo);
            if (p.side >= 0) {
                const bool y = alongY(p.side);
                const int64_t to = p.edge + outward(p.side) * away, wide = down(std::min(W, across(p)), 2 * tech.grid), a = y ? p.r.x0 : p.r.y0, b = y ? p.r.x1 : p.r.y1;
                for (const int64_t c : y ? maze.xs : maze.ys) {
                    if (c - wide / 2 < a || c + wide / 2 > b) continue;
                    Port o;
                    o.group = g, o.m = target, o.end = half;
                    (y ? o.x : o.y) = c, (y ? o.y : o.x) = to;
                    if (o.x < room.x0 || o.x > room.x1 || o.y < room.y0 || o.y > room.y1) continue;
                    Metal strap = stub(p, net, c, wide, to, half);
                    if (wide >= b - a) (y ? strap.r.x0 : strap.r.y0) = a, (y ? strap.r.x1 : strap.r.y1) = b;
                    if (!clear(strap, true)) continue;
                    if (target != p.metal && (!stack(tech, std::min(target, p.metal), std::max(target, p.metal), about(o.x, o.y, half), net, o.shapes) || !clear(o.shapes))) continue;
                    if (std::any_of(ways.begin(), ways.end(), [&](const Metal& x) { return x.net != net && overlap(x.r, about(o.x, o.y, half)); })) continue;
                    o.shapes.push_back(strap);
                    o.price = float(2 * W * std::abs(target - p.metal)) + float(4 * W) * float(W - wide) / float(wide);  // few vias, and all of its width
                    ports.push_back(o);
                }
                continue;
            }
            // Inside: a wire over it on one of the thick metals, across it, and cuts where the two meet
            const bool tall = p.r.y1 - p.r.y0 >= p.r.x1 - p.r.x0;
            const int64_t middle = down(tall ? (p.r.x0 + p.r.x1) / 2 : (p.r.y0 + p.r.y1) / 2, tech.grid), a = tall ? p.r.y0 : p.r.x0, b = tall ? p.r.y1 : p.r.x1;
            for (const int64_t c : tall ? maze.ys : maze.xs) {
                if (c - half < a || c + half > b) continue;
                for (int m = w.supplyFrom; m <= w.supplyTo; ++m) {
                    Port o;
                    o.group = g, o.m = m, o.axis = tall ? 1 : 2, o.end = tall ? std::min(middle - p.r.x0, p.r.x1 - middle) : std::min(middle - p.r.y0, p.r.y1 - middle);
                    (tall ? o.x : o.y) = middle, (tall ? o.y : o.x) = c;
                    const Rect meet = tall ? Rect{p.r.x0, c - half, p.r.x1, c + half} : Rect{c - half, p.r.y0, c + half, p.r.y1};
                    if (m != p.metal && (!stack(tech, std::min(m, p.metal), std::max(m, p.metal), meet, net, o.shapes) || !clear(o.shapes, true))) continue;
                    ports.push_back(o);
                }
            }
        }
        return ports.size() > had;
    };
    const auto lines = [&] {
        maze.xs = tracks(room.x0, room.x1, up(half, tech.grid), xs, 1), maze.ys = tracks(room.y0, room.y1, up(half, tech.grid), ys, 1);
        for (auto* v : {&maze.xs, &maze.ys}) std::sort(v->begin(), v->end()), v->erase(std::unique(v->begin(), v->end()), v->end());
    };
    // Lines through every broad pin's middle, and outside those at an edge
    std::vector<std::vector<char>> wide(plan.nets.size());
    for (size_t n = 0; n < plan.nets.size(); ++n) {
        if (!plan.nets[n].supply) continue;
        for (const ChipTerminal& t : plan.nets[n].terminals)
            for (const ChipPort& p : t.ports) {
                if (!isBroad(p)) continue;
                const int64_t mx = down((p.r.x0 + p.r.x1) / 2, tech.grid), my = down((p.r.y0 + p.r.y1) / 2, tech.grid), to = p.edge + outward(p.side) * away;
                if (p.side < 0) (p.r.y1 - p.r.y0 >= p.r.x1 - p.r.x0 ? xs : ys).push_back(p.r.y1 - p.r.y0 >= p.r.x1 - p.r.x0 ? mx : my);
                else (alongY(p.side) ? ys : xs).push_back(to), (alongY(p.side) ? xs : ys).push_back(alongY(p.side) ? mx : my);
            }
    }
    lines();
    for (size_t n = 0; n < plan.nets.size(); ++n) {
        if (!plan.nets[n].supply) continue;
        for (size_t t = 0; t < plan.nets[n].terminals.size(); ++t) {
            std::vector<Port> some;
            wide[n].push_back(portsOf(n, plan.nets[n].terminals[t], 0, some));
        }
    }
    for (size_t n = 0; n < plan.nets.size(); ++n) {
        if (!plan.nets[n].supply || std::set<int>(group[n].begin(), group[n].end()).size() < 2) continue;
        for (size_t t = 0; t < wide[n].size() && trouble[n].empty(); ++t) {
            if (wide[n][t]) continue;
            small[n].push_back(t);
            if (!land(n, plan.nets[n].terminals[t]) && trouble[n].empty()) trouble[n] = "there is no room beside " + plan.nets[n].terminals[t].name + " for a square of vias, " + QString::number(double(W) * tech.metersPerDbu * 1e6 / 2).toStdString() + " um a side";
        }
    }
    lines();
    maze.ready();
    for (const Metal& p : fixed) maze.put(p);
    for (const Rect& b : boxes)
        for (size_t y = 0; y < maze.ny; ++y)
            for (size_t x = 0; x < maze.nx; ++x)
                if (maze.xs[x] > b.x0 && maze.xs[x] < b.x1 && maze.ys[y] > b.y0 && maze.ys[y] < b.y1) maze.over[y * maze.nx + x] = 4;
    std::vector<Job> jobs;
    for (size_t n = 0; n < plan.nets.size(); ++n) {
        if (!plan.nets[n].supply || std::set<int>(group[n].begin(), group[n].end()).size() < 2) continue;
        if (!trouble[n].empty()) {
            out.failed.push_back({plan.nets[n].name, trouble[n]});
            small[n].clear();
            continue;
        }
        Job j;
        j.net = int(n) + 1;
        std::map<int, int> seat;  // terminals joined already are one group
        for (size_t t = 0; t < wide[n].size(); ++t) {
            if (!wide[n][t]) continue;
            const auto [it, fresh] = seat.emplace(group[n][t], int(j.names.size()));
            if (fresh) j.names.push_back(plan.nets[n].terminals[t].name);
            portsOf(n, plan.nets[n].terminals[t], it->second, j.ports);
        }
        for (const Landing& l : landings[n]) {
            Port o;
            o.group = int(j.names.size()), o.m = w.supplyFrom, o.x = l.x, o.y = l.y, o.end = half;
            j.ports.push_back(o), j.names.push_back(l.for_.front());
        }
        jobs.push_back(std::move(j));
    }
    maze.lay(jobs);
    for (Job& j : jobs) {
        const size_t n = size_t(j.net - 1);
        if (!j.ok) {
            out.failed.push_back({plan.nets[n].name, j.why});
            small[n].clear();
            continue;
        }
        ChipWired& one = wired[n];
        one.width = one.least = W, one.um += j.way.length * tech.metersPerDbu * 1e6;
        for (const Landing& l : landings[n]) j.way.shapes.insert(j.way.shapes.begin(), l.shapes.begin(), l.shapes.end());
        tidy(j.way.shapes, j.net);
        for (const Metal& p : j.way.shapes) one.shapes.push_back(rectShape(p.cut ? tech.vias[size_t(p.index)].cutLayer : tech.metals[size_t(p.index)].layer, p.r));
        fixed.insert(fixed.end(), j.way.shapes.begin(), j.way.shapes.end());
    }
}

void Router::thin(ChipRouted& out, const std::vector<std::vector<size_t>>& small, std::vector<ChipWired>& wired) {
    const ChipWires& w = plan.wires;
    struct Asked { size_t net; std::vector<size_t> terminals; };
    std::vector<Asked> asked;
    int lo = w.signalFrom, hi = w.signalTo;
    for (size_t n = 0; n < plan.nets.size(); ++n) {
        Asked a{n, small[n]};
        if (!plan.nets[n].supply) {
            if (std::set<int>(group[n].begin(), group[n].end()).size() < 2) continue;
            for (size_t t = 0; t < plan.nets[n].terminals.size(); ++t) a.terminals.push_back(t);
        }
        if (a.terminals.empty()) continue;
        for (const size_t t : a.terminals) for (const ChipPort& p : within(plan.nets[n].terminals[t], w.signalFrom, w.signalTo)) lo = std::min(lo, p.metal), hi = std::max(hi, p.metal);
        asked.push_back(std::move(a));
    }
    if (asked.empty()) return;
    std::vector<Job> best;
    size_t missed = SIZE_MAX;
    // A track every three of the least steps; and where some net finds no way, on every step
    for (const int every : {3, 1}) {
        Maze maze(tech, lo, hi, w.signalFrom, w.signalTo, signal(), plan.cancel);
        const int64_t clearance = maze.clearance(), least = clearance + *std::max_element(maze.pad.begin(), maze.pad.end());
        const Rect room = grown(plan.core, -clearance);
        const int64_t pitch = up(std::max(every * least, std::max(room.x1 - room.x0, room.y1 - room.y0) / (every == 3 ? 700 : 1500)), tech.grid);
        std::vector<Job> jobs;
        std::vector<int64_t> xs, ys;
        for (const Asked& a : asked) {
            Job j;
            j.net = int(a.net) + 1;
            std::map<int, int> seat;
            if (plan.nets[a.net].supply) j.names.push_back(plan.nets[a.net].name + "'s wide wire"), seat[-1] = 0;
            for (const size_t t : a.terminals) {
                const ChipTerminal& term = plan.nets[a.net].terminals[t];
                const auto [it, fresh] = seat.emplace(group[a.net][t], int(j.names.size()));
                if (fresh) j.names.push_back(term.name);
                for (const ChipPort& p : within(term, w.signalFrom, w.signalTo)) {
                    const Port o = escape(p, j.net, it->second, clearance);
                    if (!clear(o.shapes, true)) continue;
                    j.ports.push_back(o);
                    xs.push_back(j.ports.back().x), ys.push_back(j.ports.back().y);
                }
            }
            jobs.push_back(std::move(j));
        }
        maze.xs = tracks(room.x0, room.x1, pitch, xs, least), maze.ys = tracks(room.y0, room.y1, pitch, ys, least);
        maze.ready();
        for (const Metal& p : fixed) maze.put(p);
        for (const ChipBlock& b : plan.blocks)
            if (!b.open) for (int m = lo; m <= hi; ++m) maze.put({false, m, b.box, -1});
        for (Job& j : jobs) {
            for (const Port& p : j.ports) for (const Metal& s : p.shapes) maze.put(s);
            if (!plan.nets[size_t(j.net - 1)].supply) continue;
            for (const Metal& p : fixed) {  // anywhere on its supply's own wires
                if (p.cut || p.net != j.net || p.index < w.signalFrom || p.index > w.signalTo) continue;
                const Rect in = grown(p.r, -signal() / 2);
                for (size_t y = maze.indexOf(maze.ys, in.y0); y < maze.ny && maze.ys[y] <= in.y1; ++y)
                    for (size_t x = maze.indexOf(maze.xs, in.x0); x < maze.nx && maze.xs[x] <= in.x1; ++x) {
                        Port o;
                        o.m = p.index, o.x = maze.xs[x], o.y = maze.ys[y], o.end = signal() / 2;
                        j.ports.push_back(o);
                    }
            }
        }
        for (Job& j : jobs)  // a pin outside the core, or on a line the core's edge left out
            for (const Port& p : j.ports)
                if (!std::binary_search(maze.xs.begin(), maze.xs.end(), p.x) || !std::binary_search(maze.ys.begin(), maze.ys.end(), p.y))
                    throw std::invalid_argument(j.names[size_t(p.group)] + " is too near the pads, or outside them, for a wire to reach it");
        maze.lay(jobs);
        const size_t open = size_t(std::count_if(jobs.begin(), jobs.end(), [](const Job& j) { return !j.ok; }));
        if (open < missed) missed = open, best = std::move(jobs);
        if (!open) break;
    }
    for (Job& j : best) {
        const size_t n = size_t(j.net - 1);
        if (!j.ok) {
            out.failed.push_back({plan.nets[n].name, j.why});
            wired[n] = {};
            continue;
        }
        tidy(j.way.shapes, j.net);
        ChipWired& one = wired[n];
        int64_t least = signal();
        for (const Metal& p : j.way.shapes) if (!p.cut) least = std::min(least, widthOf(p.r));
        if (!one.width) one.width = signal();
        one.least = one.least ? std::min(one.least, least) : least;
        one.um += j.way.length * tech.metersPerDbu * 1e6;
        for (const Metal& p : j.way.shapes) one.shapes.push_back(rectShape(p.cut ? tech.vias[size_t(p.index)].cutLayer : tech.metals[size_t(p.index)].layer, p.r));
    }
}

}  // namespace

ChipRouted routeChip(const Tech& tech, const ChipPlan& plan) {
    Router r{tech, plan, {}, {}, {}};
    ChipRouted out;
    r.start();
    std::vector<std::vector<size_t>> small(plan.nets.size());
    std::vector<ChipWired> wired(plan.nets.size());
    for (size_t n = 0; n < plan.nets.size(); ++n)
        if (std::set<int>(r.group[n].begin(), r.group[n].end()).size() < 2) out.already.push_back(plan.nets[n].name);
    r.broad(out, small, wired);
    r.thin(out, small, wired);
    for (size_t n = 0; n < plan.nets.size(); ++n)
        if (!wired[n].shapes.empty()) wired[n].name = plan.nets[n].name, out.nets.push_back(std::move(wired[n]));
    return out;
}

int64_t chipRoom(const Tech& tech, const ChipWires& w, int count) {
    const auto pitch = [&](int m, int64_t width) { return width + spaceOf(tech, m, width, width); };
    return up(3 * pitch(w.supplyTo, w.supply) + 5 * pitch(w.signalFrom, w.signal) * std::min(12, (count + 1) / 2), tech.grid);
}

}  // namespace layout
