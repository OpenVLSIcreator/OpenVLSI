// test_behind: the curves behind a number. What must hold: every curve given is a waveform; a reading of a curve (value, a peak, dB20 of either)
// is that curve's own value at the place given; a crossing's place is where the curve has the level; an operating point has no curve.
#include "sim/behind.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <stdexcept>

static int g_fail = 0;
static void check(bool ok, const std::string& what) {
    std::printf("  [%s] %s\n", ok ? "PASS" : "FAIL", what.c_str());
    if (!ok) ++g_fail;
}

int main() {
    using namespace std::complex_literals;
    // An amplifier of gain 100 with poles at 1 MHz, 300 MHz and 300 MHz; two ramps through 0.5 V at 3 ns and 5 ns
    sim::Wave gain, a, b;
    for (int k = 0; k <= 600; ++k) {
        const double f = std::pow(10, 3 + k / 100.0);
        gain.x.push_back(f), gain.y.push_back(100.0 / ((1.0 + 1i * f / 1e6) * std::pow(1.0 + 1i * f / 3e8, 2)));
    }
    gain.scale = "frequency";
    for (int k = 0; k <= 100; ++k) {
        const double t = k * 1e-10;
        a.x.push_back(t), b.x.push_back(t);
        a.y.push_back(std::min(1.0, t / 6e-9)), b.y.push_back(std::clamp((t - 4e-9) / 2e-9, 0.0, 1.0));
    }
    a.scale = b.scale = "time";
    const sim::Lookup lookup = [&](const std::string& kind, const std::string& name) -> sim::Wave {
        if (kind == "VF") return gain;
        if (kind == "VT") return name == "a" ? a : b;
        if (kind == "VOP") return {{}, {0.6}, "", ""};
        throw std::runtime_error("no " + kind);
    };
    const auto shown = [](const sim::Behind& h) {
        std::string s;
        for (const auto& w : h.waves) s += (s.empty() ? "" : " | ") + w;
        for (const auto& [w, x] : h.places) s += " @" + sim::si(x, 6);
        return s;
    };
    const auto near = [](double x, double y) { return std::abs(x - y) <= 1e-6 * std::max(std::abs(x), std::abs(y)); };

    struct Case { const char* expression; std::vector<std::string> waves; size_t places; };
    for (const Case& c : {Case{"dB20(value(VF(out), 10k))", {"dB20(VF(out))"}, 1}, {"ugf(VF(out))", {"dB20(VF(out))"}, 1}, {"bandwidth(VF(out)) / 1M", {"dB20(VF(out))"}, 1},
                          {"phaseMargin(VF(out))", {"dB20(VF(out))", "phase(VF(out))"}, 2}, {"gainMargin(VF(out))", {"dB20(VF(out))", "phase(VF(out))"}, 2},
                          {"delay(VT(a), 0.5, VT(b), 0.5)", {"VT(a)", "VT(b)"}, 2}, {"ymax(VT(a)) - ymin(VT(b))", {"VT(a)", "VT(b)"}, 2}, {"average(VT(a))", {"VT(a)"}, 0},
                          {"riseTime(VT(b))", {"VT(b)"}, 2}, {"cross(VT(a) - VT(b), 0, 1, \"falling\")", {"VT(a) - VT(b)"}, 1}, {"VOP(out) * 2", {}, 0}, {"3 + 1e-9", {}, 0},
                          {"value(dB20(VF(out)), ugf(VF(out)))", {"dB20(VF(out))"}, 1}, {"VOP(out) * value(VT(a), 1n) - 1e-3", {"(VOP(out) * VT(a)) - 1e-3"}, 1},
                          {"-value(VT(a), 1n)", {"-VT(a)"}, 1}, {"cross(VT(a), 7)", {"VT(a)"}, 0}, {" VT(a) ", {"VT(a)"}, 0}, {"1/ugf(VF(out))", {"dB20(VF(out))"}, 1}}) {
        const sim::Behind got = sim::behind(c.expression, lookup);
        bool all = true;
        for (const auto& w : got.waves) all = all && !sim::evaluate(w, lookup).scalar();
        check(got.waves == c.waves && got.places.size() == c.places && all && std::all_of(got.places.begin(), got.places.end(), [&](const auto& p) { return std::count(got.waves.begin(), got.waves.end(), p.first) == 1; }), std::string(c.expression) + ": " + shown(got));
    }
    // A reading is its curve's value at the place, whatever is done to it
    for (const char* e : {"dB20(value(VF(out), 10k))", "phase(value(VF(out), 3meg))", "dB20(mag(value(VF(out), 1meg)) * 2)", "ymax(VT(a)) * 3 - 1", "-(value(VT(b), 5.5n) + VOP(out))", "2 ^ ymin(VT(b))", "-2 ^ value(VT(a), 1n)", "4 - 2 - value(VT(a) - VT(b), 1n) * 3", "dB20(ymax(mag(VF(out))))"}) {
        const sim::Behind got = sim::behind(e, lookup);
        const double number = sim::evaluate(e, lookup).y[0].real();
        const double there = got.waves.size() == 1 && got.places.size() == 1 ? sim::evaluate("real(value(" + got.waves[0] + "," + std::to_string(got.places[0].second * 1e12) + "p))", lookup).y[0].real() : NAN;
        check(std::abs(there - number) <= 1e-3 * std::max(1.0, std::abs(number)), std::string(e) + " = " + sim::si(number, 6) + ", and " + shown(got) + " is " + sim::si(there, 6));
    }
    const auto two = sim::behind("delay(VT(a), 0.5, VT(b), 0.5)", lookup).places;
    check(two.size() == 2 && two[0].first == "VT(a)" && two[1].first == "VT(b)" && near(two[0].second, 3e-9) && near(two[1].second, 5e-9), "the delay's two crossings are where the ramps pass 0.5 V: 3 ns and 5 ns");
    const auto rise = sim::behind("riseTime(VT(b))", lookup).places;
    check(rise.size() == 2 && near(rise[0].second, 4.2e-9) && near(rise[1].second, 5.8e-9), "a rise time's are its 10 % and 90 %");
    const auto pm = sim::behind("phaseMargin(VF(out))", lookup).places, gm = sim::behind("gainMargin(VF(out))", lookup).places;
    check(pm.size() == 2 && near(pm[0].second, pm[1].second) && near(pm[0].second, sim::evaluate("ugf(VF(out))", lookup).y[0].real()), "a phase margin's place is where the gain is 1");
    // 1, 300, 300 MHz: the phase passes 180 at f with atan(f/1M) + 2 atan(f/300M) = pi, f^2 = p2^2 + 2 p1 p2
    check(gm.size() == 2 && std::abs(gm[0].second / std::sqrt(9e16 + 2 * 1e6 * 3e8) - 1) < 1e-3, "a gain margin's is where the phase passes 180 degrees: " + (gm.empty() ? "" : sim::si(gm[0].second)));
    for (const char* e : {"VX(out)", "nothing(3)", "", "VT(a"}) {
        bool refused = false;
        try {
            sim::behind(e, lookup);
        } catch (const std::exception&) { refused = true; }
        check(refused, std::string("refused, unreadable: '") + e + "'");
    }
    std::printf("%s (%d failures)\n", g_fail ? "FAILED" : "OK", g_fail);
    return g_fail ? 1 : 0;
}
