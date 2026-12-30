#include "sim/parts.h"

#include "netlist/circuit.h"
#include "sim/calc.h"

#include <algorithm>
#include <cmath>
#include <sstream>
#include <stdexcept>

namespace sim {

namespace {

using P = PartParameter;
using Ps = std::vector<P>;

Ps plus(Ps a, const Ps& b) {
    a.insert(a.end(), b.begin(), b.end());
    return a;
}

const Ps kAcV = {{"acm", "AC magnitude", "V", "number", "", "The size of the small signal an AC analysis puts in (empty: none)"}};
const Ps kAcI = {{"acm", "AC magnitude", "A", "number", "", "The size of the small signal an AC analysis puts in (empty: none)"}};

Ps sine(const char* u) {
    return {{"va", "Amplitude", u, "number", "1", "The peak, above the offset"},
            {"freq", "Frequency", "Hz", "number", "1k", "Cycles a second"},
            {"td", "Delay", "s", "number", "0", "It holds still until this time"},
            {"theta", "Damping", "1/s", "number", "0", "The amplitude falls as exp(-t*damping)"},
            {"phase", "Phase", "deg", "number", "0", "Where in its cycle it starts"}};
}
Ps pulse(const char* u) {
    return {{"v1", "First value", u, "number", "0", "The level before and after a pulse"},
            {"v2", "Pulsed value", u, "number", "1", "The level of the pulse"},
            {"td", "Delay", "s", "number", "0", "Before the first edge"},
            {"tr", "Rise time", "s", "number", "1n", "From the first value to the pulsed one"},
            {"tf", "Fall time", "s", "number", "1n", "Back again"},
            {"pw", "Width", "s", "number", "5n", "Time at the pulsed value"},
            {"per", "Period", "s", "number", "10n", "From one pulse to the next"}};
}
Ps pwl(const char* u) {
    return {{"points", "Time and value pairs", u, "text", "0 0 1n 1", "Times and values in turn, spaces between: 0 0 1n 1 5n 1 6n 0. Straight lines join them, the last value stays"}};
}
Ps expo(const char* u) {
    return {{"v1", "First value", u, "number", "0", "Where it starts"},
            {"v2", "Second value", u, "number", "1", "Where it heads after the first delay"},
            {"td1", "Rise delay", "s", "number", "1n", "When it starts towards the second value"},
            {"tau1", "Rise time constant", "s", "number", "1n", "Time to 63 % of the way"},
            {"td2", "Fall delay", "s", "number", "5n", "When it starts back"},
            {"tau2", "Fall time constant", "s", "number", "1n", "Time to 63 % of the way back"}};
}
Ps am(const char* u) {
    return {{"vo", "Offset", u, "number", "0", "The level it swings about"},
            {"vmo", "Carrier amplitude", u, "number", "1", "The carrier's peak without modulation"},
            {"vma", "Modulation amplitude", u, "number", "0.5", "How far the modulation moves the carrier's peak"},
            {"fm", "Modulation frequency", "Hz", "number", "1meg", "Of the signal carried"},
            {"fc", "Carrier frequency", "Hz", "number", "20meg", "Of the carrier"},
            {"td", "Delay", "s", "number", "0", "The source is 0, not its offset, until this time"}};
}
Ps fm(const char* u) {
    return {{"vo", "Offset", u, "number", "0", "The level it swings about"},
            {"va", "Amplitude", u, "number", "1", "The carrier's peak"},
            {"fc", "Carrier frequency", "Hz", "number", "20meg", "Of the carrier"},
            {"mdi", "Modulation index", "", "number", "5", "Frequency deviation over the modulation frequency (at most carrier/modulation)"},
            {"fm", "Modulation frequency", "Hz", "number", "1meg", "Of the signal carried"},
            {"td", "Delay", "s", "number", "0", "The source is 0, not its offset, until this time"}};
}
Ps bits(const char* u) {
    return {{"bits", "Bits", "", "text", "1010", "Ones and zeros, the first first; spaces and _ are skipped"},
            {"rate", "Bit rate", "bit/s", "number", "1g", "Bits a second"},
            {"v0", "Zero", u, "number", "0", "The level of a 0"},
            {"v1", "One", u, "number", "1", "The level of a 1"},
            {"tr", "Edge time", "s", "number", "50p", "How long a change takes, from the bit's start"},
            {"td", "Delay", "s", "number", "0", "Before the first bit"},
            {"repeat", "Repeat", "", "choice", "1", "1: the pattern goes round for as long as the run; 0: once, then the last bit stays", {"0", "1"}}};
}

std::vector<Part> make() {
    const auto level = [](const char* name, const char* unit, const char* about) { return Ps{{name, "DC value", unit, "number", "0", about}}; };
    std::vector<Part> out = {
        {"res", "Resistor", "An ideal resistor.", false, "", {{"r", "Resistance", "ohm", "number", "1k", "Volts per ampere"}}},
        {"cap", "Capacitor", "An ideal capacitor.", false, "", {{"c", "Capacitance", "F", "number", "1p", "Coulombs per volt"}}},
        {"ind", "Inductor", "An ideal inductor.", false, "", {{"l", "Inductance", "H", "number", "1n", "Webers per ampere"}}},
        {"vdc", "DC voltage source", "A constant voltage, with an AC magnitude for AC analyses.", true, "", plus(level("vdc", "V", "The voltage, plus over minus"), kAcV)},
        {"idc", "DC current source", "A constant current from plus through the source to minus.", true, "", plus(level("idc", "A", "The current"), kAcI)},
        {"vsin", "Sine voltage source", "A sine wave, damped or delayed if wanted.", true, "sin", plus(plus(level("vdc", "V", "The offset the sine swings about"), sine("V")), kAcV)},
        {"isin", "Sine current source", "A sine wave of current.", true, "sin", plus(plus(level("idc", "A", "The offset the sine swings about"), sine("A")), kAcI)},
        {"vpulse", "Pulse voltage source", "Pulses that repeat: clocks and steps.", true, "pulse", plus(pulse("V"), kAcV)},
        {"ipulse", "Pulse current source", "Pulses of current.", true, "pulse", plus(pulse("A"), kAcI)},
        {"vpwl", "Piecewise linear voltage source", "Any shape, given as points joined by straight lines.", true, "pwl", plus(pwl("s V"), kAcV)},
        {"ipwl", "Piecewise linear current source", "Any shape of current, as points joined by straight lines.", true, "pwl", plus(pwl("s A"), kAcI)},
        {"vexp", "Exponential voltage source", "An exponential rise and fall, as through an RC.", true, "exp", plus(expo("V"), kAcV)},
        {"iexp", "Exponential current source", "An exponential rise and fall of current.", true, "exp", plus(expo("A"), kAcI)},
        {"vam", "AM voltage source", "A carrier whose amplitude follows a sine.", true, "am", plus(am("V"), kAcV)},
        {"iam", "AM current source", "An amplitude-modulated current.", true, "am", plus(am("A"), kAcI)},
        {"vfm", "FM voltage source", "A carrier whose frequency follows a sine.", true, "fm", plus(fm("V"), kAcV)},
        {"ifm", "FM current source", "A frequency-modulated current.", true, "fm", plus(fm("A"), kAcI)},
        {"vbit", "Bit pattern voltage source", "A string of bits at a rate, with edges: the stimulus of a data line.", true, "bits", plus(bits("V"), kAcV)},
        {"ibit", "Bit pattern current source", "A string of bits as a current.", true, "bits", plus(bits("A"), kAcI)},
        {"vcvs", "Voltage-controlled voltage source", "Its voltage is the control voltage times a gain: an ideal amplifier.", true, "",
         {{"gain", "Voltage gain", "V/V", "number", "1", "Output volts per control volt"}}},
        {"vccs", "Voltage-controlled current source", "Its current is the control voltage times a transconductance.", true, "",
         {{"gm", "Transconductance", "S", "number", "1m", "Amperes per control volt, from plus through the source to minus"}}},
        {"cccs", "Current-controlled current source", "Its current is a multiple of the current through a voltage source or probe.", true, "",
         {{"probe", "Controlling source", "", "text", "", "The name of a voltage source or iprobe in this schematic; its current controls"},
          {"gain", "Current gain", "A/A", "number", "1", "Output amperes per control ampere"}}},
        {"ccvs", "Current-controlled voltage source", "Its voltage is the current through a voltage source or probe times a resistance.", true, "",
         {{"probe", "Controlling source", "", "text", "", "The name of a voltage source or iprobe in this schematic; its current controls"},
          {"rm", "Transresistance", "ohm", "number", "1k", "Output volts per control ampere"}}},
        {"bvsource", "Voltage source by an expression", "A voltage worked out from other voltages and currents and time.", true, "",
         {{"expr", "Voltage", "V", "text", "0", "As 2*v(in)^2 or v(a)*v(b) or i(V0)*50 or sin(2*pi*1meg*time)"}}},
        {"bisource", "Current source by an expression", "A current worked out from voltages, currents and time.", true, "",
         {{"expr", "Current", "A", "text", "0", "As 1m*tanh(v(in)) from plus through the source to minus"}}},
        {"sw", "Voltage-controlled switch", "A resistance that is small or large by a control voltage.", true, "",
         {{"vt", "Threshold", "V", "number", "0.5", "The control voltage it switches at"},
          {"vh", "Hysteresis", "V", "number", "0", "It closes this far above the threshold and opens this far below"},
          {"ron", "On resistance", "ohm", "number", "1", "Closed"},
          {"roff", "Off resistance", "ohm", "number", "1g", "Open"}}},
        {"isw", "Current-controlled switch", "A switch closed by the current through a voltage source or probe.", true, "",
         {{"probe", "Controlling source", "", "text", "", "The name of a voltage source or iprobe in this schematic; its current controls"},
          {"it", "Threshold", "A", "number", "1m", "The control current it switches at"},
          {"ih", "Hysteresis", "A", "number", "0", "It closes this far above the threshold and opens this far below"},
          {"ron", "On resistance", "ohm", "number", "1", "Closed"},
          {"roff", "Off resistance", "ohm", "number", "1g", "Open"}}},
        {"mutual", "Coupled inductors", "Two inductors sharing flux: a transformer.", false, "",
         {{"l1", "First inductance", "H", "number", "1u", "Between P1 (the dotted end) and N1"},
          {"l2", "Second inductance", "H", "number", "1u", "Between P2 (the dotted end) and N2"},
          {"k", "Coupling", "", "number", "0.99", "1 is perfect; M = k sqrt(L1 L2)"}}},
        {"tline", "Transmission line", "An ideal, lossless line: a delay with a characteristic impedance.", false, "",
         {{"z0", "Impedance", "ohm", "number", "50", "The characteristic impedance"}, {"td", "Delay", "s", "number", "1n", "One way, end to end"}}},
        {"iprobe", "Current probe", "A 0 V source: reads a current, and breaks a loop for stability analysis.", true, "", {}},
        {"port", "Port", "A source behind a resistance, for S parameters.", true, "",
         {{"num", "Port number", "", "count", "1", "1, 2, ..."}, {"r", "Impedance", "ohm", "number", "50", "The port's reference resistance"}, {"vdc", "DC value", "V", "number", "0", "Its open-circuit voltage"}}},
    };
    return out;
}

double number(const std::map<std::string, std::string>& p, const char* name) {
    const auto it = p.find(name);
    if (it == p.end() || it->second.empty()) throw std::invalid_argument(std::string("give ") + name);
    try {
        return siNumber(it->second);
    } catch (const std::runtime_error&) {
        throw std::invalid_argument(std::string(name) + " '" + it->second + "' is not a number (an expression of design variables cannot be drawn)");
    }
}

std::vector<double> numbers(const std::string& text, const char* name) {
    std::istringstream in(text);
    std::vector<double> out;
    for (std::string w; in >> w;) out.push_back(number({{name, w}}, name));
    return out;
}

}  // namespace

const std::vector<Part>& parts() {
    static const std::vector<Part> all = make();
    return all;
}

const Part* part(const std::string& cell) {
    for (const Part& p : parts())
        if (cell == p.cell) return &p;
    return nullptr;
}

bool benchPart(const std::string& cell) {
    const Part* p = part(cell);
    return cell == "gnd" || (p && p->bench);
}

QJsonObject partForm(const Part& p) {
    QJsonArray fields;
    for (const P& x : p.parameters) {
        QJsonObject f{{"name", x.name}, {"title", x.title}, {"kind", x.kind}, {"about", x.about}};
        if (*x.unit) f["unit"] = x.unit;
        if (!x.choices.empty()) {
            QJsonArray c;
            for (const char* v : x.choices) c.append(v);
            f["choices"] = c;
        }
        fields.append(f);
    }
    return {{"title", p.title}, {"fields", fields}};
}

std::string bitPoints(const std::map<std::string, std::string>& p) {
    std::string bits;
    const auto it = p.find("bits");
    for (const char c : it == p.end() ? std::string() : it->second) {
        if (c == '0' || c == '1') bits += c;
        else if (c != ' ' && c != '_') throw std::invalid_argument(std::string("bits holds 0 and 1, not '") + c + "'");
    }
    if (bits.empty()) throw std::invalid_argument("bits: at least one 0 or 1");
    if (bits.size() > 100000) throw std::invalid_argument("bits: at most 100000");
    const double rate = number(p, "rate"), edge = number(p, "tr"), td = number(p, "td");
    if (!(rate > 0)) throw std::invalid_argument("rate must be above 0");
    if (!(edge > 0) || !(edge < 1 / rate)) throw std::invalid_argument("the edge time must be above 0 and shorter than a bit (" + si(1 / rate) + " s)");
    if (td < 0) throw std::invalid_argument("td must be 0 or more");
    const std::string v0 = si(number(p, "v0"), 9), v1 = si(number(p, "v1"), 9);
    const auto level = [&](char b) { return b == '1' ? v1 : v0; };
    const auto rp = p.find("repeat");
    const bool repeat = rp != p.end() && rp->second == "1";
    std::ostringstream out;
    out.precision(15);
    const double bit = 1 / rate;
    // repeating, the change from the last bit back to the first is at the start of each round
    const char first = repeat ? bits.back() : bits.front();
    if (td > 0) out << "0 " << level(first) << " ";
    out << td << " " << level(first);
    char last = first;
    for (size_t k = 0; k < bits.size(); ++k) {
        if (bits[k] == last) continue;
        const double at = td + (double)k * bit;
        if (k) out << " " << at << " " << level(last);
        out << " " << at + edge << " " << level(bits[k]);
        last = bits[k];
    }
    out << " " << td + (double)bits.size() * bit << " " << level(bits.back());
    if (repeat) out << " r=" << td;
    return out.str();
}

SourceWave partWave(const std::string& cell, std::map<std::string, std::string> p, double stop, int points) {
    const Part* k = part(cell);
    if (!k || !*k->wave) throw std::invalid_argument(cell + " is not a source that changes with time");
    for (const P& x : k->parameters)
        if (!p.count(x.name)) p[x.name] = x.standard;
    const std::string wave = k->wave;
    VoltageSource s{};
    double span = 0;
    if (wave == "sin") {
        s.type = "SINE";
        s.sine_vo = number(p, cell == "isin" ? "idc" : "vdc"), s.sine_va = number(p, "va"), s.sine_freq = number(p, "freq"), s.sine_td = number(p, "td");
        s.sine_theta = number(p, "theta"), s.sine_phase = number(p, "phase");
        if (!(s.sine_freq > 0)) throw std::invalid_argument("freq must be above 0");
        span = s.sine_td + 3 / s.sine_freq;
    } else if (wave == "pulse") {
        s.type = "PULSE";
        s.pulse_v1 = number(p, "v1"), s.pulse_v2 = number(p, "v2"), s.pulse_td = number(p, "td"), s.pulse_tr = number(p, "tr"), s.pulse_tf = number(p, "tf");
        s.pulse_pw = number(p, "pw"), s.pulse_per = number(p, "per");
        span = s.pulse_td + 2.5 * (s.pulse_per > 0 ? s.pulse_per : s.pulse_tr + s.pulse_pw + s.pulse_tf);
    } else if (wave == "pwl" || wave == "bits") {
        s.type = "PWL";
        std::string text = wave == "bits" ? bitPoints(p) : p["points"];
        if (const size_t r = text.find(" r="); r != std::string::npos) s.pwl_r = number({{"r", text.substr(r + 3)}}, "r"), text.resize(r);
        const std::vector<double> v = numbers(text, "points");
        if (v.empty() || v.size() % 2) throw std::invalid_argument("points are pairs of a time and a value: one is missing");
        for (size_t i = 0; i < v.size(); i += 2) {
            if (i && v[i] < v[i - 2]) throw std::invalid_argument("the times must not go back: " + si(v[i]) + " comes after " + si(v[i - 2]));
            s.pwl_t.push_back(v[i]), s.pwl_v.push_back(v[i + 1]);
        }
        span = s.pwl_r >= 0 ? s.pwl_r + 2.5 * (s.pwl_t.back() - s.pwl_r) : 1.2 * s.pwl_t.back();
    } else if (wave == "exp") {
        s.type = "EXP";
        s.wf = {number(p, "v1"), number(p, "v2"), number(p, "td1"), number(p, "tau1"), number(p, "td2"), number(p, "tau2")};
        if (!(s.wf[3] > 0 && s.wf[5] > 0)) throw std::invalid_argument("the time constants must be above 0");
        span = s.wf[4] + 5 * s.wf[5];
    } else if (wave == "am") {
        s.type = "AM";
        s.wf = {number(p, "vo"), number(p, "vmo"), number(p, "vma"), number(p, "fm"), number(p, "fc"), number(p, "td")};
        if (!(s.wf[3] > 0 && s.wf[4] > 0)) throw std::invalid_argument("the frequencies must be above 0");
        span = s.wf[5] + 2 / s.wf[3];
    } else {
        s.type = "SFFM";
        const double fc = number(p, "fc"), mdi = number(p, "mdi"), f = number(p, "fm");
        if (!(fc > 0 && f > 0)) throw std::invalid_argument("the frequencies must be above 0");
        if (mdi < 0 || mdi > fc / f) throw std::invalid_argument("the modulation index is from 0 to carrier over modulation frequency, " + si(fc / f));
        s.wf = {number(p, "vo"), number(p, "va"), fc, mdi, f, number(p, "td"), 0, 0};
        span = s.wf[5] + 2 / f;
    }
    if (!(stop > 0)) stop = span > 0 ? span : 1;
    SourceWave out;
    for (int n = 0; n <= points; ++n) {
        const double t = stop * n / points;
        out.t.push_back(t);
        out.v.push_back(waveformValue(s, 0.0, t));
    }
    return out;
}

}  // namespace sim
