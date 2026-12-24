#pragma once

#include <memory>

class LuauEngine;
class Physics;
class User;
class Workspace;
class System;

namespace RuntimeFrame {

// Shared simulation ordering used by the public runtime and game executable.
bool simulateScripts(LuauEngine& luau, Workspace& workspace,
                     float deltaSeconds, Physics* physics);

// Rebind the active Play Workspace to the Character's nearest ancestor.
// Keep the current Workspace when Character is missing or outside a Workspace.
void syncCharacterWorkspace(User& user, std::shared_ptr<Workspace>& workspace,
                            LuauEngine& luau);

bool processInput(User& user, Workspace& workspace, System& system,
                  float deltaSeconds, bool viewportFocused,
                  bool viewportHovered, bool gameplayInput,
                  bool wantsTextInput);

void updateTerrainForUser(User& user, Workspace& workspace);

void simulateAfterInput(User& user, Workspace& workspace, float deltaSeconds,
                        Physics* physics);

} // namespace RuntimeFrame
