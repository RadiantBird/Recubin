#include <Core/RuntimeFrame.hpp>

#include <Core/LuauEngine.hpp>
#include <Core/Physics.hpp>
#include <Core/User.hpp>
#include <Instances/Humanoid.hpp>
#include <Instances/ParticleEmitter.hpp>
#include <Instances/PathfindingService.hpp>
#include <Instances/System.hpp>
#include <Instances/Workspace.hpp>
#include <Instances/Weather.hpp>
#include <Core/SceneRuntime.hpp>
#include <Util/FrameProfiler.hpp>
#include <Util/Logger.hpp>

namespace RuntimeFrame {

bool simulateScripts(LuauEngine& luau, Workspace& workspace,
                     float deltaSeconds, Physics* physics) {
    FrameProfiler::get().beginSection("physics");
    if (physics) physics->update(workspace, deltaSeconds);
    FrameProfiler::get().endSection("physics");
    FrameProfiler::get().beginSection("luau");
    const auto stopForPathfinding = [&luau]() {
        const bool safe = !luau.consumeSafetyHaltRequest();
        FrameProfiler::get().endSection("luau");
        return safe;
    };
    luau.resetFrameSafetyCounters();
    luau.fireHeartbeat(deltaSeconds);
    if (PathfindingService::IsBuildActive()) return stopForPathfinding();
    luau.update(deltaSeconds);
    if (PathfindingService::IsBuildActive()) return stopForPathfinding();
    luau.executeWorkspaceScripts(workspace);
    if (PathfindingService::IsBuildActive()) return stopForPathfinding();
    luau.executeSystemScripts();
    if (PathfindingService::IsBuildActive()) return stopForPathfinding();
    const bool safe = !luau.consumeSafetyHaltRequest();
    FrameProfiler::get().endSection("luau");
    if (!safe) return false;

    return true;
}

void syncCharacterWorkspace(User& user, std::shared_ptr<Workspace>& workspace,
                            LuauEngine& luau) {
    if (!workspace) {
        RCBN_ERROR("RuntimeFrame::syncCharacterWorkspace: active Workspace is unset");
        return;
    }

    Workspace* characterWorkspace = user.getCharacterWorkspace();
    if (!characterWorkspace || characterWorkspace == workspace.get()) {
        user.followCharacterCameraWorkspace();
        return;
    }

    auto rebound = std::dynamic_pointer_cast<Workspace>(characterWorkspace->shared_from_this());
    if (!rebound) {
        RCBN_ERROR("RuntimeFrame::syncCharacterWorkspace: Character Workspace '"
                   << characterWorkspace->Name << "' is not shared");
        return;
    }

    workspace = std::move(rebound);
    if (!workspace->getPhysicsEngine()) {
        workspace->initPhysics();
    }
    if (!workspace->getPhysicsEngine()) {
        RCBN_ERROR("RuntimeFrame::syncCharacterWorkspace: physics is unavailable for Workspace '"
                   << workspace->Name << "'");
    }
    luau.setWorkspace(workspace);
    user.followCharacterCameraWorkspace();
}

bool processInput(User& user, Workspace& workspace, System& system,
                  float deltaSeconds, bool viewportFocused,
                  bool viewportHovered, bool gameplayInput,
                  bool wantsTextInput) {
    if (PathfindingService::IsBuildActive()) return !user.consumeExitRequest();
    user.allowControlModeSwitch = system.AllowControlModeSwitch;
    user.processInput(workspace.getPhysicsEngine(), deltaSeconds,
                      viewportFocused, viewportHovered, gameplayInput,
                      wantsTextInput);
    return !user.consumeExitRequest();
}

void updateTerrainForUser(User& user, Workspace& workspace) {
    Vector3 terrainCenter = user.cpos;
    if (user.humanoid) {
        if (auto root = user.humanoid->getRootPart())
            terrainCenter = root->getWorldCFrame().Position;
    }
    SceneRuntime::updateTerrains(&workspace, terrainCenter);
}

void simulateAfterInput(User& user, Workspace& workspace, float deltaSeconds,
                        Physics* physics) {
    if (PathfindingService::IsBuildActive()) return;
    Humanoid::updateAll(workspace.getRenderHumanoids(), deltaSeconds, physics);
    updateTerrainForUser(user, workspace);
    Weather::updateAll(&workspace, workspace.getRenderWeathers(), deltaSeconds,
                       user.getCameraCFrame().Position);
    ParticleEmitter::updateAll(workspace.getRenderParticleEmitters(), deltaSeconds);
}

} // namespace RuntimeFrame
