// The RTL stage: a digital design's sources, read and written, and checked. A design is a record beside the workspace (rtl/<name>.json): its Verilog, its top, its testbenches.
#include "cmd/registry.h"
#include "flow/memory.h"
#include "flow/rtl_flow.h"
#include "flow/subprocess.h"
#include "oadb/oadb.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QTemporaryFile>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace cmd {

namespace {

namespace fs = std::filesystem;
using namespace acutesim::compute::orchestration;

const QJsonObject kDesign = param("string", "the design's name: letters, digits, _");
const QJsonObject kFiles = {{"type", "array"}, {"description", "absolute paths"}, {"items", QJsonObject{{"type", "string"}}}};

std::string s(const QJsonObject& a, const char* key) { return a[key].toString().toStdString(); }
QString q(const std::string& text) { return QString::fromStdString(text); }

fs::path designFile(Context& c, const QJsonObject& a) {
    static const QRegularExpression good("^[A-Za-z0-9_]+$");
    if (!good.match(a["design"].toString()).hasMatch()) throw std::invalid_argument("a design's name is letters, digits and _");
    return fs::absolute(fs::path(c.workspace.file()).parent_path()) / "rtl" / (s(a, "design") + ".json");
}

void needAbsolute(const QJsonValue& files, const char* what) {
    for (const auto& v : files.toArray()) {
        const fs::path f = v.toString().toStdString();
        if (!f.is_absolute()) throw std::invalid_argument(std::string(what) + " must be absolute paths: " + f.string());
        if (!fs::exists(f)) throw std::invalid_argument(std::string("no file ") + f.string());
    }
}

QJsonObject readDesign(const fs::path& file) {
    QFile f(QString::fromStdString(file.string()));
    if (!f.open(QIODevice::ReadOnly)) throw std::invalid_argument("no design " + file.stem().string());
    return QJsonDocument::fromJson(f.readAll()).object();
}

// iverilog's "file:line: message" lines, with what it calls each
QJsonArray diagnostics(const std::string& log) {
    static const QRegularExpression line("^(.+?):(\\d+):\\s*(?:(error|warning|sorry|syntax error)[: ]*)?(.*)$", QRegularExpression::MultilineOption);
    QJsonArray out;
    auto it = line.globalMatch(q(log));
    while (it.hasNext()) {
        const auto m = it.next();
        const QString kind = m.captured(3), rest = m.captured(4).trimmed();
        out.append(QJsonObject{{"file", m.captured(1)}, {"line", m.captured(2).toInt()},
                               {"severity", kind == "warning" ? "warning" : kind.isEmpty() && rest.startsWith("warning") ? "warning" : "error"},
                               {"message", kind.contains("syntax") ? kind + (rest.isEmpty() ? QString() : ": " + rest) : rest}});
    }
    return out;
}

}  // namespace

void addRtlCommands(Registry& r) {
    r.add({"rtl_design_set", "Records a digital design: its Verilog, its top module, its testbenches and clock. Replaces one of that name.",
           object({{"design", kDesign}, {"verilog", kFiles}, {"top", param("string", "the top module")}},
                  {{"testbenches", kFiles}, {"clock_port", param("string", "the clock's port (default clk)")}, {"clock_period_ns", param("number", "the clock's period in ns (default 10)")},
                   {"platform", param("string", "a platform of flow_platforms (default ihp-sg13g2)")}, {"core_utilization", param("number", "percent of the core the cells fill (default 40)")}}),
           [](Context& c, const QJsonObject& a) {
               const fs::path file = designFile(c, a);
               if (a["verilog"].toArray().isEmpty()) throw std::invalid_argument("a design needs its Verilog");
               needAbsolute(a["verilog"], "verilog");
               needAbsolute(a["testbenches"], "testbenches");
               const QString top = a["top"].toString();
               static const QRegularExpression name("^[A-Za-z_][A-Za-z0-9_$]*$");
               if (!name.match(top).hasMatch()) throw std::invalid_argument("the top must be a Verilog name");
               QJsonObject design = a;
               if (!design.contains("clock_port")) design["clock_port"] = "clk";
               if (!design.contains("clock_period_ns")) design["clock_period_ns"] = 10.0;
               if (!design.contains("platform")) design["platform"] = "ihp-sg13g2";
               if (!flow::findPlatform(s(design, "platform"))) throw std::invalid_argument("no platform " + s(design, "platform") + " (known: " + flow::knownPlatforms() + ")");
               fs::create_directories(file.parent_path());
               std::ofstream(file) << QJsonDocument(design).toJson().toStdString();
               return QJsonValue(design);
           }});
    r.add({"rtl_design_new", "Starts a digital design from nothing: a small working one (a counter) and a testbench that checks it, in rtl/<design>/ beside the workspace, recorded as a design. Returns the record. Files that are there are never written over.",
           object({{"design", kDesign}}, {{"platform", param("string", "a platform of flow_platforms (default ihp-sg13g2)")}}),
           [&r](Context& c, const QJsonObject& a) {
               const fs::path record = designFile(c, a), dir = record.parent_path() / s(a, "design");
               const std::string name = s(a, "design");
               if (!std::isalpha((unsigned char)name[0]) && name[0] != '_') throw std::invalid_argument("a design's name starts with a letter: it is its module's name too");
               if (fs::exists(record)) throw std::invalid_argument("there is a design " + name + " already");
               const fs::path source = dir / (name + ".v"), bench = dir / ("tb_" + name + ".v");
               for (const auto& f : {source, bench})
                   if (fs::exists(f)) throw std::invalid_argument("there is a file " + f.string() + " already");
               const auto write = [&](const fs::path& f, std::string text) {
                   for (size_t at; (at = text.find("NAME")) != std::string::npos;) text.replace(at, 4, name);
                   std::ofstream out(f);
                   out << text;
                   if (!out.flush()) throw std::runtime_error("cannot write " + f.string());
               };
               fs::create_directories(dir);
               write(source, R"(// An 8-bit counter, to start from: change it to what you want to build.
module NAME (
    input  wire       clk,     // everything happens on its rising edge
    input  wire       rst_n,   // low: back to zero
    input  wire       enable,  // high: count
    output reg  [7:0] count
);
    always @(posedge clk)
        if (!rst_n)      count <= 8'd0;
        else if (enable) count <= count + 8'd1;
endmodule
)");
               write(bench, R"(// Checks NAME: it drives the inputs, compares the outputs, and prints PASS or FAIL.
`timescale 1ns / 1ps
`ifndef PERIOD
`define PERIOD 10
`endif
module tb_NAME;
    reg clk = 0, rst_n = 0, enable = 0;
    wire [7:0] count;
    NAME dut (.clk(clk), .rst_n(rst_n), .enable(enable), .count(count));

    always #(`PERIOD / 2.0) clk = ~clk;

    integer errors = 0;
    task expect_count(input [7:0] wanted);
        if (count !== wanted) begin
            $display("FAIL: count is %0d, not %0d, at %0t", count, wanted, $time);
            errors = errors + 1;
        end
    endtask

    initial begin
        repeat (3) @(negedge clk);  // inputs change on the falling edge, away from the one that reads them
        rst_n = 1;
        enable = 1;
        repeat (20) @(negedge clk);
        expect_count(20);
        enable = 0;
        repeat (5) @(negedge clk);
        expect_count(20);           // it holds still
        rst_n = 0;
        @(negedge clk);
        expect_count(0);
        if (errors == 0) $display("PASS");
        $finish;
    end
endmodule
)");
               QJsonObject args{{"design", a["design"]}, {"top", a["design"]}, {"verilog", QJsonArray{q(source.string())}}, {"testbenches", QJsonArray{q(bench.string())}},
                                {"core_utilization", 10}};  // so few cells filling 40 % make a core too narrow for a power grid's straps
               if (a.contains("platform")) args["platform"] = a["platform"];
               const Result made = r.call(c, "rtl_design_set", args);
               if (!made.ok) throw std::invalid_argument(made.error.toStdString());
               return made.value;
           }});
    r.add({"rtl_design_get", "A digital design's record.", object({{"design", kDesign}}),
           [](Context& c, const QJsonObject& a) { return QJsonValue(readDesign(designFile(c, a))); }, true});
    r.add({"rtl_design_list", "The digital designs recorded in this workspace.", object({}),
           [](Context& c, const QJsonObject&) {
               QJsonArray out;
               const fs::path dir = fs::absolute(fs::path(c.workspace.file()).parent_path()) / "rtl";
               if (!fs::is_directory(dir)) return QJsonValue(out);
               std::vector<fs::path> files;
               for (const auto& e : fs::directory_iterator(dir))
                   if (e.path().extension() == ".json") files.push_back(e.path());
               std::sort(files.begin(), files.end());
               for (const auto& f : files) out.append(readDesign(f));
               return QJsonValue(out);
           },
           true});
    r.add({"rtl_design_remove", "Forgets a digital design; its files stay.", object({{"design", kDesign}}),
           [](Context& c, const QJsonObject& a) {
               const fs::path file = designFile(c, a);
               if (!fs::remove(file)) throw std::invalid_argument("no design " + s(a, "design"));
               return QJsonValue(true);
           }});
    r.add({"rtl_lint", "Compiles a design's Verilog (or the files given) with Icarus and returns each error and warning: file, line, message. It finds its top with top given. clean is true with no errors.",
           object({}, {{"design", kDesign}, {"verilog", kFiles}, {"top", param("string", "the top module")}}),
           [](Context& c, const QJsonObject& a) {
               QJsonArray files = a["verilog"].toArray();
               QString top = a["top"].toString();
               if (a.contains("design")) {
                   const QJsonObject design = readDesign(designFile(c, a));
                   if (files.isEmpty()) files = design["verilog"].toArray();
                   if (top.isEmpty()) top = design["top"].toString();
               }
               if (files.isEmpty()) throw std::invalid_argument("give a design, or verilog");
               const RtlFlowTools tools = RtlFlowTools::detect();
               if (tools.iverilog.empty()) throw std::runtime_error("Icarus Verilog is needed");
               std::vector<std::string> args{"-g2012", "-Wall", "-t", "null"};
               if (!top.isEmpty()) {
                   args.push_back("-s");
                   args.push_back(top.toStdString());
               }
               std::vector<std::string> sources;
               for (const auto& f : files) sources.push_back(f.toString().toStdString());
               // a memory of a process's own is known by its ports
               QTemporaryFile ports;
               std::string modules;
               for (const flow::Platform* p : flow::platforms()) {
                   const flow::Named named = flow::memoriesIn(flow::memories(*p, tools.flowDir), sources);
                   for (const auto& m : named.memories)
                       if (std::find(named.own.begin(), named.own.end(), m.cell) == named.own.end()) modules += flow::memoryPorts(m);
                   if (!modules.empty()) break;
               }
               if (!modules.empty() && ports.open()) {
                   ports.write(modules.data(), (qint64)modules.size());
                   ports.flush();
                   args.push_back("-l"), args.push_back(ports.fileName().toStdString());
               }
               args.insert(args.end(), sources.begin(), sources.end());
               acutesim::orchestration::Subprocess p(tools.iverilog, args);
               const auto res = p.run();
               const std::string log = res.stdout_output + res.stderr_output;
               const QJsonArray found = diagnostics(log);
               int errors = 0;
               for (const auto& d : found) errors += d.toObject()["severity"] == "error";
               const bool clean = res.exit_code == 0 && errors == 0;
               QJsonObject out{{"clean", clean}, {"diagnostics", found}, {"errors", errors}, {"warnings", (int)found.size() - errors}};
               if (res.exit_code != 0 && !errors) out["log"] = q(log);
               return QJsonValue(out);
           },
           true});
    r.add({"rtl_memories", "The memories a process comes with, to use in Verilog by their names: each one's words and bits (0: its files do not say), size in um, ports, and Verilog that places it (instance). "
                           "A design that names one needs nothing else: flow_run brings its layout, timing and netlist and joins its supplies, test_run its model.",
           object({{"platform", param("string", "the process's platform, as ihp-sg13g2 (flow_platforms)")}}),
           [](Context&, const QJsonObject& a) {
               const flow::Platform* pdk = flow::findPlatform(s(a, "platform"));
               if (!pdk) throw std::invalid_argument("unknown platform " + s(a, "platform") + " (known: " + flow::knownPlatforms() + ")");
               QJsonArray out;
               for (const auto& m : flow::memories(*pdk, RtlFlowTools::detect().flowDir)) {
                   QJsonArray ports;
                   for (const auto& p : m.ports) ports.append(QJsonObject{{"name", q(p.name)}, {"width", p.width}, {"direction", q(p.direction)}});
                   out.append(QJsonObject{{"cell", q(m.cell)}, {"words", m.words}, {"bits", m.bits}, {"width_um", m.width}, {"height_um", m.height}, {"ports", ports}, {"instance", q(flow::memoryInstance(m))}});
               }
               return QJsonValue(out);
           },
           true});
    r.add({"rtl_read", "A source file's text.", object({{"file", param("string", "an absolute path")}}),
           [](Context&, const QJsonObject& a) {
               const fs::path f = s(a, "file");
               if (!f.is_absolute()) throw std::invalid_argument("the file must be an absolute path");
               std::ifstream in(f);
               if (!in) throw std::invalid_argument("cannot read " + f.string());
               return QJsonValue(q(std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>())));
           },
           true});
    r.add({"rtl_write", "Writes a source file's text, whole. Returns its size.", object({{"file", param("string", "an absolute path")}, {"text", param("string", "its text")}}),
           [](Context&, const QJsonObject& a) {
               const fs::path f = s(a, "file");
               if (!f.is_absolute()) throw std::invalid_argument("the file must be an absolute path");
               if (!fs::is_directory(f.parent_path())) throw std::invalid_argument("no directory " + f.parent_path().string());
               const fs::path tmp = f.string() + ".openvlsi-tmp";
               const std::string text = s(a, "text");
               {
                   std::ofstream out(tmp);
                   if (!(out << text) || !out.flush()) throw std::runtime_error("cannot write " + f.string());
               }
               fs::rename(tmp, f);  // a crash leaves the old file or the new one
               return QJsonValue((double)text.size());
           },
           true});
}

}  // namespace cmd
