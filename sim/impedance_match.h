#pragma once
// Impedance matching-network synthesis (P2 gap C14):
// exact L-section conjugate match solver (series-L/shunt-C or shunt-L/series-C topologies) at frequency f0
// for resistive source/load impedances (Rs, Rl), returning Q factor, reactance, L (H), and C (F).
#include <QJsonObject>
#include <QList>
#include <QString>

namespace sim {

struct MatchSolution {
    bool valid = false;
    QString topology;   // "series_L_shunt_C" | "shunt_C_series_L" | "series_C_shunt_L" | "shunt_L_series_C"
    double qFactor = 0.0;
    double lHenry = 0.0;
    double cFarad = 0.0;
    QString note;

    QJsonObject toJson() const;
};

// Synthesizes low-pass and high-pass L-section matches between Rs and Rl at freqHz. Fails closed on invalid inputs.
QList<MatchSolution> synthesizeLMatch(double rsOhm, double rlOhm, double freqHz);

}  // namespace sim
