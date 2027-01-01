#pragma once

#include <include/Math/Matrix4.hpp>
#include <include/Math/Quaternion.hpp>
#include <include/Math/CFrame.hpp>
#include <Instances/Instance.hpp>
#include <Instances/Model.hpp>
#include <Instances/BaseCube.hpp>
#include <Instances/Folder.hpp>
#include <Instances/Cube.hpp>
#include <Instances/Cylinder.hpp>
#include <Instances/Sphere.hpp>
#include <Instances/Humanoid.hpp>
#include <Instances/UserInput.hpp>
#include <Core/IInputBackend.hpp>
#include <Core/RCBNScriptSignal.hpp>
#include <Instances/Tool.hpp>
#include <Instances/Camera.hpp>

#include <cmath>
#include <cstdint>
#include <array>
#include <memory>
#include <optional>

struct camera {
    Quaternion Orientation;
    Vector3 Position = Vector3(0, -2, 5); // ただのダミーデータ
};

class Workspace;
class Weld;

class User : public Instance {
public:
    enum class CursorType { Default = 0, Type1, Type2, Type3, Type4, Type5,
                            Type6, Type7, Type8, Type9, Type10 };
    static constexpr std::size_t CURSOR_IMAGE_SLOT_COUNT = 10;
    static constexpr int DEFAULT_CURSOR_SIZE = CursorImageProcessor::DEFAULT_LOGICAL_SIZE;
    static constexpr int MAX_CURSOR_SIZE = CursorImageProcessor::MAX_LOGICAL_SIZE;
    struct CursorImageSlot {
        std::string contentPath;
        int hotspotX = 0;
        int hotspotY = 0;
        int size = DEFAULT_CURSOR_SIZE;
    };
    float speed = 0.25f;
    float rotationSpeed = 1.0f;
    float mouseRotationSpeed = 0.15f;
    // Humanoid::move の移動方向・向き補間率。1.0で補間なし、0.0で目標へ追従しない。
    float characterSmoothing = 0.15f;
    float cameraDistance = 10.0f;
    float zoomSpeed = 0.1f;
    float mouseZoomSpeed = 1.0f; // キーボードより早めに
    float gizmoSize = 0.20f;     // Editorローカル設定。シーン/Luauには保存・公開しない

    // The selected world-space camera.  It is normally a child named Camera.
    std::shared_ptr<::Camera> Camera;
    // Runtime-only free camera. It is not a child and is never serialized.
    std::shared_ptr<::Camera> FreeCamera;

    float movingTime = 0.0f;
    float accelerationDelay = 1.5f;
    float accelerationRate = 0.6f;
    float accelerationMultiplier = 1.0f;
    float maxAccelerationMultiplier = 3.0f;

    bool allowControlModeSwitch = true; // false のとき L キーをブロック
    camera current_camera;

    // 一人称視点
    float firstPersonThreshold = 1.5f; // この値以下のcameraDistanceで一人称視点に入る
    float minCameraDistance = 0.5f;    // processZoomの最小クランプ値（既存の2.0fから変更）

    // CtrlLock(Roblox ShiftLock相当)
    float ctrlLockOffsetDistance = 2.0f;

    camera &cam;
    Vector3 &cpos;
    std::shared_ptr<Model> character = nullptr;     // clone後のキャラクター本体(PlayerCharacter)
    std::shared_ptr<Humanoid> humanoid = nullptr;   // character内から名前解決される

    // User.Input (Roblox UserInputService 相当)。入力供給源を借用してポーリングする
    std::shared_ptr<UserInput> Input;

    // 新しいキャラクター(PlayerCharacter)がspawnされるたび発火する(初回spawn + 全respawn)。
    // Luau側にはキャラクター本体(character, Model)が引数として渡される。
    // respawnを跨いで古いRoot等への参照を握り続けてしまうスクリプト向けに、都度取り直す手段として使う
    std::shared_ptr<RCBNScriptSignal> CharacterAdded;
    std::shared_ptr<RCBNScriptSignal> ExitRequested;

    bool processCameraRotation(bool viewportFocused, float deltaTime, bool builtinInputEnabled = true);
    // Alt トグルのフリールックを許可するか（エディターのGUIタブ中は Alt を吸着の一時オフに使うため止める）
    void setAltLookAllowed(bool allowed) { m_altLookAllowed = allowed; }
    void processZoom(bool keyboardZoomEnabled, bool mouseZoomEnabled, float deltaTime);
    void processMovement(bool viewportFocused, Physics* physics, float deltaTime);
    void processHotkeys(Physics* physics);
    void processToolkeys(bool viewportFocused, bool isGameplayInput, bool wantsTextInput);
    void processMouse(bool isGameplayInput);

    std::string toggleControlMode();
    bool toggleCtrlLock();
    bool setCtrlLockEnabled(bool enabled);
    std::string toggleCtrlLockOffset();
    std::string setCtrlLockOffset(const std::string& side);
    bool toggleMouseLock();
    bool setMouseLockEnabled(bool enabled);
    void setMoveDirection(const Vector3& direction);
    void clearMoveDirection();
    void queueJump();
    void requestWorkspaceSwitch();
    void requestExit();
    void confirmExit();
    void cancelExit();
    bool selectToolSlot(int slot); // 1-based
    bool activateTool();
    bool isExitRequestPending() const { return m_exitRequestPending; }
    bool isMouseLockEnabled() const { return m_mouseLockEnabled; }
    bool isMovementInputEnabled() const { return m_movementInputEnabled; }
    bool isCameraInputEnabled() const { return m_cameraInputEnabled; }
    bool isHotkeyInputEnabled() const { return m_hotkeyInputEnabled; }
    bool isToolInputEnabled() const { return m_toolInputEnabled; }
    void setMovementInputEnabled(bool value) { m_movementInputEnabled = value; }
    void setCameraInputEnabled(bool value) { m_cameraInputEnabled = value; }
    void setHotkeyInputEnabled(bool value) { m_hotkeyInputEnabled = value; }
    void setToolInputEnabled(bool value) { m_toolInputEnabled = value; }
    CursorType getCursorType() const { return m_cursorType; }
    void setCursorType(CursorType type);
    const CursorImageSlot& getCursorImageSlot(std::size_t index) const;
    void setCursorImagePath(std::size_t index, const std::string& path);
    void setCursorHotspotX(std::size_t index, int value);
    void setCursorHotspotY(std::size_t index, int value);
    void setCursorSize(std::size_t index, int value);
    bool applyCursor(bool gameplayHovered, float contentScale = 1.0f);
    void resetInputRuntimeState();

    // 多分このあたりprivateにしたほうが安全だよね。Tool追加/Tool取り除き、って感じ。
    std::shared_ptr<Folder> Inventory = std::make_shared<Folder>(); // ユーザーのインベントリ（アイテムを入れるためのフォルダ）
    std::array<std::shared_ptr<Tool>, 10> Slots = {};
    std::shared_ptr<Tool> currentTool = nullptr; // 現在手に持っているアイテム（スロットから参照）
    std::shared_ptr<Weld> m_toolWeld;
    int currentSlotIndex = -1; // 現在選択されているスロットのインデックス（0-9、-1は未選択）

    enum class ControlMode {
        Free,
        Character,
        Program // Luauがカメラを直接制御する(CameraCFrameプロパティ経由)
    };

    ControlMode getControlMode() const { return m_controlMode; }
    // Character から Free へ戻るときは、内部 FreeCamera を User.Camera の CFrame から初期化する。
    void setControlMode(ControlMode mode);

    // ネットワークレプリケーション用: 直近のprocessCharacterMovement()で使われた移動入力
    // (Clientはこれをそのままホストへ送信し、ホスト側で権威的に再シミュレートする)
    struct MovementInput {
        // Vector3はコンストラクタを持たない集合体(float x,y,z;のみ)のため、
        // 明示的に{}を書かないとゴミ値のまま初期化されてしまう(未送受信時にHumanoid::move()へ
        // ゴミ方向ベクトルが渡り歩き続けてしまうバグの原因になるため必須)
        Vector3 flatForward{}, flatRight{}, targetMoveDir{};
        bool isPressingMove = false;
        bool ctrlLockEnabled = false;
        float forwardAxis = 0.0f, rightAxis = 0.0f;
        bool jumpRequested = false;
        bool standUpRequested = false;
    };
    MovementInput lastMovementInput;

    // ネットワークPeerId(0=ローカル/未接続)。リモートUserはcreateRemoteUserで設定される
    uint32_t peerId = 0;

    Vector3 forward;
    Vector3 right;
    Vector3 up;

    explicit User(std::unique_ptr<IInputBackend> input, bool isRemoteUser = false);
    ~User();

    std::string getClassName() override;
    bool IsA(std::string className) override;
    void addChild(std::shared_ptr<Instance> child) override;
    void setProperty(const std::string& name, const YAML::Node& value) override;
    std::shared_ptr<Instance> clone() const override;

    void updateVectors();
    // ControlMode::Program 用: Luauからカメラを直接設定する
    void setCameraCFrame(const CFrame& cf);
    CFrame getCameraCFrame() const;
    std::shared_ptr<::Camera> getCamera() const { return Camera; }
    void setCamera(const std::shared_ptr<::Camera>& value) { Camera = value; }
    std::shared_ptr<::Camera> getFreeCamera() const { return FreeCamera; }
    std::shared_ptr<::Camera> getActiveCamera() const;
    void setFreeCameraFrom(const ::Camera& camera);
    // トグルがオンのときだけ、シーン User.Camera の回転・ズーム速度を内部 FreeCamera へコピーする。
    // CFrame や距離設定はコピーしない。
    void copySceneCameraSpeedsToFreeCameraIfEnabled();
    void notifySceneCameraSpeedChanged(::Camera* camera);
    bool copySceneCameraSpeedsEnabled() const { return m_copySceneCameraSpeeds; }
    void setCopySceneCameraSpeedsEnabled(bool enabled);
    void recoverFreeCameraWorkspace();
    void followCameraWorkspaceReference(const std::string& previousPath);
    void followCharacterCameraWorkspace();
    void initializeInventory();  // Inventory を User の子として追加（コンストラクタ後に呼ぶ）
    // ホットバー(Slots/currentTool)を全クリアする。シーン再読込の前に呼ぶこと。
    // Userはreloadをまたいで使い回されるため、これを呼ばないと前回シーンの
    // Toolへの参照がスロットに残留し、次のPlayでAddToolが幽霊スロットの後ろに
    // 追加され続ける(Tool増殖・サイレント失敗の原因)。
    void resetToolState();
    // 現在の Inventory を破棄し、未接続の空 Inventory に置き換える。
    // Play/Stop・シーン再読込を跨いで子や Tool 参照を持ち越さないために使う。
    void resetInventory();
    // Inventory直下のToolをホットバーへ同期する。非Toolの子はそのまま保持し、最大10個まで登録する。
    void syncToolsFromInventory();
    // Tool をインベントリに入れ、ホットバーのスロットに登録する。
    // slotIndex<0 のとき先頭の空きスロットを使う。使用したスロット(0-9)を返す。空き無し/無効時は -1。
    int addToolToSlot(std::shared_ptr<Tool> tool, int slotIndex = -1);
    // Tool のツリー上の位置は変更せず、ホットバー内の参照だけをすべて破棄する。
    void removeToolReferences(const std::shared_ptr<Tool>& tool);
    // 名前でスロットを線形探索する。見つからなければ -1。
    int findSlotByName(const std::string& name) const;
    // スロットの Tool を参照する（除去しない）。範囲外/空なら nullptr。
    std::shared_ptr<Tool> getToolInSlot(int slotIndex) const;
    // スロットから Tool を外し、ツリーからもデタッチして返す。装備中なら解除する。範囲外/空なら nullptr。
    std::shared_ptr<Tool> removeToolFromSlot(int slotIndex);
    void processInput(class Physics* physics, float deltaTime, bool viewportFocused,
                      bool viewportHovered, bool isGameplayInput, bool wantsTextInput);
    // searchRoot: StarterCharacterを探す起点(通常はSystem)。Userは自身のParentに必ずしも
    // システムが居るとは限らない(パッケージ済みランタイムではUserがツリーに属さない)ため、
    // 呼び出し元(main.cpp/game_main.cpp)から明示的に渡す
    void spawnCharacter(Instance* searchRoot, class Workspace* workspace,
                        const std::optional<Vector3>& initialPosition = std::nullopt);
    // StarterCharacter(無ければ既定リグを生成)からキャラクターModelを構築して返す。
    // Workspaceへの追加・Humanoid解決は呼び出し元の責任。失敗時は nullptr。
    // spawnCharacter とネットワークのリモートアバター生成(ReplicationManager)が共用する。
    static std::shared_ptr<Model> buildCharacterModel(Instance* searchRoot, const std::string& name);
    // enabled SpawnLocationをfull path順に選び、Rootを上面+HipHeightへ置く。候補なしは(0,100,0)。
    // ローカルUserとReplicationのリモートAvatar生成で共用する。
    static void placeCharacterAtSpawn(
        const std::shared_ptr<Model>& model,
        const std::shared_ptr<Humanoid>& humanoid,
        class Workspace* workspace,
        std::uint32_t spawnPeerId);
    void despawnCharacter();
    // 死亡後の再生成: 元の親(Workspace)を保持してキャラクターを作り直す
    void respawnCharacter();
    // Luauから User.Character に代入されたときの差し替え処理。
    // newCharacter が nullptr なら参照をクリアし ControlMode::Free に切り替える。
    // 旧character自体の破棄・ツリーからの除去は行わない(スクリプト側の責任)
    void setCharacterFromScript(std::shared_ptr<Model> newCharacter);
    // Characterが属する最寄りのWorkspace。未接続時はnullptr。
    Workspace* getCharacterWorkspace() const;
    // CharacterをWorkspace間でワールド姿勢を維持して移動する。
    bool moveCharacterToWorkspace(Workspace& destination);
    static User* getInstance() { return s_instance; }

    // ネットワークのリモートピア用の軽量Userを構築する(NullInputBackend、s_instanceを書き換えない、
    // character/humanoidの構築はしない=呼び出し元(ReplicationManager)の責任)
    static std::shared_ptr<User> createRemoteUser(uint32_t peerId);
    bool applyNetworkIdentity(uint32_t newPeerId);

    // イベントを"消費"するアクセサ（読み取りと同時に内部フラグをリセットする）
    bool consumeExitRequest();
    bool consumeWorkspaceSwitchRequest();

    // カメラ回転ドラッグ中か（右ドラッグ／Altフリールックいずれか）。
    // OSカーソルは非表示のままだが、擬似カーソルの描画位置決定のために公開する
    bool isRotatingCamera() const { return isRightMouseRotating || m_externalDragActive || m_mouseLockEnabled; }
    // カメラ回転ドラッグ中のアンカー位置（ウィンドウクライアント座標）
    void getRotationAnchor(double& x, double& y) const { x = lastMouseX; y = lastMouseY; }

    // セカンダリビューポート等、User外部のカメラがカーソルロック付き右ドラッグを行うためのAPI。
    // アンカー状態を共用するため drawCameraRotationCursor の擬似カーソル表示もそのまま機能する
    void beginExternalCameraDrag();
    void sampleExternalCameraDrag(double& dx, double& dy);
    void endExternalCameraDrag();

    // プライマリのゲームプレイビューポートと、その3D描画に使ったカメラ情報。
    // renderGameGuiが毎フレーム記録し、GetMouseRay（Luau）がGUIと同じ論理座標・
    // projection基準を使う。W/H<=0は未記録を意味する。
    float m_gameVpX = 0.f, m_gameVpY = 0.f, m_gameVpW = 0.f, m_gameVpH = 0.f;
    float m_gameProjectionAspect = 1.f;
    Vector3 m_gameCameraPosition;
    Vector3 m_gameCameraForward{0.f, 0.f, -1.f};
    Vector3 m_gameCameraRight{1.f, 0.f, 0.f};
    Vector3 m_gameCameraUp{0.f, 1.f, 0.f};
    void setGameViewport(float x, float y, float w, float h,
                         float projectionAspect,
                         const Vector3& cameraPosition,
                         const Vector3& cameraForward,
                         const Vector3& cameraRight,
                         const Vector3& cameraUp,
                         double cursorCenterX, double cursorCenterY,
                         bool cursorCenterValid) {
        m_gameVpX = x;
        m_gameVpY = y;
        m_gameVpW = w;
        m_gameVpH = h;
        m_gameProjectionAspect = projectionAspect;
        m_gameCameraPosition = cameraPosition;
        m_gameCameraForward = cameraForward;
        m_gameCameraRight = cameraRight;
        m_gameCameraUp = cameraUp;
        m_gameViewportCursorCenterX = cursorCenterX;
        m_gameViewportCursorCenterY = cursorCenterY;
        m_gameViewportCursorCenterValid = cursorCenterValid;
        // ドック移動・リサイズで中心が変わっても、旧中心との差分をカメラ回転として
        // 解釈しない。MouseLock中は新しい中心へ即座にアンカーを移す。
        if (m_mouseLockEnabled && cursorCenterValid && m_input) {
            lastMouseX = cursorCenterX;
            lastMouseY = cursorCenterY;
            m_input->setCursorPos(lastMouseX, lastMouseY);
        }
    }

private:
    static User* s_instance;

    // 入力供給源（GLFW 等の具体実装を抽象化）
    std::unique_ptr<IInputBackend> m_input;

    // trueの場合、ネットワークのリモートピア用の軽量identityであることを示す(s_instanceを書き換えない)
    bool isRemoteUser = false;

    // キャラクターの移動入力(Humanoidへ渡し、カメラ位置は followCharacterCamera が更新する)
    void processCharacterMovement(Physics* physics, float deltaTime);
    // Character モードの Root 追従。ビューポート非フォーカスでも生存中は続ける。
    void followCharacterCamera();

    // currentTool/Handからleft/rightのarm-raised状態を算出する(processMovement各分岐とprocessCharacterMovementで共用)
    void getToolArmRaiseState(bool& leftArmRaised, bool& rightArmRaised) const;
    void destroyToolGrip();
    bool createToolGrip(const std::shared_ptr<Tool>& tool);

    // 外部からは参照されない内部状態（フレーム間のトグル判定）
    bool lastFKeyPressed = false; // トグル判定用
    bool m_lastEscapeKeyPressed = false;
    bool m_lastF8KeyPressed = false;
    bool m_lastViewportFocused = false;
    bool m_movementInputEnabled = true;
    bool m_cameraInputEnabled = true;
    bool m_hotkeyInputEnabled = true;
    bool m_toolInputEnabled = true;
    ControlMode m_controlMode = ControlMode::Character;
    std::optional<ControlMode> m_lastProcessedControlMode;
    bool m_copySceneCameraSpeeds = true;

    // CtrlLock(Roblox ShiftLock相当)
    bool ctrlLockEnabled = false;
    bool lastCtrlKeyPressed = false;
    bool ctrlLockOffsetRight = true;      // true=右, false=左（Fキーで切替）
    bool lastCtrlLockFKeyPressed = false; // Fキートグル判定（lastFKeyPressedとは別物）

    std::array<bool, 10> lastToolKeyPressed = {};
    bool toolActivated = false; // Toolを持った状態で左クリックを押し続けている状態
    bool wannaExit = false;
    bool wantsSwitchWorkspace = false;
    bool isRightMouseRotating = false;
    double lastMouseX = 0.0;
    double lastMouseY = 0.0;
    bool m_altLookActive = false;  // Alt トグルによるフリールック中か
    bool m_altKeyWasDown = false;  // Alt 押下の立ち上がり検出用
    bool m_altLookAllowed = true;  // false の間は Alt でフリールックを開始しない（開始済みなら解除）
    bool m_externalDragActive = false;  // セカンダリビューポートの独立カメラがカーソルロック中か
    bool m_mouseLockEnabled = false;
    bool m_mouseCaptureApplied = false;
    bool m_hasScriptMoveDirection = false;
    Vector3 m_scriptMoveDirection{};
    bool m_jumpQueued = false;
    bool m_exitRequestPending = false;
    double m_gameViewportCursorCenterX = 0.0;
    double m_gameViewportCursorCenterY = 0.0;
    bool m_gameViewportCursorCenterValid = false;
    CursorType m_cursorType = CursorType::Default;
    std::array<CursorImageSlot, CURSOR_IMAGE_SLOT_COUNT> m_cursorImages{};
    CursorImageProcessor m_cursorImageProcessor;

    void updateMouseCapture(bool restoreCursor = true);
    void applyQueuedJump(Physics* physics);

    Instance* m_lastSearchRoot = nullptr; // spawnCharacter の検索起点を保持（respawn 用）
    class Workspace* m_lastSpawnWorkspace = nullptr;
};
