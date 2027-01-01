#include <Editor/ViewportGeometry.hpp>

#include <Instances/BaseCube.hpp>
#include <Instances/Spatial.hpp>
#include <Util/Logger.hpp>

#include <algorithm>
#include <cmath>

namespace ViewportGeometry {

namespace {

void collectBaseCubes(Instance& root, std::vector<BaseCube*>& cubes) {
    for (const auto& [_, child] : root.children) {
        if (!child) continue;
        if (auto* cube = dynamic_cast<BaseCube*>(child.get())) cubes.push_back(cube);
        collectBaseCubes(*child, cubes);
    }
}

constexpr float AXIS_EPSILON = 1e-8f;
constexpr float AXIS_TIE_EPSILON = 1e-5f;
constexpr float SIZE_DELTA_EPSILON = 1e-4f;

bool isFiniteVector(const Vector3& value) {
    return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
}

bool isAxisIndex(int axis) {
    return axis >= 0 && axis <= 2;
}

bool isFaceSign(float sign) {
    return sign == 1.0f || sign == -1.0f;
}

float axisComponent(const Vector3& value, int axis) {
    if (axis == 0) return value.x;
    if (axis == 1) return value.y;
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

Vector3 axisUnitVector(int axis) {
    if (axis == 0) return Vector3(1.0f, 0.0f, 0.0f);
    if (axis == 1) return Vector3(0.0f, 1.0f, 0.0f);
    return Vector3(0.0f, 0.0f, 1.0f);
}

bool isPositiveFiniteSize(const Vector3& size) {
    return isFiniteVector(size) && size.x > 0.0f && size.y > 0.0f && size.z > 0.0f;
}

bool intersectRayWithPlane(
    const Ray& ray,
    const Vector3& planePoint,
    const Vector3& planeNormal,
    Vector3& hit) {
    if (!isFiniteVector(ray.origin) || !isFiniteVector(ray.direction) ||
        !isFiniteVector(planePoint) || !isFiniteVector(planeNormal)) {
        RCBN_WARN("ViewportGeometry::intersectRayWithPlane: non-finite ray or plane");
        return false;
    }
    const float directionLength = ray.direction.length();
    if (directionLength < AXIS_EPSILON) {
        RCBN_WARN("ViewportGeometry::intersectRayWithPlane: ray direction is degenerate");
        return false;
    }
    const Vector3 direction = ray.direction / directionLength;
    const float denominator = Vector3::Dot(direction, planeNormal);
    // 平行 / カメラ後方は通常操作でも起こる — 警告なし
    if (std::abs(denominator) < AXIS_EPSILON) {
        return false;
    }
    const float distance = Vector3::Dot(planePoint - ray.origin, planeNormal) / denominator;
    if (!std::isfinite(distance) || distance < 0.0f) {
        return false;
    }
    hit = ray.origin + direction * distance;
    return isFiniteVector(hit);
}

} // namespace

bool containsScreenPoint(
    const Vector2& origin,
    const Vector2& size,
    const Vector2& point) {
    if (!std::isfinite(origin.x) || !std::isfinite(origin.y) ||
        !std::isfinite(size.x) || !std::isfinite(size.y) ||
        !std::isfinite(point.x) || !std::isfinite(point.y) ||
        size.x <= 0.0f || size.y <= 0.0f) {
        return false;
    }
    return point.x >= origin.x && point.x < origin.x + size.x &&
           point.y >= origin.y && point.y < origin.y + size.y;
}

Vector3 worldToLocalPosition(const Vector3& worldPosition, const Spatial& spatial) {
    CFrame world = spatial.getWorldCFrame();
    world.Position = worldPosition;
    return spatial.getCoordinateParent()
        ? (spatial.getCoordinateParent()->getWorldCFrame().inverse() * world).Position
        : worldPosition;
}

Quaternion worldToLocalRotation(const Quaternion& worldRotation, const Spatial& spatial) {
    CFrame world(spatial.getWorldPosition(), worldRotation);
    return spatial.getCoordinateParent()
        ? (spatial.getCoordinateParent()->getWorldCFrame().inverse() * world).Rotation
        : worldRotation;
}

void applyEditorWorldCFrame(Spatial& spatial, const CFrame& worldCFrame) {
    CFrame normalizedWorld = worldCFrame;
    if (!normalizedWorld.Rotation.tryNormalize()) return;

    CFrame local = normalizedWorld;
    if (auto* parent = spatial.getCoordinateParent())
        local = parent->getWorldCFrame().inverse() * normalizedWorld;

    if (spatial.IsA("BaseCube")) {
        auto& cube = static_cast<BaseCube&>(spatial);
        cube.teleportTo(local.Position);
        cube.setRotation(local.Rotation);
        return;
    }
    if (spatial.IsA("Model")) {
        spatial.commitCFrame(local, Spatial::SpatialUpdateOrigin::Editor);
        std::vector<BaseCube*> cubes;
        collectBaseCubes(spatial, cubes);
        for (BaseCube* cube : cubes) cube->teleportTo(cube->getPosition());
        return;
    }
    spatial.setWorldCFrame(normalizedWorld);
}

void applyEditorLocalCFrame(Spatial& spatial, const CFrame& localCFrame) {
    CFrame normalizedLocal = localCFrame;
    if (!normalizedLocal.Rotation.tryNormalize()) return;
    const CFrame world = spatial.getCoordinateParent()
        ? spatial.getCoordinateParent()->getWorldCFrame() * normalizedLocal
        : normalizedLocal;
    applyEditorWorldCFrame(spatial, world);
}

Ray makeScreenRay(
    const Vector3& cameraPosition,
    const Vector3& cameraForward,
    const Vector3& cameraRight,
    const Vector3& cameraUp,
    const Vector2& screenPosition,
    const Vector2& viewportSize) {
    const float ndcX = (screenPosition.x / viewportSize.x) * 2.0f - 1.0f;
    const float ndcY = 1.0f - (screenPosition.y / viewportSize.y) * 2.0f;
    const float aspect = (viewportSize.x > 0.0f && viewportSize.y > 0.0f)
        ? viewportSize.x / viewportSize.y
        : 1.0f;
    const float tanHalfFov = std::tan(45.0f * (3.14159265f / 180.0f) * 0.5f);

    Ray ray;
    ray.origin = cameraPosition;
    ray.direction = (cameraForward
        + cameraRight * (ndcX * aspect * tanHalfFov)
        + cameraUp * (ndcY * tanHalfFov)).normalize();
    return ray;
}

ObbRayHit raycastObb(const Ray& ray, const CFrame& worldCFrame, const Vector3& size) {
    const Quaternion inverseRotation = worldCFrame.Rotation.conjugate();
    const Vector3 localOrigin = inverseRotation.rotate(ray.origin - worldCFrame.Position);
    const Vector3 localDirection = inverseRotation.rotate(ray.direction);
    const float boundsMin[3] = { -size.x * 0.5f, -size.y * 0.5f, -size.z * 0.5f };
    const float boundsMax[3] = {  size.x * 0.5f,  size.y * 0.5f,  size.z * 0.5f };
    const float direction[3] = { localDirection.x, localDirection.y, localDirection.z };
    const float origin[3] = { localOrigin.x, localOrigin.y, localOrigin.z };

    float minimumDistance = -1e30f;
    float maximumDistance = 1e30f;
    int axis = 1;
    float sign = 1.0f;

    for (int i = 0; i < 3; ++i) {
        if (std::abs(direction[i]) < 1e-8f) {
            if (origin[i] < boundsMin[i] || origin[i] > boundsMax[i]) {
                return {};
            }
        } else {
            float distance1 = (boundsMin[i] - origin[i]) / direction[i];
            float distance2 = (boundsMax[i] - origin[i]) / direction[i];
            const bool swapped = distance1 > distance2;
            if (swapped) {
                std::swap(distance1, distance2);
            }
            if (distance1 > minimumDistance) {
                minimumDistance = distance1;
                axis = i;
                sign = swapped ? 1.0f : -1.0f;
            }
            maximumDistance = (std::min)(maximumDistance, distance2);
            if (maximumDistance < minimumDistance) {
                return {};
            }
        }
    }

    if (maximumDistance < 0.0f) {
        return {};
    }

    ObbRayHit result;
    result.hit = true;
    result.distance = (minimumDistance >= 0.0f) ? minimumDistance : maximumDistance;
    result.axis = axis;
    result.sign = sign;
    return result;
}

float obbSupportRadius(
    const Quaternion& rotation,
    const Vector3& size,
    const Vector3& direction) {
    const Vector3 xAxis = rotation.rotate(Vector3(1.0f, 0.0f, 0.0f));
    const Vector3 yAxis = rotation.rotate(Vector3(0.0f, 1.0f, 0.0f));
    const Vector3 zAxis = rotation.rotate(Vector3(0.0f, 0.0f, 1.0f));
    return std::abs(Vector3::Dot(direction, xAxis)) * size.x * 0.5f
         + std::abs(Vector3::Dot(direction, yAxis)) * size.y * 0.5f
         + std::abs(Vector3::Dot(direction, zAxis)) * size.z * 0.5f;
}

bool obbIntersects(
    const Vector3& positionA,
    const Quaternion& rotationA,
    const Vector3& sizeA,
    const Vector3& positionB,
    const Quaternion& rotationB,
    const Vector3& sizeB) {
    Vector3 axesA[3] = {
        rotationA.rotate(Vector3(1.0f, 0.0f, 0.0f)),
        rotationA.rotate(Vector3(0.0f, 1.0f, 0.0f)),
        rotationA.rotate(Vector3(0.0f, 0.0f, 1.0f))
    };
    Vector3 axesB[3] = {
        rotationB.rotate(Vector3(1.0f, 0.0f, 0.0f)),
        rotationB.rotate(Vector3(0.0f, 1.0f, 0.0f)),
        rotationB.rotate(Vector3(0.0f, 0.0f, 1.0f))
    };
    const Vector3 centerDifference = positionB - positionA;

    for (int i = 0; i < 3; ++i) {
        if (std::abs(Vector3::Dot(axesA[i], centerDifference)) >=
            obbSupportRadius(rotationA, sizeA, axesA[i])
                + obbSupportRadius(rotationB, sizeB, axesA[i])) {
            return false;
        }
    }
    for (int i = 0; i < 3; ++i) {
        if (std::abs(Vector3::Dot(axesB[i], centerDifference)) >=
            obbSupportRadius(rotationA, sizeA, axesB[i])
                + obbSupportRadius(rotationB, sizeB, axesB[i])) {
            return false;
        }
    }

    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) {
            Vector3 axis = Vector3::Cross(axesA[i], axesB[j]);
            const float lengthSquared = Vector3::Dot(axis, axis);
            if (lengthSquared < 1e-6f) {
                continue;
            }
            axis = axis.normalize();
            if (std::abs(Vector3::Dot(axis, centerDifference)) >=
                obbSupportRadius(rotationA, sizeA, axis)
                    + obbSupportRadius(rotationB, sizeB, axis)) {
                return false;
            }
        }
    }
    return true;
}

ProjectedPoint projectWorldToScreen(
    const Matrix4& viewProjection,
    const Vector3& worldPosition,
    const Vector2& viewportOrigin,
    const Vector2& viewportSize) {
    const float* matrix = viewProjection.m;
    const float clipX = matrix[0] * worldPosition.x
        + matrix[4] * worldPosition.y
        + matrix[8] * worldPosition.z
        + matrix[12];
    const float clipY = matrix[1] * worldPosition.x
        + matrix[5] * worldPosition.y
        + matrix[9] * worldPosition.z
        + matrix[13];
    const float clipW = matrix[3] * worldPosition.x
        + matrix[7] * worldPosition.y
        + matrix[11] * worldPosition.z
        + matrix[15];

    ProjectedPoint result;
    result.visible = clipW > 0.0f;
    result.depth = clipW;
    if (!result.visible) {
        return result;
    }
    result.position.x = viewportOrigin.x
        + (clipX / clipW + 1.0f) * 0.5f * viewportSize.x;
    result.position.y = viewportOrigin.y
        + (1.0f - clipY / clipW) * 0.5f * viewportSize.y;
    return result;
}

void accumulateWorldAabb(
    WorldAabb& aabb,
    const CFrame& worldCFrame,
    const Vector3& size) {
    if (!aabb.valid) {
        aabb.minimum = Vector3(1e30f, 1e30f, 1e30f);
        aabb.maximum = Vector3(-1e30f, -1e30f, -1e30f);
    }

    const float halfX = size.x * 0.5f;
    const float halfY = size.y * 0.5f;
    const float halfZ = size.z * 0.5f;
    for (int cornerIndex = 0; cornerIndex < 8; ++cornerIndex) {
        const float localX = (cornerIndex & 1) ? halfX : -halfX;
        const float localY = (cornerIndex & 2) ? halfY : -halfY;
        const float localZ = (cornerIndex & 4) ? halfZ : -halfZ;
        const Vector3 worldCorner = worldCFrame.Position
            + worldCFrame.Rotation.rotate(Vector3(localX, localY, localZ));
        aabb.minimum.x = (std::min)(aabb.minimum.x, worldCorner.x);
        aabb.maximum.x = (std::max)(aabb.maximum.x, worldCorner.x);
        aabb.minimum.y = (std::min)(aabb.minimum.y, worldCorner.y);
        aabb.maximum.y = (std::max)(aabb.maximum.y, worldCorner.y);
        aabb.minimum.z = (std::min)(aabb.minimum.z, worldCorner.z);
        aabb.maximum.z = (std::max)(aabb.maximum.z, worldCorner.z);
    }
    aabb.valid = true;
}

Vector3 additiveResize(
    const Vector3& initialSize,
    const Vector3& gizmoScale,
    bool snapEnabled,
    float snapStep,
    float minimumSize) {
    const float initial[3] = { initialSize.x, initialSize.y, initialSize.z };
    const float scale[3] = { gizmoScale.x, gizmoScale.y, gizmoScale.z };
    float result[3] = { initialSize.x, initialSize.y, initialSize.z };
    for (int axis = 0; axis < 3; ++axis) {
        if (std::abs(scale[axis] - 1.0f) < 1e-4f) {
            continue;
        }
        result[axis] = (std::max)(initial[axis] + (scale[axis] - 1.0f), minimumSize);
        if (snapEnabled && snapStep > 1e-6f) {
            result[axis] = (std::max)(
                std::round(result[axis] / snapStep) * snapStep,
                minimumSize);
        }
    }
    return Vector3(result[0], result[1], result[2]);
}

float snapScaleFactor(float factor, bool snapEnabled, float snapStep) {
    if (!snapEnabled || snapStep <= 1e-6f) return factor;
    return 1.0f + std::round((factor - 1.0f) / snapStep) * snapStep;
}

Vector3 effectiveGroupScaleFactors(const std::vector<Vector3>& initialSizes,
                                   const Vector3& rawFactors,
                                   bool snapEnabled, float snapStep,
                                   float minimumSize) {
    Vector3 result(
        snapScaleFactor(rawFactors.x, snapEnabled, snapStep),
        snapScaleFactor(rawFactors.y, snapEnabled, snapStep),
        snapScaleFactor(rawFactors.z, snapEnabled, snapStep));
    // One common lower bound per axis keeps every selected Cube above the
    // minimum while preserving a uniform handle's common scalar factor.
    Vector3 lower(0.0f, 0.0f, 0.0f);
    for (const Vector3& size : initialSizes) {
        if (size.x > 1e-6f) lower.x = (std::max)(lower.x, minimumSize / size.x);
        if (size.y > 1e-6f) lower.y = (std::max)(lower.y, minimumSize / size.y);
        if (size.z > 1e-6f) lower.z = (std::max)(lower.z, minimumSize / size.z);
    }
    const bool uniform = std::abs(rawFactors.x - rawFactors.y) < 1e-5f &&
                         std::abs(rawFactors.x - rawFactors.z) < 1e-5f;
    if (uniform) {
        const float commonLower = (std::max)({lower.x, lower.y, lower.z});
        const float common = (std::max)(result.x, commonLower);
        result = Vector3(common, common, common);
        return result;
    }
    result.x = (std::max)(result.x, lower.x);
    result.y = (std::max)(result.y, lower.y);
    result.z = (std::max)(result.z, lower.z);
    return result;
}

Vector3 groupScaleSize(const Vector3& initialSize, const Vector3& factors,
                       bool snapEnabled, float snapStep, float minimumSize) {
    const float values[3] = {initialSize.x, initialSize.y, initialSize.z};
    const float scale[3] = {factors.x, factors.y, factors.z};
    float result[3] = {};
    for (int axis = 0; axis < 3; ++axis) {
        const float f = snapScaleFactor(scale[axis], snapEnabled, snapStep);
        result[axis] = (std::max)(minimumSize, values[axis] * f);
    }
    return Vector3(result[0], result[1], result[2]);
}

Vector3 groupScalePosition(const Vector3& initialWorldPosition,
                           const Vector3& pivot,
                           const Vector3& effectiveFactors) {
    return pivot + Vector3(
        (initialWorldPosition.x - pivot.x) * effectiveFactors.x,
        (initialWorldPosition.y - pivot.y) * effectiveFactors.y,
        (initialWorldPosition.z - pivot.z) * effectiveFactors.z);
}

Vector3 fixedFaceResizeOrigin(
    const Vector3& initialOrigin,
    const Quaternion& worldRotation,
    const Vector3& initialSize,
    const Vector3& newSize,
    const Vector3& grabSigns,
    const Vector3& localCenterFactor) {
    const Vector3 centerBefore = initialOrigin + worldRotation.rotate(Vector3(
        initialSize.x * localCenterFactor.x,
        initialSize.y * localCenterFactor.y,
        initialSize.z * localCenterFactor.z));
    const Vector3 deltaSize = newSize - initialSize;
    const Vector3 centerAfter = centerBefore + worldRotation.rotate(Vector3(
        deltaSize.x * grabSigns.x,
        deltaSize.y * grabSigns.y,
        deltaSize.z * grabSigns.z)) * 0.5f;
    return centerAfter - worldRotation.rotate(Vector3(
        newSize.x * localCenterFactor.x,
        newSize.y * localCenterFactor.y,
        newSize.z * localCenterFactor.z));
}

FaceHandlePosition localFaceHandlePosition(
    const Vector3& origin,
    const Quaternion& worldRotation,
    const Vector3& size,
    int axis,
    float sign,
    const Vector3& localCenterFactor) {
    FaceHandlePosition result;
    if (!isFiniteVector(origin) || !isFiniteVector(localCenterFactor)) {
        RCBN_WARN("ViewportGeometry::localFaceHandlePosition: non-finite origin or localCenterFactor");
        return result;
    }
    if (!worldRotation.isNormalized()) {
        RCBN_WARN("ViewportGeometry::localFaceHandlePosition: world rotation is not normalized");
        return result;
    }
    if (!isPositiveFiniteSize(size)) {
        RCBN_WARN("ViewportGeometry::localFaceHandlePosition: size must be finite and positive");
        return result;
    }
    if (!isAxisIndex(axis)) {
        RCBN_WARN("ViewportGeometry::localFaceHandlePosition: axis must be 0, 1, or 2");
        return result;
    }
    if (!isFaceSign(sign)) {
        RCBN_WARN("ViewportGeometry::localFaceHandlePosition: sign must be +1 or -1");
        return result;
    }

    const Vector3 center = origin + worldRotation.rotate(Vector3(
        size.x * localCenterFactor.x,
        size.y * localCenterFactor.y,
        size.z * localCenterFactor.z));
    Vector3 localOffset;
    setAxisComponent(localOffset, axis, sign * axisComponent(size, axis) * 0.5f);
    result.position = center + worldRotation.rotate(localOffset);
    result.valid = isFiniteVector(result.position);
    if (!result.valid) {
        RCBN_WARN("ViewportGeometry::localFaceHandlePosition: computed a non-finite handle position");
    }
    return result;
}

FaceHandlePosition worldAabbFaceHandlePosition(
    const WorldAabb& aabb,
    int axis,
    float sign) {
    FaceHandlePosition result;
    if (!aabb.valid) {
        RCBN_WARN("ViewportGeometry::worldAabbFaceHandlePosition: AABB is invalid");
        return result;
    }
    if (!isFiniteVector(aabb.minimum) || !isFiniteVector(aabb.maximum)) {
        RCBN_WARN("ViewportGeometry::worldAabbFaceHandlePosition: AABB bounds are non-finite");
        return result;
    }
    if (aabb.minimum.x > aabb.maximum.x ||
        aabb.minimum.y > aabb.maximum.y ||
        aabb.minimum.z > aabb.maximum.z) {
        RCBN_WARN("ViewportGeometry::worldAabbFaceHandlePosition: AABB minimum exceeds maximum");
        return result;
    }
    if (!isAxisIndex(axis)) {
        RCBN_WARN("ViewportGeometry::worldAabbFaceHandlePosition: axis must be 0, 1, or 2");
        return result;
    }
    if (!isFaceSign(sign)) {
        RCBN_WARN("ViewportGeometry::worldAabbFaceHandlePosition: sign must be +1 or -1");
        return result;
    }

    result.position = (aabb.minimum + aabb.maximum) * 0.5f;
    const float face = (sign > 0.0f)
        ? axisComponent(aabb.maximum, axis)
        : axisComponent(aabb.minimum, axis);
    setAxisComponent(result.position, axis, face);
    result.valid = isFiniteVector(result.position);
    if (!result.valid) {
        RCBN_WARN("ViewportGeometry::worldAabbFaceHandlePosition: computed a non-finite handle position");
    }
    return result;
}

AxisDragAmount axisDragAmount(
    const Ray& startRay,
    const Ray& currentRay,
    const Vector3& axisOrigin,
    const Vector3& axisDirection) {
    AxisDragAmount result;
    if (!isFiniteVector(axisOrigin) || !isFiniteVector(axisDirection)) {
        RCBN_WARN("ViewportGeometry::axisDragAmount: non-finite axis origin or direction");
        return result;
    }
    const float axisLength = axisDirection.length();
    if (axisLength < AXIS_EPSILON) {
        RCBN_WARN("ViewportGeometry::axisDragAmount: axis direction is degenerate");
        return result;
    }
    if (!isFiniteVector(startRay.direction) || startRay.direction.length() < AXIS_EPSILON) {
        RCBN_WARN("ViewportGeometry::axisDragAmount: start ray direction is degenerate");
        return result;
    }

    const Vector3 axis = axisDirection / axisLength;
    const Vector3 view = startRay.direction.normalize();
    const Vector3 planeNormalUnnormalized = view - axis * Vector3::Dot(view, axis);
    const float planeNormalLength = planeNormalUnnormalized.length();
    if (planeNormalLength < AXIS_EPSILON) {
        RCBN_WARN("ViewportGeometry::axisDragAmount: start ray looks along the drag axis");
        return result;
    }
    const Vector3 planeNormal = planeNormalUnnormalized / planeNormalLength;

    Vector3 startHit;
    Vector3 currentHit;
    if (!intersectRayWithPlane(startRay, axisOrigin, planeNormal, startHit)) {
        return result;
    }
    if (!intersectRayWithPlane(currentRay, axisOrigin, planeNormal, currentHit)) {
        return result;
    }

    result.amount = Vector3::Dot(currentHit - startHit, axis);
    result.valid = std::isfinite(result.amount);
    if (!result.valid) {
        RCBN_WARN("ViewportGeometry::axisDragAmount: computed a non-finite drag amount");
    }
    return result;
}

LocalAxisMapping mapWorldAxisToLocalAxis(
    const Quaternion& worldRotation,
    int worldAxis) {
    LocalAxisMapping result;
    if (!worldRotation.isNormalized()) {
        RCBN_WARN("ViewportGeometry::mapWorldAxisToLocalAxis: world rotation is not normalized");
        return result;
    }
    if (!isAxisIndex(worldAxis)) {
        RCBN_WARN("ViewportGeometry::mapWorldAxisToLocalAxis: world axis must be 0, 1, or 2");
        return result;
    }

    const Vector3 worldDirection = axisUnitVector(worldAxis);
    int bestAxis = 0;
    float bestScore = -1.0f;
    float bestDot = 0.0f;
    for (int localAxis = 0; localAxis < 3; ++localAxis) {
        const Vector3 localDirection = worldRotation.rotate(axisUnitVector(localAxis));
        const float alignment = Vector3::Dot(localDirection, worldDirection);
        const float score = std::abs(alignment);
        if (score > bestScore + AXIS_TIE_EPSILON) {
            bestAxis = localAxis;
            bestScore = score;
            bestDot = alignment;
        }
    }

    result.localAxis = bestAxis;
    result.localSign = (bestDot >= 0.0f) ? 1.0f : -1.0f;
    result.valid = true;
    return result;
}

Vector3 additiveAxisResize(
    const Vector3& initialSize,
    int axis,
    float sizeDelta,
    bool snapEnabled,
    float snapStep,
    float minimumSize) {
    if (!isFiniteVector(initialSize) || !std::isfinite(sizeDelta) ||
        !std::isfinite(minimumSize) || minimumSize <= 0.0f) {
        RCBN_WARN("ViewportGeometry::additiveAxisResize: non-finite size, delta, or minimum");
        return initialSize;
    }
    if (!isAxisIndex(axis)) {
        RCBN_WARN("ViewportGeometry::additiveAxisResize: axis must be 0, 1, or 2");
        return initialSize;
    }
    if (std::abs(sizeDelta) < SIZE_DELTA_EPSILON) {
        return initialSize;
    }

    Vector3 result = initialSize;
    float resized = (std::max)(axisComponent(initialSize, axis) + sizeDelta, minimumSize);
    if (snapEnabled && snapStep > 1e-6f) {
        resized = (std::max)(std::round(resized / snapStep) * snapStep, minimumSize);
    }
    setAxisComponent(result, axis, resized);
    return result;
}

// ---- 移動・回転ギズモ用 ----

PlaneDragDelta planeDragDelta(
    const Ray& startRay,
    const Ray& currentRay,
    const Vector3& planePoint,
    const Vector3& planeNormal) {
    PlaneDragDelta result;
    if (!isFiniteVector(planePoint) || !isFiniteVector(planeNormal)) {
        RCBN_WARN("ViewportGeometry::planeDragDelta: non-finite plane point or normal");
        return result;
    }
    const float normalLength = planeNormal.length();
    if (normalLength < AXIS_EPSILON) {
        RCBN_WARN("ViewportGeometry::planeDragDelta: plane normal is degenerate");
        return result;
    }
    Vector3 startHit, currentHit;
    if (!intersectRayWithPlane(startRay, planePoint, planeNormal, startHit)) {
        return result;
    }
    if (!intersectRayWithPlane(currentRay, planePoint, planeNormal, currentHit)) {
        return result;
    }
    result.delta = currentHit - startHit;
    result.valid = isFiniteVector(result.delta);
    if (!result.valid) {
        RCBN_WARN("ViewportGeometry::planeDragDelta: computed a non-finite delta");
    }
    return result;
}

RingAngle ringSignedAngle(
    const Ray& currentRay,
    const Vector3& ringCenter,
    const Vector3& ringAxis,
    const Vector3& referenceDir) {
    RingAngle result;
    if (!isFiniteVector(ringCenter) || !isFiniteVector(ringAxis) || !isFiniteVector(referenceDir)) {
        RCBN_WARN("ViewportGeometry::ringSignedAngle: non-finite inputs");
        return result;
    }
    const float axisLen = ringAxis.length();
    if (axisLen < AXIS_EPSILON) {
        RCBN_WARN("ViewportGeometry::ringSignedAngle: ring axis is degenerate");
        return result;
    }
    const Vector3 axis = ringAxis / axisLen;

    Vector3 hitPoint;
    if (!intersectRayWithPlane(currentRay, ringCenter, axis, hitPoint)) {
        return result;
    }
    Vector3 radial = hitPoint - ringCenter;
    // 軸方向成分を除去
    radial = radial - axis * Vector3::Dot(radial, axis);
    const float radialLen = radial.length();
    if (radialLen < AXIS_EPSILON) {
        return result;
    }
    const Vector3 radialDir = radial / radialLen;

    const float refLen = referenceDir.length();
    if (refLen < AXIS_EPSILON) {
        RCBN_WARN("ViewportGeometry::ringSignedAngle: referenceDir is degenerate");
        return result;
    }
    const Vector3 ref = referenceDir / refLen;

    float cosAngle = std::clamp(Vector3::Dot(ref, radialDir), -1.0f, 1.0f);
    float angleRad = std::acos(cosAngle);

    // 符号: 軸の右手系が正（ref × radialDir の軸方向成分で判定）
    Vector3 cross = Vector3::Cross(ref, radialDir);
    if (Vector3::Dot(cross, axis) < 0.0f) {
        angleRad = -angleRad;
    }

    result.angleDegrees = angleRad * 180.0f / 3.14159265f;
    result.valid = std::isfinite(result.angleDegrees);
    if (!result.valid) {
        RCBN_WARN("ViewportGeometry::ringSignedAngle: computed a non-finite angle");
    }
    return result;
}

float gizmoWorldLength(float gizmoSize, float clipW, const Vector2& viewportSize) {
    // FOV 45度 → tan(22.5°) = sqrt(2) - 1
    constexpr float TAN_HALF_FOV = 0.41421356f;
    if (!std::isfinite(gizmoSize) || gizmoSize <= 0.0f) {
        RCBN_WARN("ViewportGeometry::gizmoWorldLength: gizmoSize must be finite and positive");
        return 0.0f;
    }
    if (!std::isfinite(viewportSize.x) || !std::isfinite(viewportSize.y) ||
        viewportSize.x <= 0.0f || viewportSize.y <= 0.0f) {
        RCBN_WARN("ViewportGeometry::gizmoWorldLength: viewport size must be finite and positive");
        return 0.0f;
    }
    // カメラ後方や非有限の深度は、中心が画面に出ない通常の状況。呼び出し側が非表示にする。
    if (!std::isfinite(clipW) || clipW <= 0.0f) {
        return 0.0f;
    }
    const float longSide = (std::max)(viewportSize.x, viewportSize.y);
    return longSide * gizmoSize * clipW * TAN_HALF_FOV / viewportSize.y;
}

} // namespace ViewportGeometry
