#pragma once

#include <Editor/GizmoTypes.hpp>
#include <Editor/ViewportGeometry.hpp>
#include <Math/Matrix4.hpp>
#include <Math/Quaternion.hpp>
#include <Math/Vector2.hpp>
#include <Math/Vector3.hpp>
#include <string>

struct ImDrawList;

// Face-handle resize gizmo.  Handles sit on the six face centers and use a
// screen-pixel radius so they stay easy to grab at any distance.  There is no
// center uniform-scale handle.
class ResizeGizmo {
public:
    static constexpr float DEFAULT_HANDLE_RADIUS_PIXELS = 9.0f;
    static constexpr int HANDLE_COUNT = 6;

    struct Handle {
        int axis = 0;
        float sign = 1.0f;
        Vector3 worldPosition;
        Vector2 screenPosition;
        bool visible = false;
    };

    struct HitResult {
        bool hit = false;
        int handleIndex = -1;
        int axis = 0;
        float sign = 1.0f;
    };

    struct DragResult {
        bool active = false;
        bool valid = false;
        GizmoSpace space = GizmoSpace::Local;
        int axis = 0;
        float sign = 1.0f;
        float axisDelta = 0.0f;
        float sizeDelta = 0.0f;
        int localAxis = 0;
        float localSign = 1.0f;
        Vector3 grabSigns;  // grabbed local face signs for fixedFaceResizeOrigin
    };

    void setHandleRadiusPixels(float radiusPixels);
    float handleRadiusPixels() const;

    // LOCAL handles on a volume.  SurfaceMark uses localCenterFactor (0,0,-0.5).
    bool configureLocal(
        const Vector3& origin,
        const Quaternion& worldRotation,
        const Vector3& size,
        const Vector3& localCenterFactor,
        const Matrix4& viewProjection,
        const Vector2& viewportOrigin,
        const Vector2& viewportSize);

    // WORLD handles on a world AABB.  worldRotation maps the grabbed world axis
    // onto the most parallel local axis when a drag starts.
    bool configureWorld(
        const ViewportGeometry::WorldAabb& aabb,
        const Quaternion& worldRotation,
        const Matrix4& viewProjection,
        const Vector2& viewportOrigin,
        const Vector2& viewportSize);

    void clear();
    // ドラッグ状態は残したまま、古いハンドル描画だけを消す。
    void hideHandles();

    bool isConfigured() const;
    GizmoSpace space() const;
    const Handle& handle(int index) const;

    HitResult hitTest(const Vector2& screenPosition) const;
    bool isOver(const Vector2& screenPosition) const;
    bool isDragging() const;

    // label: ドラッグ中のみ表示する書式化済み数値文字列（空文字列可）
    void draw(ImDrawList& drawList, const Vector2& mousePosition,
              const std::string& label = {}) const;

    bool beginDrag(const Vector2& screenPosition, const ViewportGeometry::Ray& startRay);
    DragResult updateDrag(const ViewportGeometry::Ray& currentRay);
    DragResult dragResult() const;
    void endDrag();

    const ViewportGeometry::WorldAabb& startAabb() const;
    float startAabbAxisLength() const;

private:
    bool projectHandles(
        const Matrix4& viewProjection,
        const Vector2& viewportOrigin,
        const Vector2& viewportSize);
    bool storeViewport(
        const Matrix4& viewProjection,
        const Vector2& viewportOrigin,
        const Vector2& viewportSize);
    Vector3 axisDirectionForHandle(int axis) const;
    Vector3 grabSignsForDrag() const;
    void resetDrag();

    GizmoSpace m_space = GizmoSpace::Local;
    bool m_configured = false;
    float m_handleRadiusPixels = DEFAULT_HANDLE_RADIUS_PIXELS;
    Handle m_handles[HANDLE_COUNT];
    Quaternion m_worldRotation;
    ViewportGeometry::WorldAabb m_aabb;
    Matrix4 m_viewProjection;
    Vector2 m_viewportOrigin;
    Vector2 m_viewportSize;

    bool m_dragging = false;
    int m_dragHandleIndex = -1;
    int m_dragAxis = 0;
    float m_dragSign = 1.0f;
    int m_dragLocalAxis = 0;
    float m_dragLocalSign = 1.0f;
    Vector3 m_dragAxisOrigin;
    Vector3 m_dragAxisDirection;
    ViewportGeometry::Ray m_dragStartRay;
    ViewportGeometry::WorldAabb m_dragStartAabb;
    float m_dragStartAabbAxisLength = 0.0f;
    DragResult m_dragResult;
};
