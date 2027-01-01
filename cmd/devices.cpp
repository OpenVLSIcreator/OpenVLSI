#include "cmd/devices.h"

#include "flow/subprocess.h"
#include "kit/kit.h"
#include "sim/calc.h"
#include "sim/parts.h"
#include "sim/netlist.h"

#include <QCryptographicHash>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QStandardPaths>

#include <cmath>
#include <algorithm>
#include <map>
#include <optional>
#include <regex>
#include <set>
#include <stdexcept>

namespace cmd {

namespace {

QString q(const std::string& s) { return QString::fromStdString(s); }

double siValue(const std::string& text, const std::string& what) {
    char* end = nullptr;
    const double v = std::strtod(text.c_str(), &end);
    if (end == text.c_str()) throw std::invalid_argument(what + " '" + text + "' is not a number (a parameter's value must be plain to draw it)");
    std::string unit(end);
    for (auto& ch : unit) ch = (char)std::tolower((unsigned char)ch);
    static const std::map<std::string, double> scale = {{"", 1}, {"m", 1e-3}, {"u", 1e-6}, {"n", 1e-9}, {"p", 1e-12}, {"um", 1e-6}, {"nm", 1e-9}};
    const auto it = scale.find(unit);
    if (it == scale.end()) throw std::invalid_argument(what + " '" + text + "' has an unknown unit");
    return v * it->second;
}

// The process's first transistor of a kind goes by that kind, others by their own names
std::string shortName(const layout::Tech& t, const layout::DeviceSpec& d) {
    const std::string kind = d.p ? "pmos" : "nmos";
    return &layout::transistorOf(t, kind) == &d ? kind : d.name;
}

std::string python() {
    const QString own = qEnvironmentVariable("OPENVLSI_PYTHON");
    if (!own.isEmpty()) return own.toStdString();
    QString exe = QStandardPaths::findExecutable("python3");
    if (exe.isEmpty()) exe = QStandardPaths::findExecutable("python3", {"/opt/homebrew/bin", "/usr/local/bin", "/usr/bin"});
    if (exe.isEmpty()) throw std::runtime_error("no python3 found (set OPENVLSI_PYTHON): a kit's own generators are Python");
    return exe.toStdString();
}

// Runs <kit>/<script> with one argument, a JSON object: {"device", "params": as written, "si": in metres and the like, "kit": the kit whole}. It prints
// {"shapes": [{"layer", "rect": [x0, y0, x1, y1]} or {"layer", "polygon": [[x, y], ...]}], "terminals": {"D": [{"metal", "rect"}]}}, in microns.
DrawnDevice scripted(const layout::Tech& t, const layout::DeviceSpec& d, const std::function<std::string(const std::string&)>& value, const std::vector<std::string>& params, const std::string& who) {
    const kit::KitPtr k = kit::find(t.kit);
    const std::string file = k ? kit::path(*k, d.script) : "";
    if (file.empty()) throw std::runtime_error("the kit " + t.kit + " does not have " + d.script + ", which draws " + d.name);
    QJsonObject written, si;
    for (const auto& p : params) {
        const std::string v = value(p);
        if (v.empty()) continue;
        written[q(p)] = q(v);
        try { si[q(p)] = siValue(v, p); } catch (const std::invalid_argument&) {}  // not every parameter is a number
    }
    const QByteArray asked = QJsonDocument(QJsonObject{{"device", q(d.name)}, {"params", written}, {"si", si}, {"kit", k->json}}).toJson(QJsonDocument::Compact);
    acutesim::orchestration::Subprocess run(python(), {file, asked.toStdString()});
    run.setTimeout(std::chrono::seconds(60));
    run.setEnvironment({{"PYTHONDONTWRITEBYTECODE", "1"}});  // the kit's folder is watched, and is the user's
    const auto got = run.run();
    const std::string at = who + ": " + d.script + ", which draws " + d.name + ", ";
    if (got.timed_out) throw std::runtime_error(at + "took over a minute");
    if (got.exit_code != 0) {
        const QString said = q(got.stderr_output).trimmed();
        throw std::runtime_error(at + "failed: " + said.section('\n', -1).toStdString());
    }
    QJsonParseError e;
    const QJsonObject out = QJsonDocument::fromJson(QByteArray::fromStdString(got.stdout_output), &e).object();
    if (e.error != QJsonParseError::NoError) throw std::runtime_error(at + "printed something else than JSON: " + e.errorString().toStdString());

    DrawnDevice made{&d, "", {}, 0, 0, 1};
    const double unit = t.metersPerDbu * 1e6;
    const auto point = [&](const QJsonValue& v, const std::string& what) -> int64_t {
        if (!v.isDouble()) throw std::runtime_error(at + "gives a coordinate of " + what + " that is not a number");
        const double u = v.toDouble() / unit;
        const int64_t whole = std::llround(u);
        if (t.anyAngle) return whole;
        if (std::abs(u - double(whole)) > 1e-3 || whole % t.grid) throw std::runtime_error(at + "puts " + what + " at " + QString::number(v.toDouble()).toStdString() + " um, off the grid");
        return whole;
    };
    const auto box = [&](const QJsonValue& v, const std::string& what) {
        const QJsonArray a = v.toArray();
        if (a.size() != 4) throw std::runtime_error(at + "gives " + what + " a rect that is not [x0, y0, x1, y1]");
        const layout::Rect r{point(a[0], what), point(a[1], what), point(a[2], what), point(a[3], what)};
        if (r.x0 >= r.x1 || r.y0 >= r.y1) throw std::runtime_error(at + "gives " + what + " an empty rect");
        return r;
    };
    for (const auto& v : out.value("shapes").toArray()) {
        const QJsonObject s = v.toObject();
        const std::string name = s.value("layer").toString().toStdString();
        const auto key = layout::layerNamed(&t, name);
        if (!key) throw std::runtime_error(at + "draws on " + (name.empty() ? "no layer" : name + ", which the kit does not have"));
        if (s.contains("rect")) {
            made.g.shapes.push_back(layout::rectShape(*key, box(s.value("rect"), name)));
            continue;
        }
        oadb::LayoutShape one;
        one.layer = key->first, one.datatype = key->second, one.kind = "polygon";
        for (const auto& p : s.value("polygon").toArray()) {
            if (p.toArray().size() != 2) throw std::runtime_error(at + "gives " + name + " a point that is not [x, y]");
            one.points.push_back({point(p.toArray()[0], name), point(p.toArray()[1], name)});
        }
        if (one.points.size() < 3) throw std::runtime_error(at + "gives a shape on " + name + " with neither a rect nor a polygon of three points");
        if (!(one.points.front() == one.points.back())) one.points.push_back(one.points.front());
        made.g.shapes.push_back(one);
    }
    if (made.g.shapes.empty()) throw std::runtime_error(at + "drew nothing");
    const QJsonObject terminals = out.value("terminals").toObject();
    for (auto it = terminals.begin(); it != terminals.end(); ++it)
        for (const auto& v : it.value().toArray()) {
            const std::string metal = v.toObject().value("metal").toString().toStdString();
            const int m = layout::metalIndex(t, metal);
            if (m < 0) throw std::runtime_error(at + "has its terminal " + it.key().toStdString() + " on " + (metal.empty() ? "no metal" : metal + ", which is no metal of " + t.name));
            made.g.terminals[it.key().toStdString()].push_back({m, box(v.toObject().value("rect"), it.key().toStdString())});
        }
    if (made.g.terminals.empty()) throw std::runtime_error(at + "says of no terminal where it is: nothing could be wired to it");
    // what it is and what was drawn: a changed script, or rule, draws a new cell; a kit changed elsewhere does not
    QCryptographicHash hash(QCryptographicHash::Sha256);
    hash.addData(QJsonDocument(QJsonObject{{"device", q(d.name)}, {"params", written}}).toJson(QJsonDocument::Compact)), hash.addData(QByteArray::fromStdString(got.stdout_output));
    made.master = d.name + "_" + hash.result().toHex().left(10).toStdString();
    return made;
}

}  // namespace

int64_t lengthOf(const std::string& text, const std::string& what, const layout::Tech& t) {
    const double units = siValue(text, what) / t.metersPerDbu;
    const int64_t rounded = std::llround(units);
    if (std::abs(units - double(rounded)) > 1e-6 * std::max(1.0, std::abs(units)) || rounded % t.grid)
        throw std::invalid_argument(what + " " + text + " is off the " + QString::number(double(t.grid) * t.metersPerDbu * 1e9).toStdString() + " nm grid");
    return rounded;
}

std::string mosMaster(const layout::Tech& t, const layout::DeviceSpec& d, int64_t w, int64_t l, int ng) {
    return shortName(t, d) + "_w" + std::to_string(w) + "_l" + std::to_string(l) + "_ng" + std::to_string(ng);
}
std::string mirrorMaster(const layout::Tech& t, const layout::DeviceSpec& d, int64_t fingerWidth, int64_t l, const std::vector<int>& ng) {
    std::string name = "mirror_" + shortName(t, d) + "_wf" + std::to_string(fingerWidth) + "_l" + std::to_string(l) + "_ng";
    for (size_t k = 0; k < ng.size(); ++k) name += (k ? "_" : "") + std::to_string(ng[k]);
    return name;
}
std::string twoEndedMaster(const layout::Tech&, const layout::DeviceSpec& d, int64_t w, int64_t l) { return d.name + "_w" + std::to_string(w) + "_l" + std::to_string(l); }

DrawnDevice drawDevice(const layout::Tech& t, const layout::DeviceSpec& d, const std::function<std::string(const std::string&)>& value, const std::vector<std::string>& params, const std::string& who) {
    if (d.make == "script") return scripted(t, d, value, params, who);
    DrawnDevice out{&d, "", {}, lengthOf(value("w"), who + "'s w", t), lengthOf(value("l"), who + "'s l", t), 1};
    if (d.make == "transistor") {
        out.ng = value("ng").empty() ? 1 : std::atoi(value("ng").c_str());
        out.g = layout::mosCell(t, d, out.w, out.l, out.ng);
        out.master = mosMaster(t, d, out.w, out.l, out.ng);
    } else {
        out.g = d.make == "resistor" ? layout::resCell(t, d, out.w, out.l) : layout::capCell(t, d, out.w, out.l);
        out.master = twoEndedMaster(t, d, out.w, out.l);
    }
    return out;
}

std::map<std::string, std::vector<std::pair<std::string, std::string>>> SchematicDevice::terminalPins() const {
    std::map<std::string, std::vector<std::pair<std::string, std::string>>> out;
    if (!transistor()) {  // by the terminals it was drawn with (a resistor's body, the substrate under it, has none in the layout)
        for (const auto& [term, where] : drawn.g.terminals) out[term] = {{name, term}};
        return out;
    }
    const bool pair = !partners.empty() && mirror.empty();
    for (const std::string term : {"D", "G", "S"}) {
        const bool each = !partners.empty() && (term == "D" || (term == "G" && pair));  // a terminal of each one's: DA and DB, D1, D2, ...
        out[each ? term + (pair ? "A" : "1") : term].push_back({name, term});
        for (size_t k = 0; k < partners.size(); ++k) out[each ? term + (pair ? "B" : std::to_string(k + 2)) : term].push_back({partners[k].first, term});
    }
    return out;
}

std::map<std::string, std::string> SchematicDevice::terminalNets() const {
    std::map<std::string, std::string> out;
    for (const auto& [terminal, pins] : terminalPins()) {
        const auto& [who, pin] = pins.front();
        const std::map<std::string, std::string>* own = &nets;
        for (const auto& p : partners) if (p.first == who) own = &p.second;
        const auto n = own->find(pin);
        if (n == own->end()) throw std::invalid_argument(who + " has no net on " + pin);
        out[terminal] = n->second;
    }
    return out;
}

const layout::Tech& techFor(oadb::Workspace& ws, const std::string& lib, const std::string& cell, const std::string& view) {
    if (const auto tech = ws.library(lib).libraryProp("tech")) {
        const std::string name = QJsonDocument::fromJson(QByteArray::fromStdString("[" + *tech + "]")).array()[0].toString().toStdString();
        if (const layout::Tech* t = layout::findTech(name)) return *t;
        throw std::invalid_argument("library " + lib + " is attached to the process " + name + ", and no kit has it (kit_list)");
    }
    for (const auto& i : sch::instances(ws.library(lib), cell, view))
        for (const auto& name : layout::techNames())
            if (layout::deviceNamed(*layout::findTech(name), i.cell)) return *layout::findTech(name);
    for (const auto& name : layout::techNames()) return *layout::findTech(name);  // it places cells alone: none of its devices are asked about
    throw std::invalid_argument("there is no process kit (kit_list)");
}

namespace {

// One placed device as its layout has it alone; nothing when the process has no such device
std::optional<SchematicDevice> deviceOf(oadb::Workspace& ws, const layout::Tech& t, const oadb::Instance& i, const sch::Connectivity& con) {
    const layout::DeviceSpec* spec = layout::deviceNamed(t, i.cell);
    if (!spec) return std::nullopt;
    oadb::Library& master = ws.library(i.lib);
    const QJsonObject defaults = QJsonDocument::fromJson(QByteArray::fromStdString(master.cellProp(i.cell, "params").value_or("{}"))).object();
    const auto value = [&](const std::string& p) {
        const auto it = i.params.find(p);
        return it != i.params.end() ? it->second : defaults.value(q(p)).toVariant().toString().toStdString();
    };
    if (!value("m").empty() && value("m") != "1") throw std::invalid_argument(i.name + " has m=" + value("m") + ": draw it as fingers (ng), or several instances");
    std::set<std::string> params;
    for (const auto& k : defaults.keys()) params.insert(k.toStdString());
    for (const auto& [k, v] : i.params) params.insert(k);
    const auto nets = con.instanceNets.find(i.name);
    if (nets == con.instanceNets.end()) throw std::invalid_argument(i.name + " has no connections");
    return SchematicDevice{i.name, drawDevice(t, *spec, value, {params.begin(), params.end()}, i.name), nets->second};
}

QJsonArray constraintsOf(const oadb::Library& l, const std::string& cell, const std::string& view) {
    return QJsonDocument::fromJson(QByteArray::fromStdString(l.prop(cell, view, "constraints").value_or("[]"))).array();
}

// The one rule of what a constraint asks: takes the devices it names together in `out`, and says all that keeps it from being drawn, how it is drawn
// first and how it is wired after. layout_generate refuses by it, and constraint_add and schematic_check say it beforehand
struct Against {
    std::vector<std::string> shape, wiring;
    bool none() const { return shape.empty() && wiring.empty(); }
};
Against constrain(const layout::Tech& t, const QJsonObject& constraint, SchematicDevices& out) {
    using Device = SchematicDevice;
    std::vector<Device>& devices = out.devices;
    const QJsonArray names = constraint["instances"].toArray();
    Against why;
    if (constraint["type"] == "symmetry") {
        const Device* two[2] = {};
        for (int k = 0; k < 2; ++k)
            for (const Device& d : devices) if (q(d.name) == names[k].toString()) two[k] = &d;
        if (!two[0] || !two[1]) return {{"the schematic has no " + names[two[0] ? 1 : 0].toString().toStdString() + ", which a constraint makes symmetric (constraint_delete)"}, {}};
        if (two[0]->drawn.spec != two[1]->drawn.spec || two[0]->drawn.master != two[1]->drawn.master)
            return {{two[0]->name + " and " + two[1]->name + " are symmetric but differ in kind or size"}, {}};
        out.symmetric.push_back({two[0]->name, two[1]->name});
        return why;
    }
    const bool mirror = constraint["type"] == "current_mirror";
    const std::string what = mirror ? "a current mirror" : "a matched pair";
    std::vector<Device> all;
    std::string together;
    for (const auto& n : names) {
        const auto at = std::find_if(devices.begin(), devices.end(), [&](const Device& d) { return q(d.name) == n.toString(); });
        if (at == devices.end()) return {{"the schematic has no " + n.toString().toStdString() + ", which a constraint makes part of " + what + " (constraint_delete)"}, {}};
        all.push_back(*at);
        together += (together.empty() ? "" : n == names.last() ? " and " : ", ") + at->name;
    }
    Device& one = all.front();
    for (const Device& d : all) {
        const DrawnDevice &x = d.drawn, &y = one.drawn;
        if (!d.transistor()) return {{d.name + " is a " + x.spec->name + ": " + what + " is of transistors"}, {}};
        const bool alike = x.spec == y.spec && x.l == y.l && (mirror ? x.w / x.ng == y.w / y.ng && x.w % x.ng == 0 : x.w == y.w && x.ng == y.ng);
        if (!alike && why.shape.empty()) why.shape.push_back(together + " are " + what + " but differ in " + (mirror ? "length or finger width" : "size"));
        for (const char* shared : {"S", "B", "G"})
            if (const std::string to = together + " are " + what + " but do not share their " + (*shared == 'S' ? "source" : *shared == 'B' ? "body" : "gate");
                (mirror || *shared != 'G') && one.nets[shared] != d.nets.at(shared) && std::find(why.wiring.begin(), why.wiring.end(), to) == why.wiring.end())
                why.wiring.push_back(to);
        if (mirror) one.mirror.push_back(x.ng);
        if (&d != &one) one.partners.push_back({d.name, d.nets});
    }
    if (!why.shape.empty()) return why;
    DrawnDevice& o = one.drawn;
    try {
        o.g = mirror ? layout::mosMirrorCell(t, *o.spec, o.w / o.ng, o.l, one.mirror) : layout::mosPairCell(t, *o.spec, o.w, o.l, o.ng, one.rows = constraint["rows"].toInt(1));
    } catch (const std::exception& e) {
        why.shape.push_back(e.what());
    }
    if (!why.none()) return why;
    o.master = mirror ? mirrorMaster(t, *o.spec, o.w / o.ng, o.l, one.mirror) : (one.rows == 2 ? "quad_" : "pair_") + mosMaster(t, *o.spec, o.w, o.l, o.ng);
    for (auto& d : devices) if (d.name == one.name) d = one;
    devices.erase(std::remove_if(devices.begin(), devices.end(), [&](const Device& d) { return std::any_of(one.partners.begin(), one.partners.end(), [&](const auto& p) { return p.first == d.name; }); }), devices.end());
    return why;
}

using Sizes = std::map<std::string, std::map<std::string, std::string>>;  // by instance, by parameter

// The nearest sizes at which a pair or a mirror can be drawn, by trying: the same widths in other fingers first; for a pair, else the least width that four
// fingers take. {} when there are none (devices that differ, a kit without the rules)
Sizes nearest(const QJsonObject& constraint, const std::vector<SchematicDevice>& all, const layout::Tech& t, const std::function<bool(const Sizes&)>& drawable) {
    const bool mirror = constraint["type"] == "current_mirror";
    Sizes best;
    int64_t cost = INT64_MAX;
    const auto offer = [&](const std::vector<int64_t>& fingers) {
        Sizes s;
        int64_t far = 0;
        for (size_t k = 0; k < all.size(); ++k) {
            far += std::abs(fingers[k] - all[k].drawn.ng);
            if (fingers[k] != all[k].drawn.ng) s[all[k].name]["ng"] = std::to_string(fingers[k]);
        }
        if (far < cost && !s.empty() && drawable(s)) best = s, cost = far;
    };
    constexpr int kMost = 64;  // ponytail: up to 64 fingers of the first are tried; more is another way of drawing it
    for (int n = 2; n <= kMost; n += 2) {
        if (!mirror) {
            offer(std::vector<int64_t>(all.size(), n));
            continue;
        }
        const int64_t w = all[0].drawn.w;
        if (w % n) continue;
        std::vector<int64_t> fingers;
        for (const auto& d : all) if (d.drawn.w % (w / n) == 0) fingers.push_back(d.drawn.w / (w / n));
        if (fingers.size() == all.size()) offer(fingers);
    }
    if (!best.empty() || mirror) return best;
    if (std::any_of(all.begin(), all.end(), [&](const auto& d) { return d.drawn.w != all[0].drawn.w; })) return {};  // which of the two sizes is meant, only their owner knows
    const auto wider = [&](int64_t w) {
        Sizes s;
        for (const auto& d : all) s[d.name] = {{"w", QString::number(double(w) * t.metersPerDbu * 1e6, 'g', 9).toStdString() + "u"}, {"ng", "4"}};
        return s;
    };
    int64_t low = all[0].drawn.w / (4 * t.grid), high = std::max<int64_t>(low, 1);  // in grid steps of a finger
    for (int k = 0; k < 12 && !drawable(wider(high * 4 * t.grid)); ++k) low = high, high *= 2;
    if (!drawable(wider(high * 4 * t.grid))) return {};
    while (high - low > 1) (drawable(wider((low + high) / 2 * 4 * t.grid)) ? high : low) = (low + high) / 2;
    return wider(high * 4 * t.grid);
}

}  // namespace

SchematicDevices schematicDevices(oadb::Workspace& ws, const layout::Tech& t, const std::string& library, const std::string& cell, const std::string& view, const sch::Connectivity& con) {
    oadb::Library& l = ws.library(library);
    SchematicDevices out;
    for (const auto& i : sch::instances(l, cell, view)) {
        if (const auto d = deviceOf(ws, t, i, con)) {
            out.devices.push_back(*d);
            continue;
        }
        if (sim::benchPart(i.cell)) continue;  // the testbench's: no mask
        if (!con.instanceNets.count(i.name)) throw std::invalid_argument(i.name + " has no connections");
        out.others.push_back(i);
    }
    // A matched pair's transistors are one cell, and a mirror's, where the first of them was
    for (const auto& v : constraintsOf(l, cell, view))
        if (const Against why = constrain(t, v.toObject(), out); !why.none()) throw std::invalid_argument(why.shape.empty() ? why.wiring.front() : why.shape.front());
    return out;
}

std::vector<ConstraintState> constraintStates(oadb::Workspace& ws, const std::string& library, const std::string& cell, const std::string& view) {
    oadb::Library& l = ws.library(library);
    std::vector<ConstraintState> out;
    const QJsonArray constraints = constraintsOf(l, cell, view);
    if (constraints.isEmpty()) return out;
    const sch::Connectivity con = sch::extract(ws, library, cell, view);
    std::vector<oadb::Instance> placed;
    for (const auto& i : sch::instances(l, cell, view)) placed.push_back(i);
    for (const auto& v : constraints) {
        const QJsonObject constraint = v.toObject();
        ConstraintState state;
        try {
            const layout::Tech& t = techFor(ws, library, cell, view);
            SchematicDevices alone;
            const auto drawn = [&](const Sizes& other) {  // the named devices, with other sizes
                SchematicDevices some;
                for (oadb::Instance i : placed) {
                    if (!constraint["instances"].toArray().contains(q(i.name))) continue;
                    if (const auto o = other.find(i.name); o != other.end()) for (const auto& [k, value] : o->second) i.params[k] = value;
                    if (const auto d = deviceOf(ws, t, i, con)) some.devices.push_back(*d);
                }
                return some;
            };
            // A device that cannot be drawn alone is in the way first
            std::string single;
            try {
                alone = drawn({});
            } catch (const std::exception& e) { single = e.what(); }
            SchematicDevices taken = alone;
            const Against why = single.empty() ? constrain(t, constraint, taken) : Against{{single}, {}};
            for (const auto* of : {&why.shape, &why.wiring}) for (const auto& w : *of) state.problem += (state.problem.empty() ? "" : "; ") + w;
            if (!why.shape.empty() && single.empty() && constraint["type"] != "symmetry" && alone.devices.size() == size_t(constraint["instances"].toArray().size()))
                state.fix = nearest(constraint, alone.devices, t, [&](const Sizes& s) {
                    try {
                        SchematicDevices some = drawn(s);
                        return constrain(t, constraint, some).shape.empty();
                    } catch (const std::exception&) {
                        return false;
                    }
                });
        } catch (const std::exception& e) {
            state.problem = e.what();
        }
        std::map<std::string, std::string> same;  // "ng=4" -> on whom
        for (const auto& [who, params] : state.fix) {
            std::string sets;
            for (const auto& [k, value] : params) sets = k + "=" + value + (sets.empty() ? "" : " ") + sets;
            same[sets] += (same[sets].empty() ? "" : " and ") + who;
        }
        for (const auto& [sets, who] : same) state.offer += (state.offer.empty() ? "" : ", ") + sets + " on " + who;
        out.push_back(state);
    }
    return out;
}

oadb::Instance cdlDevice(oadb::Workspace& ws, const layout::Tech& t, const std::vector<std::string>& words, const std::string& who) {
    const auto lower = [](const std::string& s) { return q(s).toLower().toStdString(); };
    oadb::Instance i;
    i.name = words.at(0), i.cell = words.at(5), i.view = "symbol";
    const layout::DeviceSpec* spec = nullptr;
    layout::LvsForm form;
    for (const auto& d : t.devices)
        if (const auto f = layout::lvsForm(d); !d.lvs.empty() && lower(f.type) == lower(i.cell)) { spec = &d, form = f; break; }
    if (spec) i.cell = spec->name;
    for (const auto& name : ws.libraries())
        if (const auto cells = ws.library(name).cells(); i.lib.empty() && std::binary_search(cells.begin(), cells.end(), i.cell) && ws.library(name).cellProp(i.cell, "spice")) i.lib = name;
    if (i.lib.empty()) throw std::runtime_error(who + ": no library of this workspace has " + i.cell + " with its models (pdk_install, kit_install)");
    for (size_t k = 6; k < words.size(); ++k) {
        const size_t eq = words[k].find('=');
        if (eq == std::string::npos) continue;
        const std::string name = lower(words[k].substr(0, eq)), value = sim::fromSpice(words[k].substr(eq + 1));
        i.params[name] = value;
        for (const auto& [theirs, param] : form.params)  // a deck given plain microns
            if (lower(theirs) == name) {
                i.params.erase(name);
                i.params[param.ours] = param.microns ? QString::number(siValue(value, who + "'s " + name), 'g', 9).toStdString() + "u" : value;
            }
    }
    return i;
}

std::string cdlSimulated(oadb::Workspace& ws, const layout::Tech& t, const std::vector<std::string>& keeps, const std::vector<std::string>& words, const std::vector<std::string>& nets, const std::string& who,
                         std::pair<std::string, std::string>* used) {
    oadb::Instance i = cdlDevice(ws, t, words, who);
    i.name = "X" + words[0];
    if (used) *used = {i.lib, i.cell};
    std::string kept;
    for (const auto& k : keeps)
        if (const auto at = i.params.find(k); at != i.params.end()) kept += (kept.empty() ? "" : " ") + k + "=" + at->second;
    return withParams(sim::primitiveLine(ws, i, {{"D", nets.at(0)}, {"G", nets.at(1)}, {"S", nets.at(2)}, {"B", nets.at(3)}}), kept);
}

std::string withParams(std::string line, const std::string& params) {
    static const std::regex given(R"((\w+)=\S+)");
    for (std::sregex_iterator m(params.begin(), params.end(), given), last; m != last; ++m)
        line = std::regex_replace(line, std::regex(" " + (*m)[1].str() + R"(=(\{[^}]*\}|\S+))"), "");
    return line + (params.empty() ? "" : " ") + params;
}

}  // namespace cmd
