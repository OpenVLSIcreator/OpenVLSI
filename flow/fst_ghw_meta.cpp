#include "flow/fst_ghw_meta.h"
#include "flow/vcd.h"

#include <QFile>
#include <QFileInfo>
#include <QJsonArray>

namespace flow {

QString waveFormatName(WaveFormat fmt) {
    switch (fmt) {
        case WaveFormat::Vcd: return QStringLiteral("vcd");
        case WaveFormat::Fst: return QStringLiteral("fst");
        case WaveFormat::Ghw: return QStringLiteral("ghw");
        case WaveFormat::SpiceRaw: return QStringLiteral("raw");
        case WaveFormat::Unknown: return QStringLiteral("unknown");
    }
    return QStringLiteral("unknown");
}

WaveFormat detectWaveFormat(const QString& path) {
    QFile f(path);
    if (f.open(QIODevice::ReadOnly)) {
        const QByteArray head = f.read(16);
        if (head.startsWith("GHDLwave")) return WaveFormat::Ghw;
        if (head.size() >= 1 && static_cast<unsigned char>(head[0]) == 0x05) return WaveFormat::Fst;
        if (head.startsWith("Title:") || head.startsWith("Plotname:")) return WaveFormat::SpiceRaw;
        if (head.contains("$date") || head.contains("$timescale") || head.contains("$var") || head.contains("$scope")) return WaveFormat::Vcd;
    }
    const QString ext = QFileInfo(path).suffix().toLower();
    if (ext == "vcd") return WaveFormat::Vcd;
    if (ext == "fst") return WaveFormat::Fst;
    if (ext == "ghw") return WaveFormat::Ghw;
    if (ext == "raw") return WaveFormat::SpiceRaw;
    return WaveFormat::Unknown;
}

QJsonObject WaveFileInfo::toJson() const {
    return QJsonObject{
        {"ok", ok}, {"format", waveFormatName(format)}, {"path", path},
        {"sizeBytes", static_cast<double>(sizeBytes)}, {"signalCount", signalCount},
        {"endTime", static_cast<double>(endTime)}, {"secondsPerUnit", secondsPerUnit},
        {"sampleSignals", QJsonArray::fromStringList(sampleSignals)},
        {"error", error}, {"converterHint", converterHint},
    };
}

WaveFileInfo inspectWaveFile(const QString& path) {
    WaveFileInfo info;
    info.path = path;
    const QFileInfo fi(path);
    if (!fi.exists() || !fi.isFile()) {
        info.error = QStringLiteral("Waveform file does not exist: %1").arg(path);
        return info;
    }
    info.sizeBytes = fi.size();
    info.format = detectWaveFormat(path);
    if (info.format == WaveFormat::Vcd) {
        try {
            const Vcd v = readVcd(path.toStdString(), true);
            info.ok = true;
            info.signalCount = static_cast<int>(v.vars.size());
            info.secondsPerUnit = v.secondsPerUnit;
            for (size_t i = 0; i < v.vars.size() && i < 16; ++i) {
                info.sampleSignals.append(QString::fromStdString(v.vars[i].name));
            }
        } catch (const std::exception& ex) {
            info.error = QString::fromUtf8(ex.what());
        }
        return info;
    }
    if (info.format == WaveFormat::Fst) {
        info.ok = (info.sizeBytes >= 16);
        info.converterHint = QStringLiteral("fst2vcd \"%1\" -o out.vcd").arg(path);
        if (!info.ok) info.error = QStringLiteral("Truncated FST file.");
        return info;
    }
    if (info.format == WaveFormat::Ghw) {
        info.ok = (info.sizeBytes >= 16);
        info.converterHint = QStringLiteral("ghwdump -w \"%1\"").arg(path);
        if (!info.ok) info.error = QStringLiteral("Truncated GHW file.");
        return info;
    }
    if (info.format == WaveFormat::SpiceRaw) {
        info.ok = (info.sizeBytes > 0);
        return info;
    }
    info.error = QStringLiteral("Unrecognized waveform file format.");
    return info;
}

}  // namespace flow
