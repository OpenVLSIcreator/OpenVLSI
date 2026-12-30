// test_forms: simulation set up by forms. The table of analyses (sim/analyses.h): every one, its standard values filled in and its nets and
// sources named, forms a card that TreeSPICE runs on a small circuit of analogLib's parts; what is missing or out of range is refused with its
// reason; the typed form and the fields hold the same.
#include "cmd/registry.h"
#include "oadb/oadb.h"
#include "sim/analyses.h"

#include <QJsonArray>
#include <QJsonDocument>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <unistd.h>

static int g_fail = 0;
static void check(bool ok, const std::string& what) {
    std::printf("  [%s] %s\n", ok ? "PASS" : "FAIL", what.c_str());
    if (!ok) ++g_fail;
}
static bool has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

int main() {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / ("forms test " + std::to_string(::getpid()));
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

    must("kit_install", {{"kit", "ihp-sg13g2"}});  // analogLib comes with it; no model files needed
    must("library_create", {{"library", "t"}, {"path", "t.oalib"}});
    struct Part { const char* name; const char* master; const char* plus; const char* minus; QJsonObject params; };
    auto bench = [&](const char* cell, const std::vector<Part>& parts) {
        must("cell_create", {{"library", "t"}, {"cell", cell}});
        must("view_create", {{"library", "t"}, {"cell", cell}, {"view", "schematic"}, {"type", "schematic"}});
        int x = 0;
        for (const Part& p : parts) {
            must("instance_add", {{"library", "t"}, {"cell", cell}, {"view", "schematic"}, {"master_library", "analogLib"}, {"master_cell", p.master},
                                  {"name", p.name}, {"x", x}, {"y", 0}, {"params", p.params}});
            for (auto [net, y] : {std::pair{p.minus, -100}, std::pair{p.plus, 100}})
                must("label_add", {{"library", "t"}, {"cell", cell}, {"view", "schematic"}, {"name", net}, {"x", x}, {"y", y}});
            x += 1000;
        }
        must("view_create", {{"library", "t"}, {"cell", cell}, {"view", "ade"}, {"type", "maestro"}});
    };
    // an RC with a source, a probe in a loop through it (stb), and two ports about a resistor (sp)
    bench("rc", {{"V0", "vsin", "in", "gnd!", {{"freq", "1meg"}, {"va", "0.1"}, {"acm", "1"}}}, {"R0", "res", "in", "out", {{"r", "1k"}}}, {"C0", "cap", "out", "gnd!", {{"c", "159p"}}}});
    bench("ports", {{"P1", "port", "a", "gnd!", {{"num", "1"}, {"acm", "1"}}}, {"R0", "res", "a", "b", {{"r", "50"}}}, {"P2", "port", "b", "gnd!", {{"num", "2"}}}});
    bench("loop", {{"V0", "vdc", "in", "gnd!", {{"vdc", "1"}, {"acm", "1"}}}, {"R0", "res", "drive", "out", {{"r", "1k"}}}, {"C0", "cap", "out", "gnd!", {{"c", "1n"}}},
                   {"I0", "iprobe", "out", "fb", {}}, {"R1", "res", "fb", "gnd!", {{"r", "1meg"}}}});
    must("instance_add", {{"library", "t"}, {"cell", "loop"}, {"view", "schematic"}, {"master_library", "analogLib"}, {"master_cell", "vcvs"}, {"name", "E0"}, {"x", 8000}, {"y", 0}, {"params", QJsonObject{{"gain", "10"}}}});
    for (auto [net, x, y] : {std::tuple{"drive", 8000, 100}, std::tuple{"gnd!", 8000, -100}, std::tuple{"in", 7900, 50}, std::tuple{"fb", 7900, -50}})
        must("label_add", {{"library", "t"}, {"cell", "loop"}, {"view", "schematic"}, {"name", net}, {"x", x}, {"y", y}});

    const QJsonArray forms = must("analysis_forms", {}).toArray();
    check(forms.size() == 14, "the table has every analysis ADE takes: " + std::to_string(forms.size()));
    const QJsonObject names = must("analysis_names", {{"library", "t"}, {"cell", "rc"}, {"view", "schematic"}}).toObject();
    check(names["nets"].toArray() == QJsonArray{"0", "in", "out"} && names["vsources"].toArray() == QJsonArray{"V0"} && names["resistors"].toArray() == QJsonArray{"R0"},
          "a design's nets and sources by name: " + QJsonDocument(names).toJson(QJsonDocument::Compact).toStdString());

    check(must("analysis_names", {{"library", "t"}, {"cell", "loop"}, {"view", "schematic"}}).toObject()["vsources"].toArray().contains("VI0"), "a probe is offered by its element's name");

    // each form as it opens: the standard values, and where the design must say, a net or a source of it
    const auto filled = [&](const QJsonObject& form) {
        QJsonObject a{{"type", form["type"]}};
        const QString type = form["type"].toString();
        for (const auto& fv : form["fields"].toArray()) {
            const QJsonObject f = fv.toObject();
            const QString name = f["name"].toString();
            QString v = f["standard"].toString();
            if (name == "source") v = "V0";
            if (name == "probe") v = "VI0";  // the element's name, as analysis_names offers it
            if (name == "output") v = "v(out)";
            if (name == "in1") v = "in";
            if (name == "out1") v = "out";
            if (!v.isEmpty()) a[name] = v;
        }
        return a;
    };
    QJsonObject pssFilled;
    for (const auto& fv : forms)
        if (fv.toObject()["type"] == "pss") pssFilled = filled(fv.toObject());
    for (const auto& fv : forms) {
        const QJsonObject form = fv.toObject();
        const QString type = form["type"].toString();
        const std::string t = type.toStdString();
        const QJsonObject a = filled(form);
        const std::string card = must("analysis_card", {{"analysis", a}}).toString().toStdString();
        QJsonArray analyses{a};
        if (type == "pac" || type == "pnoise") analyses = {pssFilled, a};
        const QString cell = type == "stb" ? "loop" : type == "sp" ? "ports" : "rc";
        const QJsonObject view{{"library", "t"}, {"cell", cell}, {"view", "ade"}};
        QJsonObject set = view;
        set["setup"] = QJsonObject{{"tests", QJsonArray{QJsonObject{{"name", "t"}, {"design", "t/" + cell + "/schematic"}, {"analyses", analyses}}}}};
        must("ade_setup_set", set);
        const QJsonObject history = must("ade_run", view).toObject();
        const QJsonObject point = history["points"].toArray().at(0).toObject();
        if (type == "pz") {
            const auto pz = [&](const char* e) { return must("wave_eval", {{"run", point["dir"]}, {"expression", e}}); };
            const double want = -1 / (2 * M_PI * 1e3 * 159e-12);
            const QString over = r.call(ctx, "wave_eval", {{"run", point["dir"]}, {"expression", "PZ(zero, 1)"}}).error;
            check(point["status"] == "done" && std::abs(pz("PZ(pole, 1)").toDouble() / want - 1) < 1e-6 && std::abs(pz("mag(PZ(pole, 1))").toDouble() / -want - 1) < 1e-6 &&
                      pz("PZ(pole)").toObject()["x"].toArray().size() == 1 && has(over.toStdString(), "found 0 zeros"),
                  "pz: '" + card + "' gives the RC's pole, " + std::to_string(pz("PZ(pole, 1)").toDouble()) + " Hz (" + std::to_string(want) + "), and says it has no zero: " + over.toStdString());
        } else {
            check(point["status"] == "done", t + ": TreeSPICE runs '" + card + "' " + point["error"].toString().toStdString());
        }
        // the typed form holds the same
        QString why;
        const QString text = sim::analysesText(analyses);
        const QJsonArray back = sim::parseAnalyses(text, why);
        check(why.isEmpty() && back == analyses, t + ": '" + text.toStdString() + "' read back is the same " + why.toStdString());

        // what is missing or out of range, field by field, is refused with its name
        std::string bad;
        const auto refused = [&](QJsonObject x, const std::string& field, const std::string& why) {
            const std::string e = error("analysis_card", {{"analysis", x}});
            if (!has(e, field) || !has(e, why)) bad += " [" + field + " " + why + ": '" + e + "']";
        };
        for (const auto& f : form["fields"].toArray()) {
            const QJsonObject o = f.toObject();
            const std::string name = o["name"].toString().toStdString(), kind = o["kind"].toString().toStdString();
            QJsonObject x = a;
            if (o["required"].toBool()) {
                x.remove(o["name"].toString());
                refused(x, name, "needs");
            }
            const auto put = [&](const char* v, const std::string& why) {
                QJsonObject y = a;
                y[o["name"].toString()] = v;
                refused(y, name, why);
            };
            if (kind == "positive" || kind == "positives") put("-1", "above 0"), put("abc", "not a number");
            if (kind == "nonneg") put("-1", "0 or more");
            if (kind == "count" || kind == "counts") put("0", ">= 1"), put("2.5", ">= 1");
            if (kind == "whole") put("-1", ">= 0");
            if (kind == "number") put("1.2.3x!", "not a number");
            if (kind == "choice") put("zzz", "choices");
            if (kind == "flag") put("yes", "0 or 1");
            if (kind == "voltage") put("out", "v(net)");
            if (kind == "output") put("out", "v(net)");
            if (kind == "node" || kind == "source") put("a(b", "not a name");
        }
        QJsonObject x = a;
        x["colour"] = "red";
        refused(x, "colour", "unknown key");
        check(bad.empty(), t + ": every bad field refused" + bad);
    }

    // what holds between fields
    const auto says = [&](QJsonObject a, const char* part) { return has(error("analysis_card", {{"analysis", a}}), part); };
    check(says({{"type", "ac"}, {"sweep", "dec"}, {"points", "10"}, {"start", "0"}, {"stop", "1g"}}, "above 0 Hz") &&
              says({{"type", "ac"}, {"sweep", "lin"}, {"points", "10"}, {"start", "1meg"}, {"stop", "1k"}}, "below the start") &&
              says({{"type", "dc"}, {"source", "V0"}, {"start", "0"}, {"stop", "1"}, {"step", "-0.1"}}, "leads away") &&
              says({{"type", "dc"}, {"source", "V0"}, {"start", "0"}, {"stop", "1"}, {"step", "0"}}, "not be 0") &&
              says({{"type", "tran"}, {"step", "2u"}, {"stop", "1u"}}, "longer than the whole run") &&
              says({{"type", "tran"}, {"step", "1n"}, {"stop", "1u"}, {"start", "2u"}}, "not before the stop") &&
              says({{"type", "hb"}, {"tones", "1meg 2meg"}, {"harms", "3 3 3"}}, "one per tone"),
          "between fields: a dec sweep from 0, a stop below its start, a step the wrong way, a tran shorter than its step");
    check(must("analysis_card", {{"analysis", QJsonObject{{"type", "tran"}, {"step", "1n"}, {"stop", "1u"}, {"maxstep", "5n"}, {"uic", "1"}}}}).toString() == ".tran 1n 1u 0 5n uic" &&
              must("analysis_card", {{"analysis", QJsonObject{{"type", "ac"}, {"sweep", "dec"}, {"points", "10"}, {"start", "{f0}"}, {"stop", "1g"}}}}).toString() == ".ac dec 10 {f0} 1g",
          "a largest step with no start keeps from 0; a variable in braces passes through");
    QString why;
    const QJsonArray two = sim::parseAnalyses("op; hb tones=1meg 1.1meg harms=3; dc source=V0 start=0 stop={vmax} step=0.1", why);
    check(why.isEmpty() && two.size() == 3 && two[1].toObject()["tones"] == "1meg 1.1meg" && two[1].toObject()["harms"] == "3" && two[2].toObject()["stop"] == "{vmax}",
          "typed by hand: a list with spaces stays one field");

    // a new simulation takes the model files of the parts drawn, at the sections their cells name
    std::ofstream(dir / "m.lib") << ".lib typ\n.model d1 d\n.endl typ\n";
    must("cell_create", {{"library", "t"}, {"cell", "dio"}});
    must("view_create", {{"library", "t"}, {"cell", "dio"}, {"view", "symbol"}, {"type", "symbol"}});
    for (auto [n, y] : {std::pair{"PLUS", 100}, std::pair{"MINUS", -100}})
        must("pin_add", {{"library", "t"}, {"cell", "dio"}, {"view", "symbol"}, {"name", n}, {"direction", "inputOutput"}, {"x", 0}, {"y", y}});
    must("cell_prop_set", {{"library", "t"}, {"cell", "dio"}, {"key", "spice"},
                           {"value", QJsonObject{{"prefix", "D"}, {"template", "[|PLUS] [|MINUS] d1"}, {"models", QJsonArray{QJsonObject{{"file", QString::fromStdString((dir / "m.lib").string())}, {"section", "typ"}}}}}}});
    must("cell_create", {{"library", "t"}, {"cell", "my-diode"}});
    must("view_create", {{"library", "t"}, {"cell", "my-diode"}, {"view", "schematic"}, {"type", "schematic"}});
    must("instance_add", {{"library", "t"}, {"cell", "my-diode"}, {"view", "schematic"}, {"master_library", "t"}, {"master_cell", "dio"}, {"name", "D1"}, {"x", 0}, {"y", 0}});
    for (auto [net, y] : {std::pair{"a", 100}, std::pair{"gnd!", -100}}) must("label_add", {{"library", "t"}, {"cell", "my-diode"}, {"view", "schematic"}, {"name", net}, {"x", 0}, {"y", y}});
    must("view_create", {{"library", "t"}, {"cell", "my-diode"}, {"view", "ade"}, {"type", "maestro"}});
    const QJsonObject start = must("ade_setup_suggest", {{"library", "t"}, {"cell", "my-diode"}, {"view", "ade"}}).toObject();
    const QJsonObject test = start["setup"].toObject()["tests"].toArray().at(0).toObject();
    check(test["name"] == "my_diode" && test["design"] == "t/my-diode/schematic" && test["analyses"] == QJsonArray{QJsonObject{{"type", "op"}}} &&
              test["models"] == QJsonArray{QJsonObject{{"file", QString::fromStdString((dir / "m.lib").string())}, {"section", "typ"}}},
          "a new simulation: " + QJsonDocument(start).toJson(QJsonDocument::Compact).toStdString());
    must("ade_setup_set", {{"library", "t"}, {"cell", "my-diode"}, {"view", "ade"}, {"setup", start["setup"]}});

    fs::remove_all(dir);
    std::printf("%s (%d failure%s)\n", g_fail ? "FAILED" : "OK", g_fail, g_fail == 1 ? "" : "s");
    return g_fail ? 1 : 0;
}
