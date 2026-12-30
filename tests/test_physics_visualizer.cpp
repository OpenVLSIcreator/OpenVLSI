#include "app/physics_visualizer.h"

#include <QApplication>
#include <cmath>
#include <cstdio>

static int gFails = 0;
static void check(bool ok, const char* msg) {
    std::printf("  [%s] %s\n", ok ? "PASS" : "FAIL", msg);
    if (!ok) ++gFails;
}

int main(int argc, char** argv) {
    QApplication app(argc, argv);

    // 1. Planar MOSFET bias regimes: Cutoff -> Linear -> Saturation
    app::DeviceParams p;
    p.arch = app::DeviceArch::PlanarMosfet;
    p.lgNm = 130.0;
    p.toxNm = 2.5;
    p.vgs = 0.05;
    p.vds = 0.6;
    const auto mCut = app::solveDevicePhysics(p);
    check(mCut.region == "Cutoff" || mCut.region == "Subthreshold", "Low Vgs enters cutoff/subthreshold");

    p.vgs = 1.0;
    p.vds = 0.05;
    const auto mLin = app::solveDevicePhysics(p);
    check(mLin.region == "Linear / Triode" && mLin.idMa > mCut.idMa * 100.0,
          "High Vgs, low Vds enters Linear / Triode with >>100x current");

    p.vds = 1.0;
    const auto mSat = app::solveDevicePhysics(p);
    check((mSat.region == "Saturation" || mSat.region == "Velocity Saturated") && mSat.idMa > mLin.idMa &&
              mSat.gmMs > 0.0 && mSat.gmOverId > 0.0,
          "High Vgs, high Vds enters Saturation with positive gm and gm/Id");

    // 2. Short-channel electrostatic superiority: GAA Nanosheet vs Planar at Lg = 14 nm
    app::DeviceParams pShort = p;
    pShort.lgNm = 14.0;
    pShort.toxNm = 1.0;
    pShort.arch = app::DeviceArch::PlanarMosfet;
    const auto mPlanar14 = app::solveDevicePhysics(pShort);
    pShort.arch = app::DeviceArch::GaaNanosheet;
    const auto mGaa14 = app::solveDevicePhysics(pShort);
    std::printf("  [info] 14nm Planar DIBL=%.1f mV/V SS=%.1f mV/dec | GAA DIBL=%.1f mV/V SS=%.1f mV/dec\n",
                mPlanar14.diblMvV, mPlanar14.ssMvDec, mGaa14.diblMvV, mGaa14.ssMvDec);
    check(mGaa14.diblMvV < mPlanar14.diblMvV * 0.5 && mGaa14.ssMvDec < mPlanar14.ssMvDec,
          "GAA Nanosheet strongly suppresses DIBL and improves subthreshold swing vs 14nm Planar");

    // 3. MOS C-V behavior: LF recovers in strong inversion while HF stays at Cmin
    const double cLfInv = app::solveGateCapNorm(p, 1.3, false);
    const double cHfInv = app::solveGateCapNorm(p, 1.3, true);
    check(cLfInv > cHfInv + 0.25, "MOS C-V shows LF inversion recovery vs HF depletion plateau");

    // 4. SoC PPACT scaling and bottleneck detection
    app::PpactParams soc130{0, 4, 16, 4, 1.0, 64.0};
    app::PpactParams soc3nm{3, 8, 32, 8, 2.5, 16.0};
    const auto r130 = app::solveSocPpact(soc130);
    const auto r3nm = app::solveSocPpact(soc3nm);
    check(r3nm.perfTops > r130.perfTops && r3nm.bottleneck.contains("Memory-Bound"),
          "SoC PPACT model scales compute and detects low-BW Memory-Bound bottleneck");

    // 5. Widget programmatic API & JSON state round-trip
    app::PhysicsVisualizerWidget w;
    w.setDeviceArch(app::DeviceArch::GaaNanosheet);
    w.setGeometry(10.0, 1.0, 17.5, 300.0);
    w.setBias(0.9, 0.8, 0.0);
    w.setProcessStep(6);
    w.setTab(4);
    const auto st = w.stateJson();
    check(st["arch"].toString() == "GAA Nanosheet" && st["processStep"].toInt() == 6 && st["tab"].toInt() == 4 &&
              st["vth"].toDouble() > 0.0 && st["ppact"].toObject()["perfTops"].toDouble() > 0.0,
          "PhysicsVisualizerWidget updates live metrics and exports complete stateJson");

    // 6. Real design-flow hooks: live TreeSPICE .op overlay + PnR flow_report PPACT ingestion
    w.applyOperatingPoint(QJsonObject{
        {"name", "MN1"}, {"cell", "sg13_lv_nmos"}, {"kind", "mos"},
        {"vgs", 0.72}, {"vds", 0.90}, {"vbs", 0.0}, {"vth", 0.34}, {"vdsat", 0.28},
        {"id", 0.00125}, {"gm", 0.0062}, {"gds", 0.00018}, {"gm_id", 4.96}, {"region", "saturation"}
    }, "inv_tb .op");
    w.applyFlowReport(QJsonObject{
        {"area_um2", 145000.0}, {"power_w", 0.18}, {"wns", 0.42},
        {"clock_period_ns", 2.0}, {"instances", 8420}, {"utilization", 0.62}
    }, "open_m1_run");
    const auto stLive = w.stateJson();
    check(stLive["liveOpSource"].toString().contains("MN1") &&
              std::abs(stLive["idMa"].toDouble() - 1.25) < 1e-4 &&
              stLive["liveFlowSource"].toString().contains("open_m1_run") &&
              stLive["ppact"].toObject()["bottleneck"].toString().contains("Timing Clean"),
          "PhysicsVisualizer ingests real TreeSPICE .op MOSFET records and PnR flow_report PPACT metrics");

    if (gFails == 0) std::puts("PASS: test_physics_visualizer");
    return gFails ? 1 : 0;
}
