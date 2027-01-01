#pragma once

#include <Editor/GizmoTypes.hpp>
#include <Editor/ViewportGeometry.hpp>
#include <Math/Quaternion.hpp>
#include <Math/Vector2.hpp>
#include <Math/Vector3.hpp>

#include <string>

struct ImDrawList;

// 回転ギズモ。X/Y/Z のリングと、その外側の画面回転リングを持つ。
// ハンドルの配置、当たり判定、ドラッグ状態、描画だけを担当し、
// Instance への適用と Undo は ViewportPanel が行う。
class RotateGizmo {
public:
    static constexpr int RING_COUNT = 4;
    static constexpr int SCREEN_RING = 3;
    static constexpr float HIT_RADIUS_PIXELS = 8.0f;
    static constexpr float RING_RADIUS_FACTOR = 1.2f;
    static constexpr float SCREEN_RING_FACTOR = 1.15f;
    // リングの軸が視線とほぼ直交する（真横から見える）ときは表示しない。
    static constexpr float EDGE_ON_LIMIT = 0.12f;
    static constexpr float FACE_ON_LIMIT = 0.95f;

    struct DragResult {
        bool active = false;
        bool valid = false;
        int ring = 0;
        float angleDegrees = 0.0f;  // 開始時からの累計。スナップ適用後。
        Quaternion rotation;        // angleDegrees だけ axis まわりに回す回転。
    };

    // rotation はリングの軸の向き。WORLD では単位回転を渡す。
    bool configure(
        const Vector3& origin,
        const Quaternion& rotation,
        float gizmoSize,
        const GizmoView& view);
    void clear();

    bool isConfigured() const;
    const Vector3& origin() const;
    // ring 0..2 は軸、SCREEN_RING はドラッグ開始時に固定した画面軸。
    Vector3 ringAxis(int ring) const;

    // リング上なら ring 番号、外れていれば -1。
    int hitTest(const Vector2& screenPosition) const;
    bool isOver(const Vector2& screenPosition) const;
    bool isDragging() const;

    bool beginDrag(
        const Vector2& screenPosition,
        const ViewportGeometry::Ray& startRay,
        bool snapEnabled,
        float snapStep);
    // レイが回転平面に当たらないフレームは直前の有効な結果を返す。
    DragResult updateDrag(const ViewportGeometry::Ray& currentRay);
    DragResult dragResult() const;
    void endDrag();

    // label はドラッグ中だけ表示する。
    void draw(ImDrawList& drawList, const Vector2& mousePosition, const std::string& label) const;

private:
    float ringRadius() const;
    float screenRingRadius() const;
    bool ringVisible(int ring) const;
    bool ringPointOnFront(int ring, const Vector3& point) const;
    Vector3 ringPoint(int ring, const Vector3& axis, float angleRadians) const;
    void resetDrag();

    bool m_configured = false;
    Vector3 m_origin;
    Quaternion m_rotation;
    float m_worldLength = 0.0f;
    GizmoView m_view;

    bool m_dragging = false;
    int m_dragRing = -1;
    Quaternion m_dragRotation;
    Vector3 m_dragOrigin;
    Vector3 m_dragAxis;
    Vector3 m_dragReference;
    ViewportGeometry::Ray m_dragStartRay;
    float m_lastRawAngle = 0.0f;
    float m_accumulatedAngle = 0.0f;
    bool m_snapEnabled = false;
    float m_snapStep = 0.0f;
    DragResult m_dragResult;
};
