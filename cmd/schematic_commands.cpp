// The schematic and symbol editors' commands: what their tools do, callable from the GUI, scripts and MCP alike
#include "cmd/registry.h"
#include "cmd/device_form.h"
#include "cmd/devices.h"
#include "layout/tech.h"
#include "oadb/oadb.h"
#include "sch/schematic.h"
#include "sch/stretch.h"
#include "sim/calc.h"

#include <QFile>
#include <QJsonDocument>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <set>
#include <stdexcept>
#include <string>

namespace cmd {

namespace {

std::string s(const QJsonObject& a, const char* key) { return a[key].toString().toStdString(); }
QString q(const std::string& v) { return QString::fromStdString(v); }
oadb::Library& lib(Context& c, const QJsonObject& a) { return c.workspace.library(s(a, "library")); }

const QJsonObject kLib = param("string", "library name"), kCell = param("string", "cell name"),
                  kView = param("string", "view name");
const QJsonObject kCoord = param("integer", "coordinate, in database units");
const QJsonObject kPoints = {{"type", "array"}, {"description", "points [[x, y], ...], in database units"},
                             {"items", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "integer"}}}}}};
// [{kind, key}]: an instance by name, the others by id
const QJsonObject kObjects = {
    {"type", "array"}, {"description", "objects: [{kind, key}], an instance's key its name, the others' their id"},
    {"items", QJsonObject{{"type", "object"},
                          {"properties", QJsonObject{{"kind", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"shape", "pin", "instance", "wire", "label"}}}},
                                                     {"key", QJsonObject{{"description", "the instance's name, or the object's id"}}}}},
                          {"required", QJsonArray{"kind", "key"}}}}};
const QJsonObject kOrient = {{"type", "string"}, {"description", "orientation"},
                             {"enum", QJsonArray{"R0", "R90", "R180", "R270", "MX", "MY", "MXR90", "MYR90"}}};

oadb::Point point(const QJsonValue& v) {
    const QJsonArray a = v.toArray();
    if (a.size() != 2) throw std::invalid_argument("a point is [x, y]");
    return {(int64_t)a[0].toDouble(), (int64_t)a[1].toDouble()};
}
std::vector<oadb::Point> points(const QJsonValue& v) {
    std::vector<oadb::Point> out;
    for (const auto& p : v.toArray()) out.push_back(point(p));
    return out;
}
std::vector<std::pair<std::string, std::string>> objects(const QJsonValue& v) {
    std::vector<std::pair<std::string, std::string>> out;
    for (const auto& o : v.toArray()) {
        const QJsonValue k = o.toObject()["key"];
        if (!k.isString() && !k.isDouble()) throw std::invalid_argument("an object's key is its name or its id");
        out.emplace_back(o.toObject()["kind"].toString().toStdString(),
                         k.isString() ? k.toString().toStdString() : std::to_string((long long)k.toDouble()));
    }
    if (out.empty()) throw std::invalid_argument("no objects given");
    return out;
}
QJsonArray json(const std::vector<oadb::Point>& ps) {
    QJsonArray a;
    for (const auto& p : ps) a.append(QJsonArray{(double)p.x, (double)p.y});
    return a;
}
QJsonValue parsed(const std::string& text) {  // stored JSON text -> value (scalars included)
    return QJsonDocument::fromJson(QByteArray("[") + QByteArray::fromStdString(text) + "]").array().at(0);
}
std::string text(const QJsonValue& v) {
    const QByteArray a = QJsonDocument(QJsonArray{v}).toJson(QJsonDocument::Compact);
    return a.mid(1, a.size() - 2).toStdString();
}

using Chosen = std::set<std::pair<std::string, std::string>>;  // (kind, key)

QJsonArray storedConstraints(const oadb::Library& l, const std::string& cell, const std::string& view) {
    return QJsonDocument::fromJson(QByteArray::fromStdString(l.prop(cell, view, "constraints").value_or("[]"))).array();
}
// The constraints, each that cannot be drawn as it is with its problem, and the sizes that would do
QJsonArray constraintsJson(Context& c, const std::string& lib, const std::string& cell, const std::string& view) {
    QJsonArray all = storedConstraints(c.workspace.library(lib), cell, view);
    const auto states = constraintStates(c.workspace, lib, cell, view);
    for (qsizetype k = 0; k < all.size() && k < (qsizetype)states.size(); ++k) {
        const ConstraintState& state = states[(size_t)k];
        if (state.problem.empty()) continue;
        QJsonObject o = all[k].toObject();
        o["problem"] = q(state.problem);
        if (!state.fix.empty()) {
            QJsonArray fix;
            for (const auto& [name, params] : state.fix) {
                QJsonObject p;
                for (const auto& [key, value] : params) p[q(key)] = q(value);
                fix.append(QJsonObject{{"instance", q(name)}, {"params", p}});
            }
            o["offer"] = q(state.offer), o["fix"] = fix;
        }
        all[k] = o;
    }
    return all;
}

// The view's objects as JSON: what an editor (or an agent) reads back; `only` some of them, when given
QJsonObject viewJson(oadb::Library& l, const std::string& cell, const std::string& view, const Chosen* only = nullptr, const QJsonArray& constraints = {}) {
    QJsonArray pins, insts, wires, labels, shapes;
    size_t met = 0;
    const auto want = [&](const char* kind, const std::string& key) {
        const bool yes = !only || only->count({kind, key});
        met += yes;
        return yes;
    };
    for (const auto& p : l.pins(cell, view))
        if (want("pin", std::to_string(p.id))) pins.append(QJsonObject{{"id", (double)p.id}, {"name", q(p.name)}, {"direction", q(p.direction)}, {"at", json({p.at})[0]}});
    std::map<QString, QJsonValue> matched, unmatched;  // by a layout constraint: with whom, and what keeps it from being drawn
    for (const auto& v : constraints) {
        const QJsonArray all = v.toObject()["instances"].toArray();
        for (const auto& one : all) {
            QStringList others;
            for (const auto& n : all) if (n != one) others << n.toString();
            matched[one.toString()] = others.join(", ");
            if (v.toObject().contains("problem")) unmatched[one.toString()] = v.toObject()["problem"];
        }
    }
    for (const auto& i : l.instances(cell, view)) {
        if (!want("instance", i.name)) continue;
        QJsonObject params;
        for (const auto& [k, v] : i.params) params[q(k)] = q(v);
        insts.append(QJsonObject{{"name", q(i.name)}, {"master", q(i.lib + "/" + i.cell + "/" + i.view)}, {"at", json({i.at})[0]},
                                 {"orient", q(i.orient)}, {"params", params}});
        if (const auto m = matched.find(q(i.name)); m != matched.end()) {
            QJsonObject o = insts.last().toObject();
            o["matched"] = m->second;
            if (const auto why = unmatched.find(q(i.name)); why != unmatched.end()) o["not_drawable"] = why->second;
            insts.replace(insts.size() - 1, o);
        }
    }
    for (const auto& w : l.wires(cell, view)) if (want("wire", std::to_string(w.id))) wires.append(QJsonObject{{"id", (double)w.id}, {"points", json(w.points)}});
    for (const auto& b : l.labels(cell, view))
        if (want("label", std::to_string(b.id))) labels.append(QJsonObject{{"id", (double)b.id}, {"name", q(b.name)}, {"at", json({b.at})[0]}});
    for (const auto& h : l.shapes(cell, view))
        if (want("shape", std::to_string(h.id))) shapes.append(QJsonObject{{"id", (double)h.id}, {"kind", q(h.kind)}, {"layer", q(h.layer)}, {"points", json(h.points)}, {"text", q(h.text)},
                                  {"justify", q(h.justify)}});
    if (only && met != only->size()) throw std::invalid_argument("an object given is not in " + cell + "/" + view);
    return {{"type", q(l.viewType(cell, view))}, {"pins", pins}, {"instances", insts}, {"wires", wires}, {"labels", labels}, {"shapes", shapes}};
}

// A name, or when it is taken the next number free: M1 to M2, in to in1, d<3:0> to d1<3:0>. Taken from now on
std::string unused(const std::string& name, std::set<std::string>& taken) {
    const size_t bus = name.find(',') == std::string::npos ? name.find('<', 1) : std::string::npos;
    const std::string base = name.substr(0, bus), range = bus == std::string::npos ? "" : name.substr(bus);
    if (taken.insert(base).second) return name;
    size_t at = base.size();
    while (at > 0 && base.size() - at < 9 && std::isdigit((unsigned char)base[at - 1])) --at;
    for (long k = at < base.size() ? std::stol(base.substr(at)) + 1 : 1;; ++k)
        if (const std::string next = base.substr(0, at) + std::to_string(k); taken.insert(next).second) return next + range;
}
std::string baseOf(const std::string& name) { return name.find(',') == std::string::npos ? name.substr(0, name.find('<', 1)) : name; }

// Objects as view_get gives them, placed in a view: turned by `orient` about a point, then moved by dx, dy; instances and pins whose name is taken get the next free one. What was made, [{kind, key}]
QJsonArray place(Context& c, oadb::Library& l, const std::string& cell, const std::string& view, const QJsonObject& content, int64_t dx, int64_t dy, const std::string& by = "R0", oadb::Point about = {}) {
    QJsonArray made;
    const auto add = [&](const char* kind, const QString& key) { made.append(QJsonObject{{"kind", kind}, {"key", key}}); };
    const auto moved = [&](const QJsonValue& v) {
        const oadb::Point p = point(v), t = sch::transform(by, {p.x - about.x, p.y - about.y});
        return oadb::Point{t.x + about.x + dx, t.y + about.y + dy};
    };
    const auto all = [&](const QJsonValue& v) {
        std::vector<oadb::Point> out;
        for (const auto& p : v.toArray()) out.push_back(moved(p));
        return out;
    };
    for (const QString& k : content.keys())
        if (!QStringList{"type", "pins", "instances", "wires", "labels", "shapes"}.contains(k)) throw std::invalid_argument("objects holds pins, instances, wires, labels and shapes, as view_get gives them, not '" + k.toStdString() + "'");
    std::set<std::string> names, ports;
    for (const auto& p : l.pins(cell, view)) ports.insert(baseOf(p.name));
    for (const auto& i : l.instances(cell, view)) names.insert(baseOf(i.name));
    l.change("copy in " + cell, [&] {
        for (const auto& v : content["shapes"].toArray()) {
            const QJsonObject o = v.toObject();
            add("shape", QString::number((qint64)l.addShape(cell, view, {0, s(o, "kind"), s(o, "layer"), all(o["points"]), s(o, "text"), s(o, "kind") == "label" ? sch::justified(s(o, "justify"), by) : ""})));
        }
        for (const auto& v : content["pins"].toArray()) {
            const QJsonObject o = v.toObject();
            sch::bits(s(o, "name"));
            add("pin", QString::number((qint64)l.addPin(cell, view, {0, unused(s(o, "name"), ports), s(o, "direction"), moved(o["at"])})));
        }
        for (const auto& v : content["instances"].toArray()) {
            const QJsonObject o = v.toObject();
            const QStringList m = o["master"].toString().split('/');
            if (m.size() != 3 || c.workspace.library(m[0].toStdString()).viewType(m[1].toStdString(), m[2].toStdString()) != "symbol") throw std::invalid_argument(s(o, "master") + " is not a symbol");
            std::map<std::string, std::string> params;
            const QJsonObject given = o["params"].toObject();
            for (auto it = given.begin(); it != given.end(); ++it) params[it.key().toStdString()] = it.value().toString().toStdString();
            sch::bits(s(o, "name"));
            const std::string name = unused(s(o, "name"), names);
            l.addInstance(cell, view, {0, name, m[0].toStdString(), m[1].toStdString(), m[2].toStdString(), moved(o["at"]), sch::turned(s(o, "orient"), by), params});
            add("instance", q(name));
        }
        for (const auto& v : content["wires"].toArray()) add("wire", QString::number((qint64)l.addWire(cell, view, {0, all(v.toObject()["points"])})));
        for (const auto& v : content["labels"].toArray()) {
            sch::bits(s(v.toObject(), "name"));
            add("label", QString::number((qint64)l.addLabel(cell, view, {0, s(v.toObject(), "name"), moved(v.toObject()["at"])})));
        }
        if (made.isEmpty()) throw std::invalid_argument("no objects given");
    });
    return made;
}

int64_t whole(const QJsonValue& v, const QString& what) {
    if (!v.isDouble() || v.toDouble() != std::floor(v.toDouble())) throw std::invalid_argument(what.toStdString() + " is a whole number of database units");
    return (int64_t)v.toDouble();
}

// An instance's new name, in the layout constraints on it too
void rename(oadb::Library& l, const std::string& cell, const std::string& view, const std::string& from, const std::string& to) {
    sch::bits(to);
    l.renameInstance(cell, view, from, to);
    const auto stored = l.prop(cell, view, "constraints");
    if (!stored) return;
    QJsonArray all = parsed(*stored).toArray();
    for (int k = 0; k < all.size(); ++k) {
        QJsonObject one = all[k].toObject();
        QJsonArray names = one["instances"].toArray();
        for (int n = 0; n < names.size(); ++n) if (names[n] == q(from)) names[n] = q(to);
        one["instances"] = names;
        all[k] = one;
    }
    l.setProp(cell, view, "constraints", text(all));
}

// A command's parameters for one instance, as its device's form has them kept: checked, a finger's width turned into the total
std::map<std::string, std::string> held(Context& c, const std::string& ml, const std::string& mc, const Params& own, const QJsonObject& given, const std::string& who) {
    Params changes;
    for (auto it = given.begin(); it != given.end(); ++it) {
        if (!it.value().isString()) throw std::invalid_argument("parameter " + it.key().toStdString() + ": a value is a string");
        changes[it.key().toStdString()] = it.value().toString().toStdString();
    }
    const QJsonObject form = cellForm(c.workspace, ml, mc);
    return form.isEmpty() ? changes : formChanges(form, cellParams(c.workspace, ml, mc), own, changes, who);
}

oadb::Instance instanceNamed(oadb::Library& l, const std::string& cell, const std::string& view, const std::string& name) {
    for (const auto& i : l.instances(cell, view))
        if (i.name == name) return i;
    throw std::invalid_argument("no instance " + name + " in " + cell + "/" + view);
}

// Every instance of a schematic with its parameters, grouped by device: {columns: [{name, title, unit}], groups: [{device, title, rows: [{instance, values: {name: {value, standard, fixed}}}]}]}
QJsonObject deviceTable(Context& c, oadb::Library& l, const std::string& cell, const std::string& view) {
    if (l.viewType(cell, view) != "schematic") throw std::invalid_argument(cell + "/" + view + " is not a schematic");
    QJsonArray columns, groups;
    std::set<QString> named;
    std::map<std::string, std::vector<oadb::Instance>> by;  // by master
    for (const auto& i : l.instances(cell, view)) by[i.lib + "/" + i.cell].push_back(i);
    for (const auto& [device, all] : by) {
        const std::string ml = all[0].lib, mc = all[0].cell;
        const QJsonObject form = cellForm(c.workspace, ml, mc);
        const Params defaults = cellParams(c.workspace, ml, mc);
        QJsonArray rows;
        for (const auto& i : all) {
            QJsonObject values;
            const auto put = [&](const QString& name, const QString& title, const QString& unit, const QString& value, bool standard, bool fixed) {
                if (named.insert(name).second) columns.append(QJsonObject{{"name", name}, {"title", title}, {"unit", unit}});
                values[name] = QJsonObject{{"value", value}, {"standard", standard}, {"fixed", fixed}};
            };
            std::set<std::string> formed;
            for (const auto& v : formValues(form, defaults, i.params)) {
                const QJsonObject f = v.toObject();
                const QString name = f.value("name").toString();
                formed.insert(name.toStdString());
                if (name != "effective") put(name, f.value("title").toString(), f.value("unit").toString(), f.value("value").toString(), f.value("standard").toBool(), f.value("fixed").toBool());
            }
            Params rest = defaults;
            for (const auto& [k, v] : i.params) rest[k] = v;
            for (const auto& [k, v] : rest)
                if (!formed.count(k)) put(q(k), q(k), "", q(v), !i.params.count(k), false);
            rows.append(QJsonObject{{"instance", q(i.name)}, {"values", values}});
        }
        groups.append(QJsonObject{{"device", q(device)}, {"title", form.value("title").toString(q(mc))}, {"rows", rows}});
    }
    return {{"columns", columns}, {"groups", groups}};
}

QString csv(const QStringList& cells) {
    QStringList out;
    for (QString v : cells) out << (v.contains(',') || v.contains('"') || v.contains('\n') ? '"' + v.replace('"', "\"\"") + '"' : v);
    return out.join(',') + "\r\n";
}

// A wire out of every open pin of the instances, its net's name at the far end: one undo step
QJsonArray stubs(Context& c, oadb::Library& l, const std::string& library, const std::string& cell, const std::string& view, const std::set<std::string>& chosen, int64_t length, const std::string& prefix, const std::string& suffix) {
    std::set<std::pair<int64_t, int64_t>> held;  // where something already is: a wire's end, a label, two pins
    std::map<std::pair<int64_t, int64_t>, int> pinsAt;
    for (const auto& w : l.wires(cell, view))
        for (const auto& p : {w.points.front(), w.points.back()}) held.insert({p.x, p.y});
    for (const auto& n : l.labels(cell, view)) held.insert({n.at.x, n.at.y});
    for (const auto& p : l.pins(cell, view)) ++pinsAt[{p.at.x, p.at.y}];
    struct Stub { std::string instance, pin, name; oadb::Point from, to; };
    std::vector<Stub> open;
    std::set<std::string> found;
    for (const auto& i : l.instances(cell, view)) {
        const std::vector<oadb::Pin> of = c.workspace.library(i.lib).pins(i.cell, i.view);
        for (const auto& p : of) ++pinsAt[{sch::place(i, p.at).x, sch::place(i, p.at).y}];
        if (!chosen.count(i.name)) continue;
        found.insert(i.name);
        // a pin leads away from the middle of its symbol
        int64_t x0 = INT64_MAX, y0 = INT64_MAX, x1 = INT64_MIN, y1 = INT64_MIN;
        const auto take = [&](oadb::Point p) { x0 = std::min(x0, p.x), y0 = std::min(y0, p.y), x1 = std::max(x1, p.x), y1 = std::max(y1, p.y); };
        for (const auto& s : c.workspace.library(i.lib).shapes(i.cell, i.view))
            if (s.kind != "label") for (const auto& p : s.points) take(p);
        for (const auto& p : of) take(p.at);
        for (const auto& p : of) {
            const int64_t dx = 2 * p.at.x - x0 - x1, dy = 2 * p.at.y - y0 - y1;
            const oadb::Point way = sch::transform(i.orient, std::abs(dy) > std::abs(dx) ? oadb::Point{0, dy < 0 ? -1 : 1} : oadb::Point{dx < 0 ? -1 : 1, 0});
            const oadb::Point from = sch::place(i, p.at);
            const size_t range = p.name.find('<');
            const std::string name = prefix + p.name.substr(0, range) + suffix + (range == std::string::npos ? "" : p.name.substr(range));
            open.push_back({i.name, p.name, name, from, {from.x + way.x * length, from.y + way.y * length}});
        }
    }
    for (const auto& n : chosen)
        if (!found.count(n)) throw std::invalid_argument("no instance " + n + " in " + cell + "/" + view);
    open.erase(std::remove_if(open.begin(), open.end(), [&](const Stub& s) { return held.count({s.from.x, s.from.y}) || pinsAt[{s.from.x, s.from.y}] > 1; }), open.end());
    if (open.empty()) throw std::invalid_argument("every pin of these has a wire or a name on it already");

    // nor may one touch a wire there is, even one that leads to no pin
    const auto on = [](oadb::Point p, oadb::Point a, oadb::Point b) {
        return (b.x - a.x) * (p.y - a.y) == (b.y - a.y) * (p.x - a.x) && p.x >= std::min(a.x, b.x) && p.x <= std::max(a.x, b.x) && p.y >= std::min(a.y, b.y) && p.y <= std::max(a.y, b.y);
    };
    for (const auto& w : l.wires(cell, view))
        for (const Stub& s : open) {
            bool hit = on(w.points.front(), s.from, s.to) || on(w.points.back(), s.from, s.to);
            for (size_t k = 1; k < w.points.size(); ++k) hit = hit || on(s.to, w.points[k - 1], w.points[k]);
            if (hit) throw std::invalid_argument("the stub on " + s.instance + " pin " + s.pin + " would run into a wire (try a shorter length)");
        }
    using Terminals = std::set<std::pair<std::string, std::string>>;
    const auto netsOf = [](const sch::Connectivity& k) {
        std::map<std::string, Terminals> out;
        for (const auto& n : k.nets)
            for (const auto& t : n.terminals) out[n.name].insert({t.instance, t.pin});
        return out;
    };
    const sch::Connectivity before = sch::extract(c.workspace, library, cell, view);
    auto was = netsOf(before);
    QJsonArray made;
    l.change("wire stubs on " + std::to_string(chosen.size()) + " instance(s)", [&] {
        for (const Stub& s : open) {
            sch::bits(s.name);
            l.addWire(cell, view, {0, {s.from, s.to}});
            l.addLabel(cell, view, {0, s.name, s.to});
            made.append(QJsonObject{{"instance", q(s.instance)}, {"pin", q(s.pin)}, {"net", q(s.name)}});
        }
        // a stub must join its own pin to its name's net, and nothing else to anything
        const sch::Connectivity after = sch::extract(c.workspace, library, cell, view);
        if (after.errors.size() > before.errors.size()) throw std::invalid_argument("the stubs would not be sound: " + after.errors.back() + " (try a shorter length, or a prefix or suffix)");
        std::set<std::string> named;
        for (const Stub& s : open) for (const auto& b : sch::bits(s.name)) named.insert(b);
        for (const auto& [net, terminals] : netsOf(after))
            for (const auto& t : terminals) {
                const bool stubbed = std::any_of(open.begin(), open.end(), [&](const Stub& s) { return t.first == s.instance || t.first.rfind(s.instance.substr(0, s.instance.find('<')) + "<", 0) == 0; });
                const bool had = was.count(net) && was[net].count(t);
                if (named.count(net) && !had && !stubbed) throw std::invalid_argument("a stub would reach " + t.first + " pin " + t.second + " on net " + net + " (try a shorter length)");
            }
    });
    return made;
}

}  // namespace

void addSchematicCommands(Registry& r) {
    const QJsonObject kInstances = {{"type", "array"}, {"description", "the instances' names"}, {"items", QJsonObject{{"type", "string"}}}};
    r.add({"cell_prop_set", "Sets a cell property (CDF parameters, simulator info, instNamePrefix, ...) to a JSON value.",
           object({{"library", kLib}, {"cell", kCell}, {"key", param("string", "property name")}, {"value", param("", "any JSON value")}}),
           [](Context& c, const QJsonObject& a) {
               if (a["key"] == "form")
                   if (const QString why = formProblem(a["value"]); !why.isEmpty()) throw std::invalid_argument(why.toStdString());
               lib(c, a).setCellProp(s(a, "cell"), s(a, "key"), text(a["value"]));
               return a["value"];
           }});
    r.add({"cell_prop_get", "Returns a cell property.", object({{"library", kLib}, {"cell", kCell}, {"key", param("string", "property name")}}),
           [](Context& c, const QJsonObject& a) {
               const auto v = lib(c, a).cellProp(s(a, "cell"), s(a, "key"));
               if (!v) throw std::runtime_error("no property '" + s(a, "key") + "' on cell " + s(a, "cell"));
               return parsed(*v);
           }, true});

    r.add({"view_get", "Returns a schematic's or symbol's objects, or those given: pins, instances (matched: those a constraint draws it with; not_drawable: why it cannot yet), wires, labels, shapes. objects_add takes the same.",
           object({{"library", kLib}, {"cell", kCell}, {"view", kView}}, {{"objects", kObjects}}),
           [](Context& c, const QJsonObject& a) {
               if (!a.contains("objects")) return QJsonValue(viewJson(lib(c, a), s(a, "cell"), s(a, "view"), nullptr, constraintsJson(c, s(a, "library"), s(a, "cell"), s(a, "view"))));
               const auto given = objects(a["objects"]);
               const Chosen only(given.begin(), given.end());
               return QJsonValue(viewJson(lib(c, a), s(a, "cell"), s(a, "view"), &only, constraintsJson(c, s(a, "library"), s(a, "cell"), s(a, "view"))));
           }, true});
    r.add({"shape_add", "Adds a drawing shape (line, rect, polygon, ellipse, label) to a symbol or schematic; returns its id.",
           object({{"library", kLib}, {"cell", kCell}, {"view", kView},
                   {"kind", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"line", "rect", "polygon", "ellipse", "label"}}, {"description", "shape kind"}}},
                   {"points", kPoints}},
                  {{"layer", param("string", "drawing layer (default device)")}, {"text", param("string", "a label's text")},
                   {"justify", QJsonObject{{"type", "string"}, {"description", "a label's justification (default centerLeft)"},
                                           {"enum", QJsonArray{"upperLeft", "upperCenter", "upperRight", "centerLeft", "centerCenter",
                                                               "centerRight", "lowerLeft", "lowerCenter", "lowerRight"}}}}}),
           [](Context& c, const QJsonObject& a) {
               const std::string layer = a.contains("layer") ? s(a, "layer") : "device";
               return QJsonValue((double)lib(c, a).addShape(s(a, "cell"), s(a, "view"), {0, s(a, "kind"), layer, points(a["points"]), s(a, "text"), s(a, "justify")}));
           }});
    r.add({"pin_add", "Adds a pin (a symbol's terminal or a schematic's port), d<3:0> for a bus's; returns its id.",
           object({{"library", kLib}, {"cell", kCell}, {"view", kView}, {"name", param("string", "pin name")},
                   {"direction", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"input", "output", "inputOutput"}}, {"description", "direction"}}},
                   {"x", kCoord}, {"y", kCoord}}),
           [](Context& c, const QJsonObject& a) {
               sch::bits(s(a, "name"));  // a bus's name it can read, or it throws
               return QJsonValue((double)lib(c, a).addPin(s(a, "cell"), s(a, "view"),
                                                          {0, s(a, "name"), s(a, "direction"), {(int64_t)a["x"].toDouble(), (int64_t)a["y"].toDouble()}}));
           }});
    r.add({"instance_add", "Places an instance of a master symbol in a schematic; returns its name (by the master's "
                           "instNamePrefix, else I, and the next free number, unless given; I0<3:0> is an array of four).",
           object({{"library", kLib}, {"cell", kCell}, {"view", kView}, {"master_library", kLib}, {"master_cell", kCell},
                   {"x", kCoord}, {"y", kCoord}},
                  {{"master_view", param("string", "the master's view (default symbol)")}, {"orient", kOrient},
                   {"name", param("string", "instance name")}, {"params", param("object", "parameter values (strings)")}}),
           [](Context& c, const QJsonObject& a) {
               auto& l = lib(c, a);
               const std::string ml = s(a, "master_library"), mc = s(a, "master_cell"),
                                 mv = a.contains("master_view") ? s(a, "master_view") : "symbol";
               if (c.workspace.library(ml).viewType(mc, mv) != "symbol")
                   throw std::runtime_error(ml + "/" + mc + "/" + mv + " is not a symbol");
               std::string name = s(a, "name");
               if (name.empty()) {
                   std::string prefix = "I";
                   if (const auto p = c.workspace.library(ml).cellProp(mc, "instNamePrefix")) prefix = parsed(*p).toString().toStdString();
                   std::set<std::string> taken;
                   for (const auto& i : l.instances(s(a, "cell"), s(a, "view"))) taken.insert(i.name);
                   int k = 0;
                   do name = prefix + std::to_string(k++); while (taken.count(name));
               }
               sch::bits(name);
               const auto params = held(c, ml, mc, {}, a["params"].toObject(), name);
               l.addInstance(s(a, "cell"), s(a, "view"), {0, name, ml, mc, mv, {(int64_t)a["x"].toDouble(), (int64_t)a["y"].toDouble()},
                                                           a.contains("orient") ? s(a, "orient") : "R0", params});
               return QJsonValue(q(name));
           }});
    r.add({"instance_move", "Moves (and optionally reorients) an instance.",
           object({{"library", kLib}, {"cell", kCell}, {"view", kView}, {"instance", param("string", "instance name")}, {"x", kCoord}, {"y", kCoord}},
                  {{"orient", kOrient}}),
           [](Context& c, const QJsonObject& a) {
               auto& l = lib(c, a);
               std::string orient = s(a, "orient");
               if (orient.empty())
                   for (const auto& i : l.instances(s(a, "cell"), s(a, "view"))) if (i.name == s(a, "instance")) orient = i.orient;
               if (orient.empty()) throw std::runtime_error("no instance " + s(a, "instance"));
               l.moveInstance(s(a, "cell"), s(a, "view"), s(a, "instance"), {(int64_t)a["x"].toDouble(), (int64_t)a["y"].toDouble()}, orient);
               return a["instance"];
           }});
    r.add({"instance_rename", "Renames an instance, in the layout constraints on it too; I0<3:0> makes it an array of four. Returns its new name.",
           object({{"library", kLib}, {"cell", kCell}, {"view", kView}, {"instance", param("string", "instance name")}, {"to", param("string", "its new name")}}),
           [](Context& c, const QJsonObject& a) {
               auto& l = lib(c, a);
               l.change("rename " + s(a, "instance") + " to " + s(a, "to"), [&] { rename(l, s(a, "cell"), s(a, "view"), s(a, "instance"), s(a, "to")); });
               return a["to"];
           }});
    r.add({"instance_set_params", "Sets instance parameters (strings; \"\" removes one).",
           object({{"library", kLib}, {"cell", kCell}, {"view", kView}, {"instance", param("string", "instance name")},
                   {"params", param("object", "parameter values (strings)")}}),
           [](Context& c, const QJsonObject& a) {
               auto& l = lib(c, a);
               const oadb::Instance i = instanceNamed(l, s(a, "cell"), s(a, "view"), s(a, "instance"));
               l.setInstanceParams(s(a, "cell"), s(a, "view"), i.name, held(c, i.lib, i.cell, i.params, a["params"].toObject(), i.name));
               return a["instance"];
           }});
    r.add({"instances_set_params", "Sets parameters of several instances, each its own, as one undo step (\"\" removes one); each obeys its device's form.",
           object({{"library", kLib}, {"cell", kCell}, {"view", kView},
                   {"changes", QJsonObject{{"type", "array"}, {"description", "[{instance, params: {name: value}}]"}, {"items", QJsonObject{{"type", "object"}}}}}}),
           [](Context& c, const QJsonObject& a) {
               auto& l = lib(c, a);
               const std::string cell = s(a, "cell"), view = s(a, "view");
               const QJsonArray changes = a["changes"].toArray();
               if (changes.isEmpty()) throw std::invalid_argument("no changes given");
               l.change("set parameters of " + std::to_string(changes.size()) + " instance(s)", [&] {
                   for (const auto& v : changes) {
                       const QJsonObject one = v.toObject();
                       if (one.size() != 2 || !one.value("instance").isString() || !one.value("params").isObject()) throw std::invalid_argument("a change is {instance, params: {name: value}}");
                       const oadb::Instance i = instanceNamed(l, cell, view, s(one, "instance"));
                       l.setInstanceParams(cell, view, i.name, held(c, i.lib, i.cell, i.params, one.value("params").toObject(), i.name));
                   }
               });
               return QJsonValue((double)changes.size());
           }});
    r.add({"instance_stubs", "Draws a wire stub with its net's name on every open pin of the instances: the name is the pin's, with prefix before and suffix after. One undo step; returns [{instance, pin, net}].",
           object({{"library", kLib}, {"cell", kCell}, {"view", kView}, {"instances", kInstances}},
                  {{"length", param("integer", "a stub's, database units, a multiple of the 25 unit grid (default 100)")}, {"prefix", param("string", "before each net name")}, {"suffix", param("string", "after it")}}),
           [](Context& c, const QJsonObject& a) {
               const int64_t length = a.contains("length") ? (int64_t)a["length"].toDouble() : 4 * sch::kGrid;
               if (length <= 0 || length % sch::kGrid || length > 100000) throw std::invalid_argument("length is a multiple of the grid, " + std::to_string(sch::kGrid) + " database units, above 0");
               std::set<std::string> chosen;
               for (const auto& n : a["instances"].toArray()) chosen.insert(n.toString().toStdString());
               if (chosen.empty()) throw std::invalid_argument("no instances given");
               return QJsonValue(stubs(c, lib(c, a), s(a, "library"), s(a, "cell"), s(a, "view"), chosen, length, s(a, "prefix"), s(a, "suffix")));
           }});
    r.add({"device_form", "An instance's form, filled in: {title, cell, fields: [{name, title, unit, kind, value, default, standard, min, max, step, choices, about, expression, fixed}]}. The width of a finger (wf) and the total "
                          "effective width are worked out, not stored; instance_set_params takes wf and keeps it as the total.",
           object({{"library", kLib}, {"cell", kCell}, {"view", kView}, {"instance", param("string", "instance name")}}),
           [](Context& c, const QJsonObject& a) {
               const oadb::Instance i = instanceNamed(lib(c, a), s(a, "cell"), s(a, "view"), s(a, "instance"));
               const QJsonObject form = cellForm(c.workspace, i.lib, i.cell);
               if (form.isEmpty()) throw std::runtime_error(i.lib + "/" + i.cell + " has no form (cell_prop_set form; pdk_install and kit_install write their devices')");
               return QJsonValue(QJsonObject{{"title", form.value("title")}, {"instance", q(i.name)}, {"cell", q(i.lib + "/" + i.cell)},
                                             {"fields", formValues(form, cellParams(c.workspace, i.lib, i.cell), i.params)}});
           }, true});
    r.add({"device_table", "All of a schematic's devices: {columns: [{name, title, unit}], groups: [{device, title, rows: [{instance, values: {name: {value, standard, fixed}}}]}]}.",
           object({{"library", kLib}, {"cell", kCell}, {"view", kView}}),
           [](Context& c, const QJsonObject& a) { return QJsonValue(deviceTable(c, lib(c, a), s(a, "cell"), s(a, "view"))); }, true});
    r.add({"device_table_csv", "Writes a schematic's table of devices to a CSV file: a row an instance, a column a parameter. instances: only these, in this order.",
           object({{"library", kLib}, {"cell", kCell}, {"view", kView}, {"path", param("string", "the file to write")}},
                  {{"instances", QJsonObject{{"type", "array"}, {"description", "their names"}, {"items", QJsonObject{{"type", "string"}}}}}}),
           [](Context& c, const QJsonObject& a) {
               const QJsonObject table = deviceTable(c, lib(c, a), s(a, "cell"), s(a, "view"));
               QStringList head{"instance", "device"}, names;
               for (const auto& v : table["columns"].toArray()) {
                   const QJsonObject col = v.toObject();
                   names << col["name"].toString();
                   head << col["name"].toString();
               }
               std::map<QString, QString> rows;
               QStringList order;
               for (const auto& g : table["groups"].toArray())
                   for (const auto& v : g.toObject()["rows"].toArray()) {
                       const QJsonObject row = v.toObject(), values = row["values"].toObject();
                       QStringList cells{row["instance"].toString(), g.toObject()["device"].toString()};
                       for (const QString& n : names) cells << values[n].toObject()["value"].toString();
                       rows[cells[0]] = csv(cells);
                       order << cells[0];
                   }
               if (a.contains("instances")) {
                   order.clear();
                   for (const auto& v : a["instances"].toArray()) {
                       if (!rows.count(v.toString())) throw std::invalid_argument("no instance " + v.toString().toStdString() + " in this schematic");
                       order << v.toString();
                   }
               }
               QString out = csv(head);
               for (const QString& n : order) out += rows[n];
               QFile file(a["path"].toString());
               if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate) || file.write(out.toUtf8()) < 0 || !file.flush())
                   throw std::runtime_error("cannot write " + a["path"].toString().toStdString() + ": " + file.errorString().toStdString());
               return QJsonValue(QJsonObject{{"path", file.fileName()}, {"rows", order.size()}});
           }, true});
    // What the layout must keep, said on the schematic: its view property "constraints", [{type, instances}]
    const QJsonObject kConstraint = {{"type", "string"}, {"enum", QJsonArray{"matched_pair", "current_mirror", "symmetry"}},
                                     {"description", "matched_pair: two transistors of one size sharing source and body, drawn as one cell, their fingers A B B A (rows 2: B A A B below them). current_mirror: two or more of one length and "
                                                     "finger width sharing source, gate and body, drawn as one cell, their pairs of fingers about one centre: B A B for 1 : 2 (ng 2 and 4). "
                                                     "symmetry: two devices alike, of any kind, drawn as each other's mirror image about the layout's axis"}};
    r.add({"constraint_add", "Adds a layout constraint to a schematic's instances; layout_generate draws by it. Returns the constraints, as constraint_list: one that cannot be drawn as the devices are is kept, and says so.",
           object({{"library", kLib}, {"cell", kCell}, {"view", kView}, {"type", kConstraint}, {"instances", kInstances}}, {{"rows", param("integer", "a matched pair in 1 row (default) or 2")}}),
           [](Context& c, const QJsonObject& a) {
               auto& l = lib(c, a);
               const QJsonArray names = a["instances"].toArray();
               const bool mirror = a["type"] == "current_mirror", symmetry = a["type"] == "symmetry";
               const std::string what = mirror ? "a current mirror" : symmetry ? "a symmetric pair" : "a matched pair";
               QStringList given;
               for (const auto& n : names) given << n.toString();
               given.removeDuplicates();
               if (given.size() != names.size() || (mirror ? names.size() < 2 : names.size() != 2)) throw std::invalid_argument(what + (mirror ? " is two instances or more, each named once" : " is two instances"));
               std::vector<oadb::Instance> found;
               for (const auto& n : names) {
                   const auto here = l.instances(s(a, "cell"), s(a, "view"));
                   const auto at = std::find_if(here.begin(), here.end(), [&](const oadb::Instance& i) { return q(i.name) == n.toString(); });
                   if (at == here.end()) throw std::invalid_argument("no instance " + n.toString().toStdString() + " in this schematic");
                   if (!symmetry && !layout::anyTransistor(at->cell)) throw std::invalid_argument(at->name + " is a " + at->cell + ": " + what + " is of transistors, as a process's kit names them (layout_devices)");
                   found.push_back(*at);
               }
               std::string together;
               for (const auto& i : found) {  // the sizes and the wires may be put right later: constraintsJson says what is wrong with them
                   if (i.cell != found[0].cell) throw std::invalid_argument(found[0].name + " and " + i.name + " differ in kind, a " + found[0].cell + " and a " + i.cell + ": " + what + " is of one kind");
                   together += (together.empty() ? "" : ", ") + i.name;
               }
               QJsonArray all = storedConstraints(l, s(a, "cell"), s(a, "view"));
               for (const auto& v : all)
                   for (const auto& n : v.toObject()["instances"].toArray())
                       if (names.contains(n)) throw std::invalid_argument(n.toString().toStdString() + " is already matched or symmetric");
               QJsonObject added{{"type", a["type"]}, {"instances", names}};
               if (const int rows = a["rows"].toInt(1); rows != 1) {
                   if (rows != 2 || a["type"] != "matched_pair") throw std::invalid_argument("rows is 1 or 2, of a matched pair");
                   added["rows"] = 2;
               }
               all.append(added);
               l.change("match " + together, [&] { l.setProp(s(a, "cell"), s(a, "view"), "constraints", QJsonDocument(all).toJson(QJsonDocument::Compact).toStdString()); });
               return QJsonValue(constraintsJson(c, s(a, "library"), s(a, "cell"), s(a, "view")));
           }});
    r.add({"constraint_delete", "Takes away the layout constraints that name any of these instances; returns those left.",
           object({{"library", kLib}, {"cell", kCell}, {"view", kView}, {"instances", kInstances}}),
           [](Context& c, const QJsonObject& a) {
               auto& l = lib(c, a);
               const QJsonArray before = storedConstraints(l, s(a, "cell"), s(a, "view")), names = a["instances"].toArray();
               QJsonArray left;
               for (const auto& v : before) {
                   bool named = false;
                   for (const auto& n : v.toObject()["instances"].toArray()) named = named || names.contains(n);
                   if (!named) left.append(v);
               }
               if (left.size() == before.size()) throw std::invalid_argument("no constraint names them");
               l.change("unmatch", [&] { l.setProp(s(a, "cell"), s(a, "view"), "constraints", QJsonDocument(left).toJson(QJsonDocument::Compact).toStdString()); });
               return QJsonValue(left);
           }});
    r.add({"constraint_list", "A schematic's layout constraints: [{type, instances}]. One that layout_generate would refuse has its problem, by the same rule, and where other sizes would do, offer (ng=4 on M1 and M2) and fix (instances_set_params' changes).",
           object({{"library", kLib}, {"cell", kCell}, {"view", kView}}),
           [](Context& c, const QJsonObject& a) { return QJsonValue(constraintsJson(c, s(a, "library"), s(a, "cell"), s(a, "view"))); }, true});
    r.add({"wire_add", "Draws a wire (a polyline) in a schematic; returns its id.",
           object({{"library", kLib}, {"cell", kCell}, {"view", kView}, {"points", kPoints}}),
           [](Context& c, const QJsonObject& a) {
               return QJsonValue((double)lib(c, a).addWire(s(a, "cell"), s(a, "view"), {0, points(a["points"])}));
           }});
    r.add({"label_add", "Places a net label on a wire (or pin): it names that net; a name ending in ! is global. d<3:0> names a bus, d<2> on a wire drawn from it a tap; a,b<1:0> and <*2>a "
                        "bundle nets. Returns its id.",
           object({{"library", kLib}, {"cell", kCell}, {"view", kView}, {"name", param("string", "net name")}, {"x", kCoord}, {"y", kCoord}}),
           [](Context& c, const QJsonObject& a) {
               sch::bits(s(a, "name"));
               return QJsonValue((double)lib(c, a).addLabel(s(a, "cell"), s(a, "view"),
                                                            {0, s(a, "name"), {(int64_t)a["x"].toDouble(), (int64_t)a["y"].toDouble()}}));
           }});
    r.add({"objects_delete", "Deletes schematic/symbol objects, as one undo step.",
           object({{"library", kLib}, {"cell", kCell}, {"view", kView}, {"objects", kObjects}}), [](Context& c, const QJsonObject& a) {
               auto& l = lib(c, a);
               const auto objs = objects(a["objects"]);
               l.change("delete " + std::to_string(objs.size()) + " object(s)", [&] {
                   for (const auto& [kind, key] : objs) l.deleteObject(s(a, "cell"), s(a, "view"), kind, key);
               });
               return QJsonValue((double)objs.size());
           }});
    r.add({"objects_move", "Moves schematic/symbol objects by (dx, dy), as one undo step (instances keep their orientation). wires true (a schematic): the wires attached to them stretch at right angles and stay attached; "
                           "refused when no such drawing keeps what is connected.",
           object({{"library", kLib}, {"cell", kCell}, {"view", kView}, {"objects", kObjects},
                   {"dx", param("integer", "x offset, in database units")}, {"dy", param("integer", "y offset, in database units")}},
                  {{"wires", param("boolean", "keep the wires attached (default: false)")}}),
           [](Context& c, const QJsonObject& a) {
               auto& l = lib(c, a);
               const auto objs = objects(a["objects"]);
               const int64_t dx = (int64_t)a["dx"].toDouble(), dy = (int64_t)a["dy"].toDouble();
               if (a["wires"].toBool() && l.viewType(s(a, "cell"), s(a, "view")) == "schematic") {
                   sch::moveStretched(c.workspace, s(a, "library"), s(a, "cell"), s(a, "view"), objs, dx, dy);
                   return QJsonValue((double)objs.size());
               }
               l.change("move " + std::to_string(objs.size()) + " object(s)", [&] {
                   for (const auto& [kind, key] : objs) l.moveObject(s(a, "cell"), s(a, "view"), kind, key, dx, dy);
               });
               return QJsonValue((double)objs.size());
           }});

    const QJsonObject kDx = param("integer", "x offset, in database units"), kDy = param("integer", "y offset, in database units");
    r.add({"objects_copy", "Copies schematic/symbol objects within their view, offset by (dx, dy), as one undo step; copies: that many, each as far from the last. Instances and pins get the next free name (M1 to M2). Returns the new ones, [{kind, key}].",
           object({{"library", kLib}, {"cell", kCell}, {"view", kView}, {"objects", kObjects}, {"dx", kDx}, {"dy", kDy}}, {{"copies", param("integer", "how many, 1 to 1000 (default 1)")}}),
           [](Context& c, const QJsonObject& a) {
               auto& l = lib(c, a);
               const auto given = objects(a["objects"]);
               const Chosen only(given.begin(), given.end());
               const int copies = a.contains("copies") ? a["copies"].toInt() : 1;
               if (copies < 1 || copies > 1000) throw std::invalid_argument("copies is a whole number from 1 to 1000");
               const QJsonObject content = viewJson(l, s(a, "cell"), s(a, "view"), &only);
               QJsonArray made;
               l.change("copy in " + s(a, "cell"), [&] {
                   for (int k = 1; k <= copies; ++k)
                       for (const auto& v : place(c, l, s(a, "cell"), s(a, "view"), content, k * (int64_t)a["dx"].toDouble(), k * (int64_t)a["dy"].toDouble())) made.append(v);
               });
               return QJsonValue(made);
           }});
    r.add({"objects_add", "Adds schematic/symbol objects given as view_get returns them (of any cell: this is Paste), turned by orient about (x, y) and then offset by (dx, dy), as one undo step. A taken instance or pin "
                          "name becomes the next free one. Returns what it made, [{kind, key}].",
           object({{"library", kLib}, {"cell", kCell}, {"view", kView}, {"content", param("object", "pins, instances, wires, labels and shapes, as view_get gives them")}},
                  {{"dx", kDx}, {"dy", kDy}, {"orient", kOrient}, {"x", kCoord}, {"y", kCoord}}),
           [](Context& c, const QJsonObject& a) {
               return QJsonValue(place(c, lib(c, a), s(a, "cell"), s(a, "view"), a["content"].toObject(), (int64_t)a["dx"].toDouble(), (int64_t)a["dy"].toDouble(), a.contains("orient") ? s(a, "orient") : "R0",
                                       {(int64_t)a["x"].toDouble(), (int64_t)a["y"].toDouble()}));
           }});
    r.add({"objects_turn", "Turns or mirrors schematic/symbol objects together about a point, as one undo step: R90 is a quarter turn counter-clockwise, MY swaps left and right, MX top and bottom. Texts stay upright.",
           object({{"library", kLib}, {"cell", kCell}, {"view", kView}, {"objects", kObjects}, {"orient", kOrient}, {"x", kCoord}, {"y", kCoord}}),
           [](Context& c, const QJsonObject& a) {
               auto& l = lib(c, a);
               const std::string cell = s(a, "cell"), view = s(a, "view"), by = s(a, "orient");
               const oadb::Point about{(int64_t)a["x"].toDouble(), (int64_t)a["y"].toDouble()};
               const auto turn = [&](oadb::Point& p) {
                   const oadb::Point t = sch::transform(by, {p.x - about.x, p.y - about.y});
                   p = {t.x + about.x, t.y + about.y};
               };
               const auto given = objects(a["objects"]);
               const Chosen only(given.begin(), given.end());
               size_t met = 0;
               const auto want = [&](const char* kind, const std::string& key) {
                   const bool yes = only.count({kind, key}) > 0;
                   met += yes;
                   return yes;
               };
               l.change("turn " + std::to_string(only.size()) + " object(s)", [&] {
                   for (auto o : l.shapes(cell, view)) if (want("shape", std::to_string(o.id))) {
                       for (auto& p : o.points) turn(p);
                       if (o.kind == "label") o.justify = sch::justified(o.justify, by);
                       l.replace(cell, view, o);
                   }
                   for (auto o : l.pins(cell, view)) if (want("pin", std::to_string(o.id))) turn(o.at), l.replace(cell, view, o);
                   for (auto o : l.wires(cell, view)) if (want("wire", std::to_string(o.id))) {
                       for (auto& p : o.points) turn(p);
                       l.replace(cell, view, o);
                   }
                   for (auto o : l.labels(cell, view)) if (want("label", std::to_string(o.id))) turn(o.at), l.replace(cell, view, o);
                   for (auto o : l.instances(cell, view)) if (want("instance", o.name)) {
                       turn(o.at);
                       o.orient = sch::turned(o.orient, by);
                       l.replace(cell, view, o);
                   }
                   if (met != only.size()) throw std::invalid_argument("an object given is not in " + cell + "/" + view);
               });
               return QJsonValue((double)only.size());
           }});
    r.add({"objects_set", "Sets properties of schematic/symbol objects, the same on each, as one undo step: this is the Properties panel. An instance has name, master (library/cell/view), x, y, orient and params ({name: value}, \"\" takes one "
                          "away); a pin name, direction, x, y; a label name, x, y; a shape layer, and when it is a label text, justify, x, y. A name goes to one object of a kind at a time, except a label's.",
           object({{"library", kLib}, {"cell", kCell}, {"view", kView}, {"objects", kObjects}, {"values", param("object", "the properties to set, by name")}}),
           [](Context& c, const QJsonObject& a) {
               auto& l = lib(c, a);
               const std::string cell = s(a, "cell"), view = s(a, "view");
               const QJsonObject values = a["values"].toObject();
               if (values.isEmpty()) throw std::invalid_argument("no values given");
               const auto given = objects(a["objects"]);
               const Chosen only(given.begin(), given.end());
               const auto known = [&](const std::string& what, std::initializer_list<const char*> names) {
                   for (auto it = values.begin(); it != values.end(); ++it) {
                       if (std::find(names.begin(), names.end(), it.key()) == names.end()) throw std::invalid_argument(what + " has no '" + it.key().toStdString() + "'");
                       if (it.key() != "params" && it.key() != "x" && it.key() != "y" && !it.value().isString()) throw std::invalid_argument(it.key().toStdString() + " is a text");
                   }
               };
               const auto set = [&](const char* key, std::string& to) { if (values.contains(key)) to = s(values, key); };
               const auto at = [&](oadb::Point& p) {
                   if (values.contains("x")) p.x = whole(values["x"], "x");
                   if (values.contains("y")) p.y = whole(values["y"], "y");
               };
               size_t met = 0;
               const auto want = [&](const char* kind, const std::string& key) {
                   const bool yes = only.count({kind, key}) > 0;
                   met += yes;
                   return yes;
               };
               QStringList names = values.keys();
               l.change("set " + names.join(", ").toStdString() + " of " + std::to_string(only.size()) + " object(s)", [&] {
                   for (auto o : l.shapes(cell, view)) if (want("shape", std::to_string(o.id))) {
                       if (o.kind == "label") known("a label", {"layer", "text", "justify", "x", "y"});
                       else known("a " + o.kind, {"layer"});
                       set("layer", o.layer), set("text", o.text), set("justify", o.justify);
                       if (o.kind == "label") at(o.points[0]);
                       l.replace(cell, view, o);
                   }
                   for (auto o : l.pins(cell, view)) if (want("pin", std::to_string(o.id))) {
                       known("a pin", {"name", "direction", "x", "y"});
                       set("name", o.name), set("direction", o.direction), at(o.at);
                       sch::bits(o.name);
                       l.replace(cell, view, o);
                   }
                   for (auto o : l.labels(cell, view)) if (want("label", std::to_string(o.id))) {
                       known("a net label", {"name", "x", "y"});
                       set("name", o.name), at(o.at);
                       sch::bits(o.name);
                       l.replace(cell, view, o);
                   }
                   for (auto o : l.instances(cell, view)) if (want("instance", o.name)) {
                       known("an instance", {"name", "master", "x", "y", "orient", "params"});
                       const std::string was = o.name;
                       if (values.contains("master")) {
                           const QStringList m = values["master"].toString().split('/');
                           if (m.size() != 3 || c.workspace.library(m[0].toStdString()).viewType(m[1].toStdString(), m[2].toStdString()) != "symbol") throw std::invalid_argument(s(values, "master") + " is not a symbol: library/cell/view");
                           o.lib = m[0].toStdString(), o.cell = m[1].toStdString(), o.view = m[2].toStdString();
                       }
                       set("orient", o.orient), at(o.at);
                       l.replace(cell, view, o);
                       if (values.contains("params")) {
                           if (!values["params"].isObject()) throw std::invalid_argument("params is {name: value}");
                           l.setInstanceParams(cell, view, was, held(c, o.lib, o.cell, o.params, values["params"].toObject(), was));
                       }
                       if (values.contains("name") && s(values, "name") != was) rename(l, cell, view, was, s(values, "name"));
                   }
                   for (const auto& w : l.wires(cell, view)) if (want("wire", std::to_string(w.id))) throw std::invalid_argument("a wire has no properties: name its net with a label");
                   if (met != only.size()) throw std::invalid_argument("an object given is not in " + cell + "/" + view);
               });
               return QJsonValue((double)only.size());
           }});

    r.add({"schematic_check", "Checks a schematic's connectivity: returns its nets (with each instance pin and port), errors "
                              "(shorts, labels on nothing, missing masters), warnings (floating pins, dangling wires, "
                              "a symbol whose pins differ, a layout constraint that cannot be drawn), and each wire's and label's net (by id). Nets are single bits; a bus's wire has the bus's name.",
           object({{"library", kLib}, {"cell", kCell}, {"view", kView}}), [](Context& c, const QJsonObject& a) {
               const sch::Connectivity k = sch::extract(c.workspace, s(a, "library"), s(a, "cell"), s(a, "view"));
               QJsonArray nets, errors, warnings;
               for (const auto& n : k.nets) {
                   QJsonArray terms;
                   for (const auto& t : n.terminals)
                       terms.append(t.instance.empty() ? QJsonObject{{"pin", q(t.pin)}} : QJsonObject{{"instance", q(t.instance)}, {"pin", q(t.pin)}});
                   nets.append(QJsonObject{{"name", q(n.name)}, {"global", n.global}, {"terminals", terms}});
               }
               for (const auto& e : k.errors) errors.append(q(e));
               for (const auto& w : k.warnings) warnings.append(q(w));
               for (const auto& v : constraintsJson(c, s(a, "library"), s(a, "cell"), s(a, "view")))
                   if (const QJsonObject o = v.toObject(); o.contains("problem")) {
                       QStringList who;
                       for (const auto& n : o["instances"].toArray()) who << n.toString();
                       warnings.append("the layout of " + who.join(", ") + " together: " + o["problem"].toString() + (o.contains("offer") ? ". It could be drawn with " + o["offer"].toString() : QString()));
                   }
               QJsonObject wireNets, labelNets;
               for (const auto& [id, n] : k.wireNets) wireNets[QString::number((qint64)id)] = q(n);
               for (const auto& [id, n] : k.labelNets) labelNets[QString::number((qint64)id)] = q(n);
               return QJsonValue(QJsonObject{{"ok", k.ok()}, {"nets", nets}, {"errors", errors}, {"warnings", warnings},
                                             {"wires", wireNets}, {"labels", labelNets}});
           }, true});
    r.add({"symbol_generate", "Creates a symbol view from a schematic's pins (inputs left, outputs right, inout on top).",
           object({{"library", kLib}, {"cell", kCell}},
                  {{"from", param("string", "schematic view (default schematic)")}, {"to", param("string", "new symbol view (default symbol)")}}),
           [](Context& c, const QJsonObject& a) {
               const std::string from = a.contains("from") ? s(a, "from") : "schematic", to = a.contains("to") ? s(a, "to") : "symbol";
               sch::generateSymbol(lib(c, a), s(a, "cell"), from, to);
               return QJsonValue(q(to));
           }});
}

}  // namespace cmd
