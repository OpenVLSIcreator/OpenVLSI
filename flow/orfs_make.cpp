// openvlsi-flow -C <flow> NAME=value... target: what stands in for the make that OpenROAD-flow-scripts starts its steps with, where there is no make, shell or
// Python: on Windows. It works out the settings of the design's, the platform's and the flow's own files as make does, and runs the flow's own scripts in turn,
// in Yosys, OpenROAD and KLayout. web/openroad/flow.js is the same for a page.
//   openvlsi-flow --as <name> <argument>...   does what those scripts ask of a system by exec: cp, touch, cat, and two small Python programs of the flow
// (Options > EDA Tools, or MAKE_EXE, chooses between it and a make; tests/test_orfs_make.cpp compares the two where there are both)
#include "flow/subprocess.h"

#include <QCoreApplication>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <map>
#include <regex>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

using Words = std::vector<std::string>;

std::string read(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) throw std::runtime_error("cannot read " + file.string());
    std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    text.erase(std::remove(text.begin(), text.end(), '\r'), text.end());
    return text;
}
void write(const fs::path& file, const std::string& text) {
    std::ofstream out(file, std::ios::binary);
    if (!(out << text)) throw std::runtime_error("cannot write " + file.string());
}
void copyFile(const fs::path& from, const fs::path& to) { fs::copy_file(from, to, fs::copy_options::overwrite_existing); }
std::string trimmed(const std::string& s) {
    const size_t a = s.find_first_not_of(" \t\n"), b = s.find_last_not_of(" \t\n");
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}
Words split(const std::string& s) {
    std::istringstream in(s);
    return {std::istream_iterator<std::string>(in), {}};
}
std::string joined(const Words& w, const char* with = " ") {
    std::string out;
    for (size_t k = 0; k < w.size(); ++k) out += (k ? with : "") + w[k];
    return out;
}
// A path of Windows with the slashes that make, Tcl and the tools all read: C:\a\b is C:/a/b
std::string slashes(std::string t) {
#ifdef _WIN32
    for (size_t i = 0; i + 2 < t.size(); ++i)
        if (std::isalpha((unsigned char)t[i]) && t[i + 1] == ':' && (t[i + 2] == '\\' || t[i + 2] == '/') && (!i || !std::isalnum((unsigned char)t[i - 1])))
            for (i += 2; i < t.size() && !std::isspace((unsigned char)t[i]); ++i) if (t[i] == '\\' && i + 1 < t.size() && t[i + 1] != '\n') t[i] = '/';
#endif
    return t;
}

// The settings that a design's config.mk, its platform's and the flow's own defaults come to: what make gives the scripts as their environment.
// ponytail: assignments, include and ifeq/ifneq/ifdef, with the few functions the platforms use; a config.mk that computes more says what is not known
class Settings {
public:
    explicit Settings(const std::map<std::string, std::string>& given) {
        for (const auto& [name, value] : given) fixed_.insert(name), vars_[name] = {true, value};
        take(get("DESIGN_CONFIG"));
        const std::string config = get("DESIGN_CONFIG");
        for (const auto& [name, value] : std::map<std::string, std::string>{{"DESIGN_DIR", config.substr(0, config.rfind('/'))}, {"FLOW_VARIANT", "base"}, {"DESIGN_NICKNAME", "$(DESIGN_NAME)"}, {"DESIGN_HOME", "$(FLOW_HOME)/designs"},
                 {"PLATFORM_HOME", "$(FLOW_HOME)/platforms"}, {"UTILS_DIR", "$(FLOW_HOME)/util"}, {"SCRIPTS_DIR", "$(FLOW_HOME)/scripts"}, {"PLATFORM_DIR", "$(PLATFORM_HOME)/$(PLATFORM)"}})
            set(name, "?=", value);
        take(get("PLATFORM_DIR") + "/config.mk");
        // (a number's digits as the file has them: 0.20 is not 0.2 to a script that compares words)
        const std::string file = get("SCRIPTS_DIR") + "/variables.json", text = read(file);
        const QJsonObject known = QJsonDocument::fromJson(QByteArray::fromStdString(std::regex_replace(text, std::regex(R"(("default"\s*:\s*)(-?[0-9][0-9.eE+-]*))"), "$1\"$2\""))).object();
        if (known.isEmpty()) throw std::runtime_error("cannot read " + file);
        for (auto it = known.begin(); it != known.end(); ++it)
            if (const QJsonValue v = it.value().toObject()["default"]; !v.isUndefined() && !v.isNull()) set(it.key().toStdString(), "?=", v.toVariant().toString().toStdString());
        for (const auto& [name, folder] : std::map<std::string, std::string>{{"LOG", "logs"}, {"OBJECTS", "objects"}, {"REPORTS", "reports"}, {"RESULTS", "results"}})
            set(name + "_DIR", "=", "$(WORK_HOME)/" + folder + "/$(PLATFORM)/$(DESIGN_NICKNAME)/$(FLOW_VARIANT)");
        set("OPENROAD_ARGS", "=", "-no_init -threads $(NUM_CORES)"), set("STREAM_SYSTEM_EXT", "=", "gds"), set("GDS_FINAL_FILE", "=", "$(RESULTS_DIR)/6_final.gds"), set("GDS_MERGED_FILE", "=", "$(RESULTS_DIR)/6_1_merged.gds");
        set("PYTHON_EXE", "=", "python3"), set("SYNTH_SCRIPT", "?=", "$(SCRIPTS_DIR)/synth.tcl"), set("ADDITIONAL_LEFS", "+=", "");
    }

    std::map<std::string, std::string> all() {
        std::map<std::string, std::string> out;
        for (const auto& [name, unused] : std::map(vars_)) out[name] = trimmed(get(name));
        return out;
    }

private:
    struct Value { bool worked; std::string text; };  // worked out already, or each time it is asked for

    std::string get(const std::string& name) {
        const auto at = vars_.find(name);
        return at == vars_.end() ? "" : at->second.worked ? at->second.text : value(at->second.text);
    }
    void set(const std::string& name, const std::string& how, const std::string& text) {
        const auto had = vars_.find(name);
        if (fixed_.count(name) || (how == "?=" && had != vars_.end())) return;
        if (how == "+=" && had != vars_.end()) had->second.text += " " + (had->second.worked ? value(text) : text);
        else if (how == ":=" || how == "::=") vars_[name] = {true, value(text)};
        else vars_[name] = {false, text};
    }
    static bool here(const std::string& p) { std::error_code ec; return fs::exists(p, ec); }

    std::string call(const std::string& f, const std::string& a) {
        const auto each = [&](const std::function<std::string(const std::string&)>& of) { Words w = split(value(a)); for (auto& x : w) x = of(x); return joined(w); };
        if (f == "strip") return joined(split(value(a)));
        if (f == "abspath") return value(a);
        if (f == "notdir") return each([](const std::string& p) { return p.substr(p.rfind('/') + 1); });
        if (f == "dir") return each([](const std::string& p) { return p.rfind('/') == std::string::npos ? "./" : p.substr(0, p.rfind('/') + 1); });
        if (f == "sort") { const Words w = split(value(a)); const std::set<std::string> one(w.begin(), w.end()); return joined({one.begin(), one.end()}); }
        if (f == "wildcard") {
            Words out;
            for (const auto& p : split(value(a))) {
                if (p.find('*') == std::string::npos) { if (here(p)) out.push_back(p); continue; }
                const std::string folder = p.substr(0, p.rfind('/'));
                const std::regex like(std::regex_replace(std::regex_replace(p.substr(folder.size() + 1), std::regex(R"([.+?^${}()|[\]\\])"), "\\$&"), std::regex(R"(\*)"), ".*"));
                std::set<std::string> found;
                std::error_code ec;
                for (const auto& e : fs::directory_iterator(folder, ec)) if (const std::string name = e.path().filename().string(); std::regex_match(name, like)) found.insert(folder + "/" + name);
                out.insert(out.end(), found.begin(), found.end());
            }
            return joined(out);
        }
        if (f == "if") {
            Words parts{""};
            int deep = 0;
            for (const char c : a) {
                deep += c == '(' || c == '{' ? 1 : c == ')' || c == '}' ? -1 : 0;
                if (c == ',' && !deep && parts.size() < 3) parts.emplace_back();
                else parts.back() += c;
            }
            parts.resize(3);
            return value(trimmed(value(parts[0])).empty() ? parts[2] : parts[1]);
        }
        throw std::runtime_error("config.mk asks make for " + f + ", which this flow does not know: set MAKE_EXE to a GNU make");
    }
    // $(NAME), ${NAME} and $(function words), the brackets matched
    std::string value(const std::string& t) {
        static const std::regex function(R"(^([a-z-]+)\s+([\s\S]*)$)");
        std::string out;
        for (size_t k = 0; k < t.size(); ++k) {
            if (t[k] != '$' || k + 1 == t.size()) { out += t[k]; continue; }
            const char open = t[++k], close = open == '(' ? ')' : open == '{' ? '}' : 0;
            if (open == '$') { out += '$'; continue; }
            if (!close) { out += get(std::string(1, open)); continue; }
            size_t e = ++k;
            for (int deep = 1; e < t.size(); ++e) if (!(deep += t[e] == open ? 1 : t[e] == close ? -1 : 0)) break;
            const std::string inside = t.substr(k, e - k);
            std::smatch m;
            out += std::regex_match(inside, m, function) ? call(m[1], m[2]) : get(value(inside));
            k = e;
        }
        return out;
    }
    void take(const std::string& file) {
        static const std::regex more(R"(\s*\\\n\s*)"), comment(R"((^|[^\\])#.*$)"), equal(R"(^(ifn?eq)\s*\((.*),([^,]*)\)$)"), defined(R"(^(ifn?def)\s+(\S+)$)"), include(R"(^-?include\s+(.*)$)"),
            assign(R"(^((?:(?:export|override)\s+)*)([A-Za-z_][\w.]*)\s*(\?=|\+=|::?=|=)\s*(.*)$)");
        struct If { bool now, had; };
        std::vector<If> on;  // for each if around a line, whether it counts
        std::istringstream lines(std::regex_replace(slashes(read(file)), more, " "));
        for (std::string line; std::getline(lines, line);) {
            line = trimmed(std::regex_replace(line, comment, "$1"));
            if (line.empty()) continue;
            const bool going = std::all_of(on.begin(), on.end(), [](const If& x) { return x.now; });
            std::smatch m;
            if (std::regex_match(line, m, equal)) {
                const bool now = going && (trimmed(value(m[2])) == trimmed(value(m[3]))) == (m[1] == "ifeq");
                on.push_back({now, now});
            } else if (std::regex_match(line, m, defined)) {
                const bool now = going && !get(m[2]).empty() == (m[1] == "ifdef");
                on.push_back({now, now});
            } else if (line == "else" && !on.empty()) {
                on.back().now = !on.back().had, on.back().had = true;
            } else if (line == "endif" && !on.empty()) {
                on.pop_back();
            } else if (!going) {
                continue;
            } else if (std::regex_match(line, m, include)) {
                for (const auto& f : split(value(m[1]))) if (here(f)) take(f);
            } else if (std::regex_match(line, m, assign)) {
                set(m[2], m[3], m[4]);
                if (m[1].str().find("override") != std::string::npos) fixed_.insert(m[2]);  // (an override stands)
            }
        }
    }

    std::map<std::string, Value> vars_;
    std::set<std::string> fixed_;
};

// ── What the scripts ask of a system ──
int as(const Words& a) {
    const std::string name = a.at(0);
    Words files;
    for (size_t k = 1; k < a.size(); ++k) if (a[k].rfind('-', 0) != 0) files.push_back(a[k]);
    if (name == "cat") {
        for (const auto& f : files) std::cout << read(f);
    } else if (name == "cp") {
        for (size_t k = 0; k + 1 < files.size(); ++k) copyFile(files[k], fs::is_directory(files.back()) ? fs::path(files.back()) / fs::path(files[k]).filename() : fs::path(files.back()));
    } else if (name == "touch") {  // touch <file>, touch -r <as old as this> <file>
        const bool like = a.size() > 2 && a[1] == "-r";
        if (!fs::exists(files.back())) write(files.back(), "");
        fs::last_write_time(files.back(), like ? fs::last_write_time(files.front()) : fs::file_time_type::clock::now());
    } else if (name == "non_stage_variables.py") {  // the settings that are other stages' (scripts/non_stage_variables.py)
        const QJsonObject known = QJsonDocument::fromJson(QByteArray::fromStdString(read(fs::path(a.at(1)) / "variables.json"))).object();
        for (auto it = known.begin(); it != known.end(); ++it)
            if (const QJsonArray stages = it.value().toObject()["stages"].toArray(); it.value().toObject().contains("stages") && !stages.contains("All stages") && !stages.contains(QString::fromStdString(a.at(2)))) std::cout << it.key().toStdString() << "\n";
    } else if (name == "mem_dump.py") {  // the design's memories, and that none is bigger than the flow makes of registers (scripts/mem_dump.py)
        long long most = -1;
        std::string file;
        for (size_t k = 2; k < a.size(); ++k) {
            if (a[k] == "--max-bits" && k + 1 < a.size()) most = std::stoll(a[++k]);
            else if (a[k][0] != '-') file = a[k];
        }
        bool over = false;
        std::cout << "Memories found in the design:\n";
        const QJsonObject modules = QJsonDocument::fromJson(QByteArray::fromStdString(read(file))).object()["modules"].toObject();
        for (auto m = modules.begin(); m != modules.end(); ++m)
            for (const auto& c : m.value().toObject()["cells"].toObject()) {
                if (!c.toObject()["type"].toString().startsWith("$mem")) continue;
                const QJsonObject p = c.toObject()["parameters"].toObject();
                const long long size = p["SIZE"].toString().toLongLong(nullptr, 2), width = p["WIDTH"].toString().toLongLong(nullptr, 2);
                std::cout << m.key().toStdString() << ": " << size << " words of " << width << " bits\n";
                over = over || (most >= 0 && size * width > most);
            }
        if (over) {
            std::cerr << "ERROR: a memory of more than " << most << " bits would be made of registers: use one of the process's own (rtl_memories), or raise SYNTH_MEMORY_MAX_BITS\n";
            return 1;
        }
    } else {
        std::cerr << name << " is not known here\n";
        return 1;
    }
    return 0;
}

// Before a script of the flow: exec of those goes to this program, any other as it was; and a place for memories where OpenROAD has no macro placer
std::string prelude(const std::string& scripts) {
    return "rename exec system_exec\n"
           "proc exec { args } {\n"
           "  while { [string match -* [lindex $args 0]] } { set args [lrange $args 1 end] }\n"
           "  if { [regexp {^python3?(\\.exe)?$} [file tail [lindex $args 0]]] } { set args [lrange $args 1 end] }\n"
           "  set name [file tail [lindex $args 0]]\n"
           "  set rest [lrange $args 1 end]\n"
           "  if { $name in { non_stage_variables.py mem_dump.py } } { set rest [linsert $rest 0 {" + scripts + "}] }\n"
           "  if { $name in { cp touch cat non_stage_variables.py mem_dump.py } } { return [system_exec {" + slashes(QCoreApplication::applicationFilePath().toStdString()) + "} --as $name {*}$rest] }\n"
           "  system_exec {*}$args\n"
           "}\n";
}

struct Step { const char *target, *makes, *script, *tool; std::vector<std::pair<const char*, const char*>> copies; };
// The steps from Verilog to a layout, as the flow's Makefile has them: the target it is of, what it makes, its script, whose it is, and what is copied after it
const std::vector<Step> kSteps = {
    {"synth", "1_1_yosys_canonicalize.rtlil", "synth_canonicalize", "yosys", {}},
    {"synth", "1_2_yosys.v", "", "yosys", {{"", "1_2_yosys.sdc"}}},
    {"synth", "1_synth.odb", "synth_odb", "openroad", {}},
    {"floorplan", "2_1_floorplan.odb", "floorplan", "openroad", {{"2_1_floorplan.sdc", "2_floorplan.sdc"}}},
    {"floorplan", "2_2_floorplan_macro.odb", "macro_place", "openroad", {}},
    {"floorplan", "2_3_floorplan_tapcell.odb", "tapcell", "openroad", {}},
    {"floorplan", "2_4_floorplan_pdn.odb", "pdn", "openroad", {{"2_4_floorplan_pdn.odb", "2_floorplan.odb"}}},
    {"place", "3_1_place_gp_skip_io.odb", "global_place_skip_io", "openroad", {}},
    {"place", "3_2_place_iop.odb", "io_placement", "openroad", {}},
    {"place", "3_3_place_gp.odb", "global_place", "openroad", {}},
    {"place", "3_4_place_resized.odb", "resize", "openroad", {}},
    {"place", "3_5_place_dp.odb", "detail_place", "openroad", {{"3_5_place_dp.odb", "3_place.odb"}}},
    {"cts", "4_1_cts.odb", "cts", "openroad", {{"4_1_cts.odb", "4_cts.odb"}}},
    {"route", "5_1_grt.odb", "global_route", "openroad", {}},
    {"route", "5_2_route.odb", "detail_route", "openroad", {}},
    {"route", "5_3_fillcell.odb", "fillcell", "openroad", {{"5_3_fillcell.odb", "5_route.odb"}, {"5_1_grt.sdc", "5_route.sdc"}}},
    {"finish", "6_1_fill.odb", "density_fill", "openroad", {{"5_route.sdc", "6_1_fill.sdc"}}},
    {"finish", "6_final.def", "final_report", "openroad", {}},
    {"finish", "6_final.gds", "merge", "klayout", {{"6_1_merged.gds", "6_final.gds"}}},
};

class Flow {
public:
    Flow(const std::string& home, const std::map<std::string, std::string>& env) : home_(home), env_(env) {
        for (const char* folder : {"RESULTS_DIR", "LOG_DIR", "REPORTS_DIR", "OBJECTS_DIR"}) fs::create_directories(at(folder));
    }

    void to(const std::string& target) {
        if (target == "do-generate_abstract") return openroad("generate_abstract", "generate_abstract");
        if (target.size() > 11 && target.compare(target.size() - 11, 11, "klayout.lyt") == 0) return technology();
        size_t count = 0;
        for (size_t k = 0; k < kSteps.size(); ++k) if (target == kSteps[k].target) count = k + 1;
        if (!count) throw std::runtime_error(target + " is not a step of this flow: set MAKE_EXE to a GNU make");
        const fs::path results = at("RESULTS_DIR");
        bool again = false;  // what follows a step that ran is made anew
        for (size_t k = 0; k < count; ++k) {
            const Step& s = kSteps[k];
            if (!again && fs::exists(results / s.makes)) continue;
            again = true;
            const std::string made = s.makes, step = made == "6_final.def" ? "6_report" : made == "6_final.gds" ? "6_1_merge" : made.substr(0, made.rfind('.'));
            if (std::string(s.tool) == "klayout") merge(step);
            else if (std::string(s.tool) == "yosys") {
                Words args = split(at("YOSYS_FLAGS"));
                args.insert(args.end(), {"-c", script(step, *s.script ? at("SCRIPTS_DIR") + "/" + s.script + ".tcl" : at("SYNTH_SCRIPT"))});
                run(step, s.script, at("YOSYS_EXE"), args);
            } else openroad(step, s.script);
            for (const auto& [from, as] : s.copies) copyFile(*from ? results / from : fs::path(at("SDC_FILE")), results / as);
            if (!fs::exists(results / s.makes)) throw std::runtime_error(step + " did not make " + s.makes);
        }
    }

private:
    std::string at(const std::string& name) const { const auto it = env_.find(name); return it == env_.end() ? "" : it->second; }
    std::string whole(const std::string& f) const { return fs::path(f).is_absolute() ? f : home_ + "/" + f; }

    // The flow's script after the prelude, as a file of this run's
    std::string script(const std::string& step, const std::string& file) {
        std::string text = prelude(at("SCRIPTS_DIR"));
        if (file.size() > 15 && file.compare(file.size() - 15, 15, "macro_place.tcl") == 0) {
            QFile own(":/flow/macros.tcl");
            if (own.open(QIODevice::ReadOnly)) text += "if { [info commands rtl_macro_placer] eq {} } {\n" + own.readAll().toStdString() + "}\n";
        }
        const std::string made = at("OBJECTS_DIR") + "/run_" + step + ".tcl";
        write(made, text + "source {" + file + "}\n");
        return made;
    }
    void openroad(const std::string& step, const std::string& name) {
        Words args{"-exit"};
        for (const auto& a : split(at("OPENROAD_ARGS"))) args.push_back(a);
        args.insert(args.end(), {"-no_splash", script(step, at("SCRIPTS_DIR") + "/" + name + ".tcl"), "-metrics", at("LOG_DIR") + "/" + step + ".json"});
        run(step, name, at("OPENROAD_EXE"), args);
    }
    void run(const std::string& step, const std::string& name, const std::string& program, const Words& args) {
        std::cout << at("SCRIPTS_DIR") << "/flow.sh " << step << " " << name << "\n" << std::flush;
        const auto from = std::chrono::steady_clock::now();
        std::ofstream log(at("LOG_DIR") + "/" + step + ".log", std::ios::binary);
        const auto hear = [&](const std::string& said) { log << said, std::cout << said << std::flush; };
        acutesim::orchestration::Subprocess p(program, args);
        p.setWorkingDirectory(home_);
        p.setEnvironment(env_);
        p.setTimeout(std::chrono::hours(24));  // who started this one watches it
        const auto r = p.runWithStreaming(hear, hear);
        const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - from).count();
        char took[64];
        std::snprintf(took, sizeof took, "Elapsed time: %d:%05.2f[h:]min:sec.\n", int(s / 60), s - 60 * int(s / 60));
        hear(took);
        if (r.exit_code != 0) throw std::runtime_error(step + " ended with " + std::to_string(r.exit_code));
    }
    // KLayout's technology: the platform's, with the LEFs and layer maps by their paths (util/generate_klayout_tech.py)
    void technology() {
        const std::string objects = at("OBJECTS_DIR");
        copyFile(whole(at("TECH_LEF")), objects + "/klayout_tech.lef");
        std::string lefs = "<lef-files>" + objects + "/klayout_tech.lef</lef-files>", maps;
        for (const auto& f : split(at("SC_LEF") + " " + at("ADDITIONAL_LEFS"))) lefs += "<lef-files>" + whole(f) + "</lef-files>";
        std::set<std::string> found;
        for (const auto& e : fs::directory_iterator(at("PLATFORM_DIR"))) if (const std::string name = e.path().filename().string(); name.size() > 3 && name.compare(name.size() - 3, 3, "map") == 0) found.insert(name);
        for (const auto& name : found) maps += "<map-file>" + at("PLATFORM_DIR") + "/" + name + "</map-file>";
        const auto instead = [](const std::string& text, const std::regex& of, const std::string& with) {  // (a path may have a $, which a replacement would read)
            std::string out;
            auto rest = text.cbegin();
            for (std::sregex_iterator m(text.begin(), text.end(), of), end; m != end; ++m) out.append(rest, (*m)[0].first), out += with, rest = (*m)[0].second;
            return out.append(rest, text.cend());
        };
        std::string t = instead(read(whole(at("KLAYOUT_TECH_FILE"))), std::regex("<lef-files>.*?</lef-files>"), lefs);
        if (!maps.empty()) t = instead(t, std::regex("<map-file>.*?</map-file>|<map-file\\s*/>"), maps);
        write(objects + "/klayout.lyt", t);
    }
    // The routed layout and the cells' own shapes as one GDS (util/def2stream.py, in KLayout)
    void merge(const std::string& step) {
        technology();
        Words files;
        for (const auto& f : split(at("GDS_FILES"))) files.push_back(whole(f));
        Words args{"-zz"};
        for (const auto& [name, v] : std::vector<std::pair<std::string, std::string>>{{"design_name", at("DESIGN_NAME")}, {"in_def", at("RESULTS_DIR") + "/6_final.def"}, {"in_files", joined(files)}, {"seal_file", at("SEAL_GDS").empty() ? "" : whole(at("SEAL_GDS"))},
                 {"out_file", at("GDS_MERGED_FILE")}, {"tech_file", at("OBJECTS_DIR") + "/klayout.lyt"}, {"layer_map", at("GDS_LAYER_MAP")}})
            args.insert(args.end(), {"-rd", name + "=" + v});
        args.insert(args.end(), {"-r", at("UTILS_DIR") + "/def2stream.py"});
        run(step, "merge", at("KLAYOUT_CMD"), args);
    }

    std::string home_;
    std::map<std::string, std::string> env_;
};

}  // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    const Words args(argv + 1, argv + argc);
    try {
        if (args.size() > 1 && args[0] == "--as") return as({args.begin() + 1, args.end()});
        std::map<std::string, std::string> given;
        Words targets;
        std::string home;
        for (size_t k = 0; k < args.size(); ++k) {
            const size_t eq = args[k].find('=');
            if (args[k] == "-C" && k + 1 < args.size()) home = slashes(args[++k]);
            else if (args[k] == "--version") return std::puts("openvlsi-flow, in place of GNU Make"), 0;
            else if (eq != std::string::npos && args[k].find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_") == eq) given[args[k].substr(0, eq)] = slashes(args[k].substr(eq + 1));
            else targets.push_back(slashes(args[k]));
        }
        if (home.empty() || targets.size() != 1 || !given.count("DESIGN_CONFIG")) {
            std::cerr << "usage: openvlsi-flow -C <OpenROAD-flow-scripts/flow> DESIGN_CONFIG=... WORK_HOME=... NAME=value... target\n";
            return 2;
        }
        given["FLOW_HOME"] = home;
        Settings settings(given);
        Flow(home, settings.all()).to(targets[0]);
        return 0;
    } catch (const std::exception& e) {
        std::cout << "ERROR: " << e.what() << "\n";
        return 2;
    }
}
