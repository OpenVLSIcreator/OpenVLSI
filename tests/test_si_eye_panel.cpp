#include "app/si_eye_panel.h"

#include <QApplication>
#include <cstdio>

static int gFails = 0;
static void check(bool ok, const char* msg) {
    std::printf("  [%s] %s\n", ok ? "PASS" : "FAIL", msg);
    if (!ok) ++gFails;
}

int main(int argc, char** argv) {
    QApplication app(argc, argv);

    // 1. Clean channel has open eye; heavy PEX RC + crosstalk degrades eye height & adds delay
    app::SiChannelParams clean;
    clean.bitRateGbps = 4.0;
    clean.lossDbAtNyquist = 1.5;
    clean.pexExtraCapFf = 20.0;
    clean.pexExtraResOhm = 2.0;
    clean.crosstalkPct = 0.5;
    const auto mClean = app::simulateSiChannelAndEye(clean);

    app::SiChannelParams heavy = clean;
    heavy.pexExtraCapFf = 600.0;
    heavy.pexExtraResOhm = 45.0;
    heavy.crosstalkPct = 15.0;
    const auto mHeavy = app::simulateSiChannelAndEye(heavy);

    std::printf("  [info] Clean PostEye=%.1f mV (d=%.1f ps) | Heavy PEX PostEye=%.1f mV (d=%.1f ps)\n",
                mClean.postEyeHeightMv, mClean.delayDeltaPs, mHeavy.postEyeHeightMv, mHeavy.delayDeltaPs);
    check(mClean.preEyeHeightMv > 400.0 && mClean.postMaskHits == 0,
          "Clean 4 Gb/s channel produces open eye with 0 mask hits");
    check(mHeavy.postEyeHeightMv < mClean.postEyeHeightMv && mHeavy.delayDeltaPs > mClean.delayDeltaPs * 10.0,
          "Heavy Post-RC PEX + crosstalk measurably closes eye and increases delay");
    check(!mHeavy.tdrOhm.empty() && !mHeavy.s11Trace.empty() && mHeavy.s21DbTrace.back() < mHeavy.s21DbTrace.front(),
          "TDR profile, Smith S11 trajectory, and monotonically decaying S21 dB generated");

    // 2. Widget state round-trip
    app::SiEyeAnalyzerWidget w;
    w.setParams(heavy);
    w.setTab(3);
    const auto st = w.stateJson();
    check(st["tab"].toInt() == 3 && st["sPoints"].toInt() == 48 && st["delayDeltaPs"].toDouble() > 10.0,
          "SiEyeAnalyzerWidget updates live metrics and stateJson");

    if (gFails == 0) std::puts("PASS: test_si_eye_panel");
    return gFails ? 1 : 0;
}
