# Event

`include/Instances/Event.hpp`

ツリーに配置してLuauから任意に発火できるカスタムイベント（シグナル）インスタンス。`fire()` 呼び出しで、`Until`系接続で登録された `RCBNScriptConnection`（`Core/RCBNScriptSignal.hpp`）を一括切断する。実際のリスナー管理・引数受け渡しはLuauバインディング層（LuauEngine_Dispatch側）がEvent固有のシグナルを介して行う。

## 継承
`Instance` → `Event`

## メンバ変数

| 変数 | 型 | 説明 |
|---|---|---|
| `m_untilConnections` | `vector<shared_ptr<RCBNScriptConnection>>` | `fire()` 時に切断される接続一覧。Luau が戻り値を保持しなくても発火まで接続を追跡する。 |

## メソッド

| メソッド | 説明 |
|---|---|
| `fire()` | `m_untilConnections` の有効な接続を全て `disconnect()` してからクリア |
| `addUntilConnection(conn)` | 監視対象の接続を追加登録 |
| `getClassName()` | `"Event"` を返す |
| `IsA(name)` | 継承チェーンを含む型チェック |

## 依存関係

- `RCBNScriptSignal` / `RCBNScriptConnection`（`Core/RCBNScriptSignal.hpp`。接続は Signal を弱参照する）

## 継承クラス

なし
