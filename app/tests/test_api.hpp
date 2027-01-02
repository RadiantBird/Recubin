#pragma once

#include <memory>
#include <string>

class Workspace;

namespace SecurityProbe {
int spamChild();
int run(int argc, char** argv);
}

int runQuaternionInvariantRegression();
int runSpatialCoordinateRegression();
int runCoordinateRecalculateRegression();
int runWeldAssemblyStateRegression();
int runCoordinateDriftSoakRegression();

int runWeldRegression(const std::shared_ptr<Workspace>& workspace);
int runMotorAxleRegression();
int runMotorServoRegression();
int runSpringPrismaticRegression();
int runJointCreationFailureRegression();
int runConstraintRebindRegression();
int runMotor6DGyroRegression();
int runRagdollMotorRecoveryRegression();

int runWorkspaceRaycastExcludeRegression();
int runPhysicsMigrationRegression();
int runBox3DBuoyancyRegression();
int runPhysicsPerformanceGuard(int argc, char* argv[]);
int runPhysicsLifecycleRegression();
int runFixedStepForceRegression();
int runContactReentryRegression();
int runMultiWorkspaceRegression();
int runPhysicsRollbackRegression();
int runBox3DHullRegression();
int runTerrainRebuildRegression();
int runTerrainInstanceRegression();
int runCollisionGroupRegression();
int runPhysicsCreationFailureRegression();

int runToolSignalIsolationRegression();
int runToolWeldRegression();
int runToolWeldReequipRegression();
int runScriptOwnedDestroyRegression();
int runToolRespawnRegression();
int runStarterWeldRenameRegression();
int runStarterAccessoryWeldRegression();
int runStarterRootSpawnRegression();
int runSpawnLocationRegression();
int runInventoryToolSyncRegression();
int runHumanoidPartRefRegression();
int runSeatDestroyRegression();
int runCharacterTickControlRegression();
int runHumanoidRigCollisionRegression();
int runUserCharacterSmoothingRegression();
int runUserInputControlsRegression();
int runFrameRateInvarianceRegression();
int runAnimationClipRegression();
int runCharacterCubeContactRegression(bool adjacentCubes);
int runCharacterCubeFlingProbe();
int runCharacterCubeGapRegression();
int runInertiaSceneProbe();
int runCharacterHoverRegression();
int runMovingPlatformRegression();
int runRuntimeCharacterSerializationRegression();
int runTouchEventRegression();

int runRemoteAvatarSpawnTransformRegression();
int runSeatNetworkRegression();
int runNetworkAvatarRegression();
int runNatPeerJoinedRegression();
int runNatCodecRegression();
int runNetworkCoreRegression();
int runWorldMappingPathRegression();

int runGizmoRegression();
int runViewportHelperRegression();
int runAutosaveRegression();
int runDefaultCameraModeRegression();
int runEngineFreeCameraInitRegression();
int runAssetRepairHighlightRegression();
int runGuiAutomationRegression();
int runGuiTextLayoutRegression();
int runGuiToolbarRegression();
int runGuiViewportEditRegression();
int runGuiVisibilityRegression();
int runFrameProfilerRegression();
int runSceneHierarchyGroupingRegression();
int runPropertyTextInputRegression();
int runActiveCameraRegression();
int runFreeCameraStopRegression();
int runFreeCameraSerializationRegression();
int runStudioEditorCameraRegression();

int runSceneAssetCopyRegression();
int runAssetPathRegression();
int runSurfaceMarkRegression();
int runSceneLoadTransactionRegression();
int runPhysicalFileInstanceRegression();
int runStringValueRegression();
int runPropertySchemaRegression();
int runYamlErrorRegression();
int runTransformInvariantRegression(const char* name);
int runSpatialCoordinateAssertions();
int runCoordinateRecalculateAssertions();
int runWeldAssemblyAssertions();
int runDriftSoakAssertions();
int runCloneClassRegression();
int runDeterministicRcbnSerializationRegression();
int runRbxlxConvertRegression();

int runScriptExtensionRegression();
int runEmbeddedScriptRegression();
int runLuauOptimizeRegression();
int runSystemExtensionRegression();
int runLuauSignalUntilRegression();
int runLuauSignalLifetimeRegression();
int runLuauChildLifetimeRegression();
int runWaitChildRegression();
int runFindPathTaskRegression();

int runMeshCubeFallbackRegression();
int runShadowModeRegression();
int runSoundStretchRegression();
int runAudioServiceInitializationRegression();
int runAudioServiceRegistrationRegression();
int runMaterialMapRegression();
int runMaterialServiceRegression();
int runSkyBodyRegression();
int runAudioDiagnosticsRegression();

int runAppImageRegression();
int runRuntimeLaunchArgsRegression();
int runPackageIntegrity(int argc, char* argv[]);
int runSystemExtensionSmokePackaging(int argc, char* argv[]);
int runIpcEchoChild();
int runProgramIpcRegression();
int runAssetRegression();
int runProcessPackagerRegression();
int runProcessRegression();

int runSecurityRegression();
