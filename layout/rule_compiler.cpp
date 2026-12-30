#include "layout/rule_compiler.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <regex>
#include <set>
#include <sstream>
#include <sys/wait.h>

namespace layout {
namespace {

namespace fs = std::filesystem;

std::string upper(std::string s) {
    for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

std::string trim(const std::string& s) {
    const size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return {};
    const size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

std::string sanitizeId(const std::string& s) {
    std::string out;
    for (char c : s) {
        if (std::isalnum(static_cast<unsigned char>(c)) || c == '_') out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        else out.push_back('_');
    }
    if (out.empty() || std::isdigit(static_cast<unsigned char>(out[0]))) out = "l_" + out;
    static const std::set<std::string> kReserved = {
        "begin", "end", "if", "else", "elsif", "unless", "while", "until", "for", "in", "do",
        "def", "class", "module", "return", "yield", "true", "false", "nil", "and", "or", "not",
        "source", "report", "input", "extent", "layout", "output"
    };
    if (kReserved.count(out)) out = "l_" + out;
    return out;
}

std::string escapeRuby(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        if (c == '\\' || c == '"' || c == '#') {
            out.push_back('\\');
            out.push_back(c);
        } else if (c == '\n') {
            out += "\\n";
        } else if (c == '\r') {
            out += "\\r";
        } else {
            out.push_back(c);
        }
    }
    return out;
}

bool parseIntStrict(const std::string& s, int& out) {
    if (s.empty()) return false;
    char* end = nullptr;
    const long v = std::strtol(s.c_str(), &end, 10);
    if (!end || *end != '\0' || end == s.c_str()) return false;
    out = static_cast<int>(v);
    return true;
}

std::string stripComments(const std::string& src) {
    std::string out;
    out.reserve(src.size());
    for (size_t i = 0; i < src.size(); ++i) {
        if (i + 1 < src.size() && src[i] == '/' && src[i + 1] == '/') {
            while (i < src.size() && src[i] != '\n') ++i;
            out.push_back('\n');
        } else if (i + 1 < src.size() && src[i] == '/' && src[i + 1] == '*') {
            i += 2;
            while (i + 1 < src.size() && !(src[i] == '*' && src[i + 1] == '/')) {
                if (src[i] == '\n') out.push_back('\n');
                ++i;
            }
            ++i;
        } else {
            out.push_back(src[i]);
        }
    }
    return out;
}

std::vector<std::string> tokenizeLine(const std::string& line) {
    std::vector<std::string> tok;
    std::istringstream ss(line);
    std::string t;
    while (ss >> t) tok.push_back(t);
    return tok;
}

bool evalValue(const std::string& s, const std::map<std::string, double>& vars, double& out) {
    auto it = vars.find(s);
    if (it != vars.end()) { out = it->second; return true; }
    char* end = nullptr;
    out = std::strtod(s.c_str(), &end);
    return end && *end == '\0' && end != s.c_str();
}

bool evalCond(const std::string& cond, const std::map<std::string, double>& vars, bool& ok) {
    ok = false;
    static const std::regex kCondRe(R"(^\s*\(?\s*([A-Za-z0-9_.+-]+)\s*(==|!=|<=|>=|<|>)\s*([A-Za-z0-9_.+-]+)\s*\)?\s*$)");
    std::smatch m;
    if (!std::regex_match(cond, m, kCondRe)) return false;
    double a = 0.0, b = 0.0;
    if (!evalValue(m[1].str(), vars, a) || !evalValue(m[3].str(), vars, b)) return false;
    ok = true;
    const std::string op = m[2].str();
    if (op == "==") return a == b;
    if (op == "!=") return a != b;
    if (op == "<=") return a <= b;
    if (op == ">=") return a >= b;
    if (op == "<") return a < b;
    return a > b;
}

std::string findKLayout() {
    if (const char* pathEnv = std::getenv("PATH")) {
        std::istringstream ss(pathEnv);
        std::string dir;
        while (std::getline(ss, dir, ':')) {
            if (dir.empty()) continue;
            fs::path cand = fs::path(dir) / "klayout";
            if (fs::exists(cand)) return cand.string();
        }
    }
    if (const char* home = std::getenv("HOME")) {
        fs::path cand = fs::path(home) / "eda" / "bin" / "klayout";
        if (fs::exists(cand)) return cand.string();
    }
    return {};
}

std::string shellQuote(const std::string& s) {
    std::string out = "'";
    for (char c : s) {
        if (c == '\'') out += "'\\''";
        else out.push_back(c);
    }
    out.push_back('\'');
    return out;
}

}  // namespace

CompiledDeck compileRuleDeck(const std::string& sourceText) {
    CompiledDeck deck;
    const std::string cleaned = stripComments(sourceText);
    std::istringstream lines(cleaned);
    std::string raw;
    int lineNo = 0;

    std::set<std::string> knownLayers;
    std::map<int, std::pair<int, int>> layerMap;  // SVRF internal layer number -> (gdsLayer, gdsDatatype)
    std::set<std::string> seenRules;
    struct IfState { bool parentActive; bool taken; bool active; };
    std::vector<IfState> ifStack;
    auto isActive = [&]() { return ifStack.empty() || ifStack.back().active; };

    bool inRule = false;
    RuleCheck curRule;

    while (std::getline(lines, raw)) {
        ++lineNo;
        std::string line = trim(raw);
        if (line.empty()) continue;

        // Handle IF / ELSE / ENDIF preprocessor directives
        const std::string up = upper(line);
        if (up.rfind("IF ", 0) == 0 || up.rfind("IF(", 0) == 0) {
            const bool parent = isActive();
            bool condOk = false;
            const bool cval = parent ? evalCond(trim(line.substr(2)), deck.variables, condOk) : false;
            if (parent && !condOk) deck.errors.push_back("line " + std::to_string(lineNo) + ": invalid IF condition: " + line);
            ifStack.push_back({parent, cval, parent && cval});
            continue;
        }
        if (up == "ELSE") {
            if (ifStack.empty()) { deck.errors.push_back("line " + std::to_string(lineNo) + ": unmatched ELSE"); continue; }
            auto& st = ifStack.back();
            st.active = st.parentActive && !st.taken;
            st.taken = true;
            continue;
        }
        if (up == "ENDIF") {
            if (ifStack.empty()) { deck.errors.push_back("line " + std::to_string(lineNo) + ": unmatched ENDIF"); continue; }
            ifStack.pop_back();
            continue;
        }
        if (!isActive()) continue;

        if (inRule) {
            if (line == "}") {
                if (curRule.kind.empty()) {
                    deck.errors.push_back("line " + std::to_string(lineNo) + ": empty RULE block " + curRule.id);
                } else {
                    if (!knownLayers.count(curRule.layerA))
                        deck.errors.push_back("line " + std::to_string(lineNo) + ": undefined layer " + curRule.layerA + " in rule " + curRule.id);
                    if (!curRule.layerB.empty() && !knownLayers.count(curRule.layerB))
                        deck.errors.push_back("line " + std::to_string(lineNo) + ": undefined layer " + curRule.layerB + " in rule " + curRule.id);
                    deck.rules.push_back(curRule);
                }
                inRule = false;
                continue;
            }
            if (line[0] == '@') {
                curRule.message = trim(line.substr(1));
                continue;
            }
            std::string body = line;
            if (!body.empty() && body.back() == ';') body.pop_back();
            const auto t = tokenizeLine(body);
            if (t.empty()) continue;
            const std::string kw = upper(t[0]);
            double val = 0.0;
            if (kw == "WIDTH" && t.size() >= 4 && t[2] == "<" && evalValue(t[3], deck.variables, val)) {
                if (val <= 0.0) deck.errors.push_back("line " + std::to_string(lineNo) + ": WIDTH must be > 0");
                curRule.kind = "width"; curRule.layerA = t[1]; curRule.value = val;
            } else if (kw == "SPACE" && t.size() == 4 && t[2] == "<" && evalValue(t[3], deck.variables, val)) {
                if (val <= 0.0) deck.errors.push_back("line " + std::to_string(lineNo) + ": SPACE must be > 0");
                curRule.kind = "space"; curRule.layerA = t[1]; curRule.value = val;
            } else if (kw == "SPACE" && t.size() >= 5 && t[3] == "<" && evalValue(t[4], deck.variables, val)) {
                if (val <= 0.0) deck.errors.push_back("line " + std::to_string(lineNo) + ": SPACE must be > 0");
                curRule.kind = "space2"; curRule.layerA = t[1]; curRule.layerB = t[2]; curRule.value = val;
            } else if ((kw == "ENCLOSURE" || kw == "ENC") && t.size() >= 5 && t[3] == "<" && evalValue(t[4], deck.variables, val)) {
                if (val <= 0.0) deck.errors.push_back("line " + std::to_string(lineNo) + ": ENCLOSURE must be > 0");
                curRule.kind = "enclosure"; curRule.layerA = t[1]; curRule.layerB = t[2]; curRule.value = val;
            } else if (kw == "AREA" && t.size() >= 4 && t[2] == "<" && evalValue(t[3], deck.variables, val)) {
                if (val <= 0.0) deck.errors.push_back("line " + std::to_string(lineNo) + ": AREA must be > 0");
                curRule.kind = "area"; curRule.layerA = t[1]; curRule.value = val;
            } else if (kw == "DENSITY" && t.size() >= 4 && t[2] == "<" && evalValue(t[3], deck.variables, val)) {
                curRule.kind = "density"; curRule.layerA = t[1]; curRule.value = val;
            } else if (kw == "RECTANGLE" && t.size() >= 2) {
                curRule.kind = "rectangle"; curRule.layerA = t[1];
            } else {
                deck.errors.push_back("line " + std::to_string(lineNo) + ": unsupported rule statement: " + line);
            }
            continue;
        }

        const auto tok = tokenizeLine(line);
        if (tok.empty()) continue;
        const std::string kw = upper(tok[0]);

        if (kw == "VARIABLE" && tok.size() >= 3) {
            double v = 0.0;
            if (!evalValue(tok[2], deck.variables, v)) {
                deck.errors.push_back("line " + std::to_string(lineNo) + ": invalid VARIABLE value " + tok[2]);
                continue;
            }
            deck.variables[tok[1]] = v;
        } else if (kw == "LAYER" && tok.size() >= 6 && upper(tok[1]) == "MAP" && upper(tok[3]) == "DATATYPE") {
            int gl = 0, dt = 0;
            if (!parseIntStrict(tok[2], gl) || !parseIntStrict(tok[4], dt)) {
                deck.errors.push_back("line " + std::to_string(lineNo) + ": invalid LAYER MAP numbers");
                continue;
            }
            int mapNum = 0;
            if (parseIntStrict(tok[5], mapNum)) {
                // Standard SVRF: LAYER MAP <gdsLayer> DATATYPE <gdsDt> <internalNum>
                layerMap[mapNum] = {gl, dt};
            } else {
                // Direct named alias: LAYER MAP <gdsLayer> DATATYPE <gdsDt> <name>
                const std::string name = tok[5];
                deck.layers.push_back({name, gl, dt, false, {}});
                knownLayers.insert(name);
            }
        } else if (kw == "LAYER" && tok.size() >= 3) {
            const std::string name = tok[1];
            int gl = 0, dt = 0;
            const size_t slash = tok[2].find('/');
            if (slash == std::string::npos) {
                int specNum = 0;
                if (!parseIntStrict(tok[2], specNum)) {
                    deck.errors.push_back("line " + std::to_string(lineNo) + ": invalid LAYER number " + tok[2]);
                    continue;
                }
                auto mit = layerMap.find(specNum);
                if (mit != layerMap.end()) {
                    gl = mit->second.first;
                    dt = mit->second.second;
                } else {
                    gl = specNum;
                    dt = 0;
                }
            } else {
                if (!parseIntStrict(tok[2].substr(0, slash), gl) || !parseIntStrict(tok[2].substr(slash + 1), dt)) {
                    deck.errors.push_back("line " + std::to_string(lineNo) + ": invalid LAYER gds/datatype " + tok[2]);
                    continue;
                }
            }
            deck.layers.push_back({name, gl, dt, false, {}});
            knownLayers.insert(name);
        } else if (kw == "CONNECT" && tok.size() >= 5 && upper(tok[3]) == "BY") {
            if (!knownLayers.count(tok[1]) || !knownLayers.count(tok[2]) || !knownLayers.count(tok[4])) {
                deck.errors.push_back("line " + std::to_string(lineNo) + ": undefined layer in CONNECT statement");
                continue;
            }
            deck.connects.push_back({tok[1], tok[2], tok[4]});
        } else if (kw == "RULE" && tok.size() >= 2) {
            std::string rid = tok[1];
            if (!rid.empty() && rid.back() == '{') rid.pop_back();
            if (seenRules.count(rid)) {
                deck.errors.push_back("line " + std::to_string(lineNo) + ": duplicate RULE id " + rid);
            }
            seenRules.insert(rid);
            curRule = RuleCheck{};
            curRule.id = rid;
            inRule = true;
        } else if (tok.size() >= 4 && tok[1] == "=") {
            const std::string dst = tok[0];
            std::string ruby;
            const std::string op1 = upper(tok[2]);
            if ((op1 == "SIZE" || op1 == "GROW" || op1 == "SHRINK") && tok.size() >= 6 && upper(tok[4]) == "BY") {
                double val = 0.0;
                if (!knownLayers.count(tok[3]) || !evalValue(tok[5], deck.variables, val)) {
                    deck.errors.push_back("line " + std::to_string(lineNo) + ": invalid SIZE/GROW/SHRINK expression");
                    continue;
                }
                const double signedVal = (op1 == "SHRINK") ? -val : val;
                std::ostringstream oss;
                oss << sanitizeId(tok[3]) << ".sized(" << signedVal << ".um)";
                ruby = oss.str();
            } else if (tok.size() >= 5) {
                const std::string a = tok[2], bop = upper(tok[3]), b = tok[4];
                if (!knownLayers.count(a) || !knownLayers.count(b)) {
                    deck.errors.push_back("line " + std::to_string(lineNo) + ": undefined operand layer in " + line);
                    continue;
                }
                const std::string ra = sanitizeId(a), rb = sanitizeId(b);
                if (bop == "AND") ruby = "(" + ra + " & " + rb + ")";
                else if (bop == "OR") ruby = "(" + ra + " | " + rb + ")";
                else if (bop == "NOT") ruby = "(" + ra + " - " + rb + ")";
                else if (bop == "XOR") ruby = "(" + ra + " ^ " + rb + ")";
                else if (bop == "INTERACT") ruby = ra + ".interacting(" + rb + ")";
                else if (bop == "INSIDE") ruby = ra + ".inside(" + rb + ")";
                else if (bop == "OUTSIDE") ruby = ra + ".outside(" + rb + ")";
                else {
                    deck.errors.push_back("line " + std::to_string(lineNo) + ": unsupported derived operator " + bop);
                    continue;
                }
            } else {
                deck.errors.push_back("line " + std::to_string(lineNo) + ": invalid derived layer statement: " + line);
                continue;
            }
            deck.layers.push_back({dst, 0, 0, true, ruby});
            knownLayers.insert(dst);
        } else {
            deck.errors.push_back("line " + std::to_string(lineNo) + ": unrecognized statement: " + line);
        }
    }

    if (inRule) deck.errors.push_back("unterminated RULE block " + curRule.id);
    if (!ifStack.empty()) deck.errors.push_back("unterminated IF block");
    if (!deck.errors.empty()) return deck;

    // Emit KLayout DRC Ruby script
    std::ostringstream rb;
    rb << "# Generated by OpenVLSI SVRF/ICV-subset rule-deck compiler\n"
       << "source($in_gds)\n"
       << "report(\"OpenVLSI Compiled DRC\", $report_file)\n\n";
    for (const auto& l : deck.layers) {
        if (!l.derived) {
            rb << sanitizeId(l.name) << " = input(" << l.gdsLayer << ", " << l.gdsDatatype << ")\n";
        } else {
            rb << sanitizeId(l.name) << " = " << l.exprRuby << "\n";
        }
    }
    if (!deck.connects.empty()) {
        rb << "\n# Connectivity declarations\n";
        for (const auto& c : deck.connects) {
            rb << "# CONNECT " << c.upper << " " << c.lower << " BY " << c.via << "\n";
        }
    }
    rb << "\n";
    for (const auto& r : deck.rules) {
        const std::string msg = r.message.empty() ? r.id : r.message;
        const std::string tag = "\"" + escapeRuby(r.id) + "\", \"" + escapeRuby(msg) + "\"";
        const std::string la = sanitizeId(r.layerA);
        if (r.kind == "width") {
            rb << la << ".width(" << r.value << ".um).output(" << tag << ")\n";
        } else if (r.kind == "space") {
            rb << la << ".space(" << r.value << ".um).output(" << tag << ")\n";
        } else if (r.kind == "space2") {
            const std::string lb = sanitizeId(r.layerB);
            rb << la << ".separation(" << lb << ", " << r.value << ".um).output(" << tag << ")\n";
            rb << "(" << la << " & " << lb << ").output(" << tag << ")\n";
        } else if (r.kind == "enclosure") {
            const std::string lb = sanitizeId(r.layerB);
            rb << lb << ".enclosing(" << la << ", " << r.value << ".um).output(" << tag << ")\n";
            rb << "(" << la << " - " << lb << ").output(" << tag << ")\n";
        } else if (r.kind == "area") {
            rb << la << ".with_area(nil, " << r.value << ".um2).output(" << tag << ")\n";
        } else if (r.kind == "density") {
            rb << "if source.extent.area > 0 && (" << la << ".area.to_f / source.extent.area.to_f) < " << r.value
               << "\n  source.extent.output(" << tag << ")\nend\n";
        } else if (r.kind == "rectangle") {
            rb << la << ".non_rectangles.output(" << tag << ")\n";
        }
    }
    deck.klayoutRuby = rb.str();
    deck.ok = true;
    return deck;
}

CompiledDrcResult runCompiledRuleDeck(const CompiledDeck& deck,
                                      const std::string& gdsPath,
                                      const std::string& workDir,
                                      int /*timeoutMs*/) {
    CompiledDrcResult res;
    if (!deck.ok || deck.klayoutRuby.empty()) {
        res.error = "rule deck did not compile cleanly";
        return res;
    }
    if (!fs::exists(gdsPath)) {
        res.error = "missing GDS file: " + gdsPath;
        return res;
    }
    const std::string kl = findKLayout();
    if (kl.empty()) {
        res.error = "klayout executable not found";
        return res;
    }
    const fs::path wdir = workDir.empty() ? (fs::temp_directory_path() / "openvlsi_drc_comp") : fs::path(workDir);
    std::error_code ec;
    fs::create_directories(wdir, ec);
    const fs::path drcScript = wdir / "compiled.drc";
    const fs::path rdbPath = wdir / "report.lyrdb";
    res.reportPath = rdbPath.string();
    {
        std::ofstream out(drcScript);
        out << deck.klayoutRuby;
    }
    const std::string cmd = shellQuote(kl) + " -b -r " + shellQuote(drcScript.string()) +
                            " -rd in_gds=" + shellQuote(gdsPath) +
                            " -rd report_file=" + shellQuote(rdbPath.string()) + " 2>&1";
    FILE* pipe = popen(cmd.c_str(), "r");
    if (!pipe) {
        res.error = "failed to launch klayout";
        return res;
    }
    char buf[512];
    while (std::fgets(buf, sizeof(buf), pipe)) res.log += buf;
    const int status = pclose(pipe);
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0 || !fs::exists(rdbPath)) {
        res.error = "klayout execution failed";
        return res;
    }
    res.executed = true;
    // Parse KLayout XML RDB <item><category>...</category></item> entries
    std::ifstream rdb(rdbPath);
    std::string xml((std::istreambuf_iterator<char>(rdb)), std::istreambuf_iterator<char>());
    static const std::regex kCatRe(R"(<category>'?([^'<]+)'?</category>)");
    auto it = std::sregex_iterator(xml.begin(), xml.end(), kCatRe);
    auto end = std::sregex_iterator();
    for (; it != end; ++it) {
        ++res.violationCount;
        ++res.byRule[(*it)[1].str()];
    }
    return res;
}

}  // namespace layout
