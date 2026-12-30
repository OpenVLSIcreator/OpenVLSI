#pragma once
// analogLib's sources and parts as one table: what each is, its parameters' titles, units, standard values and a sentence each. pdk_install and
// kit_install write the cells' params and `form` properties from it, part_parameters returns it, and the wave preview draws the time sources by it.
#include <QJsonArray>
#include <QJsonObject>

#include <map>
#include <string>
#include <vector>

namespace sim {

struct PartParameter {
    const char *name, *title, *unit, *kind, *standard, *about;  // kind: number, count, choice or text (a cell's form, cmd/device_form)
    std::vector<const char*> choices = {};
};

struct Part {
    const char *cell, *title, *about;
    bool bench;       // a source or a controlled source: the test bench's, no mask on a layout
    const char* wave;  // "": not a time source; else sin, pulse, pwl, exp, am, fm or bits
    std::vector<PartParameter> parameters;
};

const std::vector<Part>& parts();
const Part* part(const std::string& cell);
bool benchPart(const std::string& cell);  // a source, a controlled source or ground: nothing on a layout
QJsonObject partForm(const Part& p);      // as the cell property `form`

// A bit string as a piecewise linear source's points "t v t v ...", with " r=t" when it repeats: each bit lasts 1/rate, a change takes edge
// seconds from the boundary. Throws with the reason.
std::string bitPoints(const std::map<std::string, std::string>& p);

struct SourceWave {
    std::vector<double> t, v;
};
// The value over time of a time source with these parameters (the cell's defaults filled in), 0 to stop (0: a span that shows it), by the simulator's
// own formula (netlist/circuit.h). Throws with the reason.
SourceWave partWave(const std::string& cell, std::map<std::string, std::string> parameters, double stop, int points = 2000);

}  // namespace sim
