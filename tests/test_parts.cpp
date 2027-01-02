// test_parts: analogLib's sources and parts, each simulated on TreeSPICE and compared with its closed form; the wave preview against the same
// forms; what a part cannot be given is refused.
#include "cmd/registry.h"
#include "oadb/oadb.h"
#include "sim/parts.h"

#include <QJsonArray>
#include <QJsonDocument>

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <string>
#include <unistd.h>

static int g_fail = 0;
static void check(bool ok, const std::string& what) {
    std::printf("  [%s] %s\n", ok ? "PASS" : "FAIL", what.c_str());
    if (!ok) ++g_fail;
}
static bool has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }
static std::string num(double v) { char b[32]; std::snprintf(b, sizeof b, "%.3g", v); return b; }

int main() {
    namespace fs = std::filesystem;
    const double pi = 3.141592653589793;
    const fs::path dir = fs::temp_directory_path() / ("parts test " + std::to_string(::getpid()));
    fs::remove_all(dir);
    fs::create_directories(dir);
    cmd::Registry r;
    cmd::addCoreCommands(r);
    cmd::addSchematicCommands(r);
    cmd::addSimulationCommands(r);
    cmd::addAdeCommands(r);
    cmd::addKitCommands(r);
    cmd::addPdkCommands(r);
    auto ws = oadb::Workspace::load((dir / "openvlsi.libs").string());
    cmd::Context ctx{ws, OPENVLSI_TREESPICE};
    auto must = [&](const char* name, const QJsonObject& a) {
        const cmd::Result res = r.call(ctx, name, a);
        if (!res.ok) check(false, std::string(name) + " must succeed: " + res.error.toStdString());
        return res.value;
    };
    auto error = [&](const char* name, const QJsonObject& a) {
        const cmd::Result res = r.call(ctx, name, a);
        return res.ok ? std::string() : res.error.toStdString();
    };

    must("kit_install", {{"kit", "ihp-sg13g2"}});  // analogLib comes with it
    must("library_create", {{"library", "t"}, {"path", "t.oalib"}});

    // every part: a symbol whose pins the netlist can take, and a form of its parameters
    const QJsonArray table = must("part_parameters", {}).toArray();
    QStringList cells;
    for (const auto& c : must("cell_list", {{"library", "analogLib"}}).toArray()) cells << c.toString();
    std::string missing;
    for (const auto& p : table) {
        const QString cell = p.toObject()["cell"].toString();
        if (!cells.contains(cell)) missing += " " + cell.toStdString();
        else if (!p.toObject()["parameters"].toArray().isEmpty()) {
            const QJsonObject form = must("cell_prop_get", {{"library", "analogLib"}, {"cell", cell}, {"key", "form"}}).toObject();
            if (form["fields"].toArray().size() != p.toObject()["parameters"].toArray().size()) missing += " form:" + cell.toStdString();
        }
    }
    check(missing.empty() && table.size() == cells.size(), "every part of the table is a cell of analogLib with its form, and every cell is in the table:" + missing);

    struct Part { QString name, master; std::vector<std::pair<QString, QString>> nets; QJsonObject params; };
    auto bench = [&](const QString& cell, const std::vector<Part>& parts) {
        must("cell_create", {{"library", "t"}, {"cell", cell}});
        must("view_create", {{"library", "t"}, {"cell", cell}, {"view", "schematic"}, {"type", "schematic"}});
        int x = 0;
        for (const Part& p : parts) {
            must("instance_add", {{"library", "t"}, {"cell", cell}, {"view", "schematic"}, {"master_library", "analogLib"}, {"master_cell", p.master},
                                  {"name", p.name}, {"x", x}, {"y", 0}, {"params", p.params}});
            const QJsonObject symbol = must("view_get", {{"library", "analogLib"}, {"cell", p.master}, {"view", "symbol"}}).toObject();
            for (const auto& [pin, net] : p.nets)
                for (const auto& sv : symbol["pins"].toArray()) {
                    const QJsonObject s = sv.toObject();
                    if (s["name"] != pin) continue;
                    const QJsonArray at = s["at"].toArray();
                    const QJsonValue px = at.isEmpty() ? s["x"] : at[0], py = at.isEmpty() ? s["y"] : at[1];
                    must("label_add", {{"library", "t"}, {"cell", cell}, {"view", "schematic"}, {"name", net}, {"x", x + px.toInt()}, {"y", py.toInt()}});
                }
            x += 2000;
        }
    };
    const auto netlist = [&](const QString& cell) { return must("netlist", {{"library", "t"}, {"cell", cell}, {"view", "schematic"}}).toString().toStdString(); };
    const auto run = [&](const QString& cell, const QString& card) {
        const QJsonObject res = must("simulate", {{"library", "t"}, {"cell", cell}, {"view", "schematic"}, {"cards", QJsonArray{card}}}).toObject();
        if (res.isEmpty()) return QJsonObject();
        return must("results_get", {{"run", res["run"]}, {"plot", 0}}).toObject()["vectors"].toObject();
    };
    const auto column = [](const QJsonObject& v, const char* name) {
        std::vector<double> out;
        for (const auto& x : v[name].toArray()) out.push_back(x.toDouble());
        return out;
    };

    // ── the time sources into 1 kohm: a voltage is the waveform, a current times 1 kohm is ──
    struct Source { const char* cell; QJsonObject params; double stop; std::function<double(double)> f; };
    const auto sine = [&](double vo) { return [=](double t) { const double tt = t - 1e-6; return tt <= 0 ? vo + 2 * std::sin(pi / 6) : vo + 2 * std::exp(-tt * 1e5) * std::sin(2 * pi * 1e6 * tt + pi / 6); }; };
    const auto pulse = [](double t) {
        double tt = t - 2e-9;
        if (tt <= 0) return 0.2;
        tt = std::fmod(tt, 20e-9);
        return tt < 1e-9 ? 0.2 + 0.8 * tt / 1e-9 : tt < 6e-9 ? 1.0 : tt < 8e-9 ? 1.0 - 0.8 * (tt - 6e-9) / 2e-9 : 0.2;
    };
    const auto pwl = [](double t) { return t <= 1e-9 ? t / 1e-9 : t <= 5e-9 ? 1.0 : t <= 9e-9 ? 1.0 - 1.5 * (t - 5e-9) / 4e-9 : -0.5; };
    const auto expo = [](double t) {
        if (t <= 2e-9) return 0.0;
        const double a = 1 - std::exp(-(t - 2e-9) / 3e-9);
        return t <= 10e-9 ? a : a - (1 - std::exp(-(t - 10e-9) / 2e-9));
    };
    const auto am = [&](double t) { const double tt = t - 100e-9; return tt <= 0 ? 0.0 : 0.3 + std::sin(2 * pi * 20e6 * tt) * (1 + 0.5 * std::sin(2 * pi * 1e6 * tt)); };
    const auto fm = [&](double t) { return t <= 0 ? 0.0 : 0.1 + std::sin(2 * pi * 20e6 * t + 5 * std::sin(2 * pi * 1e6 * t)); };  // AM and FM are 0, not the offset, until they start
    const auto bits = [](bool repeat) {
        return [repeat](double t) {
            const std::string b = "10110";
            const double T = 10e-9, td = 5e-9;
            const long n = (long)b.size();
            const auto level = [&](long k) { return b[(size_t)(repeat ? ((k % n) + n) % n : std::clamp(k, 0L, n - 1))] == '1' ? 1.8 : 0.2; };
            if (t < td) return repeat ? level(n - 1) : level(0);
            const long k = (long)std::floor((t - td) / T);
            const double in = t - td - (double)k * T, before = k == 0 && !repeat ? level(0) : level(k - 1);
            return in < 1e-9 ? before + (level(k) - before) * in / 1e-9 : level(k);
        };
    };
    const QJsonObject sinP{{"va", "2"}, {"freq", "1meg"}, {"td", "1u"}, {"theta", "1e5"}, {"phase", "30"}};
    const QJsonObject pulseP{{"v1", "0.2"}, {"v2", "1"}, {"td", "2n"}, {"tr", "1n"}, {"tf", "2n"}, {"pw", "5n"}, {"per", "20n"}};
    const QJsonObject pwlP{{"points", "0 0 1n 1 5n 1 9n -0.5"}};
    const QJsonObject expP{{"v1", "0"}, {"v2", "1"}, {"td1", "2n"}, {"tau1", "3n"}, {"td2", "10n"}, {"tau2", "2n"}};
    const QJsonObject amP{{"vo", "0.3"}, {"vmo", "1"}, {"vma", "0.5"}, {"fm", "1meg"}, {"fc", "20meg"}, {"td", "100n"}};
    const QJsonObject fmP{{"vo", "0.1"}, {"va", "1"}, {"fc", "20meg"}, {"mdi", "5"}, {"fm", "1meg"}};
    const auto bitP = [](const char* repeat) { return QJsonObject{{"bits", "1 0 11_0"}, {"rate", "100meg"}, {"v0", "0.2"}, {"v1", "1.8"}, {"tr", "1n"}, {"td", "5n"}, {"repeat", repeat}}; };
    const auto with = [](QJsonObject a, const char* k, const char* v) { a[k] = v; return a; };
    std::vector<Source> sources{
        {"vsin", with(sinP, "vdc", "0.5"), 4e-6, sine(0.5)}, {"isin", with(sinP, "idc", "0.5"), 4e-6, sine(0.5)}, {"vpulse", pulseP, 50e-9, pulse}, {"ipulse", pulseP, 50e-9, pulse},
        {"vpwl", pwlP, 12e-9, pwl}, {"ipwl", pwlP, 12e-9, pwl}, {"vexp", expP, 25e-9, expo}, {"iexp", expP, 25e-9, expo}, {"vam", amP, 1.5e-6, am}, {"iam", amP, 1.5e-6, am},
        {"vfm", fmP, 1.5e-6, fm}, {"ifm", fmP, 1.5e-6, fm}, {"vbit", bitP("1"), 130e-9, bits(true)}, {"vbit", bitP("0"), 90e-9, bits(false)}, {"ibit", bitP("1"), 130e-9, bits(true)}};
    int n = 0;
    for (const Source& s : sources) {
        const bool current = s.cell[0] == 'i';
        const QString cell = QString("w%1").arg(++n);
        bench(cell, {{"S0", s.cell, {{"PLUS", current ? "gnd!" : "out"}, {"MINUS", current ? "out" : "gnd!"}}, s.params}, {"R0", "res", {{"PLUS", "out"}, {"MINUS", "gnd!"}}, {{"r", current ? "1" : "1k"}}}});
        const QString step = QString::number(s.stop / 2000, 'g', 6);
        const QJsonObject v = run(cell, ".tran " + step + " " + QString::number(s.stop, 'g', 6) + " 0 " + step);
        const std::vector<double> t = column(v, "time"), out = column(v, "v(out)");
        double worst = 0, preview = 0;
        const double jump = s.cell[1] == 'a' ? 100e-9 : -1;  // AM steps from 0 to its offset where it starts
        for (size_t k = 0; k < t.size(); ++k)
            if (std::abs(t[k] - jump) > 1e-12) worst = std::max(worst, std::abs(out[k] - s.f(t[k])));
        std::map<std::string, std::string> p;
        for (auto it = s.params.begin(); it != s.params.end(); ++it) p[it.key().toStdString()] = it.value().toString().toStdString();
        const sim::SourceWave w = sim::partWave(s.cell, p, s.stop, 500);
        for (size_t k = 0; k < w.t.size(); ++k) preview = std::max(preview, std::abs(w.v[k] - s.f(w.t[k])));
        check(t.size() > 500 && worst < 2e-3 && preview < 1e-6,
              std::string(s.cell) + ": TreeSPICE's wave is its closed form (worst " + num(worst) + " over " + std::to_string(t.size()) + " points), the preview's too (" + num(preview) + ")");
    }

    // ── controlled sources: 0.3 V of control, or 0.3 mA through a probe, into 1 kohm ──
    const std::vector<std::pair<QString, QString>> load{{"PLUS", "gnd!"}, {"MINUS", "out"}}, across{{"PLUS", "out"}, {"MINUS", "gnd!"}},
        controlled{{"PLUS", "out"}, {"MINUS", "gnd!"}, {"NCP", "c"}, {"NCN", "gnd!"}}, injecting{{"PLUS", "gnd!"}, {"MINUS", "out"}, {"NCP", "c"}, {"NCN", "gnd!"}};
    const std::vector<Part> control{{"VC", "vdc", {{"PLUS", "a"}, {"MINUS", "gnd!"}}, {{"vdc", "0.3"}}}, {"IP", "iprobe", {{"PLUS", "a"}, {"MINUS", "c"}}, {}},
                                    {"RC", "res", {{"PLUS", "c"}, {"MINUS", "gnd!"}}, {{"r", "1k"}}}, {"RL", "res", across, {{"r", "1k"}}}};
    const auto op = [&](const char* cell, Part part, double want, const char* what) {
        std::vector<Part> parts = control;
        parts.push_back(std::move(part));
        bench(cell, parts);
        const std::vector<double> v = column(run(cell, ".op"), "v(out)");
        check(v.size() == 1 && std::abs(v[0] - want) < 1e-6 * std::max(1.0, std::abs(want)), std::string(what) + ": " + num(v.empty() ? NAN : v[0]) + ", wanted " + num(want));
    };
    op("e", {"E0", "vcvs", controlled, {{"gain", "3"}}}, 0.9, "vcvs: 3 times 0.3 V");
    op("g", {"G0", "vccs", injecting, {{"gm", "2m"}}}, 0.6, "vccs: 2 mS times 0.3 V into 1 kohm");
    op("f", {"F0", "cccs", load, {{"probe", "IP"}, {"gain", "4"}}}, 1.2, "cccs: 4 times the probe's 0.3 mA");
    op("h", {"H0", "ccvs", across, {{"probe", "IP"}, {"rm", "5k"}}}, 1.5, "ccvs: 5 kohm times the probe's 0.3 mA");
    op("bv", {"B0", "bvsource", across, {{"expr", "2 * v(c)^2 + i(VIP)*1k"}}}, 2 * 0.09 + 0.3, "bvsource: 2 v(c)^2 + the probe's current");
    op("bi", {"B0", "bisource", load, {{"expr", "1m * tanh(v(c))"}}}, std::tanh(0.3), "bisource: 1 mA tanh(v(c))");

    // ── switches: 1 ohm closed, 1 Meg open, against 1 kohm from 1 V, each side of the threshold ──
    for (const auto& [cell, vc, closed] : {std::tuple{"sw_on", "0.8", true}, {"sw_off", "0.2", false}}) {
        bench(cell, {{"V1", "vdc", {{"PLUS", "in"}, {"MINUS", "gnd!"}}, {{"vdc", "1"}}}, {"VC", "vdc", {{"PLUS", "c"}, {"MINUS", "gnd!"}}, {{"vdc", vc}}},
                     {"S0", "sw", {{"PLUS", "in"}, {"MINUS", "out"}, {"NCP", "c"}, {"NCN", "gnd!"}}, {{"vt", "0.5"}, {"ron", "1"}, {"roff", "1meg"}}},
                     {"RL", "res", across, {{"r", "1k"}}}});
        const std::vector<double> v = column(run(cell, ".op"), "v(out)");
        const double want = 1000.0 / (1000 + (closed ? 1 : 1e6));
        check(v.size() == 1 && std::abs(v[0] - want) < 1e-5, std::string("sw, control ") + vc + " V: " + num(v.empty() ? NAN : v[0]) + ", wanted " + num(want));
    }
    for (const auto& [cell, vc, closed] : {std::tuple{"isw_on", "2", true}, {"isw_off", "0.5", false}}) {  // vc volts over 1 kohm: mA
        bench(cell, {{"V1", "vdc", {{"PLUS", "in"}, {"MINUS", "gnd!"}}, {{"vdc", "1"}}}, {"VC", "vdc", {{"PLUS", "a"}, {"MINUS", "gnd!"}}, {{"vdc", vc}}},
                     {"IP", "iprobe", {{"PLUS", "a"}, {"MINUS", "c"}}, {}}, {"RC", "res", {{"PLUS", "c"}, {"MINUS", "gnd!"}}, {{"r", "1k"}}},
                     {"W0", "isw", {{"PLUS", "in"}, {"MINUS", "out"}}, {{"probe", "IP"}, {"it", "1m"}, {"ron", "1"}, {"roff", "1meg"}}}, {"RL", "res", across, {{"r", "1k"}}}});
        const std::vector<double> v = column(run(cell, ".op"), "v(out)");
        const double want = 1000.0 / (1000 + (closed ? 1 : 1e6));
        check(v.size() == 1 && std::abs(v[0] - want) < 1e-5, std::string("isw, control ") + vc + " mA: " + num(v.empty() ? NAN : v[0]) + ", wanted " + num(want));
    }

    // ── coupled inductors: two loops at 1 MHz, against V = (R1 + jwL1) I1 + jwM I2, 0 = jwM I1 + (R2 + jwL2) I2 ──
    bench("k", {{"V1", "vdc", {{"PLUS", "in"}, {"MINUS", "gnd!"}}, {{"vdc", "0"}, {"acm", "1"}}}, {"R1", "res", {{"PLUS", "in"}, {"MINUS", "p"}}, {{"r", "50"}}},
                {"L0", "mutual", {{"P1", "p"}, {"N1", "gnd!"}, {"P2", "s"}, {"N2", "gnd!"}}, {{"l1", "10u"}, {"l2", "40u"}, {"k", "0.8"}}},
                {"R2", "res", {{"PLUS", "s"}, {"MINUS", "gnd!"}}, {{"r", "200"}}}});
    {
        const QJsonObject v = run("k", ".ac lin 1 1meg 1meg");
        const std::complex<double> got(v["v(s)"].toObject()["re"].toArray().at(0).toDouble(), v["v(s)"].toObject()["im"].toArray().at(0).toDouble());
        const std::complex<double> j(0, 2 * pi * 1e6), m = j * (0.8 * std::sqrt(10e-6 * 40e-6)), z1 = 50.0 + j * 10e-6, z2 = 200.0 + j * 40e-6;
        const std::complex<double> i2 = -m / (z1 * z2 - m * m), want = -i2 * 200.0;
        check(std::abs(got - want) < 1e-6 * std::abs(want), "mutual: the secondary is " + num(std::abs(got)) + ", wanted " + num(std::abs(want)));
    }

    // ── a matched transmission line: the step arrives td later, halved ──
    bench("tl", {{"V1", "vpwl", {{"PLUS", "s"}, {"MINUS", "gnd!"}}, {{"points", "0 0 1n 0 1.1n 1"}}}, {"RS", "res", {{"PLUS", "s"}, {"MINUS", "a"}}, {{"r", "50"}}},
                 {"T0", "tline", {{"P1", "a"}, {"N1", "gnd!"}, {"P2", "b"}, {"N2", "gnd!"}}, {{"z0", "50"}, {"td", "3n"}}}, {"RL", "res", {{"PLUS", "b"}, {"MINUS", "gnd!"}}, {{"r", "50"}}}});
    {
        const QJsonObject v = run("tl", ".tran 0.1n 8n 0 0.05n");
        const std::vector<double> t = column(v, "time"), out = column(v, "v(b)");
        double worst = 0;
        for (size_t k = 0; k < t.size(); ++k) {
            const double x = t[k] - 3e-9, want = 0.5 * (x <= 1e-9 ? 0 : x >= 1.1e-9 ? 1 : (x - 1e-9) / 0.1e-9);
            if (std::abs(x - 1.05e-9) > 0.1e-9) worst = std::max(worst, std::abs(out[k] - want));
        }
        check(t.size() > 100 && worst < 2e-3, "tline: 3 ns later at half the step (worst " + num(worst) + ")");
    }

    // ── what is refused ──
    const auto refused = [&](const char* cell, const Part& p, const char* why) {
        bench(cell, {p, {"R9", "res", {{"PLUS", "out"}, {"MINUS", "gnd!"}}, {}}});
        const std::string e = error("netlist", {{"library", "t"}, {"cell", cell}, {"view", "schematic"}});
        check(has(e, why), std::string("refused (") + why + "): " + e);
    };
    refused("x1", {"F0", "cccs", load, {{"probe", "nothing"}}}, "names a voltage source");
    refused("x2", {"V0", "vpwl", across, {{"points", "0 0 1n"}}}, "pairs of a time and a value");
    refused("x3", {"V0", "vpwl", across, {{"points", "0 0 1n x"}}}, "not a number");
    refused("x4", {"V0", "vbit", across, {{"bits", "012"}}}, "bits holds 0 and 1");
    refused("x5", {"V0", "vbit", across, {{"rate", "1g"}, {"tr", "2n"}}}, "shorter than a bit");
    refused("x6", {"B0", "bvsource", across, {{"expr", "1; .include x"}}}, "one line");
    // an analogLib made before: its sine source gets the delay, damping and phase, so none set on it is left out
    must("cell_prop_set", {{"library", "analogLib"}, {"cell", "vsin"}, {"key", "spice"},
                           {"value", QJsonObject{{"prefix", "V"}, {"template", "[|PLUS] [|MINUS] dc [@vdc] [@acm:ac %] sin([@vdc] [@va] [@freq])"}}}});
    bench("old", {{"S0", "vsin", across, {{"td", "1u"}}}, {"R0", "res", across, {}}});
    must("kit_install", {{"kit", "ihp-sg13g2"}});
    check(has(netlist("old"), "sin(0 1 1k 1u 0 0)"), "an older analogLib is brought up to date: " + netlist("old"));

    check(has(error("part_wave", {{"cell", "res"}}), "not a source") && has(error("part_wave", {{"cell", "vpwl"}, {"params", QJsonObject{{"points", "1n 0 0 1"}}}}), "must not go back") &&
              has(error("part_wave", {{"cell", "vfm"}, {"params", QJsonObject{{"mdi", "100"}}}}), "modulation index") && has(error("part_parameters", {{"cell", "warp"}}), "no part"),
          "the preview refuses what it cannot draw, with the reason");

    fs::remove_all(dir);
    std::printf("%s (%d failure%s)\n", g_fail ? "FAILED" : "OK", g_fail, g_fail == 1 ? "" : "s");
    return g_fail ? 1 : 0;
}
