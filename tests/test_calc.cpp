// test_calc: the calculator's signal functions against closed forms, on uneven time steps: a sine of known amplitude, noise and
// harmonics (SNR, SNDR, SFDR, ENOB), an ADC ramp with chosen errors (INL, DNL), and what must be refused.
#include "sim/calc.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <random>
#include <string>

static int g_fail = 0;
static void check(bool ok, const std::string& what) {
    std::printf("  [%s] %s\n", ok ? "PASS" : "FAIL", what.c_str());
    if (!ok) ++g_fail;
}
using cplx = std::complex<double>;

static std::map<std::string, sim::Wave> g_waves;
static sim::Wave lookup(const std::string&, const std::string& name) {
    const auto it = g_waves.find(name);
    if (it == g_waves.end()) throw std::runtime_error("no " + name);
    return it->second;
}
static sim::Wave eval(const std::string& e) { return sim::evaluate(e, lookup); }
static double val(const std::string& e) { return eval(e).y.at(0).real(); }
static void near(const std::string& e, double want, double tol) {
    double got = NAN;
    std::string why;
    try { got = val(e); } catch (const std::exception& x) { why = x.what(); }
    check(std::abs(got - want) <= tol, e + " = " + std::to_string(got) + " (want " + std::to_string(want) + ") " + why);
}
static void refuses(const std::string& e, const std::string& why) {
    std::string got = "no error";
    try { eval(e); } catch (const std::runtime_error& x) { got = x.what(); }
    check(got.find(why) != std::string::npos, "refused: " + e + " (" + got + ")");
}

// y(t) sampled on [0, T] at uneven steps: n steps whose lengths vary by 4 to 1
template <class F>
static sim::Wave uneven(double T, int n, F y, const char* scale = "time", unsigned seed = 1) {
    std::mt19937 rng(seed);
    std::uniform_real_distribution<double> step(0.4, 1.6);
    std::vector<double> x{0};
    for (int k = 0; k < n; ++k) x.push_back(x.back() + step(rng));
    sim::Wave w{{}, {}, scale, "V"};
    for (double& t : x) t *= T / x.back();
    x.back() = T;
    for (const double t : x) w.x.push_back(t), w.y.push_back(y(t));
    return w;
}

int main() {
    const double tau = 2 * M_PI;
    g_waves["sine"] = uneven(1.0, 20000, [&](double t) { return 2 * std::sin(tau * 10 * t); });
    g_waves["sq"] = uneven(1.0, 4000, [](double t) { return t * t; });
    g_waves["line"] = uneven(2.0, 100, [](double t) { return 3 * t + 1; });

    // ── mathematics ──
    near("ln(exp(1.5))", 1.5, 1e-12);
    near("sin(1)^2 + cos(1)^2 + tan(atan(2))", 3, 1e-12);
    near("asin(1) + acos(1)", M_PI / 2, 1e-12);
    near("floor(2.7) + ceil(2.2) + round(2.5) + sign(-3) + min(1, 2) + max(1, 2)", 2 + 3 + 3 - 1 + 1 + 2, 0);
    near("tanh(0.5) - sinh(0.5) / cosh(0.5)", 0, 1e-12);
    refuses("ln(-1)", "negative");
    refuses("ln(0)", "of 0");
    refuses("log10(-1)", "negative");
    refuses("asin(2)", "-1 to 1");
    refuses("exp(1000)", "not a finite");
    refuses("min(1)", "takes 2 argument(s): min(a, b)");
    refuses("frob(1)", "no function frob");

    // ── calculus on uneven steps ──
    near("value(integ(VT(sine)), 0.05)", 2.0 / (tau * 10) * 2, 1e-5);  // half a period: 2A/w
    near("ymax(integ(VT(sq)))", 1.0 / 3, 1e-6);
    near("value(integ(VT(line), 0.5, 1.5), 1.5)", 3 * (1.5 * 1.5 - 0.25) / 2 + 1, 1e-9);
    near("value(deriv(VT(sq)), 0.5)", 1.0, 1e-6);  // exact for a parabola, ends too
    near("value(deriv(VT(sq)), 1)", 2.0, 1e-6);
    near("value(runavg(VT(line)), 2)", 4, 1e-9);
    near("value(runavg(VT(line), 0.5), 2)", 3 * 1.75 + 1, 1e-9);
    near("average(clip(VT(line), 0.5, 1.5))", 4, 1e-9);
    near("ymin(clip(VT(line), 0.5, 1.5)) + ymax(clip(VT(line), 0.5, 1.5))", 8, 1e-9);
    refuses("clip(VT(line), 1, 5)", "not inside");
    near("ymax(VT(line) - xvals(VT(line)) * 3)", 1, 1e-9);
    near("rms(err(VT(sine), VT(sine) * 0.5))", std::sqrt(2.0) / std::sqrt(1.0) * 0.5, 1e-4);
    g_waves["coarse"] = uneven(2.0, 37, [](double t) { return 3 * t; }, "time", 9);
    near("ymax(abs(err(VT(line), VT(coarse)) - 1))", 0, 1e-9);  // different steps: interpolated
    {
        const double delay = 3e-3;
        sim::Wave h{{}, {}, "frequency", "V"};
        for (int k = 0; k <= 2000; ++k) {
            const double f = k * k / 4000.0;  // uneven
            h.x.push_back(f), h.y.push_back(std::polar(1.0, -tau * f * delay));
        }
        g_waves["delay"] = h;
        near("average(groupDelay(VF(delay)))", delay, 1e-9);
        near("ymin(unwrap(VF(delay)))", -360 * 1000 * delay, 1e-6);
        near("ymin(unwrap(phase(VF(delay))))", -360 * 1000 * delay, 1e-6);
        refuses("groupDelay(VT(line))", "over frequency");
    }

    // ── statistics ──
    near("stddev(VT(sine))", std::sqrt(2.0), 1e-4);
    near("rms(VT(sine))", std::sqrt(2.0), 1e-4);
    near("mean(VT(line))", 4, 1e-9);
    near("peak(VT(sine) - 1)", 3, 1e-5);
    near("peakToPeak(VT(sine))", 4, 1e-5);
    near("xmax(VT(line))", 2, 0);
    near("xmin(VT(line))", 0, 0);
    {
        // a line spends the same time in every bin; a sine piles up at its ends (arcsine law)
        const sim::Wave h = eval("histogram(VT(line), 4)");
        bool flat = h.y.size() == 4 && h.scale == "value" && h.unit == "%";
        for (const cplx v : h.y) flat = flat && std::abs(v.real() - 25) < 1e-9;
        check(flat, "histogram of a ramp: 25 % in each of 4 bins, uneven steps and all");
        check(std::abs(eval("histogram(VT(sine), 4)").y[0].real() - 100.0 / 3) < 0.05, "histogram of a sine: a third of the time in its lowest quarter");  // asin(-.5) - asin(-1) over pi
        refuses("histogram(VT(line), 1)", "2 to 4096");
    }

    // ── spectra ──
    g_waves["tones"] = uneven(1.0, 100000, [&](double t) { return 0.3 + 1.0 * std::sin(tau * 50 * t) + 0.25 * std::cos(tau * 120 * t); });
    near("value(mag(fft(VT(tones), 4096)), 50)", 1.0, 1e-3);
    near("value(mag(fft(VT(tones), 4096)), 120)", 0.25, 1e-3);
    near("value(mag(fft(VT(tones), 4096)), 0)", 0.3, 1e-3);
    near("value(mag(fft(VT(tones), 4096, \"hann\")), 50)", 1.0, 1e-3);
    for (const char* e : {"psd(VT(tones), 4096)", "psd(VT(tones), 4096, \"blackmanharris\")"}) {
        const sim::Wave p = eval(e);
        double sum = 0;  // Parseval: the bins times their width make the mean square
        for (const cplx v : p.y) sum += v.real() * p.x[1];
        check(std::abs(sum - (0.3 * 0.3 + 0.5 + 0.25 * 0.25 / 2)) < 2e-3, std::string(e) + " sums to the mean square: " + std::to_string(sum));
    }
    near("rms(err(ifft(fft(VT(tones), 4096)), VT(tones)))", 0, 1e-3);
    near("value(window(VT(line), \"hann\"), 1)", 4, 1e-2);
    refuses("fft(VT(tones), 1000)", "power of two");
    refuses("fft(VT(tones), 4096, \"gauss\")", "no window");
    g_waves["few"] = uneven(1.0, 4, [](double t) { return t; });
    refuses("fft(VT(few))", "too few");
    refuses("fft(VF(delay))", "already over frequency");

    // ── one tone: noise and harmonics as theory says ──
    {
        const int n = 8192;
        const double sigma = 2e-4, h2 = 1e-3, h3 = 2e-3;
        std::mt19937 rng(7);
        std::normal_distribution<double> noise(0, sigma);
        auto tone = [&](double t) { return 0.6 + std::sin(tau * 101 * t) + h2 * std::sin(tau * 202 * t + 1) + h3 * std::sin(tau * 303 * t + 2); };
        sim::Wave w{{}, {}, "time", "V"};
        for (int k = 0; k <= n; ++k) w.x.push_back((double)k / n), w.y.push_back(tone((double)k / n) + noise(rng));
        g_waves["adc"] = w;
        const double snr = 10 * std::log10(0.5 / (sigma * sigma)), sndr = 10 * std::log10(0.5 / (sigma * sigma + (h2 * h2 + h3 * h3) / 2)),
                     sfdr = 20 * std::log10(1 / h3);
        near("snr(VT(adc))", snr, 0.3);
        near("sndr(VT(adc))", sndr, 0.2);
        near("sfdr(VT(adc))", sfdr, 0.2);
        near("enob(VT(adc))", (sndr - 10 * std::log10(1.5)) / (20 * std::log10(2.0)), 0.05);
        near("sndr(VT(adc), \"rectangular\")", sndr, 0.2);  // coherent: no window needed
        // uneven steps, no noise: the harmonics alone
        g_waves["dist"] = uneven(1.0, 200000, tone);
        near("sndr(VT(dist), \"blackmanharris\", 10, 4096)", 10 * std::log10(1 / (h2 * h2 + h3 * h3)), 0.1);
        near("sfdr(VT(dist), \"blackmanharris\", 10, 4096)", sfdr, 0.1);
        // not a whole number of periods: the window holds the tone together
        g_waves["skew"] = uneven(1.0, 100000, [&](double t) { return std::sin(tau * 101.37 * t) + h3 * std::sin(tau * 304.11 * t); });
        near("sfdr(VT(skew), \"blackmanharris\", 10, 4096)", sfdr, 0.5);
        g_waves["short"] = uneven(1.0, 1000, [&](double t) { return std::sin(tau * 1.5 * t); });
        refuses("snr(VT(short), \"rectangular\")", "fewer than 2 periods");
        refuses("snr(VT(short))", "fewer than 6 periods");
        refuses("snr(VT(line) * 0 + 1)", "constant");
    }

    // ── an ADC ramp with chosen errors ──
    {
        // 3 bits, 0 .. 8 V of ramp: transitions at k volts, each moved by a chosen error; codes are read at uneven instants,
        // with a pair astride each transition so it is known to 2 ns
        const std::vector<double> err{0, 0.2, -0.1, 0.3, 0.0, -0.25, 0.0};  // of transitions 1 .. 7
        std::vector<double> t;
        for (int k = 0; k < 7; ++k) t.push_back(k + 1 + err[(size_t)k]);
        std::mt19937 rng(3);
        std::uniform_real_distribution<double> anywhere(0, 8);
        std::vector<double> x{0, 8};
        for (int k = 0; k < 300; ++k) x.push_back(anywhere(rng));
        for (const double e : t) x.push_back(e - 1e-9), x.push_back(e + 1e-9);
        std::sort(x.begin(), x.end());
        sim::Wave w{{}, {}, "time", ""};
        for (const double at : x) w.x.push_back(at), w.y.push_back((double)(std::upper_bound(t.begin(), t.end(), at) - t.begin()));
        g_waves["ramp"] = w;
        const double lsb = (t.back() - t.front()) / 6;
        const sim::Wave dnl = eval("dnl(VT(ramp))"), inl = eval("inl(VT(ramp))");
        bool d = dnl.x.size() == 6 && dnl.scale == "code", i = inl.x.size() == 7;
        for (size_t k = 0; d && k < 6; ++k) d = std::abs(dnl.y[k].real() - ((t[k + 1] - t[k]) / lsb - 1)) < 1e-6 && dnl.x[k] == (double)k + 1;
        for (size_t k = 0; i && k < 7; ++k) i = std::abs(inl.y[k].real() - ((t[k] - t[0]) / lsb - (double)k)) < 1e-6;
        check(d, "dnl gives back the chosen code widths");
        check(i && std::abs(inl.y.front().real()) < 1e-12 && std::abs(inl.y.back().real()) < 1e-9, "inl gives back the chosen transition errors, end points zero");
        g_waves["volts"] = uneven(8.0, 8000, [](double u) { return u; });
        near("ymax(a2d(VT(volts), 0, 8, 3))", 7, 0);
        near("ymax(abs(dnl(a2d(VT(volts), 0, 8, 3))))", 0, 1e-2);  // an ideal converter
        near("ymax(abs(err(d2a(a2d(VT(volts), 0, 8, 10), 0, 8, 10), VT(volts))))", 4.0 / 1024, 4.0 / 1024 + 1e-12);
        refuses("dnl(VT(volts))", "whole codes");
        refuses("dnl(a2d(VT(volts), 0, 8, 1))", "four codes");
        refuses("a2d(VT(volts), 1, 1, 3)", "above low");
    }

    // ── timing ──
    {
        g_waves["clk"] = uneven(1.0, 20000, [&](double t) { return std::sin(tau * 10 * t) > 0.5 ? 1.0 : 0.0; });
        near("average(period(VT(clk)))", 0.1, 1e-5);
        near("average(frequency(VT(clk)))", 10, 1e-2);
        near("average(dutyCycle(VT(clk)))", 100.0 / 3, 0.2);  // sin > 1/2 a third of the time
        refuses("period(clip(VT(clk), 0, 0.15))", "two whole periods");
        // edges at k + d_k with d alternating +-0.01: trapezoidal, so each crossing is exact
        sim::Wave j{{0}, {0.0}, "time", "V"};
        for (int k = 1; k <= 40; ++k) {
            const double e = k + (k % 2 ? 0.01 : -0.01);
            const bool high = k % 2;  // NRZ 1010: it changes every unit interval
            j.x.push_back(e - 0.05), j.y.push_back(high ? 0 : 1);
            j.x.push_back(e + 0.05), j.y.push_back(high ? 1 : 0);
        }
        j.x.push_back(41), j.y.push_back(j.y.back());
        g_waves["nrz"] = j;
        near("eyeWidth(VT(nrz), 1)", 1 - 0.02, 1e-9);
        near("eyeHeight(VT(nrz), 1)", 1, 1e-9);
        const sim::Wave eye = eval("eye(VT(nrz), 1)");
        double most = 0;
        for (const double x : eye.x) most = std::max(most, x);
        check(eye.scale == "eye time" && most <= 2 + 1e-12 && eye.x.size() > j.x.size(), "the eye is folded on two unit intervals");
        g_waves["rise"] = uneven(10.0, 3000, [&](double t) { return std::sin(tau * (t + 0.01 * std::sin(tau * t / 5))); });
        near("peakToPeak(jitter(VT(rise), 1))", 0.02 * std::sin(tau / 5.0), 1e-4);
        g_waves["ref"] = uneven(10.0, 3000, [&](double t) { return std::sin(tau * t); }, "time", 5);
        near("peakToPeak(jitter(VT(rise), VT(ref)))", val("peakToPeak(jitter(VT(rise), 1))"), 1e-3);
        refuses("jitter(VT(line), 1)", "fewer than two");
        refuses("eyeWidth(VT(nrz), 100)", "two periods");
    }

    // ── the table ──
    {
        std::map<std::string, int> names;
        bool all = true;
        for (const sim::Function& f : sim::functions()) all = all && ++names[f.name] == 1 && f.min <= f.max && std::string(f.sentence).size() > 10 && *f.group && *f.args;
        check(all && names.size() > 90, "each of the " + std::to_string(names.size()) + " functions once, with its arguments, group and sentence");
        check(eval("VT(line)").unit == "V" && eval("dB20(VT(sine) + 5)").unit == "dB" && eval("2 * VT(line)").unit == "V" && eval("phase(VT(line))").unit == "deg" &&
                  eval("VT(line) + VT(line)").unit == "V",
              "results carry their unit");
    }

    std::printf("%s (%d failure%s)\n", g_fail ? "FAILED" : "OK", g_fail, g_fail == 1 ? "" : "s");
    return g_fail ? 1 : 0;
}
