#include "flow/formal_unbounded.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <unistd.h>

namespace fs = std::filesystem;

static int gFails = 0;
static void check(bool ok, const char* msg) {
    std::printf("  [%s] %s\n", ok ? "PASS" : "FAIL", msg);
    if (!ok) ++gFails;
}

static void writeFile(const fs::path& p, const char* txt) {
    std::ofstream f(p);
    f << txt;
}

int main() {
    if (flow::detectFormalSolver("z3").empty()) {
        std::puts("SKIP: z3 not installed");
        return 0;
    }
    const fs::path dir = fs::temp_directory_path() / ("ov_formal_unb_" + std::to_string(::getpid()));
    fs::create_directories(dir);

    // 1. Safe inductive mutual-exclusion arbiter (k-induction MUST prove unbounded safety!)
    const fs::path safeSv = dir / "arb_safe.sv";
    writeFile(safeSv, R"(
module arb_safe(input clk, input rst, input req0, input req1, output reg gnt0, output reg gnt1);
  initial begin gnt0 = 0; gnt1 = 0; end
  always @(posedge clk) begin
    if (rst) begin
      gnt0 <= 0; gnt1 <= 0;
    end else if (req0 && !gnt1) begin
      gnt0 <= 1; gnt1 <= 0;
    end else if (req1 && !gnt0) begin
      gnt0 <= 0; gnt1 <= 1;
    end else begin
      gnt0 <= 0; gnt1 <= 0;
    end
  end
  always @(posedge clk) begin
    assert (!(gnt0 && gnt1));
    cover (gnt1);
  end
endmodule
)");

    flow::FormalSpec sProve;
    sProve.sources = {safeSv.string()};
    sProve.topModule = "arb_safe";
    sProve.workDir = (dir / "z3_prove").string();
    sProve.mode = flow::FormalMode::Prove;
    sProve.depth = 10;
    sProve.solver = "z3";
    const auto rProve = flow::runUnboundedFormal(sProve);
    check(rProve.status == flow::FormalStatus::Proven, "Z3 unbounded k-induction proves mutex safety");

    // 2. Same proof verified under Yices2 backend!
    flow::FormalSpec sYices = sProve;
    sYices.workDir = (dir / "yices_prove").string();
    sYices.solver = "yices";
    if (!flow::detectFormalSolver("yices").empty()) {
        const auto rY = flow::runUnboundedFormal(sYices);
        check(rY.status == flow::FormalStatus::Proven, "Yices2 unbounded k-induction proves mutex safety");
    }

    // 3. Cover reachability produces witness VCD
    flow::FormalSpec sCov = sProve;
    sCov.workDir = (dir / "cover").string();
    sCov.mode = flow::FormalMode::Cover;
    const auto rCov = flow::runUnboundedFormal(sCov);
    check(rCov.status == flow::FormalStatus::CoverReached && !rCov.vcdPath.empty() && fs::exists(rCov.vcdPath),
          "Cover mode reaches gnt1 and emits witness VCD");

    // 4. Buggy arbiter produces counterexample VCD
    const fs::path badSv = dir / "arb_bad.sv";
    writeFile(badSv, R"(
module arb_bad(input clk, input rst, input req0, input req1, output reg gnt0, output reg gnt1);
  initial begin gnt0 = 0; gnt1 = 0; end
  always @(posedge clk) begin
    if (rst) begin
      gnt0 <= 0; gnt1 <= 0;
    end else begin
      gnt0 <= req0;
      gnt1 <= req1;
    end
  end
  always @(posedge clk) begin
    assert (!(gnt0 && gnt1));
  end
endmodule
)");
    flow::FormalSpec sBad;
    sBad.sources = {badSv.string()};
    sBad.topModule = "arb_bad";
    sBad.workDir = (dir / "bad").string();
    sBad.mode = flow::FormalMode::Prove;
    sBad.depth = 10;
    sBad.solver = "z3";
    const auto rBad = flow::runUnboundedFormal(sBad);
    check(rBad.status == flow::FormalStatus::Counterexample && !rBad.vcdPath.empty() && fs::exists(rBad.vcdPath),
          "Buggy arbiter caught with counterexample VCD");

    // 5. Fail-closed on missing source
    flow::FormalSpec sMiss;
    sMiss.sources = {(dir / "does_not_exist.sv").string()};
    sMiss.topModule = "nope";
    const auto rMiss = flow::runUnboundedFormal(sMiss);
    check(rMiss.status == flow::FormalStatus::Error, "Fails closed on missing source file");

    std::error_code ec;
    fs::remove_all(dir, ec);
    if (gFails == 0) std::puts("PASS: test_formal_unbounded");
    return gFails ? 1 : 0;
}
