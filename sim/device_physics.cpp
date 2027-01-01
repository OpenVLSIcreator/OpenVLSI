#include "sim/device_physics.h"

#include <algorithm>
#include <cmath>

namespace sim {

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

}  // namespace

const std::array<ProcessStepInfo, 8> kProcessSteps = {{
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

QJsonObject deviceJson(const DeviceParams& p, const DeviceMetrics& m) {
    return {{"arch", archName(p.arch)}, {"archIndex", static_cast<int>(p.arch)}, {"vgs", p.vgs}, {"vds", p.vds}, {"vbs", p.vbs}, {"lgNm", p.lgNm}, {"toxNm", p.toxNm}, {"naLog10", p.naLog10}, {"tempK", p.tempK},
            {"vth", m.vth}, {"vdsat", m.vdsat}, {"idMa", m.idMa}, {"gmMs", m.gmMs}, {"gmOverId", m.gmOverId}, {"intrinsicGain", m.intrinsicGain}, {"ssMvDec", m.ssMvDec}, {"diblMvV", m.diblMvV},
            {"wdMaxNm", m.wdMaxNm}, {"lambdaEffNm", m.lambdaEffNm}, {"phiF", m.phiF}, {"psiS", m.psiS}, {"region", m.region}};
}
QJsonObject ppactJson(const PpactMetrics& m) {
    return {{"powerW", m.powerW}, {"perfTops", m.perfTops}, {"areaMm2", m.areaMm2}, {"costUsd", m.costUsd}, {"trafficUtilPct", m.trafficUtilPct}, {"bottleneck", m.bottleneck},
            {"scores", QJsonObject{{"power", m.scorePower}, {"speed", m.scorePerf}, {"area", m.scoreArea}, {"cost", m.scoreCost}, {"traffic", m.scoreTraffic}}}};
}

}  // namespace sim
