#include "sim/channel_eye.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numeric>

namespace sim {

namespace {
constexpr double kPi = 3.14159265358979323846;

std::vector<int> generatePrbs7(int numBits) {
    std::vector<int> bits;
    bits.reserve(static_cast<size_t>(numBits));
    uint32_t lfsr = 0x7Fu;
    for (int i = 0; i < numBits; ++i) {
        const int bit = static_cast<int>(lfsr & 1u);
        bits.push_back(bit);
        const uint32_t fb = ((lfsr >> 6) ^ (lfsr >> 5)) & 1u;
        lfsr = ((lfsr << 1) | fb) & 0x7Fu;
        if (lfsr == 0) lfsr = 0x7Fu;
    }
    return bits;
}

std::vector<double> filterRcChannel(const std::vector<double>& vin, double dtPs, double tau1Ps, double tau2Ps) {
    std::vector<double> y1(vin.size(), 0.0), y2(vin.size(), 0.0);
    const double a1 = dtPs / std::max(0.5, tau1Ps + dtPs);
    const double a2 = dtPs / std::max(0.5, tau2Ps + dtPs);
    for (size_t i = 0; i < vin.size(); ++i) {
        const double prev1 = i ? y1[i - 1] : vin[0];
        y1[i] = prev1 + a1 * (vin[i] - prev1);
        const double prev2 = i ? y2[i - 1] : y1[0];
        y2[i] = prev2 + a2 * (y1[i] - prev2);
    }
    return y2;
}

}  // namespace

void measureEye(const std::vector<double>& w, int samplesPerUi, double uiPs, double swingV,
                double& heightMv, double& widthPs, double& tiePpPs, int& maskHits, double* clockPs) {
    const double mid = 0.5 * swingV;
    const size_t from = w.size() > static_cast<size_t>(8 * samplesPerUi) ? static_cast<size_t>(3 * samplesPerUi) : 1;  // (past its start)
    heightMv = widthPs = tiePpPs = 0.0;
    maskHits = 0;
    // The receiver's clock is in the wave's own edges: the mean of where in a bit it crosses the middle, as an angle, for a bit's end is the next one's start
    std::vector<double> edges;
    double x = 0.0, y = 0.0;
    for (size_t i = from; i < w.size(); ++i) {
        const double v0 = w[i - 1] - mid, v1 = w[i] - mid;
        if ((v0 < 0.0) == (v1 < 0.0)) continue;
        edges.push_back((double(i - 1) + v0 / (v0 - v1)) / samplesPerUi);
        x += std::cos(2.0 * kPi * edges.back());
        y += std::sin(2.0 * kPi * edges.back());
    }
    if (edges.empty()) return;
    const double clock = std::atan2(y, x) / (2.0 * kPi);  // of a bit
    double early = 0.5, late = -0.5;
    for (const double e : edges) {
        const double off = e - clock - std::round(e - clock);
        early = std::min(early, off);
        late = std::max(late, off);
    }
    tiePpPs = (late - early) * uiPs;
    widthPs = uiPs - tiePpPs;
    if (clockPs) *clockPs = (clock - std::floor(clock)) * uiPs;

    // It looks half a bit after its edges; the mask is a fifth of a bit about that
    double hiMin = swingV * 2.0, loMax = -swingV;
    for (size_t i = from; i < w.size(); ++i) {
        const double at = double(i) / samplesPerUi - clock - 0.5, off = at - std::round(at);
        if (std::abs(off) <= 0.1 && std::abs(w[i] - mid) <= 0.12 * swingV) ++maskHits;
        if (std::abs(off) * samplesPerUi > 0.5) continue;
        if (w[i] >= mid) hiMin = std::min(hiMin, w[i]);
        else loMax = std::max(loMax, w[i]);
    }
    if (hiMin < swingV * 2.0 && loMax > -swingV) heightMv = (hiMin - loMax) * 1000.0;
}

EyeMetrics simulateSiChannelAndEye(const SiChannelParams& p) {
    EyeMetrics m;
    const double rate = std::clamp(p.bitRateGbps, 0.1, 112.0);
    m.uiPs = 1000.0 / rate;
    constexpr int kBits = 64;
    constexpr int kSpp = 32;
    const double dtPs = m.uiPs / double(kSpp);

    const auto prbs = generatePrbs7(kBits);
    const auto aggr = generatePrbs7(kBits + 7);
    std::vector<double> tx(static_cast<size_t>(kBits * kSpp), 0.0);
    std::vector<double> ag(static_cast<size_t>(kBits * kSpp), 0.0);
    m.timePs.resize(tx.size());
    for (int b = 0; b < kBits; ++b) {
        for (int s = 0; s < kSpp; ++s) {
            const size_t idx = static_cast<size_t>(b * kSpp + s);
            m.timePs[idx] = double(idx) * dtPs;
            tx[idx] = prbs[static_cast<size_t>(b)] ? p.swingV : 0.0;
            ag[idx] = aggr[static_cast<size_t>(b + 3)] ? p.swingV : 0.0;
        }
    }

    // Pre-layout channel time constants derived from Nyquist loss [dB]
    const double lossLin = std::pow(10.0, std::max(0.2, p.lossDbAtNyquist) / 20.0);
    const double fNyqGhz = 0.5 * rate;
    const double f3dbGhz = fNyqGhz / std::sqrt(std::max(0.05, lossLin * lossLin - 1.0));
    const double tauPrePs = 1000.0 / (2.0 * kPi * std::max(0.05, f3dbGhz));
    m.preWaveV = filterRcChannel(tx, dtPs, tauPrePs * 0.75, tauPrePs * 0.35);

    // Post-layout PEX extra RC delay + coupled-line crosstalk
    const double rPex = p.enablePostRc ? (p.z0Ohm + std::max(0.0, p.pexExtraResOhm)) : p.z0Ohm;
    const double tauPexPs = rPex * std::max(0.0, p.pexExtraCapFf) * 1e-3;  // Ohm * fF * 1e-3 = ps
    const double atten = p.enablePostRc ? (p.zLoadOhm / std::max(1.0, p.zLoadOhm + p.pexExtraResOhm * 0.35)) : 1.0;
    auto postRaw = filterRcChannel(tx, dtPs, tauPrePs * 0.75 + tauPexPs * 0.85, tauPrePs * 0.35 + tauPexPs * 0.45);
    auto agFilt = filterRcChannel(ag, dtPs, tauPrePs * 0.6, tauPrePs * 0.3);

    m.postWaveV.resize(postRaw.size());
    m.nextNoiseMv.resize(postRaw.size(), 0.0);
    const double xk = std::clamp(p.crosstalkPct, 0.0, 40.0) * 0.01;
    for (size_t i = 0; i < postRaw.size(); ++i) {
        const double dAg = (i > 0) ? (agFilt[i] - agFilt[i - 1]) / std::max(1e-3, dtPs / m.uiPs) : 0.0;
        const double noiseV = std::clamp(xk * 0.35 * dAg, -0.35 * p.swingV, 0.35 * p.swingV);
        m.nextNoiseMv[i] = noiseV * 1000.0;
        m.postWaveV[i] = postRaw[i] * atten + noiseV;
    }

    double preTie = 0.0;
    measureEye(m.preWaveV, kSpp, m.uiPs, p.swingV, m.preEyeHeightMv, m.preEyeWidthPs, preTie, m.preMaskHits);
    measureEye(m.postWaveV, kSpp, m.uiPs, p.swingV, m.postEyeHeightMv, m.postEyeWidthPs, m.postTiePpPs, m.postMaskHits, &m.postClockPs);
    m.delayDeltaPs = 0.693 * tauPexPs;

    // Synthetic TDR profile: source Z0 -> capacitive PEX via dip -> inductive bump -> zLoad termination
    m.tdrOhm.resize(80, p.z0Ohm);
    const double capDip = std::clamp(p.pexExtraCapFf * 0.045, 0.0, 22.0);
    const double resBump = p.enablePostRc ? std::clamp(p.pexExtraResOhm * 0.35, 0.0, 20.0) : 0.0;
    for (size_t i = 0; i < m.tdrOhm.size(); ++i) {
        double z = p.z0Ohm;
        if (i >= 18 && i <= 32) {
            const double u = (double(i) - 25.0) / 4.5;
            z -= capDip * std::exp(-u * u);
        }
        if (i >= 36 && i <= 50) {
            const double u = (double(i) - 43.0) / 4.5;
            z += resBump * std::exp(-u * u);
        }
        if (i >= 58) {
            const double t = std::clamp((double(i) - 58.0) / 6.0, 0.0, 1.0);
            z = p.z0Ohm + t * (p.zLoadOhm - p.z0Ohm);
        }
        m.tdrOhm[i] = z;
    }

    // Frequency-domain S11 (Smith Chart) and S21 [dB] from 0.1 GHz to 2 * fNyq
    const double fMax = std::max(4.0, 2.0 * fNyqGhz);
    const int nF = 48;
    m.freqGhz.reserve(nF);
    m.s11Trace.reserve(nF);
    m.s21DbTrace.reserve(nF);
    const double cF = p.pexExtraCapFf * 1e-15;
    const double rSer = p.enablePostRc ? p.pexExtraResOhm : 0.0;
    for (int i = 0; i < nF; ++i) {
        const double fGhz = 0.1 + (fMax - 0.1) * double(i) / double(nF - 1);
        const double w = 2.0 * kPi * fGhz * 1e9;
        // Load impedance Z_load in parallel with PEX shunt cap + series PEX R
        const std::complex<double> yLoad = std::complex<double>(1.0 / std::max(1.0, p.zLoadOhm), w * cF);
        const std::complex<double> zIn = std::complex<double>(rSer, 0.0) + (1.0 / yLoad);
        const std::complex<double> gamma = (zIn - p.z0Ohm) / (zIn + p.z0Ohm);
        const double lossDb = -p.lossDbAtNyquist * std::sqrt(fGhz / std::max(0.1, fNyqGhz))
                              - 20.0 * std::log10(std::max(1.0, std::abs(1.0 + std::complex<double>(rSer / p.z0Ohm, w * cF * p.z0Ohm * 0.5))));
        m.freqGhz.push_back(fGhz);
        m.s11Trace.push_back(gamma);
        m.s21DbTrace.push_back(lossDb);
    }
    return m;
}

}  // namespace sim
