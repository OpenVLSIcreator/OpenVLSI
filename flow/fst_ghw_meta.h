#pragma once
// Multi-format waveform detector & FST/GHW/VCD metadata bridge (P1 gap C10):
// detects format from magic bytes/extension, reads VCD directly via flow::readVcd(), validates FST/GHW container
// headers fail-closed, and describes external conversion command when fst2vcd/ghwdump is required.
#include <QJsonObject>
#include <QString>
#include <QStringList>

namespace flow {

enum class WaveFormat { Unknown, Vcd, Fst, Ghw, SpiceRaw };

QString waveFormatName(WaveFormat fmt);
WaveFormat detectWaveFormat(const QString& path);

struct WaveFileInfo {
    bool ok = false;
    WaveFormat format = WaveFormat::Unknown;
    QString path;
    qint64 sizeBytes = 0;
    int signalCount = 0;
    qint64 endTime = 0;
    double secondsPerUnit = 1e-9;
    QStringList sampleSignals;
    QString error;
    QString converterHint;

    QJsonObject toJson() const;
};

WaveFileInfo inspectWaveFile(const QString& path);

}  // namespace flow
