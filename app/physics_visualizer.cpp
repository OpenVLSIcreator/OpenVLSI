#include "app/physics_visualizer.h"

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>
#include <QTabWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <cmath>

namespace app {

namespace {

constexpr double kQ = 1.602176634e-19;
constexpr double kKb = 1.380649e-23;
constexpr double kEps0 = 8.854187817e-14;   // F/cm
constexpr double kEpsSi = 11.7 * kEps0;     // F/cm
constexpr double kEpsOx = 3.9 * kEps0;      // F/cm
constexpr double kPi = 3.14159265358979323846;

double intrinsicCarrierNi(double tempK) {
    // Silicon intrinsic carrier concentration [cm^-3] (300K ~ 1.0e10 cm^-3)
    const double eg = 1.1695 - (4.73e-4 * tempK * tempK) / (tempK + 636.0);
    const double nc = 2.86e19 * std::pow(tempK / 300.0, 1.58);
    const double nv = 3.10e19 * std::pow(tempK / 300.0, 1.85);
    const double vt = kKb * tempK / kQ;
    return std::sqrt(nc * nv) * std::exp(-eg / (2.0 * vt));
}

double naturalLengthNm(const DeviceParams& p) {
    // Electrostatic natural scaling length lambda (Yan / Suzuki / Auth-Plummer):
    // Planar:  sqrt((eps_si / eps_ox) * t_si_eff * t_ox)
    // FinFET:  sqrt((eps_si / (2*eps_ox)) * t_fin * t_ox)
    // GAA:     sqrt((eps_si / (4*eps_ox)) * t_ns * t_ox)
    // CFET:    stacked GAA nanosheet (4x gate control)
    const double ratio = 11.7 / 3.9;  // 3.0
    const double tox = std::max(0.5, p.toxNm);
    switch (p.arch) {
        case DeviceArch::PlanarMosfet: {
            const double xj = std::clamp(p.lgNm * 0.28, 12.0, 80.0);
            return std::sqrt(ratio * xj * tox);
        }
        case DeviceArch::FinFet: {
            const double tfin = std::clamp(p.lgNm * 0.35, 5.0, 12.0);
            return std::sqrt((ratio / 2.0) * tfin * tox);
        }
        case DeviceArch::GaaNanosheet:
        case DeviceArch::CfetStacked: {
            const double tns = std::clamp(p.lgNm * 0.30, 4.0, 8.0);
            return std::sqrt((ratio / 4.0) * tns * tox);
        }
        case DeviceArch::PnDiode:
            return tox * 4.0;
    }
    return 10.0;
}

double archMobilityCm2Vs(const DeviceParams& p) {
    const double mu0 = p.isPmos ? 160.0 : 420.0;
    const double na = std::pow(10.0, p.naLog10);
    const double impurity = 1.0 / (1.0 + std::pow(na / 1e17, 0.38));
    const double tempFactor = std::pow(300.0 / std::max(150.0, p.tempK), 1.5);
    return std::max(45.0, mu0 * impurity * tempFactor);
}

struct ProcessStepInfo {
    const char* title;
    const char* industryEq;
    const char* summary;
};

constexpr std::array<ProcessStepInfo, 8> kProcessSteps = {{
    {"1. Wafer Prep & STI", "Applied Centura / LAM / KLA",
     "Start with p-type <100> silicon wafer. Etch Shallow Trench Isolation (STI) trenches and fill with SiO2 + CMP to electrically isolate adjacent transistors."},
    {"2. Twin-Well Implants", "Axcelis Ion Implanter / RTA",
     "Lithography + high-energy Phosphorus (N-well for PMOS) and Boron (P-well for NMOS) ion implantation followed by Rapid Thermal Anneal (RTA) to activate dopants."},
    {"3. Gate Oxide & High-k/Metal Gate", "ASM ALD / Tokyo Electron",
     "Grow ultra-thin SiO2 (planar 130nm) or deposit ALD HfO2 high-k dielectric + work-function metal gate (FinFET/GAA) to suppress gate tunneling leakage."},
    {"4. Gate Patterning & Spacers", "ASML DUV/EUV + LAM Etch",
     "Pattern minimum gate length Lg with DUV/EUV lithography, anisotropic plasma etch, and deposit Si3N4 sidewall spacers to offset lightly-doped drains (LDD)."},
    {"5. Source/Drain Implant & Anneal", "Self-Aligned S/D Ion Implant",
     "Self-aligned N+ (Arsenic) and P+ (Boron/BF2) source/drain implants using the gate + spacers as a hard mask, then spike-anneal to heal crystal damage."},
    {"6. Silicide & Local Contacts (M0/CA)", "NiSi Salicide + Tungsten Plugs",
     "Form low-resistance Nickel Silicide (NiSi) on gate/S/D, deposit pre-metal dielectric (PMD), etch contact holes, and fill with Tungsten (W) plugs."},
    {"7. BEOL Copper Damascene (M1-M5)", "Dual-Damascene Cu + Low-k ILD",
     "Build hierarchical interconnect stack: tight-pitch M1/M2 local routing, intermediate M3/M4 buses, and thick low-R top metals for clock & power distribution (PDN)."},
    {"8. Passivation, C4 Bumps & Test", "SiN Passivation / Flip-Chip Bump",
     "Deposit moisture-barrier Si3N4 passivation, open bond pads, grow UBM + micro-bumps for package/interposer integration, and run wafer sort (LBIST/ATPG)."}
}};

QString archName(DeviceArch a) {
    switch (a) {
        case DeviceArch::PlanarMosfet: return QStringLiteral("Planar Bulk MOSFET");
        case DeviceArch::FinFet:       return QStringLiteral("Tri-Gate FinFET");
        case DeviceArch::GaaNanosheet: return QStringLiteral("GAA Nanosheet");
        case DeviceArch::CfetStacked:  return QStringLiteral("CFET Stacked n/pMOS");
        case DeviceArch::PnDiode:      return QStringLiteral("PN Junction Diode");
    }
    return QStringLiteral("MOSFET");
}

// ── Custom Painter Widgets ──

class CrossSectionCanvas : public QWidget {
public:
    explicit CrossSectionCanvas(const DeviceParams& dev, const DeviceMetrics& m, QWidget* parent = nullptr)
        : QWidget(parent), dev_(dev), m_(m) {
        setMinimumSize(460, 290);
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF r = rect().adjusted(8, 8, -8, -8);
        p.fillRect(r, QColor("#12161f"));
        p.setPen(QColor("#2c3548"));
        p.drawRoundedRect(r, 8, 8);

        const double W = r.width();
        const double H = r.height();
        const double ox = r.left();
        const double oy = r.top();

        // Title banner
        p.setPen(QColor("#dce6f7"));
        QFont f = font();
        f.setBold(true);
        f.setPointSize(11);
        p.setFont(f);
        p.drawText(QRectF(ox + 12, oy + 8, W - 24, 22),
                   QString("%1  |  Region: %2  |  Lg=%3 nm  tox=%4 nm")
                       .arg(archName(dev_.arch), m_.region)
                       .arg(dev_.lgNm, 0, 'f', 0).arg(dev_.toxNm, 0, 'f', 1));

        if (dev_.arch == DeviceArch::PnDiode) {
            // PN Junction cross-section with dynamic depletion width
            const double jx = ox + W * 0.5;
            const double top = oy + H * 0.25;
            const double bot = oy + H * 0.82;
            const double left = ox + W * 0.10;
            const double right = ox + W * 0.90;
            p.fillRect(QRectF(left, top, jx - left, bot - top), QColor("#355c9a"));
            p.fillRect(QRectF(jx, top, right - jx, bot - top), QColor("#9a4b35"));
            const double vd = std::clamp(0.75 - dev_.vds, 0.05, 2.5);
            const double depHalf = std::clamp(W * 0.09 * std::sqrt(vd), 10.0, W * 0.24);
            p.fillRect(QRectF(jx - depHalf, top, 2.0 * depHalf, bot - top), QColor(240, 200, 70, 95));
            p.setPen(QPen(QColor("#f5d76e"), 1.5, Qt::DashLine));
            p.drawLine(QPointF(jx - depHalf, top), QPointF(jx - depHalf, bot));
            p.drawLine(QPointF(jx + depHalf, top), QPointF(jx + depHalf, bot));
            p.setPen(QColor("#ffffff"));
            p.drawText(QRectF(left + 12, top + 12, 110, 24), "P-type (Na)");
            p.drawText(QRectF(right - 120, top + 12, 110, 24), Qt::AlignRight, "N-type (Nd)");
            p.setPen(QColor("#f5d76e"));
            p.drawText(QRectF(jx - 90, bot + 6, 180, 20), Qt::AlignCenter,
                       QString("Depletion Wd = %1 nm").arg(m_.wdMaxNm, 0, 'f', 1));
            return;
        }

        const double subTop = oy + H * 0.44;
        const double subBot = oy + H * 0.88;
        const double subLeft = ox + W * 0.08;
        const double subRight = ox + W * 0.92;
        const double gateLeft = ox + W * 0.34;
        const double gateRight = ox + W * 0.66;
        const double gateW = gateRight - gateLeft;

        // P-substrate / Body
        p.fillRect(QRectF(subLeft, subTop, subRight - subLeft, subBot - subTop), QColor("#273549"));

        // Source & Drain N+ pockets
        const double sdW = W * 0.20;
        const double sdH = H * 0.16;
        p.fillRect(QRectF(subLeft + W * 0.04, subTop, sdW, sdH), QColor("#c85a32"));
        p.fillRect(QRectF(subRight - W * 0.04 - sdW, subTop, sdW, sdH), QColor("#c85a32"));

        // Dynamic depletion region polygon (wider near drain with Vds!)
        const double depBase = std::clamp((m_.wdMaxNm / 120.0) * (H * 0.22), 12.0, H * 0.30);
        const double depDrain = std::clamp(depBase * (1.0 + 0.55 * std::max(0.0, dev_.vds)), depBase, H * 0.40);
        QPainterPath dep;
        dep.moveTo(subLeft + W * 0.02, subTop);
        dep.lineTo(subLeft + W * 0.02, subTop + sdH + depBase * 0.5);
        dep.cubicTo(gateLeft, subTop + sdH + depBase * 0.9,
                    gateRight, subTop + sdH + depDrain * 0.95,
                    subRight - W * 0.02, subTop + sdH + depDrain * 0.7);
        dep.lineTo(subRight - W * 0.02, subTop);
        dep.closeSubpath();
        p.fillPath(dep, QColor(240, 195, 70, 55));
        p.setPen(QPen(QColor("#f5d76e"), 1.5, Qt::DashLine));
        p.drawPath(dep);

        // Dynamic inversion channel (shows gradual channel + pinch-off when Vds >= Vdsat!)
        const double vov = dev_.vgs - m_.vth;
        if (vov > -0.15) {
            const double invStrength = std::clamp((vov + 0.15) / 0.85, 0.05, 1.0);
            const double chSrc = 4.0 + 14.0 * invStrength;
            const double pinchRatio = (vov > 0.02) ? std::clamp(1.0 - dev_.vds / std::max(0.05, m_.vdsat), 0.0, 1.0) : 0.3;
            const double chDrn = chSrc * pinchRatio;
            const double pinchX = (vov > 0.02 && dev_.vds > m_.vdsat)
                                      ? gateRight - gateW * std::clamp((dev_.vds - m_.vdsat) / (dev_.vds + 0.6), 0.04, 0.32)
                                      : gateRight;
            QPainterPath ch;
            ch.moveTo(gateLeft, subTop + 1);
            ch.lineTo(pinchX, subTop + 1);
            ch.lineTo(pinchX, subTop + 1 + std::max(1.5, chDrn));
            ch.lineTo(gateLeft, subTop + 1 + chSrc);
            ch.closeSubpath();
            QLinearGradient cg(gateLeft, subTop, gateRight, subTop);
            cg.setColorAt(0.0, QColor(64, 224, 255, int(210 * invStrength)));
            cg.setColorAt(1.0, QColor(64, 150, 255, int(90 * invStrength)));
            p.fillPath(ch, cg);

            // Carrier flow arrows
            if (dev_.vds > 0.02 && m_.idMa > 1e-6) {
                p.setPen(QPen(QColor("#a8f5ff"), 1.6));
                for (int k = 0; k < 4; ++k) {
                    const double ax = gateLeft + 14 + k * (gateW - 36) / 3.0;
                    const double ay = subTop + 6;
                    p.drawLine(QPointF(ax, ay), QPointF(ax + 12, ay));
                    p.drawLine(QPointF(ax + 8, ay - 3), QPointF(ax + 12, ay));
                    p.drawLine(QPointF(ax + 8, ay + 3), QPointF(ax + 12, ay));
                }
            }
        }

        // Gate dielectric (SiO2 / High-k)
        const double oxH = std::clamp(dev_.toxNm * 2.2, 4.0, 14.0);
        p.fillRect(QRectF(gateLeft, subTop - oxH, gateW, oxH), QColor("#6bb7ff"));

        // Gate stack (differs visually by Planar vs FinFET vs GAA vs CFET!)
        if (dev_.arch == DeviceArch::PlanarMosfet) {
            p.fillRect(QRectF(gateLeft, subTop - oxH - H * 0.16, gateW, H * 0.16), QColor("#8f7ae6"));
            // Spacers
            p.fillRect(QRectF(gateLeft - 12, subTop - oxH - H * 0.12, 12, H * 0.12 + oxH), QColor("#5d6b80"));
            p.fillRect(QRectF(gateRight, subTop - oxH - H * 0.12, 12, H * 0.12 + oxH), QColor("#5d6b80"));
        } else if (dev_.arch == DeviceArch::FinFet) {
            // Draw metal gate wrapping 3 sides + inset Fin cross-section badge on the right
            p.fillRect(QRectF(gateLeft, subTop - oxH - H * 0.18, gateW, H * 0.18), QColor("#7c9cf5"));
            // 3D Fin inset at top-right
            const QRectF inset(ox + W - 126, oy + 36, 112, 74);
            p.fillRect(inset, QColor("#18202e"));
            p.setPen(QColor("#3c4b66"));
            p.drawRect(inset);
            p.fillRect(QRectF(inset.left() + 34, inset.top() + 18, 44, 42), QColor("#7c9cf5"));
            p.fillRect(QRectF(inset.left() + 44, inset.top() + 26, 24, 42), QColor("#40e0ff"));
            p.setPen(QColor("#c7d8f7"));
            p.drawText(QRectF(inset.left(), inset.top() + 2, inset.width(), 14), Qt::AlignCenter, "3-Side Fin Gate");
        } else if (dev_.arch == DeviceArch::GaaNanosheet || dev_.arch == DeviceArch::CfetStacked) {
            // Stacked horizontal nanosheets surrounded on all 4 sides by HKMG!
            p.fillRect(QRectF(gateLeft, subTop - oxH - H * 0.22, gateW, H * 0.22 + oxH), QColor("#6e84e8"));
            const int sheets = (dev_.arch == DeviceArch::CfetStacked) ? 4 : 3;
            for (int s = 0; s < sheets; ++s) {
                const double sy = subTop - H * 0.20 + s * (H * 0.21 / sheets);
                const QColor c = (dev_.arch == DeviceArch::CfetStacked && s < 2) ? QColor("#ff9a5a") : QColor("#40e0ff");
                p.fillRect(QRectF(gateLeft + 4, sy, gateW - 8, 7), c);
            }
            const QRectF inset(ox + W - 126, oy + 36, 112, 74);
            p.fillRect(inset, QColor("#18202e"));
            p.setPen(QColor("#3c4b66"));
            p.drawRect(inset);
            p.fillRect(QRectF(inset.left() + 26, inset.top() + 18, 60, 48), QColor("#6e84e8"));
            for (int s = 0; s < 3; ++s)
                p.fillRect(QRectF(inset.left() + 36, inset.top() + 23 + s * 13, 40, 6), QColor("#40e0ff"));
            p.setPen(QColor("#c7d8f7"));
            p.drawText(QRectF(inset.left(), inset.top() + 2, inset.width(), 14), Qt::AlignCenter,
                       dev_.arch == DeviceArch::CfetStacked ? "CFET n+p Stack" : "4-Side GAA Sheets");
        }

        // Metal contacts S / G / D
        p.fillRect(QRectF(subLeft + W * 0.11, subTop - H * 0.18, 16, H * 0.18), QColor("#b8c2cc"));
        p.fillRect(QRectF(subRight - W * 0.11 - 16, subTop - H * 0.18, 16, H * 0.18), QColor("#b8c2cc"));

        // Labels
        QFont lf = font();
        lf.setPointSize(9);
        p.setFont(lf);
        p.setPen(QColor("#ffffff"));
        p.drawText(QRectF(subLeft + W * 0.04, subTop + 4, sdW, 18), Qt::AlignCenter, "Source (N+)");
        p.drawText(QRectF(subRight - W * 0.04 - sdW, subTop + 4, sdW, 18), Qt::AlignCenter, "Drain (N+)");
        p.drawText(QRectF(gateLeft, subTop - oxH - H * 0.16, gateW, 18), Qt::AlignCenter,
                   QString("Gate (Vgs=%1V)").arg(dev_.vgs, 0, 'f', 2));
        p.setPen(QColor("#9db2ce"));
        p.drawText(QRectF(subLeft, subBot - 22, subRight - subLeft, 18), Qt::AlignCenter,
                   QString("P-Substrate (Na=1e%1 cm^-3, Vbs=%2V)   |   Natural length lambda=%3 nm")
                       .arg(dev_.naLog10, 0, 'f', 1).arg(dev_.vbs, 0, 'f', 2).arg(m_.lambdaEffNm, 0, 'f', 1));
    }

private:
    const DeviceParams& dev_;
    const DeviceMetrics& m_;
};

class BandDiagramCanvas : public QWidget {
public:
    explicit BandDiagramCanvas(const DeviceParams& dev, const DeviceMetrics& m, QWidget* parent = nullptr)
        : QWidget(parent), dev_(dev), m_(m) {
        setMinimumSize(460, 290);
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF r = rect().adjusted(8, 8, -8, -8);
        p.fillRect(r, QColor("#12161f"));
        p.setPen(QColor("#2c3548"));
        p.drawRoundedRect(r, 8, 8);

        // Split left: Vertical MOS Band Diagram (Gate -> Ox -> Si); Right: Lateral Source->Channel->Drain Ec(y)
        const QRectF leftBox(r.left() + 14, r.top() + 34, r.width() * 0.46 - 14, r.height() - 52);
        const QRectF rightBox(r.left() + r.width() * 0.52, r.top() + 34, r.width() * 0.46 - 14, r.height() - 52);

        QFont bf = font();
        bf.setBold(true);
        p.setFont(bf);
        p.setPen(QColor("#dce6f7"));
        p.drawText(QRectF(leftBox.left(), r.top() + 10, leftBox.width(), 20), "Vertical MOS Band Diagram (Depth x)");
        p.drawText(QRectF(rightBox.left(), r.top() + 10, rightBox.width(), 20), "Lateral Conduction Band Ec(y) & DIBL");

        // --- Left: Vertical MOS Band Diagram ---
        p.fillRect(leftBox, QColor("#171d2a"));
        const double oxX0 = leftBox.left() + leftBox.width() * 0.22;
        const double oxX1 = leftBox.left() + leftBox.width() * 0.36;
        p.fillRect(QRectF(oxX0, leftBox.top() + 8, oxX1 - oxX0, leftBox.height() - 16), QColor(107, 183, 255, 40));

        const double midY = leftBox.center().y();
        const double eScale = leftBox.height() / 3.8;  // pixels per eV
        const double eg = 1.12;
        const double psiS = std::clamp(m_.psiS, -0.6, 1.3);

        // Bulk Fermi level (dashed)
        p.setPen(QPen(QColor("#f5d76e"), 1.2, Qt::DashLine));
        p.drawLine(QPointF(oxX1, midY), QPointF(leftBox.right() - 8, midY));
        // Gate Fermi level shifted by -q*Vgs
        const double gateEfY = std::clamp(midY + dev_.vgs * eScale * 0.55, leftBox.top() + 12, leftBox.bottom() - 12);
        p.drawLine(QPointF(leftBox.left() + 8, gateEfY), QPointF(oxX0, gateEfY));

        // Ec, Ei, Ev curves in Silicon with band bending psi(x) = psiS * exp(-x / L_dep)
        QPainterPath ecPath, evPath, eiPath;
        const int N = 48;
        for (int i = 0; i <= N; ++i) {
            const double u = double(i) / N;
            const double x = oxX1 + u * (leftBox.right() - 8 - oxX1);
            const double bend = psiS * std::exp(-u * 4.2);
            const double eiE = m_.phiF - bend;  // relative to Ef
            const double yEi = midY - eiE * eScale;
            const double yEc = midY - (eiE + eg * 0.5) * eScale;
            const double yEv = midY - (eiE - eg * 0.5) * eScale;
            if (i == 0) { ecPath.moveTo(x, yEc); eiPath.moveTo(x, yEi); evPath.moveTo(x, yEv); }
            else        { ecPath.lineTo(x, yEc); eiPath.lineTo(x, yEi); evPath.lineTo(x, yEv); }
        }
        p.setPen(QPen(QColor("#52d1ff"), 2.0)); p.drawPath(ecPath);
        p.setPen(QPen(QColor("#9aa8bf"), 1.1, Qt::DotLine)); p.drawPath(eiPath);
        p.setPen(QPen(QColor("#ff7b6b"), 2.0)); p.drawPath(evPath);

        QFont sf = font();
        sf.setPointSize(8);
        p.setFont(sf);
        p.setPen(QColor("#52d1ff")); p.drawText(QPointF(leftBox.right() - 28, midY - (m_.phiF + eg * 0.5) * eScale - 4), "Ec");
        p.setPen(QColor("#f5d76e")); p.drawText(QPointF(leftBox.right() - 28, midY - 3), "Ef");
        p.setPen(QColor("#ff7b6b")); p.drawText(QPointF(leftBox.right() - 28, midY - (m_.phiF - eg * 0.5) * eScale + 12), "Ev");
        p.setPen(QColor("#8cbef5")); p.drawText(QPointF(oxX0 + 2, leftBox.bottom() - 6), "Ox");
        p.drawText(QPointF(leftBox.left() + 8, leftBox.bottom() - 6),
                   QString("psi_s=%1 V").arg(m_.psiS, 0, 'f', 2));

        // --- Right: Lateral Source -> Channel -> Drain Conduction Band ---
        p.fillRect(rightBox, QColor("#171d2a"));
        const double ySrc = rightBox.top() + rightBox.height() * 0.52;
        const double barrierH = std::max(0.05, 0.72 - 0.62 * dev_.vgs - (m_.diblMvV * 1e-3) * dev_.vds);
        const double yPeak = std::clamp(ySrc - barrierH * (rightBox.height() * 0.55), rightBox.top() + 18, ySrc + 12);
        const double yDrn = std::clamp(ySrc + dev_.vds * (rightBox.height() * 0.24), ySrc, rightBox.bottom() - 18);

        QPainterPath lat;
        const double x0 = rightBox.left() + 12;
        const double x1 = rightBox.left() + rightBox.width() * 0.28;
        const double xMid = rightBox.left() + rightBox.width() * 0.50;
        const double x2 = rightBox.left() + rightBox.width() * 0.72;
        const double x3 = rightBox.right() - 12;
        lat.moveTo(x0, ySrc);
        lat.lineTo(x1, ySrc);
        lat.cubicTo(x1 + 20, yPeak, xMid - 14, yPeak, xMid, yPeak);
        lat.cubicTo(xMid + 18, yPeak, x2 - 12, yDrn, x2, yDrn);
        lat.lineTo(x3, yDrn);
        p.setPen(QPen(QColor("#52d1ff"), 2.3));
        p.drawPath(lat);

        // Show reference zero-DIBL barrier for comparison
        if (m_.diblMvV > 5.0 && dev_.vds > 0.05) {
            const double yNoDibl = std::clamp(yPeak - (m_.diblMvV * 1e-3 * dev_.vds) * (rightBox.height() * 0.55),
                                              rightBox.top() + 14, ySrc);
            p.setPen(QPen(QColor("#ff9f5a"), 1.3, Qt::DashLine));
            p.drawLine(QPointF(xMid - 24, yNoDibl), QPointF(xMid + 24, yNoDibl));
            p.drawText(QPointF(xMid - 42, yNoDibl - 4), QString("DIBL -%1 mV").arg(m_.diblMvV * dev_.vds, 0, 'f', 0));
        }
        p.setPen(QColor("#c7d8f7"));
        p.drawText(QPointF(x0 + 4, rightBox.bottom() - 6), "Source");
        p.drawText(QPointF(xMid - 20, rightBox.bottom() - 6), "Channel");
        p.drawText(QPointF(x2 + 4, rightBox.bottom() - 6), QString("Drain (-qVds)"));
    }

private:
    const DeviceParams& dev_;
    const DeviceMetrics& m_;
};

class IvCvCanvas : public QWidget {
public:
    explicit IvCvCanvas(const DeviceParams& dev, const DeviceMetrics& m, QWidget* parent = nullptr)
        : QWidget(parent), dev_(dev), m_(m) {
        setMinimumSize(460, 290);
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF r = rect().adjusted(8, 8, -8, -8);
        p.fillRect(r, QColor("#12161f"));
        p.setPen(QColor("#2c3548"));
        p.drawRoundedRect(r, 8, 8);

        // 3 side-by-side panels: Id-Vds family | log10(Id)-Vgs transfer | Cgg-Vgs CV
        const double gap = 12.0;
        const double pw = (r.width() - 4 * gap) / 3.0;
        const double ph = r.height() - 48.0;
        const QRectF p1(r.left() + gap, r.top() + 34, pw, ph);
        const QRectF p2(p1.right() + gap, r.top() + 34, pw, ph);
        const QRectF p3(p2.right() + gap, r.top() + 34, pw, ph);

        QFont bf = font();
        bf.setBold(true);
        bf.setPointSize(9);
        p.setFont(bf);
        p.setPen(QColor("#dce6f7"));
        p.drawText(QRectF(p1.left(), r.top() + 10, pw, 20), "Output Id(Vds) [mA]");
        p.drawText(QRectF(p2.left(), r.top() + 10, pw, 20), "Transfer log10(Id) vs Vgs");
        p.drawText(QRectF(p3.left(), r.top() + 10, pw, 20), "MOS C-V (LF vs HF)");

        auto drawFrame = [&](const QRectF& b) {
            p.fillRect(b, QColor("#171d2a"));
            p.setPen(QColor("#2b364a"));
            p.drawRect(b);
            // Subtle 4x4 gridlines
            p.setPen(QPen(QColor(48, 62, 86, 110), 1.0, Qt::DotLine));
            for (int g = 1; g < 4; ++g) {
                const double gx = b.left() + b.width() * g / 4.0;
                const double gy = b.top() + b.height() * g / 4.0;
                p.drawLine(QPointF(gx, b.top()), QPointF(gx, b.bottom()));
                p.drawLine(QPointF(b.left(), gy), QPointF(b.right(), gy));
            }
        };
        auto drawAxesLabels = [&](const QRectF& b, const QString& yMaxLbl, const QString& yMinLbl,
                                  const QString& xMinLbl, const QString& xMidLbl, const QString& xMaxLbl) {
            QFont f = p.font();
            f.setPointSizeF(std::max(8.0, f.pointSizeF() - 2.0));
            p.save();
            p.setFont(f);
            p.setPen(QColor("#9aa8bf"));
            p.drawText(QRectF(b.left() + 4, b.top() + 2, 72, 14), Qt::AlignLeft | Qt::AlignTop, yMaxLbl);
            p.drawText(QRectF(b.left() + 4, b.bottom() - 16, 72, 14), Qt::AlignLeft | Qt::AlignBottom, yMinLbl);
            p.drawText(QRectF(b.left() + 2, b.bottom() + 2, 52, 14), Qt::AlignLeft, xMinLbl);
            p.drawText(QRectF(b.center().x() - 34, b.bottom() + 2, 68, 14), Qt::AlignCenter, xMidLbl);
            p.drawText(QRectF(b.right() - 54, b.bottom() + 2, 52, 14), Qt::AlignRight, xMaxLbl);
            p.restore();
        };
        const QRectF p1Plot = p1.adjusted(0, 0, 0, -16);
        const QRectF p2Plot = p2.adjusted(0, 0, 0, -16);
        const QRectF p3Plot = p3.adjusted(0, 0, 0, -16);
        drawFrame(p1Plot);
        drawFrame(p2Plot);
        drawFrame(p3Plot);

        // 1. Output Id vs Vds family for Vgs = 0.45, 0.70, 0.95, 1.20 V
        double maxId = 1e-3;
        const std::array<double, 4> vgsList = {0.45, 0.70, 0.95, 1.20};
        for (double vg : vgsList) maxId = std::max(maxId, solveDrainCurrentMa(dev_, vg, 1.5));
        maxId = std::max(maxId, m_.idMa * 1.15);

        const std::array<QColor, 4> cols = {QColor("#5b8def"), QColor("#45c4b0"), QColor("#f5c26b"), QColor("#ff7b6b")};
        p.setBrush(Qt::NoBrush);
        for (size_t ci = 0; ci < vgsList.size(); ++ci) {
            QPainterPath path;
            for (int k = 0; k <= 40; ++k) {
                const double vd = 1.5 * k / 40.0;
                const double id = solveDrainCurrentMa(dev_, vgsList[ci], vd);
                const double x = p1Plot.left() + 8 + (vd / 1.5) * (p1Plot.width() - 16);
                const double y = p1Plot.bottom() - 8 - (id / maxId) * (p1Plot.height() - 16);
                if (k == 0) path.moveTo(x, y); else path.lineTo(x, y);
            }
            p.setPen(QPen(cols[ci], 1.7));
            p.drawPath(path);
        }
        // Highlight current operating point
        const double ox = p1Plot.left() + 8 + (std::clamp(dev_.vds, 0.0, 1.5) / 1.5) * (p1Plot.width() - 16);
        const double oy = p1Plot.bottom() - 8 - (std::clamp(m_.idMa, 0.0, maxId) / maxId) * (p1Plot.height() - 16);
        p.setBrush(QColor("#ffffff"));
        p.setPen(QPen(QColor("#00e5ff"), 2.0));
        p.drawEllipse(QPointF(ox, oy), 4.5, 4.5);
        p.setBrush(Qt::NoBrush);  // CRITICAL: prevent polygon fill on subsequent open curves
        drawAxesLabels(p1Plot, QString("%1 mA").arg(maxId, 0, 'g', 3), "0 mA", "0 V", "Vds (0.75 V)", "1.5 V");

        // 2. Transfer log10(Id [A]) vs Vgs (-0.2 .. 1.5 V)
        QPainterPath trPath;
        const double loLog = -12.0, hiLog = -1.0;
        for (int k = 0; k <= 50; ++k) {
            const double vg = -0.2 + 1.7 * k / 50.0;
            const double idA = std::max(1e-13, solveDrainCurrentMa(dev_, vg, std::max(0.05, dev_.vds)) * 1e-3);
            const double lg = std::clamp(std::log10(idA), loLog, hiLog);
            const double x = p2Plot.left() + 8 + ((vg + 0.2) / 1.7) * (p2Plot.width() - 16);
            const double y = p2Plot.bottom() - 8 - ((lg - loLog) / (hiLog - loLog)) * (p2Plot.height() - 16);
            if (k == 0) trPath.moveTo(x, y); else trPath.lineTo(x, y);
        }
        p.setPen(QPen(QColor("#52d1ff"), 2.0));
        p.drawPath(trPath);
        // Vth marker line
        const double vx = p2Plot.left() + 8 + ((std::clamp(m_.vth, -0.2, 1.5) + 0.2) / 1.7) * (p2Plot.width() - 16);
        p.setPen(QPen(QColor("#f5d76e"), 1.2, Qt::DashLine));
        p.drawLine(QPointF(vx, p2Plot.top() + 8), QPointF(vx, p2Plot.bottom() - 8));
        drawAxesLabels(p2Plot, "1e-1 A", "1e-12 A", "-0.2 V", QString("Vth=%1V").arg(m_.vth, 0, 'f', 2), "1.5 V");

        // 3. MOS C-V curve (LF = solid cyan, HF = dashed orange)
        QPainterPath cvLf, cvHf;
        for (int k = 0; k <= 50; ++k) {
            const double vg = -0.8 + 2.3 * k / 50.0;
            const double cl = solveGateCapNorm(dev_, vg, false);
            const double ch = solveGateCapNorm(dev_, vg, true);
            const double x = p3Plot.left() + 8 + ((vg + 0.8) / 2.3) * (p3Plot.width() - 16);
            const double yl = p3Plot.bottom() - 8 - cl * (p3Plot.height() - 20);
            const double yh = p3Plot.bottom() - 8 - ch * (p3Plot.height() - 20);
            if (k == 0) { cvLf.moveTo(x, yl); cvHf.moveTo(x, yh); }
            else        { cvLf.lineTo(x, yl); cvHf.lineTo(x, yh); }
        }
        p.setPen(QPen(QColor("#45e3c2"), 2.0));
        p.drawPath(cvLf);
        p.setPen(QPen(QColor("#ff9f5a"), 1.8, Qt::DashLine));
        p.drawPath(cvHf);
        drawAxesLabels(p3Plot, "1.0 Cox", "0.0 Cox", "-0.8 V", "Vgs (LF/HF)", "1.5 V");
    }

private:
    const DeviceParams& dev_;
    const DeviceMetrics& m_;
};

class ProcessStackCanvas : public QWidget {
public:
    explicit ProcessStackCanvas(const int& step, QWidget* parent = nullptr)
        : QWidget(parent), step_(step) {
        setMinimumSize(460, 260);
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF r = rect().adjusted(8, 8, -8, -8);
        p.fillRect(r, QColor("#12161f"));
        p.setPen(QColor("#2c3548"));
        p.drawRoundedRect(r, 8, 8);

        const int s = std::clamp(step_, 0, 7);
        const double ox = r.left() + 24;
        const double w = r.width() - 48;
        const double baseY = r.bottom() - 24;

        // Step 0: P-Substrate + STI
        p.fillRect(QRectF(ox, baseY - 64, w, 64), QColor("#2a3b52"));
        p.fillRect(QRectF(ox, baseY - 64, w * 0.10, 28), QColor("#5d738d"));
        p.fillRect(QRectF(ox + w * 0.45, baseY - 64, w * 0.10, 28), QColor("#5d738d"));
        p.fillRect(QRectF(ox + w * 0.90, baseY - 64, w * 0.10, 28), QColor("#5d738d"));

        // Step 1: Twin Wells (P-well left, N-well right)
        if (s >= 1) {
            p.fillRect(QRectF(ox + w * 0.10, baseY - 64, w * 0.35, 50), QColor("#304d73"));
            p.fillRect(QRectF(ox + w * 0.55, baseY - 64, w * 0.35, 50), QColor("#5f3f6b"));
        }
        // Step 2: Gate Oxide + HKMG
        if (s >= 2) {
            p.fillRect(QRectF(ox + w * 0.22, baseY - 70, w * 0.11, 6), QColor("#6bb7ff"));
            p.fillRect(QRectF(ox + w * 0.67, baseY - 70, w * 0.11, 6), QColor("#6bb7ff"));
        }
        // Step 3: Patterned Gate + Spacers
        if (s >= 3) {
            p.fillRect(QRectF(ox + w * 0.23, baseY - 94, w * 0.09, 24), QColor("#9b84f0"));
            p.fillRect(QRectF(ox + w * 0.68, baseY - 94, w * 0.09, 24), QColor("#9b84f0"));
            p.fillRect(QRectF(ox + w * 0.21, baseY - 88, w * 0.02, 24), QColor("#74859e"));
            p.fillRect(QRectF(ox + w * 0.32, baseY - 88, w * 0.02, 24), QColor("#74859e"));
            p.fillRect(QRectF(ox + w * 0.66, baseY - 88, w * 0.02, 24), QColor("#74859e"));
            p.fillRect(QRectF(ox + w * 0.77, baseY - 88, w * 0.02, 24), QColor("#74859e"));
        }
        // Step 4: Self-aligned N+ / P+ S/D implants
        if (s >= 4) {
            p.fillRect(QRectF(ox + w * 0.12, baseY - 64, w * 0.10, 18), QColor("#d96b38"));
            p.fillRect(QRectF(ox + w * 0.33, baseY - 64, w * 0.10, 18), QColor("#d96b38"));
            p.fillRect(QRectF(ox + w * 0.57, baseY - 64, w * 0.10, 18), QColor("#45b884"));
            p.fillRect(QRectF(ox + w * 0.78, baseY - 64, w * 0.10, 18), QColor("#45b884"));
        }
        // Step 5: PMD + Tungsten Contacts
        if (s >= 5) {
            p.fillRect(QRectF(ox, baseY - 116, w, 52), QColor(120, 150, 190, 35));
            for (double cx : {0.16, 0.37, 0.61, 0.82})
                p.fillRect(QRectF(ox + w * cx, baseY - 116, 8, 52), QColor("#cbd5e1"));
        }
        // Step 6: BEOL Copper M1-M3 + Vias
        if (s >= 6) {
            // M1
            p.fillRect(QRectF(ox + w * 0.12, baseY - 130, w * 0.14, 14), QColor("#e08b4f"));
            p.fillRect(QRectF(ox + w * 0.34, baseY - 130, w * 0.33, 14), QColor("#e08b4f"));
            p.fillRect(QRectF(ox + w * 0.76, baseY - 130, w * 0.14, 14), QColor("#e08b4f"));
            // Via1 + M2
            p.fillRect(QRectF(ox + w * 0.48, baseY - 146, 8, 16), QColor("#f5c26b"));
            p.fillRect(QRectF(ox + w * 0.20, baseY - 162, w * 0.60, 16), QColor("#e8a05e"));
            // Via2 + thick top power M3
            p.fillRect(QRectF(ox + w * 0.26, baseY - 178, 10, 16), QColor("#f5c26b"));
            p.fillRect(QRectF(ox + w * 0.10, baseY - 198, w * 0.80, 20), QColor("#f2b368"));
        }
        // Step 7: Passivation + Flip-chip Bump
        if (s >= 7) {
            p.fillRect(QRectF(ox, baseY - 210, w, 12), QColor(90, 180, 140, 110));
            p.setBrush(QColor("#d9e3f0"));
            p.setPen(QColor("#7f94b0"));
            p.drawEllipse(QPointF(ox + w * 0.50, baseY - 212), 18, 10);
        }

        QFont bf = font();
        bf.setBold(true);
        p.setFont(bf);
        p.setPen(QColor("#dce6f7"));
        p.drawText(QRectF(r.left() + 14, r.top() + 8, r.width() - 28, 20),
                   QString("%1   [Industry: %2]").arg(kProcessSteps[s].title, kProcessSteps[s].industryEq));
    }

private:
    const int& step_;
};

class PpactRadarCanvas : public QWidget {
public:
    explicit PpactRadarCanvas(const PpactMetrics& m, QWidget* parent = nullptr)
        : QWidget(parent), m_(m) {
        setMinimumSize(320, 260);
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF r = rect().adjusted(8, 8, -8, -8);
        p.fillRect(r, QColor("#12161f"));
        p.setPen(QColor("#2c3548"));
        p.drawRoundedRect(r, 8, 8);

        const QPointF c = r.center();
        const double rad = std::min(r.width(), r.height()) * 0.34;
        const std::array<const char*, 5> labels = {"Power", "Perf", "Area", "Cost", "Traffic"};
        const std::array<double, 5> vals = {m_.scorePower, m_.scorePerf, m_.scoreArea, m_.scoreCost, m_.scoreTraffic};

        // Concentric pentagon rings
        for (int ring = 1; ring <= 4; ++ring) {
            const double rr = rad * ring / 4.0;
            QPolygonF poly;
            for (int i = 0; i < 5; ++i) {
                const double a = -kPi / 2.0 + i * (2.0 * kPi / 5.0);
                poly << QPointF(c.x() + rr * std::cos(a), c.y() + rr * std::sin(a));
            }
            p.setPen(QColor("#2c3850"));
            p.drawPolygon(poly);
        }

        // Spokes + labels
        QPolygonF data;
        for (int i = 0; i < 5; ++i) {
            const double a = -kPi / 2.0 + i * (2.0 * kPi / 5.0);
            const QPointF tip(c.x() + rad * std::cos(a), c.y() + rad * std::sin(a));
            p.setPen(QColor("#384766"));
            p.drawLine(c, tip);
            const QPointF lpos(c.x() + (rad + 26) * std::cos(a), c.y() + (rad + 18) * std::sin(a));
            p.setPen(QColor("#dce6f7"));
            p.drawText(QRectF(lpos.x() - 36, lpos.y() - 10, 72, 20), Qt::AlignCenter,
                       QString("%1 (%2)").arg(labels[i]).arg(int(std::round(vals[i]))));
            const double vr = rad * std::clamp(vals[i], 5.0, 100.0) / 100.0;
            data << QPointF(c.x() + vr * std::cos(a), c.y() + vr * std::sin(a));
        }
        p.setBrush(QColor(64, 210, 255, 75));
        p.setPen(QPen(QColor("#40d2ff"), 2.2));
        p.drawPolygon(data);
    }

private:
    const PpactMetrics& m_;
};

}  // namespace

// ── Core Analytical Physics Solvers ──

DeviceMetrics solveDevicePhysics(const DeviceParams& p) {
    DeviceMetrics m;
    const double vt = kKb * std::max(150.0, p.tempK) / kQ;
    const double na = std::pow(10.0, std::clamp(p.naLog10, 14.5, 19.5));
    const double ni = intrinsicCarrierNi(std::max(150.0, p.tempK));
    m.phiF = vt * std::log(na / std::max(1.0, ni));
    const double toxCm = std::max(0.5, p.toxNm) * 1e-7;
    const double cox = kEpsOx / toxCm;  // F/cm^2
    m.coxUfCm2 = cox * 1e6;
    m.lambdaEffNm = naturalLengthNm(p);

    const double vbs = std::clamp(p.vbs, -2.0, 0.4);
    const double depPot = std::max(0.1, 2.0 * m.phiF - vbs);
    const double wdCm = std::sqrt((2.0 * kEpsSi * depPot) / (kQ * na));
    m.wdMaxNm = wdCm * 1e7;

    // Threshold voltage with body effect + short-channel roll-off & DIBL
    const double qDep = std::sqrt(2.0 * kEpsSi * kQ * na * depPot);
    const double vfb = -0.78;
    const double vthLong = std::clamp(vfb + 2.0 * m.phiF + qDep / cox, 0.15, 0.95);
    const double expTerm = std::exp(-std::max(3.0, p.lgNm) / (2.0 * std::max(1.0, m.lambdaEffNm)));
    const double diblCoeff = std::clamp(1.6 * expTerm, 0.005, 0.45);
    m.diblMvV = diblCoeff * 1000.0;
    const double sceShift = 0.35 * expTerm;
    m.vth = std::max(0.05, vthLong - sceShift - diblCoeff * std::max(0.0, p.vds));

    // Subthreshold swing SS = ln(10)*kT/q * (1 + Cd/Cox) * (1 + short-channel degradation)
    const double cd = (p.arch == DeviceArch::GaaNanosheet || p.arch == DeviceArch::CfetStacked)
                          ? 0.05 * cox
                          : (p.arch == DeviceArch::FinFet ? 0.12 * cox : (kEpsSi / std::max(1e-7, wdCm)));
    const double nFactor = (1.0 + cd / cox) * (1.0 + 0.8 * expTerm);
    m.ssMvDec = std::log(10.0) * vt * 1000.0 * nFactor;

    // Surface potential estimate psi_s(Vgs)
    if (p.vgs < -0.2) m.psiS = p.vgs * 0.25;
    else if (p.vgs < m.vth) m.psiS = (2.0 * m.phiF) * std::clamp((p.vgs + 0.2) / (m.vth + 0.2), 0.0, 1.0);
    else m.psiS = 2.0 * m.phiF + 0.08 * std::log1p(std::max(0.0, (p.vgs - m.vth) / vt));

    // Drain current & small-signal parameters via smooth EKV/velocity-saturation model
    m.idMa = solveDrainCurrentMa(p, p.vgs, p.vds);
    const double dv = 1e-3;
    const double idPg = solveDrainCurrentMa(p, p.vgs + dv, p.vds);
    const double idMg = solveDrainCurrentMa(p, p.vgs - dv, p.vds);
    m.gmMs = std::max(0.0, (idPg - idMg) / (2.0 * dv));
    const double idPd = solveDrainCurrentMa(p, p.vgs, p.vds + dv);
    const double idMd = solveDrainCurrentMa(p, p.vgs, std::max(0.0, p.vds - dv));
    m.gdsMs = std::max(1e-9, (idPd - idMd) / (p.vds > dv ? 2.0 * dv : dv));
    m.gmOverId = m.idMa > 1e-12 ? (m.gmMs / m.idMa) : 0.0;
    m.intrinsicGain = m.gmMs / m.gdsMs;

    const double vov = std::max(0.0, p.vgs - m.vth);
    const double ecL = 1.8e4 * (p.lgNm * 1e-7);  // E_crit * L [V]
    m.vdsat = (vov * ecL) / (vov + ecL + 1e-9);

    if (p.arch == DeviceArch::PnDiode) {
        m.region = p.vds >= 0.55 ? QStringLiteral("Forward Conducting")
                                 : (p.vds > 0.0 ? QStringLiteral("Weak Forward") : QStringLiteral("Reverse Biased"));
    } else if (p.vgs < m.vth - 0.15) {
        m.region = QStringLiteral("Cutoff");
    } else if (p.vgs < m.vth) {
        m.region = QStringLiteral("Subthreshold");
    } else if (p.vds < m.vdsat) {
        m.region = QStringLiteral("Linear / Triode");
    } else if (vov > ecL) {
        m.region = QStringLiteral("Velocity Saturated");
    } else {
        m.region = QStringLiteral("Saturation");
    }
    return m;
}

double solveDrainCurrentMa(const DeviceParams& p, double vgs, double vds) {
    const double vt = kKb * std::max(150.0, p.tempK) / kQ;
    if (p.arch == DeviceArch::PnDiode) {
        const double isMa = 1e-11;
        return isMa * (std::exp(std::clamp(vds / (1.05 * vt), -40.0, 32.0)) - 1.0);
    }
    const double vdsPos = std::max(0.0, vds);
    const double na = std::pow(10.0, std::clamp(p.naLog10, 14.5, 19.5));
    const double ni = intrinsicCarrierNi(std::max(150.0, p.tempK));
    const double phiF = vt * std::log(na / std::max(1.0, ni));
    const double cox = kEpsOx / (std::max(0.5, p.toxNm) * 1e-7);
    const double lam = naturalLengthNm(p);
    const double expTerm = std::exp(-std::max(3.0, p.lgNm) / (2.0 * std::max(1.0, lam)));
    const double depPot = std::max(0.1, 2.0 * phiF - std::clamp(p.vbs, -2.0, 0.4));
    const double vthLong = std::clamp(-0.78 + 2.0 * phiF + std::sqrt(2.0 * kEpsSi * kQ * na * depPot) / cox, 0.15, 0.95);
    const double vth = std::max(0.05, vthLong - 0.35 * expTerm - std::clamp(1.6 * expTerm, 0.005, 0.45) * vdsPos);

    const double wdCm = std::sqrt((2.0 * kEpsSi * depPot) / (kQ * na));
    const double cd = (p.arch == DeviceArch::GaaNanosheet || p.arch == DeviceArch::CfetStacked)
                          ? 0.05 * cox
                          : (p.arch == DeviceArch::FinFet ? 0.12 * cox : (kEpsSi / std::max(1e-7, wdCm)));
    const double n = (1.0 + cd / cox) * (1.0 + 0.8 * expTerm);
    const double mu = archMobilityCm2Vs(p);
    const double wOverL = (p.widthUm * 1000.0) / std::max(3.0, p.lgNm);
    const double archGain = (p.arch == DeviceArch::CfetStacked) ? 1.8 : (p.arch == DeviceArch::GaaNanosheet ? 1.5 : (p.arch == DeviceArch::FinFet ? 1.25 : 1.0));
    const double iSpecA = 2.0 * n * mu * cox * wOverL * archGain * vt * vt;

    // Smooth EKV forward/reverse interpolation with velocity saturation + CLM
    auto log1pExp = [](double x) {
        if (x > 30.0) return x;
        if (x < -30.0) return std::exp(x);
        return std::log1p(std::exp(x));
    };
    const double qf = log1pExp((vgs - vth) / (2.0 * n * vt));
    const double qr = log1pExp((vgs - vth - vdsPos) / (2.0 * n * vt));
    const double ecL = 1.8e4 * (p.lgNm * 1e-7);
    const double vsatDenom = 1.0 + (2.0 * n * vt * qf) / std::max(0.05, ecL);
    const double clm = 1.0 + (0.04 + 0.25 * expTerm) * vdsPos;
    const double idA = iSpecA * ((qf * qf - qr * qr) / vsatDenom) * clm;
    return std::max(0.0, idA * 1e3);  // mA
}

double solveGateCapNorm(const DeviceParams& p, double vgs, bool highFreq) {
    const DeviceMetrics m = solveDevicePhysics(p);
    const double vfb = -0.35;
    if (vgs <= vfb) return 0.96;  // Accumulation ~ Cox
    const double depFrac = std::clamp((vgs - vfb) / std::max(0.15, m.vth - vfb), 0.0, 1.0);
    const double cmin = std::clamp(0.28 + 0.08 * (p.toxNm / 4.0), 0.22, 0.58);
    if (vgs < m.vth) {
        return 0.96 - (0.96 - cmin) * std::sin(depFrac * kPi * 0.5);
    }
    if (highFreq) return cmin;  // Minority carriers cannot follow HF AC signal
    const double invT = 1.0 - std::exp(-(vgs - m.vth) / 0.12);
    return cmin + (0.95 - cmin) * invT;
}

PpactMetrics solveSocPpact(const PpactParams& p) {
    // Node scaling factors: 0=130nm SG13G2, 1=28nm, 2=7nm FinFET, 3=3nm GAA
    static constexpr double kAreaScale[4]  = {12.0, 2.2, 0.45, 0.22};
    static constexpr double kPowerScale[4] = {6.5,  2.0, 0.72, 0.45};
    static constexpr double kWaferUsd[4]   = {1800, 4200, 11500, 19500};
    const int ni = std::clamp(p.nodeIndex, 0, 3);

    const double macs = double(p.npuDim) * double(p.npuDim);
    const double f = std::max(0.05, p.clockGhz);
    const double npuTops = 2.0 * macs * f * 1e-3;
    const double gpuTops = p.gpuCores * 64.0 * f * 1e-3;
    const double cpuTops = p.cpuCores * 8.0 * f * 1e-3;

    PpactMetrics r;
    r.perfTops = npuTops + gpuTops + cpuTops;

    // Area [mm^2] across CPU + NPU + GPU + Audio/Video + Mixed-Signal/IO
    const double baseArea = (p.cpuCores * 1.1 + macs * 0.0045 + p.gpuCores * 1.4 + 2.8) * kAreaScale[ni];
    r.areaMm2 = std::max(1.0, baseArea);

    // Dynamic + leakage power [W]
    const double dynW = (p.cpuCores * 0.35 + macs * 0.0012 + p.gpuCores * 0.55 + 0.3) * kPowerScale[ni] * f * f;
    const double leakW = r.areaMm2 * 0.015 * (ni >= 2 ? 1.4 : 0.7);
    r.powerW = dynW + leakW;

    // Die cost via Murphy yield model on 300mm wafer (usable ~62,000 mm^2)
    const double d0 = 0.0009;  // defects/mm^2
    const double yield = std::pow((1.0 - std::exp(-r.areaMm2 * d0)) / std::max(1e-6, r.areaMm2 * d0), 2.0);
    const double grossDies = std::max(1.0, 62000.0 / r.areaMm2);
    r.costUsd = kWaferUsd[ni] / std::max(1.0, grossDies * yield);

    // Unified memory traffic pressure: NPU + GPU + Video bandwidth demand vs memBwGbs
    const double demandGbs = (npuTops * 18.0 + gpuTops * 24.0 + p.cpuCores * 3.5 + 4.0);
    r.trafficUtilPct = std::min(200.0, 100.0 * demandGbs / std::max(1.0, p.memBwGbs));

    // Normalized 0..100 radar scores
    r.scorePower = std::clamp(100.0 / (1.0 + r.powerW / 12.0), 5.0, 100.0);
    r.scorePerf = std::clamp(22.0 * std::log2(1.0 + r.perfTops * 2.0), 5.0, 100.0);
    r.scoreArea = std::clamp(100.0 / (1.0 + r.areaMm2 / 45.0), 5.0, 100.0);
    r.scoreCost = std::clamp(100.0 / (1.0 + r.costUsd / 25.0), 5.0, 100.0);
    r.scoreTraffic = std::clamp(115.0 - r.trafficUtilPct * 0.85, 5.0, 100.0);

    if (r.trafficUtilPct > 85.0) r.bottleneck = QStringLiteral("Memory-Bound (increase unified memory BW or on-chip SRAM)");
    else if (r.powerW > 20.0)    r.bottleneck = QStringLiteral("Thermal / Power-Bound (lower clock or shrink node)");
    else if (r.areaMm2 > 120.0)  r.bottleneck = QStringLiteral("Die-Area / Yield-Bound (reduce macro area or shrink node)");
    else                         r.bottleneck = QStringLiteral("Balanced Heterogeneous SoC");
    return r;
}

// ── Main Interactive Widget ──

PhysicsVisualizerWidget::PhysicsVisualizerWidget(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("Semiconductor Device and Process Physics Visualizer"));
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(10, 10, 10, 10);
    root->setSpacing(8);

    // Top control bar for device parameters
    auto* ctrlBox = new QGroupBox(QStringLiteral("Device Architecture && Bias"), this);
    auto* grid = new QGridLayout(ctrlBox);
    archBox_ = new QComboBox(ctrlBox);
    archBox_->addItems({
        QStringLiteral("Planar Bulk MOSFET (130nm / 180nm)"),
        QStringLiteral("Tri-Gate FinFET (14nm - 5nm)"),
        QStringLiteral("GAA Nanosheet (3nm - 2nm)"),
        QStringLiteral("CFET Stacked n/pMOS (<2nm)"),
        QStringLiteral("PN Junction Diode")
    });
    vgsSpin_ = new QDoubleSpinBox(ctrlBox); vgsSpin_->setDecimals(3); vgsSpin_->setRange(-1.8, 3.3); vgsSpin_->setSingleStep(0.05); vgsSpin_->setValue(dev_.vgs); vgsSpin_->setSuffix(" V");
    vdsSpin_ = new QDoubleSpinBox(ctrlBox); vdsSpin_->setDecimals(3); vdsSpin_->setRange(-1.8, 3.3); vdsSpin_->setSingleStep(0.05); vdsSpin_->setValue(dev_.vds); vdsSpin_->setSuffix(" V");
    vbsSpin_ = new QDoubleSpinBox(ctrlBox); vbsSpin_->setDecimals(3); vbsSpin_->setRange(-1.8, 1.8); vbsSpin_->setSingleStep(0.1);  vbsSpin_->setValue(dev_.vbs); vbsSpin_->setSuffix(" V");
    lgSpin_  = new QDoubleSpinBox(ctrlBox); lgSpin_->setRange(5.0, 500.0); lgSpin_->setSingleStep(5.0);  lgSpin_->setValue(dev_.lgNm); lgSpin_->setSuffix(" nm");
    toxSpin_ = new QDoubleSpinBox(ctrlBox); toxSpin_->setRange(0.7, 12.0); toxSpin_->setSingleStep(0.2); toxSpin_->setValue(dev_.toxNm); toxSpin_->setSuffix(" nm");
    naSpin_  = new QDoubleSpinBox(ctrlBox); naSpin_->setRange(15.0, 19.0); naSpin_->setSingleStep(0.1);  naSpin_->setValue(dev_.naLog10); naSpin_->setPrefix("1e");
    tempSpin_= new QDoubleSpinBox(ctrlBox); tempSpin_->setRange(220.0, 420.0); tempSpin_->setSingleStep(10.0); tempSpin_->setValue(dev_.tempK); tempSpin_->setSuffix(" K");

    grid->addWidget(new QLabel("Arch:"), 0, 0); grid->addWidget(archBox_, 0, 1, 1, 3);
    grid->addWidget(new QLabel("Vgs:"),  0, 4); grid->addWidget(vgsSpin_, 0, 5);
    grid->addWidget(new QLabel("Vds:"),  0, 6); grid->addWidget(vdsSpin_, 0, 7);
    grid->addWidget(new QLabel("Lg:"),   1, 0); grid->addWidget(lgSpin_,  1, 1);
    grid->addWidget(new QLabel("tox:"),  1, 2); grid->addWidget(toxSpin_, 1, 3);
    grid->addWidget(new QLabel("Na:"),   1, 4); grid->addWidget(naSpin_,  1, 5);
    grid->addWidget(new QLabel("Vbs/T:"),1, 6);
    auto* vbtRow = new QHBoxLayout;
    vbtRow->setSpacing(4);
    vbtRow->addWidget(vbsSpin_);
    vbtRow->addWidget(tempSpin_);
    grid->addLayout(vbtRow, 1, 7);
    auto* liveOpBtn = new QPushButton("Load Active .op", ctrlBox);
    liveOpBtn->setProperty("api", "ui_physics_visualizer");
    connect(liveOpBtn, &QPushButton::clicked, this, [this] { emit requestActiveOp(); });
    grid->addWidget(liveOpBtn, 0, 8);
    auto* clearLiveBtn = new QPushButton("Analytical", ctrlBox);
    clearLiveBtn->setProperty("api", "ui_physics_visualizer");
    connect(clearLiveBtn, &QPushButton::clicked, this, [this] { clearLiveOverlays(); });
    grid->addWidget(clearLiveBtn, 1, 8);
    root->addWidget(ctrlBox);

    metricsLabel_ = new QLabel(this);
    metricsLabel_->setWordWrap(true);
    metricsLabel_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    root->addWidget(metricsLabel_);

    // 5 interactive visualization tabs
    tabs_ = new QTabWidget(this);
    crossCanvas_ = new CrossSectionCanvas(dev_, metrics_, tabs_);
    bandCanvas_  = new BandDiagramCanvas(dev_, metrics_, tabs_);
    ivCanvas_    = new IvCvCanvas(dev_, metrics_, tabs_);
    tabs_->addTab(crossCanvas_, QStringLiteral("Device Cross-Section"));
    tabs_->addTab(bandCanvas_,  QStringLiteral("Energy Bands && DIBL"));
    tabs_->addTab(ivCanvas_,    QStringLiteral("I-V, gm/Id && C-V"));

    // Tab 4: 8-step CMOS Fabrication Process Flow
    auto* procTab = new QWidget(tabs_);
    auto* procLay = new QVBoxLayout(procTab);
    processCanvas_ = new ProcessStackCanvas(processStep_, procTab);
    procLay->addWidget(processCanvas_, 1);
    auto* stepRow = new QHBoxLayout;
    processSlider_ = new QSlider(Qt::Horizontal, procTab);
    processSlider_->setRange(0, 7);
    processSlider_->setValue(processStep_);
    stepRow->addWidget(new QLabel("Fab Step (1-8):"));
    stepRow->addWidget(processSlider_, 1);
    procLay->addLayout(stepRow);
    processDesc_ = new QLabel(procTab);
    processDesc_->setWordWrap(true);
    procLay->addWidget(processDesc_);
    tabs_->addTab(procTab, QStringLiteral("Fab Process Stackup"));

    // Tab 5: SoC Architecture PPACT Radar Explorer
    auto* ppactTab = new QWidget(tabs_);
    auto* ppactLay = new QHBoxLayout(ppactTab);
    auto* ppactFormBox = new QWidget(ppactTab);
    auto* pf = new QFormLayout(ppactFormBox);
    nodeBox_ = new QComboBox(ppactFormBox);
    nodeBox_->addItems({"130nm SG13G2 (Open PDK)", "28nm Planar CMOS", "7nm FinFET", "3nm GAA Nanosheet"});
    cpuSpin_ = new QSpinBox(ppactFormBox); cpuSpin_->setRange(1, 16); cpuSpin_->setValue(ppact_.cpuCores);
    npuSpin_ = new QSpinBox(ppactFormBox); npuSpin_->setRange(4, 64); npuSpin_->setSingleStep(4); npuSpin_->setValue(ppact_.npuDim);
    gpuSpin_ = new QSpinBox(ppactFormBox); gpuSpin_->setRange(1, 16); gpuSpin_->setValue(ppact_.gpuCores);
    clkSpin_ = new QDoubleSpinBox(ppactFormBox); clkSpin_->setRange(0.1, 4.0); clkSpin_->setSingleStep(0.1); clkSpin_->setValue(ppact_.clockGhz); clkSpin_->setSuffix(" GHz");
    bwSpin_  = new QDoubleSpinBox(ppactFormBox); bwSpin_->setRange(4.0, 400.0); bwSpin_->setSingleStep(8.0); bwSpin_->setValue(ppact_.memBwGbs); bwSpin_->setSuffix(" GB/s");
    pf->addRow("Process Node:", nodeBox_);
    pf->addRow("CPU Cores:", cpuSpin_);
    pf->addRow("NPU Array (NxN):", npuSpin_);
    pf->addRow("GPU Shader Cores:", gpuSpin_);
    pf->addRow("Clock Freq:", clkSpin_);
    pf->addRow("Unified Mem BW:", bwSpin_);
    auto* loadFlowBtn = new QPushButton("Load Latest PnR Flow Report", ppactFormBox);
    loadFlowBtn->setProperty("api", "ui_physics_visualizer");
    connect(loadFlowBtn, &QPushButton::clicked, this, [this] { emit requestLatestFlowReport(); });
    pf->addRow(loadFlowBtn);
    ppactSummary_ = new QLabel(ppactFormBox);
    ppactSummary_->setWordWrap(true);
    pf->addRow(ppactSummary_);
    ppactCanvas_ = new PpactRadarCanvas(ppactMetrics_, ppactTab);
    ppactLay->addWidget(ppactFormBox, 1);
    ppactLay->addWidget(ppactCanvas_, 1);
    tabs_->addTab(ppactTab, QStringLiteral("SoC PPACT Explorer"));

    root->addWidget(tabs_, 1);

    // Wire signals
    auto connectDev = [this]() { updatePhysics(); };
    connect(archBox_, &QComboBox::currentIndexChanged, this, [this](int idx) {
        dev_.arch = static_cast<DeviceArch>(std::clamp(idx, 0, 4));
        if (dev_.arch == DeviceArch::FinFet && dev_.lgNm > 40.0) lgSpin_->setValue(14.0);
        else if (dev_.arch == DeviceArch::GaaNanosheet && dev_.lgNm > 20.0) lgSpin_->setValue(10.0);
        else if (dev_.arch == DeviceArch::CfetStacked && dev_.lgNm > 16.0) lgSpin_->setValue(8.0);
        updatePhysics();
    });
    for (QDoubleSpinBox* s : {vgsSpin_, vdsSpin_, vbsSpin_, lgSpin_, toxSpin_, naSpin_, tempSpin_})
        connect(s, &QDoubleSpinBox::valueChanged, this, connectDev);
    connect(processSlider_, &QSlider::valueChanged, this, [this](int v) {
        processStep_ = std::clamp(v, 0, 7);
        processDesc_->setText(QString::fromLatin1(kProcessSteps[processStep_].summary));
        processCanvas_->update();
        emit stateChanged();
    });
    connect(tabs_, &QTabWidget::currentChanged, this, [this](int) { emit stateChanged(); });
    connect(nodeBox_, &QComboBox::currentIndexChanged, this, [this](int) { updatePpact(); });
    for (QSpinBox* s : {cpuSpin_, npuSpin_, gpuSpin_})
        connect(s, &QSpinBox::valueChanged, this, [this](int) { updatePpact(); });
    for (QDoubleSpinBox* s : {clkSpin_, bwSpin_})
        connect(s, &QDoubleSpinBox::valueChanged, this, [this](double) { updatePpact(); });

    processDesc_->setText(QString::fromLatin1(kProcessSteps[processStep_].summary));
    updatePhysics();
    updatePpact();
}

void PhysicsVisualizerWidget::setDeviceArch(DeviceArch arch) {
    archBox_->setCurrentIndex(static_cast<int>(arch));
}

void PhysicsVisualizerWidget::setBias(double vgs, double vds, double vbs) {
    vgsSpin_->setValue(vgs);
    vdsSpin_->setValue(vds);
    vbsSpin_->setValue(vbs);
}

void PhysicsVisualizerWidget::setGeometry(double lgNm, double toxNm, double naLog10, double tempK) {
    lgSpin_->setValue(lgNm);
    toxSpin_->setValue(toxNm);
    naSpin_->setValue(naLog10);
    tempSpin_->setValue(tempK);
}

void PhysicsVisualizerWidget::setProcessStep(int stepIndex) {
    processSlider_->setValue(std::clamp(stepIndex, 0, 7));
}

void PhysicsVisualizerWidget::setTab(int tabIndex) {
    tabs_->setCurrentIndex(std::clamp(tabIndex, 0, tabs_->count() - 1));
}

void PhysicsVisualizerWidget::setPpact(const PpactParams& p) {
    liveFlowBanner_.clear();
    nodeBox_->setCurrentIndex(std::clamp(p.nodeIndex, 0, 3));
    cpuSpin_->setValue(p.cpuCores);
    npuSpin_->setValue(p.npuDim);
    gpuSpin_->setValue(p.gpuCores);
    clkSpin_->setValue(p.clockGhz);
    bwSpin_->setValue(p.memBwGbs);
}

void PhysicsVisualizerWidget::applyOperatingPoint(const QJsonObject& mosOp, const QString& sourceLabel) {
    if (mosOp.isEmpty()) return;
    const double vgs = std::abs(mosOp.value("vgs").toDouble(dev_.vgs));
    const double vds = std::abs(mosOp.value("vds").toDouble(dev_.vds));
    const double vbs = mosOp.value("vbs").toDouble(dev_.vbs);
    const bool hasVth = mosOp.contains("vth");
    const bool hasVdsat = mosOp.contains("vdsat");
    const bool hasId = mosOp.contains("id");
    const bool hasGm = mosOp.contains("gm");
    const bool hasGds = mosOp.contains("gds");
    const double vth = std::abs(mosOp.value("vth").toDouble(0.0));
    const double vdsat = std::abs(mosOp.value("vdsat").toDouble(0.0));
    const double idMa = std::abs(mosOp.value("id").toDouble(0.0)) * 1e3;
    const double gmMs = std::abs(mosOp.value("gm").toDouble(0.0)) * 1e3;
    const double gdsMs = std::abs(mosOp.value("gds").toDouble(0.0)) * 1e3;
    const double gmId = mosOp.contains("gm_id")
                            ? std::abs(mosOp.value("gm_id").toDouble())
                            : (idMa > 1e-12 ? gmMs / idMa : 0.0);
    const QString name = mosOp.value("name").toString("M1");
    const QString cell = mosOp.value("cell").toString("mos");
    const QString reg = mosOp.value("region").toString("saturation");
    {
        QSignalBlocker b1(vgsSpin_), b2(vdsSpin_), b3(vbsSpin_);
        vgsSpin_->setValue(std::clamp(vgs, -1.8, 3.3));
        vdsSpin_->setValue(std::clamp(vds, -1.8, 3.3));
        vbsSpin_->setValue(std::clamp(vbs, -1.8, 1.8));
    }
    dev_.vgs = vgs;
    dev_.vds = vds;
    dev_.vbs = vbs;
    metrics_ = solveDevicePhysics(dev_);
    // Display exact simulator .op quantities verbatim whenever present
    if (hasVth) metrics_.vth = vth;
    if (hasVdsat) metrics_.vdsat = vdsat;
    if (hasId) metrics_.idMa = idMa;
    if (hasGm) metrics_.gmMs = gmMs;
    if (hasGds && gdsMs > 1e-15) {
        metrics_.gdsMs = gdsMs;
        metrics_.intrinsicGain = metrics_.gmMs / gdsMs;
    }
    if (hasGm && hasId && idMa > 1e-12) metrics_.gmOverId = gmId;
    if (!reg.isEmpty()) metrics_.region = reg;
    const QString src = sourceLabel.isEmpty() ? QStringLiteral("TreeSPICE .op") : sourceLabel;
    liveOpBanner_ = QStringLiteral("[%1: %2 (%3)] ").arg(src, name, cell);
    metricsLabel_->setText(
        QString("<b>%1</b><b>Vth:</b> %2 V  |  <b>Vdsat:</b> %3 V  |  <b>Id:</b> %4 mA  |  <b>gm:</b> %5 mS  |  "
                "<b>gm/Id:</b> %6 V⁻¹  |  <b>gm·ro:</b> %7  |  <b>Region:</b> %8")
            .arg(liveOpBanner_)
            .arg(metrics_.vth, 0, 'f', 3)
            .arg(metrics_.vdsat, 0, 'f', 3)
            .arg(metrics_.idMa, 0, 'f', 4)
            .arg(metrics_.gmMs, 0, 'f', 3)
            .arg(metrics_.gmOverId, 0, 'f', 1)
            .arg(metrics_.intrinsicGain, 0, 'f', 1)
            .arg(metrics_.region));
    crossCanvas_->update();
    bandCanvas_->update();
    ivCanvas_->update();
    emit stateChanged();
}

void PhysicsVisualizerWidget::applyFlowReport(const QJsonObject& report, const QString& sourceLabel) {
    if (report.isEmpty()) return;
    // Extract real silicon metrics from OpenVLSI flow_report JSON (either top-level or nested stage objects)
    auto findNum = [&](const QStringList& keys, double fallback) -> double {
        for (const QString& k : keys) {
            if (report.contains(k) && report.value(k).isDouble()) return report.value(k).toDouble();
        }
        for (auto it = report.begin(); it != report.end(); ++it) {
            if (!it.value().isObject()) continue;
            const QJsonObject sub = it.value().toObject();
            for (const QString& k : keys) {
                if (sub.contains(k) && sub.value(k).isDouble()) return sub.value(k).toDouble();
            }
        }
        return fallback;
    };
    const double areaUm2 = findNum({"area_um2", "die_area_um2", "area"}, 0.0);
    const double areaMm2 = report.contains("area_mm2") ? report.value("area_mm2").toDouble()
                         : (areaUm2 > 0.0 ? areaUm2 * 1e-6 : ppactMetrics_.areaMm2);
    const double powerW = findNum({"power", "power_w", "total_power_w"}, ppactMetrics_.powerW);
    const double wnsNs = findNum({"wns", "wns_ns", "slack"}, 0.0);
    const double periodNs = findNum({"clock_period_ns", "period_ns"}, 1.0 / std::max(0.1, ppact_.clockGhz));
    const double fGhz = periodNs > 0.0 ? (1.0 / std::max(0.05, periodNs - std::min(0.0, wnsNs))) : ppact_.clockGhz;
    const double instances = findNum({"instances", "cell_count"}, 0.0);
    const double util = findNum({"utilization"}, 0.5);

    ppactMetrics_.areaMm2 = std::max(0.0001, areaMm2);
    ppactMetrics_.powerW = std::max(0.0001, powerW);
    ppactMetrics_.perfTops = std::max(0.01, fGhz * std::max(1.0, instances / 1000.0) * 0.01);
    ppactMetrics_.costUsd = std::max(0.05, ppactMetrics_.areaMm2 * 0.18 + 0.12);
    ppactMetrics_.trafficUtilPct = std::clamp(util * 100.0, 5.0, 100.0);
    ppactMetrics_.scorePower = std::clamp(100.0 - ppactMetrics_.powerW * 3.5, 10.0, 100.0);
    ppactMetrics_.scorePerf = std::clamp(fGhz * 35.0, 10.0, 100.0);
    ppactMetrics_.scoreArea = std::clamp(100.0 - std::log10(std::max(0.01, ppactMetrics_.areaMm2) * 100.0) * 18.0, 10.0, 100.0);
    ppactMetrics_.scoreCost = std::clamp(100.0 - ppactMetrics_.costUsd * 2.0, 10.0, 100.0);
    ppactMetrics_.scoreTraffic = std::clamp(100.0 - std::abs(ppactMetrics_.trafficUtilPct - 65.0), 10.0, 100.0);
    ppactMetrics_.bottleneck = (wnsNs < 0.0)
        ? QStringLiteral("Timing Violation (WNS=%1 ns)").arg(wnsNs, 0, 'f', 3)
        : QStringLiteral("Timing Clean (WNS=%1 ns)").arg(wnsNs, 0, 'f', 3);
    liveFlowBanner_ = sourceLabel.isEmpty() ? QStringLiteral("Live PnR flow_report") : sourceLabel;
    ppactSummary_->setText(
        QString("<b>Source:</b> %1<br><b>Power:</b> %2 W<br><b>Die Area:</b> %3 mm²<br>"
                "<b>Eff. Freq:</b> %4 GHz (WNS %5 ns)<br><b>Cells:</b> %6 | <b>Util:</b> %7%<br><b>Status:</b> %8")
            .arg(liveFlowBanner_)
            .arg(ppactMetrics_.powerW, 0, 'g', 4)
            .arg(ppactMetrics_.areaMm2, 0, 'g', 4)
            .arg(fGhz, 0, 'f', 3).arg(wnsNs, 0, 'f', 3)
            .arg(static_cast<int>(instances)).arg(ppactMetrics_.trafficUtilPct, 0, 'f', 1)
            .arg(ppactMetrics_.bottleneck));
    ppactCanvas_->update();
    emit stateChanged();
}

void PhysicsVisualizerWidget::clearLiveOverlays() {
    liveOpBanner_.clear();
    liveFlowBanner_.clear();
    updatePhysics();
    updatePpact();
}

int PhysicsVisualizerWidget::currentTab() const {
    return tabs_ ? tabs_->currentIndex() : 0;
}

void PhysicsVisualizerWidget::updatePhysics() {
    dev_.vgs = vgsSpin_->value();
    dev_.vds = vdsSpin_->value();
    dev_.vbs = vbsSpin_->value();
    dev_.lgNm = lgSpin_->value();
    dev_.toxNm = toxSpin_->value();
    dev_.naLog10 = naSpin_->value();
    dev_.tempK = tempSpin_->value();

    metrics_ = solveDevicePhysics(dev_);
    metricsLabel_->setText(
        QString("<b>Vth:</b> %1 V  |  <b>Vdsat:</b> %2 V  |  <b>Id:</b> %3 mA  |  <b>gm:</b> %4 mS  |  "
                "<b>gm/Id:</b> %5 V⁻¹  |  <b>gm·ro:</b> %6  |  <b>SS:</b> %7 mV/dec  |  <b>DIBL:</b> %8 mV/V  |  "
                "<b>Region:</b> %9")
            .arg(metrics_.vth, 0, 'f', 3)
            .arg(metrics_.vdsat, 0, 'f', 3)
            .arg(metrics_.idMa, 0, 'f', 4)
            .arg(metrics_.gmMs, 0, 'f', 3)
            .arg(metrics_.gmOverId, 0, 'f', 1)
            .arg(metrics_.intrinsicGain, 0, 'f', 1)
            .arg(metrics_.ssMvDec, 0, 'f', 1)
            .arg(metrics_.diblMvV, 0, 'f', 1)
            .arg(metrics_.region));
    crossCanvas_->update();
    bandCanvas_->update();
    ivCanvas_->update();
    emit stateChanged();
}

void PhysicsVisualizerWidget::updatePpact() {
    ppact_.nodeIndex = nodeBox_->currentIndex();
    ppact_.cpuCores = cpuSpin_->value();
    ppact_.npuDim = npuSpin_->value();
    ppact_.gpuCores = gpuSpin_->value();
    ppact_.clockGhz = clkSpin_->value();
    ppact_.memBwGbs = bwSpin_->value();

    ppactMetrics_ = solveSocPpact(ppact_);
    ppactSummary_->setText(
        QString("<b>Power:</b> %1 W<br><b>Peak Compute:</b> %2 TOPS<br><b>Die Area:</b> %3 mm²<br>"
                "<b>Est. Die Cost:</b> $%4<br><b>Mem Traffic:</b> %5%<br><b>Status:</b> %6")
            .arg(ppactMetrics_.powerW, 0, 'f', 2)
            .arg(ppactMetrics_.perfTops, 0, 'f', 2)
            .arg(ppactMetrics_.areaMm2, 0, 'f', 1)
            .arg(ppactMetrics_.costUsd, 0, 'f', 2)
            .arg(ppactMetrics_.trafficUtilPct, 0, 'f', 0)
            .arg(ppactMetrics_.bottleneck));
    ppactCanvas_->update();
    emit stateChanged();
}

QJsonObject PhysicsVisualizerWidget::stateJson() const {
    return QJsonObject{
        {"arch", archName(dev_.arch)},
        {"archIndex", static_cast<int>(dev_.arch)},
        {"tab", currentTab()},
        {"vgs", dev_.vgs},
        {"vds", dev_.vds},
        {"vbs", dev_.vbs},
        {"lgNm", dev_.lgNm},
        {"toxNm", dev_.toxNm},
        {"naLog10", dev_.naLog10},
        {"tempK", dev_.tempK},
        {"vth", metrics_.vth},
        {"vdsat", metrics_.vdsat},
        {"idMa", metrics_.idMa},
        {"gmMs", metrics_.gmMs},
        {"gmOverId", metrics_.gmOverId},
        {"intrinsicGain", metrics_.intrinsicGain},
        {"ssMvDec", metrics_.ssMvDec},
        {"diblMvV", metrics_.diblMvV},
        {"wdMaxNm", metrics_.wdMaxNm},
        {"lambdaEffNm", metrics_.lambdaEffNm},
        {"region", metrics_.region},
        {"processStep", processStep_},
        {"liveOpSource", liveOpBanner_},
        {"liveFlowSource", liveFlowBanner_},
        {"ppact", QJsonObject{
            {"powerW", ppactMetrics_.powerW},
            {"perfTops", ppactMetrics_.perfTops},
            {"areaMm2", ppactMetrics_.areaMm2},
            {"costUsd", ppactMetrics_.costUsd},
            {"trafficUtilPct", ppactMetrics_.trafficUtilPct},
            {"bottleneck", ppactMetrics_.bottleneck}
        }}
    };
}

}  // namespace app
