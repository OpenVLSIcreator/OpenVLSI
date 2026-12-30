#pragma once
// Simulation profiler hotspot analyzer (P2 gap V3):
// ranks simulation stages/instances/evals by inclusive/exclusive CPU time and call count, computing % share.
#include <QJsonObject>
#include <QList>
#include <QString>

namespace sim {

struct ProfileBucket {
    QString scope;
    double timeMs = 0.0;
    int calls = 0;
    double sharePct = 0.0;
};

struct ProfileSummary {
    double totalMs = 0.0;
    QList<ProfileBucket> hotspots;  // sorted descending by timeMs
    QJsonObject toJson() const;
};

ProfileSummary summarizeProfile(const QList<ProfileBucket>& buckets);

}  // namespace sim
