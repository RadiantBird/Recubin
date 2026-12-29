#pragma once

#include <include/Core/IPhysicsBackend.hpp>
#include <functional>
#include <memory>
#include <cstdint>
#include <unordered_map>
#include <unordered_set>

class Attachment;
class System;
class TerrainStreamer;

class Physics {
private:
    friend class Box3DPhysicsBackend;
    friend class PhysicsCreationTestAccess;
    static bool isValidCubeDescriptor(const BaseCube& cube);
    friend class TerrainStreamer;
    static PhysicsBackendType s_requestedBackend;

    std::unique_ptr<IPhysicsBackend> m_backend;
    std::shared_ptr<void> m_lifetimeToken = std::make_shared<char>();
    std::weak_ptr<void> getLifetimeToken() const;
    PhysicsBackendType m_backendType = PhysicsBackendType::PhysX;

public:
    // update()中の各固定stepの直前に呼ぶ外部処理(dtは固定step)
    using PreStepCallback = std::function<void(Physics& physics, float dt)>;

private:
    struct PreStepCallbackEntry {
        std::weak_ptr<void> owner;
        PreStepCallback callback;
    };
    std::vector<PreStepCallbackEntry> m_preStepCallbacks;
    bool m_available = false;
    std::uint64_t m_syncedCollisionGroupRevision = 0;
    double m_wavePhaseOffsetTicks = 0.0;
    double m_wavePhaseTargetOffsetTicks = 0.0;
    bool m_hasWavePhaseTarget = false;

    struct ConstraintBindingSnapshot {
        std::weak_ptr<Instance> constraint;
        BaseCube* cube0 = nullptr;
        BaseCube* cube1 = nullptr;
        PhysicsBodyHandle body0;
        PhysicsBodyHandle body1;
        Attachment* attachment0 = nullptr;
        Attachment* attachment1 = nullptr;
        CFrame localFrame0;
        CFrame localFrame1;
        Vector3 axis;
    };
    std::unordered_map<Instance*, ConstraintBindingSnapshot> m_constraintBindings;
    std::unordered_set<Instance*> m_crossWorkspaceWarnings;
    std::unordered_set<Instance*> m_invalidBindingWarnings;

    void advanceWavePhaseCorrection(std::uint64_t simulatedSteps);
    bool ownsBody(const BaseCube& cube) const;
    void reconcileConstraints(Workspace& workspace);

public:
    static std::function<void(BaseCube*, BaseCube*)> s_contactCallback;
    static std::function<void(BaseCube*, BaseCube*)> s_touchCallback;
    static std::function<void(BaseCube*, BaseCube*)> s_touchEndCallback;

    Physics();
    // Allows a test to fail selected native joint creations in one world.
    explicit Physics(std::function<bool(const Instance&)> failJointCreation);
    ~Physics();

    static bool configureBackendFromCommandLine(int argc, char* argv[]);

    void init();
    bool isAvailable() const;
    PhysicsBackendType getBackendType() const;
    std::uint64_t getSimulationTick() const;
    float getAccumulatorAlpha() const;
    float getWaveTime() const;
    double getWavePhaseTicks() const;
    void getSynchronizedSimulationClock(
        std::uint32_t& tick, float& alpha) const;
    void synchronizeSimulationClock(
        std::uint32_t authoritativeTick, float authoritativeAlpha);
    void resetSimulationClockSynchronization();
    void makeSimulationClockAuthoritative();

    void update(Workspace& workspace, float dt);
    // 固定stepの直前に呼ぶ処理を登録する。ownerが破棄されたら自動で外れる
    // (登録側はPhysicsより先に消えてもよく、解除を呼ぶ必要はない)
    void addPreStepCallback(std::weak_ptr<void> owner, PreStepCallback callback);
    void stepOnce(float dt);
    void syncAllCubes();
    void moveWeldAssembly(const std::shared_ptr<BaseCube>& member, const CFrame& worldCFrame);

    PhysicsActorCreationResult createActor(const std::shared_ptr<BaseCube>& cube);
    void recreateActor(const std::shared_ptr<BaseCube>& cube);
    void removeCube(const std::shared_ptr<BaseCube>& cube);
    void onCubeDestroyed(BaseCube& cube);
    void clearCubes();

    bool hasBody(const BaseCube& cube) const;
    bool sharesBody(const BaseCube& first, const BaseCube& second) const;
    PhysicsBodyHandle getBodyHandle(const BaseCube& cube) const;
    // Public transform API: all CFrames are member world poses. Backend body
    // origin access remains an implementation detail of the facade.
    CFrame getMemberWorldCFrame(const BaseCube& cube) const;
    void setMemberWorldCFrame(BaseCube& cube, const CFrame& worldCFrame);
    // Anchored(キネマティック)ボディを、memberがworldCFrameになるよう次の固定stepで動かす。
    // Weld compoundでもnative bodyごと動く。compoundでは1ボディにつき1回だけ呼ぶこと。
    bool setMemberKinematicTarget(BaseCube& cube, const CFrame& worldCFrame,
                                  float durationSeconds = 1.0f / 60.0f);
    bool applyForceAtPoint(BaseCube& cube, const Vector3& force,
                           const Vector3& worldPoint);
    Vector3 getLinearVelocity(const BaseCube& cube) const;
    Vector3 getAngularVelocity(const BaseCube& cube) const;
    float consumeContactImpact(const BaseCube& cube) const;
    std::optional<float> getBodyMass(const BaseCube& cube) const;
    std::optional<float> getPointInverseMass(
        const BaseCube& cube, const Vector3& worldPoint,
        const Vector3& direction) const;
    void setLinearVelocity(BaseCube& cube, const Vector3& velocity);
    void setAngularVelocity(BaseCube& cube, const Vector3& velocity);
    void setGravityEnabled(BaseCube& cube, bool enabled);
    void applyLockFlags(BaseCube& cube);
    void refreshCollisionFilter(BaseCube& cube);
    void syncCollisionGroups(const System& system);
    std::size_t getTouchSensorShapeCount() const;
    bool isTouchActive(const BaseCube& first, const BaseCube& second) const;
    bool hasSupportContact(const BaseCube& rider, const BaseCube& support) const;
    bool isSupportedFromBelow(const BaseCube& cube,
                              const Instance* excludeRoot = nullptr) const;
    void syncCube(BaseCube& cube);

    void enqueueResize(const std::shared_ptr<BaseCube>& cube);
    void enqueueSetRotation(const std::shared_ptr<BaseCube>& cube, Quaternion rotation);

    void createRope(const std::shared_ptr<Rope>& rope);
    void createRod(const std::shared_ptr<Rod>& rod);
    void createSpring(const std::shared_ptr<Spring>& spring);
    void createPrismatic(const std::shared_ptr<PrismaticConstraint>& prismatic);
    void createWeld(const std::shared_ptr<Weld>& weld, Workspace& workspace);
    void createMotor(const std::shared_ptr<Motor>& motor);
    void createMotor6D(const std::shared_ptr<Motor6D>& motor);
    void createGyro(const std::shared_ptr<Gyro>& gyro);
    void createBallSocket(const std::shared_ptr<BallSocket>& ballSocket);
    void createNoCollision(const std::shared_ptr<NoCollision>& noCollision);
    void removeConstraint(const std::shared_ptr<Instance>& constraint);
    void updateConstraint(const std::shared_ptr<Instance>& constraint);

    bool raycast(
        const Vector3& origin,
        const Vector3& direction,
        float maxDistance,
        RaycastHit& hitResult,
        const Instance* excludeRoot = nullptr
    );
    // Excludes every listed Instance and its descendants.  This overload is
    // intentionally implemented by the facade so existing physics backends
    // retain their single-root query interface.
    bool raycast(
        const Vector3& origin,
        const Vector3& direction,
        float maxDistance,
        RaycastHit& hitResult,
        const std::vector<const Instance*>& excludeRoots
    );

    bool shapeCastBox(
        const CFrame& startFrame,
        const Vector3& size,
        const Vector3& direction,
        float maxDistance,
        ShapeCastHit& hitResult,
        const Instance* excludeRoot = nullptr,
        float minimumNormalY = 0.0f
    );
    
    BaseCube* findOverlapping(const BaseCube& cube, const std::string& className,
                              float margin = 0.0f) const;

    void setGravity(const Vector3& gravity);
    Vector3 getGravity() const;

    PhysicsTerrainHandle createTerrain(const PhysicsTerrainDescriptor& descriptor);
    std::optional<PhysicsTerrainHandle> replaceTerrain(
        PhysicsTerrainHandle oldHandle,
        const PhysicsTerrainDescriptor& descriptor);
    void destroyTerrain(PhysicsTerrainHandle handle);
};
