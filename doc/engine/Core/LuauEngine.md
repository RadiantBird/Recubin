# LuauEngine

## System extensions

`IO` exposes `ReadText`, `ReadBytes`, `WriteText`, `WriteBytes`, `AppendText`, `AppendBytes`, `Exists`, `IsFile`,
`IsDirectory`, `List`, `CreateDirectory`, `Copy`, `Move`, `Remove`, and `RemoveTree`. Read operations return
content/status; mutating success returns `true`; permission, invalid-path, and I/O failures raise Luau errors.
Relative paths stay under the portable root; `..` and symlink escapes are rejected. Only External permission allows
explicit absolute paths. `RemoveTree` protects the portable root, home, and filesystem/drive roots. IPC exposes Connect,
Send, Receive, Close as a stub; disabled permission is an authorization error and enabled calls return not-implemented.
TextFile.Content is capped at 128 MiB and does not require IO.

`Program`（[Program](../Instances/Program.md)）のメソッド`Start/Call/Send/Receive/Connect/Disconnect/Close`は
`EnableIPCAPI`が必要。`Call`/`Close`は`FindPath`と同様にコルーチンをyieldし、`update()`先頭の
`pollProgramRequests()`が応答・タイムアウト・終了を検出して再開する（失敗は`lua_resumeerror`によるLuauエラー）。
待機中は`Script::WaitingForPath`/`EngineTask::waitingForPath`を「非同期待機中」として流用する。
`cancelAllTasks()`は待機コルーチンを破棄し、全Programのプロセスを強制終了する。
`Instance.new`は`luaCreatable=false`のPhysicalFileInstance（TextFile/Program）を拒否する。

Systemの拡張権限に応じてRuntimeFileSystemをバインドする。`TextFile.Content`はI/O API権限なしで利用できる。
`IO` APIは`EnableIOAPI`、`IPC` APIは`EnableIPCAPI`が無効な場合、Luau実行時エラーを返す。

`include/Core/LuauEngine.hpp`

Luau スクリプティングランタイム。C++ の Instance 階層を Luau 側に公開し、コルーチンベースの `wait()` に対応する。

## コンパイル

スクリプトは `LuauCompile::compile` で bytecode にする。既定の最適化レベルは 2。実行時は `luaL_sandboxthread` で `safeenv` になるため、`Global.Field` は `GETIMPORT` でロード時に一度だけ解決されうる。

ライブ値、またはアクセスごとに新しい値を返すフィールドを持つグローバルは `mutableGlobals` に入れる。対象は Instance グローバル（`workspace`、`script`、`System`、`system`、`User`、`ChatService`、`setGlobalInstance` 名）と `Vector3`。`Vector3.zero` はアクセスごとに独立した mutable userdata を返す。

エンジンが上書きした `assert` と `tostring` は `disabledBuiltins` に入れ、`safeenv` 下の FASTCALL で Luau 組み込みへ飛ばないようにする。Packager も同じ規則でコンパイルし、対象シーンの Workspace 名を `mutableGlobals` に渡す。

## メンバ変数

| 変数 | 型 | 説明 |
|---|---|---|
| `L` | `lua_State*` | Luau VM |
| `workspace` | `Workspace*` | スクリプトが参照するワークスペース |
| `currentScript` | `static Script*` | 現在実行中のスクリプト |
| `DispatchTable` | `static unordered_map<string_view, unordered_map<string_view, GetterFunc>>` | クラス名 → プロパティ名 → ゲッター関数 |
| `SetterTable` | `static unordered_map<string_view, unordered_map<string_view, SetterFunc>>` | クラス名 → プロパティ名 → セッター関数 |

## 型エイリアス

```cpp
using GetterFunc = function<int(lua_State*, Instance*)>;
using SetterFunc = function<int(lua_State*, Instance*)>;
```

## メソッド

| メソッド | 説明 |
|---|---|
| `setBindings(instance)` | Instance を Luau のユーザーデータとしてスタックに積む |
| `setGlobalInstance(name, instance)` | Luau グローバル変数として Instance を公開 |
| `execute(script)` | Script を 1 回実行（コルーチンとして起動） |
| `executeWorkspaceScripts()` | Workspace 内の有効な Script をすべて実行 |
| `setWorkspace(ws)` | Workspace を設定 |
| `update(deltaTime)` | 待機中コルーチンを再開 |

Luau の Instance userdata は `weak_ptr` のままにする。userdata を作るとき、エンジンは
その Instance 自身を強参照で保持し、`Parent = nil` の親が子を解放しても、子の userdata
が生きている間は子を使えるようにする。最後の userdata destructor で保持を外す。
`Destroy` は明示的な破棄としてこの保持を無効にする。Luau は metatable の `__gc` を呼ばないため、
`lua_newuserdatadtor` の destructor が参照数を戻す。

Signal / Connection の userdata も `lua_newuserdatadtor` で `shared_ptr` を解放する。
`Connect`、`Once`、`Until`、`Disconnect` のメソッドクロージャは元の userdata を保持する。
メソッドだけを保存した場合も、クロージャの寿命中は対象を参照できる。
`Until` は接続前に有効な Event userdata と callback 関数を検証する。
破棄済み Event や他の Instance を渡すと Luau エラーになる。

## DispatchTable の構造

```
DispatchTable["BaseCube"]["Position"] = getter lambda
DispatchTable["BaseCube"]["Color"]    = getter lambda
DispatchTable["Decal"]["TextureID"]   = getter lambda
...
```

`__index` / `__newindex` メタメソッドがクラス名で二段階ルックアップして適切な getter/setter を呼ぶ。

## Luau バインディング一覧

| Luau 側 | C++ 側 |
|---|---|
| `instance.Name` | `Instance::Name` |
| `instance:FindChild(name)` | `Instance::getChild()` |
| `instance:GetParent()` | `Instance::Parent` |
| `cube.Position` | `BaseCube::cframe.Position` |
| `cube.Color` | `BaseCube::Color` |
| `decal.TextureID` | `Decal::TextureID` |
| `game:add(className)` | `LuauEngine::global_add` |
| `print(msg)` | `Logger` 経由でコンソールへ |
| `wait(seconds)` | コルーチンを yield |
| `task.wait(seconds)` / `task.spawn(function)` | `wait` とエンジン管理コルーチン |

`Instance:WaitChild(name, timeout?)` は直下の子が存在すれば即座に返す。未生成の場合、
Script または `task.spawn` / `task.delay` のコルーチンを停止し、子の出現時にその子を返して再開する。
秒単位のタイムアウトを指定した場合は、時間切れで `nil` を返す。待機対象が失われた場合も `nil` を返す。
Signal コールバックなど、エンジンが待機を管理できないコルーチンでは、未生成の子を待とうとすると実行時エラーになる。

## wait() の仕組み

```
wait(2.0) 呼び出し
  → Script::Sleeping = true, SleepRemaining = 2.0
  → lua_yield()

毎フレーム update(dt):
  → 全 Sleeping スクリプトの SleepRemaining -= dt
  → 0 以下なら lua_resume() でコルーチン再開
```

## 実装ファイルの分割

`LuauEngine` クラス自体は `src/Core/LuauEngine.cpp` に加え、以下の翻訳単位に実装が分割されている（別クラスではない）。

| ファイル | 内容 |
|---|---|
| `src/Core/LuauEngine_Dispatch.cpp` | `InitDispatchTable_Base/World/Physics/Misc/GUI` / `InitSetterTable_*` の実装。`DispatchTable`/`SetterTable` へクラス別プロパティ getter/setter を登録する |
| `src/Core/LuauEngine_Math.cpp` | `Vector3` / `Vector2` / `Color4` / `Quaternion` / `CFrame` の Luau メタメソッド（`__index`, `__add`, `__mul` 等）とコンストラクタ実装 |

## 依存関係

- Luau SDK
- `Instance`, `BaseCube`, `Script`, `Workspace`, `Vector3`, `Vector2`, `Quaternion`, `CFrame`, `Color4`, `Logger`
- `PropertyRegistry`（`applyToDispatch()` 経由で PropertyRegistry 管理クラスの getter/setter が `DispatchTable`/`SetterTable` に配線される）
- `RCBNScriptSignal`（Signal/Connection バインディング）
