#include "app/si_eye_panel.h"

#include <QCheckBox>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QTabWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace app {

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

void measureEye(const std::vector<double>& w, int samplesPerUi, double uiPs, double swingV,
                double& heightMv, double& widthPs, double& tiePpPs, int& maskHits) {
    const int nUi = static_cast<int>(w.size()) / samplesPerUi;
    const double mid = 0.5 * swingV;
    double hiMin = swingV * 2.0;
    double loMax = -swingV;
    double minCross = uiPs, maxCross = 0.0;
    int hits = 0;
    const int c0 = samplesPerUi * 4 / 10;
    const int c1 = samplesPerUi * 6 / 10;
    const double maskLo = mid - 0.12 * swingV;
    const double maskHi = mid + 0.12 * swingV;

    for (int u = 3; u < nUi - 1; ++u) {
        const int base = u * samplesPerUi;
        // Center sample aperture for Eye Height & Hex Mask
        for (int s = c0; s <= c1; ++s) {
            const double v = w[static_cast<size_t>(base + s)];
            if (v >= maskLo && v <= maskHi) ++hits;
        }
        const double vc = w[static_cast<size_t>(base + samplesPerUi / 2)];
        if (vc >= mid) hiMin = std::min(hiMin, vc);
        else           loMax = std::max(loMax, vc);

        // Zero-crossing timing for TIE jitter
        for (int s = 1; s < samplesPerUi; ++s) {
            const double v0 = w[static_cast<size_t>(base + s - 1)] - mid;
            const double v1 = w[static_cast<size_t>(base + s)] - mid;
            if ((v0 < 0.0 && v1 >= 0.0) || (v0 > 0.0 && v1 <= 0.0)) {
                const double frac = std::abs(v0) / std::max(1e-9, std::abs(v1 - v0));
                const double tCross = (double(s - 1) + frac) / double(samplesPerUi) * uiPs;
                // Fold crossings around 0/UI edge
                const double folded = (tCross > uiPs * 0.5) ? (tCross - uiPs) : tCross;
                minCross = std::min(minCross, folded);
                maxCross = std::max(maxCross, folded);
            }
        }
    }
    heightMv = std::max(0.0, (hiMin - loMax) * 1000.0);
    tiePpPs = (maxCross > minCross) ? std::min(uiPs, maxCross - minCross) : 0.0;
    widthPs = std::max(0.0, uiPs - tiePpPs);
    maskHits = hits;
}

class EyeCanvas : public QWidget {
public:
    EyeCanvas(const EyeMetrics& m, const bool& overlay, QWidget* parent = nullptr)
        : QWidget(parent), m_(m), overlay_(overlay) {
        setMinimumSize(460, 290);
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF r = rect().adjusted(6, 6, -6, -6);
        p.fillRect(r, QColor("#0e131d"));
        p.setPen(QColor("#2c374e"));
        p.drawRoundedRect(r, 8, 8);

        const QRectF plot = r.adjusted(46, 28, -16, -28);
        p.fillRect(plot, QColor("#141b28"));
        p.setPen(QColor("#28344a"));
        p.drawRect(plot);

        constexpr int kSpp = 32;
        const int win = 2 * kSpp;  // 2 UI eye display
        const int total = static_cast<int>(m_.postWaveV.size());
        if (total < win * 3) return;

        auto drawEye = [&](const std::vector<double>& w, const QColor& col) {
            p.setPen(QPen(col, 1.1));
            for (int start = 3 * kSpp; start + win < total; start += kSpp) {
                QPainterPath path;
                for (int i = 0; i <= win; ++i) {
                    const double x = plot.left() + (double(i) / double(win)) * plot.width();
                    const double v = std::clamp(w[static_cast<size_t>(start + i)], -0.15, 1.15);
                    const double y = plot.bottom() - ((v + 0.15) / 1.30) * plot.height();
                    if (i == 0) path.moveTo(x, y); else path.lineTo(x, y);
                }
                p.drawPath(path);
            }
        };

        if (overlay_) drawEye(m_.preWaveV, QColor(64, 224, 255, 85));
        drawEye(m_.postWaveV, QColor(255, 159, 90, 120));

        // Draw center hexagonal eye mask at 0.5 UI and 1.5 UI
        for (double cxFrac : {0.25, 0.75}) {
            const double cx = plot.left() + cxFrac * plot.width();
            const double cy = plot.bottom() - ((0.5 + 0.15) / 1.30) * plot.height();
            const double rx = plot.width() * 0.08;
            const double ry = plot.height() * 0.095;
            QPolygonF hex;
            hex << QPointF(cx - rx, cy) << QPointF(cx - rx * 0.55, cy - ry)
                << QPointF(cx + rx * 0.55, cy - ry) << QPointF(cx + rx, cy)
                << QPointF(cx + rx * 0.55, cy + ry) << QPointF(cx - rx * 0.55, cy + ry);
            p.setBrush(QColor(255, 80, 90, 48));
            p.setPen(QPen(QColor("#ff5263"), 1.5));
            p.drawPolygon(hex);
        }

        p.setPen(QColor("#dce6f7"));
        p.drawText(QRectF(r.left() + 12, r.top() + 6, r.width() - 24, 20),
                   QString("PRBS7 Eye Diagram (2 UI)  |  Cyan: Pre-Layout (%1 mV)   Orange: Post-PEX (%2 mV, Hits=%3)")
                       .arg(m_.preEyeHeightMv, 0, 'f', 0).arg(m_.postEyeHeightMv, 0, 'f', 0).arg(m_.postMaskHits));
    }

private:
    const EyeMetrics& m_;
    const bool& overlay_;
};

class PrePostCanvas : public QWidget {
public:
    explicit PrePostCanvas(const EyeMetrics& m, QWidget* parent = nullptr) : QWidget(parent), m_(m) {
        setMinimumSize(460, 290);
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF r = rect().adjusted(6, 6, -6, -6);
        p.fillRect(r, QColor("#0e131d"));
        p.setPen(QColor("#2c374e"));
        p.drawRoundedRect(r, 8, 8);
        const QRectF plot = r.adjusted(46, 28, -16, -28);
        p.fillRect(plot, QColor("#141b28"));
        const int n = std::min<int>(static_cast<int>(m_.preWaveV.size()), 32 * 14);
        if (n < 8) return;

        auto drawTrace = [&](const std::vector<double>& w, const QColor& col, Qt::PenStyle st) {
            QPainterPath path;
            for (int i = 0; i < n; ++i) {
                const double x = plot.left() + (double(i) / double(n - 1)) * plot.width();
                const double v = std::clamp(w[static_cast<size_t>(i)], -0.15, 1.15);
                const double y = plot.bottom() - ((v + 0.15) / 1.30) * plot.height();
                if (i == 0) path.moveTo(x, y); else path.lineTo(x, y);
            }
            p.setPen(QPen(col, 1.8, st));
            p.drawPath(path);
        };
        drawTrace(m_.preWaveV, QColor("#40e0ff"), Qt::DashLine);
        drawTrace(m_.postWaveV, QColor("#ff9f5a"), Qt::SolidLine);
        p.setPen(QColor("#dce6f7"));
        p.drawText(QRectF(r.left() + 12, r.top() + 6, r.width() - 24, 20),
                   QString("Pre-Layout (Dashed Cyan) vs Post-Layout PEX (Solid Orange)  |  Delay Delta = +%1 ps")
                       .arg(m_.delayDeltaPs, 0, 'f', 1));
    }

private:
    const EyeMetrics& m_;
};

class TdrXtalkCanvas : public QWidget {
public:
    explicit TdrXtalkCanvas(const EyeMetrics& m, QWidget* parent = nullptr) : QWidget(parent), m_(m) {
        setMinimumSize(460, 290);
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF r = rect().adjusted(6, 6, -6, -6);
        p.fillRect(r, QColor("#0e131d"));
        p.setPen(QColor("#2c374e"));
        p.drawRoundedRect(r, 8, 8);

        const QRectF topBox(r.left() + 44, r.top() + 28, r.width() - 60, r.height() * 0.44 - 20);
        const QRectF botBox(r.left() + 44, topBox.bottom() + 34, r.width() - 60, r.height() * 0.44 - 20);
        p.fillRect(topBox, QColor("#141b28"));
        p.fillRect(botBox, QColor("#141b28"));

        // TDR Impedance Z(t) [20 .. 90 Ohm]
        if (!m_.tdrOhm.empty()) {
            QPainterPath path;
            for (size_t i = 0; i < m_.tdrOhm.size(); ++i) {
                const double x = topBox.left() + (double(i) / double(m_.tdrOhm.size() - 1)) * topBox.width();
                const double z = std::clamp(m_.tdrOhm[i], 20.0, 90.0);
                const double y = topBox.bottom() - ((z - 20.0) / 70.0) * topBox.height();
                if (i == 0) path.moveTo(x, y); else path.lineTo(x, y);
            }
            p.setPen(QPen(QColor("#52d1ff"), 2.0));
            p.drawPath(path);
        }
        // NEXT/FEXT crosstalk noise [mV]
        if (!m_.nextNoiseMv.empty()) {
            const int n = std::min<int>(static_cast<int>(m_.nextNoiseMv.size()), 32 * 14);
            QPainterPath path;
            for (int i = 0; i < n; ++i) {
                const double x = botBox.left() + (double(i) / double(std::max(1, n - 1))) * botBox.width();
                const double mv = std::clamp(m_.nextNoiseMv[static_cast<size_t>(i)], -150.0, 150.0);
                const double y = botBox.center().y() - (mv / 150.0) * (botBox.height() * 0.45);
                if (i == 0) path.moveTo(x, y); else path.lineTo(x, y);
            }
            p.setPen(QPen(QColor("#f5c26b"), 1.6));
            p.drawPath(path);
        }
        p.setPen(QColor("#dce6f7"));
        p.drawText(QRectF(topBox.left(), r.top() + 6, topBox.width(), 20), "TDR Impedance Profile Z(t) [20 - 90 Ohm] (Source -> Via/Cap Dip -> Load)");
        p.drawText(QRectF(botBox.left(), topBox.bottom() + 12, botBox.width(), 20), "Coupled-Line Crosstalk Victim Noise [+/- 150 mV]");
    }

private:
    const EyeMetrics& m_;
};

class SmithChartCanvas : public QWidget {
public:
    explicit SmithChartCanvas(const EyeMetrics& m, QWidget* parent = nullptr) : QWidget(parent), m_(m) {
        setMinimumSize(460, 290);
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF r = rect().adjusted(6, 6, -6, -6);
        p.fillRect(r, QColor("#0e131d"));
        p.setPen(QColor("#2c374e"));
        p.drawRoundedRect(r, 8, 8);

        const QPointF c(r.left() + r.width() * 0.30, r.center().y() + 8);
        const double R = std::min(r.width() * 0.24, r.height() * 0.40);

        // Unit circle & constant resistance circles (r = 0, 0.5, 1, 2)
        p.setPen(QColor("#364766"));
        p.drawEllipse(c, R, R);
        p.drawLine(QPointF(c.x() - R, c.y()), QPointF(c.x() + R, c.y()));
        for (double rn : {0.5, 1.0, 2.0}) {
            const double cr = R / (1.0 + rn);
            const double cx = c.x() + R * (rn / (1.0 + rn));
            p.drawEllipse(QPointF(cx, c.y()), cr, cr);
        }

        // Plot S11 trajectory on Smith chart
        if (!m_.s11Trace.empty()) {
            QPainterPath sp;
            for (size_t i = 0; i < m_.s11Trace.size(); ++i) {
                const auto g = m_.s11Trace[i];
                const QPointF pt(c.x() + g.real() * R, c.y() - g.imag() * R);
                if (i == 0) sp.moveTo(pt); else sp.lineTo(pt);
            }
            p.setPen(QPen(QColor("#40e0ff"), 2.2));
            p.drawPath(sp);
        }

        // Right side: S21 insertion loss [dB] vs frequency
        const QRectF sb(r.left() + r.width() * 0.56, r.top() + 34, r.width() * 0.40, r.height() - 56);
        p.fillRect(sb, QColor("#141b28"));
        p.setPen(QColor("#2c374e"));
        p.drawRect(sb);
        if (!m_.s21DbTrace.empty()) {
            QPainterPath s21;
            for (size_t i = 0; i < m_.s21DbTrace.size(); ++i) {
                const double x = sb.left() + (double(i) / double(m_.s21DbTrace.size() - 1)) * sb.width();
                const double db = std::clamp(m_.s21DbTrace[i], -30.0, 0.0);
                const double y = sb.top() + (-db / 30.0) * sb.height();
                if (i == 0) s21.moveTo(x, y); else s21.lineTo(x, y);
            }
            p.setPen(QPen(QColor("#ff9f5a"), 2.0));
            p.drawPath(s21);
        }
        p.setPen(QColor("#dce6f7"));
        p.drawText(QRectF(r.left() + 12, r.top() + 8, r.width() * 0.5, 20), "Smith Chart (S11 Reflection Trajectory)");
        p.drawText(QRectF(sb.left(), r.top() + 8, sb.width(), 20), "Insertion Loss S21 (dB, 0 to -30 dB)");
    }

private:
    const EyeMetrics& m_;
};

}  // namespace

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
    measureEye(m.postWaveV, kSpp, m.uiPs, p.swingV, m.postEyeHeightMv, m.postEyeWidthPs, m.postTiePpPs, m.postMaskHits);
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

SiEyeAnalyzerWidget::SiEyeAnalyzerWidget(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("Signal Integrity Eye Diagram, TDR, PEX, and Smith Chart Analyzer"));
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(10, 10, 10, 10);
    root->setSpacing(8);

    auto* g = new QGridLayout;
    rateSpin_   = new QDoubleSpinBox(this); rateSpin_->setRange(0.2, 64.0); rateSpin_->setValue(p_.bitRateGbps); rateSpin_->setSuffix(" Gb/s");
    lossSpin_   = new QDoubleSpinBox(this); lossSpin_->setRange(0.2, 24.0); lossSpin_->setValue(p_.lossDbAtNyquist); lossSpin_->setSuffix(" dB");
    pexCapSpin_ = new QDoubleSpinBox(this); pexCapSpin_->setRange(0.0, 2000.0); pexCapSpin_->setSingleStep(25.0); pexCapSpin_->setValue(p_.pexExtraCapFf); pexCapSpin_->setSuffix(" fF");
    pexResSpin_ = new QDoubleSpinBox(this); pexResSpin_->setRange(0.0, 200.0); pexResSpin_->setSingleStep(5.0); pexResSpin_->setValue(p_.pexExtraResOhm); pexResSpin_->setSuffix(" Ohm");
    xtalkSpin_  = new QDoubleSpinBox(this); xtalkSpin_->setRange(0.0, 35.0); xtalkSpin_->setValue(p_.crosstalkPct); xtalkSpin_->setSuffix(" %");
    zLoadSpin_  = new QDoubleSpinBox(this); zLoadSpin_->setRange(15.0, 200.0); zLoadSpin_->setValue(p_.zLoadOhm); zLoadSpin_->setSuffix(" Ohm");
    postRcCheck_ = new QCheckBox("Post-RC PEX (unchecked: C-only)", this); postRcCheck_->setChecked(p_.enablePostRc);
    overlayCheck_ = new QCheckBox("Same-Axis Pre/Post Overlay", this); overlayCheck_->setChecked(overlayPrePost_);

    g->addWidget(new QLabel("Rate:"), 0, 0);    g->addWidget(rateSpin_, 0, 1);
    g->addWidget(new QLabel("Loss:"), 0, 2);    g->addWidget(lossSpin_, 0, 3);
    g->addWidget(new QLabel("PEX C:"), 0, 4);   g->addWidget(pexCapSpin_, 0, 5);
    g->addWidget(new QLabel("PEX R:"), 1, 0);   g->addWidget(pexResSpin_, 1, 1);
    g->addWidget(new QLabel("Xtalk:"), 1, 2);   g->addWidget(xtalkSpin_, 1, 3);
    g->addWidget(new QLabel("Z_load:"), 1, 4);  g->addWidget(zLoadSpin_, 1, 5);
    g->addWidget(postRcCheck_, 2, 0, 1, 3);
    g->addWidget(overlayCheck_, 2, 3, 1, 3);
    root->addLayout(g);

    summaryLabel_ = new QLabel(this);
    summaryLabel_->setWordWrap(true);
    root->addWidget(summaryLabel_);

    tabs_ = new QTabWidget(this);
    eyeCanvas_   = new EyeCanvas(m_, overlayPrePost_, tabs_);
    pexCanvas_   = new PrePostCanvas(m_, tabs_);
    tdrCanvas_   = new TdrXtalkCanvas(m_, tabs_);
    smithCanvas_ = new SmithChartCanvas(m_, tabs_);
    tabs_->addTab(eyeCanvas_, "Eye Diagram (Pre vs Post-PEX)");
    tabs_->addTab(pexCanvas_, "Pre- vs Post-Layout Transient");
    tabs_->addTab(tdrCanvas_, "TDR Impedance && Crosstalk");
    tabs_->addTab(smithCanvas_, "Smith Chart && S21");
    root->addWidget(tabs_, 1);

    auto trig = [this]() { recompute(); };
    for (QDoubleSpinBox* s : {rateSpin_, lossSpin_, pexCapSpin_, pexResSpin_, xtalkSpin_, zLoadSpin_})
        connect(s, &QDoubleSpinBox::valueChanged, this, trig);
    connect(postRcCheck_, &QCheckBox::toggled, this, trig);
    connect(overlayCheck_, &QCheckBox::toggled, this, [this](bool on) {
        overlayPrePost_ = on;
        eyeCanvas_->update();
        emit stateChanged();
    });
    connect(tabs_, &QTabWidget::currentChanged, this, [this](int) { emit stateChanged(); });

    recompute();
}

void SiEyeAnalyzerWidget::setParams(const SiChannelParams& p) {
    p_ = p;
    {
        QSignalBlocker b1(rateSpin_), b2(lossSpin_), b3(pexCapSpin_), b4(pexResSpin_), b5(xtalkSpin_), b6(zLoadSpin_), b7(postRcCheck_);
        rateSpin_->setValue(p.bitRateGbps);
        lossSpin_->setValue(p.lossDbAtNyquist);
        pexCapSpin_->setValue(p.pexExtraCapFf);
        pexResSpin_->setValue(p.pexExtraResOhm);
        xtalkSpin_->setValue(p.crosstalkPct);
        zLoadSpin_->setValue(p.zLoadOhm);
        postRcCheck_->setChecked(p.enablePostRc);
    }
    recompute();
}

void SiEyeAnalyzerWidget::setTab(int tabIndex) {
    tabs_->setCurrentIndex(std::clamp(tabIndex, 0, tabs_->count() - 1));
}

void SiEyeAnalyzerWidget::recompute() {
    p_.bitRateGbps = rateSpin_->value();
    p_.lossDbAtNyquist = lossSpin_->value();
    p_.pexExtraCapFf = pexCapSpin_->value();
    p_.pexExtraResOhm = pexResSpin_->value();
    p_.crosstalkPct = xtalkSpin_->value();
    p_.zLoadOhm = zLoadSpin_->value();
    p_.enablePostRc = postRcCheck_->isChecked();

    m_ = simulateSiChannelAndEye(p_);
    summaryLabel_->setText(
        QString("<b>UI:</b> %1 ps  |  <b>Pre Eye:</b> %2 mV / %3 ps  |  <b>Post-%4 Eye:</b> %5 mV / %6 ps  |  "
                "<b>TIE p-p:</b> %7 ps  |  <b>Delay Delta:</b> +%8 ps  |  <b>Mask Hits:</b> %9")
            .arg(m_.uiPs, 0, 'f', 1)
            .arg(m_.preEyeHeightMv, 0, 'f', 0).arg(m_.preEyeWidthPs, 0, 'f', 1)
            .arg(p_.enablePostRc ? "RC" : "C")
            .arg(m_.postEyeHeightMv, 0, 'f', 0).arg(m_.postEyeWidthPs, 0, 'f', 1)
            .arg(m_.postTiePpPs, 0, 'f', 1).arg(m_.delayDeltaPs, 0, 'f', 1).arg(m_.postMaskHits));
    eyeCanvas_->update();
    pexCanvas_->update();
    tdrCanvas_->update();
    smithCanvas_->update();
    emit stateChanged();
}

QJsonObject SiEyeAnalyzerWidget::stateJson() const {
    return QJsonObject{
        {"tab", tabs_ ? tabs_->currentIndex() : 0},
        {"bitRateGbps", p_.bitRateGbps},
        {"uiPs", m_.uiPs},
        {"preEyeHeightMv", m_.preEyeHeightMv},
        {"postEyeHeightMv", m_.postEyeHeightMv},
        {"preEyeWidthPs", m_.preEyeWidthPs},
        {"postEyeWidthPs", m_.postEyeWidthPs},
        {"postTiePpPs", m_.postTiePpPs},
        {"delayDeltaPs", m_.delayDeltaPs},
        {"postMaskHits", m_.postMaskHits},
        {"enablePostRc", p_.enablePostRc},
        {"sPoints", static_cast<int>(m_.s11Trace.size())}
    };
}

}  // namespace app
