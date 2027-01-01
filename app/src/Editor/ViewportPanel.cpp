#include <Editor/ViewportPanel.hpp>
#include <Editor/PropertiesPanel.hpp>
#include <Editor/ViewportFocusManager.hpp>
#include <Editor/CommandHistory.hpp>
#include <Editor/SceneHierarchyPanel.hpp>
#include <Editor/GizmoDrawing.hpp>
#include <Editor/Localization.hpp>
#include <Editor/MoveGizmo.hpp>
#include <Editor/ResizeGizmo.hpp>
#include <Editor/RotateGizmo.hpp>
#include <Editor/ViewportGeometry.hpp>
#include <Editor/ViewportSceneQueries.hpp>
#include <Math/Matrix4.hpp>
#include <Util/FrameProfiler.hpp>
#include <include/imgui/imgui.h>
#include <Instances/BaseCube.hpp>
#include <Instances/Spatial.hpp>
#include <Instances/System.hpp>
#include <Instances/MeshCube.hpp>
#include <Instances/Decal.hpp>
#include <Instances/Weld.hpp>
#include <Instances/Camera.hpp>
#include <Core/SystemState.hpp>
#include <Core/GameGuiDrawing.hpp>
#include <Core/Physics.hpp>
#include <Core/Terrain.hpp>
#include <Core/TerrainStreamer.hpp>
#include <Util/Logger.hpp>
#include <Core/SceneRuntime.hpp>
#include <algorithm>
#include <cmath>

// ===================================================
//  ViewportPanel 実装
// ===================================================

ViewportPanel::ViewportPanel()
    : EditorPanel("Viewport") {
}

ViewportPanel::~ViewportPanel() {
    endOwnCameraDrag();
    if (m_sceneRenderer) {
        m_sceneRenderer->removeViewport(*this);
        m_sceneRenderer = nullptr;
    }
}



// 独立カメラ: yaw/pitchから回転を合成（yaw→pitch、-Z前方）
Quaternion ViewportPanel::ownCamRot() const {
    Quaternion qYaw   = Quaternion::fromAxisAngle(Vector3(0.0f, 1.0f, 0.0f), m_camYaw);
    Quaternion qPitch = Quaternion::fromAxisAngle(Vector3(1.0f, 0.0f, 0.0f), m_camPitch);
    return qYaw * qPitch * m_camRoll;
}

Vector3 ViewportPanel::camPos() const {
    if (m_useOwnCamera) return m_camPos;
    if (user && user->getActiveCamera()) return user->getActiveCamera()->getCFrame().Position;
    return user ? user->cpos : Vector3{};
}
Vector3 ViewportPanel::camForward() const {
    if (m_useOwnCamera) return ownCamRot().getForward();
    if (user && user->getActiveCamera()) return user->getActiveCamera()->getCFrame().Rotation.getForward();
    return user ? user->forward : Vector3(0, 0, -1);
}
Vector3 ViewportPanel::camRight() const {
    if (m_useOwnCamera) return ownCamRot().getRight();
    if (user && user->getActiveCamera()) return user->getActiveCamera()->getCFrame().Rotation.getRight();
    return user ? user->right : Vector3(1, 0, 0);
}
Vector3 ViewportPanel::camUp() const {
    if (m_useOwnCamera) return ownCamRot().getUp();
    if (user && user->getActiveCamera()) return user->getActiveCamera()->getCFrame().Rotation.getUp();
    return user ? user->up : Vector3(0, 1, 0);
}

// userカメラの位置/向きから独立カメラを初期化（yaw/pitchをforwardから復元）
void ViewportPanel::initOwnCameraFrom(const User& u) {
    setOwnCameraFrame(u.getCameraCFrame());
}

void ViewportPanel::setOwnCameraFrame(const CFrame& frame) {
    m_camPos = frame.Position;
    Vector3 f = frame.Rotation.getForward();
    float fy = std::clamp(f.y, -1.0f, 1.0f);
    m_camPitch = std::asin(fy) * 180.0f / 3.14159265f;
    m_camYaw   = std::atan2(-f.x, -f.z) * 180.0f / 3.14159265f;
    m_camRoll = Quaternion();
    m_camRoll = ownCamRot().conjugate() * frame.Rotation;
}

void ViewportPanel::initOwnCameraFrom(const Camera& camera, Workspace* targetWorkspace) {
    if (!m_useOwnCamera && user) {
        user->setControlMode(User::ControlMode::Free);
        user->setFreeCameraFrom(camera);
        return;
    }
    m_useOwnCamera = true;
    onSceneWorkspaceChanged(targetWorkspace);
    setOwnCameraFrame(camera.getCFrame());
}

void ViewportPanel::onSceneWorkspaceChanged(Workspace* newWorkspace) {
    if (m_ownCamDragging && user) {
        user->endExternalCameraDrag();
        m_ownCamDragging = false;
    }
    // 旧シーンの対象を持つ Undo を新しい履歴へ残さない。
    cancelGizmoDrag();
    workspace = newWorkspace;
    if (m_useOwnCamera) {
        m_ownWorkspace.reset();
        if (newWorkspace) {
            if (newWorkspace->Parent.expired()) {
                RCBN_WARN("ViewportPanel: secondary Workspace '" << newWorkspace->Name
                          << "' has no parent");
                workspace = nullptr;
            } else {
                try {
                    m_ownWorkspace = std::static_pointer_cast<Workspace>(
                        newWorkspace->shared_from_this());
                } catch (const std::bad_weak_ptr&) {
                    RCBN_WARN("ViewportPanel: secondary Workspace '" << newWorkspace->Name
                              << "' is not owned by a shared pointer");
                    workspace = nullptr;
                }
            }
        }
    }
    m_noSignal = false;
    m_noSignalReason.clear();
    m_lastSignalLog.clear();
}

void ViewportPanel::drawNoSignal(const ViewportLayout& layout) {
    if (!m_noSignal) return;
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled(layout.contentOrigin,
                        ImVec2(layout.contentOrigin.x + layout.width,
                               layout.contentOrigin.y + layout.height),
                        IM_COL32(30, 70, 170, 255));
    const ImVec2 center(layout.contentOrigin.x + layout.width * 0.5f,
                        layout.contentOrigin.y + layout.height * 0.5f);
    const char* label = "No Signal";
    const ImVec2 textSize = ImGui::CalcTextSize(label);
    draw->AddText(ImVec2(center.x - textSize.x * 0.5f, center.y - textSize.y * 0.5f),
                  IM_COL32(255, 255, 255, 255), label);
}

void ViewportPanel::onRender() {
    // パディングを削除してゲームビューをパネルに密着させる
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::SetNextWindowSize(ImVec2(800, 600), ImGuiCond_FirstUseEver);

    if (!ImGui::Begin(title.c_str(), &isOpen,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        endOwnCameraDrag();
        finishGizmoDrag();
        ImGui::PopStyleVar();
        ImGui::End();
        return;
    }

    const ViewportLayout layout = renderLayoutAndScene();
    updateViewportFocus();
    if (m_noSignal) {
        endOwnCameraDrag();
        finishGizmoDrag();
    } else {
        updateOwnCameraInput();
    }
    // ツールバーのGUIタブ中は画面GUIだけを編集し、3Dのクリック操作（ブラシ・Weld・選択・
    // 矩形選択・ギズモ・自由ドラッグ・ピボット）を止める。GUIタブ以外ではGUIはクリックを素通りする
    if (m_noSignal) {
        drawFocusBorder();
    } else if (isGuiEditMode()) {
        finishGizmoDrag();
        updateGuiEdit(layout);
        drawFocusBorder();
    } else {
        const bool terrainBrushActive = updateTerrainBrush(layout);
        const bool weldModeConsumedClick = updateWeldMode(layout);
        {
            FrameProfiler::Scope click("ui.viewportClick");
            handleViewportClick(layout, terrainBrushActive, weldModeConsumedClick);
        }
        updateBoxSelection(layout);
        drawFocusBorder();
        {
            FrameProfiler::Scope gizmo("ui.viewportGizmo");
            updateGizmo(layout);
        }
        drawHoverHighlight(layout);
        {
            FrameProfiler::Scope freeDrag("ui.viewportFreeDrag");
            updateFreeDrag(layout);
        }
        if (isSelectMode() && m_isDraggingSelected) {
            refreshViewportScene();
        }
        handlePivotShortcut(layout);
    }
    if (!m_noSignal) handleFocusShortcut();

    ImGui::PopStyleVar();
    ImGui::End();
}

bool ViewportPanel::ViewportLayout::contains(const ImVec2& point) const {
    return ViewportGeometry::containsScreenPoint(
        Vector2(contentOrigin.x, contentOrigin.y),
        Vector2(static_cast<float>(width), static_cast<float>(height)),
        Vector2(point.x, point.y));
}

ViewportPanel::ViewportLayout ViewportPanel::renderLayoutAndScene() {
    ViewportLayout layout;

    // パネルの利用可能サイズ
    ImVec2 avail = ImGui::GetContentRegionAvail();
    if (avail.x < 1.0f) avail.x = 1.0f;
    if (avail.y < 1.0f) avail.y = 1.0f;


    const auto ownWorkspace = m_ownWorkspace.lock();
    Workspace* renderWorkspace = nullptr;
    if (!m_useOwnCamera) {
        if (user) user->recoverFreeCameraWorkspace();
        auto camera = user ? user->getActiveCamera() : nullptr;
        renderWorkspace = camera ? camera->getReferencedWorkspace() : nullptr;
        workspace = renderWorkspace;
        if (!renderWorkspace && user) {
            user->m_gameVpW = 0;
            user->m_gameVpH = 0;
        }
        m_noSignal = !camera || !renderWorkspace;
        m_noSignalReason = !camera ? (user && user->getControlMode() == User::ControlMode::Free
            ? "User.FreeCamera is unset" : "User.Camera is unset") :
            (!renderWorkspace ? "Active Camera '" + camera->Name + "' Workspace '" +
                camera->WorkspacePath + "' is unset or invalid" : "");
    } else {
        if (ownWorkspace && !ownWorkspace->Parent.expired()) {
            renderWorkspace = ownWorkspace.get();
        }
        workspace = renderWorkspace;
        m_noSignal = renderWorkspace == nullptr;
        m_noSignalReason = m_noSignal ? "FreeCamera has no Workspace" : "";
    }
    if (m_noSignal) {
        if (m_noSignalReason != m_lastSignalLog) {
            RCBN_WARN("ViewportPanel: " << m_noSignalReason);
            m_lastSignalLog = m_noSignalReason;
        }
    } else {
        m_lastSignalLog.clear();
    }

    // System.BaseResolution のアスペクト比を維持したレターボックスサイズを計算
    // (System が見つからない/不正な場合は既定 1920x1080 のアスペクトにフォールバック)
    float baseW = 1920.f, baseH = 1080.f;
    bool useFixedResolution = true;
    if (renderWorkspace) {
        if (auto parent = renderWorkspace->Parent.lock(); parent && parent->IsA("System")) {
            auto* sys = static_cast<System*>(parent.get());
            if (sys->BaseResolution.x > 0.f) baseW = sys->BaseResolution.x;
            if (sys->BaseResolution.y > 0.f) baseH = sys->BaseResolution.y;
            useFixedResolution = sys->UseFixedResolution;
        }
    }
    // System.UseFixedResolution が false なら黒帯を付けず、パネルの実サイズをそのまま描画解像度にする
    float letterboxScale = (std::min)(avail.x / baseW, avail.y / baseH);
    int w = useFixedResolution ? (int)(baseW * letterboxScale) : (int)avail.x;
    int h = useFixedResolution ? (int)(baseH * letterboxScale) : (int)avail.y;
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    ViewportRenderDesc sceneRequest;
    sceneRequest.workspace          = renderWorkspace;
    sceneRequest.primarySelection   = selectedInstance ? *selectedInstance : nullptr;
    sceneRequest.selectionTargets   = selectedInstances;
    const ImGuiViewport* currentViewport = ImGui::GetWindowViewport();
    m_platformHandle = currentViewport ? currentViewport->PlatformHandle : nullptr;
    const ImVec2 framebufferScale = currentViewport
        ? currentViewport->FramebufferScale : ImVec2(1.0f, 1.0f);
    const float dpiScaleX = m_sceneRenderer && framebufferScale.x > 0.0f
        ? framebufferScale.x : 1.0f;
    const float dpiScaleY = m_sceneRenderer && framebufferScale.y > 0.0f
        ? framebufferScale.y : 1.0f;
    sceneRequest.width              = m_sceneRenderer
        ? (std::max)(1, static_cast<int>(std::lround(w * dpiScaleX))) : w;
    sceneRequest.height             = m_sceneRenderer
        ? (std::max)(1, static_cast<int>(std::lround(h * dpiScaleY))) : h;
    sceneRequest.renderHighlights  = true;
    if (user || m_useOwnCamera) {
        sceneRequest.cameraPosition = camPos();
        sceneRequest.cameraForward  = camForward();
        sceneRequest.cameraUp       = camUp();
    }
    sceneRequest.renderPhysicsDebug   = showPhysicsDebug;
    sceneRequest.renderRenderingDebug = showRenderingDebug;
    sceneRequest.isFocused            = isViewportFocused;
    m_lastSceneRequest = sceneRequest;
    m_hasLastSceneRequest = !m_noSignal;
    const ViewportImage image = m_noSignal ? ViewportImage{} : renderScene(sceneRequest);

    // パネルの画面座標原点（タイトルバー分を除いた正確な左上）
    ImVec2 panelOrigin;
    {
        ImVec2 wp = ImGui::GetWindowPos();
        ImVec2 cm = ImGui::GetWindowContentRegionMin();
        panelOrigin = ImVec2(wp.x + cm.x, wp.y + cm.y);
    }

    // レターボックス（黒帯）: パネル全体を黒で塗りつぶしてから中央にFBO画像を配置する
    ImGui::GetWindowDrawList()->AddRectFilled(
        panelOrigin, ImVec2(panelOrigin.x + avail.x, panelOrigin.y + avail.y), IM_COL32(0, 0, 0, 255));

    // FBO画像の実際の画面原点（レターボックス分オフセット）。以降のレイキャスト・ギズモも
    // この contentOrigin と w/h（レターボックス後のFBOサイズ）を使うため自動的に追従する
    ImVec2 contentOrigin(
        panelOrigin.x + (avail.x - (float)w) * 0.5f,
        panelOrigin.y + (avail.y - (float)h) * 0.5f);

    // FBO のカラーテクスチャを表示
    ImGui::SetCursorScreenPos(contentOrigin);
    if (image.texture.GetTexID() == ImTextureID_Invalid) {
        // A workspace may not be available during the first editor frame.  Do
        // not submit the backend's invalid texture sentinel as a draw command.
        ImGui::Dummy(ImVec2((float)w, (float)h));
    } else {
        ImGui::Image(image.texture, ImVec2((float)w, (float)h), image.uv0, image.uv1);
    }

    // ゲーム内 GUI をビューポート上に重ねて描画
    if (renderWorkspace && m_sceneRenderer && !m_noSignal) {
        GameGuiRenderContext guiContext = GameGuiDrawing::makeContext(
            contentOrigin.x, contentOrigin.y, static_cast<float>(w), static_cast<float>(h),
            camPos(), camForward(), camRight(), camUp(),
            static_cast<float>(w) / static_cast<float>(h),
            /*recordUserViewport=*/!m_useOwnCamera);
        // 黒帯なしでは縦横比がBaseResolutionと違うため、Pixel単位のGUIを縦横同率で拡大して歪ませない
        guiContext.uniformPixelScale = !useFixedResolution;
        const ImVec2 mousePosition = ImGui::GetMousePos();
        const bool contentHovered = ViewportGeometry::containsScreenPoint(
            Vector2(contentOrigin.x, contentOrigin.y),
            Vector2(static_cast<float>(w), static_cast<float>(h)),
            Vector2(mousePosition.x, mousePosition.y));
        const bool focusClick = contentHovered && ImGui::IsWindowHovered() && ImGui::IsMouseClicked(0);
        const bool inputEnabled = SystemState::get().isPlaying && !m_useOwnCamera &&
                                  (ImGui::IsWindowFocused() || focusClick);
        const ImVec2 contentEnd(contentOrigin.x + w, contentOrigin.y + h);
        ImGui::PushClipRect(contentOrigin, contentEnd, true);
        m_sceneRenderer->renderGameGui(*renderWorkspace, user, guiContext, inputEnabled);
        ImGui::PopClipRect();
    }

    // レターボックス外側の黒帯を最前面に重ね描きする（BillboardGui等の3D投影GUIは
    // レターボックス矩形外へはみ出して描画されうるため、最後に上書きして必ず隠す）
    {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        float panelL = panelOrigin.x,          panelT = panelOrigin.y;
        float panelR = panelOrigin.x + avail.x, panelB = panelOrigin.y + avail.y;
        float imgL = contentOrigin.x,           imgT = contentOrigin.y;
        float imgR = contentOrigin.x + (float)w, imgB = contentOrigin.y + (float)h;
        if (imgL > panelL) dl->AddRectFilled(ImVec2(panelL, panelT), ImVec2(imgL, panelB), IM_COL32(0, 0, 0, 255));
        if (imgR < panelR) dl->AddRectFilled(ImVec2(imgR, panelT), ImVec2(panelR, panelB), IM_COL32(0, 0, 0, 255));
        if (imgT > panelT) dl->AddRectFilled(ImVec2(panelL, panelT), ImVec2(panelR, imgT), IM_COL32(0, 0, 0, 255));
        if (imgB < panelB) dl->AddRectFilled(ImVec2(panelL, imgB), ImVec2(panelR, panelB), IM_COL32(0, 0, 0, 255));
    }

    layout.availableSize = avail;
    layout.panelOrigin = panelOrigin;
    layout.contentOrigin = contentOrigin;
    layout.width = w;
    layout.height = h;
    layout.uniformGuiScale = !useFixedResolution;
    drawNoSignal(layout);
    return layout;
}

ViewportPanel::ViewportImage ViewportPanel::renderScene(const ViewportRenderDesc& request) {
    if (m_sceneRenderer) {
        ViewportImage image;
        image.texture = m_sceneRenderer->renderViewport(*this, request);
        image.uv0 = ImVec2(0.0f, 0.0f);
        image.uv1 = ImVec2(1.0f, 1.0f);
        return image;
    }

    return {};
}

void ViewportPanel::refreshViewportScene() {
    if (!m_hasLastSceneRequest || m_noSignal || !m_sceneRenderer) {
        return;
    }
    m_lastSceneRequest.primarySelection = selectedInstance ? *selectedInstance : nullptr;
    m_lastSceneRequest.selectionTargets = selectedInstances;
    renderScene(m_lastSceneRequest);
}

void ViewportPanel::updateViewportFocus() {
    isHoveringViewport = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows);

    if (!isHoveringViewport && (ImGui::IsMouseClicked(0) || ImGui::IsMouseClicked(1))) {
        if (isViewportFocused) {
            ViewportFocusManager::getInstance().clearFocus();
        }
    }

    if (isHoveringViewport && (ImGui::IsMouseClicked(0) || ImGui::IsMouseClicked(1))) {
        ViewportFocusManager::getInstance().onFocusViewport(this);
        ImGui::SetWindowFocus();
    }

    if (isHoveringViewport && ImGui::GetIO().MouseWheel != 0.0f) {
        ViewportFocusManager::getInstance().onFocusViewport(this);
    }
}

void ViewportPanel::endOwnCameraDrag() {
    if (!m_ownCamDragging) return;
    if (user) user->endExternalCameraDrag();
    m_ownCamDragging = false;
}

void ViewportPanel::updateOwnCameraInput() {
    if (m_useOwnCamera) {
        ImGuiIO& io = ImGui::GetIO();
        // 右ドラッグで視点回転（プライマリと同じカーソルロック+アンカー方式）
        bool rightDown = ImGui::IsMouseDown(ImGuiMouseButton_Right);
        const bool windowFocused = !io.AppFocusLost && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
        if (!windowFocused) {
            endOwnCameraDrag();
        } else if (!m_ownCamDragging) {
            if (isHoveringViewport && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
                user->beginExternalCameraDrag();
                m_ownCamDragging = true;
            }
        } else if (rightDown) {
            double dx = 0.0, dy = 0.0;
            user->sampleExternalCameraDrag(dx, dy);
            const float rotationSpeed = user->getCamera()
                ? user->getCamera()->mouseRotationSpeed : user->mouseRotationSpeed;
            m_camYaw   -= static_cast<float>(dx) * rotationSpeed;
            m_camPitch -= static_cast<float>(dy) * rotationSpeed;
            if (m_camPitch >  89.0f) m_camPitch =  89.0f;
            if (m_camPitch < -89.0f) m_camPitch = -89.0f;
        } else {
            endOwnCameraDrag();
        }
        // フォーカス中はWASD+E/Qで移動
        // Ctrl押下中はショートカット(Ctrl+S等)と衝突するので移動しない
        if (isViewportFocused && !io.WantTextInput && !io.KeyCtrl) {
            float spd = user->speed;
            Vector3 fwd = camForward(), right = camRight(), up = camUp();
            if (ImGui::IsKeyDown(ImGuiKey_W)) m_camPos = m_camPos + fwd   *  spd;
            if (ImGui::IsKeyDown(ImGuiKey_S)) m_camPos = m_camPos + fwd   * -spd;
            if (ImGui::IsKeyDown(ImGuiKey_D)) m_camPos = m_camPos + right *  spd;
            if (ImGui::IsKeyDown(ImGuiKey_A)) m_camPos = m_camPos + right * -spd;
            if (ImGui::IsKeyDown(ImGuiKey_E)) m_camPos = m_camPos + up    *  spd;
            if (ImGui::IsKeyDown(ImGuiKey_Q)) m_camPos = m_camPos + up    * -spd;
        }
        // ホバー中ホイールで前後ドリー
        if (isHoveringViewport && io.MouseWheel != 0.0f) {
            const float zoomSpeed = user->getCamera()
                ? user->getCamera()->mouseZoomSpeed : user->mouseZoomSpeed;
            m_camPos = m_camPos + camForward() * (io.MouseWheel * zoomSpeed);
        }
    }
}

ViewportGeometry::Ray ViewportPanel::makeMouseRay(const ViewportLayout& layout) const {
    const ImVec2 mousePosition = ImGui::GetMousePos();
    return ViewportGeometry::makeScreenRay(
        camPos(), camForward(), camRight(), camUp(),
        Vector2(mousePosition.x - layout.contentOrigin.x,
                mousePosition.y - layout.contentOrigin.y),
        Vector2(static_cast<float>(layout.width), static_cast<float>(layout.height)));
}

Matrix4 ViewportPanel::viewportViewProjection(const ViewportLayout& layout) const {
    const float aspect = (layout.height > 0)
        ? static_cast<float>(layout.width) / static_cast<float>(layout.height)
        : 1.0f;
    const Matrix4 proj = Matrix4::Perspective(45.0f, aspect, 0.1f, 10000.0f);
    const Vector3 target = camPos() + camForward();
    const Matrix4 view = Matrix4::LookAt(camPos(), target, camUp());
    return proj * view;
}

GizmoView ViewportPanel::makeGizmoView(const ViewportLayout& layout) const {
    GizmoView view;
    view.viewProjection = viewportViewProjection(layout);
    view.cameraPosition = camPos();
    view.cameraForward = camForward();
    view.viewportOrigin = Vector2(layout.contentOrigin.x, layout.contentOrigin.y);
    view.viewportSize = Vector2(
        static_cast<float>(layout.width),
        static_cast<float>(layout.height));
    return view;
}

bool ViewportPanel::isGizmoInteractionActive() const {
    return m_moveGizmo.isDragging() || m_rotateGizmo.isDragging() || m_resizeGizmo.isDragging();
}

bool ViewportPanel::canBeginGizmoDrag(const ViewportLayout& layout) const {
    const ImVec2 mousePosition = ImGui::GetMousePos();
    return ImGui::IsMouseClicked(ImGuiMouseButton_Left) &&
        isHoveringViewport &&
        layout.contains(mousePosition) &&
        !ImGui::IsAnyItemActive() &&
        !ImGui::IsAnyItemHovered();
}

namespace {

const char* gizmoAxisName(int axis) {
    if (axis == 0) {
        return "X";
    }
    if (axis == 1) {
        return "Y";
    }
    if (axis == 2) {
        return "Z";
    }
    RCBN_WARN("ViewportPanel: gizmo axis must be 0, 1, or 2");
    return "?";
}

bool gizmoTargetUsable(Instance* instance) {
    return instance && !instance->Parent.expired() && instance->IsA("Spatial") &&
        !ViewportSceneQueries::isLockedBaseCube(instance);
}

} // namespace

// 移動・回転ギズモの中心と軸。従来の配置規則を維持する。
bool ViewportPanel::gizmoFrame(bool rotate, Vector3& center, Quaternion& rotation) const {
    if (!selectedInstance || !*selectedInstance || !(*selectedInstance)->IsA("Spatial")) {
        return false;
    }
    Instance* inst = *selectedInstance;
    Spatial* spatial = static_cast<Spatial*>(inst);
    const bool local = gizmoMode == GizmoSpace::Local;

    if (inst->IsA("Model")) {
        const ViewportGeometry::WorldAabb aabb =
            ViewportSceneQueries::computeDescendantWorldAabb(*inst);
        center = aabb.valid
            ? (aabb.minimum + aabb.maximum) * 0.5f
            : spatial->getWorldPosition();
        rotation = local ? spatial->getWorldCFrame().Rotation : Quaternion();
        return true;
    }

    // 複数選択は集合の中心に置く。移動は LOCAL でもワールド軸、回転の LOCAL だけ primary の軸を使う。
    if (hasMultiSelection()) {
        ViewportGeometry::WorldAabb aabb;
        for (Instance* other : *selectedInstances) {
            if (!gizmoTargetUsable(other) || !other->IsA("BaseCube")) {
                continue;
            }
            Spatial* selectedSpatial = static_cast<Spatial*>(other);
            ViewportGeometry::accumulateWorldAabb(
                aabb, selectedSpatial->getWorldCFrame(), selectedSpatial->Size);
        }
        center = aabb.valid
            ? (aabb.minimum + aabb.maximum) * 0.5f
            : spatial->getWorldPosition();
        rotation = (rotate && local) ? spatial->getWorldCFrame().Rotation : Quaternion();
        return true;
    }

    if (!rotate && m_pivotActive) {
        center = m_pivotWorld;
        rotation = local ? spatial->getWorldCFrame().Rotation : Quaternion();
        return true;
    }

    center = spatial->getWorldPosition();
    rotation = local ? spatial->getWorldCFrame().Rotation : Quaternion();
    return true;
}

bool ViewportPanel::configureMoveGizmo(const ViewportLayout& layout) {
    if (!isMoveMode() || !user) {
        if (!m_moveGizmo.isDragging()) {
            m_moveGizmo.clear();
        }
        return false;
    }
    if (selectedInstance && *selectedInstance &&
        ViewportSceneQueries::isLockedBaseCube(*selectedInstance)) {
        if (!m_moveGizmo.isDragging()) {
            m_moveGizmo.clear();
        }
        return false;
    }
    Vector3 center;
    Quaternion rotation;
    if (!gizmoFrame(false, center, rotation)) {
        if (!m_moveGizmo.isDragging()) {
            m_moveGizmo.clear();
        }
        return false;
    }
    // ドラッグ中は開始時の中心と軸を使う。ギズモ自体は適用後の中心へ追従させる。
    if (m_moveGizmo.isDragging()) {
        center = m_gizmoDragCenter + m_moveGizmo.dragResult().delta;
    }
    return m_moveGizmo.configure(center, rotation, user->gizmoSize, makeGizmoView(layout));
}

bool ViewportPanel::configureRotateGizmo(const ViewportLayout& layout) {
    if (!isRotateMode() || !user) {
        if (!m_rotateGizmo.isDragging()) {
            m_rotateGizmo.clear();
        }
        return false;
    }
    if (selectedInstance && *selectedInstance &&
        ViewportSceneQueries::isLockedBaseCube(*selectedInstance)) {
        if (!m_rotateGizmo.isDragging()) {
            m_rotateGizmo.clear();
        }
        return false;
    }
    Vector3 center;
    Quaternion rotation;
    if (!gizmoFrame(true, center, rotation)) {
        if (!m_rotateGizmo.isDragging()) {
            m_rotateGizmo.clear();
        }
        return false;
    }
    if (m_rotateGizmo.isDragging()) {
        // 回転中は中心を固定し、LOCAL のリングだけ対象と一緒に回す。
        center = m_gizmoDragCenter;
        if (gizmoMode == GizmoSpace::Local) {
            rotation = m_rotateGizmo.dragResult().rotation * rotation;
            if (!rotation.tryNormalize()) {
                RCBN_WARN("ViewportPanel::configureRotateGizmo: rotated gizmo axes are invalid");
                return false;
            }
        }
    }
    return m_rotateGizmo.configure(center, rotation, user->gizmoSize, makeGizmoView(layout));
}

void ViewportPanel::clearOrHideResizeGizmo() {
    if (m_resizeGizmo.isDragging()) {
        m_resizeGizmo.hideHandles();
        return;
    }
    m_resizeGizmo.clear();
}

bool ViewportPanel::configureResizeGizmo(const ViewportLayout& layout) {
    if (!isResizeMode() || !selectedInstance || !*selectedInstance || !user) {
        clearOrHideResizeGizmo();
        return false;
    }

    Instance* inst = *selectedInstance;
    if (ViewportSceneQueries::isLockedBaseCube(inst) || inst->IsA("Model") || !inst->IsA("Spatial")) {
        clearOrHideResizeGizmo();
        return false;
    }

    Spatial* spatial = static_cast<Spatial*>(inst);
    const Vector3 size = spatial->Size;
    if (size.x <= 0.0f || size.y <= 0.0f || size.z <= 0.0f) {
        if (inst->IsA("BaseCube") || inst->IsA("SurfaceMark")) {
            RCBN_WARN("ViewportPanel::configureResizeGizmo: resize target size is not positive");
        }
        clearOrHideResizeGizmo();
        return false;
    }

    const Matrix4 viewProjection = viewportViewProjection(layout);
    const Vector2 viewportOrigin(layout.contentOrigin.x, layout.contentOrigin.y);
    const Vector2 viewportSize(
        static_cast<float>(layout.width),
        static_cast<float>(layout.height));
    const Quaternion worldRotation = spatial->getWorldCFrame().Rotation;
    const bool useWorldHandles = hasMultiSelection() || gizmoMode == GizmoSpace::World;
    if (useWorldHandles) {
        const ViewportGeometry::WorldAabb aabb = collectResizeWorldAabb(*inst, *spatial);
        if (!aabb.valid) {
            RCBN_WARN("ViewportPanel::configureResizeGizmo: world AABB is invalid");
            clearOrHideResizeGizmo();
            return false;
        }
        return m_resizeGizmo.configureWorld(
            aabb, worldRotation, viewProjection, viewportOrigin, viewportSize);
    }

    const Vector3 localCenterFactor = inst->IsA("SurfaceMark")
        ? Vector3(0.0f, 0.0f, -0.5f)
        : Vector3(0.0f, 0.0f, 0.0f);
    return m_resizeGizmo.configureLocal(
        spatial->getWorldPosition(),
        worldRotation,
        size,
        localCenterFactor,
        viewProjection,
        viewportOrigin,
        viewportSize);
}

bool ViewportPanel::isPointerOverGizmo(const ViewportLayout& layout) {
    if (!isGizmoMode()) {
        return false;
    }
    const ImVec2 mousePosition = ImGui::GetMousePos();
    const Vector2 mouseScreen(mousePosition.x, mousePosition.y);
    // クリック選択はギズモ更新より先に走るので、現在の配置で判定し直す。
    if (isResizeMode()) {
        configureResizeGizmo(layout);
        return m_resizeGizmo.isOver(mouseScreen);
    }
    if (isMoveMode()) {
        configureMoveGizmo(layout);
        return m_moveGizmo.isOver(mouseScreen);
    }
    configureRotateGizmo(layout);
    return m_rotateGizmo.isOver(mouseScreen);
}

ViewportGeometry::WorldAabb ViewportPanel::collectResizeWorldAabb(
        Instance& inst,
        Spatial& spatial) const {
    ViewportGeometry::WorldAabb aabb;
    if (hasMultiSelection() && selectedInstances) {
        for (Instance* other : *selectedInstances) {
            if (!other || other->Parent.expired() || !other->IsA("BaseCube") ||
                    ViewportSceneQueries::isLockedBaseCube(other)) {
                continue;
            }
            Spatial* selectedSpatial = static_cast<Spatial*>(other);
            ViewportGeometry::accumulateWorldAabb(
                aabb,
                selectedSpatial->getWorldCFrame(),
                selectedSpatial->Size);
        }
        return aabb;
    }

    CFrame worldCFrame = spatial.getWorldCFrame();
    if (inst.IsA("SurfaceMark")) {
        worldCFrame.Position = worldCFrame.Position + worldCFrame.Rotation.rotate(
            Vector3(0.0f, 0.0f, -spatial.Size.z * 0.5f));
    }
    ViewportGeometry::accumulateWorldAabb(aabb, worldCFrame, spatial.Size);
    return aabb;
}

void ViewportPanel::captureGizmoUndoEntries(Instance* inst) {
    m_gizmoEntries.clear();
    if (!inst) {
        RCBN_WARN("ViewportPanel::captureGizmoUndoEntries: instance is null");
        return;
    }
    std::vector<Instance*> targets = hasMultiSelection()
        ? *selectedInstances : std::vector<Instance*>{ inst };
    for (Instance* tgt : targets) {
        if (gizmoTargetUsable(tgt)) {
            Spatial* sp = static_cast<Spatial*>(tgt);
            m_gizmoEntries.push_back({
                std::static_pointer_cast<Spatial>(tgt->shared_from_this()),
                { sp->getPosition(), sp->Size, sp->getRotation() }, {}
            });
        }
    }
}

void ViewportPanel::recordGizmoUndo() {
    if (m_history && !m_gizmoEntries.empty()) {
        std::vector<MultiGizmoCommand::Entry> kept;
        for (auto& e : m_gizmoEntries) {
            if (!e.target || e.target->Parent.expired()) {
                continue;
            }
            e.after = { e.target->getPosition(), e.target->Size, e.target->getRotation() };
            kept.push_back(e);
        }
        if (!kept.empty()) {
            m_history->record(std::make_unique<MultiGizmoCommand>(std::move(kept)));
        }
    }
    m_gizmoEntries.clear();
}

void ViewportPanel::beginGizmoDrag(Instance* inst) {
    m_gizmoDragTargets.clear();
    m_gizmoDragSelection.clear();
    m_gizmoDragOwner = inst;
    m_gizmoAppliedDelta = Vector3();
    m_gizmoAppliedAngle = 0.0f;
    m_gizmoHasApplied = false;
    m_gizmoLabel.clear();
    if (!inst) {
        RCBN_WARN("ViewportPanel::beginGizmoDrag: instance is null");
        return;
    }
    if (selectedInstances) {
        m_gizmoDragSelection = *selectedInstances;
    }
    captureGizmoUndoEntries(inst);
    if (m_gizmoEntries.empty()) {
        RCBN_WARN("ViewportPanel::beginGizmoDrag: no undo entries captured");
    }

    // Model は子孫ごと動くので、primary だけを開始姿勢として持つ。
    std::vector<Instance*> targets = (hasMultiSelection() && !inst->IsA("Model"))
        ? *selectedInstances : std::vector<Instance*>{ inst };
    for (Instance* tgt : targets) {
        if (!gizmoTargetUsable(tgt)) {
            continue;
        }
        Spatial* spatial = static_cast<Spatial*>(tgt);
        GizmoDragTarget entry;
        entry.target = std::static_pointer_cast<Spatial>(tgt->shared_from_this());
        entry.startWorld = spatial->getWorldCFrame();
        m_gizmoDragTargets.push_back(entry);
    }
}

bool ViewportPanel::gizmoDragSelectionChanged() const {
    if (!selectedInstance || *selectedInstance != m_gizmoDragOwner) {
        return true;
    }
    if (!selectedInstances) {
        return !m_gizmoDragSelection.empty();
    }
    return *selectedInstances != m_gizmoDragSelection;
}

Vector3 ViewportPanel::fitGizmoCenter(
        const Vector3& currentCenter,
        const Vector3& desiredCenter,
        Instance& inst) const {
    if (!collisionFit || !workspace) {
        return desiredCenter;
    }
    const ViewportSceneQueries::MovementBounds bounds =
        ViewportSceneQueries::computeMovementBounds(inst);
    if (!bounds.valid) {
        return desiredCenter;
    }
    const float rx = std::abs(desiredCenter.x - currentCenter.x) > 1e-5f
        ? ViewportSceneQueries::fitOnAxis(
            *workspace, {desiredCenter.x, currentCenter.y, currentCenter.z}, bounds, inst, 0)
        : currentCenter.x;
    const float ry = std::abs(desiredCenter.y - currentCenter.y) > 1e-5f
        ? ViewportSceneQueries::fitOnAxis(
            *workspace, {rx, desiredCenter.y, currentCenter.z}, bounds, inst, 1)
        : currentCenter.y;
    const float rz = std::abs(desiredCenter.z - currentCenter.z) > 1e-5f
        ? ViewportSceneQueries::fitOnAxis(
            *workspace, {rx, ry, desiredCenter.z}, bounds, inst, 2)
        : currentCenter.z;
    return Vector3(rx, ry, rz);
}

void ViewportPanel::applyMoveDrag(const Vector3& requestedDelta) {
    if (!m_gizmoDragOwner || m_gizmoDragTargets.empty()) {
        RCBN_WARN("ViewportPanel::applyMoveDrag: drag targets are missing");
        return;
    }
    const Vector3 deltaChange = requestedDelta - m_gizmoAppliedDelta;
    if (m_gizmoHasApplied &&
        std::abs(deltaChange.x) <= 1e-6f &&
        std::abs(deltaChange.y) <= 1e-6f &&
        std::abs(deltaChange.z) <= 1e-6f) {
        return;
    }

    Instance* inst = m_gizmoDragOwner;
    const bool modelTarget = inst->IsA("Model");
    const bool multi = hasMultiSelection() && !modelTarget;
    const bool pivot = m_pivotActive && !modelTarget;
    // 単一選択の移動は Workspace が無いと適用しない（旧経路と同じ）。
    if (!modelTarget && !multi && !pivot && !workspace) {
        RCBN_WARN("ViewportPanel::applyMoveDrag: workspace is null");
        return;
    }
    // 衝突フィットは Model と単一選択だけ。複数選択と Tab ピボットは従来どおり素通し。
    const bool useFit = !multi && !pivot && workspace != nullptr;

    Vector3 desiredCenter = m_gizmoDragCenter + requestedDelta;
    if (useFit) {
        Vector3 currentCenter = m_gizmoDragCenter + m_gizmoAppliedDelta;
        if (modelTarget) {
            const ViewportGeometry::WorldAabb aabb =
                ViewportSceneQueries::computeDescendantWorldAabb(*inst);
            if (aabb.valid) {
                currentCenter = (aabb.minimum + aabb.maximum) * 0.5f;
            }
        } else if (inst->IsA("Spatial")) {
            currentCenter = static_cast<Spatial*>(inst)->getWorldPosition();
        }
        desiredCenter = fitGizmoCenter(currentCenter, desiredCenter, *inst);
    }
    const Vector3 appliedDelta = desiredCenter - m_gizmoDragCenter;

    for (const GizmoDragTarget& entry : m_gizmoDragTargets) {
        if (!entry.target || entry.target->Parent.expired()) {
            continue;
        }
        ViewportGeometry::applyEditorWorldCFrame(
            *entry.target,
            CFrame(entry.startWorld.Position + appliedDelta, entry.startWorld.Rotation));
    }
    if (pivot) {
        m_pivotWorld = m_gizmoDragCenter + appliedDelta;
    }
    m_gizmoAppliedDelta = appliedDelta;
    m_gizmoHasApplied = true;

    const MoveGizmo::DragResult& drag = m_moveGizmo.dragResult();
    if (drag.kind == MoveGizmo::HandleKind::Axis) {
        const Vector3 axis = m_moveGizmo.axisDirection(drag.axis);
        m_gizmoLabel = GizmoDrawing::formatAxisTranslate(
            gizmoAxisName(drag.axis), Vector3::Dot(appliedDelta, axis));
    } else {
        const Vector3 first = m_moveGizmo.axisDirection(drag.axis);
        const Vector3 second = m_moveGizmo.axisDirection(drag.secondAxis);
        m_gizmoLabel = GizmoDrawing::formatPlaneTranslate(
            gizmoAxisName(drag.axis), Vector3::Dot(appliedDelta, first),
            gizmoAxisName(drag.secondAxis), Vector3::Dot(appliedDelta, second));
    }
}

void ViewportPanel::applyRotateDrag(const Quaternion& rotation, float angleDegrees) {
    if (!m_gizmoDragOwner || m_gizmoDragTargets.empty()) {
        RCBN_WARN("ViewportPanel::applyRotateDrag: drag targets are missing");
        return;
    }
    if (m_gizmoHasApplied && std::abs(angleDegrees - m_gizmoAppliedAngle) <= 1e-4f) {
        return;
    }
    if (!rotation.isNormalized()) {
        RCBN_WARN("ViewportPanel::applyRotateDrag: rotation is not normalized");
        return;
    }

    for (const GizmoDragTarget& entry : m_gizmoDragTargets) {
        if (!entry.target || entry.target->Parent.expired()) {
            continue;
        }
        const Vector3 offset = entry.startWorld.Position - m_gizmoDragCenter;
        const Vector3 newPosition = m_gizmoDragCenter + rotation.rotate(offset);
        Quaternion newRotation = rotation * entry.startWorld.Rotation;
        if (!newRotation.tryNormalize()) {
            RCBN_WARN("ViewportPanel::applyRotateDrag: rotated target rotation is invalid");
            continue;
        }
        ViewportGeometry::applyEditorWorldCFrame(
            *entry.target, CFrame(newPosition, newRotation));
    }
    m_gizmoAppliedAngle = angleDegrees;
    m_gizmoHasApplied = true;

    const int ring = m_rotateGizmo.dragResult().ring;
    const char* axisName = ring == RotateGizmo::SCREEN_RING
        ? Loc::t(Loc::LocKey::GizmoLabelScreen)
        : gizmoAxisName(ring);
    m_gizmoLabel = GizmoDrawing::formatRotate(axisName, angleDegrees);
}

void ViewportPanel::finishGizmoDrag() {
    const bool dragging = isGizmoInteractionActive();
    if (!dragging && m_gizmoEntries.empty() && m_gizmoDragTargets.empty()) {
        return;
    }
    if (dragging) {
        recordGizmoUndo();
    } else {
        m_gizmoEntries.clear();
    }
    m_moveGizmo.endDrag();
    m_rotateGizmo.endDrag();
    m_resizeGizmo.endDrag();
    m_multiScalePivotActive = false;
    m_gizmoDragTargets.clear();
    m_gizmoDragSelection.clear();
    m_gizmoDragOwner = nullptr;
    m_gizmoHasApplied = false;
    m_gizmoLabel.clear();
}

void ViewportPanel::cancelGizmoDrag() {
    m_moveGizmo.endDrag();
    m_rotateGizmo.endDrag();
    m_resizeGizmo.endDrag();
    m_moveGizmo.clear();
    m_rotateGizmo.clear();
    m_resizeGizmo.clear();
    m_multiScalePivotActive = false;
    m_gizmoEntries.clear();
    m_gizmoDragTargets.clear();
    m_gizmoDragSelection.clear();
    m_gizmoDragOwner = nullptr;
    m_gizmoHasApplied = false;
    m_gizmoLabel.clear();
}

std::string ViewportPanel::resizeDragLabel() const {
    if (!m_resizeGizmo.isDragging() || !selectedInstance || !*selectedInstance) {
        return {};
    }
    const ResizeGizmo::DragResult drag = m_resizeGizmo.dragResult();
    if (!drag.active || !drag.valid) {
        return {};
    }
    Instance* inst = *selectedInstance;
    if (!inst->IsA("Spatial")) {
        return {};
    }
    Spatial* spatial = static_cast<Spatial*>(inst);
    const char* sizeLabel = Loc::t(Loc::LocKey::GizmoLabelSize);

    if (hasMultiSelection()) {
        if (multiResizeMode == MultiResizeMode::GroupScale) {
            const ViewportGeometry::WorldAabb aabb = collectResizeWorldAabb(*inst, *spatial);
            if (!aabb.valid) {
                return {};
            }
            const float length = drag.axis == 0
                ? aabb.maximum.x - aabb.minimum.x
                : drag.axis == 1
                    ? aabb.maximum.y - aabb.minimum.y
                    : aabb.maximum.z - aabb.minimum.z;
            return GizmoDrawing::formatResize(
                gizmoAxisName(drag.axis),
                length - m_resizeGizmo.startAabbAxisLength(),
                sizeLabel,
                length);
        }
        const float size = drag.axis == 0 ? spatial->Size.x
            : drag.axis == 1 ? spatial->Size.y : spatial->Size.z;
        const float before = drag.axis == 0 ? m_scaleBeforeSize.x
            : drag.axis == 1 ? m_scaleBeforeSize.y : m_scaleBeforeSize.z;
        return GizmoDrawing::formatResize(gizmoAxisName(drag.axis), size - before, sizeLabel, size);
    }

    const float size = drag.localAxis == 0 ? spatial->Size.x
        : drag.localAxis == 1 ? spatial->Size.y : spatial->Size.z;
    const float before = drag.localAxis == 0 ? m_scaleBeforeSize.x
        : drag.localAxis == 1 ? m_scaleBeforeSize.y : m_scaleBeforeSize.z;
    return GizmoDrawing::formatResize(gizmoAxisName(drag.localAxis), size - before, sizeLabel, size);
}

bool ViewportPanel::updateTerrainBrush(const ViewportLayout& layout) {
    const int w = layout.width;
    const int h = layout.height;

    // ===================================================
    //  Terrainブラシ適用（有効時はクリックでの選択・ドラッグより優先する）
    // ===================================================
    bool terrainBrushActive = m_terrainBrush && m_terrainBrush->active;
    static constexpr double kTerrainBrushInterval = 0.15;  // 1段ずつ盛れるように適用間隔を間引く
    static constexpr float  kTerrainBrushMaxDist  = 400.0f; // グレージング角で遠方を誤編集しないよう距離制限
    double now = ImGui::GetTime();
    const ImVec2 mousePosition = ImGui::GetMousePos();
    const bool contentHovered = layout.contains(mousePosition);
    if (terrainBrushActive && isHoveringViewport && contentHovered && user && workspace) {
        const ViewportGeometry::Ray ray = makeMouseRay(layout);
        const Vector3 rayDir = ray.direction;
        const Vector3 rayOri = ray.origin;
        Vector3 hitPos;
        int32_t hitBx = 0, hitBy = 0, hitBz = 0, hitAxis = 1, hitSign = 1;
        bool terrainHit = false;

        // ストローク中は開始時Terrainに固定。開始前は全Enabled
        // Terrainをraycastし、最近のヒットだけを対象にする。
        Terrain* terrain = m_terrainBrushStrokeTarget.get();
        if (terrain && terrain->Enabled && terrain->streamer) {
            terrainHit = terrain->streamer->raycastVoxelFace(
                rayOri, rayDir, kTerrainBrushMaxDist, hitPos,
                hitBx, hitBy, hitBz, hitAxis, hitSign);
        } else {
            terrain = nullptr;
            float nearestDistance = kTerrainBrushMaxDist + 1.0f;
            for (Terrain* candidate : SceneRuntime::collectTerrains(workspace)) {
                if (!candidate || !candidate->Enabled || !candidate->streamer) continue;
                Vector3 candidateHit;
                int32_t bx = 0, by = 0, bz = 0, axis = 1, sign = 1;
                if (!candidate->streamer->raycastVoxelFace(
                        rayOri, rayDir, kTerrainBrushMaxDist, candidateHit,
                        bx, by, bz, axis, sign)) continue;
                const float distance = (candidateHit - rayOri).length();
                if (distance >= nearestDistance) continue;
                nearestDistance = distance;
                terrain = candidate;
                hitPos = candidateHit;
                hitBx = bx; hitBy = by; hitBz = bz;
                hitAxis = axis; hitSign = sign;
                terrainHit = true;
            }
        }
        if (terrain && terrain->Enabled && terrain->streamer) {
            // クリックでストローク開始。現在のUndo用差分バッファをこのTerrainに紐付けて記録開始する。
            if (ImGui::IsMouseClicked(0)) {
                m_terrainBrushDiff.clear();
                terrain->streamer->beginDiffCapture(&m_terrainBrushDiff);
                m_terrainBrushStrokeTarget = std::static_pointer_cast<Terrain>(terrain->shared_from_this());
            }

            // 物理シーンではなくブロックデータへ直接レイキャストする。常に最新の地形を
            // 参照するため、編集直後でも貫通（地中ワープ）が発生しない。
            // 面法線つきレイキャストで、ヒットした面の軸(axis)/符号(sign)を取得する。
            if (terrainHit) {
                // ヒット位置にブラシ範囲のガイドリングを描画（シーン描画済みFBOへ追記）。
                // クリック前でも「どこに当たるか」が見えるようマウス押下に関係なく毎フレーム描く。
                Vector3 brushNormal(0.0f, 0.0f, 0.0f);
                if (hitAxis == 0) brushNormal.x = (float)hitSign;
                else if (hitAxis == 1) brushNormal.y = (float)hitSign;
                else brushNormal.z = (float)hitSign;

                if (m_sceneRenderer) {
                    m_sceneRenderer->renderTerrainGuide(
                        *this, hitPos, brushNormal, m_terrainBrush->radius);
                }
                // 左ボタン押下中のみ実際に編集する（適用間隔で間引く）
                if (ImGui::IsMouseDown(0) &&
                    (m_lastTerrainBrushTime < 0.0 || now - m_lastTerrainBrushTime >= kTerrainBrushInterval)) {
                    if (m_terrainBrush->paintMode) {
                        terrain->streamer->applyColorBrush(hitPos, hitAxis, hitSign, m_terrainBrush->radius,
                            (uint8_t)(m_terrainBrush->paintColor[0] * 255.0f),
                            (uint8_t)(m_terrainBrush->paintColor[1] * 255.0f),
                            (uint8_t)(m_terrainBrush->paintColor[2] * 255.0f));
                    } else {
                        terrain->streamer->applyDirectionalBrush(hitPos, hitAxis, hitSign,
                            m_terrainBrush->radius, m_terrainBrush->mode);
                    }
                    m_lastTerrainBrushTime = now;
                }
            }
        }
    }

    // ストローク終了検知: ブラシがオフになっていてもマウスを離したら確実に確定させる。
    // isHoveringViewport 等に依存させず、ストローク中かどうかだけで判定する。
    if (ImGui::IsMouseReleased(0) && m_terrainBrushStrokeTarget) {
        if (m_terrainBrushStrokeTarget->streamer) m_terrainBrushStrokeTarget->streamer->endDiffCapture();
        if (!m_terrainBrushDiff.empty() && m_history) {
            m_history->record(std::make_unique<TerrainBrushStrokeCommand>(
                m_terrainBrushStrokeTarget, std::move(m_terrainBrushDiff)));
        }
        m_terrainBrushDiff.clear();
        m_terrainBrushStrokeTarget.reset();
    }

    return terrainBrushActive;
}

bool ViewportPanel::updateWeldMode(const ViewportLayout& layout) {
    const int w = layout.width;
    const int h = layout.height;
    bool weldModeConsumedClick = false;
    const ImVec2 mousePosition = ImGui::GetMousePos();
    const bool contentHovered = layout.contains(mousePosition);
    if (m_weldMode && m_weldMode->active && isHoveringViewport && contentHovered && user && workspace) {
        weldModeConsumedClick = ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !isGizmoInteractionActive();
        const ViewportGeometry::Ray ray = makeMouseRay(layout);
        const ViewportSceneQueries::PickerRayHit hoverHit =
            ViewportSceneQueries::findPickerTarget(
                *workspace, ray, ViewportSceneQueries::PickerTargetType::BaseCube);
        BaseCube* hoveredCube = hoverHit.hit ? static_cast<BaseCube*>(hoverHit.target) : nullptr;

        if (hoveredCube && m_sceneRenderer) {
            m_sceneRenderer->renderOutline(*this, {&hoveredCube, 1},
                                           Color4(0.15f, 1.0f, 0.25f, 1.0f), 3.0f);
        }


        if (hoveredCube && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !isGizmoInteractionActive()) {
            auto cube = std::static_pointer_cast<BaseCube>(hoveredCube->shared_from_this());
            auto cube0 = m_weldMode->cube0.lock();
            if (cube0 && cube0->findFirstAncestorWorkspace() != workspace) {
                cube0.reset();
                m_weldMode->cube0.reset();
            }
            if (!cube0) {
                m_weldMode->cube0 = cube;
            } else if (cube0 != cube && m_history) {
                auto weld = std::make_shared<Weld>();
                weld->setCube0(cube0);
                weld->setCube1(cube);
                weld->Name = SceneHierarchyPanel::uniqueName(cube0, "Weld");
                m_history->execute(std::make_unique<AddInstanceCommand>(cube0, weld));
                m_weldMode->cube0.reset();
            }
            m_isDraggingSelected = false;
            m_isFreeDragArmed = false;
            m_isBoxSelectArmed = false;
        }
    }

    return weldModeConsumedClick;
}

void ViewportPanel::handleViewportClick(
        const ViewportLayout& layout,
        bool terrainBrushActive,
        bool weldModeConsumedClick) {
    const ImVec2 mousePosition = ImGui::GetMousePos();
    const bool contentHovered = layout.contains(mousePosition);
    if (!terrainBrushActive && !weldModeConsumedClick && !isNoToolMode() &&
        isHoveringViewport && contentHovered && ImGui::IsMouseClicked(0) &&
        !isGizmoInteractionActive() && user && workspace) {
        const ViewportGeometry::Ray ray = makeMouseRay(layout);

        // ---- ピッカーモード: Pick ボタン押下中はクリックをキューブ/Attachment指定に横取り ----
        if (m_picker && m_picker->active) {
            // BaseCube/Attachment以外(FontFile等)はビューポートから選べない。
            // 型指定ピック(Cube0/Attachment0/PrimaryCube等)はクラスに応じて対象を決める。
            const std::string& pickClass = m_picker->pickClassName;
            if (!pickClass.empty() && pickClass != "BaseCube" && pickClass != "Attachment") return;
            const bool pickAtt = pickClass.empty() ? m_picker->pickAttachment : pickClass == "Attachment";
            const ViewportSceneQueries::PickerRayHit pickerHit =
                ViewportSceneQueries::findPickerTarget(
                    *workspace,
                    ray,
                    pickAtt
                        ? ViewportSceneQueries::PickerTargetType::Attachment
                        : ViewportSceneQueries::PickerTargetType::BaseCube);
            Instance* nearest = pickerHit.hit ? pickerHit.target : nullptr;
            if (nearest && nearest != m_picker->constraint)
                m_picker->onPick(nearest->shared_from_this());
            m_picker->active     = false;
            m_isDraggingSelected = false;
            m_isFreeDragArmed    = false;
            m_isBoxSelectArmed   = false;
        } else if (m_decalPlace && m_decalPlace->active && selectedInstance && *selectedInstance &&
                   (*selectedInstance)->IsA("MeshCube")) {
            // ---- Decal配置モード: MeshCube表面をクリックしたUV座標にDecalを自動配置 ----
            MeshCube* mc  = static_cast<MeshCube*>(*selectedInstance);
            CFrame    wcf = mc->getWorldCFrame();
            Quaternion invRot = wcf.Rotation.conjugate();

            Vector3 localOri = invRot.rotate(ray.origin - wcf.Position) / mc->Size;
            Vector3 localDir = invRot.rotate(ray.direction) / mc->Size;

            MeshHitResult hitResult = mc->raycastLocal(localOri, localDir);
            if (hitResult.hit && m_history) {
                auto mcSp = std::static_pointer_cast<Instance>(mc->shared_from_this());
                auto decal = std::make_shared<Decal>(std::string{}, Face::Front);
                decal->UVCenter = hitResult.uv;

                std::string name = "Decal";
                int n = 1;
                while (mc->children.count(name) > 0) name = "Decal" + std::to_string(n++);
                decal->Name = name;

                m_history->execute(std::make_unique<AddInstanceCommand>(mcSp, decal));
            }
            m_decalPlace->active  = false;
            m_isDraggingSelected  = false;
            m_isFreeDragArmed     = false;
            m_isBoxSelectArmed    = false;
        }
        else {
            m_isDraggingSelected = false;
            m_isFreeDragArmed = false;
            m_pendingSingleSelect = nullptr;

            // 選択・移動・リサイズ・回転のどのツールでも同じ規則でクリック単位を問い合わせる。
            // ただしギズモのハンドル上の通常クリックはギズモ操作に任せる。
            bool shiftHeld = ImGui::GetIO().KeyShift;
            bool ctrlHeld = ImGui::GetIO().KeyCtrl;
            bool clickFoundSomething = false;
            bool clickHitLockedObject = false;
            const bool clickOnGizmo = isPointerOverGizmo(layout);
            if ((selectOnly || ctrlHeld || (isGizmoMode() && !clickOnGizmo)) && selectedInstance) {
                const ViewportSceneQueries::SelectionRayHit selectionHit =
                    ViewportSceneQueries::findSelectionTarget(*workspace, ray);
                Instance* nearest = selectionHit.hit ? selectionHit.target : nullptr;

                bool hitSomething = selectionHit.hit;
                bool hitLockedObject = selectionHit.locked;
                bool hitSelectableObject = hitSomething && nearest && !hitLockedObject;
                clickHitLockedObject = hitLockedObject;

                if (hitLockedObject) {
                    // 最前面がLockedなら背後のCubeは選択しない。
                    // 通常クリックでは選択解除、Ctrl+クリックでは現在の選択を維持する。
                    if (!ctrlHeld) {
                        *selectedInstance = nullptr;
                        if (selectedInstances) {
                            selectedInstances->clear();
                        }
                    }
                } else if (ctrlHeld && selectedInstances) {
                    if (hitSelectableObject) {
                        auto it = std::find(
                            selectedInstances->begin(),
                            selectedInstances->end(),
                            nearest
                        );

                        bool isAlreadySelected =
                            (it != selectedInstances->end());

                        if (isAlreadySelected) {
                            selectedInstances->erase(it);

                            if (*selectedInstance == nearest) {
                                if (selectedInstances->empty()) {
                                    *selectedInstance = nullptr;
                                } else {
                                    *selectedInstance = selectedInstances->back();
                                }
                            }
                        } else {
                            selectedInstances->push_back(nearest);
                            *selectedInstance = nearest;
                        }
                    }
                } else {
                    if (hitSelectableObject) {
                        const bool alreadySelected = selectedInstances &&
                            std::find(selectedInstances->begin(), selectedInstances->end(), nearest)
                                != selectedInstances->end();
                        // 選択済み対象からのplain dragは複数選択を維持する。
                        // ドラッグせずに離したら、その1つだけの選択にする（updateFreeDrag）。
                        if (alreadySelected && hasMultiSelection()) m_pendingSingleSelect = nearest;
                        *selectedInstance = nearest;

                        if (selectedInstances && !alreadySelected) {
                            selectedInstances->clear();
                            selectedInstances->push_back(nearest);
                        }

                        // Moveモードも同じ5px閾値を経て表面ドラッグへ移る。
                        if (surfaceDrag && (isSelectMode() || isMoveMode()) && !shiftHeld &&
                                nearest->IsA("Spatial")) {
                            m_isFreeDragArmed = true;
                            m_freeDragStart = ImGui::GetMousePos();
                        }
                    } else {
                        *selectedInstance = nullptr;

                        if (selectedInstances) {
                            selectedInstances->clear();
                        }
                    }
                }

                clickFoundSomething = hitSomething;
            }

            // ボックス選択 arm: Selectモードのみ、何にもヒットしなかった場合、または
            // LockedなCubeにヒットした場合にドラッグで開始
            // 非Selectモードではギズモ操作と競合するため arm しない
            m_isBoxSelectArmed = isSelectMode() &&
                (!clickFoundSomething || clickHitLockedObject) && !shiftHeld;
            m_boxSelectStart   = ImGui::GetMousePos();
        } // end else (not picking)
    }
}

void ViewportPanel::updateBoxSelection(const ViewportLayout& layout) {
    const int w = layout.width;
    const int h = layout.height;
    // ドラッグ閾値(5px²)を超えたら選択モード開始（Selectモード専用）
    const ImVec2 mousePosition = ImGui::GetMousePos();
    const bool contentHovered = layout.contains(mousePosition);
    if (m_isBoxSelectArmed && isSelectMode() && ImGui::IsMouseDown(0) &&
        isHoveringViewport && contentHovered) {
        ImVec2 cur = ImGui::GetMousePos();
        float dx = cur.x - m_boxSelectStart.x, dy = cur.y - m_boxSelectStart.y;
        if (dx*dx + dy*dy > 25.0f) m_isBoxSelecting = true;
    }

    // ボックスオーバーレイ描画
    if (m_isBoxSelecting) {
        ImVec2 cur = ImGui::GetMousePos();
        ImVec2 a = { (std::min)(m_boxSelectStart.x, cur.x), (std::min)(m_boxSelectStart.y, cur.y) };
        ImVec2 b = { (std::max)(m_boxSelectStart.x, cur.x), (std::max)(m_boxSelectStart.y, cur.y) };
        auto* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(a, b, IM_COL32(100, 160, 255, 40));
        dl->AddRect      (a, b, IM_COL32(100, 160, 255, 200), 0.0f, 0, 1.5f);
    }

    // マウスを離したとき: ボックス内のオブジェクトを選択
    if (!ImGui::IsMouseDown(0) && (m_isBoxSelecting || m_isBoxSelectArmed)) {
        if (m_isBoxSelecting && user && workspace && selectedInstance && selectedInstances) {
            float aspect = (h > 0) ? (float)w / (float)h : 1.0f;
            Matrix4 proj = Matrix4::Perspective(45.0f, aspect, 0.1f, 10000.0f);
            Vector3 camTarget = camPos() + camForward();
            Matrix4 view = Matrix4::LookAt(camPos(), camTarget, camUp());
            Matrix4 vp   = proj * view;

            ImVec2 cur = ImGui::GetMousePos();
            float minX = (std::min)(m_boxSelectStart.x, cur.x);
            float maxX = (std::max)(m_boxSelectStart.x, cur.x);
            float minY = (std::min)(m_boxSelectStart.y, cur.y);
            float maxY = (std::max)(m_boxSelectStart.y, cur.y);

            selectedInstances->clear();
            *selectedInstance = nullptr;
            *selectedInstances = ViewportSceneQueries::collectBoxSelectableCubes(
                *workspace,
                vp,
                Vector2(layout.contentOrigin.x, layout.contentOrigin.y),
                Vector2(static_cast<float>(w), static_cast<float>(h)),
                Vector2(minX, minY),
                Vector2(maxX, maxY));

            if (selectedInstances->empty()) {
                *selectedInstance = nullptr;
            } else {
                *selectedInstance = selectedInstances->front();
            }
        }
        m_isBoxSelecting   = false;
        m_isBoxSelectArmed = false;
    }
}

void ViewportPanel::drawFocusBorder() {
    if (isViewportFocused) {
        ImGui::GetWindowDrawList()->AddRect(
            ImGui::GetWindowPos(),
            ImVec2(ImGui::GetWindowPos().x + ImGui::GetWindowSize().x,
                   ImGui::GetWindowPos().y + ImGui::GetWindowSize().y),
            IM_COL32(0, 200, 255, 100),
            0.0f, 0, 2.0f
        );
    }
}

void ViewportPanel::updateGizmo(const ViewportLayout& layout) {
    if (isGizmoInteractionActive()) {
        const bool toolChanged = !isGizmoMode() || gizmoOp != m_gizmoDragOperation;
        const bool targetLost = !selectedInstance || !*selectedInstance ||
            ViewportSceneQueries::isLockedBaseCube(*selectedInstance);
        if (toolChanged || targetLost || gizmoDragSelectionChanged()) {
            finishGizmoDrag();
        }
    }

    if (isGizmoMode() && selectedInstance && *selectedInstance && user &&
            !ViewportSceneQueries::isLockedBaseCube(*selectedInstance)) {
        Instance* inst = *selectedInstance;

        // ピボット自動解除: 対象・操作モードが変わったら Tab ピボットを無効化する
        if (m_pivotActive && (m_pivotOwner != inst || m_pivotOp != static_cast<int>(gizmoOp))) {
            m_pivotActive = false;
        }
        // ホールド式: Tab を離したらピボット解除。ドラッグ中は中心が途中で
        // 切り替わると累計の基準がずれるため、ドラッグ終了まで維持する
        if (m_pivotActive && !ImGui::IsKeyDown(ImGuiKey_Tab) && !isGizmoInteractionActive()) {
            m_pivotActive = false;
        }

        if (isResizeMode()) {
            if (m_moveGizmo.isDragging() || m_rotateGizmo.isDragging()) {
                finishGizmoDrag();
            }
            m_moveGizmo.clear();
            m_rotateGizmo.clear();
            updateResizeGizmo(layout);
            return;
        }

        if (m_resizeGizmo.isDragging()) {
            finishGizmoDrag();
        }
        m_resizeGizmo.clear();

        if (isMoveMode()) {
            if (m_rotateGizmo.isDragging()) {
                finishGizmoDrag();
            }
            m_rotateGizmo.clear();
            updateMoveGizmo(layout);
            return;
        }

        if (m_moveGizmo.isDragging()) {
            finishGizmoDrag();
        }
        m_moveGizmo.clear();
        updateRotateGizmo(layout);
        return;
    }

    if (isGizmoInteractionActive()) {
        finishGizmoDrag();
    }
    m_moveGizmo.clear();
    m_rotateGizmo.clear();
    m_resizeGizmo.clear();
}

void ViewportPanel::updateMoveGizmo(const ViewportLayout& layout) {
    if (!selectedInstance || !*selectedInstance) {
        RCBN_WARN("ViewportPanel::updateMoveGizmo: selection is missing");
        finishGizmoDrag();
        m_moveGizmo.clear();
        return;
    }
    Instance* inst = *selectedInstance;
    configureMoveGizmo(layout);

    const ImVec2 mousePosition = ImGui::GetMousePos();
    const Vector2 mouseScreen(mousePosition.x, mousePosition.y);
    if (!m_moveGizmo.isDragging() && canBeginGizmoDrag(layout) && m_moveGizmo.isConfigured() &&
            m_moveGizmo.isOver(mouseScreen)) {
        if (m_moveGizmo.beginDrag(
                mouseScreen, makeMouseRay(layout), snapTranslate, snapTranslateVal)) {
            Vector3 center;
            Quaternion rotation;
            if (!gizmoFrame(false, center, rotation)) {
                RCBN_WARN("ViewportPanel::updateMoveGizmo: gizmo frame is unavailable at drag start");
                m_moveGizmo.endDrag();
            } else {
                beginGizmoDrag(inst);
                m_gizmoDragOperation = GizmoOperation::Move;
                m_gizmoDragCenter = center;
            }
        }
    }

    if (m_moveGizmo.isDragging() && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        const MoveGizmo::DragResult drag = m_moveGizmo.updateDrag(makeMouseRay(layout));
        if (drag.valid) {
            applyMoveDrag(drag.delta);
        }
    }

    if (m_moveGizmo.isDragging() && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        finishGizmoDrag();
        configureMoveGizmo(layout);
    }

    if (m_moveGizmo.isConfigured()) {
        ImDrawList* drawList = ImGui::GetWindowDrawList();
        if (!drawList) {
            RCBN_WARN("ViewportPanel::updateMoveGizmo: window draw list is null");
            return;
        }
        m_moveGizmo.draw(*drawList, mouseScreen, m_gizmoLabel);
    }
}

void ViewportPanel::updateRotateGizmo(const ViewportLayout& layout) {
    if (!selectedInstance || !*selectedInstance) {
        RCBN_WARN("ViewportPanel::updateRotateGizmo: selection is missing");
        finishGizmoDrag();
        m_rotateGizmo.clear();
        return;
    }
    Instance* inst = *selectedInstance;
    configureRotateGizmo(layout);

    const ImVec2 mousePosition = ImGui::GetMousePos();
    const Vector2 mouseScreen(mousePosition.x, mousePosition.y);
    if (!m_rotateGizmo.isDragging() && canBeginGizmoDrag(layout) && m_rotateGizmo.isConfigured() &&
            m_rotateGizmo.isOver(mouseScreen)) {
        if (m_rotateGizmo.beginDrag(
                mouseScreen, makeMouseRay(layout), snapRotate, snapRotateVal)) {
            Vector3 center;
            Quaternion rotation;
            if (!gizmoFrame(true, center, rotation)) {
                RCBN_WARN("ViewportPanel::updateRotateGizmo: gizmo frame is unavailable at drag start");
                m_rotateGizmo.endDrag();
            } else {
                beginGizmoDrag(inst);
                m_gizmoDragOperation = GizmoOperation::Rotate;
                m_gizmoDragCenter = center;
            }
        }
    }

    if (m_rotateGizmo.isDragging() && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        const RotateGizmo::DragResult drag = m_rotateGizmo.updateDrag(makeMouseRay(layout));
        if (drag.valid) {
            applyRotateDrag(drag.rotation, drag.angleDegrees);
        }
    }

    if (m_rotateGizmo.isDragging() && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        finishGizmoDrag();
        configureRotateGizmo(layout);
    }

    if (m_rotateGizmo.isConfigured()) {
        ImDrawList* drawList = ImGui::GetWindowDrawList();
        if (!drawList) {
            RCBN_WARN("ViewportPanel::updateRotateGizmo: window draw list is null");
            return;
        }
        m_rotateGizmo.draw(*drawList, mouseScreen, m_gizmoLabel);
    }
}

void ViewportPanel::updateResizeGizmo(const ViewportLayout& layout) {
    if (!selectedInstance || !*selectedInstance || !(*selectedInstance)->IsA("Spatial")) {
        if (m_resizeGizmo.isDragging()) {
            finishGizmoDrag();
        }
        m_resizeGizmo.clear();
        return;
    }

    Instance* inst = *selectedInstance;
    Spatial* spatial = static_cast<Spatial*>(inst);
    // Model の Resize はギズモを描画しない（子孫のBaseCubeを直接スケールする概念がないため）
    if (inst->IsA("Model")) {
        if (m_resizeGizmo.isDragging()) {
            finishGizmoDrag();
        }
        m_resizeGizmo.clear();
        return;
    }

    configureResizeGizmo(layout);

    const ImVec2 mousePosition = ImGui::GetMousePos();
    const Vector2 mouseScreen(mousePosition.x, mousePosition.y);
    if (!m_resizeGizmo.isDragging() && canBeginGizmoDrag(layout) && m_resizeGizmo.isConfigured()) {
        const ViewportGeometry::Ray startRay = makeMouseRay(layout);
        if (m_resizeGizmo.beginDrag(mouseScreen, startRay)) {
            captureGizmoUndoEntries(inst);
            if (m_gizmoEntries.empty()) {
                RCBN_WARN("ViewportPanel::updateResizeGizmo: no undo entries captured for resize drag");
            }
            m_gizmoDragOwner = inst;
            m_gizmoDragSelection = selectedInstances ? *selectedInstances : std::vector<Instance*>{};
            m_gizmoDragOperation = GizmoOperation::Resize;
            m_scaleBeforeSize = spatial->Size;
            m_scaleBeforeWorldPos = spatial->getWorldPosition();
            if (hasMultiSelection()) {
                const ViewportGeometry::WorldAabb& startAabb = m_resizeGizmo.startAabb();
                if (startAabb.valid) {
                    m_multiScalePivot = (startAabb.minimum + startAabb.maximum) * 0.5f;
                    m_multiScalePivotActive = true;
                } else {
                    RCBN_WARN("ViewportPanel::updateResizeGizmo: start AABB is invalid");
                    m_multiScalePivot = spatial->getWorldPosition();
                    m_multiScalePivotActive = true;
                }
            }
        }
    }

    bool resizedThisFrame = false;
    if (m_resizeGizmo.isDragging() && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        const ResizeGizmo::DragResult drag = m_resizeGizmo.updateDrag(makeMouseRay(layout));
        if (drag.valid) {
            applyResizeDrag(inst, *spatial, drag);
            resizedThisFrame = true;
        }
    }

    if (m_resizeGizmo.isDragging() && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        finishGizmoDrag();
        configureResizeGizmo(layout);
    } else if (resizedThisFrame) {
        // 衝突フィットで位置が変わったあとも、ハンドルを実キューブへ置き直す
        configureResizeGizmo(layout);
    }

    if (resizedThisFrame) {
        refreshViewportScene();
    }

    if (m_resizeGizmo.isConfigured()) {
        ImDrawList* drawList = ImGui::GetWindowDrawList();
        if (!drawList) {
            RCBN_WARN("ViewportPanel::updateResizeGizmo: window draw list is null");
            return;
        }
        m_resizeGizmo.draw(*drawList, mouseScreen, resizeDragLabel());
    }
}

void ViewportPanel::applyResizeDrag(
        Instance* inst,
        Spatial& spatial,
        const ResizeGizmo::DragResult& drag) {
    if (!inst) {
        RCBN_WARN("ViewportPanel::applyResizeDrag: instance is null");
        return;
    }
    if (!drag.active || !drag.valid) {
        RCBN_WARN("ViewportPanel::applyResizeDrag: drag result is inactive or invalid");
        return;
    }

    const bool multiScale = hasMultiSelection();
    if (multiScale) {
        Vector3 factors(1.0f, 1.0f, 1.0f);
        Vector3 grabSigns;
        if (drag.axis == 0) {
            grabSigns.x = drag.sign;
        } else if (drag.axis == 1) {
            grabSigns.y = drag.sign;
        } else if (drag.axis == 2) {
            grabSigns.z = drag.sign;
        } else {
            RCBN_WARN("ViewportPanel::applyResizeDrag: drag axis is invalid");
            return;
        }

        if (multiResizeMode == MultiResizeMode::GroupScale) {
            const float startLength = m_resizeGizmo.startAabbAxisLength();
            if (!std::isfinite(startLength) || startLength <= 0.0f) {
                RCBN_WARN("ViewportPanel::applyResizeDrag: start AABB axis length is invalid");
                return;
            }
            const float factor = (startLength + drag.sizeDelta) / startLength;
            if (!std::isfinite(factor)) {
                RCBN_WARN("ViewportPanel::applyResizeDrag: group scale factor is non-finite");
                return;
            }
            if (drag.axis == 0) {
                factors.x = factor;
            } else if (drag.axis == 1) {
                factors.y = factor;
            } else {
                factors.z = factor;
            }
        }

        Vector3 effectiveFactors = factors;
        if (multiResizeMode == MultiResizeMode::GroupScale) {
            std::vector<Vector3> initialSizes;
            initialSizes.reserve(m_gizmoEntries.size());
            for (const auto& entry : m_gizmoEntries) {
                if (entry.target && !entry.target->Parent.expired() &&
                    entry.target->IsA("BaseCube")) {
                    initialSizes.push_back(entry.before.size);
                }
            }
            effectiveFactors = ViewportGeometry::effectiveGroupScaleFactors(
                initialSizes, factors, snapScale, snapScaleVal);
        }

        for (auto& e : m_gizmoEntries) {
            if (!e.target || e.target->Parent.expired() || !e.target->IsA("BaseCube")) {
                continue;
            }
            if (ViewportSceneQueries::isLockedBaseCube(e.target.get())) {
                continue;
            }
            BaseCube* bc = static_cast<BaseCube*>(e.target.get());
            const Vector3 oldSize = e.before.size;
            Vector3 targetSize = oldSize;
            if (multiResizeMode == MultiResizeMode::GroupScale) {
                targetSize = ViewportGeometry::groupScaleSize(
                    oldSize, effectiveFactors, false, 0.0f);
            } else {
                targetSize = ViewportGeometry::additiveAxisResize(
                    oldSize, drag.axis, drag.sizeDelta, snapScale, snapScaleVal);
            }
            CFrame oldWorld(e.before.position, e.before.rotation);
            if (auto* parent = e.target->getCoordinateParent()) {
                oldWorld = parent->getWorldCFrame() * oldWorld;
            }
            Vector3 targetWorld = oldWorld.Position;
            if (multiResizeMode == MultiResizeMode::GroupScale) {
                targetWorld = ViewportGeometry::groupScalePosition(
                    oldWorld.Position, m_multiScalePivot, effectiveFactors);
            } else {
                targetWorld = ViewportGeometry::fixedFaceResizeOrigin(
                    oldWorld.Position, oldWorld.Rotation, oldSize, targetSize,
                    grabSigns, Vector3(0.0f, 0.0f, 0.0f));
            }
            ViewportGeometry::applyEditorWorldCFrame(
                *bc, CFrame(targetWorld, oldWorld.Rotation));
            bc->setSize(targetSize);
            applyCollisionFit(*bc);
        }
        return;
    }

    const Vector3 newSize = ViewportGeometry::additiveAxisResize(
        m_scaleBeforeSize, drag.localAxis, drag.sizeDelta, snapScale, snapScaleVal);
    const Quaternion worldRotation = spatial.getWorldCFrame().Rotation;
    const Vector3 localCenterFactor = inst->IsA("SurfaceMark")
        ? Vector3(0.0f, 0.0f, -0.5f)
        : Vector3(0.0f, 0.0f, 0.0f);
    const Vector3 newWorldPos = ViewportGeometry::fixedFaceResizeOrigin(
        m_scaleBeforeWorldPos, worldRotation, m_scaleBeforeSize, newSize,
        drag.grabSigns, localCenterFactor);
    if (inst->IsA("BaseCube")) {
        BaseCube* bc = static_cast<BaseCube*>(inst);
        ViewportGeometry::applyEditorWorldCFrame(
            *bc, CFrame(newWorldPos, spatial.getWorldCFrame().Rotation));
        bc->setSize(newSize);
    } else {
        ViewportGeometry::applyEditorWorldCFrame(
            spatial, CFrame(newWorldPos, spatial.getWorldCFrame().Rotation));
        spatial.Size = newSize;
        Spatial::notifyBoundsChanged(); // Sizeの直接書き込み(空間インデックスの無効化)
    }
    applyCollisionFit(*inst);
}

void ViewportPanel::applyCollisionFit(Instance& inst) {
    if (!collisionFit) {
        return;
    }
    if (!workspace) {
        RCBN_WARN("ViewportPanel::applyCollisionFit: workspace is null");
        return;
    }
    if (!inst.IsA("Spatial")) {
        RCBN_WARN("ViewportPanel::applyCollisionFit: target is not Spatial");
        return;
    }

    Spatial& spatial = static_cast<Spatial&>(inst);
    const ViewportSceneQueries::MovementBounds bounds =
        ViewportSceneQueries::computeMovementBounds(inst);
    if (!bounds.valid) {
        RCBN_WARN("ViewportPanel::applyCollisionFit: movement bounds are invalid");
        return;
    }

    const Vector3 fittedCenter = ViewportSceneQueries::fitCollision(
        *workspace, bounds.center, bounds, inst);
    const Vector3 delta = fittedCenter - bounds.center;
    if (delta.length() <= 1e-5f) {
        return;
    }
    ViewportGeometry::applyEditorWorldCFrame(
        spatial,
        CFrame(spatial.getWorldPosition() + delta, spatial.getWorldCFrame().Rotation));
}

void ViewportPanel::drawHoverHighlight(const ViewportLayout& layout) {
    const int w = layout.width;
    const int h = layout.height;
    const ImVec2 mousePosition = ImGui::GetMousePos();
    const bool contentHovered = layout.contains(mousePosition);
    bool overGizmo = false;
    if (isGizmoMode()) {
        overGizmo = isPointerOverGizmo(layout);
    }
    if ((!isSelectMode() && !isGizmoMode()) || !isHoveringViewport || !contentHovered || isGizmoInteractionActive()
            || overGizmo || !user || !workspace
            || !m_sceneRenderer
            || (m_weldMode && m_weldMode->active)
            || (m_terrainBrush && m_terrainBrush->active)
            || (m_picker && m_picker->active)
            || (m_decalPlace && m_decalPlace->active)) {
        return;
    }

    const ViewportGeometry::Ray hoverRay = makeMouseRay(layout);
    HoverPickCache& cache = m_hoverPickCache;
    // Playなど、ツリーが変わらなくてもCubeが動く場面ではキャッシュしない。
    // (編集中の移動はギズモ/プロパティ経由で、マウスが動けば再計算される)
    const bool cacheUsable = cache.valid && cache.workspace == workspace &&
        cache.treeRevision == workspace->getTreeRevision() &&
        cache.ray.origin == hoverRay.origin &&
        cache.ray.direction == hoverRay.direction &&
        !SystemState::get().isPlaying;
    if (!cacheUsable) {
        FrameProfiler::Scope hoverPick("ui.viewportHoverPick");
        const ViewportSceneQueries::SelectionRayHit found =
            ViewportSceneQueries::findSelectionTarget(*workspace, hoverRay);
        cache.valid = true;
        cache.workspace = workspace;
        cache.treeRevision = workspace->getTreeRevision();
        cache.ray = hoverRay;
        cache.hit = found.hit;
        cache.locked = found.locked;
        cache.target = found.target;
    }
    if (!cache.hit || cache.locked || !cache.target) {
        return;
    }
    Instance* const hoverTarget = cache.target;
    if (selectedInstances && std::find(
            selectedInstances->begin(), selectedInstances->end(), hoverTarget)
            != selectedInstances->end()) {
        return;
    }

    const std::vector<BaseCube*> hoverTargets =
        ViewportSceneQueries::collectHighlightBaseCubes(*hoverTarget);
    FrameProfiler::Scope hoverOutline("ui.viewportHoverOutline");
    m_sceneRenderer->renderOutline(*this, hoverTargets,
                                   Color4(1.0f, 1.0f, 1.0f, 0.45f), 1.5f);
}

void ViewportPanel::updateFreeDrag(const ViewportLayout& layout) {
    bool wasDragging = m_wasDraggingSelected;

    // ボタンを離したらリセット
    if (!ImGui::IsMouseDown(0)) {
        // 複数選択中の対象をドラッグせずにクリックしただけなら、その1つだけの選択にする
        if (m_pendingSingleSelect && !wasDragging && !m_isDraggingSelected) collapseToPendingSingleSelect();
        m_pendingSingleSelect = nullptr;
        m_isDraggingSelected = false;
        m_isFreeDragArmed = false;
    } else if (m_isFreeDragArmed && !m_isDraggingSelected) {
        const ImVec2 mouse = ImGui::GetMousePos();
        const float dx = mouse.x - m_freeDragStart.x;
        const float dy = mouse.y - m_freeDragStart.y;
        if (dx * dx + dy * dy > 25.0f) {
            m_isDraggingSelected = true;
            m_isFreeDragArmed = false;
        }
    }

    // ドラッグ終了時に MultiGizmoCommand を記録
    if (wasDragging && !m_isDraggingSelected && m_history && !m_freeDragEntries.empty()) {
        bool anyChanged = false;
        for (auto& e : m_freeDragEntries) {
            if (e.target && !e.target->Parent.expired()) {
                e.after = { e.target->getPosition(), e.target->Size, e.target->getRotation() };
                if (e.after.position.x != e.before.position.x ||
                    e.after.position.y != e.before.position.y ||
                    e.after.position.z != e.before.position.z)
                    anyChanged = true;
            }
        }
        if (anyChanged)
            m_history->record(std::make_unique<MultiGizmoCommand>(std::move(m_freeDragEntries)));
        m_freeDragEntries.clear();
    }

    // ドラッグ開始時に全選択対象の before をキャプチャ
    if (!wasDragging && m_isDraggingSelected && selectedInstance && *selectedInstance) {
        m_freeDragEntries.clear();
        std::vector<Instance*> targets = hasMultiSelection()
            ? *selectedInstances : std::vector<Instance*>{ *selectedInstance };
        for (Instance* tgt : targets) {
            if (tgt && !tgt->Parent.expired() && tgt->IsA("Spatial") &&
                    !ViewportSceneQueries::isLockedBaseCube(tgt)) {
                Spatial* sp = static_cast<Spatial*>(tgt);
                m_freeDragEntries.push_back({
                    std::static_pointer_cast<Spatial>(tgt->shared_from_this()),
                    { sp->getPosition(), sp->Size, sp->getRotation() }, {}
                });
            }
        }
    }

    // 次フレームの比較用に今フレームの最終状態を保存する
    m_wasDraggingSelected = m_isDraggingSelected;

    moveFreeDragSelection(layout);
}

void ViewportPanel::collapseToPendingSingleSelect() {
    Instance* target = m_pendingSingleSelect;
    m_pendingSingleSelect = nullptr;
    if (!target || !selectedInstance) return;
    // 押してから離すまでに選択が変わっていたら（Explorer操作・削除など）何もしない
    if (!selectedInstances ||
        std::find(selectedInstances->begin(), selectedInstances->end(), target) == selectedInstances->end())
        return;
    *selectedInstance = target;
    selectedInstances->clear();
    selectedInstances->push_back(target);
}

void ViewportPanel::moveFreeDragSelection(const ViewportLayout& layout) {
    if ((!isMoveMode() && !isSelectMode()) || !m_isDraggingSelected || isGizmoInteractionActive()
            || !selectedInstance || !*selectedInstance || !user || !workspace
            || ViewportSceneQueries::isLockedBaseCube(*selectedInstance)) {
        return;
    }
    Instance* inst = *selectedInstance;
    if (!inst->IsA("Spatial")) {
        return;
    }
    Spatial* s = static_cast<Spatial*>(inst);
    const ViewportSceneQueries::MovementBounds movingBounds =
        ViewportSceneQueries::computeMovementBounds(*inst);
    if (!movingBounds.valid) {
        return;
    }
    const ViewportGeometry::Ray ray = makeMouseRay(layout);
    const ViewportSceneQueries::BaseCubeRayHit surfaceHit =
        ViewportSceneQueries::findNearestBaseCube(*workspace, ray, inst);
    if (!surfaceHit.hit || !surfaceHit.cube) {
        return;
    }
    Spatial* surface = surfaceHit.cube;
    const int hitAxis = surfaceHit.obb.axis;
    const float hitSign = surfaceHit.obb.sign;
    const Vector3 ori = ray.origin;
    const Vector3 dir = ray.direction;

                // 衝突面の法線軸 (hitAxis) に沿ってオブジェクトを隣接配置し、
                // 残り2軸はレイと軸平面の交点で決定する
                // → サーフェスが回転している場合があるため、サーフェスのローカル空間で計算する
                CFrame surfCF = surface->getWorldCFrame();
                Quaternion invSurf = surfCF.Rotation.conjugate();
                Quaternion movRot  = movingBounds.rotation;

                // レイをサーフェスローカルへ
                Vector3 lo = invSurf.rotate(ori - surfCF.Position);
                Vector3 ld = invSurf.rotate(dir);

                float surfHalf[3] = { surface->Size.x * 0.5f, surface->Size.y * 0.5f, surface->Size.z * 0.5f };

                // 面法線(ワールド): surfCF.Rotation.rotate(e_hitAxis) * hitSign
                Vector3 eHitAxis = (hitAxis == 0) ? Vector3(1.0f, 0.0f, 0.0f)
                                 : (hitAxis == 1) ? Vector3(0.0f, 1.0f, 0.0f)
                                                  : Vector3(0.0f, 0.0f, 1.0f);
                Vector3 faceNormalWorld = surfCF.Rotation.rotate(eHitAxis) * hitSign;

                // 移動物の面法線方向サポート半径(符号なし半径)
                float movSupportN = ViewportGeometry::obbSupportRadius(
                    movRot, movingBounds.size, faceNormalWorld);

                // 固定ローカル座標
                float fixedCoord = hitSign * surfHalf[hitAxis] + hitSign * movSupportN;

                float loArr[3] = { lo.x, lo.y, lo.z };
                float ldArr[3] = { ld.x, ld.y, ld.z };

                // ローカルレイと平面 local[hitAxis] = fixedCoord の交点
                if (std::abs(ldArr[hitAxis]) < 1e-6f) return; // レイが面に平行
                float t = (fixedCoord - loArr[hitAxis]) / ldArr[hitAxis];
                if (t < 0.0f) return; // 平面がカメラ後方

                float localPosArr[3];
                localPosArr[hitAxis] = fixedCoord;
                for (int i = 0; i < 3; ++i) {
                    if (i == hitAxis) continue;
                    Vector3 eI = (i == 0) ? Vector3(1.0f, 0.0f, 0.0f)
                               : (i == 1) ? Vector3(0.0f, 1.0f, 0.0f)
                                          : Vector3(0.0f, 0.0f, 1.0f);
                    float movSupportI = ViewportGeometry::obbSupportRadius(
                        movRot, movingBounds.size, surfCF.Rotation.rotate(eI));
                    float loLim = -surfHalf[i] + movSupportI;
                    float hiLim =  surfHalf[i] - movSupportI;
                    if (loLim > hiLim) { loLim = hiLim = 0.0f; } // サーフェスより移動物が大きい場合は面中央に固定
                    localPosArr[i] = std::clamp(loArr[i] + ldArr[i] * t, loLim, hiLim);
                }
                Vector3 surfLocalPos(localPosArr[0], localPosArr[1], localPosArr[2]);

                // ワールドへ戻す
                Vector3 newCenter = surfCF.Position + surfCF.Rotation.rotate(surfLocalPos);

                if (collisionFit) {
                    newCenter = ViewportSceneQueries::fitCollision(
                        *workspace, newCenter, movingBounds, *inst);
                }
                Vector3 prevPrimaryWorld = s->getWorldPosition();
                Vector3 newRootWorld = prevPrimaryWorld + (newCenter - movingBounds.center);
                ViewportGeometry::applyEditorWorldCFrame(
                    *s, CFrame(newRootWorld, s->getWorldCFrame().Rotation));

                // 複数選択: primary の delta を残りのオブジェクトに適用
                if (hasMultiSelection()) {
                    Vector3 deltaWorld = s->getWorldPosition() - prevPrimaryWorld;
                    for (Instance* other : *selectedInstances) {
                        if (!other || other->Parent.expired() || other == inst ||
                                !other->IsA("Spatial") ||
                                ViewportSceneQueries::isLockedBaseCube(other)) continue;
                        Spatial* otherSpatial = static_cast<Spatial*>(other);
                        Vector3 nw = otherSpatial->getWorldPosition() + deltaWorld;
                        ViewportGeometry::applyEditorWorldCFrame(
                            *otherSpatial, CFrame(nw, otherSpatial->getWorldCFrame().Rotation));
                    }
                }
}

void ViewportPanel::handlePivotShortcut(const ViewportLayout& layout) {
    if (isViewportFocused && ImGui::IsKeyPressed(ImGuiKey_Tab, false) && !ImGui::GetIO().WantTextInput
            && layout.contains(ImGui::GetMousePos()) && isHoveringViewport
            && !isGizmoInteractionActive() && selectedInstance && *selectedInstance
            && (*selectedInstance)->IsA("Spatial") && user && workspace &&
            !ViewportSceneQueries::isLockedBaseCube(*selectedInstance)) {
        Instance* inst = *selectedInstance;
        Spatial*  s    = static_cast<Spatial*>(inst);

        const ViewportGeometry::Ray ray = makeMouseRay(layout);
        const ViewportSceneQueries::BaseCubeRayHit pivotHit =
            ViewportSceneQueries::findNearestBaseCube(*workspace, ray);
        if (pivotHit.hit) {
            m_pivotWorld = ray.origin + ray.direction * pivotHit.obb.distance;
        } else {
            float dist = (s->getWorldPosition() - ray.origin).length();
            m_pivotWorld = ray.origin + ray.direction * dist;
        }
        m_pivotActive = true;
        m_pivotOwner  = inst;
        m_pivotOp     = static_cast<int>(gizmoOp);
    }
}

void ViewportPanel::handleFocusShortcut() {
    if (isViewportFocused && selectedInstance && *selectedInstance
            && ImGui::IsKeyPressed(ImGuiKey_F) && !ImGui::GetIO().KeyCtrl) {
        Instance* inst = *selectedInstance;
        if (inst->IsA("Spatial")) {
            Spatial* s = static_cast<Spatial*>(inst);
            Vector3 objPos = s->getWorldPosition();
            float maxSize = (std::max)(s->Size.x, (std::max)(s->Size.y, s->Size.z));
            float dist = (std::max)(maxSize * 3.0f, 5.0f);
            if (m_useOwnCamera) {
                m_camPos = objPos - camForward() * dist;
            } else {
                if (!user) {
                    RCBN_WARN("ViewportPanel: F focus requires User");
                    return;
                }
                auto camera = user->getActiveCamera();
                if (!camera) {
                    const char* modeName = "unknown";
                    switch (user->getControlMode()) {
                    case User::ControlMode::Free:
                        modeName = "Free";
                        break;
                    case User::ControlMode::Character:
                        modeName = "Character";
                        break;
                    case User::ControlMode::Program:
                        modeName = "Program";
                        break;
                    }
                    RCBN_WARN("ViewportPanel: F focus missing active Camera (control mode "
                              << modeName << ")");
                    return;
                }
                const CFrame cameraFrame = camera->getCFrame();
                const Vector3 newPos = objPos - cameraFrame.Rotation.getForward() * dist;
                user->setCameraCFrame(CFrame(newPos, cameraFrame.Rotation));
            }
        }
    }
}
