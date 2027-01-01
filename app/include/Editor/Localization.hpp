#pragma once

#include <filesystem>

// ===================================================
//  Localization  — エディターUI文字列のローカライズテーブル
//  プロパティ欄のラベル・クラス名は対象外（英語固定）。
//  ボタン・メニュー・ツールチップ・ポップアップ等の
//  UIコピーのみをここに集約する。
// ===================================================
namespace Loc {

enum class Lang { JA, EN };

#define RCBN_LOC_KEYS(X) \
    /* ---- 共通 ---- */ \
    X(Cancel) X(Browse) X(OK) \
    /* ---- Settingsメニュー ---- */ \
    X(MenuSettings) X(LanguageJapanese) X(LanguageEnglish) X(SettingsVSync) \
    X(SettingsCopySceneCameraSpeeds) \
    X(SettingsVSyncTooltip) X(SettingsCopySceneCameraSpeedsTooltip) \
    X(SettingsTabGeneral) X(SettingsTabCamera) X(SettingsTabGizmo) X(SettingsTabEditor) \
    X(SettingsGizmoSize) X(SettingsCollisionFitPassStuds) \
    X(SettingsCodeFontSize) X(SettingsCodeIndentSize) X(SettingsCodeUseSpaces) \
    X(SettingsTheme) X(ThemeClassic) X(ThemeFrutiger) \
    /* ---- EditorManager: メニューバー / パネルタイトル ---- */ \
    X(MenuFile) X(MenuSaveScene) X(MenuSaveSceneAs) X(MenuOpenScene) X(MenuNewScene) X(MenuPackageGame) X(MenuQuit) \
    X(MenuRestoreDefaultR6Animations) \
    X(MenuView) \
    X(PanelExplorer) X(PanelProperties) X(PanelViewport) X(PanelContentBrowser) \
    X(PanelConsole) X(PanelAnimation) X(AnimationEditorWindowTitle) \
    X(MenuPhysicsDebug) X(MenuRenderingDebug) \
    X(PanelProfiler) X(ProfilerRendering) X(ProfilerPhysics) X(ProfilerScripts) \
    X(ProfilerFrameRate) X(ProfilerAverageFrameTime) \
    X(ProfilerCurrent) X(ProfilerAverage) X(ProfilerPeak) X(ProfilerNoSamples) \
    X(ProfilerUnavailable) X(ProfilerGpuTiming) X(ProfilerGpuTimingHint) \
    X(ProfilerGpuTotal) \
    X(ProfilerRenderingBreakdown) X(ProfilerDrawCounters) X(ProfilerNestedHint) \
    X(ProfilerSection) X(ProfilerShadow) X(ProfilerMainGeometry) X(ProfilerSurfaceMarks) \
    X(ProfilerExtras) X(ProfilerHighlights) X(ProfilerConstraints) X(ProfilerRenderDebug) \
    X(ProfilerTerrain) X(ProfilerWeather) X(ProfilerParticles) X(ProfilerSelectionOutline) \
    X(ProfilerPostEffects) X(ProfilerSurfaceGuiBakeTime) X(ProfilerEditorUi) X(ProfilerSwap) \
    X(ProfilerCubesDrawn) X(ProfilerCubesCulled) X(ProfilerInstanced) \
    X(ProfilerShadowCubes) X(ProfilerShadowCubesCulled) \
    X(ProfilerSurfaceGuiBaked) X(ProfilerSurfaceGuiReused) \
    /* ---- EditorManager: ダイアログ ---- */ \
    X(PlayLoadTitle) X(PlayLoadLine1) X(PlayLoadLine2) X(PlayLoadConfirm) X(PlaySaveBlockedTitle) X(PlaySaveBlockedLine1) X(PlaySaveBlockedLine2) \
    X(UnsavedTitle) X(UnsavedLine1) X(UnsavedLine2) \
    X(UnsavedCodeTitle) X(UnsavedCodeLine1) X(UnsavedCodeLine2) X(UnsavedCodeCloseLine) \
    X(SaveAndQuit) X(QuitWithoutSaving) \
    X(PackageGameTitle) X(GameNameLabel) X(OutputDirLabel) X(PackageButton) \
    X(CloseButton) X(ProcessingText) \
    X(NavMeshBuildTitle) X(NavMeshBuildMessage) X(NavMeshBuildProgress) \
    X(PlayStartErrorTitle) X(PlayStartErrorMessage) X(LocalServerRequiresNetwork) \
    X(ProcessNetworkUnavailable) X(ProcessExecutionDisabled) \
    X(ProcessMissingPathPrefix) X(ProcessMissingPathMiddle) X(ProcessMissingPathSuffix) \
    X(ProcessCompilerRequired) X(ProcessCompilerFileFilter) X(ProcessCompilerUnsupported) \
    X(SettingsSelectProcessCompiler) X(ProcessSdkUnavailable) X(ProcessStartFailed) \
    X(SceneLoadErrorTitle) X(RestoreDefaultR6Title) X(RestoreDefaultR6Message) \
    X(RestoreDefaultR6Button) X(RestoreDefaultR6Unavailable) \
    X(CrashRecoveryTitle) X(CrashRecoveryMessage) X(CrashRecoveryRecover) \
    X(CrashRecoveryOpenFolder) X(CrashRecoveryDiscard) \
    X(InternalIoErrorTitle) X(InternalIoPermissionHint) \
    X(InternalIoOperationLabel) X(InternalIoPathLabel) X(InternalIoReasonLabel) \
    /* ---- EditorManager: ツールバー ---- */ \
    X(PlayButton) X(PauseButton) X(StopButton) \
    X(PlayModeLabel) X(PlayModeNormal) X(PlayModeHere) X(PlayModeLocalServer) \
    X(NetworkClientCountLabel) X(NetworkClientCountFormat) X(NetworkClientStatus) \
    X(SelectTool) X(MoveTool) X(ResizeTool) X(RotateTool) X(MultiResizeIndividual) X(MultiResizeGroupScale) \
    X(SnapTranslate) X(SnapRotate) X(SnapScale) X(CollisionFit) X(SurfaceDrag) \
    X(AddObjectDropdown) X(SaveButton) X(LoadButton) \
    /* ---- SceneHierarchyPanel ---- */ \
    X(NoWorkspace) X(NewScriptTitle) X(ScriptModeNew) X(ScriptModeExisting) \
    X(ScriptNameLabel) X(ScriptPickHint) X(ScriptExtensionLabel) \
    X(ScriptStorageLabel) X(ScriptStorageEmbedded) X(ScriptStorageExternal) \
    X(ScriptImportHint) X(CodeEditorOpenExternal) \
    X(CategoryCubes) X(CategoryCubesDesc) \
    X(CategoryEffects) X(CategoryEffectsDesc) X(AudioServiceUnavailable) \
    X(CategoryEnvironment) X(CategoryEnvironmentDesc) \
    X(CategoryOther) X(CategoryOtherDesc) \
    X(CategoryGui) X(CategoryGuiDesc) \
    X(CategoryPhysicsConstraints) X(CategoryPhysicsConstraintsDesc) \
    X(CategoryValue) X(CategoryValueDesc) \
    X(CategoryContainer) X(CategoryContainerDesc) \
    X(CategoryFile) X(CategoryFileDesc) \
    X(CategoryScript) X(CategoryScriptDesc) \
    X(SwitchToWorkspace) X(OpenInNewViewport) X(MoveViewToCamera) X(InsertObjectMenu) \
    X(MenuDelete) X(MenuCopy) X(MenuPaste) X(MenuPasteAsChild) X(MenuSelectAllChildren) \
    X(AssetWarningsContextMenu) X(AssetWarningsDialogTitle) \
    X(AssetWarningsDialogHint) X(AssetWarningsInstanceHeader) \
    X(AssetWarningsAcknowledge) X(AssetWarningsFileReferenceHint) \
    X(MenuGroup) X(MenuRecalculateCoordinates) \
    X(MenuMaterialPresets) X(PresetRoughPlastic) X(PresetWoodPlanks) X(PresetScratchedMetal) \
    X(InstancePickerTitleInsert) X(InstancePickerTitleGroup) X(InstancePickerTitleReplace) \
    X(InstancePickerSearch) X(InstancePickerNoResults) X(InstancePickerReferenceWarning) \
    X(InstancePickerReplaceAndClear) X(InstancePickerCancel) \
    X(InstancePickerIncompatibleCount) \
    X(TextFileTitle) X(TextFileModeNew) X(TextFileModeExisting) X(TextFileNameLabel) \
    X(TextFilePickHint) X(TextFileNameError) X(TextFileWriteError) \
    /* ---- PropertiesPanel ---- */ \
    X(RoundButton) X(RoundTooltip) X(OpenExternalEditor) X(ResetButton) \
    X(TerrainRandomize) X(TerrainFlatCheckbox) X(TerrainRegenerateButton) \
    X(TerrainRegenConfirmTitle) X(TerrainRegenConfirmLine1) X(TerrainRegenConfirmLine2) \
    X(RegenerateConfirmButton) \
    X(TerrainBrushEdit) X(TerrainBrushRadius) X(TerrainBrushMode) \
    X(TerrainBrushModeLower) X(TerrainBrushModeSmooth) X(TerrainBrushModeRaise) \
    X(TerrainBrushHint) \
    X(TerrainBrushSculptTab) X(TerrainBrushPaintTab) X(TerrainBrushPaintColor) \
    X(PickerPromptAttachment) X(PickerPromptCube) X(PickerPromptAny) \
    X(ToolUnresolved) X(NothingSelected) \
    /* ---- AnimationEditorPanel ---- */ \
    X(SelectModelHint) X(TargetModelLabel) X(CreateAnimationButton) \
    X(ExportButton) X(ImportButton) X(AddKeyButton) X(SelectCubeHint) X(PartLabel) \
    X(StartEditButton) X(EndEditButton) X(StartEditHint) \
    /* ---- ConsolePanel ---- */ \
    X(TabSystem) X(TabLuau) X(ClearButton) X(FilterLabel) \
    /* ---- ContentBrowserPanel ---- */ \
    X(BackButton) X(AssetsFolderNotFound) \
    X(CreateFileRef) X(CopyPath) \
    /* ---- PropertiesPanel: MeshCube UV再生成 ---- */ \
    X(RegenerateUVButton) X(RegenerateUVConfirmTitle) \
    X(RegenerateUVConfirmLine1) X(RegenerateUVConfirmLine2) \
    /* ---- EditorManager: ツールバー2段化(Cubes/Physics/Characterタブ) ---- */ \
    X(ToolbarTabBasic) X(ToolbarTabCubes) X(ToolbarTabTerrain) X(ToolbarTabPhysics) X(ToolbarTabCharacter) \
    X(NewScriptButton) X(AddHumanoidButton) X(RigBuilderButton) \
    /* ---- EditorManager: ツールバーのGUIタブ ---- */ \
    X(ToolbarTabGui) X(GuiResolutionLabel) X(GuiResolutionCustom) \
    X(GuiAlignLeft) X(GuiAlignCenterX) X(GuiAlignRight) X(GuiAlignTop) X(GuiAlignCenterY) X(GuiAlignBottom) \
    X(GuiAlignTooltip) X(GuiFitScreen) X(GuiFitScreenTooltip) X(GuiSnapToggle) X(GuiSnapTooltip) \
    /* ---- ViewportPanel: ギズモ軸モード切替 ---- */ \
    X(GizmoWorld) X(GizmoLocal) X(GizmoModeTooltip) \
    /* ---- ViewportPanel: ギズモ数値ラベル ---- */ \
    X(GizmoLabelSize) X(GizmoLabelScreen) \
    /* ---- PropertiesPanel: 複数選択時の一括編集 ---- */ \
    X(MixedValue) X(MultiSelectedCount) \
    /* ---- WelcomePanel ---- */ \
    X(PanelWelcome) X(WelcomeMessage) X(WelcomeBtnNew) X(WelcomeBtnContinue) X(WelcomeBtnOpen) \
    /* ---- AssetDialogs (.rcaet) ---- */ \
    X(AssetMenuExport) X(AssetMenuImport) X(AssetContentImport) X(AssetExportTitle) X(AssetNameLabel) \
    X(AssetModeStructure) X(AssetModeEmbed) X(AssetDependenciesHeader) X(AssetNoDependencies) \
    X(AssetStatusOk) X(AssetStatusMissing) X(AssetStatusAbsolute) X(AssetStatusExecutable) \
    X(AssetStatusAutosave) X(AssetSelectAll) X(AssetClearAll) X(AssetTotalSize) X(AssetMaterialsLabel) \
    X(AssetWarningsHeader) X(AssetExecutableHint) X(AssetExportButton) X(AssetNothingToExport) \
    X(AssetImportErrorTitle) X(AssetExecutableTitle) X(AssetExecutableMessage) X(AssetExecutableExclude) \
    X(AssetExecutableExtract) X(AssetImportDoneTitle) \
    /* ---- AudioDebugPanel ---- */ \
    X(PanelAudioDebug) \
    X(PanelCollisionGroups)

enum class LocKey {
#define RCBN_LOC_KEY_ENUM(name) name,
    RCBN_LOC_KEYS(RCBN_LOC_KEY_ENUM)
#undef RCBN_LOC_KEY_ENUM
    Count
};

void        setLanguage(Lang lang);
Lang        getLanguage();
const char* t(LocKey key);
const char* keyName(LocKey key);
bool        loadFromFile(const std::filesystem::path& path);
bool        isLoaded();

} // namespace Loc
