#pragma once
#include <Editor/EditorPanel.hpp>
#include <Editor/GizmoTypes.hpp>
#include <Editor/MoveGizmo.hpp>
#include <Editor/RotateGizmo.hpp>
#include <Editor/ResizeGizmo.hpp>
#include <Editor/ViewportGeometry.hpp>
#include <Editor/ViewportSceneRenderer.hpp>
#include <memory>
struct PickerState;        // PropertiesPanel.hpp で定義
struct TerrainBrushState;  // PropertiesPanel.hpp で定義
struct DecalPlaceState;    // PropertiesPanel.hpp で定義
class CommandHistory;
class BaseCube;
class ScreenGuiObject;
class Spatial;
struct ViewportRenderDesc;

struct WeldModeState {
    bool active = false;
    std::weak_ptr<BaseCube> cube0;
};

// ツールバーのGUIタブの状態（EditorManagerが所有し、全ビューポートで共有する）
struct GuiEditState {
    bool active = false;  // true: 画面GUIだけを編集する（3Dのクリック操作を止める）。false: GUIはクリックを素通りする
    bool snap   = true;   // ドラッグ時の吸着（Alt押下中は一時的に無効）
};
#include <include/imgui/imgui.h>
#include <Instances/Instance.hpp>
#include <Instances/Workspace.hpp>
#include <Math/Matrix4.hpp>
#include <Math/Quaternion.hpp>
#include <Core/User.hpp>
#include <Core/Terrain.hpp>
#include <Core/TerrainStreamer.hpp>
#include <Editor/CommandHistory.hpp>
#include <Editor/GuiSnap.hpp>
#include <Core/ScreenGuiLayout.hpp>
#include <string>
#include <vector>

// ===================================================
//  ViewportPanel  — FBO 経由でゲームビューを表示
// ===================================================
class ViewportPanel : public EditorPanel {
public:
    enum class MultiResizeMode { Individual, GroupScale };
    // ギズモ操作モード
    GizmoOperation gizmoOp   = GizmoOperation::Move;
    GizmoSpace     gizmoMode = GizmoSpace::World;  // Ctrl+L でワールド/ローカルをトグル
    bool selectOnly = false;  // true のときギズモを描画しない
    bool toolNone   = false;  // true のとき無操作（選択変更もドラッグもしない、カメラ操作のみ）

    Instance** selectedInstance  = nullptr;  // SceneHierarchyPanel と共有（Primary）
    std::vector<Instance*>* selectedInstances = nullptr;  // 複数選択セット
    User*      user             = nullptr;
    Workspace* workspace        = nullptr;

    // フォーカス状態管理フラグ
    bool isViewportFocused   = false;  // このViewportが現在フォーカスされているか
    bool isHoveringViewport  = false;  // マウスがViewport上にあるか
    bool showPhysicsDebug    = false;  // 物理制約デバッグビジュアライザー（Viewメニューで切替）
    bool showRenderingDebug  = false;  // SurfaceMark等の描画デバッグ（Viewメニューで切替）
    bool m_isDraggingSelected = false; // 選択キューブ上でドラッグ開始したか
    bool m_isFreeDragArmed = false;    // 選択対象上の押下後、5px閾値待ち
    // 移動/リサイズ/回転ツールで複数選択中の対象を押した: ドラッグせずに離したらこの1つだけを選択する
    Instance* m_pendingSingleSelect = nullptr;
    ImVec2 m_freeDragStart = {};

    // ボックス選択ステート
    bool   m_isBoxSelecting   = false;
    bool   m_isBoxSelectArmed = false;
    ImVec2 m_boxSelectStart   = {};

    CommandHistory* m_history = nullptr;
    PickerState*    m_picker  = nullptr;
    TerrainBrushState* m_terrainBrush = nullptr;
    DecalPlaceState*   m_decalPlace   = nullptr;
    WeldModeState*      m_weldMode     = nullptr;
    GuiEditState*       m_guiEdit      = nullptr;
    ViewportSceneRenderer* m_sceneRenderer = nullptr;
    void* m_platformHandle = nullptr;
    double m_lastTerrainBrushTime = -1.0; // ブラシの連続適用を間引くための前回適用時刻
    std::vector<TerrainStreamer::VoxelDiffEntry> m_terrainBrushDiff;   // 現在のストロークで変更されたブロックの差分
    std::shared_ptr<Terrain> m_terrainBrushStrokeTarget;               // ストローク中のTerrainインスタンス（Undo用に保持）

    // ホバーハイライトのレイキャスト結果キャッシュ。マウス/カメラ(=レイ)とWorkspaceの
    // ツリーが前フレームと同じ間は、全Cubeへのレイキャストを再実行しない。
    struct HoverPickCache {
        bool valid = false;
        const Workspace* workspace = nullptr;
        std::uint64_t treeRevision = 0;
        ViewportGeometry::Ray ray;
        bool hit = false;
        bool locked = false;
        Instance* target = nullptr;
    };
    HoverPickCache m_hoverPickCache;

    // 画面GUI(ScreenGuiObject)のビューポート編集（選択・ドラッグ移動・吸着）
    struct GuiDragEntry {
        std::weak_ptr<Instance> target;
        Vector2 beforePosition;
    };
    bool   m_guiDragArmed = false;   // GUI要素上の押下後、5px閾値待ち
    bool   m_guiDragging  = false;
    ImVec2 m_guiDragStart = {};
    std::vector<GuiDragEntry> m_guiDragEntries;
    ScreenGuiLayout::Rect m_guiDragStartBounds;  // ドラッグ開始時の選択GUI全体のAABB（画面座標）
    GuiSnap::Result m_guiSnap;                   // 現在の吸着結果（ガイド線描画用）
    // Shift 押下中に出るリサイズハンドルの操作（対象はプライマリ選択の1要素）
    bool   m_guiResizing = false;
    GuiSnap::ResizeHandle m_guiResizeHandle;
    std::weak_ptr<Instance> m_guiResizeTarget;
    ScreenGuiLayout::Rect m_guiResizeStartRect;  // リサイズ開始時の矩形（画面座標）
    Vector2 m_guiResizeBeforePosition;
    Vector2 m_guiResizeBeforeSize;

    // ギズモ / フリードラッグ undo 用状態
    bool m_wasDraggingSelected = false; // 前フレームの m_isDraggingSelected（同一フレーム内更新の影響を受けない値）
    std::vector<MultiGizmoCommand::Entry> m_gizmoEntries;
    std::vector<MultiGizmoCommand::Entry> m_freeDragEntries;

    // 面ハンドル Resize: ドラッグ開始時の状態
    Vector3 m_scaleBeforeSize;
    Vector3 m_scaleBeforeWorldPos;
    ResizeGizmo m_resizeGizmo;
    MoveGizmo m_moveGizmo;
    RotateGizmo m_rotateGizmo;
    Vector3 m_multiScalePivot;
    bool m_multiScalePivotActive = false;

    // 移動・回転ドラッグの開始時状態。適用は毎フレーム「開始時の姿勢 + 累計」で行う。
    struct GizmoDragTarget {
        std::shared_ptr<Spatial> target;
        CFrame startWorld;
    };
    std::vector<GizmoDragTarget> m_gizmoDragTargets;
    Instance* m_gizmoDragOwner = nullptr;          // 開始時の primary
    std::vector<Instance*> m_gizmoDragSelection;   // 開始時の複数選択
    GizmoOperation m_gizmoDragOperation = GizmoOperation::Move;
    Vector3 m_gizmoDragCenter;                     // 開始時のギズモ中心
    Vector3 m_gizmoAppliedDelta;                   // 最後に適用した移動量
    float m_gizmoAppliedAngle = 0.0f;              // 最後に適用した回転角（度）
    bool m_gizmoHasApplied = false;
    std::string m_gizmoLabel;

    // Tab キー長押し中のみ有効な移動ピボット（ギズモをマウス位置へ持ってくる。離すと解除）
    bool m_pivotActive = false;
    Vector3 m_pivotWorld;
    Instance* m_pivotOwner = nullptr;
    int m_pivotOp = 0;

    // スナップ・衝突フィット設定（ツールバーから操作）
    bool  snapTranslate    = false;
    float snapTranslateVal = 1.0f;
    bool  snapRotate       = false;
    float snapRotateVal    = 15.0f;
    bool  snapScale        = false;
    float snapScaleVal     = 1.0f;
    bool  collisionFit     = true;
    bool  surfaceDrag      = true;   // 選択パーツ本体のドラッグで他パーツの表面をなぞって移動する
    MultiResizeMode multiResizeMode = MultiResizeMode::Individual;

    // 独立カメラ（セカンダリビューポート用。プライマリは user カメラを使う）
    bool    m_useOwnCamera = false;
    Vector3 m_camPos;
    Quaternion m_camRoll;
    std::weak_ptr<Workspace> m_ownWorkspace;
    float   m_camYaw   = 0.0f;   // 度
    float   m_camPitch = 0.0f;   // 度
    bool    m_ownCamDragging = false;  // 右ドラッグでカーソルロック中か
    bool    m_noSignal = false;
    std::string m_noSignalReason;
    std::string m_lastSignalLog;

    void initOwnCameraFrom(const User& u);  // userカメラの位置/向きから初期化
    void setOwnCameraFrame(const CFrame& frame);
    void initOwnCameraFrom(const class Camera& camera, Workspace* targetWorkspace);
    void onSceneWorkspaceChanged(Workspace* newWorkspace);
    Quaternion ownCamRot() const;           // yaw/pitchから回転を合成
    // カメラアクセサ（own/userカメラを切替）
    Vector3 camPos() const;
    Vector3 camForward() const;
    Vector3 camRight() const;
    Vector3 camUp() const;

    // ---- ツールモード状態クエリ ----
    bool isNoToolMode()      const { return toolNone; }
    bool isSelectMode()      const { return !toolNone && selectOnly; }
    bool isMoveMode()        const { return !toolNone && !selectOnly && gizmoOp == GizmoOperation::Move; }
    bool isResizeMode()      const { return !toolNone && !selectOnly && gizmoOp == GizmoOperation::Resize; }
    bool isRotateMode()      const { return !toolNone && !selectOnly && gizmoOp == GizmoOperation::Rotate; }
    bool isGizmoMode()       const { return isMoveMode() || isResizeMode() || isRotateMode(); }
    bool hasMultiSelection() const { return selectedInstances && selectedInstances->size() > 1; }

    ViewportPanel();
    ~ViewportPanel();

    void setSceneRenderer(ViewportSceneRenderer* renderer) { m_sceneRenderer = renderer; }
    ViewportSceneRenderer* sceneRenderer() const { return m_sceneRenderer; }
    void* platformHandle() const { return m_platformHandle; }

    void onRender() override;

private:
    struct ViewportLayout {
        ImVec2 availableSize;
        ImVec2 panelOrigin;
        ImVec2 contentOrigin;
        int width = 1;
        int height = 1;
        bool uniformGuiScale = false;  // 非固定解像度: Pixel単位の画面GUIを縦横同率で拡大する

        bool contains(const ImVec2& point) const;
    };

    struct ViewportImage {
        ImTextureRef texture{(ImTextureID)0};
        ImVec2 uv0 = ImVec2(0.0f, 0.0f);
        ImVec2 uv1 = ImVec2(1.0f, 1.0f);
    };

    ViewportLayout renderLayoutAndScene();
    ViewportImage renderScene(const ViewportRenderDesc& request);
    void refreshViewportScene();
    void updateViewportFocus();
    void updateOwnCameraInput();
    void endOwnCameraDrag();
    bool updateTerrainBrush(const ViewportLayout& layout);
    bool updateWeldMode(const ViewportLayout& layout);
    // 画面GUIの選択・ドラッグ移動・選択枠（GUIタブ中のみ操作を受け付ける）
    void updateGuiEdit(const ViewportLayout& layout);
    bool isGuiEditMode() const;
    ScreenGuiObject* findGuiAt(const ViewportLayout& layout, const ImVec2& point) const;
    std::vector<ScreenGuiObject*> selectedScreenGuiObjects() const;
    void selectGuiFromClick(ScreenGuiObject* hit);
    void beginGuiDrag(const ViewportLayout& layout);
    void updateGuiDrag(const ViewportLayout& layout);
    void endGuiDrag();
    ScreenGuiObject* guiResizeTarget() const;
    bool findGuiResizeHandleAt(const ViewportLayout& layout, const ImVec2& point,
                               GuiSnap::ResizeHandle& handle) const;
    void beginGuiResize(const ViewportLayout& layout, const GuiSnap::ResizeHandle& handle);
    void updateGuiResize(const ViewportLayout& layout);
    void endGuiResize();
    std::vector<ScreenGuiLayout::Rect> guiSnapTargets(const ViewportLayout& layout, const Vector2& scale) const;
    void drawGuiOverlay(const ViewportLayout& layout, ScreenGuiObject* hovered) const;
    void handleViewportClick(const ViewportLayout& layout,
                             bool terrainBrushActive,
                             bool weldModeConsumedClick);
    void updateBoxSelection(const ViewportLayout& layout);
    void drawFocusBorder();
    void updateGizmo(const ViewportLayout& layout);
    void updateMoveGizmo(const ViewportLayout& layout);
    void updateRotateGizmo(const ViewportLayout& layout);
    void updateResizeGizmo(const ViewportLayout& layout);
    void drawHoverHighlight(const ViewportLayout& layout);
    void updateFreeDrag(const ViewportLayout& layout);
    void moveFreeDragSelection(const ViewportLayout& layout);
    void collapseToPendingSingleSelect();
    void handlePivotShortcut(const ViewportLayout& layout);
    void handleFocusShortcut();
    void drawNoSignal(const ViewportLayout& layout);

    ViewportGeometry::Ray makeMouseRay(const ViewportLayout& layout) const;
    Matrix4 viewportViewProjection(const ViewportLayout& layout) const;
    GizmoView makeGizmoView(const ViewportLayout& layout) const;
    bool isGizmoInteractionActive() const;
    bool isPointerOverGizmo(const ViewportLayout& layout);
    bool canBeginGizmoDrag(const ViewportLayout& layout) const;
    bool configureMoveGizmo(const ViewportLayout& layout);
    bool configureRotateGizmo(const ViewportLayout& layout);
    bool configureResizeGizmo(const ViewportLayout& layout);
    // 移動・回転ギズモの中心と軸。表示できない対象なら false。
    bool gizmoFrame(bool rotate, Vector3& center, Quaternion& rotation) const;
    void beginGizmoDrag(Instance* inst);
    bool gizmoDragSelectionChanged() const;
    void applyMoveDrag(const Vector3& requestedDelta);
    void applyRotateDrag(const Quaternion& rotation, float angleDegrees);
    Vector3 fitGizmoCenter(const Vector3& currentCenter, const Vector3& desiredCenter, Instance& inst) const;
    void finishGizmoDrag();
    void cancelGizmoDrag();
    std::string resizeDragLabel() const;
    void clearOrHideResizeGizmo();
    void captureGizmoUndoEntries(Instance* inst);
    void recordGizmoUndo();
    void applyResizeDrag(Instance* inst, Spatial& spatial, const ResizeGizmo::DragResult& drag);
    void applyCollisionFit(Instance& inst);
    ViewportGeometry::WorldAabb collectResizeWorldAabb(Instance& inst, Spatial& spatial) const;

    ViewportRenderDesc m_lastSceneRequest;
    bool m_hasLastSceneRequest = false;
};
