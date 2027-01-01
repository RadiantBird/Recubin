# EditorManager

`include/Editor/EditorManager.hpp`

全エディタパネルを所有・管理し、ImGui ドックスペースの描画を統括するクラス。

## 列挙型

```cpp
enum class EditorMode { Edit, Play, Pause }
```

## メンバ変数（public）

| 変数 | 型 | 説明 |
|---|---|---|
| `mode` | `EditorMode` | 現在の動作モード |
| `consolePanel` | `unique_ptr<ConsolePanel>` | ログコンソール |
| `hierarchyPanel` | `unique_ptr<SceneHierarchyPanel>` | シーン階層ビュー |
| `propertiesPanel` | `unique_ptr<PropertiesPanel>` | プロパティインスペクタ |
| `contentBrowserPanel` | `unique_ptr<ContentBrowserPanel>` | アセットブラウザ |
| `viewportPanel` | `unique_ptr<ViewportPanel>` | 3D ビューポート |
| `profilerPanel` | `unique_ptr<ProfilerPanel>` | 描画・物理・スクリプトのフレーム時間グラフ |
| `scenePath` | `string` | 保存/読み込み対象のシーンファイルパス（デフォルト: `assets/scenes/test_scene.yaml`） |
| `m_history` | `CommandHistory` | Undo/Redo スタック（各パネルに生ポインタで共有） |

## メソッド（public）

| メソッド | 説明 |
|---|---|
| `render()` | ドックスペース・全パネル `onRender()`・ショートカット処理を行う（メインループから呼ぶ） |
| `setWorkspace(ws)` | Stop 後のリロード時に全パネルの workspace ポインタを一括更新し、history をクリアする。開いている CodeEditorPanel にも同じ workspace を渡し、シーンツリー補完を更新する |
| `isEditMode()` / `isPlayMode()` / `isPauseMode()` | モード確認 |
| `isDirty()` | 未保存変更があるか |
| `markDirty()` | 未保存フラグを立てる |
| `requestSaveDialog(window)` | 未保存確認ダイアログを次フレームで表示するようリクエスト |

## プライベートメソッド

| メソッド | 説明 |
|---|---|
| `renderToolbar()` | Play/Pause/Stop・ギズモモード・オブジェクト追加・Save/Load ボタンを描画 |
| `handleEditorShortcuts()` | Edit モード中のキーボードショートカット処理 |
| `revealSelectedInExplorer()` | Ctrl+F で選択中 Instance を Explorer へ表示する。Play 中も使う |
| `renderSaveDialog()` | 未保存確認モーダルダイアログの ImGui 描画 |
| `saveCurrentScene()` | `SceneLoader::saveScene()` でシーンを保存し `m_isDirty` をクリア |
| `applyTheme()` | 起動時に呼ぶ ImGui カラーテーマ適用 |

## キーボードショートカット

Ctrl+F は Edit と Play の両方で選択中 Instance を Explorer へ表示する。それ以外のシーン編集ショートカットは Edit モードのみとする。

| ショートカット | 動作 |
|---|---|
| `Ctrl+S` | シーン保存（テキスト入力中でも有効） |
| `Ctrl+F` | 選択中 Instance を Explorer で表示。Edit と Play の両方 |
| `Ctrl+Z` | Undo |
| `Ctrl+Shift+Z` | Redo |
| `Backspace` | 選択インスタンスを削除（Viewport 非フォーカス時） |
| `Ctrl+C` | 選択インスタンスをクリップボードへコピー |
| `Ctrl+V` | クリップボードから兄弟として貼り付け |
| `Ctrl+Shift+V` | クリップボードから選択インスタンスの子として貼り付け |
| `1`〜`4` | Basicツールバー表示中、Select／Move／Resize／Rotateを選択（テキスト入力中は無効） |

## ツールバーボタン

Play/Pause/Stop、Select/Move/Resize/Rotate（ギズモモード）、New Cube/New Cylinder/New Prism/New Sphere、Save/Load。  
オブジェクト追加は `CommandHistory` 経由で Undo 対応。名前衝突は連番サフィックスで自動回避。

ツールバーは青系の控えめなガラス調ボタン、2本線の区切り、選択中ツールの強調を使う。ガラスは
暗いbase、上下の明暗差、上部30%のsheen、上端のinner highlight、下辺・右辺の暗いborderで構成し、
文字はこれらの背景層より前面に描画する。Snap は Move／Rotate／Resize の単位付き設定としてまとまり、
Collision Fit は独立した `Fit` 操作として表示する。
既存のドッキング、各ツールのトグル挙動、キーボードショートカットは変更しない。

GUIタブ（`renderToolbarGui()`）は画面GUIの編集用で、表示中だけ `GuiEditState::active` を立てて
ビューポートを画面GUI専用の操作にする。並べるのは次の通りで、処理は `GuiToolbarActions` にまとめる
（いずれも `CommandHistory` 経由で Undo 1回分）。

- TextLabel／TextButton／ImageLabel／ImageButton の追加（Workspace直下の画面中央に追加して選択）
- 基準解像度（`System.BaseResolution`）のプルダウン。16:9 と 4:3 のプリセット
- 揃え（左・左右中央・右・上・上下中央・下）。1つ選択中は画面に、複数選択中は選択全体のAABBに揃える
- 全画面化（Position を原点、Size を画面いっぱいにする）
- 吸着 ON/OFF（`GuiEditState::snap`）

揃えと全画面化は `Locked` の要素を対象にしない。

大きなツールバー群の間には`drawToolbarMajorSeparator()`を置く。このhelperは左右10pxの余白と、
58pxボタン行を基準に中央配置する40pxの暗線＋明線を一体として描画する。Snap内部は線を増やさず、
Move／Rotate／Resize／Fitの間を12pxの余白で分ける。

Dock tabは同じ配色の軽い表現として、暗いinactive tab、明るいactive tab、active時の青白い上端lineを
使う。panel titleはより弱い濃紺のbaseとborderだけに留め、本文背景をガラス化しない。

## パネル間のデータ共有

```
hierarchyPanel->selectedInstance
        ↓（ポインタを共有）
propertiesPanel->selectedInstance  ← 同じ Instance* を参照
viewportPanel->selectedInstance    ← 同じ Instance* を参照してギズモを描画

m_history（CommandHistory）
        ↓（生ポインタで共有）
hierarchyPanel->m_history
propertiesPanel->m_history
viewportPanel->m_history

m_clipboard（shared_ptr<Instance>）
        ↓（生ポインタで共有）
hierarchyPanel->m_clipboard
```

## 依存関係

- ImGui
- `ConsolePanel`, `SceneHierarchyPanel`, `PropertiesPanel`, `ContentBrowserPanel`, `ViewportPanel`
- `ProfilerPanel`, `FrameProfiler`
- `CommandHistory`, `ViewportFocusManager`
- `Workspace`, `User`, `SceneLoader`

## Script / TextFile 補助エディタ

Explorer の `Script` / `TextFile` 行をダブルクリックすると、`EditorManager` が同じ
`MainDockSpace` に `CodeEditorPanel` を追加する。同一 Instance は既存タブを再利用し、
パネルは `weak_ptr` で対象を参照するため、シーン切替・Instance削除後に dangling pointer を残さない。
Script 系タブの本文編集は IntelliLune、TextFile は従来の補助エディタを使う。
Luau Script の補完には、開いている EditorManager の workspace を CodeEditorPanel へ渡す。パネルは workspace を根にしたシーンツリーを作り、子の追加・削除・改名で `getChildrenRevision()` が変わったら再設定する。workspace が無いときはシーンツリーを外し、`RCBN.luah` 側で `workspace` を `Workspace` として宣言する。
JetBrains Mono は `Renderer::init()` で一度だけ読み込み、コード本文と行番号だけへ渡す。
エディタへフォーカスがある間の Ctrl+S は Script の `Source` / 元の `Path`、または TextFile の
RuntimeFileSystem overlay を保存し、通常の Ctrl+S は従来どおり Scene 保存として扱う。コードファイルの
保存では Scene dirty を変更せず、終了時にコード用の未保存確認を別途表示する。
コードエディタにフォーカスがある間は `WantTextInput` が立っていなくてもテキスト入力中として扱い、
Ctrl+Z や Ctrl+F などのシーンショートカットを抑止する。

## 使われる場所

- `Renderer` が `unique_ptr<EditorManager>` として所有
- `Renderer::renderImGui()` から `render()` を呼ぶ

## Character Animation参照migration

- 保存済みSceneのロード後、R6 StarterCharacterかつ
  `character_animation_bindings.version: 1`未記録の場合だけ判定する。
- WalkAnimationが空欄なら、StarterCharacterへ`R6Walk` Animationを追加して
  `assets/anims/r6_walk.rcanim`を参照する。旧headerにWalkパスがあればScene相対から新規則へ変換する。
- 非空のユーザー参照は、未解決・欠損・破損でも変更しない。migration versionだけを記録する。
- migration後にユーザーが参照を差し替えたり削除しても自動挿入しない。
- Treeまたはmetadataを変更した場合はDirtyにするが自動保存しない。無題Scene、非R6、Play snapshot復元は変更しない。
- Fileメニューの`Restore Default Animations`をユーザーが明示実行した場合だけ標準Walk参照を再設定する。
- `migrateCharacterAnimationBindings`はGUIを構築しないTree＋metadataの静的処理で、Editor表示側も同じ結果を利用する。

## 1.0 で閉じる入口

Settings はメニュー項目からフローティングウィンドウを開く。ウィンドウは General / Camera / Gizmo / Editor のタブを持つ。
`RCBN_ENABLE_PROCESS`（既定0）が無効な間は、Settings の Process コンパイラ選択を表示しない。
`RCBN_ENABLE_ROBLOX_CONVERSION`（既定0）が無効な間は、Open ダイアログに `.rbxlx` を出さず、
`.rbxlx` を渡された場合は変換せず理由を表示する。どちらも 1.0 の必須機能ではない。

## Asset基準とSave As

相対パス形式ではFileメニューの`Set Asset Directory...`から現在Sceneの基準フォルダを指定し、
`Repair Asset Paths...`から旧基準の参照を修復する。`RCBN_STORE_ABSOLUTE_ASSET_PATHS`が有効な間は
この2項目を一時的にFileメニューへ表示しない。修復時はプロジェクトルートまたは`assets`ルートを選べる。
`assets/`付き・なし両方の参照形式を解決し、解決できた参照だけを書き換える。未解決参照は保持して一覧表示する。
旧Sceneの基準を自動探索しない。

`Save Scene As...`では、依存アセットを新しい基準へコピーするか、元の基準を参照し続けるか、
キャンセルするかを確認する。コピー時は`SceneAssetCopy`が依存を列挙し、欠落依存を報告して中止する。
同名ファイルはバイト一致時だけ再利用し、異なる内容は上書きせず衝突として扱う。基準外依存は
`external/`へ退避する。コピー後またはScene書込み後に失敗した場合は、作成したファイルと参照、
metadata、Scene pathを元へ戻す。コピーを拒否した場合は旧基準を保持する。相対形式では
相対`assetRoot`、`RCBN_STORE_ABSOLUTE_ASSET_PATHS`有効時はScene保存時に絶対`assetRoot`を記録する。

## Scene Autosave / Crash Recovery

EditorManagerはコンストラクタで明示的なAutosave保存rootを受け取り、AutosaveManagerへ渡す。
Windowsでは`main.cpp`が`GetModuleFileNameW`で取得した実行中の`Recubin.exe`の親ディレクトリを使う。
macOSの平坦portable配布は`.autosave` markerと必須resourceを確認して実行ファイル隣へCWD、設定、
Autosave rootを揃え、開発実行は従来の起動CWDを使う。旧CWD配下のAutosaveは自動移行・候補走査しない。
Edit中の変更は1秒debounceの`recovery.rcbn`と5分周期の世代snapshotへ同期保存し、
正常なScene切替・終了時はlockとrecoveryだけを削除する。起動時に有効な残存lockを検出した場合は
Welcomeより先にRecoveryモーダルを表示し、Recover、Autosaveフォルダー表示、Discardを提供する。
Recoverはrecoveryをsource、lock記録のScenePathをlogical pathとしてtransactional loadし、
正式Sceneファイルを上書きしない。復元の読込成功時はWelcomeを閉じる。Discardはrecoveryだけを破棄し、
元の正式Scene（無題Recoveryなら空の新規Scene）を開いてWelcomeを表示したままにする。
設定ファイルとAutosaveの実I/O失敗は日英のOS標準ダイアログへoperation、絶対path、OS理由を表示する。
Settings ウィンドウの VSync チェックボックスは既定で有効とし、変更時に SDL GPU の表示へ即時適用する。
ラベルは `垂直同期` / `Vertical Sync` で、診断の説明はツールチップに出す。
値は`editor_settings.yaml`の`Preferences.VSync`として保存・復元する。
Settings の Camera タブには速度コピーのトグルを置く。既定はオン。ラベルは
`シーンのカメラの回転・ズーム速度に合わせる` / `Match the scene camera rotation and zoom speeds` とし、
CFrame を合わせない説明はツールチップに出す。値は
`editor_settings.yaml` の `Preferences.CopySceneCameraSpeeds` として保存・復元する。
この設定はエディタ全体であり、シーン別ではない。
Gizmo タブでは `GizmoSize` と衝突フィットの通過距離をテキストボックスで編集する。
通過距離の単位 `studs` はボックスの外に出し、既定は 1 stud で
`Preferences.CollisionFitPassStuds` に保存し、メインと副ビューポートへ反映する。
Editor タブではコードエディタの文字サイズ、インデント幅、スペースインデントを編集し、
文字サイズの単位 `px` もボックスの外に出す。値は開いているすべての CodeEditorPanel へ適用する。
シーンごとの編集カメラ CFrame と Workspace は `editor_settings.yaml` の `SceneCameras` に、
開いている論理シーンパスをキーとして保存する。シーンファイルには書かない。
シーン切替の直前、Studio 終了時、および Play 停止で編集へ戻ったあとに書く。
そのシーンの項目があるときは内部 FreeCamera の CFrame と Workspace を設定から戻す。
Play を Character のまま止めたときは、先に Character カメラ解放として内部 FreeCamera を
その Character カメラの CFrame から始め、その姿勢をシーン別設定へ書く。Play を Free のまま
止めたときは停止直前の内部 FreeCamera 姿勢を保持する。
項目が無い初回は `Preferences.Camera`、それも無ければ Camera 既定姿勢 Position `(0, -2, 5)` で
CFrame を初期化し、Workspace だけ `User.Camera` から一度継ぐ。`User.Camera` の CFrame はコピーしない。
保存 CFrame が壊れているときは、CFrame の復元だけを止め、妥当な Workspace は戻す。
壊れている場合には、Pos / Rot の要素数不足だけでなく、保存値が `float` に変換できない場合も含む。
姿勢だけ `Preferences.Camera` または Camera 既定へ落とし、`User.Camera` の CFrame はコピーしない。
シーン別項目があるときは `Preferences.Camera` で上書きしない。保存失敗はログへ出す。
同一障害の連続表示は抑制し、成功後の再発時は再通知する。

# Play 中の Workspace 追従

Play 中はローカル Character の所属 Workspace が Explorer とアクティブ Workspace の対象になる。
Primary Viewport の描画先は active Camera の Workspace 参照で決まる。Play 中かつ Character モードでは
`User.Camera.Workspace` が Character の所属 Workspace へ追従する。Free / Program と Studio 編集中は
Camera 参照を自動変更しない。Character が Workspace 外にある間は現在の対象と Camera 参照を維持する。
Secondary Viewport は開いた Workspace に固定され、Free/Program カメラの変換は Workspace 切替時にテレポートしない。
