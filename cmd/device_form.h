#pragma once
// A device's form: how its parameters are asked for (docs/kits.md, "The form"). It is data, the cell property "form" (JSON), written at install from
// the process's kit; any cell may have one through cell_prop_set. What is stored on an instance stays the parameters the netlister uses.
//   {"title": "...", "fields": [{"name", "title", "kind": number|count|choice|text, "unit", "min", "max", "step", "choices", "about"}],
//    "split": {"total": "w", "count": "ng", "name": "wf", "title", "unit", "min", "max", "step", "about"},   the width of one finger: not stored
//    "times": "m",                  identical devices side by side: the total effective width is total times this
//    "area": {"of": ["w", "l"], "max": "5625p"}}
#include "layout/tech.h"
#include "oadb/oadb.h"

#include <QJsonArray>
#include <QJsonObject>

#include <map>
#include <string>

namespace cmd {

using Params = std::map<std::string, std::string>;

// The form of a device of a kit's: of one it draws, or one it only says the limits of. params: the cell's, with their defaults
QJsonObject kitForm(const layout::Tech& t, const std::string& cell, const QJsonObject& params);
QString formProblem(const QJsonValue& form);  // "" when it is a form
QJsonObject cellForm(oadb::Workspace& ws, const std::string& lib, const std::string& cell);  // with `reads`, the names its netlist's line takes; {} when it has none; throws for one that is broken
Params cellParams(oadb::Workspace& ws, const std::string& lib, const std::string& cell);      // the cell's defaults

// What setting `changes` ("" back to the default) on an instance that has `own` stores: the width of a finger turned into the total. Throws with the
// reason when a plain number is outside the form's limits or off its step. A value that is an expression of design variables passes unchecked.
Params formChanges(const QJsonObject& form, const Params& defaults, const Params& own, Params changes, const std::string& who);
bool isExpression(const std::string& value);  // not a plain number, and something a simulator can work out

// The form filled in with an instance's values: the fields in order, each {name, title, unit, kind, value, default, standard, min, max, step,
// choices, about, expression, fixed}; the width of a finger after its count; the total effective width last
QJsonArray formValues(const QJsonObject& form, const Params& defaults, const Params& own);

}  // namespace cmd
