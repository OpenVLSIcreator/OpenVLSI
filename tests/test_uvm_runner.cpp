#include "flow/uvm_runner.h"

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

int main() {
    const fs::path pkg = fs::path(OPENVLSI_SOURCE_DIR) / "uvm" / "uvm_pkg.sv";
    const fs::path dir = fs::temp_directory_path() / ("ov_uvm_test_" + std::to_string(::getpid()));
    fs::create_directories(dir);

    const fs::path dut = dir / "alu8.sv";
    {
        std::ofstream f(dut);
        f << R"(
module alu8(input logic clk, input logic [7:0] a, input logic [7:0] b, output logic [7:0] y);
  always_ff @(posedge clk) y <= a + b;
endmodule
)";
    }

    const fs::path tb = dir / "tb_uvm.sv";
    {
        std::ofstream f(tb);
        f << R"(
import uvm_pkg::*;

class alu_item extends uvm_sequence_item;
  logic [7:0] a, b, got;
  function new(string name = "alu_item"); super.new(name); endfunction
endclass

class alu_sb extends uvm_scoreboard;
  int checked = 0;
  function new(string name = "alu_sb", uvm_component parent = null); super.new(name, parent); endfunction
  virtual function void write_item(uvm_sequence_item item);
    alu_item tr;
    if ($cast(tr, item)) begin
      checked++;
      if (tr.got !== (tr.a + tr.b))
        uvm_report_server::error("SB", $sformatf("mismatch: %0h+%0h got %0h", tr.a, tr.b, tr.got));
    end
  endfunction
endclass

class alu_env extends uvm_env;
  uvm_sequencer sqr;
  uvm_monitor mon;
  alu_sb sb;
  function new(string name = "alu_env", uvm_component parent = null); super.new(name, parent); endfunction
  virtual function void build_phase(uvm_phase phase);
    sqr = new("sqr", this);
    mon = new("mon", this);
    sb  = new("sb", this);
  endfunction
  virtual function void connect_phase(uvm_phase phase);
    mon.ap.connect(sb);
  endfunction
endclass

module tb_uvm;
  logic clk = 0;
  logic [7:0] a = 0, b = 0, y;
  always #5 clk = ~clk;
  alu8 dut(.clk(clk), .a(a), .b(b), .y(y));

  class alu_test extends uvm_test;
    alu_env env;
    function new(string name = "alu_test"); super.new(name, null); endfunction
    virtual function void build_phase(uvm_phase phase);
      env = new("env", this);
    endfunction
    virtual task run_phase(uvm_phase phase);
      uvm_report_server::info("TEST", "starting 16 constrained-random ALU transactions");
      for (int i = 0; i < 16; i++) begin
        alu_item tr = new("tr");
        tr.a = 8'($urandom_range(0, 255));
        tr.b = 8'($urandom_range(0, 255));
        a = tr.a; b = tr.b;
        @(posedge clk); #1;
        tr.got = y;
        env.mon.ap.write(tr);
      end
    endtask
    virtual function void check_phase(uvm_phase phase);
      if (env.sb.checked != 16) uvm_report_server::error("CHK", "expected 16 checked items");
      else uvm_report_server::info("CHK", "all 16 transactions matched");
    endfunction
  endclass

  initial begin
    alu_test t;
    t = new("alu_test");
    run_test(t);
    $finish;
  end
endmodule
)";
    }

    flow::UvmRunSpec spec;
    spec.uvmPkgPath = pkg.string();
    spec.sources = {dut.string(), tb.string()};
    spec.topModule = "tb_uvm";
    spec.workDir = (dir / "work").string();
    spec.enableCoverage = true;
    const auto res = flow::runUvmVerilator(spec);
    if (!res.compiled && res.error.find("not found") != std::string::npos) {
        std::puts("SKIP: verilator not installed");
        std::error_code ec;
        fs::remove_all(dir, ec);
        return 0;
    }
    if (!res.passed) std::fprintf(stderr, "LOG:\n%s\nERR: %s\n", res.log.c_str(), res.error.c_str());
    check(res.compiled, "Verilator compiled UVM testbench");
    check(res.passed, "UVM testbench passed all phases with 0 errors");
    check(res.infoCount >= 2 && res.errorCount == 0 && res.fatalCount == 0, "UVM summary counts parsed");
    check(!res.coveragePath.empty() && fs::exists(res.coveragePath), "Verilator line coverage .dat emitted");

    flow::UvmRunSpec bad;
    bad.uvmPkgPath = pkg.string();
    bad.sources = {(dir / "missing.sv").string()};
    bad.topModule = "nope";
    check(!flow::runUvmVerilator(bad).passed, "Fails closed on missing source");

    std::error_code ec;
    fs::remove_all(dir, ec);
    if (gFails == 0) std::puts("PASS: test_uvm_runner");
    return gFails ? 1 : 0;
}
