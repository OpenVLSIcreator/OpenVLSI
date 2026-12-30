#include "sim/profiler.h"

#include <QJsonArray>
#include <algorithm>

namespace sim {

QJsonObject ProfileSummary::toJson() const {
    QJsonArray arr;
    for (const ProfileBucket& b : hotspots) {
        arr.append(QJsonObject{{"scope", b.scope}, {"timeMs", b.timeMs}, {"calls", b.calls}, {"sharePct", b.sharePct}});
    }
    return QJsonObject{{"totalMs", totalMs}, {"hotspots", arr}};
}

ProfileSummary summarizeProfile(const QList<ProfileBucket>& buckets) {
    ProfileSummary s;
    for (const ProfileBucket& b : buckets) {
        if (b.timeMs > 0.0) s.totalMs += b.timeMs;
    }
    s.hotspots = buckets;
    for (ProfileBucket& b : s.hotspots) {
        b.sharePct = s.totalMs > 0.0 ? (100.0 * std::max(0.0, b.timeMs) / s.totalMs) : 0.0;
    }
    std::sort(s.hotspots.begin(), s.hotspots.end(), [](const ProfileBucket& a, const ProfileBucket& b) {
        return a.timeMs > b.timeMs;
    });
    return s;
}

}  // namespace sim
