// PDK setup: analogLib (ideal sources and passives) and a PDK's device library, as primitives with symbols, spice
// templates, parameter defaults and the model files they need (sim/netlist.h)
#include "cmd/registry.h"
#include "cmd/device_form.h"
#include "cmd/devices.h"
#include "kit/kit.h"
#include "flow/memory.h"
#include "flow/rtl_flow.h"
#include "layout/gds.h"
#include "layout/pcell.h"
#include "layout/tech.h"
#include "oadb/oadb.h"
#include "sch/schematic.h"
#include "sim/calc.h"
#include "sim/netlist.h"
#include "sim/parts.h"
#include "sim/veriloga.h"

#include <QRegularExpression>

#include <QJsonDocument>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <map>
#include <regex>
#include <set>
#include <sstream>
#include <stdexcept>
#include <unistd.h>

namespace cmd {

namespace {

namespace fs = std::filesystem;
using oadb::Point;

struct Cell {
    std::string name, prefix, tmpl, instPrefix;
    std::vector<oadb::Pin> pins;
    std::vector<oadb::Shape> shapes;
    QJsonObject params;
    QJsonArray models;
    QJsonObject form;
};

oadb::Shape line(std::vector<Point> p, const char* layer = "device") { return {0, "line", layer, std::move(p), "", ""}; }
oadb::Shape label(Point at, const char* text, const char* justify = "lowerLeft") { return {0, "label", "annotate", {at}, text, justify}; }
oadb::Shape ellipse(Point a, Point b) { return {0, "ellipse", "device", {a, b}, "", ""}; }
oadb::Pin pin(const char* name, const char* dir, Point at) { return {0, name, dir, at}; }

// two terminals, PLUS on top and MINUS below, leads to a body drawn between y = 50 and -50
Cell twoTerminal(const char* name, const char* prefix, const char* tmpl, QJsonObject params, std::vector<oadb::Shape> body,
                 const char* value) {
    Cell c{name, prefix, tmpl, prefix, {pin("PLUS", "inputOutput", {0, 100}), pin("MINUS", "inputOutput", {0, -100})}, std::move(body),
           std::move(params), {}};
    c.shapes.push_back(line({{0, 100}, {0, 50}}, "pin"));
    c.shapes.push_back(line({{0, -50}, {0, -100}}, "pin"));
    c.shapes.push_back(label({50, 15}, "[@instanceName]"));
    if (*value) c.shapes.push_back(label({50, -15}, value, "upperLeft"));  // a cell with no value (iprobe) has no value label
    return c;
}
std::vector<oadb::Shape> source(std::vector<oadb::Shape> mark) {
    mark.push_back(ellipse({-40, -50}, {40, 50}));
    return mark;
}

// a source's symbol: a circle with its mark inside; a current source has an arrow beside it
std::vector<oadb::Shape> wave(const std::string& kind, bool current) {
    std::vector<oadb::Shape> m;
    if (kind == "sin") m = {line({{-25, 0}, {-15, 12}, {-5, 12}, {5, -12}, {15, -12}, {25, 0}})};
    else if (kind == "pulse") m = {line({{-25, -15}, {-10, -15}, {-10, 15}, {10, 15}, {10, -15}, {25, -15}})};
    else if (kind == "pwl") m = {line({{-25, -15}, {-10, 15}, {0, 15}, {10, -5}, {25, 5}})};
    else if (kind == "exp") m = {line({{-25, -15}, {-18, 0}, {-8, 10}, {5, 15}, {12, 0}, {25, -12}})};
    else if (kind == "am") m = {line({{-28, 0}, {-22, 6}, {-15, -10}, {-8, 18}, {0, -22}, {8, 18}, {15, -10}, {22, 6}, {28, 0}})};
    else if (kind == "fm") m = {line({{-28, 0}, {-20, 15}, {-12, -15}, {-6, 15}, {0, -15}, {4, 15}, {8, -15}, {18, 15}, {28, -15}})};
    else m = {line({{-28, -12}, {-14, -12}, {-14, 12}, {0, 12}, {0, -12}, {14, -12}, {14, 12}, {28, 12}})};  // bits
    if (current) m.push_back(line({{-55, -30}, {-55, 30}})), m.push_back(line({{-63, 15}, {-55, 30}, {-47, 15}}));
    return source(std::move(m));
}

// PLUS and MINUS with a control pair on the left (controlled sources and switches)
Cell fourTerminal(const char* name, const char* prefix, const char* tmpl, const char* value, bool control, std::vector<oadb::Shape> body) {
    Cell c{name, prefix, tmpl, prefix, {pin("PLUS", "inputOutput", {0, 100}), pin("MINUS", "inputOutput", {0, -100})}, std::move(body), {}, {}, {}};
    c.shapes.push_back(line({{0, 100}, {0, 50}}, "pin"));
    c.shapes.push_back(line({{0, -50}, {0, -100}}, "pin"));
    if (control) {
        c.pins.push_back(pin("NCP", "input", {-100, 50})), c.pins.push_back(pin("NCN", "input", {-100, -50}));
        c.shapes.push_back(line({{-100, 50}, {-60, 50}}, "pin")), c.shapes.push_back(line({{-100, -50}, {-60, -50}}, "pin"));
    }
    c.shapes.push_back(label({50, 15}, "[@instanceName]"));
    if (*value) c.shapes.push_back(label({50, -15}, value, "upperLeft"));
    return c;
}
std::vector<oadb::Shape> diamond(std::vector<oadb::Shape> mark = {}) {
    mark.push_back({0, "polygon", "device", {{0, 50}, {40, 0}, {0, -50}, {-40, 0}}, "", ""});
    return mark;
}

std::vector<Cell> analogLib() {
    std::vector<Cell> out = {
        twoTerminal("res", "R", "[|PLUS] [|MINUS] [@r]", {},
                    {line({{0, 50}, {-25, 40}, {25, 25}, {-25, 10}, {25, -5}, {-25, -20}, {25, -35}, {0, -50}})}, "[@r]"),
        twoTerminal("cap", "C", "[|PLUS] [|MINUS] [@c]", {},
                    {line({{-40, 10}, {40, 10}}), line({{-40, -10}, {40, -10}}), line({{0, 50}, {0, 10}}), line({{0, -10}, {0, -50}})}, "[@c]"),
        twoTerminal("ind", "L", "[|PLUS] [|MINUS] [@l]", {},
                    {ellipse({-15, 25}, {15, 50}), ellipse({-15, 0}, {15, 25}), ellipse({-15, -25}, {15, 0}), ellipse({-15, -50}, {15, -25})},
                    "[@l]"),
        twoTerminal("vdc", "V", "[|PLUS] [|MINUS] dc [@vdc] [@acm:ac %]", {},
                    source({line({{-10, 25}, {10, 25}}), line({{0, 15}, {0, 35}}), line({{-10, -25}, {10, -25}})}), "[@vdc] [@acm]"),
        // a 0 V source in a loop, + toward the loop's input: stb's probe (its element name: the instance's, V-prefixed)
        twoTerminal("iprobe", "V", "[|PLUS] [|MINUS] dc 0", {}, {line({{0, 50}, {0, -50}}), line({{-10, 10}, {0, -5}, {10, 10}})}, ""),
        // a port of an sp analysis: a source behind r ohms, there in every analysis (its open voltage is vdc)
        twoTerminal("port", "V", "[|PLUS] [|MINUS] dc [@vdc] [@acm:ac %] portnum [@num] z0 [@r]", {},
                    source({line({{0, 50}, {0, 30}, {-12, 25}, {12, 15}, {-12, 5}, {12, -5}, {0, -10}, {0, -50}})}), "[@num] [@r]"),
        twoTerminal("idc", "I", "[|PLUS] [|MINUS] dc [@idc] [@acm:ac %]", {},
                    source({line({{0, -30}, {0, 30}}), line({{-10, 15}, {0, 30}, {10, 15}})}), "[@idc] [@acm]"),
    };
    // the time sources, a voltage and a current of each: the card's waveform after its offset and AC
    struct Wave {
        const char *cell, *kind, *card, *value;
    };
    for (const Wave& w : {Wave{"sin", "sin", "sin([@v] [@va] [@freq] [@td] [@theta] [@phase])", "[@va] [@freq]"},
                          Wave{"pulse", "pulse", "pulse([@v1] [@v2] [@td] [@tr] [@tf] [@pw] [@per])", "[@v1] [@v2] [@per]"},
                          Wave{"pwl", "pwl", "pwl([#points])", "pwl"}, Wave{"exp", "exp", "exp([@v1] [@v2] [@td1] [@tau1] [@td2] [@tau2])", "[@v1] [@v2]"},
                          Wave{"am", "am", "am([@vo] [@vmo] [@vma] [@fm] [@fc] [@td])", "[@fc] [@fm]"}, Wave{"fm", "fm", "sffm([@vo] [@va] [@fc] [@mdi] [@fm] [@td])", "[@fc] [@fm]"},
                          Wave{"bit", "bits", "pwl([&])", "[@bits] [@rate]"}})
        for (const bool current : {false, true}) {
            const std::string name = (current ? "i" : "v") + std::string(w.cell), kind = w.kind;
            std::string card = w.card, dc;
            // what an operating point sees: the value at time 0, the simulator's own rule, but for the two that say it
            if (kind == "sin") dc = current ? "dc [@idc] " : "dc [@vdc] ", card.replace(card.find("[@v]"), 4, current ? "[@idc]" : "[@vdc]");
            if (kind == "pulse") dc = "dc [@v1] ";
            const std::string tmpl = "[|PLUS] [|MINUS] " + dc + "[@acm:ac %] " + card;
            Cell c = twoTerminal(name.c_str(), current ? "I" : "V", "", {}, wave(kind, current), w.value);
            c.tmpl = tmpl;
            out.push_back(std::move(c));
        }
    out.push_back(fourTerminal("vcvs", "E", "[|PLUS] [|MINUS] [|NCP] [|NCN] [@gain]", "[@gain]", true, diamond({line({{-8, 20}, {8, 20}}), line({{0, 12}, {0, 28}}), line({{-8, -20}, {8, -20}})})));
    out.push_back(fourTerminal("vccs", "G", "[|PLUS] [|MINUS] [|NCP] [|NCN] [@gm]", "[@gm]", true, diamond({line({{0, 25}, {0, -25}}), line({{-10, -10}, {0, -25}, {10, -10}})})));
    out.push_back(fourTerminal("cccs", "F", "[|PLUS] [|MINUS] [^probe] [@gain]", "[@probe] [@gain]", false, diamond({line({{0, 25}, {0, -25}}), line({{-10, -10}, {0, -25}, {10, -10}})})));
    out.push_back(fourTerminal("ccvs", "H", "[|PLUS] [|MINUS] [^probe] [@rm]", "[@probe] [@rm]", false, diamond({line({{-8, 20}, {8, 20}}), line({{0, 12}, {0, 28}}), line({{-8, -20}, {8, -20}})})));
    out.push_back(fourTerminal("bvsource", "B", "[|PLUS] [|MINUS] v=[=expr]", "v=[@expr]", false, diamond({line({{-10, 0}, {10, 0}})})));
    out.push_back(fourTerminal("bisource", "B", "[|PLUS] [|MINUS] i=[=expr]", "i=[@expr]", false, diamond({line({{0, 25}, {0, -25}}), line({{-10, -10}, {0, -25}, {10, -10}})})));
    const std::vector<oadb::Shape> blade{line({{0, 50}, {0, 25}}), line({{0, -25}, {25, 25}}), line({{0, -25}, {0, -50}}), ellipse({-5, 20}, {5, 30}), ellipse({-5, -30}, {5, -20})};
    out.push_back(fourTerminal("sw", "S", "[|PLUS] [|MINUS] [|NCP] [|NCN] sw_[$]\n.model sw_[$] sw vt=[@vt] vh=[@vh] ron=[@ron] roff=[@roff]", "[@vt]", true, blade));
    out.push_back(fourTerminal("isw", "W", "[|PLUS] [|MINUS] [^probe] sw_[$]\n.model sw_[$] csw it=[@it] ih=[@ih] ron=[@ron] roff=[@roff]", "[@probe] [@it]", false, blade));
    {  // two inductors, side by side, their dotted ends up
        Cell c{"mutual", "L", "[|P1] [|N1] [@l1]\nL[*]_2 [|P2] [|N2] [@l2]\nK[*] [*] L[*]_2 [@k]", "L",
               {pin("P1", "inputOutput", {-100, 100}), pin("N1", "inputOutput", {-100, -100}), pin("P2", "inputOutput", {100, 100}), pin("N2", "inputOutput", {100, -100})},
               {label({-30, 110}, "[@instanceName]"), label({-30, -110}, "[@l1] [@l2] [@k]", "upperLeft"), line({{-5, 50}, {-5, -50}}), line({{5, 50}, {5, -50}}),
                ellipse({-62, 58}, {-52, 68}), ellipse({52, 58}, {62, 68})},
               {}, {}, {}};
        for (const int x : {-1, 1}) {
            for (int y = 25; y >= -50; y -= 25) c.shapes.push_back(ellipse({x * 40 - 12, y}, {x * 40 + 12, y + 25}));
            c.shapes.push_back(line({{x * 100, 100}, {x * 40, 100}, {x * 40, 50}}, "pin")), c.shapes.push_back(line({{x * 100, -100}, {x * 40, -100}, {x * 40, -50}}, "pin"));
        }
        out.push_back(std::move(c));
    }
    {
        Cell c{"tline", "T", "[|P1] [|N1] [|P2] [|N2] z0=[@z0] td=[@td]", "T",
               {pin("P1", "inputOutput", {-200, 50}), pin("N1", "inputOutput", {-200, -50}), pin("P2", "inputOutput", {200, 50}), pin("N2", "inputOutput", {200, -50})},
               {{0, "rect", "device", {{-100, -60}, {100, 60}}, "", ""}, label({-100, 75}, "[@instanceName]"), label({-100, -75}, "[@z0] [@td]", "upperLeft"), line({{-70, 0}, {70, 0}})},
               {}, {}, {}};
        for (const int x : {-1, 1})
            for (const int y : {-50, 50}) c.shapes.push_back(line({{x * 200, y}, {x * 100, y}}, "pin"));
        out.push_back(std::move(c));
    }
    // each one's standard values and its form, from the one table of them
    for (Cell& c : out)
        if (const sim::Part* p = sim::part(c.name)) {
            for (const auto& x : p->parameters)
                if (*x.standard) c.params[x.name] = x.standard;
            if (!p->parameters.empty()) c.form = sim::partForm(*p);
        }
    return out;
}

// a MOS: D on top, S below, G left, B right; the source has the arrow (the way its current goes), p the gate's bubble
Cell mos(const std::string& name, bool p, const std::string& model, QJsonArray models, const char* length = "0.13u") {
    Cell c{name, "X", "[|D] [|G] [|S] [|B] " + model + " w=[@w] l=[@l] ng=[@ng] m=[@m] mm_ok={mc_mismatch}", "M",
           {pin("D", "inputOutput", {0, 100}), pin("G", "input", {-100, 0}), pin("S", "inputOutput", {0, -100}), pin("B", "inputOutput", {100, 0})},
           {line({{-40, -40}, {-40, 40}}), line({{-20, -50}, {-20, 50}}), line({{-20, 40}, {0, 40}, {0, 100}}, "pin"),
            line({{-20, -40}, {0, -40}, {0, -100}}, "pin"), line({{-20, 0}, {100, 0}}, "pin"), label({30, 50}, "[@instanceName]"),
            label({30, -50}, "[@w] [@l]", "upperLeft")},
           {{"w", "1u"}, {"l", length}, {"ng", "1"}, {"m", "1"}},
           std::move(models)};
    c.shapes.push_back(p ? line({{4, -30}, {-18, -40}, {4, -50}}) : line({{-22, -30}, {0, -40}, {-22, -50}}));
    if (p) {
        c.shapes.push_back(ellipse({-56, -8}, {-40, 8}));
        c.shapes.push_back(line({{-100, 0}, {-56, 0}}, "pin"));
    } else {
        c.shapes.push_back(line({{-100, 0}, {-40, 0}}, "pin"));
    }
    return c;
}

const std::vector<std::string> kMosSections = {"mos_tt", "mos_ss", "mos_ff", "mos_sf", "mos_fs", "mos_tt_stat", "mos_tt_mismatch", "mos_ss_mismatch", "mos_ff_mismatch"};

// OpenVLSI's MOS corner file over the PDK's cornerMOS<kind>.lib: each of its sections, and mos_tt_stat_mismatch, which
// IHP does not ship: its process statistics (mos_tt_stat) with the mismatch model (mos_tt_mismatch's), so one
// Monte Carlo run varies both
void writeMosCorners(const fs::path& models, const std::string& kind, const fs::path& out) {
    const fs::path corner = models / ("cornerMOS" + kind + ".lib");
    std::ifstream in(corner);
    std::vector<std::string> stat;
    bool inside = false, found = false;
    for (std::string l; std::getline(in, l);) {
        std::string t = l;
        t.erase(0, t.find_first_not_of(" \t"));
        std::string up = t;
        for (auto& c : up) c = (char)std::toupper((unsigned char)c);
        if (up.rfind(".LIB MOS_TT_STAT", 0) == 0 && up.find_first_not_of(" \t\r", 16) == std::string::npos) { inside = found = true; continue; }
        if (inside && up.rfind(".ENDL", 0) == 0) break;
        if (!inside) continue;
        if (up.rfind(".INCLUDE", 0) == 0) {  // relative to the PDK's file; the plain MOS model becomes the mismatch pair
            std::string f = t.substr(8);
            f.erase(0, f.find_first_not_of(" \t\"'"));
            f.erase(f.find_last_not_of(" \t\r\"'") + 1);
            const std::string plain = "sg13g2_mos" + kind + "_mod.lib";
            if (f == plain) {
                stat.push_back(".include \"" + (models / ("sg13g2_mos" + kind + "_mismatch.lib")).string() + "\"");
                stat.push_back(".include \"" + (models / ("sg13g2_mos" + kind + "_mod_mismatch.lib")).string() + "\"");
            } else {
                stat.push_back(".include \"" + (models / f).string() + "\"");
            }
            continue;
        }
        stat.push_back(l);
    }
    if (!found || stat.empty()) throw std::invalid_argument("pdk_install: " + corner.string() + " has no mos_tt_stat section");
    std::ofstream o(out);
    o << "* OpenVLSI: SG13G2 " << kind << " MOS corners, over " << corner.string() << "\n"
      << "* mos_tt_stat_mismatch: the process statistics of mos_tt_stat with the mismatch model (one Monte Carlo run, both)\n";
    for (const auto& sec : kMosSections) o << ".LIB " << sec << "\n.lib \"" << corner.string() << "\" " << sec << "\n.ENDL " << sec << "\n";
    o << ".LIB mos_tt_stat_mismatch\n";
    for (const auto& l : stat) o << l << "\n";
    o << ".ENDL mos_tt_stat_mismatch\n";
    if (!o.flush()) throw std::runtime_error("pdk_install: cannot write " + out.string());
}

std::vector<Cell> sg13g2(const fs::path& models, const std::string& osdi, const fs::path& lv, const fs::path& hv) {
    auto m = [&](const char* file, const char* section) { return QJsonObject{{"file", QString::fromStdString((models / file).string())}, {"section", section}}; };
    auto own = [](const fs::path& f) { return QJsonObject{{"file", QString::fromStdString(f.string())}, {"section", "mos_tt"}}; };
    const QJsonObject psp{{"file", QString::fromStdString(osdi)}};
    std::vector<Cell> out = {mos("sg13_lv_nmos", false, "sg13_lv_nmos", {psp, own(lv)}), mos("sg13_lv_pmos", true, "sg13_lv_pmos", {psp, own(lv)}),
                             mos("sg13_hv_nmos", false, "sg13_hv_nmos", {psp, own(hv)}, "0.45u"),  // the least of Gat.a3, Gat.a4
                             mos("sg13_hv_pmos", true, "sg13_hv_pmos", {psp, own(hv)}, "0.40u")};
    for (const char* r : {"rsil", "rppd", "rhigh"}) {
        Cell c = twoTerminal(r, "X", "", {{"w", "0.5u"}, {"l", "0.5u"}, {"m", "1"}},
                             {{0, "rect", "device", {{-20, -50}, {20, 50}}, "", ""}, line({{20, 0}, {100, 0}}, "pin")}, "[@w] [@l]");
        c.tmpl = std::string("[|PLUS] [|MINUS] [|B] ") + r + " w=[@w] l=[@l] m=[@m] mm_ok={mc_mismatch}";
        c.instPrefix = "R";
        c.pins.push_back(pin("B", "inputOutput", {100, 0}));
        // The resistor cards are r3_cmc's, a compiled model too: the one beside the transistors', when it is there. Without it a
        // resistor still netlists, and a simulation says which model is not loaded.
        const fs::path r3 = fs::path(osdi).parent_path() / "r3_cmc.osdi";
        c.models = {m("cornerRES.lib", "res_typ")};
        if (fs::is_regular_file(r3)) c.models.insert(c.models.begin(), QJsonObject{{"file", QString::fromStdString(r3.string())}});
        out.push_back(c);
    }
    Cell cap = twoTerminal("cap_cmim", "X", "[|PLUS] [|MINUS] cap_cmim w=[@w] l=[@l] mm_ok={mc_mismatch}", {{"w", "7u"}, {"l", "7u"}},
                           {line({{-40, 10}, {40, 10}}), line({{-40, -10}, {40, -10}}), line({{0, 50}, {0, 10}}), line({{0, -10}, {0, -50}})},
                           "[@w] [@l]");
    cap.instPrefix = "C";
    cap.models = {m("cornerCAP.lib", "cap_typ")};
    out.push_back(cap);
    return out;
}

// The FinFET and GAA PDKs OpenROAD supports (BSIM-CMG LEVEL 72 VERSION 107 cards, run on bsimcmg107.osdi): ASAP7's fins,
// ASAP5's nanowires. Their cards ship as one file per corner; OpenVLSI's <pdk>.lib makes each corner a section (tt, ss,
// ...), so a primitive names the tt section and an ADE corner swaps it, as with SG13G2.
struct FinPdk {
    const char* name;
    std::vector<std::pair<std::string, std::string>> corners;  // section, the PDK's model file under models/hspice
    const char* length;                                       // the drawn L a cell defaults to
};
const FinPdk& finPdk(const std::string& name) {
    static const FinPdk asap7{"asap7", {{"tt", "7nm_TT_160803.pm"}, {"ss", "7nm_SS_160803.pm"}, {"ff", "7nm_FF_160803.pm"}}, "20n"},
        asap5{"asap5", {{"tt", "asap5_tt.pm"}, {"ss", "asap5_ss.pm"}, {"ff", "asap5_ff.pm"}, {"fs", "asap5_fs.pm"}, {"sf", "asap5_sf.pm"}}, "14n"};
    return name == "asap7" ? asap7 : asap5;
}

// nmos / pmos x slvt / lvt / rvt / sram: the card's own MOSFET (an M primitive), NFIN fins of drawn length L
std::vector<Cell> finfets(const FinPdk& pdk, const std::string& osdi, const fs::path& lib) {
    std::vector<Cell> out;
    for (const char* t : {"nmos", "pmos"})
        for (const char* vt : {"slvt", "lvt", "rvt", "sram"}) {
            const std::string name = std::string(t) + "_" + vt;
            Cell c = mos(name, t[0] == 'p', name, {QJsonObject{{"file", QString::fromStdString(osdi)}},
                                                  QJsonObject{{"file", QString::fromStdString(lib.string())}, {"section", "tt"}}});
            c.prefix = "M";
            c.tmpl = "[|D] [|G] [|S] [|B] " + name + " nfin=[@nfin] l=[@l] m=[@m]";
            c.params = {{"nfin", "2"}, {"l", pdk.length}, {"m", "1"}};
            for (auto& sh : c.shapes) if (sh.text == "[@w] [@l]") sh.text = "nfin=[@nfin] [@l]";
            out.push_back(c);
        }
    return out;
}

void writeFinCorners(const FinPdk& pdk, const fs::path& models, const fs::path& out) {
    std::ofstream o(out);
    o << "* OpenVLSI: " << pdk.name << " corners over " << models.string() << " (BSIM-CMG LEVEL 72 VERSION 107 cards)\n";
    for (const auto& [sec, file] : pdk.corners) o << ".LIB " << sec << "\n.include \"" << (models / file).string() << "\"\n.ENDL " << sec << "\n";
    if (!o.flush()) throw std::runtime_error("pdk_install: cannot write " + out.string());
}

// there: a library that is there already gets the cells it lacks
QString install(Context& c, const std::string& name, const std::vector<Cell>& cells, const QJsonObject& globals, oadb::Library* there = nullptr) {
    const layout::Tech* tech = layout::findTech(name);  // the kit of that process says the limits of its devices
    const fs::path path = fs::path(c.workspace.file()).parent_path() / (name + ".oalib");
    oadb::Library& l = there ? *there : c.workspace.createLibrary(name, path.string());
    l.change("install " + name, [&] {
        for (const Cell& cell : cells) {
            l.createCell(cell.name);
            l.createView(cell.name, "symbol", "symbol");
            for (const auto& p : cell.pins) l.addPin(cell.name, "symbol", p);
            for (const auto& s : cell.shapes) l.addShape(cell.name, "symbol", s);
            QJsonObject spice{{"prefix", QString::fromStdString(cell.prefix)}, {"template", QString::fromStdString(cell.tmpl)}};
            if (!cell.models.isEmpty()) spice["models"] = cell.models;
            if (!globals.isEmpty()) spice["globals"] = globals;
            auto json = [](const QJsonValue& v) {
                const QByteArray a = QJsonDocument(QJsonArray{v}).toJson(QJsonDocument::Compact);
                return a.mid(1, a.size() - 2).toStdString();
            };
            l.setCellProp(cell.name, "spice", json(spice));
            l.setCellProp(cell.name, "params", json(cell.params));
            if (const QJsonObject form = tech ? kitForm(*tech, cell.name, cell.params) : QJsonObject(); !form.isEmpty()) l.setCellProp(cell.name, "form", json(form));
            l.setCellProp(cell.name, "instNamePrefix", json(QString::fromStdString(cell.instPrefix)));
            if (!cell.form.isEmpty()) l.setCellProp(cell.name, "form", json(cell.form));
        }
    });
    return QString::fromStdString(name);
}

// A kit's devices as cells to place: a symbol by what each one is, its parameters, its line in a netlist
// given: the folders of $MODELS and $OSDI. base: the workspace's folder, for what is made from a kit's models: those in Verilog-A compiled, and a file
// of the kit's that names those folders, with their names in it
std::vector<Cell> kitCells(const kit::Kit& k, const layout::Tech& t, const std::map<std::string, std::string>& given, const fs::path& base) {
    const auto filled = [&](std::string text) {
        for (const auto& [name, param] : {std::pair{"$MODELS", "models"}, {"$OSDI", "osdi"}}) {
            for (size_t n = text.find(name); n != std::string::npos; n = text.find(name, n)) {
                const std::string& folder = given.at(param);
                if (folder.empty())
                    throw std::invalid_argument("the kit " + k.name + "'s models are not all in it: give " + param + ", the folder of " +
                                                (std::string(param) == "osdi" ? "the compiled models (.osdi files)" : t.modelsFrom.empty() ? "the process's model files" : "the model files of " + t.modelsFrom));
                text.replace(n, std::string(name).size(), folder);
                n += folder.size();
            }
        }
        return text;
    };
    const auto there = [&](const std::string& file) {
        if (!fs::is_regular_file(file)) throw std::invalid_argument("the kit " + k.name + "'s models need " + file + ", which is not there");
        return file;
    };
    QJsonArray models;
    for (const auto& [file, section] : t.models) {
        std::string at = file[0] == '$' ? there(filled(file)) : kit::path(k, file);
        QJsonObject m;
        if (fs::path(file).extension() == ".va") {
            try {
                at = sim::compileVerilogAFile(at, (base / "veriloga" / ("kit_" + k.name)).string());
            } catch (const std::exception& e) {
                throw std::invalid_argument("the kit " + k.name + "'s model " + file + " does not compile: " + e.what());
            }
        } else if (const std::string text = file[0] == '$' ? "" : kit::text(k, file); at.empty() || text.find("$MODELS") != std::string::npos || text.find("$OSDI") != std::string::npos) {
            const std::string whole = filled(text);
            // every file it reads of those folders, before a simulation finds one missing
            static const std::regex read(R"re((?:^|\n)[ \t]*\.(?:include|inc|lib)[ \t]+["']([^"'\n]+)["'])re", std::regex::icase);
            for (std::sregex_iterator i(whole.begin(), whole.end(), read), end; i != end; ++i)
                if (fs::path((*i)[1].str()).is_absolute()) there((*i)[1]);
            const fs::path made = base / "models" / ("kit_" + k.name) / fs::path(file).filename();
            fs::create_directories(made.parent_path());
            std::ofstream out(made, std::ios::binary);
            out << whole;
            if (!out.flush()) throw std::runtime_error("cannot write " + made.string());
            at = made.string();
        }
        m["file"] = QString::fromStdString(at);
        if (!section.empty()) m["section"] = QString::fromStdString(section);
        models.append(m);
    }
    std::vector<Cell> out;
    for (const auto& d : t.devices) {
        Cell c;
        const auto has = [&](const char* p) { return std::find(d.pins.begin(), d.pins.end(), p) != d.pins.end(); };
        if (d.make == "transistor" || (d.pins.size() <= 4 && has("D") && has("G") && has("S"))) {
            c = mos(d.name, d.p, d.name, models);
            c.pins.erase(std::remove_if(c.pins.begin(), c.pins.end(), [&](const oadb::Pin& p) { return !has(p.name.c_str()); }), c.pins.end());
            if (!has("B")) c.shapes.erase(std::remove_if(c.shapes.begin(), c.shapes.end(), [](const oadb::Shape& s) { return s.points == std::vector<Point>{{-20, 0}, {100, 0}}; }), c.shapes.end());
        } else if (d.pins.size() == 2 && has("PLUS") && has("MINUS")) {
            c = twoTerminal(d.name.c_str(), "X", "", {},
                            d.make == "capacitor" ? std::vector<oadb::Shape>{line({{-40, 10}, {40, 10}}), line({{-40, -10}, {40, -10}}), line({{0, 50}, {0, 10}}), line({{0, -10}, {0, -50}})}
                                                  : std::vector<oadb::Shape>{{0, "rect", "device", {{-20, -50}, {20, 50}}, "", ""}}, "");
            c.instPrefix = d.make == "capacitor" ? "C" : "R", c.models = models;
        } else {  // a box, its pins down the two sides
            const int rows = int(d.pins.size() + 1) / 2, h = 100 * std::max(1, rows);
            c.name = d.name, c.instPrefix = "X", c.models = models;
            for (size_t n = 0; n < d.pins.size(); ++n) {
                const bool right = int(n) >= rows;
                const int y = h / 2 - 50 - 100 * (int(n) - (right ? rows : 0)), x = right ? 200 : -200;
                c.pins.push_back(pin(d.pins[n].c_str(), "inputOutput", {x, y}));
                c.shapes.push_back(line({{x, y}, {right ? 100 : -100, y}}, "pin"));
                c.shapes.push_back({0, "label", "annotate", {{right ? 90 : -90, y}}, d.pins[n], right ? "centerRight" : "centerLeft"});
            }
            c.shapes.push_back({0, "rect", "device", {{-100, -h / 2}, {100, h / 2}}, "", ""});
            c.shapes.push_back(label({-100, h / 2 + 15}, "[@instanceName]"));
        }
        // its size under its name, as the schematic has it
        std::string shown;
        QJsonObject params;
        for (const auto& [key, value] : d.params) {
            params[QString::fromStdString(key)] = QString::fromStdString(value);
            if (key != "m" && key != "ng" && shown.size() < 24) shown += (shown.empty() ? "[@" : " [@") + key + "]";
        }
        c.shapes.erase(std::remove_if(c.shapes.begin(), c.shapes.end(), [](const oadb::Shape& s) { return s.text == "[@w] [@l]"; }), c.shapes.end());
        if (!shown.empty()) c.shapes.push_back(label({c.pins.empty() || c.pins.back().at.x < 200 ? 30 : -100, -50}, shown.c_str(), "upperLeft"));
        c.params = params, c.prefix = d.prefix, c.tmpl = d.netlist;
        out.push_back(c);
    }
    return out;
}

// analogLib, unless an earlier pdk_install made it (a workspace with SG13G2 and a FinFET PDK shares one)
QJsonArray withAnalogLib(Context& c) {
    const auto libs = c.workspace.libraries();
    if (std::find(libs.begin(), libs.end(), "analogLib") == libs.end()) return {install(c, "analogLib", analogLib(), {})};
    // one made before some of these parts were: what it lacks is added, what is there stays
    oadb::Library& l = c.workspace.library("analogLib");
    const auto had = l.cells();
    std::vector<Cell> missing = analogLib();
    const auto json = [](const QJsonValue& v) {
        const QByteArray a = QJsonDocument(QJsonArray{v}).toJson(QJsonDocument::Compact);
        return a.mid(1, a.size() - 2).toStdString();
    };
    // its sine source had no delay, damping or phase: a netlist would leave them out though its form now asks for them
    l.change("bring analogLib up to date", [&] {
        for (const Cell& cell : missing) {
            if (std::find(had.begin(), had.end(), cell.name) == had.end()) continue;
            const QJsonObject spice = QJsonDocument::fromJson(QByteArray::fromStdString(l.cellProp(cell.name, "spice").value_or("{}"))).object();
            if (cell.name == "vsin" && spice["template"] == "[|PLUS] [|MINUS] dc [@vdc] [@acm:ac %] sin([@vdc] [@va] [@freq])") {
                l.setCellProp(cell.name, "spice", json(QJsonObject{{"prefix", "V"}, {"template", QString::fromStdString(cell.tmpl)}}));
                l.setCellProp(cell.name, "params", json(cell.params));
            }
            if (!cell.form.isEmpty() && !l.cellProp(cell.name, "form")) l.setCellProp(cell.name, "form", json(cell.form));
        }
    });
    missing.erase(std::remove_if(missing.begin(), missing.end(), [&](const Cell& x) { return std::find(had.begin(), had.end(), x.name) != had.end(); }), missing.end());
    if (!missing.empty()) install(c, "analogLib", missing, {}, &l);
    return {};
}

// A CDL file's subcircuits: name, ports in order, the directions its *.PININFO gives, and its element lines
struct CdlCell {
    std::string name, text;
    std::vector<std::string> ports;
    std::map<std::string, char> dirs;          // I, O, B
    std::vector<std::vector<std::string>> lines;  // each element, in words
};

std::vector<CdlCell> readCdl(const fs::path& file) {
    std::ifstream in(file);
    if (!in) throw std::invalid_argument("cannot read " + file.string());
    std::vector<std::string> logical;
    for (std::string line; std::getline(in, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (!line.empty() && line[0] == '+' && !logical.empty()) logical.back() += " " + line.substr(1);
        else logical.push_back(line);
    }
    std::vector<CdlCell> out;
    CdlCell* at = nullptr;
    for (const auto& line : logical) {
        std::istringstream w(line);
        std::vector<std::string> words;
        for (std::string x; w >> x;) words.push_back(x);
        if (words.empty()) continue;
        std::string head = words[0];
        for (auto& ch : head) ch = (char)std::toupper((unsigned char)ch);
        if (head == ".SUBCKT" && words.size() >= 2) {
            out.push_back({words[1], "", {}, {}, {}});
            at = &out.back();
            for (size_t k = 2; k < words.size(); ++k)
                if (words[k].find('=') == std::string::npos) at->ports.push_back(words[k]);
        }
        if (!at) continue;
        at->text += line + "\n";
        if (head == "*.PININFO") {
            for (size_t k = 1; k < words.size(); ++k) {
                const auto colon = words[k].rfind(':');
                if (colon != std::string::npos && colon + 1 < words[k].size()) at->dirs[words[k].substr(0, colon)] = (char)std::toupper((unsigned char)words[k][colon + 1]);
            }
        } else if (head == ".ENDS") {
            at = nullptr;
        } else if (head[0] != '*' && head[0] != '.') {
            at->lines.push_back(words);
        }
    }
    return out;
}

// A supply by its name: 1 a power, -1 a ground, 0 neither
int supplyOf(std::string up) {
    for (auto& ch : up) ch = (char)std::toupper((unsigned char)ch);
    if (up.find("VSS") != std::string::npos || up.find("GND") != std::string::npos || up == "VNB") return -1;
    return up.find("VDD") != std::string::npos || up.find("VCC") != std::string::npos || up == "VPWR" || up == "VPB" ? 1 : 0;
}

// A cell's symbol from its ports: inputs on the left, outputs on the right, its supplies (B ports named like one) on top and
// below, other bidirectional ports on the right under the outputs. A bus's ports, d[0] to d[31], are one pin d[31:0]
Cell portSymbol(const CdlCell& given) {
    CdlCell cdl;
    cdl.name = given.name;
    struct Bus { int low, high; size_t bits = 0; char dir; bool alike = true; };
    std::map<std::string, Bus> buses;
    static const std::regex bit(R"((.+)\[(\d{1,5})\])");
    const auto dirOf = [&](const std::string& p) { const auto d = given.dirs.find(p); return d == given.dirs.end() ? 'B' : d->second; };
    std::smatch m;
    for (const auto& p : given.ports)
        if (std::regex_match(p, m, bit)) {
            const int n = std::stoi(m[2]);
            Bus& b = buses.try_emplace(m[1], Bus{n, n, 0, dirOf(p)}).first->second;
            b.low = std::min(b.low, n), b.high = std::max(b.high, n), ++b.bits;
            b.alike = b.alike && b.dir == dirOf(p);
        }
    for (const auto& p : given.ports) {
        std::string name = p;
        if (std::regex_match(p, m, bit))  // whole, and one way: else its bits stay pins of their own
            if (const Bus& b = buses.at(m[1]); b.alike && b.bits > 1 && b.bits == size_t(b.high - b.low + 1)) name = m[1].str() + "[" + std::to_string(b.high) + ":" + std::to_string(b.low) + "]";
        if (std::find(cdl.ports.begin(), cdl.ports.end(), name) != cdl.ports.end()) continue;
        cdl.ports.push_back(name);
        cdl.dirs[name] = dirOf(p);
    }
    std::vector<std::string> left, right, top, bottom;
    for (const auto& p : cdl.ports) {
        const auto d = cdl.dirs.find(p);
        const bool named = p == "VPWR" || p == "VGND" || p == "VPB" || p == "VNB";  // which SkyWater's netlists call inputs
        const char dir = d == cdl.dirs.end() || named ? 'B' : d->second;
        const bool ground = supplyOf(p) < 0, power = supplyOf(p) > 0;
        if (dir == 'I') left.push_back(p);
        else if (dir == 'O') right.push_back(p);
        else if (power) top.push_back(p);
        else if (ground) bottom.push_back(p);
        else right.push_back(p);
    }
    const int64_t rows = (int64_t)std::max<size_t>({left.size(), right.size(), 1});
    const int64_t half = std::max<int64_t>(100, rows * 50), w = std::max<int64_t>(200, (int64_t)std::max(top.size(), bottom.size()) * 100 + 100);
    Cell c{cdl.name, "X", "", "X", {}, {}, {}, {}};
    c.shapes.push_back({0, "rect", "device", {{-w / 2, -half}, {w / 2, half}}, "", ""});
    const auto side = [&](const std::vector<std::string>& ps, int64_t x, int64_t lead) {
        for (size_t k = 0; k < ps.size(); ++k) {
            const int64_t y = half - 50 - (int64_t)k * 100 + (rows - (int64_t)ps.size()) * 0;
            const char* dir = cdl.dirs.count(ps[k]) && cdl.dirs.at(ps[k]) == 'I' ? "input" : cdl.dirs.count(ps[k]) && cdl.dirs.at(ps[k]) == 'O' ? "output" : "inputOutput";
            c.pins.push_back({0, ps[k], dir, {x + lead, y}});
            c.shapes.push_back(line({{x, y}, {x + lead, y}}, "pin"));
            c.shapes.push_back(label({x + (lead < 0 ? 10 : -10), y}, ps[k].c_str(), lead < 0 ? "centerLeft" : "centerRight"));
        }
    };
    side(left, -w / 2, -100);
    side(right, w / 2, 100);
    const auto rail = [&](const std::vector<std::string>& ps, int64_t y, int64_t lead) {
        for (size_t k = 0; k < ps.size(); ++k) {
            const int64_t x = -w / 2 + 100 + (int64_t)k * 100;
            c.pins.push_back({0, ps[k], "inputOutput", {x, y + lead}});
            c.shapes.push_back(line({{x, y}, {x, y + lead}}, "pin"));
        }
    };
    rail(top, half, 100);
    rail(bottom, -half, -100);
    c.shapes.push_back(label({-w / 2, half + 20}, "[@instanceName]"));
    c.shapes.push_back(label({-w / 2, -half - 20}, "[@cellName]", "upperLeft"));
    return c;
}

// The cells' netlist for simulation: each transistor as its process's device has it in a netlist (as a schematic's would be), what the kit says models
// define or are left out for so, a cell with anything else in it with no netlist. models: those the devices need, added to. Returns the cells it could write.
// ponytail: diodes are left out (reverse biased: their capacitance alone), an IO cell's ESD ones too, so a pad simulates without its protection's.
std::set<std::string> writeSimNetlist(oadb::Workspace& ws, const layout::Tech& tech, const flow::CellSet& set, const std::vector<CdlCell>& cells, const fs::path& out, QJsonArray& models, QJsonObject& globals,
                                      const std::set<std::string>* only = nullptr) {
    const auto in = [](const std::vector<std::string>& list, const std::string& x) { return std::find(list.begin(), list.end(), x) != list.end(); };
    const auto needs = [&](const std::string& lib, const std::string& cell) {
        const QJsonObject spice = QJsonDocument::fromJson(QByteArray::fromStdString("[" + ws.library(lib).cellProp(cell, "spice").value_or("{}") + "]")).array()[0].toObject();
        for (const auto& m : spice["models"].toArray())
            if (!models.contains(m)) models.append(m);
        const QJsonObject g = spice["globals"].toObject();
        for (auto it = g.begin(); it != g.end(); ++it) globals[it.key()] = it.value();
    };
    // Its transistors' lines, each with its device; where one is of no device here, the whole is not a process's cells this workspace can simulate
    std::set<std::pair<std::string, std::string>> used;
    const auto transistor = [&](const std::vector<std::string>& w, const std::string& who) {
        std::pair<std::string, std::string> device;
        const std::string line = cdlSimulated(ws, tech, set.keeps, w, {w[1], w[2], w[3], w[4]}, who, &device);
        used.insert(device);
        return line;
    };
    const auto placedBy = [](const std::vector<std::string>& w) {
        for (size_t k = w.size(); k-- > 1;)
            if (w[k].find('=') == std::string::npos) return w[k];
        return std::string();
    };
    std::map<std::string, bool> ok;
    std::function<bool(const CdlCell&)> simulable = [&](const CdlCell& c) {
        if (const auto it = ok.find(c.name); it != ok.end()) return it->second;
        ok[c.name] = false;  // a loop is not simulable
        bool good = true;
        for (const auto& w : c.lines) {
            const char e = (char)std::toupper((unsigned char)w[0][0]);
            if (e == 'M') {
                good = good && w.size() >= 6;
                // Pads are placed and compared by their pins: one with a transistor this workspace has no device for (a kit's 3.3 V ones) comes without a netlist
                if (good && set.blackBox) try { transistor(w, c.name); } catch (const std::exception&) { good = false; }
            }
            else if (e == 'D') good = good && w.size() >= 4 && in(set.leavesOut, w[3]);
            else if (e == 'R') good = good && w.size() == 4 && w[3] == "0";  // a wire by two names
            else if (e == 'X') {
                const std::string sub = placedBy(w);
                if (in(set.asIs, sub)) continue;
                const auto child = std::find_if(cells.begin(), cells.end(), [&](const CdlCell& x) { return x.name == sub; });
                good = good && child != cells.end() && simulable(*child);
            } else good = false;
        }
        return ok[c.name] = good;
    };
    std::ofstream o(out);
    o << "* OpenVLSI: " << out.filename().string() << ", the cells' transistors through the device library's subcircuits\n";
    if (!only)
        for (const auto& g : set.globals) o << ".global " << g << "\n";
    std::set<std::string> written;
    for (const auto& c : cells) {
        if (!simulable(c) || (only && !only->count(c.name))) continue;
        o << ".subckt " << c.name;
        for (const auto& p : c.ports) o << " " << p;
        o << "\n";
        for (const auto& w : c.lines) {
            const char e = (char)std::toupper((unsigned char)w[0][0]);
            if (e == 'D') continue;
            if (e == 'M') { o << transistor(w, c.name) << "\n"; continue; }
            o << w[0];
            for (size_t k = 1; k < w.size(); ++k) o << " " << w[k];
            o << "\n";
        }
        o << ".ends " << c.name << "\n";
        written.insert(c.name);
    }
    if (!o.flush()) throw std::runtime_error("cannot write " + out.string());
    for (const auto& [lib, cell] : used) needs(lib, cell);
    if (!set.asIs.empty() && !used.empty())  // what defines them is among the device library's models, whichever
        for (const auto& cell : ws.library(used.begin()->first).cells()) needs(used.begin()->first, cell);
    return written;
}

}  // namespace

QString q(const std::string& text) { return QString::fromStdString(text); }

// A JSON value as a cell property holds it
// Each macro's pins in a LEF file, as an abstract for LVS: per pin its metal rectangles on the process's GDS layers, in database units
// (dbuPerMicron). A layer the process does not name is refused.
std::map<std::string, QJsonArray> lefAbstracts(const fs::path& file, const layout::Tech& tech, double dbuPerMicron) {
    std::ifstream in(file);
    if (!in) throw std::runtime_error("cannot read " + file.string());
    std::map<std::string, QJsonArray> out;
    std::string word, macro, pin, layerName;
    int layer = -1;
    QJsonArray rects;
    const auto flush = [&] {
        if (!pin.empty() && !rects.isEmpty()) out[macro].append(QJsonObject{{"name", QString::fromStdString(pin)}, {"layer", layer}, {"rects", rects}});
        rects = QJsonArray{};
    };
    bool inPort = false;
    while (in >> word) {
        if (word == "MACRO") { in >> macro; pin.clear(); }
        else if (word == "PIN" && !macro.empty()) { flush(); in >> pin; layer = -1; }
        else if (word == "PORT") inPort = true;
        else if (word == "END") {
            std::string what;
            std::getline(in, what);
            if (inPort && what.find_first_not_of(" \t;\r") == std::string::npos) { flush(); inPort = false; }  // END of a PORT
            else if (!pin.empty() && what.find(pin) != std::string::npos) { flush(); pin.clear(); }
        } else if (word == "LAYER" && inPort) {
            flush();
            in >> layerName;
            const auto it = std::find_if(tech.layers.begin(), tech.layers.end(), [&](const layout::TechLayer& l) { return l.name == layerName && l.datatype == 0; });
            if (it == tech.layers.end()) throw std::runtime_error(file.string() + ": layer " + layerName + " is no layer of " + tech.name);
            layer = it->layer;
        } else if (word == "RECT" && inPort && layer >= 0) {
            double x0, y0, x1, y1;
            in >> x0 >> y0 >> x1 >> y1;
            rects.append(QJsonArray{std::llround(x0 * dbuPerMicron), std::llround(y0 * dbuPerMicron), std::llround(x1 * dbuPerMicron), std::llround(y1 * dbuPerMicron)});
        }
    }
    return out;
}

std::string propText(const QJsonValue& v) {
    const QByteArray b = QJsonDocument(QJsonArray{v}).toJson(QJsonDocument::Compact);
    return b.mid(1, b.size() - 2).toStdString();
}

// A Verilog netlist's ports of a module, bit by bit as CDL names them (req_msg[3]): I, O or B
std::map<std::string, char> verilogDirections(const fs::path& file) {
    std::ifstream in(file);
    if (!in) throw std::runtime_error("cannot read " + file.string());
    static const QRegularExpression decl(R"(^\s*(input|output|inout)\s*(?:\[\s*(\d+)\s*:\s*(\d+)\s*\])?\s*([A-Za-z_][\w$]*)\s*;)");
    std::map<std::string, char> out;
    for (std::string line; std::getline(in, line);) {
        const auto m = decl.match(QString::fromStdString(line));
        if (!m.hasMatch()) continue;
        const char d = m.captured(1) == "input" ? 'I' : m.captured(1) == "output" ? 'O' : 'B';
        const std::string name = m.captured(4).toStdString();
        if (m.captured(2).isEmpty()) {
            out[name] = d;
            continue;
        }
        const int hi = m.captured(2).toInt(), lo = m.captured(3).toInt();
        for (int b = std::min(hi, lo); b <= std::max(hi, lo); ++b) out[name + "[" + std::to_string(b) + "]"] = d;
    }
    return out;
}


// The process a chip's library is attached to
const layout::Tech& chipTech(const oadb::Library& l, const std::string& lib) {
    const auto of = l.libraryProp("tech");
    const layout::Tech* t = of ? layout::findTech(QJsonDocument::fromJson(QByteArray::fromStdString("[" + *of + "]")).array().at(0).toString().toStdString()) : nullptr;
    if (!t) throw std::invalid_argument("the library " + lib + " is attached to no process there is a kit of (layout_tech_set)");
    return *t;
}

namespace {

// Subcircuits of a CDL or SPICE file as cells of a library, each a schematic whose devices are the workspace's own cells, and a symbol of its ports
QJsonObject importNetlist(Context& c, oadb::Library& into, const fs::path& file, const std::set<std::string>& only) {
    const auto lower = [](std::string t) {
        for (auto& ch : t) ch = (char)std::tolower((unsigned char)ch);
        return t;
    };
    std::set<std::string> globals;  // .GLOBAL, wherever it stands
    {
        std::ifstream in(file);
        for (std::string line; std::getline(in, line);)
            if (lower(line.substr(0, 7)) == ".global") {
                std::istringstream words(line.substr(7));
                for (std::string w; words >> w;) globals.insert(w.back() == '!' ? w.substr(0, w.size() - 1) : w);
            }
    }
    std::vector<CdlCell> cells;
    for (auto& cell : readCdl(file)) if (only.empty() || only.count(cell.name)) cells.push_back(std::move(cell));
    for (const auto& name : only) if (std::none_of(cells.begin(), cells.end(), [&](const auto& x) { return x.name == name; })) throw std::invalid_argument(file.string() + " has no .SUBCKT " + name);
    if (cells.empty()) throw std::invalid_argument(file.string() + " has no .SUBCKT");
    const auto net = [&](std::string n) {
        for (auto& ch : n) if (ch == '/') ch = '.';  // a hierarchy's name for a net: / parts a library's
        const std::string plain = n.back() == '!' ? n.substr(0, n.size() - 1) : n;
        return n == "0" ? std::string("gnd!") : n.back() == '!' || globals.count(plain) ? plain + "!" : n;
    };

    // The cells there are to place, by name in any case: the file's own, then every one in the workspace that a netlist can use
    struct Master { std::string lib, cell; std::vector<std::string> pins; std::map<std::string, std::string> params; };  // params: lower case -> as the cell writes it
    std::map<std::string, Master> masters;
    for (const auto& cell : cells) masters[lower(cell.name)] = {into.name(), cell.name, cell.ports, {}};
    const auto master = [&](const std::string& name) -> const Master* {
        const std::string key = lower(name);
        if (const auto at = masters.find(key); at != masters.end()) return &at->second;
        for (const auto& lib : c.workspace.libraries()) {
            oadb::Library& l = c.workspace.library(lib);
            for (const auto& cell : l.cells()) {
                if (lower(cell) != key) continue;
                const auto views = l.views(cell);
                if (std::none_of(views.begin(), views.end(), [](const auto& v) { return v.name == "symbol"; })) continue;
                Master m{lib, cell, {}, {}};
                const auto json = [](const std::optional<std::string>& t) { return QJsonDocument::fromJson(QByteArray::fromStdString("[" + t.value_or("null") + "]")).array().at(0); };
                if (const std::string cdl = json(l.cellProp(cell, "cdl")).toString().toStdString(); !cdl.empty()) {  // a cell with its own netlist: its ports' order is there
                    const fs::path tmp = fs::temp_directory_path() / ("import_" + std::to_string(::getpid()) + ".cdl");
                    std::ofstream(tmp) << cdl;
                    for (const auto& x : readCdl(tmp)) if (x.name == cell) m.pins = x.ports;
                    fs::remove(tmp);
                } else if (const std::string tmpl = json(l.cellProp(cell, "spice")).toObject()["template"].toString().toStdString(); !tmpl.empty()) {
                    static const std::regex pin("\\[\\|((?:[^\\[\\]]|\\[[^\\]]*\\])+)\\]");
                    for (std::sregex_iterator it(tmpl.begin(), tmpl.end(), pin), end; it != end; ++it) m.pins.push_back((*it)[1]);
                } else {
                    continue;
                }
                const QJsonObject defaults = json(l.cellProp(cell, "params")).toObject();
                for (auto it = defaults.begin(); it != defaults.end(); ++it) m.params[lower(it.key().toStdString())] = it.key().toStdString();
                return &(masters[key] = std::move(m));
            }
        }
        return nullptr;
    };

    struct Element { std::string name; const Master* master; std::vector<std::string> nodes; std::map<std::string, std::string> params; };
    std::map<std::string, std::vector<Element>> made;
    std::map<std::string, int> leftOut;
    std::set<std::string> unknown;
    QJsonArray open;
    for (const auto& cell : cells)
        for (const auto& raw : cell.lines) {
            std::vector<std::string> words;  // comments ($...) and the / before a subcircuit's name gone, "w = 1u" as one
            for (const auto& w : raw) {
                if (w == "$" || w[0] == ';') break;  // SPICE's comment to the line's end; CDL's are words: $[nmos], $SUB=VSS
                if (w[0] == '$' || w == "/") continue;
                if (!words.empty() && (w[0] == '=' || words.back().back() == '=')) words.back() += w;
                else words.push_back(w);
            }
            std::vector<std::string> plain;
            std::map<std::string, std::string> given;
            for (size_t k = 1; k < words.size(); ++k)
                if (const size_t eq = words[k].find('='); eq == std::string::npos) plain.push_back(words[k]);
                else given[lower(words[k].substr(0, eq))] = words[k].substr(eq + 1);
            const std::string what = cell.name + "'s " + words[0];
            const char letter = (char)std::toupper((unsigned char)words[0][0]);
            Element e;
            // MM1 is M1, XI0 is I0: the element's letter is the netlister's to put
            e.name = words[0].size() > 1 && std::isalpha((unsigned char)words[0][1]) ? words[0].substr(1) : words[0];
            for (auto& ch : e.name) if (ch == '/') ch = '.';
            e.master = plain.empty() ? nullptr : master(plain.back());
            if (e.master && plain.size() >= 2) {
                e.nodes.assign(plain.begin(), plain.end() - 1);
            } else if (std::string("RCLVI").find(letter) != std::string::npos && plain.size() >= 2) {  // an ideal one: a value, or r=, c=, l=
                static const std::map<char, std::pair<const char*, const char*>> ideal{{'R', {"res", "r"}}, {'C', {"cap", "c"}}, {'L', {"ind", "l"}}, {'V', {"vdc", "vdc"}}, {'I', {"idc", "idc"}}};
                const auto& [name, param] = ideal.at(letter);
                std::string value = given.count(param) ? given[param] : "";
                if (plain.size() == 3) value = plain[2];
                else if (plain.size() == 4 && lower(plain[2]) == "dc") value = plain[3];
                if (value.empty() || plain.size() > 4 || !(std::isdigit((unsigned char)value[0]) || value[0] == '-' || value[0] == '.')) {
                    unknown.insert(plain.size() == 3 ? plain[2] : words[0] + " in " + cell.name);
                    continue;
                }
                e.master = master(name);
                if (!e.master) throw std::invalid_argument(what + " is an ideal device, and the workspace has no analogLib (pdk_install)");
                e.nodes = {plain[0], plain[1]};
                given = {{param, value}};
            } else {
                unknown.insert(plain.empty() ? words[0] + " in " + cell.name : plain.back());
                continue;
            }
            if (e.nodes.size() > e.master->pins.size()) throw std::invalid_argument(what + " has " + std::to_string(e.nodes.size()) + " nodes, and " + e.master->cell + " " + std::to_string(e.master->pins.size()) + " pins");
            for (size_t k = e.nodes.size(); k < e.master->pins.size(); ++k) open.append(q(cell.name + "/" + e.name + "." + e.master->pins[k]));
            for (const auto& [k, v] : given) {
                const auto known = e.master->params.find(k == "nf" || k == "fingers" ? "ng" : k);
                if (known == e.master->params.end()) ++leftOut[k];
                else e.params[known->second] = sim::fromSpice(v);
            }
            made[cell.name].push_back(std::move(e));
        }
    if (!unknown.empty()) {
        std::string all;
        for (const auto& u : unknown) all += (all.empty() ? "" : ", ") + u;
        throw std::invalid_argument("the workspace has no cell, with a symbol and a netlist, for " + all);
    }

    int placed = 0;
    into.change("import " + file.filename().string(), [&] {
        for (const auto& cell : cells) {
            into.createCell(cell.name);
            const Cell sym = portSymbol(cell);
            into.createView(cell.name, "symbol", "symbol");
            for (const auto& x : sym.pins) into.addPin(cell.name, "symbol", x);
            for (const auto& x : sym.shapes) into.addShape(cell.name, "symbol", x);
        }
        for (const auto& cell : cells) {
            into.createView(cell.name, "schematic", "schematic");
            // p-devices in the upper rows, n-devices in the lower, all else between; every pin on a stub with its net's name
            auto& all = made[cell.name];
            const auto level = [&](const Element& e) {
                const std::string n = lower(e.master->cell);
                return n.find("pmos") != std::string::npos || n.find("pfet") != std::string::npos ? 0 : n.find("nmos") != std::string::npos || n.find("nfet") != std::string::npos ? 2 : 1;
            };
            std::stable_sort(all.begin(), all.end(), [&](const Element& x, const Element& y) { return level(x) < level(y); });
            int64_t wide = 200, high = 200;
            for (const auto& e : all)
                for (const auto& p : c.workspace.library(e.master->lib).pins(e.master->cell, "symbol")) wide = std::max(wide, 2 * std::abs(p.at.x)), high = std::max(high, 2 * std::abs(p.at.y));
            const int columns = std::max(4, (int)std::ceil(std::sqrt(double(all.size()))));
            int col = 0, row = 0, was = all.empty() ? 0 : level(all[0]);
            for (const auto& e : all) {
                if (level(e) != was || col == columns) col = 0, ++row, was = level(e);
                const Point at{col++ * (wide + 600), -row * (high + 500)};
                into.addInstance(cell.name, "schematic", {0, e.name, e.master->lib, e.master->cell, "symbol", at, "R0", e.params});
                ++placed;
                std::map<std::string, std::string> on;
                for (size_t k = 0; k < e.nodes.size(); ++k) on[e.master->pins[k]] = net(e.nodes[k]);
                for (const auto& p : c.workspace.library(e.master->lib).pins(e.master->cell, "symbol")) {
                    std::string name;  // a bus's pin: its bits' nets
                    for (const auto& bit : sch::bits(p.name)) if (on.count(bit)) name += (name.empty() ? "" : ",") + on[bit];
                    if (name.empty()) continue;
                    const Point from{at.x + p.at.x, at.y + p.at.y}, to = std::abs(p.at.x) >= std::abs(p.at.y) ? Point{from.x + (p.at.x < 0 ? -100 : 100), from.y} : Point{from.x, from.y + (p.at.y < 0 ? -100 : 100)};
                    into.addWire(cell.name, "schematic", {0, {from, to}});
                    into.addLabel(cell.name, "schematic", {0, name, to});
                }
            }
            int64_t y = 0;
            for (const auto& p : cell.ports) {
                const auto d = cell.dirs.find(p);
                into.addPin(cell.name, "schematic", {0, net(p), d == cell.dirs.end() || d->second == 'B' ? "inputOutput" : d->second == 'I' ? "input" : "output", {-wide - 1000, y}});
                y -= 200;
            }
        }
    });
    QJsonArray names;
    for (const auto& cell : cells) names.append(q(cell.name));
    QJsonObject left;
    for (const auto& [k, n] : leftOut) left[q(k)] = n;
    return {{"cells", names}, {"instances", placed}, {"parameters_left_out", left}, {"open_pins", open}};
}

}  // namespace

// The die asked for, else the one its pad ring was made for
static QJsonArray dieOf(const QJsonObject& a, const oadb::Library& l, const std::string& cell, const std::string& view) {
    if (a.contains("die")) return a["die"].toArray();
    const auto of = l.prop(cell, view, "die_um");
    if (!of) throw std::invalid_argument("how large is the die? This layout has no pad ring to go by: give die, [w, h] in microns");
    return QJsonDocument::fromJson(QByteArray::fromStdString(*of)).array();
}

void addPdkCommands(Registry& r) {
    r.add({"netlist_import", "Makes schematics of a CDL or SPICE file: a cell in the library for each .SUBCKT, with a symbol of its ports (its *.PININFO their directions) and a schematic of its devices, each net by name on its "
                             "pins. A device is the workspace's cell of its model's name (sg13_lv_nmos), or analogLib's res, cap, ind, vdc or idc where it has a value; a subcircuit is the file's own, or a cell of any library. "
                             "Nothing is made when one is not to be found. Returns the cells, how many instances, the parameters that were left out as the cells have none of that name (areas and perimeters), and pins the file "
                             "leaves open. One undo step.",
           object({{"library", param("string", "the library to make them in")}, {"file", param("string", "the netlist: an absolute path")}},
                  {{"cells", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "string"}}}, {"description", "these subcircuits alone (default all)"}}}}),
           [](Context& c, const QJsonObject& a) {
               const fs::path file = a["file"].toString().toStdString();
               if (!file.is_absolute()) throw std::invalid_argument("file is an absolute path");
               std::set<std::string> only;
               for (const auto& v : a["cells"].toArray()) only.insert(v.toString().toStdString());
               return QJsonValue(importNetlist(c, c.workspace.library(a["library"].toString().toStdString()), file, only));
           }});
    r.add({"flow_make_chip", "Makes a whole chip of a design the flow built, with nothing drawn by hand: the design as a block (flow_make_macro), a schematic with a pad for each of its ports "
                             "and for the supplies (schematic_pads_add), a pad ring on the least die that holds them, the block in it, every wire, the seal ring, the fill its foundry wants, and "
                             "then LVS and DRC of the whole. For a process whose kit has pads (chip.pads); its IO cells are brought in the first time. Each step can be done alone by its own command, "
                             "and what this made changed afterwards. Returns the chip's library and cell, its die, pads and wires, and what the checks say: rules, each with its count.",
           object({{"run", param("string", "an implementation run that is done: <design>/run.N")}},
                  {{"library", param("string", "the library to put it in, made if need be (default: the design's name)")}, {"cell", param("string", "the chip's name (default: <design>_chip)")},
                   {"kinds", param("object", "a port's pad where its direction does not say it, as in schematic_pads_add")},
                   {"fill", param("boolean", "fill it, which takes a minute for a millimetre (default true). Without, its density is not checked")},
                   {"check", param("boolean", "LVS and DRC (default true)")}}),
           [&r](Context& c, const QJsonObject& a) {
               const auto call = [&](const char* name, const QJsonObject& args) {
                   const Result made = r.call(c, name, args);
                   if (!made.ok) throw std::runtime_error(std::string(name) + ": " + made.error.toStdString());
                   return made.value.toObject();
               };
               const auto has = [&](const std::string& library) { const auto all = c.workspace.libraries(); return std::find(all.begin(), all.end(), library) != all.end(); };
               const QString run = a["run"].toString(), design = run.section('/', 0, 0), platform = call("flow_status", {{"run", run}})["platform"].toString();
               const QString library = a.contains("library") ? a["library"].toString() : design, cell = a.contains("cell") ? a["cell"].toString() : design + "_chip";
               if (cell == design) throw std::invalid_argument("the chip needs a name of its own: the block in it is " + design.toStdString());
               if (has(library.toStdString())) {
                   const auto cells = c.workspace.library(library.toStdString()).cells();
                   if (std::find(cells.begin(), cells.end(), cell.toStdString()) != cells.end()) throw std::invalid_argument("there is a cell " + (library + "/" + cell).toStdString() + " already");
               }
               const flow::Platform* pdk = flow::findPlatform(platform.toStdString());
               const auto pads = pdk ? std::find_if(pdk->cells.begin(), pdk->cells.end(), [](const flow::CellSet& x) { return x.name == "io"; }) : std::vector<flow::CellSet>::const_iterator();
               if (!pdk || pads == pdk->cells.end()) throw std::invalid_argument("the kit of " + platform.toStdString() + " has no pads (its cells named io)");
               const layout::Tech* tech = layout::findTech(pdk->tech);
               const auto known = c.workspace.libraries();
               const bool devices = tech && std::any_of(tech->devices.begin(), tech->devices.end(), [&](const auto& d) {
                   return std::any_of(known.begin(), known.end(), [&](const auto& n) { const auto cells = c.workspace.library(n).cells(); return std::binary_search(cells.begin(), cells.end(), d.name); });
               });
               if (!devices) call("kit_install", {{"kit", platform}});
               call("flow_make_macro", {{"run", run}, {"library", library}, {"cell", design}});
               if (!has(pads->library)) call("pdk_install_cells", {{"set", "io"}, {"kit", platform}});
               // Its schematic: the block with a pin of the chip's on each of its terminals, which the pads then take
               const QJsonObject chip{{"library", library}, {"cell", cell}};
               const auto with = [&](QJsonObject more) { for (auto it = chip.begin(); it != chip.end(); ++it) more[it.key()] = it.value(); return more; };
               call("cell_create", chip);
               call("view_create", with({{"view", "schematic"}, {"type", "schematic"}}));
               call("instance_add", with({{"view", "schematic"}, {"master_library", library}, {"master_cell", design}, {"name", "U1"}, {"x", 0}, {"y", 0}}));
               for (const auto& p : c.workspace.library(library.toStdString()).pins(design.toStdString(), "symbol")) {
                   const QJsonObject at = with({{"view", "schematic"}, {"x", qint64(p.at.x)}, {"y", qint64(p.at.y)}});
                   const QString name = q(p.name);
                   QJsonObject args = at;
                   const bool supply = p.direction == "inputOutput" && (name.compare("VDD", Qt::CaseInsensitive) == 0 || name.compare("VSS", Qt::CaseInsensitive) == 0);
                   args["name"] = supply ? name.toLower() : name;
                   if (!supply) args["direction"] = q(p.direction);
                   call(supply ? "label_add" : "pin_add", args);
               }
               QJsonObject kinds = chip;
               if (a.contains("kinds")) kinds["kinds"] = a["kinds"];
               const int padCount = (int)call("schematic_pads_add", kinds)["pads"].toArray().size();
               // Its layout
               call("view_create", with({{"view", "layout"}, {"type", "layout"}}));
               const QJsonObject plan = call("layout_pads_plan", chip);
               QJsonObject ring = with({{"die", plan["die"]}});
               for (const char* side : {"north", "south", "east", "west"}) if (plan.contains(side)) ring[side] = plan[side];
               call("layout_pad_ring", ring);
               call("layout_place_blocks", chip);
               const QJsonObject wires = call("layout_route_chip", chip);
               QJsonObject out{{"library", library}, {"cell", cell}, {"die_um", plan["die"]}, {"pads", padCount}, {"wires", (int)wires["routed"].toArray().size()}, {"unwired", wires["failed"]}};
               const bool check = a["check"].toBool(true), fill = a["fill"].toBool(true);
               call("layout_seal_ring", chip);
               if (fill) call("layout_fill", chip);
               if (check) {  // of the finished drawing: a check of an earlier one counts for nothing when it is handed in
                   const QJsonObject lvs = call("verify_lvs", chip);
                   out["matched"] = lvs["matched"], out["lvs"] = lvs["run"];
                   const QJsonObject drc = call("verify_drc", with({{"recommended", false}, {"density", fill}}));
                   out["violations"] = drc["violations"], out["drc"] = drc["run"];
                   QJsonArray rules;
                   if (!drc["clean"].toBool())
                       for (const auto& x : call("verify_markers", {{"run", drc["run"]}})["rules"].toArray())
                           rules.append(QJsonObject{{"rule", x.toObject()["rule"]}, {"count", x.toObject()["count"]}, {"description", x.toObject()["description"]}});
                   out["rules"] = rules;
               }
               return QJsonValue(out);
           }});
    r.add({"flow_make_macro", "Makes a design the flow built into a cell to place by hand (a hard macro): its layout from the run's final GDS, placing the "
                              "process's standard cells and memories (brought in by pdk_install_cells the first time) rather than copies, its own via and fill cells named <cell>__<name>; a "
                              "symbol from its Verilog ports; its CDL as LVS's reference; a netlist on the standard cells' for simulation. Returns the "
                              "library and cell, its pins and how many standard cells it places.",
           object({{"run", param("string", "an implementation run: <design>/run.N")}},
                  {{"library", param("string", "the library to put it in, made if need be (default: the design's name)")},
                   {"cell", param("string", "the cell's name (default: the design's)")}}),
           [&r](Context& c, const QJsonObject& a) {
               static const QRegularExpression runName("^[A-Za-z0-9_]+/run\\.[0-9]+$");
               if (!runName.match(a["run"].toString()).hasMatch()) throw std::invalid_argument("an implementation run is named <design>/run.N");
               const fs::path work = fs::absolute(fs::path(c.workspace.file()).parent_path());
               const fs::path dir = work / "implementation" / a["run"].toString().toStdString();
               std::ifstream recFile(dir / "run.json");
               if (!recFile) throw std::invalid_argument("no implementation run " + a["run"].toString().toStdString());
               const QJsonObject rec = QJsonDocument::fromJson(QByteArray::fromStdString(std::string((std::istreambuf_iterator<char>(recFile)), std::istreambuf_iterator<char>()))).object();
               const std::string design = rec["design"].toString().toStdString(), top = rec["top"].toString().toStdString(), platform = rec["platform"].toString().toStdString();
               const flow::Platform* pdk = flow::findPlatform(platform);
               const layout::Tech* tech = pdk ? layout::findTech(pdk->tech) : nullptr;
               const auto set = pdk ? std::find_if(pdk->cells.begin(), pdk->cells.end(), [](const flow::CellSet& s) { return !s.blackBox; }) : std::vector<flow::CellSet>::const_iterator{};
               if (!pdk || !tech || set == pdk->cells.end()) throw std::invalid_argument("this run is on " + platform + ", whose kit names no standard cells to place (cells): a hard macro is made of them");
               const std::string cells = set->library;
               const auto there = [&] {
                   const auto known = c.workspace.libraries();
                   return std::find(known.begin(), known.end(), cells) != known.end();
               };
               if (!there()) {  // the cells it is made of, brought in the first time
                   const Result got = r.call(c, "pdk_install_cells", {{"set", QString::fromStdString(set->name)}, {"kit", rec["platform"]}});
                   if (!got.ok) throw std::invalid_argument("the block places the standard cells of " + cells + ", which could not be brought in: " + got.error.toStdString());
               }
               // and its memories, where it has any: placed as the process's own cells, they are compared by their pins and not bit by bit
               const fs::path routed = dir / "results" / platform / design / "base" / "6_final.v";
               if (fs::exists(routed) && !flow::memoriesIn(flow::memories(*pdk, acutesim::compute::orchestration::RtlFlowTools::detect().flowDir), {routed.string()}).memories.empty())
                   for (const auto& s : pdk->cells) {
                       const auto all = c.workspace.libraries();
                       if (!s.blackBox || s.name == "io" || std::find(all.begin(), all.end(), s.library) != all.end()) continue;
                       const Result got = r.call(c, "pdk_install_cells", {{"set", QString::fromStdString(s.name)}, {"kit", rec["platform"]}});
                       if (!got.ok) throw std::invalid_argument("the block has memories of " + s.library + ", which could not be brought in: " + got.error.toStdString());
                   }
               const auto known = c.workspace.libraries();
               const fs::path results = dir / "results" / platform / design / "base";
               const fs::path gds = results / "6_final.gds", cdlFile = results / "6_lvs.cdl", verilog = results / "6_final.v";
               for (const auto& f : {gds, cdlFile, verilog})
                   if (!fs::exists(f)) throw std::runtime_error("this run has no " + f.filename().string() + ": it did not finish (flow_status)");
               const std::string library = a.contains("library") ? a["library"].toString().toStdString() : design;
               const std::string cell = a.contains("cell") ? a["cell"].toString().toStdString() : design;
               if (!oadb::validName(cell) || !oadb::validName(library)) throw std::invalid_argument("a library's and a cell's names are letters, digits and _");

               // The layout: the PDK's cells by reference (the standard cells, and the SRAM macros and IO cells when their libraries are
               // installed), the rest renamed under the cell
               oadb::Library& std = c.workspace.library(cells);
               std::map<std::string, std::string> standard;  // cell -> its library
               std::vector<std::string> pdkLibs{cells};
               for (const auto& s : pdk->cells) if (s.library != cells) pdkLibs.push_back(s.library);
               for (const std::string& pdkLib : pdkLibs) {
                   if (std::find(known.begin(), known.end(), pdkLib) == known.end()) continue;
                   oadb::Library& from = c.workspace.library(pdkLib);
                   for (const auto& name : from.cells())
                       for (const auto& v : from.views(name))
                           if (v.name == "layout") standard.emplace(name, pdkLib);
               }
               layout::GdsLibrary g = layout::readGds(gds.string());
               std::map<std::string, std::string> renamed;
               bool hasTop = false;
               for (const auto& gc : g.cells) {
                   hasTop = hasTop || gc.name == top;
                   if (!standard.count(gc.name)) renamed[gc.name] = gc.name == top ? cell : cell + "__" + gc.name;
               }
               if (!hasTop) throw std::runtime_error("the run's GDS has no structure " + top);
               if (std::find(known.begin(), known.end(), library) == known.end()) {
                   oadb::Library& made = c.workspace.createLibrary(library, (work / (library + ".oalib")).string());
                   made.setLibraryProp("tech", propText(q(tech->name)));
               }
               oadb::Library& l = c.workspace.library(library);
               for (const auto& existing : l.cells())
                   for (const auto& [from, to] : renamed)
                       if (existing == to) throw std::invalid_argument(library + " already has a cell " + to);
               long placedStandard = 0;
               for (auto& gc : g.cells) {
                   if (!renamed.count(gc.name)) continue;
                   gc.name = renamed[gc.name];
                   for (auto& i : gc.instances) {
                       if (standard.count(i.cell)) {
                           i.lib = standard.at(i.cell);
                           placedStandard += i.lib == cells;
                       } else {
                           i.cell = renamed.at(i.cell);
                       }
                   }
               }

               // The netlists: LVS's reference, and the simulation's
               std::vector<CdlCell> netlist = readCdl(cdlFile);
               const auto topCdl = std::find_if(netlist.begin(), netlist.end(), [&](const CdlCell& x) { return x.name == top; });
               if (topCdl == netlist.end()) throw std::runtime_error("the run's CDL has no .SUBCKT " + top);
               CdlCell me = *topCdl;
               me.dirs.clear();
               for (const auto& [port, d] : verilogDirections(verilog)) me.dirs[port] = d;
               for (const auto& p : me.ports)
                   if (!me.dirs.count(p) && supplyOf(p) == 0) throw std::runtime_error("port " + p + " of the CDL is not in the routed Verilog");
               std::string text;
               for (const auto& x : netlist) {
                   if (x.name == top) continue;
                   text += x.text;
               }
               // The top under the cell's name
               std::string own = me.text;
               own.replace(own.find(top), top.size(), cell);
               text += own;
               me.name = cell;
               const fs::path sim = work / (cell + ".sp");
               std::vector<CdlCell> simCells = netlist;
               for (auto& x : simCells)
                   if (x.name == top) x.name = cell;
               const std::set<std::string> only{cell};
               // A block holding a macro with no transistor-level model (an SRAM's) has no SPICE netlist: it is tested through its Verilog
               QJsonArray models{QJsonObject{{"file", QString::fromStdString(sim.string())}}};
               QJsonObject globals;
               const bool simulates = writeSimNetlist(c.workspace, *tech, *set, simCells, sim, models, globals, &only).count(cell) > 0;
               if (!simulates) fs::remove(sim);
               for (const auto& name : std.cells()) {  // the standard cells' own, which the block's netlist places
                   const QJsonObject spice = QJsonDocument::fromJson(QByteArray::fromStdString("[" + std.cellProp(name, "spice").value_or("{}") + "]")).array()[0].toObject();
                   if (spice.isEmpty()) continue;
                   for (const auto& m : spice["models"].toArray())
                       if (!models.contains(m)) models.append(m);
                   globals = spice["globals"].toObject();
                   break;
               }
               std::string tmpl;
               for (const auto& p : me.ports) tmpl += "[|" + p + "] ";
               const Cell sym = portSymbol(me);

               l.change("macro " + cell, [&] {
                   for (const auto& gc : g.cells) {
                       if (!renamed.count(gc.name) && gc.name != cell && gc.name.rfind(cell + "__", 0) != 0) continue;
                       l.createCell(gc.name);
                       l.createView(gc.name, "layout", "layout");
                       l.setProp(gc.name, "layout", "metersPerDbu", QString::number(g.metersPerDbu, 'g', 17).toStdString());
                       l.addLayoutObjects(gc.name, "layout", gc.shapes, gc.instances);
                   }
                   l.createView(cell, "symbol", "symbol");
                   for (const auto& p : sym.pins) l.addPin(cell, "symbol", p);
                   for (const auto& s : sym.shapes) l.addShape(cell, "symbol", s);
                   l.setCellProp(cell, "cdl", propText(QString::fromStdString(text)));
                   if (simulates)
                       l.setCellProp(cell, "spice", propText(QJsonObject{{"prefix", "X"}, {"template", QString::fromStdString(tmpl + cell)}, {"models", models}, {"globals", globals}}));
                   l.setCellProp(cell, "params", "{}");
                   l.setCellProp(cell, "instNamePrefix", propText(QString("X")));
                   l.setCellProp(cell, "macro", propText(QJsonObject{{"run", a["run"]}, {"design", q(design)}, {"top", q(top)}}));
                   // Its Verilog for a test of a chip that places it (netlist_verilog): the routed netlist and the models of the cells it places
                   // (under the cell's name, where its top module has another)
                   fs::path netlist = verilog;
                   if (cell != top) {
                       std::ifstream routed(verilog, std::ios::binary);
                       const std::string text((std::istreambuf_iterator<char>(routed)), std::istreambuf_iterator<char>());
                       netlist = work / (library + "_" + cell + "_routed.v");
                       std::ofstream(netlist, std::ios::binary) << std::regex_replace(text, std::regex("\\bmodule\\s+" + top + "\\b"), "module " + cell, std::regex_constants::format_first_only);
                   }
                   QJsonArray verilogFiles{q(netlist.string())};
                   std::set<std::string> usedLibs;
                   for (const auto& gc : g.cells)
                       for (const auto& i : gc.instances)
                           if (!i.lib.empty() && usedLibs.insert(i.lib + "/" + i.cell).second)
                               if (const auto files = c.workspace.library(i.lib).cellProp(i.cell, "verilog"))
                                   for (const auto& f : QJsonDocument::fromJson(QByteArray::fromStdString("[" + *files + "]")).array()[0].toArray())
                                       if (!verilogFiles.contains(f)) verilogFiles.append(f);
                   l.setCellProp(cell, "verilog", propText(verilogFiles));
               });
               c.workspace.save();
               QJsonArray pins;
               for (const auto& p : me.ports) pins.append(q(p));
               return QJsonValue(QJsonObject{{"library", q(library)}, {"cell", q(cell)}, {"pins", pins}, {"standard_cells", (double)placedStandard},
                                             {"structures", (int)renamed.size()}, {"netlist", simulates ? QJsonValue(q(sim.string())) : QJsonValue()}});
           }});
    r.add({"pdk_install_cells", "Brings a set of a process's cells into the workspace as a library: its standard cells, IO cells or SRAM macros, whichever sets its kit names (cells, docs/kits.md; an unknown set says "
                                "which there are). Each cell gets its layout from the PDK's GDS, a symbol from its CDL ports (inputs left, outputs "
                                "right, supplies top and bottom), its CDL as LVS's reference, and, when its devices are the device library's transistors, a netlist for "
                                "simulation. The process's devices must be in the workspace (pdk_install or kit_install). Returns the library, its cells and those that simulate.",
           object({{"set", param("string", "which cells: stdcell, io or sram on ihp-sg13g2, stdcell on sky130hd")}},
                  {{"kit", QJsonObject{{"type", "string"}, {"x-choices", true}, {"description", "the process kit (default: the one whose devices the workspace has)"}}}}),
           [](Context& c, const QJsonObject& a) {
               // The kit, and its layout process
               const auto known = c.workspace.libraries();
               std::vector<const kit::Kit*> kits;
               std::string named;
               const auto has = [&](const layout::Tech& t) {
                   return std::any_of(known.begin(), known.end(), [&](const std::string& lib) {
                       const auto cells = c.workspace.library(lib).cells();
                       return std::any_of(t.devices.begin(), t.devices.end(), [&](const auto& d) { return std::binary_search(cells.begin(), cells.end(), d.name) && c.workspace.library(lib).cellProp(d.name, "spice"); });
                   });
               };
               const auto every = kit::all();
               for (const auto& k : every) {
                   if (!k->error.empty() || !k->json.contains("cells") || (a.contains("kit") && a["kit"].toString().toStdString() != k->name)) continue;
                   const layout::Tech* t = layout::findTech(layout::techOf(*k, nullptr).name);
                   if (!t || (!a.contains("kit") && !has(*t))) continue;
                   kits.push_back(k.get()), named += (named.empty() ? "" : ", ") + k->name;
               }
               if (kits.empty() && a.contains("kit")) throw std::invalid_argument("the kit " + a["kit"].toString().toStdString() + " is not there, or names no cells (kit_list, cells)");
               if (kits.empty()) throw std::invalid_argument("pdk_install_cells needs the process's device library first (pdk_install for ihp-sg13g2, kit_install for a kit's), or kit");
               if (kits.size() > 1) throw std::invalid_argument("this workspace has the devices of " + named + ": give kit");
               std::vector<std::string> problems;
               const flow::Platform here = flow::platformFrom(*kits.front(), &problems);
               const flow::Platform* pdk = &here;
               const layout::Tech& tech = *layout::findTech(here.tech);
               if (!has(tech)) throw std::invalid_argument("the workspace has none of " + here.name + "'s devices: bring them in first (pdk_install or kit_install)");
               std::string sets;
               const flow::CellSet* found = nullptr;
               for (const auto& s : here.cells) {
                   sets += (sets.empty() ? "" : ", ") + s.name;
                   if (s.name == a["set"].toString().toStdString()) found = &s;
               }
               if (!found) throw std::invalid_argument(here.name + " has no set of cells " + a["set"].toString().toStdString() + " (it has " + sets + ")");
               const flow::CellSet& set = *found;
               const std::string name = set.library;
               if (std::find(known.begin(), known.end(), name) != known.end()) throw std::invalid_argument("the workspace already has " + name);
               const auto tools = acutesim::compute::orchestration::RtlFlowTools::detect();
               const auto file = [&](const std::string& f) { return fs::path(flow::platformFile(*pdk, tools.flowDir, f)); };
               // Its netlists, each with what the * in their name stands for
               std::vector<std::pair<fs::path, std::string>> netlists;
               if (const size_t star = set.cdl.find('*'); star == std::string::npos) {
                   netlists.push_back({file(set.cdl), ""});
               } else {
                   const fs::path folder = file(fs::path(set.cdl).parent_path().string());
                   const std::string pattern = fs::path(set.cdl).filename().string(), before = pattern.substr(0, pattern.find('*')), after = pattern.substr(pattern.find('*') + 1);
                   std::error_code none;
                   for (const auto& e : fs::directory_iterator(folder, none))
                       if (const std::string f = e.path().filename().string(); f.size() >= before.size() + after.size() && f.rfind(before, 0) == 0 && f.compare(f.size() - after.size(), after.size(), after) == 0)
                           netlists.push_back({e.path(), f.substr(before.size(), f.size() - before.size() - after.size())});
                   std::sort(netlists.begin(), netlists.end());
               }
               const auto standing = [](const std::string& f, const std::string& forStar) { return std::regex_replace(f, std::regex("\\*"), forStar); };
               const auto each = [&](const std::vector<std::string>& list) {  // of the netlists, or one for them all
                   std::vector<fs::path> out;
                   for (const auto& f : list) {
                       if (f.find('*') == std::string::npos) out.push_back(file(f));
                       else for (const auto& [cdl, star] : netlists) out.push_back(file(standing(f, star)));
                   }
                   return out;
               };
               const std::vector<fs::path> layouts = each(set.gds), lefs = each(set.lefs);
               std::vector<fs::path> needed = layouts;
               needed.insert(needed.end(), lefs.begin(), lefs.end());
               for (const auto& [cdl, star] : netlists) needed.push_back(cdl);
               if (netlists.empty()) needed.push_back(file(set.cdl));
               for (const auto& f : needed)
                   if (!fs::is_regular_file(f)) throw std::runtime_error("pdk_install_cells: " + here.name + " has no " + f.string() + (tools.flowDir.empty() ? " (" + tools.missing() + ")" : ""));
               // The files may each carry subcells they share: one of each is kept, and two that differ are refused
               std::vector<CdlCell> cells;
               std::map<std::string, std::string> first, starOf;  // a cell's text; and of a file's own cell, what its * was
               for (const auto& [cdl, star] : netlists) {
                   starOf[cdl.stem().string()] = star;
                   for (auto& cell : readCdl(cdl)) {
                       const auto [at, fresh] = first.emplace(cell.name, cell.text);
                       if (!fresh) {
                           if (at->second != cell.text) throw std::runtime_error("pdk_install_cells: two files define " + cell.name + " differently");
                           continue;
                       }
                       cells.push_back(std::move(cell));
                   }
               }
               const fs::path dir = fs::absolute(fs::path(c.workspace.file()).parent_path());
               const fs::path sim = dir / (name + ".sp");
               QJsonArray models{QJsonObject{{"file", QString::fromStdString(sim.string())}}};
               QJsonObject globals;
               const std::set<std::string> simulates = writeSimNetlist(c.workspace, tech, set, cells, sim, models, globals);
               oadb::Library& l = c.workspace.createLibrary(name, (dir / (name + ".oalib")).string());
               l.setLibraryProp("tech", propText(q(tech.name)));
               QJsonArray imported;
               const std::string layerNames = pdk->layerProperties.empty() ? "" : file(pdk->layerProperties).string();
               for (const auto& gds : layouts) imported.append(importGds(l, gds.string(), layerNames, true));
               const auto json = [](const QJsonValue& v) {
                   const QByteArray b = QJsonDocument(QJsonArray{v}).toJson(QJsonDocument::Compact);
                   return b.mid(1, b.size() - 2).toStdString();
               };
               std::set<std::string> have;
               for (const auto& cl : l.cells()) have.insert(cl);
               std::map<std::string, const CdlCell*> byName;
               for (const auto& cell : cells) byName[cell.name] = &cell;
               // A cell's LVS netlist: its .SUBCKT and those it places
               std::function<void(const CdlCell&, std::set<std::string>&, std::string&)> withChildren = [&](const CdlCell& cell, std::set<std::string>& seen, std::string& text) {
                   if (!seen.insert(cell.name).second) return;
                   for (const auto& w : cell.lines)
                       if (std::toupper((unsigned char)w[0][0]) == 'X')
                           for (size_t k = w.size(); k-- > 1;)
                               if (w[k].find('=') == std::string::npos) {
                                   if (const auto child = byName.find(w[k]); child != byName.end()) withChildren(*child->second, seen, text);
                                   break;
                               }
                   text += cell.text;
               };
               // The black boxes' abstracts: their LEF pins (IHP's IO cells' own labels and ESD structures do not extract as their netlists say)
               std::map<std::string, QJsonArray> abstracts;
               if (set.blackBox) {
                   const auto drawn = std::find_if(cells.begin(), cells.end(), [&](const CdlCell& x) { return have.count(x.name) > 0; });
                   if (drawn == cells.end()) throw std::runtime_error("pdk_install_cells: the layouts hold none of the cells the netlists do");
                   const double dbuPerMicron = 1e-6 / layout::unitOf(l, drawn->name, "layout");
                   for (const auto& lef : lefs)
                       for (auto& [m, pins] : lefAbstracts(lef, tech, dbuPerMicron)) abstracts[m] = pins;
               }
               // Each cell's Verilog model, for a test of a chip that places it (netlist_verilog): the standard cells' gate models are the flow's
               std::map<std::string, QJsonArray> verilogOf;
               {
                   QJsonArray files;
                   if (!set.blackBox) {
                       // The gate models with their delayed_* pins assigned (functionalCellModels), beside the workspace; the rest as they are
                       for (size_t k = 0; k < pdk->cellVerilog.size(); ++k) {
                           const std::string f = file(pdk->cellVerilog[k]).string();
                           if (k == 0) {
                               std::ifstream in(f);
                               if (!in) throw std::runtime_error("pdk_install_cells: cannot read the cells' Verilog " + f);
                               const fs::path out = dir / (name + "_functional.v");
                               std::ofstream(out) << acutesim::compute::orchestration::functionalCellModels(
                                   std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>()));
                               files.append(q(out.string()));
                           } else {
                               files.append(q(f));
                           }
                       }
                   }
                   const bool each = std::any_of(set.verilog.begin(), set.verilog.end(), [](const std::string& f) { return f.find('*') != std::string::npos; });
                   for (const auto& cell : cells) {
                       QJsonArray mine = files;
                       const auto own = starOf.find(cell.name);
                       if (!each || own != starOf.end())
                           for (const auto& f : set.verilog)  // (one that is not here is left out: a test that needs it says so)
                               if (const fs::path at = file(standing(f, own == starOf.end() ? "" : own->second)); fs::is_regular_file(at)) mine.append(q(at.string()));
                       if (!mine.isEmpty()) verilogOf[cell.name] = mine;
                   }
               }
               QJsonArray names, simulated;
               l.change("install " + name, [&] {
                   for (const auto& cell : cells) {
                       if (!have.count(cell.name)) l.createCell(cell.name);
                       const Cell sym = portSymbol(cell);
                       l.createView(cell.name, "symbol", "symbol");
                       for (const auto& p : sym.pins) l.addPin(cell.name, "symbol", p);
                       for (const auto& s : sym.shapes) l.addShape(cell.name, "symbol", s);
                       std::set<std::string> seen;
                       std::string text;
                       withChildren(cell, seen, text);
                       l.setCellProp(cell.name, "cdl", json(QString::fromStdString(text)));
                       l.setCellProp(cell.name, "params", "{}");
                       l.setCellProp(cell.name, "instNamePrefix", json(QString("X")));
                       if (const auto vf = verilogOf.find(cell.name); vf != verilogOf.end()) l.setCellProp(cell.name, "verilog", json(vf->second));
                       if (set.blackBox) {  // compared by its pins in a top's LVS: its abstract stands for it there
                           l.setCellProp(cell.name, "lvs", json(QString("blackbox")));
                           if (const auto ab = abstracts.find(cell.name); ab != abstracts.end()) {
                               // Each pin as the cell's CDL names it (LVS pairs a black box's pins by name): IHP's SRAM LEFs write A_ADDR[0], its
                               // CDL A_ADDR<0>
                               const std::set<std::string> ports(cell.ports.begin(), cell.ports.end());
                               QJsonArray pins;
                               for (auto pv : ab->second) {
                                   QJsonObject p = pv.toObject();
                                   const std::string n = p["name"].toString().toStdString();
                                   std::string angled = std::regex_replace(n, std::regex(R"(\[(\d+)\])"), "<$1>");
                                   if (!ports.count(n) && ports.count(angled)) p["name"] = q(angled);
                                   pins.append(p);
                               }
                               l.setCellProp(cell.name, "abstract", json(pins));
                           }
                       }
                       if (simulates.count(cell.name)) {
                           std::string tmpl;
                           for (const auto& p : cell.ports) tmpl += "[|" + p + "] ";
                           l.setCellProp(cell.name, "spice", json(QJsonObject{{"prefix", "X"}, {"template", QString::fromStdString(tmpl + cell.name)}, {"models", models}, {"globals", globals}}));
                           simulated.append(QString::fromStdString(cell.name));
                       }
                       names.append(QString::fromStdString(cell.name));
                   }
               });
               c.workspace.save();
               return QJsonValue(QJsonObject{{"library", QString::fromStdString(name)}, {"cells", names}, {"simulate", simulated}, {"layouts", imported}, {"netlist", QString::fromStdString(sim.string())}});
           }});
    r.add({"layout_pad_ring", "Places a pad ring of the process's IO cells in a layout, as its kit has it (chip.pads): a corner at each corner of the die, the pads of each side spread evenly "
                              "(their bond pad side out), fillers in every gap so the ring's supply rails run unbroken, a bond pad on each pad, and a pin "
                              "on each bond pad named as its pad. On ihp-sg13g2 the ring sits 140 um inside the die's edge (a 70 um bond pad and 70 um for a seal ring), "
                              "as ORFS's pad.tcl places it. Sides run left to right (south, north) and bottom to top (east, west). Returns the core's box.",
           object({{"library", param("string", "the library")}, {"cell", param("string", "the cell")},
                   {"die", param("array", "the die's width and height, [w, h] in microns (whole microns)")}},
                  {{"view", param("string", "the layout view (default layout)")},
                   {"south", param("array", "pads along the bottom: [{name, master}], master a pad cell of the process such as sg13g2_IOPadIn")},
                   {"east", param("array", "pads up the right side")}, {"north", param("array", "pads along the top")}, {"west", param("array", "pads up the left side")}}),
           [](Context& c, const QJsonObject& a) {
               // ponytail: one size of pad on every side, and dies in whole microns
               const std::string lib = a["library"].toString().toStdString(), cell = a["cell"].toString().toStdString();
               const std::string view = a.contains("view") ? a["view"].toString().toStdString() : "layout";
               const auto isLayout = [](const oadb::Library& in, const std::string& cl, const std::string& v) {
                   try { return in.viewType(cl, v) == "layout"; } catch (const std::exception&) { return false; }
               };
               oadb::Library& l = c.workspace.library(lib);
               if (!isLayout(l, cell, view)) throw std::invalid_argument(lib + "/" + cell + "/" + view + " is no layout view");
               const layout::Tech& tech = chipTech(l, lib);
               if (!tech.padRing) throw std::invalid_argument("the kit " + tech.kit + " describes no pads (chip.pads)");
               const layout::PadRing& ringOf = *tech.padRing;
               const std::string io = ringOf.library;
               const int64_t um = std::llround(1e-6 / tech.metersPerDbu), pad = ringOf.width, depth = ringOf.depth, offset = ringOf.inset, bond = ringOf.bondSize;
               const auto libs = c.workspace.libraries();
               if (std::find(libs.begin(), libs.end(), io) == libs.end()) throw std::invalid_argument("the workspace has no " + io + ": bring the pads in first (pdk_install_cells)");
               oadb::Library& cells = c.workspace.library(io);
               for (const auto& need : {ringOf.corner, ringOf.bond})
                   if (!isLayout(cells, need, "layout")) throw std::invalid_argument(io + " has no " + need + ": install its cells again (pdk_install_cells)");
               const QJsonArray die = a["die"].toArray();
               const auto whole = [um](const QJsonValue& v) {
                   const double d = v.toDouble(-1);
                   if (d <= 0 || d != std::floor(d)) throw std::invalid_argument("the die's sides are whole microns");
                   return (int64_t)d * um;
               };
               if (die.size() != 2) throw std::invalid_argument("die is [w, h] in microns");
               const int64_t w = whole(die[0]), h = whole(die[1]);
               struct Pad { std::string name, master; };
               struct Side { const char* key; int64_t length; double angle; };
               const std::vector<Side> sides = {{"south", w, 0}, {"east", h, 90}, {"north", w, 180}, {"west", h, 270}};
               std::set<std::string> names;
               std::map<std::string, std::vector<Pad>> pads;
               for (const auto& s : sides)
                   for (const auto& v : a[s.key].toArray()) {
                       const QJsonObject o = v.toObject();
                       Pad p{o["name"].toString().toStdString(), o["master"].toString().toStdString()};
                       if (p.name.empty() || p.master.empty()) throw std::invalid_argument(std::string("each pad of ") + s.key + " has a name and a master");
                       if (!names.insert(p.name).second) throw std::invalid_argument("two pads are named " + p.name);
                       if (p.master.rfind(ringOf.pads, 0) != 0 || !isLayout(cells, p.master, "layout"))
                           throw std::invalid_argument(p.master + " is no pad cell of " + io);
                       pads[s.key].push_back(p);
                   }
               // Where a cell of `along` microns starting `x` along a side goes: its origin and the side's rotation
               const auto place = [&](const Side& s, int64_t x, int64_t along) -> std::pair<Point, double> {
                   if (s.angle == 0) return {{x, offset}, 0};
                   if (s.angle == 90) return {{w - offset, x}, 90};
                   if (s.angle == 180) return {{x + along, h - offset}, 180};
                   return {{offset, x + along}, 270};
               };
               const auto& fillers = ringOf.fillers;
               int placed = 0, filled = 0;
               l.change("pad ring in " + cell, [&] {
                   l.setProp(cell, view, "die_um", QJsonDocument(die).toJson(QJsonDocument::Compact).toStdString());  // what goes round it is as large
                   const auto add = [&](const std::string& master, Point at, double angle) {
                       oadb::LayoutInstance i;
                       i.lib = io;
                       i.cell = master;
                       i.at = at;
                       i.angle = angle;
                       l.addLayoutInstance(cell, view, i);
                   };
                   const Point corners[] = {{offset, offset}, {w - offset, offset}, {w - offset, h - offset}, {offset, h - offset}};
                   for (int k = 0; k < 4; ++k) add(ringOf.corner, corners[k], 90.0 * k);
                   for (const auto& s : sides) {
                       const int64_t start = offset + depth, end = s.length - offset - depth;
                       const auto& row = pads[s.key];
                       const int64_t room = end - start - (int64_t)row.size() * pad;
                       if (room < 0) throw std::invalid_argument(std::string("the ") + s.key + " side holds " + std::to_string((end - start) / pad) + " pads at most");
                       // Evenly spread, each gap whole microns so the fillers close it exactly
                       int64_t x = start;
                       const auto fill = [&](int64_t to) {
                           for (const auto& [master, size] : fillers)
                               while (to - x >= size) {
                                   const auto [at, angle] = place(s, x, size);
                                   add(master, at, angle);
                                   x += size;
                                   ++filled;
                               }
                       };
                       for (size_t k = 0; k < row.size(); ++k) {
                           const int64_t gap = room / (int64_t)(row.size() + 1) / um * um;
                           fill(start + (int64_t)(k + 1) * gap + (int64_t)k * pad);
                           const auto [at, angle] = place(s, x, pad);
                           add(row[k].master, at, angle);
                           // The bond pad over the pad's pin, outside the ring
                           const int64_t b0 = x + ringOf.bondBeside;
                           Point bat = s.angle == 0 ? Point{b0, offset - bond} : s.angle == 90 ? Point{w - offset, b0} : s.angle == 180 ? Point{b0, h - offset} : Point{offset - bond, b0};
                           add(ringOf.bond, bat, 0);
                           const layout::Rect r{bat.x, bat.y, bat.x + bond, bat.y + bond};
                           const layout::LayerKey on = tech.metals[size_t(ringOf.metal)].layer;
                           l.addLayoutShape(cell, view, layout::rectShape(on, r));
                           l.addLayoutShape(cell, view, layout::rectShape({on.first, tech.pinDatatype}, r));
                           oadb::LayoutShape text;
                           text.layer = on.first;
                           text.datatype = tech.textDatatype;
                           text.kind = "text";
                           text.points = {{bat.x + bond / 2, bat.y + bond / 2}};
                           text.text = row[k].name;
                           l.addLayoutShape(cell, view, text);
                           x += pad;
                           ++placed;
                       }
                       fill(end);
                   }
               });
               const int64_t core = offset + depth;
               return QJsonValue(QJsonObject{{"pads", placed}, {"fillers", filled},
                                             {"core", QJsonArray{(double)core, (double)core, (double)(w - core), (double)(h - core)}}});
           }});
    r.add({"layout_seal_ring", "Places the process's seal ring around a die, as its kit has it (chip.seal_ring): on each of its layers a ring stepped at the corners, "
                              "contacts and vias as trenches inside them, short pieces of fill outside, and the die's boundary; on ihp-sg13g2 as IHP's sealring cell draws it. "
                              "Fill goes inside it. "
                              "Makes the cell sealring_<w>x<h> in the library and places it at the origin; returns its name.",
           object({{"library", param("string", "the library")}, {"cell", param("string", "the cell")}},
                  {{"die", param("array", "the die's width and height, [w, h] in microns, whole (default: the pad ring's)")}, {"view", param("string", "the layout view (default layout)")}}),
           [](Context& c, const QJsonObject& a) {
               const std::string lib = a["library"].toString().toStdString(), cell = a["cell"].toString().toStdString();
               const std::string view = a.contains("view") ? a["view"].toString().toStdString() : "layout";
               oadb::Library& l = c.workspace.library(lib);
               if (l.viewType(cell, view) != "layout") throw std::invalid_argument(lib + "/" + cell + "/" + view + " is no layout view");
               const layout::Tech& tech = chipTech(l, lib);
               if (!tech.sealRing) throw std::invalid_argument("the kit " + tech.kit + " describes no seal ring (chip.seal_ring)");
               const layout::SealRing& seal = *tech.sealRing;
               const int64_t um = std::llround(1e-6 / tech.metersPerDbu), step = seal.step;
               const int n = seal.stairs;
               const QJsonArray die = dieOf(a, l, cell, view);
               if (die.size() != 2) throw std::invalid_argument("die is [w, h] in microns");
               for (const auto& v : die)
                   if (v.toDouble(-1) < 1 || v.toDouble() * double(um) < double(seal.least) || v.toDouble() != std::floor(v.toDouble())) throw std::invalid_argument("the die's sides are whole microns, " + std::to_string(std::max<int64_t>(1, seal.least / um)) + " or more");
               const int64_t w = (int64_t)die[0].toDouble() * um, h = (int64_t)die[1].toDouble() * um;
               // A stepped octagon d in from the die's edges, counter-clockwise from the south-west corner's top
               std::vector<std::pair<int, int>> stair;
               for (int k = 0; k <= n; ++k) {
                   stair.push_back({k, n - k});
                   if (k < n) stair.push_back({k + 1, n - k});
               }
               struct Corners { std::vector<Point> sw, se, ne, nw; };
               const auto octagon = [&](int64_t d) {
                   Corners k;
                   for (const auto& [x, y] : stair) {
                       k.sw.push_back({d + x * step, d + y * step});
                       k.ne.push_back({w - d - x * step, h - d - y * step});
                   }
                   for (auto it = stair.rbegin(); it != stair.rend(); ++it) {
                       k.se.push_back({w - d - it->first * step, d + it->second * step});
                       k.nw.push_back({d + it->first * step, h - d - it->second * step});
                   }
                   return k;
               };
               // The ring between d and d + width as one polygon, as IHP's cell has it (Seal.m counts EdgeSeal's polygons): the outer edge
               // counter-clockwise from the south side's middle, a cut to the inner edge, and the inner edge clockwise
               const auto ring = [&](int64_t d, int64_t width) {
                   const Corners o = octagon(d), i = octagon(d + width);
                   const Point a{w / 2, d}, b{w / 2, d + width};
                   std::vector<Point> pts{a};
                   for (const auto* part : {&o.se, &o.ne, &o.nw, &o.sw}) pts.insert(pts.end(), part->begin(), part->end());
                   pts.push_back(a);
                   pts.push_back(b);
                   for (const auto* part : {&i.sw, &i.nw, &i.ne, &i.se}) pts.insert(pts.end(), part->rbegin(), part->rend());
                   pts.push_back(b);
                   return pts;
               };
               const std::string name = "sealring_" + std::to_string(w / um) + "x" + std::to_string(h / um);
               l.change("seal ring around " + cell, [&] {
                   const auto cells = l.cells();
                   if (std::find(cells.begin(), cells.end(), name) == cells.end()) {
                       l.createCell(name);
                       l.createView(name, "layout", "layout");
                       // A ring one step wide as IHP's cell draws it: a bar per side and a box a stair and one more per corner (Seal.m counts EdgeSeal's
                       // pieces with minimum coherence, and a polygon cut to its hole counts twice)
                       const auto boxes = [&](int64_t d) {
                           std::vector<layout::Rect> out;
                           const auto at = [&](int64_t x0, int64_t y0, int64_t x1, int64_t y1) {  // south-west corner frame, mirrored to all four
                               out.push_back({x0, y0, x1, y1});
                               out.push_back({w - x1, y0, w - x0, y1});
                               out.push_back({x0, h - y1, x1, h - y0});
                               out.push_back({w - x1, h - y1, w - x0, h - y0});
                           };
                           for (int k = 0; k <= n; ++k) at(d + k * step, d + (n - k) * step, d + (k + 1) * step, d + std::min(n + 1, n + 2 - k) * step);
                           const int64_t e = d + (n + 1) * step;
                           out.push_back({d, e, d + step, h - e});
                           out.push_back({w - d - step, e, w - d, h - e});
                           out.push_back({e, d, w - e, d + step});
                           out.push_back({e, h - d - step, w - e, h - d});
                           return out;
                       };
                       for (const auto& ly : seal.layers) {
                           if (ly.width == step) {
                               for (const auto& r : boxes(ly.from)) l.addLayoutShape(name, "layout", layout::rectShape(ly.layer, r));
                               continue;
                           }
                           oadb::LayoutShape sh;
                           sh.layer = ly.layer.first;
                           sh.datatype = ly.layer.second;
                           sh.kind = "polygon";
                           sh.points = ring(ly.from, ly.width);
                           l.addLayoutShape(name, "layout", sh);
                       }
                       for (const auto& s : seal.strips) {
                           const int64_t f0 = s.from, f1 = s.from + s.width, e = s.corner, on = s.length;
                           for (int64_t x = e; x + on <= w - e; x += on + s.space)
                               for (const layout::Rect& r : {layout::Rect{x, f0, x + on, f1}, layout::Rect{x, h - f1, x + on, h - f0}}) l.addLayoutShape(name, "layout", layout::rectShape(s.layer, r));
                           for (int64_t y = e; y + on <= h - e; y += on + s.space)
                               for (const layout::Rect& r : {layout::Rect{f0, y, f1, y + on}, layout::Rect{w - f1, y, w - f0, y + on}}) l.addLayoutShape(name, "layout", layout::rectShape(s.layer, r));
                       }
                       if (seal.boundary) l.addLayoutShape(name, "layout", layout::rectShape(*seal.boundary, {0, 0, w, h}));
                   }
                   oadb::LayoutInstance i;
                   i.cell = name;
                   l.addLayoutInstance(cell, view, i);
               });
               return QJsonValue(QString::fromStdString(name));
           }});
    r.add({"kit_install", "Brings a process kit's devices into the workspace as cells to place in a schematic: each with a symbol by what it is, its parameters and its line in a netlist (docs/kits.md). Again after "
                          "the kit changed, it brings them up to date and adds what is new; a symbol you changed stays. analogLib (ideal sources and passives, part_parameters) comes with the first.",
           object({{"kit", QJsonObject{{"type", "string"}, {"x-choices", true}, {"description", "the kit's name (kit_list)"}}}}, {{"library", param("string", "the library to make (default: the process's name)")},
                   {"models", param("string", "for a kit whose models others publish (kit_check says so): the folder they are in (default: the kit's own in the folder OPENVLSI_KIT_MODELS names). Kept with the library, for the next time")},
                   {"osdi", param("string", "for a kit that needs compiled models it does not have: the folder of the .osdi files (default: TREESPICE_OSDI_PATH's). Kept too")}}),
           [](Context& c, const QJsonObject& a) {
               const std::string name = a["kit"].toString().toStdString();
               const kit::KitPtr k = kit::find(name);
               if (!k) throw std::invalid_argument("no process kit " + name + " (kit_list)");
               std::vector<std::string> problems;
               if (k->error.empty()) layout::techOf(*k, &problems);
               if (!k->error.empty() || !problems.empty()) throw std::invalid_argument("the kit " + name + " has a problem: " + (k->error.empty() ? problems.front() : k->error) + " (kit_check)");
               layout::Tech t = layout::techOf(*k, &problems);
               if (t.devices.empty()) throw std::invalid_argument("the kit " + name + " names no devices (devices.cells)");
               const std::string library = a.contains("library") ? a["library"].toString().toStdString() : t.name;
               const auto json = [](const QJsonValue& v) {
                   const QByteArray text = QJsonDocument(QJsonArray{v}).toJson(QJsonDocument::Compact);
                   return text.mid(1, text.size() - 2).toStdString();
               };
               const auto libs = c.workspace.libraries();
               const bool there = std::find(libs.begin(), libs.end(), library) != libs.end();
               if (there && c.workspace.library(library).libraryProp("kit").value_or("") != json(QString::fromStdString(name)))
                   throw std::invalid_argument("the library " + library + " is there already, and is not the kit " + name + "'s: give library another name");
               std::map<std::string, std::string> given;
               for (const char* key : {"models", "osdi"}) {
                   std::string& folder = given[key];
                   if (a.contains(key)) {
                       folder = fs::absolute(a[key].toString().toStdString()).lexically_normal().string();
                       if (!fs::is_directory(folder)) throw std::invalid_argument(std::string(key) + ": there is no folder " + folder);
                   } else if (there) {
                       folder = QJsonDocument::fromJson("[" + QByteArray::fromStdString(c.workspace.library(library).libraryProp(std::string("kit_") + key).value_or("\"\"")) + "]").array().at(0).toString().toStdString();
                   }
               }
               for (auto& [key, folder] : given)  // kept from another computer, or gone
                   if (!fs::is_directory(folder)) folder.clear();
               // the folders of the kits' published models, each by the kit's name, where this computer has them all in one place
               if (const char* env = std::getenv("OPENVLSI_KIT_MODELS"); env && given["models"].empty() && fs::is_directory(fs::path(env) / name)) given["models"] = (fs::path(env) / name).string();
               if (const char* env = std::getenv("TREESPICE_OSDI_PATH"); env && given["osdi"].empty()) given["osdi"] = std::string(env).substr(0, std::string(env).find(':'));
               // none of the folders it asks for: its devices can still be drawn and compared
               const bool bare = given["models"].empty() && std::any_of(t.models.begin(), t.models.end(), [&](const auto& m) { return m.first.rfind("$MODELS", 0) == 0 || kit::text(*k, m.first).find("$MODELS") != std::string::npos; });
               if (bare) t.models.clear();
               const std::vector<Cell> cells = kitCells(*k, t, given, fs::absolute(fs::path(c.workspace.file())).parent_path());  // before the library is touched: a model may not compile, or be missing
               QJsonArray made = withAnalogLib(c), added, silent;
               oadb::Library& l = there ? c.workspace.library(library) : c.workspace.createLibrary(library, (fs::path(c.workspace.file()).parent_path() / (library + ".oalib")).string());
               const auto had = l.cells();
               l.change("install the kit " + name, [&] {
                   l.setLibraryProp("kit", json(QString::fromStdString(name)));
                   for (const auto& [key, folder] : given)
                       if (!folder.empty()) l.setLibraryProp("kit_" + key, json(QString::fromStdString(folder)));
                   for (const Cell& cell : cells) {
                       if (std::find(had.begin(), had.end(), cell.name) == had.end()) {
                           l.createCell(cell.name);
                           l.createView(cell.name, "symbol", "symbol");
                           for (const auto& p : cell.pins) l.addPin(cell.name, "symbol", p);
                           for (const auto& s : cell.shapes) l.addShape(cell.name, "symbol", s);
                           added.append(QString::fromStdString(cell.name));
                       }
                       if (cell.tmpl.empty()) silent.append(QString::fromStdString(cell.name));
                       else {
                           QJsonObject spice{{"prefix", QString::fromStdString(cell.prefix)}, {"template", QString::fromStdString(cell.tmpl)}};
                           if (!cell.models.isEmpty()) spice["models"] = cell.models;
                           l.setCellProp(cell.name, "spice", json(spice));
                       }
                       l.setCellProp(cell.name, "params", json(cell.params));
                       if (const QJsonObject form = kitForm(t, cell.name, cell.params); !form.isEmpty()) l.setCellProp(cell.name, "form", json(form));
                       l.setCellProp(cell.name, "instNamePrefix", json(QString::fromStdString(cell.instPrefix)));
                   }
               });
               if (!there) made.append(QString::fromStdString(library));
               QJsonObject out{{"library", QString::fromStdString(library)}, {"libraries_made", made}, {"added", added}};
               if (!silent.isEmpty()) out["without_netlist"] = silent;  // to draw and compare, not to simulate
               if (!t.models.empty()) out["models"] = cells.front().models;  // what a corner replaces the section of
               if (bare) out["note"] = QString::fromStdString("without its models its devices can be drawn and compared, not simulated: give models, the folder of " + (t.modelsFrom.empty() ? "the process's model files" : "the model files of " + t.modelsFrom));
               else if (t.models.empty()) out["note"] = "the kit names no models (devices.models): its devices can be drawn and compared, not simulated";
               return QJsonValue(out);
           }});
    r.add({"analog_lib_install", "Creates or updates the built-in analogLib library (ideal resistors, capacitors, inductors, voltage/current sources) without requiring an external PDK.",
           object({}, {}),
           [](Context& c, const QJsonObject&) {
               return QJsonValue(withAnalogLib(c));
           }});
    r.add({"pdk_install", "Creates the libraries analogLib (ideal sources and passives) and a PDK's device library (sg13g2 for "
                          "IHP SG13G2: lv/hv MOS, MIM cap, poly resistors; asap7 / asap5 for the FinFET and nanowire PDKs: "
                          "nmos/pmos x slvt/lvt/rvt/sram), each cell a symbol with its spice template, defaults and model files; "
                          "returns the libraries and the PDK's model files for corners (and SG13G2's for Monte Carlo).",
           object({{"pdk", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"ihp-sg13g2", "asap7", "asap5"}}, {"description", "the PDK"}}},
                   {"root", param("string", "the PDK's directory: ihp-sg13g2 (holding libs.tech), asap7_pdk_r1p7 or asap5PDK_r0p4 "
                                            "(holding models/hspice)")},
                   {"osdi", param("string", "the file of the compiled model the MOS devices load: psp103.osdi (SG13G2; the resistors load r3_cmc.osdi from "
                                            "beside it), bsimcmg107.osdi (ASAP7, ASAP5: tests/build_osdi.sh)")}}),
           [](Context& c, const QJsonObject& a) {
               const fs::path root(a["root"].toString().toStdString()), models = root / "libs.tech" / "ngspice" / "models";
               const std::string osdi = fs::absolute(a["osdi"].toString().toStdString()).string();
               const std::string kind = a["pdk"].toString().toStdString();
               if (kind != "ihp-sg13g2") {
                   const FinPdk& pdk = finPdk(kind);
                   const fs::path cards = root / "models" / "hspice";
                   for (const auto& [sec, file] : pdk.corners)
                       if (!fs::is_regular_file(cards / file))
                           throw std::invalid_argument("pdk_install: no " + (cards / file).string() + " (is root the " + kind + " PDK's directory?)");
                   if (!fs::is_regular_file(osdi)) throw std::invalid_argument("pdk_install: no OSDI model at " + osdi);
                   const fs::path lib = fs::absolute(fs::path(c.workspace.file()).parent_path()) / (kind + ".lib");
                   writeFinCorners(pdk, cards, lib);
                   QJsonArray libs = withAnalogLib(c);
                   libs.append(install(c, kind, finfets(pdk, osdi, lib), {}));
                   QJsonArray corners;
                   for (const auto& [sec, file] : pdk.corners) corners.append(QString::fromStdString(sec));
                   c.workspace.save();
                   return QJsonValue(QJsonObject{{"libraries", libs}, {"models", QJsonObject{{"osdi", QString::fromStdString(osdi)},
                                                 {"mos", QString::fromStdString(lib.string())}, {"corners", corners}}}});
               }
               for (const char* f : {"cornerMOSlv.lib", "cornerMOShv.lib", "cornerRES.lib", "cornerCAP.lib"})
                   if (!fs::is_regular_file(models / f)) throw std::invalid_argument("pdk_install: no " + (models / f).string() + " (is root the ihp-sg13g2 directory?)");
               if (!fs::is_regular_file(osdi)) throw std::invalid_argument("pdk_install: no OSDI model at " + osdi);
               const fs::path dir = fs::absolute(fs::path(c.workspace.file()).parent_path());
               const fs::path lv = dir / "sg13g2_lv.lib", hv = dir / "sg13g2_hv.lib";
               writeMosCorners(models, "lv", lv);
               writeMosCorners(models, "hv", hv);
               QJsonArray libs = withAnalogLib(c);
               libs.append(install(c, "sg13g2", sg13g2(models, osdi, lv, hv), {{"mc_mismatch", "0"}}));
               auto path = [](const fs::path& f) { return QString::fromStdString(f.string()); };
               // what a corner or a Monte Carlo run selects: a section of these files, and the mismatch switch
               const QJsonObject pdkModels{{"osdi", QString::fromStdString(osdi)}, {"mos_lv", path(lv)}, {"mos_hv", path(hv)},
                                           {"res", path(models / "cornerRES.lib")}, {"cap", path(models / "cornerCAP.lib")},
                                           {"corners", QJsonArray{"mos_tt", "mos_ss", "mos_ff", "mos_sf", "mos_fs"}},
                                           {"montecarlo", QJsonObject{{"mos", "mos_tt_stat_mismatch"}, {"mos_process", "mos_tt_stat"},
                                                                      {"mos_mismatch", "mos_tt_mismatch"}, {"res", "res_stat"}, {"cap", "cap_typ_stat"},
                                                                      {"mismatch_variable", "mc_mismatch"}}}};
               c.workspace.save();
               return QJsonValue(QJsonObject{{"libraries", libs}, {"models", pdkModels}});
           }});
}

}  // namespace cmd
