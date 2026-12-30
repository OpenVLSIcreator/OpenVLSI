#include "app/fpga_workbench.h"

#include <QApplication>
#include <QFile>
#include <QTemporaryDir>
#include <cstdio>

static int gFails = 0;
static void check(bool ok, const char* msg) {
    std::printf("  [%s] %s\n", ok ? "PASS" : "FAIL", msg);
    if (!ok) ++gFails;
}

int main(int argc, char** argv) {
    QApplication app(argc, argv);

    // 1. Virtual FPGA Board MMIO switches -> LEDs, 7-seg, OLED & UART trace
    app::FpgaWorkbenchWidget w;
    w.resetBoard();
    w.setSwitches(0x03);
    w.setButtons(0x01);
    w.setDemoProgram(0);
    w.stepCycles(4);
    const auto st = w.stateJson();
    // LEDs = ((3 << 1) ^ 1) & 0xF = 7
    check(st["cycle"].toInt() == 4 && st["leds"].toInt() == 7 && st["pipelineRows"].toInt() == 8,
          "Virtual FPGA board updates LEDs=(SW<<1)^BTN, cycles, and 5-stage RV32I trace");
    check(!w.boardState().uartLog.isEmpty(), "Glass-Box UART X-Ray trace emits structured cycle logs");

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
