// test_op: operating points where they are drawn. A level-1 MOSFET and an NPN BJT, whose currents, thresholds and small-signal values have
// closed forms: op_points' node voltages against the simulator's, each transistor's values against the formulas at those voltages, at the top,
// inside a subcircuit (with op_places and instance scoping), with savedevices vs fallback, and at a time of a transient; the CSV; what cannot
// be had is refused or said.
#include "cmd/registry.h"
#include "oadb/oadb.h"
#include "sim/run.h"

#include <QJsonArray>
#include <QJsonDocument>

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <unistd.h>

static int g_fail = 0;
static void check(bool ok, const std::string& what) {
    std::printf("  [%s] %s\n", ok ? "PASS" : "FAIL", what.c_str());
    if (!ok) ++g_fail;
}
static bool has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }
static bool near(double a, double b, double rel) { return std::abs(a - b) <= rel * std::abs(b) + 1e-12; }

int main() {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / ("op test " + std::to_string(::getpid()));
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

    must("kit_install", {{"kit", "ihp-sg13g2"}});
    must("library_create", {{"library", "t"}, {"path", "t.oalib"}});
    const double vto = 0.5, kp = 200e-6, lambda = 0.05, gamma = 0.4, phi = 0.65, w = 10e-6, l = 1e-6;
    std::ofstream(dir / "mos.lib") << ".model mn nmos level=1 vto=0.5 kp=200u lambda=0.05 gamma=0.4 phi=0.65\n";
    must("cell_create", {{"library", "t"}, {"cell", "nmos"}});
    must("view_create", {{"library", "t"}, {"cell", "nmos"}, {"view", "symbol"}, {"type", "symbol"}});
    for (const auto& [n, x, y] : {std::tuple{"D", 0, 100}, {"G", -100, 0}, {"S", 0, -100}, {"B", 100, 0}})
        must("pin_add", {{"library", "t"}, {"cell", "nmos"}, {"view", "symbol"}, {"name", n}, {"direction", "inputOutput"}, {"x", x}, {"y", y}});
    must("cell_prop_set", {{"library", "t"}, {"cell", "nmos"}, {"key", "spice"},
                           {"value", QJsonObject{{"prefix", "M"}, {"template", "[|D] [|G] [|S] [|B] mn w=[@w] l=[@l]"},
                                                 {"models", QJsonArray{QJsonObject{{"file", QString::fromStdString((dir / "mos.lib").string())}}}}}}});
    must("cell_prop_set", {{"library", "t"}, {"cell", "nmos"}, {"key", "params"}, {"value", QJsonObject{{"w", "10u"}, {"l", "1u"}}}});

    const double bf = 100.0, vaf = 100.0;
    std::ofstream(dir / "bjt.lib") << ".model qn npn is=1e-15 bf=100 vaf=100\n";
    must("cell_create", {{"library", "t"}, {"cell", "npn"}});
    must("view_create", {{"library", "t"}, {"cell", "npn"}, {"view", "symbol"}, {"type", "symbol"}});
    for (const auto& [n, x, y] : {std::tuple{"C", 0, 100}, {"B", -100, 0}, {"E", 0, -100}})
        must("pin_add", {{"library", "t"}, {"cell", "npn"}, {"view", "symbol"}, {"name", n}, {"direction", "inputOutput"}, {"x", x}, {"y", y}});
    must("cell_prop_set", {{"library", "t"}, {"cell", "npn"}, {"key", "spice"},
                           {"value", QJsonObject{{"prefix", "Q"}, {"template", "[|C] [|B] [|E] qn"},
                                                 {"models", QJsonArray{QJsonObject{{"file", QString::fromStdString((dir / "bjt.lib").string())}}}}}}});

    const auto schematic = [&](const char* cell) {
        must("cell_create", {{"library", "t"}, {"cell", cell}});
        must("view_create", {{"library", "t"}, {"cell", cell}, {"view", "schematic"}, {"type", "schematic"}});
    };
    const auto place = [&](const char* cell, const char* lib, const char* master, const char* name, int x, std::vector<std::tuple<const char*, int, int>> labels, const QJsonObject& params = {}) {
        must("instance_add", {{"library", "t"}, {"cell", cell}, {"view", "schematic"}, {"master_library", lib}, {"master_cell", master}, {"name", name}, {"x", x}, {"y", 0}, {"params", params}});
        for (const auto& [net, dx, dy] : labels) must("label_add", {{"library", "t"}, {"cell", cell}, {"view", "schematic"}, {"name", net}, {"x", x + dx}, {"y", dy}});
    };
    const auto two = [&](const char* cell, const char* master, const char* name, int x, const char* plus, const char* minus, const QJsonObject& params) {
        place(cell, "analogLib", master, name, x, {{plus, 0, 100}, {minus, 0, -100}}, params);
    };
    // a stage with a source resistor, so that the body is below the source (vbs < 0)
    schematic("top");
    two("top", "vdc", "VDD", 0, "vdd", "gnd!", {{"vdc", "1.8"}});
    two("top", "vpwl", "VG", 1000, "g", "gnd!", {{"points", "0 0.9 1u 1.3"}});
    two("top", "res", "RD", 2000, "vdd", "d", {{"r", "2k"}});
    two("top", "res", "RS", 3000, "s", "gnd!", {{"r", "500"}});
    place("top", "t", "nmos", "M1", 4000, {{"d", 0, 100}, {"g", -100, 0}, {"s", 0, -100}, {"gnd!", 100, 0}});

    // the same transistor one level down
    schematic("cell1");
    place("cell1", "t", "nmos", "M1", 0, {{"out", 0, 100}, {"in", -100, 0}, {"mid", 0, -100}, {"gnd!", 100, 0}});
    two("cell1", "res", "RS", 1000, "mid", "gnd!", {{"r", "500"}});
    for (const auto& [n, x, dirn] : {std::tuple{"in", -500, "input"}, {"out", 500, "output"}})
        must("pin_add", {{"library", "t"}, {"cell", "cell1"}, {"view", "schematic"}, {"name", n}, {"direction", dirn}, {"x", x}, {"y", 0}});
    must("symbol_generate", {{"library", "t"}, {"cell", "cell1"}, {"from", "schematic"}, {"to", "symbol"}});
    schematic("htop");
    two("htop", "vdc", "VDD", 0, "vdd", "gnd!", {{"vdc", "1.8"}});
    two("htop", "vdc", "VG", 1000, "g", "gnd!", {{"vdc", "0.9"}});
    two("htop", "res", "RD", 2000, "vdd", "d", {{"r", "2k"}});
    {
        const QJsonObject sym = must("view_get", {{"library", "t"}, {"cell", "cell1"}, {"view", "symbol"}}).toObject();
        std::vector<std::tuple<const char*, int, int>> labels;
        for (const auto& pv : sym["pins"].toArray()) {
            const QJsonObject p = pv.toObject();
            const QJsonArray at = p["at"].toArray();
            labels.push_back({p["name"] == "in" ? "g" : "d", at.isEmpty() ? p["x"].toInt() : at[0].toInt(), at.isEmpty() ? p["y"].toInt() : at[1].toInt()});
        }
        place("htop", "t", "cell1", "X1", 4000, labels);
    }

    // a common-emitter NPN stage
    schematic("btop");
    two("btop", "vdc", "VCC", 0, "vcc", "gnd!", {{"vdc", "5"}});
    two("btop", "vdc", "VBB", 1000, "vbb", "gnd!", {{"vdc", "1.5"}});
    two("btop", "res", "RC", 2000, "vcc", "c", {{"r", "1k"}});
    two("btop", "res", "RB", 3000, "vbb", "b", {{"r", "100k"}});
    place("btop", "t", "npn", "Q1", 4000, {{"c", 0, 100}, {"b", -100, 0}, {"gnd!", 0, -100}});

    schematic("unused");

    // what a level-1 transistor does at these voltages (id, gm, gds, gmb, vth, vov, vdsat)
    const auto closed = [&](double vgs, double vds, double vbs, double out[7]) {
        const double vt = vto + gamma * (std::sqrt(phi - vbs) - std::sqrt(phi)), ov = vgs - vt, k = kp * w / l;
        const bool sat = vds >= ov;
        out[0] = sat ? k / 2 * ov * ov * (1 + lambda * vds) : k * (ov - vds / 2) * vds * (1 + lambda * vds);
        out[1] = sat ? k * ov * (1 + lambda * vds) : k * vds * (1 + lambda * vds);
        out[2] = sat ? k / 2 * ov * ov * lambda : k * (ov - vds) * (1 + lambda * vds) + k * (ov - vds / 2) * vds * lambda;
        out[3] = out[1] * gamma / (2 * std::sqrt(phi - vbs));
        out[4] = vt;
        out[5] = ov;
        out[6] = ov;
    };
    const auto findDevice = [](const QJsonObject& op, const QString& name) {
        for (const auto& v : op.value("devices").toArray())
            if (v.toObject().value("name") == name) return v.toObject();
        return QJsonObject{};
    };
    const auto matches = [&](const QJsonObject& op, const QString& name, const char* gate, const char* drain, const char* source, const std::string& what) {
        const QJsonObject n = op.value("nodes").toObject();
        const QJsonObject d = findDevice(op, name);
        double want[7];
        const double vs = n.value(source).toDouble(), vgs = n.value(gate).toDouble() - vs, vds = n.value(drain).toDouble() - vs;
        closed(vgs, vds, -vs, want);
        const std::string wantRegion = vds >= want[6] ? "saturation" : "linear";
        check(!d.isEmpty() && vs > 0.05 && d.value("kind") == "mos" && !d.value("exchanged").toBool() &&
                  near(d.value("id").toDouble(), want[0], 1e-4) && near(d.value("gm").toDouble(), want[1], 1e-3) &&
                  near(d.value("gds").toDouble(), want[2], 1e-3) && near(d.value("gmb").toDouble(), want[3], 1e-3) &&
                  near(d.value("vgs").toDouble(), vgs, 1e-9) && near(d.value("vbs").toDouble(), -vs, 1e-9) &&
                  near(d.value("vth").toDouble(), want[4], 1e-4) && near(d.value("vov").toDouble(), want[5], 1e-4) &&
                  near(d.value("vdsat").toDouble(), want[6], 1e-4) && d.value("region").toString().toStdString() == wantRegion &&
                  near(d.value("gm_id").toDouble(), d.value("gm").toDouble() / std::abs(d.value("id").toDouble()), 1e-6),
              what + ": id " + std::to_string(d.value("id").toDouble() * 1e3) + " mA (" + std::to_string(want[0] * 1e3) + "), vth " +
                  std::to_string(d.value("vth").toDouble()) + " V (" + std::to_string(want[4]) + "), vov " + std::to_string(d.value("vov").toDouble()) +
                  ", region " + d.value("region").toString().toStdString() + " (" + wantRegion + "), gm " + std::to_string(d.value("gm").toDouble() * 1e3) +
                  " mS (" + std::to_string(want[1] * 1e3) + ") " + d.value("error").toString().toStdString());
    };
    const auto sim = [&](const char* cell, const QString& card) {
        return must("simulate", {{"library", "t"}, {"cell", cell}, {"view", "schematic"}, {"cards", QJsonArray{card}}}).toObject().value("run").toString();
    };
    const QJsonObject top{{"library", "t"}, {"cell", "top"}, {"view", "schematic"}};
    check(has(error("op_points", top), "no run"), "before any run it says to simulate first");

    const QString topRun = sim("top", ".op");
    QJsonObject op = must("op_points", top).toObject();
    const double vd = op.value("nodes").toObject().value("d").toDouble();
    matches(op, "M1", "g", "d", "s", "at the top (savedevices)");
    const QJsonObject m1 = findDevice(op, "M1");
    bool hasCaps = true;
    for (const char* k : {"ig", "is", "ib", "cgg", "cgs", "cgd", "cgb", "cdd", "css", "cdb", "csb"})
        hasCaps = hasCaps && m1.value(k).isDouble() && std::isfinite(m1.value(k).toDouble());
    check(near(vd, 1.8 - 2000 * (-op.value("currents").toObject().value("vdd").toDouble()), 1e-6) &&
              !op.value("stale").toBool() && op.value("not_available").toArray().isEmpty() && hasCaps &&
              !fs::exists(fs::path(topRun.toStdString()) / "op_devices"),
          "node voltages, source currents, capacitances from savedevices directly (no fallback dir); not stale; nothing unavailable");

    // fallback: an .op run whose deck did not ask for savedevices reads through op_devices/ and agrees with savedevices
    {
        const fs::path noSave = dir / "simulation" / "top_nosave";
        fs::create_directories(noSave);
        std::ifstream in(fs::path(topRun.toStdString()) / "input.cir");
        std::ostringstream deck;
        for (std::string line; std::getline(in, line);)
            if (line.find("savedevices") == std::string::npos) deck << line << "\n";
        check(!deck.str().empty(), "the deck of " + topRun.toStdString() + " to run again");
        sim::simulate(OPENVLSI_TREESPICE, noSave.string(), deck.str(), std::chrono::seconds(60));
        QJsonObject req = top;
        req["run"] = QString::fromStdString(noSave.string());
        const QJsonObject fb = must("op_points", req).toObject();
        const QJsonObject fm1 = findDevice(fb, "M1");
        bool same = fb.value("not_available").toArray().isEmpty() && fs::exists(noSave / "op_devices") && fm1.value("region") == m1.value("region");
        for (const char* k : {"id", "gm", "gds", "gmb", "vgs", "vds", "vbs", "vth", "vov", "vdsat", "gm_id"})
            same = same && near(fm1.value(k).toDouble(), m1.value(k).toDouble(), 1e-4);
        check(same, "fallback op_devices/ runs when savedevices is absent and matches savedevices");
    }

    const QString hRun = sim("htop", ".op");
    const QJsonObject h{{"library", "t"}, {"cell", "htop"}, {"view", "schematic"}};
    const QJsonObject hOp = must("op_points", h).toObject();
    matches(hOp, "X1/M1", "g", "d", "x1.mid", "inside a subcircuit");

    // op_places and instance scoping
    const QJsonArray cellPlaces = must("op_places", {{"library", "t"}, {"cell", "cell1"}, {"view", "schematic"}}).toArray();
    check(cellPlaces.size() == 1 && cellPlaces[0].toObject().value("cell") == "htop" && cellPlaces[0].toObject().value("run") == hRun &&
              cellPlaces[0].toObject().value("instance") == "X1",
          "op_places finds cell1 inside htop at X1");
    check(must("op_places", {{"library", "t"}, {"cell", "unused"}, {"view", "schematic"}}).toArray().isEmpty(),
          "op_places is empty for a schematic in no run");

    QJsonObject scopedReq = h;
    scopedReq["instance"] = "X1";
    const QJsonObject scoped = must("op_points", scopedReq).toObject();
    check(scoped.value("instance") == "X1" && scoped.value("schematic") == "t/cell1/schematic" &&
              near(scoped.value("nodes").toObject().value("in").toDouble(), hOp.value("nodes").toObject().value("g").toDouble(), 1e-9) &&
              near(scoped.value("nodes").toObject().value("out").toDouble(), hOp.value("nodes").toObject().value("d").toDouble(), 1e-9) &&
              near(scoped.value("nodes").toObject().value("mid").toDouble(), hOp.value("nodes").toObject().value("x1.mid").toDouble(), 1e-9),
          "instance scoping maps subcircuit nets to cell1's own names");
    matches(scoped, "M1", "in", "out", "mid", "instance-scoped device M1");
    {
        QJsonObject bad = h;
        bad["instance"] = "X99";
        check(has(error("op_points", bad), "no schematic at X99"), "an unknown instance path is refused");
    }

    // BJT operating point against closed forms
    sim("btop", ".op");
    {
        const QJsonObject b = must("op_points", {{"library", "t"}, {"cell", "btop"}, {"view", "schematic"}}).toObject();
        const QJsonObject bn = b.value("nodes").toObject();
        const QJsonObject q = findDevice(b, "Q1");
        const double vT = 8.617333262e-5 * (27.0 + 273.15);
        const double ic = q.value("ic").toDouble(), ib = q.value("ib").toDouble(), ie = q.value("ie").toDouble();
        const double vbe = bn.value("b").toDouble(), vbc = bn.value("b").toDouble() - bn.value("c").toDouble(), vce = bn.value("c").toDouble();
        check(!q.isEmpty() && q.value("kind") == "bjt" && ic > 0 && ib > 0 && std::abs(ic + ib + ie) <= 1e-9 + 1e-6 * ic &&
                  near(q.value("vbe").toDouble(), vbe, 1e-6) && near(q.value("vbc").toDouble(), vbc, 1e-6) &&
                  near(q.value("vce").toDouble(), vce, 1e-6) && near(q.value("beta").toDouble(), ic / ib, 1e-6) &&
                  near(q.value("beta").toDouble(), bf * (1 + vce / vaf), 1e-2) && near(q.value("gm").toDouble(), ic / vT, 1e-2) &&
                  near(q.value("gpi").toDouble(), ib / vT, 1e-2) && near(q.value("go").toDouble(), ic / (vaf + vce), 2e-2),
              "BJT: ic " + std::to_string(ic * 1e3) + " mA, ib " + std::to_string(ib * 1e6) + " uA, beta " +
                  std::to_string(q.value("beta").toDouble()) + ", gm " + std::to_string(q.value("gm").toDouble() * 1e3) +
                  " mS, gpi " + std::to_string(q.value("gpi").toDouble() * 1e3) + " mS, go " + std::to_string(q.value("go").toDouble() * 1e6) + " uS");
        const std::string bcsv = must("op_table", {{"library", "t"}, {"cell", "btop"}, {"view", "schematic"}}).toString().toStdString();
        check(has(bcsv, "\nQ1,t/npn,,") && bcsv.find(",,,,") != std::string::npos, "BJT row in op_table CSV: " + bcsv);
    }

    const QString tran = sim("top", ".tran 10n 1u");
    const QJsonArray topTranPlaces = must("op_places", {{"library", "t"}, {"cell", "top"}, {"view", "schematic"}, {"transient", true}}).toArray();
    check(topTranPlaces.size() == 1 && topTranPlaces[0].toObject().value("run") == tran && topTranPlaces[0].toObject().value("instance") == "",
          "op_places finds top's transient run");
    QJsonObject at = top;
    at["run"] = tran;
    check(has(error("op_points", at), "give a time"), "a transient alone needs a time");
    at["time"] = "0.5u";
    op = must("op_points", at).toObject();
    check(near(op.value("nodes").toObject().value("g").toDouble(), 1.1, 1e-6),
          "at 0.5 us the gate is half way up its ramp: " + std::to_string(op.value("nodes").toObject().value("g").toDouble()));
    matches(op, "M1", "g", "d", "s", "at a time of the transient");
    check(fs::exists(fs::path(tran.toStdString()) / "op_devices_at"), "a transient time uses op_devices_at/ fallback");
    at["time"] = "2u";
    check(has(error("op_points", at), "outside"), "a time the transient did not reach is refused");

    QJsonObject csv = top;
    csv["file"] = "op.csv";
    const std::string table = must("op_table", csv).toString().toStdString();
    std::ifstream written(dir / "op.csv");
    const std::string file((std::istreambuf_iterator<char>(written)), std::istreambuf_iterator<char>());
    const std::string wantHeader = "name,cell,region,id,vgs,vds,vbs,vth,vov,vdsat,gm,gds,gmb,gm_id,cgg,cgs,cgd,cgb,cdd,css,cdb,csb,ic,ib,vbe,vce,beta,go,gpi,note\n";
    check(table == file && has(table, wantHeader + "M1,t/nmos," + m1.value("region").toString().toStdString() + ","),
          "the 30-column table as CSV, and in its file: " + table);
    {
        QJsonObject scsv = scopedReq;
        scsv["file"] = "op_x1.csv";
        const std::string stable = must("op_table", scsv).toString().toStdString();
        check(has(stable, wantHeader + "M1,t/nmos,"), "instance-scoped op_table uses cell1's own device name");
    }

    // a change after the run is said
    must("instance_set_params", {{"library", "t"}, {"cell", "top"}, {"view", "schematic"}, {"instance", "RD"}, {"params", QJsonObject{{"r", "3k"}}}});
    check(must("op_points", top).toObject().value("stale").toBool(), "after a change the run is stale");

    fs::remove_all(dir);
    std::printf("%s (%d failure%s)\n", g_fail ? "FAILED" : "OK", g_fail, g_fail == 1 ? "" : "s");
    return g_fail ? 1 : 0;
}
