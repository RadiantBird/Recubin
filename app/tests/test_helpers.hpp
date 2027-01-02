#pragma once

#include "tests/test_preamble.hpp"

struct ReplicationTestAccess {
    static bool spawnRemoteAvatar(ReplicationManager& replication, PeerId id) {
        replication.spawnRemoteAvatar(id);
        return replication.m_remoteAvatars.contains(id);
    }

    static void setLatestPose(
        ReplicationManager& replication, PeerId id, const CFrame& pose) {
        replication.m_latestPoses[id] = pose;
    }

    static void applyAvatarPoses(ReplicationManager& replication, float dt) {
        replication.applyAvatarPoses(dt);
    }

    static void addClientObject(
        ReplicationManager& replication, std::uint32_t netId, const std::shared_ptr<BaseCube>& cube) {
        replication.m_clientObjects[netId].cube = cube;
    }

    static void clientStoreWorldTransforms(
        ReplicationManager& replication, const std::vector<std::uint8_t>& payload) {
        replication.clientStoreWorldTransforms(payload.data(), payload.size());
    }

    static bool clientObjectHasTarget(ReplicationManager& replication, std::uint32_t netId) {
        auto it = replication.m_clientObjects.find(netId);
        return it != replication.m_clientObjects.end() && it->second.hasTarget;
    }

    static Vector3 clientObjectTarget(ReplicationManager& replication, std::uint32_t netId) {
        auto it = replication.m_clientObjects.find(netId);
        return it == replication.m_clientObjects.end() ? Vector3{} : it->second.target.Position;
    }

    static std::size_t latestPoseCount(ReplicationManager& replication) {
        return replication.m_latestPoses.size();
    }

    static std::shared_ptr<Model> model(
        ReplicationManager& replication, PeerId id) {
        auto it = replication.m_remoteAvatars.find(id);
        return it == replication.m_remoteAvatars.end() ? nullptr : it->second.model;
    }

    static std::shared_ptr<User> identity(
        ReplicationManager& replication, PeerId id) {
        auto it = replication.m_remoteAvatars.find(id);
        return it == replication.m_remoteAvatars.end() ? nullptr : it->second.identity;
    }

    static bool hasPendingPhysicsRegistration(
        ReplicationManager& replication, PeerId id) {
        auto it = replication.m_remoteAvatars.find(id);
        return it != replication.m_remoteAvatars.end() &&
            replication.hasPendingPhysicsRegistration(it->second);
    }

    static std::shared_ptr<Humanoid> humanoid(
        ReplicationManager& replication, PeerId id) {
        auto it = replication.m_remoteAvatars.find(id);
        return it == replication.m_remoteAvatars.end() ? nullptr : it->second.humanoid;
    }

    static bool isPhysicsProxy(ReplicationManager& replication, PeerId id) {
        auto it = replication.m_remoteAvatars.find(id);
        return it != replication.m_remoteAvatars.end() && it->second.isPhysicsProxy;
    }

    static void hostReceiveAvatarState(
        ReplicationManager& replication, PeerId id, const std::vector<std::uint8_t>& payload) {
        replication.hostReceiveAvatarState(id, payload.data(), payload.size());
    }

    static void hostReceiveOwnedTransforms(
        ReplicationManager& replication, PeerId id, const std::vector<std::uint8_t>& payload) {
        replication.hostReceiveOwnedTransforms(id, payload.data(), payload.size());
    }

    // update()のHost側と同じく、各Clientの時計を進める
    static void hostAdvanceClocks(ReplicationManager& replication, float dt) {
        for (auto& [id, clock] : replication.m_peerClocks) {
            (void)id;
            clock.advance(dt, replication.interpolationDelayTicks());
        }
    }

    static void hostUpdateOwnership(ReplicationManager& replication) {
        replication.hostUpdateOwnership();
    }

    static PeerId hostObjectOwner(ReplicationManager& replication, const BaseCube& cube) {
        for (const auto& [netId, obj] : replication.m_hostObjects) {
            (void)netId;
            if (obj.cube.lock().get() == &cube) return obj.owner;
        }
        return 0;
    }

    static std::uint32_t hostNetId(ReplicationManager& replication, const BaseCube& cube) {
        for (const auto& [netId, obj] : replication.m_hostObjects) {
            if (obj.cube.lock().get() == &cube) return netId;
        }
        return 0;
    }

    static std::size_t ownedMotorCount(ReplicationManager& replication) {
        return replication.m_ownedMotors.size();
    }

    static void collectMechanism(ReplicationManager& replication, const std::shared_ptr<Seat>& seat,
                                 std::vector<std::uint32_t>& netIds, std::vector<std::shared_ptr<Motor>>& motors) {
        replication.collectMechanism(seat, netIds, motors);
    }

    static void clientApplyOwnership(ReplicationManager& replication, const std::vector<std::uint8_t>& payload) {
        replication.clientApplyOwnership(payload.data(), payload.size());
    }

    static bool clientObjectOwned(ReplicationManager& replication, std::uint32_t netId) {
        auto it = replication.m_clientObjects.find(netId);
        return it != replication.m_clientObjects.end() && it->second.owned;
    }

    static void clientApplyJointDrive(ReplicationManager& replication, const std::vector<std::uint8_t>& payload) {
        replication.clientApplyJointDrive(payload.data(), payload.size());
    }

    static CFrame latestPose(ReplicationManager& replication, PeerId id) {
        auto it = replication.m_latestPoses.find(id);
        return it == replication.m_latestPoses.end() ? CFrame() : it->second;
    }

    static void hostSimulateAvatars(
        ReplicationManager& replication, float dt, Physics* physics) {
        replication.hostSimulateAvatars(dt, physics);
    }

    static void translateCharacter(ReplicationManager& replication, Instance& character,
                                   const Vector3& offset, const Vector3& velocityDelta) {
        replication.translateCharacter(character, offset, velocityDelta);
    }

    static void hostRescanWorld(ReplicationManager& replication) {
        replication.hostRescanWorld();
    }

    static std::vector<std::uint8_t> encodeWorldMapping(ReplicationManager& replication) {
        return replication.encodeWorldMapping();
    }

    static void clientApplyWorldMapping(
        ReplicationManager& replication, const std::vector<std::uint8_t>& payload) {
        if (payload.empty()) return;
        replication.clientApplyWorldMapping(payload.data() + 1, payload.size() - 1);
    }

    static bool clientHasObject(ReplicationManager& replication, std::uint32_t netId) {
        return replication.m_clientObjects.contains(netId);
    }

    static void ensurePreStepCallback(ReplicationManager& replication) {
        replication.ensurePreStepCallback();
    }

    static void clientAdvanceRenderClock(ReplicationManager& replication, float dt) {
        replication.clientAdvanceRenderClock(dt);
    }

    static bool sampleSnapshots(std::deque<TimedPose>& snapshots, double tick, CFrame& out) {
        return ReplicationManager::sampleSnapshots(snapshots, tick, out);
    }

    static void applyLocalSeatPath(ReplicationManager& replication, const std::string& path) {
        replication.applyLocalSeatPath(path);
    }

    static void clientApplyWorldSmoothing(ReplicationManager& replication, float dt) {
        replication.clientApplyWorldSmoothing(dt);
    }

    static void hostSendWorldTransforms(ReplicationManager& replication) {
        replication.hostSendWorldTransforms(true);
    }

    static std::vector<CFrame> hostLastSentTransforms(ReplicationManager& replication) {
        std::vector<CFrame> result;
        for (const auto& [id, object] : replication.m_hostObjects) {
            (void)id;
            if (object.hasSent) result.push_back(object.lastSent);
        }
        return result;
    }
};

class FrameRateTestInputBackend final : public IInputBackend {
public:
    std::unordered_set<KeyCode> pressedKeys;
    std::unordered_set<MouseButton> pressedMouseButtons;
    double scrollDelta = 0.0;
    double cursorX = 0.0, cursorY = 0.0;
    double relativeX = 0.0, relativeY = 0.0;
    bool relativeMouseInput = false;
    int cursorWarpCount = 0;
    std::vector<std::pair<double, double>> cursorWarps;
    std::vector<bool> cursorWarpCaptured;
    bool mouseCaptured = false;
    std::vector<std::uint8_t> customCursorRgba;
    int customCursorWidth = 0, customCursorHeight = 0;
    int customCursorHotspotX = 0, customCursorHotspotY = 0;
    std::uint64_t customCursorRevision = 0;
    bool customCursorApplied = false;

    bool isKeyDown(KeyCode key) const override { return pressedKeys.contains(key); }
    bool isMouseButtonDown(MouseButton button) const override {
        return pressedMouseButtons.contains(button);
    }
    void getCursorPos(double& x, double& y) const override { x = cursorX; y = cursorY; }
    void setCursorPos(double x, double y) override {
        cursorX = x;
        cursorY = y;
        ++cursorWarpCount;
        cursorWarps.emplace_back(x, y);
        cursorWarpCaptured.push_back(mouseCaptured);
    }
    void setMouseCaptured(bool captured) override { mouseCaptured = captured; }
    bool setCustomCursor(const CursorImageData& image) override {
        customCursorRgba = image.rgba;
        customCursorWidth = image.width;
        customCursorHeight = image.height;
        customCursorHotspotX = image.hotspotX;
        customCursorHotspotY = image.hotspotY;
        customCursorRevision = image.revision;
        customCursorApplied = image.isValid();
        return customCursorApplied;
    }
    double consumeScrollDelta() override {
        const double result = scrollDelta;
        scrollDelta = 0.0;
        return result;
    }
    bool consumeRelativeMouseDelta(double& x, double& y) override {
        x = relativeX;
        y = relativeY;
        relativeX = 0.0;
        relativeY = 0.0;
        return relativeMouseInput;
    }
    bool usesRelativeMouseInput() const override { return relativeMouseInput; }
};


const char* findSceneArgument(int argc, char* argv[], int startIndex);
float positionDistance(const Vector3& a, const Vector3& b);
bool near(float a, float b, float epsilon = 0.001f);
bool sameCFrame(const CFrame& a, const CFrame& b);
const char* physicsBackendName(PhysicsBackendType type);
float vectorLength(const Vector3& value);
bool finiteVector(const Vector3& value);
bool finiteCFrame(const CFrame& value);
std::shared_ptr<BaseCube> addMigrationCube(
    const std::shared_ptr<Workspace>& workspace,
    const std::string& name,
    const Vector3& position,
    const Vector3& size,
    bool anchored = false);
float quaternionDotMagnitude(const Quaternion& a, const Quaternion& b);

extern std::string g_testExecutablePath;
