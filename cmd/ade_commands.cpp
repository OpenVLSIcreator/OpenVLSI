// ADE Explorer's commands: a maestro view's setup, its runs (waited for, or in the background) and their histories
#include "cmd/registry.h"
#include "cmd/run_record.h"
#include "oadb/oadb.h"
#include "sch/schematic.h"
#include "sim/ade.h"
#include "sim/analyses.h"
#include "sim/calc.h"
#include "sim/channel_eye.h"
#include "sim/device_physics.h"
#include "sim/high_sigma.h"
#include "sim/hints.h"
#include "sim/netlist.h"
#include "sim/op.h"
#include "sim/parts.h"

#include <QCoreApplication>
#include <QFile>
#include <QJsonDocument>
#include <QRegularExpression>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <stdexcept>

namespace cmd {

std::string runDirectory(Context& c, const std::string& run);  // cmd/sim_commands.cpp

namespace {

namespace fs = std::filesystem;

std::string s(const QJsonObject& a, const char* key) { return a[key].toString().toStdString(); }

const QJsonObject kLib = param("string", "library name"), kCell = param("string", "cell name"),
                  kView = param("string", "the ADE (maestro) view");
const QJsonObject kHistory = param("string", "a history: Interactive.N");

oadb::Library& maestro(Context& c, const QJsonObject& a) {
    oadb::Library& l = c.workspace.library(s(a, "library"));
    if (l.viewType(s(a, "cell"), s(a, "view")) != "maestro")
        throw std::invalid_argument(s(a, "library") + "/" + s(a, "cell") + "/" + s(a, "view") + " is not an ADE (maestro) view");
    return l;
}
std::string root(Context& c) { return fs::absolute(fs::path(c.workspace.file()).parent_path() / "simulation").string(); }
fs::path base(Context& c, const QJsonObject& a) { return fs::path(root(c)) / s(a, "library") / s(a, "cell") / s(a, "view"); }
std::string historyDir(Context& c, const QJsonObject& a) {
    static const QRegularExpression name("^Interactive\\.[0-9]+$");
    if (!name.match(a["history"].toString()).hasMatch()) throw std::invalid_argument("a history is named Interactive.N");
    const fs::path d = base(c, a) / s(a, "history");
    if (!fs::is_directory(d)) throw std::invalid_argument("no history " + s(a, "history"));
    return d.string();
}
sim::Jobs& jobs(Context& c) {
    if (!c.jobs) c.jobs = std::make_shared<sim::Jobs>();
    return *c.jobs;
}

QJsonObject setupIn(const oadb::Library& l, const std::string& cell, const std::string& view) {
    const auto t = l.prop(cell, view, "setup");
    return t ? QJsonDocument::fromJson(QByteArray::fromStdString(*t)).object() : QJsonObject();
}
void setSetup(oadb::Library& l, const std::string& cell, const std::string& view, const QJsonObject& setup) {
    sim::validateSetup(setup);
    l.setProp(cell, view, "setup", QJsonDocument(setup).toJson(QJsonDocument::Compact).toStdString());
}
QString text(const std::string& v) { return QString::fromStdString(v); }

// ---- The setup's rows: tests, corners and outputs are lists of named objects, variables an object

// A name not taken: this one, else with the next number after it (amp, amp_2, amp_3)
QString freeName(const QString& wanted, const std::set<QString>& taken) {
    if (!taken.count(wanted)) return wanted;
    static const QRegularExpression counted("^(.*)_([0-9]+)$");
    const auto m = counted.match(wanted);
    const QString base = m.hasMatch() ? m.captured(1) : wanted;
    for (int n = 2;; ++n)
        if (const QString name = base + "_" + QString::number(n); !taken.count(name)) return name;
}
std::set<QString> namesIn(const QJsonArray& rows) {
    std::set<QString> out;
    for (const auto& r : rows) out.insert(r.toObject()["name"].toString());
    return out;
}
qsizetype rowOf(const QJsonArray& rows, const QString& name, const QString& table) {
    for (qsizetype k = 0; k < rows.size(); ++k) if (rows[k].toObject()["name"] == name) return k;
    throw std::invalid_argument("the setup's " + table.toStdString() + " have no " + name.toStdString());
}
// A copy of a test after it, its outputs with it (their names are the setup's, so each takes a new one: gain, gain_<ending>), on another design when one is
// given. A test of the copy's name is made the original's copy again
QJsonObject withTestCopied(QJsonObject setup, const QString& test, const QString& to, const QString& ending, const QString& design = {}) {
    QJsonArray tests = setup["tests"].toArray(), outputs;
    const qsizetype at = rowOf(tests, test, "tests");
    QJsonObject copy = tests[at].toObject();
    copy["name"] = to, copy["enabled"] = true;
    if (!design.isEmpty()) copy["design"] = design;
    if (const auto had = namesIn(tests); had.count(to)) tests[rowOf(tests, to, "tests")] = copy;
    else tests.insert(at + 1, copy);
    for (const auto& o : setup["outputs"].toArray()) if (o.toObject()["test"] != to) outputs.append(o);
    std::set<QString> taken = namesIn(outputs);
    QJsonArray copies;
    qsizetype last = -1;
    for (qsizetype k = 0; k < outputs.size(); ++k) {
        QJsonObject o = outputs[k].toObject();
        if (o["test"] != test) continue;
        const QString name = freeName(o["name"].toString() + "_" + ending, taken);
        taken.insert(name);
        o["name"] = name, o["test"] = to;
        copies.append(o), last = k;
    }
    for (qsizetype k = 0; k < copies.size(); ++k) outputs.insert(last + 1 + k, copies[k]);
    setup["tests"] = tests, setup["outputs"] = outputs;
    return setup;
}

// ---- Test benches of a cell: the ADE tests whose design places it

struct Bench {
    std::string lib, cell, view;  // the ADE view
    QString test, design, last;   // when it last ran ("" never), as ISO text
};
// The newest run a test was in, looked for from the last history back
QString lastRan(const fs::path& histories, const QString& test) {
    std::map<int, fs::path, std::greater<int>> found;
    std::error_code e;
    for (const auto& d : fs::directory_iterator(histories, e))
        if (const std::string n = d.path().filename().string(); n.rfind("Interactive.", 0) == 0) found[std::atoi(n.c_str() + 12)] = d.path();
    for (const auto& [n, dir] : found) {
        try {
            const QJsonObject h = sim::readHistory(dir.string());
            for (const auto& p : h["points"].toArray()) if (p.toObject()["test"] == test) return h["started"].toString();
        } catch (const std::exception&) {}  // one half written, or taken away
    }
    return {};
}
std::vector<Bench> benchesOf(Context& c, const std::string& library, const std::string& cell) {
    std::vector<Bench> out;
    std::map<QString, bool> places;  // by design: it has the cell in it, and not from a layout already
    for (const auto& name : c.workspace.libraries()) {
        const oadb::Library& l = c.workspace.library(name);
        for (const auto& bench : l.cells())
            for (const auto& v : l.views(bench)) {
                if (v.type != "maestro") continue;
                for (const auto& tv : setupIn(l, bench, v.name)["tests"].toArray()) {
                    const QJsonObject t = tv.toObject();
                    const QString design = t["design"].toString();
                    if (!places.count(design)) {
                        bool here = false;
                        try {
                            const QStringList d = design.split('/');
                            for (const auto& one : sim::configInfo(c.workspace, d.value(0).toStdString(), d.value(1).toStdString(), d.value(2).toStdString()).cells)
                                if (one.lib == library && one.cell == cell && one.placed && !one.uses.empty()) here = c.workspace.library(library).viewType(cell, one.uses) == "schematic";
                        } catch (const std::exception&) {}  // a design that is not there, or cannot be read
                        places[design] = here;
                    }
                    if (places[design]) out.push_back({name, bench, v.name, t["name"].toString(), design, lastRan(fs::path(root(c)) / name / bench / v.name, t["name"].toString())});
                }
            }
    }
    std::stable_sort(out.begin(), out.end(), [](const Bench& a, const Bench& b) { return a.last > b.last; });
    return out;
}
std::string called(const Bench& b) { return b.lib + "/" + b.cell + "/" + b.view; }

// What the sources at a deck's top are made for: one that changes with time a transient over two of its periods, one with an AC magnitude a sweep; neither, an
// operating point
QJsonArray analysesFor(const std::string& deck) {
    static const QRegularExpression wave("\\b(pulse|sin|sffm|am|exp|pwl)\\s*\\(([^)]*)\\)", QRegularExpression::CaseInsensitiveOption), ac("\\bac\\s+([^\\s(]+)", QRegularExpression::CaseInsensitiveOption);
    double stop = 0;
    bool sweep = false;
    int inside = 0;
    for (const QString& line : QString::fromStdString(deck).split('\n')) {
        inside += line.startsWith(".subckt ") ? 1 : line.startsWith(".ends") ? -1 : 0;
        if (inside || line.isEmpty() || !QString("VI").contains(line[0].toUpper())) continue;
        if (const auto m = ac.match(line); m.hasMatch() && m.captured(1) != "0") sweep = true;
        const auto m = wave.match(line);
        if (!m.hasMatch()) continue;
        std::vector<double> v;  // (a design variable among them: a guess from the others, or none)
        for (const QString& w : m.captured(2).split(QRegularExpression("[\\s,]+"), Qt::SkipEmptyParts))
            try { v.push_back(sim::siNumber(w.toStdString())); } catch (const std::runtime_error&) { v.push_back(0); }
        const QString kind = m.captured(1).toLower();
        const auto at = [&](size_t k) { return k < v.size() ? v[k] : 0.0; };
        double until = 0;
        if (kind == "pulse") until = at(6) > 0 ? at(2) + 2 * at(6) : 2 * (at(2) + at(3) + at(4) + at(5));
        else if (kind == "sin" || kind == "sffm") until = at(2) > 0 ? 3 / at(2) : 0;
        else if (kind == "am") until = at(2) > 0 ? 2 / at(2) : 0;
        else if (kind == "exp") until = 2 * (at(4) + 3 * at(5));
        else if (v.size() > 2) until = 1.1 * v[(v.size() - 1) / 2 * 2];
        stop = std::max(stop, until > 0 ? until : 1e-6);
    }
    QJsonArray out;
    if (stop > 0) out.append(QJsonObject{{"type", "tran"}, {"step", QString::fromStdString(sim::si(stop / 500, 2))}, {"stop", QString::fromStdString(sim::si(stop, 3))}});
    if (sweep) out.append(QJsonObject{{"type", "ac"}, {"sweep", "dec"}, {"points", "20"}, {"start", "1"}, {"stop", "10G"}});
    if (out.isEmpty()) out.append(QJsonObject{{"type", "op"}});
    return out;
}

}  // namespace

void addAdeCommands(Registry& r) {
    r.add({"ade_setup_get", "Returns an ADE (maestro) view's setup: tests, variables, corners, outputs.",
           object({{"library", kLib}, {"cell", kCell}, {"view", kView}}),
           [](Context& c, const QJsonObject& a) {
               return QJsonValue(setupIn(maestro(c, a), s(a, "cell"), s(a, "view")));
           },
           true});
    r.add({"analysis_forms", "Every analysis ADE takes: its type, title, what it is for, and its fields in order (name, title, unit, kind, required, standard value, help, choices). "
                             "A test's analyses are {type, field: \"value\"} objects (ade_setup_set); sim/analyses.h says what each kind holds.",
           object({}), [](Context&, const QJsonObject&) { return QJsonValue(sim::analysisFormsJson()); }, true});
    r.add({"analysis_card", "The SPICE card an analysis {type, field: \"value\", ...} will run as, or what is wrong with it.",
           object({{"analysis", param("object", "as in a test's analyses")}}),
           [](Context&, const QJsonObject& a) { return QJsonValue(QString::fromStdString(sim::analysisCard(a["analysis"].toObject(), "analysis"))); }, true});
    r.add({"ade_setup_suggest", "What a new simulation of an ADE view starts with: one test named as the cell, its design the cell's schematic (or config) view, the analyses its sources are made for (a transient for one that changes with time, a sweep for one with an AC magnitude, else an operating point), and the model files its "
                                "parts come with, at their typical sections; and a Monte Carlo run of 100 samples where a model file has a section for that (mc, else mc_mismatch). notice says why there is no test (no schematic). Nothing is written: ade_setup_set does that.",
           object({{"library", kLib}, {"cell", kCell}, {"view", kView}}),
           [](Context& c, const QJsonObject& a) {
               auto& l = maestro(c, a);
               const std::string lib = s(a, "library"), cell = s(a, "cell");
               std::string design;
               for (const char* type : {"schematic", "config"})
                   for (const auto& v : l.views(cell))
                       if (design.empty() && v.type == type) design = v.name;
               if (design.empty())
                   return QJsonValue(QJsonObject{{"setup", QJsonObject()}, {"notice", QString::fromStdString(lib + "/" + cell + " has no schematic yet: draw one and open this again, or make a test of another design with Analyses…")}});
               // the model files of the parts in the design, from the cells that were placed (as the netlist itself takes them)
               std::vector<sim::Model> models;
               QJsonArray analyses{QJsonObject{{"type", "op"}}};
               try {
                   const sim::Deck d = sim::deck(c.workspace, lib, cell, design);
                   models = d.models, analyses = analysesFor(d.text);
               } catch (const std::exception&) {  // a drawing still unfinished: its own parts, not those further down
                   if (l.viewType(cell, design) == "schematic")
                       for (const auto& i : l.instances(cell, design)) {
                           const auto spice = c.workspace.library(i.lib).cellProp(i.cell, "spice");
                           for (const auto& m : QJsonDocument::fromJson(QByteArray::fromStdString(spice.value_or("{}"))).object()["models"].toArray()) {
                               const sim::Model md{m.toObject()["file"].toString().toStdString(), m.toObject()["section"].toString().toStdString()};
                               if (std::none_of(models.begin(), models.end(), [&](const sim::Model& x) { return x.file == md.file; })) models.push_back(md);
                           }
                       }
               }
               QString name = QString::fromStdString(cell).replace(QRegularExpression("[^A-Za-z0-9_]"), "_");
               if (name.isEmpty() || name[0].isDigit()) name.prepend('t');
               QJsonObject test{{"name", name}, {"design", QString::fromStdString(lib + "/" + cell + "/" + design)}, {"enabled", true}, {"analyses", analyses}};
               QJsonArray ms, mc;
               static const QRegularExpression statistics("^\\s*\\.lib\\s+(mc|mc_mismatch)\\s*$", QRegularExpression::MultilineOption | QRegularExpression::CaseInsensitiveOption);
               for (const auto& m : models) {
                   QJsonObject o{{"file", QString::fromStdString(m.file)}};
                   if (!m.section.empty()) o["section"] = QString::fromStdString(m.section);
                   ms.append(o);
                   if (QFile f(QString::fromStdString(m.file)); !m.section.empty() && f.open(QIODevice::ReadOnly)) {
                       QStringList has;
                       for (auto it = statistics.globalMatch(QString::fromUtf8(f.readAll())); it.hasNext();) has << it.next().captured(1).toLower();
                       if (!has.isEmpty()) mc.append(QJsonObject{{"file", o["file"]}, {"section", has.contains("mc") ? "mc" : "mc_mismatch"}});
                   }
               }
               if (!ms.isEmpty()) test["models"] = ms;
               QJsonObject setup{{"tests", QJsonArray{test}}};
               if (!mc.isEmpty()) setup["montecarlo"] = QJsonObject{{"samples", 100}, {"models", mc}};
               return QJsonValue(QJsonObject{{"setup", setup}, {"notice", ""}});
           },
           true});
    r.add({"analysis_names", "What an analysis's fields can name in a design (a schematic or config): its nets (0 is ground), its voltage sources, current sources and resistors by their element names, and each part's pin with its net.",
           object({{"library", kLib}, {"cell", kCell}, {"view", param("string", "a schematic, or a config naming one")}}),
           [](Context& c, const QJsonObject& a) {
               const sim::Deck d = sim::deck(c.workspace, s(a, "library"), s(a, "cell"), s(a, "view"));
               const QStringList top = QString::fromStdString(sim::configInfo(c.workspace, s(a, "library"), s(a, "cell"), s(a, "view")).top).split('/');
               QJsonArray nets, v, i, res;
               for (const auto& n : sch::extract(c.workspace, top.value(0).toStdString(), top.value(1).toStdString(), top.value(2).toStdString()).nets)
                   nets.append(n.name == "gnd!" ? QString("0") : QString::fromStdString(n.name));
               int inside = 0;
               for (const QString& line : QString::fromStdString(d.text).split('\n')) {
                   inside += line.startsWith(".subckt ") ? 1 : line.startsWith(".ends") ? -1 : 0;
                   if (inside || line.isEmpty()) continue;
                   const QString name = line.section(' ', 0, 0);
                   const QChar k = name[0].toUpper();
                   if (k == 'V') v.append(name);
                   else if (k == 'I') i.append(name);
                   else if (k == 'R') res.append(name);
               }
               QJsonArray terminals;  // every part's pin and the net on it
               for (const auto& [inst, pins] : sch::extract(c.workspace, top.value(0).toStdString(), top.value(1).toStdString(), top.value(2).toStdString()).instanceNets)
                   for (const auto& [pin, net] : pins)
                       if (net != "gnd!") terminals.append(QJsonObject{{"terminal", QString::fromStdString(inst + "." + pin)}, {"net", QString::fromStdString(net)}});
               return QJsonValue(QJsonObject{{"nets", nets}, {"vsources", v}, {"isources", i}, {"resistors", res}, {"terminals", terminals}});
           },
           true});
    const QJsonObject kVolts = param("number", "volts");
    r.add({"device_physics", "A transistor by its formulas, to learn from: at a bias and a size its threshold, region, current, gain, swing and what the drain does to its barrier (DIBL); and its curves: current over the drain's voltage "
                             "at four gate voltages and over the gate's, and the gate's capacitance, slow and fast. arch 0 is planar, 1 a fin, 2 nanosheets, 3 stacked n and p, 4 a diode. steps: how it is made.",
           object({}, {{"arch", param("integer", "0 to 4 (default 0)")}, {"vgs", kVolts}, {"vds", kVolts}, {"vbs", kVolts}, {"lgNm", param("number", "the gate's length")}, {"toxNm", param("number", "its oxide's thickness")},
                       {"naLog10", param("number", "the body's doping, as a power of ten per cm3")}, {"tempK", param("number", "kelvin")}}),
           [](Context&, const QJsonObject& a) {
               sim::DeviceParams p;
               const int arch = a["arch"].toInt(0);
               if (arch < 0 || arch > 4) throw std::invalid_argument("arch is 0 to 4");
               p.arch = static_cast<sim::DeviceArch>(arch);
               for (const auto& [key, to] : {std::pair{"vgs", &p.vgs}, {"vds", &p.vds}, {"vbs", &p.vbs}, {"lgNm", &p.lgNm}, {"toxNm", &p.toxNm}, {"naLog10", &p.naLog10}, {"tempK", &p.tempK}})
                   if (a.contains(key)) *to = a[key].toDouble();
               if (!(p.lgNm > 0 && p.toxNm > 0 && p.tempK > 0)) throw std::invalid_argument("lengths and temperature are above 0");
               QJsonObject out = sim::deviceJson(p, sim::solveDevicePhysics(p));
               const auto curve = [](double from, double to, auto&& f) {
                   QJsonArray x, y;
                   for (int k = 0; k <= 60; ++k) { const double v = from + (to - from) * k / 60; x.append(v), y.append(f(v)); }
                   return QJsonObject{{"x", x}, {"y", y}};
               };
               QJsonArray family, steps;
               for (const double vg : {0.45, 0.70, 0.95, 1.20}) {
                   QJsonObject one = curve(0, 1.5, [&](double vd) { return sim::solveDrainCurrentMa(p, vg, vd); });
                   one["vgs"] = vg;
                   family.append(one);
               }
               for (const auto& s : sim::kProcessSteps) steps.append(QJsonObject{{"title", QString::fromUtf8(s.title)}, {"about", QString::fromUtf8(s.summary)}});
               out["curves"] = QJsonObject{{"output", family}, {"transfer", curve(-0.2, 1.5, [&](double vg) { return sim::solveDrainCurrentMa(p, vg, std::max(0.05, p.vds)); })},
                                           {"slow", curve(-0.8, 1.5, [&](double vg) { return sim::solveGateCapNorm(p, vg, false); })}, {"fast", curve(-0.8, 1.5, [&](double vg) { return sim::solveGateCapNorm(p, vg, true); })}};
               out["steps"] = steps;
               return QJsonValue(out);
           },
           true});
    const QJsonObject kOf = param("number", "see the description");
    r.add({"channel_eye", "A fast link by its formulas, to learn from: at bitRateGbps through a channel that loses lossDb at half that rate, with the capacitance (pexCapFf), resistance (pexResOhm, unless enablePostRc is false) and crosstalk "
                          "(crosstalkPct) its wiring adds, into zLoadOhm: how far the eye is open before and after the wiring, in mV and ps; its jitter, delay and hits of the mask; and the waves, the line's impedance along its length, "
                          "what comes back (s11) and what gets through (s21).",
           object({}, {{"bitRateGbps", kOf}, {"lossDb", kOf}, {"pexCapFf", kOf}, {"pexResOhm", kOf}, {"crosstalkPct", kOf}, {"zLoadOhm", kOf}, {"enablePostRc", param("boolean", "count the wiring's resistance (default true)")}}),
           [](Context&, const QJsonObject& a) {
               sim::SiChannelParams p;
               for (const auto& [key, to] : {std::pair{"bitRateGbps", &p.bitRateGbps}, {"lossDb", &p.lossDbAtNyquist}, {"pexCapFf", &p.pexExtraCapFf}, {"pexResOhm", &p.pexExtraResOhm}, {"crosstalkPct", &p.crosstalkPct}, {"zLoadOhm", &p.zLoadOhm}})
                   if (a.contains(key)) *to = a[key].toDouble();
               p.enablePostRc = a["enablePostRc"].toBool(true);
               if (!(p.bitRateGbps > 0 && p.zLoadOhm > 0 && p.pexExtraCapFf >= 0 && p.pexExtraResOhm >= 0)) throw std::invalid_argument("the rate and the load are above 0, what the wiring adds is not below it");
               const sim::EyeMetrics m = sim::simulateSiChannelAndEye(p);
               const auto list = [](const std::vector<double>& v) { QJsonArray out; for (const double x : v) out.append(x); return out; };
               QJsonArray s11;
               for (const auto& z : m.s11Trace) s11.append(QJsonArray{z.real(), z.imag()});
               return QJsonValue(QJsonObject{{"bitRateGbps", p.bitRateGbps}, {"uiPs", m.uiPs}, {"preEyeHeightMv", m.preEyeHeightMv}, {"postEyeHeightMv", m.postEyeHeightMv}, {"preEyeWidthPs", m.preEyeWidthPs}, {"postEyeWidthPs", m.postEyeWidthPs},
                                             {"postTiePpPs", m.postTiePpPs}, {"postClockPs", m.postClockPs}, {"delayDeltaPs", m.delayDeltaPs}, {"preMaskHits", m.preMaskHits}, {"postMaskHits", m.postMaskHits}, {"enablePostRc", p.enablePostRc},
                                             {"waves", QJsonObject{{"time_ps", list(m.timePs)}, {"before", list(m.preWaveV)}, {"after", list(m.postWaveV)}, {"crosstalk_mv", list(m.nextNoiseMv)}}},
                                             {"along_ohm", list(m.tdrOhm)}, {"s11", s11}, {"s21_db", list(m.s21DbTrace)}, {"ghz", list(m.freqGhz)}});
           },
           true});
    r.add({"soc_budget", "A whole chip roughly, to learn from: with so many processor cores, a matrix unit of so many rows, graphics cores, a clock and a memory's bandwidth, in a process (0: 130 nm, 1: 28 nm, 2: 7 nm, 3: 3 nm), its power, "
                         "speed, area and cost, how busy its memory is, and what holds it back.",
           object({}, {{"nodeIndex", param("integer", "0 to 3 (default 0)")}, {"cpuCores", param("integer", "default 4")}, {"npuDim", param("integer", "default 16")}, {"gpuCores", param("integer", "default 4")},
                       {"clockGhz", param("number", "default 1")}, {"memBwGbs", param("number", "GB/s (default 64)")}}),
           [](Context&, const QJsonObject& a) {
               sim::PpactParams p;
               p.nodeIndex = a["nodeIndex"].toInt(p.nodeIndex), p.cpuCores = a["cpuCores"].toInt(p.cpuCores), p.npuDim = a["npuDim"].toInt(p.npuDim), p.gpuCores = a["gpuCores"].toInt(p.gpuCores);
               p.clockGhz = a["clockGhz"].toDouble(p.clockGhz), p.memBwGbs = a["memBwGbs"].toDouble(p.memBwGbs);
               return QJsonValue(sim::ppactJson(sim::solveSocPpact(p)));
           },
           true});
    r.add({"part_parameters", "analogLib's sources and parts: each one's title, what it is, and its parameters (name, title, unit, kind, standard value, a sentence, choices); wave says it changes with time.",
           object({}, {{"cell", param("string", "one of them (default: all)")}}),
           [](Context&, const QJsonObject& a) {
               QJsonArray out;
               for (const auto& p : sim::parts()) {
                   if (a.contains("cell") && s(a, "cell") != p.cell) continue;
                   QJsonArray params = sim::partForm(p)["fields"].toArray();
                   for (qsizetype k = 0; k < params.size(); ++k) {
                       QJsonObject f = params[k].toObject();
                       f["standard"] = p.parameters[(size_t)k].standard;
                       params[k] = f;
                   }
                   out.append(QJsonObject{{"cell", p.cell}, {"title", p.title}, {"about", p.about}, {"wave", *p.wave != 0}, {"parameters", params}});
               }
               if (out.isEmpty()) throw std::invalid_argument("analogLib has no part " + s(a, "cell") + " (part_parameters lists them)");
               return QJsonValue(out);
           },
           true});
    r.add({"part_wave", "A time source's value against time with these parameters (the standard ones for those not given), by the simulator's own formula: {t: [s], v: [V or A]}.",
           object({{"cell", param("string", "vsin, vpulse, vpwl, vexp, vam, vfm, vbit or their current twins")}},
                  {{"params", param("object", "name: \"value\"")}, {"stop", param("string", "up to this time (default: a span that shows the wave)")}}),
           [](Context&, const QJsonObject& a) {
               std::map<std::string, std::string> p;
               const QJsonObject given = a["params"].toObject();
               for (auto it = given.begin(); it != given.end(); ++it) p[it.key().toStdString()] = it.value().toString().toStdString();
               const sim::SourceWave w = sim::partWave(s(a, "cell"), p, a.contains("stop") ? sim::siNumber(s(a, "stop")) : 0, 2000);
               QJsonArray t, v;
               for (const double x : w.t) t.append(x);
               for (const double x : w.v) v.append(x);
               return QJsonValue(QJsonObject{{"t", t}, {"v", v}});
           },
           true});
    // a run's operating point for a design: the run given, or the last one of that design
    const QJsonObject kDesignView = param("string", "a schematic, or a config naming one"), kRunDir = param("string", "a run directory (simulate's, or an ADE point's dir; default: the design's last)"),
                      kTime = param("string", "a time of the run's transient (default: its operating point)");
    const auto opOf = [](Context& c, const QJsonObject& a) {
        const std::string lib = s(a, "library"), cell = s(a, "cell"), view = s(a, "view");
        std::string run;
        if (a.contains("run")) run = runDirectory(c, s(a, "run"));
        else if (run = sim::lastRun(c.workspace, lib, cell, view, root(c), a.contains("time")); run.empty())
            throw std::invalid_argument("no run of " + lib + "/" + cell + "/" + view + " with " + (a.contains("time") ? "a transient" : "an operating point") + " yet: simulate it first (ADE: the analysis " + (a.contains("time") ? "tran" : "op") + ")");
        return sim::operatingPoint(c.workspace, lib, cell, view, run, a["time"].toString().toStdString(), s(a, "instance"), c.simulator, std::chrono::seconds(600));
    };
    const QJsonObject kPlace = param("string", "a place in the design, X1/X2 by instance names (op_places finds them): only what is in that schematic, by its own names (default: the whole design, by the names from its top)");
    r.add({"op_points", "A design's operating point from a run of it: {nodes, currents (of sources), devices, stale (the design has changed since the run)}. A transistor, at any depth, as the simulator gives it: "
                        "id, vgs, vds, vbs, vth, vdsat and vov (vgs - vth), signed (a p device's are negative); region: off (more than 10 kT/q below threshold), weak (below threshold), linear (|vds| below vdsat), saturation; "
                        "gm, gds, gmb, gm_id (gm over |id|) and capacitances (cgg, cgs, cgd, cgb, cdd, css, cdb, csb), of its terminals. A bipolar one: ic, ib, vbe, vce, beta, gm, go, gpi. "
                        "not_available: what some device's model does not say.",
           object({{"library", kLib}, {"cell", kCell}, {"view", kDesignView}}, {{"run", kRunDir}, {"time", kTime}, {"instance", kPlace}}),
           [opOf](Context& c, const QJsonObject& a) { return QJsonValue(opOf(c, a)); }, true});
    r.add({"op_places", "Where a schematic is in the last run that holds it: [{library, cell, view (the design simulated), run, instance (X1/X2; empty: it is the design itself)}]. op_points takes one of them.",
           object({{"library", kLib}, {"cell", kCell}, {"view", kView}}, {{"transient", param("boolean", "a run with a transient (default: with an operating point)")}}),
           [](Context& c, const QJsonObject& a) { return QJsonValue(sim::places(c.workspace, s(a, "library"), s(a, "cell"), s(a, "view"), root(c), a["transient"].toBool())); }, true});
    static const std::vector<const char*> kColumns = {"region", "id", "vgs", "vds", "vbs", "vth", "vov", "vdsat", "gm", "gds", "gmb", "gm_id", "cgg", "cgs", "cgd", "cgb", "cdd", "css", "cdb", "csb",
                                                      "ic", "ib", "vbe", "vce", "beta", "go", "gpi"};
    r.add({"op_table", "The transistors' operating points (as op_points) as CSV: name, cell, region, id, vgs, vds, vbs, vth, vov, vdsat, gm, gds, gmb, gm_id, the capacitances, a bipolar transistor's ic, ib, vbe, vce, beta, go, gpi, "
                       "and a note; written to a file when one is named (relative to the workspace's folder).",
           object({{"library", kLib}, {"cell", kCell}, {"view", kDesignView}}, {{"run", kRunDir}, {"time", kTime}, {"instance", kPlace}, {"file", param("string", "a .csv file to write")}}),
           [opOf](Context& c, const QJsonObject& a) {
               const QJsonObject op = opOf(c, a);
               QString csv = "name,cell";
               for (const char* k : kColumns) csv += QString(",") + k;
               csv += ",note\n";
               for (const auto& v : op["devices"].toArray()) {
                   const QJsonObject d = v.toObject();
                   csv += d["name"].toString() + "," + d["cell"].toString();
                   for (const char* k : kColumns) csv += "," + (d[k].isDouble() ? QString::number(d[k].toDouble(), 'g', 9) : d[k].toString());
                   csv += ",\"" + d["error"].toString().replace('"', '\'') + "\"\n";
               }
               if (a.contains("file")) {
                   const fs::path file = fs::absolute(fs::path(c.workspace.file())).parent_path() / s(a, "file");
                   std::ofstream out(file, std::ios::binary);
                   out << csv.toStdString();
                   if (!out.flush()) throw std::runtime_error("cannot write " + file.string());
               }
               return QJsonValue(csv);
           },
           true});
    r.add({"run_hints", "What went wrong with a run, in plain words, and what to try: [{kind (no_dc_path, one_terminal, source_loop, singular, no_convergence, time_step, missing_model), title, text, nodes, "
                        "option: {name, value} where one of the test's options is the thing to try}]. A run that succeeded may have hints too: a node with no DC path gives numbers that mean nothing.",
           object({{"run", param("string", "a run directory under simulation/ (simulate's, or an ADE point's dir), whether it succeeded or failed")}}),
           [](Context& c, const QJsonObject& a) {
               std::error_code e;
               const fs::path base = fs::weakly_canonical(fs::path(root(c)), e), dir = fs::weakly_canonical(fs::path(s(a, "run")), e);
               const auto [r, d] = std::mismatch(base.begin(), base.end(), dir.begin(), dir.end());
               if (e || r != base.end() || !fs::is_regular_file(dir / "input.cir")) throw std::invalid_argument("no run '" + s(a, "run") + "' under " + base.string());
               const auto slurp = [&](const char* name) {
                   std::ifstream in(dir / name, std::ios::binary);
                   return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
               };
               return QJsonValue(sim::hints(slurp("log.txt"), slurp("input.cir")));
           },
           true});
    r.add({"ade_setup_set", "Replaces an ADE view's setup (validated first; one undo step). See sim/ade.h for its fields.",
           object({{"library", kLib}, {"cell", kCell}, {"view", kView}, {"setup", param("object", "the whole setup")}}),
           [](Context& c, const QJsonObject& a) {
               setSetup(maestro(c, a), s(a, "cell"), s(a, "view"), a["setup"].toObject());
               return a["setup"];
           }});
    // ---- One row of a setup's tables
    const auto tableOf = [](std::initializer_list<const char*> of) {
        QJsonArray names;
        for (const char* n : of) names.append(n);
        return QJsonObject{{"type", "string"}, {"enum", names}, {"description", "which of the setup's tables"}};
    };
    const QJsonObject kRow = param("string", "the row's name");
    r.add({"ade_row_copy", "Copies a test, variable, corner or output of an ADE view's setup, after it; returns the copy's name. A test takes its outputs along and keeps its models, options and variables: "
                           "with design, that is the same test on another schematic or config.",
           object({{"library", kLib}, {"cell", kCell}, {"view", kView}, {"table", tableOf({"tests", "variables", "corners", "outputs"})}, {"name", kRow}},
                  {{"to", param("string", "the copy's name (default: the next free one, as amp_2)")}, {"design", param("string", "a test's: the copy's design, lib/cell/view")}}),
           [](Context& c, const QJsonObject& a) {
               auto& l = maestro(c, a);
               QJsonObject setup = setupIn(l, s(a, "cell"), s(a, "view"));
               const QString table = a["table"].toString(), name = a["name"].toString();
               if (a.contains("design") && table != "tests") throw std::invalid_argument("only a test has a design");
               QJsonArray rows = setup[table].toArray();
               std::set<QString> taken = namesIn(rows);
               if (table == "variables") for (const QString& k : setup[table].toObject().keys()) taken.insert(k);
               if (!taken.count(name)) throw std::invalid_argument("the setup's " + table.toStdString() + " have no " + s(a, "name"));
               const QString to = a.contains("to") ? a["to"].toString() : freeName(name, taken);
               if (taken.count(to)) throw std::invalid_argument("there is a " + to.toStdString() + " already among the setup's " + table.toStdString());
               if (table == "tests") setup = withTestCopied(setup, name, to, to.startsWith(name + "_") ? to.mid(name.size() + 1) : to, a["design"].toString());
               else if (table == "variables") {
                   QJsonObject all = setup[table].toObject();
                   all[to] = all.value(name);
                   setup[table] = all;
               } else {
                   const qsizetype at = rowOf(rows, name, table);
                   QJsonObject copy = rows[at].toObject();
                   copy["name"] = to;
                   rows.insert(at + 1, copy);
                   setup[table] = rows;
               }
               l.change("copy " + s(a, "name"), [&] { setSetup(l, s(a, "cell"), s(a, "view"), setup); });
               return QJsonValue(to);
           }});
    r.add({"ade_row_delete", "Deletes a test, variable, corner or output of an ADE view's setup; edit_undo brings it back. A test that outputs measure is refused, unless they go with it.",
           object({{"library", kLib}, {"cell", kCell}, {"view", kView}, {"table", tableOf({"tests", "variables", "corners", "outputs"})}, {"name", kRow}}, {{"outputs", param("boolean", "a test's outputs too")}}),
           [](Context& c, const QJsonObject& a) {
               auto& l = maestro(c, a);
               QJsonObject setup = setupIn(l, s(a, "cell"), s(a, "view"));
               const QString table = a["table"].toString(), name = a["name"].toString();
               if (table == "variables") {
                   QJsonObject all = setup[table].toObject();
                   if (!all.contains(name)) throw std::invalid_argument("the setup's variables have no " + s(a, "name"));
                   all.remove(name);
                   setup[table] = all;
               } else {
                   QJsonArray rows = setup[table].toArray(), left;
                   rows.removeAt(rowOf(rows, name, table));
                   setup[table] = rows;
                   if (table == "tests") {
                       QStringList measured;
                       for (const auto& o : setup["outputs"].toArray())
                           if (o.toObject()["test"] == name) measured << o.toObject()["name"].toString();
                           else left.append(o);
                       if (!measured.isEmpty() && !a["outputs"].toBool()) throw std::invalid_argument("outputs still measure " + s(a, "name") + " (" + measured.join(", ").toStdString() + "): give outputs true to delete them with it");
                       setup["outputs"] = left;
                   }
               }
               l.change("delete " + s(a, "name"), [&] { setSetup(l, s(a, "cell"), s(a, "view"), setup); });
               return QJsonValue(true);
           }});
    r.add({"ade_row_enable", "Turns a test or a corner of an ADE view's setup on or off: one that is off is kept, and does not run.",
           object({{"library", kLib}, {"cell", kCell}, {"view", kView}, {"table", tableOf({"tests", "corners"})}, {"name", kRow}, {"on", param("boolean", "whether it runs")}}),
           [](Context& c, const QJsonObject& a) {
               auto& l = maestro(c, a);
               QJsonObject setup = setupIn(l, s(a, "cell"), s(a, "view"));
               QJsonArray rows = setup[a["table"].toString()].toArray();
               const qsizetype at = rowOf(rows, a["name"].toString(), a["table"].toString());
               QJsonObject row = rows[at].toObject();
               row["enabled"] = a["on"];
               rows[at] = row;
               setup[a["table"].toString()] = rows;
               l.change("turn " + s(a, "name") + (a["on"].toBool() ? " on" : " off"), [&] { setSetup(l, s(a, "cell"), s(a, "view"), setup); });
               return a["on"];
           }});
    r.add({"ade_row_move", "Moves a test, corner or output of an ADE view's setup up or down its table (tests run, and results show, in that order); returns its place, from 0. Variables are kept by name.",
           object({{"library", kLib}, {"cell", kCell}, {"view", kView}, {"table", tableOf({"tests", "corners", "outputs"})}, {"name", kRow}, {"by", param("integer", "rows down; below 0, up")}}),
           [](Context& c, const QJsonObject& a) {
               auto& l = maestro(c, a);
               QJsonObject setup = setupIn(l, s(a, "cell"), s(a, "view"));
               QJsonArray rows = setup[a["table"].toString()].toArray();
               const qsizetype at = rowOf(rows, a["name"].toString(), a["table"].toString()), to = at + a["by"].toInt();
               if (to < 0 || to >= rows.size()) throw std::invalid_argument(s(a, "name") + " is " + (at == 0 && to < 0 ? "the first" : at == rows.size() - 1 && to > at ? "the last" : "row " + std::to_string(at + 1) + " of " + std::to_string(rows.size())) + " already");
               rows.insert(to, rows.takeAt(at));
               setup[a["table"].toString()] = rows;
               if (to != at) l.change("move " + s(a, "name"), [&] { setSetup(l, s(a, "cell"), s(a, "view"), setup); });
               return QJsonValue((int)to);
           }});
    const QJsonObject kTests{{"type", "array"}, {"description", "only these tests, ticked or not (default: those that are on)"}, {"items", QJsonObject{{"type", "string"}}}};
    // A run of a setup, waited for or in the background
    const auto start = [](Context& c, const std::string& lib, const std::string& cell, const std::string& view, const QJsonObject& a, const QStringList& tests) {
        const int timeout = a.contains("timeout") ? a["timeout"].toInt() : 600;
        if (timeout <= 0) throw std::invalid_argument("timeout: a positive number of seconds");
        auto job = std::make_shared<sim::Job>(sim::prepare(c.workspace, lib, cell, view, root(c), a.contains("mode") ? s(a, "mode") : "corners", tests));
        if (!a.contains("wait") || a["wait"].toBool()) return sim::execute(*job, c.simulator, std::chrono::seconds(timeout), nullptr);
        jobs(c).start(job->dir, [job, sim = c.simulator, timeout](const std::atomic<bool>& cancel) {
            try {
                sim::execute(*job, sim, std::chrono::seconds(timeout), &cancel);
            } catch (const std::exception&) {  // a history it could not write: what is on disk stays the record
            }
        });
        return QJsonObject{{"name", job->name}, {"status", "running"}, {"points", (int)job->points.size()}};
    };
    r.add({"ade_run", "Runs an ADE view's setup on TreeSPICE: every enabled test, corner and sweep point. Waits and returns the "
                      "history, or with wait false starts it in the background and returns its name (poll ade_history_get).",
           object({{"library", kLib}, {"cell", kCell}, {"view", kView}},
                  {{"wait", param("boolean", "wait for the results (default true)")}, {"timeout", param("integer", "seconds per point (default 600)")},
                   {"tests", kTests},
                   {"mode", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"corners", "montecarlo"}},
                                        {"description", "corners (the corners and sweeps; the default) or montecarlo (the setup's montecarlo section)"}}}}),
           [start](Context& c, const QJsonObject& a) {
               maestro(c, a);
               QStringList tests;
               for (const auto& t : a["tests"].toArray()) tests << t.toString();
               return QJsonValue(start(c, s(a, "library"), s(a, "cell"), s(a, "view"), a, tests));
           },
           true});
    r.add({"ade_high_sigma", "How often an output misses its spec under the setup's Monte Carlo section when that is rare, a part in a million or a billion: importance sampling about the likeliest failing points, "
                             "each sample counted by how likely it is in truth. Returns the probability with its 95 % interval, as sigmas, the runs it took (some 3,000), and the random draws of the likeliest "
                             "failing sample, whose run is kept. A sample that gives no value counts as a failure. The spec's own min and max are what fails.",
           object({{"library", kLib}, {"cell", kCell}, {"view", kView}, {"output", param("string", "the output's name; it needs a min or a max")}},
                  {{"samples", param("integer", "of the last round, the one that counts (default 1000: within about 15 %)")}, {"seed", param("integer", "of the random numbers (default 1)")},
                   {"timeout", param("integer", "seconds per simulation (default 600)")},
                   {"wait", param("boolean", "wait for it (default true); false starts it in the background (ade_high_sigma_result, jobs_list, job_stop)")}}),
           [](Context& c, const QJsonObject& a) {
               maestro(c, a);
               const int samples = a["samples"].toInt(1000), seed = a["seed"].toInt(1), timeout = a["timeout"].toInt(600);
               if (samples < 100 || samples > 1000000) throw std::invalid_argument("samples is 100 to 1,000,000");
               if (seed < 1 || timeout < 1) throw std::invalid_argument("seed and timeout are positive whole numbers");
               auto job = std::make_shared<sim::Job>(sim::prepareHighSigma(c.workspace, s(a, "library"), s(a, "cell"), s(a, "view"), s(a, "output")));
               const auto [dir, n] = numberedDirectory(base(c, a), "HighSigma.");
               auto record = std::make_shared<RunRecord>(RunRecord{dir, "high_sigma.log", QJsonObject{{"kind", "high_sigma"}, {"name", "HighSigma." + QString::number(n)}, {"output", a["output"]}, {"state", "running"},
                                                                                                    {"pid", QCoreApplication::applicationPid()}, {"started", RunRecord::now()}, {"dir", QString::fromStdString(dir.string())}}});
               const QJsonObject o = job->setup["outputs"].toArray()[0].toObject();
               for (const char* k : {"min", "max"}) if (!o[k].toString().isEmpty()) record->rec[k] = o[k];
               record->write();
               const auto work = [job, record, samples, seed, timeout, simulator = c.simulator](const std::atomic<bool>* cancel) {
                   record->cancel = cancel;
                   try {
                       sim::HighSigmaOptions options;
                       options.samples = samples, options.seed = unsigned(seed), options.cancel = cancel;
                       options.say = [&](const std::string& what) { record->stage(what); };
                       const QJsonObject result = sim::runHighSigma(*job, record->dir.string(), simulator, std::chrono::seconds(timeout), options);
                       for (auto it = result.begin(); it != result.end(); ++it) record->rec[it.key()] = it.value();
                       record->finish("done");
                   } catch (const std::exception& e) {
                       record->finish(record->stopped() ? "stopped" : "failed", record->stopped() ? "" : e.what());
                   }
                   std::error_code ec;
                   fs::remove_all(record->dir / "samples", ec);
               };
               if (a["wait"].toBool(true)) {
                   work(nullptr);
                   if (record->rec["state"] != "done") throw std::runtime_error(record->rec["error"].toString().toStdString());
                   return QJsonValue(record->rec);
               }
               jobs(c).start(dir.string(), [work](const std::atomic<bool>& cancel) { work(&cancel); });
               return QJsonValue(record->rec);
           },
           true});
    r.add({"ade_high_sigma_result", "A high-sigma run's record: its state and, once done, what ade_high_sigma returned.",
           object({{"library", kLib}, {"cell", kCell}, {"view", kView}, {"run", param("string", "HighSigma.N")}}),
           [](Context& c, const QJsonObject& a) {
               static const QRegularExpression name("^HighSigma\\.[0-9]+$");
               if (!name.match(a["run"].toString()).hasMatch()) throw std::invalid_argument("a high-sigma run is named HighSigma.N");
               std::ifstream f(base(c, a) / s(a, "run") / "run.json");
               if (!f) throw std::invalid_argument("no run " + s(a, "run"));
               const std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
               return QJsonValue(QJsonDocument::fromJson(QByteArray::fromStdString(text)).object());
           },
           true});
    r.add({"ade_stop", "Stops a background ADE run; its unfinished points are marked stopped.",
           object({{"library", kLib}, {"cell", kCell}, {"view", kView}, {"history", kHistory}}),
           [](Context& c, const QJsonObject& a) { return QJsonValue(jobs(c).cancel(historyDir(c, a))); }, true});
    r.add({"ade_history_list", "Lists an ADE view's histories, oldest first.", object({{"library", kLib}, {"cell", kCell}, {"view", kView}}),
           [](Context& c, const QJsonObject& a) {
               maestro(c, a);
               std::vector<int> ns;
               if (fs::is_directory(base(c, a)))
                   for (const auto& e : fs::directory_iterator(base(c, a))) {
                       const std::string n = e.path().filename().string();
                       if (e.is_directory() && n.rfind("Interactive.", 0) == 0) ns.push_back(std::atoi(n.c_str() + 12));
                   }
               std::sort(ns.begin(), ns.end());
               QJsonArray out;
               for (int n : ns) out.append("Interactive." + QString::number(n));
               return QJsonValue(out);
           },
           true});
    r.add({"ade_run_plan", "Runs several runs in order (each its own history: corners, then montecarlo, say); waits and returns the "
                           "histories, or with wait false runs them in the background and returns their names.",
           object({{"library", kLib}, {"cell", kCell}, {"view", kView},
                   {"modes", QJsonObject{{"type", "array"}, {"description", "the runs, in order"},
                                         {"items", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"corners", "montecarlo"}}}}}}},
                  {{"wait", param("boolean", "wait for the results (default true)")}, {"timeout", param("integer", "seconds per point (default 600)")}}),
           [](Context& c, const QJsonObject& a) {
               maestro(c, a);
               const int timeout = a.contains("timeout") ? a["timeout"].toInt() : 600;
               if (timeout <= 0) throw std::invalid_argument("timeout: a positive number of seconds");
               if (a["modes"].toArray().isEmpty()) throw std::invalid_argument("modes: at least one run");
               // every run prepared first (the database's thread), so a bad setup fails before anything runs
               auto runs = std::make_shared<std::vector<sim::Job>>();
               try {
                   for (const auto& m : a["modes"].toArray())
                       runs->push_back(sim::prepare(c.workspace, s(a, "library"), s(a, "cell"), s(a, "view"), root(c), m.toString().toStdString()));
               } catch (const std::exception& e) {  // the runs already prepared will not run: their histories say so
                   for (const auto& j : *runs) sim::abandon(j, std::string("the run plan stopped before it started: ") + e.what());
                   throw;
               }
               QJsonArray out;
               if (!a.contains("wait") || a["wait"].toBool()) {
                   for (const auto& j : *runs) out.append(sim::execute(j, c.simulator, std::chrono::seconds(timeout), nullptr));
                   return QJsonValue(out);
               }
               for (const auto& j : *runs) out.append(QJsonObject{{"name", j.name}, {"status", "running"}, {"points", (int)j.points.size()}});
               jobs(c).start(runs->front().dir, [runs, sim = c.simulator, timeout](const std::atomic<bool>& cancel) {
                   for (const auto& j : *runs) {
                       try {
                           sim::execute(j, sim, std::chrono::seconds(timeout), &cancel);
                       } catch (const std::exception&) {  // a history it could not write: what is on disk stays the record
                       }
                   }
               });
               return QJsonValue(out);
           },
           true});
    r.add({"ade_summary", "Assembler's summary of a history: per output its range, its spec's pass count and the worst point (with "
                          "its parameters and margin); per test the points passing every spec; a Monte Carlo history's yields.",
           object({{"library", kLib}, {"cell", kCell}, {"view", kView}, {"history", kHistory}}),
           [](Context& c, const QJsonObject& a) { return QJsonValue(sim::summary(sim::readHistory(historyDir(c, a)))); }, true});
    const auto compared = [](Context& c, const QJsonObject& a) {
        QJsonObject other = a;
        other["history"] = a["against"];
        QJsonObject one = sim::readHistory(historyDir(c, a)), two = sim::readHistory(historyDir(c, other));
        const QString test = a["test"].toString(), against = a["against_test"].toString(test);
        if (!against.isEmpty() && test.isEmpty()) throw std::invalid_argument("against_test needs test: the one compared with it");
        if (!test.isEmpty()) one = sim::ofTest(one, test, two, against), two = sim::ofTest(two, against, two, against);
        return sim::compare(one, two);
    };
    r.add({"ade_compare", "Compares a history against another, point by point: each output in both (a, b), its change a - b (above 0: more in history than in against) and that as a share of b, whether each met its spec, "
                          "with spec saying now fails or now passes where they differ, and the points only one has. With test and against_test it compares one test with another, of one history or of two: outputs of the same expression are the same output.",
           object({{"library", kLib}, {"cell", kCell}, {"view", kView}, {"history", kHistory}, {"against", kHistory}},
                  {{"test", param("string", "only this test of history")}, {"against_test", param("string", "the test of against to hold it to (default: the same)")}}),
           [compared](Context& c, const QJsonObject& a) { return QJsonValue(compared(c, a)); },
           true});
    r.add({"ade_benches", "The test benches of a cell: every ADE test whose design has the cell in it by its schematic, the last simulated first: [{library, cell, view (the ADE view), test, design, last (when it ran, or \"\")}].",
           object({{"library", kLib}, {"cell", param("string", "the cell under test")}}),
           [](Context& c, const QJsonObject& a) {
               QJsonArray out;
               for (const Bench& b : benchesOf(c, s(a, "library"), s(a, "cell")))
                   out.append(QJsonObject{{"library", text(b.lib)}, {"cell", text(b.cell)}, {"view", text(b.view)}, {"test", b.test}, {"design", b.design}, {"last", b.last}});
               return QJsonValue(out);
           },
           true});
    r.add({"ade_layout_compare", "Simulates a cell as laid out beside its schematic, on a test bench it has: a config view that takes the cell from its extracted view (verify_extract), a copy of the bench's test on that config, "
                                 "both run, and compared. A second call makes no second config or test: it makes the copy the original's again. Returns {bench, test, copy, config, made (what was made, in words), history, comparison (once run)}.",
           object({{"library", kLib}, {"cell", param("string", "the cell that was extracted")}},
                  {{"extracted", param("string", "its extracted view (default: extracted, or the only one)")}, {"bench", param("string", "the ADE view, lib/cell/view (default: the bench last simulated: ade_benches)")},
                   {"test", param("string", "the test there")}, {"wait", param("boolean", "wait for the results (default true)")}, {"timeout", param("integer", "seconds per point (default 600)")}}),
           [start, compared](Context& c, const QJsonObject& a) {
               const std::string library = s(a, "library"), cell = s(a, "cell"), named = library + "/" + cell;
               QStringList layouts;
               for (const auto& v : c.workspace.library(library).views(cell)) if (v.type == "extracted") layouts << text(v.name);
               if (layouts.isEmpty()) throw std::invalid_argument(cell + " has no extracted view: compare its layout with its schematic (LVS), then Extract");
               const QString view = a.contains("extracted") ? a["extracted"].toString() : layouts.contains("extracted") ? "extracted" : layouts.size() == 1 ? layouts[0] : QString();
               if (!layouts.contains(view)) throw std::invalid_argument((view.isEmpty() ? cell + " has several extracted views" : cell + " has no extracted view " + view.toStdString()) + ": give one of " + layouts.join(", ").toStdString());

               std::vector<Bench> all = benchesOf(c, library, cell);
               if (all.empty()) throw std::invalid_argument("no test bench has " + named + " in it: draw a schematic that places its symbol, with its supplies and inputs, and set up a simulation of it");
               std::string known;
               for (const Bench& b : all) known += (known.empty() ? "" : ", ") + called(b) + " " + b.test.toStdString();
               all.erase(std::remove_if(all.begin(), all.end(), [&](const Bench& b) { return (a.contains("bench") && called(b) != s(a, "bench")) || (a.contains("test") && b.test != a["test"].toString()); }), all.end());
               if (all.empty()) throw std::invalid_argument("that is no test bench of " + named + "; there are: " + known);
               const Bench& bench = all.front();

               // The config: the design as the test has it, but for this one cell
               const QStringList d = bench.design.split('/');
               const std::string dl = d[0].toStdString(), dc = d[1].toStdString(), dv = d[2].toStdString();
               oadb::Library &designs = c.workspace.library(dl), &setups = c.workspace.library(bench.lib);
               const sim::ConfigInfo was = sim::configInfo(c.workspace, dl, dc, dv);
               const auto json = [](const QJsonValue& v) {
                   const QByteArray j = QJsonDocument(QJsonArray{v}).toJson(QJsonDocument::Compact);
                   return j.mid(1, j.size() - 2).toStdString();
               };
               QJsonArray list;
               for (const auto& v : was.viewList) list.append(text(v));
               QJsonObject bindings, instances;
               for (const auto& [k, v] : was.bindings) bindings[text(k)] = text(v);
               for (const auto& [path, v] : was.instances) {  // one bound by itself, ahead of its cell: when it is of this cell, to the layout too
                   QStringList at = text(was.top).split('/');
                   for (const QString& name : text(path).split('/'))
                       for (const auto& i : sch::instances(c.workspace.library(at[0].toStdString()), at[1].toStdString(), at[2].toStdString()))
                           if (text(i.name) == name) {
                               at = {text(i.lib), text(i.cell), "schematic"};
                               for (const auto& one : was.cells) if (one.lib == i.lib && one.cell == i.cell && one.uses != "spice" && !one.uses.empty()) at[2] = text(one.uses);
                               break;
                           }
                   instances[text(path)] = at[0] + "/" + at[1] == text(named) ? view : text(v);
               }
               bindings[text(named)] = view;
               const std::vector<std::pair<const char*, std::string>> props = {{"top", json(text(was.top))}, {"viewList", json(list)}, {"bindings", json(bindings)}, {"instances", json(instances)}};
               std::set<QString> taken;
               std::string config;
               const QString wanted = (designs.viewType(dc, dv) == "config" ? text(dv) + "_" : QString()) + text(cell) + "_" + view;
               for (const auto& v : designs.views(dc)) {
                   const auto top = v.type == "config" ? designs.prop(dc, v.name, "top") : std::nullopt;
                   if ((text(v.name) == wanted || text(v.name).startsWith(wanted + "_")) && top && *top == props[0].second && v.name != dv) config = config.empty() ? v.name : config;
                   taken.insert(text(v.name));
               }
               const bool newConfig = config.empty();
               if (newConfig) config = freeName(wanted, taken).toStdString();
               const std::string at = dl + "/" + dc + "/" + config;

               QJsonArray made;
               QString copy;
               setups.change("simulate " + cell + " as laid out", [&] {
                   bool changed = newConfig;
                   designs.change("config " + dc + "/" + config, [&] {
                       if (newConfig) designs.createView(dc, config, "config");
                       for (const auto& [key, value] : props)
                           if (designs.prop(dc, config, key) != value) designs.setProp(dc, config, key, value), changed = true;
                       sim::deck(c.workspace, dl, dc, config);  // it has to netlist: else nothing is made
                   });
                   if (changed) made.append((newConfig ? "Config " : "Updated config ") + text(at) + ": the design of " + bench.test + ", with " + text(cell) + " from its " + view + " view");
                   const QJsonObject setup = setupIn(setups, bench.cell, bench.view);
                   for (const auto& t : setup["tests"].toArray()) if (t.toObject()["design"] == text(at)) copy = copy.isEmpty() ? t.toObject()["name"].toString() : copy;
                   const bool newTest = copy.isEmpty();
                   if (newTest) copy = freeName(bench.test + "_" + view, namesIn(setup["tests"].toArray()));
                   const QJsonObject with = withTestCopied(setup, bench.test, copy, view, text(at));
                   if (with == setup) return;
                   setSetup(setups, bench.cell, bench.view, with);
                   made.append((newTest ? "Test " : "Updated test ") + copy + " in " + text(called(bench)) + ": " + bench.test + " on that config, with its outputs");
               });
               const QJsonObject run = start(c, bench.lib, bench.cell, bench.view, a, {bench.test, copy});
               QJsonObject out{{"bench", text(called(bench))}, {"test", bench.test}, {"copy", copy}, {"config", text(at)}, {"made", made}, {"history", run["name"]}};
               if (run["status"] != "running")
                   out["comparison"] = compared(c, {{"library", text(bench.lib)}, {"cell", text(bench.cell)}, {"view", text(bench.view)}, {"history", run["name"]}, {"against", run["name"]}, {"test", copy}, {"against_test", bench.test}});
               return QJsonValue(out);
           }});
    r.add({"ade_history_get", "Returns a history: its status, and each point's corner, variables, status, run directory and outputs "
                              "(value, pass).",
           object({{"library", kLib}, {"cell", kCell}, {"view", kView}, {"history", kHistory}}),
           [](Context& c, const QJsonObject& a) { return QJsonValue(sim::readHistory(historyDir(c, a))); }, true});
}

}  // namespace cmd
