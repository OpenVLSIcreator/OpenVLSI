// A design's own gates, run one by one from each clock edge to the next: two values, no delays. What it does, not how fast. The page has the same (web/studio/gates.js),
// which runs there without the engine.
#pragma once
#include <QJsonObject>
#include <QString>

#include <array>
#include <cstdint>
#include <deque>
#include <string>
#include <vector>

namespace sim {

// How a synthesis must end for its flip-flops to be among those below
inline constexpr const char* kGatesFinish = "dfflegalize -cell $_DFF_P_ 01 -cell $_DFF_PP?_ 01 -cell $_DLATCH_P_ 01; opt_clean";

class Gates {
public:
    struct Port { QString name; bool in = false; std::vector<int> bits; };  // the lowest first
    struct Register { QString name; std::vector<int> bits; };

    Gates() = default;
    explicit Gates(const QJsonObject& module);  // {ports, cells, netnames}, as Yosys writes a module; throws for a cell it does not know and for gates in a circle

    std::vector<Port> ports;
    std::vector<Register> registers;
    size_t gates() const { return kind_.size(); }
    size_t flipFlops() const { return flops_.size(); }
    size_t memories() const { return rams_.size(); }
    int port(const QString& name) const;  // -1 where there is none

    void set(const std::vector<int>& bits, uint64_t value);
    uint64_t get(const std::vector<int>& bits) const;  // its lowest 64
    void setHex(const std::vector<int>& bits, const QString& hex);
    QString hex(const std::vector<int>& bits) const;
    void settle();
    void tick(int clock) { set(ports[(size_t)clock].bits, 0), settle(), set(ports[(size_t)clock].bits, 1), settle(); }

private:
    struct Flop { int c, d, q, r; uint8_t to, latch, was, next, now; };
    struct Ram { int c; std::vector<int> on, q; int address, width; std::vector<uint8_t> held, next; uint8_t was; };  // on: enable, write, read, address, data, mask
    void flow();
    bool recall(Ram& r);

    std::vector<uint8_t> v_{0, 1};
    std::vector<uint8_t> kind_;
    std::vector<std::array<int, 4>> wires_;  // of each gate: a, b, s, y
    std::vector<Flop> flops_;
    std::vector<Ram> rams_;
};

// The gates with what is round them: a clock and a reset found by their names, a screen where there are pixel, pixel_x and pixel_y, and the letters sent where there are ..valid and ..data
class Board {
public:
    Board() = default;
    explicit Board(QJsonObject module) : module_(std::move(module)) { restart(); }
    void restart();  // let go of its reset, its inputs as they were
    void edge();
    void put(int input, const QString& hex);

    Gates gates;
    int clock = -1, reset = -1;
    std::vector<int> inputs, outputs;  // the ports to set and to see
    std::vector<QString> given;        // what each of inputs is set to, in hexadecimal
    bool hasScreen = false;
    std::array<uint8_t, 64 * 32> screen{};
    QString said;
    uint64_t edges = 0;
    std::deque<std::vector<uint64_t>> past;  // after each of the last sixteen edges: its number, then the first forty registers (their lowest 64 bits)

private:
    void keep();
    QJsonObject module_;
    int pixel_ = -1, pixelX_ = -1, pixelY_ = -1, valid_ = -1, data_ = -1;
};

}  // namespace sim
