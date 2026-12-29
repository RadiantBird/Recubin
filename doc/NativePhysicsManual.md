# Box3D 物理生成の手動確認

`assets/scenes/native_physics_manual.yaml` は #15、#19、#20 の正常経路を Studio で確認するための専用シーンです。ネイティブ API の生成失敗は通常の Scene プロパティだけでは注入できません。失敗時の再試行・所有権・旧形状の保持は、後述の専用回帰で確認します。

## 準備

1. 対象修正を含む Studio でシーンを開きます。
2. Explorer の Workspace から `JointPlatform` を選択し、Viewport にフォーカスして F を押します。カメラを離し、左右の台と中央付近の地形が見える位置にします。
3. 地形は `ManualTerrain` の `DataPath` に読み書きします。専用ディレクトリを使用しています。既存の地形データへの変更を避けるため、他のシーンのパスへ変更しないでください。確認後はシーンを保存せずに開き直せます。生成されたリージョンファイルはディスクに残ります。

## #15 物体と形状

1. Play を開始し、中央の `DropCube`、`DropCylinder`、`DropSphere` が地形へ落下し、地表で止まることを確認します。
2. Stop で編集状態に戻り、各物体の `Anchored` を切り替えて Play を繰り返します。固定した物体はその場に残り、固定を解除すると落下することを確認します。
3. Stop 後に物体の Size を妥当な範囲で変更し、再度 Play して変更後の形状で衝突することを確認します。

## #19 地形の再構築

1. Play 中に地形が表示され、落下物が地表を通過しないことを確認します。
2. Stop 後、`ManualTerrain` の `Enabled` を無効にしてから有効に戻します。地形が再表示されるまで待ち、Play で衝突を確認します。
3. Stop 後に地形ブラシを有効にし、台から離れた地表を左クリックして盛り上げるか削ります。表示の更新後に Play し、編集した位置の衝突面が地形と一致することを確認します。Undo 後も表示と衝突を確認します。

## #20 制約

1. Play 中、左の `WeldLeft` と `WeldRight` が一体のまま台に落下することを確認します。
2. 右の `JointBall` が `JointAnchor` との `ManualSocket` によって保持されることを確認します。Studio の Properties で `ManualSocket.Enabled` を無効にして Play すると球が落下します。Stop 後に有効へ戻し、再度保持されることを確認します。
3. 編集時に `ManualSocket` の `Cube1` を別の有効な BaseCube に変更して Play し、新しい対象へ接続されることを確認します。元の参照へ戻して再確認します。

## ネイティブ失敗の回帰

対象修正の統合後、Windows のプロジェクトルートで該当する `RecubinTest.exe` を実行します。

```powershell
.\build\windows\x64\release\RecubinTest.exe --physics-creation-failure-regression
.\build\windows\x64\release\RecubinTest.exe --terrain-rebuild-regression
.\build\windows\x64\release\RecubinTest.exe --joint-creation-failure-regression
```

これらは故障を注入して失敗時の状態を検査します。Studio での目視確認だけでは、ネイティブ生成失敗、再試行間隔、リソース解放や旧地形の保持を証明できません。
