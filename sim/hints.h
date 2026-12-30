#pragma once
// What went wrong with a run, in plain words, and what to try: by what the simulator said (its log) and by what the netlist itself shows (a node
// with no DC path to ground, a node with one thing on it). An option is one .options value that can be set for the test.
#include <QJsonArray>

#include <string>

namespace sim {

// [{kind, title, text, nodes: [..] (the netlist's), option: {name, value} when one setting is the thing to try}]
// kind: no_dc_path, one_terminal, source_loop, singular, no_convergence, time_step, missing_model
QJsonArray hints(const std::string& log, const std::string& netlist);

}  // namespace sim
