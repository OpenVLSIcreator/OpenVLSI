#pragma once
#include "cmd/registry.h"

namespace cmd {

// In-app onboarding and one-click starter projects:
// - onboarding_status (read-only): live readiness of TreeSPICE, built-in kits/shuttles, external flow tools, and workspace
// - starter_list (read-only): built-in one-click starter project descriptors
// - starter_open: idempotently creates/opens a starter project in the current workspace
void addOnboardingCommands(Registry& r);

}  // namespace cmd
