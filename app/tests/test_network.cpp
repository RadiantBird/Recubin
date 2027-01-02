#include "tests/test_helpers.hpp"
#include "tests/test_api.hpp"

int runRemoteAvatarSpawnTransformRegression() {
    int failures = 0;
    auto expect = [&](bool condition, const char* message) {
        std::cout << "[RemoteAvatarSpawnTransform] "
                  << (condition ? "PASS: " : "FAIL: ") << message << '\n';
        if (!condition) ++failures;
    };
    auto cframeNear = [](const CFrame& first, const CFrame& second,
                         float tolerance = 0.003f) {
        const float dot = std::abs(
            first.Rotation.w * second.Rotation.w +
            first.Rotation.x * second.Rotation.x +
            first.Rotation.y * second.Rotation.y +
            first.Rotation.z * second.Rotation.z);
        return positionDistance(first.Position, second.Position) < tolerance &&
            std::abs(1.0f - dot) < tolerance;
    };

    auto system = std::make_shared<System>();
    auto workspace = std::make_shared<Workspace>();
    workspace->Name = "RemoteAvatarSpawnTransformWorkspace";
    auto users = std::make_shared<Users>();
    auto starter = std::make_shared<StarterCharacter>();
    CharacterRig::buildDefaultRigParts(starter);
    auto templateHead = std::dynamic_pointer_cast<BaseCube>(
        starter->children.at("Head"));
    auto templateHair = std::make_shared<Cube>(
        Vector3(), Vector3(1.4f, 0.4f, 1.4f));
    templateHair->Name = "Hair";
    templateHair->setCFrame(templateHead->getCFrame() * CFrame(
        Vector3(0.15f, 0.85f, -0.1f),
        Quaternion::fromEuler(Vector3(8.0f, -13.0f, 5.0f))));
    templateHair->Anchored = true;
    templateHair->CanCollide = false;
    starter->addChild(templateHair);
    auto templateHairWeld = std::make_shared<Weld>(templateHead, templateHair);
    templateHairWeld->Name = "HairWeld";
    starter->addChild(templateHairWeld);
    for (auto& [name, child] : starter->children) {
        (void)name;
        if (auto cube = std::dynamic_pointer_cast<BaseCube>(child))
            cube->Anchored = true;
    }
    system->addChild(workspace);
    system->addChild(users);
    system->addChild(starter);

    auto folderA = std::make_shared<Folder>();
    folderA->Name = "A";
    auto folderB = std::make_shared<Folder>();
    folderB->Name = "B";
    auto spawnA = std::make_shared<SpawnLocation>(Vector3(18, 3, -11));
    spawnA->setRotation(Quaternion::fromEuler(Vector3(19, -34, 12)));
    auto spawnB = std::make_shared<SpawnLocation>(Vector3(-23, 7, 9));
    spawnB->setRotation(Quaternion::fromEuler(Vector3(-21, 47, -16)));
    folderA->addChild(spawnA);
    folderB->addChild(spawnB);
    workspace->addChild(folderB);
    workspace->addChild(folderA);

    ReplicationManager replication(workspace, nullptr, system.get());
    const bool spawnedTwo =
        ReplicationTestAccess::spawnRemoteAvatar(replication, 2);
    const bool spawnedThree =
        ReplicationTestAccess::spawnRemoteAvatar(replication, 3);
    auto modelTwo = ReplicationTestAccess::model(replication, 2);
    auto modelThree = ReplicationTestAccess::model(replication, 3);
    auto identityTwo = ReplicationTestAccess::identity(replication, 2);
    auto identityThree = ReplicationTestAccess::identity(replication, 3);
    expect(spawnedTwo && spawnedThree && modelTwo && modelThree &&
               modelTwo != modelThree,
           "actual spawnRemoteAvatar path creates two independent avatar Models");
    if (!modelTwo || !modelThree) return 1;

    auto part = [](const std::shared_ptr<Model>& model, const char* name) {
        auto it = model->children.find(name);
        return it == model->children.end()
            ? std::shared_ptr<BaseCube>()
            : std::dynamic_pointer_cast<BaseCube>(it->second);
    };
    auto rootTwo = part(modelTwo, "Root");
    auto headTwo = part(modelTwo, "Head");
    auto torsoTwo = part(modelTwo, "Torso");
    auto hairTwo = part(modelTwo, "Hair");
    auto rootThree = part(modelThree, "Root");
    auto headThree = part(modelThree, "Head");
    auto hairThree = part(modelThree, "Hair");
    expect(rootTwo && headTwo && torsoTwo && hairTwo && rootThree &&
               headThree && hairThree,
           "spawned avatars contain standard body parts and cloned Weld accessory");
    if (!rootTwo || !headTwo || !torsoTwo || !hairTwo || !rootThree ||
        !headThree || !hairThree) return 1;

    // User::placeCharacterAtSpawnはRootをスポーン面からHipHeightの高さに置く。
    auto hipHeightOf = [](const std::shared_ptr<Model>& model) {
        auto it = model->children.find("Humanoid");
        auto humanoid = it == model->children.end()
            ? std::shared_ptr<Humanoid>()
            : std::dynamic_pointer_cast<Humanoid>(it->second);
        return humanoid ? humanoid->getHipHeight() : 0.0f;
    };
    const CFrame expectedSpawnTwo = spawnB->getWorldCFrame() *
        CFrame(0, spawnB->Size.y * 0.5f + hipHeightOf(modelTwo), 0);
    const CFrame expectedSpawnThree = spawnA->getWorldCFrame() *
        CFrame(0, spawnA->Size.y * 0.5f + hipHeightOf(modelThree), 0);
    expect(cframeNear(rootTwo->getWorldCFrame(), expectedSpawnTwo) &&
               cframeNear(rootThree->getWorldCFrame(), expectedSpawnThree),
           "PeerId mapping applies each nonidentity SpawnLocation full CFrame");

    const CFrame modelTwoSpawnFrame = modelTwo->getWorldCFrame();
    const CFrame modelThreeSpawnFrame = modelThree->getWorldCFrame();
    expect(!cframeNear(modelTwoSpawnFrame, CFrame()) &&
               !cframeNear(modelThreeSpawnFrame, CFrame()),
           "remote avatar Models retain nonidentity spawn transforms");

    workspace->initPhysics();
    Physics* physics = workspace->getPhysicsEngine();
    for (int frame = 0; physics && frame < 8 &&
         (ReplicationTestAccess::hasPendingPhysicsRegistration(replication, 2) ||
          ReplicationTestAccess::hasPendingPhysicsRegistration(replication, 3));
         ++frame) {
        physics->update(*workspace, 1.0f / 60.0f);
    }
    expect(physics &&
               !ReplicationTestAccess::hasPendingPhysicsRegistration(replication, 2) &&
               !ReplicationTestAccess::hasPendingPhysicsRegistration(replication, 3),
           "runtime physics registration completes before remote pose application");

    const CFrame rootToTorso =
        rootTwo->getWorldCFrame().inverse() * torsoTwo->getWorldCFrame();
    const CFrame headToHair =
        headTwo->getWorldCFrame().inverse() * hairTwo->getWorldCFrame();
    const CFrame poseTwo(
        Vector3(-41, 13, 28),
        Quaternion::fromEuler(Vector3(24, -52, 17)));
    const CFrame poseThree(
        Vector3(36, 9, -31),
        Quaternion::fromEuler(Vector3(-18, 63, -22)));
    ReplicationTestAccess::setLatestPose(replication, 2, poseTwo);
    ReplicationTestAccess::setLatestPose(replication, 3, poseThree);
    ReplicationTestAccess::applyAvatarPoses(replication, 1.0f / 60.0f);

    expect(cframeNear(rootTwo->getWorldCFrame(), poseTwo) &&
               cframeNear(rootThree->getWorldCFrame(), poseThree),
           "first received poses snap both Roots to exact world CFrames");
    expect(cframeNear(rootTwo->getWorldCFrame().inverse() *
                          torsoTwo->getWorldCFrame(), rootToTorso) &&
               cframeNear(headTwo->getWorldCFrame().inverse() *
                          hairTwo->getWorldCFrame(), headToHair),
           "body and Weld accessory relative poses survive world-pose application");
    const auto assemblyTwo = Weld::collectAssembly(headTwo, *modelTwo);
    const auto assemblyThree = Weld::collectAssembly(headThree, *modelThree);
    const bool twoOwnsHair = std::find(
        assemblyTwo.begin(), assemblyTwo.end(), hairTwo) != assemblyTwo.end();
    const bool twoOwnsOtherHair = std::find(
        assemblyTwo.begin(), assemblyTwo.end(), hairThree) != assemblyTwo.end();
    const bool threeOwnsHair = std::find(
        assemblyThree.begin(), assemblyThree.end(), hairThree) != assemblyThree.end();
    expect(twoOwnsHair && threeOwnsHair && !twoOwnsOtherHair,
           "cloned Weld assemblies remain separated between peers");

    const CFrame nextPoseTwo(
        Vector3(52, 21, -44),
        Quaternion::fromEuler(Vector3(-31, 78, 26)));
    // Host tick付きの姿勢がまだ無い(補間時刻が未確定)間は、最新の受信姿勢をそのまま表示する。
    // tick基準の補間は--network-avatar-regressionで確認する
    constexpr float interpolationDt = 0.1f;
    ReplicationTestAccess::setLatestPose(replication, 2, nextPoseTwo);
    ReplicationTestAccess::applyAvatarPoses(replication, interpolationDt);
    expect(cframeNear(rootTwo->getWorldCFrame(), nextPoseTwo) &&
               cframeNear(rootThree->getWorldCFrame(), poseThree),
           "second pose updates only its target peer in world space");
    expect(cframeNear(modelTwo->getWorldCFrame(), modelTwoSpawnFrame) &&
               cframeNear(modelThree->getWorldCFrame(), modelThreeSpawnFrame),
           "pose application preserves each nonidentity Model CFrame");
    expect(identityTwo && identityThree && identityTwo != identityThree &&
               identityTwo->Name == "User_2" && identityThree->Name == "User_3" &&
               identityTwo->character == modelTwo &&
               identityThree->character == modelThree &&
               users->children.contains("User_2") &&
               users->children.contains("User_3"),
           "multiple peer identities retain their own canonical avatar Models");

    {
        auto legacySystem = std::make_shared<System>();
        auto legacyWorkspace = std::make_shared<Workspace>();
        auto legacyUsers = std::make_shared<Users>();
        auto legacyStarter = std::make_shared<StarterCharacter>();
        CharacterRig::buildDefaultRigParts(legacyStarter);
        auto legacyTemplateRoot = std::dynamic_pointer_cast<BaseCube>(
            legacyStarter->children.at("Root"));
        legacyTemplateRoot->Anchored = true;
        legacySystem->addChild(legacyWorkspace);
        legacySystem->addChild(legacyUsers);
        legacySystem->addChild(legacyStarter);

        ReplicationManager legacyReplication(
            legacyWorkspace, nullptr, legacySystem.get());
        const bool legacySpawned =
            ReplicationTestAccess::spawnRemoteAvatar(legacyReplication, 2);
        auto legacyModel =
            ReplicationTestAccess::model(legacyReplication, 2);
        auto legacyRoot = legacyModel ? part(legacyModel, "Root") : nullptr;
        CFrame expectedLegacyFallback = CFrame(
            Vector3(0.0f, 100.0f, 0.0f),
            legacyTemplateRoot->getWorldCFrame().Rotation);
        expect(legacySpawned && legacyModel && legacyRoot &&
                   cframeNear(legacyRoot->getWorldCFrame(), expectedLegacyFallback),
               "legacy remote avatar uses the safe no-SpawnLocation fallback before replication poses arrive");
        legacyWorkspace->initPhysics();
        Physics* legacyPhysics = legacyWorkspace->getPhysicsEngine();
        for (int frame = 0; legacyPhysics && frame < 8 &&
             ReplicationTestAccess::hasPendingPhysicsRegistration(
                 legacyReplication, 2);
             ++frame) {
            legacyPhysics->update(*legacyWorkspace, 1.0f / 60.0f);
        }
        const CFrame legacyPose(
            Vector3(7, 12, -19),
            Quaternion::fromEuler(Vector3(13, -28, 9)));
        ReplicationTestAccess::setLatestPose(
            legacyReplication, 2, legacyPose);
        ReplicationTestAccess::applyAvatarPoses(
            legacyReplication, 1.0f / 60.0f);
        expect(legacySpawned && legacyModel && legacyRoot &&
                   // Model原点はPlay中に重心へ追従するので、位置ではなく回転だけがidentityのままかを見る。
                   cframeNear(CFrame(Vector3(0, 0, 0), legacyModel->getWorldCFrame().Rotation), CFrame()) &&
                   cframeNear(legacyRoot->getWorldCFrame(), legacyPose),
               "legacy no-SpawnLocation identity Model follows the same world-pose path");
    }

    std::cout << "[RemoteAvatarSpawnTransform] failures=" << failures
              << " result=" << (failures == 0 ? "PASS" : "FAIL") << '\n';
    return failures == 0 ? 0 : 1;
}

int runSeatNetworkRegression() {
    int failures = 0;
    auto expect = [&](bool ok, const char* msg) {
        std::cout << "[SeatNetworkRegression] " << (ok ? "PASS: " : "FAIL: ") << msg << '\n';
        if (!ok) ++failures;
    };
    auto workspace = std::make_shared<Workspace>();
    workspace->Gravity = {};
    workspace->initPhysics();
    auto character = std::make_shared<Model>();
    character->Name = "SeatRegressionCharacter";
    auto root = std::make_shared<Cube>(Vector3(0, 1.0f, 0), Vector3(2, 2, 2));
    root->Name = "Root";
    character->addChild(root);
    auto humanoid = std::make_shared<Humanoid>();
    character->addChild(humanoid);
    auto leg = std::make_shared<Cube>(Vector3(0, 0.2f, 0), Vector3(1, 2, 1));
    leg->Name = "LeftLeg";
    leg->CanCollide = false;
    character->addChild(leg);
    humanoid->resolveParts(character.get());
    workspace->addChild(character);
    auto seat = std::make_shared<Seat>(Vector3(0, 0, 0), Vector3(2, 1, 2));
    seat->Name = "RegressionSeat";
    workspace->addChild(seat);
    auto* physics = workspace->getPhysicsEngine();
    // 足のTouchセンサーイベントは数フレーム遅れて届く
    for (int frame = 0; frame < 10 && !humanoid->isSeated(); ++frame)
        physics->update(*workspace, 1.0f / 60.0f);
    expect(humanoid->isSeated() && seat->isOccupied(), "Leg touching the Seat seats the Humanoid");

    const float expectedRootY = seat->getWorldCFrame().Position.y + seat->Size.y * 0.5f + root->Size.y * 0.5f;
    expect(std::abs(root->getWorldCFrame().Position.y - expectedRootY) < 0.1f, "Root bottom rests on the Seat surface");

    seat->sit(nullptr);
    expect(!humanoid->isSeated() && !seat->isOccupied(), "Seat:sit(nil) releases the occupant");
    seat->sit(humanoid);
    expect(humanoid->isSeated() && seat->isOccupied(), "Seat:sit(Humanoid) seats the Humanoid");
    humanoid->standUp(physics);
    const Vector3 velocity = physics->getLinearVelocity(*root);
    const bool seatWeldRemoved = std::none_of(workspace->getChildren().begin(), workspace->getChildren().end(),
        [](const auto& entry) { return entry.second && entry.second->Name == "SeatWeld"; });
    expect(!humanoid->isSeated() && !seat->isOccupied(), "standUp clears SeatWeld and occupant");
    expect(seatWeldRemoved, "standUp removes SeatWeld instance");
    expect(velocity.y >= humanoid->JumpPower - 0.1f, "standUp applies upward hop velocity");
    return failures;
}

int runNetworkAvatarRegression() {
    int failures = 0;
    auto expect = [&](bool ok, const char* msg) {
        std::cout << "[NetworkAvatarRegression] " << (ok ? "PASS: " : "FAIL: ") << msg << '\n';
        if (!ok) ++failures;
    };
    constexpr float DT = 1.0f / 60.0f;

    // System+StarterCharacter+SpawnLocation(上面y=0)の世界。ClientとHostで同じものを作る
    struct NetworkAvatarWorld {
        std::shared_ptr<System> system;
        std::shared_ptr<Workspace> workspace;
        Physics* physics = nullptr;
    };
    auto makeWorld = [](const char* name) {
        NetworkAvatarWorld world;
        world.system = std::make_shared<System>();
        world.workspace = std::make_shared<Workspace>();
        world.workspace->Name = name;
        auto users = std::make_shared<Users>();
        auto starter = std::make_shared<StarterCharacter>();
        CharacterRig::buildDefaultRigParts(starter);
        world.system->addChild(world.workspace);
        world.system->addChild(users);
        world.system->addChild(starter);
        world.workspace->addChild(std::make_shared<SpawnLocation>(Vector3(0.0f, -0.5f, 0.0f)));
        auto floor = std::make_shared<Cube>(
            Vector3(0.0f, -0.5f, 0.0f), Vector3(400.0f, 1.0f, 400.0f));
        floor->Name = "Floor";
        floor->Anchored = true;
        world.workspace->addChild(floor);
        world.workspace->initPhysics();
        world.physics = world.workspace->getPhysicsEngine();
        return world;
    };
    // ClientのAvatarState(自キャラの姿勢)と同じ形のpayload
    auto avatarStatePayload = [](std::uint32_t tick, const CFrame& pose, float forwardAxis, float rightAxis) {
        ByteWriter writer;
        writer.writeU32(tick);
        writer.writeVector3(pose.Position);
        writer.writeQuat(pose.Rotation);
        writer.writeVector3(Vector3{});
        writer.writeF32(0.0f);
        writer.writeU8(1);
        writer.writeF32(forwardAxis);
        writer.writeF32(rightAxis);
        return writer.data;
    };

    // ---- Host: リモートキャラのプロキシは、Clientから受けた姿勢へ固定stepごとに追従する ----
    {
        NetworkAvatarWorld host = makeWorld("NetworkAvatarHostWorkspace");
        expect(host.physics != nullptr, "host physics is available");
        if (!host.physics) return failures;
        ReplicationManager replication(host.workspace, nullptr, host.system.get());
        constexpr PeerId PEER = 2;
        expect(ReplicationTestAccess::spawnRemoteAvatar(replication, PEER), "remote avatar is spawned");
        auto humanoid = ReplicationTestAccess::humanoid(replication, PEER);
        auto root = humanoid ? humanoid->getRootPart() : nullptr;
        expect(root != nullptr, "remote avatar has a Humanoid Root");
        if (!root) return failures;
        ReplicationTestAccess::ensurePreStepCallback(replication);

        // Clientは1tickに0.2stud進みながら向きを変える。20Hz(3tickごと)で届く
        constexpr float SPEED_PER_TICK = 0.2f;
        const Vector3 start = root->getWorldPosition();
        auto clientPose = [&](std::uint32_t tick) {
            const float yaw = static_cast<float>(tick) * 0.01f;
            return CFrame(start + Vector3(0.0f, 0.0f, -SPEED_PER_TICK * static_cast<float>(tick)),
                          Quaternion::fromAxisAngle(Vector3(0.0f, 1.0f, 0.0f), yaw));
        };
        std::uint32_t clientTick = 0;
        float maxFollowError = 0.0f;
        auto runFrames = [&](int frames, std::uint32_t tickJump) {
            for (int frame = 0; frame < frames; ++frame) {
                ++clientTick;
                if (clientTick % 3 == 0) {
                    ReplicationTestAccess::hostReceiveAvatarState(
                        replication, PEER, avatarStatePayload(clientTick, clientPose(clientTick + tickJump), 0.0f, 0.0f));
                }
                ReplicationTestAccess::hostSimulateAvatars(replication, DT, host.physics);
                ReplicationTestAccess::hostAdvanceClocks(replication, DT);
                host.physics->update(*host.workspace, DT);
            }
        };
        runFrames(240, 0);
        // 表示はNetworkInterpolationDelay(0.1s=6tick)遅れ。step後の姿勢はそのstepの終わり(+1tick)なので約5tick遅れ
        for (int frame = 0; frame < 60; ++frame) {
            runFrames(1, 0);
            const Vector3 expected = clientPose(clientTick - 5).Position;
            maxFollowError = std::max(maxFollowError, positionDistance(root->getWorldPosition(), expected));
        }
        const Vector3 facing = root->getWorldCFrame().Rotation.rotate(Vector3(0.0f, 0.0f, -1.0f));
        const Vector3 expectedFacing = clientPose(clientTick - 5).Rotation.rotate(Vector3(0.0f, 0.0f, -1.0f));
        std::cout << "[NetworkAvatarRegression] proxy followError=" << maxFollowError
                  << " facingDot=" << Vector3::Dot(facing, expectedFacing) << '\n';
        expect(ReplicationTestAccess::isPhysicsProxy(replication, PEER), "remote avatar becomes a host physics proxy");
        expect(maxFollowError < 0.3f, "the host proxy follows the client pose (interpolation delay behind)");
        expect(Vector3::Dot(facing, expectedFacing) > 0.99f, "the host proxy faces the client's heading");

        // リスポーン等で遠くへ移った姿勢には、速度で追わずに瞬間移動する
        runFrames(30, 300);
        const float teleportError = positionDistance(root->getWorldPosition(), clientPose(clientTick + 300 - 5).Position);
        std::cout << "[NetworkAvatarRegression] proxy teleportError=" << teleportError << '\n';
        expect(teleportError < 0.5f, "the host proxy teleports to a far target");

        // 着席中は、Clientの操作軸がHost上のSeat.Throttle/Steerに入る
        auto seat = std::make_shared<Seat>(root->getWorldPosition() + Vector3(0.0f, -1.0f, 0.0f),
                                           Vector3(4.0f, 1.0f, 2.0f));
        seat->Name = "ProxySeat";
        seat->Anchored = true;
        host.workspace->addChild(seat);
        host.physics->update(*host.workspace, 0.0f);
        seat->sit(humanoid);
        ReplicationTestAccess::hostReceiveAvatarState(
            replication, PEER, avatarStatePayload(clientTick + 1000, clientPose(clientTick), 0.5f, -1.0f));
        ReplicationTestAccess::hostSimulateAvatars(replication, DT, host.physics);
        expect(humanoid->isSeated() && std::abs(seat->Throttle - 0.5f) < 1.0e-5f && std::abs(seat->Steer + 1.0f) < 1.0e-5f,
               "a seated proxy writes the client's axes to Seat.Throttle/Steer");
    }

    // ---- Host: 運転席に座ったClientへ乗り物の主導権を渡し、降りたら取り戻す ----
    {
        NetworkAvatarWorld host = makeWorld("NetworkAvatarOwnershipWorkspace");
        if (!host.physics) return failures;
        auto car = std::make_shared<Model>();
        car->Name = "Car";
        host.workspace->addChild(car);
        auto chassis = std::make_shared<Cube>(Vector3(20.0f, 2.0f, 0.0f), Vector3(8.0f, 1.0f, 4.0f));
        chassis->Name = "Chassis";
        auto seat = std::make_shared<Seat>(Vector3(20.0f, 3.0f, 0.0f), Vector3(2.0f, 1.0f, 2.0f));
        seat->Name = "Seat";
        auto wheel = std::make_shared<Cube>(Vector3(24.0f, 1.0f, 3.0f), Vector3(2.0f, 2.0f, 1.0f));
        wheel->Name = "Wheel";
        auto crate = std::make_shared<Cube>(Vector3(20.0f, 4.0f, 6.0f), Vector3(1.0f, 1.0f, 1.0f));
        crate->Name = "Crate";
        car->addChild(chassis);
        car->addChild(seat);
        car->addChild(wheel);
        host.workspace->addChild(crate);
        car->addChild(std::make_shared<Weld>(seat, chassis));
        auto motor = std::make_shared<Motor>(chassis, wheel);
        motor->Name = "WheelMotor";
        car->addChild(motor);
        car->addChild(std::make_shared<NoCollision>(chassis, crate)); // 物を結び付けない拘束はたどらない
        for (int frame = 0; frame < 2; ++frame) host.physics->update(*host.workspace, DT);

        ReplicationManager replication(host.workspace, nullptr, host.system.get());
        constexpr PeerId PEER = 3;
        ReplicationTestAccess::spawnRemoteAvatar(replication, PEER);
        auto humanoid = ReplicationTestAccess::humanoid(replication, PEER);
        for (int frame = 0; frame < 3; ++frame) {
            ReplicationTestAccess::hostSimulateAvatars(replication, DT, host.physics);
            host.physics->update(*host.workspace, DT);
        }
        ReplicationTestAccess::hostRescanWorld(replication);
        ReplicationTestAccess::ensurePreStepCallback(replication);

        std::vector<std::uint32_t> mechanism;
        std::vector<std::shared_ptr<Motor>> motors;
        ReplicationTestAccess::collectMechanism(replication, seat, mechanism, motors);
        auto contains = [&](const BaseCube& cube) {
            const std::uint32_t netId = ReplicationTestAccess::hostNetId(replication, cube);
            return netId != 0 && std::find(mechanism.begin(), mechanism.end(), netId) != mechanism.end();
        };
        expect(mechanism.size() == 3 && contains(*chassis) && contains(*seat) && contains(*wheel) && !contains(*crate)
                   && motors.size() == 1,
               "a seat's mechanism contains welded and motor-driven parts but not NoCollision partners");

        seat->sit(humanoid);
        ReplicationTestAccess::hostUpdateOwnership(replication);
        expect(chassis->Anchored && seat->Anchored && wheel->Anchored && !crate->Anchored,
               "giving a vehicle to its driver makes the host copy kinematic");
        expect(ReplicationTestAccess::hostObjectOwner(replication, *chassis) == PEER &&
                   ReplicationTestAccess::hostObjectOwner(replication, *crate) == 0 &&
                   ReplicationTestAccess::ownedMotorCount(replication) == 1,
               "the driver owns the vehicle parts and motors");

        // 所有Clientの演算結果(1tickに0.1stud進む)に、Host側の車体がキネマティックで追従する
        const std::uint32_t chassisId = ReplicationTestAccess::hostNetId(replication, *chassis);
        const Vector3 chassisStart = chassis->getWorldPosition();
        std::uint32_t clientTick = 500;
        for (int frame = 0; frame < 120; ++frame) {
            ++clientTick;
            if (clientTick % 3 == 0) {
                ByteWriter writer;
                writer.writeU32(clientTick);
                writer.writeU16(1);
                writer.writeU32(chassisId);
                writer.writeVector3(chassisStart + Vector3(0.1f * static_cast<float>(clientTick - 500), 0.0f, 0.0f));
                writer.writeQuat(Quaternion());
                writer.writeVector3(Vector3(6.0f, 0.0f, 0.0f));
                writer.writeVector3(Vector3{});
                ReplicationTestAccess::hostReceiveOwnedTransforms(replication, PEER, writer.data);
            }
            ReplicationTestAccess::hostAdvanceClocks(replication, DT);
            host.physics->update(*host.workspace, DT);
        }
        const float expectedX = chassisStart.x + 0.1f * static_cast<float>(clientTick - 5 - 500);
        std::cout << "[NetworkAvatarRegression] owned chassisX=" << chassis->getWorldPosition().x
                  << " expected=" << expectedX << '\n';
        expect(std::abs(chassis->getWorldPosition().x - expectedX) < 0.3f,
               "the host copy follows the owner's transforms");

        humanoid->standUp(host.physics);
        ReplicationTestAccess::hostUpdateOwnership(replication);
        const Vector3 velocity = host.physics->getLinearVelocity(*chassis);
        expect(!chassis->Anchored && !seat->Anchored && !wheel->Anchored &&
                   ReplicationTestAccess::hostObjectOwner(replication, *chassis) == 0 &&
                   ReplicationTestAccess::ownedMotorCount(replication) == 0,
               "standing up returns the vehicle to the host");
        expect(std::abs(velocity.x - 6.0f) < 0.5f, "the host keeps the owner's last velocity");
    }

    // ---- Client: 主導権の表と、Motorの駆動値の反映 ----
    {
        auto workspace = std::make_shared<Workspace>();
        workspace->Name = "NetworkAvatarClientOwnershipWorkspace";
        auto body = std::make_shared<Cube>(Vector3(0.0f, 5.0f, 0.0f), Vector3(2.0f, 1.0f, 2.0f));
        body->Name = "OwnedBody";
        body->Anchored = true;
        auto rotor = std::make_shared<Cube>(Vector3(3.0f, 5.0f, 0.0f), Vector3(1.0f, 1.0f, 1.0f));
        rotor->Name = "Rotor";
        rotor->Anchored = true;
        workspace->addChild(body);
        workspace->addChild(rotor);
        auto motor = std::make_shared<Motor>(body, rotor);
        motor->Name = "DriveMotor";
        workspace->addChild(motor);
        workspace->initPhysics();
        Physics* physics = workspace->getPhysicsEngine();
        if (!physics) return failures;
        physics->update(*workspace, 0.0f);

        ReplicationManager replication(workspace, nullptr, nullptr);
        ReplicationTestAccess::addClientObject(replication, 7, body);
        const PeerId localId = NetworkManager::get().getLocalPeerId();
        auto ownershipPayload = [](std::uint32_t netId, PeerId owner, bool present) {
            ByteWriter writer;
            writer.writeU16(present ? 1 : 0);
            if (present) {
                writer.writeU32(netId);
                writer.writeU32(owner);
            }
            return writer.data;
        };
        ReplicationTestAccess::clientApplyOwnership(replication, ownershipPayload(7, localId, true));
        expect(ReplicationTestAccess::clientObjectOwned(replication, 7) && !body->Anchored,
               "an object given to this client becomes dynamic and owned");
        ReplicationTestAccess::clientApplyOwnership(replication, ownershipPayload(7, localId, false));
        expect(!ReplicationTestAccess::clientObjectOwned(replication, 7) && body->Anchored,
               "an object returned to the host becomes kinematic again");

        ByteWriter drive;
        drive.writeU16(1);
        const std::string path = motor->getWorkspaceRelativePath();
        drive.writeU16(static_cast<std::uint16_t>(path.size()));
        for (char c : path) drive.writeU8(static_cast<std::uint8_t>(c));
        drive.writeF32(12.5f);
        drive.writeF32(800.0f);
        drive.writeU8(0);
        drive.writeF32(0.0f);
        ReplicationTestAccess::clientApplyJointDrive(replication, drive.data);
        expect(std::abs(motor->getDriveVelocity() - 12.5f) < 1.0e-5f && std::abs(motor->getMaxForce() - 800.0f) < 1.0e-3f,
               "JointDrive applies the host's motor drive values");
    }

    // ---- Client: 受信姿勢で動かした車を主導権で受け取っても、Motorの取り付け位置がずれない ----
    // (同期で部品を動かすとき、子のAttachmentが元の位置に取り残されると、拘束を作り直したときに
    //  車輪が外れる・軸がずれる・車体が落ちる)
    {
        const std::filesystem::path scenePath =
            std::filesystem::temp_directory_path() / "recubin_vehicle_ownership_regression.yaml";
        {
            std::ofstream scene(scenePath, std::ios::binary | std::ios::trunc);
            scene << R"YAML(recubin:
  type: scene
  version: 0
Root:
  Properties:
    UseNetwork: true
  Children:
    - ClassName: Workspace
      Name: Workspace
      Properties:
        Gravity: [0, -196.2, 0]
      Children:
        - ClassName: Cube
          Name: Floor
          Properties:
            Position: [0, -0.5, 0]
            Size: [400, 1, 400]
            Anchored: true
        - ClassName: Model
          Name: Car
          Children:
            - ClassName: Cube
              Name: Chassis
              Properties:
                Position: [0, 4, 0]
                Size: [20, 2, 10]
                Anchored: false
              Children:
                - {ClassName: Attachment, Name: A0, Properties: {Position: [-8, -0.5, 5]}}
                - {ClassName: Attachment, Name: A1, Properties: {Position: [8, -0.5, 5]}}
                - {ClassName: Attachment, Name: A2, Properties: {Position: [-8, -0.5, -5]}}
                - {ClassName: Attachment, Name: A3, Properties: {Position: [8, -0.5, -5]}}
                - {ClassName: Motor, Name: M0, Properties: {Cube0: Car\Chassis, Cube1: Car\W0, Attachment0: A0, Attachment1: Attachment, Axis: [0, 0, 1], DriveVelocity: 0, MaxForce: 1000}}
                - {ClassName: Motor, Name: M1, Properties: {Cube0: Car\Chassis, Cube1: Car\W1, Attachment0: A1, Attachment1: Attachment, Axis: [0, 0, 1], DriveVelocity: 0, MaxForce: 1000}}
                - {ClassName: Motor, Name: M2, Properties: {Cube0: Car\Chassis, Cube1: Car\W2, Attachment0: A2, Attachment1: Attachment, Axis: [0, 0, 1], DriveVelocity: 0, MaxForce: 1000}}
                - {ClassName: Motor, Name: M3, Properties: {Cube0: Car\Chassis, Cube1: Car\W3, Attachment0: A3, Attachment1: Attachment, Axis: [0, 0, 1], DriveVelocity: 0, MaxForce: 1000}}
            - ClassName: Cylinder
              Name: W0
              Properties: {Position: [-8, 3.5, 5.5], Size: [4, 1, 4], Rotation: [0.7071068, 0, 0, 0.7071068], Anchored: false, MassDensity: 10}
              Children:
                - {ClassName: Attachment, Name: Attachment, Properties: {Position: [0, -0.5, 0]}}
            - ClassName: Cylinder
              Name: W1
              Properties: {Position: [8, 3.5, 5.5], Size: [4, 1, 4], Rotation: [0.7071068, 0, 0, 0.7071068], Anchored: false, MassDensity: 10}
              Children:
                - {ClassName: Attachment, Name: Attachment, Properties: {Position: [0, -0.5, 0]}}
            - ClassName: Cylinder
              Name: W2
              Properties: {Position: [-8, 3.5, -5.5], Size: [4, 1, 4], Rotation: [0.7071068, 0, 0, 0.7071068], Anchored: false, MassDensity: 10}
              Children:
                - {ClassName: Attachment, Name: Attachment, Properties: {Position: [0, 0.5, 0]}}
            - ClassName: Cylinder
              Name: W3
              Properties: {Position: [8, 3.5, -5.5], Size: [4, 1, 4], Rotation: [0.7071068, 0, 0, 0.7071068], Anchored: false, MassDensity: 10}
              Children:
                - {ClassName: Attachment, Name: Attachment, Properties: {Position: [0, 0.5, 0]}}
)YAML";
        }
        auto root = SceneLoader::loadScene(scenePath.string());
        std::error_code removeError;
        std::filesystem::remove(scenePath, removeError);
        std::shared_ptr<Workspace> workspace;
        if (root) {
            for (auto& [name, child] : root->getChildren())
                if (child->IsA("Workspace")) workspace = std::static_pointer_cast<Workspace>(child);
        }
        expect(workspace != nullptr, "vehicle scene loads");
        if (!workspace) return failures;
        workspace->initPhysics();
        Physics* physics = workspace->getPhysicsEngine();
        if (!physics) return failures;
        auto car = workspace->getChildren().at("Car");
        auto carPart = [&](const char* name) {
            return std::dynamic_pointer_cast<BaseCube>(car->getChildren().at(name));
        };
        auto chassis = carPart("Chassis");
        std::vector<std::shared_ptr<BaseCube>> wheels{carPart("W0"), carPart("W1"), carPart("W2"), carPart("W3")};
        std::vector<std::shared_ptr<BaseCube>> parts{chassis, wheels[0], wheels[1], wheels[2], wheels[3]};
        std::vector<std::shared_ptr<Motor>> motors;
        for (auto& [name, child] : chassis->getChildren())
            if (child->IsA("Motor")) motors.push_back(std::static_pointer_cast<Motor>(child));
        for (int frame = 0; frame < 60; ++frame) physics->update(*workspace, DT);

        // 車輪の、車体から見た位置と軸(円柱の軸=ローカルY)
        auto wheelLocal = [&](const BaseCube& wheel) {
            return chassis->getWorldCFrame().inverse() * wheel.getWorldCFrame();
        };
        std::vector<Vector3> restHubs;
        for (auto& wheel : wheels) restHubs.push_back(wheelLocal(*wheel).Position);
        const CFrame attachmentBefore =
            std::dynamic_pointer_cast<Attachment>(chassis->getChildren().at("A0"))->getCFrame();

        // Client: Hostが演算する車として受け取り、受信姿勢で走らせる(1tickに0.2stud、車輪は転がる)
        ReplicationManager replication(workspace, nullptr, nullptr);
        for (std::uint32_t i = 0; i < parts.size(); ++i) {
            parts[i]->setAnchored(true);
            ReplicationTestAccess::addClientObject(replication, i + 1, parts[i]);
        }
        ReplicationTestAccess::ensurePreStepCallback(replication);
        std::vector<CFrame> base;
        for (auto& part : parts) base.push_back(part->getWorldCFrame());
        constexpr float SPEED_PER_TICK = 0.2f;
        for (std::uint32_t tick = 1; tick <= 180; ++tick) {
            if (tick % 3 == 0) {
                ByteWriter writer;
                writer.writeU32(tick);
                writer.writeU16(static_cast<std::uint16_t>(parts.size()));
                for (std::uint32_t i = 0; i < parts.size(); ++i) {
                    CFrame pose = base[i];
                    pose.Position = pose.Position + Vector3(SPEED_PER_TICK * static_cast<float>(tick), 0.0f, 0.0f);
                    if (i > 0) {
                        const float roll = -SPEED_PER_TICK * static_cast<float>(tick) / 2.0f;
                        pose.Rotation = Quaternion::fromAxisAngle(Vector3(0.0f, 0.0f, 1.0f), roll) * pose.Rotation;
                    }
                    writer.writeU32(i + 1);
                    writer.writeVector3(pose.Position);
                    writer.writeQuat(pose.Rotation);
                }
                ReplicationTestAccess::clientStoreWorldTransforms(replication, writer.data);
            }
            ReplicationTestAccess::clientAdvanceRenderClock(replication, DT);
            ReplicationTestAccess::clientApplyWorldSmoothing(replication, DT);
            physics->update(*workspace, DT);
        }
        const CFrame attachmentAfter =
            std::dynamic_pointer_cast<Attachment>(chassis->getChildren().at("A0"))->getCFrame();
        const float carried = chassis->getWorldPosition().x - base[0].Position.x;
        std::cout << "[NetworkAvatarRegression] vehicle carried=" << carried << " attachmentDrift="
                  << positionDistance(attachmentBefore.Position, attachmentAfter.Position) << '\n';
        expect(carried > 20.0f, "the kinematic car follows the received transforms");
        expect(positionDistance(attachmentBefore.Position, attachmentAfter.Position) < 1.0e-3f,
               "moving a synced part keeps its attachments' local offsets");

        // 主導権を受け取って自分で走らせる
        ByteWriter ownership;
        ownership.writeU16(static_cast<std::uint16_t>(parts.size()));
        for (std::uint32_t i = 0; i < parts.size(); ++i) {
            ownership.writeU32(i + 1);
            ownership.writeU32(NetworkManager::get().getLocalPeerId());
        }
        ReplicationTestAccess::clientApplyOwnership(replication, ownership.data);
        for (auto& motor : motors) motor->setDriveVelocity(15.0f);
        const float ownedStart = chassis->getWorldPosition().x;
        for (int frame = 0; frame < 120; ++frame) physics->update(*workspace, DT);
        float maxHubError = 0.0f;
        float minAxle = 1.0f;
        for (size_t i = 0; i < wheels.size(); ++i) {
            const CFrame local = wheelLocal(*wheels[i]);
            maxHubError = std::max(maxHubError, positionDistance(local.Position, restHubs[i]));
            minAxle = std::min(minAxle, std::abs(local.Rotation.rotate(Vector3(0.0f, 1.0f, 0.0f)).z));
        }
        const float driven = std::abs(chassis->getWorldPosition().x - ownedStart);
        std::cout << "[NetworkAvatarRegression] owned vehicle driven=" << driven << " hubError=" << maxHubError
                  << " axle=" << minAxle << '\n';
        expect(maxHubError < 0.3f && minAxle > 0.98f,
               "an owned car keeps its wheels on their axles after the joints are rebuilt");
        expect(driven > 10.0f, "an owned car drives with its motors");
    }

    // ---- キャラの全リグ並進(速度保持)とWorldTransformsのワールド座標送信 ----
    {
        auto workspace = std::make_shared<Workspace>();
        workspace->Name = "NetworkAvatarClientWorkspace";
        workspace->Gravity = {};
        auto floor = std::make_shared<Cube>(
            Vector3(0.0f, -0.5f, 0.0f), Vector3(40.0f, 1.0f, 40.0f));
        floor->Anchored = true;
        workspace->addChild(floor);
        auto character = std::make_shared<Model>();
        character->Name = "LocalCharacter";
        CharacterRig::buildDefaultRigParts(character, Vector3(0.0f, 3.0f, 0.0f));
        workspace->addChild(character);

        auto syncedModel = std::make_shared<Model>();
        syncedModel->Name = "SyncedModel";
        workspace->addChild(syncedModel);
        syncedModel->setCFrame(CFrame(Vector3(10.0f, 0.0f, 0.0f)));
        auto syncedCube = std::make_shared<Cube>(
            Vector3(10.0f, 5.0f, 0.0f), Vector3(1.0f, 1.0f, 1.0f));
        syncedCube->Name = "SyncedCube";
        syncedCube->Anchored = false;
        syncedModel->addChild(syncedCube);

        workspace->initPhysics();
        Physics* physics = workspace->getPhysicsEngine();
        expect(physics != nullptr, "client physics is available");
        if (!physics) return failures;
        physics->update(*workspace, 0.0f);

        auto user = User::createRemoteUser(5);
        user->character = character;
        ReplicationManager replication(workspace, user, nullptr);

        auto part = [&](const char* name) {
            return std::dynamic_pointer_cast<BaseCube>(character->getChildren().at(name));
        };
        auto root = part("Root");
        auto torso = part("Torso");
        const Vector3 rootBefore = root->getWorldPosition();
        const Vector3 torsoBefore = torso->getWorldPosition();
        physics->setLinearVelocity(*root, Vector3(0.0f, 20.0f, 0.0f));
        ReplicationTestAccess::translateCharacter(
            replication, *character, Vector3(1.0f, 0.0f, 0.0f), Vector3(0.0f, 5.0f, 0.0f));
        const Vector3 rootMoved = root->getWorldPosition() - rootBefore;
        const Vector3 torsoMoved = torso->getWorldPosition() - torsoBefore;
        expect(std::abs(rootMoved.x - 1.0f) < 1.0e-3f && std::abs(rootMoved.y) < 1.0e-3f,
               "correction translates Root by the requested offset");
        expect(std::abs(torsoMoved.x - 1.0f) < 1.0e-3f && std::abs(torsoMoved.y) < 1.0e-3f,
               "correction translates limbs together with Root");
        expect(std::abs(physics->getLinearVelocity(*root).y - 25.0f) < 1.0e-3f,
               "correction keeps the upward velocity and adds the velocity difference");

        expect(positionDistance(syncedCube->getCFrame().Position, syncedCube->getWorldPosition()) > 1.0f,
               "synced cube local and world poses differ (precondition)");
        ReplicationTestAccess::hostRescanWorld(replication);
        ReplicationTestAccess::hostSendWorldTransforms(replication);
        const auto sent = ReplicationTestAccess::hostLastSentTransforms(replication);
        expect(sent.size() == 1 &&
                   positionDistance(sent.front().Position, syncedCube->getWorldPosition()) < 1.0e-3f,
               "WorldTransforms sends the world pose of a Model child");
    }

    // ---- Client: Weldで1ボディにまとまった同期物体(車体+Seat相当)も受信姿勢へ動く ----
    {
        auto workspace = std::make_shared<Workspace>();
        workspace->Name = "NetworkAvatarWeldedClientWorkspace";
        auto chassis = std::make_shared<Cube>(
            Vector3(0.0f, 5.0f, 0.0f), Vector3(8.0f, 1.0f, 4.0f));
        chassis->Name = "Chassis";
        chassis->Anchored = true;
        auto seat = std::make_shared<Cube>(
            Vector3(0.0f, 6.0f, 0.0f), Vector3(2.0f, 1.0f, 2.0f));
        seat->Name = "SeatPart";
        seat->Anchored = true;
        workspace->addChild(chassis);
        workspace->addChild(seat);
        workspace->addChild(std::make_shared<Weld>(seat, chassis));
        workspace->initPhysics();
        Physics* physics = workspace->getPhysicsEngine();
        expect(physics != nullptr, "welded client physics is available");
        if (!physics) return failures;
        physics->update(*workspace, 0.0f);
        expect(physics->sharesBody(*chassis, *seat), "welded synced parts share one native body (precondition)");

        ReplicationManager replication(workspace, nullptr, nullptr);
        ReplicationTestAccess::addClientObject(replication, 1, chassis);
        ReplicationTestAccess::addClientObject(replication, 2, seat);
        const Vector3 offset(12.0f, 0.0f, -7.0f);
        ByteWriter writer;
        writer.writeU32(100); // host tick
        writer.writeU16(2);
        writer.writeU32(1);
        writer.writeVector3(Vector3(0.0f, 5.0f, 0.0f) + offset);
        writer.writeQuat(Quaternion());
        writer.writeU32(2);
        writer.writeVector3(Vector3(0.0f, 6.0f, 0.0f) + offset);
        writer.writeQuat(Quaternion());
        ReplicationTestAccess::clientStoreWorldTransforms(replication, writer.data);
        ReplicationTestAccess::ensurePreStepCallback(replication);
        ReplicationTestAccess::clientAdvanceRenderClock(replication, DT);
        ReplicationTestAccess::clientApplyWorldSmoothing(replication, DT);
        physics->update(*workspace, DT);
        std::cout << "[NetworkAvatarRegression] weldedChassis=("
                  << chassis->getWorldPosition().x << "," << chassis->getWorldPosition().y << ","
                  << chassis->getWorldPosition().z << ")\n";
        expect(positionDistance(chassis->getWorldPosition(), Vector3(0.0f, 5.0f, 0.0f) + offset) < 1.0e-3f,
               "welded synced chassis follows the received pose");
        expect(positionDistance(seat->getWorldPosition(), Vector3(0.0f, 6.0f, 0.0f) + offset) < 1.0e-3f,
               "welded synced seat follows the received pose");
    }

    // ---- Client: Host tick基準の補間 ----
    {
        std::deque<TimedPose> snapshots{
            {100, CFrame(Vector3(0.0f, 0.0f, 0.0f))},
            {106, CFrame(Vector3(6.0f, 0.0f, 0.0f))},
            {112, CFrame(Vector3(12.0f, 0.0f, 0.0f))},
        };
        CFrame sampled;
        ReplicationTestAccess::sampleSnapshots(snapshots, 99.0, sampled);
        expect(std::abs(sampled.Position.x - 0.0f) < 1.0e-4f, "interpolation before the oldest pose holds it");
        ReplicationTestAccess::sampleSnapshots(snapshots, 103.0, sampled);
        expect(std::abs(sampled.Position.x - 3.0f) < 1.0e-4f, "interpolation between poses is linear in host ticks");
        ReplicationTestAccess::sampleSnapshots(snapshots, 109.0, sampled);
        expect(std::abs(sampled.Position.x - 9.0f) < 1.0e-4f && snapshots.size() == 2,
               "interpolation drops poses that are no longer needed");
        ReplicationTestAccess::sampleSnapshots(snapshots, 130.0, sampled);
        expect(std::abs(sampled.Position.x - 12.0f) < 1.0e-4f, "interpolation after the newest pose holds it");

        // 1tickに0.1stud動く物体を、20Hz(3tickごと)のWorldTransformsで受け取る
        auto runLag = [&](float delaySeconds, float& lagTicks, float& maxStepError) {
            auto system = std::make_shared<System>();
            system->NetworkInterpolationDelay = delaySeconds;
            auto workspace = std::make_shared<Workspace>();
            system->addChild(workspace);
            auto cube = std::make_shared<Cube>(Vector3(), Vector3(1.0f, 1.0f, 1.0f));
            cube->Anchored = true;
            workspace->addChild(cube);
            ReplicationManager replication(workspace, nullptr, system.get());
            ReplicationTestAccess::addClientObject(replication, 1, cube);
            std::uint32_t hostTick = 1000;
            float previousX = 0.0f;
            maxStepError = 0.0f;
            for (int frame = 0; frame < 240; ++frame) {
                ++hostTick;
                if (hostTick % 3 == 0) {
                    ByteWriter writer;
                    writer.writeU32(hostTick);
                    writer.writeU16(1);
                    writer.writeU32(1);
                    writer.writeVector3(Vector3(static_cast<float>(hostTick) * 0.1f, 0.0f, 0.0f));
                    writer.writeQuat(Quaternion());
                    ReplicationTestAccess::clientStoreWorldTransforms(replication, writer.data);
                }
                ReplicationTestAccess::clientAdvanceRenderClock(replication, DT);
                ReplicationTestAccess::clientApplyWorldSmoothing(replication, DT);
                const float x = cube->getWorldPosition().x;
                if (frame >= 180) maxStepError = std::max(maxStepError, std::abs((x - previousX) - 0.1f));
                previousX = x;
            }
            lagTicks = static_cast<float>(hostTick) - cube->getWorldPosition().x / 0.1f;
        };
        float lag100 = 0.0f, step100 = 0.0f, lag250 = 0.0f, step250 = 0.0f;
        runLag(0.1f, lag100, step100);
        runLag(0.25f, lag250, step250);
        std::cout << "[NetworkAvatarRegression] interpolation lag(0.1s)=" << lag100 << "ticks step="
                  << step100 << " lag(0.25s)=" << lag250 << "ticks step=" << step250 << '\n';
        expect(std::abs(lag100 - 6.0f) < 1.5f, "objects are displayed NetworkInterpolationDelay (0.1s) behind the host");
        expect(std::abs(lag250 - 15.0f) < 1.5f, "a longer NetworkInterpolationDelay (0.25s) delays the display accordingly");
        expect(step100 < 0.02f && step250 < 0.02f,
               "objects received at 20Hz move smoothly every frame (no stair steps)");
    }

    // ---- Client: 物理ボディを持つ同期物体は、フレームレートが揺れても固定stepごとに等速で動く ----
    {
        auto workspace = std::make_shared<Workspace>();
        workspace->Name = "NetworkAvatarKinematicStepWorkspace";
        auto chassis = std::make_shared<Cube>(
            Vector3(0.0f, 5.0f, 0.0f), Vector3(8.0f, 1.0f, 4.0f));
        chassis->Name = "StepChassis";
        chassis->Anchored = true;
        auto seat = std::make_shared<Cube>(
            Vector3(0.0f, 6.0f, 0.0f), Vector3(2.0f, 1.0f, 2.0f));
        seat->Name = "StepSeat";
        seat->Anchored = true;
        workspace->addChild(chassis);
        workspace->addChild(seat);
        workspace->addChild(std::make_shared<Weld>(seat, chassis));
        workspace->initPhysics();
        Physics* physics = workspace->getPhysicsEngine();
        if (!physics) return failures;
        physics->update(*workspace, 0.0f);

        ReplicationManager replication(workspace, nullptr, nullptr);
        ReplicationTestAccess::addClientObject(replication, 1, chassis);
        ReplicationTestAccess::addClientObject(replication, 2, seat);
        ReplicationTestAccess::ensurePreStepCallback(replication);

        // Hostでは1tickに0.1stud進む車体。20Hz(3tickごと)で届く
        constexpr float SPEED_PER_TICK = 0.1f;
        const float frameDts[] = {1.0f / 144.0f, 1.0f / 144.0f, 1.0f / 30.0f, 1.0f / 60.0f, 1.0f / 90.0f};
        double hostTime = 0.0;
        std::uint32_t lastSentTick = 0;
        float maxStepSpeedError = 0.0f;
        float maxIdleMove = 0.0f;
        int checkedFrames = 0;
        for (int frame = 0; frame < 600; ++frame) {
            const float frameDt = frameDts[frame % 5];
            hostTime += frameDt;
            const std::uint32_t hostTick = 1000u + static_cast<std::uint32_t>(hostTime * 60.0);
            if (hostTick / 3 != lastSentTick / 3) {
                lastSentTick = hostTick;
                const float x = static_cast<float>(hostTick) * SPEED_PER_TICK;
                ByteWriter writer;
                writer.writeU32(hostTick);
                writer.writeU16(2);
                writer.writeU32(1);
                writer.writeVector3(Vector3(x, 5.0f, 0.0f));
                writer.writeQuat(Quaternion());
                writer.writeU32(2);
                writer.writeVector3(Vector3(x, 6.0f, 0.0f));
                writer.writeQuat(Quaternion());
                ReplicationTestAccess::clientStoreWorldTransforms(replication, writer.data);
            }
            ReplicationTestAccess::clientAdvanceRenderClock(replication, frameDt);
            ReplicationTestAccess::clientApplyWorldSmoothing(replication, frameDt);
            const float before = chassis->getWorldPosition().x;
            const std::uint64_t ticksBefore = physics->getSimulationTick();
            physics->update(*workspace, frameDt);
            const std::uint64_t steps = physics->getSimulationTick() - ticksBefore;
            const float moved = chassis->getWorldPosition().x - before;
            if (frame < 240) continue; // 表示時刻が落ち着くまで
            ++checkedFrames;
            if (steps == 0) {
                maxIdleMove = std::max(maxIdleMove, std::abs(moved));
            } else {
                maxStepSpeedError = std::max(
                    maxStepSpeedError, std::abs(moved / static_cast<float>(steps) - SPEED_PER_TICK));
            }
        }
        std::cout << "[NetworkAvatarRegression] kinematic per-step speedError=" << maxStepSpeedError
                  << " idleMove=" << maxIdleMove << " seatOffset="
                  << seat->getWorldPosition().x - chassis->getWorldPosition().x << '\n';
        expect(checkedFrames > 0 && maxStepSpeedError < 0.02f,
               "a welded synced body moves one host step per physics step at any frame rate");
        expect(maxIdleMove < 1.0e-4f, "a welded synced body does not move in frames without a physics step");
        expect(std::abs(seat->getWorldPosition().x - chassis->getWorldPosition().x) < 1.0e-3f,
               "welded synced members stay together");
    }

    // ---- Seat: Host権威の着席(Clientは接触で座らない)と着席高さ ----
    {
        auto workspace = std::make_shared<Workspace>();
        workspace->Name = "NetworkAvatarSeatWorkspace";
        auto floor = std::make_shared<Cube>(
            Vector3(0.0f, -0.5f, 0.0f), Vector3(100.0f, 1.0f, 100.0f));
        floor->Anchored = true;
        workspace->addChild(floor);
        auto seat = std::make_shared<Seat>(Vector3(0.0f, 1.0f, 0.0f), Vector3(4.0f, 1.0f, 2.0f));
        seat->Name = "AuthoritySeat";
        seat->Anchored = true;
        workspace->addChild(seat);
        auto character = std::make_shared<Model>();
        character->Name = "SeatCharacter";
        CharacterRig::buildDefaultRigParts(character, Vector3(10.0f, 3.0f, 0.0f));
        workspace->addChild(character);
        workspace->initPhysics();
        Physics* physics = workspace->getPhysicsEngine();
        expect(physics != nullptr, "seat physics is available");
        if (!physics) return failures;
        physics->update(*workspace, 0.0f);
        auto humanoid = std::dynamic_pointer_cast<Humanoid>(character->getChildren().at("Humanoid"));
        auto leftLeg = std::dynamic_pointer_cast<BaseCube>(character->getChildren().at("LeftLeg"));

        Seat::setTouchSitEnabled(false);
        seat->onNativeTouched(*leftLeg);
        expect(!humanoid->isSeated() && !seat->isOccupied(),
               "a leg touch does not seat while touch sitting is disabled (network client)");
        Seat::setTouchSitEnabled(true);

        auto user = User::createRemoteUser(4);
        user->character = character;
        user->humanoid = humanoid;
        ReplicationManager replication(workspace, user, nullptr);
        ReplicationTestAccess::applyLocalSeatPath(replication, seat->getWorkspaceRelativePath());
        expect(humanoid->isSeated() && humanoid->getSeat() == seat,
               "a host SeatState path seats the local character");

        humanoid->setTickControlled(true);
        humanoid->setControlInput(HumanoidControlInput{});
        for (int frame = 0; frame < 60; ++frame) physics->update(*workspace, DT);
        // 脚はMotor6Dのばねで重力に抗して曲げるため、角度は90度に届ききらない。
        // 股関節(脚の上端)の高さで、90度に曲げた脚の下面が座面に接する位置かを確かめる
        const CFrame legFrame = leftLeg->getWorldCFrame();
        const Vector3 hip = legFrame.Position + legFrame.Rotation.getUp() * (leftLeg->Size.y * 0.5f);
        const float bentLegBottom = hip.y - leftLeg->Size.z * 0.5f;
        const float seatTop = seat->getWorldPosition().y + seat->Size.y * 0.5f;
        std::cout << "[NetworkAvatarRegression] seatedHipY=" << hip.y
                  << " bentLegBottom=" << bentLegBottom << " seatTop=" << seatTop
                  << " legUpY=" << legFrame.Rotation.getUp().y << '\n';
        expect(std::abs(bentLegBottom - seatTop) < 0.1f,
               "a seated character's hips sit so that bent legs rest on the seat surface");

        ReplicationTestAccess::applyLocalSeatPath(replication, "");
        expect(!humanoid->isSeated() && !seat->isOccupied(),
               "an empty host SeatState path stands the local character up");
    }
    return failures;
}

struct NetworkManagerTestAccess {
    static void enableNatTimeouts(NetworkManager& network) {
        network.m_natMode = true;
        network.m_connectionState = ConnectionState::Connected;
    }

    static void handleRendezvous(
        NetworkManager& network, const NatProtocol::RendezvousPacket& packet) {
        network.handleRendezvous(packet);
    }

    static bool hasPendingPunch(NetworkManager& network, PeerId peerId) {
        return network.m_pendingPunches.contains(peerId);
    }

    static bool hasPeerToken(NetworkManager& network, PeerId peerId) {
        return network.m_peerTokens.contains(peerId);
    }

    static bool firstPendingAdmissionAddress(
        NetworkManager& network, uint32_t& host, uint16_t& port) {
        if (network.m_pendingAdmissions.empty()) return false;
        ENetPeer* peer = network.m_pendingAdmissions.begin()->first;
        if (!peer) return false;
        host = peer->address.host;
        port = peer->address.port;
        return true;
    }
};

int runNatPeerJoinedRegression() {
    int failures = 0;
    auto expect = [&](bool condition, const char* message) {
        std::cout << "[NatPeerJoined] " << (condition ? "PASS: " : "FAIL: ")
                  << message << '\n';
        if (!condition) ++failures;
    };

    auto& network = NetworkManager::get();
    network.shutdown();
    expect(network.startHost(0, true), "host starts for NAT PeerJoined regression");
    NetworkManagerTestAccess::enableNatTimeouts(network);

    AdmissionToken token{};
    token.fill(0x5a);
    NetworkCandidate candidate;
    candidate.type = CandidateType::Local;
    candidate.host = 0x7f000001;
    candidate.port = 40000;
    std::vector<uint8_t> encodedCandidates;
    expect(NatProtocol::encodeCandidates({candidate}, encodedCandidates),
           "PeerJoined candidate list encodes");

    NatProtocol::RendezvousPacket packet;
    packet.type = NatProtocol::RendezvousMessageType::PeerJoined;
    packet.payload.resize(20 + encodedCandidates.size());
    packet.payload[0] = 0;
    packet.payload[1] = 0;
    packet.payload[2] = 0;
    packet.payload[3] = 2;
    std::copy(token.begin(), token.end(), packet.payload.begin() + 4);
    std::copy(encodedCandidates.begin(), encodedCandidates.end(),
              packet.payload.begin() + 20);
    NetworkManagerTestAccess::handleRendezvous(network, packet);

    const auto& rosterAfterJoin = network.getRoster();
    const bool ghostInRoster = std::any_of(
        rosterAfterJoin.begin(), rosterAfterJoin.end(),
        [](const PeerInfo& info) { return info.id == 2; });
    expect(!ghostInRoster,
           "PeerJoined does not add a Hello-incomplete peer to the roster");
    expect(NetworkManagerTestAccess::hasPendingPunch(network, 2) &&
               NetworkManagerTestAccess::hasPeerToken(network, 2),
           "PeerJoined still records punch candidates and admission token");

    network.update(8.1f);
    expect(!NetworkManagerTestAccess::hasPendingPunch(network, 2) &&
               !NetworkManagerTestAccess::hasPeerToken(network, 2),
           "unadmitted punch and token expire after the punch timeout");
    expect(network.getRoster().size() == 1 && network.getRoster().front().id == 1,
           "timed-out PeerJoined leaves only the local host in the roster");

    network.shutdown();
    expect(network.startHost(0, true), "host restarts for rejected Hello regression");
    NetworkManagerTestAccess::enableNatTimeouts(network);

    auto injectPeerJoined = [&](PeerId peerId, const AdmissionToken& peerToken,
                                uint32_t host, uint16_t port) {
        NetworkCandidate joined;
        joined.type = CandidateType::Local;
        joined.host = host;
        joined.port = port;
        std::vector<uint8_t> encoded;
        if (!NatProtocol::encodeCandidates({joined}, encoded)) return false;
        NatProtocol::RendezvousPacket joinedPacket;
        joinedPacket.type = NatProtocol::RendezvousMessageType::PeerJoined;
        joinedPacket.payload.resize(20 + encoded.size());
        joinedPacket.payload[0] = static_cast<uint8_t>(peerId >> 24);
        joinedPacket.payload[1] = static_cast<uint8_t>(peerId >> 16);
        joinedPacket.payload[2] = static_cast<uint8_t>(peerId >> 8);
        joinedPacket.payload[3] = static_cast<uint8_t>(peerId);
        std::copy(peerToken.begin(), peerToken.end(), joinedPacket.payload.begin() + 4);
        std::copy(encoded.begin(), encoded.end(), joinedPacket.payload.begin() + 20);
        NetworkManagerTestAccess::handleRendezvous(network, joinedPacket);
        return NetworkManagerTestAccess::hasPendingPunch(network, peerId) &&
            NetworkManagerTestAccess::hasPeerToken(network, peerId);
    };

    auto connectRawClient = [&](ENetHost*& client, ENetPeer*& peer) {
        client = enet_host_create(
            nullptr, 1, static_cast<size_t>(NetworkChannel::Count), 0, 0);
        if (!client) return false;
        ENetAddress address{};
        if (enet_address_set_host(&address, "127.0.0.1") != 0) return false;
        address.port = network.getListenPort();
        peer = enet_host_connect(
            client, &address, static_cast<size_t>(NetworkChannel::Count), 0);
        if (!peer) return false;
        for (int attempt = 0; attempt < 300; ++attempt) {
            network.update(0.01f);
            ENetEvent event{};
            while (enet_host_service(client, &event, 1) > 0) {
                if (event.type == ENET_EVENT_TYPE_CONNECT) return true;
                if (event.type == ENET_EVENT_TYPE_RECEIVE)
                    enet_packet_destroy(event.packet);
                if (event.type == ENET_EVENT_TYPE_DISCONNECT) return false;
            }
        }
        return false;
    };
    auto sendRejectedHello = [&](ENetHost* client, ENetPeer* peer, uint32_t claimedPeerId) {
        ByteWriter writer;
        writer.writeU8(static_cast<uint8_t>(MessageType::Hello));
        writer.writeU8(2);
        writer.writeU32(0);
        AdmissionToken badToken{};
        badToken.fill(0x11);
        writer.data.insert(writer.data.end(), badToken.begin(), badToken.end());
        writer.writeU16(0);
        writer.writeU32(claimedPeerId);
        std::vector<uint8_t> encodedCandidates;
        NatProtocol::encodeCandidates({}, encodedCandidates);
        writer.data.insert(
            writer.data.end(), encodedCandidates.begin(), encodedCandidates.end());
        ENetPacket* hello = enet_packet_create(
            writer.data.data(), writer.data.size(), ENET_PACKET_FLAG_RELIABLE);
        if (!hello) return false;
        if (enet_peer_send(peer, static_cast<enet_uint8>(NetworkChannel::Reliable), hello) != 0) {
            enet_packet_destroy(hello);
            return false;
        }
        enet_host_flush(client);
        return true;
    };
    auto waitForDisconnect = [&](ENetHost* client) {
        for (int attempt = 0; attempt < 300; ++attempt) {
            network.update(0.01f);
            ENetEvent event{};
            bool disconnected = false;
            while (enet_host_service(client, &event, 1) > 0) {
                if (event.type == ENET_EVENT_TYPE_RECEIVE)
                    enet_packet_destroy(event.packet);
                if (event.type == ENET_EVENT_TYPE_DISCONNECT) disconnected = true;
            }
            if (disconnected) return true;
        }
        return false;
    };
    auto destroyRawClient = [](ENetHost*& client, ENetPeer*& peer) {
        if (peer) enet_peer_reset(peer);
        if (client) enet_host_destroy(client);
        peer = nullptr;
        client = nullptr;
    };

    AdmissionToken victimToken{};
    victimToken.fill(0x5a);
    ENetAddress loopback{};
    expect(enet_address_set_host(&loopback, "127.0.0.1") == 0,
           "loopback address resolves for PeerJoined candidates");
    expect(injectPeerJoined(2, victimToken, loopback.host, 40000),
           "victim peer is pending before the forged Hello");

    ENetHost* rawClient = nullptr;
    ENetPeer* rawPeer = nullptr;
    const bool attackerConnected = connectRawClient(rawClient, rawPeer);
    const bool forgedHelloSent = attackerConnected && sendRejectedHello(rawClient, rawPeer, 2);
    const bool attackerDropped = forgedHelloSent && waitForDisconnect(rawClient);
    expect(attackerConnected && forgedHelloSent && attackerDropped,
           "host rejects a Hello that claims another peer id with a bad token");
    expect(NetworkManagerTestAccess::hasPendingPunch(network, 2) &&
               NetworkManagerTestAccess::hasPeerToken(network, 2),
           "rejected Hello must not remove another pending peer's punch or token");
    destroyRawClient(rawClient, rawPeer);

    AdmissionToken localToken{};
    localToken.fill(0x6b);
    const bool localClientConnected = connectRawClient(rawClient, rawPeer);
    uint32_t localHost = 0;
    uint16_t localPort = 0;
    const bool sawLocalAddress = localClientConnected &&
        NetworkManagerTestAccess::firstPendingAdmissionAddress(network, localHost, localPort);
    expect(sawLocalAddress && injectPeerJoined(3, localToken, localHost, localPort),
           "rejected connection address is recorded as the local peer candidate");
    const bool localHelloSent = sawLocalAddress && sendRejectedHello(rawClient, rawPeer, 2);
    const bool localDropped = localHelloSent && waitForDisconnect(rawClient);
    expect(localHelloSent && localDropped,
           "host rejects the Hello from the address-bound pending peer");
    expect(!NetworkManagerTestAccess::hasPendingPunch(network, 3) &&
               !NetworkManagerTestAccess::hasPeerToken(network, 3),
           "rejected Hello cleans up only the peer bound to that connection address");
    expect(NetworkManagerTestAccess::hasPendingPunch(network, 2) &&
               NetworkManagerTestAccess::hasPeerToken(network, 2),
           "address-bound cleanup still leaves the unrelated pending peer intact");
    destroyRawClient(rawClient, rawPeer);

    network.shutdown();
    return failures == 0 ? 0 : 1;
}

int runNatCodecRegression() {
    using namespace NatProtocol;
    int failures = 0;
    auto expect = [&](bool condition, const char* name) {
        std::cout << "[NatCodecRegression] "
                  << (condition ? "PASS" : "FAIL") << ": " << name << "\n";
        if (!condition) ++failures;
    };

    const StunTransactionId transactionId{
        0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88, 0x99, 0xAA, 0xBB
    };
    const auto request = encodeStunBindingRequest(transactionId);
    expect(request.size() == 20 && request[0] == 0x00 && request[1] == 0x01 &&
               request[4] == 0x21 && request[5] == 0x12 &&
               std::equal(transactionId.begin(), transactionId.end(), request.begin() + 8),
           "RFC8489 Binding requestをnetwork byte orderで生成する");

    constexpr uint16_t mappedPort = 54321;
    constexpr std::array<uint8_t, 4> mappedIp{203, 0, 113, 7};
    const uint16_t xorPort = mappedPort ^ 0x2112u;
    std::vector<uint8_t> response{
        0x01, 0x01, 0x00, 0x14, 0x21, 0x12, 0xA4, 0x42
    };
    response.insert(response.end(), transactionId.begin(), transactionId.end());
    response.insert(response.end(), {0x80, 0x22, 0x00, 0x01, 0x99, 0x00, 0x00, 0x00});
    response.insert(response.end(), {
        0x00, 0x20, 0x00, 0x08, 0x00, 0x01,
        static_cast<uint8_t>(xorPort >> 8), static_cast<uint8_t>(xorPort),
        static_cast<uint8_t>(mappedIp[0] ^ 0x21u),
        static_cast<uint8_t>(mappedIp[1] ^ 0x12u),
        static_cast<uint8_t>(mappedIp[2] ^ 0xA4u),
        static_cast<uint8_t>(mappedIp[3] ^ 0x42u)
    });

    NetworkCandidate mapped;
    const auto stunResult =
        decodeStunBindingResponse(response.data(), response.size(), transactionId, mapped);
    std::array<uint8_t, 4> storedIp{};
    std::memcpy(storedIp.data(), &mapped.host, storedIp.size());
    expect(stunResult == DecodeResult::Ok && mapped.port == mappedPort &&
               mapped.type == CandidateType::ServerReflexive && storedIp == mappedIp,
           "未知属性を読み飛ばしIPv4 XOR-MAPPED-ADDRESSをENet表現へ復号する");

    auto wrongTransaction = transactionId;
    wrongTransaction[0] ^= 0xFFu;
    expect(decodeStunBindingResponse(response.data(), response.size(), wrongTransaction, mapped) ==
               DecodeResult::WrongTransaction,
           "異なるSTUN transaction IDを拒否する");
    expect(decodeStunBindingResponse(response.data(), response.size() - 1, transactionId, mapped) ==
               DecodeResult::InvalidLength,
           "切り詰められたSTUN応答を拒否する");
    auto ipv6Response = response;
    ipv6Response[33] = 0x02;
    expect(decodeStunBindingResponse(
               ipv6Response.data(), ipv6Response.size(), transactionId, mapped) ==
               DecodeResult::UnsupportedAddressFamily,
           "IPv6 XOR-MAPPED-ADDRESSを明示的に拒否する");

    uint32_t candidateHost = 0;
    std::memcpy(&candidateHost, mappedIp.data(), mappedIp.size());
    const std::vector<NetworkCandidate> sourceCandidates{
        {CandidateType::Local, candidateHost, 40000},
        {CandidateType::ServerReflexive, candidateHost, mappedPort}
    };
    std::vector<uint8_t> candidateBytes;
    std::vector<NetworkCandidate> decodedCandidates;
    expect(encodeCandidates(sourceCandidates, candidateBytes) &&
               decodeCandidates(candidateBytes.data(), candidateBytes.size(), decodedCandidates) ==
                   DecodeResult::Ok &&
               decodedCandidates == sourceCandidates,
           "候補一覧を境界検証付きで往復する");
    std::vector<NetworkCandidate> excessiveCandidates(MAX_CANDIDATES + 1);
    expect(!encodeCandidates(excessiveCandidates, candidateBytes),
           "上限を超える候補一覧を拒否する");

    RendezvousPacket rendezvous;
    rendezvous.type = RendezvousMessageType::CookieRequest;
    rendezvous.transactionId = 0x12345678u;
    rendezvous.payload.assign(16, 0x5Au);
    std::vector<uint8_t> rendezvousBytes;
    RendezvousPacket decodedRendezvous;
    expect(encodeRendezvousPacket(rendezvous, rendezvousBytes) &&
               decodeRendezvousPacket(
                   rendezvousBytes.data(), rendezvousBytes.size(), decodedRendezvous) ==
                   DecodeResult::Ok &&
               decodedRendezvous.transactionId == rendezvous.transactionId &&
               decodedRendezvous.payload == rendezvous.payload,
           "ランデブーフレームをnetwork byte orderで往復する");
    rendezvousBytes[4] = RENDEZVOUS_VERSION + 1;
    expect(decodeRendezvousPacket(
               rendezvousBytes.data(), rendezvousBytes.size(), decodedRendezvous) ==
               DecodeResult::UnsupportedVersion,
           "未知のランデブープロトコルversionを拒否する");

    PunchPacket punch;
    punch.type = PunchMessageType::Probe;
    punch.nonce = 0x0102030405060708ull;
    punch.senderPeerId = 42;
    punch.roomEpoch = 7;
    for (size_t i = 0; i < punch.token.size(); ++i) {
        punch.token[i] = static_cast<uint8_t>(i);
    }
    std::vector<uint8_t> punchBytes;
    PunchPacket decodedPunch;
    expect(encodePunchPacket(punch, punchBytes) &&
               decodePunchPacket(punchBytes.data(), punchBytes.size(), decodedPunch) ==
                   DecodeResult::Ok &&
               decodedPunch.nonce == punch.nonce && decodedPunch.token == punch.token &&
               decodedPunch.senderPeerId == punch.senderPeerId &&
               decodedPunch.roomEpoch == punch.roomEpoch,
           "参加token付きパンチpacketを境界検証付きで往復する");
    expect(decodePunchPacket(punchBytes.data(), punchBytes.size() - 1, decodedPunch) ==
               DecodeResult::Truncated,
           "切り詰められたパンチpacketを拒否する");

    return failures == 0 ? 0 : 1;
}

int runNetworkCoreRegression() {
    int failures = 0;
    auto expect = [&](bool condition, const char* message) {
        std::cout << "[NetworkCore] " << (condition ? "PASS: " : "FAIL: ")
                  << message << '\n' << std::flush;
        if (!condition) ++failures;
    };

    auto& network = NetworkManager::get();
    network.shutdown();
    const bool dedicatedStarted = network.startHost(0, false);
    const auto& dedicatedRoster = network.getRoster();
    expect(dedicatedStarted && network.getRole() == NetworkRole::Host &&
               network.getLocalPeerId() == 1 && !network.isLocalPlayer(),
           "dedicated host reserves PeerId 1 and is not a player");
    expect(dedicatedRoster.size() == 1 && dedicatedRoster.front().isHost &&
               !dedicatedRoster.front().isPlayer,
           "dedicated host roster entry preserves the non-player flag");

    auto connectRawClient = [&](ENetHost*& client, ENetPeer*& peer) {
        client = enet_host_create(
            nullptr, 1, static_cast<size_t>(NetworkChannel::Count), 0, 0);
        if (!client) return false;
        ENetAddress address{};
        if (enet_address_set_host(&address, "127.0.0.1") != 0) return false;
        address.port = network.getListenPort();
        peer = enet_host_connect(
            client, &address, static_cast<size_t>(NetworkChannel::Count), 0);
        if (!peer) return false;

        for (int attempt = 0; attempt < 300; ++attempt) {
            network.update(0.01f);
            ENetEvent event{};
            while (enet_host_service(client, &event, 1) > 0) {
                if (event.type == ENET_EVENT_TYPE_CONNECT) return true;
                if (event.type == ENET_EVENT_TYPE_RECEIVE)
                    enet_packet_destroy(event.packet);
                if (event.type == ENET_EVENT_TYPE_DISCONNECT) return false;
            }
        }
        return false;
    };
    auto makeHello = [](uint8_t version) {
        ByteWriter writer;
        writer.writeU8(static_cast<uint8_t>(MessageType::Hello));
        writer.writeU8(version);
        writer.writeU32(0);
        const AdmissionToken token{};
        writer.data.insert(writer.data.end(), token.begin(), token.end());
        writer.writeU16(0);
        writer.writeU32(0);
        std::vector<uint8_t> candidates;
        NatProtocol::encodeCandidates({}, candidates);
        writer.data.insert(writer.data.end(), candidates.begin(), candidates.end());
        return writer.data;
    };
    auto sendRawHello = [](ENetHost* client, ENetPeer* peer,
                           const std::vector<uint8_t>& hello) {
        ENetPacket* packet = enet_packet_create(
            hello.data(), hello.size(), ENET_PACKET_FLAG_RELIABLE);
        if (!packet) return false;
        if (enet_peer_send(peer,
                           static_cast<enet_uint8>(NetworkChannel::Reliable),
                           packet) != 0) {
            enet_packet_destroy(packet);
            return false;
        }
        enet_host_flush(client);
        return true;
    };
    auto destroyRawClient = [](ENetHost*& client, ENetPeer*& peer) {
        if (peer) enet_peer_reset(peer);
        if (client) enet_host_destroy(client);
        peer = nullptr;
        client = nullptr;
    };

    ENetHost* rawClient = nullptr;
    ENetPeer* rawPeer = nullptr;
    const bool oldClientConnected = connectRawClient(rawClient, rawPeer);
    bool oldClientWelcomed = false;
    bool oldClientDisconnected = false;
    if (oldClientConnected && sendRawHello(rawClient, rawPeer, makeHello(1))) {
        for (int attempt = 0; attempt < 300 && !oldClientDisconnected; ++attempt) {
            network.update(0.01f);
            ENetEvent event{};
            while (enet_host_service(rawClient, &event, 1) > 0) {
                if (event.type == ENET_EVENT_TYPE_RECEIVE) {
                    oldClientWelcomed = oldClientWelcomed ||
                        (event.packet->dataLength > 0 &&
                         event.packet->data[0] ==
                             static_cast<uint8_t>(MessageType::Welcome));
                    enet_packet_destroy(event.packet);
                } else if (event.type == ENET_EVENT_TYPE_DISCONNECT) {
                    oldClientDisconnected = true;
                }
            }
        }
    }
    expect(oldClientConnected && oldClientDisconnected && !oldClientWelcomed &&
               network.getRoster().size() == 1 && !network.hasPeers(),
           "direct host rejects an old game protocol version before admission");
    destroyRawClient(rawClient, rawPeer);

    const bool validClientConnected = connectRawClient(rawClient, rawPeer);
    bool sawWelcomePeerTwo = false;
    bool decodedRoster = false;
    bool rosterHostIsNonPlayer = false;
    bool rosterClientIsPlayer = false;
    if (validClientConnected && sendRawHello(rawClient, rawPeer, makeHello(2))) {
        for (int attempt = 0; attempt < 300 && !decodedRoster; ++attempt) {
            network.update(0.01f);
            ENetEvent event{};
            while (enet_host_service(rawClient, &event, 1) > 0) {
                if (event.type != ENET_EVENT_TYPE_RECEIVE) continue;
                if (event.packet->dataLength == 0) {
                    enet_packet_destroy(event.packet);
                    continue;
                }
                ByteReader reader{event.packet->data + 1,
                                  event.packet->dataLength - 1};
                const auto type =
                    static_cast<MessageType>(event.packet->data[0]);
                if (type == MessageType::Welcome) {
                    uint32_t assignedId = 0;
                    sawWelcomePeerTwo = reader.readU32(assignedId) && assignedId == 2;
                } else if (type == MessageType::Roster) {
                    uint32_t count = 0;
                    bool valid = reader.readU32(count) && count == 2;
                    for (uint32_t index = 0; index < count && valid; ++index) {
                        uint32_t id = 0, endpointHost = 0;
                        uint16_t listenPort = 0;
                        float cpuScore = 0.0f, latencyMs = 0.0f;
                        uint8_t isHost = 0, isPlayer = 0;
                        valid = reader.readU32(id) && reader.readU32(endpointHost) &&
                            reader.readU16(listenPort);
                        if (valid && reader.remaining >= 1) {
                            const size_t candidateBytes =
                                1 + static_cast<size_t>(reader.p[0]) * 7;
                            valid = candidateBytes <= reader.remaining;
                            if (valid) {
                                reader.p += candidateBytes;
                                reader.remaining -= candidateBytes;
                            }
                        } else {
                            valid = false;
                        }
                        if (valid && reader.remaining >= AdmissionToken{}.size()) {
                            reader.p += AdmissionToken{}.size();
                            reader.remaining -= AdmissionToken{}.size();
                        } else {
                            valid = false;
                        }
                        valid = valid && reader.readF32(cpuScore) &&
                            reader.readF32(latencyMs) && reader.readU8(isHost) &&
                            reader.readU8(isPlayer);
                        if (id == 1)
                            rosterHostIsNonPlayer = isHost != 0 && isPlayer == 0;
                        if (id == 2)
                            rosterClientIsPlayer = isHost == 0 && isPlayer != 0;
                    }
                    uint32_t nextPeerId = 0;
                    decodedRoster = valid && reader.readU32(nextPeerId) &&
                        nextPeerId == 3 && reader.remaining == 0;
                }
                enet_packet_destroy(event.packet);
            }
        }
    }
    expect(validClientConnected && sawWelcomePeerTwo && decodedRoster &&
               rosterHostIsNonPlayer && rosterClientIsPlayer,
           "roster round-trip preserves dedicated and player participation flags");
    {
        auto replicationSystem = std::make_shared<System>();
        auto replicationWorkspace = std::make_shared<Workspace>();
        auto users = std::make_shared<Users>();
        replicationSystem->addChild(replicationWorkspace);
        replicationSystem->addChild(users);
        ReplicationManager replication(
            replicationWorkspace, nullptr, replicationSystem.get());
        replication.update(0.01f, nullptr);
        expect(!users->children.contains("User_1") &&
                   !replicationWorkspace->children.contains("PlayerCharacter_1") &&
                   users->children.contains("User_2") &&
                   replicationWorkspace->children.contains("PlayerCharacter_2"),
               "replication excludes the dedicated peer and creates the player identity");
    }
    if (rawPeer) {
        enet_peer_disconnect(rawPeer, 0);
        enet_host_flush(rawClient);
        bool disconnected = false;
        for (int attempt = 0; attempt < 300 && !disconnected; ++attempt) {
            network.update(0.01f);
            ENetEvent event{};
            while (enet_host_service(rawClient, &event, 1) > 0) {
                if (event.type == ENET_EVENT_TYPE_RECEIVE)
                    enet_packet_destroy(event.packet);
                if (event.type == ENET_EVENT_TYPE_DISCONNECT)
                    disconnected = true;
            }
        }
    }
    destroyRawClient(rawClient, rawPeer);

    {
        LuauEngine engine;
        auto system = std::make_shared<System>();
        auto workspace = std::make_shared<Workspace>();
        system->UseNetwork = true;
        system->addChild(workspace);

        auto serverScript = std::make_shared<Script>();
        serverScript->Name = "DedicatedServerScript";
        serverScript->Source = "local serverOnly = true";
        auto localScript = std::make_shared<LocalScript>();
        localScript->Name = "DedicatedLocalScript";
        localScript->Source = "local clientOnly = true";
        workspace->addChild(serverScript);
        workspace->addChild(localScript);

        engine.setWorkspace(workspace);
        engine.setSystem(system.get());
        engine.executeWorkspaceScripts(*workspace);
        expect(serverScript->Completed && !localScript->Completed &&
                   localScript->Coroutine == nullptr,
               "dedicated host executes Script and skips LocalScript");
    }
    network.shutdown();
    expect(network.getRole() == NetworkRole::Offline && !network.isActive(),
           "dedicated host shuts down cleanly after direct clients leave");

    {
        LuauEngine engine;
        auto system = std::make_shared<System>();
        auto workspace = std::make_shared<Workspace>();
        system->addChild(workspace);
        auto user = std::make_shared<User>(std::make_unique<NullInputBackend>());
        system->addChild(user);
        user->initializeInventory();

        engine.setWorkspace(workspace);
        engine.setSystem(system.get());
        bool eventSawInitialPosition = false;
        const auto oldLogHook = g_luauLogHook;
        g_luauLogHook = [&](const std::string& message) {
            if (message.find("[NetworkCoreSpawnEvent]") != std::string::npos)
                eventSawInitialPosition = true;
        };
        engine.setGlobalInstance("User", user);
        auto listener = std::make_shared<Script>();
        listener->Name = "InitialSpawnListener";
        listener->Source =
            "User.CharacterAdded:Connect(function(character) "
            "if character.Position.x == 12 and character.Position.y == 34 and "
            "character.Position.z == -56 then print('[NetworkCoreSpawnEvent]') end end)";
        workspace->addChild(listener);
        expect(engine.execute(*listener),
               "CharacterAdded position listener starts successfully");

        const Vector3 initialPosition(12.0f, 34.0f, -56.0f);
        user->spawnCharacter(system.get(), workspace.get(), initialPosition);
        expect(user->character &&
                   positionDistance(user->character->getWorldPosition(), initialPosition) < 1e-5f,
               "spawnCharacter applies the requested initial model position");
        expect(eventSawInitialPosition,
               "CharacterAdded observes the requested position before firing");
        g_luauLogHook = oldLogHook;
    }

    std::cout << "[NetworkCore] failures=" << failures
              << " result=" << (failures == 0 ? "PASS" : "FAIL") << '\n';
    return failures == 0 ? 0 : 1;
}

int runWorldMappingPathRegression() {
    int failures = 0;
    auto expect = [&](bool condition, const char* message) {
        std::cout << "[WorldMappingPath] " << (condition ? "PASS: " : "FAIL: ")
                  << message << '\n';
        if (!condition) ++failures;
    };

    auto workspace = std::make_shared<Workspace>();
    workspace->Name = "WorldMappingWorkspace";
    auto user = std::make_shared<User>(std::make_unique<NullInputBackend>());
    ReplicationManager replication(workspace, user, nullptr);

    auto normal = std::make_shared<Cube>(Vector3(0, 2, 0), Vector3(2, 2, 2));
    normal->Name = "MappedCube";
    normal->Anchored = false;
    normal->CanCollide = true;
    workspace->addChild(normal);

    auto overlong = std::make_shared<Cube>(Vector3(4, 2, 0), Vector3(2, 2, 2));
    overlong->Name = std::string(
        static_cast<std::size_t>(std::numeric_limits<std::uint16_t>::max()) + 1,
        'A');
    overlong->Anchored = false;
    overlong->CanCollide = true;
    workspace->addChild(overlong);

    int overlongErrors = 0;
    const auto previousLogHook = g_logHook;
    g_logHook = [&](const std::string& message) {
        if (message.find("WorldMapping path longer than") != std::string::npos)
            ++overlongErrors;
        if (previousLogHook) previousLogHook(message);
    };

    ReplicationTestAccess::hostRescanWorld(replication);
    const std::vector<std::uint8_t> payload =
        ReplicationTestAccess::encodeWorldMapping(replication);
    g_logHook = previousLogHook;

    expect(overlongErrors >= 1,
           "over-long WorldMapping paths are rejected with an error");
    expect(payload.size() > 5, "WorldMapping payload contains the type and count");

    ByteReader reader{payload.data() + 1, payload.size() - 1};
    uint32_t count = 0;
    expect(reader.readU32(count) && count == 1,
           "encoded WorldMapping count excludes the over-long path");

    uint32_t id = 0;
    uint16_t pathLen = 0;
    std::string path;
    const bool entryOk = reader.readU32(id) && reader.readU16(pathLen) &&
        reader.remaining >= pathLen;
    if (entryOk) {
        path.assign(reinterpret_cast<const char*>(reader.p), pathLen);
        reader.p += pathLen;
        reader.remaining -= pathLen;
    }
    expect(entryOk && path == "MappedCube" && reader.remaining == 0,
           "encoded WorldMapping stays aligned after skipping the over-long path");

    auto clientWorkspace = std::make_shared<Workspace>();
    clientWorkspace->Name = "WorldMappingClient";
    auto clientCube = std::make_shared<Cube>(Vector3(0, 2, 0), Vector3(2, 2, 2));
    clientCube->Name = "MappedCube";
    clientCube->Anchored = false;
    clientWorkspace->addChild(clientCube);
    ReplicationManager clientReplication(clientWorkspace, user, nullptr);
    ReplicationTestAccess::clientApplyWorldMapping(clientReplication, payload);
    expect(ReplicationTestAccess::clientHasObject(clientReplication, id) &&
               clientCube->Anchored,
           "client applies the remaining aligned WorldMapping entry");

    return failures == 0 ? 0 : 1;
}
