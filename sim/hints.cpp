#include "sim/hints.h"

#include <QJsonObject>
#include <QRegularExpression>
#include <QStringList>

#include <algorithm>
#include <functional>
#include <map>
#include <set>
#include <sstream>
#include <vector>

namespace sim {

namespace {

struct Circuit {
    std::map<std::string, int> terminals;                       // node -> things connected to it
    std::vector<std::pair<std::string, std::string>> paths;     // pairs a DC current can pass between
};

std::string lower(std::string s) {
    for (auto& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

// The netlist's elements with its subcircuits written out: what each connects, and what conducts at DC. A part whose insides are not in the deck (a
// model file's subcircuit, a Verilog-A device) counts as joining all its pins, but a transistor's gate (element XM...) passes nothing.
Circuit read(const std::string& netlist) {
    std::map<std::string, std::pair<std::vector<std::string>, std::vector<std::vector<std::string>>>> subckts;  // name -> ports, lines
    std::vector<std::vector<std::string>> top;
    std::set<std::string> globals{"0"};
    std::string inside;
    std::istringstream in(netlist);
    for (std::string line; std::getline(in, line);) {
        std::istringstream words(lower(line));
        std::vector<std::string> t;
        for (std::string w; words >> w;) t.push_back(w);
        if (t.empty() || t[0][0] == '*') continue;
        if (t[0] == ".subckt" && t.size() > 1) inside = t[1], subckts[inside].first.assign(t.begin() + 2, t.end());
        else if (t[0] == ".ends") inside.clear();
        else if (t[0] == ".global") globals.insert(t.begin() + 1, t.end());
        else if (t[0][0] != '.') (inside.empty() ? top : subckts[inside].second).push_back(t);
    }
    Circuit c;
    std::function<void(const std::vector<std::string>&, const std::string&, const std::map<std::string, std::string>&, int)> add =
        [&](const std::vector<std::string>& t, const std::string& under, const std::map<std::string, std::string>& ports, int depth) {
            const auto node = [&](const std::string& n) {
                if (globals.count(n)) return n;
                if (const auto p = ports.find(n); p != ports.end()) return p->second;
                return under + n;
            };
            const char k = t[0][0];
            std::vector<std::string> pins;
            const auto take = [&](size_t n) {
                for (size_t i = 1; i <= n && i < t.size(); ++i) pins.push_back(node(t[i]));
            };
            const auto join = [&](std::initializer_list<std::pair<int, int>> pairs) {
                for (const auto& [a, b] : pairs)
                    if (a < (int)pins.size() && b < (int)pins.size()) c.paths.push_back({pins[(size_t)a], pins[(size_t)b]});
            };
            if (k == 'x') {
                size_t end = 1;
                while (end < t.size() && t[end].find('=') == std::string::npos) ++end;
                if (end < 3) return;
                const auto sub = subckts.find(t[end - 1]);
                if (sub != subckts.end() && depth < 50) {
                    std::map<std::string, std::string> inner;
                    for (size_t i = 0; i < sub->second.first.size() && i + 1 < end - 1; ++i) inner[sub->second.first[i]] = node(t[i + 1]);
                    for (const auto& l : sub->second.second) add(l, under + t[0] + ".", inner, depth + 1);
                    return;
                }
                take(end - 2);
                const bool mos = t[0].rfind("xm", 0) == 0;
                for (size_t i = 0; i < pins.size(); ++i) {
                    ++c.terminals[pins[i]];
                    if (i && !(mos && i == 1)) c.paths.push_back({pins[0], pins[i]});
                }
                return;
            }
            if (k == 'r' || k == 'l' || k == 'v' || k == 'd') take(2), join({{0, 1}});
            else if (k == 'c' || k == 'i' || k == 'f') take(2);
            else if (k == 'h') take(2), join({{0, 1}});
            else if (k == 'e') take(4), join({{0, 1}});
            else if (k == 'g') take(4);
            else if (k == 's') take(4), join({{0, 1}});
            else if (k == 'w') take(2), join({{0, 1}});
            else if (k == 't') take(4), join({{0, 2}, {1, 3}});
            else if (k == 'q') take(3), join({{0, 1}, {1, 2}});
            else if (k == 'j') take(3), join({{0, 2}, {1, 2}});
            else if (k == 'm') take(4), join({{0, 2}, {0, 3}, {2, 3}});
            else if (k == 'b') {
                take(2);
                if (t.size() > 3 && t[3].rfind("v=", 0) == 0) join({{0, 1}});
                // the nodes its expression reads are connected to, too
                std::string rest;
                for (size_t i = 3; i < t.size(); ++i) rest += t[i];
                static const QRegularExpression v("\\bv\\(([^(),]+)(,([^(),]+))?\\)");
                for (auto it = v.globalMatch(QString::fromStdString(rest)); it.hasNext();) {
                    const auto m = it.next();
                    for (const int g : {1, 3})
                        if (!m.captured(g).isEmpty()) ++c.terminals[node(m.captured(g).toStdString())];
                }
            } else if (k == 'k') return;
            else {  // anything else (a Verilog-A device): all its words up to its model, taken as joined
                size_t end = 1;
                while (end < t.size() && t[end].find('=') == std::string::npos) ++end;
                if (end > 1) take(end - 2);
                for (size_t i = 1; i < pins.size(); ++i) c.paths.push_back({pins[0], pins[i]});
            }
            for (const auto& p : pins) ++c.terminals[p];
        };
    for (const auto& line : top) add(line, "", {}, 0);
    return c;
}

QString list(const std::vector<std::string>& names) {
    QStringList out;
    for (size_t k = 0; k < names.size() && k < 8; ++k) out << QString::fromStdString(names[k]);
    if (names.size() > 8) out << QString("%1 more").arg(names.size() - 8);
    return out.join(", ");
}

}  // namespace

QJsonArray hints(const std::string& log, const std::string& netlist) {
    QJsonArray out;
    const auto say = [&](const char* kind, const QString& title, const QString& text, const std::vector<std::string>& nodes = {}, const char* option = "", const char* value = "") {
        QJsonObject h{{"kind", kind}, {"title", title}, {"text", text}};
        QJsonArray n;
        for (const auto& x : nodes) n.append(QString::fromStdString(x));
        if (!n.isEmpty()) h["nodes"] = n;
        if (*option) h["option"] = QJsonObject{{"name", option}, {"value", value}};
        out.append(h);
    };
    const QString text = QString::fromStdString(log);
    const auto has = [&](const char* re) { return text.contains(QRegularExpression(re, QRegularExpression::CaseInsensitiveOption)); };
    const auto first = [&](const char* re) { return QRegularExpression(re, QRegularExpression::CaseInsensitiveOption).match(text).captured(1); };

    // ── what the netlist shows ──
    const Circuit c = read(netlist);
    std::map<std::string, std::string> parent;
    std::function<std::string(const std::string&)> find = [&](const std::string& n) {
        const auto it = parent.find(n);
        if (it == parent.end() || it->second == n) return n;
        return it->second = find(it->second);
    };
    for (const auto& [a, b] : c.paths) parent[find(a)] = find(b);
    std::vector<std::string> floating, lone;
    for (const auto& [n, count] : c.terminals) {
        if (n == "0") continue;
        if (find(n) != find("0")) floating.push_back(n);
        if (count == 1) lone.push_back(n);
    }
    if (!c.terminals.empty() && !c.terminals.count("0"))
        say("no_dc_path", "Nothing is connected to ground", "The circuit needs a reference: name one net gnd! (in the schematic, a wire name or a label).");
    else if (!floating.empty())
        say("no_dc_path", "No DC path to ground: " + list(floating),
            "Only capacitors, current sources or transistor gates reach " + list(floating) + ", so nothing sets its DC voltage, and what a run shows there means nothing. "
            "Add a resistor (1G is usually harmless) or a DC source to it, or set rshunt for this test, which puts that resistance from every node to ground.",
            floating, "rshunt", "1e12");
    if (!lone.empty())
        say("one_terminal", "One thing only on: " + list(lone),
            list(lone) + " has a single connection, so no current can flow there. Often a wire that stops short of a pin, or two wire names spelled differently: check the schematic (Check > Check).", lone);

    // ── what the simulator said ──
    if (has("unknown subcircuit|is not defined|model .* not found|cannot (open|read|find).*(include|lib|model|osdi)")) {
        const QString name = first("(?:model|subcircuit) '([^']+)'");
        say("missing_model", "A model is missing" + (name.isEmpty() ? QString() : ": " + name),
            "The netlist names " + (name.isEmpty() ? QString("a model") : name) + ", and no file the test reads defines it. Give the file (and its section) in the test's Models column, "
            "or check the part's model name; a part of a process kit needs the kit's model files.");
    } else if (has("singular matrix: check branch")) {
        say("source_loop", "Voltage sources in a loop (at " + first("check branch ([^ ]+)") + ")",
            "Two voltage sources, inductors or 0-ohm paths close a loop, so their currents have no single answer. Take one out, or put a small resistance (1 mohm) in series.");
    } else if (has("singular matrix")) {
        say("singular", "The equations have no single answer",
            "The simulator found nothing to fix a voltage or current by" + (has("check node") ? " (at " + first("check node '?([^' ]+)") + ")" : QString()) +
            ". Look for a node with no DC path to ground, or a source expression that is flat there.", {}, "rshunt", "1e12");
    } else if (has("timestep too small|step failed to converge")) {
        const QString at = first("t=([0-9.eE+-]+) s");
        const QString where = at.isEmpty() ? QString() : " at " + at + " s";
        say("time_step", "The time step became too small" + where,
            "Something changes faster than the simulator can follow" + where + ": an ideal edge or switch, a source expression that jumps, or a node with no capacitance in a fast loop. "
            "Give edges a rise time and nodes a little capacitance. The Gear method damps ringing that stalls the trapezoidal one.", {}, "method", "gear");
        say("time_step", "Or ask for less accuracy", "A looser tolerance lets larger errors through, and can get past the difficult instant. Check the result against a finer run.", {}, "reltol", "1e-2");
    } else if (has("operating point did not converge|DC bias failed|did not converge")) {
        say("no_convergence", "No operating point was found",
            "Newton's method did not settle. Look first for a mistake: a source of the wrong sign or size, a transistor with its terminals swapped, a feedback loop that fights itself. "
            "Then let it take more iterations.", {}, "itl1", "500");
        say("no_convergence", "Step up the leakage (gmin stepping)", "The simulator adds a leak across every junction and takes it away again step by step.", {}, "gminsteps", "1");
    }
    return out;
}

}  // namespace sim
