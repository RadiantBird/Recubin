#include <Editor/MoveGizmo.hpp>

#include <Editor/GizmoDrawing.hpp>
#include <Editor/GizmoMath.hpp>
#include <Util/Logger.hpp>
#include <include/imgui/imgui.h>

#include <cmath>

namespace {

// 平面 plane を張る 2 軸。plane は法線軸の番号。
int planeFirstAxis(int plane) {
    return (plane + 1) % 3;
}

int planeSecondAxis(int plane) {
    return (plane + 2) % 3;
}

} // namespace

bool MoveGizmo::configure(
    const Vector3& origin,
    const Quaternion& rotation,
    float gizmoSize,
    const GizmoView& view) {
    if (!GizmoMath::isFinite(origin) || !rotation.isNormalized()) {
        RCBN_WARN("MoveGizmo::configure: origin is non-finite or rotation is not normalized");
        if (!m_dragging) {
            clear();
        }
        return false;
    }
    if (!GizmoMath::isFinite(view.viewportSize) ||
        view.viewportSize.x <= 0.0f || view.viewportSize.y <= 0.0f) {
        RCBN_WARN("MoveGizmo::configure: viewport size is invalid");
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
        // 中心がカメラの後ろにあるときは表示しない。異常ではない。
        if (!m_dragging) {
            clear();
        }
        return false;
    }

    m_origin = origin;
    m_rotation = rotation;
    m_worldLength = worldLength;
    m_view = view;
    if (!projectHandles()) {
        if (!m_dragging) {
            clear();
        }
        return false;
    }
    m_configured = true;
    return true;
}

bool MoveGizmo::projectHandles() {
    const ViewportGeometry::ProjectedPoint center = ViewportGeometry::projectWorldToScreen(
        m_view.viewProjection, m_origin, m_view.viewportOrigin, m_view.viewportSize);
    if (!center.visible) {
        return false;
    }

    const Vector3 viewDirection = m_view.cameraForward.normalize();
    for (int axis = 0; axis < 3; ++axis) {
        const Vector3 direction = axisDirection(axis);
        m_axisVisible[axis] = std::abs(Vector3::Dot(direction, viewDirection)) < AXIS_VIEW_LIMIT;
        const Vector3 tip = m_origin + direction * m_worldLength;
        const ViewportGeometry::ProjectedPoint tipScreen = ViewportGeometry::projectWorldToScreen(
            m_view.viewProjection, tip, m_view.viewportOrigin, m_view.viewportSize);
        if (!tipScreen.visible) {
            m_axisVisible[axis] = false;
            continue;
        }
        const Vector2 screenDirection = tipScreen.position - center.position;
        // 画面上で軸が短く潰れるときは、正の向きを既定にする。
        const float screenLength = std::sqrt(
            screenDirection.x * screenDirection.x + screenDirection.y * screenDirection.y);
        if (screenLength > 1.0f) {
            m_axisScreenSign[axis] = (std::abs(screenDirection.x) >= std::abs(screenDirection.y))
                ? (screenDirection.x >= 0.0f ? 1.0f : -1.0f)
                : (screenDirection.y >= 0.0f ? 1.0f : -1.0f);
        }
    }

    const Vector3 toCamera = m_view.cameraPosition - m_origin;
    for (int plane = 0; plane < 3; ++plane) {
        const Vector3 normal = axisDirection(plane);
        m_planeVisible[plane] = std::abs(Vector3::Dot(normal, viewDirection)) > PLANE_VIEW_LIMIT;
        if (!m_dragging) {
            const int first = planeFirstAxis(plane);
            const int second = planeSecondAxis(plane);
            m_planeSigns[plane][0] =
                Vector3::Dot(axisDirection(first), toCamera) >= 0.0f ? 1.0f : -1.0f;
            m_planeSigns[plane][1] =
                Vector3::Dot(axisDirection(second), toCamera) >= 0.0f ? 1.0f : -1.0f;
        }
        for (int corner = 0; corner < 4; ++corner) {
            const ViewportGeometry::ProjectedPoint projected = ViewportGeometry::projectWorldToScreen(
                m_view.viewProjection,
                planeCorner(plane, corner, m_worldLength),
                m_view.viewportOrigin,
                m_view.viewportSize);
            if (!projected.visible) {
                m_planeVisible[plane] = false;
            }
            m_planeCorners[plane][corner] = projected.position;
        }
    }
    return true;
}

Vector3 MoveGizmo::planeCorner(int plane, int corner, float worldLength) const {
    const int first = planeFirstAxis(plane);
    const int second = planeSecondAxis(plane);
    const float inner = 0.5f * worldLength;
    const float outer = 0.8f * worldLength;
    const float firstScale = (corner == 1 || corner == 2) ? outer : inner;
    const float secondScale = (corner >= 2) ? outer : inner;
    return m_origin
        + axisDirection(first) * (m_planeSigns[plane][0] * firstScale)
        + axisDirection(second) * (m_planeSigns[plane][1] * secondScale);
}

void MoveGizmo::clear() {
    resetDrag();
    m_configured = false;
    m_origin = Vector3();
    m_rotation = Quaternion();
    m_worldLength = 0.0f;
    m_view = GizmoView();
    for (int axis = 0; axis < 3; ++axis) {
        m_axisVisible[axis] = false;
        m_axisScreenSign[axis] = 1.0f;
        m_planeVisible[axis] = false;
        m_planeSigns[axis][0] = 1.0f;
        m_planeSigns[axis][1] = 1.0f;
        for (int corner = 0; corner < 4; ++corner) {
            m_planeCorners[axis][corner] = Vector2();
        }
    }
}

bool MoveGizmo::isConfigured() const {
    return m_configured;
}

const Vector3& MoveGizmo::origin() const {
    return m_origin;
}

Vector3 MoveGizmo::axisDirection(int axis) const {
    const Quaternion& rotation = m_dragging ? m_dragRotation : m_rotation;
    return rotation.rotate(GizmoMath::axisUnit(axis));
}

MoveGizmo::HitResult MoveGizmo::hitTest(const Vector2& screenPosition) const {
    HitResult result;
    if (!m_configured) {
        return result;
    }
    if (!GizmoMath::isFinite(screenPosition)) {
        RCBN_WARN("MoveGizmo::hitTest: screen position is non-finite");
        return result;
    }

    const ViewportGeometry::ProjectedPoint center = ViewportGeometry::projectWorldToScreen(
        m_view.viewProjection, m_origin, m_view.viewportOrigin, m_view.viewportSize);
    if (!center.visible) {
        return result;
    }

    float bestDistance = AXIS_HIT_RADIUS_PIXELS;
    for (int axis = 0; axis < 3; ++axis) {
        if (!m_axisVisible[axis]) {
            continue;
        }
        for (float sign : {1.0f, -1.0f}) {
            const Vector3 direction = axisDirection(axis) * sign;
            const ViewportGeometry::ProjectedPoint start = ViewportGeometry::projectWorldToScreen(
                m_view.viewProjection,
                m_origin + direction * (0.1f * m_worldLength),
                m_view.viewportOrigin,
                m_view.viewportSize);
            const ViewportGeometry::ProjectedPoint end = ViewportGeometry::projectWorldToScreen(
                m_view.viewProjection,
                m_origin + direction * m_worldLength,
                m_view.viewportOrigin,
                m_view.viewportSize);
            if (!start.visible || !end.visible) {
                continue;
            }
            const float distance = GizmoMath::distanceToSegment(
                screenPosition, start.position, end.position);
            if (distance > bestDistance) {
                continue;
            }
            bestDistance = distance;
            result.hit = true;
            result.kind = HandleKind::Axis;
            result.axis = axis;
            result.secondAxis = 0;
        }
    }
    if (result.hit) {
        return result;
    }

    for (int plane = 0; plane < 3; ++plane) {
        if (!m_planeVisible[plane]) {
            continue;
        }
        if (!GizmoMath::convexPolygonContains(m_planeCorners[plane], 4, screenPosition)) {
            continue;
        }
        result.hit = true;
        result.kind = HandleKind::Plane;
        result.axis = planeFirstAxis(plane);
        result.secondAxis = planeSecondAxis(plane);
        return result;
    }
    return result;
}

bool MoveGizmo::isOver(const Vector2& screenPosition) const {
    if (m_dragging) {
        return true;
    }
    return hitTest(screenPosition).hit;
}

bool MoveGizmo::isDragging() const {
    return m_dragging;
}

bool MoveGizmo::beginDrag(
    const Vector2& screenPosition,
    const ViewportGeometry::Ray& startRay,
    bool snapEnabled,
    float snapStep) {
    if (m_dragging) {
        RCBN_WARN("MoveGizmo::beginDrag: a drag is already active");
        return false;
    }
    if (!m_configured) {
        RCBN_WARN("MoveGizmo::beginDrag: gizmo is not configured");
        return false;
    }
    if (!GizmoMath::isFinite(startRay.origin) || !GizmoMath::isFinite(startRay.direction) ||
        startRay.direction.length() < GizmoMath::EPSILON) {
        RCBN_WARN("MoveGizmo::beginDrag: start ray is invalid");
        return false;
    }

    const HitResult hit = hitTest(screenPosition);
    if (!hit.hit) {
        return false;
    }

    m_dragHandle = hit;
    m_dragOrigin = m_origin;
    m_dragRotation = m_rotation;
    m_dragStartRay = startRay;
    m_snapEnabled = snapEnabled;
    m_snapStep = snapStep;

    if (hit.kind == HandleKind::Axis) {
        const Vector3 axis = m_dragRotation.rotate(GizmoMath::axisUnit(hit.axis));
        const Vector3 view = startRay.direction.normalize();
        Vector3 normal = view - axis * Vector3::Dot(view, axis);
        if (normal.length() < GizmoMath::EPSILON) {
            RCBN_WARN("MoveGizmo::beginDrag: start ray looks along the drag axis");
            return false;
        }
        m_dragPlaneNormal = normal.normalize();
    } else {
        const Vector3 first = m_dragRotation.rotate(GizmoMath::axisUnit(hit.axis));
        const Vector3 second = m_dragRotation.rotate(GizmoMath::axisUnit(hit.secondAxis));
        m_dragPlaneNormal = Vector3::Cross(first, second).normalize();
    }

    m_dragging = true;
    m_dragResult = DragResult();
    m_dragResult.active = true;
    m_dragResult.valid = true;
    m_dragResult.kind = hit.kind;
    m_dragResult.axis = hit.axis;
    m_dragResult.secondAxis = hit.secondAxis;
    return true;
}

MoveGizmo::DragResult MoveGizmo::updateDrag(const ViewportGeometry::Ray& currentRay) {
    if (!m_dragging) {
        RCBN_WARN("MoveGizmo::updateDrag: no drag is active");
        return DragResult();
    }
    if (!GizmoMath::isFinite(currentRay.origin) || !GizmoMath::isFinite(currentRay.direction)) {
        RCBN_WARN("MoveGizmo::updateDrag: current ray is non-finite");
        return m_dragResult;
    }

    const ViewportGeometry::PlaneDragDelta drag = ViewportGeometry::planeDragDelta(
        m_dragStartRay, currentRay, m_dragOrigin, m_dragPlaneNormal);
    if (!drag.valid) {
        // レイが平面と平行、または平面がカメラの後ろに回った。直前の結果を保つ。
        return m_dragResult;
    }

    Vector3 delta;
    if (m_dragHandle.kind == HandleKind::Axis) {
        const Vector3 axis = m_dragRotation.rotate(GizmoMath::axisUnit(m_dragHandle.axis));
        float amount = Vector3::Dot(drag.delta, axis);
        if (m_snapEnabled) {
            amount = GizmoMath::snapToStep(amount, m_snapStep);
        }
        delta = axis * amount;
    } else {
        const int axes[2] = {m_dragHandle.axis, m_dragHandle.secondAxis};
        for (int index = 0; index < 2; ++index) {
            const Vector3 axis = m_dragRotation.rotate(GizmoMath::axisUnit(axes[index]));
            float amount = Vector3::Dot(drag.delta, axis);
            if (m_snapEnabled) {
                amount = GizmoMath::snapToStep(amount, m_snapStep);
            }
            delta = delta + axis * amount;
        }
    }

    m_dragResult.delta = delta;
    m_dragResult.valid = GizmoMath::isFinite(delta);
    if (!m_dragResult.valid) {
        RCBN_WARN("MoveGizmo::updateDrag: computed a non-finite delta");
    }
    return m_dragResult;
}

MoveGizmo::DragResult MoveGizmo::dragResult() const {
    return m_dragResult;
}

void MoveGizmo::endDrag() {
    resetDrag();
}

void MoveGizmo::draw(
    ImDrawList& drawList,
    const Vector2& mousePosition,
    const std::string& label) const {
    if (!m_configured) {
        return;
    }

    HitResult hover;
    if (m_dragging) {
        hover = m_dragHandle;
    } else {
        hover = hitTest(mousePosition);
    }

    const float coneLength = 0.22f * m_worldLength;
    const float coneRadius = 0.065f * m_worldLength;

    // 平面を先に描き、矢印を手前に重ねる。
    for (int plane = 0; plane < 3; ++plane) {
        const bool grabbed = m_dragging && hover.kind == HandleKind::Plane &&
            hover.axis == planeFirstAxis(plane);
        if (m_dragging && !grabbed) {
            continue;
        }
        if (!m_planeVisible[plane]) {
            continue;
        }
        const bool active = grabbed ||
            (!m_dragging && hover.hit && hover.kind == HandleKind::Plane &&
             hover.axis == planeFirstAxis(plane));
        const std::uint32_t color = GizmoDrawing::axisColor(plane, active);
        Vector3 corners[4];
        for (int corner = 0; corner < 4; ++corner) {
            corners[corner] = planeCorner(plane, corner, m_worldLength);
        }
        GizmoDrawing::drawQuad(
            drawList, m_view, corners,
            GizmoDrawing::withAlpha(color, active ? 120 : 70),
            GizmoDrawing::withAlpha(color, 220));
    }

    for (int axis = 0; axis < 3; ++axis) {
        const bool grabbed = m_dragging && hover.kind == HandleKind::Axis && hover.axis == axis;
        if (m_dragging && !grabbed) {
            continue;
        }
        if (!m_axisVisible[axis]) {
            continue;
        }
        const bool active = grabbed ||
            (!m_dragging && hover.hit && hover.kind == HandleKind::Axis && hover.axis == axis);
        const std::uint32_t color = GizmoDrawing::axisColor(axis, active);
        for (float sign : {1.0f, -1.0f}) {
            const Vector3 direction = axisDirection(axis) * sign;
            const Vector3 shaftStart = m_origin + direction * (0.1f * m_worldLength);
            const Vector3 tip = m_origin + direction * m_worldLength;
            const Vector3 coneBase = tip - direction * coneLength;
            GizmoDrawing::drawSegment(drawList, m_view, shaftStart, coneBase, color, 2.5f);
            GizmoDrawing::drawCone(drawList, m_view, coneBase, tip, coneRadius, color);
        }
    }

    if (!m_dragging) {
        return;
    }

    const Vector3 current = m_dragOrigin + m_dragResult.delta;
    GizmoDrawing::drawDragGuide(
        drawList, m_view, m_dragOrigin, current, GizmoDrawing::axisColor(0, true));

    if (label.empty()) {
        return;
    }
    Vector3 anchorWorld = current;
    if (m_dragHandle.kind == HandleKind::Axis) {
        anchorWorld = current +
            axisDirection(m_dragHandle.axis) * (m_axisScreenSign[m_dragHandle.axis] * m_worldLength);
    }
    const ViewportGeometry::ProjectedPoint anchor = ViewportGeometry::projectWorldToScreen(
        m_view.viewProjection, anchorWorld, m_view.viewportOrigin, m_view.viewportSize);
    if (anchor.visible) {
        GizmoDrawing::drawLabel(drawList, m_view, anchor.position, label);
    }
}

void MoveGizmo::resetDrag() {
    m_dragging = false;
    m_dragHandle = HitResult();
    m_dragOrigin = Vector3();
    m_dragRotation = Quaternion();
    m_dragPlaneNormal = Vector3();
    m_dragStartRay = ViewportGeometry::Ray();
    m_snapEnabled = false;
    m_snapStep = 0.0f;
    m_dragResult = DragResult();
}
