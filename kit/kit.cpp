#include "kit/kit.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <mutex>
#include <set>
#include <stdexcept>

namespace kit {

namespace {

std::mutex g_lock;
std::map<std::string, KitPtr> g_kits;
std::string g_state;  // the folders and times g_kits was read from
uint64_t g_generation = 0;
const char* kBuiltIn = ":/kits";

QString q(const std::string& s) { return QString::fromStdString(s); }

QJsonObject merged(QJsonObject base, const QJsonObject& over);

QString rowName(const QJsonValue& row) {
    const QJsonObject o = row.toObject();
    return o["name"].isString() ? o["name"].toString() : o["layer"].toString();
}
bool table(const QJsonArray& a) { return !a.isEmpty() && std::all_of(a.begin(), a.end(), [](const QJsonValue& v) { return v.isObject() && !rowName(v).isEmpty(); }); }

QJsonArray merged(QJsonArray base, const QJsonArray& over) {
    for (const QJsonValue row : over) {
        const auto at = std::find_if(base.begin(), base.end(), [&](const QJsonValue& b) { return rowName(b) == rowName(row); });
        if (row.toObject()["remove"].toBool()) {
            if (at != base.end()) base.erase(at);
        } else if (at != base.end()) {
            *at = merged(at->toObject(), row.toObject());
        } else {
            base.append(row);
        }
    }
    return base;
}

QJsonObject merged(QJsonObject base, const QJsonObject& over) {
    for (auto it = over.begin(); it != over.end(); ++it) {
        const QJsonValue was = base.value(it.key());
        if (was.isObject() && it.value().isObject()) base.insert(it.key(), merged(was.toObject(), it.value().toObject()));
        else if (was.isArray() && it.value().isArray() && table(was.toArray()) && table(it.value().toArray())) base.insert(it.key(), merged(was.toArray(), it.value().toArray()));
        else base.insert(it.key(), it.value());
    }
    return base;
}

struct Raw { std::string where, folder, error; QJsonObject json; };

Raw rawFrom(const std::string& folder, const std::string& where) {
    Raw r{where, folder, "", {}};
    QFile f(q(folder) + "/kit.json");
    if (!f.open(QIODevice::ReadOnly)) return r.error = "it has no kit.json", r;
    const QByteArray text = f.readAll();
    QJsonParseError e;
    const QJsonDocument d = QJsonDocument::fromJson(text, &e);
    if (e.error != QJsonParseError::NoError) {
        const QByteArray before = text.left(e.offset);
        r.error = "kit.json line " + std::to_string(before.count('\n') + 1) + ", column " + std::to_string(e.offset - before.lastIndexOf('\n')) + ": " + e.errorString().toStdString();
    } else if (!d.isObject()) {
        r.error = "kit.json is not an object: { ... }";
    }
    r.json = d.object();
    return r;
}

const std::map<QString, Part>& parts() {
    static const std::map<QString, Part> all = [] {
        std::map<QString, Part> out;
        const QJsonObject json = fields().value("parts").toObject();
        const auto texts = [](const QJsonValue& v) { QStringList l; for (const auto& e : v.toArray()) l << e.toString(); return l; };
        for (auto it = json.begin(); it != json.end(); ++it) {
            const QJsonObject o = it.value().toObject();
            Part p{o.value("title").toString(), o.value("about").toString(), o.contains("rows"), o.value("rows").toString(), {}};
            for (const auto& v : o.value("fields").toArray()) {
                const QJsonArray f = v.toArray();
                const QJsonObject more = f.at(3).toObject();
                const QString name = f.at(0).toString(), as = more.value("as").toString(it.key().isEmpty() ? name : it.key() + "." + name);
                p.fields.push_back({name, f.at(1).toString(), f.at(2).toString(), f.at(1) == "part" ? as : "", more.value("title").toString(json.value(as).toObject().value("title").toString()), texts(more.value("values")), texts(more.value("for")), more.value("fixed").toBool()});
            }
            out[it.key()] = p;
        }
        return out;
    }();
    return all;
}

// raw: every kit by name, for what one extends
Kit resolved(const std::string& name, const Raw& r, const std::map<std::string, Raw>& raw) {
    Kit k{name, r.where, {r.folder}, r.json, r.json, {}, r.error};
    std::set<std::string> seen{name};
    // the kits below, nearest first: its own fields over theirs
    for (QJsonValue from = r.json.value("extends"); k.error.empty() && from.isString();) {
        const std::string base = from.toString().toStdString();
        const auto at = raw.find(base);
        if (!seen.insert(base).second) k.error = "it extends itself, through " + base;
        else if (at == raw.end()) k.error = "it extends " + base + ", and there is no such kit";
        else if (!at->second.error.empty()) k.error = "it extends " + base + ", which cannot be read: " + at->second.error;
        else {
            k.json = merged(at->second.json, k.json), k.base = merged(at->second.json, k.base);
            k.folders.push_back(at->second.folder);
            from = at->second.json.value("extends");
        }
    }
    // a layout is attached to its process by name: a kit's own, unless it says another
    if (QJsonObject layout = k.json.value("layout").toObject(); !layout.isEmpty() && r.json.value("layout").toObject().value("process").toString().isEmpty()) layout["process"] = q(name), k.json["layout"] = layout;
    return k;
}

std::vector<std::pair<std::string, std::string>> places(const std::string& workspace) {  // where, folder: the last first, so that the first wins
    std::vector<std::pair<std::string, std::string>> out{{"built in", kBuiltIn}, {"yours", userFolder()}};
    if (!workspace.empty()) out.push_back({"workspace", workspace + "/kits"});
    return out;
}

std::map<std::string, Raw> gather(const std::string& workspace) {
    std::map<std::string, Raw> raw;
    for (const auto& [where, folder] : places(workspace))
        for (const QFileInfo& d : QDir(q(folder)).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot))
            if (QFileInfo::exists(d.filePath() + "/kit.json")) raw[d.fileName().toStdString()] = rawFrom(d.filePath().toStdString(), where);
    return raw;
}

std::string stateOf(const std::string& workspace) {
    std::string s;
    std::error_code gone;  // one deleted meanwhile has another time, which is all that is asked
    for (const auto& [where, folder] : places(workspace)) {
        s += folder + "\n";
        if (where == "built in") continue;
        for (const QFileInfo& d : QDir(q(folder)).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot))
            for (const QFileInfo& f : QDir(d.filePath()).entryInfoList(QDir::Files))
                s += f.filePath().toStdString() + " " + std::to_string((long long)std::filesystem::last_write_time(f.filesystemFilePath(), gone).time_since_epoch().count()) + " " + std::to_string(f.size()) + "\n";
    }
    return s;
}

void readAll(const std::string& workspace, const std::string& state) {
    const std::map<std::string, Raw> raw = gather(workspace);
    g_kits.clear();
    for (const auto& [name, r] : raw) g_kits[name] = std::make_shared<Kit>(resolved(name, r, raw));
    g_state = state;
    ++g_generation;
}

void once() {  // the kits there are without a workspace, for who asks before any command ran
    if (!g_generation) readAll("", stateOf(""));
}

}  // namespace

QJsonObject fields() {
    static const QJsonObject all = [] {
        QFile f(QString(kBuiltIn) + "/fields.json");
        if (!f.open(QIODevice::ReadOnly)) throw std::logic_error("kits/fields.json is not in the program");
        return QJsonDocument::fromJson(f.readAll()).object();
    }();
    return all;
}

const Part* partAt(const QStringList& path, bool named, bool* row) {
    const auto& all = parts();
    const Part* at = &all.at("");
    bool inRow = false;
    for (const QString& name : path) {
        if (named && at->table && !inRow) { inRow = true; continue; }
        const auto f = std::find_if(at->fields.begin(), at->fields.end(), [&](const Field& x) { return x.name == name && x.type == "part"; });
        if (f == at->fields.end()) return nullptr;
        at = &all.at(f->as), inRow = false;
    }
    if (row) *row = inRow;
    return at;
}

std::string userFolder() {
    if (const char* own = std::getenv("OPENVLSI_KITS")) return own;
    return QDir::homePath().toStdString() + "/OpenVLSI/kits";
}

void refresh(const std::string& workspace, bool written) {
    const std::string state = stateOf(workspace);
    const std::lock_guard<std::mutex> hold(g_lock);
    if (written || state != g_state) readAll(workspace, state);
}

std::vector<KitPtr> all() {
    const std::lock_guard<std::mutex> hold(g_lock);
    once();
    std::vector<KitPtr> out;
    for (const auto& [name, k] : g_kits) out.push_back(k);
    return out;
}

KitPtr find(const std::string& name) {
    const std::lock_guard<std::mutex> hold(g_lock);
    once();
    const auto at = g_kits.find(name);
    return at == g_kits.end() ? nullptr : at->second;
}

uint64_t generation() {
    const std::lock_guard<std::mutex> hold(g_lock);
    once();
    return g_generation;
}

KitPtr read(const std::string& folder) {
    std::map<std::string, Raw> raw = gather("");
    const std::string name = QFileInfo(q(folder)).fileName().toStdString();
    const Raw own = rawFrom(folder, "folder");
    return std::make_shared<Kit>(resolved(name, own, raw));
}

std::string text(const Kit& k, const std::string& file) {
    for (const auto& folder : k.folders)
        if (QFile f(q(folder + "/" + file)); f.open(QIODevice::ReadOnly)) return f.readAll().toStdString();
    return "";
}

std::string path(const Kit& k, const std::string& file) {
    for (const auto& folder : k.folders)
        if (folder.rfind(":", 0) != 0 && QFileInfo::exists(q(folder + "/" + file))) return folder + "/" + file;
    return "";
}

namespace {
// Reading order; what is not here follows by name
int placeOf(const QString& key) {
    static const QStringList order = {"name", "extends", "title", "about", "layer", "gds", "color", "check", "from", "to", "process", "unit_um", "grid_um", "pin_datatype", "label_datatype", "any_angle", "layers", "metals", "vias", "rules",
                                      "min_width_um", "min_space_um", "min_area_um2", "cut_um", "space_um", "layout", "devices", "planar", "ties", "cells", "placement", "make", "polarity", "checks", "digital", "deck", "time_unit", "supply_v", "liberty", "corners"};
    const auto at = order.indexOf(key);
    return at < 0 ? int(order.size()) : int(at);
}
void write(QString& out, const QJsonValue& v, int depth, bool oneLine) {
    const QString in(2 * (depth + 1), ' '), end(2 * depth, ' ');
    if (v.isObject()) {
        const QJsonObject o = v.toObject();
        QStringList keys = o.keys();
        std::stable_sort(keys.begin(), keys.end(), [](const QString& a, const QString& b) { return placeOf(a) < placeOf(b); });
        if (keys.isEmpty()) { out += "{}"; return; }
        out += oneLine ? "{" : "{\n";
        for (int k = 0; k < keys.size(); ++k) {
            const QByteArray name = QJsonDocument(QJsonArray{keys[k]}).toJson(QJsonDocument::Compact);
            out += (oneLine ? QString() : in) + QString::fromUtf8(name.mid(1, name.size() - 2)) + ": ";
            write(out, o.value(keys[k]), depth + 1, oneLine);
            if (k + 1 < keys.size()) out += oneLine ? ", " : ",";
            if (!oneLine) out += "\n";
        }
        out += oneLine ? "}" : end + "}";
    } else if (v.isArray()) {
        const QJsonArray a = v.toArray();
        const bool rows = !oneLine && std::any_of(a.begin(), a.end(), [](const QJsonValue& e) { return e.isObject(); });
        out += rows ? "[\n" : "[";
        for (int k = 0; k < a.size(); ++k) {
            if (rows) out += in;
            write(out, a[k], depth + 1, true);
            if (k + 1 < a.size()) out += rows ? "," : ", ";
            if (rows) out += "\n";
        }
        out += rows ? end + "]" : "]";
    } else {
        const QByteArray text = QJsonDocument(QJsonArray{v}).toJson(QJsonDocument::Compact);
        out += QString::fromUtf8(text.mid(1, text.size() - 2));
    }
}

// own: the kit's file here; base: what the kit it extends has here
QJsonValue put(const QJsonValue& own, const QJsonValue& base, const std::vector<std::string>& path, size_t at, const QJsonValue& value) {
    if (at == path.size()) return value;
    const QString key = q(path[at]);
    const bool last = at + 1 == path.size();
    QStringList above;
    for (size_t n = 0; n < at; ++n) above << q(path[n]);
    bool row = false;
    const Part* part = partAt(above, true, &row);
    const QString id = part && part->table && !row ? part->key : "";
    if (!id.isEmpty() && (own.isArray() || own.isUndefined())) {
        QJsonArray rows = own.toArray();
        const QJsonArray all = base.toArray();
        const auto named = [&](const QJsonArray& a) { return std::find_if(a.begin(), a.end(), [&](const QJsonValue& r) { return r.toObject().value(id).toString() == key; }); };
        const auto here = named(rows), there = named(all);
        const bool inherited = there != all.end();
        const QJsonValue baseRow = inherited ? QJsonValue(*there) : QJsonValue(QJsonValue::Undefined);
        const int index = here == rows.end() ? -1 : int(here - rows.begin());
        if (last && value.isNull()) {
            if (index < 0 && !inherited) throw std::invalid_argument("there is no " + path[at] + " to take out");
            if (index >= 0) rows.removeAt(index);
            if (inherited) rows.append(QJsonObject{{id, key}, {"remove", true}});
            return rows.isEmpty() ? QJsonValue(QJsonValue::Undefined) : QJsonValue(rows);
        }
        if (inherited && at + 2 == path.size() && q(path[at + 1]) == id && value != QJsonValue(key)) throw std::invalid_argument(path[at] + " comes from the kit it extends: take it out, and add one of the name you want");
        QJsonValue row = put(index < 0 ? QJsonValue(QJsonObject{{id, key}}) : QJsonValue(rows[index]), baseRow, path, at + 1, value);
        if (value.isNull() && inherited && (row.isUndefined() || row.toObject() == QJsonObject{{id, key}})) {  // nothing of its own is left in it
            if (index >= 0) rows.removeAt(index);
            return rows.isEmpty() ? QJsonValue(QJsonValue::Undefined) : QJsonValue(rows);
        }
        if (row.isUndefined()) row = QJsonObject();
        if (!row.isObject()) throw std::invalid_argument("a row of " + path[at - 1] + " is an object");
        if (row.toObject().value(id).toString().isEmpty()) {
            QJsonObject o = row.toObject();
            o.insert(id, key);
            row = o;
        }
        if (index < 0) rows.append(row);
        else rows[index] = row;
        return rows;
    }
    if (own.isArray()) throw std::invalid_argument(path[at - 1] + " is a list: give all of it at once");
    if (!own.isUndefined() && !own.isObject() && !own.isNull()) throw std::invalid_argument(path[at - 1] + " is a value: nothing lies below it");
    QJsonObject o = own.toObject();
    if (last && value.isNull()) {
        if (!o.contains(key)) throw std::invalid_argument("the kit's own file has no " + path[at] + (base.toObject().contains(key) ? " (it comes from the kit it extends)" : ""));
        o.remove(key);
        return o.isEmpty() ? QJsonValue(QJsonValue::Undefined) : QJsonValue(o);
    }
    o.insert(key, put(o.contains(key) ? QJsonValue(o.value(key)) : QJsonValue(QJsonValue::Undefined), base.toObject().value(key), path, at + 1, value));  // (nothing left below: insert of an undefined value takes the key out)
    return o.isEmpty() ? QJsonValue(QJsonValue::Undefined) : QJsonValue(o);
}
}  // namespace

std::string written(const QJsonObject& json) {
    QString out;
    write(out, json, 0, false);
    return out.toStdString() + "\n";
}

QJsonObject changed(const Kit& k, const std::vector<std::string>& path, const QJsonValue& value) {
    if (path.empty()) throw std::invalid_argument("a path names at least one field");
    return put(k.own, k.base, path, 0, value).toObject();
}

// ── Reader ──
void Reader::problem(const std::string& what) const { problems_->push_back((at_.empty() ? "the kit" : at_) + " " + what); }
void Reader::problem(const char* key, const std::string& what) const { problems_->push_back(place(key) + " " + what); }

double Reader::number(const char* key, double otherwise, double least) const {
    const QJsonValue v = o_.value(key);
    if (v.isUndefined()) return otherwise;
    if (!v.isDouble()) return problem(key, "is not a number"), otherwise;
    if (v.toDouble() < least) return problem(key, "is " + QString::number(v.toDouble()).toStdString() + ", under " + QString::number(least).toStdString()), otherwise;
    return v.toDouble();
}
double Reader::required(const char* key, double least) const {
    if (!has(key)) return problem(key, "is missing"), std::max(least, 0.0);
    return number(key, std::max(least, 0.0), least);
}
std::string Reader::text(const char* key, const std::string& otherwise) const {
    const QJsonValue v = o_.value(key);
    if (v.isUndefined()) return otherwise;
    if (!v.isString()) return problem(key, "is not text"), otherwise;
    return v.toString().toStdString();
}
std::string Reader::requiredText(const char* key) const {
    if (!has(key)) return problem(key, "is missing"), "";
    const std::string v = text(key);
    if (v.empty() && o_.value(key).isString()) problem(key, "is empty");
    return v;
}
bool Reader::flag(const char* key, bool otherwise) const {
    const QJsonValue v = o_.value(key);
    if (v.isUndefined()) return otherwise;
    if (!v.isBool()) return problem(key, "is not true or false"), otherwise;
    return v.toBool();
}
std::vector<std::string> Reader::texts(const char* key) const {
    std::vector<std::string> out;
    const QJsonValue v = o_.value(key);
    if (v.isUndefined()) return out;
    if (!v.isArray()) return problem(key, "is not a list"), out;
    for (const auto& e : v.toArray()) {
        if (!e.isString()) return problem(key, "holds something that is not text"), out;
        out.push_back(e.toString().toStdString());
    }
    return out;
}
Reader Reader::object(const char* key) const {
    const QJsonValue v = o_.value(key);
    if (!v.isUndefined() && !v.isObject()) problem(key, "is not an object: { ... }");
    return {v.toObject(), place(key), problems_};
}
std::vector<Reader> Reader::rows(const char* key) const {
    std::vector<Reader> out;
    const QJsonValue v = o_.value(key);
    if (v.isUndefined()) return out;
    if (!v.isArray()) return problem(key, "is not a list: [ ... ]"), out;
    const QJsonArray a = v.toArray();
    for (int k = 0; k < int(a.size()); ++k) {
        const std::string at = place(key) + "[" + std::to_string(k) + "]";
        if (a[k].isObject()) out.push_back({a[k].toObject(), at, problems_});
        else problems_->push_back(at + " is not an object: { ... }");
    }
    return out;
}
void Reader::known() const {
    static const QRegularExpression index("\\[\\d+\\]");
    const Part* p = partAt(q(at_).remove(index).split('.', Qt::SkipEmptyParts), false);
    if (!p) throw std::logic_error("kits/fields.json does not describe " + at_);
    const QString make = o_.value("make").toString();
    QStringList list;
    for (const auto& f : p->fields) if (f.makes.isEmpty() || f.makes.contains(make)) list << f.name;
    for (auto it = o_.begin(); it != o_.end(); ++it)
        if (!list.contains(it.key())) problems_->push_back((at_.empty() ? "" : at_ + ".") + it.key().toStdString() + " is not known here (known: " + list.join(", ").toStdString() + ")");
}

}  // namespace kit
