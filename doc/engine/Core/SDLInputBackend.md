# SDLInputBackend

`include/Core/SDLInputBackend.hpp`

`IInputBackend` の SDL3 実装。`KeyCode` / `MouseButton`（エンジン共通の入力識別子、`include/Core/InputKey.hpp`）を SDL のスキャンコードとマウスボタンへ変換して入力を読み取る。カーソルについては共通Processorが生成したRGBA8データをSDLカーソルへ変換するだけで、アセット読込や画像加工は行わない。`User` はこのインタフェース経由でのみ入力を扱い、SDL に直接依存しない。

## メンバ変数

| 変数 | 型 | 説明 |
|---|---|---|
| `m_windowId` | `SDL_WindowID` | 対象ウィンドウの ID |
| `m_pendingScrollY` | `double` | SDL ホイールイベントで蓄積したスクロール量 |
| `m_pendingRelativeX/Y` | `double` | キャプチャ中の相対マウス移動 |
| `m_captured` | `bool` | 現在カーソルをキャプチャしているか |
| `s_instances` | `static map` | ウィンドウ ID からバックエンドへの対応 |

## メソッド

| メソッド | 説明 |
|---|---|
| `isKeyDown(key)` | `KeyCode` → SDL スキャンコードに変換してキーボード状態を読む |
| `isMouseButtonDown(button)` | `MouseButton` → SDL ボタンに変換してマウス状態を読む |
| `getCursorPos(x, y)` | SDL のカーソル位置を返す |
| `setCursorPos(x, y)` | SDL のカーソル位置を設定する（回転ドラッグ中の再センタリング用） |
| `setMouseCaptured(captured)` | カーソルの非表示・相対マウス入力を切り替える |
| `setCustomCursor(image)` | 加工済み`CursorImageData`をSDLカーソルへ渡す。非0のrevisionだけをキャッシュキーとして再利用し、不正データ・生成失敗時は`false` |
| `consumeScrollDelta()` | 蓄積したスクロール量を返して内部カウンタを 0 にリセット |
| `consumeRelativeMouseDelta(x, y)` | キャプチャ中の相対移動を返して内部カウンタをリセットする |
| `processEvent(event)` | `static`。対象ウィンドウの SDL イベントからスクロール・相対移動・フォーカスを取り込む |
| `setWindow(window)` | 生成し直した SDL ウィンドウへ付け替える |

画像形式、AssetGuard、mtime、DPI、リサイズ、Hotspot変換は`CursorImageProcessor`の責務である。
Processorは物理長辺4096pxを安全上限とし、同一失敗条件をキャッシュして毎フレームの再読込と警告を抑止する。

## 入力フロー

```
SDLInputBackend(window)
  → ウィンドウ ID を登録する

毎フレーム、User が入力を読む前に processEvent()
  → ホイール、相対マウス、フォーカスを蓄積

毎フレーム User::processInput()
  → isKeyDown() / isMouseButtonDown() / getCursorPos() で状態取得
  → consumeScrollDelta() / consumeRelativeMouseDelta() で蓄積値を取り出す
```

相対マウスモードでは User がカーソルワープを行わず、蓄積した `xrel/yrel` をそのまま消費する。
非相対モードでは User が捕捉中にアンカーへカーソルを戻し、SDL の `setCursorPos()` が立てた
ワープ由来イベントの除外フラグで自己入力を1件だけ無視する。

## 依存関係

- SDL3
- `IInputBackend`（実装するインタフェース）, `CursorImageData`, `KeyCode` / `MouseButton`（`InputKey.hpp`）

## 使われる場所

- Studio / Engine がウィンドウ生成後に `SDLInputBackend` を構築し、`User` に渡す
- `User::processInput()` が `IInputBackend&` として参照し、SDL を意識せず入力を読む
