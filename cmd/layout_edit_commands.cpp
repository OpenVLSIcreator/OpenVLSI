// Layout editing as commands: shapes, instances, vias, pins and stretching; transistors and ties drawn from the process's
// rules; a layout generated from its schematic, and how much of it is wired.
#include "cmd/devices.h"
#include "cmd/registry.h"
#include "layout/blocks.h"
#include "layout/hand_soc.h"
#include "layout/stack.h"
#include "layout/connectivity.h"
#include "layout/flatten.h"
#include "layout/pcell.h"
#include "layout/region.h"
#include "layout/route.h"
#include "oadb/oadb.h"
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

const QJsonObject kLib = param("string", "library name"), kCell = param("string", "cell name"), kView = param("string", "the layout view (default \"layout\")");
const QJsonObject kLayerParam = param("string", "a layer: Metal1, Metal1.pin, or numbers 8/0");

std::string str(const QJsonObject& a, const char* k) { return a[k].toString().toStdString(); }
std::string viewOf(const QJsonObject& a) { return a.contains("view") ? str(a, "view") : "layout"; }
oadb::Library& libOf(Context& c, const QJsonObject& a) { return c.workspace.library(str(a, "library")); }
QString q(const std::string& s) { return QString::fromStdString(s); }

const layout::Tech* attached(const oadb::Library& l) {
    const auto name = l.libraryProp("tech");
    if (!name) return nullptr;
    const layout::Tech* t = layout::findTech(QJsonDocument::fromJson(QByteArray::fromStdString("[" + *name + "]")).array()[0].toString().toStdString());
    if (!t) throw std::runtime_error("library " + l.name() + " attaches an unknown process " + *name);
    if (const auto u = l.libraryProp("metersPerDbu"); u && std::abs(std::stod(*u) / t->metersPerDbu - 1) > 1e-6)
        throw std::runtime_error("the kit " + t->kit + " has another unit_um than when library " + l.name() + " was attached to it: what is drawn would change size");
    return t;
}
const layout::Tech& needTech(const oadb::Library& l) {
    const layout::Tech* t = attached(l);
    if (!t) throw std::runtime_error("library " + l.name() + " has no process attached (layout_tech_set)");
    return *t;
}
layout::LayerKey layerOf(const oadb::Library& l, const std::string& name) {
    const auto k = layout::layerNamed(attached(l), name);
    if (!k) throw std::invalid_argument("no layer '" + name + "'" + (attached(l) ? " in " + attached(l)->name : ": without a process, give numbers, as 8/0"));
    return *k;
}
void needLayoutView(const oadb::Library& l, const std::string& cell, const std::string& view) {
    if (l.viewType(cell, view) != "layout") throw std::invalid_argument(cell + "/" + view + " is not a layout view");
}
int64_t whole(const QJsonValue& v, const char* what) {
    const double d = v.toDouble();
    if (d != std::floor(d) || std::abs(d) > 2e9) throw std::invalid_argument(std::string(what) + " must be a whole number of database units that fits GDS");
    return (int64_t)d;
}
oadb::Point pointOf(const QJsonValue& v) {
    const QJsonArray a = v.toArray();
    if (a.size() != 2) throw std::invalid_argument("a point is [x, y]");
    return {whole(a[0], "x"), whole(a[1], "y")};
}
std::vector<oadb::Point> pointsOf(const QJsonValue& v) {
    std::vector<oadb::Point> out;
    for (const auto& p : v.toArray()) out.push_back(pointOf(p));
    return out;
}
QJsonArray json(const std::vector<oadb::Point>& ps) {
    QJsonArray a;
    for (const auto& p : ps) a.append(QJsonArray{(double)p.x, (double)p.y});
    return a;
}
std::vector<int64_t> idsOf(const QJsonObject& a, const char* key) {
    std::vector<int64_t> out;
    for (const auto& v : a[key].toArray()) out.push_back(whole(v, "an object's id"));
    return out;
}
const QJsonObject kPointList = {{"type", "array"}, {"description", "points [[x, y], ...], in database units"},
                                {"items", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "number"}}}}}};
const QJsonObject kIdList = {{"type", "array"}, {"description", "object ids (layout_objects_get)"}, {"items", QJsonObject{{"type", "number"}}}};

constexpr int kAllLevels = 100;  // deeper than any chip's hierarchy

layout::Region areaOf(const oadb::LayoutShape& s) {
    const auto r = layout::regionOf(s);
    if (!r) throw std::invalid_argument("shape " + std::to_string(s.id) + " is a text, or has a slanted side, a round end or an odd width: only right-angled areas can be joined and cut");
    return *r;
}
// The shapes chosen, by layer, their texts left out
std::map<layout::LayerKey, std::vector<oadb::LayoutShape>> byLayer(const oadb::Library& l, const std::string& cell, const std::string& view, const std::vector<int64_t>& ids) {
    std::map<layout::LayerKey, std::vector<oadb::LayoutShape>> out;
    const std::set<int64_t> wanted(ids.begin(), ids.end());
    size_t met = 0;
    for (const auto& s : l.layoutShapes(cell, view))
        if (wanted.count(s.id)) {
            ++met;
            if (s.kind != "text") out[{s.layer, s.datatype}].push_back(s);
        }
    if (met != wanted.size()) throw std::invalid_argument("an id is not a shape of this view");
    if (out.empty()) throw std::invalid_argument("no shapes given");
    return out;
}
layout::Region areaOf(const std::vector<oadb::LayoutShape>& shapes) {
    layout::Region all;
    for (const auto& s : shapes) {
        const layout::Region r = areaOf(s);
        all.insert(all.end(), r.begin(), r.end());
    }
    return layout::combine(all, {}, layout::Op::Or);
}
std::vector<int64_t> idsOf(const std::vector<oadb::LayoutShape>& shapes) {
    std::vector<int64_t> out;
    for (const auto& s : shapes) out.push_back(s.id);
    return out;
}

// A master cell's layout view, generated once: the name holds every parameter, so the same size is the same master
std::string ensureMaster(oadb::Library& l, const layout::Generated& g, const std::string& name, const layout::Tech& t) {
    bool have = false;
    for (const auto& c : l.cells()) have = have || c == name;
    if (have) {
        for (const auto& v : l.views(name))
            if (v.name == "layout") return name;
    } else {
        l.createCell(name);
    }
    l.createView(name, "layout", "layout");
    l.setProp(name, "layout", "metersPerDbu", QString::number(t.metersPerDbu, 'g', 17).toStdString());
    QJsonObject terminals;
    for (const auto& [term, rects] : g.terminals) {
        QJsonArray list;
        for (const auto& [metal, r] : rects) list.append(QJsonArray{metal, (double)r.x0, (double)r.y0, (double)r.x1, (double)r.y1});
        terminals[q(term)] = list;
    }
    l.setProp(name, "layout", "terminals", QJsonDocument(terminals).toJson(QJsonDocument::Compact).toStdString());
    l.addLayoutObjects(name, "layout", g.shapes, {});
    return name;
}

}  // namespace

namespace {
// A chip put together by hand, to and from what hand_soc gives and takes
layout::ManualSocDesignState socOf(const QJsonObject& p) {
    layout::ManualSocDesignState ds = layout::buildDefaultManualSocFloorplan();
    if (p.isEmpty()) return ds;
    const auto point = [](const QJsonValue& v) { const QJsonArray a = v.toArray(); if (a.size() != 2) throw std::invalid_argument("a point is [x, y], in um"); return QPointF(a[0].toDouble(), a[1].toDouble()); };
    const auto gds = [&](const QString& name) { for (const auto& l : ds.layers) if (l.name == name) return l.gdsLayer; throw std::invalid_argument("no layer " + name.toStdString()); };
    if (p.contains("die")) { const QPointF d = point(p["die"]); ds.dieWidthUm = d.x(), ds.dieHeightUm = d.y(); }
    if (p.contains("margin_um")) ds.coreMarginUm = p["margin_um"].toDouble();
    if (!(ds.coreMarginUm >= 0 && ds.dieWidthUm > 2 * ds.coreMarginUm && ds.dieHeightUm > 2 * ds.coreMarginUm)) throw std::invalid_argument("the die is larger than its margins");
    if (p.contains("blocks")) {
        ds.blocks.clear();
        for (const auto& v : p["blocks"].toArray()) {
            const QJsonObject o = v.toObject();
            layout::ManualMacroBlock b;
            b.name = o["name"].toString(), b.role = o["role"].toString(), b.domain = o["kind"].toString("Digital"), b.color = o["color"].toString("#0284c7");
            const QPointF at = point(o["at"]), size = point(o["size"]);
            b.xUm = at.x(), b.yUm = at.y(), b.wUm = size.x(), b.hUm = size.y(), b.rotDeg = o["turned"].toInt(), b.haloUm = o["halo_um"].toDouble(15), b.hasGuardRing = o["guard_ring"].toBool();
            if (!oadb::validName(b.name.toStdString()) || !(b.wUm > 0 && b.hUm > 0) || b.rotDeg % 90) throw std::invalid_argument("a block has a name, a size above 0, and is turned by quarters");
            ds.blocks.push_back(b);
        }
    }
    if (p.contains("wires")) {
        ds.wires.clear();
        for (const auto& v : p["wires"].toArray()) {
            const QJsonObject o = v.toObject();
            layout::ManualWireRoute w;
            w.net = o["net"].toString(), w.layerName = o["layer"].toString("M3"), w.gdsLayer = gds(w.layerName), w.widthUm = o["width_um"].toDouble(5), w.busBits = o["bits"].toInt(1), w.shielded = o["shielded"].toBool();
            for (const auto& q : o["points"].toArray()) w.pointsUm.push_back(point(q));
            for (const auto& q : o["vias"].toArray()) w.viaPointsUm.push_back(point(q));
            if (w.net.isEmpty() || w.pointsUm.size() < 2 || !(w.widthUm > 0)) throw std::invalid_argument("a wire has a net, a width above 0 and two points at least");
            ds.wires.push_back(w);
        }
    }
    if (p.contains("pins")) {
        ds.pins.clear();
        for (const auto& v : p["pins"].toArray()) { const QJsonObject o = v.toObject(); ds.pins.push_back({o["name"].toString(), o["layer"].toString("M3"), gds(o["layer"].toString("M3")), point(o["at"])}); }
    }
    layout::recomputeManualSocMetricsAndDrc(ds);
    return ds;
}

QJsonObject socJson(const layout::ManualSocDesignState& ds) {
    const auto xy = [](const QPointF& p) { return QJsonArray{p.x(), p.y()}; };
    const auto way = [&](const std::vector<QPointF>& ps) { QJsonArray out; for (const auto& p : ps) out.append(xy(p)); return out; };
    QJsonArray blocks, wires, pins, links, wrong, layers;
    for (const auto& b : ds.blocks) blocks.append(QJsonObject{{"name", b.name}, {"role", b.role}, {"kind", b.domain}, {"color", b.color}, {"at", QJsonArray{b.xUm, b.yUm}}, {"size", QJsonArray{b.wUm, b.hUm}}, {"turned", b.rotDeg}, {"halo_um", b.haloUm}, {"guard_ring", b.hasGuardRing}});
    for (const auto& w : ds.wires) wires.append(QJsonObject{{"net", w.net}, {"layer", w.layerName}, {"width_um", w.widthUm}, {"bits", w.busBits}, {"shielded", w.shielded}, {"points", way(w.pointsUm)}, {"vias", way(w.viaPointsUm)}});
    for (const auto& p : ds.pins) pins.append(QJsonObject{{"name", p.name}, {"layer", p.layerName}, {"at", xy(p.atUm)}});
    for (const auto& e : ds.ratsnest) links.append(QJsonObject{{"net", e.net}, {"from", e.fromBlock}, {"to", e.toBlock}, {"points", QJsonArray{xy(e.p0Um), xy(e.p1Um)}}, {"joined", e.routed}});
    for (const auto& d : ds.drcIssues) wrong.append(QJsonObject{{"rule", d.rule}, {"error", d.severity == "ERROR"}, {"of", d.target}, {"message", d.message}, {"box", QJsonArray{d.boxUm.left(), d.boxUm.top(), d.boxUm.right(), d.boxUm.bottom()}}});
    for (const auto& l : ds.layers) layers.append(QJsonObject{{"name", l.name}, {"color", l.color}, {"runs", l.prefDir}});
    return {{"die", QJsonArray{ds.dieWidthUm, ds.dieHeightUm}}, {"margin_um", ds.coreMarginUm}, {"blocks", blocks}, {"wires", wires}, {"pins", pins}, {"links", links}, {"wrong", wrong}, {"layers", layers}, {"links_mm", ds.totalHpwlMm}, {"filled_percent", ds.macroUtilPct}};
}
}  // namespace

void addLayoutEditCommands(Registry& r) {
    const QJsonObject kTransistor{{"type", "string"}, {"x-choices", true}, {"description", "nmos or pmos, the process's first of each, or a transistor by its name in the process's kit (layout_devices)"}};
    r.add({"layout_tech_set", "Attaches a process to a library: its layers, metals, vias and generators become available to its layouts.",
           object({{"library", kLib}, {"tech", QJsonObject{{"type", "string"}, {"x-choices", true}, {"description", "the process: layout_tech_get without a library lists them; a kit of your own adds one (kit_create)"}}}}),
           [](Context& c, const QJsonObject& a) {
               layout::attachTech(libOf(c, a), str(a, "tech"));
               return a["tech"].toVariant().toJsonValue();
           }});
    r.add({"layout_tech_get", "A library's process with its metals, vias, layers and stack (each layer that has a thickness: from z0_um to z1_um above the silicon); without a library, the processes known.",
           object({}, {{"library", kLib}}),
           [](Context& c, const QJsonObject& a) {
               if (!a.contains("library")) {
                   QJsonArray names;
                   for (const auto& n : layout::techNames()) names.append(q(n));
                   return QJsonValue(names);
               }
               const layout::Tech& t = needTech(libOf(c, a));
               QJsonArray layers, metals, vias;
               for (const auto& l : t.layers) layers.append(QJsonObject{{"name", q(l.name)}, {"layer", l.layer}, {"datatype", l.datatype}, {"color", q(l.color)}});
               for (const auto& m : t.metals) metals.append(QJsonObject{{"name", q(m.name)}, {"minWidth", (double)m.minWidth}, {"minSpace", (double)m.minSpace}});
               for (const auto& v : t.vias) vias.append(QJsonObject{{"name", q(v.name)}, {"lower", q(t.metals[v.lower].name)}, {"upper", q(t.metals[v.upper].name)}, {"cut", (double)v.cut}});
               QJsonObject out{{"name", q(t.name)}, {"grid", (double)t.grid}, {"layers", layers}, {"metals", metals}, {"vias", vias}};
               QJsonArray stack;
               static const char* const kinds[] = {"silicon", "gate", "cut", "metal", "plate"};
               for (const auto& [key, l] : layout::stackOf(t)) stack.append(QJsonObject{{"name", q(l.name)}, {"layer", key.first}, {"datatype", key.second}, {"z0_um", l.z0}, {"z1_um", l.z1}, {"kind", kinds[l.kind]}});
               out["stack"] = stack;
               if (t.cellBoundary) out["cell_boundary"] = QJsonArray{t.cellBoundary->first, t.cellBoundary->second};
               if (t.padRing) out["pad_ring_example"] = t.padRing->example;  // layout_pad_ring's sides, to start from
               return QJsonValue(out);
           },
           true});
    r.add({"wire_field", "The wires a cut meets and the electric field about them, with one of them at 1 V and all else at 0 V: solved in two dimensions, for twelve conductors at most (more says how many others the cut meets). Of a layout "
                         "(library, cell), or of an example (preset: 0 crossing wires, 1 a spiral inductor, 2 a capacitor of fingers, 3 a pair of wires over a shield). In um, fF per um of length, and V per um; "
                         "cap[i][i] is a conductor's capacitance to the silicon, cap[i][j] the one between two.",
           object({}, {{"preset", param("integer", "an example, 0 to 3; 0 where no layout is given")}, {"library", param("string", "of the layout")}, {"cell", param("string", "of the layout")}, {"view", param("string", "layout where not given")},
                       {"cut", param("number", "where to cut, from one side of it (0) to the other (1); the middle where not given")}, {"along_x", param("boolean", "the cut runs along x (default true), or along y")},
                       {"permittivity", param("number", "of what is between the wires; the process's, or 3.9")}, {"conductor", param("integer", "which is at 1 V, of those the cut meets; the first where not given")}}),
           [](Context& c, const QJsonObject& a) {
               double er = 3.9;
               std::vector<layout::Box3D> blocks;
               if (a.contains("library")) {
                   const std::string lib = str(a, "library"), cell = str(a, "cell"), view = a["view"].toString("layout").toStdString();
                   const layout::Tech& t = techFor(c.workspace, lib, cell, view);
                   if (t.permittivity > 0) er = t.permittivity;
                   blocks = layout::extrudeCellView3D(c.workspace, lib, cell, view, &t);
                   if (blocks.empty()) throw std::runtime_error("nothing in " + cell + " has a height to raise it by");
               } else {
                   const int preset = a["preset"].toInt(0);
                   if (preset < 0 || preset > 3) throw std::invalid_argument("the examples are 0 to 3");
                   blocks = layout::buildPreset3DLayout(preset);
               }
               er = a["permittivity"].toDouble(er);
               if (!(er >= 1)) throw std::invalid_argument("a permittivity is at least 1");
               const bool alongX = a["along_x"].toBool(true);
               const int wanted = std::max(0, a["conductor"].toInt(0));
               auto cut = layout::sliceAndSolveCrossSection(blocks, a["cut"].toDouble(0.5), alongX, er, 0);
               if (wanted > 0 && wanted < (int)cut.bars.size()) cut = layout::sliceAndSolveCrossSection(blocks, a["cut"].toDouble(0.5), alongX, er, wanted);
               QJsonArray shapes, bars, cap, field;
               for (const auto& b : blocks) shapes.append(QJsonObject{{"name", b.label}, {"layer", b.layerName}, {"via", b.isVia}, {"color", b.color}, {"box", QJsonArray{b.x0, b.y0, b.x1, b.y1}}, {"z", QJsonArray{b.z0, b.z1}}});
               for (size_t i = 0; i < cut.bars.size(); ++i)
                   bars.append(QJsonObject{{"name", cut.barLabels[i]}, {"color", cut.barColors[i]}, {"ohms_per_um", cut.barSheetOhm[i] / (cut.bars[i].right - cut.bars[i].left)}, {"from", QJsonArray{cut.bars[i].left, cut.bars[i].bottom}}, {"to", QJsonArray{cut.bars[i].right, cut.bars[i].top}}});
               for (const auto& row : cut.field.capFfPerUm) {
                   QJsonArray o;
                   for (const double v : row) o.append(v);
                   cap.append(o);
               }
               for (const double v : cut.field.eMag) field.append(v);
               return QJsonValue(QJsonObject{{"blocks", shapes}, {"at_um", cut.cutCoordUm}, {"along_x", alongX}, {"permittivity", er}, {"conductors", bars}, {"more", cut.more}, {"at_1v", cut.field.excitedBar}, {"cap", cap}, {"why", cut.error},
                                             {"field", QJsonObject{{"nx", cut.field.nx}, {"nz", cut.field.nz}, {"x", QJsonArray{cut.field.xMin, cut.field.xMax}}, {"z", QJsonArray{cut.field.zMin, cut.field.zMax}}, {"most", cut.field.maxEMag}, {"v_per_um", field}}}});
           },
           true});
    const QJsonObject kPlan = param("object", "{die: [w, h], margin_um, blocks: [{name, role, kind: Digital, SRAM or Analog, at: [x, y] (its lower left), size: [w, h], turned: 0 to 270, halo_um, guard_ring, color}], wires: [{net, layer, width_um, bits, shielded, points}], pins: [{name, layer, at}]}, in um; "
                                                "what is not given is as in the plan to start from");
    r.add({"hand_soc", "A chip put together by hand: the plan given, or one to start from, with which blocks are to be joined and are (links), what lies wrong (wrong: over the edge, over another, too near, an analog block with no guard ring, wires "
                       "that touch), how long the links are together and how much of the die is filled.", object({}, {{"plan", kPlan}}),
           [](Context&, const QJsonObject& a) { return QJsonValue(socJson(socOf(a["plan"].toObject()))); }, true});
    r.add({"hand_soc_write", "Writes a chip put together by hand (plan, as hand_soc has it) as a library: a cell with a schematic and a layout for each block, and top's layout with the blocks, wires, guard rings, power ring and pins in place. "
                             "Top's layout is replaced; a block's cell that has shapes keeps them.",
           object({{"library", param("string", "made where there is none")}}, {{"top", param("string", "soc_top where not given")}, {"plan", kPlan}}),
           [](Context& c, const QJsonObject& a) {
               const std::string lib = str(a, "library"), top = a["top"].toString("soc_top").toStdString();
               if (!oadb::validName(lib) || !oadb::validName(top)) throw std::invalid_argument("a library and a cell are named with letters, digits and _");
               const auto ds = socOf(a["plan"].toObject());
               int shapes = 0;
               if (!layout::commitManualSocToWorkspace(c.workspace, lib, top, ds, &shapes)) throw std::runtime_error("the chip could not be written");
               return QJsonValue(QJsonObject{{"library", q(lib)}, {"top", q(top)}, {"blocks", (int)ds.blocks.size()}, {"shapes", shapes}});
           }});
    r.add({"chip_package", "How chips are put together, as blocks to draw, in no particular unit: kind 0 a die on its package, 1 memory beside logic on a slab of silicon, 2 a stack of memory, 3 two dies face to face.", object({{"kind", param("integer", "0 to 3")}}),
           [](Context&, const QJsonObject& a) {
               const int kind = a["kind"].toInt(-1);
               if (kind < 0 || kind > 3) throw std::invalid_argument("the kinds are 0 to 3");
               QJsonArray out;
               for (const auto& b : layout::packageBlocks(kind)) out.append(QJsonObject{{"name", b.label}, {"level", b.metalIndex}, {"joins", b.isVia}, {"color", b.color}, {"box", QJsonArray{b.x0, b.y0, b.x1, b.y1}}, {"z", QJsonArray{b.z0, b.z1}}});
               return QJsonValue(out);
           },
           true});

    r.add({"layout_shape_add", "Adds a shape to a layout view: rect (two corners), polygon, path (with width) or text; returns its id. Points are in database units.",
           object({{"library", kLib}, {"cell", kCell}, {"layer", kLayerParam}, {"kind", param("string", "rect, polygon, path or text")}, {"points", kPointList}},
                  {{"view", kView}, {"width", param("number", "a path's width")}, {"pathType", param("integer", "a path's ends: 0 flush, 1 round, 2 extended")},
                   {"text", param("string", "a text's string")}}),
           [](Context& c, const QJsonObject& a) {
               oadb::Library& l = libOf(c, a);
               const std::string cell = str(a, "cell"), view = viewOf(a), kind = str(a, "kind");
               needLayoutView(l, cell, view);
               const layout::LayerKey key = layerOf(l, str(a, "layer"));
               std::vector<oadb::Point> p = pointsOf(a["points"]);
               oadb::LayoutShape s;
               if (kind == "rect") {
                   if (p.size() != 2 || p[0].x == p[1].x || p[0].y == p[1].y) throw std::invalid_argument("a rect is two corners with an area");
                   s = layout::rectShape(key, {std::min(p[0].x, p[1].x), std::min(p[0].y, p[1].y), std::max(p[0].x, p[1].x), std::max(p[0].y, p[1].y)});
               } else {
                   s.layer = key.first;
                   s.datatype = key.second;
                   s.kind = kind;
                   if (kind == "polygon") {
                       if (p.size() < 3) throw std::invalid_argument("a polygon needs three points");
                       if (!(p.front() == p.back())) p.push_back(p.front());
                   } else if (kind == "path") {
                       if (p.size() < 2) throw std::invalid_argument("a path needs two points");
                       s.width = whole(a["width"], "a path's width");
                       if (s.width <= 0) throw std::invalid_argument("a path needs a width");
                       s.pathType = a["pathType"].toInt(0);
                       if (s.pathType != 0 && s.pathType != 1 && s.pathType != 2) throw std::invalid_argument("pathType is 0, 1 or 2");
                   } else if (kind == "text") {
                       if (p.size() != 1) throw std::invalid_argument("a text has one point");
                       if (a["text"].toString().isEmpty()) throw std::invalid_argument("a text needs its string");
                       s.text = str(a, "text");
                   } else {
                       throw std::invalid_argument("no shape kind '" + kind + "' (rect, polygon, path, text)");
                   }
                   s.points = p;
               }
               return QJsonValue((double)l.addLayoutShape(cell, view, s));
           }});

    r.add({"layout_objects_get", "The objects a layout view holds itself (not through its instances): shapes and instances with their ids, or those given; and what layout_objects_add needs to place them elsewhere.",
           object({{"library", kLib}, {"cell", kCell}}, {{"view", kView}, {"shapes", kIdList}, {"instances", kIdList}}),
           [](Context& c, const QJsonObject& a) {
               oadb::Library& l = libOf(c, a);
               const std::string cell = str(a, "cell"), view = viewOf(a);
               needLayoutView(l, cell, view);
               const bool some = a.contains("shapes") || a.contains("instances");
               const auto ws = idsOf(a, "shapes"), wi = idsOf(a, "instances");
               const std::set<int64_t> sset(ws.begin(), ws.end()), iset(wi.begin(), wi.end());
               QJsonArray shapes, instances;
               if (!some || !sset.empty())
                   for (const auto& s : l.layoutShapes(cell, view))
                       if (!some || sset.count(s.id))
                           shapes.append(QJsonObject{{"id", (double)s.id}, {"layer", s.layer}, {"datatype", s.datatype}, {"kind", q(s.kind)}, {"points", json(s.points)},
                                                     {"width", (double)s.width}, {"pathType", s.pathType}, {"text", q(s.text)}});
               if (!some || !iset.empty())
                   for (const auto& i : l.layoutInstances(cell, view))
                       if (!some || iset.count(i.id))
                           instances.append(QJsonObject{{"id", (double)i.id}, {"library", q(i.lib)}, {"cell", q(i.cell)}, {"view", q(i.view)}, {"at", json({i.at})[0]},
                                                        {"angle", i.angle}, {"mag", i.mag}, {"mirrorX", i.mirrorX}, {"cols", i.cols}, {"rows", i.rows}, {"colStep", json({i.colStep})[0]}, {"rowStep", json({i.rowStep})[0]}});
               if (some && (size_t)(shapes.size() + instances.size()) != sset.size() + iset.size()) throw std::invalid_argument("an id is not an object of this view");
               const layout::Tech* t = attached(l);
               return QJsonValue(QJsonObject{{"shapes", shapes}, {"instances", instances}, {"library", a["library"]}, {"metersPerDbu", layout::unitOf(l, cell, view)}, {"tech", t ? q(t->name) : QString()}});
           },
           true});
    r.add({"layout_objects_add", "Adds objects given as layout_objects_get returns them (of any cell: this is Paste), turned by orient about x, y and then offset by dx, dy, as one undo step; returns the new ids. Another process's, or a drawing in another unit, is refused.",
           object({{"library", kLib}, {"cell", kCell}, {"content", param("object", "shapes and instances, as layout_objects_get gives them")}},
                  {{"view", kView}, {"dx", param("number", "database units")}, {"dy", param("number", "database units")},
                   {"orient", QJsonObject{{"type", "string"}, {"description", "how it is turned (default R0)"}, {"enum", QJsonArray{"R0", "R90", "R180", "R270", "MX", "MY", "MXR90", "MYR90"}}}},
                   {"x", param("number", "about which point, database units")}, {"y", param("number", "database units")}}),
           [](Context& c, const QJsonObject& a) {
               oadb::Library& l = libOf(c, a);
               const std::string cell = str(a, "cell"), view = viewOf(a), by = a.contains("orient") ? str(a, "orient") : "R0";
               needLayoutView(l, cell, view);
               const QJsonObject content = a["content"].toObject();
               for (const QString& k : content.keys())
                   if (!QStringList{"shapes", "instances", "library", "metersPerDbu", "tech"}.contains(k)) throw std::invalid_argument("content holds shapes and instances, as layout_objects_get gives them, not '" + k.toStdString() + "'");
               if (content.contains("metersPerDbu") && std::abs(content["metersPerDbu"].toDouble() / layout::unitOf(l, cell, view) - 1) > 1e-6) throw std::invalid_argument("it is drawn in another database unit than " + cell + ": its size would change");
               if (const layout::Tech* t = attached(l); t && !content["tech"].toString().isEmpty() && content["tech"].toString() != q(t->name))
                   throw std::invalid_argument("it is drawn for " + str(content, "tech") + ", and this library is " + t->name + ": the layers are not the same");
               const int64_t dx = whole(a["dx"], "dx"), dy = whole(a["dy"], "dy"), cx = whole(a["x"], "x"), cy = whole(a["y"], "y");
               const auto moved = [&](oadb::Point p) {
                   const oadb::Point t = sch::transform(by, {p.x - cx, p.y - cy});
                   return oadb::Point{t.x + cx + dx, t.y + cy + dy};
               };
               const std::string from = content.contains("library") ? str(content, "library") : str(a, "library");
               QJsonArray newShapes, newInstances;
               l.change("paste in " + cell, [&] {
                   for (const auto& v : content["shapes"].toArray()) {
                       const QJsonObject o = v.toObject();
                       oadb::LayoutShape s;
                       s.layer = (int)whole(o["layer"], "a layer"), s.datatype = (int)whole(o["datatype"], "a datatype"), s.kind = str(o, "kind"), s.points = pointsOf(o["points"]);
                       s.width = whole(o["width"], "a path's width"), s.pathType = o["pathType"].toInt(), s.text = str(o, "text");
                       if (!(s.kind == "polygon" && s.points.size() >= 3) && !(s.kind == "path" && s.points.size() >= 2 && s.width > 0) && !(s.kind == "text" && s.points.size() == 1 && !s.text.empty()))
                           throw std::invalid_argument("a shape is a polygon, a path with a width, or a text with its string");
                       for (auto& p : s.points) p = moved(p);
                       newShapes.append((double)l.addLayoutShape(cell, view, s));
                   }
                   for (const auto& v : content["instances"].toArray()) {
                       const QJsonObject o = v.toObject();
                       oadb::LayoutInstance i;
                       i.lib = str(o, "library"), i.cell = str(o, "cell"), i.view = str(o, "view");
                       if (i.lib.empty() && from != str(a, "library")) i.lib = from;  // "": the library it came from
                       if (i.lib == str(a, "library")) i.lib.clear();
                       i.at = moved(pointOf(o["at"]));
                       i.angle = o["angle"].toDouble(), i.mag = o["mag"].toDouble(1), i.mirrorX = o["mirrorX"].toBool();
                       i.cols = o["cols"].toInt(1), i.rows = o["rows"].toInt(1);
                       if (i.mag <= 0 || i.cols < 1 || i.rows < 1) throw std::invalid_argument("an instance has a size, a column and a row");
                       if (o.contains("colStep")) i.colStep = pointOf(o["colStep"]);
                       if (o.contains("rowStep")) i.rowStep = pointOf(o["rowStep"]);
                       layout::turn(i, by);
                       newInstances.append((double)l.addLayoutInstance(cell, view, i));
                   }
                   if (newShapes.isEmpty() && newInstances.isEmpty()) throw std::invalid_argument("no objects given");
                   if (!newInstances.isEmpty()) layout::Hierarchy check(c.workspace, str(a, "library"), cell, view);  // a missing master or a cycle throws, and takes it all back
               });
               return QJsonValue(QJsonObject{{"shapes", newShapes}, {"instances", newInstances}});
           }});

    r.add({"layout_instance_add", "Places a master in a layout view; returns the instance's id. A placement that would make a cell contain itself is refused.",
           object({{"library", kLib}, {"cell", kCell}, {"master", param("string", "the master cell")}, {"at", param("array", "where, [x, y] in database units")}},
                  {{"view", kView}, {"masterLibrary", param("string", "the master's library, when not this one")}, {"master_library", param("string", "alias for masterLibrary")},
                   {"masterView", param("string", "the master's view")}, {"master_view", param("string", "alias for masterView")},
                   {"angle", param("number", "degrees counter-clockwise: 0, 90, 180 or 270")}, {"mirrorX", param("boolean", "mirrored about the x axis first")},
                   {"cols", param("integer", "array columns")}, {"rows", param("integer", "array rows")},
                   {"colStep", param("array", "column pitch, [dx, dy]")}, {"rowStep", param("array", "row pitch, [dx, dy]")}}),
           [](Context& c, const QJsonObject& a) {
               oadb::Library& l = libOf(c, a);
               const std::string cell = str(a, "cell"), view = viewOf(a);
               needLayoutView(l, cell, view);
               oadb::LayoutInstance i;
               i.lib = a.contains("masterLibrary") ? str(a, "masterLibrary")
                                                   : (a.contains("master_library") ? str(a, "master_library") : "");
               i.cell = str(a, "master");
               i.view = a.contains("masterView") ? str(a, "masterView")
                                                 : (a.contains("master_view") ? str(a, "master_view") : "");
               i.at = pointOf(a["at"]);
               i.angle = a["angle"].toDouble(0);
               if (i.angle != 0 && i.angle != 90 && i.angle != 180 && i.angle != 270) throw std::invalid_argument("an instance's angle is 0, 90, 180 or 270");
               i.mirrorX = a["mirrorX"].toBool(false);
               i.cols = a["cols"].toInt(1);
               i.rows = a["rows"].toInt(1);
               if (i.cols < 1 || i.rows < 1) throw std::invalid_argument("an array has at least one column and row");
               if (a.contains("colStep")) i.colStep = pointOf(a["colStep"]);
               if (a.contains("rowStep")) i.rowStep = pointOf(a["rowStep"]);
               int64_t id = 0;
               // Loaded inside the change: a missing master or a cycle throws and rolls the placement back
               l.change("place " + i.cell + " in " + cell, [&] {
                   id = l.addLayoutInstance(cell, view, i);
                   layout::Hierarchy check(c.workspace, str(a, "library"), cell, view);
               });
               return QJsonValue((double)id);
           }});

    r.add({"layout_objects_move", "Moves shapes and instances of a layout view by dx, dy (one undo step).",
           object({{"library", kLib}, {"cell", kCell}, {"dx", param("number", "database units")}, {"dy", param("number", "database units")}},
                  {{"view", kView}, {"shapes", kIdList}, {"instances", kIdList}}),
           [](Context& c, const QJsonObject& a) {
               oadb::Library& l = libOf(c, a);
               const std::string cell = str(a, "cell"), view = viewOf(a);
               needLayoutView(l, cell, view);
               const auto shapes = idsOf(a, "shapes"), instances = idsOf(a, "instances");
               if (shapes.empty() && instances.empty()) throw std::invalid_argument("no objects given");
               l.moveLayoutObjects(cell, view, shapes, instances, whole(a["dx"], "dx"), whole(a["dy"], "dy"));
               return QJsonValue((int)(shapes.size() + instances.size()));
           }});
    r.add({"layout_objects_copy", "Copies shapes and instances of a layout view, offset by dx, dy, and again from there for more copies; returns the new ids (one undo step).",
           object({{"library", kLib}, {"cell", kCell}, {"dx", param("number", "database units")}, {"dy", param("number", "database units")}},
                  {{"view", kView}, {"shapes", kIdList}, {"instances", kIdList}, {"copies", param("integer", "how many (default 1)")}}),
           [](Context& c, const QJsonObject& a) {
               oadb::Library& l = libOf(c, a);
               const std::string cell = str(a, "cell"), view = viewOf(a);
               needLayoutView(l, cell, view);
               const auto ws = idsOf(a, "shapes"), wi = idsOf(a, "instances");
               if (ws.empty() && wi.empty()) throw std::invalid_argument("no objects given");
               const std::set<int64_t> sset(ws.begin(), ws.end()), iset(wi.begin(), wi.end());
               const int64_t dx = whole(a["dx"], "dx"), dy = whole(a["dy"], "dy");
               const int copies = a["copies"].toInt(1);
               if (copies < 1 || copies > 10000) throw std::invalid_argument("copies is 1 to 10000");
               QJsonArray newShapes, newInstances;
               size_t found = 0;
               l.change("copy in " + cell, [&] {
                   for (auto s : l.layoutShapes(cell, view))
                       if (sset.count(s.id)) {
                           ++found;
                           for (int k = 0; k < copies; ++k) {
                               for (auto& p : s.points) p = {p.x + dx, p.y + dy};
                               newShapes.append((double)l.addLayoutShape(cell, view, s));
                           }
                       }
                   for (auto i : l.layoutInstances(cell, view))
                       if (iset.count(i.id)) {
                           ++found;
                           for (int k = 0; k < copies; ++k) {
                               i.at = {i.at.x + dx, i.at.y + dy};
                               newInstances.append((double)l.addLayoutInstance(cell, view, i));
                           }
                       }
                   if (found != sset.size() + iset.size()) throw std::invalid_argument("an id is not an object of this view");
               });
               return QJsonValue(QJsonObject{{"shapes", newShapes}, {"instances", newInstances}});
           }});
    r.add({"layout_objects_turn", "Turns or mirrors shapes and instances of a layout view together about a point (one undo step): R90 is a quarter turn counter-clockwise, MY swaps left and right, MX top and bottom.",
           object({{"library", kLib}, {"cell", kCell}, {"orient", QJsonObject{{"type", "string"}, {"description", "how"}, {"enum", QJsonArray{"R90", "R180", "R270", "MX", "MY", "MXR90", "MYR90"}}}},
                   {"x", param("number", "the point, database units")}, {"y", param("number", "database units")}},
                  {{"view", kView}, {"shapes", kIdList}, {"instances", kIdList}}),
           [](Context& c, const QJsonObject& a) {
               oadb::Library& l = libOf(c, a);
               const std::string cell = str(a, "cell"), view = viewOf(a), by = str(a, "orient");
               needLayoutView(l, cell, view);
               const oadb::Point about{whole(a["x"], "x"), whole(a["y"], "y")};
               const auto turn = [&](oadb::Point p) {
                   const oadb::Point t = sch::transform(by, {p.x - about.x, p.y - about.y});
                   return oadb::Point{t.x + about.x, t.y + about.y};
               };
               const auto ws = idsOf(a, "shapes"), wi = idsOf(a, "instances");
               const std::set<int64_t> sset(ws.begin(), ws.end()), iset(wi.begin(), wi.end());
               if (sset.empty() && iset.empty()) throw std::invalid_argument("no objects given");
               size_t met = 0;
               l.change("turn in " + cell, [&] {
                   for (auto s : l.layoutShapes(cell, view)) {
                       if (!sset.count(s.id)) continue;
                       for (auto& p : s.points) p = turn(p);
                       l.replace(cell, view, s);
                       ++met;
                   }
                   for (auto i : l.layoutInstances(cell, view)) {
                       if (!iset.count(i.id)) continue;
                       layout::turn(i, by);
                       i.at = turn(i.at);
                       l.replace(cell, view, i);
                       ++met;
                   }
                   if (met != sset.size() + iset.size()) throw std::invalid_argument("an id is not an object of this view");
               });
               return QJsonValue((int)met);
           }});
    r.add({"layout_objects_set", "Sets properties of shapes and instances of a layout view, the same on each (one undo step): this is the Properties panel. A shape has layer and x, y (its box's lower left corner: it moves); a rectangle w and h; a path "
                                 "width and pathType; a text text. An instance has master, library, x, y (its origin), angle, mirrorX, cols, rows, colStep and rowStep [dx, dy].",
           object({{"library", kLib}, {"cell", kCell}, {"values", param("object", "the properties to set, by name; lengths in database units")}}, {{"view", kView}, {"shapes", kIdList}, {"instances", kIdList}}),
           [](Context& c, const QJsonObject& a) {
               oadb::Library& l = libOf(c, a);
               const std::string cell = str(a, "cell"), view = viewOf(a);
               needLayoutView(l, cell, view);
               const QJsonObject values = a["values"].toObject();
               if (values.isEmpty()) throw std::invalid_argument("no values given");
               const auto ws = idsOf(a, "shapes"), wi = idsOf(a, "instances");
               const std::set<int64_t> sset(ws.begin(), ws.end()), iset(wi.begin(), wi.end());
               if (sset.empty() && iset.empty()) throw std::invalid_argument("no objects given");
               const auto known = [&](const std::string& what, std::initializer_list<const char*> names) {
                   for (const QString& k : values.keys())
                       if (std::find(names.begin(), names.end(), k) == names.end()) throw std::invalid_argument(what + " has no '" + k.toStdString() + "'");
               };
               const auto has = [&](const char* k) { return values.contains(k); };
               const auto length = [&](const char* k) {
                   if (!values[k].isDouble()) throw std::invalid_argument(std::string(k) + " is a number");
                   return whole(values[k], k);
               };
               const auto word = [&](const char* k) {
                   if (values[k].toString().isEmpty()) throw std::invalid_argument(std::string(k) + " is a text, and not an empty one");
                   return str(values, k);
               };
               const auto count = [&](const char* k) {
                   if (length(k) < 1 || length(k) > 100000) throw std::invalid_argument("an array has at least one column and row");
                   return (int)length(k);
               };
               size_t met = 0;
               l.change("set " + values.keys().join(", ").toStdString() + " in " + cell, [&] {
                   for (auto s : l.layoutShapes(cell, view)) {
                       if (!sset.count(s.id)) continue;
                       ++met;
                       const auto box = layout::rectangleOf(s);
                       if (s.kind == "path") known("a path", {"layer", "x", "y", "width", "pathType"});
                       else if (s.kind == "text") known("a text", {"layer", "x", "y", "text"});
                       else if (box) known("a rectangle", {"layer", "x", "y", "w", "h"});
                       else known("a polygon", {"layer", "x", "y"});
                       if (has("layer")) std::tie(s.layer, s.datatype) = layerOf(l, word("layer"));
                       if (has("text")) s.text = word("text");
                       if (has("width") && (s.width = length("width")) <= 0) throw std::invalid_argument("a path needs a width");
                       if (has("pathType")) {
                           s.pathType = (int)length("pathType");
                           if (s.pathType < 0 || s.pathType > 2) throw std::invalid_argument("pathType is 0, 1 or 2");
                       }
                       if (has("w") || has("h")) {
                           const int64_t w = has("w") ? length("w") : box->x1 - box->x0, h = has("h") ? length("h") : box->y1 - box->y0;
                           if (w <= 0 || h <= 0) throw std::invalid_argument("a rectangle has a width and a height");
                           s.points = layout::rectShape({s.layer, s.datatype}, {box->x0, box->y0, box->x0 + w, box->y0 + h}).points;
                       }
                       if (has("x") || has("y")) {
                           int64_t x = INT64_MAX, y = INT64_MAX;
                           for (const auto& p : s.points) x = std::min(x, p.x), y = std::min(y, p.y);
                           const int64_t dx = has("x") ? length("x") - x : 0, dy = has("y") ? length("y") - y : 0;
                           for (auto& p : s.points) p = {p.x + dx, p.y + dy};
                       }
                       l.replace(cell, view, s);
                   }
                   for (auto i : l.layoutInstances(cell, view)) {
                       if (!iset.count(i.id)) continue;
                       ++met;
                       known("an instance", {"master", "library", "x", "y", "angle", "mirrorX", "cols", "rows", "colStep", "rowStep"});
                       if (has("master")) i.cell = word("master");
                       if (has("library")) i.lib = str(values, "library") == str(a, "library") ? "" : str(values, "library");
                       if (has("x")) i.at.x = length("x");
                       if (has("y")) i.at.y = length("y");
                       if (has("angle")) {
                           i.angle = values["angle"].toDouble(-1);
                           if (i.angle != 0 && i.angle != 90 && i.angle != 180 && i.angle != 270) throw std::invalid_argument("an instance's angle is 0, 90, 180 or 270");
                       }
                       if (has("mirrorX")) {
                           if (!values["mirrorX"].isBool()) throw std::invalid_argument("mirrorX is true or false");
                           i.mirrorX = values["mirrorX"].toBool();
                       }
                       if (has("cols")) i.cols = count("cols");
                       if (has("rows")) i.rows = count("rows");
                       if (has("colStep")) i.colStep = pointOf(values["colStep"]);
                       if (has("rowStep")) i.rowStep = pointOf(values["rowStep"]);
                       if ((i.cols > 1 && i.colStep == oadb::Point{}) || (i.rows > 1 && i.rowStep == oadb::Point{})) {
                           // An array with no pitch yet: its cells side by side, by the master's own box
                           const layout::Box b = layout::Hierarchy(c.workspace, i.lib.empty() ? str(a, "library") : i.lib, i.cell, i.view.empty() ? "layout" : i.view).box();
                           if (i.cols > 1 && i.colStep == oadb::Point{}) i.colStep = {std::llround(b.x1 - b.x0), 0};
                           if (i.rows > 1 && i.rowStep == oadb::Point{}) i.rowStep = {0, std::llround(b.y1 - b.y0)};
                       }
                       l.replace(cell, view, i);
                   }
                   if (met != sset.size() + iset.size()) throw std::invalid_argument("an id is not an object of this view");
                   if (!iset.empty() && (has("master") || has("library"))) layout::Hierarchy check(c.workspace, str(a, "library"), cell, view);
               });
               return QJsonValue((int)met);
           }});
    r.add({"layout_objects_delete", "Deletes shapes and instances of a layout view (one undo step).",
           object({{"library", kLib}, {"cell", kCell}}, {{"view", kView}, {"shapes", kIdList}, {"instances", kIdList}}),
           [](Context& c, const QJsonObject& a) {
               oadb::Library& l = libOf(c, a);
               const std::string cell = str(a, "cell"), view = viewOf(a);
               needLayoutView(l, cell, view);
               const auto shapes = idsOf(a, "shapes"), instances = idsOf(a, "instances");
               if (shapes.empty() && instances.empty()) throw std::invalid_argument("no objects given");
               l.deleteLayoutObjects(cell, view, shapes, instances);
               return QJsonValue((int)(shapes.size() + instances.size()));
           }});
    r.add({"layout_stretch", "Moves the vertices of the given shapes that lie in a window by dx, dy: an edge or a corner, as Stretch does. A shape with no vertex in the window is an error.",
           object({{"library", kLib}, {"cell", kCell}, {"shapes", kIdList}, {"window", param("array", "x0, y0, x1, y1, database units")}, {"dx", param("number", "database units")}, {"dy", param("number", "database units")}},
                  {{"view", kView}}),
           [](Context& c, const QJsonObject& a) {
               oadb::Library& l = libOf(c, a);
               const std::string cell = str(a, "cell"), view = viewOf(a);
               needLayoutView(l, cell, view);
               const QJsonArray w = a["window"].toArray();
               if (w.size() != 4) throw std::invalid_argument("the window is x0, y0, x1, y1");
               const int64_t x0 = whole(w[0], "x0"), y0 = whole(w[1], "y0"), x1 = whole(w[2], "x1"), y1 = whole(w[3], "y1");
               const int64_t dx = whole(a["dx"], "dx"), dy = whole(a["dy"], "dy");
               const auto ids = idsOf(a, "shapes");
               const std::set<int64_t> wanted(ids.begin(), ids.end());
               if (wanted.empty()) throw std::invalid_argument("no shapes given");
               size_t done = 0;
               l.change("stretch in " + cell, [&] {
                   for (auto s : l.layoutShapes(cell, view)) {
                       if (!wanted.count(s.id)) continue;
                       if (s.kind == "text") throw std::invalid_argument("a text has no edges to stretch");
                       int moved = 0;
                       for (auto& p : s.points)
                           if (p.x >= x0 && p.x <= x1 && p.y >= y0 && p.y <= y1) {
                               p = {p.x + dx, p.y + dy};
                               ++moved;
                           }
                       if (!moved) throw std::invalid_argument("shape " + std::to_string(s.id) + " has no vertex in the window");
                       l.setLayoutShapePoints(cell, view, s.id, s.points);
                       ++done;
                   }
                   if (done != wanted.size()) throw std::invalid_argument("an id is not a shape of this view");
               });
               return QJsonValue((int)done);
           }});

    r.add({"layout_chop", "Cuts a window out of right-angled shapes, as Chop does: what is left of each becomes new shapes. Returns their ids (one undo step).",
           object({{"library", kLib}, {"cell", kCell}, {"shapes", kIdList}, {"window", param("array", "x0, y0, x1, y1, database units")}}, {{"view", kView}}),
           [](Context& c, const QJsonObject& a) {
               oadb::Library& l = libOf(c, a);
               const std::string cell = str(a, "cell"), view = viewOf(a);
               needLayoutView(l, cell, view);
               const QJsonArray w = a["window"].toArray();
               if (w.size() != 4) throw std::invalid_argument("the window is x0, y0, x1, y1");
               const layout::Rect cut{std::min(whole(w[0], "x0"), whole(w[2], "x1")), std::min(whole(w[1], "y0"), whole(w[3], "y1")), std::max(whole(w[0], "x0"), whole(w[2], "x1")), std::max(whole(w[1], "y0"), whole(w[3], "y1"))};
               if (cut.x0 == cut.x1 || cut.y0 == cut.y1) throw std::invalid_argument("the window has no area");
               const auto ids = idsOf(a, "shapes");
               const std::set<int64_t> wanted(ids.begin(), ids.end());
               if (wanted.empty()) throw std::invalid_argument("no shapes given");
               QJsonArray made;
               size_t done = 0;
               l.change("chop in " + cell, [&] {
                   for (const auto& s : l.layoutShapes(cell, view)) {
                       if (!wanted.count(s.id)) continue;
                       ++done;
                       const layout::Region whole = areaOf(s);
                       if (layout::combine(whole, {cut}, layout::Op::And).empty()) throw std::invalid_argument("the window does not touch shape " + std::to_string(s.id));
                       for (const auto& piece : layout::shapesOf(layout::combine(whole, {cut}, layout::Op::Not), {s.layer, s.datatype})) made.append(double(l.addLayoutShape(cell, view, piece)));
                       l.deleteLayoutObjects(cell, view, {s.id}, {});
                   }
                   if (done != wanted.size()) throw std::invalid_argument("an id is not a shape of this view");
               });
               return QJsonValue(made);
           }});

    r.add({"layout_merge", "Joins shapes of a layout view that overlap or touch, each layer's on its own: as few shapes as cover the same area. Texts are left as they are; GDS has no holes, so a ring becomes two shapes. Right-angled shapes only. "
                           "Returns the new shapes' ids (one undo step).",
           object({{"library", kLib}, {"cell", kCell}, {"shapes", kIdList}}, {{"view", kView}}),
           [](Context& c, const QJsonObject& a) {
               oadb::Library& l = libOf(c, a);
               const std::string cell = str(a, "cell"), view = viewOf(a);
               needLayoutView(l, cell, view);
               QJsonArray made;
               l.change("merge in " + cell, [&] {
                   for (const auto& [layer, shapes] : byLayer(l, cell, view, idsOf(a, "shapes"))) {
                       const auto joined = layout::shapesOf(areaOf(shapes), layer);
                       l.deleteLayoutObjects(cell, view, idsOf(shapes), {});
                       for (const auto& s : joined) made.append((double)l.addLayoutShape(cell, view, s));
                   }
               });
               return QJsonValue(made);
           }});
    r.add({"layout_size", "Moves every side of shapes of a layout view out by an amount, or in by a negative one; each layer's are joined first. They take the shapes' place, or with to are drawn on that layer beside them (a well around its "
                          "devices). Right-angled shapes only. Returns the new shapes' ids: none is left of what is narrower than twice the amount (one undo step).",
           object({{"library", kLib}, {"cell", kCell}, {"shapes", kIdList}, {"by", param("number", "how far, database units")}}, {{"view", kView}, {"to", kLayerParam}}),
           [](Context& c, const QJsonObject& a) {
               oadb::Library& l = libOf(c, a);
               const std::string cell = str(a, "cell"), view = viewOf(a);
               needLayoutView(l, cell, view);
               const int64_t by = whole(a["by"], "by");
               QJsonArray made;
               l.change("size in " + cell, [&] {
                   for (const auto& [layer, shapes] : byLayer(l, cell, view, idsOf(a, "shapes"))) {
                       const auto sized = layout::shapesOf(layout::sized(areaOf(shapes), by), a.contains("to") ? layerOf(l, str(a, "to")) : layer);
                       if (!a.contains("to")) l.deleteLayoutObjects(cell, view, idsOf(shapes), {});
                       for (const auto& s : sized) made.append((double)l.addLayoutShape(cell, view, s));
                   }
               });
               return QJsonValue(made);
           }});
    r.add({"layout_layers_combine", "Draws on a layer what two layers of a layout view make together: and (where both are), or (either), not (a without b), xor (one alone: how two drawings differ). Of the view's own shapes, or of those of the cells "
                                    "it places too. Right-angled shapes only. Returns the new shapes' ids; none is no error (one undo step).",
           object({{"library", kLib}, {"cell", kCell}, {"op", QJsonObject{{"type", "string"}, {"description", "what of the two"}, {"enum", QJsonArray{"and", "or", "not", "xor"}}}}, {"a", kLayerParam}, {"b", kLayerParam}, {"to", kLayerParam}},
                  {{"view", kView}, {"placed", param("boolean", "with what the cells placed here draw (default false)")}, {"replace", param("boolean", "take away the view's own shapes on the layer drawn to first (default false)")}}),
           [](Context& c, const QJsonObject& a) {
               oadb::Library& l = libOf(c, a);
               const std::string cell = str(a, "cell"), view = viewOf(a), name = str(a, "op");
               needLayoutView(l, cell, view);
               const layout::LayerKey ka = layerOf(l, str(a, "a")), kb = layerOf(l, str(a, "b")), to = layerOf(l, str(a, "to"));
               std::vector<oadb::LayoutShape> all = l.layoutShapes(cell, view);
               const std::vector<oadb::LayoutShape> own = all;
               if (a["placed"].toBool()) {
                   layout::Hierarchy whole(c.workspace, str(a, "library"), cell, view);  // a missing master, or another unit, throws
                   std::vector<oadb::LayoutInstance> left;
                   for (const auto& i : l.layoutInstances(cell, view)) layout::expand(c.workspace, str(a, "library"), i, kAllLevels, all, left);
               }
               const auto on = [&](const std::vector<oadb::LayoutShape>& of, const layout::LayerKey& k) {
                   std::vector<oadb::LayoutShape> out;
                   for (const auto& s : of)
                       if (s.kind != "text" && layout::LayerKey{s.layer, s.datatype} == k) out.push_back(s);
                   return out;
               };
               const layout::Op op = name == "and" ? layout::Op::And : name == "or" ? layout::Op::Or : name == "not" ? layout::Op::Not : layout::Op::Xor;
               const auto made = layout::shapesOf(layout::combine(areaOf(on(all, ka)), areaOf(on(all, kb)), op), to);
               QJsonArray ids;
               l.change(name + " of two layers in " + cell, [&] {
                   if (a["replace"].toBool()) l.deleteLayoutObjects(cell, view, idsOf(on(own, to)), {});
                   for (const auto& s : made) ids.append((double)l.addLayoutShape(cell, view, s));
               });
               return QJsonValue(ids);
           }});
    r.add({"layout_make_cell", "Makes a cell of shapes and instances of a layout view: they move into a new layout of that name in the same library, and one instance of it takes their place, so nothing moves on the mask. The new cell's origin is x, y, or "
                               "the lower left corner of what was chosen. Returns the instance's id (one undo step).",
           object({{"library", kLib}, {"cell", kCell}, {"name", param("string", "the new cell; one that is there and has no layout may be named")}},
                  {{"view", kView}, {"shapes", kIdList}, {"instances", kIdList}, {"x", param("number", "its origin, database units")}, {"y", param("number", "database units")}}),
           [](Context& c, const QJsonObject& a) {
               oadb::Library& l = libOf(c, a);
               const std::string cell = str(a, "cell"), view = viewOf(a), name = str(a, "name");
               needLayoutView(l, cell, view);
               if (a.contains("x") != a.contains("y")) throw std::invalid_argument("an origin is both x and y");
               const auto ws = idsOf(a, "shapes"), wi = idsOf(a, "instances");
               const std::set<int64_t> sset(ws.begin(), ws.end()), iset(wi.begin(), wi.end());
               if (sset.empty() && iset.empty()) throw std::invalid_argument("no objects given");
               std::vector<oadb::LayoutShape> shapes;
               std::vector<oadb::LayoutInstance> instances;
               for (const auto& s : l.layoutShapes(cell, view))
                   if (sset.count(s.id)) shapes.push_back(s);
               for (const auto& i : l.layoutInstances(cell, view))
                   if (iset.count(i.id)) instances.push_back(i);
               if (shapes.size() + instances.size() != sset.size() + iset.size()) throw std::invalid_argument("an id is not an object of this view");
               double id = 0;
               l.change("make cell " + name, [&] {
                   const auto cells = l.cells();
                   if (std::find(cells.begin(), cells.end(), name) == cells.end()) l.createCell(name);
                   for (const auto& v : l.views(name))
                       if (v.name == "layout") throw std::invalid_argument(name + " has a layout already");
                   l.createView(name, "layout", "layout");
                   if (const auto unit = l.prop(cell, view, "metersPerDbu")) l.setProp(name, "layout", "metersPerDbu", *unit);
                   l.addLayoutObjects(name, "layout", shapes, instances);
                   oadb::LayoutInstance i;
                   i.cell = name;
                   if (a.contains("x")) {
                       i.at = {whole(a["x"], "x"), whole(a["y"], "y")};
                   } else {
                       const layout::Box box = layout::Hierarchy(c.workspace, str(a, "library"), name, "layout").box();
                       if (!box.empty()) i.at = {(int64_t)std::floor(box.x0), (int64_t)std::floor(box.y0)};
                       else if (!shapes.empty()) i.at = shapes[0].points.at(0);  // texts alone
                   }
                   std::vector<int64_t> s2, i2;
                   for (const auto& s : l.layoutShapes(name, "layout")) s2.push_back(s.id);
                   for (const auto& n : l.layoutInstances(name, "layout")) i2.push_back(n.id);
                   l.moveLayoutObjects(name, "layout", s2, i2, -i.at.x, -i.at.y);
                   l.deleteLayoutObjects(cell, view, {sset.begin(), sset.end()}, {iset.begin(), iset.end()});
                   id = (double)l.addLayoutInstance(cell, view, i);
                   layout::Hierarchy check(c.workspace, str(a, "library"), cell, view);
               });
               return QJsonValue(id);
           }});
    r.add({"layout_flatten", "Takes instances of a layout view apart: what their cells draw becomes objects of this view, in the same place. levels says how deep (1 by default: the cells' own shapes and the instances they hold; 0 takes an array apart into "
                             "single instances; 100 is all there is). Their texts are left out, as a cell's pin names would name this view's nets: labels keeps them. Right angles only. Returns the new ids (one undo step).",
           object({{"library", kLib}, {"cell", kCell}, {"instances", kIdList}}, {{"view", kView}, {"levels", param("integer", "how deep, 0 to 100 (default 1)")}, {"labels", param("boolean", "keep the cells' texts (default false)")}}),
           [](Context& c, const QJsonObject& a) {
               oadb::Library& l = libOf(c, a);
               const std::string cell = str(a, "cell"), view = viewOf(a);
               needLayoutView(l, cell, view);
               const int levels = a["levels"].toInt(1);
               if (levels < 0 || levels > kAllLevels) throw std::invalid_argument("levels is 0 to 100");
               const auto ids = idsOf(a, "instances");
               const std::set<int64_t> wanted(ids.begin(), ids.end());
               if (wanted.empty()) throw std::invalid_argument("no instances given");
               layout::Hierarchy whole(c.workspace, str(a, "library"), cell, view);  // a missing master, or another unit, throws
               std::vector<oadb::LayoutShape> shapes;
               std::vector<oadb::LayoutInstance> instances;
               size_t met = 0;
               for (const auto& i : l.layoutInstances(cell, view))
                   if (wanted.count(i.id)) ++met, layout::expand(c.workspace, str(a, "library"), i, levels, shapes, instances);
               if (met != wanted.size()) throw std::invalid_argument("an id is not an instance of this view");
               QJsonArray newShapes, newInstances;
               l.change("flatten in " + cell, [&] {
                   l.deleteLayoutObjects(cell, view, {}, ids);
                   for (const auto& s : shapes)
                       if (s.kind != "text" || a["labels"].toBool()) newShapes.append((double)l.addLayoutShape(cell, view, s));
                   for (const auto& i : instances) newInstances.append((double)l.addLayoutInstance(cell, view, i));
               });
               return QJsonValue(QJsonObject{{"shapes", newShapes}, {"instances", newInstances}});
           }});

    r.add({"layout_via_add", "Adds a via between a metal and the next one up at a point: its cuts and both metals' enclosures from the process's rules, as plain shapes. Returns their ids.",
           object({{"library", kLib}, {"cell", kCell}, {"from", param("string", "the lower metal, as Metal1")}, {"at", param("array", "the centre, [x, y]")}},
                  {{"view", kView}, {"cols", param("integer", "cut columns")}, {"rows", param("integer", "cut rows")}}),
           [](Context& c, const QJsonObject& a) {
               oadb::Library& l = libOf(c, a);
               const std::string cell = str(a, "cell"), view = viewOf(a);
               needLayoutView(l, cell, view);
               const layout::Tech& t = needTech(l);
               const int metal = layout::metalIndex(t, str(a, "from"));
               if (metal < 0 || metal >= (int)t.vias.size()) throw std::invalid_argument(str(a, "from") + " has no via above it in " + t.name);
               const oadb::Point at = pointOf(a["at"]);
               QJsonArray ids;
               l.change("via in " + cell, [&] {
                   for (const auto& s : layout::viaShapes(t, metal, at.x, at.y, a["cols"].toInt(1), a["rows"].toInt(1))) ids.append((double)l.addLayoutShape(cell, view, s));
               });
               return QJsonValue(ids);
           }});
    r.add({"layout_pin_add", "Adds a pin: a metal rectangle with its pin shape and a label naming the net. Returns their ids.",
           object({{"library", kLib}, {"cell", kCell}, {"name", param("string", "the net")}, {"metal", param("string", "the metal, as Metal1")}, {"box", param("array", "x0, y0, x1, y1, database units")}},
                  {{"view", kView}}),
           [](Context& c, const QJsonObject& a) {
               oadb::Library& l = libOf(c, a);
               const std::string cell = str(a, "cell"), view = viewOf(a);
               needLayoutView(l, cell, view);
               const layout::Tech& t = needTech(l);
               const int m = layout::metalIndex(t, str(a, "metal"));
               if (m < 0) throw std::invalid_argument(str(a, "metal") + " is no metal of " + t.name);
               if (str(a, "name").empty()) throw std::invalid_argument("a pin needs its net's name");
               const QJsonArray b = a["box"].toArray();
               if (b.size() != 4) throw std::invalid_argument("the box is x0, y0, x1, y1");
               const layout::Rect r{whole(b[0], "x0"), whole(b[1], "y0"), whole(b[2], "x1"), whole(b[3], "y1")};
               if (r.x0 >= r.x1 || r.y0 >= r.y1) throw std::invalid_argument("the box is empty");
               const layout::LayerKey metal = t.metals[m].layer;
               const int layer = metal.first;
               QJsonArray ids;
               l.change("pin " + str(a, "name") + " in " + cell, [&] {
                   ids.append((double)l.addLayoutShape(cell, view, layout::rectShape(metal, r)));
                   ids.append((double)l.addLayoutShape(cell, view, layout::rectShape({layer, t.pinDatatype}, r)));
                   oadb::LayoutShape text;
                   text.layer = layer;
                   text.datatype = t.textDatatype;
                   text.kind = "text";
                   text.points = {{(r.x0 + r.x1) / 2, (r.y0 + r.y1) / 2}};
                   text.text = str(a, "name");
                   ids.append((double)l.addLayoutShape(cell, view, text));
               });
               return QJsonValue(ids);
           }});

    r.add({"layout_pcell_mos", "Generates a transistor master from the process's rules (once per size) and returns its cell's name.",
           object({{"library", kLib}, {"type", kTransistor}, {"w", param("number", "total width, database units")}, {"l", param("number", "gate length, database units")}},
                  {{"ng", param("integer", "fingers")}}),
           [](Context& c, const QJsonObject& a) {
               oadb::Library& l = libOf(c, a);
               const layout::Tech& t = needTech(l);
               const layout::DeviceSpec& d = layout::transistorOf(t, str(a, "type"));
               const int64_t w = whole(a["w"], "w"), len = whole(a["l"], "l");
               const int ng = a["ng"].toInt(1);
               const layout::Generated g = layout::mosCell(t, d, w, len, ng);
               std::string name;
               l.change("generate " + d.name, [&] { name = ensureMaster(l, g, mosMaster(t, d, w, len, ng), t); });
               return QJsonValue(q(name));
           }});
    r.add({"layout_pcell_pair", "Generates the master of a matched pair (once per size) and returns its cell's name: two transistors of one size sharing their source in one diffusion, their fingers A B B A "
                                "about one centre, poly strips past both ends; terminals S on Metal1, DA, DB, GA and GB on Metal2.",
           object({{"library", kLib}, {"type", kTransistor}, {"w", param("number", "each one's total width, database units")},
                   {"l", param("number", "gate length, database units")}, {"ng", param("integer", "each one's fingers: 4, 8, ...")}},
                  {{"rows", param("integer", "1 (default), or 2: B A A B below, so that a gradient up the page cancels too (ng 4, crossed over, or 8, 16, ...)")}}),
           [](Context& c, const QJsonObject& a) {
               oadb::Library& l = libOf(c, a);
               const layout::Tech& t = needTech(l);
               const layout::DeviceSpec& d = layout::transistorOf(t, str(a, "type"));
               const int64_t w = whole(a["w"], "w"), len = whole(a["l"], "l");
               const layout::Generated g = layout::mosPairCell(t, d, w, len, a["ng"].toInt(), a["rows"].toInt(1));
               std::string name;
               l.change("generate a matched pair", [&] { name = ensureMaster(l, g, (a["rows"].toInt(1) == 2 ? "quad_" : "pair_") + mosMaster(t, d, w, len, a["ng"].toInt()), t); });
               return QJsonValue(q(name));
           }});
    r.add({"layout_pcell_mirror", "Generates the master of a current mirror (once per size) and returns its cell's name: transistors of one finger width and length sharing source and gate, their pairs of fingers "
                                  "about one centre (B A B for 1 : 2), poly strips past both ends; terminals S on Metal1, G and D1, D2, ... on Metal2.",
           object({{"library", kLib}, {"type", kTransistor}, {"finger_w", param("number", "the width of one finger, database units")},
                   {"l", param("number", "gate length, database units")}, {"ng", QJsonObject{{"type", "array"}, {"description", "each one's fingers, even, as [2, 4] for 1 : 2; at most one may have half as many that are odd"}, {"items", QJsonObject{{"type", "integer"}}}}}}),
           [](Context& c, const QJsonObject& a) {
               oadb::Library& l = libOf(c, a);
               const layout::Tech& t = needTech(l);
               std::vector<int> ng;
               for (const auto& v : a["ng"].toArray()) ng.push_back(v.toInt());
               const layout::DeviceSpec& d = layout::transistorOf(t, str(a, "type"));
               const int64_t wf = whole(a["finger_w"], "finger_w"), len = whole(a["l"], "l");
               const layout::Generated g = layout::mosMirrorCell(t, d, wf, len, ng);
               std::string name;
               l.change("generate a current mirror", [&] { name = ensureMaster(l, g, mirrorMaster(t, d, wf, len, ng), t); });
               return QJsonValue(q(name));
           }});
    // A device of two ends, by its name in the kit; the first of its make when none is given
    const auto twoEnded = [](Context& c, const QJsonObject& a, const char* make) {
        oadb::Library& l = libOf(c, a);
        const layout::Tech& t = needTech(l);
        const layout::DeviceSpec* d = nullptr;
        std::string names;
        for (const auto& one : t.devices)
            if (one.make == make) {
                names += (names.empty() ? "" : ", ") + one.name;
                if (!d && (!a.contains("type") || one.name == str(a, "type"))) d = &one;
            }
        if (!d) throw std::invalid_argument(names.empty() ? "the kit " + t.kit + " has no " + make + " drawn from rules (devices.cells)" : "a " + std::string(make) + " of " + t.name + " is " + names);
        const int64_t w = whole(a["w"], "w"), len = whole(a["l"], "l");
        const layout::Generated g = std::string(make) == "resistor" ? layout::resCell(t, *d, w, len) : layout::capCell(t, *d, w, len);
        std::string name;
        l.change("generate " + d->name, [&] { name = ensureMaster(l, g, twoEndedMaster(t, *d, w, len), t); });
        return QJsonValue(q(name));
    };
    r.add({"layout_pcell_res", "Generates a resistor master from the process's rules (once per size) and returns its cell's name: one straight strip, with PLUS and MINUS on the first metal at its ends.",
           object({{"library", kLib}, {"type", QJsonObject{{"type", "string"}, {"x-choices", true}, {"description", "which, by its name in the process's kit: rsil, rppd or rhigh in SG13G2 (layout_devices)"}}},
                   {"w", param("number", "width across the current, database units")}, {"l", param("number", "length along it, database units")}}),
           [twoEnded](Context& c, const QJsonObject& a) { return twoEnded(c, a, "resistor"); }});
    r.add({"layout_pcell_cap", "Generates a plate capacitor master from the process's rules (once per size) and returns its cell's name: the plate w by l, the metal under it as MINUS, the one over it as PLUS "
                               "(SG13G2's cap_cmim: Metal5 and TopMetal1).",
           object({{"library", kLib}, {"w", param("number", "width, database units")}, {"l", param("number", "length, database units")}},
                  {{"type", QJsonObject{{"type", "string"}, {"x-choices", true}, {"description", "which, by its name in the process's kit (default its first)"}}}}),
           [twoEnded](Context& c, const QJsonObject& a) { return twoEnded(c, a, "capacitor"); }});
    r.add({"layout_devices", "The devices a library's process can draw, from its kit: each one's name, how it is made (transistor, resistor, capacitor, or a script of the kit's own), n or p, and its least width and length in microns.",
           object({{"library", kLib}}),
           [](Context& c, const QJsonObject& a) {
               const layout::Tech& t = needTech(libOf(c, a));
               const double um = t.metersPerDbu * 1e6;
               QJsonArray out;
               for (const auto& d : t.devices) {
                   QJsonObject one{{"name", q(d.name)}, {"make", q(d.make)}, {"about", q(d.about)}};
                   if (d.make == "transistor" || d.make == "script") one["polarity"] = d.p ? "p" : "n";
                   if (d.minW) one["min_w_um"] = double(d.minW) * um;
                   if (d.minL) one["min_l_um"] = double(d.minL) * um;
                   if (!d.script.empty()) one["script"] = q(d.script);
                   out.append(one);
               }
               return QJsonValue(out);
           },
           true});
    r.add({"layout_device", "Generates the master of any device of the process's kit, by a recipe or by the kit's own script (once per set of parameters), and returns its cell's name.",
           object({{"library", kLib}, {"device", QJsonObject{{"type", "string"}, {"x-choices", true}, {"description", "its name (layout_devices)"}}},
                   {"params", QJsonObject{{"type", "object"}, {"description", "its parameters as a schematic gives them: {\"w\": \"1u\", \"l\": \"0.13u\", \"ng\": \"2\"}"}}}}),
           [](Context& c, const QJsonObject& a) {
               oadb::Library& l = libOf(c, a);
               const layout::Tech& t = needTech(l);
               const layout::DeviceSpec* d = layout::deviceNamed(t, str(a, "device"));
               if (!d) throw std::invalid_argument(t.name + "'s kit has no device " + str(a, "device") + " (layout_devices)");
               const QJsonObject given = a["params"].toObject();
               std::vector<std::string> names;
               for (const auto& k : given.keys()) names.push_back(k.toStdString());
               const DrawnDevice drawn = drawDevice(t, *d, [&](const std::string& p) { return given.value(q(p)).toVariant().toString().toStdString(); }, names, d->name);
               std::string name;
               l.change("generate " + d->name, [&] { name = ensureMaster(l, drawn.g, drawn.master, t); });
               return QJsonValue(q(name));
           }});
    r.add({"layout_pcell_tap", "Generates a body tie master (ptap of the substrate, ntap of the well) and returns its cell's name.",
           object({{"library", kLib}, {"type", param("string", "ptap or ntap")}}),
           [](Context& c, const QJsonObject& a) {
               oadb::Library& l = libOf(c, a);
               const layout::Tech& t = needTech(l);
               const std::string type = str(a, "type");
               if (type != "ptap" && type != "ntap") throw std::invalid_argument("a tie is ptap or ntap");
               std::string name;
               l.change("generate " + type, [&] { name = ensureMaster(l, layout::tapCell(t, type == "ntap"), type, t); });
               return QJsonValue(q(name));
           }});

    r.add({"layout_guard_ring", "Draws a guard ring around shapes and instances of a layout view: a closed ring of substrate ties (ptap), or of well ties in an NWell that fills it (ntap), with contacts and "
                                "Metal1 all round; other wires leave over Metal2. net records what it is tied to, for layout_connectivity; wire it to that supply. Returns the ring's instance and its box.",
           object({{"library", kLib}, {"cell", kCell}, {"type", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"ptap", "ntap"}}, {"description", "ptap around n-devices, ntap around p-devices"}}}},
                  {{"view", kView}, {"shapes", kIdList}, {"instances", kIdList}, {"window", param("array", "or around this box: x0, y0, x1, y1, database units")},
                   {"gap", param("number", "from what it encloses to the ring's active, database units (default: the process's, 360 in SG13G2)")}, {"net", param("string", "the net it is tied to, as vss")}}),
           [](Context& c, const QJsonObject& a) {
               oadb::Library& l = libOf(c, a);
               const layout::Tech& t = needTech(l);
               const std::string cell = str(a, "cell"), view = viewOf(a);
               needLayoutView(l, cell, view);
               const bool ntap = a["type"] == "ntap";
               const int64_t gap = a.contains("gap") ? whole(a["gap"], "gap") : t.planar ? t.planar->ringGap : 0;
               layout::Box around;
               if (a.contains("window")) {
                   const QJsonArray w = a["window"].toArray();
                   if (w.size() != 4) throw std::invalid_argument("the window is x0, y0, x1, y1");
                   around.add(double(whole(w[0], "x0")), double(whole(w[1], "y0")));
                   around.add(double(whole(w[2], "x1")), double(whole(w[3], "y1")));
               }
               std::set<int64_t> wanted;
               for (const int64_t id : idsOf(a, "shapes")) wanted.insert(id);
               for (const int64_t id : idsOf(a, "instances")) wanted.insert(-id);
               if (!wanted.empty()) {
                   const layout::Flat flat = layout::Hierarchy(c.workspace, str(a, "library"), cell, view).flatten();
                   std::set<int64_t> found;
                   const auto& tie = t.tie[ntap];
                   for (const auto& s : flat.shapes) {
                       if (!wanted.count(s.object)) continue;
                       found.insert(s.object);
                       const layout::Cover* same = nullptr;  // the ring's own layer over it, if this is one
                       for (const auto& k : tie ? tie->covers : std::vector<layout::Cover>{}) if (k.layer == flat.layers[s.layer].key) same = &k;
                       if (same && same->fills) continue;  // the ring's own well takes theirs in
                       const double more = same ? double(std::max<int64_t>(0, tie->ringFromCover - gap)) : 0;
                       around.add(s.x0 + flat.originX - more, s.y0 + flat.originY - more);
                       around.add(s.x1 + flat.originX + more, s.y1 + flat.originY + more);
                   }
                   if (found.size() != wanted.size()) throw std::invalid_argument("an id is not a drawn shape or instance of this view");
               }
               if (around.empty()) throw std::invalid_argument("give shapes, instances or a window to go around");
               if (gap < 0) throw std::invalid_argument("the gap is 0 or more");
               const auto snap = [&](double v, bool up) { return int64_t(up ? std::ceil(v / double(t.grid)) : std::floor(v / double(t.grid))) * t.grid; };
               const layout::Rect inner{snap(around.x0, false) - gap, snap(around.y0, false) - gap, snap(around.x1, true) + gap, snap(around.y1, true) + gap};
               // the master's own origin is the ring's inner corner, so rings of one size share it
               const layout::Generated g = layout::guardRing(t, ntap, {0, 0, inner.x1 - inner.x0, inner.y1 - inner.y0});
               int64_t id = 0;
               l.change("guard ring in " + cell, [&] {
                   oadb::LayoutInstance i;
                   i.cell = ensureMaster(l, g, "guard_" + str(a, "type") + "_" + std::to_string(inner.x1 - inner.x0) + "x" + std::to_string(inner.y1 - inner.y0), t);
                   i.at = {inner.x0, inner.y0};
                   id = l.addLayoutInstance(cell, view, i);
                   if (!a.contains("net")) return;
                   QJsonObject known = QJsonDocument::fromJson(QByteArray::fromStdString(l.prop(cell, view, "connectivity").value_or("{}"))).object(), placed = known["instances"].toObject();
                   placed[QString::number(id)] = QJsonObject{{"instance", "guard ring " + a["net"].toString()}, {"nets", QJsonObject{{"B", a["net"]}}}};
                   known["instances"] = placed;
                   l.setProp(cell, view, "connectivity", QJsonDocument(known).toJson(QJsonDocument::Compact).toStdString());
               });
               const int64_t w = layout::guardRingWidth(t);
               return QJsonValue(QJsonObject{{"instance", double(id)}, {"box", QJsonArray{double(inner.x0 - w), double(inner.y0 - w), double(inner.x1 + w), double(inner.y1 + w)}}});
           }});
    r.add({"layout_generate", "Generates a layout view from a schematic, a new view or one with nothing drawn yet: a master per transistor, poly resistor or MIM capacitor size, n-devices, resistors and capacitors in one row and p-devices above, a tie per transistor body net, every other cell the schematic places by its own layout beside them, a labelled pin per schematic pin, and each terminal's net recorded. The wiring is left to route (layout_route); layout_connectivity tells what remains.",
           object({{"library", kLib}, {"cell", kCell}}, {{"view", kView}, {"schematic", param("string", "the schematic view (default \"schematic\")")}}),
           [](Context& c, const QJsonObject& a) {
               oadb::Library& l = libOf(c, a);
               const layout::Tech& t = needTech(l);
               const std::string libName = str(a, "library"), cell = str(a, "cell"), view = viewOf(a);
               const std::string schematic = a.contains("schematic") ? str(a, "schematic") : "schematic";
               bool there = false;
               for (const auto& v : l.views(cell))
                   if (v.name == view) there = true;
               if (there && (l.viewType(cell, view) != "layout" || !l.layoutShapes(cell, view).empty() || !l.layoutInstances(cell, view).empty()))
                   throw std::invalid_argument(cell + "/" + view + " has something drawn in it: generate into a new view, or empty it first");
               const sch::Connectivity con = sch::extract(c.workspace, libName, cell, schematic);
               if (!con.ok()) throw std::invalid_argument("the schematic has errors: " + con.errors.front());

               using Device = SchematicDevice;
               const SchematicDevices found = schematicDevices(c.workspace, t, libName, cell, schematic, con);
               const std::vector<Device>& devices = found.devices;
               const auto& symmetric = found.symmetric;  // drawn as each other's mirror image about one axis
               struct Block { std::string name, lib, cell; std::map<std::string, std::string> nets; layout::Box box; };
               std::vector<Block> blocks;
               for (const auto& i : found.others) {
                   // Another cell, by its own layout
                   bool drawn = false;
                   for (const auto& v : c.workspace.library(i.lib).views(i.cell)) drawn = drawn || (v.name == "layout" && v.type == "layout");
                   std::string known;
                   for (const auto& d : t.devices) known += (known.empty() ? "" : ", ") + d.name;
                   if (!drawn) throw std::invalid_argument("no generator for instance " + i.name + " of " + i.cell + " in the kit " + t.kit + " (" + (known.empty() ? "it has none" : known) + "), and " + i.lib + "/" + i.cell + " has no layout to place");
                   blocks.push_back({i.name, i.lib, i.cell, con.instanceNets.at(i.name), layout::Hierarchy(c.workspace, i.lib, i.cell, "layout").box()});
                   if (blocks.back().box.empty()) throw std::invalid_argument("the layout of " + i.lib + "/" + i.cell + " is empty");
               }
               if (devices.empty() && blocks.empty()) throw std::invalid_argument(cell + "/" + schematic + " has no transistors or resistors to draw");

               QJsonObject placedNets;
               int pinCount = 0;
               std::optional<int64_t> axis;  // twice the x that both rows are symmetric about
               // How the process's kit has them placed; for blocks alone, by its metals
               const bool rules = t.planar.has_value();
               const int64_t coarse = t.metals.empty() ? 200 * t.grid : 4 * (t.metals[0].minWidth + t.metals[0].minSpace);
               const int64_t kGap = rules ? t.planar->apart : coarse;  // between devices: past the well's spacing, the implants' and the actives'
               const int64_t pinW = rules ? t.planar->pinW : coarse / 4, pinH = rules ? t.planar->pinH : coarse / 4, pinAside = (kGap * 94 / 100 + t.grid - 1) / t.grid * t.grid;
               l.change("generate " + cell + "/" + view, [&] {
                   if (!there) l.createView(cell, view, "layout");
                   l.setProp(cell, view, "metersPerDbu", QString::number(t.metersPerDbu, 'g', 17).toStdString());
                   // Two rows: n-devices from y = 0, p-devices above the tallest n-device
                   // Both rows share their columns: every origin is past the widest left extent, so a p and an n device line up
                   int64_t kMargin = 0;  // the largest reach left of a cell's origin: the well's, in most processes
                   for (const auto& d : t.devices) for (const auto& k : d.covers) kMargin = std::max(kMargin, k.x);
                   for (const auto& d : devices) if (d.drawn.spec->make == "script") kMargin = std::max(kMargin, -layout::extentOf(d.drawn.g).x0);
                   int64_t rowTop = 0, x[2] = {0, 0};
                   std::map<std::string, layout::CellExtent> wells;  // of the upper row, one for each net its devices' bodies are on
                   // (a capacitor, far taller than a transistor, stands beside both rows; in a symmetric layout it is on the axis, in the lower one)
                   const bool aside = symmetric.empty() && std::any_of(devices.begin(), devices.end(), [](const Device& d) { return d.drawn.spec->make != "capacitor"; });
                   for (const auto& d : devices)
                       if (!d.upper() && !(aside && d.drawn.spec->make == "capacitor")) rowTop = std::max(rowTop, layout::extentOf(d.drawn.g).y1);
                   const int64_t pY = rowTop + (rules ? t.planar->rowsApart : 2 * coarse);
                   std::map<std::pair<bool, std::string>, bool> tied;
                   struct Cell { std::string master; layout::Generated g; bool upper; QJsonObject nets; bool aside = false; std::string body = {}; };
                   std::vector<Cell> cells;
                   const auto place = [&](const std::string& master, const layout::Generated& g, bool upper, const QJsonObject& nets) { cells.push_back({master, g, upper, nets}); };
                   const auto put = [&](const Cell& c, int64_t at, bool mirrored) {
                       const layout::CellExtent own = layout::extentOf(c.g), e = mirrored ? layout::CellExtent{-own.x1, own.y0, -own.x0, own.y1} : own;
                       const bool upper = c.upper;
                       oadb::LayoutInstance i;
                       i.cell = c.master;
                       i.at = {at, upper ? pY + kMargin : 0};
                       if (mirrored) i.mirrorX = true, i.angle = 180;  // about the x axis and half round: about the y axis
                       if (upper) {
                           layout::CellExtent& well = wells.emplace(c.body, layout::CellExtent{INT64_MAX, INT64_MAX, INT64_MIN, INT64_MIN}).first->second;
                           well = {std::min(well.x0, i.at.x + e.x0), std::min(well.y0, i.at.y + e.y0), std::max(well.x1, i.at.x + e.x1), std::max(well.y1, i.at.y + e.y1)};
                       }
                       const int64_t id = l.addLayoutInstance(cell, view, i);
                       placedNets[QString::number(id)] = c.nets;
                   };
                   for (const auto& d : devices) {
                       const std::string master = ensureMaster(l, d.drawn.g, d.drawn.master, t);
                       const auto body = d.nets.find("B");
                       QJsonObject nets;
                       for (const auto& [term, net] : d.terminalNets()) nets[q(term)] = q(net);
                       if (!d.transistor()) {
                           place(master, d.drawn.g, d.upper(), QJsonObject{{"instance", q(d.name)}, {"nets", nets}});
                           if (body != d.nets.end()) cells.back().body = body->second;
                           cells.back().aside = aside && d.drawn.spec->make == "capacitor";
                           if (d.drawn.spec->make == "script" && body != d.nets.end() && !d.drawn.g.terminals.count("B") && t.tie[d.upper()]) tied[{d.upper(), body->second}] = true;
                           continue;
                       }
                       std::string names = d.name;
                       for (const auto& p : d.partners) names += " " + p.first;
                       place(master, d.drawn.g, d.upper(), QJsonObject{{"instance", q(names)}, {"nets", nets}});
                       if (body == d.nets.end()) throw std::invalid_argument(d.name + " has no net on B");
                       cells.back().body = body->second;
                       if (t.tie[d.upper()]) tied[{d.upper(), body->second}] = true;
                   }
                   for (const auto& [key, unused] : tied) {
                       (void)unused;
                       const layout::Generated g = layout::tapCell(t, key.first);
                       const std::string master = ensureMaster(l, g, key.first ? "ntap" : "ptap", t);
                       place(master, g, key.first, QJsonObject{{"instance", q("tie " + key.second)}, {"nets", QJsonObject{{"B", q(key.second)}}}});
                       cells.back().body = key.second;
                   }
                   // p-devices of one body beside each other, in the order they came; two bodies are two wells, apart
                   std::vector<std::string> bodies;
                   for (const Cell& c : cells) if (c.upper && std::find(bodies.begin(), bodies.end(), c.body) == bodies.end()) bodies.push_back(c.body);
                   if (bodies.size() > 1) {
                       if (!symmetric.empty()) throw std::invalid_argument(cell + "'s p-devices have bodies on " + bodies[0] + " and " + bodies[1] + ": two wells, which a symmetric layout cannot place about its axis");
                       std::stable_sort(cells.begin(), cells.end(), [&](const Cell& a1, const Cell& b1) {
                           const auto at = [&](const Cell& c) { return c.upper ? std::find(bodies.begin(), bodies.end(), c.body) - bodies.begin() : -1; };
                           return at(a1) < at(b1);
                       });
                   }
                   if (symmetric.empty()) {
                       // A tie near enough to every transistor (SG13G2's LU.a, LU.b: within 20 um): in a long row, one more wherever the last, or the row's start, would be too far
                       const int64_t kTieEvery = rules ? t.planar->tieEvery : INT64_MAX;
                       int64_t since[2] = {0, 0};
                       const Cell* before = nullptr;  // of the upper row
                       const auto next = [&](const Cell& c) { put(c, x[c.upper] + kMargin, false), x[c.upper] += kMargin + layout::extentOf(c.g).x1 + kGap; };
                       const auto isTie = [](const Cell& c) { return c.nets["instance"].toString().startsWith("tie "); };
                       const auto isAside = [](const Cell& c) { return c.aside; };
                       for (const Cell& c : cells) {
                           if (isAside(c)) continue;
                           if (c.upper) {
                               if (before && before->body != c.body) x[1] += rules ? t.planar->blocksApart : 2 * coarse, since[1] = x[1];
                               before = &c;
                           }
                           if (!isTie(c) && x[c.upper] > since[c.upper] && x[c.upper] + kMargin + layout::extentOf(c.g).x1 - since[c.upper] > kTieEvery) {
                               for (const Cell& tie : cells)
                                   if (isTie(tie) && tie.upper == c.upper && (!c.upper || tie.body == c.body)) next(tie);
                               since[c.upper] = x[c.upper];
                           }
                           next(c);
                       }
                       x[0] = std::max(x[0], x[1]);
                       for (const Cell& c : cells)
                           if (isAside(c)) next(c);
                   } else {
                       // Each row about one axis: those with no partner in the middle, the pairs outside them, first to last, each one's second mirrored; then the ties.
                       // ponytail: several alone in the middle are centred together, not each: give them one device, a matched pair or a mirror, to have them on the axis
                       const auto named = [&](const std::string& n) { return [&, n](const Cell& c) { return c.nets["instance"].toString().toStdString() == n; }; };
                       int64_t left[2] = {0, 0}, twiceAxis[2] = {0, 0};  // from the row's own start
                       struct Seat { const Cell* cell; int64_t at; bool mirrored; };
                       std::vector<Seat> seats[2];
                       for (const bool upper : {false, true}) {
                           std::vector<std::pair<const Cell*, const Cell*>> pairs;
                           std::vector<const Cell*> alone, ties;
                           for (const Cell& c : cells) {
                               if (c.upper != upper) continue;
                               const std::string n = c.nets["instance"].toString().toStdString();
                               const auto p = std::find_if(symmetric.begin(), symmetric.end(), [&](const auto& x2) { return x2.first == n || x2.second == n; });
                               if (n.rfind("tie ", 0) == 0) ties.push_back(&c);
                               else if (p == symmetric.end()) alone.push_back(&c);
                               else if (p->first == n) pairs.push_back({&c, &*std::find_if(cells.begin(), cells.end(), named(p->second))});
                           }
                           int64_t at = 0;
                           const auto seat = [&](const Cell* c, bool mirrored) {
                               const layout::CellExtent e = layout::extentOf(c->g);
                               seats[upper].push_back({c, at + kMargin - (mirrored ? -e.x1 : e.x0), mirrored});
                               at += kMargin + (e.x1 - e.x0) + kGap;
                           };
                           for (size_t k = pairs.size(); k-- > 0;) seat(pairs[k].first, false);
                           for (const Cell* c : alone) seat(c, false);
                           for (const auto& p : pairs) seat(p.second, true);
                           twiceAxis[upper] = at - kGap + kMargin;  // both ends are kMargin in
                           for (const Cell* c : ties) seat(c, false);
                       }
                       const int64_t widest = std::max(twiceAxis[0], twiceAxis[1]);
                       for (const bool upper : {false, true}) {
                           left[upper] = (widest - twiceAxis[upper]) / 2 / t.grid * t.grid;
                           for (const Seat& s2 : seats[upper]) put(*s2.cell, left[upper] + s2.at, s2.mirrored);
                           if (!seats[upper].empty()) axis = 2 * left[upper] + twiceAxis[upper];
                       }
                   }
                   // The cells it places, by their own layouts: on shelves to the right of the devices, as wide together as high
                   if (!blocks.empty()) {
                       const int64_t kApart = rules ? t.planar->blocksApart : 2 * coarse;  // two wells of different nets
                       int64_t left0 = devices.empty() ? 0 : axis ? *axis + kMargin + kApart : std::max(x[0], x[1]) + kApart, widest = 0, atX = left0, atY = 0, shelf = 0;
                       if (axis) left0 = atX = left0 + pinAside + pinW;  // past the pins there
                       double area = 0;
                       for (const Block& b : blocks) area += (b.box.x1 - b.box.x0 + kApart) * (b.box.y1 - b.box.y0 + kApart), widest = std::max(widest, int64_t(std::ceil(b.box.x1 - b.box.x0)));
                       const int64_t wide = std::max(widest, int64_t(1.2 * std::sqrt(area)));
                       for (const Block& b : blocks) {
                           const int64_t w = int64_t(std::ceil((b.box.x1 - b.box.x0) / double(t.grid))) * t.grid, h = int64_t(std::ceil((b.box.y1 - b.box.y0) / double(t.grid))) * t.grid;
                           if (atX > left0 && atX + w > left0 + wide) atX = left0, atY += shelf + kApart, shelf = 0;
                           oadb::LayoutInstance i;
                           if (b.lib != libName) i.lib = b.lib;
                           i.cell = b.cell;
                           i.at = {atX - int64_t(std::floor(b.box.x0 / double(t.grid))) * t.grid, atY - int64_t(std::floor(b.box.y0 / double(t.grid))) * t.grid};
                           const int64_t id = l.addLayoutInstance(cell, view, i);
                           QJsonObject nets;
                           for (const auto& [pin, net] : b.nets) nets[q(pin)] = q(net);
                           placedNets[QString::number(id)] = QJsonObject{{"instance", q(b.name)}, {"nets", nets}};
                           atX += w + kApart, shelf = std::max(shelf, h);
                       }
                   }
                   // One well across the p row's devices of one body, which share their tie (SG13G2's LU.a)
                   for (const auto& [body, w] : wells) if (rules && t.planar->well) l.addLayoutShape(cell, view, layout::rectShape(*t.planar->well, {w.x0, w.y0, w.x1, w.y1}));
                   // A pin for each schematic pin, in a column to the left of the rows; in a symmetric layout, those of two nets that mirror each other across from one another, each on its device's side
                   std::map<std::string, std::string> twin;
                   std::set<std::string> right;
                   if (axis) {
                       const auto pairUp = [&](const std::map<std::string, std::string>& one, const std::map<std::string, std::string>& other) {
                           for (const auto& [term, net] : one)
                               if (const auto o = other.find(term); o != other.end() && o->second != net && twin.emplace(net, o->second).second) twin.emplace(o->second, net), right.insert(o->second);
                       };
                       for (const Device& d : devices) {
                           if (d.mirror.empty() && d.partners.size() == 1) pairUp(d.nets, d.partners[0].second);
                           for (const auto& [x1, x2] : symmetric)
                               if (d.name == x1)
                                   for (const Device& e : devices) if (e.name == x2) pairUp(d.nets, e.nets);
                       }
                   }
                   std::map<std::string, int64_t> pinAt;
                   int64_t pinY = 0;
                   const int metal = 0;
                   for (const auto& p : sch::pins(l, cell, schematic)) {
                       const auto other = twin.find(p.name);
                       const bool two = other != twin.end() && twin[other->second] == p.name;
                       const auto across = two ? pinAt.find(other->second) : pinAt.end();
                       const int64_t y = across != pinAt.end() ? across->second : pinY;
                       const layout::Rect box = two && right.count(p.name) ? layout::Rect{*axis + pinAside, y, *axis + pinAside + pinW, y + pinH} : layout::Rect{-pinAside - pinW, y, -pinAside, y + pinH};
                       pinAt[p.name] = y;
                       const int layer = t.metals[metal].layer.first;
                       l.addLayoutShape(cell, view, layout::rectShape(t.metals[metal].layer, box));
                       l.addLayoutShape(cell, view, layout::rectShape({layer, t.pinDatatype}, box));
                       oadb::LayoutShape text;
                       text.layer = layer;
                       text.datatype = t.textDatatype;
                       text.kind = "text";
                       text.points = {{(box.x0 + box.x1) / 2, (box.y0 + box.y1) / 2}};
                       text.text = p.name;
                       l.addLayoutShape(cell, view, text);
                       ++pinCount;
                       if (across == pinAt.end()) pinY += 2 * pinH;
                   }
                   QJsonObject connected{{"schematic", q(schematic)}, {"instances", placedNets}};
                   if (axis) connected["twice_axis"] = double(*axis);
                   l.setProp(cell, view, "connectivity", QJsonDocument(connected).toJson(QJsonDocument::Compact).toStdString());
               });
               return QJsonValue(QJsonObject{{"devices", (int)devices.size()}, {"cells", (int)blocks.size()}, {"pins", pinCount}, {"instances", placedNets.size()}});
           }});
    r.add({"layout_route", "Routes a generated layout's nets: joins each net's terminals with wires and vias on the process's metals, clear of all that is there by its rules, taking up and rerouting a net in "
                           "another's way (one undo step). In a layout generated about an axis, two nets whose devices mirror each other's get wires that do too (mirrors names the other). Wires already drawn are kept and used. Returns each net's length and vias, those it found no way for, and what layout_connectivity then says. Check it with verify_drc and verify_lvs.",
           object({{"library", kLib}, {"cell", kCell}},
                  {{"view", kView}, {"nets", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "string"}}}, {"description", "these nets only (default: all with something left to join)"}}},
                   {"widths_um", QJsonObject{{"type", "object"}, {"description", "wider wires, by net, as {\"vdd\": 0.8}: that wide wherever there is room once all is routed, with as many cuts to a via as that fits; else each metal's least width"}}},
                   {"shields", QJsonObject{{"type", "object"}, {"description", "quiet nets, each with the ground whose wires are to run along both sides of its own, wherever there is room: {\"vref\": \"vss\"}"}}},
                   {"top", param("string", "the highest metal to use (default the fourth); a terminal above it is still reached")},
                   {"step", param("integer", "the grid of the wires' centres, database units (default: a seventh of the finest metal's pitch): smaller finds tighter ways, slower")}}),
           [](Context& c, const QJsonObject& a) {
               oadb::Library& l = libOf(c, a);
               const std::string cell = str(a, "cell"), view = viewOf(a);
               needLayoutView(l, cell, view);
               const layout::Tech& t = needTech(l);
               layout::RouteOptions o;
               for (const auto& v : a["nets"].toArray()) o.nets.push_back(v.toString().toStdString());
               const QJsonObject widths = a["widths_um"].toObject();
               for (auto it = widths.begin(); it != widths.end(); ++it) {
                   if (!(it.value().toDouble() > 0)) throw std::invalid_argument("the width of " + it.key().toStdString() + " is a number of microns above 0");
                   o.widths[it.key().toStdString()] = std::llround(it.value().toDouble() * 1e-6 / t.metersPerDbu);
               }
               const QJsonObject shields = a["shields"].toObject();
               for (auto it = shields.begin(); it != shields.end(); ++it) {
                   if (!it.value().isString()) throw std::invalid_argument("a shield is a net's name: {\"" + it.key().toStdString() + "\": \"vss\"}");
                   o.shields[it.key().toStdString()] = it.value().toString().toStdString();
               }
               if (a.contains("top") && (o.top = layout::metalIndex(t, str(a, "top"))) < 0) throw std::invalid_argument(str(a, "top") + " is no metal of " + t.name);
               o.top = std::min(o.top, int(t.metals.size()) - 1);
               if (a.contains("step")) o.step = whole(a["step"], "step");
               const layout::RouteResult found = layout::route(c.workspace, str(a, "library"), t, cell, view, o);
               QJsonArray nets, failed;
               l.change("route " + cell, [&] {
                   for (const auto& n : found.nets) {
                       l.addLayoutObjects(cell, view, n.shapes, {});
                       QJsonObject one{{"net", q(n.name)}, {"length_um", n.um}, {"vias", n.vias}};
                       if (!n.mirrors.empty()) one["mirrors"] = q(n.mirrors);
                       if (n.shielded > 0) one["shielded_um"] = n.shielded;
                       nets.append(one);
                   }
               });
               for (const auto& n : found.failed) failed.append(q(n));
               const layout::ConnectivityReport rep = layout::checkConnectivity(c.workspace, str(a, "library"), t, cell, view);
               QJsonArray open, shorts;
               for (const auto& n : rep.nets) if (n.groups > 1) open.append(q(n.name));
               for (const auto& [x, y] : rep.shorts) shorts.append(QJsonArray{q(x), q(y)});
               return QJsonValue(QJsonObject{{"routed", nets}, {"failed", failed}, {"open", open}, {"shorts", shorts}, {"clean", rep.clean()}});
           }});
    r.add({"layout_connectivity", "How much of a generated layout is wired: per net its terminals, separately wired groups and the flight lines still to route; and any nets the wiring shorts. Bounding boxes only: sign-off is LVS.",
           object({{"library", kLib}, {"cell", kCell}}, {{"view", kView}}),
           [](Context& c, const QJsonObject& a) {
               oadb::Library& l = libOf(c, a);
               const layout::ConnectivityReport rep = layout::checkConnectivity(c.workspace, str(a, "library"), needTech(l), str(a, "cell"), viewOf(a));
               QJsonArray nets, shorts;
               for (const auto& n : rep.nets) {
                   QJsonArray lines;
                   for (const auto& f : n.flightLines) lines.append(QJsonArray{(double)f.x0, (double)f.y0, (double)f.x1, (double)f.y1});
                   nets.append(QJsonObject{{"net", q(n.name)}, {"terminals", n.terminals}, {"groups", n.groups}, {"flightLines", lines}});
               }
               for (const auto& [x, y] : rep.shorts) shorts.append(QJsonArray{q(x), q(y)});
               return QJsonValue(QJsonObject{{"nets", nets}, {"shorts", shorts}, {"clean", rep.clean()}});
           },
           true});
    r.add({"layout_net", "What a point of a layout's metal, or a net given by name, is joined to, through its vias and all the cells it places: every rectangle as [layer, x0, y0, x1, y1], the area on each metal, the labels of this view on it, and for a generated layout its "
                         "nets (more than one: a short). With to, the way along the metal from one point to the other, and its length. Metals and the cuts between them only, not what a transistor joins.",
           object({{"library", kLib}, {"cell", kCell}},
                  {{"view", kView}, {"at", param("array", "a point on metal, [x, y] in database units")}, {"net", param("string", "instead of at: a net's name, the schematic's or a label's; all its pieces, joined yet or not")},
                   {"metal", param("string", "the metal there (default: the highest)")}, {"to", param("array", "another point, [x, y]")}, {"to_metal", param("string", "the metal there (default: the highest of the same net)")}}),
           [](Context& c, const QJsonObject& a) {
               oadb::Library& l = libOf(c, a);
               const std::string lib = str(a, "library"), cell = str(a, "cell"), view = viewOf(a);
               needLayoutView(l, cell, view);
               const layout::Tech& t = needTech(l);
               const auto metal = layout::metalOf(c.workspace, t, lib, cell, view);
               const auto joined = layout::joinedMetal(t, metal);
               const auto holds = [](const layout::Rect& r, oadb::Point p) { return p.x >= r.x0 && p.x <= r.x1 && p.y >= r.y0 && p.y <= r.y1; };
               const auto pick = [&](const char* at, const char* on, std::optional<size_t> net) {
                   const oadb::Point p = pointOf(a[at]);
                   const int wanted = a.contains(on) ? layout::metalIndex(t, str(a, on)) : -1;
                   if (a.contains(on) && wanted < 0) throw std::invalid_argument(str(a, on) + " is no metal of " + t.name);
                   std::optional<size_t> best;
                   for (size_t k = 0; k < metal.size(); ++k)
                       if (!metal[k].cut && holds(metal[k].r, p) && (wanted < 0 || metal[k].index == wanted) && (!net || joined[k] == *net) && (!best || metal[k].index > metal[*best].index)) best = k;
                   if (!best && net) throw std::invalid_argument("the second point is not joined to the first by metal");
                   if (!best) throw std::invalid_argument("there is no metal at that point");
                   return *best;
               };
               const auto row = [&](size_t k) {
                   const auto& m = metal[k];
                   return QJsonArray{q(m.cut ? t.vias[(size_t)m.index].name : t.metals[(size_t)m.index].name), (double)m.r.x0, (double)m.r.y0, (double)m.r.x1, (double)m.r.y1};
               };
               if (a.contains("at") == a.contains("net") || (a.contains("to") && !a.contains("at"))) throw std::invalid_argument("give at, a point, or net, a name (and to only with at)");
               const auto terminals = l.prop(cell, view, "connectivity") ? layout::terminalsOf(c.workspace, lib, t, cell, view) : std::vector<layout::NetTerminal>{};
               const auto meet = [](const layout::Rect& p, const layout::Rect& r) { return p.x0 <= r.x1 && r.x0 <= p.x1 && p.y0 <= r.y1 && r.y0 <= p.y1; };
               const size_t from = a.contains("at") ? pick("at", "metal", std::nullopt) : 0;
               std::set<size_t> pieces;  // of joined metal: one from a point, those its terminals and labels are on for a name
               if (a.contains("at")) pieces.insert(joined[from]);
               else {
                   const std::string wanted = str(a, "net");
                   const auto on = [&](int m, const layout::Rect& r) {
                       for (size_t k = 0; k < metal.size(); ++k)
                           if (!metal[k].cut && metal[k].index == m && meet(metal[k].r, r)) pieces.insert(joined[k]);
                   };
                   for (const auto& n : terminals) if (n.net == wanted) on(n.metal, n.r);
                   for (const auto& s : l.layoutShapes(cell, view))
                       for (size_t m = 0; m < t.metals.size(); ++m)
                           if (s.kind == "text" && s.text == wanted && s.layer == t.metals[m].layer.first) on((int)m, {s.points[0].x, s.points[0].y, s.points[0].x, s.points[0].y});
                   if (pieces.empty()) throw std::invalid_argument("the layout has no net " + wanted);
               }
               QJsonArray shapes, labels, nets;
               std::map<int, layout::Region> on;
               int cuts = 0;
               for (size_t k = 0; k < metal.size(); ++k)
                   if (pieces.count(joined[k])) {
                       shapes.append(row(k));
                       if (metal[k].cut) ++cuts;
                       else on[metal[k].index].push_back(metal[k].r);
                   }
               const auto has = [&](int m, const layout::Rect& r) {  // of the net's own: a point or a terminal on it
                   const auto it = on.find(m);
                   return it != on.end() && std::any_of(it->second.begin(), it->second.end(), [&](const layout::Rect& b) { return meet(b, r); });
               };
               std::set<std::string> said, known;
               for (const auto& s : l.layoutShapes(cell, view))
                   for (size_t m = 0; m < t.metals.size(); ++m)
                       if (s.kind == "text" && s.layer == t.metals[m].layer.first && has((int)m, {s.points[0].x, s.points[0].y, s.points[0].x, s.points[0].y})) said.insert(s.text);
               for (const auto& n : terminals)
                   if (has(n.metal, n.r)) known.insert(n.net);
               for (const auto& s : said) labels.append(q(s));
               for (const auto& s : known) nets.append(q(s));
               QJsonObject area;
               const double um = t.metersPerDbu * 1e6;
               for (const auto& [m, rects] : on) {
                   double sum = 0;
                   for (const layout::Rect& b : layout::combine(rects, {}, layout::Op::Or)) sum += double(b.x1 - b.x0) * double(b.y1 - b.y0);
                   area[q(t.metals[(size_t)m].name)] = sum * um * um;
               }
               QJsonObject out{{"labels", labels}, {"nets", nets}, {"area_um2", area}, {"cuts", cuts}, {"shapes", shapes}};
               if (a.contains("to")) {
                   int64_t length = 0;
                   QJsonArray way;
                   for (const size_t k : layout::metalPath(t, metal, from, pointOf(a["at"]), pick("to", "to_metal", joined[from]), pointOf(a["to"]), &length)) way.append(row(k));
                   out["path"] = way;
                   out["length_um"] = length * um;
               }
               return QJsonValue(out);
           },
           true});
}

}  // namespace cmd
