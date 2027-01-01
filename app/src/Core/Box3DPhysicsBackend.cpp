#include <Util/ThreadPool.hpp>
#include <include/Core/Box3DPhysicsBackend.hpp>
#include <Core/CharacterRig.hpp>
#include <include/Core/Physics.hpp>
#include <include/Instances/Attachment.hpp>
#include <include/Instances/BallSocket.hpp>
#include <include/Instances/BaseCube.hpp>
#include <include/Instances/Force.hpp>
#include <include/Instances/LiquidCube.hpp>
#include <include/Instances/Motor.hpp>
#include <include/Instances/Motor6D.hpp>
#include <include/Instances/Gyro.hpp>
#include <include/Instances/NoCollision.hpp>
#include <include/Instances/Rod.hpp>
#include <include/Instances/Rope.hpp>
#include <include/Instances/Spring.hpp>
#include <include/Instances/PrismaticConstraint.hpp>
#include <include/Instances/Weld.hpp>
#include <include/Instances/Workspace.hpp>
#include <include/Util/Logger.hpp>
#include <Util/FrameProfiler.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cfloat>
#include <cmath>
#include <functional>
#include <limits>
#include <mutex>
#include <queue>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <numbers>
#include <thread>

namespace {
constexpr float STUDS_PER_METER = 20.0f;
constexpr float METERS_PER_STUD = 1.0f / STUDS_PER_METER;
constexpr float DENSITY_TO_MKS = 8000.0f;
constexpr float TORQUE_TO_MKS = 1.0f / 400.0f;
constexpr float FIXED_STEP = 1.0f / 60.0f;
constexpr int MAX_STEPS = 10;
constexpr float CLIP_EPSILON = 1.0e-5f;
constexpr int MAX_HULL_VERTICES = 44;
// Box3Dは関節の硬さを「サブステップの周波数×0.25」(=15Hz×サブステップ数)で頭打ちにする。
// 240HzはPhysicsSubsteps=16のときにだけそのまま効き、それより少ないときは上限に切り詰められる
constexpr float MOTOR_CONSTRAINT_HERTZ = 240.0f;
constexpr float MOTOR_CONSTRAINT_DAMPING_RATIO = 2.0f;
// Servo: 角度誤差(rad)に掛けて目標回転速度(rad/s)にする比例ゲイン(1/s)。
// 速度モーターで駆動するので、目標付近では速度が0へ収束して振動しにくい。
constexpr float SERVO_GAIN = 10.0f;
constexpr std::uint64_t TOUCH_SENSOR_CATEGORY_BITS = 1ull << 1;

uint32_t recommendedPhysicsWorkerCount() {
    const unsigned int logicalThreads = std::thread::hardware_concurrency();
    if (logicalThreads <= 1) return 1;

    // Box3D recommends performance cores rather than every SMT/E-core thread.
    // Half the reported logical processors is a portable approximation; four
    // workers (including the calling thread) keeps small scenes from paying
    // excessive scheduling overhead.
    return std::clamp((logicalThreads + 1u) / 2u, 2u, 4u);
}

bool sameCFrame(const CFrame& first, const CFrame& second) {
    return first.Position == second.Position &&
        first.Rotation.w == second.Rotation.w &&
        first.Rotation.x == second.Rotation.x &&
        first.Rotation.y == second.Rotation.y &&
        first.Rotation.z == second.Rotation.z;
}

void configureCubeFilter(
    b3Filter& filter,
    bool sensor,
    bool canCollide,
    bool canTouch
) {
    filter.groupIndex = 0;
    if (sensor) {
        filter.categoryBits = canTouch ? TOUCH_SENSOR_CATEGORY_BITS : 0;
        filter.maskBits = canTouch ? B3_DEFAULT_MASK_BITS : 0;
        return;
    }

    // Primary shapes always keep their physical category for mass/query
    // identity. A non-colliding primary only accepts the dedicated sensor
    // category, so it can be visited by Touch without forming a contact pair.
    filter.categoryBits = B3_DEFAULT_CATEGORY_BITS;
    filter.maskBits = canCollide
        ? B3_DEFAULT_MASK_BITS
        : (canTouch ? TOUCH_SENSOR_CATEGORY_BITS : 0);
}

// Box3D は filter が同一だと b3Shape_SetFilter を無視する。キャラクター衝突グループの変更は
// customFilter の結果だけを変えて filter 自体は変わらないため、別の値を経由して戻し、
// 既存の接触の破棄とペアの再判定を確実に起こす。
void forceShapeRefilter(b3ShapeId shape, const b3Filter& filter) {
    b3Filter transient = filter;
    transient.groupIndex = filter.groupIndex == 1 ? 2 : 1;
    b3Shape_SetFilter(shape, transient, true);
    b3Shape_SetFilter(shape, filter, true);
}

float motorTorqueToMks(float maxForce) {
    // Motor::MaxForce is the legacy maximum angular drive impulse per fixed
    // tick in kg*stud^2/s. Box3D expects N*m, so convert both the length unit
    // and the fixed-tick impulse to torque. The anchor stiffness is configured
    // independently at Motor creation; reducing this value would silently
    // remove the authored vehicle drive force.
    return std::max(0.0f, maxForce) * TORQUE_TO_MKS / FIXED_STEP;
}

float wrapToPi(float radians) {
    constexpr float pi = std::numbers::pi_v<float>;
    radians = std::fmod(radians + pi, 2.0f * pi);
    if (radians < 0.0f) radians += 2.0f * pi;
    return radians - pi;
}

// Servoの目標回転速度。DriveVelocityを最大速度、誤差は最短経路で解く。
float servoMotorSpeed(const Motor& motor, float angleRadians) {
    constexpr float degreesToRadians = std::numbers::pi_v<float> / 180.0f;
    const float error =
        wrapToPi(motor.TargetAngle * degreesToRadians - angleRadians);
    const float limit = std::abs(motor.DriveVelocity);
    return std::clamp(error * SERVO_GAIN, -limit, limit);
}

struct FacePolyhedron {
    std::vector<std::vector<Vector3>> faces;
};

struct Plane {
    Vector3 normal;
    float offset = 0.0f;
};

bool finiteVector(const Vector3& value) {
    return std::isfinite(value.x) && std::isfinite(value.y) &&
           std::isfinite(value.z);
}

struct BuoyancyAabb {
    Vector3 minimum;
    Vector3 maximum;
    bool valid = false;
};

void expandBuoyancyAabb(BuoyancyAabb& bounds, const Vector3& point) {
    if (!finiteVector(point)) return;
    if (!bounds.valid) {
        bounds.minimum = point;
        bounds.maximum = point;
        bounds.valid = true;
        return;
    }
    bounds.minimum.x = std::min(bounds.minimum.x, point.x);
    bounds.minimum.y = std::min(bounds.minimum.y, point.y);
    bounds.minimum.z = std::min(bounds.minimum.z, point.z);
    bounds.maximum.x = std::max(bounds.maximum.x, point.x);
    bounds.maximum.y = std::max(bounds.maximum.y, point.y);
    bounds.maximum.z = std::max(bounds.maximum.z, point.z);
}

bool overlapsBuoyancyAabb(
    const BuoyancyAabb& first, const BuoyancyAabb& second) {
    return first.valid && second.valid &&
        first.minimum.x <= second.maximum.x &&
        first.maximum.x >= second.minimum.x &&
        first.minimum.y <= second.maximum.y &&
        first.maximum.y >= second.minimum.y &&
        first.minimum.z <= second.maximum.z &&
        first.maximum.z >= second.minimum.z;
}

BuoyancyAabb cubeBounds(const CFrame& frame, const Vector3& size) {
    BuoyancyAabb result;
    const Vector3 half = size * 0.5f;
    for (int x : {-1, 1}) {
        for (int y : {-1, 1}) {
            for (int z : {-1, 1}) {
                expandBuoyancyAabb(
                    result,
                    frame.pointToWorld({
                        half.x * static_cast<float>(x),
                        half.y * static_cast<float>(y),
                        half.z * static_cast<float>(z)}));
            }
        }
    }
    return result;
}

float cframeDifference(const CFrame& first, const CFrame& second) {
    const Vector3 translation = first.Position - second.Position;
    if (!finiteVector(translation)) return -std::numeric_limits<float>::infinity();
    const Quaternion& a = first.Rotation;
    const Quaternion& b = second.Rotation;
    const float aLength = std::sqrt(a.w*a.w + a.x*a.x + a.y*a.y + a.z*a.z);
    const float bLength = std::sqrt(b.w*b.w + b.x*b.x + b.y*b.y + b.z*b.z);
    if (!std::isfinite(aLength) || !std::isfinite(bLength) ||
        aLength < 1.0e-6f || bLength < 1.0e-6f)
        return -std::numeric_limits<float>::infinity();
    const float dot = std::clamp(std::abs(
        (a.w*b.w + a.x*b.x + a.y*b.y + a.z*b.z) / (aLength * bLength)),
        0.0f, 1.0f);
    return translation.length() + 2.0f * std::acos(dot);
}

void orientFaces(
    const std::vector<Vector3>& vertices, std::vector<std::vector<int>>& faces) {
    Vector3 center;
    for (const Vector3& vertex : vertices) center = center + vertex;
    if (!vertices.empty()) center = center / static_cast<float>(vertices.size());
    for (auto& face : faces) {
        if (face.size() < 3) continue;
        const Vector3 normal = Vector3::Cross(
            vertices[face[1]] - vertices[face[0]],
            vertices[face[2]] - vertices[face[0]]);
        if (Vector3::Dot(normal, center - vertices[face[0]]) > 0.0f)
            std::reverse(face.begin(), face.end());
    }
}

FacePolyhedron makeFacePolyhedron(
    const std::vector<Vector3>& vertices,
    const std::vector<std::vector<int>>& indices) {
    FacePolyhedron result;
    for (const auto& face : indices) {
        std::vector<Vector3> polygon;
        polygon.reserve(face.size());
        for (int index : face) {
            if (index >= 0 && static_cast<size_t>(index) < vertices.size())
                polygon.push_back(vertices[static_cast<size_t>(index)]);
        }
        if (polygon.size() >= 3) result.faces.push_back(std::move(polygon));
    }
    return result;
}

bool samePoint(const Vector3& first, const Vector3& second) {
    const Vector3 delta = first - second;
    return Vector3::Dot(delta, delta) <= CLIP_EPSILON * CLIP_EPSILON;
}

FacePolyhedron clipPolyhedron(const FacePolyhedron& input, const Plane& plane) {
    FacePolyhedron result;
    std::vector<Vector3> cap;
    for (const auto& face : input.faces) {
        if (face.size() < 3) continue;
        std::vector<Vector3> clipped;
        Vector3 previous = face.back();
        float previousDistance =
            Vector3::Dot(plane.normal, previous) - plane.offset;
        bool previousInside = previousDistance <= CLIP_EPSILON;
        for (const Vector3& current : face) {
            const float currentDistance =
                Vector3::Dot(plane.normal, current) - plane.offset;
            const bool currentInside = currentDistance <= CLIP_EPSILON;
            if (currentInside != previousInside) {
                const float denominator = previousDistance - currentDistance;
                if (std::abs(denominator) > CLIP_EPSILON) {
                    const float amount = std::clamp(
                        previousDistance / denominator, 0.0f, 1.0f);
                    const Vector3 intersection =
                        previous + (current - previous) * amount;
                    if (finiteVector(intersection)) {
                        clipped.push_back(intersection);
                        bool duplicate = false;
                        for (const Vector3& existing : cap)
                            if (samePoint(existing, intersection)) {
                                duplicate = true;
                                break;
                            }
                        if (!duplicate) cap.push_back(intersection);
                    }
                }
            }
            if (currentInside) clipped.push_back(current);
            previous = current;
            previousDistance = currentDistance;
            previousInside = currentInside;
        }
        if (clipped.size() >= 3) result.faces.push_back(std::move(clipped));
    }

    if (cap.size() >= 3) {
        Vector3 center;
        for (const Vector3& point : cap) center = center + point;
        center = center / static_cast<float>(cap.size());
        Vector3 axis = std::abs(plane.normal.x) < 0.8f
            ? Vector3(1.0f, 0.0f, 0.0f) : Vector3(0.0f, 1.0f, 0.0f);
        Vector3 tangent = Vector3::Cross(axis, plane.normal).normalize();
        Vector3 bitangent = Vector3::Cross(plane.normal, tangent);
        std::sort(cap.begin(), cap.end(), [&](const Vector3& first, const Vector3& second) {
            const Vector3 a = first - center;
            const Vector3 b = second - center;
            return std::atan2(Vector3::Dot(a, bitangent), Vector3::Dot(a, tangent)) <
                   std::atan2(Vector3::Dot(b, bitangent), Vector3::Dot(b, tangent));
        });
        if (Vector3::Dot(
                Vector3::Cross(cap[1] - cap[0], cap[2] - cap[0]),
                plane.normal) < 0.0f)
            std::reverse(cap.begin(), cap.end());
        result.faces.push_back(std::move(cap));
    }
    return result;
}

bool volumeAndCentroid(
    const FacePolyhedron& polyhedron, float& volume, Vector3& centroid) {
    double signedVolume = 0.0;
    Vector3 weighted;
    for (const auto& face : polyhedron.faces) {
        if (face.size() < 3) continue;
        const Vector3& first = face[0];
        for (size_t index = 1; index + 1 < face.size(); ++index) {
            const Vector3& second = face[index];
            const Vector3& third = face[index + 1];
            const double tetrahedron = static_cast<double>(
                Vector3::Dot(first, Vector3::Cross(second, third))) / 6.0;
            if (!std::isfinite(tetrahedron)) return false;
            signedVolume += tetrahedron;
            weighted = weighted +
                (first + second + third) * static_cast<float>(tetrahedron * 0.25);
        }
    }
    if (!std::isfinite(signedVolume) ||
        std::abs(signedVolume) <= static_cast<double>(CLIP_EPSILON)) {
        volume = 0.0f;
        centroid = Vector3();
        return false;
    }
    centroid = weighted / static_cast<float>(signedVolume);
    volume = static_cast<float>(std::abs(signedVolume));
    return finiteVector(centroid) && std::isfinite(volume);
}

std::vector<Plane> planesFromPolyhedron(const FacePolyhedron& polyhedron) {
    std::vector<Plane> result;
    for (const auto& face : polyhedron.faces) {
        if (face.size() < 3) continue;
        Vector3 normal =
            Vector3::Cross(face[1] - face[0], face[2] - face[0]).normalize();
        if (normal.length() <= CLIP_EPSILON || !finiteVector(normal)) continue;
        result.push_back({normal, Vector3::Dot(normal, face[0])});
    }
    return result;
}

FacePolyhedron makeLiquidPrism(float time, bool secondTriangle) {
    const Vector3 top[4] = {
        {-0.5f, 0.5f + LiquidCube::waveHeight(-0.5f, 0.5f, time), 0.5f},
        {-0.5f, 0.5f + LiquidCube::waveHeight(-0.5f, -0.5f, time), -0.5f},
        {0.5f, 0.5f + LiquidCube::waveHeight(0.5f, -0.5f, time), -0.5f},
        {0.5f, 0.5f + LiquidCube::waveHeight(0.5f, 0.5f, time), 0.5f},
    };
    const int triangle[2][3] = {{0, 1, 2}, {0, 2, 3}};
    const int* selected = triangle[secondTriangle ? 1 : 0];
    std::vector<Vector3> vertices;
    vertices.reserve(6);
    for (int index = 0; index < 3; ++index)
        vertices.push_back(top[selected[index]]);
    for (int index = 0; index < 3; ++index) {
        Vector3 bottom = top[selected[index]];
        bottom.y = -0.5f;
        vertices.push_back(bottom);
    }
    std::vector<std::vector<int>> faces = {
        {0, 1, 2}, {3, 5, 4},
        {0, 3, 4, 1}, {1, 4, 5, 2}, {2, 5, 3, 0},
    };
    orientFaces(vertices, faces);
    return makeFacePolyhedron(vertices, faces);
}

b3Vec3 toB3Vector(const Vector3& value) {
    return {value.x, value.y, value.z};
}

b3Vec3 toB3Length(const Vector3& value) {
    return {
        value.x * METERS_PER_STUD,
        value.y * METERS_PER_STUD,
        value.z * METERS_PER_STUD,
    };
}

b3Pos toB3Position(const Vector3& value) {
    return {
        value.x * METERS_PER_STUD,
        value.y * METERS_PER_STUD,
        value.z * METERS_PER_STUD,
    };
}

Vector3 fromB3Vector(b3Vec3 value) {
    return {value.x, value.y, value.z};
}

Vector3 fromB3Length(b3Vec3 value) {
    return {
        value.x * STUDS_PER_METER,
        value.y * STUDS_PER_METER,
        value.z * STUDS_PER_METER,
    };
}

Vector3 fromB3Position(b3Pos value) {
    return {
        static_cast<float>(value.x * STUDS_PER_METER),
        static_cast<float>(value.y * STUDS_PER_METER),
        static_cast<float>(value.z * STUDS_PER_METER),
    };
}

b3Quat toB3Quaternion(const Quaternion& value) {
    return {{value.x, value.y, value.z}, value.w};
}

Quaternion fromB3Quaternion(b3Quat value) {
    return Quaternion::fromNormalizedComponents(value.s, value.v.x, value.v.y, value.v.z);
}

b3Transform toB3Transform(const CFrame& value) {
    return {toB3Length(value.Position), toB3Quaternion(value.Rotation)};
}

CFrame fromB3Transform(b3Transform value) {
    return CFrame(fromB3Length(value.p), fromB3Quaternion(value.q));
}

// Box3Dへ書き込む直前の関所。NaN/Infを渡すと接触解決がハングやクラッシュを起こすため、
// 非有限値は書き込みをスキップする。ログは同一contextにつき最初の数回だけ出す。
constexpr int NON_FINITE_LOG_LIMIT = 3;

void logNonFinite(const char* context) {
    static std::mutex logMutex;
    static std::unordered_map<std::string, int> counts;
    std::lock_guard<std::mutex> lock(logMutex);
    const int count = ++counts[context];
    if (count > NON_FINITE_LOG_LIMIT) return;
    RCBN_ERROR("Box3D: rejected non-finite value in " << context
               << (count == NON_FINITE_LOG_LIMIT ? " (further reports suppressed)" : ""));
}

template <typename T>
bool isFiniteXYZ(const T& value) {
    return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
}

bool isFiniteQuaternion(const Quaternion& value) {
    return isFiniteXYZ(value) && std::isfinite(value.w);
}

// 非有限なら true(呼び出し側は書き込みをスキップする)。
template <typename T>
bool rejectNonFinite(const T& value, const char* context) {
    if (isFiniteXYZ(value)) return false;
    logNonFinite(context);
    return true;
}

bool rejectNonFinite(const Quaternion& value, const char* context) {
    if (isFiniteQuaternion(value)) return false;
    logNonFinite(context);
    return true;
}

bool rejectNonFinite(const CFrame& value, const char* context) {
    if (isFiniteXYZ(value.Position) && isFiniteQuaternion(value.Rotation)) return false;
    logNonFinite(context);
    return true;
}

CFrame bodyWorldFrame(b3BodyId bodyId) {
    return CFrame(
        fromB3Position(b3Body_GetPosition(bodyId)),
        fromB3Quaternion(b3Body_GetRotation(bodyId)));
}

b3MotionLocks toB3Locks(PhysicsLockFlags flags) {
    b3MotionLocks locks = {};
    locks.linearX = hasPhysicsLockFlag(flags, PhysicsLockFlags::LinearX);
    locks.linearY = hasPhysicsLockFlag(flags, PhysicsLockFlags::LinearY);
    locks.linearZ = hasPhysicsLockFlag(flags, PhysicsLockFlags::LinearZ);
    locks.angularX = hasPhysicsLockFlag(flags, PhysicsLockFlags::AngularX);
    locks.angularY = hasPhysicsLockFlag(flags, PhysicsLockFlags::AngularY);
    locks.angularZ = hasPhysicsLockFlag(flags, PhysicsLockFlags::AngularZ);
    return locks;
}

b3SurfaceMaterial toB3Material(const Material& material) {
    b3SurfaceMaterial result = b3DefaultSurfaceMaterial();
    result.friction = material.dynamicFriction;
    result.restitution = material.restitution;
    return result;
}

Quaternion rotationFromZ(const Vector3& directionValue) {
    const Vector3 from(0.0f, 0.0f, 1.0f);
    Vector3 direction = directionValue.normalize();
    if (direction.length() < 1.0e-5f) direction = from;
    const float dot = std::clamp(Vector3::Dot(from, direction), -1.0f, 1.0f);
    if (dot > 0.999999f) return Quaternion();
    if (dot < -0.999999f) return Quaternion::fromNormalizedComponents(0.0f, 0.0f, 1.0f, 0.0f);
    Vector3 cross = Vector3::Cross(from, direction);
    const float scale = std::sqrt((1.0f + dot) * 2.0f);
    const float inverse = 1.0f / scale;
    return Quaternion::fromNormalizedComponents(
        scale * 0.5f,
        cross.x * inverse,
        cross.y * inverse,
        cross.z * inverse);
}

// Box3D prismatic jointはjoint frame AのローカルX軸方向に動く。X軸を方向へ回す回転を返す。
Quaternion rotationFromX(const Vector3& directionValue) {
    const Vector3 from(1.0f, 0.0f, 0.0f);
    Vector3 direction = directionValue.normalize();
    if (direction.length() < 1.0e-5f) direction = from;
    const float dot = std::clamp(Vector3::Dot(from, direction), -1.0f, 1.0f);
    if (dot > 0.999999f) return Quaternion();
    if (dot < -0.999999f) return Quaternion::fromNormalizedComponents(0.0f, 0.0f, 1.0f, 0.0f);
    Vector3 cross = Vector3::Cross(from, direction);
    const float scale = std::sqrt((1.0f + dot) * 2.0f);
    const float inverse = 1.0f / scale;
    return Quaternion::fromNormalizedComponents(
        scale * 0.5f,
        cross.x * inverse,
        cross.y * inverse,
        cross.z * inverse);
}

// ばね定数k・減衰cを、換算質量からBox3Dのhertz/dampingRatioへ変換する（Rope/Spring共通）。
void springHertzAndDamping(
    float stiffness, float damping, float massA, float massB,
    float& hertz, float& dampingRatio) {
    const float effectiveMass = massA > 0.0f && massB > 0.0f
        ? massA * massB / (massA + massB) : std::max(massA, massB);
    if (stiffness > 0.0f && effectiveMass > 0.0f) {
        hertz = std::sqrt(stiffness / effectiveMass) / (2.0f * pi);
        dampingRatio = damping / (2.0f * std::sqrt(stiffness * effectiveMass));
    } else {
        hertz = 0.0f;
        dampingRatio = 0.0f;
    }
}

bool idsEqual(b3BodyId first, b3BodyId second) {
    return B3_IS_NON_NULL(first) && B3_ID_EQUALS(first, second);
}

bool shapeIdsEqual(b3ShapeId first, b3ShapeId second) {
    return first.index1 == second.index1 &&
           first.world0 == second.world0 &&
           first.generation == second.generation;
}

CFrame attachmentFrame(
    const CFrame& cubeFrame, const std::weak_ptr<Attachment>& attachment,
    const BaseCube* cube) {
    auto value = attachment.lock();
    return value ? cubeFrame * value->relativeToAncestor(cube) : cubeFrame;
}

void syncCubeWorldCFramePreservingAttachments(
    BaseCube& cube, const CFrame& worldCFrame) {
    // Most physics cubes have no descendants. Spatial::setWorldCFrame()
    // intentionally preserves every descendant pose, but that general path
    // allocates a pose vector and sorts it even for an empty child map.
    // Physics already owns the authoritative world pose here, so use the
    // direct commit path for the common leaf-cube case.
    if (cube.children.empty()) {
        // commitCFrameはローカルCFrameを受け取る。ワールド値は座標親の
        // ローカル空間へ変換してから渡す(Model配下でのずれ防止)。
        CFrame local = worldCFrame;
        if (const Spatial* parent = cube.getCoordinateParent())
            local = parent->getWorldCFrame().inverse() * worldCFrame;
        cube.commitCFrame(
            local,
            Spatial::SpatialUpdateOrigin::Deserialization);
        return;
    }

    std::vector<std::pair<Spatial*, CFrame>> attachmentLocals;
    std::function<void(Instance&)> collectAttachments =
        [&](Instance& parent) {
            for (const auto& [_, child] : parent.children) {
                if (!child) continue;
                if (auto* attachment = dynamic_cast<Attachment*>(child.get()))
                    attachmentLocals.emplace_back(
                        attachment, attachment->getCFrame());
                collectAttachments(*child);
            }
        };
    collectAttachments(cube);

    cube.setWorldCFrame(worldCFrame);
    Spatial::applyLocalCFrameBatch(attachmentLocals);
}
}

Box3DPhysicsBackend::Box3DPhysicsBackend(
    Physics* facade, std::function<bool(const Instance&)> failJointCreation)
    : m_facade(facade),
      m_subSteps(Workspace::DEFAULT_PHYSICS_SUBSTEPS),
      m_failJointCreation(std::move(failJointCreation)),
      m_noCollisionSnapshot(std::make_shared<const std::set<CubePair>>()) {}

Box3DPhysicsBackend::~Box3DPhysicsBackend() {
    clearCubes();
    while (!m_terrains.empty()) destroyTerrain(m_terrains.back().handle);
    if (B3_IS_NON_NULL(m_worldId)) {
        b3DestroyWorld(m_worldId);
        m_worldId = b3_nullWorldId;
    }
}

bool Box3DPhysicsBackend::init() {
    if (B3_IS_NON_NULL(m_worldId)) return b3World_IsValid(m_worldId);
    b3WorldDef definition = b3DefaultWorldDef();
    definition.enableContinuous = true;
    definition.workerCount = recommendedPhysicsWorkerCount();
    definition.userData = this;
    m_worldId = b3CreateWorld(&definition);
    if (B3_IS_NULL(m_worldId) || !b3World_IsValid(m_worldId)) {
        RCBN_ERROR("Box3D world initialization failed");
        m_worldId = b3_nullWorldId;
        return false;
    }
    RCBN_LOG("Box3D physics initialized with "
             << b3World_GetWorkerCount(m_worldId) << " worker(s)");
    b3World_SetCustomFilterCallback(m_worldId, &Box3DPhysicsBackend::customFilter, this);
    return true;
}

bool Box3DPhysicsBackend::isAvailable() const {
    return B3_IS_NON_NULL(m_worldId) && b3World_IsValid(m_worldId);
}

PhysicsBackendType Box3DPhysicsBackend::getType() const {
    return PhysicsBackendType::Box3D;
}

b3BodyId Box3DPhysicsBackend::bodyId(const BaseCube& cube) const {
    if (cube.m_physicsOwner != m_facade || !cube.m_bodyHandle)
        return b3_nullBodyId;
    const b3BodyId result = b3LoadBodyId(cube.m_bodyHandle.value);
    return b3Body_IsValid(result) ? result : b3_nullBodyId;
}

Box3DPhysicsBackend::SafeHullResult Box3DPhysicsBackend::createSafeHull(
    const std::vector<Vector3>& source, const Vector3& scale) {
    std::vector<b3Vec3> points;
    std::vector<Vector3> finitePoints;
    points.reserve(source.size());
    finitePoints.reserve(source.size());
    Vector3 minimum(FLT_MAX, FLT_MAX, FLT_MAX);
    Vector3 maximum(-FLT_MAX, -FLT_MAX, -FLT_MAX);
    for (const Vector3& point : source) {
        const Vector3 scaled(
            point.x * scale.x, point.y * scale.y, point.z * scale.z);
        const Vector3 meters = scaled * METERS_PER_STUD;
        if (!finiteVector(meters)) continue;
        points.push_back(toB3Vector(meters));
        finitePoints.push_back(meters);
        minimum.x = std::min(minimum.x, meters.x);
        minimum.y = std::min(minimum.y, meters.y);
        minimum.z = std::min(minimum.z, meters.z);
        maximum.x = std::max(maximum.x, meters.x);
        maximum.y = std::max(maximum.y, meters.y);
        maximum.z = std::max(maximum.z, meters.z);
    }

    bool hasSpatialVolume = false;
    if (finitePoints.size() >= 4) {
        const Vector3& origin = finitePoints.front();
        const Vector3* linePoint = nullptr;
        const Vector3* planePoint = nullptr;
        Vector3 planeNormal;
        for (const Vector3& point : finitePoints) {
            if ((point - origin).length() > B3_LINEAR_SLOP) {
                linePoint = &point;
                break;
            }
        }
        if (linePoint) {
            const Vector3 line = *linePoint - origin;
            for (const Vector3& point : finitePoints) {
                const Vector3 normal = Vector3::Cross(line, point - origin);
                if (normal.length() > B3_LINEAR_SLOP * line.length()) {
                    planePoint = &point;
                    planeNormal = normal;
                    break;
                }
            }
        }
        if (planePoint) {
            for (const Vector3& point : finitePoints) {
                if (std::abs(Vector3::Dot(planeNormal, point - origin)) >
                    B3_LINEAR_SLOP * planeNormal.length()) {
                    hasSpatialVolume = true;
                    break;
                }
            }
        }
    }

    if (hasSpatialVolume) {
        if (b3HullData* hull = b3CreateHull(
                points.data(), static_cast<int>(points.size()),
                MAX_HULL_VERTICES))
            return {hull, false};
    }
    if (points.empty()) return {};

    const Vector3 center = (minimum + maximum) * 0.5f;
    const Vector3 halfSize(
        std::max((maximum.x - minimum.x) * 0.5f, B3_LINEAR_SLOP),
        std::max((maximum.y - minimum.y) * 0.5f, B3_LINEAR_SLOP),
        std::max((maximum.z - minimum.z) * 0.5f, B3_LINEAR_SLOP));
    const b3Vec3 bounds[8] = {
        toB3Vector(center + Vector3(-halfSize.x, -halfSize.y, -halfSize.z)),
        toB3Vector(center + Vector3( halfSize.x, -halfSize.y, -halfSize.z)),
        toB3Vector(center + Vector3(-halfSize.x,  halfSize.y, -halfSize.z)),
        toB3Vector(center + Vector3( halfSize.x,  halfSize.y, -halfSize.z)),
        toB3Vector(center + Vector3(-halfSize.x, -halfSize.y,  halfSize.z)),
        toB3Vector(center + Vector3( halfSize.x, -halfSize.y,  halfSize.z)),
        toB3Vector(center + Vector3(-halfSize.x,  halfSize.y,  halfSize.z)),
        toB3Vector(center + Vector3( halfSize.x,  halfSize.y,  halfSize.z)),
    };
    return {
        b3CreateHull(bounds, 8, MAX_HULL_VERTICES),
        true,
    };
}

void Box3DPhysicsBackend::reportBoundsFallback(
    const std::shared_ptr<BaseCube>& cube) {
    if (!cube || !m_boundsFallbackWarnings.insert(cube.get()).second) return;
    m_shapeLogOwners[cube.get()] = cube;
    RCBN_WARN("Box3D convex hull used local bounds fallback: " << cube->Name);
}

void Box3DPhysicsBackend::reportShapeFailure(
    const std::shared_ptr<BaseCube>& cube, ShapeFailureReason reason) {
    if (!cube || !m_shapeFailureWarnings[cube.get()].insert(reason).second) return;
    m_shapeLogOwners[cube.get()] = cube;
    if (reason == ShapeFailureReason::NoFiniteConvexVertices) {
        RCBN_ERROR("Box3D shape creation failed: no finite convex vertices: "
                   << cube->Name);
    } else {
        RCBN_ERROR("Box3D native shape creation failed: " << cube->Name);
    }
}

void Box3DPhysicsBackend::recordShapeSuccess(
    const std::shared_ptr<BaseCube>& cube, bool normalHull) {
    if (!cube) return;
    if (normalHull) m_boundsFallbackWarnings.erase(cube.get());
    if (!m_boundsFallbackWarnings.contains(cube.get()) &&
        !m_shapeFailureWarnings.contains(cube.get()) && !m_actorFailures.contains(cube.get()))
        m_shapeLogOwners.erase(cube.get());
}

void Box3DPhysicsBackend::reportActorFailure(
    const std::shared_ptr<BaseCube>& cube, PhysicsActorCreationResult result) {
    if (!cube) return;
    const auto previous = m_actorFailures.find(cube.get());
    if (previous != m_actorFailures.end() && previous->second == result) return;
    m_actorFailures[cube.get()] = result;
    m_shapeLogOwners[cube.get()] = cube;
    const char* reason = "unknown";
    switch (result) {
    case PhysicsActorCreationResult::InvalidDescriptor:
        reason = "invalid descriptor";
        break;
    case PhysicsActorCreationResult::Unavailable:
        reason = "world unavailable";
        break;
    case PhysicsActorCreationResult::ForeignOwner:
        reason = "owned by another world";
        break;
    case PhysicsActorCreationResult::BodyFailed:
        reason = "native body creation failed";
        break;
    case PhysicsActorCreationResult::ShapeFailed:
        reason = "shape creation failed";
        break;
    case PhysicsActorCreationResult::SensorFailed:
        reason = "touch sensor creation failed";
        break;
    default:
        break;
    }
    RCBN_ERROR("Box3D actor creation failed (" << reason << "): " << cube->getFullPath());
}

void Box3DPhysicsBackend::clearActorFailure(const BaseCube* cube) {
    m_actorFailures.erase(cube);
    m_shapeFailureWarnings.erase(cube);
    if (!m_boundsFallbackWarnings.contains(cube)) m_shapeLogOwners.erase(cube);
}

void Box3DPhysicsBackend::clearShapeLogState(const BaseCube* cube) {
    if (!cube) return;
    m_boundsFallbackWarnings.erase(cube);
    m_shapeFailureWarnings.erase(cube);
    m_actorFailures.erase(cube);
    m_shapeLogOwners.erase(cube);
}

void Box3DPhysicsBackend::assignBody(
    BaseCube& cube, b3BodyId value, const CFrame& localOffset) {
    cube.m_bodyHandle = {B3_IS_NON_NULL(value) ? b3StoreBodyId(value) : 0};
    cube.m_compoundLocalOffset = localOffset;
    cube.m_physicsOwner = B3_IS_NON_NULL(value) ? m_facade : nullptr;
}

bool Box3DPhysicsBackend::hasBody(const BaseCube& cube) const {
    return B3_IS_NON_NULL(bodyId(cube));
}

bool Box3DPhysicsBackend::sharesBody(
    const BaseCube& first, const BaseCube& second) const {
    return idsEqual(bodyId(first), bodyId(second));
}

CFrame Box3DPhysicsBackend::getBodyWorldCFrame(const BaseCube& cube) const {
    const b3BodyId id = bodyId(cube);
    return B3_IS_NON_NULL(id) ? bodyWorldFrame(id) : CFrame();
}

void Box3DPhysicsBackend::setBodyWorldCFrame(
    BaseCube& cube, const CFrame& worldCFrame) {
    const b3BodyId id = bodyId(cube);
    if (B3_IS_NULL(id) || !b3Body_IsValid(id)) return;
    if (rejectNonFinite(worldCFrame, "setBodyWorldCFrame")) return;
    m_pendingKinematicTargets.erase(b3StoreBodyId(id));
    b3Body_SetTransform(id, toB3Position(worldCFrame.Position),
                       toB3Quaternion(worldCFrame.Rotation));
    b3Body_SetLinearVelocity(id, b3Vec3_zero);
    b3Body_SetAngularVelocity(id, b3Vec3_zero);
    b3Body_SetAwake(id, true);
    const auto entry = std::find_if(
        m_bodies.begin(),
        m_bodies.end(),
        [&](const BodyEntry& value) {
            return value.cubeRaw == &cube;
        });
    if (entry != m_bodies.end()) {
        entry->synchronizedWorldCFrame =
            worldCFrame * cube.m_compoundLocalOffset;
        entry->hasSynchronizedWorldCFrame = true;
    }
}

bool Box3DPhysicsBackend::setBodyKinematicTarget(
    BaseCube& cube, const CFrame& worldCFrame, float durationSeconds) {
    const b3BodyId id = bodyId(cube);
    if (B3_IS_NULL(id) || !b3Body_IsValid(id)) return false;
    // Weld compoundのAnchoredボディは同期時にbody poseを正としてmemberへ反映するため、
    // memberの論理姿勢を書き換えても動かない。外部からはこの経路で目標を渡す。
    if (b3Body_GetType(id) != b3_kinematicBody) {
        RCBN_ERROR("setBodyKinematicTarget requires an anchored body: "
                   << cube.getFullPath());
        return false;
    }
    if (rejectNonFinite(worldCFrame, "setBodyKinematicTarget")) return false;
    if (!std::isfinite(durationSeconds) || durationSeconds <= 0.0f) {
        RCBN_ERROR("setBodyKinematicTarget received invalid duration for \""
                   << cube.getFullPath() << "\": " << durationSeconds);
        return false;
    }
    m_pendingKinematicTargets[b3StoreBodyId(id)] = PendingKinematicTarget{
        id, worldCFrame, durationSeconds};
    return true;
}

void Box3DPhysicsBackend::advanceKinematicTargets() {
    for (auto it = m_pendingKinematicTargets.begin();
         it != m_pendingKinematicTargets.end();) {
        auto& pending = it->second;
        const b3BodyId id = pending.body;
        if (!b3Body_IsValid(id) || b3Body_GetType(id) != b3_kinematicBody) {
            it = m_pendingKinematicTargets.erase(it);
            continue;
        }
        if (pending.remainingSeconds <= 0.0f) {
            if (pending.remainingSeconds == 0.0f) {
                b3Body_SetLinearVelocity(id, b3Vec3_zero);
                b3Body_SetAngularVelocity(id, b3Vec3_zero);
                // Keep the native pose authoritative until syncAllCubes reads it.
                pending.remainingSeconds = -1.0f;
            }
            ++it;
            continue;
        }

        const CFrame current = bodyWorldFrame(id);
        const float fraction = std::min(1.0f, FIXED_STEP / pending.remainingSeconds);
        const CFrame next(
            current.Position + (pending.worldCFrame.Position - current.Position) * fraction,
            Quaternion::Slerp(current.Rotation, pending.worldCFrame.Rotation, fraction));
        const b3WorldTransform target = {
            toB3Position(next.Position),
            toB3Quaternion(next.Rotation),
        };
        b3Body_SetTargetTransform(id, target, FIXED_STEP, true);
        pending.remainingSeconds -= FIXED_STEP;
        if (pending.remainingSeconds < FIXED_STEP * 0.0001f) {
            pending.remainingSeconds = 0.0f;
        }
        ++it;
    }
}

bool Box3DPhysicsBackend::applyForceAtPoint(
    BaseCube& cube, const Vector3& force, const Vector3& worldPoint) {
    const b3BodyId id = bodyId(cube);
    if (B3_IS_NULL(id) || !b3Body_IsValid(id)) {
        RCBN_ERROR("Cannot apply point force to invalid Box3D body: "
                   << cube.getFullPath());
        return false;
    }
    if (!std::isfinite(force.x) || !std::isfinite(force.y) ||
        !std::isfinite(force.z) || !std::isfinite(worldPoint.x) ||
        !std::isfinite(worldPoint.y) || !std::isfinite(worldPoint.z)) {
        RCBN_ERROR("Cannot apply non-finite point force to \""
                   << cube.getFullPath() << "\"");
        return false;
    }
    if (b3Body_GetType(id) != b3_dynamicBody) return true;
    b3Body_ApplyForce(id, toB3Length(force), toB3Position(worldPoint), true);
    return true;
}


Vector3 Box3DPhysicsBackend::getLinearVelocity(const BaseCube& cube) const {
    const b3BodyId id = bodyId(cube);
    return B3_IS_NON_NULL(id)
        ? fromB3Length(b3Body_GetLinearVelocity(id)) : Vector3();
}

Vector3 Box3DPhysicsBackend::getAngularVelocity(const BaseCube& cube) const {
    const b3BodyId id = bodyId(cube);
    return B3_IS_NON_NULL(id)
        ? fromB3Vector(b3Body_GetAngularVelocity(id)) : Vector3();
}

float Box3DPhysicsBackend::consumeContactImpact(const BaseCube& cube) {
    const auto iterator = m_contactImpacts.find(&cube);
    if (iterator == m_contactImpacts.end()) return 0.0f;
    const float impact = iterator->second;
    m_contactImpacts.erase(iterator);
    return impact;
}

std::optional<float> Box3DPhysicsBackend::getBodyMass(
    const BaseCube& cube
) const {
    const b3BodyId id = bodyId(cube);
    if (B3_IS_NULL(id) || !b3Body_IsValid(id)) {
        RCBN_ERROR(
            "Cannot read Box3D mass for \"" << cube.getFullPath()
            << "\": invalid body"
        );
        return std::nullopt;
    }
    const float mass = b3Body_GetMass(id);
    if (!std::isfinite(mass) || mass <= 0.0f) {
        RCBN_ERROR(
            "Cannot read Box3D mass for \"" << cube.getFullPath()
            << "\": invalid mass=" << mass
        );
        return std::nullopt;
    }
    return mass;
}

std::optional<float> Box3DPhysicsBackend::getPointInverseMass(
    const BaseCube& cube, const Vector3& worldPoint,
    const Vector3& direction) const {
    const b3BodyId id = bodyId(cube);
    if (B3_IS_NULL(id) || !b3Body_IsValid(id)) {
        RCBN_ERROR("Cannot read Box3D point inverse mass for \""
                   << cube.getFullPath() << "\": invalid body");
        return std::nullopt;
    }
    const float pointLengthSquared = worldPoint.lengthSquared();
    const float directionLengthSquared = direction.lengthSquared();
    if (!std::isfinite(pointLengthSquared) ||
        !std::isfinite(directionLengthSquared) ||
        directionLengthSquared <= 0.0f) {
        RCBN_ERROR("Cannot read Box3D point inverse mass for \""
                   << cube.getFullPath()
                   << "\": invalid point or direction");
        return std::nullopt;
    }
    if (b3Body_GetType(id) != b3_dynamicBody) {
        return 0.0f;
    }

    const float directionLength = std::sqrt(directionLengthSquared);
    const b3Vec3 normal{
        direction.x / directionLength,
        direction.y / directionLength,
        direction.z / directionLength,
    };
    const b3Pos point = toB3Position(worldPoint);
    const b3Pos center = b3Body_GetWorldCenterOfMass(id);
    const b3Vec3 r{point.x - center.x, point.y - center.y, point.z - center.z};
    const b3Vec3 angularImpulse{
        r.y * normal.z - r.z * normal.y,
        r.z * normal.x - r.x * normal.z,
        r.x * normal.y - r.y * normal.x,
    };
    const b3Vec3 angularVelocity = b3MulMV(
        b3Body_GetWorldInverseRotationalInertia(id), angularImpulse);
    const float mass = b3Body_GetMass(id);
    const float inverseMass = 1.0f / mass + b3Dot(angularImpulse, angularVelocity);
    if (!std::isfinite(mass) || mass <= 0.0f ||
        !std::isfinite(inverseMass) || inverseMass < 0.0f) {
        RCBN_ERROR("Cannot read Box3D point inverse mass for \""
                   << cube.getFullPath() << "\": invalid result=" << inverseMass);
        return std::nullopt;
    }
    return inverseMass;
}

void Box3DPhysicsBackend::setLinearVelocity(
    BaseCube& cube, const Vector3& velocity) {
    const b3BodyId id = bodyId(cube);
    if (rejectNonFinite(velocity, "setLinearVelocity")) return;
    if (B3_IS_NON_NULL(id)) b3Body_SetLinearVelocity(id, toB3Length(velocity));
}

void Box3DPhysicsBackend::setAngularVelocity(
    BaseCube& cube, const Vector3& velocity) {
    const b3BodyId id = bodyId(cube);
    if (rejectNonFinite(velocity, "setAngularVelocity")) return;
    if (B3_IS_NON_NULL(id)) b3Body_SetAngularVelocity(id, toB3Vector(velocity));
}

void Box3DPhysicsBackend::setGravityEnabled(BaseCube& cube, bool enabled) {
    m_gravityEnabled[&cube] = enabled;
    const b3BodyId id = bodyId(cube);
    if (B3_IS_NON_NULL(id)) b3Body_SetGravityScale(id, enabled ? 1.0f : 0.0f);
}

void Box3DPhysicsBackend::applyLockFlags(BaseCube& cube) {
    const b3BodyId id = bodyId(cube);
    if (B3_IS_NON_NULL(id)) b3Body_SetMotionLocks(id, toB3Locks(cube.LockFlags));
}

void Box3DPhysicsBackend::setCollisionGroupSnapshot(
    std::shared_ptr<const CollisionGroupSnapshot> snapshot) {
    m_collisionGroupSnapshot = std::move(snapshot);
}

void Box3DPhysicsBackend::refreshAllCollisionFilters() {
    for (const BodyEntry& entry : m_bodies) {
        if (B3_IS_NULL(entry.bodyId) || !b3Body_IsValid(entry.bodyId)) continue;
        const int shapeCount = b3Body_GetShapeCount(entry.bodyId);
        if (shapeCount <= 0) continue;
        std::vector<b3ShapeId> shapes(shapeCount);
        b3Body_GetShapes(entry.bodyId, shapes.data(), shapeCount);
        for (b3ShapeId shape : shapes) {
            if (b3Shape_IsSensor(shape)) continue;
            forceShapeRefilter(shape, b3Shape_GetFilter(shape));
        }
    }
}

void Box3DPhysicsBackend::refreshCollisionFilter(BaseCube& cube) {
    const b3BodyId id = bodyId(cube);
    if (B3_IS_NULL(id) || !b3Body_IsValid(id)) return;

    const int shapeCount = b3Body_GetShapeCount(id);
    std::vector<b3ShapeId> shapes(shapeCount);
    b3Body_GetShapes(id, shapes.data(), shapeCount);
    bool changed = false;
    b3ShapeId sensorShape = b3_nullShapeId;
    for (b3ShapeId shape : shapes) {
        if (b3Shape_GetUserData(shape) != &cube) continue;
        b3Filter filter = b3Shape_GetFilter(shape);
        const bool sensor = b3Shape_IsSensor(shape);
        if (sensor) {
            sensorShape = shape;
            continue;
        }
        configureCubeFilter(
            filter,
            false,
            cube.CanCollide,
            cube.CanTouch
        );
        b3Shape_EnableContactEvents(shape, cube.CanCollide);
        b3Shape_EnableHitEvents(shape, cube.CanCollide);
        // Box3D requires the visitor shape to opt into sensor events too.
        // Its filter mask only accepts the dedicated sensor category when
        // CanCollide is false, so this does not create physical contacts.
        b3Shape_EnableSensorEvents(shape, cube.CanTouch);
        forceShapeRefilter(shape, filter);
        changed = true;
    }

    const bool needsSensor = cube.CanTouch && cube.isTouchObserved();
    if (!needsSensor && B3_IS_NON_NULL(sensorShape)) {
        forgetTouchSensor(sensorShape);
        b3DestroyShape(sensorShape, false);
        changed = true;
    } else if (needsSensor && B3_IS_NULL(sensorShape)) {
        auto entry = std::find_if(
            m_bodies.begin(), m_bodies.end(),
            [&](const BodyEntry& value) { return value.cubeRaw == &cube; });
        const auto owner = entry != m_bodies.end() ? entry->cube.lock() : nullptr;
        if (!owner) {
            RCBN_ERROR(
                "Cannot create Touch sensor for \"" << cube.getFullPath()
                << "\": owning BaseCube reference is unavailable"
            );
        } else if (B3_IS_NULL(createCubeShape(
                       id, owner, cube.m_compoundLocalOffset, true))) {
            RCBN_ERROR(
                "Cannot create Touch sensor for \"" << cube.getFullPath()
                << "\": native shape creation failed"
            );
        } else {
            changed = true;
            clearActorFailure(&cube);
        }
    }
    if (changed) b3Body_SetAwake(id, true);
}

bool Box3DPhysicsBackend::isTouchActive(
    const BaseCube& first, const BaseCube& second) const {
    return m_activeTouches.contains(normalizePair(&first, &second));
}

namespace {

template <typename SupportPredicate>
bool hasUpwardContactMatching(b3BodyId body, SupportPredicate&& matchesSupport) {
    if (B3_IS_NULL(body) || !b3Body_IsValid(body)) {
        return false;
    }
    const int shapeCount = b3Body_GetShapeCount(body);
    if (shapeCount <= 0) return false;
    std::vector<b3ShapeId> shapes(shapeCount);
    b3Body_GetShapes(body, shapes.data(), shapeCount);
    for (b3ShapeId bodyShape : shapes) {
        if (b3Shape_IsSensor(bodyShape)) continue;
        const int capacity = b3Shape_GetContactCapacity(bodyShape);
        if (capacity <= 0) continue;
        std::vector<b3ContactData> contacts(capacity);
        const int count = b3Shape_GetContactData(
            bodyShape, contacts.data(), capacity);
        for (int index = 0; index < count; ++index) {
            const b3ContactData& contact = contacts[index];
            const bool bodyIsA = shapeIdsEqual(contact.shapeIdA, bodyShape);
            const b3ShapeId otherShape = bodyIsA
                ? contact.shapeIdB : contact.shapeIdA;
            if (B3_IS_NULL(otherShape) || b3Shape_IsSensor(otherShape) ||
                !matchesSupport(otherShape)) {
                continue;
            }
            for (int manifoldIndex = 0;
                 manifoldIndex < contact.manifoldCount; ++manifoldIndex) {
                const b3Manifold& manifold = contact.manifolds[manifoldIndex];
                const Vector3 normal = fromB3Vector(manifold.normal);
                const float supportToBodyY = bodyIsA ? -normal.y : normal.y;
                if (!std::isfinite(supportToBodyY) || supportToBodyY < 0.5f) {
                    continue;
                }
                for (int pointIndex = 0; pointIndex < manifold.pointCount;
                     ++pointIndex) {
                    const b3ManifoldPoint& point = manifold.points[pointIndex];
                    if (point.separation <= 0.08f &&
                        (point.totalNormalImpulse > 0.0f || point.normalImpulse > 0.0f)) {
                        return true;
                    }
                }
            }
        }
    }
    return false;
}

} // namespace

bool Box3DPhysicsBackend::hasSupportContact(
    const BaseCube& rider, const BaseCube& support) const {
    const b3BodyId riderBody = bodyId(rider);
    const b3BodyId supportBody = bodyId(support);
    if (B3_IS_NULL(riderBody) || B3_IS_NULL(supportBody) ||
        !b3Body_IsValid(riderBody) || !b3Body_IsValid(supportBody)) {
        return false;
    }
    return hasUpwardContactMatching(riderBody, [&](b3ShapeId otherShape) {
        return idsEqual(b3Shape_GetBody(otherShape), supportBody);
    });
}

bool Box3DPhysicsBackend::isSupportedFromBelow(
    const BaseCube& cube, const Instance* excludeRoot) const {
    const b3BodyId id = bodyId(cube);
    if (B3_IS_NULL(id) || !b3Body_IsValid(id)) {
        RCBN_ERROR("Cannot inspect Box3D support contact for \""
                   << cube.getFullPath() << "\": invalid body");
        return false;
    }
    if (b3Body_GetType(id) != b3_dynamicBody) {
        return true;
    }
    const float cubeMass = b3Body_GetMass(id);
    return hasUpwardContactMatching(id, [&](b3ShapeId otherShape) {
        const auto* instance = static_cast<const Instance*>(
            b3Shape_GetUserData(otherShape));
        if (instance && excludeRoot) {
            for (const Instance* current = instance; current;) {
                if (current == excludeRoot) {
                    return false;
                }
                const auto parent = current->Parent.lock();
                current = parent.get();
            }
        }
        const b3BodyId otherBody = b3Shape_GetBody(otherShape);
        if (B3_IS_NULL(otherBody) || !b3Body_IsValid(otherBody)) {
            return false;
        }
        if (b3Body_GetType(otherBody) != b3_dynamicBody) {
            return true;
        }
        const float otherMass = b3Body_GetMass(otherBody);
        return std::isfinite(otherMass) && otherMass >= cubeMass;
    });
}

std::size_t Box3DPhysicsBackend::getTouchSensorShapeCount() const {
    std::size_t result = 0;
    for (const BodyEntry& entry : m_bodies) {
        if (!entry.cubeRaw || B3_IS_NULL(entry.bodyId) ||
            !b3Body_IsValid(entry.bodyId)) {
            continue;
        }
        const int shapeCount = b3Body_GetShapeCount(entry.bodyId);
        std::vector<b3ShapeId> shapes(shapeCount);
        b3Body_GetShapes(entry.bodyId, shapes.data(), shapeCount);
        for (b3ShapeId shape : shapes) {
            if (b3Shape_IsSensor(shape) &&
                b3Shape_GetUserData(shape) == entry.cubeRaw) {
                ++result;
            }
        }
    }
    return result;
}

b3ShapeId Box3DPhysicsBackend::createCubeShape(
    b3BodyId id, const std::shared_ptr<BaseCube>& cube,
    const CFrame& localFrame, bool sensor) {
    if (!cube || B3_IS_NULL(id)) return b3_nullShapeId;

    b3ShapeDef definition = b3DefaultShapeDef();
    definition.userData = cube.get();
    definition.baseMaterial = toB3Material(cube->effectiveMaterial());
    definition.density = sensor ? 0.0f
        : std::max(cube->effectiveMassDensity(), 0.01f) * DENSITY_TO_MKS;
    configureCubeFilter(
        definition.filter,
        sensor,
        cube->CanCollide,
        cube->CanTouch
    );
    definition.enableCustomFiltering = true;
    definition.enableContactEvents = !sensor && cube->CanCollide;
    definition.enableHitEvents = !sensor && cube->CanCollide;
    definition.isSensor = sensor;
    // A sensor query only reports visitor shapes that also enable sensor
    // events. Filter categories still keep those visits out of the solver.
    definition.enableSensorEvents = cube->CanTouch;
    definition.updateBodyMass = !sensor;

    if (cube->getPhysicsShape() == PhysicsShape::Sphere) {
        b3Sphere sphere = {
            toB3Length(localFrame.Position),
            std::max(cube->Size.x * 0.5f * METERS_PER_STUD, B3_LINEAR_SLOP),
        };
        const b3ShapeId shapeId = b3CreateSphereShape(id, &definition, &sphere);
        if (B3_IS_NULL(shapeId))
            reportShapeFailure(cube, ShapeFailureReason::NativeShapeCreation);
        else
            recordShapeSuccess(cube, false);
        return shapeId;
    }

    if (cube->getPhysicsShape() == PhysicsShape::ConvexMesh) {
        const auto source = cube->getConvexVertices();
        const SafeHullResult safeHull = createSafeHull(source, cube->Size);
        if (!safeHull.hull) {
            reportShapeFailure(
                cube, safeHull.usedBoundsFallback
                    ? ShapeFailureReason::NativeShapeCreation
                    : ShapeFailureReason::NoFiniteConvexVertices);
            return b3_nullShapeId;
        }
        const b3ShapeId shapeId = m_createHullShape(
            id, &definition, safeHull.hull, toB3Transform(localFrame), b3Vec3_one);
        b3DestroyHull(safeHull.hull);
        if (B3_IS_NULL(shapeId)) {
            reportShapeFailure(cube, ShapeFailureReason::NativeShapeCreation);
        } else {
            recordShapeSuccess(cube, !safeHull.usedBoundsFallback);
            if (safeHull.usedBoundsFallback) reportBoundsFallback(cube);
        }
        return shapeId;
    }

    const b3BoxHull box = b3MakeBoxHull(
        std::max(cube->Size.x * 0.5f * METERS_PER_STUD, B3_LINEAR_SLOP),
        std::max(cube->Size.y * 0.5f * METERS_PER_STUD, B3_LINEAR_SLOP),
        std::max(cube->Size.z * 0.5f * METERS_PER_STUD, B3_LINEAR_SLOP));
    const b3ShapeId shapeId = m_createHullShape(
        id, &definition, &box.base, toB3Transform(localFrame), b3Vec3_one);
    if (B3_IS_NULL(shapeId))
        reportShapeFailure(cube, ShapeFailureReason::NativeShapeCreation);
    else
        recordShapeSuccess(cube, false);
    return shapeId;
}

const Box3DPhysicsBackend::BuoyancyProxy*
Box3DPhysicsBackend::getBuoyancyProxy(const BaseCube& cube) {
    const PhysicsShape shape = cube.getPhysicsShape();
    auto cached = m_buoyancyProxyCache.find(&cube);
    if (cached != m_buoyancyProxyCache.end() &&
        cached->second.shape == shape && cached->second.size == cube.Size)
        return &cached->second;

    BuoyancyProxy proxy;
    proxy.shape = shape;
    proxy.size = cube.Size;
    if (shape == PhysicsShape::Box) {
        proxy.vertices = {
            {-0.5f, -0.5f, -0.5f}, {0.5f, -0.5f, -0.5f},
            {0.5f, 0.5f, -0.5f}, {-0.5f, 0.5f, -0.5f},
            {-0.5f, -0.5f, 0.5f}, {0.5f, -0.5f, 0.5f},
            {0.5f, 0.5f, 0.5f}, {-0.5f, 0.5f, 0.5f},
        };
        proxy.faces = {
            {0, 3, 2, 1}, {4, 5, 6, 7}, {0, 1, 5, 4},
            {3, 7, 6, 2}, {0, 4, 7, 3}, {1, 2, 6, 5},
        };
    } else if (shape == PhysicsShape::ConvexMesh) {
        const auto source = cube.getConvexVertices();
        const SafeHullResult safeHull =
            createSafeHull(source, Vector3(1.0f, 1.0f, 1.0f));
        if (safeHull.hull) {
            const b3Vec3* hullPoints = b3GetHullPoints(safeHull.hull);
            const b3HullHalfEdge* edges = b3GetHullEdges(safeHull.hull);
            const b3HullFace* faces = b3GetHullFaces(safeHull.hull);
            for (int index = 0; index < safeHull.hull->vertexCount; ++index)
                proxy.vertices.push_back(fromB3Length(hullPoints[index]));
            for (int faceIndex = 0; faceIndex < safeHull.hull->faceCount;
                 ++faceIndex) {
                std::vector<int> face;
                const uint8_t first = faces[faceIndex].edge;
                uint8_t edge = first;
                do {
                    face.push_back(edges[edge].origin);
                    edge = edges[edge].next;
                } while (edge != first && face.size() <=
                         static_cast<size_t>(safeHull.hull->edgeCount));
                if (face.size() >= 3) proxy.faces.push_back(std::move(face));
            }
            b3DestroyHull(safeHull.hull);
        }
    } else if (shape == PhysicsShape::Sphere) {
        const float golden = (1.0f + std::sqrt(5.0f)) * 0.5f;
        proxy.vertices = {
            {-1, golden, 0}, {1, golden, 0}, {-1, -golden, 0}, {1, -golden, 0},
            {0, -1, golden}, {0, 1, golden}, {0, -1, -golden}, {0, 1, -golden},
            {golden, 0, -1}, {golden, 0, 1}, {-golden, 0, -1}, {-golden, 0, 1},
        };
        for (Vector3& vertex : proxy.vertices)
            vertex = vertex.normalize() * 0.5f;
        proxy.faces = {
            {0,11,5},{0,5,1},{0,1,7},{0,7,10},{0,10,11},
            {1,5,9},{5,11,4},{11,10,2},{10,7,6},{7,1,8},
            {3,9,4},{3,4,2},{3,2,6},{3,6,8},{3,8,9},
            {4,9,5},{2,4,11},{6,2,10},{8,6,7},{9,8,1},
        };
        for (int subdivision = 0; subdivision < 2; ++subdivision) {
            std::unordered_map<std::uint64_t, int> midpointCache;
            std::vector<std::vector<int>> subdivided;
            auto midpoint = [&](int first, int second) {
                const std::uint32_t low =
                    static_cast<std::uint32_t>(std::min(first, second));
                const std::uint32_t high =
                    static_cast<std::uint32_t>(std::max(first, second));
                const std::uint64_t key =
                    (static_cast<std::uint64_t>(low) << 32) | high;
                auto found = midpointCache.find(key);
                if (found != midpointCache.end()) return found->second;
                const int index = static_cast<int>(proxy.vertices.size());
                proxy.vertices.push_back(
                    ((proxy.vertices[first] + proxy.vertices[second]) * 0.5f)
                        .normalize() * 0.5f);
                midpointCache[key] = index;
                return index;
            };
            for (const auto& face : proxy.faces) {
                const int a = midpoint(face[0], face[1]);
                const int b = midpoint(face[1], face[2]);
                const int c = midpoint(face[2], face[0]);
                subdivided.push_back({face[0], a, c});
                subdivided.push_back({face[1], b, a});
                subdivided.push_back({face[2], c, b});
                subdivided.push_back({a, b, c});
            }
            proxy.faces = std::move(subdivided);
        }
    }

    orientFaces(proxy.vertices, proxy.faces);
    volumeAndCentroid(
        makeFacePolyhedron(proxy.vertices, proxy.faces),
        proxy.normalizedVolume, proxy.normalizedCentroid);
    if (shape == PhysicsShape::Sphere && proxy.normalizedVolume > CLIP_EPSILON) {
        const float analyticalSphereVolume =
            4.0f / 3.0f * pi * 0.5f * 0.5f * 0.5f;
        proxy.volumeCorrection =
            analyticalSphereVolume / proxy.normalizedVolume;
    }
    if (proxy.vertices.empty() || proxy.faces.empty() ||
        !(proxy.normalizedVolume > CLIP_EPSILON))
        return nullptr;
    auto inserted =
        m_buoyancyProxyCache.insert_or_assign(&cube, std::move(proxy)).first;
    return &inserted->second;
}

PhysicsActorCreationResult Box3DPhysicsBackend::createActor(
    const std::shared_ptr<BaseCube>& cube) {
    using Result = PhysicsActorCreationResult;
    if (!cube) {
        RCBN_ERROR("Cannot create a Box3D actor for a null Cube");
        return Result::InvalidDescriptor;
    }
    auto fail = [&](Result result) {
        reportActorFailure(cube, result);
        return result;
    };
    if (!isAvailable()) return fail(Result::Unavailable);
    if (cube->m_physicsOwner && cube->m_physicsOwner != m_facade)
        return fail(Result::ForeignOwner);
    if (hasBody(*cube)) return Result::AlreadyExists;
    if (!Physics::isValidCubeDescriptor(*cube)) return fail(Result::InvalidDescriptor);
    const CFrame world = cube->getWorldCFrame();
    b3BodyDef definition = b3DefaultBodyDef();
    definition.type = cube->Anchored ? b3_kinematicBody : b3_dynamicBody;
    definition.position = toB3Position(world.Position);
    definition.rotation = toB3Quaternion(world.Rotation);
    definition.userData = cube.get();
    definition.motionLocks = toB3Locks(cube->LockFlags);
    definition.isBullet = cube->CollisionDetection == CCDMode::Bullet;
    const b3BodyId id = m_createBody(m_worldId, &definition);
    if (B3_IS_NULL(id)) return fail(Result::BodyFailed);
    const b3ShapeId shape = createCubeShape(id, cube, CFrame());
    if (B3_IS_NULL(shape)) {
        b3DestroyBody(id);
        return fail(Result::ShapeFailed);
    }
    if (cube->CanTouch && cube->isTouchObserved() &&
        B3_IS_NULL(createCubeShape(id, cube, CFrame(), true))) {
        b3DestroyBody(id);
        return fail(Result::SensorFailed);
    }
    assignBody(*cube, id, CFrame());
    m_bodies.push_back({cube, cube.get(), id, false, world, true});
    if (cube->IsA("LiquidCube"))
        m_liquids.push_back(std::static_pointer_cast<LiquidCube>(cube));
    clearActorFailure(cube.get());
    return Result::Created;
}

void Box3DPhysicsBackend::recreateActor(const std::shared_ptr<BaseCube>& cube) {
    if (!cube) return;
    m_buoyancyProxyCache.erase(cube.get());
    const b3BodyId oldId = bodyId(*cube);
    if (B3_IS_NULL(oldId)) {
        createActor(cube);
        return;
    }

    std::vector<std::shared_ptr<BaseCube>> shared;
    for (const BodyEntry& entry : m_bodies) {
        if (!idsEqual(entry.bodyId, oldId)) continue;
        if (auto value = entry.cube.lock()) shared.push_back(value);
    }
    if (shared.size() > 1) {
        rebuildAssembly(shared);
        return;
    }

    const Vector3 linear = getLinearVelocity(*cube);
    const Vector3 angular = fromB3Vector(b3Body_GetAngularVelocity(oldId));
    const CFrame pose = bodyWorldFrame(oldId);
    const float linearDamping = b3Body_GetLinearDamping(oldId);
    const float angularDamping = b3Body_GetAngularDamping(oldId);
    const float gravityScale = b3Body_GetGravityScale(oldId);
    const bool awake = b3Body_IsAwake(oldId);

    // 旧bodyを保持したままdisabled bodyへ全shapeを構築する。shape生成に
    // 失敗した場合は新bodyだけを捨て、旧handleとconstraintを維持する。
    b3BodyDef definition = b3DefaultBodyDef();
    definition.type = cube->Anchored ? b3_kinematicBody : b3_dynamicBody;
    definition.position = toB3Position(pose.Position);
    definition.rotation = toB3Quaternion(pose.Rotation);
    definition.userData = cube.get();
    definition.motionLocks = toB3Locks(cube->LockFlags);
    definition.isBullet = cube->CollisionDetection == CCDMode::Bullet;
    const b3BodyId replacement = b3CreateBody(m_worldId, &definition);
    if (B3_IS_NULL(replacement)) {
        RCBN_ERROR("Box3D body replacement allocation failed; old body retained: "
                   << cube->Name);
        return;
    }
    b3Body_Disable(replacement);
    const b3ShapeId replacementShape =
        createCubeShape(replacement, cube, CFrame());
    if (B3_IS_NULL(replacementShape)) {
        b3DestroyBody(replacement);
        return;
    }
    if (cube->CanTouch && cube->isTouchObserved() &&
        B3_IS_NULL(createCubeShape(replacement, cube, CFrame(), true))) {
        b3DestroyBody(replacement);
        return;
    }
    if (!rejectNonFinite(linear, "recreateActor linearVelocity"))
        b3Body_SetLinearVelocity(replacement, toB3Length(linear));
    if (!rejectNonFinite(angular, "recreateActor angularVelocity"))
        b3Body_SetAngularVelocity(replacement, toB3Vector(angular));
    b3Body_SetLinearDamping(replacement, linearDamping);
    b3Body_SetAngularDamping(replacement, angularDamping);
    b3Body_SetGravityScale(replacement, gravityScale);

    const auto gravitySetting = m_gravityEnabled.find(cube.get());
    const bool hadGravitySetting = gravitySetting != m_gravityEnabled.end();
    const bool explicitGravity = hadGravitySetting && gravitySetting->second;
    const bool preserveBoundsWarning =
        m_boundsFallbackWarnings.contains(cube.get());
    removeCube(cube);
    if (preserveBoundsWarning) {
        m_boundsFallbackWarnings.insert(cube.get());
        m_shapeLogOwners[cube.get()] = cube;
    }
    assignBody(*cube, replacement, CFrame());
    m_bodies.push_back({cube, cube.get(), replacement, false, pose, true});
    if (cube->IsA("LiquidCube"))
        m_liquids.push_back(std::static_pointer_cast<LiquidCube>(cube));
    if (hadGravitySetting) m_gravityEnabled[cube.get()] = explicitGravity;
    b3Body_Enable(replacement);
    if (!awake && !cube->Anchored) b3Body_SetAwake(replacement, false);
    clearActorFailure(cube.get());
}

void Box3DPhysicsBackend::removeCube(const std::shared_ptr<BaseCube>& cube) {
    if (!cube) return;
    m_liquids.erase(
        std::remove_if(
            m_liquids.begin(), m_liquids.end(),
            [&](const std::weak_ptr<LiquidCube>& value) {
                auto liquid = value.lock();
                return !liquid || liquid.get() == cube.get();
            }),
        m_liquids.end());
    m_buoyancyProxyCache.erase(cube.get());
    m_gravityEnabled.erase(cube.get());
    clearShapeLogState(cube.get());
    std::vector<std::shared_ptr<Instance>> attachedConstraints;
    for (const ConstraintEntry& entry : m_constraints) {
        auto value = entry.constraint.lock();
        if (!value) continue;
        std::shared_ptr<BaseCube> first;
        std::shared_ptr<BaseCube> second;
        if (value->IsA("Weld")) {
            auto c = std::static_pointer_cast<Weld>(value);
            first = c->m_cube0.lock(); second = c->m_cube1.lock();
        } else if (value->IsA("Rope")) {
            auto c = std::static_pointer_cast<Rope>(value);
            first = c->m_cube0.lock(); second = c->m_cube1.lock();
        } else if (value->IsA("Spring") || value->IsA("PrismaticConstraint")) {
            auto c = std::static_pointer_cast<PhysicsConstraint>(value);
            first = c->m_cube0.lock(); second = c->m_cube1.lock();
        } else if (value->IsA("Rod")) {
            auto c = std::static_pointer_cast<Rod>(value);
            first = c->m_cube0.lock(); second = c->m_cube1.lock();
        } else if (value->IsA("BallSocket")) {
            auto c = std::static_pointer_cast<BallSocket>(value);
            first = c->m_cube0.lock(); second = c->m_cube1.lock();
        } else if (value->IsA("Motor")) {
            auto c = std::static_pointer_cast<Motor>(value);
            first = c->m_cube0.lock(); second = c->m_cube1.lock();
        } else if (value->IsA("Motor6D")) {
            auto c = std::static_pointer_cast<Motor6D>(value);
            first = c->m_cube0.lock(); second = c->m_cube1.lock();
        } else if (value->IsA("Gyro")) {
            auto c = std::static_pointer_cast<Gyro>(value);
            first = c->m_cube0.lock();
        }
        if (first == cube || second == cube) attachedConstraints.push_back(value);
    }
    for (const NoCollisionEntry& entry : m_noCollisionEntries) {
        auto value = entry.constraint.lock();
        if (value && (entry.cube0.lock() == cube || entry.cube1.lock() == cube))
            attachedConstraints.push_back(value);
    }
    for (const auto& value : attachedConstraints) removeConstraint(value);

    const b3BodyId oldId = bodyId(*cube);
    assignBody(*cube, b3_nullBodyId, CFrame());

    m_bodies.erase(
        std::remove_if(m_bodies.begin(), m_bodies.end(),
            [&](const BodyEntry& entry) {
                return entry.cubeRaw == cube.get() || entry.cube.lock() == cube;
            }),
        m_bodies.end());
    if (B3_IS_NULL(oldId)) return;

    std::vector<std::shared_ptr<BaseCube>> survivors;
    for (BodyEntry& entry : m_bodies) {
        if (!idsEqual(entry.bodyId, oldId)) continue;
        if (auto value = entry.cube.lock()) survivors.push_back(value);
    }
    if (survivors.empty()) {
        if (b3Body_IsValid(oldId)) b3DestroyBody(oldId);
    } else {
        // old body が生きている間に姿勢と速度を保存し、移動した
        // member の shape を除いた compound へ一度で差し替える。
        rebuildAssembly(survivors);
    }
}

void Box3DPhysicsBackend::onCubeDestroyed(BaseCube& cube) {
    for (auto it = m_activeTouches.begin(); it != m_activeTouches.end();) {
        if (it->first == &cube || it->second == &cube)
            it = m_activeTouches.erase(it);
        else
            ++it;
    }
    m_touchPairRecords.erase(
        std::remove_if(m_touchPairRecords.begin(), m_touchPairRecords.end(),
            [&](const TouchPairRecord& record) {
                return record.cubes.first == &cube || record.cubes.second == &cube;
            }),
        m_touchPairRecords.end());
    m_buoyancyProxyCache.erase(&cube);
    m_liquids.erase(
        std::remove_if(
            m_liquids.begin(),
            m_liquids.end(),
            [&](const std::weak_ptr<LiquidCube>& value) {
                auto liquid = value.lock();
                return !liquid || liquid.get() == &cube;
            }),
        m_liquids.end());
    m_gravityEnabled.erase(&cube);
    clearShapeLogState(&cube);
    const b3BodyId oldId = bodyId(cube);
    if (B3_IS_NON_NULL(oldId)) {
        const int shapeCount = b3Body_GetShapeCount(oldId);
        std::vector<b3ShapeId> shapes(shapeCount);
        b3Body_GetShapes(oldId, shapes.data(), shapeCount);
        for (b3ShapeId shapeId : shapes) {
            if (b3Shape_GetUserData(shapeId) == &cube)
                b3Shape_SetUserData(shapeId, nullptr);
        }
        if (b3Body_GetUserData(oldId) == &cube)
            b3Body_SetUserData(oldId, nullptr);
    }
    assignBody(cube, b3_nullBodyId, CFrame());
    m_bodies.erase(
        std::remove_if(m_bodies.begin(), m_bodies.end(),
            [&](const BodyEntry& entry) { return entry.cubeRaw == &cube; }),
        m_bodies.end());
    if (B3_IS_NULL(oldId)) return;
    std::vector<std::shared_ptr<BaseCube>> survivors;
    for (const BodyEntry& entry : m_bodies) {
        if (!idsEqual(entry.bodyId, oldId)) continue;
        if (auto value = entry.cube.lock()) survivors.push_back(value);
    }
    if (survivors.empty()) {
        if (b3Body_IsValid(oldId)) b3DestroyBody(oldId);
    } else {
        rebuildAssembly(survivors);
    }
}

void Box3DPhysicsBackend::destroyUniqueBodies() {
    std::set<std::uint64_t> destroyed;
    for (BodyEntry& entry : m_bodies) {
        if (B3_IS_NULL(entry.bodyId)) continue;
        const std::uint64_t stored = b3StoreBodyId(entry.bodyId);
        if (destroyed.insert(stored).second && b3Body_IsValid(entry.bodyId))
            b3DestroyBody(entry.bodyId);
        if (auto cube = entry.cube.lock()) {
            assignBody(*cube, b3_nullBodyId, CFrame());
        }
        entry.bodyId = b3_nullBodyId;
    }
    m_bodies.clear();
    m_gravityEnabled.clear();
    m_boundsFallbackWarnings.clear();
    m_shapeFailureWarnings.clear();
    m_actorFailures.clear();
    m_shapeLogOwners.clear();
}

void Box3DPhysicsBackend::clearCubes() {
    m_pendingContacts.clear();
    m_pendingTouches.clear();
    m_pendingTouchEnds.clear();
    m_activeTouches.clear();
    m_touchPairRecords.clear();
    m_contactImpacts.clear();
    for (ConstraintEntry& entry : m_constraints) {
        if (auto value = entry.constraint.lock()) clearConstraintHandle(*value);
        if (B3_IS_NON_NULL(entry.jointId) && b3Joint_IsValid(entry.jointId))
            b3DestroyJoint(entry.jointId, false);
        if (B3_IS_NON_NULL(entry.auxiliaryBodyId) &&
            b3Body_IsValid(entry.auxiliaryBodyId))
            b3DestroyBody(entry.auxiliaryBodyId);
    }
    m_constraints.clear();
    m_jointFailures.clear();
    for (NoCollisionEntry& entry : m_noCollisionEntries) {
        if (auto value = entry.constraint.lock()) clearConstraintHandle(*value);
    }
    m_noCollisionEntries.clear();
    rebuildNoCollisionSnapshot();
    m_pendingKinematicTargets.clear();
    destroyUniqueBodies();
    m_buoyancyProxyCache.clear();
    m_liquids.clear();
    m_buoyancyNormalizedVerticesScratch.clear();
}

void Box3DPhysicsBackend::syncCube(BaseCube& cube) {
    const b3BodyId id = bodyId(cube);
    if (B3_IS_NULL(id)) return;

    const auto entry = std::find_if(
        m_bodies.begin(),
        m_bodies.end(),
        [&](const BodyEntry& value) {
            return value.cubeRaw == &cube;
        });
    if (entry == m_bodies.end()) {
        RCBN_ERROR(
            "Cannot synchronize Box3D cube \"" << cube.getFullPath()
            << "\": native body exists without a BodyEntry");
        return;
    }
    syncCubeWithBodyState(cube, *entry);
}

void Box3DPhysicsBackend::syncCubeWithBodyState(
    BaseCube& cube,
    BodyEntry& entry) {
    const b3BodyId id = entry.bodyId;
    if (cube.Anchored) {
        if (entry.sharesBody || m_pendingKinematicTargets.contains(b3StoreBodyId(id))) {
            // Weld compound は body pose を物理側の正として member へ反映する。
            const CFrame memberWorld =
                bodyWorldFrame(id) * cube.m_compoundLocalOffset;
            syncCubeWorldCFramePreservingAttachments(cube, memberWorld);
            entry.synchronizedWorldCFrame = memberWorld;
            entry.hasSynchronizedWorldCFrame = true;
            return;
        }
        const CFrame cubeWorld = cube.getWorldCFrame();
        if (entry.hasSynchronizedWorldCFrame &&
            sameCFrame(cubeWorld, entry.synchronizedWorldCFrame)) {
            return;
        }
        const CFrame bodyTarget = cubeWorld * cube.m_compoundLocalOffset.inverse();
        if (rejectNonFinite(bodyTarget, "setTargetTransform")) return;
        b3WorldTransform target = {
            toB3Position(bodyTarget.Position),
            toB3Quaternion(bodyTarget.Rotation),
        };
        b3Body_SetTargetTransform(id, target, FIXED_STEP, true);
        entry.synchronizedWorldCFrame = cubeWorld;
        entry.hasSynchronizedWorldCFrame = true;
        return;
    }
    const CFrame memberWorld = bodyWorldFrame(id) * cube.m_compoundLocalOffset;
    syncCubeWorldCFramePreservingAttachments(cube, memberWorld);
    entry.synchronizedWorldCFrame = memberWorld;
    entry.hasSynchronizedWorldCFrame = true;
}

void Box3DPhysicsBackend::syncAllCubes() {
    // 1. 同期が要るボディの判定(読み取りのみなので並列)。大半が静止しているシーンで、
    //    全ボディに対してロックや姿勢計算を行わないようにする。
    constexpr std::size_t CHUNK_SIZE = 4096;
    const std::size_t bodyCount = m_bodies.size();
    const std::size_t chunkCount = (bodyCount + CHUNK_SIZE - 1) / CHUNK_SIZE;
    m_syncNeeded.assign(bodyCount, 0);
    ThreadPool::get().parallelFor(chunkCount, [&](std::size_t chunk) {
        const std::size_t end = std::min(bodyCount, (chunk + 1) * CHUNK_SIZE);
        for (std::size_t i = chunk * CHUNK_SIZE; i < end; ++i) {
            const BodyEntry& entry = m_bodies[i];
            const BaseCube* cube = entry.cubeRaw;
            if (!cube || entry.cube.expired() || B3_IS_NULL(entry.bodyId) ||
                !b3Body_IsValid(entry.bodyId)) {
                continue;
            }
            bool needed = true;
            if (!entry.hasSynchronizedWorldCFrame || entry.sharesBody ||
                m_pendingKinematicTargets.contains(b3StoreBodyId(entry.bodyId))) {
                needed = true;
            } else if (cube->Anchored) {
                // 物理側へは、グラフ側の姿勢が前回同期から変わったときだけ反映する。
                needed = !sameCFrame(cube->getWorldCFrame(), entry.synchronizedWorldCFrame);
            } else {
                // 動的ボディは、眠っていれば動かない(姿勢は前回の同期のまま)。ただし
                // 眠りに入ったステップの最終姿勢は未同期なので、前回起きていたなら同期する。
                needed = entry.awakeAtLastSync || b3Body_IsAwake(entry.bodyId);
            }
            m_syncNeeded[i] = needed ? 1 : 0;
        }
    });

    // 2. 必要なものだけを直列で同期する(Box3D APIとグラフ書き込みを伴う)。
    for (std::size_t i = 0; i < bodyCount; ++i) {
        if (!m_syncNeeded[i]) continue;
        BodyEntry& entry = m_bodies[i];
        auto cube = entry.cube.lock();
        if (!cube || B3_IS_NULL(entry.bodyId) || !b3Body_IsValid(entry.bodyId)) continue;
        syncCubeWithBodyState(*cube, entry);
        entry.awakeAtLastSync = b3Body_IsAwake(entry.bodyId);
    }
    std::erase_if(m_pendingKinematicTargets, [](const auto& target) {
        return target.second.remainingSeconds < 0.0f;
    });
}

void Box3DPhysicsBackend::moveWeldAssembly(
    const std::shared_ptr<BaseCube>& member, const CFrame& worldCFrame) {
    if (!member) return;

    std::vector<std::shared_ptr<BaseCube>> assembly{member};
    if (auto* workspace = member->findFirstAncestorWorkspace())
        assembly = Weld::collectAssembly(member, *workspace);

    const CFrame before = member->getWorldCFrame();
    const CFrame delta = worldCFrame * before.inverse();
    for (const auto& cube : assembly)
        if (cube) {
            syncCubeWorldCFramePreservingAttachments(
                *cube, delta * cube->getWorldCFrame());
        }

    const b3BodyId id = bodyId(*member);
    if (B3_IS_NULL(id)) return;
    const CFrame target = worldCFrame * member->m_compoundLocalOffset.inverse();
    if (rejectNonFinite(target, "setAssemblyWorldCFrame")) return;
    m_pendingKinematicTargets.erase(b3StoreBodyId(id));
    b3Body_SetTransform(id, toB3Position(target.Position), toB3Quaternion(target.Rotation));
    b3Body_SetLinearVelocity(id, b3Vec3_zero);
    b3Body_SetAngularVelocity(id, b3Vec3_zero);
}

void Box3DPhysicsBackend::enqueueResize(const std::shared_ptr<BaseCube>& cube) {
    recreateActor(cube);
}

void Box3DPhysicsBackend::enqueueSetRotation(
    const std::shared_ptr<BaseCube>& cube, Quaternion) {
    if (!cube) return;
    const b3BodyId id = bodyId(*cube);
    if (B3_IS_NULL(id)) return;
    const CFrame cubeWorld = cube->getWorldCFrame();
    const CFrame bodyWorld = cubeWorld * cube->m_compoundLocalOffset.inverse();
    if (rejectNonFinite(bodyWorld, "enqueueSetRotation")) return;
    b3Body_SetTransform(
        id, toB3Position(bodyWorld.Position), toB3Quaternion(bodyWorld.Rotation));
}

namespace {

// Force.RelativeTo==Local のとき、親BaseCubeのワールド姿勢で回転させたベクトルを返す。
Vector3 resolveForceVector(const Force& force, const BaseCube& owner,
                           const Vector3& value) {
    if (force.RelativeTo != ForceSpace::Local) return value;
    return owner.getWorldCFrame().Rotation.rotate(value);
}

Quaternion forceFrame(const Force& force, const BaseCube& owner) {
    if (force.RelativeTo != ForceSpace::Local) return Quaternion();
    return owner.getWorldCFrame().Rotation;
}

// mask==0 の軸は current を維持する。mask は frame 軸系で解釈する(World=単位)。
b3Vec3 applyAngularAxisMask(b3Vec3 target, b3Vec3 current,
                            const Vector3& mask, const Quaternion& frame) {
    const Quaternion inverse = frame.conjugate();
    Vector3 localTarget  = inverse.rotate(fromB3Vector(target));
    const Vector3 localCurrent = inverse.rotate(fromB3Vector(current));
    if (mask.x == 0.0f) localTarget.x = localCurrent.x;
    if (mask.y == 0.0f) localTarget.y = localCurrent.y;
    if (mask.z == 0.0f) localTarget.z = localCurrent.z;
    return toB3Vector(frame.rotate(localTarget));
}

} // namespace

void Box3DPhysicsBackend::applyForces() {
    m_yawForceDiagnostics.clear();
    m_forceBodyStates.clear();
    const bool hasGravityOverride = std::any_of(
        m_gravityEnabled.begin(),
        m_gravityEnabled.end(),
        [](const auto& entry) { return !entry.second; });
    // setGravityEnabled(true) is an explicit write of the default state and
    // does not require a per-body maintenance pass. Only disabled gravity or
    // an active Force requires the expensive body grouping below.
    if (!hasGravityOverride && !hasEnabledForce(false)) return;
    std::unordered_map<std::uint64_t, std::size_t> stateByBody;
    stateByBody.reserve(m_bodies.size());
    for (const BodyEntry& bodyEntry : m_bodies) {
        const b3BodyId id = bodyEntry.bodyId;
        if (B3_IS_NULL(id) || !b3Body_IsValid(id) ||
            b3Body_GetType(id) != b3_dynamicBody) continue;
        const std::uint64_t bodyKey = b3StoreBodyId(id);
        auto [stateIt, inserted] = stateByBody.emplace(
            bodyKey,
            m_forceBodyStates.size());
        if (inserted) {
            m_forceBodyStates.push_back({});
            m_forceBodyStates.back().bodyId = id;
        }
        ForceBodyState& state = m_forceBodyStates[stateIt->second];

        {
            const BodyEntry& entry = bodyEntry;
            auto member = entry.cube.lock();
            if (!member) continue;
            if (const auto gravity = m_gravityEnabled.find(member.get());
                gravity != m_gravityEnabled.end())
                state.gravityEnabled = state.gravityEnabled && gravity->second;
            for (const auto& [name, child] : member->children) {
                (void)name;
                if (!child || !child->IsA("Force")) continue;
                const auto* force = static_cast<const Force*>(child.get());
                if (force->Name == "YawForce") {
                    m_yawForceDiagnostics.push_back({
                        member.get(),
                        force,
                        id,
                    });
                    state.yawForceDiagnosticIndices.push_back(
                        m_yawForceDiagnostics.size() - 1);
                }
                if (!force->Enabled) continue;
                if (!force->MaintainVelocity) {
                    state.additiveForces.push_back({
                        force,
                        resolveForceVector(*force, *member, force->Value)});
                } else if (force->Torque) {
                    state.maintainAngular = true;
                    state.angularTarget =
                        resolveForceVector(*force, *member, force->Value);
                    state.angularAxisMask = force->AxisMask;
                    state.angularMaskFrame = forceFrame(*force, *member);
                } else {
                    state.maintainLinear = true;
                    state.linearTarget =
                        resolveForceVector(*force, *member, force->Value);
                }
            }
        }
    }

    std::unordered_map<Instance*, std::vector<std::shared_ptr<BaseCube>>>
        yawRigBodiesCache;
    for (ForceBodyState& state : m_forceBodyStates) {
        const b3BodyId id = state.bodyId;
        // MaintainVelocityは対象系の重力・浮力・加算Force/Torqueより
        // 優先する。shared body内のどのmemberから指定されても同じ。
        b3Body_SetGravityScale(
            id, state.gravityEnabled && !state.maintainLinear ? 1.0f : 0.0f);
        for (const ResolvedForce& resolved : state.additiveForces) {
            const Vector3& value = resolved.worldValue;
            if (rejectNonFinite(value, "Force value")) continue;
            if (resolved.force->Torque) {
                if (state.maintainAngular) continue;
                b3Body_ApplyTorque(
                    id, {value.x * TORQUE_TO_MKS,
                         value.y * TORQUE_TO_MKS,
                         value.z * TORQUE_TO_MKS}, true);
            } else {
                if (state.maintainLinear) continue;
                b3Body_ApplyForceToCenter(id, toB3Length(value), true);
            }
        }
        if (state.maintainLinear &&
            !rejectNonFinite(state.linearTarget, "Force MaintainVelocity linear"))
            b3Body_SetLinearVelocity(id, toB3Length(state.linearTarget));

        if (state.maintainAngular) {
            const b3Vec3 currentAngularVelocity =
                b3Body_GetAngularVelocity(id);

            b3Vec3 targetAngularVelocity =
                toB3Vector(state.angularTarget);

            // @RadiantBird 2026/09/13:
            // MaintainVelocity used to replace X/Y/Z together.
            // Preserve unmasked axes so a character can use Force for
            // deterministic yaw while Gyro still controls physical pitch
            // and roll.
            targetAngularVelocity = applyAngularAxisMask(
                targetAngularVelocity, currentAngularVelocity,
                state.angularAxisMask, state.angularMaskFrame);

            if (!rejectNonFinite(targetAngularVelocity, "Force MaintainVelocity angular"))
                b3Body_SetAngularVelocity(
                    id,
                    targetAngularVelocity
                );
        }

        const float preStepAngularVelocityY =
            b3Body_GetAngularVelocity(id).y;
        for (const std::size_t diagnosticIndex :
             state.yawForceDiagnosticIndices) {
            auto& diagnostic = m_yawForceDiagnostics[diagnosticIndex];
            diagnostic.preStepAngularVelocityY = preStepAngularVelocityY;
        }

        for (const std::size_t diagnosticIndex :
             state.yawForceDiagnosticIndices) {
            const auto& diagnostic = m_yawForceDiagnostics[diagnosticIndex];
            if (!diagnostic.owner || !diagnostic.force ||
                !diagnostic.force->Enabled || !diagnostic.force->Torque ||
                !diagnostic.force->MaintainVelocity)
                continue;

            auto model = diagnostic.owner->Parent.lock();
            if (!model) continue;
            auto [cacheIt, inserted] = yawRigBodiesCache.try_emplace(model.get());
            if (inserted)
                cacheIt->second = CharacterRig::collectR6Bodies(model.get());
            for (const auto& body : cacheIt->second) {
                if (!body) continue;
                const b3BodyId bodyIdValue = bodyId(*body);
                if (B3_IS_NULL(bodyIdValue) || !b3Body_IsValid(bodyIdValue) ||
                    b3Body_GetType(bodyIdValue) != b3_dynamicBody)
                    continue;
                b3Vec3 angularVelocity =
                    b3Body_GetAngularVelocity(bodyIdValue);
                angularVelocity.y = toB3Vector(resolveForceVector(
                    *diagnostic.force, *diagnostic.owner,
                    diagnostic.force->Value)).y;
                if (rejectNonFinite(angularVelocity, "Yaw force rig angular velocity")) continue;
                b3Body_SetAngularVelocity(bodyIdValue, angularVelocity);
            }
        }
    }
}

bool Box3DPhysicsBackend::hasEnabledForce(bool maintainVelocityOnly) const {
    if (m_updateWorkspace) {
        // Workspaceが登録時に集めたForceを使う（全ボディのlockと子走査を避ける）。
        // 親Cubeがボディを持たないForceでもtrueになりうるが、その場合は後段の
        // 本処理が実際のボディ単位で判定するので、遅くなるだけで結果は変わらない。
        for (const Force* force : m_updateWorkspace->getRenderForces()) {
            if (!force || !force->Enabled) continue;
            if (!maintainVelocityOnly || force->MaintainVelocity) return true;
        }
        return false;
    }
    for (const BodyEntry& entry : m_bodies) {
        auto member = entry.cube.lock();
        if (!member) continue;
        for (const auto& [name, child] : member->children) {
            (void)name;
            if (!child || !child->IsA("Force")) continue;
            const auto* force = static_cast<const Force*>(child.get());
            if (!force->Enabled) continue;
            if (!maintainVelocityOnly || force->MaintainVelocity)
                return true;
        }
    }
    return false;
}

void Box3DPhysicsBackend::applyMaintainedVelocities() {
    for (const ForceBodyState& state : m_forceBodyStates) {
        const b3BodyId id = state.bodyId;
        if (B3_IS_NULL(id) || !b3Body_IsValid(id) ||
            b3Body_GetType(id) != b3_dynamicBody)
            continue;
        // @RadiantBird 2026/09/13:
        // MaintainVelocity is authoritative. Box3D contacts,
        // friction and constraints are allowed to solve normally,
        // then the requested maintained velocity is restored after
        // the solver has finished.
        if (state.maintainLinear &&
            !rejectNonFinite(state.linearTarget, "Force MaintainVelocity linear restore")) {
            b3Body_SetLinearVelocity(
                id,
                toB3Length(state.linearTarget)
            );
        }

        if (state.maintainAngular) {
            const b3Vec3 currentAngularVelocity =
                b3Body_GetAngularVelocity(id);

            b3Vec3 targetAngularVelocity =
                toB3Vector(state.angularTarget);

            targetAngularVelocity = applyAngularAxisMask(
                targetAngularVelocity, currentAngularVelocity,
                state.angularAxisMask, state.angularMaskFrame);

            // 摩擦などで減速した角速度で姿勢が積分されているため、
            // 目標角速度との差分ぶんの回転をCOM回りに補正する。
            const b3Vec3 deficit = {
                targetAngularVelocity.x - currentAngularVelocity.x,
                targetAngularVelocity.y - currentAngularVelocity.y,
                targetAngularVelocity.z - currentAngularVelocity.z};
            const float deficitLength = b3Length(deficit);
            if (deficitLength > 1e-6f) {
                const b3Vec3 axis = {
                    deficit.x / deficitLength,
                    deficit.y / deficitLength,
                    deficit.z / deficitLength};
                const b3Quat correction = b3MakeQuatFromAxisAngle(
                    axis, deficitLength * FIXED_STEP);
                const b3Pos pivot = b3Body_GetWorldCenterOfMass(id);

                // YawForceを持つキャラクターは、Rootだけを回すとMotor6Dの
                // ばねで他パーツが遅れて揺れるため、R6リグ全体を同じ剛体回転で補正する。
                std::vector<b3BodyId> targets{id};
                for (const std::size_t diagnosticIndex :
                     state.yawForceDiagnosticIndices) {
                    const auto& diagnostic =
                        m_yawForceDiagnostics[diagnosticIndex];
                    if (!diagnostic.owner || !diagnostic.force ||
                        !diagnostic.force->Enabled ||
                        !diagnostic.force->Torque ||
                        !diagnostic.force->MaintainVelocity)
                        continue;
                    auto model = diagnostic.owner->Parent.lock();
                    if (!model) continue;
                    for (const auto& body : CharacterRig::collectR6Bodies(model.get())) {
                        if (!body) continue;
                        const b3BodyId rigBody = bodyId(*body);
                        if (B3_IS_NULL(rigBody) || !b3Body_IsValid(rigBody) ||
                            b3Body_GetType(rigBody) != b3_dynamicBody)
                            continue;
                        if (std::none_of(targets.begin(), targets.end(),
                                [&](b3BodyId known) { return idsEqual(known, rigBody); }))
                            targets.push_back(rigBody);
                    }
                    break;
                }

                for (const b3BodyId target : targets) {
                    const b3Pos position = b3Body_GetPosition(target);
                    const b3Vec3 offset = {
                        static_cast<float>(position.x - pivot.x),
                        static_cast<float>(position.y - pivot.y),
                        static_cast<float>(position.z - pivot.z)};
                    const b3Vec3 rotated = b3RotateVector(correction, offset);
                    b3Pos newPosition = position;
                    newPosition.x = pivot.x + rotated.x;
                    newPosition.y = pivot.y + rotated.y;
                    newPosition.z = pivot.z + rotated.z;
                    const b3Quat newRotation = b3NormalizeQuat(b3MulQuat(
                        correction, b3Body_GetRotation(target)));
                    if (rejectNonFinite(newPosition, "Force angular correction position") ||
                        rejectNonFinite(fromB3Quaternion(newRotation),
                                        "Force angular correction rotation"))
                        continue;
                    b3Body_SetTransform(target, newPosition, newRotation);
                }
            }

            if (!rejectNonFinite(targetAngularVelocity, "Force MaintainVelocity angular restore"))
                b3Body_SetAngularVelocity(
                    id,
                    targetAngularVelocity
                );
        }
    }
}

void Box3DPhysicsBackend::applyServoMotors() {
    for (const ConstraintEntry& entry : m_constraints) {
        if (!entry.servo || B3_IS_NULL(entry.jointId) ||
            !b3Joint_IsValid(entry.jointId)) continue;
        const auto motor = std::static_pointer_cast<Motor>(entry.constraint.lock());
        if (!motor || !motor->Servo) continue;
        b3RevoluteJoint_SetMotorSpeed(entry.jointId, servoMotorSpeed(
            *motor, b3RevoluteJoint_GetAngle(entry.jointId)));
    }
}

namespace {

// rootとPrismaticConstraintで連結された動的ボディ(root自身を含む)を集める。
// Prismaticは相対回転を固定するため、rootに加えたトルクはこれらを一緒に回す。
std::vector<b3BodyId> collectRotationCoupledBodies(b3BodyId root) {
    std::vector<b3BodyId> result{root};
    std::vector<b3JointId> joints;
    for (std::size_t index = 0; index < result.size(); ++index) {
        const b3BodyId current = result[index];
        const int count = b3Body_GetJointCount(current);
        joints.resize(static_cast<std::size_t>(count));
        if (count > 0) b3Body_GetJoints(current, joints.data(), count);
        for (const b3JointId joint : joints) {
            if (!b3Joint_IsValid(joint) ||
                b3Joint_GetType(joint) != b3_prismaticJoint)
                continue;
            const b3BodyId bodyA = b3Joint_GetBodyA(joint);
            const b3BodyId other = idsEqual(bodyA, current)
                ? b3Joint_GetBodyB(joint) : bodyA;
            if (B3_IS_NULL(other) || !b3Body_IsValid(other) ||
                b3Body_GetType(other) != b3_dynamicBody)
                continue;
            const bool known = std::any_of(
                result.begin(), result.end(),
                [&](b3BodyId value) { return idsEqual(value, other); });
            if (!known) result.push_back(other);
        }
    }
    return result;
}

// 連結ボディ全体の質量中心まわりの、worldAxis方向の慣性モーメント。
float rotationCoupledInertia(
    const std::vector<b3BodyId>& bodies, b3Vec3 worldAxis) {
    double totalMass = 0.0;
    double cx = 0.0, cy = 0.0, cz = 0.0;
    for (const b3BodyId body : bodies) {
        const double mass = b3Body_GetMass(body);
        const b3Pos center = b3Body_GetWorldCenterOfMass(body);
        totalMass += mass;
        cx += mass * center.x;
        cy += mass * center.y;
        cz += mass * center.z;
    }
    if (totalMass <= 0.0) return 0.0f;
    cx /= totalMass; cy /= totalMass; cz /= totalMass;

    double inertia = 0.0;
    for (const b3BodyId body : bodies) {
        const b3Vec3 inverseTimesAxis = b3MulMV(
            b3Body_GetWorldInverseRotationalInertia(body), worldAxis);
        const double inverseAxis = b3Dot(worldAxis, inverseTimesAxis);
        if (inverseAxis > 0.0) inertia += 1.0 / inverseAxis;
        const b3Pos center = b3Body_GetWorldCenterOfMass(body);
        const double dx = center.x - cx, dy = center.y - cy, dz = center.z - cz;
        const double along = dx * worldAxis.x + dy * worldAxis.y + dz * worldAxis.z;
        inertia += b3Body_GetMass(body) *
                   (dx * dx + dy * dy + dz * dz - along * along);
    }
    return static_cast<float>(inertia);
}

} // namespace

void Box3DPhysicsBackend::applyGyroForces() {
    constexpr float RESPONSE_RATE = 20.0f;
    constexpr float DEGREES_TO_RADIANS =
        std::numbers::pi_v<float> / 180.0f;

    for (const ConstraintEntry& entry : m_constraints) {
        auto constraint = entry.constraint.lock();
        if (!constraint || !constraint->IsA("Gyro")) {
            continue;
        }

        auto gyro = std::static_pointer_cast<Gyro>(constraint);
        if (!gyro->Enabled) {
            continue;
        }

        auto part = gyro->getPart();
        const std::string path = gyro->getFullPath();
        if (!part) {
            reportGyroErrorOnce(
                path + ":unresolved-part",
                "Gyro \"" + path + "\": Part is unresolved during control");
            continue;
        }
        m_gyroErrorKeys.erase(path + ":unresolved-part");
        const std::string partPath = part->getFullPath();

        const b3BodyId id = bodyId(*part);
        if (B3_IS_NULL(id) || !b3Body_IsValid(id)) {
            reportGyroErrorOnce(
                path + ":invalid-body",
                "Gyro \"" + path + "\": Part \"" + partPath +
                    "\" has an invalid Box3D body during control");
            continue;
        }
        m_gyroErrorKeys.erase(path + ":invalid-body");
        if (b3Body_GetType(id) != b3_dynamicBody) {
            reportGyroErrorOnce(
                path + ":non-dynamic-body",
                "Gyro \"" + path + "\": Part \"" + partPath +
                    "\" does not have a dynamic Box3D body");
            continue;
        }
        m_gyroErrorKeys.erase(path + ":non-dynamic-body");

        // @RadiantBird 2026/09/12:
        // A welded member's visible rotation includes its compound offset;
        // controlling only the shared body's rotation targets the wrong frame.
        const Quaternion bodyRotation =
            fromB3Quaternion(b3Body_GetRotation(id));
        const Quaternion memberRotation =
            bodyRotation * part->m_compoundLocalOffset.Rotation;
        const b3Vec3 worldAngularVelocity = b3Body_GetAngularVelocity(id);
        const b3Matrix3 worldInverseInertia =
            b3Body_GetWorldInverseRotationalInertia(id);
        const std::vector<b3BodyId> coupledBodies =
            collectRotationCoupledBodies(id);

        b3Vec3 appliedTorque = b3Vec3_zero;

        auto computeTorqueForAxis = [&](
            GyroAxis axis,
            b3Vec3 worldAxis
        ) -> float {
            const auto& settings = gyro->getAxisSettings(axis);
            if (!settings.Enabled) {
                return 0.0f;
            }

            float errorDegrees =
                settings.TargetAngle -
                Gyro::angleFromRotation(axis, memberRotation);
            while (errorDegrees > 180.0f) {
                errorDegrees -= 360.0f;
            }
            while (errorDegrees < -180.0f) {
                errorDegrees += 360.0f;
            }

            const float errorRadians =
                errorDegrees * DEGREES_TO_RADIANS;
            const float maxSpeedRadians =
                settings.MaxAngularSpeed * DEGREES_TO_RADIANS;
            const float desiredAngularVelocity = std::clamp(
                0.5f * RESPONSE_RATE * errorRadians,
                -maxSpeedRadians,
                maxSpeedRadians);
            const float currentAngularVelocity =
                b3Dot(worldAngularVelocity, worldAxis);
            const float angularAcceleration =
                2.0f * RESPONSE_RATE *
                (desiredAngularVelocity - currentAngularVelocity);

            const b3Vec3 inverseInertiaAxis = b3MulMV(
                worldInverseInertia,
                worldAxis);
            const float inverseEffectiveInertia =
                b3Dot(worldAxis, inverseInertiaAxis);
            if (
                !std::isfinite(inverseEffectiveInertia) ||
                inverseEffectiveInertia <= 0.0f
            ) {
                reportGyroErrorOnce(
                    path + ":invalid-inertia:" +
                        std::to_string(static_cast<int>(axis)),
                    "Gyro \"" + path + "\": Part \"" + partPath +
                        "\" has invalid Box3D world inverse inertia "
                        "for an enabled axis");
                return 0.0f;
            }

            m_gyroErrorKeys.erase(
                path + ":invalid-inertia:" +
                std::to_string(static_cast<int>(axis)));

            // @RadiantBird 2026/10/08:
            // PrismaticConstraintで回転が固定されたSeatや乗員も、Gyroが動かす
            // 慣性に含める。含めないと本体の慣性だけでトルクが決まり、乗員が
            // 乗った車両ではGyroがほぼ無力になる。
            const float effectiveInertia = coupledBodies.size() > 1
                ? rotationCoupledInertia(coupledBodies, worldAxis)
                : 1.0f / inverseEffectiveInertia;
            const float maximumTorque =
                settings.MaxTorque * TORQUE_TO_MKS;

            return std::clamp(
                effectiveInertia * angularAcceleration,
                -maximumTorque,
                maximumTorque
            );
        };

        appliedTorque.x = computeTorqueForAxis(
            GyroAxis::X,
            {1.0f, 0.0f, 0.0f});
        appliedTorque.y = computeTorqueForAxis(
            GyroAxis::Y,
            {0.0f, 1.0f, 0.0f});
        appliedTorque.z = computeTorqueForAxis(
            GyroAxis::Z,
            {0.0f, 0.0f, 1.0f});

        if (rejectNonFinite(appliedTorque, "Gyro torque")) continue;
        if (b3LengthSquared(appliedTorque) > 0.0f) {
            b3Body_ApplyTorque(id, appliedTorque, true);
        }
    }
}

void Box3DPhysicsBackend::reportGyroErrorOnce(
    const std::string& key,
    const std::string& message
) {
    if (!m_gyroErrorKeys.insert(key).second) {
        return;
    }

    RCBN_ERROR(message);
}

void Box3DPhysicsBackend::applyBuoyancy() {
    if (!m_facade) return;

    m_liquids.erase(
        std::remove_if(
            m_liquids.begin(), m_liquids.end(),
            [](const std::weak_ptr<LiquidCube>& value) {
                return value.expired();
            }),
        m_liquids.end());
    if (m_liquids.empty()) return;

    struct LiquidInfo {
        std::shared_ptr<LiquidCube> cube;
        CFrame world;
        CFrame inverse;
        std::vector<Plane> prismPlanes[2];
        float minimumSurfaceHeight = 0.0f;
        BuoyancyAabb bounds;
    };
    struct BodyInfo {
        b3BodyId id = b3_nullBodyId;
        std::vector<std::shared_ptr<BaseCube>> members;
    };
    struct MemberInfo {
        std::shared_ptr<BaseCube> cube;
        CFrame world;
        BuoyancyAabb bounds;
        float volume = 0.0f;
    };

    const float waveTime = m_facade->getWaveTime();
    std::vector<LiquidInfo> liquids;
    liquids.reserve(m_liquids.size());
    for (const auto& reference : m_liquids) {
        auto liquid = reference.lock();
        if (!liquid || !std::isfinite(liquid->Density) ||
            !finiteVector(liquid->Size) ||
            std::abs(liquid->Size.x) <= CLIP_EPSILON ||
            std::abs(liquid->Size.y) <= CLIP_EPSILON ||
            std::abs(liquid->Size.z) <= CLIP_EPSILON)
            continue;

        LiquidInfo info;
        info.cube = std::move(liquid);
        info.world = info.cube->getWorldCFrame();
        info.inverse = info.world.inverse();
        const FacePolyhedron prisms[2] = {
            makeLiquidPrism(waveTime, false),
            makeLiquidPrism(waveTime, true),
        };
        info.prismPlanes[0] = planesFromPolyhedron(prisms[0]);
        info.prismPlanes[1] = planesFromPolyhedron(prisms[1]);
        info.minimumSurfaceHeight = std::min({
            0.5f + LiquidCube::waveHeight(-0.5f, 0.5f, waveTime),
            0.5f + LiquidCube::waveHeight(-0.5f, -0.5f, waveTime),
            0.5f + LiquidCube::waveHeight(0.5f, -0.5f, waveTime),
            0.5f + LiquidCube::waveHeight(0.5f, 0.5f, waveTime),
        });
        info.bounds = cubeBounds(info.world, info.cube->Size);
        liquids.push_back(std::move(info));
    }
    if (liquids.empty()) return;

    std::vector<BodyInfo> bodies;
    bodies.reserve(m_bodies.size());
    std::unordered_map<std::uint64_t, std::size_t> bodyIndices;
    bodyIndices.reserve(m_bodies.size());
    for (const BodyEntry& entry : m_bodies) {
        const b3BodyId id = entry.bodyId;
        if (B3_IS_NULL(id) || !b3Body_IsValid(id) ||
            b3Body_GetType(id) != b3_dynamicBody)
            continue;
        const std::uint64_t key = b3StoreBodyId(id);
        auto [iterator, inserted] = bodyIndices.emplace(key, bodies.size());
        if (inserted) {
            bodies.push_back({id, {}});
            bodies.back().members.reserve(1);
        }
        if (auto member = entry.cube.lock())
            bodies[iterator->second].members.push_back(std::move(member));
    }

    const Vector3 gravity = getGravity();
    for (const BodyInfo& body : bodies) {
        const CFrame bodyWorld = bodyWorldFrame(body.id);
        std::vector<MemberInfo> members;
        members.reserve(body.members.size());
        float totalBodyVolume = 0.0f;
        bool maintainsLinearVelocity = false;
        for (const auto& member : body.members) {
            if (!member) continue;
            for (const auto& [name, child] : member->children) {
                (void)name;
                if (!child || !child->IsA("Force")) continue;
                const auto* force = static_cast<const Force*>(child.get());
                if (force->Enabled && force->MaintainVelocity && !force->Torque) {
                    maintainsLinearVelocity = true;
                    break;
                }
            }
            if (member->IsA("LiquidCube") || !member->CanCollide ||
                !finiteVector(member->Size))
                continue;
            const BuoyancyProxy* proxy = getBuoyancyProxy(*member);
            if (!proxy) continue;

            const CFrame memberWorld =
                bodyWorld * member->m_compoundLocalOffset;
            const Vector3 memberScale =
                proxy->shape == PhysicsShape::Sphere
                ? Vector3(member->Size.x, member->Size.x, member->Size.x)
                : member->Size;
            BuoyancyAabb bounds;
            for (const Vector3& source : proxy->vertices)
                expandBuoyancyAabb(
                    bounds, memberWorld.pointToWorld(source * memberScale));
            if (!bounds.valid) continue;

            const float sizeVolume = proxy->shape == PhysicsShape::Sphere
                ? std::abs(member->Size.x * member->Size.x * member->Size.x)
                : std::abs(member->Size.x * member->Size.y * member->Size.z);
            const float volume = proxy->normalizedVolume * sizeVolume *
                                 proxy->volumeCorrection;
            if (!(volume > CLIP_EPSILON) || !std::isfinite(volume)) continue;
            members.push_back({member, memberWorld, bounds, volume});
            totalBodyVolume += volume;
        }

        float totalSubmergedVolume = 0.0f;
        for (const LiquidInfo& liquid : liquids) {
            float liquidVolume = 0.0f;
            Vector3 liquidWeightedCenter;
            for (const MemberInfo& member : members) {
                if (!overlapsBuoyancyAabb(member.bounds, liquid.bounds))
                    continue;
                const BuoyancyProxy* proxy = getBuoyancyProxy(*member.cube);
                if (!proxy) continue;

                m_buoyancyNormalizedVerticesScratch.clear();
                m_buoyancyNormalizedVerticesScratch.reserve(proxy->vertices.size());
                Vector3 minimum(
                    std::numeric_limits<float>::max(),
                    std::numeric_limits<float>::max(),
                    std::numeric_limits<float>::max());
                Vector3 maximum(
                    -std::numeric_limits<float>::max(),
                    -std::numeric_limits<float>::max(),
                    -std::numeric_limits<float>::max());
                for (const Vector3& source : proxy->vertices) {
                    const Vector3 memberScale =
                        proxy->shape == PhysicsShape::Sphere
                        ? Vector3(member.cube->Size.x, member.cube->Size.x,
                                  member.cube->Size.x)
                        : member.cube->Size;
                    const Vector3 world =
                        member.world.pointToWorld(source * memberScale);
                    const Vector3 normalized =
                        liquid.inverse.pointToWorld(world) / liquid.cube->Size;
                    if (!finiteVector(normalized)) {
                        m_buoyancyNormalizedVerticesScratch.clear();
                        break;
                    }
                    m_buoyancyNormalizedVerticesScratch.push_back(normalized);
                    minimum.x = std::min(minimum.x, normalized.x);
                    minimum.y = std::min(minimum.y, normalized.y);
                    minimum.z = std::min(minimum.z, normalized.z);
                    maximum.x = std::max(maximum.x, normalized.x);
                    maximum.y = std::max(maximum.y, normalized.y);
                    maximum.z = std::max(maximum.z, normalized.z);
                }
                if (m_buoyancyNormalizedVerticesScratch.empty() ||
                    maximum.x < -0.5f || minimum.x > 0.5f ||
                    maximum.z < -0.5f || minimum.z > 0.5f ||
                    maximum.y < -0.5f ||
                    minimum.y > 0.5f + LiquidCube::WAVE_AMPLITUDE)
                    continue;

                const Vector3 memberScale =
                    proxy->shape == PhysicsShape::Sphere
                    ? Vector3(member.cube->Size.x, member.cube->Size.x,
                              member.cube->Size.x)
                    : member.cube->Size;
                const bool fullyContained =
                    minimum.x >= -0.5f + CLIP_EPSILON &&
                    maximum.x <= 0.5f - CLIP_EPSILON &&
                    minimum.z >= -0.5f + CLIP_EPSILON &&
                    maximum.z <= 0.5f - CLIP_EPSILON &&
                    minimum.y >= -0.5f + CLIP_EPSILON &&
                    maximum.y <= liquid.minimumSurfaceHeight - CLIP_EPSILON;
                if (fullyContained) {
                    const Vector3 center = member.world.pointToWorld(
                        proxy->normalizedCentroid * memberScale);
                    if (member.volume > CLIP_EPSILON &&
                        std::isfinite(member.volume) && finiteVector(center)) {
                        liquidVolume += member.volume;
                        liquidWeightedCenter =
                            liquidWeightedCenter + center * member.volume;
                    }
                    continue;
                }

                const FacePolyhedron memberPoly = makeFacePolyhedron(
                    m_buoyancyNormalizedVerticesScratch, proxy->faces);
                for (int prismIndex = 0; prismIndex < 2; ++prismIndex) {
                    FacePolyhedron clipped = memberPoly;
                    for (const Plane& plane : liquid.prismPlanes[prismIndex]) {
                        clipped = clipPolyhedron(clipped, plane);
                        if (clipped.faces.empty()) break;
                    }
                    float normalizedVolume = 0.0f;
                    Vector3 normalizedCentroid;
                    if (!volumeAndCentroid(
                            clipped, normalizedVolume, normalizedCentroid))
                        continue;
                    const float volume = normalizedVolume *
                        std::abs(liquid.cube->Size.x * liquid.cube->Size.y *
                                 liquid.cube->Size.z) * proxy->volumeCorrection;
                    if (!(volume > CLIP_EPSILON) || !std::isfinite(volume))
                        continue;
                    const Vector3 center = liquid.world.pointToWorld(
                        normalizedCentroid * liquid.cube->Size);
                    if (!finiteVector(center)) continue;
                    liquidVolume += volume;
                    liquidWeightedCenter =
                        liquidWeightedCenter + center * volume;
                }
            }

            if (!(liquidVolume > CLIP_EPSILON) ||
                !std::isfinite(liquidVolume))
                continue;
            const Vector3 centerOfBuoyancy =
                liquidWeightedCenter / liquidVolume;
            const Vector3 force =
                (-gravity) *
                (liquidVolume * std::max(liquid.cube->Density, 0.0f) /
                 STUDS_PER_METER);
            if (!maintainsLinearVelocity && finiteVector(force) &&
                finiteVector(centerOfBuoyancy))
                b3Body_ApplyForce(
                    body.id,
                    toB3Vector(force),
                    toB3Position(centerOfBuoyancy),
                    true);
            totalSubmergedVolume += liquidVolume;
        }

        const float fraction = totalBodyVolume > CLIP_EPSILON
            ? std::clamp(totalSubmergedVolume / totalBodyVolume, 0.0f, 1.0f)
            : 0.0f;
        b3Body_SetLinearDamping(
            body.id, maintainsLinearVelocity ? 0.0f : 3.0f * fraction);
        b3Body_SetAngularDamping(body.id, 3.0f * fraction);
    }
}

void Box3DPhysicsBackend::processContactEvents() {
    const b3SensorEvents sensorEvents = b3World_GetSensorEvents(m_worldId);
    for (int index = 0; index < sensorEvents.beginCount; ++index) {
        const auto& event = sensorEvents.beginEvents[index];
        if (!b3Shape_IsValid(event.sensorShapeId) ||
            !b3Shape_IsValid(event.visitorShapeId)) continue;
        const void* first = b3Shape_GetUserData(event.sensorShapeId);
        const void* second = b3Shape_GetUserData(event.visitorShapeId);
        auto firstCube = resolveContactIdentity(first);
        auto secondCube = resolveContactIdentity(second);
        if (!firstCube || !secondCube || firstCube.get() == secondCube.get()) continue;
        const CubePair pair = normalizePair(firstCube.get(), secondCube.get());
        const bool wasActive = m_activeTouches.contains(pair);
        const bool recordExists = std::any_of(
            m_touchPairRecords.begin(), m_touchPairRecords.end(),
            [&](const TouchPairRecord& value) {
                return value.cubes == pair &&
                    B3_ID_EQUALS(value.sensorShapeId, event.sensorShapeId) &&
                    B3_ID_EQUALS(value.visitorShapeId, event.visitorShapeId);
            });
        if (!recordExists) {
            m_activeTouches.insert(pair);
            m_touchPairRecords.push_back({
                event.sensorShapeId, event.visitorShapeId, pair});
            if (!wasActive)
                m_pendingTouches.emplace_back(firstCube.get(), secondCube.get());
        }
    }
    for (int index = 0; index < sensorEvents.endCount; ++index) {
        const auto& event = sensorEvents.endEvents[index];
        auto record = std::find_if(m_touchPairRecords.begin(), m_touchPairRecords.end(),
            [&](const TouchPairRecord& value) {
                return B3_ID_EQUALS(value.sensorShapeId, event.sensorShapeId) &&
                    B3_ID_EQUALS(value.visitorShapeId, event.visitorShapeId);
            });
        if (record == m_touchPairRecords.end()) continue;
        const CubePair pair = record->cubes;
        m_touchPairRecords.erase(record);
        const bool hasAnotherRecord = std::any_of(
            m_touchPairRecords.begin(), m_touchPairRecords.end(),
            [&](const TouchPairRecord& value) { return value.cubes == pair; });
        if (!hasAnotherRecord && m_activeTouches.erase(pair) != 0) {
            auto firstCube = resolveContactIdentity(pair.first);
            auto secondCube = resolveContactIdentity(pair.second);
            if (firstCube && secondCube)
                m_pendingTouchEnds.emplace_back(firstCube.get(), secondCube.get());
        }
    }
    const b3ContactEvents events = b3World_GetContactEvents(m_worldId);
    for (int index = 0; index < events.beginCount; ++index) {
        const auto& event = events.beginEvents[index];
        if (!b3Shape_IsValid(event.shapeIdA) || !b3Shape_IsValid(event.shapeIdB)) continue;
        const void* first = b3Shape_GetUserData(event.shapeIdA);
        const void* second = b3Shape_GetUserData(event.shapeIdB);
        if (first && second) m_pendingContacts.emplace_back(first, second);
    }
    constexpr float STUDS_PER_METER = 20.0f;
    for (int index = 0; index < events.hitCount; ++index) {
        const b3ContactHitEvent& event = events.hitEvents[index];
        if (!b3Shape_IsValid(event.shapeIdA) ||
            !b3Shape_IsValid(event.shapeIdB)) {
            continue;
        }

        auto* first = dynamic_cast<const BaseCube*>(
            static_cast<const Instance*>(b3Shape_GetUserData(event.shapeIdA)));
        auto* second = dynamic_cast<const BaseCube*>(
            static_cast<const Instance*>(b3Shape_GetUserData(event.shapeIdB)));
        if (!first && !second) continue;

        const float approachImpact = std::max(0.0f, event.approachSpeed) *
            STUDS_PER_METER;
        float firstImpulseImpact = 0.0f;
        float secondImpulseImpact = 0.0f;
        if (b3Contact_IsValid(event.contactId)) {
            const b3ContactData data = b3Contact_GetData(event.contactId);
            const b3BodyId bodyA = b3Shape_GetBody(event.shapeIdA);
            const b3BodyId bodyB = b3Shape_GetBody(event.shapeIdB);
            const float massA = B3_IS_NON_NULL(bodyA)
                ? b3Body_GetMass(bodyA) : 0.0f;
            const float massB = B3_IS_NON_NULL(bodyB)
                ? b3Body_GetMass(bodyB) : 0.0f;
            for (int manifoldIndex = 0;
                 manifoldIndex < data.manifoldCount; ++manifoldIndex) {
                const b3Manifold& manifold = data.manifolds[manifoldIndex];
                for (int pointIndex = 0;
                     pointIndex < manifold.pointCount; ++pointIndex) {
                    const float impulse = std::max(
                        0.0f,
                        manifold.points[pointIndex].totalNormalImpulse);
                    if (massA > 0.0f && std::isfinite(massA)) {
                        firstImpulseImpact = std::max(
                            firstImpulseImpact,
                            impulse / massA * STUDS_PER_METER);
                    }
                    if (massB > 0.0f && std::isfinite(massB)) {
                        secondImpulseImpact = std::max(
                            secondImpulseImpact,
                            impulse / massB * STUDS_PER_METER);
                    }
                }
            }
        }

        const float firstImpact = firstImpulseImpact > 0.0f
            ? firstImpulseImpact : approachImpact;
        const float secondImpact = secondImpulseImpact > 0.0f
            ? secondImpulseImpact : approachImpact;
        if (first) {
            m_contactImpacts[first] = std::max(
                m_contactImpacts[first], firstImpact);
        }
        if (second) {
            m_contactImpacts[second] = std::max(
                m_contactImpacts[second], secondImpact);
        }
    }
}

void Box3DPhysicsBackend::forgetTouchSensor(b3ShapeId sensorShapeId) {
    std::set<CubePair> affectedPairs;
    m_touchPairRecords.erase(
        std::remove_if(
            m_touchPairRecords.begin(), m_touchPairRecords.end(),
            [&](const TouchPairRecord& record) {
                if (!B3_ID_EQUALS(record.sensorShapeId, sensorShapeId))
                    return false;
                affectedPairs.insert(record.cubes);
                return true;
            }),
        m_touchPairRecords.end()
    );
    for (const CubePair& pair : affectedPairs) {
        const bool stillObserved = std::any_of(
            m_touchPairRecords.begin(), m_touchPairRecords.end(),
            [&](const TouchPairRecord& record) {
                return record.cubes == pair;
            });
        if (!stillObserved) m_activeTouches.erase(pair);
    }
}

std::shared_ptr<BaseCube> Box3DPhysicsBackend::resolveContactIdentity(
    const void* identity) const {
    if (!identity) return {};
    for (const BodyEntry& entry : m_bodies) {
        if (entry.cubeRaw != identity) continue;
        auto cube = entry.cube.lock();
        if (cube && cube.get() == identity && cube->m_physicsOwner == m_facade)
            return cube;
    }
    return {};
}

void Box3DPhysicsBackend::dispatchContactEvents() {
    auto pending = std::move(m_pendingContacts);
    m_pendingContacts.clear();
    for (const auto& [firstIdentity, secondIdentity] : pending) {
        auto first = resolveContactIdentity(firstIdentity);
        auto second = resolveContactIdentity(secondIdentity);
        if (!first || !second || !Physics::s_contactCallback) continue;
        Physics::s_contactCallback(first.get(), second.get());
    }
    auto pendingTouches = std::move(m_pendingTouches);
    m_pendingTouches.clear();
    for (const auto& [firstIdentity, secondIdentity] : pendingTouches) {
        auto first = resolveContactIdentity(firstIdentity);
        auto second = resolveContactIdentity(secondIdentity);
        if (!first || !second) continue;
        first->onNativeTouched(*second);
        if (first->m_physicsOwner != m_facade || second->m_physicsOwner != m_facade) continue;
        second->onNativeTouched(*first);
        if (!Physics::s_touchCallback) continue;
        Physics::s_touchCallback(first.get(), second.get());
    }
    auto pendingEnds = std::move(m_pendingTouchEnds);
    m_pendingTouchEnds.clear();
    for (const auto& [firstIdentity, secondIdentity] : pendingEnds) {
        auto first = resolveContactIdentity(firstIdentity);
        auto second = resolveContactIdentity(secondIdentity);
        if (!first || !second || !Physics::s_touchEndCallback) continue;
        Physics::s_touchEndCallback(first.get(), second.get());
    }
}

void Box3DPhysicsBackend::stepOnce(float dt) {
    if (!isAvailable()) return;

    // Humanoid consumes this map after Physics::update().  Start each update
    // with a fresh observation window so unrelated bodies cannot retain stale
    // impacts indefinitely.
    m_contactImpacts.clear();

    m_accumulator += std::clamp(
        dt,
        0.0f,
        0.25f
    );

    int stepCount = 0;

    while (
        m_accumulator >= FIXED_STEP &&
        stepCount < MAX_STEPS
    ) {
        if (m_preStepHook) {
            FrameProfiler::Scope scope("physics.preStepHook");
            m_preStepHook(FIXED_STEP, stepCount);
        } else {
            advanceKinematicTargets();
        }
        {
            FrameProfiler::Scope scope("physics.buoyancy");
            applyBuoyancy();
        }
        {
            FrameProfiler::Scope scope("physics.forces");
            applyForces();
        }
        FrameProfiler::get().addCount(
            "physicsAwakeBeforeStep",
            b3World_GetAwakeBodyCount(m_worldId));
        {
            FrameProfiler::Scope scope("physics.gyro");
            applyGyroForces();
        }
        applyServoMotors();

            {
                FrameProfiler::Scope scope("physics.box3dStep");
                b3World_Step(
                m_worldId,
                FIXED_STEP,
                m_subSteps
                );
            }
        FrameProfiler::get().addCount(
            "physicsAwakeAfterStep",
            b3World_GetAwakeBodyCount(m_worldId));

        for (auto& diagnostic : m_yawForceDiagnostics) {
            if (B3_IS_NON_NULL(diagnostic.bodyId))
                diagnostic.postStepAngularVelocityY =
                    b3Body_GetAngularVelocity(diagnostic.bodyId).y;
        }

        // @RadiantBird 2026/09/13:
        // MaintainVelocity is authoritative.
        // Contacts, friction and constraints may alter velocity during
        // b3World_Step(), so restore the requested maintained axes after
        // the solver has finished.
        {
            FrameProfiler::Scope scope("physics.maintainedVelocity");
            applyMaintainedVelocities();
        }
        FrameProfiler::get().addCount(
            "physicsAwakeAfterMaintain",
            b3World_GetAwakeBodyCount(m_worldId));

        for (const auto& diagnostic : m_yawForceDiagnostics) {
            if (!diagnostic.owner || !diagnostic.force ||
                B3_IS_NULL(diagnostic.bodyId))
                continue;
            // RCBN_LOG(
            //     "YawForce owner=" << diagnostic.owner->getFullPath()
            //     << " ownerPtr=" << static_cast<const void*>(diagnostic.owner)
            //     << " forcePtr=" << static_cast<const void*>(diagnostic.force)
            //     << " bodyId=" << b3StoreBodyId(diagnostic.bodyId)
            //     << " Value.y=" << diagnostic.force->Value.y
            //     << " Enabled=" << (diagnostic.force->Enabled ? 1 : 0)
            //     << " Torque=" << (diagnostic.force->Torque ? 1 : 0)
            //     << " MaintainVelocity="
            //     << (diagnostic.force->MaintainVelocity ? 1 : 0)
            //     << " AxisMask=(" << diagnostic.force->AxisMask.x
            //     << "," << diagnostic.force->AxisMask.y
            //     << "," << diagnostic.force->AxisMask.z << ")"
            //     << " pre-step angularVelocity.y="
            //     << diagnostic.preStepAngularVelocityY
            //     << " post-step angularVelocity.y="
            //     << diagnostic.postStepAngularVelocityY
            //     << " post-MaintainVelocity angularVelocity.y="
            //     << b3Body_GetAngularVelocity(diagnostic.bodyId).y
            // );
        }

        ++m_simulationTick;
        {
            FrameProfiler::Scope scope("physics.contactEvents");
            processContactEvents();
        }

        m_accumulator -= FIXED_STEP;
        ++stepCount;
    }

    const bool safetyBreakTriggered =
        stepCount == MAX_STEPS && m_accumulator >= FIXED_STEP;
    if (safetyBreakTriggered) {
        m_accumulator = 0.0f;
        if (!m_safetyBreakActive)
            RCBN_WARN("Box3D physics safety break engaged");
    }
    m_safetyBreakActive = safetyBreakTriggered;

    // RCBN_LOG(
    //     "Physics steps=" << stepCount
    //     << " dt=" << dt
    // );

    m_accumulatorAlpha = std::clamp(
        m_accumulator / FIXED_STEP,
        0.0f,
        1.0f
    );
}

Box3DPhysicsBackend::CubePair Box3DPhysicsBackend::normalizePair(
    const BaseCube* first, const BaseCube* second) {
    return std::less<const BaseCube*>()(second, first)
        ? CubePair{second, first} : CubePair{first, second};
}

bool Box3DPhysicsBackend::isBallSocketCollisionPair(
    b3BodyId bodyA, b3BodyId bodyB) const {
    if (B3_IS_NULL(bodyA) || B3_IS_NULL(bodyB) || idsEqual(bodyA, bodyB)) {
        return false;
    }
    for (const ConstraintEntry& entry : m_constraints) {
        const auto constraint = entry.constraint.lock();
        if (!constraint || !constraint->IsA("BallSocket") ||
            B3_IS_NULL(entry.jointId) || !b3Joint_IsValid(entry.jointId)) {
            continue;
        }
        const b3BodyId jointBodyA = b3Joint_GetBodyA(entry.jointId);
        const b3BodyId jointBodyB = b3Joint_GetBodyB(entry.jointId);
        if ((idsEqual(jointBodyA, bodyA) && idsEqual(jointBodyB, bodyB)) ||
            (idsEqual(jointBodyA, bodyB) && idsEqual(jointBodyB, bodyA))) {
            return true;
        }
    }
    return false;
}

bool Box3DPhysicsBackend::isBallSocketManagedBody(b3BodyId bodyId) const {
    if (B3_IS_NULL(bodyId) || !b3Body_IsValid(bodyId)) return false;
    for (const ConstraintEntry& entry : m_constraints) {
        const auto constraint = entry.constraint.lock();
        if (!constraint || !constraint->IsA("BallSocket") ||
            B3_IS_NULL(entry.jointId) || !b3Joint_IsValid(entry.jointId)) {
            continue;
        }
        if (idsEqual(b3Joint_GetBodyA(entry.jointId), bodyId) ||
            idsEqual(b3Joint_GetBodyB(entry.jointId), bodyId)) {
            return true;
        }
    }
    return false;
}

bool Box3DPhysicsBackend::customFilter(
    b3ShapeId shapeIdA, b3ShapeId shapeIdB, void* context) {
    auto* backend = static_cast<Box3DPhysicsBackend*>(context);
    if (!backend) return true;
    // 地形など BaseCube 以外の Instance も userData に載るため、型を確認してから読む。
    const auto* first = dynamic_cast<const BaseCube*>(
        static_cast<const Instance*>(b3Shape_GetUserData(shapeIdA)));
    const auto* second = dynamic_cast<const BaseCube*>(
        static_cast<const Instance*>(b3Shape_GetUserData(shapeIdB)));
    if (!first || !second) return true;
    const bool sensorA = b3Shape_IsSensor(shapeIdA);
    const bool sensorB = b3Shape_IsSensor(shapeIdB);
    if (sensorA || sensorB) {
        if (!first->CanTouch || !second->CanTouch) return false;
        if (sensorA && sensorB) return false;
        const BaseCube* sensorOwner = sensorA ? first : second;
        const BaseCube* primaryOwner = sensorA ? second : first;
        return sensorOwner != primaryOwner;
    }
    const auto snapshot = backend->m_noCollisionSnapshot;
    if (snapshot && snapshot->contains(normalizePair(first, second))) {
        return false;
    }

    const auto groupSnapshot = backend->m_collisionGroupSnapshot;
    if (groupSnapshot &&
        !groupSnapshot->areCollidable(first->CollisionGroup, second->CollisionGroup)) {
        return false;
    }

    const bool sameCharacterGroup =
        first->m_characterCollisionGroup != 0 &&
        first->m_characterCollisionGroup == second->m_characterCollisionGroup;
    if (!sameCharacterGroup) return first->CanCollide && second->CanCollide;

    const b3BodyId bodyA = b3Shape_GetBody(shapeIdA);
    const b3BodyId bodyB = b3Shape_GetBody(shapeIdB);
    // Character self-collision suppression remains for ordinary body pairs,
    // but it must not suppress contact between two separate BallSocket
    // chains.  Ragdoll parts in different constraints are still ordinary
    // Box3D shapes and should collide unless NoCollision explicitly rejects
    // this exact pair above.
    if (backend->isBallSocketManagedBody(bodyA) &&
        backend->isBallSocketManagedBody(bodyB)) {
        return first->CanCollide && second->CanCollide;
    }
    return first->CanCollide && second->CanCollide &&
        backend->isBallSocketCollisionPair(bodyA, bodyB);
}

void Box3DPhysicsBackend::rebuildNoCollisionSnapshot() {
    auto snapshot = std::make_shared<std::set<CubePair>>();
    for (const NoCollisionEntry& entry : m_noCollisionEntries) {
        auto first = entry.cube0.lock();
        auto second = entry.cube1.lock();
        if (first && second)
            snapshot->insert(normalizePair(first.get(), second.get()));
    }
    m_noCollisionSnapshot = std::move(snapshot);
}

PhysicsConstraintHandle Box3DPhysicsBackend::allocateLogicalConstraintHandle() {
    if (m_nextLogicalConstraintHandle == 0) ++m_nextLogicalConstraintHandle;
    return {m_nextLogicalConstraintHandle++};
}

Box3DPhysicsBackend::ConstraintEntry* Box3DPhysicsBackend::findConstraint(
    const std::shared_ptr<Instance>& constraint) {
    auto iterator = std::find_if(
        m_constraints.begin(), m_constraints.end(),
        [&](const ConstraintEntry& entry) {
            return entry.constraint.lock() == constraint;
        });
    return iterator == m_constraints.end() ? nullptr : &*iterator;
}

void Box3DPhysicsBackend::clearConstraintHandle(Instance& constraint) {
    if (constraint.IsA("Weld"))
        static_cast<Weld&>(constraint).m_constraintHandle = {};
    else if (constraint.IsA("Rope"))
        static_cast<Rope&>(constraint).m_constraintHandle = {};
    else if (constraint.IsA("Rod"))
        static_cast<Rod&>(constraint).m_constraintHandle = {};
    else if (constraint.IsA("Spring") || constraint.IsA("PrismaticConstraint"))
        static_cast<PhysicsConstraint&>(constraint).m_constraintHandle = {};
    else if (constraint.IsA("BallSocket"))
        static_cast<BallSocket&>(constraint).m_constraintHandle = {};
    else if (constraint.IsA("Motor"))
        static_cast<Motor&>(constraint).m_constraintHandle = {};
    else if (constraint.IsA("Motor6D"))
        static_cast<Motor6D&>(constraint).m_constraintHandle = {};
    else if (constraint.IsA("Gyro"))
        static_cast<Gyro&>(constraint).m_constraintHandle = {};
    else if (constraint.IsA("NoCollision"))
        static_cast<NoCollision&>(constraint).m_constraintHandle = {};
}

void Box3DPhysicsBackend::rebuildAssembly(
    const std::vector<std::shared_ptr<BaseCube>>& assembly) {
    if (assembly.empty()) return;
    for (const auto& cube : assembly) {
        if (!cube || B3_IS_NULL(bodyId(*cube))) {
            RCBN_ERROR("Cannot rebuild a Box3D assembly with an unowned or missing body");
            return;
        }
    }
    std::set<BaseCube*> members;
    std::unordered_map<BaseCube*, CFrame> worldFrames;
    std::set<std::uint64_t> oldBodies;
    Vector3 linearVelocity;
    Vector3 angularVelocity;
    bool velocityCaptured = false;
    bool anchored = false;
    PhysicsLockFlags combinedLocks = PhysicsLockFlags::None;
    float savedLinearDamping = 0.0f;
    float savedAngularDamping = 0.0f;
    float savedGravityScale = 1.0f;

    for (const auto& cube : assembly) {
        if (!cube) continue;
        members.insert(cube.get());
        const b3BodyId id = bodyId(*cube);
        worldFrames[cube.get()] = B3_IS_NON_NULL(id)
            ? bodyWorldFrame(id) * cube->m_compoundLocalOffset
            : cube->getWorldCFrame();
        if (B3_IS_NON_NULL(id)) {
            oldBodies.insert(b3StoreBodyId(id));
            if (!velocityCaptured && b3Body_GetType(id) == b3_dynamicBody) {
                linearVelocity = fromB3Length(b3Body_GetLinearVelocity(id));
                angularVelocity = fromB3Vector(b3Body_GetAngularVelocity(id));
                savedLinearDamping = b3Body_GetLinearDamping(id);
                savedAngularDamping = b3Body_GetAngularDamping(id);
                savedGravityScale = b3Body_GetGravityScale(id);
                velocityCaptured = true;
            }
        }
        anchored = anchored || cube->Anchored;
        combinedLocks |= cube->LockFlags;
    }

    // A ToolGrip Weld supplies an authored pair of endpoint frames rather than
    // the (possibly stale) graph pose.  Keep ordinary Welds on their existing
    // creation-pose path, but solve each transient override before creating the
    // compound shapes.  Cube0 is the authoritative endpoint (the character's
    // arm); Cube1 is placed so that
    //     cube0World * frame0 == cube1World * frame1.
    // This is intentionally done only in the temporary world-frame map: no
    // BaseCube CFrame is written and the runtime Weld remains non-serialized.
    for (const auto& entry : m_constraints) {
        auto instance = entry.constraint.lock();
        if (!instance || !instance->IsA("Weld")) continue;
        auto weld = std::static_pointer_cast<Weld>(instance);
        if (!weld->hasFrameOverride()) continue;
        auto first = weld->m_cube0.lock();
        auto second = weld->m_cube1.lock();
        if (!first || !second || first == second) continue;
        if (!members.contains(first.get()) || !members.contains(second.get())) continue;

        auto firstFrame = worldFrames.find(first.get());
        auto secondFrame = worldFrames.find(second.get());
        if (firstFrame == worldFrames.end() || secondFrame == worldFrames.end()) continue;
        const CFrame previousSecondWorld = secondFrame->second;
        const CFrame frame0World = firstFrame->second * weld->getFrame0Override();
        const CFrame targetSecondWorld = frame0World * weld->getFrame1Override().inverse();
        secondFrame->second = targetSecondWorld;

        // The Handle is normally the root of the Tool's own Weld tree.  Move
        // every ordinary-Weld descendant by the same delta so its authored
        // Handle-relative layout is preserved while the transient grip is
        // solved.  Do not cross another override edge (or a Motor): those are
        // independent physical relationships and must be recreated below.
        const CFrame delta = targetSecondWorld * previousSecondWorld.inverse();
        std::set<BaseCube*> visited;
        std::queue<std::shared_ptr<BaseCube>> queue;
        visited.insert(second.get());
        queue.push(second);
        while (!queue.empty()) {
            auto current = queue.front();
            queue.pop();
            for (const auto& candidate : m_constraints) {
                auto candidateInstance = candidate.constraint.lock();
                if (!candidateInstance || !candidateInstance->IsA("Weld")) continue;
                auto candidateWeld = std::static_pointer_cast<Weld>(candidateInstance);
                if (candidateWeld->hasFrameOverride()) continue;
                auto candidateFirst = candidateWeld->m_cube0.lock();
                auto candidateSecond = candidateWeld->m_cube1.lock();
                std::shared_ptr<BaseCube> neighbor;
                if (candidateFirst == current) neighbor = candidateSecond;
                else if (candidateSecond == current) neighbor = candidateFirst;
                if (!neighbor || !members.contains(neighbor.get()) ||
                    !visited.insert(neighbor.get()).second) continue;
                const auto neighborFrame = worldFrames.find(neighbor.get());
                if (neighborFrame != worldFrames.end())
                    neighborFrame->second = delta * neighborFrame->second;
                queue.push(neighbor);
            }
        }
    }

    const auto originIt = std::find_if(
        assembly.begin(), assembly.end(),
        [](const auto& cube) { return static_cast<bool>(cube); });
    if (originIt == assembly.end()) return;
    const auto& originCube = *originIt;
    const CFrame origin = worldFrames[originCube.get()];
    b3BodyDef bodyDefinition = b3DefaultBodyDef();
    bodyDefinition.type = anchored ? b3_kinematicBody : b3_dynamicBody;
    bodyDefinition.position = toB3Position(origin.Position);
    bodyDefinition.rotation = toB3Quaternion(origin.Rotation);
    bodyDefinition.userData = originCube.get();
    bodyDefinition.motionLocks = toB3Locks(combinedLocks);
    bodyDefinition.isBullet = std::any_of(
        assembly.begin(), assembly.end(), [](const auto& cube) {
            return cube && cube->CollisionDetection == CCDMode::Bullet;
        });
    const b3BodyId newBody = b3CreateBody(m_worldId, &bodyDefinition);
    if (B3_IS_NULL(newBody)) {
        RCBN_ERROR("Box3D compound allocation failed; old assembly retained");
        return;
    }
    b3Body_Disable(newBody);
    std::unordered_map<BaseCube*, CFrame> localFrames;
    bool constructionFailed = false;
    for (const auto& cube : assembly) {
        if (!cube) continue;
        const CFrame local = origin.inverse() * worldFrames[cube.get()];
        localFrames[cube.get()] = local;
        const b3ShapeId shape = createCubeShape(newBody, cube, local);
        if (B3_IS_NULL(shape) ||
            (cube->CanTouch && cube->isTouchObserved() &&
             B3_IS_NULL(createCubeShape(newBody, cube, local, true))))
            constructionFailed = true;
    }
    if (constructionFailed) {
        b3DestroyBody(newBody);
        return;
    }
    b3Body_ApplyMassFromShapes(newBody);
    b3Body_SetLinearDamping(newBody, savedLinearDamping);
    b3Body_SetAngularDamping(newBody, savedAngularDamping);
    b3Body_SetGravityScale(newBody, savedGravityScale);
    if (!anchored && velocityCaptured) {
        if (!rejectNonFinite(linearVelocity, "rebuild linearVelocity"))
            b3Body_SetLinearVelocity(newBody, toB3Length(linearVelocity));
        if (!rejectNonFinite(angularVelocity, "rebuild angularVelocity"))
            b3Body_SetAngularVelocity(newBody, toB3Vector(angularVelocity));
    }

    std::vector<std::shared_ptr<Instance>> recreate;
    auto touchesMembers = [&](const std::shared_ptr<Instance>& value) {
        std::shared_ptr<BaseCube> first;
        std::shared_ptr<BaseCube> second;
        if (value->IsA("Rope")) {
            auto c = std::static_pointer_cast<Rope>(value);
            first = c->m_cube0.lock(); second = c->m_cube1.lock();
        } else if (value->IsA("Spring") || value->IsA("PrismaticConstraint")) {
            auto c = std::static_pointer_cast<PhysicsConstraint>(value);
            first = c->m_cube0.lock(); second = c->m_cube1.lock();
        } else if (value->IsA("Rod")) {
            auto c = std::static_pointer_cast<Rod>(value);
            first = c->m_cube0.lock(); second = c->m_cube1.lock();
        } else if (value->IsA("BallSocket")) {
            auto c = std::static_pointer_cast<BallSocket>(value);
            first = c->m_cube0.lock(); second = c->m_cube1.lock();
        } else if (value->IsA("Motor")) {
            auto c = std::static_pointer_cast<Motor>(value);
            first = c->m_cube0.lock(); second = c->m_cube1.lock();
        } else if (value->IsA("Motor6D")) {
            auto c = std::static_pointer_cast<Motor6D>(value);
            first = c->m_cube0.lock(); second = c->m_cube1.lock();
        } else if (value->IsA("Gyro")) {
            auto c = std::static_pointer_cast<Gyro>(value);
            first = c->m_cube0.lock();
        }
        return (first && members.contains(first.get())) ||
               (second && members.contains(second.get()));
    };
    for (ConstraintEntry& entry : m_constraints) {
        auto value = entry.constraint.lock();
        if (!value || value->IsA("Weld") || !touchesMembers(value)) continue;
        if (B3_IS_NON_NULL(entry.jointId) && b3Joint_IsValid(entry.jointId))
            b3DestroyJoint(entry.jointId, false);
        if (B3_IS_NON_NULL(entry.auxiliaryBodyId) &&
            b3Body_IsValid(entry.auxiliaryBodyId))
            b3DestroyBody(entry.auxiliaryBodyId);
        clearConstraintHandle(*value);
        recreate.push_back(value);
    }
    m_constraints.erase(
        std::remove_if(m_constraints.begin(), m_constraints.end(),
            [&](const ConstraintEntry& entry) {
                auto value = entry.constraint.lock();
                return value && !value->IsA("Weld") && touchesMembers(value);
            }),
        m_constraints.end());

    for (std::uint64_t stored : oldBodies) {
        const b3BodyId id = b3LoadBodyId(stored);
        if (b3Body_IsValid(id)) b3DestroyBody(id);
    }
    for (BodyEntry& entry : m_bodies) {
        if (auto cube = entry.cube.lock(); cube && members.contains(cube.get())) {
            entry.bodyId = b3_nullBodyId;
            assignBody(*cube, b3_nullBodyId, CFrame());
        }
    }

    const std::size_t liveMemberCount = std::count_if(
        assembly.begin(),
        assembly.end(),
        [](const std::shared_ptr<BaseCube>& cube) {
            return static_cast<bool>(cube);
        });
    const bool sharesBody = liveMemberCount > 1;
    for (const auto& cube : assembly) {
        if (!cube) continue;
        const CFrame local = localFrames[cube.get()];
        assignBody(*cube, newBody, local);
        clearActorFailure(cube.get());
        auto found = std::find_if(
            m_bodies.begin(), m_bodies.end(),
            [&](const BodyEntry& entry) { return entry.cubeRaw == cube.get(); });
        if (found == m_bodies.end())
            m_bodies.push_back({
                cube,
                cube.get(),
                newBody,
                sharesBody,
                cube->getWorldCFrame(),
                true});
        else {
            found->bodyId = newBody;
            found->sharesBody = sharesBody;
            found->synchronizedWorldCFrame = cube->getWorldCFrame();
            found->hasSynchronizedWorldCFrame = true;
        }
    }
    b3Body_Enable(newBody);

    for (const auto& value : recreate) {
        if (value->IsA("Rope"))
            createRope(std::static_pointer_cast<Rope>(value));
        else if (value->IsA("Spring"))
            createSpring(std::static_pointer_cast<Spring>(value));
        else if (value->IsA("PrismaticConstraint"))
            createPrismatic(std::static_pointer_cast<PrismaticConstraint>(value));
        else if (value->IsA("Rod"))
            createRod(std::static_pointer_cast<Rod>(value));
        else if (value->IsA("BallSocket"))
            createBallSocket(std::static_pointer_cast<BallSocket>(value));
        else if (value->IsA("Motor"))
            createMotor(std::static_pointer_cast<Motor>(value));
        else if (value->IsA("Motor6D"))
            createMotor6D(std::static_pointer_cast<Motor6D>(value));
        else if (value->IsA("Gyro"))
            createGyro(std::static_pointer_cast<Gyro>(value));
    }
}

void Box3DPhysicsBackend::recreateConstraintsFor(const std::set<BaseCube*>&) {
    // rebuildAssembly performs this atomically around body replacement.
}

Box3DPhysicsBackend::JointInputs Box3DPhysicsBackend::jointInputs(
    const std::shared_ptr<Instance>& value) const {
    JointInputs inputs;
    auto constraint = std::static_pointer_cast<PhysicsConstraint>(value);
    auto first = constraint->getCube0();
    auto second = constraint->getCube1();
    inputs.cube0 = first.get();
    inputs.cube1 = second.get();
    if (first) inputs.body0 = b3StoreBodyId(bodyId(*first));
    if (second) inputs.body1 = b3StoreBodyId(bodyId(*second));
    std::shared_ptr<Attachment> attachment0;
    std::shared_ptr<Attachment> attachment1;
    auto setting = [&](float number) {
        inputs.settings.push_back(std::bit_cast<std::uint32_t>(number));
    };
    auto vector = [&](const Vector3& v) {
        setting(v.x);
        setting(v.y);
        setting(v.z);
    };
    auto frame = [&](const CFrame& f) {
        vector(f.Position);
        setting(f.Rotation.w);
        setting(f.Rotation.x);
        setting(f.Rotation.y);
        setting(f.Rotation.z);
    };
    if (value->IsA("Rope")) {
        auto rope = std::static_pointer_cast<Rope>(value);
        attachment0 = rope->m_attachment0.lock();
        attachment1 = rope->m_attachment1.lock();
        setting(rope->MaxDistance);
        setting(rope->Stiffness);
        setting(rope->Damping);
    } else if (value->IsA("Spring")) {
        auto spring = std::static_pointer_cast<Spring>(value);
        attachment0 = spring->m_attachment0.lock();
        attachment1 = spring->m_attachment1.lock();
        setting(spring->FreeLength);
        setting(spring->Stiffness);
        setting(spring->Damping);
    } else if (value->IsA("PrismaticConstraint")) {
        auto prism = std::static_pointer_cast<PrismaticConstraint>(value);
        attachment0 = prism->m_attachment0.lock();
        attachment1 = prism->m_attachment1.lock();
        vector(prism->Axis);
        setting(static_cast<float>(prism->LimitsEnabled));
        setting(prism->LowerLimit);
        setting(prism->UpperLimit);
    } else if (value->IsA("Rod")) {
        auto rod = std::static_pointer_cast<Rod>(value);
        attachment0 = rod->m_attachment0.lock();
        attachment1 = rod->m_attachment1.lock();
    } else if (value->IsA("Motor")) {
        auto motor = std::static_pointer_cast<Motor>(value);
        attachment0 = motor->m_attachment0.lock();
        attachment1 = motor->m_attachment1.lock();
        vector(motor->Axis);
        setting(motor->DriveVelocity);
        setting(motor->MaxForce);
        setting(static_cast<float>(motor->Servo));
        setting(motor->TargetAngle);
    } else if (value->IsA("Motor6D")) {
        auto motor = std::static_pointer_cast<Motor6D>(value);
        frame(motor->C0);
        frame(motor->C1);
        frame(motor->Transform);
        setting(motor->Frequency);
        setting(motor->DampingRatio);
    } else if (value->IsA("BallSocket")) {
        auto socket = std::static_pointer_cast<BallSocket>(value);
        attachment0 = socket->m_attachment0.lock();
        attachment1 = socket->m_attachment1.lock();
        setting(static_cast<float>(socket->AngularXMode));
        setting(static_cast<float>(socket->AngularYMode));
        setting(static_cast<float>(socket->AngularZMode));
        setting(socket->AngularXMin);
        setting(socket->AngularXMax);
        setting(socket->AngularYMin);
        setting(socket->AngularYMax);
        setting(socket->AngularZMin);
        setting(socket->AngularZMax);
        if (!attachment0 && !attachment1 && socket->Name.ends_with("Ragdoll")) {
            if (auto parent = socket->Parent.lock()) {
                const auto name = socket->Name.substr(0, socket->Name.size() - 7);
                const auto it = parent->getChildren().find(name);
                if (it != parent->getChildren().end()) {
                    if (auto motor = std::dynamic_pointer_cast<Motor6D>(it->second)) {
                        frame(motor->C0);
                        frame(motor->C1);
                    }
                }
            }
        }
    }
    inputs.attachment0 = attachment0.get();
    inputs.attachment1 = attachment1.get();
    if (attachment0 && first)
        inputs.frame0 = attachment0->relativeToAncestor(first.get());
    if (attachment1 && second)
        inputs.frame1 = attachment1->relativeToAncestor(second.get());
    return inputs;
}

bool Box3DPhysicsBackend::constraintCreationBlocked(
    const std::shared_ptr<Instance>& constraint) {
    auto it = m_jointFailures.find(constraint.get());
    if (it == m_jointFailures.end()) return false;
    if (it->second.constraint.lock() != constraint) {
        m_jointFailures.erase(it);
        return false;
    }
    const JointInputs current = jointInputs(constraint);
    if (current.body0 != 0 && current.body0 == current.body1) {
        // A shared body needs only a logical handle, so no native retry is due.
        m_jointFailures.erase(it);
        return false;
    }
    const JointInputs& previous = it->second.inputs;
    auto sameFrame = [](const CFrame& a, const CFrame& b) {
        const float dot = a.Rotation.w * b.Rotation.w + a.Rotation.x * b.Rotation.x +
            a.Rotation.y * b.Rotation.y + a.Rotation.z * b.Rotation.z;
        return (a.Position - b.Position).length() <= 1.0e-4f &&
            std::abs(dot) >= 1.0f - 1.0e-7f;
    };
    const bool unchanged = current.cube0 == previous.cube0 &&
        current.cube1 == previous.cube1 &&
        current.body0 == previous.body0 && current.body1 == previous.body1 &&
        current.attachment0 == previous.attachment0 &&
        current.attachment1 == previous.attachment1 &&
        sameFrame(current.frame0, previous.frame0) &&
        sameFrame(current.frame1, previous.frame1) &&
        current.settings == previous.settings;
    // Even changing animation targets must not cause a native attempt every
    // frame. An unchanged input stays blocked until explicitly invalidated.
    return unchanged || std::chrono::steady_clock::now() < it->second.retryAfter;
}

b3JointId Box3DPhysicsBackend::createNativeJoint(
    const std::shared_ptr<Instance>& constraint,
    const std::function<b3JointId()>& create) {
    const b3JointId joint = m_failJointCreation && m_failJointCreation(*constraint)
        ? b3_nullJointId : create();
    if (B3_IS_NON_NULL(joint)) {
        m_jointFailures.erase(constraint.get());
        return joint;
    }

    JointInputs inputs = jointInputs(constraint);
    const auto* first = inputs.cube0;
    const auto* second = inputs.cube1;
    RCBN_ERROR(constraint->getClassName() << " \"" << constraint->getFullPath()
        << "\": Box3D joint creation failed; Cube0=\""
        << (first ? first->getFullPath() : "<null>") << "\" body=" << inputs.body0
        << ", Cube1=\"" << (second ? second->getFullPath() : "<null>")
        << "\" body=" << inputs.body1);
    auto& failure = m_jointFailures[constraint.get()];
    if (failure.constraint.lock() != constraint) failure.consecutiveFailures = 0;
    failure.constraint = constraint;
    failure.inputs = std::move(inputs);
    failure.consecutiveFailures = std::min(failure.consecutiveFailures + 1, 6u);
    constexpr std::array<int, 6> RETRY_DELAYS_MS{0, 100, 200, 400, 800, 1000};
    failure.retryAfter = std::chrono::steady_clock::now() +
        std::chrono::milliseconds(RETRY_DELAYS_MS[failure.consecutiveFailures - 1]);
    return b3_nullJointId;
}

void Box3DPhysicsBackend::createWeld(
    const std::shared_ptr<Weld>& weld, Workspace& workspace) {
    if (!weld) return;
    auto first = weld->m_cube0.lock();
    auto second = weld->m_cube1.lock();
    if (!first || !second || first == second) return;
    if (first->findFirstAncestorWorkspace() != &workspace ||
        second->findFirstAncestorWorkspace() != &workspace ||
        B3_IS_NULL(bodyId(*first)) || B3_IS_NULL(bodyId(*second))) return;
    if (!findConstraint(weld)) {
        const PhysicsConstraintHandle handle = allocateLogicalConstraintHandle();
        weld->m_constraintHandle = handle;
        m_constraints.push_back({weld, handle, b3_nullJointId});
    }
    if (!m_batchCreatingConstraints)
        rebuildAssembly(Weld::collectAssembly(first, workspace, true));
}

void Box3DPhysicsBackend::createRope(const std::shared_ptr<Rope>& rope) {
    if (!rope || findConstraint(rope)) return;
    auto first = rope->m_cube0.lock();
    auto second = rope->m_cube1.lock();
    if (!first || !second) return;
    const b3BodyId bodyA = bodyId(*first);
    const b3BodyId bodyB = bodyId(*second);
    if (B3_IS_NULL(bodyA) || B3_IS_NULL(bodyB)) return;
    if (idsEqual(bodyA, bodyB)) {
        m_jointFailures.erase(rope.get());
        const auto handle = allocateLogicalConstraintHandle();
        rope->m_constraintHandle = handle;
        m_constraints.push_back({rope, handle, b3_nullJointId});
        return;
    }
    if (constraintCreationBlocked(rope)) return;

    const CFrame frameA = attachmentFrame(
        first->m_compoundLocalOffset, rope->m_attachment0, first.get());
    const CFrame frameB = attachmentFrame(
        second->m_compoundLocalOffset, rope->m_attachment1, second.get());
    const Vector3 worldA = (bodyWorldFrame(bodyA) * frameA).Position;
    const Vector3 worldB = (bodyWorldFrame(bodyB) * frameB).Position;
    const float maxLength = std::max(
        (rope->MaxDistance > 0.0f
             ? rope->MaxDistance : (worldB - worldA).length()) * METERS_PER_STUD,
        B3_LINEAR_SLOP);

    b3DistanceJointDef definition = b3DefaultDistanceJointDef();
    definition.base.bodyIdA = bodyA;
    definition.base.bodyIdB = bodyB;
    definition.base.localFrameA = toB3Transform(frameA);
    definition.base.localFrameB = toB3Transform(frameB);
    definition.base.userData = rope.get();
    definition.enableSpring = true;
    definition.enableLimit = true;
    definition.length = maxLength;
    definition.minLength = B3_LINEAR_SLOP;
    definition.maxLength = maxLength;
    definition.lowerSpringForce = -FLT_MAX;
    definition.upperSpringForce = 0.0f;

    springHertzAndDamping(
        rope->Stiffness, rope->Damping, b3Body_GetMass(bodyA),
        b3Body_GetMass(bodyB), definition.hertz, definition.dampingRatio);
    const b3JointId joint = createNativeJoint(rope, [&] {
        return b3CreateDistanceJoint(m_worldId, &definition);
    });
    if (B3_IS_NULL(joint)) return;
    const PhysicsConstraintHandle handle{b3StoreJointId(joint)};
    rope->m_constraintHandle = handle;
    m_constraints.push_back({rope, handle, joint});
}

void Box3DPhysicsBackend::createSpring(const std::shared_ptr<Spring>& spring) {
    if (!spring || findConstraint(spring)) return;
    auto first = spring->m_cube0.lock();
    auto second = spring->m_cube1.lock();
    if (!first || !second) return;
    const b3BodyId bodyA = bodyId(*first);
    const b3BodyId bodyB = bodyId(*second);
    if (B3_IS_NULL(bodyA) || B3_IS_NULL(bodyB)) return;
    if (idsEqual(bodyA, bodyB)) {
        m_jointFailures.erase(spring.get());
        const auto handle = allocateLogicalConstraintHandle();
        spring->m_constraintHandle = handle;
        m_constraints.push_back({spring, handle, b3_nullJointId});
        return;
    }
    if (constraintCreationBlocked(spring)) return;

    const CFrame frameA = attachmentFrame(
        first->m_compoundLocalOffset, spring->m_attachment0, first.get());
    const CFrame frameB = attachmentFrame(
        second->m_compoundLocalOffset, spring->m_attachment1, second.get());
    const Vector3 worldA = (bodyWorldFrame(bodyA) * frameA).Position;
    const Vector3 worldB = (bodyWorldFrame(bodyB) * frameB).Position;
    const float freeLength = std::max(
        (spring->FreeLength > 0.0f
             ? spring->FreeLength : (worldB - worldA).length()) * METERS_PER_STUD,
        B3_LINEAR_SLOP);

    // 双方向ばね: 引きも押しもする（Ropeのような力の片側制限・長さ制限は付けない）。
    b3DistanceJointDef definition = b3DefaultDistanceJointDef();
    definition.base.bodyIdA = bodyA;
    definition.base.bodyIdB = bodyB;
    definition.base.localFrameA = toB3Transform(frameA);
    definition.base.localFrameB = toB3Transform(frameB);
    definition.base.userData = spring.get();
    definition.enableSpring = true;
    definition.enableLimit = false;
    definition.length = freeLength;
    springHertzAndDamping(
        spring->Stiffness, spring->Damping, b3Body_GetMass(bodyA),
        b3Body_GetMass(bodyB), definition.hertz, definition.dampingRatio);
    const b3JointId joint = createNativeJoint(spring, [&] {
        return b3CreateDistanceJoint(m_worldId, &definition);
    });
    if (B3_IS_NULL(joint)) return;
    const PhysicsConstraintHandle handle{b3StoreJointId(joint)};
    spring->m_constraintHandle = handle;
    m_constraints.push_back({spring, handle, joint});
    b3Joint_WakeBodies(joint);
}

void Box3DPhysicsBackend::createPrismatic(
    const std::shared_ptr<PrismaticConstraint>& prismatic) {
    if (!prismatic || findConstraint(prismatic)) return;
    auto first = prismatic->m_cube0.lock();
    auto second = prismatic->m_cube1.lock();
    if (!first || !second) return;
    const b3BodyId bodyA = bodyId(*first);
    const b3BodyId bodyB = bodyId(*second);
    if (B3_IS_NULL(bodyA) || B3_IS_NULL(bodyB)) return;
    if (idsEqual(bodyA, bodyB)) {
        m_jointFailures.erase(prismatic.get());
        const auto handle = allocateLogicalConstraintHandle();
        prismatic->m_constraintHandle = handle;
        m_constraints.push_back({prismatic, handle, b3_nullJointId});
        return;
    }
    if (constraintCreationBlocked(prismatic)) return;

    // アンカーはAttachmentがあればその位置、無ければ各Cubeの中心。
    // 軸はCube0(Attachment0があればその軸系)のローカル方向。
    const CFrame bodyFrameA = bodyWorldFrame(bodyA);
    const CFrame bodyFrameB = bodyWorldFrame(bodyB);
    const CFrame frameA = attachmentFrame(
        first->m_compoundLocalOffset, prismatic->m_attachment0, first.get());
    const CFrame frameB = attachmentFrame(
        second->m_compoundLocalOffset, prismatic->m_attachment1, second.get());
    const CFrame jointWorldA = bodyFrameA * frameA;
    const Quaternion jointRotation =
        jointWorldA.Rotation * rotationFromX(prismatic->Axis);
    const CFrame jointWorldAxisA(jointWorldA.Position, jointRotation);
    // B側アンカーは軸直交方向のずれを除いて軸線上へ置く（生成時の初期スナップを避ける）。
    // 軸方向のずれはそのまま初期translationになり、Lower/UpperLimitはA/Bアンカー間の
    // 軸方向距離(stud)に対する範囲になる。
    const Vector3 axisWorld = jointRotation.rotate(Vector3(1.0f, 0.0f, 0.0f));
    const Vector3 anchorB = (bodyFrameB * frameB).Position;
    const CFrame jointWorldAxisB(
        jointWorldA.Position + axisWorld *
            Vector3::Dot(anchorB - jointWorldA.Position, axisWorld),
        jointRotation);

    b3PrismaticJointDef definition = b3DefaultPrismaticJointDef();
    definition.base.bodyIdA = bodyA;
    definition.base.bodyIdB = bodyB;
    definition.base.localFrameA =
        toB3Transform(bodyFrameA.inverse() * jointWorldAxisA);
    definition.base.localFrameB =
        toB3Transform(bodyFrameB.inverse() * jointWorldAxisB);
    definition.base.userData = prismatic.get();
    definition.enableLimit = prismatic->LimitsEnabled;
    definition.lowerTranslation =
        std::min(prismatic->LowerLimit, prismatic->UpperLimit) * METERS_PER_STUD;
    definition.upperTranslation =
        std::max(prismatic->LowerLimit, prismatic->UpperLimit) * METERS_PER_STUD;
    const b3JointId joint = createNativeJoint(prismatic, [&] {
        return b3CreatePrismaticJoint(m_worldId, &definition);
    });
    if (B3_IS_NULL(joint)) return;
    const PhysicsConstraintHandle handle{b3StoreJointId(joint)};
    prismatic->m_constraintHandle = handle;
    m_constraints.push_back({prismatic, handle, joint});
    b3Joint_WakeBodies(joint);
}

void Box3DPhysicsBackend::createRod(const std::shared_ptr<Rod>& rod) {
    if (!rod || findConstraint(rod)) return;
    auto first = rod->m_cube0.lock();
    auto second = rod->m_cube1.lock();
    if (!first || !second) return;
    const b3BodyId bodyA = bodyId(*first);
    const b3BodyId bodyB = bodyId(*second);
    if (B3_IS_NULL(bodyA) || B3_IS_NULL(bodyB)) return;
    if (idsEqual(bodyA, bodyB)) {
        m_jointFailures.erase(rod.get());
        const auto handle = allocateLogicalConstraintHandle();
        rod->m_constraintHandle = handle;
        m_constraints.push_back({rod, handle, b3_nullJointId});
        return;
    }
    if (constraintCreationBlocked(rod)) return;
    const CFrame frameA = attachmentFrame(
        first->m_compoundLocalOffset, rod->m_attachment0, first.get());
    const CFrame frameB = attachmentFrame(
        second->m_compoundLocalOffset, rod->m_attachment1, second.get());
    const float distance = std::max(
        ((bodyWorldFrame(bodyB) * frameB).Position -
         (bodyWorldFrame(bodyA) * frameA).Position).length() * METERS_PER_STUD,
        B3_LINEAR_SLOP);
    b3DistanceJointDef definition = b3DefaultDistanceJointDef();
    definition.base.bodyIdA = bodyA;
    definition.base.bodyIdB = bodyB;
    definition.base.localFrameA = toB3Transform(frameA);
    definition.base.localFrameB = toB3Transform(frameB);
    definition.base.userData = rod.get();
    definition.length = distance;
    definition.enableSpring = false;
    const b3JointId joint = createNativeJoint(rod, [&] {
        return b3CreateDistanceJoint(m_worldId, &definition);
    });
    if (B3_IS_NULL(joint)) return;
    const PhysicsConstraintHandle handle{b3StoreJointId(joint)};
    rod->m_constraintHandle = handle;
    m_constraints.push_back({rod, handle, joint});
}

void Box3DPhysicsBackend::createBallSocket(
    const std::shared_ptr<BallSocket>& ballSocket) {
    if (!ballSocket || findConstraint(ballSocket)) return;
    auto first = ballSocket->m_cube0.lock();
    auto second = ballSocket->m_cube1.lock();
    if (!first || !second) {
        RCBN_ERROR("BallSocket \"" << ballSocket->getFullPath()
            << "\": unresolved Cube0/Cube1 endpoint");
        return;
    }
    const b3BodyId bodyA = bodyId(*first);
    const b3BodyId bodyB = bodyId(*second);
    if (B3_IS_NULL(bodyA) || B3_IS_NULL(bodyB) ||
        !b3Body_IsValid(bodyA) || !b3Body_IsValid(bodyB)) {
        RCBN_ERROR("BallSocket \"" << ballSocket->getFullPath()
            << "\": endpoint has no valid Box3D body");
        return;
    }
    if (idsEqual(bodyA, bodyB)) {
        m_jointFailures.erase(ballSocket.get());
        const auto handle = allocateLogicalConstraintHandle();
        ballSocket->m_constraintHandle = handle;
        m_constraints.push_back({ballSocket, handle, b3_nullJointId});
        return;
    }
    if (constraintCreationBlocked(ballSocket)) return;
    CFrame frameA = attachmentFrame(
        first->m_compoundLocalOffset,
        ballSocket->m_attachment0,
        first.get());
    CFrame frameB = attachmentFrame(
        second->m_compoundLocalOffset,
        ballSocket->m_attachment1,
        second.get());

    // CharacterRig creates disabled <MotorName>Ragdoll BallSockets beside
    // their Motor6D.  Reuse the Motor6D bind frames when explicit attachments
    // are absent so enabling ragdoll preserves the authored joint anchors.
    if (ballSocket->m_attachment0.expired() &&
        ballSocket->m_attachment1.expired()) {
        const std::string suffix = "Ragdoll";
        if (ballSocket->Name.size() > suffix.size() &&
            ballSocket->Name.ends_with(suffix)) {
            const std::string motorName = ballSocket->Name.substr(
                0, ballSocket->Name.size() - suffix.size());
            auto parent = ballSocket->Parent.lock();
            if (parent) {
                const auto motorIt = parent->getChildren().find(motorName);
                if (motorIt != parent->getChildren().end()) {
                    auto motor = std::dynamic_pointer_cast<Motor6D>(
                        motorIt->second);
                    if (motor) {
                        frameA = first->m_compoundLocalOffset * motor->C0;
                        frameB = second->m_compoundLocalOffset * motor->C1;
                    }
                }
            }
        }
    }

    b3SphericalJointDef definition = b3DefaultSphericalJointDef();
    definition.base.bodyIdA = bodyA;
    definition.base.bodyIdB = bodyB;
    // A free-standing BallSocket commonly starts with overlapping shapes;
    // suppress their contact response so the joint can establish its anchor
    // without the solver pushing the bodies apart. Character ragdolls opt in
    // to connected collision and are filtered by customFilter/NoCollision.
    definition.base.collideConnected =
        first->m_characterCollisionGroup != 0 &&
        first->m_characterCollisionGroup == second->m_characterCollisionGroup;
    definition.base.localFrameA = toB3Transform(frameA);
    definition.base.localFrameB = toB3Transform(frameB);
    definition.base.userData = ballSocket.get();
    const b3JointId joint = createNativeJoint(ballSocket, [&] {
        return b3CreateSphericalJoint(m_worldId, &definition);
    });
    if (B3_IS_NULL(joint)) return;
    const auto limitedAngle = [](BallSocketAngularMode mode, float lower,
                                 float upper) {
        if (mode == BallSocketAngularMode::Locked) return 0.0f;
        if (mode == BallSocketAngularMode::Free) return pi;
        return std::min(std::abs(lower), std::abs(upper)) * pi / 180.0f;
    };
    const bool coneLimited =
        ballSocket->AngularXMode != BallSocketAngularMode::Free ||
        ballSocket->AngularYMode != BallSocketAngularMode::Free;
    const bool twistLimited =
        ballSocket->AngularZMode != BallSocketAngularMode::Free;
    if (coneLimited) {
        const float coneAngle = std::min(
            limitedAngle(ballSocket->AngularXMode, ballSocket->AngularXMin,
                         ballSocket->AngularXMax),
            limitedAngle(ballSocket->AngularYMode, ballSocket->AngularYMin,
                         ballSocket->AngularYMax));
        b3SphericalJoint_SetConeLimit(joint, coneAngle);
        b3SphericalJoint_EnableConeLimit(joint, true);
    }
    if (twistLimited) {
        const float lowerTwist =
            ballSocket->AngularZMin * pi / 180.0f;
        const float upperTwist =
            ballSocket->AngularZMax * pi / 180.0f;
        b3SphericalJoint_SetTwistLimits(joint, lowerTwist, upperTwist);
        b3SphericalJoint_EnableTwistLimit(joint, true);
    }
    const PhysicsConstraintHandle handle{b3StoreJointId(joint)};
    ballSocket->m_constraintHandle = handle;
    m_constraints.push_back({ballSocket, handle, joint});
}

void Box3DPhysicsBackend::createMotor(const std::shared_ptr<Motor>& motor) {
    if (!motor || findConstraint(motor)) return;
    auto first = motor->m_cube0.lock();
    auto second = motor->m_cube1.lock();
    if (!first || !second) return;
    const b3BodyId bodyA = bodyId(*first);
    const b3BodyId bodyB = bodyId(*second);
    if (B3_IS_NULL(bodyA) || B3_IS_NULL(bodyB)) return;
    if (idsEqual(bodyA, bodyB)) {
        m_jointFailures.erase(motor.get());
        const auto handle = allocateLogicalConstraintHandle();
        motor->m_constraintHandle = handle;
        m_constraints.push_back({motor, handle, b3_nullJointId});
        return;
    }
    if (constraintCreationBlocked(motor)) return;

    const CFrame bodyFrameA = bodyWorldFrame(bodyA);
    const CFrame bodyFrameB = bodyWorldFrame(bodyB);
    const CFrame cubeWorldA = bodyFrameA * first->m_compoundLocalOffset;
    const CFrame cubeWorldB = bodyFrameB * second->m_compoundLocalOffset;
    auto attachmentA = motor->m_attachment0.lock();
    auto attachmentB = motor->m_attachment1.lock();
    const Quaternion jointRotationLocalA = rotationFromZ(motor->Axis);

    // 2回目以降(ボディの作り直し)は、最初に作ったときの支点と向きを各Cubeのローカルで使い直す
    Motor::NativeJointFrames& frames = motor->m_nativeJointFrames;
    const bool reuseFrames = frames.valid && frames.cube0 == first.get() &&
        frames.cube1 == second.get() && frames.attachment0 == attachmentA.get() &&
        frames.attachment1 == attachmentB.get() && frames.axis == motor->Axis;
    if (!reuseFrames) {
        const CFrame frameA = attachmentFrame(
            first->m_compoundLocalOffset, motor->m_attachment0, first.get());
        const CFrame frameB = attachmentFrame(
            second->m_compoundLocalOffset, motor->m_attachment1, second.get());
        Vector3 pivotA = (cubeWorldA.Position + cubeWorldB.Position) * 0.5f;
        Vector3 pivotB = pivotA;
        if (attachmentA && attachmentB) {
            pivotA = (bodyFrameA * frameA).Position;
            pivotB = (bodyFrameB * frameB).Position;
        } else if (attachmentA || attachmentB) {
            const CFrame& frame = attachmentA ? frameA : frameB;
            const CFrame& bodyFrame = attachmentA ? bodyFrameA : bodyFrameB;
            pivotA = pivotB = (bodyFrame * frame).Position;
        }
        frames.cube0 = first.get();
        frames.cube1 = second.get();
        frames.attachment0 = attachmentA.get();
        frames.attachment1 = attachmentB.get();
        frames.axis = motor->Axis;
        frames.pivot0 = cubeWorldA.Rotation.conjugate().rotate(pivotA - cubeWorldA.Position);
        frames.pivot1 = cubeWorldB.Rotation.conjugate().rotate(pivotB - cubeWorldB.Position);
        frames.rotation1 =
            cubeWorldB.Rotation.conjugate() * cubeWorldA.Rotation * jointRotationLocalA;
        frames.valid = true;
    }
    const CFrame jointWorldA(
        cubeWorldA.Position + cubeWorldA.Rotation.rotate(frames.pivot0),
        cubeWorldA.Rotation * jointRotationLocalA);
    const CFrame jointWorldB(
        cubeWorldB.Position + cubeWorldB.Rotation.rotate(frames.pivot1),
        cubeWorldB.Rotation * frames.rotation1);

    b3RevoluteJointDef definition = b3DefaultRevoluteJointDef();
    definition.base.bodyIdA = bodyA;
    definition.base.bodyIdB = bodyB;
    definition.base.localFrameA =
        toB3Transform(bodyFrameA.inverse() * jointWorldA);
    definition.base.localFrameB =
        toB3Transform(bodyFrameB.inverse() * jointWorldB);
    definition.base.userData = motor.get();
    // A driven wheel may apply much more angular impulse than Box3D's generic
    // 60 Hz joint default can counter at an off-center anchor. Keep the
    // authored drive limit, but make the hinge's positional constraint nearly
    // rigid across the four solver substeps so the anchors cannot separate.
    definition.base.constraintHertz = MOTOR_CONSTRAINT_HERTZ;
    definition.base.constraintDampingRatio = MOTOR_CONSTRAINT_DAMPING_RATIO;
    definition.enableMotor = true;
    // Servoの角度は作成時の姿勢(=0度)が基準なので、作成直後の誤差は目標角度そのもの
    definition.motorSpeed = motor->Servo
        ? servoMotorSpeed(*motor, 0.0f) : motor->DriveVelocity;
    definition.maxMotorTorque = motorTorqueToMks(motor->MaxForce);
    const b3JointId joint = createNativeJoint(motor, [&] {
        return b3CreateRevoluteJoint(m_worldId, &definition);
    });
    if (B3_IS_NULL(joint)) return;
    // 作り直しでは角度0が最初の生成時の姿勢なので、今の角度から目標への速度を入れ直す
    if (motor->Servo && reuseFrames)
        b3RevoluteJoint_SetMotorSpeed(joint, servoMotorSpeed(*motor, b3RevoluteJoint_GetAngle(joint)));
    const PhysicsConstraintHandle handle{b3StoreJointId(joint)};
    motor->m_constraintHandle = handle;
    m_constraints.push_back({motor, handle, joint});
    m_constraints.back().servo = motor->Servo;
    b3Joint_WakeBodies(joint);
}

void Box3DPhysicsBackend::createMotor6D(
    const std::shared_ptr<Motor6D>& motor) {
    if (!motor || findConstraint(motor)) return;
    auto first = motor->m_cube0.lock();
    auto second = motor->m_cube1.lock();
    if (!first || !second || first == second) return;
    const b3BodyId bodyA = bodyId(*first);
    const b3BodyId bodyB = bodyId(*second);
    if (B3_IS_NULL(bodyA) || B3_IS_NULL(bodyB)) return;

    if (motor->Name == "RootJoint") {
        const Vector3 anchorA = (first->getWorldCFrame() * motor->C0).Position;
        const Vector3 anchorB = (second->getWorldCFrame() * motor->C1).Position;
        const Vector3 anchorDelta = anchorB - anchorA;
        // RCBN_LOG(
        //     "[CharacterJointDebug] motor=" << motor->getFullPath()
        //     << " motorPtr=" << static_cast<const void*>(motor.get())
        //     << " part0=" << first->getFullPath()
        //     << " part0Ptr=" << static_cast<const void*>(first.get())
        //     << " part1=" << second->getFullPath()
        //     << " part1Ptr=" << static_cast<const void*>(second.get())
        //     << " bodyA=" << bodyA.index1
        //     << " bodyB=" << bodyB.index1
        //     << " c0Y=" << motor->C0.Position.y
        //     << " c1Y=" << motor->C1.Position.y
        //     << " anchorAY=" << anchorA.y
        //     << " anchorBY=" << anchorB.y
        //     << " anchorDeltaY=" << anchorDelta.y
        //     << " anchorDeltaX=" << anchorDelta.x
        //     << " anchorDeltaZ=" << anchorDelta.z
        //     << " frequency=" << motor->Frequency
        //     << " dampingRatio=" << motor->DampingRatio
        // );
    }

    if (idsEqual(bodyA, bodyB)) {
        m_jointFailures.erase(motor.get());
        const auto handle = allocateLogicalConstraintHandle();
        motor->m_constraintHandle = handle;
        m_constraints.push_back({motor, handle, b3_nullJointId});
        return;
    }
    if (constraintCreationBlocked(motor)) return;

    b3SphericalJointDef definition = b3DefaultSphericalJointDef();
    definition.base.bodyIdA = bodyA;
    definition.base.bodyIdB = bodyB;
    definition.base.localFrameA = toB3Transform(
        first->m_compoundLocalOffset * motor->C0);
    definition.base.localFrameB = toB3Transform(
        second->m_compoundLocalOffset * motor->C1);
    definition.base.userData = motor.get();
    definition.enableSpring = true;
    definition.hertz = motor->Frequency;
    definition.dampingRatio = motor->DampingRatio;
    definition.targetRotation = toB3Quaternion(motor->Transform.Rotation);
    const b3JointId joint = createNativeJoint(motor, [&] {
        return b3CreateSphericalJoint(m_worldId, &definition);
    });
    if (B3_IS_NULL(joint)) return;
    const PhysicsConstraintHandle handle{b3StoreJointId(joint)};
    motor->m_constraintHandle = handle;
    m_constraints.push_back({motor, handle, joint});
    b3Joint_WakeBodies(joint);
}

void Box3DPhysicsBackend::createGyro(const std::shared_ptr<Gyro>& gyro) {
    if (!gyro || findConstraint(gyro)) return;
    const std::string path = gyro->getFullPath();
    auto part = gyro->getPart();
    if (!part) {
        reportGyroErrorOnce(
            path + ":unresolved-part",
            "Gyro \"" + path + "\": Part is unresolved");
        return;
    }
    m_gyroErrorKeys.erase(path + ":unresolved-part");
    const std::string partPath = part->getFullPath();
    const b3BodyId body = bodyId(*part);
    if (B3_IS_NULL(body) || !b3Body_IsValid(body)) {
        reportGyroErrorOnce(
            path + ":invalid-body",
            "Gyro \"" + path + "\": Part \"" + partPath +
                "\" has an invalid Box3D body");
        return;
    }
    m_gyroErrorKeys.erase(path + ":invalid-body");

    const PhysicsConstraintHandle handle = allocateLogicalConstraintHandle();
    gyro->m_constraintHandle = handle;
    m_constraints.push_back({gyro, handle, b3_nullJointId, b3_nullBodyId});
}

void Box3DPhysicsBackend::createNoCollision(
    const std::shared_ptr<NoCollision>& noCollision) {
    if (!noCollision) return;
    auto first = noCollision->m_cube0.lock();
    auto second = noCollision->m_cube1.lock();
    if (!first || !second) return;
    auto existing = std::find_if(
        m_noCollisionEntries.begin(), m_noCollisionEntries.end(),
        [&](const NoCollisionEntry& entry) {
            return entry.constraint.lock() == noCollision;
        });
    if (existing == m_noCollisionEntries.end()) {
        const auto handle = allocateLogicalConstraintHandle();
        noCollision->m_constraintHandle = handle;
        m_noCollisionEntries.push_back(
            {noCollision, first, second, handle});
    } else {
        noCollision->m_constraintHandle = existing->handle;
    }
    rebuildNoCollisionSnapshot();
    for (BodyEntry& entry : m_bodies) {
        if (B3_IS_NULL(entry.bodyId) || !b3Body_IsValid(entry.bodyId)) continue;
        const int count = b3Body_GetShapeCount(entry.bodyId);
        std::vector<b3ShapeId> shapes(count);
        b3Body_GetShapes(entry.bodyId, shapes.data(), count);
        for (b3ShapeId shape : shapes) {
            const b3Filter filter = b3Shape_GetFilter(shape);
            b3Shape_SetFilter(shape, filter, true);
        }
    }
}

void Box3DPhysicsBackend::removeConstraint(
    const std::shared_ptr<Instance>& constraint) {
    if (!constraint) return;
    m_jointFailures.erase(constraint.get());
    if (constraint->IsA("NoCollision")) {
        m_noCollisionEntries.erase(
            std::remove_if(
                m_noCollisionEntries.begin(), m_noCollisionEntries.end(),
                [&](const NoCollisionEntry& entry) {
                    return entry.constraint.lock() == constraint;
                }),
            m_noCollisionEntries.end());
        clearConstraintHandle(*constraint);
        rebuildNoCollisionSnapshot();
        for (BodyEntry& entry : m_bodies) {
            if (B3_IS_NULL(entry.bodyId) || !b3Body_IsValid(entry.bodyId)) continue;
            const int count = b3Body_GetShapeCount(entry.bodyId);
            std::vector<b3ShapeId> shapes(count);
            b3Body_GetShapes(entry.bodyId, shapes.data(), count);
            for (b3ShapeId shape : shapes) {
                const b3Filter filter = b3Shape_GetFilter(shape);
                b3Shape_SetFilter(shape, filter, true);
            }
        }
        return;
    }

    auto iterator = std::find_if(
        m_constraints.begin(), m_constraints.end(),
        [&](const ConstraintEntry& entry) {
            return entry.constraint.lock() == constraint;
        });
    if (iterator == m_constraints.end()) {
        clearConstraintHandle(*constraint);
        return;
    }

    if (!constraint->IsA("Weld")) {
        if (B3_IS_NON_NULL(iterator->jointId) &&
            b3Joint_IsValid(iterator->jointId))
            b3DestroyJoint(iterator->jointId, true);
        if (B3_IS_NON_NULL(iterator->auxiliaryBodyId) &&
            b3Body_IsValid(iterator->auxiliaryBodyId))
            b3DestroyBody(iterator->auxiliaryBodyId);
        clearConstraintHandle(*constraint);
        m_constraints.erase(iterator);
        return;
    }

    auto weld = std::static_pointer_cast<Weld>(constraint);
    auto endpoint = weld->m_cube0.lock();
    if (!endpoint || !hasBody(*endpoint)) endpoint = weld->m_cube1.lock();
    const b3BodyId oldBody =
        endpoint ? bodyId(*endpoint) : b3_nullBodyId;
    clearConstraintHandle(*constraint);
    m_constraints.erase(iterator);
    if (B3_IS_NULL(oldBody)) return;

    std::vector<std::shared_ptr<BaseCube>> oldGroup;
    std::set<BaseCube*> groupSet;
    for (const BodyEntry& entry : m_bodies) {
        if (!idsEqual(entry.bodyId, oldBody)) continue;
        if (auto cube = entry.cube.lock()) {
            oldGroup.push_back(cube);
            groupSet.insert(cube.get());
        }
    }

    std::vector<std::shared_ptr<Instance>> recreate;
    auto touches = [&](const std::shared_ptr<Instance>& value) {
        std::shared_ptr<BaseCube> first;
        std::shared_ptr<BaseCube> second;
        if (value->IsA("Rope")) {
            auto c = std::static_pointer_cast<Rope>(value);
            first = c->m_cube0.lock(); second = c->m_cube1.lock();
        } else if (value->IsA("Spring") || value->IsA("PrismaticConstraint")) {
            auto c = std::static_pointer_cast<PhysicsConstraint>(value);
            first = c->m_cube0.lock(); second = c->m_cube1.lock();
        } else if (value->IsA("Rod")) {
            auto c = std::static_pointer_cast<Rod>(value);
            first = c->m_cube0.lock(); second = c->m_cube1.lock();
        } else if (value->IsA("BallSocket")) {
            auto c = std::static_pointer_cast<BallSocket>(value);
            first = c->m_cube0.lock(); second = c->m_cube1.lock();
        } else if (value->IsA("Motor")) {
            auto c = std::static_pointer_cast<Motor>(value);
            first = c->m_cube0.lock(); second = c->m_cube1.lock();
        } else if (value->IsA("Motor6D")) {
            auto c = std::static_pointer_cast<Motor6D>(value);
            first = c->m_cube0.lock(); second = c->m_cube1.lock();
        } else if (value->IsA("Gyro")) {
            auto c = std::static_pointer_cast<Gyro>(value);
            first = c->m_cube0.lock();
        }
        return (first && groupSet.contains(first.get())) ||
               (second && groupSet.contains(second.get()));
    };
    for (ConstraintEntry& entry : m_constraints) {
        auto value = entry.constraint.lock();
        if (!value || value->IsA("Weld") || !touches(value)) continue;
        if (B3_IS_NON_NULL(entry.jointId) && b3Joint_IsValid(entry.jointId))
            b3DestroyJoint(entry.jointId, false);
        if (B3_IS_NON_NULL(entry.auxiliaryBodyId) &&
            b3Body_IsValid(entry.auxiliaryBodyId))
            b3DestroyBody(entry.auxiliaryBodyId);
        clearConstraintHandle(*value);
        recreate.push_back(value);
    }
    m_constraints.erase(
        std::remove_if(m_constraints.begin(), m_constraints.end(),
            [&](const ConstraintEntry& entry) {
                auto value = entry.constraint.lock();
                return value && !value->IsA("Weld") && touches(value);
            }),
        m_constraints.end());

    if (b3Body_IsValid(oldBody)) b3DestroyBody(oldBody);
    m_bodies.erase(
        std::remove_if(m_bodies.begin(), m_bodies.end(),
            [&](const BodyEntry& entry) {
                return entry.cubeRaw && groupSet.contains(entry.cubeRaw);
            }),
        m_bodies.end());
    for (const auto& cube : oldGroup)
        assignBody(*cube, b3_nullBodyId, CFrame());

    std::set<BaseCube*> processed;
    for (const auto& start : oldGroup) {
        if (!start || processed.contains(start.get())) continue;
        std::vector<std::shared_ptr<BaseCube>> component;
        std::queue<std::shared_ptr<BaseCube>> queue;
        queue.push(start);
        processed.insert(start.get());
        while (!queue.empty()) {
            auto current = queue.front();
            queue.pop();
            component.push_back(current);
            for (const ConstraintEntry& entry : m_constraints) {
                auto value = entry.constraint.lock();
                if (!value || !value->IsA("Weld")) continue;
                auto remaining = std::static_pointer_cast<Weld>(value);
                auto first = remaining->m_cube0.lock();
                auto second = remaining->m_cube1.lock();
                std::shared_ptr<BaseCube> neighbor;
                if (first == current && second && groupSet.contains(second.get()))
                    neighbor = second;
                else if (second == current && first && groupSet.contains(first.get()))
                    neighbor = first;
                if (neighbor && processed.insert(neighbor.get()).second)
                    queue.push(neighbor);
            }
        }
        if (component.size() == 1)
            createActor(component.front());
        else
            rebuildAssembly(component);
    }

    for (const auto& value : recreate) {
        if (value->IsA("Rope"))
            createRope(std::static_pointer_cast<Rope>(value));
        else if (value->IsA("Spring"))
            createSpring(std::static_pointer_cast<Spring>(value));
        else if (value->IsA("PrismaticConstraint"))
            createPrismatic(std::static_pointer_cast<PrismaticConstraint>(value));
        else if (value->IsA("Rod"))
            createRod(std::static_pointer_cast<Rod>(value));
        else if (value->IsA("BallSocket"))
            createBallSocket(std::static_pointer_cast<BallSocket>(value));
        else if (value->IsA("Motor"))
            createMotor(std::static_pointer_cast<Motor>(value));
        else if (value->IsA("Motor6D"))
            createMotor6D(std::static_pointer_cast<Motor6D>(value));
        else if (value->IsA("Gyro"))
            createGyro(std::static_pointer_cast<Gyro>(value));
    }
}

void Box3DPhysicsBackend::updateConstraint(
    const std::shared_ptr<Instance>& constraint) {
    if (!constraint) return;
    ConstraintEntry* entry = findConstraint(constraint);
    if (!entry) return;
    if (constraint->IsA("Rope") && B3_IS_NON_NULL(entry->jointId) &&
        b3Joint_IsValid(entry->jointId)) {
        auto rope = std::static_pointer_cast<Rope>(constraint);
        const float maximum =
            std::max(rope->MaxDistance * METERS_PER_STUD, B3_LINEAR_SLOP);
        b3DistanceJoint_SetLength(entry->jointId, maximum);
        b3DistanceJoint_SetLengthRange(
            entry->jointId, B3_LINEAR_SLOP, maximum);
        const b3BodyId first = b3Joint_GetBodyA(entry->jointId);
        const b3BodyId second = b3Joint_GetBodyB(entry->jointId);
        float hertz = 0.0f;
        float damping = 0.0f;
        springHertzAndDamping(
            rope->Stiffness, rope->Damping, b3Body_GetMass(first),
            b3Body_GetMass(second), hertz, damping);
        b3DistanceJoint_SetSpringHertz(entry->jointId, hertz);
        b3DistanceJoint_SetSpringDampingRatio(entry->jointId, damping);
        return;
    }
    if (constraint->IsA("Spring") && B3_IS_NON_NULL(entry->jointId) &&
        b3Joint_IsValid(entry->jointId)) {
        auto spring = std::static_pointer_cast<Spring>(constraint);
        // FreeLength==0は生成時の距離を採用する指定。再計算せず現在の自然長を保持する。
        if (spring->FreeLength > 0.0f)
            b3DistanceJoint_SetLength(
                entry->jointId,
                std::max(spring->FreeLength * METERS_PER_STUD, B3_LINEAR_SLOP));
        float hertz = 0.0f;
        float damping = 0.0f;
        springHertzAndDamping(
            spring->Stiffness, spring->Damping,
            b3Body_GetMass(b3Joint_GetBodyA(entry->jointId)),
            b3Body_GetMass(b3Joint_GetBodyB(entry->jointId)), hertz, damping);
        b3DistanceJoint_SetSpringHertz(entry->jointId, hertz);
        b3DistanceJoint_SetSpringDampingRatio(entry->jointId, damping);
        b3Joint_WakeBodies(entry->jointId);
        return;
    }
    if (constraint->IsA("PrismaticConstraint") &&
        B3_IS_NON_NULL(entry->jointId) && b3Joint_IsValid(entry->jointId)) {
        auto prismatic = std::static_pointer_cast<PrismaticConstraint>(constraint);
        const float lower = std::min(prismatic->LowerLimit, prismatic->UpperLimit);
        const float upper = std::max(prismatic->LowerLimit, prismatic->UpperLimit);
        b3PrismaticJoint_SetLimits(
            entry->jointId, lower * METERS_PER_STUD, upper * METERS_PER_STUD);
        b3PrismaticJoint_EnableLimit(entry->jointId, prismatic->LimitsEnabled);
        b3Joint_WakeBodies(entry->jointId);
        return;
    }
    if (constraint->IsA("Motor")) {
        auto motor = std::static_pointer_cast<Motor>(constraint);
        if (B3_IS_NULL(entry->jointId) || !b3Joint_IsValid(entry->jointId))
            return;
        entry->servo = motor->Servo;
        b3RevoluteJoint_SetMotorSpeed(entry->jointId, motor->Servo
            ? servoMotorSpeed(*motor, b3RevoluteJoint_GetAngle(entry->jointId))
            : motor->DriveVelocity);
        b3RevoluteJoint_SetMaxMotorTorque(
            entry->jointId, motorTorqueToMks(motor->MaxForce));
        b3Joint_WakeBodies(entry->jointId);
        return;
    }
    if (constraint->IsA("Motor6D")) {
        auto motor = std::static_pointer_cast<Motor6D>(constraint);
        if (B3_IS_NULL(entry->jointId) || !b3Joint_IsValid(entry->jointId))
            return;
        b3SphericalJoint_SetSpringHertz(entry->jointId, motor->Frequency);
        b3SphericalJoint_SetSpringDampingRatio(
            entry->jointId, motor->DampingRatio);
        b3SphericalJoint_SetTargetRotation(
            entry->jointId, toB3Quaternion(motor->Transform.Rotation));
        b3Joint_WakeBodies(entry->jointId);
        return;
    }
    if (constraint->IsA("Gyro")) {
        auto gyro = std::static_pointer_cast<Gyro>(constraint);
        auto part = gyro->getPart();
        const std::string path = gyro->getFullPath();
        if (!part) {
            reportGyroErrorOnce(
                path + ":unresolved-part",
                "Gyro \"" + path + "\": Part is unresolved while waking constraint");
            return;
        }
        m_gyroErrorKeys.erase(path + ":unresolved-part");
        const std::string partPath = part->getFullPath();

        const b3BodyId id = bodyId(*part);
        if (B3_IS_NULL(id) || !b3Body_IsValid(id)) {
            reportGyroErrorOnce(
                path + ":invalid-body",
                "Gyro \"" + path + "\": Part \"" + partPath +
                    "\" has an invalid Box3D body while waking constraint");
            return;
        }
        m_gyroErrorKeys.erase(path + ":invalid-body");

        b3Body_SetAwake(id, true);
        return;
    }
}

void Box3DPhysicsBackend::removeExpiredEntries() {
    std::erase_if(m_jointFailures, [](const auto& entry) {
        return entry.second.constraint.expired();
    });
    for (auto iterator = m_shapeLogOwners.begin();
         iterator != m_shapeLogOwners.end();) {
        if (!iterator->second.expired()) {
            ++iterator;
            continue;
        }
        m_boundsFallbackWarnings.erase(iterator->first);
        m_shapeFailureWarnings.erase(iterator->first);
        m_actorFailures.erase(iterator->first);
        iterator = m_shapeLogOwners.erase(iterator);
    }
    for (auto iterator = m_constraints.begin(); iterator != m_constraints.end();) {
        if (!iterator->constraint.expired()) {
            ++iterator;
            continue;
        }
        if (B3_IS_NON_NULL(iterator->jointId) &&
            b3Joint_IsValid(iterator->jointId))
            b3DestroyJoint(iterator->jointId, false);
        if (B3_IS_NON_NULL(iterator->auxiliaryBodyId) &&
            b3Body_IsValid(iterator->auxiliaryBodyId))
            b3DestroyBody(iterator->auxiliaryBodyId);
        iterator = m_constraints.erase(iterator);
    }
    m_noCollisionEntries.erase(
        std::remove_if(
            m_noCollisionEntries.begin(), m_noCollisionEntries.end(),
            [&](const NoCollisionEntry& entry) {
                if (!entry.constraint.expired() && !entry.cube0.expired() &&
                    !entry.cube1.expired()) return false;
                if (auto value = entry.constraint.lock())
                    clearConstraintHandle(*value);
                return true;
            }),
        m_noCollisionEntries.end());
    rebuildNoCollisionSnapshot();
}

void Box3DPhysicsBackend::createPendingConstraints(Workspace& workspace) {
    // An endpoint awaiting actor creation cannot yet be bound. Keep the
    // constraint pending until the actor succeeds or the constraint leaves.
    std::vector<std::shared_ptr<Instance>> deferred;
    std::erase_if(workspace.pendingConstraints, [&](const std::shared_ptr<Instance>& value) {
        if (!value || !value->IsA("PhysicsConstraint")) return false;
        const auto constraint = std::static_pointer_cast<PhysicsConstraint>(value);
        const auto first = constraint->getCube0();
        if (!first || first->findFirstAncestorWorkspace() != &workspace) {
            return true;
        }
        bool waiting = B3_IS_NULL(bodyId(*first));
        if (!value->IsA("Gyro")) {
            const auto second = constraint->getCube1();
            if (!second || second->findFirstAncestorWorkspace() != &workspace) {
                return true;
            }
            waiting = waiting || B3_IS_NULL(bodyId(*second));
        }
        if (waiting) deferred.push_back(value);
        return waiting;
    });
    m_batchCreatingConstraints = true;
    for (const auto& value : workspace.pendingConstraints) {
        if (value && value->IsA("Weld"))
            createWeld(std::static_pointer_cast<Weld>(value), workspace);
    }
    m_batchCreatingConstraints = false;

    std::set<BaseCube*> rebuilt;
    for (const auto& value : workspace.pendingConstraints) {
        if (!value || !value->IsA("Weld")) continue;
        auto weld = std::static_pointer_cast<Weld>(value);
        auto first = weld->m_cube0.lock();
        if (!first || rebuilt.contains(first.get())) continue;
        
        // ---------------------------------------------------------

        auto assembly = Weld::collectAssembly(first, workspace, true);

        // RCBN_LOG(
        //     "[WELD BUILD] seed="
        //     << first->getWorkspaceRelativePath()
        //     << " members=" << assembly.size()
        // );

        for (const auto& member : assembly) {
            if (!member) continue;

            const b3BodyId beforeId = bodyId(*member);

            // RCBN_LOG(
            //     "  BEFORE member="
            //     << member->getWorkspaceRelativePath()
            //     << " body="
            //     << (B3_IS_NON_NULL(beforeId) ? b3StoreBodyId(beforeId) : 0)
            // );
        }

        rebuildAssembly(assembly);
        // ---------------------------------------------------------
        if (!assembly.empty() && assembly.front()) {
            const b3BodyId leader = bodyId(*assembly.front());

            for (const auto& member : assembly) {
                if (!member) continue;

                const b3BodyId id = bodyId(*member);

                // RCBN_LOG(
                //     "  AFTER member="
                //     << member->getWorkspaceRelativePath()
                //     << " body="
                //     << (B3_IS_NON_NULL(id) ? b3StoreBodyId(id) : 0)
                //     << " same="
                //     << (
                //         B3_IS_NON_NULL(leader) &&
                //         B3_IS_NON_NULL(id) &&
                //         idsEqual(leader, id)
                //     )
                // );
            }
        }
        for (const auto& member : assembly)
            if (member) rebuilt.insert(member.get());
    }
    for (const auto& value : workspace.pendingConstraints) {
        if (!value || value->IsA("Weld")) continue;
        if (value->IsA("Rope"))
            createRope(std::static_pointer_cast<Rope>(value));
        else if (value->IsA("Spring"))
            createSpring(std::static_pointer_cast<Spring>(value));
        else if (value->IsA("PrismaticConstraint"))
            createPrismatic(std::static_pointer_cast<PrismaticConstraint>(value));
        else if (value->IsA("Rod"))
            createRod(std::static_pointer_cast<Rod>(value));
        else if (value->IsA("BallSocket"))
            createBallSocket(std::static_pointer_cast<BallSocket>(value));
        else if (value->IsA("Motor"))
            createMotor(std::static_pointer_cast<Motor>(value));
        else if (value->IsA("Motor6D"))
            createMotor6D(std::static_pointer_cast<Motor6D>(value));
        else if (value->IsA("Gyro"))
            createGyro(std::static_pointer_cast<Gyro>(value));
        else if (value->IsA("NoCollision"))
            createNoCollision(std::static_pointer_cast<NoCollision>(value));
    }
    workspace.pendingConstraints = std::move(deferred);
}

void Box3DPhysicsBackend::update(Workspace& workspace, float dt) {
    if (!workspace.PhysicsEnabled || !isAvailable()) return;
    // update中だけ有効。applyForcesなどがWorkspaceの登録リストを参照できるようにする。
    struct UpdateWorkspaceScope {
        const Workspace*& slot;
        UpdateWorkspaceScope(const Workspace*& value, const Workspace* workspace) : slot(value) {
            slot = workspace;
        }
        ~UpdateWorkspaceScope() { slot = nullptr; }
    } updateWorkspaceScope(m_updateWorkspace, &workspace);
    setGravity(workspace.Gravity);
    m_subSteps = std::clamp(workspace.PhysicsSubsteps,
        Workspace::MIN_PHYSICS_SUBSTEPS, Workspace::MAX_PHYSICS_SUBSTEPS);
    removeExpiredEntries();

    auto isOutside = [&](const std::weak_ptr<BaseCube>& reference) {
        auto cube = reference.lock();
        return !cube || cube->findFirstAncestorWorkspace() != &workspace;
    };
    std::vector<std::shared_ptr<Instance>> invalidConstraints;
    for (const ConstraintEntry& entry : m_constraints) {
        auto value = entry.constraint.lock();
        if (!value) continue;
        bool invalid = false;
        if (value->IsA("Weld")) {
            auto c = std::static_pointer_cast<Weld>(value);
            invalid = isOutside(c->m_cube0) || isOutside(c->m_cube1);
        } else if (value->IsA("Rope")) {
            auto c = std::static_pointer_cast<Rope>(value);
            invalid = isOutside(c->m_cube0) || isOutside(c->m_cube1);
        } else if (value->IsA("Spring") || value->IsA("PrismaticConstraint")) {
            auto c = std::static_pointer_cast<PhysicsConstraint>(value);
            invalid = isOutside(c->m_cube0) || isOutside(c->m_cube1);
        } else if (value->IsA("Rod")) {
            auto c = std::static_pointer_cast<Rod>(value);
            invalid = isOutside(c->m_cube0) || isOutside(c->m_cube1);
        } else if (value->IsA("BallSocket")) {
            auto c = std::static_pointer_cast<BallSocket>(value);
            invalid = isOutside(c->m_cube0) || isOutside(c->m_cube1);
        } else if (value->IsA("Motor")) {
            auto c = std::static_pointer_cast<Motor>(value);
            invalid = isOutside(c->m_cube0) || isOutside(c->m_cube1);
        } else if (value->IsA("Motor6D")) {
            auto c = std::static_pointer_cast<Motor6D>(value);
            invalid = isOutside(c->m_cube0) || isOutside(c->m_cube1);
        } else if (value->IsA("Gyro")) {
            auto c = std::static_pointer_cast<Gyro>(value);
            invalid = isOutside(c->m_cube0);
        }
        if (invalid) invalidConstraints.push_back(value);
    }
    for (const NoCollisionEntry& entry : m_noCollisionEntries) {
        auto value = entry.constraint.lock();
        if (value && (isOutside(entry.cube0) || isOutside(entry.cube1)))
            invalidConstraints.push_back(value);
    }
    std::sort(invalidConstraints.begin(), invalidConstraints.end());
    invalidConstraints.erase(
        std::unique(invalidConstraints.begin(), invalidConstraints.end()),
        invalidConstraints.end());
    for (const auto& value : invalidConstraints) removeConstraint(value);

    std::vector<std::shared_ptr<BaseCube>> removed;
    // 付け替え・削除はWorkspaceのツリーリビジョンを必ず進めるため、変化が無ければ走査不要。
    // 新規ボディはpendingInstances経由で作られ、そこで所属を確認している。
    if (m_staleScanWorkspace != &workspace ||
        m_staleScanTreeRevision != workspace.getTreeRevision()) {
        FrameProfiler::Scope scope("physics.staleScan");
        for (const BodyEntry& entry : m_bodies) {
            auto cube = entry.cube.lock();
            if (cube && cube->findFirstAncestorWorkspace() != &workspace)
                removed.push_back(cube);
        }
        m_staleScanWorkspace = &workspace;
        m_staleScanTreeRevision = workspace.getTreeRevision();
    }
    for (const auto& cube : removed) removeCube(cube);

    const auto now = std::chrono::steady_clock::now();
    std::erase_if(workspace.pendingInstances, [&](const std::shared_ptr<Instance>& value) {
        if (!value) return true;
        if (!value->IsA("BaseCube")) {
            workspace.m_actorRetries.erase(value.get());
            return true;
        }
        auto cube = std::static_pointer_cast<BaseCube>(value);
        if (cube->findFirstAncestorWorkspace() != &workspace) {
            workspace.m_actorRetries.erase(cube.get());
            return true;
        }
        if (hasBody(*cube)) {
            workspace.m_actorRetries.erase(cube.get());
            return true;
        }
        auto retry = workspace.m_actorRetries.find(cube.get());
        if (retry != workspace.m_actorRetries.end() && now < retry->second.nextAttempt)
            return false;

        const PhysicsActorCreationResult result = createActor(cube);
        if (result == PhysicsActorCreationResult::Created ||
            result == PhysicsActorCreationResult::AlreadyExists) {
            workspace.m_actorRetries.erase(cube.get());
            return true;
        }

        const unsigned int failures = retry == workspace.m_actorRetries.end()
            ? 1u : std::min(retry->second.failures + 1u, 4u);
        const auto delay = std::chrono::milliseconds(250u << (failures - 1u));
        workspace.m_actorRetries.insert_or_assign(
            cube.get(), Workspace::ActorRetry{result, failures, now + delay});
        return false;
    });
    workspace.m_pendingInstanceSet.clear();
    for (const auto& value : workspace.pendingInstances)
        workspace.m_pendingInstanceSet.insert(value.get());
    createPendingConstraints(workspace);
    stepOnce(dt);
    {
        FrameProfiler::Scope scope("physics.syncCubes");
        syncAllCubes();
    }
    const b3Counters counters = b3World_GetCounters(m_worldId);
    FrameProfiler::get().addCount("physicsBodies", counters.bodyCount);
    FrameProfiler::get().addCount("physicsContacts", counters.contactCount);
    FrameProfiler::get().addCount(
        "physicsAwakeBodies", b3World_GetAwakeBodyCount(m_worldId));
    dispatchContactEvents();
}

namespace {

bool isRaycastExcluded(
    const Instance* instance,
    const Instance* excludeRoot
) {
    if (!instance || !excludeRoot) {
        return false;
    }

    if (instance == excludeRoot) {
        return true;
    }

    auto parent = instance->Parent.lock();

    while (parent) {
        if (parent.get() == excludeRoot) {
            return true;
        }

        parent = parent->Parent.lock();
    }

    return false;
}

bool isRaycastExcluded(
    const Instance* instance,
    const std::vector<const Instance*>& excludeRoots
) {
    for (const Instance* excludeRoot : excludeRoots) {
        if (isRaycastExcluded(instance, excludeRoot)) {
            return true;
        }
    }
    return false;
}

struct RayContext {
    const std::vector<const Instance*>* excludeRoots = nullptr;
    float maximumDistance = 0.0f;
    RaycastHit* result = nullptr;
};

struct ShapeCastContext {
    const Instance* excludeRoot = nullptr;
    float queryStartY = 0.0f;
    float maximumDistance = 0.0f;
    float minimumNormalY = 0.0f;
    ShapeCastHit* result = nullptr;
};

float box3dRayCallback(
    b3ShapeId shapeId,
    b3Pos point,
    b3Vec3 normal,
    float fraction,
    uint64_t,
    int,
    int,
    void* rawContext
) {
    auto* context =
        static_cast<RayContext*>(rawContext);

    auto* instance =
        static_cast<Instance*>(
            b3Shape_GetUserData(shapeId)
        );

    if (b3Shape_IsSensor(shapeId)) return -1.0f;
    if (auto* cube = dynamic_cast<BaseCube*>(instance); cube && !cube->CanCollide)
        return -1.0f;

    if (!instance) {
        return -1.0f;
    }

    if (
        isRaycastExcluded(
            instance,
            *context->excludeRoots
        )
    ) {
        return -1.0f;
    }

    if (
        !context->result->hit ||
        fraction * context->maximumDistance <
            context->result->distance
    ) {
        context->result->hit = true;

        context->result->distance =
            fraction * context->maximumDistance;

        context->result->position =
            fromB3Position(point);

        context->result->normal =
            fromB3Vector(normal);

        context->result->instance =
            instance;
    }

    return fraction;
}

float box3dGroundShapeCastCallback(
    b3ShapeId shapeId,
    b3Pos point,
    b3Vec3 normal,
    float fraction,
    uint64_t,
    int,
    int,
    void* rawContext
) {
    auto* context = static_cast<ShapeCastContext*>(rawContext);
    auto* instance = static_cast<Instance*>(b3Shape_GetUserData(shapeId));
    if (!instance || isRaycastExcluded(instance, context->excludeRoot)) {
        return -1.0f;
    }

    if (b3Shape_IsSensor(shapeId)) return -1.0f;

    const b3Filter filter = b3Shape_GetFilter(shapeId);
    if (filter.categoryBits == 0 || filter.maskBits == 0) {
        return -1.0f;
    }

    if (auto* cube = dynamic_cast<BaseCube*>(instance); cube && !cube->CanCollide) {
        return -1.0f;
    }

    const Vector3 hitPosition = fromB3Position(point);
    const Vector3 hitNormal = fromB3Vector(normal);
    if (
        !std::isfinite(hitPosition.y) ||
        !std::isfinite(hitNormal.y) ||
        hitPosition.y >= context->queryStartY ||
        hitNormal.y <= context->minimumNormalY
    ) {
        return -1.0f;
    }

    const float floorDistance = context->queryStartY - hitPosition.y;
    if (
        !context->result->hit ||
        floorDistance < context->queryStartY - context->result->position.y
    ) {
        context->result->hit = true;
        context->result->travelDistance = fraction * context->maximumDistance;
        context->result->position = hitPosition;
        context->result->normal = hitNormal;
        const b3BodyId body = b3Shape_GetBody(shapeId);
        if (B3_IS_NON_NULL(body) && b3Body_IsValid(body)) {
            context->result->pointVelocity = fromB3Length(
                b3Body_GetWorldPointVelocity(body, toB3Position(hitPosition)));
        }
        context->result->friction = b3Shape_GetFriction(shapeId);
        context->result->instance = instance;
    }

    return fraction;
}

}

bool Box3DPhysicsBackend::raycast(
    const Vector3& origin,
    const Vector3& direction,
    float maxDistance,
    RaycastHit& hitResult,
    const Instance* excludeRoot
) {
    if (!excludeRoot) {
        static const std::vector<const Instance*> noExcludedRoots;
        return raycastExcluding(
            origin, direction, maxDistance, hitResult, noExcludedRoots);
    }
    const std::vector<const Instance*> excludedRoots{excludeRoot};
    return raycastExcluding(
        origin, direction, maxDistance, hitResult, excludedRoots);
}

bool Box3DPhysicsBackend::raycastExcluding(
    const Vector3& origin,
    const Vector3& direction,
    float maxDistance,
    RaycastHit& hitResult,
    const std::vector<const Instance*>& excludeRoots
) {
    hitResult = {};

    if (
        !isAvailable() ||
        maxDistance <= 0.0f
    ) {
        return false;
    }

    const Vector3 normalized =
        direction.normalize();

    if (normalized.length() <= 0.0f) {
        return false;
    }

    RayContext context{
        &excludeRoots,
        maxDistance,
        &hitResult
    };

    b3World_CastRay(
        m_worldId,
        toB3Position(origin),
        toB3Length(
            normalized * maxDistance
        ),
        b3DefaultQueryFilter(),
        box3dRayCallback,
        &context
    );

    return hitResult.hit;
}

bool Box3DPhysicsBackend::shapeCastBox(
    const CFrame& startFrame,
    const Vector3& size,
    const Vector3& direction,
    float maxDistance,
    ShapeCastHit& hitResult,
    const Instance* excludeRoot,
    float minimumNormalY
) {
    hitResult = {};
    if (!isAvailable() || maxDistance <= 0.0f) {
        return false;
    }

    const Vector3 normalizedDirection = direction.normalize();
    if (normalizedDirection.lengthSquared() <= 0.0f) {
        return false;
    }

    const Vector3 halfSize = size * 0.5f;
    const std::array<Vector3, 8> localCorners = {{
        {-halfSize.x, -halfSize.y, -halfSize.z},
        {-halfSize.x, -halfSize.y,  halfSize.z},
        {-halfSize.x,  halfSize.y, -halfSize.z},
        {-halfSize.x,  halfSize.y,  halfSize.z},
        { halfSize.x, -halfSize.y, -halfSize.z},
        { halfSize.x, -halfSize.y,  halfSize.z},
        { halfSize.x,  halfSize.y, -halfSize.z},
        { halfSize.x,  halfSize.y,  halfSize.z},
    }};
    std::array<b3Vec3, localCorners.size()> points;
    for (std::size_t index = 0; index < localCorners.size(); ++index) {
        points[index] = toB3Length(startFrame.Rotation.rotate(localCorners[index]));
    }

    const b3ShapeProxy proxy = {
        points.data(),
        static_cast<int>(points.size()),
        0.0f,
    };
    ShapeCastContext context{
        excludeRoot,
        startFrame.Position.y,
        maxDistance,
        minimumNormalY,
        &hitResult,
    };
    b3World_CastShape(
        m_worldId,
        toB3Position(startFrame.Position),
        &proxy,
        toB3Length(normalizedDirection * maxDistance),
        b3DefaultQueryFilter(),
        box3dGroundShapeCastCallback,
        &context
    );
    return hitResult.hit;
}

BaseCube* Box3DPhysicsBackend::findOverlapping(
    const BaseCube& cube, const std::string& className, float margin) const {
    if (!isAvailable()) return nullptr;
    const Vector3 center = cube.getWorldPosition();
    const Vector3 size = cube.Size +
        Vector3(margin * 2.0f, margin * 2.0f, margin * 2.0f);
    const Vector3 minimum = center - size * 0.5f;
    const Vector3 maximum = center + size * 0.5f;
    for (const BodyEntry& entry : m_bodies) {
        auto other = entry.cube.lock();
        if (!other || other.get() == &cube || !other->IsA(className)) continue;
        const Vector3 otherCenter = other->getWorldPosition();
        const Vector3 otherMinimum = otherCenter - other->Size * 0.5f;
        const Vector3 otherMaximum = otherCenter + other->Size * 0.5f;
        const float overlapX = std::max(
            0.0f, std::min(maximum.x, otherMaximum.x) -
                std::max(minimum.x, otherMinimum.x));
        const float overlapY = std::max(
            0.0f, std::min(maximum.y, otherMaximum.y) -
                std::max(minimum.y, otherMinimum.y));
        const float overlapZ = std::max(
            0.0f, std::min(maximum.z, otherMaximum.z) -
                std::max(minimum.z, otherMinimum.z));
        if (overlapX * overlapY * overlapZ > 0.0f) return other.get();
    }
    return nullptr;
}

void Box3DPhysicsBackend::setGravity(const Vector3& gravity) {
    if (isAvailable()) b3World_SetGravity(m_worldId, toB3Length(gravity));
}

Vector3 Box3DPhysicsBackend::getGravity() const {
    return isAvailable()
        ? fromB3Length(b3World_GetGravity(m_worldId)) : Vector3();
}

PhysicsTerrainHandle Box3DPhysicsBackend::createTerrain(
    const PhysicsTerrainDescriptor& descriptor) {
    auto reportFailure = [&](const char* stage) {
        RCBN_ERROR("Box3D Terrain creation failed at " << stage
                   << " origin=(" << descriptor.origin.x << ", "
                   << descriptor.origin.y << ", " << descriptor.origin.z << ")");
        return PhysicsTerrainHandle{};
    };
    if (!isAvailable()) {
        return reportFailure("backend availability");
    }

    TerrainEntry terrain;
    std::vector<b3CompoundMeshDef> compoundMeshes;
    std::vector<b3CompoundHullDef> compoundHulls;
    std::vector<b3SurfaceMaterial> meshMaterials;

    if (descriptor.vertices.size() >= 3 && descriptor.indices.size() >= 3) {
        std::vector<b3Vec3> vertices;
        vertices.reserve(descriptor.vertices.size());
        for (const Vector3& vertex : descriptor.vertices)
            vertices.push_back(toB3Length(vertex));
        std::vector<int32_t> indices;
        indices.reserve(descriptor.indices.size());
        for (std::uint32_t index : descriptor.indices)
            indices.push_back(static_cast<int32_t>(index));
        b3MeshDef meshDefinition = {};
        meshDefinition.vertices = vertices.data();
        meshDefinition.indices = indices.data();
        meshDefinition.vertexCount = static_cast<int>(vertices.size());
        meshDefinition.triangleCount = static_cast<int>(indices.size() / 3);
        meshDefinition.weldVertices = true;
        meshDefinition.identifyEdges = true;
        meshDefinition.weldTolerance = B3_LINEAR_SLOP;
        b3MeshData* mesh = b3CreateMesh(&meshDefinition, nullptr, 0);
        if (!mesh) {
            return reportFailure("mesh");
        }
        terrain.meshes.push_back(mesh);
        meshMaterials.push_back(b3DefaultSurfaceMaterial());
        meshMaterials.back().friction = descriptor.dynamicFriction;
        meshMaterials.back().restitution = descriptor.restitution;
        b3CompoundMeshDef child = {};
        child.meshData = mesh;
        child.transform = b3Transform_identity;
        child.scale = b3Vec3_one;
        child.materials = &meshMaterials.back();
        child.materialCount = 1;
        compoundMeshes.push_back(child);
    }

    for (const PhysicsTerrainHullDescriptor& source : descriptor.hulls) {
        if (source.vertices.empty()) continue;
        const SafeHullResult safeHull =
            createSafeHull(source.vertices, Vector3(1.0f, 1.0f, 1.0f));
        if (!safeHull.hull) {
            for (b3MeshData* mesh : terrain.meshes) b3DestroyMesh(mesh);
            for (b3HullData* oldHull : terrain.hulls) b3DestroyHull(oldHull);
            return reportFailure("hull");
        }
        terrain.hulls.push_back(safeHull.hull);
        b3CompoundHullDef child = {};
        child.hull = safeHull.hull;
        child.transform = toB3Transform(source.localFrame);
        child.material = b3DefaultSurfaceMaterial();
        child.material.friction = descriptor.dynamicFriction;
        child.material.restitution = descriptor.restitution;
        compoundHulls.push_back(child);
    }

    if (compoundMeshes.empty() && compoundHulls.empty()) {
        return reportFailure("empty compound");
    }
    // vector growth may move materials, so repair pointers immediately before cloning.
    for (std::size_t index = 0; index < compoundMeshes.size(); ++index)
        compoundMeshes[index].materials = &meshMaterials[index];
    b3CompoundDef compoundDefinition = {};
    compoundDefinition.meshes = compoundMeshes.data();
    compoundDefinition.meshCount = static_cast<int>(compoundMeshes.size());
    compoundDefinition.hulls = compoundHulls.data();
    compoundDefinition.hullCount = static_cast<int>(compoundHulls.size());
    terrain.compound = b3CreateCompound(&compoundDefinition);
    if (!terrain.compound) {
        for (b3MeshData* mesh : terrain.meshes) b3DestroyMesh(mesh);
        for (b3HullData* hull : terrain.hulls) b3DestroyHull(hull);
        return reportFailure("compound");
    }

    b3BodyDef bodyDefinition = b3DefaultBodyDef();
    bodyDefinition.type = b3_staticBody;
    bodyDefinition.position = toB3Position(descriptor.origin);
    bodyDefinition.userData = descriptor.userData;
    terrain.bodyId = b3CreateBody(m_worldId, &bodyDefinition);
    if (B3_IS_NULL(terrain.bodyId)) {
        b3DestroyCompound(terrain.compound);
        for (b3MeshData* mesh : terrain.meshes) b3DestroyMesh(mesh);
        for (b3HullData* hull : terrain.hulls) b3DestroyHull(hull);
        return reportFailure("body");
    }
    b3ShapeDef shapeDefinition = b3DefaultShapeDef();
    shapeDefinition.userData = descriptor.userData;
    shapeDefinition.enableCustomFiltering = true;
    terrain.shapeId = b3CreateCompoundShape(
        terrain.bodyId, &shapeDefinition, terrain.compound);
    if (B3_IS_NULL(terrain.shapeId)) {
        b3DestroyBody(terrain.bodyId);
        b3DestroyCompound(terrain.compound);
        for (b3MeshData* mesh : terrain.meshes) b3DestroyMesh(mesh);
        for (b3HullData* hull : terrain.hulls) b3DestroyHull(hull);
        return reportFailure("shape");
    }
    terrain.handle = {b3StoreBodyId(terrain.bodyId)};
    const PhysicsTerrainHandle handle = terrain.handle;
    m_terrains.push_back(std::move(terrain));
    return handle;
}

std::optional<PhysicsTerrainHandle> Box3DPhysicsBackend::replaceTerrain(
    PhysicsTerrainHandle oldHandle,
    const PhysicsTerrainDescriptor& descriptor) {
    if (descriptor.vertices.empty() && descriptor.indices.empty() &&
        descriptor.hulls.empty()) {
        destroyTerrain(oldHandle);
        return PhysicsTerrainHandle{};
    }
    const PhysicsTerrainHandle newHandle = createTerrain(descriptor);
    if (!newHandle) return std::nullopt;
    destroyTerrain(oldHandle);
    return newHandle;
}

void Box3DPhysicsBackend::destroyTerrain(PhysicsTerrainHandle handle) {
    auto iterator = std::find_if(
        m_terrains.begin(), m_terrains.end(),
        [&](const TerrainEntry& entry) { return entry.handle == handle; });
    if (iterator == m_terrains.end()) return;
    if (B3_IS_NON_NULL(iterator->bodyId) && b3Body_IsValid(iterator->bodyId))
        b3DestroyBody(iterator->bodyId);
    if (iterator->compound) b3DestroyCompound(iterator->compound);
    for (b3MeshData* mesh : iterator->meshes) b3DestroyMesh(mesh);
    for (b3HullData* hull : iterator->hulls) b3DestroyHull(hull);
    m_terrains.erase(iterator);
}
