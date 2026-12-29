#pragma once

#include <Instances/Instance.hpp>
#include <Instances/Cube.hpp>
#include <Instances/Sphere.hpp>
#include <Util/Color4.hpp>
#include <Core/RCBNScriptSignal.hpp>
#include <Instances/Animation.hpp>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#ifndef RCBN_BETA_CHARACTER_INERTIA
#define RCBN_BETA_CHARACTER_INERTIA 1
#endif

class Physics;   // Forward declaration
class AnimationClip;
struct ShapeCastHit;

// 固定stepごとにHumanoidへ与える移動入力。各値の意味はHumanoid::move()の引数と同じ
struct HumanoidControlInput {
    Vector3 flatForward{};
    Vector3 flatRight{};
    Vector3 targetMoveDir{};
    bool isPressingMove = false;
    bool ctrlLockEnabled = false;
    bool leftArmRaised = false;
    bool rightArmRaised = false;
    float forwardAxis = 0.0f;
    float rightAxis = 0.0f;
    float smoothing = 0.15f;
};
class Seat;      // Forward declaration
class Weld;      // Forward declaration
class Gyro;
class Motor6D;

// ==================================================================
//  Humanoid
//
//  StarterCharacter内のテンプレート、またはそのclone後にRoot/Torso/Head/
//  LeftArm/RightArm/LeftLeg/RightLegという名前の兄弟Cube/Sphereを探して
//  保持し、キャラクターの移動・ジャンプ・接地判定・歩行アニメーション・
//  一人称時の身体非表示を一括して行う。
// ==================================================================
class Humanoid : public Instance {
public:
    enum class State {
        Normal,
        // Truss上の垂直入力。Ragdollとは独立した通常操作状態。
        ClimbingUp,
        ClimbingDown,
        Ragdoll,
        Recovering,
    };

    /*
        @RadiantBird
        2026/07/19:
        暗黙的にm基準だったころのデフォルト値で、
        まともに操作できないのでstud基準での標準値に変更しました。
    */ 
    float WalkSpeed  = 16.0f;
    // 6 stud のジャンプ高さになるように初速を設定
    // v = sqrt(2gh), g=196.2(stud/s^2), h=6 → v ≈ 48.522
    float JumpPower  = 48.522f;
    float ClimbSpeed = 10.0f; // Truss(はしご)接触中の垂直移動速度

    // Root中心からsupport surfaceまでの保存された目標距離。
    float HipHeight = 3.0f;
    float ImpactRagdollThreshold = 45.0f;
    float RagdollRecoverySpeed = 2.5f;
    float RagdollRecoveryDelay = 1.0f;

    float getHipHeight() const { return HipHeight; }
    void setHipHeight(float height);

    // JumpPowerから逆算した跳躍到達高さ(stud)。設定するとJumpPowerが自動計算される
    float getJumpHeight() const;
    void  setJumpHeight(float height);

    // --- ヘルス ---
    float Health      = 100.0f;
    float MaxHealth   = 100.0f;
    float RespawnTime = 5.0f;   // 死亡後この秒数で再生成される
    std::shared_ptr<RCBNScriptSignal> Died; // Health<=0 で1度だけ発火
    std::shared_ptr<RCBNScriptSignal> KeyframeReached; // (partName: string, time: number) で発火

    Humanoid();

    std::string getClassName() override { return "Humanoid"; }
    bool IsA(std::string className) override;
    void setProperty(const std::string& name, const YAML::Node& value) override;
    std::shared_ptr<Instance> clone() const override;
    void onAncestorChanged() override;

    // characterModel(クローン後のModel)の子から名前("Root","Torso",...)でパーツを解決する
    void resolveParts(Instance* characterModel);
    // YAMLに保存されたAnimation相対パスを、ツリー構築完了後に
    // weak参照へ解決する。解決失敗時も保存パスは保持する。
    void resolveAnimationReferences(Instance* characterModel);

    // 兄弟パーツは親Modelが所有する。各getterは処理中の寿命を保証する一時的な強参照を返す
    std::shared_ptr<BaseCube> getRootPart() const;
    std::shared_ptr<BaseCube> getTorsoPart() const;
    std::shared_ptr<BaseCube> getHeadPart() const;
    std::shared_ptr<BaseCube> getLeftArmPart() const;
    std::shared_ptr<BaseCube> getRightArmPart() const;
    std::shared_ptr<BaseCube> getLeftLegPart() const;
    std::shared_ptr<BaseCube> getRightLegPart() const;

    // ネットワーク予測用。通常の兄弟パーツ解決ではresolveParts()を使う
    void setRootPart(const std::shared_ptr<BaseCube>& root);
    void setRootGyro(const std::shared_ptr<Gyro>& gyro);

    // WASD相当の入力を受けて移動・回転・歩行アニメ・接地判定・身体パーツの再配置を行う
    // flatForward/flatRight: カメラ由来の水平方向ベクトル, targetMoveDir: 押下キーから求めた移動方向(未押下なら長さ0)
    // leftArmRaised/rightArmRaised: User側のTool装備状態に応じた腕ポーズの上書き指示(Humanoid自体はToolを知らない)
    // forwardAxis/rightAxis: W:+1/S:-1, A:-1/D:+1の生の独立2軸(-1..1)。Truss登坂とSeat.Steer/Throttleで使う
    // smoothing: User.CharacterSmoothing。1.0で入力方向・向きを即時適用、0.0で追従しない
    void move(const Vector3& flatForward, const Vector3& flatRight, bool isPressingMove,
              const Vector3& targetMoveDir, bool ctrlLockEnabled, Physics* physics,
              bool leftArmRaised, bool rightArmRaised,
              float forwardAxis, float rightAxis, float smoothing, float deltaTime);

    // 入力モードに依存しない物理状態（接地、hover、Truss重力）を更新する。
    void updatePhysicsState(Physics* physics);

    // Free/Programへ移行した際に、Character入力が残した移動・回転速度を止める。
    // 垂直速度はジャンプ・落下の継続に必要なため保持する。
    void stopCharacterMotion(Physics* physics);

    // 接地中、または水没中にJumpPowerで上方向の速度をセットする
    void jump(Physics* physics);

    // Seatに着席中か。着席中はUser側の通常移動の代わりにSeat.Steer/Throttle更新のみ行われる
    bool isSeated() const { return m_seated; }
    // 着席中のSeat(非着席ならnullptr)
    std::shared_ptr<Seat> getSeat() const;
    // Space押下時、着席中ならjump()の代わりにこちらが呼ばれ、Weldを解除して離脱する
    void standUp(Physics* physics);

    // ---- 固定step制御 ----
    // tick制御中のHumanoidは、Physics::update()の各固定step(1/60秒)の直前に
    // stepControl()で1回ずつ駆動される(User操作キャラとHostのリモートキャラ)。
    void setTickControlled(bool enabled) { m_tickControlled = enabled; }
    bool isTickControlled() const { return m_tickControlled; }
    // 次に置き換え/解除されるまで、各stepで使う移動入力
    void setControlInput(const HumanoidControlInput& input);
    void clearControlInput();
    const std::optional<HumanoidControlInput>& getControlInput() const { return m_controlInput; }
    // 次のstepで1回だけ実行する単発アクション
    void requestJump();
    void requestStandUp();
    bool hasPendingJump() const { return m_jumpRequested; }
    bool hasPendingStandUp() const { return m_standUpRequested; }
    // stepControl()の冒頭(要求・入力を処理する前)に毎step呼ばれる。ネットワーク同期が
    // このstepの入力を記録(Client)・供給(Host)するのに使う。空で解除
    using ControlStepCallback = std::function<void(Humanoid&)>;
    void setControlStepCallback(ControlStepCallback callback);
    // 1step分の制御: standUp/jump要求 → move(dt) → updatePhysicsState。
    // syncBodiesはキャラのボディの論理姿勢をstep前に物理から読み直すか
    // (1回のupdateの2step目以降は論理姿勢がまだ同期されていない)
    void stepControl(Physics* physics, float dt, bool syncBodies);
    static void stepControlAll(const std::vector<Humanoid*>& humanoids, Physics* physics,
                               float dt, bool syncBodies);

    // パス追従用: targetへ向けて1フレーム分移動する（move()のXZ方向移動ロジックを流用）。
    // arrivalRadius以内に到達していれば何もせず true を返す。
    bool moveToward(const Vector3& target, Physics* physics, float deltaTime,
                    float arrivalRadius = 1.0f);

    // --- ヘルス / 死亡 ---
    void setHealth(float v);          // クランプして設定。0以下への遷移で Died を発火
    void takeDamage(float n);         // setHealth(Health - n)
    bool isDead() const { return m_dead; }
    // 死亡演出を開始し、死亡後の経過時間を更新する
    void updateDeath(float dt, Physics* physics);
    bool isRespawnReady() const;
    // Ragdollへ遷移する。死亡・衝撃の演出は各ボディパーツを物理駆動する。
    void enterRagdoll(Physics* physics, float impactStrength = 0.0f);
    // RagdollからRecoveringへ遷移する。Normal化は物理的upright後に一度だけ行う。
    void recoverFromRagdoll(Physics* physics);
    State getState() const { return m_state; }
    bool isRagdoll() const {
        return m_state == State::Ragdoll || m_state == State::Recovering;
    }
    bool isRecovering() const { return m_state == State::Recovering; }
    bool isClimbing() const {
        return m_state == State::ClimbingUp ||
            m_state == State::ClimbingDown;
    }
    // Network replication applies an authoritative Ragdoll/Recovering
    // transition without inventing a local impact.
    void setRagdollStateForReplication(bool ragdoll, Physics* physics);

    // --- アニメーション再生 ---
    // Animationインスタンスを再生する（先頭から）
    void playAnimation(std::shared_ptr<Animation> animation);
    void setWalkAnimation(const std::shared_ptr<Animation>& animation);
    void setJumpAnimation(const std::shared_ptr<Animation>& animation);
    void setEquipAnimation(const std::shared_ptr<Animation>& animation);
    std::shared_ptr<Animation> getWalkAnimation() const { return m_walkAnimation.lock(); }
    std::shared_ptr<Animation> getJumpAnimation() const { return m_jumpAnimation.lock(); }
    std::shared_ptr<Animation> getEquipAnimation() const { return m_equipAnimation.lock(); }
    const std::string& getWalkAnimationPath() const { return m_walkAnimationPath; }
    const std::string& getJumpAnimationPath() const { return m_jumpAnimationPath; }
    const std::string& getEquipAnimationPath() const { return m_equipAnimationPath; }
    void setWalkAnimationPath(const std::string& path);
    void setJumpAnimationPath(const std::string& path);
    void setEquipAnimationPath(const std::string& path);
    void remapClonedInstances(const CloneRemap& map) override;
    void collectInstanceReferences(std::vector<InstanceReference>& out) override {
        out.push_back({getWalkAnimation(), "Animation", "Humanoid.WalkAnimation",
            [this](std::shared_ptr<Instance> v) { setWalkAnimation(std::dynamic_pointer_cast<Animation>(v)); }});
        out.push_back({getJumpAnimation(), "Animation", "Humanoid.JumpAnimation",
            [this](std::shared_ptr<Instance> v) { setJumpAnimation(std::dynamic_pointer_cast<Animation>(v)); }});
        out.push_back({getEquipAnimation(), "Animation", "Humanoid.EquipAnimation",
            [this](std::shared_ptr<Instance> v) { setEquipAnimation(std::dynamic_pointer_cast<Animation>(v)); }});
    }
    void pauseAnimation();
    void stopAnimation();
    void setAnimationSpeed(float speed);
    bool isAnimationPlaying() const { return m_animPlaying; }

    // 毎フレーム呼び出し、再生中Animationのトラックを評価して対象Cubeのcframeを更新する
    void updateAnimation(float dt);

    // メインループから毎フレーム1回だけ呼ぶ。ツリーを再帰的に辿り、見つけた全Humanoidの
    // 死亡・Ragdoll復帰・Animationを更新する(ParticleEmitter::updateAllと同じ木構造走査パターン)
    static void updateAll(Instance* root, float dt, Physics* physics);
    // Workspaceが登録時に集めたHumanoidへ適用する(全ツリー走査なし)。更新中の付け替え・破棄に
    // 備え、先にshared_ptrへ控える。
    static void updateAll(const std::vector<Humanoid*>& humanoids, float dt, Physics* physics);

    // 一人称視点かどうかをUser側から渡し、身体パーツの透明化/復元を行う
    void updateFirstPersonState(bool wantsFirstPerson);

    bool isInFirstPerson() const { return isFirstPerson; }
    Vector3 getRootWorldPosition() const;
    Vector3 getHeadWorldPosition() const;

    // ボディパーツを Root の相対位置へ配置する（Free モードの追従でも使用）
    void applyBodyAnimation(bool leftArmRaised, bool rightArmRaised,
                             float deltaTime = 1.0f / 60.0f);

    // ネットワーク予測リプレイ専用: 移動アニメーションの内部補間状態を退避/復元する
    // (通常のゲームプレイでは使わない。move()の呼び出し前後で状態を巻き戻すために必要)
    float getWalkCycle() const { return walkCycle; }
    void  setWalkCycle(float v) { walkCycle = v; }
    Vector3 getCurrentMoveDir() const { return currentMoveDir; }
    void  setCurrentMoveDir(const Vector3& v) { currentMoveDir = v; }
    Vector3 getSmoothedHeadingDirection() const { return m_smoothedHeadingDirection; }
    void  setSmoothedHeadingDirection(const Vector3& v) { m_smoothedHeadingDirection = v; }
    bool  getIsGrounded() const { return isGrounded; }
    void  setIsGroundedForReplication(bool v) { isGrounded = v; }
    void  setSeatedForReplication(bool v) { m_seated = v; }
    void setRagdollStateForReplication(bool v);

private:
    struct Pose {
        float leftArm;
        float rightArm;
        float leftLeg;
        float rightLeg;
    };

    struct SavedRagdollBindPose {
        std::weak_ptr<BaseCube> body;
        CFrame relativeToRoot;
    };

    float walkCycle = 0.0f;
    // Jump shoulder animation is an explicit signed scalar shared by both
    // shoulders.  It is never reconstructed from a quaternion.
    float m_jumpShoulderAngle = 0.0f;
    Vector3 currentMoveDir;
    bool m_hasWalkInput = false;
    Vector3 m_smoothedHeadingDirection;
    bool isGrounded = true;
    bool m_dead = false;
    State m_state = State::Normal;
    float m_deathElapsed = 0.0f;
    float m_ragdollStableTime = 0.0f;
    float m_recoveryElapsedTime = 0.0f;
    float m_recoveryGroundedTime = 0.0f;
    float m_recoverySupportY = 0.0f;
    Vector3 m_recoverySupportNormal = Vector3(0.0f, 1.0f, 0.0f);
    std::string m_recoverySupportInstancePath;
    float m_recoveryUprightStableTime = 0.0f;
    float m_recoveryFallbackStableTime = 0.0f;
    float m_lastImpactStrength = 0.0f;
    float m_lastValidYawDegrees = 0.0f;
    float m_recoveryYawDegrees = 0.0f;
    bool m_invalidRagdollSettingsReported = false;
    bool m_hasLastValidYaw = false;
    bool m_recoveryYawValid = false;
    bool m_recoverySupportValid = false;
    bool m_recoveryFinalNormalizationApplied = false;
    bool m_recoveryUprightStableReported = false;
    bool m_recoveryFallbackReported = false;
    bool m_recoveryMissingBodyReported = false;
    bool m_recoveryDiagnosticPendingPhysicsLog = false;
    std::uint64_t m_lastRagdollUpdateInvocation = 0;
    std::uint32_t m_ragdollUpdatesThisInvocation = 0;
    bool m_hasLastRagdollUpdateInvocation = false;
    PhysicsLockFlags m_savedRootLockFlags = PhysicsLockFlags::None;
    bool m_savedRootLockFlagsValid = false;
    bool m_savedRootGyroYEnabled = false;
    float m_savedRootGyroYTarget = 0.0f;
    bool m_savedRootGyroYStateValid = false;
    std::vector<std::pair<std::weak_ptr<BaseCube>, bool>> m_savedCollisionModes;
    std::vector<SavedRagdollBindPose> m_savedRagdollBindPoses;
    bool m_hoverSuppressedForJump = false;
    // Landing hover may resume above HipHeight to brake a fall. A ground jump
    // must remain locked until the descending Root actually reaches its
    // authored Root-to-support distance.
    bool m_groundJumpRearmPending = false;
    // Jumpまたは地面到達でTruss制御を脱出した後、RootがTrussのAABBを
    // 離れるまで重力無効化・昇降Forceへの再入場を防ぐ。
    bool m_trussControlSuppressed = false;
#ifdef _DEBUG
    std::uint64_t m_lastGroundDebugTick = 0;
    bool m_hasGroundDebugTick = false;
#endif

    // 兄弟パーツは親Modelのchildrenが所有し、Humanoidは非所有参照だけを保持する
    std::weak_ptr<BaseCube> m_root;
    std::weak_ptr<BaseCube> m_torso;
    std::weak_ptr<BaseCube> m_head;
    std::weak_ptr<BaseCube> m_leftArm;
    std::weak_ptr<BaseCube> m_rightArm;
    std::weak_ptr<BaseCube> m_leftLeg;
    std::weak_ptr<BaseCube> m_rightLeg;
    std::weak_ptr<Gyro> m_rootGyro;

    // --- 固定step制御 ---
    bool m_tickControlled = false;
    std::optional<HumanoidControlInput> m_controlInput;
    bool m_jumpRequested = false;
    bool m_standUpRequested = false;
    ControlStepCallback m_controlStepCallback;

    // --- Seat(着席) ---
    bool m_seated = false;
    std::weak_ptr<Seat> m_seat;
    std::shared_ptr<Weld> m_seatWeld;
    // Seatの既定着席位置へテレポートして着席し、Weldで固定する(Seat::sitから呼ばれる)
    friend class Seat;
    void sitOn(std::shared_ptr<Seat> seat, Physics* physics);
    // 着席時のRoot中心の、座面からの高さ
    float seatedRootHeight(const BaseCube& root) const;

    std::shared_ptr<Animation> m_currentAnim;
    std::weak_ptr<Animation> m_walkAnimation;
    std::weak_ptr<Animation> m_jumpAnimation;
    std::weak_ptr<Animation> m_equipAnimation;
    std::string m_walkAnimationPath;
    std::string m_jumpAnimationPath;
    std::string m_equipAnimationPath;
    float m_animTime = 0.0f;
    bool  m_animPlaying = false;
    bool  m_bodyPoseUpdatedThisFrame = false; // このフレームでapplyBodyAnimation()が(呼び出し元を問わず)実行されたか。
                                               // updateAnimation()冒頭で毎フレーム消費し、falseならアイドルポーズへフォールバックする

    bool isFirstPerson = false;
    bool bodyColorsSaved = false;
    Color4 savedTorsoColor;
    Color4 savedHeadColor;
    Color4 savedLeftArmColor;
    Color4 savedRightArmColor;
    Color4 savedLeftLegColor;
    Color4 savedRightLegColor;

    Pose computePose(bool leftArmRaised, bool rightArmRaised) const;
    const AnimationClip& resolveWalkClip() const;
    std::shared_ptr<Motor6D> findJointMotor(const std::string& jointName) const;
    void setJointTransform(const std::string& jointName, const CFrame& transform);
    std::vector<std::shared_ptr<BaseCube>> collectCharacterBodies() const;
    Vector3 setHoverForces(Physics* physics, bool enabled, const Vector3& acceleration);
    void setCharacterGravity(Physics* physics, bool enabled);
    void setClimbForces(
        Physics* physics,
        bool enabled,
        const Vector3& targetVelocity
    );
    void cancelCharacterDescent(Physics* physics);
    // Returns the mass-weighted vertical landing impact speed remaining after
    // the ordinary landing-capture braking distance.  This keeps the
    // ImpactRagdollThreshold speed-compatible while preserving the energy
    // that dynamic hover capture would otherwise remove before contact.
    std::optional<float> getLandingImpactEquivalentSpeed(
        Physics* physics,
        float maximumNetUpwardAcceleration,
        float ordinaryCaptureDistance,
        const Vector3& supportVelocity
    ) const;
    bool sampleGround(Physics& physics, const BaseCube& root, float distance,
                      ShapeCastHit& hit) const;
    void updateGroundHover(Physics* physics, const std::shared_ptr<BaseCube>& root);
    // LeftLeg/RightLegのどちらかが足元で何かに接触しているか(ジャンプ許可判定用)
    bool isLegTouching(Physics* physics) const;
    void updateRagdoll(float dt, Physics* physics);
    void updateRagdollRecovery(float dt, Physics* physics);
    void finalizeRagdollRecovery(Physics* physics, const char* recoveryReason);
    void beginRagdollRecovery(Physics* physics);
    void saveRagdollBindPose();
    void logRagdollRecoveryRigState(Physics* physics, const char* phase) const;
    bool hasRagdollSupport(Physics* physics) const;
    bool findRootSupport(
        Physics* physics,
        float yawDegrees,
        float& supportY,
        Vector3* supportNormal = nullptr,
        std::string* supportInstancePath = nullptr
    ) const;
    bool findRagdollRecoverySupport(
        Physics* physics,
        float& supportY,
        Vector3* supportNormal = nullptr,
        std::string* supportInstancePath = nullptr
    ) const;
    void setMotor6DConstraintsEnabled(bool enabled);
    void setBallSocketConstraintsEnabled(bool enabled);
    void setRagdollConstraintsEnabled(bool enabled);
    void restoreRagdollCollision();
};
