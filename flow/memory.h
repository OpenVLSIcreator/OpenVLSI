#pragma once
// The memories a process comes with (its kit's black box cells whose LEF calls them blocks), and what a design that places one by its name needs: its
// ports for synthesis, its files for the flow, its supplies for the power grid, its model for a test. Names and numbers come from the process's files.
#include "flow/rtl_flow.h"

namespace flow {

struct Memory {
    struct Port { std::string name; int width = 1; bool bus = false; std::string direction; };  // input, output or inout
    std::string cell, lef, gds, cdl, liberty;                 // paths; "" for one the kit does not name or that is not there
    std::vector<std::string> models;                          // its Verilog, and what those files need
    std::string standIn;                                      // Verilog text of the kit's own for a file of those that is not here; "" when all are
    double width = 0, height = 0;                             // um
    // Room for the wires to its pins: beside its left and right, and above and below (um)
    double besideX = 0, besideY = 0;
    int words = 0, bits = 0;                                  // as its timing file says; 0: it does not
    std::vector<Port> ports;                                  // its signals
    std::vector<std::pair<std::string, bool>> supplies;       // its supply pins; true: power, false: ground
};

std::vector<Memory> memories(const Platform& p, const std::string& flowDir);  // by name
// Of those, the ones these Verilog files name, and the files' own modules (a design may bring its own of one)
struct Named { std::vector<Memory> memories; std::vector<std::string> own; };
Named memoriesIn(const std::vector<Memory>& all, const std::vector<std::string>& verilog);
std::string memoryPorts(const Memory& m);     // a module of its ports alone, for synthesis
std::string memoryInstance(const Memory& m);  // Verilog that places it, each port on a wire of its name in small letters
// The models a simulation of these files needs and they do not hold, written into dir as Icarus and Verilator take them. platform "": whichever process has them
std::vector<std::string> memoryModels(const std::string& platform, const std::string& flowDir, const std::vector<std::string>& verilog, const std::string& dir);

}  // namespace flow
