#include "app/wave_bus_ops.h"

#include <QJsonArray>
#include <QJsonValue>
#include <QString>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <utility>

namespace app {

namespace {

bool isBlank(const std::string& s) {
    return s.find_first_not_of(" \t\r\n") == std::string::npos;
}

bool validRadix(BusRadix r) {
    switch (r) {
        case BusRadix::Bin:
        case BusRadix::Oct:
        case BusRadix::Hex:
        case BusRadix::Uint:
        case BusRadix::Sint:
        case BusRadix::Ascii:
            return true;
    }
    return false;
}

bool validLogicOp(LogicOp op) {
    switch (op) {
        case LogicOp::And:
        case LogicOp::Or:
        case LogicOp::Xor:
        case LogicOp::Not:
        case LogicOp::Eq:
            return true;
    }
    return false;
}

std::string normalizeBits(const std::string& raw, const std::string& what) {
    if (raw.empty()) throw std::runtime_error(what + ": empty bit string");
    if (raw[0] == 'r' || raw[0] == 'R') throw std::runtime_error(what + ": real value '" + raw + "' is not a digital bit string");
    std::string out;
    out.reserve(raw.size());
    for (char ch : raw) {
        const char c = (char)std::tolower((unsigned char)ch);
        if (c != '0' && c != '1' && c != 'x' && c != 'z')
            throw std::runtime_error(what + ": invalid bit character '" + std::string(1, ch) + "' in '" + raw + "'");
        out.push_back(c);
    }
    return out;
}

// IEEE 1364 VCD left-extension to declared signal width.
std::string extendToWidth(const std::string& raw, int width, const std::string& what) {
    if (width <= 0) throw std::runtime_error(what + ": width must be positive");
    const std::string bits = normalizeBits(raw, what);
    if ((int)bits.size() > width)
        throw std::runtime_error(what + ": value '" + raw + "' is wider than declared width " + std::to_string(width));
    if ((int)bits.size() == width) return bits;
    const char fill = (bits[0] == 'x' || bits[0] == 'z') ? bits[0] : '0';
    return std::string((size_t)(width - (int)bits.size()), fill) + bits;
}

void validateChangeStream(const std::vector<flow::VcdChange>& changes, int width, const std::string& what) {
    if (width <= 0) throw std::runtime_error(what + ": width must be positive");
    for (size_t i = 0; i < changes.size(); ++i) {
        if (i > 0 && changes[i].time < changes[i - 1].time)
            throw std::runtime_error(what + ": change timestamps are out of order");
        (void)extendToWidth(changes[i].value, width, what);
    }
}

void validateBusStruct(const BusDef& bus) {
    if (isBlank(bus.name)) throw std::runtime_error("bus name cannot be empty");
    if (!validRadix(bus.radix)) throw std::runtime_error("bus '" + bus.name + "': invalid radix");
    if (bus.members.empty()) throw std::runtime_error("bus '" + bus.name + "': must have at least one member signal");
    std::set<std::string> seen;
    for (const std::string& m : bus.members) {
        if (isBlank(m)) throw std::runtime_error("bus '" + bus.name + "': member signal name cannot be empty");
        if (!seen.insert(m).second)
            throw std::runtime_error("bus '" + bus.name + "': duplicate member signal '" + m + "'");
    }
}

void validateDerivedStruct(const DerivedSignalDef& def) {
    if (isBlank(def.name)) throw std::runtime_error("derived signal name cannot be empty");
    if (!validLogicOp(def.op)) throw std::runtime_error("derived signal '" + def.name + "': invalid logic operator");
    if (isBlank(def.lhs)) throw std::runtime_error("derived signal '" + def.name + "': left operand cannot be empty");
    if (def.op == LogicOp::Not) {
        if (!def.rhs.empty())
            throw std::runtime_error("derived signal '" + def.name + "': unary '~' must not have a right operand");
    } else if (isBlank(def.rhs)) {
        throw std::runtime_error("derived signal '" + def.name + "': binary '" + logicOpName(def.op) + "' requires a right operand");
    }
}

const flow::VcdSignal* findSignal(const flow::Vcd& vcd, const std::string& name) {
    for (const auto& s : vcd.vars)
        if (s.name == name) return &s;
    return nullptr;
}

struct ResolvedRef {
    std::string label;
    int width = 0;      // full width contributed by this reference
    int bitIndex = -1;  // -1 means entire signal; >= 0 means single bit from LSB
    const flow::VcdSignal* sig = nullptr;
    const std::vector<flow::VcdChange>* changes = nullptr;
};

const std::vector<flow::VcdChange>& emptyChanges() {
    static const std::vector<flow::VcdChange> kEmpty;
    return kEmpty;
}

ResolvedRef resolveSignalOrBit(const flow::Vcd& vcd, const std::string& ref, const std::string& context) {
    if (isBlank(ref)) throw std::runtime_error(context + ": empty signal reference");
    if (const flow::VcdSignal* exact = findSignal(vcd, ref)) {
        if (exact->width <= 0) throw std::runtime_error(context + ": signal '" + ref + "' has non-positive width");
        const auto it = vcd.changes.find(exact->code);
        const auto& ch = (it == vcd.changes.end()) ? emptyChanges() : it->second;
        validateChangeStream(ch, exact->width, context + " (" + ref + ")");
        return {ref, exact->width, -1, exact, &ch};
    }
    if (!ref.empty() && ref.back() == ']') {
        const size_t open = ref.rfind('[');
        if (open != std::string::npos && open > 0) {
            const std::string baseName = ref.substr(0, open);
            const std::string idxText = ref.substr(open + 1, ref.size() - open - 2);
            if (idxText.empty() || !std::all_of(idxText.begin(), idxText.end(), [](unsigned char c) { return std::isdigit(c) != 0; }))
                throw std::runtime_error(context + ": malformed bit reference '" + ref + "' (use <signal>[<non-negative index>])");
            const flow::VcdSignal* base = findSignal(vcd, baseName);
            if (!base) throw std::runtime_error(context + ": missing signal '" + baseName + "' referenced by '" + ref + "'");
            if (base->width <= 0) throw std::runtime_error(context + ": signal '" + baseName + "' has non-positive width");
            int bit = 0;
            try {
                size_t pos = 0;
                bit = std::stoi(idxText, &pos);
                if (pos != idxText.size()) throw std::invalid_argument("trailing");
            } catch (const std::exception&) {
                throw std::runtime_error(context + ": bit index out of range in '" + ref + "'");
            }
            if (bit < 0 || bit >= base->width)
                throw std::runtime_error(context + ": bit index " + std::to_string(bit) + " out of range for '" +
                                         baseName + "' of width " + std::to_string(base->width));
            const auto it = vcd.changes.find(base->code);
            const auto& ch = (it == vcd.changes.end()) ? emptyChanges() : it->second;
            validateChangeStream(ch, base->width, context + " (" + baseName + ")");
            return {ref, 1, bit, base, &ch};
        }
    }
    throw std::runtime_error(context + ": missing signal '" + ref + "'");
}

std::string sampleRefValue(const ResolvedRef& r, const std::string& raw) {
    const std::string ext = extendToWidth(raw, r.sig->width, "signal '" + r.label + "'");
    if (r.bitIndex < 0) return ext;
    return std::string(1, ext[(size_t)(r.sig->width - 1 - r.bitIndex)]);
}

// Merges one or more signal/bit references (MSB to LSB) into one deduplicated MSB-first change vector.
std::vector<flow::VcdChange> mergeRefs(const std::vector<ResolvedRef>& refs) {
    if (refs.empty()) return {};
    const size_t n = refs.size();
    std::vector<size_t> pos(n, 0);
    std::vector<std::string> cur(n);
    for (size_t i = 0; i < n; ++i) cur[i] = std::string((size_t)refs[i].width, 'x');

    std::vector<flow::VcdChange> out;
    auto combined = [&]() {
        std::string s;
        for (const auto& c : cur) s += c;
        return s;
    };

    for (;;) {
        bool have = false;
        int64_t nextTime = 0;
        for (size_t i = 0; i < n; ++i) {
            const auto& ch = *refs[i].changes;
            if (pos[i] < ch.size()) {
                if (!have || ch[pos[i]].time < nextTime) {
                    nextTime = ch[pos[i]].time;
                    have = true;
                }
            }
        }
        if (!have) break;
        for (size_t i = 0; i < n; ++i) {
            const auto& ch = *refs[i].changes;
            while (pos[i] < ch.size() && ch[pos[i]].time == nextTime) {
                cur[i] = sampleRefValue(refs[i], ch[pos[i]].value);
                ++pos[i];
            }
        }
        std::string v = combined();
        if (out.empty() || out.back().value != v) out.push_back({nextTime, std::move(v)});
    }
    return out;
}

std::string bitsToUnsignedDecimal(const std::string& bits) {
    std::string dec = "0";
    for (char b : bits) {
        int carry = (b == '1') ? 1 : 0;
        for (auto it = dec.rbegin(); it != dec.rend(); ++it) {
            const int d = (*it - '0') * 2 + carry;
            *it = (char)('0' + (d % 10));
            carry = d / 10;
        }
        if (carry) dec.insert(dec.begin(), (char)('0' + carry));
    }
    return dec;
}

std::string negateTwosComplement(const std::string& bits) {
    std::string out = bits;
    for (char& c : out) c = (c == '0') ? '1' : '0';
    int carry = 1;
    for (auto it = out.rbegin(); it != out.rend() && carry; ++it) {
        if (*it == '0') {
            *it = '1';
            carry = 0;
        } else {
            *it = '0';
        }
    }
    return out;
}

std::string formatChunked(const std::string& bits, size_t groupBits, const char* digits) {
    std::string out;
    size_t have = bits.size() % groupBits ? bits.size() % groupBits : groupBits;
    for (size_t i = 0; i < bits.size(); i += have, have = groupBits) {
        const std::string chunk = bits.substr(i, have);
        if (chunk.find('x') != std::string::npos) out.push_back('x');
        else if (chunk.find('z') != std::string::npos) out.push_back('z');
        else {
            unsigned v = 0;
            for (char c : chunk) v = (v << 1) | (unsigned)(c == '1');
            out.push_back(digits[v]);
        }
    }
    return out;
}

struct Operand {
    int width = 0;
    std::vector<flow::VcdChange> changes;
};

Operand resolveOperand(const flow::Vcd& vcd, const std::string& name, const std::vector<BusDef>& buses,
                       const std::string& context) {
    for (const auto& bus : buses) {
        if (bus.name == name) {
            validateBus(vcd, bus);
            return {busWidth(vcd, bus), busChanges(vcd, bus)};
        }
    }
    const ResolvedRef ref = resolveSignalOrBit(vcd, name, context);
    return {ref.width, mergeRefs({ref})};
}

void checkExactKeys(const QJsonObject& obj, const std::set<std::string>& allowed, const std::string& what) {
    for (auto it = obj.constBegin(); it != obj.constEnd(); ++it) {
        if (!allowed.count(it.key().toStdString()))
            throw std::runtime_error(what + ": unknown key '" + it.key().toStdString() + "'");
    }
}

std::string requireString(const QJsonObject& obj, const char* key, const std::string& what) {
    const QJsonValue v = obj.value(QLatin1String(key));
    if (!v.isString()) throw std::runtime_error(what + ": '" + key + "' must be a string");
    return v.toString().toStdString();
}

bool requireBool(const QJsonObject& obj, const char* key, const std::string& what) {
    const QJsonValue v = obj.value(QLatin1String(key));
    if (!v.isBool()) throw std::runtime_error(what + ": '" + key + "' must be a boolean");
    return v.toBool();
}

bool checkedMul(int64_t a, int64_t b, int64_t* out) {
    if (a == 0 || b == 0) {
        *out = 0;
        return true;
    }
    if (a < 0 || b < 0) return false;
    if (a > std::numeric_limits<int64_t>::max() / b) return false;
    *out = a * b;
    return true;
}

bool checkedSub(int64_t a, int64_t b, int64_t* out) {
    if ((b > 0 && a < std::numeric_limits<int64_t>::min() + b) ||
        (b < 0 && a > std::numeric_limits<int64_t>::max() + b))
        return false;
    *out = a - b;
    return true;
}

bool checkedAdd(int64_t a, int64_t b, int64_t* out) {
    if ((b > 0 && a > std::numeric_limits<int64_t>::max() - b) ||
        (b < 0 && a < std::numeric_limits<int64_t>::min() - b))
        return false;
    *out = a + b;
    return true;
}

std::vector<flow::VcdChange> scaleChanges(const std::vector<flow::VcdChange>& src, int64_t factor, const std::string& name) {
    if (factor == 1) return src;
    std::vector<flow::VcdChange> out;
    out.reserve(src.size());
    for (const auto& c : src) {
        int64_t t = 0;
        if (!checkedMul(c.time, factor, &t))
            throw std::runtime_error("signal '" + name + "': timestamp overflows int64 after timescale alignment");
        out.push_back({t, c.value});
    }
    return out;
}

bool computeTimescaleFactors(double sA, double sB, int64_t* fA, int64_t* fB, double* commonUnit) {
    if (!(std::isfinite(sA) && sA > 0.0 && std::isfinite(sB) && sB > 0.0)) return false;
    const double hi = std::max(sA, sB);
    const double lo = std::min(sA, sB);
    if (std::abs(sA - sB) <= 1e-12 * hi) {
        *fA = 1;
        *fB = 1;
        *commonUnit = sA;
        return true;
    }
    const double ratio = hi / lo;
    const double rounded = std::round(ratio);
    if (!std::isfinite(rounded) || rounded < 1.0 || rounded > (double)std::numeric_limits<int64_t>::max() ||
        std::abs(ratio - rounded) > 1e-9 * rounded)
        return false;
    const int64_t k = (int64_t)rounded;
    if (sA > sB) {
        *fA = k;
        *fB = 1;
        *commonUnit = sB;
    } else {
        *fA = 1;
        *fB = k;
        *commonUnit = sA;
    }
    return true;
}

std::string valueOrMarker(const std::vector<flow::VcdChange>& changes, int width, int64_t time, int64_t endTime,
                          const std::string& name) {
    if (time < 0) return "<before>";
    if (time >= endTime) return "<ended>";
    return extendToWidth(flow::valueAt(changes, time), width, "signal '" + name + "'");
}

}  // namespace

std::string busRadixName(BusRadix radix) {
    switch (radix) {
        case BusRadix::Bin: return "bin";
        case BusRadix::Oct: return "oct";
        case BusRadix::Hex: return "hex";
        case BusRadix::Uint: return "uint";
        case BusRadix::Sint: return "sint";
        case BusRadix::Ascii: return "ascii";
    }
    throw std::runtime_error("invalid bus radix");
}

BusRadix parseBusRadix(const std::string& text) {
    if (text == "bin") return BusRadix::Bin;
    if (text == "oct") return BusRadix::Oct;
    if (text == "hex") return BusRadix::Hex;
    if (text == "uint") return BusRadix::Uint;
    if (text == "sint") return BusRadix::Sint;
    if (text == "ascii") return BusRadix::Ascii;
    throw std::runtime_error("invalid radix '" + text + "' (expected bin, oct, hex, uint, sint, or ascii)");
}

void validateBus(const flow::Vcd& vcd, const BusDef& bus) {
    validateBusStruct(bus);
    for (const std::string& m : bus.members) (void)resolveSignalOrBit(vcd, m, "bus '" + bus.name + "'");
}

int busWidth(const flow::Vcd& vcd, const BusDef& bus) {
    validateBusStruct(bus);
    int total = 0;
    for (const std::string& m : bus.members) total += resolveSignalOrBit(vcd, m, "bus '" + bus.name + "'").width;
    return total;
}

BusDef createBus(const flow::Vcd& vcd, const std::string& name, const std::vector<std::string>& members,
                 BusRadix radix, bool isSigned) {
    BusDef bus;
    bus.name = name;
    bus.members = members;
    bus.radix = radix;
    bus.isSigned = isSigned;
    validateBus(vcd, bus);
    return bus;
}

BusDef editBus(const flow::Vcd& vcd, const BusDef& bus, const std::string& newName,
               const std::vector<std::string>& newMembers, BusRadix newRadix, bool newSigned) {
    BusDef updated = bus;
    updated.name = newName;
    updated.members = newMembers;
    updated.radix = newRadix;
    updated.isSigned = newSigned;
    validateBus(vcd, updated);
    return updated;
}

BusDef sliceBus(const BusDef& bus, int msb, int lsb) {
    validateBusStruct(bus);
    const int n = (int)bus.members.size();
    if (lsb < 0)
        throw std::runtime_error("bus '" + bus.name + "': slice lsb (" + std::to_string(lsb) + ") cannot be negative");
    if (msb < lsb)
        throw std::runtime_error("bus '" + bus.name + "': slice msb (" + std::to_string(msb) + ") must be >= lsb (" +
                                 std::to_string(lsb) + ")");
    if (msb >= n)
        throw std::runtime_error("bus '" + bus.name + "': slice msb (" + std::to_string(msb) +
                                 ") out of range for bus of width " + std::to_string(n));
    BusDef out = bus;
    out.name = (msb == lsb) ? (bus.name + "[" + std::to_string(msb) + "]")
                            : (bus.name + "[" + std::to_string(msb) + ":" + std::to_string(lsb) + "]");
    out.members.assign(bus.members.begin() + (n - 1 - msb), bus.members.begin() + (n - lsb));
    return out;
}

BusDef sliceBus(const flow::Vcd& vcd, const BusDef& bus, int msb, int lsb) {
    validateBus(vcd, bus);
    std::vector<std::string> bits;
    for (const std::string& m : bus.members) {
        const ResolvedRef r = resolveSignalOrBit(vcd, m, "bus '" + bus.name + "'");
        if (r.bitIndex >= 0 || r.sig->width == 1) {
            bits.push_back(m);
        } else {
            for (int b = r.sig->width - 1; b >= 0; --b) bits.push_back(r.sig->name + "[" + std::to_string(b) + "]");
        }
    }
    BusDef flat = bus;
    flat.members = std::move(bits);
    return sliceBus(flat, msb, lsb);
}

BusDef reverseBus(const BusDef& bus) {
    validateBusStruct(bus);
    BusDef out = bus;
    std::reverse(out.members.begin(), out.members.end());
    out.reversed = !bus.reversed;
    return out;
}

BusDef expandBus(const BusDef& bus) {
    validateBusStruct(bus);
    BusDef out = bus;
    out.expanded = true;
    return out;
}

BusDef collapseBus(const BusDef& bus) {
    validateBusStruct(bus);
    BusDef out = bus;
    out.expanded = false;
    return out;
}

std::vector<flow::VcdChange> busChanges(const flow::Vcd& vcd, const BusDef& bus) {
    validateBusStruct(bus);
    std::vector<ResolvedRef> refs;
    refs.reserve(bus.members.size());
    for (const std::string& m : bus.members) refs.push_back(resolveSignalOrBit(vcd, m, "bus '" + bus.name + "'"));
    return mergeRefs(refs);
}

flow::VcdSignal busSignal(const flow::Vcd& vcd, const BusDef& bus, std::vector<flow::VcdChange>* outChanges) {
    validateBusStruct(bus);
    std::vector<ResolvedRef> refs;
    refs.reserve(bus.members.size());
    int total = 0;
    for (const std::string& m : bus.members) {
        ResolvedRef r = resolveSignalOrBit(vcd, m, "bus '" + bus.name + "'");
        total += r.width;
        refs.push_back(r);
    }
    if (outChanges) *outChanges = mergeRefs(refs);
    return {bus.name, total, "__bus:" + bus.name};
}

std::vector<flow::VcdSignal> expandBusRows(const flow::Vcd& vcd, const BusDef& bus,
                                           std::map<std::string, std::vector<flow::VcdChange>>* outChanges) {
    validateBusStruct(bus);
    std::vector<ResolvedRef> refs;
    refs.reserve(bus.members.size());
    int total = 0;
    for (const std::string& m : bus.members) {
        ResolvedRef r = resolveSignalOrBit(vcd, m, "bus '" + bus.name + "'");
        total += r.width;
        refs.push_back(r);
    }
    std::vector<flow::VcdSignal> rows;
    rows.reserve((size_t)total);
    int bitIndex = total - 1;
    for (const ResolvedRef& r : refs) {
        const int count = (r.bitIndex >= 0) ? 1 : r.sig->width;
        for (int k = 0; k < count; ++k, --bitIndex) {
            const std::string bitName = bus.name + "[" + std::to_string(bitIndex) + "]";
            const std::string code = "__bus:" + bitName;
            rows.push_back({bitName, 1, code});
            if (outChanges) {
                ResolvedRef single = r;
                single.width = 1;
                single.bitIndex = (r.bitIndex >= 0) ? r.bitIndex : (r.sig->width - 1 - k);
                (*outChanges)[code] = mergeRefs({single});
            }
        }
    }
    return rows;
}

std::string formatBusValue(const std::string& rawBits, BusRadix radix) {
    if (!validRadix(radix)) throw std::runtime_error("invalid bus radix");
    const std::string bits = normalizeBits(rawBits, "formatBusValue");
    switch (radix) {
        case BusRadix::Bin:
            return bits;
        case BusRadix::Oct:
            return formatChunked(bits, 3, "01234567");
        case BusRadix::Hex:
            return formatChunked(bits, 4, "0123456789abcdef");
        case BusRadix::Uint:
            if (bits.find('x') != std::string::npos) return "x";
            if (bits.find('z') != std::string::npos) return "z";
            return bitsToUnsignedDecimal(bits);
        case BusRadix::Sint:
            if (bits.find('x') != std::string::npos) return "x";
            if (bits.find('z') != std::string::npos) return "z";
            if (bits[0] == '1') return "-" + bitsToUnsignedDecimal(negateTwosComplement(bits));
            return bitsToUnsignedDecimal(bits);
        case BusRadix::Ascii: {
            static const char kHex[] = "0123456789abcdef";
            std::string out;
            size_t have = bits.size() % 8 ? bits.size() % 8 : 8;
            for (size_t i = 0; i < bits.size(); i += have, have = 8) {
                const std::string byte = bits.substr(i, have);
                if (byte.find('x') != std::string::npos) {
                    out.push_back('x');
                } else if (byte.find('z') != std::string::npos) {
                    out.push_back('z');
                } else {
                    unsigned v = 0;
                    for (char c : byte) v = (v << 1) | (unsigned)(c == '1');
                    if (v >= 0x20 && v <= 0x7e) {
                        out.push_back((char)v);
                    } else {
                        out += "\\x";
                        out.push_back(kHex[(v >> 4) & 0xf]);
                        out.push_back(kHex[v & 0xf]);
                    }
                }
            }
            return out;
        }
    }
    throw std::runtime_error("invalid bus radix");
}

std::string logicOpName(LogicOp op) {
    switch (op) {
        case LogicOp::And: return "&";
        case LogicOp::Or: return "|";
        case LogicOp::Xor: return "^";
        case LogicOp::Not: return "~";
        case LogicOp::Eq: return "==";
    }
    throw std::runtime_error("invalid logic operator");
}

LogicOp parseLogicOp(const std::string& text) {
    if (text == "&") return LogicOp::And;
    if (text == "|") return LogicOp::Or;
    if (text == "^") return LogicOp::Xor;
    if (text == "~") return LogicOp::Not;
    if (text == "==") return LogicOp::Eq;
    throw std::runtime_error("invalid logic operator '" + text + "' (expected &, |, ^, ~, or ==)");
}

char logicNot4(char a) {
    const char c = (char)std::tolower((unsigned char)a);
    if (c == '0') return '1';
    if (c == '1') return '0';
    if (c == 'x' || c == 'z') return 'x';
    throw std::runtime_error("invalid 4-state bit '" + std::string(1, a) + "'");
}

char logicAnd4(char a, char b) {
    const char ca = (char)std::tolower((unsigned char)a);
    const char cb = (char)std::tolower((unsigned char)b);
    if ((ca != '0' && ca != '1' && ca != 'x' && ca != 'z') ||
        (cb != '0' && cb != '1' && cb != 'x' && cb != 'z'))
        throw std::runtime_error("invalid 4-state bit in '&'");
    if (ca == '0' || cb == '0') return '0';
    if (ca == '1' && cb == '1') return '1';
    return 'x';
}

char logicOr4(char a, char b) {
    const char ca = (char)std::tolower((unsigned char)a);
    const char cb = (char)std::tolower((unsigned char)b);
    if ((ca != '0' && ca != '1' && ca != 'x' && ca != 'z') ||
        (cb != '0' && cb != '1' && cb != 'x' && cb != 'z'))
        throw std::runtime_error("invalid 4-state bit in '|'");
    if (ca == '1' || cb == '1') return '1';
    if (ca == '0' && cb == '0') return '0';
    return 'x';
}

char logicXor4(char a, char b) {
    const char ca = (char)std::tolower((unsigned char)a);
    const char cb = (char)std::tolower((unsigned char)b);
    if ((ca != '0' && ca != '1' && ca != 'x' && ca != 'z') ||
        (cb != '0' && cb != '1' && cb != 'x' && cb != 'z'))
        throw std::runtime_error("invalid 4-state bit in '^'");
    if (ca == 'x' || ca == 'z' || cb == 'x' || cb == 'z') return 'x';
    return (ca == cb) ? '0' : '1';
}

std::string evalLogicBits(LogicOp op, const std::string& rawA, const std::string& rawB) {
    if (!validLogicOp(op)) throw std::runtime_error("invalid logic operator");
    const std::string a = normalizeBits(rawA, "logic op '" + logicOpName(op) + "' lhs");
    if (op == LogicOp::Not) {
        if (!rawB.empty()) throw std::runtime_error("unary '~' must not receive a right operand");
        std::string out(a.size(), 'x');
        for (size_t i = 0; i < a.size(); ++i) out[i] = logicNot4(a[i]);
        return out;
    }
    const std::string b = normalizeBits(rawB, "logic op '" + logicOpName(op) + "' rhs");
    if (a.size() != b.size())
        throw std::runtime_error("logic op '" + logicOpName(op) + "': width mismatch (" +
                                 std::to_string(a.size()) + " vs " + std::to_string(b.size()) + ")");
    if (op == LogicOp::Eq) {
        bool hasUnknown = false;
        for (size_t i = 0; i < a.size(); ++i) {
            if ((a[i] == '0' && b[i] == '1') || (a[i] == '1' && b[i] == '0')) return "0";
            if (a[i] == 'x' || a[i] == 'z' || b[i] == 'x' || b[i] == 'z') hasUnknown = true;
        }
        return hasUnknown ? "x" : "1";
    }
    std::string out(a.size(), 'x');
    for (size_t i = 0; i < a.size(); ++i) {
        if (op == LogicOp::And) out[i] = logicAnd4(a[i], b[i]);
        else if (op == LogicOp::Or) out[i] = logicOr4(a[i], b[i]);
        else out[i] = logicXor4(a[i], b[i]);
    }
    return out;
}

DerivedSignal deriveLogicSignal(const flow::Vcd& vcd, const DerivedSignalDef& def,
                                const std::vector<BusDef>& buses) {
    validateDerivedStruct(def);
    const std::string ctx = "derived signal '" + def.name + "'";
    const Operand lhs = resolveOperand(vcd, def.lhs, buses, ctx);
    DerivedSignal out;
    out.def = def;

    if (def.op == LogicOp::Not) {
        out.signal = {def.name, lhs.width, "__derived:" + def.name};
        for (const auto& c : lhs.changes) {
            std::string v = evalLogicBits(LogicOp::Not, c.value);
            if (out.changes.empty() || out.changes.back().value != v) out.changes.push_back({c.time, std::move(v)});
        }
        return out;
    }

    const Operand rhs = resolveOperand(vcd, def.rhs, buses, ctx);
    if (lhs.width != rhs.width)
        throw std::runtime_error(ctx + ": width mismatch between '" + def.lhs + "' (" + std::to_string(lhs.width) +
                                 ") and '" + def.rhs + "' (" + std::to_string(rhs.width) + ")");

    const int outWidth = (def.op == LogicOp::Eq) ? 1 : lhs.width;
    out.signal = {def.name, outWidth, "__derived:" + def.name};

    size_t i = 0, j = 0;
    std::string curA((size_t)lhs.width, 'x');
    std::string curB((size_t)rhs.width, 'x');
    while (i < lhs.changes.size() || j < rhs.changes.size()) {
        int64_t nextTime = 0;
        if (i < lhs.changes.size() && (j >= rhs.changes.size() || lhs.changes[i].time <= rhs.changes[j].time))
            nextTime = lhs.changes[i].time;
        else
            nextTime = rhs.changes[j].time;
        while (i < lhs.changes.size() && lhs.changes[i].time == nextTime) {
            curA = lhs.changes[i].value;
            ++i;
        }
        while (j < rhs.changes.size() && rhs.changes[j].time == nextTime) {
            curB = rhs.changes[j].value;
            ++j;
        }
        std::string v = evalLogicBits(def.op, curA, curB);
        if (out.changes.empty() || out.changes.back().value != v) out.changes.push_back({nextTime, std::move(v)});
    }
    return out;
}

TransactionLayout layoutTransactionLanes(const std::vector<Transaction>& transactions, bool expanded) {
    for (size_t i = 0; i < transactions.size(); ++i) {
        const Transaction& tx = transactions[i];
        if (isBlank(tx.label))
            throw std::runtime_error("transaction " + std::to_string(i) + ": label cannot be empty");
        if (!std::isfinite(tx.startTime) || !std::isfinite(tx.endTime))
            throw std::runtime_error("transaction '" + tx.label + "': start and end times must be finite");
        if (tx.endTime < tx.startTime)
            throw std::runtime_error("transaction '" + tx.label + "': endTime (" + std::to_string(tx.endTime) +
                                     ") must be >= startTime (" + std::to_string(tx.startTime) + ")");
    }

    TransactionLayout layout;
    layout.expanded = expanded;
    if (transactions.empty()) return layout;

    std::vector<size_t> order(transactions.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) {
        const auto& ta = transactions[a];
        const auto& tb = transactions[b];
        if (ta.startTime != tb.startTime) return ta.startTime < tb.startTime;
        if (ta.endTime != tb.endTime) return ta.endTime < tb.endTime;
        return a < b;
    });

    struct LaneState { double end = 0.0; bool isPoint = false; };
    std::vector<LaneState> lanes;
    layout.placed.reserve(order.size());
    for (size_t idx : order) {
        const Transaction& tx = transactions[idx];
        const bool isPoint = (tx.startTime == tx.endTime);
        int chosen = -1;
        for (int l = 0; l < (int)lanes.size(); ++l) {
            const bool free = (tx.startTime > lanes[l].end) ||
                              (tx.startTime == lanes[l].end && !lanes[l].isPoint);
            if (free) {
                chosen = l;
                break;
            }
        }
        if (chosen < 0) {
            chosen = (int)lanes.size();
            lanes.push_back({tx.endTime, isPoint});
        } else {
            lanes[chosen] = {tx.endTime, isPoint};
        }
        layout.placed.push_back({tx, idx, chosen});
    }
    layout.laneCount = (int)lanes.size();
    layout.maxOverlap = layout.laneCount;

    // Sweep-line merge for collapsed spans with exact peak concurrent overlap depth.
    struct Event {
        double time;
        int kind;  // 0 = interval end, 1 = interval start, 2 = point start, 3 = point end
        size_t idx;
    };
    std::vector<Event> events;
    events.reserve(order.size() * 2);
    for (size_t idx : order) {
        const Transaction& tx = transactions[idx];
        if (tx.startTime == tx.endTime) {
            events.push_back({tx.startTime, 2, idx});
            events.push_back({tx.endTime, 3, idx});
        } else {
            events.push_back({tx.startTime, 1, idx});
            events.push_back({tx.endTime, 0, idx});
        }
    }
    std::sort(events.begin(), events.end(), [](const Event& a, const Event& b) {
        if (a.time != b.time) return a.time < b.time;
        if (a.kind != b.kind) return a.kind < b.kind;
        return a.idx < b.idx;
    });

    int active = 0;
    bool open = false;
    CollapsedSpan current;
    for (const Event& ev : events) {
        if (ev.kind == 1 || ev.kind == 2) {
            if (!open) {
                current = {};
                current.startTime = ev.time;
                open = true;
            }
            ++active;
            current.overlapCount = std::max(current.overlapCount, active);
            current.transactionIndices.push_back(ev.idx);
        } else {
            --active;
            if (active == 0 && open) {
                current.endTime = ev.time;
                current.badge = (current.overlapCount > 1) ? (std::to_string(current.overlapCount) + "x") : "";
                layout.collapsed.push_back(std::move(current));
                open = false;
            }
        }
    }
    return layout;
}

std::optional<MismatchInterval> SignalComparison::nextMismatch(int64_t cursor) const {
    const auto it = std::upper_bound(mismatches.begin(), mismatches.end(), cursor,
                                     [](int64_t c, const MismatchInterval& m) { return c < m.start; });
    if (it == mismatches.end()) return std::nullopt;
    return *it;
}

SignalComparison compareSignals(const std::string& name, int widthA, const std::vector<flow::VcdChange>& changesA,
                                int64_t endTimeA, int widthB, const std::vector<flow::VcdChange>& changesB,
                                int64_t endTimeB, const CompareOptions& opts) {
    if (isBlank(name)) throw std::runtime_error("compareSignals: signal name cannot be empty");
    if (widthA <= 0 || widthB <= 0)
        throw std::runtime_error("compareSignals '" + name + "': signal width must be positive");
    if (widthA != widthB)
        throw std::runtime_error("compareSignals '" + name + "': width mismatch (" + std::to_string(widthA) +
                                 " vs " + std::to_string(widthB) + ")");
    if (endTimeA < 0 || endTimeB < 0)
        throw std::runtime_error("compareSignals '" + name + "': endTime cannot be negative");
    if (opts.timeTolerance < 0)
        throw std::runtime_error("compareSignals '" + name + "': timeTolerance cannot be negative");
    validateChangeStream(changesA, widthA, "compareSignals '" + name + "' A");
    validateChangeStream(changesB, widthB, "compareSignals '" + name + "' B");

    int64_t alignedEndB = 0;
    if (!checkedSub(endTimeB, opts.timeOffset, &alignedEndB))
        throw std::runtime_error("compareSignals '" + name + "': timeOffset overflows int64");
    const int64_t alignedStartB = -opts.timeOffset;

    SignalComparison res;
    res.name = name;
    res.width = widthA;
    res.endTimeA = endTimeA;
    res.endTimeB = endTimeB;
    res.commonEnd = std::max<int64_t>(0, std::min(endTimeA, alignedEndB));
    res.compareEnd = std::max<int64_t>(endTimeA, std::max<int64_t>(0, alignedEndB));
    res.unequalEndTime = (endTimeA != alignedEndB);

    // Collect every boundary timestamp where either A, aligned B, or dump coverage changes within [0, compareEnd].
    std::set<int64_t> bounds;
    bounds.insert(0);
    bounds.insert(res.compareEnd);
    bounds.insert(endTimeA);
    if (alignedStartB >= 0 && alignedStartB <= res.compareEnd) bounds.insert(alignedStartB);
    if (alignedEndB >= 0 && alignedEndB <= res.compareEnd) bounds.insert(alignedEndB);
    for (const auto& c : changesA)
        if (c.time >= 0 && c.time <= res.compareEnd) bounds.insert(c.time);
    for (const auto& c : changesB) {
        int64_t shifted = 0;
        if (!checkedSub(c.time, opts.timeOffset, &shifted))
            throw std::runtime_error("compareSignals '" + name + "': shifted timestamp overflows int64");
        if (shifted >= 0 && shifted <= res.compareEnd) bounds.insert(shifted);
    }

    auto it = bounds.begin();
    int64_t prev = *it++;
    bool inMismatch = false;
    bool inRangeMismatch = false;
    MismatchInterval cur;

    auto flush = [&]() {
        if (!inMismatch) return;
        const int64_t dur = cur.end - cur.start;
        if (!inRangeMismatch || dur > opts.timeTolerance) {
            res.mismatches.push_back(cur);
            ++res.mismatchCount;
            res.totalMismatchDuration += dur;
        }
        inMismatch = false;
        inRangeMismatch = false;
    };

    for (; it != bounds.end(); ++it) {
        const int64_t next = *it;
        if (next <= prev) continue;
        int64_t bTime = 0;
        if (!checkedAdd(prev, opts.timeOffset, &bTime))
            throw std::runtime_error("compareSignals '" + name + "': shifted query time overflows int64");
        const std::string vA = valueOrMarker(changesA, widthA, prev, endTimeA, name + " A");
        const std::string vB = valueOrMarker(changesB, widthB, bTime, endTimeB, name + " B");
        const bool segInRange = (prev < endTimeA && bTime >= 0 && bTime < endTimeB);
        if (vA != vB) {
            if (inMismatch && segInRange == inRangeMismatch) {
                cur.end = next;
            } else {
                flush();
                cur = {prev, next, vA, vB};
                inMismatch = true;
                inRangeMismatch = segInRange;
            }
        } else {
            flush();
        }
        prev = next;
    }
    flush();
    return res;
}

VcdComparison compareVcds(const flow::Vcd& a, const flow::Vcd& b, const CompareOptions& opts,
                          const std::set<std::string>& selectedSignals) {
    if (opts.timeTolerance < 0) throw std::runtime_error("compareVcds: timeTolerance cannot be negative");
    if (a.endTime < 0 || b.endTime < 0) throw std::runtime_error("compareVcds: VCD endTime cannot be negative");

    int64_t fA = 1, fB = 1;
    double commonUnit = 1e-9;
    if (!computeTimescaleFactors(a.secondsPerUnit, b.secondsPerUnit, &fA, &fB, &commonUnit))
        throw std::runtime_error("compareVcds: incompatible timescales (" + std::to_string(a.secondsPerUnit) +
                                 " vs " + std::to_string(b.secondsPerUnit) + ")");

    int64_t endA = 0, endB = 0;
    if (!checkedMul(a.endTime, fA, &endA) || !checkedMul(b.endTime, fB, &endB))
        throw std::runtime_error("compareVcds: endTime overflows int64 after timescale alignment");

    std::map<std::string, const flow::VcdSignal*> mapA, mapB;
    for (const auto& s : a.vars)
        if (selectedSignals.empty() || selectedSignals.count(s.name)) mapA[s.name] = &s;
    for (const auto& s : b.vars)
        if (selectedSignals.empty() || selectedSignals.count(s.name)) mapB[s.name] = &s;

    if (!selectedSignals.empty()) {
        for (const auto& want : selectedSignals) {
            if (!mapA.count(want) && !mapB.count(want))
                throw std::runtime_error("compareVcds: requested signal '" + want + "' is missing from both dumps");
        }
    }

    VcdComparison out;
    out.secondsPerUnit = commonUnit;
    out.endTimeA = endA;
    out.endTimeB = endB;
    int64_t alignedEndB = 0;
    if (!checkedSub(endB, opts.timeOffset, &alignedEndB))
        throw std::runtime_error("compareVcds: timeOffset overflows int64");
    out.unequalEndTime = (endA != alignedEndB);

    std::set<std::string> allNames;
    for (const auto& kv : mapA) allNames.insert(kv.first);
    for (const auto& kv : mapB) allNames.insert(kv.first);

    for (const auto& name : allNames) {
        const auto ia = mapA.find(name);
        const auto ib = mapB.find(name);
        if (ia != mapA.end() && ib == mapB.end()) {
            out.onlyInA.push_back(name);
        } else if (ia == mapA.end() && ib != mapB.end()) {
            out.onlyInB.push_back(name);
        } else if (ia->second->width != ib->second->width) {
            out.widthMismatch.push_back(name);
        } else {
            const auto caIt = a.changes.find(ia->second->code);
            const auto cbIt = b.changes.find(ib->second->code);
            const auto ca = scaleChanges(caIt == a.changes.end() ? emptyChanges() : caIt->second, fA, name + " A");
            const auto cb = scaleChanges(cbIt == b.changes.end() ? emptyChanges() : cbIt->second, fB, name + " B");
            SignalComparison sc = compareSignals(name, ia->second->width, ca, endA, ib->second->width, cb, endB, opts);
            out.totalMismatchCount += sc.mismatchCount;
            out.comparisons.push_back(std::move(sc));
        }
    }
    return out;
}

VcdComparison compareVcdFiles(const std::string& pathA, const std::string& pathB, const CompareOptions& opts,
                              const std::set<std::string>& selectedSignals) {
    const flow::Vcd a = flow::readVcd(pathA, false, selectedSignals);
    const flow::Vcd b = flow::readVcd(pathB, false, selectedSignals);
    return compareVcds(a, b, opts, selectedSignals);
}

QJsonObject busToJson(const BusDef& bus) {
    validateBusStruct(bus);
    QJsonArray members;
    for (const std::string& m : bus.members) members.append(QString::fromStdString(m));
    return QJsonObject{
        {"name", QString::fromStdString(bus.name)},
        {"members", members},
        {"radix", QString::fromStdString(busRadixName(bus.radix))},
        {"reversed", bus.reversed},
        {"expanded", bus.expanded},
        {"signed", bus.isSigned},
    };
}

BusDef busFromJson(const QJsonObject& obj) {
    static const std::set<std::string> kKeys = {"name", "members", "radix", "reversed", "expanded", "signed"};
    checkExactKeys(obj, kKeys, "bus JSON");
    BusDef bus;
    bus.name = requireString(obj, "name", "bus JSON");
    const QJsonValue mv = obj.value(QLatin1String("members"));
    if (!mv.isArray()) throw std::runtime_error("bus JSON: 'members' must be an array of strings");
    const QJsonArray arr = mv.toArray();
    for (const QJsonValue& item : arr) {
        if (!item.isString()) throw std::runtime_error("bus JSON: every entry in 'members' must be a string");
        bus.members.push_back(item.toString().toStdString());
    }
    bus.radix = parseBusRadix(requireString(obj, "radix", "bus JSON"));
    bus.reversed = requireBool(obj, "reversed", "bus JSON");
    bus.expanded = requireBool(obj, "expanded", "bus JSON");
    bus.isSigned = requireBool(obj, "signed", "bus JSON");
    validateBusStruct(bus);
    return bus;
}

QJsonObject derivedSignalToJson(const DerivedSignalDef& def) {
    validateDerivedStruct(def);
    QJsonObject obj{
        {"name", QString::fromStdString(def.name)},
        {"op", QString::fromStdString(logicOpName(def.op))},
        {"lhs", QString::fromStdString(def.lhs)},
    };
    if (def.op != LogicOp::Not) obj.insert(QLatin1String("rhs"), QString::fromStdString(def.rhs));
    return obj;
}

DerivedSignalDef derivedSignalFromJson(const QJsonObject& obj) {
    static const std::set<std::string> kKeys = {"name", "op", "lhs", "rhs"};
    checkExactKeys(obj, kKeys, "derived signal JSON");
    DerivedSignalDef def;
    def.name = requireString(obj, "name", "derived signal JSON");
    def.op = parseLogicOp(requireString(obj, "op", "derived signal JSON"));
    def.lhs = requireString(obj, "lhs", "derived signal JSON");
    if (obj.contains(QLatin1String("rhs"))) {
        const QJsonValue rv = obj.value(QLatin1String("rhs"));
        if (!rv.isString()) throw std::runtime_error("derived signal JSON: 'rhs' must be a string");
        def.rhs = rv.toString().toStdString();
    }
    validateDerivedStruct(def);
    return def;
}

QJsonObject waveOpsStateToJson(const WaveOpsState& state) {
    QJsonArray buses;
    QJsonArray derived;
    std::set<std::string> names;
    for (const auto& b : state.buses) {
        validateBusStruct(b);
        if (!names.insert(b.name).second)
            throw std::runtime_error("wave ops state: duplicate name '" + b.name + "'");
        buses.append(busToJson(b));
    }
    for (const auto& d : state.derived) {
        validateDerivedStruct(d);
        if (!names.insert(d.name).second)
            throw std::runtime_error("wave ops state: duplicate name '" + d.name + "'");
        derived.append(derivedSignalToJson(d));
    }
    return QJsonObject{
        {"version", 1},
        {"buses", buses},
        {"derived", derived},
    };
}

WaveOpsState waveOpsStateFromJson(const QJsonObject& obj) {
    static const std::set<std::string> kKeys = {"version", "buses", "derived"};
    checkExactKeys(obj, kKeys, "wave ops state JSON");
    const QJsonValue vv = obj.value(QLatin1String("version"));
    if (!vv.isDouble() || vv.toDouble() != 1.0)
        throw std::runtime_error("wave ops state JSON: 'version' must be 1");
    const QJsonValue bv = obj.value(QLatin1String("buses"));
    const QJsonValue dv = obj.value(QLatin1String("derived"));
    if (!bv.isArray()) throw std::runtime_error("wave ops state JSON: 'buses' must be an array");
    if (!dv.isArray()) throw std::runtime_error("wave ops state JSON: 'derived' must be an array");

    WaveOpsState state;
    std::set<std::string> names;
    for (const QJsonValue& item : bv.toArray()) {
        if (!item.isObject()) throw std::runtime_error("wave ops state JSON: each bus entry must be an object");
        BusDef b = busFromJson(item.toObject());
        if (!names.insert(b.name).second)
            throw std::runtime_error("wave ops state JSON: duplicate name '" + b.name + "'");
        state.buses.push_back(std::move(b));
    }
    for (const QJsonValue& item : dv.toArray()) {
        if (!item.isObject()) throw std::runtime_error("wave ops state JSON: each derived entry must be an object");
        DerivedSignalDef d = derivedSignalFromJson(item.toObject());
        if (!names.insert(d.name).second)
            throw std::runtime_error("wave ops state JSON: duplicate name '" + d.name + "'");
        state.derived.push_back(std::move(d));
    }
    return state;
}

}  // namespace app
