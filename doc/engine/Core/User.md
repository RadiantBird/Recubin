# User

## Character の Workspace

`getCharacterWorkspace()` は Character の最寄りの祖先 Workspace を返す。`moveCharacterToWorkspace()` は
Weld を同期してワールド CFrame を維持したまま移動する。同じ Workspace は成功する no-op とし、Character が
一時的に Workspace 外にある場合は自動追従を行わない。Play 中のアクティブ Workspace は Character の所属先に
自動追従する。Play 中かつ Character モードでは `User.Camera.Workspace` も同じ所属先へ追従する。
Character が Workspace 外にある間は Camera 参照を維持する。Free/Program と Studio 編集中は Camera 参照を
自動変更しない。Free/Program カメラの変換は移動先へテレポートせず、セカンダリ Viewport は指定 Workspace に固定される。

`include/Core/User.hpp`

プレイヤーのカメラ制御とキャラクター操作を担う。使用する視点は`Camera` Instance参照で保持し、Free/Character/Programのモードを持つ。カメラ姿勢とズーム等の視点設定はCamera側にある。

## メンバ変数

### カメラ

| 変数 | 型 | 説明 |
|---|---|---|
| `characterSmoothing` | `float` | 移動方向・向きの補間率。既定値は`0.15`、`1`で補間なし、`0`で目標に追従しない。YAML/Luau入力は`[0,1]`へクランプする |
| `MovementInputEnabled` / `CameraInputEnabled` / `HotkeyInputEnabled` / `ToolInputEnabled` | `bool` | 既定`true`の保存対象カテゴリ。対応する組み込み入力だけを停止し、`User.Input`の生イベントとDirect APIは停止しない |

`Camera` Instanceの`CFrame`/`Position`/`Rotation`が視点姿勢を持つ。回転・ズーム・一人称・CtrlLockの設定も
Camera側に保存する。`Camera.Workspace`は通常は明示参照で、Cameraの座標は親階層に影響されない。
Play中かつ Character モードの `User.Camera.Workspace` はエンジンが Character の所属 Workspace へ合わせ続け、
Properties / Luau / Clear からの書き込みは拒否して警告する。Character モードを抜けた時点の追従先は明示参照として残る。
Programスクリプトは`User.Camera.CFrame`を読み書きする。

視点の正本は active Camera である。Character/Programでは`User.Camera`、
Freeでは保存対象外の内部`User.FreeCamera`を使用する。内部FreeCameraはLuauへ公開しない。
Character カメラを解放して Free へ戻るときは、内部 FreeCamera をその Character カメラの
CFrame から始める。描画先 Workspace もその Character カメラに合わせる。L、Luau の ControlMode、Character 破棄、Studio の Play 停止や編集復帰など、
Character から Free へ戻る通常経路を含む。Program から Free へ入るとき、シーン bind、
およびすでに Free のままの経路では `User.Camera` の CFrame をコピーしない。
Free から Character へ入るときも、内部 FreeCamera の CFrame は `User.Camera` へ書かない。
追従距離は切り替え直前の Free 視点と Root から取り直す。保存済みの遠い `User.Camera` や
`CameraDistance` へ視点を飛ばさない。
速度コピーのトグルは既定オンで、オンのときだけ `User.Camera` の `RotationSpeed`、
`MouseRotationSpeed`、`ZoomSpeed`、`MouseZoomSpeed` を内部 FreeCamera へコピーする。
このトグルは CFrame をコピーしない。Free の移動速度は `User.Speed` のままである。
Free中のマウス回転入力は内部 FreeCamera の `MouseRotationSpeed` を正本とする。
トグルがオンなら `User.Camera` の速度編集を再コピーして操作へ反映し、オフなら内部側の速度を保持する。
FreeからCharacterへ戻るとき、内部FreeCameraの古い感度で`User.Camera`を上書きしない。
`setFreeCameraFrom` の全コピーは「このカメラの視点へ移動」専用に残す。
回転入力は捕捉開始前にアンカー座標を取得し、捕捉中は相対 delta を連続して消費する。
捕捉終了時は相対入力モードを解除する直前にアンカーへ一度だけ復元し、フォーカス喪失時は別ウィンドウへワープしない。
`processInput`はフレーム開始時に
active Camera から姿勢とズーム設定を読み、入力後に Program 以外だけ同じ Camera へ書き戻す。
入力、Primary Viewport、ピッキング、ギズモ、`GetMouseRay`は同じ active Camera を使用する。
Free中に`User.Camera`の姿勢を変更しても表示は切り替わらず、内部FreeCameraの姿勢を変更すると
表示へ反映する。Characterの移動方向も active Cameraの向きから計算する。
Programの姿勢は組み込み入力で上書きしない。
Studioでは起動・編集用Scene読込の完了時にFreeへ切り替える。保存されたControlModeは編集視点を固定しない。
Studio Play 開始時は ControlMode を変更せず、Free のまま Play を始める。
`Camera.Workspace`のLuau APIはWorkspace Instanceまたはnilであり、使用中Cameraの参照がnilなら
No Signalを表示する。

Freeの移動はWASDで前後左右、Q/Eで上下、I/Oとホイールで視線方向へ動く。Ctrl押下中はWASD移動を行わない。
FreeのWASD / Q/E移動は押し始めから加速し、1.5秒後に速度倍率が上がり、上限3.0、停止で1.0へ戻る。
Altは押下の立ち上がりでフリールックを切り替えるトグルである。
CharacterのカメラはRootへ追従し、ビューポート非フォーカスでも生存中は追従を続ける。
`cameraDistance <= firstPersonThreshold`（既定1.5）で一人称になる。
ズームは距離変更で、最小は`minCameraDistance`（既定0.5）。
Fはフォーカス中Viewportの表示カメラを選択Spatialへ寄せる。Ctrl押下中のFは実行しない。

### キャラクター

| 変数 | 型 | 説明 |
|---|---|---|
| `character` | `Model*` | キャラクタールートノード |
| `root` / `torso` / `head` | `Cube*` | 体の各パーツ |
| `leftArm` / `rightArm` / `leftLeg` / `rightLeg` | `Cube*` | 四肢 |
| `walkCycle` | `float` | 歩行アニメーション位相 |

### 入力状態

| 変数 | 型 | 説明 |
|---|---|---|
| `isRightMouseRotating` | `bool` | 右ドラッグ回転中フラグ |
| `lastMouseX` / `lastMouseY` | `double` | 前フレームのマウス座標 |
| `pendingScrollY` | `double` | スクロール量の蓄積値 |

### マウスカーソル

`CursorType` は `Default` または `Type1`〜`Type10` を選択する。各 Type は
`CursorImages` の画像パス（PNG/JPEG/BMP/TGA）、リサイズ後の論理ピクセル単位の `HotspotX/Y`、
長辺の表示サイズ `Size` を持つ。`Size` の既定値は32px、設定範囲は1〜512pxで、画像の縦横比を維持する。
OSのcontent scaleを掛けて物理ピクセルへ変換するため、DPIが異なる環境でも論理サイズを維持する。
ゲーム領域上で選択中の画像をOSカーソルへ適用し、空欄・読込失敗時は標準カーソルへ戻す。
画像のAssetGuard確認、RGBA8読込、bilinear加工、mtimeと設定値による10スロットキャッシュは
`CursorImageProcessor`が担当する。入力バックエンドへは加工済みの物理寸法・Hotspot・RGBA・revisionのみを渡す。

Luauでは `Enum.CursorType.Default` と `Type1`〜`Type10` を使用する。各EnumItemは
`Name`、`Value`、`EnumType`を読み取り専用で持ち、`Enum.CursorType:GetEnumItems()`で列挙できる。
`User.CursorType`は選択値、`User.CursorTypeNSource`は`FileRef`または`nil`、
`User.CursorTypeNContentPath`は読み取り専用の保存パス、`User.CursorTypeNHotspotX/Y`は読み書き可能な
ホットスポット、`User.CursorTypeNSize`は1〜512の整数で読み書き可能な長辺サイズである。
画像はPNG/JPEG/BMP/TGAに対応し、SVGは今回対象外とする。

## 列挙型

```cpp
enum ControlMode { Free, Character, Program }
```

Humanoid死亡中もカメラ入力と`L`キーによるモード切り替えは有効である。Characterではキャラクターを移動・カメラ追従させずその場でカメラを回転し、FreeではWASD/QEで自由移動する。この間、Free移動が死亡ラグドールの姿勢を上書きすることはない。

## メソッド

| メソッド | 説明 |
|---|---|
| `updateVectors()` | `cam.Orientation` からカメラ基底ベクトルを再計算 |
| `processInput(physics)` | active Camera を読み、キーボード・マウス入力で更新し、Program 以外は書き戻す |
| `getActiveCamera()` | Character/Program では `Camera`、Free では `FreeCamera` を返す |
| `setFreeCameraFrom(camera)` | 指定 Camera の姿勢・速度・Workspace を内部 FreeCamera へコピーする。「このカメラの視点へ移動」専用 |
| `copySceneCameraSpeedsToFreeCameraIfEnabled()` | トグルがオンのときだけ、`User.Camera` の回転・ズーム速度を内部 FreeCamera へコピーする。CFrame はコピーしない |
| `setCopySceneCameraSpeedsEnabled(enabled)` | 速度コピートグルを切り替える。オンにしたときは直ちに再コピーする |
| `spawnCharacter()` | キャラクターモデル（Model + Cube 7 体）を生成してワールドへ追加 |
| `despawnCharacter()` | キャラクターを削除してワールドからクリーンアップ |
| `getCursorType()` / `setCursorType(type)` | 使用するカーソル種別を取得・設定 |
| `getCursorImageSlot(index)` | 0-basedスロットの画像パス、ホットスポット、サイズを取得 |
| `setCursorImagePath(index, path)` | スロット画像を設定（空文字でクリア） |
| `setCursorHotspotX/Y(index, value)` | ホットスポットを0以上の整数で設定 |
| `setCursorSize(index, value)` | 長辺の論理サイズを1〜512pxへクランプして設定 |
| `applyCursor(gameplayHovered, contentScale)` | ゲーム領域上なら指定DPI scaleで画像を加工してカーソルを適用し、適用成功時`true` |

## 静的メンバ

| メンバ | 説明 |
|---|---|
| `s_instance` | ローカル User の取得用自己ポインタ |

## キー操作

| キー | 動作 |
|---|---|
| W / A / S / D | 移動（Free: カメラ前後左右、Character: キャラクター移動）。Free では Ctrl 押下中は動かない |
| Q / E | Free カメラの下降 / 上昇 |
| I / O | Free では視線方向の前後移動、Character ではズームイン / アウト |
| 右マウスドラッグ | カメラ回転 |
| スクロール | Free では視線方向の移動、Character ではズーム |
| L | Free / Character モード切り替え |
| LeftCtrl | CtrlLock ON/OFF 切り替え（Character モード） |
| F | CtrlLock オフセット方向（Left / Right）切り替え。Viewport 側の F フォーカスとは別に状態を保持する |
| Space | ジャンプ（Character モード） |
| F8 | gameplay入力中でフォーカスを持ち、テキスト入力中でなく、CameraInputEnabledのときMouseLockを切替 |

## 依存関係

- SDL 入力バックエンド
- `Physics`（ジャンプ判定レイキャスト）
- `Model`, `Cube`（キャラクター構築）
- `Camera`
- `SystemState`（ビューポートフォーカス確認）

## 使われる場所

- Studio / Engine がフレームごとに `processInput()` を呼ぶ
- Primary Viewport と `GetMouseRay` が active Camera の姿勢を参照する
- `ViewportPanel` がギズモ操作時に同じ表示カメラを参照する

## CharacterSmoothing

`CharacterSmoothing` はキャラクターの入力方向と向きが目標へ近づく割合で、`Humanoid::move()`へ渡される。
既定値`0.15`は従来の挙動と同じである。`1`は移動方向と向きを直ちに切り替え、`0`は補間対象を更新しない。
ネットワークではクライアント予測リプレイとホスト側のリモートAvatarシミュレーションにも、対応する
`User` の値を使う。係数は入力パケットに含めず、Hostが生成するリモートUserにはシーン権威の値をコピーする。

## Direct input API

Luauの`ToggleControlMode`、CtrlLock/MouseLockのToggle/Set、`SetMoveDirection`/`ClearMoveDirection`、
`Jump`、終了・ワークスペース要求、`SelectToolSlot(1..10)`、`ActivateTool`は入力カテゴリを迂回する。
`SetMoveDirection`は正規化したワールド方向を継続適用し、zeroまたは非有限値で解除する。`Jump`は次の
`processInput`でPhysicsを使って実行する。`ExitRequested`にlistenerがあれば終了は保留され、
`ConfirmExit`または`CancelExit`で決定する。MouseLockはprimary viewportが有効かつフォーカス中でのみ有効化でき、フォーカス喪失時に解除する。

## Character の Workspace 離脱

所有する Character が Workspace から離脱した場合、User の Character / Humanoid 参照を解除し、Free モードへ移行する。Character の変更時は装備中 Tool の参照と Grip も解除する。
