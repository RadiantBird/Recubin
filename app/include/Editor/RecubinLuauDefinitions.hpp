#pragma once

#include <string>

// Loads RCBN.luah for Recubin script completion and diagnostics.
// When declareWorkspaceGlobal is false, the file's `declare workspace` line is
// omitted so @engine/scene can declare the live workspace instead.
std::string buildRecubinLuauDefinitions(bool declareWorkspaceGlobal);
