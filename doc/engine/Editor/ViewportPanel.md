# ViewportPanel

`include/Editor/ViewportPanel.hpp`

3D シーンをパネル専用の SDL GPU カラーテクスチャに描画して ImGui 内に表示し、選択、Terrain 編集、Weld、
移動・回転・リサイズのギズモ、自由ドラッグなどのビューポート操作を統括するパネル。

## 構成

メインビューポートとセカンダリビューポートは、どちらも同じ `ViewportPanel` クラスを使う。
メインは `User` の active Camera を共有し、セカンダリは `m_useOwnCamera` と `m_camPos` / `m_camYaw` /
`m_camPitch` による独立カメラを使う。描画ターゲット、フォーカス、選択操作の処理は各インスタンスで独立する。
Studio 編集中と Play 中 Free の Primary 視点は内部 FreeCamera である。`User.Camera` の CFrame を
Properties やシーン読込で変えても、Primary 表示は動かない。シーン bind と、すでに Free のままの
Play 停止でも `User.Camera` の CFrame を内部カメラへコピーしない。Character カメラを解放して
Free へ戻るときは、内部 FreeCamera をその Character カメラの CFrame から始める。
F はフォーカス中 Viewport の表示カメラを選択 Spatial へ寄せる。Primary では active Camera、
Secondary では独立カメラが対象である。Ctrl 押下中の F は実行しない。
描画デバッグの Camera 錐台は、表示中 Workspace を参照する Camera を対象にする。
そのビューを現在動かしているカメラは含めない。Primary の Free では内部 FreeCamera、
Character / Program では `User.Camera` を除外する。Secondary の独立カメラはシーン Camera ではないので、
参照が一致するシーン Camera はすべて描く。内部 FreeCamera はシーン木へ追加しない。

`onRender()` は ImGui ウィンドウのスコープを所有するフレームオーケストレーターであり、
個々の機能は private メソッドへ分割されている。表示領域は private 値型 `ViewportLayout` に
まとめ、レターボックス後の画像原点とサイズをすべての投影・入力処理で共有する。カメラ値は
入力中に変化するため `ViewportLayout` には保存しない。

Viewport 表示用のカラーテクスチャは mip なし、線形補間、CLAMP とする。これにより、
レターボックスとの境界でテクスチャ端を補間するときに反対側の端が混ざるノイズを防ぐ。

SDL GPU では各パネルが共通レンダラーから専用のカラーテクスチャを受け取って表示する。
分離ウィンドウへ移した場合は、そのウィンドウのフレームバッファ倍率で描画ピクセル数を決める。
ピッキングやレターボックスの位置は引き続き ImGui の論理座標で扱う。
選択アウトラインはシーンに描いたメッシュを使い、シーン深度を読み込んでマスクを作る。
マスクでは深度を更新せず、見えている部分の輪郭をポストエフェクトの前に合成する。
ホバーと Weld 候補も同じマスク描画を使い、ポストエフェクト後に重ねる。
Terrain ブラシは、地形のレイキャストで得た面に沿うリングを同じシーン深度で遮蔽する。

private メソッドは次の責務に分かれる。

| グループ | メソッド | 責務 |
|---|---|---|
| 表示 | `renderLayoutAndScene()` | 表示テクスチャのリサイズ、シーン描画、レターボックス（`System.UseFixedResolution` が false なら無し）、ゲーム GUI 合成 |
| フォーカス／カメラ | `updateViewportFocus()`, `updateOwnCameraInput()` | ビューポートフォーカスと独立カメラ入力 |
| クリックツール | `updateTerrainBrush()`, `updateWeldMode()`, `handleViewportClick()` | クリックの優先消費と Picker／Decal／通常選択 |
| 選択表示／操作 | `updateBoxSelection()`, `updateGizmo()`, `drawHoverHighlight()` | 矩形選択、ギズモ、クリック候補の事前ハイライト |
| 画面GUI | `updateGuiEdit()` ほか（`ViewportGuiEdit.cpp`） | GUIタブ中の画面GUIのクリック選択、ドラッグ移動、選択枠、吸着ガイド |
| ドラッグ／キー | `updateFreeDrag()`, `moveFreeDragSelection()`, `handlePivotShortcut()`, `handleFocusShortcut()` | 自由移動、Undo 記録、Tab ピボット、F で表示カメラを選択対象へ寄せる |

## フレーム内の順序

`onRender()` は次の順序を維持する。

1. ImGui ウィンドウを開始する。
2. `renderLayoutAndScene()` で表示領域を決定し、シーン画像とゲーム GUI を描画する。
3. フォーカスを更新し、セカンダリの場合は独立カメラ入力を反映する。
4. 画面GUI（`updateGuiEdit()`）を処理する。GUIタブ中はここでクリックを扱い、5〜7の3D操作は
   行わない（フォーカス枠とFフォーカスだけ行う）。GUIタブ以外では選択中GUIの枠だけを描く。
5. Terrain ブラシ、Weld、Picker、Decal、通常選択の順にクリックを処理する。
6. 矩形選択、フォーカス枠、ギズモ、クリック候補の実形状外枠を更新・描画する。
7. 自由ドラッグとその Undo 記録、Tab ピボット、F による表示カメラのフォーカスを処理する。
8. ImGui ウィンドウのスコープを終了する。

下位メソッドは ImGui の Begin/End を終了しない。
早期 return は担当機能だけを打ち切り、スコープの後始末は常に `onRender()` が行う。

## 固定解像度

`System` はシングルトンで、ビューポートは Editor が渡したその参照から `BaseResolution` と
`UseFixedResolution` を読む。参照が無い場合は `assert(system != nullptr)` で止める。
`System.UseFixedResolution` が true（既定）なら、`BaseResolution` の縦横比を保つ黒帯付きの領域に
描画する。false なら黒帯を付けず、パネルの実サイズをそのまま描画解像度にする。このとき
縦横比が `BaseResolution` と一致しないため、`Norm::Pixel` の画面GUIは縦横同率で拡大縮小する
（`ViewportLayout::uniformGuiScale`／`GameGuiRenderContext::uniformPixelScale`）。

## 画面GUIの編集

ツールバーのGUIタブ表示中（`GuiEditState::active`、Play中を除く）だけ、画面GUI
（WorldGui配下を除く `ScreenGuiObject`）をビューポートで直接操作できる。このとき3Dの
クリック操作（Terrainブラシ・Weld・選択・矩形選択・ギズモ・自由ドラッグ・Tabピボット）は止める。
GUIタブ以外では画面GUIはクリックを素通りし、全画面GUIがあっても3Dを編集できる。

- クリックで最前面（ZIndex最大）の要素を選択する。Ctrl+クリックで選択へ追加・解除する。
  GUIの無い場所のクリックは選択を解除する。
- `Locked` の要素はクリックを素通りし（背後の要素を選べる）、Explorerから選んでも
  ドラッグ・リサイズでは動かない。
- Shift を押している間だけ、プライマリ選択の要素に8つのリサイズハンドル（四隅と四辺の中点）を
  出す。ハンドルのドラッグで動かす辺だけを移動し、反対側の辺は固定する（Position と Size を
  まとめて Undo 1回分）。動かす辺も吸着の対象になる。Shift を離すとハンドルは消え、精密な移動の
  邪魔をしない（リサイズ中は Shift を離しても続く）。計算は `GuiSnap::resizeRect`。
- GUIタブ表示中（Play中を除く）は `User::setAltLookAllowed(false)` で Alt のフリールック
  （マウスロック）を止め、Alt を吸着の一時オフだけに使う。
- 選択済み要素を5px以上ドラッグすると、選択中のGUI全体の `Position` を動かす
  （Pixel は BaseResolution 比率、Scale はビューポート比率で逆算）。離した時点で
  `SetPropertyCommand` の `CompositeCommand` を Undo 1回分として記録する。
- ドラッグ中は選択全体のAABBの左/中央/右・上/中央/下を、他のGUI要素とビューポートの
  同じ線へ6px以内で吸着させ、ガイド線を描く（`GuiSnap`）。左辺⇔右辺でぴったり隣接し、
  そのまま滑らせると中央線で揃う。押し返す衝突はしない。吸着はGUIタブの「吸着」で
ON/OFFでき（`GuiEditState::snap`）、Alt押下中は一時的に無効になる。
- 選択中のGUIには要素の矩形ぴったりの枠（プライマリは太線）、ホバー中の要素には薄い枠を描く。
- 矩形計算は描画と共通の `ScreenGuiLayout`（`include/Core/ScreenGuiLayout.hpp`）を使う。

## ヘルパーモジュール

### ViewportGeometry

`include/Editor/ViewportGeometry.hpp` / `src/Editor/ViewportGeometry.cpp`

UI やシーンツリーに依存しない幾何計算を提供する。

- 画面座標から 45 度 FOV の `Ray` を生成
- OBB レイ判定とヒット距離・ローカル軸・面符号の取得
- OBB 支持半径と SAT 交差判定
- ワールド座標から親 Spatial のローカル位置・回転への変換
- ワールド座標の画面投影
- 回転済み OBB を含む `WorldAabb` の集約
- LOCAL / WORLD の面ハンドル中心
- 掴んだ軸方向の stud ドラッグ量
- WORLD 軸から最も平行なローカル軸への対応（同点は X, Y, Z の順）
- 軸方向 stud 差分の加算 Resize（最小 Size 0.05 と絶対 Snap）
- 反対面を固定する `fixedFaceResizeOrigin`
- 平面上の移動量、リング上の符号付き角度、`GizmoSize` から世界座標でのギズモ長

結果は `Ray`、`ObbRayHit`、`ProjectedPoint`、`WorldAabb` の値型で返す。
レイがドラッグ平面に当たらない場合は警告せず無効値を返し、ギズモは直前の有効値を保つ。

### MoveGizmo / RotateGizmo / ResizeGizmo

`include/Editor/MoveGizmo.hpp`、`RotateGizmo.hpp`、`ResizeGizmo.hpp`

各ギズモはハンドルの配置、当たり判定、ドラッグ状態、描画だけを担当する。Instance への適用と Undo は `ViewportPanel` が行う。
配色、球、円錐、リング、数値ラベルは `GizmoDrawing` が共通で描く。

- Move: 各軸の両方向の円錐矢印と、2 軸移動用の半透明の四角。当たり判定は 12px。
- Rotate: X/Y/Z のリングと外周の画面回転リング。当たり判定は手前側から 8px。角度はフレームごとに積算する。
- Resize: 6 面の中央に半透明の球。画面ピクセル半径で描き、中心の均一スケールハンドルは持たない。
  LOCAL は対象ボリュームの面、WORLD はワールド AABB の面を使う。

ドラッグ中は開始位置からの実際の変化量を表示する。

### ViewportSceneQueries

`include/Editor/ViewportSceneQueries.hpp` / `src/Editor/ViewportSceneQueries.cpp`

`Workspace` / `Instance` の再帰走査を名前付き関数として提供する。

- 最近傍 BaseCube と Picker 対象（BaseCube／Attachment）の検索
- 最前面Cubeから最上位Modelへ昇格する通常選択／ホバー問い合わせ
- 矩形内の選択可能 Cube の収集
- Model 子孫のワールド AABB と、Cube／Model共通の移動境界計算
- 自由ドラッグとギズモ用の軸別／最小移動量による衝突フィット。要求位置が重なるとき、現在位置から見た手前側に留め、押し込み量が通過距離（既定 1 stud）を超えるか、すでに反対側の接触位置を過ぎていれば反対側へ出す
- BaseCube／Model子孫の実形状ハイライト対象収集
- BaseCube の Locked 判定

通常選択の最近傍検索は Locked Cube もヒットとして返す。これにより最前面の Locked Cube が
背後の未ロック Cube を遮り、呼び出し側が通常クリック時の選択解除を適用できる。矩形選択では
Locked Cube 自身とその子孫を収集しない。

非Locked CubeがModelに属する場合、クリック単位はWorkspace直下に最も近い最上位Modelへ昇格する。
ただしレイの距離が先に評価されるため、手前の単独Cubeが奥のModelより優先され、Model AABB内の
空白だけでは選択されない。Select／Moveの表面ドラッグは5px閾値後に開始し、Modelは子孫Cubeの
ワールドAABBを使って配置・衝突フィットする。

Select／Move／Resize／Rotateの全ツールで、クリックによる選択は同じ規則に従う
（Move／Resize／Rotateではギズモのハンドル上の通常クリックだけはギズモ操作に任せる）。

- 修飾キーなしのクリックは、クリック対象だけを選択する。
- Ctrl+クリックはクリック対象を複数選択へ追加し、選択済みなら解除する。
- 複数選択中の対象を押した場合は、表面ドラッグに備えて複数選択を保つ。ドラッグせずに離したら、
  その1つだけの選択にする（`m_pendingSingleSelect`／`collapseToPendingSingleSelect`）。
- 何にもヒットしない空間、または最前面がLocked Cubeの位置を修飾キーなしでクリックすると、
  選択を全解除する。
- 表面ドラッグはSelect／Moveだけ、矩形選択はSelectだけで行う（ギズモ操作と競合するため）。

Editor選択・未選択候補ホバー・Weld候補ホバーは、Renderer所有の同一Selection Maskへ可視geometryを描画し、
screen-space outlineとして合成する。選択はcyan 2px、通常ホバーは白半透明1.5px、Weld候補は緑3pxであり、
mesh edgeの直接描画は使用しない。mask再描画時だけ小さなdepth offsetを使うため、同一表面の深度量子化差による
内部の穴やZ-fightingを防ぐ。Highlightインスタンス自身のFillColor設定には影響しない。

Resize は `ResizeGizmo` の面ハンドルを使う。ハンドルは 6 面の中央にあり、掴んだ面を軸方向へ動かす。
Size 変化は倍率ではなく、開始時からの軸方向移動量を
stud として加算する。反対面は `fixedFaceResizeOrigin()` で固定する。最小 Size は 0.05。
Resize Snap 有効時は、加算後の絶対 Size を指定刻みへ丸める。
単一選択の LOCAL では対象のローカル面にハンドルを置く。SurfaceMark は volume 中心を基準にし、
`localCenterFactor = (0,0,-0.5)` を使う。単一選択の WORLD ではワールド AABB の面にハンドルを置き、
掴んだワールド軸に最も平行なローカル軸へ割り当てる。未回転なら LOCAL と同じ結果になる。
複数選択は共有ローカル軸が無いので、Ctrl+L に関係なく WORLD の集合 AABB ハンドルを使う。
Model 選択時は Resize ギズモを出さない。ハンドル上のクリックは選択変更に使わず、クリック時点の
マウス位置でヒットを再計算する。ドラッグ終了時に既存の `MultiGizmoCommand` を 1 回記録する。
複数のBaseCubeを選択したResizeでは、Resize横の常設▼メニューからIndividual（同じstud差分を
各Cubeへ適用）とGroup Scale（集合AABB中心を固定ピボットにしたワールド軸スケール）を切り替える。
Group Scaleは開始時 AABB の反対面固定で面を動かし、新しい軸長 / 開始時軸長を倍率にする。
倍率スナップは倍率の差分を指定刻みへ丸め、各Cubeの回転を維持する。
両モードともドラッグ開始時の集合AABB中心をResize中の固定ピボットとして使用する。
Individualでは各Cubeへ同じサイズ差分を適用し、反対面固定で位置を補正する。
Locked Cube は対象外である。
移動・回転の `User::gizmoSize`は既定0.20で、シーンではなく`editor_settings.yaml`へ保存される。
面ハンドルは画面ピクセル半径で描き、`gizmoSize` では変えない。Primaryカメラ入力は
active Camera を対象にし、キーボードズームをフォーカス、ホイールズームを画像ホバーで個別に許可する。

## 公開ライフサイクル

| メソッド | 説明 |
|---|---|
| `onRender()` | パネルの描画・入力処理を順次実行 |

## 主な依存関係

- `EditorPanel`, ImGui, SDL GPU
- `Renderer`, `User`, `Workspace`, `CommandHistory`
- `ViewportFocusManager`
- `ViewportGeometry`, `ViewportSceneQueries`, `MoveGizmo`, `RotateGizmo`, `ResizeGizmo`, `GizmoDrawing`
