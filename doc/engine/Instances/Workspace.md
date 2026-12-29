# Workspace

`include/Instances/Workspace.hpp`

シーンのルートコンテナ。スクリプトと物理オブジェクトの登録窓口を担う。

## 継承

`Instance` → `Workspace`

## メンバ変数

| 変数 | 型 | 説明 |
|---|---|---|
| `physicsEngine` | `Physics*` | リンクされた物理エンジン |
| `pendingInstances` | `vector<shared_ptr<Instance>>` | 物理アクター未作成のキューブ待機リスト |
| `scripts` | `vector<Instance*>` | 実行対象の Script オブジェクト一覧 |
| `PhysicsSubsteps` | `int` (1..16、既定8) | 1物理step(1/60秒)あたりのソルバーのサブステップ数。YAML保存・Luau読み書き可。Box3Dは関節の硬さを15Hz×サブステップ数で頭打ちにするため、多いほどMotor等の関節が硬くなり、重い車体に軽い車輪を付けても軸が曲がりにくくなる。ソルバーの計算はほぼ比例して増える。範囲外の値は物理更新時に1..16へ丸める |

## メソッド

| メソッド | 説明 |
|---|---|
| `registerScript(s)` | Script を実行リストに追加 |
| `unregisterScript(s)` | Script を実行リストから削除 |
| `registerCube(c)` | BaseCube を pendingInstances に追加 |
| `setPhysicsEngine(physics)` | Physics を接続 |

物理生成に失敗した Cube は所属中だけ待機リストに残る。再試行間隔は 250ms から
最大 2 秒まで延びる。成功時と Workspace からの離脱時に再試行状態を取り除き、
離脱時には待機リストと重複チェック用の集合からも解除する。

`Workspace::cloneTree()` は複製先も `Workspace` 型を維持し、`Name`、`Gravity`、`Wind`、
`PhysicsEnabled`、`PhysicsSubsteps` と子ツリーを複製する。物理エンジン、物理登録待ちリスト、制約待ちリスト、
スクリプト登録などの実行時状態は複製せず、新しい祖先関係により必要な登録が行われる。

Cameraは`Workspace`参照プロパティで描画対象を指定する。Instance階層に置かれた位置とは独立して、
CameraのCFrameはそのWorkspaceに対するワールド姿勢として扱う。Play中かつ Character モードでは
`User.Camera.Workspace` が Character の所属 Workspace へ追従する。Free / Program と Studio 編集中、
および他の Camera Instance の参照は自動変更しない。

## フレンドクラス

`Script` と `BaseCube` は Workspace の登録メソッドに直接アクセスできる。

## 相互作用フロー

```
BaseCube::onAncestorChanged()
  → Workspace::registerCube()      → pendingInstances
                                        → Physics::createActor() [次フレーム]

Script::onAncestorChanged()
  → Workspace::registerScript()    → scripts
                                        → LuauEngine::executeWorkspaceScripts()
```

## Luau Raycast

`workspace:Raycast(origin, direction, maxDistance?, exclude?)` はワールド空間で判定する。
`exclude` には単一の Instance、または Instance の配列テーブルを渡せる。指定した Instance
自身と、その配下にあるすべての `BaseCube` はヒット対象から除外される。たとえば
`{User.Character}` はキャラクター全体を除外する。`direction` は方向だけを表し、到達距離は
`maxDistance` で明示する。

## 依存関係

- `Instance`, `Physics`（前方宣言）

## 使われる場所

- `main.cpp` でシーンロード後に `setPhysicsEngine()` を呼ぶ
- `Renderer`, `LuauEngine`, `EditorManager` がシーンデータのソースとして参照する
