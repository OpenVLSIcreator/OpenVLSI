#pragma once
// The waveform calculator (Cadence's): expressions over a run's results, for ADE outputs and the waveform viewer.
//
//   access   VT(net) VF(net) VDC(net) VOP(net)  a node voltage in the tran, ac, dc or operating-point results
//            IT(src) IF(src) IDC(src) IOP(src)  a source's current
//            VN(out) VN(in)                     the output / input-referred noise density; VNTOT(out|in) its total
//            STB(loopgain)                      the stb analysis' loop gain (phaseMargin(STB(loopgain)), ...)
//            SP(i, j) YP(i, j) ZP(i, j)         the sp analysis' parameters, port i observed and port j driven; SPN(nf|nfmin)
//                                               its noise figures in dB, SPN(rn) in ohm, SPN(sopt) the best source's reflection
//            PZ(pole, n) PZ(zero, n)            the pz analysis' n-th pole or zero, the nearest to 0 first, complex, in hertz (the
//                                               simulator's rad/s over 2 pi): a real pole at 1 MHz is -1meg. PZ(pole) all, over n
//            VPSS(net) IPSS(src)                the pss steady period over time; VH(net) IH(src) its harmonics (the
//                                               peak phasors at k fund, k = 0 .. harms)
//            VPAC(net, m) IPAC(src, m)          the pac response at sideband m (f + m fund) over the input's f
//            VPN(out)                           the pnoise output density (over the offset from relharm fund)
//            VHB(net) IHB(src)                  the hb spectrum: peak phasors at 0 and each positive mix frequency
//                                               (value(VHB(if), 10meg)); VHBT(net) IHBT(src) one tone's period over time
//   numbers  1.5k 10meg 2u 1e-9 (SPICE suffixes); + - * / ^, unary -, parentheses
//   any      value(w, x)  mag(w)  dB20(w)  dB10(w)  phase(w) (degrees)  real(w)  imag(w)  abs(w)  sqrt(w)  log10(w)
//   real w   ymax(w)  ymin(w)  average(w)  rms(w)  cross(w, level [, n [, "rising"|"falling"|"either"]])
//            riseTime(w [, lo%, hi%])  fallTime(w [, lo%, hi%]) (percent of the transition)  slewRate(w [, lo%, hi%])
//            overshoot(w)
//            settlingTime(w [, percent])  delay(w1, level1, w2, level2)
//   ac w     bandwidth(w [, dB])  ugf(w)  phaseMargin(w)  gainMargin(w)
//   pss      harmonic(VH(net), k)  thd(VH(net)) (percent, harmonics 2 .. harms against the first)  fundamental(VH(net))
//
// The list above is the classic core; functions() is all of it, with each one's arguments and what it does with a run's uneven
// time steps: the rest of the mathematics, calculus, spectra, timing, statistics, converters and signal quality.
//
// Waveforms combine pointwise when they share a scale; a number combines with anything. Every failure (an unknown
// function or vector, no crossing, a complex waveform where a real one is needed) is an error, never a NaN.
#include "sim/run.h"

#include <complex>
#include <functional>
#include <string>
#include <vector>

namespace sim {

struct Wave {  // a number (x empty, one y) or a waveform y(x)
    std::vector<double> x;
    std::vector<std::complex<double>> y;
    std::string scale;  // a waveform's x: time, frequency, v-sweep, ...
    std::string unit;   // what y is in: V, A, dB, deg, s, Hz, %, ... ("" when the calculator cannot tell)
    bool scalar() const { return x.empty(); }
};

// Every function the calculator knows: the parser goes by this table (its name and how many arguments), the calculator window and
// calc_functions show it. unit: the result's ("=": the first argument's).
struct Function {
    const char *name, *group, *args;
    int min, max;
    const char *unit, *sentence;
};
const std::vector<Function>& functions();

double siNumber(const std::string& s);  // "1.5k", "10M" (or "10meg"), "2m", "2u", "1e-9"; anything else throws

// What is typed into the app says M for mega and m for milli, as si() shows it and as Spectre reads it. To SPICE both are milli. So a value on its way into a
// netlist has its M written out as Meg, and one that comes from a netlist has it as m. Numbers inside an expression too; names (RM1, x2M) are left alone.
std::string toSpice(const std::string& typed);
std::string fromSpice(const std::string& netlisted);

// kind is the access function's name (VT, VF, ...) and name its argument; it throws when the results lack it
using Lookup = std::function<Wave(const std::string& kind, const std::string& name)>;

// steps, when given, receives the derivation in evaluation order: each vector read (its points and range), each
// operation with its operands, each function's result and how it got there (the points a crossing fell between and
// the interpolation, the levels a rise time measured between, the reference a bandwidth fell from, ...)
Wave evaluate(const std::string& expression, const Lookup& lookup, std::vector<std::string>* steps = nullptr);

std::string si(double v, int digits = 5);  // 1.5k, 10u, -3.2m

// The access functions over a run's results (plots is read, not copied: it outlives the lookup). VT/IT the transient,
// VF/IF the AC, VDC/IDC the DC sweep, VOP/IOP the operating point, VN/VNTOT the noise; names ignore case.
Lookup resultsLookup(const std::vector<Plot>& plots);

}  // namespace sim
