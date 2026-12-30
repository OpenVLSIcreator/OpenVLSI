#include "app/si_eye_panel.h"
#include "sim/run.h"

#include <QCheckBox>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QRegularExpression>
#include <QTabWidget>
#include <QTextStream>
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

        const QRectF plot = r.adjusted(54, 28, -16, -28);
        p.fillRect(plot, QColor("#141b28"));
        p.setPen(QColor("#28344a"));
        p.drawRect(plot);

        int spp = 32;
        if (m_.timePs.size() >= 2 && m_.uiPs > 0.0) {
            const double dt = m_.timePs[1] - m_.timePs[0];
            if (dt > 1e-6) spp = std::clamp(int(std::round(m_.uiPs / dt)), 8, 256);
        }
        const int win = 2 * spp;  // 2 UI eye display
        const int total = static_cast<int>(m_.postWaveV.size());
        if (total < win) return;
        const int firstStart = (total >= 5 * spp) ? (2 * spp) : 0;

        // Auto-scale Y range tightly around actual waveform so both 0..1V digital and 0.7..0.9V analog swings are legible
        double yMin = 1e30, yMax = -1e30;
        for (double v : m_.preWaveV) { yMin = std::min(yMin, v); yMax = std::max(yMax, v); }
        for (double v : m_.postWaveV) { yMin = std::min(yMin, v); yMax = std::max(yMax, v); }
        if (yMax - yMin < 1e-4) { yMin = -0.15; yMax = 1.15; }
        else {
            const double pad = (yMax - yMin) * 0.14;
            yMin -= pad;
            yMax += pad;
        }
        const double yMid = 0.5 * (yMin + yMax);

        // Subtle grid + numeric Y/X axes
        p.setPen(QPen(QColor(48, 62, 86, 110), 1.0, Qt::DotLine));
        for (int g = 1; g < 4; ++g) {
            const double gx = plot.left() + plot.width() * g / 4.0;
            const double gy = plot.top() + plot.height() * g / 4.0;
            p.drawLine(QPointF(gx, plot.top()), QPointF(gx, plot.bottom()));
            p.drawLine(QPointF(plot.left(), gy), QPointF(plot.right(), gy));
        }
        p.setPen(QColor("#9aa8bf"));
        p.drawText(QRectF(r.left() + 4, plot.top() - 4, 46, 16), Qt::AlignRight, QString("%1V").arg(yMax, 0, 'f', 2));
        p.drawText(QRectF(r.left() + 4, plot.center().y() - 8, 46, 16), Qt::AlignRight, QString("%1V").arg(yMid, 0, 'f', 2));
        p.drawText(QRectF(r.left() + 4, plot.bottom() - 12, 46, 16), Qt::AlignRight, QString("%1V").arg(yMin, 0, 'f', 2));
        p.drawText(QRectF(plot.left(), plot.bottom() + 4, 56, 16), Qt::AlignLeft, "0.0 UI");
        p.drawText(QRectF(plot.center().x() - 40, plot.bottom() + 4, 80, 16), Qt::AlignCenter, QString("1.0 UI (%1 ps)").arg(m_.uiPs, 0, 'f', 0));
        p.drawText(QRectF(plot.right() - 56, plot.bottom() + 4, 56, 16), Qt::AlignRight, "2.0 UI");

        p.setBrush(Qt::NoBrush);
        auto drawEye = [&](const std::vector<double>& w, const QColor& col) {
            p.setPen(QPen(col, 1.3));
            for (int start = firstStart; start + win <= total; start += spp) {
                QPainterPath path;
                for (int i = 0; i <= win; ++i) {
                    const double x = plot.left() + (double(i) / double(win)) * plot.width();
                    const double v = std::clamp(w[static_cast<size_t>(start + i)], yMin, yMax);
                    const double y = plot.bottom() - ((v - yMin) / std::max(1e-9, yMax - yMin)) * plot.height();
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
            const double cy = plot.bottom() - ((yMid - yMin) / std::max(1e-9, yMax - yMin)) * plot.height();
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
        const QRectF plot = r.adjusted(54, 28, -16, -28);
        p.fillRect(plot, QColor("#141b28"));
        p.setPen(QColor("#28344a"));
        p.drawRect(plot);
        const int n = std::min<int>(static_cast<int>(m_.preWaveV.size()), static_cast<int>(m_.postWaveV.size()));
        if (n < 2) return;

        double yMin = 1e30, yMax = -1e30;
        for (int i = 0; i < n; ++i) {
            yMin = std::min({yMin, m_.preWaveV[static_cast<size_t>(i)], m_.postWaveV[static_cast<size_t>(i)]});
            yMax = std::max({yMax, m_.preWaveV[static_cast<size_t>(i)], m_.postWaveV[static_cast<size_t>(i)]});
        }
        if (yMax - yMin < 1e-4) { yMin -= 0.1; yMax += 0.1; }
        else { const double pad = (yMax - yMin) * 0.12; yMin -= pad; yMax += pad; }

        p.setPen(QPen(QColor(48, 62, 86, 110), 1.0, Qt::DotLine));
        for (int g = 1; g < 4; ++g) {
            const double gx = plot.left() + plot.width() * g / 4.0;
            const double gy = plot.top() + plot.height() * g / 4.0;
            p.drawLine(QPointF(gx, plot.top()), QPointF(gx, plot.bottom()));
            p.drawLine(QPointF(plot.left(), gy), QPointF(plot.right(), gy));
        }
        p.setPen(QColor("#9aa8bf"));
        p.drawText(QRectF(r.left() + 4, plot.top() - 4, 46, 16), Qt::AlignRight, QString("%1V").arg(yMax, 0, 'f', 2));
        p.drawText(QRectF(r.left() + 4, plot.center().y() - 8, 46, 16), Qt::AlignRight, QString("%1V").arg(0.5 * (yMin + yMax), 0, 'f', 2));
        p.drawText(QRectF(r.left() + 4, plot.bottom() - 12, 46, 16), Qt::AlignRight, QString("%1V").arg(yMin, 0, 'f', 2));
        const double t0 = m_.timePs.empty() ? 0.0 : m_.timePs.front();
        const double t1 = (static_cast<size_t>(n - 1) < m_.timePs.size()) ? m_.timePs[static_cast<size_t>(n - 1)] : (t0 + double(n));
        auto fmtT = [](double ps) {
            return (std::abs(ps) >= 1000.0) ? QString("%1 ns").arg(ps * 1e-3, 0, 'f', 2)
                                            : QString("%1 ps").arg(ps, 0, 'f', 0);
        };
        p.drawText(QRectF(plot.left(), plot.bottom() + 4, 72, 16), Qt::AlignLeft, fmtT(t0));
        p.drawText(QRectF(plot.center().x() - 40, plot.bottom() + 4, 80, 16), Qt::AlignCenter, fmtT(0.5 * (t0 + t1)));
        p.drawText(QRectF(plot.right() - 72, plot.bottom() + 4, 72, 16), Qt::AlignRight, fmtT(t1));

        p.setBrush(Qt::NoBrush);
        auto drawTrace = [&](const std::vector<double>& w, const QColor& col, Qt::PenStyle st) {
            QPainterPath path;
            for (int i = 0; i < n; ++i) {
                const double x = plot.left() + (double(i) / double(n - 1)) * plot.width();
                const double v = std::clamp(w[static_cast<size_t>(i)], yMin, yMax);
                const double y = plot.bottom() - ((v - yMin) / std::max(1e-9, yMax - yMin)) * plot.height();
                if (i == 0) path.moveTo(x, y); else path.lineTo(x, y);
            }
            p.setPen(QPen(col, 1.8, st));
            p.drawPath(path);
        };
        drawTrace(m_.preWaveV, QColor("#40e0ff"), Qt::DashLine);
        drawTrace(m_.postWaveV, QColor("#ff9f5a"), Qt::SolidLine);
        p.setPen(QColor("#dce6f7"));
        const QString sign = (m_.delayDeltaPs >= 0.0) ? QStringLiteral("+") : QString();
        p.drawText(QRectF(r.left() + 12, r.top() + 6, r.width() - 24, 20),
                   QString("Pre-Layout (Dashed Cyan) vs Post-Layout PEX (Solid Orange)  |  Delay Delta = %1%2 ps")
                       .arg(sign).arg(m_.delayDeltaPs, 0, 'f', 1));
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
        // S21 axis ticks (0, -15, -30 dB and freq GHz)
        p.setPen(QPen(QColor(48, 62, 86, 110), 1.0, Qt::DotLine));
        p.drawLine(QPointF(sb.left(), sb.center().y()), QPointF(sb.right(), sb.center().y()));
        p.setPen(QColor("#9aa8bf"));
        p.drawText(QRectF(sb.left() - 36, sb.top() - 4, 32, 14), Qt::AlignRight, "0 dB");
        p.drawText(QRectF(sb.left() - 36, sb.center().y() - 7, 32, 14), Qt::AlignRight, "-15");
        p.drawText(QRectF(sb.left() - 36, sb.bottom() - 10, 32, 14), Qt::AlignRight, "-30");
        const double f0 = m_.freqGhz.empty() ? 0.0 : m_.freqGhz.front();
        const double f1 = m_.freqGhz.empty() ? 20.0 : m_.freqGhz.back();
        p.drawText(QRectF(sb.left(), sb.bottom() + 2, 56, 14), Qt::AlignLeft, QString("%1 GHz").arg(f0, 0, 'f', 1));
        p.drawText(QRectF(sb.right() - 60, sb.bottom() + 2, 60, 14), Qt::AlignRight, QString("%1 GHz").arg(f1, 0, 'f', 1));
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

bool parseTouchstoneS2pFull(const QString& path,
                            std::vector<double>& freqGhz,
                            std::vector<std::complex<double>>& s11,
                            std::vector<double>& s21Db,
                            double& refOhm,
                            QString* errorOut) {
    freqGhz.clear();
    s11.clear();
    s21Db.clear();
    refOhm = 50.0;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) {
        if (errorOut) *errorOut = QStringLiteral("Cannot open Touchstone file: %1").arg(path);
        return false;
    }
    double freqScaleToGhz = 1.0;
    QString fmt = QStringLiteral("MA");
    bool sawOption = false;
    std::vector<double> vals;
    QTextStream ts(&f);
    while (!ts.atEnd()) {
        QString line = ts.readLine();
        const int bang = line.indexOf(QLatin1Char('!'));
        if (bang >= 0) line = line.left(bang);
        line = line.trimmed();
        if (line.isEmpty() || line.startsWith(QLatin1Char('['))) continue;
        if (line.startsWith(QLatin1Char('#'))) {
            const QStringList tok = line.mid(1).trimmed().split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
            for (int i = 0; i < tok.size(); ++i) {
                const QString u = tok[i].toUpper();
                if (u == QLatin1String("HZ")) freqScaleToGhz = 1e-9;
                else if (u == QLatin1String("KHZ")) freqScaleToGhz = 1e-6;
                else if (u == QLatin1String("MHZ")) freqScaleToGhz = 1e-3;
                else if (u == QLatin1String("GHZ")) freqScaleToGhz = 1.0;
                else if (u == QLatin1String("DB") || u == QLatin1String("MA") || u == QLatin1String("RI")) fmt = u;
                else if (u == QLatin1String("R") && i + 1 < tok.size()) refOhm = tok[++i].toDouble();
            }
            sawOption = true;
            continue;
        }
        const QStringList nums = line.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
        for (const QString& n : nums) {
            bool ok = false;
            const double v = n.toDouble(&ok);
            if (ok) vals.push_back(v);
        }
    }
    if (!sawOption || vals.size() < 9) {
        if (errorOut) *errorOut = QStringLiteral("Invalid or empty .s2p Touchstone file");
        return false;
    }
    const auto toComplex = [&](double a, double b) -> std::complex<double> {
        if (fmt == QLatin1String("RI")) return {a, b};
        if (fmt == QLatin1String("DB")) {
            const double mag = std::pow(10.0, a / 20.0);
            const double rad = b * kPi / 180.0;
            return {mag * std::cos(rad), mag * std::sin(rad)};
        }
        const double rad = b * kPi / 180.0;
        return {a * std::cos(rad), a * std::sin(rad)};
    };
    const size_t nRows = vals.size() / 9;
    freqGhz.reserve(nRows);
    s11.reserve(nRows);
    s21Db.reserve(nRows);
    for (size_t r = 0; r < nRows; ++r) {
        const size_t base = r * 9;
        const double fG = vals[base] * freqScaleToGhz;
        const std::complex<double> c11 = toComplex(vals[base + 1], vals[base + 2]);
        const std::complex<double> c21 = toComplex(vals[base + 3], vals[base + 4]);
        const double db21 = 20.0 * std::log10(std::max(1e-9, std::abs(c21)));
        freqGhz.push_back(fG);
        s11.push_back(c11);
        s21Db.push_back(db21);
    }
    return !freqGhz.empty();
}

bool computeEyeFromSpiceRaw(const QString& preRawPath,
                            const QString& postRawPath,
                            const QString& signalName,
                            double bitRateGbps,
                            EyeMetrics& outMetrics,
                            QString* matchedSignal,
                            QString* errorOut) {
    auto extractTran = [&](const QString& path, std::vector<double>& tPs, std::vector<double>& vOut, QString& sigUsed) -> bool {
        try {
            const auto plots = sim::readRaw(path.toStdString());
            const sim::Plot* tran = nullptr;
            for (const auto& pl : plots) {
                if (pl.name.find("Transient") != std::string::npos || pl.name.find("tran") != std::string::npos) {
                    tran = &pl;
                    break;
                }
            }
            if (!tran && !plots.empty()) tran = &plots.front();
            if (!tran || tran->vectors.size() < 2 || tran->data.size() < 2) {
                if (errorOut) *errorOut = QStringLiteral("No transient plot in %1").arg(path);
                return false;
            }
            size_t sigIdx = 1;
            if (!signalName.isEmpty()) {
                const QString want = signalName.toLower();
                for (size_t i = 1; i < tran->vectors.size(); ++i) {
                    const QString vn = QString::fromStdString(tran->vectors[i]).toLower();
                    if (vn == want || vn == QStringLiteral("v(%1)").arg(want) || vn.contains(want)) {
                        sigIdx = i;
                        break;
                    }
                }
            }
            sigUsed = QString::fromStdString(tran->vectors[sigIdx]);
            const size_t n = std::min(tran->data[0].size(), tran->data[sigIdx].size());
            tPs.resize(n);
            vOut.resize(n);
            for (size_t i = 0; i < n; ++i) {
                tPs[i] = tran->data[0][i].real() * 1e12;
                vOut[i] = tran->data[sigIdx][i].real();
            }
            return n >= 8;
        } catch (const std::exception& e) {
            if (errorOut) *errorOut = QString::fromUtf8(e.what());
            return false;
        }
    };

    std::vector<double> tPre, vPre, tPost, vPost;
    QString sigA, sigB;
    if (!extractTran(preRawPath, tPre, vPre, sigA)) return false;
    if (!postRawPath.isEmpty()) {
        if (!extractTran(postRawPath, tPost, vPost, sigB)) return false;
    } else {
        tPost = tPre;
        vPost = vPre;
        sigB = sigA;
    }
    if (matchedSignal) *matchedSignal = sigA;

    const double uiPs = 1000.0 / std::max(0.05, bitRateGbps);
    const double tEnd = std::min(tPre.back(), tPost.back());
    const double tStart = std::max(tPre.front(), tPost.front());
    const double span = std::max(1.0, tEnd - tStart);
    const int nPts = std::clamp(int(std::round(span / (uiPs / 32.0))), 64, 4096);

    auto interp = [](const std::vector<double>& ts, const std::vector<double>& vs, double t) -> double {
        if (t <= ts.front()) return vs.front();
        if (t >= ts.back()) return vs.back();
        const auto it = std::lower_bound(ts.begin(), ts.end(), t);
        const size_t hi = static_cast<size_t>(it - ts.begin());
        const size_t lo = hi > 0 ? hi - 1 : 0;
        const double denom = std::max(1e-12, ts[hi] - ts[lo]);
        const double a = (t - ts[lo]) / denom;
        return vs[lo] + a * (vs[hi] - vs[lo]);
    };

    outMetrics.uiPs = uiPs;
    outMetrics.timePs.resize(static_cast<size_t>(nPts));
    outMetrics.preWaveV.resize(static_cast<size_t>(nPts));
    outMetrics.postWaveV.resize(static_cast<size_t>(nPts));
    double vMin = 1e9, vMax = -1e9;
    for (int i = 0; i < nPts; ++i) {
        const double t = tStart + span * double(i) / double(nPts - 1);
        outMetrics.timePs[static_cast<size_t>(i)] = t;
        outMetrics.preWaveV[static_cast<size_t>(i)] = interp(tPre, vPre, t);
        outMetrics.postWaveV[static_cast<size_t>(i)] = interp(tPost, vPost, t);
        vMin = std::min(vMin, outMetrics.preWaveV[static_cast<size_t>(i)]);
        vMax = std::max(vMax, outMetrics.preWaveV[static_cast<size_t>(i)]);
    }
    const double vMid = 0.5 * (vMin + vMax);
    const double vSwing = std::max(1e-3, vMax - vMin);

    auto measureRawEye = [&](const std::vector<double>& w, double& hMv, double& wPs, int& hits) {
        double minHi = 1e9, maxLo = -1e9;
        hits = 0;
        double minCross = uiPs, maxCross = 0.0;
        for (int i = 1; i < nPts; ++i) {
            const double t = outMetrics.timePs[static_cast<size_t>(i)] - tStart;
            const double ph = std::fmod(t, uiPs);
            const double v = w[static_cast<size_t>(i)];
            if (std::abs(ph - 0.5 * uiPs) < 0.12 * uiPs) {
                if (v >= vMid) minHi = std::min(minHi, v);
                else maxLo = std::max(maxLo, v);
            }
            if (std::abs(ph - 0.5 * uiPs) < 0.25 * uiPs && std::abs(v - vMid) < 0.12 * vSwing) ++hits;
            const double prev = w[static_cast<size_t>(i - 1)];
            if ((prev < vMid && v >= vMid) || (prev >= vMid && v < vMid)) {
                minCross = std::min(minCross, ph);
                maxCross = std::max(maxCross, ph);
            }
        }
        hMv = (minHi < 1e8 && maxLo > -1e8) ? std::max(0.0, (minHi - maxLo) * 1000.0) : vSwing * 1000.0;
        wPs = (maxCross > minCross) ? std::clamp(uiPs - (maxCross - minCross), 0.1 * uiPs, uiPs) : 0.8 * uiPs;
    };
    measureRawEye(outMetrics.preWaveV, outMetrics.preEyeHeightMv, outMetrics.preEyeWidthPs, outMetrics.preMaskHits);
    measureRawEye(outMetrics.postWaveV, outMetrics.postEyeHeightMv, outMetrics.postEyeWidthPs, outMetrics.postMaskHits);
    // Estimate delay delta at first midpoint crossing
    double tCrossPre = -1.0, tCrossPost = -1.0;
    for (int i = 1; i < nPts; ++i) {
        if (tCrossPre < 0 && outMetrics.preWaveV[static_cast<size_t>(i - 1)] < vMid && outMetrics.preWaveV[static_cast<size_t>(i)] >= vMid)
            tCrossPre = outMetrics.timePs[static_cast<size_t>(i)];
        if (tCrossPost < 0 && outMetrics.postWaveV[static_cast<size_t>(i - 1)] < vMid && outMetrics.postWaveV[static_cast<size_t>(i)] >= vMid)
            tCrossPost = outMetrics.timePs[static_cast<size_t>(i)];
    }
    outMetrics.delayDeltaPs = (tCrossPre >= 0 && tCrossPost >= 0) ? (tCrossPost - tCrossPre) : 0.0;
    outMetrics.postTiePpPs = std::max(0.0, outMetrics.uiPs - outMetrics.postEyeWidthPs);
    return true;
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

    auto* flowBar = new QHBoxLayout;
    auto* loadS2pBtn = new QPushButton("Load .s2p Touchstone…", this);
    loadS2pBtn->setProperty("api", "ui_si_eye_analyzer");
    auto* loadRawBtn = new QPushButton("Load Pre/Post .raw…", this);
    loadRawBtn->setProperty("api", "ui_si_eye_analyzer");
    auto* resetAnaBtn = new QPushButton("Reset Analytical", this);
    resetAnaBtn->setProperty("api", "ui_si_eye_analyzer");
    connect(loadS2pBtn, &QPushButton::clicked, this, [this] {
        const QString p = QFileDialog::getOpenFileName(this, "Open Touchstone S2P", {}, "Touchstone (*.s2p *.S2P)");
        if (!p.isEmpty()) loadTouchstoneS2p(p);
    });
    connect(loadRawBtn, &QPushButton::clicked, this, [this] {
        const QString pre = QFileDialog::getOpenFileName(this, "Open Pre-Layout TreeSPICE .raw", {}, "SPICE Raw (*.raw)");
        if (pre.isEmpty()) return;
        const QString post = QFileDialog::getOpenFileName(this, "Open Post-Layout PEX .raw (Cancel to use single run)", {}, "SPICE Raw (*.raw)");
        loadSpiceRawWaveforms(pre, post);
    });
    connect(resetAnaBtn, &QPushButton::clicked, this, [this] { resetAnalytical(); });
    flowBar->addWidget(loadS2pBtn);
    flowBar->addWidget(loadRawBtn);
    flowBar->addWidget(resetAnaBtn);
    flowBar->addStretch(1);
    root->addLayout(flowBar);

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

bool SiEyeAnalyzerWidget::loadTouchstoneS2p(const QString& path, QString* errorOut) {
    std::vector<double> fg, s21;
    std::vector<std::complex<double>> s11;
    double refOhm = 50.0;
    if (!parseTouchstoneS2pFull(path, fg, s11, s21, refOhm, errorOut)) return false;
    tsFreqGhz_ = std::move(fg);
    tsS11_ = std::move(s11);
    tsS21Db_ = std::move(s21);
    hasTouchstone_ = true;
    p_.z0Ohm = refOhm > 0.0 ? refOhm : 50.0;
    // Derive Nyquist insertion loss from loaded Touchstone S21 at f_nyq = bitRate / 2
    const double fNyq = 0.5 * p_.bitRateGbps;
    size_t bestIdx = 0;
    double bestDiff = 1e9;
    for (size_t i = 0; i < tsFreqGhz_.size(); ++i) {
        const double d = std::abs(tsFreqGhz_[i] - fNyq);
        if (d < bestDiff) { bestDiff = d; bestIdx = i; }
    }
    const double nyqLossDb = std::clamp(-tsS21Db_[bestIdx], 0.2, 24.0);
    {
        QSignalBlocker blk(lossSpin_);
        lossSpin_->setValue(nyqLossDb);
    }
    dataSource_ = QStringLiteral("Touchstone: %1 (%2 pts)").arg(QFileInfo(path).fileName()).arg(tsFreqGhz_.size());
    recompute();
    return true;
}

bool SiEyeAnalyzerWidget::loadSpiceRawWaveforms(const QString& preRawPath,
                                                const QString& postRawPath,
                                                const QString& signalName,
                                                QString* errorOut) {
    EyeMetrics rawM = m_;
    QString sig;
    if (!computeEyeFromSpiceRaw(preRawPath, postRawPath, signalName, rateSpin_->value(), rawM, &sig, errorOut))
        return false;
    m_ = std::move(rawM);
    hasRawWaveforms_ = true;
    dataSource_ = QStringLiteral("TreeSPICE .raw (%1)").arg(sig);
    summaryLabel_->setText(
        QString("<b>Source:</b> %1  |  <b>UI:</b> %2 ps  |  <b>Pre Eye:</b> %3 mV / %4 ps  |  "
                "<b>Post Eye:</b> %5 mV / %6 ps  |  <b>Delay Delta:</b> %7 ps  |  <b>Mask Hits:</b> %8")
            .arg(dataSource_)
            .arg(m_.uiPs, 0, 'f', 1)
            .arg(m_.preEyeHeightMv, 0, 'f', 0).arg(m_.preEyeWidthPs, 0, 'f', 1)
            .arg(m_.postEyeHeightMv, 0, 'f', 0).arg(m_.postEyeWidthPs, 0, 'f', 1)
            .arg(m_.delayDeltaPs, 0, 'f', 1).arg(m_.postMaskHits));
    eyeCanvas_->update();
    pexCanvas_->update();
    emit stateChanged();
    return true;
}

void SiEyeAnalyzerWidget::applyExtractedParasitics(double capFf, double resOhm, double crosstalkPct, const QString& sourceLabel) {
    hasRawWaveforms_ = false;
    {
        QSignalBlocker b1(pexCapSpin_), b2(pexResSpin_), b3(xtalkSpin_), b4(postRcCheck_);
        pexCapSpin_->setValue(std::clamp(capFf, 0.0, 2000.0));
        pexResSpin_->setValue(std::clamp(resOhm, 0.0, 200.0));
        xtalkSpin_->setValue(std::clamp(crosstalkPct, 0.0, 35.0));
        postRcCheck_->setChecked(true);
    }
    dataSource_ = sourceLabel.isEmpty() ? QStringLiteral("Extracted MoM/PEX Parasitics") : sourceLabel;
    recompute();
}

void SiEyeAnalyzerWidget::resetAnalytical() {
    hasTouchstone_ = false;
    hasRawWaveforms_ = false;
    tsFreqGhz_.clear();
    tsS11_.clear();
    tsS21Db_.clear();
    dataSource_ = QStringLiteral("Analytical Channel Model");
    recompute();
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
    if (hasTouchstone_ && !tsFreqGhz_.empty()) {
        m_.freqGhz = tsFreqGhz_;
        m_.s11Trace = tsS11_;
        m_.s21DbTrace = tsS21Db_;
    }
    const QString dSign = (m_.delayDeltaPs >= 0.0) ? QStringLiteral("+") : QString();
    summaryLabel_->setText(
        QString("<b>Source:</b> %1  |  <b>UI:</b> %2 ps  |  <b>Pre Eye:</b> %3 mV / %4 ps  |  <b>Post-%5 Eye:</b> %6 mV / %7 ps  |  "
                "<b>TIE p-p:</b> %8 ps  |  <b>Delay Delta:</b> %9%10 ps  |  <b>Mask Hits:</b> %11")
            .arg(dataSource_)
            .arg(m_.uiPs, 0, 'f', 1)
            .arg(m_.preEyeHeightMv, 0, 'f', 0).arg(m_.preEyeWidthPs, 0, 'f', 1)
            .arg(p_.enablePostRc ? "RC" : "C")
            .arg(m_.postEyeHeightMv, 0, 'f', 0).arg(m_.postEyeWidthPs, 0, 'f', 1)
            .arg(m_.postTiePpPs, 0, 'f', 1).arg(dSign).arg(m_.delayDeltaPs, 0, 'f', 1).arg(m_.postMaskHits));
    eyeCanvas_->update();
    pexCanvas_->update();
    tdrCanvas_->update();
    smithCanvas_->update();
    emit stateChanged();
}

QJsonObject SiEyeAnalyzerWidget::stateJson() const {
    return QJsonObject{
        {"dataSource", dataSource_},
        {"hasTouchstone", hasTouchstone_},
        {"hasRawWaveforms", hasRawWaveforms_},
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
