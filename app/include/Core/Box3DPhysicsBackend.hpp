#pragma once

#include <include/Core/IPhysicsBackend.hpp>
#include <include/Instances/BaseCube.hpp>
#include <box3d/box3d.h>
#include <memory>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <functional>
#include <chrono>

class Physics;
class Force;
class LiquidCube;
class Attachment;

class Box3DPhysicsBackend final : public IPhysicsBackend {
private:
    friend class PhysicsCreationTestAccess;
    // Native creation functions are replaceable per world for failure-path tests.
    decltype(&b3CreateBody) m_createBody = &b3CreateBody;
    decltype(&b3CreateTransformedHullShape) m_createHullShape =
        &b3CreateTransformedHullShape;
    struct BodyEntry {
        std::weak_ptr<BaseCube> cube;
        BaseCube* cubeRaw = nullptr;
        b3BodyId bodyId = b3_nullBodyId;
        // Updated when an assembly is rebuilt. Bulk synchronization must not
        // rediscover this by scanning every BodyEntry for every cube.
        bool sharesBody = false;
        CFrame synchronizedWorldCFrame;
        bool hasSynchronizedWorldCFrame = false;
        // 前回の同期時に起きていたか。眠りに入ったステップの最終姿勢も同期するため、
        // 眠っていても「前回起きていた」なら1回は同期する。
        bool awakeAtLastSync = true;
    };

    // syncAllCubesの作業用(フレーム間で容量を使い回す)。1=そのボディは同期が必要。
    std::vector<std::uint8_t> m_syncNeeded;

    struct ConstraintEntry {
        std::weak_ptr<Instance> constraint;
        PhysicsConstraintHandle handle;
        b3JointId jointId = b3_nullJointId;
        b3BodyId auxiliaryBodyId = b3_nullBodyId;
        // ServoのMotor。固定ステップごとに目標角度へ向けたモーター速度を更新する
        bool servo = false;
    };

    struct NoCollisionEntry {
        std::weak_ptr<Instance> constraint;
        std::weak_ptr<BaseCube> cube0;
        std::weak_ptr<BaseCube> cube1;
        PhysicsConstraintHandle handle;
    };

    struct TerrainEntry {
        PhysicsTerrainHandle handle;
        b3BodyId bodyId = b3_nullBodyId;
        b3ShapeId shapeId = b3_nullShapeId;
        b3CompoundData* compound = nullptr;
        std::vector<b3MeshData*> meshes;
        std::vector<b3HullData*> hulls;
    };

    struct BuoyancyProxy {
        PhysicsShape shape = PhysicsShape::Box;
        Vector3 size;
        std::vector<Vector3> vertices;
        std::vector<std::vector<int>> faces;
        float volumeCorrection = 1.0f;
        float normalizedVolume = 0.0f;
        Vector3 normalizedCentroid;
    };

    enum class ShapeFailureReason {
        NoFiniteConvexVertices,
        NativeShapeCreation,
    };

    struct SafeHullResult {
        b3HullData* hull = nullptr;
        bool usedBoundsFallback = false;
    };

    struct YawForceDiagnostic {
        const BaseCube* owner = nullptr;
        const Force* force = nullptr;
        b3BodyId bodyId = b3_nullBodyId;
        float preStepAngularVelocityY = 0.0f;
        float postStepAngularVelocityY = 0.0f;
    };

    // RelativeToを解決済み(ワールド軸)の加算Force
    struct ResolvedForce {
        const Force* force = nullptr;
        Vector3 worldValue;
    };

    struct ForceBodyState {
        b3BodyId bodyId = b3_nullBodyId;
        bool gravityEnabled = true;
        bool maintainLinear = false;
        bool maintainAngular = false;
        Vector3 linearTarget;  // ワールド軸
        Vector3 angularTarget; // ワールド軸
        Vector3 angularAxisMask = {1.0f, 1.0f, 1.0f};
        // AxisMaskの軸系(World指定時は単位クォータニオン)
        Quaternion angularMaskFrame;
        std::vector<ResolvedForce> additiveForces;
        std::vector<std::size_t> yawForceDiagnosticIndices;
    };

    using CubePair = std::pair<const BaseCube*, const BaseCube*>;

    Physics* m_facade = nullptr;
    b3WorldId m_worldId = b3_nullWorldId;
    float m_accumulator = 0.0f;
    int m_subSteps; // 1stepあたりのソルバーのサブステップ数。update()でWorkspace.PhysicsSubstepsから取る
    bool m_safetyBreakActive = false;
    std::uint64_t m_nextLogicalConstraintHandle = 1;
    std::vector<BodyEntry> m_bodies;
    // 所属Workspaceの確認(staleScan)は、ツリーが変化したときだけ行う。
    const Workspace* m_updateWorkspace = nullptr; // update()実行中のみ非null
    const Workspace* m_staleScanWorkspace = nullptr;
    std::uint64_t m_staleScanTreeRevision = 0;
    // Rebuilt once before a fixed step and reused after the solver. The
    // previous implementation rediscovered each shared body by scanning all
    // BodyEntry values for every body.
    std::vector<ForceBodyState> m_forceBodyStates;
    std::vector<ConstraintEntry> m_constraints;
    struct JointInputs {
        const BaseCube* cube0 = nullptr;
        const BaseCube* cube1 = nullptr;
        std::uint64_t body0 = 0;
        std::uint64_t body1 = 0;
        const Attachment* attachment0 = nullptr;
        const Attachment* attachment1 = nullptr;
        CFrame frame0;
        CFrame frame1;
        std::vector<std::uint32_t> settings;
    };
    struct JointFailure {
        std::weak_ptr<Instance> constraint;
        JointInputs inputs;
        unsigned int consecutiveFailures = 0;
        std::chrono::steady_clock::time_point retryAfter;
    };
    std::unordered_map<Instance*, JointFailure> m_jointFailures;
    std::function<bool(const Instance&)> m_failJointCreation;
    std::vector<YawForceDiagnostic> m_yawForceDiagnostics;
    std::vector<NoCollisionEntry> m_noCollisionEntries;
    bool m_batchCreatingConstraints = false;
    std::shared_ptr<const std::set<CubePair>> m_noCollisionSnapshot;
    std::shared_ptr<const CollisionGroupSnapshot> m_collisionGroupSnapshot;
    std::vector<TerrainEntry> m_terrains;
    std::unordered_map<const BaseCube*, BuoyancyProxy> m_buoyancyProxyCache;
    // LiquidCube references are maintained when physics bodies are created
    // and removed. The buoyancy hot path must not rediscover liquids by
    // scanning every BodyEntry for every dynamic body.
    std::vector<std::weak_ptr<LiquidCube>> m_liquids;
    // Reused by the mesh-capable narrow phase. Its capacity grows to the
    // largest proxy encountered, but there is no fixed vertex limit.
    std::vector<Vector3> m_buoyancyNormalizedVerticesScratch;
    std::set<const BaseCube*> m_boundsFallbackWarnings;
    std::unordered_map<const BaseCube*, std::set<ShapeFailureReason>>
        m_shapeFailureWarnings;
    std::unordered_map<const BaseCube*, std::weak_ptr<BaseCube>> m_shapeLogOwners;
    std::unordered_map<const BaseCube*, PhysicsActorCreationResult> m_actorFailures;
    // setGravityEnabled() の論理状態。MaintainVelocity による一時抑止を
    // 解除した際、明示的に無効化された重力を誤って有効化しないため保持する。
    std::unordered_map<const BaseCube*, bool> m_gravityEnabled;
    std::unordered_map<const BaseCube*, float> m_contactImpacts;
    struct PendingKinematicTarget {
        b3BodyId body;
        CFrame worldCFrame;
        float remainingSeconds;
    };
    std::unordered_map<std::uint64_t, PendingKinematicTarget>
        m_pendingKinematicTargets;
    // native callback 中はInstanceへ触れず、shape userDataの値だけを積む。
    std::vector<std::pair<const void*, const void*>> m_pendingContacts;
    std::vector<std::pair<const void*, const void*>> m_pendingTouches;
    std::vector<std::pair<const void*, const void*>> m_pendingTouchEnds;
    std::set<CubePair> m_activeTouches;
    struct TouchPairRecord {
        b3ShapeId sensorShapeId = b3_nullShapeId;
        b3ShapeId visitorShapeId = b3_nullShapeId;
        CubePair cubes{};
    };
    std::vector<TouchPairRecord> m_touchPairRecords;
    std::unordered_set<std::string> m_gyroErrorKeys;

    static bool customFilter(
        b3ShapeId shapeIdA, b3ShapeId shapeIdB, void* context);
    bool isBallSocketManagedBody(b3BodyId bodyId) const;
    bool isBallSocketCollisionPair(
        b3BodyId bodyA, b3BodyId bodyB) const;

    b3BodyId bodyId(const BaseCube& cube) const;
    void syncCubeWithBodyState(
        BaseCube& cube,
        BodyEntry& entry);
    static SafeHullResult createSafeHull(
        const std::vector<Vector3>& source, const Vector3& scale);
    void reportBoundsFallback(const std::shared_ptr<BaseCube>& cube);
    void reportShapeFailure(
        const std::shared_ptr<BaseCube>& cube, ShapeFailureReason reason);
    void recordShapeSuccess(const std::shared_ptr<BaseCube>& cube, bool normalHull);
    void reportActorFailure(const std::shared_ptr<BaseCube>& cube,
                            PhysicsActorCreationResult result);
    void clearActorFailure(const BaseCube* cube);
    void clearShapeLogState(const BaseCube* cube);
    void assignBody(BaseCube& cube, b3BodyId bodyId, const CFrame& localOffset);
    b3ShapeId createCubeShape(
        b3BodyId bodyId, const std::shared_ptr<BaseCube>& cube,
        const CFrame& localFrame, bool sensor = false);
    void destroyUniqueBodies();
    void rebuildNoCollisionSnapshot();
    void processContactEvents();
    void dispatchContactEvents();
    void forgetTouchSensor(b3ShapeId sensorShapeId);
    std::shared_ptr<BaseCube> resolveContactIdentity(const void* identity) const;
    void applyBuoyancy();
    bool hasEnabledForce(bool maintainVelocityOnly) const;
    void applyForces();
    void applyMaintainedVelocities();
    void applyServoMotors();
    void applyGyroForces();
    void reportGyroErrorOnce(
        const std::string& key,
        const std::string& message);
    const BuoyancyProxy* getBuoyancyProxy(const BaseCube& cube);
    void removeExpiredEntries();
    void rebuildAssembly(const std::vector<std::shared_ptr<BaseCube>>& assembly);
    void recreateConstraintsFor(const std::set<BaseCube*>& cubes);
    PhysicsConstraintHandle allocateLogicalConstraintHandle();
    ConstraintEntry* findConstraint(const std::shared_ptr<Instance>& constraint);
    JointInputs jointInputs(const std::shared_ptr<Instance>& constraint) const;
    b3JointId createNativeJoint(const std::shared_ptr<Instance>& constraint,
                                const std::function<b3JointId()>& create);
    void clearConstraintHandle(Instance& constraint);
    void createPendingConstraints(Workspace& workspace);
    static CubePair normalizePair(const BaseCube* first, const BaseCube* second);

public:
    explicit Box3DPhysicsBackend(Physics* facade,
        std::function<bool(const Instance&)> failJointCreation = {});
    ~Box3DPhysicsBackend() override;

    bool init() override;
    bool isAvailable() const override;
    bool constraintCreationBlocked(const std::shared_ptr<Instance>& constraint) override;
    PhysicsBackendType getType() const override;

    void update(Workspace& workspace, float dt) override;
    void stepOnce(float dt) override;
    void advanceKinematicTargets() override;
    void syncAllCubes() override;
    void moveWeldAssembly(
        const std::shared_ptr<BaseCube>& member, const CFrame& worldCFrame) override;

    PhysicsActorCreationResult createActor(const std::shared_ptr<BaseCube>& cube) override;
    void recreateActor(const std::shared_ptr<BaseCube>& cube) override;
    void removeCube(const std::shared_ptr<BaseCube>& cube) override;
    void onCubeDestroyed(BaseCube& cube) override;
    void clearCubes() override;

    bool hasBody(const BaseCube& cube) const override;
    bool sharesBody(const BaseCube& first, const BaseCube& second) const override;
    CFrame getBodyWorldCFrame(const BaseCube& cube) const override;
    void setBodyWorldCFrame(BaseCube& cube, const CFrame& worldCFrame) override;
    bool setBodyKinematicTarget(BaseCube& cube, const CFrame& worldCFrame,
                                float durationSeconds = 1.0f / 60.0f) override;
    bool applyForceAtPoint(BaseCube& cube, const Vector3& force,
                           const Vector3& worldPoint) override;
    Vector3 getLinearVelocity(const BaseCube& cube) const override;
    Vector3 getAngularVelocity(const BaseCube& cube) const override;
    float consumeContactImpact(const BaseCube& cube) override;
    std::optional<float> getBodyMass(const BaseCube& cube) const override;
    std::optional<float> getPointInverseMass(
        const BaseCube& cube, const Vector3& worldPoint,
        const Vector3& direction) const override;
    void setLinearVelocity(BaseCube& cube, const Vector3& velocity) override;
    void setAngularVelocity(BaseCube& cube, const Vector3& velocity) override;
    void setGravityEnabled(BaseCube& cube, bool enabled) override;
    void applyLockFlags(BaseCube& cube) override;
    void refreshCollisionFilter(BaseCube& cube) override;
    void setCollisionGroupSnapshot(
        std::shared_ptr<const CollisionGroupSnapshot> snapshot) override;
    void refreshAllCollisionFilters() override;
    std::size_t getTouchSensorShapeCount() const override;
    bool isTouchActive(const BaseCube& first, const BaseCube& second) const override;
    bool hasSupportContact(const BaseCube& rider, const BaseCube& support) const override;
    bool isSupportedFromBelow(const BaseCube& cube,
                              const Instance* excludeRoot = nullptr) const override;
    void syncCube(BaseCube& cube) override;

    void enqueueResize(const std::shared_ptr<BaseCube>& cube) override;
    void enqueueSetRotation(
        const std::shared_ptr<BaseCube>& cube, Quaternion rotation) override;

    void createRope(const std::shared_ptr<Rope>& rope) override;
    void createRod(const std::shared_ptr<Rod>& rod) override;
    void createSpring(const std::shared_ptr<Spring>& spring) override;
    void createPrismatic(const std::shared_ptr<PrismaticConstraint>& prismatic) override;
    void createWeld(
        const std::shared_ptr<Weld>& weld, Workspace& workspace) override;
    void createMotor(const std::shared_ptr<Motor>& motor) override;
    void createMotor6D(const std::shared_ptr<Motor6D>& motor) override;
    void createGyro(const std::shared_ptr<Gyro>& gyro) override;
    void createBallSocket(const std::shared_ptr<BallSocket>& ballSocket) override;
    void createNoCollision(const std::shared_ptr<NoCollision>& noCollision) override;
    void removeConstraint(const std::shared_ptr<Instance>& constraint) override;
    void updateConstraint(const std::shared_ptr<Instance>& constraint) override;

    bool raycast(
        const Vector3& origin,
        const Vector3& direction,
        float maxDistance,
        RaycastHit& hitResult,
        const Instance* excludeRoot = nullptr
    ) override;
    bool raycastExcluding(
        const Vector3& origin,
        const Vector3& direction,
        float maxDistance,
        RaycastHit& hitResult,
        const std::vector<const Instance*>& excludeRoots
    ) override;
    bool shapeCastBox(
        const CFrame& startFrame,
        const Vector3& size,
        const Vector3& direction,
        float maxDistance,
        ShapeCastHit& hitResult,
        const Instance* excludeRoot = nullptr,
        float minimumNormalY = 0.0f
    ) override;
    BaseCube* findOverlapping(
        const BaseCube& cube, const std::string& className,
        float margin = 0.0f) const override;

    void setGravity(const Vector3& gravity) override;
    Vector3 getGravity() const override;

    PhysicsTerrainHandle createTerrain(
        const PhysicsTerrainDescriptor& descriptor) override;
    std::optional<PhysicsTerrainHandle> replaceTerrain(
        PhysicsTerrainHandle oldHandle,
        const PhysicsTerrainDescriptor& descriptor) override;
    void destroyTerrain(PhysicsTerrainHandle handle) override;
};
