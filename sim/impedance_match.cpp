#include "sim/impedance_match.h"

#include <cmath>

namespace sim {

QJsonObject MatchSolution::toJson() const {
    return QJsonObject{
        {"valid", valid}, {"topology", topology},
        {"qFactor", qFactor}, {"lHenry", lHenry}, {"cFarad", cFarad}, {"note", note},
    };
}

QList<MatchSolution> synthesizeLMatch(double rsOhm, double rlOhm, double freqHz) {
    if (!std::isfinite(rsOhm) || !std::isfinite(rlOhm) || !std::isfinite(freqHz) ||
        rsOhm <= 0.0 || rlOhm <= 0.0 || freqHz <= 0.0) {
        return {};
    }
    if (std::fabs(rsOhm - rlOhm) < 1e-12 * std::max(rsOhm, rlOhm)) {
        return {{true, "direct", 0.0, 0.0, 0.0, "Source and load are already matched."}};
    }
    constexpr double kTwoPi = 6.28318530717958647692;
    const double omega = kTwoPi * freqHz;
    const bool stepUp = rlOhm > rsOhm;
    const double rHi = stepUp ? rlOhm : rsOhm;
    const double rLo = stepUp ? rsOhm : rlOhm;
    const double q = std::sqrt(rHi / rLo - 1.0);
    const double xSeries = q * rLo;
    const double xShunt = rHi / q;

    const double lSer = xSeries / omega;
    const double cShunt = 1.0 / (omega * xShunt);
    const double lShunt = xShunt / omega;
    const double cSer = 1.0 / (omega * xSeries);

    QList<MatchSolution> out;
    out.append({true, stepUp ? "series_L_shunt_C" : "shunt_C_series_L", q, lSer, cShunt, "Low-pass L-section match"});
    out.append({true, stepUp ? "series_C_shunt_L" : "shunt_L_series_C", q, lShunt, cSer, "High-pass L-section match"});
    return out;
}

}  // namespace sim
