#pragma once
// Unbounded formal property verification engine (JasperGold / VC Formal layer, Qt-free).
// Compiles SystemVerilog/Verilog-formal sources with Yosys -> SMT-LIB2 and runs
// yosys-smtbmc with Z3 (primary) or Yices2 (secondary) for:
//   - BMC (bounded counterexample search)
//   - Induction (unbounded k-induction safety proofs, -i)
//   - Cover (reachability witness generation, -c)
//   - Prove (BMC check followed by unbounded k-induction)
// Produces real VCD witness/counterexample traces on disk.
#include <string>
#include <vector>

namespace flow {

enum class FormalMode { Bmc, Induction, Cover, Prove };

enum class FormalStatus {
    Proven,          // Unbounded k-induction succeeded
    BoundedPass,     // BMC passed up to depth (not yet unbounded)
    CoverReached,    // Cover point hit (witness VCD generated)
    Counterexample,  // Assertion violated (counterexample VCD generated)
    Unreachable,     // Cover point unreachable up to depth
    Unknown,         // Solver timeout / inconclusive induction step
    ToolMissing,     // yosys / yosys-smtbmc / z3 / yices-smt2 unavailable
    Error,           // Parse / synthesis / IO failure
};

struct FormalSpec {
    std::vector<std::string> sources;
    std::string topModule;
    std::string workDir;
    FormalMode mode = FormalMode::Prove;
    int depth = 20;
    std::string solver = "auto";  // "auto" | "z3" | "yices"
    int timeoutMs = 60000;
};

struct FormalResult {
    FormalStatus status = FormalStatus::Error;
    std::string solverUsed;
    std::string smt2Path;
    std::string vcdPath;
    std::string failedAssert;
    int failedStep = -1;
    std::string log;
    std::string error;

    bool ok() const {
        return status == FormalStatus::Proven ||
               status == FormalStatus::BoundedPass ||
               status == FormalStatus::CoverReached;
    }
};

std::string formalStatusName(FormalStatus s);
std::string detectFormalSolver(const std::string& preferred = "auto");
FormalResult runUnboundedFormal(const FormalSpec& spec);

}  // namespace flow
