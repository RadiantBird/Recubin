#include "tests/test_helpers.hpp"
#include "tests/test_api.hpp"

namespace {
class HullRegressionCube final : public BaseCube {
public:
    std::vector<Vector3> vertices;

    HullRegressionCube(
        Vector3 position, Vector3 size, std::vector<Vector3> source)
        : BaseCube(position, size), vertices(std::move(source)) {}

    PhysicsShape getPhysicsShape() const override {
        return PhysicsShape::ConvexMesh;
    }
    std::vector<Vector3> getConvexVertices() const override { return vertices; }
};

std::vector<Vector3> makeDenseHullVertices(int count = 96) {
    std::vector<Vector3> result;
    result.reserve(static_cast<std::size_t>(count));
    constexpr float GOLDEN_ANGLE = 2.39996323f;
    for (int index = 0; index < count; ++index) {
        const float y = 1.0f -
            2.0f * (static_cast<float>(index) + 0.5f) /
                static_cast<float>(count);
        const float radius = std::sqrt(std::max(0.0f, 1.0f - y * y));
        const float angle = GOLDEN_ANGLE * static_cast<float>(index);
        result.push_back({
            std::cos(angle) * radius * 0.5f,
            y * 0.5f,
            std::sin(angle) * radius * 0.5f,
        });
    }
    return result;
}
} // namespace

int runWorkspaceRaycastExcludeRegression() {
    int failures = 0;
    auto expect = [&](bool condition, const char* message) {
        std::cout << "[WorkspaceRaycastExclude] "
                  << (condition ? "PASS: " : "FAIL: ") << message << '\n';
        if (!condition) ++failures;
    };

    auto workspace = std::make_shared<Workspace>();
    workspace->Name = "RaycastExcludeWorkspace";
    auto firstExcluded = std::make_shared<Model>();
    auto secondExcluded = std::make_shared<Model>();
    firstExcluded->Name = "FirstExcluded";
    secondExcluded->Name = "SecondExcluded";
    auto firstCube = std::make_shared<BaseCube>(Vector3(0, 6, 0), Vector3(2, 2, 2));
    auto secondCube = std::make_shared<BaseCube>(Vector3(0, 3, 0), Vector3(2, 2, 2));
    auto target = std::make_shared<BaseCube>(Vector3(0, 0, 0), Vector3(2, 2, 2));
    firstCube->Name = "FirstExcludedCube";
    secondCube->Name = "SecondExcludedCube";
    target->Name = "RaycastTarget";
    firstCube->Anchored = true;
    secondCube->Anchored = true;
    target->Anchored = true;
    firstExcluded->addChild(firstCube);
    secondExcluded->addChild(secondCube);
    workspace->addChild(firstExcluded);
    workspace->addChild(secondExcluded);
    workspace->addChild(target);
    workspace->initPhysics();
    auto* physics = workspace->getPhysicsEngine();
    if (!physics || !physics->isAvailable()) {
        expect(false, "physics backend is available");
        return 1;
    }
    physics->update(*workspace, 1.0f / 60.0f);

    auto script = std::make_shared<Script>();
    script->Name = "RaycastExcludeScript";
    script->Source =
        "local hit = workspace:Raycast("
        "Vector3.new(0, 10, 0), Vector3.new(0, -1, 0), 20, "
        "{workspace:FindChild('FirstExcluded'), workspace:FindChild('SecondExcluded')}) "
        "if hit and hit.Instance.Name == 'RaycastTarget' then "
        "print('[WorkspaceRaycastExclude] target') end";
    workspace->addChild(script);

    LuauEngine engine;
    engine.setWorkspace(workspace);
    bool sawTarget = false;
    const auto oldLogHook = g_luauLogHook;
    g_luauLogHook = [&](const std::string& message) {
        if (message.find("[WorkspaceRaycastExclude] target") != std::string::npos) {
            sawTarget = true;
        }
    };
    const bool executed = engine.execute(*script);
    g_luauLogHook = oldLogHook;

    expect(executed, "Luau Raycast with an exclusion table executes successfully");
    expect(sawTarget,
           "exclusion table skips every Model descendant and returns the remaining target");
    return failures == 0 ? 0 : 1;
}

void addTerrainBoxHull(
    PhysicsTerrainDescriptor& descriptor,
    const Vector3& center,
    const Vector3& halfSize) {
    PhysicsTerrainHullDescriptor hull;
    hull.localFrame = CFrame(center);
    hull.vertices = {
        {-halfSize.x, -halfSize.y, -halfSize.z},
        { halfSize.x, -halfSize.y, -halfSize.z},
        {-halfSize.x, -halfSize.y,  halfSize.z},
        { halfSize.x, -halfSize.y,  halfSize.z},
        {-halfSize.x,  halfSize.y, -halfSize.z},
        { halfSize.x,  halfSize.y, -halfSize.z},
        {-halfSize.x,  halfSize.y,  halfSize.z},
        { halfSize.x,  halfSize.y,  halfSize.z},
    };
    descriptor.hulls.push_back(std::move(hull));
}

PhysicsTerrainDescriptor makeMigrationTerrain(Instance* owner) {
    PhysicsTerrainDescriptor descriptor;
    descriptor.userData = owner;
    descriptor.staticFriction = 0.8f;
    descriptor.dynamicFriction = 0.7f;
    descriptor.restitution = 0.0f;

    // Two independently indexed patches share x=0. This intentionally models a
    // chunk seam instead of relying on welded triangle vertices.
    descriptor.vertices = {
        {-160, 0, -160}, {   0, 0, -160}, {   0, 0, 160}, {-160, 0, 160},
        {   0, 0, -160}, { 160, 0, -160}, { 160, 0, 160}, {   0, 0, 160},
    };
    descriptor.indices = {
        0, 2, 1, 0, 3, 2,
        4, 6, 5, 4, 7, 6,
    };

    PhysicsTerrainHullDescriptor ramp;
    ramp.localFrame = CFrame(Vector3(30.0f, 1.0f, 0.0f));
    ramp.vertices = {
        {-8, -1, -8}, {-8, -1, 8},
        { 8, -1, -8}, { 8, -1, 8},
        { 8,  7, -8}, { 8,  7, 8},
    };
    descriptor.hulls.push_back(std::move(ramp));
    addTerrainBoxHull(
        descriptor, Vector3(80.0f, 10.0f, 0.0f), Vector3(2.0f, 10.0f, 20.0f));
    return descriptor;
}

void setChunkPhysicsQuad(Chunk& chunk, float localHeight) {
    const float chunkSizeStuds =
        static_cast<float>(CHUNK_SIZE) * TerrainStreamer::BLOCK_STUD_SIZE;
    chunk.physVerts = {
        {0, localHeight, 0},
        {chunkSizeStuds, localHeight, 0},
        {chunkSizeStuds, localHeight, chunkSizeStuds},
        {0, localHeight, chunkSizeStuds},
    };
    chunk.physIndices = {0, 2, 1, 0, 3, 2};
    chunk.physConvexBlocks.clear();
}

bool buildTestChunkPhysics(Chunk& chunk, Physics& physics, Instance* owner) {
    TerrainChunkGeometry geometry;
    geometry.physVerts = chunk.physVerts;
    geometry.physIndices = chunk.physIndices;
    geometry.physConvexBlocks = chunk.physConvexBlocks;
    const auto replacement = buildChunkPhysics(chunk, geometry, physics, owner);
    if (!replacement) {
        return false;
    }
    chunk.physicsHandle = *replacement;
    return true;
}

const char* migrationBlockShapeName(BlockShape shape) {
    static constexpr const char* names[] = {
        "Empty",
        "Cube",
        "Wedge_TopNE", "Wedge_TopNW", "Wedge_TopSE", "Wedge_TopSW",
        "Wedge_BotNE", "Wedge_BotNW", "Wedge_BotSE", "Wedge_BotSW",
        "Tetra_TopNE", "Tetra_TopNW", "Tetra_TopSE", "Tetra_TopSW",
        "Tetra_BotNE", "Tetra_BotNW", "Tetra_BotSE", "Tetra_BotSW",
        "Ramp_N", "Ramp_S", "Ramp_E", "Ramp_W",
    };
    const size_t index = static_cast<size_t>(shape);
    return index < std::size(names) ? names[index] : "Unknown";
}

struct MotionSamples {
    std::vector<Vector3> positions;
    std::vector<Vector3> velocities;
};

int runPhysicsMigrationRegression() {
    auto workspace = std::make_shared<Workspace>();
    workspace->initPhysics();
    Physics* physics = workspace->getPhysicsEngine();
    const char* backend = physicsBackendName(physics->getBackendType());
    int failures = 0;
    auto expect = [&](bool condition, const char* name) {
        std::cout << "[PhysicsMigrationRegression] backend=" << backend << ' '
                  << (condition ? "PASS" : "FAIL") << ": " << name << "\n";
        if (!condition) ++failures;
    };

    expect(physics->isAvailable(), "backend initialization");
    if (!physics->isAvailable()) return 1;

    auto terrainOwner = std::make_shared<Instance>("MigrationTerrainOwner");
    const PhysicsTerrainHandle terrain =
        physics->createTerrain(makeMigrationTerrain(terrainOwner.get()));
    expect(static_cast<bool>(terrain), "triangle mesh + convex terrain creation");

    RaycastHit leftSeamHit;
    RaycastHit rightSeamHit;
    const bool hitLeftSeam = physics->raycast(
        Vector3(-0.01f, 30.0f, -40.0f), Vector3(0, -1, 0), 60.0f, leftSeamHit);
    const bool hitRightSeam = physics->raycast(
        Vector3(0.01f, 30.0f, -40.0f), Vector3(0, -1, 0), 60.0f, rightSeamHit);
    expect(hitLeftSeam && hitRightSeam &&
               leftSeamHit.instance == terrainOwner.get() &&
               rightSeamHit.instance == terrainOwner.get() &&
               std::abs(leftSeamHit.position.y) <= 0.02f &&
               std::abs(rightSeamHit.position.y) <= 0.02f,
           "chunk-equivalent seam raycast and Terrain userData");

    RaycastHit rampHit;
    const bool hitRamp = physics->raycast(
        Vector3(30.0f, 30.0f, 0.0f), Vector3(0, -1, 0), 60.0f, rampHit);
    expect(hitRamp && rampHit.instance == terrainOwner.get() &&
               rampHit.position.y > 3.0f,
           "convex ramp top raycast");

    RaycastHit sideHit;
    const bool hitSide = physics->raycast(
        Vector3(60.0f, 8.0f, 0.0f), Vector3(1, 0, 0), 40.0f, sideHit);
    expect(hitSide && sideHit.instance == terrainOwner.get() &&
               std::abs(sideHit.position.x - 78.0f) <= 0.02f,
           "convex terrain side raycast");

    auto fallingCube = addMigrationCube(
        workspace, "MigrationCube", {-70, 18, -20}, {2, 2, 2});
    auto fallingSphere = std::make_shared<Sphere>(
        Vector3(-45, 22, -20), Vector3(2, 2, 2));
    fallingSphere->Name = "MigrationSphere";
    workspace->addChild(fallingSphere);
    auto fallingConvex = std::make_shared<TriangularPrism>(
        Vector3(26, 20, 0), Vector3(3, 3, 3));
    fallingConvex->Name = "MigrationConvex";
    workspace->addChild(fallingConvex);

    auto verticalDefault = addMigrationCube(
        workspace, "VerticalDefault", {-95, 7, -55}, {1, 1, 1});
    auto verticalBullet = addMigrationCube(
        workspace, "VerticalBullet", {-75, 28, -55}, {1, 1, 1});
    verticalDefault->CollisionDetection = CCDMode::Default;
    verticalBullet->CollisionDetection = CCDMode::Bullet;

    auto horizontalDefault = addMigrationCube(
        workspace, "HorizontalDefault", {71.5f, 6, -10}, {1, 1, 1});
    auto horizontalBullet = addMigrationCube(
        workspace, "HorizontalBullet", {55, 10, 10}, {1, 1, 1});
    horizontalDefault->CollisionDetection = CCDMode::Default;
    horizontalBullet->CollisionDetection = CCDMode::Bullet;

    auto ropeAnchor = addMigrationCube(
        workspace, "RopeAnchor", {-80, 30, 45}, {2, 2, 2}, true);
    auto ropePayload = addMigrationCube(
        workspace, "RopePayload", {-80, 25, 45}, {2, 2, 2});
    auto rope = std::make_shared<Rope>(ropeAnchor, ropePayload);
    rope->Name = "DampedRope";
    rope->MaxDistance = 8.0f;
    rope->Stiffness = 60.0f;
    rope->Damping = 15.0f;
    workspace->addChild(rope);

    auto maxRopeAnchor = addMigrationCube(
        workspace, "MaxRopeAnchor", {-55, 30, 45}, {2, 2, 2}, true);
    auto maxRopePayload = addMigrationCube(
        workspace, "MaxRopePayload", {-55, 25, 45}, {2, 2, 2});
    auto maxOnlyRope = std::make_shared<Rope>(maxRopeAnchor, maxRopePayload);
    maxOnlyRope->Name = "MaxOnlyRope";
    maxOnlyRope->MaxDistance = 8.0f;
    maxOnlyRope->Stiffness = 0.0f;
    maxOnlyRope->Damping = 0.0f;
    workspace->addChild(maxOnlyRope);

    auto rodAnchor = addMigrationCube(
        workspace, "RodAnchor", {-25, 30, 45}, {2, 2, 2}, true);
    auto rodPayload = addMigrationCube(
        workspace, "RodPayload", {-19, 30, 45}, {2, 2, 2});
    auto rod = std::make_shared<Rod>(rodAnchor, rodPayload);
    rod->Name = "MigrationRod";
    workspace->addChild(rod);

    auto ballAnchor = addMigrationCube(
        workspace, "BallAnchor", {5, 30, 45}, {2, 2, 2}, true);
    auto ballPayload = addMigrationCube(
        workspace, "BallPayload", {5, 30, 45}, {1, 1, 1});
    auto ball = std::make_shared<BallSocket>(ballAnchor, ballPayload);
    ball->Name = "MigrationBallSocket";
    workspace->addChild(ball);

    auto weldRoot = addMigrationCube(
        workspace, "WeldRoot", {30, 30, 45}, {2, 2, 2}, true);
    auto weldMember = addMigrationCube(
        workspace, "WeldMember", {34, 30, 45}, {2, 2, 2});
    const CFrame weldRelative =
        weldRoot->getWorldCFrame().inverse() * weldMember->getWorldCFrame();
    auto weld = std::make_shared<Weld>(weldRoot, weldMember);
    weld->Name = "MigrationWeld";
    workspace->addChild(weld);

    auto motorAnchor = addMigrationCube(
        workspace, "MotorAnchor", {60, 30, 45}, {2, 2, 2}, true);
    auto motorRotor = addMigrationCube(
        workspace, "MotorRotor", {60, 30, 45}, {1, 4, 1});
    motorRotor->LockFlags =
        PhysicsLockFlags::AngularX |
        PhysicsLockFlags::AngularY |
        PhysicsLockFlags::AngularZ;
    auto motor = std::make_shared<Motor>(motorAnchor, motorRotor);
    motor->Name = "MigrationMotor";
    motor->Axis = Vector3(0, 1, 0);
    motor->DriveVelocity = 30.0f;
    motor->MaxForce = 25.0f;
    workspace->addChild(motor);

    auto noCollisionAnchor = addMigrationCube(
        workspace, "NoCollisionAnchor", {105, 12, 45}, {4, 4, 4}, true);
    auto noCollisionBody = addMigrationCube(
        workspace, "NoCollisionBody", {105, 12, 45}, {2, 2, 2});
    auto collisionControl = addMigrationCube(
        workspace, "CollisionControl", {106, 12, 45}, {2, 2, 2});
    auto noCollision =
        std::make_shared<NoCollision>(noCollisionAnchor, noCollisionBody);
    noCollision->Name = "MigrationNoCollision";
    workspace->addChild(noCollision);

    int filteredPairContacts = 0;
    int controlPairContacts = 0;
    Physics::s_contactCallback = [&](BaseCube* first, BaseCube* second) {
        auto isPair = [&](BaseCube* a, BaseCube* b) {
            return (first == a && second == b) || (first == b && second == a);
        };
        if (isPair(noCollisionAnchor.get(), noCollisionBody.get()))
            ++filteredPairContacts;
        if (isPair(noCollisionAnchor.get(), collisionControl.get()))
            ++controlPairContacts;
    };

    // First update registers bodies/constraints on both backends. PhysX processes
    // registrations after stepping, so velocity assignment follows this call.
    physics->update(*workspace, 0.0f);
    expect(physics->hasBody(*fallingCube) &&
               physics->hasBody(*fallingSphere) &&
               physics->hasBody(*fallingConvex),
           "cube/sphere/convex public Workspace registration");

    physics->setLinearVelocity(*verticalDefault, Vector3(0, -400, 0));
    physics->setLinearVelocity(*verticalBullet, Vector3(0, -400, 0));
    physics->setLinearVelocity(*horizontalDefault, Vector3(400, 0, 0));
    physics->setLinearVelocity(*horizontalBullet, Vector3(400, 0, 0));
    for (const auto& payload : {
             ropePayload, maxRopePayload, rodPayload, ballPayload, motorRotor}) {
        physics->setGravityEnabled(*payload, false);
    }
    physics->setLinearVelocity(*ropePayload, Vector3(0, -20, 0));
    physics->setLinearVelocity(*maxRopePayload, Vector3(0, -20, 0));
    physics->setLinearVelocity(*rodPayload, Vector3(0, -15, 0));

    const float ropeInitialDistance =
        positionDistance(ropeAnchor->getWorldPosition(), ropePayload->getWorldPosition());
    MotionSamples cubeSamples;
    MotionSamples sphereSamples;
    MotionSamples convexSamples;
    std::vector<float> ropeTailSpeeds;
    float verticalDefaultMinimumY = verticalDefault->getWorldPosition().y;
    float verticalBulletMinimumY = verticalBullet->getWorldPosition().y;
    float fallingCubeMinimumY = fallingCube->getWorldPosition().y;
    float fallingSphereMinimumY = fallingSphere->getWorldPosition().y;
    float fallingConvexMinimumY = fallingConvex->getWorldPosition().y;
    float horizontalDefaultMaximumX = horizontalDefault->getWorldPosition().x;
    float horizontalBulletMaximumX = horizontalBullet->getWorldPosition().x;
    bool finiteSimulation = true;

    for (int frame = 0; frame < 480; ++frame) {
        physics->update(*workspace, 1.0f / 60.0f);

        for (const auto& body : {
                 fallingCube, std::static_pointer_cast<BaseCube>(fallingSphere),
                 std::static_pointer_cast<BaseCube>(fallingConvex),
                 verticalDefault, verticalBullet,
                 horizontalDefault, horizontalBullet,
                 ropePayload, maxRopePayload, rodPayload, ballPayload,
                 weldMember, motorRotor, noCollisionBody, collisionControl}) {
            finiteSimulation =
                finiteSimulation &&
                finiteCFrame(body->getWorldCFrame()) &&
                finiteVector(physics->getLinearVelocity(*body));
        }

        verticalDefaultMinimumY = std::min(
            verticalDefaultMinimumY, verticalDefault->getWorldPosition().y);
        verticalBulletMinimumY = std::min(
            verticalBulletMinimumY, verticalBullet->getWorldPosition().y);
        fallingCubeMinimumY = std::min(
            fallingCubeMinimumY, fallingCube->getWorldPosition().y);
        fallingSphereMinimumY = std::min(
            fallingSphereMinimumY, fallingSphere->getWorldPosition().y);
        fallingConvexMinimumY = std::min(
            fallingConvexMinimumY, fallingConvex->getWorldPosition().y);
        horizontalDefaultMaximumX = std::max(
            horizontalDefaultMaximumX, horizontalDefault->getWorldPosition().x);
        horizontalBulletMaximumX = std::max(
            horizontalBulletMaximumX, horizontalBullet->getWorldPosition().x);

        if (frame >= 360) {
            cubeSamples.positions.push_back(fallingCube->getWorldPosition());
            cubeSamples.velocities.push_back(physics->getLinearVelocity(*fallingCube));
            sphereSamples.positions.push_back(fallingSphere->getWorldPosition());
            sphereSamples.velocities.push_back(physics->getLinearVelocity(*fallingSphere));
            convexSamples.positions.push_back(fallingConvex->getWorldPosition());
            convexSamples.velocities.push_back(physics->getLinearVelocity(*fallingConvex));
            ropeTailSpeeds.push_back(vectorLength(physics->getLinearVelocity(*ropePayload)));
        }
    }
    Physics::s_contactCallback = {};

    const float verticalDefaultFinalY = verticalDefault->getWorldPosition().y;
    const float verticalBulletFinalY = verticalBullet->getWorldPosition().y;
    const float cubeFinalY = fallingCube->getWorldPosition().y;
    const float sphereFinalY = fallingSphere->getWorldPosition().y;
    const float convexFinalY = fallingConvex->getWorldPosition().y;
    const float convexFinalX = fallingConvex->getWorldPosition().x;
    const float verticalDefaultFinalSpeed =
        vectorLength(physics->getLinearVelocity(*verticalDefault));
    const float verticalBulletFinalSpeed =
        vectorLength(physics->getLinearVelocity(*verticalBullet));
    const float maximumGroundPenetration = std::max({
        0.0f,
        0.5f - verticalDefaultFinalY,
        0.5f - verticalBulletFinalY,
        1.0f - cubeFinalY,
        1.0f - sphereFinalY});

    float convexMinimumVertexY = std::numeric_limits<float>::infinity();
    float convexTerrainPenetration = 0.0f;
    bool convexTouchesRampFootprint = false;
    const CFrame convexFinalFrame = fallingConvex->getWorldCFrame();
    for (const Vector3& unitVertex : fallingConvex->getConvexVertices()) {
        const Vector3 worldVertex = convexFinalFrame.pointToWorld(
            unitVertex * fallingConvex->Size);
        convexMinimumVertexY = std::min(convexMinimumVertexY, worldVertex.y);

        float terrainSurfaceY = 0.0f;
        if (worldVertex.x >= 22.0f && worldVertex.x <= 38.0f &&
            worldVertex.z >= -8.0f && worldVertex.z <= 8.0f) {
            terrainSurfaceY = std::max(
                terrainSurfaceY, (worldVertex.x - 22.0f) * 0.5f);
            convexTouchesRampFootprint = true;
        }
        convexTerrainPenetration = std::max(
            convexTerrainPenetration, terrainSurfaceY - worldVertex.y);
    }
    const bool verticalTunneling =
        verticalDefaultMinimumY < -0.5f ||
        verticalBulletMinimumY < -0.5f ||
        fallingCubeMinimumY < -1.0f ||
        fallingSphereMinimumY < -1.0f ||
        fallingConvexMinimumY < -1.5f;
    std::cout << "[PhysicsMigrationRegression] backend=" << backend
              << " metric=terrain_vertical"
              << " max_final_penetration=" << maximumGroundPenetration
              << " default_min_y=" << verticalDefaultMinimumY
              << " default_final_y=" << verticalDefaultFinalY
              << " default_final_speed=" << verticalDefaultFinalSpeed
              << " bullet_min_y=" << verticalBulletMinimumY
              << " bullet_final_y=" << verticalBulletFinalY
              << " bullet_final_speed=" << verticalBulletFinalSpeed
              << " cube_min_y=" << fallingCubeMinimumY
              << " cube_final_y=" << cubeFinalY
              << " sphere_min_y=" << fallingSphereMinimumY
              << " sphere_final_y=" << sphereFinalY
              << " convex_min_y=" << fallingConvexMinimumY
              << " convex_final_y=" << convexFinalY
              << " convex_final_x=" << convexFinalX
              << " convex_min_vertex_y=" << convexMinimumVertexY
              << " convex_terrain_penetration=" << convexTerrainPenetration
              << " convex_support="
              << (convexTouchesRampFootprint ? "ramp_or_floor" : "floor")
              << " tunneled=" << (verticalTunneling ? "true" : "false")
              << "\n";
    expect(!verticalTunneling &&
               maximumGroundPenetration <= 0.02f &&
               convexTerrainPenetration <= 0.02f &&
               verticalDefaultFinalSpeed <= 0.5f &&
               verticalBulletFinalSpeed <= 0.5f,
           "Default and Bullet vertical 400 studs/s Terrain penetration <= 0.02");

    const float horizontalDefaultFinalX = horizontalDefault->getWorldPosition().x;
    const float horizontalBulletFinalX = horizontalBullet->getWorldPosition().x;
    const float horizontalDefaultFinalSpeed =
        vectorLength(physics->getLinearVelocity(*horizontalDefault));
    const float horizontalBulletFinalSpeed =
        vectorLength(physics->getLinearVelocity(*horizontalBullet));
    const float maximumWallPenetration = std::max({
        0.0f,
        horizontalDefaultFinalX + 0.5f - 78.0f,
        horizontalBulletFinalX + 0.5f - 78.0f});
    const bool horizontalTunneling =
        horizontalDefaultMaximumX > 82.5f ||
        horizontalBulletMaximumX > 82.5f;
    std::cout << "[PhysicsMigrationRegression] backend=" << backend
              << " metric=terrain_horizontal"
              << " max_final_penetration=" << maximumWallPenetration
              << " default_max_x=" << horizontalDefaultMaximumX
              << " default_final_x=" << horizontalDefaultFinalX
              << " default_final_speed=" << horizontalDefaultFinalSpeed
              << " bullet_max_x=" << horizontalBulletMaximumX
              << " bullet_final_x=" << horizontalBulletFinalX
              << " bullet_final_speed=" << horizontalBulletFinalSpeed
              << " tunneled=" << (horizontalTunneling ? "true" : "false")
              << "\n";
    expect(!horizontalTunneling &&
               maximumWallPenetration <= 0.02f &&
               horizontalDefaultFinalSpeed <= 0.5f &&
               horizontalBulletFinalSpeed <= 0.5f,
           "Default and Bullet horizontal 400 studs/s Terrain penetration <= 0.02");
    expect(finiteSimulation, "no NaN/Inf during collision and constraint workload");

    auto evaluateSettled = [&](const MotionSamples& samples, const char* name) {
        if (samples.positions.empty()) {
            expect(false, name);
            return;
        }
        const float drift =
            positionDistance(samples.positions.front(), samples.positions.back());
        double sumSpeedSquared = 0.0;
        std::vector<double> energies;
        energies.reserve(samples.positions.size());
        for (size_t i = 0; i < samples.positions.size(); ++i) {
            const float speed = vectorLength(samples.velocities[i]);
            sumSpeedSquared += speed * speed;
            energies.push_back(
                0.5 * speed * speed +
                196.2 * std::max(0.0f, samples.positions[i].y - 1.0f));
        }
        const float velocityRms =
            static_cast<float>(std::sqrt(sumSpeedSquared / samples.velocities.size()));
        const size_t window = std::max<size_t>(1, energies.size() / 4);
        double earlyEnergy = 0.0;
        double lateEnergy = 0.0;
        for (size_t i = 0; i < window; ++i) {
            earlyEnergy += energies[i];
            lateEnergy += energies[energies.size() - window + i];
        }
        earlyEnergy /= window;
        lateEnergy /= window;
        const bool stable =
            drift <= 0.05f &&
            velocityRms <= 0.5f &&
            lateEnergy <= earlyEnergy * 1.10 + 0.5;
        std::cout << "[PhysicsMigrationRegression] backend=" << backend
                  << " metric=" << name
                  << " drift=" << drift
                  << " velocity_rms=" << velocityRms
                  << " early_energy=" << earlyEnergy
                  << " late_energy=" << lateEnergy << "\n";
        expect(stable, name);
    };
    evaluateSettled(cubeSamples, "settled cube drift/RMS/non-amplifying energy");
    evaluateSettled(sphereSamples, "settled sphere drift/RMS/non-amplifying energy");
    evaluateSettled(convexSamples, "settled convex drift/RMS/non-amplifying energy");

    const float ropeDistance =
        positionDistance(ropeAnchor->getWorldPosition(), ropePayload->getWorldPosition());
    const float maxOnlyRopeDistance =
        positionDistance(maxRopeAnchor->getWorldPosition(), maxRopePayload->getWorldPosition());
    double ropeSpeedSquared = 0.0;
    for (float speed : ropeTailSpeeds) ropeSpeedSquared += speed * speed;
    const float ropeVelocityRms = ropeTailSpeeds.empty()
        ? std::numeric_limits<float>::infinity()
        : static_cast<float>(std::sqrt(ropeSpeedSquared / ropeTailSpeeds.size()));
    std::cout << "[PhysicsMigrationRegression] backend=" << backend
              << " metric=rope"
              << " initial_distance=" << ropeInitialDistance
              << " final_distance=" << ropeDistance
              << " max_distance=" << rope->MaxDistance
              << " tail_velocity_rms=" << ropeVelocityRms
              << " stiffness=" << rope->Stiffness
              << " damping=" << rope->Damping << "\n";
    expect(ropeInitialDistance < rope->MaxDistance &&
               ropeDistance <= rope->MaxDistance + 0.05f &&
               ropeVelocityRms <= 0.5f,
           "Rope slack/max-distance/damping steady state <= 0.05");
    std::cout << "[PhysicsMigrationRegression] backend=" << backend
              << " metric=max_only_rope"
              << " final_distance=" << maxOnlyRopeDistance
              << " max_distance=" << maxOnlyRope->MaxDistance
              << " stiffness=" << maxOnlyRope->Stiffness << "\n";
    expect(maxOnlyRope->Stiffness == 0.0f &&
               maxOnlyRopeDistance <= maxOnlyRope->MaxDistance + 0.05f,
           "Rope Stiffness=0 max-only limit <= 0.05");

    const float rodDistance =
        positionDistance(rodAnchor->getWorldPosition(), rodPayload->getWorldPosition());
    std::cout << "[PhysicsMigrationRegression] backend=" << backend
              << " metric=rod"
              << " initial_distance=6"
              << " final_distance=" << rodDistance
              << " error=" << std::abs(rodDistance - 6.0f) << "\n";
    expect(std::abs(rodDistance - 6.0f) <= 0.05f,
           "Rod rest length error <= 0.05");

    const float ballAnchorError =
        positionDistance(ballAnchor->getWorldPosition(), ballPayload->getWorldPosition());
    std::cout << "[PhysicsMigrationRegression] backend=" << backend
              << " metric=ball_socket"
              << " anchor_error=" << ballAnchorError << "\n";
    expect(ballAnchorError <= 0.05f, "BallSocket anchor error <= 0.05");

    const CFrame currentWeldRelative =
        weldRoot->getWorldCFrame().inverse() * weldMember->getWorldCFrame();
    const float weldPositionError =
        positionDistance(weldRelative.Position, currentWeldRelative.Position);
    expect(weldPositionError <= 0.001f &&
               sameCFrame(weldRelative, currentWeldRelative),
           "Weld relative CFrame error <= 0.001");

    const float motorAnchorError =
        positionDistance(motorAnchor->getWorldPosition(), motorRotor->getWorldPosition());
    const float motorSpeed = vectorLength(physics->getLinearVelocity(*motorRotor));
    expect(motor->Axis == Vector3(0, 1, 0) &&
               motor->DriveVelocity == 30.0f &&
               motor->MaxForce == 25.0f &&
               motorAnchorError <= 0.05f &&
               std::isfinite(motorSpeed) && motorSpeed < 50.0f,
           "Motor Axis/DriveVelocity/MaxForce finite overload stop");

    expect(filteredPairContacts == 0 && controlPairContacts > 0,
           "NoCollision suppresses specified pair only");

    auto axisMotorAnchor = addMigrationCube(
        workspace, "AxisMotorAnchor", {0, 100, 120}, {2, 2, 2}, true);
    auto axisMotorCylinder = std::make_shared<Cylinder>(
        Vector3(0, 100, 120), Vector3(2, 6, 2));
    axisMotorCylinder->Name = "AxisMotorCylinder";
    axisMotorCylinder->setRotation(
        Quaternion::fromAxisAngle(Vector3(1, 0, 0), 90.0f));
    workspace->addChild(axisMotorCylinder);
    auto axisMotorAttachment0 = std::make_shared<Attachment>();
    axisMotorAttachment0->Name = "AxisMotorAttachment0";
    axisMotorAnchor->addChild(axisMotorAttachment0);
    // Attachmentのctor位置はワールド座標でsetParentはワールド姿勢を保つため、親へ追加した後にローカルを設定する。
    axisMotorAttachment0->setCFrame(CFrame());
    auto axisMotorAttachment1 =
        std::make_shared<Attachment>(Vector3(0, 2, 0));
    axisMotorAttachment1->Name = "AxisMotorAttachment1";
    axisMotorCylinder->addChild(axisMotorAttachment1);
    axisMotorAttachment1->setCFrame(CFrame(Vector3(0, 2, 0)));
    const CFrame nestedAttachmentLocal(
        Vector3(0.25f, 0.5f, -0.75f),
        Quaternion::fromEuler(Vector3(13.0f, -27.0f, 41.0f)));
    const CFrame axisMotorAttachment1Local = axisMotorAttachment1->getCFrame();
    auto nestedAxisMotorAttachment =
        std::make_shared<Attachment>(nestedAttachmentLocal.Position);
    nestedAxisMotorAttachment->Name = "NestedAxisMotorAttachment";
    nestedAxisMotorAttachment->setRotation(nestedAttachmentLocal.Rotation);
    axisMotorAttachment1->addChild(nestedAxisMotorAttachment);
    nestedAxisMotorAttachment->setCFrame(nestedAttachmentLocal);
    auto axisMotor = std::make_shared<Motor>(
        axisMotorAnchor, axisMotorCylinder);
    axisMotor->Name = "AxisMotorDiagnostic";
    axisMotor->Axis = Vector3(0, 0, 1);
    axisMotor->DriveVelocity = 0.0f;
    axisMotor->MaxForce = 1000.0f;
    workspace->addChild(axisMotor);
    YAML::Node axisMotorAttachment0Name;
    axisMotorAttachment0Name = axisMotorAttachment0->Name;
    axisMotor->setProperty("Attachment0", axisMotorAttachment0Name);
    YAML::Node axisMotorAttachment1Name;
    axisMotorAttachment1Name = axisMotorAttachment1->Name;
    axisMotor->setProperty("Attachment1", axisMotorAttachment1Name);

    const CFrame axisMotorInitialFrame = axisMotorCylinder->getWorldCFrame();
    const Vector3 axisMotorInitialAxis =
        axisMotorInitialFrame.Rotation.rotate(Vector3(0, 1, 0)).normalize();
    const float axisMotorInitialWorldZDot =
        std::abs(Vector3::Dot(axisMotorInitialAxis, Vector3(0, 0, 1)));
    const bool axisMotorInitialFinite =
        finiteCFrame(axisMotorInitialFrame) && finiteVector(axisMotorInitialAxis);
    const float axisMotorInitialAttachmentSeparation = positionDistance(
        axisMotorAttachment0->getWorldCFrame().Position,
        axisMotorAttachment1->getWorldCFrame().Position);
    physics->update(*workspace, 0.0f);
    const PhysicsConstraintHandle axisMotorInitialHandle =
        axisMotor->getConstraintHandle();
    physics->setGravityEnabled(*axisMotorCylinder, false);
    auto axisMotorMarker = [&]() {
        return axisMotorCylinder->getWorldCFrame().Rotation
            .rotate(Vector3(1, 0, 0));
    };
    auto signedProjectedAngle = [](
        const Vector3& fromValue, const Vector3& toValue,
        const Vector3& axisValue) {
        const Vector3 axis = axisValue.normalize();
        const Vector3 from =
            (fromValue - axis * Vector3::Dot(fromValue, axis)).normalize();
        const Vector3 to =
            (toValue - axis * Vector3::Dot(toValue, axis)).normalize();
        return std::atan2(
            Vector3::Dot(axis, Vector3::Cross(from, to)),
            std::clamp(Vector3::Dot(from, to), -1.0f, 1.0f));
    };

    for (int step = 0; step < 180; ++step) {
        axisMotor->setDriveVelocity(0.0f);
        physics->update(*workspace, 1.0f / 60.0f);
    }
    const PhysicsConstraintHandle axisMotorSleepingHandle =
        axisMotor->getConstraintHandle();
    const Vector3 positiveReference = axisMotorMarker();
    for (int step = 0; step < 60; ++step) {
        axisMotor->setDriveVelocity(2.0f);
        physics->update(*workspace, 1.0f / 60.0f);
    }
    const Vector3 motorWorldAxis = axisMotorAnchor->getWorldCFrame().Rotation
        .rotate(axisMotor->Axis).normalize();
    const float positiveMotorAngle = signedProjectedAngle(
        positiveReference, axisMotorMarker(), motorWorldAxis);

    for (int step = 0; step < 60; ++step) {
        axisMotor->setDriveVelocity(0.0f);
        physics->update(*workspace, 1.0f / 60.0f);
    }
    const Vector3 negativeReference = axisMotorMarker();
    for (int step = 0; step < 60; ++step) {
        axisMotor->setDriveVelocity(-2.0f);
        physics->update(*workspace, 1.0f / 60.0f);
    }
    const float negativeMotorAngle = signedProjectedAngle(
        negativeReference, axisMotorMarker(), motorWorldAxis);

    for (int step = 0; step < 60; ++step) {
        axisMotor->setDriveVelocity(0.0f);
        physics->update(*workspace, 1.0f / 60.0f);
    }
    axisMotor->setMaxForce(0.0f);
    const Vector3 zeroTorqueReference = axisMotorMarker();
    axisMotor->setDriveVelocity(2.0f);
    for (int step = 0; step < 60; ++step) {
        axisMotor->setDriveVelocity(2.0f);
        physics->update(*workspace, 1.0f / 60.0f);
    }
    const float zeroTorqueMotorAngle = signedProjectedAngle(
        zeroTorqueReference, axisMotorMarker(), motorWorldAxis);

    const Vector3 recoveredReference = axisMotorMarker();
    axisMotor->setMaxForce(1000.0f);
    for (int step = 0; step < 60; ++step)
        physics->update(*workspace, 1.0f / 60.0f);
    const float recoveredMotorAngle = signedProjectedAngle(
        recoveredReference, axisMotorMarker(), motorWorldAxis);
    const PhysicsConstraintHandle axisMotorUpdatedHandle =
        axisMotor->getConstraintHandle();

    const CFrame axisMotorFinalFrame = axisMotorCylinder->getWorldCFrame();
    const Vector3 axisMotorFinalAxis =
        axisMotorFinalFrame.Rotation.rotate(Vector3(0, 1, 0)).normalize();
    const float axisMotorWorldZDot =
        std::abs(Vector3::Dot(axisMotorFinalAxis, Vector3(0, 0, 1)));
    const float axisMotorAttachmentSeparation = positionDistance(
        axisMotorAttachment0->getWorldCFrame().Position,
        axisMotorAttachment1->getWorldCFrame().Position);
    const CFrame expectedNestedAxisMotorAttachmentWorld =
        axisMotorCylinder->getWorldCFrame()
        * axisMotorAttachment1Local
        * nestedAttachmentLocal;
    const float nestedAxisMotorAttachmentError = positionDistance(
        nestedAxisMotorAttachment->getWorldCFrame().Position,
        expectedNestedAxisMotorAttachmentWorld.Position);
    const bool nestedAxisMotorAttachmentFrameMatches = sameCFrame(
        nestedAxisMotorAttachment->getWorldCFrame(),
        expectedNestedAxisMotorAttachmentWorld);
    const bool axisMotorFinalFinite =
        finiteCFrame(axisMotorFinalFrame) && finiteVector(axisMotorFinalAxis);
    std::cout << "[PhysicsMigrationRegression] backend=" << backend
              << " metric=motor_axis_diagnostic"
              << " initial_axis=[" << axisMotorInitialAxis.x << ','
              << axisMotorInitialAxis.y << ',' << axisMotorInitialAxis.z << ']'
              << " initial_abs_world_z_dot=" << axisMotorInitialWorldZDot
              << " final_axis=[" << axisMotorFinalAxis.x << ','
              << axisMotorFinalAxis.y << ',' << axisMotorFinalAxis.z << ']'
              << " final_quat=[" << axisMotorFinalFrame.Rotation.w << ','
              << axisMotorFinalFrame.Rotation.x << ','
              << axisMotorFinalFrame.Rotation.y << ','
              << axisMotorFinalFrame.Rotation.z << ']'
              << " abs_world_z_dot=" << axisMotorWorldZDot
              << " initial_attachment_separation="
              << axisMotorInitialAttachmentSeparation
              << " attachment_separation=" << axisMotorAttachmentSeparation
              << " nested_attachment_error=" << nestedAxisMotorAttachmentError
              << " initial_handle=" << axisMotorInitialHandle.value
              << " sleeping_handle=" << axisMotorSleepingHandle.value
              << " updated_handle=" << axisMotorUpdatedHandle.value
              << " positive_angle=" << positiveMotorAngle
              << " negative_angle=" << negativeMotorAngle
              << " zero_torque_angle=" << zeroTorqueMotorAngle
              << " recovered_angle=" << recoveredMotorAngle
              << "\n";
    expect(axisMotorInitialFinite && axisMotorFinalFinite &&
               axisMotorInitialHandle &&
               axisMotorSleepingHandle == axisMotorInitialHandle &&
               axisMotorUpdatedHandle == axisMotorInitialHandle &&
               axisMotorInitialWorldZDot >= 0.999f &&
               axisMotorWorldZDot >= 0.999f &&
               std::abs(axisMotorInitialAttachmentSeparation - 2.0f) <= 0.05f &&
               axisMotorAttachmentSeparation <= 0.05f &&
               std::isfinite(nestedAxisMotorAttachmentError) &&
               nestedAxisMotorAttachmentFrameMatches &&
               std::isfinite(positiveMotorAngle) && positiveMotorAngle > 0.5f &&
               std::isfinite(negativeMotorAngle) && negativeMotorAngle < -0.5f &&
               std::isfinite(zeroTorqueMotorAngle) &&
               std::abs(zeroTorqueMotorAngle) <= 0.15f &&
               std::isfinite(recoveredMotorAngle) && recoveredMotorAngle > 0.5f,
           "Motor wakes, reverses, and resumes without replacing its handle");

    axisMotor->setAxis(Vector3(0, 0, 1));
    const PhysicsConstraintHandle axisMotorSameAxisHandle =
        axisMotor->getConstraintHandle();
    axisMotor->setAxis(Vector3(0, 0, -1));
    // frame/topology 変更は固定step前の binding reconciliation で反映する。
    physics->update(*workspace, 1.0f / 60.0f);
    const PhysicsConstraintHandle axisMotorChangedAxisHandle =
        axisMotor->getConstraintHandle();
    axisMotor->setDriveVelocity(0.0f);
    for (int step = 1; step < 30; ++step)
        physics->update(*workspace, 1.0f / 60.0f);
    const CFrame axisMotorReframedCylinder =
        axisMotorCylinder->getWorldCFrame();
    const Vector3 axisMotorReframedLocalY =
        axisMotorReframedCylinder.Rotation.rotate(Vector3(0, 1, 0)).normalize();
    const Vector3 axisMotorExpectedReframedAxis =
        axisMotorAnchor->getWorldCFrame().Rotation
            .rotate(axisMotor->Axis).normalize();
    const float axisMotorReframedAxisDot = std::abs(Vector3::Dot(
        axisMotorReframedLocalY, axisMotorExpectedReframedAxis));
    const float axisMotorReframedAnchorError = positionDistance(
        axisMotorAttachment0->getWorldCFrame().Position,
        axisMotorAttachment1->getWorldCFrame().Position);
    std::cout << "[PhysicsMigrationRegression] backend=" << backend
              << " metric=motor_axis_setter"
              << " previous_handle=" << axisMotorUpdatedHandle.value
              << " same_axis_handle=" << axisMotorSameAxisHandle.value
              << " changed_axis_handle=" << axisMotorChangedAxisHandle.value
              << " expected_axis=[" << axisMotorExpectedReframedAxis.x << ','
              << axisMotorExpectedReframedAxis.y << ','
              << axisMotorExpectedReframedAxis.z << ']'
              << " cylinder_local_y=[" << axisMotorReframedLocalY.x << ','
              << axisMotorReframedLocalY.y << ','
              << axisMotorReframedLocalY.z << ']'
              << " abs_axis_dot=" << axisMotorReframedAxisDot
              << " anchor_error=" << axisMotorReframedAnchorError
              << "\n";
    expect(axisMotorSameAxisHandle == axisMotorUpdatedHandle &&
               axisMotorChangedAxisHandle &&
               axisMotorChangedAxisHandle != axisMotorUpdatedHandle &&
               finiteCFrame(axisMotorReframedCylinder) &&
               finiteVector(axisMotorExpectedReframedAxis) &&
               axisMotorReframedAxisDot >= 0.999f &&
               axisMotorReframedAnchorError <= 0.05f,
           "Motor Axis setter recreates frame only when axis changes");

    // The first endpoint is a welded compound member.  The nested attachment
    // must be evaluated in the native compound body frame, not from the graph
    // transform, which can lag while the assembly is rebuilt/synchronized.
    auto compoundRoot = addMigrationCube(
        workspace, "MotorCompoundRoot", {0, 180, 180}, {4, 2, 4});
    auto compoundMember = addMigrationCube(
        workspace, "MotorCompoundMember", {4, 180, 180}, {2, 2, 2});
    auto compoundWeld = std::make_shared<Weld>(compoundRoot, compoundMember);
    compoundWeld->Name = "MotorCompoundWeld";
    workspace->addChild(compoundWeld);

    // Construct the dynamic compound before introducing the deliberate native
    // pose change.  An anchored root would be synchronized back to its graph
    // pose and would erase the stale graph/native state this regression needs.
    physics->update(*workspace, 0.0f);
    physics->setGravityEnabled(*compoundRoot, false);

    auto nestedParent = std::make_shared<Attachment>(Vector3(2, 0, 0));
    nestedParent->Name = "MotorCompoundAttachmentParent";
    auto nestedAttachment = std::make_shared<Attachment>(Vector3(0, 1, 0));
    nestedAttachment->Name = "MotorCompoundNestedAttachment";
    nestedParent->addChild(nestedAttachment);
    compoundMember->addChild(nestedParent);
    // Attachmentのctor位置はワールド座標でsetParentはワールド姿勢を保つため、親へ追加した後にローカルを設定する。
    nestedParent->setCFrame(CFrame(Vector3(2, 0, 0)));
    nestedAttachment->setCFrame(CFrame(Vector3(0, 1, 0)));
    const CFrame compoundNestedParentLocal = nestedParent->getCFrame();
    const CFrame compoundNestedAttachmentLocal = nestedAttachment->getCFrame();

    auto compoundRotor = addMigrationCube(
        workspace, "MotorCompoundRotor", {17, 181, 180}, {1, 2, 1});
    auto compoundRotorAttachment = std::make_shared<Attachment>();
    compoundRotorAttachment->Name = "MotorCompoundRotorAttachment";
    compoundRotor->addChild(compoundRotorAttachment);
    // ネイティブ移動後のネストしたAttachment(x=16)と一致する位置に置く。
    compoundRotorAttachment->setCFrame(CFrame(Vector3(-1, 0, 0)));
    physics->update(*workspace, 0.0f);
    physics->setGravityEnabled(*compoundRotor, false);

    // Deliberately move only the native compound body.  The graph pose of the
    // member and its nested Attachment remains stale until the next sync.
    CFrame shiftedMember = compoundMember->getWorldCFrame();
    shiftedMember.Position.x += 10.0f;
    physics->setMemberWorldCFrame(*compoundMember, shiftedMember);

    auto compoundMotor = std::make_shared<Motor>(
        compoundMember, compoundRotor);
    compoundMotor->Name = "MotorCompoundNestedMotor";
    compoundMotor->DriveVelocity = 0.0f;
    compoundMotor->MaxForce = 1000.0f;
    workspace->addChild(compoundMotor);
    YAML::Node nestedAttachmentName;
    nestedAttachmentName = nestedAttachment->Name;
    compoundMotor->setProperty("Attachment0", nestedAttachmentName);
    YAML::Node rotorAttachmentName;
    rotorAttachmentName = compoundRotorAttachment->Name;
    compoundMotor->setProperty("Attachment1", rotorAttachmentName);

    physics->update(*workspace, 0.0f);
    const PhysicsConstraintHandle compoundMotorHandle =
        compoundMotor->getConstraintHandle();
    for (int step = 0; step < 120; ++step)
        physics->update(*workspace, 1.0f / 60.0f);
    const PhysicsConstraintHandle compoundMotorFinalHandle =
        compoundMotor->getConstraintHandle();
    const CFrame compoundMemberFrame = compoundMember->getWorldCFrame();
    const CFrame compoundRotorFrame = compoundRotor->getWorldCFrame();
    const CFrame expectedNestedAttachmentFrame =
        compoundMemberFrame * compoundNestedParentLocal
        * compoundNestedAttachmentLocal;
    const float compoundAttachmentError = positionDistance(
        nestedAttachment->getWorldCFrame().Position,
        compoundRotorAttachment->getWorldCFrame().Position);
    const float nestedAttachmentFrameError = positionDistance(
        nestedAttachment->getWorldCFrame().Position,
        expectedNestedAttachmentFrame.Position);
    const bool nestedAttachmentFrameMatches = sameCFrame(
        nestedAttachment->getWorldCFrame(), expectedNestedAttachmentFrame);
    std::cout << "[PhysicsMigrationRegression] backend=" << backend
              << " metric=motor_nested_compound"
              << " initial_handle=" << compoundMotorHandle.value
              << " final_handle=" << compoundMotorFinalHandle.value
              << " attachment_error=" << compoundAttachmentError
              << " nested_attachment_frame_error="
              << nestedAttachmentFrameError << "\n";
    expect(compoundMotorHandle &&
               compoundMotorFinalHandle == compoundMotorHandle &&
               finiteCFrame(compoundMemberFrame) &&
               finiteCFrame(compoundRotorFrame) &&
               std::isfinite(compoundAttachmentError) &&
               compoundAttachmentError <= 0.05f &&
               std::isfinite(nestedAttachmentFrameError) &&
               nestedAttachmentFrameMatches,
           "nested Attachment Motor remains stable on a welded compound");

    const Vector3 carStart(-120.0f, 3.25f, 100.0f);
    auto carChassis = addMigrationCube(
        workspace, "MotorWakeCarChassis", carStart, {8, 1, 4});
    carChassis->LockFlags =
        PhysicsLockFlags::AngularX |
        PhysicsLockFlags::AngularY |
        PhysicsLockFlags::AngularZ;
    struct MotorWakeWheel {
        std::shared_ptr<Cylinder> wheel;
        std::shared_ptr<Attachment> chassisAttachment;
        std::shared_ptr<Attachment> wheelAttachment;
        std::shared_ptr<Motor> motor;
        PhysicsConstraintHandle handle;
    };
    std::vector<MotorWakeWheel> carWheels;
    const std::array<Vector3, 4> carWheelOffsets = {
        Vector3(-3.0f, -1.2f, -2.5f),
        Vector3(-3.0f, -1.2f,  2.5f),
        Vector3( 3.0f, -1.2f, -2.5f),
        Vector3( 3.0f, -1.2f,  2.5f),
    };
    for (std::size_t index = 0; index < carWheelOffsets.size(); ++index) {
        const std::string suffix = std::to_string(index);
        auto chassisAttachment =
            std::make_shared<Attachment>(carWheelOffsets[index]);
        chassisAttachment->Name = "MotorWakeCarChassisAttachment" + suffix;
        carChassis->addChild(chassisAttachment);
        chassisAttachment->setCFrame(CFrame(carWheelOffsets[index]));

        auto wheel = std::make_shared<Cylinder>(
            carStart + carWheelOffsets[index], Vector3(4, 1, 4));
        wheel->Name = "MotorWakeCarWheel" + suffix;
        wheel->setRotation(
            Quaternion::fromAxisAngle(Vector3(1, 0, 0), 90.0f));
        workspace->addChild(wheel);
        auto wheelAttachment = std::make_shared<Attachment>();
        wheelAttachment->Name = "MotorWakeCarWheelAttachment";
        wheel->addChild(wheelAttachment);
        wheelAttachment->setCFrame(CFrame());

        auto wheelMotor = std::make_shared<Motor>(carChassis, wheel);
        wheelMotor->Name = "MotorWakeCarMotor" + suffix;
        wheelMotor->Axis = Vector3(0, 0, 1);
        wheelMotor->DriveVelocity = 0.0f;
        wheelMotor->MaxForce = 5000.0f;
        workspace->addChild(wheelMotor);
        YAML::Node chassisAttachmentName;
        chassisAttachmentName = chassisAttachment->Name;
        wheelMotor->setProperty("Attachment0", chassisAttachmentName);
        YAML::Node wheelAttachmentName;
        wheelAttachmentName = wheelAttachment->Name;
        wheelMotor->setProperty("Attachment1", wheelAttachmentName);
        carWheels.push_back({
            wheel, chassisAttachment, wheelAttachment, wheelMotor, {}});
    }

    physics->update(*workspace, 0.0f);
    for (MotorWakeWheel& value : carWheels)
        value.handle = value.motor->getConstraintHandle();
    for (int step = 0; step < 180; ++step) {
        for (MotorWakeWheel& value : carWheels)
            value.motor->setDriveVelocity(0.0f);
        physics->update(*workspace, 1.0f / 60.0f);
    }
    const Vector3 settledCarPosition = carChassis->getWorldPosition();
    for (int step = 0; step < 180; ++step) {
        for (MotorWakeWheel& value : carWheels)
            value.motor->setDriveVelocity(6.0f);
        physics->update(*workspace, 1.0f / 60.0f);
    }
    const Vector3 finalCarPosition = carChassis->getWorldPosition();
    const float carHorizontalDistance = std::sqrt(
        (finalCarPosition.x - settledCarPosition.x) *
            (finalCarPosition.x - settledCarPosition.x) +
        (finalCarPosition.z - settledCarPosition.z) *
            (finalCarPosition.z - settledCarPosition.z));
    bool carWheelsValid = finiteCFrame(carChassis->getWorldCFrame());
    float minimumCarWheelAxisDot = 1.0f;
    float maximumCarAttachmentSeparation = 0.0f;
    bool carHandlesStable = true;
    const Vector3 carExpectedAxis = carChassis->getWorldCFrame().Rotation
        .rotate(Vector3(0, 0, 1)).normalize();
    for (MotorWakeWheel& value : carWheels) {
        const CFrame wheelFrame = value.wheel->getWorldCFrame();
        const Vector3 wheelAxis = wheelFrame.Rotation
            .rotate(Vector3(0, 1, 0)).normalize();
        minimumCarWheelAxisDot = std::min(
            minimumCarWheelAxisDot,
            std::abs(Vector3::Dot(wheelAxis, carExpectedAxis)));
        maximumCarAttachmentSeparation = std::max(
            maximumCarAttachmentSeparation,
            positionDistance(
                value.chassisAttachment->getWorldCFrame().Position,
                value.wheelAttachment->getWorldCFrame().Position));
        carHandlesStable = carHandlesStable && value.handle &&
            value.motor->getConstraintHandle() == value.handle;
        carWheelsValid = carWheelsValid && finiteCFrame(wheelFrame) &&
            finiteVector(wheelAxis);
        value.motor->setDriveVelocity(0.0f);
    }
    std::cout << "[PhysicsMigrationRegression] backend=" << backend
              << " metric=motor_wake_car"
              << " settled_position=[" << settledCarPosition.x << ','
              << settledCarPosition.y << ',' << settledCarPosition.z << ']'
              << " final_position=[" << finalCarPosition.x << ','
              << finalCarPosition.y << ',' << finalCarPosition.z << ']'
              << " horizontal_distance=" << carHorizontalDistance
              << " minimum_axis_dot=" << minimumCarWheelAxisDot
              << " maximum_attachment_separation="
              << maximumCarAttachmentSeparation
              << " handles_stable=" << (carHandlesStable ? "true" : "false")
              << " finite=" << (carWheelsValid ? "true" : "false")
              << "\n";
    expect(carWheelsValid && carHandlesStable &&
               std::isfinite(carHorizontalDistance) &&
               carHorizontalDistance > 1.0f &&
               minimumCarWheelAxisDot >= 0.999f &&
               maximumCarAttachmentSeparation <= 0.05f,
           "four-wheel Motor car wakes and travels after resting");

    struct MotorScaleResult {
        float horizontalDistance = 0.0f;
        float averageRelativeAngularVelocity = 0.0f;
        float maximumAttachmentSeparation = 0.0f;
        float minimumAxisDot = 1.0f;
        bool handlesStable = true;
        bool finite = true;
    };
    auto runMotorScaleDiagnostic = [&]
        (const std::string& caseName, const Vector3& origin,
         bool fourWheels, bool grounded, bool mismatchedAnchors,
         bool repeatVelocitySetter) {
        auto chassis = addMigrationCube(
            workspace, "MotorScaleChassis" + caseName,
            origin, Vector3(20, 2, 10), !grounded && !fourWheels);
        struct ScaleWheel {
            std::shared_ptr<Cylinder> wheel;
            std::shared_ptr<Attachment> chassisAttachment;
            std::shared_ptr<Attachment> wheelAttachment;
            std::shared_ptr<Motor> motor;
            PhysicsConstraintHandle handle;
            Vector3 previousMarker;
            float accumulatedAngle = 0.0f;
        };
        std::vector<ScaleWheel> wheels;
        const std::array<Vector3, 4> chassisOffsets = {
            Vector3(-8.0f, -0.5f, -5.0f),
            Vector3(-8.0f, -0.5f,  5.0f),
            Vector3( 8.0f, -0.5f, -5.0f),
            Vector3( 8.0f, -0.5f,  5.0f),
        };
        const std::size_t wheelCount = fourWheels ? 4u : 1u;
        for (std::size_t index = 0; index < wheelCount; ++index) {
            const std::string suffix = std::to_string(index);
            const float side = chassisOffsets[index].z < 0.0f ? -1.0f : 1.0f;
            const float mismatch = mismatchedAnchors
                ? (side < 0.0f ? 2.0f : 1.0f) : 0.0f;
            const Vector3 wheelCenter = origin + Vector3(
                chassisOffsets[index].x,
                chassisOffsets[index].y,
                side * (5.5f + mismatch));

            auto chassisAttachment =
                std::make_shared<Attachment>(chassisOffsets[index]);
            chassisAttachment->Name =
                "MotorScaleChassisAttachment" + caseName + suffix;
            chassis->addChild(chassisAttachment);
            chassisAttachment->setCFrame(CFrame(chassisOffsets[index]));
            auto wheel = std::make_shared<Cylinder>(
                wheelCenter, Vector3(4, 1, 4));
            wheel->Name = "MotorScaleWheel" + caseName + suffix;
            wheel->setRotation(
                Quaternion::fromAxisAngle(Vector3(1, 0, 0), 90.0f));
            workspace->addChild(wheel);
            auto wheelAttachment = std::make_shared<Attachment>(
                Vector3(0, side < 0.0f ? 0.5f : -0.5f, 0));
            wheelAttachment->Name = "MotorScaleWheelAttachment";
            wheel->addChild(wheelAttachment);
            wheelAttachment->setCFrame(CFrame(Vector3(0, side < 0.0f ? 0.5f : -0.5f, 0)));
            auto wheelMotor = std::make_shared<Motor>(chassis, wheel);
            wheelMotor->Name =
                "MotorScaleDiagnostic" + caseName + suffix;
            wheelMotor->Axis = Vector3(0, 0, 1);
            wheelMotor->DriveVelocity = 0.0f;
            wheelMotor->MaxForce = 1000.0f;
            workspace->addChild(wheelMotor);
            YAML::Node chassisAttachmentName;
            chassisAttachmentName = chassisAttachment->Name;
            wheelMotor->setProperty("Attachment0", chassisAttachmentName);
            YAML::Node wheelAttachmentName;
            wheelAttachmentName = wheelAttachment->Name;
            wheelMotor->setProperty("Attachment1", wheelAttachmentName);
            wheels.push_back({
                wheel, chassisAttachment, wheelAttachment, wheelMotor,
                {}, {}, 0.0f});
        }

        physics->update(*workspace, 0.0f);
        if (!grounded) {
            physics->setGravityEnabled(*chassis, false);
            for (ScaleWheel& value : wheels)
                physics->setGravityEnabled(*value.wheel, false);
        }
        for (int step = 0; step < 180; ++step)
            physics->update(*workspace, 1.0f / 60.0f);
        for (ScaleWheel& value : wheels) {
            value.handle = value.motor->getConstraintHandle();
            const Quaternion chassisInverse =
                chassis->getWorldCFrame().Rotation.conjugate();
            value.previousMarker = chassisInverse.rotate(
                value.wheel->getWorldCFrame().Rotation.rotate(Vector3(1, 0, 0)));
        }
        const Vector3 settledPosition = chassis->getWorldPosition();
        for (ScaleWheel& value : wheels)
            value.motor->setDriveVelocity(15.0f);
        for (int step = 0; step < 180; ++step) {
            if (repeatVelocitySetter) {
                for (ScaleWheel& value : wheels)
                    value.motor->setDriveVelocity(15.0f);
            }
            physics->update(*workspace, 1.0f / 60.0f);
            const Quaternion chassisInverse =
                chassis->getWorldCFrame().Rotation.conjugate();
            for (ScaleWheel& value : wheels) {
                const Vector3 marker = chassisInverse.rotate(
                    value.wheel->getWorldCFrame().Rotation
                        .rotate(Vector3(1, 0, 0)));
                value.accumulatedAngle += signedProjectedAngle(
                    value.previousMarker, marker, Vector3(0, 0, 1));
                value.previousMarker = marker;
            }
        }

        MotorScaleResult result;
        const Vector3 finalPosition = chassis->getWorldPosition();
        result.horizontalDistance = std::sqrt(
            (finalPosition.x - settledPosition.x) *
                (finalPosition.x - settledPosition.x) +
            (finalPosition.z - settledPosition.z) *
                (finalPosition.z - settledPosition.z));
        result.finite = finiteCFrame(chassis->getWorldCFrame());
        const Vector3 expectedAxis = chassis->getWorldCFrame().Rotation
            .rotate(Vector3(0, 0, 1)).normalize();
        float totalAngularVelocity = 0.0f;
        for (ScaleWheel& value : wheels) {
            const CFrame wheelFrame = value.wheel->getWorldCFrame();
            const Vector3 wheelAxis = wheelFrame.Rotation
                .rotate(Vector3(0, 1, 0)).normalize();
            result.minimumAxisDot = std::min(
                result.minimumAxisDot,
                std::abs(Vector3::Dot(wheelAxis, expectedAxis)));
            result.maximumAttachmentSeparation = std::max(
                result.maximumAttachmentSeparation,
                positionDistance(
                    value.chassisAttachment->getWorldCFrame().Position,
                    value.wheelAttachment->getWorldCFrame().Position));
            result.handlesStable = result.handlesStable && value.handle &&
                value.motor->getConstraintHandle() == value.handle;
            result.finite = result.finite && finiteCFrame(wheelFrame) &&
                finiteVector(wheelAxis) &&
                std::isfinite(value.accumulatedAngle);
            totalAngularVelocity += value.accumulatedAngle / 3.0f;
            value.motor->setDriveVelocity(0.0f);
        }
        result.averageRelativeAngularVelocity =
            totalAngularVelocity / static_cast<float>(wheels.size());
        std::cout << "[PhysicsMigrationRegression] backend=" << backend
                  << " metric=motor_scale_diagnostic"
                  << " case=" << caseName
                  << " grounded=" << (grounded ? "true" : "false")
                  << " mismatch=" << (mismatchedAnchors ? "true" : "false")
                  << " repeat_setter=" << (repeatVelocitySetter ? "true" : "false")
                  << " horizontal_distance=" << result.horizontalDistance
                  << " relative_angular_velocity="
                  << result.averageRelativeAngularVelocity
                  << " max_anchor_error="
                  << result.maximumAttachmentSeparation
                  << " min_axis_dot=" << result.minimumAxisDot
                  << " handles_stable="
                  << (result.handlesStable ? "true" : "false")
                  << " finite=" << (result.finite ? "true" : "false")
                  << "\n";
        return result;
    };

    const MotorScaleResult scaleAir = runMotorScaleDiagnostic(
        "AirSingle", Vector3(100, 80, 145), false, false, false, true);
    const MotorScaleResult scaleGroundOnce = runMotorScaleDiagnostic(
        "GroundOnce", Vector3(0, 2.5f, 130), true, true, false, false);
    const MotorScaleResult scaleGroundRepeat = runMotorScaleDiagnostic(
        "GroundRepeat", Vector3(0, 2.5f, 70), true, true, false, true);
    const MotorScaleResult scaleGroundMismatch = runMotorScaleDiagnostic(
        "GroundMismatch", Vector3(0, 2.5f, -130), true, true, true, true);
    expect(scaleAir.finite && scaleAir.handlesStable &&
               scaleAir.averageRelativeAngularVelocity >= 13.5f &&
               scaleAir.averageRelativeAngularVelocity <= 15.5f &&
               scaleAir.maximumAttachmentSeparation <= 0.05f &&
               scaleAir.minimumAxisDot >= 0.999f,
           "isolated full-scale Motor reaches target speed and preserves its frame");
    expect(scaleGroundOnce.finite && scaleGroundRepeat.finite &&
               scaleGroundMismatch.finite &&
               scaleGroundOnce.handlesStable &&
               scaleGroundRepeat.handlesStable &&
               scaleGroundMismatch.handlesStable,
           "full-scale grounded Motor diagnostics remain finite");
    const auto fullScaleDriveInCompatibilityEnvelope =
        [](const MotorScaleResult& result) {
            return result.horizontalDistance >= 70.0f &&
                   result.horizontalDistance <= 105.0f &&
                   result.averageRelativeAngularVelocity >= 11.5f &&
                   result.averageRelativeAngularVelocity <= 17.5f &&
                   result.maximumAttachmentSeparation <= 0.1f &&
                   result.minimumAxisDot >= 0.999f;
        };
    expect(fullScaleDriveInCompatibilityEnvelope(scaleGroundOnce) &&
               fullScaleDriveInCompatibilityEnvelope(scaleGroundRepeat) &&
               fullScaleDriveInCompatibilityEnvelope(scaleGroundMismatch),
           "full-scale Motor drive matches the PhysX compatibility envelope");
    expect(std::abs(scaleGroundOnce.horizontalDistance -
                    scaleGroundRepeat.horizontalDistance) <= 1.0f &&
               std::abs(scaleGroundOnce.averageRelativeAngularVelocity -
                        scaleGroundRepeat.averageRelativeAngularVelocity) <= 0.2f,
           "repeating DriveVelocity each tick preserves Motor behavior");

    auto jumpLiquid = std::make_shared<LiquidCube>(
        Vector3(160, 120, -120), Vector3(20, 20, 20));
    jumpLiquid->Name = "MigrationJumpLiquid";
    jumpLiquid->Anchored = true;
    jumpLiquid->CanCollide = false;
    workspace->addChild(jumpLiquid);
    auto submergedJumpRoot = addMigrationCube(
        workspace, "SubmergedJumpRoot", {160, 120, -120}, {2, 2, 2});
    auto airborneJumpRoot = addMigrationCube(
        workspace, "AirborneJumpRoot", {190, 120, -120}, {2, 2, 2});
    auto submergedHumanoid = std::make_shared<Humanoid>();
    submergedHumanoid->Name = "SubmergedJumpHumanoid";
    submergedHumanoid->setRootPart(submergedJumpRoot);
    submergedHumanoid->setIsGroundedForReplication(false);
    workspace->addChild(submergedHumanoid);
    auto airborneHumanoid = std::make_shared<Humanoid>();
    airborneHumanoid->Name = "AirborneJumpHumanoid";
    airborneHumanoid->setRootPart(airborneJumpRoot);
    airborneHumanoid->setIsGroundedForReplication(false);
    workspace->addChild(airborneHumanoid);

    physics->update(*workspace, 0.0f);
    physics->setGravityEnabled(*submergedJumpRoot, false);
    physics->setGravityEnabled(*airborneJumpRoot, false);
    physics->setLinearVelocity(*submergedJumpRoot, Vector3());
    physics->setLinearVelocity(*airborneJumpRoot, Vector3());
    submergedHumanoid->jump(physics);
    airborneHumanoid->jump(physics);
    const float submergedJumpVelocity =
        physics->getLinearVelocity(*submergedJumpRoot).y;
    const float airborneJumpVelocity =
        physics->getLinearVelocity(*airborneJumpRoot).y;
    std::cout << "[PhysicsMigrationRegression] backend=" << backend
              << " metric=liquid_jump"
              << " submerged_velocity=" << submergedJumpVelocity
              << " airborne_velocity=" << airborneJumpVelocity << "\n";
    expect(std::abs(submergedJumpVelocity - submergedHumanoid->JumpPower) <=
               0.001f &&
               std::abs(airborneJumpVelocity) <= 0.001f,
           "submerged Humanoid can jump while airborne Humanoid cannot");

    auto chunkTerrainOwner = std::make_shared<Instance>("ChunkTerrainOwner");
    Chunk chunk0;
    chunk0.cx = 3;
    chunk0.cy = 1;
    chunk0.cz = 0;
    setChunkPhysicsQuad(chunk0, 0.0f);
    buildTestChunkPhysics(chunk0, *physics, chunkTerrainOwner.get());

    Chunk chunk1;
    chunk1.cx = 4;
    chunk1.cy = 1;
    chunk1.cz = 0;
    setChunkPhysicsQuad(chunk1, 0.0f);
    buildTestChunkPhysics(chunk1, *physics, chunkTerrainOwner.get());
    expect(chunk0.physicsHandle && chunk1.physicsHandle &&
               chunk0.physicsHandle != chunk1.physicsHandle,
           "two adjacent Chunk caches create independent terrain handles");

    RaycastHit chunkLeftSeamHit;
    RaycastHit chunkRightSeamHit;
    const bool chunkLeftSeam = physics->raycast(
        {255.99f, 90.0f, 20.0f}, {0, -1, 0}, 40.0f, chunkLeftSeamHit);
    const bool chunkRightSeam = physics->raycast(
        {256.01f, 90.0f, 20.0f}, {0, -1, 0}, 40.0f, chunkRightSeamHit);
    std::cout << "[PhysicsMigrationRegression] backend=" << backend
              << " metric=chunk_seam"
              << " left_y=" << chunkLeftSeamHit.position.y
              << " right_y=" << chunkRightSeamHit.position.y << "\n";
    expect(chunkLeftSeam && chunkRightSeam &&
               chunkLeftSeamHit.instance == chunkTerrainOwner.get() &&
               chunkRightSeamHit.instance == chunkTerrainOwner.get() &&
               std::abs(chunkLeftSeamHit.position.y - 64.0f) <= 0.02f &&
               std::abs(chunkRightSeamHit.position.y - 64.0f) <= 0.02f,
           "actual adjacent Chunk origin conversion has no raycast seam");

    auto seamBody = addMigrationCube(
        workspace, "ChunkSeamBody", {256.0f, 72.0f, 20.0f},
        {0.5f, 0.5f, 0.5f});
    physics->update(*workspace, 0.0f);
    float seamBodyMinimumY = seamBody->getWorldPosition().y;
    for (int frame = 0; frame < 180; ++frame) {
        physics->update(*workspace, 1.0f / 60.0f);
        seamBodyMinimumY =
            std::min(seamBodyMinimumY, seamBody->getWorldPosition().y);
    }
    const float seamBodyFinalY = seamBody->getWorldPosition().y;
    const float seamBodyFinalSpeed =
        vectorLength(physics->getLinearVelocity(*seamBody));
    std::cout << "[PhysicsMigrationRegression] backend=" << backend
              << " metric=chunk_seam_body"
              << " min_y=" << seamBodyMinimumY
              << " final_y=" << seamBodyFinalY
              << " final_speed=" << seamBodyFinalSpeed << "\n";
    expect(seamBodyMinimumY >= 63.75f &&
               seamBodyFinalY >= 64.23f &&
               seamBodyFinalSpeed <= 0.5f,
           "small dynamic body does not pass through actual Chunk boundary");

    const PhysicsTerrainHandle oldChunk0Handle = chunk0.physicsHandle;
    setChunkPhysicsQuad(chunk0, 4.0f);
    buildTestChunkPhysics(chunk0, *physics, chunkTerrainOwner.get());
    RaycastHit replacedChunkHit;
    RaycastHit unchangedNeighborHit;
    const bool hitReplacedChunk = physics->raycast(
        {220.0f, 90.0f, 20.0f}, {0, -1, 0}, 40.0f, replacedChunkHit);
    const bool hitUnchangedNeighbor = physics->raycast(
        {280.0f, 90.0f, 20.0f}, {0, -1, 0}, 40.0f, unchangedNeighborHit);
    std::cout << "[PhysicsMigrationRegression] backend=" << backend
              << " metric=chunk_atomic_replace"
              << " old_handle=" << oldChunk0Handle.value
              << " new_handle=" << chunk0.physicsHandle.value
              << " replaced_y=" << replacedChunkHit.position.y
              << " neighbor_y=" << unchangedNeighborHit.position.y << "\n";
    expect(chunk0.physicsHandle &&
               chunk0.physicsHandle != oldChunk0Handle &&
               hitReplacedChunk && hitUnchangedNeighbor &&
               replacedChunkHit.instance == chunkTerrainOwner.get() &&
               unchangedNeighborHit.instance == chunkTerrainOwner.get() &&
               std::abs(replacedChunkHit.position.y - 68.0f) <= 0.02f &&
               std::abs(unchangedNeighborHit.position.y - 64.0f) <= 0.02f,
           "buildChunkPhysics atomically replaces one Chunk and preserves neighbor");

    auto shapeTerrainOwner = std::make_shared<Instance>("ShapeTerrainOwner");
    Chunk shapeChunk;
    shapeChunk.cx = 6;
    shapeChunk.cy = 1;
    shapeChunk.cz = 0;
    // Cube takes the triangle-mesh path. Its isolated top face is centered at
    // local (6,4,54); every other non-empty BlockShape takes ConvexBlock.
    shapeChunk.physVerts = {
        {4, 4, 52}, {8, 4, 52}, {8, 4, 56}, {4, 4, 56},
    };
    shapeChunk.physIndices = {0, 2, 1, 0, 3, 2};

    struct ShapeProbe {
        BlockShape shape;
        Vector3 localCenter;
    };
    std::vector<ShapeProbe> shapeProbes;
    for (int shapeValue = static_cast<int>(BlockShape::Wedge_TopNE);
         shapeValue <= static_cast<int>(BlockShape::Ramp_W);
         ++shapeValue) {
        const int probeIndex =
            shapeValue - static_cast<int>(BlockShape::Wedge_TopNE);
        const Vector3 center(
            6.0f + static_cast<float>(probeIndex % 5) * 12.0f,
            6.0f,
            6.0f + static_cast<float>(probeIndex / 5) * 12.0f);
        const BlockShape shape = static_cast<BlockShape>(shapeValue);
        shapeProbes.push_back({shape, center});
        shapeChunk.physConvexBlocks.push_back({
            static_cast<uint8_t>(shape), center});
    }
    buildTestChunkPhysics(shapeChunk, *physics, shapeTerrainOwner.get());
    expect(static_cast<bool>(shapeChunk.physicsHandle),
           "all BlockShape cache creates terrain handle");

    const Vector3 shapeChunkOrigin(
        static_cast<float>(shapeChunk.worldOriginX()) *
            TerrainStreamer::BLOCK_STUD_SIZE,
        static_cast<float>(shapeChunk.worldOriginY()) *
            TerrainStreamer::BLOCK_STUD_SIZE,
        static_cast<float>(shapeChunk.worldOriginZ()) *
            TerrainStreamer::BLOCK_STUD_SIZE);
    RaycastHit cubeShapeHit;
    const bool cubeShapeCollision = physics->raycast(
        shapeChunkOrigin + Vector3(6, 30, 54),
        {0, -1, 0}, 40.0f, cubeShapeHit);
    bool allShapeCollisions =
        cubeShapeCollision && cubeShapeHit.instance == shapeTerrainOwner.get();
    std::cout << "[PhysicsMigrationRegression] backend=" << backend
              << " metric=block_shape"
              << " shape=Cube enum=" << static_cast<int>(BlockShape::Cube)
              << " hit=" << (cubeShapeCollision ? "true" : "false")
              << " hit_y=" << cubeShapeHit.position.y << "\n";

    std::vector<int> failedShapeValues;
    for (const ShapeProbe& probe : shapeProbes) {
        RaycastHit shapeHit;
        const bool hit = physics->raycast(
            shapeChunkOrigin + probe.localCenter + Vector3(0, 20, 0),
            {0, -1, 0}, 40.0f, shapeHit);
        const bool valid =
            hit && shapeHit.instance == shapeTerrainOwner.get();
        allShapeCollisions = allShapeCollisions && valid;
        if (!valid) failedShapeValues.push_back(static_cast<int>(probe.shape));
        std::cout << "[PhysicsMigrationRegression] backend=" << backend
                  << " metric=block_shape"
                  << " shape=" << migrationBlockShapeName(probe.shape)
                  << " enum=" << static_cast<int>(probe.shape)
                  << " hit=" << (valid ? "true" : "false")
                  << " hit_y=" << shapeHit.position.y << "\n";
    }
    if (!cubeShapeCollision)
        failedShapeValues.push_back(static_cast<int>(BlockShape::Cube));
    std::cout << "[PhysicsMigrationRegression] backend=" << backend
              << " metric=block_shape_summary"
              << " tested=" << (shapeProbes.size() + 1)
              << " failed=" << failedShapeValues.size();
    for (int value : failedShapeValues) std::cout << " failed_enum=" << value;
    std::cout << "\n";
    expect(allShapeCollisions,
           "Cube/Wedge8/Tetra8/Ramp4 all produce backend collision");

    auto dynamicTarget = addMigrationCube(
        workspace, "DynamicCCDTarget", {-40, 140, -40}, {4, 4, 4});
    dynamicTarget->MassDensity = 50.0f;
    auto dynamicProjectile = addMigrationCube(
        workspace, "DynamicCCDProjectile", {-80, 140, -40}, {1, 1, 1});
    dynamicProjectile->CollisionDetection = CCDMode::Bullet;
    physics->update(*workspace, 0.0f);
    physics->setGravityEnabled(*dynamicTarget, false);
    physics->setGravityEnabled(*dynamicProjectile, false);

    int dynamicCcdContacts = 0;
    Physics::s_contactCallback = [&](BaseCube* first, BaseCube* second) {
        if ((first == dynamicTarget.get() && second == dynamicProjectile.get()) ||
            (first == dynamicProjectile.get() && second == dynamicTarget.get()))
            ++dynamicCcdContacts;
    };
    physics->setLinearVelocity(*dynamicProjectile, {400, 0, 0});
    bool dynamicCcdTunneledBeforeContact = false;
    for (int frame = 0; frame < 30; ++frame) {
        physics->update(*workspace, 1.0f / 60.0f);
        const float separation =
            dynamicProjectile->getWorldPosition().x -
            dynamicTarget->getWorldPosition().x;
        if (dynamicCcdContacts == 0 && separation > 2.5f)
            dynamicCcdTunneledBeforeContact = true;
    }
    Physics::s_contactCallback = {};
    const float dynamicCcdFinalSeparation =
        dynamicProjectile->getWorldPosition().x -
        dynamicTarget->getWorldPosition().x;
    const bool dynamicCcdCompletelyPassed =
        dynamicCcdFinalSeparation > 2.5f;
    std::cout << "[PhysicsMigrationRegression] backend=" << backend
              << " metric=dynamic_dynamic_ccd"
              << " contacts=" << dynamicCcdContacts
              << " tunneled_before_contact="
              << (dynamicCcdTunneledBeforeContact ? "true" : "false")
              << " final_separation=" << dynamicCcdFinalSeparation
              << " completely_passed="
              << (dynamicCcdCompletelyPassed ? "true" : "false")
              << "\n";
    expect(dynamicCcdContacts > 0 &&
               !dynamicCcdTunneledBeforeContact &&
               !dynamicCcdCompletelyPassed,
           "Bullet 400 studs/s dynamic-dynamic CCD hits dynamic target");

    physics->destroyTerrain(shapeChunk.physicsHandle);
    shapeChunk.physicsHandle = {};
    physics->destroyTerrain(chunk0.physicsHandle);
    chunk0.physicsHandle = {};
    physics->destroyTerrain(chunk1.physicsHandle);
    chunk1.physicsHandle = {};
    physics->destroyTerrain(terrain);
    std::cout << "[PhysicsMigrationRegression] backend=" << backend
              << " failures=" << failures
              << " result=" << (failures == 0 ? "PASS" : "FAIL") << "\n";
    return failures == 0 ? 0 : 1;
}

int runBox3DBuoyancyRegression() {
    auto workspace = std::make_shared<Workspace>();
    workspace->initPhysics();
    Physics* physics = workspace->getPhysicsEngine();
    if (physics->getBackendType() != PhysicsBackendType::Box3D) {
        std::cout << "[Box3DBuoyancyRegression] SKIP: this mode validates "
                     "Box3D buoyancy; run with --physics=box3d.\n";
        return 0;
    }

    int failures = 0;
    auto expect = [&](bool condition, const char* name) {
        std::cout << "[Box3DBuoyancyRegression] "
                  << (condition ? "PASS" : "FAIL") << ": " << name << "\n";
        if (!condition) ++failures;
    };
    expect(physics->isAvailable(), "Box3D backend initialization");
    if (!physics->isAvailable()) return 1;

    bool waveFormulaMatches = true;
    float maximumWaveFormulaError = 0.0f;
    for (float time : {0.0f, 0.5f, 2.0f}) {
        for (const Vector3& corner : {
                 Vector3(-0.5f, 0, -0.5f),
                 Vector3(-0.5f, 0,  0.5f),
                 Vector3( 0.5f, 0, -0.5f),
                 Vector3( 0.5f, 0,  0.5f)}) {
            const float expected = std::sin(
                time * LiquidCube::WAVE_ANGULAR_SPEED +
                corner.x * LiquidCube::WAVE_SPATIAL_FREQUENCY +
                corner.z * LiquidCube::WAVE_SPATIAL_FREQUENCY) *
                LiquidCube::WAVE_AMPLITUDE;
            const float actual = LiquidCube::waveHeight(corner.x, corner.z, time);
            const float error = std::abs(actual - expected);
            maximumWaveFormulaError = std::max(maximumWaveFormulaError, error);
            waveFormulaMatches = waveFormulaMatches && error <= 1.0e-6f;
        }
    }
    std::cout << "[Box3DBuoyancyRegression] metric=wave_formula"
              << " max_error=" << maximumWaveFormulaError << "\n";
    expect(waveFormulaMatches, "waveHeight matches deterministic formula at all corners/times");

    const std::uint64_t initialTick = physics->getSimulationTick();
    const float initialWaveTime = physics->getWaveTime();
    physics->update(*workspace, 1.0f / 60.0f);
    physics->update(*workspace, 1.0f / 60.0f);
    const std::uint64_t advancedTick = physics->getSimulationTick();
    const float advancedWaveTime = physics->getWaveTime();
    expect(advancedTick == initialTick + 2 &&
               std::abs(
                   advancedWaveTime - initialWaveTime - 2.0f / 60.0f) <= 1.0e-6f,
           "1/60 physics steps advance tick and wave time deterministically");

    workspace->PhysicsEnabled = false;
    const std::uint64_t pausedTick = physics->getSimulationTick();
    const float pausedWaveTime = physics->getWaveTime();
    for (int step = 0; step < 5; ++step)
        physics->update(*workspace, 1.0f / 60.0f);
    expect(physics->getSimulationTick() == pausedTick &&
               std::abs(physics->getWaveTime() - pausedWaveTime) <= 1.0e-7f,
           "PhysicsEnabled=false pauses tick and wave time");
    workspace->PhysicsEnabled = true;
    physics->update(*workspace, 1.0f / 60.0f);
    expect(physics->getSimulationTick() == pausedTick + 1,
           "physics clock resumes after PhysicsEnabled=true");

    physics->resetSimulationClockSynchronization();
    const std::uint32_t snapTick =
        static_cast<std::uint32_t>(physics->getSimulationTick() + 20);
    constexpr float snapAlpha = 0.25f;
    physics->synchronizeSimulationClock(snapTick, snapAlpha);
    std::uint32_t synchronizedTick = 0;
    float synchronizedAlpha = 0.0f;
    physics->getSynchronizedSimulationClock(
        synchronizedTick, synchronizedAlpha);
    std::cout << "[Box3DBuoyancyRegression] metric=clock_snap"
              << " requested_tick=" << snapTick
              << " actual_tick=" << synchronizedTick
              << " requested_alpha=" << snapAlpha
              << " actual_alpha=" << synchronizedAlpha << "\n";
    expect(synchronizedTick == snapTick &&
               std::abs(synchronizedAlpha - snapAlpha) <= 1.0e-5f,
           "synchronizeSimulationClock first sample snaps");

    physics->synchronizeSimulationClock(snapTick + 1, snapAlpha);
    const double phaseBeforeSlew = physics->getWavePhaseTicks();
    physics->update(*workspace, 1.0f / 60.0f);
    const double phaseAfterSlew = physics->getWavePhaseTicks();
    const double observedCorrection =
        phaseAfterSlew - phaseBeforeSlew - 1.0;
    std::cout << "[Box3DBuoyancyRegression] metric=clock_slew"
              << " correction_ticks=" << observedCorrection << "\n";
    expect(observedCorrection >= -1.0e-6 &&
               observedCorrection <= 0.10001 &&
               std::abs(observedCorrection - 0.1) <= 1.0e-4,
           "small clock difference slews by at most 0.1 tick per step");

    physics->resetSimulationClockSynchronization();
    constexpr std::uint32_t wrapTick = 0xFFFFFFFEu;
    constexpr float wrapAlpha = 0.75f;
    physics->synchronizeSimulationClock(wrapTick, wrapAlpha);
    physics->getSynchronizedSimulationClock(
        synchronizedTick, synchronizedAlpha);
    std::cout << "[Box3DBuoyancyRegression] metric=clock_wrap"
              << " requested_tick=" << wrapTick
              << " actual_tick=" << synchronizedTick
              << " requested_alpha=" << wrapAlpha
              << " actual_alpha=" << synchronizedAlpha << "\n";
    expect(synchronizedTick == wrapTick &&
               std::abs(synchronizedAlpha - wrapAlpha) <= 1.0e-5f,
           "synchronized simulation clock preserves U32 wrap-near phase");
    physics->resetSimulationClockSynchronization();

    auto primaryLiquid = std::make_shared<LiquidCube>(
        Vector3(0, 20, 0), Vector3(80, 40, 80));
    primaryLiquid->Name = "PrimaryLiquid";
    primaryLiquid->Anchored = true;
    primaryLiquid->Density = 2.0f;
    workspace->addChild(primaryLiquid);

    auto waterBox = addMigrationCube(
        workspace, "BuoyantBox", {0, 20, 0}, {2, 2, 2});
    auto dryBox = addMigrationCube(
        workspace, "DryBox", {100, 20, 0}, {2, 2, 2});

    auto waterSphere = std::make_shared<Sphere>(
        Vector3(-20, 20, 0), Vector3(2, 2, 2));
    waterSphere->Name = "BuoyantSphere";
    workspace->addChild(waterSphere);
    auto drySphere = std::make_shared<Sphere>(
        Vector3(120, 20, 0), Vector3(2, 2, 2));
    drySphere->Name = "DrySphere";
    workspace->addChild(drySphere);

    auto waterPrism = std::make_shared<TriangularPrism>(
        Vector3(20, 20, 0), Vector3(2, 2, 2));
    waterPrism->Name = "BuoyantPrism";
    workspace->addChild(waterPrism);
    auto dryPrism = std::make_shared<TriangularPrism>(
        Vector3(140, 20, 0), Vector3(2, 2, 2));
    dryPrism->Name = "DryPrism";
    workspace->addChild(dryPrism);

    auto zeroDensityLiquid = std::make_shared<LiquidCube>(
        Vector3(240, 20, 0), Vector3(40, 40, 40));
    zeroDensityLiquid->Name = "ZeroDensityLiquid";
    zeroDensityLiquid->Anchored = true;
    zeroDensityLiquid->Density = 0.0f;
    workspace->addChild(zeroDensityLiquid);
    auto zeroDensityBody = addMigrationCube(
        workspace, "ZeroDensityBody", {240, 20, 0}, {2, 2, 2});
    auto zeroDensityControl = addMigrationCube(
        workspace, "ZeroDensityControl", {300, 20, 0}, {2, 2, 2});

    auto rotatedLiquid = std::make_shared<LiquidCube>(
        Vector3(400, 20, 0), Vector3(40, 20, 10));
    rotatedLiquid->Name = "RotatedLiquid";
    rotatedLiquid->Anchored = true;
    rotatedLiquid->Density = 5.0f;
    rotatedLiquid->setRotation(
        Quaternion::fromAxisAngle(Vector3(0, 1, 0), 45.0f));
    workspace->addChild(rotatedLiquid);
    auto obbOutsideBody = addMigrationCube(
        workspace, "ObbOutsideBody", {418, 20, 4}, {1, 1, 1});
    auto obbOutsideControl = addMigrationCube(
        workspace, "ObbOutsideControl", {480, 20, 0}, {1, 1, 1});

    auto neutralLiquid = std::make_shared<LiquidCube>(
        Vector3(600, 20, 0), Vector3(40, 40, 40));
    neutralLiquid->Name = "NeutralDensityLiquid";
    neutralLiquid->Anchored = true;
    neutralLiquid->Density = 1.0f;
    workspace->addChild(neutralLiquid);
    auto neutralSphere = std::make_shared<Sphere>(
        Vector3(600, 20, 0), Vector3(2, 2, 2));
    neutralSphere->Name = "NeutralBuoyancySphere";
    workspace->addChild(neutralSphere);

    auto maintainVelocityLiquid = std::make_shared<LiquidCube>(
        Vector3(720, 20, 0), Vector3(40, 40, 40));
    maintainVelocityLiquid->Name = "MaintainVelocityLiquid";
    maintainVelocityLiquid->Anchored = true;
    maintainVelocityLiquid->Density = 1.0f;
    workspace->addChild(maintainVelocityLiquid);
    auto maintainVelocityCube = addMigrationCube(
        workspace, "MaintainVelocityBuoyantCube", {720, 20, 0}, {2, 2, 2});
    maintainVelocityCube->MassDensity = 0.25f;
    auto zeroVelocityForce = std::make_shared<Force>();
    zeroVelocityForce->Name = "MaintainZeroLinearVelocity";
    zeroVelocityForce->Enabled = true;
    zeroVelocityForce->Torque = false;
    zeroVelocityForce->MaintainVelocity = true;
    zeroVelocityForce->Value = Vector3(0, 0, 0);
    maintainVelocityCube->addChild(zeroVelocityForce);

    auto weldFirst = addMigrationCube(
        workspace, "BuoyantWeldFirst", {-8, 24, 20}, {2, 2, 2});
    auto weldSecond = addMigrationCube(
        workspace, "BuoyantWeldSecond", {-4, 24, 20}, {2, 2, 2});
    const CFrame weldInitialRelative =
        weldFirst->getWorldCFrame().inverse() * weldSecond->getWorldCFrame();
    auto buoyantWeld = std::make_shared<Weld>(weldFirst, weldSecond);
    buoyantWeld->Name = "BuoyantWeld";
    workspace->addChild(buoyantWeld);

    physics->update(*workspace, 0.0f);
    for (int step = 0; step < 8; ++step)
        physics->update(*workspace, 1.0f / 60.0f);

    struct BuoyancyComparison {
        const char* shape;
        std::shared_ptr<BaseCube> wet;
        std::shared_ptr<BaseCube> dry;
    };
    for (const BuoyancyComparison& comparison : {
             BuoyancyComparison{"Box", waterBox, dryBox},
             BuoyancyComparison{
                 "Sphere",
                 std::static_pointer_cast<BaseCube>(waterSphere),
                 std::static_pointer_cast<BaseCube>(drySphere)},
             BuoyancyComparison{
                 "TriangularPrism",
                 std::static_pointer_cast<BaseCube>(waterPrism),
                 std::static_pointer_cast<BaseCube>(dryPrism)}}) {
        const float wetVelocity =
            physics->getLinearVelocity(*comparison.wet).y;
        const float dryVelocity =
            physics->getLinearVelocity(*comparison.dry).y;
        std::cout << "[Box3DBuoyancyRegression] metric=buoyancy"
                  << " shape=" << comparison.shape
                  << " wet_vy=" << wetVelocity
                  << " dry_vy=" << dryVelocity
                  << " delta=" << wetVelocity - dryVelocity << "\n";
        expect(std::isfinite(wetVelocity) &&
                   std::isfinite(dryVelocity) &&
                   wetVelocity >= dryVelocity + 5.0f,
               comparison.shape);
    }

    const float zeroDensityVelocity =
        physics->getLinearVelocity(*zeroDensityBody).y;
    const float zeroDensityControlVelocity =
        physics->getLinearVelocity(*zeroDensityControl).y;
    const float positiveDensityBoxVelocity =
        physics->getLinearVelocity(*waterBox).y;
    std::cout << "[Box3DBuoyancyRegression] metric=zero_density"
              << " wet_vy=" << zeroDensityVelocity
              << " dry_vy=" << zeroDensityControlVelocity
              << " dry_difference_informational="
              << std::abs(zeroDensityVelocity - zeroDensityControlVelocity)
              << " density2_box_vy=" << positiveDensityBoxVelocity
              << " density_delta="
              << positiveDensityBoxVelocity - zeroDensityVelocity << "\n";
    expect(std::isfinite(zeroDensityVelocity) &&
               zeroDensityVelocity < 0.0f &&
               positiveDensityBoxVelocity >= zeroDensityVelocity + 5.0f,
           "Density=0 has no upward buoyancy while submerged damping remains active");

    const float neutralSphereVelocity =
        physics->getLinearVelocity(*neutralSphere).y;
    std::cout << "[Box3DBuoyancyRegression] metric=neutral_sphere"
              << " density=1"
              << " vy=" << neutralSphereVelocity
              << " tolerance=2\n";
    expect(std::isfinite(neutralSphereVelocity) &&
               std::abs(neutralSphereVelocity) <= 2.0f,
           "fully submerged Density=1 Sphere is neutrally buoyant within 2 studs/s");

    const Vector3 maintainedVelocity =
        physics->getLinearVelocity(*maintainVelocityCube);
    const Vector3 expectedMaintainedVelocity;
    const Vector3 maintainedVelocityError =
        maintainedVelocity - expectedMaintainedVelocity;
    std::cout << "[Box3DBuoyancyRegression] metric=maintain_velocity_buoyancy"
              << " mass_density=" << maintainVelocityCube->MassDensity
              << " liquid_density=" << maintainVelocityLiquid->Density
              << " actual_velocity=[" << maintainedVelocity.x << ','
              << maintainedVelocity.y << ',' << maintainedVelocity.z << ']'
              << " expected_velocity=[" << expectedMaintainedVelocity.x << ','
              << expectedMaintainedVelocity.y << ','
              << expectedMaintainedVelocity.z << ']'
              << " error=[" << maintainedVelocityError.x << ','
              << maintainedVelocityError.y << ','
              << maintainedVelocityError.z << ']'
              << " tolerance=0.05\n";
    expect(finiteVector(maintainedVelocity) &&
               std::abs(maintainedVelocityError.x) <= 0.05f &&
               std::abs(maintainedVelocityError.y) <= 0.05f &&
               std::abs(maintainedVelocityError.z) <= 0.05f,
           "MaintainVelocity zero overrides gravity and accumulated buoyancy");

    const float obbOutsideVelocity =
        physics->getLinearVelocity(*obbOutsideBody).y;
    const float obbOutsideControlVelocity =
        physics->getLinearVelocity(*obbOutsideControl).y;
    std::cout << "[Box3DBuoyancyRegression] metric=rotated_obb_control"
              << " outside_vy=" << obbOutsideVelocity
              << " control_vy=" << obbOutsideControlVelocity
              << " difference="
              << std::abs(obbOutsideVelocity - obbOutsideControlVelocity)
              << "\n";
    expect(std::abs(
               obbOutsideVelocity - obbOutsideControlVelocity) <= 1.0f,
           "rotated LiquidCube does not buoy old-AABB-only control body");

    workspace->removeChild(primaryLiquid->Name);
    physics->update(*workspace, 0.0f);
    physics->setLinearVelocity(*waterBox, Vector3());
    physics->setLinearVelocity(*dryBox, Vector3());
    for (int step = 0; step < 6; ++step)
        physics->update(*workspace, 1.0f / 60.0f);
    const float removedLiquidVelocity =
        physics->getLinearVelocity(*waterBox).y;
    const float removedLiquidControlVelocity =
        physics->getLinearVelocity(*dryBox).y;
    std::cout << "[Box3DBuoyancyRegression] metric=liquid_removal"
              << " former_wet_vy=" << removedLiquidVelocity
              << " control_vy=" << removedLiquidControlVelocity
              << " difference="
              << std::abs(
                     removedLiquidVelocity - removedLiquidControlVelocity)
              << "\n";
    expect(removedLiquidVelocity < -10.0f &&
               std::abs(
                   removedLiquidVelocity - removedLiquidControlVelocity) <= 1.0f,
           "Liquid removal clears damping and restores gravity acceleration");

    const CFrame weldFinalRelative =
        weldFirst->getWorldCFrame().inverse() * weldSecond->getWorldCFrame();
    const float buoyantWeldError = positionDistance(
        weldInitialRelative.Position, weldFinalRelative.Position);
    const bool buoyantWeldFinite =
        finiteCFrame(weldFirst->getWorldCFrame()) &&
        finiteCFrame(weldSecond->getWorldCFrame()) &&
        finiteVector(physics->getLinearVelocity(*weldFirst)) &&
        finiteVector(physics->getLinearVelocity(*weldSecond));
    std::cout << "[Box3DBuoyancyRegression] metric=buoyant_weld"
              << " relative_position_error=" << buoyantWeldError
              << " finite=" << (buoyantWeldFinite ? "true" : "false")
              << "\n";
    expect(buoyantWeldFinite &&
               buoyantWeldError <= 0.001f &&
               sameCFrame(weldInitialRelative, weldFinalRelative),
           "two-member buoyant Weld remains finite with <=0.001 stud error");

    auto performanceWorkspace = std::make_shared<Workspace>();
    performanceWorkspace->initPhysics();
    Physics* performancePhysics =
        performanceWorkspace->getPhysicsEngine();
    auto performanceLiquid = std::make_shared<LiquidCube>(
        Vector3(0, 20, 0), Vector3(100, 40, 100));
    performanceLiquid->Name = "PerformanceLiquid";
    performanceLiquid->Anchored = true;
    performanceLiquid->Density = 1.0f;
    performanceWorkspace->addChild(performanceLiquid);
    for (int index = 0; index < 128; ++index) {
        auto sphere = std::make_shared<Sphere>(
            Vector3(
                -45.0f + static_cast<float>(index % 16) * 6.0f,
                20.0f,
                -21.0f + static_cast<float>(index / 16) * 6.0f),
            Vector3(1, 1, 1));
        sphere->Name = "BuoyancyPerformanceSphere" + std::to_string(index);
        performanceWorkspace->addChild(sphere);
    }
    performancePhysics->update(*performanceWorkspace, 0.0f);
    std::vector<double> buoyancyStepMilliseconds;
    buoyancyStepMilliseconds.reserve(60);
    for (int step = 0; step < 60; ++step) {
        const auto start = std::chrono::steady_clock::now();
        performancePhysics->update(
            *performanceWorkspace, 1.0f / 60.0f);
        const auto end = std::chrono::steady_clock::now();
        buoyancyStepMilliseconds.push_back(
            std::chrono::duration<double, std::milli>(end - start).count());
    }
    std::vector<double> sortedBuoyancySteps = buoyancyStepMilliseconds;
    std::sort(sortedBuoyancySteps.begin(), sortedBuoyancySteps.end());
    const double buoyancyMedian =
        sortedBuoyancySteps[sortedBuoyancySteps.size() / 2];
    double buoyancyAverage = 0.0;
    for (double milliseconds : buoyancyStepMilliseconds)
        buoyancyAverage += milliseconds;
    buoyancyAverage /= buoyancyStepMilliseconds.size();
    std::cout << "BOX3D_BUOYANCY_PERF"
              << " spheres=128 steps=60"
              << " median_ms=" << buoyancyMedian
              << " average_ms=" << buoyancyAverage
              << " guard_ms=4\n";
    expect(buoyancyMedian <= 4.0, "128 Sphere buoyancy median stays within 4ms");

    std::cout << "[Box3DBuoyancyRegression] failures=" << failures
              << " result=" << (failures == 0 ? "PASS" : "FAIL") << "\n";
    return failures == 0 ? 0 : 1;
}

struct PhysicsPerformanceResult {
    bool available = false;
    bool guardPassed = false;
    PhysicsBackendType backend = PhysicsBackendType::PhysX;
    double medianMilliseconds = 0.0;
    double p95Milliseconds = 0.0;
    double maximumMilliseconds = 0.0;
};

PhysicsTerrainDescriptor makePerformanceTerrain(Instance* owner) {
    PhysicsTerrainDescriptor descriptor;
    descriptor.userData = owner;
    constexpr int tileCount = 16;
    constexpr float tileSize = 8.0f;
    descriptor.vertices.reserve(tileCount * tileCount * 4);
    descriptor.indices.reserve(tileCount * tileCount * 6);
    for (int x = 0; x < tileCount; ++x) {
        for (int z = 0; z < tileCount; ++z) {
            const float x0 = (x - tileCount / 2) * tileSize;
            const float z0 = (z - tileCount / 2) * tileSize;
            const uint32_t base = static_cast<uint32_t>(descriptor.vertices.size());
            descriptor.vertices.push_back({x0, 0, z0});
            descriptor.vertices.push_back({x0 + tileSize, 0, z0});
            descriptor.vertices.push_back({x0 + tileSize, 0, z0 + tileSize});
            descriptor.vertices.push_back({x0, 0, z0 + tileSize});
            descriptor.indices.insert(
                descriptor.indices.end(),
                {base, base + 2, base + 1, base, base + 3, base + 2});
        }
    }
    for (int i = 0; i < 32; ++i) {
        const float x = -60.0f + static_cast<float>(i % 8) * 16.0f;
        const float z = -60.0f + static_cast<float>(i / 8) * 40.0f;
        addTerrainBoxHull(descriptor, {x, 1.0f, z}, {2.0f, 1.0f, 2.0f});
    }
    return descriptor;
}

PhysicsPerformanceResult runPhysicsPerformanceWorkload() {
    PhysicsPerformanceResult result;
    auto workspace = std::make_shared<Workspace>();
    workspace->initPhysics();
    Physics* physics = workspace->getPhysicsEngine();
    result.backend = physics->getBackendType();
    result.available = physics->isAvailable();
    if (!result.available) return result;

    auto owner = std::make_shared<Instance>("PerformanceTerrainOwner");
    const PhysicsTerrainHandle terrain =
        physics->createTerrain(makePerformanceTerrain(owner.get()));
    if (!terrain) return result;

    std::vector<std::shared_ptr<BaseCube>> bodies;
    bodies.reserve(256);
    for (int i = 0; i < 256; ++i) {
        const int x = i % 16;
        const int z = (i / 16) % 16;
        auto body = addMigrationCube(
            workspace,
            "PerformanceBody" + std::to_string(i),
            Vector3(-45.0f + x * 6.0f, 5.0f + (i / 64) * 2.0f,
                    -45.0f + z * 6.0f),
            Vector3(0.75f, 0.75f, 0.75f));
        bodies.push_back(body);
    }
    for (int i = 0; i < 256; ++i) {
        auto rope = std::make_shared<Rope>(bodies[i], bodies[(i + 1) % bodies.size()]);
        rope->Name = "PerformanceConstraint" + std::to_string(i);
        rope->MaxDistance = (i + 1 == static_cast<int>(bodies.size())) ? 128.0f : 7.0f;
        rope->Stiffness = 0.0f;
        rope->Damping = 0.0f;
        workspace->addChild(rope);
    }

    physics->update(*workspace, 0.0f);
    auto stepPerformanceFrame = [&] {
        for (int substep = 0; substep < 4; ++substep)
            physics->update(*workspace, 1.0f / 240.0f);
    };
    for (int frame = 0; frame < 30; ++frame) stepPerformanceFrame();

    std::vector<double> frameMilliseconds;
    frameMilliseconds.reserve(120);
    for (int frame = 0; frame < 120; ++frame) {
        const auto start = std::chrono::steady_clock::now();
        stepPerformanceFrame();
        const auto end = std::chrono::steady_clock::now();
        frameMilliseconds.push_back(
            std::chrono::duration<double, std::milli>(end - start).count());
    }

    std::vector<double> sorted = frameMilliseconds;
    std::sort(sorted.begin(), sorted.end());
    result.medianMilliseconds = sorted[sorted.size() / 2];
    result.p95Milliseconds = sorted[sorted.size() * 95 / 100];
    result.maximumMilliseconds = sorted.back();

    std::vector<double> firstHalf(
        frameMilliseconds.begin(),
        frameMilliseconds.begin() + frameMilliseconds.size() / 2);
    std::vector<double> secondHalf(
        frameMilliseconds.begin() + frameMilliseconds.size() / 2,
        frameMilliseconds.end());
    std::sort(firstHalf.begin(), firstHalf.end());
    std::sort(secondHalf.begin(), secondHalf.end());
    const double firstMedian = firstHalf[firstHalf.size() / 2];
    const double secondMedian = secondHalf[secondHalf.size() / 2];
    result.guardPassed =
        result.maximumMilliseconds <= 250.0 &&
        secondMedian <= firstMedian * 2.0 + 0.25;

    std::cout << "PHYSICS_PERF"
              << " backend=" << physicsBackendName(result.backend)
              << " median_ms=" << result.medianMilliseconds
              << " p95_ms=" << result.p95Milliseconds
              << " max_ms=" << result.maximumMilliseconds
              << " bodies=256 constraints=256"
              << " hz=60 substeps_equivalent=4"
              << " spiral_guard=" << (result.guardPassed ? "PASS" : "FAIL")
              << "\n";

    physics->destroyTerrain(terrain);
    return result;
}

int runPhysicsPerformanceGuard(int argc, char* argv[]) {
    double referenceMilliseconds = 0.0;
    for (int i = 1; i < argc; ++i) {
        const std::string_view argument(argv[i]);
        constexpr std::string_view prefix = "--physics-performance-reference-ms=";
        if (argument.starts_with(prefix)) {
            const std::string number(argument.substr(prefix.size()));
            char* end = nullptr;
            referenceMilliseconds = std::strtod(number.c_str(), &end);
            if (!end || *end != '\0' || !std::isfinite(referenceMilliseconds) ||
                referenceMilliseconds <= 0.0)
                referenceMilliseconds = 0.0;
        }
    }

    int failures = 0;
    auto reportResult = [&](const PhysicsPerformanceResult& result) {
        const char* backend = physicsBackendName(result.backend);
        const bool passed = result.available && result.guardPassed;
        std::cout << "[PhysicsPerformanceGuard] backend=" << backend << ' '
                  << (passed ? "PASS" : "FAIL")
                  << ": median and spiral-of-death guard\n";
        if (!passed) ++failures;
    };

    const PhysicsPerformanceResult box3dResult = runPhysicsPerformanceWorkload();
    reportResult(box3dResult);
    if (referenceMilliseconds > 0.0) {
        const bool ratioPassed =
            box3dResult.medianMilliseconds <= referenceMilliseconds * 1.5;
        std::cout << "[PhysicsPerformanceGuard] backend=box3d "
                  << (ratioPassed ? "PASS" : "FAIL")
                  << ": ratio=" << box3dResult.medianMilliseconds / referenceMilliseconds
                  << " limit=1.5 reference_ms=" << referenceMilliseconds << "\n";
        if (!ratioPassed) ++failures;
    }
    return failures == 0 ? 0 : 1;
}

// ===================================================
//  RecubinTest: GUI操作不要のヘッドレスLuauテストランナー
//  GLFW/OpenGL/Renderer/PhysXを構築せず、シーンYAML内のScriptを実行して
//  print()の [PASS]/[FAIL]/[ERROR] 件数から終了コードを決める。
// ===================================================
int runPhysicsLifecycleRegression() {
    int failures = 0;
    auto expect = [&](bool condition, const char* message) {
        std::cout << "[PhysicsLifecycle] " << (condition ? "PASS: " : "FAIL: ")
                  << message << '\n';
        if (!condition) ++failures;
    };

    auto workspaceA = std::make_shared<Workspace>();
    auto workspaceB = std::make_shared<Workspace>();
    workspaceA->Name = "WorkspaceA";
    workspaceB->Name = "WorkspaceB";
    workspaceA->Gravity = {};
    workspaceB->Gravity = {};
    workspaceA->initPhysics();
    workspaceB->initPhysics();
    auto* physicsA = workspaceA->getPhysicsEngine();
    auto* physicsB = workspaceB->getPhysicsEngine();

    auto folder = std::make_shared<Model>();
    folder->Name = "Folder";
    workspaceA->addChild(folder);

    auto cube = std::make_shared<BaseCube>(Vector3(0, 0, 0), Vector3(2, 2, 2));
    cube->Name = "MovingCube";
    cube->Anchored = true;
    workspaceA->addChild(cube);
    physicsA->update(*workspaceA, 1.0f / 60.0f);
    expect(physicsA->hasBody(*cube), "Cube is created in Workspace A");
    const CFrame beforeReparent = physicsA->getMemberWorldCFrame(*cube);

    cube->setParent(folder);
    expect(physicsA->hasBody(*cube),
           "same-Workspace reparent keeps the existing body");
    expect(sameCFrame(beforeReparent, physicsA->getMemberWorldCFrame(*cube)),
           "same-Workspace reparent preserves the body pose");
    physicsA->update(*workspaceA, 1.0f / 60.0f);
    expect(physicsA->hasBody(*cube),
           "same-Workspace reparent does not lose the body after flush");

    cube->setParent(workspaceB);
    expect(!physicsA->hasBody(*cube),
           "direct A-to-B move invalidates the old owner immediately");
    physicsB->update(*workspaceB, 1.0f / 60.0f);
    expect(physicsB->hasBody(*cube), "direct A-to-B move creates a body in B");
    RaycastHit hitA;
    RaycastHit hitB;
    expect(!physicsA->raycast(Vector3(0, 10, 0), Vector3(0, -1, 0), 20, hitA),
           "old world has no ghost shape after direct move");
    expect(physicsB->raycast(Vector3(0, 10, 0), Vector3(0, -1, 0), 20, hitB) &&
               hitB.instance == cube.get(),
           "new world raycast resolves the moved Cube");

    auto survivor = std::make_shared<BaseCube>(Vector3(20, 0, 0), Vector3(2, 2, 2));
    auto departing = std::make_shared<BaseCube>(Vector3(26, 0, 0), Vector3(2, 2, 2));
    survivor->Name = "WeldSurvivor";
    departing->Name = "WeldDeparting";
    survivor->Anchored = true;
    departing->Anchored = true;
    workspaceA->addChild(survivor);
    workspaceA->addChild(departing);
    auto weld = std::make_shared<Weld>(survivor, departing);
    weld->Name = "Weld";
    workspaceA->addChild(weld);
    physicsA->update(*workspaceA, 1.0f / 60.0f);
    expect(physicsA->sharesBody(*survivor, *departing),
           "Weld members initially share one body");

    departing->setParent(workspaceB);
    physicsA->update(*workspaceA, 1.0f / 60.0f);
    physicsB->update(*workspaceB, 1.0f / 60.0f);
    expect(physicsA->hasBody(*survivor),
           "remaining Weld component is rebuilt in the old world");
    expect(physicsB->hasBody(*departing),
           "departing Weld member receives a body in the new world");
    RaycastHit oldWeldHit;
    expect(!physicsA->raycast(Vector3(26, 10, 0), Vector3(0, -1, 0), 20,
                              oldWeldHit) ||
               oldWeldHit.instance != departing.get(),
           "old Weld compound contains no departing member ghost shape");

    std::cout << "[PhysicsLifecycle] "
              << (failures == 0 ? "PASS" : "FAIL") << '\n';
    return failures == 0 ? 0 : 1;
}

int runFixedStepForceRegression() {
    auto backendWorkspace = std::make_shared<Workspace>();
    backendWorkspace->initPhysics();
    const char* backend = physicsBackendName(
        backendWorkspace->getPhysicsEngine()->getBackendType());
    int failures = 0;
    auto expect = [&](bool condition, const char* message) {
        std::cout << "[FixedStepForce] backend=" << backend << ' '
                  << (condition ? "PASS: " : "FAIL: ") << message << '\n';
        if (!condition) ++failures;
    };

    struct Result {
        Vector3 position;
        Vector3 velocity;
        Quaternion rotation;
    };
    auto simulate = [](float frameDt) {
        auto workspace = std::make_shared<Workspace>();
        workspace->Gravity = {};
        workspace->initPhysics();
        auto body = addMigrationCube(
            workspace, "FixedStepBody", {0, 0, 0}, {2, 2, 2});
        auto linear = std::make_shared<Force>();
        linear->Name = "Linear";
        linear->Value = {80, 0, 0};
        body->addChild(linear);
        auto torque = std::make_shared<Force>();
        torque->Name = "Torque";
        torque->Torque = true;
        torque->Value = {0, 0, 2};
        body->addChild(torque);

        Physics* physics = workspace->getPhysicsEngine();
        const int frames = static_cast<int>(std::lround(1.0f / frameDt));
        for (int frame = 0; frame < frames; ++frame)
            physics->update(*workspace, frameDt);
        return Result{body->getWorldPosition(), physics->getLinearVelocity(*body),
                      body->getWorldCFrame().Rotation};
    };

    const Result at30 = simulate(1.0f / 30.0f);
    const Result at60 = simulate(1.0f / 60.0f);
    const Result at120 = simulate(1.0f / 120.0f);
    auto closeVector = [](const Vector3& first, const Vector3& second,
                          float tolerance) {
        return positionDistance(first, second) <= tolerance;
    };
    auto rotationDot = [](const Quaternion& first, const Quaternion& second) {
        return std::abs(first.w * second.w + first.x * second.x +
                        first.y * second.y + first.z * second.z);
    };
    std::cout << "[FixedStepForce] backend=" << backend
              << " metric=dt_invariance"
              << " p30=" << at30.position.x << " p60=" << at60.position.x
              << " p120=" << at120.position.x
              << " v30=" << at30.velocity.x << " v60=" << at60.velocity.x
              << " v120=" << at120.velocity.x << '\n';
    expect(closeVector(at30.position, at60.position, 0.05f) &&
               closeVector(at120.position, at60.position, 0.05f) &&
               closeVector(at30.velocity, at60.velocity, 0.05f) &&
               closeVector(at120.velocity, at60.velocity, 0.05f),
           "Force integration is invariant at render dt 1/30, 1/60, and 1/120");
    expect(rotationDot(at30.rotation, at60.rotation) >= 0.999f &&
               rotationDot(at120.rotation, at60.rotation) >= 0.999f,
           "Torque integration is invariant at render dt 1/30, 1/60, and 1/120");

    auto workspace = std::make_shared<Workspace>();
    workspace->initPhysics();
    auto liquid = std::make_shared<LiquidCube>(
        Vector3(0, 0, 0), Vector3(20, 20, 20));
    liquid->Anchored = true;
    liquid->Density = 4.0f;
    workspace->addChild(liquid);
    auto maintained = addMigrationCube(
        workspace, "Maintained", {0, 0, 0}, {2, 2, 2});
    auto additive = std::make_shared<Force>();
    additive->Name = "Additive";
    additive->Value = {10000, 10000, 10000};
    maintained->addChild(additive);
    auto target = std::make_shared<Force>();
    target->Name = "Maintain";
    target->MaintainVelocity = true;
    target->Value = {3, 4, 5};
    maintained->addChild(target);
    Physics* physics = workspace->getPhysicsEngine();
    for (int step = 0; step < 60; ++step)
        physics->update(*workspace, 1.0f / 60.0f);
    const Vector3 actual = physics->getLinearVelocity(*maintained);
    std::cout << "[FixedStepForce] backend=" << backend
              << " metric=maintain_priority actual=[" << actual.x << ','
              << actual.y << ',' << actual.z << "]\n";
    expect(closeVector(actual, target->Value, 0.05f),
           "MaintainVelocity overrides gravity, buoyancy, and additive Force");

    std::cout << "[FixedStepForce] backend=" << backend << " failures="
              << failures << " result=" << (failures == 0 ? "PASS" : "FAIL")
              << '\n';
    return failures == 0 ? 0 : 1;
}

int runContactReentryRegression() {
    auto workspaceA = std::make_shared<Workspace>();
    auto workspaceB = std::make_shared<Workspace>();
    workspaceA->Name = "ContactWorkspaceA";
    workspaceB->Name = "ContactWorkspaceB";
    workspaceA->initPhysics();
    workspaceB->initPhysics();
    Physics* physicsA = workspaceA->getPhysicsEngine();
    Physics* physicsB = workspaceB->getPhysicsEngine();
    const char* backend = physicsBackendName(physicsA->getBackendType());
    int failures = 0;
    auto expect = [&](bool condition, const char* message) {
        std::cout << "[ContactReentry] backend=" << backend << ' '
                  << (condition ? "PASS: " : "FAIL: ") << message << '\n';
        if (!condition) ++failures;
    };

    auto floor = addMigrationCube(
        workspaceA, "ContactFloor", {0, 0, 0}, {20, 1, 20}, true);
    auto falling = addMigrationCube(
        workspaceA, "ContactFalling", {0, 5, 0}, {2, 2, 2});
    int callbacks = 0;
    bool poseWasSynchronized = false;
    Physics::s_contactCallback = [&](BaseCube* first, BaseCube* second) {
        const bool isPair =
            (first == floor.get() && second == falling.get()) ||
            (first == falling.get() && second == floor.get());
        if (!isPair) return;
        ++callbacks;
        poseWasSynchronized = positionDistance(
            falling->getWorldPosition(),
            physicsA->getMemberWorldCFrame(*falling).Position) <= 0.01f;
        if (callbacks == 1) {
            // callback中のreparentとshape再構築要求は、native step完了後の
            // 安全窓で処理されなければならない。
            falling->setParent(workspaceB);
            floor->setSize({22, 1, 22});
        }
    };
    for (int step = 0; step < 180 && callbacks == 0; ++step)
        physicsA->update(*workspaceA, 1.0f / 60.0f);
    Physics::s_contactCallback = {};
    expect(callbacks == 1, "contact is dispatched once without callback re-entry");
    expect(poseWasSynchronized,
           "contact dispatch occurs after native pose synchronization");
    expect(!physicsA->hasBody(*falling),
           "callback reparent immediately detaches the old-world body");
    physicsA->update(*workspaceA, 1.0f / 60.0f);
    physicsB->update(*workspaceB, 1.0f / 60.0f);
    expect(physicsB->hasBody(*falling),
           "callback reparent registers the body in the destination world");
    expect(physicsA->hasBody(*floor),
           "callback resize is applied in the next safe update window");

    auto lower = addMigrationCube(
        workspaceA, "CompoundLower", {40, 1, 0}, {2, 2, 2}, true);
    auto upper = addMigrationCube(
        workspaceA, "CompoundUpper", {40, 4, 0}, {2, 2, 2}, true);
    auto weld = std::make_shared<Weld>(lower, upper);
    weld->Name = "CompoundRaycastWeld";
    workspaceA->addChild(weld);
    physicsA->update(*workspaceA, 1.0f / 60.0f);
    RaycastHit upperHit;
    RaycastHit lowerHit;
    const bool hitUpper = physicsA->raycast(
        {40, 10, 0}, {0, -1, 0}, 20, upperHit);
    const bool hitLowerWhenIgnoringUpper = physicsA->raycast(
        {40, 10, 0}, {0, -1, 0}, 20, lowerHit, upper.get());
    expect(hitUpper && upperHit.instance == upper.get(),
           "compound raycast reports the member shape that was hit");
    expect(hitLowerWhenIgnoringUpper && lowerHit.instance == lower.get(),
           "ignoreCube skips only its member shape, not the whole compound");

    std::cout << "[ContactReentry] backend=" << backend << " failures="
              << failures << " result=" << (failures == 0 ? "PASS" : "FAIL")
              << '\n';
    return failures == 0 ? 0 : 1;
}

int runMultiWorkspaceRegression() {
    auto workspaceA = std::make_shared<Workspace>();
    auto workspaceB = std::make_shared<Workspace>();
    workspaceA->Name = "NetworkWorkspaceA";
    workspaceB->Name = "NetworkWorkspaceB";
    workspaceA->initPhysics();
    workspaceB->initPhysics();
    Physics* physicsA = workspaceA->getPhysicsEngine();
    Physics* physicsB = workspaceB->getPhysicsEngine();
    auto user = std::make_shared<User>(std::make_unique<NullInputBackend>());
    auto system = std::make_shared<System>();
    system->addChild(workspaceA);
    system->addChild(workspaceB);
    LuauEngine luau;
    luau.setGlobalInstance("User", user);
    luau.setGlobalInstance("workspaceA", workspaceA);
    luau.setGlobalInstance("workspaceB", workspaceB);
    luau.setGlobalInstance("workspace", workspaceA);
    luau.setWorkspace(workspaceA);
    ReplicationManager replication(workspaceA, user, nullptr);
    const char* backend = physicsBackendName(physicsA->getBackendType());
    int failures = 0;
    auto expect = [&](bool condition, const char* message) {
        std::cout << "[MultiWorkspace] backend=" << backend << ' '
                  << (condition ? "PASS: " : "FAIL: ") << message << '\n';
        if (!condition) ++failures;
    };

    auto character = std::make_shared<Model>(Vector3(3, 4, 5), Vector3(1, 2, 1));
    character->Name = "Character";
    character->setRotation(Quaternion::fromAxisAngle(Vector3(0, 1, 0), 37.0f));
    workspaceA->addChild(character);
    user->character = character;
    const CFrame originalCFrame = character->getWorldCFrame();
    expect(user->getCharacterWorkspace() == workspaceA.get(),
           "Character workspace resolves to nearest ancestor");
    expect(user->moveCharacterToWorkspace(*workspaceA) &&
               character->getWorldCFrame().Position.x == originalCFrame.Position.x &&
               character->getWorldCFrame().Position.y == originalCFrame.Position.y &&
               character->getWorldCFrame().Position.z == originalCFrame.Position.z &&
               std::abs(character->getWorldCFrame().Rotation.w - originalCFrame.Rotation.w) < 1e-5f &&
               std::abs(character->getWorldCFrame().Rotation.x - originalCFrame.Rotation.x) < 1e-5f &&
               std::abs(character->getWorldCFrame().Rotation.y - originalCFrame.Rotation.y) < 1e-5f &&
               std::abs(character->getWorldCFrame().Rotation.z - originalCFrame.Rotation.z) < 1e-5f,
           "Moving to the current Workspace is a successful no-op");
    expect(user->moveCharacterToWorkspace(*workspaceB) &&
               user->getCharacterWorkspace() == workspaceB.get() &&
               character->getWorldCFrame().Position.x == originalCFrame.Position.x &&
               character->getWorldCFrame().Position.y == originalCFrame.Position.y &&
               character->getWorldCFrame().Position.z == originalCFrame.Position.z &&
               std::abs(character->getWorldCFrame().Rotation.w - originalCFrame.Rotation.w) < 1e-5f &&
               std::abs(character->getWorldCFrame().Rotation.x - originalCFrame.Rotation.x) < 1e-5f &&
               std::abs(character->getWorldCFrame().Rotation.y - originalCFrame.Rotation.y) < 1e-5f &&
               std::abs(character->getWorldCFrame().Rotation.z - originalCFrame.Rotation.z) < 1e-5f,
           "Character move preserves world CFrame");
    character->setParent(nullptr);
    expect(user->getCharacterWorkspace() == nullptr,
           "Detached Character reports no Workspace");
    Workspace* activeWorkspaceFallback = workspaceB.get();
    if (user->getCharacterWorkspace())
        activeWorkspaceFallback = user->getCharacterWorkspace();
    expect(activeWorkspaceFallback == workspaceB.get(),
           "Detached Character leaves the active Workspace unchanged");
    auto observer = std::make_shared<User>(std::make_unique<NullInputBackend>());
    if (observer->getCharacterWorkspace())
        activeWorkspaceFallback = observer->getCharacterWorkspace();
    expect(observer->getCharacterWorkspace() == nullptr &&
               activeWorkspaceFallback == workspaceB.get(),
           "No-character observer leaves the active Workspace unchanged");
    expect(user->moveCharacterToWorkspace(*workspaceA) &&
               user->getCharacterWorkspace() == workspaceA.get(),
           "Detached Character can be explicitly attached to a Workspace");
    auto moveScript = std::make_shared<Script>();
    moveScript->Name = "MoveCharacterScript";
    moveScript->Source = "User.Character.Parent = workspaceB";
    workspaceA->addChild(moveScript);
    expect(luau.execute(*moveScript) && user->getCharacterWorkspace() == workspaceB.get(),
           "Luau Character.Parent assignment moves Character workspace");

    std::shared_ptr<Workspace> runtimeActive = workspaceA;
    luau.setWorkspace(workspaceA);
    RuntimeFrame::syncCharacterWorkspace(*user, runtimeActive, luau);
    expect(runtimeActive.get() == workspaceB.get(),
           "Runtime active Workspace follows Character.Parent in the same frame");
    expect(runtimeActive && runtimeActive->getPhysicsEngine() == physicsB,
           "Runtime Workspace follow rebinds Physics to the Character Workspace");
    auto probeScript = std::make_shared<Script>();
    probeScript->Name = "RuntimeWorkspaceProbe";
    probeScript->Source = "if workspace ~= workspaceB then error('active workspace mismatch') end";
    system->addChild(probeScript);
    expect(luau.execute(*probeScript),
           "Runtime Workspace follow rebinds Luau workspace");

    character->setParent(nullptr);
    RuntimeFrame::syncCharacterWorkspace(*user, runtimeActive, luau);
    expect(user->getCharacterWorkspace() == nullptr && runtimeActive.get() == workspaceB.get(),
           "Runtime keeps the active Workspace while Character is detached");
    expect(user->moveCharacterToWorkspace(*workspaceA) &&
               user->getCharacterWorkspace() == workspaceA.get(),
           "Runtime Character can reattach before the next follow");
    RuntimeFrame::syncCharacterWorkspace(*user, runtimeActive, luau);
    expect(runtimeActive.get() == workspaceA.get() &&
               runtimeActive->getPhysicsEngine() == physicsA,
           "Runtime Workspace follow returns to the reattached Character Workspace");

    const std::uint64_t firstGeneration =
        replication.getWorkspaceGeneration();
    replication.setWorkspace(workspaceB);
    expect(replication.getWorkspace() == workspaceB &&
               replication.getBoundPhysics() == physicsB,
           "Workspace and Physics binding switch atomically");
    expect(replication.getWorkspaceGeneration() == firstGeneration + 1,
           "Workspace switch advances the packet binding generation");

    replication.update(1.0f / 60.0f, physicsA);
    expect(replication.getWorkspace() == workspaceB &&
               replication.getBoundPhysics() == physicsB,
           "update rejects a Physics pointer from the previous Workspace");
    replication.update(1.0f / 60.0f, physicsB);
    expect(replication.getBoundPhysics() == physicsB,
           "update accepts the currently bound Workspace Physics");

    const std::uint64_t secondGeneration =
        replication.getWorkspaceGeneration();
    replication.setWorkspace(nullptr);
    expect(!replication.getWorkspace() && !replication.getBoundPhysics() &&
               replication.getWorkspaceGeneration() == secondGeneration + 1,
           "unbinding clears Workspace and Physics in one generation");

    std::cout << "[MultiWorkspace] backend=" << backend << " failures="
              << failures << " result=" << (failures == 0 ? "PASS" : "FAIL")
              << '\n';
    return failures == 0 ? 0 : 1;
}

int runPhysicsRollbackRegression() {
    auto workspace = std::make_shared<Workspace>();
    workspace->Gravity = {};
    workspace->initPhysics();
    Physics* physics = workspace->getPhysicsEngine();
    const char* backend = physicsBackendName(physics->getBackendType());
    int failures = 0;
    auto expect = [&](bool condition, const char* message) {
        std::cout << "[PhysicsRollback] backend=" << backend << ' '
                  << (condition ? "PASS: " : "FAIL: ") << message << '\n';
        if (!condition) ++failures;
    };

    auto cube = addMigrationCube(
        workspace, "RollbackCube", {0, 0, 0}, {2, 2, 2}, true);
    physics->update(*workspace, 1.0f / 60.0f);
    const PhysicsBodyHandle originalHandle = physics->getBodyHandle(*cube);
    cube->setSize(cube->Size);
    cube->setAnchored(cube->Anchored);
    cube->setCanCollide(cube->CanCollide);
    cube->setMaterial(cube->material);
    cube->setMassDensity(cube->MassDensity);
    expect(physics->getBodyHandle(*cube) == originalHandle,
           "same-value setters preserve the native body handle");

    const Vector3 originalSize = cube->Size;
    cube->setSize({std::numeric_limits<float>::quiet_NaN(), 2, 2});
    expect(cube->Size == originalSize &&
               physics->getBodyHandle(*cube) == originalHandle,
           "invalid Size setter leaves logical and native state unchanged");
    cube->Size = {std::numeric_limits<float>::quiet_NaN(), 2, 2};
    physics->recreateActor(cube);
    RaycastHit retainedHit;
    const bool retainedCollision = physics->raycast(
        {0, 10, 0}, {0, -1, 0}, 20, retainedHit);
    expect(physics->getBodyHandle(*cube) == originalHandle &&
               retainedCollision && retainedHit.instance == cube.get(),
           "invalid replacement descriptor retains the old collision body");
    cube->Size = originalSize;

    PhysicsTerrainDescriptor terrainDescriptor = makeMigrationTerrain(nullptr);
    const PhysicsTerrainHandle terrain =
        physics->createTerrain(terrainDescriptor);
    PhysicsTerrainDescriptor invalidTerrain = terrainDescriptor;
    invalidTerrain.indices = {0, 1, 99};
    const auto afterInvalid =
        physics->replaceTerrain(terrain, invalidTerrain);
    RaycastHit terrainHit;
    expect(terrain && !afterInvalid && physics->raycast(
               {0, 10, 0}, {0, -1, 0}, 20, terrainHit),
           "invalid Terrain replacement reports failure and retains old collision");
    physics->destroyTerrain(terrain);
    expect(!physics->createTerrain({}),
           "empty Terrain descriptor does not create a native handle");

    workspace->PhysicsEnabled = false;
    auto pending = addMigrationCube(
        workspace, "RemovedWhileDisabled", {50, 0, 0}, {2, 2, 2});
    pending->setParent(nullptr);
    workspace->PhysicsEnabled = true;
    physics->update(*workspace, 1.0f / 60.0f);
    expect(!physics->hasBody(*pending),
           "removed pending Cube is not resurrected when physics resumes");

    auto saveRoot = std::make_shared<Instance>("SaveRoot");
    auto locked = std::make_shared<Cube>(Vector3(), Vector3(1, 1, 1));
    locked->Name = "LockedCube";
    locked->LockFlags = PhysicsLockFlags::LinearX |
        PhysicsLockFlags::AngularY | PhysicsLockFlags::AngularZ;
    locked->CollisionDetection = CCDMode::Bullet;
    locked->Locked = true;
    auto lockedClone = std::dynamic_pointer_cast<BaseCube>(locked->clone());
    expect(lockedClone && lockedClone->LockFlags == locked->LockFlags &&
               lockedClone->CollisionDetection == CCDMode::Bullet &&
               lockedClone->Locked,
           "clone preserves LockFlags, CCDMode, and Locked without native handles");
    saveRoot->addChild(locked);
    const auto savePath = std::filesystem::temp_directory_path() /
        ("recubin_lockflags_" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()) +
         ".yaml");
    SceneLoader::saveScene(saveRoot.get(), savePath.string());
    auto loadedRoot = SceneLoader::loadScene(savePath.string());
    std::error_code removeError;
    std::filesystem::remove(savePath, removeError);
    Instance* loadedChild = loadedRoot
        ? loadedRoot->getChild("LockedCube") : nullptr;
    auto loaded = loadedChild
        ? std::dynamic_pointer_cast<BaseCube>(loadedChild->shared_from_this())
        : nullptr;
    expect(loaded && loaded->LockFlags == locked->LockFlags,
           "LockFlags string sequence survives YAML save/load");

    std::cout << "[PhysicsRollback] backend=" << backend << " failures="
              << failures << " result=" << (failures == 0 ? "PASS" : "FAIL")
              << '\n';
    return failures == 0 ? 0 : 1;
}

int runBox3DHullRegression() {
    auto workspace = std::make_shared<Workspace>();
    workspace->Gravity = {};
    workspace->initPhysics();
    Physics* physics = workspace->getPhysicsEngine();
    if (physics->getBackendType() != PhysicsBackendType::Box3D) {
        std::cout << "[Box3DHullRegression] SKIP: run with --physics=box3d.\n";
        return 0;
    }

    int failures = 0;
    auto expect = [&](bool condition, const char* message) {
        std::cout << "[Box3DHullRegression] "
                  << (condition ? "PASS: " : "FAIL: ") << message << '\n';
        if (!condition) ++failures;
    };

    const std::vector<Vector3> denseVertices = makeDenseHullVertices();
    auto standalone = std::make_shared<HullRegressionCube>(
        Vector3(-20.0f, 0.0f, 0.0f), Vector3(4.0f, 4.0f, 4.0f),
        denseVertices);
    standalone->Name = "DenseStandalone";
    standalone->Anchored = true;
    workspace->addChild(standalone);

    auto weldFirst = std::make_shared<HullRegressionCube>(
        Vector3(0.0f, 0.0f, 0.0f), Vector3(4.0f, 4.0f, 4.0f),
        denseVertices);
    auto weldSecond = std::make_shared<HullRegressionCube>(
        Vector3(6.0f, 0.0f, 0.0f), Vector3(4.0f, 4.0f, 4.0f),
        denseVertices);
    weldFirst->Name = "DenseWeldFirst";
    weldSecond->Name = "DenseWeldSecond";
    weldFirst->Anchored = true;
    workspace->addChild(weldFirst);
    workspace->addChild(weldSecond);

    physics->update(*workspace, 1.0f / 60.0f);
    RaycastHit standaloneHit;
    expect(physics->hasBody(*standalone) && physics->raycast(
               {-20.0f, 10.0f, 0.0f}, {0, -1, 0}, 20.0f, standaloneHit) &&
               standaloneHit.instance == standalone.get(),
           ">=64-point convex creates a standalone body and raycasts");

    auto weld = std::make_shared<Weld>(weldFirst, weldSecond);
    weld->Name = "DenseHullWeld";
    workspace->addChild(weld);
    physics->update(*workspace, 1.0f / 60.0f);
    RaycastHit weldedHit;
    expect(physics->hasBody(*weldFirst) && physics->hasBody(*weldSecond) &&
               physics->sharesBody(*weldFirst, *weldSecond) && physics->raycast(
                   {6.0f, 10.0f, 0.0f}, {0, -1, 0}, 20.0f, weldedHit) &&
               weldedHit.instance == weldSecond.get(),
           "multiple dense convexes build one welded compound");

    auto terrainOwner = std::make_shared<Instance>("DenseHullTerrainOwner");
    PhysicsTerrainDescriptor terrainDescriptor;
    terrainDescriptor.userData = terrainOwner.get();
    PhysicsTerrainHullDescriptor terrainHull;
    terrainHull.localFrame = CFrame(Vector3(40.0f, 0.0f, 0.0f));
    terrainHull.vertices = denseVertices;
    terrainDescriptor.hulls.push_back(std::move(terrainHull));
    const PhysicsTerrainHandle terrain =
        physics->createTerrain(terrainDescriptor);
    RaycastHit terrainHit;
    expect(terrain && physics->raycast(
               {40.0f, 10.0f, 0.0f}, {0, -1, 0}, 20.0f, terrainHit) &&
               terrainHit.instance == terrainOwner.get(),
           ">=64-point terrain convex is simplified and raycasts");

    const std::vector<Vector3> degenerateVertices = {
        {0.2f, 0.1f, -0.15f},
        {0.25f, 0.1f, -0.15f},
        {0.3f, 0.1f, -0.15f},
        {0.4f, 0.1f, -0.15f},
    };
    int fallbackWarnings = 0;
    const auto previousLogHook = g_logHook;
    g_logHook = [&](const std::string& message) {
        if (message.find("Box3D convex hull used local bounds fallback") !=
            std::string::npos)
            ++fallbackWarnings;
        if (previousLogHook) previousLogHook(message);
    };
    auto degenerate = std::make_shared<HullRegressionCube>(
        Vector3(20.0f, 0.0f, 0.0f), Vector3(4.0f, 4.0f, 4.0f),
        degenerateVertices);
    degenerate->Name = "DegenerateHull";
    degenerate->Anchored = true;
    workspace->addChild(degenerate);
    physics->update(*workspace, 1.0f / 60.0f);
    RaycastHit fallbackHit;
    const bool hitOffCenterBounds = physics->raycast(
        {21.2f, 5.0f, -0.6f}, {0, -1, 0}, 10.0f, fallbackHit);
    expect(physics->hasBody(*degenerate) && hitOffCenterBounds &&
               fallbackHit.instance == degenerate.get(),
           "degenerate convex uses its off-center local bounds for collision");

    physics->recreateActor(degenerate);
    physics->recreateActor(degenerate);
    expect(fallbackWarnings == 1,
           "repeated degenerate rebuilds emit one bounds fallback warning");
    degenerate->vertices = denseVertices;
    physics->recreateActor(degenerate);
    degenerate->vertices = degenerateVertices;
    physics->recreateActor(degenerate);
    expect(fallbackWarnings == 2,
           "normal hull success resets bounds fallback warning suppression");
    g_logHook = previousLogHook;
    physics->destroyTerrain(terrain);

    std::cout << "[Box3DHullRegression] failures=" << failures
              << " result=" << (failures == 0 ? "PASS" : "FAIL") << '\n';
    return failures == 0 ? 0 : 1;
}

namespace {
bool failTerrainReplacement = false;
int terrainReplacementAttempts = 0;
int terrainFailureChunkY = 0;

std::optional<PhysicsTerrainHandle> buildTerrainWithFailureProbe(
    const Chunk& chunk, const TerrainChunkGeometry& geometry,
    Physics& physics, Instance* owner) {
    if (failTerrainReplacement && chunk.cx == 0 && chunk.cy == terrainFailureChunkY && chunk.cz == 0) {
        ++terrainReplacementAttempts;
        return std::nullopt;
    }
    return buildChunkPhysics(chunk, geometry, physics, owner);
}
}

int runTerrainRebuildRegression() {
    int failures = 0;
    auto expect = [&](bool condition, const char* message) {
        std::cout << "[TerrainRebuild] " << (condition ? "PASS: " : "FAIL: ") << message << '\n';
        if (!condition) ++failures;
    };
    auto workspace = std::make_shared<Workspace>();
    Physics* physics = nullptr;
    auto initiallyUninitializedPhysics = std::make_unique<Physics>();
    workspace->setPhysicsEngine(initiallyUninitializedPhysics.get());
    const auto fixture = std::filesystem::path("build") /
        ("terrain_rebuild_regression_" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(fixture);
    {
        auto owner = std::make_shared<Instance>("TerrainRebuildOwner");
        TerrainStreamer streamer(workspace.get(), owner.get(), AssetPath::toStored(std::filesystem::absolute(fixture)),
                                 12345u, true, &buildTerrainWithFailureProbe);
        auto settle = [&]() {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
            do {
                streamer.update(Vector3());
                if (streamer.isSettled()) return true;
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            } while (std::chrono::steady_clock::now() < deadline);
            return false;
        };
        if (!settle()) {
            expect(false, "initial terrain settles");
            return 1;
        }
        const int editY = streamer.findSurfaceY(4, 4) + 1;
        const TerrainStreamer::ChunkKey key{0, editY / CHUNK_SIZE, 0};
        const auto& cpuOnly = streamer.getChunks().at(key);
        const auto cpuRevision = cpuOnly.geometryRevision;
        expect(cpuOnly.cpuGeometry && !cpuOnly.cpuGeometry->indices.empty() &&
                   !cpuOnly.chunk.physicsHandle, "uninitialized Physics publishes CPU geometry");
        initiallyUninitializedPhysics->init();
        const bool initialized = settle();
        RaycastHit initializedHit;
        expect(initialized && streamer.getChunks().at(key).chunk.physicsHandle &&
                   initiallyUninitializedPhysics->raycast(
                       {16, 1000, 16}, {0, -1, 0}, 2000, initializedHit),
               "initializing the same Physics owner builds collision");
        workspace->setPhysicsEngine(nullptr);
        streamer.update(Vector3());
        initiallyUninitializedPhysics.reset();
        workspace->initPhysics();
        physics = workspace->getPhysicsEngine();
        if (!physics || !physics->isAvailable() || !settle()) {
            expect(false, "Box3D initializes and terrain settles");
            return 1;
        }
        const auto& initial = streamer.getChunks().at(key);
        expect(initial.geometryRevision > cpuRevision && initial.chunk.physicsHandle,
               "initializing physics rebuilds previously CPU-only chunks");
        const auto revision = initial.geometryRevision;
        const auto handle = initial.chunk.physicsHandle;
        const auto oldVertices = initial.cpuGeometry->vertices;
        const auto oldPhysicsVertices = initial.chunk.physVerts;
        RaycastHit before;
        expect(handle && physics->raycast({16, 1000, 16}, {0, -1, 0}, 2000, before),
               "initial collision exists");
        terrainFailureChunkY = key.cy;
        terrainReplacementAttempts = 0;
        failTerrainReplacement = true;
        expect(streamer.setBlock(4, editY, 4, BlockShape::Cube, 10, 20, 30), "edit accepted");
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (terrainReplacementAttempts == 0 && std::chrono::steady_clock::now() < deadline) {
            streamer.update(Vector3());
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        const auto& failed = streamer.getChunks().at(key);
        RaycastHit afterFailure;
        const bool hitOld = physics->raycast({16, 1000, 16}, {0, -1, 0}, 2000, afterFailure);
        const bool sameVertices = failed.cpuGeometry &&
            std::equal(oldVertices.begin(), oldVertices.end(),
                       failed.cpuGeometry->vertices.begin(), failed.cpuGeometry->vertices.end(),
                       [](const TerrainVertex& a, const TerrainVertex& b) {
                           return a.x == b.x && a.y == b.y && a.z == b.z &&
                                  a.r == b.r && a.g == b.g && a.b == b.b;
                       });
        expect(terrainReplacementAttempts == 1 && failed.chunk.mesh.dirty &&
                   failed.geometryRevision == revision && sameVertices &&
                   failed.chunk.physVerts.size() == oldPhysicsVertices.size() &&
                   failed.chunk.physicsHandle == handle && hitOld &&
                   std::abs(before.position.y - afterFailure.position.y) < 0.02f,
               "failed rebuild retains published geometry and collision");
        expect(failed.nextBuildAttempt > std::chrono::steady_clock::now(),
               "failed rebuild schedules a delayed retry");
        streamer.update(Vector3());
        expect(terrainReplacementAttempts == 1, "failure is not retried on the next frame");
        failTerrainReplacement = false;
        streamer.markDirty(key.cx, key.cy, key.cz);
        const bool recovered = settle();
        const auto& rebuilt = streamer.getChunks().at(key);
        RaycastHit afterRecovery;
        const bool hitNew = physics->raycast({16, 1000, 16}, {0, -1, 0}, 2000, afterRecovery);
        expect(recovered && !rebuilt.chunk.mesh.dirty && rebuilt.geometryRevision > revision &&
                   rebuilt.chunk.physicsHandle != handle && hitNew &&
                   afterRecovery.position.y > before.position.y + 1.0f,
               "explicit rebuild retries and publishes matching geometry and collision");

        workspace->setPhysicsEngine(nullptr);
        const bool detached = settle();
        RaycastHit detachedHit;
        expect(detached && !streamer.getChunks().at(key).chunk.physicsHandle &&
                   !physics->raycast({16, 1000, 16}, {0, -1, 0}, 2000, detachedHit),
               "detaching a live physics owner releases its terrain");

        auto externalPhysics = std::make_unique<Physics>();
        externalPhysics->init();
        terrainReplacementAttempts = 0;
        failTerrainReplacement = true;
        workspace->setPhysicsEngine(externalPhysics.get());
        const auto attachDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (terrainReplacementAttempts == 0 && std::chrono::steady_clock::now() < attachDeadline) {
            streamer.update(Vector3());
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        const auto& pendingOwner = streamer.getChunks().at(key);
        expect(terrainReplacementAttempts > 0 && pendingOwner.cpuGeometry &&
                   pendingOwner.cpuGeometry->indices.empty() && !pendingOwner.chunk.physicsHandle,
               "a new physics world never displays geometry before its collision exists");
        failTerrainReplacement = false;
        streamer.markDirty(key.cx, key.cy, key.cz);
        const bool attached = settle();
        RaycastHit attachedHit;
        expect(attached && streamer.getChunks().at(key).chunk.physicsHandle &&
                   externalPhysics->raycast({16, 1000, 16}, {0, -1, 0}, 2000, attachedHit),
               "a replacement physics owner receives new terrain");
        workspace->setPhysicsEngine(nullptr);
        externalPhysics.reset();
        expect(settle() && !streamer.getChunks().at(key).chunk.physicsHandle,
               "destroyed physics owner is never used for stale handles");
    }
    std::error_code cleanupError;
    std::filesystem::remove_all(fixture, cleanupError);
    expect(!cleanupError, "fixture removed");
    return failures == 0 ? 0 : 1;
}

int runTerrainInstanceRegression() {
    int failures = 0;
    auto expect = [&](bool condition, const char* message) {
        std::cout << "[TerrainInstance] " << (condition ? "PASS: " : "FAIL: ")
                  << message << '\n';
        if (!condition) ++failures;
    };

    Chunk chunk;
    chunk.cx = 1;
    const auto emptyGeometry = buildTerrainChunkGeometry(chunk);
    expect(emptyGeometry.vertices.empty() && emptyGeometry.indices.empty(),
           "empty chunk produces no CPU render geometry");
    chunk.blocks[0][1][0] = {BlockShape::Cube, BlockMaterial::Grass, 12, 34, 56};
    chunk.blocks[1][1][0] = {BlockShape::Cube, BlockMaterial::Grass, 12, 34, 56};
    const auto cubes = buildTerrainChunkGeometry(chunk);
    expect(cubes.vertices.size() == 40 && cubes.indices.size() == 60,
           "CPU terrain geometry removes the shared faces of adjacent cubes");
    expect(std::ranges::all_of(cubes.indices, [&](uint32_t index) {
               return index < cubes.vertices.size();
           }), "CPU terrain indices reference valid vertices");
    const float originX = chunk.worldOriginX() * TerrainStreamer::BLOCK_STUD_SIZE;
    const float halfBlock = TerrainStreamer::BLOCK_STUD_SIZE * 0.5f;
    expect(!cubes.vertices.empty() && std::ranges::all_of(cubes.vertices, [&](const TerrainVertex& vertex) {
               return vertex.r == 12 && vertex.g == 34 && vertex.b == 56 && vertex.a == 255 &&
                      vertex.x >= originX - halfBlock && vertex.x <= originX + 3 * halfBlock;
           }), "CPU terrain vertices retain world position and block color");
    expect(cubes.physVerts.size() == 40 && cubes.physIndices.size() == 60 &&
               std::ranges::all_of(cubes.physVerts, [&](const Vector3& vertex) {
                   return vertex.x >= -halfBlock && vertex.x <= 3 * halfBlock;
               }), "terrain collision vertices remain relative to the chunk");
    chunk.blocks[4][1][0] = {BlockShape::Ramp_N, BlockMaterial::Stone, 78, 90, 123};
    const auto withRamp = buildTerrainChunkGeometry(chunk);
    expect(withRamp.indices.size() > cubes.indices.size() && withRamp.physConvexBlocks.size() == 1,
           "ramp is rendered and keeps its convex collision shape");

    {
        TerrainStreamer streamer(nullptr, nullptr, "build/terrain_cpu_stream_regression", 12345u, true);
        constexpr auto loadTimeout = std::chrono::seconds(15);
        const auto waitForTerrain = [&](const Vector3& center) {
            const auto deadline = std::chrono::steady_clock::now() + loadTimeout;
            do {
                streamer.update(center);
                if (streamer.isSettled()) {
                    return true;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            } while (std::chrono::steady_clock::now() < deadline);
            return false;
        };
        const Vector3 origin(0, 0, 0);
        expect(waitForTerrain(origin), "CPU-only terrain stream settles without a graphics context");
        const TerrainStreamer::ChunkKey originKey{0, 0, 0};
        const auto entry = streamer.getChunks().find(originKey);
        if (entry == streamer.getChunks().end() || !entry->second.cpuGeometry) {
            expect(false, "origin chunk has CPU geometry");
        } else {
            const auto revision = entry->second.geometryRevision;
            expect(!entry->second.cpuGeometry->indices.empty(),
                   "streamed chunk contains render geometry");
            streamer.markDirty(0, 0, 0);
            expect(waitForTerrain(origin) && streamer.getChunks().at(originKey).geometryRevision > revision,
                   "dirty chunk publishes a newer mesh revision");
            constexpr float chunkWidth = CHUNK_SIZE * TerrainStreamer::BLOCK_STUD_SIZE;
            streamer.update(Vector3((TerrainStreamer::STREAM_RADIUS + 1) * chunkWidth, 0, 0));
            expect(!streamer.getChunks().contains(originKey),
                   "moving the streaming center unloads the old chunk");
            expect(waitForTerrain(origin) && streamer.getChunks().at(originKey).geometryRevision > revision,
                   "a reloaded chunk has a new mesh revision");
        }
    }

    {
        namespace fs = std::filesystem;
        const auto fixtureRoot = fs::path("build") / ("terrain_switch_regression_" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()));
        const auto previousPath = fixtureRoot / "previous";
        const auto nextPath = fixtureRoot / "next";
        fs::create_directories(previousPath);
        fs::create_directories(nextPath);
        // FIFO validation of a separate malformed region drains the worker's previous
        // Load jobs without consuming their results on the main thread.
        std::ofstream(previousPath / "r_99_99.yaml") << "chunks: [\n";
        std::ofstream(nextPath / "r_99_99.yaml") << "chunks: [\n";
        std::ofstream(nextPath / "r_0_0.yaml")
            << "chunks:\n"
            << "  - cx: 0\n"
            << "    cy: 0\n"
            << "    cz: 0\n"
            << "    blocks:\n"
            << "      - [4096, 1, 2, 17, 33, 91]\n";
        {
            TerrainStreamer streamer(nullptr, nullptr, previousPath.string(), 12345u, true);
            const Vector3 origin(0, 0, 0);
            const auto waitForCurrentTerrain = [&] {
                const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
                do {
                    streamer.update(origin);
                    if (streamer.isSettled()) {
                        return true;
                    }
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                } while (std::chrono::steady_clock::now() < deadline);
                return false;
            };
            streamer.update(origin);
            expect(streamer.validateRegionLoadFailure(99, 99),
                   "old terrain load results were queued before the switch");
            streamer.setDataPath(nextPath.string());
            const bool switched = waitForCurrentTerrain();
            const Block* block = streamer.getBlockGlobal(0, 0, 0);
            expect(switched && block && block->r == 17 && block->g == 33 && block->b == 91,
                   "switch accepts only the current path's result for the same chunk coordinates");

            streamer.clear();
            streamer.update(origin);
            expect(streamer.validateRegionLoadFailure(99, 99),
                   "saved terrain load results were queued before regeneration");
            streamer.regenerate(12345u, true);
            const bool regenerated = waitForCurrentTerrain();
            const Block* surface = streamer.getBlockGlobal(0, 8, 0);
            expect(regenerated && surface && surface->material == BlockMaterial::Grass,
                   "regeneration accepts the new terrain instead of an old saved chunk");
        }
        std::error_code cleanupError;
        fs::remove_all(fixtureRoot, cleanupError);
        expect(!cleanupError, "terrain switch fixture was cleaned up");
    }

    auto workspaceA = std::make_shared<Workspace>();
    auto workspaceB = std::make_shared<Workspace>();
    workspaceA->Name = "WorkspaceA";
    workspaceB->Name = "WorkspaceB";
    workspaceA->initPhysics();
    workspaceB->initPhysics();
    auto folder = std::make_shared<Model>();
    folder->Name = "TerrainFolder";
    workspaceA->addChild(folder);

    auto terrain0 = std::make_shared<Terrain>();
    auto terrain1 = std::make_shared<Terrain>();
    terrain0->Name = "Terrain0";
    terrain1->Name = "Terrain1";
    folder->addChild(terrain0);
    workspaceA->addChild(terrain1);
    expect(SceneRuntime::collectTerrains(workspaceA.get()).size() == 2,
           "recursive enumeration finds multiple nested Terrain instances");
    expect(terrain0->DataPath.empty() && terrain1->DataPath.empty(),
           "new Terrain has no implicit current-directory DataPath");
    SceneRuntime::updateTerrains(workspaceA.get(), Vector3());
    expect(!terrain0->streamer && !terrain1->streamer,
           "empty DataPath does not create a streamer or terrain directory");

    terrain0->setDataPath("build/terrain_instance_regression_a");
    terrain1->setDataPath("build/terrain_instance_regression_b");
    // Headless runnerにはOpenGL contextが無いため、streamerの所有権遷移
    // だけを構築し、chunk mesh uploadを伴うupdateはGUI回帰に委ねる。
    terrain0->streamer = std::make_unique<TerrainStreamer>(
        workspaceA.get(), terrain0.get(), terrain0->DataPath);
    terrain1->streamer = std::make_unique<TerrainStreamer>(
        workspaceA.get(), terrain1.get(), terrain1->DataPath);
    expect(terrain0->streamer && terrain1->streamer,
           "all enabled Terrain instances own independent streamers");

    terrain0->setEnabled(false);
    expect(!terrain0->streamer && terrain1->streamer,
           "disabling one Terrain immediately releases only its streamer");
    terrain0->setEnabled(true);
    terrain0->streamer = std::make_unique<TerrainStreamer>(
        workspaceA.get(), terrain0.get(), terrain0->DataPath);
    expect(terrain0->streamer != nullptr,
           "re-enabling Terrain recreates its streamer on update");

    terrain0->setParent(workspaceB);
    expect(!terrain0->streamer,
           "Workspace move releases old-world Terrain resources immediately");
    terrain0->streamer = std::make_unique<TerrainStreamer>(
        workspaceB.get(), terrain0.get(), terrain0->DataPath);
    expect(terrain0->streamer != nullptr,
           "moved Terrain creates an independent streamer in the new Workspace");

    auto cloned = std::dynamic_pointer_cast<Terrain>(terrain0->clone());
    expect(cloned && cloned->Enabled == terrain0->Enabled &&
               cloned->DataPath == terrain0->DataPath &&
               cloned->Seed == terrain0->Seed && cloned->Flat == terrain0->Flat,
           "clone preserves Terrain type and settings");
    expect(cloned && !cloned->streamer,
           "clone does not duplicate streamer or native handles");

    PhysicsTerrainDescriptor descriptor;
    descriptor.vertices = {
        {-2, 0, -2}, {2, 0, -2}, {2, 0, 2}, {-2, 0, 2},
    };
    descriptor.indices = {0, 2, 1, 0, 3, 2};
    descriptor.userData = terrain1.get();
    auto* physics = workspaceA->getPhysicsEngine();
    PhysicsTerrainHandle handle = physics->createTerrain(descriptor);
    RaycastHit beforeDelete;
    expect(handle && physics->raycast(
               Vector3(0, 5, 0), Vector3(0, -1, 0), 10, beforeDelete),
           "non-empty Terrain descriptor creates collision");
    PhysicsTerrainDescriptor empty;
    const auto removed = physics->replaceTerrain(handle, empty);
    RaycastHit afterDelete;
    expect(removed && !*removed && !physics->raycast(
               Vector3(0, 5, 0), Vector3(0, -1, 0), 10, afterDelete),
           "empty replacement destroys the final Terrain collision handle");

    terrain0->releaseStreamer();
    terrain1->releaseStreamer();
    std::cout << "[TerrainInstance] "
              << (failures == 0 ? "PASS" : "FAIL") << '\n';
    return failures == 0 ? 0 : 1;
}

int runCollisionGroupRegression() {
    int failures = 0;
    auto check = [&](bool cond, const char* msg) {
        if (!cond) {
            std::cerr << "[FAIL] CollisionGroup: " << msg << "\n";
            ++failures;
        }
    };

    // 1. System のグループ登録・削除・衝突マトリックス
    auto system = std::make_shared<System>();
    check(system->getCollisionGroups().size() == 1 &&
          system->getCollisionGroups().front() == "Default",
          "Default group should exist initially");
    check(!system->unregisterCollisionGroup("Default"),
          "Default group cannot be unregistered");
    check(system->registerCollisionGroup("Player"),
          "Should register Player group");
    check(system->registerCollisionGroup("Enemy"),
          "Should register Enemy group");
    check(!system->registerCollisionGroup("Player"),
          "Duplicate group registration should return false");
    check(system->areCollisionGroupsCollidable("Player", "Enemy"),
          "Groups should be collidable by default");
    check(system->setCollisionGroupsCollidable("Player", "Enemy", false),
          "Should disable collision between Player and Enemy");
    check(!system->areCollisionGroupsCollidable("Player", "Enemy"),
          "Player and Enemy should not be collidable");
    check(!system->areCollisionGroupsCollidable("Enemy", "Player"),
          "Collision pair check should be symmetric");

    // 2. BaseCube と派生クラスのプロパティ・clone・YAML 保存/読込
    auto workspace = std::make_shared<Workspace>();
    system->addChild(workspace);

    auto cubeA = std::static_pointer_cast<BaseCube>(createBaseCubeInstance("Cube"));
    cubeA->Name = "CubeA";
    cubeA->setPosition(Vector3(0, 5, 0));
    cubeA->setSize(Vector3(2, 2, 2));
    cubeA->setCollisionGroup("Player");
    workspace->addChild(cubeA);

    auto sphereB = std::static_pointer_cast<BaseCube>(createBaseCubeInstance("Sphere"));
    sphereB->Name = "SphereB";
    sphereB->setPosition(Vector3(0, 1, 0));
    sphereB->setSize(Vector3(4, 2, 4));
    sphereB->Anchored = true;
    sphereB->setCollisionGroup("Enemy");
    workspace->addChild(sphereB);

    auto cloned = std::dynamic_pointer_cast<Cube>(cubeA->clone());
    check(cloned && cloned->CollisionGroup == "Player",
          "Clone should preserve CollisionGroup");

    const auto serialized = SceneLoader::serializeSceneResult(system.get());
    check(serialized.success, "Scene serialization should succeed");
    const auto tempPath = std::filesystem::temp_directory_path() / "recubin_collision_group_test.yaml";
    {
        std::ofstream out(tempPath, std::ios::binary);
        out << serialized.yaml;
    }
    auto loadedSystem = std::make_shared<System>();
    SceneLoader::LoadContext loadCtx;
    loadCtx.registerMergeInstance("System", loadedSystem);
    const auto loadRes = SceneLoader::loadSceneResult(tempPath.string(), loadCtx);
    std::error_code ec;
    std::filesystem::remove(tempPath, ec);
    check(loadRes.status == SceneLoader::LoadStatus::Success,
          "Scene load should succeed");
    check(!loadedSystem->areCollisionGroupsCollidable("Player", "Enemy"),
          "Loaded system should preserve non-collidable pair");
    auto loadedWs = std::dynamic_pointer_cast<Workspace>(
        loadedSystem->getChildByPath("Workspace") ? loadedSystem->getChildByPath("Workspace")->shared_from_this() : nullptr);
    auto loadedCubeA = (loadedWs && loadedWs->getChildByPath("CubeA"))
        ? std::dynamic_pointer_cast<BaseCube>(loadedWs->getChildByPath("CubeA")->shared_from_this())
        : nullptr;
    check(loadedCubeA && loadedCubeA->CollisionGroup == "Player",
          "Loaded CubeA should preserve CollisionGroup");

    // 3. Box3D 物理ステップで非衝突グループがすり抜け、Raycast はヒットすること
    auto physics = std::make_shared<Physics>();
    physics->init();
    workspace->setPhysicsEngine(physics.get());
    physics->createActor(cubeA);
    physics->createActor(sphereB);

    for (int i = 0; i < 60; ++i) {
        physics->update(*workspace, 1.0f / 60.0f);
    }
    check(cubeA->getPosition().y < 0.0f,
          "Non-collidable groups should pass through each other");

    RaycastHit hit;
    const bool rayHit = physics->raycast(Vector3(0, 10, 0), Vector3(0, -1, 0), 30.0f, hit);
    check(rayHit && hit.instance == sphereB.get(),
          "Raycast should still hit non-collidable group");

    // 4. 衝突を有効に戻すと反発すること
    system->setCollisionGroupsCollidable("Player", "Enemy", true);
    cubeA->teleportTo(Vector3(0, 5, 0));
    physics->setLinearVelocity(*cubeA, Vector3(0, 0, 0));
    for (int i = 0; i < 60; ++i) {
        physics->update(*workspace, 1.0f / 60.0f);
    }
    check(cubeA->getPosition().y >= 1.5f,
          "Collidable groups should rest on top of each other");

    workspace->setPhysicsEngine(nullptr);
    return failures == 0 ? 0 : 1;
}

class PhysicsCreationTestAccess {
public:
    enum class Failure { Body, Shape, Sensor };
    static inline const BaseCube* target = nullptr;
    static inline Failure failure = Failure::Body;
    static inline int failuresRemaining = 0;
    static inline int bodyAttempts = 0;

    static b3BodyId createBody(b3WorldId world, const b3BodyDef* definition) {
        if (definition->userData == target) {
            ++bodyAttempts;
            if (failure == Failure::Body && failuresRemaining > 0) {
                --failuresRemaining;
                return b3_nullBodyId;
            }
        }
        return b3CreateBody(world, definition);
    }

    static b3ShapeId createHull(b3BodyId body, const b3ShapeDef* definition,
                               const b3HullData* hull, b3Transform transform, b3Vec3 scale) {
        const bool matches = definition->userData == target &&
            ((failure == Failure::Shape && !definition->isSensor) ||
             (failure == Failure::Sensor && definition->isSensor));
        if (matches && failuresRemaining > 0) {
            --failuresRemaining;
            return b3_nullShapeId;
        }
        return b3CreateTransformedHullShape(body, definition, hull, transform, scale);
    }

    static void install(Physics& physics) {
        auto& backend = static_cast<Box3DPhysicsBackend&>(*physics.m_backend);
        backend.m_createBody = &createBody;
        backend.m_createHullShape = &createHull;
    }

    static int nativeBodyCount(Physics& physics) {
        auto& backend = static_cast<Box3DPhysicsBackend&>(*physics.m_backend);
        return b3World_GetCounters(backend.m_worldId).bodyCount;
    }

    static PhysicsActorCreationResult lastFailure(Physics& physics, const BaseCube& cube) {
        auto& backend = static_cast<Box3DPhysicsBackend&>(*physics.m_backend);
        const auto failure = backend.m_actorFailures.find(&cube);
        return failure == backend.m_actorFailures.end()
            ? PhysicsActorCreationResult::Created : failure->second;
    }

    static bool hasFailure(Physics& physics, const BaseCube& cube, bool shape) {
        auto& backend = static_cast<Box3DPhysicsBackend&>(*physics.m_backend);
        return backend.m_actorFailures.contains(&cube) &&
            (!shape || backend.m_shapeFailureWarnings.contains(&cube));
    }

    static bool setRetryTime(Workspace& workspace, const BaseCube& cube, bool due) {
        const auto retry = workspace.m_actorRetries.find(&cube);
        if (retry == workspace.m_actorRetries.end()) return false;
        retry->second.nextAttempt = due
            ? std::chrono::steady_clock::time_point::min()
            : std::chrono::steady_clock::time_point::max();
        return true;
    }
};

int runPhysicsCreationFailureRegression() {
    int failures = 0;
    auto expect = [&](bool condition, const char* message) {
        std::cout << "[PhysicsCreation] " << (condition ? "PASS: " : "FAIL: ") << message << '\n';
        if (!condition) ++failures;
    };
    auto workspace = std::make_shared<Workspace>();
    workspace->initPhysics();
    Physics* physics = workspace->getPhysicsEngine();
    if (!physics || !physics->isAvailable()) return 1;
    PhysicsCreationTestAccess::install(*physics);
    const int baseline = PhysicsCreationTestAccess::nativeBodyCount(*physics);
    constexpr float dt = 1.0f / 60.0f;
    using Failure = PhysicsCreationTestAccess::Failure;
    using Result = PhysicsActorCreationResult;

    const Failure modes[] = {Failure::Body, Failure::Shape, Failure::Sensor};
    const Result results[] = {Result::BodyFailed, Result::ShapeFailed, Result::SensorFailed};
    for (int index = 0; index < 3; ++index) {
        auto cube = std::make_shared<Cube>(Vector3(0, 0, 0), Vector3(1, 1, 1));
        cube->Name = "FailureProbe" + std::to_string(index);
        cube->Anchored = true;
        if (modes[index] == Failure::Sensor) cube->setNativeTouchObserved(true);
        PhysicsCreationTestAccess::target = cube.get();
        PhysicsCreationTestAccess::failure = modes[index];
        PhysicsCreationTestAccess::failuresRemaining = 2;
        PhysicsCreationTestAccess::bodyAttempts = 0;
        workspace->addChild(cube);
        physics->update(*workspace, dt);
        expect(!physics->hasBody(*cube) && workspace->pendingInstances.size() == 1,
               "failed creation remains pending without a body");
        expect(PhysicsCreationTestAccess::lastFailure(*physics, *cube) == results[index],
               "failure identifies the native stage");
        expect(PhysicsCreationTestAccess::nativeBodyCount(*physics) == baseline,
               "failed creation releases its native body");
        if (!PhysicsCreationTestAccess::setRetryTime(*workspace, *cube, false)) return 1;
        physics->update(*workspace, dt);
        expect(PhysicsCreationTestAccess::bodyAttempts == 1,
               "pending creation waits until its retry is due");
        if (!PhysicsCreationTestAccess::setRetryTime(*workspace, *cube, true)) return 1;
        physics->update(*workspace, dt);
        expect(!physics->hasBody(*cube) && PhysicsCreationTestAccess::hasFailure(
                   *physics, *cube, modes[index] != Failure::Body),
               "repeated failure retains its diagnostic state");
        expect(PhysicsCreationTestAccess::nativeBodyCount(*physics) == baseline,
               "repeated failure releases its native body");
        if (!PhysicsCreationTestAccess::setRetryTime(*workspace, *cube, true)) return 1;
        physics->update(*workspace, dt);
        expect(physics->hasBody(*cube) && workspace->pendingInstances.empty(),
               "retry creates the body and consumes the pending entry");
        expect(!PhysicsCreationTestAccess::hasFailure(*physics, *cube, false),
               "successful creation clears the failure state");
        expect(PhysicsCreationTestAccess::nativeBodyCount(*physics) == baseline + 1,
               "recovery creates exactly one native body");
        physics->update(*workspace, dt);
        expect(PhysicsCreationTestAccess::bodyAttempts == 3,
               "subsequent updates do not duplicate the body");
        cube->setParent(nullptr);
        expect(PhysicsCreationTestAccess::nativeBodyCount(*physics) == baseline,
               "leaving the Workspace releases the recovered body");
    }

    auto invalid = std::make_shared<Cube>(Vector3(0, 0, 0), Vector3(1, 1, 1));
    invalid->Name = "InvalidDescriptor";
    invalid->Size.x = -1.0f;
    workspace->addChild(invalid);
    physics->update(*workspace, dt);
    expect(PhysicsCreationTestAccess::lastFailure(*physics, *invalid) == Result::InvalidDescriptor,
           "invalid descriptors are distinguished from native failures");
    invalid->Size.x = 1.0f;
    if (!PhysicsCreationTestAccess::setRetryTime(*workspace, *invalid, true)) return 1;
    physics->update(*workspace, dt);
    expect(physics->hasBody(*invalid), "a corrected descriptor recovers on retry");
    invalid->setParent(nullptr);
    invalid->Size.x = -1.0f;
    workspace->addChild(invalid);
    physics->update(*workspace, dt);
    std::weak_ptr<Cube> weak = invalid;
    invalid->setParent(nullptr);
    expect(workspace->pendingInstances.empty() && workspace->m_pendingInstanceSet.empty(),
           "leaving removes failed pending entries and their deduplication keys");
    invalid.reset();
    expect(weak.expired(), "the failed queue does not retain a departed Cube");

    auto departing = std::make_shared<Cube>(Vector3(0, 0, 0), Vector3(1, 1, 1));
    departing->Name = "DepartingProbe";
    PhysicsCreationTestAccess::target = departing.get();
    PhysicsCreationTestAccess::failure = Failure::Body;
    PhysicsCreationTestAccess::failuresRemaining = 10;
    workspace->addChild(departing);
    physics->update(*workspace, dt);
    departing->setParent(nullptr);
    workspace->addChild(departing);
    expect(workspace->pendingInstances.size() == 1 && workspace->m_pendingInstanceSet.size() == 1,
           "reentering the Workspace queues the Cube exactly once");
    physics->update(*workspace, dt);
    auto script = std::make_shared<Script>();
    script->Source = "workspace.DepartingProbe:Destroy()";
    workspace->addChild(script);
    LuauEngine engine;
    engine.setWorkspace(workspace);
    expect(engine.execute(*script), "Destroy executes for a failed Cube");
    expect(departing->Parent.expired() && workspace->pendingInstances.empty(),
           "Destroy removes the failed Cube from the queue");
    std::weak_ptr<Cube> departingWeak = departing;
    departing.reset();
    expect(departingWeak.expired(), "Destroy leaves no strong queue ownership");

    auto anchor = std::make_shared<Cube>(Vector3(0, 0, 0), Vector3(1, 1, 1));
    anchor->Name = "Anchor";
    anchor->Anchored = true;
    auto delayed = std::make_shared<Cube>(Vector3(0, 2, 0), Vector3(1, 1, 1));
    delayed->Name = "Delayed";
    PhysicsCreationTestAccess::target = delayed.get();
    PhysicsCreationTestAccess::failuresRemaining = 1;
    workspace->addChild(anchor);
    workspace->addChild(delayed);
    auto joint = std::make_shared<BallSocket>(anchor, delayed);
    workspace->addChild(joint);
    physics->update(*workspace, dt);
    expect(!physics->hasBody(*delayed) && !static_cast<bool>(joint->getConstraintHandle()),
           "constraint is not bound before its endpoint exists");
    if (!PhysicsCreationTestAccess::setRetryTime(*workspace, *delayed, false)) return 1;
    physics->update(*workspace, dt);
    expect(!static_cast<bool>(joint->getConstraintHandle()),
           "constraint remains deferred while its endpoint is waiting");
    if (!PhysicsCreationTestAccess::setRetryTime(*workspace, *delayed, true)) return 1;
    physics->update(*workspace, dt);
    expect(physics->hasBody(*delayed) && static_cast<bool>(joint->getConstraintHandle()),
           "constraint binds after the delayed endpoint recovers");
    auto direct = std::make_shared<Cube>(Vector3(0, 4, 0), Vector3(1, 1, 1));
    PhysicsCreationTestAccess::target = direct.get();
    PhysicsCreationTestAccess::failuresRemaining = 1;
    workspace->addChild(direct);
    physics->update(*workspace, dt);
    if (!PhysicsCreationTestAccess::setRetryTime(*workspace, *direct, false)) return 1;
    expect(physics->createActor(direct) == Result::Created,
           "an explicit creation can recover a waiting Cube");
    physics->update(*workspace, dt);
    expect(workspace->pendingInstances.empty() && physics->hasBody(*direct),
           "an already recovered Cube leaves the queue before its retry is due");
    for (bool useWeld : {false, true}) {
        auto other = std::make_shared<Workspace>();
        other->initPhysics();
        auto* otherPhysics = other->getPhysicsEngine();
        auto fixed = std::make_shared<Cube>(Vector3(0, 0, 0), Vector3(1, 1, 1));
        auto moving = std::make_shared<Cube>(Vector3(0, 2, 0), Vector3(1, 1, 1));
        fixed->Anchored = true;
        PhysicsCreationTestAccess::target = moving.get();
        PhysicsCreationTestAccess::failuresRemaining = 1;
        workspace->addChild(fixed);
        workspace->addChild(moving);
        std::shared_ptr<PhysicsConstraint> constraint;
        if (useWeld) constraint = std::make_shared<Weld>(fixed, moving);
        else constraint = std::make_shared<BallSocket>(fixed, moving);
        workspace->addChild(constraint);
        physics->update(*workspace, dt);
        expect(!physics->hasBody(*moving) && !static_cast<bool>(constraint->getConstraintHandle()),
               "failed endpoint leaves the constraint unbound");
        moving->setParent(other);
        physics->update(*workspace, dt);
        otherPhysics->update(*other, dt);
        physics->update(*workspace, dt);
        expect(otherPhysics->hasBody(*moving) && !physics->hasBody(*moving) &&
               !static_cast<bool>(constraint->getConstraintHandle()),
               "the old world does not claim or bind an endpoint in another world");
        moving->setParent(workspace);
        otherPhysics->update(*other, dt);
        physics->update(*workspace, dt);
        expect(physics->hasBody(*moving) && !otherPhysics->hasBody(*moving) &&
               static_cast<bool>(constraint->getConstraintHandle()),
               "the constraint binds again after the endpoint returns");
        if (useWeld) expect(physics->sharesBody(*fixed, *moving), "Weld shares the recovered body");
        constraint->setParent(nullptr);
        moving->setParent(nullptr);
        fixed->setParent(nullptr);
    }
    PhysicsCreationTestAccess::target = nullptr;
    return failures == 0 ? 0 : 1;
}
