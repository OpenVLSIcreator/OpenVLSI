#include "sim/behind.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <optional>
#include <stdexcept>

namespace sim {

namespace {

std::string trim(const std::string& s) {
    const size_t a = s.find_first_not_of(" \t"), b = s.find_last_not_of(" \t");
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}

// What is behind one part of an expression. curve: the one this is the value of, where it was read, so that dB20 of a value can show as the
// value of a dB20; "" when it is none's (a time, a mean, two readings together)
struct Read {
    Behind behind;
    std::string curve;
    bool any() const { return !behind.waves.empty(); }
};
void add(Behind& to, const Behind& more) {
    for (const auto& w : more.waves) if (std::find(to.waves.begin(), to.waves.end(), w) == to.waves.end()) to.waves.push_back(w);
    for (const auto& p : more.places) if (std::isfinite(p.second) && std::find(to.places.begin(), to.places.end(), p) == to.places.end()) to.places.push_back(p);
}

size_t closing(const std::string& e, size_t open) {  // the ) of this (
    int depth = 0;
    bool quoted = false;
    for (size_t k = open; k < e.size(); ++k) {
        if (e[k] == '"') quoted = !quoted;
        if (!quoted) depth += e[k] == '(' ? 1 : e[k] == ')' ? -1 : 0;
        if (depth == 0) return k;
    }
    return std::string::npos;
}
std::vector<std::string> arguments(const std::string& e) {
    std::vector<std::string> out{""};
    int depth = 0;
    bool quoted = false;
    for (const char c : e) {
        if (c == '"') quoted = !quoted;
        if (!quoted) depth += c == '(' ? 1 : c == ')' ? -1 : 0;
        if (c == ',' && !depth && !quoted) out.push_back("");
        else out.back() += c;
    }
    for (auto& a : out) a = trim(a);
    return out;
}
// Where the last of these operators stands outside brackets between two operands (neither a sign nor an exponent's): the calculator works from the left. Of ^ the first
size_t operatorAt(const std::string& e, const std::string& ops) {
    int depth = 0;
    bool quoted = false;
    size_t at = std::string::npos;
    for (size_t k = 0; k < e.size(); ++k) {
        const char c = e[k];
        if (c == '"') quoted = !quoted;
        if (!quoted) depth += c == '(' ? 1 : c == ')' ? -1 : 0;
        if (!k || quoted || depth || ops.find(c) == std::string::npos) continue;
        const size_t p = e.find_last_not_of(" \t", k - 1);
        if (p == std::string::npos || std::string("+-*/^").find(e[p]) != std::string::npos) continue;
        if ((c == '+' || c == '-') && p == k - 1 && (e[p] == 'e' || e[p] == 'E') && k + 1 < e.size() && std::isdigit((unsigned char)e[k + 1])) {
            size_t from = p;  // 1e-9: the word before begins as a number
            while (from > 0 && (std::isalnum((unsigned char)e[from - 1]) || e[from - 1] == '.' || e[from - 1] == '_')) --from;
            if (from < p && (std::isdigit((unsigned char)e[from]) || e[from] == '.')) continue;
        }
        at = k;
        if (c == '^') break;
    }
    return at;
}

// An operand as it can stand beside an operator
std::string operand(const std::string& e) {
    const bool plain = operatorAt(e, "+-*/^") == std::string::npos && (e.empty() || e.front() != '-');
    return plain ? e : "(" + e + ")";
}

class Reader {
public:
    explicit Reader(const Lookup& lookup) : lookup_(lookup) {}

    std::optional<Wave> evaluated(const std::string& e) const {
        try {
            return evaluate(e, lookup_);
        } catch (const std::exception&) {
            return std::nullopt;
        }
    }

    Read number(const std::string& given) const {
        const std::string e = trim(given);
        if (e.empty()) return {};
        if (closing(e, 0) == e.size() - 1 && e.front() == '(') return number(e.substr(1, e.size() - 2));
        for (const char* ops : {"+-", "*/", "^"}) {
            if (*ops == '^' && e.front() == '-') break;  // -a^b is -(a^b)
            const size_t k = operatorAt(e, ops);
            if (k == std::string::npos) continue;
            const std::string left = trim(e.substr(0, k)), right = trim(e.substr(k + 1)), op = std::string(" ") + e[k] + " ";
            Read a = number(left), b = number(right);
            if (!b.any()) return lifted(a, operand(a.curve) + op + right);
            if (!a.any()) return lifted(b, left + op + operand(b.curve));
            add(a.behind, b.behind);
            return {a.behind, ""};
        }
        if (e.front() == '-') {
            const Read a = number(e.substr(1));
            return lifted(a, "-" + operand(a.curve));
        }
        const size_t open = e.find('(');
        if (open == std::string::npos || closing(e, open) != e.size() - 1) return {};  // a plain number, or a string
        const std::string fn = trim(e.substr(0, open));
        const std::vector<std::string> args = arguments(e.substr(open + 1, e.size() - open - 2));
        for (const auto& a : args)
            if (const auto w = evaluated(a); w && !w->scalar()) return measured(fn, e, args);
        // A function of numbers, point by point: of one reading, the reading of the function of its curve
        Behind all;
        Read one;
        int readings = 0;
        std::string whole;
        for (const auto& a : args) {
            const Read r = number(a);
            if (r.any()) one = r, ++readings, add(all, r.behind);
            whole += (whole.empty() ? "" : ", ") + (r.any() ? r.curve : a);
        }
        return readings == 1 ? lifted(one, fn + "(" + whole + ")") : Read{all, ""};
    }

private:
    const Lookup& lookup_;

    // `whole`, a function of r's curve point by point, in that curve's place
    Read lifted(const Read& r, const std::string& whole) const {
        const auto w = r.curve.empty() ? std::nullopt : evaluated(whole);
        if (!w || w->scalar()) return {r.behind, ""};
        Read out = r;
        std::replace(out.behind.waves.begin(), out.behind.waves.end(), r.curve, whole);
        for (auto& p : out.behind.places) if (p.first == r.curve) p.first = whole;
        out.curve = whole;
        return out;
    }

    // A function that took curves: what it measured them on, and where
    Read measured(const std::string& fn, const std::string& e, const std::vector<std::string>& args) const {
        Read out;
        std::vector<std::string> mine;  // the curves of the first argument: its gain in dB, and its phase
        const auto at = [&](double x) { for (const auto& w : mine) add(out.behind, {{}, {{w, x}}}); };
        const auto real = [&](const std::string& expression) -> std::optional<double> {
            const auto w = evaluated(expression);
            return w && w->scalar() && w->y[0].imag() == 0 ? std::optional<double>(w->y[0].real()) : std::nullopt;
        };
        const auto read = [&](const std::string& expression) { if (const auto x = real(expression)) at(*x); };
        const bool margin = fn == "phaseMargin" || fn == "gainMargin";
        for (size_t k = 0; k < args.size(); ++k) {
            const std::string& a = args[k];
            const auto w = evaluated(a);
            if (!w || w->scalar()) {
                add(out.behind, number(a).behind);  // the x of value(w, ugf(w)) has a curve too
                continue;
            }
            std::vector<std::string> curves{a};
            if ((margin || fn == "ugf" || fn == "bandwidth") && evaluated("dB20(" + a + ")")) curves = {"dB20(" + a + ")"};  // measured on the gain in dB
            if (margin) curves.push_back("phase(" + a + ")");
            add(out.behind, {curves, {}});
            if (!k) mine = curves;
        }
        const std::string& own = args[0];
        const auto w = evaluated(own);
        if (!w || w->scalar()) return out;
        const auto extreme = [&](bool most) {
            size_t k = 0;
            for (size_t n = 1; n < w->y.size(); ++n) if (most ? w->y[n].real() > w->y[k].real() : w->y[n].real() < w->y[k].real()) k = n;
            at(w->x[k]);
        };
        const double from = w->y.front().real(), to = w->y.back().real();
        // y where x is: the curve's own value
        if (fn == "value" && args.size() > 1) read(args[1]), out.curve = own;
        else if (fn == "ymax" || fn == "ymin") extreme(fn == "ymax"), out.curve = own;
        else if (fn == "xmax" || fn == "xmin") extreme(fn == "xmax");
        else if (fn == "harmonic" && args.size() > 1) {
            if (const auto k = real(args[1]); k && *k >= 0 && *k < (double)w->x.size()) at(w->x[(size_t)*k]), out.curve = own;
        }
        // an x
        else if (fn == "cross" || fn == "ugf" || fn == "bandwidth" || fn == "fundamental") read(e);
        else if (fn == "phaseMargin") read("ugf(" + own + ")");
        else if (fn == "delay" && args.size() == 4) {
            read("cross(" + own + "," + args[1] + ")");
            mine = {args[2]};
            read("cross(" + args[2] + "," + args[3] + ")");
        }
        else if (fn == "overshoot") extreme(to > from);
        else if (fn == "settlingTime") {
            if (const auto t = real(e)) at(w->x.front() + *t);
        } else if (fn == "riseTime" || fn == "fallTime" || fn == "slewRate") {
            for (size_t k = 1; k <= 2; ++k) {
                const auto percent = args.size() > k ? real(args[k]) : std::optional<double>(k == 1 ? 10 : 90);
                char level[40];
                std::snprintf(level, sizeof level, "%.17g", from + percent.value_or(0) / 100 * (to - from));
                if (percent) read("cross(" + own + "," + level + ",1,\"" + (to > from ? "rising" : "falling") + "\")");
            }
        } else if (fn == "gainMargin") {  // where the phase passes 180 degrees: it jumps from one end of its range to the other
            const auto p = evaluated("phase(" + own + ")");
            for (size_t k = 1; p && k < p->y.size(); ++k) {
                const double a = p->y[k - 1].real(), b = p->y[k].real(), edge = a < 0 ? -180 : 180;
                if (std::abs(b - a) <= 180) continue;
                at(p->x[k - 1] + (p->x[k] - p->x[k - 1]) * (edge - a) / (b + 2 * edge - a));
                break;
            }
        }
        return out;
    }
};

}  // namespace

Behind behind(const std::string& expression, const Lookup& lookup) {
    const Reader reader(lookup);
    if (const auto whole = reader.evaluated(expression); whole && !whole->scalar()) return {{trim(expression)}, {}};
    Behind out = reader.number(expression).behind;
    if (out.waves.empty()) evaluate(expression, lookup);  // nothing to show for it: when it cannot be read either, that says why
    return out;
}

}  // namespace sim
