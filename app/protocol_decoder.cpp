#include "app/protocol_decoder.h"
#include "flow/vcd.h"

#include <QHeaderView>
#include <QJsonArray>
#include <QSet>
#include <QTableWidget>
#include <QVBoxLayout>
#include <exception>
#include <set>

namespace app {

bool ProtocolDecoderPanel::loadVcdAndDecode(const QString& vcdPath, const QString& protocol,
                                            const QMap<QString, QString>& channelMap) {
    if (channelMap.isEmpty() || !registry_.contains(protocol)) return false;
    try {
        std::set<std::string> wanted;
        for (auto it = channelMap.begin(); it != channelMap.end(); ++it)
            wanted.insert(it.value().toStdString());
        const flow::Vcd vcd = flow::readVcd(vcdPath.toStdString(), false, wanted);
        QMap<QString, QString> nameToCode;
        for (const auto& s : vcd.vars) nameToCode.insert(QString::fromStdString(s.name), QString::fromStdString(s.code));
        std::set<int64_t> times;
        for (auto it = channelMap.begin(); it != channelMap.end(); ++it) {
            const std::string code = nameToCode.value(it.value()).toStdString();
            const auto cit = vcd.changes.find(code);
            if (cit != vcd.changes.end())
                for (const auto& ch : cit->second) times.insert(ch.time);
        }
        if (times.empty()) return false;
        QList<LogicSample> samples;
        const double nsScale = vcd.secondsPerUnit * 1e9;
        for (int64_t t : times) {
            LogicSample ls;
            ls.timeNs = static_cast<double>(t) * nsScale;
            for (auto it = channelMap.begin(); it != channelMap.end(); ++it) {
                const std::string code = nameToCode.value(it.value()).toStdString();
                const auto cit = vcd.changes.find(code);
                int bit = 0;
                if (cit != vcd.changes.end()) {
                    const std::string val = flow::valueAt(cit->second, t);
                    bit = (!val.empty() && val[0] == '1') ? 1 : 0;
                }
                ls.channels.insert(it.key(), bit);
            }
            samples.append(std::move(ls));
        }
        runDecoder(protocol, samples);
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

QList<DecodedFrame> decodeSpi(const QList<LogicSample>& samples) {
    QList<DecodedFrame> frames;
    int prevClk = 0;
    uint8_t byte = 0;
    int bits = 0;
    double start = 0.0;
    for (const auto& s : samples) {
        const int cs = s.channels.value(QStringLiteral("cs_n"), 0);
        const int clk = s.channels.value(QStringLiteral("sclk"), 0);
        const int mosi = s.channels.value(QStringLiteral("mosi"), 0) ? 1 : 0;
        if (cs != 0) { bits = 0; byte = 0; prevClk = clk; continue; }
        if (prevClk == 0 && clk == 1) {
            if (bits == 0) start = s.timeNs;
            byte = static_cast<uint8_t>((byte << 1) | mosi);
            if (++bits == 8) {
                frames.append({start, s.timeNs, QStringLiteral("spi"),
                               QStringLiteral("0x") + QStringLiteral("%1").arg(byte, 2, 16, QLatin1Char('0')).toUpper()});
                bits = 0;
                byte = 0;
            }
        }
        prevClk = clk;
    }
    return frames;
}

QList<DecodedFrame> decodeI2c(const QList<LogicSample>& samples) {
    QList<DecodedFrame> frames;
    int prevSda = 1, prevScl = 1;
    bool active = false;
    double start = 0.0;
    uint8_t byte = 0;
    int bits = 0;
    for (const auto& s : samples) {
        const int scl = s.channels.value(QStringLiteral("scl"), 1);
        const int sda = s.channels.value(QStringLiteral("sda"), 1);
        if (prevScl == 1 && scl == 1 && prevSda == 1 && sda == 0) {
            active = true; bits = 0; byte = 0; start = s.timeNs;
        } else if (prevScl == 1 && scl == 1 && prevSda == 0 && sda == 1) {
            active = false;
        } else if (active && prevScl == 0 && scl == 1) {
            if (bits < 8) {
                byte = static_cast<uint8_t>((byte << 1) | (sda ? 1 : 0));
                ++bits;
            } else {
                frames.append({start, s.timeNs, QStringLiteral("i2c"),
                               QStringLiteral("0x%1 %2").arg(QStringLiteral("%1").arg(byte, 2, 16, QLatin1Char('0')).toUpper(), sda == 0 ? QStringLiteral("ACK") : QStringLiteral("NAK"))});
                bits = 0;
                byte = 0;
                start = s.timeNs;
            }
        }
        prevScl = scl;
        prevSda = sda;
    }
    return frames;
}

ProtocolDecoderPanel::ProtocolDecoderPanel(QWidget* parent) : QWidget(parent) {
    setAccessibleName(QStringLiteral("Protocol decoder lanes"));
    auto* root = new QVBoxLayout(this);
    table_ = new QTableWidget(0, 4, this);
    table_->setHorizontalHeaderLabels({QStringLiteral("Protocol"), QStringLiteral("Start (ns)"), QStringLiteral("End (ns)"), QStringLiteral("Decoded")});
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    root->addWidget(table_, 1);
    registerDecoder(QStringLiteral("spi"), decodeSpi);
    registerDecoder(QStringLiteral("i2c"), decodeI2c);
}

void ProtocolDecoderPanel::registerDecoder(const QString& name, ProtocolDecoderFn fn) {
    if (!name.trimmed().isEmpty() && fn) registry_.insert(name.trimmed().toLower(), std::move(fn));
}

QStringList ProtocolDecoderPanel::availableDecoders() const { return registry_.keys(); }

QList<DecodedFrame> ProtocolDecoderPanel::runDecoder(const QString& name, const QList<LogicSample>& samples) {
    const QString key = name.trimmed().toLower();
    lastProtocol_ = key;
    lastFrames_ = registry_.contains(key) ? registry_.value(key)(samples) : QList<DecodedFrame>{};
    table_->setRowCount(lastFrames_.size());
    for (int i = 0; i < lastFrames_.size(); ++i) {
        table_->setItem(i, 0, new QTableWidgetItem(lastFrames_[i].protocol));
        table_->setItem(i, 1, new QTableWidgetItem(QString::number(lastFrames_[i].startNs, 'f', 1)));
        table_->setItem(i, 2, new QTableWidgetItem(QString::number(lastFrames_[i].endNs, 'f', 1)));
        table_->setItem(i, 3, new QTableWidgetItem(lastFrames_[i].text));
    }
    return lastFrames_;
}

QJsonObject ProtocolDecoderPanel::stateJson() const {
    return QJsonObject{{"decoders", QJsonArray::fromStringList(availableDecoders())}, {"lastProtocol", lastProtocol_}, {"frameCount", lastFrames_.size()}};
}

}  // namespace app
