// What a board shows: the examples it comes with, and a design's own gates
#pragma once
#include <QJsonArray>
#include <QJsonObject>

#include <string>
#include <vector>

namespace cmd {
QJsonArray boardExamples();  // {title, about, verilog, netlist}
// Yosys makes gates of these files (sim::Gates runs them); throws with what it said where it cannot. log: all it said
QJsonObject gatesOf(const std::vector<std::string>& verilog, const std::string& top, std::string* log = nullptr);
}  // namespace cmd
