// The RTL stage: a digital design's sources, read and written, and checked. A design is a record beside the workspace (rtl/<name>.json): its Verilog, its top, its testbenches.
#include "cmd/board.h"
#include "flow/host.h"
#include "sim/gates.h"
#include "cmd/registry.h"
#include "flow/memory.h"
#include "flow/rtl_flow.h"
#include "flow/subprocess.h"
#include "oadb/oadb.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QTemporaryDir>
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

// A first testbench for a module, from its ports: its clock runs, its reset is held and let go, its other inputs change at random, and no output may be unknown then
// ponytail: ports in the module's header (ANSI), as nearly all Verilog has them; a module written otherwise is refused, and wants Yosys to read it
std::string firstTestbench(QString text, const QString& top, const QString& clock) {
    static const QRegularExpression comment("//[^\n]*|/\\*.*?\\*/", QRegularExpression::DotMatchesEverythingOption);
    text.replace(comment, " ");
    const QRegularExpression head("\\bmodule\\s+" + QRegularExpression::escape(top) + "\\s*(?:#\\s*\\((.*?)\\)\\s*)?\\(([^;]*)\\)\\s*;", QRegularExpression::DotMatchesEverythingOption);
    const auto found = head.match(text);
    if (!found.hasMatch()) throw std::invalid_argument("no module " + top.toStdString() + " with its ports in its header");
    QString parameters, signalsHere, wires, random, unknown;
    static const QRegularExpression parameter("([A-Za-z_]\\w*)\\s*=\\s*([^,]+)");
    for (auto it = parameter.globalMatch(found.captured(1)); it.hasNext();) {  // at their defaults, so that a port's range can name them
        const auto m = it.next();
        parameters += "    localparam " + m.captured(1) + " = " + m.captured(2).trimmed() + ";\n";
    }
    static const QRegularExpression port("^\\s*(?:(input|output|inout)\\b)?\\s*(?:(?:wire|reg|logic|var)\\b\\s*)*((?:signed\\b)?\\s*(?:\\[[^\\]]*\\])?)\\s*([A-Za-z_]\\w*)\\s*$"),
        resets("^(a|s)?_?n?_?(rst|reset)|(rst|reset)_?n?$", QRegularExpression::CaseInsensitiveOption), low("(_n|_b|_ni|n)$|^a?n_?r", QRegularExpression::CaseInsensitiveOption);
    QString way, range, pins, reset;
    bool clocked = false, held = false;
    for (const QString& one : found.captured(2).split(',')) {
        const auto m = port.match(one);
        if (!m.hasMatch()) throw std::invalid_argument("the port '" + one.simplified().toStdString() + "' of " + top.toStdString() + " is not one this can read");
        if (!m.captured(1).isEmpty()) way = m.captured(1), range = m.captured(2).simplified();
        if (way.isEmpty()) throw std::invalid_argument(top.toStdString() + "'s ports say nothing of their direction in its header");
        const QString name = m.captured(3), typed = range.isEmpty() ? " " : " " + range + " ";
        pins += (pins.isEmpty() ? "." : ", .") + name + "(" + name + ")";
        if (way != "input") {
            signalsHere += "    wire" + typed + name + ";\n";
            if (way == "output") unknown += "            if (^" + name + " === 1'bx) begin $display(\"FAIL: " + name + " is %b at %0t\", " + name + ", $time); errors = errors + 1; end\n";
        } else if (name == clock) {
            clocked = true;
            signalsHere += "    reg " + name + " = 0;\n";
        } else if (reset.isEmpty() && resets.match(name).hasMatch()) {
            reset = name, held = !low.match(name).hasMatch();
            signalsHere += "    reg " + name + " = " + (held ? "1" : "0") + ";  // on\n";
        } else {
            signalsHere += "    reg" + typed + name + " = 0;\n";
            random += "            " + name + " = {$random, $random, $random, $random};\n";
        }
    }
    const QString step = clocked ? "@(negedge " + clock + ");" : "#10;";
    return ("// A first test of " + top + ": random inputs, and no output may be unknown. Say what its outputs should be, and it is a real one.\n"
            "`timescale 1ns / 1ps\n" + (clocked ? "`ifndef PERIOD\n`define PERIOD 10\n`endif\n" : "") + "module tb_" + top + ";\n" + parameters + signalsHere +
            "    " + top + " dut (" + pins + ");\n\n" + (clocked ? "    always #(`PERIOD / 2.0) " + clock + " = ~" + clock + ";\n\n" : "") +
            "    integer k, errors = 0;\n    initial begin\n" + (reset.isEmpty() ? "" : "        repeat (4) " + step + "\n        " + reset + " = " + (held ? "0" : "1") + ";\n") +
            "        for (k = 0; k < 100; k = k + 1) begin\n" + random + "            " + step + "  // " + (clocked ? "inputs change on the falling edge, away from the one that reads them" : "time for it to settle") + "\n" +
            unknown + "        end\n        if (errors == 0) $display(\"PASS\");\n        $finish;\n    end\nendmodule\n").toStdString();
}

// iverilog's "file:line: message" lines, with what it calls each
QJsonArray diagnostics(const std::string& log) {
    static const QRegularExpression line("^(.+?):(\\d+):\\s*(?:(error|warning|sorry|syntax error)[: ]*)?(.*)$", QRegularExpression::MultilineOption);
    QJsonArray out;
    auto it = line.globalMatch(q(log));
    while (it.hasNext()) {
        const auto m = it.next();
        const QString kind = m.captured(3), rest = m.captured(4).trimmed();
        if (rest.startsWith("...:")) continue;  // where the one before points to
        out.append(QJsonObject{{"file", m.captured(1)}, {"line", m.captured(2).toInt()},
                               {"severity", kind == "warning" ? "warning" : kind.isEmpty() && rest.startsWith("warning") ? "warning" : "error"},
                               {"message", kind.contains("syntax") ? kind + (rest.isEmpty() ? QString() : ": " + rest) : rest}});
    }
    return out;
}

}  // namespace

QJsonArray boardExamples() {
    QFile f(":/examples/board/examples.json");
    return f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).array() : QJsonArray();
}

QJsonObject gatesOf(const std::vector<std::string>& verilog, const std::string& top, std::string* log) {
    const RtlFlowTools tools = RtlFlowTools::detect();
    if (tools.yosys.empty()) throw std::runtime_error("Yosys is needed to make gates of Verilog (Options > EDA Tools says where it is looked for)");
    static const QRegularExpression name("^[A-Za-z_][A-Za-z0-9_$]*$");
    if (!name.match(q(top)).hasMatch()) throw std::invalid_argument("a module's name is letters, digits and _");
#ifdef __EMSCRIPTEN__  // (there Yosys has a /tmp of its own)
    fs::create_directories("/gates");
    QTemporaryDir dir("/gates/XXXXXX");
#else
    QTemporaryDir dir;
#endif
    std::string read;
    bool memories = false;  // (a process's own memory is not in the design's Verilog, and is no mistake)
    for (const auto& f : verilog) {
        if (f.find('"') != std::string::npos) throw std::invalid_argument("a file's name has a quotation mark in it: " + f);
        std::ifstream in(f);
        memories |= std::string((std::istreambuf_iterator<char>(in)), {}).find("RM_IHPSG13_") != std::string::npos;
        read += " \"" + fs::path(f).generic_string() + "\"";  // (Yosys takes a backslash, Windows' slash, for an escape)
    }
    const std::string out = (fs::path(dir.path().toStdString()) / "gates.json").generic_string();
    acutesim::orchestration::Subprocess p(tools.yosys, {"-Q", "-T", "-p", "read_verilog -sv" + read + "; hierarchy " + (memories ? "" : "-check ") + "-top " + top + "; flatten; proc; opt; fsm; opt; memory; opt; techmap; opt; " +
                                                                              sim::kGatesFinish + "; stat; write_json \"" + out + "\""});
    p.setTimeout(std::chrono::seconds(300));
    const auto r = p.run();
    QFile f(q(out));
    const QString said = q(r.stdout_output + r.stderr_output).trimmed();
    if (log) *log = said.toStdString();
    if (r.exit_code != 0 || !f.open(QIODevice::ReadOnly)) {
        const auto wrong = said.lastIndexOf("ERROR:");
        throw std::runtime_error("Yosys: " + (wrong < 0 ? said.right(600) : said.mid(said.lastIndexOf('\n', wrong) + 1)).toStdString());
    }
    return QJsonDocument::fromJson(f.readAll()).object()["modules"][q(top)].toObject();
}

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
    r.add({"rtl_design_new", "Starts a digital design from nothing: a small working one (a counter) and a testbench that checks it, in rtl/<design>/ beside the workspace, recorded as a design. Or one of rtl_examples. Returns the record. Files that are there are never written over.",
           object({{"design", kDesign}}, {{"platform", param("string", "a platform of flow_platforms (default ihp-sg13g2)")}, {"example", param("string", "an example of rtl_examples (default: the counter)")}}),
           [&r](Context& c, const QJsonObject& a) {
               const fs::path record = designFile(c, a), dir = record.parent_path() / s(a, "design");
               const std::string name = s(a, "design");
               if (!std::isalpha((unsigned char)name[0]) && name[0] != '_') throw std::invalid_argument("a design's name starts with a letter: it is its module's name too");
               if (fs::exists(record)) throw std::invalid_argument("there is a design " + name + " already");
               if (a.contains("example")) {  // its files as they are, and its record with their places here
                   const QString from = ":/examples/" + a["example"].toString() + "/";
                   QFile about(from + "design.json");
                   if (a["example"].toString().contains('/') || !about.open(QIODevice::ReadOnly)) throw std::invalid_argument("no example " + s(a, "example") + " (rtl_examples lists them)");
                   if (fs::exists(dir)) throw std::invalid_argument("there is a folder " + dir.string() + " already");
                   QJsonObject args = QJsonDocument::fromJson(about.readAll()).object();
                   fs::create_directories(dir);
                   for (const QFileInfo& f : QDir(from).entryInfoList(QDir::Files)) {
                       const QString to = q((dir / f.fileName().toStdString()).string());
                       if (f.fileName() == "design.json") continue;
                       if (!QFile::copy(f.filePath(), to)) throw std::runtime_error("cannot write " + to.toStdString());
                       QFile::setPermissions(to, QFile::ReadOwner | QFile::WriteOwner | QFile::ReadGroup | QFile::ReadOther);  // (a resource is read-only)
                   }
                   for (const char* k : {"verilog", "testbenches"}) {
                       QJsonArray at;
                       for (const auto& f : args[k].toArray()) at.append(q((dir / f.toString().toStdString()).string()));
                       args[k] = at;
                   }
                   for (const char* k : {"title", "summary", "whose"}) args.remove(k);
                   args["design"] = a["design"];
                   if (a.contains("platform")) args["platform"] = a["platform"];
                   const Result made = r.call(c, "rtl_design_set", args);
                   if (!made.ok) throw std::invalid_argument(made.error.toStdString());
                   return made.value;
               }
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
    r.add({"rtl_testbench_new", "Writes a first testbench for a design that has none, beside its top module, and records it: the clock runs, the reset is held and let go, the other inputs change at random, and an output that is unknown after that is a FAIL. To be added to: it knows nothing of what the design should do. Returns the design.",
           object({{"design", kDesign}}),
           [&r](Context& c, const QJsonObject& a) {
               QJsonObject design = readDesign(designFile(c, a));
               if (!design["testbenches"].toArray().isEmpty()) throw std::invalid_argument("the design has a testbench: " + design["testbenches"].toArray()[0].toString().toStdString());
               const QString top = design["top"].toString();
               const QRegularExpression module("\\bmodule\\s+" + QRegularExpression::escape(top) + "\\b");
               for (const auto& v : design["verilog"].toArray()) {
                   QFile f(v.toString());
                   if (!f.open(QIODevice::ReadOnly)) continue;
                   const QString text = QString::fromUtf8(f.readAll());
                   if (!text.contains(module)) continue;
                   const fs::path bench = fs::path(v.toString().toStdString()).parent_path() / ("tb_" + top.toStdString() + ".v");
                   if (fs::exists(bench)) throw std::invalid_argument("there is a file " + bench.string() + " already: rtl_design_set can name it");
                   const std::string made = firstTestbench(text, top, design["clock_port"].toString("clk"));
                   std::ofstream out(bench);
                   if (!(out << made) || !out.flush()) throw std::runtime_error("cannot write " + bench.string());
                   design["testbenches"] = QJsonArray{q(bench.string())};
                   const Result set = r.call(c, "rtl_design_set", design);
                   if (!set.ok) throw std::invalid_argument(set.error.toStdString());
                   return set.value;
               }
               throw std::invalid_argument("no file of the design has its top module " + top.toStdString());
           }});
    r.add({"rtl_examples", "The digital designs rtl_design_new can start from beside its counter: each one's name, title, what it is and whose.", object({}),
           [](Context&, const QJsonObject&) {
               QJsonArray out;
               for (const QString& name : QDir(":/examples").entryList(QDir::Dirs)) {
                   QFile f(":/examples/" + name + "/design.json");
                   if (!f.open(QIODevice::ReadOnly)) continue;
                   const QJsonObject d = QJsonDocument::fromJson(f.readAll()).object();
                   out.append(QJsonObject{{"example", name}, {"title", d["title"]}, {"summary", d["summary"]}, {"whose", d["whose"]}});
               }
               return QJsonValue(out);
           }, true});
    r.add({"board_examples", "The small designs to try on a board: each one's title, what it does, its Verilog, and its gates as Yosys made them.", object({}), [](Context&, const QJsonObject&) { return QJsonValue(boardExamples()); }, true});
    r.add({"rtl_gates", "Has Yosys make simple gates of a design (or of the files given, with top): netlist, as Yosys writes a module, its cells by type, how many of them are flip-flops, and all Yosys said (log).",
           object({}, {{"design", kDesign}, {"verilog", kFiles}, {"top", param("string", "the top module of the files")}}),
           [](Context& c, const QJsonObject& a) {
               QJsonArray files = a["verilog"].toArray();
               QString top = a["top"].toString();
               if (a.contains("design")) {
                   const QJsonObject d = readDesign(designFile(c, a));
                   files = d["verilog"].toArray(), top = d["top"].toString();
               }
               if (files.isEmpty()) throw std::invalid_argument("give a design, or verilog with its top");
               needAbsolute(files, "verilog");
               std::vector<std::string> sources;
               for (const auto& f : files) sources.push_back(f.toString().toStdString());
               std::string log;
               const QJsonObject module = gatesOf(sources, top.toStdString(), &log);
               std::map<QString, int> types;
               int held = 0;
               for (const auto& cell : module["cells"].toObject()) {
                   const QString type = cell.toObject()["type"].toString();
                   ++types[type];
                   held += type.contains("DFF") || type.contains("DLATCH");
               }
               QJsonObject cells;
               for (const auto& [type, n] : types) cells[type] = n;
               return QJsonValue(QJsonObject{{"netlist", module}, {"cells", cells}, {"flip_flops", held}, {"log", q(log)}});
           },
           true});
    r.add({"rtl_run", "Runs a design's own gates: Yosys makes them of its Verilog, its reset is let go of, its inputs are set (by port, a number or hexadecimal text), and its clock goes on by edges. What comes of it: each output and, for the last sixteen edges, "
                      "what its registers held (past: the edge's number, then each of registers); said is what it sent as letters, where it has outputs ..valid and ..data. What it does, not how fast.",
           object({}, {{"design", kDesign}, {"example", param("integer", "one of board_examples in place of a design, from 0")}, {"set", param("object", "input: value")}, {"edges", param("integer", "clock edges, 16 where not given")}}),
           [](Context& c, const QJsonObject& a) {
               QJsonObject module;
               if (a.contains("design")) {
                   const QJsonObject d = readDesign(designFile(c, a));
                   std::vector<std::string> files;
                   for (const auto& f : d["verilog"].toArray()) files.push_back(f.toString().toStdString());
                   module = gatesOf(files, s(d, "top"));
               } else {
                   const QJsonArray all = boardExamples();
                   const int k = a["example"].toInt(-1);
                   if (k < 0 || k >= all.size()) throw std::invalid_argument("give a design, or an example from 0 to " + std::to_string(all.size() - 1));
                   module = all[k]["netlist"].toObject();
               }
               const qint64 edges = a["edges"].toInteger(16);
               if (edges < 0 || edges > 10000000) throw std::invalid_argument("edges: 0 to 10000000");
               sim::Board b(module);
               const QJsonObject set = a["set"].toObject();
               for (auto it = set.begin(); it != set.end(); ++it) {
                   const auto at = std::find_if(b.inputs.begin(), b.inputs.end(), [&](int p) { return b.gates.ports[(size_t)p].name == it.key(); });
                   if (at == b.inputs.end()) throw std::invalid_argument("no input " + it.key().toStdString() + " to set");
                   b.put((int)(at - b.inputs.begin()), it->isString() ? it->toString() : QString::number(it->toInteger(), 16));
               }
               for (qint64 k = 0; k < edges; ++k) b.edge();
               QJsonObject outputs;
               for (const int p : b.outputs) outputs[b.gates.ports[(size_t)p].name] = b.gates.hex(b.gates.ports[(size_t)p].bits);
               QJsonArray registers, past;
               for (size_t k = 0; k < b.gates.registers.size() && k < 40; ++k) registers.append(b.gates.registers[k].name);
               for (const auto& row : b.past) {
                   QJsonArray o{(qint64)row[0]};
                   for (size_t k = 1; k < row.size(); ++k) o.append(QString::number(row[k], 16).toUpper());
                   past.append(o);
               }
               return QJsonValue(QJsonObject{{"gates", (qint64)b.gates.gates()}, {"flip_flops", (qint64)b.gates.flipFlops()}, {"memories", (qint64)b.gates.memories()}, {"edges", (qint64)b.edges}, {"outputs", outputs}, {"said", b.said},
                                             {"registers", registers}, {"past", past}});
           },
           true});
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
               std::vector<std::string> args{"-g2012", "-Wall", "-Wno-timescale", "-t", "null"};  // (files with and without a `timescale are no mistake)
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
               host::replaceFile(tmp, f);  // a crash leaves the old file or the new one
               return QJsonValue((double)text.size());
           },
           true});
}

}  // namespace cmd
