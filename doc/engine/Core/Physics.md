# Physics

`include/Core/Physics.hpp`

Box3Dを使った剛体物理シミュレーション。Cubeへのbody割り当て、固定ステップ、raycast、constraintを担当する。

## メンバ変数

| 変数 | 型 | 説明 |
|---|---|---|
| `m_backend` | `unique_ptr<IPhysicsBackend>` | 現行のBox3D backend |

## メソッド

| メソッド | 説明 |
|---|---|
| `init()` | Box3D backendを初期化 |
| `createActor(cube)` | Cubeに対応するBox3D body/shapeを生成 |
| `recreateActor(cube)` | サイズ変更時にアクターを再構築 |
| `removeCube(cube)` | アクターをシーンから削除・メモリ解放 |
| `update(workspace, dt)` | 物理ステップを進め、全キューブの `syncPhysics()` を呼ぶ |
| `raycast(origin, direction, maxDistance, hitResult, ignoreActor)` | 光線と物理シーンの交差判定 |
| `getBodyMass(cube)` | 現在のnative body massをread-onlyで取得。不正body/massはpath付きで報告 |
| `getAngularVelocity(cube)` | native bodyの角速度をread-onlyで取得。body未接続時はゼロ |
| `consumeContactImpact(cube)` | 前回physics update以降のCube単位最大contact impactを返して消費。Box3Dはnormal impulseを優先し、無い場合はnormal approach speedをstud/s相当へ換算 |

`createActor` は `PhysicsActorCreationResult` を返す。無効な記述、他の world の所有、
native body、通常 shape、touch sensor の生成失敗を区別する。すべての shape が生成された後に
body の handle と所有者を確定する。途中で失敗した場合は仮 body を破棄する。
Workspace の登録処理は所属中の Cube を成功まで保持し、失敗時は 250ms から最大 2 秒まで
間隔を延ばして再試行する。同じ失敗の診断は連続中に一度だけ出し、成功時に解除する。
生成待ち Cube を参照する制約は、必要な body が揃うまで接続を保留する。

## RaycastHit 構造体

```cpp
struct RaycastHit {
    bool hit;
    float distance;
    Vector3 position;
    Instance* instance;
};
```

## フレームループ内での動作

```
Physics::update(workspace, dt)
  1. pendingInstances を走査して createActor()
  2. Box3Dの固定ステップを進める
  3. Gyro等のconstraint制御を適用する
  4. 各 BaseCube::syncPhysics() で位置・回転を取り込む

Weld assembly の body 原点と member のワールド CFrame は別概念である。外部 API は member ワールド姿勢を基準にし、body 原点への変換は backend 内部だけで行う。Topology/形状変更は固定ステップ前にまとめ、rebuild 前の姿勢・速度・sleep 状態を保持する。NoCollision は指定 pair のフィルタだけを変更する。
```

Box3D worldは内蔵スケジューラを使用する。worker数は論理プロセッサ数の半分を目安に、呼び出し元threadを含む2〜4へ制限する（単一論理プロセッサでは1）。Box3Dの推奨どおり効率コアやSMTを無制限に使用せず、小規模sceneのtask scheduling overheadを抑える。

## Joint 生成失敗

Rope、Spring、PrismaticConstraint、Rod、BallSocket、Motor、Motor6D の
Box3D joint 生成が失敗した場合、制約の型とパス、両端点のパスと body ID を報告する。
同じ端点・body・Attachment・設定での生成は失敗状態が続く間は再試行しない。
設定が連続して変化する場合も、失敗が続くと再試行間隔を最大1秒まで延ばす。
成功時には間隔をリセットする。
入力変更、無効化と再有効化、Workspace の離脱と再登録で再試行できる。
body の生成待ちは joint 生成失敗として記録しない。Weld で同じ body に属する
端点には従来どおり論理 handle を割り当てる。

失敗記録は制約を弱参照し、制約の破棄、解除、または物理 world のクリア時に除去する。
回帰テスト `--joint-creation-failure-regression` は world 単位で生成失敗を注入し、
反復更新、入力変更、無効化、body 再構築、共有 body を確認する。

`syncAllCubes()`はBodyEntryに保持した共有body状態を使い、Cubeごとの全Body再検索を行わない。単独Anchored Cubeは最後にnative bodyへ送ったworld CFrameと現在値が同一ならBox3Dへのtarget transform更新を省略する。親Spatialの移動等でworld CFrameが変わった場合は次の同期で更新する。Weld共有bodyとdynamic bodyは従来どおりnative bodyを正としてmember姿勢を反映する。

連続移動の kinematic target は固定ステップのコールバック後、Humanoid の接地判定前に適用する。移動中の姿勢は native body から読み戻し、最後のステップの次で並進・角速度を止める。支持面の shape cast は Box3D の接触点速度を返す。Humanoid の支持点反力・床相対慣性制御は `RCBN_BETA_CHARACTER_INERTIA=1` で有効化する（既定1）。動的足場が下から支えられている場合は `isSupportedFromBelow()` によりキャラクター側の沈み込み・歩行減衰を防ぎつつ、足場への反力は足場単体の点有効質量でスケーリングしてフリングを防止する。

浮力処理は、登録済みLiquidCubeがない固定ステップでは即時終了する。LiquidCubeの波面平面とworld AABBを固定ステップごとに一度だけ構築し、Dynamic BodyはBodyEntryをBody IDごとに一度だけグループ化する。各memberとLiquidCubeのworld AABBが交差した場合だけ、MeshCubeを含む動的頂点vectorで正確なpolyhedron clippingを行う。狭域計算の作業vectorはcapacityを再利用するが、MeshCubeの頂点数に固定上限は設けない。

有効なForceが存在しない固定ステップでは、Force/維持速度処理もBody間の探索を行わず終了する。Forceがある場合も、BodyEntryをBody IDごとに一度だけ集約し、その状態を加算Force適用とMaintainVelocity復元で共有する。従来のBodyごとの全BodyEntry再探索によるO(N²)経路は使用しない。YawForce診断もBody状態から対応インデックスを直接参照し、`m_yawForceDiagnostics`全体をBodyごとに走査しない。CharacterRigのR6 body収集は同じModelについて固定ステップ内で一度だけキャッシュする。物理姿勢の読み戻しでは、子を持たないleaf Cubeに対して`Spatial::setWorldCFrame()`の子孫姿勢保存・ソート経路を使わず、直接CFrameをcommitする。固定ステップ上限を超えた場合の安全装置警告は、継続中に毎フレーム出力せず、発生状態への遷移時だけ出力する。

Gyroは単一Partのworld角度をX/Y/Z軸ごとに独立制御する。各軸の目標角、最大トルク、最大角速度は
Gyro Instanceが保持し、Box3D backendは有効な軸だけへPD制御トルクを加える。

## キャラクター衝突グループ（Box3D）

`Humanoid`を直接の子に持つ`Model`は衝突グループを持ち、同じグループのBaseCube同士は`customFilter`で衝突を抑止する（BallSocketで接続されたペアなどは例外）。`customFilter`はシェイプの`userData`を`dynamic_cast`でBaseCubeか確認してから読む。地形シェイプの`userData`はBaseCubeではない`Instance`のため、型を確認せずに読むと地形との衝突が確率的に無効になる。

グループが変わる（子のreparent、Humanoidの追加・削除など）と`refreshCollisionFilter`が呼ばれる。Box3Dの`b3Shape_SetFilter`は`filter`が同一だと何もしないが、グループは`customFilter`側にあり`filter`自体は変わらないため、`forceShapeRefilter`が別の値を経由して戻し、既存の接触の破棄とペアの再判定を起こす。

## コリジョングループ（Box3D）

`System`がグループ名一覧とグループペアの衝突可否マトリックスを保持し、`BaseCube.CollisionGroup`（既定値`"Default"`）で各パーツの所属グループを指定する。`Box3DPhysicsBackend::customFilter`が`CollisionGroupSnapshot`を参照して物理応答（反発）のみを制御し、`Touched`/`TouchEnded`や`Raycast`には影響しない。

## 依存関係

- Box3D
- `BaseCube`, `Vector3`, `Material`, `PhysicsConstraint`

## 使われる場所

- `main.cpp` でフレームごとに `update()` を呼ぶ
- `User::processInput()` がジャンプ判定などに `raycast()` を使用
- `Workspace::setPhysicsEngine()` で接続される
