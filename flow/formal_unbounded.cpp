#include "flow/formal_unbounded.h"
#include "flow/subprocess.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <regex>
#include <sstream>

namespace flow {
namespace {

namespace fs = std::filesystem;

std::string findOnPath(const std::string& name) {
    if (const char* pathEnv = std::getenv("PATH")) {
        std::istringstream ss(pathEnv);
        std::string dir;
        while (std::getline(ss, dir, ':')) {
            if (dir.empty()) continue;
            fs::path cand = fs::path(dir) / name;
            if (fs::exists(cand) && fs::is_regular_file(cand)) return cand.string();
        }
    }
    for (const char* extra : {"/opt/homebrew/bin", "/usr/local/bin"}) {
        fs::path cand = fs::path(extra) / name;
        if (fs::exists(cand) && fs::is_regular_file(cand)) return cand.string();
    }
    return {};
}

std::string quoteYosys(const std::string& s) {
    std::string out = "\"";
    for (char c : s) {
        if (c == '\\' || c == '"') out.push_back('\\');
        out.push_back(c);
    }
    out.push_back('"');
    return out;
}

void parseFailureDetails(const std::string& text, FormalResult& r) {
    std::smatch m;
    static const std::regex kStepRe(R"(Assert failed in [^:]+:\s*([^\n]+?)(?:\s+in step\s+(\d+))?\s*$)",
                                    std::regex::ECMAScript);
    std::istringstream lines(text);
    std::string line;
    while (std::getline(lines, line)) {
        if (line.find("Assert failed") != std::string::npos) {
            r.failedAssert = line;
            static const std::regex kNumRe(R"(step\s+(\d+))");
            if (std::regex_search(line, m, kNumRe)) r.failedStep = std::stoi(m[1].str());
            break;
        }
    }
    if (r.failedStep < 0) {
        static const std::regex kFailStepRe(R"(Checking assertions in step (\d+)\.\.\.\s*\n[^\n]*failed)",
                                            std::regex::ECMAScript);
        if (std::regex_search(text, m, kFailStepRe)) r.failedStep = std::stoi(m[1].str());
    }
}

std::pair<FormalStatus, std::string> runSmtBmc(const std::string& smtbmcExe,
                                               const std::string& solver,
                                               const std::string& smt2Path,
                                               const std::string& vcdPath,
                                               bool induction,
                                               bool cover,
                                               int depth,
                                               int timeoutMs) {
    std::vector<std::string> args = {"-s", solver, "-t", std::to_string(depth)};
    if (induction) args.push_back("-i");
    if (cover) args.push_back("-c");
    if (!vcdPath.empty()) {
        args.push_back("--dump-vcd");
        args.push_back(vcdPath);
    }
    args.push_back(smt2Path);
    acutesim::orchestration::Subprocess proc(smtbmcExe, args);
    proc.setTimeout(std::chrono::milliseconds(timeoutMs));
    const auto res = proc.run();
    const std::string combined = res.stdout_output + "\n" + res.stderr_output;
    if (res.timed_out) return {FormalStatus::Unknown, combined};
    const bool passed = (combined.find("Status: PASSED") != std::string::npos) && res.exit_code == 0;
    const bool failed = (combined.find("Status: FAILED") != std::string::npos);
    if (cover) {
        if (passed) return {FormalStatus::CoverReached, combined};
        if (failed) return {FormalStatus::Unreachable, combined};
        return {FormalStatus::Unknown, combined};
    }
    if (induction) {
        if (passed) return {FormalStatus::Proven, combined};
        return {FormalStatus::Unknown, combined};  // failed induction step alone != counterexample from reset
    }
    if (passed) return {FormalStatus::BoundedPass, combined};
    if (failed) return {FormalStatus::Counterexample, combined};
    return {FormalStatus::Unknown, combined};
}

}  // namespace

std::string formalStatusName(FormalStatus s) {
    switch (s) {
        case FormalStatus::Proven:         return "proven";
        case FormalStatus::BoundedPass:    return "bounded_pass";
        case FormalStatus::CoverReached:   return "cover_reached";
        case FormalStatus::Counterexample: return "counterexample";
        case FormalStatus::Unreachable:    return "unreachable";
        case FormalStatus::Unknown:        return "unknown";
        case FormalStatus::ToolMissing:    return "tool_missing";
        case FormalStatus::Error:          return "error";
    }
    return "error";
}

std::string detectFormalSolver(const std::string& preferred) {
    if (preferred == "z3") return findOnPath("z3").empty() ? "" : "z3";
    if (preferred == "yices") return findOnPath("yices-smt2").empty() ? "" : "yices";
    if (!findOnPath("z3").empty()) return "z3";
    if (!findOnPath("yices-smt2").empty()) return "yices";
    return {};
}

FormalResult runUnboundedFormal(const FormalSpec& spec) {
    FormalResult r;
    if (spec.sources.empty() || spec.topModule.empty() || spec.depth < 1) {
        r.error = "formal spec requires sources, topModule, and depth >= 1";
        return r;
    }
    for (const auto& s : spec.sources) {
        if (!fs::exists(s)) {
            r.error = "missing source file: " + s;
            return r;
        }
    }
    const std::string yosysExe = findOnPath("yosys");
    const std::string smtbmcExe = findOnPath("yosys-smtbmc");
    const std::string solver = detectFormalSolver(spec.solver);
    if (yosysExe.empty() || smtbmcExe.empty() || solver.empty()) {
        r.status = FormalStatus::ToolMissing;
        r.error = std::string("missing tool(s): yosys=") + (yosysExe.empty() ? "no" : "ok") +
                  " yosys-smtbmc=" + (smtbmcExe.empty() ? "no" : "ok") +
                  " solver=" + (solver.empty() ? "none" : solver);
        return r;
    }
    r.solverUsed = solver;
    const fs::path wdir = spec.workDir.empty() ? (fs::temp_directory_path() / "openvlsi_formal") : fs::path(spec.workDir);
    std::error_code ec;
    fs::create_directories(wdir, ec);
    if (ec) {
        r.error = "cannot create workDir: " + ec.message();
        return r;
    }
    r.smt2Path = (wdir / (spec.topModule + ".smt2")).string();
    const std::string vcdPath = (wdir / (spec.topModule + "_witness.vcd")).string();

    std::ostringstream ycmd;
    ycmd << "read_verilog -sv -formal";
    for (const auto& s : spec.sources) ycmd << " " << quoteYosys(s);
    ycmd << "; prep -top " << spec.topModule
         << "; async2sync; flatten; opt_clean"
         << "; write_smt2 -wires " << quoteYosys(r.smt2Path);

    acutesim::orchestration::Subprocess yosysProc(yosysExe, {"-q", "-p", ycmd.str()});
    yosysProc.setTimeout(std::chrono::milliseconds(spec.timeoutMs));
    const auto yres = yosysProc.run();
    r.log += yres.stdout_output + "\n" + yres.stderr_output;
    if (yres.exit_code != 0 || !fs::exists(r.smt2Path)) {
        r.status = FormalStatus::Error;
        r.error = "Yosys SMT2 generation failed";
        return r;
    }

    if (spec.mode == FormalMode::Cover) {
        auto [st, out] = runSmtBmc(smtbmcExe, solver, r.smt2Path, vcdPath, false, true, spec.depth, spec.timeoutMs);
        r.status = st;
        r.log += out;
        if (st == FormalStatus::CoverReached && fs::exists(vcdPath)) r.vcdPath = vcdPath;
        return r;
    }

    if (spec.mode == FormalMode::Bmc || spec.mode == FormalMode::Prove) {
        auto [bmcSt, bmcOut] = runSmtBmc(smtbmcExe, solver, r.smt2Path, vcdPath, false, false, spec.depth, spec.timeoutMs);
        r.log += bmcOut;
        if (bmcSt == FormalStatus::Counterexample) {
            r.status = FormalStatus::Counterexample;
            parseFailureDetails(bmcOut, r);
            if (fs::exists(vcdPath)) r.vcdPath = vcdPath;
            return r;
        }
        if (bmcSt != FormalStatus::BoundedPass) {
            r.status = bmcSt;
            return r;
        }
        if (spec.mode == FormalMode::Bmc) {
            r.status = FormalStatus::BoundedPass;
            return r;
        }
    }

    // Unbounded k-induction step
    auto [indSt, indOut] = runSmtBmc(smtbmcExe, solver, r.smt2Path, "", true, false, spec.depth, spec.timeoutMs);
    r.log += indOut;
    r.status = indSt;
    return r;
}

}  // namespace flow
