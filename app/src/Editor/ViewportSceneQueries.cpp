#include <Editor/ViewportSceneQueries.hpp>

#include <Core/BaseCubeBvh.hpp>
#include <Instances/BaseCube.hpp>
#include <Instances/Instance.hpp>
#include <Instances/Model.hpp>
#include <Instances/Spatial.hpp>
#include <Instances/Skybox.hpp>
#include <Instances/Workspace.hpp>

#include <Util/Logger.hpp>

#include <algorithm>
#include <cmath>

namespace ViewportSceneQueries {
namespace {

// cubeがexclude自身またはその子孫か。
bool isInSubtree(const Instance* cube, const Instance* exclude) {
    for (const Instance* node = cube; node;) {
        if (node == exclude) return true;
        auto parent = node->Parent.lock();
        node = parent.get();
    }
    return false;
}

void findPickerTargetRecursive(
    Instance* instance,
    const ViewportGeometry::Ray& ray,
    PickerTargetType targetType,
    float& nearestDistance,
    PickerRayHit& nearest) {
    if (!instance) {
        return;
    }

    const bool targetMatches = targetType == PickerTargetType::Attachment
        ? instance->IsA("Attachment")
        : instance->IsA("BaseCube");
    if (targetMatches) {
        auto* spatial = static_cast<Spatial*>(instance);
        const Vector3 hitSize = targetType == PickerTargetType::Attachment
            ? Vector3(0.5f, 0.5f, 0.5f)
            : spatial->Size;
        const ViewportGeometry::ObbRayHit hit = ViewportGeometry::raycastObb(
            ray,
            spatial->getWorldCFrame(),
            hitSize);
        if (hit.hit && hit.distance < nearestDistance) {
            nearestDistance = hit.distance;
            nearest.hit = true;
            nearest.target = instance;
            nearest.distance = hit.distance;
        }
    }

    for (auto const& [_, child] : instance->getChildren()) {
        findPickerTargetRecursive(child.get(), ray, targetType, nearestDistance, nearest);
    }
}

void collectBoxSelectableCubesRecursive(
    Instance* instance,
    const Matrix4& viewProjection,
    const Vector2& viewportOrigin,
    const Vector2& viewportSize,
    const Vector2& selectionMinimum,
    const Vector2& selectionMaximum,
    std::vector<Instance*>& result) {
    if (!instance) {
        return;
    }
    if (instance->getClassName() == "Skybox") {
        return;
    }

    if (instance->IsA("BaseCube")) {
        auto* cube = static_cast<BaseCube*>(instance);
        if (cube->Locked) {
            return;
        }

        const ViewportGeometry::ProjectedPoint projected =
            ViewportGeometry::projectWorldToScreen(
                viewProjection,
                cube->getWorldPosition(),
                viewportOrigin,
                viewportSize);
        if (projected.visible
            && projected.position.x >= selectionMinimum.x
            && projected.position.x <= selectionMaximum.x
            && projected.position.y >= selectionMinimum.y
            && projected.position.y <= selectionMaximum.y) {
            result.push_back(instance);
        }
    }

    for (auto const& [_, child] : instance->getChildren()) {
        collectBoxSelectableCubesRecursive(
            child.get(),
            viewProjection,
            viewportOrigin,
            viewportSize,
            selectionMinimum,
            selectionMaximum,
            result);
    }
}

void accumulateDescendantWorldAabbRecursive(
    Instance* instance,
    ViewportGeometry::WorldAabb& aabb) {
    if (!instance) {
        return;
    }
    if (instance->IsA("BaseCube")) {
        auto* spatial = static_cast<Spatial*>(instance);
        ViewportGeometry::accumulateWorldAabb(aabb, spatial->getWorldCFrame(), spatial->Size);
    }
    for (auto const& [_, child] : instance->getChildren()) {
        accumulateDescendantWorldAabbRecursive(child.get(), aabb);
    }
}

void collectHighlightBaseCubesRecursive(
    Instance* instance,
    std::vector<BaseCube*>& result) {
    if (!instance) {
        return;
    }
    if (instance->IsA("BaseCube")) {
        result.push_back(static_cast<BaseCube*>(instance));
    }
    for (auto const& [_, child] : instance->getChildren()) {
        collectHighlightBaseCubesRecursive(child.get(), result);
    }
}

constexpr float COLLISION_FIT_CENTER_EPSILON = 1e-6f;
constexpr float DEFAULT_COLLISION_FIT_PASS_STUDS = 1.0f;

float validatedPassStuds(float passStuds) {
    if (!std::isfinite(passStuds) || passStuds < 0.0f) {
        RCBN_WARN("ViewportSceneQueries: invalid collision fit pass distance "
                  << passStuds << "; using " << DEFAULT_COLLISION_FIT_PASS_STUDS);
        return DEFAULT_COLLISION_FIT_PASS_STUDS;
    }
    return passStuds;
}

float resolveHeldAxisPosition(
    float requested,
    float current,
    float obstacleCenter,
    float contactDistance,
    float passStuds)
{
    float nearSign = 0.0f;
    if (current > obstacleCenter + COLLISION_FIT_CENTER_EPSILON) {
        nearSign = 1.0f;
    }
    else if (current < obstacleCenter - COLLISION_FIT_CENTER_EPSILON) {
        nearSign = -1.0f;
    }
    else if (requested > obstacleCenter + COLLISION_FIT_CENTER_EPSILON) {
        nearSign = 1.0f;
    }
    else if (requested < obstacleCenter - COLLISION_FIT_CENTER_EPSILON) {
        nearSign = -1.0f;
    }
    else {
        RCBN_WARN("ViewportSceneQueries: collision fit current and requested positions "
                  "are both on the obstacle center " << obstacleCenter);
        nearSign = 1.0f;
    }

    const float nearContact = obstacleCenter + nearSign * contactDistance;
    const float farContact = obstacleCenter - nearSign * contactDistance;
    const float pushDistance = (nearContact - requested) * nearSign;
    const bool passedFarContact = (requested - farContact) * nearSign < 0.0f;
    if (pushDistance <= passStuds && !passedFarContact) {
        return nearContact;
    }
    return farContact;
}

void fitBoundsOnAxisRecursive(
    Instance* instance,
    Instance* movingRoot,
    const MovementBounds& movingBounds,
    const Vector3& axisDirection,
    int axis,
    float currentAxisPosition,
    float passStuds,
    float position[3]) {
    if (!instance || instance == movingRoot) {
        return;
    }
    if (instance->getClassName() == "Skybox") {
        return;
    }

    if (instance->IsA("BaseCube")) {
        auto* other = static_cast<BaseCube*>(instance);
        const Vector3 otherWorldPosition = other->getWorldPosition();
        const Quaternion otherRotation = other->getWorldCFrame().Rotation;
        const float otherPosition[3] = {
            otherWorldPosition.x,
            otherWorldPosition.y,
            otherWorldPosition.z
        };
        if (ViewportGeometry::obbIntersects(
                Vector3(position[0], position[1], position[2]),
                movingBounds.rotation,
                movingBounds.size,
                otherWorldPosition,
                otherRotation,
                other->Size)) {
            const float contactDistance =
                ViewportGeometry::obbSupportRadius(
                    movingBounds.rotation, movingBounds.size, axisDirection)
                + ViewportGeometry::obbSupportRadius(
                    otherRotation, other->Size, axisDirection);
            const float overlap = contactDistance
                - std::abs(position[axis] - otherPosition[axis]);
            if (overlap > 0.0f) {
                position[axis] = resolveHeldAxisPosition(
                    position[axis],
                    currentAxisPosition,
                    otherPosition[axis],
                    contactDistance,
                    passStuds);
            }
        }
    }

    for (auto const& [_, child] : instance->getChildren()) {
        fitBoundsOnAxisRecursive(
            child.get(),
            movingRoot,
            movingBounds,
            axisDirection,
            axis,
            currentAxisPosition,
            passStuds,
            position);
    }
}

void fitBoundsCollisionRecursive(
    Instance* instance,
    Instance* movingRoot,
    const MovementBounds& movingBounds,
    const Vector3& currentCenter,
    float passStuds,
    Vector3& position) {
    if (!instance || instance == movingRoot) {
        return;
    }
    if (instance->getClassName() == "Skybox") {
        return;
    }

    if (instance->IsA("BaseCube")) {
        auto* other = static_cast<BaseCube*>(instance);
        const Vector3 otherWorldPosition = other->getWorldPosition();
        const Quaternion otherRotation = other->getWorldCFrame().Rotation;
        if (ViewportGeometry::obbIntersects(
                position,
                movingBounds.rotation,
                movingBounds.size,
                otherWorldPosition,
                otherRotation,
                other->Size)) {
            const float contactX = ViewportGeometry::obbSupportRadius(
                    movingBounds.rotation, movingBounds.size, Vector3(1.0f, 0.0f, 0.0f))
                + ViewportGeometry::obbSupportRadius(
                    otherRotation, other->Size, Vector3(1.0f, 0.0f, 0.0f));
            const float contactY = ViewportGeometry::obbSupportRadius(
                    movingBounds.rotation, movingBounds.size, Vector3(0.0f, 1.0f, 0.0f))
                + ViewportGeometry::obbSupportRadius(
                    otherRotation, other->Size, Vector3(0.0f, 1.0f, 0.0f));
            const float contactZ = ViewportGeometry::obbSupportRadius(
                    movingBounds.rotation, movingBounds.size, Vector3(0.0f, 0.0f, 1.0f))
                + ViewportGeometry::obbSupportRadius(
                    otherRotation, other->Size, Vector3(0.0f, 0.0f, 1.0f));
            const float overlapX = contactX - std::abs(position.x - otherWorldPosition.x);
            const float overlapY = contactY - std::abs(position.y - otherWorldPosition.y);
            const float overlapZ = contactZ - std::abs(position.z - otherWorldPosition.z);
            if (overlapX > 0.0f && overlapY > 0.0f && overlapZ > 0.0f) {
                if (overlapX <= overlapY && overlapX <= overlapZ) {
                    position.x = resolveHeldAxisPosition(
                        position.x,
                        currentCenter.x,
                        otherWorldPosition.x,
                        contactX,
                        passStuds);
                }
                else if (overlapY <= overlapX && overlapY <= overlapZ) {
                    position.y = resolveHeldAxisPosition(
                        position.y,
                        currentCenter.y,
                        otherWorldPosition.y,
                        contactY,
                        passStuds);
                }
                else {
                    position.z = resolveHeldAxisPosition(
                        position.z,
                        currentCenter.z,
                        otherWorldPosition.z,
                        contactZ,
                        passStuds);
                }
            }
        }
    }

    for (auto const& [_, child] : instance->getChildren()) {
        fitBoundsCollisionRecursive(
            child.get(),
            movingRoot,
            movingBounds,
            currentCenter,
            passStuds,
            position);
    }
}

} // namespace

bool isLockedBaseCube(Instance* instance) {
    return instance && instance->IsA("BaseCube")
        && static_cast<BaseCube*>(instance)->Locked;
}

BaseCubeRayHit findNearestBaseCube(
    Workspace& workspace,
    const ViewportGeometry::Ray& ray,
    Instance* exclude) {
    BaseCubeRayHit result;
    float nearestDistance = 1e30f;
    std::uint32_t nearestOrder = 0;

    // 厳密な判定。BVH経路と線形経路で共通。同距離のときは登録順(order)が早い方を採り、
    // 従来の線形走査と同じ結果にする。
    auto test = [&](BaseCube* cube, std::uint32_t order, float& best) {
        if (exclude && isInSubtree(cube, exclude)) return;
        const ViewportGeometry::ObbRayHit hit = ViewportGeometry::raycastObb(
            ray, cube->getWorldCFrame(), cube->Size);
        if (!hit.hit) return;
        if (hit.distance < best || (hit.distance == best && result.hit && order < nearestOrder)) {
            best = hit.distance;
            nearestOrder = order;
            result.hit = true;
            result.cube = cube;
            result.obb = hit;
        }
    };

    // 動いていないシーンでは境界階層で候補を絞る。動いている間(Playの物理、ギズモの
    // ドラッグなど)は構築せず、従来どおりの線形走査にフォールバックする。
    BaseCubeBvh& bvh = workspace.getPickBvh();
    if (bvh.prepare(workspace)) {
        bvh.traverseRay(ray.origin, ray.direction, nearestDistance, test);
        return result;
    }

    // Workspaceが登録時に集めたBaseCubeの平坦なリストを使う(毎回の全ツリー走査と
    // クラス名の文字列比較を避ける)。Skyboxと、excludeの部分木は対象外。
    const auto& skyboxes = workspace.getRenderSkyboxes();
    std::uint32_t order = 0;
    for (BaseCube* cube : workspace.getRenderBaseCubes()) {
        const std::uint32_t cubeOrder = order++;
        if (!cube) continue;
        if (!skyboxes.empty() &&
            std::find(skyboxes.begin(), skyboxes.end(), cube) != skyboxes.end()) {
            continue;
        }
        test(cube, cubeOrder, nearestDistance);
    }
    return result;
}

SelectionRayHit findSelectionTarget(
    Workspace& workspace,
    const ViewportGeometry::Ray& ray) {
    const BaseCubeRayHit cubeHit = findNearestBaseCube(workspace, ray);
    SelectionRayHit result;
    if (!cubeHit.hit || !cubeHit.cube) {
        return result;
    }

    result.hit = true;
    result.cube = cubeHit.cube;
    result.obb = cubeHit.obb;
    result.locked = cubeHit.cube->Locked;
    result.target = cubeHit.cube;
    if (result.locked) {
        return result;
    }

    Instance* topmostModel = nullptr;
    auto parent = cubeHit.cube->Parent.lock();
    while (parent && !parent->IsA("Workspace")) {
        if (parent->IsA("Model")) {
            topmostModel = parent.get();
        }
        parent = parent->Parent.lock();
    }
    if (topmostModel) {
        result.target = topmostModel;
    }
    return result;
}

PickerRayHit findPickerTarget(
    Workspace& workspace,
    const ViewportGeometry::Ray& ray,
    PickerTargetType targetType) {
    PickerRayHit result;
    float nearestDistance = 1e30f;
    findPickerTargetRecursive(&workspace, ray, targetType, nearestDistance, result);
    return result;
}

std::vector<Instance*> collectBoxSelectableCubes(
    Workspace& workspace,
    const Matrix4& viewProjection,
    const Vector2& viewportOrigin,
    const Vector2& viewportSize,
    const Vector2& selectionMinimum,
    const Vector2& selectionMaximum) {
    std::vector<Instance*> result;
    collectBoxSelectableCubesRecursive(
        &workspace,
        viewProjection,
        viewportOrigin,
        viewportSize,
        selectionMinimum,
        selectionMaximum,
        result);
    return result;
}

ViewportGeometry::WorldAabb computeDescendantWorldAabb(Instance& root) {
    ViewportGeometry::WorldAabb result;
    for (auto const& [_, child] : root.getChildren()) {
        accumulateDescendantWorldAabbRecursive(child.get(), result);
    }
    return result;
}

MovementBounds computeMovementBounds(Instance& target) {
    MovementBounds result;
    if (target.IsA("Model")) {
        const ViewportGeometry::WorldAabb aabb = computeDescendantWorldAabb(target);
        if (!aabb.valid) {
            return result;
        }
        result.valid = true;
        result.center = (aabb.minimum + aabb.maximum) * 0.5f;
        result.size = aabb.maximum - aabb.minimum;
        result.rotation = Quaternion();
        return result;
    }
    if (target.IsA("Spatial")) {
        auto* spatial = static_cast<Spatial*>(&target);
        result.valid = true;
        result.center = spatial->getWorldPosition();
        result.size = spatial->Size;
        result.rotation = spatial->getWorldCFrame().Rotation;
    }
    return result;
}

std::vector<BaseCube*> collectHighlightBaseCubes(Instance& target) {
    std::vector<BaseCube*> result;
    if (target.IsA("BaseCube")) {
        result.push_back(static_cast<BaseCube*>(&target));
    } else {
        for (auto const& [_, child] : target.getChildren()) {
            collectHighlightBaseCubesRecursive(child.get(), result);
        }
    }
    return result;
}

float fitOnAxis(
    Workspace& workspace,
    Vector3 center,
    const MovementBounds& bounds,
    Instance& movingRoot,
    int axis,
    float currentAxisPosition,
    float passStuds) {
    if (!bounds.valid || axis < 0 || axis > 2) {
        if (axis == 0) {
            return center.x;
        }
        if (axis == 1) {
            return center.y;
        }
        return center.z;
    }
    Vector3 axisDirection(0.0f, 0.0f, 1.0f);
    if (axis == 0) {
        axisDirection = Vector3(1.0f, 0.0f, 0.0f);
    }
    else if (axis == 1) {
        axisDirection = Vector3(0.0f, 1.0f, 0.0f);
    }
    float position[3] = { center.x, center.y, center.z };
    fitBoundsOnAxisRecursive(
        &workspace,
        &movingRoot,
        bounds,
        axisDirection,
        axis,
        currentAxisPosition,
        validatedPassStuds(passStuds),
        position);
    return position[axis];
}

Vector3 fitCollision(
    Workspace& workspace,
    Vector3 center,
    const MovementBounds& bounds,
    Instance& movingRoot,
    const Vector3& currentCenter,
    float passStuds) {
    if (!bounds.valid) {
        return center;
    }
    fitBoundsCollisionRecursive(
        &workspace,
        &movingRoot,
        bounds,
        currentCenter,
        validatedPassStuds(passStuds),
        center);
    return center;
}

} // namespace ViewportSceneQueries
