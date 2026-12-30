#include "flow/cdc_checker.h"

namespace flow {

QJsonObject CdcFinding::toJson() const {
    return QJsonObject{{"crossingId", crossingId}, {"rule", rule}, {"severity", severity}, {"detail", detail}};
}

QList<CdcFinding> checkCrossings(const QList<DomainCrossing>& crossings, int minSyncStages) {
    QList<CdcFinding> out;
    for (const DomainCrossing& c : crossings) {
        if (c.srcDomain == c.dstDomain && c.kind != "rdc") continue;
        if (c.kind == "rdc" && c.asyncResetUnaligned) {
            out.append({c.id, "async_rdc", "error",
                        QStringLiteral("Async reset crossing %1 -> %2 on '%3' lacks reset synchronizer.")
                            .arg(c.srcDomain, c.dstDomain, c.signal)});
            continue;
        }
        if (!c.hasFifoOrHandshake && c.syncFlopStages < minSyncStages) {
            out.append({c.id, "unsynchronized", "error",
                        QStringLiteral("Signal '%1' (%2 -> %3) has %4 sync flop(s); require >= %5.")
                            .arg(c.signal, c.srcDomain, c.dstDomain).arg(c.syncFlopStages).arg(minSyncStages)});
        }
        if (c.hasComboBeforeSync) {
            out.append({c.id, "combo_before_sync", "warning",
                        QStringLiteral("Combinational logic precedes synchronizer on '%1' (glitch risk).").arg(c.signal)});
        }
        if (c.fanoutReconverges) {
            out.append({c.id, "reconvergence", "warning",
                        QStringLiteral("Synchronized bits on '%1' reconverge in '%2' (coherency risk).").arg(c.signal, c.dstDomain)});
        }
    }
    return out;
}

}  // namespace flow
