#include "sch/probe_store.h"

#include <QJsonArray>

namespace sch {

void ProbeStore::setPullProbe(const QString& expression, const QString& netOrPin) {
    const QString e = expression.trimmed();
    if (e.isEmpty()) { clearPullProbe(); return; }
    hasPull_ = true;
    pull_ = {QStringLiteral("__pull__"), e, netOrPin, false};
}

void ProbeStore::clearPullProbe() {
    hasPull_ = false;
    pull_ = {};
}

bool ProbeStore::pinPushProbe(const QString& id, const QString& expression, const QString& netOrPin, bool autoReplot) {
    const QString e = expression.trimmed();
    const QString pid = id.trimmed();
    if (pid.isEmpty() || e.isEmpty()) return false;
    for (const ProbeEntry& p : push_) {
        if (p.id == pid || p.expression == e) return false;
    }
    push_.append({pid, e, netOrPin, autoReplot});
    return true;
}

bool ProbeStore::unpinPushProbe(const QString& id) {
    for (int i = 0; i < push_.size(); ++i) {
        if (push_[i].id == id) { push_.removeAt(i); return true; }
    }
    return false;
}

void ProbeStore::clearPushProbes() { push_.clear(); }

QJsonObject ProbeStore::toJson() const {
    QJsonArray arr;
    for (const ProbeEntry& p : push_) {
        arr.append(QJsonObject{{"id", p.id}, {"expression", p.expression}, {"netOrPin", p.netOrPin}, {"autoReplot", p.autoReplot}});
    }
    return QJsonObject{{"schemaVersion", 1}, {"pushProbes", arr}};
}

bool ProbeStore::fromJson(const QJsonObject& obj, QString* error) {
    if (obj.value("schemaVersion").toInt(-1) != 1) {
        if (error) *error = QStringLiteral("Unsupported probe store schemaVersion.");
        return false;
    }
    QList<ProbeEntry> tmp;
    for (const QJsonValue& v : obj.value("pushProbes").toArray()) {
        const QJsonObject o = v.toObject();
        const QString id = o.value("id").toString().trimmed();
        const QString ex = o.value("expression").toString().trimmed();
        if (id.isEmpty() || ex.isEmpty()) {
            if (error) *error = QStringLiteral("Probe requires non-empty id and expression.");
            return false;
        }
        tmp.append({id, ex, o.value("netOrPin").toString(), o.value("autoReplot").toBool(true)});
    }
    push_ = std::move(tmp);
    return true;
}

}  // namespace sch
