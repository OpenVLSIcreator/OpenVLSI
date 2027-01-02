// Looking into a run: its cells, nets and pins (flow_inspect), its modules, heat maps, slacks and clock trees. An OpenROAD script writes a stage's facts once
// (flow/run_facts.h) into <run>/facts/<stage>, with OpenSTA's paths and power beside them; they are made again when the stage's database is newer.
#include "cmd/registry.h"
#include "flow/host.h"
#include "cmd/run_record.h"
#include "flow/crosstalk.h"
#include "flow/rtl_flow.h"
#include "flow/rudy.h"
#include "flow/run_facts.h"
#include "flow/subprocess.h"
#include "oadb/oadb.h"

#include <QFile>
#include <QRegularExpression>

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <regex>
#include <set>

namespace cmd {

namespace {

namespace fs = std::filesystem;
using namespace acutesim::compute::orchestration;

std::string s(const QJsonObject& a, const char* key) { return a[key].toString().toStdString(); }
QString q(const std::string& text) { return QString::fromStdString(text); }
QJsonValue finite(double v) { return std::isfinite(v) ? QJsonValue(v) : QJsonValue(QJsonValue::Null); }
QJsonValue known(double v) { return v >= 0 ? QJsonValue(v) : QJsonValue(QJsonValue::Null); }

constexpr struct { const char* name; const char* file; } kStages[] = {{"synth", "1_synth"}, {"floorplan", "2_floorplan"}, {"place", "3_place"}, {"cts", "4_cts"}, {"route", "5_route"}, {"finish", "6_final"}};

struct Looked {
    QString run, stage;
    fs::path dir, facts;  // the run's, and the facts'
    const flow::Platform* pdk = nullptr;
    bool made = false;    // by this call
    flow::Facts f;
};

QByteArray slurp(const fs::path& file) {
    QFile f(q(file.string()));
    if (!f.open(QIODevice::ReadOnly)) throw std::runtime_error("cannot read " + file.string());
    return f.readAll();
}

QJsonDocument json(QByteArray text, const fs::path& file) {
    QJsonParseError e;
    const QJsonDocument d = QJsonDocument::fromJson(text, &e);
    if (e.error != QJsonParseError::NoError) throw std::runtime_error(file.string() + ": " + e.errorString().toStdString());
    return d;
}

// The stage's facts: the run's last stage that has a database when none is named
Looked look(Context& c, const QJsonObject& a) {
    static const QRegularExpression name("^[A-Za-z0-9_]+/run\\.[0-9]+$");
    if (!name.match(a["run"].toString()).hasMatch()) throw std::invalid_argument("an implementation run is named <design>/run.N");
    Looked l;
    l.run = a["run"].toString();
    l.dir = fs::absolute(fs::path(c.workspace.file()).parent_path()) / "implementation" / s(a, "run");
    if (!fs::is_directory(l.dir)) throw std::invalid_argument("no implementation run " + s(a, "run"));
    const QJsonObject rec = json(slurp(l.dir / "run.json"), l.dir / "run.json").object();
    l.pdk = flow::findPlatform(s(rec, "platform"));
    if (!l.pdk) throw std::runtime_error("the run's platform is not known");
    const fs::path results = l.dir / "results" / s(rec, "platform") / s(rec, "design") / "base";
    std::string file;
    const QString wanted = a["stage"].toString();
    for (const auto& stage : kStages)
        if (wanted.isEmpty() ? fs::exists(results / (std::string(stage.file) + ".odb")) : wanted == stage.name) l.stage = stage.name, file = stage.file;
    if (file.empty()) throw std::invalid_argument(wanted.isEmpty() ? "this run has no database yet (synthesis is not done)" : "a stage is synth, floorplan, place, cts, route or finish");
    const fs::path db = results / (file + ".odb"), sdc = results / (file + ".sdc");
    if (!fs::exists(db)) throw std::runtime_error("this run has no " + s(a, "stage") + " stage's database (" + db.string() + ")");
    if (rec["state"] == "running" && rec["stage"] == l.stage) throw std::runtime_error("the " + l.stage.toStdString() + " stage is still running");
    l.facts = l.dir / "facts" / ("v" + std::to_string(flow::kFactsVersion) + "-" + l.stage.toStdString());
    const fs::path tsv = l.facts / "facts.tsv";
    std::error_code ec;
    if (!fs::exists(tsv) || fs::last_write_time(tsv, ec) < fs::last_write_time(db)) {
        const RtlFlowTools tools = RtlFlowTools::detect();
        if (tools.openroad.empty() || tools.flowDir.empty()) throw std::runtime_error("OpenROAD and the platform are needed: " + tools.missing());
        const fs::path tmp = l.facts.string() + ".tmp";
        fs::remove_all(tmp);
        fs::create_directories(tmp);
        std::ofstream t(tmp / "facts.tcl");
        for (const auto& lib : l.pdk->liberty) t << "read_liberty " << flow::platformFile(*l.pdk, tools.flowDir, lib) << "\n";
        for (const auto& lib : flow::macrosOf(*l.pdk, results.string()).liberty) t << "read_liberty " << lib << "\n";
        t << "read_db {" << db.string() << "}\n";
        if (fs::exists(sdc)) t << "read_sdc {" << sdc.string() << "}\n";
        t << "source " << flow::platformFile(*l.pdk, tools.flowDir, l.pdk->setRC) << "\n";
        const fs::path spef = results / "6_final.spef";
        if (l.stage == "finish" && fs::exists(spef)) t << "read_spef {" << spef.string() << "}\n";
        else if (l.stage == "place" || l.stage == "cts" || l.stage == "route") t << "estimate_parasitics -placement\n";
        t << flow::factsScript();
        t.close();
        acutesim::orchestration::Subprocess p(tools.openroad, {"-no_init", "-no_splash", "-exit", (tmp / "facts.tcl").string()});
        p.setTimeout(std::chrono::hours(1));
        p.setWorkingDirectory(tmp.string());
        const auto r = p.run();
        const std::string said = r.stdout_output + r.stderr_output;
        std::ofstream(tmp / "facts.log") << said;
        if (r.exit_code != 0 || !fs::exists(tmp / "hold.json")) {
            const auto at = said.find("[ERROR");
            throw std::runtime_error("OpenROAD does not read the " + l.stage.toStdString() + " stage: " + (at == std::string::npos ? said.substr(said.size() > 300 ? said.size() - 300 : 0) : said.substr(at, said.find('\n', at) - at)));
        }
        fs::remove_all(l.facts);
        host::replaceFile(tmp, l.facts);
        l.made = true;
    }
    l.f = flow::readFacts((l.facts / "facts.tsv").string(), l.pdk->nsPerTimeUnit);
    // report_power's names keep their escapes, which JSON does not have
    const QJsonArray power = json(slurp(l.facts / "power.json").replace("\\", ""), l.facts / "power.json").array();
    std::map<std::string, size_t> instance;
    for (size_t k = 0; k < l.f.instances.size(); ++k) instance[l.f.instances[k].name] = k;
    for (const auto& v : power) {
        const QJsonObject o = v.toObject();
        if (const auto at = instance.find(s(o, "name")); at != instance.end()) {
            flow::FactInst& i = l.f.instances[at->second];
            i.internal = o["internal"].toDouble(), i.switching = o["switching"].toDouble(), i.leakage = o["leakage"].toDouble(), i.power = o["total"].toDouble();
        }
    }
    if (const fs::path spef = results / "6_final.spef"; l.stage == "finish" && fs::exists(spef)) {
        std::map<std::string, size_t> net;
        for (size_t k = 0; k < l.f.nets.size(); ++k) net[l.f.nets[k].name] = k;
        for (const auto& n : flow::readSpef(spef.string()).nets) {
            std::string name = n.name;
            name.erase(std::remove(name.begin(), name.end(), '\\'), name.end());
            if (const auto at = net.find(name); at != net.end()) l.f.nets[at->second].wireCapacitance = n.total(), l.f.nets[at->second].resistance = n.resistance;
        }
    }
    return l;
}

QJsonObject head(const Looked& l) { return {{"run", l.run}, {"stage", l.stage}}; }

QJsonArray boxed(const flow::Box& b) { return {b.x0, b.y0, b.x1, b.y1}; }

// The least slack over some pins, ns; infinity: none of them is constrained
std::pair<double, double> slacksOf(const flow::Facts& f, const std::vector<int>& pins) {
    double setup = std::numeric_limits<double>::infinity(), hold = setup;
    for (int p : pins)
        if (f.pins[(size_t)p].timed) setup = std::min(setup, f.pins[(size_t)p].slackSetup), hold = std::min(hold, f.pins[(size_t)p].slackHold);
    return {setup, hold};
}

bool drives(const flow::FactPin& p) { return p.inst < 0 ? p.direction == "INPUT" : p.direction == "OUTPUT"; }

QJsonObject pinObject(const flow::Facts& f, int k) {
    const flow::FactPin& p = f.pins[(size_t)k];
    const auto [setup, hold] = slacksOf(f, {k});
    QJsonObject o{{"kind", p.inst < 0 ? "port" : "pin"}, {"name", q(f.pinName(k))}, {"direction", q(p.direction.substr(0))}, {"x_um", p.x}, {"y_um", p.y},
                  {"net", p.net < 0 ? QJsonValue(QJsonValue::Null) : QJsonValue(q(f.nets[(size_t)p.net].name))}, {"slack_setup_ns", finite(setup)}, {"slack_hold_ns", finite(hold)}};
    if (p.timed && p.inst >= 0) o["arrival_rise_ns"] = finite(p.riseMax), o["arrival_fall_ns"] = finite(p.fallMax);
    if (p.inst >= 0) {
        o["instance"] = q(f.instances[(size_t)p.inst].name), o["cell"] = q(f.instances[(size_t)p.inst].cell), o["pin"] = q(p.name);
        if (p.direction == "INPUT") o["load_pf"] = p.load;
    }
    return o;
}

QJsonObject instanceObject(const flow::Facts& f, int k) {
    const flow::FactInst& i = f.instances[(size_t)k];
    const auto [setup, hold] = slacksOf(f, i.pins);
    QJsonArray pins;
    for (int p : i.pins) pins.append(pinObject(f, p));
    return {{"kind", "instance"}, {"name", q(i.name)}, {"cell", q(i.cell)}, {"module", q(flow::moduleOf(i.name))}, {"role", q(i.signalPins ? i.role : "physical only")},
            {"orient", q(i.orient)}, {"box_um", boxed(i.box)}, {"area_um2", (i.box.x1 - i.box.x0) * (i.box.y1 - i.box.y0)}, {"power_w", known(i.power)},
            {"power_internal_w", known(i.internal)}, {"power_switching_w", known(i.switching)}, {"power_leakage_w", known(i.leakage)},
            {"slack_setup_ns", finite(setup)}, {"slack_hold_ns", finite(hold)}, {"pins", pins}};
}

QJsonObject netObject(const flow::Facts& f, int k) {
    const flow::FactNet& n = f.nets[(size_t)k];
    const auto [setup, hold] = slacksOf(f, n.pins);
    QJsonArray drivers, loads, wires;
    double pins = 0;
    for (int p : n.pins) {
        (drives(f.pins[(size_t)p]) ? drivers : loads).append(q(f.pinName(p)));
        pins += f.pins[(size_t)p].load;
    }
    std::map<std::string, double> length;
    double total = 0;
    for (int w : n.wires) {
        const flow::FactWire& s = f.wires[(size_t)w];
        const double d = std::fabs(s.x1 - s.x0) + std::fabs(s.y1 - s.y0);
        length[s.layer] += d, total += d;
        wires.append(QJsonArray{q(s.layer), s.x0, s.y0, s.x1, s.y1});
    }
    QJsonObject by;
    for (const auto& [layer, um] : length) by[q(layer)] = um;
    return {{"kind", "net"}, {"name", q(n.name)}, {"type", q(n.type)}, {"drivers", drivers}, {"loads", loads}, {"fanout", loads.size()}, {"length_um", total}, {"length_by_layer_um", by},
            {"wire_capacitance_pf", known(n.wireCapacitance)}, {"pin_capacitance_pf", pins}, {"capacitance_pf", known(n.wireCapacitance < 0 ? -1 : n.wireCapacitance + pins)}, {"resistance_ohm", known(n.resistance)},
            {"slack_setup_ns", finite(setup)}, {"slack_hold_ns", finite(hold)}, {"wires", wires}};
}

double wireDistance(const flow::FactWire& w, double x, double y) {
    const double cx = std::clamp(x, std::min(w.x0, w.x1), std::max(w.x0, w.x1)), cy = std::clamp(y, std::min(w.y0, w.y1), std::max(w.y0, w.y1));
    return std::hypot(x - cx, y - cy);
}

// What is at a point: a pin close by, else a wire close by, else the cell (fill and taps are passed through)
std::pair<QString, int> pick(const flow::Facts& f, double x, double y, const QString& kind, double within) {
    const auto wants = [&](const char* k) { return kind.isEmpty() || kind == k; };
    if (wants("pin") || wants("port")) {
        int best = -1;
        double nearest = within;
        for (int k = 0; k < (int)f.pins.size(); ++k) {
            const flow::FactPin& p = f.pins[(size_t)k];
            if (!wants(p.inst < 0 ? "port" : "pin")) continue;
            if (const double d = std::hypot(p.x - x, p.y - y); d <= nearest) nearest = d, best = k;
        }
        if (best >= 0) return {f.pins[(size_t)best].inst < 0 ? "port" : "pin", best};
    }
    if (wants("net")) {
        int best = -1;
        double nearest = within;
        for (const auto& w : f.wires)
            if (const double d = wireDistance(w, x, y); d <= nearest) nearest = d, best = w.net;
        if (best >= 0) return {"net", best};
    }
    if (wants("instance"))
        for (int k = 0; k < (int)f.instances.size(); ++k)
            if (const auto& i = f.instances[(size_t)k]; i.signalPins > 0 && x >= i.box.x0 && x <= i.box.x1 && y >= i.box.y0 && y <= i.box.y1) return {"instance", k};
    return {"", -1};
}

QJsonObject objectOf(const flow::Facts& f, const QString& kind, int k) {
    return kind == "instance" ? instanceObject(f, k) : kind == "net" ? netObject(f, k) : pinObject(f, k);
}

QJsonObject inspect(Context& c, const QJsonObject& a) {
    const QString kind = a["kind"].toString(), name = a["name"].toString();
    const QJsonArray at = a["at_um"].toArray();
    if (name.isEmpty() == at.isEmpty()) throw std::invalid_argument("name what to inspect, or give a point (at_um)");
    if (!at.isEmpty() && (at.size() != 2 || !at[0].isDouble() || !at[1].isDouble())) throw std::invalid_argument("at_um is an x and a y");
    const double within = a.contains("within_um") ? a["within_um"].toDouble() : 0.2;
    if (within < 0) throw std::invalid_argument("within_um is 0 or more");
    const Looked l = look(c, a);
    QJsonObject out = head(l);
    if (!at.isEmpty()) {
        const auto [found, k] = pick(l.f, at[0].toDouble(), at[1].toDouble(), kind, within);
        out["total"] = k < 0 ? 0 : 1;
        out["object"] = k < 0 ? QJsonValue(QJsonValue::Null) : QJsonValue(objectOf(l.f, found, k));
        return out;
    }
    const std::string pattern = name.toStdString();
    const int most = a.contains("most") ? a["most"].toInt() : 100;
    std::vector<std::pair<QString, int>> found, exact;
    int total = 0;
    QJsonArray matches;
    const auto take = [&](const char* k, int index, const std::string& n) {
        if (!flow::nameMatches(pattern, n)) return;
        ++total;
        if (found.size() < 2) found.push_back({k, index});
        if (n == pattern) exact.push_back({k, index});
        if (matches.size() < most) matches.append(QJsonObject{{"kind", k}, {"name", q(n)}});
    };
    if (kind.isEmpty() || kind == "instance")
        for (int k = 0; k < (int)l.f.instances.size(); ++k) take("instance", k, l.f.instances[(size_t)k].name);
    if (kind.isEmpty() || kind == "net")
        for (int k = 0; k < (int)l.f.nets.size(); ++k) take("net", k, l.f.nets[(size_t)k].name);
    for (int k = 0; k < (int)l.f.pins.size(); ++k) {
        const char* its = l.f.pins[(size_t)k].inst < 0 ? "port" : "pin";
        // a pin's name has a '/' after its cell's: without a kind, only a pattern with one looks among them
        if (kind == its || (kind.isEmpty() && (l.f.pins[(size_t)k].inst < 0 || pattern.find('/') != std::string::npos))) take(its, k, l.f.pinName(k));
    }
    out["total"] = total, out["matches"] = matches;
    // one alone, or one of just that name: a port and its net share theirs, and the net says more
    const auto one = total == 1 ? found : exact;
    out["object"] = one.empty() ? QJsonValue(QJsonValue::Null) : QJsonValue(objectOf(l.f, one[0].first, one[0].second));
    return out;
}

QJsonObject modules(Context& c, const QJsonObject& a) {
    const Looked l = look(c, a);
    struct Sum { int cells = 0, here = 0; double area = 0, power = 0; };
    std::map<std::string, Sum> by;
    Sum physical;
    by[""];
    for (const auto& i : l.f.instances) {
        const double area = (i.box.x1 - i.box.x0) * (i.box.y1 - i.box.y0);
        if (i.signalPins == 0) {
            ++physical.cells, physical.area += area;
            continue;
        }
        std::string m = flow::moduleOf(i.name);
        ++by[m].here;
        for (;;) {
            Sum& u = by[m];
            ++u.cells, u.area += area, u.power += std::max(0.0, i.power);
            if (m.empty()) break;
            const size_t up = m.rfind('/');
            m.resize(up == std::string::npos ? 0 : up);
        }
    }
    QJsonArray out;
    for (const auto& [path, u] : by)
        out.append(QJsonObject{{"module", q(path)}, {"depth", path.empty() ? 0 : 1 + (int)std::count(path.begin(), path.end(), '/')}, {"cells", u.cells}, {"cells_here", u.here}, {"area_um2", u.area}, {"power_w", u.power}});
    QJsonObject o = head(l);
    o["modules"] = out;
    o["physical_only"] = QJsonObject{{"cells", physical.cells}, {"area_um2", physical.area}};
    if (a.contains("module")) {
        const std::string wanted = s(a, "module");
        if (!by.count(wanted)) throw std::invalid_argument("no module '" + wanted + "' in this run");
        QJsonArray cells;
        for (const auto& i : l.f.instances) {
            const std::string m = flow::moduleOf(i.name);
            if (i.signalPins > 0 && (wanted.empty() || m == wanted || m.rfind(wanted + "/", 0) == 0)) cells.append(QJsonObject{{"name", q(i.name)}, {"box_um", boxed(i.box)}});
        }
        o["cells"] = cells;
    }
    return o;
}

QJsonObject heat(Context& c, const QJsonObject& a) {
    const Looked l = look(c, a);
    const std::string kind = s(a, "kind"), layer = s(a, "layer"), direction = s(a, "direction");
    const double tile = a["tile_um"].toDouble();
    if (kind == "rudy") {
        if (!layer.empty()) throw std::invalid_argument("RUDY is pre-route and cannot filter by a single layer; choose direction horizontal or vertical instead");
        if (!direction.empty() && direction != "horizontal" && direction != "vertical") throw std::invalid_argument("a direction is horizontal or vertical");
        if (tile < 0) throw std::invalid_argument("a tile is wider than 0 um");
        const double w = l.f.die.x1 - l.f.die.x0, h = l.f.die.y1 - l.f.die.y0;
        if (!(w > 0 && h > 0)) throw std::invalid_argument("this stage has no die yet");
        flow::RudyOptions opts;
        if (tile > 0) {
            if (w / tile > 2000 || h / tile > 2000) throw std::invalid_argument("tiles that small make over 2000 a side");
            opts.nx = std::max(1, (int)std::ceil(w / tile));
            opts.ny = std::max(1, (int)std::ceil(h / tile));
        } else if (l.f.gridX.size() > 1 && l.f.gridY.size() > 1) {
            opts.nx = std::clamp((int)l.f.gridX.size() - 1, 1, 2000);
            opts.ny = std::clamp((int)l.f.gridY.size() - 1, 1, 2000);
        }
        std::vector<std::string> layerNames;
        for (const auto& ly : l.f.layers) layerNames.push_back(ly.name);
        const flow::RudyResult r = flow::computeRudyFromFacts(l.f, opts);
        QJsonObject o = r.toJson(l.run.toStdString(), l.stage.toStdString(), layerNames);
        if (!direction.empty()) {
            const flow::HeatMap m = r.toHeatMap(direction);
            QJsonArray values;
            for (double v : m.values) values.append(v);
            const auto [low, high] = std::minmax_element(m.values.begin(), m.values.end());
            o["values"] = values, o["min"] = *low, o["max"] = *high, o["unit"] = q(m.unit), o["direction"] = q(direction);
        }
        return o;
    }
    const flow::HeatMap m = flow::heatMap(l.f, kind, layer, direction, tile);
    QJsonArray xs, ys, values, layers;
    for (double v : m.xs) xs.append(v);
    for (double v : m.ys) ys.append(v);
    for (double v : m.values) values.append(v);
    for (const auto& ly : l.f.layers) layers.append(q(ly.name));
    const auto [low, high] = std::minmax_element(m.values.begin(), m.values.end());
    QJsonObject o = head(l);
    o["kind"] = a["kind"], o["unit"] = q(m.unit), o["x_um"] = xs, o["y_um"] = ys, o["values"] = values, o["min"] = *low, o["max"] = *high, o["layers"] = layers;
    return o;
}

// The bins of a histogram: round edges, zero one of them, so that what fails and what meets are never in one bin
std::vector<double> edges(double low, double high, int bins) {
    double step = std::max(high - low, 1e-6) / bins;
    const double ten = std::pow(10.0, std::floor(std::log10(step)));
    for (double m : {1.0, 2.0, 5.0, 10.0})
        if (m * ten >= step) {
            step = m * ten;
            break;
        }
    std::vector<double> at;
    for (long k = (long)std::floor(low / step); at.empty() || at.back() <= high; ++k) at.push_back(k * step);
    if (at.size() < 2) at.push_back(at.back() + step);
    return at;
}

QJsonObject slacks(Context& c, const QJsonObject& a) {
    const std::string check = a.contains("check") ? s(a, "check") : "setup";
    if (check != "setup" && check != "hold") throw std::invalid_argument("check is setup or hold");
    const int bins = a.contains("bins") ? a["bins"].toInt() : 20, most = a.contains("most") ? a["most"].toInt() : 200;
    if (bins < 1 || bins > 200) throw std::invalid_argument("bins is 1 to 200");
    const Looked l = look(c, a);
    const fs::path file = l.facts / (check + ".json");
    const QJsonArray checks = json(slurp(file), file).object()["checks"].toArray();
    std::vector<QJsonObject> paths;
    std::set<QString> groups, clocks, ends;
    for (int k = 0; k < checks.size(); ++k) {
        QJsonObject p = shownPath(checks[k].toObject());
        p["index"] = k;
        groups.insert(p["group"].toString()), clocks.insert(p["clock"].toString());
        if (a.contains("group") && p["group"] != a["group"]) continue;
        if (a.contains("clock") && p["clock"] != a["clock"]) continue;
        ends.insert(p["endpoint"].toString());
        paths.push_back(p);
    }
    if (a.contains("group") && !groups.count(a["group"].toString())) throw std::invalid_argument("no path group '" + s(a, "group") + "'");
    if (a.contains("clock") && !clocks.count(a["clock"].toString())) throw std::invalid_argument("no path is captured by a clock '" + s(a, "clock") + "'");
    std::stable_sort(paths.begin(), paths.end(), [](const QJsonObject& x, const QJsonObject& y) { return x["slack_ns"].toDouble() < y["slack_ns"].toDouble(); });
    QJsonObject o = head(l);
    o["check"] = q(check), o["endpoints"] = (int)ends.size();
    QJsonArray g, k, histogram, listed;
    for (const auto& x : groups) g.append(x);
    for (const auto& x : clocks) k.append(x);
    o["groups"] = g, o["clocks"] = k;
    o["worst_slack_ns"] = paths.empty() ? QJsonValue(QJsonValue::Null) : paths.front()["slack_ns"];
    if (!paths.empty()) {
        const std::vector<double> at = edges(paths.front()["slack_ns"].toDouble(), paths.back()["slack_ns"].toDouble(), bins);
        for (size_t b = 0; b + 1 < at.size(); ++b)
            histogram.append(QJsonObject{{"from_ns", at[b]}, {"to_ns", at[b + 1]},
                                         {"count", (int)std::count_if(paths.begin(), paths.end(), [&](const QJsonObject& p) { const double v = p["slack_ns"].toDouble(); return v >= at[b] && v < at[b + 1]; })}});
    }
    const double from = a.contains("from_ns") ? a["from_ns"].toDouble() : -std::numeric_limits<double>::infinity(), to = a.contains("to_ns") ? a["to_ns"].toDouble() : std::numeric_limits<double>::infinity();
    int in = 0;
    for (const auto& p : paths)
        if (const double v = p["slack_ns"].toDouble(); v >= from && v < to)
            if (++in <= most) listed.append(p);
    o["bins"] = histogram, o["in_range"] = in, o["paths"] = listed;
    return o;
}

QJsonObject clocks(Context& c, const QJsonObject& a) {
    const Looked l = look(c, a);
    std::vector<std::string> gates;
    for (const std::string& gate : {l.pdk->clockGate, l.pdk->scanClockGate})
        if (!gate.empty()) gates.push_back(gate.substr(0, gate.find(' ')));
    const auto trees = flow::clockTrees(l.f, gates);
    if (l.stage != "cts" && l.stage != "route" && l.stage != "finish") throw std::invalid_argument("the clock tree is built by the cts stage: this is " + l.stage.toStdString());
    QJsonArray out;
    for (const auto& t : trees) {
        if (a.contains("clock") && q(t.clock) != a["clock"].toString()) continue;
        QJsonArray nodes;
        int buffers = 0, levels = 0;
        for (size_t k = 0; k < t.nodes.size(); ++k) {
            const flow::ClockNode& n = t.nodes[k];
            const flow::FactPin& p = l.f.pins[(size_t)n.pin];
            buffers += n.parent >= 0 && n.kind != "leaf";
            levels = std::max(levels, n.depth);
            nodes.append(QJsonObject{{"id", (int)k}, {"parent", n.parent}, {"name", q(n.inst < 0 ? p.name : l.f.instances[(size_t)n.inst].name)},
                                     {"cell", q(n.inst < 0 ? std::string() : l.f.instances[(size_t)n.inst].cell)}, {"kind", q(n.kind)}, {"depth", n.depth}, {"x_um", p.x}, {"y_um", p.y},
                                     {"box_um", n.inst < 0 ? QJsonArray{p.x, p.y, p.x, p.y} : boxed(l.f.instances[(size_t)n.inst].box)},
                                     {"arrival_ns", finite(n.arrival)}, {"sinks", n.sinks}, {"earliest_ns", finite(n.earliest)}, {"latest_ns", finite(n.latest)}});
        }
        const flow::ClockNode& root = t.nodes.front();
        out.append(QJsonObject{{"clock", q(t.clock)}, {"sinks", root.sinks}, {"buffers", buffers}, {"levels", levels}, {"latency_min_ns", finite(root.earliest)}, {"latency_max_ns", finite(root.latest)},
                               {"skew_ns", finite(root.latest - root.earliest)}, {"nodes", nodes}});
    }
    if (out.isEmpty()) throw std::invalid_argument(a.contains("clock") ? "no clock '" + s(a, "clock") + "' with a tree" : "no clock of this run drives anything");
    QJsonObject o = head(l);
    o["clocks"] = out;
    return o;
}

fs::path runDirOf(Context& c, const QString& runName) {
    static const QRegularExpression nameRe("^[A-Za-z0-9_]+/run\\.[0-9]+$");
    if (!nameRe.match(runName).hasMatch()) throw std::invalid_argument("an implementation run is named <design>/run.N");
    const fs::path dir = fs::absolute(fs::path(c.workspace.file()).parent_path()) / "implementation" / runName.toStdString();
    if (!fs::is_directory(dir)) throw std::invalid_argument("no implementation run " + runName.toStdString());
    return dir;
}

QJsonObject scanChains(Context& c, const QJsonObject& a) {
    const QString runName = a["run"].toString();
    const fs::path dir = runDirOf(c, runName);
    const QJsonObject rec = json(slurp(dir / "run.json"), dir / "run.json").object();
    const int requested = rec["scan_chains"].toInt();
    const fs::path results = dir / "results" / s(rec, "platform") / s(rec, "design") / "base";
    QJsonArray chains;
    int totalFlops = 0;
    QString stageUsed;
    QString source = "facts";

    // 1. Check DEF files for an explicit SCANCHAINS section first.
    for (const char* defFile : {"6_final.def", "5_route.def", "4_cts.def", "3_place.def", "2_floorplan.def"}) {
        const fs::path p = results / defFile;
        if (!fs::exists(p)) continue;
        const QString text = QString::fromUtf8(slurp(p));
        const int secStart = text.indexOf(QStringLiteral("SCANCHAINS"));
        if (secStart < 0) continue;
        const int secEnd = text.indexOf(QStringLiteral("END SCANCHAINS"), secStart);
        const QString body = (secEnd > secStart) ? text.mid(secStart, secEnd - secStart) : text.mid(secStart);
        static const QRegularExpression chainRe(QStringLiteral("-\\s+(\\S+)([^;]+);"));
        static const QRegularExpression startRe(QStringLiteral("\\+\\s*START\\s+PIN\\s+(\\S+)"));
        static const QRegularExpression stopRe(QStringLiteral("\\+\\s*STOP\\s+PIN\\s+(\\S+)"));
        static const QRegularExpression flopRe(QStringLiteral("(?:FLOATING|ORDERED)\\s+([A-Za-z0-9_\\[\\]\\\\/$.]+)"));
        auto it = chainRe.globalMatch(body);
        while (it.hasNext()) {
            const auto m = it.next();
            const QString spec = m.captured(2);
            QJsonArray flops;
            auto fi = flopRe.globalMatch(spec);
            while (fi.hasNext()) flops.append(fi.next().captured(1));
            totalFlops += flops.size();
            chains.append(QJsonObject{
                {"name", m.captured(1)},
                {"scan_in", startRe.match(spec).captured(1)},
                {"scan_out", stopRe.match(spec).captured(1)},
                {"flops", flops},
                {"length", flops.size()},
                {"external_channels", 1},
            });
        }
        if (!chains.isEmpty()) {
            stageUsed = QString::fromLatin1(defFile);
            source = "def";
            break;
        }
    }

    // 2. Otherwise trace scan_in_* ports directly through flow::Facts connectivity.
    if (chains.isEmpty()) {
        const Looked l = look(c, a);
        stageUsed = l.stage;
        std::vector<std::pair<int, int>> starts;  // (chain index, pin id)
        static const std::regex scanInRe("^scan_in_([0-9]+)$");
        for (int pk = 0; pk < (int)l.f.pins.size(); ++pk) {
            const flow::FactPin& p = l.f.pins[(size_t)pk];
            std::smatch m;
            if (p.inst < 0 && std::regex_match(p.name, m, scanInRe))
                starts.push_back({std::stoi(m[1]), pk});
        }
        std::sort(starts.begin(), starts.end());
        for (const auto& [idx, startPin] : starts) {
            const std::string scanIn = l.f.pins[(size_t)startPin].name;
            std::string scanOut = "scan_out_" + std::to_string(idx);
            int curNet = l.f.pins[(size_t)startPin].net;
            std::set<int> seenInst, seenNet;
            QJsonArray flops;
            for (int guard = 0; curNet >= 0 && guard < 100000; ++guard) {
                if (!seenNet.insert(curNet).second) break;
                int nextInst = -1;
                int combInst = -1;
                bool hitOutPort = false;
                for (int pk : l.f.nets[(size_t)curNet].pins) {
                    const flow::FactPin& p = l.f.pins[(size_t)pk];
                    if (p.inst < 0) {
                        if (p.direction == "OUTPUT" && p.name.rfind("scan_out", 0) == 0) {
                            scanOut = p.name;
                            hitOutPort = true;
                            break;
                        }
                        continue;
                    }
                    if (p.direction != "INPUT" || seenInst.count(p.inst)) continue;
                    const flow::FactInst& inst = l.f.instances[(size_t)p.inst];
                    if (inst.is("sequential")) { nextInst = p.inst; break; }
                    if ((inst.is("buffer") || inst.is("inverter")) && combInst < 0) combInst = p.inst;
                }
                if (hitOutPort) break;
                const int chosen = nextInst >= 0 ? nextInst : combInst;
                if (chosen < 0) break;
                seenInst.insert(chosen);
                const flow::FactInst& inst = l.f.instances[(size_t)chosen];
                if (nextInst >= 0) flops.append(q(inst.name));
                int outNet = -1;
                for (int pk : inst.pins) {
                    const flow::FactPin& p = l.f.pins[(size_t)pk];
                    if (p.direction != "OUTPUT" || p.net < 0) continue;
                    if (outNet < 0 || p.name == "Q" || p.name == "q") outNet = p.net;
                }
                curNet = outNet;
            }
            totalFlops += flops.size();
            chains.append(QJsonObject{
                {"name", QString("chain_%1").arg(idx)},
                {"scan_in", q(scanIn)},
                {"scan_out", q(scanOut)},
                {"flops", flops},
                {"length", flops.size()},
                {"external_channels", 1},
            });
        }
    }

    const double avgDepth = chains.isEmpty() ? 0.0 : double(totalFlops) / double(chains.size());
    return QJsonObject{
        {"run", runName},
        {"stage", stageUsed},
        {"source", source},
        {"scan_chains_requested", requested},
        {"chains", chains},
        {"total_flops", totalFlops},
        {"avg_depth", avgDepth},
    };
}

QJsonObject powerGrid(Context& c, const QJsonObject& a) {
    const QString runName = a["run"].toString();
    const fs::path dir = runDirOf(c, runName);
    const QJsonObject rec = json(slurp(dir / "run.json"), dir / "run.json").object();
    const std::string platName = s(rec, "platform");
    const flow::Platform* pdk = flow::findPlatform(platName);
    const QJsonObject customGrid = rec["power_grid"].toObject();

    // Locate PDN Tcl: run-specific straps/grid first, then platform pdn.tcl if available.
    std::string pdnText;
    QString source;
    const auto readIf = [&](const fs::path& p, const char* tag) {
        if (!pdnText.empty() || !fs::exists(p)) return;
        pdnText = slurp(p).toStdString();
        source = tag;
    };
    readIf(dir / "src" / "straps.tcl", "run_straps");
    readIf(dir / "src" / "grid.tcl", "run_grid");
    if (pdk && (pdnText.empty() || pdnText.find("add_pdn_stripe") == std::string::npos)) {
        const RtlFlowTools tools = RtlFlowTools::detect();
        if (!tools.flowDir.empty()) {
            const fs::path cfgPath = flow::platformFile(*pdk, tools.flowDir, "config.mk");
            std::string rel = "pdn.tcl";
            if (fs::exists(cfgPath)) {
                static const std::regex own("PDN_TCL\\s*\\?=\\s*\\$\\(PLATFORM_DIR\\)/(\\S+)");
                std::smatch m;
                const std::string cfgTxt = slurp(cfgPath).toStdString();
                if (std::regex_search(cfgTxt, m, own)) rel = m[1];
            }
            const fs::path platPdn = flow::platformFile(*pdk, tools.flowDir, rel);
            if (fs::exists(platPdn)) {
                pdnText += "\n" + slurp(platPdn).toStdString();
                if (source.isEmpty()) source = "platform_pdn";
            }
        }
    }

    // Determine primary power/ground net names from power/report.json or PDN global connections.
    QString pwrNet = (platName.find("sky130") != std::string::npos) ? "VPWR" : "VDD";
    QString gndNet = (platName.find("sky130") != std::string::npos) ? "VGND" : "VSS";
    double supplyV = std::numeric_limits<double>::quiet_NaN();
    if (const fs::path pr = dir / "power" / "report.json"; fs::exists(pr)) {
        const QJsonObject rep = json(slurp(pr), pr).object();
        if (rep["supply_v"].isDouble()) supplyV = rep["supply_v"].toDouble();
        for (const auto& nv : rep["nets"].toArray()) {
            const QString n = nv.toObject()["net"].toString();
            if (n.contains("SS", Qt::CaseInsensitive) || n.contains("GND", Qt::CaseInsensitive)) gndNet = n;
            else if (!n.isEmpty()) pwrNet = n;
        }
    }
    if (!pdnText.empty()) {
        static const std::regex gcPwr("add_global_connection\\b[^\\n]*-net\\s+\\{?([A-Za-z0-9_]+)\\}?[^\\n]*-power");
        static const std::regex gcGnd("add_global_connection\\b[^\\n]*-net\\s+\\{?([A-Za-z0-9_]+)\\}?[^\\n]*-ground");
        std::smatch m;
        if (std::regex_search(pdnText, m, gcPwr)) pwrNet = q(m[1]);
        if (std::regex_search(pdnText, m, gcGnd)) gndNet = q(m[1]);
    }

    QJsonArray stripes;
    std::set<std::string> seenLayers;
    if (!pdnText.empty()) {
        static const std::regex stripeRe("add_pdn_stripe\\b(?:[^\\n\\\\]|\\\\\\n|\\\\.)*");
        static const std::regex layerRe("-layer\\s+\\{?\\s*([A-Za-z0-9_]+)");
        static const std::regex widthRe("-width\\s+\\{?\\s*([0-9.eE+-]+)");
        static const std::regex pitchRe("-pitch\\s+\\{?\\s*([0-9.eE+-]+)");
        static const std::regex offsetRe("-offset\\s+\\{?\\s*([0-9.eE+-]+)");
        static const std::regex netsRe("-nets\\s+\\{([^}]+)\\}");
        for (auto it = std::sregex_iterator(pdnText.begin(), pdnText.end(), stripeRe); it != std::sregex_iterator(); ++it) {
            const std::string line = (*it)[0];
            std::smatch ml, mw, mp, mo, mn;
            if (!std::regex_search(line, ml, layerRe)) continue;
            const std::string layer = ml[1];
            const bool followpins = line.find("-followpins") != std::string::npos;
            double width = std::regex_search(line, mw, widthRe) ? std::stod(mw[1]) : 0.0;
            double pitch = std::regex_search(line, mp, pitchRe) ? std::stod(mp[1]) : 0.0;
            double offset = std::regex_search(line, mo, offsetRe) ? std::stod(mo[1]) : 0.0;
            if (!followpins && customGrid.contains(q(layer))) {
                const QJsonObject ov = customGrid[q(layer)].toObject();
                if (ov["width_um"].toDouble() > 0) width = ov["width_um"].toDouble();
                if (ov["pitch_um"].toDouble() > 0) pitch = ov["pitch_um"].toDouble();
                if (ov["offset_um"].toDouble() > 0) offset = ov["offset_um"].toDouble();
            }
            seenLayers.insert(layer);
            QStringList netNames;
            if (std::regex_search(line, mn, netsRe)) {
                for (const QString& tok : q(mn[1]).split(QRegularExpression("\\s+"), Qt::SkipEmptyParts)) netNames << tok;
            } else {
                netNames << pwrNet << gndNet;
            }
            for (const QString& nn : netNames) {
                const bool isPwr = !(nn.contains("SS", Qt::CaseInsensitive) || nn.contains("GND", Qt::CaseInsensitive));
                stripes.append(QJsonObject{
                    {"net", nn}, {"layer", q(layer)}, {"width_um", width}, {"pitch_um", pitch},
                    {"offset_um", offset}, {"followpins", followpins}, {"is_power", isPwr},
                });
            }
        }
    }
    // Include any custom power_grid layers from run.json not already parsed from Tcl.
    for (auto it = customGrid.begin(); it != customGrid.end(); ++it) {
        if (seenLayers.count(it.key().toStdString())) continue;
        const QJsonObject ov = it.value().toObject();
        if (source.isEmpty()) source = "run_config";
        for (const auto& [nn, isPwr] : {std::pair{pwrNet, true}, std::pair{gndNet, false}}) {
            stripes.append(QJsonObject{
                {"net", nn}, {"layer", it.key()}, {"width_um", ov["width_um"].toDouble()},
                {"pitch_um", ov["pitch_um"].toDouble()}, {"offset_um", ov["offset_um"].toDouble()},
                {"followpins", false}, {"is_power", isPwr},
            });
        }
    }

    QJsonArray domains;
    if (!stripes.isEmpty() || std::isfinite(supplyV)) {
        QJsonObject dom{{"name", "CORE"}, {"supply_net", pwrNet}, {"ground_net", gndNet}};
        if (std::isfinite(supplyV)) dom["supply_v"] = supplyV;
        domains.append(dom);
    }
    return QJsonObject{
        {"run", runName},
        {"platform", q(platName)},
        {"source", source},
        {"stripes", stripes},
        {"domains", domains},
    };
}

QJsonObject channelCongestion(Context& c, const QJsonObject& a) {
    const Looked l = look(c, a);
    struct Acc {
        double x0 = std::numeric_limits<double>::infinity(), y0 = std::numeric_limits<double>::infinity();
        double x1 = -std::numeric_limits<double>::infinity(), y1 = -std::numeric_limits<double>::infinity();
        int cells = 0;
        bool macro = false;
    };
    std::map<std::string, Acc> acc;
    std::vector<std::string> instBlock(l.f.instances.size());

    // First group by macros + depth-1 hierarchy modules.
    for (size_t k = 0; k < l.f.instances.size(); ++k) {
        const auto& i = l.f.instances[k];
        if (i.signalPins == 0) continue;
        std::string b;
        if (i.is("macro")) b = i.name;
        else {
            const std::string m = flow::moduleOf(i.name);
            b = m.empty() ? std::string("top") : m.substr(0, m.find('/'));
        }
        instBlock[k] = b;
        Acc& u = acc[b];
        u.x0 = std::min(u.x0, i.box.x0), u.y0 = std::min(u.y0, i.box.y0);
        u.x1 = std::max(u.x1, i.box.x1), u.y1 = std::max(u.y1, i.box.y1);
        ++u.cells;
        u.macro = u.macro || i.is("macro");
    }

    // Flat design (< 2 blocks): partition active core into a spatial grid of real regions.
    if (acc.size() < 2) {
        acc.clear();
        const flow::Box area = (l.f.core.x1 > l.f.core.x0 && l.f.core.y1 > l.f.core.y0) ? l.f.core : l.f.die;
        const double aw = std::max(1e-3, area.x1 - area.x0), ah = std::max(1e-3, area.y1 - area.y0);
        int sigCount = 0;
        for (const auto& i : l.f.instances) if (i.signalPins > 0) ++sigCount;
        const int g = sigCount > 400 ? 3 : 2;
        for (size_t k = 0; k < l.f.instances.size(); ++k) {
            const auto& i = l.f.instances[k];
            if (i.signalPins == 0) continue;
            const double cx = 0.5 * (i.box.x0 + i.box.x1), cy = 0.5 * (i.box.y0 + i.box.y1);
            const int gx = std::clamp(int((cx - area.x0) / aw * g), 0, g - 1);
            const int gy = std::clamp(int((cy - area.y0) / ah * g), 0, g - 1);
            const std::string b = "R" + std::to_string(gy) + "_" + std::to_string(gx);
            instBlock[k] = b;
            Acc& u = acc[b];
            u.x0 = std::min(u.x0, i.box.x0), u.y0 = std::min(u.y0, i.box.y0);
            u.x1 = std::max(u.x1, i.box.x1), u.y1 = std::max(u.y1, i.box.y1);
            ++u.cells;
        }
    }

    QJsonArray blocks;
    std::map<std::string, std::pair<double, double>> centers;
    double minCx = 1e30, maxCx = -1e30, minCy = 1e30, maxCy = -1e30;
    for (const auto& [name, u] : acc) {
        if (!std::isfinite(u.x0)) continue;
        const double w = std::max(0.1, u.x1 - u.x0), h = std::max(0.1, u.y1 - u.y0);
        const double cx = u.x0 + 0.5 * w, cy = u.y0 + 0.5 * h;
        centers[name] = {cx, cy};
        minCx = std::min(minCx, cx), maxCx = std::max(maxCx, cx);
        minCy = std::min(minCy, cy), maxCy = std::max(maxCy, cy);
        blocks.append(QJsonObject{{"name", q(name)}, {"x", u.x0}, {"y", u.y0}, {"w", w}, {"h", h}, {"cells", u.cells}, {"macro", u.macro}});
    }

    const double midX = centers.empty() ? 0.0 : 0.5 * (minCx + maxCx);
    const double midY = centers.empty() ? 0.0 : 0.5 * (minCy + maxCy);
    QJsonArray nets;
    double hpwlUm = 0.0, vCross = 0.0, hCross = 0.0;
    for (const auto& n : l.f.nets) {
        if (n.type == "POWER" || n.type == "GROUND") continue;
        std::set<std::string> touched;
        for (int pk : n.pins) {
            const int inst = l.f.pins[(size_t)pk].inst;
            if (inst >= 0 && !instBlock[(size_t)inst].empty()) touched.insert(instBlock[(size_t)inst]);
        }
        if (touched.size() < 2) continue;
        double x0 = 1e30, x1 = -1e30, y0 = 1e30, y1 = -1e30;
        QJsonArray bl;
        for (const auto& bn : touched) {
            bl.append(q(bn));
            const auto [cx, cy] = centers[bn];
            x0 = std::min(x0, cx), x1 = std::max(x1, cx);
            y0 = std::min(y0, cy), y1 = std::max(y1, cy);
        }
        hpwlUm += (x1 - x0) + (y1 - y0);
        if (x0 <= midX && x1 >= midX) vCross += 1.0;
        if (y0 <= midY && y1 >= midY) hCross += 1.0;
        nets.append(QJsonObject{{"name", q(n.name)}, {"blocks", bl}});
    }

    // Channel track capacity from actual routing layer pitches across the active core span.
    const flow::Box area = (l.f.core.x1 > l.f.core.x0 && l.f.core.y1 > l.f.core.y0) ? l.f.core : l.f.die;
    const double span = std::max(1.0, std::min(area.x1 - area.x0, area.y1 - area.y0));
    double tracksH = 0.0, tracksV = 0.0;
    for (const auto& ly : l.f.layers) {
        if (!(ly.pitch > 0.0)) continue;
        if (ly.direction == "HORIZONTAL") tracksH += span / ly.pitch;
        else if (ly.direction == "VERTICAL") tracksV += span / ly.pitch;
        else { tracksH += 0.5 * span / ly.pitch; tracksV += 0.5 * span / ly.pitch; }
    }
    const double capacity = std::max(2.0, std::min(tracksH > 0 ? tracksH : tracksV, tracksV > 0 ? tracksV : tracksH));
    const double uV = vCross / capacity, uH = hCross / capacity;
    const double maxUtil = std::max(uV, uH);
    const int congested = (uV > 1.0 ? 1 : 0) + (uH > 1.0 ? 1 : 0);

    QJsonObject o = head(l);
    o["die_um"] = boxed(l.f.die);
    o["core_um"] = boxed(l.f.core);
    o["capacity"] = capacity;
    o["hpwl_um"] = hpwlUm;
    o["max_channel_util"] = maxUtil;
    o["congested_channels"] = congested;
    o["blocks"] = blocks;
    o["nets"] = nets;
    return o;
}

QJsonObject timingBudget(Context& c, const QJsonObject& a) {
    const std::string check = a.contains("check") ? s(a, "check") : "setup";
    if (check != "setup" && check != "hold") throw std::invalid_argument("check is setup or hold");
    const Looked l = look(c, a);
    const QJsonObject rec = json(slurp(l.dir / "run.json"), l.dir / "run.json").object();
    const double period = rec["clock_period_ns"].toDouble();
    const fs::path file = l.facts / (check + ".json");
    const QJsonArray checks = json(slurp(file), file).object()["checks"].toArray();

    std::map<std::string, bool> isMacro;
    for (const auto& i : l.f.instances) if (i.is("macro")) isMacro[i.name] = true;

    struct Bucket {
        double budgetNs = 0.0;
        double actualNs = 0.0;
        double worstSlack = std::numeric_limits<double>::infinity();
        int paths = 0;
        QString worstEp;
        QString model;
    };
    const auto collect = [&](bool byEndpoint) {
        std::map<std::string, Bucket> by;
        for (const auto& v : checks) {
            const QJsonObject p = shownPath(v.toObject());
            const QString ep = p["endpoint"].toString();
            const std::string epStr = ep.toStdString();
            std::string key;
            if (byEndpoint) key = epStr;
            else {
                const std::string inst = epStr.substr(0, epStr.rfind('/'));
                const std::string m = flow::moduleOf(inst);
                key = m.empty() ? std::string("top") : m.substr(0, m.find('/'));
            }
            const double slack = p["slack_ns"].toDouble();
            const double req = p["required_ns"].toDouble();
            const double budget = std::isfinite(req) && req > 0.0 ? req : (period > 0.0 ? period : std::max(0.0, p["arrival_ns"].toDouble() + slack));
            Bucket& b = by[key];
            ++b.paths;
            if (slack < b.worstSlack) {
                b.worstSlack = slack;
                b.budgetNs = budget;
                b.actualNs = budget - slack;
                b.worstEp = ep;
                const std::string inst = epStr.substr(0, epStr.rfind('/'));
                b.model = isMacro.count(inst) ? QStringLiteral("macro") : l.stage;
            }
        }
        return by;
    };

    auto by = collect(false);
    if (by.size() < 2) by = collect(true);  // flat design: show individual endpoint budgets

    std::vector<std::pair<std::string, Bucket>> sorted(by.begin(), by.end());
    std::sort(sorted.begin(), sorted.end(), [](const auto& x, const auto& y) { return x.second.worstSlack < y.second.worstSlack; });
    if (sorted.size() > 64) sorted.resize(64);

    QJsonArray blocks;
    int overBudget = 0;
    for (const auto& [name, b] : sorted) {
        const double margin = b.budgetNs - b.actualNs;
        if (margin < 0.0) ++overBudget;
        blocks.append(QJsonObject{
            {"block", q(name)},
            {"budget_ns", b.budgetNs},
            {"actual_ns", b.actualNs},
            {"margin_ns", margin},
            {"paths", b.paths},
            {"worst_endpoint", b.worstEp},
            {"model", b.model},
        });
    }
    QJsonObject o = head(l);
    o["check"] = q(check);
    o["clock_period_ns"] = period;
    o["over_budget"] = overBudget;
    o["blocks"] = blocks;
    return o;
}

QJsonObject pathCompare(Context& c, const QJsonObject& a) {
    const std::string check = a.contains("check") ? s(a, "check") : "setup";
    if (check != "setup" && check != "hold") throw std::invalid_argument("check is setup or hold");
    const QString runA = a["run"].toString();
    const fs::path dirA = runDirOf(c, runA);
    const QJsonObject recA = json(slurp(dirA / "run.json"), dirA / "run.json").object();
    const fs::path resA = dirA / "results" / s(recA, "platform") / s(recA, "design") / "base";

    QString runB = a["run_b"].toString();
    QString stageA = a["stage_a"].toString();
    QString stageB = a["stage_b"].toString();

    if (runB.isEmpty()) {
        std::vector<QString> avail;
        for (const auto& st : kStages)
            if (std::string(st.name) != "synth" && fs::exists(resA / (std::string(st.file) + ".odb"))) avail.push_back(st.name);
        if (stageA.isEmpty() && stageB.isEmpty()) {
            if (avail.size() >= 2) {
                stageB = avail.back();
                // Prefer pre-route ("place" or "cts") vs final ("finish" or "route")
                stageA = avail.front();
                for (const char* pref : {"place", "cts", "route"})
                    if (std::find(avail.begin(), avail.end(), QString::fromLatin1(pref)) != avail.end() && QString::fromLatin1(pref) != stageB) {
                        stageA = pref;
                        break;
                    }
                runB = runA;
            } else {
                // Fall back to comparing against the previous completed run of the same design.
                const fs::path designDir = dirA.parent_path();
                const int curNum = std::atoi(runA.section('.', -1).toUtf8().constData());
                int prevNum = -1;
                for (const auto& e : fs::directory_iterator(designDir)) {
                    const std::string fn = e.path().filename().string();
                    if (fn.rfind("run.", 0) != 0) continue;
                    const int n = std::atoi(fn.c_str() + 4);
                    if (n < curNum && n > prevNum && fs::exists(e.path() / "run.json")) prevNum = n;
                }
                if (prevNum >= 0) {
                    runB = runA;
                    const QString prevRun = runA.section('/', 0, 0) + "/run." + QString::number(prevNum);
                    // Compare prevRun (normal) -> runA (recalc)
                    QJsonObject callA = a, callB = a;
                    callA["run"] = prevRun; callA.remove("stage");
                    callB["run"] = runA; callB.remove("stage");
                    const Looked lA = look(c, callA), lB = look(c, callB);
                    const QJsonArray cA = json(slurp(lA.facts / (check + ".json")), lA.facts / (check + ".json")).object()["checks"].toArray();
                    const QJsonArray cB = json(slurp(lB.facts / (check + ".json")), lB.facts / (check + ".json")).object()["checks"].toArray();
                    if (cA.isEmpty() || cB.isEmpty()) throw std::runtime_error("no timed paths to compare");
                    QJsonObject pB = shownPath(cB[0].toObject());
                    for (const auto& v : cB) { const QJsonObject p = shownPath(v.toObject()); if (p["slack_ns"].toDouble() < pB["slack_ns"].toDouble()) pB = p; }
                    QJsonObject pA = shownPath(cA[0].toObject());
                    for (const auto& v : cA) { const QJsonObject p = shownPath(v.toObject()); if (p["endpoint"] == pB["endpoint"]) { pA = p; break; } }
                    std::map<QString, double> dA;
                    const QJsonArray sA = pA["steps"].toArray(), sB = pB["steps"].toArray();
                    for (qsizetype k = 0; k < sA.size(); ++k) {
                        const double inc = k == 0 ? sA[k].toObject()["arrival_ns"].toDouble() : sA[k].toObject()["arrival_ns"].toDouble() - sA[k - 1].toObject()["arrival_ns"].toDouble();
                        const QJsonObject st = sA[k].toObject();
                        const QString pin = st["instance"].toString().isEmpty() ? st["pin"].toString() : st["instance"].toString() + "/" + st["pin"].toString();
                        dA[pin] = inc;
                    }
                    QJsonArray stages;
                    int worstRow = -1; double maxAbs = -1.0;
                    for (qsizetype k = 0; k < sB.size(); ++k) {
                        const double incB = k == 0 ? sB[k].toObject()["arrival_ns"].toDouble() : sB[k].toObject()["arrival_ns"].toDouble() - sB[k - 1].toObject()["arrival_ns"].toDouble();
                        const QJsonObject st = sB[k].toObject();
                        const QString pin = st["instance"].toString().isEmpty() ? st["pin"].toString() : st["instance"].toString() + "/" + st["pin"].toString();
                        const double incA = dA.count(pin) ? dA[pin] : incB;
                        const double delta = incB - incA;
                        if (std::fabs(delta) > maxAbs) { maxAbs = std::fabs(delta); worstRow = (int)k; }
                        stages.append(QJsonObject{{"pin", pin}, {"normal_delay_ns", incA}, {"recalc_delay_ns", incB}, {"delta_ns", delta}});
                    }
                    const double nSlack = pA["slack_ns"].toDouble(), rSlack = pB["slack_ns"].toDouble();
                    return QJsonObject{{"run", runB}, {"path", pB["startpoint"].toString() + " -> " + pB["endpoint"].toString()},
                                       {"label_a", prevRun + " (" + lA.stage + ")"}, {"label_b", runB + " (" + lB.stage + ")"},
                                       {"normal_slack_ns", nSlack}, {"recalc_slack_ns", rSlack}, {"slack_delta_ns", rSlack - nSlack},
                                       {"worst_delta_row", worstRow}, {"stages", stages}};
                }
                // Fall back to multi-corner timing report comparison if available.
                if (const fs::path tr = dirA / "timing" / "report.json"; fs::exists(tr)) {
                    const QJsonArray corners = json(slurp(tr), tr).object()["corners"].toArray();
                    if (corners.size() >= 2) {
                        QJsonObject best = corners[0].toObject(), worst = corners[0].toObject();
                        const char* sk = check == "hold" ? "hold_slack_ns" : "setup_slack_ns";
                        for (const auto& v : corners) {
                            const QJsonObject co = v.toObject();
                            if (co[sk].toDouble() > best[sk].toDouble()) best = co;
                            if (co[sk].toDouble() < worst[sk].toDouble()) worst = co;
                        }
                        QJsonArray stages;
                        const double sBest = best[sk].toDouble(), sWorst = worst[sk].toDouble();
                        stages.append(QJsonObject{{"pin", "corner slack (" + best["corner"].toString() + " vs " + worst["corner"].toString() + ")"},
                                                  {"normal_delay_ns", sBest}, {"recalc_delay_ns", sWorst}, {"delta_ns", sWorst - sBest}});
                        return QJsonObject{{"run", runA}, {"path", runA + " corner comparison"},
                                           {"label_a", best["corner"].toString()}, {"label_b", worst["corner"].toString()},
                                           {"normal_slack_ns", sBest}, {"recalc_slack_ns", sWorst}, {"slack_delta_ns", sWorst - sBest},
                                           {"worst_delta_row", 0}, {"stages", stages}};
                    }
                }
                throw std::runtime_error("need at least two stages (e.g. place and finish), two runs, or two timing corners to compare");
            }
        } else {
            runB = runA;
        }
    }

    QJsonObject reqA{{"run", runA}}, reqB{{"run", runB}};
    if (!stageA.isEmpty()) reqA["stage"] = stageA;
    if (!stageB.isEmpty()) reqB["stage"] = stageB;
    const Looked lA = look(c, reqA), lB = look(c, reqB);
    const QJsonArray cA = json(slurp(lA.facts / (check + ".json")), lA.facts / (check + ".json")).object()["checks"].toArray();
    const QJsonArray cB = json(slurp(lB.facts / (check + ".json")), lB.facts / (check + ".json")).object()["checks"].toArray();
    if (cA.isEmpty() || cB.isEmpty()) throw std::runtime_error("no timed paths to compare");

    QJsonObject pB = shownPath(cB[0].toObject());
    for (const auto& v : cB) { const QJsonObject p = shownPath(v.toObject()); if (p["slack_ns"].toDouble() < pB["slack_ns"].toDouble()) pB = p; }
    QJsonObject pA = shownPath(cA[0].toObject());
    bool matchedEp = false;
    for (const auto& v : cA) {
        const QJsonObject p = shownPath(v.toObject());
        if (p["endpoint"] == pB["endpoint"]) { pA = p; matchedEp = true; break; }
    }
    if (!matchedEp)
        for (const auto& v : cA) { const QJsonObject p = shownPath(v.toObject()); if (p["slack_ns"].toDouble() < pA["slack_ns"].toDouble()) pA = p; }

    std::map<QString, double> dA;
    const QJsonArray sA = pA["steps"].toArray(), sB = pB["steps"].toArray();
    for (qsizetype k = 0; k < sA.size(); ++k) {
        const QJsonObject st = sA[k].toObject();
        const double inc = k == 0 ? st["arrival_ns"].toDouble() : st["arrival_ns"].toDouble() - sA[k - 1].toObject()["arrival_ns"].toDouble();
        const QString pin = st["instance"].toString().isEmpty() ? st["pin"].toString() : st["instance"].toString() + "/" + st["pin"].toString();
        dA[pin] = inc;
    }

    QJsonArray stages;
    int worstRow = -1;
    double maxAbs = -1.0;
    for (qsizetype k = 0; k < sB.size(); ++k) {
        const QJsonObject st = sB[k].toObject();
        const double incB = k == 0 ? st["arrival_ns"].toDouble() : st["arrival_ns"].toDouble() - sB[k - 1].toObject()["arrival_ns"].toDouble();
        const QString pin = st["instance"].toString().isEmpty() ? st["pin"].toString() : st["instance"].toString() + "/" + st["pin"].toString();
        const double incA = dA.count(pin) ? dA[pin] : (k < sA.size() ? (k == 0 ? sA[k].toObject()["arrival_ns"].toDouble() : sA[k].toObject()["arrival_ns"].toDouble() - sA[k - 1].toObject()["arrival_ns"].toDouble()) : 0.0);
        const double delta = incB - incA;
        if (std::fabs(delta) > maxAbs) { maxAbs = std::fabs(delta); worstRow = (int)k; }
        stages.append(QJsonObject{{"pin", pin}, {"normal_delay_ns", incA}, {"recalc_delay_ns", incB}, {"delta_ns", delta}});
    }

    const double nSlack = pA["slack_ns"].toDouble(), rSlack = pB["slack_ns"].toDouble();
    return QJsonObject{
        {"run", runB},
        {"path", pB["startpoint"].toString() + " -> " + pB["endpoint"].toString()},
        {"label_a", (runA == runB ? lA.stage : runA + " (" + lA.stage + ")")},
        {"label_b", (runA == runB ? lB.stage : runB + " (" + lB.stage + ")")},
        {"normal_slack_ns", nSlack},
        {"recalc_slack_ns", rSlack},
        {"slack_delta_ns", rSlack - nSlack},
        {"worst_delta_row", worstRow},
        {"stages", stages},
    };
}

}  // namespace

void addInspectCommands(Registry& r) {
    const QJsonObject run = param("string", "an implementation run: <design>/run.N");
    const QJsonObject stage = param("string", "synth, floorplan, place, cts, route or finish (default: the last the run has)");
    r.add({"flow_inspect", "All there is about a cell, net, pin or port of a run, found by name (* and ?) or by a point of the layout: its matches, and the object when one is meant. "
                           "A cell's master, module, place, area, power, slack through it and pins; a net's drivers, loads, length by layer, capacitance, resistance and slack.",
           object({{"run", run}}, {{"name", param("string", "a name, with * and ?; a pin's is instance/pin")}, {"kind", param("string", "instance, net, pin or port")},
                                   {"at_um", QJsonObject{{"type", "array"}, {"description", "a point of the layout, x and y in um"}, {"items", QJsonObject{{"type", "number"}}}}},
                                   {"within_um", param("number", "how near a pin or wire is picked at a point (default 0.2)")}, {"most", param("integer", "matches to list (default 100)")}, {"stage", stage}}),
           [](Context& c, const QJsonObject& a) {
               const QString kind = a["kind"].toString();
               if (a.contains("kind") && kind != "instance" && kind != "net" && kind != "pin" && kind != "port") throw std::invalid_argument("kind is instance, net, pin or port");
               return QJsonValue(inspect(c, a));
           },
           true});
    r.add({"flow_modules", "A run's tree of modules with the logic cells, area and power of each (fill, decap and tap cells apart); with module, that module's cells and where they are.",
           object({{"run", run}}, {{"module", param("string", "a module's path, \"\" the top")}, {"stage", stage}}),
           [](Context& c, const QJsonObject& a) { return QJsonValue(modules(c, a)); }, true});
    r.add({"flow_heat_map", "A map over a run's die, tile by tile: density (logic cells' area), pins, power, congestion (global routing's tracks used), wires (detailed routing's), or rudy (pre-route RUDY congestion estimate with horizontal/vertical/overflow breakdown), with its unit.",
           object({{"run", run}, {"kind", param("string", "density, pins, power, congestion, wires or rudy")}},
                  {{"layer", param("string", "congestion, wires: one routing layer")}, {"direction", param("string", "congestion, wires, rudy: horizontal or vertical layers")},
                   {"tile_um", param("number", "a tile's side (default: the global router's cell, or 32x32 for rudy)")}, {"stage", stage}}),
           [](Context& c, const QJsonObject& a) { return QJsonValue(heat(c, a)); }, true});
    r.add({"flow_slacks", "A run's end points by slack, the worst path to each: a histogram, its path groups and clocks, and the paths in a range with every step (OpenSTA, the flow's corner).",
           object({{"run", run}}, {{"check", param("string", "setup (default) or hold")}, {"group", param("string", "one path group")}, {"clock", param("string", "one capturing clock")},
                                   {"bins", param("integer", "about how many bins (default 20)")}, {"from_ns", param("number", "list paths with at least this slack")},
                                   {"to_ns", param("number", "and under this")}, {"most", param("integer", "paths to list (default 200)")}, {"stage", stage}}),
           [](Context& c, const QJsonObject& a) { return QJsonValue(slacks(c, a)); }, true});
    r.add({"flow_clock_tree", "A run's clock trees from their roots through buffers and gates to the leaves: each node's arrival, depth and place; each tree's latency and skew.",
           object({{"run", run}}, {{"clock", param("string", "one clock")}, {"stage", stage}}),
           [](Context& c, const QJsonObject& a) { return QJsonValue(clocks(c, a)); }, true});
    r.add({"flow_scan_chains", "A run's scan chains traced from its DEF SCANCHAINS or netlist connectivity (scan_in_k -> flops -> scan_out_k), with total flops and average chain depth.",
           object({{"run", run}}, {{"stage", stage}}),
           [](Context& c, const QJsonObject& a) { return QJsonValue(scanChains(c, a)); }, true});
    r.add({"flow_power_grid", "A run's power grid stripes and power domains parsed from its PDN script, custom power_grid settings, and power analysis.",
           object({{"run", run}}),
           [](Context& c, const QJsonObject& a) { return QJsonValue(powerGrid(c, a)); }, true});
    r.add({"flow_channel_congestion", "A run's block-level (or spatial-region) floorplan blocks, cross-block nets, HPWL, and channel congestion utilization.",
           object({{"run", run}}, {{"stage", stage}}),
           [](Context& c, const QJsonObject& a) { return QJsonValue(channelCongestion(c, a)); }, true});
    r.add({"flow_timing_budget", "A run's hierarchical block (or endpoint) timing budgets, actual arrivals, and slack margins from OpenSTA.",
           object({{"run", run}}, {{"check", param("string", "setup (default) or hold")}, {"stage", stage}}),
           [](Context& c, const QJsonObject& a) { return QJsonValue(timingBudget(c, a)); }, true});
    r.add({"flow_path_compare", "Stage-by-stage timing comparison of a critical path across two stages (e.g. place vs finish), two runs, or two timing corners.",
           object({{"run", run}}, {{"run_b", param("string", "optional second run to compare against")}, {"stage_a", stage}, {"stage_b", stage}, {"check", param("string", "setup (default) or hold")}}),
           [](Context& c, const QJsonObject& a) { return QJsonValue(pathCompare(c, a)); }, true});
}

}  // namespace cmd
