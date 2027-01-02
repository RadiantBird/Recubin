#include "tests/test_helpers.hpp"
#include "tests/test_api.hpp"

void collectBaseCubes(const std::shared_ptr<Instance>& instance,
                      std::vector<std::shared_ptr<BaseCube>>& cubes) {
    if (!instance) return;
    if (auto cube = std::dynamic_pointer_cast<BaseCube>(instance)) cubes.push_back(cube);
    for (const auto& [name, child] : instance->getChildren()) {
        (void)name;
        collectBaseCubes(child, cubes);
    }
}

int runWeldRegression(const std::shared_ptr<Workspace>& workspace) {
    struct PoseSample {
        std::shared_ptr<BaseCube> cube;
        Vector3 position;
    };

    std::vector<std::shared_ptr<BaseCube>> allCubes;
    collectBaseCubes(workspace, allCubes);

    std::unordered_set<BaseCube*> visited;
    std::vector<PoseSample> samples;
    size_t assemblyCount = 0;
    for (const auto& cube : allCubes) {
        if (!cube->Anchored || visited.contains(cube.get())) continue;
        auto assembly = Weld::collectAssembly(cube, *workspace);
        if (assembly.size() < 2) continue;

        ++assemblyCount;
        std::cout << "[WeldRegression] anchored assembly root=" << cube->Name
                  << " members=" << assembly.size() << "\n";
        for (const auto& member : assembly) {
            if (!member || !visited.insert(member.get()).second) continue;
            samples.push_back({member, member->getWorldPosition()});
        }
    }

    if (samples.empty()) {
        std::cout << "[WeldRegression] No anchored Weld assembly found.\n";
        return 2;
    }

    workspace->initPhysics();
    auto* physics = workspace->getPhysicsEngine();
    float overallMaxDelta = 0.0f;
    for (int frame = 1; frame <= 3; ++frame) {
        physics->update(*workspace, 1.0f / 60.0f);

        float maxDelta = 0.0f;
        const PoseSample* worst = nullptr;
        for (const auto& sample : samples) {
            const float delta = positionDistance(sample.position, sample.cube->getWorldPosition());
            if (delta > maxDelta) {
                maxDelta = delta;
                worst = &sample;
            }
        }
        overallMaxDelta = std::max(overallMaxDelta, maxDelta);
        std::cout << "[WeldRegression] frame=" << frame << " maxPositionDelta=" << maxDelta;
        if (worst) {
            const auto now = worst->cube->getWorldPosition();
            std::cout << " cube=" << worst->cube->Name
                      << " before=[" << worst->position.x << ',' << worst->position.y << ',' << worst->position.z << ']'
                      << " after=[" << now.x << ',' << now.y << ',' << now.z << ']';
            if (physics->hasBody(*worst->cube)) {
                const CFrame bodyPose = physics->getMemberWorldCFrame(*worst->cube);
                std::cout << " body=[" << bodyPose.Position.x << ',' << bodyPose.Position.y << ',' << bodyPose.Position.z << ']'
                          << " bodyQ=[" << bodyPose.Rotation.x << ',' << bodyPose.Rotation.y << ','
                          << bodyPose.Rotation.z << ',' << bodyPose.Rotation.w << ']';
            }
        }
        std::cout << "\n";
    }

    std::cout << "[WeldRegression] assemblies=" << assemblyCount
              << " sampledCubes=" << samples.size() << "\n";
    if (overallMaxDelta > 0.001f) {
        std::cout << "[WeldRegression] FAIL: anchored assembly moved by "
                  << overallMaxDelta << " studs.\n";
        return 1;
    }
    std::cout << "[WeldRegression] PASS\n";
    return 0;
}

static std::shared_ptr<Workspace> loadMotorCarScene(int substeps) {
    std::ostringstream yaml;
    yaml << "recubin:\n  type: scene\n  version: 0\nRoot:\n  Children:\n    - ClassName: Workspace\n      Name: Workspace\n"
            "      Properties:\n        Gravity: [0, -196.2, 0]\n";
    if (substeps >= 0) yaml << "        PhysicsSubsteps: " << substeps << "\n";
    yaml << "      Children:\n        - ClassName: Cube\n          Name: Floor\n          Properties:\n"
            "            Position: [0, -0.5, 0]\n            Size: [2000, 1, 2000]\n            Anchored: true\n"
            "        - ClassName: Model\n          Name: Car\n          Children:\n            - ClassName: Cube\n"
            "              Name: Chassis\n              Properties:\n                Position: [0, 4, 0]\n"
            "                Size: [20, 2, 10]\n                Anchored: false\n              Children:\n";
    const float xs[4] = {-8.0f, 8.0f, -8.0f, 8.0f};
    const float zs[4] = {5.0f, 5.0f, -5.0f, -5.0f};
    const float speeds[4] = {15.0f, 15.0f, 5.0f, 5.0f}; // 左右の速度差で前進しながら旋回する
    for (int i = 0; i < 4; ++i) {
        yaml << "                - {ClassName: Attachment, Name: A" << i << ", Properties: {Position: [" << xs[i]
             << ", -0.5, " << zs[i] << "]}}\n";
        yaml << "                - {ClassName: Motor, Name: M" << i << ", Properties: {Cube0: Car\\Chassis, Cube1: Car\\W" << i
             << ", Attachment0: A" << i << ", Attachment1: Attachment, Axis: [0, 0, 1], DriveVelocity: " << speeds[i]
             << ", MaxForce: 1000}}\n";
    }
    for (int i = 0; i < 4; ++i) {
        const float side = zs[i] > 0.0f ? 1.0f : -1.0f;
        yaml << "            - ClassName: Cylinder\n              Name: W" << i << "\n              Properties: {Position: ["
             << xs[i] << ", 3.5, " << zs[i] + 0.5f * side
             << "], Size: [4, 1, 4], Rotation: [0.7071068, 0, 0, 0.7071068], Anchored: false, MassDensity: 1}\n"
             << "              Children:\n                - {ClassName: Attachment, Name: Attachment, Properties: {Position: [0, "
             << -0.5f * side << ", 0]}}\n";
    }
    const auto path = std::filesystem::temp_directory_path() / "recubin_motor_axle_regression.yaml";
    {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out << yaml.str();
    }
    auto root = SceneLoader::loadScene(path.string());
    std::error_code removeError;
    std::filesystem::remove(path, removeError);
    std::shared_ptr<Workspace> workspace;
    if (root) {
        for (auto& [name, child] : root->getChildren())
            if (child->IsA("Workspace")) workspace = std::static_pointer_cast<Workspace>(child);
    }
    if (workspace) workspace->initPhysics();
    return workspace;
}

// 車体から見た車輪の軸の、今の最大の傾き(度)
static float motorCarAxleTilt(Workspace& workspace) {
    auto car = workspace.getChildren().at("Car");
    auto chassis = std::dynamic_pointer_cast<BaseCube>(car->getChildren().at("Chassis"));
    const CFrame inverse = chassis->getWorldCFrame().inverse();
    float maxTilt = 0.0f;
    for (int i = 0; i < 4; ++i) {
        auto wheel = std::dynamic_pointer_cast<BaseCube>(car->getChildren().at("W" + std::to_string(i)));
        const CFrame local = inverse * wheel->getWorldCFrame();
        const float alignment = std::min(1.0f, std::abs(local.Rotation.rotate(Vector3(0.0f, 1.0f, 0.0f)).z));
        maxTilt = std::max(maxTilt, std::acos(alignment) * 57.29578f);
    }
    return maxTilt;
}

// 5秒走らせたときの車輪の軸の最大の傾き(度)
static float measureMotorAxleTilt(int substeps, int& loadedSubsteps) {
    constexpr float DT = 1.0f / 60.0f;
    auto workspace = loadMotorCarScene(substeps);
    loadedSubsteps = workspace ? workspace->PhysicsSubsteps : -1;
    Physics* physics = workspace ? workspace->getPhysicsEngine() : nullptr;
    if (!physics) return -1.0f;
    float maxTilt = 0.0f;
    for (int frame = 0; frame < 300; ++frame) {
        physics->update(*workspace, DT);
        maxTilt = std::max(maxTilt, motorCarAxleTilt(*workspace));
    }
    return maxTilt;
}

int runMotorAxleRegression() {
    int failures = 0;
    auto expect = [&](bool ok, const char* message) {
        std::cout << "[MotorAxleRegression] " << (ok ? "PASS: " : "FAIL: ") << message << '\n';
        if (!ok) ++failures;
    };
    int loaded4 = 0, loadedDefault = 0, loaded16 = 0;
    const float tilt4 = measureMotorAxleTilt(4, loaded4);
    const float tiltDefault = measureMotorAxleTilt(-1, loadedDefault);
    const float tilt16 = measureMotorAxleTilt(16, loaded16);
    std::cout << "[MotorAxleRegression] maxTilt substeps4=" << tilt4 << " default(" << loadedDefault << ")="
              << tiltDefault << " substeps16=" << tilt16 << '\n';
    expect(loaded4 == 4 && loaded16 == 16 && loadedDefault == Workspace::DEFAULT_PHYSICS_SUBSTEPS,
           "Workspace.PhysicsSubsteps loads from YAML and defaults to 8");
    expect(tilt4 > 0.0f && tiltDefault > 0.0f && tilt16 > 0.0f, "the motor car scene simulates");
    expect(tiltDefault < 3.5f && tiltDefault < tilt4, "the default substeps keep light wheels straighter than 4 substeps");
    expect(tilt16 < 1.5f, "16 substeps keep light wheels on their axles");

    // 走行中にMotorのnative jointが作り直されない(Attachmentの丸め誤差を変更と見なさない)
    {
        constexpr float DT = 1.0f / 60.0f;
        auto workspace = loadMotorCarScene(-1);
        Physics* physics = workspace ? workspace->getPhysicsEngine() : nullptr;
        if (!physics) return failures;
        auto chassis = std::dynamic_pointer_cast<BaseCube>(
            workspace->getChildren().at("Car")->getChildren().at("Chassis"));
        auto motor = std::static_pointer_cast<Motor>(chassis->getChildren().at("M0"));
        for (int frame = 0; frame < 10; ++frame) physics->update(*workspace, DT);
        const PhysicsConstraintHandle first = motor->getConstraintHandle();
        int recreated = 0;
        for (int frame = 0; frame < 300; ++frame) {
            physics->update(*workspace, DT);
            if (!(motor->getConstraintHandle() == first)) ++recreated;
        }
        std::cout << "[MotorAxleRegression] motor joint recreated in " << recreated << " of 300 frames\n";
        expect(first && recreated == 0, "driving does not recreate the motor joints every step");
    }

    // 走行中(旋回の負荷で車輪が傾いている間)に車体のボディが作り直される(着席でのWeld合成・
    // 主導権の切り替えでのAnchored切替と同じ)。Motorの関節も作り直されるが、そのときの傾きを
    // 新しい基準として取り込まず、止めれば元の軸へ戻る
    {
        constexpr float DT = 1.0f / 60.0f;
        auto workspace = loadMotorCarScene(4); // 傾きが大きく出る設定で、取り込まれないことを確かめる
        Physics* physics = workspace ? workspace->getPhysicsEngine() : nullptr;
        expect(physics != nullptr, "the rebuild scene simulates");
        if (!physics) return failures;
        auto car = workspace->getChildren().at("Car");
        auto chassis = std::dynamic_pointer_cast<BaseCube>(car->getChildren().at("Chassis"));
        std::vector<std::shared_ptr<Motor>> motors;
        for (auto& [name, child] : chassis->getChildren())
            if (child->IsA("Motor")) motors.push_back(std::static_pointer_cast<Motor>(child));
        float tiltAtRebuild = 0.0f;
        float restTilt = 0.0f;
        for (int cycle = 0; cycle < 6; ++cycle) {
            for (size_t i = 0; i < motors.size(); ++i) motors[i]->setDriveVelocity(i < 2 ? 15.0f : 5.0f);
            for (int frame = 0; frame < 120; ++frame) physics->update(*workspace, DT);
            tiltAtRebuild = std::max(tiltAtRebuild, motorCarAxleTilt(*workspace));
            chassis->setAnchored(true);
            chassis->setAnchored(false);
            for (auto& motor : motors) motor->setDriveVelocity(0.0f);
            for (int frame = 0; frame < 90; ++frame) physics->update(*workspace, DT);
            restTilt = motorCarAxleTilt(*workspace);
        }
        std::cout << "[MotorAxleRegression] rebuild tiltAtRebuild=" << tiltAtRebuild << " restTilt=" << restTilt << '\n';
        expect(tiltAtRebuild > 0.5f, "the wheels are tilted by the turning load when the body is rebuilt (precondition)");
        expect(restTilt < 0.5f, "rebuilding the joints does not bake the momentary tilt into the axle");
    }
    return failures;
}

int runMotorServoRegression() {
    int failures = 0;
    auto expect = [&](bool condition, const char* message) {
        std::cout << "[MotorServo] " << (condition ? "PASS: " : "FAIL: ") << message << '\n';
        if (!condition) ++failures;
    };

    auto workspace = std::make_shared<Workspace>();
    workspace->Name = "MotorServoWorkspace";
    auto anchor = std::make_shared<Cube>(Vector3(0, 100, 0), Vector3(2, 2, 2));
    anchor->Name = "ServoAnchor";
    anchor->Anchored = true;
    auto rotor = std::make_shared<Cube>(Vector3(4, 100, 0), Vector3(4, 1, 1));
    rotor->Name = "ServoRotor";
    workspace->addChild(anchor);
    workspace->addChild(rotor);
    auto motor = std::make_shared<Motor>(anchor, rotor);
    motor->Name = "ServoMotor";
    motor->Axis = Vector3(0, 0, 1);
    motor->DriveVelocity = 3.0f;
    motor->MaxForce = 100000.0f;
    motor->Servo = true;
    motor->TargetAngle = 45.0f;
    workspace->addChild(motor);
    workspace->initPhysics();
    auto* physics = workspace->getPhysicsEngine();
    if (!physics || !physics->isAvailable()) {
        expect(false, "physics backend is available");
        return 1;
    }
    physics->setGravityEnabled(*rotor, false);

    // 回転軸(Z)周りの角度[度]。+Zの右ねじ方向が正
    auto rotorAngle = [&]() {
        const Vector3 x = rotor->getWorldCFrame().Rotation.rotate(Vector3(1, 0, 0));
        return std::atan2(x.y, x.x) * 180.0f / 3.14159265f;
    };
    auto run = [&](int steps) {
        for (int i = 0; i < steps; ++i) physics->update(*workspace, 1.0f / 60.0f);
    };

    run(180);
    expect(std::abs(rotorAngle() - 45.0f) < 2.0f,
           "Servo drives the hinge to a positive TargetAngle");

    motor->setTargetAngle(-90.0f);
    run(240);
    expect(std::abs(rotorAngle() + 90.0f) < 2.0f,
           "Changing TargetAngle moves the Servo to the new angle (negative direction)");

    // 重力に逆らって角度を維持する
    physics->setGravityEnabled(*rotor, true);
    motor->setTargetAngle(0.0f);
    run(300);
    expect(std::abs(rotorAngle()) < 3.0f,
           "Servo holds TargetAngle against gravity");

    // MaxForce=0ではトルクが出ず、重力で目標から外れる
    motor->setMaxForce(0.0f);
    run(120);
    expect(std::abs(rotorAngle()) > 10.0f,
           "Servo with MaxForce 0 cannot hold the angle");
    motor->setMaxForce(100000.0f);
    run(300);
    expect(std::abs(rotorAngle()) < 3.0f,
           "Servo recovers the angle once MaxForce is restored");

    // Servo無効時は従来のDriveVelocity連続回転に戻る
    physics->setGravityEnabled(*rotor, false);
    motor->setServo(false);
    motor->setDriveVelocity(2.0f);
    const float before = rotorAngle();
    run(30);
    const float after = rotorAngle();
    expect(after - before > 20.0f,
           "Disabling Servo restores continuous DriveVelocity rotation");
    return failures == 0 ? 0 : 1;
}

int runSpringPrismaticRegression() {
    int failures = 0;
    auto expect = [&](bool condition, const char* message) {
        std::cout << "[SpringPrismatic] " << (condition ? "PASS: " : "FAIL: ") << message << '\n';
        if (!condition) ++failures;
    };

    // ---- スキーマ / clone / 生成 ----
    {
        auto spring = std::dynamic_pointer_cast<Spring>(SceneLoader::createInstance("Spring"));
        auto prismatic = std::dynamic_pointer_cast<PrismaticConstraint>(
            SceneLoader::createInstance("PrismaticConstraint"));
        expect(spring && prismatic, "SceneLoader creates Spring and PrismaticConstraint");
        if (!spring || !prismatic) return 1;
        expect(spring->IsA("PhysicsConstraint") && prismatic->IsA("PhysicsConstraint") &&
                   spring->getClassName() == "Spring" &&
                   prismatic->getClassName() == "PrismaticConstraint",
               "class names and IsA chain");
        expect(spring->Visible && spring->Coils == 8 && spring->Radius == 0.5f &&
                   spring->Thickness == 0.1f && spring->FreeLength == 0.0f,
               "Spring defaults");
        expect(prismatic->Axis == Vector3(0, 1, 0) && !prismatic->LimitsEnabled,
               "PrismaticConstraint defaults");

        spring->setProperty("Stiffness", YAML::Node(123.0f));
        spring->setProperty("Visible", YAML::Node(false));
        spring->setProperty("Coils", YAML::Node(5));
        auto springCopy = std::dynamic_pointer_cast<Spring>(spring->clone());
        expect(springCopy && springCopy->Stiffness == 123.0f && !springCopy->Visible &&
                   springCopy->Coils == 5,
               "Spring.clone() copies schema properties");

        YAML::Node axisNode;
        axisNode.push_back(1.0f); axisNode.push_back(0.0f); axisNode.push_back(0.0f);
        prismatic->setProperty("Axis", axisNode);
        prismatic->setProperty("LimitsEnabled", YAML::Node(true));
        prismatic->setProperty("LowerLimit", YAML::Node(-2.0f));
        prismatic->setProperty("UpperLimit", YAML::Node(3.0f));
        auto prismaticCopy = std::dynamic_pointer_cast<PrismaticConstraint>(prismatic->clone());
        expect(prismaticCopy && prismaticCopy->Axis == Vector3(1, 0, 0) &&
                   prismaticCopy->LimitsEnabled && prismaticCopy->LowerLimit == -2.0f &&
                   prismaticCopy->UpperLimit == 3.0f,
               "PrismaticConstraint.clone() copies schema properties");

        YAML::Emitter out;
        SceneLoader::emitNode(out, spring.get());
        const std::string emitted = out.c_str();
        expect(emitted.find("Spring") != std::string::npos &&
                   emitted.find("Stiffness") != std::string::npos &&
                   emitted.find("Coils") != std::string::npos &&
                   emitted.find("Visible") != std::string::npos,
               "Spring YAML emits ClassName and schema properties");
    }

    // ---- コイル頂点生成 ----
    {
        std::vector<float> verts;
        const Vector3 p0(1, 2, 3), p1(1, 12, 3);
        SpringHelix::build(p0, p1, 0.5f, 8, 12, verts);
        const size_t expected = static_cast<size_t>(8 * 12 + 3) * 3;
        bool endpoints = verts.size() == expected &&
            verts[0] == p0.x && verts[1] == p0.y && verts[2] == p0.z &&
            verts[verts.size() - 3] == p1.x && verts[verts.size() - 2] == p1.y &&
            verts[verts.size() - 1] == p1.z;
        expect(endpoints, "helix vertex count and both endpoints match");
        float maxRadial = 0.0f;
        for (size_t i = 0; i + 2 < verts.size(); i += 3) {
            const float dx = verts[i] - p0.x, dz = verts[i + 2] - p0.z;
            maxRadial = std::max(maxRadial, std::sqrt(dx * dx + dz * dz));
        }
        expect(maxRadial <= 0.5f + 1.0e-3f && maxRadial > 0.45f,
               "helix stays within Radius and reaches it");
        SpringHelix::build(p0, p0, 0.5f, 8, 12, verts);
        expect(verts.size() == 6, "zero-length spring falls back to a straight pair");
    }

    // ---- Luau Instance.new / プロパティ ----
    {
        auto system = std::make_shared<System>();
        auto luaWorkspace = std::make_shared<Workspace>();
        system->addChild(luaWorkspace);
        auto script = std::make_shared<Script>();
        script->Name = "SpringLua";
        script->Source =
            "local s = Instance.new(\"Spring\") "
            "s.Stiffness = 42 s.Coils = 3 s.Visible = false "
            "local p = Instance.new(\"PrismaticConstraint\") "
            "p.LimitsEnabled = true p.LowerLimit = -1 "
            "print(\"[SpringPrismaticLua] \" .. s.Stiffness .. \" \" .. s.Coils .. \" \" "
            ".. tostring(s.Visible) .. \" \" .. tostring(p.LimitsEnabled) .. \" \" .. p.LowerLimit)";
        luaWorkspace->addChild(script);
        LuauEngine engine;
        engine.setWorkspace(luaWorkspace);
        engine.setSystem(system.get());
        const auto oldLogHook = g_luauLogHook;
        std::string captured;
        g_luauLogHook = [&](const std::string& message) {
            if (message.find("[SpringPrismaticLua]") != std::string::npos) captured = message;
        };
        const bool started = engine.execute(*script);
        g_luauLogHook = oldLogHook;
        expect(started && captured.find("42 3 false true -1") != std::string::npos,
               "Luau Instance.new and property get/set for both classes");
    }

    // ---- 物理 ----
    auto workspace = std::make_shared<Workspace>();
    workspace->Name = "SpringPrismaticWorkspace";
    auto makeCube = [&](const char* name, const Vector3& position, bool anchored) {
        auto cube = std::make_shared<Cube>(position, Vector3(2, 2, 2));
        cube->Name = name;
        cube->Anchored = anchored;
        workspace->addChild(cube);
        return cube;
    };
    auto anchorA = makeCube("SpringAnchorA", {0, 100, 0}, true);
    auto bobA = makeCube("SpringBobA", {0, 95, 0}, false);
    auto anchorB = makeCube("SpringAnchorB", {40, 100, 0}, true);
    auto bobB = makeCube("SpringBobB", {40, 99, 0}, false);   // 中心間距離1（圧縮）
    auto anchorC = makeCube("SpringAnchorC", {80, 100, 0}, true);
    auto bobC = makeCube("SpringBobC", {80, 95, 0}, false);   // FreeLength=0（生成時距離を維持）
    auto slideAnchor = makeCube("SlideAnchor", {120, 100, 0}, true);
    auto slider = makeCube("Slider", {120, 96, 0}, false);

    auto springA = std::make_shared<Spring>(anchorA, bobA);
    springA->Name = "SpringA";
    springA->FreeLength = 3.0f; springA->Stiffness = 300.0f; springA->Damping = 6.0f;
    workspace->addChild(springA);
    auto springB = std::make_shared<Spring>(anchorB, bobB);
    springB->Name = "SpringB";
    springB->FreeLength = 4.0f; springB->Stiffness = 300.0f; springB->Damping = 6.0f;
    workspace->addChild(springB);
    auto springC = std::make_shared<Spring>(anchorC, bobC);
    springC->Name = "SpringC";
    springC->Stiffness = 300.0f; springC->Damping = 6.0f;
    workspace->addChild(springC);
    auto prismatic = std::make_shared<PrismaticConstraint>(slideAnchor, slider);
    prismatic->Axis = Vector3(0, 1, 0);
    workspace->addChild(prismatic);

    workspace->initPhysics();
    auto* physics = workspace->getPhysicsEngine();
    if (!physics || !physics->isAvailable()) {
        expect(false, "physics backend is available");
        return 1;
    }
    physics->update(*workspace, 0.0f);
    for (const auto& cube : {bobA, bobB, bobC, slider}) physics->setGravityEnabled(*cube, false);
    expect(springA->getConstraintHandle() && springB->getConstraintHandle() &&
               springC->getConstraintHandle() && prismatic->getConstraintHandle(),
           "Spring and PrismaticConstraint create native joints");

    auto distance = [](const std::shared_ptr<Cube>& a, const std::shared_ptr<Cube>& b) {
        return (b->getWorldPosition() - a->getWorldPosition()).length();
    };
    auto run = [&](int steps) {
        for (int i = 0; i < steps; ++i) physics->update(*workspace, 1.0f / 60.0f);
    };

    // 引き: 自然長3より長い5から開始し、自然長を通過して振動する（双方向）
    float minimumA = distance(anchorA, bobA), maximumAfterMinimum = 0.0f;
    float maximumB = distance(anchorB, bobB);
    for (int frame = 0; frame < 240; ++frame) {
        run(1);
        const float a = distance(anchorA, bobA);
        if (a < minimumA) { minimumA = a; maximumAfterMinimum = 0.0f; }
        maximumAfterMinimum = std::max(maximumAfterMinimum, a);
        maximumB = std::max(maximumB, distance(anchorB, bobB));
    }
    expect(minimumA < 3.0f - 0.05f && maximumAfterMinimum > minimumA + 0.05f,
           "Spring pulls past FreeLength and pushes back when compressed (bidirectional)");
    expect(maximumB > 1.5f,
           "compressed Spring pushes the bob away (distance 1 grows toward FreeLength 4)");
    run(600);
    expect(std::abs(distance(anchorA, bobA) - 3.0f) < 0.15f,
           "damped Spring settles at FreeLength");
    expect(std::abs(distance(anchorC, bobC) - 5.0f) < 0.1f,
           "FreeLength 0 keeps the distance at creation");

    // update経路: FreeLengthの変更が新しい自然長へ反映される
    springA->setFreeLength(6.0f);
    run(900);
    expect(std::abs(distance(anchorA, bobA) - 6.0f) < 0.2f,
           "changing FreeLength updates the native joint");
    // FreeLength=0へ戻しても現在の自然長(6)を保持する
    springA->setFreeLength(0.0f);
    run(300);
    expect(std::abs(distance(anchorA, bobA) - 6.0f) < 0.3f,
           "FreeLength 0 on update keeps the existing rest length");

    // Prismatic: 軸外(X)速度は拘束される
    physics->setLinearVelocity(*slider, Vector3(10, 0, 0));
    run(120);
    expect(std::abs(slider->getWorldPosition().x - 120.0f) < 0.1f &&
               std::abs(slider->getWorldPosition().z) < 0.1f,
           "PrismaticConstraint blocks motion perpendicular to the axis");
    // 軸方向(Y)の速度では移動できる
    physics->setLinearVelocity(*slider, Vector3(0, 2, 0));
    run(30);
    expect(slider->getWorldPosition().y > 96.5f,
           "PrismaticConstraint allows motion along the axis");

    // 制限: A->B軸方向距離の範囲 [-6,-3]
    physics->setLinearVelocity(*slider, Vector3(0, 0, 0));
    prismatic->setLowerLimit(-6.0f);
    prismatic->setUpperLimit(-3.0f);
    prismatic->setLimitsEnabled(true);
    physics->setLinearVelocity(*slider, Vector3(0, 8, 0));
    run(240);
    expect(slider->getWorldPosition().y <= 100.0f - 3.0f + 0.1f &&
               slider->getWorldPosition().y > 100.0f - 3.0f - 0.3f,
           "UpperLimit stops the slider");
    physics->setLinearVelocity(*slider, Vector3(0, -8, 0));
    run(240);
    expect(slider->getWorldPosition().y >= 100.0f - 6.0f - 0.1f &&
               slider->getWorldPosition().y < 100.0f - 6.0f + 0.3f,
           "LowerLimit stops the slider");

    // Gyro: Prismaticで繋がったCubeでも目標角度へ回る
    struct GyroVariant { const char* name; bool onBase; bool gravity; bool baseAnchored; bool limits; };
    const GyroVariant variants[] = {
        {"part-free", false, false, false, false},
        {"base-free", true, false, false, false},
        {"part-gravity", false, true, false, false},
        {"part-limits", false, false, false, true},
    };
    float variantX = 160.0f;
    for (const GyroVariant& v : variants) {
        variantX += 40.0f;
        auto gyroBase = makeCube(("GyroPrismBase" + std::to_string(static_cast<int>(variantX))).c_str(), {variantX, 100, 0}, v.baseAnchored);
        auto gyroPart = makeCube(("GyroPrismPart" + std::to_string(static_cast<int>(variantX))).c_str(), {variantX, 96, 0}, false);
        auto gyroPrismatic = std::make_shared<PrismaticConstraint>(gyroBase, gyroPart);
        gyroPrismatic->Axis = Vector3(0, 1, 0);
        if (v.limits) {
            gyroPrismatic->LimitsEnabled = true;
            gyroPrismatic->LowerLimit = -6.0f;
            gyroPrismatic->UpperLimit = -2.0f;
        }
        workspace->addChild(gyroPrismatic);
        auto gyro = std::make_shared<Gyro>();
        gyro->Name = "PrismGyro" + std::to_string(static_cast<int>(variantX));
        workspace->addChild(gyro);
        auto target = v.onBase ? gyroBase : gyroPart;
        gyro->setPart(target);
        gyro->setAxisEnabled(GyroAxis::Y, true);
        gyro->setTargetAngle(GyroAxis::Y, 60.0f);
        physics->update(*workspace, 0.0f);
        if (!v.gravity)
            for (const auto& cube : {gyroBase, gyroPart}) physics->setGravityEnabled(*cube, false);
        run(240);
        const float yaw = Gyro::angleFromRotation(
            GyroAxis::Y, target->getWorldCFrame().Rotation);
        std::cout << "[SpringPrismatic] gyro " << v.name << " yaw=" << yaw << '\n';
        expect(std::abs(yaw - 60.0f) < 3.0f,
               (std::string("Gyro rotates a Part connected by PrismaticConstraint: ") + v.name).c_str());
    }
    // Gyro: SeatをPrismatic+Springで載せた球体乗り物(baller)は、乗員がWeldされても直立を保つ
    for (int withRider = 0; withRider < 2; ++withRider) {
        auto ws = std::make_shared<Workspace>();
        ws->Name = "BallerProbe" + std::to_string(withRider);
        auto mk = [&](const char* n, Vector3 pos, Vector3 size, bool anchored) {
            auto c = std::make_shared<Cube>(pos, size);
            c->Name = n; c->Anchored = anchored; ws->addChild(c); return c;
        };
        auto floorCube = mk("Floor", {0, -1, 0}, {200, 2, 200}, true);
        auto sphere = mk("Sphere", {0, 4.1f, 0}, {8, 8, 8}, false);
        auto body = mk("Body", {0, 4.1f, 0}, {4, 1, 4}, false);
        auto seat = mk("Seat", {0, 11.1f, 0}, {4, 1, 2}, false);
        auto bs = std::make_shared<BallSocket>(sphere, body);
        ws->addChild(bs);
        auto pr = std::make_shared<PrismaticConstraint>(body, seat);
        pr->Axis = Vector3(0, 1, 0);
        ws->addChild(pr);
        auto sp = std::make_shared<Spring>(body, seat);
        sp->FreeLength = 7.0f; sp->Stiffness = 5000.0f; sp->Damping = 100.0f;
        ws->addChild(sp);
        auto nc = std::make_shared<NoCollision>(body, sphere);
        ws->addChild(nc);
        auto g = std::make_shared<Gyro>();
        ws->addChild(g);
        g->setPart(body);
        for (GyroAxis ax : {GyroAxis::X, GyroAxis::Y, GyroAxis::Z}) {
            g->setAxisEnabled(ax, true);
            g->setTargetAngle(ax, 0.0f);
            g->setMaxTorque(ax, 100000.0f);
            g->setMaxAngularSpeed(ax, 1080.0f);
        }
        std::shared_ptr<Cube> rider;
        ws->initPhysics();
        auto* ph = ws->getPhysicsEngine();
        ph->update(*ws, 0.0f);
        auto runW = [&](int n) { for (int i = 0; i < n; ++i) ph->update(*ws, 1.0f / 60.0f); };
        runW(120);
        auto tilt = [&]() {
            const Vector3 up = body->getWorldCFrame().Rotation.rotate(Vector3(0, 1, 0));
            return std::acos(std::clamp(up.y, -1.0f, 1.0f)) * 180.0f / 3.14159265f;
        };
        if (withRider) {
            rider = mk("Rider", {0.5f, 14.1f, 0}, {2, 4, 1}, false);
            auto w = std::make_shared<Weld>(rider, seat);
            ws->addChild(w);
        }
        float maxTilt = 0.0f;
        for (int i = 0; i < 360; ++i) {
            runW(1);
            maxTilt = std::max(maxTilt, tilt());
        }
        std::cout << "[SpringPrismatic] vehicle rider=" << withRider << " maxTilt=" << maxTilt << "\n";
        expect(maxTilt < 5.0f,
               withRider ? "Gyro keeps a vehicle upright with a rider welded to the Seat"
                         : "Gyro keeps a vehicle upright without a rider");
    }
    std::cout << "[SpringPrismatic] failures=" << failures << '\n';
    return failures == 0 ? 0 : 1;
}

int runJointCreationFailureRegression() {
    int failures = 0;
    auto expect = [&](bool condition, const char* message) {
        std::cout << "[JointCreationFailure] "
                  << (condition ? "PASS: " : "FAIL: ") << message << '\n';
        if (!condition) ++failures;
    };
    bool failCreation = true;
    std::unordered_map<const Instance*, int> attempts;
    Physics physics([&](const Instance& constraint) {
        ++attempts[&constraint];
        return failCreation;
    });
    physics.init();
    auto workspace = std::make_shared<Workspace>();
    workspace->Name = "JointFailureWorkspace";
    workspace->Gravity = {};
    workspace->setPhysicsEngine(&physics);
    auto first = std::make_shared<Cube>(Vector3(0, 0, 0), Vector3(1, 1, 1));
    auto second = std::make_shared<Cube>(Vector3(4, 0, 0), Vector3(1, 1, 1));
    auto third = std::make_shared<Cube>(Vector3(8, 0, 0), Vector3(1, 1, 1));
    first->Name = "First";
    second->Name = "Second";
    third->Name = "Third";
    first->Anchored = true;
    workspace->addChild(first);
    workspace->addChild(second);
    workspace->addChild(third);

    auto rope = std::make_shared<Rope>();
    auto spring = std::make_shared<Spring>();
    auto prism = std::make_shared<PrismaticConstraint>();
    auto rod = std::make_shared<Rod>();
    auto socket = std::make_shared<BallSocket>();
    auto motor = std::make_shared<Motor>();
    auto motor6d = std::make_shared<Motor6D>();
    std::vector<std::shared_ptr<PhysicsConstraint>> constraints{
        rope, spring, prism, rod, socket, motor, motor6d
    };
    for (const auto& constraint : constraints) {
        constraint->Name = constraint->getClassName();
        workspace->addChild(constraint);
        constraint->setCubes(first, second);
    }

    workspace->setPhysicsEnabled(false);
    for (int i = 0; i < 3; ++i)
        physics.update(*workspace, 0.0f);
    expect(attempts.empty() && !physics.hasBody(*first) && !physics.hasBody(*second),
           "waiting for bodies does not attempt native joints");
    workspace->setPhysicsEnabled(true);
    physics.update(*workspace, 0.0f);
    for (int i = 0; i < 5; ++i)
        physics.update(*workspace, 0.0f);
    for (const auto& constraint : constraints) {
        expect(attempts[constraint.get()] == 1 && !constraint->getConstraintHandle(),
               "unchanged failed joint is attempted once");
    }
    for (int i = 0; i < 5; ++i) {
        motor->setCubes(first, second);
        motor->setCube0(first);
        motor->setCube1(second);
        physics.update(*workspace, 0.0f);
    }
    expect(attempts[motor.get()] == 1 && !motor->getConstraintHandle(),
           "reassigning identical endpoints preserves failure suppression");
    auto outside = std::make_shared<Cube>(Vector3(), Vector3(1, 1, 1));
    auto gyro = std::make_shared<Gyro>();
    workspace->addChild(gyro);
    gyro->setCubes(first, outside);
    physics.update(*workspace, 0.0f);
    expect(static_cast<bool>(gyro->getConstraintHandle()),
           "Gyro binds its Part even when Cube1 is outside the Workspace");

    const int beforeEdits = attempts[spring.get()];
    for (int i = 0; i < 10; ++i) {
        spring->setCube1(third);
        physics.update(*workspace, 0.0f);
        spring->setCube1(second);
        physics.update(*workspace, 0.0f);
    }
    expect(attempts[spring.get()] > beforeEdits &&
               attempts[spring.get()] < beforeEdits + 20,
           "alternating endpoints preserves joint creation backoff");

    const int animatedBefore = attempts[motor6d.get()];
    for (int i = 1; i <= 20; ++i) {
        motor6d->Transform.Position.x = static_cast<float>(i);
        physics.update(*workspace, 0.0f);
    }
    expect(attempts[motor6d.get()] > animatedBefore &&
               attempts[motor6d.get()] < animatedBefore + 20,
           "changing animation targets are retried with backoff");
    motor->setEnabled(false);
    motor->setEnabled(true);
    physics.update(*workspace, 0.0f);
    physics.update(*workspace, 0.0f);
    expect(attempts[motor.get()] == 2, "disable and enable permits a new attempt");

    // Allow the maximum backoff to expire before checking recovery.
    std::this_thread::sleep_for(std::chrono::milliseconds(1100));
    failCreation = false;
    rope->MaxDistance = 6.0f;
    spring->FreeLength = 6.0f;
    prism->Axis = Vector3(1, 0, 0);
    rod->setCube1(third);
    socket->AngularXMode = BallSocketAngularMode::Locked;
    motor->Axis = Vector3(0, 1, 0);
    motor6d->Frequency = 12.0f;
    physics.update(*workspace, 0.0f);
    physics.update(*workspace, 0.0f);
    for (const auto& constraint : constraints) {
        expect(static_cast<bool>(constraint->getConstraintHandle()),
               "changed inputs recover the native joint");
    }

    // Rebuilding a welded body recreates existing joints directly in Box3D.
    failCreation = true;
    const int beforeRebuild = attempts[motor.get()];
    auto weld = std::make_shared<Weld>(second, third);
    weld->Name = "RebuildWeld";
    workspace->addChild(weld);
    physics.update(*workspace, 0.0f);
    const int afterRebuild = attempts[motor.get()];
    for (int i = 0; i < 5; ++i)
        physics.update(*workspace, 0.0f);
    expect(afterRebuild > beforeRebuild && attempts[motor.get()] == afterRebuild &&
               !motor->getConstraintHandle(),
           "direct recreation failure is suppressed on subsequent updates");
    failCreation = false;
    motor->Axis = Vector3(0, 0, 1);
    physics.update(*workspace, 0.0f);
    expect(static_cast<bool>(motor->getConstraintHandle()),
           "direct recreation failure recovers after input changes");

    failCreation = true;
    motor->Axis = Vector3(1, 0, 0);
    physics.update(*workspace, 0.0f);
    expect(!motor->getConstraintHandle(), "changed motor can fail again");
    failCreation = false;
    physics.recreateActor(first);
    physics.update(*workspace, 0.0f);
    expect(static_cast<bool>(motor->getConstraintHandle()),
           "replacement body permits recovery");

    auto sharedRope = std::make_shared<Rope>(second, third);
    sharedRope->Name = "SharedBodyRope";
    workspace->addChild(sharedRope);
    physics.update(*workspace, 0.0f);
    expect(physics.sharesBody(*second, *third) &&
               static_cast<bool>(sharedRope->getConstraintHandle()) &&
               attempts[sharedRope.get()] == 0,
           "shared-body constraint uses a logical handle without native creation");
    physics.clearCubes();
    workspace->setPhysicsEngine(nullptr);
    return failures ? 1 : 0;
}

int runConstraintRebindRegression() {
    int failures = 0;
    auto expect = [&](bool condition, const char* message) {
        std::cout << "[ConstraintRebind] " << (condition ? "PASS: " : "FAIL: ")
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

    auto cube0 = std::make_shared<BaseCube>(Vector3(0, 0, 0), Vector3(2, 2, 2));
    auto cube1 = std::make_shared<BaseCube>(Vector3(4, 0, 0), Vector3(2, 2, 2));
    cube0->Name = "Cube0";
    cube1->Name = "Cube1";
    auto attachment0 = std::make_shared<Attachment>(Vector3(1, 0, 0));
    auto attachment1 = std::make_shared<Attachment>(Vector3(-1, 0, 0));
    attachment0->Name = "Attachment0";
    attachment1->Name = "Attachment1";
    cube0->addChild(attachment0);
    cube1->addChild(attachment1);
    workspaceA->addChild(cube0);
    workspaceA->addChild(cube1);

    auto motor = std::make_shared<Motor>(cube0, cube1);
    motor->Name = "Motor";
    workspaceA->addChild(motor);
    YAML::Node attachmentName;
    attachmentName = "Attachment0";
    motor->setProperty("Attachment0", attachmentName);
    attachmentName = "Attachment1";
    motor->setProperty("Attachment1", attachmentName);

    auto* physicsA = workspaceA->getPhysicsEngine();
    physicsA->update(*workspaceA, 1.0f / 60.0f);
    physicsA->update(*workspaceA, 1.0f / 60.0f);
    const auto originalHandle = motor->getConstraintHandle();
    expect(static_cast<bool>(originalHandle), "Motor receives an initial native binding");

    Vector3 attachmentPosition = attachment0->getPosition();
    attachmentPosition.x += 0.5f;
    attachment0->setPosition(attachmentPosition);
    physicsA->update(*workspaceA, 1.0f / 60.0f);
    const auto movedAttachmentHandle = motor->getConstraintHandle();
    expect(movedAttachmentHandle && movedAttachmentHandle != originalHandle,
           "Attachment transform change rebuilds the native binding");

    YAML::Node invalidPath;
    invalidPath = "MissingCube";
    motor->setProperty("Cube1", invalidPath);
    physicsA->update(*workspaceA, 1.0f / 60.0f);
    expect(!motor->getConstraintHandle(),
           "invalid endpoint path clears the old weak binding and native joint");

    YAML::Node validPath;
    validPath = cube1->getWorkspaceRelativePath();
    motor->setProperty("Cube1", validPath);
    physicsA->update(*workspaceA, 1.0f / 60.0f);
    expect(static_cast<bool>(motor->getConstraintHandle()),
           "valid endpoint path reconnects automatically");

    cube1->setParent(workspaceB);
    physicsA->update(*workspaceA, 1.0f / 60.0f);
    expect(!motor->getConstraintHandle(),
           "cross-Workspace endpoint has no native binding");
    expect(motor->Parent.lock() == workspaceA,
           "endpoint departure preserves the logical Constraint Instance");

    cube1->setParent(workspaceA);
    physicsA->update(*workspaceA, 1.0f / 60.0f);
    expect(static_cast<bool>(motor->getConstraintHandle()),
           "returning endpoint reconnects during the next fixed-step flush");

    std::cout << "[ConstraintRebind] "
              << (failures == 0 ? "PASS" : "FAIL") << '\n';
    return failures == 0 ? 0 : 1;
}

int runMotor6DGyroRegression() {
    int failures = 0;
    auto expect = [&](bool condition, const char* message) {
        std::cout << "[Motor6DGyroRegression] "
                  << (condition ? "PASS: " : "FAIL: ")
                  << message << '\n';
        if (!condition) {
            ++failures;
        }
    };

    // @RadiantBird 2026/09/12:
    // Heading must come from the direction itself. Euler decomposition of a
    // tilted Root can feed an unrelated value into the Character Y controller.
    expect(near(Gyro::headingAngleFromDirection(Vector3(0, 0, -1)), 0.0f),
           "forward -Z maps to zero degrees");
    expect(near(Gyro::headingAngleFromDirection(Vector3(1, 0, 0)), -90.0f),
           "forward +X maps to minus ninety degrees");
    expect(near(std::abs(Gyro::headingAngleFromDirection(Vector3(0, 0, 1))), 180.0f),
           "forward +Z maps to one hundred eighty degrees");
    expect(near(Gyro::headingAngleFromDirection(Vector3(-1, 0, 0)), 90.0f),
           "forward -X maps to ninety degrees");
    expect(near(
               Gyro::angleFromRotation(
                   GyroAxis::X,
                   Quaternion::fromEuler(Vector3(30.0f, 0.0f, 0.0f))
               ),
               30.0f
           ),
           "X-axis rotation maps to the X target angle");
    expect(near(
               Gyro::angleFromRotation(
                   GyroAxis::Y,
                   Quaternion::fromEuler(Vector3(0.0f, 50.0f, 0.0f))
               ),
               50.0f
           ),
           "Y-axis rotation maps to the Y target angle");
    expect(near(
               Gyro::angleFromRotation(
                   GyroAxis::Z,
                   Quaternion::fromEuler(Vector3(0.0f, 0.0f, 40.0f))
               ),
               40.0f
           ),
           "Z-axis rotation maps to the Z target angle");

    auto standaloneGyro = std::make_shared<Gyro>();
    standaloneGyro->setAxisEnabled(GyroAxis::X, true);
    standaloneGyro->setTargetAngle(GyroAxis::X, 12.0f);
    standaloneGyro->setMaxTorque(GyroAxis::X, 120.0f);
    standaloneGyro->setMaxAngularSpeed(GyroAxis::X, 30.0f);
    standaloneGyro->setAxisEnabled(GyroAxis::Y, true);
    standaloneGyro->setTargetAngle(GyroAxis::Y, -45.0f);
    standaloneGyro->setAxisEnabled(GyroAxis::Z, false);
    standaloneGyro->setTargetAngle(GyroAxis::Z, 73.0f);
    expect(standaloneGyro->getAxisSettings(GyroAxis::X).TargetAngle == 12.0f &&
               standaloneGyro->getAxisSettings(GyroAxis::Y).TargetAngle == -45.0f &&
               standaloneGyro->getAxisSettings(GyroAxis::Z).TargetAngle == 73.0f &&
               !standaloneGyro->getAxisSettings(GyroAxis::Z).Enabled,
           "axis targets and enabled states remain independent");

    auto movementWorkspace = std::make_shared<Workspace>();
    auto movementCharacter = std::make_shared<Model>();
    movementCharacter->Name = "MovementCharacter";
    auto movementRoot = std::make_shared<Cube>(
        Vector3(0.0f, 4.0f, 0.0f),
        Vector3(2.0f, 2.0f, 1.0f)
    );
    movementRoot->Name = "Root";
    movementRoot->Anchored = false;
    auto movementHumanoid = std::make_shared<Humanoid>();
    movementHumanoid->Name = "Humanoid";
    auto movementGyro = std::make_shared<Gyro>();
    movementGyro->Name = "RootGyro";
    movementCharacter->addChild(movementRoot);
    movementCharacter->addChild(movementHumanoid);
    movementCharacter->addChild(movementGyro);
    movementGyro->setPart(movementRoot);
    movementGyro->setAxisEnabled(GyroAxis::X, true);
    movementGyro->setTargetAngle(GyroAxis::X, 0.0f);
    movementGyro->setAxisEnabled(GyroAxis::Y, true);
    movementGyro->setAxisEnabled(GyroAxis::Z, true);
    movementGyro->setTargetAngle(GyroAxis::Z, 0.0f);
    movementHumanoid->setRootPart(movementRoot);
    movementHumanoid->setRootGyro(movementGyro);
    movementWorkspace->addChild(movementCharacter);
    movementWorkspace->initPhysics();
    Physics* movementPhysics = movementWorkspace->getPhysicsEngine();
    if (movementPhysics) {
        // initPhysics() only creates the backend. The first update reconciles
        // pending actors and constraints into Box3D.
        movementPhysics->update(*movementWorkspace, 0.0f);
    }
    const bool movementBodyReady =
        movementPhysics && movementPhysics->hasBody(*movementRoot);
    expect(movementBodyReady,
           "Humanoid heading fixture creates a Box3D Root body");
    if (movementBodyReady) {
        movementHumanoid->move(
            Vector3(0, 0, -1),
            Vector3(1, 0, 0),
            true,
            Vector3(1, 0, 0),
            false,
            movementPhysics,
            false,
            false,
            1.0f,
            0.0f,
            1.0f,
            1.0f / 60.0f
        );
        const float movingHeading =
            movementGyro->getAxisSettings(GyroAxis::Y).TargetAngle;
        expect(near(movingHeading, -90.0f),
               "Humanoid writes heading directly from movement direction");

        movementHumanoid->move(
            Vector3(0, 0, -1),
            Vector3(1, 0, 0),
            false,
            Vector3(),
            false,
            movementPhysics,
            false,
            false,
            0.0f,
            0.0f,
            1.0f,
            1.0f / 60.0f
        );
        expect(near(
                   movementGyro->getAxisSettings(GyroAxis::Y).TargetAngle,
                   movingHeading
               ),
               "Humanoid keeps the last Gyro heading without input");
    }

    struct GyroFixture {
        std::shared_ptr<Workspace> workspace;
        std::shared_ptr<Cube> part;
        std::shared_ptr<Gyro> gyro;
        Physics* physics = nullptr;
    };

    auto makeGyroFixture = [](
        const std::string& name,
        const Vector3& size,
        const Quaternion& rotation
    ) {
        GyroFixture fixture;
        fixture.workspace = std::make_shared<Workspace>();
        fixture.workspace->Name = name + "Workspace";
        fixture.workspace->Gravity = {};
        fixture.part = std::make_shared<Cube>(
            Vector3(0.0f, 8.0f, 0.0f),
            size
        );
        fixture.part->Name = name + "Part";
        fixture.part->Anchored = false;
        fixture.part->setRotation(rotation);
        fixture.gyro = std::make_shared<Gyro>();
        fixture.gyro->Name = name + "Gyro";
        fixture.workspace->addChild(fixture.part);
        fixture.workspace->addChild(fixture.gyro);
        fixture.gyro->setPart(fixture.part);
        fixture.workspace->initPhysics();
        fixture.physics = fixture.workspace->getPhysicsEngine();
        if (fixture.physics) {
            fixture.physics->update(*fixture.workspace, 0.0f);
        }
        return fixture;
    };

    auto angularError = [](float actual, float target) {
        float error = actual - target;
        while (error > 180.0f) {
            error -= 360.0f;
        }
        while (error < -180.0f) {
            error += 360.0f;
        }
        return std::abs(error);
    };

    auto measuredAngle = [](const GyroFixture& fixture, GyroAxis axis) {
        return Gyro::angleFromRotation(
            axis,
            fixture.part->getWorldCFrame().Rotation
        );
    };

    auto stepFixture = [](GyroFixture& fixture, int steps) {
        if (!fixture.physics) {
            return;
        }
        for (int step = 0; step < steps; ++step) {
            fixture.physics->update(
                *fixture.workspace,
                1.0f / 60.0f
            );
        }
    };

    auto configureSingleAxis = [](
        GyroFixture& fixture,
        GyroAxis axis,
        float target,
        float maxTorque = 1000000.0f,
        float maxSpeed = 720.0f
    ) {
        fixture.gyro->setAxisEnabled(GyroAxis::X, false);
        fixture.gyro->setAxisEnabled(GyroAxis::Y, false);
        fixture.gyro->setAxisEnabled(GyroAxis::Z, false);
        fixture.gyro->setTargetAngle(axis, target);
        fixture.gyro->setMaxTorque(axis, maxTorque);
        fixture.gyro->setMaxAngularSpeed(axis, maxSpeed);
        fixture.gyro->setAxisEnabled(axis, true);
    };

    // @RadiantBird 2026/09/12:
    // These cases step real Box3D bodies. Static angle helper assertions alone
    // cannot detect an incorrect torque sign, inertia frame, or reconcile path.
    const std::array<std::pair<GyroAxis, float>, 6> convergenceCases{{
        {GyroAxis::X, 55.0f},
        {GyroAxis::Z, -65.0f},
        {GyroAxis::Y, 45.0f},
        {GyroAxis::Y, 135.0f},
        {GyroAxis::Y, -135.0f},
        {GyroAxis::Y, 179.0f},
    }};
    for (size_t index = 0; index < convergenceCases.size(); ++index) {
        const auto [axis, target] = convergenceCases[index];
        auto fixture = makeGyroFixture(
            "Convergence" + std::to_string(index),
            Vector3(2.0f, 2.0f, 2.0f),
            Quaternion()
        );
        configureSingleAxis(fixture, axis, target);
        const bool ready =
            fixture.physics &&
            fixture.physics->hasBody(*fixture.part) &&
            static_cast<bool>(fixture.gyro->getConstraintHandle());
        stepFixture(fixture, 240);
        const float finalAngle = measuredAngle(fixture, axis);
        std::cout << "[Motor6DGyroRegression] convergence case=" << index
                  << " target=" << target
                  << " actual=" << finalAngle
                  << " error=" << angularError(finalAngle, target) << '\n';
        expect(
            ready && angularError(finalAngle, target) < 4.0f,
            "real Box3D Gyro converges for X/Z and Y quadrants"
        );
    }

    auto convergenceStep = [&](GyroFixture& fixture, GyroAxis axis, float target) {
        for (int step = 0; step < 240; ++step) {
            if (angularError(measuredAngle(fixture, axis), target) < 5.0f) {
                return step;
            }
            stepFixture(fixture, 1);
        }
        return 240;
    };

    auto lightBody = makeGyroFixture(
        "LightInertia",
        Vector3(1.0f, 1.0f, 1.0f),
        Quaternion()
    );
    auto heavyBody = makeGyroFixture(
        "HeavyInertia",
        Vector3(4.0f, 3.0f, 2.0f),
        Quaternion()
    );
    configureSingleAxis(lightBody, GyroAxis::Y, 90.0f);
    configureSingleAxis(heavyBody, GyroAxis::Y, 90.0f);
    const int lightSteps = convergenceStep(lightBody, GyroAxis::Y, 90.0f);
    const int heavySteps = convergenceStep(heavyBody, GyroAxis::Y, 90.0f);
    std::cout << "[Motor6DGyroRegression] inertia convergence lightSteps="
              << lightSteps << " heavySteps=" << heavySteps << '\n';
    expect(
        lightSteps < 240 && heavySteps < 240 &&
            std::abs(lightSteps - heavySteps) <= 12,
        "world inertia compensation keeps unsaturated convergence time similar"
    );

    auto lowTorque = makeGyroFixture(
        "LowTorque",
        Vector3(3.0f, 3.0f, 3.0f),
        Quaternion()
    );
    auto highTorque = makeGyroFixture(
        "HighTorque",
        Vector3(3.0f, 3.0f, 3.0f),
        Quaternion()
    );
    configureSingleAxis(lowTorque, GyroAxis::Y, 90.0f, 80.0f, 720.0f);
    configureSingleAxis(highTorque, GyroAxis::Y, 90.0f, 8000.0f, 720.0f);
    stepFixture(lowTorque, 60);
    stepFixture(highTorque, 60);
    const float lowTorqueError =
        angularError(measuredAngle(lowTorque, GyroAxis::Y), 90.0f);
    const float highTorqueError =
        angularError(measuredAngle(highTorque, GyroAxis::Y), 90.0f);
    std::cout << "[Motor6DGyroRegression] torque response lowError="
              << lowTorqueError << " highError=" << highTorqueError << '\n';
    expect(
        highTorqueError + 15.0f < lowTorqueError,
        "high MaxTorque recovers substantially faster than low MaxTorque"
    );

    auto disturbed = makeGyroFixture(
        "Disturbed",
        Vector3(2.0f, 2.0f, 2.0f),
        Quaternion()
    );
    // 既定の高トルクでは外乱が1ステップで打ち消され偏差が観測できないため、有限のトルクにする。
    configureSingleAxis(disturbed, GyroAxis::X, 0.0f, 80.0f, 720.0f);
    disturbed.physics->setAngularVelocity(
        *disturbed.part,
        Vector3(5.0f, 0.0f, 0.0f)
    );
    stepFixture(disturbed, 30);
    const float disturbedAngle =
        angularError(measuredAngle(disturbed, GyroAxis::X), 0.0f);
    stepFixture(disturbed, 210);
    const float recoveredAngle =
        angularError(measuredAngle(disturbed, GyroAxis::X), 0.0f);
    std::cout << "[Motor6DGyroRegression] disturbance peakAngle="
              << disturbedAngle << " recoveredError=" << recoveredAngle << '\n';
    expect(
        disturbedAngle > 1.0f && recoveredAngle < 3.0f,
        "Gyro returns upright after angular-velocity disturbance"
    );

    auto disabledAxis = makeGyroFixture(
        "DisabledAxis",
        Vector3(2.0f, 2.0f, 2.0f),
        Quaternion()
    );
    configureSingleAxis(disabledAxis, GyroAxis::X, 60.0f);
    disabledAxis.gyro->setTargetAngle(GyroAxis::Z, 90.0f);
    disabledAxis.gyro->setAxisEnabled(GyroAxis::Z, false);
    stepFixture(disabledAxis, 180);
    const float disabledX = measuredAngle(disabledAxis, GyroAxis::X);
    const float disabledZ = measuredAngle(disabledAxis, GyroAxis::Z);
    std::cout << "[Motor6DGyroRegression] disabled axis x="
              << disabledX << " z=" << disabledZ << '\n';
    expect(
        angularError(disabledX, 60.0f) < 4.0f &&
            std::abs(disabledZ) < 4.0f,
        "disabled Gyro axis receives no intended target correction"
    );

    auto speedLimited = makeGyroFixture(
        "SpeedLimited",
        Vector3(2.0f, 2.0f, 2.0f),
        Quaternion()
    );
    configureSingleAxis(
        speedLimited,
        GyroAxis::Y,
        120.0f,
        1000000.0f,
        30.0f
    );
    float previousAngle = measuredAngle(speedLimited, GyroAxis::Y);
    float maximumMeasuredSpeed = 0.0f;
    for (int step = 0; step < 90; ++step) {
        stepFixture(speedLimited, 1);
        const float currentAngle = measuredAngle(speedLimited, GyroAxis::Y);
        maximumMeasuredSpeed = std::max(
            maximumMeasuredSpeed,
            angularError(currentAngle, previousAngle) * 60.0f
        );
        previousAngle = currentAngle;
    }
    std::cout << "[Motor6DGyroRegression] speed limit maxMeasuredDegPerSec="
              << maximumMeasuredSpeed << '\n';
    expect(
        maximumMeasuredSpeed > 10.0f && maximumMeasuredSpeed < 42.0f,
        "MaxAngularSpeed limits commanded target motion"
    );
    speedLimited.physics->setAngularVelocity(
        *speedLimited.part,
        Vector3(0.0f, 4.0f, 0.0f)
    );
    const float overspeedStart = measuredAngle(speedLimited, GyroAxis::Y);
    stepFixture(speedLimited, 1);
    const float firstOverspeedDelta = angularError(
        measuredAngle(speedLimited, GyroAxis::Y),
        overspeedStart
    );
    stepFixture(speedLimited, 45);
    const float settledStart = measuredAngle(speedLimited, GyroAxis::Y);
    stepFixture(speedLimited, 1);
    const float settledDelta = angularError(
        measuredAngle(speedLimited, GyroAxis::Y),
        settledStart
    );
    std::cout << "[Motor6DGyroRegression] overspeed firstDelta="
              << firstOverspeedDelta
              << " settledDelta=" << settledDelta << '\n';
    expect(
        firstOverspeedDelta > 1.0f && settledDelta < firstOverspeedDelta * 0.6f,
        "Gyro brakes externally imposed overspeed"
    );

    auto rig = std::make_shared<Model>();
    rig->Name = "GyroRig";
    CharacterRig::buildDefaultRigParts(rig);
    auto root = std::dynamic_pointer_cast<BaseCube>(rig->getChildren().at("Root"));
    auto rigGyro = std::dynamic_pointer_cast<Gyro>(rig->getChildren().at("RootGyro"));
    auto rootJoint = std::dynamic_pointer_cast<Motor6D>(
        rig->getChildren().at("RootJoint")
    );
    expect(root && rigGyro && rigGyro->getPart() == root &&
               rigGyro->getAxisSettings(GyroAxis::X).Enabled &&
               // 向き(Y)はリグのYawForceが受け持つため、GyroのYは無効のまま。
               !rigGyro->getAxisSettings(GyroAxis::Y).Enabled &&
               rigGyro->getAxisSettings(GyroAxis::Z).Enabled &&
               near(rigGyro->getAxisSettings(GyroAxis::X).TargetAngle, 0.0f) &&
               near(rigGyro->getAxisSettings(GyroAxis::Z).TargetAngle, 0.0f),
           "default rig uses one-part Gyro with X/Z upright control");

    if (root && rootJoint) {
        const CFrame compoundTransform(
            Vector3(0.25f, -0.5f, 0.75f),
            Quaternion::fromEuler(Vector3(15.0f, 25.0f, -35.0f))
        );
        const CFrame expected = CharacterRig::applyMotor6D(
            root->getWorldCFrame(),
            rootJoint->C0,
            compoundTransform,
            rootJoint->C1
        );
        rootJoint->setTransform(compoundTransform);
        const CFrame actual = CharacterRig::applyMotor6D(
            root->getWorldCFrame(),
            rootJoint->C0,
            rootJoint->Transform,
            rootJoint->C1
        );
        expect(sameCFrame(actual, expected),
               "Motor6D preserves compound translation and three-axis rotation");
    }

    auto compoundWorkspace = std::make_shared<Workspace>();
    compoundWorkspace->Name = "CompoundGyroWorkspace";
    compoundWorkspace->Gravity = {};
    auto compoundRoot = std::make_shared<Cube>(
        Vector3(0.0f, 8.0f, 0.0f),
        Vector3(2.0f, 2.0f, 2.0f)
    );
    auto compoundMember = std::make_shared<Cube>(
        Vector3(3.0f, 8.0f, 0.0f),
        Vector3(1.0f, 2.0f, 1.0f)
    );
    compoundRoot->Name = "CompoundRoot";
    compoundMember->Name = "CompoundMember";
    compoundRoot->Anchored = false;
    compoundMember->Anchored = false;
    compoundMember->setRotation(
        Quaternion::fromEuler(Vector3(42.0f, 0.0f, 0.0f))
    );
    compoundWorkspace->addChild(compoundRoot);
    compoundWorkspace->addChild(compoundMember);
    auto compoundWeld = std::make_shared<Weld>(
        compoundRoot,
        compoundMember
    );
    compoundWeld->Name = "CompoundWeld";
    compoundWorkspace->addChild(compoundWeld);
    auto compoundGyro = std::make_shared<Gyro>();
    compoundGyro->Name = "CompoundMemberGyro";
    compoundWorkspace->addChild(compoundGyro);
    compoundGyro->setPart(compoundMember);
    compoundGyro->setAxisEnabled(GyroAxis::X, true);
    compoundGyro->setTargetAngle(GyroAxis::X, 0.0f);
    compoundGyro->setMaxTorque(GyroAxis::X, 1000000.0f);
    compoundGyro->setMaxAngularSpeed(GyroAxis::X, 720.0f);
    compoundWorkspace->initPhysics();
    Physics* compoundPhysics = compoundWorkspace->getPhysicsEngine();
    if (compoundPhysics) {
        compoundPhysics->update(*compoundWorkspace, 0.0f);
        for (int step = 0; step < 240; ++step) {
            compoundPhysics->update(
                *compoundWorkspace,
                1.0f / 60.0f
            );
        }
    }
    const float compoundMemberX = Gyro::angleFromRotation(
        GyroAxis::X,
        compoundMember->getWorldCFrame().Rotation
    );
    std::cout << "[Motor6DGyroRegression] compound memberX="
              << compoundMemberX << '\n';
    expect(
        compoundPhysics &&
            compoundPhysics->sharesBody(*compoundRoot, *compoundMember) &&
            angularError(compoundMemberX, 0.0f) < 4.0f,
        "Gyro controls a Weld member using its compound world offset"
    );

    auto dynamicRigWorkspace = std::make_shared<Workspace>();
    dynamicRigWorkspace->Name = "DynamicRigGyroWorkspace";
    dynamicRigWorkspace->Gravity = {};
    dynamicRigWorkspace->addChild(rig);
    // 既定リグのGyroは無効で生成され、Humanoidが実行時に有効化する。ここでは直接有効にする。
    if (rigGyro) rigGyro->setEnabled(true);
    dynamicRigWorkspace->initPhysics();
    Physics* dynamicRigPhysics = dynamicRigWorkspace->getPhysicsEngine();
    if (dynamicRigPhysics) {
        dynamicRigPhysics->update(*dynamicRigWorkspace, 0.0f);
    }
    const bool dynamicRigReady =
        dynamicRigPhysics && root && rigGyro &&
        dynamicRigPhysics->hasBody(*root) &&
        static_cast<bool>(rigGyro->getConstraintHandle());
    const std::array<Vector3, 4> rigHeadings{{
        Vector3(0.0f, 0.0f, -1.0f),
        Vector3(1.0f, 0.0f, 0.0f),
        Vector3(0.0f, 0.0f, 1.0f),
        Vector3(-1.0f, 0.0f, 0.0f),
    }};
    // GyroのYは無効なので、方位を指定してもGyroはRootの向きを動かさない。
    // 4方向を指定してもYの結果が同じ(ばらつきが小さい)ことで確認する。
    float rigMinY = 1.0e9f;
    float rigMaxY = -1.0e9f;
    bool rigHeadingsConverged = dynamicRigReady;
    if (dynamicRigReady) {
        for (const Vector3& heading : rigHeadings) {
            rigGyro->setCharacterHeading(heading);
            for (int step = 0; step < 240; ++step) {
                dynamicRigPhysics->update(
                    *dynamicRigWorkspace,
                    1.0f / 60.0f
                );
            }
            const float actual = Gyro::angleFromRotation(
                GyroAxis::Y,
                root->getWorldCFrame().Rotation
            );
            std::cout << "[Motor6DGyroRegression] rig heading actualY="
                      << actual << '\n';
            rigMinY = std::min(rigMinY, actual);
            rigMaxY = std::max(rigMaxY, actual);
        }
    }
    rigHeadingsConverged = rigHeadingsConverged && rigMaxY - rigMinY < 2.0f;
    expect(
        rigHeadingsConverged,
        "default R6 Gyro leaves heading (Y) to YawForce for every requested heading"
    );
    if (dynamicRigReady) {
        dynamicRigPhysics->setAngularVelocity(
            *root,
            Vector3(4.0f, 0.0f, -3.0f)
        );
        for (int step = 0; step < 300; ++step) {
            dynamicRigPhysics->update(
                *dynamicRigWorkspace,
                1.0f / 60.0f
            );
        }
    }
    const float rigRecoveredX = root
        ? Gyro::angleFromRotation(
            GyroAxis::X,
            root->getWorldCFrame().Rotation
        )
        : 180.0f;
    const float rigRecoveredZ = root
        ? Gyro::angleFromRotation(
            GyroAxis::Z,
            root->getWorldCFrame().Rotation
        )
        : 180.0f;
    std::cout << "[Motor6DGyroRegression] rig upright x="
              << rigRecoveredX << " z=" << rigRecoveredZ << '\n';
    expect(
        dynamicRigReady &&
            angularError(rigRecoveredX, 0.0f) < 7.0f &&
            angularError(rigRecoveredZ, 0.0f) < 7.0f,
        "default R6 restores X/Z upright after angular disturbance"
    );

    auto sceneRoot = std::make_shared<System>();
    auto workspace = std::make_shared<Workspace>();
    workspace->Name = "GyroWorkspace";
    auto scenePart = std::make_shared<Cube>(
        Vector3(),
        Vector3(2.0f, 2.0f, 2.0f)
    );
    scenePart->Name = "GyroPart";
    scenePart->Anchored = false;
    auto sceneGyro = std::make_shared<Gyro>();
    sceneGyro->Name = "AxisGyro";
    workspace->addChild(scenePart);
    workspace->addChild(sceneGyro);
    sceneGyro->setPart(scenePart);
    sceneGyro->setAxisEnabled(GyroAxis::X, true);
    sceneGyro->setTargetAngle(GyroAxis::X, 17.0f);
    sceneGyro->setMaxTorque(GyroAxis::X, 321.0f);
    sceneGyro->setMaxAngularSpeed(GyroAxis::X, 54.0f);
    sceneGyro->setAxisEnabled(GyroAxis::Y, false);
    sceneGyro->setTargetAngle(GyroAxis::Y, -86.0f);
    sceneGyro->setAxisEnabled(GyroAxis::Z, true);
    sceneGyro->setTargetAngle(GyroAxis::Z, 29.0f);
    sceneRoot->addChild(workspace);

    const auto scenePath = std::filesystem::temp_directory_path() /
        "recubin_motor6d_gyro_regression.rcbn";
    expect(SceneLoader::saveSceneResult(sceneRoot.get(), scenePath.string()),
           "Gyro scene saves");
    const auto loadedResult = SceneLoader::loadSceneResult(scenePath.string());
    Instance* loadedWorkspaceNode = loadedResult.root
        ? loadedResult.root->getChild("GyroWorkspace")
        : nullptr;
    auto loadedWorkspace = loadedWorkspaceNode
        ? std::dynamic_pointer_cast<Workspace>(
            loadedWorkspaceNode->shared_from_this()
        )
        : nullptr;
    Instance* loadedGyroNode = loadedWorkspace
        ? loadedWorkspace->getChild("AxisGyro")
        : nullptr;
    Instance* loadedPartNode = loadedWorkspace
        ? loadedWorkspace->getChild("GyroPart")
        : nullptr;
    auto loadedGyro = loadedGyroNode
        ? std::dynamic_pointer_cast<Gyro>(
            loadedGyroNode->shared_from_this()
        )
        : nullptr;
    auto loadedPart = loadedPartNode
        ? std::dynamic_pointer_cast<BaseCube>(
            loadedPartNode->shared_from_this()
        )
        : nullptr;
    expect(loadedGyro && loadedPart && loadedGyro->getPart() == loadedPart &&
               loadedGyro->getAxisSettings(GyroAxis::X).Enabled &&
               near(loadedGyro->getAxisSettings(GyroAxis::X).TargetAngle, 17.0f) &&
               near(loadedGyro->getAxisSettings(GyroAxis::X).MaxTorque, 321.0f) &&
               near(loadedGyro->getAxisSettings(GyroAxis::X).MaxAngularSpeed, 54.0f) &&
               !loadedGyro->getAxisSettings(GyroAxis::Y).Enabled &&
               near(loadedGyro->getAxisSettings(GyroAxis::Y).TargetAngle, -86.0f) &&
               loadedGyro->getAxisSettings(GyroAxis::Z).Enabled &&
               near(loadedGyro->getAxisSettings(GyroAxis::Z).TargetAngle, 29.0f),
           "scene round-trip preserves Part and independent axis settings");
    bool loadedGyroControlsBody = false;
    bool loadedHandleStable = false;
    if (loadedWorkspace && loadedGyro && loadedPart) {
        loadedWorkspace->Gravity = {};
        loadedWorkspace->initPhysics();
        Physics* loadedPhysics = loadedWorkspace->getPhysicsEngine();
        if (loadedPhysics) {
            loadedPhysics->update(*loadedWorkspace, 0.0f);
            const PhysicsConstraintHandle initialHandle =
                loadedGyro->getConstraintHandle();
            const float initialX = Gyro::angleFromRotation(
                GyroAxis::X,
                loadedPart->getWorldCFrame().Rotation
            );
            for (int step = 0; step < 120; ++step) {
                loadedPhysics->update(
                    *loadedWorkspace,
                    1.0f / 60.0f
                );
            }
            const float controlledX = Gyro::angleFromRotation(
                GyroAxis::X,
                loadedPart->getWorldCFrame().Rotation
            );
            loadedGyroControlsBody =
                loadedPhysics->hasBody(*loadedPart) &&
                static_cast<bool>(initialHandle) &&
                std::abs(controlledX - initialX) > 5.0f;
            std::cout << "[Motor6DGyroRegression] loaded Gyro initialX="
                      << initialX << " controlledX=" << controlledX
                      << " handle=" << initialHandle.value << '\n';

            loadedGyro->setTargetAngle(GyroAxis::X, -25.0f);
            loadedPhysics->update(
                *loadedWorkspace,
                1.0f / 60.0f
            );
            loadedHandleStable =
                loadedGyro->getConstraintHandle() == initialHandle;
            std::cout << "[Motor6DGyroRegression] loaded Gyro updatedHandle="
                      << loadedGyro->getConstraintHandle().value << '\n';
        }
    }
    expect(
        loadedGyroControlsBody,
        "loaded one-endpoint Gyro registers and controls a Box3D body"
    );
    expect(
        loadedHandleStable,
        "Gyro target update preserves its logical constraint handle"
    );
    std::error_code removeError;
    std::filesystem::remove(scenePath, removeError);

    std::cout << "[Motor6DGyroRegression] failures=" << failures
              << " result=" << (failures == 0 ? "PASS" : "FAIL") << '\n';
    return failures == 0 ? 0 : 1;
}

// 歩行中に L キーで Free へ切り替えたとき、キャラクターが滑り続けないことを確認する。

int runRagdollMotorRecoveryRegression() {
    int failures = 0;
    auto expect = [&](bool condition, const char* message) {
        std::cout << "[RagdollMotorRecovery] "
                  << (condition ? "PASS: " : "FAIL: ") << message << '\n';
        if (!condition) ++failures;
    };

    auto rotationErrorDegrees = [](
        const Quaternion& actual,
        const Quaternion& target
    ) {
        const float dot = std::clamp(
            std::abs(actual.w * target.w + actual.x * target.x +
                     actual.y * target.y + actual.z * target.z),
            0.0f, 1.0f);
        return 2.0f * std::acos(dot) * 180.0f / 3.14159265358979323846f;
    };

    auto workspace = std::make_shared<Workspace>();
    workspace->Name = "RagdollMotorRecoveryWorkspace";
    workspace->Gravity = {};
    auto character = std::make_shared<Model>();
    character->Name = "RagdollMotorRecoveryCharacter";
    CharacterRig::buildDefaultRigParts(character, Vector3(0.0f, 8.0f, 0.0f));
    workspace->addChild(character);
    workspace->initPhysics();
    Physics* physics = workspace->getPhysicsEngine();
    const auto& characterChildren = character->getChildren();
    auto humanoid = std::dynamic_pointer_cast<Humanoid>(
        characterChildren.at("Humanoid"));
    auto root = std::dynamic_pointer_cast<BaseCube>(
        characterChildren.at("Root"));
    auto torso = std::dynamic_pointer_cast<BaseCube>(
        characterChildren.at("Torso"));
    auto leftArm = std::dynamic_pointer_cast<BaseCube>(
        characterChildren.at("LeftArm"));
    auto leftShoulder = std::dynamic_pointer_cast<Motor6D>(
        characterChildren.at("LeftShoulder"));
    const bool fixtureReady =
        physics && humanoid && root && torso && leftArm && leftShoulder;
    expect(fixtureReady,
           "default R6 recovery fixture resolves Humanoid, Torso, and LeftShoulder");
    if (!fixtureReady) {
        return failures ? failures : 1;
    }
    const auto touchEnabledBodies = CharacterRig::collectR6Bodies(character.get());
    expect(
        touchEnabledBodies.size() == 7 && std::ranges::all_of(
            touchEnabledBodies,
            [](const auto& body) { return body && body->CanTouch; }
        ),
        "Ragdoll recovery fixture keeps CanTouch enabled on every R6 body"
    );

    physics->update(*workspace, 0.0f);
    const bool initialHandles = static_cast<bool>(leftShoulder->getConstraintHandle()) &&
        physics->hasBody(*root) && physics->hasBody(*leftArm);
    const CFrame initialRelative =
        torso->getWorldCFrame().inverse() * leftArm->getWorldCFrame();
    const CFrame initialTransform(
        Vector3(0.0f, 0.0f, 0.0f), Quaternion::fromEuler(Vector3(55.0f, 0.0f, 0.0f)));
    auto persistentAnimation = std::make_shared<Animation>();
    auto persistentClip = std::make_shared<AnimationClip>();
    persistentClip->name = "PersistentRagdollShoulder";
    persistentClip->length = 1.0f;
    persistentClip->speed = 1.0f;
    persistentClip->looped = true;
    persistentClip->addKey("LeftShoulder", 0.0f, initialTransform);
    persistentClip->addKey("LeftShoulder", 1.0f, initialTransform);
    persistentAnimation->setClip(persistentClip);
    humanoid->playAnimation(persistentAnimation);
    Humanoid::updateAll(workspace.get(), 1.0f / 60.0f, physics);
    const CFrame initialTarget =
        leftShoulder->C0 * initialTransform * leftShoulder->C1.inverse();
    const float initialError = rotationErrorDegrees(
        initialRelative.Rotation,
        initialTarget.Rotation
    );
    for (int step = 0; step < 180; ++step) {
        physics->update(*workspace, 1.0f / 60.0f);
    }
    const CFrame initialResponse =
        torso->getWorldCFrame().inverse() * leftArm->getWorldCFrame();
    const float initialFinalError =
        rotationErrorDegrees(initialResponse.Rotation, initialTarget.Rotation);
    std::cout << "[RagdollMotorRecovery] initial handle=" << initialHandles
              << " errorBefore=" << initialError
              << " errorAfter=" << initialFinalError << '\n';
    expect(initialHandles && initialError > 10.0f && initialFinalError < initialError,
           "LeftShoulder Motor6D physically responds before ragdoll");

    humanoid->enterRagdoll(physics, 100.0f);
    expect(humanoid->isAnimationPlaying(),
           "Ragdoll suspends the active Animation without discarding playback state");
    physics->setAngularVelocity(*root, Vector3(2.0f, 0.0f, 0.0f));
    for (int step = 0; step < 30; ++step) {
        physics->update(*workspace, 1.0f / 60.0f);
    }
    expect(humanoid->getState() == Humanoid::State::Ragdoll,
           "Humanoid enters Ragdoll and runs physical steps");

    humanoid->recoverFromRagdoll(physics);
    for (int step = 0; step < 900 && humanoid->getState() != Humanoid::State::Normal; ++step) {
        Humanoid::updateAll(workspace.get(), 1.0f / 60.0f, physics);
        physics->update(*workspace, 1.0f / 60.0f);
    }
    const bool recovered = humanoid->getState() == Humanoid::State::Normal;
    std::cout << "[RagdollMotorRecovery] recovered state="
              << static_cast<int>(humanoid->getState())
              << " motorHandle=" << static_cast<bool>(leftShoulder->getConstraintHandle())
              << '\n';
    expect(recovered, "Ragdoll recovery reaches Normal through updateAll and physics");

    leftShoulder->setTransform(CFrame());
    for (int step = 0; step < 120; ++step) {
        physics->update(*workspace, 1.0f / 60.0f);
    }
    Humanoid::updateAll(workspace.get(), 1.0f / 60.0f, physics);
    for (int step = 0; step < 180; ++step) {
        physics->update(*workspace, 1.0f / 60.0f);
    }
    const CFrame resumedResponse =
        torso->getWorldCFrame().inverse() * leftArm->getWorldCFrame();
    const float resumedError =
        rotationErrorDegrees(resumedResponse.Rotation, initialTarget.Rotation);
    std::cout << "[RagdollMotorRecovery] resumedAnimation playing="
              << humanoid->isAnimationPlaying()
              << " error=" << resumedError << '\n';
    expect(humanoid->isAnimationPlaying() && resumedError < 5.0f,
           "the suspended Animation resumes driving Motor6D after recovery");

    const CFrame recoveryRelative =
        torso->getWorldCFrame().inverse() * leftArm->getWorldCFrame();
    const CFrame recoveryTransform(
        Vector3(0.0f, 0.0f, 0.0f), Quaternion::fromEuler(Vector3(-50.0f, 0.0f, 0.0f)));
    leftShoulder->setTransform(recoveryTransform);
    const CFrame recoveryTarget =
        leftShoulder->C0 * recoveryTransform * leftShoulder->C1.inverse();
    const float recoveryBefore =
        rotationErrorDegrees(recoveryRelative.Rotation, recoveryTarget.Rotation);
    for (int step = 0; step < 180; ++step) {
        physics->update(*workspace, 1.0f / 60.0f);
    }
    const CFrame recoveryResponse =
        torso->getWorldCFrame().inverse() * leftArm->getWorldCFrame();
    const float recoveryAfter =
        rotationErrorDegrees(recoveryResponse.Rotation, recoveryTarget.Rotation);
    std::cout << "[RagdollMotorRecovery] postRecovery errorBefore=" << recoveryBefore
              << " errorAfter=" << recoveryAfter
              << " relativeBaselineError="
              << rotationErrorDegrees(recoveryRelative.Rotation, initialRelative.Rotation)
              << '\n';
    expect(recovered && recoveryBefore > 10.0f && recoveryAfter < recoveryBefore,
           "Motor6D physically responds again after Ragdoll recovery");
    std::cout << "[RagdollMotorRecovery] failures=" << failures
              << " result=" << (failures ? "FAIL" : "PASS") << '\n';
    return failures;
}

// MaterialService/Material の生成・スキーマ・BaseCubeからの参照解決・物理実効値・
