#pragma once
// SystemVerilog / UVM simulation runner built on Verilator 5.x (--binary --timing --coverage, Qt-free).
// Compiles OpenVLSI's clean-room uvm/uvm_pkg.sv + DUT + testbench, executes the simulation,
// parses UVM Report Summary counts, and returns coverage file path.
#include <string>
#include <vector>

namespace flow {

struct UvmRunSpec {
    std::string uvmPkgPath;           // defaults to repo uvm/uvm_pkg.sv when supplied
    std::vector<std::string> sources; // DUT + SV/UVM testbench files
    std::string topModule;
    std::string workDir;
    bool enableCoverage = true;
    int timeoutMs = 120000;
};

struct UvmRunResult {
    bool compiled = false;
    bool passed = false;
    int infoCount = 0;
    int warningCount = 0;
    int errorCount = 0;
    int fatalCount = 0;
    std::string coveragePath;
    std::string log;
    std::string error;
};

UvmRunResult runUvmVerilator(const UvmRunSpec& spec);

}  // namespace flow
