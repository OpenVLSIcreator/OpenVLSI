#pragma once
// OpenVAF / OSDI Verilog-A module manager (P2 gap C15):
// tracks .va -> cached .osdi artifacts per architecture, enable/disable state, exported parameters/terminals,
// OpenVAF compiler diagnostic line parser (jump-to-source), and atomic JSON manifest persistence.
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

namespace sim {

struct OsdiModuleEntry {
    QString name;
    QString sourceVaPath;
    QString osdiPath;
    QString arch;             // e.g. "arm64-darwin"
    QString sourceSha256;
    bool enabled = true;
    QStringList terminals;
    QStringList parameters;

    QJsonObject toJson() const;
    static bool fromJson(const QJsonObject& obj, OsdiModuleEntry* out, QString* error = nullptr);
};

struct VaDiagnostic {
    QString file;
    int line = 0;
    int column = 0;
    QString severity;  // "error" | "warning"
    QString message;
};

QList<VaDiagnostic> parseOpenVafDiagnostics(const QString& compilerOutput);

class OsdiModuleRegistry {
public:
    bool upsert(const OsdiModuleEntry& entry, QString* error = nullptr);
    bool setEnabled(const QString& name, bool enabled);
    bool remove(const QString& name);
    const OsdiModuleEntry* find(const QString& name) const;
    const QList<OsdiModuleEntry>& entries() const { return entries_; }
    QStringList enabledOsdiPaths() const;

    QJsonObject toJson() const;
    bool fromJson(const QJsonObject& obj, QString* error = nullptr);
    bool saveManifest(const QString& path, QString* error = nullptr) const;
    bool loadManifest(const QString& path, QString* error = nullptr);

private:
    QList<OsdiModuleEntry> entries_;
};

}  // namespace sim
