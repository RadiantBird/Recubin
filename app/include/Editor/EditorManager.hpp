#pragma once
#include <Editor/IEditorManager.hpp>
#include <Editor/EditorPanel.hpp>
#include <Editor/CommandHistory.hpp>
#include <Editor/ConsolePanel.hpp>
#include <Editor/SceneHierarchyPanel.hpp>
#include <Editor/PropertiesPanel.hpp>
#include <Editor/ContentBrowserPanel.hpp>
#include <Editor/AssetDialogs.hpp>
#include <Editor/ViewportPanel.hpp>
#include <Editor/AnimationEditorPanel.hpp>
#include <Editor/WelcomePanel.hpp>
#include <Editor/ProfilerPanel.hpp>
#include <Editor/AudioDebugPanel.hpp>
#include <Editor/CollisionGroupsPanel.hpp>
#include <Editor/CodeEditorPanel.hpp>
#include <Editor/EmbeddedScriptWorkspace.hpp>
#include <Editor/ViewportFocusManager.hpp>
#include <Instances/Workspace.hpp>
#include <Core/User.hpp>
#include <Core/SceneLoader.hpp>
#include <Editor/AutosaveManager.hpp>
#include <memory>
#include <cstdint>
#include <string>
#include <vector>
#include <filesystem>
#include <unordered_map>
#include <tuple>
#include <utility>
#include <unordered_set>
#include <optional>
#include <chrono>
#include <Util/RuntimeFileSystem.hpp>
#include <include/imgui/imgui.h>

// ===================================================
//  エディターの実行モード
// ===================================================
enum class EditorMode {
    Edit,   // 物理/スクリプト 停止
    Play,   // 実行中
    Pause   // ポーズ中
};

// ===================================================
//  テストプレイの起動方式
// ===================================================
// エディターUIのテーマ。Classic=紺色、Frutiger=淡い空色のガラス調。
enum class EditorTheme {
    Classic,
    Frutiger,
};

enum class EditorPlayMode {
    Normal,
    PlayHere,
    LocalServer
};

// ===================================================
//  ツールバーのカテゴリタブ
// ===================================================
enum class ToolbarCategory {
    Basic,
    Cubes,
    Terrain,
    Physics,
    Character,
    Gui
};

// ===================================================
//  EditorManager  — 全パネルを所有・管理するクラス
// ===================================================
class EditorManager {
public:
    EditorMode mode = EditorMode::Edit;

    // 各パネル（所有権あり）
    std::unique_ptr<ConsolePanel>        consolePanel;
    std::unique_ptr<SceneHierarchyPanel> hierarchyPanel;
    std::unique_ptr<PropertiesPanel>     propertiesPanel;
    std::unique_ptr<ContentBrowserPanel> contentBrowserPanel;
    std::unique_ptr<ViewportPanel>       viewportPanel;
    std::unique_ptr<AnimationEditorPanel> animationPanel;
    std::unique_ptr<WelcomePanel>        welcomePanel;
    std::unique_ptr<ProfilerPanel>       profilerPanel;
    std::unique_ptr<AudioDebugPanel>     audioDebugPanel;
    std::unique_ptr<CollisionGroupsPanel> collisionGroupsPanel;

    // アセット(.rcaet)の書き出しダイアログと取り込みフロー
    AssetDialogs                         m_assetDialogs;

    // GUI automation hook; uses the same Save As implementation as the File menu.
    bool saveSceneAsForAutomation(const std::string& target, bool copyAssets);

    // セカンダリビューポート（複数可）
    std::vector<std::unique_ptr<ViewportPanel>> secondaryViewports;
    void openSecondaryViewport(Workspace* ws);
    void closeSecondaryViewports();

    bool isAnyViewportHovered() const;
    Instance* getSelectedInstance();

    // 起動時にmain.cppが決定したシーンパスが入る(前回開いていたシーン、または
    // ユーザーがダイアログで選択したシーン)。construct直後にmain.cppが設定する
    std::string scenePath;
    enum class PendingSceneKind { Formal, New, Recovery };
    struct PendingSceneRequest {
        bool active = false;
        PendingSceneKind kind = PendingSceneKind::Formal;
        std::string sourcePath;
        std::string logicalPath;
        bool markDirty = false;
        bool preserveWelcome = false;
    };
    PendingSceneRequest pendingScene;

    EditorManager(Workspace* workspace, User* user, Instance* system,
                  const std::filesystem::path& autosaveRoot,
                  ImFont* codeEditorFont = nullptr,
                  RuntimeFileSystem* runtimeFileSystem = nullptr);

    // DockSpace + 全パネルを描画する（ImGui フレーム内で呼ぶ）
    void render();

    // Stop 後の workspace リロード時に全パネルのポインタを一括更新する
    void setWorkspace(Workspace* ws, bool preserveCodeEditors = false);
    // Host-owned renderer shared by primary and secondary viewports.
    void setViewportSceneRenderer(ViewportSceneRenderer* renderer);
    void setImagePreviewProvider(ImagePreviewProvider* provider);
    bool consumeConfirmedClose();
    void captureCodeEditorTargets();
    // Runtime TextFile overlay service is owned by LuauEngine and may be
    // replaced when a scene is loaded; the code editor keeps only a borrow.
    void setRuntimeFileSystem(RuntimeFileSystem* runtimeFileSystem) {
        m_runtimeFileSystem = runtimeFileSystem;
    }

    // ViewportPanel の FBO へ 3D シーン描画を開始する前に呼ぶ
    // ImGui frame phases used by the SDL host.
    void beginImGuiFrame();
    void renderImGuiPanels();
    ImDrawData* finishImGuiFrame();

    // 現在のモード取得
    bool isEditMode()  const { return mode == EditorMode::Edit;  }
    bool isPlayMode()  const { return mode == EditorMode::Play;  }
    bool isPauseMode() const { return mode == EditorMode::Pause; }

    // テストプレイ設定。selected は次回起動用、active は直近の起動要求を保持する。
    EditorPlayMode selectedPlayMode() const;
    void setSelectedPlayMode(EditorPlayMode playMode);
    EditorPlayMode activePlayMode() const;
    int networkClientCount() const;
    void setNetworkClientCount(int count);

    bool vsyncEnabled() const { return m_vsyncEnabled; }
    // SDL GPU ホストが次のフレームで表示モードへ反映する。
    void setVSyncEnabled(bool enabled);

    EditorTheme theme() const { return m_theme; }
    void setTheme(EditorTheme theme);

    float collisionFitPassStuds() const { return m_collisionFitPassStuds; }
    void setCollisionFitPassStuds(float studs);
    float codeFontSize() const { return m_codeFontSize; }
    void setCodeFontSize(float size);
    int codeIndentSize() const { return m_codeIndentSize; }
    void setCodeIndentSize(int size);
    bool codeUseSpaces() const { return m_codeUseSpaces; }
    void setCodeUseSpaces(bool useSpaces);

    // LocalServer の外部ライフサイクル状態を main.cpp から反映する。
    void setNetworkClientStatus(int connected, int expected);
    void setExternalPlayCleanup(bool cleaningUp);
    bool isExternalPlayCleanup() const;

    // 開始失敗を次の ImGui フレームでローカライズ済みモーダルとして表示する。
    void showPlayStartError(const std::string& detail = {});
    void showLocalServerNetworkRequiredError();
    void setProcessCompilerSelectionAction(std::function<void()> action) {
        m_processCompilerSelectionAction = std::move(action);
    }

    bool isDirty()  const { return m_isDirty; }
    void markDirty() {
        m_isDirty = true;
        m_exitSaveSucceeded = false;
        m_embeddedScripts.markSceneDirty();
        if (m_autosave.isActive()) m_autosave.markSceneChanged();
    }
    void updateAutosave();
    bool flushAutosaveRecovery();
    bool beginAutosaveSession();
    void endAutosaveSessionNormally() { m_autosave.endSessionNormally(); }
    void initializeAutosaveRecovery();

    // 未保存確認ダイアログを ImGui モーダルで表示する（毎フレーム render() 内で処理する）
    void requestSaveDialog();
    bool hasDirtyCodeEditors() const;
    void requestCodeEditorSaveDialog();
    // Play開始前の未保存確認。毎回のPlay遷移で呼び出し、結果を次フレーム以降に取得する。
    void requestPlaySaveConfirmation();
    std::optional<bool> takePlaySaveDecision();
    bool isPlaySaveConfirmationPending() const;
    void cancelPlaySaveConfirmation();
    bool prepareForExit();
    void requestExitWithoutSaving() {
        m_exitWithoutSavingRequested = true;
        m_exitSaveSucceeded = false;
    }
    bool exitWithoutSavingRequested() const { return m_exitWithoutSavingRequested; }
    bool cleanupEmbeddedScriptsAfterNormalExit();

    // シーンファイルの読み込み要求（Open Scene / Load ボタン共通の入口）
    // Edit モード中は即座に pendingLoadPath へ反映。Play/Pause 中は終了確認ポップアップを挟む
    void requestSceneLoad(const std::string& path);
    void requestNewScene();

    void setSceneMetadata(const SceneLoader::SceneDocumentMetadata& metadata);
    void refreshAssetRootDirectory() { syncAssetRootDirectory(scenePath); }
    enum class CharacterAnimationMigrationResult {
        NotApplicable,
        AlreadyMigrated,
        RecordedOnly,
        Inserted
    };
    static CharacterAnimationMigrationResult migrateCharacterAnimationBindings(
        Instance* system, const std::string& scenePath,
        SceneLoader::SceneDocumentMetadata& metadata);
    static bool restoreDefaultR6Bindings(Instance* system);
    void evaluateSceneMigration();
    void showSceneLoadError(const std::string& message);
    const SceneLoader::SceneDocumentMetadata& sceneMetadata() const { return m_sceneMetadata; }
    const std::filesystem::path& assetRootDirectory() const { return m_assetRootAbsolute; }

    CommandHistory m_history;
    PickerState    m_picker;          // PickerState は PropertiesPanel.hpp で定義
    TerrainBrushState m_terrainBrush; // TerrainBrushState は PropertiesPanel.hpp で定義
    DecalPlaceState   m_decalPlace;   // DecalPlaceState は PropertiesPanel.hpp で定義
    WeldModeState     m_weldMode;
    GuiEditState      m_guiEdit;

    template <typename T, typename... Args>
    void tryAddObjectButton(const char* icon, const std::string& label, const std::string& defaultName,
                             const std::shared_ptr<Instance>& parent, const ImVec2& btnSize, Args&&... args);

private:
    std::uint64_t m_nextSecondaryViewportId = 1;
    Workspace* m_workspace = nullptr;
    Instance*  m_system    = nullptr;
    User*      m_user      = nullptr;
    bool       m_isDirty   = false;
    AutosaveManager m_autosave;
    EmbeddedScriptWorkspace m_embeddedScripts;
    bool m_exitSaveSucceeded = false;
    bool m_exitWithoutSavingRequested = false;
    std::string m_lastEmbeddedSyncError;
    std::chrono::steady_clock::time_point m_lastEmbeddedScriptPoll{};
    SceneLoader::SceneDocumentMetadata m_sceneMetadata;
    std::filesystem::path m_assetRootAbsolute;
    bool m_showLoadError = false;
    std::string m_loadError;
    bool m_showRestoreR6Confirm = false;
    std::vector<std::shared_ptr<Instance>> m_clipboard;  // 複数コピー対応
    std::vector<std::unique_ptr<CodeEditorPanel>> m_codeEditors;
    ImFont* m_codeEditorFont = nullptr;
    RuntimeFileSystem* m_runtimeFileSystem = nullptr; // Luau TextFile overlay service (borrowed)
    std::shared_ptr<AutosaveManager::RecoveryCandidate> m_recoveryCandidate;
    bool m_showCrashRecovery = false;

public:
    void clearClipboard() { m_clipboard.clear(); }

private:

    // 未保存ダイアログ関連
    void confirmClose();
    bool m_confirmedClose = false;
    bool        m_showSaveDialog   = false;
    bool        m_showPlaySaveConfirm = false;
    bool        m_playSaveConfirmationPending = false;
    std::optional<bool> m_playSaveDecision;
    bool        m_showSaveAsAssetDialog = false;
    std::string m_pendingSaveAsPath;
    double      m_saveDialogOpenedAt = 0.0;
    bool        m_showCodeEditorSaveDialog = false;
    double      m_codeEditorSaveDialogOpenedAt = 0.0;

    // テストプレイ中のシーン読み込み確認ダイアログ関連
    bool        m_showPlayLoadConfirm = false;
    std::string m_pendingPlayLoadPath;

    // テストプレイ中のシーン保存を拒否する警告モーダル（時間制限なし、OKで閉じる）
    bool        m_showPlaySaveBlocked = false;

    // テストプレイ方式と外部クライアント状態
    EditorPlayMode m_selectedPlayMode = EditorPlayMode::Normal;
    EditorPlayMode m_activePlayMode   = EditorPlayMode::Normal;
    int  m_networkClientCount     = 2;
    int  m_connectedClientCount   = 0;
    int  m_expectedClientCount    = 0;
    bool m_externalPlayCleanup    = false;
    bool m_vsyncEnabled           = true;
    EditorTheme m_theme           = EditorTheme::Classic;
    bool m_welcomeWasOpen         = false; // ようこそを閉じた瞬間の検出用
    bool m_showSettingsWindow     = false;
    float m_collisionFitPassStuds = 1.0f;
    float m_codeFontSize          = 17.0f;
    int m_codeIndentSize          = 4;
    bool m_codeUseSpaces          = true;

    enum class PlayStartErrorKind { Generic, NetworkRequired };
    bool m_showPlayStartError = false;
    PlayStartErrorKind m_playStartErrorKind = PlayStartErrorKind::Generic;
    std::string m_playStartErrorDetail;
    std::function<void()> m_processCompilerSelectionAction;

    // パッケージダイアログ関連
    bool        m_showPackageDialog = false;
    char        m_pkgName[256]      = {};
    char        m_pkgOutDir[512]    = {};
    bool        m_isPackaging       = false;
    std::vector<std::string> m_pkgLog;
    bool m_pkgLogScrollToBottom = false;

public:
    std::string engineExePath;

private:
    ToolbarCategory m_toolbarCategory = ToolbarCategory::Basic;
    float m_uiLayoutScale = 1.0f;

    // icon(nullptr可)+labelを1つのボタンに描画する。ボタン幅/高さに収まらない場合は
    // 現在のフォントだけを自動縮小する（下限0.45倍）。クリックされたらtrue。
    bool drawIconButton(const char* icon, const char* label, const ImVec2& btnSize,
                        bool selected = false);

    void renderToolbar();
    void renderToolbarTabs();
    void renderToolbarBasic();
    void renderToolbarCubes();
    void renderToolbarTerrain();
    void renderToolbarPhysics();
    void renderToolbarCharacter();
    void renderToolbarGui();
    void applyTheme();
    void applyClassicTheme();
    void applyFrutigerTheme();
    void updateResponsiveScale();
    void handleEditorShortcuts();
    void revealSelectedInExplorer();
    void renderSaveDialog();
    void renderPlaySaveConfirmDialog();
    void renderSaveAsAssetDialog();
    void renderCodeEditorSaveDialog();
    void renderPlayLoadConfirmDialog();
    void renderPlaySaveBlockedDialog();
    void renderCrashRecoveryDialog();
    void renderPlayStartErrorDialog();
    void renderPackageDialog();
    void renderSettingsWindow();
    void applyCollisionFitPassStuds();
    void applyCodeEditorAppearance();
    void applyCodeEditorAppearance(CodeEditorPanel& panel);
    bool saveCurrentScene();
    bool synchronizeEmbeddedScripts(bool showError);
    bool saveSceneAs();
    bool saveSceneAsToPath(const std::string& target, bool copyAssets);
    bool chooseAssetRootDirectory();
    bool repairAssetRootDirectory();
    bool rebaseAssetReferences(const std::filesystem::path& oldBase,
                               const std::filesystem::path& newBase,
                               std::vector<std::string>& unresolved);
    bool rewriteAssetReferences(const std::unordered_map<std::string, std::string>& rewrites,
                                std::vector<std::string>& unresolved,
                                const std::filesystem::path& baseDirectory,
                                std::vector<std::tuple<Instance*, const PropertyDesc*, std::string,
                                                       Skybox*, int, std::string>>* originals = nullptr);
    void syncAssetRootDirectory(const std::string& sceneFilePath = {});
    bool saveDirtyCodeEditors();
    void openCodeEditor(const std::shared_ptr<Instance>& target);
    bool saveActiveCodeEditor();
    void closeCodeEditors();
    void openSceneDialog();
    void cleanupOrphanedSelection();
    void restoreDefaultR6Animations();
    void renderSceneLoadErrorDialog();
    void renderRestoreR6Dialog();
};
