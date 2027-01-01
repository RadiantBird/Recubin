#pragma once
#include <string>
#include <vector>
#include <memory>
#include <Core/SceneLoader.hpp>

class System;
class User;
class Workspace;
class Instance;
class LuauEngine;
class Terrain;
struct Vector3;
struct SDL_Window;

namespace SceneRuntime {

    struct StagedSceneLoad {
        std::shared_ptr<System> system;
        std::shared_ptr<User> user;
        SceneLoader::SceneDocumentMetadata metadata;
        std::string scenePath;
        SceneLoader::LoadStatus status = SceneLoader::LoadStatus::Success;
        std::string message;

        explicit operator bool() const {
            return status == SceneLoader::LoadStatus::Success && system && user;
        }
    };

    struct Bound {
        std::shared_ptr<Workspace> workspace;
        std::vector<std::shared_ptr<Workspace>> workspaces;
        SceneLoader::SceneDocumentMetadata metadata;
        std::string scenePath;
        SceneLoader::LoadStatus loadStatus = SceneLoader::LoadStatus::Success;
        std::string loadMessage;
    };

    // 隔離System/Userへ一度だけロードする。成功するまでliveツリーを変更しない。
    StagedSceneLoad stageSceneLoad(const std::string& scenePath,
                                   const std::shared_ptr<System>& liveSystem,
                                   const std::shared_ptr<User>& liveUser);

    // 成功済みStageをlive System/Userへ移植し、既定サービスとLuau globalsを構築する。
    // copySceneCameraToFreeCamera が true のとき、内部 FreeCamera を User.Camera から初期化する。
    // Studio の編集 bind は false を渡し、内部カメラの CFrame を保持する。
    Bound commitAndBind(StagedSceneLoad&& staged,
                        const std::shared_ptr<System>& system,
                        const std::shared_ptr<User>& user,
                        LuauEngine& engine,
                        bool copySceneCameraToFreeCamera = true);

    // stageSceneLoad → commitAndBind の起動用便利関数。
    // 物理初期化・Lighting移行・editor固有処理は呼び出し側に残すこと。
    Bound loadAndBind(const std::string& scenePath,
                      const std::shared_ptr<System>& system,
                      const std::shared_ptr<User>& user,
                      LuauEngine& engine,
                      bool copySceneCameraToFreeCamera = true);

    void applyDefaultCameraMode(const System& system, User& user);

    // 旧形式(Lighting.Direction)のWorkspaceへSunを補う。光の向きはSunが持つので、Sunを
    // 持たず、Lightingが旧Directionを保持している旧シーンに限り、その向きを引き継ぐSunを生成する。
    // Sunが既にある場合や、旧Directionを持たない新形式でSunが無い場合(意図的な平行光源なし)は
    // 何もしない。生成したSunを返す（生成しなければnullptr）。
    std::shared_ptr<Instance> migrateLegacyLightingDirection(Workspace& workspace);

    std::vector<std::shared_ptr<Workspace>> collectWorkspaces(const std::shared_ptr<System>& system);

    // Workspace配下のFolder/Modelを含めて全Terrainを列挙する。
    std::vector<Terrain*> collectTerrains(Instance* root);
    void updateTerrains(Workspace* workspace, const Vector3& centerPos);
    void releaseTerrainStreamers(const std::vector<std::shared_ptr<Workspace>>& workspaces);

    void applyAppIcon(Instance* root);
    void applyAppIcon(SDL_Window* window, Instance* root);

    // workspace->Name / "workspace" / "System" / "system" / "User" を一括登録
    void bindStandardGlobals(LuauEngine& engine,
                             const std::shared_ptr<Workspace>& workspace,
                             const std::shared_ptr<System>& system,
                             const std::shared_ptr<User>& user);

} // namespace SceneRuntime
