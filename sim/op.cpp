#include "sim/op.h"

#include "sim/calc.h"
#include "sim/netlist.h"
#include "sim/run.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>

namespace sim {

namespace {

namespace fs = std::filesystem;

std::string lower(std::string s) {
    for (auto& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}
std::string slurp(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}
// "lib/cell/view" the netlist starts from (a config's top)
std::string top(oadb::Workspace& ws, const std::string& lib, const std::string& cell, const std::string& view) {
    return configInfo(ws, lib, cell, view).top;
}

const Plot* named(const std::vector<Plot>& plots, const std::string& name) {
    for (const auto& p : plots)
        if (p.name == name) return &p;
    return nullptr;
}

const char* kDevices = "Device Operating Points: ";

struct RunOf { std::string dir, design; fs::file_time_type at; };
// Every run under root, the newest first, and the schematic its netlist starts from
std::vector<RunOf> runs(const std::string& root) {
    std::vector<RunOf> out;
    std::error_code e;
    for (fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, e), end; !e && it != end; it.increment(e)) {
        if (it->path().filename() != "out.raw") continue;
        const fs::path dir = it->path().parent_path();
        if (dir.filename().string().rfind("op_devices", 0) == 0) continue;
        std::ifstream deck(dir / "input.cir");
        std::string line;
        const std::string mark = " (OpenVLSI)";
        if (!std::getline(deck, line) || line.size() <= mark.size() + 2 || line.compare(line.size() - mark.size(), mark.size(), mark) != 0) continue;
        std::error_code gone;
        const auto when = fs::last_write_time(it->path(), gone);
        if (!gone) out.push_back({dir.string(), line.substr(2, line.size() - 2 - mark.size()), when});
    }
    std::stable_sort(out.begin(), out.end(), [](const RunOf& a, const RunOf& b) { return a.at > b.at; });
    return out;
}
bool holds(const std::string& run, bool transient) {
    try {
        return named(readRaw((fs::path(run) / "out.raw").string()), transient ? "Transient Analysis" : "Operating Point") != nullptr;
    } catch (const std::exception&) {
        return false;
    }
}

// The simulator's tables of devices by element: "x1.xm2" is one, or the one inside it (a process's cell is often a subcircuit: xm2.nsg13_lv_nmos)
struct Values {
    struct At { const Plot* plot; size_t row; };
    std::map<std::string, At> at;
    explicit Values(const std::vector<Plot>& plots) {
        for (const auto& p : plots) {
            const std::string kind = p.name.rfind(kDevices, 0) == 0 ? p.name.substr(std::string(kDevices).size()) : "";
            if (kind != "mos" && kind != "jfet" && kind != "bjt") continue;
            for (size_t k = 0; k < p.devices.size(); ++k) {
                const size_t dot = p.devices[k].find('.');  // n.x1.xm2.nsg13_lv_nmos: the element's letter goes first
                at[dot == std::string::npos ? p.devices[k] : p.devices[k].substr(dot + 1)] = {&p, k};
            }
        }
    }
    std::vector<At> of(const std::string& element) const {
        const std::string e = lower(element);
        std::vector<At> out;
        if (const auto it = at.find(e); it != at.end()) out.push_back(it->second);
        for (auto it = at.lower_bound(e + "."); it != at.end() && it->first.compare(0, e.size() + 1, e + ".") == 0; ++it) out.push_back(it->second);
        return out;
    }
};

// A transistor's row of the table as op_points gives it (sim/op.h). The table's voltages and currents are times the type: turned back here
void fill(QJsonObject& row, const Values::At& a, double kT, std::set<QString>& missing) {
    std::map<std::string, double> v;
    for (size_t k = 0; k < a.plot->vectors.size(); ++k) v[a.plot->vectors[k]] = a.plot->data[k][a.row].real();
    const double t = v["type"];
    const auto put = [&](const char* name, double value) {
        if (std::isfinite(value)) row[name] = value;
    };
    if (a.plot->name == std::string(kDevices) + "bjt") {
        row["kind"] = "bjt";
        for (const char* k : {"ic", "ib", "ie", "vbe", "vbc", "vce"}) put(k, t * v[k]);
        for (const char* k : {"gm", "go", "gpi", "cbb", "cbe", "cbc"}) put(k, v[k]);
        if (v["ib"] != 0) put("beta", v["ic"] / v["ib"]);
        return;
    }
    row["kind"] = "mos";
    const bool exchanged = v["rev"] != 0;
    row["exchanged"] = exchanged;
    for (const char* k : {"id", "ig", "is", "ib", "vgs", "vds", "vbs", "vth", "vdsat"}) put(k, t * v[k]);
    for (const char* k : {"gm", "gds", "gmb", "cgg", "cgs", "cgd", "cgb", "cdd", "css", "cdb", "csb"}) put(k, v[k]);
    if (v["id"] != 0) put("gm_id", v["gm"] / std::abs(v["id"]));
    const double vov = v["vgs"] - (exchanged ? v["vds"] : 0) - v["vth"], vds = std::abs(v["vds"]);
    put("vov", t * vov);
    if (std::isfinite(vov) && std::isfinite(v["vdsat"])) row["region"] = vov < -10 * kT ? "off" : vov < 0 ? "weak" : vds < v["vdsat"] ? "linear" : "saturation";
    for (const char* k : {"vth", "vov", "vdsat", "region"}) if (!row.contains(k)) missing.insert(k);
}

}  // namespace

std::string deviceValuesCard(const std::string& cards) {
    std::istringstream in(lower(cards));
    bool op = false;
    for (std::string line; std::getline(in, line);) {
        const std::string k = line.substr(0, line.find_first_of(" \t\r"));
        if (k == ".op") op = true;
        else if (k == ".step" || ((k == ".options" || k == ".option") && (line.find("hier") != std::string::npos || line.find("savedevices") != std::string::npos))) return "";
    }
    return op ? ".options savedevices\n" : "";
}

std::string lastRun(oadb::Workspace& ws, const std::string& lib, const std::string& cell, const std::string& view, const std::string& root, bool transient) {
    const std::string design = top(ws, lib, cell, view);
    for (const auto& r : runs(root))
        if (r.design == design && holds(r.dir, transient)) return r.dir;
    return "";
}

QJsonArray places(oadb::Workspace& ws, const std::string& lib, const std::string& cell, const std::string& view, const std::string& root, bool transient) {
    std::set<std::string> seen;  // each design by its newest run that will do
    for (const auto& r : runs(root)) {
        if (seen.count(r.design) || !holds(r.dir, transient)) continue;
        seen.insert(r.design);
        const QStringList d = QString::fromStdString(r.design).split('/');
        QJsonArray out;
        try {
            for (const auto& l : levels(ws, d.value(0).toStdString(), d.value(1).toStdString(), d.value(2).toStdString()))
                if (l.lib == lib && l.cell == cell && l.view == view)
                    out.append(QJsonObject{{"library", d.value(0)}, {"cell", d.value(1)}, {"view", d.value(2)}, {"run", QString::fromStdString(r.dir)}, {"instance", QString::fromStdString(l.path)}});
        } catch (const std::exception&) {
            continue;  // a design that is gone, or does not netlist as it is now
        }
        if (!out.isEmpty()) return out;
    }
    return {};
}

QJsonObject operatingPoint(oadb::Workspace& ws, const std::string& lib, const std::string& cell, const std::string& view, const std::string& run,
                           const std::string& time, const std::string& instance, const std::string& simulator, std::chrono::seconds timeout) {
    const std::string deckText = slurp(fs::path(run) / "input.cir");
    const std::string design = top(ws, lib, cell, view);
    if (deckText.rfind("* " + design + " (OpenVLSI)\n", 0) != 0) throw std::invalid_argument("the run " + run + " is not of " + design);
    std::vector<Plot> plots = readRaw((fs::path(run) / "out.raw").string());

    // the values of every vector: the operating point's, or the transient's at `time`
    std::map<std::string, double> values;
    QJsonObject out{{"run", QString::fromStdString(run)}};
    const Plot* op = named(plots, "Operating Point");
    const Plot* tran = named(plots, "Transient Analysis");
    if (time.empty()) {
        if (!op || op->data.empty() || op->data[0].empty())
            throw std::invalid_argument(tran ? "the run has no operating point: give a time of its transient" : "the run has no operating point: add the analysis op and run again");
        for (size_t v = 0; v < op->vectors.size(); ++v) values[lower(op->vectors[v])] = op->data[v].back().real();
    } else {
        if (!tran || tran->data.empty() || tran->data[0].empty()) throw std::invalid_argument("the run has no transient: a time means nothing to it");
        const double t = siNumber(time);
        const auto& x = tran->data[0];
        if (t < x.front().real() || t > x.back().real())
            throw std::invalid_argument("the transient runs from " + si(x.front().real()) + " to " + si(x.back().real()) + " s, and " + time + " is outside it");
        size_t k = 0;
        while (k + 1 < x.size() && x[k + 1].real() < t) ++k;
        const size_t n = std::min(k + 1, x.size() - 1);
        const double f = n == k || x[n].real() == x[k].real() ? 0 : (t - x[k].real()) / (x[n].real() - x[k].real());
        for (size_t v = 1; v < tran->vectors.size(); ++v) values[lower(tran->vectors[v])] = tran->data[v][k].real() + f * (tran->data[v][n].real() - tran->data[v][k].real());
        out["time"] = t;
        out["note"] = "a transistor's values are those of its terminal voltages held still: what its capacitances carry at this time is not in its current";
    }
    std::map<std::string, double> voltages{{"0", 0.0}};
    QJsonObject currents;
    // the place asked for: its nets by their names there, and the names under it
    Level here;
    if (!instance.empty()) {
        std::string all;
        bool found = false;
        for (auto& l : levels(ws, lib, cell, view)) {
            if (l.path == instance) here = std::move(l), found = true;
            else if (!l.path.empty() && all.size() < 200) all += (all.empty() ? "" : ", ") + l.path;
        }
        if (!found) throw std::invalid_argument(design + " has no schematic at " + instance + (all.empty() ? ": nothing in it is a schematic of its own" : " (it has " + all + ")"));
        out["instance"] = QString::fromStdString(instance);
        out["schematic"] = QString::fromStdString(here.lib + "/" + here.cell + "/" + here.view);
    }
    const std::string under = lower(here.under);
    for (const auto& [name, v] : values) {
        if (name.size() <= 3 || name.back() != ')') continue;
        const std::string n = name.substr(2, name.size() - 3);
        if (name.compare(0, 2, "v(") == 0) voltages[n] = v;
        else if (name.compare(0, 2, "i(") == 0) {
            if (instance.empty()) currents[QString::fromStdString(n)] = v;
            else if (n.size() > 2 + under.size() && n[1] == '.' && n.compare(2, under.size(), under) == 0)  // v.x1.v3 is V3 of X1
                currents[QString::fromStdString(n.substr(2 + under.size()))] = v;
        }
    }
    QJsonObject nodes{{"0", 0.0}};
    if (instance.empty()) for (const auto& [n, v] : voltages) nodes[QString::fromStdString(n)] = v;
    else
        for (const auto& [net, node] : here.nets)
            if (const auto v = voltages.find(lower(node)); v != voltages.end()) nodes[QString::fromStdString(lower(net))] = v->second;
    out["nodes"] = nodes, out["currents"] = currents;

    const Deck now = deck(ws, lib, cell, view);
    out["stale"] = deckText.find(now.text.substr(now.text.find('\n') + 1)) == std::string::npos;

    // the transistors: what has a drain, a gate and a source, or a collector, a base and an emitter
    std::vector<Placed> all;
    const std::string inside = instance.empty() ? "" : instance + "/";
    for (auto& p : placed(ws, lib, cell, view)) {
        const auto pins = [&](std::initializer_list<const char*> of) { return std::all_of(of.begin(), of.end(), [&](const char* x) { return p.nets.count(x) > 0; }); };
        if (p.path.compare(0, inside.size(), inside) == 0 && (pins({"D", "G", "S"}) || pins({"C", "B", "E"}))) all.push_back(std::move(p));
    }
    double celsius = 27;
    std::ostringstream models;  // the run's parameters, temperature, options, models and subcircuits
    {
        std::istringstream in(deckText);
        bool sub = false;
        for (std::string line; std::getline(in, line);) {
            const std::string k = lower(line.substr(0, line.find(' ')));
            if (k == ".temp") celsius = std::atof(line.substr(6).c_str());
            if (k == ".subckt") sub = true;
            if (sub || k == ".param" || k == ".temp" || k == ".options" || k == ".option" || k == ".lib" || k == ".include" || k == ".osdi" || k == ".model" || k == ".global") models << line << "\n";
            if (k == ".ends") sub = false;
        }
    }
    const double kT = 8.617333262e-5 * (celsius + 273.15);
    std::vector<QJsonObject> rows;
    for (const auto& p : all) rows.push_back({{"name", QString::fromStdString(p.path.substr(inside.size()))}, {"cell", QString::fromStdString(p.instance.lib + "/" + p.instance.cell)}});
    std::set<QString> missing;
    const auto read = [&](const std::vector<Plot>& from, const std::vector<std::string>& elements) {
        const Values v(from);
        for (size_t k = 0; k < all.size(); ++k) {
            if (rows[k].contains("error")) continue;
            const auto found = v.of(elements[k]);
            if (found.size() == 1) fill(rows[k], found[0], kT, missing);
            else rows[k]["error"] = found.empty() ? QString("its model has no values to give") : QString("its model holds %1 transistors").arg(found.size());
        }
    };
    std::vector<std::string> elements;
    if (time.empty() && std::any_of(plots.begin(), plots.end(), [](const Plot& p) { return p.name.rfind(kDevices, 0) == 0; })) {
        for (const auto& p : all) elements.push_back(p.element);
        read(plots, elements);
    } else if (!all.empty()) {
        // a Monte Carlo sample drew each device's own spread, which a bench of one device cannot draw again
        const bool drawn = deckText.find(" seed=") != std::string::npos;
        std::ostringstream bench;
        bench << "* devices of " << design << " at the voltages of " << run << "\n" << models.str();
        int held = 0;
        for (size_t k = 0; k < all.size(); ++k) {
            const std::string tag = "op" + std::to_string(k);
            std::map<std::string, std::string> nets;
            std::ostringstream sources;
            for (const auto& [pin, net] : all[k].nets) {
                const auto v = voltages.find(lower(net));
                if (v == voltages.end()) rows[k]["error"] = QString::fromStdString("the run has no node " + net + " (run the design again)");
                else sources << "Vx" << tag << lower(pin) << " " << (nets[pin] = tag + "_" + lower(pin)) << " 0 dc " << si(v->second, 12) << "\n";
            }
            if (drawn) rows[k]["error"] = "a Monte Carlo sample: the spread each device drew cannot be repeated for it alone";
            elements.push_back("");
            if (rows[k].contains("error")) continue;
            oadb::Instance i = all[k].instance;
            i.name += "__" + tag;
            const std::string line = primitiveLine(ws, i, nets);
            elements[k] = line.substr(0, line.find(' '));
            bench << sources.str() << line << "\n";
            ++held;
        }
        if (held) {
            bench << ".options savedevices reltol=1e-6 abstol=1e-15 vntol=1e-9\n.op\n.end\n";
            const fs::path dir = fs::path(run) / (time.empty() ? "op_devices" : "op_devices_at");
            fs::create_directories(dir);
            plots = simulate(simulator, dir.string(), bench.str(), timeout).plots;
            read(plots, elements);
        }
    }
    QJsonArray devices, silent;
    for (const auto& r : rows) devices.append(r);
    for (const auto& m : missing) silent.append(m);
    out["devices"] = devices, out["not_available"] = silent;
    return out;
}

}  // namespace sim
