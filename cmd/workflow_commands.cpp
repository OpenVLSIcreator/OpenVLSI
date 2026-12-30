#include "cmd/workflow_commands.h"

#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>

#include <filesystem>
#include <set>

namespace cmd {

namespace {

QJsonValue substituteVars(const QJsonValue& v, const QJsonObject& vars) {
    if (v.isString()) {
        QString s = v.toString();
        static const QRegularExpression re(R"(\$\{([A-Za-z0-9_]+)\})");
        auto it = re.globalMatch(s);
        while (it.hasNext()) {
            const auto m = it.next();
            const QString key = m.captured(1);
            if (vars.contains(key)) {
                const QJsonValue rep = vars.value(key);
                const QString repStr = rep.isString() ? rep.toString()
                                     : QString::fromUtf8(QJsonDocument::fromVariant(rep.toVariant()).toJson(QJsonDocument::Compact));
                s.replace(m.captured(0), repStr);
            }
        }
        return QJsonValue(s);
    }
    if (v.isArray()) {
        QJsonArray out;
        for (const auto& item : v.toArray()) out.append(substituteVars(item, vars));
        return out;
    }
    if (v.isObject()) {
        QJsonObject out;
        const QJsonObject obj = v.toObject();
        for (auto it = obj.begin(); it != obj.end(); ++it)
            out.insert(it.key(), substituteVars(it.value(), vars));
        return out;
    }
    return v;
}

QJsonObject validateWorkflowSpec(const Registry& r, const QJsonObject& wf) {
    QJsonArray errors;
    const QString name = wf.value("name").toString().trimmed();
    if (name.isEmpty()) errors.append("workflow.name is required");
    const QString policy = wf.value("policy").toString("hybrid").toLower();
    if (policy != "manual_only" && policy != "hybrid" && policy != "auto")
        errors.append("workflow.policy must be 'manual_only', 'hybrid', or 'auto'");

    const QJsonArray steps = wf.value("steps").toArray();
    if (steps.isEmpty()) errors.append("workflow.steps must be a non-empty array");

    std::set<QString> seenIds;
    for (int i = 0; i < steps.size(); ++i) {
        const QJsonObject st = steps[i].toObject();
        const QString id = st.value("id").toString().trimmed();
        const QString cmdName = st.value("command").toString().trimmed();
        const QString kind = st.value("kind").toString("verify").toLower();
        if (id.isEmpty()) errors.append(QString("steps[%1].id is required").arg(i));
        else if (!seenIds.insert(id).second) errors.append(QString("duplicate step id '%1'").arg(id));
        if (cmdName.isEmpty()) errors.append(QString("steps[%1].command is required").arg(i));
        else if (!r.find(cmdName)) errors.append(QString("steps[%1].command '%2' is not a registered command").arg(i).arg(cmdName));
        if (kind != "manual" && kind != "verify" && kind != "auto")
            errors.append(QString("steps[%1].kind '%2' must be 'manual', 'verify', or 'auto'").arg(i).arg(kind));
        for (const auto& dep : st.value("depends_on").toArray()) {
            const QString d = dep.toString();
            if (!seenIds.count(d))
                errors.append(QString("steps[%1] ('%2') depends_on '%3' which has not appeared earlier").arg(i).arg(id, d));
        }
    }
    return QJsonObject{
        {"valid", errors.isEmpty()},
        {"name", name},
        {"policy", policy},
        {"stepCount", steps.size()},
        {"errors", errors}
    };
}

QJsonArray builtInTemplates() {
    auto mkStep = [](const char* id, const char* kind, const char* command, const QJsonObject& args) {
        return QJsonObject{{"id", id}, {"kind", kind}, {"command", command}, {"arguments", args}};
    };
    return QJsonArray{
        QJsonObject{
            {"name", "full_custom_analog_ams"},
            {"description", "Manual full-custom transistor/analog circuit capture, ERC, SPICE netlist, manual layout, DRC, LVS, and RCX/PEX extraction."},
            {"policy", "manual_only"},
            {"vars", QJsonObject{{"library", "custom_ams"}, {"cell", "inv_x1"}, {"gds", "inv_x1.gds"}}},
            {"steps", QJsonArray{
                mkStep("erc",   "verify", "schematic_check",   {{"library", "${library}"}, {"cell", "${cell}"}, {"view", "schematic"}}),
                mkStep("net",   "verify", "netlist",           {{"library", "${library}"}, {"cell", "${cell}"}, {"view", "schematic"}}),
                mkStep("conn",  "verify", "layout_connectivity",{{"library", "${library}"}, {"cell", "${cell}"}, {"view", "layout"}}),
                mkStep("drc",   "verify", "verify_drc",        {{"library", "${library}"}, {"cell", "${cell}"}, {"view", "layout"}}),
                mkStep("lvs",   "verify", "verify_lvs",        {{"library", "${library}"}, {"cell", "${cell}"}, {"view", "layout"}}),
                mkStep("gds",   "verify", "layout_export_gds", {{"library", "${library}"}, {"cell", "${cell}"}, {"view", "layout"}, {"file", "${gds}"}})
            }}
        },
        QJsonObject{
            {"name", "manual_soc_verify_only"},
            {"description", "100% manual SoC floorplan & hand routing with OpenROAD/auto-PnR locked OFF; executes verification & GDSII signoff only."},
            {"policy", "manual_only"},
            {"vars", QJsonObject{{"library", "manual_soc"}, {"cell", "soc_top"}, {"gds", "soc_top.gds"}}},
            {"steps", QJsonArray{
                mkStep("drc",  "verify", "verify_drc",        {{"library", "${library}"}, {"cell", "${cell}"}, {"view", "layout"}}),
                mkStep("gds",  "verify", "layout_export_gds", {{"library", "${library}"}, {"cell", "${cell}"}, {"view", "layout"}, {"file", "${gds}"}})
            }}
        },
        QJsonObject{
            {"name", "hybrid_mixed_signal_soc"},
            {"description", "Hybrid workflow combining hand-crafted custom blocks with selective automation and unified signoff verification."},
            {"policy", "hybrid"},
            {"vars", QJsonObject{{"library", "hybrid_soc"}, {"cell", "chip_top"}, {"gds", "chip_top.gds"}}},
            {"steps", QJsonArray{
                mkStep("erc",  "verify", "schematic_check",   {{"library", "${library}"}, {"cell", "${cell}"}, {"view", "schematic"}}),
                mkStep("drc",  "verify", "verify_drc",        {{"library", "${library}"}, {"cell", "${cell}"}, {"view", "layout"}}),
                mkStep("lvs",  "verify", "verify_lvs",        {{"library", "${library}"}, {"cell", "${cell}"}, {"view", "layout"}}),
                mkStep("gds",  "verify", "layout_export_gds", {{"library", "${library}"}, {"cell", "${cell}"}, {"view", "layout"}, {"file", "${gds}"}})
            }}
        }
    };
}

}  // namespace

void addWorkflowCommands(Registry& r) {
    r.add({"workflow_templates",
           "Returns extensible, modular chip-design workflow blueprints (full_custom_analog_ams, manual_soc_verify_only, hybrid_mixed_signal_soc) that can be customized and executed via workflow_run.",
           object({}),
           [](Context&, const QJsonObject&) { return QJsonValue(builtInTemplates()); },
           true});

    r.add({"workflow_validate",
           "Validates a custom modular workflow JSON specification (checking step IDs, dependencies, registered commands, and manual_only/hybrid/auto policy).",
           object({{"workflow", param("object", "Workflow spec {name, policy, vars, steps:[{id, kind, command, arguments, depends_on, on_error}]}")}}),
           [&r](Context&, const QJsonObject& a) {
               return QJsonValue(validateWorkflowSpec(r, a.value("workflow").toObject()));
           },
           true});

    r.add({"workflow_run",
           "Executes a custom modular JSON workflow step-by-step against the active workspace with ${var} substitution, manual_only automation guards (skipping kind=='auto' steps when policy=='manual_only'), and optional JSON report export.",
           object({{"workflow", param("object", "Workflow spec {name, policy, vars, steps:[...]}")}},
                  {{"vars", param("object", "Optional variable overrides merged into workflow.vars.")},
                   {"reportFile", param("string", "Optional file path to write the structured JSON workflow execution report.")}}),
           [&r](Context& c, const QJsonObject& a) {
               const QJsonObject wf = a.value("workflow").toObject();
               const QJsonObject val = validateWorkflowSpec(r, wf);
               if (!val.value("valid").toBool()) {
                   throw std::invalid_argument("invalid workflow: " +
                       QString::fromUtf8(QJsonDocument(val.value("errors").toArray()).toJson(QJsonDocument::Compact)).toStdString());
               }
               const QString policy = wf.value("policy").toString("hybrid").toLower();
               QJsonObject vars = wf.value("vars").toObject();
               const QJsonObject overrides = a.value("vars").toObject();
               for (auto it = overrides.begin(); it != overrides.end(); ++it) vars.insert(it.key(), it.value());

               QJsonArray stepResults;
               int passed = 0, failed = 0, skipped = 0;
               bool aborted = false;

               for (const auto& sv : wf.value("steps").toArray()) {
                   const QJsonObject st = sv.toObject();
                   const QString id = st.value("id").toString();
                   const QString kind = st.value("kind").toString("verify").toLower();
                   const QString cmdName = st.value("command").toString();
                   const QString onErr = st.value("on_error").toString("stop").toLower();

                   if (aborted) {
                       ++skipped;
                       stepResults.append(QJsonObject{{"id", id}, {"command", cmdName}, {"status", "skipped_after_abort"}});
                       continue;
                   }
                   if (policy == "manual_only" && kind == "auto") {
                       ++skipped;
                       stepResults.append(QJsonObject{{"id", id}, {"command", cmdName}, {"kind", kind},
                                                      {"status", "skipped_manual_only"},
                                                      {"note", "Automation step guarded OFF by manual_only policy"}});
                       continue;
                   }
                   const QJsonObject args = substituteVars(st.value("arguments").toObject(), vars).toObject();
                   QElapsedTimer et;
                   et.start();
                   const Result res = r.call(c, cmdName, args);
                   const double ms = double(et.elapsed());
                   if (res.ok) {
                       ++passed;
                       stepResults.append(QJsonObject{{"id", id}, {"command", cmdName}, {"kind", kind},
                                                      {"status", "passed"}, {"elapsedMs", ms}, {"value", res.value}});
                   } else {
                       ++failed;
                       stepResults.append(QJsonObject{{"id", id}, {"command", cmdName}, {"kind", kind},
                                                      {"status", "failed"}, {"elapsedMs", ms}, {"error", res.error}});
                       if (onErr != "continue") aborted = true;
                   }
               }

               QJsonObject report{
                   {"name", wf.value("name").toString()},
                   {"policy", policy},
                   {"passed", passed},
                   {"failed", failed},
                   {"skipped", skipped},
                   {"ok", failed == 0},
                   {"steps", stepResults}
               };
               const QString rf = a.value("reportFile").toString().trimmed();
               if (!rf.isEmpty()) {
                   QFile f(rf);
                   if (f.open(QIODevice::WriteOnly | QIODevice::Text))
                       f.write(QJsonDocument(report).toJson(QJsonDocument::Indented));
               }
               return QJsonValue(report);
           },
           false});
}

}  // namespace cmd
