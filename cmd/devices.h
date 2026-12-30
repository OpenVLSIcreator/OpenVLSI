#pragma once
// A device as its process's kit has it drawn: by one of the recipes of layout/pcell.h, or by a script of the kit's own (docs/kits.md).
#include "layout/pcell.h"

#include "sch/schematic.h"

#include <functional>
#include <map>
#include <string>
#include <vector>

namespace cmd {

struct DrawnDevice {
    const layout::DeviceSpec* spec;
    std::string master;                  // the cell's name: everything it was drawn from is in it, so the same again is the same cell
    layout::Generated g;
    int64_t w = 0, l = 0;                // database units; 0 for a script's
    int ng = 1;
};

// value: a parameter of the instance as the schematic has it ("1u"), "" none. who: for messages, "M1"
DrawnDevice drawDevice(const layout::Tech& t, const layout::DeviceSpec& d, const std::function<std::string(const std::string&)>& value, const std::vector<std::string>& params, const std::string& who);

// One of a schematic's devices as its layout has it: a matched pair's two transistors, or a mirror's, are one cell
struct SchematicDevice {
    std::string name;                    // of the first
    DrawnDevice drawn;
    std::map<std::string, std::string> nets;  // its own, by its symbol's pins
    std::vector<std::pair<std::string, std::map<std::string, std::string>>> partners = {};  // drawn in one cell with it: a pair's other (mirror empty), or a mirror's
    std::vector<int> mirror = {};        // a mirror's fingers, each one's
    int rows = 1;
    bool upper() const { return drawn.spec->p; }
    bool transistor() const { return drawn.spec->make == "transistor"; }
    std::map<std::string, std::vector<std::pair<std::string, std::string>>> terminalPins() const;  // of the cell as drawn, each with whose pins it is: DA and DB of a pair, D1, D2, ... of a mirror
    std::map<std::string, std::string> terminalNets() const;
};
struct SchematicDevices {
    std::vector<SchematicDevice> devices;
    std::vector<std::pair<std::string, std::string>> symmetric;  // by its constraints
    std::vector<oadb::Instance> others;  // those of cells the kit does not name, a testbench's sources left out
};
// The process a schematic is of: the one its library is attached to, else one whose devices it places
const layout::Tech& techFor(oadb::Workspace& ws, const std::string& lib, const std::string& cell, const std::string& view);

// What a schematic's devices are in a layout, by the process's kit and the schematic's constraints; layout_generate draws them, and LVS compares by them
SchematicDevices schematicDevices(oadb::Workspace& ws, const layout::Tech& t, const std::string& library, const std::string& cell, const std::string& view, const sch::Connectivity& con);

// Each of a schematic's constraints, in order: what keeps layout_generate from drawing it ("" nothing), found by drawing it, and the nearest sizes that would do
struct ConstraintState {
    std::string problem, offer;                                     // offer: the fix in words, "ng=4 on M1 and M2"; "" none
    std::map<std::string, std::map<std::string, std::string>> fix;  // by instance, by parameter
};
std::vector<ConstraintState> constraintStates(oadb::Workspace& ws, const std::string& library, const std::string& cell, const std::string& view);

// A transistor's line of a cell's CDL, in words, as an instance of the device the process's kit has under that name for its deck: its sizes by the schematic's own
// names, in the library of the workspace that has the device. Throws where there is none
oadb::Instance cdlDevice(oadb::Workspace& ws, const layout::Tech& t, const std::vector<std::string>& words, const std::string& who);
// The same line for a simulation, on these nets: as the device has it in a netlist, with what `keeps` names taken from the CDL. used: the device, "" none asked
std::string cdlSimulated(oadb::Workspace& ws, const layout::Tech& t, const std::vector<std::string>& keeps, const std::vector<std::string>& words, const std::vector<std::string>& nets, const std::string& who,
                         std::pair<std::string, std::string>* used = nullptr);
// A netlist's line with "name=value ..." in it, in place of what it says of the same names
std::string withParams(std::string line, const std::string& params);

int64_t lengthOf(const std::string& text, const std::string& what, const layout::Tech& t);  // "1u", "0.13u", "740n", "1e-6" to database units on the grid
std::string mosMaster(const layout::Tech& t, const layout::DeviceSpec& d, int64_t w, int64_t l, int ng);
std::string mirrorMaster(const layout::Tech& t, const layout::DeviceSpec& d, int64_t fingerWidth, int64_t l, const std::vector<int>& ng);
std::string twoEndedMaster(const layout::Tech& t, const layout::DeviceSpec& d, int64_t w, int64_t l);  // a resistor's or a capacitor's

}  // namespace cmd
