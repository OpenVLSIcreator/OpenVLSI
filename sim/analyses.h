#pragma once
// Every analysis ADE takes, in one table: its title, what it is for, and its fields, in the order of its SPICE card. ADE's reading of an analysis
// (analysisCard), its form in ADE Explorer and the command analysis_forms all go by this table, so they cannot differ.
#include <QJsonArray>
#include <QJsonObject>

#include <string>
#include <vector>

namespace sim {

// kind: positive (a number above 0), nonneg (0 or more), number, count (a whole number, 1 or more), whole (0 or more), positives and counts (a list
// of them, spaces between), voltage (v(net) or v(net,net)), output (a voltage, or i(vsource)), node (a net; 0 is ground), source (a V or I source),
// vsource, choice, flag (0 or 1). A number may carry a suffix (1k, 10u, 3meg), or be an expression of the variables in braces.
struct AnalysisField {
    const char *name, *title, *unit, *kind;
    bool required;
    const char* standard;  // what a new form holds; "": the design says (a net, a source), or nothing
    const char* help;
    std::vector<const char*> choices = {};
};

struct AnalysisForm {
    const char *type, *title, *about;
    std::vector<AnalysisField> fields;
    const char* note = "";  // what a person should know before choosing it
};

const std::vector<AnalysisForm>& analysisForms();
QJsonArray analysisFormsJson();

// {type, field: value, ...} as its SPICE card(s); std::invalid_argument, "setup: where: what is wrong", otherwise
std::string analysisCard(const QJsonObject& analysis, const std::string& where);

// The typed form of a test's analyses: "op; tran step=1n stop=100n". A word without "=" goes on with the value before it (hb tones=1meg 2meg).
QString analysesText(const QJsonArray& analyses);
QJsonArray parseAnalyses(const QString& text, QString& error);

}  // namespace sim
