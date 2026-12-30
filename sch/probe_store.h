#pragma once
// Dynamic pull vs persistent push schematic probes (P2 gap C13):
// pull probe updates a single transient preview trace on hover/selection without touching saved outputs;
// push probe pins expressions into a persistent list that auto-replots after re-simulation.
#include <QJsonObject>
#include <QList>
#include <QString>

namespace sch {

struct ProbeEntry {
    QString id;
    QString expression;
    QString netOrPin;
    bool autoReplot = true;
};

class ProbeStore {
public:
    // Dynamic pull probe: replaces the single temporary preview without mutating persistent push probes.
    void setPullProbe(const QString& expression, const QString& netOrPin = {});
    void clearPullProbe();
    bool hasPullProbe() const { return hasPull_; }
    const ProbeEntry& pullProbe() const { return pull_; }

    // Persistent push probes: pinned in Outputs, deduplicated by expression.
    bool pinPushProbe(const QString& id, const QString& expression, const QString& netOrPin = {}, bool autoReplot = true);
    bool unpinPushProbe(const QString& id);
    const QList<ProbeEntry>& pushProbes() const { return push_; }
    void clearPushProbes();

    QJsonObject toJson() const;
    bool fromJson(const QJsonObject& obj, QString* error = nullptr);

private:
    bool hasPull_ = false;
    ProbeEntry pull_;
    QList<ProbeEntry> push_;
};

}  // namespace sch
