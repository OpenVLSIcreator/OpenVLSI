#pragma once
// Structural CDC / RDC crossing checker (P2 gap C17):
// classifies clock-domain and reset-domain crossings (2-FF sync, FIFO, reset-sync, unsynchronized, reconvergence,
// combo-before-sync) and produces structured findings consumable directly by IssueBrowser (L7).
#include <QJsonObject>
#include <QList>
#include <QString>

namespace flow {

struct DomainCrossing {
    QString id;
    QString srcDomain;
    QString dstDomain;
    QString signal;
    QString kind;        // "cdc" | "rdc"
    int syncFlopStages = 0;
    bool hasComboBeforeSync = false;
    bool hasFifoOrHandshake = false;
    bool fanoutReconverges = false;
    bool asyncResetUnaligned = false;
};

struct CdcFinding {
    QString crossingId;
    QString rule;       // "unsynchronized" | "combo_before_sync" | "reconvergence" | "async_rdc"
    QString severity;   // "error" | "warning"
    QString detail;
    QJsonObject toJson() const;
};

QList<CdcFinding> checkCrossings(const QList<DomainCrossing>& crossings, int minSyncStages = 2);

}  // namespace flow
