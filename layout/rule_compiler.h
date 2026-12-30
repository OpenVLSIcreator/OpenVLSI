#pragma once
// SVRF / ICV-subset rule-deck compiler targeting KLayout DRC Ruby scripts (Calibre / ICV layer).
// Real pipeline: lexer -> AST -> semantic validator (undefined layers, duplicate rules, negative limits)
// -> KLayout .drc code generator -> optional live `klayout -b -r` runner + XML RDB parser.
// Strictly PDK-neutral: zero hardcoded foundry layer names or numbers.
#include <map>
#include <string>
#include <vector>

namespace layout {

struct LayerDecl {
    std::string name;
    int gdsLayer = 0;
    int gdsDatatype = 0;
    bool derived = false;
    std::string exprRuby;
};

struct RuleCheck {
    std::string id;
    std::string message;
    std::string kind;  // "width" | "space" | "space2" | "enclosure" | "area" | "density" | "rectangle"
    std::string layerA;
    std::string layerB;
    double value = 0.0;
};

struct ConnectStmt {
    std::string upper;
    std::string lower;
    std::string via;
};

struct CompiledDeck {
    bool ok = false;
    std::map<std::string, double> variables;
    std::vector<LayerDecl> layers;
    std::vector<ConnectStmt> connects;
    std::vector<RuleCheck> rules;
    std::string klayoutRuby;
    std::vector<std::string> errors;
};

struct CompiledDrcResult {
    bool executed = false;
    int violationCount = 0;
    std::map<std::string, int> byRule;
    std::string reportPath;
    std::string log;
    std::string error;
};

CompiledDeck compileRuleDeck(const std::string& sourceText);
CompiledDrcResult runCompiledRuleDeck(const CompiledDeck& deck,
                                      const std::string& gdsPath,
                                      const std::string& workDir,
                                      int timeoutMs = 60000);

}  // namespace layout
