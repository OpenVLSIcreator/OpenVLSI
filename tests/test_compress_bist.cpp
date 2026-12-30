#include "dft/compress_bist.h"

#include <QJsonArray>
#include <QJsonObject>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <unistd.h>

namespace fs = std::filesystem;

static int gFails = 0;
static void check(bool ok, const char* msg) {
    std::printf("  [%s] %s\n", ok ? "PASS" : "FAIL", msg);
    if (!ok) ++gFails;
}

int main() {
    // 1. LFSR deterministic non-repeating sequence + primitive polynomial
    dft::LfsrPrpg l1(0x1234u), l2(0x1234u);
    check(l1.poly == 0xA3000000u, "LFSR uses primitive 32-bit Galois polynomial 0xA3000000");
    const uint32_t s1 = l1.step(), s2 = l1.step();
    check(s1 != s2 && s1 == l2.step(), "LFSR PRPG deterministic and non-constant");

    // 2. EDT XOR-tree compression + X-masking
    dft::EdtCodec edt({2, 8, 2});
    check(edt.compressionRatio() == 4.0, "EDT compression ratio == 4.0x");
    const auto internal = edt.decompress({1, 0}, 3);
    check(internal.size() == 8, "EDT decompressor expands 2 -> 8 internal chains");
    int masked = 0;
    const auto comp = edt.compact({1, 0, -1, 1, 0, 1, 0, 0}, {0, 0, 0, 0, 1, 0, 0, 0}, &masked);
    check(comp.size() == 2 && masked == 2, "EDT compactor masks X and masked chain bits");

    // 3. MISR determinism, X-suppression, and fixed lane pinning (no lane shift!)
    dft::Misr mA(0), mB(0), mZero(0);
    mA.compactCapture({1, 0, -1, 1}, {});
    mB.compactCapture({1, 0, 0, 1}, {0, 0, 1, 0});
    mZero.compactCapture({1, 0, 0, 1}, {});
    check(mA.sig == mB.sig && mA.sig == mZero.sig && mA.sig != 0,
          "MISR suppresses X/masked bits by gating fixed lane to 0 without shifting later lanes");

    // 4. Full LBIST campaign on a real Yosys-JSON sequential circuit using dft::readCircuit + dft::simulate!
    const fs::path dir = fs::temp_directory_path() / ("ov_bist_" + std::to_string(::getpid()));
    fs::create_directories(dir);
    const fs::path libPath = dir / "tiny.lib";
    {
        std::ofstream f(libPath);
        f << R"~(library (tiny) {
  cell (INV)   { pin (A) { direction : input; } pin (Y) { direction : output; function : "!A"; } }
  cell (NAND2) { pin (A) { direction : input; } pin (B) { direction : input; } pin (Y) { direction : output; function : "!(A*B)"; } }
  cell (SDFFR) {
    ff (IQ, IQN) { clocked_on : "CK"; next_state : "(SE*SI)+(!SE*D)"; clear : "!RN"; }
    pin (CK) { direction : input; } pin (D) { direction : input; } pin (SE) { direction : input; }
    pin (SI) { direction : input; } pin (RN) { direction : input; }
    pin (Q)  { direction : output; function : "IQ"; }
    test_cell () { pin (Q) { signal_type : test_scan_out; } pin (SI) { signal_type : test_scan_in; } pin (SE) { signal_type : test_scan_enable; } }
  }
}
)~";
    }
    // 2-input NAND -> INV -> SDFFR scan flop (tiny full-scan block)
    auto net = [](int b) { return QJsonArray{b}; };
    QJsonObject ports{
        {"clk",   QJsonObject{{"direction", "input"},  {"bits", net(2)}}},
        {"se",    QJsonObject{{"direction", "input"},  {"bits", net(3)}}},
        {"si",    QJsonObject{{"direction", "input"},  {"bits", net(4)}}},
        {"rst_n", QJsonObject{{"direction", "input"},  {"bits", net(5)}}},
        {"a",     QJsonObject{{"direction", "input"},  {"bits", net(6)}}},
        {"b",     QJsonObject{{"direction", "input"},  {"bits", net(7)}}},
        {"so",    QJsonObject{{"direction", "output"}, {"bits", net(10)}}},
    };
    QJsonObject cells{
        {"u_nand", QJsonObject{{"type", "NAND2"}, {"connections", QJsonObject{{"A", net(6)}, {"B", net(7)}, {"Y", net(8)}}},
                               {"port_directions", QJsonObject{{"A", "input"}, {"B", "input"}, {"Y", "output"}}}}},
        {"u_inv",  QJsonObject{{"type", "INV"},   {"connections", QJsonObject{{"A", net(8)}, {"Y", net(9)}}},
                               {"port_directions", QJsonObject{{"A", "input"}, {"Y", "output"}}}}},
        {"u_ff",   QJsonObject{{"type", "SDFFR"}, {"connections", QJsonObject{{"CK", net(2)}, {"D", net(9)}, {"SE", net(3)}, {"SI", net(4)}, {"RN", net(5)}, {"Q", net(10)}}},
                               {"port_directions", QJsonObject{{"CK", "input"}, {"D", "input"}, {"SE", "input"}, {"SI", "input"}, {"RN", "input"}, {"Q", "output"}}}}},
    };
    QJsonObject yjson{{"modules", QJsonObject{{"top", QJsonObject{{"ports", ports}, {"cells", cells}, {"netnames", QJsonObject{}}}}}}};
    const auto ckt = dft::readCircuit(yjson, "top", {libPath.string()}, "clk", "se");
    const auto res = dft::runLbistCampaign(ckt, 64, 0xCAFEBABEu);
    auto allF = dft::faultsOf(ckt);
    dft::simulate(ckt, res.patterns, allF);
    int testable = 0, detTestable = 0;
    for (const auto& f : allF) {
        if (f.state == dft::Fault::chain) continue;
        if (f.net == ckt.scanEnable || f.net == ckt.clock || ckt.held.count(f.net)) continue;
        bool isScanIn = false;
        for (const auto& ch : ckt.chains) if (ch.in == f.net) isScanIn = true;
        if (isScanIn) continue;
        ++testable;
        if (f.state == dft::Fault::detected) ++detTestable;
        else std::printf("    [open] %s stuck-%d state=%d\n", dft::nameOf(ckt, f).c_str(), f.stuck ? 1 : 0, int(f.state));
    }
    const double testCov = testable > 0 ? 100.0 * detTestable / testable : 0.0;
    std::printf("  [info] LBIST: patterns=%d total=%d/%d (%.1f%%) testable=%d/%d (%.1f%%) goldenSig=0x%08X aliased=%d\n",
                res.numPatterns, res.detectedFaults, res.totalFaults, res.faultCoveragePct,
                detTestable, testable, testCov, res.goldenSignature, res.aliasedSampleFaults);
    check(testable > 0 && testCov == 100.0, "LBIST achieves 100% stuck-at coverage on testable logic");
    check(res.aliasedSampleFaults == 0 && res.goldenSignature != 0, "MISR detects 100% of sampled single-bit capture faults");

    std::error_code ec;
    fs::remove_all(dir, ec);
    if (gFails == 0) std::puts("PASS: test_compress_bist");
    return gFails ? 1 : 0;
}
