// The way from a finished chip to the files a shuttle run takes: a checklist read from real reports, and a folder to hand in. What a shuttle asks for is a
// file (shuttles/*.json, docs/shuttles.md), found as process kits are; a project's own facts are kept beside the workspace. Nothing is sent anywhere.
#include "cmd/registry.h"
#include "cmd/run_record.h"
#include "flow/rtl_flow.h"
#include "layout/flatten.h"
#include "layout/gds.h"
#include "layout/tech.h"
#include "oadb/oadb.h"
#include "sch/schematic.h"

#include <QCryptographicHash>
#include <QDate>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QXmlStreamReader>

#include <cerrno>
#include <cmath>
#include <csignal>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>

namespace cmd {

namespace {

namespace fs = std::filesystem;
using namespace acutesim::compute::orchestration;
using layout::Box;
using layout::LayerKey;

QString q(const std::string& text) { return QString::fromStdString(text); }
std::string s(const QJsonObject& a, const char* key) { return a[key].toString().toStdString(); }
fs::path base(Context& c) { return fs::absolute(fs::path(c.workspace.file()).parent_path()); }
QStringList strings(const QJsonValue& v) { QStringList l; for (const auto& e : v.toArray()) l << e.toString(); return l; }
QString few(const QStringList& all, int most = 8) { return all.mid(0, most).join(", ") + (all.size() > most ? QString(" and %1 more").arg(all.size() - most) : QString()); }
QString length(double um) { return QString::number(um, 'f', 3).remove(QRegularExpression("\\.?0+$")); }

[[noreturn]] void refuse(const QString& why) { throw std::invalid_argument(why.toStdString()); }

QJsonObject readJson(const fs::path& file) {
    QFile f(q(file.string()));
    if (!f.open(QIODevice::ReadOnly)) throw std::runtime_error("cannot read " + file.string());
    QJsonParseError e;
    const QByteArray text = f.readAll();
    const QJsonDocument d = QJsonDocument::fromJson(text, &e);
    if (e.error != QJsonParseError::NoError) throw std::runtime_error(file.filename().string() + " line " + std::to_string(text.left(e.offset).count('\n') + 1) + ": " + e.errorString().toStdString());
    if (!d.isObject()) throw std::runtime_error(file.filename().string() + " is not an object: { ... }");
    return d.object();
}

void writeFile(const fs::path& file, const QByteArray& text) {
    fs::create_directories(file.parent_path());
    QSaveFile f(q(file.string()));
    if (!f.open(QIODevice::WriteOnly) || f.write(text) != text.size() || !f.commit()) throw std::runtime_error("cannot write " + file.string() + ": " + f.errorString().toStdString());
}

// ── What a shuttle asks for ──

struct Shuttle {
    QString name, where, path;
    QJsonObject json;
    QStringList problems;
};

const QJsonObject kText = param("string", ""), kFlag = param("boolean", ""), kNumber = param("number", ""), kTexts{{"type", "array"}, {"items", QJsonObject{{"type", "string"}}}};

QJsonObject rows(const QJsonObject& of) { return {{"type", "array"}, {"items", of}}; }

QJsonObject factFormat() { return object({{"name", kText}, {"title", kText}, {"type", kText}, {"about", kText}}, {{"choices", kTexts}, {"otherwise", QJsonObject{}}}); }

const QJsonObject& format() {
    static const QJsonObject all = object(
        {{"title", kText}, {"about", kText}, {"processes", kTexts}, {"sources", param("object", "")},
         {"requirements", rows(object({{"id", kText}, {"check", kText}, {"title", kText}, {"source", kText}},
                                      {{"required", kFlag}, {"note", kText}, {"pattern", kText}, {"example", kText}, {"cell_names", kText}, {"fits", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"any", "within", "exactly"}}}}, {"max_area_mm2", kNumber}, {"boundary", kText},
                                       {"density", kFlag}, {"recommended", kFlag}, {"explain", kFlag}, {"rules", kText}, {"forbidden", kTexts}, {"allowed", kTexts}, {"names", kTexts}, {"fact", kText}, {"where", kText}, {"closes", kText}}))},
         {"package", rows(object({{"write", kText}, {"to", kText}}, {{"content", QJsonObject{}}, {"optional", kFlag}}))}},
        {{"sizes", rows(object({{"name", kText}, {"width_um", kNumber}, {"height_um", kNumber}}))}, {"sizes_source", kText}, {"refused_for", object({{"rules", kTexts}, {"source", kText}})},
         {"facts", rows(factFormat())}, {"hand_in", kTexts}});
    return all;
}

// What each check needs said, and may be told
struct Kind { QStringList needs, may; };
const std::map<QString, Kind> kChecks = {{"top_name", {{"pattern"}, {"example", "cell_names"}}}, {"size", {{"fits"}, {"max_area_mm2", "boundary"}}}, {"drc", {{"density", "recommended"}, {"explain"}}}, {"deck_has", {}},
                                         {"lvs", {}}, {"erc", {}}, {"antenna", {{"rules"}, {}}}, {"seal_ring", {}}, {"fill", {}}, {"pads", {}}, {"layers", {{}, {"forbidden", "allowed"}}}, {"timing", {}}, {"ports", {{"names"}, {}}},
                                         {"pins", {}}, {"fact", {{"fact"}, {}}}, {"open", {{"closes"}, {}}}, {"ask", {{"where"}, {}}}};
const QStringList kWrites = {"gds", "cdl", "verilog", "lef", "sources", "reports", "json", "yaml", "text"};
const QStringList kFactTypes = {"text", "lines", "number", "texts", "choice", "map"};
// What a package's texts and paths may hold in braces, beside the project's facts and {pin:<name>}
const QStringList kPlaces = {"top", "match", "width_um", "height_um", "width_mm", "height_mm", "area_mm2", "process", "date", "shuttle", "slot", "pins_table", "explained_table", "source_files"};
const QRegularExpression kPlace("\\{([a-z][a-z0-9_]*|pin:[^{}]+)\\}");

QJsonArray commonFacts() {
    static const QJsonArray all = [] {
        QFile f(":/shuttles/facts.json");
        if (!f.open(QIODevice::ReadOnly)) throw std::logic_error("shuttles/facts.json is not in the program");
        return QJsonDocument::fromJson(f.readAll()).object()["facts"].toArray();
    }();
    return all;
}

std::map<QString, QJsonObject> factsOf(const QJsonObject& shuttle) {
    std::map<QString, QJsonObject> out;
    for (const auto& list : {commonFacts(), shuttle["facts"].toArray()})
        for (const auto& f : list) out[f.toObject()["name"].toString()] = f.toObject();
    return out;
}

// Every problem of a shuttle's file, with its place in it
QStringList problemsOf(const QJsonObject& j) {
    if (const QString e = validate(format(), j, "the file"); !e.isEmpty()) return {e};
    QStringList bad;
    const QJsonObject sources = j["sources"].toObject();
    const auto sourced = [&](const QString& at, const QString& key) { if (!sources.contains(key)) bad << at + ": sources has no " + key; };
    for (auto it = sources.begin(); it != sources.end(); ++it) {
        if (const QString e = validate(object({{"title", kText}, {"url", kText}, {"read", kText}}), it.value(), "sources." + it.key()); !e.isEmpty()) bad << e;
        else if (!QDate::fromString(it.value().toObject()["read"].toString(), Qt::ISODate).isValid()) bad << "sources." + it.key() + ".read: a day, as 2026-12-26";
    }
    std::set<QString> sizes;
    for (const auto& v : j["sizes"].toArray()) {
        const QJsonObject o = v.toObject();
        if (!sizes.insert(o["name"].toString()).second) bad << "sizes: " + o["name"].toString() + " is there twice";
        if (o["width_um"].toDouble() <= 0 || o["height_um"].toDouble() <= 0) bad << "sizes: " + o["name"].toString() + " is not above 0 both ways";
    }
    if (!sizes.empty()) sourced("sizes_source", j["sizes_source"].toString());
    if (j.contains("refused_for")) sourced("refused_for.source", j["refused_for"].toObject()["source"].toString());
    std::set<QString> common;
    for (const auto& f : commonFacts()) common.insert(f.toObject()["name"].toString());
    for (const auto& v : j["facts"].toArray()) {
        const QJsonObject f = v.toObject();
        const QString name = f["name"].toString();
        if (!QRegularExpression("^[a-z][a-z0-9_]*$").match(name).hasMatch() || kPlaces.contains(name)) bad << "facts: " + name + " is no name for a fact: small letters, digits and _, and not one of " + kPlaces.join(", ");
        else if (!common.insert(name).second) bad << "facts: " + name + " is there already";
        if (!kFactTypes.contains(f["type"].toString())) bad << "facts: " + name + ": a type is one of " + kFactTypes.join(", ");
        if ((f["type"] == "choice") != f.contains("choices")) bad << "facts: " + name + ": choices go with the type choice";
    }
    const auto facts = factsOf(j);
    std::set<QString> ids;
    int n = 0;
    for (const auto& v : j["requirements"].toArray()) {
        const QJsonObject o = v.toObject();
        const QString at = QString("requirements[%1] (%2)").arg(n++).arg(o["id"].toString()), check = o["check"].toString();
        if (!QRegularExpression("^[a-z][a-z0-9_]*$").match(o["id"].toString()).hasMatch()) bad << at + ": an id is small letters, digits and _";
        if (!ids.insert(o["id"].toString()).second) bad << at + ": the id is there twice";
        sourced(at, o["source"].toString());
        const auto kind = kChecks.find(check);
        if (kind == kChecks.end()) {
            QStringList known;
            for (const auto& [name, k] : kChecks) known << name;
            bad << at + ": there is no check " + check + " (" + known.join(", ") + ")";
            continue;
        }
        for (const QString& k : kind->second.needs) if (!o.contains(k)) bad << at + ": " + check + " needs " + k;
        for (const QString& k : o.keys())
            if (!QStringList{"id", "check", "title", "source", "required", "note"}.contains(k) && !kind->second.needs.contains(k) && !kind->second.may.contains(k)) bad << at + ": " + k + " says nothing to " + check;
        for (const char* k : {"pattern", "cell_names", "rules"})
            if (o.contains(k) && !QRegularExpression(o[k].toString()).isValid()) bad << at + ": " + k + " is no regular expression";
        if (check == "size" && o["fits"] != "any" && sizes.empty()) bad << at + ": there are no sizes to fit";
        if (check == "size" && o["fits"] == "any" && !(o["max_area_mm2"].toDouble() > 0)) bad << at + ": it asks for nothing: fits is within or exactly, or there is a max_area_mm2";
        if (check == "deck_has" && !j.contains("refused_for")) bad << at + ": it needs refused_for";
        if (check == "fact" && !facts.count(o["fact"].toString())) bad << at + ": there is no fact " + o["fact"].toString();
        if (check == "open" && !QDate::fromString(o["closes"].toString(), Qt::ISODate).isValid()) bad << at + ": closes is a day, as 2027-03-08";
    }
    n = 0;
    std::set<QString> paths{"README.md", "SHA256SUMS", "checklist.json", "DRAFT.txt"};
    for (const auto& v : j["package"].toArray()) {
        const QJsonObject o = v.toObject();
        const QString at = QString("package[%1]").arg(n++), write = o["write"].toString(), to = o["to"].toString();
        if (!kWrites.contains(write)) bad << at + ": write is one of " + kWrites.join(", ");
        if (to.isEmpty() || to.startsWith('/') || to.split('/').contains("..") || to.contains('\\')) bad << at + ": to is a path inside the folder";
        else if (!paths.insert(to).second) bad << at + ": " + to + " is written already";
        const QJsonValue content = o["content"];
        if ((write == "json" || write == "yaml") ? !content.isObject() : write == "text" ? !content.isArray() : !content.isUndefined()) bad << at + ": content is an object for json and yaml, a list of lines for text, and nothing for the rest";
        const QString all = to + QString::fromUtf8(QJsonDocument(QJsonArray{content}).toJson());
        for (auto m = kPlace.globalMatch(all); m.hasNext();)
            if (const QString p = m.next().captured(1); !p.startsWith("pin:") && !kPlaces.contains(p) && !facts.count(p)) bad << at + ": {" + p + "} is neither a fact nor one of " + kPlaces.join(", ");
    }
    if (j["requirements"].toArray().isEmpty()) bad << "requirements: there are none";
    return bad;
}

QString userShuttles() {
    const char* own = std::getenv("OPENVLSI_SHUTTLES");
    return own ? QString(own) : QDir::homePath() + "/OpenVLSI/shuttles";
}

// By name; the workspace's own before the user's, and that before one built in
std::map<QString, Shuttle> shuttles(Context& c) {
    std::map<QString, Shuttle> out;
    for (const auto& [where, folder] : {std::pair<QString, QString>{"built in", ":/shuttles"}, {"yours", userShuttles()}, {"workspace", q(base(c).string()) + "/shuttles"}})
        for (const QFileInfo& f : QDir(folder).entryInfoList({"*.json"}, QDir::Files)) {
            if (f.fileName() == "facts.json") continue;
            Shuttle sh{f.completeBaseName(), where, f.filePath(), {}, {}};
            try {
                sh.json = readJson(f.filePath().toStdString());
                sh.problems = problemsOf(sh.json);
            } catch (const std::exception& e) {
                sh.problems = {e.what()};
            }
            out[sh.name] = sh;
        }
    return out;
}

Shuttle shuttleNamed(Context& c, const QString& name, bool sound = true) {
    const auto all = shuttles(c);
    const auto at = all.find(name);
    if (at == all.end()) {
        QStringList known;
        for (const auto& [n, sh] : all) known << n;
        refuse("there is no shuttle " + name + " (" + known.join(", ") + ")");
    }
    if (sound && !at->second.problems.isEmpty()) refuse("the shuttle file " + at->second.path + " cannot be used: " + few(at->second.problems, 3));
    return at->second;
}

// ── The project's facts ──

fs::path projectFile(Context& c) { return base(c) / (fs::path(c.workspace.file()).stem().string() + ".project.json"); }
QJsonObject project(Context& c) { return fs::exists(projectFile(c)) ? readJson(projectFile(c)) : QJsonObject(); }

bool filled(const QJsonValue& v) {
    if (v.isArray()) return !v.toArray().isEmpty();
    if (v.isObject()) return !v.toObject().isEmpty();
    return v.isDouble() || !v.toString().trimmed().isEmpty();
}

// ── What is handed in: a layout drawn here, or a run of the flow ──

struct Drawn {  // read from the GDS that would be handed in
    QStringList tops, cells;
    std::map<LayerKey, Box> layers;  // of the top cell, through all it places; texts have an empty box
    Box box;
    double um = 1e-3;                // a database unit
};

Drawn drawnIn(const layout::GdsLibrary& lib, const std::string& top) {
    Drawn out;
    out.um = lib.metersPerDbu * 1e6;
    std::map<std::string, const layout::GdsCell*> cells;
    std::set<std::string> placed;
    for (const auto& cell : lib.cells) cells[cell.name] = &cell, out.cells << q(cell.name);
    for (const auto& cell : lib.cells) for (const auto& i : cell.instances) placed.insert(i.cell);
    for (const auto& cell : lib.cells) if (!placed.count(cell.name)) out.tops << q(cell.name);
    std::map<std::string, std::map<LayerKey, Box>> done;
    const std::function<const std::map<LayerKey, Box>&(const std::string&, int)> of = [&](const std::string& name, int depth) -> const std::map<LayerKey, Box>& {
        if (const auto at = done.find(name); at != done.end()) return at->second;
        const auto cell = cells.find(name);
        if (cell == cells.end()) throw std::runtime_error("the layout places " + name + ", which is not in its file");
        if (depth > 200) throw std::runtime_error("the layout places " + name + " inside itself");
        std::map<LayerKey, Box> all;
        for (const auto& shape : cell->second->shapes) {
            Box& b = all[{shape.layer, shape.datatype}];
            if (shape.kind == "text") continue;
            if (shape.kind == "path") {
                const std::vector<double> xy = layout::pathQuads(shape.points, shape.width, shape.pathType);
                for (size_t k = 0; k + 1 < xy.size(); k += 2) b.add(xy[k], xy[k + 1]);
            } else {
                for (const auto& p : shape.points) b.add(double(p.x), double(p.y));
            }
        }
        for (const auto& i : cell->second->instances) {
            const auto& inside = of(i.cell, depth + 1);
            for (const int col : {0, i.cols - 1})
                for (const int row : {0, i.rows - 1}) {
                    const layout::Xform x = layout::Xform::of(i, col, row);
                    for (const auto& [layer, b] : inside) {
                        Box& to = all[layer];
                        if (b.empty()) continue;
                        for (const double bx : {b.x0, b.x1})
                            for (const double by : {b.y0, b.y1}) {
                                double ox, oy;
                                x.apply(bx, by, ox, oy);
                                to.add(ox, oy);
                            }
                    }
                }
        }
        return done[name] = std::move(all);
    };
    out.layers = of(top, 0);
    for (const auto& [layer, b] : out.layers) out.box.add(b);
    return out;
}

struct Subject {
    bool run = false;
    QJsonObject at;                 // library, cell and view, or run
    std::string lib, cell, view;
    std::string top;
    QString name;                   // as a person reads it
    const flow::Platform* pdk = nullptr;
    const layout::Tech* tech = nullptr;
    fs::path gds, dir, results;     // the file handed in; of a run, its folder and its results
    QString digest;
    QJsonObject record;             // of a run
    std::shared_ptr<QTemporaryDir> tmp;
    layout::GdsLibrary file;
    Drawn drawn;
    std::optional<Box> die;         // the edge its seal ring stands off from
    QString ringSays;               // why there is none
};

// The seal ring where the kit draws it: as far in from the die's edge on all four sides as its marker is. ponytail: its box, not that it is whole; the deck's own rules of the ring judge that
void findRing(Subject& sub) {
    if (!sub.tech || !sub.tech->sealRing || sub.tech->sealRing->layers.empty()) return void(sub.ringSays = "the kit does not describe a seal ring (chip.seal_ring)");
    const layout::SealRing& seal = *sub.tech->sealRing;
    const layout::SealRing::Layer* mark = &seal.layers.front();
    for (const auto& l : seal.layers) if (seal.marker && l.layer == *seal.marker) mark = &l;
    const auto ring = sub.drawn.layers.find(mark->layer);
    if (ring == sub.drawn.layers.end() || ring->second.empty()) return void(sub.ringSays = "there is none");
    const double in = double(mark->from);
    Box die{ring->second.x0 - in, ring->second.y0 - in, ring->second.x1 + in, ring->second.y1 + in};
    if (seal.boundary)
        if (const auto edge = sub.drawn.layers.find(*seal.boundary); edge != sub.drawn.layers.end() && !edge->second.empty()) {
            const Box& e = edge->second;
            if (std::max({std::abs(e.x0 - die.x0), std::abs(e.y0 - die.y0), std::abs(e.x1 - die.x1), std::abs(e.y1 - die.y1)}) > 0.5) return void(sub.ringSays = "it does not go round the whole die, whose edge is drawn elsewhere");
        }
    const Box& all = sub.drawn.box;
    if (all.x0 < die.x0 - 0.5 || all.y0 < die.y0 - 0.5 || all.x1 > die.x1 + 0.5 || all.y1 > die.y1 + 0.5) return void(sub.ringSays = "something is drawn outside it");
    sub.die = die;
}

fs::path runFolder(Context& c, const QString& run) {
    static const QRegularExpression name("^[A-Za-z0-9_]+/run\\.[0-9]+$");
    if (!name.match(run).hasMatch()) refuse("an implementation run is named <design>/run.N");
    const fs::path dir = base(c) / "implementation" / run.toStdString();
    if (!fs::is_directory(dir)) refuse("no implementation run " + run);
    return dir;
}

Subject subjectOf(Context& c, const QJsonObject& a) {
    Subject sub;
    sub.run = a.contains("run");
    if (sub.run == a.contains("library") || a.contains("library") != a.contains("cell") || (sub.run && a.contains("view"))) refuse("give a layout's library and cell (and view), or a run of the flow");
    if (sub.run) {
        sub.at = {{"run", a["run"]}};
        sub.name = a["run"].toString();
        sub.dir = runFolder(c, sub.name);
        sub.record = readJson(sub.dir / "run.json");
        sub.pdk = flow::findPlatform(s(sub.record, "platform"));
        if (!sub.pdk) refuse("the run's platform " + sub.record["platform"].toString() + " is not known (kit_list)");
        sub.top = s(sub.record, "top");
        sub.results = sub.dir / "results" / s(sub.record, "platform") / s(sub.record, "design") / "base";
        sub.gds = sub.results / "6_final.gds";
        if (!fs::exists(sub.gds)) refuse("the run " + sub.name + " has no final layout: it is " + sub.record["state"].toString() + " (flow_status)");
    } else {
        sub.lib = s(a, "library"), sub.cell = s(a, "cell"), sub.view = a.contains("view") ? s(a, "view") : "layout", sub.top = sub.cell;
        sub.at = {{"library", a["library"]}, {"cell", a["cell"]}, {"view", q(sub.view)}};
        sub.name = a["library"].toString() + "/" + a["cell"].toString();
        oadb::Library& l = c.workspace.library(sub.lib);
        if (l.viewType(sub.cell, sub.view) != "layout") refuse(sub.name + "/" + q(sub.view) + " is no layout");
        sub.pdk = &platformOf(l);
        sub.tmp = std::make_shared<QTemporaryDir>();
        if (!sub.tmp->isValid()) throw std::runtime_error("no temporary directory");
        sub.gds = sub.tmp->filePath("layout.gds").toStdString();
        exportGds(c.workspace, sub.lib, sub.cell, sub.view, sub.gds.string());
    }
    sub.tech = layout::findTech(sub.pdk->tech);
    sub.digest = fileDigest(sub.gds.string());
    sub.file = layout::readGds(sub.gds.string());
    if (sub.run && std::none_of(sub.file.cells.begin(), sub.file.cells.end(), [&](const auto& cell) { return cell.name == sub.top; })) refuse("the run's layout has no cell " + q(sub.top));
    sub.drawn = drawnIn(sub.file, sub.top);
    if (sub.drawn.box.empty()) refuse(sub.name + " has nothing drawn in it yet");
    findRing(sub);
    return sub;
}

const Box& edge(const Subject& sub) { return sub.die ? *sub.die : sub.drawn.box; }

// The flow-built blocks a drawn layout places, however deep: each cell's run
std::map<QString, QString> blocksIn(Context& c, const Subject& sub) {
    std::map<QString, QString> out;
    std::set<std::string> seen;
    const std::function<void(const std::string&, const std::string&, const std::string&)> walk = [&](const std::string& lib, const std::string& cell, const std::string& view) {
        if (!seen.insert(lib + "/" + cell + "/" + view).second) return;
        oadb::Library& l = c.workspace.library(lib);
        if (const auto macro = l.cellProp(cell, "macro")) {
            out[q(lib + "/" + cell)] = QJsonDocument::fromJson(QByteArray::fromStdString(*macro)).object()["run"].toString();
            return;
        }
        for (const auto& i : l.layoutInstances(cell, view)) walk(i.lib.empty() ? lib : i.lib, i.cell, i.view.empty() ? "layout" : i.view);
    };
    if (!sub.run) walk(sub.lib, sub.cell, sub.view);
    return out;
}

// The chip's pins: of a drawn one its schematic's (or symbol's); of a run its netlist's ports, a bus once
QStringList pinsOf(Context& c, const Subject& sub) {
    QStringList out;
    if (!sub.run) {
        oadb::Library& l = c.workspace.library(sub.lib);
        for (const char* view : {"schematic", "symbol"})
            for (const auto& v : l.views(sub.cell))
                if (v.name == view && out.isEmpty()) for (const auto& p : l.pins(sub.cell, view)) out << q(p.name);
        return out;
    }
    QFile f(q((sub.results / "6_lvs.cdl").string()));
    if (!f.open(QIODevice::ReadOnly)) return out;
    bool in = false;
    while (!f.atEnd()) {
        QString line = QString::fromUtf8(f.readLine()).trimmed();
        if (in && !line.startsWith('+')) break;
        QStringList words = line.split(' ', Qt::SkipEmptyParts);
        if (!in) {
            if (words.size() < 2 || words[0].compare(".subckt", Qt::CaseInsensitive) || words[1] != q(sub.top)) continue;
            words = words.mid(2), in = true;
        } else if (words[0] == "+") words.removeFirst();
        else words[0].remove(0, 1);
        for (QString w : words) out << w.section('[', 0, 0).remove('\\');
    }
    out.removeDuplicates();
    return out;
}

// ── The checks ──

const QString kMet = "met", kNotMet = "not met", kNotChecked = "not checked", kNone = "does not apply";
struct Found { QString state, found; QJsonObject fix; };
QJsonObject fix(const QString& title, const QString& command, const QJsonObject& args, bool form = false) { return {{"title", title}, {"command", command}, {"args", args}, {"form", form}}; }

bool alive(qint64 pid) { return pid > 0 && (::kill(pid_t(pid), 0) == 0 || errno == EPERM); }
bool older(const fs::path& report, const fs::path& of) { return fs::last_write_time(report) < fs::last_write_time(of); }

// The rules a KLayout report was made with, broken or not
QStringList rulesIn(const fs::path& report) {
    QFile f(q(report.string()));
    if (!f.open(QIODevice::ReadOnly)) throw std::runtime_error("cannot read " + report.string());
    QXmlStreamReader x(&f);
    QStringList out;
    while (!x.atEnd()) {
        if (x.readNext() != QXmlStreamReader::StartElement) continue;
        if (x.name() == QLatin1String("cells") || x.name() == QLatin1String("items")) break;  // the categories come before them
        if (x.name() == QLatin1String("name")) out << x.readElementText().remove('\'');
    }
    return out;
}

// "M1.j/k" is one check of two rules: M1.j and M1.k
QStringList rulesNamed(const QString& name) {
    const QStringList parts = name.split('/');
    QStringList out{parts[0]};
    for (int k = 1; k < parts.size(); ++k) out << (parts[k].contains('.') ? parts[k] : parts[0].left(parts[0].lastIndexOf('.') + 1) + parts[k]);
    return out;
}

// One report the checklist reads: there when it is of what would be handed in, else why it is not
struct Report { bool there = false, running = false; QString why = "it was not run"; QJsonObject rec; fs::path file; std::map<QString, int> broken; };

class Checklist {
public:
    Checklist(Registry& r, Context& c, const Shuttle& sh, const Subject& sub) : r_(r), c_(c), sh_(sh), sub_(sub), facts_(project(c)) {}

    Found check(const QJsonObject& o) {
        const QString kind = o["check"].toString();
        if (kind == "top_name") return topName(o);
        if (kind == "size") return size(o);
        if (kind == "drc") return rules(o);
        if (kind == "deck_has") return deckHas();
        if (kind == "lvs") return lvs();
        if (kind == "erc") return erc();
        if (kind == "antenna") return antenna(o);
        if (kind == "seal_ring") return sealRing();
        if (kind == "fill") return fill();
        if (kind == "pads") return pads();
        if (kind == "layers") return layers(o);
        if (kind == "timing") return timing();
        if (kind == "ports") return ports(o);
        if (kind == "pins") return pins();
        if (kind == "fact") return fact(o["fact"].toString());
        if (kind == "open") return open(o);
        return ask(o);
    }
    const QJsonObject& facts() const { return facts_; }
    QStringList pinNames() const { return pinsOf(c_, sub_); }

    // The size taken: the one chosen, else the first it is exactly, else the smallest it goes into
    QString slot() const {
        if (const QString chosen = facts_["slots"].toObject()[sh_.name].toString(); !chosen.isEmpty()) return chosen;
        const auto [w, h] = sides();
        QString best;
        double least = 1e300;
        for (const auto& v : sh_.json["sizes"].toArray()) {
            const QJsonObject o = v.toObject();
            const double sw = o["width_um"].toDouble(), sh = o["height_um"].toDouble();
            if (w <= sw + kSame && h <= sh + kSame && sw * sh < least) least = sw * sh, best = o["name"].toString();
        }
        return best;
    }

    // The design rules' report: of a drawn layout the newest that is of it as it is and was run as the shuttle asks
    const Report& drc() {
        if (drc_) return *drc_;
        Report& out = drc_.emplace();
        bool density = true, recommended = false;
        for (const auto& v : sh_.json["requirements"].toArray())
            if (v.toObject()["check"] == "drc") density = v.toObject()["density"].toBool(), recommended = v.toObject()["recommended"].toBool();
        if (sub_.run) {
            out.file = sub_.dir / "reports" / s(sub_.record, "platform") / s(sub_.record, "design") / "base" / "6_drc.lyrdb";
            const auto& defines = sub_.pdk->drcDefines;
            if (!fs::exists(out.file)) out.why = "the flow left no report of it";
            else if (older(out.file, sub_.gds)) out.why = "its report is older than the layout";
            else if (density && std::find(defines.begin(), defines.end(), "densityRules=false") != defines.end()) out.why = "the flow's check leaves out the density rules, which are for a whole chip: make a block of the run, and a chip around it";
            else {
                const DRCResult read = readDrcReport(out.file.string());
                out.there = read.success;
                if (!read.success) out.why = read.errors.empty() ? "its report does not read" : q(read.errors.front());
                for (const auto& v : read.violations) if (v.count > 0) out.broken[q(v.ruleName)] = v.count;
            }
            return out;
        }
        find(out, "drc", [&](const QJsonObject& rec) -> QString {
            if (density && !rec["density"].toBool()) return "was run without the density rules";
            if (recommended && !rec["recommended"].toBool()) return "was run without the recommended rules";
            if (rec["layout_sha256"] != sub_.digest) return kOld;
            if (!recommended && rec["recommended"].toBool() && !rec["clean"].toBool()) return "was run with the recommended rules, which are not asked for";
            return "";
        });
        if (!out.there) return out;
        out.file = base(c_) / "verification" / s(out.rec, "run") / "report.lyrdb";
        const Result read = r_.call(c_, "verify_markers", {{"run", out.rec["run"]}});
        if (!read.ok) return out.there = false, out.why = read.error, out;
        for (const auto& v : read.value.toObject()["rules"].toArray()) if (v.toObject()["count"].toInt() > 0) out.broken[v.toObject()["rule"].toString()] = v.toObject()["count"].toInt();
        return out;
    }

    const Report& matching() {
        if (lvs_) return *lvs_;
        Report& out = lvs_.emplace();
        if (sub_.run) {
            out.file = sub_.results / "6_lvs.lvsdb";
            if (sub_.pdk->lvsDeck.empty()) out.why = q(sub_.pdk->noLvs);
            else if (!fs::exists(out.file)) out.why = "the flow left no report of it";
            else if (older(out.file, sub_.gds)) out.why = "its report is older than the layout";
            else {
                const QJsonObject stage = flowStage("lvs");
                out.rec = stage["metrics"].toObject(), out.there = out.rec["matched"].isBool(), out.why = stage["error"].toString("the flow did not report it");
            }
            return out;
        }
        std::optional<LvsInput> now;
        find(out, "lvs", [&](const QJsonObject& rec) -> QString {
            if (!now) now = lvsInput(c_, sub_.lib, sub_.cell, sub_.view);
            if (rec["schematic"] != now->reference) return "compared it with " + rec["schematic"].toString() + ", not with " + now->reference;
            if (rec["schematic_sha256"] != now->schematic) return "is of an earlier schematic";
            return rec["layout_sha256"] == now->layout ? "" : kOld;
        });
        if (out.there) out.file = base(c_) / "verification" / s(out.rec, "run") / "report.lvsdb";
        return out;
    }

    // The runs whose timing counts: the run itself, or those of the blocks placed. cell (or run) -> run
    std::map<QString, QString> timed() const { return sub_.run ? std::map<QString, QString>{{sub_.name, sub_.name}} : blocksIn(c_, sub_); }

private:
    static constexpr double kSame = 5e-4;  // um: half a nanometre
    const QString kOld = "is of an earlier drawing";

    std::pair<double, double> sides() const {
        const Box& b = edge(sub_);
        return {(b.x1 - b.x0) * sub_.drawn.um, (b.y1 - b.y0) * sub_.drawn.um};
    }
    // The newest record of a kind that suits; says of the newest why it does not when none does
    void find(Report& out, const QString& kind, const std::function<QString(const QJsonObject&)>& wrong) {
        std::vector<QJsonObject> all;
        for (const auto& v : r_.call(c_, "verify_list", {}).value.toArray()) {
            const QJsonObject o = v.toObject();
            if (o["kind"] == kind && o["library"] == sub_.at["library"] && o["cell"] == sub_.at["cell"] && o["view"] == sub_.at["view"]) all.push_back(o);
        }
        std::stable_sort(all.begin(), all.end(), [](const QJsonObject& a, const QJsonObject& b) { return a["started"].toDouble() > b["started"].toDouble(); });
        bool first = true;
        const auto say = [&](const QString& why) { if (first) out.why = why; first = false; };
        try {
            for (const QJsonObject& rec : all) {
                const QString run = rec["run"].toString().section('/', 1);
                if (rec["state"] == "running" && alive(rec["pid"].toInteger())) return void((out.running = true, out.why = run + " is running now"));
                if (!rec.contains("layout_sha256")) say(run + " does not say which drawing it is of: it was made by an earlier OpenVLSI");
                else if (rec["kit"] != q(sub_.pdk->name)) say(run + " was made with the kit " + rec["kit"].toString());
                else if (const QString why = wrong(rec); !why.isEmpty()) say(run + " " + why);
                else if (rec["state"] != "done" || rec.contains("error")) say(run + " did not finish" + (rec.contains("error") ? ": " + rec["error"].toString() : QString()));
                else return void((out.there = true, out.rec = rec));
            }
        } catch (const std::exception& e) {  // the schematic cannot be written for LVS
            out.why = e.what();
        }
    }
    QJsonObject flowStage(const QString& name) {
        if (flow_.isEmpty()) {
            const Result got = r_.call(c_, "flow_report", {{"run", sub_.name}});
            if (!got.ok) throw std::runtime_error(got.error.toStdString());
            flow_ = got.value.toObject();
        }
        for (const auto& v : flow_["stages"].toArray()) if (v.toObject()["stage"] == name) return v.toObject();
        return {};
    }
    QJsonObject layoutAnd(QJsonObject more = {}) const {
        for (auto it = sub_.at.begin(); it != sub_.at.end(); ++it) more[it.key()] = it.value();
        return more;
    }
    QJsonObject cellAnd(QJsonObject more = {}) const {
        more["library"] = sub_.at["library"], more["cell"] = sub_.at["cell"];
        return more;
    }
    QJsonObject look() const { return sub_.run ? fix("Open the run", "flow_view", sub_.at) : fix("Open the layout", "editor_open", sub_.at); }
    static QJsonObject write(const QString& fact, const QString& key = {}) { return {{"title", "Fill in"}, {"command", "project_set"}, {"args", QJsonObject{{"facts", QJsonObject{{fact, key.isEmpty() ? QJsonValue("") : QJsonValue(QJsonObject{{key, ""}})}}}}}, {"form", true}, {"fact", fact}, {"key", key}}; }
    static QString when(const Report& r) { return r.rec["run"].toString().section('/', 1) + ", " + QDateTime::fromMSecsSinceEpoch(qint64(r.rec["finished"].toDouble() * 1e3)).toString("d MMM yyyy HH:mm"); }

    Found topName(const QJsonObject& o) {
        const QString top = q(sub_.top), like = o.contains("example") ? "one like " + o["example"].toString() : "one that fits " + o["pattern"].toString();
        const QJsonObject rename = sub_.run ? look() : fix("Rename…", "cell_rename", cellAnd(), true);
        if (sub_.drawn.tops.size() != 1) return {kNotMet, "the file has " + QString::number(sub_.drawn.tops.size()) + " cells nothing places: " + few(sub_.drawn.tops), look()};
        if (!QRegularExpression(o["pattern"].toString()).match(top).hasMatch()) return {kNotMet, "it is named " + top + "; the name asked for is " + like, rename};
        if (o.contains("cell_names")) {
            const QRegularExpression good(o["cell_names"].toString());
            QStringList bad;
            for (const QString& cell : sub_.drawn.cells) if (!good.match(cell).hasMatch()) bad << cell;
            if (!bad.isEmpty()) return {kNotMet, "cells in it have names it does not take: " + few(bad), look()};
        }
        return {kMet, top, {}};
    }

    Found size(const QJsonObject& o) {
        const auto [w, h] = sides();
        const QString is = length(w) + " x " + length(h) + " um, " + QString::number(w * h * 1e-6, 'g', 4) + " mm²";
        const QJsonObject change = sub_.run ? fix("Open the floorplan", "floorplan_view", sub_.at) : look();
        if (o.contains("max_area_mm2") && w * h * 1e-6 > o["max_area_mm2"].toDouble()) return {kNotMet, is + ": more than " + QString::number(o["max_area_mm2"].toDouble()) + " mm²", change};
        if (o["fits"] == "any") return {kMet, is, {}};
        const QString name = slot(), chosen = facts_["slots"].toObject()[sh_.name].toString();
        QJsonObject to;
        QStringList there;
        for (const auto& v : sh_.json["sizes"].toArray()) {
            const QJsonObject x = v.toObject();
            there << x["name"].toString() + " (" + length(x["width_um"].toDouble()) + " x " + length(x["height_um"].toDouble()) + ")";
            if (x["name"] == name) to = x;
        }
        if (to.isEmpty()) return {kNotMet, is + ": it goes into none of " + few(there, 20), change};
        const double sw = to["width_um"].toDouble(), sh = to["height_um"].toDouble();
        const QString of = name + ", " + length(sw) + " x " + length(sh) + " um";
        if (w > sw + kSame || h > sh + kSame) return {kNotMet, is + ": larger than " + of + (chosen.isEmpty() ? "" : ", the size chosen"), change};
        if (o["fits"] == "within") return {kMet, is + ", within " + of, {}};
        if (std::abs(w - sw) > kSame || std::abs(h - sh) > kSame) return {kNotMet, is + ", and it must be exactly one of the sizes: " + (chosen.isEmpty() ? few(there, 20) : of), change};
        const Box& all = sub_.drawn.box;
        if (std::abs(all.x0) * sub_.drawn.um > kSame || std::abs(all.y0) * sub_.drawn.um > kSame) return {kNotMet, "its corner is at " + length(all.x0 * sub_.drawn.um) + ", " + length(all.y0 * sub_.drawn.um) + ", and must be at 0, 0", change};
        if (o.contains("boundary")) {
            const auto layer = layout::layerNamed(sub_.tech, s(o, "boundary"));
            if (!layer) return {kNotChecked, "the process has no layer " + o["boundary"].toString(), {}};
            const auto b = sub_.drawn.layers.find(*layer);
            if (b == sub_.drawn.layers.end() || std::max({std::abs(b->second.x0 - all.x0), std::abs(b->second.y0 - all.y0), std::abs(b->second.x1 - all.x1), std::abs(b->second.y1 - all.y1)}) * sub_.drawn.um > kSame)
                return {kNotMet, "its outline on layer " + o["boundary"].toString() + " is not there, or not the size of all it draws", change};
        }
        return {kMet, "exactly " + of, {}};
    }

    Found rules(const QJsonObject& o) {
        const Report& r = drc();
        const bool density = o["density"].toBool();
        const QJsonObject again = sub_.run ? look() : r.running ? fix("Show jobs", "ui_jobs", {}) : fix("Run it", "verify_drc", layoutAnd({{"density", density}, {"recommended", o["recommended"]}, {"wait", false}}));
        if (!r.there) return {kNotChecked, r.why, again};
        std::set<QString> refused;
        for (const QString& x : strings(sh_.json["refused_for"].toObject()["rules"])) refused.insert(x);
        const QJsonObject why = facts_["explained"].toObject();
        QStringList bad, explained, never;
        for (const auto& [rule, count] : r.broken) {
            const QString line = rule + " (" + QString::number(count) + ")";
            const QStringList names = rulesNamed(rule);
            const bool hard = std::any_of(names.begin(), names.end(), [&](const QString& n) { return refused.count(n); });
            if (o["explain"].toBool() && filled(why[rule]) && !hard) explained << rule + " (" + why[rule].toString() + ")";
            else (hard && filled(why[rule]) ? never : bad) << line;
        }
        const QString of = sub_.run ? QString("the flow's own check") : when(r);
        if (bad.isEmpty() && never.isEmpty()) return {kMet, (explained.isEmpty() ? QString("clean") : "clean but for what is explained: " + few(explained)) + (density ? ", with density: " : ": ") + of, {}};
        QString says = "broken: " + few(bad + never);
        if (!never.isEmpty()) says += "; the shuttle refuses a design for " + few(never) + ", so no explanation will do";
        else if (o["explain"].toBool()) says += "; mend it, or explain it";
        QJsonObject show = sub_.run ? look() : fix("Show them", "layout_view_markers", layoutAnd({{"run", r.rec["run"]}}));
        if (o["explain"].toBool() && never.isEmpty()) show["fact"] = "explained", show["key"] = bad.first().section(" (", 0, 0);
        return {kNotMet, says, show};
    }

    Found deckHas() {
        const Report& r = drc();
        if (!r.there) return {kNotChecked, "the design rules' report says it, and " + r.why, {}};
        std::set<QString> has;
        for (const QString& name : rulesIn(r.file)) for (const QString& rule : rulesNamed(name)) has.insert(rule);
        const QStringList asked = strings(sh_.json["refused_for"].toObject()["rules"]);
        QStringList lacks;
        for (const QString& rule : asked) if (!has.count(rule)) lacks << rule;
        if (lacks.isEmpty()) return {kMet, QString("all %1").arg(asked.size()), {}};
        return {kNotChecked, QString("%1 of %2; it does not check ").arg(asked.size() - lacks.size()).arg(asked.size()) + few(lacks, 20), {}};
    }

    Found lvs() {
        const Report& r = matching();
        const QJsonObject again = sub_.run ? look() : r.running ? fix("Show jobs", "ui_jobs", {}) : fix("Run it", "verify_lvs", layoutAnd({{"wait", false}}));
        if (!r.there) return {kNotChecked, r.why, again};
        const QString of = sub_.run ? QString("the flow's own") : when(r);
        if (r.rec["matched"].toBool()) return {kMet, QString("matched, %1 devices, %2 nets: ").arg(r.rec["devices_layout"].toInt()).arg(r.rec["nets_layout"].toInt()) + of + (r.rec.contains("compared") ? "; " + r.rec["compared"].toString() : QString()), {}};
        const QStringList loose = strings(r.rec["loose_pins"]);
        return {kNotMet, loose.isEmpty() ? QString("%1 differences").arg(r.rec["mismatches"].toInt()) : "pins on metal that reaches nothing: " + few(loose), sub_.run ? look() : fix("Show them", "layout_view_markers", layoutAnd({{"run", r.rec["run"]}}))};
    }

    Found erc() {
        const Report& r = matching();
        if (!r.there) return {kNotChecked, "it is made with LVS, and " + r.why, lvs().fix};
        if (r.rec.contains("compared")) return {kNotChecked, "the kit has no LVS deck, so a device is a box to LVS: no one looked at its gates, wells and bulks", {}};
        if (!r.rec["erc_violations"].isDouble()) return {kNotChecked, r.rec["erc_error"].toString("LVS did not say"), {}};
        const int n = r.rec["erc_violations"].toInt();
        if (n == 0) return {kMet, "none", {}};
        return {kNotMet, QString::number(n) + (n == 1 ? " finding" : " findings"), sub_.run ? look() : fix("Show them", "layout_view_markers", layoutAnd({{"run", r.rec["run"]}}))};
    }

    Found antenna(const QJsonObject& o) {
        if (sub_.run) {
            const QJsonValue nets = flowStage("route")["metrics"].toObject()["antenna_nets"];
            if (!nets.isDouble()) return {kNotChecked, "the flow's router did not report it", look()};
            return nets.toInt() == 0 ? Found{kMet, "no net, by the router's check", {}} : Found{kNotMet, QString::number(nets.toInt()) + " nets", look()};
        }
        const Report& r = drc();
        if (!r.there) return {kNotChecked, "the design rules' report says it, and " + r.why, {}};
        const QRegularExpression named(o["rules"].toString());
        int has = 0;
        QStringList bad;
        for (const QString& name : rulesIn(r.file)) has += named.match(name).hasMatch();
        for (const auto& [rule, count] : r.broken) if (named.match(rule).hasMatch()) bad << rule + " (" + QString::number(count) + ")";
        if (!has) return {kNotChecked, "the deck here has no antenna rules (" + (sub_.pdk->drcDeck.empty() ? "made from the kit's own" : q(fs::path(sub_.pdk->drcDeck).filename().string())) + ")", {}};
        return bad.isEmpty() ? Found{kMet, QString("%1 rules, none broken").arg(has), {}} : Found{kNotMet, few(bad), fix("Show them", "layout_view_markers", layoutAnd({{"run", r.rec["run"]}}))};
    }

    Found sealRing() {
        if (sub_.die) return {kMet, "round a die of " + length((sub_.die->x1 - sub_.die->x0) * sub_.drawn.um) + " x " + length((sub_.die->y1 - sub_.die->y0) * sub_.drawn.um) + " um", {}};
        if (sub_.ringSays.startsWith("the kit")) return {kNotChecked, sub_.ringSays, {}};
        return {kNotMet, sub_.ringSays, sub_.run || sub_.ringSays != "there is none" ? look() : fix("Draw it…", "layout_seal_ring", cellAnd({{"view", sub_.at["view"]}}), true)};
    }

    Found fill() {
        if (!sub_.tech || !sub_.tech->fill) return {kNotChecked, "the kit says nothing of fill (chip.fill)", {}};
        const QString end = q(sub_.tech->fill->cells);
        int cells = 0;
        for (const QString& name : sub_.drawn.cells) cells += name.size() > end.size() && name.endsWith(end);
        if (cells) return {kMet, QString("%1 kinds of fill cell; the density rules say whether it is enough").arg(cells), {}};
        return {kNotMet, "there is none", sub_.run ? look() : fix("Fill it…", "layout_fill", cellAnd({{"view", sub_.at["view"]}}), true)};
    }

    Found pads() {
        if (!sub_.tech || !sub_.tech->padRing || sub_.tech->padRing->kinds.empty()) return {kNotChecked, "the kit does not say what its pads are for (chip.pads.kinds)", {}};
        const layout::PadRing& ring = *sub_.tech->padRing;
        if (sub_.run) return {kNotMet, "a run of the flow has none: make a block of it, and a chip with pads around it", fix("Make a block…", "flow_make_macro", sub_.at, true)};
        const QJsonObject open = fix("Open the schematic", "editor_open", cellAnd({{"view", "schematic"}}));
        oadb::Library& l = c_.workspace.library(sub_.lib);
        const auto views = l.views(sub_.cell);
        if (std::none_of(views.begin(), views.end(), [](const auto& v) { return v.name == "schematic"; })) return {kNotChecked, "there is no schematic to say what each pad is on", {}};
        const sch::Connectivity con = sch::extract(c_.workspace, sub_.lib, sub_.cell, "schematic");
        if (!con.ok()) return {kNotChecked, "the schematic has errors: " + q(con.errors.front()), open};
        std::map<std::string, size_t> ends;
        for (const auto& n : con.nets) ends[n.name] = n.terminals.size();
        int count = 0;
        QStringList loose;
        for (const auto& i : sch::instances(l, sub_.cell, "schematic")) {
            const auto kind = std::find_if(ring.kinds.begin(), ring.kinds.end(), [&](const auto& k) { return i.lib == ring.library && k.cell == i.cell; });
            if (kind == ring.kinds.end()) continue;
            ++count;
            const auto nets = con.instanceNets.find(i.name);
            // what comes in of a pad that goes both ways may be left alone; anything else open is a mistake
            for (const std::string& t : {kind->pin, kind->out, kind->enable, kind->out.empty() ? kind->in : std::string()}) {
                if (t.empty()) continue;
                const bool on = nets != con.instanceNets.end() && nets->second.count(t) && ends[nets->second.at(t)] > 1;
                if (!on) loose << q(i.name + "." + t);
            }
        }
        if (!count) return {kNotMet, "the schematic places none", fix("Add pads…", "schematic_pads_add", cellAnd(), true)};
        if (!loose.isEmpty()) return {kNotMet, "nothing is on " + few(loose), open};
        const Report& same = matching();
        if (!same.there || !same.rec["matched"].toBool()) return {kNotChecked, QString("all %1 are in the schematic; LVS says whether the layout is the same, and ").arg(count) + (same.there ? QString("they differ") : same.why), lvs().fix};
        return {kMet, QString("all %1, in the schematic and by LVS in the layout").arg(count), {}};
    }

    Found layers(const QJsonObject& o) {
        std::set<LayerKey> good, bad;
        for (const auto& [list, to] : {std::pair{"allowed", &good}, {"forbidden", &bad}})
            for (const QString& name : strings(o[list])) {
                const auto key = layout::layerNamed(sub_.tech, name.toStdString());
                if (!key) return {kNotChecked, "the process has no layer " + name, {}};
                to->insert(*key);
            }
        if (good.empty()) {
            if (sub_.tech) {
                for (const auto& l : sub_.tech->layers) good.insert({l.layer, l.datatype});
                for (const auto& m : sub_.tech->metals) good.insert({m.layer.first, sub_.tech->pinDatatype}), good.insert({m.layer.first, sub_.tech->textDatatype});
            }
            if (!sub_.pdk->layerProperties.empty()) {
                QFile f(q(flow::platformFile(*sub_.pdk, RtlFlowTools::detect().flowDir, sub_.pdk->layerProperties)));
                if (!f.open(QIODevice::ReadOnly)) return {kNotChecked, "the process's list of layers is not here: " + f.fileName(), {}};
                static const QRegularExpression source("<source>(?:[^<]* )?([0-9]+)/([0-9]+)(?:@[^<]*)?</source>");
                for (auto m = source.globalMatch(QString::fromUtf8(f.readAll())); m.hasNext();) {
                    const auto x = m.next();
                    good.insert({x.captured(1).toInt(), x.captured(2).toInt()});
                }
            }
            if (good.empty()) return {kNotChecked, "the kit names no layers", {}};
        }
        QStringList not_;
        for (const auto& [layer, b] : sub_.drawn.layers) {
            if (!bad.count(layer) && good.count(layer)) continue;
            QString name = QString("%1/%2").arg(layer.first).arg(layer.second);
            if (sub_.tech) for (const auto& l : sub_.tech->layers) if (l.layer == layer.first && l.datatype == layer.second) name = q(l.name) + " (" + name + ")";
            not_ << name;
        }
        if (not_.isEmpty()) return {kMet, QString("%1 layers, all of them known").arg(sub_.drawn.layers.size()), {}};
        return {kNotMet, "it draws on " + few(not_, 20), look()};
    }

    Found timing() {
        const auto runs = timed();
        if (runs.empty()) return {kNone, "it holds no block built from Verilog", {}};
        QStringList says;
        for (const auto& [cell, run] : runs) {
            const QString of = runs.size() > 1 || !sub_.run ? cell + ": " : QString();
            const fs::path dir = base(c_) / "implementation" / run.toStdString(), file = dir / "signoff" / "timing.json";
            const QJsonObject analyze = fix("Run it", "timing_analyze", {{"run", run}, {"wait", false}}), view = fix("Show the paths", "timing_view", {{"run", run}});
            if (!fs::is_directory(dir)) return {kNotChecked, of + "its run " + run + " is no longer here", {}};
            if (!fs::exists(file)) return {kNotChecked, of + "it was not analyzed", analyze};
            const QJsonObject t = readJson(file), rec = readJson(dir / "run.json");
            if (t["state"] == "running") return {kNotChecked, of + "it is being analyzed, or was and did not end", analyze};
            if (t["state"] != "done") return {kNotChecked, of + "it did not finish: " + t["error"].toString(), analyze};
            const fs::path results = dir / "results" / s(rec, "platform") / s(rec, "design") / "base";
            for (const char* f : {"6_final.odb", "6_final.spef"})
                if (fs::exists(results / f) && older(file, results / f)) return {kNotChecked, of + "its report is older than the layout", analyze};
            const flow::Platform* pdk = flow::findPlatform(s(rec, "platform"));
            if (!pdk) return {kNotChecked, of + "its process is not known", {}};
            std::set<QString> at;
            double setup = 1e300, hold = 1e300;
            for (const auto& v : t["corners"].toArray()) {
                const QJsonObject x = v.toObject();
                at.insert(x["corner"].toString());
                setup = std::min(setup, x["setup_slack_ns"].toDouble()), hold = std::min(hold, x["hold_slack_ns"].toDouble());
            }
            QStringList lacks, all;
            for (const auto& [corner, files] : pdk->corners) (at.count(q(corner)) ? all : lacks) << q(corner);
            if (at.empty() || !lacks.isEmpty()) return {kNotChecked, of + "not at " + few(lacks), analyze};
            const QString slack = QString("setup slack %1 ns, hold %2 ns at worst").arg(setup, 0, 'f', 3).arg(hold, 0, 'f', 3);
            if (!t["met"].toBool() || setup < 0 || hold < 0) return {kNotMet, of + slack, view};
            says << of + slack + (all.isEmpty() ? QString() : ", at " + all.join(", "));
        }
        return {kMet, says.join("; "), {}};
    }

    Found ports(const QJsonObject& o) {
        QStringList has, lacks;
        for (const QString& p : pinsOf(c_, sub_)) has << p.section(QRegularExpression("[<\\[]"), 0, 0);
        if (has.isEmpty()) return {kNotChecked, "neither a schematic nor a symbol says its pins", {}};
        for (const QString& p : strings(o["names"])) if (!has.contains(p)) lacks << p;
        return lacks.isEmpty() ? Found{kMet, QString("all %1").arg(strings(o["names"]).size()), {}} : Found{kNotMet, "it has no " + few(lacks), look()};
    }

    Found pins() {
        const QStringList has = pinsOf(c_, sub_);
        if (has.isEmpty()) return {kNotChecked, "neither a schematic nor a symbol says its pins", {}};
        const QJsonObject said = facts_["pins"].toObject();
        QStringList lacks, gone;
        for (const QString& p : has) if (!filled(said[p])) lacks << p;
        for (const QString& p : said.keys()) if (!has.contains(p)) gone << p;
        if (!lacks.isEmpty()) return {kNotMet, "nothing is said of " + few(lacks), write("pins", lacks.first())};
        if (!gone.isEmpty()) return {kNotMet, "the chip has no pin " + few(gone), write("pins", gone.first())};
        return {kMet, QString("all %1").arg(has.size()), {}};
    }

    Found fact(const QString& name) {
        const QJsonValue v = facts_[name];
        if (v.isUndefined() || !filled(v)) return {kNotMet, "not filled in", write(name)};
        const QString text = v.isDouble() ? QString::number(v.toDouble(), 'g', 12) : v.isArray() ? strings(v).join(", ") : v.isObject() ? QString("%1 said").arg(v.toObject().size()) : v.toString().simplified();
        return {kMet, text.size() > 90 ? text.left(89) + "…" : text, {}};
    }

    Found open(const QJsonObject& o) {
        const QDate last = QDate::fromString(o["closes"].toString(), Qt::ISODate), today = QDate::currentDate();
        const QString day = last.toString("d MMMM yyyy");
        return today <= last ? Found{kMet, "until " + day + QString(", %1 days from now").arg(today.daysTo(last)), {}} : Found{kNotMet, "it closed on " + day, {}};
    }

    Found ask(const QJsonObject& o) {
        const QString key = sh_.name + "/" + o["id"].toString(), said = facts_["answers"].toObject()[key].toString().simplified();
        if (said.isEmpty()) return {kNotChecked, "only the shuttle knows. Ask: " + o["where"].toString(), write("answers", key)};
        return {kMet, "by your word: " + said, {}};
    }

    Registry& r_;
    Context& c_;
    const Shuttle& sh_;
    const Subject& sub_;
    QJsonObject facts_, flow_;
    std::optional<Report> drc_, lvs_;
};

// Whether a shuttle takes a process
void mustTake(const Shuttle& sh, const Subject& sub) {
    const QStringList takes = strings(sh.json["processes"]);
    if (!takes.isEmpty() && !takes.contains(q(sub.pdk->name))) refuse(sh.json["title"].toString() + " is a run on " + takes.join(" or ") + ", and " + sub.name + " is on " + q(sub.pdk->name));
}

QJsonObject linesOf(Checklist& list, const Shuttle& sh, const Subject& sub) {
    QJsonArray lines, missing;
    const QJsonObject sources = sh.json["sources"].toObject();
    for (const auto& v : sh.json["requirements"].toArray()) {
        const QJsonObject o = v.toObject();
        Found f;
        try {
            f = list.check(o);
        } catch (const std::exception& e) {  // a report that does not read is no report
            f = {kNotChecked, e.what(), {}};
        }
        const bool required = o["required"].toBool(true);
        QJsonObject line{{"id", o["id"]}, {"title", o["title"]}, {"required", required}, {"state", f.state}, {"found", f.found}, {"source", sources[o["source"].toString()]}};
        if (o.contains("note")) line["note"] = o["note"];
        if (!f.fix.isEmpty()) line["fix"] = f.fix;
        lines.append(line);
        if (required && (f.state == kNotMet || f.state == kNotChecked)) missing.append(QJsonObject{{"id", o["id"]}, {"title", o["title"]}, {"state", f.state}, {"found", f.found}});
    }
    QJsonObject out{{"shuttle", sh.name}, {"title", sh.json["title"]}, {"top", q(sub.top)}, {"process", q(sub.pdk->name)}, {"layout_sha256", sub.digest}, {"lines", lines}, {"missing", missing}, {"ready", missing.isEmpty()}};
    QStringList broken;
    for (const auto& [rule, count] : list.drc().broken) broken << rule;
    out["pins"] = QJsonArray::fromStringList(list.pinNames()), out["broken"] = QJsonArray::fromStringList(broken);
    for (auto it = sub.at.begin(); it != sub.at.end(); ++it) out[it.key()] = it.value();
    return out;
}

// ── The package ──

// A layout's outline and its pins by their labels, as a LEF macro: no obstructions, which is what a shuttle that places it asks for.
// ponytail: a pin that is not a rectangle is given as the box round it
QByteArray lefOf(const Subject& sub) {
    if (!sub.tech) throw std::runtime_error("the kit " + sub.pdk->name + " has no layout part, whose metals a LEF names");
    const auto cell = std::find_if(sub.file.cells.begin(), sub.file.cells.end(), [&](const auto& x) { return x.name == sub.top; });
    std::map<QString, QStringList> pins;
    const double um = sub.drawn.um;
    const Box& all = sub.drawn.box;
    for (const auto& m : sub.tech->metals)
        for (const auto& shape : cell->shapes) {
            if (shape.kind != "polygon" || shape.layer != m.layer.first || shape.datatype != sub.tech->pinDatatype) continue;
            Box b;
            for (const auto& p : shape.points) b.add(double(p.x), double(p.y));
            for (const auto& label : cell->shapes) {
                if (label.kind != "text" || label.layer != m.layer.first || label.datatype != sub.tech->textDatatype) continue;
                const double x = double(label.points.at(0).x), y = double(label.points.at(0).y);
                if (x < b.x0 || x > b.x1 || y < b.y0 || y > b.y1) continue;
                const auto at = [&](double v, double from) { return QString::number((v - from) * um, 'f', 3); };
                pins[q(label.text)] << "      LAYER " + q(m.name) + " ;\n        RECT " + at(b.x0, all.x0) + " " + at(b.y0, all.y0) + " " + at(b.x1, all.x0) + " " + at(b.y1, all.y0) + " ;\n";
                break;
            }
        }
    if (pins.empty()) throw std::runtime_error("the layout's top cell has no pin with a label on it, and a LEF is its pins");
    static const QRegularExpression ground("vss|gnd", QRegularExpression::CaseInsensitiveOption), power("vdd|vcc|vpwr|vdpwr|vapwr", QRegularExpression::CaseInsensitiveOption);
    QString out = "VERSION 5.8 ;\nBUSBITCHARS \"[]\" ;\nDIVIDERCHAR \"/\" ;\n\nMACRO " + q(sub.top) + "\n  CLASS BLOCK ;\n  ORIGIN 0 0 ;\n  SIZE " + QString::number((all.x1 - all.x0) * um, 'f', 3) + " BY " + QString::number((all.y1 - all.y0) * um, 'f', 3) + " ;\n";
    for (const auto& [name, rects] : pins) {
        out += "  PIN " + name + "\n";
        if (ground.match(name).hasMatch()) out += "    USE GROUND ;\n";
        else if (power.match(name).hasMatch()) out += "    USE POWER ;\n";
        out += "    PORT\n" + rects.join("") + "    END\n  END " + name + "\n";
    }
    return (out + "END " + q(sub.top) + "\n\nEND LIBRARY\n").toUtf8();
}

QString quoted(const QString& text) {
    const QByteArray a = QJsonDocument(QJsonArray{text}).toJson(QJsonDocument::Compact);
    return QString::fromUtf8(a.mid(1, a.size() - 2));
}

// YAML of a JSON value: every text in quotes, which YAML reads as JSON does
QString yaml(const QJsonValue& v, int depth) {
    const QString in(2 * depth, ' ');
    if (v.isObject()) {
        if (v.toObject().isEmpty()) return " {}\n";
        QString out = depth ? "\n" : "";
        for (const QString& k : v.toObject().keys()) out += in + (QRegularExpression("^[a-z_]+$").match(k).hasMatch() ? k : quoted(k)) + ":" + yaml(v.toObject()[k], depth + 1);
        return out;
    }
    if (v.isArray()) {
        if (v.toArray().isEmpty()) return " []\n";
        QString out = "\n";
        for (const auto& e : v.toArray()) out += in + "- " + yaml(e, depth + 1).trimmed() + "\n";
        return out;
    }
    return " " + (v.isString() ? quoted(v.toString()) : v.isNull() || v.isUndefined() ? QString("null") : QString::fromUtf8(QJsonDocument(QJsonArray{v}).toJson(QJsonDocument::Compact)).mid(1).chopped(1)) + "\n";
}

class Package {
public:
    Package(Registry& r, Context& c, const Shuttle& sh, const Subject& sub, Checklist& list, bool draft, fs::path folder)
        : r_(r), c_(c), sh_(sh), sub_(sub), list_(list), draft_(draft), folder_(std::move(folder)), facts_(factsOf(sh.json)) {
        for (const auto& [cell, run] : list_.timed()) {
            const QJsonObject rec = readJson(base(c_) / "implementation" / run.toStdString() / "run.json");
            for (const QString& f : strings(rec["verilog"])) if (!sources_.contains(f)) sources_ << f;
        }
    }

    QJsonObject make(const QJsonObject& checklist) {
        QStringList left;
        for (const auto& v : sh_.json["package"].toArray()) {
            const QJsonObject o = v.toObject();
            try {
                write(o, checklist);
            } catch (const std::exception& e) {
                if (!draft_ && !o["optional"].toBool()) throw std::runtime_error("no " + filled_(o["to"].toString()).toStdString() + ": " + e.what());
                left << filled_(o["to"].toString()) + ": " + e.what();
            }
        }
        QJsonObject kept = checklist;  // without what only the window uses
        QJsonArray lines;
        for (const auto& v : checklist["lines"].toArray()) { QJsonObject l = v.toObject(); l.remove("fix"); lines.append(l); }
        kept["lines"] = lines, kept["draft"] = draft_, kept["made"] = QDate::currentDate().toString(Qt::ISODate);
        put("checklist.json", QJsonDocument(kept).toJson());
        if (draft_) put("DRAFT.txt", "This is a draft. It is not ready to be handed in:\n" + unmet(checklist).toUtf8());
        put("README.md", readme(checklist, left).toUtf8());
        QByteArray sums;
        QJsonArray files;
        for (const QString& f : files_) {
            const QString sum = fileDigest((folder_ / f.toStdString()).string());
            sums += (sum + "  " + f + "\n").toUtf8();
            files.append(QJsonObject{{"file", f}, {"sha256", sum}, {"bytes", double(fs::file_size(folder_ / f.toStdString()))}});
        }
        writeFile(folder_ / "SHA256SUMS", sums);  // as `shasum -a 256 -c` reads it
        return {{"folder", q(folder_.string())}, {"draft", draft_}, {"files", files}, {"left_out", QJsonArray::fromStringList(left)}, {"missing", checklist["missing"]}};
    }

private:
    // Each path once, inside the folder; the user's own folders are taken out of its text
    void put(const QString& to, QByteArray text) {
        if (to.isEmpty() || to.startsWith('/') || to.contains('\\') || to.split('/').contains("..") || files_.contains(to)) throw std::runtime_error("the shuttle's file would write " + to.toStdString() + (files_.contains(to) ? " twice" : ", which is not inside the folder"));
        text.replace(QByteArray::fromStdString(base(c_).string()), "<workspace>");
        text.replace(QDir::homePath().toUtf8(), "~");
        writeFile(folder_ / to.toStdString(), text);
        files_ << to, files_.sort();
    }
    void copy(const fs::path& from, const QString& to, const QByteArray& comment = {}) {
        QFile f(q(from.string()));
        if (!f.open(QIODevice::ReadOnly)) throw std::runtime_error("there is no " + from.filename().string());
        put(to, (draft_ && !comment.isEmpty() ? comment + " DRAFT: not ready to be handed in\n" : QByteArray()) + f.readAll());
    }
    // The bytes the checks were of; a draft's say so in the name of its library, which no shape depends on
    void gds(const QString& to) {
        QFile f(q(sub_.gds.string()));
        if (!f.open(QIODevice::ReadOnly)) throw std::runtime_error("cannot read " + sub_.gds.string());
        QByteArray all = f.readAll();
        if (draft_)
            for (qsizetype at = 0; at + 4 <= all.size();) {
                const qsizetype n = qsizetype(uchar(all[at])) << 8 | uchar(all[at + 1]);
                if (n < 4) break;
                if (all[at + 2] == 0x02) {  // LIBNAME
                    const QByteArray name = "DRAFT_not_ready.";  // an even number of letters
                    all.replace(at, n, QByteArray(1, 0) + char(4 + name.size()) + char(0x02) + char(0x06) + name);
                    break;
                }
                at += n;
            }
        writeFile(folder_ / to.toStdString(), all);
        files_ << to, files_.sort();
    }

    void write(const QJsonObject& o, const QJsonObject& checklist) {
        const QString what = o["write"].toString(), to = filled_(o["to"].toString());
        if (to.split('/').contains("..") || to.startsWith('/') || to.contains("//") || files_.contains(to)) throw std::runtime_error("that is no path of its own inside the folder");
        if (what == "gds") return gds(to);
        if (what == "lef") return put(to, (draft_ ? "# DRAFT: not ready to be handed in\n" : "") + lefOf(sub_));
        if (what == "cdl") {
            if (sub_.run) return copy(sub_.results / "6_lvs.cdl", to, "*");
            const Report& r = list_.matching();
            if (!r.there) throw std::runtime_error("the netlist is the one LVS compared, and " + r.why.toStdString());
            return copy(r.file.parent_path() / "schematic.cdl", to, "*");
        }
        if (what == "verilog") {
            if (sub_.run) return copy(sub_.results / "6_final.v", to, "//");
            const Result got = r_.call(c_, "netlist_verilog", {{"library", sub_.at["library"]}, {"cell", sub_.at["cell"]}});
            if (!got.ok) throw std::runtime_error(got.error.toStdString());
            return copy(base(c_) / "verilog" / (sub_.lib + "_" + sub_.cell + ".v"), to, "//");
        }
        if (what == "sources") {
            if (sources_.isEmpty()) throw std::runtime_error("nothing in it was built from Verilog");
            for (const QString& f : sources_) copy(f.toStdString(), to + "/" + QFileInfo(f).fileName(), "//");
            return;
        }
        if (what == "reports") return reports(to, checklist);
        if (what == "text") {
            QStringList lines;
            if (draft_) lines << "**DRAFT: not ready to be handed in.**" << "";
            for (const QString& l : strings(o["content"])) lines << filled_(l);
            return put(to, (lines.join('\n') + "\n").toUtf8());
        }
        QJsonObject content = filledIn(o["content"]).toObject();
        if (draft_) content["draft"] = "not ready to be handed in";
        put(to, what == "json" ? QJsonDocument(content).toJson() : yaml(content, 0).toUtf8());
    }

    void reports(const QString& to, const QJsonObject&) {
        const auto record = [&](QJsonObject rec) {  // no one else's business: where it ran
            for (const char* k : {"dir", "pid"}) rec.remove(k);
            return QJsonDocument(rec).toJson();
        };
        const Report &d = list_.drc(), &l = list_.matching();
        if (d.there) copy(d.file, to + "/drc/report.lyrdb");
        if (d.there && !d.rec.isEmpty()) put(to + "/drc/run.json", record(d.rec));
        if (l.there) copy(l.file, to + "/lvs/report.lvsdb");
        if (l.there && !l.rec.isEmpty()) put(to + "/lvs/run.json", record(l.rec));
        for (const auto& [cell, run] : list_.timed()) {
            const fs::path dir = base(c_) / "implementation" / run.toStdString();
            const QString name = to + "/" + QString(run).replace('/', '_');
            put(name + "/run.json", record(readJson(dir / "run.json")));
            if (const Result got = r_.call(c_, "flow_report", {{"run", run}}); got.ok) put(name + "/report.json", QJsonDocument(got.value.toObject()).toJson());
            if (fs::exists(dir / "signoff" / "timing.json")) put(name + "/timing.json", QJsonDocument(readJson(dir / "signoff" / "timing.json")).toJson());
        }
    }

    static QString table(const QJsonObject& o, const QString& a, const QString& b, const QString& none) {
        if (o.isEmpty()) return none;
        QString out = "| " + a + " | " + b + " |\n|---|---|";
        for (const QString& k : o.keys()) out += "\n| " + k + " | " + o[k].toString().replace('|', '/').simplified() + " |";
        return out;
    }

    QJsonValue value(const QString& name) const {
        const Box& b = edge(sub_);
        const double w = (b.x1 - b.x0) * sub_.drawn.um, h = (b.y1 - b.y0) * sub_.drawn.um;
        const auto round = [](double v) { return std::round(v * 1e6) / 1e6; };
        const QJsonObject& facts = list_.facts();
        if (name.startsWith("pin:")) return facts["pins"].toObject()[name.mid(4)].toString();
        if (name == "top") return q(sub_.top);
        if (name == "match") {
            for (const auto& v : sh_.json["requirements"].toArray())
                if (v.toObject()["check"] == "top_name") return QRegularExpression(v.toObject()["pattern"].toString()).match(q(sub_.top)).captured(1);
            return "";
        }
        if (name == "width_um") return round(w);
        if (name == "height_um") return round(h);
        if (name == "width_mm") return round(w * 1e-3);
        if (name == "height_mm") return round(h * 1e-3);
        if (name == "area_mm2") return round(w * h * 1e-6);
        if (name == "process") return q(sub_.pdk->name);
        if (name == "date") return QDate::currentDate().toString(Qt::ISODate);
        if (name == "shuttle") return sh_.json["title"];
        if (name == "slot") return list_.slot();
        if (name == "pins_table") return table(facts["pins"].toObject(), "Pin", "What it is for", "None are described.");
        if (name == "explained_table") return table(facts["explained"].toObject(), "Rule", "Why", "None.");
        if (name == "source_files") {
            QJsonArray names;
            for (const QString& f : sources_) names.append(QFileInfo(f).fileName());
            return names;
        }
        const QJsonValue v = facts[name];
        if (!v.isUndefined() && filled(v)) return v;
        return facts_.at(name).value("otherwise");
    }
    static QString text(const QJsonValue& v) {
        if (v.isDouble()) return QString::number(v.toDouble(), 'g', 12);
        if (v.isArray()) return strings(v).join(", ");
        if (v.isObject()) return table(v.toObject(), "Name", "", "");
        return v.toString();
    }
    QString filled_(const QString& line) const {
        QString out;
        qsizetype from = 0;
        for (auto m = kPlace.globalMatch(line); m.hasNext();) {
            const auto x = m.next();
            out += line.mid(from, x.capturedStart() - from) + text(value(x.captured(1)));
            from = x.capturedEnd();
        }
        return out + line.mid(from);
    }
    // In JSON and YAML a text that is one place alone keeps its kind: a number, a table of names, a list of files
    QJsonValue filledIn(const QJsonValue& v) const {
        if (v.isObject()) {
            QJsonObject out;
            for (const QString& k : v.toObject().keys()) out[filled_(k)] = filledIn(v.toObject()[k]);
            return out;
        }
        if (v.isArray()) {
            QJsonArray out;
            for (const auto& e : v.toArray()) out.append(filledIn(e));
            return out;
        }
        if (!v.isString()) return v;
        if (const auto m = kPlace.match(v.toString(), 0, QRegularExpression::NormalMatch, QRegularExpression::AnchorAtOffsetMatchOption); m.hasMatch() && m.capturedLength() == v.toString().size())
            if (const QJsonValue x = value(m.captured(1)); x.isDouble() || x.isObject() || m.captured(1) == "source_files") return x;
        return filled_(v.toString());
    }

    static QString unmet(const QJsonObject& checklist) {
        QString out;
        for (const auto& v : checklist["missing"].toArray()) out += "- " + v.toObject()["title"].toString() + ": " + v.toObject()["state"].toString() + ", " + v.toObject()["found"].toString() + "\n";
        return out;
    }
    QString readme(const QJsonObject& checklist, const QStringList& left) const {
        const QString title = list_.facts()["title"].toString();
        QString out = "# " + (title.isEmpty() ? q(sub_.top) : title) + "\n\n";
        if (draft_) out += "**DRAFT: this is not ready to be handed in.** What is missing:\n\n" + (unmet(checklist).isEmpty() ? QString("- nothing: it was asked for as a draft\n") : unmet(checklist)) + "\n";
        out += "For: " + sh_.json["title"].toString() + ". Top cell: `" + q(sub_.top) + "`, on " + q(sub_.pdk->name) + ". Made by OpenVLSI on " + QDate::currentDate().toString(Qt::ISODate) + ".\n\nNothing has been sent to anyone: handing it in is yours to do.\n\n";
        if (!sh_.json["hand_in"].toArray().isEmpty()) out += "## Handing it in\n\n";
        int n = 0;
        for (const QString& l : strings(sh_.json["hand_in"])) out += QString::number(++n) + ". " + filled_(l) + "\n";
        out += "\n## What was asked, and what was found\n\n| | Asked | Found |\n|---|---|---|\n";
        for (const auto& v : checklist["lines"].toArray()) {
            const QJsonObject l = v.toObject();
            out += "| " + l["state"].toString() + " | " + l["title"].toString().replace('|', '/') + (l["required"].toBool() ? "" : " (advice)") + " | " + l["found"].toString().replace('|', '/') + " |\n";
        }
        out += "\nEach of these checks was of the very layout in this folder (SHA-256 " + sub_.digest.left(16) + "…" + (draft_ ? " before the draft's mark was put in its library's name" : "") + "), and the reports are here too.\n\n## Files\n\n";
        QStringList all = files_;
        all << "README.md";
        all.sort();
        for (const QString& f : all) out += "- `" + f + "`\n";
        if (!left.isEmpty()) out += "\nNot here:\n\n- " + left.join("\n- ") + "\n";
        return out + "\n`SHA256SUMS` has each file's checksum: `shasum -a 256 -c SHA256SUMS` in this folder says whether they are whole.\n";
    }

    Registry& r_;
    Context& c_;
    const Shuttle& sh_;
    const Subject& sub_;
    Checklist& list_;
    const bool draft_;
    const fs::path folder_;
    const std::map<QString, QJsonObject> facts_;
    QStringList sources_, files_;
};

const QJsonObject kShuttle{{"type", "string"}, {"x-choices", true}, {"description", "the shuttle's name (shuttle_list)"}};
const std::initializer_list<std::pair<const char*, QJsonObject>> kOf = {{"library", param("string", "library name, of a layout drawn here")}, {"cell", param("string", "its top cell")}, {"view", param("string", "its layout view (default \"layout\")")},
                                                                        {"run", param("string", "or a finished run of the flow: <design>/run.N")}};

QJsonObject briefly(const Shuttle& sh) {
    return {{"name", sh.name}, {"title", sh.json["title"]}, {"about", sh.json["about"]}, {"processes", sh.json["processes"]}, {"where", sh.where}, {"path", sh.path}, {"problems", QJsonArray::fromStringList(sh.problems)}};
}

// "" or what is wrong with a fact's value
QString wrongFact(const QJsonObject& f, const QJsonValue& v) {
    const QString type = f["type"].toString(), name = f["name"].toString();
    if (type == "number") return v.isDouble() ? "" : name + " is a number";
    if (type == "texts") return validate(kTexts, v, name).isEmpty() ? "" : name + " is a list of texts";
    if (type == "map") {
        for (const auto& e : v.toObject()) if (!e.isString() && !e.isNull()) return name + " is a table: each name's text, or null to take it out";
        return v.isObject() ? "" : name + " is a table: {name: text}";
    }
    if (!v.isString()) return name + " is a text";
    if (type == "text" && v.toString().contains('\n')) return name + " is one line";
    if (type == "choice" && !v.toString().isEmpty() && !f["choices"].toArray().contains(v)) return name + " is one of " + strings(f["choices"]).join(", ");
    return "";
}

}  // namespace

void addShipCommands(Registry& r) {
    r.add({"shuttle_list", "The shuttle runs whose requirements are known, each a file (docs/shuttles.md): built in, yours (~/OpenVLSI/shuttles) or the workspace's (shuttles/ beside it), the last named winning. Each one's title, the processes it takes, and what is wrong with its file. With library or run, only those that take what that is drawn on.",
           object({}, {{"library", param("string", "a library with a process attached")}, {"run", param("string", "a run of the flow: <design>/run.N")}}),
           [](Context& c, const QJsonObject& a) {
               QString process;
               if (a.contains("run")) process = readJson(runFolder(c, a["run"].toString()) / "run.json")["platform"].toString();
               else if (a.contains("library")) process = q(platformOf(c.workspace.library(s(a, "library"))).name);
               QJsonArray out;
               for (const auto& [name, sh] : shuttles(c))
                   if (const QStringList takes = strings(sh.json["processes"]); process.isEmpty() || takes.isEmpty() || takes.contains(process)) out.append(briefly(sh));
               return QJsonValue(out);
           },
           true});
    r.add({"shuttle_get", "All a shuttle's file says: what is asked, each with where it was read and when, the sizes there are, and the files wanted; and what is wrong with the file.", object({{"shuttle", kShuttle}}),
           [](Context& c, const QJsonObject& a) {
               const Shuttle sh = shuttleNamed(c, a["shuttle"].toString(), false);
               QJsonObject out = briefly(sh);
               out["content"] = sh.json;
               return QJsonValue(out);
           },
           true});
    r.add({"shuttle_save", "Writes a shuttle's file of your own: a copy of another (from) to start with and edit, or its whole content. Refused when something in the content is wrong, saying where. Returns the file.",
           object({{"shuttle", param("string", "its name: small letters, digits, - and _")}},
                  {{"from", QJsonObject{{"type", "string"}, {"x-choices", true}, {"description", "the shuttle to copy"}}}, {"content", param("object", "the whole file (docs/shuttles.md)")}, {"workspace", param("boolean", "keep it with this workspace, not with all of yours (default false)")}}),
           [](Context& c, const QJsonObject& a) {
               const QString name = a["shuttle"].toString();
               if (!QRegularExpression("^[a-z0-9][a-z0-9_-]*$").match(name).hasMatch() || name == "facts") refuse("a shuttle's name is small letters, digits, - and _, and not facts");
               if (a.contains("from") == a.contains("content")) refuse("give from, a shuttle to copy, or content, the whole file");
               const QString file = (a["workspace"].toBool() ? q(base(c).string()) + "/shuttles" : userShuttles()) + "/" + name + ".json";
               if (a.contains("from") && QFileInfo::exists(file)) refuse(file + " is there already");
               const QJsonObject content = a.contains("from") ? shuttleNamed(c, a["from"].toString()).json : a["content"].toObject();
               if (const QStringList bad = problemsOf(content); !bad.isEmpty()) refuse(few(bad, 5));
               writeFile(file.toStdString(), QByteArray::fromStdString(kit::written(content)));
               return QJsonValue(QJsonObject{{"shuttle", name}, {"path", file}});
           }});
    r.add({"project_get", "What the project says of itself (kept beside the workspace, in <workspace>.project.json): its title, authors, licence, how to test it, what each pin is for, and so on; and the facts there can be, those of one shuttle's own among them.",
           object({}, {{"shuttle", kShuttle}}),
           [](Context& c, const QJsonObject& a) {
               QJsonArray known = commonFacts();
               if (a.contains("shuttle")) for (const auto& f : shuttleNamed(c, a["shuttle"].toString()).json["facts"].toArray()) known.append(f);
               return QJsonValue(QJsonObject{{"facts", project(c)}, {"known", known}, {"file", q(projectFile(c).string())}});
           },
           true});
    r.add({"project_set", "Changes facts of the project: each name with its value, null to take it out; of a table (pins, answers, explained, slots) only the names given change. A name no shuttle knows, or a value of the wrong kind, is refused, and then nothing changes. Returns the facts.",
           object({{"facts", param("object", "{\"title\": \"A counter\", \"pins\": {\"clk\": \"the clock\"}} (project_get says which there are)")}}),
           [](Context& c, const QJsonObject& a) {
               const auto all = shuttles(c);
               QJsonObject now = project(c);
               const QJsonObject given = a["facts"].toObject();
               for (const QString& name : given.keys()) {
                   const QJsonValue v = given[name];
                   std::vector<QJsonObject> as;  // two shuttles may know a fact of one name
                   for (const auto& f : commonFacts()) if (f.toObject()["name"] == name) as.push_back(f.toObject());
                   for (const auto& [n, sh] : all) for (const auto& f : sh.json["facts"].toArray()) if (f.toObject()["name"] == name) as.push_back(f.toObject());
                   if (as.empty()) refuse("there is no fact " + name + " (project_get)");
                   if (v.isNull()) { now.remove(name); continue; }
                   QString why;
                   for (const auto& f : as) if ((why = wrongFact(f, v)).isEmpty()) break;
                   if (!why.isEmpty()) refuse(why);
                   if (!v.isObject()) { now[name] = v; continue; }
                   QJsonObject table = now[name].toObject();
                   for (const QString& k : v.toObject().keys()) {
                       const QJsonValue x = v.toObject()[k];
                       const auto sh = all.find(k.section('/', 0, 0));
                       if ((name == "answers" || name == "slots") && !x.isNull()) {
                           if (sh == all.end()) refuse(name + ": there is no shuttle " + k.section('/', 0, 0));
                           bool there = false;
                           if (name == "answers") for (const auto& q : sh->second.json["requirements"].toArray()) there = there || (q.toObject()["check"] == "ask" && q.toObject()["id"] == k.section('/', 1));
                           else for (const auto& q : sh->second.json["sizes"].toArray()) there = there || q.toObject()["name"] == x;
                           if (!there) refuse(name == "answers" ? "answers: " + k + " is nothing the shuttle is to be asked" : "slots: " + k + " has no size " + x.toString());
                       }
                       if (x.isNull() || x.toString().trimmed().isEmpty()) table.remove(k);
                       else table[k] = x;
                   }
                   now[name] = table;
               }
               writeFile(projectFile(c), QJsonDocument(now).toJson());
               return QJsonValue(now);
           }});
    r.add({"ship_checklist", "What a shuttle asks of a chip, line by line, for a layout drawn here (library, cell) or a run of the flow (run): each line's state (met, not met, not checked, does not apply), what was found, where the requirement was read and when, and a command that mends it or runs the check. "
                             "Read from the reports on disk: one made of another drawing than the present one is not checked, whatever it said. ready is true when all that is required is met; pins are the chip's, and broken the design rules a report of it finds.",
           object({{"shuttle", kShuttle}}, kOf),
           [&r](Context& c, const QJsonObject& a) {
               const Shuttle sh = shuttleNamed(c, a["shuttle"].toString());
               const Subject sub = subjectOf(c, a);
               mustTake(sh, sub);
               Checklist list(r, c, sh, sub);
               return QJsonValue(linesOf(list, sh, sub));
           },
           true});
    r.add({"ship_package", "Writes the folder to hand in: the GDS the checks were of, the netlists, the reports, the project's facts as the shuttle wants them, a README and every file's SHA-256. Refused while something required is not met, naming it; with draft true it is made all the same, "
                           "and says in its files that it is a draft. Nothing is sent anywhere. Returns the folder, its files and what was left out.",
           object({{"shuttle", kShuttle}}, {{"library", param("string", "library name, of a layout drawn here")}, {"cell", param("string", "its top cell")}, {"view", param("string", "its layout view (default \"layout\")")}, {"run", param("string", "or a finished run of the flow: <design>/run.N")},
                                            {"folder", param("string", "the folder to make (default: a new one under shipping/ beside the workspace)")}, {"draft", param("boolean", "make it although something is missing, marked as a draft (default false)")}}),
           [&r](Context& c, const QJsonObject& a) {
               const Shuttle sh = shuttleNamed(c, a["shuttle"].toString());
               const Subject sub = subjectOf(c, a);
               mustTake(sh, sub);
               Checklist list(r, c, sh, sub);
               const QJsonObject lines = linesOf(list, sh, sub);
               const bool draft = a["draft"].toBool();
               if (!draft && !lines["ready"].toBool()) {
                   QStringList what;
                   for (const auto& v : lines["missing"].toArray()) what << v.toObject()["title"].toString() + " (" + v.toObject()["state"].toString() + ": " + v.toObject()["found"].toString() + ")";
                   refuse("it is not ready: " + what.join("; ") + ". With draft it is written all the same, and marked so");
               }
               fs::path folder;
               if (a.contains("folder")) {
                   folder = fs::absolute(s(a, "folder"));
                   if (fs::exists(folder) && !(fs::is_directory(folder) && fs::is_empty(folder))) refuse(q(folder.string()) + " is there already, and not empty");
                   fs::create_directories(folder);
               } else {
                   folder = numberedDirectory(base(c) / "shipping", (sh.name + "_" + q(sub.top)).toStdString() + (draft ? ".draft" : ".")).first;
               }
               try {
                   return QJsonValue(Package(r, c, sh, sub, list, draft, folder).make(lines));
               } catch (...) {
                   std::error_code gone;
                   fs::remove_all(folder, gone);  // made here, or empty before
                   throw;
               }
           },
           true});
}

}  // namespace cmd
