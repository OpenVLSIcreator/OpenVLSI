#include "app/lessons.h"

#include "kit/kit.h"
#include "sim/calc.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSettings>
#include <QTimer>

#include <algorithm>
#include <filesystem>
#include <functional>
#include <map>
#include <set>
#include <stdexcept>

namespace app {

namespace {

namespace fs = std::filesystem;
const char* kBuiltIn = ":/lessons";
const QString kKept = "lessons";  // how far each has gone, {workspace: {lesson: step}}

[[noreturn]] void refuse(const QString& why) { throw std::runtime_error(why.toStdString()); }
QJsonObject object(const QJsonValue& v) { return v.toObject(); }

// The folders lessons are looked for in, the last first, so that the first wins
std::vector<std::pair<QString, QString>> folders(const QString& workspaceFile) {
    const QString own = qEnvironmentVariable("OPENVLSI_LESSONS", QDir::homePath() + "/OpenVLSI/lessons");
    return {{"built in", kBuiltIn}, {"yours", own}, {"workspace", QFileInfo(workspaceFile).absolutePath() + "/lessons"}};
}

QJsonObject readJson(const QString& file, QStringList* problems) {
    QFile f(file);
    const QString name = QFileInfo(file).fileName();
    if (!f.open(QIODevice::ReadOnly)) return problems->append(name + ": cannot be read"), QJsonObject();
    const QByteArray text = f.readAll();
    QJsonParseError e;
    const QJsonDocument d = QJsonDocument::fromJson(text, &e);
    if (e.error != QJsonParseError::NoError) {
        const QByteArray before = text.left(e.offset);
        problems->append(QString("%1 line %2, column %3: %4").arg(name).arg(before.count('\n') + 1).arg(e.offset - before.lastIndexOf('\n')).arg(e.errorString()));
    } else if (!d.isObject()) {
        problems->append(name + " is not an object: { ... }");
    }
    return d.object();
}

const QRegularExpression& marked() {
    static const QRegularExpression word("\\[\\[([^\\]|]+)(?:\\|([^\\]]+))?\\]\\]");  // [[net]] or [[net|nets]]
    return word;
}
const QRegularExpression& placeholder() {
    static const QRegularExpression name("\\{([a-z_][a-z0-9_]*)\\}");
    return name;
}

// ── Reading a file: every field looked at, each mistake with its place ──
class Check {
public:
    Check(const cmd::Registry& registry, const QJsonObject& words, const QJsonObject& needs, std::vector<std::string>* problems)
        : registry_(registry), words_(words), needs_(needs), problems_(problems) {}

    void lesson(const QJsonObject& json) {
        const kit::Reader l(json, "", problems_);
        known(l, {"title", "about", "minutes", "order", "track", "level", "model_tier", "prereqs", "library", "process", "design", "needs", "names", "drawings", "words", "setup", "steps"});
        said(l, "title"), said(l, "about");
        l.required("minutes", 1);
        l.number("order", 0);
        l.text("track");
        l.text("level");
        l.text("model_tier");
        l.texts("prereqs");
        for (const char* key : {"library", "design"}) {
            static const QRegularExpression good("^[A-Za-z][A-Za-z0-9_]*$");
            if ((key == std::string("library") || l.has(key)) && !good.match(QString::fromStdString(l.requiredText(key))).hasMatch()) l.problem(key, "is a name of letters, digits and _, and starts with a letter");
        }
        l.text("process");
        placeholders_ << "library";
        if (l.has("design")) placeholders_ << "design";
        drawings_ = json.value("drawings").toObject().keys();
        names_ = json.value("names").toObject().keys();
        for (const auto& need : l.texts("needs"))
            if (!needs_.contains(QString::fromStdString(need))) l.problem("needs", "names " + need + ", which needs.json does not say (it has " + needs_.keys().join(", ").toStdString() + ")");
        maps(l, "words", [&](const kit::Reader& all, const char* word) { all.requiredText(word); });
        maps(l, "names", [&](const kit::Reader& all, const char* name) {
            const kit::Reader r = all.object(name);
            known(r, {"read", "arguments", "at"});
            reading(r);
        });
        for (const QString& name : names_) circle(l, name, {name});
        maps(l, "drawings", [&](const kit::Reader& all, const char* name) {
            const kit::Reader r = all.object(name);
            known(r, {"pins", "instances", "wires", "labels"});
            for (const char* key : {"pins", "instances", "wires", "labels"}) r.rows(key);
        });
        for (const auto& r : l.rows("setup")) run(r);
        const auto steps = l.rows("steps");
        if (!l.has("steps")) l.problem("steps", "is missing");
        else if (steps.empty() && json.value("steps").isArray()) l.problem("steps", "has none");
        for (const auto& s : steps) {
            known(s, {"title", "do", "why", "look", "predict", "industry", "math", "hints", "quiz", "golden", "view", "show", "done", "run"});
            for (const char* key : {"title", "do", "why", "look"}) said(s, key);
            if (s.has("predict")) said(s, "predict");
            if (s.has("industry")) said(s, "industry");
            if (s.has("math")) said(s, "math");
            if (s.has("hints")) {
                const auto hs = s.texts("hints");
                for (const auto& h : hs) {
                    const QString qh = QString::fromStdString(h);
                    for (auto it = marked().globalMatch(qh); it.hasNext();)
                        if (const QString w = it.next().captured(1); !words_.contains(w))
                            s.problem("hints", "marks [[" + w.toStdString() + "]], which no words explain (words here, or words.json)");
                }
            }
            if (s.has("quiz")) {
                const kit::Reader q = s.object("quiz");
                known(q, {"question", "choices", "answer", "explain"});
                said(q, "question");
                const auto ch = q.texts("choices");
                if (ch.size() < 2) q.problem("choices", "needs at least 2 choices");
                q.required("answer", 0);
                said(q, "explain");
            }
            if (s.has("golden")) {
                const kit::Reader g = s.object("golden");
                known(g, {"formula", "expected", "tolerance_pct", "unit"});
                g.requiredText("formula");
                g.required("expected", 0);
                g.number("tolerance_pct", 5.0);
                g.text("unit");
            }
            if (s.has("view")) view(s, "view");
            const auto show = s.rows("show");
            if (show.empty()) s.problem("show", "is missing: where in the window the step is done");
            for (const auto& p : show) place(p);
            checks(s);
            const auto runs = s.rows("run");
            if (runs.empty()) s.problem("run", "is missing: the step's own commands, for who is stuck");
            for (const auto& r : runs) run(r);
        }
    }

    void need(const kit::Reader& n) {
        known(n, {"title", "how", "button", "form", "done"});
        said(n, "title"), said(n, "how");
        checks(n);
        if (n.has("button") != n.has("form")) n.problem("button", "and form come together: what it says, and the command whose form it opens");
        if (!n.has("form")) return;
        n.requiredText("button");
        const kit::Reader f = n.object("form");
        known(f, {"command", "arguments"});
        const cmd::Command* c = command(f, "command");
        for (const QString& key : f.object("arguments").json().keys())
            if (c && !object(c->params.value("properties")).contains(key)) f.problem("arguments", "has " + key.toStdString() + ", which " + c->name.toStdString() + " does not take");
    }

private:
    static std::string joined(const QStringList& l) { return l.join(", ").toStdString(); }

    void known(const kit::Reader& r, const QStringList& fields) const {
        for (const QString& key : r.json().keys())
            if (!fields.contains(key)) problems_->push_back((r.at().empty() ? "" : r.at() + ".") + key.toStdString() + " is not known here (known: " + joined(fields) + ")");
    }
    template <typename F>
    void maps(const kit::Reader& l, const char* key, F each) const {
        const kit::Reader all = l.object(key);
        for (const QString& name : all.json().keys()) each(all, name.toUtf8().constData());
    }
    // A text a person reads: there, and its marked words explained
    void said(const kit::Reader& r, const char* key) const {
        const QString text = QString::fromStdString(r.requiredText(key));
        for (auto it = marked().globalMatch(text); it.hasNext();)
            if (const QString w = it.next().captured(1); !words_.contains(w)) r.problem(key, "marks [[" + w.toStdString() + "]], which no words explain (words here, or words.json)");
    }
    void view(const kit::Reader& r, const char* key) const {
        if (QString::fromStdString(r.requiredText(key)).count('/') != 1) r.problem(key, "is a cell and its view, as inv/schematic");
    }
    const cmd::Command* command(const kit::Reader& r, const char* key) const {
        const QString name = QString::fromStdString(r.requiredText(key));
        const cmd::Command* c = registry_.find(name);
        if (!c && !name.isEmpty()) r.problem(key, "is " + name.toStdString() + ", and there is no such command (api_list)");
        return c;
    }
    void unknownNames(const kit::Reader& r, const char* key, const QJsonValue& v) const {
        if (v.isString()) {
            for (auto it = placeholder().globalMatch(v.toString()); it.hasNext();)
                if (const QString n = it.next().captured(1); !placeholders_.contains(n) && !names_.contains(n))
                    r.problem(key, "has {" + n.toStdString() + "}, which is not known (known: " + joined(placeholders_ + names_) + ")");
        }
        for (const auto& e : v.toArray()) unknownNames(r, key, e);
        for (const auto& e : v.toObject()) unknownNames(r, key, e);
    }
    void arguments(const kit::Reader& r, const cmd::Command& c) const {
        QJsonObject args = r.object("arguments").json(), schema = c.params;
        unknownNames(r, "arguments", args);
        // one that is wholly a name's value is of no known type until then
        QJsonArray required = schema.value("required").toArray();
        for (const QString& key : args.keys())
            if (const auto m = placeholder().match(args.value(key).toString()); m.hasMatch() && m.capturedLength() == args.value(key).toString().size() && names_.contains(m.captured(1)) && object(schema.value("properties")).contains(key)) {
                args.remove(key);
                for (int k = int(required.size()) - 1; k >= 0; --k) if (required[k] == key) required.removeAt(k);
            }
        schema.insert("required", required);
        if (const QString wrong = cmd::validate(schema, args, QString::fromStdString(r.at()) + ".arguments"); !wrong.isEmpty()) problems_->push_back(wrong.toStdString() + " (" + c.name.toStdString() + ")");
    }
    void reading(const kit::Reader& r) const {
        const cmd::Command* c = command(r, "read");
        if (!c) return;
        // asked for every second: it may not change anything, nor bring a window to the front each time
        static const QRegularExpression fronts("^(editor_|waveform_(?!list)|ui_(?!state|tabs)|lesson_)|_view(_|$)|^(ade_run|ade_stop|simulate|flow_run|verify_drc|verify_lvs|test_run|kit_create|kit_set|rtl_write)");
        if (!c->readOnly || fronts.match(c->name).hasMatch()) r.problem("read", "is " + c->name.toStdString() + ", which does something: a check only reads the design (ui_state says what is open)");
        else arguments(r, *c);
        const QJsonValue at = r.json().value("at");
        if (!at.isUndefined() && !at.isArray()) return r.problem("at", "is not a list: the way to the value, as [\"points\", 0, \"value\"]");
        for (const auto& e : at.toArray())
            if (!e.isString() && !e.isDouble() && !e.isObject()) r.problem("at", "holds a name, a number (-1: the last) or {\"field\": value}, which keeps a list's rows");
        unknownNames(r, "at", at);
    }
    void checks(const kit::Reader& r) const {
        const auto rows = r.rows("done");
        if (rows.empty()) r.problem("done", "is missing: how the app sees that it is done");
        for (const auto& c : rows) {
            said(c, "say");
            if (c.has("circuit") == c.has("read")) {
                c.problem("is a read or a circuit, one of the two");
            } else if (c.has("circuit")) {
                known(c, {"say", "circuit"});
                circuit(c.object("circuit"));
            } else {
                known(c, {"say", "read", "arguments", "at", "is", "least", "most", "holds", "there"});
                reading(c);
                int tests = 0;
                for (const char* key : {"is", "holds", "there"}) tests += c.has(key);
                tests += c.has("least") || c.has("most");
                if (tests != 1) c.problem("asks one thing of what it reads: is, holds, there, or least and most");
                c.number("least", 0), c.number("most", 0), c.flag("there");
                unknownNames(c, "is", c.json().value("is"));
                unknownNames(c, "holds", c.json().value("holds"));
            }
        }
    }
    void circuit(const kit::Reader& c) const {
        known(c, {"view", "devices", "pins", "named"});
        view(c, "view");
        std::set<std::string> nets;
        const auto devices = c.rows("devices");
        if (devices.empty()) c.problem("devices", "is missing");
        for (const auto& d : devices) {
            known(d, {"cell", "joins", "swap", "params"});
            d.requiredText("cell");
            const kit::Reader joins = d.object("joins");
            for (const QString& pin : joins.json().keys()) nets.insert(joins.requiredText(pin.toUtf8().constData()));
            if (const auto s = d.texts("swap"); d.has("swap") && (s.size() != 2 || s[0] == s[1] || (!joins.has(s[0].c_str()) && !joins.has(s[1].c_str())))) d.problem("swap", "is two of its pins that are alike, as [\"D\", \"S\"]");
            const QJsonObject params = d.object("params").json();
            for (auto it = params.begin(); it != params.end(); ++it) {
                const QJsonArray range = it.value().toArray();
                bool good = range.size() == 2;
                for (const auto& v : range) {
                    try {
                        sim::siNumber(v.toString().toStdString());
                    } catch (const std::exception&) {
                        good = false;
                    }
                }
                if (!good) d.problem("params", "gives " + it.key().toStdString() + " a least and a most, as [\"0.9u\", \"1.1u\"]");
            }
        }
        for (const char* key : {"pins", "named"})
            for (const auto& n : c.texts(key))
                if (!nets.count(n)) c.problem(key, "has " + n + ", which none of its devices joins");
    }
    void place(const kit::Reader& p) const {
        known(p, {"kind", "text", "x", "y"});
        const QString kind = QString::fromStdString(p.requiredText("kind"));
        const cmd::Command* c = registry_.find("ui_locate");
        const QJsonArray kinds = object(object(c ? c->params.value("properties") : QJsonValue()).value("kind")).value("enum").toArray();
        QStringList list;
        for (const auto& k : kinds) list << k.toString();
        if (c && !kind.isEmpty() && !list.contains(kind)) p.problem("kind", "is " + kind.toStdString() + " (known: " + joined(list) + ")");
        else if (kind.endsWith("_point")) p.required("x"), p.required("y");
        else if (kind != "window" && kind != "console" && kind != "plot") p.requiredText("text");
        unknownNames(p, "text", p.json().value("text"));
    }
    void run(const kit::Reader& r) const {
        if (r.has("command") + r.has("draw") + r.has("clear") != 1) return r.problem("is a command, a draw or a clear, one of the three");
        if (r.has("command")) {
            known(r, {"command", "arguments", "try"});
            r.flag("try");
            if (const cmd::Command* c = command(r, "command")) {
                if (c->name.startsWith("lesson_")) r.problem("command", "is a lesson's own");
                else arguments(r, *c);
            }
        } else if (r.has("draw")) {
            known(r, {"draw", "parts"});
            view(r, "draw");
            const auto parts = r.texts("parts");
            if (parts.empty()) r.problem("parts", "is missing: which of the drawings");
            for (const auto& p : parts)
                if (!drawings_.contains(QString::fromStdString(p))) r.problem("parts", "has " + p + ", which drawings does not (it has " + joined(drawings_) + ")");
        } else {
            known(r, {"clear"});
            view(r, "clear");
        }
    }
    // A name that is found by way of itself
    void circle(const kit::Reader& l, const QString& name, const QStringList& way) const {
        std::function<QStringList(const QJsonValue&)> uses = [&](const QJsonValue& v) {
            QStringList out;
            for (auto it = placeholder().globalMatch(v.toString()); it.hasNext();) out << it.next().captured(1);
            for (const auto& e : v.toArray()) out << uses(e);
            for (const auto& e : v.toObject()) out << uses(e);
            return out;
        };
        for (const QString& next : uses(l.json().value("names").toObject().value(name))) {
            if (next == way.first()) return l.object("names").problem(name.toUtf8().constData(), "is found by way of itself");
            if (names_.contains(next) && !way.contains(next)) circle(l, next, way + QStringList{next});
        }
    }

    const cmd::Registry& registry_;
    const QJsonObject &words_, &needs_;
    std::vector<std::string>* problems_;
    QStringList placeholders_, names_, drawings_;
};

QJsonObject merged(QJsonObject base, const QJsonObject& over) {
    for (auto it = over.begin(); it != over.end(); ++it) base.insert(it.key(), it.value());
    return base;
}

// words.json or needs.json, of every folder together
QJsonObject shared(const QString& workspaceFile, const char* name, QStringList* problems) {
    QJsonObject out;
    for (const auto& [where, folder] : folders(workspaceFile))
        if (const QString file = folder + "/" + name; QFileInfo::exists(file)) out = merged(out, readJson(file, problems));
    return out;
}

QStringList texts(const std::vector<std::string>& v) {
    QStringList out;
    for (const auto& s : v) out << QString::fromStdString(s);
    return out;
}

}  // namespace

Lessons::Lessons(Session& session, QObject* parent) : QObject(parent), session_(session), watch_(new QTimer(this)) {
    // What a person does shows in the next moment; what a run in the background does, and which tabs are open, no signal says
    watch_->setInterval(1000);
#ifndef Q_OS_WASM  // a page has no event loop here: it asks after each change (web/core/window.cpp)
    connect(watch_, &QTimer::timeout, this, &Lessons::look);
    connect(&session_, &Session::changed, this, [this] { if (running() && !busy_) QTimer::singleShot(0, this, &Lessons::look); });
#endif
}

QJsonObject Lessons::words(QStringList* problems) const {
    QStringList own;
    const QJsonObject all = shared(session_.workspaceFile(), "words.json", problems ? problems : &own);
    return running() ? merged(all, object(now_.json.value("words"))) : all;
}

Lesson Lessons::read(const QString& file) const {
    Lesson l{QFileInfo(file).completeBaseName(), "file", file, {}, {}};
    l.json = readJson(file, &l.problems);
    if (!l.problems.isEmpty()) return l;
    QStringList around;
    std::vector<std::string> problems;
    const QJsonObject words = merged(shared(session_.workspaceFile(), "words.json", &around), object(l.json.value("words"))), needs = shared(session_.workspaceFile(), "needs.json", &around);
    Check check(session_.registry(), words, needs, &problems);
    check.lesson(l.json);
    for (const auto& n : l.json.value("needs").toArray())
        if (needs.contains(n.toString())) check.need({object(needs.value(n.toString())), "needs.json " + n.toString().toStdString(), &problems});
    l.problems = around + texts(problems);
    return l;
}

std::vector<Lesson> Lessons::all() const {
    std::map<QString, Lesson> found;
    for (const auto& [where, folder] : folders(session_.workspaceFile()))
        for (const QFileInfo& f : QDir(folder).entryInfoList({"*.json"}, QDir::Files)) {
            if (f.fileName() == "words.json" || f.fileName() == "needs.json") continue;
            Lesson l = read(f.filePath());
            l.where = where;
            found[l.id] = l;
        }
    std::vector<Lesson> out;
    for (auto& [id, l] : found) out.push_back(std::move(l));
    std::stable_sort(out.begin(), out.end(), [](const Lesson& a, const Lesson& b) { return a.json.value("order").toDouble(1000) < b.json.value("order").toDouble(1000); });
    return out;
}

QJsonArray Lessons::list() const {
    QJsonArray out;
    const QJsonObject kept = object(object(QJsonDocument::fromJson(QSettings().value(kKept).toByteArray()).object()).value(session_.workspaceFile()));
    for (const Lesson& l : all()) {
        const int count = l.json.value("steps").toArray().size(), step = kept.value(l.id).toInt(-1);
        out.append(QJsonObject{{"lesson", l.id}, {"title", l.json.value("title").toString(l.id)}, {"about", l.json.value("about").toString()}, {"minutes", l.json.value("minutes")},
                               {"track", l.json.value("track").toString("foundations")}, {"level", l.json.value("level").toString("undergrad")},
                               {"model_tier", l.json.value("model_tier").toString()}, {"prereqs", l.json.value("prereqs").toArray()},
                               {"where", l.where}, {"file", l.file}, {"needs", l.json.value("needs").toArray()},
                               {"steps", count}, {"step", std::max(step, 0)}, {"begun", step >= 0}, {"done", count > 0 && step >= count}, {"problems", QJsonArray::fromStringList(l.problems)}});
    }
    return out;
}

int Lessons::kept() const { return object(QJsonDocument::fromJson(QSettings().value(kKept).toByteArray()).object().value(session_.workspaceFile())).value(now_.id).toInt(-1); }

void Lessons::keep(int step) {
    QJsonObject all = QJsonDocument::fromJson(QSettings().value(kKept).toByteArray()).object(), here = object(all.value(session_.workspaceFile()));
    if (step < 0) here.remove(now_.id);
    else here.insert(now_.id, step);
    all.insert(session_.workspaceFile(), here);
    QSettings().setValue(kKept, QJsonDocument(all).toJson(QJsonDocument::Compact));
}

// ── The design, as a lesson's file asks about it ──
QJsonValue Lessons::filled(const QJsonValue& v, QString* why) const {
    if (v.isString()) {
        QString text = v.toString();
        const auto value = [&](const QString& name) -> QJsonValue {
            if (name == "library") return now_.json.value("library");
            if (name == "design" && now_.json.contains("design")) return now_.json.value("design");
            const QJsonObject names = object(now_.json.value("names"));
            if (!names.contains(name)) return QJsonValue::Undefined;  // an ADE variable of the drawing's own
            QString none;
            const QJsonValue is = found(object(names.value(name)), &none);
            if (is.isUndefined() && why && why->isEmpty()) *why = none.isEmpty() ? "there is no " + name + " yet" : none;
            return is.isUndefined() ? QJsonValue("") : is;
        };
        if (const auto whole = placeholder().match(text); whole.hasMatch() && whole.capturedLength() == text.size()) {
            const QJsonValue is = value(whole.captured(1));
            return is.isUndefined() ? v : is;
        }
        qsizetype from = 0;
        for (auto m = placeholder().match(text); m.hasMatch(); m = placeholder().match(text, from)) {
            const QJsonValue is = value(m.captured(1));
            const QString put = is.isUndefined() ? m.captured() : is.toVariant().toString();
            text.replace(m.capturedStart(), m.capturedLength(), put);
            from = m.capturedStart() + put.size();
        }
        return text;
    }
    if (v.isArray()) {
        QJsonArray out;
        for (const auto& e : v.toArray()) out.append(filled(e, why));
        return out;
    }
    if (v.isObject()) {
        QJsonObject out;
        const QJsonObject o = v.toObject();
        for (auto it = o.begin(); it != o.end(); ++it) out.insert(it.key(), filled(it.value(), why));
        return out;
    }
    return v;
}

QJsonValue Lessons::found(const QJsonObject& reading, QString* why) const {
    const QJsonObject args = object(filled(reading.value("arguments"), why));
    if (!why->isEmpty()) return QJsonValue::Undefined;
    const cmd::Result r = session_.look(reading.value("read").toString(), args);
    if (!r.ok) return *why = r.error, QJsonValue(QJsonValue::Undefined);
    QJsonValue at = r.value;
    for (const auto& way : reading.value("at").toArray()) {
        if (way.isObject()) {  // a list's rows that have these values
            const QJsonObject want = object(filled(way, why));
            QJsonArray rows;
            for (const auto& row : at.toArray()) {
                bool fits = row.isObject();
                for (auto it = want.begin(); it != want.end(); ++it) fits = fits && row.toObject().value(it.key()) == it.value();
                if (fits) rows.append(row);
            }
            at = rows;
        } else if (way.isDouble()) {
            const QJsonArray a = at.toArray();
            const int k = way.toInt() < 0 ? int(a.size()) + way.toInt() : way.toInt();
            at = k >= 0 && k < a.size() ? a.at(k) : QJsonValue(QJsonValue::Undefined);
        } else {
            at = at.toObject().value(filled(way, why).toString());
        }
        if (at.isUndefined()) break;
    }
    return at;
}

QString Lessons::unmet(const QJsonArray& checks) const {
    for (const auto& v : checks) {
        const QJsonObject c = v.toObject();
        bool holds = false;
        if (c.contains("circuit")) {
            holds = circuitHolds(object(c.value("circuit")));
        } else {
            QString why;
            const QJsonValue is = found(c, &why);
            if (c.contains("there")) holds = c.value("there").toBool() == !(is.isUndefined() || is.isNull() || (is.isArray() && is.toArray().isEmpty()));
            else if (c.contains("is")) holds = is == filled(c.value("is"));
            else if (c.contains("holds")) {
                const QJsonValue want = filled(c.value("holds"));
                holds = is.isArray() ? is.toArray().contains(want) : is.isObject() ? is.toObject().contains(want.toString()) : is.toString().contains(want.toString());
                if (is.isString() && is.toString().isEmpty()) holds = false;
            } else holds = is.isDouble() && (!c.contains("least") || is.toDouble() >= c.value("least").toDouble()) && (!c.contains("most") || is.toDouble() <= c.value("most").toDouble());
        }
        if (!holds) return filled(c.value("say")).toString();
    }
    return {};
}

// Whether a schematic has these devices joined this way, whatever each is called, wherever it is and however it is wired: each device wanted is given one there is, and each net
// wanted one net, no two the same. What else is drawn does not matter: the comparison with the layout judges the whole.
bool Lessons::circuitHolds(const QJsonObject& c) const {
    const QString view = c.value("view").toString();
    const QJsonObject where{{"library", now_.json.value("library")}, {"cell", view.section('/', 0, 0)}, {"view", view.section('/', 1)}};
    const cmd::Result drawn = session_.look("view_get", where), checked = session_.look("schematic_check", where);
    if (!drawn.ok || !checked.ok) return false;
    std::map<QString, std::map<QString, int>> joined;  // instance, pin, net
    std::vector<std::pair<QString, std::set<QString>>> nets;  // its name and the cell's pins on it
    for (const auto& v : object(checked.value).value("nets").toArray()) {
        std::set<QString> pins;
        for (const auto& t : v.toObject().value("terminals").toArray()) {
            const QString instance = t.toObject().value("instance").toString(), pin = t.toObject().value("pin").toString();
            if (instance.isEmpty()) pins.insert(pin);
            else joined[instance][pin] = int(nets.size());
        }
        nets.push_back({v.toObject().value("name").toString(), pins});
    }
    std::map<QString, QString> cells;  // instance to its cell
    for (const auto& v : object(drawn.value).value("instances").toArray()) cells[v.toObject().value("name").toString()] = v.toObject().value("master").toString().section('/', 1, 1);
    const QJsonArray devices = c.value("devices").toArray();
    std::map<QString, QJsonObject> values;
    if (std::any_of(devices.begin(), devices.end(), [](const QJsonValue& d) { return d.toObject().contains("params"); }))
        for (const auto& group : object(session_.look("device_table", where).value).value("groups").toArray())
            for (const auto& row : group.toObject().value("rows").toArray()) values[row.toObject().value("instance").toString()] = object(row.toObject().value("values"));
    std::map<QString, int> given;  // a wanted net to one there is
    std::set<int> taken;
    std::set<QString> used;
    const auto allowed = [&](const QString& net, int n) {
        if (c.value("pins").toArray().contains(net) && !nets[n].second.count(net)) return false;
        return !c.value("named").toArray().contains(net) || nets[n].first.compare(net, Qt::CaseInsensitive) == 0 || nets[n].second.count(net);
    };
    const auto sized = [&](const QString& instance, const QJsonObject& params) {
        for (auto it = params.begin(); it != params.end(); ++it) {
            try {
                const double v = sim::siNumber(object(values[instance].value(it.key())).value("value").toString().toStdString());
                if (v < sim::siNumber(it.value()[0].toString().toStdString()) * (1 - 1e-9) || v > sim::siNumber(it.value()[1].toString().toStdString()) * (1 + 1e-9)) return false;
            } catch (const std::exception&) {
                return false;
            }
        }
        return true;
    };
    std::function<bool(int)> fits = [&](int k) {
        if (k == devices.size()) return true;
        const QJsonObject d = devices[k].toObject(), joins = object(d.value("joins"));
        const QJsonArray alike = d.value("swap").toArray();
        for (const auto& [instance, cell] : cells) {
            if (used.count(instance) || cell != d.value("cell").toString() || !sized(instance, object(d.value("params")))) continue;
            for (int way = 0; way < (alike.isEmpty() ? 1 : 2); ++way) {
                const auto before = given;
                const auto had = taken;
                bool good = true;
                for (auto it = joins.begin(); it != joins.end() && good; ++it) {
                    const QString pin = way && it.key() == alike[0].toString() ? alike[1].toString() : way && it.key() == alike[1].toString() ? alike[0].toString() : it.key(), net = it.value().toString();
                    const auto at = joined[instance].find(pin);
                    if (at == joined[instance].end()) good = false;
                    else if (const auto g = given.find(net); g != given.end()) good = g->second == at->second;
                    else if (taken.count(at->second) || !allowed(net, at->second)) good = false;
                    else given[net] = at->second, taken.insert(at->second);
                }
                if (good) {
                    used.insert(instance);
                    if (fits(k + 1)) return true;
                    used.erase(instance);
                }
                given = before, taken = had;
            }
        }
        return false;
    };
    return fits(0);
}

QJsonArray Lessons::needs() const {
    QJsonArray out;
    QStringList problems;
    const QJsonObject all = shared(session_.workspaceFile(), "needs.json", &problems);
    for (const auto& n : now_.json.value("needs").toArray()) {
        const QJsonObject need = object(all.value(n.toString()));
        if (const QString lacks = unmet(need.value("done").toArray()); !lacks.isEmpty())
            out.append(QJsonObject{{"need", n}, {"title", need.value("title")}, {"how", need.value("how")}, {"say", lacks}, {"button", need.value("button")},
                                   {"command", object(need.value("form")).value("command")}, {"arguments", object(need.value("form")).value("arguments")}});
    }
    return out;
}

// ── Doing ──
QJsonValue Lessons::run(const QJsonObject& r) {
    const QString lib = now_.json.value("library").toString();
    const auto call = [&](const QString& command, const QJsonObject& args) {
        const cmd::Result done = session_.call(command, args);
        if (!done.ok) refuse(done.error);
        return done.value;
    };
    if (r.contains("clear")) {
        clear(r.value("clear").toString().section('/', 0, 0), r.value("clear").toString().section('/', 1));
        return true;
    }
    if (r.contains("draw")) {  // the drawing as it is after this step, in place of what is there: half of it may have been drawn, under any names
        const QString cell = r.value("draw").toString().section('/', 0, 0), view = r.value("draw").toString().section('/', 1);
        const QJsonObject where{{"library", lib}, {"cell", cell}, {"view", view}};
        if (!session_.look("cell_list", {{"library", lib}}).value.toArray().contains(cell)) call("cell_create", {{"library", lib}, {"cell", cell}, {"type", "schematic"}});
        else if (!session_.look("view_get", where).ok) call("view_create", {{"library", lib}, {"cell", cell}, {"view", view}, {"type", "schematic"}});
        else clear(cell, view);
        QJsonObject content;
        for (const auto& part : r.value("parts").toArray()) {
            const QJsonObject has = object(filled(object(now_.json.value("drawings")).value(part.toString())));
            for (auto it = has.begin(); it != has.end(); ++it) {
                QJsonArray all = content.value(it.key()).toArray();
                for (const auto& one : it.value().toArray()) all.append(one);
                content.insert(it.key(), all);
            }
        }
        call("editor_open", where);
        call("objects_add", merged(where, {{"content", content}}));
        return call("editor_fit", where);
    }
    QString why;
    const QJsonObject args = object(filled(r.value("arguments"), &why));
    if (why.isEmpty()) {
        const cmd::Result done = session_.call(r.value("command").toString(), args);
        if (done.ok) return done.value;
        why = done.error;
    }
    if (!r.value("try").toBool()) refuse(why);
    return QJsonValue::Null;
}

// Everything drawn in a view of the lesson's own taken away; the view stays, and what shows it
void Lessons::clear(const QString& cell, const QString& view) {
    const QJsonObject where{{"library", now_.json.value("library")}, {"cell", cell}, {"view", view}};
    const auto drop = [&](const char* command, QJsonObject what) {
        for (auto it = where.begin(); it != where.end(); ++it) what.insert(it.key(), it.value());
        if (const cmd::Result r = session_.call(command, what); !r.ok) refuse(r.error);
    };
    if (const cmd::Result r = session_.look("layout_objects_get", where); r.ok) {
        QJsonArray shapes, instances;
        for (const auto& s : object(r.value).value("shapes").toArray()) shapes.append(s.toObject().value("id"));
        for (const auto& i : object(r.value).value("instances").toArray()) instances.append(i.toObject().value("id"));
        if (!shapes.isEmpty() || !instances.isEmpty()) drop("layout_objects_delete", {{"shapes", shapes}, {"instances", instances}});
    } else if (const cmd::Result d = session_.look("view_get", where); d.ok) {
        QJsonArray objects;
        for (const auto& [list, kind, key] : {std::tuple{"wires", "wire", "id"}, {"labels", "label", "id"}, {"instances", "instance", "name"}, {"pins", "pin", "id"}, {"shapes", "shape", "id"}})
            for (const auto& o : object(d.value).value(list).toArray()) objects.append(QJsonObject{{"kind", kind}, {"key", o.toObject().value(key).toVariant().toString()}});
        if (!objects.isEmpty()) drop("objects_delete", {{"objects", objects}});
    }
}

void Lessons::discard() {
    const QString lib = now_.json.value("library").toString(), design = now_.json.value("design").toString();
    for (const auto& j : session_.look("jobs_list", {{"running", true}}).value.toArray()) {
        const QStringList at = j.toObject().value("job").toString().split('/');
        if (std::any_of(at.begin(), at.end(), [&](const QString& p) { return p == lib || p.startsWith(lib + "_") || (!design.isEmpty() && (p == design || p.startsWith(design + "_"))); }))
            refuse("one of the lesson's runs is still going (" + at.join('/') + "): stop it in Tools > Jobs, or let it finish, then start over");
    }
    const auto call = [&](const char* command, const QJsonObject& args) { if (const cmd::Result r = session_.call(command, args); !r.ok) refuse(r.error); };
    const fs::path base = QFileInfo(session_.workspaceFile()).absolutePath().toStdString();
    const auto remove = [](const fs::path& p) {
        std::error_code e;
        fs::remove_all(p, e);
        if (e) refuse("cannot take away " + QString::fromStdString(p.string()) + ": " + QString::fromStdString(e.message()));
    };
    const auto libraries = session_.workspace().libraries();
    if (std::find(libraries.begin(), libraries.end(), lib.toStdString()) != libraries.end()) {
        emit discarding(lib);
        for (const auto& c : session_.look("cell_list", {{"library", lib}}).value.toArray()) {
            remove(base / "verification" / (lib + "_" + c.toString()).toStdString());
            call("cell_delete", {{"library", lib}, {"cell", c}});
        }
        remove(base / "simulation" / lib.toStdString());
    }
    if (design.isEmpty()) return;
    emit discarding(design);
    for (const auto& l : session_.look("workspace_libraries").value.toArray())  // its runs' layouts, brought in as libraries
        if (l.toString().startsWith(design + "_run")) emit discarding(l.toString()), call("library_undefine", {{"library", l}});
    if (session_.look("rtl_design_get", {{"design", design}}).ok) call("rtl_design_remove", {{"design", design}});
    remove(base / "rtl" / design.toStdString());
    remove(base / "implementation" / design.toStdString());
    remove(base / "testing" / (design + "_rtl").toStdString());
}

void Lessons::open() {
    const QString lib = now_.json.value("library").toString(), design = now_.json.value("design").toString();
    const auto libraries = session_.workspace().libraries();
    if (std::find(libraries.begin(), libraries.end(), lib.toStdString()) == libraries.end()) {
        QJsonObject args{{"library", lib}};
        if (now_.json.contains("process")) args.insert("process", now_.json.value("process"));
        if (const cmd::Result r = session_.call("library_create", args); !r.ok) refuse(r.error);
        session_.workspace().library(lib.toStdString()).setLibraryProp("lesson", "\"" + now_.id.toStdString() + "\"");
    }
    for (const auto& r : now_.json.value("setup").toArray()) run(r.toObject());
    open_ = true;
    keep(0);
}

void Lessons::start(const QString& id, bool again) {
    const auto lessons = all();
    const auto it = std::find_if(lessons.begin(), lessons.end(), [&](const Lesson& l) { return l.id == id; });
    if (it == lessons.end()) refuse("there is no lesson " + id + " (lesson_list)");
    if (!it->problems.isEmpty()) refuse("the lesson " + id + " has a problem: " + it->problems.first() + (it->problems.size() > 1 ? QString(", and %1 more (lesson_file_check)").arg(it->problems.size() - 1) : QString()));
    // the library must be the lesson's own, and the design with it, before anything is touched
    const QString lib = it->json.value("library").toString(), design = it->json.value("design").toString();
    const auto libraries = session_.workspace().libraries();
    const bool there = std::find(libraries.begin(), libraries.end(), lib.toStdString()) != libraries.end();
    if (there && session_.workspace().library(lib.toStdString()).libraryProp("lesson").value_or("") != "\"" + id.toStdString() + "\"")
        refuse("there is a library " + lib + " that this lesson did not make: it would be drawn over. Take it out of the workspace, or open another workspace, first");
    if (!there && !design.isEmpty() && session_.look("rtl_design_get", {{"design", design}}).ok) refuse("there is a digital design " + design + " that this lesson did not make: remove it, or open another workspace, first");
    if (!there && QFileInfo::exists(QFileInfo(session_.workspaceFile()).absolutePath() + "/" + lib + ".oalib"))
        refuse("there is a file " + lib + ".oalib beside the workspace, whose library is not in it: bring it in or move it away first");
    now_ = *it;
    step_ = 0, shown_ = -1, open_ = false, not_.clear();
    const int reached = kept();
    busy_ = true;
    try {
        if (there && !again && reached >= 0) open_ = true, step_ = std::min(reached, steps());
        else if (there) discard(), keep(-1);
        if (!open_ && needs().isEmpty()) open();
    } catch (...) {
        busy_ = false;
        now_ = {};
        emit changed();
        throw;
    }
    busy_ = false;
    watch_->start(open_ ? 1000 : 4000);  // which tools are installed takes a moment to ask
    emit changed();
    look();
}

void Lessons::stop() {
    watch_->stop();
    now_ = {};
    emit changed();
}

bool Lessons::look() {
    if (!running() || busy_) return false;
    const QString before = not_;
    bool moved = false;
    if (!open_) {  // waiting for something to be installed
        const QJsonArray lacks = needs();
        QStringList names;
        for (const auto& n : lacks) names << n.toObject().value("need").toString();
        not_ = names.join(' ');
        if (lacks.isEmpty()) {
            busy_ = true;
            try {
                open();
                watch_->start(1000);
                moved = true;
            } catch (const std::exception& e) {
                not_ = QString::fromUtf8(e.what());
            }
            busy_ = false;
        }
    }
    while (open_ && step_ < steps() && (not_ = unmet(step(step_).value("done").toArray())).isEmpty()) {
        keep(++step_);
        shown_ = -1;
        moved = true;
    }
    if (moved || not_ != before) emit changed();
    return moved;
}

QJsonArray Lessons::doStep() {
    if (!running()) refuse("no lesson is open (lesson_start)");
    if (!open_) refuse("the lesson cannot begin yet: " + object(needs().at(0)).value("say").toString());
    if (step_ >= steps()) refuse("the lesson is done");
    QJsonArray out;
    busy_ = true;
    try {
        for (const auto& r : step(step_).value("run").toArray()) out.append(run(r.toObject()));
    } catch (...) {
        busy_ = false;
        look();
        throw;
    }
    busy_ = false;
    look();
    return out;
}

void Lessons::read(int k) {
    if (!running()) refuse("no lesson is open (lesson_start)");
    if (k < -1 || k >= steps()) refuse(QString("the lesson has steps 0 to %1").arg(steps() - 1));
    shown_ = k == step_ ? -1 : k;
    emit changed();
}

QJsonArray Lessons::places() const {
    if (!running() || !open_ || step_ >= steps()) refuse("no step is being done");
    return filled(step(step_).value("show")).toArray();
}

bool Lessons::openStepsView() {
    const QString view = running() && step_ < steps() ? step(step_).value("view").toString() : QString();
    if (view.isEmpty()) return false;
    const QJsonObject where{{"library", now_.json.value("library")}, {"cell", view.section('/', 0, 0)}, {"view", view.section('/', 1)}};
    if (object(object(session_.look("ui_state").value).value("context")) == where) return true;
    return session_.call("editor_open", where).ok;
}

QJsonObject Lessons::state() const {
    if (!running()) return {{"lesson", QJsonValue::Null}};
    QJsonObject out{{"lesson", now_.id}, {"title", now_.json.value("title")}, {"library", now_.json.value("library")}, {"step", step_}, {"done", open_ && step_ >= steps()}};
    QJsonArray titles;
    for (int k = 0; k < steps(); ++k) titles.append(step(k).value("title"));
    out["steps"] = titles;
    if (!open_) return out["needs"] = needs(), out;
    const int k = shown_ >= 0 ? shown_ : step_;
    if (k >= steps()) return out;
    const QJsonObject s = step(k), all = words();
    // The words of the step, each explained where it first appears
    const auto uses = [&](int at) {
        QStringList w;
        for (const char* key : {"do", "why", "look"})
            for (auto it = marked().globalMatch(step(at).value(key).toString()); it.hasNext();) w << it.next().captured(1);
        return w;
    };
    QStringList before;
    for (int j = 0; j < k; ++j) before << uses(j);
    QJsonObject fresh;
    for (const QString& w : uses(k)) if (!before.contains(w)) fresh.insert(w, all.value(w));
    QJsonObject nowObj{{"index", k}, {"title", s.value("title")}, {"do", filled(s.value("do"))}, {"why", filled(s.value("why"))}, {"look", filled(s.value("look"))}, {"words", fresh}, {"ticked", k < step_}, {"ahead", k > step_}};
    if (s.contains("predict")) nowObj["predict"] = s.value("predict");
    if (s.contains("industry")) nowObj["industry"] = s.value("industry");
    if (s.contains("math")) nowObj["math"] = s.value("math");
    if (s.contains("hints")) nowObj["hints"] = filled(s.value("hints"));
    if (s.contains("quiz")) nowObj["quiz"] = s.value("quiz");
    if (s.contains("golden")) nowObj["golden"] = s.value("golden");
    out["track"] = now_.json.value("track").toString("foundations");
    out["level"] = now_.json.value("level").toString("undergrad");
    if (now_.json.contains("model_tier")) out["model_tier"] = now_.json.value("model_tier");
    out["now"] = nowObj;
    if (k == step_) out["not_yet"] = not_;
    return out;
}

QJsonObject Lessons::exportProgress() const {
    const QJsonObject allKept = QJsonDocument::fromJson(QSettings().value(kKept).toByteArray()).object();
    const QJsonObject here = object(allKept.value(session_.workspaceFile()));
    return QJsonObject{{"version", 1}, {"workspace", session_.workspaceFile()}, {"progress", here}};
}

QJsonObject Lessons::importProgress(const QJsonObject& snapshot) {
    const QJsonObject prog = object(snapshot.value("progress"));
    QJsonObject allKept = QJsonDocument::fromJson(QSettings().value(kKept).toByteArray()).object();
    QJsonObject here = object(allKept.value(session_.workspaceFile()));
    int imported = 0;
    for (auto it = prog.begin(); it != prog.end(); ++it) {
        if (it.value().isDouble()) {
            here.insert(it.key(), it.value().toInt());
            ++imported;
        }
    }
    allKept.insert(session_.workspaceFile(), here);
    QSettings().setValue(kKept, QJsonDocument(allKept).toJson(QJsonDocument::Compact));
    emit changed();
    return QJsonObject{{"imported", imported}, {"progress", here}};
}

}  // namespace app
