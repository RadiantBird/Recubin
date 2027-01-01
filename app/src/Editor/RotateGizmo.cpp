#include <Editor/RotateGizmo.hpp>

#include <Editor/GizmoDrawing.hpp>
#include <Editor/GizmoMath.hpp>
#include <Util/Logger.hpp>
#include <include/imgui/imgui.h>

#include <algorithm>
#include <cmath>

namespace {

constexpr int HIT_SEGMENTS = 64;

} // namespace

bool RotateGizmo::configure(
    const Vector3& origin,
    const Quaternion& rotation,
    float gizmoSize,
    const GizmoView& view) {
    if (!GizmoMath::isFinite(origin) || !rotation.isNormalized()) {
        RCBN_WARN("RotateGizmo::configure: origin is non-finite or rotation is not normalized");
        if (!m_dragging) {
            clear();
        }
        return false;
    }
    if (!GizmoMath::isFinite(view.viewportSize) ||
        view.viewportSize.x <= 0.0f || view.viewportSize.y <= 0.0f) {
        RCBN_WARN("RotateGizmo::configure: viewport size is invalid");
        if (!m_dragging) {
            clear();
        }
        return false;
    }

    const ViewportGeometry::ProjectedPoint projected = ViewportGeometry::projectWorldToScreen(
        view.viewProjection, origin, view.viewportOrigin, view.viewportSize);
    const float worldLength = projected.visible
        ? ViewportGeometry::gizmoWorldLength(gizmoSize, projected.depth, view.viewportSize)
        : 0.0f;
    if (worldLength <= 0.0f) {
        if (!m_dragging) {
            clear();
        }
        return false;
    }

    m_origin = origin;
    m_rotation = rotation;
    m_worldLength = worldLength;
    m_view = view;
    m_configured = true;
    return true;
}

void RotateGizmo::clear() {
    resetDrag();
    m_configured = false;
    m_origin = Vector3();
    m_rotation = Quaternion();
    m_worldLength = 0.0f;
    m_view = GizmoView();
}

bool RotateGizmo::isConfigured() const {
    return m_configured;
}

const Vector3& RotateGizmo::origin() const {
    return m_origin;
}

Vector3 RotateGizmo::ringAxis(int ring) const {
    if (ring == SCREEN_RING) {
        if (m_dragging) {
            return m_dragAxis;
        }
        const Vector3 toCamera = m_view.cameraPosition - m_origin;
        if (toCamera.length() < GizmoMath::EPSILON) {
            return m_view.cameraForward * -1.0f;
        }
        return toCamera.normalize();
    }
    const Quaternion& rotation = m_dragging ? m_dragRotation : m_rotation;
    return rotation.rotate(GizmoMath::axisUnit(ring));
}

float RotateGizmo::ringRadius() const {
    return m_worldLength * RING_RADIUS_FACTOR;
}

float RotateGizmo::screenRingRadius() const {
    return ringRadius() * SCREEN_RING_FACTOR;
}

bool RotateGizmo::ringVisible(int ring) const {
    if (ring == SCREEN_RING) {
        return true;
    }
    const Vector3 viewDirection = m_view.cameraForward.normalize();
    return std::abs(Vector3::Dot(ringAxis(ring), viewDirection)) > EDGE_ON_LIMIT;
}

bool RotateGizmo::ringPointOnFront(int ring, const Vector3& point) const {
    const Vector3 toCamera = m_view.cameraPosition - m_origin;
    if (toCamera.length() < GizmoMath::EPSILON) {
        return true;
    }
    const Vector3 axis = ringAxis(ring);
    // 正面を向いたリングは全周を手前として扱う。
    if (std::abs(Vector3::Dot(axis, toCamera.normalize())) > FACE_ON_LIMIT) {
        return true;
    }
    return Vector3::Dot(point - m_origin, toCamera) >= 0.0f;
}

Vector3 RotateGizmo::ringPoint(int ring, const Vector3& axis, float angleRadians) const {
    Vector3 first;
    Vector3 second;
    if (!GizmoMath::perpendicularBasis(axis, first, second)) {
        return m_origin;
    }
    const float radius = (ring == SCREEN_RING) ? screenRingRadius() : ringRadius();
    return m_origin + (first * std::cos(angleRadians) + second * std::sin(angleRadians)) * radius;
}

int RotateGizmo::hitTest(const Vector2& screenPosition) const {
    if (!m_configured) {
        return -1;
    }
    if (!GizmoMath::isFinite(screenPosition)) {
        RCBN_WARN("RotateGizmo::hitTest: screen position is non-finite");
        return -1;
    }

    int bestRing = -1;
    float bestDistance = HIT_RADIUS_PIXELS;
    for (int ring = 0; ring < RING_COUNT; ++ring) {
        if (!ringVisible(ring)) {
            continue;
        }
        const Vector3 axis = ringAxis(ring);
        Vector2 previous;
        bool previousVisible = false;
        Vector3 previousPoint;
        for (int segment = 0; segment <= HIT_SEGMENTS; ++segment) {
            const float angle = 2.0f * GizmoMath::PI *
                static_cast<float>(segment % HIT_SEGMENTS) / static_cast<float>(HIT_SEGMENTS);
            const Vector3 point = ringPoint(ring, axis, angle);
            const ViewportGeometry::ProjectedPoint projected = ViewportGeometry::projectWorldToScreen(
                m_view.viewProjection, point, m_view.viewportOrigin, m_view.viewportSize);
            if (segment > 0 && previousVisible && projected.visible) {
                const Vector3 middle = (previousPoint + point) * 0.5f;
                if (ring == SCREEN_RING || ringPointOnFront(ring, middle)) {
                    const float distance = GizmoMath::distanceToSegment(
                        screenPosition, previous, projected.position);
                    if (distance <= bestDistance) {
                        bestDistance = distance;
                        bestRing = ring;
                    }
                }
            }
            previous = projected.position;
            previousVisible = projected.visible;
            previousPoint = point;
        }
    }
    return bestRing;
}

bool RotateGizmo::isOver(const Vector2& screenPosition) const {
    if (m_dragging) {
        return true;
    }
    return hitTest(screenPosition) >= 0;
}

bool RotateGizmo::isDragging() const {
    return m_dragging;
}

bool RotateGizmo::beginDrag(
    const Vector2& screenPosition,
    const ViewportGeometry::Ray& startRay,
    bool snapEnabled,
    float snapStep) {
    if (m_dragging) {
        RCBN_WARN("RotateGizmo::beginDrag: a drag is already active");
        return false;
    }
    if (!m_configured) {
        RCBN_WARN("RotateGizmo::beginDrag: gizmo is not configured");
        return false;
    }
    if (!GizmoMath::isFinite(startRay.origin) || !GizmoMath::isFinite(startRay.direction) ||
        startRay.direction.length() < GizmoMath::EPSILON) {
        RCBN_WARN("RotateGizmo::beginDrag: start ray is invalid");
        return false;
    }

    const int ring = hitTest(screenPosition);
    if (ring < 0) {
        return false;
    }

    const Vector3 axis = ringAxis(ring);
    // 基準方向は、開始レイと回転平面の交点の向き。まず軸に垂直な仮の基準で
    // 開始角度を測り、その向きへ仮の基準を回したものを基準として保存する。
    Vector3 first;
    Vector3 second;
    if (!GizmoMath::perpendicularBasis(axis, first, second)) {
        return false;
    }
    const ViewportGeometry::RingAngle startAngle = ViewportGeometry::ringSignedAngle(
        startRay, m_origin, axis, first);
    if (!startAngle.valid) {
        // 回転平面がカメラの後ろにある、またはレイが平面と平行。開始できない。
        return false;
    }
    const float startRadians = startAngle.angleDegrees * GizmoMath::PI / 180.0f;
    const Vector3 reference = first * std::cos(startRadians) + second * std::sin(startRadians);

    m_dragging = true;
    m_dragRing = ring;
    m_dragRotation = m_rotation;
    m_dragOrigin = m_origin;
    m_dragAxis = axis;
    m_dragReference = reference.normalize();
    m_dragStartRay = startRay;
    m_lastRawAngle = 0.0f;
    m_accumulatedAngle = 0.0f;
    m_snapEnabled = snapEnabled;
    m_snapStep = snapStep;
    m_dragResult = DragResult();
    m_dragResult.active = true;
    m_dragResult.valid = true;
    m_dragResult.ring = ring;
    m_dragResult.rotation = Quaternion();
    return true;
}

RotateGizmo::DragResult RotateGizmo::updateDrag(const ViewportGeometry::Ray& currentRay) {
    if (!m_dragging) {
        RCBN_WARN("RotateGizmo::updateDrag: no drag is active");
        return DragResult();
    }
    if (!GizmoMath::isFinite(currentRay.origin) || !GizmoMath::isFinite(currentRay.direction)) {
        RCBN_WARN("RotateGizmo::updateDrag: current ray is non-finite");
        return m_dragResult;
    }

    const ViewportGeometry::RingAngle angle = ViewportGeometry::ringSignedAngle(
        currentRay, m_dragOrigin, m_dragAxis, m_dragReference);
    if (!angle.valid) {
        return m_dragResult;
    }

    const float step = GizmoMath::wrapDegrees(angle.angleDegrees - m_lastRawAngle);
    m_accumulatedAngle += step;
    m_lastRawAngle = angle.angleDegrees;

    float snapped = m_accumulatedAngle;
    if (m_snapEnabled) {
        snapped = GizmoMath::snapToStep(m_accumulatedAngle, m_snapStep);
    }
    m_dragResult.angleDegrees = snapped;
    m_dragResult.rotation = Quaternion::fromAxisAngle(m_dragAxis, snapped);
    m_dragResult.valid = true;
    return m_dragResult;
}

RotateGizmo::DragResult RotateGizmo::dragResult() const {
    return m_dragResult;
}

void RotateGizmo::endDrag() {
    resetDrag();
}

void RotateGizmo::draw(
    ImDrawList& drawList,
    const Vector2& mousePosition,
    const std::string& label) const {
    if (!m_configured) {
        return;
    }

    const int hoverRing = m_dragging ? m_dragRing : hitTest(mousePosition);

    for (int ring = 0; ring < RING_COUNT; ++ring) {
        if (m_dragging && ring != m_dragRing) {
            continue;
        }
        if (!ringVisible(ring)) {
            continue;
        }
        const bool active = ring == hoverRing;
        const std::uint32_t color = (ring == SCREEN_RING)
            ? GizmoDrawing::screenRingColor(active)
            : GizmoDrawing::axisColor(ring, active);
        const float radius = (ring == SCREEN_RING) ? screenRingRadius() : ringRadius();
        GizmoDrawing::drawRing(
            drawList, m_view, m_origin, ringAxis(ring), radius, color, active ? 3.0f : 2.0f);
    }

    if (!m_dragging) {
        return;
    }

    const std::uint32_t activeColor = GizmoDrawing::axisColor(0, true);
    GizmoDrawing::drawSector(
        drawList,
        m_view,
        m_dragOrigin,
        m_dragAxis,
        m_dragReference,
        m_dragResult.angleDegrees,
        ringRadius(),
        GizmoDrawing::withAlpha(activeColor, 70),
        GizmoDrawing::withAlpha(activeColor, 220));

    if (label.empty()) {
        return;
    }
    const ViewportGeometry::ProjectedPoint anchor = ViewportGeometry::projectWorldToScreen(
        m_view.viewProjection, m_dragOrigin, m_view.viewportOrigin, m_view.viewportSize);
    if (anchor.visible) {
        GizmoDrawing::drawLabel(drawList, m_view, anchor.position, label);
    }
}

void RotateGizmo::resetDrag() {
    m_dragging = false;
    m_dragRing = -1;
    m_dragRotation = Quaternion();
    m_dragOrigin = Vector3();
    m_dragAxis = Vector3();
    m_dragReference = Vector3();
    m_dragStartRay = ViewportGeometry::Ray();
    m_lastRawAngle = 0.0f;
    m_accumulatedAngle = 0.0f;
    m_snapEnabled = false;
    m_snapStep = 0.0f;
    m_dragResult = DragResult();
}
