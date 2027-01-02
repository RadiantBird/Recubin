#include "tests/test_helpers.hpp"

const char* findSceneArgument(int argc, char* argv[], int startIndex) {
    for (int i = startIndex; i < argc; ++i) {
        const std::string_view argument(argv[i]);
        if (argument == "--expect-error") {
            ++i;
            continue;
        }
        if (argument.starts_with("--")) continue;
        return argv[i];
    }
    return nullptr;
}

float positionDistance(const Vector3& a, const Vector3& b) {
    const float dx = a.x - b.x;
    const float dy = a.y - b.y;
    const float dz = a.z - b.z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

bool near(float a, float b, float epsilon) {
    return std::abs(a - b) <= epsilon;
}

bool sameCFrame(const CFrame& a, const CFrame& b) {
    const float rotationDot = std::abs(
        a.Rotation.w * b.Rotation.w + a.Rotation.x * b.Rotation.x +
        a.Rotation.y * b.Rotation.y + a.Rotation.z * b.Rotation.z);
    return near(a.Position.x, b.Position.x) && near(a.Position.y, b.Position.y) &&
           near(a.Position.z, b.Position.z) && rotationDot >= 0.9999f;
}

const char* physicsBackendName(PhysicsBackendType type) {
    return type == PhysicsBackendType::Box3D ? "box3d" : "physx";
}

float vectorLength(const Vector3& value) {
    return std::sqrt(value.x * value.x + value.y * value.y + value.z * value.z);
}

bool finiteVector(const Vector3& value) {
    return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
}

bool finiteCFrame(const CFrame& value) {
    return finiteVector(value.Position) &&
           std::isfinite(value.Rotation.w) &&
           std::isfinite(value.Rotation.x) &&
           std::isfinite(value.Rotation.y) &&
           std::isfinite(value.Rotation.z);
}

std::shared_ptr<BaseCube> addMigrationCube(
    const std::shared_ptr<Workspace>& workspace,
    const std::string& name,
    const Vector3& position,
    const Vector3& size,
    bool anchored) {
    auto cube = std::make_shared<BaseCube>(position, size);
    cube->Name = name;
    cube->Anchored = anchored;
    workspace->addChild(cube);
    return cube;
}

float quaternionDotMagnitude(const Quaternion& a, const Quaternion& b) {
    return std::abs(a.w * b.w + a.x * b.x + a.y * b.y + a.z * b.z);
}

std::string g_testExecutablePath;  // main()がargv[0]を設定(実プロセステスト用)
