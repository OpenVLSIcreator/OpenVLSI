#include "flow/uvm_runner.h"
#include "flow/subprocess.h"

#include <cstdlib>
#include <filesystem>
#include <regex>
#include <sstream>

namespace flow {
namespace {

namespace fs = std::filesystem;

std::string findVerilator() {
    if (const char* pathEnv = std::getenv("PATH")) {
        std::istringstream ss(pathEnv);
        std::string dir;
        while (std::getline(ss, dir, ':')) {
            if (dir.empty()) continue;
            fs::path cand = fs::path(dir) / "verilator";
            if (fs::exists(cand) && fs::is_regular_file(cand)) return cand.string();
        }
    }
    for (const char* extra : {"/opt/homebrew/bin/verilator", "/usr/local/bin/verilator"}) {
        if (fs::exists(extra)) return extra;
    }
    return {};
}

int parseCount(const std::string& text, const char* label) {
    const std::regex re(std::string(label) + R"(\s*:\s*(\d+))");
    std::smatch m;
    if (std::regex_search(text, m, re)) return std::stoi(m[1].str());
    return 0;
}

}  // namespace

UvmRunResult runUvmVerilator(const UvmRunSpec& spec) {
    UvmRunResult r;
    if (spec.sources.empty() || spec.topModule.empty()) {
        r.error = "UvmRunSpec requires sources and topModule";
        return r;
    }
    const std::string ver = findVerilator();
    if (ver.empty()) {
        r.error = "verilator executable not found on PATH";
        return r;
    }
    if (!spec.uvmPkgPath.empty() && !fs::exists(spec.uvmPkgPath)) {
        r.error = "missing uvm_pkg.sv: " + spec.uvmPkgPath;
        return r;
    }
    for (const auto& s : spec.sources) {
        if (!fs::exists(s)) {
            r.error = "missing source file: " + s;
            return r;
        }
    }
    const fs::path wdir = spec.workDir.empty() ? (fs::temp_directory_path() / "openvlsi_uvm") : fs::path(spec.workDir);
    std::error_code ec;
    fs::create_directories(wdir, ec);
    const fs::path objDir = wdir / "obj_dir";
    const fs::path simBin = objDir / ("V" + spec.topModule);

    std::vector<std::string> args = {
        "--binary", "--timing", "-j", "0",
        "-Wno-WIDTHTRUNC", "-Wno-WIDTHEXPAND", "-Wno-UNUSEDSIGNAL", "-Wno-UNUSEDPARAM", "-Wno-CASEINCOMPLETE",
        "--Mdir", objDir.string(),
        "--top-module", spec.topModule,
    };
    if (spec.enableCoverage) args.push_back("--coverage-line");
    if (!spec.uvmPkgPath.empty()) args.push_back(spec.uvmPkgPath);
    for (const auto& s : spec.sources) args.push_back(s);

    acutesim::orchestration::Subprocess buildProc(ver, args);
    buildProc.setWorkingDirectory(wdir.string());
    buildProc.setTimeout(std::chrono::milliseconds(spec.timeoutMs));
    const auto bres = buildProc.run();
    r.log += bres.stdout_output + "\n" + bres.stderr_output;
    if (bres.exit_code != 0 || !fs::exists(simBin)) {
        r.error = bres.timed_out ? "verilator build timed out" : "verilator build failed";
        return r;
    }
    r.compiled = true;

    std::vector<std::string> runArgs;
    const fs::path covPath = wdir / "coverage.dat";
    if (spec.enableCoverage) {
        runArgs.push_back("+verilator+coverage+file+" + covPath.string());
    }
    acutesim::orchestration::Subprocess simProc(simBin.string(), runArgs);
    simProc.setWorkingDirectory(wdir.string());
    simProc.setTimeout(std::chrono::milliseconds(spec.timeoutMs));
    const auto sres = simProc.run();
    const std::string simOut = sres.stdout_output + "\n" + sres.stderr_output;
    r.log += "\n=== SIM ===\n" + simOut;
    if (sres.timed_out) {
        r.error = "UVM simulation timed out";
        return r;
    }
    r.infoCount = parseCount(simOut, "UVM_INFO");
    r.warningCount = parseCount(simOut, "UVM_WARNING");
    r.errorCount = parseCount(simOut, "UVM_ERROR");
    r.fatalCount = parseCount(simOut, "UVM_FATAL");
    if (spec.enableCoverage && fs::exists(covPath)) r.coveragePath = covPath.string();
    r.passed = (sres.exit_code == 0 && r.errorCount == 0 && r.fatalCount == 0 &&
                simOut.find("--- UVM Report Summary ---") != std::string::npos);
    if (!r.passed && r.error.empty()) r.error = "UVM test failed (check log/errors)";
    return r;
}

}  // namespace flow
