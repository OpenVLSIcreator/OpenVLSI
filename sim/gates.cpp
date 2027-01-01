#include "sim/gates.h"

#include <QJsonArray>
#include <QRegularExpression>

#include <algorithm>
#include <stdexcept>
#include <unordered_map>

namespace sim {

namespace {
constexpr std::array<const char*, 12> kKinds = {"$_BUF_", "$_NOT_", "$_AND_", "$_NAND_", "$_OR_", "$_NOR_", "$_XOR_", "$_XNOR_", "$_ANDNOT_", "$_ORNOT_", "$_MUX_", "$_NMUX_"};
}

Gates::Gates(const QJsonObject& module) {
    const auto at = [&](const QJsonValue& b) {  // (Yosys's own numbers start at 2; 0 and 1 are the two levels)
        const int n = b.isDouble() ? b.toInt() : b.toString() == "1" ? 1 : 0;
        if (n >= (int)v_.size()) v_.resize((size_t)n + 1, 0);
        return n;
    };
    const auto all = [&](const QJsonValue& bits) { std::vector<int> out; for (const auto& b : bits.toArray()) out.push_back(at(b)); return out; };
    const QJsonObject its = module["ports"].toObject(), names = module["netnames"].toObject(), cells = module["cells"].toObject();
    for (auto p = its.begin(); p != its.end(); ++p) { const QJsonObject o = p->toObject(); ports.push_back({p.key(), o["direction"] == "input", all(o["bits"])}); }

    std::unordered_map<int, size_t> from;  // the gate that drives a net
    std::vector<std::array<int, 4>> wires;
    std::vector<uint8_t> kinds;
    static const QRegularExpression flop(R"(^\$_DFF_P(?:P([01]))?_$)"), ram(R"(^RM_IHPSG13_1P_(\d+)x(\d+)_)"), nothing(R"(^\$(scopeinfo|print|check)$)");
    for (auto p = cells.begin(); p != cells.end(); ++p) {
        const QJsonObject cell = p->toObject(), c = cell["connections"].toObject();
        const QString type = cell["type"].toString();
        const auto pin = [&](const char* name) { return at(c[name][0]); };
        const auto k = std::find_if(kKinds.begin(), kKinds.end(), [&](const char* x) { return type == x; });
        if (k != kKinds.end()) {
            from[pin("Y")] = wires.size();
            wires.push_back({pin("A"), c.contains("B") ? pin("B") : 0, c.contains("S") ? pin("S") : 0, pin("Y")});
            kinds.push_back((uint8_t)(k - kKinds.begin()));
        } else if (const auto m = flop.match(type); m.hasMatch()) {
            const bool resets = !m.captured(1).isEmpty();
            flops_.push_back({pin("C"), pin("D"), pin("Q"), resets ? pin("R") : 0, (uint8_t)m.captured(1).toInt(), 0, 1, 0, 0});
        } else if (type == "$_DLATCH_P_") {
            flops_.push_back({pin("E"), pin("D"), pin("Q"), 0, 0, 1, 1, 0, 0});
        } else if (const auto r = ram.match(type); r.hasMatch()) {
            Ram one{at(c["A_CLK"][0]), {}, all(c["A_DOUT"]), (int)c["A_ADDR"].toArray().size(), r.captured(2).toInt(), {}, {}, 1};
            for (const char* name : {"A_MEN", "A_WEN", "A_REN", "A_ADDR", "A_DIN", "A_BM"}) for (const int n : all(c[name])) one.on.push_back(n);
            if (one.on.size() != (size_t)(3 + one.address + 2 * one.width)) throw std::runtime_error(p.key().toStdString() + ", a memory, is not joined at all its pins");
            one.held.assign((size_t)one.width << one.address, 0);
            one.next.assign(one.on.size(), 0);
            rams_.push_back(std::move(one));
        } else if (!nothing.match(type).hasMatch()) {
            throw std::runtime_error(p.key().toStdString() + " is a " + type.toStdString() + ", which this does not run");
        }
    }

    // Each gate after those that feed it
    std::vector<uint8_t> state(wires.size(), 0);
    std::vector<size_t> way;
    for (size_t first = 0; first < wires.size(); ++first) {
        way.push_back(first);
        while (!way.empty()) {
            const size_t g = way.back();
            if (state[g] == 2) { way.pop_back(); continue; }
            if (state[g] == 1) { state[g] = 2; kind_.push_back(kinds[g]); wires_.push_back(wires[g]); way.pop_back(); continue; }
            state[g] = 1;
            for (int k = 0; k < 3; ++k) {
                const auto up = from.find(wires[g][(size_t)k]);
                if (up == from.end() || state[up->second] == 2) continue;
                if (state[up->second] == 1) throw std::runtime_error("some of its gates feed each other in a circle, with no flip-flop between");
                way.push_back(up->second);
            }
        }
    }
    std::vector<uint8_t> held(v_.size(), 0);
    for (const Flop& f : flops_) held[(size_t)f.q] = 1;
    for (auto p = names.begin(); p != names.end(); ++p) {
        const QJsonObject net = p->toObject();
        const std::vector<int> bits = all(net["bits"]);
        held.resize(v_.size(), 0);
        const QString init = net["attributes"]["init"].toString();
        for (int k = 0; k < init.size() && k < (int)bits.size(); ++k) if (init[init.size() - 1 - k] == '1' && held[(size_t)bits[(size_t)k]]) v_[(size_t)bits[(size_t)k]] = 1;
        if (!net["hide_name"].toInt() && std::any_of(bits.begin(), bits.end(), [&](int n) { return held[(size_t)n]; })) registers.push_back({p.key(), bits});
    }
    v_[0] = 0, v_[1] = 1;
    settle();
}

int Gates::port(const QString& name) const {
    for (size_t k = 0; k < ports.size(); ++k) if (ports[k].name == name) return (int)k;
    return -1;
}

void Gates::flow() {
    uint8_t* v = v_.data();
    for (size_t k = 0; k < kind_.size(); ++k) {
        const auto& w = wires_[k];
        const uint8_t a = v[w[0]], b = v[w[1]];
        uint8_t y = 0;
        switch (kind_[k]) {
            case 0: y = a; break;
            case 1: y = a ^ 1; break;
            case 2: y = a & b; break;
            case 3: y = (a & b) ^ 1; break;
            case 4: y = a | b; break;
            case 5: y = (a | b) ^ 1; break;
            case 6: y = a ^ b; break;
            case 7: y = a ^ b ^ 1; break;
            case 8: y = a & (b ^ 1); break;
            case 9: y = a | (b ^ 1); break;
            case 10: y = v[w[2]] ? b : a; break;
            default: y = (v[w[2]] ? b : a) ^ 1;
        }
        v[w[3]] = y;
    }
}

// Until nothing moves: a flip-flop takes what its input was before its clock rose, and one may be another's clock
void Gates::settle() {
    for (int round = 0; round < 64; ++round) {
        flow();
        bool moved = false;
        for (Flop& f : flops_) {
            const uint8_t c = v_[(size_t)f.c], q = v_[(size_t)f.q];
            f.now = f.latch ? (c ? v_[(size_t)f.d] : q) : f.r && v_[(size_t)f.r] ? f.to : c && !f.was ? f.next : q;
            f.was = c;
        }
        for (const Flop& f : flops_) if (v_[(size_t)f.q] != f.now) v_[(size_t)f.q] = f.now, moved = true;
        for (Ram& r : rams_) {
            const bool rises = v_[(size_t)r.c] && !r.was;
            r.was = v_[(size_t)r.c];
            if (rises && recall(r)) moved = true;
        }
        if (moved) continue;
        for (Flop& f : flops_) f.next = v_[(size_t)f.d];
        for (Ram& r : rams_) for (size_t k = 0; k < r.on.size(); ++k) r.next[k] = v_[(size_t)r.on[k]];
        return;
    }
    throw std::runtime_error("it does not come to rest");
}

// A memory at its clock's edge, by what its pins were before it: a write changes the bits its mask says, a read shows after the edge. Whether its output moved
bool Gates::recall(Ram& r) {
    if (!r.next[0]) return false;
    size_t at = 0;
    for (int k = r.address - 1; k >= 0; --k) at = at * 2 + r.next[3 + (size_t)k];
    at *= (size_t)r.width;
    const size_t data = 3 + (size_t)r.address, mask = data + (size_t)r.width;
    if (r.next[1]) for (size_t k = 0; k < (size_t)r.width; ++k) if (r.next[mask + k]) r.held[at + k] = r.next[data + k];
    bool moved = false;
    if (r.next[2]) for (size_t k = 0; k < r.q.size(); ++k) if (const int n = r.q[k]; n > 1 && v_[(size_t)n] != r.held[at + k]) v_[(size_t)n] = r.held[at + k], moved = true;
    return moved;
}

void Gates::set(const std::vector<int>& bits, uint64_t value) {
    for (size_t k = 0; k < bits.size(); ++k) if (bits[k] > 1) v_[(size_t)bits[k]] = k < 64 ? (value >> k) & 1 : 0;
}
uint64_t Gates::get(const std::vector<int>& bits) const {
    uint64_t n = 0;
    for (size_t k = std::min<size_t>(64, bits.size()); k-- > 0;) n = n << 1 | v_[(size_t)bits[k]];
    return n;
}
void Gates::setHex(const std::vector<int>& bits, const QString& hex) {
    for (size_t k = 0; k < bits.size(); ++k) {
        const qsizetype digit = hex.size() - 1 - (qsizetype)(k / 4);
        if (bits[k] > 1) v_[(size_t)bits[k]] = digit >= 0 ? (hex.mid(digit, 1).toInt(nullptr, 16) >> (k % 4)) & 1 : 0;
    }
}
QString Gates::hex(const std::vector<int>& bits) const {
    QString out;
    for (size_t k = 0; k < bits.size(); k += 4) {
        int digit = 0;
        for (size_t j = 0; j < 4 && k + j < bits.size(); ++j) digit |= v_[(size_t)bits[k + j]] << j;
        out.prepend(QString::number(digit, 16).toUpper());
    }
    return out;
}

void Board::restart() {
    gates = Gates(module_);
    static const QRegularExpression isClock("clk|clock", QRegularExpression::CaseInsensitiveOption), isReset("rst|reset", QRegularExpression::CaseInsensitiveOption),
        low("^n_?(rst|reset)|(rst|reset)_?(n|ni|b|l)$", QRegularExpression::CaseInsensitiveOption), isScreen("^pixel(_[xy])?$");
    const auto& ps = gates.ports;
    clock = reset = valid_ = data_ = -1;
    const std::vector<int> before = inputs;
    const std::vector<QString> had = given;
    inputs.clear(), outputs.clear(), given.clear();
    for (size_t k = 0; k < ps.size(); ++k) {
        const bool one = ps[k].bits.size() == 1;
        if (!ps[k].in) { if (!isScreen.match(ps[k].name).hasMatch()) outputs.push_back((int)k); }
        else if (one && clock < 0 && isClock.match(ps[k].name).hasMatch()) clock = (int)k;
        else if (one && reset < 0 && isReset.match(ps[k].name).hasMatch()) reset = (int)k;
        else inputs.push_back((int)k), given.push_back("0");
    }
    if (before == inputs) given = had;  // (the same design, begun again)
    pixel_ = gates.port("pixel"), pixelX_ = gates.port("pixel_x"), pixelY_ = gates.port("pixel_y"), hasScreen = pixel_ >= 0 && pixelX_ >= 0 && pixelY_ >= 0;
    for (const int o : outputs)
        if (const QString& n = ps[(size_t)o].name; n.endsWith("valid") && ps[(size_t)o].bits.size() == 1)
            if (const int d = gates.port(n.chopped(5) + "data"); d >= 0 && ps[(size_t)d].bits.size() == 8) { valid_ = o, data_ = d; break; }
    screen.fill(0), said.clear(), past.clear(), edges = 0;
    for (size_t k = 0; k < inputs.size(); ++k) gates.setHex(ps[(size_t)inputs[k]].bits, given[k]);
    if (reset >= 0) {
        const bool on = !low.match(ps[(size_t)reset].name).hasMatch();
        gates.set(ps[(size_t)reset].bits, on), gates.settle();
        if (clock >= 0) gates.tick(clock), gates.tick(clock);
        gates.set(ps[(size_t)reset].bits, !on);
    }
    gates.settle();
    keep();
}

void Board::put(int input, const QString& hex) {
    given.at((size_t)input) = hex;
    if (clock >= 0) gates.set(gates.ports[(size_t)clock].bits, 0);
    gates.setHex(gates.ports[(size_t)inputs[(size_t)input]].bits, hex);
    gates.settle();
}

void Board::edge() {
    if (clock < 0) throw std::runtime_error("it has no input named for a clock");
    gates.tick(clock);
    ++edges;
    const auto of = [&](int p) { return gates.get(gates.ports[(size_t)p].bits); };
    if (hasScreen) screen[of(pixelY_) % 32 * 64 + of(pixelX_) % 64] = (uint8_t)of(pixel_);
    if (valid_ >= 0 && of(valid_)) said = (said + QChar((ushort)of(data_))).right(4000);
    keep();
}

void Board::keep() {
    if (past.size() == 16) past.pop_front();
    past.emplace_back().push_back(edges);
    for (size_t k = 0; k < gates.registers.size() && k < 40; ++k) past.back().push_back(gates.get(gates.registers[k].bits));
}

}  // namespace sim
