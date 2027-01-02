#include "tests/test_helpers.hpp"
#include "tests/test_api.hpp"

int runQuaternionInvariantRegression() {
    const int local = runTransformInvariantRegression("QuaternionInvariantRegression");
    const int property = runPropertySchemaRegression();
    const int animation = runAnimationClipRegression();
    const int network = runNetworkCoreRegression();
    return (local || property || animation || network) ? 1 : 0;
}

int runSpatialCoordinateRegression() {
    const int local = runTransformInvariantRegression("SpatialCoordinateRegression");
    const int assertions = runSpatialCoordinateAssertions();
    const int hierarchy = runSceneHierarchyGroupingRegression();
    const int lifecycle = runPhysicsLifecycleRegression();
    return (local || assertions || hierarchy || lifecycle) ? 1 : 0;
}
int runCoordinateRecalculateRegression() {
    const int local = runTransformInvariantRegression("CoordinateRecalculateRegression");
    const int assertions = runCoordinateRecalculateAssertions();
    // Grouping exercises the same immutable world-frame snapshot and local
    // reconstruction path used by coordinate recalculation, including undo.
    const int hierarchy = runSceneHierarchyGroupingRegression();
    return (local || assertions || hierarchy) ? 1 : 0;
}
int runWeldAssemblyStateRegression() {
    const int local = runTransformInvariantRegression("WeldAssemblyStateRegression");
    const int assertions = runWeldAssemblyAssertions();
    const int migration = runPhysicsMigrationRegression();
    const int rebind = runConstraintRebindRegression();
    const int tool = runToolWeldRegression();
    return (local || assertions || migration || rebind || tool) ? 1 : 0;
}
int runCoordinateDriftSoakRegression() {
    const int local = runTransformInvariantRegression("CoordinateDriftSoakRegression");
    const int assertions = runDriftSoakAssertions();
    const int rig = runHumanoidRigCollisionRegression();
    const int seat = runSeatNetworkRegression();
    const int tool = runToolWeldReequipRegression();
    return (local || assertions || rig || seat || tool) ? 1 : 0;
}


struct RegressionEntry {
    std::string_view name;
    int (*runner)(int, char**);
    bool sceneHarness;
};

int dedicatedReturn(int result);

const std::vector<RegressionEntry>& regressionRegistry() {
    static const std::vector<RegressionEntry> entries = {
#define REG(name, function) {name, [](int, char**) { return dedicatedReturn(function()); }, false}
        REG("--sound-stretch-regression", runSoundStretchRegression),
        REG("--audio-service-initialization-regression", runAudioServiceInitializationRegression),
        REG("--audio-service-registration-regression", runAudioServiceRegistrationRegression),
        REG("--yaml-error-regression", runYamlErrorRegression),
        REG("--runtime-character-serialization-regression", runRuntimeCharacterSerializationRegression),
        REG("--nat-codec-regression", runNatCodecRegression),
        REG("--nat-peer-joined-regression", runNatPeerJoinedRegression),
        REG("--animation-clip-regression", runAnimationClipRegression),
        REG("--character-rig-v2", runAnimationClipRegression),
        REG("--motor6d-gyro-regression", runMotor6DGyroRegression),
        REG("--joint-creation-failure-regression", runJointCreationFailureRegression),
        REG("--ragdoll-motor-recovery-regression", runRagdollMotorRecoveryRegression),
        REG("--character-hover-regression", runCharacterHoverRegression),
#if defined(RCBN_BETA_CHARACTER_INERTIA) && RCBN_BETA_CHARACTER_INERTIA
        REG("--moving-platform-regression", runMovingPlatformRegression),
        REG("--inertia-scene-probe", runInertiaSceneProbe),
#endif
        REG("--free-camera-stop-regression", runFreeCameraStopRegression),
        REG("--free-camera-serialization-regression", runFreeCameraSerializationRegression),
        REG("--studio-editor-camera-regression", runStudioEditorCameraRegression),
        REG("--active-camera-regression", runActiveCameraRegression),
        REG("--character-cube-fling-probe", runCharacterCubeFlingProbe),
        REG("--character-cube-gap-regression", runCharacterCubeGapRegression),
        REG("--default-camera-mode-regression", runDefaultCameraModeRegression),
        REG("--engine-free-camera-init-regression", runEngineFreeCameraInitRegression),
        REG("--scene-load-transaction-regression", runSceneLoadTransactionRegression),
        REG("--system-extension-regression", runSystemExtensionRegression),
        REG("--luau-optimize-regression", runLuauOptimizeRegression),
        REG("--collision-group-regression", runCollisionGroupRegression),
        REG("--program-ipc-regression", runProgramIpcRegression),
        REG("--scene-hierarchy-grouping-regression", runSceneHierarchyGroupingRegression),
        REG("--gui-automation-regression", runGuiAutomationRegression),
        REG("--gui-visibility-regression", runGuiVisibilityRegression),
        REG("--gui-text-layout-regression", runGuiTextLayoutRegression),
        REG("--gui-toolbar-regression", runGuiToolbarRegression),
        REG("--gui-viewport-edit-regression", runGuiViewportEditRegression),
        REG("--frame-profiler-regression", runFrameProfilerRegression),
        REG("--physics-migration-regression", runPhysicsMigrationRegression),
        REG("--motor-servo-regression", runMotorServoRegression),
        REG("--motor-axle-regression", runMotorAxleRegression),
        REG("--spring-prismatic-regression", runSpringPrismaticRegression),
        REG("--script-extension-regression", runScriptExtensionRegression),
        REG("--embedded-script-regression", runEmbeddedScriptRegression),
        REG("--physics-lifecycle-regression", runPhysicsLifecycleRegression),
        REG("--physics-creation-failure-regression", runPhysicsCreationFailureRegression),
        REG("--constraint-rebind-regression", runConstraintRebindRegression),
        REG("--terrain-instance-regression", runTerrainInstanceRegression),
        REG("--terrain-rebuild-regression", runTerrainRebuildRegression),
        REG("--luau-child-lifetime-regression", runLuauChildLifetimeRegression),
        REG("--luau-signal-until-regression", runLuauSignalUntilRegression),
        REG("--luau-signal-lifetime-regression", runLuauSignalLifetimeRegression),
        REG("--wait-child-regression", runWaitChildRegression),
        REG("--find-path-task-regression", runFindPathTaskRegression),
        REG("--fixed-step-force-regression", runFixedStepForceRegression),
        REG("--contact-reentry-regression", runContactReentryRegression),
        REG("--network-core-regression", runNetworkCoreRegression),
        REG("--world-mapping-path-regression", runWorldMappingPathRegression),
        REG("--multi-workspace-regression", runMultiWorkspaceRegression),
        REG("--physics-rollback-regression", runPhysicsRollbackRegression),
        REG("--box3d-hull-regression", runBox3DHullRegression),
        REG("--box3d-buoyancy-regression", runBox3DBuoyancyRegression),
        REG("--frame-rate-invariance-regression", runFrameRateInvarianceRegression),
        REG("--user-character-smoothing-regression", runUserCharacterSmoothingRegression),
        REG("--user-input-controls-regression", runUserInputControlsRegression),
        REG("--viewport-helper-regression", runViewportHelperRegression),
        REG("--gizmo-regression", runGizmoRegression),
        REG("--autosave-regression", runAutosaveRegression),
        REG("--asset-path-regression", runAssetPathRegression),
        REG("--asset-repair-highlight-regression", runAssetRepairHighlightRegression),
        REG("--scene-asset-copy-regression", runSceneAssetCopyRegression),
        REG("--deterministic-rcbn-serialization-regression", runDeterministicRcbnSerializationRegression),
        REG("--rbxlx-convert-regression", runRbxlxConvertRegression),
        REG("--app-image-regression", runAppImageRegression),
        REG("--runtime-launch-args-regression", runRuntimeLaunchArgsRegression),
        REG("--starter-weld-rename-regression", runStarterWeldRenameRegression),
        REG("--starter-accessory-weld-regression", runStarterAccessoryWeldRegression),
        REG("--starter-root-spawn-regression", runStarterRootSpawnRegression),
        REG("--spawn-location-regression", runSpawnLocationRegression),
        REG("--touch-event-regression", runTouchEventRegression),
        REG("--remote-avatar-spawn-transform-regression", runRemoteAvatarSpawnTransformRegression),
        REG("--meshcube-fallback-regression", runMeshCubeFallbackRegression),
        REG("--shadow-mode-regression", runShadowModeRegression),
        REG("--humanoid-rig-collision-regression", runHumanoidRigCollisionRegression),
        REG("--seat-network-regression", runSeatNetworkRegression),
        REG("--seat-destroy-regression", runSeatDestroyRegression),
        REG("--network-avatar-regression", runNetworkAvatarRegression),
        REG("--character-tick-control-regression", runCharacterTickControlRegression),
        REG("--physical-file-instance-regression", runPhysicalFileInstanceRegression),
        REG("--process-packager-regression", runProcessPackagerRegression),
        REG("--process-regression", runProcessRegression),
        REG("--property-text-input-regression", runPropertyTextInputRegression),
        REG("--string-value-regression", runStringValueRegression),
        REG("--property-schema-regression", runPropertySchemaRegression),
        REG("--material-service-regression", runMaterialServiceRegression),
        REG("--asset-regression", runAssetRegression),
        REG("--audio-diagnostics-regression", runAudioDiagnosticsRegression),
        REG("--clone-class-regression", runCloneClassRegression),
        REG("--material-map-regression", runMaterialMapRegression),
        REG("--sky-body-regression", runSkyBodyRegression),
        REG("--quaternion-invariant-regression", runQuaternionInvariantRegression),
        REG("--spatial-coordinate-regression", runSpatialCoordinateRegression),
        REG("--coordinate-recalculate-regression", runCoordinateRecalculateRegression),
        REG("--weld-assembly-state-regression", runWeldAssemblyStateRegression),
        REG("--coordinate-drift-soak-regression", runCoordinateDriftSoakRegression),
        REG("--surface-mark-regression", runSurfaceMarkRegression),
        REG("--workspace-raycast-exclude-regression", runWorkspaceRaycastExcludeRegression),
        REG("--tool-signal-isolation-regression", runToolSignalIsolationRegression),
        REG("--tool-weld-regression", runToolWeldRegression),
        REG("--tool-weld-reequip-regression", runToolWeldReequipRegression),
        REG("--tool-respawn-regression", runToolRespawnRegression),
        REG("--script-owned-destroy-regression", runScriptOwnedDestroyRegression),
        REG("--inventory-tool-sync-regression", runInventoryToolSyncRegression),
        REG("--humanoid-part-ref-regression", runHumanoidPartRefRegression),
        REG("--security-regression", runSecurityRegression),
        {"--physics-performance-guard", [](int argc, char** argv) {
            return dedicatedReturn(runPhysicsPerformanceGuard(argc, argv));
        }, false},
        {"--weld-regression", nullptr, true},
#undef REG
    };
    return entries;
}

int dedicatedReturn(int result) {
    std::cout << "[RecubinTest] " << (result == 0 ? 1 : 0) << " passed, "
              << (result == 0 ? 0 : 1) << " failed.\n";
    return result;
}

int main(int argc, char* argv[]) {
    if (argc > 1 && std::string_view(argv[1]) == "--list-regressions") {
        for (const auto& entry : regressionRegistry()) std::cout << entry.name << '\n';
        return 0;
    }
    // Program IPCテストが起動する子プロセス役。プラットフォーム初期化より前に処理する。
    if (argc > 1 && std::string_view(argv[1]) == "--ipc-echo-child")
        return runIpcEchoChild();
    if (argc > 1 && std::string_view(argv[1]) == "--security-spam-child")
        return SecurityProbe::spamChild();
    g_testExecutablePath = argv[0];
    getPlatform().setupConsoleUtf8();
    getPlatform().setupDllSearchPath();
    // Physics test mode names also start with "--physics". Pass only the actual
    // selector through the existing parser so those mode names are not mistaken
    // for malformed backend options.
    std::vector<char*> physicsArguments{argv[0]};
    for (int i = 1; i < argc; ++i) {
        const std::string_view argument(argv[i]);
        if (argument == "--physics" || argument.starts_with("--physics="))
            physicsArguments.push_back(argv[i]);
    }
    if (!Physics::configureBackendFromCommandLine(
            static_cast<int>(physicsArguments.size()), physicsArguments.data()))
        return -1;

    if (argc > 1 && std::string_view(argv[1]) == "--package-integrity")
        return runPackageIntegrity(argc, argv);
    if (argc > 1 && std::string_view(argv[1]) == "--package-system-extension-smoke")
        return runSystemExtensionSmokePackaging(argc, argv);
    if (argc > 1 && std::string_view(argv[1]) == "--security-probe")
        return SecurityProbe::run(argc, argv);

    if (argc > 1) {
        const std::string_view requested(argv[1]);
        const auto& registry = regressionRegistry();
        const auto entry = std::find_if(registry.begin(), registry.end(),
            [requested](const RegressionEntry& candidate) { return candidate.name == requested; });
        if (entry != registry.end() && entry->runner && !entry->sceneHarness)
            return entry->runner(argc, argv);
        if (entry == registry.end() && requested.starts_with("--") &&
            requested.find("regression") != std::string_view::npos) {
            std::cerr << "[RecubinTest] Unknown regression mode: " << requested << '\n';
            return 2;
        }
    }

    const RegressionEntry* selectedEntry = nullptr;
    if (argc > 1) {
        const std::string_view requested(argv[1]);
        const auto& registry = regressionRegistry();
        const auto it = std::find_if(registry.begin(), registry.end(),
            [requested](const RegressionEntry& candidate) { return candidate.name == requested; });
        if (it != registry.end()) selectedEntry = &*it;
    }
    const bool weldRegression = selectedEntry && selectedEntry->sceneHarness;
    const char* sceneArgument = findSceneArgument(argc, argv, weldRegression ? 2 : 1);
    std::string scenePath = sceneArgument
        ? sceneArgument
        : (weldRegression ? "assets/scenes/test_weld_chain.yaml" : "assets/scenes/test_bindings.yaml");

    std::vector<std::string> expectedErrors;
    for (int i = 2; i < argc; ++i) {
        if (std::string_view(argv[i]) == "--expect-error" && i + 1 < argc)
            expectedErrors.emplace_back(argv[++i]);
    }
    std::vector<bool> expectedErrorSeen(expectedErrors.size(), false);

    int passCount = 0;
    int failCount = 0;
    g_luauLogHook = [&](const std::string& msg) {
        if (msg.find("[FAIL]") != std::string::npos) {
            failCount++;
        } else if (msg.find("[ERROR]") != std::string::npos) {
            bool expected = false;
            for (size_t i = 0; i < expectedErrors.size(); ++i) {
                if (!expectedErrorSeen[i] && msg.find(expectedErrors[i]) != std::string::npos) {
                    expectedErrorSeen[i] = true;
                    expected = true;
                    break;
                }
            }
            if (!expected) failCount++;
        } else if (msg.find("[PASS]") != std::string::npos) {
            passCount++;
        }
    };

    auto audioService = std::make_unique<AudioService>();
    if (!audioService->initialize()) {
        std::cerr << "[RecubinTest] ERROR: AudioService initialization failed\n";
        return dedicatedReturn(1);
    }

    auto system    = std::make_shared<System>();
    auto workspace = std::make_shared<Workspace>();
    auto lighting  = std::make_shared<Lighting>();
    lighting->Name = "Lighting";
    system->addChild(workspace);
    workspace->addChild(lighting);

    SceneLoader::LoadContext loadContext;
    loadContext.registerMergeInstance("System", system);
    loadContext.registerMergeInstance("Workspace", workspace);
    auto users = std::make_shared<Users>();
    users->Name = "Users";
    auto user = std::make_shared<User>(std::make_unique<NullInputBackend>(), true);
    user->Name = "User";
    users->addChild(user);
    system->addChild(users);
    loadContext.registerMergeInstance("Users", users);
    loadContext.registerMergeInstance("User", user);
    loadContext.registerMergeInstance("Lighting", lighting);
    SceneLoader::loadScene(scenePath, loadContext);
    if (auto inventory = user->getChild("Inventory")) {
        if (auto folder = std::dynamic_pointer_cast<Folder>(inventory->shared_from_this()))
            user->Inventory = folder;
    }
    if (!user->Inventory || user->Inventory->Parent.lock().get() != user.get())
        user->initializeInventory();

    // 古い形式のYAML対応: System直下のLightingを見つけたら、WorkspaceのLightingにプロパティを移して削除
    for (auto it = system->children.begin(); it != system->children.end(); ) {
        if (it->second->IsA("Lighting")) {
            auto oldLighting = std::static_pointer_cast<Lighting>(it->second);
            lighting->legacyDirection = oldLighting->legacyDirection;
            lighting->brightness = oldLighting->brightness;
            it = system->children.erase(it);
            break;
        } else {
            ++it;
        }
    }

    if (weldRegression) {
        audioService->stopAllSounds();
        return dedicatedReturn(runWeldRegression(workspace));
    }

    auto luauEngine = std::make_unique<LuauEngine>();
    luauEngine->setGlobalInstance(workspace->Name, workspace);
    luauEngine->setGlobalInstance("workspace", workspace);
    luauEngine->setGlobalInstance("System", system);
    luauEngine->setGlobalInstance("User", user);
    luauEngine->setWorkspace(workspace);
    luauEngine->setSystem(system.get());

    luauEngine->executeWorkspaceScripts(*workspace);
    luauEngine->executeSystemScripts(); // Workspace外(System配下)のスクリプトも実行対象

    // wait() で休止しているスクリプトの完了をタイムアウト付きで待つ
    const auto timeoutDuration = std::chrono::seconds(10);
    auto startTime = std::chrono::steady_clock::now();
    auto lastTime  = startTime;
    auto hasPending = [](const std::vector<std::shared_ptr<Instance>>& scripts) {
        for (auto& inst : scripts) {
            auto script = std::dynamic_pointer_cast<Script>(inst);
            if (script && script->Enabled && !script->Completed && !script->Aborted) {
                return true;
            }
        }
        return false;
    };
    while (true) {
        bool anyPending = hasPending(workspace->scripts) || hasPending(system->scripts);
        if (!anyPending) break;

        if (std::chrono::steady_clock::now() - startTime > timeoutDuration) {
            std::cout << "[RecubinTest] Timeout waiting for scripts to finish.\n";
            failCount++;
            break;
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(16));
        auto now = std::chrono::steady_clock::now();
        float dt = std::chrono::duration<float>(now - lastTime).count();
        lastTime = now;
        luauEngine->update(dt);
    }

    audioService->stopAllSounds();

    for (size_t i = 0; i < expectedErrors.size(); ++i) {
        if (!expectedErrorSeen[i]) {
            std::cout << "[RecubinTest] Expected Luau error was not observed: " << expectedErrors[i] << "\n";
            failCount++;
        }
    }

    std::cout << "[RecubinTest] " << passCount << " passed, " << failCount << " failed.\n";
    return failCount > 0 ? 1 : 0;
}
