#pragma once
// A chip's top level wired: its blocks to each other and to its pads, and every block's supplies.
#include "layout/connectivity.h"

#include <atomic>
#include <string>
#include <utility>
#include <vector>

namespace layout {

struct ChipPort {        // where a wire may reach a terminal
    int metal = 0;
    Rect r;              // the pin there
    int side = -1;       // the way out of its cell, for a pin at the cell's edge: 0 south, 1 east, 2 north, 3 west; -1: a pin inside it
    int64_t edge = 0;    // that edge's coordinate
};
struct ChipTerminal { std::string name; std::vector<ChipPort> ports; };  // any port will do: they are joined inside the cell
struct ChipNet { std::string name; bool supply = false; std::vector<ChipTerminal> terminals; };
struct ChipBlock {
    std::string name;
    Rect box;
    std::vector<Metal> metal;  // on the metals supplies run on; of an open one, on all
    bool open = false;         // it has signal pins inside: its own metal is kept clear of, where else all of its box is
};
struct ChipPlan {
    Rect core;                 // all wires are in here, but for the stubs that reach into the pads
    std::vector<ChipNet> nets;
    std::vector<ChipBlock> blocks;
    std::vector<Metal> drawn;  // the top's own wires: a net uses those it has
    std::vector<Metal> others;  // what else to keep clear of: pins of the pads' that no net here is on
    ChipWires wires;           // the kit's, or as asked
    const std::atomic<bool>* cancel = nullptr;
};
struct ChipWired {
    std::string name;
    std::vector<oadb::LayoutShape> shapes;
    double um = 0;             // of wire
    int64_t width = 0, least = 0;  // as wide as most of it, and where it is narrowest: a supply's last piece to a small pin
};
struct ChipRouted {
    std::vector<ChipWired> nets;
    std::vector<std::string> already;                          // whole before
    std::vector<std::pair<std::string, std::string>> failed;   // and why: nothing is drawn for them
};

ChipRouted routeChip(const Tech& tech, const ChipPlan& plan);

// How far apart blocks are placed, and from the pads: room for a supply's wire each way and for `count` signals side by side
int64_t chipRoom(const Tech& tech, const ChipWires& wires, int count);

}  // namespace layout
