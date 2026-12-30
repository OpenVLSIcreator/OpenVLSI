// From blocks to a chip: a pad for every pin of a schematic, the ring those pads make in its layout, its blocks inside, and all of it wired, as the process's kit has it (chip.pads, chip.wires).
#include "cmd/registry.h"
#include "layout/chip_route.h"
#include "layout/region.h"
#include "layout/tech.h"
#include "sch/schematic.h"

#include <QJsonArray>
#include <QJsonDocument>

#include <algorithm>
#include <cmath>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <tuple>

namespace cmd {

namespace {

using Kind = layout::PadRing::Kind;

std::string str(const QJsonObject& a, const char* k) { return a[k].toString().toStdString(); }
QString q(const std::string& s) { return QString::fromStdString(s); }
bool supply(const std::string& kind) { return kind == "power" || kind == "ground" || kind.rfind("io_", 0) == 0; }
std::string lower(std::string s) {
    for (char& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

struct Pads { const layout::Tech& tech; const layout::PadRing& ring; };
Pads padsOf(const oadb::Library& l) {
    const auto name = l.libraryProp("tech");
    if (!name) throw std::invalid_argument("library " + l.name() + " has no process attached (Attach Process)");
    const layout::Tech& t = layout::needTechNamed(QJsonDocument::fromJson(QByteArray::fromStdString("[" + *name + "]")).array()[0].toString().toStdString());
    if (!t.padRing || t.padRing->kinds.empty()) throw std::invalid_argument("the kit " + t.kit + " does not say what its pads are for (chip.pads.kinds)");
    return {t, *t.padRing};
}
const Kind* kindOf(const layout::PadRing& ring, const std::string& cell) {
    for (const Kind& k : ring.kinds) if (k.cell == cell) return &k;
    return nullptr;
}
QJsonArray kindsOf(const layout::PadRing& ring) {
    QJsonArray out;
    for (const Kind& k : ring.kinds) out.append(QJsonObject{{"cell", q(k.cell)}, {"kind", q(k.kind)}, {"title", q(k.title)}});
    return out;
}

// count<7> and "_core": count_core<7>
std::string inside(const std::string& name, const std::string& suffix) {
    const size_t at = name.find_first_of("<[");
    return name.substr(0, at) + suffix + (at == std::string::npos ? "" : name.substr(at));
}
// count<7>: count_7, a name a layout's label and every netlist can hold
std::string outside(std::string name) {
    std::string out;
    for (const char c : name) {
        if (c == '<' || c == '[') out += '_';
        else if (c != '>' && c != ']') out += c;
    }
    return out;
}

// ---- A chip's blocks and pads, from its schematic and its layout together: what placing and routing them go by

struct Pin { std::string name; int metal; layout::Rect r; };
struct Master {                              // a cell a chip places, in its own coordinates
    std::vector<Pin> pins;
    layout::Rect box;
};
struct Block { std::string name, lib, cell; std::map<std::string, std::string> nets; const Master* master = nullptr; const oadb::LayoutInstance* at = nullptr; layout::Rect box; };
struct Chip {
    const layout::Tech& tech;
    const layout::PadRing& ring;
    layout::ChipWires wires;
    layout::Rect core;
    std::vector<oadb::LayoutInstance> instances;
    std::map<std::pair<std::string, std::string>, Master> masters;
    std::vector<Block> blocks;
    std::map<std::string, layout::ChipNet> nets;    // by name: what of the pads and of the placed blocks is on each
    std::vector<layout::Metal> others;              // pins of the pads' that no net here is on
    std::vector<int64_t> rest;                      // instances that are neither: by place in `instances`
};

std::string squared(std::string n) {  // a<3> and a[3] are one pin: schematics write the first, the flow's layouts the second
    for (char& ch : n) ch = ch == '<' ? '[' : ch == '>' ? ']' : ch;
    return n;
}
std::string um(const layout::Tech& t, double dbu) { return QString::number(dbu * t.metersPerDbu * 1e6, 'f', 0).toStdString(); }

bool laidOut(Context& c, const std::string& lib, const std::string& cell) {
    const auto views = c.workspace.library(lib).views(cell);
    return std::any_of(views.begin(), views.end(), [](const auto& v) { return v.name == "layout" && v.type == "layout"; });
}

// The pins and the size of a cell: its abstract's, if it has one, else those labelled in its layout
const Master& masterOf(Context& c, Chip& chip, const std::string& lib, const std::string& cell) {
    const auto [it, fresh] = chip.masters.try_emplace({lib, cell});
    Master& m = it->second;
    if (!fresh) return m;
    const oadb::Library& l = c.workspace.library(lib);
    if (const auto abstract = l.cellProp(cell, "abstract")) {
        for (const auto& pv : QJsonDocument::fromJson(QByteArray::fromStdString(*abstract)).array()) {
            const QJsonObject p = pv.toObject();
            const auto metal = std::find_if(chip.tech.metals.begin(), chip.tech.metals.end(), [&](const auto& x) { return x.layer.first == p["layer"].toInt(); });
            if (metal == chip.tech.metals.end()) continue;
            for (const auto& rv : p["rects"].toArray()) {
                const QJsonArray r = rv.toArray();
                m.pins.push_back({squared(p["name"].toString().toStdString()), int(metal - chip.tech.metals.begin()), {(int64_t)r[0].toDouble(), (int64_t)r[1].toDouble(), (int64_t)r[2].toDouble(), (int64_t)r[3].toDouble()}});
            }
        }
    } else {
        for (const auto& p : layout::pinsOf(l, chip.tech, cell, "layout")) m.pins.push_back({squared(p.net), p.metal, p.r});
    }
    const layout::Box b = layout::Hierarchy(c.workspace, lib, cell, "layout").box();
    if (!b.empty()) m.box = {std::llround(b.x0), std::llround(b.y0), std::llround(b.x1), std::llround(b.y1)};
    return m;
}

// Which side of a box a pin of it lies at: each it reaches
std::vector<layout::ChipPort> portsOf(int metal, const layout::Rect& r, const layout::Rect& box) {
    std::vector<layout::ChipPort> out;
    if (r.y0 <= box.y0) out.push_back({metal, r, 0, box.y0});
    if (r.x1 >= box.x1) out.push_back({metal, r, 1, box.x1});
    if (r.y1 >= box.y1) out.push_back({metal, r, 2, box.y1});
    if (r.x0 <= box.x0) out.push_back({metal, r, 3, box.x0});
    if (out.empty()) out.push_back({metal, r, -1, 0});
    return out;
}

Chip chipOf(Context& c, const std::string& lib, const std::string& cell, const std::string& view, const std::string& schematic) {
    oadb::Library& l = c.workspace.library(lib);
    if (l.viewType(cell, view) != "layout") throw std::invalid_argument(lib + "/" + cell + "/" + view + " is no layout view");
    const auto [tech, ring] = padsOf(l);
    if (!tech.chipWires) throw std::invalid_argument("the kit " + tech.kit + " does not say how wide a chip's wires are, and on which metals (chip.wires)");
    Chip chip{tech, ring, *tech.chipWires, {}, l.layoutInstances(cell, view), {}, {}, {}, {}, {}};
    const auto die = l.prop(cell, view, "die_um");
    if (!die) throw std::invalid_argument("this layout has no pad ring: Create > Pad Ring first (layout_pad_ring)");
    const QJsonArray size = QJsonDocument::fromJson(QByteArray::fromStdString(*die)).array();
    const int64_t rim = ring.inset + ring.depth;
    chip.core = {rim, rim, std::llround(size[0].toDouble() * 1e-6 / tech.metersPerDbu) - rim, std::llround(size[1].toDouble() * 1e-6 / tech.metersPerDbu) - rim};
    const sch::Connectivity con = sch::extract(c.workspace, lib, cell, schematic);
    if (!con.ok()) throw std::invalid_argument("the schematic has errors: " + con.errors.front());

    struct Pad { std::string name; const Kind* kind; std::map<std::string, std::string> nets; };
    std::vector<Pad> pads;
    std::set<std::string> supplies;
    std::map<std::string, std::string> railOf;  // a pad's supply terminal -> the chip's net on it
    for (const auto& i : sch::instances(l, cell, schematic)) {
        const auto found = con.instanceNets.find(i.name);
        const auto nets = found == con.instanceNets.end() ? std::map<std::string, std::string>{} : found->second;
        if (const Kind* k = i.lib == ring.library ? kindOf(ring, i.cell) : nullptr) {
            pads.push_back({i.name, k, nets});
            for (const auto& [term, net] : nets) {
                if (term == k->in || term == k->out || term == k->enable || (term == k->pin && !supply(k->kind))) continue;
                const auto [r, fresh] = railOf.emplace(term, net);
                if (!fresh && r->second != net) throw std::invalid_argument("the pads' rail " + term + " would join " + r->second + " and " + net + ": every pad of a ring is on the same supplies");
                supplies.insert(net);
            }
            continue;
        }
        if (i.lib == "analogLib") continue;  // drawn nowhere
        if (!laidOut(c, i.lib, i.cell)) throw std::invalid_argument(i.name + " (" + i.lib + "/" + i.cell + ") has no layout to place on the chip");
        Block b{i.name, i.lib, i.cell, {}, &masterOf(c, chip, i.lib, i.cell), nullptr, {}};
        if (b.master->box.x0 >= b.master->box.x1) throw std::invalid_argument("the layout of " + i.lib + "/" + i.cell + " is empty");
        for (const auto& [pin, net] : nets) b.nets[squared(pin)] = net;
        chip.blocks.push_back(std::move(b));
    }
    // Which instance of the layout each block is: those of one cell are alike, and taken as they come
    std::vector<bool> known(chip.instances.size());
    for (Block& b : chip.blocks)
        for (size_t k = 0; k < chip.instances.size() && !b.at; ++k) {
            const oadb::LayoutInstance& i = chip.instances[k];
            if (known[k] || i.cell != b.cell || (i.lib.empty() ? lib : i.lib) != b.lib) continue;
            if (i.mag != 1 || std::fmod(i.angle, 90) != 0 || i.cols > 1 || i.rows > 1) throw std::invalid_argument(b.name + " (" + b.cell + ") is placed scaled, at a slant or as an array: a block of a chip stands square, one by one");
            known[k] = true, b.at = &i, b.box = layout::placed(i, b.master->box);
        }
    const auto join = [&](const std::string& net, const std::string& name) -> layout::ChipTerminal& {
        layout::ChipNet& n = chip.nets[net];
        n.name = net;
        for (auto& t : n.terminals) if (t.name == name) return t;
        n.terminals.push_back({name, {}});
        return n.terminals.back();
    };
    // The ring: each pad of the layout is the schematic's whose bond pad's label is beside it; its rails run through every cell of the ring
    const auto labels = l.layoutShapes(cell, view);
    std::map<const oadb::LayoutInstance*, const Pad*> padAt;
    for (const Pad& p : pads) {
        if (supply(p.kind->kind)) continue;
        const auto outer = p.nets.find(p.kind->pin);
        const auto label = std::find_if(labels.begin(), labels.end(), [&](const auto& s) { return outer != p.nets.end() && s.kind == "text" && s.text == outside(outer->second); });
        if (label == labels.end()) throw std::invalid_argument("no bond pad is labelled " + (outer == p.nets.end() ? p.name : outside(outer->second)) + " (layout_pad_ring names them as their pads)");
        int64_t least = INT64_MAX;
        const oadb::LayoutInstance* best = nullptr;
        for (const auto& i : chip.instances) {
            if (i.cell != p.kind->cell || i.lib != ring.library || padAt.count(&i)) continue;
            const layout::Rect r = layout::placed(i, {0, 0, ring.width, ring.depth});
            const oadb::Point at = label->points.at(0);
            const int64_t far = std::max<int64_t>({r.x0 - at.x, 0, at.x - r.x1}) + std::max<int64_t>({r.y0 - at.y, 0, at.y - r.y1});
            if (far < least) least = far, best = &i;
        }
        if (!best) throw std::invalid_argument("the layout has no " + p.kind->cell + " for pad " + p.name + ": is its pad ring the schematic's? (Create > Pad Ring)");
        padAt[best] = &p;
    }
    for (size_t k = 0; k < chip.instances.size(); ++k) {
        if (known[k]) continue;
        const oadb::LayoutInstance& i = chip.instances[k];
        const std::string from = i.lib.empty() ? lib : i.lib;
        if (c.workspace.library(from).cellProp(i.cell, "fill")) throw std::invalid_argument("this layout is filled, which leaves no room for a wire: take out " + i.cell + " first, and fill again at the end");
        const auto filler = std::find_if(ring.fillers.begin(), ring.fillers.end(), [&](const auto& f) { return f.first == i.cell; });
        if (from != ring.library || (filler == ring.fillers.end() && i.cell.rfind(ring.pads, 0) != 0)) {
            if (from != ring.library) chip.rest.push_back(int64_t(k));
            continue;
        }
        const int64_t wide = filler == ring.fillers.end() ? ring.width : filler->second;
        const layout::Xform t = layout::Xform::of(i);  // its way in is its own y
        const int side = t.b > 0.5 ? 1 : t.b < -0.5 ? 3 : t.d > 0 ? 2 : 0;
        const int64_t edge = side == 0 ? chip.core.y1 : side == 1 ? chip.core.x0 : side == 2 ? chip.core.y0 : chip.core.x1;
        const auto pad = padAt.find(&i);
        for (const Pin& p : masterOf(c, chip, ring.library, i.cell).pins) {
            const bool rail = p.r.x0 <= 0 && p.r.x1 >= wide, inner = p.r.y1 >= ring.depth;
            const layout::Rect r = layout::placed(i, p.r);
            std::string net, name;
            if (rail) {
                if (const auto n = railOf.find(p.name); n != railOf.end()) net = n->second, name = "the pads' rail " + p.name;
            } else if (inner && pad != padAt.end()) {
                if (const auto n = pad->second->nets.find(p.name); n != pad->second->nets.end()) net = n->second, name = pad->second->name + "'s " + p.name;
            }
            if (net.empty()) chip.others.push_back({false, p.metal, r, -1});
            else join(net, name).ports.push_back({p.metal, r, side, edge});
        }
    }
    for (const Block& b : chip.blocks) {
        if (!b.at) continue;
        for (const auto& [pin, net] : b.nets) {
            bool has = false;
            for (const Pin& p : b.master->pins) {
                if (p.name != pin) continue;
                has = true;
                for (const auto& port : portsOf(p.metal, layout::placed(*b.at, p.r), b.box)) join(net, b.name + "'s " + pin).ports.push_back(port);
                // what is drawn as a supply is one, whatever the chip calls it: a wide pin on the metals those run on
                if (p.metal >= chip.wires.supplyFrom && p.metal > chip.wires.signalTo) supplies.insert(net);
            }
            if (!has) throw std::invalid_argument("the layout of " + b.cell + " has no pin " + pin + " (a label on a metal's pin rectangle)");
        }
        // and what a generated layout ties its substrate and wells to
        const auto made = c.workspace.library(b.lib).prop(b.cell, "layout", "connectivity");
        for (const auto& v : QJsonDocument::fromJson(QByteArray::fromStdString(made.value_or("{}"))).object()["instances"].toObject())
            if (v.toObject()["instance"].toString().startsWith("tie "))
                if (const auto n = b.nets.find(squared(v.toObject()["nets"].toObject()["B"].toString().toStdString())); n != b.nets.end()) supplies.insert(n->second);
    }
    for (auto& [name, n] : chip.nets) n.supply = supplies.count(name) > 0;
    return chip;
}

}  // namespace

void addChipCommands(Registry& r) {
    r.add({"schematic_pads_add", "Gives a chip's schematic a pad for each of its pins, as the process's kit has them (chip.pads.kinds): the pin moves to the pad's outer terminal, the chip's own net (from there on <pin>_core) goes to its inner one, and the "
                                 "supplies join by name; a bus gets a pad a bit. Supply pads the pins do not ask for are added with pins of their own. A pin's kind follows its direction (input, output; inputOutput: a supply by its name, else analog); "
                                 "kinds says otherwise. The pads' cells must be in the workspace (pdk_install_cells). With plan true nothing is made. Returns each pad: its pin, kind and cell (one undo step).",
           object({{"library", param("string", "library name")}, {"cell", param("string", "cell name")}},
                  {{"view", param("string", "the schematic view (default \"schematic\")")}, {"kinds", param("object", "a pin's name to its kind (input, output, tristate, bidirectional, analog) or to a pad's cell")}, {"plan", param("boolean", "only say what would be made (default false)")}}),
           [&r](Context& c, const QJsonObject& a) {
               oadb::Library& l = c.workspace.library(str(a, "library"));
               const std::string cell = str(a, "cell"), view = a.contains("view") ? str(a, "view") : "schematic";
               if (l.viewType(cell, view) != "schematic") throw std::invalid_argument(cell + "/" + view + " is not a schematic");
               const auto [tech, ring] = padsOf(l);
               auto pins = l.pins(cell, view);
               std::map<std::string, std::vector<oadb::Point>> open;  // with no pins drawn, the blocks' open terminals are the chip's: a name's places
               if (pins.empty()) {
                   const sch::Connectivity con = sch::extract(c.workspace, str(a, "library"), cell, view);
                   if (!con.ok()) throw std::invalid_argument("the schematic has errors: " + con.errors.front());
                   std::map<std::string, size_t> ends;  // how many terminals a net has: an unnamed one with a single one is open
                   for (const auto& n : con.nets) ends[n.name] = n.terminals.size();
                   std::map<std::string, std::string> goes;  // a name to its direction
                   for (const auto& i : l.instances(cell, view)) {
                       const auto nets = con.instanceNets.find(i.name);
                       for (const auto& t : c.workspace.library(i.lib).pins(i.cell, i.view)) {
                           const std::string bit = sch::bits(t.name).front();
                           if (nets == con.instanceNets.end() || !nets->second.count(bit) || ends[nets->second.at(bit)] != 1) continue;
                           std::string name = t.name;
                           for (const Kind& s : ring.kinds) if (supply(s.kind) && lower(s.pin) == lower(name)) name = s.pin;  // one supply, however each block spells it
                           if (const auto [it, fresh] = goes.emplace(name, t.direction); !fresh && it->second != "inputOutput" && it->second != t.direction)
                               throw std::invalid_argument("the open terminals named " + name + " go both ways: join them, or name them apart, first");
                           open[name].push_back(sch::place(i, t.at));
                       }
                   }
                   for (const auto& [name, direction] : goes) pins.push_back({0, name, direction, open[name].front()});
               }
               if (pins.empty()) throw std::invalid_argument(cell + "/" + view + " has no pins, and no block with an open terminal: there is nothing to make a pad for");
               const QJsonObject asked = a["kinds"].toObject();
               for (const QString& k : asked.keys())
                   if (std::none_of(pins.begin(), pins.end(), [&](const auto& p) { return p.name == k.toStdString(); })) throw std::invalid_argument("the schematic has no pin " + k.toStdString());
               const auto first = [&](const std::string& what) -> const Kind* {
                   for (const Kind& k : ring.kinds) if (k.cell == what || k.kind == what) return &k;
                   return nullptr;
               };
               for (const auto& i : l.instances(cell, view))
                   if (kindOf(ring, i.cell)) throw std::invalid_argument(cell + "/" + view + " has pads already (" + i.name + "): take them out first, or add what is missing by hand");

               struct Made { oadb::Pin pin; std::string name, core; const Kind* kind; };
               std::vector<Made> pads;
               std::map<std::string, std::string> supplies;  // a supply terminal's name -> the chip's net for it
               for (const auto& p : pins) {
                   const QString want = asked[q(p.name)].toString();
                   const Kind* k = nullptr;
                   if (!want.isEmpty()) {
                       if (!(k = first(want.toStdString()))) throw std::invalid_argument("no pad for " + p.name + ": the kit has no " + want.toStdString());
                   } else {
                       for (const Kind& s : ring.kinds) if (supply(s.kind) && lower(s.pin) == lower(p.name)) k = &s;
                       if (!k) k = first(p.direction == "input" ? "input" : p.direction == "output" ? "output" : "analog");
                       if (!k) throw std::invalid_argument("the kit has no pad for " + p.name + ", an " + p.direction + ": name one in kinds");
                   }
                   if (supply(k->kind)) {
                       supplies[k->pin] = p.name;
                       pads.push_back({p, p.name, p.name, k});
                       continue;
                   }
                   for (const std::string& bit : sch::bits(p.name)) pads.push_back({p, outside(bit), inside(bit, "_core"), k});
               }
               for (const Kind& k : ring.kinds)  // the ring needs one of each supply
                   if (supply(k.kind) && !supplies.count(k.pin)) {
                       supplies[k.pin] = k.pin;
                       pads.push_back({{0, k.pin, "inputOutput", {}}, k.pin, k.pin, &k});
                   }
               std::set<std::string> names;
               for (const Made& m : pads)
                   if (!names.insert(m.name).second) throw std::invalid_argument("two pads would be named " + m.name);
               QJsonArray list;
               for (const Made& m : pads) list.append(QJsonObject{{"pin", q(m.name)}, {"of", q(m.pin.name)}, {"kind", q(m.kind->kind)}, {"cell", q(m.kind->cell)}, {"title", q(m.kind->title)}});
               if (a["plan"].toBool()) return QJsonValue(QJsonObject{{"pads", list}, {"kinds", kindsOf(ring)}});

               const auto known = c.workspace.libraries();
               if (std::find(known.begin(), known.end(), ring.library) == known.end()) {  // brought in the first time
                   const Result got = r.call(c, "pdk_install_cells", {{"set", "io"}, {"kit", q(tech.kit)}});
                   if (!got.ok) throw std::invalid_argument("the pads' library " + ring.library + " is not in the workspace, and could not be brought in: " + got.error.toStdString());
               }
               oadb::Library& cells = c.workspace.library(ring.library);
               // To the right of all that is drawn, in rows of eight
               int64_t right = 0, top = 0;
               for (const auto& i : l.instances(cell, view)) right = std::max(right, i.at.x + 1500), top = std::max(top, i.at.y);
               for (const auto& w : l.wires(cell, view)) for (const auto& p : w.points) right = std::max(right, p.x), top = std::max(top, p.y);
               for (const auto& p : pins) right = std::max(right, p.at.x), top = std::max(top, p.at.y);
               constexpr int64_t kStub = 200, kStep = 2400;
               right = (right / 100 + 20) * 100;
               l.change("pads for " + cell, [&] {
                   std::map<std::string, std::string> renamed;  // the chip's own nets: a pin's name was theirs
                   for (const Made& m : pads)
                       if (!supply(m.kind->kind)) renamed[m.pin.name] = inside(m.pin.name, "_core");
                   for (auto label : l.labels(cell, view))
                       for (const auto& [from, to] : renamed)
                           for (const std::string& bit : {from})
                               if (label.name == bit) label.name = to, l.replace(cell, view, label);
                   std::set<int64_t> gone;
                   for (const Made& m : pads)
                       if (m.pin.id && !supply(m.kind->kind) && gone.insert(m.pin.id).second) {
                           l.deleteObject(cell, view, "pin", std::to_string(m.pin.id));
                           l.addLabel(cell, view, {0, renamed[m.pin.name], m.pin.at});
                       }
                   for (const auto& p : pins)
                       if (const auto at = open.find(p.name); !p.id && at != open.end())
                           for (const oadb::Point& t : at->second) l.addLabel(cell, view, {0, renamed.count(p.name) ? renamed[p.name] : p.name, t});
                   int k = 0;
                   for (const Made& m : pads) {
                       oadb::Instance i;
                       i.name = "PAD_" + m.name, i.lib = ring.library, i.cell = m.kind->cell, i.view = "symbol";
                       i.at = {right + (k / 8) * kStep, top - (k % 8) * 1600};
                       ++k;
                       l.addInstance(cell, view, i);
                       const auto terminals = cells.pins(m.kind->cell, "symbol");
                       int64_t x0 = INT64_MAX, x1 = INT64_MIN, y0 = INT64_MAX, y1 = INT64_MIN;
                       for (const auto& t : terminals) x0 = std::min(x0, t.at.x), x1 = std::max(x1, t.at.x), y0 = std::min(y0, t.at.y), y1 = std::max(y1, t.at.y);
                       for (const auto& t : terminals) {
                           const int64_t dx = t.at.x == x0 ? -kStub : t.at.x == x1 ? kStub : 0, dy = dx ? 0 : t.at.y == y1 ? kStub : -kStub;
                           const oadb::Point at{i.at.x + t.at.x, i.at.y + t.at.y}, end{at.x + dx, at.y + dy};
                           std::string net;
                           if (!supply(m.kind->kind) && t.name == m.kind->pin) net = m.name;
                           else if (t.name == m.kind->out) net = m.core;
                           else if (t.name == m.kind->in) net = m.kind->out.empty() ? m.core : inside(m.core, "_in");  // both ways: what comes in is a net of its own
                           else if (t.name == m.kind->enable) net = inside(m.core, "_en");
                           else if (const auto s = supplies.find(t.name); s != supplies.end()) net = s->second;
                           else throw std::invalid_argument("the kit does not say what terminal " + t.name + " of " + m.kind->cell + " is for (chip.pads.kinds)");
                           l.addWire(cell, view, {0, {at, end}});
                           const bool outer = supply(m.kind->kind) ? t.name == m.kind->pin && !m.pin.id : t.name == m.kind->pin;
                           if (outer) l.addPin(cell, view, {0, net, m.kind->kind == "input" ? "input" : m.kind->kind == "output" || m.kind->kind == "tristate" ? "output" : "inputOutput", end});
                           else l.addLabel(cell, view, {0, net, end});
                       }
                   }
               });
               return QJsonValue(QJsonObject{{"pads", list}});
           }});

    r.add({"layout_pads_plan", "What a chip's pad ring could be: the pads its schematic places (each named by the net it brings out), each on the side where the block it goes to has its pin, in the order of those pins, and the supplies on the side with the most room; and the least die, in "
                               "whole tens of microns, that holds them and the layouts of the blocks it places. layout_pad_ring takes it as it is, or changed.",
           object({{"library", param("string", "library name")}, {"cell", param("string", "cell name")}}, {{"schematic", param("string", "the schematic view (default \"schematic\")")}}),
           [](Context& c, const QJsonObject& a) {
               oadb::Library& l = c.workspace.library(str(a, "library"));
               const std::string cell = str(a, "cell"), view = a.contains("schematic") ? str(a, "schematic") : "schematic";
               const auto [tech, ring] = padsOf(l);
               const sch::Connectivity con = sch::extract(c.workspace, str(a, "library"), cell, view);
               if (!con.ok()) throw std::invalid_argument("the schematic has errors: " + con.errors.front());
               std::vector<QJsonObject> lines, supplies;
               std::vector<std::string> cores;                       // of each line, the chip's own net
               std::map<std::string, std::pair<int, double>> faces;  // such a net to the side its block has it on, and how far along
               double area = 0, widest = 0;
               for (const auto& i : sch::instances(l, cell, view)) {
                   if (const Kind* k = i.lib == ring.library ? kindOf(ring, i.cell) : nullptr) {
                       const auto nets = con.instanceNets.at(i.name);
                       const auto net = nets.find(k->pin);
                       if (net == nets.end()) throw std::invalid_argument("pad " + i.name + " has nothing on its terminal " + k->pin);
                       if (supply(k->kind)) supplies.push_back({{"name", q(net->second)}, {"master", q(i.cell)}});
                       else {
                           lines.push_back({{"name", q(net->second)}, {"master", q(i.cell)}});
                           const auto core = nets.find(k->out.empty() ? k->in : k->out);
                           cores.push_back(core == nets.end() ? "" : core->second);
                       }
                       continue;
                   }
                   bool drawn = false;
                   for (const auto& v : c.workspace.library(i.lib).views(i.cell)) drawn = drawn || (v.name == "layout" && v.type == "layout");
                   if (!drawn) continue;
                   const layout::Box b = layout::Hierarchy(c.workspace, i.lib, i.cell, "layout").box();
                   if (b.empty()) continue;
                   // Where the block has each of its pins: the pad of its net is best on that side
                   std::map<std::string, oadb::Point> at;
                   for (const auto& s : c.workspace.library(i.lib).layoutShapes(i.cell, "layout"))
                       if (s.kind == "text" && s.datatype == tech.textDatatype) at.emplace(s.text, s.points.at(0));
                   if (const auto nets = con.instanceNets.find(i.name); nets != con.instanceNets.end())
                       for (const auto& [pin, net] : nets->second)
                           if (const auto p = at.find(pin); p != at.end()) {
                               const double d[4] = {p->second.y - b.y0, b.y1 - p->second.y, p->second.x - b.x0, b.x1 - p->second.x};  // south, north, west, east
                               const int side = int(std::min_element(d, d + 4) - d);
                               faces[net] = {side, side < 2 ? p->second.x - b.x0 : p->second.y - b.y0};
                           }
                   area += (b.x1 - b.x0) * (b.y1 - b.y0), widest = std::max({widest, b.x1 - b.x0, b.y1 - b.y0});
               }
               if (lines.empty() && supplies.empty()) throw std::invalid_argument(cell + "/" + view + " places no pads: Create > Pads for Every Pin in the schematic adds them");
               QJsonArray side[4];  // south, north, west, east
               std::vector<std::pair<double, QJsonObject>> along[4];
               for (size_t k = 0; k < lines.size(); ++k) {
                   const auto f = faces.find(cores[k]);
                   if (f == faces.end()) along[k * 3 / lines.size()].push_back({1e18, lines[k]});
                   else along[f->second.first].push_back({f->second.second, lines[k]});
               }
               for (int s = 0; s < 4; ++s) {
                   std::stable_sort(along[s].begin(), along[s].end(), [](const auto& x, const auto& y) { return x.first < y.first; });
                   for (const auto& [d, pad] : along[s]) side[s].append(pad);
               }
               // The supplies where there is most room, the four together
               const int calm = int(std::min_element(along, along + 4, [](const auto& x, const auto& y) { return x.size() < y.size(); }) - along);
               for (const auto& s : supplies) side[calm].append(s);
               size_t most = 0;
               for (const auto& s : side) most = std::max(most, (size_t)s.size());
               const double edge = 2.0 * (double)(ring.inset + ring.depth);
               // the blocks take half of the core at most: the rest is for their wires and supplies
               const double core = std::max({(double)most * (double)ring.width, std::sqrt(2 * area), widest * 1.3}), um = tech.metersPerDbu * 1e6;
               const double die = std::ceil((edge + core) * um / 10) * 10;
               const double least = std::ceil((edge + (double)most * (double)ring.width) * um / 10) * 10;
               return QJsonValue(QJsonObject{{"die", QJsonArray{die, die}}, {"least_for_pads_um", least}, {"pad_um", (double)ring.width * um}, {"edge_um", (double)(ring.inset + ring.depth) * um}, {"south", side[0]}, {"north", side[1]}, {"west", side[2]},
                                             {"east", side[3]}, {"kinds", kindsOf(ring)}});
           },
           true});

    r.add({"layout_place_blocks", "Places the blocks of a chip's schematic inside its pad ring, with room between them, and from the pads, for the wires layout_route_chip draws: the largest first, each where its wires to the pads and to the blocks "
                                  "already there are shortest. Those placed before stay where they are. Refused when they do not fit, saying how large the die has to be. Returns where each went, in microns (one undo step).",
           object({{"library", param("string", "library name")}, {"cell", param("string", "the chip's top cell")}},
                  {{"view", param("string", "the layout view (default \"layout\")")}, {"schematic", param("string", "the schematic view (default \"schematic\")")},
                   {"room_um", param("number", "how far apart, in microns (default: three supply wires and a track for every other signal)")}}),
           [](Context& c, const QJsonObject& a) {
               oadb::Library& l = c.workspace.library(str(a, "library"));
               const std::string cell = str(a, "cell"), view = a.contains("view") ? str(a, "view") : "layout";
               const Chip chip = chipOf(c, str(a, "library"), cell, view, a.contains("schematic") ? str(a, "schematic") : "schematic");
               const layout::Tech& tech = chip.tech;
               std::set<std::string> thin;
               for (const Block& b : chip.blocks)
                   for (const auto& [pin, net] : b.nets) if (const auto n = chip.nets.find(net); n == chip.nets.end() || !n->second.supply) thin.insert(net);
               const int64_t room = a.contains("room_um") ? std::llround(a["room_um"].toDouble() * 1e-6 / tech.metersPerDbu / double(tech.grid)) * tech.grid : layout::chipRoom(tech, chip.wires, int(thin.size()));
               if (room <= 0) throw std::invalid_argument("room_um is a number of microns above 0");
               std::vector<const Block*> todo;
               std::vector<layout::Rect> there;
               for (const Block& b : chip.blocks) {
                   if (!b.at) todo.push_back(&b);
                   else there.push_back(b.box);
               }
               if (chip.blocks.empty()) throw std::invalid_argument("the schematic of " + cell + " places no block");
               if (todo.empty()) return QJsonValue(QJsonObject{{"placed", QJsonArray{}}, {"room_um", double(room) * tech.metersPerDbu * 1e6}});
               const auto area = [](const Block* b) { return double(b->master->box.x1 - b->master->box.x0) * double(b->master->box.y1 - b->master->box.y0); };
               std::stable_sort(todo.begin(), todo.end(), [&](const Block* x, const Block* y) { return area(x) > area(y); });
               using layout::Rect;
               const auto fits = [&](const Rect& r, const Rect& core, const std::vector<Rect>& others) {
                   return r.x0 >= core.x0 + room && r.y0 >= core.y0 + room && r.x1 <= core.x1 - room && r.y1 <= core.y1 - room &&
                          std::none_of(others.begin(), others.end(), [&](const Rect& o) { return r.x0 < o.x1 + room && o.x0 < r.x1 + room && r.y0 < o.y1 + room && o.y0 < r.y1 + room; });
               };
               // Every place worth trying for a box: beside what is there, and on a coarse net over the core
               const auto places = [&](const Rect& box, const Rect& core, const std::vector<Rect>& others, int net) {
                   std::vector<int64_t> xs{core.x0 + room}, ys{core.y0 + room};
                   const int64_t w = box.x1 - box.x0, h = box.y1 - box.y0;
                   for (const Rect& o : others) xs.insert(xs.end(), {o.x1 + room, o.x0 - room - w, o.x0}), ys.insert(ys.end(), {o.y1 + room, o.y0 - room - h, o.y0});
                   for (int k = 1; k <= net; ++k) xs.push_back(core.x0 + room + (core.x1 - core.x0 - 2 * room - w) * k / net), ys.push_back(core.y0 + room + (core.y1 - core.y0 - 2 * room - h) * k / net);
                   std::vector<Rect> out;
                   for (const int64_t y : ys)
                       for (const int64_t x : xs) {
                           const Rect r{x / tech.grid * tech.grid, y / tech.grid * tech.grid, x / tech.grid * tech.grid + w, y / tech.grid * tech.grid + h};
                           if (fits(r, core, others)) out.push_back(r);
                       }
                   return out;
               };
               // As close as they go, from the lower left up: whether they fit at all
               const auto packed = [&](const Rect& core, std::vector<Rect> others) -> std::optional<std::vector<Rect>> {
                   std::vector<Rect> out;
                   for (const Block* b : todo) {
                       const auto all = places(b->master->box, core, others, 0);
                       if (all.empty()) return std::nullopt;
                       out.push_back(*std::min_element(all.begin(), all.end(), [](const Rect& x, const Rect& y) { return std::pair{x.y1, x.x0} < std::pair{y.y1, y.x0}; }));
                       others.push_back(out.back());
                   }
                   return out;
               };
               // ponytail: one block after another, none turned or moved again; trying many orders and turns is the upgrade
               std::map<std::string, Rect> reach;  // of each signal, a box round what is placed of it
               const auto grow = [](std::map<std::string, Rect>& m, const std::string& net, int64_t x, int64_t y) {
                   const auto [it, fresh] = m.emplace(net, Rect{x, y, x, y});
                   if (!fresh) it->second = {std::min(it->second.x0, x), std::min(it->second.y0, y), std::max(it->second.x1, x), std::max(it->second.y1, y)};
               };
               for (const auto& [name, n] : chip.nets)
                   if (!n.supply) for (const auto& t : n.terminals) grow(reach, name, (t.ports[0].r.x0 + t.ports[0].r.x1) / 2, (t.ports[0].r.y0 + t.ports[0].r.y1) / 2);
               std::vector<Rect> where, others = there;
               for (const Block* b : todo) {
                   const Rect& box = b->master->box;
                   const auto all = places(box, chip.core, others, 40);
                   double least = 1e300;
                   std::optional<Rect> best;
                   for (const Rect& r : all) {
                       double cost = 1e-3 * (std::abs(double(r.x0 + r.x1 - chip.core.x0 - chip.core.x1)) + std::abs(double(r.y0 + r.y1 - chip.core.y0 - chip.core.y1)));  // else the middle
                       for (const Pin& p : b->master->pins) {
                           const auto net = b->nets.find(p.name);
                           const auto at = net == b->nets.end() ? reach.end() : reach.find(net->second);
                           if (at == reach.end()) continue;
                           const double x = double(r.x0 - box.x0 + (p.r.x0 + p.r.x1) / 2), y = double(r.y0 - box.y0 + (p.r.y0 + p.r.y1) / 2);
                           const Rect& s = at->second;
                           cost += std::max({0., double(s.x0) - x, x - double(s.x1)}) + std::max({0., double(s.y0) - y, y - double(s.y1)});
                       }
                       if (cost < least) least = cost, best = r;
                   }
                   if (!best) break;
                   where.push_back(*best), others.push_back(*best);
                   for (const Pin& p : b->master->pins)
                       if (const auto net = b->nets.find(p.name); net != b->nets.end() && thin.count(net->second)) grow(reach, net->second, best->x0 - box.x0 + (p.r.x0 + p.r.x1) / 2, best->y0 - box.y0 + (p.r.y0 + p.r.y1) / 2);
               }
               if (where.size() < todo.size()) {
                   const auto tight = packed(chip.core, there);
                   if (!tight) {
                       const int64_t rim = chip.ring.inset + chip.ring.depth, ten = std::llround(10e-6 / tech.metersPerDbu);
                       int64_t die = 2 * rim;
                       std::vector<Rect> none;
                       while (!packed({rim, rim, die - rim, die - rim}, none)) die += ten;
                       for (const Block& b : chip.blocks) if (b.at) die = 0;  // moved by hand: how large is theirs to say
                       throw std::invalid_argument("the blocks do not fit in the pad ring with " + um(tech, double(room)) + " um round each for its wires" + (die ? ": the die has to be " + um(tech, std::ceil(double(die) / double(ten)) * double(ten)) + " um a side at least (Pad Ring again)"
                                                                                                                                                                 : " where those placed by hand now stand: move them, or take them out and have all of them placed"));
                   }
                   where = *tight;
               }
               QJsonArray placed;
               l.change("place the blocks of " + cell, [&] {
                   for (size_t k = 0; k < todo.size(); ++k) {
                       const Block& b = *todo[k];
                       oadb::LayoutInstance i;
                       if (b.lib != str(a, "library")) i.lib = b.lib;
                       i.cell = b.cell, i.at = {where[k].x0 - b.master->box.x0, where[k].y0 - b.master->box.y0};
                       l.addLayoutInstance(cell, view, i);
                       const double u = tech.metersPerDbu * 1e6;
                       placed.append(QJsonObject{{"instance", q(b.name)}, {"cell", q(b.cell)}, {"box_um", QJsonArray{double(where[k].x0) * u, double(where[k].y0) * u, double(where[k].x1) * u, double(where[k].y1) * u}}});
                   }
               });
               return QJsonValue(QJsonObject{{"placed", placed}, {"room_um", double(room) * tech.metersPerDbu * 1e6}});
           }});

    r.add({"layout_route_chip", "Wires a chip's top as its schematic says: its blocks, any number of them and turned any way, to each other and to the pads of its ring, and every supply from the pads' rails (or from the pad that brings it in) to each block's ring "
                                "or wide pin, or by a square of vias beside a block whose supply pin is small. Widths and metals are the kit's (chip.wires). Wires that are there are kept and used. Returns each net's length and width (least_um: where it is narrowest, "
                                "at a small pin), and those it found no way for, each with why: nothing is drawn for them. One undo step; check it with verify_drc and verify_lvs.",
           object({{"library", param("string", "library name")}, {"cell", param("string", "the chip's top cell")}},
                  {{"view", param("string", "the layout view (default \"layout\")")}, {"schematic", param("string", "the schematic view (default \"schematic\")")},
                   {"supplies", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "string"}}}, {"description", "more nets to wire as supplies: those of supply pads, of blocks' rings and of generated layouts' ties are known"}}},
                   {"supply_um", param("number", "how wide a supply's wire is, in microns (default: the kit's)")}, {"signal_um", param("number", "and a signal's")}}),
           [](Context& c, const QJsonObject& a) {
               oadb::Library& l = c.workspace.library(str(a, "library"));
               const std::string cell = str(a, "cell"), view = a.contains("view") ? str(a, "view") : "layout";
               Chip chip = chipOf(c, str(a, "library"), cell, view, a.contains("schematic") ? str(a, "schematic") : "schematic");
               const layout::Tech& tech = chip.tech;
               layout::ChipPlan plan;
               plan.core = chip.core, plan.wires = chip.wires;
               for (const auto& [key, width, first, last] : {std::tuple{"supply_um", &plan.wires.supply, plan.wires.supplyFrom, plan.wires.supplyTo}, {"signal_um", &plan.wires.signal, plan.wires.signalFrom, plan.wires.signalTo}}) {
                   if (!a.contains(key)) continue;
                   *width = std::llround(a[key].toDouble() * 1e-6 / tech.metersPerDbu);
                   int64_t least = 0;
                   for (int m = first; m <= last; ++m) least = std::max(least, tech.metals[size_t(m)].minWidth);
                   if (*width < least || *width % (2 * tech.grid)) throw std::invalid_argument(std::string(key) + " is " + QString::number(double(least) * tech.metersPerDbu * 1e6).toStdString() + " or more, by steps of " + QString::number(double(2 * tech.grid) * tech.metersPerDbu * 1e6).toStdString());
               }
               for (const auto& v : a["supplies"].toArray()) {
                   const auto n = chip.nets.find(v.toString().toStdString());
                   if (n == chip.nets.end()) throw std::invalid_argument("no net " + v.toString().toStdString() + " is on a pad or a block");
                   n->second.supply = true;
               }
               if (chip.blocks.empty()) throw std::invalid_argument("the schematic of " + cell + " places no block");
               for (const Block& b : chip.blocks) {
                   if (!b.at) throw std::invalid_argument(b.name + " (" + b.cell + ") is not placed: Create > Chip's Blocks (layout_place_blocks), or place it by hand");
                   if (b.box.x0 < chip.core.x0 || b.box.y0 < chip.core.y0 || b.box.x1 > chip.core.x1 || b.box.y1 > chip.core.y1) throw std::invalid_argument(b.name + " (" + b.cell + ") reaches over the pads, or outside them");
                   for (const Block& o : chip.blocks)
                       if (&o < &b && o.box.x0 < b.box.x1 && b.box.x0 < o.box.x1 && o.box.y0 < b.box.y1 && b.box.y0 < o.box.y1) throw std::invalid_argument(o.name + " and " + b.name + " overlap");
               }
               for (const auto& [name, n] : chip.nets) if (n.terminals.size() > 1) plan.nets.push_back(n);
               std::set<std::string> routed;
               for (const auto& n : plan.nets) routed.insert(n.name);
               for (const auto& [name, n] : chip.nets)
                   if (!routed.count(name)) for (const auto& t : n.terminals) for (const auto& p : t.ports) chip.others.push_back({false, p.metal, p.r, -1});
               // The blocks' own metal: all of it where a signal's pin is inside, else that on the metals supplies run on
               std::map<const Master*, std::vector<layout::Metal>> own;
               for (const Block& b : chip.blocks) {
                   layout::ChipBlock one{b.name, b.box, {}, false};
                   for (const auto& n : plan.nets)
                       for (const auto& t : n.terminals)
                           if (t.name.rfind(b.name + "'s ", 0) == 0 && std::none_of(t.ports.begin(), t.ports.end(), [&](const auto& p) { return p.side >= 0 || (n.supply && p.metal >= plan.wires.supplyFrom); })) one.open = true;
                   const auto [it, fresh] = own.try_emplace(b.master);
                   if (fresh) it->second = layout::metalOf(c.workspace, tech, b.lib, b.cell, "layout");
                   for (const layout::Metal& p : it->second)
                       if (one.open || (p.cut ? p.index >= plan.wires.supplyFrom && p.index < plan.wires.supplyTo : p.index >= plan.wires.supplyFrom && p.index <= plan.wires.supplyTo)) one.metal.push_back({p.cut, p.index, layout::placed(*b.at, p.r), -1});
                   plan.blocks.push_back(std::move(one));
               }
               // The top's own wires, and what else is placed in the core
               for (const auto& s : l.layoutShapes(cell, view)) {
                   if (s.kind == "text") continue;
                   const auto put = [&](bool cut, int index) {
                       if (const auto region = layout::regionOf(s)) {
                           for (const layout::Rect& r2 : *region) plan.drawn.push_back({cut, index, r2, -1});
                       } else {
                           layout::Rect b{INT64_MAX, INT64_MAX, INT64_MIN, INT64_MIN};
                           for (const auto& p : s.points) b = {std::min(b.x0, p.x - s.width / 2), std::min(b.y0, p.y - s.width / 2), std::max(b.x1, p.x + s.width / 2), std::max(b.y1, p.y + s.width / 2)};
                           plan.drawn.push_back({cut, index, b, -1});
                       }
                   };
                   for (size_t m = 0; m < tech.metals.size(); ++m) if (tech.metals[m].layer == layout::LayerKey{s.layer, s.datatype}) put(false, int(m));
                   for (size_t v = 0; v < tech.vias.size(); ++v) if (tech.vias[v].cutLayer == layout::LayerKey{s.layer, s.datatype}) put(true, int(v));
               }
               for (const int64_t k : chip.rest) {
                   const auto& i = chip.instances[size_t(k)];
                   for (const layout::Metal& p : layout::metalOf(c.workspace, tech, i.lib.empty() ? str(a, "library") : i.lib, i.cell, i.view.empty() ? "layout" : i.view)) {
                       const layout::Rect r2 = layout::placed(i, p.r);
                       if (r2.x1 > chip.core.x0 && r2.x0 < chip.core.x1 && r2.y1 > chip.core.y0 && r2.y0 < chip.core.y1) plan.drawn.push_back({p.cut, p.index, r2, -1});
                   }
               }
               plan.others = std::move(chip.others);
               const layout::ChipRouted found = layout::routeChip(tech, plan);
               QJsonArray nets, failed, already;
               size_t shapes = 0;
               const double u = tech.metersPerDbu * 1e6;
               l.change("route " + cell, [&] {
                   for (const auto& n : found.nets) {
                       l.addLayoutObjects(cell, view, n.shapes, {});
                       shapes += n.shapes.size();
                       const bool supplied = chip.nets.at(n.name).supply;
                       nets.append(QJsonObject{{"net", q(n.name)}, {"supply", supplied}, {"length_um", std::round(n.um * 10) / 10}, {"width_um", double(n.width) * u}, {"least_um", double(n.least) * u}});
                   }
               });
               for (const auto& [name, why] : found.failed) failed.append(QJsonObject{{"net", q(name)}, {"why", q(why)}});
               for (const auto& name : found.already) already.append(q(name));
               return QJsonValue(QJsonObject{{"routed", nets}, {"failed", failed}, {"already", already}, {"shapes", double(shapes)}});
           }});
}

}  // namespace cmd
