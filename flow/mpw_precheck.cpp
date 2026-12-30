#include "flow/mpw_precheck.h"

#include <QJsonArray>
#include <QRegularExpression>
#include <cmath>

namespace flow {

bool PdkLockfile::validate(QString* error) const {
    if (pdkName.trimmed().isEmpty()) {
        if (error) *error = QStringLiteral("PDK name is required in lockfile.");
        return false;
    }
    static const QRegularExpression sha1OrTag(QStringLiteral("^[A-Za-z0-9._-]{7,64}$"));
    if (!sha1OrTag.match(commitSha.trimmed()).hasMatch()) {
        if (error) *error = QStringLiteral("commitSha must be pinned (7..64 identifier/hex chars).");
        return false;
    }
    static const QRegularExpression sha256Re(QStringLiteral("^[0-9a-fA-F]{64}$"));
    if (!sha256Re.match(archiveSha256.trimmed()).hasMatch()) {
        if (error) *error = QStringLiteral("archiveSha256 must be a 64-character hex SHA-256 digest.");
        return false;
    }
    return true;
}

QJsonObject PdkLockfile::toJson() const {
    return QJsonObject{{"schemaVersion", 1}, {"pdkName", pdkName}, {"commitSha", commitSha},
                       {"archiveSha256", archiveSha256}, {"sourceUrl", sourceUrl}};
}

bool PdkLockfile::fromJson(const QJsonObject& obj, PdkLockfile* out, QString* error) {
    if (!out) return false;
    if (obj.value("schemaVersion").toInt(-1) != 1) {
        if (error) *error = QStringLiteral("Unsupported PDK lockfile schemaVersion.");
        return false;
    }
    PdkLockfile l{obj.value("pdkName").toString(), obj.value("commitSha").toString(),
                  obj.value("archiveSha256").toString(), obj.value("sourceUrl").toString()};
    if (!l.validate(error)) return false;
    *out = std::move(l);
    return true;
}

QJsonObject PrecheckReport::toJson() const {
    QJsonArray arr;
    for (const PrecheckItem& it : items) {
        arr.append(QJsonObject{{"name", it.name}, {"pass", it.pass}, {"detail", it.detail}});
    }
    return QJsonObject{{"schemaVersion", 1}, {"allPass", allPass}, {"lockfile", lockfile.toJson()}, {"checks", arr}};
}

PrecheckReport runMpwPrecheck(const PdkLockfile& lockfile, const PrecheckInputs& in) {
    PrecheckReport r;
    r.lockfile = lockfile;
    QString lockErr;
    const bool lockOk = lockfile.validate(&lockErr);
    r.items.append({"pdk_lockfile", lockOk, lockOk ? "pinned" : lockErr});

    const QString fmt = in.format.trimmed().toLower();
    const bool fmtOk = (fmt == "gds" || fmt == "oasis");
    r.items.append({"stream_schema", fmtOk, fmtOk ? fmt : "expected gds or oasis"});

    const bool gridOk = std::isfinite(in.dbuUm) && std::isfinite(in.gridSnapUm) && in.dbuUm > 0.0 && in.gridSnapUm > 0.0;
    r.items.append({"dbu_grid", gridOk, gridOk ? QStringLiteral("dbu=%1 grid=%2 um").arg(in.dbuUm).arg(in.gridSnapUm) : "invalid DBU/grid"});
    r.items.append({"top_cell", in.hasTopCell, in.hasTopCell ? "present" : "missing top cell"});
    r.items.append({"boundary_layer", in.hasBoundaryLayer, in.hasBoundaryLayer ? "present" : "missing boundary"});
    r.items.append({"pin_labels", in.pinLabelsValid, in.pinLabelsValid ? "valid" : "missing or invalid pin labels"});
    r.items.append({"drc_primary", in.primaryDrcErrors == 0, QStringLiteral("%1 error(s)").arg(in.primaryDrcErrors)});
    r.items.append({"drc_secondary", in.secondaryDrcErrors == 0, QStringLiteral("%1 error(s)").arg(in.secondaryDrcErrors)});
    r.items.append({"xor_clean", in.xorDiffShapes == 0, QStringLiteral("%1 diff shape(s)").arg(in.xorDiffShapes)});
    r.items.append({"antenna", in.antennaViolations == 0, QStringLiteral("%1 violation(s)").arg(in.antennaViolations)});
    r.items.append({"density", in.densityPass, in.densityPass ? "pass" : "density check failed"});

    r.allPass = true;
    for (const PrecheckItem& it : r.items) if (!it.pass) r.allPass = false;
    return r;
}

}  // namespace flow
