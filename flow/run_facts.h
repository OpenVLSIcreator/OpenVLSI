#pragma once
// What is in a run's database at one stage, as the inspector, the module tree, the heat maps, the slacks and the clock tree need it: factsScript() is run by
// OpenROAD on the stage's database (cmd/inspect_commands.cpp) and writes a tab-separated file, which readFacts reads. Lengths in um, times in the library's unit
// (turned to ns here), capacitance in pF, resistance in ohm, power in W. Qt-free.
#include <map>
#include <string>
#include <vector>

namespace flow {

constexpr int kFactsVersion = 1;  // a file of another is made again

struct Box { double x0 = 0, y0 = 0, x1 = 0, y1 = 0; };

struct FactInst {
    std::string name, cell, orient, role;  // role: sequential, buffer, inverter, macro, comma separated
    Box box;
    int signalPins = 0;                    // 0: fill, decap, tap: physical only
    double internal = -1, switching = -1, leakage = -1, power = -1;  // -1: not known
    std::vector<int> pins;
    bool is(const char* what) const { return ("," + role + ",").find("," + std::string(what) + ",") != std::string::npos; }
};

struct FactPin {  // of an instance, or (inst < 0) a port of the design
    int inst = -1, net = -1;
    std::string name, direction;  // name: the cell's pin, or the port
    double x = 0, y = 0;
    bool timed = false;
    double slackSetup = 0, slackHold = 0;  // ns; +-infinity: no constraint through it
    double riseMax = 0, riseMin = 0, fallMax = 0, fallMin = 0;  // arrivals, ns
    double load = 0;               // an input's, pF
};

struct FactWire { int net; std::string layer; double x0, y0, x1, y1; };

struct FactNet {
    std::string name, type;
    std::vector<int> pins, wires;
    double wireCapacitance = -1, resistance = -1;  // of the extracted wires; -1: not extracted
};

struct FactLayer { std::string name, direction; double pitch = 0; };
struct FactUsage { int layer, i, j; double capacity, usage; };  // tracks in a global-route cell
struct FactClock { std::string name; double period = 0; std::vector<std::string> sources; };

struct Facts {
    Box die, core;
    std::vector<FactLayer> layers;  // routing layers, lowest first
    std::vector<double> gridX, gridY;  // where the global router's cells start
    std::vector<FactUsage> usage;
    std::vector<FactInst> instances;
    std::vector<FactPin> pins;
    std::vector<FactNet> nets;
    std::vector<FactWire> wires;
    std::vector<FactClock> clocks;
    std::string pinName(int pin) const;  // instance/PIN, or the port's name
};

// The script's body: after read_db, read_sdc and the parasitics; it writes facts.tsv and power.json where it runs
const char* factsScript();
Facts readFacts(const std::string& file, double nsPerTimeUnit);  // throws when the file is cut short or a line does not read

// The module a cell is in, from its name (the flow flattens: names keep their modules before '/' or '.'); "" the top
std::string moduleOf(const std::string& instance);
// * any run of characters, ? one; everything else itself, so a bus's [3] is what it says
bool nameMatches(const std::string& pattern, const std::string& name);

struct HeatMap {
    std::string unit;
    std::vector<double> xs, ys;  // the tiles' edges, um
    std::vector<double> values;  // row by row from the bottom, (xs.size()-1) each
};
// kind: density, pins, power, congestion (global routing's use of each cell's tracks), wires (detailed routing's wire over the tracks).
// layer "" or direction "horizontal"/"vertical" choose the routing layers of the last two. tile 0: the global router's cell, else a 32nd of the die.
// Throws on a kind, layer or direction it has not, and on one that needs what the stage has not got
HeatMap heatMap(const Facts& f, const std::string& kind, const std::string& layer, const std::string& direction, double tile);

struct ClockNode {
    int parent = -1, inst = -1, pin = -1;  // the pin the clock comes in by (the root: its source)
    std::string kind;                      // root, buffer, inverter, gate, leaf
    int depth = 0, sinks = 0;              // cells passed from the root; leaves below
    double arrival = 0, arrivalMin = 0;    // where it leaves the node (a leaf: at its pin), ns, rising
    double latest = 0, earliest = 0;       // over the leaves below
};
struct ClockTree { std::string clock; std::vector<ClockNode> nodes; };  // nodes[0] the root; children after their parents
// gates: the cells that hold a clock (the kit's clock gates)
std::vector<ClockTree> clockTrees(const Facts& f, const std::vector<std::string>& gates);

}  // namespace flow
