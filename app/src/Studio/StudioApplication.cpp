#ifdef _WIN32
    #include <windows26.h>
#endif

#include "Studio.hpp"

#include <Core/AudioService.hpp>
#include <Core/FeatureGates.hpp>
#include <Core/LuauEngine.hpp>
#include <Core/Physics.hpp>
#include <Core/ProcessInstanceBridge.hpp>
#include <Core/ProcessRuntimeManager.hpp>
#include <Core/SdlGpuWindow.hpp>
#include <Core/SdlImGuiBackend.hpp>
#include <Core/SdlScenePreview.hpp>
#include <Core/SdlStudioViewportRenderer.hpp>
#include <Core/SDLInputBackend.hpp>
#include <Editor/IconsDef.hpp>
#include <SDL3/SDL.h>
#include <include/imgui/imgui.h>
#include <Core/SceneRuntime.hpp>
#include <Core/SystemState.hpp>
#include <Editor/EditorManager.hpp>
#include <Editor/GuiAutomation.hpp>
#include <Editor/ViewportFocusManager.hpp>
#include <Editor/Localization.hpp>
#include <Instances/ChatService.hpp>
#include <Instances/Humanoid.hpp>
#include <Instances/System.hpp>
#include <Instances/Lighting.hpp>
#include <Instances/Model.hpp>
#include <Instances/ParticleEmitter.hpp>
#include <Instances/PathfindingService.hpp>
#include <Instances/Weather.hpp>
#include <Instances/Workspace.hpp>
#include <Network/NetworkManager.hpp>
#include <Network/Replication.hpp>
#include <Util/AssetPath.hpp>
#include <Util/FrameProfiler.hpp>
#include <Util/IPlatform.hpp>
#include <Util/Platform.hpp>
#include <Util/YamlLoadResult.hpp>
#include <Util/Logger.hpp>
#include <Util/RuntimeFileSystem.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <unordered_set>
#include <optional>
#include <thread>
#include <vector>

namespace StudioMain {
namespace {

const char* sdlGpuDriverArgument(SdlGpuDriver driver)
{
    switch (driver) {
        case SdlGpuDriver::Auto:        return "auto";
        case SdlGpuDriver::Vulkan:      return "vulkan";
        case SdlGpuDriver::Direct3D12:  return "direct3d12";
        case SdlGpuDriver::Metal:       return "metal";
    }
    return "auto";
}

void migrateLegacyLighting(
    const std::shared_ptr<System>& system,
    const std::shared_ptr<Workspace>& workspace,
    const std::vector<std::shared_ptr<Workspace>>& workspaces)
{
    // @RadiantBird 2026/09/14: 古い YAML 形式との移行用。形式整理時に削除予定。
    for (auto it = system->children.begin(); it != system->children.end();) {
        if (!it->second->IsA("Lighting")) {
            ++it;
            continue;
        }

        const auto oldLighting = std::static_pointer_cast<Lighting>(it->second);
        auto lighting = std::make_shared<Lighting>();
        lighting->Name = oldLighting->Name;
        lighting->legacyDirection = oldLighting->legacyDirection;
        lighting->brightness = oldLighting->brightness;
        it = system->children.erase(it);
        workspace->addChild(lighting);
        break;
    }

    for (const auto& currentWorkspace : workspaces) {
        SceneRuntime::migrateLegacyLightingDirection(*currentWorkspace);
    }
}

class EditorSettings {
public:
    explicit EditorSettings(const std::filesystem::path& path)
        : m_path(AssetPath::toStored(path))
    {
    }

    std::string loadLastScenePath();
    void saveLastScenePath(const std::string& path);
    void loadPanelVisibility(EditorManager* editor);
    void savePanelVisibility(EditorManager* editor);
    void loadEditorPreferences(EditorManager* editor, User* user);
    void saveEditorPreferences(EditorManager* editor, User* user);
    bool hasSceneCamera(const std::string& scenePath);
    void saveSceneCamera(const std::string& scenePath, User* user);
    struct SceneCameraRestoreResult {
        bool foundEntry = false;
        bool restoredCFrame = false;
        bool restoredWorkspace = false;
    };
    SceneCameraRestoreResult restoreSceneCamera(const std::string& scenePath, User* user);
    void applyFirstOpenCameraFallback(User* user, bool inheritWorkspace);
    std::string loadProcessCompilerPath();
    void saveProcessCompilerPath(const std::string& path);

private:
    YAML::Node loadEditorSettings();
    void writeEditorSettings(const YAML::Node& root);

    void showInternalIoFailureOnce(const std::string& operation,
                                   const std::string& path,
                                   const std::string& reason)
    {
        if (m_ioFailures.insert(operation).second) {
            showInternalIoFailure(operation, AssetPath::fromStored(path), reason);
        }
    }

    void clearInternalIoFailure(const std::string& operation, const std::string&)
    {
        m_ioFailures.erase(operation);
    }

    std::string m_path;
    bool m_loadFailed = false;
    std::unordered_set<std::string> m_ioFailures;
};

// editor_settings.yaml 全体を読み込む（無ければ空ノード）
YAML::Node EditorSettings::loadEditorSettings() {
    std::error_code inspectError;
    if (!std::filesystem::exists(m_path, inspectError)) {
        if (inspectError) {
            showInternalIoFailureOnce("Read editor settings", m_path,
                                      inspectError.message());
        } else clearInternalIoFailure("Read editor settings", m_path);
        return YAML::Node();
    }
    const YamlLoadResult loaded = loadYamlFile(m_path);
    if (!loaded.success) {
        m_loadFailed = true;
        RCBN_ERROR("Failed to load editor settings: " << loaded.error);
        if (loaded.failureKind == YamlFailureKind::Io)
            showInternalIoFailureOnce("Read editor settings", m_path, loaded.error);
        return YAML::Node();
    }
    clearInternalIoFailure("Read editor settings", m_path);
    if (loaded.node && !loaded.node.IsMap()) {
        m_loadFailed = true;
        RCBN_ERROR("Invalid editor settings root: expected a YAML map");
        return YAML::Node();
    }
    return loaded.node;
}

// editor_settings.yaml 全体を書き出す（既存キーを保持してマージ保存するために使う）
void EditorSettings::writeEditorSettings(const YAML::Node& root) {
    const YamlSaveResult saved = saveYamlFileGuarded(
        m_path, root, m_loadFailed);
    if (!saved.success) {
        RCBN_ERROR("Failed to save editor settings: " << saved.error);
        if (saved.failureKind == YamlFailureKind::Io)
            showInternalIoFailureOnce("Write editor settings", m_path, saved.error);
    } else clearInternalIoFailure("Write editor settings", m_path);
}

// 前回開いていたシーンパスを読み込む。記録が無い/壊れている場合は空文字列を返す
std::string EditorSettings::loadLastScenePath() {
    YAML::Node root = loadEditorSettings();
    try {
        if (root && root["LastScenePath"]) return root["LastScenePath"].as<std::string>();
    } catch (const std::exception& error) {
        m_loadFailed = true;
        RCBN_ERROR("Invalid LastScenePath in editor settings: " << error.what());
    }
    return "";
}

// 次回起動時に自動で開けるよう、現在のシーンパスを記録する（他キーは保持）
void EditorSettings::saveLastScenePath(const std::string& path) {
    YAML::Node root = loadEditorSettings();
    root["LastScenePath"] = path;
    writeEditorSettings(root);
}

std::string EditorSettings::loadProcessCompilerPath() {
    YAML::Node root = loadEditorSettings();
    try {
        if (root && root["Process"] && root["Process"]["CompilerPath"])
            return root["Process"]["CompilerPath"].as<std::string>();
    } catch (const std::exception& error) {
        m_loadFailed = true;
        RCBN_ERROR("Invalid Process compiler setting: " << error.what());
    }
    return {};
}

void EditorSettings::saveProcessCompilerPath(const std::string& path) {
    YAML::Node root = loadEditorSettings();
    root["Process"]["CompilerPath"] = path;
    writeEditorSettings(root);
}

// 各パネルの開閉状態を editor_settings.yaml から復元する。
// 記録が無い場合は既定（Animation/Profiler は非表示、他は表示）を使う。
void EditorSettings::loadPanelVisibility(EditorManager* ed) {
    if (!ed) return;
    YAML::Node root = loadEditorSettings();
    YAML::Node p;
    try { p = root["Panels"]; }
    catch (const std::exception& error) {
        m_loadFailed = true;
        RCBN_ERROR("Invalid Panels in editor settings: " << error.what());
        return;
    }
    auto get = [&](const char* key, bool def) -> bool {
        return (p && p[key]) ? p[key].as<bool>() : def;
    };
    try {
        ed->hierarchyPanel->isOpen      = get("Explorer",       true);
        ed->propertiesPanel->isOpen     = get("Properties",     true);
        ed->viewportPanel->isOpen       = get("Viewport",       true);
        ed->contentBrowserPanel->isOpen = get("ContentBrowser", true);
        ed->consolePanel->isOpen        = get("Console",        true);
        ed->animationPanel->isOpen      = get("Animation",      false);
        ed->profilerPanel->isOpen       = get("Profiler",       false);
        ed->audioDebugPanel->isOpen     = get("AudioDebug",     false);
    } catch (const std::exception& error) {
        m_loadFailed = true;
        RCBN_ERROR("Invalid panel visibility in editor settings: " << error.what());
    }
}

// 各パネルの開閉状態を editor_settings.yaml へ保存する（他キーは保持）
void EditorSettings::savePanelVisibility(EditorManager* ed) {
    if (!ed) return;
    YAML::Node root = loadEditorSettings();
    YAML::Node p;
    p["Explorer"]       = ed->hierarchyPanel->isOpen;
    p["Properties"]     = ed->propertiesPanel->isOpen;
    p["Viewport"]       = ed->viewportPanel->isOpen;
    p["ContentBrowser"] = ed->contentBrowserPanel->isOpen;
    p["Console"]        = ed->consolePanel->isOpen;
    p["Animation"]      = ed->animationPanel->isOpen;
    p["Profiler"]       = ed->profilerPanel->isOpen;
    p["AudioDebug"]     = ed->audioDebugPanel->isOpen;
    root["Panels"] = p;
    writeEditorSettings(root);
}

// エディター環境設定（物理デバッグ表示・言語・カメラ・スナップ/フィット・ギズモモード）を
// editor_settings.yaml から復元する。記録が無い/壊れている場合は既定値のまま変更しない。
void EditorSettings::loadEditorPreferences(EditorManager* ed, User* user) {
    if (!ed || !user) return;
    YAML::Node root = loadEditorSettings();
    YAML::Node p;
    try { p = root["Preferences"]; }
    catch (const std::exception& error) {
        m_loadFailed = true;
        RCBN_ERROR("Invalid Preferences in editor settings: " << error.what());
        return;
    }
    if (!p) return;

    try {

    if (p["PhysicsDebug"]) ed->viewportPanel->showPhysicsDebug = p["PhysicsDebug"].as<bool>();
    if (p["RenderingDebug"]) ed->viewportPanel->showRenderingDebug = p["RenderingDebug"].as<bool>();
    if (p["VSync"]) ed->setVSyncEnabled(p["VSync"].as<bool>());

    if (p["Language"]) {
        std::string lang = p["Language"].as<std::string>();
        if (lang == "JA") Loc::setLanguage(Loc::Lang::JA);
        else if (lang == "EN") Loc::setLanguage(Loc::Lang::EN);
    }

    if (p["Theme"]) {
        std::string theme = p["Theme"].as<std::string>();
        if (theme == "Frutiger") ed->setTheme(EditorTheme::Frutiger);
        else if (theme == "Classic") ed->setTheme(EditorTheme::Classic);
    }

    // 内部カメラ姿勢はシーン bind 後の restoreOpenSceneCamera が扱う。
    // シーン別項目があるときは Preferences.Camera で上書きしない。

    if (p["SnapTranslate"])    ed->viewportPanel->snapTranslate    = p["SnapTranslate"].as<bool>();
    if (p["SnapTranslateVal"]) ed->viewportPanel->snapTranslateVal = p["SnapTranslateVal"].as<float>();
    if (p["SnapRotate"])       ed->viewportPanel->snapRotate       = p["SnapRotate"].as<bool>();
    if (p["SnapRotateVal"])    ed->viewportPanel->snapRotateVal    = p["SnapRotateVal"].as<float>();
    if (p["SnapScale"])        ed->viewportPanel->snapScale        = p["SnapScale"].as<bool>();
    if (p["SnapScaleVal"])     ed->viewportPanel->snapScaleVal     = p["SnapScaleVal"].as<float>();
    if (p["CollisionFit"])     ed->viewportPanel->collisionFit     = p["CollisionFit"].as<bool>();
    if (p["SurfaceDrag"])      ed->viewportPanel->surfaceDrag      = p["SurfaceDrag"].as<bool>();
    if (p["GizmoSize"])        user->gizmoSize = std::clamp(p["GizmoSize"].as<float>(), 0.05f, 0.50f);
    if (p["CopySceneCameraSpeeds"]) {
        user->setCopySceneCameraSpeedsEnabled(p["CopySceneCameraSpeeds"].as<bool>());
    }
    if (p["CollisionFitPassStuds"]) {
        try {
            const float saved = p["CollisionFitPassStuds"].as<float>();
            if (!std::isfinite(saved) || saved < 0.0f) {
                RCBN_WARN("StudioApplication: invalid Preferences.CollisionFitPassStuds value "
                          << saved << "; keeping the default");
            }
            else {
                if (saved > 20.0f) {
                    RCBN_WARN("StudioApplication: Preferences.CollisionFitPassStuds value "
                              << saved << " is out of range; clamping");
                }
                ed->setCollisionFitPassStuds(saved);
            }
        }
        catch (const std::exception& error) {
            m_loadFailed = true;
            RCBN_WARN("StudioApplication: invalid Preferences.CollisionFitPassStuds: "
                      << error.what());
        }
    }
    if (p["CodeFontSize"]) {
        try {
            const float saved = p["CodeFontSize"].as<float>();
            if (!std::isfinite(saved)) {
                RCBN_WARN("StudioApplication: invalid Preferences.CodeFontSize value "
                          << saved << "; keeping the default");
            }
            else {
                if (saved < 10.0f || saved > 34.0f) {
                    RCBN_WARN("StudioApplication: Preferences.CodeFontSize value "
                              << saved << " is out of range; clamping");
                }
                ed->setCodeFontSize(saved);
            }
        }
        catch (const std::exception& error) {
            m_loadFailed = true;
            RCBN_WARN("StudioApplication: invalid Preferences.CodeFontSize: " << error.what());
        }
    }
    if (p["CodeIndentSize"]) {
        try {
            const int saved = p["CodeIndentSize"].as<int>();
            if (saved < 1 || saved > 16) {
                RCBN_WARN("StudioApplication: Preferences.CodeIndentSize value "
                          << saved << " is out of range; clamping");
            }
            ed->setCodeIndentSize(saved);
        }
        catch (const std::exception& error) {
            m_loadFailed = true;
            RCBN_WARN("StudioApplication: invalid Preferences.CodeIndentSize: " << error.what());
        }
    }
    if (p["CodeUseSpaces"]) {
        try {
            ed->setCodeUseSpaces(p["CodeUseSpaces"].as<bool>());
        }
        catch (const std::exception& error) {
            m_loadFailed = true;
            RCBN_WARN("StudioApplication: invalid Preferences.CodeUseSpaces: " << error.what());
        }
    }

    if (p["GizmoOp"]) {
        const int op = p["GizmoOp"].as<int>();
        const std::optional<GizmoOperation> operation = gizmoOperationFromInt(op);
        if (operation) {
            ed->viewportPanel->gizmoOp = *operation;
        } else {
            RCBN_WARN("StudioApplication: saved GizmoOp is not a known operation: " << op);
        }
    }
    if (p["GizmoMode"]) {
        const int mode = p["GizmoMode"].as<int>();
        const std::optional<GizmoSpace> space = gizmoSpaceFromInt(mode);
        if (space) {
            ed->viewportPanel->gizmoMode = *space;
        } else {
            RCBN_WARN("StudioApplication: saved GizmoMode is not a known space: " << mode);
        }
    }
    if (p["MultiResizeMode"]) {
        const std::string mode = p["MultiResizeMode"].as<std::string>();
        ed->viewportPanel->multiResizeMode =
            mode == "GroupScale" ? ViewportPanel::MultiResizeMode::GroupScale
                                  : ViewportPanel::MultiResizeMode::Individual;
    }
    if (p["SelectOnly"]) ed->viewportPanel->selectOnly = p["SelectOnly"].as<bool>();
    if (p["ToolNone"])   ed->viewportPanel->toolNone   = p["ToolNone"].as<bool>();

    if (p["PlayMode"]) {
        const std::string playMode = p["PlayMode"].as<std::string>();
        if (playMode == "PlayHere") ed->setSelectedPlayMode(EditorPlayMode::PlayHere);
        else if (playMode == "LocalServer") ed->setSelectedPlayMode(EditorPlayMode::LocalServer);
        else ed->setSelectedPlayMode(EditorPlayMode::Normal);
    }
    if (p["NetworkClientCount"])
        ed->setNetworkClientCount(std::clamp(p["NetworkClientCount"].as<int>(), 1, 8));
    } catch (const std::exception& error) {
        m_loadFailed = true;
        RCBN_ERROR("Invalid Preferences in editor settings: " << error.what());
    } catch (...) {
        m_loadFailed = true;
        RCBN_ERROR("Invalid Preferences in editor settings: unknown error");
    }
}

// エディター環境設定を editor_settings.yaml へ保存する（他キーは保持）
void EditorSettings::saveEditorPreferences(EditorManager* ed, User* user) {
    if (!ed || !user) return;
    YAML::Node root = loadEditorSettings();
    YAML::Node p;

    p["PhysicsDebug"] = ed->viewportPanel->showPhysicsDebug;
    p["RenderingDebug"] = ed->viewportPanel->showRenderingDebug;
    p["VSync"] = ed->vsyncEnabled();
    p["Language"] = (Loc::getLanguage() == Loc::Lang::JA) ? std::string("JA") : std::string("EN");
    p["Theme"] = (ed->theme() == EditorTheme::Frutiger) ? std::string("Frutiger") : std::string("Classic");

    CFrame camCf = user->getCameraCFrame();
    YAML::Node c;
    YAML::Node posNode;
    posNode.push_back(camCf.Position.x);
    posNode.push_back(camCf.Position.y);
    posNode.push_back(camCf.Position.z);
    c["Pos"] = posNode;
    YAML::Node rotNode;
    rotNode.push_back(camCf.Rotation.x);
    rotNode.push_back(camCf.Rotation.y);
    rotNode.push_back(camCf.Rotation.z);
    rotNode.push_back(camCf.Rotation.w);
    c["Rot"] = rotNode;
    p["Camera"] = c;

    p["SnapTranslate"]    = ed->viewportPanel->snapTranslate;
    p["SnapTranslateVal"] = ed->viewportPanel->snapTranslateVal;
    p["SnapRotate"]       = ed->viewportPanel->snapRotate;
    p["SnapRotateVal"]    = ed->viewportPanel->snapRotateVal;
    p["SnapScale"]        = ed->viewportPanel->snapScale;
    p["SnapScaleVal"]     = ed->viewportPanel->snapScaleVal;
    p["CollisionFit"]     = ed->viewportPanel->collisionFit;
    p["SurfaceDrag"]      = ed->viewportPanel->surfaceDrag;
    p["GizmoSize"]        = std::clamp(user->gizmoSize, 0.05f, 0.50f);
    p["CopySceneCameraSpeeds"] = user->copySceneCameraSpeedsEnabled();
    p["CollisionFitPassStuds"] = ed->collisionFitPassStuds();
    p["CodeFontSize"] = ed->codeFontSize();
    p["CodeIndentSize"] = ed->codeIndentSize();
    p["CodeUseSpaces"] = ed->codeUseSpaces();

    p["GizmoOp"]     = static_cast<int>(ed->viewportPanel->gizmoOp);
    p["GizmoMode"]   = static_cast<int>(ed->viewportPanel->gizmoMode);
    p["MultiResizeMode"] = ed->viewportPanel->multiResizeMode == ViewportPanel::MultiResizeMode::GroupScale
        ? "GroupScale" : "Individual";
    p["SelectOnly"]  = ed->viewportPanel->selectOnly;
    p["ToolNone"]    = ed->viewportPanel->toolNone;

    const char* playMode = "Normal";
    switch (ed->selectedPlayMode()) {
        case EditorPlayMode::Normal:      playMode = "Normal"; break;
        case EditorPlayMode::PlayHere:    playMode = "PlayHere"; break;
        case EditorPlayMode::LocalServer: playMode = "LocalServer"; break;
    }
    p["PlayMode"] = playMode;
    p["NetworkClientCount"] = std::clamp(ed->networkClientCount(), 1, 8);

    root["Preferences"] = p;
    writeEditorSettings(root);
}

bool readStoredCameraCFrame(
    const YAML::Node& entry,
    CFrame& out,
    const std::string& invalidCFrameMessage,
    const std::string& nonFinitePositionMessage,
    const std::string& invalidRotationMessage)
{
    try {
        if (!entry["Pos"] || !entry["Pos"].IsSequence() || entry["Pos"].size() != 3 ||
            !entry["Rot"] || !entry["Rot"].IsSequence() || entry["Rot"].size() != 4) {
            RCBN_ERROR(invalidCFrameMessage);
            return false;
        }

        const Vector3 pos(
            entry["Pos"][0].as<float>(),
            entry["Pos"][1].as<float>(),
            entry["Pos"][2].as<float>());
        if (!std::isfinite(pos.x) || !std::isfinite(pos.y) || !std::isfinite(pos.z)) {
            RCBN_ERROR(nonFinitePositionMessage);
            return false;
        }

        Quaternion rot;
        if (!Quaternion::tryFromComponents(
                entry["Rot"][3].as<float>(),
                entry["Rot"][0].as<float>(),
                entry["Rot"][1].as<float>(),
                entry["Rot"][2].as<float>(),
                rot)) {
            RCBN_ERROR(invalidRotationMessage);
            return false;
        }

        out = CFrame(pos, rot);
        return true;
    } catch (const std::exception& error) {
        RCBN_ERROR(invalidCFrameMessage << ": " << error.what());
        return false;
    }
}

bool readSceneCameraCFrame(const YAML::Node& entry, CFrame& out, const std::string& scenePath)
{
    return readStoredCameraCFrame(
        entry,
        out,
        "Invalid scene camera CFrame in editor settings for " + scenePath,
        "Non-finite scene camera position in editor settings for " + scenePath,
        "Invalid scene camera rotation in editor settings for " + scenePath);
}

YAML::Node writeSceneCameraCFrame(const CFrame& cameraCFrame)
{
    YAML::Node entry;
    YAML::Node posNode;
    posNode.push_back(cameraCFrame.Position.x);
    posNode.push_back(cameraCFrame.Position.y);
    posNode.push_back(cameraCFrame.Position.z);
    entry["Pos"] = posNode;

    YAML::Node rotNode;
    rotNode.push_back(cameraCFrame.Rotation.x);
    rotNode.push_back(cameraCFrame.Rotation.y);
    rotNode.push_back(cameraCFrame.Rotation.z);
    rotNode.push_back(cameraCFrame.Rotation.w);
    entry["Rot"] = rotNode;
    return entry;
}

bool EditorSettings::hasSceneCamera(const std::string& scenePath)
{
    if (scenePath.empty()) {
        return false;
    }

    YAML::Node root = loadEditorSettings();
    try {
        if (!root || !root["SceneCameras"]) {
            return false;
        }
        YAML::Node scenes = root["SceneCameras"];
        if (!scenes.IsMap()) {
            m_loadFailed = true;
            RCBN_ERROR("Invalid SceneCameras in editor settings: expected a YAML map");
            return false;
        }
        YAML::Node entry = scenes[scenePath];
        return entry && entry.IsMap();
    } catch (const std::exception& error) {
        m_loadFailed = true;
        RCBN_ERROR("Invalid SceneCameras in editor settings: " << error.what());
        return false;
    }
}

void EditorSettings::saveSceneCamera(const std::string& scenePath, User* user)
{
    if (scenePath.empty()) {
        return;
    }
    if (!user) {
        RCBN_ERROR("Cannot save scene camera: User is unset for " << scenePath);
        return;
    }
    auto freeCamera = user->getFreeCamera();
    if (!freeCamera) {
        RCBN_ERROR("Cannot save scene camera: FreeCamera is unset for " << scenePath);
        return;
    }

    YAML::Node root = loadEditorSettings();
    YAML::Node scenes;
    try {
        scenes = root["SceneCameras"];
    } catch (const std::exception& error) {
        m_loadFailed = true;
        RCBN_ERROR("Invalid SceneCameras in editor settings: " << error.what());
        return;
    }
    if (scenes && !scenes.IsMap()) {
        m_loadFailed = true;
        RCBN_ERROR("Invalid SceneCameras in editor settings: expected a YAML map");
        return;
    }
    if (!scenes) {
        scenes = YAML::Node(YAML::NodeType::Map);
    }

    YAML::Node entry = writeSceneCameraCFrame(freeCamera->getCFrame());
    entry["Workspace"] = freeCamera->WorkspacePath;
    scenes[scenePath] = entry;
    root["SceneCameras"] = scenes;
    writeEditorSettings(root);
}

EditorSettings::SceneCameraRestoreResult EditorSettings::restoreSceneCamera(
    const std::string& scenePath, User* user)
{
    SceneCameraRestoreResult result;
    if (scenePath.empty()) {
        return result;
    }
    if (!user) {
        RCBN_ERROR("Cannot restore scene camera: User is unset for " << scenePath);
        return result;
    }
    auto freeCamera = user->getFreeCamera();
    if (!freeCamera) {
        RCBN_ERROR("Cannot restore scene camera: FreeCamera is unset for " << scenePath);
        return result;
    }

    YAML::Node root = loadEditorSettings();
    YAML::Node entry;
    try {
        if (!root || !root["SceneCameras"]) {
            return result;
        }
        YAML::Node scenes = root["SceneCameras"];
        if (!scenes.IsMap()) {
            m_loadFailed = true;
            RCBN_ERROR("Invalid SceneCameras in editor settings: expected a YAML map");
            return result;
        }
        entry = scenes[scenePath];
        if (!entry) {
            return result;
        }
        if (!entry.IsMap()) {
            m_loadFailed = true;
            RCBN_ERROR("Invalid scene camera entry in editor settings for " << scenePath);
            return result;
        }
        result.foundEntry = true;
    } catch (const std::exception& error) {
        m_loadFailed = true;
        RCBN_ERROR("Invalid scene camera entry in editor settings for " << scenePath
                   << ": " << error.what());
        return result;
    }

    try {
        CFrame cameraCFrame;
        if (readSceneCameraCFrame(entry, cameraCFrame, scenePath)) {
            freeCamera->setCFrame(cameraCFrame);
            if (user->getControlMode() == User::ControlMode::Free) {
                user->setCameraCFrame(cameraCFrame);
            }
            result.restoredCFrame = true;
        }
    } catch (const std::exception& error) {
        m_loadFailed = true;
        RCBN_ERROR("Invalid scene camera CFrame in editor settings for " << scenePath
                   << ": " << error.what());
    }

    try {
        if (!entry["Workspace"] || !entry["Workspace"].IsScalar()) {
            RCBN_ERROR("Invalid scene camera Workspace in editor settings for " << scenePath);
        } else {
            freeCamera->WorkspacePath = entry["Workspace"].as<std::string>();
            freeCamera->markWorkspaceReferenceAssigned();
            freeCamera->clearRuntimeWorkspace();
            result.restoredWorkspace = true;
        }
    } catch (const std::exception& error) {
        m_loadFailed = true;
        RCBN_ERROR("Invalid scene camera Workspace in editor settings for " << scenePath
                   << ": " << error.what());
    }
    return result;
}

void EditorSettings::applyFirstOpenCameraFallback(User* user, bool inheritWorkspace)
{
    if (!user) {
        RCBN_ERROR("Cannot apply first-open camera fallback: User is unset");
        return;
    }
    auto freeCamera = user->getFreeCamera();
    if (!freeCamera) {
        RCBN_ERROR("Cannot apply first-open camera fallback: FreeCamera is unset");
        return;
    }

    CFrame cameraCFrame(Vector3(0.0f, -2.0f, 5.0f), Quaternion());
    YAML::Node root = loadEditorSettings();
    try {
        YAML::Node preferences;
        if (root) {
            preferences = root["Preferences"];
        }
        if (preferences && preferences["Camera"]) {
            YAML::Node camera = preferences["Camera"];
            if (!camera.IsMap()) {
                m_loadFailed = true;
                RCBN_ERROR("Invalid Preferences.Camera in editor settings: expected a YAML map");
            } else {
                CFrame storedCFrame;
                if (readStoredCameraCFrame(
                        camera,
                        storedCFrame,
                        "Invalid Preferences.Camera CFrame in editor settings",
                        "Non-finite Preferences.Camera position in editor settings",
                        "Invalid Preferences.Camera rotation in editor settings")) {
                    cameraCFrame = storedCFrame;
                }
            }
        }
    } catch (const std::exception& error) {
        m_loadFailed = true;
        RCBN_ERROR("Invalid Preferences.Camera in editor settings: " << error.what());
    } catch (...) {
        m_loadFailed = true;
        RCBN_ERROR("Invalid Preferences.Camera in editor settings: unknown error");
    }

    freeCamera->setCFrame(cameraCFrame);
    if (user->getControlMode() == User::ControlMode::Free) {
        user->setCameraCFrame(cameraCFrame);
    }

    if (!inheritWorkspace) {
        return;
    }

    auto sceneCamera = user->getCamera();
    if (!sceneCamera) {
        RCBN_ERROR("Cannot inherit internal camera Workspace: User.Camera is unset");
        return;
    }

    freeCamera->WorkspacePath = sceneCamera->WorkspacePath;
    if (sceneCamera->hasAssignedWorkspaceReference()) {
        freeCamera->markWorkspaceReferenceAssigned();
    }
    freeCamera->clearRuntimeWorkspace();
    if (Workspace* workspace = sceneCamera->getReferencedWorkspace()) {
        freeCamera->setRuntimeWorkspace(workspace);
        freeCamera->WorkspacePath = sceneCamera->WorkspacePath;
    }
    // 初回継承を一度きりにするため、空参照も含めて割当済みにする。
    freeCamera->markWorkspaceReferenceAssigned();
}


// ウィンドウタイトルに現在開いているシーンのファイル名を付加する
static std::string studioWindowTitle(const std::string& scenePath, bool dirty) {
    const auto filename = std::filesystem::u8path(scenePath).filename().u8string();
    const std::string fileName(filename.begin(), filename.end());
    std::string title = fileName.empty() ? "Recubin Studio" : ("Recubin Studio - " + fileName);
    if (dirty) title = "*" + title;  // 未保存マーク
    return title;
}


class StudioApplication {
public:
    explicit StudioApplication(const LaunchOptions& options)
        : m_options(options), m_settings(options.settingsPath)
    {
    }

    int run()
    {
        if (!initialize()) {
            shutdown();
            return -1;
        }

        runLoop();
        shutdown();
        if (m_sdlRenderFailed) {
            return -1;
        }
        return 0;
    }

private:
    struct FrameState {
        double now = 0.0;
        float deltaTime = 0.0f;
        bool windowInactive = false;
        bool isPlaying = false;
        bool isPaused = false;
        bool navMeshBusy = false;
        bool runtimeFrameOk = true;
        bool playTransitionAccepted = true;
        SDL_WindowID sdlFocusedWindowId = 0;
    };

    bool initialize()
    {
        return initializeSdl();
    }

    bool initializeSdl()
    {
        if (!Loc::isLoaded()) {
            const std::filesystem::path localizationPath =
                std::filesystem::path("assets") / "editor" / "localization.yaml";
            if (!Loc::loadFromFile(localizationPath)) {
                RCBN_ERROR("Failed to load editor localization from "
                           << AssetPath::toStored(localizationPath));
            }
        }
        SdlGpuWindowConfig config;
        config.title = "Recubin Studio";
        config.width = 1600;
        config.height = 900;
        config.driver = m_options.gpuDriver.value_or(SdlGpuDriver::Auto);
        config.visible = !GuiAutomation::hiddenWindow();
        config.present = config.visible;
        config.createWindowOffscreen = !config.visible;
        std::string error;
        if (!m_sdlWindow.initialize(config, &error)) {
            RCBN_ERROR("SDL Studio window initialization failed: " << error);
            return false;
        }
        RCBN_LOG("Studio SDL GPU driver: " << m_sdlWindow.driverName());
        auto input = std::make_unique<SDLInputBackend>(m_sdlWindow.window());
        m_sdlInputBackend = input.get();
        m_user = std::make_shared<User>(std::move(input));
        m_user->setControlMode(User::ControlMode::Free);
        m_audio = std::make_unique<AudioService>();
        m_system = std::make_shared<System>();
        m_luau = std::make_unique<LuauEngine>();
        if (!m_audio->initialize()) {
            RCBN_ERROR("AudioService initialization failed.");
            return false;
        }
        m_sdlImGuiContext = ImGui::CreateContext();
        if (!m_sdlImGuiContext) {
            RCBN_ERROR("ImGui context creation failed for SDL Studio.");
            return false;
        }
        ImGui::SetCurrentContext(m_sdlImGuiContext);
        ImGuiIO& io = ImGui::GetIO();
        io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
        if (!GuiAutomation::hiddenWindow()) {
            io.ConfigFlags |= ImGuiConfigFlags_ViewportsEnable;
            io.ConfigDpiScaleViewports = true;
            io.ConfigViewportsNoDecoration = false;
        }
        io.ConfigDpiScaleFonts = true;
        if (GuiAutomation::enabled()) {
            io.IniFilename = nullptr;
            if (m_options.automationLayoutPath) {
                const auto path = AssetPath::toStored(*m_options.automationLayoutPath);
                ImGui::LoadIniSettingsFromDisk(path.c_str());
            }
        }
        ImGui::StyleColorsDark();
        initializeSdlFonts(io);
        if (!m_sdlImGui.initialize(*m_sdlImGuiContext, *m_sdlWindow.window(),
                                   *m_sdlWindow.device(), SDL_COLOR_FORMAT, error)) {
            RCBN_ERROR("SDL Studio ImGui initialization failed: " << error);
            return false;
        }
        m_sdlMainWindowId = SDL_GetWindowID(m_sdlWindow.window());
        m_sdlViewportRenderer = std::make_unique<SdlStudioViewportRenderer>(
            *m_sdlWindow.device(), m_sdlImGui, io.FontDefault, [this](GuiButton* button) {
                m_luau->onGuiButtonActivated(button);
            });
        Physics::s_touchCallback = [this](BaseCube* a, BaseCube* b) { m_luau->onTouched(a, b); };
        Physics::s_touchEndCallback = [this](BaseCube* a, BaseCube* b) { m_luau->onTouchEnded(a, b); };
        return initializeSceneAndEditor();
    }

    void initializeSdlFonts(ImGuiIO& io)
    {
        constexpr auto japaneseFont = "assets/fonts/MPLUS1p-Regular.ttf";
        constexpr auto codeFont = "assets/fonts/JetBrainsMono-Medium.ttf";
        constexpr auto iconFont = "assets/fonts/fa-solid-900.ttf";
        ImFont* uiFont = std::filesystem::exists(japaneseFont)
            ? io.Fonts->AddFontFromFileTTF(japaneseFont, 22.0f, nullptr,
                                           io.Fonts->GetGlyphRangesJapanese()) : nullptr;
        if (!uiFont) {
            RCBN_WARN("SDL Studio UI font unavailable: " << japaneseFont);
            uiFont = io.Fonts->AddFontDefault();
        }
        io.FontDefault = uiFont;
        if (std::filesystem::exists(iconFont)) {
            ImFontConfig config;
            config.MergeMode = true;
            config.PixelSnapH = true;
            config.DstFont = uiFont;
            static constexpr ImWchar iconRanges[]{ICON_MIN_FA, ICON_MAX_FA, 0};
            io.Fonts->AddFontFromFileTTF(iconFont, 18.0f, &config, iconRanges);
        } else {
            RCBN_WARN("SDL Studio icon font unavailable: " << iconFont);
        }
        if (std::filesystem::exists(codeFont)) {
            m_sdlCodeFont = io.Fonts->AddFontFromFileTTF(codeFont, 17.0f);
        }
        if (!m_sdlCodeFont) {
            RCBN_WARN("SDL Studio code font unavailable: " << codeFont);
            m_sdlCodeFont = uiFont;
        } else if (std::filesystem::exists(japaneseFont)) {
            ImFontConfig config;
            config.MergeMode = true;
            config.DstFont = m_sdlCodeFont;
            io.Fonts->AddFontFromFileTTF(japaneseFont, 17.0f, &config,
                                         io.Fonts->GetGlyphRangesJapanese());
        }
    }

    bool initializeSceneAndEditor()
    {
        const auto lastScenePath = m_settings.loadLastScenePath();
        updateWindowTitle(m_options.initialScenePath, false);
        // Studio 編集 bind は内部 FreeCamera の姿勢を User.Camera から上書きしない。
        auto bound = SceneRuntime::loadAndBind(
            m_options.initialScenePath, m_system, m_user, *m_luau, false);
        const auto metadata = bound.metadata;
        if (!installScene(std::move(bound), false)) {
            return false;
        }
        migrateLegacyLighting(m_system, m_workspace, m_workspaces);

        ImFont* codeFont = m_sdlCodeFont;
        auto editor = std::make_unique<EditorManager>(
            m_workspace.get(), m_user.get(), m_system.get(), m_options.autosaveRoot,
            codeFont, m_luau->runtimeFileSystem());
        m_editor = editor.get();
        m_editor->setSceneMetadata(metadata);
        m_editor->engineExePath = m_options.executablePath.string();
        m_editor->scenePath = m_options.initialScenePath;
        if (m_sdlViewportRenderer) {
            m_editor->setViewportSceneRenderer(m_sdlViewportRenderer.get());
            m_editor->setImagePreviewProvider(&m_sdlViewportRenderer->imagePreviewProvider());
            ImTextureRef logo;
            int logoWidth = 0;
            int logoHeight = 0;
            std::string logoError;
            if (m_sdlViewportRenderer->loadWelcomeLogo(logo, logoWidth, logoHeight, logoError)) {
                m_editor->welcomePanel->setLogoImage(logo, logoWidth, logoHeight);
            } else {
                m_editor->welcomePanel->setLogoImage(ImTextureRef{}, 0, 0);
                RCBN_WARN("SDL Studio welcome logo unavailable: " << logoError);
            }
        }
        m_editor->initializeAutosaveRecovery();
        m_settings.loadPanelVisibility(m_editor);
        m_settings.loadEditorPreferences(m_editor, m_user.get());
        restoreOpenSceneCamera();
        m_editor->refreshAssetRootDirectory();
        GuiAutomation::registerSaveAsHandler([this](const std::string& target, bool copyAssets) {
            return m_editor && m_editor->saveSceneAsForAutomation(target, copyAssets);
        });
        m_editor->initializeAutosaveRecovery();
        m_settings.loadPanelVisibility(m_editor);
        m_settings.loadEditorPreferences(m_editor, m_user.get());
        restoreOpenSceneCamera();
#if RCBN_ENABLE_PROCESS
        m_processCompilerPath = m_settings.loadProcessCompilerPath();
        m_editor->setProcessCompilerSelectionAction([this] {
            selectProcessCompiler(false);
        });
#endif
        m_editor->welcomePanel->lastScenePath = lastScenePath;

        m_editor->hierarchyPanel->onSwitchWorkspace = [this](Workspace* workspace) {
            switchWorkspace(workspace);
        };
        m_editor->hierarchyPanel->onOpenSecondaryViewport = [this](Workspace* workspace) {
            m_editor->openSecondaryViewport(workspace);
        };
        const char* lifecycleValidation = std::getenv("RECUBIN_VALIDATE_SDL_WINDOW_LIFECYCLE");
        if (GuiAutomation::enabled() && lifecycleValidation && std::string_view(lifecycleValidation) == "1") {
            m_editor->openSecondaryViewport(m_workspace.get());
        }
        m_editorOwner = std::move(editor);
        RCBN_LOG("Editor initialized.");

        m_lastFrame = currentTime();
        m_lastTitlePath = m_editor->scenePath;
        m_lastEditorInteraction = m_lastFrame;
        return true;
    }

    bool installScene(SceneRuntime::Bound bound, bool markDirty,
                      bool preserveCodeEditors = false)
    {
        if (!bound.workspace) {
            RCBN_ERROR("Scene binding did not provide a Workspace.");
            return false;
        }

        m_workspace = std::move(bound.workspace);
        m_workspaces = std::move(bound.workspaces);
        // Scene binding restores the saved gameplay mode. Editing always starts
        // with the internal FreeCamera, including the initial load before Editor exists.
        if (!m_editor || m_editor->isEditMode()) {
            m_user->setControlMode(User::ControlMode::Free);
        }
        m_luau->setRuntimeFileSystem(std::make_shared<RuntimeFileSystem>(
            m_system->EnableExternalFileAccess));
        if (m_editor) {
            m_editor->setRuntimeFileSystem(m_luau->runtimeFileSystem());
            m_editor->setSceneMetadata(bound.metadata);
            m_editor->setWorkspace(m_workspace.get(), preserveCodeEditors);
            if (markDirty) {
                m_editor->markDirty();
            }
        }
        m_workspace->initPhysics();
        return true;
    }

    void clearSceneForReplacement()
    {
        releaseEditorSceneReferences();
        releaseSceneRuntime();
    }

    void releaseEditorSceneReferences()
    {
        // Secondary viewports borrow their workspace and must close before it is replaced.
        m_editor->closeSecondaryViewports();
        // Undo や Clipboard が旧 Workspace の Instance を保持しないよう先に解放する。
        m_editor->hierarchyPanel->selectedInstance = nullptr;
        m_editor->m_history.clear();
        m_editor->clearClipboard();
        m_editor->animationPanel->endEditSession();
    }

    void releaseSceneRuntime()
    {
        if (m_processRuntime) m_processRuntime->stop();
        m_workspaces = SceneRuntime::collectWorkspaces(m_system);
        m_luau->cancelAllTasks();
        SceneRuntime::releaseTerrainStreamers(m_workspaces);
        for (auto& workspace : m_workspaces) {
            if (workspace && workspace->getPhysicsEngine()) {
                workspace->getPhysicsEngine()->clearCubes();
            }
        }
    }

    void saveOpenSceneCamera()
    {
        if (!m_editor || !m_user) {
            RCBN_ERROR("Cannot save scene camera: editor or User is unset");
            return;
        }
        m_settings.saveSceneCamera(m_editor->scenePath, m_user.get());
    }

    void restoreOpenSceneCamera()
    {
        if (!m_editor || !m_user) {
            RCBN_ERROR("Cannot restore scene camera: editor or User is unset");
            return;
        }
        // シーン別項目がある再オープンでは、保存済み CFrame と Workspace を戻す。
        const auto restoreResult = m_settings.restoreSceneCamera(
            m_editor->scenePath, m_user.get());
        if (restoreResult.foundEntry) {
            // 保存 CFrame が壊れているときは、復元できた Workspace を残し、
            // 姿勢だけ Preferences.Camera か Camera 既定へ落とす。
            if (!restoreResult.restoredCFrame) {
                m_settings.applyFirstOpenCameraFallback(m_user.get(), false);
            }
        } else {
            m_settings.applyFirstOpenCameraFallback(m_user.get(), true);
            if (!m_editor->scenePath.empty()) {
                m_settings.saveSceneCamera(m_editor->scenePath, m_user.get());
            }
        }
        // CFrame 復元のあと、トグルがオンならシーン Camera の速度だけを載せる。
        m_user->copySceneCameraSpeedsToFreeCameraIfEnabled();
    }

    bool loadPendingScene()
    {
        if (!m_editor || !m_editor->pendingScene.active || !m_editor->isEditMode()) {
            return true;
        }

        const auto request = m_editor->pendingScene;
        const bool isNewScene = request.kind == EditorManager::PendingSceneKind::New;
        const std::string path = isNewScene ? std::string() : request.sourcePath;
        auto staged = SceneRuntime::stageSceneLoad(path, m_system, m_user);
        if (!staged) {
            m_editor->showSceneLoadError(
                staged.message.empty() ? "Scene could not be loaded" : staged.message);
            m_editor->pendingScene = {};
            return false;
        }

        m_editor->pendingScene = {};
        m_editor->endAutosaveSessionNormally();
        saveOpenSceneCamera();
        clearSceneForReplacement();
        // Studio 編集 bind は内部 FreeCamera の姿勢を保持する。
        if (!installScene(SceneRuntime::commitAndBind(
                std::move(staged), m_system, m_user, *m_luau, false), false)) {
            return false;
        }
        if (!request.preserveWelcome && m_editor->welcomePanel) {
            m_editor->welcomePanel->isOpen = false;
        }
        m_editor->scenePath = request.logicalPath;
        restoreOpenSceneCamera();
        m_editor->refreshAssetRootDirectory();
        m_editor->beginAutosaveSession();
        if (request.markDirty) {
            m_editor->markDirty();
        }
        m_editor->evaluateSceneMigration();
        SceneRuntime::applyAppIcon(m_sdlWindow.window(), m_system.get());
        return true;
    }

    void switchWorkspace(Workspace* workspace)
    {
        if (!workspace || workspace == m_workspace.get()) {
            return;
        }
        m_workspaces = SceneRuntime::collectWorkspaces(m_system);
        const bool playing = SystemState::get().isPlaying;
        if (playing && m_user->character && !m_user->moveCharacterToWorkspace(*workspace)) {
            return;
        }
        bindWorkspace(*workspace, playing, false);
        if (playing) {
            m_user->followCharacterCameraWorkspace();
        }
    }

    void restorePlaySnapshot()
    {
        m_audio->stopAllSounds();
        m_user->despawnCharacter();
        clearSceneForReplacement();
        // Play 停止のスナップショット復元でも内部 FreeCamera の姿勢を保持する。
        installScene(
            SceneRuntime::loadAndBind(SNAPSHOT_PATH, m_system, m_user, *m_luau, false),
            m_snapshotDirty);
        m_editor->setSceneMetadata(m_originalSceneMetadata);
        m_user->copySceneCameraSpeedsToFreeCameraIfEnabled();
    }

    void runLoop()
    {
        while (tickFrame() != FrameResult::Exit) {
        }
        std::cout << "[DEBUG] Main loop ended.\n";
    }

    enum class FrameResult { Continue, Skip, Exit };

    FrameResult tickFrame()
    {
        FrameState frame;
        if (!beginFrame(frame)) {
            return FrameResult::Exit;
        }

        updatePlayTransition(frame);
        if (m_editor->isEditMode()) {
            m_editor->updateAutosave();
        }
        if (!loadPendingScene()) {
            return FrameResult::Skip;
        }
        refreshSceneTitle();
        updateSimulation(frame);

        if (updateInput(frame)) {
            return FrameResult::Exit;
        }
        updateHumanoids(frame);
        if (!cycleWorkspace(frame)) {
            return FrameResult::Skip;
        }
        updateWorkspaceEffects(frame);
        renderFrame();
        recordEditorInteraction(frame);
        return FrameResult::Continue;
    }

    bool beginFrame(FrameState& frame)
    {
        {
            if (m_sdlRenderFailed || m_sdlAutomationDone) {
                return false;
            }
            if (m_user && m_user->isRotatingCamera()) {
                double anchorX = 0.0;
                double anchorY = 0.0;
                m_user->getRotationAnchor(anchorX, anchorY);
                m_sdlImGui.setUiMouseAnchorLock(true, static_cast<float>(anchorX),
                                                static_cast<float>(anchorY));
            } else {
                m_sdlImGui.setUiMouseAnchorLock(false, 0.0f, 0.0f);
            }
            SDL_Event event;
            while (SDL_PollEvent(&event)) {
                m_sdlImGui.processEvent(event);
#ifdef RCBN_ENABLE_CRASH_TEST
                if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat &&
                    event.key.windowID == m_sdlMainWindowId && event.key.key == SDLK_F12) {
                    std::cerr << "F12 crash test: aborting Studio" << std::endl;
                    std::abort();
                }
#endif
                if (event.type == SDL_EVENT_QUIT ||
                    (event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED &&
                     event.window.windowID == m_sdlMainWindowId)) {
                    m_sdlShouldClose = true;
                }
                if (event.type == SDL_EVENT_WINDOW_FOCUS_GAINED) {
                    if (SDL_Window* focused = SDL_GetWindowFromID(event.window.windowID);
                        focused && m_sdlImGui.ownsWindow(focused)) {
                        if (!m_sdlInputBackend->setWindow(focused)) {
                            m_sdlRenderFailed = true;
                            return false;
                        }
                    }
                }
                SDLInputBackend::processEvent(event);
            }
            auto* focused = SDL_GetKeyboardFocus();
            if (!m_sdlImGui.ownsWindow(focused)) {
                focused = nullptr;
            }
            if (!m_sdlInputBackend->setWindow(focused)) {
                m_sdlRenderFailed = true;
                return false;
            }
            if (m_editor->consumeConfirmedClose()) {
                return false;
            }
            if (m_sdlShouldClose && checkExit()) {
                return false;
            }
            frame.windowInactive = !focused || (SDL_GetWindowFlags(focused) & SDL_WINDOW_MINIMIZED);
            frame.sdlFocusedWindowId = focused ? SDL_GetWindowID(focused) : 0;
            frame.now = currentTime();
            frame.deltaTime = static_cast<float>(std::clamp(frame.now - m_lastFrame, 0.0, 0.25));
            m_lastFrame = frame.now;
            pollNetworkClientCleanup(frame.now);
            auto& state = SystemState::get();
            state.deltaTime = frame.deltaTime;
            m_luau->pollPathfindingRequests();
            frame.navMeshBusy = PathfindingService::IsBuildActive();
            frame.isPlaying = state.isPlaying = !m_editor->isEditMode();
            frame.isPaused = state.isPaused = m_editor->isPauseMode();
            state.inputState = frame.isPlaying ? InputState::Gameplay : InputState::Editor;
            return true;
        }
        return false;
    }

    double currentTime() const
    {
        return static_cast<double>(SDL_GetTicks()) / 1000.0;
    }

    void updateWindowTitle(const std::string& path, bool dirty)
    {
        const auto title = studioWindowTitle(path, dirty);
        if (!SDL_SetWindowTitle(m_sdlWindow.window(), title.c_str())) {
            RCBN_WARN("Could not set SDL Studio window title: " << SDL_GetError());
        }
    }

    bool checkExit()
    {
        if (m_editor->exitWithoutSavingRequested()) {
            return true;
        }
        if (!m_editor->prepareForExit()) {
            m_sdlShouldClose = false;
            return false;
        }
        if (m_editor->isDirty()) {
            m_editor->requestSaveDialog();
        } else if (m_editor->hasDirtyCodeEditors()) {
            m_editor->requestCodeEditorSaveDialog();
        } else {
            return true;
        }
        m_sdlShouldClose = false;
        return false;
    }

    void refreshSceneTitle()
    {
        const bool dirty = m_editor->isDirty();
        const auto& path = m_editor->scenePath;
        if (dirty == m_lastDirty && path == m_lastTitlePath) {
            return;
        }
        updateWindowTitle(path, dirty);
        if (path != m_lastTitlePath && !path.empty()) {
            m_settings.saveLastScenePath(path);
            saveOpenSceneCamera();
        }
        m_lastDirty = dirty;
        m_lastTitlePath = path;
    }

    void updateSimulation(FrameState& frame)
    {
        frame.runtimeFrameOk = frame.playTransitionAccepted;
        if (frame.isPlaying && frame.runtimeFrameOk) {
            syncCharacterWorkspace();
        }
        updateLocalServer(frame);
        updateRuntime(frame);
        if (!frame.isPlaying && m_workspace) {
            // Play 中は Physics が Model の原点を同期する。
            Model::syncPivotsToPrimaryCube(m_workspace->getRenderModels());
        }
        frame.navMeshBusy = PathfindingService::IsBuildActive();
    }

    bool updateInput(const FrameState& frame)
    {
        if (!frame.runtimeFrameOk) {
            return false;
        }
        auto& state = SystemState::get();
        const auto* viewport = GetFocusedViewport();
        state.viewportFocused = !frame.windowInactive && viewport &&
            viewport == m_editor->viewportPanel.get() && viewport->isOpen;
        if (state.viewportFocused) {
            const auto focusedHandle = reinterpret_cast<void*>(static_cast<std::uintptr_t>(frame.sdlFocusedWindowId));
            state.viewportFocused = viewport->platformHandle() == focusedHandle;
        }
        state.viewportHovered = m_editor->viewportPanel && m_editor->viewportPanel->isHoveringViewport;
        if (!frame.navMeshBusy) {
            FrameProfiler::Scope processInput("main.processInput");
            m_user->processInput(
                m_workspace->getPhysicsEngine(), frame.deltaTime,
                state.viewportFocused, state.viewportHovered,
                state.inputState == InputState::Gameplay, ImGui::GetIO().WantTextInput);
        }
        return m_user->consumeExitRequest() && checkExit();
    }

    void updateHumanoids(const FrameState& frame)
    {
        // processInput 内のアニメーションより後に、NPC を含む全 Humanoid を更新する。
        if (frame.isPlaying && frame.runtimeFrameOk && !frame.isPaused && !frame.navMeshBusy) {
            FrameProfiler::Scope humanoids("main.humanoids");
            Humanoid::updateAll(m_workspace->getRenderHumanoids(),
                frame.deltaTime, m_workspace->getPhysicsEngine());
        }
    }

    void syncCharacterWorkspace()
    {
        auto* workspace = m_user->getCharacterWorkspace();
        if (workspace && workspace != m_workspace.get()) {
            bindWorkspace(*workspace, true, true);
        }
        m_user->followCharacterCameraWorkspace();
    }

    bool cycleWorkspace(const FrameState& frame)
    {
        if (frame.navMeshBusy || !frame.runtimeFrameOk ||
            !m_user->consumeWorkspaceSwitchRequest() || !frame.isPlaying) {
            return true;
        }

        m_workspaces = SceneRuntime::collectWorkspaces(m_system);
        if (m_workspaces.size() <= 1) {
            return true;
        }

        auto next = std::ranges::find(m_workspaces, m_workspace);
        if (next == m_workspaces.end() || ++next == m_workspaces.end()) {
            next = m_workspaces.begin();
        }
        if (*next != m_workspace) {
            if (m_user->character && !m_user->moveCharacterToWorkspace(**next)) {
                return false;
            }
            bindWorkspace(**next, true, true);
            m_user->followCharacterCameraWorkspace();
        }
        return true;
    }

    void bindWorkspace(Workspace& workspace, bool initializePhysics, bool updateReplication)
    {
        m_workspace = std::static_pointer_cast<Workspace>(workspace.shared_from_this());
        if (initializePhysics && !m_workspace->getPhysicsEngine()) {
            m_workspace->initPhysics();
        }
        if (updateReplication && m_replication) {
            m_replication->setWorkspace(m_workspace);
        }
        m_luau->setGlobalInstance("workspace", m_workspace);
        m_luau->setWorkspace(m_workspace);
        m_editor->setWorkspace(m_workspace.get());
    }

    void updateWorkspaceEffects(const FrameState& frame)
    {
        if (!frame.runtimeFrameOk || frame.navMeshBusy) {
            return;
        }
        {
            FrameProfiler::Scope terrains("main.terrains");
            Vector3 center = m_user->cpos;
            if (m_user->humanoid) {
                if (auto root = m_user->humanoid->getRootPart()) {
                    center = root->getWorldCFrame().Position;
                }
            }
            SceneRuntime::updateTerrains(m_workspace.get(), center);
        }
        {
            // ParticleEmitter より先に風と発生源位置を反映する。
            FrameProfiler::Scope weather("main.weather");
            Weather::updateAll(m_workspace.get(), m_workspace->getRenderWeathers(),
                frame.deltaTime, m_user->getCameraCFrame().Position);
        }
        {
            FrameProfiler::Scope particles("main.particles");
            ParticleEmitter::updateAll(m_workspace->getRenderParticleEmitters(), frame.deltaTime);
        }
    }

    void recordEditorInteraction(const FrameState& frame)
    {
        m_lastEditorInteraction = frame.now;
    }


    void updateRuntime(FrameState& frame)
    {
        if (frame.isPlaying && m_processRuntime && m_processRuntime->isRunning()) {
            if (!m_processRuntime->pump(frame.deltaTime) && m_processRuntime->hasFatalError()) {
                RCBN_ERROR("Process runtime stopped: " << m_processRuntime->lastError());
                returnToEdit();
                frame.runtimeFrameOk = false;
            }
        }
        if (!frame.isPlaying || !frame.runtimeFrameOk || frame.isPaused ||
            frame.navMeshBusy) {
            return;
        }

        FrameProfiler::get().beginSection("luau");
        m_luau->resetFrameSafetyCounters();
        for (auto& [name, child] : m_system->getChildren()) {
            if (!child->IsA("Workspace")) {
                continue;
            }

            auto* workspace = static_cast<Workspace*>(child.get());
            if (!workspace->getPhysicsEngine()) {
                workspace->initPhysics();
            }
            m_luau->executeWorkspaceScripts(*workspace);
            if (PathfindingService::IsBuildActive()) {
                frame.navMeshBusy = true;
                break;
            }

            FrameProfiler::get().endSection("luau");
            FrameProfiler::get().beginSection("physics");
            workspace->getPhysicsEngine()->update(*workspace, frame.deltaTime);
            FrameProfiler::get().endSection("physics");
            FrameProfiler::get().beginSection("luau");
        }

        if (!frame.navMeshBusy) {
            m_luau->executeSystemScripts();
            if (!PathfindingService::IsBuildActive()) {
                m_luau->fireHeartbeat(frame.deltaTime);
                m_luau->update(frame.deltaTime);
            } else {
                frame.navMeshBusy = true;
            }
        }
        syncCharacterWorkspace();
        FrameProfiler::get().endSection("luau");

        if (m_luau->consumeSafetyHaltRequest()) {
            // Stopボタン(EditorManager.cpp)と同じ状態遷移
            m_editor->mode = EditorMode::Edit;
            m_user->setControlMode(User::ControlMode::Free);
            RCBN_LOG("[INFO] Stopped due to safety limit breach. Switched to Free Camera mode.");
        }
    }


    struct ManagedClient {
        std::unique_ptr<IChildProcess> process;
        std::filesystem::path logPath;
        bool exitReported = false;
    };

    static constexpr const char* SNAPSHOT_PATH = "assets/scenes/_snapshot.rcbn";

    void updatePlayTransition(FrameState& frame)
    {
        if (frame.isPlaying && !m_wasPlaying) {
            // A dirty scene must be explicitly handled before any runtime or
            // Process state is started.  The modal result is consumed on a
            // later frame so the ImGui dialog can render without blocking the
            // engine loop.
            const auto decision = m_editor->takePlaySaveDecision();
            if (m_editor->isDirty() && !decision) {
                if (!m_editor->isPlaySaveConfirmationPending()) {
                    m_editor->requestPlaySaveConfirmation();
                }
                frame.playTransitionAccepted = false;
            } else if (decision && !*decision) {
                returnToEdit();
                frame.playTransitionAccepted = false;
            } else {
                frame.playTransitionAccepted = startPlay();
            }
        } else if (!frame.isPlaying) {
            if (m_editor->isPlaySaveConfirmationPending()) {
                m_editor->cancelPlaySaveConfirmation();
            }
            if (m_wasPlaying) {
                stopPlay();
            }
        }
        m_wasPlaying = frame.isPlaying && frame.playTransitionAccepted;
    }

    void returnToEdit()
    {
        m_editor->mode = EditorMode::Edit;
        m_user->setControlMode(User::ControlMode::Free);
        SystemState::get().isPlaying = false;
        SystemState::get().inputState = InputState::Editor;
    }

    bool startPlay()
    {
        const auto mode = m_editor->activePlayMode();
        const auto spawnPosition = mode == EditorPlayMode::PlayHere
            ? std::optional<Vector3>(m_user->getCameraCFrame().Position)
            : std::nullopt;
        if (mode == EditorPlayMode::LocalServer && !m_system->UseNetwork) {
            m_editor->showLocalServerNetworkRequiredError();
            returnToEdit();
            return false;
        }

        savePlaySnapshot();
        if (mode == EditorPlayMode::LocalServer && !startLocalServer()) {
            beginNetworkClientCleanup();
            clearEditorNetwork();
            restoreObserverBinding();
            restorePlaySnapshot();
            returnToEdit();
            saveOpenSceneCamera();
            return false;
        }

        if (!startProcessRuntime()) {
            beginNetworkClientCleanup();
            clearEditorNetwork();
            restorePlaySnapshot();
            returnToEdit();
            saveOpenSceneCamera();
            return false;
        }

        // LocalServer の NetworkRole では LocalScript が除外される。
        for (auto& [name, child] : m_system->getChildren()) {
            if (child->IsA("Workspace")) {
                m_luau->executeWorkspaceScripts(*static_cast<Workspace*>(child.get()));
            }
        }
        m_luau->executeSystemScripts();

        if (mode != EditorPlayMode::LocalServer) {
            // CharacterAdded からも Play Here の初期位置を参照できるようにする。
            if (m_system->AutoSpawnPlayerCharacter) {
                m_user->spawnCharacter(m_system.get(), m_workspace.get(), spawnPosition);
            }
            m_audio->playAutoPlaySounds();
            if (m_user->character) {
                m_workspace->addChild(m_user->character);
            }
        }
        m_user->followCharacterCameraWorkspace();
        return true;
    }

    void savePlaySnapshot()
    {
        m_editor->captureCodeEditorTargets();
        // Play 開始時に Inventory の実体から Slots を再構築し、System Script も再実行可能にする。
        m_user->syncToolsFromInventory();
        m_luau->resetSystemScripts();
        m_snapshotDirty = m_editor->isDirty();
        m_originalSceneMetadata = m_editor->sceneMetadata();
        // 編集中のプレビュー姿勢をスナップショットに焼き込まない。
        if (m_editor->animationPanel) {
            m_editor->animationPanel->endEditSession();
        }
        m_editor->flushAutosaveRecovery();
        SceneLoader::SceneDocumentMetadata snapshotMetadata = m_editor->sceneMetadata();
        if (!m_editor->assetRootDirectory().empty()) {
            const auto snapshotDirectory = std::filesystem::absolute(
                std::filesystem::path(SNAPSHOT_PATH)).parent_path();
            const auto relative = AssetPath::relativeTo(
                m_editor->assetRootDirectory(), snapshotDirectory);
            if (relative) snapshotMetadata.assetRoot = *relative;
        }
        SceneLoader::saveSceneResult(m_system.get(), SNAPSHOT_PATH, snapshotMetadata);
        SceneLoader::resolveConstraintRefs(m_system.get());

        for (auto& [name, child] : m_system->getChildren()) {
            if (child->IsA("Workspace")) {
                auto& workspace = static_cast<Workspace&>(*child);
                if (!workspace.getPhysicsEngine()) {
                    workspace.initPhysics();
                }
            }
        }
    }

    void stopPlay()
    {
        if (m_processRuntime) m_processRuntime->stop();
        if (m_editor->activePlayMode() == EditorPlayMode::LocalServer) {
            beginNetworkClientCleanup();
            clearEditorNetwork();
        }
        restorePlaySnapshot();
        saveOpenSceneCamera();
    }

    bool selectProcessCompiler(bool reportCancellation)
    {
        const std::string selected = getPlatform().openFileDialog(
            {{Loc::t(Loc::LocKey::ProcessCompilerFileFilter), "*.exe"}});
        if (selected.empty()) {
            if (reportCancellation) {
                m_editor->showPlayStartError(
                    Loc::t(Loc::LocKey::ProcessCompilerRequired));
            }
            return false;
        }
        const std::filesystem::path selectedPath = AssetPath::fromStored(selected);
        if (!ProcessBuilder::compilerKindForPath(selectedPath)) {
            m_editor->showPlayStartError(
                Loc::t(Loc::LocKey::ProcessCompilerUnsupported));
            return false;
        }
        m_processCompilerPath = AssetPath::toStored(selectedPath);
        m_settings.saveProcessCompilerPath(m_processCompilerPath);
        return true;
    }

    bool startProcessRuntime()
    {
#if !RCBN_ENABLE_PROCESS
        return true;
#else
        std::vector<std::shared_ptr<Process>> processes;
        collectProcessInstances(m_system, processes);
        const bool hasEnabledProcess = std::any_of(processes.begin(), processes.end(),
            [](const auto& process) { return process && process->Enabled; });
        if (!hasEnabledProcess) return true;
        if (m_system->UseNetwork) {
            m_editor->showPlayStartError(Loc::t(Loc::LocKey::ProcessNetworkUnavailable));
            return false;
        }
        if (!m_system->EnableExecutingProcess) {
            m_editor->showPlayStartError(Loc::t(Loc::LocKey::ProcessExecutionDisabled));
            return false;
        }
        bool compilerRequired = false;
        for (const auto& process : processes) {
            if (!process || !process->Enabled) {
                continue;
            }
            if (process->DllPath.empty() || process->Path.empty()) {
                const std::string missing = process->Path.empty() ? "ContentPath" : "DllPath";
                m_editor->showPlayStartError(std::string(Loc::t(Loc::LocKey::ProcessMissingPathPrefix)) +
                    process->getFullPath() + Loc::t(Loc::LocKey::ProcessMissingPathMiddle) +
                    missing + Loc::t(Loc::LocKey::ProcessMissingPathSuffix));
                return false;
            }
            std::error_code timestampError;
            const auto dll = AssetPath::resolveAgainst(process->DllPath,
                                                       AssetPath::sceneAssetBaseDirectory());
            const auto source = AssetPath::resolveAgainst(process->Path,
                                                          AssetPath::sceneAssetBaseDirectory());
            if (!std::filesystem::is_regular_file(dll, timestampError) || timestampError) {
                compilerRequired = true;
                break;
            }
            const auto dllTime = std::filesystem::last_write_time(dll, timestampError);
            const auto sourceTime = std::filesystem::last_write_time(source, timestampError);
            if (timestampError || !std::filesystem::is_regular_file(source, timestampError) ||
                timestampError || sourceTime > dllTime) {
                compilerRequired = true;
                break;
            }
        }
        if (compilerRequired && m_processCompilerPath.empty()) {
            if (!selectProcessCompiler(true)) return false;
        }
        const auto executableDirectory =
            std::filesystem::absolute(m_options.executablePath).parent_path();
        const auto packagedSdk = executableDirectory / "sdk" / "include";
        const auto sourceSdk = std::filesystem::current_path() / "app" / "include";
        const auto sdkDirectory = std::filesystem::is_directory(packagedSdk)
            ? packagedSdk : sourceSdk;
        const auto publicHeader = sdkDirectory / "recubin.h";
        const auto processHeader = sdkDirectory / "recubin_process.h";
        const auto apiHeader = sdkDirectory / "recubin_process_api.h";
        if (!std::filesystem::is_regular_file(publicHeader) ||
            !std::filesystem::is_regular_file(processHeader) ||
            !std::filesystem::is_regular_file(apiHeader)) {
            RCBN_ERROR("Process SDK headers are unavailable near the Studio executable or source tree.");
            m_editor->showPlayStartError(Loc::t(Loc::LocKey::ProcessSdkUnavailable));
            return false;
        }
        std::vector<std::filesystem::path> sdkHeaders;
        std::error_code sdkScanError;
        std::filesystem::recursive_directory_iterator sdkIterator(
            sdkDirectory, std::filesystem::directory_options::skip_permission_denied,
            sdkScanError);
        const std::filesystem::recursive_directory_iterator sdkEnd;
        while (!sdkScanError && sdkIterator != sdkEnd) {
            if (sdkIterator->is_regular_file(sdkScanError)) {
                const std::string extension = sdkIterator->path().extension().string();
                if (extension == ".h" || extension == ".hpp" ||
                    extension == ".inl" || extension == ".tpp") {
                    sdkHeaders.push_back(sdkIterator->path());
                }
            }
            sdkIterator.increment(sdkScanError);
        }
        if (sdkScanError) {
            RCBN_ERROR("Failed to enumerate Process SDK headers under "
                << AssetPath::toStored(sdkDirectory) << ": " << sdkScanError.message());
            m_editor->showPlayStartError(Loc::t(Loc::LocKey::ProcessSdkUnavailable));
            return false;
        }
        std::sort(sdkHeaders.begin(), sdkHeaders.end());
        if (!m_processBridge) m_processBridge =
            std::make_unique<ProcessInstanceBridge>(m_system);
        if (!m_processRuntime) m_processRuntime = std::make_unique<ProcessRuntimeManager>();
        ProcessRuntimeManager::Config config;
        config.assetBase = AssetPath::sceneAssetBaseDirectory();
        config.sdkHeaders = std::move(sdkHeaders);
        config.includeDirectories = {sdkDirectory, executableDirectory};
        config.compilerPath = AssetPath::fromStored(m_processCompilerPath);
        config.watchdogTimeout = std::chrono::milliseconds(
            static_cast<int64_t>(m_system->ProcessWatchdogTimeoutSeconds * 1000.0f));
        config.instanceCallbacks = m_processBridge->callbacks();
        config.reportError = [](const std::string& message) { RCBN_ERROR("Process: " << message); };
        config.requestEngineStop = [this] { m_sdlShouldClose = true; };
        if (!m_processRuntime->prepare(processes, *m_system, config) ||
            !m_processRuntime->start()) {
            RCBN_ERROR("Process runtime failed: " << m_processRuntime->lastError());
            m_editor->showPlayStartError(
                std::string(Loc::t(Loc::LocKey::ProcessStartFailed)) +
                m_processRuntime->lastError());
            m_processRuntime->stop();
            return false;
        }
        return true;
#endif
    }

    bool startLocalServer()
    {
        std::error_code error;
        const auto studioPath = std::filesystem::absolute(m_options.executablePath, error);
        if (error || studioPath.empty()) {
            m_editor->showPlayStartError("Failed to resolve the editor executable path.");
            return false;
        }
#ifdef _WIN32
        const auto enginePath = studioPath.parent_path() / "RecubinEngine.exe";
#else
        const auto enginePath = studioPath.parent_path() / "RecubinEngine";
#endif
        if (!std::filesystem::is_regular_file(enginePath, error) || error) {
            m_editor->showPlayStartError("RecubinEngine was not found next to the editor executable.");
            return false;
        }
        const auto workingDirectory = std::filesystem::current_path(error);
        if (error) {
            m_editor->showPlayStartError("Failed to resolve the project working directory.");
            return false;
        }
        const auto sessionId = std::chrono::steady_clock::now().time_since_epoch().count();
        const auto logDirectory = std::filesystem::temp_directory_path(error) /
            "RecubinStudio" / ("local-server-" + std::to_string(sessionId));
        if (!error) {
            std::filesystem::create_directories(logDirectory, error);
        }
        if (error) {
            m_editor->showPlayStartError("Failed to create the client log directory.");
            return false;
        }
        auto& network = NetworkManager::get();
        if (!network.startHost(0, false)) {
            m_editor->showPlayStartError("Failed to start the local direct server.");
            return false;
        }

        bindLocalServer();
        const auto port = network.getListenPort();
        const int clientCount = std::clamp(m_editor->networkClientCount(), 1, 8);
        m_editor->setNetworkClientStatus(0, clientCount);
        for (int index = 1; index <= clientCount; ++index) {
            const std::string clientName = "Client " + std::to_string(index);
            const auto logPath = logDirectory / ("client-" + std::to_string(index) + ".log");
            ChildProcessLaunchOptions options;
            options.executable = enginePath.string();
            options.arguments = {
                "--scene", SNAPSHOT_PATH,
                "--direct-connect", "127.0.0.1:" + std::to_string(port),
                "--listen-port", "0",
                "--window-title", clientName,
                "--editor-test"
            };
            options.arguments.insert(options.arguments.end() - 1,
                {"--gpu-driver", sdlGpuDriverArgument(
                    m_options.gpuDriver.value_or(SdlGpuDriver::Auto))});
            options.workingDirectory = workingDirectory.string();
            options.outputLogPath = logPath.string();
            auto process = getPlatform().launchChildProcess(options);
            if (!process) {
                m_editor->showPlayStartError("Failed to launch " + clientName + ".");
                return false;
            }
            m_networkClients.push_back({std::move(process), logPath});
        }
        return true;
    }

    void bindLocalServer()
    {
        m_user->setControlMode(User::ControlMode::Free);
        m_user->despawnCharacter();
        if (auto parent = m_user->Parent.lock()) {
            parent->removeChild(m_user->Name);
        }
        m_luau->clearGlobalInstance("User");

        auto& network = NetworkManager::get();
        if (auto it = m_system->children.find("ChatService"); it != m_system->children.end()) {
            m_chat = std::dynamic_pointer_cast<ChatService>(it->second);
        }
        if (m_chat) {
            m_chat->onSendRequested = [](const std::string& text) {
                NetworkManager::get().sendChatMessage(text);
            };
        if (m_sdlViewportRenderer) {
            m_sdlViewportRenderer->setChatService(m_chat.get());
        }
        }
        m_replication = std::make_unique<ReplicationManager>(m_workspace, m_user, m_system.get());
        network.onGameMessage = [this](uint8_t type, const uint8_t* payload, size_t len, PeerId senderId) {
            if (m_replication) {
                m_replication->onGameMessage(type, payload, len, senderId);
            }
        };
        network.onChatMessage = [this](PeerId senderId, const std::string& text) {
            RCBN_LOG("[Chat][Peer " << senderId << "] " << text);
            if (m_chat) {
                m_chat->receiveMessage(senderId, text);
                m_luau->fireChatMessage(m_chat.get(), senderId, text);
            }
        };
        network.onRoleChanged = [this](NetworkRole oldRole, NetworkRole newRole) {
            RCBN_LOG("NetworkManager: role changed " << NetworkManager::roleToString(oldRole)
                     << " -> " << NetworkManager::roleToString(newRole));
            m_luau->fireNetworkRoleChanged(oldRole, newRole);
            if (m_replication) {
                m_replication->onNetworkRoleChanged(oldRole, newRole);
            }
        };
    }

    void restoreObserverBinding()
    {
        for (auto& [name, child] : m_system->getChildren()) {
            if (child && child->IsA("Users")) {
                if (m_user->Parent.expired()) {
                    child->addChild(m_user);
                }
                break;
            }
        }
        m_luau->setGlobalInstance("User", m_user);
        m_user->setControlMode(User::ControlMode::Free);
    }

    void updateLocalServer(FrameState& frame)
    {
        if (!frame.isPlaying || !frame.playTransitionAccepted ||
            m_editor->activePlayMode() != EditorPlayMode::LocalServer) {
            return;
        }

        auto& network = NetworkManager::get();
        m_user->setControlMode(User::ControlMode::Free);
        network.update(frame.deltaTime);
        const auto& roster = network.getRoster();
        const auto connectedPlayers = std::ranges::count_if(roster, [](const PeerInfo& peer) {
            return peer.isPlayer;
        });
        m_editor->setNetworkClientStatus(
            static_cast<int>(connectedPlayers), std::clamp(m_editor->networkClientCount(), 1, 8));
        for (auto& client : m_networkClients) {
            if (client.exitReported || client.process->isRunning()) {
                continue;
            }
            const auto exitCode = client.process->exitCode();
            RCBN_LOG("[Network Test] Client exited"
                     << (exitCode ? " with code " + std::to_string(*exitCode) : std::string())
                     << ". Log: " << client.logPath.string());
            client.exitReported = true;
        }

        if (!network.isActive() || network.getConnectionState() == ConnectionState::Failed) {
            m_editor->showPlayStartError(std::string("Local server failed: ") +
                NetworkManager::connectionErrorToString(network.getConnectionError()));
            returnToEdit();
            frame.runtimeFrameOk = false;
            return;
        }

        if (!frame.navMeshBusy && m_replication) {
            m_replication->update(frame.deltaTime, m_workspace->getPhysicsEngine());
            if (m_replication->hasFatalIdentityError()) {
                m_editor->showPlayStartError("Local server replication failed.");
                returnToEdit();
                frame.runtimeFrameOk = false;
            }
        }
    }

    void clearEditorNetwork()
    {
        auto& network = NetworkManager::get();
        network.onRoleChanged = nullptr;
        network.onGameMessage = nullptr;
        network.onChatMessage = nullptr;
        if (m_chat) {
            m_chat->onSendRequested = nullptr;
        }
        if (m_sdlViewportRenderer) {
            m_sdlViewportRenderer->setChatService(nullptr);
        }
        m_chat.reset();
        m_replication.reset();
        network.shutdown();
        m_editor->setNetworkClientStatus(0, 0);
    }

    void requestNetworkClientsClose()
    {
        for (auto& client : m_networkClients) {
            if (client.process->isRunning()) {
                client.process->requestClose();
            }
        }
    }

    void beginNetworkClientCleanup()
    {
        if (m_networkClients.empty()) {
            return;
        }
        requestNetworkClientsClose();
        m_networkCleanupDeadline = currentTime() + 2.0;
        m_editor->setExternalPlayCleanup(true);
    }

    void pollNetworkClientCleanup(double now)
    {
        if (!m_networkCleanupDeadline) {
            return;
        }
        bool allStopped = true;
        for (auto& client : m_networkClients) {
            if (client.process->isRunning()) {
                allStopped = false;
                if (now >= *m_networkCleanupDeadline) {
                    client.process->terminate();
                }
            }
        }
        if (allStopped) {
            finishNetworkClientCleanup();
        }
    }

    void finishNetworkClientCleanup()
    {
        m_networkClients.clear();
        m_networkCleanupDeadline.reset();
        m_editor->setExternalPlayCleanup(false);
    }

    void stopLocalServerForExit()
    {
        requestNetworkClientsClose();
        // 子プロセスに通常終了の猶予を与えてから、残っているものだけを終了する。
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        const auto clientRunning = [](const ManagedClient& client) {
            return client.process->isRunning();
        };
        while (std::chrono::steady_clock::now() < deadline &&
               std::ranges::any_of(m_networkClients, clientRunning)) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        for (auto& client : m_networkClients) {
            if (client.process->isRunning()) {
                client.process->terminate();
            }
        }
        finishNetworkClientCleanup();
        clearEditorNetwork();
    }


    bool ensureSdlColorTarget(unsigned width, unsigned height, std::string& error)
    {
        if (m_sdlColorTarget && width == m_sdlColorWidth && height == m_sdlColorHeight) {
            return true;
        }
        SDL_GPUTextureCreateInfo info{};
        info.type = SDL_GPU_TEXTURETYPE_2D;
        info.format = SDL_COLOR_FORMAT;
        info.width = width;
        info.height = height;
        info.layer_count_or_depth = 1;
        info.num_levels = 1;
        info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
        SDL_GPUDevice* device = m_sdlWindow.device();
        auto* target = SDL_CreateGPUTexture(device, &info);
        if (!target) {
            error = std::string("offscreen target creation failed: ") + SDL_GetError();
            return false;
        }
        if (m_sdlColorTarget) {
            SDL_ReleaseGPUTexture(device, m_sdlColorTarget);
        }
        m_sdlColorTarget = target;
        m_sdlColorWidth = width;
        m_sdlColorHeight = height;
        return true;
    }

    bool renderSdlFrame(std::string& error)
    {
        const bool hidden = GuiAutomation::hiddenWindow();
        if (!hidden) {
            applySdlVSync();
        }
        auto frame = m_sdlWindow.beginFrame(&error);
        if (!frame) {
            return false;
        }
        const auto retireFailure = [&] {
            std::string retireError;
            const bool retired = frame.swapchain ? m_sdlWindow.submit(frame, nullptr, &retireError)
                                                 : m_sdlWindow.cancel(frame, &retireError);
            if (!retired) {
                error += "; " + retireError;
            }
            return false;
        };
        const bool composeMain = hidden || frame.swapchain;
        if (hidden) {
            int width = 0;
            int height = 0;
            if (!SDL_GetWindowSizeInPixels(m_sdlWindow.window(), &width, &height)) {
                error = std::string("could not query hidden window pixel size: ") + SDL_GetError();
                return retireFailure();
            }
            if (width <= 0 || height <= 0) {
                error = "hidden Studio window has invalid pixel dimensions";
                return retireFailure();
            }
            frame.width = static_cast<unsigned>(width);
            frame.height = static_cast<unsigned>(height);
        }
        if ((composeMain && !ensureSdlColorTarget(frame.width, frame.height, error)) ||
            !m_sdlImGui.beginFrame(error)) {
            return retireFailure();
        }
        m_sdlViewportRenderer->beginFrame(*frame.command, static_cast<float>(m_lastFrame));
        m_editor->beginImGuiFrame();
        m_editor->renderImGuiPanels();
        ImDrawData* drawData = m_editor->finishImGuiFrame();
        error = m_sdlViewportRenderer->error();
        if (error.empty() && !drawData) {
            error = "ImGui did not produce draw data";
        }
        if (!error.empty() || (composeMain &&
            !m_sdlImGui.render(*drawData, *frame.command, *m_sdlColorTarget, error))) {
            retireFailure();
            m_sdlViewportRenderer->endFrame();
            return false;
        }
        if (frame.swapchain) {
            blitSdlSceneFrame(*frame.command, *m_sdlColorTarget, *frame.swapchain, frame.width, frame.height);
        }
        const auto request = GuiAutomation::finishRender();
        const char* validateText = std::getenv("RECUBIN_VALIDATE_SDL_WINDOW_LIFECYCLE");
        if (GuiAutomation::enabled() && validateText && std::string_view(validateText) == "1" &&
            ImGui::GetIO().WantTextInput && !m_validationTextSent) {
            SDL_Event event{};
            event.type = SDL_EVENT_TEXT_INPUT;
            event.text.windowID = m_sdlMainWindowId;
            event.text.text = "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E";
            if (!SDL_PushEvent(&event)) {
                RCBN_ERROR("Could not queue SDL text validation event: " << SDL_GetError());
            } else {
                m_validationTextSent = true;
            }
        }
        bool submitted = false;
        const bool captureDetached = request.capturePath && request.captureWindowTitle;
        if (request.capturePath && !captureDetached && composeMain) {
            submitted = captureSdlFrameToPng(m_sdlWindow, frame, m_sdlColorTarget,
                frame.width, frame.height, std::filesystem::u8path(*request.capturePath), error);
            GuiAutomation::completeCapture(*request.capturePath, submitted, error);
        } else {
            if (request.capturePath && !captureDetached) {
                GuiAutomation::completeCapture(*request.capturePath, false, "Studio main window is minimized");
            }
            submitted = m_sdlWindow.submit(frame, nullptr, &error);
        }
        if (submitted && (!hidden || captureDetached)) {
            std::string platformError;
            const auto platformPath = captureDetached
                ? std::optional(std::filesystem::u8path(*request.capturePath)) : std::nullopt;
            const bool rendered = m_sdlImGui.renderPlatformWindows(
                platformError, request.captureWindowTitle.value_or(""),
                platformPath ? &*platformPath : nullptr);
            const char* lifecycleValidation = std::getenv("RECUBIN_VALIDATE_SDL_WINDOW_LIFECYCLE");
            const bool validateLifecycle = captureDetached && GuiAutomation::enabled() &&
                lifecycleValidation != nullptr && std::string_view(lifecycleValidation) == "1";
            bool lifecyclePassed = true;
            if (rendered && validateLifecycle) {
                std::string lifecycleError;
                lifecyclePassed = m_sdlImGui.checkDetachedWindowLifecycle(
                    request.captureWindowTitle.value_or(""), lifecycleError);
                if (!lifecyclePassed) {
                    platformError = lifecycleError;
                } else {
                    RCBN_LOG(lifecycleError);
                    m_editor->requestNewScene();
                }
            }
            if (captureDetached) {
                GuiAutomation::completeCapture(*request.capturePath, rendered && lifecyclePassed, platformError);
            }
            if (!rendered || !lifecyclePassed) {
                error = platformError;
                submitted = false;
            }
            if (!composeMain && ImGui::GetPlatformIO().Viewports.Size <= 1) {
                SDL_Delay(16);
            }
        }
        m_sdlViewportRenderer->endFrame();
        m_sdlAutomationDone = request.quit;
        return submitted;
    }

    void applySdlVSync()
    {
        const bool enabled = m_editor->vsyncEnabled();
        if (m_sdlLastVSyncRequest == enabled) {
            return;
        }
        m_sdlLastVSyncRequest = enabled;
        auto* device = m_sdlWindow.device();
        auto* window = m_sdlWindow.window();
        const auto mode = enabled ? SDL_GPU_PRESENTMODE_VSYNC : SDL_GPU_PRESENTMODE_IMMEDIATE;
        if (!SDL_WindowSupportsGPUPresentMode(device, window, mode)) {
            RCBN_WARN("SDL Studio GPU driver " << m_sdlWindow.driverName()
                      << " does not support immediate presentation");
            return;
        }
        if (!SDL_SetGPUSwapchainParameters(device, window, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, mode)) {
            RCBN_WARN("Could not change SDL Studio presentation mode: " << SDL_GetError());
        }
    }

    void renderFrame()
    {
        std::string error;
        if (!renderSdlFrame(error)) {
            RCBN_ERROR("SDL Studio rendering failed: " << error);
            m_sdlRenderFailed = true;
        }
        const CFrame audioCamera = m_user->getCameraCFrame();
        m_audio->updateSounds(audioCamera.Position, audioCamera.Rotation.getRight());
        FrameProfiler::get().endFrame();
    }

    void shutdown()
    {
        if (!m_sdlWindow.device()) {
            return;
        }
        RCBN_LOG("Shutting down...");
        if (m_editor) {
            m_settings.savePanelVisibility(m_editor);
            saveOpenSceneCamera();
            m_settings.saveEditorPreferences(m_editor, m_user.get());
            stopLocalServerForExit();
            m_editor->endAutosaveSessionNormally();
            m_editor->cleanupEmbeddedScriptsAfterNormalExit();
            releaseEditorSceneReferences();
        }

        m_editorOwner.reset();
        m_editor = nullptr;
        GuiAutomation::registerSaveAsHandler({});

        if (m_luau && m_system) {
            releaseSceneRuntime();
            for (auto& workspace : m_workspaces) {
                if (workspace && workspace->getPhysicsEngine()) {
                    workspace->setPhysicsEngine(nullptr);
                }
            }
            for (const auto& workspace : m_workspaces) {
                if (workspace) {
                    m_system->removeChild(workspace->Name);
                }
            }
        }
        Physics::s_touchCallback = nullptr;
        Physics::s_touchEndCallback = nullptr;
        m_workspace.reset();
        m_workspaces.clear();
        m_luau.reset();
        m_sdlInputBackend = nullptr;
        m_user.reset();
        m_system.reset();
        m_audio.reset();
        if (m_sdlColorTarget && m_sdlWindow.device()) {
            SDL_ReleaseGPUTexture(m_sdlWindow.device(), m_sdlColorTarget);
            m_sdlColorTarget = nullptr;
        }
        if (m_sdlImGuiContext) {
            ImGui::SetCurrentContext(m_sdlImGuiContext);
            m_sdlImGui.shutdown();
            ImGui::DestroyContext(m_sdlImGuiContext);
            m_sdlImGuiContext = nullptr;
        }
        m_sdlViewportRenderer.reset();
        if (m_sdlWindow.device()) {
            m_sdlWindow.shutdown();
        }
    }

    LaunchOptions m_options;
    EditorSettings m_settings;
    bool m_wasPlaying = false;
    bool m_snapshotDirty = false;
    SceneLoader::SceneDocumentMetadata m_originalSceneMetadata;
    std::vector<ManagedClient> m_networkClients;
    std::optional<double> m_networkCleanupDeadline;
    std::unique_ptr<ReplicationManager> m_replication;
    std::shared_ptr<ChatService> m_chat;
    static constexpr SDL_GPUTextureFormat SDL_COLOR_FORMAT = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    SdlGpuWindow m_sdlWindow;
    SdlImGuiBackend m_sdlImGui;
    ImGuiContext* m_sdlImGuiContext = nullptr;
    ImFont* m_sdlCodeFont = nullptr;
    std::unique_ptr<SdlStudioViewportRenderer> m_sdlViewportRenderer;
    std::unique_ptr<EditorManager> m_editorOwner;
    SDL_GPUTexture* m_sdlColorTarget = nullptr;
    unsigned m_sdlColorWidth = 0;
    unsigned m_sdlColorHeight = 0;
    bool m_sdlShouldClose = false;
    bool m_sdlRenderFailed = false;
    bool m_sdlAutomationDone = false;
    bool m_validationTextSent = false;
    bool m_sdlLastVSyncRequest = true;
    SDL_WindowID m_sdlMainWindowId = 0;
    SDLInputBackend* m_sdlInputBackend = nullptr;
    std::unique_ptr<AudioService> m_audio;
    std::shared_ptr<System> m_system;
    std::unique_ptr<ProcessInstanceBridge> m_processBridge;
    std::unique_ptr<ProcessRuntimeManager> m_processRuntime;
    std::string m_processCompilerPath;
    std::unique_ptr<LuauEngine> m_luau;
    std::shared_ptr<User> m_user;
    std::shared_ptr<Workspace> m_workspace;
    std::vector<std::shared_ptr<Workspace>> m_workspaces;
    EditorManager* m_editor = nullptr; // SDL ホストが所有する Editor を参照する。
    double m_lastFrame = 0.0;
    std::string m_lastTitlePath;
    bool m_lastDirty = false;
    double m_lastEditorInteraction = 0.0;
    bool m_energySavingMode = false;
};

} // namespace

int runStudio(const LaunchOptions& options)
{
    return StudioApplication(options).run();
}

} // namespace StudioMain
