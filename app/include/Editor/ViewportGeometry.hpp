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
    float depth = 0.0f;  // clipW（カメラからの距離に比例）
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

struct FaceHandlePosition {
    bool valid = false;
    Vector3 position;
};

struct AxisDragAmount {
    bool valid = false;
    float amount = 0.0f;
};

struct LocalAxisMapping {
    bool valid = false;
    int localAxis = 0;
    float localSign = 1.0f;
};

// LOCAL face-handle center on a volume.  axis is 0/1/2 and sign is +/-1.
// SurfaceMark uses localCenterFactor (0,0,-0.5); centered volumes use zero.
FaceHandlePosition localFaceHandlePosition(
    const Vector3& origin,
    const Quaternion& worldRotation,
    const Vector3& size,
    int axis,
    float sign,
    const Vector3& localCenterFactor);

// WORLD face-handle center on a world AABB.  axis is 0/1/2 and sign is +/-1.
FaceHandlePosition worldAabbFaceHandlePosition(
    const WorldAabb& aabb,
    int axis,
    float sign);

// Signed studs along axisDirection from the start ray to the current ray.
// The drag plane contains the axis and faces the start ray as much as possible.
AxisDragAmount axisDragAmount(
    const Ray& startRay,
    const Ray& currentRay,
    const Vector3& axisOrigin,
    const Vector3& axisDirection);

// Map a world axis onto the most parallel local axis.  Ties prefer X, then Y,
// then Z.  localSign is +1 when the local axis points along the world axis.
LocalAxisMapping mapWorldAxisToLocalAxis(
    const Quaternion& worldRotation,
    int worldAxis);

// Add a signed stud delta to one Size axis, then apply the same minimum size
// and absolute snap as additiveResize.
Vector3 additiveAxisResize(
    const Vector3& initialSize,
    int axis,
    float sizeDelta,
    bool snapEnabled,
    float snapStep,
    float minimumSize = 0.05f);

// ---- 移動・回転ギズモ用 ----

struct PlaneDragDelta {
    bool valid = false;
    Vector3 delta;
};

// 開始レイ・現在レイ・平面から、平面上の移動ベクトルを返す。
// 平行またはカメラ後方は警告なし false。非有限・縮退した方向は警告。
PlaneDragDelta planeDragDelta(
    const Ray& startRay,
    const Ray& currentRay,
    const Vector3& planePoint,
    const Vector3& planeNormal);

struct RingAngle {
    bool valid = false;
    float angleDegrees = 0.0f;
};

// 現在レイと ringAxis に垂直な平面との交点について、
// referenceDir からの符号付き角度（軸の右手系が正）を返す。
// 平行またはカメラ後方は警告なし false。非有限・縮退した方向は警告。
RingAngle ringSignedAngle(
    const Ray& currentRay,
    const Vector3& ringCenter,
    const Vector3& ringAxis,
    const Vector3& referenceDir);

// GizmoSize から世界座標での長さ。
// 画面上で「長辺の半分 × gizmoSize」ピクセルになる長さ（FOV 45度、深度は clipW）。
// 入力が不正、または clipW <= 0 のときは 0.0f を返す。
float gizmoWorldLength(float gizmoSize, float clipW, const Vector2& viewportSize);

} // namespace ViewportGeometry
