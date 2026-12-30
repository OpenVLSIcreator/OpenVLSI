#include "flow/memory.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <map>
#include <regex>
#include <set>
#include <sstream>

namespace fs = std::filesystem;

namespace flow {

namespace {

std::string slurp(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

std::string standing(const std::string& pattern, const std::string& star) {
    const size_t at = pattern.find('*');
    return at == std::string::npos ? pattern : pattern.substr(0, at) + star + pattern.substr(at + 1);
}

// The macros of a LEF that are blocks: their sizes, signals and supplies
std::vector<Memory> blocksOf(const fs::path& lef) {
    std::vector<Memory> out;
    Memory m;
    std::map<std::string, size_t> ports;
    std::string pin, direction, use;
    bool inside = false, block = false, shaped = false;
    int sides = 0, ends = 0;  // signals reached from the left or right, from above or below
    double widths = 0;        // of the pins' shapes, added up
    std::ifstream in(lef);
    for (std::string line; std::getline(in, line);) {
        std::istringstream words(line);
        std::string a, b, c, d;
        words >> a >> b >> c >> d;
        if (a == "MACRO") {
            m = Memory(), m.cell = b, inside = true, block = false, ports.clear(), pin.clear(), sides = ends = 0, widths = 0;
        } else if (!inside) {
            continue;
        } else if (a == "CLASS") {
            block = b == "BLOCK";
        } else if (a == "SIZE" && c == "BY") {
            m.width = std::stod(b), m.height = std::stod(d);
        } else if (a == "PIN") {
            pin = b, direction = "input", use.clear(), shaped = false;
        } else if (a == "DIRECTION" && !pin.empty()) {
            direction = b == "OUTPUT" ? "output" : b == "INOUT" ? "inout" : "input";
        } else if (a == "USE" && !pin.empty()) {
            use = b;
        } else if (a == "RECT" && !pin.empty() && !shaped && use != "POWER" && use != "GROUND") {
            shaped = true;
            std::istringstream all(line);
            double x0 = 0, y0 = 0, x1 = 0, y1 = 0;
            if (all >> a >> x0 >> y0 >> x1 >> y1) {
                const bool side = std::min(x0, m.width - x1) < std::min(y0, m.height - y1);
                (side ? sides : ends) += 1, widths += side ? y1 - y0 : x1 - x0;
            }
        } else if (a == "END" && !pin.empty() && b == pin) {
            if (use == "POWER" || use == "GROUND") {
                m.supplies.push_back({pin, use == "POWER"});
            } else {
                static const std::regex bit(R"(^(.*)[\[<](\d+)[\]>]$)");
                std::smatch s;
                const bool bus = std::regex_match(pin, s, bit);
                const std::string name = bus ? s[1].str() : pin;
                const auto [at, added] = ports.emplace(name, m.ports.size());
                if (added) m.ports.push_back({name, 1, bus, direction});
                if (bus) m.ports[at->second].width = std::max(m.ports[at->second].width, std::stoi(s[2].str()) + 1);
            }
            pin.clear();
        } else if (a == "END" && pin.empty() && b == m.cell) {
            // Half of an edge's pins pass any one place, on two layers, a pin's width of metal and as much of space each
            // ponytail: an estimate for a core that has to fit before anything is placed; a floorplan by hand stands
            const double each = sides + ends > 0 ? 0.5 * widths / (sides + ends) : 0;
            m.besideX = std::max(10.0, sides * each), m.besideY = std::max(10.0, ends * each);
            if (block) out.push_back(m);
            inside = false;
        }
    }
    return out;
}

int numberAfter(const std::string& text, const std::string& word) {
    std::smatch s;
    return std::regex_search(text, s, std::regex(word + R"(\s*:\s*(\d+))")) ? std::stoi(s[1].str()) : 0;
}

}  // namespace

std::vector<Memory> memories(const Platform& p, const std::string& flowDir) {
    std::vector<Memory> out;
    for (const CellSet& set : p.cells) {
        if (!set.blackBox) continue;
        // What each * stands for, from the netlists' names, as pdk_install_cells reads them
        std::vector<std::string> stars{""};
        if (const size_t star = set.cdl.find('*'); star != std::string::npos) {
            stars.clear();
            const std::string pattern = fs::path(set.cdl).filename().string(), before = pattern.substr(0, pattern.find('*')), after = pattern.substr(pattern.find('*') + 1);
            std::error_code none;
            for (const auto& e : fs::directory_iterator(platformFile(p, flowDir, fs::path(set.cdl).parent_path().string()), none))
                if (const std::string f = e.path().filename().string(); f.size() >= before.size() + after.size() && f.rfind(before, 0) == 0 && f.compare(f.size() - after.size(), after.size(), after) == 0)
                    stars.push_back(f.substr(before.size(), f.size() - before.size() - after.size()));
            std::sort(stars.begin(), stars.end());
        }
        const auto here = [&](const std::string& f) {
            const std::string at = f.empty() ? f : platformFile(p, flowDir, f);
            return fs::is_regular_file(at) ? at : std::string();
        };
        const auto first = [&](const std::vector<std::string>& of, const std::string& star) { return of.empty() ? std::string() : here(standing(of.front(), star)); };
        for (const std::string& star : stars)
            for (const auto& lefName : set.lefs) {
                const std::string lef = here(standing(lefName, star));
                if (lef.empty()) continue;
                for (Memory m : blocksOf(lef)) {
                    m.lef = lef, m.gds = first(set.gds, star), m.cdl = here(standing(set.cdl, star)), m.liberty = first(set.liberty, star);
                    for (const auto& v : set.verilog) {
                        if (const std::string at = here(standing(v, star)); !at.empty()) m.models.push_back(at);
                        else m.standIn = set.standIn;
                    }
                    if (!m.liberty.empty()) {  // its head says what it holds
                        std::ifstream in(m.liberty);
                        std::string head(16384, '\0');
                        in.read(head.data(), (std::streamsize)head.size());
                        const int address = numberAfter(head, "address_width");
                        m.bits = numberAfter(head, "word_width"), m.words = address > 0 && address < 31 ? 1 << address : 0;
                    }
                    out.push_back(std::move(m));
                }
            }
    }
    std::sort(out.begin(), out.end(), [](const Memory& a, const Memory& b) { return a.cell < b.cell; });
    return out;
}

Named memoriesIn(const std::vector<Memory>& all, const std::vector<std::string>& verilog) {
    std::set<std::string> words, own;
    for (const auto& f : verilog) {  // by hand: a routed netlist is megabytes
        const std::string text = slurp(f);
        std::string before;
        for (size_t k = 0; k < text.size();) {
            const char c = text[k];
            if (c == '/' && k + 1 < text.size() && (text[k + 1] == '/' || text[k + 1] == '*')) {
                const size_t end = text[k + 1] == '/' ? text.find('\n', k) : text.find("*/", k + 2);
                k = end == std::string::npos ? text.size() : end + (text[k + 1] == '/' ? 1 : 2);
            } else if (c == '"') {
                for (++k; k < text.size() && text[k] != '"'; ++k) k += text[k] == '\\';
                ++k;
            } else if (std::isalpha((unsigned char)c) || c == '_') {
                size_t end = k;
                while (end < text.size() && (std::isalnum((unsigned char)text[end]) || text[end] == '_' || text[end] == '$')) ++end;
                const std::string now = text.substr(k, end - k);
                words.insert(now);
                if (before == "module") own.insert(now);
                before = now, k = end;
            } else {
                ++k;
            }
        }
    }
    Named out;
    out.own.assign(own.begin(), own.end());
    for (const Memory& m : all) if (words.count(m.cell)) out.memories.push_back(m);
    return out;
}

std::string memoryPorts(const Memory& m) {
    std::ostringstream o;
    o << "(* blackbox *)\nmodule " << m.cell << " (";
    for (size_t k = 0; k < m.ports.size(); ++k) {
        const auto& p = m.ports[k];
        o << (k ? "," : "") << "\n  " << p.direction << " ";
        if (p.bus) o << "[" << p.width - 1 << ":0] ";
        o << p.name;
    }
    o << ");\nendmodule\n";
    return o.str();
}

std::string memoryInstance(const Memory& m) {
    const auto small = [](std::string s) {
        for (char& c : s) c = (char)std::tolower((unsigned char)c);
        return s;
    };
    std::ostringstream wires, o;
    for (size_t k = 0; k < m.ports.size(); ++k) {
        const auto& p = m.ports[k];
        wires << "  wire " << (p.bus ? "[" + std::to_string(p.width - 1) + ":0] " : "") << small(p.name) << ";\n";
        o << (k ? "," : "") << "\n    ." << p.name << "(" << small(p.name) << ")";
    }
    return wires.str() + "  " + m.cell + " memory (" + o.str() + ");\n";
}

std::vector<std::string> memoryModels(const std::string& platform, const std::string& flowDir, const std::vector<std::string>& verilog, const std::string& dir) {
    std::vector<std::string> out;
    for (const Platform* p : platforms()) {
        if (!platform.empty() && p->name != platform) continue;
        const Named named = memoriesIn(memories(*p, flowDir), verilog);
        std::set<std::string> have(named.own.begin(), named.own.end()), written;
        const auto put = [&](const std::string& name, const std::string& text) {
            static const std::regex module(R"((?:^|\n)\s*module\s+([A-Za-z_][A-Za-z0-9_$]*))");
            if (text.empty() || !written.insert(name).second) return;
            for (std::sregex_iterator m(text.begin(), text.end(), module), end; m != end; ++m)
                if (!have.insert((*m)[1].str()).second) return;  // the design's own of it stands
            const fs::path at = fs::path(dir) / name;
            std::ofstream(at, std::ios::binary) << acutesim::compute::orchestration::functionalCellModels(text);  // its delayed pins driven
            out.push_back(at.string());
        };
        for (const Memory& m : named.memories) {
            for (const auto& f : m.models) put(fs::path(f).filename().string(), slurp(f));
            put("memory_model.v", m.standIn);
        }
        if (!out.empty()) break;
    }
    return out;
}

}  // namespace flow
