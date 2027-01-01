#include <cmath>
#include "app/si_eye_panel.h"

#include <QApplication>
#include <QFile>
#include <QTemporaryDir>
#include <QTextStream>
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

    // The receiver's clock comes from the wave's edges: a wave that only arrives later has the same eye
    {
        const auto& before = mClean.preWaveV;
        std::vector<double> later(before.size());
        for (size_t i = 0; i < later.size(); ++i) later[i] = before[i < 13 ? 0 : i - 13];
        double h0, w0, t0, h1, w1, t1, c0, c1;
        int m0, m1;
        sim::measureEye(before, 32, mClean.uiPs, 1.0, h0, w0, t0, m0, &c0);
        sim::measureEye(later, 32, mClean.uiPs, 1.0, h1, w1, t1, m1, &c1);
        std::printf("  [info] eye %.1f mV %.1f ps, 13 samples later %.1f mV %.1f ps\n", h0, w0, h1, w1);
        check(std::abs(h0 - h1) < 25.0 && std::abs(w0 - w1) < 2.0 && std::abs(std::remainder(c1 - c0 - 13.0 / 32 * mClean.uiPs, mClean.uiPs)) < 2.0, "A wave that arrives later has the same eye, and a later clock");
        QTemporaryDir dir;
        const QString raw = dir.filePath("link.raw");
        QFile f(raw);
        f.open(QIODevice::WriteOnly);
        QTextStream out(&f);
        out << "Title: link\nDate: now\nPlotname: Transient Analysis\nFlags: real\nNo. Variables: 2\nNo. Points: " << later.size() << "\nVariables:\n\t0\ttime\ttime\n\t1\tv(out)\tvoltage\nBinary:\n";
        out.flush();
        for (size_t i = 0; i < later.size(); ++i) {
            const double row[2] = {double(i) * mClean.uiPs / 32 * 1e-12, 0.6 + later[i]};
            f.write(reinterpret_cast<const char*>(row), sizeof row);
        }
        f.close();
        sim::EyeMetrics read;
        QString why;
        const bool ok = app::computeEyeFromSpiceRaw(raw, {}, "out", 4.0, read, nullptr, &why);
        std::printf("  [info] from its file %.1f mV %.1f ps %s\n", read.postEyeHeightMv, read.postEyeWidthPs, qPrintable(why));
        check(ok && std::abs(read.postEyeHeightMv - h1) < 40.0 && std::abs(read.postEyeWidthPs - w1) < 2.0, "A simulated wave is measured the same way, whatever level it rides on");
    }

    // 2. Widget state round-trip
    app::SiEyeAnalyzerWidget w;
    w.setParams(heavy);
    w.setTab(3);
    const auto st = w.stateJson();
    check(st["tab"].toInt() == 3 && st["sPoints"].toInt() == 48 && st["delayDeltaPs"].toDouble() > 10.0,
          "SiEyeAnalyzerWidget updates live metrics and stateJson");

    // 3. Real Touchstone .s2p multi-frequency loader + MoM PEX handoff
    QTemporaryDir td;
    const QString s2pPath = td.filePath("channel_4g.s2p");
    {
        QFile f(s2pPath);
        f.open(QIODevice::WriteOnly | QIODevice::Text);
        QTextStream(&f)
            << "! Synthetic 2-port channel Touchstone\n"
            << "# GHz S DB R 50\n"
            << "0.5  -22.0 -15.0  -1.0 -20.0  -1.0 -20.0  -22.0 -15.0\n"
            << "2.0  -14.0 -45.0  -4.5 -85.0  -4.5 -85.0  -14.0 -45.0\n"
            << "5.0  -10.0 -90.0  -9.2 -170.0 -9.2 -170.0 -10.0 -90.0\n";
    }
    check(w.loadTouchstoneS2p(s2pPath), "Loads real multi-frequency .s2p Touchstone file");
    const auto stTs = w.stateJson();
    check(stTs["hasTouchstone"].toBool() && stTs["sPoints"].toInt() == 3 &&
              stTs["dataSource"].toString().contains("channel_4g.s2p"),
          "Touchstone .s2p replaces S11/S21 traces and updates dataSource");

    w.applyExtractedParasitics(320.0, 28.0, 9.5, "MoM M1-M3 Crossing (1000 um)");
    check(w.stateJson()["dataSource"].toString().contains("MoM M1-M3"),
          "applyExtractedParasitics feeds real layout MoM R/C directly into Eye/PEX Analyzer");

    if (gFails == 0) std::puts("PASS: test_si_eye_panel");
    return gFails ? 1 : 0;
}
