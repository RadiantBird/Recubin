#include "tests/test_helpers.hpp"
#include "tests/test_api.hpp"

int runToolSignalIsolationRegression() {
    int failures = 0;
    auto expect = [&](bool condition, const char* message) {
        std::cout << "[ToolSignalIsolation] "
                  << (condition ? "PASS: " : "FAIL: ") << message << '\n';
        if (!condition) ++failures;
    };

    auto system = std::make_shared<System>();
    auto workspace = std::make_shared<Workspace>();
    workspace->Name = "ToolSignalIsolationWorkspace";
    system->addChild(workspace);

    auto smg = std::make_shared<Tool>("SMG");
    auto rpg = std::make_shared<Tool>("RPG");
    auto smgScript = std::make_shared<Script>();
    auto rpgScript = std::make_shared<Script>();
    smgScript->Name = "SubmachineGun";
    rpgScript->Name = "RocketLauncher";
    // Deliberately use global function names, matching the two gameplay
    // scripts.  The SMG callback must resolve its own shoot(), not RPG's.
    smgScript->Source =
        "local tool = script.Parent "
        "function shoot() print('[ToolSignalIsolation] smg') end "
        "function startFiring() shoot() end "
        "tool.Activated:Connect(startFiring)";
    rpgScript->Source =
        "local tool = script.Parent "
        "function shoot() print('[ToolSignalIsolation] rpg') end "
        "tool.Activated:Connect(shoot)";
    smg->addChild(smgScript);
    rpg->addChild(rpgScript);
    workspace->addChild(smg);
    workspace->addChild(rpg);

    LuauEngine engine;
    engine.setWorkspace(workspace);
    engine.setSystem(system.get());
    const auto oldLogHook = g_luauLogHook;
    int smgShots = 0;
    int rpgShots = 0;
    g_luauLogHook = [&](const std::string& message) {
        if (message.find("[ToolSignalIsolation] smg") != std::string::npos) ++smgShots;
        if (message.find("[ToolSignalIsolation] rpg") != std::string::npos) ++rpgShots;
    };

    const bool smgStarted = engine.execute(*smgScript);
    const bool rpgStarted = engine.execute(*rpgScript);
    smg->Activated->fire();
    g_luauLogHook = oldLogHook;

    expect(smgStarted && rpgStarted,
           "two Tool scripts with identical global function names start successfully");
    expect(smgShots == 1 && rpgShots == 0,
           "SMG Activated resolves the SMG callback global without invoking RPG");
    return failures == 0 ? 0 : 1;
}

// 重い車体(20x2x10)に密度1の軽い円柱の車輪4つをMotorで付けた車(左右の速度差で前進しながら旋回する)。

int runToolWeldRegression() {
    auto workspace = std::make_shared<Workspace>();
    auto tool = std::make_shared<Tool>("Tool");
    auto plainTool = std::make_shared<Tool>("PlainTool");
    auto handle = std::make_shared<BaseCube>(Vector3(1.0f, 2.0f, 3.0f), Vector3(1, 1, 1));
    auto blade  = std::make_shared<BaseCube>(Vector3(1.0f, 2.0f, 6.0f), Vector3(1, 4, 1));
    auto guard  = std::make_shared<BaseCube>(Vector3(-1.0f, 2.0f, 3.0f), Vector3(4, 0.5f, 0.5f));
    auto plain  = std::make_shared<BaseCube>(Vector3(-4.0f, 1.0f, 0.0f), Vector3(1, 1, 1));
    handle->Name = "Handle";
    blade->Name  = "Blade";
    guard->Name  = "Guard";
    plain->Name  = "PlainToolPart";

    workspace->addChild(tool);
    tool->addChild(handle);
    tool->Handle = handle;
    workspace->addChild(blade); // Tool外のCubeもHandleのWeld連結体として追従させる。
    workspace->addChild(guard);
    workspace->addChild(plainTool);
    plainTool->addChild(plain);
    plainTool->Handle = plain;

    auto handleBlade = std::make_shared<Weld>(handle, blade);
    auto handleGuard = std::make_shared<Weld>(handle, guard);
    handleBlade->Name = "HandleBladeWeld";
    handleGuard->Name = "HandleGuardWeld";
    workspace->addChild(handleBlade);
    workspace->addChild(handleGuard);

    auto expect = [](bool condition, const char* name, int& failures) {
        std::cout << "[ToolWeldRegression] " << (condition ? "PASS" : "FAIL") << ": " << name << "\n";
        if (!condition) ++failures;
    };

    const CFrame initialHandle = handle->getWorldCFrame();
    const CFrame initialBlade  = blade->getWorldCFrame();
    const CFrame initialGuard  = guard->getWorldCFrame();
    const CFrame firstTarget(Vector3(10.0f, 5.0f, -2.0f),
                             Quaternion::fromAxisAngle(Vector3(0, 1, 0), 90.0f));
    const CFrame firstDelta = firstTarget * initialHandle.inverse();

    workspace->initPhysics();
    auto* physics = workspace->getPhysicsEngine();
    physics->moveWeldAssembly(handle, firstTarget);

    int failures = 0;
    expect(sameCFrame(handle->getWorldCFrame(), firstTarget),
           "actor未作成でもHandleが目標姿勢へ移動する", failures);
    expect(sameCFrame(blade->getWorldCFrame(), firstDelta * initialBlade),
           "actor未作成でもTool外のWeld部品が同じ変換で追従する", failures);
    expect(sameCFrame(guard->getWorldCFrame(), firstDelta * initialGuard),
           "actor未作成でも複数のWeld部品が同じ変換で追従する", failures);

    physics->update(*workspace, 1.0f / 60.0f);
    expect(physics->hasBody(*handle) &&
           physics->sharesBody(*handle, *blade) &&
           physics->sharesBody(*handle, *guard),
           "物理登録後にWeld連結体が1つのcompound actorを共有する", failures);

    const CFrame bladeRelative = handle->getWorldCFrame().inverse() * blade->getWorldCFrame();
    const CFrame guardRelative = handle->getWorldCFrame().inverse() * guard->getWorldCFrame();
    const CFrame secondTarget(Vector3(-8.0f, 7.0f, 4.0f),
                              Quaternion::fromAxisAngle(Vector3(1, 0, 0), 35.0f));
    physics->moveWeldAssembly(handle, secondTarget);

    expect(sameCFrame(handle->getWorldCFrame(), secondTarget),
           "compound構築後もHandleが目標姿勢へ移動する", failures);
    expect(sameCFrame(handle->getWorldCFrame().inverse() * blade->getWorldCFrame(), bladeRelative),
           "compound構築後もBladeのHandle相対姿勢を維持する", failures);
    expect(sameCFrame(handle->getWorldCFrame().inverse() * guard->getWorldCFrame(), guardRelative),
           "compound構築後もGuardのHandle相対姿勢を維持する", failures);

    const CFrame plainTarget(Vector3(3.0f, 4.0f, 5.0f),
                             Quaternion::fromAxisAngle(Vector3(0, 0, 1), 20.0f));
    physics->moveWeldAssembly(plain, plainTarget);
    expect(sameCFrame(plain->getWorldCFrame(), plainTarget),
           "WeldなしTool部品も単体で追従する", failures);

    // ToolGrip is a runtime-only Weld whose endpoint frames, rather than the
    // authored cube poses, define the handle placement.  Keep this pair
    // separate from the regular Tool assembly so the ordinary Weld checks
    // above continue to exercise their creation-pose behavior.
    auto arm = std::make_shared<BaseCube>(Vector3(20.0f, 8.0f, 0.0f), Vector3(2, 2, 2));
    auto gripHandle = std::make_shared<BaseCube>(Vector3(20.0f, 8.0f, 5.0f), Vector3(1, 1, 1));
    arm->Name = "GripArm";
    gripHandle->Name = "GripHandle";
    arm->Anchored = true;
    workspace->addChild(arm);
    workspace->addChild(gripHandle);
    auto toolGrip = std::make_shared<Weld>(arm, gripHandle);
    toolGrip->Name = "ToolGrip";
    toolGrip->setFrameOverride(CFrame(Vector3(0.0f, 0.0f, -1.0f)), CFrame());
    workspace->addChild(toolGrip);
    physics->update(*workspace, 1.0f / 60.0f);
    const CFrame expectedGripHandle = arm->getWorldCFrame() *
        CFrame(Vector3(0.0f, 0.0f, -1.0f));
    expect(sameCFrame(gripHandle->getWorldCFrame(), expectedGripHandle),
           "ToolGripのframe overrideでHandleを手基準へ配置する", failures);

    expect(tool->IsA("Model") && tool->IsA("Spatial"),
           "ToolはModelおよびSpatialとして振る舞う", failures);

    const auto legacyToolPath = std::filesystem::temp_directory_path() /
        ("recubin_legacy_tool_" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()) + ".yaml");
    {
        std::ofstream legacy(legacyToolPath, std::ios::trunc);
        legacy << "Root:\n  ClassName: Tool\n  Name: LegacyTool\n  Properties:\n"
               << "    Position: [2, 3, 4]\n    Rotation: [0, 0, 0, 1]\n";
    }
    auto legacyTool = std::dynamic_pointer_cast<Tool>(
        SceneLoader::loadScene(legacyToolPath.string()));
    std::error_code legacyToolRemoveError;
    std::filesystem::remove(legacyToolPath, legacyToolRemoveError);
    expect(legacyTool && sameCFrame(legacyTool->getCFrame(), CFrame()) &&
               sameCFrame(legacyTool->GripC1, CFrame(Vector3(-2, -3, -4))),
           "旧ToolのPosition/RotationをGripC1へ移行しModel座標をidentityに保つ", failures);

    const auto modernToolPath = std::filesystem::temp_directory_path() /
        ("recubin_modern_tool_" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()) + ".yaml");
    {
        std::ofstream modern(modernToolPath, std::ios::trunc);
        modern << "Root:\n  ClassName: Tool\n  Name: ModernTool\n  Properties:\n"
               << "    Position: [9, 8, 7]\n    Rotation: [0, 0, 0, 1]\n"
               << "    GripC0:\n      Position: [0, 0, -2]\n"
               << "      Rotation: [0, 0, 0, 1]\n"
               << "    GripC1:\n      Position: [0, 0, 1]\n"
               << "      Rotation: [0, 0, 0, 1]\n";
    }
    auto modernTool = std::dynamic_pointer_cast<Tool>(
        SceneLoader::loadScene(modernToolPath.string()));
    std::error_code modernToolRemoveError;
    std::filesystem::remove(modernToolPath, modernToolRemoveError);
    expect(modernTool && sameCFrame(modernTool->getCFrame(), CFrame(Vector3(9, 8, 7))) &&
               sameCFrame(modernTool->GripC0, CFrame(Vector3(0, 0, -2))) &&
               sameCFrame(modernTool->GripC1, CFrame(Vector3(0, 0, 1))),
           "新形式ToolのPosition/RotationはModel local CFrameとして保持する", failures);

    return failures == 0 ? 0 : 1;
}

int runToolWeldReequipRegression() {
    auto system = std::make_shared<System>();
    auto workspace = std::make_shared<Workspace>();
    auto user = std::make_shared<User>(std::make_unique<NullInputBackend>());
    auto character = std::make_shared<Model>();
    character->Name = "Character";
    auto tool = std::make_shared<Tool>("Tool");
    auto handle = std::make_shared<BaseCube>(Vector3(0.0f, 8.0f, 0.0f), Vector3(1, 1, 1));
    auto member1 = std::make_shared<BaseCube>(Vector3(0.0f, 8.0f, 2.0f), Vector3(1, 1, 3));
    auto member2 = std::make_shared<BaseCube>(Vector3(2.0f, 8.0f, 0.0f), Vector3(3, 1, 1));
    auto member3 = std::make_shared<BaseCube>(Vector3(-2.0f, 8.0f, 0.0f), Vector3(3, 1, 1));
    handle->Name = "Handle";
    member1->Name = "Member1";
    member2->Name = "Member2";
    member3->Name = "Member3";

    system->addChild(workspace);
    system->addChild(user);
    user->initializeInventory();
    workspace->addChild(character);
    user->character = character;
    user->Inventory->addChild(tool);
    tool->addChild(handle);
    tool->addChild(member1);
    tool->addChild(member2);
    tool->addChild(member3);
    tool->Handle = handle;

    for (const auto& member : {member1, member2, member3}) {
        auto weld = std::make_shared<Weld>(handle, member);
        weld->Name = "Handle" + member->Name + "Weld";
        handle->addChild(weld);
    }

    auto expect = [](bool condition, const char* name, int& failures) {
        std::cout << "[ToolWeldReequipRegression] " << (condition ? "PASS" : "FAIL")
                  << ": " << name << "\n";
        if (!condition) ++failures;
    };
    auto updatePhysics = [&] {
        workspace->getPhysicsEngine()->update(*workspace, 1.0f / 60.0f);
    };
    auto allShareActor = [&] {
        Physics* physics = workspace->getPhysicsEngine();
        return physics->hasBody(*handle) &&
               physics->sharesBody(*handle, *member1) &&
               physics->sharesBody(*handle, *member2) &&
               physics->sharesBody(*handle, *member3);
    };

    workspace->initPhysics();
    int failures = 0;

    // Inventory is outside Workspace.  Enter it, leave it, then enter it again: this
    // mirrors the Tool equip lifecycle without relying on input state.
    user->Inventory->removeChild(tool->Name);
    character->addChild(tool);
    updatePhysics();
    expect(allShareActor(), "初回装備で全Weld部品がcompound actorを共有する", failures);

    character->removeChild(tool->Name);
    user->Inventory->addChild(tool);
    updatePhysics();
    expect(!workspace->getPhysicsEngine()->hasBody(*handle) &&
           !workspace->getPhysicsEngine()->hasBody(*member1) &&
           !workspace->getPhysicsEngine()->hasBody(*member2) &&
           !workspace->getPhysicsEngine()->hasBody(*member3),
           "解除時にWorkspace外のTool部品のactorを解放する", failures);

    user->Inventory->removeChild(tool->Name);
    character->addChild(tool);
    updatePhysics();
    expect(allShareActor(), "再装備で全Weld部品がcompound actorを再共有する", failures);

    const CFrame member1Relative = handle->getWorldCFrame().inverse() * member1->getWorldCFrame();
    const CFrame member2Relative = handle->getWorldCFrame().inverse() * member2->getWorldCFrame();
    const CFrame member3Relative = handle->getWorldCFrame().inverse() * member3->getWorldCFrame();
    const CFrame target(Vector3(12.0f, 10.0f, -4.0f),
                        Quaternion::fromAxisAngle(Vector3(0, 1, 0), 45.0f));
    workspace->getPhysicsEngine()->moveWeldAssembly(handle, target);
    expect(sameCFrame(handle->getWorldCFrame(), target), "再装備後もHandleを移動できる", failures);
    expect(sameCFrame(handle->getWorldCFrame().inverse() * member1->getWorldCFrame(), member1Relative) &&
           sameCFrame(handle->getWorldCFrame().inverse() * member2->getWorldCFrame(), member2Relative) &&
           sameCFrame(handle->getWorldCFrame().inverse() * member3->getWorldCFrame(), member3Relative),
           "再装備後も全Weld部品の相対CFrameを維持する", failures);

    return failures == 0 ? 0 : 1;
}

int runScriptOwnedDestroyRegression() {
    int failures = 0;
    auto expect = [&](bool condition, const char* message) {
        std::cout << "[ScriptOwnedDestroy] " << (condition ? "PASS: " : "FAIL: ") << message << '\n';
        if (!condition) ++failures;
    };

    auto runCase = [&](bool destroyTool, bool equipBeforeCharacterDestroy) {
        auto system = std::make_shared<System>();
        auto workspace = std::make_shared<Workspace>();
        auto user = std::make_shared<User>(std::make_unique<NullInputBackend>());
        system->addChild(workspace);
        system->addChild(user);
        user->initializeInventory();
        user->spawnCharacter(system.get(), workspace.get());
        auto character = user->character;
        expect(character && user->humanoid, "Character and Humanoid are initialized");
        if (!character || !user->humanoid) return;
        workspace->addChild(character);
        user->setCharacterFromScript(character);
        workspace->initPhysics();
        auto* physics = workspace->getPhysicsEngine();
        physics->update(*workspace, 1.0f / 60.0f);

        std::shared_ptr<Tool> tool;
        std::shared_ptr<Weld> grip;
        int slot = -1;
        if (destroyTool || equipBeforeCharacterDestroy) {
            auto invalidTool = std::make_shared<Tool>("MissingHandleTool");
            const int invalidSlot = user->addToolToSlot(invalidTool);
            const bool invalidEquipped = invalidSlot >= 0 && user->selectToolSlot(invalidSlot + 1);
            expect(!invalidEquipped && !user->currentTool && !invalidTool->Equipped &&
                       invalidTool->Parent.lock() == user->Inventory &&
                       user->getToolInSlot(invalidSlot) == invalidTool,
                   "Failed grip creation returns Tool to its slot");
            if (invalidSlot >= 0) user->removeToolFromSlot(invalidSlot);
            tool = std::make_shared<Tool>("ProbeTool");
            auto handle = std::make_shared<BaseCube>(Vector3(0, 5, 0), Vector3(1, 1, 1));
            handle->Name = "Handle";
            tool->addChild(handle);
            tool->Handle = handle;
            slot = user->addToolToSlot(tool);
            const bool equipped = slot >= 0 && user->selectToolSlot(slot + 1);
            grip = user->m_toolWeld;
            expect(equipped && user->currentTool == tool && tool->Equipped && grip,
                   "Tool is equipped with a grip");
            if (!equipped || !grip) return;
            const bool unequipped = user->selectToolSlot(slot + 1);
            expect(unequipped && !user->currentTool && !tool->Equipped &&
                       tool->Parent.lock() == user->Inventory && user->getToolInSlot(slot) == tool,
                   "Unequip returns Tool to Inventory and preserves slot");
            const bool reequipped = user->selectToolSlot(slot + 1);
            grip = user->m_toolWeld;
            expect(reequipped && user->currentTool == tool && tool->Equipped && grip,
                   "Tool can be equipped again");
            if (!reequipped || !grip) return;
        } else {
            expect(user->getControlMode() == User::ControlMode::Character,
                   "User is in Character control mode");
        }

        auto script = std::make_shared<Script>();
        script->Name = "OwnedDestroyProbe";
        script->Source = destroyTool
            ? "workspace.PlayerCharacter.ProbeTool:Destroy()"
            : "workspace.PlayerCharacter:Destroy()";
        workspace->addChild(script);
        LuauEngine engine;
        engine.setWorkspace(workspace);
        std::cout << "[ScriptOwnedDestroy] " << script->Source << '\n';
        expect(engine.execute(*script), "Luau Destroy executes");
        expect(destroyTool ? tool->Parent.expired() : character->Parent.expired(),
               "Destroyed instance is unparented");
        auto checkState = [&]() {
            if (destroyTool) {
                expect(!user->currentTool && !tool->Equipped && user->currentSlotIndex == -1,
                       "Equipment state is cleared");
                expect(!user->getToolInSlot(slot), "Tool slot is cleared");
                expect(!user->m_toolWeld && grip->Parent.expired(), "ToolGrip is removed");
            } else {
                expect(!user->character && !user->humanoid, "User character references are cleared");
                expect(user->getControlMode() == User::ControlMode::Free, "User returns to Free control mode");
                if (equipBeforeCharacterDestroy) {
                    expect(!user->currentTool && !tool->Equipped && !user->m_toolWeld &&
                               grip->Parent.expired(),
                           "Character destruction clears equipped Tool and grip");
                }
            }
        };
        checkState();
        physics->update(*workspace, 1.0f / 60.0f);
        std::cout << "[ScriptOwnedDestroy] After physics update\n";
        checkState();
    };

    runCase(true, false);
    runCase(false, false);
    runCase(false, true);
    return failures == 0 ? 0 : 1;
}

int runToolRespawnRegression() {
    auto system = std::make_shared<System>();
    auto workspace = std::make_shared<Workspace>();
    auto user = std::make_shared<User>(std::make_unique<NullInputBackend>());
    system->addChild(workspace);
    system->addChild(user);
    user->initializeInventory();

    user->spawnCharacter(system.get(), workspace.get());
    workspace->addChild(user->character);
    auto oldCharacter = user->character;

    auto tool = std::make_shared<Tool>("RespawnTool");
    auto handle = std::make_shared<BaseCube>(
        Vector3(40.0f, 12.0f, -30.0f), Vector3(1, 1, 1));
    auto member = std::make_shared<BaseCube>(
        Vector3(40.0f, 12.0f, -27.0f), Vector3(1, 1, 3));
    handle->Name = "Handle";
    member->Name = "Member";
    tool->addChild(handle);
    tool->addChild(member);
    tool->Handle = handle;
    auto weld = std::make_shared<Weld>(handle, member);
    weld->Name = "HandleMemberWeld";
    handle->addChild(weld);

    const int slotIndex = user->addToolToSlot(tool, 3);
    user->currentTool = tool;
    user->currentSlotIndex = slotIndex;
    tool->Equipped = true;
    oldCharacter->addChild(tool);

    workspace->initPhysics();
    workspace->getPhysicsEngine()->update(*workspace, 1.0f / 60.0f);

    auto expect = [](bool condition, const char* name, int& failures) {
        std::cout << "[ToolRespawnRegression] " << (condition ? "PASS" : "FAIL")
                  << ": " << name << "\n";
        if (!condition) ++failures;
    };

    int failures = 0;
    const auto previousMode = user->getControlMode();
    expect(workspace->getPhysicsEngine()->hasBody(*handle) &&
           workspace->getPhysicsEngine()->sharesBody(*handle, *member),
           "死亡前の装備Toolがcompound actorを持つ", failures);

    user->respawnCharacter();
    auto newCharacter = user->character;

    expect(user->getControlMode() == previousMode,
           "respawnで操作モードを維持する", failures);

    expect(newCharacter && newCharacter != oldCharacter,
           "respawnで新しいcharacterが生成される", failures);
    expect(tool->Parent.lock() == newCharacter &&
           newCharacter->children.contains(tool->Name),
           "装備Toolが新しいcharacterの子へ移る", failures);
    expect(tool->Equipped && user->currentTool == tool &&
           user->currentSlotIndex == slotIndex &&
           user->getToolInSlot(slotIndex) == tool,
           "装備状態・currentTool・スロット番号を維持する", failures);
    expect(!user->Inventory->children.contains(tool->Name),
           "再装備後のToolがInventoryに残らない", failures);
    expect(!oldCharacter->children.contains(tool->Name),
           "旧characterにToolが残らない", failures);

    workspace->getPhysicsEngine()->update(*workspace, 1.0f / 60.0f);
    expect(workspace->getPhysicsEngine()->hasBody(*handle) &&
           workspace->getPhysicsEngine()->sharesBody(*handle, *member),
           "respawn後の物理更新でToolのcompound actorを再構築する", failures);

    return failures == 0 ? 0 : 1;
}

int runStarterWeldRenameRegression() {
    int failures = 0;
    auto expect = [&](bool condition, const char* message) {
        std::cout << "[StarterWeldRename] "
                  << (condition ? "PASS: " : "FAIL: ") << message << '\n';
        if (!condition) ++failures;
    };
    auto containsInstance = [](const std::vector<std::shared_ptr<BaseCube>>& values,
                               const BaseCube* expected) {
        return std::any_of(values.begin(), values.end(),
                           [expected](const auto& value) {
                               return value.get() == expected;
                           });
    };

    auto system = std::make_shared<System>();
    auto starter = std::make_shared<StarterCharacter>();
    auto hair = std::make_shared<Cube>(Vector3{}, Vector3(1, 1, 1));
    auto head = std::make_shared<Sphere>(Vector3{}, Vector3(1, 1, 1));
    hair->Name = "Hair";
    head->Name = "Head";
    system->addChild(starter);
    starter->addChild(hair);
    starter->addChild(head);
    auto weld = std::make_shared<Weld>(hair, head);
    hair->addChild(weld);
    auto noCollision = std::make_shared<NoCollision>(hair, head);
    starter->addChild(noCollision);

    hair->renameTo("HairTemporary");
    head->renameTo("HeadTemporary");
    auto hairCollision = std::make_shared<Cube>(
        Vector3{}, Vector3(1, 1, 1));
    auto headCollision = std::make_shared<Sphere>(
        Vector3{}, Vector3(1, 1, 1));
    hairCollision->Name = "Hair";
    headCollision->Name = "Head";
    starter->addChild(hairCollision);
    starter->addChild(headCollision);
    hair->renameTo("Hair");
    head->renameTo("Head");
    expect(hair->Name == "Hair1" && head->Name == "Head1" &&
               starter->getChild("Hair1") == hair.get() &&
               starter->getChild("Head1") == head.get(),
           "collision renames update instance names and parent lookup keys");

    hair->renameTo("Ponytail");
    head->renameTo("Face");
    hair->renameTo("Hair");
    head->renameTo("Head");
    weld->refreshRefNames();
    expect(hair->Name == "Hair1" && head->Name == "Head1" &&
               weld->m_cube0Name == "StarterCharacter\\Hair1" &&
               weld->m_cube1Name == "StarterCharacter\\Head1",
           "save-time refresh follows repeated and collision-renamed parts");

    const auto savePath = std::filesystem::temp_directory_path() /
        ("recubin_starter_weld_rename_" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()) +
         ".yaml");
    SceneLoader::saveScene(system.get(), savePath.string());
    const std::string saved = FileLoader::readText(savePath.string());
    std::error_code removeError;
    std::filesystem::remove(savePath, removeError);
    expect(saved.find("Cube0: StarterCharacter\\Hair1") != std::string::npos &&
               saved.find("Cube1: StarterCharacter\\Head1") != std::string::npos,
           "scene serialization writes refreshed StarterCharacter paths");

    auto character = User::buildCharacterModel(system.get(), "PlayerCharacter");
    std::shared_ptr<BaseCube> clonedHair;
    std::shared_ptr<BaseCube> clonedHead;
    if (character) {
        if (auto it = character->children.find("Hair1");
            it != character->children.end())
            clonedHair = std::dynamic_pointer_cast<BaseCube>(it->second);
        if (auto it = character->children.find("Head1");
            it != character->children.end())
            clonedHead = std::dynamic_pointer_cast<BaseCube>(it->second);
    }
    const auto clonedAssembly = clonedHair
        ? Weld::collectAssembly(clonedHair, *character)
        : std::vector<std::shared_ptr<BaseCube>>{};
    expect(clonedHair && clonedHead &&
               containsInstance(clonedAssembly, clonedHair.get()) &&
               containsInstance(clonedAssembly, clonedHead.get()) &&
               !containsInstance(clonedAssembly, hair.get()) &&
               !containsInstance(clonedAssembly, head.get()),
           "character clone Weld targets renamed clone parts, not template parts");

    std::shared_ptr<NoCollision> clonedNoCollision;
    std::shared_ptr<Weld> clonedWeld;
    if (character) {
        if (auto hairChild = character->children.find("Hair1"); hairChild != character->children.end() && hairChild->second) {
            for (const auto& [n, c] : hairChild->second->children) {
                if (c && c->IsA("Weld")) clonedWeld = std::dynamic_pointer_cast<Weld>(c);
            }
        }
        for (const auto& [n, c] : character->children) {
            if (c && c->IsA("NoCollision")) clonedNoCollision = std::dynamic_pointer_cast<NoCollision>(c);
        }
    }
    expect(clonedWeld && clonedWeld->m_cube0Name == "PlayerCharacter\\Hair1" &&
           clonedWeld->m_cube1Name == "PlayerCharacter\\Head1",
           "cloned Weld constraint paths are rewired to target PlayerCharacter");
    expect(clonedNoCollision && clonedNoCollision->m_cube0Name == "PlayerCharacter\\Hair1" &&
           clonedNoCollision->m_cube1Name == "PlayerCharacter\\Head1",
           "cloned NoCollision constraint paths are rewired to target PlayerCharacter");

    auto localHair = starter->children.contains("Hair1")
        ? std::dynamic_pointer_cast<BaseCube>(starter->children.at("Hair1"))
        : nullptr;
    auto localHead = starter->children.contains("Head1")
        ? std::dynamic_pointer_cast<BaseCube>(starter->children.at("Head1"))
        : nullptr;
    const auto localAssembly = localHair
        ? Weld::collectAssembly(localHair, *starter)
        : std::vector<std::shared_ptr<BaseCube>>{};
    expect(localHair && localHead && containsInstance(localAssembly, localHead.get()),
           "self-contained StarterCharacter Hair/Head paths resolve to a Weld assembly");

    std::cout << "[StarterWeldRename] failures=" << failures
              << " result=" << (failures == 0 ? "PASS" : "FAIL") << '\n';
    return failures == 0 ? 0 : 1;
}

int runStarterAccessoryWeldRegression() {
    int failures = 0;
    auto expect = [&](bool condition, const char* message) {
        std::cout << "[StarterAccessoryWeld] "
                  << (condition ? "PASS: " : "FAIL: ") << message << '\n';
        if (!condition) ++failures;
    };
    auto cframeNear = [](const CFrame& first, const CFrame& second) {
        const float rotationDot = std::abs(
            first.Rotation.w * second.Rotation.w +
            first.Rotation.x * second.Rotation.x +
            first.Rotation.y * second.Rotation.y +
            first.Rotation.z * second.Rotation.z);
        return positionDistance(first.Position, second.Position) < 0.002f &&
               std::abs(1.0f - rotationDot) < 0.002f;
    };
    auto contains = [](const std::vector<std::shared_ptr<BaseCube>>& assembly,
                       const BaseCube* expected) {
        return std::any_of(assembly.begin(), assembly.end(),
            [expected](const auto& member) { return member.get() == expected; });
    };
    auto finiteVector = [](const Vector3& value) {
        return std::isfinite(value.x) && std::isfinite(value.y) &&
               std::isfinite(value.z);
    };
    auto finiteCFrame = [&](const CFrame& value) {
        const Quaternion& rotation = value.Rotation;
        return finiteVector(value.Position) && std::isfinite(rotation.w) &&
               std::isfinite(rotation.x) && std::isfinite(rotation.y) &&
               std::isfinite(rotation.z);
    };
    auto vectorLength = [](const Vector3& value) {
        return std::sqrt(value.x * value.x + value.y * value.y + value.z * value.z);
    };

    auto system = std::make_shared<System>();
    auto starter = std::make_shared<StarterCharacter>();
    CharacterRig::buildDefaultRigParts(starter);
    auto templateHeadIt = starter->children.find("Head");
    auto templateHead = templateHeadIt != starter->children.end()
        ? std::dynamic_pointer_cast<BaseCube>(templateHeadIt->second)
        : nullptr;
    if (!templateHead) {
        expect(false, "default StarterCharacter contains Head");
        return 1;
    }
    auto templateHair = std::make_shared<Cube>(Vector3{}, Vector3(1.5f, 0.8f, 1.4f));
    templateHair->Name = "Hair";
    templateHair->Anchored = true;
    templateHair->CanCollide = false;
    const CFrame initialHairRelative(
        Vector3(0.2f, 0.85f, 0.1f),
        Quaternion::fromAxisAngle(Vector3(0, 1, 0), 17.0f));
    templateHair->setCFrame(templateHead->getCFrame() * initialHairRelative);
    starter->addChild(templateHair);
    auto templateWeld = std::make_shared<Weld>(templateHead, templateHair);
    templateWeld->Name = "HairWeld";
    templateHead->addChild(templateWeld);

    auto templateGlasses = std::make_shared<Cube>(Vector3{}, Vector3(1.7f, 0.3f, 0.3f));
    templateGlasses->Name = "Glasses";
    templateGlasses->Anchored = true;
    templateGlasses->CanCollide = false;
    const CFrame initialGlassesRelative(
        Vector3(0.0f, 0.05f, -0.62f),
        Quaternion::fromAxisAngle(Vector3(0, 1, 0), -9.0f));
    templateGlasses->setCFrame(templateHead->getCFrame() * initialGlassesRelative);
    starter->addChild(templateGlasses);
    auto glassesWeld = std::make_shared<Weld>(templateHead, templateGlasses);
    glassesWeld->Name = "GlassesWeld";
    templateHead->addChild(glassesWeld);
    system->addChild(starter);

    auto first = User::buildCharacterModel(system.get(), "CharacterA");
    auto second = User::buildCharacterModel(system.get(), "CharacterB");
    auto workspace = std::make_shared<Workspace>();
    workspace->Name = "StarterAccessoryWeldRegression";
    workspace->Gravity = Vector3(0, 0, 0);
    system->addChild(workspace);
    workspace->addChild(first);
    workspace->addChild(second);

    struct RigParts {
        std::shared_ptr<Humanoid> humanoid;
        std::shared_ptr<BaseCube> root;
        std::shared_ptr<BaseCube> head;
        std::shared_ptr<BaseCube> hair;
        std::shared_ptr<BaseCube> glasses;
        std::vector<std::shared_ptr<BaseCube>> bodyParts;
    };
    auto getParts = [](const std::shared_ptr<Model>& model) {
        RigParts parts;
        if (!model) return parts;
        auto find = [&](const char* name) -> std::shared_ptr<Instance> {
            auto it = model->children.find(name);
            return it != model->children.end() ? it->second : nullptr;
        };
        parts.humanoid = std::dynamic_pointer_cast<Humanoid>(find("Humanoid"));
        parts.root = std::dynamic_pointer_cast<BaseCube>(find("Root"));
        parts.head = std::dynamic_pointer_cast<BaseCube>(find("Head"));
        parts.hair = std::dynamic_pointer_cast<BaseCube>(find("Hair"));
        parts.glasses = std::dynamic_pointer_cast<BaseCube>(find("Glasses"));
        constexpr std::array<const char*, 9> partNames = {
            "Root", "Torso", "Head", "LeftArm", "RightArm",
            "LeftLeg", "RightLeg", "Hair", "Glasses"
        };
        for (const char* name : partNames) {
            if (auto part = std::dynamic_pointer_cast<BaseCube>(find(name)))
                parts.bodyParts.push_back(std::move(part));
        }
        return parts;
    };
    RigParts a = getParts(first);
    RigParts b = getParts(second);
    expect(first && second && a.humanoid && a.root && a.head && a.hair && a.glasses &&
               b.humanoid && b.root && b.head && b.hair && b.glasses &&
               a.bodyParts.size() == 9 && b.bodyParts.size() == 9,
           "two standard StarterCharacter clones contain independent accessory rigs");
    if (!a.humanoid || !a.root || !a.head || !a.hair || !a.glasses ||
        !b.humanoid || !b.root || !b.head || !b.hair || !b.glasses) {
        return 1;
    }

    const CFrame hairRelativeA = a.head->getWorldCFrame().inverse() * a.hair->getWorldCFrame();
    const CFrame hairRelativeB = b.head->getWorldCFrame().inverse() * b.hair->getWorldCFrame();
    const CFrame glassesRelativeA =
        a.head->getWorldCFrame().inverse() * a.glasses->getWorldCFrame();
    const CFrame glassesRelativeB =
        b.head->getWorldCFrame().inverse() * b.glasses->getWorldCFrame();

    const auto assemblyA = Weld::collectAssembly(a.head, *first);
    const auto assemblyB = Weld::collectAssembly(b.head, *second);
    expect(contains(assemblyA, a.head.get()) && contains(assemblyA, a.hair.get()) &&
               contains(assemblyA, a.glasses.get()) &&
               !contains(assemblyA, b.head.get()) && !contains(assemblyA, b.hair.get()) &&
               !contains(assemblyA, b.glasses.get()) &&
               contains(assemblyB, b.head.get()) && contains(assemblyB, b.hair.get()) &&
               contains(assemblyB, b.glasses.get()) &&
               !contains(assemblyB, a.head.get()) && !contains(assemblyB, a.hair.get()) &&
               !contains(assemblyB, a.glasses.get()),
           "each cloned Weld assembly excludes the other character");

    // Spawn the two complete rigs apart before native bodies are constructed.
    // Preserve both accessory offsets so compound-local poses start valid.
    a.root->setCFrame(CFrame(Vector3(12.0f, 5.0f, -3.0f)));
    b.root->setCFrame(CFrame(Vector3(-14.0f, 8.0f, 6.0f)));
    a.humanoid->applyBodyAnimation(false, false);
    b.humanoid->applyBodyAnimation(false, false);
    a.hair->setWorldCFrame(a.head->getWorldCFrame() * hairRelativeA);
    a.glasses->setWorldCFrame(a.head->getWorldCFrame() * glassesRelativeA);
    b.hair->setWorldCFrame(b.head->getWorldCFrame() * hairRelativeB);
    b.glasses->setWorldCFrame(b.head->getWorldCFrame() * glassesRelativeB);

    workspace->initPhysics();
    Physics* physics = workspace->getPhysicsEngine();
    if (physics && physics->isAvailable()) {
        physics->setGravity(Vector3(0, 0, 0));
        physics->update(*workspace, 1.0f / 60.0f);
        // Rootだけを動かしても残りの部位はMotor6Dの物理ジョイントで遅れて追従するため、
        // リグ全体(溶接アセンブリごと)をRootの目標姿勢へ動かす。
        auto moveRig = [](const std::shared_ptr<Model>& model,
                          const std::shared_ptr<BaseCube>& root,
                          const CFrame& rootTarget) {
            const CFrame delta = rootTarget * root->getWorldCFrame().inverse();
            model->pivotTo(delta * model->getPivotCFrame());
        };
        expect(physics->sharesBody(*a.head, *a.hair) &&
                   physics->sharesBody(*a.head, *a.glasses) &&
                   physics->sharesBody(*b.head, *b.hair) &&
                   physics->sharesBody(*b.head, *b.glasses) &&
                   !physics->sharesBody(*a.head, *b.head),
               "multiple anchored accessories form one independent compound per rig");

        const CFrame secondHeadBefore = b.head->getWorldCFrame();
        const CFrame secondHairBefore = b.hair->getWorldCFrame();
        const CFrame secondGlassesBefore = b.glasses->getWorldCFrame();
        moveRig(first, a.root, CFrame(
            Vector3(12.0f, 5.0f, -3.0f),
            Quaternion::fromAxisAngle(Vector3(0, 1, 0), 35.0f)));
        a.humanoid->applyBodyAnimation(false, false);
        expect(finiteCFrame(a.head->getWorldCFrame()) &&
                   finiteCFrame(a.hair->getWorldCFrame()) &&
                   positionDistance(a.hair->getWorldPosition(),
                                    a.root->getWorldPosition()) < 12.0f &&
                   cframeNear(secondHeadBefore, b.head->getWorldCFrame()) &&
                   cframeNear(secondHairBefore, b.hair->getWorldCFrame()) &&
                   cframeNear(secondGlassesBefore, b.glasses->getWorldCFrame()),
               "explicit rig update keeps every accessory finite and preserves the other rig");

        moveRig(second, b.root, CFrame(
            Vector3(-14.0f, 8.0f, 6.0f),
            Quaternion::fromAxisAngle(Vector3(0, 1, 0), -50.0f)));
        b.humanoid->applyBodyAnimation(false, false);
        expect(cframeNear(hairRelativeA,
                   a.head->getWorldCFrame().inverse() * a.hair->getWorldCFrame()) &&
                   cframeNear(glassesRelativeA,
                   a.head->getWorldCFrame().inverse() * a.glasses->getWorldCFrame()) &&
                   cframeNear(hairRelativeB,
                   b.head->getWorldCFrame().inverse() * b.hair->getWorldCFrame()) &&
                   cframeNear(glassesRelativeB,
                   b.head->getWorldCFrame().inverse() * b.glasses->getWorldCFrame()),
               "one compound sync follows both anchored accessories from each Head driver");

        bool relativePosesPreserved = true;
        bool finiteAndNearRoots = true;
        bool rigsRemainSeparated = true;
        bool velocitiesRemainBounded = true;
        float maxPartDistance = 0.0f;
        float maxRootSpeed = 0.0f;
        std::string farthestPart;
        int farthestFrame = -1;
        int fastestFrame = -1;
        constexpr int frameCount = 180;
        for (int frame = 0; frame < frameCount; ++frame) {
            const float phase = static_cast<float>(frame);
            const CFrame rootTargetA(
                Vector3(16.0f + phase * 0.025f,
                        9.0f + std::sin(phase * 0.07f) * 0.6f,
                        -5.0f + std::cos(phase * 0.05f) * 0.8f),
                Quaternion::fromAxisAngle(Vector3(0, 1, 0), phase * 1.35f));
            const CFrame rootTargetB(
                Vector3(-18.0f - phase * 0.02f,
                        12.0f + std::cos(phase * 0.06f) * 0.7f,
                        6.0f + std::sin(phase * 0.04f) * 0.9f),
                Quaternion::fromAxisAngle(Vector3(0, 1, 0), -phase * 1.1f));

            moveRig(first, a.root, rootTargetA);
            moveRig(second, b.root, rootTargetB);
            a.humanoid->applyBodyAnimation(false, false);
            b.humanoid->applyBodyAnimation(false, false);

            auto validate = [&]() {
                relativePosesPreserved = relativePosesPreserved &&
                    cframeNear(hairRelativeA,
                        a.head->getWorldCFrame().inverse() * a.hair->getWorldCFrame()) &&
                    cframeNear(glassesRelativeA,
                        a.head->getWorldCFrame().inverse() * a.glasses->getWorldCFrame()) &&
                    cframeNear(hairRelativeB,
                        b.head->getWorldCFrame().inverse() * b.hair->getWorldCFrame()) &&
                    cframeNear(glassesRelativeB,
                        b.head->getWorldCFrame().inverse() * b.glasses->getWorldCFrame());
                for (const auto& part : a.bodyParts) {
                    const float distance = part
                        ? positionDistance(part->getWorldPosition(), a.root->getWorldPosition())
                        : std::numeric_limits<float>::infinity();
                    if (distance > maxPartDistance) {
                        maxPartDistance = distance;
                        farthestPart = std::string("A/") + (part ? part->Name : "missing");
                        farthestFrame = frame;
                    }
                    finiteAndNearRoots = finiteAndNearRoots && part &&
                        finiteCFrame(part->getWorldCFrame()) &&
                        distance < 12.0f;
                }
                for (const auto& part : b.bodyParts) {
                    const float distance = part
                        ? positionDistance(part->getWorldPosition(), b.root->getWorldPosition())
                        : std::numeric_limits<float>::infinity();
                    if (distance > maxPartDistance) {
                        maxPartDistance = distance;
                        farthestPart = std::string("B/") + (part ? part->Name : "missing");
                        farthestFrame = frame;
                    }
                    finiteAndNearRoots = finiteAndNearRoots && part &&
                        finiteCFrame(part->getWorldCFrame()) &&
                        distance < 12.0f;
                }
                rigsRemainSeparated = rigsRemainSeparated &&
                    positionDistance(a.head->getWorldPosition(), b.head->getWorldPosition()) > 20.0f;
                const Vector3 velocityA = physics->getLinearVelocity(*a.root);
                const Vector3 velocityB = physics->getLinearVelocity(*b.root);
                const float speed = std::max(vectorLength(velocityA), vectorLength(velocityB));
                if (speed > maxRootSpeed) {
                    maxRootSpeed = speed;
                    fastestFrame = frame;
                }
                velocitiesRemainBounded = velocitiesRemainBounded &&
                    finiteVector(velocityA) && finiteVector(velocityB) &&
                    vectorLength(velocityA) < 100.0f && vectorLength(velocityB) < 100.0f;
            };

            validate();
            physics->update(*workspace, 1.0f / 60.0f);
            validate();
        }

        expect(relativePosesPreserved,
               "Head/Hair/Glasses relative poses survive 180 compound sync frames");
        expect(finiteAndNearRoots,
               "all body and accessory parts remain finite and near their own Root");
        expect(rigsRemainSeparated,
               "continuous translation and rotation never mixes the two rig assemblies");
        expect(velocitiesRemainBounded,
               "compound pose synchronization leaves Root velocities finite and bounded");
        if (!finiteAndNearRoots || !velocitiesRemainBounded) {
            std::cout << "[StarterAccessoryWeld] diagnostics maxPartDistance="
                      << maxPartDistance << " part=" << farthestPart
                      << " frame=" << farthestFrame << " maxRootSpeed="
                      << maxRootSpeed << " speedFrame=" << fastestFrame << '\n';
        }
    } else {
        std::cout << "[StarterAccessoryWeld] SKIP: physics backend unavailable\n";
    }

    std::cout << "[StarterAccessoryWeld] failures=" << failures
              << " result=" << (failures == 0 ? "PASS" : "FAIL") << '\n';
    return failures == 0 ? 0 : 1;
}

int runStarterRootSpawnRegression() {
    int failures = 0;
    auto expect = [&](bool condition, const char* message) {
        std::cout << "[StarterRootSpawn] "
                  << (condition ? "PASS: " : "FAIL: ") << message << '\n';
        if (!condition) ++failures;
    };

    auto system = std::make_shared<System>();
    auto workspace = std::make_shared<Workspace>();
    workspace->Name = "StarterRootSpawnRegression";
    system->addChild(workspace);

    auto starter = std::make_shared<StarterCharacter>();
    starter->Name = "StarterCharacter";
    CharacterRig::buildDefaultRigParts(starter);
    auto templateRoot = std::dynamic_pointer_cast<BaseCube>(
        starter->children.contains("Root") ? starter->children.at("Root") : nullptr);
    if (!templateRoot) {
        expect(false, "default StarterCharacter contains Root");
        return 1;
    }
    templateRoot->Anchored = true;
    templateRoot->CanCollide = false;
    system->addChild(starter);

    auto user = std::make_shared<User>(std::make_unique<NullInputBackend>());
    system->addChild(user);
    user->initializeInventory();

    LuauEngine engine;
    engine.setWorkspace(workspace);
    engine.setSystem(system.get());
    engine.setGlobalInstance("User", user);
    bool eventSawNormalizedRoot = false;
    const auto oldLogHook = g_luauLogHook;
    g_luauLogHook = [&](const std::string& message) {
        if (message.find("[StarterRootSpawnEvent]") != std::string::npos)
            eventSawNormalizedRoot = true;
    };
    auto listener = std::make_shared<Script>();
    listener->Name = "StarterRootSpawnListener";
    listener->Source =
        "User.CharacterAdded:Connect(function(character) "
        "local root = character:WaitChild('Root') "
        "if root and root.Anchored == false and root.CanCollide == true then "
        "print('[StarterRootSpawnEvent]') end end)";
    workspace->addChild(listener);
    expect(engine.execute(*listener),
           "CharacterAdded Root normalization listener starts successfully");

    const Vector3 spawnPosition(0.0f, 16.0f, 0.0f);
    user->spawnCharacter(system.get(), workspace.get(), spawnPosition);
    g_luauLogHook = oldLogHook;
    auto root = user->humanoid ? user->humanoid->getRootPart() : nullptr;
    expect(root && !root->Anchored && root->CanCollide,
           "spawnCharacter normalizes only the cloned local Root physics flags");
    expect(eventSawNormalizedRoot,
           "CharacterAdded observes the normalized Root before firing completes");
    expect(templateRoot->Anchored && !templateRoot->CanCollide,
           "saved StarterCharacter Root flags remain unchanged for serialization and retry");
    if (!user->character || !root) return 1;

    auto floor = std::make_shared<BaseCube>(
        Vector3(0.0f, -1.0f, 0.0f), Vector3(64.0f, 2.0f, 64.0f));
    floor->Name = "Floor";
    floor->Anchored = true;
    workspace->addChild(floor);
    workspace->addChild(user->character);
    workspace->initPhysics();
    Physics* physics = workspace->getPhysicsEngine();
    expect(physics && physics->isAvailable(),
           "selected physics backend is available for spawned Root simulation");
    if (physics && physics->isAvailable()) {
        const float initialY = root->getWorldPosition().y;
        float minimumY = initialY;
        for (int frame = 0; frame < 300; ++frame) {
            physics->update(*workspace, 1.0f / 60.0f);
            minimumY = std::min(minimumY, root->getWorldPosition().y);
        }
        const float finalY = root->getWorldPosition().y;
        const Vector3 finalVelocity = physics->getLinearVelocity(*root);
        const bool finiteVelocity = std::isfinite(finalVelocity.x) &&
            std::isfinite(finalVelocity.y) && std::isfinite(finalVelocity.z);
        const bool settled = initialY > 10.0f && minimumY < 3.0f &&
            finalY > 0.5f && finalY < 1.5f && finiteVelocity &&
            std::abs(finalVelocity.y) < 1.0f;
        expect(settled,
               "normalized Root falls from the spawn height and settles on the floor");
        if (!settled) {
            std::cout << "[StarterRootSpawn] diagnostics backend="
                      << (physics->getBackendType() == PhysicsBackendType::Box3D
                              ? "box3d" : "physx")
                      << " initialY=" << initialY << " minimumY=" << minimumY
                      << " finalY=" << finalY << " velocity=["
                      << finalVelocity.x << ',' << finalVelocity.y << ','
                      << finalVelocity.z << "]\n";
        }
    }

    std::cout << "[StarterRootSpawn] failures=" << failures
              << " result=" << (failures == 0 ? "PASS" : "FAIL") << '\n';
    return failures == 0 ? 0 : 1;
}

int runSpawnLocationRegression() {
    int failures = 0;
    auto expect = [&](bool condition, const char* message) {
        std::cout << "[SpawnLocation] "
                  << (condition ? "PASS: " : "FAIL: ") << message << '\n';
        if (!condition) ++failures;
    };
    auto cframeNear = [](const CFrame& first, const CFrame& second) {
        const float dot = std::abs(
            first.Rotation.w * second.Rotation.w +
            first.Rotation.x * second.Rotation.x +
            first.Rotation.y * second.Rotation.y +
            first.Rotation.z * second.Rotation.z);
        return positionDistance(first.Position, second.Position) < 0.002f &&
               std::abs(1.0f - dot) < 0.002f;
    };

    auto spawnDefaults = std::make_shared<SpawnLocation>();
    expect(spawnDefaults->Name == "SpawnLocation" &&
               spawnDefaults->Size == Vector3(8, 1, 8) &&
               spawnDefaults->Color.r == 1.0f && spawnDefaults->Color.g == 1.0f &&
               spawnDefaults->Color.b == 1.0f && spawnDefaults->Color.a == 1.0f &&
               spawnDefaults->Anchored && spawnDefaults->CanCollide &&
               spawnDefaults->Enabled,
           "default SpawnLocation state matches the editor/runtime contract");
    expect(spawnDefaults->IsA("SpawnLocation") && spawnDefaults->IsA("Cube") &&
               spawnDefaults->IsA("BaseCube") && spawnDefaults->IsA("Spatial") &&
               spawnDefaults->IsA("Instance"),
           "Named supplies the complete SpawnLocation IsA inheritance chain");

    constexpr std::array<const char*, 11> baseCubeClasses = {
        "Cube", "Cylinder", "TriangularPrism", "Wedge", "Truss", "Seat", "Sphere",
        "MeshCube", "LiquidCube", "SpawnLocation", "Skybox"
    };
    bool factoryComplete = true;
    for (const char* className : baseCubeClasses) {
        auto created = createBaseCubeInstance(className);
        factoryComplete = factoryComplete && created &&
            created->getClassName() == className && created->IsA("BaseCube");
    }
    expect(factoryComplete && !createBaseCubeInstance("Folder") &&
               !createBaseCubeInstance("Sun") && !createBaseCubeInstance("Moon"),
           "shared BaseCube factory covers every concrete BaseCube class only");

    spawnDefaults->Enabled = false;
    spawnDefaults->Color = Color4(0.2f, 0.3f, 0.4f, 0.5f);
    spawnDefaults->Locked = true;
    spawnDefaults->MassDensity = 3.5f;
    spawnDefaults->CollisionDetection = CCDMode::Bullet;
    spawnDefaults->LockFlags = PhysicsLockFlags::LinearX | PhysicsLockFlags::AngularY;
    spawnDefaults->addChild(std::make_shared<Folder>());
    auto spawnClone = std::dynamic_pointer_cast<SpawnLocation>(spawnDefaults->clone());
    expect(spawnClone && !spawnClone->Enabled && spawnClone->Color.r == 0.2f &&
               spawnClone->Locked && spawnClone->MassDensity == 3.5f &&
               spawnClone->CollisionDetection == CCDMode::Bullet &&
               spawnClone->LockFlags == spawnDefaults->LockFlags &&
               spawnClone->children.size() == 1 && !spawnClone->lastWorkspace,
           "BaseCube clone helper preserves design/custom state and children without runtime ownership");

    auto liquid = std::make_shared<LiquidCube>(
        Vector3(0, 0, 0), Vector3(4, 2, 4));
    liquid->Density = 4.25f;
    auto liquidClone = std::dynamic_pointer_cast<LiquidCube>(liquid->clone());
    auto sun = std::make_shared<Sun>();
    sun->Angle = Vector2(200.0f, 30.0f);
    auto sunClone = std::dynamic_pointer_cast<Sun>(sun->clone());
    auto skybox = std::make_shared<Skybox>();
    skybox->skyboxPaths[2] = "custom/top.png";
    auto skyboxClone = std::dynamic_pointer_cast<Skybox>(skybox->clone());
    auto seat = std::make_shared<Seat>(
        Vector3(0, 0, 0), Vector3(1, 1, 1));
    seat->Steer = 1.0f;
    seat->Throttle = -1.0f;
    auto seatClone = std::dynamic_pointer_cast<Seat>(seat->clone());
    expect(liquidClone && liquidClone->Density == liquid->Density &&
               sunClone && sunClone->Angle == sun->Angle &&
               skyboxClone && skyboxClone->skyboxPaths[2] == skybox->skyboxPaths[2],
           "BaseCube clone helper keeps each derived class's persistent custom state");
    expect(seatClone && seatClone->Steer == 0.0f && seatClone->Throttle == 0.0f &&
               !seatClone->isOccupied(),
           "BaseCube clone helper excludes Seat live input and occupant runtime state");

    {
        LuauEngine engine;
        auto system = std::make_shared<System>();
        auto workspace = std::make_shared<Workspace>();
        system->addChild(workspace);
        engine.setWorkspace(workspace);
        engine.setSystem(system.get());
        bool luauCreated = false;
        const auto oldLogHook = g_luauLogHook;
        g_luauLogHook = [&](const std::string& message) {
            if (message.find("[SpawnLocationLuau]") != std::string::npos)
                luauCreated = true;
        };
        auto script = std::make_shared<Script>();
        script->Name = "SpawnLocationLuauFactory";
        script->Source =
            "local spawn = Instance.new('SpawnLocation') "
            "spawn.Enabled = false "
            "if spawn:IsA('Cube') and spawn.Enabled == false then "
            "print('[SpawnLocationLuau]') end";
        expect(engine.execute(*script),
               "Luau Instance.new accepts SpawnLocation through the shared factory");
        g_luauLogHook = oldLogHook;
        expect(luauCreated,
               "SpawnLocation Enabled is readable and writable from Luau");
    }

    auto system = std::make_shared<System>();
    auto workspace = std::make_shared<Workspace>();
    system->addChild(workspace);
    auto starter = std::make_shared<StarterCharacter>();
    CharacterRig::buildDefaultRigParts(starter);
    auto templateRoot = std::dynamic_pointer_cast<BaseCube>(starter->children.at("Root"));
    auto templateHead = std::dynamic_pointer_cast<BaseCube>(starter->children.at("Head"));
    templateRoot->setCFrame(CFrame(
        Vector3(1.0f, -1.5f, -2.0f),
        Quaternion::fromAxisAngle(Vector3(0, 1, 0), 12.0f)));
    templateHead->setCFrame(CFrame(Vector3(0, 3, 0)));
    system->addChild(starter);

    auto folderA = std::make_shared<Folder>();
    folderA->Name = "A";
    auto folderZ = std::make_shared<Folder>();
    folderZ->Name = "Z";
    auto spawnA = std::make_shared<SpawnLocation>(Vector3(8, 2, -4));
    spawnA->setRotation(Quaternion::fromEuler(Vector3(20, 45, -15)));
    auto spawnZ = std::make_shared<SpawnLocation>(Vector3(-12, 5, 7));
    spawnZ->setRotation(Quaternion::fromAxisAngle(Vector3(0, 1, 0), -30.0f));
    auto disabled = std::make_shared<SpawnLocation>(Vector3(100, 100, 100));
    disabled->Name = "Disabled";
    disabled->Enabled = false;
    folderA->addChild(spawnA);
    folderA->addChild(disabled);
    folderZ->addChild(spawnZ);
    workspace->addChild(folderZ);
    workspace->addChild(folderA);

    auto spawnUser = [&](std::uint32_t id) {
        auto user = std::make_shared<User>(std::make_unique<NullInputBackend>());
        user->peerId = id;
        user->spawnCharacter(system.get(), workspace.get());
        return user;
    };

    auto user0 = std::make_shared<User>(std::make_unique<NullInputBackend>());
    LuauEngine spawnEventEngine;
    spawnEventEngine.setWorkspace(workspace);
    spawnEventEngine.setSystem(system.get());
    spawnEventEngine.setGlobalInstance("User", user0);
    bool eventSawFinalCFrame = false;
    const auto oldSpawnLogHook = g_luauLogHook;
    g_luauLogHook = [&](const std::string& message) {
        if (message.find("[SpawnLocationEvent]") != std::string::npos)
            eventSawFinalCFrame = true;
    };
    auto spawnListener = std::make_shared<Script>();
    spawnListener->Name = "SpawnLocationListener";
    spawnListener->Source =
        "User.CharacterAdded:Connect(function(character) "
        "local root = character:WaitChild('Root') "
        "local spawn = workspace:WaitChild('A'):WaitChild('SpawnLocation') "
        "local expected = spawn.WorldCFrame * CFrame.new(0, 3.5, 0) "
        "local p, ep, q, eq = root.WorldCFrame.Position, expected.Position, root.WorldCFrame.Rotation, expected.Rotation "
        "local pd = math.abs(p.x-ep.x)+math.abs(p.y-ep.y)+math.abs(p.z-ep.z) "
        "local dot = math.abs(q.w*eq.w+q.x*eq.x+q.y*eq.y+q.z*eq.z) "
        "if pd < 0.002 and math.abs(1-dot) < 0.002 then print('[SpawnLocationEvent]') end end)";
    workspace->addChild(spawnListener);
    expect(spawnEventEngine.execute(*spawnListener),
           "CharacterAdded final-CFrame listener starts successfully");
    user0->spawnCharacter(system.get(), workspace.get());
    g_luauLogHook = oldSpawnLogHook;
    expect(eventSawFinalCFrame,
           "CharacterAdded observes the selected SpawnLocation full CFrame");

    auto user1 = spawnUser(1);
    auto user2 = spawnUser(2);
    auto user3 = spawnUser(3);
    auto root0 = user0->humanoid->getRootPart();
    auto root1 = user1->humanoid->getRootPart();
    auto root2 = user2->humanoid->getRootPart();
    auto root3 = user3->humanoid->getRootPart();
    const CFrame expectedA = spawnA->getWorldCFrame() *
        CFrame(0.0f, spawnA->Size.y * 0.5f + user0->humanoid->getHipHeight(), 0.0f);
    const CFrame expectedZ = spawnZ->getWorldCFrame() *
        CFrame(0.0f, spawnZ->Size.y * 0.5f + user0->humanoid->getHipHeight(), 0.0f);
    expect(cframeNear(root0->getWorldCFrame(), expectedA) &&
               cframeNear(root1->getWorldCFrame(), expectedA) &&
               cframeNear(root2->getWorldCFrame(), expectedZ) &&
               cframeNear(root3->getWorldCFrame(), expectedA),
           "full-path sorting maps peer0/peer1/peer3 to first spawn and peer2 to second");
    expect(root0->getWorldPosition().y > 0.0f &&
               root1->getWorldPosition().y > 0.0f &&
               root2->getWorldPosition().y > 0.0f,
           "saved HipHeight places the Root above each SpawnLocation");
    const CFrame rootToHead = templateRoot->getCFrame().inverse() * templateHead->getCFrame();
    expect(cframeNear(root0->getWorldCFrame().inverse() *
                          user0->humanoid->getHeadPart()->getWorldCFrame(), rootToHead),
           "full CFrame spawn placement preserves the original Root-to-part assembly pose");

    auto playHereUser = std::make_shared<User>(std::make_unique<NullInputBackend>());
    const Vector3 playHere(33, 44, 55);
    playHereUser->spawnCharacter(system.get(), workspace.get(), playHere);
    const auto playHereRoot = playHereUser->humanoid
        ? playHereUser->humanoid->getRootPart()
        : nullptr;
    const auto playHereHead = playHereUser->humanoid
        ? playHereUser->humanoid->getHeadPart()
        : nullptr;
    const CFrame playHereRootToHead = templateRoot->getWorldCFrame().inverse() *
        templateHead->getWorldCFrame();
    expect(playHereRoot && playHereHead &&
               positionDistance(playHereRoot->getWorldPosition(), playHere) < 1e-5f,
           "Play Here places the Humanoid Root at the explicit camera position");
    expect(playHereRoot && playHereHead &&
               cframeNear(playHereRoot->getWorldCFrame().inverse() *
                               playHereHead->getWorldCFrame(),
                           playHereRootToHead),
           "Play Here preserves the rig-relative pose from the authored Root");

    workspace->addChild(user2->character);
    user2->respawnCharacter();
    root2 = user2->humanoid->getRootPart();
    expect(root2 && cframeNear(root2->getWorldCFrame(), expectedZ),
           "respawn reuses the active Workspace and selected SpawnLocation");

    auto emptyWorkspace = std::make_shared<Workspace>();
    auto originUser = std::make_shared<User>(std::make_unique<NullInputBackend>());
    originUser->spawnCharacter(system.get(), emptyWorkspace.get());
    CFrame fallbackRoot = templateRoot->getWorldCFrame();
    fallbackRoot.Position = Vector3(0.0f, 100.0f, 0.0f);
    expect(originUser->humanoid &&
               cframeNear(originUser->humanoid->getRootPart()->getWorldCFrame(),
                           fallbackRoot),
           "absence of enabled SpawnLocations uses the safe fallback Root position and authored rotation");

    std::error_code ec;
    const auto yamlPath = std::filesystem::temp_directory_path(ec) /
        "recubin_spawn_location_regression.yaml";
    if (!ec) {
        auto yamlSystem = std::make_shared<System>();
        auto yamlWorkspace = std::make_shared<Workspace>();
        yamlSystem->addChild(yamlWorkspace);
        auto yamlSpawn = std::make_shared<SpawnLocation>(Vector3(3, 4, 5));
        yamlSpawn->Enabled = false;
        yamlWorkspace->addChild(yamlSpawn);
        SceneLoader::saveScene(yamlSystem.get(), yamlPath.string());
        auto loaded = SceneLoader::loadScene(yamlPath.string());
        auto loadedSpawn = loaded
            ? dynamic_cast<SpawnLocation*>(loaded->getChildByPath(
                  "Workspace\\SpawnLocation"))
            : nullptr;
        expect(loadedSpawn && !loadedSpawn->Enabled &&
                   loadedSpawn->Size == Vector3(8, 1, 8),
               "SceneLoader shared factory round-trips SpawnLocation YAML and Enabled");
        std::filesystem::remove(yamlPath, ec);
    } else {
        expect(false, "temporary path is available for SpawnLocation YAML round-trip");
    }

    std::cout << "[SpawnLocation] failures=" << failures
              << " result=" << (failures == 0 ? "PASS" : "FAIL") << '\n';
    return failures == 0 ? 0 : 1;
}

int runInventoryToolSyncRegression() {
    auto user = std::make_shared<User>(std::make_unique<NullInputBackend>());
    user->initializeInventory();

    auto nonToolFolder = std::make_shared<Folder>();
    nonToolFolder->Name = "NonToolFolder";
    auto nonToolCube = std::make_shared<BaseCube>(Vector3{}, Vector3{});
    nonToolCube->Name = "NonToolCube";
    user->Inventory->addChild(nonToolFolder);
    user->Inventory->addChild(nonToolCube);

    std::vector<std::shared_ptr<Tool>> tools;
    for (int i = 0; i < 12; ++i) {
        auto tool = std::make_shared<Tool>("InventoryTool" + std::to_string(i));
        user->Inventory->addChild(tool);
        tools.push_back(tool);
    }

    user->syncToolsFromInventory();

    auto expect = [](bool condition, const char* name, int& failures) {
        std::cout << "[InventoryToolSyncRegression] " << (condition ? "PASS" : "FAIL")
                  << ": " << name << "\n";
        if (!condition) ++failures;
    };

    int failures = 0;
    std::unordered_set<Tool*> inventoryTools;
    for (const auto& tool : tools) inventoryTools.insert(tool.get());

    size_t slottedToolCount = 0;
    bool slotsContainOnlyInventoryTools = true;
    for (int i = 0; i < 10; ++i) {
        auto tool = user->getToolInSlot(i);
        if (tool) ++slottedToolCount;
        slotsContainOnlyInventoryTools = slotsContainOnlyInventoryTools &&
                                         tool && inventoryTools.contains(tool.get());
    }
    expect(slottedToolCount == 10 && slotsContainOnlyInventoryTools,
           "Inventory直下のToolだけが最大10個ホットバーへ登録される", failures);
    expect(user->getToolInSlot(10) == nullptr,
           "ホットバー範囲外のスロットは取得できない", failures);
    expect(user->Inventory->children.contains("NonToolFolder") &&
           user->Inventory->children.contains("NonToolCube"),
           "非ToolのInventory子は保持される", failures);
    expect(user->Inventory->children.size() == tools.size() + 2,
           "11個目以降のToolもInventoryに残る", failures);

    auto workspace = std::make_shared<Workspace>();
    workspace->addChild(tools.front());
    bool movedToolStillSlotted = false;
    for (int i = 0; i < 10; ++i) {
        if (user->getToolInSlot(i) == tools.front()) movedToolStillSlotted = true;
    }
    expect(!movedToolStillSlotted,
           "InventoryからWorkspaceへ移したToolのスロット参照を即座に破棄する", failures);

    auto previousInventory = user->Inventory;
    user->resetInventory();
    bool anySlotOccupied = false;
    for (int i = 0; i < 10; ++i) {
        if (user->getToolInSlot(i)) anySlotOccupied = true;
    }
    expect(user->Inventory != previousInventory &&
           user->Inventory->children.empty() &&
           !user->Inventory->Parent.lock() &&
           !anySlotOccupied,
           "リロード時にInventory本体と全スロット参照を持ち越さない", failures);

    // SceneLoaderでは、新しいInventoryがUser配下へ接続された後に
    // user->Inventoryメンバへ採用される。この順序でもToolの所有Userが同期され、
    // 後からWorkspaceへ移した際にスロット参照が消えることを確認する。
    auto loadedInventory = std::make_shared<Folder>();
    loadedInventory->Name = "Inventory";
    user->addChild(loadedInventory);
    auto loadedTool = std::make_shared<Tool>("LoadedTool");
    loadedInventory->addChild(loadedTool);
    user->Inventory = loadedInventory;
    user->syncToolsFromInventory();
    workspace->addChild(loadedTool);
    bool loadedToolStillSlotted = false;
    for (int i = 0; i < 10; ++i) {
        if (user->getToolInSlot(i) == loadedTool) loadedToolStillSlotted = true;
    }
    expect(!loadedToolStillSlotted,
           "SceneLoaderのInventory採用順序でも移動後のスロット参照を破棄する", failures);

    return failures == 0 ? 0 : 1;
}

int runHumanoidPartRefRegression() {
    auto expect = [](bool condition, const char* name, int& failures) {
        std::cout << "[HumanoidPartRefRegression] " << (condition ? "PASS" : "FAIL")
                  << ": " << name << "\n";
        if (!condition) ++failures;
    };

    int failures = 0;
    auto model = std::make_shared<Model>();
    auto humanoid = std::make_shared<Humanoid>();
    auto root = std::make_shared<BaseCube>(Vector3{}, Vector3{2.0f, 2.0f, 1.0f});
    auto torso = std::make_shared<BaseCube>(Vector3{}, Vector3{2.0f, 2.0f, 1.0f});
    auto head = std::make_shared<BaseCube>(Vector3{}, Vector3{2.0f, 1.0f, 1.0f});
    auto leftArm = std::make_shared<BaseCube>(Vector3{}, Vector3{1.0f, 2.0f, 1.0f});
    auto rightArm = std::make_shared<BaseCube>(Vector3{}, Vector3{1.0f, 2.0f, 1.0f});
    auto leftLeg = std::make_shared<BaseCube>(Vector3{}, Vector3{1.0f, 2.0f, 1.0f});
    auto rightLeg = std::make_shared<BaseCube>(Vector3{}, Vector3{1.0f, 2.0f, 1.0f});

    root->Name = "Root";
    torso->Name = "Torso";
    head->Name = "Head";
    leftArm->Name = "LeftArm";
    rightArm->Name = "RightArm";
    leftLeg->Name = "LeftLeg";
    rightLeg->Name = "RightLeg";

    model->addChild(root);
    model->addChild(torso);
    model->addChild(head);
    model->addChild(leftArm);
    model->addChild(rightArm);
    model->addChild(leftLeg);
    model->addChild(rightLeg);
    model->addChild(humanoid);
    humanoid->resolveParts(model.get());

    expect(humanoid->getRootPart() == root &&
           humanoid->getTorsoPart() == torso &&
           humanoid->getHeadPart() == head &&
           humanoid->getLeftArmPart() == leftArm &&
           humanoid->getRightArmPart() == rightArm &&
           humanoid->getLeftLegPart() == leftLeg &&
           humanoid->getRightLegPart() == rightLeg,
           "resolveParts()が全兄弟パーツを正しく解決する", failures);

    std::weak_ptr<BaseCube> weakRoot = root;
    std::weak_ptr<BaseCube> weakTorso = torso;
    std::weak_ptr<BaseCube> weakHead = head;
    std::weak_ptr<BaseCube> weakLeftArm = leftArm;
    std::weak_ptr<BaseCube> weakRightArm = rightArm;
    std::weak_ptr<BaseCube> weakLeftLeg = leftLeg;
    std::weak_ptr<BaseCube> weakRightLeg = rightLeg;

    root.reset();
    torso.reset();
    head.reset();
    leftArm.reset();
    rightArm.reset();
    leftLeg.reset();
    rightLeg.reset();
    model.reset();

    expect(weakRoot.expired() && weakTorso.expired() && weakHead.expired() &&
           weakLeftArm.expired() && weakRightArm.expired() &&
           weakLeftLeg.expired() && weakRightLeg.expired(),
           "Humanoidだけを保持しても兄弟パーツの寿命を延長しない", failures);
    expect(!humanoid->getRootPart() &&
           !humanoid->getTorsoPart() &&
           !humanoid->getHeadPart() &&
           !humanoid->getLeftArmPart() &&
           !humanoid->getRightArmPart() &&
           !humanoid->getLeftLegPart() &&
           !humanoid->getRightLegPart(),
           "親Model破棄後は全getterがnullptrを返す", failures);

    const Vector3 fallbackRoot = humanoid->getRootWorldPosition();
    const Vector3 fallbackHead = humanoid->getHeadWorldPosition();
    humanoid->applyBodyAnimation(false, false);
    humanoid->updateFirstPersonState(true);
    humanoid->updateFirstPersonState(false);
    expect(fallbackRoot.x == 0.0f && fallbackRoot.y == 0.0f && fallbackRoot.z == 0.0f &&
           fallbackHead.x == 0.0f && fallbackHead.y == 0.0f && fallbackHead.z == 0.0f,
           "期限切れ後の座標取得・身体配置・一人称更新が安全にフォールバックする", failures);

    auto injectedRoot = std::make_shared<BaseCube>(Vector3{}, Vector3{2.0f, 2.0f, 1.0f});
    std::weak_ptr<BaseCube> weakInjectedRoot = injectedRoot;
    humanoid->setRootPart(injectedRoot);
    expect(humanoid->getRootPart() == injectedRoot,
           "setRootPart()が予測用Rootを参照できるようにする", failures);
    injectedRoot.reset();
    expect(weakInjectedRoot.expired() && !humanoid->getRootPart(),
           "setRootPart()は予測用Rootを所有しない", failures);

    return failures == 0 ? 0 : 1;
}

struct HumanoidRigCollisionCase {
    const char* name;
    bool includeTorso;
    bool torsoAnchored;
    bool torsoCanCollide;
    bool includeHair;
    bool hairAnchored;
    bool hairCanCollide;
    bool weldHair;
};

struct HumanoidRigCollisionResult {
    PhysicsBackendType backend = PhysicsBackendType::PhysX;
    float finalY = 0.0f;
    float minimumY = std::numeric_limits<float>::infinity();
    Vector3 finalVelocity;
    bool available = false;
    bool finite = true;
    int sameCharacterContacts = 0;
    int floorContacts = 0;
};

HumanoidRigCollisionResult simulateHumanoidRigCollision(
    const HumanoidRigCollisionCase& testCase) {
    constexpr float expectedRootY = 2.0f;
    constexpr float initialRootY = 16.25f;
    auto workspace = std::make_shared<Workspace>();
    workspace->Name = std::string("HumanoidRigCollision_") + testCase.name;
    workspace->initPhysics();
    Physics* physics = workspace->getPhysicsEngine();
    HumanoidRigCollisionResult result;
    result.backend = physics->getBackendType();
    result.available = physics->isAvailable();

    // 上面 Y=0 の床。巨大床や薄い床に依存しない寸法にして、リグ内部の
    // collider/kinematic drive だけを比較する。
    auto floor = std::make_shared<BaseCube>(Vector3(0, -1, 0), Vector3(32, 2, 32));
    floor->Name = "Floor";
    floor->Anchored = true;
    workspace->addChild(floor);

    auto character = std::make_shared<Model>();
    character->Name = "PlayerCharacter";
    workspace->addChild(character);
    std::unordered_set<BaseCube*> characterParts;

    auto humanoid = std::make_shared<Humanoid>();
    humanoid->Name = "Humanoid";
    auto root = std::make_shared<BaseCube>(
        Vector3(0, initialRootY, 0), Vector3(2, 4, 1));
    root->Name = "Root";
    root->Anchored = false;
    root->CanCollide = true;
    root->LockFlags = PhysicsLockFlags::AngularX | PhysicsLockFlags::AngularZ;
    characterParts.insert(root.get());

    // 標準部品は存在させるが、疑わしい部品以外はゲーム中の通常リグと同様に
    // anchored/non-colliding とし、診断対象へ余計な接触を加えない。
    auto makeBodyPart = [&](const char* name, const Vector3& position,
                            const Vector3& size) {
        auto part = std::make_shared<BaseCube>(position, size);
        part->Name = name;
        part->Anchored = true;
        part->CanCollide = false;
        character->addChild(part);
        characterParts.insert(part.get());
        return part;
    };

    character->addChild(root);
    auto head = makeBodyPart("Head", {0, initialRootY + 2.25f, 0},
                             {1.25f, 1.25f, 1.25f});
    makeBodyPart("LeftArm", {-1.5f, initialRootY + 0.75f, 0}, {1, 2, 1});
    makeBodyPart("RightArm", {1.5f, initialRootY + 0.75f, 0}, {1, 2, 1});
    makeBodyPart("LeftLeg", {-0.5f, initialRootY - 1.25f, 0}, {1, 2, 1});
    makeBodyPart("RightLeg", {0.5f, initialRootY - 1.25f, 0}, {1, 2, 1});

    if (testCase.includeTorso) {
        auto torso = std::make_shared<BaseCube>(Vector3(0, initialRootY + 0.75f, 0),
                                                Vector3(2, 2, 2));
        torso->Name = "Torso";
        torso->Anchored = testCase.torsoAnchored;
        torso->CanCollide = testCase.torsoCanCollide;
        character->addChild(torso);
        characterParts.insert(torso.get());
    }

    if (testCase.includeHair) {
        // chilly.yaml の Head 相対位置と Size を使い、Hair collider が
        // Root 上部と重なる実リグの配置を Cube proxy で再現する。
        auto hair = std::make_shared<BaseCube>(
            Vector3(0.035648704f, -0.35836554f, 0.08281714f),
                                               Vector3(2.5f, 2.5f, 2.5f));
        hair->Name = "Hair";
        hair->Anchored = testCase.hairAnchored;
        hair->CanCollide = testCase.hairCanCollide;
        head->addChild(hair);
        characterParts.insert(hair.get());
        if (testCase.weldHair) {
            auto weld = std::make_shared<Weld>(head, hair);
            weld->Name = "HairWeld";
            head->addChild(weld);
        }
    }

    character->addChild(humanoid);
    humanoid->resolveParts(character.get());

    const auto previousContactCallback = Physics::s_contactCallback;
    Physics::s_contactCallback = [&](BaseCube* first, BaseCube* second) {
        if (!first || !second) return;
        if (characterParts.contains(first) && characterParts.contains(second))
            ++result.sameCharacterContacts;
        if ((first == floor.get() && characterParts.contains(second)) ||
            (second == floor.get() && characterParts.contains(first)))
            ++result.floorContacts;
    };

    result.minimumY = root->getWorldPosition().y;
    for (int frame = 0; frame < 480; ++frame) {
        physics->update(*workspace, 1.0f / 60.0f);
        humanoid->applyBodyAnimation(false, false);

        const Vector3 position = root->getWorldPosition();
        const Vector3 velocity = physics->getLinearVelocity(*root);
        result.minimumY = std::min(result.minimumY, position.y);
        result.finite = result.finite && finiteVector(position) &&
                        finiteVector(velocity) && finiteCFrame(root->getWorldCFrame());
    }
    result.finalY = root->getWorldPosition().y;
    result.finalVelocity = physics->getLinearVelocity(*root);
    Physics::s_contactCallback = previousContactCallback;
    return result;
}

struct CharacterCollisionFilterProbeResult {
    bool available = false;
    int initialSelfContacts = 0;
    int selfContactsAfterReparentOut = 0;
    int selfContactsAfterReparentBack = 0;
    int selfContactsAfterHumanoidRemove = 0;
    int selfContactsAfterHumanoidRestore = 0;
    int initialToolContacts = 0;
    int toolContactsAfterReparentOut = 0;
    int toolContactsAfterReparentBack = 0;
    int remoteNpcContacts = 0;
    int floorContacts = 0;
    int cloneContacts = 0;
    int nestedCharacterContacts = 0;
    int ragdollSelfContacts = 0;
    int ragdollCrossContacts = 0;
    int ragdollContactsAfterReparentOut = 0;
    bool raycastDetectedSelfPart = false;
    bool overlapDetectedSelfBlock = false;
};

CharacterCollisionFilterProbeResult runCharacterCollisionFilterProbe() {
    CharacterCollisionFilterProbeResult result;
    auto workspace = std::make_shared<Workspace>();
    workspace->Name = "CharacterCollisionFilterProbe";
    workspace->initPhysics();
    Physics* physics = workspace->getPhysicsEngine();
    result.available = physics->isAvailable();
    physics->setGravity({0, 0, 0});

    struct CharacterParts {
        std::shared_ptr<Model> model;
        std::shared_ptr<Humanoid> humanoid;
        std::shared_ptr<BaseCube> root;
    };
    auto makeCharacter = [&](const char* name, float x, bool anchored) {
        CharacterParts parts;
        parts.model = std::make_shared<Model>();
        parts.model->Name = name;
        parts.root = std::make_shared<Cube>(
            Vector3(x, 2, 0), Vector3(2, 2, 2));
        parts.root->Name = "Root";
        parts.root->Anchored = anchored;
        parts.humanoid = std::make_shared<Humanoid>();
        parts.humanoid->Name = "Humanoid";
        parts.model->addChild(parts.root);
        parts.model->addChild(parts.humanoid);
        workspace->addChild(parts.model);
        return parts;
    };

    CharacterParts selfCharacter = makeCharacter("SelfCharacter", -18.0f, false);
    auto selfBlock = std::make_shared<BaseCube>(
        Vector3(-18, 2, 0), Vector3(2, 2, 2));
    selfBlock->Name = "SelfBlock";
    selfBlock->Anchored = true;
    selfCharacter.model->addChild(selfBlock);

    CharacterParts toolCharacter = makeCharacter("ToolCharacter", -12.0f, false);
    auto tool = std::make_shared<Tool>("EquippedTool");
    auto handle = std::make_shared<BaseCube>(
        Vector3(-12, 2, 0), Vector3(2, 2, 2));
    handle->Name = "Handle";
    handle->Anchored = true;
    tool->addChild(handle);
    toolCharacter.model->addChild(tool);

    CharacterParts remoteCharacter = makeCharacter("RemoteCharacter", -6.0f, false);
    CharacterParts npcCharacter = makeCharacter("NPCCharacter", -6.0f, true);

    CharacterParts floorCharacter = makeCharacter("FloorCharacter", 0.0f, false);
    auto floor = std::make_shared<BaseCube>(Vector3(0, 2, 0), Vector3(2, 2, 2));
    floor->Name = "FloorProbe";
    floor->Anchored = true;
    workspace->addChild(floor);

    CharacterParts cloneSource = makeCharacter("CloneSource", 6.0f, false);
    auto clone = std::dynamic_pointer_cast<Model>(cloneSource.model->cloneTree());
    clone->Name = "CloneCharacter";
    auto cloneRoot = std::static_pointer_cast<BaseCube>(clone->children.at("Root"));
    cloneRoot->Anchored = true;
    workspace->addChild(clone);

    CharacterParts outerCharacter = makeCharacter("OuterCharacter", 12.0f, false);
    auto nestedCharacter = std::make_shared<Model>();
    nestedCharacter->Name = "NestedCharacter";
    auto nestedRoot = std::make_shared<BaseCube>(
        Vector3(12, 2, 0), Vector3(2, 2, 2));
    nestedRoot->Name = "Root";
    nestedRoot->Anchored = true;
    auto nestedHumanoid = std::make_shared<Humanoid>();
    nestedHumanoid->Name = "Humanoid";
    nestedCharacter->addChild(nestedRoot);
    nestedCharacter->addChild(nestedHumanoid);
    outerCharacter.model->addChild(nestedCharacter);

    CharacterParts ragdollCharacter = makeCharacter("RagdollCharacter", 18.0f, false);
    auto ragdollTorso = std::make_shared<BaseCube>(
        Vector3(18, 2, 0), Vector3(2, 2, 2));
    ragdollTorso->Name = "Torso";
    ragdollTorso->Anchored = false;
    ragdollTorso->CanCollide = true;
    auto ragdollHead = std::make_shared<BaseCube>(
        Vector3(18, 2, 0), Vector3(2, 2, 2));
    ragdollHead->Name = "Head";
    ragdollHead->Anchored = false;
    ragdollHead->CanCollide = true;
    auto ragdollOther = std::make_shared<BaseCube>(
        Vector3(18, 2, 0), Vector3(2, 2, 2));
    ragdollOther->Name = "OtherBody";
    ragdollOther->Anchored = false;
    ragdollOther->CanCollide = true;
    ragdollCharacter.model->addChild(ragdollTorso);
    ragdollCharacter.model->addChild(ragdollHead);
    ragdollCharacter.model->addChild(ragdollOther);
    auto ragdollBallSocket = std::make_shared<BallSocket>(
        ragdollTorso, ragdollHead);
    ragdollBallSocket->Name = "RagdollCollisionBallSocket";
    ragdollCharacter.model->addChild(ragdollBallSocket);
    auto ragdollOtherBallSocket = std::make_shared<BallSocket>(
        ragdollCharacter.root, ragdollOther);
    ragdollOtherBallSocket->Name = "RagdollOtherCollisionBallSocket";
    ragdollCharacter.model->addChild(ragdollOtherBallSocket);
    ragdollCharacter.humanoid->resolveParts(ragdollCharacter.model.get());

    auto isPair = [](BaseCube* first, BaseCube* second,
                     BaseCube* expectedFirst, BaseCube* expectedSecond) {
        return (first == expectedFirst && second == expectedSecond) ||
               (first == expectedSecond && second == expectedFirst);
    };
    int selfContacts = 0;
    int toolContacts = 0;
    int ragdollContacts = 0;
    int ragdollCrossContacts = 0;
    const auto previousContactCallback = Physics::s_contactCallback;
    Physics::s_contactCallback = [&](BaseCube* first, BaseCube* second) {
        if (isPair(first, second, selfCharacter.root.get(), selfBlock.get()))
            ++selfContacts;
        if (isPair(first, second, toolCharacter.root.get(), handle.get()))
            ++toolContacts;
        if (isPair(first, second, remoteCharacter.root.get(), npcCharacter.root.get()))
            ++result.remoteNpcContacts;
        if (isPair(first, second, floorCharacter.root.get(), floor.get()))
            ++result.floorContacts;
        if (isPair(first, second, cloneSource.root.get(), cloneRoot.get()))
            ++result.cloneContacts;
        if (isPair(first, second, outerCharacter.root.get(), nestedRoot.get()))
            ++result.nestedCharacterContacts;
        if (isPair(first, second, ragdollTorso.get(), ragdollHead.get()))
            ++ragdollContacts;
        if (isPair(first, second, ragdollTorso.get(), ragdollOther.get()))
            ++ragdollCrossContacts;
    };

    auto step = [&] {
        for (int frame = 0; frame < 8; ++frame)
            physics->update(*workspace, 1.0f / 60.0f);
    };
    auto resetPair = [&](BaseCube& dynamicCube, BaseCube& anchoredCube,
                         const Vector3& position) {
        // teleportToはローカル座標を取る。Model原点は重心へ追従して動くので、ワールド位置で指定する。
        auto teleportWorld = [](BaseCube& cube, const Vector3& world) {
            cube.teleportTo(cube.getPosition() + (world - cube.getWorldPosition()));
        };
        teleportWorld(dynamicCube, position);
        teleportWorld(anchoredCube, position);
        physics->setLinearVelocity(dynamicCube, {});
        physics->setAngularVelocity(dynamicCube, {});
        if (!anchoredCube.Anchored) {
            physics->setLinearVelocity(anchoredCube, {});
            physics->setAngularVelocity(anchoredCube, {});
        }
    };

    step();
    result.initialSelfContacts = selfContacts;
    result.initialToolContacts = toolContacts;
    RaycastHit selfPartHit;
    result.raycastDetectedSelfPart = physics->raycast(
        Vector3(-18, 10, 0), Vector3(0, -1, 0), 16.0f, selfPartHit) &&
        (selfPartHit.instance == selfCharacter.root.get() ||
         selfPartHit.instance == selfBlock.get());
    result.overlapDetectedSelfBlock =
        physics->findOverlapping(*selfCharacter.root, "BaseCube") ==
        selfBlock.get();

    ragdollCharacter.humanoid->enterRagdoll(physics);
    resetPair(*ragdollTorso, *ragdollHead, {18, 2, 0});
    step();
    result.ragdollSelfContacts = ragdollContacts;
    result.ragdollCrossContacts = ragdollCrossContacts;

    ragdollHead->setParent(workspace);
    resetPair(*ragdollTorso, *ragdollHead, {18, 2, 0});
    step();
    result.ragdollContactsAfterReparentOut = ragdollContacts;

    selfBlock->setParent(workspace);
    resetPair(*selfCharacter.root, *selfBlock, {-18, 2, 0});
    step();
    result.selfContactsAfterReparentOut = selfContacts;

    selfCharacter.model->addChild(selfBlock);
    resetPair(*selfCharacter.root, *selfBlock, {-18, 2, 0});
    step();
    result.selfContactsAfterReparentBack = selfContacts;

    selfCharacter.model->removeChild(selfCharacter.humanoid->Name);
    resetPair(*selfCharacter.root, *selfBlock, {-18, 2, 0});
    step();
    result.selfContactsAfterHumanoidRemove = selfContacts;

    selfCharacter.model->addChild(selfCharacter.humanoid);
    resetPair(*selfCharacter.root, *selfBlock, {-18, 2, 0});
    step();
    result.selfContactsAfterHumanoidRestore = selfContacts;

    tool->setParent(workspace);
    resetPair(*toolCharacter.root, *handle, {-12, 2, 0});
    step();
    result.toolContactsAfterReparentOut = toolContacts;

    toolCharacter.model->addChild(tool);
    resetPair(*toolCharacter.root, *handle, {-12, 2, 0});
    step();
    result.toolContactsAfterReparentBack = toolContacts;

    Physics::s_contactCallback = previousContactCallback;
    return result;
}

int runSeatDestroyRegression() {
    int failures = 0;
    auto expect = [&](bool condition, const char* message) {
        std::cout << "[SeatDestroy] " << (condition ? "PASS: " : "FAIL: ") << message << '\n';
        if (!condition) ++failures;
    };

    enum class Case {
        DestroyHumanoid,
        DestroySeat,
        UnparentCharacter,
        UnparentSeat,
        ReparentWithinWorkspace
    };
    auto runCase = [&](Case testCase) {
        auto workspace = std::make_shared<Workspace>();
        workspace->Gravity = {};
        workspace->initPhysics();
        auto character = std::make_shared<Model>();
        character->Name = "DestroyCharacter";
        auto root = std::make_shared<Cube>(Vector3(0, 1, 0), Vector3(2, 2, 2));
        root->Name = "Root";
        character->addChild(root);
        auto humanoid = std::make_shared<Humanoid>();
        humanoid->Name = "Humanoid";
        character->addChild(humanoid);
        humanoid->resolveParts(character.get());
        workspace->addChild(character);
        auto seat = std::make_shared<Seat>(Vector3(0, 0, 0), Vector3(2, 1, 2));
        seat->Name = "DestroySeat";
        workspace->addChild(seat);
        auto* physics = workspace->getPhysicsEngine();
        physics->update(*workspace, 1.0f / 60.0f);
        seat->sit(humanoid);
        const auto hasSeatWeld = [&]() {
            return std::any_of(workspace->getChildren().begin(), workspace->getChildren().end(),
                [](const auto& entry) { return entry.second && entry.second->Name == "SeatWeld"; });
        };
        expect(humanoid->isSeated() && seat->isOccupied() && hasSeatWeld(),
               "setup creates a seated Humanoid and SeatWeld");
        if (!humanoid->isSeated() || !seat->isOccupied() || !hasSeatWeld()) return;

        auto script = std::make_shared<Script>();
        script->Name = "SeatDestroyProbe";
        switch (testCase) {
        case Case::DestroyHumanoid:
            script->Source = "workspace.DestroyCharacter.Humanoid:Destroy()";
            break;
        case Case::DestroySeat:
            script->Source = "workspace.DestroySeat:Destroy()";
            break;
        case Case::UnparentCharacter:
            script->Source = "workspace.DestroyCharacter.Parent = nil";
            break;
        case Case::UnparentSeat:
            script->Source = "workspace.DestroySeat.Parent = nil";
            break;
        case Case::ReparentWithinWorkspace: {
            auto container = std::make_shared<Model>();
            container->Name = "SeatContainer";
            workspace->addChild(container);
            script->Source = "workspace.DestroySeat.Parent = workspace.SeatContainer";
            break;
        }
        }
        workspace->addChild(script);
        LuauEngine engine;
        engine.setWorkspace(workspace);
        std::cout << "[SeatDestroy] " << script->Source << '\n';
        expect(engine.execute(*script), "Luau hierarchy change executes");
        if (testCase == Case::ReparentWithinWorkspace) {
            expect(humanoid->isSeated() && seat->isOccupied() && hasSeatWeld(),
                   "Seat reparented within Workspace remains seated");
            return;
        }
        if (testCase == Case::DestroyHumanoid) {
            expect(humanoid->Parent.expired(), "Destroyed Humanoid is unparented");
        } else if (testCase == Case::UnparentCharacter) {
            expect(character->Parent.expired(), "Character is unparented");
        } else {
            expect(seat->Parent.expired(), "Seat is unparented");
        }
        expect(!hasSeatWeld(), "SeatWeld is removed");
        expect(!seat->isOccupied(), "Seat is unoccupied");
        expect(!humanoid->isSeated(), "Humanoid is no longer seated");
        physics->update(*workspace, 1.0f / 60.0f);
        expect(!hasSeatWeld(), "SeatWeld remains removed after physics update");
        expect(!seat->isOccupied(), "Seat remains unoccupied after physics update");
        expect(!humanoid->isSeated(), "Humanoid remains unseated after physics update");
    };

    runCase(Case::DestroyHumanoid);
    runCase(Case::DestroySeat);
    runCase(Case::UnparentCharacter);
    runCase(Case::UnparentSeat);
    runCase(Case::ReparentWithinWorkspace);
    return failures == 0 ? 0 : 1;
}

int runCharacterTickControlRegression() {
    int failures = 0;
    auto expect = [&](bool ok, const char* msg) {
        std::cout << "[CharacterTickControl] " << (ok ? "PASS: " : "FAIL: ") << msg << '\n';
        if (!ok) ++failures;
    };

    struct RunResult {
        Vector3 rootPosition;
        float rootYaw = 0.0f;
        float peakY = 0.0f;
        bool available = false;
    };
    // frameDtで描画フレームを刻み、固定stepごとのHumanoid制御を進める
    auto simulate = [](float frameDt, int frames, bool jumpTwice) {
        RunResult result;
        auto workspace = std::make_shared<Workspace>();
        workspace->Name = "TickControlWorkspace";
        auto floor = std::make_shared<Cube>(
            Vector3(0.0f, -0.5f, 0.0f), Vector3(200.0f, 1.0f, 200.0f));
        floor->Anchored = true;
        workspace->addChild(floor);
        auto character = std::make_shared<Model>();
        character->Name = "TickCharacter";
        CharacterRig::buildDefaultRigParts(character, Vector3(0.0f, 3.0f, 0.0f));
        workspace->addChild(character);
        workspace->initPhysics();
        Physics* physics = workspace->getPhysicsEngine();
        if (!physics) return result;
        physics->update(*workspace, 0.0f);
        auto humanoid = std::dynamic_pointer_cast<Humanoid>(character->getChildren().at("Humanoid"));
        auto root = humanoid->getRootPart();
        humanoid->setTickControlled(true);

        HumanoidControlInput input;
        input.flatForward = Vector3(0.0f, 0.0f, -1.0f);
        input.flatRight = Vector3(1.0f, 0.0f, 0.0f);
        input.smoothing = 0.15f;
        // 切り替えは経過tick数で判定する(floatの経過時間の積算誤差で境界がずれないように)
        const int stepsPerFrame = static_cast<int>(std::lround(frameDt * 60.0f));
        const int totalSteps = stepsPerFrame * frames;
        bool jumped = false;
        bool jumpedAgain = false;
        result.peakY = root->getWorldPosition().y;
        for (int frame = 0; frame < frames; ++frame) {
            const int step = frame * stepsPerFrame;
            // 前半は斜め前へ歩き、後半は右へ向きを変える(向き制御も比較する)
            const bool secondHalf = step >= totalSteps / 2;
            input.isPressingMove = true;
            input.targetMoveDir = secondHalf
                ? Vector3(1.0f, 0.0f, 0.0f)
                : Vector3(0.6f, 0.0f, -0.8f);
            humanoid->setControlInput(input);
            if (!jumped && step >= totalSteps / 4) {
                humanoid->requestJump();
                jumped = true;
            }
            if (jumpTwice && !jumpedAgain && step >= totalSteps / 4 + stepsPerFrame) {
                humanoid->requestJump();
                jumpedAgain = true;
            }
            physics->update(*workspace, frameDt);
            result.peakY = std::max(result.peakY, root->getWorldPosition().y);
        }
        result.rootPosition = root->getWorldPosition();
        result.rootYaw = Gyro::angleFromRotation(GyroAxis::Y, root->getWorldCFrame().Rotation);
        result.available = true;
        return result;
    };

    // 同じ2秒を、60fps(1frame=1step)と30fps(1frame=2step)で進める
    const RunResult at60 = simulate(1.0f / 60.0f, 120, false);
    const RunResult at30 = simulate(1.0f / 30.0f, 60, false);
    expect(at60.available && at30.available, "tick control scenes are available");
    if (!at60.available || !at30.available) return failures;
    const float positionError = positionDistance(at60.rootPosition, at30.rootPosition);
    const float yawError = std::abs(at60.rootYaw - at30.rootYaw);
    std::cout << "[CharacterTickControl] at60=(" << at60.rootPosition.x << "," << at60.rootPosition.y
              << "," << at60.rootPosition.z << ") at30=(" << at30.rootPosition.x << ","
              << at30.rootPosition.y << "," << at30.rootPosition.z << ") positionError="
              << positionError << " yawError=" << yawError << '\n';
    expect(positionDistance(at60.rootPosition, Vector3(0.0f, 3.0f, 0.0f)) > 5.0f,
           "tick-controlled character walks from its control input");
    expect(positionError < 0.01f, "the same input reaches the same position at 60fps and 30fps");
    expect(yawError < 0.5f, "the same input reaches the same heading at 60fps and 30fps");
    expect(at60.peakY > 3.0f + 1.5f, "a requested jump is executed on the next fixed step");

    // 着地前に2回要求しても、2回目は空中なので実行されない(要求は1回ずつ消費される)
    const RunResult doubleJump = simulate(1.0f / 60.0f, 120, true);
    std::cout << "[CharacterTickControl] singlePeak=" << at60.peakY
              << " doubleRequestPeak=" << doubleJump.peakY << '\n';
    expect(std::abs(doubleJump.peakY - at60.peakY) < 0.05f,
           "a jump request made while airborne does not add a second jump");
    return failures;
}

int runHumanoidRigCollisionRegression() {
    constexpr float expectedRootY = 2.0f;
    const std::array<HumanoidRigCollisionCase, 7> cases{{
        {"baseline_root_only", false, false, false, false, false, false, false},
        {"torso_original", true, false, true, false, false, false, false},
        {"hair_weld_original", false, false, false, true, false, true, true},
        {"torso_and_hair_original", true, false, true, true, false, true, true},
        {"torso_and_hair_no_weld", true, false, true, true, false, true, false},
        {"torso_and_hair_noncollide", true, false, false, true, false, false, true},
        {"torso_and_hair_anchored", true, true, true, true, true, true, true},
    }};

    int failures = 0;
    bool allCasesHealthy = true;
    for (size_t index = 0; index < cases.size(); ++index) {
        const auto& testCase = cases[index];
        const HumanoidRigCollisionResult result =
            simulateHumanoidRigCollision(testCase);
        const float penetration = std::max(0.0f, expectedRootY - result.minimumY);
        const float speed = vectorLength(result.finalVelocity);
        const bool healthy = result.available && result.finite &&
            std::abs(result.finalY - expectedRootY) <= 0.15f &&
            speed <= 0.5f && result.sameCharacterContacts == 0 &&
            result.floorContacts > 0;
        if (!healthy) {
            ++failures;
            allCasesHealthy = false;
        }

        std::cout << "[HumanoidRigCollisionRegression]"
                  << " backend=" << physicsBackendName(result.backend)
                  << " case=" << testCase.name
                  << " expected_y=" << expectedRootY
                  << " final_y=" << result.finalY
                  << " min_y=" << result.minimumY
                  << " penetration=" << penetration
                  << " velocity=[" << result.finalVelocity.x << ','
                  << result.finalVelocity.y << ',' << result.finalVelocity.z << ']'
                  << " speed=" << speed
                  << " same_character_contacts=" << result.sameCharacterContacts
                  << " floor_contacts=" << result.floorContacts
                  << " available=" << (result.available ? "true" : "false")
                  << " finite=" << (result.finite ? "true" : "false")
                  << " result=" << (healthy ? "PASS" : "FAIL")
                  << '\n';
    }

    const CharacterCollisionFilterProbeResult probe =
        runCharacterCollisionFilterProbe();
    const bool probeHealthy = probe.available &&
        probe.initialSelfContacts == 0 &&
        probe.selfContactsAfterReparentOut > probe.initialSelfContacts &&
        probe.selfContactsAfterReparentBack == probe.selfContactsAfterReparentOut &&
        probe.selfContactsAfterHumanoidRemove > probe.selfContactsAfterReparentBack &&
        probe.selfContactsAfterHumanoidRestore == probe.selfContactsAfterHumanoidRemove &&
        probe.initialToolContacts == 0 &&
        probe.toolContactsAfterReparentOut > probe.initialToolContacts &&
        probe.toolContactsAfterReparentBack == probe.toolContactsAfterReparentOut &&
        probe.remoteNpcContacts > 0 && probe.floorContacts > 0 &&
        probe.cloneContacts > 0 && probe.nestedCharacterContacts > 0 &&
        probe.ragdollSelfContacts > 0 &&
        probe.ragdollCrossContacts > 0 &&
        probe.ragdollContactsAfterReparentOut > probe.ragdollSelfContacts &&
        probe.raycastDetectedSelfPart && probe.overlapDetectedSelfBlock;
    if (!probeHealthy) ++failures;
    std::cout << "[HumanoidRigCollisionRegression] filter_probe"
              << " initial_self=" << probe.initialSelfContacts
              << " self_out=" << probe.selfContactsAfterReparentOut
              << " self_back=" << probe.selfContactsAfterReparentBack
              << " humanoid_removed=" << probe.selfContactsAfterHumanoidRemove
              << " humanoid_restored=" << probe.selfContactsAfterHumanoidRestore
              << " initial_tool=" << probe.initialToolContacts
              << " tool_out=" << probe.toolContactsAfterReparentOut
              << " tool_back=" << probe.toolContactsAfterReparentBack
              << " remote_npc=" << probe.remoteNpcContacts
              << " floor=" << probe.floorContacts
              << " clone=" << probe.cloneContacts
              << " nested=" << probe.nestedCharacterContacts
              << " ragdoll_self=" << probe.ragdollSelfContacts
              << " ragdoll_cross=" << probe.ragdollCrossContacts
              << " ragdoll_out=" << probe.ragdollContactsAfterReparentOut
              << " raycast_self="
              << (probe.raycastDetectedSelfPart ? "true" : "false")
              << " overlap_self="
              << (probe.overlapDetectedSelfBlock ? "true" : "false")
              << " result=" << (probeHealthy ? "PASS" : "FAIL") << '\n';

    std::cout << "[HumanoidRigCollisionRegression] rig_cases="
              << (allCasesHealthy ? "PASS" : "FAIL")
              << " failures=" << failures
              << " result=" << (failures == 0 ? "PASS" : "FAIL") << '\n';
    return failures == 0 ? 0 : 1;
}

struct HumanoidFrameRateSample {
    float walkCycle = 0.0f;
    Vector3 currentMoveDir;
    Vector3 smoothedHeadingDirection;
    Quaternion rootRotation;
    bool valid = false;
};

HumanoidFrameRateSample sampleHumanoidSmoothing(float smoothing) {
    auto workspace = std::make_shared<Workspace>();
    auto root = std::make_shared<BaseCube>(Vector3(0, 100, 0), Vector3(2, 2, 2));
    root->Name = "CharacterSmoothingRoot";
    auto humanoid = std::make_shared<Humanoid>();
    humanoid->Name = "CharacterSmoothingHumanoid";
    humanoid->setRootPart(root);
    workspace->addChild(root);
    workspace->addChild(humanoid);
    workspace->initPhysics();

    Physics* physics = workspace->getPhysicsEngine();
    if (!physics) return {};
    physics->update(*workspace, 0.0f);
    if (!physics->hasBody(*root)) return {};

    humanoid->move(Vector3(0, 0, -1), Vector3(1, 0, 0), true, Vector3(1, 0, 0), false,
                   physics, false, false, 1.0f, 0.0f, smoothing, 1.0f / 60.0f);
    return { humanoid->getWalkCycle(), humanoid->getCurrentMoveDir(),
             humanoid->getSmoothedHeadingDirection(), root->getCFrame().Rotation, true };
}

Vector3 sampleHumanoidCtrlLockHeading(float smoothing) {
    auto workspace = std::make_shared<Workspace>();
    auto root = std::make_shared<BaseCube>(Vector3(0, 100, 0), Vector3(2, 2, 2));
    root->Name = "CtrlLockSmoothingRoot";
    auto humanoid = std::make_shared<Humanoid>();
    humanoid->Name = "CtrlLockSmoothingHumanoid";
    humanoid->setRootPart(root);
    workspace->addChild(root);
    workspace->addChild(humanoid);
    workspace->initPhysics();

    Physics* physics = workspace->getPhysicsEngine();
    if (!physics) return {};
    physics->update(*workspace, 0.0f);
    if (!physics->hasBody(*root)) return {};

    humanoid->move(Vector3(0, 0, -1), Vector3(1, 0, 0), false,
                   Vector3(0, 0, -1), true, physics, false, false,
                   0.0f, 0.0f, smoothing, 1.0f / 60.0f);
    humanoid->move(Vector3(1, 0, 0), Vector3(0, 0, -1), false,
                   Vector3(1, 0, 0), true, physics, false, false,
                   0.0f, 0.0f, smoothing, 1.0f / 60.0f);
    return humanoid->getSmoothedHeadingDirection();
}

int runUserCharacterSmoothingRegression() {
    int failures = 0;
    auto expect = [&](bool condition, const char* message) {
        std::cout << "[UserCharacterSmoothing] " << (condition ? "PASS: " : "FAIL: ")
                  << message << '\n';
        if (!condition) ++failures;
    };

    auto user = std::make_shared<User>(std::make_unique<NullInputBackend>());
    expect(std::abs(user->characterSmoothing - 0.15f) < 0.0001f,
           "default is the previous 0.15 smoothing rate");

    YAML::Node smoothing;
    smoothing = 2.0f;
    user->setProperty("CharacterSmoothing", smoothing);
    expect(user->characterSmoothing == 1.0f, "YAML setter clamps values above one");
    smoothing = -1.0f;
    user->setProperty("CharacterSmoothing", smoothing);
    expect(user->characterSmoothing == 0.0f, "YAML setter clamps values below zero");
    smoothing = std::numeric_limits<float>::quiet_NaN();
    user->setProperty("CharacterSmoothing", smoothing);
    expect(std::abs(user->characterSmoothing - 0.15f) < 0.0001f,
           "YAML NaN resets to the safe default");

    auto system = std::make_shared<System>();
    auto users = std::make_shared<Users>();
    system->addChild(users);
    user->initializeInventory();
    users->addChild(user);
    user->characterSmoothing = 0.75f;
    const auto yamlPath = std::filesystem::temp_directory_path() /
        ("recubin_user_character_smoothing_" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()) + ".yaml");
    SceneLoader::saveScene(system.get(), yamlPath.string());
    const std::string saved = FileLoader::readText(yamlPath.string());
    expect(saved.find("CharacterSmoothing: 0.75") != std::string::npos,
           "scene save persists CharacterSmoothing");
    std::error_code removeError;
    std::filesystem::remove(yamlPath, removeError);
    expect(!removeError, "temporary save fixture is removed");

    LuauEngine engine;
    engine.setGlobalInstance("User", user);
    auto script = std::make_shared<Script>();
    script->Source =
        "User.CharacterSmoothing = 2 assert(User.CharacterSmoothing == 1) "
        "User.CharacterSmoothing = -3 assert(User.CharacterSmoothing == 0) "
        "User.CharacterSmoothing = 0/0 assert(math.abs(User.CharacterSmoothing - 0.15) < 0.001)";
    expect(engine.execute(*script), "Luau getter/setter clamps and handles NaN");

    const auto normal = sampleHumanoidSmoothing(0.15f);
    const auto immediate = sampleHumanoidSmoothing(1.0f);
    const auto frozen = sampleHumanoidSmoothing(0.0f);
    expect(normal.valid && immediate.valid && frozen.valid,
           "Humanoid smoothing samples initialize physics bodies");
    expect(std::abs(normal.currentMoveDir.x - 0.15f) < 0.001f,
           "0.15 retains the former one-frame interpolation rate");
    expect(immediate.currentMoveDir.x > 0.999f,
           "one applies movement direction without interpolation");
    expect(frozen.currentMoveDir.length() < 0.001f,
           "zero does not follow the movement target");

    const Vector3 ctrlSmooth = sampleHumanoidCtrlLockHeading(0.15f);
    const Vector3 ctrlImmediate = sampleHumanoidCtrlLockHeading(1.0f);
    const Vector3 ctrlFrozen = sampleHumanoidCtrlLockHeading(0.0f);
    expect(ctrlImmediate.x > 0.999f && std::abs(ctrlImmediate.z) < 0.001f,
           "CtrlLock smoothing one follows the camera heading immediately");
    expect(ctrlSmooth.x > 0.0f && ctrlSmooth.x < ctrlImmediate.x && ctrlSmooth.z < 0.0f,
           "CtrlLock CharacterSmoothing delays camera-heading changes");
    expect(ctrlFrozen.x < 0.001f && ctrlFrozen.z < -0.999f,
           "CtrlLock smoothing zero keeps the previous camera heading");

    std::cout << "[UserCharacterSmoothing] failures=" << failures
              << " result=" << (failures == 0 ? "PASS" : "FAIL") << '\n';
    return failures == 0 ? 0 : 1;
}

int runUserInputControlsRegression() {
    int failures = 0;
    auto expect = [&](bool ok, const char* message) {
        std::cout << "[UserInputControls] " << (ok ? "PASS: " : "FAIL: ") << message << '\n';
        if (!ok) ++failures;
    };

    auto backend = std::make_unique<FrameRateTestInputBackend>();
    auto* input = backend.get();
    auto user = std::make_shared<User>(std::move(backend));
    const auto cursorTestRoot = std::filesystem::temp_directory_path() /
        ("recubin_cursor_processing_" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()));
    const auto wideCursorPath = cursorTestRoot / "wide.png";
    const auto tallCursorPath = cursorTestRoot / "tall.png";
    const auto missingCursorPath = cursorTestRoot / "missing.png";
    std::string cursorWriteError;
    const std::vector<std::uint8_t> widePixels(8 * 4 * 4, 255);
    const std::vector<std::uint8_t> tallPixels(4 * 8 * 4, 255);
    expect(PngWriter::writeRgba8(wideCursorPath.string(), 8, 4, widePixels, &cursorWriteError) &&
               PngWriter::writeRgba8(tallCursorPath.string(), 4, 8, tallPixels, &cursorWriteError),
           "cursor processing PNG fixtures are written");
    expect(user->getCursorType() == User::CursorType::Default,
           "custom cursor defaults to Default");
    user->setCursorType(User::CursorType::Type3);
    user->setCursorImagePath(2, wideCursorPath.string());
    user->setCursorHotspotX(2, 7);
    user->setCursorHotspotY(2, 9);
    const auto& cursorSlot = user->getCursorImageSlot(2);
    expect(cursorSlot.size == User::DEFAULT_CURSOR_SIZE,
           "custom cursor size defaults to 32 logical pixels");
    user->setCursorSize(2, 0);
    expect(cursorSlot.size == 1, "custom cursor size clamps to the minimum");
    user->setCursorSize(2, User::MAX_CURSOR_SIZE + 1);
    expect(cursorSlot.size == User::MAX_CURSOR_SIZE, "custom cursor size clamps to the maximum");
    user->setCursorSize(2, 48);
    expect(cursorSlot.contentPath == wideCursorPath.string() && cursorSlot.hotspotX == 7 && cursorSlot.hotspotY == 9,
           "custom cursor slot path and hotspot are mutable");
    expect(user->applyCursor(true) && input->customCursorApplied &&
               input->customCursorWidth == 48 && input->customCursorHeight == 24 &&
               input->customCursorHotspotX == 7 && input->customCursorHotspotY == 9 &&
               input->customCursorRgba.size() == 48u * 24u * 4u && input->customCursorRevision != 0,
           "User passes only processed RGBA cursor data to the input backend");
    const std::uint64_t initialCursorRevision = input->customCursorRevision;
    expect(user->applyCursor(true) && input->customCursorRevision == initialCursorRevision,
           "unchanged cursor processing settings reuse the cached revision");
    expect(user->applyCursor(true, 1.5f) && input->customCursorWidth == 72 &&
               input->customCursorHeight == 36 && input->customCursorHotspotX == 11 &&
               input->customCursorHotspotY == 14 && input->customCursorRevision != initialCursorRevision,
           "content scale resizes the cursor and logical hotspot to physical pixels");
    const std::uint64_t scaledCursorRevision = input->customCursorRevision;
    user->setCursorImagePath(2, tallCursorPath.string());
    expect(user->applyCursor(true) && input->customCursorWidth == 24 && input->customCursorHeight == 48 &&
               std::max(input->customCursorWidth, input->customCursorHeight) == 48 &&
               input->customCursorRevision != scaledCursorRevision,
           "different source aspect ratios preserve the same configured long edge");
    user->setCursorImagePath(2, wideCursorPath.string());
    expect(user->applyCursor(true), "cursor fixture is prepared before its file update");
    const std::uint64_t beforeFileUpdateRevision = input->customCursorRevision;
    const auto previousWriteTime = std::filesystem::last_write_time(wideCursorPath);
    std::vector<std::uint8_t> updatedWidePixels(8 * 4 * 4, 127);
    expect(PngWriter::writeRgba8(wideCursorPath.string(), 8, 4, updatedWidePixels, &cursorWriteError),
           "cursor processing fixture can be updated");
    std::error_code cursorTimeError;
    std::filesystem::last_write_time(
        wideCursorPath, previousWriteTime + std::chrono::seconds(2), cursorTimeError);
    expect(!cursorTimeError && user->applyCursor(true) &&
               input->customCursorRevision != beforeFileUpdateRevision,
           "cursor file mtime changes regenerate the processed revision");
    user->setCursorSize(2, 20);
    user->setCursorHotspotX(2, 1000);
    user->setCursorHotspotY(2, 1000);
    const std::uint64_t beforeSizeRevision = input->customCursorRevision;
    expect(user->applyCursor(true) && input->customCursorWidth == 20 && input->customCursorHeight == 10 &&
               input->customCursorHotspotX == 19 && input->customCursorHotspotY == 9 &&
               input->customCursorRevision != beforeSizeRevision,
           "cursor Size and hotspot changes regenerate and clamp processed data");
    user->setCursorImagePath(2, missingCursorPath.string());
    expect(!user->applyCursor(true) && !user->applyCursor(true),
           "unchanged missing cursor input safely remains a cached failure");
    expect(PngWriter::writeRgba8(missingCursorPath.string(), 2, 2,
               std::vector<std::uint8_t>(2 * 2 * 4, 255), &cursorWriteError) && user->applyCursor(true),
           "a failed cursor retries when the file mtime becomes available");
    auto nullCursorUser = std::make_shared<User>(std::make_unique<NullInputBackend>(), true);
    nullCursorUser->setCursorType(User::CursorType::Type1);
    nullCursorUser->setCursorImagePath(0, wideCursorPath.string());
    expect(!nullCursorUser->applyCursor(true), "NullInputBackend rejects processed cursors safely");
    expect(!user->applyCursor(false), "custom cursor is not applied outside gameplay viewport");
    user->setCursorType(User::CursorType::Default);
    expect(!user->applyCursor(true), "Default cursor falls back to the platform cursor");
    user->setCursorType(User::CursorType::Type4);
    expect(!user->applyCursor(true), "empty cursor slot falls back to the platform cursor");
    user->setCursorType(User::CursorType::Type3);
    std::error_code cursorCleanupError;
    std::filesystem::remove_all(cursorTestRoot, cursorCleanupError);
    user->setGameViewport(0, 0, 100, 60, 1.0f, Vector3(), Vector3(0, 0, -1),
                          Vector3(1, 0, 0), Vector3(0, 1, 0), 50, 30, true);
    user->processInput(nullptr, 1.0f / 60.0f, true, true, true, false);
    expect(user->setMouseLockEnabled(true), "MouseLock can be enabled for cursor arbitration");
    input->mouseCaptured = false; // simulate an external ImGui/backend overwrite
    expect(!user->applyCursor(true) && input->mouseCaptured,
           "MouseLock reapplies capture and suppresses custom cursor");
    user->setMouseLockEnabled(false);
    const std::array<KeyCode, 12> functionKeys = {
        KeyCode::F1, KeyCode::F2, KeyCode::F3, KeyCode::F4, KeyCode::F5, KeyCode::F6,
        KeyCode::F7, KeyCode::F8, KeyCode::F9, KeyCode::F10, KeyCode::F11, KeyCode::F12};
    bool allFunctionKeysRaw = true;
    for (size_t i = 0; i < functionKeys.size(); ++i) {
        input->pressedKeys.insert(functionKeys[i]);
        user->processInput(nullptr, 1.0f / 60.0f, true, true, true, false);
        allFunctionKeysRaw = allFunctionKeysRaw && user->Input->isPressed("F" + std::to_string(i + 1));
        input->pressedKeys.erase(functionKeys[i]);
        user->processInput(nullptr, 1.0f / 60.0f, true, true, true, false);
    }
    expect(allFunctionKeysRaw, "User.Input exposes all raw F1-F12 key states");

    YAML::Node off; off = false;
    user->setProperty("MovementInputEnabled", off);
    user->setProperty("CameraInputEnabled", off);
    user->setProperty("HotkeyInputEnabled", off);
    user->setProperty("ToolInputEnabled", off);
    expect(!user->isMovementInputEnabled() && !user->isCameraInputEnabled() &&
           !user->isHotkeyInputEnabled() && !user->isToolInputEnabled(),
           "YAML controls persist all input categories");
    YAML::Node on; on = true;
    user->setProperty("MovementInputEnabled", on);
    user->setProperty("CameraInputEnabled", on);
    user->setProperty("HotkeyInputEnabled", on);
    user->setProperty("ToolInputEnabled", on);

    user->setMouseLockEnabled(false);
    user->processInput(nullptr, 1.0f / 60.0f, true, true, true, false);
    user->setGameViewport(10, 20, 100, 60, 1.0f, Vector3(), Vector3(0, 0, -1),
                          Vector3(1, 0, 0), Vector3(0, 1, 0), 60, 50, true);
    expect(user->setMouseLockEnabled(true) && input->mouseCaptured,
           "MouseLock captures through the fake backend when focused viewport is valid");
    expect(!user->setMouseLockEnabled(false) && !input->mouseCaptured,
           "MouseLock releases the fake backend");

    input->pressedKeys.insert(KeyCode::F8);
    user->processInput(nullptr, 1.0f / 60.0f, true, true, true, false);
    expect(user->isMouseLockEnabled(), "F8 enables MouseLock only during focused gameplay input");
    input->pressedKeys.erase(KeyCode::F8);
    user->processInput(nullptr, 1.0f / 60.0f, true, true, true, false);
    input->pressedKeys.insert(KeyCode::F8);
    user->processInput(nullptr, 1.0f / 60.0f, true, true, true, false);
    expect(!user->isMouseLockEnabled(), "F8 toggles MouseLock off on its next rising edge");
    input->pressedKeys.erase(KeyCode::F8);
    user->processInput(nullptr, 1.0f / 60.0f, true, true, true, false);

    input->pressedKeys.insert(KeyCode::F8);
    user->processInput(nullptr, 1.0f / 60.0f, true, true, false, false);
    expect(!user->isMouseLockEnabled(), "F8 is ignored outside gameplay input");
    input->pressedKeys.erase(KeyCode::F8);
    user->processInput(nullptr, 1.0f / 60.0f, true, true, true, false);
    input->pressedKeys.insert(KeyCode::F8);
    user->processInput(nullptr, 1.0f / 60.0f, false, false, true, false);
    expect(!user->isMouseLockEnabled(), "F8 is ignored without viewport focus");
    input->pressedKeys.erase(KeyCode::F8);
    user->processInput(nullptr, 1.0f / 60.0f, true, true, true, false);

    input->pressedKeys.insert(KeyCode::F8);
    user->processInput(nullptr, 1.0f / 60.0f, true, true, true, true);
    expect(!user->isMouseLockEnabled(), "F8 is ignored while text input owns the keyboard");
    input->pressedKeys.erase(KeyCode::F8);
    user->processInput(nullptr, 1.0f / 60.0f, true, true, true, false);
    user->setProperty("CameraInputEnabled", off);
    input->pressedKeys.insert(KeyCode::F8);
    user->processInput(nullptr, 1.0f / 60.0f, true, true, true, false);
    expect(!user->isMouseLockEnabled(), "Camera category gates the F8 builtin only");
    input->pressedKeys.erase(KeyCode::F8);
    user->processInput(nullptr, 1.0f / 60.0f, true, true, true, false);
    expect(user->setMouseLockEnabled(true), "direct MouseLock bypasses the camera input category");
    input->pressedKeys.insert(KeyCode::Escape);
    user->processInput(nullptr, 1.0f / 60.0f, true, true, true, false);
    expect(user->isMouseLockEnabled(), "Escape requests exit without releasing MouseLock");
    input->pressedKeys.erase(KeyCode::Escape);
    user->processInput(nullptr, 1.0f / 60.0f, false, false, true, false);
    expect(!user->isMouseLockEnabled() && !input->mouseCaptured,
           "viewport focus loss releases MouseLock capture");
    user->beginExternalCameraDrag();
    expect(input->mouseCaptured, "secondary camera drag captures the mouse");
    user->endExternalCameraDrag();
    expect(!input->mouseCaptured, "ending secondary camera drag releases capture");
    user->endExternalCameraDrag();
    expect(!input->mouseCaptured, "ending secondary camera drag again leaves capture released");
    user->setProperty("CameraInputEnabled", on);
    user->processInput(nullptr, 1.0f / 60.0f, true, true, true, false);
    expect(user->setMouseLockEnabled(true), "MouseLock can be restored after focus returns");
    user->setGameViewport(20, 30, 120, 80, 1.0f, Vector3(), Vector3(0, 0, -1),
                          Vector3(1, 0, 0), Vector3(0, 1, 0), 80, 70, true);
    double anchorX = 0.0, anchorY = 0.0;
    user->getRotationAnchor(anchorX, anchorY);
    expect(anchorX == 80.0 && anchorY == 70.0 && input->cursorX == 80.0 && input->cursorY == 70.0,
           "MouseLock viewport changes recenter the camera anchor without a delta");
    const Quaternion beforeProgramRotation = user->cam.Orientation;
    user->setControlMode(User::ControlMode::Program);
    input->cursorX = 140.0;
    input->cursorY = 110.0;
    user->processInput(nullptr, 1.0f / 60.0f, true, true, true, false);
    expect(input->mouseCaptured && user->cam.Orientation.w == beforeProgramRotation.w &&
               user->cam.Orientation.x == beforeProgramRotation.x &&
               user->cam.Orientation.y == beforeProgramRotation.y &&
               user->cam.Orientation.z == beforeProgramRotation.z,
           "Program MouseLock retains capture but never applies cursor rotation");
    user->setControlMode(User::ControlMode::Character);
    user->setMouseLockEnabled(false);

    user->setMoveDirection(Vector3(3, 0, 0));
    user->clearMoveDirection();
    user->queueJump();
    input->pressedKeys.insert(KeyCode::P);
    user->processInput(nullptr, 1.0f / 60.0f, true, true, true, false);
    expect(!user->consumeWorkspaceSwitchRequest(), "P key does not request a workspace switch");
    input->pressedKeys.erase(KeyCode::P);
    user->requestWorkspaceSwitch();
    expect(user->consumeWorkspaceSwitchRequest(), "direct workspace switch request bypasses categories");
    user->requestExit();
    expect(user->consumeExitRequest() && !user->isExitRequestPending(),
           "unhandled exit request is consumed immediately");

    auto character = std::make_shared<Model>();
    character->Name = "InputControlsCharacter";
    user->character = character;
    auto inputRoot = std::make_shared<BaseCube>(Vector3(), Vector3(2, 2, 2));
    auto inputRightArm = std::make_shared<BaseCube>(Vector3(1, 0, 0), Vector3(1, 2, 1));
    auto inputHumanoid = std::make_shared<Humanoid>();
    inputRoot->Name = "Root";
    inputRightArm->Name = "RightArm";
    character->addChild(inputRoot);
    character->addChild(inputRightArm);
    character->addChild(inputHumanoid);
    inputHumanoid->resolveParts(character.get());
    user->humanoid = inputHumanoid;
    user->initializeInventory();
    auto tool = std::make_shared<Tool>("InputControlsTool");
    auto toolHandle = std::make_shared<BaseCube>(Vector3(), Vector3(1, 1, 1));
    toolHandle->Name = "Handle";
    tool->addChild(toolHandle);
    tool->setHandleReference(toolHandle);
    user->addToolToSlot(tool, 0);
    expect(user->selectToolSlot(1) && user->activateTool(),
           "direct one-based tool selection and activation work");
    character->removeChild("ToolGrip");
    expect(!user->activateTool(),
           "ToolGripを失った装備状態ではActivatedを発火しない");
    expect(user->selectToolSlot(1) && user->selectToolSlot(1) && user->activateTool(),
           "再装備でToolGripを再作成してActivatedを発火できる");
    user->setControlMode(User::ControlMode::Character);

    auto deadBackend = std::make_unique<FrameRateTestInputBackend>();
    auto* deadInput = deadBackend.get();
    auto deadUser = std::make_shared<User>(std::move(deadBackend), true);
    auto deadCharacter = std::make_shared<Model>();
    auto deadRoot = std::make_shared<BaseCube>(Vector3(), Vector3(2, 2, 2));
    auto deadHumanoid = std::make_shared<Humanoid>();
    deadHumanoid->setRootPart(deadRoot);
    deadHumanoid->setHealth(0.0f);
    deadUser->character = deadCharacter;
    deadUser->humanoid = deadHumanoid;
    deadUser->setControlMode(User::ControlMode::Character);
    deadUser->setCameraCFrame(CFrame(Vector3(10, 20, 30), Quaternion()));
    const Vector3 deadCharacterCameraPosition = deadUser->cpos;
    const Quaternion deadCharacterCameraRotation = deadUser->cam.Orientation;
    deadInput->pressedKeys.insert(KeyCode::Left);
    deadUser->processInput(nullptr, 1.0f / 60.0f, true, true, true, false);
    deadInput->pressedKeys.erase(KeyCode::Left);
    expect(deadUser->cpos.x == deadCharacterCameraPosition.x &&
               deadUser->cpos.y == deadCharacterCameraPosition.y &&
               deadUser->cpos.z == deadCharacterCameraPosition.z &&
               deadUser->cam.Orientation.w != deadCharacterCameraRotation.w,
           "dead Character keeps camera position while allowing in-place rotation");

    deadInput->pressedKeys.insert(KeyCode::L);
    deadUser->processInput(nullptr, 1.0f / 60.0f, true, true, true, false);
    deadInput->pressedKeys.erase(KeyCode::L);
    deadUser->processInput(nullptr, 1.0f / 60.0f, true, true, true, false);
    expect(deadUser->getControlMode() == User::ControlMode::Free,
           "L switches to Free while the Humanoid is dead");
    const Vector3 deadFreeCameraPosition = deadUser->cpos;
    deadInput->pressedKeys.insert(KeyCode::W);
    deadUser->processInput(nullptr, 1.0f / 60.0f, true, true, true, false);
    deadInput->pressedKeys.erase(KeyCode::W);
    expect((deadUser->cpos - deadFreeCameraPosition).lengthSquared() > 0.0f,
           "dead Free mode still allows free camera movement");

    user->setProperty("MovementInputEnabled", off);
    input->pressedKeys.insert(KeyCode::W);
    user->processInput(nullptr, 1.0f / 60.0f, true, true, true, false);
    expect(user->Input->isPressed("W") && !user->lastMovementInput.isPressingMove,
           "Movement category gates W builtin while raw input remains available");
    input->pressedKeys.erase(KeyCode::W);
    user->processInput(nullptr, 1.0f / 60.0f, true, true, true, false);

    const Quaternion beforeArrowRotation = user->cam.Orientation;
    user->setProperty("CameraInputEnabled", off);
    input->pressedKeys.insert(KeyCode::Left);
    user->processInput(nullptr, 1.0f / 60.0f, true, true, true, false);
    expect(user->Input->isPressed("Left") && user->cam.Orientation.w == beforeArrowRotation.w &&
               user->cam.Orientation.x == beforeArrowRotation.x &&
               user->cam.Orientation.y == beforeArrowRotation.y &&
               user->cam.Orientation.z == beforeArrowRotation.z,
           "Camera category gates arrow rotation while raw input remains available");
    input->pressedKeys.erase(KeyCode::Left);
    user->processInput(nullptr, 1.0f / 60.0f, true, true, true, false);
    user->setProperty("CameraInputEnabled", on);

    user->setProperty("HotkeyInputEnabled", off);
    input->pressedKeys.insert(KeyCode::Escape);
    user->processInput(nullptr, 1.0f / 60.0f, true, true, true, false);
    expect(user->Input->isPressed("Escape") && !user->consumeExitRequest(),
           "Hotkey category gates Escape builtin while raw input remains available");
    input->pressedKeys.erase(KeyCode::Escape);
    user->processInput(nullptr, 1.0f / 60.0f, true, true, true, false);
    user->setProperty("HotkeyInputEnabled", on);

    user->setProperty("ToolInputEnabled", off);
    input->pressedKeys.insert(KeyCode::Num1);
    input->pressedMouseButtons.insert(MouseButton::Left);
    user->processInput(nullptr, 1.0f / 60.0f, true, true, true, false);
    const bool toolSuppressed = user->Input->isPressed("1") && user->Input->isPressed("MouseButton1") &&
        user->currentTool == tool;
    user->setProperty("ToolInputEnabled", on);
    user->processInput(nullptr, 1.0f / 60.0f, true, true, true, false);
    expect(toolSuppressed && user->currentTool == tool,
           "Tool category gates Num/left-click and synchronizes held input without latent activation");
    input->pressedKeys.erase(KeyCode::Num1);
    input->pressedMouseButtons.erase(MouseButton::Left);
    user->processInput(nullptr, 1.0f / 60.0f, true, true, true, false);

    user->setMoveDirection(Vector3(3, 0, 0));
    user->processInput(nullptr, 1.0f / 60.0f, false, false, true, false);
    const auto scriptedMovement = user->lastMovementInput;
    user->clearMoveDirection();
    user->processInput(nullptr, 1.0f / 60.0f, true, true, true, false);
    expect(scriptedMovement.isPressingMove && scriptedMovement.targetMoveDir.x > 0.99f &&
               scriptedMovement.rightAxis > 0.99f &&
               !user->lastMovementInput.isPressingMove &&
               user->lastMovementInput.targetMoveDir.lengthSquared() < 0.0001f,
           "persistent world-space script movement works unfocused and clear sends zero Character input");
    user->queueJump();
    user->processInput(nullptr, 1.0f / 60.0f, true, true, true, false);
    expect(user->lastMovementInput.jumpRequested,
           "direct Jump is queued and consumed by the next physics input frame");

    LuauEngine engine;
    engine.setGlobalInstance("User", user);
    auto cursorAsset = std::make_shared<FileRef>();
    cursorAsset->Path = "assets/cursor.png";
    engine.setGlobalInstance("CursorAsset", cursorAsset);
    auto script = std::make_shared<Script>();
    script->Source =
        "User.MovementInputEnabled=false User.CameraInputEnabled=false "
        "User.HotkeyInputEnabled=false User.ToolInputEnabled=false "
        "assert(not User.MovementInputEnabled and not User.CameraInputEnabled and "
        "not User.HotkeyInputEnabled and not User.ToolInputEnabled) "
        "User.Input.Pressed:Connect(function(key) if key == 'F2' then User.MovementInputEnabled=false end end) "
        "User.Input.Released:Connect(function(key) if key == 'F2' then User.CameraInputEnabled=false end end) "
        "User:SetMoveDirection(Vector3.new(0,0,-1)) User:ClearMoveDirection() "
        "assert(User:ToggleCtrlLock() == true) assert(User:SetCtrlLockOffset('Left') == 'Left')";
    expect(engine.execute(*script), "Luau exposes category properties and direct input APIs");
    auto freeCameraScript = std::make_shared<Script>();
    freeCameraScript->Source =
        "assert(User.Camera ~= nil, 'camera') "
        "assert(User.FreeCamera == nil, 'internal FreeCamera is not a Luau property')";
    expect(engine.execute(*freeCameraScript),
           "Luau does not expose the internal User.FreeCamera");
    auto cursorScript = std::make_shared<Script>();
    cursorScript->Source =
        "assert(Enum.CursorType.Default.Name == 'Default', 'name') "
        "assert(Enum.CursorType.Type10.Value == 10, 'value') "
        "assert(tostring(Enum.CursorType.Type1) == 'Enum.CursorType.Type1', 'tostring') "
        "local items=Enum.CursorType:GetEnumItems() assert(#items == 11 and items[1] == Enum.CursorType.Default, 'items') "
        "User.CursorType=Enum.CursorType.Type2 assert(User.CursorType == Enum.CursorType.Type2, 'assign') "
        "User.CursorType2HotspotX=4 User.CursorType2HotspotY=5 "
        "assert(User.CursorType2HotspotX == 4 and User.CursorType2HotspotY == 5, 'hotspot') "
        "assert(User.CursorType2Size == 32, 'default-size') User.CursorType2Size=24 "
        "assert(User.CursorType2Size == 24, 'size') "
        "User.CursorType2Source=CursorAsset assert(User.CursorType2ContentPath == 'assets/cursor.png', 'source') "
        "User.CursorType2Source=nil assert(User.CursorType2ContentPath == '', 'clear') "
        "local ok=pcall(function() User.CursorType='Type1' end) assert(not ok, 'invalid-string') "
        "ok=pcall(function() User.CursorType2Size=0 end) assert(not ok, 'invalid-size-low') "
        "ok=pcall(function() User.CursorType2Size=513 end) assert(not ok, 'invalid-size-high') "
        "ok=pcall(function() Enum.CursorType.Type1.Name='x' end) assert(not ok, 'readonly-name') "
        "ok=pcall(function() Enum.CursorType.Type1.Value=99 end) assert(not ok, 'readonly-value') "
        "ok=pcall(function() Enum.CursorType.Type1.EnumType='x' end) assert(not ok, 'readonly-enumtype') "
        "assert(Enum.CursorType.Type1 == Enum.CursorType.Type1 and Enum.CursorType.Type1 ~= Enum.CursorType.Type2, 'equality')";
    expect(engine.execute(*cursorScript), "Luau exposes CursorType enum and cursor settings");
    user->setProperty("MovementInputEnabled", on);
    user->setProperty("CameraInputEnabled", on);
    input->pressedKeys.insert(KeyCode::F2);
    user->processInput(nullptr, 1.0f / 60.0f, true, true, true, false);
    const bool pressedEdgeDelivered = !user->isMovementInputEnabled();
    input->pressedKeys.erase(KeyCode::F2);
    user->processInput(nullptr, 1.0f / 60.0f, true, true, true, false);
    expect(pressedEdgeDelivered && !user->isCameraInputEnabled(),
           "raw F-key Pressed and Released signals deliver exact F2 names while categories are disabled");

    auto exitScript = std::make_shared<Script>();
    exitScript->Source =
        "User.ToolInputEnabled=true "
        "User.ExitRequested:Connect(function() User.ToolInputEnabled=false end)";
    expect(engine.execute(*exitScript), "Luau can subscribe to User.ExitRequested");
    user->setProperty("HotkeyInputEnabled", on);
    input->pressedKeys.insert(KeyCode::Escape);
    user->processInput(nullptr, 1.0f / 60.0f, true, true, true, false);
    const bool firstExitDelivered = user->isExitRequestPending() && !user->isToolInputEnabled();
    user->setProperty("ToolInputEnabled", on);
    user->processInput(nullptr, 1.0f / 60.0f, true, true, true, false);
    expect(firstExitDelivered && user->isExitRequestPending() && user->isToolInputEnabled(),
           "Escape listener exit is pending and held Escape does not refire");
    input->pressedKeys.erase(KeyCode::Escape);
    user->processInput(nullptr, 1.0f / 60.0f, true, true, true, false);
    user->cancelExit();
    input->pressedKeys.insert(KeyCode::Escape);
    user->processInput(nullptr, 1.0f / 60.0f, true, true, true, false);
    input->pressedKeys.erase(KeyCode::Escape);
    user->processInput(nullptr, 1.0f / 60.0f, true, true, true, false);
    user->confirmExit();
    expect(!user->isExitRequestPending() && user->consumeExitRequest(),
           "CancelExit and ConfirmExit resolve the listener-aware exit request");

    const auto yamlSuffix = std::to_string(
        std::chrono::steady_clock::now().time_since_epoch().count());
    const auto yamlPath = std::filesystem::temp_directory_path() /
        ("recubin_user_input_controls_" + yamlSuffix + ".yaml");
    const auto legacyYamlPath = std::filesystem::temp_directory_path() /
        ("recubin_user_input_controls_legacy_" + yamlSuffix + ".yaml");
    auto persistedSystem = std::make_shared<System>();
    auto persistedUsers = std::make_shared<Users>();
    persistedSystem->addChild(persistedUsers);
    persistedUsers->addChild(user);
    user->setProperty("MovementInputEnabled", off);
    user->setProperty("CameraInputEnabled", off);
    user->setProperty("HotkeyInputEnabled", off);
    user->setProperty("ToolInputEnabled", off);
    user->setCursorType(User::CursorType::Type3);
    user->setCursorImagePath(2, "assets/cursor.png");
    user->setCursorHotspotX(2, 11);
    user->setCursorHotspotY(2, 13);
    user->setCursorSize(2, 48);
    const bool savedControls = SceneLoader::saveSceneResult(persistedSystem.get(), yamlPath.string());
    auto loadSystem = std::make_shared<System>();
    auto loadUser = std::make_shared<User>(std::make_unique<NullInputBackend>(), true);
    auto loadedControls = SceneRuntime::stageSceneLoad(
        savedControls ? yamlPath.string() : std::string{}, loadSystem, loadUser);
    const std::string expectedCursorPath =
#if RCBN_STORE_ABSOLUTE_ASSET_PATHS
        AssetPath::toStored(std::filesystem::absolute("assets/cursor.png").lexically_normal());
#else
        "assets/cursor.png";
#endif
    expect(savedControls && loadedControls && loadedControls.user && !loadedControls.user->isMovementInputEnabled() &&
               !loadedControls.user->isCameraInputEnabled() && !loadedControls.user->isHotkeyInputEnabled() &&
               !loadedControls.user->isToolInputEnabled() &&
               loadedControls.user->getCursorType() == User::CursorType::Type3 &&
               loadedControls.user->getCursorImageSlot(2).contentPath == expectedCursorPath &&
               loadedControls.user->getCursorImageSlot(2).hotspotX == 11 &&
               loadedControls.user->getCursorImageSlot(2).hotspotY == 13 &&
               loadedControls.user->getCursorImageSlot(2).size == 48,
           "SceneLoader saves and loads input and custom cursor properties");
    {
        std::ofstream legacy(legacyYamlPath, std::ios::binary | std::ios::trunc);
        legacy << "Root:\n  ClassName: System\n  Children:\n    - ClassName: Users\n"
                  "      Children:\n        - ClassName: User\n          Name: User\n";
    }
    auto legacySystem = std::make_shared<System>();
    auto legacyUser = std::make_shared<User>(std::make_unique<NullInputBackend>(), true);
    auto legacyControls = SceneRuntime::stageSceneLoad(
        legacyYamlPath.string(), legacySystem, legacyUser);
    expect(legacyControls && legacyControls.user && legacyControls.user->isMovementInputEnabled() &&
               legacyControls.user->isCameraInputEnabled() && legacyControls.user->isHotkeyInputEnabled() &&
               legacyControls.user->isToolInputEnabled() &&
               legacyControls.user->getCursorImageSlot(0).size == User::DEFAULT_CURSOR_SIZE,
           "legacy YAML without input category properties keeps true defaults");
    std::error_code yamlError;
    std::filesystem::remove(yamlPath, yamlError);
    std::filesystem::remove(legacyYamlPath, yamlError);

    std::cout << "[UserInputControls] failures=" << failures
              << " result=" << (failures == 0 ? "PASS" : "FAIL") << '\n';
    return failures == 0 ? 0 : 1;
}

HumanoidFrameRateSample sampleHumanoidAtFrameRate(int frameRate) {
    auto workspace = std::make_shared<Workspace>();
    auto root = std::make_shared<BaseCube>(Vector3(0, 100, 0), Vector3(2, 2, 2));
    root->Name = "FrameRateRoot";
    auto humanoid = std::make_shared<Humanoid>();
    humanoid->Name = "FrameRateHumanoid";
    humanoid->setRootPart(root);
    workspace->addChild(root);
    workspace->addChild(humanoid);
    workspace->initPhysics();

    Physics* physics = workspace->getPhysicsEngine();
    if (!physics) return {};
    physics->update(*workspace, 0.0f);
    if (!physics->hasBody(*root)) return {};

    const float dt = 1.0f / static_cast<float>(frameRate);
    const Vector3 flatForward(0, 0, -1);
    const Vector3 flatRight(1, 0, 0);
    const Vector3 targetMoveDir(1, 0, 0);
    for (int frame = 0; frame < frameRate; ++frame) {
        humanoid->move(flatForward, flatRight, true, targetMoveDir, false, physics,
                       false, false, 1.0f, 0.0f, 0.15f, dt);
    }

    return {
        humanoid->getWalkCycle(),
        humanoid->getCurrentMoveDir(),
        humanoid->getSmoothedHeadingDirection(),
        root->getCFrame().Rotation,
        true,
    };
}

struct CameraFrameRateSample {
    Vector3 position;
    Quaternion rotation;
};

CameraFrameRateSample sampleCameraAtFrameRate(int frameRate, KeyCode key) {
    auto backend = std::make_unique<FrameRateTestInputBackend>();
    backend->pressedKeys.insert(key);
    auto user = std::make_shared<User>(std::move(backend));
    user->setControlMode(User::ControlMode::Free);

    const float dt = 1.0f / static_cast<float>(frameRate);
    for (int frame = 0; frame < frameRate; ++frame) {
        user->processInput(nullptr, dt, true, true, false, false);
    }
    return {user->cpos, user->cam.Orientation};
}

int runFrameRateInvarianceRegression() {
    const std::array<int, 3> frameRates{30, 60, 120};
    std::array<HumanoidFrameRateSample, 3> humanoidSamples;
    std::array<CameraFrameRateSample, 3> movementSamples;
    std::array<CameraFrameRateSample, 3> rotationSamples;
    std::array<CameraFrameRateSample, 3> zoomInSamples;
    std::array<CameraFrameRateSample, 3> zoomOutSamples;

    for (size_t i = 0; i < frameRates.size(); ++i) {
        humanoidSamples[i] = sampleHumanoidAtFrameRate(frameRates[i]);
        movementSamples[i] = sampleCameraAtFrameRate(frameRates[i], KeyCode::W);
        rotationSamples[i] = sampleCameraAtFrameRate(frameRates[i], KeyCode::Left);
        zoomInSamples[i] = sampleCameraAtFrameRate(frameRates[i], KeyCode::I);
        zoomOutSamples[i] = sampleCameraAtFrameRate(frameRates[i], KeyCode::O);
    }

    int failures = 0;
    auto expect = [&failures](bool condition, const char* name) {
        std::cout << "[FrameRateInvariance] " << (condition ? "PASS" : "FAIL")
                  << ": " << name << '\n';
        if (!condition) ++failures;
    };

    const HumanoidFrameRateSample& humanoidBaseline = humanoidSamples[1];
    for (size_t i = 0; i < frameRates.size(); ++i) {
        const auto& sample = humanoidSamples[i];
        expect(sample.valid, "Humanoid physics body is available");
        if (!sample.valid || !humanoidBaseline.valid) continue;
        expect(std::abs(sample.walkCycle - humanoidBaseline.walkCycle) <= 0.0001f,
               "Humanoid walkCycle is frame-rate invariant");
        expect(positionDistance(sample.currentMoveDir, humanoidBaseline.currentMoveDir) <= 0.0001f,
               "Humanoid currentMoveDir is frame-rate invariant");
        expect(positionDistance(sample.smoothedHeadingDirection,
                                humanoidBaseline.smoothedHeadingDirection) <= 0.0001f,
               "Humanoid smoothed heading is frame-rate invariant");
        expect(quaternionDotMagnitude(sample.rootRotation, humanoidBaseline.rootRotation) >= 0.9999f,
               "Humanoid root rotation is frame-rate invariant");
    }

    auto cameraSamplesMatch = [](const std::array<CameraFrameRateSample, 3>& samples) {
        const auto& baseline = samples[1];
        for (const auto& sample : samples) {
            if (positionDistance(sample.position, baseline.position) > 0.001f ||
                quaternionDotMagnitude(sample.rotation, baseline.rotation) < 0.9999f) {
                return false;
            }
        }
        return true;
    };

    expect(cameraSamplesMatch(movementSamples), "Free camera W movement is frame-rate invariant");
    expect(cameraSamplesMatch(rotationSamples), "Free camera arrow rotation is frame-rate invariant");
    expect(cameraSamplesMatch(zoomInSamples), "Free camera I-key zoom is frame-rate invariant");
    expect(cameraSamplesMatch(zoomOutSamples), "Free camera O-key zoom is frame-rate invariant");
    expect(positionDistance(movementSamples[1].position, Vector3(0, -2, -10)) <= 0.001f,
           "Free camera W preserves the 60 Hz movement rate");
    expect(positionDistance(zoomInSamples[1].position, Vector3(0, -2, -1)) <= 0.001f &&
               positionDistance(zoomOutSamples[1].position, Vector3(0, -2, 11)) <= 0.001f,
           "Free camera I/O preserves the 60 Hz zoom rate");

    std::cout << "[FrameRateInvariance] " << (failures == 0 ? "PASS" : "FAIL") << '\n';
    return failures == 0 ? 0 : 1;
}

int runAnimationClipRegression() {
    int failures = 0;
    const auto expect = [&](bool condition, const char* description) {
        if (!condition) {
            ++failures;
            std::cerr << "[FAIL] " << description << '\n';
        } else {
            std::cout << "[PASS] " << description << '\n';
        }
    };
    const auto near = [](float a, float b, float epsilon = 1e-4f) {
        return std::fabs(a - b) <= epsilon;
    };

    const auto tempRoot = std::filesystem::temp_directory_path() /
        ("recubin_animation_clip_regression_" + std::to_string(std::rand()));
    std::filesystem::create_directories(tempRoot);
    const auto clipPath = tempRoot / "walk.rcanim";
    const auto invalidPath = tempRoot / "invalid.rcanim";
    const auto wrongTypePath = tempRoot / "scene.rcanim";
    const auto newerPath = tempRoot / "newer.rcanim";
    const auto legacyPath = tempRoot / "legacy.yaml";
    const auto scenePath = tempRoot / "scene.yaml";
    const auto sceneRoundTripPath = tempRoot / "scene_roundtrip.yaml";

    const AnimationClip builtin = AnimationClip::defaultR6Walk();
    expect(builtin.name == "R6Walk" && builtin.rig == "R6" && builtin.space == "joint_delta",
           "built-in walk has the R6 joint-delta identity");
    expect(near(builtin.length, 2.0f / 3.0f) && builtin.looped,
           "built-in walk has the expected cycle length and looping");
    const auto* shoulder = builtin.findTrack("LeftShoulder");
    expect(shoulder && shoulder->keyframes.size() == 5,
           "built-in walk contains five shoulder keys");
    if (shoulder && shoulder->keyframes.size() == 5) {
        expect(near(shoulder->keyframes[1].delta.Rotation.w,
                    CFrame::fromAxisAngle(Vector3(1, 0, 0), 35.0f).Rotation.w),
               "walk shoulder key reaches the expected 35 degree pose");
        const auto midpoint = builtin.evaluate(*shoulder, builtin.length * 0.5f);
        expect(near(midpoint.Position.x, 0.0f) && near(midpoint.Position.y, 0.0f) &&
               near(midpoint.Position.z, 0.0f), "walk midpoint preserves joint translation");
        const CFrame root(Vector3(10.0f, 2.0f, -4.0f),
                          Quaternion::fromAxisAngle(Vector3(0, 1, 0), 0.5f));
        const CFrame delta(Vector3(1.0f, 0.0f, 0.0f), Quaternion());
        const CFrame world = root * delta;
        expect(near(world.Position.x, root.pointToWorld(delta.Position).x) &&
               near(world.Position.y, 2.0f) && near(world.Position.z, root.pointToWorld(delta.Position).z),
               "joint delta composes after the rig root transform");
        if (const auto* binding = CharacterRig::findR6Joint("LeftShoulder")) {
            const CFrame applied = CharacterRig::applyR6Joint(root, *binding, delta);
            const CFrame expected = root * binding->rootToJoint * delta * binding->jointToPartBind;
            expect(near(applied.Position.x, expected.Position.x) &&
                   near(applied.Position.y, expected.Position.y) &&
                   near(applied.Position.z, expected.Position.z) &&
                   near(applied.Rotation.x, expected.Rotation.x) &&
                   near(applied.Rotation.y, expected.Rotation.y) &&
                   near(applied.Rotation.z, expected.Rotation.z) &&
                   near(applied.Rotation.w, expected.Rotation.w),
                   "R6 joint binding composes translated and rotated roots correctly");
        } else {
            expect(false, "R6 shoulder binding is available");
        }
    }

    {
        AnimationClip eased = builtin;
        eased.tracks.clear();
        eased.addKey("LeftShoulder", 0.0f, CFrame(), EasingType::Sine);
        eased.addKey("LeftShoulder", eased.length, CFrame::fromAxisAngle(Vector3(1, 0, 0), 10.0f), EasingType::Exponential);
        const auto easedPath = tempRoot / "eased.rcanim";
        expect(AnimationClipIO::save(easedPath.string(), eased), "eased clip saves");
        const auto loaded = AnimationClipIO::load(easedPath.string());
        expect(loaded && loaded.clip.tracks.front().keyframes.front().easing == EasingType::Sine &&
               loaded.clip.tracks.front().keyframes.back().easing == EasingType::Exponential,
               "rcanim round-trip preserves easing modes");
        const auto zeroQuaternionPath = tempRoot / "zero_quaternion.rcanim";
        std::ofstream out(zeroQuaternionPath);
        out << "recubin:\n  type: animation\n  version: 1\nanimation:\n"
               "  name: bad\n  rig: R6\n  space: joint_delta\n  length: 1\n"
               "  speed: 1\n  looped: false\n  tracks:\n    - joint: LeftShoulder\n"
               "      keyframes:\n        - time: 0\n          position: [0,0,0]\n"
               "          rotation: [0,0,0,0]\n";
        out.close();
        const auto zeroQuaternion = AnimationClipIO::load(zeroQuaternionPath.string());
        expect(zeroQuaternion.status == AnimationClipLoadStatus::InvalidData &&
                   zeroQuaternion.message == "invalid quaternion",
               "zero quaternion is rejected for the quaternion reason");
        const auto duplicatePath = tempRoot / "duplicate_joint.rcanim";
        out.open(duplicatePath);
        out << "recubin:\n  type: animation\n  version: 1\nanimation:\n"
               "  name: bad\n  rig: R6\n  space: joint_delta\n  length: 1\n"
               "  speed: 1\n  looped: false\n  tracks:\n"
               "    - joint: LeftShoulder\n      keyframes:\n        - time: 0\n          position: [0,0,0]\n          rotation: [0,0,0,1]\n"
               "    - joint: LeftShoulder\n      keyframes:\n        - time: 1\n          position: [0,0,0]\n          rotation: [0,0,0,1]\n";
        out.close();
        const auto duplicateJoint = AnimationClipIO::load(duplicatePath.string());
        expect(duplicateJoint.status == AnimationClipLoadStatus::InvalidData &&
                   duplicateJoint.message == "duplicate joint or empty keyframes",
               "duplicate known-joint tracks are rejected for the duplicate reason");
    }

    expect(AnimationClipIO::save(clipPath.string(), builtin), "animation clip saves as rcanim");
    const auto roundTrip = AnimationClipIO::load(clipPath.string());
    expect(roundTrip && roundTrip.clip.tracks.size() == builtin.tracks.size(),
           "saved rcanim loads successfully");
    const auto* loadedShoulder = roundTrip.clip.findTrack("LeftShoulder");
    expect(loadedShoulder && shoulder && loadedShoulder->keyframes.size() == shoulder->keyframes.size(),
           "rcanim round-trip preserves joint key count");

    {
        std::ofstream out(invalidPath); out << "recubin: [broken";
        out.close();
        expect(AnimationClipIO::load(invalidPath.string()).status == AnimationClipLoadStatus::InvalidYaml,
               "malformed rcanim is rejected");
        out.open(wrongTypePath); out << "recubin:\n  type: scene\n  version: 1\n";
        out.close();
        expect(AnimationClipIO::load(wrongTypePath.string()).status == AnimationClipLoadStatus::TypeMismatch,
               "wrong document type is rejected");
        out.open(newerPath); out << "recubin:\n  type: animation\n  version: 99\n";
        out.close();
        expect(AnimationClipIO::load(newerPath.string()).status == AnimationClipLoadStatus::UnsupportedVersion,
               "newer animation version is rejected");
    }

    {
        std::ofstream out(legacyPath);
        out << "Animation:\n  Length: 1\n  Speed: 1\n  Looped: true\n"
               "  Tracks:\n    - PartName: Arm\n      Keyframes:\n"
               "        - Time: 0\n          Position: [0, 0, 0]\n"
               "          Rotation: [0, 0, 0, 1]\n          Easing: 0\n";
        out.close();
        Animation legacy;
        expect(legacy.importFromFile(legacyPath.string()) && legacy.getTracks().size() == 1,
               "legacy Animation YAML remains importable");
    }

    {
        auto legacySceneRoot = std::make_shared<Workspace>();
        auto legacyAnimation = std::make_shared<Animation>();
        legacyAnimation->Name = "LegacyTracksAnimation";
        legacyAnimation->Length = 1.0f;
        legacyAnimation->addOrReplaceKey("LeftArm", 0.0f, CFrame(), EasingType::Linear);
        auto followingCube = std::make_shared<Cube>(Vector3(3.0f, 2.0f, 1.0f), Vector3(1.0f, 1.0f, 1.0f));
        followingCube->Name = "FollowingChild";
        legacySceneRoot->addChild(legacyAnimation);
        legacySceneRoot->addChild(followingCube);
        const auto legacyScenePath = tempRoot / "legacy_animation_scene.yaml";
        SceneLoader::saveScene(legacySceneRoot.get(), legacyScenePath.string());
        auto loadedLegacyScene = SceneLoader::loadScene(legacyScenePath.string());
        auto loadedLegacyAnimationNode = loadedLegacyScene
            ? loadedLegacyScene->getChild("LegacyTracksAnimation") : nullptr;
        auto loadedFollowingChild = loadedLegacyScene
            ? loadedLegacyScene->getChild("FollowingChild") : nullptr;
        expect(loadedLegacyAnimationNode && loadedFollowingChild,
               "legacy Animation and following Scene child both survive round-trip");
        auto loadedLegacyAnimation = loadedLegacyAnimationNode
            ? std::dynamic_pointer_cast<Animation>(loadedLegacyAnimationNode->shared_from_this()) : nullptr;
        expect(loadedLegacyAnimation && loadedLegacyAnimation->getTracks().size() == 1,
               "legacy Animation tracks remain present before following child");
    }

    {
        auto system = std::make_shared<System>();
        auto starter = std::make_shared<StarterCharacter>();
        CharacterRig::buildDefaultRigParts(starter);
        system->addChild(starter);
        auto injected = std::make_shared<AnimationClip>(builtin);
        injected->name = "InjectedWalk";
        auto starterWalk = std::dynamic_pointer_cast<Animation>(starter->getChildren().at("R6Walk"));
        auto starterHumanoid = std::dynamic_pointer_cast<Humanoid>(
            starter->getChildren().at("Humanoid"));
        const auto builtInRoundTripPath = tempRoot / "builtin_r6_walk_scene.rcbn";
        expect(SceneLoader::saveSceneResult(starter.get(), builtInRoundTripPath.string()),
               "built-in R6 Walk scene saves");
        const auto loadedBuiltInScene = SceneLoader::loadSceneResult(builtInRoundTripPath.string());
        const auto loadedBuiltInWalkNode = loadedBuiltInScene.root
            ? loadedBuiltInScene.root->getChild("R6Walk") : nullptr;
        const auto loadedBuiltInWalk = loadedBuiltInWalkNode
            ? std::dynamic_pointer_cast<Animation>(loadedBuiltInWalkNode->shared_from_this())
            : nullptr;
        expect(loadedBuiltInWalk && loadedBuiltInWalk->getSource() == AnimationSource::BuiltIn &&
                   loadedBuiltInWalk->ContentPath.empty() && loadedBuiltInWalk->getClip() &&
                   loadedBuiltInWalk->getClip()->tracks.size() == builtin.tracks.size(),
               "built-in R6 Walk preserves its source across Scene save/load");
        const auto clonedBuiltInWalk = loadedBuiltInWalk
            ? std::dynamic_pointer_cast<Animation>(loadedBuiltInWalk->clone()) : nullptr;
        expect(clonedBuiltInWalk && clonedBuiltInWalk->getSource() == AnimationSource::BuiltIn &&
                   clonedBuiltInWalk->ContentPath.empty(),
               "built-in R6 Walk clone preserves its source");
        auto starterJump = std::make_shared<Animation>();
        starterJump->Name = "R6Jump";
        starterJump->ContentPath = "assets/anims/r6_jump.rcanim";
        starter->addChild(starterJump);
        starterHumanoid->setJumpAnimation(starterJump);
        auto starterEquip = std::make_shared<Animation>();
        starterEquip->Name = "R6Equip";
        starterEquip->ContentPath = "assets/anims/r6_equip.rcanim";
        starter->addChild(starterEquip);
        starterHumanoid->setEquipAnimation(starterEquip);
        const bool defaultWalkBuiltIn = starterWalk &&
            starterWalk->getSource() == AnimationSource::BuiltIn;
        if (starterWalk) starterWalk->setClip(injected);
        expect(starterWalk && starterHumanoid &&
                   starterHumanoid->getWalkAnimation() == starterWalk &&
                   defaultWalkBuiltIn &&
                   starterWalk->ContentPath.empty(),
               "default StarterCharacter exposes R6Walk and Humanoid references it");
        auto starterRoot = std::dynamic_pointer_cast<BaseCube>(starter->getChildren().at("Root"));
        auto starterTorso = std::dynamic_pointer_cast<BaseCube>(starter->getChildren().at("Torso"));
        auto rootJoint = std::dynamic_pointer_cast<Motor6D>(starter->getChildren().at("RootJoint"));
        auto neck = std::dynamic_pointer_cast<Motor6D>(starter->getChildren().at("Neck"));
        auto starterLeftShoulderMotor = std::dynamic_pointer_cast<Motor6D>(starter->getChildren().at("LeftShoulder"));
        auto starterRightShoulderMotor = std::dynamic_pointer_cast<Motor6D>(starter->getChildren().at("RightShoulder"));
        auto starterLeftHipMotor = std::dynamic_pointer_cast<Motor6D>(starter->getChildren().at("LeftHip"));
        auto starterRightHipMotor = std::dynamic_pointer_cast<Motor6D>(starter->getChildren().at("RightHip"));
        auto rootRagdoll = std::dynamic_pointer_cast<BallSocket>(starter->getChildren().at("RootJointRagdoll"));
        auto rootGyro = std::dynamic_pointer_cast<Gyro>(starter->getChildren().at("RootGyro"));
        auto starterHead = std::dynamic_pointer_cast<BaseCube>(starter->getChildren().at("Head"));
        auto starterLeftArm = std::dynamic_pointer_cast<BaseCube>(starter->getChildren().at("LeftArm"));
        auto starterRightArm = std::dynamic_pointer_cast<BaseCube>(starter->getChildren().at("RightArm"));
        auto starterLeftLeg = std::dynamic_pointer_cast<BaseCube>(starter->getChildren().at("LeftLeg"));
        auto starterRightLeg = std::dynamic_pointer_cast<BaseCube>(starter->getChildren().at("RightLeg"));
        auto yawForce = starterRoot
            ? std::dynamic_pointer_cast<Force>(starterRoot->getChild("YawForce")
                ? starterRoot->getChild("YawForce")->shared_from_this()
                : nullptr)
            : nullptr;
        expect(starterRoot && starterTorso && rootJoint && rootRagdoll && rootGyro &&
                   starterRoot->CanCollide && !starterRoot->Anchored &&
                   !starterTorso->CanCollide && !starterTorso->Anchored &&
                   rootJoint->getPart0() == starterRoot && rootJoint->getPart1() == starterTorso &&
                   !rootRagdoll->Enabled && rootGyro->getPart() == starterRoot,
               "default R6 builds a dynamic Motor6D rig with disabled ragdoll constraints and RootGyro");
        expect(starterRoot && starterTorso && starterHead && starterLeftArm && starterRightArm &&
                   starterLeftLeg && starterRightLeg && yawForce && starterHumanoid &&
                   near(starterTorso->Size.y, 2.0f) && near(starterTorso->Size.z, 1.0f) &&
                   positionDistance(starterHead->getWorldPosition() - starterRoot->getWorldPosition(),
                                    Vector3(0.0f, 1.5f, 0.0f)) < 1.0e-5f &&
                   positionDistance(starterLeftArm->getWorldPosition() - starterRoot->getWorldPosition(),
                                    Vector3(-1.5f, 0.0f, 0.0f)) < 1.0e-5f &&
                   positionDistance(starterRightArm->getWorldPosition() - starterRoot->getWorldPosition(),
                                    Vector3(1.5f, 0.0f, 0.0f)) < 1.0e-5f &&
                   positionDistance(starterLeftLeg->getWorldPosition() - starterRoot->getWorldPosition(),
                                    Vector3(-0.5f, -2.0f, 0.0f)) < 1.0e-5f &&
                   positionDistance(starterRightLeg->getWorldPosition() - starterRoot->getWorldPosition(),
                                    Vector3(0.5f, -2.0f, 0.0f)) < 1.0e-5f &&
                   near(starterHumanoid->getHipHeight(), 3.0f) &&
                   !rootGyro->getAxisSettings(GyroAxis::Y).Enabled &&
                   !yawForce->Enabled && yawForce->Torque && yawForce->MaintainVelocity &&
                   near(yawForce->AxisMask.x, 0.0f) && near(yawForce->AxisMask.y, 1.0f) &&
                   near(yawForce->AxisMask.z, 0.0f),
               "default R6 matches the authored triangle bind pose and default HipHeight");
        expect(rootJoint && neck && starterLeftShoulderMotor && starterRightShoulderMotor &&
                   starterLeftHipMotor && starterRightHipMotor &&
                   positionDistance(rootJoint->C0.Position, Vector3()) < 1.0e-5f &&
                   positionDistance(rootJoint->C1.Position, Vector3()) < 1.0e-5f &&
                   positionDistance(neck->C0.Position, Vector3(0.0f, 1.5f, 0.0f)) < 1.0e-5f &&
                   positionDistance(neck->C1.Position, Vector3()) < 1.0e-5f &&
                   positionDistance(starterLeftShoulderMotor->C0.Position, Vector3(-1.5f, 0.5f, 0.0f)) < 1.0e-5f &&
                   positionDistance(starterRightShoulderMotor->C0.Position, Vector3(1.5f, 0.5f, 0.0f)) < 1.0e-5f &&
                   positionDistance(starterLeftShoulderMotor->C1.Position, Vector3(0.0f, 0.5f, 0.0f)) < 1.0e-5f &&
                   positionDistance(starterRightShoulderMotor->C1.Position, Vector3(0.0f, 0.5f, 0.0f)) < 1.0e-5f &&
                   positionDistance(starterLeftHipMotor->C0.Position, Vector3(-0.5f, -1.0f, 0.0f)) < 1.0e-5f &&
                   positionDistance(starterRightHipMotor->C0.Position, Vector3(0.5f, -1.0f, 0.0f)) < 1.0e-5f &&
                   positionDistance(starterLeftHipMotor->C1.Position, Vector3(0.0f, 1.0f, 0.0f)) < 1.0e-5f &&
                   positionDistance(starterRightHipMotor->C1.Position, Vector3(0.0f, 1.0f, 0.0f)) < 1.0e-5f,
               "default R6 Motor6D frames match the authored triangle rig");
        if (starterRoot && starterTorso && rootJoint) {
            const CFrame bound = CharacterRig::applyMotor6D(
                starterRoot->getWorldCFrame(), rootJoint->C0,
                rootJoint->Transform, rootJoint->C1);
            expect(near(starterTorso->getWorldPosition().y -
                            starterRoot->getWorldPosition().y, 0.0f) &&
                       near(rootJoint->C0.Position.y, 0.0f) &&
                       near(bound.Position.x, starterTorso->getWorldPosition().x) &&
                       near(bound.Position.y, starterTorso->getWorldPosition().y) &&
                       near(bound.Position.z, starterTorso->getWorldPosition().z),
                   "default Root/Torso bind preserves the authored pose and Motor6D world pose");
        }
        auto model = User::buildCharacterModel(system.get(), "ClipInjectionCharacter");
        std::shared_ptr<Humanoid> humanoid;
        if (model) {
            auto humanoidNode = model->getChildren().find("Humanoid");
            if (humanoidNode != model->getChildren().end())
                humanoid = std::dynamic_pointer_cast<Humanoid>(humanoidNode->second);
        }
        auto clonedWalk = humanoid ? humanoid->getWalkAnimation() : nullptr;
        auto clonedJump = humanoid ? humanoid->getJumpAnimation() : nullptr;
        auto clonedEquip = humanoid ? humanoid->getEquipAnimation() : nullptr;
        expect(humanoid && clonedWalk && clonedWalk->Parent.lock().get() == model.get() &&
               clonedWalk.get() != starterWalk.get() && clonedWalk->getClip() &&
               clonedWalk->getClip()->name == "InjectedWalk",
               "StarterCharacter Animation reference is remapped into generated User Humanoid");
        expect(clonedJump && clonedEquip &&
                   clonedJump->Parent.lock().get() == model.get() &&
                   clonedEquip->Parent.lock().get() == model.get() &&
                   clonedJump.get() != starterJump.get() &&
                   clonedEquip.get() != starterEquip.get(),
               "Walk, Jump, and Equip references all remap to PlayerCharacter clones");
        if (humanoid) {
            humanoid->resolveParts(model.get());
            const auto sameCFrame = [&](const CFrame& a, const CFrame& b) {
                return near(a.Position.x, b.Position.x) && near(a.Position.y, b.Position.y) &&
                       near(a.Position.z, b.Position.z) && near(a.Rotation.x, b.Rotation.x) &&
                       near(a.Rotation.y, b.Rotation.y) && near(a.Rotation.z, b.Rotation.z) &&
                       near(a.Rotation.w, b.Rotation.w);
            };
            auto rootPart = humanoid->getRootPart();
            auto leftShoulder = std::dynamic_pointer_cast<Motor6D>(model->getChildren().at("LeftShoulder"));
            auto rightShoulder = std::dynamic_pointer_cast<Motor6D>(model->getChildren().at("RightShoulder"));
            auto leftHip = std::dynamic_pointer_cast<Motor6D>(model->getChildren().at("LeftHip"));
            const auto* shoulderBinding = CharacterRig::findR6Joint("LeftShoulder");
            const auto* hipBinding = CharacterRig::findR6Joint("LeftHip");
            humanoid->setIsGroundedForReplication(true);
            humanoid->setWalkCycle(0.0f);
            humanoid->applyBodyAnimation(true, false);
            auto toolLeft = humanoid->getLeftArmPart();
            expect(rootPart && shoulderBinding && toolLeft && leftShoulder && sameCFrame(
                       leftShoulder->Transform,
                       CFrame::fromAxisAngle(Vector3(1, 0, 0), 90.0f)),
                   "tool left-arm pose updates the R6 shoulder Motor6D");
            humanoid->setSeatedForReplication(true);
            humanoid->applyBodyAnimation(false, false);
            auto seatedLeft = humanoid->getLeftArmPart();
            auto seatedLeg = humanoid->getLeftLegPart();
            expect(rootPart && shoulderBinding && hipBinding && seatedLeft && seatedLeg &&
                   leftShoulder && leftHip && sameCFrame(leftShoulder->Transform,
                       CFrame::fromAxisAngle(Vector3(1, 0, 0), 10.0f)) &&
                   sameCFrame(leftHip->Transform,
                       CFrame::fromAxisAngle(Vector3(1, 0, 0), 90.0f)),
                   "seated arm and leg poses update the R6 Motor6Ds");
            humanoid->setSeatedForReplication(false);
            humanoid->setWalkCycle(0.0f);
            humanoid->applyBodyAnimation(false, false);
            auto neutralLeft = humanoid->getLeftArmPart();
            auto neutralLeftCFrame = leftShoulder ? leftShoulder->Transform : CFrame();
            auto neutralLeg = humanoid->getLeftLegPart();
            auto neutralLegCFrame = leftHip ? leftHip->Transform : CFrame();
            humanoid->setWalkCycle(0.25f);
            humanoid->applyBodyAnimation(false, false);
            auto left = humanoid->getLeftArmPart();
            auto right = humanoid->getRightArmPart();
            expect(left && right && leftShoulder && rightShoulder &&
                       leftShoulder->Transform.Rotation.x *
                       rightShoulder->Transform.Rotation.x < -1e-4f,
                   "injected walk produces opposite left/right arm poses");
            const auto animatedLeftCFrame = leftShoulder ? leftShoulder->Transform : CFrame();
            const auto animatedLegCFrame = leftHip ? leftHip->Transform : CFrame();
            humanoid->setWalkCycle(0.0f);
            humanoid->applyBodyAnimation(false, false);
            const auto returnedLeftCFrame = leftShoulder ? leftShoulder->Transform : CFrame();
            const auto returnedLegCFrame = leftHip ? leftHip->Transform : CFrame();
            expect(!near(animatedLeftCFrame.Rotation.x, neutralLeftCFrame.Rotation.x, 1e-3f) &&
                   near(returnedLeftCFrame.Rotation.x, neutralLeftCFrame.Rotation.x, 1e-3f) &&
                   !near(animatedLegCFrame.Rotation.x, neutralLegCFrame.Rotation.x, 1e-3f) &&
                   near(returnedLegCFrame.Rotation.x, neutralLegCFrame.Rotation.x, 1e-3f) &&
                   near(returnedLeftCFrame.Position.x, neutralLeftCFrame.Position.x) &&
                   near(returnedLeftCFrame.Position.y, neutralLeftCFrame.Position.y) &&
                   near(returnedLeftCFrame.Position.z, neutralLeftCFrame.Position.z),
                   "grounded walk returns the shoulder to its neutral binding pose");
            humanoid->setIsGroundedForReplication(false);
            for (int frame = 0; frame < 15; ++frame) {
                humanoid->applyBodyAnimation(false, false, 1.0f / 60.0f);
            }
            const float jumpShoulderX = leftShoulder
                ? leftShoulder->Transform.Rotation.x : 0.0f;
            expect(left && right && leftShoulder && rightShoulder &&
                       jumpShoulderX > 0.99f &&
                       std::abs(leftShoulder->Transform.Rotation.x -
                                rightShoulder->Transform.Rotation.x) < 1.0e-4f,
                   "airborne shoulder angle advances to 180 degrees identically on both sides");
            humanoid->setIsGroundedForReplication(true);
            const float landingStartX = leftShoulder
                ? leftShoulder->Transform.Rotation.x : 0.0f;
            humanoid->applyBodyAnimation(false, false, 1.0f / 60.0f);
            const float landingStepX = leftShoulder
                ? leftShoulder->Transform.Rotation.x : 0.0f;
            for (int frame = 0; frame < 14; ++frame) {
                humanoid->applyBodyAnimation(false, false, 1.0f / 60.0f);
            }
            expect(landingStartX > landingStepX &&
                       std::abs(leftShoulder->Transform.Rotation.x) < 1.0e-4f &&
                       std::abs(rightShoulder->Transform.Rotation.x) < 1.0e-4f,
                   "landing shoulder angle returns toward zero in the negative direction");
            auto custom = std::make_shared<Animation>();
            custom->Length = 1.0f;
            custom->Speed = 1.0f;
            custom->Looped = true;
            auto customClip = std::make_shared<AnimationClip>();
            customClip->name = "CustomShoulder55";
            customClip->length = 1.0f;
            customClip->speed = 1.0f;
            customClip->looped = true;
            customClip->addKey("LeftShoulder", 0.0f,
                               CFrame::fromAxisAngle(Vector3(1, 0, 0), 55.0f));
            customClip->addKey("LeftShoulder", 1.0f,
                               CFrame::fromAxisAngle(Vector3(1, 0, 0), 55.0f));
            custom->setClip(customClip);
            humanoid->playAnimation(custom);
            humanoid->updateAnimation(0.1f);
            auto customLeft = humanoid->getLeftArmPart();
            expect(rootPart && shoulderBinding && customLeft && leftShoulder && sameCFrame(
                       leftShoulder->Transform,
                       CFrame::fromAxisAngle(Vector3(1, 0, 0), 55.0f)),
                   "custom joint_delta Animation overrides the shoulder Motor6D transform");
            humanoid->stopAnimation();
        }
    }

    {
        auto system = std::make_shared<System>();
        auto starter = std::make_shared<StarterCharacter>();
        CharacterRig::buildDefaultRigParts(starter);
        auto starterHumanoid = std::dynamic_pointer_cast<Humanoid>(starter->getChildren().at("Humanoid"));
        if (starterHumanoid) starterHumanoid->setWalkAnimationPath("MissingCustomWalk");
        system->addChild(starter);
        auto model = User::buildCharacterModel(system.get(), "UnresolvedWalkCharacter");
        std::shared_ptr<Humanoid> humanoid;
        if (model) {
            auto humanoidNode = model->getChildren().find("Humanoid");
            if (humanoidNode != model->getChildren().end())
                humanoid = std::dynamic_pointer_cast<Humanoid>(humanoidNode->second);
        }
        expect(humanoid && !humanoid->getWalkAnimation() &&
               humanoid->getWalkAnimationPath() == "MissingCustomWalk",
               "non-empty unresolved WalkAnimation path is preserved without runtime reference replacement");
    }

    {
        const auto clipScenePath = tempRoot / "clip_scene.yaml";
        const auto clipSceneRoundTripPath = tempRoot / "clip_scene_roundtrip.yaml";
        auto clipRoot = std::make_shared<Workspace>();
        auto clipAnimation = std::make_shared<Animation>();
        clipAnimation->Name = "JointDeltaAnimation";
        clipAnimation->setProperty("Length", YAML::Load("1.0"));
        clipAnimation->setProperty("Space", YAML::Load("joint_delta"));
        clipAnimation->setProperty("Rig", YAML::Load("R6"));
        clipAnimation->setProperty("Tracks", YAML::Load(
            "- PartName: LeftShoulder\n"
            "  Keyframes:\n"
            "    - Time: 0.0\n"
            "      Position: [0, 0, 0]\n"
            "      Rotation: [0, 0, 0, 1]\n"
            "      Easing: 0\n"));
        clipRoot->addChild(clipAnimation);
        SceneLoader::saveScene(clipRoot.get(), clipScenePath.string());
        auto loadedClipScene = SceneLoader::loadScene(clipScenePath.string());
        auto loadedAnimationNode = loadedClipScene ? loadedClipScene->getChild("JointDeltaAnimation") : nullptr;
        auto loadedAnimation = loadedAnimationNode
            ? std::dynamic_pointer_cast<Animation>(loadedAnimationNode->shared_from_this()) : nullptr;
        expect(loadedAnimation && loadedAnimation->getClip() &&
               loadedAnimation->getClip()->space == "joint_delta" &&
               loadedAnimation->getClip()->tracks.size() == 1,
               "joint_delta Animation clip survives Scene save/load");
        if (loadedAnimation && loadedAnimation->getClip()) {
            expect(loadedAnimation->getClip()->tracks.front().targetName == "LeftShoulder" &&
                   loadedAnimation->getClip()->tracks.front().keyframes.size() == 1,
                   "Scene round-trip preserves joint_delta track and keyframe");
            SceneLoader::saveScene(loadedClipScene.get(), clipSceneRoundTripPath.string());
            auto secondClipScene = SceneLoader::loadScene(clipSceneRoundTripPath.string());
            auto secondNode = secondClipScene ? secondClipScene->getChild("JointDeltaAnimation") : nullptr;
            auto secondAnimation = secondNode
                ? std::dynamic_pointer_cast<Animation>(secondNode->shared_from_this()) : nullptr;
            expect(secondAnimation && secondAnimation->getClip() &&
                   secondAnimation->getClip()->space == "joint_delta",
                   "joint_delta clip survives a second Scene round-trip");
        }
    }

    {
        const auto validAnim = tempRoot / "animations" / "walk.rcanim";
        std::filesystem::create_directories(validAnim.parent_path());
        expect(AnimationClipIO::save(validAnim.string(), builtin), "project walk clip is written");
        Animation project;
        project.ContentPath = validAnim.string();
        expect(project.loadContent() && project.resolveR6WalkClip().name == "R6Walk",
               "valid project walk Animation is selected");
        std::filesystem::remove(validAnim);
        Animation missing;
        missing.ContentPath = validAnim.string();
        expect(!missing.loadContent() && missing.resolveR6WalkClip().tracks.size() == builtin.tracks.size() &&
               missing.ContentPath == validAnim.string() && missing.isUsingBuiltInFallback(),
               "missing project walk Animation keeps its reference and falls back at runtime");
        std::filesystem::create_directories(validAnim.parent_path());
        std::ofstream out(validAnim); out << "recubin:\n  type: scene\n  version: 0\n"; out.close();
        Animation invalid;
        invalid.ContentPath = validAnim.string();
        expect(!invalid.loadContent() && invalid.resolveR6WalkClip().tracks.size() == builtin.tracks.size() &&
               invalid.getLoadStatus() == AnimationClipLoadStatus::TypeMismatch,
               "invalid project walk Animation preserves failure and falls back at runtime");
    }

    {
        const auto customPath = tempRoot / "assets" / "anims" / "my_walk.rcanim";
        std::filesystem::create_directories(customPath.parent_path());
        AnimationClip customClip = builtin;
        customClip.name = "MyWalk";
        expect(AnimationClipIO::save(customPath.string(), customClip),
               "custom Walk asset is written");

        auto makeStarterWithWalk = [&](const std::string& name,
                                       const std::string& contentPath) {
            auto system = std::make_shared<System>();
            auto starter = std::make_shared<StarterCharacter>();
            CharacterRig::buildDefaultRigParts(starter);
            system->addChild(starter);
            auto humanoid = std::dynamic_pointer_cast<Humanoid>(
                starter->getChildren().at("Humanoid"));
            auto animation = std::make_shared<Animation>();
            animation->Name = name;
            animation->ContentPath = contentPath;
            animation->loadContent();
            starter->addChild(animation);
            humanoid->setWalkAnimation(animation);
            return system;
        };

        auto customSystem = makeStarterWithWalk("MyCustomWalk", customPath.string());
        auto customModel = User::buildCharacterModel(customSystem.get(), "CustomCharacter");
        auto customHumanoid = customModel
            ? std::dynamic_pointer_cast<Humanoid>(customModel->getChildren().at("Humanoid")) : nullptr;
        auto clonedCustom = customHumanoid ? customHumanoid->getWalkAnimation() : nullptr;
        expect(clonedCustom && clonedCustom->Name == "MyCustomWalk" &&
                   clonedCustom->ContentPath == customPath.string() &&
                   clonedCustom->resolveR6WalkClip().name == "MyWalk" &&
                   !clonedCustom->isUsingBuiltInFallback(),
               "valid custom Walk remains the preferred PlayerCharacter reference");

        const auto missingPath = tempRoot / "assets" / "anims" / "missing_walk.rcanim";
        auto missingSystem = makeStarterWithWalk("MissingCustomWalk", missingPath.string());
        auto missingModel = User::buildCharacterModel(missingSystem.get(), "MissingCharacter");
        auto missingHumanoid = missingModel
            ? std::dynamic_pointer_cast<Humanoid>(missingModel->getChildren().at("Humanoid")) : nullptr;
        auto clonedMissing = missingHumanoid ? missingHumanoid->getWalkAnimation() : nullptr;
        expect(clonedMissing && clonedMissing->Name == "MissingCustomWalk" &&
                   clonedMissing->ContentPath == missingPath.string() &&
                   clonedMissing->resolveR6WalkClip().name == "R6Walk" &&
                   clonedMissing->isUsingBuiltInFallback(),
               "missing custom Walk keeps its Animation and ContentPath during runtime fallback");

        const auto brokenPath = tempRoot / "assets" / "anims" / "broken_walk.rcanim";
        std::ofstream brokenFile(brokenPath);
        brokenFile << "recubin:\n  type: scene\n  version: 0\n";
        brokenFile.close();
        auto brokenSystem = makeStarterWithWalk("BrokenCustomWalk", brokenPath.string());
        auto brokenModel = User::buildCharacterModel(brokenSystem.get(), "BrokenCharacter");
        auto brokenHumanoid = brokenModel
            ? std::dynamic_pointer_cast<Humanoid>(brokenModel->getChildren().at("Humanoid")) : nullptr;
        auto clonedBroken = brokenHumanoid ? brokenHumanoid->getWalkAnimation() : nullptr;
        expect(clonedBroken && clonedBroken->Name == "BrokenCustomWalk" &&
                   clonedBroken->ContentPath == brokenPath.string() &&
                   clonedBroken->resolveR6WalkClip().name == "R6Walk" &&
                   clonedBroken->getLoadStatus() == AnimationClipLoadStatus::TypeMismatch &&
                   clonedBroken->isUsingBuiltInFallback(),
               "broken custom Walk keeps its Animation and ContentPath during runtime fallback");

        auto legacySystem = std::make_shared<System>();
        auto legacyStarter = std::make_shared<StarterCharacter>();
        CharacterRig::buildDefaultRigParts(legacyStarter);
        legacySystem->addChild(legacyStarter);
        auto legacyHumanoid = std::dynamic_pointer_cast<Humanoid>(
            legacyStarter->getChildren().at("Humanoid"));
        legacyHumanoid->setWalkAnimation(nullptr);
        legacyStarter->removeChild("R6Walk");
        auto legacyModel = User::buildCharacterModel(legacySystem.get(), "LegacyCharacter");
        auto runtimeHumanoid = legacyModel
            ? std::dynamic_pointer_cast<Humanoid>(legacyModel->getChildren().at("Humanoid")) : nullptr;
        auto runtimeWalk = runtimeHumanoid ? runtimeHumanoid->getWalkAnimation() : nullptr;
        expect(!legacyStarter->getChild("R6Walk") && runtimeWalk &&
                   runtimeWalk->Parent.lock().get() == legacyModel.get() &&
                   runtimeWalk->getSource() == AnimationSource::BuiltIn,
               "unbound legacy character receives a visible runtime-only built-in Walk");
    }

    {
        const auto referenceScenePath = tempRoot / "animation_reference_scene.yaml";
        auto referenceRoot = std::make_shared<Workspace>();
        auto character = std::make_shared<Model>();
        character->Name = "Character";
        auto humanoid = std::make_shared<Humanoid>();
        humanoid->Name = "Humanoid";
        auto walk = std::make_shared<Animation>();
        walk->Name = "MyWalk";
        walk->ContentPath = "assets/anims/my_walk.rcanim";
        character->addChild(humanoid);
        character->addChild(walk);
        humanoid->setWalkAnimation(walk);
        referenceRoot->addChild(character);
        expect(SceneLoader::saveSceneResult(referenceRoot.get(), referenceScenePath.string()),
               "Scene with a Humanoid Animation reference saves");
        auto loadedReferenceRoot = SceneLoader::loadScene(referenceScenePath.string());
        auto loadedCharacter = loadedReferenceRoot
            ? loadedReferenceRoot->getChild("Character") : nullptr;
        auto loadedHumanoid = loadedCharacter
            ? dynamic_cast<Humanoid*>(loadedCharacter->getChild("Humanoid")) : nullptr;
        auto loadedWalk = loadedHumanoid ? loadedHumanoid->getWalkAnimation() : nullptr;
        expect(loadedWalk && loadedWalk->Name == "MyWalk" &&
                   loadedWalk->ContentPath == "assets/anims/my_walk.rcanim" &&
                   loadedWalk->Parent.lock().get() == loadedCharacter,
               "Humanoid Animation reference and ContentPath survive Scene round-trip");
    }

    {
        std::ofstream out(scenePath);
        out << "Root:\n"
                "  ClassName: System\n"
                "  Name: System\n"
                "  Children:\n"
                "    - ClassName: Workspace\n"
                "      Name: Workspace\n";
        out.close();
        auto old = SceneLoader::loadSceneResult(scenePath.string());
        expect(old && old.metadata.version == 0 &&
                   old.metadata.characterAnimationBindingsVersion == 0 &&
                   old.metadata.legacyDefaultR6AnimationDecision.empty(),
               "headerless scene loads as implicit version zero");

        const auto legacyHeaderPath = tempRoot / "legacy_header_scene.yaml";
        out.open(legacyHeaderPath);
        out << "recubin:\n  type: scene\n  version: 0\n"
               "  migrations:\n    default_r6_animations:\n      version: 1\n      decision: generated\n"
               "  animations:\n    r6_walk:\n      ContentPath: animations/walk.rcanim\n"
               "Root:\n  ClassName: System\n  Name: System\n  Children: []\n";
        out.close();
        auto legacyHeader = SceneLoader::loadSceneResult(legacyHeaderPath.string());
        expect(legacyHeader &&
                   legacyHeader.metadata.legacyDefaultR6AnimationDecision == "generated" &&
                   legacyHeader.metadata.legacyWalkContentPath == "animations/walk.rcanim",
               "retired R6 generation header remains readable as compatibility metadata");
        old.metadata.characterAnimationBindingsVersion = 1;
        expect(SceneLoader::saveSceneResult(old.root.get(), sceneRoundTripPath.string(), old.metadata),
               "scene metadata saves with character binding migration version");
        const std::string savedText = FileLoader::readText(sceneRoundTripPath.string());
        expect(savedText.find("character_animation_bindings") != std::string::npos &&
                   savedText.find("default_r6_animations") == std::string::npos &&
                   savedText.find("r6_walk") == std::string::npos,
               "new Scene saves emit only the character binding migration header");
        auto saved = SceneLoader::loadSceneResult(sceneRoundTripPath.string());
        expect(saved && saved.metadata.characterAnimationBindingsVersion == 1 &&
                   saved.metadata.legacyDefaultR6AnimationDecision.empty() &&
                   saved.metadata.legacyWalkContentPath.empty(),
               "character binding migration metadata round-trips without retired fields");
        const auto wrongScene = tempRoot / "wrong_scene.yaml";
        out.open(wrongScene); out << "recubin:\n  type: animation\n  version: 1\nRoot: {}\n"; out.close();
        expect(SceneLoader::loadSceneResult(wrongScene.string()).status == SceneLoader::LoadStatus::InvalidType,
               "scene loader rejects a mismatched document type");
        const auto newerScene = tempRoot / "newer_scene.yaml";
        out.open(newerScene); out << "recubin:\n  type: scene\n  version: 1\nRoot: {}\n"; out.close();
        expect(SceneLoader::loadSceneResult(newerScene.string()).status == SceneLoader::LoadStatus::UnsupportedVersion,
               "scene loader rejects a newer scene version");
    }

    {
        const auto makeR6System = [](bool withWalk) {
            auto system = std::make_shared<System>();
            auto starter = std::make_shared<StarterCharacter>();
            CharacterRig::buildDefaultRigParts(starter);
            system->addChild(starter);
            if (!withWalk) {
                auto humanoid = std::dynamic_pointer_cast<Humanoid>(
                    starter->getChildren().at("Humanoid"));
                humanoid->setWalkAnimation(nullptr);
                starter->removeChild("R6Walk");
            }
            return system;
        };
        const auto migrationScenePath = (tempRoot / "migration_scene.yaml").string();

        auto insertionSystem = makeR6System(false);
        SceneLoader::SceneDocumentMetadata insertionMetadata;
        auto insertionResult = EditorManager::migrateCharacterAnimationBindings(
            insertionSystem.get(), migrationScenePath, insertionMetadata);
        auto insertionStarter = insertionSystem->getChild("StarterCharacter");
        auto insertionHumanoid = insertionStarter
            ? dynamic_cast<Humanoid*>(insertionStarter->getChild("Humanoid")) : nullptr;
        auto insertedWalk = insertionHumanoid ? insertionHumanoid->getWalkAnimation() : nullptr;
        expect(insertionResult == EditorManager::CharacterAnimationMigrationResult::Inserted &&
                   insertionMetadata.characterAnimationBindingsVersion == 1 &&
                   insertedWalk && insertedWalk->ContentPath.empty() &&
                   insertedWalk->getSource() == AnimationSource::BuiltIn,
               "unmigrated empty R6 Walk binding is filled once with the built-in clip");

        insertionHumanoid->setWalkAnimation(nullptr);
        insertionStarter->removeChild(insertedWalk->Name);
        auto repeatedResult = EditorManager::migrateCharacterAnimationBindings(
            insertionSystem.get(), migrationScenePath, insertionMetadata);
        expect(repeatedResult == EditorManager::CharacterAnimationMigrationResult::AlreadyMigrated &&
                   !insertionHumanoid->getWalkAnimation() &&
                   insertionHumanoid->getWalkAnimationPath().empty(),
               "migration marker prevents reinsertion after a user removes the standard binding");

        auto unresolvedSystem = makeR6System(false);
        auto unresolvedStarter = unresolvedSystem->getChild("StarterCharacter");
        auto unresolvedHumanoid = dynamic_cast<Humanoid*>(
            unresolvedStarter->getChild("Humanoid"));
        unresolvedHumanoid->setWalkAnimationPath("MissingCustomWalk");
        SceneLoader::SceneDocumentMetadata unresolvedMetadata;
        auto unresolvedResult = EditorManager::migrateCharacterAnimationBindings(
            unresolvedSystem.get(), migrationScenePath, unresolvedMetadata);
        expect(unresolvedResult == EditorManager::CharacterAnimationMigrationResult::RecordedOnly &&
                   unresolvedMetadata.characterAnimationBindingsVersion == 1 &&
                   unresolvedHumanoid->getWalkAnimationPath() == "MissingCustomWalk" &&
                   !unresolvedHumanoid->getWalkAnimation(),
               "migration preserves a non-empty unresolved custom Animation reference");

        auto legacyPathSystem = makeR6System(false);
        SceneLoader::SceneDocumentMetadata legacyPathMetadata;
        legacyPathMetadata.legacyWalkContentPath = "animations/walk.rcanim";
        const auto legacyAssetPath = tempRoot / "animations" / "walk.rcanim";
        std::filesystem::create_directories(legacyAssetPath.parent_path());
        expect(AnimationClipIO::save(legacyAssetPath.string(), builtin),
               "legacy scene-relative Walk asset is written");
        auto legacyPathResult = EditorManager::migrateCharacterAnimationBindings(
            legacyPathSystem.get(), migrationScenePath, legacyPathMetadata);
        auto legacyPathStarter = legacyPathSystem->getChild("StarterCharacter");
        auto legacyPathHumanoid = dynamic_cast<Humanoid*>(
            legacyPathStarter->getChild("Humanoid"));
        auto migratedLegacyWalk = legacyPathHumanoid->getWalkAnimation();
        const auto expectedLegacyPath = std::filesystem::absolute(legacyAssetPath).lexically_normal().string();
        expect(legacyPathResult == EditorManager::CharacterAnimationMigrationResult::Inserted &&
                   migratedLegacyWalk &&
                   std::filesystem::path(migratedLegacyWalk->ContentPath).lexically_normal() ==
                       std::filesystem::path(expectedLegacyPath),
               "legacy scene-relative Walk path is resolved before insertion");

        auto untitledSystem = makeR6System(false);
        SceneLoader::SceneDocumentMetadata untitledMetadata;
        expect(EditorManager::migrateCharacterAnimationBindings(
                   untitledSystem.get(), {}, untitledMetadata) ==
                   EditorManager::CharacterAnimationMigrationResult::NotApplicable &&
                   untitledMetadata.characterAnimationBindingsVersion == 0,
               "untitled Scene is not changed by animation migration");

        auto nonR6System = std::make_shared<System>();
        auto nonR6Starter = std::make_shared<StarterCharacter>();
        nonR6Starter->addChild(std::make_shared<Humanoid>());
        nonR6System->addChild(nonR6Starter);
        SceneLoader::SceneDocumentMetadata nonR6Metadata;
        expect(EditorManager::migrateCharacterAnimationBindings(
                   nonR6System.get(), migrationScenePath, nonR6Metadata) ==
                   EditorManager::CharacterAnimationMigrationResult::NotApplicable &&
                   nonR6Metadata.characterAnimationBindingsVersion == 0,
               "non-R6 StarterCharacter is not changed by animation migration");

        expect(EditorManager::restoreDefaultR6Bindings(insertionSystem.get()) &&
                   insertionHumanoid->getWalkAnimation() &&
                   insertionHumanoid->getWalkAnimation()->ContentPath.empty() &&
                   insertionHumanoid->getWalkAnimation()->getSource() == AnimationSource::BuiltIn,
               "explicit Restore Default Animations can reset a migrated empty binding");
    }

    std::error_code ignored;
    std::filesystem::remove_all(tempRoot, ignored);
    std::cout << "[AnimationClip] failures=" << failures
              << " result=" << (failures == 0 ? "PASS" : "FAIL") << '\n';
    return failures == 0 ? 0 : 1;
}

int runCharacterCubeContactRegression(bool adjacentCubes) {
    auto findFirst = [](auto&& self, Instance* root, const std::string& className) -> Instance* {
        if (!root) return nullptr;
        if (root->getClassName() == className) return root;
        for (const auto& [_, child] : root->children) {
            if (Instance* found = self(self, child.get(), className)) return found;
        }
        return nullptr;
    };
    const std::filesystem::path scenePath = "assets/scenes/test_scene.yaml";
    auto backend = std::make_unique<FrameRateTestInputBackend>();
    auto* input = backend.get();
    auto user = std::make_shared<User>(std::move(backend));
    auto sceneSystem = std::make_shared<System>();
    SceneLoader::LoadContext context;
    context.registerMergeInstance("System", sceneSystem);
    context.registerMergeInstance("User", user);
    auto loaded = SceneLoader::loadSceneResult(scenePath.string(), context);
    if (!loaded) {
        std::cout << "[CharacterCubeFlingProbe] load failed: " << loaded.message << '\n';
        return 1;
    }
    auto system = std::dynamic_pointer_cast<System>(loaded.root);
    Instance* workspaceNode = system ? findFirst(findFirst, system.get(), "Workspace") : nullptr;
    auto workspace = workspaceNode ? std::dynamic_pointer_cast<Workspace>(workspaceNode->shared_from_this()) : nullptr;
    if (!system || !workspace) {
        std::cout << "[CharacterCubeFlingProbe] missing System/Workspace\n";
        return 1;
    }
    workspace->initPhysics();
    Physics* physics = workspace->getPhysicsEngine();
    auto floor = std::make_shared<Cube>(Vector3(10000, -0.5f, 0), Vector3(100, 1, 100));
    floor->Name = "FlingProbeFloor";
    floor->Anchored = true;
    workspace->addChild(floor);
    user->spawnCharacter(system.get(), workspace.get(), Vector3(10000, 3, 0));
    user->setControlMode(User::ControlMode::Character);
    if (!user->character) {
        std::cout << "[CharacterCubeFlingProbe] character spawn failed\n";
        return 1;
    }
    if (user->character->Parent.expired()) workspace->addChild(user->character);
    auto cube = std::make_shared<Cube>(Vector3(3.0f, 2.0f, 0.0f), Vector3(1, 1, 1));
    cube->Name = "FlingProbeCube";
    cube->Anchored = false;
    cube->CanCollide = true;
    workspace->addChild(cube);
    constexpr float dt = 1.0f / 60.0f;
    float maxCubeLinear = 0.0f, maxCubeAngular = 0.0f;
    float maxRootLinear = 0.0f, maxRootAngular = 0.0f;
    auto root = user->humanoid ? user->humanoid->getRootPart() : nullptr;
    float maxLimbLinear = 0.0f;
    bool finiteMotion = true;
    cube->teleportTo(Vector3(10000, 0.5f, -4));
    std::shared_ptr<Cube> secondCube;
    if (adjacentCubes) {
        secondCube = std::make_shared<Cube>(Vector3(10001.1f, 0.5f, -4), Vector3(1, 1, 1));
        secondCube->Name = "FlingProbeAdjacentCube";
        secondCube->CanCollide = true;
        workspace->addChild(secondCube);
    }
    bool walking = false;
    bool sampledDynamicSupport = false;
    float minimumRootHeight = std::numeric_limits<float>::max();
    float minimumTorsoUpY = 1.0f;
    const auto torso = user->humanoid->getTorsoPart();
    int probeContacts = 0;
    auto previousContactCallback = Physics::s_contactCallback;
    Physics::s_contactCallback = [&](BaseCube* first, BaseCube* second) {
        if (first == cube.get() || second == cube.get()) {
            ++probeContacts;
        }
    };
    auto frame = [&]() {
        physics->update(*workspace, dt);
        user->processInput(physics, dt, true, true, true, false);
        Humanoid::updateAll(workspace->getRenderHumanoids(), dt, physics);
        for (const auto& body : CharacterRig::collectR6Bodies(user->character.get())) {
            maxLimbLinear = std::max(maxLimbLinear, physics->getLinearVelocity(*body).length());
        }
        const Vector3 cv = physics->getLinearVelocity(*cube);
        const Vector3 ca = physics->getAngularVelocity(*cube);
        finiteMotion = finiteMotion && std::isfinite(cv.length()) && std::isfinite(ca.length());
        maxCubeLinear = std::max(maxCubeLinear, cv.length());
        maxCubeAngular = std::max(maxCubeAngular, ca.length());
        if (root) {
            maxRootLinear = std::max(maxRootLinear, physics->getLinearVelocity(*root).length());
            maxRootAngular = std::max(maxRootAngular, physics->getAngularVelocity(*root).length());
            if (walking) {
                minimumRootHeight = std::min(minimumRootHeight, root->getWorldPosition().y);
                if (torso) minimumTorsoUpY = std::min(minimumTorsoUpY, torso->getWorldCFrame().Rotation.getUp().y);
                ShapeCastHit supportHit;
                const CFrame rootFrame = physics->getMemberWorldCFrame(*root);
                const CFrame probeFrame(rootFrame.pointToWorld(Vector3(0, 0.05f, 0)), rootFrame.Rotation);
                if (physics->shapeCastBox(probeFrame, Vector3(root->Size.x, 0.1f, root->Size.z),
                        Vector3(0, -1, 0), user->humanoid->getHipHeight() + 3.0f,
                        supportHit, user->character.get(), 0.5f)) {
                    sampledDynamicSupport = sampledDynamicSupport || supportHit.instance == cube.get() ||
                        (secondCube && supportHit.instance == secondCube.get());
                }
            }
        }
    };
    for (int i = 0; i < 120; ++i) frame();
    walking = true;
    input->pressedKeys.insert(KeyCode::W);
    for (int i = 0; i < 120; ++i) frame();
    const float straightProgress = -root->getWorldPosition().z;
    input->pressedKeys.insert(KeyCode::Right);
    for (int i = 0; i < 120; ++i) frame();
    std::cout << "[CharacterCubeFlingProbe] cubeLinearMax=" << maxCubeLinear
              << " cubeAngularMax=" << maxCubeAngular
              << " rootLinearMax=" << maxRootLinear
              << " rootAngularMax=" << maxRootAngular << " limbLinearMax=" << maxLimbLinear
              << " cubePosition=" << cube->getWorldPosition().x << ','
              << cube->getWorldPosition().y << ',' << cube->getWorldPosition().z
              << " contacts=" << probeContacts << " mass=" << physics->getBodyMass(*cube).value_or(-1)
              << " ticks=" << physics->getSimulationTick() << '\n';
    std::cout << "[CharacterCubeFlingProbe] adjacent=" << adjacentCubes
              << " minRootHeight=" << minimumRootHeight << " minTorsoUpY=" << minimumTorsoUpY
              << " straightProgress=" << straightProgress << '\n';
    Physics::s_contactCallback = previousContactCallback;
    int failures = 0;
    auto expect = [&](bool condition, const char* message) {
        std::cout << "[CharacterCubeFlingProbe] " << (condition ? "PASS: " : "FAIL: ") << message << '\n';
        if (!condition) ++failures;
    };
    expect(sampledDynamicSupport, "the walking character samples the dynamic cubes as support");
    expect(finiteMotion, "contact velocities remain finite");
    expect(maxCubeLinear <= user->humanoid->WalkSpeed * 2.0f,
           "the unconstrained cube is not launched above twice walking speed");
    expect(maxRootLinear <= user->humanoid->WalkSpeed * 2.0f,
           "the reaction does not launch the character");
    expect(physics->getSimulationTick() == 360, "six seconds advances exactly 360 fixed steps");
    expect(minimumRootHeight > 2.5f, "the character retains support height while crossing cubes");
    expect(minimumTorsoUpY > 0.8f, "the torso remains upright while crossing cubes");
    expect(straightProgress > 12.0f, "walking passes the cube instead of remaining trapped");
    const CFrame cubeFrame = physics->getMemberWorldCFrame(*cube);
    const Vector3 direction = cubeFrame.Rotation.getUp();
    const auto centerMobility = physics->getPointInverseMass(*cube, cubeFrame.Position, direction);
    const auto edgeMobility = physics->getPointInverseMass(
        *cube, cubeFrame.pointToWorld(Vector3(0.5f, 0, 0)), direction);
    const auto floorMobility = physics->getPointInverseMass(*floor, floor->getWorldPosition(), direction);
    expect(centerMobility && std::abs(*centerMobility - 1.0f) < 0.01f,
           "center mobility uses the native one-kilogram mass");
    expect(edgeMobility && std::abs(*edgeMobility - 2.5f) < 0.05f,
           "edge mobility includes rotational inertia and correct length units");
    expect(floorMobility && *floorMobility == 0.0f,
           "anchored support has zero mobility and preserves fixed-floor response");
    return failures == 0 ? 0 : 1;
}

int runCharacterCubeFlingProbe() {
    return runCharacterCubeContactRegression(false);
}

int runCharacterCubeGapRegression() {
    return runCharacterCubeContactRegression(true);
}

int runInertiaSceneProbe() {
    auto findByName = [](auto&& self, Instance* root, const std::string& name) -> Instance* {
        if (!root) return nullptr;
        if (root->Name == name) return root;
        for (const auto& [_, child] : root->children) {
            if (Instance* found = self(self, child.get(), name)) return found;
        }
        return nullptr;
    };
    auto findByClass = [](auto&& self, Instance* root, const std::string& className) -> Instance* {
        if (!root) return nullptr;
        if (root->getClassName() == className) return root;
        for (const auto& [_, child] : root->children) {
            if (Instance* found = self(self, child.get(), className)) return found;
        }
        return nullptr;
    };

    const std::filesystem::path scenePath = "assets/scenes/inertia_test.rcbn";
    auto backend = std::make_unique<FrameRateTestInputBackend>();
    auto* input = backend.get();
    auto user = std::make_shared<User>(std::move(backend));
    auto sceneSystem = std::make_shared<System>();
    SceneLoader::LoadContext context;
    context.registerMergeInstance("System", sceneSystem);
    context.registerMergeInstance("User", user);
    auto loaded = SceneLoader::loadSceneResult(scenePath.string(), context);
    if (!loaded) {
        std::cout << "[InertiaSceneProbe] load failed: " << loaded.message << '\n';
        return 1;
    }
    auto system = std::dynamic_pointer_cast<System>(loaded.root);
    Instance* workspaceNode = system ? findByClass(findByClass, system.get(), "Workspace") : nullptr;
    auto workspace = workspaceNode ? std::dynamic_pointer_cast<Workspace>(workspaceNode->shared_from_this()) : nullptr;
    if (!system || !workspace) {
        std::cout << "[InertiaSceneProbe] missing System/Workspace\n";
        return 1;
    }
    workspace->initPhysics();
    Physics* physics = workspace->getPhysicsEngine();
    if (!physics) {
        std::cout << "[InertiaSceneProbe] missing Physics\n";
        return 1;
    }
    user->spawnCharacter(system.get(), workspace.get(), Vector3(0.0f, 3.2f, 0.0f));
    user->setControlMode(User::ControlMode::Character);
    if (!user->character || !user->humanoid) {
        std::cout << "[InertiaSceneProbe] character spawn failed\n";
        return 1;
    }
    if (user->character->Parent.expired()) workspace->addChild(user->character);
    auto root = user->humanoid->getRootPart();
    if (!root) {
        std::cout << "[InertiaSceneProbe] missing Root\n";
        return 1;
    }

    const char* targetNames[] = {
        "LightCube1kg", "VeryLightCube",
        "TinyCube1", "TinyCube2", "TinyCube3", "TinyCube4",
        "LightBoard", "SteppingCube1", "SteppingCube2", "SteppingCube3"
    };
    struct CubeStats {
        std::string name;
        BaseCube* cube = nullptr;
        float maxLinear = 0.0f;
        float maxAngular = 0.0f;
    };
    std::vector<CubeStats> stats;
    for (const char* name : targetNames) {
        if (auto* cube = dynamic_cast<BaseCube*>(findByName(findByName, workspace.get(), name))) {
            stats.push_back({name, cube, 0.0f, 0.0f});
        }
    }

    constexpr float dt = 1.0f / 60.0f;
    float minRootY = std::numeric_limits<float>::max();
    float maxRootSpeed = 0.0f;
    auto stepFrames = [&](int count) {
        for (int i = 0; i < count; ++i) {
            physics->update(*workspace, dt);
            user->processInput(physics, dt, true, true, true, false);
            Humanoid::updateAll(workspace->getRenderHumanoids(), dt, physics);
            const Vector3 pos = root->getWorldPosition();
            const Vector3 vel = physics->getLinearVelocity(*root);
            minRootY = std::min(minRootY, pos.y);
            maxRootSpeed = std::max(maxRootSpeed, vel.length());
            for (auto& s : stats) {
                if (s.cube && physics->hasBody(*s.cube)) {
                    s.maxLinear = std::max(s.maxLinear, physics->getLinearVelocity(*s.cube).length());
                    s.maxAngular = std::max(s.maxAngular, physics->getAngularVelocity(*s.cube).length());
                }
            }
        }
    };

    auto teleportCharacter = [&](const Vector3& targetRootPos) {
        const Vector3 delta = targetRootPos - root->getWorldPosition();
        for (const auto& body : CharacterRig::collectR6Bodies(user->character.get())) {
            if (body && physics->hasBody(*body)) {
                body->teleportTo(body->getPosition() + delta);
                physics->setLinearVelocity(*body, Vector3());
                physics->setAngularVelocity(*body, Vector3());
            }
        }
    };

    // Settle on spawn, then walk straight through LightCube1kg, TinyCubes, SteppingCubes
    stepFrames(60);
    input->pressedKeys.insert(KeyCode::W);
    stepFrames(150);
    input->pressedKeys.clear();
    stepFrames(30);

    // Teleport over LightBoard (-8, 0.2, -16, size 6x0.4x6 -> top=0.4, so root y=3.4) and walk across it
    teleportCharacter(Vector3(-8.0f, 3.4f, -13.5f));
    stepFrames(60);
    const float boardSettleY = root->getWorldPosition().y;
    minRootY = std::numeric_limits<float>::max();
    input->pressedKeys.insert(KeyCode::W);
    stepFrames(25);
    const float boardWalkMinY = minRootY;
    const float boardWalkProgress = -13.5f - root->getWorldPosition().z;
    input->pressedKeys.clear();

    // Teleport in front of VeryLightCube (3, 0.5, -10) and walk over it
    teleportCharacter(Vector3(3.0f, 3.0f, -7.0f));
    stepFrames(30);
    input->pressedKeys.insert(KeyCode::W);
    stepFrames(60);
    input->pressedKeys.clear();

    // Teleport in front of TinyCube2 (0, 0.2, -14.5) and walk over it
    teleportCharacter(Vector3(0.0f, 3.0f, -12.0f));
    stepFrames(30);
    input->pressedKeys.insert(KeyCode::W);
    stepFrames(60);
    input->pressedKeys.clear();

    std::cout << "[InertiaSceneProbe] maxRootSpeed=" << maxRootSpeed
              << " boardSettleY=" << boardSettleY
              << " boardWalkMinY=" << boardWalkMinY
              << " boardWalkProgress=" << boardWalkProgress << '\n';
    int failures = 0;
    auto expect = [&](bool condition, const char* message) {
        std::cout << "[InertiaSceneProbe] " << (condition ? "PASS: " : "FAIL: ") << message << '\n';
        if (!condition) ++failures;
    };
    expect(maxRootSpeed <= user->humanoid->WalkSpeed * 2.0f,
           "character speed stays bounded across dynamic cubes");
    expect(boardSettleY >= 3.25f && boardWalkMinY >= 3.2f,
           "character does not sink on backed light board");
    expect(boardWalkProgress > 4.0f,
           "character walks normally across backed light board");
    for (const auto& s : stats) {
        std::cout << "[InertiaSceneProbe] " << s.name
                  << " maxLinear=" << s.maxLinear
                  << " maxAngular=" << s.maxAngular << '\n';
        if (s.maxLinear > user->humanoid->WalkSpeed * 2.0f || s.maxAngular > 15.0f) {
            std::cout << "[InertiaSceneProbe] FAIL: excessive motion on " << s.name << '\n';
            ++failures;
        }
    }
    return failures == 0 ? 0 : 1;
}

int runCharacterHoverRegression() {
    int failures = 0;
    auto expect = [&](bool condition, const char* message) {
        std::cout << "[CharacterHoverRegression] "
                  << (condition ? "PASS: " : "FAIL: ")
                  << message << '\n';
        if (!condition) ++failures;
    };

    auto workspace = std::make_shared<Workspace>();
    workspace->Name = "HoverWorkspace";
    auto floor = std::make_shared<Cube>(
        Vector3(0.0f, -0.5f, 0.0f),
        Vector3(40.0f, 1.0f, 40.0f)
    );
    floor->Name = "HoverFloor";
    floor->Anchored = true;
    auto character = std::make_shared<Model>();
    character->Name = "HoverCharacter";
    CharacterRig::buildDefaultRigParts(
        character,
        Vector3(0.0f, 2.6f, 0.0f)
    );
    auto humanoid = std::dynamic_pointer_cast<Humanoid>(
        character->getChildren().at("Humanoid")
    );
    auto root = std::dynamic_pointer_cast<BaseCube>(
        character->getChildren().at("Root")
    );
    workspace->addChild(floor);
    workspace->addChild(character);
    workspace->initPhysics();
    Physics* physics = workspace->getPhysicsEngine();
    if (physics) {
        physics->update(*workspace, 0.0f);
        for (int step = 0; step < 360; ++step) {
            humanoid->updatePhysicsState(physics);
            humanoid->move(
                Vector3(0.0f, 0.0f, -1.0f),
                Vector3(1.0f, 0.0f, 0.0f),
                false,
                Vector3(),
                false,
                physics,
                false,
                false,
                0.0f,
                0.0f,
                1.0f,
                1.0f / 60.0f
            );
            physics->update(*workspace, 1.0f / 60.0f);
        }
    }
    float settledHeight = root->getWorldPosition().y;
    std::cout << "[CharacterHoverRegression] settledHeight="
              << settledHeight << '\n';
    expect(
        physics && std::abs(settledHeight - 3.0f) < 0.2f &&
            std::abs(humanoid->getHipHeight() - 3.0f) < 1.0e-5f,
        "default HipHeight remains three studs while Root reaches the support surface"
    );
    expect(
        std::abs(settledHeight -
                 (floor->getWorldPosition().y + floor->Size.y * 0.5f) -
                 humanoid->getHipHeight()) < 0.1f,
        "Root center remains aligned by the saved HipHeight target"
    );

    bool allBodiesShareAcceleration = true;
    float sampledAcceleration = -1.0f;
    const auto bodies = CharacterRig::collectR6Bodies(character.get());
    for (const auto& body : bodies) {
        auto mass = physics ? physics->getBodyMass(*body) : std::nullopt;
        auto found = body->getChildren().find("CharacterHoverForce");
        auto force = found == body->getChildren().end()
            ? nullptr
            : std::dynamic_pointer_cast<Force>(found->second);
        if (!mass || !force || !force->Enabled) {
            allBodiesShareAcceleration = false;
            continue;
        }
        const float acceleration = force->Value.y / *mass;
        if (sampledAcceleration < 0.0f) {
            sampledAcceleration = acceleration;
        } else if (std::abs(acceleration - sampledAcceleration) > 0.01f) {
            allBodiesShareAcceleration = false;
        }
    }
    std::cout << "[CharacterHoverRegression] bodies=" << bodies.size()
              << " acceleration=" << sampledAcceleration << '\n';
    expect(
        bodies.size() == 7 && allBodiesShareAcceleration,
        "all dynamic R6 bodies receive equal mass-scaled hover acceleration"
    );

    humanoid->setHipHeight(2.0f);
    for (int step = 0; step < 240; ++step) {
        humanoid->updatePhysicsState(physics);
        physics->update(*workspace, 1.0f / 60.0f);
    }
    settledHeight = root->getWorldPosition().y;
    expect(
        std::abs(humanoid->getHipHeight() - 2.0f) < 1.0e-5f &&
            std::abs(settledHeight - 2.0f) < 0.2f,
        "a changed HipHeight becomes the hover target"
    );

    auto modeBackend = std::make_unique<FrameRateTestInputBackend>();
    auto modeUser = std::make_shared<User>(std::move(modeBackend));
    modeUser->character = character;
    modeUser->humanoid = humanoid;
    modeUser->setControlMode(User::ControlMode::Free);
    for (int step = 0; step < 60; ++step) {
        modeUser->processInput(physics, 1.0f / 60.0f, false, false, false, false);
        physics->update(*workspace, 1.0f / 60.0f);
    }
    auto rootHover = root->getChildren().find("CharacterHoverForce");
    auto rootHoverForce = rootHover == root->getChildren().end()
        ? nullptr
        : std::dynamic_pointer_cast<Force>(rootHover->second);
    expect(rootHoverForce && rootHoverForce->Enabled,
           "Free mode keeps CharacterHoverForce active while grounded");

    physics->setLinearVelocity(*root, Vector3(0.0f, 4.0f, 0.0f));
    humanoid->updatePhysicsState(physics);
    expect(
        humanoid->getIsGrounded(),
        "positive Root Y velocity alone does not clear grounded state"
    );

    for (const auto& body : bodies) {
        if (body && physics->hasBody(*body)) {
            const Vector3 velocity = physics->getLinearVelocity(*body);
            physics->setLinearVelocity(*body, Vector3(7.0f, velocity.y, -5.0f));
            physics->setAngularVelocity(*body, Vector3(1.0f, 2.0f, 3.0f));
        }
    }
    modeUser->setControlMode(User::ControlMode::Character);
    modeUser->processInput(physics, 1.0f / 60.0f, false, false, false, false);
    modeUser->setControlMode(User::ControlMode::Free);
    modeUser->processInput(physics, 1.0f / 60.0f, false, false, false, false);
    const auto horizontalSpeed = [&] {
        const Vector3 velocity = physics->getLinearVelocity(*root);
        return Vector3(velocity.x, 0.0f, velocity.z).length();
    };
#if RCBN_BETA_CHARACTER_INERTIA
    expect(horizontalSpeed() > 8.0f, "entering Free preserves existing world momentum");
#else
    expect(horizontalSpeed() < 0.01f, "entering Free stops legacy horizontal motion");
#endif
    for (int step = 0; step < 30; ++step) {
        physics->update(*workspace, 1.0f / 60.0f);
    }
    expect(horizontalSpeed() < 0.5f, "ground traction brakes the character in Free");
    auto yawForceIt = root->getChildren().find("YawForce");
    auto yawForce = yawForceIt == root->getChildren().end()
        ? nullptr
        : std::dynamic_pointer_cast<Force>(yawForceIt->second);
    expect(!yawForce || !yawForce->Enabled,
           "entering Free disables the Character yaw controller");

    modeUser->setControlMode(User::ControlMode::Character);
    modeUser->processInput(physics, 1.0f / 60.0f, true, true, false, false);
    for (const auto& body : bodies) {
        if (body && physics->hasBody(*body)) {
            const Vector3 velocity = physics->getLinearVelocity(*body);
            physics->setLinearVelocity(*body, Vector3(7.0f, velocity.y, -5.0f));
            physics->setAngularVelocity(*body, Vector3(1.0f, 2.0f, 3.0f));
        }
    }
    modeUser->processInput(physics, 1.0f / 60.0f, false, false, false, false);
#if defined(RCBN_BETA_CHARACTER_INERTIA) && RCBN_BETA_CHARACTER_INERTIA
    expect(horizontalSpeed() > 8.0f, "losing focus preserves existing world momentum");
    for (int step = 0; step < 30; ++step) {
        physics->update(*workspace, 1.0f / 60.0f);
    }
    expect(horizontalSpeed() < 0.5f, "ground traction brakes the character after focus loss");
#else
    expect(horizontalSpeed() < 0.01f, "losing focus stops existing horizontal momentum");
#endif

    modeUser->setControlMode(User::ControlMode::Character);
    modeUser->processInput(physics, 1.0f / 60.0f, false, false, false, false);
    humanoid->jump(physics);
    bool hoverOffAtLaunch = true;
    bool equalLaunchVelocity = true;
    for (const auto& body : bodies) {
        auto found = body->getChildren().find("CharacterHoverForce");
        auto force = found == body->getChildren().end()
            ? nullptr
            : std::dynamic_pointer_cast<Force>(found->second);
        hoverOffAtLaunch = hoverOffAtLaunch && force &&
            !force->Enabled && force->Value.lengthSquared() == 0.0f;
        equalLaunchVelocity = equalLaunchVelocity &&
            std::abs(physics->getLinearVelocity(*body).y - humanoid->JumpPower) <
                0.1f;
    }
    expect(
        hoverOffAtLaunch && equalLaunchVelocity,
        "jump disables every hover Force before equal-body launch velocity"
    );

    modeUser->setControlMode(User::ControlMode::Free);
    bool modeSwitchHoverStayedOff = true;
    bool modeSwitchLanded = false;
    for (int step = 0; step < 360; ++step) {
        modeUser->processInput(physics, 1.0f / 60.0f, false, false, false, false);
        auto modeForceIt = root->getChildren().find("CharacterHoverForce");
        auto modeForce = modeForceIt == root->getChildren().end()
            ? nullptr
            : std::dynamic_pointer_cast<Force>(modeForceIt->second);
        const float yVelocity = physics->getLinearVelocity(*root).y;
        if (yVelocity > 0.0f && modeForce && modeForce->Enabled)
            modeSwitchHoverStayedOff = false;
        physics->update(*workspace, 1.0f / 60.0f);
        if (yVelocity <= 0.0f && modeForce && modeForce->Enabled) {
            modeSwitchLanded = true;
            break;
        }
    }
    expect(modeSwitchHoverStayedOff && modeSwitchLanded,
           "switching to Free during a jump preserves suppression until landing");

    const float supportSurfaceY =
        floor->getWorldPosition().y + floor->Size.y * 0.5f;
    const float earlyCaptureDistance =
        root->getWorldPosition().y - supportSurfaceY;
    const float velocityBeforeEarlyJump =
        physics->getLinearVelocity(*root).y;
    humanoid->jump(physics);
    const float velocityAfterEarlyJump =
        physics->getLinearVelocity(*root).y;
    expect(
        earlyCaptureDistance > humanoid->getHipHeight() &&
            std::abs(velocityAfterEarlyJump - velocityBeforeEarlyJump) < 0.01f,
        "landing capture above HipHeight does not rearm a continuous ground jump"
    );

    bool reachedGroundJumpRearmHeight = false;
    for (int step = 0; step < 180; ++step) {
        humanoid->updatePhysicsState(physics);
        physics->update(*workspace, 1.0f / 60.0f);
        const float supportDistance =
            root->getWorldPosition().y - supportSurfaceY;
        if (supportDistance <= humanoid->getHipHeight()) {
            humanoid->updatePhysicsState(physics);
            reachedGroundJumpRearmHeight = true;
            break;
        }
    }

    modeUser->setControlMode(User::ControlMode::Character);
    modeUser->processInput(physics, 1.0f / 60.0f, false, false, false, false);
    humanoid->jump(physics);
    bool jumpRearmedAtHipHeight = reachedGroundJumpRearmHeight;
    for (const auto& body : bodies) {
        if (!body || !physics->hasBody(*body)) continue;
        jumpRearmedAtHipHeight = jumpRearmedAtHipHeight &&
            std::abs(physics->getLinearVelocity(*body).y - humanoid->JumpPower) <
                0.1f;
    }
    expect(
        jumpRearmedAtHipHeight,
        "ground jump rearms only after support distance reaches HipHeight"
    );

    bool hoverStayedOffWhileRising = true;
    bool hoverResumed = false;
    bool reachedJumpApex = false;
    float peakHeight = root->getWorldPosition().y;
    for (int step = 0; step < 360; ++step) {
        humanoid->updatePhysicsState(physics);
        humanoid->move(
            Vector3(0.0f, 0.0f, -1.0f),
            Vector3(1.0f, 0.0f, 0.0f),
            false,
            Vector3(),
            false,
            physics,
            false,
            false,
            0.0f,
            0.0f,
            1.0f,
            1.0f / 60.0f
        );
        const bool rising = physics->getLinearVelocity(*root).y > 0.0f;
        if (!rising) {
            reachedJumpApex = true;
        }
        for (const auto& body : bodies) {
            auto found = body->getChildren().find("CharacterHoverForce");
            auto force = found == body->getChildren().end()
                ? nullptr
                : std::dynamic_pointer_cast<Force>(found->second);
            if (!reachedJumpApex && rising && force && force->Enabled) {
                hoverStayedOffWhileRising = false;
            }
            if (!rising && force && force->Enabled) {
                hoverResumed = true;
            }
        }
        physics->update(*workspace, 1.0f / 60.0f);
        peakHeight = std::max(peakHeight, root->getWorldPosition().y);
    }
    std::cout << "[CharacterHoverRegression] peakHeight=" << peakHeight
              << " landedHeight=" << root->getWorldPosition().y
              << " hoverStayedOffWhileRising=" << hoverStayedOffWhileRising
              << " hoverResumed=" << hoverResumed << '\n';
    expect(
        hoverStayedOffWhileRising && hoverResumed &&
            peakHeight > settledHeight + 1.0f &&
            std::abs(root->getWorldPosition().y - 2.0f) < 0.25f,
        "jump suppression releases only while descending into capture range"
    );

    // A Truss jump can leave the character with a much larger downward speed
    // than the standard JumpPower arc.  Set every member from the Root's
    // current relative frame, so the test has a coherent full-body fall.
    const auto prepareFastFall = [&] {
        humanoid->setIsGroundedForReplication(true);
        humanoid->jump(physics);
        const CFrame beforeFastFallRoot = root->getWorldCFrame();
        std::vector<std::pair<std::shared_ptr<BaseCube>, CFrame>> fastFallBodies;
        fastFallBodies.reserve(bodies.size());
        for (const auto& body : bodies) {
            if (!body) {
                continue;
            }
            fastFallBodies.emplace_back(
                body,
                beforeFastFallRoot.inverse() * body->getWorldCFrame()
            );
        }
        CFrame fastFallRoot = beforeFastFallRoot;
        fastFallRoot.Position.y = 16.0f;
        for (const auto& [body, relative] : fastFallBodies) {
            physics->setMemberWorldCFrame(*body, fastFallRoot * relative);
            physics->setLinearVelocity(*body, Vector3(0.0f, -100.0f, 0.0f));
        }
    };

    // Disable the impact transition here to isolate hover's ability to brake
    // the fast fall without allowing the normal ragdoll policy to mask it.
    const float savedImpactRagdollThreshold = humanoid->ImpactRagdollThreshold;
    humanoid->ImpactRagdollThreshold = 1000.0f;
    prepareFastFall();
    float minimumFastFallBottom = std::numeric_limits<float>::infinity();
    bool fastFallHoverResumed = false;
    for (int step = 0; step < 240; ++step) {
        humanoid->updatePhysicsState(physics);
        const auto forceIt = root->getChildren().find("CharacterHoverForce");
        const auto force = forceIt == root->getChildren().end()
            ? nullptr
            : std::dynamic_pointer_cast<Force>(forceIt->second);
        fastFallHoverResumed = fastFallHoverResumed ||
            (force && force->Enabled);
        physics->update(*workspace, 1.0f / 60.0f);
        minimumFastFallBottom = std::min(
            minimumFastFallBottom,
            root->getWorldPosition().y - root->Size.y * 0.5f
        );
    }
    std::cout << "[CharacterHoverRegression] fast_fall"
              << " minimum_bottom=" << minimumFastFallBottom
              << " final_root_y=" << root->getWorldPosition().y
              << " hover_resumed=" << fastFallHoverResumed << '\n';
    expect(
        fastFallHoverResumed && minimumFastFallBottom >= -0.05f &&
            std::abs(root->getWorldPosition().y - 2.0f) < 0.3f,
        "speed-aware hover capture brakes a fast descending Root before floor penetration"
    );

    // Dynamic capture starts early enough to remove the contact impulse.  It
    // must still preserve the equivalent of the excessive pre-capture
    // vertical energy for the historical high-impact ragdoll transition.
    humanoid->ImpactRagdollThreshold = savedImpactRagdollThreshold;
    prepareFastFall();
    bool fastFallRagdolled = false;
    for (int step = 0; step < 240; ++step) {
        humanoid->updatePhysicsState(physics);
        if (humanoid->isRagdoll()) {
            fastFallRagdolled = true;
            break;
        }
        physics->update(*workspace, 1.0f / 60.0f);
    }
    expect(
        fastFallRagdolled,
        "fast landing energy triggers Ragdoll before hover removes the impact"
    );

    auto edgeWorkspace = std::make_shared<Workspace>();
    edgeWorkspace->Name = "FootprintGroundWorkspace";
    auto edgePlatform = std::make_shared<Cube>(
        Vector3(1.4f, -0.5f, 0.0f),
        Vector3(1.0f, 1.0f, 2.0f));
    edgePlatform->Name = "EdgePlatform";
    edgePlatform->Anchored = true;
    auto edgeCharacter = std::make_shared<Model>();
    edgeCharacter->Name = "FootprintGroundCharacter";
    CharacterRig::buildDefaultRigParts(
        edgeCharacter,
        Vector3(0.0f, 2.0f, 0.0f)
    );
    auto edgeHumanoid = std::dynamic_pointer_cast<Humanoid>(
        edgeCharacter->getChildren().at("Humanoid")
    );
    auto edgeRoot = std::dynamic_pointer_cast<BaseCube>(
        edgeCharacter->getChildren().at("Root")
    );
    edgeWorkspace->addChild(edgePlatform);
    edgeWorkspace->addChild(edgeCharacter);
    edgeWorkspace->initPhysics();
    Physics* edgePhysics = edgeWorkspace->getPhysicsEngine();
    if (edgePhysics) {
        edgePhysics->update(*edgeWorkspace, 0.0f);
    }
    if (edgeHumanoid && edgeRoot) {
        edgeHumanoid->setHipHeight(2.0f);
        edgeHumanoid->setIsGroundedForReplication(false);
        edgeHumanoid->updatePhysicsState(edgePhysics);
    }
    expect(
        edgePhysics && edgeHumanoid && edgeRoot && edgeHumanoid->getIsGrounded(),
        "footprint shape cast detects an edge platform outside the Root center ray"
    );

    auto lowHipWorkspace = std::make_shared<Workspace>();
    lowHipWorkspace->Name = "LowHipHeightGroundWorkspace";
    auto lowHipFloor = std::make_shared<Cube>(
        Vector3(0.0f, -0.5f, 0.0f),
        Vector3(40.0f, 1.0f, 40.0f));
    lowHipFloor->Name = "LowHipHeightFloor";
    lowHipFloor->Anchored = true;
    auto lowHipCharacter = std::make_shared<Model>();
    lowHipCharacter->Name = "LowHipHeightCharacter";
    CharacterRig::buildDefaultRigParts(
        lowHipCharacter,
        Vector3(0.0f, 1.0f, 0.0f)
    );
    auto lowHipHumanoid = std::dynamic_pointer_cast<Humanoid>(
        lowHipCharacter->getChildren().at("Humanoid")
    );
    auto lowHipRoot = std::dynamic_pointer_cast<BaseCube>(
        lowHipCharacter->getChildren().at("Root")
    );
    lowHipWorkspace->addChild(lowHipFloor);
    lowHipWorkspace->addChild(lowHipCharacter);
    lowHipWorkspace->initPhysics();
    Physics* lowHipPhysics = lowHipWorkspace->getPhysicsEngine();
    if (lowHipPhysics && lowHipHumanoid && lowHipRoot) {
        lowHipPhysics->update(*lowHipWorkspace, 0.0f);
        lowHipHumanoid->setHipHeight(0.5f);
        lowHipHumanoid->setIsGroundedForReplication(false);
        for (int step = 0; step < 60; ++step) {
            lowHipHumanoid->updatePhysicsState(lowHipPhysics);
            lowHipPhysics->update(*lowHipWorkspace, 1.0f / 60.0f);
        }
    }
    expect(
        lowHipPhysics && lowHipHumanoid && lowHipRoot &&
            lowHipHumanoid->getIsGrounded() &&
            lowHipRoot->getWorldPosition().y >= lowHipRoot->Size.y * 0.5f - 0.05f,
        "a low HipHeight remains grounded when the Root collider is supported by the floor"
    );

    std::cout << "[CharacterHoverRegression] failures=" << failures
              << " result=" << (failures == 0 ? "PASS" : "FAIL") << '\n';
    return failures == 0 ? 0 : 1;
}

int runMovingPlatformRegression() {
    int failures = 0;
    auto expect = [&](bool condition, const char* message) {
        std::cout << "[MovingPlatformRegression] "
                  << (condition ? "PASS: " : "FAIL: ")
                  << message << '\n';
        if (!condition) ++failures;
    };

    struct Result {
        bool available = false;
        float staticX = 0.0f;
        float translatedX = 0.0f;
        float translatedRelativeError = 0.0f;
        float jumpHorizontalSpeed = 0.0f;
        float jumpRise = 0.0f;
        float rotatedDisplacement = 0.0f;
        float verticalDisplacement = 0.0f;
        float finalPlatformRelativeX = 0.0f;
        float dynamicPlatformDisplacement = 0.0f;
    };

    auto simulate = [](float frameDt, int frameCount, bool translatePlatform,
                       bool rotatePlatform, bool elevatorPlatform,
                       bool stopPlatform, bool lowFriction,
                       bool dynamicPlatform) {
        Result result;
        auto workspace = std::make_shared<Workspace>();
        workspace->Name = "MovingPlatformWorkspace";

        auto floor = std::make_shared<Cube>(
            Vector3(0.0f, -10.5f, 0.0f),
            Vector3(100.0f, 1.0f, 100.0f));
        floor->Name = "MovingPlatformFallbackFloor";
        floor->Anchored = true;

        auto platform = std::make_shared<Cube>(
            Vector3(0.0f, 0.5f, 0.0f),
            Vector3(12.0f, 1.0f, 12.0f));
        platform->Name = "MovingPlatform";
        platform->Anchored = !dynamicPlatform;
        if (lowFriction) {
            platform->material.staticFriction = 0.02f;
            platform->material.dynamicFriction = 0.02f;
        }

        auto character = std::make_shared<Model>();
        character->Name = "MovingPlatformCharacter";
        CharacterRig::buildDefaultRigParts(
            character,
            Vector3(2.0f, 4.0f, 0.0f));

        workspace->addChild(floor);
        workspace->addChild(platform);
        workspace->addChild(character);
        workspace->initPhysics();
        Physics* physics = workspace->getPhysicsEngine();
        if (!physics) return result;

        physics->update(*workspace, 0.0f);
        auto humanoid = std::dynamic_pointer_cast<Humanoid>(
            character->getChildren().at("Humanoid"));
        auto root = humanoid ? humanoid->getRootPart() : nullptr;
        if (!humanoid || !root || !physics->hasBody(*root)) return result;

        humanoid->setTickControlled(true);
        HumanoidControlInput input;
        input.flatForward = Vector3(0.0f, 0.0f, -1.0f);
        input.flatRight = Vector3(1.0f, 0.0f, 0.0f);
        input.smoothing = 1.0f;

        constexpr float targetSpeed = 6.0f;
        CFrame platformPose = platform->getWorldCFrame();
        const Vector3 initialRootPosition = root->getWorldPosition();
        if (dynamicPlatform) {
            physics->setGravityEnabled(*platform, false);
        }
        float simulationTime = 0.0f;
        auto callbackOwner = std::make_shared<int>(0);
        physics->addPreStepCallback(
            callbackOwner,
            [&](Physics& callbackPhysics, float stepDt) {
                simulationTime += stepDt;
                if (elevatorPlatform) {
                    platformPose.Position.y = 0.5f +
                        2.0f * std::sin(simulationTime * 0.8f);
                } else if (rotatePlatform) {
                    const float angle = simulationTime * 45.0f;
                    platformPose.Rotation = Quaternion::fromAxisAngle(
                        Vector3(0.0f, 1.0f, 0.0f), angle);
                } else if (translatePlatform) {
                    if (stopPlatform && simulationTime > 1.0f) return;
                    const float motionTime = simulationTime;
                    platformPose.Position.x = (lowFriction ? 18.0f : targetSpeed) * motionTime;
                }
                if (!dynamicPlatform) {
                    callbackPhysics.setMemberKinematicTarget(*platform, platformPose);
                }
            });
        for (int frame = 0; frame < frameCount; ++frame) {
            input.isPressingMove = false;
            input.targetMoveDir = Vector3();
            humanoid->setControlInput(input);

            physics->update(*workspace, frameDt);

            if (translatePlatform && !stopPlatform && !lowFriction) {
                if (frame + 1 == frameCount / 2) {
                    humanoid->requestJump();
                }
                if (frame >= frameCount / 2) {
                    const Vector3 velocity = physics->getLinearVelocity(*root);
                    const float rise = root->getWorldPosition().y - initialRootPosition.y;
                    if (rise > result.jumpRise) {
                        result.jumpRise = rise;
                        result.jumpHorizontalSpeed =
                            Vector3(velocity.x, 0.0f, velocity.z).length();
                    }
                }
            }
        }

        result.available = true;
        result.staticX = initialRootPosition.x;
        result.translatedX = root->getWorldPosition().x;
        result.translatedRelativeError = std::abs(
            result.translatedX - (initialRootPosition.x + targetSpeed * frameCount * frameDt));
        result.rotatedDisplacement =
            Vector3(root->getWorldPosition().x - initialRootPosition.x,
                    0.0f,
                    root->getWorldPosition().z - initialRootPosition.z).length();
        result.verticalDisplacement =
            std::abs(root->getWorldPosition().y - initialRootPosition.y);
        result.finalPlatformRelativeX = root->getWorldPosition().x -
            platformPose.Position.x;
        result.dynamicPlatformDisplacement = dynamicPlatform
            ? 0.5f - platform->getWorldPosition().y
            : 0.0f;
        return result;
    };

    const Result staticScene = simulate(1.0f / 60.0f, 120, false, false, false, false, false, false);
    const Result movingScene = simulate(1.0f / 60.0f, 120, true, false, false, false, false, false);
    const Result rotatingScene = simulate(1.0f / 60.0f, 120, false, true, false, false, false, false);
    const Result elevatorScene = simulate(1.0f / 60.0f, 120, false, false, true, false, false, false);
    const Result stoppedScene = simulate(1.0f / 60.0f, 120, true, false, false, true, false, false);
    const Result lowFrictionScene = simulate(1.0f / 60.0f, 120, true, false, false, false, true, false);
    const Result dynamicScene = simulate(1.0f / 60.0f, 30, false, false, false, false, false, true);
    expect(staticScene.available && movingScene.available &&
               rotatingScene.available && elevatorScene.available &&
               stoppedScene.available && lowFrictionScene.available &&
               dynamicScene.available,
           "moving-platform scenes initialize");
    if (!staticScene.available || !movingScene.available ||
        !rotatingScene.available || !elevatorScene.available ||
        !stoppedScene.available || !lowFrictionScene.available ||
        !dynamicScene.available) {
        return failures;
    }

    // The moving scene must receive platform motion through the support
    // contact. The position tolerance includes the finite traction limit.
    expect(std::abs(movingScene.translatedX - staticScene.staticX) > 2.0f,
           "a translating platform carries a grounded character");
    expect(movingScene.translatedRelativeError < 4.0f,
           "platform translation remains within the traction tolerance");
    expect(movingScene.jumpRise > 1.0f && movingScene.jumpHorizontalSpeed > 1.0f,
           "jumping from a moving platform retains horizontal momentum");
    expect(rotatingScene.rotatedDisplacement > 0.25f,
           "a rotating platform imparts tangential motion");
    expect(elevatorScene.verticalDisplacement > 0.5f,
           "an elevator platform carries vertical support motion");
    expect(std::abs(stoppedScene.finalPlatformRelativeX) < 4.0f,
           "a stopped platform does not leave an unbounded residual drift");
    expect(std::abs(lowFrictionScene.finalPlatformRelativeX) >
               std::abs(movingScene.finalPlatformRelativeX) + 0.25f,
           "low-friction support permits measurable platform slip");
    expect(dynamicScene.dynamicPlatformDisplacement > 0.5f,
           "a gravity-disabled dynamic platform moves down under the character load");

    // A coarser render cadence must feed the same fixed-step controller.
    std::cout << "[MovingPlatform] translate=" << movingScene.translatedX
              << " jumpRise=" << movingScene.jumpRise
              << " jumpSpeed=" << movingScene.jumpHorizontalSpeed
              << " rotation=" << rotatingScene.rotatedDisplacement
              << " elevator=" << elevatorScene.verticalDisplacement
              << " stoppedRelative=" << stoppedScene.finalPlatformRelativeX
              << " slipRelative=" << lowFrictionScene.finalPlatformRelativeX
              << " dynamic=" << dynamicScene.dynamicPlatformDisplacement << '\n';
    const Result movingAt30 = simulate(1.0f / 30.0f, 60, true, false, false, false, false, false);
    expect(movingAt30.available &&
               std::abs(movingAt30.translatedX - movingScene.translatedX) < 0.5f,
           "platform motion is invariant to render frame cadence");

    auto workspace = std::make_shared<Workspace>();
    auto platform = std::make_shared<Cube>(Vector3(), Vector3(10.0f, 1.0f, 10.0f));
    platform->Name = "ScriptPlatform";
    platform->Anchored = true;
    workspace->addChild(platform);
    workspace->initPhysics();
    auto* physics = workspace->getPhysicsEngine();
    expect(physics != nullptr, "script platform has a physics world");
    if (physics) {
        physics->update(*workspace, 0.0f);
        LuauEngine engine;
        engine.setGlobalInstance("Platform", platform);
        auto script = std::make_shared<Script>();
        script->Source = "Platform:SetKinematicTarget(CFrame.new(6, 0, 0), 0.1)";
        expect(engine.execute(*script), "Luau schedules an anchored platform target");
        physics->update(*workspace, 1.0f / 120.0f);
        expect(std::abs(platform->getWorldPosition().x) < 0.01f,
               "a substep-only frame keeps the target pending");
        physics->update(*workspace, 1.0f / 120.0f);
        expect(std::abs(platform->getWorldPosition().x - 1.0f) < 0.05f,
               "a timed target advances by one fixed step");
        for (int step = 0; step < 12; ++step) {
            physics->update(*workspace, 1.0f / 60.0f);
        }
        expect(std::abs(platform->getWorldPosition().x - 6.0f) < 0.05f &&
                   physics->getLinearVelocity(*platform).length() < 0.01f,
               "a timed target reaches its destination and stops");
    }
    return failures == 0 ? 0 : 1;
}

int runRuntimeCharacterSerializationRegression() {
    int failures = 0;
    const auto expect = [&failures](bool condition, const char* message) {
        std::cout << "[RuntimeCharacterSerialization] "
                  << (condition ? "PASS" : "FAIL") << ": " << message << '\n';
        if (!condition) ++failures;
    };

    auto system = std::make_shared<System>();
    auto workspace = std::make_shared<Workspace>();
    system->addChild(workspace);

    auto authoredPeer = std::make_shared<Model>();
    authoredPeer->Name = "AuthoredPeerModel";
    auto starter = std::make_shared<StarterCharacter>();
    starter->Name = "StarterCharacter";
    auto runtime = std::make_shared<Model>();
    runtime->Name = "PlayerCharacter";
    auto humanoid = std::make_shared<Humanoid>();
    humanoid->Name = "Humanoid";
    humanoid->setHipHeight(3.0f);
    runtime->addChild(humanoid);
    runtime->lockRuntimeName();
    auto runtimePeer = std::make_shared<Model>();
    runtimePeer->Name = "PlayerCharacter_2";
    auto peerHumanoid = std::make_shared<Humanoid>();
    peerHumanoid->Name = "Humanoid";
    peerHumanoid->setHipHeight(3.0f);
    runtimePeer->addChild(peerHumanoid);
    runtimePeer->lockRuntimeName();
    workspace->addChild(starter);
    // A normal authored Model remains alongside runtime canonical names.
    auto authoredCanonical = std::make_shared<Model>();
    authoredCanonical->Name = "AuthoredModel";
    auto authoredWorkspace = std::make_shared<Workspace>();
    authoredWorkspace->Name = "AuthoredWorkspace";
    authoredWorkspace->addChild(authoredPeer);
    authoredWorkspace->addChild(authoredCanonical);
    system->addChild(authoredWorkspace);
    workspace->addChild(runtime);
    workspace->addChild(runtimePeer);

    const auto serialized = SceneLoader::serializeSceneResult(system.get());
    expect(serialized.success, "runtime-character scene serialization succeeds");
    expect(serialized.yaml.find("StarterCharacter") != std::string::npos &&
               serialized.yaml.find("AuthoredWorkspace") != std::string::npos,
           "StarterCharacter and authored workspace remain in serialized scene");
    expect(serialized.yaml.find("Name: PlayerCharacter\n") == std::string::npos &&
               serialized.yaml.find("Name: PlayerCharacter_2\n") == std::string::npos,
           "runtime character subtree is absent from serialized scene");

    const auto legacyPath = std::filesystem::temp_directory_path() /
        "recubin_runtime_character_legacy.yaml";
    {
        std::ofstream file(legacyPath, std::ios::binary);
        file << "Root:\n  ClassName: System\n  Name: System\n  Children:\n"
             << "    - ClassName: Workspace\n      Name: Workspace\n      Children:\n"
             << "        - ClassName: Model\n          Name: PlayerCharacter\n"
             << "          Children:\n            - ClassName: Humanoid\n"
             << "              Name: Humanoid\n              Properties:\n"
             << "                HipHeight: 3.0\n"
             << "        - ClassName: Model\n          Name: PlayerCharacter_2\n"
             << "        - ClassName: StarterCharacter\n          Name: StarterCharacter\n"
             << "        - ClassName: Model\n          Name: AuthoredModel\n";
    }
    const auto loaded = SceneLoader::loadScene(legacyPath.string());
    std::error_code removeError;
    std::filesystem::remove(legacyPath, removeError);
    auto loadedWorkspace = loaded ? loaded->getChild("Workspace") : nullptr;
    expect(loadedWorkspace && !loadedWorkspace->children.contains("PlayerCharacter") &&
               !loadedWorkspace->children.contains("PlayerCharacter_2") &&
               loadedWorkspace->children.contains("StarterCharacter") &&
               loadedWorkspace->children.contains("AuthoredModel"),
           "legacy runtime characters are skipped while StarterCharacter loads");

    std::cout << "[RuntimeCharacterSerialization] failures=" << failures
              << " result=" << (failures == 0 ? "PASS" : "FAIL") << '\n';
    return failures == 0 ? 0 : 1;
}

int runTouchEventRegression() {
    int failures = 0;
    auto expect = [&](bool ok, const char* message) {
        std::cout << "[TouchEvent] " << (ok ? "PASS: " : "FAIL: ") << message << '\n';
        if (!ok) ++failures;
    };
    auto workspace = std::make_shared<Workspace>();
    workspace->setGravity({0, 0, 0});
    workspace->initPhysics();
    auto trigger = addMigrationCube(workspace, "Trigger", {0, 0, 0}, {2, 2, 2}, true);
    trigger->CanCollide = false;
    auto mover = addMigrationCube(workspace, "Mover", {-5, 0, 0}, {1, 1, 1});
    mover->CanCollide = false;
    auto* physics = workspace->getPhysicsEngine();
    physics->update(*workspace, 0.0f);
    expect(
        physics->getTouchSensorShapeCount() == 0,
        "unobserved CanTouch cubes allocate no native sensor shapes"
    );
    auto system = std::make_shared<System>();
    system->addChild(workspace);
    LuauEngine engine;
    engine.setSystem(system.get());
    engine.setWorkspace(workspace);
    auto observerScript = std::make_shared<Script>();
    observerScript->Name = "TouchObservationLifecycle";
    observerScript->Source =
        "local trigger = workspace.Trigger "
        "trigger.Touched:Once(function(other) "
        "  assert(other == workspace.Mover) "
        "end) "
        "trigger.TouchEnded:Once(function(other) "
        "  assert(other == workspace.Mover) "
        "end)";
    workspace->addChild(observerScript);
    expect(
        engine.execute(*observerScript),
        "Luau listeners subscribe to Touched and TouchEnded"
    );
    expect(
        physics->getTouchSensorShapeCount() == 1,
        "the first listener allocates one sensor only for the observed cube"
    );
    int begins = 0;
    int ends = 0;
    const auto oldBegin = Physics::s_touchCallback;
    const auto oldEnd = Physics::s_touchEndCallback;
    Physics::s_touchCallback = [&](BaseCube* a, BaseCube* b) {
        if ((a == trigger.get() && b == mover.get()) ||
            (a == mover.get() && b == trigger.get())) ++begins;
        engine.onTouched(a, b);
    };
    Physics::s_touchEndCallback = [&](BaseCube* a, BaseCube* b) {
        if ((a == trigger.get() && b == mover.get()) ||
            (a == mover.get() && b == trigger.get())) ++ends;
        engine.onTouchEnded(a, b);
    };
    physics->setLinearVelocity(*mover, {2, 0, 0});
    for (int i = 0; i < 360; ++i) physics->update(*workspace, 1.0f / 60.0f);
    expect(begins == 1 && ends == 1, "overlap begin/end fires once with CanCollide=false");
    expect(
        physics->getTouchSensorShapeCount() == 0,
        "the final Once listener disconnect destroys the native sensor shape"
    );
    const Vector3 passThroughVelocity = physics->getLinearVelocity(*mover);
    std::cout << "[TouchEvent] passThrough position="
              << mover->getWorldPosition().toString()
              << " velocity=" << passThroughVelocity.toString() << '\n';
    expect(
        std::abs(mover->getWorldPosition().x - 7.0f) < 0.1f &&
            std::abs(passThroughVelocity.x - 2.0f) < 0.01f &&
            std::abs(passThroughVelocity.y) < 0.01f &&
            std::abs(passThroughVelocity.z) < 0.01f,
        "CanTouch sensor overlap does not change non-colliding body motion"
    );
    trigger->setCanTouch(false);
    mover->teleportTo({-5, 0, 0});
    physics->setLinearVelocity(*mover, {2, 0, 0});
    for (int i = 0; i < 5; ++i) physics->update(*workspace, 1.0f / 60.0f);
    const int previousBegins = begins;
    const int previousEnds = ends;
    for (int i = 0; i < 360; ++i) physics->update(*workspace, 1.0f / 60.0f);
    expect(begins == previousBegins && ends == previousEnds, "CanTouch=false suppresses notifications");
    auto wall = addMigrationCube(workspace, "Wall", {5, 0, 0}, {1, 4, 4}, true);
    wall->CanTouch = false;
    mover->setCanCollide(true);
    mover->teleportTo({2, 0, 0});
    physics->setLinearVelocity(*mover, {2, 0, 0});
    for (int i = 0; i < 180; ++i) physics->update(*workspace, 1.0f / 60.0f);
    expect(mover->getWorldPosition().x < 4.5f, "CanTouch=false preserves physical collision");
    auto cloneSource = std::make_shared<Cube>(
        Vector3(), Vector3(1.0f, 1.0f, 1.0f));
    cloneSource->CanTouch = false;
    auto clone = std::dynamic_pointer_cast<BaseCube>(cloneSource->clone());
    expect(clone && clone->CanTouch == cloneSource->CanTouch,
           "clone preserves CanTouch");
    const auto schema = PropertyRegistry::collectApplicableSchema(trigger.get());
    const auto property = std::find_if(schema.begin(), schema.end(), [](const PropertyDesc* value) {
        return value && value->name == "CanTouch";
    });
    expect(property != schema.end() && (*property)->type == PropType::Bool &&
               (*property)->get && (*property)->set && (*property)->serialize &&
               !(*property)->noLuaWrite,
           "CanTouch is a serializable writable Bool property");
    if (property != schema.end()) {
        (*property)->set(trigger.get(), PropValue(false));
        expect(!trigger->CanTouch, "CanTouch schema setter writes false");
        (*property)->set(trigger.get(), PropValue(true));
        expect(trigger->CanTouch, "CanTouch schema setter writes true");
        YAML::Emitter emitter;
        emitter << YAML::BeginMap;
        PropertyRegistry::saveProperties(emitter, trigger.get(), "BaseCube");
        emitter << YAML::EndMap;
        const YAML::Node saved = YAML::Load(emitter.c_str());
        expect(saved["CanTouch"] && saved["CanTouch"].as<bool>(),
               "CanTouch is emitted to YAML");
        auto loaded = std::make_shared<BaseCube>(Vector3(), Vector3(1, 1, 1));
        loaded->setProperty("CanTouch", YAML::Node(false));
        expect(!loaded->CanTouch, "CanTouch YAML setter restores false");
    }
    auto script = std::make_shared<Script>();
    script->Source =
        "local p = workspace.Trigger "
        "p.CanTouch = false "
        "assert(p.CanTouch == false) "
        "assert(p.TouchEnded ~= nil)";
    workspace->addChild(script);
    expect(engine.execute(*script), "Luau reads/writes CanTouch and obtains TouchEnded");
    expect(trigger->TouchEnded != nullptr, "TouchEnded signal exists");
    Physics::s_touchCallback = oldBegin;
    Physics::s_touchEndCallback = oldEnd;
    std::cout << "[TouchEvent] failures=" << failures << " result=" << (failures ? "FAIL" : "PASS") << '\n';
    return failures ? 1 : 0;
}
