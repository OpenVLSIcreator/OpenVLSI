#include "flow/fst_ghw_meta.h"

#include <QFile>
#include <QTemporaryDir>
#include <iostream>

int main() {
    int pass = 0, fail = 0;
    auto check = [&](bool ok, const char* msg) {
        if (ok) ++pass;
        else { ++fail; std::cerr << "FAIL: " << msg << "\n"; }
    };

    QTemporaryDir dir;
    const QString vcdPath = dir.filePath("sample.vcd");
    {
        QFile f(vcdPath);
        f.open(QIODevice::WriteOnly);
        f.write("$timescale 1ns $end\n$scope module tb $end\n$var wire 1 ! clk $end\n$upscope $end\n$enddefinitions $end\n#0\n0!\n#5\n1!\n");
    }
    const auto vcdInfo = flow::inspectWaveFile(vcdPath);
    check(vcdInfo.ok && vcdInfo.format == flow::WaveFormat::Vcd && vcdInfo.signalCount == 1, "VCD inspected cleanly");

    const QString fstPath = dir.filePath("sample.fst");
    {
        QFile f(fstPath);
        f.open(QIODevice::WriteOnly);
        QByteArray b(32, 0);
        b[0] = 0x05;
        f.write(b);
    }
    const auto fstInfo = flow::inspectWaveFile(fstPath);
    check(fstInfo.ok && fstInfo.format == flow::WaveFormat::Fst && fstInfo.converterHint.contains("fst2vcd"), "FST detected with converter hint");

    const QString ghwPath = dir.filePath("sample.ghw");
    {
        QFile f(ghwPath);
        f.open(QIODevice::WriteOnly);
        f.write("GHDLwave0123456789abcdef");
    }
    const auto ghwInfo = flow::inspectWaveFile(ghwPath);
    check(ghwInfo.ok && ghwInfo.format == flow::WaveFormat::Ghw && ghwInfo.converterHint.contains("ghwdump"), "GHW detected with converter hint");

    check(!flow::inspectWaveFile(dir.filePath("missing.vcd")).ok, "missing file fails closed");
    std::cout << "PASS=" << pass << " FAIL=" << fail << "\n";
    return fail == 0 ? 0 : 1;
}
