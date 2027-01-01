#pragma once

#include <Editor/GizmoTypes.hpp>
#include <Editor/ViewportGeometry.hpp>
#include <Math/Quaternion.hpp>
#include <Math/Vector2.hpp>
#include <Math/Vector3.hpp>

#include <string>

struct ImDrawList;

// 移動ギズモ。各軸の両方向の矢印と、2 軸を同時に動かす平面ハンドルを持つ。
// ハンドルの配置、当たり判定、ドラッグ状態、描画だけを担当し、
// Instance への適用と Undo は ViewportPanel が行う。
class MoveGizmo {
public:
    static constexpr float AXIS_HIT_RADIUS_PIXELS = 12.0f;
    // 視線との角度がこれより浅い軸と、ほぼ真横から見た平面は表示しない。
    static constexpr float AXIS_VIEW_LIMIT = 0.985f;
    static constexpr float PLANE_VIEW_LIMIT = 0.12f;

    enum class HandleKind {
        None,
        Axis,
        Plane
    };

    struct HitResult {
        bool hit = false;
        HandleKind kind = HandleKind::None;
        int axis = 0;        // Axis: 動かす軸。Plane: 平面の法線軸。
        int secondAxis = 0;  // Plane: 平面を張るもう一方の軸。
    };

    struct DragResult {
        bool active = false;
        bool valid = false;
        HandleKind kind = HandleKind::None;
        int axis = 0;
        int secondAxis = 0;
        Vector3 delta;  // 開始時からの累計。スナップ適用後。
    };

    // rotation は軸の向き。WORLD では単位回転を渡す。
    bool configure(
        const Vector3& origin,
        const Quaternion& rotation,
        float gizmoSize,
        const GizmoView& view);
    void clear();

    bool isConfigured() const;
    const Vector3& origin() const;
    Vector3 axisDirection(int axis) const;

    HitResult hitTest(const Vector2& screenPosition) const;
    bool isOver(const Vector2& screenPosition) const;
    bool isDragging() const;

    bool beginDrag(
        const Vector2& screenPosition,
        const ViewportGeometry::Ray& startRay,
        bool snapEnabled,
        float snapStep);
    // レイが平面に当たらないフレームは直前の有効な結果を返す。
    DragResult updateDrag(const ViewportGeometry::Ray& currentRay);
    DragResult dragResult() const;
    void endDrag();

    // label はドラッグ中だけ表示する。
    void draw(ImDrawList& drawList, const Vector2& mousePosition, const std::string& label) const;

private:
    bool projectHandles();
    Vector3 planeCorner(int plane, int corner, float worldLength) const;
    void resetDrag();

    bool m_configured = false;
    Vector3 m_origin;
    Quaternion m_rotation;
    float m_worldLength = 0.0f;
    GizmoView m_view;

    bool m_axisVisible[3] = {false, false, false};
    float m_axisScreenSign[3] = {1.0f, 1.0f, 1.0f};
    bool m_planeVisible[3] = {false, false, false};
    float m_planeSigns[3][2] = {{1.0f, 1.0f}, {1.0f, 1.0f}, {1.0f, 1.0f}};
    Vector2 m_planeCorners[3][4];

    bool m_dragging = false;
    HitResult m_dragHandle;
    Vector3 m_dragOrigin;
    Quaternion m_dragRotation;
    Vector3 m_dragPlaneNormal;
    ViewportGeometry::Ray m_dragStartRay;
    bool m_snapEnabled = false;
    float m_snapStep = 0.0f;
    DragResult m_dragResult;
};
