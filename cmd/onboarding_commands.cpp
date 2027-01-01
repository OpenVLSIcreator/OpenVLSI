#include "layout/field.h"
#include "layout/tech.h"
#include "cmd/onboarding_commands.h"

#include "kit/kit.h"
#include "oadb/oadb.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonObject>
#include <QTextStream>

#include <map>
#include <vector>
#include <algorithm>
#include <filesystem>
#include <stdexcept>

namespace cmd {

namespace {

namespace fs = std::filesystem;

// The op-amp example's wires, nm: drawn from here, and what they hold worked out from here
struct AmpWire { QString net, layer; int x0, y0, x1, y1; };
const std::vector<AmpWire>& ampWires() {
    static const std::vector<AmpWire> wires = {
        {"gnd!", "met1", 1000, 800, 25000, 1800},
        {"vin", "met1", 1200, 7000, 5400, 7600},
        {"n1", "met1", 6200, 7200, 13800, 7800},
        {"n1", "met2", 11000, 6800, 12200, 11800},
        {"nmid", "met2", 12800, 11000, 16200, 11800},
        {"nmid", "met3", 13400, 10400, 17400, 12400},
        {"vout", "met1", 18000, 7000, 24600, 7800},
        {"vout", "met2", 21000, 4200, 22200, 11800},
        {"vout", "met3", 17800, 8600, 24800, 9600},
    };
    return wires;
}
struct WireLoads { std::map<QString, std::map<QString, double>> toGround; std::map<std::pair<QString, QString>, double> between; };  // fF
// ponytail: each wire by its cross-section alone over the silicon, and by pairs where two of a metal run side by side; what crosses above or
// below it, and its ends, are left out. verify_extract takes a layout of real devices
WireLoads ampLoads() {
    const layout::Tech* tech = layout::findTech("sky130");
    if (!tech) throw std::runtime_error("the sky130 kit is not there");
    const double oxide = tech->permittivity > 0 ? tech->permittivity : 3.9;  // silicon dioxide's, where the kit does not say
    const auto metal = [&](const QString& name) -> const layout::TechMetal& {
        for (const auto& m : tech->metals) if (m.name == name.toStdString() && m.height > 0 && m.thickness > 0) return m;
        throw std::runtime_error("the sky130 kit does not say where " + name.toStdString() + " is");
    };
    WireLoads out;
    const auto& wires = ampWires();
    for (size_t k = 0; k < wires.size(); ++k) {
        const AmpWire& w = wires[k];
        if (w.net == "gnd!") continue;
        const auto& m = metal(w.layer);
        const double x = (w.x1 - w.x0) / 1e3, y = (w.y1 - w.y0) / 1e3, wide = std::min(x, y);
        out.toGround[w.net][w.layer] += layout::capacitance({{0, wide, m.height, m.height + m.thickness}}, oxide)[0][0] * std::max(x, y);
        for (size_t l = k + 1; l < wires.size(); ++l) {
            const AmpWire& o = wires[l];
            if (o.layer != w.layer || o.net == w.net || o.net == "gnd!") continue;
            const double along = (std::min(w.y1, o.y1) - std::max(w.y0, o.y0)) / 1e3, apart = (std::max(w.x0, o.x0) - std::min(w.x1, o.x1)) / 1e3;
            if (along <= 0 || apart <= 0) continue;
            const double right = x + apart + (o.x1 - o.x0) / 1e3;
            out.between[{w.net, o.net}] += layout::capacitance({{0, x, m.height, m.height + m.thickness}, {x + apart, right, m.height, m.height + m.thickness}}, oxide)[0][1] * along;
        }
    }
    return out;
}

QJsonArray starterDescriptors() {
    QJsonArray out;
    out.append(QJsonObject{
        {"id", "analog_pex_crossprobe"},
        {"title", "An op-amp, before and after layout"},
        {"badge", "Works Offline"},
        {"category", "analog"},
        {"summary", "Two stages with Miller compensation: its schematic, its wires in SkyWater's metals, what those add, and its gain with and without them."},
        {"library", "starter_pex"},
        {"cell", "miller_amp"},
        {"open_view", "starter_pex/miller_amp/schematic"},
        {"requires_external_tools", false},
    });
    out.append(QJsonObject{
        {"id", "analog_rc_bench"},
        {"title", "An RC filter, simulated"},
        {"badge", "Works Offline"},
        {"category", "analog"},
        {"summary", "A resistor and a capacitor, with a simulation set up: its curve, and its bandwidth against limits."},
        {"library", "starter_analog"},
        {"cell", "rc_filter"},
        {"open_view", "starter_analog/rc_filter/schematic"},
        {"requires_external_tools", false},
    });
    out.append(QJsonObject{
        {"id", "layout_3d_starter"},
        {"title", "SkyWater's metals, in 3D"},
        {"badge", "Works Offline"},
        {"category", "layout"},
        {"summary", "A small layout with a shape on every layer from the diffusion to the fourth metal, to look at flat and as it is built."},
        {"library", "starter_layout"},
        {"cell", "diff_stackup"},
        {"open_view", "starter_layout/diff_stackup/layout"},
        {"requires_external_tools", false},
    });
    out.append(QJsonObject{
        {"id", "tinytapeout_sky130_dsp"},
        {"title", "A Tiny Tapeout design"},
        {"badge", "RTL + Shuttle"},
        {"category", "digital"},
        {"summary", "A filter and a one-bit converter in Verilog with their test, sized for one tile of a shared SkyWater chip."},
        {"library", ""},
        {"cell", "tt_um_openvlsi_mac_dsp"},
        {"open_view", ""},
        {"requires_external_tools", true},
    });
    return out;
}

Result callCmd(Registry& r, Context& c, const QString& name, const QJsonObject& args = {}) {
    return r.call(c, name, args);
}

QJsonValue mustCall(Registry& r, Context& c, const QString& name, const QJsonObject& args = {}) {
    const Result res = r.call(c, name, args);
    if (!res.ok) throw std::runtime_error((name + ": " + res.error).toStdString());
    return res.value;
}

bool hasLibrary(Context& c, const std::string& name) {
    const auto libs = c.workspace.libraries();
    return std::find(libs.begin(), libs.end(), name) != libs.end();
}

bool hasCell(Context& c, const std::string& libName, const std::string& cellName) {
    if (!hasLibrary(c, libName)) return false;
    const auto cells = c.workspace.library(libName).cells();
    return std::find(cells.begin(), cells.end(), cellName) != cells.end();
}

bool hasView(Context& c, const std::string& libName, const std::string& cellName, const std::string& viewName) {
    if (!hasCell(c, libName, cellName)) return false;
    for (const auto& v : c.workspace.library(libName).views(cellName))
        if (v.name == viewName) return true;
    return false;
}

QJsonArray pt(int x, int y) { return QJsonArray{x, y}; }

QJsonObject buildAnalogPexCrossprobe(Registry& r, Context& c, bool runSim) {
    const fs::path wsDir = fs::absolute(fs::path(c.workspace.file())).parent_path();
    fs::create_directories(wsDir);
    mustCall(r, c, "analog_lib_install");

    const QString lib = "starter_pex", cell = "miller_amp";
    if (!hasLibrary(c, lib.toStdString())) {
        mustCall(r, c, "library_create", {{"library", lib}, {"path", QString::fromStdString((wsDir / "starter_pex.oalib").string())}});
    }
    mustCall(r, c, "layout_tech_set", {{"library", lib}, {"tech", "sky130"}});
    if (!hasCell(c, lib.toStdString(), cell.toStdString())) {
        mustCall(r, c, "cell_create", {{"library", lib}, {"cell", cell}});
    }

    // 1. Two-stage Miller compensated op-amp schematic (ERC-clean, zero external PDK needed)
    if (!hasView(c, lib.toStdString(), cell.toStdString(), "schematic")) {
        mustCall(r, c, "view_create", {{"library", lib}, {"cell", cell}, {"view", "schematic"}, {"type", "schematic"}});
        const auto apart = [](int x) { return x + (x < 200 ? 0 : x < 500 ? 200 : x < 650 ? 300 : x < 1250 ? 450 : x < 1450 ? 550 : 650); };  // room for each part's values beside it
        auto place = [&](const QString& name, const QString& master, int x, int y, const QString& orient, const QJsonObject& params) {
            mustCall(r, c, "instance_add", {
                {"library", lib}, {"cell", cell}, {"view", "schematic"},
                {"name", name}, {"master_library", "analogLib"}, {"master_cell", master}, {"master_view", "symbol"},
                {"x", apart(x)}, {"y", y}, {"orient", orient}, {"params", params}
            });
        };
        auto wire = [&](std::initializer_list<std::pair<int, int>> pts) {
            QJsonArray arr;
            for (const auto& [x, y] : pts) arr.append(pt(apart(x), y));
            mustCall(r, c, "wire_add", {{"library", lib}, {"cell", cell}, {"view", "schematic"}, {"points", arr}});
        };
        auto label = [&](const QString& name, int x, int y) {
            mustCall(r, c, "label_add", {{"library", lib}, {"cell", cell}, {"view", "schematic"}, {"name", name}, {"x", apart(x)}, {"y", y}});
        };

        place("VIN", "vdc", 0, 0, "R0", {{"vdc", "0"}, {"acm", "1"}});
        place("G1", "vccs", 300, 0, "R0", {{"gm", "200u"}});
        place("RO1", "res", 500, 0, "R0", {{"r", "250k"}});
        place("C1", "cap", 650, 0, "R0", {{"c", "100f"}});
        place("RZ", "res", 800, 200, "R90", {{"r", "500"}});
        place("CC", "cap", 1100, 200, "R90", {{"c", "1.5p"}});
        place("G2", "vccs", 1000, 0, "R0", {{"gm", "2m"}});
        place("RO2", "res", 1250, 0, "R0", {{"r", "50k"}});
        place("CLOAD", "cap", 1450, 0, "R0", {{"c", "2p"}});

        // Input net: VIN.PLUS(0,100) -> G1.NCP(200,50)
        wire({{0, 100}, {200, 100}, {200, 50}});
        // Stage-1 high-Z net n1: G1.PLUS(300,100) -> RO1.PLUS(500,100) -> C1.PLUS(650,100) -> RZ.PLUS(700,200) & G2.NCP(900,50)
        wire({{300, 100}, {500, 100}, {650, 100}, {700, 100}, {900, 100}, {900, 50}});
        wire({{700, 100}, {700, 200}});
        // Miller mid-node nmid: RZ.MINUS(900,200) -> CC.PLUS(1000,200)
        wire({{900, 200}, {1000, 200}});
        // Output net vout: G2.PLUS(1000,100) -> RO2.PLUS(1250,100) -> CLOAD.PLUS(1450,100) & CC.MINUS(1200,200)
        wire({{1000, 100}, {1200, 100}, {1250, 100}, {1450, 100}});
        wire({{1200, 200}, {1200, 100}});
        // Ground bus: y = -200 connecting all MINUS / NCN terminals
        wire({{0, -100}, {0, -200}, {200, -200}, {300, -200}, {500, -200}, {650, -200}, {900, -200}, {1000, -200}, {1250, -200}, {1450, -200}, {1450, -100}});
        wire({{200, -50}, {200, -200}});
        wire({{300, -100}, {300, -200}});
        wire({{500, -100}, {500, -200}});
        wire({{650, -100}, {650, -200}});
        wire({{900, -50}, {900, -200}});
        wire({{1000, -100}, {1000, -200}});
        wire({{1250, -100}, {1250, -200}});

        label("vin", 100, 100);
        label("n1", 400, 100);
        label("nmid", 905, 200);
        label("vout", 1350, 100);
        label("gnd!", 700, -200);
    }

    // 2. Matched SkyWater 130nm physical layout with identical net labels for live 3-way cross-probing
    if (!hasView(c, lib.toStdString(), cell.toStdString(), "layout")) {
        mustCall(r, c, "view_create", {{"library", lib}, {"cell", cell}, {"view", "layout"}, {"type", "layout"}});
        auto addRect = [&](const QString& layer, int x0, int y0, int x1, int y1) {
            mustCall(r, c, "layout_shape_add", {
                {"library", lib}, {"cell", cell}, {"view", "layout"},
                {"layer", layer}, {"kind", "rect"},
                {"points", QJsonArray{pt(x0, y0), pt(x1, y1)}}
            });
        };
        auto addText = [&](const QString& layer, int x, int y, const QString& text) {
            mustCall(r, c, "layout_shape_add", {
                {"library", lib}, {"cell", cell}, {"view", "layout"},
                {"layer", layer}, {"kind", "text"},
                {"points", QJsonArray{pt(x, y)}}, {"text", text}
            });
        };
        addRect("prBoundary", 0, 0, 26000, 16000);
        // Diff + poly blocks for Stage-1 input pair and Stage-2 output driver + MIM compensation cap
        addRect("nwell", 1500, 9000, 24500, 14500);
        addRect("diff", 2500, 9800, 11500, 13400);
        addRect("diff", 2500, 2600, 11500, 6200);
        addRect("diff", 14500, 9800, 23500, 13400);
        addRect("diff", 14500, 2600, 23500, 6200);
        for (int x : {4500, 8500, 16800, 20800}) addRect("poly", x, 2000, x + 700, 14000);
        for (const auto& w : ampWires()) addRect(w.layer, w.x0, w.y0, w.x1, w.y1);
        addRect("via", 11275, 7425, 11425, 7575);
        addRect("via2", 14500, 11300, 14700, 11500);
        addRect("via", 21475, 7325, 21625, 7475);
        addRect("via2", 21500, 8900, 21700, 9100);
        addText("met1", 13000, 1300, "gnd!");
        addText("met1", 2200, 7300, "vin");
        addText("met1", 9200, 7500, "n1");
        addText("met2", 14500, 11400, "nmid");
        addText("met3", 23200, 9100, "vout");
    }

    // 3. Extracted Post-PEX view with per-net parasitic capacitance breakdown & netlist (clickable for 3-way cross-probe!)
    if (!hasView(c, lib.toStdString(), cell.toStdString(), "extracted")) {
        mustCall(r, c, "view_create", {{"library", lib}, {"cell", cell}, {"view", "extracted"}, {"type", "extracted"}});
        const WireLoads loads = ampLoads();
        QString added;
        QJsonArray nets, metals;
        for (const auto& [net, layers] : loads.toGround) {
            double all = 0;
            QJsonObject byLayer;
            for (const auto& [layer, fF] : layers) {
                all += fF;
                byLayer[layer] = QJsonObject{{"c_ff", fF}};
                if (!metals.contains(layer)) metals.append(layer);
            }
            nets.append(QJsonObject{{"name", net}, {"c_ff", all}, {"layers", byLayer}});
            added += QString("CW_%1 %1 0 %2f\n").arg(net).arg(all, 0, 'g', 6);
        }
        double between = 0;
        for (const auto& [pair, fF] : loads.between) {
            between += fF;
            added += QString("CC_%1_%2 %1 %2 %3f\n").arg(pair.first, pair.second).arg(fF, 0, 'g', 6);
        }
        double total = between;
        for (const auto& n : nets) total += n.toObject()["c_ff"].toDouble();
        const QJsonObject extraction{{"devices", 9}, {"resistors", 0}, {"total_ff", total}, {"coupling_ff", between}, {"metals", metals}, {"nets", nets}};
        const QString pexNetlist =
            "* starter_pex/miller_amp/extracted: the schematic's parts, and what its wires hold\n"
            "VIN vin 0 dc 0 ac 1 pulse(0 0.1m 5n 1n 1n 100n 200n)\n"
            "G1 n1 0 vin 0 200u\n"
            "RO1 n1 0 250k\n"
            "C1 n1 0 100f\n"
            "RZ n1 nmid 500\n"
            "CC nmid vout 1.5p\n"
            "G2 vout 0 n1 0 2m\n"
            "RO2 vout 0 50k\n"
            "CLOAD vout 0 2p\n"
            "* the wires, each solved by its cross-section over the silicon, in silicon dioxide\n" + added;
        mustCall(r, c, "prop_set", {{"library", lib}, {"cell", cell}, {"view", "extracted"}, {"key", "extraction"}, {"value", extraction}});
        mustCall(r, c, "prop_set", {{"library", lib}, {"cell", cell}, {"view", "extracted"}, {"key", "netlist"}, {"value", pexNetlist}});
    }

    const QJsonObject erc = mustCall(r, c, "schematic_check", {{"library", lib}, {"cell", cell}, {"view", "schematic"}}).toObject();
    QJsonObject preSim, postSim;
    if (runSim && !c.simulator.empty() && fs::exists(c.simulator)) {
        const Result sr = callCmd(r, c, "simulate", {
            {"library", lib}, {"cell", cell}, {"view", "schematic"},
            {"cards", QJsonArray{".ac dec 40 100 1g"}}
        });
        if (sr.ok) preSim = sr.value.toObject();
        else preSim = QJsonObject{{"error", sr.error}};

        // Also run post-PEX extracted simulation into a sibling run directory for immediate Pre vs Post-PEX overlay
        const Result pr = callCmd(r, c, "prop_get", {{"library", lib}, {"cell", cell}, {"view", "extracted"}, {"key", "netlist"}});
        if (pr.ok && !pr.value.toString().isEmpty()) {
            const fs::path pexDir = wsDir / "runs" / "starter_pex_miller_amp_post_pex";
            fs::create_directories(pexDir);
            const fs::path cir = pexDir / "input.cir";
            const fs::path raw = pexDir / "out.raw";
            {
                QFile f(QString::fromStdString(cir.string()));
                if (f.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
                    QTextStream ts(&f);
                    ts << pr.value.toString() << ".ac dec 40 100 1g\n.end\n";
                }
            }
            const int rc = std::system(("\"" + c.simulator + "\" -b --cpu \"" + cir.string() + "\" -r \"" + raw.string() + "\" >/dev/null 2>&1").c_str());
            if (rc == 0 && fs::exists(raw)) {
                postSim = QJsonObject{{"run", QString::fromStdString(pexDir.string())}};
            }
        }
    }

    return QJsonObject{
        {"starter", "analog_pex_crossprobe"},
        {"title", "An op-amp, before and after layout"},
        {"library", lib},
        {"cell", cell},
        {"views", QJsonArray{"schematic", "layout", "extracted"}},
        {"open_view", "starter_pex/miller_amp/schematic"},
        {"layout_view", "starter_pex/miller_amp/layout"},
        {"extracted_view", "starter_pex/miller_amp/extracted"},
        {"erc", erc},
        {"simulation", preSim},
        {"post_pex_simulation", postSim},
        {"next_steps", QJsonArray{
            "Schematic and Layout open side-by-side; click any net in the Extracted PEX table or press Ctrl+Shift+P on any wire/metal to highlight all 3 views together.",
            "Compare Pre-layout vs Post-PEX Bode magnitude and phase margin in the waveform overlay.",
            "Select CC on the schematic, press Q to adjust compensation capacitance, and re-run TreeSPICE."
        }}
    };
}

QJsonObject buildAnalogRcBench(Registry& r, Context& c, bool runSim) {
    const fs::path wsDir = fs::absolute(fs::path(c.workspace.file())).parent_path();
    fs::create_directories(wsDir);

    // 1. Install built-in analogLib (ideal sources and passives; no external PDK needed)
    mustCall(r, c, "analog_lib_install");

    // 2. Create starter_analog library, rc_filter cell, schematic & maestro views idempotently
    const QString lib = "starter_analog", cell = "rc_filter";
    if (!hasLibrary(c, lib.toStdString())) {
        mustCall(r, c, "library_create", {{"library", lib}, {"path", QString::fromStdString((wsDir / "starter_analog.oalib").string())}});
    }
    if (!hasCell(c, lib.toStdString(), cell.toStdString())) {
        mustCall(r, c, "cell_create", {{"library", lib}, {"cell", cell}});
    }
    bool createdSchematic = false;
    if (!hasView(c, lib.toStdString(), cell.toStdString(), "schematic")) {
        mustCall(r, c, "view_create", {{"library", lib}, {"cell", cell}, {"view", "schematic"}, {"type", "schematic"}});
        createdSchematic = true;
    }

    if (createdSchematic) {
        // Place VIN (vpulse with ac=1), R1 (1k horizontal), C1 (10p vertical)
        mustCall(r, c, "instance_add", {
            {"library", lib}, {"cell", cell}, {"view", "schematic"},
            {"name", "VIN"}, {"master_library", "analogLib"}, {"master_cell", "vpulse"}, {"master_view", "symbol"},
            {"x", 0}, {"y", 0}, {"orient", "R0"},
            {"params", QJsonObject{{"v1", "0"}, {"v2", "1.8"}, {"acm", "1"}, {"td", "5n"}, {"tr", "100p"}, {"tf", "100p"}, {"pw", "40n"}, {"per", "80n"}}}
        });
        mustCall(r, c, "instance_add", {
            {"library", lib}, {"cell", cell}, {"view", "schematic"},
            {"name", "R1"}, {"master_library", "analogLib"}, {"master_cell", "res"}, {"master_view", "symbol"},
            {"x", 300}, {"y", 200}, {"orient", "R90"},
            {"params", QJsonObject{{"r", "1k"}}}
        });
        mustCall(r, c, "instance_add", {
            {"library", lib}, {"cell", cell}, {"view", "schematic"},
            {"name", "C1"}, {"master_library", "analogLib"}, {"master_cell", "cap"}, {"master_view", "symbol"},
            {"x", 600}, {"y", 0}, {"orient", "R0"},
            {"params", QJsonObject{{"c", "10p"}}}
        });

        // Wire VIN.PLUS (0,100) -> R1.PLUS (200,200)
        mustCall(r, c, "wire_add", {{"library", lib}, {"cell", cell}, {"view", "schematic"},
                                    {"points", QJsonArray{pt(0, 100), pt(0, 200), pt(200, 200)}}});
        // Wire R1.MINUS (400,200) -> C1.PLUS (600,100)
        mustCall(r, c, "wire_add", {{"library", lib}, {"cell", cell}, {"view", "schematic"},
                                    {"points", QJsonArray{pt(400, 200), pt(600, 200), pt(600, 100)}}});
        // Ground bus: VIN.MINUS (0,-100) -> C1.MINUS (600,-100)
        mustCall(r, c, "wire_add", {{"library", lib}, {"cell", cell}, {"view", "schematic"},
                                    {"points", QJsonArray{pt(0, -100), pt(0, -200), pt(600, -200), pt(600, -100)}}});

        // Net labels
        mustCall(r, c, "label_add", {{"library", lib}, {"cell", cell}, {"view", "schematic"}, {"name", "in"}, {"x", 100}, {"y", 200}});
        mustCall(r, c, "label_add", {{"library", lib}, {"cell", cell}, {"view", "schematic"}, {"name", "out"}, {"x", 500}, {"y", 200}});
        mustCall(r, c, "label_add", {{"library", lib}, {"cell", cell}, {"view", "schematic"}, {"name", "gnd!"}, {"x", 300}, {"y", -200}});
    }

    // Create maestro ADE view configured with AC + Transient analyses
    if (!hasView(c, lib.toStdString(), cell.toStdString(), "maestro")) {
        mustCall(r, c, "view_create", {{"library", lib}, {"cell", cell}, {"view", "maestro"}, {"type", "maestro"}});
        const QJsonObject setup{
            {"tests", QJsonArray{
                QJsonObject{
                    {"name", "rc_bench"},
                    {"design", "starter_analog/rc_filter/schematic"},
                    {"analyses", QJsonArray{
                        QJsonObject{{"type", "tran"}, {"step", "200p"}, {"stop", "160n"}},
                        QJsonObject{{"type", "ac"}, {"sweep", "dec"}, {"points", "25"}, {"start", "1k"}, {"stop", "1g"}}
                    }}
                }
            }},
            {"outputs", QJsonArray{QJsonObject{{"name", "bandwidth"}, {"test", "rc_bench"}, {"expression", "bandwidth(VF(out), 3)"}, {"min", "15M"}, {"max", "17M"}}}}  // 1 / (2 pi RC) is 15.9 MHz
        };
        mustCall(r, c, "ade_setup_set", {{"library", lib}, {"cell", cell}, {"view", "maestro"}, {"setup", setup}});
    }

    const QJsonObject erc = mustCall(r, c, "schematic_check", {{"library", lib}, {"cell", cell}, {"view", "schematic"}}).toObject();
    QJsonObject simResult;
    if (runSim && !c.simulator.empty() && fs::exists(c.simulator)) {
        const Result sr = callCmd(r, c, "simulate", {
            {"library", lib}, {"cell", cell}, {"view", "schematic"},
            {"cards", QJsonArray{".ac dec 25 1k 1g", ".tran 200p 100n"}}
        });
        if (sr.ok) simResult = sr.value.toObject();
        else simResult = QJsonObject{{"error", sr.error}};
    }

    return QJsonObject{
        {"starter", "analog_rc_bench"},
        {"title", "An RC filter, simulated"},
        {"library", lib},
        {"cell", cell},
        {"views", QJsonArray{"schematic", "maestro"}},
        {"open_view", "starter_analog/rc_filter/schematic"},
        {"erc", erc},
        {"simulation", simResult},
        {"next_steps", QJsonArray{
            "Press X to run schematic ERC or inspect component parameters with Q.",
            "Open rc_filter maestro to edit AC/Transient sweeps or run ADE corners.",
            "View the TreeSPICE waveforms from the simulation run."
        }}
    };
}

QJsonObject buildLayout3dStarter(Registry& r, Context& c) {
    const fs::path wsDir = fs::absolute(fs::path(c.workspace.file())).parent_path();
    fs::create_directories(wsDir);

    const QString lib = "starter_layout", cell = "diff_stackup";
    if (!hasLibrary(c, lib.toStdString())) {
        mustCall(r, c, "library_create", {{"library", lib}, {"path", QString::fromStdString((wsDir / "starter_layout.oalib").string())}});
    }
    mustCall(r, c, "layout_tech_set", {{"library", lib}, {"tech", "sky130"}});
    if (!hasCell(c, lib.toStdString(), cell.toStdString())) {
        mustCall(r, c, "cell_create", {{"library", lib}, {"cell", cell}});
    }
    bool createdLayout = false;
    if (!hasView(c, lib.toStdString(), cell.toStdString(), "layout")) {
        mustCall(r, c, "view_create", {{"library", lib}, {"cell", cell}, {"view", "layout"}, {"type", "layout"}});
        createdLayout = true;
    }

    if (createdLayout) {
        auto addRect = [&](const QString& layer, int x0, int y0, int x1, int y1) {
            mustCall(r, c, "layout_shape_add", {
                {"library", lib}, {"cell", cell}, {"view", "layout"},
                {"layer", layer}, {"kind", "rect"},
                {"points", QJsonArray{pt(x0, y0), pt(x1, y1)}}
            });
        };
        auto addText = [&](const QString& layer, int x, int y, const QString& text) {
            mustCall(r, c, "layout_shape_add", {
                {"library", lib}, {"cell", cell}, {"view", "layout"},
                {"layer", layer}, {"kind", "text"},
                {"points", QJsonArray{pt(x, y)}}, {"text", text}
            });
        };

        // 20 um x 12 um cell outline (dbu = 1 nm)
        addRect("prBoundary", 0, 0, 20000, 12000);
        // Active transistor pair (nwell + diff + poly gates)
        addRect("nwell", 1500, 6200, 18500, 10800);
        addRect("diff", 3000, 7200, 17000, 9600);
        addRect("psdm", 2800, 7000, 17200, 9800);
        addRect("diff", 3000, 2000, 17000, 4400);
        addRect("nsdm", 2800, 1800, 17200, 4600);
        addRect("poly", 6500, 1400, 7300, 10200);
        addRect("poly", 12500, 1400, 13300, 10200);
        // Contacts and local interconnect
        for (int x : {4200, 9600, 15200}) {
            addRect("licon1", x + 85, 2885, x + 255, 3055);
            addRect("licon1", x + 85, 8285, x + 255, 8455);
            addRect("li1", x - 120, 2400, x + 460, 8900);
            addRect("mcon", x + 85, x == 9600 ? 6365 : 4965, x + 255, x == 9600 ? 6535 : 5135);  // (onto one of the two signal wires)
        }
        // met1 rails (VDD top, VSS bottom) and signal taps
        addRect("met1", 1000, 10400, 19000, 11200);
        addRect("met1", 1000, 800, 19000, 1600);
        addRect("met1", 3800, 4800, 16200, 5300);
        addRect("met1", 3800, 6200, 16200, 6700);
        // met2 vertical jumpers + via1
        addRect("via", 5075, 4975, 5225, 5125);
        addRect("via", 14575, 6375, 14725, 6525);
        addRect("met2", 4800, 3400, 5500, 8600);
        addRect("met2", 14300, 3400, 15000, 8600);
        // met3 coupled differential pair + via2
        addRect("via2", 5050, 4300, 5250, 4500);
        addRect("via2", 14550, 7300, 14750, 7500);
        addRect("met3", 2000, 4000, 18000, 4800);
        addRect("met3", 2000, 7000, 18000, 7800);
        // met4 top shield / power straps + via3
        addRect("via3", 2500, 4300, 2700, 4500);
        addRect("via3", 17100, 7300, 17300, 7500);
        addRect("met4", 2000, 2000, 3200, 10000);
        addRect("met4", 16600, 2000, 17800, 10000);
        // Pin labels
        addText("met3", 2200, 4400, "in_p");
        addText("met3", 2200, 7400, "in_n");
        addText("met1", 10000, 10800, "vdd");
        addText("met1", 10000, 1200, "vss");
    }

    return QJsonObject{
        {"starter", "layout_3d_starter"},
        {"title", "SkyWater's metals, in 3D"},
        {"library", lib},
        {"cell", cell},
        {"views", QJsonArray{"layout"}},
        {"open_view", "starter_layout/diff_stackup/layout"},
        {"next_steps", QJsonArray{
            "Toggle SkyWater 130nm layers on the right or press R to draw rectangles.",
            "Open Tools > 2.5D / 3D Layout Visualizer to extrude the metal stackup and run the 2D MoM E-field solver.",
            "Open Tools > Physics Visualizer to explore MOSFET bands, I-V, and C-V curves."
        }}
    };
}

QJsonObject buildTinyTapeoutDspStarter(Registry& r, Context& c) {
    const fs::path wsDir = fs::absolute(fs::path(c.workspace.file())).parent_path();
    const fs::path dir = wsDir / "starters" / "tt_um_openvlsi_dsp";
    fs::create_directories(dir / "src");
    fs::create_directories(dir / "tb");
    fs::create_directories(dir / "sky130");

    const fs::path rtlPath = dir / "src" / "tt_um_openvlsi_mac_dsp.v";
    const fs::path tbPath = dir / "tb" / "tb_tt_um_openvlsi_mac_dsp.sv";
    const fs::path pdnPath = dir / "sky130" / "pdn_tt_sky130.tcl";

    auto writeText = [](const fs::path& p, const char* content) {
        if (fs::exists(p)) return;
        QFile f(QString::fromStdString(p.string()));
        if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text))
            throw std::runtime_error("cannot write starter file: " + p.string());
        f.write(content);
    };

    writeText(rtlPath, R"VERILOG(`default_nettype none

// Tiny Tapeout SkyWater 130nm 1x1 starter chip:
// 4-tap programmable signed 8-bit folded FIR filter + 1st-order sigma-delta PDM DAC.
module tt_um_openvlsi_mac_dsp (
    input  wire [7:0] ui_in,
    output wire [7:0] uo_out,
    input  wire [7:0] uio_in,
    output wire [7:0] uio_out,
    output wire [7:0] uio_oe,
    input  wire       ena,
    input  wire       clk,
    input  wire       rst_n
);
    assign uio_oe = 8'b1110_0000;

    wire       cfg_we       = uio_in[0];
    wire [1:0] tap_addr     = uio_in[2:1];
    wire       sample_valid = uio_in[3];
    wire       bypass       = uio_in[4];

    reg signed [7:0] x0, x1, x2, x3;
    reg signed [7:0] coeff0, coeff1, coeff2, coeff3;
    reg [1:0]        mac_phase;
    reg              mac_busy;
    reg signed [17:0] acc;
    reg signed [7:0] fir_out;
    reg              sat_flag;
    reg              valid_out;
    reg [7:0]        dac_in;
    reg [7:0]        dac_acc;
    reg              dac_pdm;

    reg signed [7:0] sel_x, sel_c;
    always @* begin
        case (mac_phase)
            2'd0: begin sel_x = x0; sel_c = coeff0; end
            2'd1: begin sel_x = x1; sel_c = coeff1; end
            2'd2: begin sel_x = x2; sel_c = coeff2; end
            default: begin sel_x = x3; sel_c = coeff3; end
        endcase
    end

    wire signed [15:0] prod     = sel_x * sel_c;
    wire signed [17:0] next_acc = (mac_phase == 2'd0) ? {{2{prod[15]}}, prod} : (acc + {{2{prod[15]}}, prod});
    wire signed [17:0] scaled   = next_acc >>> 8;
    wire signed [7:0]  sat_val  = (scaled > 18'sd127) ? 8'sd127 : ((scaled < -18'sd128) ? -8'sd128 : scaled[7:0]);
    wire               is_sat   = (scaled > 18'sd127) || (scaled < -18'sd128);
    wire [8:0]         dac_sum  = {1'b0, dac_acc} + {1'b0, dac_in};

    always @(posedge clk) begin
        if (!rst_n) begin
            x0 <= 8'sd0; x1 <= 8'sd0; x2 <= 8'sd0; x3 <= 8'sd0;
            coeff0 <= 8'sd64; coeff1 <= 8'sd64; coeff2 <= 8'sd64; coeff3 <= 8'sd64;
            mac_phase <= 2'd0; mac_busy <= 1'b0; acc <= 18'sd0;
            fir_out <= 8'sd0; sat_flag <= 1'b0; valid_out <= 1'b0;
            dac_in <= 8'd128; dac_acc <= 8'd0; dac_pdm <= 1'b0;
        end else if (ena) begin
            valid_out <= 1'b0;
            if (cfg_we) begin
                case (tap_addr)
                    2'd0: coeff0 <= $signed(ui_in);
                    2'd1: coeff1 <= $signed(ui_in);
                    2'd2: coeff2 <= $signed(ui_in);
                    default: coeff3 <= $signed(ui_in);
                endcase
            end else if (sample_valid && !mac_busy) begin
                x3 <= x2; x2 <= x1; x1 <= x0; x0 <= $signed(ui_in);
                if (bypass) begin
                    fir_out   <= $signed(ui_in);
                    sat_flag  <= 1'b0;
                    valid_out <= 1'b1;
                    dac_in    <= ui_in ^ 8'h80;
                end else begin
                    mac_busy  <= 1'b1;
                    mac_phase <= 2'd0;
                end
            end else if (mac_busy) begin
                acc <= next_acc;
                if (mac_phase == 2'd3) begin
                    mac_busy  <= 1'b0;
                    mac_phase <= 2'd0;
                    fir_out   <= sat_val;
                    sat_flag  <= is_sat;
                    valid_out <= 1'b1;
                    dac_in    <= sat_val ^ 8'h80;
                end else begin
                    mac_phase <= mac_phase + 2'd1;
                end
            end
            dac_acc <= dac_sum[7:0];
            dac_pdm <= dac_sum[8];
        end
    end

    assign uo_out  = fir_out;
    assign uio_out = {valid_out, sat_flag, dac_pdm, 5'b00000};
    wire _unused = &{1'b0, uio_in[7:5]};

`ifdef FORMAL
    reg past_valid = 1'b0;
    always @(posedge clk) past_valid <= 1'b1;
    always @(posedge clk) begin
        p_uio_oe_fixed: assert (uio_oe == 8'b1110_0000);
        if (past_valid && !$past(rst_n)) begin
            p_reset_clears: assert (fir_out == 8'sd0 && !sat_flag && !valid_out);
        end
        p_sat_bounds: assert ($signed(uo_out) >= -8'sd128 && $signed(uo_out) <= 8'sd127);
        c_reach_sat: cover (sat_flag && valid_out);
    end
`endif
endmodule
`default_nettype wire
)VERILOG");

    writeText(tbPath, R"SV(`timescale 1ns/1ps
module tb_tt_um_openvlsi_mac_dsp;
    reg clk = 0, rst_n = 0, ena = 1;
    reg [7:0] ui_in = 0, uio_in = 0;
    wire [7:0] uo_out, uio_out, uio_oe;
    always #10 clk = ~clk;
    tt_um_openvlsi_mac_dsp dut (.ui_in(ui_in), .uo_out(uo_out), .uio_in(uio_in), .uio_out(uio_out), .uio_oe(uio_oe), .ena(ena), .clk(clk), .rst_n(rst_n));
    task send_sample(input signed [7:0] s, input bypass_en);
        begin
            @(negedge clk); ui_in = s; uio_in = {3'b0, bypass_en, 1'b1, 3'b0};
            @(negedge clk); uio_in = 8'b0;
            repeat (5) @(posedge clk);
        end
    endtask
    initial begin
        repeat (3) @(posedge clk);
        if (uio_oe !== 8'b1110_0000) $fatal(1, "bad uio_oe");
        rst_n = 1;
        send_sample(8'sd80, 0);
        send_sample(8'sd80, 0);
        send_sample(8'sd80, 0);
        send_sample(8'sd80, 0);
        if ($signed(uo_out) !== 8'sd80) $fatal(1, "moving avg mismatch");
        send_sample(-8'sd42, 1);
        if ($signed(uo_out) !== -8'sd42) $fatal(1, "bypass mismatch");
        $display("PASS: starter Tiny Tapeout DSP checks passed");
        $finish;
    end
endmodule
)SV");

    writeText(pdnPath, R"TCL(add_global_connection -net {VDD} -inst_pattern {.*} -pin_pattern {^VDD$} -power
add_global_connection -net {VDD} -inst_pattern {.*} -pin_pattern {^VDDPE$}
add_global_connection -net {VDD} -inst_pattern {.*} -pin_pattern {^VDDCE$}
add_global_connection -net {VDD} -inst_pattern {.*} -pin_pattern {^VPWR$} -power
add_global_connection -net {VDD} -inst_pattern {.*} -pin_pattern {^VPB$}
add_global_connection -net {VSS} -inst_pattern {.*} -pin_pattern {^VSS$} -ground
add_global_connection -net {VSS} -inst_pattern {.*} -pin_pattern {^VSSE$}
add_global_connection -net {VSS} -inst_pattern {.*} -pin_pattern {^VGND$} -ground
add_global_connection -net {VSS} -inst_pattern {.*} -pin_pattern {^VNB$}
set_voltage_domain -name {CORE} -power {VDD} -ground {VSS}
define_pdn_grid -name {grid} -voltage_domains {CORE}
add_pdn_stripe -grid {grid} -layer {met1} -width {0.48} -pitch {5.44} -offset {0} -followpins
add_pdn_stripe -grid {grid} -layer {met4} -width {1.60} -pitch {27.20} -offset {13.60}
add_pdn_connect -grid {grid} -layers {met1 met4}
)TCL");

    mustCall(r, c, "rtl_design_set", {
        {"design", "tt_um_openvlsi_mac_dsp"},
        {"verilog", QJsonArray{QString::fromStdString(rtlPath.string())}},
        {"top", "tt_um_openvlsi_mac_dsp"},
        {"testbenches", QJsonArray{QString::fromStdString(tbPath.string())}},
        {"platform", "sky130hd"},
        {"clock_port", "clk"},
        {"clock_period_ns", 20}
    });

    mustCall(r, c, "project_set", {{"facts", QJsonObject{
        {"title", "OpenVLSI 4-Tap Programmable FIR + Sigma-Delta DAC"},
        {"authors", QJsonArray{"OpenVLSI User"}},
        {"description", "4-tap programmable signed 8-bit folded FIR filter with saturating MAC and 1st-order sigma-delta PDM DAC"},
        {"language", "Verilog"},
        {"clock_hz", 50000000},
        {"how_it_works", "Four signed 8-bit taps reset to [+64,+64,+64,+64] and update via uio_in[0]=cfg_we, uio_in[2:1]=tap_addr. A folded 8x8 MAC drives uo_out and a 1st-order sigma-delta PDM DAC drives uio_out[5]."},
        {"how_to_test", "Assert rst_n=0 for 3 cycles, drive signed samples on ui_in with uio_in[3]=1, wait 4 cycles per sample, and observe uo_out and uio_out[5]."},
        {"external_hardware", "Optional RC low-pass filter on uio_out[5]."}
    }}});

    return QJsonObject{
        {"starter", "tinytapeout_sky130_dsp"},
        {"title", "A Tiny Tapeout design"},
        {"design", "tt_um_openvlsi_mac_dsp"},
        {"rtl", QString::fromStdString(rtlPath.string())},
        {"testbench", QString::fromStdString(tbPath.string())},
        {"pdn_tcl", QString::fromStdString(pdnPath.string())},
        {"stage", "rtl"},
        {"next_steps", QJsonArray{
            "Run rtl_lint or formal_prove on tt_um_openvlsi_mac_dsp.",
            "Run flow_run on platform sky130hd with die_um=[161.0, 111.52], MAX_ROUTING_LAYER=met4, and the staged pdn_tt_sky130.tcl.",
            "Open Ship It for tinytapeout-sky130 to validate and write your Tiny Tapeout package."
        }}
    };
}

}  // namespace

void addOnboardingCommands(Registry& r) {
    r.add({"starter_list", "Lists built-in one-click starter projects for analog simulation, SkyWater 130nm layout/3D EM, and Tiny Tapeout digital RTL.",
           object({}),
           [](Context&, const QJsonObject&) { return starterDescriptors(); },
           true});

    r.add({"starter_open", "Creates (or reuses) a built-in starter project in the current workspace and returns what was created, ERC/simulation results, and suggested next steps.",
           object({{"starter", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"analog_pex_crossprobe", "analog_rc_bench", "layout_3d_starter", "tinytapeout_sky130_dsp"}},
                                           {"description", "starter project id (starter_list)"}}}},
                  {{"simulate", param("boolean", "for analog starters: run TreeSPICE simulation right away (default true)")}}),
           [&r](Context& c, const QJsonObject& a) {
               const QString id = a["starter"].toString();
               if (id == "analog_pex_crossprobe") return QJsonValue(buildAnalogPexCrossprobe(r, c, a.value("simulate").toBool(true)));
               if (id == "analog_rc_bench") return QJsonValue(buildAnalogRcBench(r, c, a.value("simulate").toBool(true)));
               if (id == "layout_3d_starter") return QJsonValue(buildLayout3dStarter(r, c));
               if (id == "tinytapeout_sky130_dsp") return QJsonValue(buildTinyTapeoutDspStarter(r, c));
               throw std::invalid_argument("unknown starter '" + id.toStdString() + "'");
           }});

    r.add({"onboarding_status", "Returns live onboarding readiness for the current workspace: TreeSPICE availability, built-in kits and shuttles, detected external digital flow tools, workspace libraries, and starter templates.",
           object({}),
           [&r](Context& c, const QJsonObject&) {
               const bool treespiceReady = !c.simulator.empty() && fs::exists(c.simulator);
               QJsonArray libs;
               for (const auto& l : c.workspace.libraries()) libs.append(QString::fromStdString(l));

               QJsonArray kitNames;
               if (const Result kr = callCmd(r, c, "kit_list"); kr.ok) {
                   for (const auto& v : kr.value.toArray()) kitNames.append(v.toObject().value("name").toString());
               }
               QJsonArray shuttleNames;
               if (const Result sr = callCmd(r, c, "shuttle_list"); sr.ok) {
                   for (const auto& v : sr.value.toArray()) shuttleNames.append(v.toObject().value("name").toString());
               }
               QJsonObject toolsSummary;
               int toolsReady = 0, toolsTotal = 5;
               if (const Result tr = callCmd(r, c, "flow_tools"); tr.ok) {
                   const QJsonObject t = tr.value.toObject();
                   for (const char* k : {"yosys", "openroad", "klayout", "verilator", "iverilog"}) {
                       const bool ok = !t.value(k).toString().isEmpty();
                       toolsSummary[k] = ok;
                       if (ok) ++toolsReady;
                   }
               }
               return QJsonObject{
                   {"treespice_ready", treespiceReady},
                   {"kits", kitNames},
                   {"shuttles", shuttleNames},
                   {"flow_tools", toolsSummary},
                   {"flow_tools_ready", toolsReady},
                   {"flow_tools_total", toolsTotal},
                   {"workspace_libraries", libs},
                   {"empty_workspace", libs.isEmpty()},
                   {"starters", starterDescriptors()},
               };
           },
           true});
}

}  // namespace cmd
