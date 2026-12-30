#pragma once
// EDT-style scan compression & LFSR/MISR Logic BIST (Tessent layer), extending dft/atpg.h.
// Qt-free C++:
//   - Galois LFSR pseudo-random pattern generator (PRPG)
//   - Multi-Input Signature Register (MISR) with exact polynomial feedback
//   - XOR-tree EDT decompressor / compactor with X-masking
//   - Integrated LBIST campaign running directly on dft::Circuit & dft::simulate.
#include "dft/atpg.h"

#include <cstdint>
#include <vector>

namespace dft {

struct LfsrPrpg {
    uint32_t state = 0xACE1u;
    uint32_t poly = 0xA3000000u;  // 32-bit primitive maximal-length Galois mask (x^32+x^30+x^26+x^25+1)

    explicit LfsrPrpg(uint32_t seed = 0xACE1u, uint32_t polyMask = 0xA3000000u);
    uint32_t step();
    int8_t nextBit();
};

struct Misr {
    uint32_t sig = 0;
    uint32_t poly = 0xA3000000u;

    explicit Misr(uint32_t init = 0, uint32_t polyMask = 0xA3000000u);
    void compact(uint32_t parallelBits);
    void compactCapture(const std::vector<int8_t>& bits, const std::vector<uint8_t>& xMask = {});
};

struct EdtConfig {
    int externalInputs = 2;
    int internalChains = 8;
    int externalOutputs = 2;
};

struct EdtCodec {
    EdtConfig cfg;
    explicit EdtCodec(EdtConfig c = {});
    // Expands external channel vector (size cfg.externalInputs) into internal chain values (size cfg.internalChains).
    std::vector<int8_t> decompress(const std::vector<int8_t>& extBits, uint32_t cycle = 0) const;
    // Compacts internal chain outputs (size cfg.internalChains) into external outputs (size cfg.externalOutputs),
    // suppressing any chain whose xMask entry is 1 or whose bit value is -1 (unknown).
    std::vector<int8_t> compact(const std::vector<int8_t>& chainBits,
                                const std::vector<uint8_t>& xMask = {},
                                int* maskedCount = nullptr) const;
    double compressionRatio() const;
};

struct LbistResult {
    int numPatterns = 0;
    int totalFaults = 0;
    int detectedFaults = 0;
    double faultCoveragePct = 0.0;
    uint32_t goldenSignature = 0;
    int aliasedSampleFaults = 0;  // checked across first <= 32 detected faults via capture flip
    std::vector<Pattern> patterns;
};

LbistResult runLbistCampaign(const Circuit& c, int numPatterns, uint32_t seed = 0x12345678u);

}  // namespace dft
