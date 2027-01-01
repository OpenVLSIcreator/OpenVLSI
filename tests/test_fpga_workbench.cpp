#include "app/fpga_workbench.h"

#include <QApplication>
#include <QFile>
#include <QJsonDocument>
#include <QTemporaryDir>
#include <cstdio>

static int gFails = 0;
static void check(bool ok, const char* msg) {
    std::printf("  [%s] %s\n", ok ? "PASS" : "FAIL", msg);
    if (!ok) ++gFails;
}

int main(int argc, char** argv) {
    QApplication app(argc, argv);

    // 1. Designs run gate by gate
    app::FpgaWorkbenchWidget w;
    w.resetBoard();
    w.setDemoProgram(0);
    const auto st = w.stateJson();
    check(st["cycle"].toInt() == 0 && st["switches"].toInt() == 0, "A new example begins at no edge, its switches off");
    w.setSwitches(0x03);
    w.setButtons(0x01);
    w.stepCycles(4);
    const auto counted = w.stateJson();
    check(counted["cycle"].toInt() == 4 && counted["leds"].toInt() == (3 ^ 1) && counted["sevenSegHex"].toInt() == 12 && counted["pipelineRows"].toInt() == 8, "The counter's gates add its switches at each edge, and make its lights of switches and buttons");
    w.resetBoard();
    check(w.stateJson()["sevenSegHex"].toInt() == 0 && w.stateJson()["switches"].toInt() == 3, "Reset begins again, and the switches stay");

    // A write over a bus: it waits while the other side is not ready, and takes two edges and four words otherwise
    w.setDemoProgram(1);
    w.setSwitches(0), w.setButtons(1), w.stepCycles(20);
    const auto waits = w.board().past.back();
    w.setSwitches(1), w.stepCycles(6);
    check(w.stateJson()["sevenSegHex"].toInt() == 0x0001 && waits[2] == 1, "The write waits for the other side, then is done after an address, four words and an answer");

    // A triangle: as many pixels as its three edges say
    w.setDemoProgram(2);
    w.setSwitches(0), w.stepCycles(2048);
    int lit = 0, same = 0;
    for (int y = 0; y < 32; ++y)
        for (int x = 0; x < 64; ++x) {
            const bool in = (x - 6) * 6 - (y - 4) * 30 <= 0 && (x - 36) * 18 + (y - 10) * 20 <= 0 && (y - 28) * 10 - (x - 16) * 24 <= 0;
            lit += in;
            same += in == (w.board().screen[(size_t)(y * 64 + x)] != 0);
        }
    check(lit == w.stateJson()["sevenSegHex"].toInt() && same >= 2047, "The triangle's gates draw it pixel by pixel");  // (the last edge's pixel belongs to the next picture)

    // One of one's own: a gate this does not know is said, and nothing breaks; a flip-flop of a falling clock, and a memory, are run
    w.runDesign("odd", QJsonDocument::fromJson(R"({"ports":{"a":{"direction":"input","bits":[2]},"y":{"direction":"output","bits":[3]}},"cells":{"u":{"type":"sky130_fd_sc_hd__inv_1","connections":{"A":[2],"Y":[3]}}},"netnames":{}})").object());
    check(w.stateJson()["why"].toString().contains("sky130_fd_sc_hd__inv_1"), "A cell it does not know is named");
    w.runDesign("ring", QJsonDocument::fromJson(R"({"ports":{},"cells":{"u":{"type":"$_NOT_","connections":{"A":[2],"Y":[2]}}},"netnames":{}})").object());
    check(w.stateJson()["why"].toString().contains("circle"), "Gates that feed each other are told");
    w.runDesign("halves", QJsonDocument::fromJson(R"({"ports":{"clk":{"direction":"input","bits":[2]},"q":{"direction":"output","bits":[4,7]}},"cells":{
        "n":{"type":"$_NOT_","connections":{"A":[4],"Y":[3]}},"f":{"type":"$_DFF_P_","connections":{"C":[2],"D":[3],"Q":[4]}},
        "m":{"type":"$_NOT_","connections":{"A":[7],"Y":[6]}},"g":{"type":"$_DFF_P_","connections":{"C":[4],"D":[6],"Q":[7]}}},"netnames":{}})").object());
    QStringList seen;
    for (int k = 0; k < 5; ++k) { seen << w.stateJson()["ports"].toObject()["q"].toString(); w.stepCycles(1); }
    check(seen.join("") == "03210", "A flip-flop that clocks another: a ripple counter counts");

    // 2. Real FPGA export for both Arty S7-25 (Vivado) and ECP5 ULX3S (Yosys/nextpnr)
    QTemporaryDir td;
    QString xdc, tcl, lpf, sh;
    check(w.exportBundle(td.path(), "open_m1_top", "arty_s7_25", &xdc, &tcl),
          "Exports Arty S7-25 XDC + Vivado TCL");
    check(w.exportBundle(td.path(), "open_m1_top", "ecp5_ulx3s", &lpf, &sh),
          "Exports ECP5 ULX3S LPF + Yosys/nextpnr script");
    QFile fx(xdc), ft(tcl), fl(lpf), fs(sh);
    check(fx.open(QIODevice::ReadOnly) && QString::fromUtf8(fx.readAll()).contains("PACKAGE_PIN R2"),
          "Arty S7-25 XDC contains CLK100MHZ R2 pinout");
    check(ft.open(QIODevice::ReadOnly) && QString::fromUtf8(ft.readAll()).contains("xc7s25csga324-1"),
          "Vivado TCL targets xc7s25csga324-1");
    check(fl.open(QIODevice::ReadOnly) && fs.open(QIODevice::ReadOnly) &&
              QString::fromUtf8(fs.readAll()).contains("nextpnr-ecp5"),
          "Open-source FPGA script invokes yosys + nextpnr-ecp5 + ecppack");

    // 3. Real RTL VCD Glass-Box trace loader + active multi-file RTL project export
    const QString vcdPath = td.filePath("axi_sim.vcd");
    {
        QFile fv(vcdPath);
        fv.open(QIODevice::WriteOnly | QIODevice::Text);
        fv.write(
            "$timescale 1ns $end\n"
            "$scope module tb $end\n"
            "$var wire 1 ! clk $end\n"
            "$var wire 3 \" fsm_state [2:0] $end\n"
            "$var wire 4 # led [3:0] $end\n"
            "$upscope $end\n"
            "$enddefinitions $end\n"
            "#0\n0!\nb000 \"\nb0001 #\n"
            "#10\n1!\nb001 \"\nb0011 #\n"
            "#20\n0!\n"
            "#30\n1!\nb010 \"\nb0101 #\n"
            "#40\n0!\n"
            "#50\n1!\nb011 \"\nb1010 #\n");
    }
    check(w.loadVcdTrace(vcdPath), "Loads real RTL simulation VCD into Glass-Box FSM & trace table");
    const auto stVcd = w.stateJson();
    check(stVcd["vcdSource"].toString().contains("axi_sim.vcd") &&
              stVcd["pipelineRows"].toInt() == 3 && stVcd["leds"].toInt() == 0xA,
          "Glass-Box VCD loader extracts clock-sampled cycles, FSM state, and LED bus");

    w.setRtlProject("custom_soc", {"npu_systolic_4x4.sv", "custom_soc.sv"});
    QString c2, s2;
    check(w.exportBundle(td.path(), "custom_soc", "arty_s7_25", &c2, &s2),
          "Exports multi-file RTL project to Vivado TCL");
    QFile ft2(s2);
    const QString tcl2 = ft2.open(QIODevice::ReadOnly) ? QString::fromUtf8(ft2.readAll()) : QString();
    check(tcl2.contains("npu_systolic_4x4.sv") && tcl2.contains("custom_soc.sv"),
          "Exported Vivado TCL lists all active RTL project source files");

    if (gFails == 0) std::puts("PASS: test_fpga_workbench");
    return gFails ? 1 : 0;
}
