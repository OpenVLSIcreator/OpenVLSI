// A fast link by its formulas: what a channel's loss, and the resistance, capacitance and crosstalk its wiring adds, do to the bits that go through it. To learn
// from, and instant: a real link's eye comes from its simulated waves (app/si_eye_panel).
#pragma once
#include <complex>
#include <vector>

namespace sim {

struct SiChannelParams {
    double bitRateGbps = 4.0;     // Data rate [Gb/s]
    double swingV = 1.0;          // TX peak-to-peak swing [V]
    double z0Ohm = 50.0;          // Nominal line impedance [Ohm]
    double zLoadOhm = 55.0;       // Load termination [Ohm]
    double lossDbAtNyquist = 3.5; // Pre-layout channel loss [dB]
    double pexExtraCapFf = 180.0; // Post-layout PEX parasitic capacitance [fF]
    double pexExtraResOhm = 18.0; // Post-layout PEX wire/via resistance [Ohm]
    double crosstalkPct = 4.0;    // Coupled-line aggressor crosstalk [%]
    bool enablePostRc = true;     // true: Post-RC PEX, false: Post-C only
};

struct EyeMetrics {
    double uiPs = 250.0;
    double preEyeHeightMv = 0.0;
    double postEyeHeightMv = 0.0;
    double preEyeWidthPs = 0.0;
    double postEyeWidthPs = 0.0;
    double postTiePpPs = 0.0;
    double postClockPs = 0.0;  // when in a bit the receiver's clock has its edge
    double delayDeltaPs = 0.0;
    int preMaskHits = 0;
    int postMaskHits = 0;
    std::vector<double> timePs;
    std::vector<double> preWaveV;
    std::vector<double> postWaveV;
    std::vector<double> nextNoiseMv;
    std::vector<double> tdrOhm;
    std::vector<std::complex<double>> s11Trace;
    std::vector<double> s21DbTrace;
    std::vector<double> freqGhz;
};

EyeMetrics simulateSiChannelAndEye(const SiChannelParams& p);
// Of any wave, samplesPerBit to the bit: how far its eye is open, how much its crossings move about, and how often it enters the mask
void measureEye(const std::vector<double>& w, int samplesPerUi, double uiPs, double swingV,
                double& heightMv, double& widthPs, double& tiePpPs, int& maskHits, double* clockPs = nullptr);

}  // namespace sim
