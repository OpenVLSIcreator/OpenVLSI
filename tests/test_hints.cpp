// test_hints: each way a run fails, made to happen on TreeSPICE, and the hint it gets; the option a hint offers, set on the test, mends the run it
// should. Also the runs that succeed with numbers that mean nothing, and a sound circuit, which gets no hint.
#include "cmd/registry.h"
#include "oadb/oadb.h"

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

int main() {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / ("hints test " + std::to_string(::getpid()));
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

    must("kit_install", {{"kit", "ihp-sg13g2"}});
    must("library_create", {{"library", "t"}, {"path", "t.oalib"}});
    // a diode, and a part whose model nothing defines
    std::ofstream(dir / "d.lib") << ".model dm d is=1e-14\n";
    for (const auto& [cell, model, file] : {std::tuple{"dio", "dm", true}, {"ghost", "nothing", false}}) {
        must("cell_create", {{"library", "t"}, {"cell", cell}});
        must("view_create", {{"library", "t"}, {"cell", cell}, {"view", "symbol"}, {"type", "symbol"}});
        for (auto [n, y] : {std::pair{"PLUS", 100}, std::pair{"MINUS", -100}})
            must("pin_add", {{"library", "t"}, {"cell", cell}, {"view", "symbol"}, {"name", n}, {"direction", "inputOutput"}, {"x", 0}, {"y", y}});
        QJsonObject spice{{"prefix", "D"}, {"template", QString("[|PLUS] [|MINUS] ") + model}};
        if (file) spice["models"] = QJsonArray{QJsonObject{{"file", QString::fromStdString((dir / "d.lib").string())}}};
        must("cell_prop_set", {{"library", "t"}, {"cell", cell}, {"key", "spice"}, {"value", spice}});
    }
    struct Part { const char* name; const char* lib; const char* master; const char* plus; const char* minus; QJsonObject params; };
    const auto bench = [&](const char* cell, const std::vector<Part>& parts) {
        must("cell_create", {{"library", "t"}, {"cell", cell}});
        must("view_create", {{"library", "t"}, {"cell", cell}, {"view", "schematic"}, {"type", "schematic"}});
        must("view_create", {{"library", "t"}, {"cell", cell}, {"view", "ade"}, {"type", "maestro"}});
        int x = 0;
        for (const Part& p : parts) {
            must("instance_add", {{"library", "t"}, {"cell", cell}, {"view", "schematic"}, {"master_library", p.lib}, {"master_cell", p.master}, {"name", p.name}, {"x", x}, {"y", 0}, {"params", p.params}});
            for (auto [net, y] : {std::pair{p.plus, 100}, std::pair{p.minus, -100}})
                must("label_add", {{"library", "t"}, {"cell", cell}, {"view", "schematic"}, {"name", net}, {"x", x}, {"y", y}});
            x += 1000;
        }
    };
    // runs the cell with one analysis and the options; returns the point, and its hints
    const auto run = [&](const char* cell, const QJsonObject& analysis, const QJsonObject& options) {
        const QJsonObject view{{"library", "t"}, {"cell", cell}, {"view", "ade"}};
        QJsonObject set = view;
        QJsonObject test{{"name", "t"}, {"design", QString("t/%1/schematic").arg(cell)}, {"analyses", QJsonArray{analysis}}};
        if (!options.isEmpty()) test["options"] = options;
        set["setup"] = QJsonObject{{"tests", QJsonArray{test}}};
        must("ade_setup_set", set);
        const QJsonObject point = must("ade_run", view).toObject()["points"].toArray().at(0).toObject();
        return std::pair{point, must("run_hints", {{"run", point["dir"]}}).toArray()};
    };
    const auto of = [](const QJsonArray& hs, const QString& kind) {
        for (const auto& h : hs)
            if (h.toObject()["kind"] == kind) return h.toObject();
        return QJsonObject();
    };
    const auto text = [](const QJsonArray& h) { return QJsonDocument(h).toJson(QJsonDocument::Compact).toStdString(); };
    const QJsonObject op{{"type", "op"}};
    const auto option = [](const QJsonObject& hint) { return QJsonObject{{hint["option"].toObject()["name"].toString(), hint["option"].toObject()["value"].toString()}}; };

    bench("good", {{"V0", "analogLib", "vdc", "in", "gnd!", {{"vdc", "1"}}}, {"R0", "analogLib", "res", "in", "out", {}}, {"C0", "analogLib", "cap", "out", "gnd!", {}}, {"R1", "analogLib", "res", "out", "gnd!", {}}});
    {
        const auto [p, h] = run("good", op, {});
        check(p["status"] == "done" && h.isEmpty(), "a sound circuit gets no hint: " + text(h));
    }
    // two capacitors in series: the node between has no DC path; the run succeeds all the same
    bench("float", {{"V0", "analogLib", "vdc", "in", "gnd!", {{"vdc", "1"}}}, {"C0", "analogLib", "cap", "in", "mid", {}}, {"C1", "analogLib", "cap", "mid", "gnd!", {}}});
    {
        const auto [p, h] = run("float", op, {});
        const QJsonObject x = of(h, "no_dc_path");
        check(x["nodes"].toArray() == QJsonArray{"mid"} && x["option"].toObject()["name"] == "rshunt" && !of(h, "source_loop").size(), "no DC path: the node is named, though the run finishes: " + text(h));
        const auto [p2, h2] = run("float", op, option(x));
        check(p2["status"] == "done", "rshunt, as offered, runs");
    }
    bench("lone", {{"V0", "analogLib", "vdc", "in", "gnd!", {{"vdc", "1"}}}, {"R0", "analogLib", "res", "in", "gnd!", {}}, {"R1", "analogLib", "res", "in", "stub", {}}});
    {
        const auto [p, h] = run("lone", op, {});
        check(of(h, "one_terminal")["nodes"].toArray() == QJsonArray{"stub"} && of(h, "no_dc_path").isEmpty(), "a node on one terminal is named: " + text(h));
    }
    bench("loop", {{"V0", "analogLib", "vdc", "a", "gnd!", {{"vdc", "1"}}}, {"V1", "analogLib", "vdc", "a", "gnd!", {{"vdc", "2"}}}});
    {
        const auto [p, h] = run("loop", op, {});
        check(p["status"] == "error" && of(h, "source_loop")["title"].toString().contains("v", Qt::CaseInsensitive), "two sources in a loop: " + text(h));
    }
    bench("hard", {{"V0", "analogLib", "vdc", "a", "gnd!", {{"vdc", "5"}}}, {"R0", "analogLib", "res", "a", "b", {{"r", "10"}}}, {"D0", "t", "dio", "b", "gnd!", {}}});
    {
        const QJsonObject stingy{{"itl1", "2"}, {"gminsteps", "0"}};
        const auto [p, h] = run("hard", op, stingy);
        const QJsonObject x = of(h, "no_convergence");
        check(p["status"] == "error" && x["option"].toObject()["name"] == "itl1", "no operating point: " + p["error"].toString().section('\n', -1).toStdString() + " " + text(h));
        QJsonObject mended = stingy;
        mended["itl1"] = x["option"].toObject()["value"];
        const auto [p2, h2] = run("hard", op, mended);
        check(p2["status"] == "done", "more iterations, as offered, finds it");
    }
    bench("jump", {{"B0", "analogLib", "bvsource", "a", "gnd!", {{"expr", "time > 2n ? sqrt(2.5n-time) : 1"}}}, {"R0", "analogLib", "res", "a", "gnd!", {}}});
    {
        const auto [p, h] = run("jump", {{"type", "tran"}, {"step", "0.1n"}, {"stop", "5n"}}, {});
        check(p["status"] == "error" && of(h, "time_step")["option"].toObject()["name"] == "method" && of(h, "time_step")["title"].toString().contains("2.5e-09"),
              "a time step too small, with the time: " + text(h));
    }
    bench("nomodel", {{"V0", "analogLib", "vdc", "a", "gnd!", {{"vdc", "1"}}}, {"D0", "t", "ghost", "a", "gnd!", {}}});
    {
        const auto [p, h] = run("nomodel", op, {});
        check(p["status"] == "error" && of(h, "missing_model")["title"].toString().contains("nothing", Qt::CaseInsensitive) && !of(h, "missing_model").contains("option"),
              "a missing model is named: " + text(h));
    }
    bench("noground", {{"V0", "analogLib", "vdc", "a", "b", {{"vdc", "1"}}}, {"R0", "analogLib", "res", "a", "b", {}}});
    {
        const auto [p, h] = run("noground", op, {});
        check(of(h, "no_dc_path")["title"].toString().contains("Nothing is connected to ground"), "no ground at all: " + text(h));
    }
    check(!r.call(ctx, "run_hints", {{"run", QString::fromStdString(dir.string())}}).ok, "only a run under simulation/ is read");

    fs::remove_all(dir);
    std::printf("%s (%d failure%s)\n", g_fail ? "FAILED" : "OK", g_fail, g_fail == 1 ? "" : "s");
    return g_fail ? 1 : 0;
}
