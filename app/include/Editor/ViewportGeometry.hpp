#pragma once

#include <Math/CFrame.hpp>
#include <Math/Matrix4.hpp>
#include <Math/Quaternion.hpp>
#include <Math/Vector2.hpp>
#include <Math/Vector3.hpp>
#include <vector>

class Spatial;

namespace ViewportGeometry {

struct Ray {
    Vector3 origin;
    Vector3 direction;
};

struct ObbRayHit {
    bool hit = false;
    float distance = -1.0f;
    int axis = 1;
    float sign = 1.0f;
};

struct ProjectedPoint {
    bool visible = false;
    Vector2 position;
};

// Test a logical screen point against the rendered viewport rectangle.  The
// right and bottom edges are half-open so a point exactly on the following
// panel area cannot be interpreted as a click in the scene.
bool containsScreenPoint(
    const Vector2& origin,
    const Vector2& size,
    const Vector2& point);

struct WorldAabb {
    bool valid = false;
    Vector3 minimum;
    Vector3 maximum;
};

Vector3 worldToLocalPosition(const Vector3& worldPosition, const Spatial& spatial);
Quaternion worldToLocalRotation(const Quaternion& worldRotation, const Spatial& spatial);
void applyEditorWorldCFrame(Spatial& spatial, const CFrame& worldCFrame);
void applyEditorLocalCFrame(Spatial& spatial, const CFrame& localCFrame);

Ray makeScreenRay(
    const Vector3& cameraPosition,
    const Vector3& cameraForward,
    const Vector3& cameraRight,
    const Vector3& cameraUp,
    const Vector2& screenPosition,
    const Vector2& viewportSize);

ObbRayHit raycastObb(const Ray& ray, const CFrame& worldCFrame, const Vector3& size);

float obbSupportRadius(
    const Quaternion& rotation,
    const Vector3& size,
    const Vector3& direction);

bool obbIntersects(
    const Vector3& positionA,
    const Quaternion& rotationA,
    const Vector3& sizeA,
    const Vector3& positionB,
    const Quaternion& rotationB,
    const Vector3& sizeB);

ProjectedPoint projectWorldToScreen(
    const Matrix4& viewProjection,
    const Vector3& worldPosition,
    const Vector2& viewportOrigin,
    const Vector2& viewportSize);

void accumulateWorldAabb(
    WorldAabb& aabb,
    const CFrame& worldCFrame,
    const Vector3& size);

Vector3 additiveResize(
    const Vector3& initialSize,
    const Vector3& gizmoScale,
    bool snapEnabled,
    float snapStep,
    float minimumSize = 0.05f);

Vector3 groupScaleSize(const Vector3& initialSize, const Vector3& factors,
                       bool snapEnabled, float snapStep,
                       float minimumSize = 0.05f);
Vector3 groupScalePosition(const Vector3& initialWorldPosition,
                           const Vector3& pivot,
                           const Vector3& effectiveFactors);
float snapScaleFactor(float factor, bool snapEnabled, float snapStep);
Vector3 effectiveGroupScaleFactors(const std::vector<Vector3>& initialSizes,
                                   const Vector3& rawFactors,
                                   bool snapEnabled, float snapStep,
                                   float minimumSize = 0.05f);

// Resize a volume while keeping the selected local face fixed.  SurfaceMark's
// Position is the near-plane origin, so its local center factor is (0,0,-0.5).
Vector3 fixedFaceResizeOrigin(
    const Vector3& initialOrigin,
    const Quaternion& worldRotation,
    const Vector3& initialSize,
    const Vector3& newSize,
    const Vector3& grabSigns,
    const Vector3& localCenterFactor);

} // namespace ViewportGeometry
