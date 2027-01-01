#include "sim/calc.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <map>
#include <regex>
#include <set>
#include <stdexcept>

namespace sim {

namespace {

using cplx = std::complex<double>;
using Notes = std::vector<std::string>*;  // where a step's explanation goes (null: nowhere)
[[noreturn]] void fail(const std::string& what) { throw std::runtime_error("calculator: " + what); }
void note(Notes n, const std::string& text) { if (n) n->push_back(text); }

std::string num(cplx v) {
    if (v.imag() == 0) return si(v.real());
    return si(v.real()) + (v.imag() < 0 ? " - j" : " + j") + si(std::abs(v.imag()));
}
std::string pt(double x, double y) { return "(" + si(x) + ", " + si(y) + ")"; }

struct Val {  // an argument: a number or waveform, or a string ("rising")
    Wave w;
    std::string s;
    bool isString = false;
};

Wave number(cplx v) { return {{}, {v}}; }
Wave map(const Wave& w, const std::function<cplx(cplx)>& f) {
    Wave o{w.x, {}, w.scale};
    for (const cplx v : w.y) o.y.push_back(f(v));
    return o;
}

const Wave& wave(const Val& v, const std::string& fn) {
    if (v.isString) fail(fn + ": a string where a value belongs");
    return v.w;
}
const Wave& waveform(const Val& v, const std::string& fn) {
    const Wave& w = wave(v, fn);
    if (w.scalar() || w.x.size() < 2) fail(fn + ": needs a waveform (VT(out), VF(out), ...), not a number");
    return w;
}
std::vector<double> realY(const Wave& w, const std::string& fn) {
    std::vector<double> y;
    for (const cplx v : w.y) {
        if (v.imag() != 0) fail(fn + ": the waveform is complex; take mag, dB20, phase, real or imag first");
        y.push_back(v.real());
    }
    return y;
}
double real(const Val& v, const std::string& fn) {
    const Wave& w = wave(v, fn);
    if (!w.scalar()) fail(fn + ": needs a number, not a waveform");
    if (w.y[0].imag() != 0) fail(fn + ": needs a real number");
    return w.y[0].real();
}

// y at x, linear between the points around it (the scale may run either way, a dc sweep down); `how` says which
cplx at(const Wave& w, double x, const std::string& fn, std::string* how = nullptr) {
    for (size_t k = 1; k < w.x.size(); ++k) {
        const double a = w.x[k - 1], b = w.x[k];
        if ((x - a) * (x - b) > 0) continue;
        const double t = a == b ? 0 : (x - a) / (b - a);
        if (how) *how = t == 0 ? "the point at " + si(a) : t == 1 ? "the point at " + si(b)
                      : "linear between " + si(a) + " (" + num(w.y[k - 1]) + ") and " + si(b) + " (" + num(w.y[k]) + ")";
        return w.y[k - 1] + t * (w.y[k] - w.y[k - 1]);
    }
    fail(fn + ": " + std::to_string(x) + " is outside the waveform (" + std::to_string(w.x.front()) + " .. " + std::to_string(w.x.back()) + ")");
}

// where y crosses level (edge +1 rising, -1 falling, 0 either): x, interpolated between points k-1 and k
struct Cross { double x; size_t k; };
std::vector<Cross> crossings(const std::vector<double>& x, const std::vector<double>& y, double level, int edge) {
    std::vector<Cross> out;
    for (size_t k = 1; k < y.size(); ++k) {
        const double a = y[k - 1] - level, b = y[k] - level;
        const bool rising = a < 0 && b >= 0, falling = a > 0 && b <= 0;
        if ((rising && edge >= 0) || (falling && edge <= 0)) out.push_back({x[k - 1] + (x[k] - x[k - 1]) * a / (a - b), k});
    }
    return out;
}
std::string crossed(const Wave& w, const std::vector<double>& y, double level, const Cross& c) {
    return "crosses " + si(level) + " between " + pt(w.x[c.k - 1], y[c.k - 1]) + " and " + pt(w.x[c.k], y[c.k]) +
           ", linearly at " + si(c.x);
}
double firstCross(const Wave& w, double level, int edge, const std::string& fn, Notes n = nullptr, const std::string& what = "",
                  double after = -HUGE_VAL) {
    const std::vector<double> y = realY(w, fn);
    for (const Cross& c : crossings(w.x, y, level, edge))
        if (c.x >= after) {
            note(n, "  " + what + (what.empty() ? "" : ": ") + crossed(w, y, level, c));
            return c.x;
        }
    fail(fn + ": the waveform never crosses " + si(level) + (edge > 0 ? " rising" : edge < 0 ? " falling" : ""));
}

double integral(const std::vector<double>& x, const std::vector<double>& y) {
    double s = 0;
    for (size_t k = 1; k < x.size(); ++k) s += (x[k] - x[k - 1]) * (y[k] + y[k - 1]) / 2;
    return s;
}

std::vector<double> db20(const Wave& w, const std::string& fn) {
    std::vector<double> m;
    for (const cplx v : w.y) {
        if (std::abs(v) == 0) fail(fn + ": the magnitude reaches 0 (dB of 0)");
        m.push_back(20 * std::log10(std::abs(v)));
    }
    return m;
}
std::vector<double> unwrappedPhase(const Wave& w) {  // degrees, without the ±360 jumps
    std::vector<double> p;
    for (const cplx v : w.y) {
        double d = std::arg(v) * 180 / M_PI;
        if (!p.empty()) d += 360 * std::round((p.back() - d) / 360);
        p.push_back(d);
    }
    return p;
}

// a transition's initial and final values, and the time between two percentages of it
struct Transition { double initial, final; };
Transition transition(const Wave& w, const std::string& fn) {
    const std::vector<double> y = realY(w, fn);
    if (y.front() == y.back()) fail(fn + ": the waveform ends where it starts: no transition");
    return {y.front(), y.back()};
}
double between(const Wave& w, double lo, double hi, int need, const std::string& fn, Notes n) {
    const Transition t = transition(w, fn);
    const int dir = t.final > t.initial ? 1 : -1;
    if (need && dir != need) fail(fn + ": the waveform " + (dir > 0 ? "rises" : "falls"));
    note(n, "  initial " + si(t.initial) + " (the first point), final " + si(t.final) + " (the last): it " + (dir > 0 ? "rises" : "falls") +
                " by " + si(std::abs(t.final - t.initial)));
    const double a = firstCross(w, t.initial + lo / 100 * (t.final - t.initial), dir, fn, n, si(lo) + "% of the transition");
    const double b = firstCross(w, t.initial + hi / 100 * (t.final - t.initial), dir, fn, n, si(hi) + "% of the transition", a);
    note(n, "  " + si(b) + " - " + si(a) + " = " + si(b - a));
    return b - a;
}

// what a value is, for a step: a number, or a waveform's extent
std::string describe(const Wave& w) {
    if (w.scalar()) return num(w.y[0]);
    bool complex = false;
    for (const cplx v : w.y) complex = complex || v.imag() != 0;
    return "a waveform of " + std::to_string(w.x.size()) + " points over " + (w.scale.empty() ? "x" : w.scale) + " " + si(w.x.front()) + " .. " +
           si(w.x.back()) + (complex ? " (complex)" : "");
}

}  // namespace

const std::vector<Function>& functions() {
    static const std::vector<Function> all = {
        // ── what a run holds: the argument is a name, taken as written
        {"VT", "Results", "net", 1, 1, "V", "A node's voltage over the transient analysis."},
        {"VF", "Results", "net", 1, 1, "V", "A node's voltage over frequency (AC), complex."},
        {"VDC", "Results", "net", 1, 1, "V", "A node's voltage over the DC sweep."},
        {"VOP", "Results", "net", 1, 1, "V", "A node's voltage at the operating point."},
        {"IT", "Results", "source", 1, 1, "A", "A source's current over the transient analysis."},
        {"IF", "Results", "source", 1, 1, "A", "A source's current over frequency (AC), complex."},
        {"IDC", "Results", "source", 1, 1, "A", "A source's current over the DC sweep."},
        {"IOP", "Results", "source", 1, 1, "A", "A source's current at the operating point."},
        {"VN", "Results", "out or in", 1, 1, "V/sqrtHz", "The noise density, output or input referred."},
        {"VNTOT", "Results", "out or in", 1, 1, "V", "The total noise, output or input referred."},
        {"STB", "Results", "loopgain", 1, 1, "", "The loop gain of the stability analysis, complex."},
        {"SP", "Results", "i, j", 1, 1, "", "The S parameter seen at port i with port j driven."},
        {"YP", "Results", "i, j", 1, 1, "S", "The Y parameter seen at port i with port j driven."},
        {"ZP", "Results", "i, j", 1, 1, "ohm", "The Z parameter seen at port i with port j driven."},
        {"SPN", "Results", "nf, nfmin, rn or sopt", 1, 1, "", "A noise figure or noise parameter of the S parameter analysis."},
        {"PZ", "Results", "pole or zero, which", 1, 1, "Hz", "A pole or zero of the pole-zero analysis, complex, 1 the nearest to 0; with no number, all of them."},
        {"VPSS", "Results", "net", 1, 1, "V", "A node's voltage over one steady period (PSS)."},
        {"IPSS", "Results", "source", 1, 1, "A", "A source's current over one steady period (PSS)."},
        {"VH", "Results", "net", 1, 1, "V", "The harmonics of a node's voltage (PSS), peak phasors."},
        {"IH", "Results", "source", 1, 1, "A", "The harmonics of a source's current (PSS), peak phasors."},
        {"VPAC", "Results", "net, sideband", 1, 1, "V", "A node's periodic AC response at one sideband."},
        {"IPAC", "Results", "source, sideband", 1, 1, "A", "A source's periodic AC response at one sideband."},
        {"VPN", "Results", "out", 1, 1, "V/sqrtHz", "The periodic noise density at the output."},
        {"VHB", "Results", "net", 1, 1, "V", "A node's harmonic-balance spectrum, peak phasors."},
        {"IHB", "Results", "source", 1, 1, "A", "A source's harmonic-balance spectrum, peak phasors."},
        {"VHBT", "Results", "net", 1, 1, "V", "A node's harmonic-balance solution over one period."},
        {"IHBT", "Results", "source", 1, 1, "A", "A source's harmonic-balance solution over one period."},
        // ── mathematics, point by point (the time steps do not matter)
        {"mag", "Mathematics", "w", 1, 1, "=", "The magnitude of each value."},
        {"abs", "Mathematics", "w", 1, 1, "=", "The absolute value of each value."},
        {"real", "Mathematics", "w", 1, 1, "=", "The real part of each value."},
        {"imag", "Mathematics", "w", 1, 1, "=", "The imaginary part of each value."},
        {"conj", "Mathematics", "w", 1, 1, "=", "The complex conjugate of each value."},
        {"phase", "Mathematics", "w", 1, 1, "deg", "The angle of each value in degrees, -180 to 180."},
        {"dB20", "Mathematics", "w", 1, 1, "dB", "20 log10 of the magnitude, for voltages and currents."},
        {"dB10", "Mathematics", "w", 1, 1, "dB", "10 log10 of the magnitude, for powers."},
        {"sqrt", "Mathematics", "w", 1, 1, "", "The square root."},
        {"exp", "Mathematics", "w", 1, 1, "", "e to the power of each value."},
        {"ln", "Mathematics", "w", 1, 1, "", "The natural logarithm; of zero or a negative value it is refused."},
        {"log10", "Mathematics", "w", 1, 1, "", "The base 10 logarithm; of zero or a negative value it is refused."},
        {"sin", "Mathematics", "w", 1, 1, "", "The sine of an angle in radians."},
        {"cos", "Mathematics", "w", 1, 1, "", "The cosine of an angle in radians."},
        {"tan", "Mathematics", "w", 1, 1, "", "The tangent of an angle in radians."},
        {"asin", "Mathematics", "w", 1, 1, "", "The arc sine in radians, of values from -1 to 1."},
        {"acos", "Mathematics", "w", 1, 1, "", "The arc cosine in radians, of values from -1 to 1."},
        {"atan", "Mathematics", "w", 1, 1, "", "The arc tangent in radians."},
        {"sinh", "Mathematics", "w", 1, 1, "", "The hyperbolic sine."},
        {"cosh", "Mathematics", "w", 1, 1, "", "The hyperbolic cosine."},
        {"tanh", "Mathematics", "w", 1, 1, "", "The hyperbolic tangent."},
        {"floor", "Mathematics", "w", 1, 1, "=", "Rounded down to a whole number."},
        {"ceil", "Mathematics", "w", 1, 1, "=", "Rounded up to a whole number."},
        {"round", "Mathematics", "w", 1, 1, "=", "Rounded to the nearest whole number."},
        {"sign", "Mathematics", "w", 1, 1, "", "-1, 0 or 1 by the sign of each value."},
        {"min", "Mathematics", "a, b", 2, 2, "=", "The lesser of two values, point by point."},
        {"max", "Mathematics", "a, b", 2, 2, "=", "The greater of two values, point by point."},
        // ── calculus and shaping
        {"integ", "Calculus", "w [, from, to]", 1, 3, "", "The running integral, by the trapezoid on the run's own points, whatever their steps."},
        {"deriv", "Calculus", "w", 1, 1, "", "The derivative, from the parabola through each point and its two neighbours, so uneven steps are exact to second order."},
        {"runavg", "Calculus", "w [, width]", 1, 2, "=", "The running average since the start, or over the last width: a trapezoid integral divided by the span, not by the number of points."},
        {"value", "Calculus", "w, x", 2, 2, "=", "The value at x, linear between the run's two points around it."},
        {"clip", "Calculus", "w, from, to", 3, 3, "=", "A piece cut out, its ends interpolated."},
        {"xvals", "Calculus", "w", 1, 1, "", "The waveform's own scale as values: the time at each of its points."},
        {"unwrap", "Calculus", "w", 1, 1, "deg", "The phase in degrees without the 360 jumps, of a complex waveform or of phase(w)."},
        {"groupDelay", "Calculus", "w", 1, 1, "s", "Minus the derivative of the unwrapped phase over frequency, in seconds."},
        {"err", "Calculus", "a, b", 2, 2, "=", "a minus b where both are known, b interpolated at a's points, so their steps may differ."},
        // ── spectra: the run is resampled evenly (linear between its points) to a power of two of points, the last instant left out
        {"fft", "Spectrum", "w [, points, window]", 1, 3, "=", "The one-sided spectrum as peak phasors, the run resampled evenly first; a power of two of points, window \"rectangular\" unless named."},
        {"ifft", "Spectrum", "spectrum", 1, 1, "=", "The waveform of a one-sided spectrum from fft, over one record from time 0."},
        {"psd", "Spectrum", "w [, points, window]", 1, 3, "", "The one-sided power density (unit squared per Hz) of the evenly resampled run; its values times the bin width add up to the mean square."},
        {"window", "Spectrum", "w, window", 2, 2, "=", "The waveform times a window over its span: \"rectangular\", \"hann\", \"hamming\", \"blackman\", \"blackmanharris\" or \"flattop\"."},
        // ── timing
        {"cross", "Time", "w, level [, n, edge]", 2, 4, "", "Where the waveform crosses a level the nth time, edge \"rising\", \"falling\" or \"either\"."},
        {"delay", "Time", "w1, level1, w2, level2", 4, 4, "s", "The time between one waveform's first crossing of a level and another's."},
        {"riseTime", "Time", "w [, low%, high%]", 1, 3, "s", "The time between two percentages of a rising transition."},
        {"fallTime", "Time", "w [, low%, high%]", 1, 3, "s", "The time between two percentages of a falling transition."},
        {"slewRate", "Time", "w [, low%, high%]", 1, 3, "", "The rate of a transition between two percentages of it."},
        {"overshoot", "Time", "w", 1, 1, "%", "How far the waveform passes its final value, in percent of the transition."},
        {"settlingTime", "Time", "w [, percent]", 1, 2, "s", "The time until the waveform stays within a band of its final value."},
        {"period", "Time", "w [, level]", 1, 2, "s", "The time between rising crossings of the level (the middle of the swing), against time."},
        {"frequency", "Time", "w [, level]", 1, 2, "Hz", "One over each period, against time."},
        {"dutyCycle", "Time", "w [, level]", 1, 2, "%", "The share of each period spent above the level, against time."},
        {"jitter", "Time", "w, reference [, level]", 2, 3, "s", "Each rising edge's time error against an ideal period (a number) or a reference waveform's edges, the mean offset taken out."},
        {"eye", "Time", "w, period [, level]", 2, 3, "=", "The eye diagram: two unit intervals, the run folded on them, the edges at a half and one and a half."},
        {"eyeHeight", "Time", "w, period [, level]", 2, 3, "=", "The eye's opening at its middle: the lowest high sample less the highest low one."},
        {"eyeWidth", "Time", "w, period [, level]", 2, 3, "s", "The period less the peak to peak spread of the edges."},
        // ── statistics
        {"ymax", "Statistics", "w", 1, 1, "=", "The largest of the run's points."},
        {"ymin", "Statistics", "w", 1, 1, "=", "The smallest of the run's points."},
        {"xmax", "Statistics", "w", 1, 1, "", "Where the waveform is largest."},
        {"xmin", "Statistics", "w", 1, 1, "", "Where the waveform is smallest."},
        {"peak", "Statistics", "w", 1, 1, "=", "The largest magnitude."},
        {"peakToPeak", "Statistics", "w", 1, 1, "=", "The largest value less the smallest."},
        {"average", "Statistics", "w", 1, 1, "=", "The time average: the trapezoid integral over the span, so uneven steps count by their length."},
        {"mean", "Statistics", "w", 1, 1, "=", "The same as average."},
        {"rms", "Statistics", "w", 1, 1, "=", "The root of the time average of the square."},
        {"stddev", "Statistics", "w", 1, 1, "=", "The standard deviation over time, weighted by each step's length."},
        {"histogram", "Statistics", "w [, bins]", 1, 2, "%", "The percent of the time the waveform spends in each of equal bins of its range, exact for straight lines between points."},
        // ── converters
        {"a2d", "Converters", "w, low, high, bits", 4, 4, "", "The code of an ideal converter of that many bits from low to high, point by point."},
        {"d2a", "Converters", "code, low, high, bits", 4, 4, "V", "The level in the middle of each code's step."},
        {"dnl", "Converters", "code", 1, 1, "LSB", "Each code's width against the mean width, less one, from a slow rising ramp; an edge lies midway between the points where the code changes."},
        {"inl", "Converters", "code", 1, 1, "LSB", "Each code transition's distance from the straight line through the first and last."},
        // ── signal quality: one tone, the run resampled evenly; window "blackmanharris" unless named
        {"snr", "Signal quality", "w [, window, harmonics, points]", 1, 4, "dB", "Signal over noise, harmonics 2 to 10 left out."},
        {"sndr", "Signal quality", "w [, window, harmonics, points]", 1, 4, "dB", "Signal over noise and distortion."},
        {"sfdr", "Signal quality", "w [, window, harmonics, points]", 1, 4, "dB", "Signal over the largest other tone."},
        {"enob", "Signal quality", "w [, window, harmonics, points]", 1, 4, "bit", "Effective bits: (SNDR - 1.76) / 6.02."},
        // ── AC and periodic measurements
        {"bandwidth", "AC and periodic", "w [, dB]", 1, 2, "Hz", "The frequency where the gain has fallen 3 dB (or dB) from the first point."},
        {"ugf", "AC and periodic", "w", 1, 1, "Hz", "The unity gain frequency."},
        {"phaseMargin", "AC and periodic", "w", 1, 1, "deg", "180 degrees plus the phase at unity gain."},
        {"gainMargin", "AC and periodic", "w", 1, 1, "dB", "Minus the gain where the phase reaches -180 degrees."},
        {"harmonic", "AC and periodic", "harmonics, k", 2, 2, "=", "The kth harmonic's phasor."},
        {"thd", "AC and periodic", "harmonics", 1, 1, "%", "Harmonics 2 and up against the first, in percent."},
        {"fundamental", "AC and periodic", "harmonics", 1, 1, "Hz", "The first harmonic's frequency."},
    };
    return all;
}

namespace {

const Function* function(const std::string& name) {
    for (const Function& f : functions())
        if (name == f.name) return &f;
    return nullptr;
}

// ---- Sampled signals. A run's steps are uneven: these read it as straight lines between its points.

// x and y with x rising and each x once (a simulator may give a breakpoint twice: the later value stands)
struct Series { std::vector<double> x, y; };
Series series(const Wave& w, const std::string& fn) {
    const std::vector<double> y = realY(w, fn);
    Series s;
    for (size_t k = 0; k < w.x.size(); ++k) {
        if (!s.x.empty() && w.x[k] < s.x.back()) fail(fn + ": the waveform's x must rise (a time, a frequency, a rising sweep)");
        if (!s.x.empty() && w.x[k] == s.x.back()) { s.y.back() = y[k]; continue; }
        s.x.push_back(w.x[k]), s.y.push_back(y[k]);
    }
    if (s.x.size() < 2) fail(fn + ": needs at least two points");
    return s;
}
double lerp(const std::vector<double>& x, const std::vector<double>& y, double at) {
    size_t k = (size_t)(std::lower_bound(x.begin(), x.end(), at) - x.begin());
    if (k == 0) return y.front();
    if (k >= x.size()) return y.back();
    return y[k - 1] + (y[k] - y[k - 1]) * (at - x[k - 1]) / (x[k] - x[k - 1]);
}
std::vector<double> running(const Series& s) {  // the trapezoid integral up to each point
    std::vector<double> out{0};
    for (size_t k = 1; k < s.x.size(); ++k) out.push_back(out.back() + (s.x[k] - s.x[k - 1]) * (s.y[k] + s.y[k - 1]) / 2);
    return out;
}
Wave made(const std::vector<double>& x, const std::vector<double>& y, const std::string& scale) {
    Wave o{x, {}, scale, {}};
    for (const double v : y) o.y.push_back(v);
    return o;
}

constexpr size_t kMostPoints = size_t(1) << 20;
// n samples over [first, last), the last instant left out so a whole number of periods stays whole
std::vector<double> evenly(const Series& s, size_t n) {
    std::vector<double> out(n);
    const double dx = (s.x.back() - s.x.front()) / (double)n;
    for (size_t k = 0; k < n; ++k) out[k] = lerp(s.x, s.y, s.x.front() + dx * (double)k);
    return out;
}
size_t pointsFor(const Series& s, double asked, const std::string& fn) {
    if (asked != 0) {
        if (asked != std::floor(asked) || asked < 8 || asked > (double)kMostPoints || (size_t(asked) & (size_t(asked) - 1)))
            fail(fn + ": the number of points is a power of two from 8 to " + std::to_string(kMostPoints));
        return (size_t)asked;
    }
    if (s.x.size() < 8) fail(fn + ": " + std::to_string(s.x.size()) + " points are too few for a spectrum (8 at least, two periods of the signal)");
    size_t n = 8;
    while (n < s.x.size() - 1 && n < kMostPoints) n *= 2;
    return n;
}
void transform(std::vector<cplx>& a, bool inverse) {  // radix 2; a's size a power of two; the inverse not divided by n
    const size_t n = a.size();
    for (size_t i = 1, j = 0; i < n; ++i) {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j |= bit;
        if (i < j) std::swap(a[i], a[j]);
    }
    for (size_t len = 2; len <= n; len *= 2) {
        const double step = (inverse ? 2 : -2) * M_PI / (double)len;
        for (size_t j = 0; j < len / 2; ++j) {
            const cplx w = std::polar(1.0, step * (double)j);  // each from its angle: no error that grows along the table
            for (size_t i = 0; i < n; i += len) {
                const cplx u = a[i + j], v = a[i + j + len / 2] * w;
                a[i + j] = u + v, a[i + j + len / 2] = u - v;
            }
        }
    }
}
struct Window { const char* name; std::vector<double> c; int lobe; };  // cosine-sum terms; lobe: bins a tone leaks over each side
const Window& windowNamed(const std::string& name, const std::string& fn) {
    static const std::vector<Window> all = {{"rectangular", {1}, 0}, {"hann", {0.5, 0.5}, 3}, {"hamming", {0.54, 0.46}, 3}, {"blackman", {0.42, 0.5, 0.08}, 4},
                                            {"blackmanharris", {0.35875, 0.48829, 0.14128, 0.01168}, 5},
                                            {"flattop", {0.21557895, 0.41663158, 0.277263158, 0.083578947, 0.006947368}, 6}};
    for (const Window& w : all)
        if (name == w.name) return w;
    fail(fn + ": no window \"" + name + "\" (rectangular, hann, hamming, blackman, blackmanharris, flattop)");
}
double windowAt(const Window& w, double phase) {  // phase 0 .. 1 over the record
    double v = 0;
    for (size_t k = 0; k < w.c.size(); ++k) v += (k % 2 ? -1 : 1) * w.c[k] * std::cos(2 * M_PI * (double)k * phase);
    return v;
}

struct Quality { double snr, sndr, sfdr; };
Quality quality(const Wave& w, const Window& win, int harmonics, double points, const std::string& fn, Notes note_) {
    const Series s = series(w, fn);
    const size_t n = pointsFor(s, points, fn);
    std::vector<double> y = evenly(s, n);
    double mean = 0;
    for (const double v : y) mean += v / (double)n;
    std::vector<cplx> a(n);
    for (size_t k = 0; k < n; ++k) a[k] = (y[k] - mean) * windowAt(win, (double)k / (double)n);
    transform(a, false);
    const size_t half = n / 2;
    std::vector<double> p(half + 1);
    for (size_t k = 0; k <= half; ++k) p[k] = std::norm(a[k]) * (k == 0 || k == half ? 1 : 2);
    const size_t L = (size_t)win.lobe;
    const size_t top = (size_t)(std::max_element(p.begin() + 1, p.end()) - p.begin());
    const size_t least = std::max<size_t>(2, L + 1);
    if (p[top] == 0) fail(fn + ": there is no signal (the waveform is constant)");
    if (top < least) fail(fn + ": the record holds fewer than " + std::to_string(least) + " periods of the signal (with the " + win.name + " window): run longer");
    if (top + L >= half) fail(fn + ": the signal is at the Nyquist frequency: more points");
    std::vector<int> what(half + 1, 0);  // 0 noise, 1 DC, 2 the signal, 3 a harmonic
    for (size_t k = 0; k <= std::min(L, half); ++k) what[k] = 1;
    double signal = 0, at = 0, weight = 0;
    for (size_t k = top - std::max<size_t>(L, 1); k <= top + std::max<size_t>(L, 1) && k <= half; ++k) at += (double)k * p[k], weight += p[k];
    const double f0 = at / weight;  // the tone, between bins
    for (size_t k = top - L; k <= top + L; ++k) signal += p[k], what[k] = 2;
    double distortion = 0;
    for (int h = 2; h <= harmonics; ++h) {
        double f = std::fmod((double)h * f0, (double)n);
        if (f > (double)half) f = (double)n - f;  // aliased back
        const size_t c = (size_t)std::llround(f);
        if (c > half) continue;
        for (size_t k = c > L ? c - L : 0; k <= std::min(c + L, half); ++k)
            if (what[k] == 0) distortion += p[k], what[k] = 3;
    }
    double noise = 0, spur = 0;
    size_t noiseBins = 0, harmonicBins = 0, spurAt = 0;
    for (size_t k = 0; k <= half; ++k) {
        if (what[k] == 0) noise += p[k], ++noiseBins;
        if (what[k] == 3) ++harmonicBins;
        if ((what[k] == 0 || what[k] == 3) && (spurAt == 0 || p[k] > p[spurAt])) spurAt = k;
    }
    if (noiseBins == 0 || spurAt == 0) fail(fn + ": no bins left for the noise: more points");
    for (size_t k = spurAt > L ? spurAt - L : 0; k <= std::min(spurAt + L, half); ++k)
        if (what[k] == 0 || what[k] == 3) spur += p[k];
    noise *= (double)(noiseBins + harmonicBins) / (double)noiseBins;  // the noise the harmonics' bins hide
    if (!(noise > 0) || !(spur > 0)) fail(fn + ": there is no noise or spur at all to compare with");
    const Quality q{10 * std::log10(signal / noise), 10 * std::log10(signal / (noise + distortion)), 10 * std::log10(signal / spur)};
    note(note_, "  " + std::to_string(n) + " points evenly over " + si(s.x.front()) + " .. " + si(s.x.back()) + ", " + win.name + " window: the tone in bin " + si(f0) + " (" +
                    si(f0 / (s.x.back() - s.x.front())) + " Hz); SNR " + si(q.snr) + " dB, SNDR " + si(q.sndr) + " dB, SFDR " + si(q.sfdr) + " dB");
    return q;
}

double middle(const std::vector<double>& y) { return (*std::min_element(y.begin(), y.end()) + *std::max_element(y.begin(), y.end())) / 2; }

// an eye's edges: where they fall in the unit interval (their circular mean) and how far they stray from it
struct Edges { double phase, spread; };
Edges edges(const Series& s, double T, double level, const std::string& fn) {
    if (!(T > 0)) fail(fn + ": the period must be above 0");
    if (s.x.back() - s.x.front() < 2 * T) fail(fn + ": the record holds fewer than two periods");
    const auto c = crossings(s.x, s.y, level, 0);
    if (c.size() < 2) fail(fn + ": the waveform crosses " + si(level) + " fewer than twice");
    cplx sum = 0;
    for (const Cross& e : c) sum += std::polar(1.0, 2 * M_PI * e.x / T);
    const double phase = std::arg(sum) / (2 * M_PI) * T;
    double lo = 0, hi = 0;
    for (const Cross& e : c) {
        const double d = std::remainder(e.x - phase, T);
        lo = std::min(lo, d), hi = std::max(hi, d);
    }
    return {phase, hi - lo};
}

class Parser {
public:
    Parser(const std::string& text, const Lookup& lookup, Notes notes) : s_(text), lookup_(lookup), n_(notes) {}
    Wave parse() {
        Val v = expr();
        skip();
        if (i_ != s_.size()) fail("unexpected '" + s_.substr(i_) + "'");
        if (v.isString) fail("the expression is a string, not a value");
        return v.w;
    }

private:
    const std::string& s_;
    const Lookup& lookup_;
    Notes n_;
    size_t i_ = 0;

    void skip() { while (i_ < s_.size() && std::isspace((unsigned char)s_[i_])) ++i_; }
    bool eat(char c) {
        skip();
        if (i_ < s_.size() && s_[i_] == c) { ++i_; return true; }
        return false;
    }
    void expect(char c) {
        if (!eat(c)) fail(std::string("expected '") + c + "' at " + (i_ < s_.size() ? "'" + s_.substr(i_) + "'" : "the end"));
    }

    static Wave combine(const Wave& a, const Wave& b, char op) {
        auto f = [op](cplx p, cplx q) {
            switch (op) {
                case '+': return p + q;
                case '-': return p - q;
                case '*': return p * q;
                case '/':
                    if (q == cplx(0)) fail("division by 0");
                    return p / q;
                default: return std::pow(p, q);
            }
        };
        if (!a.scalar() && !b.scalar() && a.x != b.x) fail("the waveforms have different scales (different analyses?)");
        Wave o{a.scalar() ? b.x : a.x, {}, a.scalar() ? b.scale : a.scale};
        const size_t n = std::max(a.y.size(), b.y.size());
        for (size_t k = 0; k < n; ++k) o.y.push_back(f(a.y[a.scalar() ? 0 : k], b.y[b.scalar() ? 0 : k]));
        if (op == '+' || op == '-') o.unit = a.unit == b.unit || b.unit.empty() ? a.unit : a.unit.empty() ? b.unit : "";
        else if (op != '^' && b.scalar() && b.unit.empty()) o.unit = a.unit;
        else if (op == '*' && a.scalar() && a.unit.empty()) o.unit = b.unit;
        return o;
    }
    Val arith(const Val& a, const Val& b, char op, bool negate = false) {
        const Wave& x = wave(a, std::string(1, op));
        const Wave& y = wave(b, std::string(1, op));
        Wave r = combine(x, y, op);
        if (negate) note(n_, "-(" + describe(y) + ") = " + describe(r));
        else if (r.scalar()) note(n_, num(x.y[0]) + " " + op + " " + num(y.y[0]) + " = " + num(r.y[0]));
        else note(n_, (x.scalar() ? num(x.y[0]) : "the waveform") + std::string(" ") + op + " " + (y.scalar() ? num(y.y[0]) : "the waveform") +
                          ", point by point: " + describe(r));
        return {r, "", false};
    }

    Val expr() {
        Val v = term();
        for (;;) {
            if (eat('+')) v = arith(v, term(), '+');
            else if (eat('-')) v = arith(v, term(), '-');
            else return v;
        }
    }
    Val term() {
        Val v = unary();
        for (;;) {
            if (eat('*')) v = arith(v, unary(), '*');
            else if (eat('/')) v = arith(v, unary(), '/');
            else return v;
        }
    }
    Val unary() {
        if (eat('-')) return arith({number(0), "", false}, unary(), '-', true);
        Val v = primary();
        if (eat('^')) v = arith(v, unary(), '^');
        return v;
    }
    Val primary() {
        skip();
        if (i_ >= s_.size()) fail("the expression ends early");
        const char c = s_[i_];
        if (eat('(')) {
            Val v = expr();
            expect(')');
            return v;
        }
        if (c == '"') {
            const size_t e = s_.find('"', i_ + 1);
            if (e == std::string::npos) fail("an unterminated string");
            Val v{{}, s_.substr(i_ + 1, e - i_ - 1), true};
            i_ = e + 1;
            return v;
        }
        if (std::isdigit((unsigned char)c) || c == '.') {
            const size_t start = i_;
            while (i_ < s_.size() && (std::isdigit((unsigned char)s_[i_]) || s_[i_] == '.')) ++i_;
            if (i_ < s_.size() && (s_[i_] == 'e' || s_[i_] == 'E') && i_ + 1 < s_.size() &&
                (std::isdigit((unsigned char)s_[i_ + 1]) || ((s_[i_ + 1] == '-' || s_[i_ + 1] == '+') && i_ + 2 < s_.size() && std::isdigit((unsigned char)s_[i_ + 2])))) {
                i_ += 2;
                while (i_ < s_.size() && std::isdigit((unsigned char)s_[i_])) ++i_;
            }
            while (i_ < s_.size() && std::isalpha((unsigned char)s_[i_])) ++i_;
            return {number(siNumber(s_.substr(start, i_ - start))), "", false};
        }
        if (!std::isalpha((unsigned char)c) && c != '_') fail("unexpected '" + s_.substr(i_) + "'");
        const size_t start = i_;
        while (i_ < s_.size() && (std::isalnum((unsigned char)s_[i_]) || s_[i_] == '_')) ++i_;
        const std::string name = s_.substr(start, i_ - start);
        expect('(');
        const Function* f = function(name);
        if (!f) fail("no function " + name + "()");
        if (std::string(f->group) == "Results") {  // its argument is a name, taken as written
            const size_t e = s_.find(')', i_);
            if (e == std::string::npos) fail(name + "( has no ')'");
            std::string arg = s_.substr(i_, e - i_);
            i_ = e + 1;
            arg.erase(0, arg.find_first_not_of(" \t\""));
            arg.erase(arg.find_last_not_of(" \t\"") + 1);
            if (arg.empty()) fail(name + "() names nothing");
            Wave w = lookup_(name, arg);
            w.unit = f->unit;
            note(n_, name + "(" + arg + ") = " + describe(w));
            return {std::move(w), "", false};
        }
        std::vector<Val> args;
        std::vector<std::string> texts;  // each argument as written, for its step
        if (!eat(')')) {
            do {
                skip();
                const size_t from = i_;
                args.push_back(expr());
                std::string t = s_.substr(from, i_ - from);
                t.erase(t.find_last_not_of(" \t") + 1);
                texts.push_back(t);
            } while (eat(','));
            expect(')');
        }
        const int count = (int)args.size();
        if (count < f->min || count > f->max)
            fail(name + " takes " + std::to_string(f->min) + (f->max == f->min ? "" : " to " + std::to_string(f->max)) + " argument(s): " + name + "(" + f->args + ")");
        return {call(*f, args, texts), "", false};
    }

    // a function's value, and its step: what it computed from, and how
    Wave call(const Function& f, const std::vector<Val>& a, const std::vector<std::string>& texts) {
        const std::string fn = f.name;
        std::vector<std::string> how;
        Wave r = compute(fn, a, n_ ? &how : nullptr);
        r.unit = std::string(f.unit) == "=" ? a[0].w.unit : f.unit;
        for (const cplx v : r.y)
            if (!std::isfinite(v.real()) || !std::isfinite(v.imag())) fail(fn + ": the result is not a finite number");
        std::string args;
        for (size_t k = 0; k < texts.size(); ++k) args += (k ? ", " : "") + texts[k];
        note(n_, fn + "(" + args + ") = " + describe(r));
        if (n_) {
            if (how.empty()) how.push_back(std::string("  ") + f.sentence);
            n_->insert(n_->end(), how.begin(), how.end());
        }
        return r;
    }

    static Wave compute(const std::string& fn, const std::vector<Val>& a, Notes n) {
        const Notes ndst = n;
        auto opt = [&](size_t k, double dflt) { return k < a.size() ? real(a[k], fn) : dflt; };
        auto pointwise = [&](const std::function<cplx(cplx)>& f) {
            static const std::map<std::string, std::string> what = {
                {"mag", "|y|"}, {"abs", "|y|"}, {"real", "Re y"}, {"imag", "Im y"}, {"phase", "arg y in degrees (−180 .. 180)"},
                {"sqrt", "√y"}, {"dB20", "20·log10|y|"}, {"dB10", "10·log10|y|"}, {"log10", "log10 y"}};
            const Wave& w = wave(a[0], fn);
            if (what.count(fn)) note(n, "  " + what.at(fn) + (w.scalar() ? " of " + num(w.y[0]) : " at each of its " + std::to_string(w.y.size()) + " points"));
            return map(w, f);
        };
        if (fn == "mag" || fn == "abs") return pointwise([](cplx v) { return cplx(std::abs(v)); });
        if (fn == "real") return pointwise([](cplx v) { return cplx(v.real()); });
        if (fn == "imag") return pointwise([](cplx v) { return cplx(v.imag()); });
        if (fn == "phase") return pointwise([](cplx v) { return cplx(std::arg(v) * 180 / M_PI); });
        if (fn == "sqrt") return pointwise([](cplx v) { return std::sqrt(v); });
        if (fn == "dB20" || fn == "dB10" || fn == "log10")
            return pointwise([fn](cplx v) {
                const double m = fn == "log10" ? v.real() : std::abs(v);
                if (m <= 0 || (fn == "log10" && v.imag() != 0)) fail(fn + " of " + (m == 0 ? "0" : "a negative or complex value"));
                return cplx((fn == "dB20" ? 20 : fn == "dB10" ? 10 : 1) * std::log10(m));
            });
        if (fn == "value") {
            std::string how;
            const cplx v = at(waveform(a[0], fn), real(a[1], fn), fn, &how);
            note(n, "  at " + si(real(a[1], fn)) + ": " + how);
            return number(v);
        }
        if (fn == "harmonic") {  // a PSS harmonics waveform's k-th point: the phasor at k fund
            const Wave& w = waveform(a[0], fn);
            const double k = real(a[1], fn);
            if (k != std::floor(k) || k < 0 || k >= (double)w.y.size()) fail("harmonic: k is a whole number 0 .. " + std::to_string(w.y.size() - 1));
            note(n, "  harmonic " + num(k) + " of " + std::to_string(w.y.size() - 1) + ", at " + si(w.x[(size_t)k]) + " " + w.scale);
            return number(w.y[(size_t)k]);
        }
        if (fn == "fundamental") {  // a PSS harmonics waveform's first harmonic frequency (an oscillator's, found)
            const Wave& w = waveform(a[0], fn);
            if (w.x.size() < 2) fail("fundamental needs a harmonics waveform (VH or IH)");
            note(n, "  the frequency of harmonic 1: " + si(w.x[1]) + " " + w.scale);
            return number(w.x[1]);
        }
        if (fn == "thd") {  // percent: the harmonics above the first against the first
            const Wave& w = waveform(a[0], fn);
            if (w.y.size() < 3 || std::abs(w.y[1]) == 0) fail("thd needs harmonics 0 .. 2 at least and a first harmonic");
            double sum = 0;
            for (size_t k = 2; k < w.y.size(); ++k) sum += std::norm(w.y[k]);
            const double t = 100 * std::sqrt(sum) / std::abs(w.y[1]);
            note(n, "  100·√(Σ |V_k|², k = 2 .. " + std::to_string(w.y.size() - 1) + ") / |V_1| = 100·" + si(std::sqrt(sum)) + " / " + si(std::abs(w.y[1])));
            return number(t);
        }
        if (fn == "ymax" || fn == "ymin") {
            const Wave& w = waveform(a[0], fn);
            const auto y = realY(w, fn);
            const auto it = fn == "ymax" ? std::max_element(y.begin(), y.end()) : std::min_element(y.begin(), y.end());
            note(n, std::string("  the ") + (fn == "ymax" ? "largest" : "smallest") + " of its " + std::to_string(y.size()) + " points, at " +
                        si(w.x[(size_t)(it - y.begin())]));
            return number(*it);
        }
        if (fn == "average" || fn == "rms") {
            const Wave& w = waveform(a[0], fn);
            std::vector<double> y = realY(w, fn);
            if (fn == "rms") for (double& v : y) v *= v;
            const double m = integral(w.x, y) / (w.x.back() - w.x.front());
            note(n, "  the trapezoidal integral of " + std::string(fn == "rms" ? "y²" : "y") + " over " + si(w.x.front()) + " .. " + si(w.x.back()) +
                        ", divided by its span " + si(w.x.back() - w.x.front()) + (fn == "rms" ? " = " + si(m) + ", then its square root" : ""));
            return number(fn == "rms" ? std::sqrt(m) : m);
        }
        if (fn == "cross") {
            const Wave& w = waveform(a[0], fn);
            const int k = (int)opt(2, 1);
            const std::string edge = a.size() > 3 ? a[3].s : "either";
            if (a.size() > 3 && (!a[3].isString || (edge != "rising" && edge != "falling" && edge != "either")))
                fail("cross: the edge is \"rising\", \"falling\" or \"either\"");
            const auto y = realY(w, fn);
            const auto c = crossings(w.x, y, real(a[1], fn), edge == "rising" ? 1 : edge == "falling" ? -1 : 0);
            if (k < 1 || (size_t)k > c.size()) fail("cross: no crossing " + std::to_string(k) + " (there are " + std::to_string(c.size()) + ")");
            note(n, "  crossing " + std::to_string(k) + " of " + std::to_string(c.size()) + " (" + edge + "): " + crossed(w, y, real(a[1], fn), c[(size_t)k - 1]));
            return number(c[(size_t)k - 1].x);
        }
        if (fn == "riseTime" || fn == "fallTime") {
            return number(between(waveform(a[0], fn), opt(1, 10), opt(2, 90), fn == "riseTime" ? 1 : -1, fn, n));
        }
        if (fn == "slewRate") {
            const Wave& w = waveform(a[0], fn);
            const double lo = opt(1, 10), hi = opt(2, 90);
            const Transition t = transition(w, fn);
            const double dt = between(w, lo, hi, 0, fn, n), dv = (hi - lo) / 100 * std::abs(t.final - t.initial);
            note(n, "  " + si(hi - lo) + "% of the transition, " + si(dv) + ", over " + si(dt));
            return number(dv / dt);
        }
        if (fn == "overshoot") {
            const Wave& w = waveform(a[0], fn);
            const Transition t = transition(w, fn);
            const auto y = realY(w, fn);
            const double peak = t.final > t.initial ? *std::max_element(y.begin(), y.end()) : *std::min_element(y.begin(), y.end());
            note(n, "  initial " + si(t.initial) + ", final " + si(t.final) + ", peak " + si(peak) + ": (" + si(peak) + " - " + si(t.final) + ") / (" +
                        si(t.final) + " - " + si(t.initial) + ") · 100, at least 0");
            return number(std::max(0.0, (peak - t.final) / (t.final - t.initial) * 100));
        }
        if (fn == "settlingTime") {
            const Wave& w = waveform(a[0], fn);
            const Transition t = transition(w, fn);
            const auto y = realY(w, fn);
            const double band = opt(1, 1) / 100 * std::abs(t.final - t.initial);
            size_t k = y.size();  // the last point outside the band
            while (k-- > 0 && std::abs(y[k] - t.final) <= band) {}
            if (k + 1 >= y.size()) fail("settlingTime: the waveform has not settled by its end");
            const double e0 = std::abs(y[k] - t.final) - band, e1 = std::abs(y[k + 1] - t.final) - band;
            const double x = w.x[k] + (w.x[k + 1] - w.x[k]) * e0 / (e0 - e1);
            note(n, "  final " + si(t.final) + ", band ±" + si(band) + " (" + si(opt(1, 1)) + "% of the " + si(std::abs(t.final - t.initial)) +
                        " transition); it last leaves the band between " + pt(w.x[k], y[k]) + " and " + pt(w.x[k + 1], y[k + 1]) + ", at " + si(x) +
                        "; minus the start " + si(w.x.front()));
            return number(x - w.x.front());
        }
        if (fn == "delay") {
            const double t1 = firstCross(waveform(a[0], fn), real(a[1], fn), 0, fn, n, "the first waveform");
            const double t2 = firstCross(waveform(a[2], fn), real(a[3], fn), 0, fn, n, "the second");
            note(n, "  " + si(t2) + " - " + si(t1));
            return number(t2 - t1);
        }
        if (fn == "bandwidth" || fn == "ugf" || fn == "phaseMargin" || fn == "gainMargin") {
            const Wave& w = waveform(a[0], fn);
            const Wave m{w.x, {}};
            Wave mdb = m;
            for (const double d : db20(w, fn)) mdb.y.push_back(d);
            if (fn == "bandwidth") {
                note(n, "  20·log10|y| at the first point (" + si(w.x[0]) + ") is " + si(mdb.y[0].real()) + " dB; " + si(opt(1, 3)) + " dB below is " +
                            si(mdb.y[0].real() - opt(1, 3)) + " dB");
                return number(firstCross(mdb, mdb.y[0].real() - opt(1, 3), -1, fn, n, "the gain in dB"));
            }
            Wave ph = m;
            for (const double p : unwrappedPhase(w)) ph.y.push_back(p);
            if (fn == "gainMargin") {
                const double target = ph.y[0].real() > -180 ? -180 : 180;
                const double f180 = firstCross(ph, target, 0, fn, n, "the phase (unwrapped, degrees)");
                std::string how;
                const double g = at(mdb, f180, fn, &how).real();
                note(n, "  the gain there: " + si(g) + " dB (" + how + "); the margin is its negative");
                return number(-g);
            }
            const double u = firstCross(mdb, 0, 0, fn, n, "the gain in dB (unity gain)");
            if (fn == "ugf") return number(u);
            std::string how;
            const double p = at(ph, u, fn, &how).real();
            note(n, "  the phase there (unwrapped): " + si(p) + "° (" + how + "); 180 + " + si(p));
            return number(180 + p);
        }
        // ---- the rest of the mathematics
        static const std::map<std::string, cplx (*)(cplx)> analytic = {
            {"exp", [](cplx v) { return std::exp(v); }}, {"sin", [](cplx v) { return std::sin(v); }}, {"cos", [](cplx v) { return std::cos(v); }},
            {"tan", [](cplx v) { return std::tan(v); }}, {"atan", [](cplx v) { return std::atan(v); }}, {"sinh", [](cplx v) { return std::sinh(v); }},
            {"cosh", [](cplx v) { return std::cosh(v); }}, {"tanh", [](cplx v) { return std::tanh(v); }}, {"conj", [](cplx v) { return std::conj(v); }}};
        if (const auto it = analytic.find(fn); it != analytic.end())
            return pointwise([g = it->second](cplx v) {
                const cplx r = g(v);
                return v.imag() == 0 ? cplx(r.real()) : r;
            });
        if (fn == "ln" || fn == "asin" || fn == "acos" || fn == "floor" || fn == "ceil" || fn == "round" || fn == "sign")
            return pointwise([fn](cplx v) {
                if (v.imag() != 0) fail(fn + " of a complex value: take mag, real or imag first");
                const double x = v.real();
                if (fn == "ln" && x <= 0) fail("ln of " + std::string(x == 0 ? "0" : "a negative value"));
                if ((fn == "asin" || fn == "acos") && std::abs(x) > 1) fail(fn + " of " + si(x) + " (it takes -1 to 1)");
                return cplx(fn == "ln" ? std::log(x) : fn == "asin" ? std::asin(x) : fn == "acos" ? std::acos(x) : fn == "floor" ? std::floor(x)
                                  : fn == "ceil" ? std::ceil(x) : fn == "round" ? std::round(x) : (double)((x > 0) - (x < 0)));
            });
        if (fn == "min" || fn == "max") {
            const Wave& p = wave(a[0], fn);
            const Wave& q = wave(a[1], fn);
            if (!p.scalar() && !q.scalar() && p.x != q.x) fail(fn + ": the waveforms have different scales (different analyses?)");
            const std::vector<double> u = realY(p, fn), v = realY(q, fn);
            Wave o{p.scalar() ? q.x : p.x, {}, p.scalar() ? q.scale : p.scale, {}};
            for (size_t k = 0; k < std::max(u.size(), v.size()); ++k) {
                const double m = u[p.scalar() ? 0 : k], r = v[q.scalar() ? 0 : k];
                o.y.push_back(fn == "min" ? std::min(m, r) : std::max(m, r));
            }
            return o;
        }
        auto text = [&](size_t k, const std::string& dflt) {
            if (k >= a.size()) return dflt;
            if (!a[k].isString) fail(fn + ": a name in quotes belongs there");
            return a[k].s;
        };
        // ---- calculus and shaping
        if (fn == "xvals") {
            const Wave& w = waveform(a[0], fn);
            return made(w.x, w.x, w.scale);
        }
        if (fn == "integ") {
            if (a.size() == 2) fail("integ takes a waveform, or a waveform and both ends: integ(w, from, to)");
            const Wave& w = waveform(a[0], fn);
            Series s = series(w, fn);
            if (a.size() == 3) s = series(clip(w, real(a[1], fn), real(a[2], fn), fn), fn);
            return made(s.x, running(s), w.scale);
        }
        if (fn == "deriv") {
            const Wave& w = waveform(a[0], fn);
            const Series s = series(w, fn);
            const size_t n = s.x.size();
            std::vector<double> d(n);
            for (size_t k = 0; k < n; ++k) {
                if (n == 2) { d[k] = (s.y[1] - s.y[0]) / (s.x[1] - s.x[0]); continue; }
                const size_t m = std::clamp<size_t>(k, 1, n - 2);  // the parabola through m-1, m, m+1, at x[k]
                const double x0 = s.x[m - 1], x1 = s.x[m], x2 = s.x[m + 1], x = s.x[k];
                d[k] = s.y[m - 1] * (2 * x - x1 - x2) / ((x0 - x1) * (x0 - x2)) + s.y[m] * (2 * x - x0 - x2) / ((x1 - x0) * (x1 - x2)) +
                       s.y[m + 1] * (2 * x - x0 - x1) / ((x2 - x0) * (x2 - x1));
            }
            return made(s.x, d, w.scale);
        }
        if (fn == "runavg") {
            const Wave& w = waveform(a[0], fn);
            const Series s = series(w, fn);
            const std::vector<double> I = running(s);
            const double width = a.size() > 1 ? real(a[1], fn) : 0;
            if (a.size() > 1 && !(width > 0)) fail("runavg: the width must be above 0");
            std::vector<double> m{s.y[0]};
            for (size_t k = 1; k < s.x.size(); ++k) {
                const double from = width > 0 ? std::max(s.x[0], s.x[k] - width) : s.x[0];
                const size_t j = std::max<size_t>(1, (size_t)(std::upper_bound(s.x.begin(), s.x.end(), from) - s.x.begin()));
                const double upTo = I[j - 1] + (from - s.x[j - 1]) * (s.y[j - 1] + lerp(s.x, s.y, from)) / 2;
                m.push_back((I[k] - upTo) / (s.x[k] - from));
            }
            return made(s.x, m, w.scale);
        }
        if (fn == "clip") return clip(waveform(a[0], fn), real(a[1], fn), real(a[2], fn), fn);
        if (fn == "unwrap" || fn == "groupDelay") {
            const Wave& w = waveform(a[0], fn);
            const bool complex = std::any_of(w.y.begin(), w.y.end(), [](cplx v) { return v.imag() != 0; });
            std::vector<double> p;
            if (complex) p = unwrappedPhase(w);
            else if (fn == "groupDelay" && w.unit != "deg") p = unwrappedPhase(w);  // a gain that is real everywhere: its phase 0 or 180
            else
                for (const double v : realY(w, fn)) p.push_back(p.empty() ? v : v + 360 * std::round((p.back() - v) / 360));
            if (fn == "unwrap") return made(w.x, p, w.scale);
            if (w.scale != "frequency") fail("groupDelay: needs a response over frequency (VF, SP, STB), not over " + w.scale);
            const Series s = series(made(w.x, p, w.scale), fn);
            std::vector<double> d(s.x.size());
            for (size_t k = 0; k < s.x.size(); ++k) {
                const size_t i = k ? k - 1 : 0, j = std::min(k + 1, s.x.size() - 1);
                d[k] = -(s.y[j] - s.y[i]) / (s.x[j] - s.x[i]) / 360;
            }
            return made(s.x, d, w.scale);
        }
        if (fn == "err") {
            const Wave& p = waveform(a[0], fn);
            const Wave& q = waveform(a[1], fn);
            if (p.scale != q.scale) fail("err: one waveform is over " + p.scale + ", the other over " + q.scale);
            const double lo = std::max(std::min(p.x.front(), p.x.back()), std::min(q.x.front(), q.x.back()));
            const double hi = std::min(std::max(p.x.front(), p.x.back()), std::max(q.x.front(), q.x.back()));
            Wave o{{}, {}, p.scale, {}};
            for (size_t k = 0; k < p.x.size(); ++k)
                if (p.x[k] >= lo && p.x[k] <= hi) o.x.push_back(p.x[k]), o.y.push_back(p.y[k] - at(q, p.x[k], fn));
            if (o.x.size() < 2) fail("err: the two waveforms hardly overlap");
            return o;
        }
        // ---- spectra
        if (fn == "fft" || fn == "psd") {
            const Wave& w = waveform(a[0], fn);
            if (w.scale == "frequency") fail(fn + ": the waveform is already over frequency");
            const Series s = series(w, fn);
            const size_t n = pointsFor(s, opt(1, 0), fn), points = n;
            const Notes notes = ndst;
            const Window& win = windowNamed(text(2, "rectangular"), fn);
            const std::vector<double> y = evenly(s, n);
            std::vector<cplx> v(n);
            double sum = 0, squares = 0;
            for (size_t k = 0; k < n; ++k) {
                const double g = windowAt(win, (double)k / (double)n);
                v[k] = y[k] * g, sum += g, squares += g * g;
            }
            transform(v, false);
            const double span = s.x.back() - s.x.front(), df = 1 / span;
            Wave o{{}, {}, "frequency", {}};
            for (size_t k = 0; k <= n / 2; ++k) {
                const double both = k == 0 || k == n / 2 ? 1 : 2;
                o.x.push_back((double)k * df);
                if (fn == "fft") o.y.push_back(v[k] * both / sum);
                else o.y.push_back(both * std::norm(v[k]) / ((double)n * df * squares));
            }
            note(notes, "  " + std::to_string(points) + " points evenly over " + si(span) + " (the run's " + std::to_string(s.x.size()) + "), " + win.name + " window; a bin is " + si(df) + " wide");
            return o;
        }
        if (fn == "ifft") {
            const Wave& w = waveform(a[0], fn);
            const size_t m = w.x.size(), n = 2 * (m - 1);
            if (w.scale != "frequency" || w.x[0] != 0 || n < 8 || (n & (n - 1))) fail("ifft: takes a spectrum as fft makes it (from 0 Hz, a power of two of points)");
            for (size_t k = 1; k < m; ++k)
                if (std::abs(w.x[k] - (double)k * w.x[1]) > 1e-6 * w.x[1]) fail("ifft: the frequencies are not evenly spaced");
            std::vector<cplx> v(n);
            for (size_t k = 0; k < m; ++k) v[k] = w.y[k] * (double)n / (k == 0 || k == n / 2 ? 1.0 : 2.0);
            for (size_t k = 1; k + 1 < m; ++k) v[n - k] = std::conj(v[k]);
            transform(v, true);
            std::vector<double> x(n), y(n);
            for (size_t k = 0; k < n; ++k) x[k] = (double)k / (w.x[1] * (double)n), y[k] = v[k].real() / (double)n;
            return made(x, y, "time");
        }
        if (fn == "window") {
            const Wave& w = waveform(a[0], fn);
            const Window& win = windowNamed(text(1, ""), fn);
            Wave o = w;
            for (size_t k = 0; k < o.x.size(); ++k) o.y[k] *= windowAt(win, (w.x[k] - w.x.front()) / (w.x.back() - w.x.front()));
            return o;
        }
        if (fn == "snr" || fn == "sndr" || fn == "sfdr" || fn == "enob") {
            const double h = opt(2, 10);
            if (h != std::floor(h) || h < 2 || h > 100) fail(fn + ": the harmonics counted as distortion go up to a whole number 2 .. 100");
            const Quality q = quality(waveform(a[0], fn), windowNamed(text(1, "blackmanharris"), fn), (int)h, opt(3, 0), fn, n);
            return number(fn == "snr" ? q.snr : fn == "sndr" ? q.sndr : fn == "sfdr" ? q.sfdr : (q.sndr - 10 * std::log10(1.5)) / (20 * std::log10(2.0)));
        }
        // ---- timing
        if (fn == "period" || fn == "frequency" || fn == "dutyCycle") {
            const Series s = series(waveform(a[0], fn), fn);
            const double level = opt(1, middle(s.y));
            const auto up = crossings(s.x, s.y, level, 1), down = crossings(s.x, s.y, level, -1);
            if (up.size() < 3) fail(fn + ": the waveform rises through " + si(level) + " only " + std::to_string(up.size()) + " time(s): two whole periods are needed");
            std::vector<double> x, y;
            size_t d = 0;
            for (size_t k = 1; k < up.size(); ++k) {
                const double T = up[k].x - up[k - 1].x;
                while (d < down.size() && down[d].x <= up[k - 1].x) ++d;
                x.push_back(up[k].x);
                y.push_back(fn == "period" ? T : fn == "frequency" ? 1 / T : d < down.size() ? 100 * (down[d].x - up[k - 1].x) / T : 100);
            }
            note(n, "  level " + si(level) + ", " + std::to_string(up.size()) + " rising crossings, each found linearly between two points");
            return made(x, y, waveform(a[0], fn).scale);
        }
        if (fn == "jitter") {
            const Series s = series(waveform(a[0], fn), fn);
            const auto up = crossings(s.x, s.y, opt(2, middle(s.y)), 1);
            if (up.size() < 2) fail("jitter: the waveform has fewer than two rising edges");
            std::vector<double> x, e;
            const Wave& ref = wave(a[1], fn);
            if (ref.scalar()) {
                const double T = real(a[1], fn);
                if (!(T > 0)) fail("jitter: the ideal reference's period must be above 0");
                for (const Cross& c : up) x.push_back(c.x), e.push_back(std::remainder(c.x - up[0].x, T));
            } else {
                const Series r = series(ref, fn);
                const auto edge = crossings(r.x, r.y, middle(r.y), 1);
                if (edge.empty()) fail("jitter: the reference has no rising edge");
                for (const Cross& c : up) {
                    double best = c.x - edge[0].x;
                    for (const Cross& g : edge) if (std::abs(c.x - g.x) < std::abs(best)) best = c.x - g.x;
                    x.push_back(c.x), e.push_back(best);
                }
            }
            double mean = 0;
            for (const double v : e) mean += v / (double)e.size();
            for (double& v : e) v -= mean;
            note(n, "  " + std::to_string(up.size()) + " rising edges; the mean offset " + si(mean) + " taken out");
            return made(x, e, waveform(a[0], fn).scale);
        }
        if (fn == "eye" || fn == "eyeHeight" || fn == "eyeWidth") {
            const Series s = series(waveform(a[0], fn), fn);
            const double T = real(a[1], fn), level = opt(2, middle(s.y));
            const Edges g = edges(s, T, level, fn);
            if (fn == "eyeWidth") return number(T - g.spread);
            if (fn == "eyeHeight") {
                double high = HUGE_VAL, low = -HUGE_VAL;
                for (double t = g.phase + T / 2 + T * std::ceil((s.x.front() - g.phase - T / 2) / T); t <= s.x.back(); t += T) {
                    const double v = lerp(s.x, s.y, t);
                    if (v > level) high = std::min(high, v);
                    else low = std::max(low, v);
                }
                if (!std::isfinite(high) || !std::isfinite(low)) fail("eyeHeight: the middle of the eye never shows both a high and a low");
                return number(high - low);
            }
            // folded on two intervals, the edges at T/2 and 3T/2; x starts again at each sweep (the plot lifts its pen there)
            const double zero = g.phase - T / 2, W = 2 * T;
            Wave o{{}, {}, "eye time", {}};
            double sweep = std::floor((s.x.front() - zero) / W);
            auto put = [&](double x, double y) { o.x.push_back(x), o.y.push_back(y); };
            for (size_t k = 0; k < s.x.size(); ++k) {
                while (std::floor((s.x[k] - zero) / W) > sweep) {
                    ++sweep;
                    const double fold = zero + sweep * W, v = lerp(s.x, s.y, fold);
                    put(W, v), put(0, v);
                }
                put(s.x[k] - zero - sweep * W, s.y[k]);
            }
            return o;
        }
        // ---- statistics
        if (fn == "mean") return compute("average", a, n);
        if (fn == "xmax" || fn == "xmin" || fn == "peak" || fn == "peakToPeak") {
            const Wave& w = waveform(a[0], fn);
            const auto y = realY(w, fn);
            const auto [lo, hi] = std::minmax_element(y.begin(), y.end());
            if (fn == "peak") return number(std::max(std::abs(*lo), std::abs(*hi)));
            if (fn == "peakToPeak") return number(*hi - *lo);
            return number(w.x[(size_t)((fn == "xmax" ? std::max_element(y.begin(), y.end()) : lo) - y.begin())]);
        }
        if (fn == "stddev") {
            Series s = series(waveform(a[0], fn), fn);
            const double span = s.x.back() - s.x.front(), m = integral(s.x, s.y) / span;
            double sum = 0;  // the square of a straight line, exactly
            for (size_t k = 1; k < s.x.size(); ++k) {
                const double p = s.y[k - 1] - m, q = s.y[k] - m;
                sum += (s.x[k] - s.x[k - 1]) * (p * p + p * q + q * q) / 3;
            }
            return number(std::sqrt(sum / span));
        }
        if (fn == "histogram") {
            const Series s = series(waveform(a[0], fn), fn);
            const double bins = opt(1, 32);
            if (bins != std::floor(bins) || bins < 2 || bins > 4096) fail("histogram: a whole number of bins, 2 to 4096");
            const double lo = *std::min_element(s.y.begin(), s.y.end()), hi = *std::max_element(s.y.begin(), s.y.end());
            if (!(hi > lo)) fail("histogram: the waveform is constant");
            const double width = (hi - lo) / bins, span = s.x.back() - s.x.front();
            std::vector<double> x, y((size_t)bins);
            for (int k = 0; k < (int)bins; ++k) x.push_back(lo + (k + 0.5) * width);
            auto bin = [&](double v) { return std::clamp((int)((v - lo) / width), 0, (int)bins - 1); };
            for (size_t k = 1; k < s.x.size(); ++k) {
                const double d = 100 * (s.x[k] - s.x[k - 1]) / span, p = std::min(s.y[k - 1], s.y[k]), q = std::max(s.y[k - 1], s.y[k]);
                if (q == p) { y[(size_t)bin(p)] += d; continue; }
                for (int b = bin(p); b <= bin(q); ++b)  // the share of the segment's time in each bin it passes through
                    y[(size_t)b] += d * std::max(0.0, std::min(q, lo + (b + 1) * width) - std::max(p, lo + b * width)) / (q - p);
            }
            return made(x, y, "value");
        }
        // ---- converters
        if (fn == "a2d" || fn == "d2a") {
            const double lo = real(a[1], fn), hi = real(a[2], fn), bits = real(a[3], fn);
            if (!(hi > lo)) fail(fn + ": high must be above low");
            if (bits != std::floor(bits) || bits < 1 || bits > 24) fail(fn + ": a whole number of bits, 1 to 24");
            const double codes = std::pow(2.0, bits), lsb = (hi - lo) / codes;
            const Wave& w = wave(a[0], fn);
            const auto y = realY(w, fn);
            Wave o{w.x, {}, w.scale, {}};
            for (const double v : y) {
                if (fn == "a2d") { o.y.push_back(std::clamp(std::floor((v - lo) / lsb), 0.0, codes - 1)); continue; }
                if (v != std::floor(v) || v < 0 || v >= codes) fail("d2a: " + si(v) + " is not a code of " + si(bits) + " bits");
                o.y.push_back(lo + (v + 0.5) * lsb);
            }
            return o;
        }
        if (fn == "dnl" || fn == "inl") {
            const Wave& w = waveform(a[0], fn);
            const Series s = series(w, fn);
            for (const double v : s.y)
                if (v != std::floor(v)) fail(fn + ": the waveform must hold whole codes (a2d(VT(out), 0, 1.2, 8))");
            const double first = s.y.front(), last = *std::max_element(s.y.begin(), s.y.end());
            if (last - first < 3 || s.y.back() <= first) fail(fn + ": needs a rising ramp through at least four codes");
            if (last - first > (double)kMostPoints) fail(fn + ": too many codes");
            std::vector<double> t;  // where each code first is reached
            size_t k = 1;
            for (double code = first + 1; code <= last; ++code) {
                while (k < s.y.size() && s.y[k] < code) ++k;
                t.push_back((s.x[k - 1] + s.x[k]) / 2);
            }
            const double lsb = (t.back() - t.front()) / (double)(t.size() - 1);
            if (!(lsb > 0)) fail(fn + ": every code changes at once: that is a step, not a ramp");
            std::vector<double> x, y;
            for (size_t i = 0; i < t.size(); ++i) {
                if (fn == "dnl" && i + 1 == t.size()) break;
                x.push_back(first + 1 + (double)i);
                y.push_back(fn == "dnl" ? (t[i + 1] - t[i]) / lsb - 1 : (t[i] - t.front()) / lsb - (double)i);
            }
            note(n, "  " + std::to_string(t.size()) + " transitions, a mean step " + si(lsb) + " of " + w.scale + " (the line through the first and last)");
            return made(x, y, "code");
        }
        fail("no function " + fn + "()");
    }
    static Wave clip(const Wave& w, double from, double to, const std::string& fn) {
        const double lo = std::min(w.x.front(), w.x.back()), hi = std::max(w.x.front(), w.x.back());
        if (!(from < to) || from < lo - 1e-12 * std::abs(lo) || to > hi + 1e-12 * std::abs(hi)) fail(fn + ": the piece from " + si(from) + " to " + si(to) + " is not inside " + si(lo) + " .. " + si(hi));
        Wave o{{from}, {at(w, std::max(from, lo), fn)}, w.scale, w.unit};
        for (size_t k = 0; k < w.x.size(); ++k)
            if (w.x[k] > from && w.x[k] < to) o.x.push_back(w.x[k]), o.y.push_back(w.y[k]);
        o.x.push_back(to), o.y.push_back(at(w, std::min(to, hi), fn));
        return o;
    }
};

}  // namespace

double siNumber(const std::string& text) {
    const char* b = text.c_str();
    char* end = nullptr;
    const double v = std::strtod(b, &end);
    if (end == b || text.empty() || std::isspace((unsigned char)text[0])) fail("'" + text + "' is not a number");
    std::string suffix(end);
    const bool capital = !suffix.empty() && suffix[0] == 'M';
    for (auto& c : suffix) c = (char)std::tolower((unsigned char)c);
    if (capital && suffix.rfind("meg", 0) != 0 && suffix.rfind("mil", 0) != 0) suffix.insert(0, "meg");  // mega, as si() writes it
    if (!std::all_of(suffix.begin(), suffix.end(), [](unsigned char c) { return std::isalpha(c); })) fail("'" + text + "' is not a number");
    // SPICE: a scale letter (meg and mil before m), then any unit letters, ignored
    static const std::vector<std::pair<std::string, double>> scale = {{"meg", 1e6}, {"mil", 25.4e-6}, {"t", 1e12}, {"g", 1e9}, {"k", 1e3},
                                                                       {"m", 1e-3}, {"u", 1e-6}, {"n", 1e-9}, {"p", 1e-12}, {"f", 1e-15}, {"a", 1e-18}};
    for (const auto& [s, m] : scale)
        if (suffix.rfind(s, 0) == 0) return v * m;
    return v;
}

namespace {
std::string withM(const std::string& text, const char* now) {  // each number's capital M, where it is a scale on its own
    std::string out;
    for (size_t i = 0; i < text.size();) {
        const auto digit = [&](size_t k) { return k < text.size() && std::isdigit((unsigned char)text[k]); };
        if (text[i] == '"') {  // a file's name
            const size_t end = text.find('"', i + 1), to = end == std::string::npos ? text.size() : end + 1;
            out += text.substr(i, to - i), i = to;
            continue;
        }
        const bool inName = i > 0 && (std::isalnum((unsigned char)text[i - 1]) || text[i - 1] == '_');
        if (inName || !(digit(i) || (text[i] == '.' && digit(i + 1)))) { out += text[i++]; continue; }
        const size_t from = i;
        while (digit(i) || (i < text.size() && text[i] == '.')) ++i;
        if (i < text.size() && (text[i] == 'e' || text[i] == 'E') && (digit(i + 1) || ((i + 1 < text.size() && (text[i + 1] == '+' || text[i + 1] == '-')) && digit(i + 2)))) for (i += 2; digit(i);) ++i;
        out += text.substr(from, i - from);
        if (i >= text.size() || text[i] != 'M') continue;
        std::string next = text.substr(i + 1, 2);
        for (auto& c : next) c = (char)std::tolower((unsigned char)c);
        if (next != "eg" && next != "il") out += now, ++i;
    }
    return out;
}
}  // namespace
std::string toSpice(const std::string& typed) { return withM(typed, "Meg"); }
std::string fromSpice(const std::string& netlisted) { return withM(netlisted, "m"); }

Wave evaluate(const std::string& expression, const Lookup& lookup, std::vector<std::string>* steps) {
    return Parser(expression, lookup, steps).parse();
}

std::string si(double v, int digits) {
    if (v == 0 || !std::isfinite(v)) return v == 0 ? "0" : std::to_string(v);
    static const std::pair<double, const char*> prefixes[] = {{1e12, "T"}, {1e9, "G"}, {1e6, "M"}, {1e3, "k"}, {1, ""}, {1e-3, "m"},
                                                              {1e-6, "u"}, {1e-9, "n"}, {1e-12, "p"}, {1e-15, "f"}, {1e-18, "a"}};
    for (const auto& [m, p] : prefixes)
        if (std::abs(v) >= m * 0.9999999) {
            char b[64];
            std::snprintf(b, sizeof b, "%.*g%s", digits, v / m, p);
            return b;
        }
    char b[64];
    std::snprintf(b, sizeof b, "%.*g", digits, v);
    return b;
}

namespace {
const Plot* plot(const std::vector<Plot>& plots, const std::string& name) {
    for (const auto& p : plots) if (p.name == name) return &p;
    return nullptr;
}

Wave access(const std::vector<Plot>& plots, const std::string& kind, const std::string& arg) {
    static const std::map<std::string, std::string> plotOf = {
        {"VT", "Transient Analysis"}, {"IT", "Transient Analysis"}, {"VF", "AC Analysis"}, {"IF", "AC Analysis"},
        {"VDC", "DC transfer characteristic"}, {"IDC", "DC transfer characteristic"}, {"VOP", "Operating Point"}, {"IOP", "Operating Point"},
        {"VN", "Noise Spectral Density Curves"}, {"VNTOT", "Integrated Noise"}, {"STB", "Stability Analysis"},
        {"SP", "SP Analysis"}, {"YP", "SP Analysis"}, {"ZP", "SP Analysis"}, {"SPN", "SP Analysis"}, {"PZ", "Pole-Zero Analysis"},
        {"VPSS", "Periodic Steady State"}, {"IPSS", "Periodic Steady State"}, {"VH", "PSS Harmonics"}, {"IH", "PSS Harmonics"},
        {"VPN", "Periodic Noise"}, {"VHB", "HB Spectrum"}, {"IHB", "HB Spectrum"}, {"VHBT", "HB Time"}, {"IHBT", "HB Time"}};
    std::string a = arg;
    for (auto& c : a) c = (char)std::tolower((unsigned char)c);
    std::string plotName = plotOf.count(kind) ? plotOf.at(kind) : "";
    if (kind == "VPAC" || kind == "IPAC") {  // VPAC(net, m): the pac sideband m, at f + m fund
        const size_t comma = a.find(',');
        std::string m = comma == std::string::npos ? "" : a.substr(comma + 1);
        m.erase(0, m.find_first_not_of(" \t"));
        m.erase(m.find_last_not_of(" \t") + 1);
        static const std::regex whole("^[+-]?[0-9]+$");
        if (!std::regex_match(m, whole)) throw std::runtime_error("calculator: " + kind + "(" + arg + "): a net and a sideband number");
        a = a.substr(0, comma);
        a.erase(a.find_last_not_of(" \t") + 1);
        plotName = "PAC Sideband " + std::to_string(std::stoi(m));
    }
    const Plot* p = plot(plots, plotName);
    if (!p) throw std::runtime_error("calculator: " + kind + "(" + arg + "): the test ran no " + plotName);
    if (kind == "PZ") {
        static const std::regex form("^(pole|zero)([ \t]*,[ \t]*([1-9][0-9]*))?$");
        std::smatch m;
        if (!std::regex_match(a, m, form)) throw std::runtime_error("calculator: PZ(" + arg + "): pole or zero, and which: PZ(pole, 1)");
        Wave w;
        for (size_t k = 0; k < p->vectors.size(); ++k)
            if (p->vectors[k].find(m[1].str() + "(") != std::string::npos) w.y.push_back(p->data[k][0] / (2 * M_PI));
        std::stable_sort(w.y.begin(), w.y.end(), [](const auto& u, const auto& v) { return (float)std::abs(u) < (float)std::abs(v); });  // a pair of conjugates in its own order
        const std::string count = std::to_string(w.y.size()) + " " + m[1].str() + (w.y.size() == 1 ? "" : "s");
        if (m[3].matched) {
            const size_t n = m[3].str().size() > 6 ? 0 : std::stoul(m[3].str());
            if (!n || n > w.y.size()) throw std::runtime_error("calculator: PZ(" + arg + "): the analysis found " + count);
            w.y = {w.y[n - 1]};
            return w;
        }
        if (w.y.empty()) throw std::runtime_error("calculator: PZ(" + arg + "): the analysis found " + count);
        for (size_t k = 0; k < w.y.size(); ++k) w.x.push_back(k + 1);
        w.scale = m[1].str();
        return w;
    }
    std::string want;
    if (kind == "STB") {
        want = a;  // loopgain
    } else if (kind == "SPN") {
        if (a != "nf" && a != "nfmin" && a != "rn" && a != "sopt") throw std::runtime_error("calculator: SPN(" + arg + "): nf, nfmin, rn or sopt");
        want = a;
    } else if (kind == "SP" || kind == "YP" || kind == "ZP") {  // SP(2, 1): s_2_1
        static const std::regex ports("^([0-9]+)[ \t]*[, \t][ \t]*([0-9]+)$");
        std::smatch m;
        if (!std::regex_match(a, m, ports)) throw std::runtime_error("calculator: " + kind + "(" + arg + "): two port numbers, as " + kind + "(2, 1)");
        want = std::string(1, (char)std::tolower((unsigned char)kind[0])) + "_" + m[1].str() + "_" + m[2].str();
    } else if (kind == "VPN") {
        if (a != "out") throw std::runtime_error("calculator: VPN(" + arg + "): out (the pnoise output's density)");
        want = "onoise_spectrum";
    } else if (kind == "VN" || kind == "VNTOT") {
        if (a != "out" && a != "in") throw std::runtime_error("calculator: " + kind + "(" + arg + "): out or in");
        want = std::string(1, a[0]) + (kind == "VN" ? "noise_spectrum" : "noise_total");  // onoise_spectrum, inoise_total, ...
    } else {
        want = std::string(kind[0] == 'V' ? "v(" : "i(") + a + ")";
    }
    for (size_t k = 0; k < p->vectors.size(); ++k) {
        std::string n = p->vectors[k];
        for (auto& c : n) c = (char)std::tolower((unsigned char)c);
        if (kind == "VNTOT" && n.size() > 2) n = n.substr(2, n.size() - 3);  // v(onoise_total) / i(inoise_total)
        if (n != want) continue;
        const bool scaled = kind != "VOP" && kind != "IOP" && kind != "VNTOT";
        Wave w;
        if (scaled) {
            for (const auto& x : p->data[0]) w.x.push_back(x.real());
            w.scale = p->vectors[0];
        }
        for (const auto& y : p->data[k])  // a Z matrix a series element does not have, a Y a shunt one does not
            if (!std::isfinite(std::abs(y))) throw std::runtime_error("calculator: " + kind + "(" + arg + "): the circuit has none (it is infinite)");
        w.y = scaled ? p->data[k] : std::vector<std::complex<double>>{p->data[k][0]};
        return w;
    }
    throw std::runtime_error("calculator: " + kind + "(" + arg + "): the " + p->name + " has no " + want);
}

}  // namespace

Lookup resultsLookup(const std::vector<Plot>& plots) {
    return [&plots](const std::string& kind, const std::string& name) { return access(plots, kind, name); };
}

}  // namespace sim
