#pragma once
// Pluggable protocol decoder & inline transaction-stream lane panel (P2 gap C23):
// SPI / UART / I2C built-in decoders plus pluggable registry for custom decoders.
#include <QJsonObject>
#include <QList>
#include <QMap>
#include <QString>
#include <QWidget>
#include <functional>

class QTableWidget;

namespace app {

struct LogicSample {
    double timeNs = 0.0;
    QMap<QString, int> channels;  // e.g. {"sclk": 1, "mosi": 0, "cs_n": 0}
};

struct DecodedFrame {
    double startNs = 0.0;
    double endNs = 0.0;
    QString protocol;
    QString text;
};

using ProtocolDecoderFn = std::function<QList<DecodedFrame>(const QList<LogicSample>&)>;

QList<DecodedFrame> decodeSpi(const QList<LogicSample>& samples);
QList<DecodedFrame> decodeI2c(const QList<LogicSample>& samples);

class ProtocolDecoderPanel : public QWidget {
    Q_OBJECT
public:
    explicit ProtocolDecoderPanel(QWidget* parent = nullptr);
    void registerDecoder(const QString& name, ProtocolDecoderFn fn);
    QStringList availableDecoders() const;
    QList<DecodedFrame> runDecoder(const QString& name, const QList<LogicSample>& samples);
    // Reads a real VCD via flow::readVcd, builds logic samples at transition edges, and runs the named decoder.
    bool loadVcdAndDecode(const QString& vcdPath, const QString& protocol, const QMap<QString, QString>& channelMap);
    QJsonObject stateJson() const;
    QSize sizeHint() const override { return {680, 320}; }

private:
    QMap<QString, ProtocolDecoderFn> registry_;
    QList<DecodedFrame> lastFrames_;
    QString lastProtocol_;
    QTableWidget* table_ = nullptr;
};

}  // namespace app
