#pragma once
// MPW tape-out precheck and reproducible PDK lockfile (P2 gap C21):
// Ciel-style pinned PDK commit/hash lockfile plus preflight checks (schema, DBU/grid, top-cell/boundary/pin labels,
// dual-engine DRC/XOR, antenna, density gates) producing a reproducible submission manifest JSON.
#include <QJsonObject>
#include <QList>
#include <QString>

namespace flow {

struct PdkLockfile {
    QString pdkName;
    QString commitSha;       // 40-char hex or pinned tag
    QString archiveSha256;   // 64-char hex
    QString sourceUrl;

    bool validate(QString* error = nullptr) const;
    QJsonObject toJson() const;
    static bool fromJson(const QJsonObject& obj, PdkLockfile* out, QString* error = nullptr);
};

struct PrecheckInputs {
    QString format;           // "gds" | "oasis"
    double dbuUm = 0.0;       // must be > 0 and finite
    double gridSnapUm = 0.0;  // must be > 0 and <= dbuUm or integer multiple
    bool hasTopCell = false;
    bool hasBoundaryLayer = false;
    bool pinLabelsValid = false;
    int primaryDrcErrors = 0;
    int secondaryDrcErrors = 0;
    int xorDiffShapes = 0;
    int antennaViolations = 0;
    bool densityPass = false;
};

struct PrecheckItem {
    QString name;
    bool pass = false;
    QString detail;
};

struct PrecheckReport {
    bool allPass = false;
    PdkLockfile lockfile;
    QList<PrecheckItem> items;
    QJsonObject toJson() const;
};

PrecheckReport runMpwPrecheck(const PdkLockfile& lockfile, const PrecheckInputs& in);

}  // namespace flow
