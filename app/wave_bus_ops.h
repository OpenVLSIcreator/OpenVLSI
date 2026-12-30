#pragma once
// Pure bus, 4-state logic, overlapping transaction lane, and comparison operations over flow::Vcd.
// Fails closed on invalid names, duplicate or missing signals, bad radices, bad slices, width mismatches,
// real-valued inputs, non-finite/reversed transaction times, and malformed JSON.
#include "flow/vcd.h"

#include <QJsonObject>

#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace app {

enum class BusRadix { Bin, Oct, Hex, Uint, Sint, Ascii };

std::string busRadixName(BusRadix radix);
BusRadix parseBusRadix(const std::string& text);

// members are ordered MSB to LSB; each entry is either an exact VcdSignal name or "<signal>[<bit>]".
// isSigned is stored metadata (JSON key "signed"); formatBusValue follows the requested radix strictly.
struct BusDef {
    std::string name;
    std::vector<std::string> members;
    BusRadix radix = BusRadix::Hex;
    bool reversed = false;
    bool expanded = false;
    bool isSigned = false;
};

void validateBus(const flow::Vcd& vcd, const BusDef& bus);
int busWidth(const flow::Vcd& vcd, const BusDef& bus);

BusDef createBus(const flow::Vcd& vcd, const std::string& name, const std::vector<std::string>& members,
                 BusRadix radix = BusRadix::Hex, bool isSigned = false);
BusDef editBus(const flow::Vcd& vcd, const BusDef& bus, const std::string& newName,
               const std::vector<std::string>& newMembers, BusRadix newRadix, bool newSigned);
// Standard HDL inclusive bounds: 0 <= lsb <= msb < width, where 0 is LSB (rightmost member).
BusDef sliceBus(const BusDef& bus, int msb, int lsb);
BusDef sliceBus(const flow::Vcd& vcd, const BusDef& bus, int msb, int lsb);
// Reverses member order and toggles reversed so calling reverseBus twice restores the original BusDef.
BusDef reverseBus(const BusDef& bus);
BusDef expandBus(const BusDef& bus);
BusDef collapseBus(const BusDef& bus);

// Merged MSB-first bit-string change stream for a bus across vcd (left-extended per VCD rules).
std::vector<flow::VcdChange> busChanges(const flow::Vcd& vcd, const BusDef& bus);
// Virtual VcdSignal representing the collapsed bus (optional outChanges filled with busChanges).
flow::VcdSignal busSignal(const flow::Vcd& vcd, const BusDef& bus,
                          std::vector<flow::VcdChange>* outChanges = nullptr);
// Per-bit virtual VcdSignal rows ordered deterministically MSB to LSB (optional outChanges keyed by signal.code).
std::vector<flow::VcdSignal> expandBusRows(const flow::Vcd& vcd, const BusDef& bus,
                                           std::map<std::string, std::vector<flow::VcdChange>>* outChanges = nullptr);

// Formats a 4-state MSB-first bit string (0/1/x/z). Unknown (x) and high-Z (z) propagate honestly instead of becoming 0.
std::string formatBusValue(const std::string& bits, BusRadix radix);

// ── 4-state derived logic signals ─────────────────────────────────────────────────────────────────────────────────
enum class LogicOp { And, Or, Xor, Not, Eq };

std::string logicOpName(LogicOp op);
LogicOp parseLogicOp(const std::string& text);

char logicNot4(char a);
char logicAnd4(char a, char b);
char logicOr4(char a, char b);
char logicXor4(char a, char b);
// Evaluates a 4-state op on MSB-first bit strings. Eq returns 1 bit ("0", "1", or "x").
std::string evalLogicBits(LogicOp op, const std::string& a, const std::string& b = {});

struct DerivedSignalDef {
    std::string name;
    LogicOp op = LogicOp::And;
    std::string lhs;  // signal name, bit reference "<signal>[<bit>]", or bus name from buses
    std::string rhs;  // must be empty for Not; required and same width as lhs for binary ops
};

struct DerivedSignal {
    DerivedSignalDef def;
    flow::VcdSignal signal;
    std::vector<flow::VcdChange> changes;
};

DerivedSignal deriveLogicSignal(const flow::Vcd& vcd, const DerivedSignalDef& def,
                                const std::vector<BusDef>& buses = {});

// ── Overlapping transaction lanes ─────────────────────────────────────────────────────────────────────────────────
struct Transaction {
    std::string label;
    double startTime = 0.0;
    double endTime = 0.0;
    std::string color;
    std::string meta;
};

struct PlacedTransaction {
    Transaction tx;
    size_t originalIndex = 0;
    int lane = 0;
};

struct CollapsedSpan {
    double startTime = 0.0;
    double endTime = 0.0;
    int overlapCount = 0;                  // peak simultaneous overlap depth within this span
    std::vector<size_t> transactionIndices;
    std::string badge;                     // "" when overlapCount <= 1, else "<overlapCount>x"
};

struct TransactionLayout {
    bool expanded = true;
    int laneCount = 0;                     // minimum non-overlapping lanes (equals peak simultaneous overlap)
    int maxOverlap = 0;
    std::vector<PlacedTransaction> placed; // sorted by startTime, endTime, originalIndex
    std::vector<CollapsedSpan> collapsed;  // merged spans sorted by startTime
};

TransactionLayout layoutTransactionLanes(const std::vector<Transaction>& transactions, bool expanded = true);

// ── Signal and VCD comparison ─────────────────────────────────────────────────────────────────────────────────────
struct CompareOptions {
    int64_t timeOffset = 0;    // compares A(t) against B(t + timeOffset), in the common (finer) timescale units
    int64_t timeTolerance = 0; // >= 0; ignores in-range transient mismatches with duration (end - start) <= timeTolerance
};

struct MismatchInterval {
    int64_t start = 0;  // inclusive
    int64_t end = 0;    // exclusive
    std::string valueA; // "<before>" / "<ended>" outside A's recorded range
    std::string valueB; // "<before>" / "<ended>" outside B's recorded range
};

struct SignalComparison {
    std::string name;
    int width = 0;
    int64_t endTimeA = 0;
    int64_t endTimeB = 0;
    int64_t commonEnd = 0;
    int64_t compareEnd = 0;
    bool unequalEndTime = false;
    std::vector<MismatchInterval> mismatches;
    int64_t mismatchCount = 0;
    int64_t totalMismatchDuration = 0;

    bool matches() const { return !unequalEndTime && mismatchCount == 0; }
    // First mismatch interval with start > cursor (pass -1 to find a mismatch starting at 0).
    std::optional<MismatchInterval> nextMismatch(int64_t cursor) const;
};

SignalComparison compareSignals(const std::string& name, int widthA, const std::vector<flow::VcdChange>& changesA,
                                int64_t endTimeA, int widthB, const std::vector<flow::VcdChange>& changesB,
                                int64_t endTimeB, const CompareOptions& opts = {});

struct VcdComparison {
    double secondsPerUnit = 1e-9;
    int64_t endTimeA = 0;
    int64_t endTimeB = 0;
    bool unequalEndTime = false;
    std::vector<std::string> onlyInA;
    std::vector<std::string> onlyInB;
    std::vector<std::string> widthMismatch;
    std::vector<SignalComparison> comparisons;
    int64_t totalMismatchCount = 0;

    bool allMatch() const {
        return onlyInA.empty() && onlyInB.empty() && widthMismatch.empty() && !unequalEndTime &&
               totalMismatchCount == 0;
    }
};

VcdComparison compareVcds(const flow::Vcd& a, const flow::Vcd& b, const CompareOptions& opts = {},
                          const std::set<std::string>& selectedSignals = {});
VcdComparison compareVcdFiles(const std::string& pathA, const std::string& pathB, const CompareOptions& opts = {},
                              const std::set<std::string>& selectedSignals = {});

// ── Fail-closed JSON round-trip ───────────────────────────────────────────────────────────────────────────────────
QJsonObject busToJson(const BusDef& bus);
BusDef busFromJson(const QJsonObject& obj);

QJsonObject derivedSignalToJson(const DerivedSignalDef& def);
DerivedSignalDef derivedSignalFromJson(const QJsonObject& obj);

struct WaveOpsState {
    std::vector<BusDef> buses;
    std::vector<DerivedSignalDef> derived;
};

QJsonObject waveOpsStateToJson(const WaveOpsState& state);
WaveOpsState waveOpsStateFromJson(const QJsonObject& obj);

}  // namespace app
