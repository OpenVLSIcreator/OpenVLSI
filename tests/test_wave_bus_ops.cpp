// test_wave_bus_ops: bus definitions/transforms, 6 radices with 4-state x/z, exact IEEE 4-state logic tables,
// overlapping transaction lane coloring + collapse badge, signal/VCD comparison + nextMismatch, JSON round-trip,
// and fail-closed refusals.
#include "app/wave_bus_ops.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

using namespace app;

static int g_pass = 0;
static int g_fail = 0;

static void check(bool ok, const std::string& what) {
    if (ok) ++g_pass;
    else ++g_fail;
    std::printf("  [%s] %s\n", ok ? "PASS" : "FAIL", what.c_str());
}

template <class F>
static void refuses(F&& fn, const std::string& expectedSubstr, const std::string& label) {
    std::string got = "no error";
    try {
        fn();
    } catch (const std::exception& e) {
        got = e.what();
    }
    const bool ok = got.find(expectedSubstr) != std::string::npos;
    check(ok, "refused " + label + " (" + got + ")");
}

static flow::Vcd makeGoldenVcd() {
    flow::Vcd v;
    v.secondsPerUnit = 1e-9;
    v.endTime = 40;
    v.vars = {
        {"tb.a", 1, "a"},
        {"tb.b", 1, "b"},
        {"tb.c", 1, "c"},
        {"tb.d", 1, "d"},
        {"tb.data", 4, "D"},
        {"tb.mask", 4, "M"},
        {"tb.r", 1, "R"},
    };
    // Build a 4-bit bus {d, c, b, a} = MSB->LSB with known values, x, and z transitions.
    // t=0: 0101 (5), t=10: 1001 (-7 signed, 9 unsigned), t=20: 1x01, t=30: 1z01
    v.changes["d"] = {{0, "0"}, {10, "1"}, {20, "1"}, {30, "1"}};
    v.changes["c"] = {{0, "1"}, {10, "0"}, {20, "x"}, {30, "z"}};
    v.changes["b"] = {{0, "0"}, {10, "0"}, {20, "0"}, {30, "0"}};
    v.changes["a"] = {{0, "1"}, {10, "1"}, {20, "1"}, {30, "1"}};
    // data uses VCD short encoding (left-extended): b101 -> 0101, bx1 -> xxx1, bz0 -> zzz0
    v.changes["D"] = {{0, "101"}, {10, "1010"}, {20, "x1"}, {30, "z0"}};
    v.changes["M"] = {{0, "1100"}, {10, "1010"}, {20, "0001"}, {30, "0011"}};
    v.changes["R"] = {{0, "r3.14"}};
    return v;
}

static void writeTextFile(const std::filesystem::path& p, const std::string& text) {
    std::ofstream f(p);
    if (!f) throw std::runtime_error("cannot write " + p.string());
    f << text;
}

static void testBusOps() {
    std::printf("== Bus create/edit/slice/reverse/expand/collapse ==\n");
    const flow::Vcd v = makeGoldenVcd();

    BusDef bus = createBus(v, "nibble", {"tb.d", "tb.c", "tb.b", "tb.a"}, BusRadix::Hex, false);
    check(busWidth(v, bus) == 4, "busWidth == 4");
    const auto ch = busChanges(v, bus);
    check(ch.size() == 4, "busChanges has 4 transitions");
    check(ch[0].time == 0 && ch[0].value == "0101", "bus t=0 is 0101");
    check(ch[1].time == 10 && ch[1].value == "1001", "bus t=10 is 1001");
    check(ch[2].time == 20 && ch[2].value == "1x01", "bus t=20 is 1x01");
    check(ch[3].time == 30 && ch[3].value == "1z01", "bus t=30 is 1z01");

    // Collapsed virtual signal
    std::vector<flow::VcdChange> collapsedCh;
    const flow::VcdSignal collapsedSig = busSignal(v, bus, &collapsedCh);
    check(collapsedSig.name == "nibble" && collapsedSig.width == 4 && collapsedCh.size() == 4, "busSignal metadata and changes");

    // Bit-select member reference + VCD left-extension
    BusDef dataBus = createBus(v, "data_ref", {"tb.data[3]", "tb.data[2]", "tb.data[1]", "tb.data[0]"}, BusRadix::Bin);
    const auto dch = busChanges(v, dataBus);
    check(dch.size() == 4 && dch[0].value == "0101" && dch[1].value == "1010" && dch[2].value == "xxx1" && dch[3].value == "zzz0",
          "bit-select bus matches VCD left-extension for 0/x/z");

    // Edit bus
    BusDef edited = editBus(v, bus, "nib_s", {"tb.d", "tb.c", "tb.b", "tb.a"}, BusRadix::Sint, true);
    check(edited.name == "nib_s" && edited.radix == BusRadix::Sint && edited.isSigned, "editBus updates name/radix/signed");

    // Slice (member-based and vcd-flattened)
    BusDef sl = sliceBus(bus, 2, 1);
    check(sl.name == "nibble[2:1]" && sl.members == std::vector<std::string>({"tb.c", "tb.b"}), "sliceBus(2,1) selects MSB->LSB {c,b}");
    BusDef sl1 = sliceBus(bus, 3, 3);
    check(sl1.name == "nibble[3]" && sl1.members == std::vector<std::string>({"tb.d"}), "sliceBus(3,3) selects single bit d");
    BusDef packed = createBus(v, "packed", {"tb.data"}, BusRadix::Hex);
    BusDef packedSlice = sliceBus(v, packed, 2, 1);
    check(packedSlice.members == std::vector<std::string>({"tb.data[2]", "tb.data[1]"}), "sliceBus(vcd) expands multi-bit member");
    const auto psch = busChanges(v, packedSlice);
    check(psch[0].value == "10" && psch[1].value == "01" && psch[2].value == "xx" && psch[3].value == "zz", "sliced packed bus changes match");

    // Reverse is an involution
    BusDef rev = reverseBus(bus);
    check(rev.reversed && rev.members == std::vector<std::string>({"tb.a", "tb.b", "tb.c", "tb.d"}), "reverseBus flips members and flag");
    const auto rch = busChanges(v, rev);
    check(rch[0].value == "1010" && rch[1].value == "1001" && rch[2].value == "10x1" && rch[3].value == "10z1", "reversed bus sample order");
    BusDef unrev = reverseBus(rev);
    check(!unrev.reversed && unrev.members == bus.members, "reverseBus twice restores original");

    // Expand / collapse
    BusDef ex = expandBus(bus);
    check(ex.expanded && !collapseBus(ex).expanded, "expandBus/collapseBus toggle expanded flag");
    std::map<std::string, std::vector<flow::VcdChange>> bitChanges;
    const auto rows = expandBusRows(v, ex, &bitChanges);
    check(rows.size() == 4, "expandBusRows returns 4 rows");
    check(rows[0].name == "nibble[3]" && rows[1].name == "nibble[2]" && rows[2].name == "nibble[1]" && rows[3].name == "nibble[0]",
          "expandBusRows deterministic MSB->LSB order");
    check(bitChanges.at(rows[1].code).size() == 4 && bitChanges.at(rows[1].code)[2].value == "x" && bitChanges.at(rows[1].code)[3].value == "z",
          "expanded bit row preserves x/z transitions");
    // Multi-bit expandBusRows
    std::map<std::string, std::vector<flow::VcdChange>> packedBitChanges;
    const auto packedRows = expandBusRows(v, packed, &packedBitChanges);
    check(packedRows.size() == 4 && packedRows[0].name == "packed[3]" && packedRows[3].name == "packed[0]" &&
              packedBitChanges.at(packedRows[0].code)[2].value == "x" && packedBitChanges.at(packedRows[0].code)[3].value == "z",
          "expandBusRows decomposes multi-bit member MSB->LSB");

    // Refusals
    refuses([&] { createBus(v, "", {"tb.a"}); }, "cannot be empty", "empty bus name");
    refuses([&] { createBus(v, "bad", {}); }, "at least one member", "empty members");
    refuses([&] { createBus(v, "dup", {"tb.a", "tb.a"}); }, "duplicate member", "duplicate member");
    refuses([&] { createBus(v, "miss", {"tb.nope"}); }, "missing signal", "missing signal");
    refuses([&] { createBus(v, "oob", {"tb.data[4]"}); }, "out of range", "bit index out of range");
    refuses([&] { createBus(v, "neg", {"tb.data[-1]"}); }, "malformed bit reference", "negative bit index");
    refuses([&] { createBus(v, "real", {"tb.r"}); }, "real value", "real-valued signal in digital bus");
    refuses([&] { createBus(v, "badradix", {"tb.a"}, static_cast<BusRadix>(99)); }, "invalid radix", "out-of-range radix enum");
    refuses([&] { parseBusRadix("dec"); }, "invalid radix", "bad radix string");
    refuses([&] { sliceBus(bus, 1, 2); }, "must be >= lsb", "slice msb < lsb");
    refuses([&] { sliceBus(bus, 2, -1); }, "cannot be negative", "slice lsb < 0");
    refuses([&] { sliceBus(bus, 4, 0); }, "out of range", "slice msb >= width");
}

static void testRadices() {
    std::printf("== 6 Radices + two's complement + ASCII + x/z ==\n");
    check(formatBusValue("1010", BusRadix::Bin) == "1010", "bin 1010");
    check(formatBusValue("1X0Z", BusRadix::Bin) == "1x0z", "bin normalizes X/Z");
    check(formatBusValue("101011", BusRadix::Oct) == "53", "oct 101011 -> 53");
    check(formatBusValue("1011", BusRadix::Oct) == "13", "oct 1011 -> 13 (partial top group)");
    check(formatBusValue("101x00", BusRadix::Oct) == "5x", "oct propagates x");
    check(formatBusValue("101z11", BusRadix::Oct) == "5z", "oct propagates z");
    check(formatBusValue("10101111", BusRadix::Hex) == "af", "hex 10101111 -> af");
    check(formatBusValue("1011x001z010", BusRadix::Hex) == "bxz", "hex propagates x and z per nibble");
    check(formatBusValue("1010", BusRadix::Uint) == "10", "uint 1010 -> 10");
    check(formatBusValue("11111111", BusRadix::Uint) == "255", "uint 8-bit 255");
    check(formatBusValue("1" + std::string(64, '0'), BusRadix::Uint) == "18446744073709551616", "uint >64-bit exact");
    check(formatBusValue("10x0", BusRadix::Uint) == "x", "uint propagates x");
    check(formatBusValue("10z0", BusRadix::Uint) == "z", "uint propagates z");
    check(formatBusValue("0111", BusRadix::Sint) == "7", "sint 0111 -> 7");
    check(formatBusValue("1000", BusRadix::Sint) == "-8", "sint 1000 -> -8");
    check(formatBusValue("1111", BusRadix::Sint) == "-1", "sint 1111 -> -1");
    check(formatBusValue("10000000", BusRadix::Sint) == "-128", "sint 8-bit min -> -128");
    check(formatBusValue("1", BusRadix::Sint) == "-1", "sint 1-bit 1 -> -1");
    check(formatBusValue("0", BusRadix::Sint) == "0", "sint 1-bit 0 -> 0");
    check(formatBusValue("1" + std::string(64, '0'), BusRadix::Sint) == "-18446744073709551616", "sint >64-bit min exact");
    check(formatBusValue("1x00", BusRadix::Sint) == "x", "sint propagates x");
    check(formatBusValue("1z00", BusRadix::Sint) == "z", "sint propagates z");
    check(formatBusValue("0100000101000010", BusRadix::Ascii) == "AB", "ascii 0x4142 -> AB");
    check(formatBusValue("0100000100001010", BusRadix::Ascii) == "A\\x0a", "ascii escapes non-printable");
    check(formatBusValue("01000001xxxx0000zzzz0000", BusRadix::Ascii) == "Axz", "ascii propagates x and z per byte");
    check(formatBusValue("1000001", BusRadix::Ascii) == "A", "ascii 7-bit A");
    refuses([] { formatBusValue("", BusRadix::Hex); }, "empty bit string", "empty formatBusValue");
    refuses([] { formatBusValue("1020", BusRadix::Hex); }, "invalid bit character", "invalid digit '2'");
    refuses([] { formatBusValue("r1.5", BusRadix::Hex); }, "real value", "real string in formatBusValue");
}

static void testLogicOps() {
    std::printf("== True IEEE 4-state logic tables (&, |, ^, ~, ==) ==\n");
    const char vals[4] = {'0', '1', 'x', 'z'};
    const char expNot[4] = {'1', '0', 'x', 'x'};
    const char expAnd[4][4] = {
        {'0', '0', '0', '0'},
        {'0', '1', 'x', 'x'},
        {'0', 'x', 'x', 'x'},
        {'0', 'x', 'x', 'x'},
    };
    const char expOr[4][4] = {
        {'0', '1', 'x', 'x'},
        {'1', '1', '1', '1'},
        {'x', '1', 'x', 'x'},
        {'x', '1', 'x', 'x'},
    };
    const char expXor[4][4] = {
        {'0', '1', 'x', 'x'},
        {'1', '0', 'x', 'x'},
        {'x', 'x', 'x', 'x'},
        {'x', 'x', 'x', 'x'},
    };
    const char expEq[4][4] = {
        {'1', '0', 'x', 'x'},
        {'0', '1', 'x', 'x'},
        {'x', 'x', 'x', 'x'},
        {'x', 'x', 'x', 'x'},
    };

    bool notOk = true, andOk = true, orOk = true, xorOk = true, eqOk = true;
    for (int i = 0; i < 4; ++i) {
        if (logicNot4(vals[i]) != expNot[i]) notOk = false;
        if (evalLogicBits(LogicOp::Not, std::string(1, vals[i])) != std::string(1, expNot[i])) notOk = false;
        for (int j = 0; j < 4; ++j) {
            const std::string a(1, vals[i]), b(1, vals[j]);
            if (logicAnd4(vals[i], vals[j]) != expAnd[i][j] || evalLogicBits(LogicOp::And, a, b) != std::string(1, expAnd[i][j])) andOk = false;
            if (logicOr4(vals[i], vals[j]) != expOr[i][j] || evalLogicBits(LogicOp::Or, a, b) != std::string(1, expOr[i][j])) orOk = false;
            if (logicXor4(vals[i], vals[j]) != expXor[i][j] || evalLogicBits(LogicOp::Xor, a, b) != std::string(1, expXor[i][j])) xorOk = false;
            if (evalLogicBits(LogicOp::Eq, a, b) != std::string(1, expEq[i][j])) eqOk = false;
        }
    }
    check(notOk, "complete 4-state ~ truth table");
    check(andOk, "complete 4x4 4-state & truth table (incl. 0&x=0, 0&z=0)");
    check(orOk, "complete 4x4 4-state | truth table (incl. 1|x=1, 1|z=1)");
    check(xorOk, "complete 4x4 4-state ^ truth table");
    check(eqOk, "complete 4x4 4-state == truth table");
    check(evalLogicBits(LogicOp::Eq, "0x", "10") == "0", "multi-bit == returns 0 when any bit is known-different");
    check(evalLogicBits(LogicOp::Eq, "0x", "00") == "x", "multi-bit == returns x when no known diff and x present");

    const flow::Vcd v = makeGoldenVcd();
    const BusDef nib = createBus(v, "nib", {"tb.d", "tb.c", "tb.b", "tb.a"}, BusRadix::Hex);
    const DerivedSignal dAnd = deriveLogicSignal(v, {"nib_and_mask", LogicOp::And, "nib", "tb.mask"}, {nib});
    check(dAnd.signal.width == 4 && dAnd.changes.size() == 3, "deriveLogicSignal & on bus vs signal deduplicates t=30");
    // t=0: 0101 & 1100 = 0100; t=10: 1001 & 1010 = 1000; t=20: 1x01 & 0001 = 0001; t=30: 1z01 & 0011 = 0001 (deduped!)
    check(dAnd.changes[0].value == "0100" && dAnd.changes[1].value == "1000" && dAnd.changes[2].value == "0001",
          "deriveLogicSignal & values match (incl. x&0=0, z&0=0)");

    const DerivedSignal dEq = deriveLogicSignal(v, {"eq_sig", LogicOp::Eq, "nib", "tb.mask"}, {nib});
    check(dEq.signal.width == 1 && dEq.changes.size() == 1 && dEq.changes[0].time == 0 && dEq.changes[0].value == "0",
          "deriveLogicSignal == returns 1-bit 0 at all times (even t=20/30 where known bit differs)");

    const DerivedSignal dNot = deriveLogicSignal(v, {"inv_c", LogicOp::Not, "tb.c", ""});
    check(dNot.signal.width == 1 && dNot.changes.size() == 3 && dNot.changes[0].value == "0" &&
              dNot.changes[1].value == "1" && dNot.changes[2].value == "x",
          "deriveLogicSignal ~ maps z -> x and deduplicates x/z");

    refuses([&] { deriveLogicSignal(v, {"bad_w", LogicOp::And, "tb.a", "tb.mask"}); }, "width mismatch", "logic width mismatch");
    refuses([&] { deriveLogicSignal(v, {"bad_not", LogicOp::Not, "tb.a", "tb.b"}); }, "must not have a right operand", "unary ~ with rhs");
    refuses([&] { deriveLogicSignal(v, {"bad_bin", LogicOp::Or, "tb.a", ""}); }, "requires a right operand", "binary | missing rhs");
    refuses([&] { parseLogicOp("&&"); }, "invalid logic operator", "bad logic op string");
    refuses([&] { deriveLogicSignal(v, {"bad_miss", LogicOp::Xor, "tb.a", "tb.zzz"}); }, "missing signal", "logic missing signal");
}

static void testTransactions() {
    std::printf("== Transaction lane coloring (3-way & nested) + collapse badge ==\n");
    const std::vector<Transaction> txs = {
        {"outer", 0.0, 20.0, "#2255aa", "axi"},
        {"nested1", 2.0, 12.0, "#22aa55", "r0"},
        {"nested2", 4.0, 8.0, "#aa5522", "r1"},
        {"reuse", 12.0, 18.0, "#5522aa", "r2"},
        {"solo", 25.0, 30.0, "#888888", "idle"},
    };
    const TransactionLayout ex = layoutTransactionLanes(txs, true);
    check(ex.expanded && ex.laneCount == 3 && ex.maxOverlap == 3, "3-way nested transactions use minimum 3 lanes");
    check(ex.placed[0].lane == 0 && ex.placed[1].lane == 1 && ex.placed[2].lane == 2 &&
              ex.placed[3].lane == 1 && ex.placed[4].lane == 0,
          "greedy coloring reuses lane 1 at adjacent t=12 and lane 0 at t=25");

    const TransactionLayout col = layoutTransactionLanes(txs, false);
    check(!col.expanded && col.collapsed.size() == 2, "collapse merges overlapping group into 1 span + 1 solo span");
    check(col.collapsed[0].startTime == 0.0 && col.collapsed[0].endTime == 20.0 &&
              col.collapsed[0].overlapCount == 3 && col.collapsed[0].badge == "3x" &&
              col.collapsed[0].transactionIndices.size() == 4,
          "collapsed group reports exact peak overlapCount=3 and badge 3x");
    check(col.collapsed[1].startTime == 25.0 && col.collapsed[1].endTime == 30.0 &&
              col.collapsed[1].overlapCount == 1 && col.collapsed[1].badge.empty(),
          "collapsed solo span has overlapCount=1 and empty badge");

    // Staggered chain: 3 transactions total, peak overlap only 2
    const TransactionLayout chain = layoutTransactionLanes({{"a", 0, 6, "", ""}, {"b", 4, 10, "", ""}, {"c", 8, 14, "", ""}}, false);
    check(chain.laneCount == 2 && chain.collapsed.size() == 1 && chain.collapsed[0].overlapCount == 2 &&
              chain.collapsed[0].badge == "2x" && chain.collapsed[0].transactionIndices.size() == 3,
          "staggered chain uses 2 lanes and badge 2x (3 merged)");

    // Zero-duration point overlap semantics
    const TransactionLayout pts = layoutTransactionLanes({{"p1", 5, 5, "", ""}, {"p2", 5, 5, "", ""}, {"q", 0, 5, "", ""}}, false);
    check(pts.laneCount == 2 && pts.collapsed.size() == 2 && pts.collapsed[1].overlapCount == 2 &&
              pts.collapsed[1].badge == "2x",
          "coincident point transactions overlap each other without overlapping preceding half-open [0,5)");

    check(layoutTransactionLanes({}).laneCount == 0, "empty transaction list -> 0 lanes");

    // Refusals
    refuses([] { layoutTransactionLanes({{"bad", 10.0, 5.0, "", ""}}); }, "must be >=", "transaction end < start");
    refuses([] { layoutTransactionLanes({{"nan", std::numeric_limits<double>::quiet_NaN(), 5.0, "", ""}}); }, "finite", "NaN startTime");
    refuses([] { layoutTransactionLanes({{"inf", 0.0, std::numeric_limits<double>::infinity(), "", ""}}); }, "finite", "Inf endTime");
    refuses([] { layoutTransactionLanes({{"", 0.0, 1.0, "", ""}}); }, "label cannot be empty", "empty transaction label");
}

static void testComparisons() {
    std::printf("== Signal & VCD comparison + tolerance/offset + nextMismatch ==\n");
    const std::vector<flow::VcdChange> sigA = {{0, "0"}, {10, "1"}, {20, "0"}, {30, "1"}, {40, "0"}};
    const std::vector<flow::VcdChange> sigB = {{0, "0"}, {12, "1"}, {20, "0"}, {30, "x"}, {40, "0"}};
    const SignalComparison cmp = compareSignals("tb.sig", 1, sigA, 50, 1, sigB, 50);
    check(!cmp.matches() && cmp.mismatchCount == 2 && cmp.totalMismatchDuration == 12,
          "exact compare finds [10,12) and [30,40) with total duration 12");
    check(cmp.mismatches[0].start == 10 && cmp.mismatches[0].end == 12 &&
              cmp.mismatches[1].start == 30 && cmp.mismatches[1].end == 40,
          "mismatch interval bounds exact");

    const auto n0 = cmp.nextMismatch(-1);
    const auto n1 = cmp.nextMismatch(10);
    const auto n2 = cmp.nextMismatch(30);
    check(n0 && n0->start == 10 && n1 && n1->start == 30 && !n2, "nextMismatch steps through intervals and stops");

    // Tolerance filters [10,12) (dur=2) while preserving [30,40) (dur=10)
    CompareOptions tolOpts;
    tolOpts.timeTolerance = 2;
    const SignalComparison tolCmp = compareSignals("tb.sig", 1, sigA, 50, 1, sigB, 50, tolOpts);
    check(tolCmp.mismatchCount == 1 && tolCmp.mismatches[0].start == 30 && tolCmp.totalMismatchDuration == 10,
          "timeTolerance=2 ignores 2-unit skew [10,12) and keeps [30,40)");

    // Offset aligns delayed waveform (B delayed by +5)
    const std::vector<flow::VcdChange> base = {{0, "0"}, {10, "1"}, {25, "0"}};
    const std::vector<flow::VcdChange> delayed = {{0, "0"}, {15, "1"}, {30, "0"}};
    CompareOptions offOpts;
    offOpts.timeOffset = 5;
    const SignalComparison offCmp = compareSignals("tb.dly", 1, base, 40, 1, delayed, 45, offOpts);
    check(offCmp.matches() && !offCmp.unequalEndTime, "timeOffset=+5 aligns delayed signal and matching aligned endTime");

    // Negative offset reports <before> before B starts
    CompareOptions negOff;
    negOff.timeOffset = -5;
    const SignalComparison negCmp = compareSignals("tb.neg", 1, base, 40, 1, base, 45, negOff);
    check(!negCmp.matches() && negCmp.mismatches[0].start == 0 && negCmp.mismatches[0].end == 5 &&
              negCmp.mismatches[0].valueB == "<before>",
          "timeOffset=-5 reports [0,5) <before> when B has not started");

    // Unequal end time handled honestly (even with timeTolerance > 0)
    const SignalComparison uneq = compareSignals("tb.short", 1, base, 40, 1, base, 55, tolOpts);
    check(!uneq.matches() && uneq.unequalEndTime && uneq.commonEnd == 40 && uneq.compareEnd == 55 &&
              uneq.mismatchCount == 1 && uneq.mismatches[0].start == 40 && uneq.mismatches[0].end == 55 &&
              uneq.mismatches[0].valueA == "<ended>",
          "unequal end times emit [40,55) <ended> mismatch honestly");

    // Full VCD file comparison (incl. 1ns vs 1ps timescale alignment)
    const auto tmpDir = std::filesystem::temp_directory_path() / "ov_w12_test_vcds";
    std::filesystem::create_directories(tmpDir);
    const auto pA = tmpDir / "golden.vcd";
    const auto pB = tmpDir / "dut.vcd";
    const auto pC = tmpDir / "ps.vcd";
    writeTextFile(pA,
        "$timescale 1ns $end\n"
        "$scope module tb $end\n"
        "$var wire 1 ! clk $end\n"
        "$var wire 4 \" bus $end\n"
        "$var wire 1 # extra_a $end\n"
        "$upscope $end\n"
        "$enddefinitions $end\n"
        "#0\n0!\nb101 \"\n0#\n"
        "#10\n1!\nb1010 \"\n"
        "#20\n0!\n");
    writeTextFile(pB,
        "$timescale 1ns $end\n"
        "$scope module tb $end\n"
        "$var wire 1 ! clk $end\n"
        "$var wire 4 \" bus $end\n"
        "$var wire 1 $ extra_b $end\n"
        "$upscope $end\n"
        "$enddefinitions $end\n"
        "#0\n0!\nb0101 \"\n0$\n"
        "#10\n1!\nb1011 \"\n"
        "#20\n0!\n"
        "#30\n1!\n");
    writeTextFile(pC,
        "$timescale 1ps $end\n"
        "$scope module tb $end\n"
        "$var wire 1 ! clk $end\n"
        "$var wire 4 \" bus $end\n"
        "$var wire 1 # extra_a $end\n"
        "$upscope $end\n"
        "$enddefinitions $end\n"
        "#0\n0!\nb0101 \"\n0#\n"
        "#10000\n1!\nb1010 \"\n"
        "#20000\n0!\n");

    const VcdComparison vc = compareVcdFiles(pA.string(), pB.string());
    check(!vc.allMatch() && vc.unequalEndTime && vc.onlyInA == std::vector<std::string>({"tb.extra_a"}) &&
              vc.onlyInB == std::vector<std::string>({"tb.extra_b"}) && vc.totalMismatchCount == 3,
          "compareVcdFiles detects onlyInA, onlyInB, unequalEndTime, and exact signal mismatches");
    check(vc.comparisons.size() == 2 && vc.comparisons[0].name == "tb.bus" && vc.comparisons[0].mismatches[0].start == 10 &&
              vc.comparisons[0].mismatches[0].end == 20 && vc.comparisons[0].mismatches[1].start == 20 &&
              vc.comparisons[0].mismatches[1].end == 30,
          "compareVcdFiles normalizes b101 == b0101 and flags bus mismatch [10,20) + end [20,30)");

    const VcdComparison psCmp = compareVcdFiles(pA.string(), pC.string());
    check(psCmp.allMatch() && psCmp.secondsPerUnit == 1e-12 && psCmp.endTimeA == 20000 && psCmp.endTimeB == 20000,
          "compareVcdFiles aligns 1ns and 1ps timescales identically");

    std::filesystem::remove_all(tmpDir);

    // Refusals
    refuses([&] { compareSignals("w", 1, sigA, 50, 4, sigB, 50); }, "width mismatch", "compare width mismatch");
    refuses([&] { CompareOptions bad; bad.timeTolerance = -1; compareSignals("t", 1, sigA, 50, 1, sigA, 50, bad); },
            "cannot be negative", "negative timeTolerance");
    refuses([&] { compareSignals("o", 1, {{10, "0"}, {5, "1"}}, 20, 1, {{0, "0"}}, 20); },
            "out of order", "unsorted change stream");
}

static void testJsonRoundTrip() {
    std::printf("== JSON round-trip and fail-closed validation ==\n");
    WaveOpsState st;
    st.buses.push_back({"addr", {"tb.a3", "tb.a2", "tb.a1", "tb.a0"}, BusRadix::Hex, false, true, false});
    st.buses.push_back({"delta", {"tb.d3", "tb.d2", "tb.d1", "tb.d0"}, BusRadix::Sint, true, false, true});
    st.derived.push_back({"match", LogicOp::Eq, "addr", "delta"});
    st.derived.push_back({"inv_en", LogicOp::Not, "tb.en", ""});

    const QJsonObject json = waveOpsStateToJson(st);
    const QByteArray raw = QJsonDocument(json).toJson(QJsonDocument::Compact);
    const QJsonObject parsed = QJsonDocument::fromJson(raw).object();
    const WaveOpsState back = waveOpsStateFromJson(parsed);

    check(back.buses.size() == 2 && back.derived.size() == 2, "round-trip counts match");
    check(back.buses[0].name == "addr" && back.buses[0].members == st.buses[0].members &&
              back.buses[0].radix == BusRadix::Hex && !back.buses[0].reversed && back.buses[0].expanded && !back.buses[0].isSigned,
          "bus 0 round-trips exactly");
    check(back.buses[1].name == "delta" && back.buses[1].radix == BusRadix::Sint && back.buses[1].reversed &&
              !back.buses[1].expanded && back.buses[1].isSigned,
          "bus 1 signed/reversed round-trips exactly");
    check(back.derived[0].op == LogicOp::Eq && back.derived[0].lhs == "addr" && back.derived[0].rhs == "delta",
          "binary derived signal round-trips exactly");
    check(back.derived[1].op == LogicOp::Not && back.derived[1].lhs == "tb.en" && back.derived[1].rhs.empty(),
          "unary derived signal round-trips exactly");

    // Fail-closed JSON refusals
    QJsonObject badVer = json;
    badVer.insert(QLatin1String("version"), 2);
    refuses([&] { waveOpsStateFromJson(badVer); }, "version", "bad state version");

    QJsonObject extraKey = busToJson(st.buses[0]);
    extraKey.insert(QLatin1String("bogus"), true);
    refuses([&] { busFromJson(extraKey); }, "unknown key", "unknown bus JSON key");

    QJsonObject badRadix = busToJson(st.buses[0]);
    badRadix.insert(QLatin1String("radix"), QStringLiteral("decimal"));
    refuses([&] { busFromJson(badRadix); }, "invalid radix", "bad radix in JSON");

    QJsonObject badUnary = derivedSignalToJson(st.derived[1]);
    badUnary.insert(QLatin1String("rhs"), QStringLiteral("tb.other"));
    refuses([&] { derivedSignalFromJson(badUnary); }, "must not have a right operand", "unary ~ with rhs in JSON");

    WaveOpsState dup;
    dup.buses.push_back(st.buses[0]);
    dup.derived.push_back({"addr", LogicOp::Not, "tb.en", ""});
    refuses([&] { waveOpsStateToJson(dup); }, "duplicate name", "bus/derived name collision");
}

int main() {
    testBusOps();
    testRadices();
    testLogicOps();
    testTransactions();
    testComparisons();
    testJsonRoundTrip();
    std::printf("\nSummary: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
