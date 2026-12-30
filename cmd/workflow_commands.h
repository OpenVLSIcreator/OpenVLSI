#pragma once
// Extensible, Modular Custom Workflow Engine (cmd/workflow_commands.{h,cpp}):
//   - workflow_templates: lists reusable modular chip-design workflow blueprints
//   - workflow_validate:  validates a user-authored JSON workflow DAG & policy rules
//   - workflow_run:       executes any custom multi-step workflow (manual, verify, auto)
//                         with ${var} substitution, manual_only automation guards, and JSON reports.
#include "cmd/registry.h"

namespace cmd {

void addWorkflowCommands(Registry& r);

}  // namespace cmd
