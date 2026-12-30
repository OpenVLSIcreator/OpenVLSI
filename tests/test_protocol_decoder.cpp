#include "app/protocol_decoder.h"

#include <QApplication>
#include <QFile>
#include <QJsonArray>
#include <QTableWidget>
#include <QTemporaryDir>
#include <cstdio>

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    int fails = 0;
    auto check = [&](bool ok, const char* msg) {
        if (!ok) { std::fprintf(stderr, "FAIL: %s\n", msg); ++fails; }
    };
    // SPI byte 0xA5 = 10100101
    const int bits[8] = {1, 0, 1, 0, 0, 1, 0, 1};
    QList<app::LogicSample> samples;
    double t = 0.0;
    for (int b : bits) {
        samples.append({t, {{"cs_n", 0}, {"sclk", 0}, {"mosi", b}}});
        t += 5.0;
        samples.append({t, {{"cs_n", 0}, {"sclk", 1}, {"mosi", b}}});
        t += 5.0;
    }
    app::ProtocolDecoderPanel p;
    const auto frames = p.runDecoder("spi", samples);
    check(frames.size() == 1 && frames[0].text == "0xA5", "SPI decoded 0xA5");
    p.registerDecoder("custom", [](const QList<app::LogicSample>&) { return QList<app::DecodedFrame>{{0, 1, "custom", "OK"}}; });
    check(p.runDecoder("custom", {}).size() == 1, "custom pluggable decoder works");

    QTemporaryDir dir;
    const QString vcdPath = dir.filePath("spi.vcd");
    {
        QFile f(vcdPath);
        check(f.open(QIODevice::WriteOnly | QIODevice::Text), "create temp SPI VCD");
        QByteArray vcd =
            "$timescale 1ns $end\n"
            "$scope module tb $end\n"
            "$var wire 1 ! cs_n $end\n"
            "$var wire 1 \" sclk $end\n"
            "$var wire 1 # mosi $end\n"
            "$upscope $end\n"
            "$enddefinitions $end\n";
        int tv = 0;
        for (int b : bits) {
            vcd += QStringLiteral("#%1\n0!\n0\"\n%2#\n").arg(tv).arg(b).toUtf8();
            tv += 5;
            vcd += QStringLiteral("#%1\n1\"\n").arg(tv).toUtf8();
            tv += 5;
        }
        f.write(vcd);
    }
    const QMap<QString, QString> cmap{{"cs_n", "tb.cs_n"}, {"sclk", "tb.sclk"}, {"mosi", "tb.mosi"}};
    check(p.loadVcdAndDecode(vcdPath, "spi", cmap), "loadVcdAndDecode parses real VCD");
    check(p.stateJson().value("frameCount").toInt() == 1, "VCD SPI decoded 1 frame");
    auto* tbl = p.findChild<QTableWidget*>();
    check(tbl && tbl->rowCount() == 1 && tbl->item(0, 3)->text() == "0xA5", "VCD SPI decoded 0xA5");
    check(!p.loadVcdAndDecode(dir.filePath("missing.vcd"), "spi", cmap), "loadVcdAndDecode fails closed on missing VCD");

    if (fails == 0) std::puts("PASS: test_protocol_decoder");
    return fails ? 1 : 0;
}
