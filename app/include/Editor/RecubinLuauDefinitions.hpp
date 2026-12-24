#pragma once

#include <string>

// Builds a Luau definition file for Recubin script completion and diagnostics.
// When declareWorkspaceGlobal is true, also emits `declare workspace: Workspace`.
std::string buildRecubinLuauDefinitions(bool declareWorkspaceGlobal);
