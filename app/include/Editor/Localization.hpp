#pragma once

// ===================================================
//  Localization  — エディターUI文字列のローカライズテーブル
//  プロパティ欄のラベル・クラス名は対象外（英語固定）。
//  ボタン・メニュー・ツールチップ・ポップアップ等の
//  UIコピーのみをここに集約する。
// ===================================================
namespace Loc {

enum class Lang { JA, EN };

enum class LocKey {
    // ---- 共通 ----
    Cancel, Browse, OK,

    // ---- Settingsメニュー ----
    MenuSettings, LanguageJapanese, LanguageEnglish, SettingsVSync,
    SettingsCopySceneCameraSpeeds,
    SettingsTheme, ThemeClassic, ThemeFrutiger,

    // ---- EditorManager: メニューバー / パネルタイトル ----
    MenuFile, MenuSaveScene, MenuSaveSceneAs, MenuOpenScene, MenuNewScene, MenuPackageGame, MenuQuit,
    MenuRestoreDefaultR6Animations,
    MenuView,
    PanelExplorer, PanelProperties, PanelViewport, PanelContentBrowser,
    PanelConsole, PanelAnimation, AnimationEditorWindowTitle,
    MenuPhysicsDebug, MenuRenderingDebug,
    PanelProfiler, ProfilerRendering, ProfilerPhysics, ProfilerScripts,
    ProfilerFrameRate, ProfilerAverageFrameTime,
    ProfilerCurrent, ProfilerAverage, ProfilerPeak, ProfilerNoSamples,
    ProfilerUnavailable, ProfilerGpuTiming, ProfilerGpuTimingHint,
    ProfilerGpuTotal,
    ProfilerRenderingBreakdown, ProfilerDrawCounters, ProfilerNestedHint,
    ProfilerSection, ProfilerShadow, ProfilerMainGeometry, ProfilerSurfaceMarks,
    ProfilerExtras, ProfilerHighlights, ProfilerConstraints, ProfilerRenderDebug,
    ProfilerTerrain, ProfilerWeather, ProfilerParticles, ProfilerSelectionOutline,
    ProfilerPostEffects, ProfilerSurfaceGuiBakeTime, ProfilerEditorUi, ProfilerSwap,
    ProfilerCubesDrawn, ProfilerCubesCulled, ProfilerInstanced,
    ProfilerShadowCubes, ProfilerShadowCubesCulled,
    ProfilerSurfaceGuiBaked, ProfilerSurfaceGuiReused,

    // ---- EditorManager: ダイアログ ----
    PlayLoadTitle, PlayLoadLine1, PlayLoadLine2, PlayLoadConfirm, PlaySaveBlockedTitle, PlaySaveBlockedLine1, PlaySaveBlockedLine2,
    UnsavedTitle, UnsavedLine1, UnsavedLine2,
    UnsavedCodeTitle, UnsavedCodeLine1, UnsavedCodeLine2, UnsavedCodeCloseLine,
    SaveAndQuit, QuitWithoutSaving,
    PackageGameTitle, GameNameLabel, OutputDirLabel, PackageButton,
    CloseButton, ProcessingText,
    NavMeshBuildTitle, NavMeshBuildMessage, NavMeshBuildProgress,
    PlayStartErrorTitle, PlayStartErrorMessage, LocalServerRequiresNetwork,
    ProcessNetworkUnavailable, ProcessExecutionDisabled,
    ProcessMissingPathPrefix, ProcessMissingPathMiddle, ProcessMissingPathSuffix,
    ProcessCompilerRequired, ProcessCompilerFileFilter, ProcessCompilerUnsupported,
    SettingsSelectProcessCompiler, ProcessSdkUnavailable, ProcessStartFailed,
    SceneLoadErrorTitle, RestoreDefaultR6Title, RestoreDefaultR6Message,
    RestoreDefaultR6Button, RestoreDefaultR6Unavailable,
    CrashRecoveryTitle, CrashRecoveryMessage, CrashRecoveryRecover,
    CrashRecoveryOpenFolder, CrashRecoveryDiscard,
    InternalIoErrorTitle, InternalIoPermissionHint,
    InternalIoOperationLabel, InternalIoPathLabel, InternalIoReasonLabel,

    // ---- EditorManager: ツールバー ----
    PlayButton, PauseButton, StopButton,
    PlayModeLabel, PlayModeNormal, PlayModeHere, PlayModeLocalServer,
    NetworkClientCountLabel, NetworkClientCountFormat, NetworkClientStatus,
    SelectTool, MoveTool, ResizeTool, RotateTool, MultiResizeIndividual, MultiResizeGroupScale,
    SnapTranslate, SnapRotate, SnapScale, CollisionFit, SurfaceDrag,
    AddObjectDropdown, SaveButton, LoadButton,

    // ---- SceneHierarchyPanel ----
    NoWorkspace, NewScriptTitle, ScriptModeNew, ScriptModeExisting,
    ScriptNameLabel, ScriptPickHint, ScriptExtensionLabel,
    ScriptStorageLabel, ScriptStorageEmbedded, ScriptStorageExternal,
    ScriptImportHint, CodeEditorOpenExternal,
    CategoryCubes, CategoryCubesDesc,
    CategoryEffects, CategoryEffectsDesc, AudioServiceUnavailable,
    CategoryEnvironment, CategoryEnvironmentDesc,
    CategoryOther, CategoryOtherDesc,
    CategoryGui, CategoryGuiDesc,
    CategoryPhysicsConstraints, CategoryPhysicsConstraintsDesc,
    CategoryValue, CategoryValueDesc,
    CategoryContainer, CategoryContainerDesc,
    CategoryFile, CategoryFileDesc,
    CategoryScript, CategoryScriptDesc,
    SwitchToWorkspace, OpenInNewViewport, MoveViewToCamera, InsertObjectMenu,
    MenuDelete, MenuCopy, MenuPaste, MenuPasteAsChild, MenuSelectAllChildren,
    AssetWarningsContextMenu, AssetWarningsDialogTitle,
    AssetWarningsDialogHint, AssetWarningsInstanceHeader,
    AssetWarningsAcknowledge, AssetWarningsFileReferenceHint,
    MenuGroup, MenuRecalculateCoordinates,
    MenuMaterialPresets, PresetRoughPlastic, PresetWoodPlanks, PresetScratchedMetal,
    InstancePickerTitleInsert, InstancePickerTitleGroup, InstancePickerTitleReplace,
    InstancePickerSearch, InstancePickerNoResults, InstancePickerReferenceWarning,
    InstancePickerReplaceAndClear, InstancePickerCancel,
    InstancePickerIncompatibleCount,
    TextFileTitle, TextFileModeNew, TextFileModeExisting, TextFileNameLabel,
    TextFilePickHint, TextFileNameError, TextFileWriteError,

    // ---- PropertiesPanel ----
    RoundButton, RoundTooltip, OpenExternalEditor, ResetButton,
    TerrainRandomize, TerrainFlatCheckbox, TerrainRegenerateButton,
    TerrainRegenConfirmTitle, TerrainRegenConfirmLine1, TerrainRegenConfirmLine2,
    RegenerateConfirmButton,
    TerrainBrushEdit, TerrainBrushRadius, TerrainBrushMode,
    TerrainBrushModeLower, TerrainBrushModeSmooth, TerrainBrushModeRaise,
    TerrainBrushHint,
    TerrainBrushSculptTab, TerrainBrushPaintTab, TerrainBrushPaintColor,
    PickerPromptAttachment, PickerPromptCube, PickerPromptAny,
    ToolUnresolved, NothingSelected,

    // ---- AnimationEditorPanel ----
    SelectModelHint, TargetModelLabel, CreateAnimationButton,
    ExportButton, ImportButton, AddKeyButton, SelectCubeHint, PartLabel,
    StartEditButton, EndEditButton, StartEditHint,

    // ---- ConsolePanel ----
    TabSystem, TabLuau, ClearButton, FilterLabel,

    // ---- ContentBrowserPanel ----
    BackButton, AssetsFolderNotFound,
    CreateFileRef, CopyPath,

    // ---- PropertiesPanel: MeshCube UV再生成 ----
    RegenerateUVButton, RegenerateUVConfirmTitle,
    RegenerateUVConfirmLine1, RegenerateUVConfirmLine2,

    // ---- EditorManager: ツールバー2段化(Cubes/Physics/Characterタブ) ----
    ToolbarTabBasic, ToolbarTabCubes, ToolbarTabTerrain, ToolbarTabPhysics, ToolbarTabCharacter,
    NewScriptButton, AddHumanoidButton, RigBuilderButton,

    // ---- EditorManager: ツールバーのGUIタブ ----
    ToolbarTabGui, GuiResolutionLabel, GuiResolutionCustom,
    GuiAlignLeft, GuiAlignCenterX, GuiAlignRight, GuiAlignTop, GuiAlignCenterY, GuiAlignBottom,
    GuiAlignTooltip, GuiFitScreen, GuiFitScreenTooltip, GuiSnapToggle, GuiSnapTooltip,

    // ---- ViewportPanel: ギズモ軸モード切替 ----
    GizmoWorld, GizmoLocal, GizmoModeTooltip,

    // ---- ViewportPanel: ギズモ数値ラベル ----
    GizmoLabelSize, GizmoLabelScreen,

    // ---- PropertiesPanel: 複数選択時の一括編集 ----
    MixedValue, MultiSelectedCount,

    // ---- WelcomePanel ----
    PanelWelcome, WelcomeMessage, WelcomeBtnNew, WelcomeBtnContinue, WelcomeBtnOpen,

    // ---- AssetDialogs (.rcaet) ----
    AssetMenuExport, AssetMenuImport, AssetContentImport, AssetExportTitle, AssetNameLabel,
    AssetModeStructure, AssetModeEmbed, AssetDependenciesHeader, AssetNoDependencies,
    AssetStatusOk, AssetStatusMissing, AssetStatusAbsolute, AssetStatusExecutable,
    AssetStatusAutosave, AssetSelectAll, AssetClearAll, AssetTotalSize, AssetMaterialsLabel,
    AssetWarningsHeader, AssetExecutableHint, AssetExportButton, AssetNothingToExport,
    AssetImportErrorTitle, AssetExecutableTitle, AssetExecutableMessage, AssetExecutableExclude,
    AssetExecutableExtract, AssetImportDoneTitle,

    // ---- AudioDebugPanel ----
    PanelAudioDebug,
    PanelCollisionGroups,

    Count
};

void        setLanguage(Lang lang);
Lang        getLanguage();
const char* t(LocKey key);

} // namespace Loc
