#include "cmd/device_form.h"

#include "sim/calc.h"

#include <QJsonDocument>

#include <algorithm>
#include <cmath>
#include <optional>
#include <regex>
#include <set>
#include <stdexcept>

namespace cmd {

namespace {

QString q(const std::string& s) { return QString::fromStdString(s); }
std::string s(const QJsonValue& v) { return v.toString().toStdString(); }

std::optional<double> plain(const std::string& v) {
    try {
        const double x = sim::siNumber(v);
        if (std::isfinite(x)) return x;
    } catch (const std::exception&) {}
    return std::nullopt;
}
std::string written(double v) { return sim::si(v, 9); }

[[noreturn]] void refuse(const std::string& why) { throw std::invalid_argument(why); }

// One value against one field's limits
void held(const QJsonObject& f, const std::string& value, const std::string& who) {
    const std::string kind = s(f.value("kind")), title = who + s(f.value("title"));
    if (kind == "text") return;
    if (kind == "choice") {
        QStringList all;
        for (const auto& c : f.value("choices").toArray()) all << c.toString();
        if (!all.contains(q(value))) refuse(title + " is one of " + all.join(", ").toStdString() + ", not '" + value + "'");
        return;
    }
    const auto v = plain(value);
    if (!v) {
        if (isExpression(value)) return;
        refuse(title + " '" + value + "' is neither a number (as 1u or 130n) nor an expression of design variables (as {wn*2})");
    }
    if (kind == "count" && *v != std::floor(*v)) refuse(title + " is a whole number, not " + value);
    const std::string unit = s(f.value("unit"));
    if (const auto least = plain(s(f.value("min"))); least && *v < *least * (1 - 1e-9)) refuse(title + " " + value + " is under the least, " + s(f.value("min")) + unit);
    if (const auto most = plain(s(f.value("max"))); most && *v > *most * (1 + 1e-9)) refuse(title + " " + value + " is over the most, " + s(f.value("max")) + unit);
    if (const auto step = plain(s(f.value("step"))); step && std::abs(*v / *step - std::round(*v / *step)) > 1e-6)
        refuse(title + " " + value + " is off the " + s(f.value("step")) + unit + " step: the nearest are " + written(std::floor(*v / *step) * *step) + " and " + written(std::ceil(*v / *step) * *step));
}

QJsonObject field(const QJsonObject& form, const std::string& name) {
    for (const auto& v : form.value("fields").toArray())
        if (s(v.toObject().value("name")) == name) return v.toObject();
    return {};
}

std::string merged(const Params& defaults, const Params& own, const Params& changes, const std::string& name) {
    if (const auto it = changes.find(name); it != changes.end() && !it->second.empty()) return it->second;
    if (const auto it = own.find(name); it != own.end() && !changes.count(name)) return it->second;
    const auto it = defaults.find(name);
    return it == defaults.end() ? std::string() : it->second;
}

}  // namespace

bool isExpression(const std::string& v) {
    if (v.empty() || plain(v)) return false;
    if (v.front() == '{' || v.front() == '\'') return v.size() > 2 && v.back() == (v.front() == '{' ? '}' : '\'');
    if (std::any_of(v.begin(), v.end(), [](unsigned char c) { return std::isspace(c); })) return false;  // the netlist takes none outside braces
    if (!std::any_of(v.begin(), v.end(), [](unsigned char c) { return std::isalpha(c); })) return false;
    return std::isalpha((unsigned char)v.front()) || v.front() == '_' || v.front() == '(' || v.find_first_of("*/(") != std::string::npos;
}

QString formProblem(const QJsonValue& value) {
    if (!value.isObject()) return "a form is an object with fields";
    const QJsonObject form = value.toObject();
    for (auto it = form.begin(); it != form.end(); ++it)
        if (!QStringList{"title", "fields", "split", "times", "area"}.contains(it.key())) return "a form has no '" + it.key() + "': title, fields, split, times, area";
    if (!form.value("fields").isArray() || form.value("fields").toArray().isEmpty()) return "a form's fields is a list of one or more";
    std::set<QString> names;
    const auto one = [&](const QJsonObject& f, bool split) -> QString {
        const QString name = f.value("name").toString();
        if (name.isEmpty()) return "a field has a name: the parameter it is";
        if (f.value("title").toString().isEmpty()) return "the field " + name + " has no title";
        if (!names.insert(name).second) return "two fields are named " + name;
        const QString kind = split ? "number" : f.value("kind").toString();
        if (!QStringList{"number", "count", "choice", "text"}.contains(kind)) return "the field " + name + "'s kind is number, count, choice or text";
        for (auto it = f.begin(); it != f.end(); ++it)
            if (!QStringList{"name", "title", "kind", "unit", "min", "max", "step", "choices", "about", "total", "count"}.contains(it.key())) return "a field has no '" + it.key() + "'";
        for (const char* limit : {"min", "max", "step"})
            if (f.contains(limit) && !plain(s(f.value(limit)))) return "the field " + name + "'s " + limit + " is a number as text, as 130n";
        if (f.contains("step") && !(*plain(s(f.value("step"))) > 0)) return "the field " + name + "'s step is above 0";
        if (kind == "choice" && f.value("choices").toArray().isEmpty()) return "the field " + name + " has no choices";
        for (const auto& c : f.value("choices").toArray()) if (!c.isString()) return "the field " + name + "'s choices are texts";
        return {};
    };
    for (const auto& f : form.value("fields").toArray())
        if (const QString why = one(f.toObject(), false); !why.isEmpty()) return why;
    const auto there = [&](const QString& name) { return !field(form, name.toStdString()).isEmpty(); };
    if (form.contains("split")) {
        const QJsonObject split = form.value("split").toObject();
        if (!there(split.value("total").toString()) || !there(split.value("count").toString())) return "split's total and count are two of the fields";
        if (const QString why = one(split, true); !why.isEmpty()) return why;
    }
    if (form.contains("times") && !there(form.value("times").toString())) return "times is one of the fields";
    if (form.contains("area")) {
        const QJsonObject area = form.value("area").toObject();
        const QJsonArray of = area.value("of").toArray();
        if (of.size() != 2 || !there(of[0].toString()) || !there(of[1].toString()) || !plain(s(area.value("max")))) return "area is {of: [two of the fields], max: a number as text}";
    }
    return {};
}

QJsonObject cellForm(oadb::Workspace& ws, const std::string& lib, const std::string& cell) {
    const auto stored = ws.library(lib).cellProp(cell, "form");
    if (!stored) return {};
    const QJsonValue v = QJsonDocument::fromJson("[" + QByteArray::fromStdString(*stored) + "]").array().at(0);
    if (const QString why = formProblem(v); !why.isEmpty()) refuse(lib + "/" + cell + "'s form is broken: " + why.toStdString());
    QJsonObject form = v.toObject();
    if (const auto line = ws.library(lib).cellProp(cell, "spice")) {  // what its netlist's line takes besides: [@acm]
        static const std::regex name(R"(\[@(\w+))");
        QJsonArray reads;
        for (std::sregex_iterator it(line->begin(), line->end(), name), end; it != end; ++it) reads.append(q((*it)[1]));
        form["reads"] = reads;
    }
    return form;
}

Params cellParams(oadb::Workspace& ws, const std::string& lib, const std::string& cell) {
    Params out;
    const QJsonObject o = QJsonDocument::fromJson(QByteArray::fromStdString(ws.library(lib).cellProp(cell, "params").value_or("{}"))).object();
    for (auto it = o.begin(); it != o.end(); ++it) out[it.key().toStdString()] = it.value().toVariant().toString().toStdString();
    return out;
}

Params formChanges(const QJsonObject& form, const Params& defaults, const Params& own, Params changes, const std::string& who) {
    if (form.isEmpty()) return changes;
    const std::string at = who.empty() ? "" : who + ": ";
    const QJsonObject split = form.value("split").toObject();
    const std::string total = s(split.value("total")), count = s(split.value("count")), each = s(split.value("name"));
    if (const auto it = changes.find(each); !each.empty() && it != changes.end()) {
        if (changes.count(total)) refuse(at + "set " + total + " or " + each + ", not both: one follows from the other");
        const std::string value = it->second, n = merged(defaults, own, changes, count);
        changes.erase(it);
        const auto v = plain(value), k = plain(n);
        if (!v) refuse(at + s(split.value("title")) + " is a number: it is kept as the total, " + total + " (set " + total + " to use an expression)");
        if (!k || *k < 1) refuse(at + count + " is " + n + ", which is no plain count: set the total, " + total);
        held(split, value, at);
        changes[total] = written(*v * *k);
    }
    for (const auto& [name, value] : changes)  // a name nothing reads would be kept, and do nothing
        if (!value.empty() && form.contains("reads") && !form.value("reads").toArray().contains(q(name)) && field(form, name).isEmpty() && !defaults.count(name)) {
            std::string all;
            for (const auto& f : form.value("fields").toArray()) all += (all.empty() ? "" : ", ") + s(f.toObject().value("name"));
            refuse(at + "it has no parameter " + name + ": " + all + (each.empty() ? "" : ", " + each));
        }
    for (const auto& [name, value] : changes)
        if (const QJsonObject f = field(form, name); !value.empty() && !f.isEmpty()) {
            if (std::any_of(value.begin(), value.end(), [](unsigned char c) { return c < 0x20; })) refuse(at + name + " has a line break in it");
            held(f, value, at);
        }
    if (!total.empty() && (changes.count(total) || changes.count(count))) {
        const auto w = plain(merged(defaults, own, changes, total)), n = plain(merged(defaults, own, changes, count));
        if (w && n && *n >= 1) {
            try {
                held(split, written(*w / *n), at);
            } catch (const std::invalid_argument& e) {
                refuse(std::string(e.what()) + " (" + written(*w) + " over " + written(*n) + " " + count + ")");
            }
        }
    }
    if (const QJsonObject area = form.value("area").toObject(); !area.isEmpty()) {
        const std::string a = s(area.value("of").toArray()[0]), b = s(area.value("of").toArray()[1]);
        const auto x = plain(merged(defaults, own, changes, a)), y = plain(merged(defaults, own, changes, b));
        if ((changes.count(a) || changes.count(b)) && x && y && *x * *y > *plain(s(area.value("max"))) * (1 + 1e-9))
            refuse(at + a + " times " + b + " is " + written(*x * *y * 1e12) + " um2, over the most, " + written(*plain(s(area.value("max"))) * 1e12) + " um2");
    }
    return changes;
}

QJsonArray formValues(const QJsonObject& form, const Params& defaults, const Params& own) {
    QJsonArray out;
    const QJsonObject split = form.value("split").toObject();
    const std::string total = s(split.value("total")), count = s(split.value("count"));
    const auto value = [&](const std::string& name) { return merged(defaults, own, {}, name); };
    const auto each = [&]() -> std::string {
        const auto w = plain(value(total)), n = plain(value(count));
        return w && n && *n >= 1 ? written(*w / *n) : std::string();
    };
    for (const auto& v : form.value("fields").toArray()) {
        QJsonObject f = v.toObject();
        const std::string name = s(f.value("name"));
        f["value"] = q(value(name));
        f["default"] = q(defaults.count(name) ? defaults.at(name) : "");
        f["standard"] = !own.count(name);
        f["expression"] = f.value("kind") != "text" && f.value("kind") != "choice" && isExpression(value(name));
        out.append(f);
        if (name == count && !split.isEmpty()) {
            QJsonObject one = split;
            one.remove("total"), one.remove("count");
            one["kind"] = "number";
            one["value"] = q(each());
            one["standard"] = !own.count(total) && !own.count(count);
            one["expression"] = false;
            one["fixed"] = each().empty();  // the total or the count is an expression
            out.append(one);
        }
    }
    if (form.contains("times") && !split.isEmpty()) {
        const auto w = plain(value(total)), m = plain(value(s(form.value("times"))));
        out.append(QJsonObject{{"name", "effective"}, {"title", "Total effective width"}, {"unit", split.value("unit")}, {"kind", "number"}, {"fixed", true},
                               {"value", q(w && m ? written(*w * *m) : value(total) + " * " + value(s(form.value("times"))))}, {"about", "the total width times the multiplier"}});
    }
    return out;
}

QJsonObject kitForm(const layout::Tech& t, const std::string& cell, const QJsonObject& params) {
    const layout::DeviceSpec* d = layout::deviceNamed(t, cell);
    const layout::DeviceLimits* limits = nullptr;
    for (const auto& l : t.limits) if (l.name == cell) limits = &l;
    const double unit = t.metersPerDbu;
    const auto length = [&](int64_t v) { return v ? q(written(double(v) * unit)) : QString(); };
    const QString grid = length(t.grid);
    const int64_t minW = d ? d->minW : limits ? limits->minW : 0, maxW = d ? d->maxW : limits ? limits->maxW : 0;
    const int64_t minL = d ? d->minL : limits ? limits->minL : 0, maxL = d ? d->maxL : limits ? limits->maxL : 0;
    const bool mos = params.contains("ng") && params.contains("w");
    const auto limited = [&](QJsonObject f, int64_t least, int64_t most) {
        if (least) f["min"] = length(least);
        if (most) f["max"] = length(most);
        return f;
    };
    QJsonArray fields;
    const auto add = [&](const char* name, QString title, const char* kind, const char* unitName, const QString& about, int64_t least = 0, int64_t most = 0, const QString& step = {}) {
        if (!params.contains(name)) return;
        QJsonObject f{{"name", name}, {"title", title}, {"kind", kind}, {"about", about}};
        if (*unitName) f["unit"] = unitName;
        if (!step.isEmpty()) f["step"] = step;
        fields.append(limited(f, least, most));
    };
    add("l", mos ? "Gate length" : "Length", "number", "m", mos ? "from source to drain, under the gate" : "along the current", minL, maxL, grid);
    add("w", mos ? "Total width" : "Width", "number", "m", mos ? "all fingers together" : "across the current", mos ? 0 : minW, mos ? 0 : maxW, grid);
    add("ng", "Fingers", "count", "", "gates side by side that share the total width");
    add("nfin", "Fins", "count", "", "side by side under one gate");
    add("m", "Multiplier", "count", "", "identical devices in parallel");
    QStringList rest;
    for (const QString& key : params.keys())
        if (!QStringList{"l", "w", "ng", "nfin", "m"}.contains(key)) rest << key;
    for (const QString& key : rest) {
        const bool number = plain(params.value(key).toVariant().toString().toStdString()).has_value();
        fields.append(QJsonObject{{"name", key}, {"title", key}, {"kind", number ? "number" : "text"}, {"about", "a parameter of this device's"}});
    }
    for (int k = 0; k < fields.size(); ++k) {  // a count is one or more
        QJsonObject f = fields[k].toObject();
        if (f.value("kind") == "count") f["min"] = "1", fields.replace(k, f);
    }
    if (fields.isEmpty()) return {};
    QString title = d && d->make == "transistor" ? QString(d->p ? "P-channel" : "N-channel") + " transistor" : d && d->make == "resistor" ? "Resistor" : d && d->make == "capacitor" ? "Capacitor" : q(cell);
    if (d && !d->about.empty()) title += ", " + q(d->about);
    QJsonObject form{{"title", title}, {"fields", fields}};
    if (mos) {
        form["split"] = limited({{"total", "w"}, {"count", "ng"}, {"name", "wf"}, {"title", "Width per finger"}, {"unit", "m"}, {"step", grid}, {"about", "the width of one gate: the total is this times the fingers"}}, minW, maxW);
        if (params.contains("m")) form["times"] = "m";
    }
    if (d && d->maxArea > 0) form["area"] = QJsonObject{{"of", QJsonArray{"w", "l"}}, {"max", q(written(d->maxArea * unit * unit))}};
    return form;
}

}  // namespace cmd
