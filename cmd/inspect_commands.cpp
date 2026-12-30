// Looking into a run: its cells, nets and pins (flow_inspect), its modules, heat maps, slacks and clock trees. An OpenROAD script writes a stage's facts once
// (flow/run_facts.h) into <run>/facts/<stage>, with OpenSTA's paths and power beside them; they are made again when the stage's database is newer.
#include "cmd/registry.h"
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
        fs::rename(tmp, l.facts);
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
}

}  // namespace cmd
