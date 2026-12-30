#include "sim/osdi_manager.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSaveFile>

namespace sim {

QJsonObject OsdiModuleEntry::toJson() const {
    return QJsonObject{
        {"name", name}, {"sourceVaPath", sourceVaPath}, {"osdiPath", osdiPath},
        {"arch", arch}, {"sourceSha256", sourceSha256}, {"enabled", enabled},
        {"terminals", QJsonArray::fromStringList(terminals)},
        {"parameters", QJsonArray::fromStringList(parameters)},
    };
}

bool OsdiModuleEntry::fromJson(const QJsonObject& obj, OsdiModuleEntry* out, QString* error) {
    if (!out) return false;
    const QString nm = obj.value("name").toString().trimmed();
    if (nm.isEmpty() || obj.value("osdiPath").toString().trimmed().isEmpty()) {
        if (error) *error = QStringLiteral("OSDI module requires non-empty name and osdiPath.");
        return false;
    }
    OsdiModuleEntry e;
    e.name = nm;
    e.sourceVaPath = obj.value("sourceVaPath").toString();
    e.osdiPath = obj.value("osdiPath").toString();
    e.arch = obj.value("arch").toString();
    e.sourceSha256 = obj.value("sourceSha256").toString();
    e.enabled = obj.value("enabled").toBool(true);
    for (const QJsonValue& v : obj.value("terminals").toArray()) e.terminals.append(v.toString());
    for (const QJsonValue& v : obj.value("parameters").toArray()) e.parameters.append(v.toString());
    *out = std::move(e);
    return true;
}

QList<VaDiagnostic> parseOpenVafDiagnostics(const QString& compilerOutput) {
    // Matches "path/to/model.va:42:12: error: message" or "error[E001]: ... --> file.va:42:12"
    QList<VaDiagnostic> out;
    static const QRegularExpression lineRe(QStringLiteral("^([^:\\s]+\\.va):([0-9]+):([0-9]+):\\s*(error|warning):\\s*(.+)$"));
    for (const QString& raw : compilerOutput.split('\n')) {
        const auto m = lineRe.match(raw.trimmed());
        if (m.hasMatch()) {
            out.append({m.captured(1), m.captured(2).toInt(), m.captured(3).toInt(), m.captured(4), m.captured(5)});
        }
    }
    return out;
}

bool OsdiModuleRegistry::upsert(const OsdiModuleEntry& entry, QString* error) {
    if (entry.name.trimmed().isEmpty() || entry.osdiPath.trimmed().isEmpty()) {
        if (error) *error = QStringLiteral("OSDI entry name and osdiPath are required.");
        return false;
    }
    for (OsdiModuleEntry& e : entries_) {
        if (e.name == entry.name) { e = entry; return true; }
    }
    entries_.append(entry);
    return true;
}

bool OsdiModuleRegistry::setEnabled(const QString& name, bool enabled) {
    for (OsdiModuleEntry& e : entries_) {
        if (e.name == name) { e.enabled = enabled; return true; }
    }
    return false;
}

bool OsdiModuleRegistry::remove(const QString& name) {
    for (int i = 0; i < entries_.size(); ++i) {
        if (entries_[i].name == name) { entries_.removeAt(i); return true; }
    }
    return false;
}

const OsdiModuleEntry* OsdiModuleRegistry::find(const QString& name) const {
    for (const OsdiModuleEntry& e : entries_) if (e.name == name) return &e;
    return nullptr;
}

QStringList OsdiModuleRegistry::enabledOsdiPaths() const {
    QStringList out;
    for (const OsdiModuleEntry& e : entries_) if (e.enabled) out.append(e.osdiPath);
    return out;
}

QJsonObject OsdiModuleRegistry::toJson() const {
    QJsonArray arr;
    for (const OsdiModuleEntry& e : entries_) arr.append(e.toJson());
    return QJsonObject{{"schemaVersion", 1}, {"modules", arr}};
}

bool OsdiModuleRegistry::fromJson(const QJsonObject& obj, QString* error) {
    if (obj.value("schemaVersion").toInt(-1) != 1) {
        if (error) *error = QStringLiteral("Unsupported OSDI manifest schemaVersion.");
        return false;
    }
    QList<OsdiModuleEntry> tmp;
    for (const QJsonValue& v : obj.value("modules").toArray()) {
        OsdiModuleEntry e;
        if (!OsdiModuleEntry::fromJson(v.toObject(), &e, error)) return false;
        tmp.append(std::move(e));
    }
    entries_ = std::move(tmp);
    return true;
}

bool OsdiModuleRegistry::saveManifest(const QString& path, QString* error) const {
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly)) {
        if (error) *error = f.errorString();
        return false;
    }
    const QByteArray bytes = QJsonDocument(toJson()).toJson(QJsonDocument::Indented);
    if (f.write(bytes) != bytes.size() || !f.commit()) {
        if (error) *error = f.errorString();
        return false;
    }
    return true;
}

bool OsdiModuleRegistry::loadManifest(const QString& path, QString* error) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (error) *error = f.errorString();
        return false;
    }
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    if (!doc.isObject()) {
        if (error) *error = QStringLiteral("Invalid OSDI manifest JSON.");
        return false;
    }
    return fromJson(doc.object(), error);
}

}  // namespace sim
