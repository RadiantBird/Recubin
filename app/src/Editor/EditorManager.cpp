#include <Editor/EditorManager.hpp>
#include <Core/CameraRotationCursor.hpp>

#include <Editor/GuiAutomation.hpp>
#include <Editor/UiHelpers.hpp>
#include <Editor/WelcomePanel.hpp>
#include <Util/FrameProfiler.hpp>
#include <Core/Packager.hpp>
#include <Editor/SpawnUtil.hpp>
#include <Editor/ViewportFocusManager.hpp>
#include <Editor/CommandHistory.hpp>
#include <Editor/Localization.hpp>
#include <Instances/Cube.hpp>
#include <Instances/System.hpp>
#include <Instances/ScreenGuiObject.hpp>
#include <Editor/GuiToolbarActions.hpp>
#include <Core/SystemState.hpp>
#include <Util/AssetPath.hpp>
#include <Core/PropertyRegistry.hpp>
#include <Instances/Cylinder.hpp>
#include <Instances/TriangularPrism.hpp>
#include <Instances/Wedge.hpp>
#include <Instances/Truss.hpp>
#include <Instances/Seat.hpp>
#include <Instances/Sphere.hpp>
#include <Instances/Skybox.hpp>
#include <Editor/IconsDef.hpp>
#include <Instances/MeshCube.hpp>
#include <Instances/LiquidCube.hpp>
#include <Instances/SpawnLocation.hpp>
#include <Instances/Weld.hpp>
#include <Instances/Motor.hpp>
#include <Instances/Motor6D.hpp>
#include <Instances/Gyro.hpp>
#include <Instances/Rod.hpp>
#include <Instances/Rope.hpp>
#include <Instances/Spring.hpp>
#include <Instances/PrismaticConstraint.hpp>
#include <Instances/Attachment.hpp>
#include <Instances/Force.hpp>
#include <Instances/BallSocket.hpp>
#include <Instances/NoCollision.hpp>
#include <Instances/Humanoid.hpp>
#include <Instances/Animation.hpp>
#include <Instances/Model.hpp>
#include <Instances/PathfindingService.hpp>
#include <Core/CharacterRig.hpp>
#include <Core/SceneLoader.hpp>
#include <Core/AssetDependencies.hpp>
#include <Core/SceneAssetCopy.hpp>
#include <Core/FeatureGates.hpp>
#include <Core/RbxlxConverter.hpp>
#include <Instances/System.hpp>
#include <include/imgui/imgui.h>
#include <cmath>
#include <string>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <algorithm>
#include <array>
#include <cstdint>
#include <unordered_set>
#include <Util/AssetPath.hpp>
#include <Util/Logger.hpp>
#include <Util/Platform.hpp>
#include <Util/IPlatform.hpp>

static bool filesHaveSameBytes(const std::filesystem::path& first,
                               const std::filesystem::path& second) {
    std::error_code ec;
    const auto firstSize = std::filesystem::file_size(first, ec);
    if (ec) return false;
    const auto secondSize = std::filesystem::file_size(second, ec);
    if (ec || firstSize != secondSize) return false;
    std::ifstream left(first, std::ios::binary);
    std::ifstream right(second, std::ios::binary);
    if (!left || !right) return false;
    std::array<char, 64 * 1024> leftBuffer{};
    std::array<char, 64 * 1024> rightBuffer{};
    while (left && right) {
        left.read(leftBuffer.data(), static_cast<std::streamsize>(leftBuffer.size()));
        right.read(rightBuffer.data(), static_cast<std::streamsize>(rightBuffer.size()));
        if (left.gcount() != right.gcount()) return false;
        if (!std::equal(leftBuffer.begin(), leftBuffer.begin() + left.gcount(), rightBuffer.begin()))
            return false;
    }
    return true;
}

static bool treeContainsInstance(Instance* root, Instance* target) {
    if (!root || !target) return false;
    if (root == target) return true;
    for (auto& [name, child] : root->children) {
        if (treeContainsInstance(child.get(), target)) return true;
    }
    return false;
}

namespace {
void cleanupCopiedAssets(const std::vector<std::filesystem::path>& files) {
    for (auto it = files.rbegin(); it != files.rend(); ++it) {
        std::error_code error;
        std::filesystem::remove(*it, error);
        if (error) {
            RCBN_WARN("Save As cleanup failed: " << AssetPath::toStored(*it)
                      << " (" << error.message() << ")");
        }
    }
}

struct EditorThemeColors {
    ImVec4 toolbarActive;
    ImVec4 toolbarInactive;
    ImVec4 toolbarHover;
    ImVec4 separatorDark;
    ImVec4 separatorLight;
};

// applyTheme()が設定する、現在適用中のテーマ。ファイル内の自前描画の配色判断用。
EditorTheme g_activeTheme = EditorTheme::Classic;

const EditorThemeColors& editorThemeColors() {
    static const EditorThemeColors classic = {
        ImVec4(0.24f, 0.52f, 0.90f, 1.0f),
        ImVec4(0.11f, 0.25f, 0.54f, 1.0f),
        ImVec4(0.18f, 0.40f, 0.76f, 1.0f),
        ImVec4(0.055f, 0.12f, 0.24f, 0.90f),
        ImVec4(0.38f, 0.64f, 0.88f, 0.66f),
    };
    // Frutiger: 選択=発光する青、非選択=灰みの水色。
    static const EditorThemeColors frutiger = {
        ImVec4(0.20f, 0.58f, 1.0f, 1.0f),
        ImVec4(0.70f, 0.77f, 0.84f, 1.0f),
        ImVec4(0.52f, 0.76f, 0.96f, 1.0f),
        ImVec4(0.45f, 0.58f, 0.70f, 0.60f),
        ImVec4(1.0f, 1.0f, 1.0f, 0.85f),
    };
    return g_activeTheme == EditorTheme::Frutiger ? frutiger : classic;
}

// A toolbar separator owns its horizontal spacing as well as its two-line groove.
// The line height is based on the 58px toolbar button row, never the current text
// line, so separators stay proportional beside icon buttons and Snap controls.
void drawToolbarMajorSeparator(float scale) {
    constexpr float TOOLBAR_ROW_HEIGHT = 58.0f;
    constexpr float MAJOR_LINE_HEIGHT = 40.0f;
    constexpr float SIDE_PADDING = 10.0f;

    ImGui::SameLine();
    const ImVec2 slot = ImGui::GetCursorScreenPos();
    const float rowHeight = TOOLBAR_ROW_HEIGHT * scale;
    const float lineHeight = MAJOR_LINE_HEIGHT * scale;
    const float padding = SIDE_PADDING * scale;
    const float top = slot.y + (rowHeight - lineHeight) * 0.5f;
    const float x = slot.x + padding;

    ImDrawList* drawList = ImGui::GetWindowDrawList();
    drawList->AddLine(ImVec2(x, top), ImVec2(x, top + lineHeight),
                      ImGui::GetColorU32(editorThemeColors().separatorDark), 1.0f);
    drawList->AddLine(ImVec2(x + 1.0f, top), ImVec2(x + 1.0f, top + lineHeight),
                      ImGui::GetColorU32(editorThemeColors().separatorLight), 1.0f);
    ImGui::Dummy(ImVec2(padding * 2.0f + 2.0f, rowHeight));
    ImGui::SameLine();
}

void addToolbarInlineGap(float scale) {
    ImGui::SameLine();
    ImGui::Dummy(ImVec2(12.0f * scale, 0.0f));
    ImGui::SameLine();
}

struct R6AnimationBindingTarget {
    std::shared_ptr<Instance> character;
    std::shared_ptr<Humanoid> humanoid;
};

R6AnimationBindingTarget findR6AnimationBindingTarget(Instance* system) {
    if (!system) return {};
    Instance* starterRaw = system->getChild("StarterCharacter");
    if (!starterRaw || !starterRaw->IsA("StarterCharacter")) return {};
    static constexpr const char* R6_PARTS[] = {
        "Root", "Torso", "Head", "LeftArm", "RightArm", "LeftLeg", "RightLeg"
    };
    for (const char* part : R6_PARTS) {
        if (!starterRaw->getChild(part)) return {};
    }
    Instance* humanoidRaw = starterRaw->getChild("Humanoid");
    if (!humanoidRaw || !humanoidRaw->IsA("Humanoid")) return {};
    return {
        starterRaw->shared_from_this(),
        std::static_pointer_cast<Humanoid>(humanoidRaw->shared_from_this())
    };
}

std::shared_ptr<Animation> addDefaultR6Walk(const R6AnimationBindingTarget& target,
                                             const std::string& contentPath,
                                             bool builtIn = false) {
    if (!target.character || !target.humanoid) return nullptr;
    auto animation = std::make_shared<Animation>();
    animation->Name = "R6Walk";
    if (builtIn) {
        animation->setBuiltInClip(AnimationClip::defaultR6Walk());
    } else {
        YAML::Node pathNode;
        pathNode = contentPath;
        animation->setProperty("ContentPath", pathNode);
    }
    target.character->addChild(animation);
    target.humanoid->setWalkAnimation(animation);
    if (target.humanoid->getWalkAnimation() != animation ||
        target.humanoid->getWalkAnimationPath() != "R6Walk" ||
        animation->ContentPath != (builtIn ? "" : contentPath) ||
        (builtIn && animation->getSource() != AnimationSource::BuiltIn) ||
        target.character->getChild("R6Walk") != animation.get()) {
        RCBN_ERROR("R6 Walk migration produced an incomplete binding: character="
                   << target.character->getFullPath()
                   << " humanoidPath=" << target.humanoid->getWalkAnimationPath()
                   << " contentPath=" << animation->ContentPath);
        return nullptr;
    }
    return animation;
}

std::string migrateLegacyWalkContentPath(const std::string& currentScenePath,
                                         const std::string& legacyStoredPath) {
    namespace fs = std::filesystem;
    if (legacyStoredPath.empty()) return {};

    std::error_code ec;
    fs::path source = AssetPath::fromStored(legacyStoredPath);
    if (source.is_relative())
        source = fs::path(currentScenePath).parent_path() / source;
    const fs::path absolute = fs::absolute(source, ec).lexically_normal();
    if (ec) return AssetPath::toStored(source.lexically_normal());

    // New Animation.ContentPath is project/CWD-relative. Preserve portability
    // only when the legacy file resolves and stays within the current project.
    if (fs::exists(absolute, ec) && !ec) {
        const fs::path projectPath = fs::current_path(ec);
        if (!ec) {
            const fs::path relative = fs::relative(absolute, projectPath, ec);
            if (!ec && !relative.empty() && *relative.begin() != "..")
                return AssetPath::toStored(relative.lexically_normal());
        }
    }
    return AssetPath::toStored(absolute);
}

}

// ===================================================
//  EditorManager 実装
// ===================================================

EditorManager::EditorManager(Workspace* workspace, User* user, Instance* system,
                             const std::filesystem::path& autosaveRoot,
                             ImFont* codeEditorFont,
                             RuntimeFileSystem* runtimeFileSystem)
    : m_autosave(autosaveRoot), m_embeddedScripts(m_autosave.storageRoot()) {
    m_workspace = workspace;
    m_system    = system;
    m_user      = user;
    m_codeEditorFont = codeEditorFont;
    m_runtimeFileSystem = runtimeFileSystem;
    m_autosave.setIoFailureCallback([](const std::string& operation,
                                       const std::filesystem::path& path,
                                       const std::string& reason) {
        std::error_code ec;
        const auto absolute = std::filesystem::absolute(path, ec);
        const std::string displayedPath = AssetPath::toStored(
            (ec ? path : absolute).lexically_normal());
        std::string message = Loc::t(Loc::LocKey::InternalIoPermissionHint);
        message += "\n\n";
        message += Loc::t(Loc::LocKey::InternalIoOperationLabel);
        message += ": " + operation + "\n";
        message += Loc::t(Loc::LocKey::InternalIoPathLabel);
        message += ": " + displayedPath + "\n";
        message += Loc::t(Loc::LocKey::InternalIoReasonLabel);
        message += ": " + reason;
        getPlatform().showErrorDialog(Loc::t(Loc::LocKey::InternalIoErrorTitle), message);
    });

    consolePanel        = std::make_unique<ConsolePanel>();
    consolePanel->setLogFont(codeEditorFont);
    hierarchyPanel      = std::make_unique<SceneHierarchyPanel>();
    propertiesPanel     = std::make_unique<PropertiesPanel>();
    contentBrowserPanel = std::make_unique<ContentBrowserPanel>();
    viewportPanel       = std::make_unique<ViewportPanel>();
    applyCollisionFitPassStuds();
    animationPanel      = std::make_unique<AnimationEditorPanel>();
    animationPanel->isOpen = false; // 既定では非表示
    welcomePanel        = std::make_unique<WelcomePanel>();
    welcomePanel->isOpen = false; // 既定は非表示。起動時に main.cpp が true にする
    profilerPanel       = std::make_unique<ProfilerPanel>();
    profilerPanel->isOpen = false;
    audioDebugPanel     = std::make_unique<AudioDebugPanel>();
    audioDebugPanel->isOpen = false;
    collisionGroupsPanel = std::make_unique<CollisionGroupsPanel>();
    collisionGroupsPanel->isOpen = false;
    collisionGroupsPanel->setSystem(dynamic_cast<System*>(m_system));
    collisionGroupsPanel->setOnChanged([this]() {
        markDirty();
    });

    hierarchyPanel->workspace   = workspace;
    hierarchyPanel->systemRoot  = system;
    hierarchyPanel->m_user      = user;
    viewportPanel->user         = user;
    viewportPanel->workspace    = workspace;
    viewportPanel->system       = dynamic_cast<System*>(system);

    // selectedInstance ポインタを共有（SceneHierarchy が書き、Properties/Viewport が読む）
    propertiesPanel->selectedInstance  = &hierarchyPanel->selectedInstance;
    propertiesPanel->selectedInstances = &hierarchyPanel->selectedInstances;
    viewportPanel->selectedInstance    = &hierarchyPanel->selectedInstance;
    viewportPanel->selectedInstances   = &hierarchyPanel->selectedInstances;
    animationPanel->selectedInstance   = &hierarchyPanel->selectedInstance;
    animationPanel->m_history          = &m_history;
    contentBrowserPanel->selectedInstance = &hierarchyPanel->selectedInstance;
    contentBrowserPanel->workspace        = &hierarchyPanel->workspace;

    // 履歴に変更が入ったら未保存(dirty)にする。これで全パネル（挿入/貼付/削除/
    // D&D/リネーム/プロパティ編集）が CommandHistory 経由で自動的に dirty 化される
    m_history.setOnChange([this]{ markDirty(); });

    // CommandHistory と clipboard を各パネルに渡す
    hierarchyPanel->m_history   = &m_history;
    hierarchyPanel->m_clipboard = &m_clipboard;
    propertiesPanel->m_history  = &m_history;
    viewportPanel->m_history    = &m_history;
    contentBrowserPanel->m_history = &m_history;

    m_assetDialogs.history           = &m_history;
    m_assetDialogs.selectedInstance  = &hierarchyPanel->selectedInstance;
    m_assetDialogs.selectedInstances = &hierarchyPanel->selectedInstances;
    hierarchyPanel->m_assetDialogs      = &m_assetDialogs;
    contentBrowserPanel->m_assetDialogs = &m_assetDialogs;

    propertiesPanel->m_picker = &m_picker;
    viewportPanel->m_picker   = &m_picker;
    hierarchyPanel->m_picker  = &m_picker;
    hierarchyPanel->onOpenEditor = [this](const std::shared_ptr<Instance>& target) {
        openCodeEditor(target);
    };
    hierarchyPanel->onMoveViewToCamera = [this](Camera* source) {
        if (!source) return;
        ViewportPanel* target = GetFocusedViewport();
        if (!target) target = GetLastFocusedViewport();
        if (!target) target = viewportPanel.get();
        if (!target) return;
        if (target == viewportPanel.get() && m_user) {
            m_user->setControlMode(User::ControlMode::Free);
            m_user->setFreeCameraFrom(*source);
            return;
        }
        target->initOwnCameraFrom(*source, source->getReferencedWorkspace());
    };
    hierarchyPanel->onCreateEmbeddedScript =
        [this](const std::shared_ptr<Script>& script, std::string& error) {
            return m_embeddedScripts.ensureWorkingFile(script, error);
        };

    propertiesPanel->m_terrainBrush = &m_terrainBrush;
    viewportPanel->m_terrainBrush   = &m_terrainBrush;

    propertiesPanel->m_decalPlace = &m_decalPlace;
    viewportPanel->m_decalPlace   = &m_decalPlace;
    viewportPanel->m_weldMode     = &m_weldMode;
    viewportPanel->m_guiEdit      = &m_guiEdit;

    // メインビューポートをデフォルトでフォーカス状態に設定
    ViewportFocusManager::getInstance().onFocusViewport(viewportPanel.get());

    // ようこそタブのボタン → 既存のシーン操作へ委譲
    welcomePanel->onNewScene  = [this]{ requestNewScene(); };
    welcomePanel->onLoadLast  = [this]{ requestSceneLoad(welcomePanel->lastScenePath); };
    welcomePanel->onOpenScene = [this]{ openSceneDialog(); return pendingScene.active; };

    applyTheme();
}

bool EditorManager::beginAutosaveSession() {
    m_autosave.setSceneMetadata(m_sceneMetadata);
    const bool ok = m_autosave.beginSession(m_system, scenePath, m_sceneMetadata);
    if (!ok) RCBN_ERROR("Autosave: failed to begin session for " << scenePath);
    if (ok && m_isDirty) m_autosave.markSceneChanged();
    return ok;
}

void EditorManager::updateAutosave() {
    if (!isEditMode()) return;
    m_autosave.setSceneMetadata(m_sceneMetadata);
    const auto now = std::chrono::steady_clock::now();
    constexpr auto embeddedScriptPollInterval = std::chrono::seconds(1);
    if (m_lastEmbeddedScriptPoll == std::chrono::steady_clock::time_point{} ||
        now - m_lastEmbeddedScriptPoll >= embeddedScriptPollInterval) {
        m_lastEmbeddedScriptPoll = now;
        bool externalChanges = false;
        std::string error;
        Instance* root = m_system ? static_cast<Instance*>(m_system)
                                  : static_cast<Instance*>(m_workspace);
        if (root &&
            !m_embeddedScripts.hasExternalChanges(root, externalChanges, error)) {
            if (error != m_lastEmbeddedSyncError) {
                RCBN_ERROR("Embedded Script change detection failed: " << error);
                m_lastEmbeddedSyncError = error;
            }
        } else if (root && externalChanges) {
            synchronizeEmbeddedScripts(false);
        }
    }
    m_autosave.update([this] { return synchronizeEmbeddedScripts(false); });
}

bool EditorManager::synchronizeEmbeddedScripts(bool showError) {
    Instance* root = m_system ? static_cast<Instance*>(m_system)
                              : static_cast<Instance*>(m_workspace);
    if (!root) return true;

    auto findEditor = [this](Script* script) -> CodeEditorPanel* {
        for (auto& panel : m_codeEditors) {
            if (panel && panel->target().get() == script) return panel.get();
        }
        return nullptr;
    };
    bool changed = false;
    std::string error;
    const bool success = m_embeddedScripts.synchronize(
        root, findEditor, changed, error);
    if (changed) markDirty();
    if (!success) {
        if (error != m_lastEmbeddedSyncError) {
            RCBN_ERROR("Embedded Script synchronization failed: " << error);
            m_lastEmbeddedSyncError = error;
        }
        if (showError)
            getPlatform().showErrorDialog("Embedded Script Synchronization Failed", error);
        return false;
    }
    m_lastEmbeddedSyncError.clear();
    return true;
}

bool EditorManager::prepareForExit() {
    if (m_exitWithoutSavingRequested) return true;
    if (!synchronizeEmbeddedScripts(true)) return false;
    Instance* root = m_system ? static_cast<Instance*>(m_system)
                              : static_cast<Instance*>(m_workspace);
    if (!m_exitSaveSucceeded && !m_isDirty && !hasDirtyCodeEditors() &&
        root && m_embeddedScripts.hasTrackedFiles() && !scenePath.empty()) {
        if (!saveCurrentScene()) {
            getPlatform().showErrorDialog(
                "Scene Save Failed",
                "The Scene could not be saved. Embedded Script working files were retained.");
            return false;
        }
    }
    return true;
}

bool EditorManager::cleanupEmbeddedScriptsAfterNormalExit() {
    std::string error;
    if (m_exitSaveSucceeded &&
        !m_embeddedScripts.cleanupAfterNormalExit(error)) {
        RCBN_ERROR("Embedded Script cleanup failed: " << error);
        getPlatform().showErrorDialog("Embedded Script Cleanup Failed", error);
        return false;
    }
    return true;
}

bool EditorManager::flushAutosaveRecovery() {
    m_autosave.setSceneMetadata(m_sceneMetadata);
    return m_autosave.flushRecovery();
}

EditorPlayMode EditorManager::selectedPlayMode() const {
    return m_selectedPlayMode;
}

void EditorManager::setSelectedPlayMode(EditorPlayMode playMode) {
    switch (playMode) {
        case EditorPlayMode::Normal:
        case EditorPlayMode::PlayHere:
        case EditorPlayMode::LocalServer:
            m_selectedPlayMode = playMode;
            break;
    }
}

EditorPlayMode EditorManager::activePlayMode() const {
    return m_activePlayMode;
}

int EditorManager::networkClientCount() const {
    return m_networkClientCount;
}

void EditorManager::setNetworkClientCount(int count) {
    m_networkClientCount = std::clamp(count, 1, 8);
}

void EditorManager::setVSyncEnabled(bool enabled) {
    m_vsyncEnabled = enabled;
}

void EditorManager::setNetworkClientStatus(int connected, int expected) {
    m_connectedClientCount = (std::max)(connected, 0);
    m_expectedClientCount = (std::max)(expected, 0);
}

void EditorManager::setExternalPlayCleanup(bool cleaningUp) {
    m_externalPlayCleanup = cleaningUp;
}

bool EditorManager::isExternalPlayCleanup() const {
    return m_externalPlayCleanup;
}

void EditorManager::showPlayStartError(const std::string& detail) {
    m_playStartErrorKind = PlayStartErrorKind::Generic;
    m_playStartErrorDetail = detail;
    m_showPlayStartError = true;
}

void EditorManager::showLocalServerNetworkRequiredError() {
    m_playStartErrorKind = PlayStartErrorKind::NetworkRequired;
    m_playStartErrorDetail.clear();
    m_showPlayStartError = true;
}

void EditorManager::render() {
    updateResponsiveScale();

    // Edit中と専用サーバー観察中は L キーによるモード切替をブロック
    if (m_user) {
        const bool localServerActive = !isEditMode() && m_activePlayMode == EditorPlayMode::LocalServer;
        m_user->allowControlModeSwitch = !isEditMode() && !localServerActive;
    }
    cleanupOrphanedSelection();

    // ---- エディターショートカット処理 ----
    if (isEditMode()) {
        handleEditorShortcuts();
    } else {
        revealSelectedInExplorer();
        if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_S)) m_showPlaySaveBlocked = true;
    }

    // ---- 未保存ダイアログ ----
    renderSaveDialog();
    renderPlaySaveConfirmDialog();
    renderSaveAsAssetDialog();
    renderPlaySaveBlockedDialog();
    renderCodeEditorSaveDialog();
    // ---- テストプレイ中のシーン読み込み確認ダイアログ ----
    renderPlayLoadConfirmDialog();
    renderCrashRecoveryDialog();
    // ---- テストプレイ開始エラー ----
    renderPlayStartErrorDialog();
    renderSceneLoadErrorDialog();
    renderRestoreR6Dialog();
    m_assetDialogs.render();

    // ---- 全画面 DockSpace ----
    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->WorkPos);
    ImGui::SetNextWindowSize(vp->WorkSize);
    ImGui::SetNextWindowViewport(vp->ID);

    ImGuiWindowFlags hostFlags =
        ImGuiWindowFlags_NoTitleBar    | ImGuiWindowFlags_NoCollapse |
        ImGuiWindowFlags_NoResize      | ImGuiWindowFlags_NoMove     |
        ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNavFocus |
        ImGuiWindowFlags_MenuBar;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::Begin("##DockSpaceHost", nullptr, hostFlags);
    ImGui::PopStyleVar(3);

    // ---- メニューバー ----
    if (ImGui::BeginMenuBar()) {
        if (ImGui::BeginMenu(Loc::t(Loc::LocKey::MenuFile))) {
            if (ImGui::MenuItem(Loc::t(Loc::LocKey::MenuNewScene), "Ctrl+N") && isEditMode()) requestNewScene();
            if (ImGui::MenuItem(Loc::t(Loc::LocKey::MenuSaveScene), "Ctrl+S")) {
                if (!isEditMode()) m_showPlaySaveBlocked = true;
                else if (!saveActiveCodeEditor()) saveCurrentScene();
            }
            if (ImGui::MenuItem(Loc::t(Loc::LocKey::MenuSaveSceneAs))) {
                if (isEditMode()) saveSceneAs();
            }
            if (ImGui::MenuItem(Loc::t(Loc::LocKey::MenuOpenScene), "Ctrl+O")) openSceneDialog();
            ImGui::BeginDisabled(!isEditMode());
#if !RCBN_STORE_ABSOLUTE_ASSET_PATHS
            if (ImGui::MenuItem("Set Asset Directory...")) {
                if (scenePath.empty()) {
                    if (saveCurrentScene()) chooseAssetRootDirectory();
                } else {
                    chooseAssetRootDirectory();
                }
            }
            if (ImGui::MenuItem("Repair Asset Paths...")) {
                if (scenePath.empty()) {
                    if (saveCurrentScene()) repairAssetRootDirectory();
                } else {
                    repairAssetRootDirectory();
                }
            }
#endif
            ImGui::Separator();
            if (ImGui::MenuItem(Loc::t(Loc::LocKey::MenuRestoreDefaultR6Animations)))
                m_showRestoreR6Confirm = true;
            ImGui::EndDisabled();
            ImGui::Separator();
            if (ImGui::MenuItem(Loc::t(Loc::LocKey::MenuPackageGame)) && isEditMode()) {
                m_pkgLog.clear();
                m_showPackageDialog = true;
            }
            ImGui::Separator();
            if (ImGui::MenuItem(Loc::t(Loc::LocKey::MenuQuit), "Alt+F4")) {
                if (m_isDirty) requestSaveDialog();
                else if (hasDirtyCodeEditors()) requestCodeEditorSaveDialog();
                else confirmClose();
            }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu(Loc::t(Loc::LocKey::MenuView))) {
            ImGui::MenuItem(Loc::t(Loc::LocKey::PanelExplorer), nullptr, &hierarchyPanel->isOpen); // Scene Hierarchy を Explorer に改名
            ImGui::MenuItem(Loc::t(Loc::LocKey::PanelProperties),     nullptr, &propertiesPanel->isOpen);
            ImGui::MenuItem(Loc::t(Loc::LocKey::PanelViewport),       nullptr, &viewportPanel->isOpen);
            ImGui::MenuItem(Loc::t(Loc::LocKey::PanelContentBrowser), nullptr, &contentBrowserPanel->isOpen);
            ImGui::MenuItem(Loc::t(Loc::LocKey::PanelConsole),        nullptr, &consolePanel->isOpen);
            ImGui::MenuItem(Loc::t(Loc::LocKey::PanelAnimation),      nullptr, &animationPanel->isOpen);
            ImGui::MenuItem(Loc::t(Loc::LocKey::PanelWelcome),        nullptr, &welcomePanel->isOpen);
            ImGui::MenuItem(Loc::t(Loc::LocKey::PanelProfiler),       nullptr, &profilerPanel->isOpen);
            ImGui::MenuItem(Loc::t(Loc::LocKey::PanelAudioDebug),     nullptr, &audioDebugPanel->isOpen);
            ImGui::MenuItem(Loc::t(Loc::LocKey::PanelCollisionGroups), nullptr, &collisionGroupsPanel->isOpen);
            ImGui::Separator();
            ImGui::MenuItem(Loc::t(Loc::LocKey::MenuPhysicsDebug),    nullptr, &viewportPanel->showPhysicsDebug);
            ImGui::MenuItem(Loc::t(Loc::LocKey::MenuRenderingDebug), nullptr, &viewportPanel->showRenderingDebug);
            ImGui::EndMenu();
        }
        if (ImGui::MenuItem(Loc::t(Loc::LocKey::MenuSettings))) {
            m_showSettingsWindow = true;
        }
        ImGui::EndMenuBar();
    }

    // DockSpace 本体
    ImGuiID dockId = ImGui::GetID("MainDockSpace");
    welcomePanel->dockspaceId = dockId;
    profilerPanel->dockspaceId = dockId;
    audioDebugPanel->dockspaceId = dockId;
    collisionGroupsPanel->dockspaceId = dockId;
    ImGui::DockSpace(dockId, ImVec2(0, 0), ImGuiDockNodeFlags_None);

    ImGui::End(); // DockSpaceHost

    // ---- ツールバー（Play / Pause / Stop）----
    {
        FrameProfiler::Scope toolbar("ui.toolbar");
        renderToolbar();
    }

    // ---- 各パネル ----
    // パネルタイトルは毎フレーム現在の言語で更新する（###以降のIDは固定のまま、表示のみ切替）。
    // viewportPanel はセカンダリビューポートと同じ ViewportPanel クラスを共有しているため、
    // タイトルの動的組み立て（ワークスペース名付き等）と衝突しないようここ（メイン側のみ）で設定する。
    hierarchyPanel->title      = std::string(Loc::t(Loc::LocKey::PanelExplorer)) + "###Explorer";
    propertiesPanel->title     = std::string(Loc::t(Loc::LocKey::PanelProperties)) + "###Properties";
    viewportPanel->title       = std::string(Loc::t(Loc::LocKey::PanelViewport)) + "###Viewport";
    contentBrowserPanel->title = std::string(Loc::t(Loc::LocKey::PanelContentBrowser)) + "###Content Browser";
    consolePanel->title        = std::string(Loc::t(Loc::LocKey::PanelConsole)) + "###Console";
    animationPanel->title      = std::string(Loc::t(Loc::LocKey::AnimationEditorWindowTitle)) + "###Animation Editor";
    welcomePanel->title        = std::string(Loc::t(Loc::LocKey::PanelWelcome)) + "###Welcome";
    profilerPanel->title       = std::string(Loc::t(Loc::LocKey::PanelProfiler)) + "###Profiler";
    audioDebugPanel->title     = std::string(Loc::t(Loc::LocKey::PanelAudioDebug)) + "###AudioDebug";
    collisionGroupsPanel->title = std::string(Loc::t(Loc::LocKey::PanelCollisionGroups)) + "###CollisionGroups";

    // プロファイラーのEditor UI Breakdown用に、パネルごとのCPU時間を計測する。
    auto renderPanel = [](const char* sectionName, auto& panel) {
        if (!panel->isOpen) return;
        FrameProfiler::Scope scope(sectionName);
        panel->onRender();
    };
    renderPanel("ui.sceneHierarchy", hierarchyPanel);
    renderPanel("ui.properties", propertiesPanel);
    renderPanel("ui.viewportPanelTotal", viewportPanel);
    renderPanel("ui.contentBrowser", contentBrowserPanel);
    renderPanel("ui.console", consolePanel);
    renderPanel("ui.animationEditor", animationPanel);
    renderPanel("ui.welcome", welcomePanel);
    renderPanel("ui.profiler", profilerPanel);
    // 診断の計測は、パネルが開いている間だけ行う。
    AudioDiagnostics::get().setEnabled(audioDebugPanel->isOpen);
    renderPanel("ui.audioDebug", audioDebugPanel);
    if (collisionGroupsPanel) {
        collisionGroupsPanel->setSystem(dynamic_cast<System*>(m_system));
    }
    renderPanel("ui.collisionGroups", collisionGroupsPanel);

    // ようこそを閉じた直後、ImGuiのフォールバックは最後に描画されたウィンドウ
    // (プロファイラー等)へフォーカスし、そのドックの選択タブを奪ってしまう。
    // 閉じたフレームで明示的にビューポートへフォーカスを移して防ぐ。
    if (m_welcomeWasOpen && !welcomePanel->isOpen) ImGui::SetWindowFocus(viewportPanel->title.c_str());
    m_welcomeWasOpen = welcomePanel->isOpen;

    // Auxiliary Script/TextFile editors are ordinary dock windows.  They use
    // the same central DockSpace ID as Welcome, so ImGui creates a tab beside
    // the existing Viewport instead of a floating tool window.
    for (auto& codeEditor : m_codeEditors) {
        if (!codeEditor) continue;
        codeEditor->setDockspaceId(dockId);
        codeEditor->onRender();
    }
    m_codeEditors.erase(
        std::remove_if(m_codeEditors.begin(), m_codeEditors.end(),
                       [](const std::unique_ptr<CodeEditorPanel>& panel) {
                           return !panel || !panel->isOpen;
                       }),
        m_codeEditors.end());

    // ---- セカンダリビューポート ----
    // 閉じられたものを削除
    secondaryViewports.erase(
        std::remove_if(secondaryViewports.begin(), secondaryViewports.end(),
                       [](const std::unique_ptr<ViewportPanel>& sv) {
                           if (!sv->isOpen) {
                               ViewportFocusManager::getInstance().onViewportDestroyed(sv.get());
                           }
                           return !sv->isOpen;
                       }),
        secondaryViewports.end());
    for (auto& sv : secondaryViewports) {
        sv->onRender();
    }

    renderPackageDialog();
    renderSettingsWindow();
    IEditorManager::renderNavMeshBuildOverlay();
}

void EditorManager::openSecondaryViewport(Workspace* ws) {
    if (!ws) {
        RCBN_WARN("EditorManager::openSecondaryViewport: Workspace is null");
        return;
    }
    if (ws->Parent.expired()) {
        RCBN_WARN("EditorManager::openSecondaryViewport: Workspace '" << ws->Name
                  << "' has no parent");
        return;
    }
    if (!m_user) {
        RCBN_WARN("EditorManager::openSecondaryViewport: User is null");
        return;
    }
    if (!hierarchyPanel) {
        RCBN_WARN("EditorManager::openSecondaryViewport: hierarchy panel is null");
        return;
    }
    auto panel = std::make_unique<ViewportPanel>();
    panel->isOpen = true;
    panel->setSceneRenderer(viewportPanel ? viewportPanel->sceneRenderer() : nullptr);
    panel->user = m_user;
    panel->system = dynamic_cast<System*>(m_system);
    panel->selectedInstance = &hierarchyPanel->selectedInstance;
    panel->selectedInstances = &hierarchyPanel->selectedInstances;
    panel->m_history = &m_history;
    panel->m_picker = &m_picker;
    panel->m_terrainBrush = &m_terrainBrush;
    panel->m_decalPlace = &m_decalPlace;
    panel->m_weldMode   = &m_weldMode;
    panel->m_guiEdit    = &m_guiEdit;
    panel->title = std::string(Loc::t(Loc::LocKey::PanelViewport)) + ": " + ws->Name +
                   "###SecVP_" + std::to_string(m_nextSecondaryViewportId++);
    panel->m_useOwnCamera = true;
    panel->onSceneWorkspaceChanged(ws);
    panel->initOwnCameraFrom(*m_user);
    panel->collisionFitPassStuds = m_collisionFitPassStuds;
    secondaryViewports.push_back(std::move(panel));
}

void EditorManager::closeSecondaryViewports() {
    for (const auto& viewport : secondaryViewports) {
        ViewportFocusManager::getInstance().onViewportDestroyed(viewport.get());
    }
    secondaryViewports.clear();
}

bool EditorManager::isAnyViewportHovered() const {
    if (viewportPanel && viewportPanel->isHoveringViewport) {
        return true;
    }
    for (auto const& sv : secondaryViewports) {
        if (sv && sv->isHoveringViewport) {
            return true;
        }
    }
    return false;
}

void EditorManager::revealSelectedInExplorer() {
    bool textActive = ImGui::GetIO().WantTextInput;
    if (!textActive) {
        for (const auto& panel : m_codeEditors) {
            if (panel && panel->isOpen && panel->isFocused()) {
                textActive = true;
                break;
            }
        }
    }
    if (textActive) return;
    if (!hierarchyPanel) {
        RCBN_WARN("EditorManager::revealSelectedInExplorer: hierarchyPanel is unset");
        return;
    }
    if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_F) &&
        hierarchyPanel->selectedInstance) {
        hierarchyPanel->requestReveal(hierarchyPanel->selectedInstance);
    }
}

void EditorManager::handleEditorShortcuts() {
    // テキスト入力中はショートカットをスキップ
    bool textActive = ImGui::GetIO().WantTextInput;
    if (!textActive) {
        for (const auto& panel : m_codeEditors) {
            if (panel && panel->isOpen && panel->isFocused()) {
                textActive = true;
                break;
            }
        }
    }

    // Ctrl+N: シーンの新規作成
    if (!textActive && ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_N)) {
        requestNewScene();
        return;
    }

    // Ctrl+S: 保存
    if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_S)) {
        // When a code/text tab owns keyboard focus, Ctrl+S commits only that
        // document.  Otherwise preserve the existing scene-save shortcut.
        if (!saveActiveCodeEditor()) saveCurrentScene();
        return;
    }

    // Ctrl+O: シーンを開く
    if (!textActive && ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_O)) {
        openSceneDialog();
        return;
    }

    if (!textActive) {
        // Basic toolbar: number-row shortcuts select tools without the toggle behavior
        // of toolbar buttons.  ImGuiKey_1..4 are the top-row keys (not keypad keys).
        if (m_toolbarCategory == ToolbarCategory::Basic) {
            ViewportPanel* targetViewport = GetFocusedViewport();
            if (!targetViewport) targetViewport = GetLastFocusedViewport();
            if (!targetViewport) targetViewport = viewportPanel.get();
            if (targetViewport) {
                GizmoOperation operation = GizmoOperation::Move;
                bool pressed = false;
                int toolKey = 0;
                if (ImGui::IsKeyPressed(ImGuiKey_1)) toolKey = 1;
                else if (ImGui::IsKeyPressed(ImGuiKey_2)) toolKey = 2;
                else if (ImGui::IsKeyPressed(ImGuiKey_3)) toolKey = 3;
                else if (ImGui::IsKeyPressed(ImGuiKey_4)) toolKey = 4;
                if (toolKey == 1) {
                    targetViewport->toolNone = false;
                    targetViewport->selectOnly = true;
                    pressed = true;
                } else if (toolKey == 2) {
                    operation = GizmoOperation::Move; pressed = true;
                } else if (toolKey == 3) {
                    operation = GizmoOperation::Resize; pressed = true;
                } else if (toolKey == 4) {
                    operation = GizmoOperation::Rotate; pressed = true;
                }
                if (pressed && toolKey != 1) {
                    targetViewport->toolNone = false;
                    targetViewport->selectOnly = false;
                    targetViewport->gizmoOp = operation;
                }
            }
        }
        // Ctrl+Z: Undo
        if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_Z)) {
            m_history.undo();
            cleanupOrphanedSelection();
        }
        // Ctrl+Shift+Z: Redo
        if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_Z)) {
            m_history.redo();
            cleanupOrphanedSelection();
        }

        // Ctrl+L: ギズモのワールド/ローカル軸をトグル
        if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_L)) {
            ViewportPanel* targetViewport = GetFocusedViewport();
            if (!targetViewport) targetViewport = GetLastFocusedViewport();
            if (!targetViewport) targetViewport = viewportPanel.get();
            if (targetViewport) {
                targetViewport->gizmoMode = (targetViewport->gizmoMode == GizmoSpace::World)
                    ? GizmoSpace::Local : GizmoSpace::World;
            }
        }

        // Ctrl+F: 選択中インスタンスをエクスプローラーで自動展開・スクロール
        revealSelectedInExplorer();

        // F2: 選択中インスタンスをアウトライナー上でインラインリネーム開始
        if (ImGui::IsKeyPressed(ImGuiKey_F2) && !GetFocusedViewport() && hierarchyPanel->selectedInstance &&
            !hierarchyPanel->selectedInstance->isRuntimeNameLocked()) {
            hierarchyPanel->renamingInstance   = hierarchyPanel->selectedInstance;
            hierarchyPanel->renameFocusPending = true;
        }

        // BackSpace: 選択インスタンスをすべて削除（複数選択対応・1 Undo 単位）
        if (ImGui::IsKeyPressed(ImGuiKey_Backspace)) {
            auto& si = hierarchyPanel->selectedInstances;
            std::vector<Instance*> primarySelection;
            const std::vector<Instance*>* targets = &si;
            if (si.empty() && hierarchyPanel->selectedInstance) {
                primarySelection.push_back(hierarchyPanel->selectedInstance);
                targets = &primarySelection;
            }
            // 祖先が選択集合に含まれる子孫は除外（親を消すと子も消えるため二重削除を防ぐ）
            auto ancestorSelected = [targets](Instance* x) {
                for (auto p = x->Parent.lock(); p; p = p->Parent.lock())
                    if (std::find(targets->begin(), targets->end(), p.get()) != targets->end()) return true;
                return false;
            };
            auto group = std::make_unique<CompositeCommand>();
            for (Instance* target : *targets) {
                if (!target || ancestorSelected(target)) continue;
                auto parent = target->Parent.lock();
                if (!parent) continue;
                auto it = parent->children.find(target->Name);
                if (it == parent->children.end()) continue;
                group->add(std::make_unique<RemoveInstanceCommand>(parent, target->Name, it->second));
            }
            if (!group->empty()) {
                m_history.execute(std::move(group));
                si.clear();
                hierarchyPanel->selectedInstance = nullptr;
                markDirty();
            }
        }

        // 祖先がセットに含まれるか（複数コピーで子孫の二重処理を防ぐ）
        auto ancestorInSet = [](Instance* x, const std::vector<Instance*>& set) {
            for (auto p = x->Parent.lock(); p; p = p->Parent.lock())
                if (std::find(set.begin(), set.end(), p.get()) != set.end()) return true;
            return false;
        };

        // Ctrl+C: コピー（選択中すべて。祖先が選択済みの子孫は除外）
        if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_C)) {
            auto& sel = hierarchyPanel->selectedInstances;
            if (!sel.empty()) {
                std::vector<std::shared_ptr<Instance>> roots;
                m_clipboard.clear();
                for (Instance* s : sel)
                    if (s && !ancestorInSet(s, sel)) roots.push_back(s->shared_from_this());
                m_clipboard = Instance::cloneForest(roots);
            }
        }

        // 複数ペースト: clipboard 全要素を parent 配下へ追加する複合コマンドを実行（1 Undo）
        auto pasteInto = [&](std::shared_ptr<Instance> parent) {
            if (!parent) return;
            auto group = std::make_unique<CompositeCommand>();
            std::unordered_set<std::string> taken;
            std::vector<Instance*> pasted;
            auto clones = Instance::cloneForest(m_clipboard);
            for (auto& cloned : clones) {
                std::string name = SceneHierarchyPanel::uniqueName(parent, cloned->Name, &taken);
                cloned->Name = name;
                taken.insert(name);
                pasted.push_back(cloned.get());
                group->add(std::make_unique<AddInstanceCommand>(parent, cloned));
            }
            if (!group->empty()) {
                m_history.execute(std::move(group));
                hierarchyPanel->selectedInstances = pasted;
                hierarchyPanel->selectedInstance  = pasted.empty() ? nullptr : pasted.back();
                markDirty();
            }
        };

        // Ctrl+V: ペースト（primary の兄弟として / なければ Workspace 直下）
        if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_V) && !m_clipboard.empty()) {
            Instance* sel = hierarchyPanel->selectedInstance;
            std::shared_ptr<Instance> parent;
            if (sel) parent = sel->Parent.lock();
            else if (m_workspace) parent = m_workspace->shared_from_this();
            pasteInto(parent);
        }

        // Ctrl+Shift+V: 選択インスタンスの子としてペースト
        if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_V) && !m_clipboard.empty()) {
            Instance* sel = hierarchyPanel->selectedInstance;
            if (sel) pasteInto(sel->shared_from_this());
        }
    }
}

bool EditorManager::saveSceneAs() {
    const std::string target = getPlatform().saveFileDialog(
        {{"Scene (*.rcbn;*.yaml;*.yml)", "*.rcbn;*.yaml;*.yml"}}, "rcbn");
    if (target.empty()) return false;
    m_pendingSaveAsPath = target;
    m_showSaveAsAssetDialog = true;
    return true;
}

bool EditorManager::saveSceneAsToPath(const std::string& target, bool copyAssets) {
    if (!m_system && !m_workspace) return false;
    if (!synchronizeEmbeddedScripts(true)) return false;

    const std::filesystem::path targetPath = std::filesystem::absolute(
        AssetPath::fromStored(target)).lexically_normal();
    const std::filesystem::path newBase = targetPath.parent_path();
    const std::filesystem::path oldBase = m_assetRootAbsolute.empty()
        ? AssetPath::sceneAssetBaseDirectory(scenePath, m_sceneMetadata.assetRoot)
        : m_assetRootAbsolute;
    const auto serialized = SceneLoader::serializeSceneResult(
        m_system ? static_cast<Instance*>(m_system) : static_cast<Instance*>(m_workspace),
        m_sceneMetadata);
    if (!serialized) return false;

    std::unordered_map<std::string, std::string> rewrites;
    std::vector<std::filesystem::path> createdCopies;
    if (copyAssets) {
        YAML::Node document;
        try { document = YAML::Load(serialized.yaml); }
        catch (const std::exception& error) {
            RCBN_ERROR("Save As serialization parse failed: " << error.what());
            return false;
        }
        auto copied = SceneAssetCopy::copyDependencies(document, oldBase, newBase);
        if (!copied.success) {
            cleanupCopiedAssets(copied.createdFiles);
            RCBN_ERROR("Save As asset copy failed: " << copied.error);
            return false;
        }
        rewrites = std::move(copied.rewrites);
        createdCopies = std::move(copied.createdFiles);
    }

    std::vector<std::string> unresolved;
    std::vector<std::tuple<Instance*, const PropertyDesc*, std::string,
                           Skybox*, int, std::string>> originalReferences;
    if (copyAssets && !rewriteAssetReferences(rewrites, unresolved, newBase,
                                              &originalReferences)) return false;
    if (copyAssets && !unresolved.empty()) {
        AssetPath::ScopedSceneAssetBaseDirectory scope(oldBase);
        for (const auto& original : originalReferences) {
            if (std::get<3>(original)) {
                std::get<3>(original)->setSkyboxPath(std::get<4>(original),
                                                     std::get<5>(original));
            } else {
                std::get<1>(original)->set(std::get<0>(original),
                                           PropValue(std::get<2>(original)));
            }
        }
        cleanupCopiedAssets(createdCopies);
        RCBN_ERROR("Save As could not rewrite asset references; refusing to save.");
        return false;
    }
    const std::string previousScenePath = scenePath;
    const auto previousMetadata = m_sceneMetadata;
    const auto previousAssetRoot = m_assetRootAbsolute;
    scenePath = AssetPath::toStored(targetPath);
    if (copyAssets) {
        m_assetRootAbsolute = newBase;
        m_sceneMetadata.assetRoot = ".";
        AssetPath::setSceneAssetBaseDirectory(newBase);
    } else {
        // Legacy scenes have no recorded root. Keep their old CWD-based
        // references explicit while Save As changes only the scene filename.
        m_assetRootAbsolute = oldBase;
        AssetPath::setSceneAssetBaseDirectory(oldBase);
    }
    const bool scenePathChanged = previousScenePath != scenePath;
    if (!saveCurrentScene()) {
        if (copyAssets) {
            AssetPath::ScopedSceneAssetBaseDirectory scope(oldBase);
            for (const auto& original : originalReferences) {
                if (std::get<3>(original)) {
                    std::get<3>(original)->setSkyboxPath(std::get<4>(original),
                                                         std::get<5>(original));
                } else {
                    std::get<1>(original)->set(std::get<0>(original),
                                               PropValue(std::get<2>(original)));
                }
            }
        }
        scenePath = previousScenePath;
        m_sceneMetadata = previousMetadata;
        m_assetRootAbsolute = previousAssetRoot;
        syncAssetRootDirectory(scenePath);
        cleanupCopiedAssets(createdCopies);
        return false;
    }
    if (scenePathChanged) {
        endAutosaveSessionNormally();
        if (auto stale = m_autosave.findCrashRecoveryForScene(scenePath))
            m_autosave.discardRecovery(*stale);
        beginAutosaveSession();
    }
    if (!unresolved.empty()) {
        std::string message = "Unresolved asset references:";
        for (const auto& path : unresolved) message += "\n" + path;
        showSceneLoadError(message);
    }
    return true;
}

bool EditorManager::saveSceneAsForAutomation(const std::string& target, bool copyAssets) {
    return saveSceneAsToPath(target, copyAssets);
}

bool EditorManager::saveCurrentScene() {
    if (!m_system && !m_workspace) return false;
    if (!synchronizeEmbeddedScripts(true)) return false;
    std::string targetPath = scenePath;
    // 無題シーン: 保存先を決める（キャンセルなら何もしない = dirty維持）
    if (targetPath.empty()) {
        std::string path = getPlatform().saveFileDialog({{"Scene (*.rcbn;*.yaml;*.yml)", "*.rcbn;*.yaml;*.yml"}}, "rcbn");
        if (path.empty()) return false;
        targetPath = path;
    }
    // Keep the asset directory portable when a new scene receives its first
    // filename.  The metadata stores a path relative to the scene directory;
    // the importer uses the absolute directory held by AssetDialogs.
    if (!m_assetRootAbsolute.empty()) {
        const std::filesystem::path sceneDirectory =
            std::filesystem::absolute(AssetPath::fromStored(targetPath)).parent_path();
        const auto relative = AssetPath::relativeTo(m_assetRootAbsolute, sceneDirectory);
        if (!relative) {
            RCBN_ERROR("Failed to represent asset directory relative to scene: "
                       << m_assetRootAbsolute.string());
            return false;
        }
        m_sceneMetadata.assetRoot = *relative;
    }
    // System とその全ての子（Workspace, Lighting など）を保存
    Instance* saveRoot = m_system ? m_system : static_cast<Instance*>(m_workspace);
    if (!SceneLoader::saveSceneResult(saveRoot, targetPath, m_sceneMetadata)) {
        RCBN_ERROR("Failed to save scene: " << targetPath);
        return false;
    }
    m_isDirty = false;
    m_exitSaveSucceeded = true;
    m_embeddedScripts.markSceneSaved(saveRoot);
    if (targetPath != scenePath) {
        endAutosaveSessionNormally();
        if (auto stale = m_autosave.findCrashRecoveryForScene(targetPath))
            m_autosave.discardRecovery(*stale);
        scenePath = targetPath;
        beginAutosaveSession();
    }
    return true;
}

void EditorManager::setSceneMetadata(const SceneLoader::SceneDocumentMetadata& metadata) {
    m_sceneMetadata = metadata;
    m_autosave.setSceneMetadata(metadata);
    syncAssetRootDirectory(scenePath);
}

void EditorManager::syncAssetRootDirectory(const std::string& sceneFilePath) {
    if (m_sceneMetadata.assetRoot.empty()) {
        m_assetRootAbsolute.clear();
        m_assetDialogs.assetExtractRoot.clear();
        AssetPath::setSceneAssetBaseDirectory(std::filesystem::current_path());
        return;
    }
    std::filesystem::path sceneDirectory;
    if (!sceneFilePath.empty())
        sceneDirectory = std::filesystem::absolute(AssetPath::fromStored(sceneFilePath)).parent_path();
    else
        sceneDirectory = std::filesystem::current_path();
    m_assetRootAbsolute = (sceneDirectory / AssetPath::fromStored(m_sceneMetadata.assetRoot)).lexically_normal();
    m_assetDialogs.assetExtractRoot = AssetPath::toStored(m_assetRootAbsolute);
    AssetPath::setSceneAssetBaseDirectory(m_assetRootAbsolute);
}

bool EditorManager::chooseAssetRootDirectory() {
    const std::string selected = getPlatform().openFolderDialog();
    if (selected.empty()) return false;
    const std::filesystem::path chosen = std::filesystem::absolute(AssetPath::fromStored(selected)).lexically_normal();
    std::filesystem::path sceneDirectory = scenePath.empty()
        ? std::filesystem::current_path()
        : std::filesystem::absolute(AssetPath::fromStored(scenePath)).parent_path();
    if (chosen.root_name() != sceneDirectory.root_name()) {
        showSceneLoadError("Asset directory must be on the same drive as the scene.");
        return false;
    }
    const auto relative = AssetPath::relativeTo(chosen, sceneDirectory);
    if (!relative) {
        showSceneLoadError("Asset directory cannot be represented relative to the scene.");
        return false;
    }
    const std::filesystem::path oldBase = m_assetRootAbsolute.empty()
        ? AssetPath::sceneAssetBaseDirectory(scenePath, m_sceneMetadata.assetRoot)
        : m_assetRootAbsolute;
    std::vector<std::string> unresolved;
    if (!rebaseAssetReferences(oldBase, chosen, unresolved)) return false;
    m_assetRootAbsolute = chosen;
    m_sceneMetadata.assetRoot = *relative;
    m_assetDialogs.assetExtractRoot = AssetPath::toStored(chosen);
    AssetPath::setSceneAssetBaseDirectory(chosen);
    markDirty();
    if (!unresolved.empty()) {
        std::string message = "Unresolved asset references:";
        for (const auto& path : unresolved) message += "\n" + path;
        showSceneLoadError(message);
    }
    return true;
}

bool EditorManager::repairAssetRootDirectory() {
    const std::string selected = getPlatform().openFolderDialog();
    if (selected.empty()) return false;
    const std::filesystem::path oldBase = std::filesystem::absolute(AssetPath::fromStored(selected)).lexically_normal();
    const std::filesystem::path sceneDirectory = std::filesystem::absolute(
        AssetPath::fromStored(scenePath)).parent_path();
    const std::filesystem::path newBase = m_assetRootAbsolute.empty()
        ? sceneDirectory : m_assetRootAbsolute;
    const auto relative = AssetPath::relativeTo(newBase, sceneDirectory);
    if (!relative) {
        showSceneLoadError("Repaired asset directory cannot be represented relative to the scene.");
        return false;
    }
    std::vector<std::string> unresolved;
    if (!rebaseAssetReferences(oldBase, newBase, unresolved)) return false;
    m_assetRootAbsolute = newBase;
    m_sceneMetadata.assetRoot = *relative;
    m_assetDialogs.assetExtractRoot = AssetPath::toStored(newBase);
    AssetPath::setSceneAssetBaseDirectory(newBase);
    markDirty();
    if (!unresolved.empty()) {
        std::string message = "Unresolved asset references after repair:";
        for (const auto& path : unresolved) message += "\n" + path;
        showSceneLoadError(message);
    }
    return true;
}

bool EditorManager::rebaseAssetReferences(const std::filesystem::path& oldBase,
                                          const std::filesystem::path& newBase,
                                          std::vector<std::string>& unresolved) {
    auto recordUnresolved = [&](const std::string& source) {
        if (std::find(unresolved.begin(), unresolved.end(), source) == unresolved.end()) {
            unresolved.push_back(source);
        }
    };
    struct Change { Instance* object; const PropertyDesc* property; std::string value; };
    std::vector<Change> changes;
    struct SkyboxChange { Skybox* object; int face; std::string value; };
    std::vector<SkyboxChange> skyboxChanges;
    std::function<void(Instance&)> visit = [&](Instance& object) {
        if (object.IsA("Skybox")) {
            auto& skybox = static_cast<Skybox&>(object);
            for (std::size_t faceIndex = 0; faceIndex < 6; ++faceIndex) {
                const std::string source = skybox.skyboxPaths[faceIndex];
                if (source.empty()) continue;
                const auto resolved = AssetPath::resolveForRepair(source, oldBase, false);
                if (!resolved) {
                    recordUnresolved(source);
                    continue;
                }
                const auto stored = AssetPath::relativeTo(*resolved, newBase);
                if (!stored) { recordUnresolved(source); continue; }
                skyboxChanges.push_back({&skybox, static_cast<int>(faceIndex), *stored});
            }
        }
        for (const PropertyDesc* property : PropertyRegistry::collectApplicableSchema(&object)) {
            if (!property || property->type != PropType::String || !property->get || !property->set) continue;
            const bool isFileReference = property->editorWidget == EditorWidget::FilePath ||
                                         property->name == "DataPath";
            if (!isFileReference) continue;
            const auto value = property->get(&object);
            const std::string source = std::get<std::string>(value);
            if (source.empty()) continue;
            const bool expectDirectory = property->name == "DataPath";
            const auto resolved = AssetPath::resolveForRepair(source, oldBase, expectDirectory);
            if (!resolved) {
                recordUnresolved(source);
                continue;
            }
            const auto stored = AssetPath::relativeTo(*resolved, newBase);
            if (!stored) {
                recordUnresolved(source);
                continue;
            }
            changes.push_back({&object, property, *stored});
        }
        for (const auto& [name, child] : object.getChildren())
            if (child) visit(*child);
    };
    if (m_system) visit(*m_system);
    if (changes.empty() && skyboxChanges.empty()) return true;
    AssetPath::ScopedSceneAssetBaseDirectory scope(newBase);
    for (const Change& change : changes)
        change.property->set(change.object, PropValue(change.value));
    for (const SkyboxChange& change : skyboxChanges)
        change.object->setSkyboxPath(change.face, change.value);
    return true;
}

bool EditorManager::rewriteAssetReferences(
    const std::unordered_map<std::string, std::string>& rewrites,
    std::vector<std::string>& unresolved,
    const std::filesystem::path& baseDirectory,
    std::vector<std::tuple<Instance*, const PropertyDesc*, std::string,
                           Skybox*, int, std::string>>* originals) {
    struct Change { Instance* object; const PropertyDesc* property; std::string value; };
    struct SkyboxChange { Skybox* object; int face; std::string value; };
    std::vector<Change> changes;
    std::vector<SkyboxChange> skyboxChanges;
    std::unordered_set<std::string> matched;
    std::function<void(Instance&)> visit = [&](Instance& object) {
        if (object.IsA("Skybox")) {
            auto& skybox = static_cast<Skybox&>(object);
            for (std::size_t face = 0; face < 6; ++face) {
                const auto found = rewrites.find(skybox.skyboxPaths[face]);
                if (found != rewrites.end()) {
                    matched.insert(found->first);
                    skyboxChanges.push_back({&skybox, static_cast<int>(face), found->second});
                }
            }
        }
        for (const PropertyDesc* property : PropertyRegistry::collectApplicableSchema(&object)) {
            if (!property || property->type != PropType::String || !property->get || !property->set)
                continue;
            const bool isFileReference = property->editorWidget == EditorWidget::FilePath ||
                                         property->name == "DataPath";
            if (!isFileReference) continue;
            const std::string source = std::get<std::string>(property->get(&object));
            const auto found = rewrites.find(source);
            if (found != rewrites.end()) {
                matched.insert(found->first);
                changes.push_back({&object, property, found->second});
            }
        }
        for (const auto& [name, child] : object.getChildren())
            if (child) visit(*child);
    };
    if (m_system) visit(*m_system);
    else if (m_workspace) visit(*m_workspace);
    for (const auto& [source, destination] : rewrites) {
        (void)destination;
        if (!matched.contains(source)) unresolved.push_back(source);
    }
    if (changes.empty() && skyboxChanges.empty()) return true;
    AssetPath::ScopedSceneAssetBaseDirectory scope(baseDirectory);
    for (const Change& change : changes) {
        if (originals) originals->emplace_back(change.object, change.property,
                                                std::get<std::string>(change.property->get(change.object)),
                                                nullptr, 0, std::string{});
        change.property->set(change.object, PropValue(change.value));
    }
    for (const SkyboxChange& change : skyboxChanges) {
        if (originals) originals->emplace_back(nullptr, nullptr, std::string{},
                                                change.object, change.face,
                                                change.object->skyboxPaths[change.face]);
        change.object->setSkyboxPath(change.face, change.value);
    }
    return true;
}

void EditorManager::showSceneLoadError(const std::string& message) {
    m_loadError = message;
    m_showLoadError = true;
}

void EditorManager::evaluateSceneMigration() {
    if (!m_workspace) return;
    const auto result = migrateCharacterAnimationBindings(
        m_system, scenePath, m_sceneMetadata);
    if (result != CharacterAnimationMigrationResult::Inserted &&
        result != CharacterAnimationMigrationResult::RecordedOnly) return;
    markDirty();
    RCBN_LOG((result == CharacterAnimationMigrationResult::Inserted
        ? "Character animation bindings migrated: added an explicit R6 Walk Animation reference."
        : "Character animation bindings migration recorded; existing WalkAnimation was preserved."));
}

EditorManager::CharacterAnimationMigrationResult
EditorManager::migrateCharacterAnimationBindings(
    Instance* system, const std::string& scenePath,
    SceneLoader::SceneDocumentMetadata& metadata) {
    if (scenePath.empty()) return CharacterAnimationMigrationResult::NotApplicable;
    if (metadata.characterAnimationBindingsVersion >= 1)
        return CharacterAnimationMigrationResult::AlreadyMigrated;
    const auto target = findR6AnimationBindingTarget(system);
    if (!target.character || !target.humanoid)
        return CharacterAnimationMigrationResult::NotApplicable;

    bool insertedWalk = false;
    const std::string& walkPath = target.humanoid->getWalkAnimationPath();
    const bool hasWalkReference = !walkPath.empty() &&
        target.character->getChildByPath(walkPath) != nullptr;
    if (!hasWalkReference) {
        // A legacy rig can retain the serialized "R6Walk" path after its
        // generated Animation child was removed. Treat that stale path as an
        // empty binding, while preserving genuinely custom unresolved paths.
        if (!walkPath.empty() && walkPath != "R6Walk") {
            metadata.characterAnimationBindingsVersion = 1;
            return CharacterAnimationMigrationResult::RecordedOnly;
        }
        if (metadata.legacyWalkContentPath.empty()) {
            insertedWalk = addDefaultR6Walk(target, {}, true) != nullptr;
        } else {
            const std::string contentPath = migrateLegacyWalkContentPath(
                scenePath, metadata.legacyWalkContentPath);
            insertedWalk = addDefaultR6Walk(target, contentPath, false) != nullptr;
        }
        if (!insertedWalk) {
            // Do not mark a failed migration as complete; the next load must
            // be able to retry after the malformed rig is repaired.
            return CharacterAnimationMigrationResult::NotApplicable;
        }
    }
    metadata.characterAnimationBindingsVersion = 1;
    return insertedWalk ? CharacterAnimationMigrationResult::Inserted
                        : CharacterAnimationMigrationResult::RecordedOnly;
}

bool EditorManager::restoreDefaultR6Bindings(Instance* system) {
    const auto target = findR6AnimationBindingTarget(system);
    return addDefaultR6Walk(target, {}, true) != nullptr;
}

void EditorManager::restoreDefaultR6Animations() {
    if (!restoreDefaultR6Bindings(m_system)) {
        showSceneLoadError(Loc::t(Loc::LocKey::RestoreDefaultR6Unavailable));
        return;
    }
    m_sceneMetadata.characterAnimationBindingsVersion = 1;
    markDirty();
}

void EditorManager::renderSceneLoadErrorDialog() {
    if (!m_showLoadError) return;
    const char* title = Loc::t(Loc::LocKey::SceneLoadErrorTitle);
    ImGui::OpenPopup(title); m_showLoadError = false;
    if (ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextWrapped("%s", m_loadError.c_str());
    if (ImGui::Button(Loc::t(Loc::LocKey::OK))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
}

void EditorManager::renderRestoreR6Dialog() {
    const char* title = Loc::t(Loc::LocKey::RestoreDefaultR6Title);
    if (m_showRestoreR6Confirm) {
        ImGui::OpenPopup(title);
        m_showRestoreR6Confirm = false;
    }
    if (!ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
    ImGui::TextWrapped("%s", Loc::t(Loc::LocKey::RestoreDefaultR6Message));
    if (ImGui::Button(Loc::t(Loc::LocKey::RestoreDefaultR6Button))) {
        restoreDefaultR6Animations();
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button(Loc::t(Loc::LocKey::Cancel))) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

// 開くダイアログのフィルター。.rbxlx は読み込み時に .rcbn へ変換する。
static std::vector<FileFilter> sceneOpenFilters() {
    std::vector<FileFilter> filters = {
        {"Scene (*.rcbn;*.yaml;*.yml)", "*.rcbn;*.yaml;*.yml"}};
#if RCBN_ENABLE_ROBLOX_CONVERSION
    filters.push_back({"Roblox Place (*.rbxlx)", "*.rbxlx"});
#endif
    return filters;
}

static bool isRobloxPlacePath(const std::string& path) {
    std::string extension = std::filesystem::path(path).extension().string();
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return extension == ".rbxlx";
}

// <storageRoot>/imported/<stem>.rcbn に変換する。失敗時は nullopt と理由。
static std::optional<std::string> convertRobloxPlace(const std::string& path,
                                                     const std::filesystem::path& storageRoot,
                                                     std::string& error) {
    const std::filesystem::path output =
        storageRoot / "imported" / std::filesystem::path(path).stem().concat(".rcbn");
    std::error_code ec;
    std::filesystem::create_directories(output.parent_path(), ec);
    if (ec) {
        error = "Failed to create " + output.parent_path().string() + ": " + ec.message();
        return std::nullopt;
    }
    const RbxlxConverter::Result result = RbxlxConverter::convertFile(path, output);
    for (const std::string& warning : result.warnings) {
        RCBN_WARN("[RbxlxConverter] " << warning);
    }
    if (!result) {
        error = result.message;
        return std::nullopt;
    }
    RCBN_LOG("[RbxlxConverter] " << result.message);
    return output.string();
}

void EditorManager::openSceneDialog() {
    requestSceneLoad(getPlatform().openFileDialog(sceneOpenFilters()));
}

void EditorManager::requestSceneLoad(const std::string& path) {
    if (path.empty()) return;

    if (isEditMode()) {
        if (isRobloxPlacePath(path)) {
#if !RCBN_ENABLE_ROBLOX_CONVERSION
            const std::string error = "Roblox .rbxlx conversion is disabled in this build";
            RCBN_ERROR("[RbxlxConverter] " << error);
            showSceneLoadError(error);
            return;
#else
            // 変換結果は一時ファイルとして読み、無題・未保存で開く（Save で .rcbn の保存先を聞く。.rbxlx は上書きしない）
            std::string error;
            const auto converted = convertRobloxPlace(path, m_autosave.storageRoot(), error);
            if (!converted) {
                RCBN_ERROR("[RbxlxConverter] " << error);
                showSceneLoadError(error);
                return;
            }
            pendingScene = {true, PendingSceneKind::Formal, *converted, std::string(), true};
            if (welcomePanel) welcomePanel->isOpen = false;
            return;
#endif
        }
        if (auto candidate = m_autosave.findCrashRecoveryForScene(path)) {
            if (!m_autosave.isActive() || candidate->directory != m_autosave.autosaveDirectory()) {
                m_recoveryCandidate = std::move(candidate);
                m_showCrashRecovery = true;
                return;
            }
        }
        pendingScene = {true, PendingSceneKind::Formal, path, path, false};
        if (welcomePanel) welcomePanel->isOpen = false;
        return;
    }

    // テストプレイ中は即座にロードせず、終了確認ポップアップを挟む
    m_pendingPlayLoadPath = path;
    m_showPlayLoadConfirm = true;
}

void EditorManager::requestNewScene() {
    if (!isEditMode()) return; // Play中は無視（Save/Packageと同じゲート方針）
    pendingScene = {true, PendingSceneKind::New, {}, {}, false};
}

void EditorManager::renderPlaySaveBlockedDialog() {
    if (m_showPlaySaveBlocked) {
        ImGui::OpenPopup("###PlaySaveBlocked");
        m_showPlaySaveBlocked = false;
    }

    std::string popupTitle = std::string(Loc::t(Loc::LocKey::PlaySaveBlockedTitle)) + "###PlaySaveBlocked";
    // 時間制限なし: OKを押すまで閉じない（ウィンドウ外クリック・Escでは閉じない）
    if (ImGui::BeginPopupModal(popupTitle.c_str(), nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("%s", Loc::t(Loc::LocKey::PlaySaveBlockedLine1));
        ImGui::Text("%s", Loc::t(Loc::LocKey::PlaySaveBlockedLine2));
        ImGui::Separator();
        if (ImGui::Button(Loc::t(Loc::LocKey::OK), ImVec2(90.0f * m_uiLayoutScale, 0))) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

void EditorManager::renderPlayLoadConfirmDialog() {
    if (m_showPlayLoadConfirm) {
        ImGui::OpenPopup("###PlayLoadConfirm");
        m_showPlayLoadConfirm = false;
    }

    std::string popupTitle = std::string(Loc::t(Loc::LocKey::PlayLoadTitle)) + "###PlayLoadConfirm";
    if (ImGui::BeginPopupModal(popupTitle.c_str(), nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("%s", Loc::t(Loc::LocKey::PlayLoadLine1));
        ImGui::Text("%s", Loc::t(Loc::LocKey::PlayLoadLine2));
        ImGui::Separator();

        if (ImGui::Button(Loc::t(Loc::LocKey::PlayLoadConfirm), ImVec2(150, 0))) {
            mode = EditorMode::Edit;
            if (m_user) {
                m_user->setControlMode(User::ControlMode::Free);
                RCBN_LOG("[INFO] Stopped due to scene load request. Switched to Free Camera mode.");
            }
            const std::string path = m_pendingPlayLoadPath;
            m_pendingPlayLoadPath.clear();
            requestSceneLoad(path);
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button(Loc::t(Loc::LocKey::Cancel), ImVec2(90, 0))) {
            m_pendingPlayLoadPath.clear();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

void EditorManager::initializeAutosaveRecovery() {
    // ようこそタブは復旧候補の有無に関わらず起動時に必ず表示する（保存対象外）。
    welcomePanel->isOpen = true;
    m_recoveryCandidate = m_autosave.findLatestCrashRecovery();
    if (m_recoveryCandidate) {
        m_showCrashRecovery = true;
        return;
    }
    beginAutosaveSession();
}

void EditorManager::renderCrashRecoveryDialog() {
    const std::string popupTitle = std::string(Loc::t(Loc::LocKey::CrashRecoveryTitle)) + "###Editor/CrashRecovery";
    if (m_showCrashRecovery) {
        ImGui::OpenPopup(popupTitle.c_str());
        m_showCrashRecovery = false;
    }
    if (!m_recoveryCandidate) return;
    if (!ImGui::BeginPopupModal(popupTitle.c_str(), nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
    const auto candidatePath = AssetPath::toStored(m_recoveryCandidate->recoveryPath);
    const auto validateCandidate = [this, &candidatePath]() {
        if (m_autosave.validateRecoveryCandidate(*m_recoveryCandidate)) return true;
        RCBN_ERROR("Recovery candidate is no longer valid: " << candidatePath);
        m_recoveryCandidate.reset();
        if (!m_autosave.isActive()) beginAutosaveSession();
        showSceneLoadError("Recovery file is no longer available: " + candidatePath);
        ImGui::CloseCurrentPopup();
        return false;
    };
    ImGui::TextWrapped("%s", Loc::t(Loc::LocKey::CrashRecoveryMessage));
    if (ImGui::Button((std::string(Loc::t(Loc::LocKey::CrashRecoveryRecover)) + "###Editor/CrashRecovery/Recover").c_str())) {
        if (!validateCandidate()) { ImGui::EndPopup(); return; }
        const auto candidate = *m_recoveryCandidate;
        {
            pendingScene = {true, PendingSceneKind::Recovery,
                            AssetPath::toStored(candidate.recoveryPath),
                            candidate.logicalScenePath, true};
            m_recoveryCandidate.reset();
            ImGui::CloseCurrentPopup();
        }
    }
    GuiAutomation::registerLastItem("Editor/CrashRecovery/Recover");
    ImGui::SameLine();
    if (ImGui::Button((std::string(Loc::t(Loc::LocKey::CrashRecoveryOpenFolder)) + "###Editor/CrashRecovery/OpenFolder").c_str())) {
        if (!validateCandidate()) { ImGui::EndPopup(); return; }
        getPlatform().revealInFileManager(AssetPath::toStored(m_recoveryCandidate->directory));
    }
    GuiAutomation::registerLastItem("Editor/CrashRecovery/OpenFolder");
    ImGui::SameLine();
    if (ImGui::Button((std::string(Loc::t(Loc::LocKey::CrashRecoveryDiscard)) + "###Editor/CrashRecovery/Discard").c_str())) {
        if (!validateCandidate()) { ImGui::EndPopup(); return; }
        auto candidate = *m_recoveryCandidate;
        if (m_autosave.discardRecovery(candidate)) {
            pendingScene = {true, candidate.untitled ? PendingSceneKind::New : PendingSceneKind::Formal,
                            candidate.untitled ? std::string() : candidate.logicalScenePath,
                            candidate.untitled ? std::string() : candidate.logicalScenePath,
                            false, true};
            m_recoveryCandidate.reset();
            ImGui::CloseCurrentPopup();
        } else {
            const std::string path = AssetPath::toStored(candidate.recoveryPath);
            RCBN_ERROR("Failed to discard recovery candidate: " << path);
            m_recoveryCandidate.reset();
            if (!m_autosave.isActive()) beginAutosaveSession();
            ImGui::CloseCurrentPopup();
            showSceneLoadError("Could not discard the recovery session: " + path);
        }
    }
    GuiAutomation::registerLastItem("Editor/CrashRecovery/Discard");
    ImGui::EndPopup();
}

void EditorManager::renderPlayStartErrorDialog() {
    if (m_showPlayStartError) {
        ImGui::OpenPopup("###PlayStartError");
        m_showPlayStartError = false;
    }

    std::string popupTitle = std::string(Loc::t(Loc::LocKey::PlayStartErrorTitle)) + "###PlayStartError";
    // TextWrapped needs a usable content width; auto-sizing the popup to its
    // unwrapped text can collapse it to a narrow, very tall window.
    ImGui::SetNextWindowSize(ImVec2(420.0f * m_uiLayoutScale, 0.0f), ImGuiCond_Appearing);
    if (ImGui::BeginPopupModal(popupTitle.c_str(), nullptr, 0)) {
        ImGui::TextWrapped("%s", Loc::t(Loc::LocKey::PlayStartErrorMessage));
        if (m_playStartErrorKind == PlayStartErrorKind::NetworkRequired) {
            ImGui::Spacing();
            ImGui::TextWrapped("%s", Loc::t(Loc::LocKey::LocalServerRequiresNetwork));
        }
        if (!m_playStartErrorDetail.empty()) {
            ImGui::Spacing();
            ImGui::TextWrapped("%s", m_playStartErrorDetail.c_str());
        }
        ImGui::Separator();
        if (ImGui::Button(Loc::t(Loc::LocKey::OK), ImVec2(90.0f * m_uiLayoutScale, 0))) {
            m_playStartErrorDetail.clear();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

void EditorManager::requestSaveDialog() {
    m_showSaveDialog = true;
    m_saveDialogOpenedAt = ImGui::GetTime();
}

void EditorManager::confirmClose() {
    m_confirmedClose = true;
}

bool EditorManager::consumeConfirmedClose() {
    const bool confirmed = m_confirmedClose;
    m_confirmedClose = false;
    return confirmed;
}

void EditorManager::requestPlaySaveConfirmation() {
    if (m_playSaveConfirmationPending) return;
    m_playSaveDecision.reset();
    m_playSaveConfirmationPending = true;
    m_showPlaySaveConfirm = true;
}

std::optional<bool> EditorManager::takePlaySaveDecision() {
    if (!m_playSaveDecision) return std::nullopt;
    const auto decision = m_playSaveDecision;
    m_playSaveDecision.reset();
    m_playSaveConfirmationPending = false;
    return decision;
}

bool EditorManager::isPlaySaveConfirmationPending() const {
    return m_playSaveConfirmationPending;
}

void EditorManager::cancelPlaySaveConfirmation() {
    m_showPlaySaveConfirm = false;
    m_playSaveConfirmationPending = false;
    m_playSaveDecision.reset();
}

void EditorManager::renderPlaySaveConfirmDialog() {
    if (m_showPlaySaveConfirm) {
        ImGui::OpenPopup("###PlaySaveConfirm");
        m_showPlaySaveConfirm = false;
    }

    if (!ImGui::BeginPopupModal("Save before Play?###PlaySaveConfirm", nullptr,
                               ImGuiWindowFlags_AlwaysAutoResize)) {
        // Escape or another modal can close the popup without selecting an
        // action. Treat that as cancellation so Play cannot proceed on a
        // stale pending request.
        if (m_playSaveConfirmationPending && !m_showPlaySaveConfirm) {
            m_playSaveDecision = false;
            m_playSaveConfirmationPending = false;
        }
        return;
    }

    ImGui::TextUnformatted("The scene has unsaved changes.");
    ImGui::TextUnformatted("Save it before starting test play?");
    ImGui::Separator();
    if (ImGui::Button("Save and Play")) {
        if (saveCurrentScene()) {
            m_playSaveDecision = true;
            ImGui::CloseCurrentPopup();
        } else {
            // A cancelled Save As dialog or an I/O failure must not start Play.
            m_playSaveDecision = false;
            ImGui::CloseCurrentPopup();
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Play without Saving")) {
        m_playSaveDecision = true;
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel")) {
        m_playSaveDecision = false;
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

bool EditorManager::hasDirtyCodeEditors() const {
    for (const auto& panel : m_codeEditors) {
        if (panel && panel->isDirty()) return true;
    }
    return false;
}

void EditorManager::requestCodeEditorSaveDialog() {
    m_showCodeEditorSaveDialog = true;
    m_codeEditorSaveDialogOpenedAt = ImGui::GetTime();
}

bool EditorManager::saveDirtyCodeEditors() {
    bool allSaved = true;
    for (auto& panel : m_codeEditors) {
        if (!panel || !panel->isDirty()) continue;
        if (!panel->save()) allSaved = false;
    }
    return allSaved;
}

void EditorManager::renderCodeEditorSaveDialog() {
    if (m_showCodeEditorSaveDialog) {
        ImGui::OpenPopup("###UnsavedCodeEditors");
        m_showCodeEditorSaveDialog = false;
    }

    const char* popupTitle = Loc::t(Loc::LocKey::UnsavedCodeTitle);
    std::string popupId = std::string(popupTitle) + "###UnsavedCodeEditors";
    if (!ImGui::BeginPopupModal(popupId.c_str(), nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        return;
    }

    ImGui::Text("%s", Loc::t(Loc::LocKey::UnsavedCodeLine1));
    ImGui::Text("%s", Loc::t(Loc::LocKey::UnsavedCodeLine2));
    ImGui::Separator();
    const float quitCooldown = GuiAutomation::enabled() ? 0.0f : EditorUi::dangerCooldownSec;
    if (EditorUi::dangerButton(Loc::t(Loc::LocKey::SaveAndQuit),
                               m_codeEditorSaveDialogOpenedAt, quitCooldown)) {
        if (saveDirtyCodeEditors()) {
            confirmClose();
            ImGui::CloseCurrentPopup();
        }
    }
    ImGui::SameLine();
    if (EditorUi::dangerButton(Loc::t(Loc::LocKey::QuitWithoutSaving),
                               m_codeEditorSaveDialogOpenedAt, quitCooldown)) {
        confirmClose();
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (EditorUi::safeButton(Loc::t(Loc::LocKey::Cancel))) {
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void EditorManager::renderSaveDialog() {
    if (m_showSaveDialog) {
        ImGui::OpenPopup("###UnsavedChanges");
        m_showSaveDialog = false;
    }

    std::string popupTitle = std::string(Loc::t(Loc::LocKey::UnsavedTitle)) + "###UnsavedChanges";
    if (ImGui::BeginPopupModal(popupTitle.c_str(), nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("%s", Loc::t(Loc::LocKey::UnsavedLine1));
        ImGui::Text("%s", Loc::t(Loc::LocKey::UnsavedLine2));
        ImGui::Separator();

        const float quitCooldown = GuiAutomation::enabled() ? 0.0f : EditorUi::dangerCooldownSec;
        if (EditorUi::dangerButton(Loc::t(Loc::LocKey::SaveAndQuit), m_saveDialogOpenedAt, quitCooldown)) {
            if (!saveCurrentScene()) {
                ImGui::EndPopup();
                return;
            }
            // GL コンテキストが生きている今のうちに GPU リソースを持つ
            // インスタンスの shared_ptr を解放する（コンテキスト破棄後の
            // glDelete* 呼び出しによるヒープ破壊を防ぐ）
            hierarchyPanel->selectedInstance = nullptr;
            hierarchyPanel->selectedInstances.clear();
            m_history.clear();
            m_clipboard.clear();
            confirmClose();
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        const bool quitWithoutSavingReady = ImGui::GetTime() - m_saveDialogOpenedAt >= quitCooldown;
        if (EditorUi::dangerButton(Loc::t(Loc::LocKey::QuitWithoutSaving), m_saveDialogOpenedAt, quitCooldown)) {
            m_isDirty = false;
            requestExitWithoutSaving();
            hierarchyPanel->selectedInstance = nullptr;
            hierarchyPanel->selectedInstances.clear();
            m_history.clear();
            m_clipboard.clear();
        confirmClose();
            ImGui::CloseCurrentPopup();
        }
        if (quitWithoutSavingReady)
            GuiAutomation::registerLastItem("Editor/UnsavedChanges/QuitWithoutSaving");
        ImGui::SameLine();
        if (EditorUi::safeButton(Loc::t(Loc::LocKey::Cancel))) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

void EditorManager::renderSaveAsAssetDialog() {
    if (m_showSaveAsAssetDialog) {
        ImGui::OpenPopup("###SaveAsAssets");
        m_showSaveAsAssetDialog = false;
    }
    if (!ImGui::BeginPopupModal("Save scene assets?###SaveAsAssets", nullptr,
                               ImGuiWindowFlags_AlwaysAutoResize)) return;
    ImGui::TextUnformatted("Copy referenced assets beside the new scene?");
    ImGui::TextUnformatted("Choosing reference keeps the current asset directory.");
    if (ImGui::Button("Copy assets")) {
        const std::string path = m_pendingSaveAsPath;
        m_pendingSaveAsPath.clear();
        if (!saveSceneAsToPath(path, true)) showSceneLoadError("Save As failed while copying assets.");
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("Keep references")) {
        const std::string path = m_pendingSaveAsPath;
        m_pendingSaveAsPath.clear();
        if (!saveSceneAsToPath(path, false)) showSceneLoadError("Save As failed.");
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel")) {
        m_pendingSaveAsPath.clear();
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void EditorManager::renderPackageDialog() {
    if (m_showPackageDialog) {
        ImGui::OpenPopup("###PackageGame");
        m_showPackageDialog = false;
    }

    ImGui::SetNextWindowSize(ImVec2(520, 400), ImGuiCond_Appearing);
    std::string popupTitle = std::string(Loc::t(Loc::LocKey::PackageGameTitle)) + "###PackageGame";
    if (ImGui::BeginPopupModal(popupTitle.c_str(), nullptr, ImGuiWindowFlags_NoResize)) {
        ImGui::Text("%s", Loc::t(Loc::LocKey::GameNameLabel));
        ImGui::SetNextItemWidth(-1);
        ImGui::InputText("##pkgname", m_pkgName, sizeof(m_pkgName));

        ImGui::Text("%s", Loc::t(Loc::LocKey::OutputDirLabel));
        ImGui::SetNextItemWidth(-60);
        ImGui::InputText("##pkgoutdir", m_pkgOutDir, sizeof(m_pkgOutDir));
        ImGui::SameLine();
        if (ImGui::Button(Loc::t(Loc::LocKey::Browse))) {
            std::string folder = getPlatform().openFolderDialog();
            if (!folder.empty() && folder.size() < sizeof(m_pkgOutDir)) {
                std::snprintf(m_pkgOutDir, sizeof(m_pkgOutDir), "%s", folder.c_str());
            }
        }

        ImGui::Spacing();
        ImGui::BeginDisabled(m_isPackaging || m_pkgName[0] == '\0' || m_pkgOutDir[0] == '\0');
        if (ImGui::Button(Loc::t(Loc::LocKey::PackageButton), ImVec2(120, 0))) {
            m_pkgLog.clear();
            m_isPackaging = true;

            Packager::Config cfg;
            cfg.gameName      = m_pkgName;
            cfg.outputDir     = m_pkgOutDir;
            cfg.scenePath     = scenePath;
            cfg.engineExePath = engineExePath;

            auto logFn = [this](const std::string& msg) { m_pkgLog.push_back(msg); m_pkgLogScrollToBottom = true; };
            Packager::package(cfg, logFn);
            m_isPackaging = false;
        }
        ImGui::EndDisabled();

        ImGui::SameLine();
        if (ImGui::Button(Loc::t(Loc::LocKey::CloseButton), ImVec2(80, 0))) {
            ImGui::CloseCurrentPopup();
        }

        if (m_isPackaging) {
            ImGui::SameLine();
            ImGui::Text("%s", Loc::t(Loc::LocKey::ProcessingText));
        }

        ImGui::Separator();
        std::string pkgCopyLabel = std::string(Loc::t(Loc::LocKey::MenuCopy)) + "##pkgcopy";
        if (ImGui::SmallButton(pkgCopyLabel.c_str())) {
            std::string joined;
            for (const auto& line : m_pkgLog) {
                joined += line;
                joined += '\n';
            }
            ImGui::SetClipboardText(joined.c_str());
        }
        ImGui::BeginChild("##pkglog", ImVec2(0, 0), true);
        for (const auto& line : m_pkgLog) {
            ImGui::TextUnformatted(line.c_str());
        }
        if (m_pkgLogScrollToBottom) { ImGui::SetScrollHereY(1.0f); m_pkgLogScrollToBottom = false; }
        ImGui::EndChild();

        ImGui::EndPopup();
    }
}

bool EditorManager::drawIconButton(const char* icon, const char* label, const ImVec2& btnSize,
                                   bool selected) {
    std::string combined = icon ? (std::string(icon) + "\n" + label) : std::string(label);

    ImGuiStyle& style = ImGui::GetStyle();
    ImVec2 textSize = ImGui::CalcTextSize(combined.c_str());
    float availW = btnSize.x - style.FramePadding.x * 2.0f;
    float availH = btnSize.y - style.FramePadding.y * 2.0f;

    float scale = 1.0f;
    if (textSize.x > availW && textSize.x > 0.0f) scale = (std::min)(scale, availW / textSize.x);
    if (textSize.y > availH && textSize.y > 0.0f) scale = (std::min)(scale, availH / textSize.y);
    scale = (std::max)(scale, 0.45f);

    const float baseFontSize = style.FontSizeBase > 0.0f
        ? style.FontSizeBase : ImGui::GetFontSize();
    ImGui::PushFont(nullptr, baseFontSize * scale);
    bool clicked = EditorUi::glassButton(combined.c_str(), btnSize, selected);
    ImGui::PopFont();
    return clicked;
}

template <typename T, typename... Args>
void EditorManager::tryAddObjectButton(const char* icon, const std::string& label,
                                        const std::string& defaultName,
                                        const std::shared_ptr<Instance>& parent,
                                        const ImVec2& btnSize, Args&&... args)
{
    // parentがnullでも(disabled状態のボタン等)レイアウト位置を安定させるため、描画は必ず行う。
    // 実際にインスタンスを追加するのはparentがある場合のみ。
    if (drawIconButton(icon, label.c_str(), btnSize) && parent) {
        auto obj = std::make_shared<T>(std::forward<Args>(args)...);
        obj->Name = SceneHierarchyPanel::uniqueName(parent, defaultName);
        m_history.execute(std::make_unique<AddInstanceCommand>(parent, obj));
        markDirty();
    }
}

namespace {
// computeSpawnPosは全Cubeへレイキャストするため、毎フレーム描画されるツールバーで
// 先に計算してはいけない。Vector3として使われた時(=ボタンが押されてインスタンスを
// 作る時)にだけ計算する。
struct LazySpawnPos {
    User* user;
    Instance* workspace;
    operator Vector3() const { return computeSpawnPos(user, workspace); }
};
}

void EditorManager::renderToolbar() {
    ImGuiViewport* vp = ImGui::GetMainViewport();
    const float toolbarHeight = 140.0f * m_uiLayoutScale;
    ImGui::SetNextWindowSize(ImVec2(vp->WorkSize.x, toolbarHeight), ImGuiCond_Always);

    ImGuiWindowFlags tbFlags =
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoCollapse;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,
                        ImVec2(8.0f * m_uiLayoutScale, 10.0f * m_uiLayoutScale));
    ImGui::Begin("Toolbar", nullptr, tbFlags);
    ImGui::PopStyleVar();

    renderToolbarTabs();
    // GUIタブ中だけビューポートで画面GUIを編集する（3Dのクリック操作は止める）
    m_guiEdit.active = m_toolbarCategory == ToolbarCategory::Gui;
    // GUIタブの編集中は Alt を吸着の一時オフに使うため、Alt のフリールック（マウスロック）を止める
    if (m_user) m_user->setAltLookAllowed(!m_guiEdit.active || SystemState::get().isPlaying);

    switch (m_toolbarCategory) {
        case ToolbarCategory::Basic:     renderToolbarBasic();     break;
        case ToolbarCategory::Cubes:     renderToolbarCubes();     break;
        case ToolbarCategory::Terrain:   renderToolbarTerrain();   break;
        case ToolbarCategory::Physics:   renderToolbarPhysics();   break;
        case ToolbarCategory::Character: renderToolbarCharacter(); break;
        case ToolbarCategory::Gui:       renderToolbarGui();       break;
    }

    ImGui::End();
}

void EditorManager::renderToolbarTabs() {
    const auto& colors = editorThemeColors();
    const ImVec2 tabBtnSz = ImVec2(110.0f * m_uiLayoutScale,
                                    30.0f * m_uiLayoutScale);

    auto tabButton = [&](Loc::LocKey key, ToolbarCategory cat, const char* automationId = nullptr) {
        ImGui::PushStyleColor(ImGuiCol_Button,
            (m_toolbarCategory == cat) ? colors.toolbarActive : colors.toolbarInactive);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, colors.toolbarHover);
        if (drawIconButton(nullptr, Loc::t(key), tabBtnSz, m_toolbarCategory == cat)) {
            m_toolbarCategory = cat;
        }
        if (automationId) {
            GuiAutomation::registerLastItem(automationId);
        }
        ImGui::PopStyleColor(2);
        ImGui::SameLine();
    };

    tabButton(Loc::LocKey::ToolbarTabBasic,     ToolbarCategory::Basic);
    tabButton(Loc::LocKey::ToolbarTabCubes,     ToolbarCategory::Cubes);
    tabButton(Loc::LocKey::ToolbarTabTerrain,   ToolbarCategory::Terrain, "Editor/Toolbar/TerrainTab");
    tabButton(Loc::LocKey::ToolbarTabPhysics,   ToolbarCategory::Physics, "Editor/Toolbar/PhysicsTab");
    tabButton(Loc::LocKey::ToolbarTabCharacter, ToolbarCategory::Character);
    tabButton(Loc::LocKey::ToolbarTabGui,       ToolbarCategory::Gui);

    ImGui::NewLine();
}

void EditorManager::renderToolbarBasic() {
    ViewportPanel* activeViewport = GetFocusedViewport();
    if (!activeViewport) activeViewport = GetLastFocusedViewport();
    if (!activeViewport) activeViewport = viewportPanel.get();

    const auto& colors = editorThemeColors();
    const float scale = m_uiLayoutScale;
    const ImVec2 iconBtnSz = ImVec2(78.0f * scale, 58.0f * scale);
    const ImVec2 playBtnSz = ImVec2(120.0f * scale, 58.0f * scale);
    // Play中のPause+StopはPlayボタンと同じ幅に収め、ツールバー全体の幅を変えない
    const ImVec2 playStateBtnSz = ImVec2(
        (playBtnSz.x - ImGui::GetStyle().ItemSpacing.x) * 0.5f, playBtnSz.y);

    // ---- Play方式 / Client数 / Play / Pause / Stop ----
    ImGui::BeginGroup();
    const bool localServerActive = !isEditMode() && m_activePlayMode == EditorPlayMode::LocalServer;
    const bool lockPlaySelectors = localServerActive || m_externalPlayCleanup;
    const char* playModePreview = Loc::t(Loc::LocKey::PlayModeNormal);
    switch (m_selectedPlayMode) {
        case EditorPlayMode::Normal:      playModePreview = Loc::t(Loc::LocKey::PlayModeNormal); break;
        case EditorPlayMode::PlayHere:    playModePreview = Loc::t(Loc::LocKey::PlayModeHere); break;
        case EditorPlayMode::LocalServer: playModePreview = Loc::t(Loc::LocKey::PlayModeLocalServer); break;
    }

    ImGui::SetNextItemWidth(playBtnSz.x);
    ImGui::BeginDisabled(lockPlaySelectors);
    if (ImGui::BeginCombo("##EditorPlayMode", playModePreview)) {
        auto playModeItem = [this](EditorPlayMode candidate, Loc::LocKey labelKey) {
            const bool selected = m_selectedPlayMode == candidate;
            if (ImGui::Selectable(Loc::t(labelKey), selected)) m_selectedPlayMode = candidate;
            if (selected) ImGui::SetItemDefaultFocus();
        };
        playModeItem(EditorPlayMode::Normal, Loc::LocKey::PlayModeNormal);
        playModeItem(EditorPlayMode::PlayHere, Loc::LocKey::PlayModeHere);
        playModeItem(EditorPlayMode::LocalServer, Loc::LocKey::PlayModeLocalServer);
        ImGui::EndCombo();
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", Loc::t(Loc::LocKey::PlayModeLabel));

    if (m_selectedPlayMode == EditorPlayMode::LocalServer) {
        ImGui::SameLine();
        char clientPreview[64] = {};
        std::snprintf(clientPreview, sizeof(clientPreview),
                      Loc::t(Loc::LocKey::NetworkClientCountFormat), m_networkClientCount);
        ImGui::SetNextItemWidth(112.0f * scale);
        if (ImGui::BeginCombo("##NetworkClientCount", clientPreview)) {
            for (int count = 1; count <= 8; ++count) {
                char itemLabel[64] = {};
                std::snprintf(itemLabel, sizeof(itemLabel),
                              Loc::t(Loc::LocKey::NetworkClientCountFormat), count);
                const bool selected = m_networkClientCount == count;
                if (ImGui::Selectable(itemLabel, selected)) m_networkClientCount = count;
                if (selected) ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("%s", Loc::t(Loc::LocKey::NetworkClientCountLabel));
        }
    }
    ImGui::EndDisabled();

    if (mode == EditorMode::Edit) {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.65f, 0.18f, 1.0f));
        ImGui::BeginDisabled(m_externalPlayCleanup);
        if (drawIconButton(ICON_PLAY, Loc::t(Loc::LocKey::PlayButton), playBtnSz)) {
            m_activePlayMode = m_selectedPlayMode;
            if (m_activePlayMode == EditorPlayMode::LocalServer) {
                m_connectedClientCount = 0;
                m_expectedClientCount = m_networkClientCount;
            }
            mode = EditorMode::Play;
        }
        GuiAutomation::registerLastItem("Editor/Toolbar/Play");
        ImGui::EndDisabled();
        ImGui::PopStyleColor();
    } else {
        ImGui::PushStyleColor(ImGuiCol_Button,
            mode == EditorMode::Pause ? ImVec4(0.7f, 0.55f, 0.0f, 1.0f)
                                      : ImVec4(0.4f, 0.4f, 0.4f, 1.0f));
        ImGui::BeginDisabled(localServerActive);
        if (drawIconButton(ICON_PAUSE, Loc::t(Loc::LocKey::PauseButton), playStateBtnSz))
            mode = (mode == EditorMode::Pause) ? EditorMode::Play : EditorMode::Pause;
        ImGui::EndDisabled();
        ImGui::PopStyleColor();

        ImGui::SameLine();

        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.7f, 0.18f, 0.18f, 1.0f));
        const bool stopClicked = drawIconButton(ICON_STOP, Loc::t(Loc::LocKey::StopButton), playStateBtnSz);
        GuiAutomation::registerLastItem("Editor/Toolbar/Stop");
        if (stopClicked) {
            mode = EditorMode::Edit;
            if (m_user) {
            m_user->setControlMode(User::ControlMode::Free);
                RCBN_LOG("[INFO] Stopped. Switched to Free Camera mode.");
            }
            else {
                RCBN_LOG("[???] User instance is null.");
            }

            if (viewportPanel) {
                ViewportFocusManager::getInstance().onFocusViewport(viewportPanel.get());
                ImGui::SetWindowFocus(viewportPanel->title.c_str());
            }
        }
        ImGui::PopStyleColor();

        if (localServerActive) {
            ImGui::SameLine();
            ImGui::Text(Loc::t(Loc::LocKey::NetworkClientStatus),
                        m_connectedClientCount, m_expectedClientCount);
        }
    }
    ImGui::EndGroup();

    drawToolbarMajorSeparator(scale);

    // ---- Select / Move / Resize / Rotate ----
    if (activeViewport) {
        ImGui::PushStyleColor(ImGuiCol_Button,
            activeViewport->isSelectMode() ? colors.toolbarActive : colors.toolbarInactive);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, colors.toolbarHover);
        if (drawIconButton(ICON_SELECT, Loc::t(Loc::LocKey::SelectTool), iconBtnSz,
                           activeViewport->isSelectMode())) {
            if (activeViewport->isSelectMode()) {
                activeViewport->toolNone = true;
            } else {
                activeViewport->toolNone   = false;
                activeViewport->selectOnly = true;
            }
        }
        ImGui::PopStyleColor(2);

        ImGui::SameLine();

        ImGui::PushStyleColor(ImGuiCol_Button,
            activeViewport->isMoveMode() ? colors.toolbarActive : colors.toolbarInactive);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, colors.toolbarHover);
        if (drawIconButton(ICON_MOVE, Loc::t(Loc::LocKey::MoveTool), iconBtnSz,
                           activeViewport->isMoveMode())) {
            if (activeViewport->isMoveMode()) {
                activeViewport->toolNone = true;
            } else {
                activeViewport->toolNone   = false;
                activeViewport->selectOnly = false;
                activeViewport->gizmoOp    = GizmoOperation::Move;
            }
        }
        ImGui::PopStyleColor(2);

        ImGui::SameLine();

        ImGui::PushStyleColor(ImGuiCol_Button,
            activeViewport->isResizeMode() ? colors.toolbarActive : colors.toolbarInactive);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, colors.toolbarHover);
        if (drawIconButton(ICON_RESIZE, Loc::t(Loc::LocKey::ResizeTool), iconBtnSz,
                           activeViewport->isResizeMode())) {
            if (activeViewport->isResizeMode()) {
                activeViewport->toolNone = true;
            } else {
                activeViewport->toolNone   = false;
                activeViewport->selectOnly = false;
                activeViewport->gizmoOp    = GizmoOperation::Resize;
            }
        }
        ImGui::PopStyleColor(2);

        ImGui::SameLine();
        if (ImGui::ArrowButton("##MultiResizeModeMenu", ImGuiDir_Down)) {
            ImGui::OpenPopup("##MultiResizeModePopup");
        }
        if (ImGui::BeginPopup("##MultiResizeModePopup")) {
            const bool group = activeViewport->multiResizeMode == ViewportPanel::MultiResizeMode::GroupScale;
            if (ImGui::MenuItem(Loc::t(Loc::LocKey::MultiResizeIndividual), nullptr, !group)) {
                activeViewport->multiResizeMode = ViewportPanel::MultiResizeMode::Individual;
            }
            if (ImGui::MenuItem(Loc::t(Loc::LocKey::MultiResizeGroupScale), nullptr, group)) {
                activeViewport->multiResizeMode = ViewportPanel::MultiResizeMode::GroupScale;
            }
            ImGui::EndPopup();
        }

        ImGui::SameLine();

        ImGui::PushStyleColor(ImGuiCol_Button,
            activeViewport->isRotateMode() ? colors.toolbarActive : colors.toolbarInactive);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, colors.toolbarHover);
        if (drawIconButton(ICON_ROTATE, Loc::t(Loc::LocKey::RotateTool), iconBtnSz,
                           activeViewport->isRotateMode())) {
            if (activeViewport->isRotateMode()) {
                activeViewport->toolNone = true;
            } else {
                activeViewport->toolNone   = false;
                activeViewport->selectOnly = false;
                activeViewport->gizmoOp    = GizmoOperation::Rotate;
            }
        }
        ImGui::PopStyleColor(2);

        ImGui::SameLine();

        // ---- ギズモ軸モード (ワールド/ローカル) トグル (Ctrl+L) ----
        bool isLocalMode = (activeViewport->gizmoMode == GizmoSpace::Local);
        if (drawIconButton(nullptr, isLocalMode ? Loc::t(Loc::LocKey::GizmoLocal) : Loc::t(Loc::LocKey::GizmoWorld), iconBtnSz)) {
            activeViewport->gizmoMode = isLocalMode ? GizmoSpace::World : GizmoSpace::Local;
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("%s", Loc::t(Loc::LocKey::GizmoModeTooltip));
        }
    }

    drawToolbarMajorSeparator(scale);

    // ---- スナップ / 衝突フィット ----
    if (activeViewport) {
        ImGui::TextDisabled("Snap:");
        ImGui::SameLine();
        auto compactSnapLabel = [](Loc::LocKey key) {
            std::string label = Loc::t(key);
            const std::string englishSuffix = " Snap";
            const std::string japaneseSuffix = "スナップ";
            if (label.ends_with(englishSuffix)) label.erase(label.size() - englishSuffix.size());
            if (label.ends_with(japaneseSuffix)) label.erase(label.size() - japaneseSuffix.size());
            return label;
        };
        // 3項目を縦に積んで横幅を節約する（行の左端を揃えるためチェックボックス幅を固定）
        ImGui::BeginGroup();
        auto snapRow = [&](Loc::LocKey key, const char* checkId, const char* dragLabel,
                           bool& enabled, float& value, float speed, float maxVal) {
            std::string label = compactSnapLabel(key) + checkId;
            ImGui::Checkbox(label.c_str(), &enabled);
            ImGui::SameLine(114.0f * scale);
            ImGui::SetNextItemWidth(60.0f * scale);
            if (!enabled) ImGui::BeginDisabled();
            ImGui::DragFloat(dragLabel, &value, speed, 0.001f, maxVal, "%.3f");
            if (!enabled) ImGui::EndDisabled();
        };
        snapRow(Loc::LocKey::SnapTranslate, "##snapT", "studs##snapTVal",
                activeViewport->snapTranslate, activeViewport->snapTranslateVal, 0.005f, 100.0f);
        snapRow(Loc::LocKey::SnapRotate, "##snapR", "°##snapRVal",
                activeViewport->snapRotate, activeViewport->snapRotateVal, 0.05f, 180.0f);
        snapRow(Loc::LocKey::SnapScale, "##snapS", "studs##snapSVal",
                activeViewport->snapScale, activeViewport->snapScaleVal, 0.005f, 100.0f);
        ImGui::EndGroup();
        ImGui::SameLine();
        addToolbarInlineGap(scale);
        ImGui::TextDisabled("Advanced:");
        ImGui::SameLine();
        // フィット系チェックボックスは縦に積む（横幅を増やさない）
        ImGui::BeginGroup();
        std::string cfLabel = std::string(Loc::t(Loc::LocKey::CollisionFit)) + "##cf";
        ImGui::Checkbox(cfLabel.c_str(), &activeViewport->collisionFit);
        std::string sdLabel = std::string(Loc::t(Loc::LocKey::SurfaceDrag)) + "##sd";
        ImGui::Checkbox(sdLabel.c_str(), &activeViewport->surfaceDrag);
        ImGui::EndGroup();
        ImGui::SameLine();
    }

    drawToolbarMajorSeparator(scale);

    // ---- New Cube / New Script クイックボタン ----
    if (m_workspace) {
        auto ws = m_workspace->shared_from_this();
        const LazySpawnPos spawnPos{m_user, m_workspace};
        tryAddObjectButton<Cube>(ICON_CUBE, "New Cube", "Cube", ws, iconBtnSz,
            spawnPos, Vector3(4, 1, 2));
    }
    ImGui::SameLine();
    if (drawIconButton(ICON_SCRIPT, Loc::t(Loc::LocKey::NewScriptButton), iconBtnSz) && m_workspace && hierarchyPanel) {
        hierarchyPanel->requestNewScript(m_workspace->shared_from_this());
    }

    drawToolbarMajorSeparator(scale);

    // ---- Save / Load（右端）----
    float saveLoadW = iconBtnSz.x * 2 + ImGui::GetStyle().ItemSpacing.x;
    // 右端に寄せるが、左側(New Script等)と重ならないよう現在位置を下限とする
    const float saveLoadX = std::max(ImGui::GetWindowWidth() - saveLoadW - 8.0f * scale,
                                     ImGui::GetCursorPosX());
    ImGui::SameLine(saveLoadX);

    if (drawIconButton(ICON_SAVE, Loc::t(Loc::LocKey::SaveButton), iconBtnSz)) {
        if (isEditMode()) saveCurrentScene();
        else m_showPlaySaveBlocked = true;
    }
    ImGui::SameLine();
    if (drawIconButton(ICON_LOAD, Loc::t(Loc::LocKey::LoadButton), iconBtnSz)) {
        requestSceneLoad(getPlatform().openFileDialog(sceneOpenFilters()));
    }
}

void EditorManager::renderToolbarCubes() {
    if (!m_workspace) return;
    auto ws = m_workspace->shared_from_this();
    const LazySpawnPos spawnPos{m_user, m_workspace};
    const ImVec2 btnSz(78.0f * m_uiLayoutScale, 58.0f * m_uiLayoutScale);

    tryAddObjectButton<Cube>(ICON_CUBE, "Cube", "Cube", ws, btnSz,
        spawnPos, Vector3(4, 1, 2));
    ImGui::SameLine();
    tryAddObjectButton<Cylinder>(ICON_CYLINDER, "Cylinder", "Cylinder", ws, btnSz,
        spawnPos, Vector3(1, 1, 1));
    ImGui::SameLine();
    tryAddObjectButton<TriangularPrism>(ICON_TRIANGULARPRISM, "TriangularPrism", "TriangularPrism", ws, btnSz,
        spawnPos, Vector3(1, 1, 1));
    ImGui::SameLine();
    tryAddObjectButton<Wedge>(ICON_WEDGE, "Wedge", "Wedge", ws, btnSz,
        spawnPos, Vector3(1, 1, 1));
    ImGui::SameLine();
    tryAddObjectButton<Truss>(ICON_TRUSS, "Truss", "Truss", ws, btnSz,
        spawnPos, Vector3(1, 1, 1));
    ImGui::SameLine();
    tryAddObjectButton<Seat>(ICON_SEAT, "Seat", "Seat", ws, btnSz,
        spawnPos, Vector3(1, 1, 1));
    ImGui::SameLine();
    tryAddObjectButton<Sphere>(ICON_SPHERE, "Sphere", "Sphere", ws, btnSz,
        spawnPos, Vector3(1, 1, 1));
    ImGui::SameLine();
    tryAddObjectButton<MeshCube>(ICON_MESHCUBE, "MeshCube", "MeshCube", ws, btnSz,
        spawnPos, Vector3(1, 1, 1));
    ImGui::SameLine();
    tryAddObjectButton<LiquidCube>(ICON_LIQUIDCUBE, "LiquidCube", "LiquidCube", ws, btnSz,
        spawnPos, Vector3(4, 2, 4));
    ImGui::SameLine();
    tryAddObjectButton<SpawnLocation>(ICON_SPAWNLOCATION, "SpawnLocation", "SpawnLocation", ws, btnSz,
        spawnPos);
}

void EditorManager::renderToolbarTerrain() {
    const ImVec2 btnSz(78.0f * m_uiLayoutScale, 58.0f * m_uiLayoutScale);
    const auto& colors = editorThemeColors();

    ImGui::PushStyleColor(ImGuiCol_Button,
        m_terrainBrush.active ? colors.toolbarActive : colors.toolbarInactive);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, colors.toolbarHover);
    if (drawIconButton(ICON_TERRAINBRUSH_TOGGLE, Loc::t(Loc::LocKey::TerrainBrushEdit), btnSz,
                       m_terrainBrush.active))
        m_terrainBrush.active = !m_terrainBrush.active;
    GuiAutomation::registerLastItem("Editor/Toolbar/TerrainBrush");
    ImGui::PopStyleColor(2);

    if (!m_terrainBrush.active) return;

    ImGui::SameLine();

    // Sculpt/Paint 切り替え
    {
        ImGui::PushStyleColor(ImGuiCol_Button,
            !m_terrainBrush.paintMode ? colors.toolbarActive : colors.toolbarInactive);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, colors.toolbarHover);
        if (drawIconButton(ICON_TERRAINBRUSH_TOGGLE, Loc::t(Loc::LocKey::TerrainBrushSculptTab), btnSz,
                           !m_terrainBrush.paintMode)) m_terrainBrush.paintMode = false;
        ImGui::PopStyleColor(2);
        ImGui::SameLine();

        ImGui::PushStyleColor(ImGuiCol_Button,
            m_terrainBrush.paintMode ? colors.toolbarActive : colors.toolbarInactive);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, colors.toolbarHover);
        if (drawIconButton(ICON_TERRAIN_PAINT, Loc::t(Loc::LocKey::TerrainBrushPaintTab), btnSz,
                           m_terrainBrush.paintMode)) m_terrainBrush.paintMode = true;
        ImGui::PopStyleColor(2);
        ImGui::SameLine();
    }

    if (!m_terrainBrush.paintMode) {
        auto modeButton = [&](const char* icon, Loc::LocKey key, int modeValue) {
            bool active = (m_terrainBrush.mode == modeValue);
            ImGui::PushStyleColor(ImGuiCol_Button,
                active ? colors.toolbarActive : colors.toolbarInactive);
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, colors.toolbarHover);
            if (drawIconButton(icon, Loc::t(key), btnSz, active)) m_terrainBrush.mode = modeValue;
            ImGui::PopStyleColor(2);
            ImGui::SameLine();
        };
        modeButton(ICON_TERRAIN_LOWER,  Loc::LocKey::TerrainBrushModeLower,  -1);
        modeButton(ICON_TERRAIN_SMOOTH, Loc::LocKey::TerrainBrushModeSmooth,  0);
        modeButton(ICON_TERRAIN_RAISE,  Loc::LocKey::TerrainBrushModeRaise,  +1);
    } else {
        ImGui::ColorEdit3(Loc::t(Loc::LocKey::TerrainBrushPaintColor), m_terrainBrush.paintColor);
        ImGui::SameLine();
    }

    ImGui::SetNextItemWidth(160.0f * m_uiLayoutScale);
    ImGui::SliderFloat(Loc::t(Loc::LocKey::TerrainBrushRadius), &m_terrainBrush.radius, 1.0f, 64.0f, "%.1f studs");
    ImGui::TextDisabled("%s", Loc::t(Loc::LocKey::TerrainBrushHint));
}

void EditorManager::renderToolbarPhysics() {
    Instance* sel = getSelectedInstance();
    std::shared_ptr<Instance> parent = sel ? sel->shared_from_this()
                                            : (m_workspace ? m_workspace->shared_from_this() : nullptr);
    const ImVec2 btnSz(78.0f * m_uiLayoutScale, 58.0f * m_uiLayoutScale);

    ImGui::PushStyleColor(ImGuiCol_Button, m_weldMode.active
        ? ImVec4(0.15f, 0.68f, 0.28f, 1.0f)
        : ImVec4(0.22f, 0.40f, 0.70f, 0.60f));
    if (drawIconButton(ICON_WELD, "Weld Mode", btnSz, m_weldMode.active)) {
        m_weldMode.active = !m_weldMode.active;
        m_weldMode.cube0.reset();
    }
    GuiAutomation::registerLastItem("Editor/Toolbar/WeldMode");
    ImGui::PopStyleColor();
    ImGui::SameLine();

    tryAddObjectButton<Weld>(ICON_WELD, "Weld", "Weld", parent, btnSz);
    ImGui::SameLine();
    tryAddObjectButton<Motor>(ICON_MOTOR, "Motor", "Motor", parent, btnSz);
    ImGui::SameLine();
    tryAddObjectButton<Motor6D>(ICON_MOTOR, "Motor6D", "Motor6D", parent, btnSz);
    ImGui::SameLine();
    tryAddObjectButton<Gyro>(ICON_MOTOR, "Gyro", "Gyro", parent, btnSz);
    ImGui::SameLine();
    tryAddObjectButton<Rod>(ICON_ROD, "Rod", "Rod", parent, btnSz);
    ImGui::SameLine();
    tryAddObjectButton<Rope>(ICON_ROPE, "Rope", "Rope", parent, btnSz);
    ImGui::SameLine();
    tryAddObjectButton<Spring>(ICON_SPRING, "Spring", "Spring", parent, btnSz);
    ImGui::SameLine();
    tryAddObjectButton<PrismaticConstraint>(ICON_PRISMATIC, "PrismaticConstraint", "PrismaticConstraint", parent, btnSz);
    ImGui::SameLine();
    // 親へ追加するとワールド姿勢が保たれるため、親の位置・向きに作って local を単位にする
    if (drawIconButton(ICON_ATTACHMENT, "Attachment", btnSz) && parent) {
        auto attachment = Attachment::createAtParent(*parent);
        attachment->Name = SceneHierarchyPanel::uniqueName(parent, "Attachment");
        m_history.execute(std::make_unique<AddInstanceCommand>(parent, attachment));
        markDirty();
    }
    ImGui::SameLine();
    tryAddObjectButton<Force>(ICON_FORCE, "Force", "Force", parent, btnSz);
    ImGui::SameLine();
    tryAddObjectButton<BallSocket>(ICON_BALLSOCKET, "BallSocket", "BallSocket", parent, btnSz);
    ImGui::SameLine();
    tryAddObjectButton<NoCollision>(ICON_NOCOLLISION, "NoCollision", "NoCollision", parent, btnSz);
}

void EditorManager::renderToolbarCharacter() {
    const ImVec2 btnSz(78.0f * m_uiLayoutScale, 58.0f * m_uiLayoutScale);
    Instance* sel = getSelectedInstance();

    ImGui::BeginDisabled(sel == nullptr);
    tryAddObjectButton<Humanoid>(ICON_HUMANOID, Loc::t(Loc::LocKey::AddHumanoidButton), "Humanoid",
        sel ? sel->shared_from_this() : nullptr, btnSz);
    ImGui::EndDisabled();

    ImGui::SameLine();

    if (drawIconButton(ICON_STARTERCHARACTER, Loc::t(Loc::LocKey::RigBuilderButton), btnSz) && m_workspace) {
        Vector3 spawnPos = computeSpawnPos(m_user, m_workspace);
        auto ws = m_workspace->shared_from_this();
        auto model = std::make_shared<Model>(spawnPos, Vector3(1, 1, 1));
        model->Name = SceneHierarchyPanel::uniqueName(ws, "Model");
        CharacterRig::buildDefaultRigParts(model);
        m_history.execute(std::make_unique<AddInstanceCommand>(ws, model));
        markDirty();
    }
}

void EditorManager::renderToolbarGui() {
    if (!m_workspace) return;
    const float scale = m_uiLayoutScale;
    const ImVec2 btnSz(78.0f * scale, 58.0f * scale);
    const ImVec2 alignBtnSz(58.0f * scale, 58.0f * scale);
    const auto& colors = editorThemeColors();
    auto* workspace = static_cast<Workspace*>(m_workspace);

    // ---- クイック追加: Workspace直下の画面中央へ追加して選択する ----
    auto addButton = [&](const char* icon, const char* className) {
        if (!drawIconButton(icon, className, btnSz)) return;
        if (auto gui = GuiToolbarActions::addElement(className, *workspace, &m_history)) {
            hierarchyPanel->selectedInstance = gui.get();
            hierarchyPanel->selectedInstances.clear();
            hierarchyPanel->selectedInstances.push_back(gui.get());
            markDirty();
        }
    };
    addButton(ICON_TEXT, "TextLabel");
    ImGui::SameLine();
    addButton(ICON_BUTTON, "TextButton");
    ImGui::SameLine();
    addButton(ICON_DECAL, "ImageLabel");
    ImGui::SameLine();
    addButton(ICON_DECAL, "ImageButton");

    // ---- 基準解像度（System.BaseResolution） ----
    drawToolbarMajorSeparator(scale);
    System* system = (m_system && m_system->IsA("System")) ? static_cast<System*>(m_system) : nullptr;
    ImGui::BeginGroup();
    ImGui::TextUnformatted(Loc::t(Loc::LocKey::GuiResolutionLabel));
    ImGui::BeginDisabled(system == nullptr);
    const Vector2 current = GuiToolbarActions::baseResolution(*workspace);
    const auto& presets = GuiToolbarActions::resolutionPresets();
    char preview[64];
    std::snprintf(preview, sizeof(preview), "%s  %d x %d", Loc::t(Loc::LocKey::GuiResolutionCustom),
                  static_cast<int>(current.x), static_cast<int>(current.y));
    for (const auto& preset : presets) {
        if (preset.size == current) std::snprintf(preview, sizeof(preview), "%s", preset.label);
    }
    ImGui::SetNextItemWidth(170.0f * scale);
    if (ImGui::BeginCombo("##gui_base_resolution", preview)) {
        for (const auto& preset : presets) {
            const bool selected = preset.size == current;
            if (ImGui::Selectable(preset.label, selected) && !selected && system) {
                if (GuiToolbarActions::setBaseResolution(*system, preset.size, &m_history)) markDirty();
            }
            if (selected) ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    }
    ImGui::EndDisabled();
    ImGui::EndGroup();

    // ---- 揃え・全画面化（Locked は対象外） ----
    drawToolbarMajorSeparator(scale);
    const std::vector<ScreenGuiObject*> targets = GuiToolbarActions::editableSelection(
        hierarchyPanel->selectedInstances, hierarchyPanel->selectedInstance);
    ImGui::BeginDisabled(targets.empty());
    auto alignButton = [&](const char* icon, Loc::LocKey key, GuiToolbarActions::Align align) {
        if (drawIconButton(icon, Loc::t(key), alignBtnSz) &&
            GuiToolbarActions::align(targets, *workspace, align, &m_history))
            markDirty();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("%s", Loc::t(Loc::LocKey::GuiAlignTooltip));
        ImGui::SameLine();
    };
    alignButton(ICON_ALIGN_LEFT,   Loc::LocKey::GuiAlignLeft,    GuiToolbarActions::Align::Left);
    alignButton(ICON_ALIGN_CENTER, Loc::LocKey::GuiAlignCenterX, GuiToolbarActions::Align::CenterX);
    alignButton(ICON_ALIGN_RIGHT,  Loc::LocKey::GuiAlignRight,   GuiToolbarActions::Align::Right);
    alignButton(nullptr,           Loc::LocKey::GuiAlignTop,     GuiToolbarActions::Align::Top);
    alignButton(nullptr,           Loc::LocKey::GuiAlignCenterY, GuiToolbarActions::Align::CenterY);
    alignButton(nullptr,           Loc::LocKey::GuiAlignBottom,  GuiToolbarActions::Align::Bottom);
    if (drawIconButton(ICON_EXPAND, Loc::t(Loc::LocKey::GuiFitScreen), btnSz) &&
        GuiToolbarActions::fitToScreen(targets, *workspace, &m_history))
        markDirty();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("%s", Loc::t(Loc::LocKey::GuiFitScreenTooltip));
    ImGui::EndDisabled();

    // ---- 吸着 ON/OFF ----
    drawToolbarMajorSeparator(scale);
    ImGui::PushStyleColor(ImGuiCol_Button, m_guiEdit.snap ? colors.toolbarActive : colors.toolbarInactive);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, colors.toolbarHover);
    if (drawIconButton(ICON_MAGNET, Loc::t(Loc::LocKey::GuiSnapToggle), btnSz, m_guiEdit.snap))
        m_guiEdit.snap = !m_guiEdit.snap;
    ImGui::PopStyleColor(2);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", Loc::t(Loc::LocKey::GuiSnapTooltip));
}

void EditorManager::cleanupOrphanedSelection() {
    Instance* root = m_system ? m_system : static_cast<Instance*>(m_workspace);
    auto& si = hierarchyPanel->selectedInstances;
    si.erase(std::remove_if(si.begin(), si.end(),
        [root](Instance* i){ return !treeContainsInstance(root, i); }), si.end());
    if (!treeContainsInstance(root, hierarchyPanel->selectedInstance)) {
        hierarchyPanel->selectedInstance = si.empty() ? nullptr : si.back();
    }
}

void EditorManager::openCodeEditor(const std::shared_ptr<Instance>& target) {
    if (!target || (!target->IsA("Script") && !target->IsA("TextFile") &&
                    !target->IsA("Process"))) {
        RCBN_WARN("Editor: attempted to open an unsupported auxiliary editor target");
        return;
    }

    for (auto& panel : m_codeEditors) {
        if (!panel) continue;
        auto openedTarget = panel->target();
        if (openedTarget && openedTarget.get() == target.get()) {
            panel->setOpen(true);
            ImGui::SetWindowFocus(panel->windowId().c_str());
            return;
        }
    }

    if (auto script = std::dynamic_pointer_cast<Script>(target);
        script && script->IsEmbedded) {
        std::string error;
        if (!m_embeddedScripts.ensureWorkingFile(script, error)) {
            RCBN_ERROR("Editor: failed to prepare embedded Script '" << script->getFullPath()
                       << "': " << error);
            getPlatform().showErrorDialog(
                "Embedded Script Error",
                "Unable to prepare the working file for '" + script->getFullPath() +
                    "':\n" + error);
            return;
        }
    }

    auto panel = std::make_unique<CodeEditorPanel>(target, 0, m_codeEditorFont,
                                                    m_runtimeFileSystem, m_workspace);
    applyCodeEditorAppearance(*panel);
    panel->setOnEmbeddedSourceChanged(
        [this](const std::shared_ptr<Script>& script, const std::string& source,
               std::string& error) {
            if (!m_embeddedScripts.saveEditorBuffer(script, source, error)) return false;
            markDirty();
            return true;
        });
    m_codeEditors.push_back(std::move(panel));
}

bool EditorManager::saveActiveCodeEditor() {
    for (auto& panel : m_codeEditors) {
        if (!panel || !panel->isOpen || !panel->isFocused()) continue;
        // Return true when an editor handled the shortcut even if its target
        // rejected the write; do not fall through and unexpectedly save the
        // entire scene after a document I/O error.
        panel->save();
        return true;
    }
    return false;
}

void EditorManager::closeCodeEditors() {
    m_codeEditors.clear();
}

void EditorManager::captureCodeEditorTargets() {
    m_embeddedScripts.captureSceneIdentities(m_system);
    for (auto& panel : m_codeEditors) {
        if (panel && !panel->captureTargetIdentity()) {
            RCBN_WARN("Editor: unable to capture the target of an open Code Editor panel");
        }
    }
}

void EditorManager::setWorkspace(Workspace* ws, bool preserveCodeEditors) {
    if (!preserveCodeEditors) {
        closeCodeEditors();
    }
    m_workspace                  = ws;
    for (auto& panel : m_codeEditors) {
        if (panel) panel->setWorkspace(ws);
    }
    hierarchyPanel->workspace    = ws;
    viewportPanel->onSceneWorkspaceChanged(ws);
    for (auto& secondary : secondaryViewports) {
        if (secondary) secondary->onSceneWorkspaceChanged(ws);
    }
    hierarchyPanel->selectedInstance = nullptr;
    hierarchyPanel->selectedInstances.clear();
    m_history.clear();
    m_isDirty = false;

    if (!preserveCodeEditors) return;

    m_embeddedScripts.rebindAfterSceneReload(m_system);
    for (auto& panel : m_codeEditors) {
        if (!panel) continue;
        panel->setRuntimeFileSystem(m_runtimeFileSystem);
        panel->setWorkspace(m_workspace);

        std::shared_ptr<Instance> target;
        std::function<void(Instance*)> findTarget = [&](Instance* parent) {
            if (!parent || target) return;
            for (const auto& [name, child] : parent->getChildren()) {
                (void)name;
                if (!child) continue;
                if (child->getFullPath() == panel->targetPath() &&
                    child->getClassName() == panel->targetClassName()) {
                    target = child;
                    return;
                }
                findTarget(child.get());
                if (target) return;
            }
        };
        findTarget(m_system);

        if (!panel->rebindTarget(target)) {
            RCBN_WARN("Editor: closing Code Editor panel because its target was not restored: "
                      << panel->targetPath());
            panel->setOpen(false);
        }
    }
}

Instance* EditorManager::getSelectedInstance() {
    cleanupOrphanedSelection();
    return hierarchyPanel ? hierarchyPanel->selectedInstance : nullptr;
}

void EditorManager::setViewportSceneRenderer(ViewportSceneRenderer* renderer) {
    if (viewportPanel) {
        viewportPanel->setSceneRenderer(renderer);
    }
    for (auto& panel : secondaryViewports) {
        if (panel) panel->setSceneRenderer(renderer);
    }
}

void EditorManager::setImagePreviewProvider(ImagePreviewProvider* provider) {
    if (propertiesPanel) propertiesPanel->m_imagePreviewProvider = provider;
    if (contentBrowserPanel) contentBrowserPanel->m_imagePreviewProvider = provider;
}

void EditorManager::beginImGuiFrame() {
    GuiAutomation::beforeNewFrame();
    if (!m_user) {
        RCBN_ERROR("EditorManager::beginImGuiFrame: User is null");
    } else {
        pinImGuiMouseToRotationAnchor(*m_user);
    }
    ImGui::NewFrame();
    GuiAutomation::afterNewFrame();
    // ImGui NewFrame shows the OS cursor; hide and recapture immediately so
    // rotation keeps the pointer locked for the rest of the frame.
    if (!m_user) {
        RCBN_ERROR("EditorManager::beginImGuiFrame: User is null");
    } else {
        const bool gameplayHovered = viewportPanel && viewportPanel->isHoveringViewport;
        applyFrameCursor(*m_user, gameplayHovered);
    }
}

void EditorManager::renderImGuiPanels() {
    FrameProfiler::Scope panels("ui.renderPanels");
    render();
}

ImDrawData* EditorManager::finishImGuiFrame() {
    // ImGui restores its own cursor during NewFrame; apply the game's cursor
    // at the end of the frame only while the primary gameplay viewport is hot.
    if (!m_user) {
        RCBN_ERROR("EditorManager::finishImGuiFrame: User is null");
    } else {
        const bool gameplayHovered = viewportPanel && viewportPanel->isHoveringViewport;
        applyFrameCursor(*m_user, gameplayHovered);
    }
    ImGui::Render();
    return ImGui::GetDrawData();
}

void IEditorManager::renderNavMeshBuildOverlay() {
    const bool isActive = PathfindingService::IsBuildActive();
    const std::string title =
        std::string(Loc::t(Loc::LocKey::NavMeshBuildTitle)) + "###NavMeshBuildProgress";

    if (isActive) {
        ImGui::OpenPopup(title.c_str());
    }

    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    if (viewport) {
        ImGui::SetNextWindowPos(viewport->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    }
    ImGui::SetNextWindowSize(ImVec2(420.0f, 0.0f), ImGuiCond_Always);

    if (!ImGui::BeginPopupModal(
            title.c_str(), nullptr,
            ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove)) {
        return;
    }

    if (!isActive) {
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        return;
    }

    const float progress = std::clamp(PathfindingService::GetBuildProgress(), 0.0f, 1.0f);
    ImGui::TextUnformatted(Loc::t(Loc::LocKey::NavMeshBuildMessage));
    ImGui::Spacing();
    ImGui::Text("%s: %d%%",
                Loc::t(Loc::LocKey::NavMeshBuildProgress),
                static_cast<int>(progress * 100.0f + 0.5f));
    ImGui::ProgressBar(progress, ImVec2(-1.0f, 0.0f), "");
    ImGui::EndPopup();
}

// ===================================================
//  カスタムテーマ（ダークエディター調）
// ===================================================
void EditorManager::updateResponsiveScale() {
    ImGuiViewport* viewport = ImGui::GetMainViewport();
    const float dpiScale = (viewport && viewport->DpiScale > 0.0f)
        ? viewport->DpiScale
        : 1.0f;

    // 1920px 幅で従来の密度になることを基準にする。高DPIかつ表示領域が
    // 狭い場合はフォントと各種余白を同じ比率で縮め、タブやツールバーが
    // DPI倍率だけで必要以上に広がらないようにする。
    constexpr float REFERENCE_WIDTH = 1920.0f;
    constexpr float MIN_FIT_SCALE = 0.55f;
    const float workWidth = viewport
        ? (std::max)(viewport->WorkSize.x, 1.0f)
        : REFERENCE_WIDTH;
    const float fitScale = (std::max)(
        (std::min)(1.0f, workWidth / (REFERENCE_WIDTH * dpiScale)),
        MIN_FIT_SCALE);

    m_uiLayoutScale = dpiScale * fitScale;

    ImGuiStyle& style = ImGui::GetStyle();

    // ConfigDpiScaleFonts による FontScaleDpi と組み合わせ、実効フォント倍率を
    // m_uiLayoutScale と一致させる。これによりドッキングタブ、タイトルバー、
    // メニュー、ツリー、入力欄、コンソールにも同じ補正が適用される。
    style.FontScaleMain = fitScale;

    // ScaleAllSizes() は呼ぶたびに値が累積するため使わず、基準値から毎フレーム
    // 再計算する。モニター間移動やウィンドウサイズ変更にも即座に追従できる。
    style.WindowPadding     = ImVec2(8.0f * m_uiLayoutScale, 8.0f * m_uiLayoutScale);
    style.WindowMinSize     = ImVec2(32.0f * m_uiLayoutScale, 32.0f * m_uiLayoutScale);
    style.FramePadding      = ImVec2(6.0f * m_uiLayoutScale, 4.0f * m_uiLayoutScale);
    style.ItemSpacing       = ImVec2(8.0f * m_uiLayoutScale, 5.0f * m_uiLayoutScale);
    style.ItemInnerSpacing  = ImVec2(4.0f * m_uiLayoutScale, 4.0f * m_uiLayoutScale);
    style.CellPadding       = ImVec2(4.0f * m_uiLayoutScale, 2.0f * m_uiLayoutScale);
    style.IndentSpacing     = 21.0f * m_uiLayoutScale;
    style.ColumnsMinSpacing = 6.0f * m_uiLayoutScale;
    style.ScrollbarSize     = 14.0f * m_uiLayoutScale;
    style.GrabMinSize       = 12.0f * m_uiLayoutScale;

    // 角丸の基準値はテーマごとに異なる（Frutigerはガラス調で大きめ）。
    const bool frutiger = m_theme == EditorTheme::Frutiger;
    style.WindowRounding    = 0.0f;
    style.FrameRounding     = (frutiger ? 5.0f : 2.0f) * m_uiLayoutScale;
    style.PopupRounding     = (frutiger ? 6.0f : 2.0f) * m_uiLayoutScale;
    style.ScrollbarRounding = (frutiger ? 6.0f : 3.0f) * m_uiLayoutScale;
    style.GrabRounding      = (frutiger ? 5.0f : 2.0f) * m_uiLayoutScale;
    style.TabRounding       = (frutiger ? 5.0f : 1.0f) * m_uiLayoutScale;

    // 細線はDPI倍率で太くせず、既存の視覚的な軽さを維持する。
    style.WindowBorderSize = 1.0f;
    style.ChildBorderSize  = 1.0f;
    style.PopupBorderSize  = 1.0f;
    style.FrameBorderSize  = 0.0f;
}

void EditorManager::setTheme(EditorTheme theme) {
    m_theme = theme;
    applyTheme();
}

void EditorManager::applyCollisionFitPassStuds() {
    if (viewportPanel) {
        viewportPanel->collisionFitPassStuds = m_collisionFitPassStuds;
    }
    else {
        RCBN_ERROR("EditorManager: cannot apply collision fit pass distance because the main viewport is missing");
    }
    for (const auto& viewport : secondaryViewports) {
        if (!viewport) {
            RCBN_ERROR("EditorManager: secondary viewport is null while applying collision fit pass distance");
            continue;
        }
        viewport->collisionFitPassStuds = m_collisionFitPassStuds;
    }
}

void EditorManager::applyCodeEditorAppearance(CodeEditorPanel& panel) {
    panel.setAppearance(m_codeFontSize, m_codeIndentSize, m_codeUseSpaces);
    panel.setFontSizeChangedCallback([this](float size) {
        setCodeFontSize(size);
    });
}

void EditorManager::applyCodeEditorAppearance() {
    for (const auto& panel : m_codeEditors) {
        if (!panel) {
            RCBN_ERROR("EditorManager: code editor panel is null while applying appearance");
            continue;
        }
        applyCodeEditorAppearance(*panel);
    }
}

void EditorManager::setCollisionFitPassStuds(float studs) {
    if (!std::isfinite(studs) || studs < 0.0f) {
        RCBN_WARN("EditorManager: invalid collision fit pass distance " << studs
                  << "; keeping " << m_collisionFitPassStuds);
        return;
    }
    float clamped = studs;
    if (clamped > 20.0f) {
        RCBN_WARN("EditorManager: collision fit pass distance " << studs
                  << " is above 20; clamping");
        clamped = 20.0f;
    }
    m_collisionFitPassStuds = clamped;
    applyCollisionFitPassStuds();
}

void EditorManager::setCodeFontSize(float size) {
    if (!std::isfinite(size)) {
        RCBN_WARN("EditorManager: invalid code font size " << size
                  << "; keeping " << m_codeFontSize);
        return;
    }
    float clamped = size;
    if (clamped < 10.0f) {
        RCBN_WARN("EditorManager: code font size " << size << " is below 10; clamping");
        clamped = 10.0f;
    }
    else if (clamped > 34.0f) {
        RCBN_WARN("EditorManager: code font size " << size << " is above 34; clamping");
        clamped = 34.0f;
    }
    m_codeFontSize = clamped;
    applyCodeEditorAppearance();
}

void EditorManager::setCodeIndentSize(int size) {
    int clamped = size;
    if (size < 1) {
        RCBN_WARN("EditorManager: code indent size " << size << " is below 1; clamping");
        clamped = 1;
    }
    else if (size > 16) {
        RCBN_WARN("EditorManager: code indent size " << size << " is above 16; clamping");
        clamped = 16;
    }
    m_codeIndentSize = clamped;
    applyCodeEditorAppearance();
}

void EditorManager::setCodeUseSpaces(bool useSpaces) {
    m_codeUseSpaces = useSpaces;
    applyCodeEditorAppearance();
}

constexpr float SETTINGS_NUMERIC_FIELD_WIDTH = 120.0f;

static bool drawSettingsFloatBox(
    const char* id,
    float& value,
    const char* format,
    const char* unit,
    const char* label)
{
    ImGui::SetNextItemWidth(SETTINGS_NUMERIC_FIELD_WIDTH);
    const bool changed = ImGui::InputFloat(id, &value, 0.0f, 0.0f, format);
    if (unit != nullptr && unit[0] != '\0') {
        ImGui::SameLine();
        ImGui::TextUnformatted(unit);
    }
    ImGui::SameLine();
    ImGui::TextUnformatted(label);
    return changed;
}

static bool drawSettingsIntBox(
    const char* id,
    int& value,
    const char* unit,
    const char* label)
{
    ImGui::SetNextItemWidth(SETTINGS_NUMERIC_FIELD_WIDTH);
    const bool changed = ImGui::InputInt(id, &value, 0, 0);
    if (unit != nullptr && unit[0] != '\0') {
        ImGui::SameLine();
        ImGui::TextUnformatted(unit);
    }
    ImGui::SameLine();
    ImGui::TextUnformatted(label);
    return changed;
}

void EditorManager::renderSettingsWindow() {
    if (!m_showSettingsWindow) {
        return;
    }

    const std::string title = std::string(Loc::t(Loc::LocKey::MenuSettings)) + "###EditorSettings";
    ImGui::SetNextWindowSize(ImVec2(420.0f, 360.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin(title.c_str(), &m_showSettingsWindow)) {
        ImGui::End();
        return;
    }

    if (ImGui::BeginTabBar("##EditorSettingsTabs")) {
        if (ImGui::BeginTabItem(Loc::t(Loc::LocKey::SettingsTabGeneral))) {
            const bool isJa = Loc::getLanguage() == Loc::Lang::JA;
            if (ImGui::RadioButton(Loc::t(Loc::LocKey::LanguageJapanese), isJa)) {
                Loc::setLanguage(Loc::Lang::JA);
            }
            ImGui::SameLine();
            if (ImGui::RadioButton(Loc::t(Loc::LocKey::LanguageEnglish), !isJa)) {
                Loc::setLanguage(Loc::Lang::EN);
            }

            ImGui::Separator();
            ImGui::Text("%s", Loc::t(Loc::LocKey::SettingsTheme));
            if (ImGui::RadioButton(Loc::t(Loc::LocKey::ThemeClassic), m_theme == EditorTheme::Classic)) {
                setTheme(EditorTheme::Classic);
            }
            ImGui::SameLine();
            if (ImGui::RadioButton(Loc::t(Loc::LocKey::ThemeFrutiger), m_theme == EditorTheme::Frutiger)) {
                setTheme(EditorTheme::Frutiger);
            }

            ImGui::Separator();
            bool vsync = vsyncEnabled();
            if (ImGui::Checkbox(Loc::t(Loc::LocKey::SettingsVSync), &vsync)) {
                setVSyncEnabled(vsync);
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("%s", Loc::t(Loc::LocKey::SettingsVSyncTooltip));
            }

#if RCBN_ENABLE_PROCESS
            if (ImGui::Button(Loc::t(Loc::LocKey::SettingsSelectProcessCompiler))) {
                if (m_processCompilerSelectionAction) {
                    m_processCompilerSelectionAction();
                }
                else {
                    RCBN_ERROR("EditorManager: Process compiler selection action is unset");
                }
            }
#endif
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem(Loc::t(Loc::LocKey::SettingsTabCamera))) {
            if (!m_user) {
                RCBN_ERROR("Cannot edit scene camera speed copy setting: User is unset");
            }
            else {
                bool copySpeeds = m_user->copySceneCameraSpeedsEnabled();
                if (ImGui::Checkbox(Loc::t(Loc::LocKey::SettingsCopySceneCameraSpeeds), &copySpeeds)) {
                    m_user->setCopySceneCameraSpeedsEnabled(copySpeeds);
                }
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("%s", Loc::t(Loc::LocKey::SettingsCopySceneCameraSpeedsTooltip));
                }
            }
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem(Loc::t(Loc::LocKey::SettingsTabGizmo))) {
            if (!m_user) {
                RCBN_ERROR("Cannot edit gizmo size: User is unset");
            }
            else {
                float gizmoSize = m_user->gizmoSize;
                if (drawSettingsFloatBox(
                        "##SettingsGizmoSize",
                        gizmoSize,
                        "%.3f",
                        nullptr,
                        Loc::t(Loc::LocKey::SettingsGizmoSize))) {
                    if (!std::isfinite(gizmoSize)) {
                        RCBN_WARN("EditorManager: rejected non-finite gizmo size");
                    }
                    else {
                        m_user->gizmoSize = std::clamp(gizmoSize, 0.05f, 0.50f);
                    }
                }
            }

            float passStuds = m_collisionFitPassStuds;
            if (drawSettingsFloatBox(
                    "##SettingsCollisionFitPassStuds",
                    passStuds,
                    "%.3f",
                    "studs",
                    Loc::t(Loc::LocKey::SettingsCollisionFitPassStuds))) {
                if (!std::isfinite(passStuds)) {
                    RCBN_WARN("EditorManager: rejected non-finite collision fit pass distance");
                }
                else {
                    setCollisionFitPassStuds(passStuds);
                }
            }
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem(Loc::t(Loc::LocKey::SettingsTabEditor))) {
            float fontSize = m_codeFontSize;
            if (drawSettingsFloatBox(
                    "##SettingsCodeFontSize",
                    fontSize,
                    "%.0f",
                    "px",
                    Loc::t(Loc::LocKey::SettingsCodeFontSize))) {
                if (!std::isfinite(fontSize)) {
                    RCBN_WARN("EditorManager: rejected non-finite code font size");
                }
                else {
                    setCodeFontSize(fontSize);
                }
            }

            int indentSize = m_codeIndentSize;
            if (drawSettingsIntBox(
                    "##SettingsCodeIndentSize",
                    indentSize,
                    nullptr,
                    Loc::t(Loc::LocKey::SettingsCodeIndentSize))) {
                setCodeIndentSize(indentSize);
            }

            bool useSpaces = m_codeUseSpaces;
            if (ImGui::Checkbox(Loc::t(Loc::LocKey::SettingsCodeUseSpaces), &useSpaces)) {
                setCodeUseSpaces(useSpaces);
            }
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }

    ImGui::End();
}

void EditorManager::applyTheme() {
    // 色を既定へ戻してからテーマ固有色を上書きする（切替時に前テーマの色を残さない）。
    ImGui::StyleColorsDark();
    g_activeTheme = m_theme;
    if (m_theme == EditorTheme::Frutiger) {
        EditorUi::setGlassPalette(EditorUi::frutigerGlassPalette());
        applyFrutigerTheme();
    } else {
        EditorUi::setGlassPalette(EditorUi::classicGlassPalette());
        applyClassicTheme();
    }
}

void EditorManager::applyClassicTheme() {
    ImGuiStyle& style = ImGui::GetStyle();
    style.TabBarOverlineSize = 2.0f;

    style.WindowRounding    = 0.0f;
    style.FrameRounding     = 2.0f;
    style.PopupRounding     = 2.0f;
    style.ScrollbarRounding = 3.0f;
    style.GrabRounding      = 2.0f;
    style.TabRounding       = 1.0f;
    style.WindowBorderSize  = 1.0f;
    style.FrameBorderSize   = 1.0f;
    style.ItemSpacing       = ImVec2(7, 4);
    style.FramePadding      = ImVec2(6, 4);

    ImVec4* c = style.Colors;

    c[ImGuiCol_WindowBg]          = ImVec4(0.075f, 0.105f, 0.25f, 1.0f);
    c[ImGuiCol_ChildBg]           = ImVec4(0.065f, 0.090f, 0.21f, 1.0f);
    c[ImGuiCol_PopupBg]           = ImVec4(0.075f, 0.095f, 0.22f, 0.98f);
    c[ImGuiCol_Border]            = ImVec4(0.18f, 0.22f, 0.32f, 1.0f);
    c[ImGuiCol_MenuBarBg]         = ImVec4(0.08f, 0.09f, 0.11f, 1.0f);

    c[ImGuiCol_Header]            = ImVec4(0.13f, 0.24f, 0.43f, 0.70f);
    c[ImGuiCol_HeaderHovered]     = ImVec4(0.20f, 0.35f, 0.62f, 0.78f);
    c[ImGuiCol_HeaderActive]      = ImVec4(0.23f, 0.42f, 0.78f, 1.0f);

    c[ImGuiCol_Button]            = ImVec4(0.10f, 0.23f, 0.50f, 1.0f);
    c[ImGuiCol_ButtonHovered]     = ImVec4(0.16f, 0.35f, 0.70f, 1.0f);
    c[ImGuiCol_ButtonActive]      = ImVec4(0.075f, 0.19f, 0.43f, 1.0f);

    c[ImGuiCol_FrameBg]           = ImVec4(0.055f, 0.075f, 0.14f, 1.0f);
    c[ImGuiCol_FrameBgHovered]    = ImVec4(0.10f, 0.14f, 0.24f, 1.0f);
    c[ImGuiCol_FrameBgActive]     = ImVec4(0.16f, 0.24f, 0.38f, 1.0f);

    // Dock tabs intentionally use a lighter version of the button glass palette:
    // dark inactive panes, a clear active pane, and a blue-white top reflection.
    c[ImGuiCol_Tab]               = ImVec4(0.040f, 0.075f, 0.19f, 1.0f);
    c[ImGuiCol_TabHovered]        = ImVec4(0.10f, 0.22f, 0.48f, 1.0f);
    c[ImGuiCol_TabSelected]       = ImVec4(0.12f, 0.29f, 0.62f, 1.0f);
    c[ImGuiCol_TabSelectedOverline] = ImVec4(0.58f, 0.82f, 1.0f, 0.96f);
    c[ImGuiCol_TabDimmed]         = ImVec4(0.030f, 0.055f, 0.14f, 1.0f);
    c[ImGuiCol_TabDimmedSelected] = ImVec4(0.085f, 0.19f, 0.42f, 1.0f);
    c[ImGuiCol_TabDimmedSelectedOverline] = ImVec4(0.38f, 0.62f, 0.92f, 0.80f);

    c[ImGuiCol_NavHighlight]       = ImVec4(0.34f, 0.62f, 1.0f, 0.90f);

    // Panel headers stay understated: the light border is their reflection while
    // panel contents remain flat and dark.
    c[ImGuiCol_TitleBg]           = ImVec4(0.035f, 0.060f, 0.15f, 1.0f);
    c[ImGuiCol_TitleBgActive]     = ImVec4(0.065f, 0.145f, 0.33f, 1.0f);
    c[ImGuiCol_TitleBgCollapsed]  = ImVec4(0.035f, 0.060f, 0.15f, 0.88f);

    c[ImGuiCol_Text]              = ImVec4(0.95f, 0.97f, 1.0f, 1.0f);
    c[ImGuiCol_TextDisabled]      = ImVec4(0.46f, 0.51f, 0.62f, 1.0f);

    c[ImGuiCol_ScrollbarBg]       = ImVec4(0.09f, 0.10f, 0.12f, 1.0f);
    c[ImGuiCol_ScrollbarGrab]     = ImVec4(0.30f, 0.35f, 0.45f, 1.0f);
    c[ImGuiCol_ScrollbarGrabHovered] = ImVec4(0.38f, 0.44f, 0.56f, 1.0f);
    c[ImGuiCol_ScrollbarGrabActive]  = ImVec4(0.44f, 0.52f, 0.68f, 1.0f);

    c[ImGuiCol_Separator]         = ImVec4(0.18f, 0.22f, 0.32f, 0.75f);
    c[ImGuiCol_SeparatorHovered]  = ImVec4(0.30f, 0.50f, 0.82f, 0.78f);
    c[ImGuiCol_SeparatorActive]   = ImVec4(0.30f, 0.50f, 0.82f, 1.0f);

    c[ImGuiCol_DockingPreview]    = ImVec4(0.30f, 0.55f, 0.95f, 0.48f);
    c[ImGuiCol_DockingEmptyBg]    = ImVec4(0.08f, 0.09f, 0.11f, 1.0f);
}

void EditorManager::applyFrutigerTheme() {
    ImGuiStyle& style = ImGui::GetStyle();

    style.WindowRounding    = 0.0f;
    style.FrameRounding     = 5.0f;
    style.PopupRounding     = 6.0f;
    style.ScrollbarRounding = 6.0f;
    style.GrabRounding      = 5.0f;
    style.TabRounding       = 5.0f;
    style.WindowBorderSize  = 1.0f;
    style.FrameBorderSize   = 1.0f;
    style.TabBarOverlineSize = 3.0f;
    style.ItemSpacing       = ImVec2(7, 4);
    style.FramePadding      = ImVec2(6, 4);

    ImVec4* c = style.Colors;

    // 淡い空色の面 + 濃紺の文字。
    c[ImGuiCol_WindowBg]          = ImVec4(0.80f, 0.91f, 0.98f, 1.0f);
    c[ImGuiCol_ChildBg]           = ImVec4(0.88f, 0.95f, 1.00f, 1.0f);
    c[ImGuiCol_PopupBg]           = ImVec4(0.92f, 0.97f, 1.00f, 0.98f);
    c[ImGuiCol_Border]            = ImVec4(0.55f, 0.74f, 0.90f, 1.0f);
    c[ImGuiCol_MenuBarBg]         = ImVec4(0.72f, 0.87f, 0.97f, 1.0f);

    c[ImGuiCol_Header]            = ImVec4(0.55f, 0.78f, 0.97f, 0.55f);
    c[ImGuiCol_HeaderHovered]     = ImVec4(0.45f, 0.72f, 0.97f, 0.70f);
    c[ImGuiCol_HeaderActive]      = ImVec4(0.32f, 0.62f, 0.95f, 0.85f);

    c[ImGuiCol_Button]            = ImVec4(0.45f, 0.74f, 0.96f, 1.0f);
    c[ImGuiCol_ButtonHovered]     = ImVec4(0.56f, 0.82f, 1.00f, 1.0f);
    c[ImGuiCol_ButtonActive]      = ImVec4(0.28f, 0.58f, 0.88f, 1.0f);

    c[ImGuiCol_FrameBg]           = ImVec4(0.96f, 0.99f, 1.00f, 1.0f);
    c[ImGuiCol_FrameBgHovered]    = ImVec4(0.88f, 0.95f, 1.00f, 1.0f);
    c[ImGuiCol_FrameBgActive]     = ImVec4(0.80f, 0.91f, 1.00f, 1.0f);

    // アクティブタブは青く発光、非アクティブは灰みの水色。
    c[ImGuiCol_Tab]               = ImVec4(0.70f, 0.77f, 0.84f, 1.0f);
    c[ImGuiCol_TabHovered]        = ImVec4(0.45f, 0.72f, 0.97f, 1.0f);
    c[ImGuiCol_TabSelected]       = ImVec4(0.25f, 0.62f, 1.00f, 1.0f);
    c[ImGuiCol_TabSelectedOverline] = ImVec4(0.80f, 0.97f, 1.0f, 1.0f);
    c[ImGuiCol_TabDimmed]         = ImVec4(0.66f, 0.72f, 0.78f, 1.0f);
    c[ImGuiCol_TabDimmedSelected] = ImVec4(0.58f, 0.70f, 0.82f, 1.0f);
    c[ImGuiCol_TabDimmedSelectedOverline] = ImVec4(0.80f, 0.90f, 0.97f, 0.90f);

    c[ImGuiCol_NavHighlight]      = ImVec4(0.20f, 0.52f, 0.95f, 0.90f);

    c[ImGuiCol_TitleBg]           = ImVec4(0.68f, 0.74f, 0.80f, 1.0f);
    c[ImGuiCol_TitleBgActive]     = ImVec4(0.30f, 0.64f, 1.00f, 1.0f);
    c[ImGuiCol_TitleBgCollapsed]  = ImVec4(0.68f, 0.74f, 0.80f, 0.88f);

    c[ImGuiCol_Text]              = ImVec4(0.06f, 0.14f, 0.28f, 1.0f);
    c[ImGuiCol_TextDisabled]      = ImVec4(0.45f, 0.54f, 0.64f, 1.0f);

    c[ImGuiCol_ScrollbarBg]       = ImVec4(0.84f, 0.92f, 0.98f, 1.0f);
    c[ImGuiCol_ScrollbarGrab]     = ImVec4(0.56f, 0.72f, 0.88f, 1.0f);
    c[ImGuiCol_ScrollbarGrabHovered] = ImVec4(0.45f, 0.65f, 0.86f, 1.0f);
    c[ImGuiCol_ScrollbarGrabActive]  = ImVec4(0.32f, 0.56f, 0.84f, 1.0f);

    c[ImGuiCol_Separator]         = ImVec4(0.55f, 0.72f, 0.88f, 0.80f);
    c[ImGuiCol_SeparatorHovered]  = ImVec4(0.30f, 0.60f, 0.95f, 0.80f);
    c[ImGuiCol_SeparatorActive]   = ImVec4(0.20f, 0.52f, 0.95f, 1.0f);

    c[ImGuiCol_CheckMark]         = ImVec4(0.12f, 0.45f, 0.90f, 1.0f);
    c[ImGuiCol_SliderGrab]        = ImVec4(0.30f, 0.62f, 0.95f, 1.0f);
    c[ImGuiCol_SliderGrabActive]  = ImVec4(0.18f, 0.50f, 0.90f, 1.0f);
    c[ImGuiCol_TextSelectedBg]    = ImVec4(0.30f, 0.62f, 1.0f, 0.35f);

    c[ImGuiCol_DockingPreview]    = ImVec4(0.25f, 0.60f, 1.00f, 0.45f);
    c[ImGuiCol_DockingEmptyBg]    = ImVec4(0.72f, 0.85f, 0.95f, 1.0f);
}
