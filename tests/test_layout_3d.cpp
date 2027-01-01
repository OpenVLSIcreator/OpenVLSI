#include "app/layout_3d_view.h"
#include "layout/stack.h"

#include <QApplication>
#include <QFile>
#include <QTemporaryDir>
#include <cmath>
#include <cstdio>

static int gFails = 0;
static void check(bool ok, const char* msg) {
    std::printf("  [%s] %s\n", ok ? "PASS" : "FAIL", msg);
    if (!ok) ++gFails;
}

int main(int argc, char** argv) {
    QApplication app(argc, argv);

    // 1. 2D MoM Cross-Section Field Solver: two coupled microstrips over ground plane
    const std::vector<layout::Bar> bars = {
        {1.0, 2.0, 1.0, 1.5},
        {2.5, 3.5, 1.0, 1.5}
    };
    const auto f = layout::solveCrossSectionField(bars, 3.9, 0, 40, 28);
    check(f.capFfPerUm.size() == 2 && f.capFfPerUm[0][0] > 0.05 && f.capFfPerUm[0][1] > 0.01,
          "2D MoM solves positive ground and mutual coupling capacitance");
    check(std::abs(f.capFfPerUm[0][1] - f.capFfPerUm[1][0]) < 1e-12,
          "Capacitance matrix is exactly symmetric (C12 == C21)");
    check(f.maxEMag > 0.5 && f.phi.size() == static_cast<size_t>(f.nx * f.nz),
          "Electrostatic potential phi and |E| field grid computed cleanly");

    // 2. All 4 presets build real 3D geometry & slice cleanly
    for (int preset = 0; preset < 4; ++preset) {
        const auto boxes = app::buildPreset3DLayout(preset);
        const auto cut = app::sliceAndSolveCrossSection(boxes, 0.5, true, 3.9, 0);
        check(!boxes.empty() && !cut.bars.empty() && cut.error.isEmpty() && cut.field.maxEMag > 0.0,
              "3D layout preset extrudes and solves A-A' cross-section MoM field");
    }

    // 3. Gmsh .geo + Palace 0.20.0 Driven JSON export
    QTemporaryDir td;
    app::Layout3DWidget w;
    w.loadPreset(1);  // Spiral inductor PCell
    w.setTab(1);
    w.setExplode(0.4);
    w.setCutPosition(0.5);
    QString geoPath, jsonPath;
    check(w.exportEmToDir(td.path(), &geoPath, &jsonPath), "Exports Gmsh .geo and Palace Driven JSON bundle");
    QFile gf(geoPath), jf(jsonPath);
    const QString gtxt = gf.open(QIODevice::ReadOnly | QIODevice::Text) ? QString::fromUtf8(gf.readAll()) : QString();
    const QString jtxt = jf.open(QIODevice::ReadOnly | QIODevice::Text) ? QString::fromUtf8(jf.readAll()) : QString();
    check(gtxt.contains("SetFactory(\"OpenCASCADE\")") && gtxt.contains("Box("),
          "Gmsh .geo contains OpenCASCADE 3D boxes");
    check(jtxt.contains("\"Domains\"") && jtxt.contains("\"LumpedPort\"") && jtxt.contains("\"Excitation\""),
          "Palace JSON contains valid Driven EM configuration");

    const auto st = w.stateJson();
    check(st["shapes3D"].toInt() >= 10 && st["cGndFfPerUm"].toDouble() > 0.0 && st["maxEMagVPerUm"].toDouble() > 0.0,
          "Layout3DWidget stateJson reports live 3D shape count and MoM parasitics");

    // 4. Real design-flow bridge: MoM R/C handoff signal to SI Eye/PEX Analyzer + Palace runner fail-closed
    double gotCap = 0.0, gotRes = 0.0, gotXtalk = -1.0;
    QString gotLabel;
    QObject::connect(&w, &app::Layout3DWidget::sendParasiticsToSi,
                     [&](double c, double r, double x, const QString& lbl) {
                         gotCap = c; gotRes = r; gotXtalk = x; gotLabel = lbl;
                     });
    w.sendCurrentParasiticsToSi(1000.0);
    check(gotCap > 10.0 && gotRes > 1.0 && gotXtalk >= 0.0 && gotLabel.contains("MoM"),
          "sendCurrentParasiticsToSi emits real extracted C/R/xtalk for SI Eye Analyzer");
    QString emLog;
    (void)w.runPalaceEm(td.path(), &emLog);
    check(!emLog.isEmpty(), "runPalaceEm exports files and returns diagnostic log");

    // 5. A real layout at its process's own heights: metals above each other, gates and diffusion under them, an L still an L, an implant nowhere
    const layout::Tech& tech = layout::needTechNamed("sg13g2");
    const auto stack = layout::stackOf(tech);
    bool rising = tech.metals.size() == 7;
    for (size_t k = 1; k < tech.metals.size(); ++k) rising = rising && stack.at(tech.metals[k].layer).z0 > stack.at(tech.metals[k - 1].layer).z1 && stack.at(tech.vias[k - 1].cutLayer).z1 == stack.at(tech.metals[k].layer).z0;
    const auto key = [&](const char* name) { return *layout::layerNamed(&tech, name); };
    check(rising && stack.at(key("GatPoly")).z1 < stack.at(key("Metal1")).z0 && stack.at(key("Activ")).z1 <= 0 && std::abs(stack.at(key("TopMetal2")).z1 - 14.16) < 1e-9 && !stack.count(key("pSD")),
          "a process's stack rises from its diffusion to its last metal, and an implant is not in it");
    oadb::Workspace ws = oadb::Workspace::load((td.path() + "/ws.libs").toStdString());
    oadb::Library& lib = ws.createLibrary("l", (td.path() + "/l.oalib").toStdString());
    lib.createCell("c");
    lib.createView("c", "layout", "layout");
    const auto shape = [&](const char* layer, std::vector<oadb::Point> points) {
        oadb::LayoutShape one;
        one.layer = key(layer).first, one.datatype = key(layer).second, one.kind = "polygon", one.points = std::move(points);
        lib.addLayoutShape("c", "layout", one);
    };
    shape("Metal1", {{0, 0}, {3000, 0}, {3000, 1000}, {1000, 1000}, {1000, 4000}, {0, 4000}});
    shape("pSD", {{0, 0}, {5000, 0}, {5000, 5000}, {0, 5000}});
    double area = 0;
    const auto solids = app::extrudeCellView3D(ws, "l", "c", "layout", &tech);
    for (const auto& b : solids) area += (b.x1 - b.x0) * (b.y1 - b.y0);
    check(solids.size() == 2 && std::abs(area - 6) < 1e-6 && std::abs(solids[0].z0 - 0.93) < 1e-9, "an L of metal is two boxes of its own area at its own height");

    if (gFails == 0) std::puts("PASS: test_layout_3d");
    return gFails ? 1 : 0;
}
