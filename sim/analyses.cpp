#include "sim/analyses.h"

#include "sim/calc.h"

#include <QRegularExpression>
#include <QStringList>

#include <algorithm>
#include <cmath>
#include <map>
#include <stdexcept>

namespace sim {

namespace {

[[noreturn]] void bad(const std::string& where, const std::string& what) { throw std::invalid_argument("setup: " + where + ": " + what); }

// The frequency sweep every small-signal analysis has, then its own fields
std::vector<AnalysisField> sweep(const char* points, const char* start, const char* stop, std::vector<AnalysisField> before = {}, std::vector<AnalysisField> after = {}) {
    std::vector<AnalysisField> f = std::move(before);
    f.push_back({"sweep", "Sweep", "", "choice", true, "dec", "Points per decade, per octave, or in all, evenly spaced", {"dec", "oct", "lin"}});
    f.push_back({"points", "Points", "", "count", true, points, "Per decade or octave; with lin, in all"});
    f.push_back({"start", "Start frequency", "Hz", "nonneg", true, start, "The first frequency; above 0 for dec and oct"});
    f.push_back({"stop", "Stop frequency", "Hz", "positive", true, stop, "The last frequency, not below the first"});
    f.insert(f.end(), after.begin(), after.end());
    return f;
}

}  // namespace

const std::vector<AnalysisForm>& analysisForms() {
    static const std::vector<AnalysisForm> forms = {
        {"op", "Operating point", "The steady voltages and currents with every source at its DC value: how the circuit is biased.", {}},
        {"dc", "DC sweep", "The operating point again and again as one source (or a resistor, or the temperature) steps: transfer curves and device curves.",
         {{"source", "Swept source", "", "source", true, "", "A voltage or current source of the design, a resistor, or temp"},
          {"start", "Start", "V, A, ohm or °C", "number", true, "0", "The first value"},
          {"stop", "Stop", "V, A, ohm or °C", "number", true, "1", "The last value"},
          {"step", "Step", "V, A, ohm or °C", "number", true, "0.01", "From one value to the next; its sign goes from start to stop"}}},
        {"ac", "AC (small signal)", "Gain and phase against frequency, the circuit taken as linear about its operating point; the input is the sources' AC magnitude.",
         sweep("20", "1", "1g")},
        {"tran", "Transient", "Voltages and currents against time, from the operating point: waveforms, delays, settling.",
         {{"step", "Time step", "s", "positive", true, "1n", "The step results are wanted at; the simulator takes its own, smaller where the signals move fast"},
          {"stop", "Stop time", "s", "positive", true, "1u", "Where it ends"},
          {"start", "Keep from", "s", "nonneg", false, "", "Results before this time are not kept (default 0)"},
          {"maxstep", "Largest step", "s", "positive", false, "", "No time step longer than this"},
          {"uic", "Use initial conditions", "", "flag", false, "", "1: no operating point first; start from 0 and from the parts' initial values"}}},
        {"noise", "Noise", "The noise at an output against frequency, what each part adds to it, and referred back to an input source.",
         sweep("10", "1", "1g", {{"output", "Output", "", "voltage", true, "", "The net whose noise is wanted, as v(out) or v(out,outn)"},
                                 {"source", "Input source", "", "source", true, "", "The source the noise is referred back to; it needs an AC magnitude"}})},
        {"tf", "Transfer function (DC)", "The small-signal DC gain from a source to an output, and the input and output resistance.",
         {{"output", "Output", "", "output", true, "", "v(net), v(net,net), or i(voltage source) for a current"},
          {"source", "Input source", "", "source", true, "", "The source the gain is from"}}},
        {"sens", "Sensitivity (DC)", "How much an output moves with each part's value and each model parameter.",
         {{"output", "Output", "", "output", true, "", "v(net), v(net,net), or i(voltage source)"}}},
        {"pz", "Poles and zeros", "The poles and zeros of the transfer from one pair of nets to another.",
         {{"in1", "Input +", "", "node", true, "", "The input's first net"}, {"in2", "Input −", "", "node", true, "0", "Its second; 0 is ground"},
          {"out1", "Output +", "", "node", true, "", "The output's first net"}, {"out2", "Output −", "", "node", true, "0", "Its second; 0 is ground"},
          {"transfer", "Transfer", "", "choice", true, "vol", "vol: voltage over voltage; cur: voltage over current", {"vol", "cur"}},
          {"kind", "Find", "", "choice", true, "pz", "Poles, zeros, or both", {"pol", "zer", "pz"}}},
         "Outputs read them as PZ(pole, 1) and PZ(zero, 1): complex, in hertz, the nearest to 0 first. mag(PZ(pole, 1)) is the first pole's frequency."},
        {"stb", "Stability (loop gain)", "The gain round a feedback loop with the loop left closed, its phase margin and gain margin.",
         sweep("20", "1", "1g", {}, {{"probe", "Probe", "", "vsource", true, "", "A 0 V source in the loop (analogLib iprobe), + toward the loop's input"}})},
        {"sp", "S parameters", "S, Y and Z between the design's ports (analogLib port) against frequency; with noise, the noise figure of two ports.",
         sweep("20", "100meg", "10g", {}, {{"noise", "Noise figure", "", "flag", false, "", "1: compute the noise figure too (two ports)"}})},
        {"pss", "Periodic steady state", "The repeating waveform a driven circuit or an oscillator settles to, found directly by shooting Newton.",
         {{"fund", "Fundamental", "Hz", "positive", true, "1meg", "The sources' frequency; for an oscillator a guess"},
          {"tstab", "Start-up time", "s", "nonneg", true, "1u", "How long to run before looking for the period"},
          {"oscnode", "Oscillator node", "", "node", true, "0", "0 when the sources drive it; else a net of the oscillator to watch"},
          {"points", "Points a period", "", "count", true, "64", "Time points in one period"},
          {"harms", "Harmonics", "", "count", true, "9", "Harmonics to report"},
          {"maxiter", "Most iterations", "", "count", false, "", "Newton iterations before giving up"}}},
        {"pac", "Periodic AC", "AC about a periodic steady state (pss, in the same test): mixers and switched circuits.",
         sweep("10", "1", "100k", {}, {{"sidebands", "Sidebands", "", "whole", true, "5", "Sidebands each side of the harmonics"}})},
        {"pnoise", "Periodic noise", "Noise about a periodic steady state (pss, in the same test): mixer noise, an oscillator's phase noise.",
         sweep("10", "1", "100k", {{"output", "Output", "", "voltage", true, "", "v(net) or v(net,net)"}},
               {{"sidebands", "Sidebands", "", "whole", true, "5", "Sidebands folded onto the output"},
                {"relharm", "From a harmonic", "", "whole", false, "", "1: the frequencies are offsets from the carrier (phase noise)"}})},
        {"hb", "Harmonic balance", "The steady state under one tone or several, solved in frequency: compression, intermodulation.",
         {{"tones", "Tones", "Hz", "positives", true, "1meg", "The driving frequencies, spaces between"},
          {"harms", "Harmonics", "", "counts", true, "9", "One number, or one for each tone"},
          {"intmodmax", "Largest mixing order", "", "count", false, "", "Keep mixes whose orders add to no more than this (default: all)"}}},
    };
    return forms;
}

QJsonArray analysisFormsJson() {
    QJsonArray out;
    for (const auto& a : analysisForms()) {
        QJsonArray fields;
        for (const auto& f : a.fields) {
            QJsonObject o{{"name", f.name}, {"title", QString::fromUtf8(f.title)}, {"unit", QString::fromUtf8(f.unit)}, {"kind", f.kind},
                          {"required", f.required}, {"standard", f.standard}, {"help", QString::fromUtf8(f.help)}};
            if (!f.choices.empty()) {
                QJsonArray c;
                for (const char* v : f.choices) c.append(v);
                o["choices"] = c;
            }
            fields.append(o);
        }
        QJsonObject o{{"type", a.type}, {"title", a.title}, {"about", QString::fromUtf8(a.about)}, {"fields", fields}};
        if (*a.note) o["note"] = a.note;
        out.append(o);
    }
    return out;
}

namespace {

bool braced(const QString& v) { return v.size() > 2 && v.startsWith('{') && v.endsWith('}'); }

// One value against its field's kind; "" when it is good, else what would be
std::string wrong(const AnalysisField& f, const QString& v) {
    const std::string kind = f.kind;
    if (kind == "choice") {
        if (std::none_of(f.choices.begin(), f.choices.end(), [&](const char* c) { return v == c; })) {
            std::string all;
            for (const char* c : f.choices) all += (all.empty() ? "" : ", ") + std::string(c);
            return "'" + v.toStdString() + "' is not one of its choices (" + all + ")";
        }
        return "";
    }
    if (kind == "flag") return v == "0" || v == "1" ? "" : "'" + v.toStdString() + "' is not 0 or 1";
    static const QRegularExpression voltage("^[vV]\\([^(),]+(,[^(),]+)?\\)$"), current("^[iI]\\([^(),]+\\)$");
    if (kind == "voltage") return voltage.match(v).hasMatch() ? "" : "'" + v.toStdString() + "' is not a voltage: v(net) or v(net,net)";
    if (kind == "output") return voltage.match(v).hasMatch() || current.match(v).hasMatch() ? "" : "'" + v.toStdString() + "' is not v(net), v(net,net) or i(source)";
    if (kind == "node" || kind == "source" || kind == "vsource") {
        if (v.contains('(') || v.contains(',') || v.contains('=')) return "'" + v.toStdString() + "' is not a name";
        if (kind == "vsource" && !v.startsWith('v', Qt::CaseInsensitive) && !v.contains('.')) return "'" + v.toStdString() + "' is not a voltage source";
        return "";
    }
    if (braced(v)) return "";
    double x = 0;
    try { x = siNumber(v.toStdString()); } catch (const std::runtime_error&) { return "'" + v.toStdString() + "' is not a number"; }
    if ((kind == "positive" || kind == "positives") && !(x > 0)) return v.toStdString() + " must be above 0";
    if (kind == "nonneg" && x < 0) return v.toStdString() + " must be 0 or more";
    if ((kind == "count" || kind == "counts") && !(x >= 1 && x == std::floor(x))) return "'" + v.toStdString() + "' is not a whole number >= 1";
    if (kind == "whole" && !(x >= 0 && x == std::floor(x))) return "'" + v.toStdString() + "' is not a whole number >= 0";
    return "";
}

}  // namespace

std::string analysisCard(const QJsonObject& a, const std::string& where) {
    const std::string type = a["type"].toString().toStdString();
    const auto& forms = analysisForms();
    const auto form = std::find_if(forms.begin(), forms.end(), [&](const AnalysisForm& f) { return type == f.type; });
    if (form == forms.end()) {
        std::string all;
        for (const auto& f : forms) all += (all.empty() ? "" : ", ") + std::string(f.type);
        bad(where, "type '" + type + "' is not one of " + all);
    }
    for (auto it = a.begin(); it != a.end(); ++it)
        if (it.key() != "type" && std::none_of(form->fields.begin(), form->fields.end(), [&](const AnalysisField& f) { return it.key() == f.name; }))
            bad(where, "unknown key '" + it.key().toStdString() + "'");

    std::map<std::string, QString> values;
    for (const auto& f : form->fields) {
        if (!a.contains(f.name)) {
            if (f.required) bad(where, type + " needs " + f.name);
            continue;
        }
        const QJsonValue j = a[f.name];
        const QString v = j.toString();
        const bool list = std::string(f.kind) == "positives" || std::string(f.kind) == "counts";
        const bool control = std::any_of(v.begin(), v.end(), [&](QChar c) { return (c.isSpace() && !(list && c == ' ')) || c.unicode() < 0x20 || c == '"'; });
        if (!j.isString() || v.isEmpty() || control) bad(where + "." + f.name, list ? "a space-separated list" : "a non-empty string without spaces or quotes");
        const QStringList items = list ? v.split(' ', Qt::SkipEmptyParts) : QStringList{v};
        if (items.isEmpty()) bad(where + "." + f.name, "a space-separated list");
        for (const QString& item : items)
            if (const std::string w = wrong(f, item); !w.empty()) bad(where + "." + f.name, w);
        const bool names = QStringList{"voltage", "output", "node", "source", "vsource"}.contains(f.kind);
        values[f.name] = names ? items.join(' ') : QString::fromStdString(toSpice(items.join(' ').toStdString()));
    }

    // what holds between fields
    const auto has = [&](const char* k) { return values.count(k) && !braced(values[k]); };
    const auto num = [&](const char* k) { return siNumber(values[k].toStdString()); };
    if (has("start") && has("stop") && values.count("sweep")) {
        if (values["sweep"] != "lin" && !(num("start") > 0)) bad(where + ".start", "a " + values["sweep"].toStdString() + " sweep starts above 0 Hz");
        if (num("stop") < num("start")) bad(where + ".stop", "below the start frequency");
    }
    if (type == "tran") {
        if (has("stop") && has("start") && !(num("start") < num("stop"))) bad(where + ".start", "not before the stop time");
        if (has("stop") && has("step") && num("step") > num("stop")) bad(where + ".step", "longer than the whole run (stop)");
    }
    if (type == "dc" && has("start") && has("stop") && has("step")) {
        if (num("step") == 0) bad(where + ".step", "must not be 0");
        if ((num("stop") - num("start")) * num("step") < 0) bad(where + ".step", "its sign leads away from stop");
    }

    if (type == "hb") {
        const QStringList tones = values["tones"].split(' '), harms = values["harms"].split(' ');
        if (harms.size() != 1 && harms.size() != tones.size()) bad(where + ".harms", "one value, or one per tone");
        std::string c = ".hb " + values["tones"].toStdString() + "\n.options hbint numfreq=" + harms.join(',').toStdString();
        if (values.count("intmodmax")) c += " selectharms=diamond intmodmax=" + values["intmodmax"].toStdString();
        return c;
    }
    std::string c = "." + type;
    for (size_t k = 0; k < form->fields.size(); ++k) {
        const AnalysisField& f = form->fields[k];
        if (std::string(f.name) == "uic") {
            if (values.count("uic") && values["uic"] == "1") c += " uic";
            continue;
        }
        if (values.count(f.name)) {
            c += " " + values[f.name].toStdString();
            continue;
        }
        // positional: a later value needs this one's place filled
        const bool later = std::any_of(form->fields.begin() + (long)k + 1, form->fields.end(), [&](const AnalysisField& g) { return std::string(g.name) != "uic" && values.count(g.name); });
        if (!later) continue;
        if (std::string(f.name) != "start") bad(where, type + " needs " + f.name + " for what follows it");
        c += " 0";
    }
    return c;
}

QString analysesText(const QJsonArray& analyses) {
    QStringList out;
    for (const auto& v : analyses) {
        const QJsonObject a = v.toObject();
        const QString type = a["type"].toString();
        QStringList words{type}, keys;
        for (const auto& f : analysisForms())
            if (type == f.type)
                for (const auto& x : f.fields)
                    if (a.contains(x.name)) keys << x.name;
        for (const QString& k : a.keys())
            if (k != "type" && !keys.contains(k)) keys << k;
        for (const QString& k : keys) words << k + "=" + a[k].toString();
        out << words.join(' ');
    }
    return out.join("; ");
}

QJsonArray parseAnalyses(const QString& text, QString& error) {
    QJsonArray out;
    for (const QString& part : text.split(';', Qt::SkipEmptyParts)) {
        const QStringList words = part.split(' ', Qt::SkipEmptyParts);
        if (words.isEmpty()) continue;
        QJsonObject a{{"type", words[0]}};
        QString key;
        for (const QString& w : words.mid(1)) {
            const qsizetype eq = w.startsWith('{') ? -1 : w.indexOf('=');
            if (eq > 0 && eq < w.size() - 1) a[key = w.left(eq)] = w.mid(eq + 1);
            else if (eq < 0 && !key.isEmpty()) a[key] = a[key].toString() + " " + w;
            else error = "'" + w + "' is not name=value";
        }
        out.append(a);
    }
    return out;
}

}  // namespace sim
