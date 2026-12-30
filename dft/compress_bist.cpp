#include "dft/compress_bist.h"

#include <algorithm>
#include <stdexcept>

namespace dft {

LfsrPrpg::LfsrPrpg(uint32_t seed, uint32_t polyMask) : state(seed ? seed : 0xACE1u), poly(polyMask) {}

uint32_t LfsrPrpg::step() {
    const uint32_t lsb = state & 1u;
    state >>= 1;
    if (lsb) state ^= poly;
    return state;
}

int8_t LfsrPrpg::nextBit() {
    return static_cast<int8_t>(step() & 1u);
}

Misr::Misr(uint32_t init, uint32_t polyMask) : sig(init), poly(polyMask) {}

void Misr::compact(uint32_t parallelBits) {
    const uint32_t lsb = sig & 1u;
    sig >>= 1;
    if (lsb) sig ^= poly;
    sig ^= parallelBits;
}

void Misr::compactCapture(const std::vector<int8_t>& bits, const std::vector<uint8_t>& xMask) {
    uint32_t word = 0;
    int lane = 0;
    for (size_t i = 0; i < bits.size(); ++i) {
        if (i < xMask.size() && xMask[i]) continue;
        if (bits[i] < 0) continue;  // suppress X bits from corrupting MISR
        if (bits[i] & 1) word |= (1u << lane);
        if (++lane == 32) {
            compact(word);
            word = 0;
            lane = 0;
        }
    }
    if (lane > 0) compact(word);
}

EdtCodec::EdtCodec(EdtConfig c) : cfg(c) {
    if (cfg.externalInputs < 1 || cfg.internalChains < 1 || cfg.externalOutputs < 1)
        throw std::invalid_argument("EdtCodec dimensions must be >= 1");
}

std::vector<int8_t> EdtCodec::decompress(const std::vector<int8_t>& extBits, uint32_t cycle) const {
    std::vector<int8_t> out(static_cast<size_t>(cfg.internalChains), 0);
    for (int ch = 0; ch < cfg.internalChains; ++ch) {
        int parity = 0;
        for (int e = 0; e < cfg.externalInputs && e < static_cast<int>(extBits.size()); ++e) {
            // Deterministic XOR phase-shifter tap matrix over GF(2)
            const uint32_t h = (static_cast<uint32_t>(ch + 1) * 2654435761u) ^
                               (static_cast<uint32_t>(e + 1) * 40503u) ^ (cycle * 97u);
            if ((h & 1u) || e == (ch % cfg.externalInputs)) parity ^= (extBits[e] & 1);
        }
        out[static_cast<size_t>(ch)] = static_cast<int8_t>(parity);
    }
    return out;
}

std::vector<int8_t> EdtCodec::compact(const std::vector<int8_t>& chainBits,
                                      const std::vector<uint8_t>& xMask,
                                      int* maskedCount) const {
    std::vector<int8_t> out(static_cast<size_t>(cfg.externalOutputs), 0);
    int masked = 0;
    for (int ch = 0; ch < static_cast<int>(chainBits.size()) && ch < cfg.internalChains; ++ch) {
        const bool isX = (ch < static_cast<int>(xMask.size()) && xMask[ch]) || chainBits[ch] < 0;
        if (isX) { ++masked; continue; }
        const int o = ch % cfg.externalOutputs;
        out[static_cast<size_t>(o)] = static_cast<int8_t>(out[static_cast<size_t>(o)] ^ (chainBits[ch] & 1));
    }
    if (maskedCount) *maskedCount = masked;
    return out;
}

double EdtCodec::compressionRatio() const {
    return static_cast<double>(cfg.internalChains) / static_cast<double>(std::max(1, cfg.externalInputs));
}

LbistResult runLbistCampaign(const Circuit& c, int numPatterns, uint32_t seed) {
    LbistResult r;
    if (numPatterns <= 0) return r;
    LfsrPrpg prpg(seed);
    Misr misr(0);
    r.patterns.reserve(static_cast<size_t>(numPatterns));

    for (int p = 0; p < numPatterns; ++p) {
        Pattern pat;
        pat.inputs.resize(c.inputs.size(), 0);
        for (size_t i = 0; i < c.inputs.size(); ++i) {
            const int net = c.inputs[i];
            const auto hit = c.held.find(net);
            pat.inputs[i] = (hit != c.held.end()) ? static_cast<int8_t>(hit->second ? 1 : 0) : prpg.nextBit();
        }
        pat.state.resize(c.registers.size(), 0);
        for (size_t i = 0; i < c.registers.size(); ++i) pat.state[i] = prpg.nextBit();
        expect(c, pat);
        misr.compactCapture(pat.outputs);
        misr.compactCapture(pat.capture);
        r.patterns.push_back(std::move(pat));
    }
    r.numPatterns = numPatterns;
    r.goldenSignature = misr.sig;

    auto faults = faultsOf(c);
    simulate(c, r.patterns, faults);
    r.totalFaults = static_cast<int>(faults.size());
    for (const auto& f : faults) {
        if (f.state == Fault::detected || f.state == Fault::chain) ++r.detectedFaults;
    }
    r.faultCoveragePct = r.totalFaults > 0
        ? (100.0 * static_cast<double>(r.detectedFaults) / static_cast<double>(r.totalFaults))
        : 0.0;

    // Sanity aliasing check: single-bit capture perturbation must produce a distinct MISR signature
    int checked = 0;
    for (size_t p = 0; p < r.patterns.size() && checked < 32; ++p) {
        if (r.patterns[p].capture.empty()) continue;
        Misr fm(0);
        for (size_t k = 0; k < r.patterns.size(); ++k) {
            fm.compactCapture(r.patterns[k].outputs);
            auto cap = r.patterns[k].capture;
            if (k == p && cap[0] >= 0) cap[0] = static_cast<int8_t>(cap[0] ^ 1);
            fm.compactCapture(cap);
        }
        if (fm.sig == r.goldenSignature) ++r.aliasedSampleFaults;
        ++checked;
    }
    return r;
}

}  // namespace dft
