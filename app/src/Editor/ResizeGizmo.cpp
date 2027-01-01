#include <Editor/ResizeGizmo.hpp>
#include <Editor/GizmoDrawing.hpp>

#include <Util/Logger.hpp>
#include <include/imgui/imgui.h>

#include <algorithm>
#include <cmath>

namespace {

constexpr float AXIS_EPSILON = 1e-8f;

bool isFiniteVector(const Vector3& value) {
    return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
}

bool isFiniteVector2(const Vector2& value) {
    return std::isfinite(value.x) && std::isfinite(value.y);
}

bool isAxisIndex(int axis) {
    return axis >= 0 && axis <= 2;
}

bool isFaceSign(float sign) {
    return sign == 1.0f || sign == -1.0f;
}

int handleIndex(int axis, float sign) {
    const int signOffset = (sign > 0.0f) ? 0 : 1;
    return axis * 2 + signOffset;
}

Vector3 axisUnitVector(int axis) {
    if (axis == 0) {
        return Vector3(1.0f, 0.0f, 0.0f);
    }
    if (axis == 1) {
        return Vector3(0.0f, 1.0f, 0.0f);
    }
    return Vector3(0.0f, 0.0f, 1.0f);
}

float axisComponent(const Vector3& value, int axis) {
    if (axis == 0) {
        return value.x;
    }
    if (axis == 1) {
        return value.y;
    }
    return value.z;
}

void setAxisComponent(Vector3& value, int axis, float component) {
    if (axis == 0) {
        value.x = component;
        return;
    }
    if (axis == 1) {
        value.y = component;
        return;
    }
    value.z = component;
}

} // namespace

void ResizeGizmo::setHandleRadiusPixels(float radiusPixels) {
    if (!std::isfinite(radiusPixels) || radiusPixels <= 0.0f) {
        RCBN_WARN("ResizeGizmo::setHandleRadiusPixels: radius must be finite and positive");
        return;
    }
    m_handleRadiusPixels = radiusPixels;
}

float ResizeGizmo::handleRadiusPixels() const {
    return m_handleRadiusPixels;
}

bool ResizeGizmo::storeViewport(
    const Matrix4& viewProjection,
    const Vector2& viewportOrigin,
    const Vector2& viewportSize) {
    if (!isFiniteVector2(viewportOrigin) || !isFiniteVector2(viewportSize)) {
        RCBN_WARN("ResizeGizmo: viewport origin or size is non-finite");
        return false;
    }
    if (viewportSize.x <= 0.0f || viewportSize.y <= 0.0f) {
        RCBN_WARN("ResizeGizmo: viewport size must be positive");
        return false;
    }
    m_viewProjection = viewProjection;
    m_viewportOrigin = viewportOrigin;
    m_viewportSize = viewportSize;
    return true;
}

bool ResizeGizmo::projectHandles(
    const Matrix4& viewProjection,
    const Vector2& viewportOrigin,
    const Vector2& viewportSize) {
    int visibleCount = 0;
    for (int index = 0; index < HANDLE_COUNT; ++index) {
        Handle& handle = m_handles[index];
        const ViewportGeometry::ProjectedPoint projected =
            ViewportGeometry::projectWorldToScreen(
                viewProjection,
                handle.worldPosition,
                viewportOrigin,
                viewportSize);
        handle.visible = projected.visible && isFiniteVector2(projected.position);
        if (handle.visible) {
            handle.screenPosition = projected.position;
            ++visibleCount;
        } else {
            handle.screenPosition = Vector2();
        }
    }
    if (visibleCount == 0) {
        RCBN_WARN("ResizeGizmo: no face handle projected into the viewport");
        return false;
    }
    return true;
}

bool ResizeGizmo::configureLocal(
    const Vector3& origin,
    const Quaternion& worldRotation,
    const Vector3& size,
    const Vector3& localCenterFactor,
    const Matrix4& viewProjection,
    const Vector2& viewportOrigin,
    const Vector2& viewportSize) {
    if (!worldRotation.isNormalized()) {
        RCBN_WARN("ResizeGizmo::configureLocal: world rotation is not normalized");
        if (!m_dragging) {
            clear();
        } else {
            hideHandles();
        }
        return false;
    }
    if (!storeViewport(viewProjection, viewportOrigin, viewportSize)) {
        if (!m_dragging) {
            clear();
        } else {
            hideHandles();
        }
        return false;
    }

    Handle nextHandles[HANDLE_COUNT];
    const float signs[2] = {1.0f, -1.0f};
    for (int axis = 0; axis < 3; ++axis) {
        for (float sign : signs) {
            const ViewportGeometry::FaceHandlePosition face =
                ViewportGeometry::localFaceHandlePosition(
                    origin, worldRotation, size, axis, sign, localCenterFactor);
            if (!face.valid) {
                RCBN_WARN("ResizeGizmo::configureLocal: local face handle is invalid");
                if (!m_dragging) {
                    clear();
                } else {
                    hideHandles();
                }
                return false;
            }
            Handle& handle = nextHandles[handleIndex(axis, sign)];
            handle.axis = axis;
            handle.sign = sign;
            handle.worldPosition = face.position;
        }
    }

    m_space = GizmoSpace::Local;
    m_worldRotation = worldRotation;
    m_aabb = ViewportGeometry::WorldAabb();
    for (int index = 0; index < HANDLE_COUNT; ++index) {
        m_handles[index] = nextHandles[index];
    }
    if (!projectHandles(viewProjection, viewportOrigin, viewportSize)) {
        if (!m_dragging) {
            clear();
        } else {
            hideHandles();
        }
        return false;
    }
    m_configured = true;
    return true;
}

bool ResizeGizmo::configureWorld(
    const ViewportGeometry::WorldAabb& aabb,
    const Quaternion& worldRotation,
    const Matrix4& viewProjection,
    const Vector2& viewportOrigin,
    const Vector2& viewportSize) {
    if (!worldRotation.isNormalized()) {
        RCBN_WARN("ResizeGizmo::configureWorld: world rotation is not normalized");
        if (!m_dragging) {
            clear();
        } else {
            hideHandles();
        }
        return false;
    }
    if (!storeViewport(viewProjection, viewportOrigin, viewportSize)) {
        if (!m_dragging) {
            clear();
        } else {
            hideHandles();
        }
        return false;
    }

    Handle nextHandles[HANDLE_COUNT];
    const float signs[2] = {1.0f, -1.0f};
    for (int axis = 0; axis < 3; ++axis) {
        for (float sign : signs) {
            const ViewportGeometry::FaceHandlePosition face =
                ViewportGeometry::worldAabbFaceHandlePosition(aabb, axis, sign);
            if (!face.valid) {
                RCBN_WARN("ResizeGizmo::configureWorld: world AABB face handle is invalid");
                if (!m_dragging) {
                    clear();
                } else {
                    hideHandles();
                }
                return false;
            }
            Handle& handle = nextHandles[handleIndex(axis, sign)];
            handle.axis = axis;
            handle.sign = sign;
            handle.worldPosition = face.position;
        }
    }

    m_space = GizmoSpace::World;
    m_worldRotation = worldRotation;
    m_aabb = aabb;
    for (int index = 0; index < HANDLE_COUNT; ++index) {
        m_handles[index] = nextHandles[index];
    }
    if (!projectHandles(viewProjection, viewportOrigin, viewportSize)) {
        if (!m_dragging) {
            clear();
        } else {
            hideHandles();
        }
        return false;
    }
    m_configured = true;
    return true;
}

void ResizeGizmo::clear() {
    resetDrag();
    m_configured = false;
    m_space = GizmoSpace::Local;
    m_worldRotation = Quaternion();
    m_aabb = ViewportGeometry::WorldAabb();
    m_viewProjection = Matrix4();
    m_viewportOrigin = Vector2();
    m_viewportSize = Vector2();
    for (int index = 0; index < HANDLE_COUNT; ++index) {
        m_handles[index] = Handle();
    }
}

void ResizeGizmo::hideHandles() {
    for (int index = 0; index < HANDLE_COUNT; ++index) {
        m_handles[index].visible = false;
        m_handles[index].screenPosition = Vector2();
    }
}

bool ResizeGizmo::isConfigured() const {
    return m_configured;
}

GizmoSpace ResizeGizmo::space() const {
    return m_space;
}

const ResizeGizmo::Handle& ResizeGizmo::handle(int index) const {
    if (index < 0 || index >= HANDLE_COUNT) {
        RCBN_WARN("ResizeGizmo::handle: index is out of range");
        return m_handles[0];
    }
    return m_handles[index];
}

ResizeGizmo::HitResult ResizeGizmo::hitTest(const Vector2& screenPosition) const {
    HitResult result;
    if (!m_configured) {
        return result;
    }
    if (!isFiniteVector2(screenPosition)) {
        RCBN_WARN("ResizeGizmo::hitTest: screen position is non-finite");
        return result;
    }

    const float radiusSquared = m_handleRadiusPixels * m_handleRadiusPixels;
    float bestDistanceSquared = radiusSquared;
    for (int index = 0; index < HANDLE_COUNT; ++index) {
        const Handle& handle = m_handles[index];
        if (!handle.visible) {
            continue;
        }
        const float dx = screenPosition.x - handle.screenPosition.x;
        const float dy = screenPosition.y - handle.screenPosition.y;
        const float distanceSquared = dx * dx + dy * dy;
        if (distanceSquared > bestDistanceSquared) {
            continue;
        }
        bestDistanceSquared = distanceSquared;
        result.hit = true;
        result.handleIndex = index;
        result.axis = handle.axis;
        result.sign = handle.sign;
    }
    return result;
}

bool ResizeGizmo::isOver(const Vector2& screenPosition) const {
    if (m_dragging) {
        return true;
    }
    return hitTest(screenPosition).hit;
}

bool ResizeGizmo::isDragging() const {
    return m_dragging;
}

void ResizeGizmo::draw(ImDrawList& drawList, const Vector2& mousePosition,
                       const std::string& label) const {
    if (!m_configured) {
        return;
    }

    const HitResult hover = m_dragging
        ? HitResult{true, m_dragHandleIndex, m_dragAxis, m_dragSign}
        : hitTest(mousePosition);

    GizmoView view;
    view.viewProjection = m_viewProjection;
    view.viewportOrigin = m_viewportOrigin;
    view.viewportSize = m_viewportSize;

    // 奥のハンドルから描き、手前の球を重ねる。
    int order[HANDLE_COUNT];
    float depths[HANDLE_COUNT];
    for (int index = 0; index < HANDLE_COUNT; ++index) {
        order[index] = index;
        const ViewportGeometry::ProjectedPoint projected = ViewportGeometry::projectWorldToScreen(
            m_viewProjection, m_handles[index].worldPosition, m_viewportOrigin, m_viewportSize);
        depths[index] = projected.depth;
    }
    std::sort(order, order + HANDLE_COUNT, [&depths](int a, int b) {
        return depths[a] > depths[b];
    });

    for (int sorted = 0; sorted < HANDLE_COUNT; ++sorted) {
        const int index = order[sorted];
        const Handle& handle = m_handles[index];
        if (!handle.visible) {
            continue;
        }
        const bool highlighted = hover.hit && hover.handleIndex == index;
        GizmoDrawing::drawSphere(
            drawList,
            handle.screenPosition,
            m_handleRadiusPixels,
            GizmoDrawing::axisColor(handle.axis, highlighted),
            view);
    }

    if (!m_dragging || !hover.hit) {
        return;
    }
    const Handle& dragHandle = m_handles[hover.handleIndex];
    if (!dragHandle.visible) {
        return;
    }
    const Vector3 current = m_dragAxisOrigin + m_dragAxisDirection * m_dragResult.axisDelta;
    GizmoDrawing::drawDragGuide(
        drawList, view, m_dragAxisOrigin, current, GizmoDrawing::axisColor(dragHandle.axis, true));
    if (!label.empty()) {
        GizmoDrawing::drawLabel(drawList, view, dragHandle.screenPosition, label);
    }
}

Vector3 ResizeGizmo::axisDirectionForHandle(int axis) const {
    if (m_space == GizmoSpace::World) {
        return axisUnitVector(axis);
    }
    return m_worldRotation.rotate(axisUnitVector(axis));
}

Vector3 ResizeGizmo::grabSignsForDrag() const {
    Vector3 grabSigns;
    if (m_space == GizmoSpace::Local) {
        setAxisComponent(grabSigns, m_dragAxis, m_dragSign);
        return grabSigns;
    }
    setAxisComponent(grabSigns, m_dragLocalAxis, m_dragSign * m_dragLocalSign);
    return grabSigns;
}

bool ResizeGizmo::beginDrag(
    const Vector2& screenPosition,
    const ViewportGeometry::Ray& startRay) {
    if (m_dragging) {
        RCBN_WARN("ResizeGizmo::beginDrag: a drag is already active");
        return false;
    }
    if (!m_configured) {
        RCBN_WARN("ResizeGizmo::beginDrag: gizmo is not configured");
        return false;
    }
    if (!isFiniteVector(startRay.origin) || !isFiniteVector(startRay.direction)) {
        RCBN_WARN("ResizeGizmo::beginDrag: start ray is non-finite");
        return false;
    }
    if (startRay.direction.length() < AXIS_EPSILON) {
        RCBN_WARN("ResizeGizmo::beginDrag: start ray direction is degenerate");
        return false;
    }

    const HitResult hit = hitTest(screenPosition);
    if (!hit.hit) {
        return false;
    }
    if (!isAxisIndex(hit.axis) || !isFaceSign(hit.sign)) {
        RCBN_WARN("ResizeGizmo::beginDrag: hit handle axis or sign is invalid");
        return false;
    }

    const Handle& handle = m_handles[hit.handleIndex];
    const Vector3 axisDirection = axisDirectionForHandle(hit.axis);
    if (!isFiniteVector(axisDirection) || axisDirection.length() < AXIS_EPSILON) {
        RCBN_WARN("ResizeGizmo::beginDrag: drag axis direction is degenerate");
        return false;
    }

    int localAxis = hit.axis;
    float localSign = hit.sign;
    if (m_space == GizmoSpace::World) {
        const ViewportGeometry::LocalAxisMapping mapping =
            ViewportGeometry::mapWorldAxisToLocalAxis(m_worldRotation, hit.axis);
        if (!mapping.valid) {
            RCBN_WARN("ResizeGizmo::beginDrag: world axis mapping failed");
            return false;
        }
        localAxis = mapping.localAxis;
        localSign = mapping.localSign;
    }

    m_dragging = true;
    m_dragHandleIndex = hit.handleIndex;
    m_dragAxis = hit.axis;
    m_dragSign = hit.sign;
    m_dragLocalAxis = localAxis;
    m_dragLocalSign = localSign;
    m_dragAxisOrigin = handle.worldPosition;
    m_dragAxisDirection = axisDirection;
    m_dragStartRay = startRay;
    m_dragStartAabb = m_aabb;
    m_dragStartAabbAxisLength = 0.0f;
    if (m_space == GizmoSpace::World && m_aabb.valid) {
        m_dragStartAabbAxisLength =
            axisComponent(m_aabb.maximum, hit.axis) - axisComponent(m_aabb.minimum, hit.axis);
        if (!std::isfinite(m_dragStartAabbAxisLength) || m_dragStartAabbAxisLength <= 0.0f) {
            RCBN_WARN("ResizeGizmo::beginDrag: start AABB axis length is invalid");
            resetDrag();
            return false;
        }
    }

    m_dragResult = DragResult();
    m_dragResult.active = true;
    m_dragResult.valid = true;
    m_dragResult.space = m_space;
    m_dragResult.axis = m_dragAxis;
    m_dragResult.sign = m_dragSign;
    m_dragResult.localAxis = m_dragLocalAxis;
    m_dragResult.localSign = m_dragLocalSign;
    m_dragResult.grabSigns = grabSignsForDrag();
    return true;
}

ResizeGizmo::DragResult ResizeGizmo::updateDrag(const ViewportGeometry::Ray& currentRay) {
    if (!m_dragging) {
        RCBN_WARN("ResizeGizmo::updateDrag: no drag is active");
        return DragResult();
    }
    if (!isFiniteVector(currentRay.origin) || !isFiniteVector(currentRay.direction)) {
        RCBN_WARN("ResizeGizmo::updateDrag: current ray is non-finite");
        m_dragResult.valid = false;
        return m_dragResult;
    }

    const ViewportGeometry::AxisDragAmount amount = ViewportGeometry::axisDragAmount(
        m_dragStartRay,
        currentRay,
        m_dragAxisOrigin,
        m_dragAxisDirection);
    if (!amount.valid) {
        // レイがドラッグ平面に当たらないフレームは、直前の有効な結果を保つ。
        return m_dragResult;
    }

    m_dragResult.active = true;
    m_dragResult.valid = true;
    m_dragResult.space = m_space;
    m_dragResult.axis = m_dragAxis;
    m_dragResult.sign = m_dragSign;
    m_dragResult.axisDelta = amount.amount;
    m_dragResult.sizeDelta = amount.amount * m_dragSign;
    m_dragResult.localAxis = m_dragLocalAxis;
    m_dragResult.localSign = m_dragLocalSign;
    m_dragResult.grabSigns = grabSignsForDrag();
    return m_dragResult;
}

ResizeGizmo::DragResult ResizeGizmo::dragResult() const {
    return m_dragResult;
}

void ResizeGizmo::endDrag() {
    resetDrag();
}

const ViewportGeometry::WorldAabb& ResizeGizmo::startAabb() const {
    return m_dragStartAabb;
}

float ResizeGizmo::startAabbAxisLength() const {
    return m_dragStartAabbAxisLength;
}

void ResizeGizmo::resetDrag() {
    m_dragging = false;
    m_dragHandleIndex = -1;
    m_dragAxis = 0;
    m_dragSign = 1.0f;
    m_dragLocalAxis = 0;
    m_dragLocalSign = 1.0f;
    m_dragAxisOrigin = Vector3();
    m_dragAxisDirection = Vector3();
    m_dragStartRay = ViewportGeometry::Ray();
    m_dragStartAabb = ViewportGeometry::WorldAabb();
    m_dragStartAabbAxisLength = 0.0f;
    m_dragResult = DragResult();
}
