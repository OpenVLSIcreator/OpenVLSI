#include "run_facts.h"
#include "flow/rudy.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <fstream>
#include <limits>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>

namespace flow {

const char* factsScript() {
    return R"TCL(set out [open facts.tsv w]
proc plain { s } { return [string map {"\\" ""} $s] }
proc say { args } { global out; puts $out [join $args "\t"] }
set b [ord::get_db_block]
set tech [ord::get_db_tech]
set u [$b getDbUnitsPerMicron]
proc um { v } { global u; return [format %.4f [expr { double($v) / $u }]] }
proc box { r } { return [list [um [$r xMin]] [um [$r yMin]] [um [$r xMax]] [um [$r yMax]]] }
say D {*}[box [$b getDieArea]]
say C {*}[box [$b getCoreArea]]
set routing {}
foreach l [$tech getLayers] {
  if { [$l getType] eq "ROUTING" } { lappend routing $l; say L [$l getName] [$l getDirection] [um [$l getPitch]] }
}
set grid [$b getGCellGrid]
if { $grid ne "NULL" } {
  set gx [$grid getGridX]
  set gy [$grid getGridY]
  set line {}
  foreach v $gx { lappend line [um $v] }
  say GX {*}$line
  set line {}
  foreach v $gy { lappend line [um $v] }
  say GY {*}$line
  set k 0
  foreach l $routing {
    for { set i 0 } { $i < [llength $gx] } { incr i } {
      for { set j 0 } { $j < [llength $gy] } { incr j } {
        set use [$grid getUsage $l $i $j]
        set cap [$grid getCapacity $l $i $j]
        if { $use > 0 || $cap > 0 } { say U $k $i $j $cap $use }
      }
    }
    incr k
  }
}
set nets [dict create]
set n 0
set decoder [odb::dbWireDecoder]
foreach net [$b getNets] {
  set name [$net getName]
  dict set nets $name $n
  say N [plain $name] [$net getSigType]
  set wire [$net getWire]
  if { $wire ne "NULL" } {
    $decoder begin $wire
    set layer ""
    set from {}
    while { 1 } {
      set op [$decoder next]
      if { $op == $::odb::dbWireDecoder_END_DECODE } { break }
      if { $op == $::odb::dbWireDecoder_PATH || $op == $::odb::dbWireDecoder_JUNCTION || $op == $::odb::dbWireDecoder_SHORT || $op == $::odb::dbWireDecoder_VWIRE } {
        set layer [[$decoder getLayer] getName]
        set from {}
      } elseif { $op == $::odb::dbWireDecoder_POINT || $op == $::odb::dbWireDecoder_POINT_EXT } {
        set at [lrange [$decoder getPoint] 0 1]
        if { [llength $from] } { say W $n $layer [um [lindex $from 0]] [um [lindex $from 1]] [um [lindex $at 0]] [um [lindex $at 1]] }
        set from $at
      } elseif { $op == $::odb::dbWireDecoder_VIA || $op == $::odb::dbWireDecoder_TECH_VIA } {
        set via [expr { $op == $::odb::dbWireDecoder_VIA ? [$decoder getVia] : [$decoder getTechVia] }]
        # the wire goes on on the via's other layer
        set top [[$via getTopLayer] getName]
        set layer [expr { $layer eq $top ? [[$via getBottomLayer] getName] : $top }]
      }
    }
  }
  incr n
}
set k 0
foreach i [$b getInsts] {
  set m [$i getMaster]
  set signal 0
  set pins {}
  foreach t [$i getITerms] {
    set type [$t getSigType]
    if { $type eq "POWER" || $type eq "GROUND" } { continue }
    incr signal
    set net [$t getNet]
    set r [$t getBBox]
    lappend pins [list P $k [[$t getMTerm] getName] [expr { $net eq "NULL" ? -1 : [dict get $nets [$net getName]] }] [$t getIoType] [um [expr { ([$r xMin] + [$r xMax]) / 2 }]] [um [expr { ([$r yMin] + [$r yMax]) / 2 }]]]
  }
  set kind [$m getName]
  if { ![info exists role($kind)] } {
    set role($kind) {}
    if { [$m isSequential] } { lappend role($kind) sequential }
    set cell [lindex [get_lib_cells -quiet */$kind] 0]
    if { $cell ne "" } {
      if { [get_property $cell is_buffer] } { lappend role($kind) buffer }
      if { [get_property $cell is_inverter] } { lappend role($kind) inverter }
    }
    if { [$m isBlock] } { lappend role($kind) macro }
  }
  say I [plain [$i getName]] $kind [$i getOrient] {*}[box [$i getBBox]] [join $role($kind) ,] $signal
  foreach p $pins { say {*}$p }
  incr k
}
foreach t [$b getBTerms] {
  set type [$t getSigType]
  if { $type eq "POWER" || $type eq "GROUND" } { continue }
  set net [$t getNet]
  set r [$t getBBox]
  say T [plain [$t getName]] [expr { $net eq "NULL" ? -1 : [dict get $nets [$net getName]] }] [$t getIoType] [um [expr { ([$r xMin] + [$r xMax]) / 2 }]] [um [expr { ([$r yMin] + [$r yMax]) / 2 }]]
}
# timing of every pin: without an update first OpenSTA crashes on an arrival
sta::worst_slack_cmd max
proc timing { pin name } {
  set line [list S [plain $name]]
  foreach what {slack_max slack_min arrival_max_rise arrival_min_rise arrival_max_fall arrival_min_fall} { lappend line [get_property $pin $what] }
  say {*}$line
}
foreach c [get_cells -hierarchical *] { foreach p [get_pins -quiet -of_objects $c] { timing $p [get_full_name $p] } }
# what an input pin of each kind of cell loads its net with, pF
set pf [expr { [sta::unit_scale capacitance] * 1e12 }]
foreach kind [array names role] {
  foreach of [get_lib_pins -quiet */$kind/*] {
    if { [get_property $of direction] eq "input" } { say Q $kind [lindex [split [get_full_name $of] /] end] [expr { [get_property $of capacitance] * $pf }] }
  }
}
foreach c [all_clocks] {
  set from {}
  foreach s [$c sources] { lappend from [plain [get_full_name $s]] }
  say K [get_property $c name] [get_property $c period] {*}$from
}
say END
close $out
report_power -instances [get_cells -hierarchical *] -format json -digits 6 > power.json
foreach {what file} {max setup.json min hold.json} {
  report_checks -path_delay $what -endpoint_path_count 1 -group_path_count 1000000 -sort_by_slack -format json > $file
}
)TCL";
}

namespace {

double number(const std::string& s) {
    if (s == "INF") return std::numeric_limits<double>::infinity();
    if (s == "-INF") return -std::numeric_limits<double>::infinity();
    char* end = nullptr;
    const double v = std::strtod(s.c_str(), &end);
    if (s.empty() || *end) throw std::runtime_error("not a number: '" + s + "'");
    return v;
}

}  // namespace

std::string Facts::pinName(int pin) const {
    const FactPin& p = pins[(size_t)pin];
    return p.inst < 0 ? p.name : instances[(size_t)p.inst].name + "/" + p.name;
}

Facts readFacts(const std::string& file, double ns) {
    std::ifstream in(file);
    if (!in) throw std::runtime_error("cannot read " + file);
    Facts f;
    std::map<std::string, int> pinAt;                          // full name -> pin, once all are read
    std::map<std::pair<std::string, std::string>, double> loads;  // cell, pin -> pF
    std::vector<std::vector<std::string>> timing;
    bool ended = false;
    std::vector<std::string> w;
    for (std::string line; std::getline(in, line);) {
        w.clear();
        size_t from = 0;
        for (size_t tab; (tab = line.find('\t', from)) != std::string::npos; from = tab + 1) w.push_back(line.substr(from, tab - from));
        w.push_back(line.substr(from));
        const std::string& k = w[0];
        const auto need = [&](size_t n) { if (w.size() < n) throw std::runtime_error(file + " has a short line: " + line); };
        const auto at = [&](size_t i) { return number(w[i]); };
        const auto index = [&](size_t i, size_t size) {
            const int v = (int)at(i);
            if (v < -1 || v >= (int)size) throw std::runtime_error(file + " names what it has not listed: " + line);
            return v;
        };
        if (k == "D" || k == "C") {
            need(5);
            (k == "D" ? f.die : f.core) = Box{at(1), at(2), at(3), at(4)};
        }
        else if (k == "L") need(4), f.layers.push_back({w[1], w[2], at(3)});
        else if (k == "GX" || k == "GY") for (size_t i = 1; i < w.size(); ++i) (k == "GX" ? f.gridX : f.gridY).push_back(at(i));
        else if (k == "U") need(6), f.usage.push_back({(int)at(1), (int)at(2), (int)at(3), at(4), at(5)});
        else if (k == "N") need(3), f.nets.push_back({w[1], w[2], {}, {}});
        else if (k == "W") {
            need(7);
            const int n = index(1, f.nets.size());
            f.nets.at((size_t)n).wires.push_back((int)f.wires.size());
            f.wires.push_back({n, w[2], at(3), at(4), at(5), at(6)});
        } else if (k == "I") {
            need(10);
            FactInst i;
            i.name = w[1], i.cell = w[2], i.orient = w[3], i.box = {at(4), at(5), at(6), at(7)}, i.role = w[8], i.signalPins = (int)at(9);
            f.instances.push_back(std::move(i));
        } else if (k == "P" || k == "T") {
            const bool port = k == "T";
            need(port ? 6 : 7);
            FactPin p;
            p.inst = port ? -1 : index(1, f.instances.size());
            p.name = w[port ? 1 : 2], p.net = index(port ? 2 : 3, f.nets.size()), p.direction = w[port ? 3 : 4], p.x = at(port ? 4 : 5), p.y = at(port ? 5 : 6);
            const int n = (int)f.pins.size();
            if (p.inst >= 0) f.instances[(size_t)p.inst].pins.push_back(n);
            if (p.net >= 0) f.nets[(size_t)p.net].pins.push_back(n);
            f.pins.push_back(p);
        } else if (k == "S") need(8), timing.push_back(w);
        else if (k == "Q") need(4), loads[{w[1], w[2]}] = at(3);
        else if (k == "K") {
            need(3);
            f.clocks.push_back({w[1], at(2) * ns, std::vector<std::string>(w.begin() + 3, w.end())});
        } else if (k == "END") ended = true;
        else throw std::runtime_error(file + " has a line that does not read: " + line);
    }
    if (!ended) throw std::runtime_error(file + " is cut short");
    for (int k = 0; k < (int)f.pins.size(); ++k) {
        FactPin& p = f.pins[(size_t)k];
        pinAt[f.pinName(k)] = k;
        if (p.inst >= 0)
            if (const auto at = loads.find({f.instances[(size_t)p.inst].cell, p.name}); at != loads.end()) p.load = at->second;
    }
    for (const auto& t : timing) {
        const auto at = pinAt.find(t[1]);
        if (at == pinAt.end()) continue;  // a supply pin
        FactPin& p = f.pins[(size_t)at->second];
        p.timed = true;
        // OpenSTA says 1e30 for what no constraint reaches
        const auto time = [&](int i) {
            const double v = number(t[(size_t)i]);
            return std::fabs(v) > 1e20 ? std::copysign(std::numeric_limits<double>::infinity(), v) : v * ns;
        };
        p.slackSetup = time(2), p.slackHold = time(3), p.riseMax = time(4), p.riseMin = time(5), p.fallMax = time(6), p.fallMin = time(7);
    }
    return f;
}

std::string moduleOf(const std::string& instance) {
    // ponytail: a '.' in a name that is no module's (an escaped one) reads as one
    size_t last = 0;
    for (size_t i = 0, brackets = 0; i < instance.size() && instance[i] != '$'; ++i) {
        if (instance[i] == '[') ++brackets;
        else if (instance[i] == ']' && brackets) --brackets;
        else if (!brackets && (instance[i] == '/' || instance[i] == '.')) last = i;
    }
    std::string module = instance.substr(0, last);
    std::replace(module.begin(), module.end(), '.', '/');
    return module;
}

bool nameMatches(const std::string& p, const std::string& s) {
    size_t i = 0, j = 0, star = std::string::npos, from = 0;
    while (j < s.size()) {
        if (i < p.size() && (p[i] == '?' || (p[i] != '*' && p[i] == s[j]))) ++i, ++j;
        else if (i < p.size() && p[i] == '*') star = i++, from = j;
        else if (star != std::string::npos) i = star + 1, j = ++from;
        else return false;
    }
    while (i < p.size() && p[i] == '*') ++i;
    return i == p.size();
}

namespace {

// The tiles a box touches, with how much of the box's area (or, of a wire, of its length) lies in each
void spread(const std::vector<double>& xs, const std::vector<double>& ys, Box b, const std::function<void(size_t, double)>& put) {
    const bool wire = b.x0 == b.x1 || b.y0 == b.y1;
    if (b.x0 > b.x1) std::swap(b.x0, b.x1);
    if (b.y0 > b.y1) std::swap(b.y0, b.y1);
    const auto first = [](const std::vector<double>& e, double v) { return (size_t)std::max<long>(0, std::upper_bound(e.begin(), e.end(), v) - e.begin() - 1); };
    for (size_t j = first(ys, b.y0); j + 1 < ys.size() && ys[j] <= b.y1; ++j)
        for (size_t i = first(xs, b.x0); i + 1 < xs.size() && xs[i] <= b.x1; ++i) {
            const double w = std::min(b.x1, xs[i + 1]) - std::max(b.x0, xs[i]), h = std::min(b.y1, ys[j + 1]) - std::max(b.y0, ys[j]);
            double share = 0;
            // a wire along an edge between two tiles is the upper one's
            if (wire) share = b.x1 - b.x0 > 0 ? (b.y0 < ys[j + 1] || j + 2 == ys.size() ? std::max(0.0, w) : 0) : (b.x0 < xs[i + 1] || i + 2 == xs.size() ? std::max(0.0, h) : 0);
            else share = std::max(0.0, w) * std::max(0.0, h);
            if (share > 0) put(j * (xs.size() - 1) + i, share);
        }
}

}  // namespace

HeatMap heatMap(const Facts& f, const std::string& kind, const std::string& layer, const std::string& direction, double tile) {
    static const std::set<std::string> kinds = {"density", "pins", "power", "congestion", "wires", "rudy"};
    if (!kinds.count(kind)) throw std::invalid_argument("a heat map is of density, pins, power, congestion, wires or rudy, not '" + kind + "'");
    const bool routing = kind == "congestion" || kind == "wires" || kind == "rudy";
    if (!routing && !(layer.empty() && direction.empty())) throw std::invalid_argument("a layer or direction is chosen for congestion, wires and rudy only");
    if (kind == "rudy" && !layer.empty()) throw std::invalid_argument("RUDY is pre-route and cannot filter by a single layer; choose direction horizontal or vertical instead");
    if (!layer.empty() && !direction.empty()) throw std::invalid_argument("choose a layer or a direction, not both");
    if (!direction.empty() && direction != "horizontal" && direction != "vertical") throw std::invalid_argument("a direction is horizontal or vertical");
    std::vector<bool> chosen;
    bool any = false;
    for (const auto& l : f.layers) {
        const bool it = (layer.empty() || l.name == layer) && (direction.empty() || (direction == "horizontal") == (l.direction == "HORIZONTAL"));
        chosen.push_back(it), any = any || it;
    }
    if (!any) {
        std::string names;
        for (const auto& l : f.layers) names += (names.empty() ? "" : ", ") + l.name;
        throw std::invalid_argument("no routing layer '" + layer + direction + "' (there are " + names + ")");
    }
    if (tile < 0) throw std::invalid_argument("a tile is wider than 0 um");
    const double w = f.die.x1 - f.die.x0, h = f.die.y1 - f.die.y0;
    if (!(w > 0 && h > 0)) throw std::invalid_argument("this stage has no die yet");
    if (kind == "rudy") {
        RudyOptions opts;
        if (tile > 0) {
            if (w / tile > 2000 || h / tile > 2000) throw std::invalid_argument("tiles that small make over 2000 a side");
            opts.nx = std::max(1, (int)std::ceil(w / tile));
            opts.ny = std::max(1, (int)std::ceil(h / tile));
        } else if (f.gridX.size() > 1 && f.gridY.size() > 1) {
            opts.nx = std::clamp((int)f.gridX.size() - 1, 1, 2000);
            opts.ny = std::clamp((int)f.gridY.size() - 1, 1, 2000);
        }
        return computeRudyFromFacts(f, opts).toHeatMap(direction.empty() ? "total" : direction);
    }
    HeatMap m;
    if (kind == "congestion") {  // the router's own cells: what it counted in them
        if (tile > 0) throw std::invalid_argument("congestion is counted in the global router's cells: no tile_um");
        if (f.usage.empty() || f.gridX.size() < 2) throw std::invalid_argument("this stage has no global routing to count (route, or a later stage)");
        m.xs = f.gridX, m.ys = f.gridY;
        m.xs.push_back(f.die.x1), m.ys.push_back(f.die.y1);
        const size_t nx = m.xs.size() - 1, ny = m.ys.size() - 1;
        std::vector<double> capacity(nx * ny), usage(nx * ny);
        for (const auto& u : f.usage) {
            if (u.layer < 0 || u.layer >= (int)chosen.size() || !chosen[(size_t)u.layer] || u.i >= (int)nx || u.j >= (int)ny) continue;
            capacity[(size_t)u.j * nx + (size_t)u.i] += u.capacity, usage[(size_t)u.j * nx + (size_t)u.i] += u.usage;
        }
        for (size_t k = 0; k < nx * ny; ++k) m.values.push_back(capacity[k] > 0 ? 100 * usage[k] / capacity[k] : 0);
        m.unit = "% of tracks used";
        return m;
    }
    if (tile == 0) tile = f.gridX.size() > 1 ? f.gridX[1] - f.gridX[0] : std::max(w, h) / 32;
    if (w / tile > 2000 || h / tile > 2000) throw std::invalid_argument("tiles that small make over 2000 a side");
    for (double x = f.die.x0; x < f.die.x1 - 1e-9; x += tile) m.xs.push_back(x);
    for (double y = f.die.y0; y < f.die.y1 - 1e-9; y += tile) m.ys.push_back(y);
    m.xs.push_back(f.die.x1), m.ys.push_back(f.die.y1);
    m.values.assign((m.xs.size() - 1) * (m.ys.size() - 1), 0);
    const auto area = [&](size_t k) {
        const size_t nx = m.xs.size() - 1;
        return (m.xs[k % nx + 1] - m.xs[k % nx]) * (m.ys[k / nx + 1] - m.ys[k / nx]);
    };
    const auto add = [&](const Box& b, double whole) {  // whole: what the box carries, in proportion to its parts
        const double of = (b.x1 - b.x0) * (b.y1 - b.y0);
        if (of > 0) spread(m.xs, m.ys, b, [&](size_t k, double part) { m.values[k] += whole * part / of; });
    };
    if (kind == "density") {
        for (const auto& i : f.instances)
            if (i.signalPins > 0) add(i.box, (i.box.x1 - i.box.x0) * (i.box.y1 - i.box.y0));
        for (size_t k = 0; k < m.values.size(); ++k) m.values[k] *= 100 / area(k);
        m.unit = "% of the tile's area in logic cells";
    } else if (kind == "power") {
        bool known = false;
        for (const auto& i : f.instances)
            if (i.power >= 0) add(i.box, i.power), known = true;
        if (!known) throw std::invalid_argument("no power is known for this stage's cells");
        for (size_t k = 0; k < m.values.size(); ++k) m.values[k] *= 1e6 / area(k);
        m.unit = "uW/um2";
    } else if (kind == "pins") {
        for (const auto& p : f.pins) {
            if (p.inst < 0) continue;
            const auto cell = [](const std::vector<double>& e, double v) { return (size_t)std::clamp<long>(std::upper_bound(e.begin(), e.end(), v) - e.begin() - 1, 0, (long)e.size() - 2); };
            ++m.values[cell(m.ys, p.y) * (m.xs.size() - 1) + cell(m.xs, p.x)];
        }
        for (size_t k = 0; k < m.values.size(); ++k) m.values[k] /= area(k);
        m.unit = "pins/um2";
    } else {
        std::map<std::string, size_t> layerOf;
        double tracks = 0;  // um of track per um2 of die, of the chosen layers
        for (size_t l = 0; l < f.layers.size(); ++l) {
            layerOf[f.layers[l].name] = l;
            if (chosen[l] && f.layers[l].pitch > 0) tracks += 1 / f.layers[l].pitch;
        }
        bool any = false;
        for (const auto& s : f.wires) {
            const auto at = layerOf.find(s.layer);
            if (at == layerOf.end() || !chosen[at->second]) continue;
            any = true;
            if (s.x0 != s.x1 || s.y0 != s.y1) spread(m.xs, m.ys, {s.x0, s.y0, s.x1, s.y1}, [&](size_t k, double part) { m.values[k] += part; });
        }
        if (!any && f.wires.empty()) throw std::invalid_argument("this stage has no routed wires (route, or a later stage)");
        for (size_t k = 0; k < m.values.size(); ++k) m.values[k] *= 100 / (tracks * area(k));
        m.unit = "% of track length wired";
    }
    return m;
}

std::vector<ClockTree> clockTrees(const Facts& f, const std::vector<std::string>& gates) {
    std::vector<ClockTree> out;
    for (const FactClock& clock : f.clocks) {
        ClockTree tree{clock.name, {}};
        for (const std::string& source : clock.sources) {
            int pin = -1;
            for (int k = 0; k < (int)f.pins.size() && pin < 0; ++k)
                if (f.pinName(k) == source) pin = k;
            if (pin < 0) continue;
            ClockNode root;
            root.pin = pin, root.inst = f.pins[(size_t)pin].inst, root.kind = "root";
            tree.nodes.push_back(root);
            break;
        }
        if (tree.nodes.empty()) continue;  // a virtual clock drives nothing
        std::set<int> seen;
        for (size_t n = 0; n < tree.nodes.size(); ++n) {
            if (tree.nodes[n].kind == "leaf") continue;
            std::vector<int> outputs;  // the pins the clock leaves this node by
            if (n == 0) outputs.push_back(tree.nodes[0].pin);
            else
                for (int p : f.instances[(size_t)tree.nodes[n].inst].pins)
                    if (f.pins[(size_t)p].direction == "OUTPUT" && f.pins[(size_t)p].net >= 0) outputs.push_back(p);
            for (int o : outputs) {
                const FactPin& from = f.pins[(size_t)o];
                if (n != 0) tree.nodes[n].arrival = from.riseMax, tree.nodes[n].arrivalMin = from.riseMin;
                if (from.net < 0) continue;
                for (int p : f.nets[(size_t)from.net].pins) {
                    const FactPin& to = f.pins[(size_t)p];
                    if (p == o || to.direction == "OUTPUT" || (to.inst < 0 && to.direction == "INPUT") || !seen.insert(p).second) continue;
                    ClockNode c;
                    c.parent = (int)n, c.pin = p, c.inst = to.inst, c.depth = tree.nodes[n].depth + (n != 0), c.arrival = to.riseMax, c.arrivalMin = to.riseMin;
                    c.kind = "leaf";
                    if (to.inst >= 0) {
                        const FactInst& i = f.instances[(size_t)to.inst];
                        const bool gate = std::find(gates.begin(), gates.end(), i.cell) != gates.end();
                        const bool drives = std::any_of(i.pins.begin(), i.pins.end(), [&](int q) { return f.pins[(size_t)q].direction == "OUTPUT" && f.pins[(size_t)q].net >= 0; });
                        if (drives && (gate || (!i.is("sequential") && !i.is("macro")))) c.kind = gate ? "gate" : i.is("buffer") ? "buffer" : i.is("inverter") ? "inverter" : "gate";
                    }
                    tree.nodes.push_back(c);
                }
            }
        }
        for (auto& n : tree.nodes) n.latest = -std::numeric_limits<double>::infinity(), n.earliest = std::numeric_limits<double>::infinity();
        for (size_t n = tree.nodes.size(); n-- > 0;) {
            ClockNode& c = tree.nodes[n];
            if (c.kind == "leaf") c.sinks = 1, c.latest = c.arrival, c.earliest = c.arrivalMin;
            if (c.parent < 0) continue;
            ClockNode& up = tree.nodes[(size_t)c.parent];
            up.sinks += c.sinks, up.latest = std::max(up.latest, c.latest), up.earliest = std::min(up.earliest, c.earliest);
        }
        out.push_back(std::move(tree));
    }
    return out;
}

}  // namespace flow
