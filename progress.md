# 開発進捗ログ

セッションごとの作業記録。新しいセッションを開始する際はまず一番下（最新）のセッションを読むこと。

---


## 2026-10-01 キャラクター周りのバグ修正（物理・座標・ジャンプ）

### 1. 何をしたか
- **MaintainVelocity(Torque)が摩擦で減衰する問題**: `Box3DPhysicsBackend.cpp` の `applyMaintainedVelocities()` に、ステップ後の角速度差分ぶんの回転を重心回りに加える補正を追加。YawForce(Torque+MaintainVelocity)を持つキャラは `CharacterRig::collectR6Bodies()` の全ボディを同じ剛体回転で補正する。
- **System.AutoSpawnPlayerCharacter**: `main.cpp` のエディタPlay開始処理で判定を追加（game_main.cppには元からあった）。
- **物理書き戻しのずれ**: `Box3DPhysicsBackend.cpp` の `syncCubeWorldCFramePreservingAttachments()` の「子なしCube近道」が、ワールド値をローカルとして `commitCFrame` に渡していた。座標親のローカルへ変換するよう修正。
- **ModelのPositionプロパティ**: `Spatial.cpp` のPosition/Rotation/CFrame登録を整理。`assignLocalCFrameProperty()` を追加し、Model(Tool除く)への代入はPivotTo相当（原点が指定姿勢になるよう子孫ごと剛体移動）にした。プロパティ欄・YAML・Undo/Redo・Lua(`luaSet`)・`setWorldPosition` すべて同じ経路。Tool/Model以外は従来どおり。
- **Model原点の重心追従**: `Model::syncPivotToCentroid()` / `Model::syncPivotsToCentroid()` を追加し、`Physics::update()` の末尾から毎物理更新で呼ぶ。動的(非Anchored)BaseCubeを含むModelのみ、重心差0.01stud以上で原点を重心へ更新（子のワールド姿勢は保存）。
- **Lua `Model:MoveOrigin(cframe)` 追加**（`LuauEngine.cpp` `model_move_origin_closure`、Dispatch登録）: 原点だけ動かし子のワールド姿勢は保つ。
- **ジャンプ再開が遅い問題 + 足が触れていないのにジャンプできる問題**: `Humanoid.cpp` に `isLegTouching()` を追加し、`jump()` の許可と `updateGroundHover()` のジャンプ再許可(`m_groundJumpRearmPending`解除)に使用。`Physics::isTouchActive()`（IPhysicsBackend/Box3D実装）を追加。

### 2. なぜそうしたか（判断理由）
- **摩擦無視をRoot速度の再設定ではなく姿勢補正にした理由**: 速度はステップ前設定・ステップ後復元だが、姿勢は摩擦で減った速度で積分されるため回転量が足りなかった。ステップ後に不足ぶんの回転を足す方式（近似）を採用。
- **補正をRootのみ→リグ全体に変更した理由**: Rootだけ`SetTransform`で回すと、Motor6Dのばね(Frequency 10)で他パーツが遅れて追従し、向きのずれ・ぐわんぐわん揺れる回転が出た（ユーザー報告）。YawForceの診断ブロックが元々全R6ボディを回す設計だったのに合わせた。
- **Modelプロパティ代入をPivotTo相当にした理由**: 従来の`setCFrame`は「子のワールド位置を保存」する設計で、親だけ動いて子が動かないように見えた。ギズモは別経路で子ごと動くため不一致。重心追従を入れた後は「Position=重心」なので、代入=PivotToが自然。Undoで元に戻るよう「原点基準のdelta」で移動する実装にした（pivot基準だと未同期モデルでUndoがずれる）。
- **Luaの`Model.Position`も同じ挙動にした理由**: 重心追従があると「子の位置を保つ代入」は次の物理更新で打ち消され無意味になるため。代わりに原点だけ動かす`MoveOrigin`を別メソッドで提供（ユーザー承認済み）。
- **ジャンプ判定: A)幾何近似を小さくする vs B)センサー接触に一本化 → Bを採用**: 足のTouchedを接続するゲームで、幾何近似(足裏下0.3stud)とTouchedセンサー重なりにズレがあると「触れていないのにジャンプ→Touchedを回避」が可能。Touched発火元(足センサーの`m_activeTouches`)と判定を一致させた。壁対策は足場を`normal.y>=0.5`のシェイプキャスト結果に限定。`CanTouch=false`の足場/BaseCube以外(地形)はTouchedが出ないので従来の幾何判定（ユーザー指定）。
- **センサー常時生成はしなかった**: Touchedが接続されていない足にはずるが成立しないため、既存の「観測時のみセンサー生成」のまま、未接続なら幾何判定にフォールバックする設計にした。

### 3. 経緯
- 最初: 「Force/TorqueのMaintainVelocityが摩擦で減る」→ 姿勢補正で解決。→ AutoSpawnPlayerCharacterがエディタで無視される → 修正。
- 「Model/StarterCharacter下の座標がずれる」→ 使い捨てプローブ(test_main.cppに一時コード→復元)で再現。Model配下のパーツが物理後にY+16ずれる（書き戻しのlocal/world取り違え）を特定。続いて「プロパティ代入でModelが動かない」を修正。
- その後「dream.yamlのリグだけ異常回転」→ 調査。当初は再現せず、データ不整合（左右腕脚の位置とMotor6D C0が逆、SpawnLocationなしで高さ100から落下しRagdoll）を指摘。ユーザーが直しても改善せず、症状（歩行中に向きがカメラとずれて揺れる）から、Rootのみ補正が原因と判断→リグ全体補正で解決（ユーザー確認済み）。
- ジャンプ再開が遅い → 再許可条件を緩和(HipHeight+1.0) → 「足が触れないのにジャンプできるずる」指摘 → 足接触判定へ変更 → さらに「Touchedを回避できる/壁でジャンプできる」指摘 → センサー一本化＋上向き法線。
- 最後に、Model原点の重心追従、Lua代入のPivotTo化、`MoveOrigin`追加。

### 試して失敗・やり直した方法
- Root速度を再設定するだけ/Rootのみ`SetTransform`補正 → 後者は歩行中の揺れの原因。
- 足接触の幾何判定: ①足裏から+0.2上に薄い箱を置いて下キャスト → めり込み/ちょうど接触は初期接触扱いでヒットしない。②足の上端から下向きキャスト＋tolerance 0.3に変更して解決（デフォルトリグは足が床に1stud沈む）。この間`CharacterHoverRegression`が一時6件落ち、②で解消。
- `JUMP_REARM_TOLERANCE`（HipHeight+1.0）は暫定策だったため、足接触判定導入時に削除。
- プローブ作成時の罠: sed/pythonの`\n`エスケープで文字列に改行が入りビルド失敗。`SceneLoader::loadScene`のルートは`System`ではなくフラット形式のバッグ(Instance)。

### 4. 未解決・保留
- `PhysicsMigrationRegression`は実行ごとに失敗数が揺れる（7〜12件）。今回の変更とは無関係だが原因未調査。`HumanoidRigCollisionRegression`は既存失敗で、重心追従後に診断値が変化（失敗のまま、関係未調査）。
- `Replication.cpp:948` がネットワークでCubeのローカルCFrameを送信し受信側でワールドとして適用（`setWorldCFrame`）。Model配下のパーツで同種のずれが出るはず（未修正）。
- `ViewportPanel.cpp:1370`（Fキーフォーカス）がローカル座標をカメラ位置に使用（未修正）。
- 重心は固定(Anchored)BaseCubeも含む。動く部分だけの重心にするかは未決定。
- `User::buildCharacterModel` はStarterCharacter自身の座標を無視して原点Modelにcloneする（相対配置は保たれるが、StarterCharacterを原点以外に置いた場合の意図は未確認）。
- `MoveOrigin`の名前は私が決めた。ドキュメント・エディタ補完定義（RCBN.luah等）は未更新。
- ジャンプ: 片足だけTouched接続している場合、未接続足の幾何判定では許可しない仕様にした（抜け道防止）。実機のマウス操作・可変フレームでの最終確認は未実施。足裏の許容0.3stud(`FOOT_CONTACT_TOLERANCE`)は暫定値。
- dream.yamlは左右の腕脚位置とMotor6D C0が逆（ユーザー側で修正済みと報告）。SpawnLocationなし＋ImpactRagdollThreshold 45 だと高所落下でRagdollする。

### 5. 暗黙仕様の発見（spec.mdにない）
- `Spatial::setCFrame`/`setWorldCFrame`は「子孫のワールド姿勢を保存」する。つまり親を動かしても子は動かない（spec.mdのWeld節「親が移動しても子は追従しない」と整合するが、座標系節には明記なし）。ギズモ経路(`applyEditorWorldCFrame`)だけは子ごと動く非対称があった。
- `Instance::setParent`（addChild）はSpatialのワールド姿勢を保存する（ローカルを書き換える）。クローン/ロードは`cloneForest`/`attachDeserializedChild`でローカルを復元している。
- Humanoid::move()のYawForce制御は`errorDegrees/dt`（上限8rad/s）の即時目標速度方式。摩擦で回転が鈍るバグが隠れていたため、修正後は旋回が本来の速度で速くなる。
- 足のTouchedセンサーは「リスナー接続時のみ」生成（`BaseCube::isTouchObserved()`）。センサー重なりは足裏が床に触れるまで発火せず、幾何近似より数フレーム遅い。
- `CharacterRig`のデフォルトリグは、HipHeight 3で足が床に約1stud沈んだ状態で静止する。
- Model(Tool除く)はPlay中、動的な子を含む限り原点が重心に自動更新される。Lua/プロパティ/YAMLの`Position`代入はPivotToとして子ごと動く。

---

## 2026-10-01 GUIテキスト複数行・フォント(MPLUS)・ファイルI/O文書化・Program IPC実装

### 1. 何をしたか
- **TextLabel/TextButton.Textの複数行対応**: `PropertyRegistry.hpp`に`EditorWidget::Multiline`と`PropertyDesc::multiline()`を追加。`GuiContentProps.hpp`の`text()`に付与。`PropertiesPanel.cpp`に`inputMultilineString()`（std::string直結のInputTextMultiline、長さ制限なし）を追加し、単体編集・複数選択編集の両方のString分岐で使用。描画側(`Renderer_GUI.cpp`のdrawGuiText)は改行を元から扱えるため無変更。
- **既定フォントをMPLUS1pへ**: `Renderer.cpp`で`MPLUS1p-Regular.ttf`を読み込み、`io.FontDefault`とFontAwesomeのマージ先にした（MPLUS→DotGothic16→内蔵の順でフォールバック）。`Renderer_GUI.cpp`の`resolveGuiFont`でSystemFont::DefaultをMPLUSへ。`Packager.cpp`の同梱必須フォントチェックをMPLUS1pへ。`Renderer.hpp`に`m_mplusGuiFont`追加。DotGothic16は選択肢として残した。
- **コンソールのフォント**: `ConsolePanel`に`setLogFont()`を追加し、ログ本文を補助テキストエディタと同じJetBrains Monoで描画。`Renderer.cpp`でJetBrains MonoへMPLUS1pをMergeMode(DstFont明示)でマージし日本語をフォールバックさせた。`EditorManager.cpp`のコンストラクタで`setLogFont`。
- **ファイルI/Oのドキュメント**: `doc/Util/RuntimeFileSystem.md`を新規作成。`doc/Util/README.md`・`doc/Instances/TextFile.md`から参照。
- **Program(IPC)の実装**:
  - `IPlatform.hpp`に`IPipedProcess`と`launchPipedProcess`を追加。`WindowsPlatform.cpp`(CreatePipe+PeekNamedPipeのポーリング)で実装、`MockPlatform`/`MacPlatform.mm`はnullptrスタブ。
  - `include/Instances/Program.hpp`・`src/Instances/Program.cpp`を新規作成（PhysicalFileInstance派生、`registerProgramType()`で登録、`luaCreatable=false`）。Start/Call/Send/Receive/Connect/Disconnect/Close、改行エスケープ、FIFO応答照合、`pollAll()`/`forceCloseAll()`。
  - `LuauEngine`(.cpp/.hpp)にprogram_*_closure、`PendingProgramCoroutine`、`pollProgramRequests()`(update先頭)、`resumeProgramWaiter()`を追加。`cancelAllTasks()`で待機破棄＋全Program強制終了。`LuauEngine_Dispatch.cpp`にDispatch登録。`instance_new_closure`で`luaCreatable=false`のPhysicalFileInstanceを拒否。
  - 回帰テスト`--program-ipc-regression`(`test_main.cpp`: FakePipedProcess、実プロセス往復、Luau yield/タイムアウト/Close)を追加。テスト用の子プロセスは`RecubinTest.exe --ipc-echo-child`。
  - ドキュメント: `doc/Instances/Program.md`新規、`spec.md`(Program節)、`RCBN.luah`(Program型)、`doc/Util/IPlatform.md`、`doc/Core/LuauEngine.md`、`doc/Instances/README.md`。
- **LuauコンパイルのmutableGlobals対応（TextFile.Contentバグ修正）**: `include/Util/LuauCompile.hpp`・`src/Util/LuauCompile.cpp`を新規作成。`LuauEngine::loadScriptChunk`と`Packager::compileLuauInProc`の`luau_compile`呼び出しを`LuauCompile::compile`へ置換。`LuauEngine`に`m_instanceGlobalNames`を追加し`setGlobalInstance`で記録。
- **サンプル**: `TestCases/ProgramIpcSample/`（`.rcbn`シーン、`scripts/ProgramIpcSample.luau`、`src/echo_server.cpp`、`assets/echo_server.exe`、`build.bat`、`README.md`）を作成。

### 2. なぜそうしたか（判断理由）
- **IPCの通信経路: 標準入出力パイプ vs 名前付きパイプ/TCP → 標準入出力を採用（ユーザー選択）**: 最も単純でWindows/Mac共通。代償としてDisconnect/Connectは「プロセスへの再接続」ではなく「こちらの送受信を止める/再開」の意味になった。
- **Call/Closeはコルーチンをyield（ユーザー選択）**: フレームを止めないため。既存の`PathfindingService:FindPath`（PendingPathCoroutine, owner=Script/EngineTask/Signal）の型に倣った。
- **読み取りはスレッドではなくPeekNamedPipeポーリング**: `pollStdinLine`の「reader threadを作らない」方針に合わせた。切断中も`pollAll()`で吸い上げ、子のパイプ詰まりを防ぐ。
- **Program専用のPendingリストを作り、FindPathのコードを共通化しなかった**: CLAUDE.mdのスコープ厳守（リファクタ禁止）のため。重複はあるが既存処理を触らない方を選んだ。待機中フラグは`Script::WaitingForPath`/`EngineTask::waitingForPath`を流用。
- **`resumeEngineTask`を使わず再開処理を別に書いた**: あれは再開引数をdeltaで上書きするため、Callの応答/終了コードを渡せない。
- **IPC.*グローバルのスタブは据え置き**: 「最初に実装」の範囲外。廃止は別判断。
- **MPLUS: 「既定を置換／選択肢追加／DotGothic完全置換」で迷い、既定置換+DotGothic残しを採用（ユーザー選択）**: 既存シーンの`Font: DotGothic16`を壊さないため。
- **TextFile.Contentバグの修正: mutableGlobals(案1)／optimizationLevel=0(案2)／テストのみ修正(案3) → 案1**: 性能劣化なく、該当グローバルだけimport最適化を止められるため。Packagerにも同じ関数を適用（バイトコード事前コンパイルで直し漏れるのを防ぐ）。
- **`--system-extension-regression`を先にgit stashでHEADに戻して確認した**: 自分の変更が原因か切り分けるため。HEADでも失敗しており既存バグと確定。

### 3. 経緯
1. 「TextLabel.Textを複数行に」→ 描画は対応済みでエディター入力欄(256バイト単行)だけが原因。フラグ追加方式で解決。
2. 「MPLUSを採用したいが配線がわからない」→ フォント決定箇所(Renderer.cpp/Renderer_GUI.cpp)を案内し、置換。続けてコンソール用フォント指定なし→JetBrains Mono+MPLUSフォールバック。
3. 「ファイルI/Oをまとめて」→説明後、docに保存。
4. 「IPCの実装」→プランモードで質問(通信経路/区切り/待ち方/Close)→承認→実装。
5. 全体回帰で`--system-extension-regression`が失敗。HEADでも再現→「TextFile.Contentの書き込みバグ調査」へ。
6. 調査: setter/getterは正常、書込も成功しているのに2回目の`SaveData.Content`が古い値。`SaveData['Con'..'tent']`（動的キー）では新値、`--!optimize 0`でも正常 → Luauコンパイラのimport最適化（`global.field`をロード時に定数化）が原因と特定。`luaL_sandboxthread`でsafeenvが有効になるのも条件。
7. mutableGlobalsで修正→`--system-extension-regression`が通過。
8. 最後にIPCサンプルディレクトリを作成し、RecubinTestのシーン実行で動作確認。

### 試して失敗・やり直した方法
- **原因の推測を静的読解だけで進めた**: setter/getter/キャッシュ(`s_cache`)を読んでも原因が出ず、一時デバッグ出力(`std::cerr`)とLuaプローブで絞り込んだ。stdoutの`print`とstderrの順序が入れ替わって見え、最初は「getterが呼ばれない」ことに気づきにくかった。
- **IPCテストのバグ**: `send`/`receive`で`error`文字列を使い回し、前のチェックの残りで`error.empty()`が失敗した（テスト側を`error.clear()`で修正）。
- **`Instance.new('Program')`が拒否されなかった**: `luaCreatable=false`は`instance_new_closure`が見ていなかった（TextFileだけ名前直書きで拒否していた）。`PhysicalFileInstanceRegistry::find`で汎用化。
- **サンプルのexeビルド**: ①UTF-8の日本語コメント入りソースをcl.exeが既定CP932で読んで構文崩壊 → `/utf-8`。②日本語入りの`build.bat`をcmd.exeが読めず壊れた → batはASCIIのみに。
- **ConsolePanel**: 最初のビルド時点ではMPLUSマージ先を指定しないとFontAwesome同様に直前のフォントへマージされる（DstFont明示が必要）。

### 4. 未解決・保留
- **`IPC.Connect/Send/Receive/Close`のグローバルスタブ**が残存（`LuauEngine.cpp`、`test_main.cpp`のスタブテスト含む）。廃止するか未決。
- **Packagerで配布したときProgramのexeが同梱されるか未検証**。バイトコード側のmutableGlobalsはPackagerでは`setGlobalInstance`の動的名(ワークスペース名と同名のグローバル)が分からず固定リストのみ。既存`.luauc`は再パッケージまで旧挙動。
- **Programの書き込みはブロッキング**（子がstdinを読まず64KB超で詰まる）。overlapped化は未対応。Windowsのみ対応、macOSは`launchPipedProcess`がnullptr。
- **Signalコールバック内のCall/Closeはyield不可**でエラー（FindPathと同様の制約）。
- **`resumeEngineTask`はyield再開時にdeltaで引数を上書き**するため、タスク内でFindPathを使うと経路ではなくdeltaが返る疑い（既存コード、未確認）。
- **エディター(Recubin.exe)でのProgramサンプルのPlay、コンソール/TextLabelの見た目(MPLUS・JetBrains Monoの実表示)は未確認**（ユーザーのルールでGUI自動起動検証は禁止。ビルド確認とRecubinTestまで）。
- **MPLUSのサイズ(22px)**はDotGothic16に合わせた暫定値。JetBrains Mono側のMPLUSマージも17px固定。
- **全体回帰**: 最終は198 passed/12 failed（修正前194/16）。残りは既存の失敗(`--asset-path`/`--motor6d-gyro`等)。ベースライン(130/4)とは集計単位が異なるので次回も同条件で比較すること。
- **`TextFile`のseed/overlayテストは`--system-extension-regression`のみ**。Programの`--program-ipc-regression`はRecubinTest.exe自身を子プロセスにするためWindows限定(`#ifdef _WIN32`)。

### 5. 暗黙仕様の発見（spec.mdにない）
- **Luauのimport最適化**: `workspace`/`System`/`User`等のグローバルの`global.field`(最大3階層)は、既定コンパイルではスクリプトロード時に1回だけ解決・定数化され、以後`__index`が呼ばれない。書き込みも反映されて見えない。ローカルに取ってから読む(`local f = workspace.X; f.Y`)場合は毎回`__index`が呼ばれる。今回`LuauCompile`で対策したが、固定リスト＋`setGlobalInstance`名が対象。新しいInstanceグローバルを増やすときは`LuauCompile::instanceGlobals()`(または`setGlobalInstance`)に載せること。
- **スクリプトの環境は`luaL_sandboxthread`でsafeenv=trueの別グローバル表**（`LuauEngine::execute`）。
- **`Instance.new`はPhysicalFileInstanceRegistryの`luaCreatable=false`で拒否**されるようにした（TextFile以外のProgramも対象）。TextFileは従来どおり名前直書きでも拒否される。
- **Program通信仕様**: 1行=1メッセージ、`\`→`\\`/改行→`\n`/CR→`\r`、応答はFIFO(Sendの応答と未対応の行は受信キュー)、1メッセージ1MiB・受信キュー4096件上限、Play停止/シーン切替(`cancelAllTasks`)で全Program強制終了。Disconnect中もパイプは吸い上げ続け、Callの応答のみ破棄しSendの応答は保持する。
- **`RuntimeFileSystem`のrootはCWD**（コンストラクタ引数なし時）。エディターと配布ランタイムでTextFileのoverlay(`textfiles/<StorageId>.txt`)が分離される。
- **RecubinTest.exeは`<scene>`引数でシーンをヘッドレス実行できる**（Scriptがそのまま動く）。`[Luau]`print出力で挙動確認に使える。
- **MSVCの既定文字コードはCP932**。日本語UTF-8ソースには`/utf-8`が必要。`.bat`はASCIIのみ。


## 2026-10-02 大量Cube(50k→100k)のCPU負荷削減・プロファイラー強化

### 1. 何をしたか
**プロファイラー**
- `ProfilerPanel.cpp`: 表を定義ベース(`TableDef`/`Entry`/`Label`)に組み替え、UI表示とMarkdown出力で同じ定義を共有。「Copy as Markdown」ボタン(`buildMarkdownReport`)を追加。行描画関数4本を`drawEntryRow`に統合。
- `Renderer.cpp`: ドローコール系カウンター追加(`drawCallsMain/Shadow/Instanced/Terrain`、`instanceUploadBytes`)。
- 計測スコープ追加: `physics.reconcileConstraints/staleScan/syncPivots`(`Physics.cpp`/`Box3DPhysicsBackend.cpp`)、`ui.viewportScene/Click/Gizmo/HoverPick/HoverOutline/FreeDrag`(`ViewportPanel.cpp`)、`ui.newFrame/renderPanels/toolbar/imguiRenderDrawData`と各パネル(`EditorManager.cpp`)、`main.processInput/humanoids/terrains/weather/particles`(`main.cpp`)。

**全ツリー走査の撤廃（Workspaceの登録リスト化）**
- `Workspace::registerRenderSubtree/unregisterRenderSubtree`が種別ごとのリストを保持: Constraints/Models/Humanoids/Skyboxes/Forces/Attachments(既存のParticleEmitters/Weathers/Terrains/BaseCubesに追加)。`getTreeRevision()`を追加。
- 置き換えた毎フレーム走査: `Physics::reconcileConstraints`、`Model::syncPivotsToCentroid(リスト版)`、`Box3DPhysicsBackend::hasEnabledForce`(`m_updateWorkspace`経由)、`Humanoid::updateAll(リスト版)`、`ParticleEmitter::updateAll(リスト版)`、`Weather::updateAll(リスト版・直下のみ)`、`SceneRuntime::updateTerrains`、`Renderer::renderConstraints/renderPhysicsDebug`、レンダラーのSkybox探索。
- `Box3DPhysicsBackend::update`の`staleScan`はツリーリビジョン変化時のみ実行。

**描画CPU**
- `Renderer.cpp`: 収集ループ内の`addCount`をループ後にまとめて加算、クラス名比較を1回に、`shouldCastShadow`の`IsA("MeshCube")`を除去、`visibleShadowInstances`をカスケード外で再利用。
- **`instanceCollect`の並列化**: 新規`ThreadPool`(`include/Util/ThreadPool.hpp`、`src/Util/ThreadPool.cpp`、最大7ワーカー)。Cube範囲を最大32チャンクに分け、結果は元の順序で結合(並列コピー)。

**Spatial/座標**
- `Spatial::getWorldCFrame()/getCoordinateParent()`の高速経路(`m_hasSpatialAncestor`)。`Instance::refreshHierarchyCache()`(新規仮想関数)を`setParent`が部分木全体へ呼んで更新。
- `Spatial::boundsEpoch()/notifyBoundsChanged()`を追加。`setCFrame/commitCFrame/setSize`で値が実際に変わると増える。`BaseCube::setSize`と`ViewportPanel.cpp`のギズモSize直書きにも通知を追加。

**選択レイキャスト**
- 新規`BaseCubeBvh`(`include/Core/BaseCubeBvh.hpp`、`src/Core/BaseCubeBvh.cpp`)。`Workspace::getPickBvh()`で保持、`ViewportSceneQueries::findNearestBaseCube`が使用。ツリー/エポックが2回連続で不変のときだけ構築、動いている間は線形走査にフォールバック。
- `ViewportPanel::drawHoverHighlight`: ホバー結果のキャッシュ(`m_hoverPickCache`、レイ+ツリーリビジョン一致かつ非Playのとき)。

**その他**
- `EditorManager.cpp`: ツールバーが毎フレーム呼んでいた`computeSpawnPos`(全Cubeレイキャスト)を、クリック時のみ評価する`LazySpawnPos`に変更。
- `test_main.cpp`: `ViewportHelperRegression`にBVH等価性テストを追加(700個×ランダムレイ、移動/リサイズ/削除後も線形基準と一致)。

### 2. なぜそうしたか
- **「レンダラー並列化」を最初にやらなかった理由**: 計測でドローコールは2+3、GPUは8%で、ボトルネックは個数比例のCPU処理(全走査)と判明。無駄を消すほうが安全で効果が大きく、並列化は`instanceCollect`が最後に残ってから導入した。
- **登録リスト方式 vs 変更検知フラグ(Step 2の静的Cubeキャッシュ)で迷って前者**: `Color`/`Size`等が公開フィールドでフックが無く、キャッシュは設計コストが高い。登録リストは既存の`registerRenderSubtree`に乗れて副作用が小さい。60FPSが出たためキャッシュは見送り。
- **`onAncestorChanged`ではなく新規`refreshHierarchyCache`にした理由**: `BaseCube`/`Tool`等が`Instance::onAncestorChanged`を直接呼ぶためSpatialの上書きを素通りする。`setParent`から部分木を直接走査すれば漏れない。古いtrueは遅い経路で正しく解決され、危険なのは古いfalseだけ。
- **ホバーピックをキャッシュのみ vs BVH**: キャッシュは静止時しか効かない(マウスを動かすと毎フレーム再計算)ため、BVHも追加。Playでは物理が毎フレームエポックを進めるのでBVHを使わず線形走査にフォールバック(構築を繰り返すほうが遅い)。
- **BVHの境界エポックで「同値書き込みでは増やさない」理由**: Skyboxが毎フレームカメラ位置へ書き込むため、増やすと永遠にBVHが無効になる。
- **ThreadPoolでタスク取得を世代つきロックにした理由**: 完了後に次のジョブが始まったあと、古いtaskポインタで新しいindexを実行する競合を防ぐため。

### 3. 経緯
- 最初の指示: 「50k Cubeで平均10FPS、GPU8%。CPU側が重い。プロファイラーをMarkdownでコピーできるボタンと、ドローコール項目を追加して計測したい」→ 実装。
- 計測→調査(Exploreエージェント)→プラン承認→Step0(計測追加)/Step1(描画の無駄削減)→再計測を繰り返した。順に: 物理の全ツリー走査(27→8ms)→Humanoid/Particle/Weather/Terrainの`updateAll`(main.terrainsなど)→`getWorldCFrame`高速化→ツールバーの`computeSpawnPos`(7.7ms)→追加描画の全走査→`instanceCollect`の並列化→選択BVH。
- 結果: 50kで平均10FPS→(VSyncオフ)80FPS。100kでもVSyncありで60FPS維持。ユーザー確認済み。
- ユーザーが「ギズモのハイライトでFPSが落ちる」と指摘 → 原因はギズモではなく`drawHoverHighlight`のレイキャスト(ホバー中のみ毎フレーム全Cube走査)。計測スコープを足して確認。

### 試して失敗・やり直した方法
- **`python run_regression.py`をそのまま実行した**: 専用テスト後に必ずRecubin.exeのGUI自動操作スモークが起動する(スキップ引数なし)。ユーザーの「GUI自動テスト禁止」ルールに反した。以降はスクラッチパッドで`run_regression.list_regressions`/`run_dedicated`だけを回す方法に切り替え、メモリ(`feedback_no_gui_smoketest.md`)に追記。
- **ヒアドキュメント経由のPython/補助スクリプトが通らない箇所があった**: Writeで直接ファイルを書き換えて回避(`ProfilerPanel.cpp`)。
- **スレッドプール単体テストのコンパイル**: 日本語コメント入りUTF-8をMSVCがCP932で読んで構文崩壊 → `/utf-8`を付ける。
- **BVHテスト**: `Quaternion::fromAxisAngle`に正規化していない軸を渡して`[ASSERT]`で異常終了 → `.normalize()`で修正。
- **ベンチ用のレイが全Cubeを外れていた**: 最初の測定が無意味(0.0000ms)だった。当たるレイに直して測り直した。

### 4. 未解決・保留
- **実機確認が必要**(GUI自動起動禁止のため未確認): 並列化した描画でCubeの欠け・重複・順序が起きていないか、ホバーのBVH経路、Skybox追従、ギズモのSizeドラッグ後の選択。
- **残るホットパス(100k)**: `physics.syncCubes` 4.8ms(Anchoredの変更検知が必要。`Spatial::boundsEpoch`方式で取れる見込み)、`render.instanceCollect` 3.7ms、`mainInstanceUpload` 0.4〜1.2ms。60FPSが出ているため見送り。
- `GuiAutomation`スモークが`Editor/CrashRecovery/*`でタイムアウトした(今回の変更が原因か既存かは未確認)。
- 回帰テストは「GUIなし専用テスト」で54 passed/11 failed、`[ERROR]`14件(ベースラインと同数)。**失敗名のHEADとの突合は未実施**(以前のログとの比較のみ)。シーン実行(`run_scene`)は回していない。
- `Weather::updateAll(リスト版)`は「Workspace直下のみ」を維持するため`Parent`で絞っている。ネストしたWeatherの扱いは従来から未定義。
- `Humanoid::updateAll`のグローバルな呼び出しID(`g_currentHumanoidUpdateAllInvocation`)はリスト版でも1呼び出し1IDで維持。

### 5. 暗黙仕様の発見（spec.mdにない）
- **`Spatial::Size`は公開フィールドで、書き換えフックが無い**。BVHなどの境界キャッシュは`setSize`または`notifyBoundsChanged()`に依存する。直接書いたら必ず`notifyBoundsChanged()`を呼ぶこと(忘れるとBVHが古くなり拡大したCubeを取りこぼす)。
- **`Parent`を書くのは`Instance::setParent`だけ**(例外: `Workspace`のデストラクタ)。登録リストやキャッシュの整合はここに乗る。
- **`Spatial::setCFrame`は子孫のワールド姿勢を保存する**設計(子孫のローカルを再コミットする)ため、親が動いても子孫のワールド位置は動かない。選択・描画のキャッシュはこの前提に依存しない作りにした。
- **`ui`セクションは`render`に包含される**(エディターでは`renderViewport`が`renderUI`内の`ViewportPanel`から呼ばれる)。`swap`は`render`の外。フレーム時間 ≒ ui + physics + swap + 計測外。
- **エディターではPlay中のみ物理・Luauが動く**(`SystemState::isPlaying`)。VSyncオフ計測では`swap`がほぼ0になりCPU律速が見える。
- **`Quaternion::fromAxisAngle`は正規化済みの軸を要求する**(デバッグアサート)。
- **`computeSpawnPos`は全Cubeへのレイキャスト**。毎フレームのUIから呼ぶと個数に比例して重くなる。
- **MSVCの既定文字コードはCP932**。日本語UTF-8ソースを単体で`cl`コンパイルするには`/utf-8`が必要(CMakeビルドは通る)。

## 2026-10-08 Spring/PrismaticConstraint追加・乗り物のGyro無力化修正・Box3D独自パッチ整理

### 1. 何をしたか
- **Spring / PrismaticConstraint追加**(コミット`b8d76e2`)。新規: `Spring`、`PrismaticConstraint`(hpp/cpp)、`Util/SpringHelix`(コイル頂点生成)、`doc/Instances/Spring.md`・`PrismaticConstraint.md`。配線: `IPhysicsBackend`/`Physics`/`Box3DPhysicsBackend`(`createSpring`/`createPrismatic`、IsAチェーン全箇所、`updateConstraint`)、`SceneLoader`、`LuauEngine`/`LuauEngine_Dispatch`/`RCBN.luah`、`SceneHierarchyPanel`/`EditorManager`/`InstanceCatalog`/`IconsDef`、`Renderer`(Springはコイル描画、Prismaticは`renderPhysicsDebug`のみ)、`Workspace.hpp`のfriend、`spec.md`/docs。
- **Gyro無力化の修正**(`Box3DPhysicsBackend.cpp`の`applyGyroForces`)。無名namespaceに`collectRotationCoupledBodies`と`rotationCoupledInertia`を追加。GyroのPartとPrismaticで連結した動的ボディ全体の慣性(質量中心まわり＋平行軸)でトルクを計算する。連結が無い場合は従来の式のまま。
- **テスト**: `test_main.cpp`の`runSpringPrismaticRegression`へ、Prismatic接続Cubeでも目標角へ回る4変種(Part側/Base側/重力あり/制限あり)と、baller相当の車両(Sphere+BallSocket、Seat+Prismatic+Spring、乗員Weld)が直立を保つ2件を追加。
- **Box3D独自パッチの破棄**: `temp_libs/box3d`の未コミット差分(`b3SphericalJoint_SetAngularLimits`、7ファイル約326行)を`git checkout`で上流`8441b4a`へ戻した。`spec.md`のBallSocket節、`doc/Instances/PhysicsConstraint.md`、`doc/Instances/Humanoid.md`を「円錐(X/Y)＋ツイスト(Z)の近似」へ修正。

### 2. なぜそうしたか
- **Springの挙動**: 双方向ばね(Distance joint+spring)を採用。Ropeは引張のみなので差別化できる。`FreeLength=0`は「生成時の距離」、update時は現在の自然長を保持する(Ropeの`MaxDistance=0`がupdateで`B3_LINEAR_SLOP`に潰れる既知挙動を踏襲しないため)。
- **Prismaticの軸**: Box3Dの`b3PrismaticJoint`はソースのコメントがZと書いてあるがコードはjoint frame**X軸**方向。`rotationFromX`を新設した。B側アンカーは軸直交のずれを除いてA軸線上へ置き、生成時のスナップを避けた。Lower/UpperはCube0アンカー→Cube1アンカーの軸方向距離(生成時位置を0とする相対値ではない)。
- **ヘリックス生成を`Util/SpringHelix`に分離**: 単体テストから頂点数・端点一致を検証するため(GUI確認禁止の方針)。
- **Gyroの慣性を連結ボディで計算**: AとBで迷った。(A)連結ボディ全体の慣性を使う / (B)MaxTorqueやゲインを上げる。Bは実測で「wantedが上限250に全く届いていない(慣性が小さすぎ)」と分かったので不採用。Aのうち、連結対象は**Prismaticのみ**とした(BallSocketは回転を伝えないのでSphereを含めない、Spring=distance jointも回転を伝えない)。回転中心は実際のピボットが不明なため質量中心とした。過大推定するとトルク過剰で離散時間制御が不安定になるが、質量中心まわりは最小値なので安全側(やや鈍い)になる。
- **Box3Dパッチは破棄(選択肢2)**: 呼び出しが`bde3bf9`(9/25)で外れており、サブモジュール内の未追跡パッチはmac等で"Unknown API"になる。今後の上流更新にも弱いため、ユーザー判断で仕様側を現実装(cone+twist)に合わせた。

### 3. どういう経緯か
1. 指示: SpringとPrismaticConstraintを他の拘束と同様にAttachmentなしで動作させる。Springはコイル描画(bool)、Prismaticは物理デバッグON時のみ描画。→Plan modeでExploreし、質問(挙動/見た目/軸)に回答を得てimplementerへ委譲、ビルド・専用テスト合格。
2. 「PrismaticがONだとGyroが効かない」→当初はコードを読んでも干渉が見つからず、動的Cube同士・Gyro側Cube0/1・重力・制限ありの4変種で全て回転することを確認。Anchored相手の場合のみ回らないが物理的に正しい。→ユーザーが`assets/bin/baller.rcaet`を提示し「プレイヤーが乗ると無力化」と再特定。
3. baller構成(薄い板Body+Gyro、Sphere、BallSocket、Seat+Prismatic+Spring)を再現。乗員なしでも少しずつ傾き(0.1°→4.8°/6秒)、乗員Weldで約1秒で転倒(約100°)。デバッグ出力でBody単体の慣性I≒0.057が使われていると判明→上記修正。修正後は最大傾き0.24°。専用テスト71件合格。
4. 「Box3D側の未保存は誰が書いたか」→9/14の`cf04ea9`(BallSocket軸別制限)で追加、9/25の`bde3bf9`で呼び出しのみ削除と判明。ユーザー判断で破棄、docs修正。

### 失敗・ハマりどころ
- `test_main.cpp`へPythonヒアドキュメントで`'\n'`を書くと実改行になりビルドエラー(2回)。ファイルはCRLFなので`\r\n`も混じる。今後は`Edit`ツールで直接編集する。
- `RecubinTest.exe`をWindows側Pythonから相対パスで起動するとFileNotFound。絶対パスにする。
- 最初のGyro再現テストはBody=Anchoredの変種を入れて失敗した(物理的に正しい挙動)。期待値側のテストから外した。

### 4. 未解決・保留
- **見た目の実機確認が未**: Springのコイル(Radius/Coils/Thickness、両端リード長)、Prismaticの物理デバッグ表示、`ICON_SPRING`/`ICON_PRISMATIC`(fa-arrows-v/h代替、`fa-solid-900.ttf`にグリフがあるか未確認)。
- **実キャラクターが乗る経路は未テスト**: 着席(`Humanoid::sitOn`のSeatWeld、RootGyro無効化)は剛体Weldで代用。baller.rcaetを実機で乗って確認してほしい。
- **Gyro連結慣性の限界**: 回転中心を質量中心で近似している。BallSocketでぶら下げる車両(今回)では質量中心≠実ピボットのため、なお実効応答は鈍め。Prismatic以外(Motor6D/Weld相当)で連結した場合は対象外。応答が足りなければ`RESPONSE_RATE`やピボット推定を検討。
- **BallSocketの`Locked`の意味**: Zを`Locked`にしても0°固定ではなくMin/Maxの範囲が使われる(cone+twist近似)。軸別独立制限・非対称制限は不可。直したい場合は`createBallSocket`でZ Lockedを(0,0)にする案がある。
- **`--audio-diagnostics-regression`は距離減衰5項目で失敗**(今回の変更と無関係、作業前から失敗か未確認)。
- Migration scene(Spring/Prismatic)は未追加。`doc/Instances/Rope.md`/`Rod.md`はPhysX記述のまま古い(今回は範囲外で触っていない)。
- 破棄したBox3Dパッチのバックアップはセッションのscratchpad(`box3d-angular-limits.patch`)のみで、セッション終了で失われる可能性がある。

### 5. 暗黙仕様の発見
- **新しい拘束クラス追加時はBox3DPhysicsBackendのIsAチェーンが約9か所必要**(衝突収集/`clearConstraintHandle`/`rebuildAssembly`/Weld分割後再生成/`updateConstraint`/pending dispatch/invalid check)と`Physics::reconcileConstraints`のスナップショットチェーン。漏れると「Weldで組み直された時に拘束が消える」サイレントバグになる。
- **Gyroは対象Partの剛体の慣性だけでトルクを決めていた**(連結ボディを考慮しない)。MaxTorqueが十分でも`wanted`が上限に届かないため「効かない」ように見える。
- **GyroのAnchored相手のPrismatic**: Prismaticは相対回転を完全固定するので、Anchored/静的に繋がったPartはGyroでは回らない(仕様どおり)。
- **Box3Dの`b3PrismaticJoint`の動作軸はjoint frameのX**(コメントはZ)。
- **サブモジュール`temp_libs/box3d`は上流そのまま維持する方針**。独自APIを足すとmac/他環境のビルドで未定義になる。
- **BallSocketの制限は公式API(cone+twist)の写像**であり、`spec.md`に明記した(以前は軸別と書かれて実装と乖離していた)。

## 2026-10-11 脆弱性調査・クラッシュ証明・修正（NaN/不正入力/ファイル破損）

### 1. 何をしたか
- **調査→証明→修正の3段階**で実施。証明は `test_main.cpp` の `namespace SecurityProbe`（`--security-probe <name> <workDir>`、回帰レジストリ非登録・手動用に残置）。修正後の担保は `--security-regression`（`runSecurityRegression`、登録済み、作業dir `build/security_regression`）。
- 修正（implementerエージェントに委譲→メインでレビュー・追加修正）:
  - **M1 GLB**: `MeshCube::loadFromGLB` に `cgltf_validate` 追加、primitive単位でインデックス≥頂点数なら巻き戻して破棄。
  - **F1 地形再生成**: `TerrainStreamer::workerLoop` の Regenerate で `remove_all(DataPath)` を廃止し、無名ns `removeRegionFiles` で `r_<int>_<int>.yaml` のみ削除（非再帰）。
  - **F2 原子的保存**: 新規 `Util/AtomicFile`（`AtomicFile::writeReplacing`: 一意名tmp→rename1回、失敗時は元ファイル保持）。`SceneLoader::saveSceneResult`、`TerrainStreamer::flushRegionsToDisk`、`RuntimeFileSystem::write` で使用。
  - **C1 .rcaetインポート**: `AssetImporter::instantiate` で `extractAll` 前に `validateParse`（ドライパース）、本番も `parseIntoGuarded` で例外捕捉。
  - **F5 RuntimeFileSystem**: `write` はディレクトリ/ルートを拒否、`move` は事前removeを廃止しrename1回、`overwrite=false` で既存先なら失敗、ルートのmove禁止。
  - **F3 Packager**: `..` で外に出る相対パスは `sub/filename` へ再配置、`reserveDestination`/`reserveScriptDirectory` でコピー先衝突を連番(`_N`, `dup_N/`)回避。
  - **N1 NaN（3層）**: `Replication::onGameMessage` の AvatarBatch は Client時のみ処理＋非有限エントリ破棄、`clientStoreWorldTransforms` も破棄。`Spatial::setWorldCFrame/setCFrame/commitCFrame` と `assignLocalCFrameProperty`(Model/Tool分岐)、`Model::pivotTo` で非有限位置を拒否。`Box3DPhysicsBackend` に `rejectNonFinite`（SetTransform/SetTargetTransform/速度/力/トルク直前、ログはcontext毎3回まで）。
  - **実機検証用**: 起動フラグ `--debug-inject-nan-avatar-batch`（`game_main.cpp` の `NetworkLaunchArgs`、`ReplicationManager::setDebugInjectNaNAvatarBatch`/`sendDebugNaNAvatarBatch`。Hostのみ、通常バッチ20回ごとにNaN版を追加送信）。`TestCases/NetworkTest/` に `assets/scenes/AvatarBatchNaN.yaml`、`run_avatar_batch_nan.ps1`、`AvatarBatchNaN_README.txt`。

### 2. なぜそうしたか
- **F1は案A（region名パターンのみ削除）**: 案B（マーカーファイル必須）は既存データに互換問題が出るため、ユーザー判断で案A。
- **C1は展開前ドライパース**: 失敗時に展開済みファイルが残るのを避けるため（ユーザー判断）。代償として埋め込み前の元パスでGLB等を一度読みに行き、警告が出得る・インポートが重くなる。
- **F2/AtomicFileは「remove(target)→再rename」フォールバック禁止**: AssetContainer::writeにはこのフォールバックがあるが、2回目失敗で元ファイルを失うため採用しなかった（AssetContainerは範囲外で未変更）。
- **NaNの関所をSpatialに置いた**: 侵入口（ネットワーク/Luau `Vector3.new(0/0,..)`/YAML `.nan`/内部計算）がすべて位置setterを通るため。Box3D直前の関所は内部計算由来の速度・力用の多重防御。
- **Packagerのスクリプト衝突は`dup_N/`サブディレクトリ**: `compileLuauInProc` のシグネチャを変えない規約のため（出力名を渡せない）。
- **実機検証は起動フラグ方式**: 修正後はHostもNaNを生成できず、Luauに生送信APIもない。Luauデバッグ送信APIは悪用面が増えるため不採用（ユーザー選択）。

### 3. どういう経緯か
1. 「脆弱性を調査してクラッシュ証明→修正点を決める」→ Network(ByteReader/NAT)は堅牢と確認。候補: F1/M1/C1/F3/F2/F5/N1/P1/L1。
2. 案Aでプローブ14件を実装・実行: F1/M1×3/C1/F5×4/F3×2 再現、N1は物理ステップでハング（60秒タイムアウト）、P1（子プロセス連続出力でpollが戻らない）は再現せず→除外。NaN原点のレイキャストは安全。
3. ユーザー回答（F1案A、C1展開前検証、N1多層、F2含める、回帰登録）→implementerに委譲。レビューで `removeRegionFiles` の `filename().string()`（ANSIで表せない名前で例外→ワーカー死亡）を `AssetPath::toStored` に修正。
4. 追加指示でModel経路（`assignLocalCFrameProperty`、`Model::pivotTo`）を塞ぎ、実機検証用フラグとシーンを作成。
5. ps1がPowerShell 5.1で構文エラー→BOMなしUTF-8の日本語コメントが化けて`param`が壊れていた。ASCII化して解決。

### 失敗・ハマりどころ
- **プローブで `poll()` を子起動直後に呼ぶと0msで戻る**（子がまだ出力していない）。500ms待っても再現せず、P1は実害なしと判断。
- **NaNハングの切り分け**: 最初はレイキャストを疑ったが、別プローブでNaNレイキャストは安全と判明。ハングは「Anchored体にNaN姿勢→数フレーム後のBox3Dステップ」。
- **`.ps1` に日本語を書くとWindows PowerShell 5.1で壊れる**（BOMなしUTF-8）。ps1はASCIIのみ。
- **`RecubinEngine.exe --help` を誤って実行**（GUI起動禁止方針に違反）→ `TestCases/NetworkTest/system_extensions.receipt` が生成されたので削除。起動系コマンドを確認目的で叩かない。
- `Spatial.cpp`/`Box3DPhysicsBackend.cpp`/`Model.cpp` はCRLF。編集はPythonでCRLFを保って行った（Editツールだと混在の恐れ）。`test_main.cpp` はLF。
- `--physics=physx` は「no longer supported」で即終了するため、PhysXでの回帰は実行不能。

### 4. 未解決・保留
- **AvatarBatch NaN の実機検証はユーザー実施待ち**（`run_avatar_batch_nan.ps1`、修正後のスクリプトは未起動確認）。
- AvatarBatchのNaN破棄経路は回帰テストで直接検証できていない（Clientロールに実ネットワークが必要）。
- 未証明・未対策の候補: L1（Luauから `workspace:Destroy()` / `Instance.new("Workspace"/"Terrain")`、同DataPathのTerrain二重ストリーマ）。
- `AssetContainer::write` には「remove→再rename」フォールバックが残っており、F2と同種のリスクあり（範囲外で未修正）。
- C1ドライパースの副作用（元パスでのアセット読み込み・警告ログ）。
- `--audio-diagnostics-regression` の距離減衰5項目失敗は継続（今回と無関係、10/08から）。
- 変更は全て未コミット。

### 5. 暗黙仕様の発見
- **位置setter（Spatial）は回転の正規化しか検査していなかった**。NaN位置は全経路から物理まで素通りし、Box3D（Release、assert無効）でハングする。
- **MSVCの `std::filesystem::rename` は既存ファイルを置換する**。そのため旧 `RuntimeFileSystem::move(overwrite=false)` は上書き防止になっていなかった。
- **cgltfは `cgltf_validate` を呼ばない限りaccessor/バッファ範囲・インデックス最大値を検証しない**。
- **Terrain.DataPath は任意フォルダを指せる**（「Use Existing...」）。DataPath配下はregionファイル以外も存在しうる前提で扱う必要がある。
- **Host側のリモートアバターは物理プロキシ**のため、Client→HostのAvatarBatch偽装は姿勢に効かない。実害経路は「悪意あるHost→全Client」。
- ネットワークゲームではスクリプトが起動しない（game_main）ため、ネットワーク検証シーンでLuauによる状態表示はできない。

---

## 2026-10-11 キャラクター/ネットワーク物理の改修（Seat降車姿勢・Host権威+固定tick決定論・補間表示）

### 1. 何をしたか
- **Seat降車で傾いたまま**（`Humanoid::standUp`）: 降車ホップをYawのみ残した直立姿勢(`Quaternion::fromEuler(0,yaw,0)`)にし、`collectCharacterBodies`の全ボディを同じ剛体変換で`moveWeldAssembly`（ネイティブボディ単位で1回）。
- **第1段階（明確なバグ修正）**（`Replication.cpp/.hpp`）:
  - Hostのリモートキャラで`updatePhysicsState`を実行（ジャンプ1回きり・ホバー無しで高さ3.5〜3.9studずれる問題）。
  - リモートキャラをテンプレートの`CanCollide`に戻し、NoCollisionをRoot同士→衝突ボディ同士へ拡大（`enablePhysicsProxy`、`RemoteAvatar::templateCanCollide`）。
  - レガシー物理用の予測シーン（shadow root/static mirror/入力リプレイ）を削除し、履歴比較の補正に置換。補正は`translateLocalCharacter`で全R6ボディを並進＋速度保持（`setMemberWorldCFrame`が速度を0にするため保存・復元）。回転は補正しない。
  - `hostSendWorldTransforms`がローカルCFrameを送っていたのを`getWorldCFrame()`に（10/01の保留事項）。
- **Client側で車体が置き去り**: `Physics::setMemberKinematicTarget` / `IPhysicsBackend::setBodyKinematicTarget`（既定は瞬間移動、Box3Dは`b3Body_SetTargetTransform`）を追加し、`clientApplyWorldSmoothing`からネイティブボディごとに1回呼ぶ。
- **2a キャラ制御の固定tick化（全モード）**: `IPhysicsBackend::setPreStepHook`（Box3Dの`stepOnce`ループで`applyBuoyancy`前に呼ぶ）、`Physics::update`中だけ`Humanoid::stepControlAll`を登録。`Humanoid`に`HumanoidControlInput`、`setTickControlled`/`setControlInput`/`clearControlInput`/`requestJump`/`requestStandUp`/`stepControl`を追加。`User::processInput`/`processCharacterMovement`/`applyQueuedJump`は入力を渡すだけに（`move()`と毎フレームの`updatePhysicsState`呼び出しを削除）。
- **Seat**: 着席高さを`Humanoid::seatedRootHeight`（RootJoint/HipのMotor6D C0/C1から股関節高さ→曲げた脚の下面が座面に接する高さ）に。着席をHost権威化: `Seat::setTouchSitEnabled`（Client中は無効、`ReplicationManager::update`で毎フレーム設定、デストラクタで有効に戻す）、新メッセージ`SeatState=11`（Reliable、`hostSendSeatStates`/`clientApplySeatState`/`applyLocalSeatPath`）、`NetworkManager`のゲームメッセージ範囲を`SeatState`まで拡張、`Humanoid::getSeat()`。
- **2b 入力のtick同期**: `Humanoid::setControlStepCallback`（stepControl冒頭）、`getControlInput`/`hasPendingJump`/`hasPendingStandUp`。Clientは`clientRecordInputStep`で1step=1seqの入力と適用前Root位置・速度を記録し、`clientSendInputs`で未ack分を毎フレーム最大32件まとめて送る。Hostは`hostQueueInputs`→`hostConsumeInputStep`（ピア別`PeerInputQueue`、3件溜めて開始、未着は直前移動を継続しcursor据え置き、12件超で古いものを破棄）。AvatarBatchのposeは「そのseqを使う直前の状態」。補正は0.25stud超で位置＋速度差を適用。`AvatarInputWire`の`jumpSeq/standUpSeq`、`bufferLocalInput`、`m_pendingAvatarInput`等を削除。AvatarStateの形式変更（`NetworkTypes.hpp`のコメント更新）。
- **2c 補間表示**: `System.NetworkInterpolationDelay`（秒、0〜1、既定0.1、luaReadOnly、`SceneRuntime::copySystemScalars`、`doc/Instances/System.md`、`spec.md`）。AvatarBatch/WorldTransformsの先頭にHost tick（`hostTickForSend`）。Clientは`TimedPose`のスナップショット(最大64)を`pushSnapshot`/`sampleSnapshots`で補間、`clientNoteHostTick`/`clientAdvanceRenderClock`で表示時刻を管理。指数平滑を廃止。Client側リモートアバターのボディは重力OFF。
- **テスト**（`test_main.cpp`）: 新規`--network-avatar-regression`（Hostプロキシのホバー/ジャンプ/重複jump、Client→Host同一入力の移動量一致、補正、WorldTransformsワールド座標、Weld同期物体、補間、Seat権威/着席高さ）、`--character-tick-control-regression`（60fpsと30fpsで同一結果、ジャンプ要求の消費）。`ReplicationTestAccess`を拡張。既存`--remote-avatar-spawn-transform-regression`の1項目を新方式の期待値へ変更、セキュリティテストの`worldTransformsPayload`にtickを追加。

### 2. なぜそうしたか
- **降車の傾き原因**: RootのLockFlags(AngularX|Z)は「その時点の姿勢」で回転を固定する。傾いたまま`createActor`されるとGyroのX/Zトルクがロック軸に通らず二度と起き上がれない。ロックはそのままに、姿勢を直立にしてから降ろす方を選んだ。Rootだけ起こすとMotor6Dのばねで手足に引っ張られるため全ボディを動かした。
- **方式: Host権威+tick決定論 vs 完全ロックステップ vs Client権威** → Host権威+tick決定論（ユーザー選択）。Box3Dにワールドのスナップショット/巻き戻しAPIが無く全世界リプレイは不可。ロックステップは入力遅延・途中参加の全状態転送・Win/Mac間の非決定性リスク。
- **2段階**で進めた（ユーザー選択）。第1段階で明確なバグを潰して症状を軽くし、第2段階で構造を変えた。
- **Weld compoundの同期をAPI追加で解決**（ユーザー選択）: Replicationだけで瞬間移動する案は速度0になり、車体に立つキャラが運ばれない。
- **固定tick化は全モード**（ユーザー選択）: オフラインとネットワークで制御経路を一本化。1updateの2step目以降だけキャラ7ボディを`syncCube`（`syncCube`は`m_bodies`線形探索なので毎stepは大量Cubeシーンで重い。1step目は前フレーム末の`syncAllCubes`で最新）。
- **着席Host権威**（ユーザー承認）: 各ピアが独立に接触着席していたのが二重着席の原因。着席が往復遅延ぶん遅れる代わりに食い違いが起きない。降車はローカル予測で即時。
- **2bのジャンプ/降車はtick入力のフラグに統合**: 入力自体が冗長送信されseqで重複排除されるので、第1段階のjumpSeq方式は不要になった。
- **Host入力バッファの未着時はcursorを進めない**（holdで遅延を自動拡張）＋溢れたら破棄。進める方式だと遅れて着いた入力が常に捨てられ予測外れが続く。
- **補間遅延はSystemプロパティ**（ユーザー選択）。表示時刻は「最新受信tick＋受信後経過」から推定し緩やかに追従（受信間隔ごとの段差で時刻が跳ねないように）。

### 3. どういう経緯か
1. 調査依頼（ネットワークのジッター・向き・ジャンプ、Seat降車後の傾き）→コード調査で原因を列挙。
2. Seat降車修正→ユーザー確認OK。
3. 第1段階を計画（Plan mode）→実装→実機で「車体が置き去り、車輪が横転」。
4. 使い捨てプローブ（`--car-probe`/`--car-client-probe`、Floating world/baseplate.yaml読込）でHost物理は正常、Clientでweld compoundのAnchored体が`syncCubeWithBodyState`によりbody poseで上書きされ動かないことを特定→キネマティック目標API追加。
5. 「旋回すると車輪が曲がる」→プローブでオフラインでも再現（6秒で軸ずれ約85°）。原因は車体(約400)と車輪(約13)の質量比。車輪MassDensity=10で約4°、SUB_STEPS=8で約13°。ユーザーがMassDensityを上げて解決（エンジンは変更せず）。
6. 第2段階: 2a→実機OK→Seat二重着席・着席高さの報告→修正→実機OK→2b→実機OK→2c。

### 試して失敗・やり直した方法
- `MOTOR_CONSTRAINT_HERTZ`を240→60に変えても結果がビット単位で同一。Box3Dは`joint.c:1466`で関節hertzを`0.25*サブステップ周波数`(=60Hz)に頭打ちしている（240設定は実質無効）。
- プローブでMotorの`DriveVelocity`をフィールド直書きしても物理に反映されない（`setDriveVelocity`→`updateConstraint`経由が必要）。
- 2aのテストで経過時間をfloat積算すると60fps/30fpsで入力切替フレームがずれ0.24studの差に見えた。tick数で判定すると差は2e-6。
- 比較テストでSpawnLocation(8×8)から歩いて落下しmaxTravel=368になった→広い床を追加。
- 着席テストで脚の下面が座面より0.55下→脚がMotor6Dのばねで重力に負け約73°しか曲がっていないだけで、股関節高さは正しかった（テストは股関節基準に変更）。
- Bashヒアドキュメント内のPythonで`'\n'`を書くと実改行になりC++ビルドが壊れる（今回も2回）。スクラッチパッドに.pyを書いて実行するか、Editツールを使う。
- `--character-rig-v2-regression`という名前の専用テストは存在しない（`Unknown regression mode`）。

### 4. 未解決・保留
- **2cの実機確認がまだ**（他プレイヤーの滑らかさ、沈み込み解消、`NetworkInterpolationDelay`の効き）。リモートアバターの補間と重力OFFはClient役（実ネットワーク）でしか動かず自動テスト未検証。
- 着席中の脚がMotor6Dのばねで約73°までしか曲がらず垂れる（ユーザーに報告済み、未対応）。
- 車輪が曲がる問題はコンテンツ側（MassDensity）で回避。エンジン側の対策（質量比の警告、効いていない`MOTOR_CONSTRAINT_HERTZ`の整理、サブステップ増）は未実施。
- Client入力送信は60Hz×未ack最大32件（RTT100msで約30KB/s）。量子化等は未検討。未ackが32件を超える高遅延ではHostが入力を取りこぼす。
- Client側の補正は巻き戻しなし（位置は1回最大0.5stud、速度差は全量）。Clientではキネマティックな同期物体・他プレイヤーとの接触で誤差が出うる。
- PhysXバックエンドはtickフック未対応（PhysXは既に起動不可）。
- `SeatState`再送はロスター増加時のみ。Clientがローカル予測で降車した直後にロスターが増えると一瞬再着席する可能性。
- `--audio-diagnostics-regression`の失敗は継続（10/08から、今回と無関係）。
- `scripts/Recubin.luard`はセッション開始前からの変更でコミット対象外。

### 5. 暗黙仕様の発見
- **Rootの`LockFlags`(AngularX|Z)は作成時の姿勢で回転を固定する**。傾いた姿勢でボディが作り直されると直立に戻れない（Gyroも効かない）。
- **Weld compoundのAnchoredボディは同期時にbody poseが正**（`syncCubeWithBodyState`の`sharesBody`分岐）。論理CFrameを書いても動かない。単独Anchoredは論理→`SetTargetTransform`。
- **Box3Dの関節hertzは`0.25*inv_h`で頭打ち**（SUB_STEPS=4なら60Hz）。
- **`syncCube`は`m_bodies`の線形探索**（O(N)）。
- **エディターのローカルサーバーは非プレイヤーの専用Host**（`startHost(0,false)`）。
- **`setMemberWorldCFrame`(=`setBodyWorldCFrame`)は線速度・角速度を0にする**。
- **接触イベント（Seat着席など）は`Physics::update`末尾の`dispatchContactEvents`でまとめて配送**され、固定stepループ中には起きない。
- 既定リグは股関節がRoot中心の1下、baseplateのStarterCharacterはRoot 2×4×1で股関節がRoot中心（リグごとに着席高さが違う）。
- キャラ制御はPlay中、固定step(1/60)ごとに`Humanoid::stepControl`で進む。`User`は入力を渡すだけ（spec.md未記載）。

## 2026-10-11 ネットワーク物理の演算主導権化・車輪Motorの車軸曲がり修正

前セッション（641f0f6「Host権威+固定tick決定論」）の続き。コミットは 27fd630（主導権化）と 4c38fae（Motor/サブステップ）。

### 1. 何をしたか
**Clientの同期物体のstepごと駆動（主導権化の前段、27fd630に含む）**
- `Physics`: `addPreStepCallback`（owner付きの固定stepごとのコールバック）を追加。
- `ReplicationManager::clientStepWorldObjects`: 物理ボディを持つ同期物体へ、固定stepごとにそのstep後の時刻の補間姿勢をキネマティック目標として与える（Weld compoundはnative bodyごとに1回）。目標が4stud以上離れていれば瞬間移動（`driveKinematicBody`）。

**演算主導権（Network Ownership）への切り替え（27fd630）**
- `NetworkTypes.hpp`
  - `AvatarState` を入力列から「Clientが演算した自キャラの姿勢」（Clientのtick・pos・quat・速度・walkCycle・接地・操作軸）に再定義した。
  - `OwnedTransforms=12` / `Ownership=13` / `JointDrive=14` / `StandUpRequest=15` を追加した。
  - `AvatarBatch` から `lastProcessedSeq` を削除した。
- `NetworkManager.cpp`: ゲームメッセージの範囲を `StandUpRequest` まで広げた。
- 新規 `SnapshotClock`（`include/Network`・`src/Network`）
  - 相手のtickを追う補間時計。表示時刻とstep時刻を持つ。
  - Clientは「Hostの時計」として1つ、Hostは「Clientごとの時計」として1つずつ使う。
  - 旧 `clientNoteHostTick` / `m_renderTick` / `m_kinematicTick` を置き換えた。
- `Replication.cpp/.hpp`
  - **削除したもの**：入力の記録・再送・ジッターバッファ・補正の一式。
    - `clientRecordInputStep` / `clientSendInputs`
    - `PeerInputQueue` / `hostQueueInputs` / `hostConsumeInputStep` / `hostDrainInputSurplus`
    - `reconcileLocalPose` / `m_lastProcessedSeq`
  - **Host側に追加したもの**
    - `hostReceiveAvatarState`
    - `hostStepProxies`：Host上の他プレイヤーを、動的ボディのまま受信姿勢へ速度で追従させる。重力は切り、4stud超は瞬間移動する。着席・死亡・Ragdoll中は追従しない。
    - `hostSimulateAvatars`：歩行表示に加え、着席中はClientの操作軸を `Seat.Throttle/Steer` へ書く。
    - 主導権の処理：`collectMechanism` / `hostUpdateOwnership` / `hostAssignOwnership` / `hostReclaimOwnership` / `hostSendOwnership` / `hostSendJointDrives` / `hostReceiveOwnedTransforms` / `hostStepOwnedObjects`
  - **Client側に追加したもの**：`clientSendAvatarState` / `clientSendOwnedTransforms` / `clientNotifyStandUp` / `clientApplyOwnership` / `clientApplyJointDrive`
  - **その他**
    - `onPreStep`：Client・Hostの役割で分けず、両方の処理を呼ぶ（対象が無い側は何もしない）。
    - `translateLocalCharacter` を `translateCharacter(Instance&, ...)` に一般化した。
    - `enablePhysicsProxy`：proxy内のGyroとForceを止め、`setTickControlled(false)` にする。
    - `hostRescanWorld`：主導権を渡してAnchoredにした部品も同期対象に残す。
    - `setSyncedWorldCFrame`：同期で部品を動かすとき、Attachmentのローカル姿勢を保つ。
- `doc/Instances/Seat.md`：ネットワーク時の着席・降車・主導権の流れを記述した。

**Motor車軸の曲がりの修正とPhysicsSubsteps（4c38fae）**
- `Workspace.PhysicsSubsteps`（int、既定8、範囲1〜16）を追加した。YAML・Luau・エディターに対応し、Cloneはレジストリ経由で複製される。
  - Box3D側は固定値の `SUB_STEPS=4` を廃止し、物理更新のたびに `Workspace` からクランプして `m_subSteps` に取る。
- `Model.cpp`：`syncPivotToCentroid` / `syncPivotToPrimaryCube` で、部品に付いたAttachmentのローカル姿勢を戻すようにした（`movePivotKeepingCubeAttachments`）。
- `Physics::reconcileConstraints`：関節の取り付け位置の比較（`sameFrame`）に許容誤差を入れた（位置1e-4、回転はdotで1e-7）。
- `Box3DPhysicsBackend::createMotor` / `Motor.hpp` の `NativeJointFrames`
  - 最初にnative jointを作ったときの支点と、Cube1から見た向きを、各Cubeのローカル座標で保持する。
  - ボディだけが作り直されたとき（着席のWeld合成、Anchoredの切り替え）はこれを再利用する。
  - Cube・Attachment・Axisが変わったときは使わない。
  - Servoは、作り直し直後に今の角度から目標への速度を入れ直す。
- `MOTOR_CONSTRAINT_HERTZ` に、関節の硬さの上限（15Hz×サブステップ数）についてのコメントを足した。
- doc：`Workspace.md`（PhysicsSubsteps）、`Motor.md`（ボディの作り直しでは基準が変わらないこと）を更新した。
- テスト
  - `--network-avatar-regression` を全面的に作り直した。
    - proxyの追従と向き、瞬間移動
    - Seatの操作軸
    - 機構の収集
    - 主導権の付与と回収
    - JointDrive
    - 受信姿勢で動かした車を受け取っても車軸がずれないこと
  - 新規 `--motor-axle-regression`
    - YAMLでの読み込み
    - サブステップ数ごとの傾き
    - 運転中にjointが作り直されないこと
    - 作り直しで傾きが取り込まれないこと

### 2. なぜそうしたか
- **入力再生をやめて主導権へ**
  - Host権威＋入力再生では、Host・Clientどちらかのフレームが詰まると、入力バッファが空になるか溢れた。その結果、読み飛ばし・補正・ワープ・着席待ちが起きた。ローカル検証では3窓が1台で動くので頻発する。
  - バッファ方針を2回変えても解消しなかったので、ユーザーの判断でRoblox方式に切り替えた。
  - 主導権化すると、入力の遅れが自キャラに影響する経路がなくなる。
- **Host proxyを動的ボディのまま速度で追従させた**：キネマティックにすると、Anchored（Box3Dではキネマティック）の物体との接触イベントが出ず、Touched（座席・キルブロック等）が壊れるため。
- **着席はHost権威のまま、降車はClientが先に立つ**：着席の二重化を防ぎつつ、降車の応答を速くするため。Clientは以前からローカルで立っていたので、入力フラグを専用メッセージに置き換えた。
- **Motorの駆動値の複製**：車のScriptはHostでしか動かない（Clientでは `LocalScript` 以外を実行しない）。そこで、Hostのスクリプトが設定した値を所有Clientへ送る（1往復分の遅れはRobloxと同じ）。
- **車輪の関節（b3WheelJoint）への変更は不採用**
  - 測定で改善しなかった（密度1・前進旋回で14.5°、revoluteは11.4°）。
  - 軸を保つ拘束はrevoluteと同じ2×2の解き方で、同じ硬さの上限がかかる。
  - 回転角を取得する関数がなく、Servoも実現できない。
- **サブステップはWorkspaceのプロパティにした**（ユーザーの選択）：効いた唯一の候補だが計算量に比例するので、ゲームごとに上げられるようにした。
- **車軸の曲がりは「関節の作り直し」を3段で止めた**
  - 発生源（Modelのpivot同期による丸め誤差）を止めた。
  - 比較に許容誤差を入れた（他の経路から誤差が入っても毎step作り直さない）。
  - 正当な作り直し（着席・Anchoredの切り替え）でも、元の基準を使うようにした。
  - 1つだけだと、残りの経路から再発するため。

### 3. どういう経緯か
1. 前セッションのコミット後、ユーザーが「車輪が回るのは根本対策を」「Clientが運転するとジッター。演算主導権の譲渡は？」と提案した。
   - ①Clientのstepごとのキネマティック駆動 → ②Jointの変更 → ③主導権、の順で進める合意をした。
2. ①を実装すると挙動は改善したが、「Wを押しながら乗ると、入れ直したとき一気に飛ぶ」「ジッターで乗れない」との報告があった。
   - Hostのログで、入力バッファが溢れて約40stepずつ読み飛ばしていることが分かった。
   - **1回目の修正（失敗）**：未着で待つ方式を「毎tick必ず進む」方式に変えた。
     - Client側で重いフレームに物理stepが間引かれると、Hostの読み取り位置がClientより先へ進み、以降の入力をすべて読み飛ばす状態から戻れなくなった。Clientの補正が一度も出ないことで判明した。
   - **2回目の修正（失敗）**：「何も届いていなければ3件溜まるまで待つ。抜けたseqは進める。余剰は1秒窓の最小値で少しずつ捨てる」方式にした。
     - それでも溢れが連続し（約0.7秒ごとに約40件まとめて届く）、改善しなかった。
3. ユーザーが「主導権の譲渡」を選び、計画を承認したので実装した（27fd630の主要部分）。
4. 実機で「車輪の軸が違う」「降車時に車体が落ちる」「分解する」との報告があった。
   - プローブで再現した：Anchoredの車を動かしてから解放すると、車体が沈んで走らない。
   - 原因は、Replicationが `Spatial::setWorldCFrame` で部品を動かし、子のAttachmentが元の場所に取り残されていたこと。そのため主導権の切り替えでMotorを作り直したとき、支点が走行距離ぶんずれていた。
   - `setSyncedWorldCFrame` で修正した。修正を外すとテストが失敗することも確認した。
5. ジッターの解消が確認できたのでコミットした（27fd630）。
6. Motorの制約破綻の根本対策に入った。
   - 計画に沿って、候補（現状 / WheelJoint / サブステップ / 減衰比 / 慣性）をプローブで測定した。サブステップだけが効いた。
   - ユーザーの選択で、`Workspace.PhysicsSubsteps` を実装した。
7. 実機で「サブステップ16でも、しばらく運転すると車軸がめちゃくちゃになる」との報告があった。
   - 作り直しで傾きが取り込まれることを、テストで再現した。
   - 診断ログを入れて、**4つのMotorのjointが毎step作り直されている**ことが分かった。
   - 原因を順にたどった：比較が完全一致 → Attachmentのローカル姿勢に1e-6の誤差 → 発生源は `Model::syncPivotToCentroid`。
   - 3段の修正後、運転中の作り直しは0回になった。現状4サブステップでの傾きも、11.4°から4.2°に下がった。
8. ユーザーが改善を確認し、コミットした（4c38fae）。

**試して失敗した方法**
- 入力バッファの「毎tick必ず進む」方式：Clientのstepが間引かれると永久に読み飛ばす。
- 入力バッファの「空なら待つ＋抜けは進める＋余剰を捨てる」方式：ローカル3窓の詰まりに勝てない。
- b3WheelJoint：軸の傾きは改善しない。Servoも使えない。
- 減衰比を上げる（5、10）：悪化した。
- 車輪の、軸に垂直な方向の慣性を大きくする：傾きは0.3°まで下がるが、車全体が曲がれなくなる（車輪の慣性が車の向きを変える回転にも効くため）。
- サブステップを増やすだけ：jointが毎step作り直されている間は、16でも車軸が曲がったまま残る。

### 4. 未解決・保留
- **主導権まわりの制約**
  - Clientの自キャラは、Hostが演算する物体（Client側ではキネマティック）を押せない。Host上のproxyは押せる。
  - 降車の直後、Client側の車が補間の遅れの分だけ一瞬戻ることがある。
  - 他プレイヤーの表示は約0.2秒遅れる（Hostの補間0.1秒＋Clientの補間0.1秒）。
- **不正対策**：非有限値の拒否だけ。速度上限・瞬間移動の検証はしていない（リスポーン等と区別が要る）。
- **使われなくなったAPI**：`Humanoid::setControlStepCallback` は、Replicationから使われなくなった（範囲外なので残した）。
- **重複した処理**：Attachmentのローカル姿勢を保つ処理が3か所にある。整理は未実施。
  - `Box3DPhysicsBackend` の `syncCubeWorldCFramePreservingAttachments`
  - `Replication` の `setSyncedWorldCFrame`
  - `Model` の `movePivotKeepingCubeAttachments`
- **Anchoredの部品の丸め誤差**：Modelのpivot同期で、Anchoredの部品自身のワールド姿勢にも毎フレーム丸め誤差が乗っている可能性がある（未確認）。
- **一時的なたわみ**：運転中の車輪のたわみは、密度1・既定8で約2.5°残る（止めれば戻る）。気になる場合はPhysicsSubstepsを12〜16にする。
- **既定値変更の影響**：PhysicsSubstepsの既定を4から8にしたため、全シーンが少し硬くなり、ソルバーの計算は約2倍になる。baseplateでは差が測定誤差の範囲だった。大量の動的物体があるシーンでは未計測。
- **baseplateの車の作りの問題**：車輪のAttachmentが、車体側と1stud食い違っている（z方向）。joint作成時に引き寄せられている。コンテンツ側の問題。
- **継続中の既知事項**
  - `--audio-diagnostics-regression` の失敗（10/08から、今回と無関係）
  - `scripts/Recubin.luard` はコミット対象外

### 5. 暗黙仕様の発見
- **`Spatial::setWorldCFrame` は子孫のワールド姿勢を保つ**（子は一緒に動かない）。Attachmentも置いていかれるので、部品を動かすときはAttachmentのローカル姿勢を戻す必要がある。物理同期の `syncCubeWorldCFramePreservingAttachments` はこれをしている。
- **`commitCFrame` の扱いは更新元で違う**：Physics・Networkが更新元のときは子孫のワールド姿勢を保ち、それ以外（Deserialization等）は子孫のローカル姿勢を保つ。
- **`Physics::reconcileConstraints` は毎フレーム比較し、変化があれば関節を作り直す**：比較するのは、拘束ごとの「Cube・ボディ・Attachment・ローカル姿勢・Axis」の組。差があればnative jointを破棄して再登録する。Weld以外は、ボディが作り直されただけでも作り直す。
- **`Box3DPhysicsBackend::createMotor` は、その時点の姿勢から関節を作る**：支点はAttachmentから、向きは「Cube0の向き×Axis」から作る。今回、2回目以降は最初の基準を使うように変えた。
- **Anchored⇔非Anchoredの切り替え（`BaseCube::setAnchored` → `recreateActor`）では、付いている拘束がすべて削除される**（`removeCube`）。次の `reconcileConstraints` で作り直される。
- **Scriptの実行場所**：`UseNetwork` が有効なとき、Clientは `LocalScript` だけを、プレイヤーでない専用Hostは `Script` だけを実行する（`skipScriptForNetworkContext`）。
- **エディターのローカルサーバーのClientログ**は `%TEMP%\RecubinStudio\local-server-*\client-N.log` に出る（リポジトリ内ではない）。
- **Box3Dの車輪の関節（b3WheelJoint）**
  - 回転軸は関節の座標のZ、サスペンションの軸は関節の座標のXになる。
  - 回転角を取得するAPIがない。

## 2026-10-14 プロパティ欄の改善・TextLabel揃え/TextScaled・ビューポートでのGUI編集（GUIタブ/Locked/リサイズ/非固定解像度）

### 1. 何をしたか
**プロパティ欄（`PropertiesPanel.cpp`）**
- 色スウォッチ：`drawColorSwatch` を追加し、Color4 行の先頭に実際の色を表示する。クリックで既存の Palette ポップアップを開く。複数選択で値が食い違うときは、先頭の色を表示してツールチップで混在を示す。
- CFrame の統合入力を単一選択でも表示：`Spatial.cpp` の `cframe.multiOnly()` を外した（`noYaml` は維持）。
- 数値欄の Undo/Dirty 漏れの修正：`mergeEditEdges` を追加した。Vec3・Color4 のドラッグ欄と CFrame の Rotation 欄の「編集開始」と「確定」を、行の最後で行う Undo 記録の判定に合流させる。単一選択・複数選択とも対象。

**TextLabel / TextButton**
- `GuiContent.hpp`：`TextContent` に以下を追加した。
  - `XAlignment`（Left/Center/Right、既定 Left）
  - `YAlignment`（Top/Center/Bottom、既定 Center）
  - `TextScaled`
- `GuiContentProps.hpp`：`textXAlignment` / `textYAlignment` / `textScaled` を追加した。既定値のときは `serializeIf` で YAML へ出力しない。`TextLabel.cpp` と `TextButton.cpp` で登録した。
- `Renderer_GUI.cpp` の `drawGuiText`
  - `TextContent` を受け取る形にした。
  - 行ごとに横揃えして描画する。
  - TextScaled は拡大・縮小の両方で枠いっぱいにする。
  - BillboardGui 用の `fitToBounds`（縮小のみ）は残した。
- `RCBN.luah`、`doc/Instances/TextLabel.md`・`TextButton.md`、`spec.md` を更新した。

**画面GUIの矩形計算の共通化**
- 新規 `Core/ScreenGuiLayout`：`pixelScale` / `computeRect` / `hasWorldGuiAncestor` / `collectScreenElements`。
  - `Renderer_GUI.cpp` のインライン計算と static の `hasWorldGuiAncestor` を置き換えた。
  - `pixelScale` に `uniform` 引数（縦横同率）がある。

**ビューポートでの GUI 編集（新規 `Editor/ViewportGuiEdit.cpp`。ViewportPanel のメンバー関数）**
- クリック選択（最前面）、Ctrl での追加・解除、5px の閾値を超えたらドラッグ移動。
  - Undo：移動は `SetPropertyCommand` の `CompositeCommand` で1回分として記録する。
  - 吸着：AABB の左・中央・右と上・中央・下を、他要素とビューポートの同じ線へ 6px 以内で吸着させる。計算は新規 `Editor/GuiSnap` の `snapRect`。
  - 選択枠、ホバー枠、ガイド線を描く。
- Shift 押下中だけ、プライマリ選択の要素に 8 つのリサイズハンドルを出す。
  - 計算：`GuiSnap::resizeRect` / `snapLine` / `resizeHandles`。
  - Undo：Position と Size をまとめて1回分として記録する。
- `ViewportPanel::onRender`
  - GUI タブ中（`isGuiEditMode`）は、3D の操作を全部止める（地形ブラシ、Weld、クリック選択、矩形選択、ギズモ、自由ドラッグ、ピボット）。
  - GUI タブ以外では GUI はクリックを素通りし、選択枠だけを描く。
- `Locked` の要素はクリックが素通りし、ドラッグ・リサイズ・揃えの対象外になる。

**ツールバーの GUI タブ（`EditorManager::renderToolbarGui`、`ToolbarCategory::Gui`）**
- ボタン：
  - 4 種の追加（Workspace 直下の画面中央に置き、選択状態にする）
  - 基準解像度のプルダウン（16:9 と 4:3）
  - 揃え 6 方向（1 つなら画面に、複数なら選択範囲全体に揃える）
  - 全画面化
  - 吸着 ON/OFF（`GuiEditState::snap`）
- 処理は新規 `Editor/GuiToolbarActions` にまとめた：`addElement` / `align` / `fitToScreen` / `setBaseResolution` / `editableSelection` / `resolutionPresets` / `baseResolution`。
- `ViewportPanel.hpp` に `GuiEditState` を追加した。EditorManager が所有し、全ビューポートで共有する。
- `Localization` に文言を追加した。`IconsDef.hpp` に揃え・磁石・拡大のアイコンを追加した。

**Locked / Alt / 固定解像度**
- `ScreenGuiObject.Locked`：エディター用。true のときだけ YAML へ出力する。`RCBN.luah` と doc にも追記した。
- `User::setAltLookAllowed`：false の間は Alt のフリールック（マウスロック）を開始せず、開始済みなら解除する。EditorManager が「GUI タブ中かつ Play 中でない」ときに false にする。
- `System.UseFixedResolution`：エディター用、既定 true、`luaHidden`、false のときだけ YAML へ出力する。`SceneRuntime::copySystemScalars` にもコピーを追加した。
  - false のとき、`ViewportPanel::renderLayoutAndScene` は黒帯なしで、パネルの実サイズを描画解像度にする。
  - Pixel 単位の GUI は、`GameGuiRenderContext::uniformPixelScale` と `ViewportLayout::uniformGuiScale` により縦横同率で拡大する。
  - `Renderer::renderScreenGui` に既定値付きの引数 `uniformPixelScale` を追加した。

**テスト（`test_main.cpp`）**
- `--gui-text-layout-regression`：揃え・TextScaled の YAML・複製・Luau、矩形計算、吸着、CFrame の editable。
- `--gui-toolbar-regression`：Locked、追加、揃え（Pixel/Scale、単一/複数）、全画面化、解像度、Undo。
- `--gui-viewport-edit-regression`：リサイズ計算、縦横同率の拡大、UseFixedResolution、Alt フリールックの抑止。

### 2. なぜそうしたか
- **AABB フィットは「磁石のような吸着」にした**：ユーザーの説明は「ぶつかり、スライドすると中央で揃う」。押し返す衝突だと精密な配置を邪魔するので、Figma 型のスマートガイドにした。左辺と右辺の吸着で「ぶつかって隣接」が実現できる。
- **矩形計算は Renderer の関数にせず `ScreenGuiLayout` に分けた**：エディターが GL を持つ Renderer に依存しないため。テストからも直接呼べる。
- **揃えの既定値は Left/Center にした**：従来の描画と同じなので、既存シーンの見た目が変わらない。YAML にも差分が出ない。
- **Locked は「クリック素通り」にした**（ユーザーの選択）：全画面の背景をロックすれば、手前の要素も奥の要素も触れる。BaseCube の Locked（最前面ならクリックを遮る）とは挙動が違う。
- **Locked に `group("Editor")` を付けなかった**：見出しは後続のプロパティにも引き継がれる。ScreenGuiObject に付けると、派生クラスの Text などまで「Editor」の下に入ってしまう。
- **縦横同率の拡大はエディターのビューポートだけにした**：ランタイム（`NullEditorManager`）はウィンドウ全体に、縦横別の倍率で描いている。エディター用のプロパティでランタイムの見た目を変えないため、`GameGuiRenderContext` で切り替える。
- **GUI タブの揃え・全画面化は、非固定解像度でも BaseResolution の枠を基準にした**：ランタイムで表示される範囲に合わせるため。
- **リサイズ対象はプライマリの1要素だけにした**：複数要素を同時にリサイズする仕様は決めておらず、精密な調整の用途を優先した。

### 3. どういう経緯か
1. 最初の指示は「プロパティ欄で色が見えない／CFrame に統合入力がない」と「TextLabel の揃え・フォント・Scaled／ドラッグ移動／AABB フィット」。
   - 調べると、フォント設定は既存の Font / FontFile の UI で足りていた（ユーザーの確認により対象外）。
   - CFrame の統合入力は実装済みだったが、`multiOnly` のため複数選択でしか表示されていなかった。
2. 計画を承認してもらい、1〜4 の順で実装した。
   - 途中で、Python の一括置換で `hasWorldGuiAncestor` を消すつもりが `drawGuiText` ごと消してしまった。diff で気づいて復元した。
3. 報告時に「数値欄のドラッグが Undo に記録されていない疑い」を伝えた。ユーザーが「手動入力で Dirty にならない」と確認したので修正した（`mergeEditEdges`）。CFrame の Rotation 欄にも同じ漏れがあった。
4. ユーザーから「全画面の GUI があると 3D を編集しにくい」として、GUI タブ・クイック追加・Locked の追加を依頼された。ボタンの種類とモードの挙動を質問で確定してから実装した。
5. 実機テストで 3 点の報告があった。
   - Alt が競合して吸着の一時オフが効かない。原因は `User::processCameraRotation` の Alt フリールックだった。
   - リサイズがほしい。
   - 黒帯が無駄。
   
   3 点とも対応した。固定解像度については、「解像度の出力＝描画解像度に使う」「縦横同率」「既定 true」を質問で確定した。

**試して失敗した方法・ハマりどころ**
- bash の heredoc で Python スクリプトを渡すと、クォートやエスケープが壊れた。文字列中の `'\n'` が実際の改行になったり、`"\xef..."` が化けたりした。スクラッチパッドにファイルとして書いて実行する方式（`editlib.py`）に切り替えた。
- CRLF のファイル（`Localization.hpp`/`.cpp`、`spec.md`、`Spatial.cpp`）では、LF 前提の置換が一致しなかった。読み込み時に改行を正規化し、書き込み時に元へ戻すようにした。
- テスト内で変数名を `far` にしたら、Windows のマクロと衝突してコンパイルエラーになった。
- 吸着のテストで、期待値を「上辺どうし」と誤っていた。実装は正しく、中央線の方が近かった。

### 4. 未解決・保留
- **見た目と操作感はユーザーの実機確認待ち**：スウォッチ、揃え、ドラッグ、ガイド線、GUI タブのボタンの並び（ツールバーの幅に収まるか）、ハンドルの掴みやすさ、黒帯なしの表示。
- **リサイズは単一要素のみ**。複数選択のリサイズ（グループの拡大縮小）は未対応。
- **AnchorPoint / UDim2 / 親子の入れ子レイアウトは無い**：GUI はすべて Workspace のフラットなリストで、ビューポート基準。揃えやドラッグもこの前提で作っている。
- **`PropertyTextInput` のヒントが `"x, y, z"` 固定**：CFrame（6 値）や Color4（4 値）でも同じ表示になる。直すには関数シグネチャの変更が要るので未対応。
- **TextButton の `InvisibleButton`**：編集中もアクティブ項目になるため、`IsWindowHovered` に `AllowWhenBlockedByActiveItem` を付けて回避した。編集中にボタンの Activated が発火するかは未確認。
- **`SystemFont::MPlus = 2` は C++ 側にだけあり、enum 名として登録されていない**（既存。今回は触っていない）。
- **継続中の既知事項**
  - `--audio-diagnostics-regression` の失敗（10/08 から、今回と無関係）
  - `scripts/Recubin.luard` はコミット対象外

### 5. 暗黙仕様の発見
- **PropertiesPanel が行ごとに Undo を記録するとき、`IsItemActivated` / `IsItemDeactivatedAfterEdit` は最後のウィジェットしか見ない**。1 行に複数のウィジェットを置く型では、各ウィジェットの直後に `mergeEditEdges` で合流させる必要がある（漏れると Undo も Dirty も起きない）。
- **シーンの Dirty は `CommandHistory` の execute/record（`m_onChange`）に連動する**。値を直接書き換えても Dirty にならない。
- **`PropertyDesc.separator`（`group()`）は後続のプロパティにも引き継がれる**。基底クラスで付けると、派生クラスのプロパティも同じ見出しの下に入る。
- **画面GUIはツリー構造に関係なく、Workspace のフラットなリスト（`getRenderScreenGuiObjects`）として描画される**。位置は親基準ではなくビューポート基準で、ZIndex の昇順に描く。
- **ランタイム（`NullEditorManager`）は黒帯を付けず、ウィンドウ全体に Pixel の GUI を縦横別の倍率で描く**。エディターの固定解像度の表示と一致するのは、ウィンドウの縦横比が BaseResolution と同じときだけ。
- **Alt は `User::processCameraRotation` で「押した瞬間にフリールックを切り替える」キー**。エディターで Alt を別の用途に使うときは、`setAltLookAllowed(false)` で止める必要がある。
- **`std::variant` の `PropValue` は `==` で比較できない前提で扱われている**。既存は `propValuesEqual` を使っている。

## 2026-10-14 Lキーでキャラが滑るバグ・クリック選択の統一・パッケージ整合性チェックとPackagerのアセット欠落修正

前のエントリ（GUI 編集ツール。7901b12）の後、同じセッションで続けた作業。

### 1. 何をしたか
**L キーで Free に切り替えるとキャラクターが滑り続けるバグ（`User.cpp` の `processInput`）**
- Character から別のモードへ切り替わったフレームでは、`stopCharacterMotion` の前に `humanoid->clearControlInput()` を呼ぶようにした。
- テスト：`--free-camera-stop-regression` を追加した。W で歩き、W を押したまま L で Free にして、その後 1 秒間の移動量を確かめる。修正前は 3.74stud、修正後は 0.0007stud。

**クリック選択の統一（`ViewportPanel.cpp` の `handleViewportClick` / `updateFreeDrag`）**
- 選択・移動・リサイズ・回転の 4 つのツールで、選択ツールのクリック処理を共通に使うようにした。ギズモ系ツールでも、ギズモのハンドル上の通常クリックだけはギズモの操作に任せる。
- 規則：
  - 通常クリック：その 1 つだけを選択する。
  - Ctrl+クリック：選択に追加・解除する。
  - 複数選択中に、そのうちの 1 つを押す：ドラッグすればグループのまま動く。ドラッグせずに離すと、その 1 つだけの選択になる（`m_pendingSingleSelect` / `collapseToPendingSingleSelect`）。
  - 空の空間、または Locked の Cube をクリック：選択を全解除する。
  - 表面ドラッグは選択・移動ツールだけ、矩形選択は選択ツールだけ。
- `doc/Editor/ViewportPanel.md` の選択規則の説明を書き直した。

**パッケージ整合性チェック**
- 新規 `Core/SelfCheck`
  - `describeTree`：シーンと同じ YAML の形で書き出す。ファイル参照は中身の sha256 に置き換え、スクリプトは `script:present`、読めないものは `missing:` にする。
  - `writeRawImage` / `readRawImage` / `compare` / `luminanceStdDev`：画面の保存と比較。
- `RecubinEngine.exe --self-check <dir>`（`game_main.cpp`、`RuntimeLaunchArgs`）
  - 非表示ウィンドウ（960×540）で起動し、固定カメラ（Program モード ＋ `setCameraCFrame`）・固定 dt で 30 フレーム進める。
  - 書き出すもの：`tree.yaml`（ロード直後のツリー）、`render.png`、`render.rgba`。アルファは 255 で埋める。
  - 拡張機能の同意ダイアログが必要なシーンでは、エラーで終了する。
- `Renderer::m_beforeSwap`：画面を入れ替える直前に呼ぶコールバック。バックバッファの読み出しに使う。
- `RecubinTest --package-integrity [work]`（手動モード。`--list-regressions` には入れない）
  - 69 クラスと各種アセットを入れたシーンを生成する。
    - ファイル選択になるプロパティには、拡張子フィルターに合うアセットを、プロパティごとに別名でコピーして割り当てる。
    - フィルターの書式は 2 種類あり、どちらも読む：`*.png;*.jpg` と `mp3,wav`。
  - Packager でパッケージする。
  - 元のシーンとパッケージ版の両方で `--self-check` を実行し、次を比べる：ツリー、アセットの解決、スクリプトの実行回数、パッケージ版にだけ出る警告、画面（何も描かれていないか、差分が 1% を超えるか）。

**Packager のアセット欠落の修正（`Packager.cpp` の `collectPaths` / `rewritePaths`）**
- 手書きのキー一覧をやめ、`AssetDependencies::fileKeys` / `sequenceKeys` / `directoryKeys` を使うようにした。これで次のファイルがパッケージに入るようになった。
  - ImageLabel / ImageButton の `Image`
  - Weather の `ClearAmbientPath` / `RainAmbientPath` / `SnowAmbientPath`
- `AssetDependencies.hpp` のコメントを、実際の挙動に合わせて書き換えた。
- `--asset-path-regression` に、ImageLabel.Image と Weather の環境音がコピーされることの確認を追加した。

### 2. なぜそうしたか
- **L キーのバグ**：入力の処理順が「移動入力を積む → ホットキーでモード切り替え」だった。モードを切り替えた同じフレームで、`processMovement` が積んだ移動入力が残る。残った入力で次の固定 step の `Humanoid::move` が歩行速度を入れ直し、Free 中はホバーで摩擦がないので滑り続けた。そこで、速度を止める前に入力を外すことにした。
- **選択で「1 つに絞る」のを離した時点にした理由**：押した瞬間に絞ると、グループのドラッグができなくなる。Figma と同じ方式。選択ツールにも適用するかはユーザーに確認し、「1 つに絞る」に統一した。
- **整合性チェックを専用テスト一覧に入れなかった理由**：非表示ウィンドウを開くため（ユーザーの選択）。全件実行は GUI を起動しない方針。
- **プロパティごとに別名のファイルを割り当てた理由**：同じファイルを共有すると、あるキーを Packager が集め損ねても、他のキー経由でコピーされて欠落が見えない。最初の試走はそのせいで全部通ってしまった。
- **Packager の修正方法**：キー一覧を直接書き足すのではなく、`AssetDependencies` の一覧を共有することにした。`--asset-regression` が、ファイル選択になるプロパティはすべて `AssetDependencies` の一覧に入っていることをすでに確認しているので、今後プロパティを増やしたときも漏れに気づける。
- **PNG のアルファを 255 で埋めた理由**：半透明の描画でバックバッファのアルファも書き換わる。VSCode の画像プレビューはそれを市松模様で表示していた。実際のウィンドウでは不透明なので、保存側で埋めた（ユーザーの判断）。

### 3. どういう経緯か
1. パッケージ版のテスト中に、ユーザーが「歩行中に L を押すと滑り続ける」と報告した。原因を調べて、再現テストが失敗することを確認してから修正した。
2. ユーザーから「ギズモ系ツールで複数選択の操作に Ctrl が要るのが面倒」と要望があった。まずギズモ系ツールだけを変更したが、ユーザーの指示で 4 つのツールの挙動を統一した。
3. ユーザーから「アセット破損のチェックがない」と依頼があった。構成（RecubinTest で生成・パッケージし、RecubinEngine の `--self-check` で比べる）と、見つけた不具合は報告だけにすることを確認してから実装した。
   - 試走で、Packager が `Image` と Weather の環境音を集めていないことを検出した。ユーザーの指示で修正した。
4. ユーザーが「ハイライトに市松模様がある」と報告した。実機のスクリーンショット（ユーザーが許可）と PNG のアルファを確認し、描画のバグではなく保存した PNG のアルファが原因だと特定した。表示ソフトの違いで、VSCode だけ市松模様が出ていた。アルファを 255 で埋めた。

**試して失敗した方法・ハマりどころ**
- **PNG が上下逆になった**：`PngWriter` は、`glReadPixels` と同じ下から上の並びを受け取る仕様だった。自分で上下反転していたのが原因。
- **`fs::copy` が失敗した**：コピー先の親フォルダを作らない。その結果、アセットの表が空のまま `.at()` で例外が出て、0xC0000409 で落ちた。出力がバッファに溜まったまま失われて原因が見えなかったので、`std::unitbuf` で逐次出力して特定した。
- **シーン生成をプロジェクトのフォルダで行うと落ちる**：アセットが実際に読み込まれ、GL のない RecubinTest で GLB 等を処理するため。生成はリポジトリ直下で行う。読み込み失敗の警告が出るのは意図どおり。
- **`loadApplicableProperty` で Decal の Face に `"Back"` を読ませると落ちる**：Face は数値の enum（`yamlEnumAsString=false`）なので、YAML の例外が出て terminate する。`writeProperty` で数値を入れる。
- **heredoc で Python を渡すと壊れる**：`'\n'` が実際の改行になる問題が再発した。置換が一致しないまま「成功」と表示されたこともあり、diff で確認しないと見逃す。
- **最初のスクリーンショットがずれた**：DPI スケーリングの影響。`SetProcessDPIAware` ＋ `GetClientRect` / `ClientToScreen` で撮り直した。カメラは、一時プロジェクトのスクリプトで Program モードにして固定した。

### 4. 未解決・保留
- **クリック選択の統一は実機未確認**：ImGui の実フレームが要るため、自動テストがない。
- **`SurfaceGui bake retained an invalid ImGui texture`**：元のシーンでも毎回出る警告（`Renderer_GUI.cpp:472`）。潜在的な不具合の可能性があり、未調査。
- **`--package-integrity` で対象外のもの**：
  - Program（実行ファイル）
  - PostEffect のカスタムシェーダー（PostEffect は無効にして、存在だけ確認している）
  - Terrain の DataPath
  - Users / PathfindingService
- **整合性チェックの画面には限界がある**：生成シーンの配置で Cube どうしが重なり、Decal などは一部しか見えない。目視の確認には向くが、網羅的ではない。
- **継続中の既知事項**：
  - `--audio-diagnostics-regression` の失敗（10/08 から）
  - `scripts/Recubin.luard` はコミット対象外

### 5. 暗黙仕様の発見
- **`User::processInput` の処理順**：移動入力を積む `processMovement` → ホットキー（L）でのモード切り替え。モードを切り替えたフレームでは、積んだ入力が次の固定 step に残る。
- **Free 中のキャラクターはホバーで浮いていて摩擦がない**：速度が残ると止まらない。
- **ランタイムのエディター役は `NullEditorManager`**：`Renderer::render` の最後で `glfwSwapBuffers` を呼ぶので、バックバッファの読み出しは swap の前（`m_beforeSwap`）で行う必要がある。
- **`PngWriter::writeRgba8` は下から上の並びを受け取る**（GuiAutomation もそのまま渡している）。
- **バックバッファのアルファは半透明の描画で書き換わる**：ウィンドウ表示では無視されるが、読み出した画像では半透明になる。
- **Packager は CWD を基準に動く**：`shaders/` と `assets/fonts/` を CWD から探し、シーン内の相対パスも CWD 基準で解決する。RecubinEngine も CWD 基準で、`--scene` 指定時は `startup.yaml` のある場所へ移動しない。
- **音声のフィルターだけ書式が違う**：`AUDIO_EXTENSION` のフィルターは `mp3,wav,ogg,flac`（カンマ区切り、`*.` なし）。他は `*.png;*.jpg`。
- **Decal の Face は YAML に数値で保存する**（`yamlEnumAsString=false`）。SurfaceGui などは文字列で、クラスごとに不統一。
- **GL のない RecubinTest でアセットのパスが解決できると、読み込み・アップロードで落ちる**：パスが解決できないと警告だけで済む。

## 2026-11-11 コード調査結果の検証

- `code_review_2026-11-11.md` の4件を調査。`PropertyTextInput::draw` に呼び出し元指定のヒントを追加し、Vector3、Color4、CFrame の入力順を表示するよう変更。混合値・解析・Undo は維持。
- SurfaceGui の無効テクスチャ警告を `TestCases/TestGame/TestGame.yaml` の self-check で再現。一時診断で、ベイク時の font atlas が `WantCreate`、TexID 0 のまま `PlatformIO.Textures` に存在しないことを確認。EndFrame 前のベイク用一覧に現在の atlas `TexList` を重複なく追加し、backend にアップロードさせるよう修正。修正後は TexID が有効となり警告が消えた。一時ログは削除済み。
- `findOverlapping` の回転無視は `doc/archive.md` に記録された設計であり、仕様違反とは断定できないため変更していない。回転した形状との判定差は残る。
- NumberValue の Undo は通常操作では activation 後のフレームで値が変わるため、報告書の懸念を再現・確認できず変更していない。GUI の特殊な同一フレーム操作は未検証。
- Windows Release build、`--property-text-input-regression`、TestGame の self-check、変更対象の `git diff --check` は成功。入力ヒントの実際の見え方と他の SurfaceGui シーンは実機未確認。既存の `--audio-diagnostics-regression` 失敗は今回未検証。
- 次の確認: エディターで単一・複数選択時の CFrame / Color4 ヒント、および多様な文字・画像を含む SurfaceGui の表示を確認する。

## 2026-11-11 StringValue 追加

- `StringValue` を `ValueBase` 派生として追加。空文字列を既定値に、`Value` の PropertyRegistry 登録、文字列を渡す `Changed`、clone、YAML、Luau の生成・読み書き、Explorer の挿入・アイコン・カタログを実装した。
- PropertyRegistry の Luau 文字列変換を長さ付き API に変更し、埋め込み NUL も保存・通知する。Properties の単一行文字列入力は固定長を廃止し、NUL を含む単一値は破壊を防ぐため編集不可と表示する。
- Windows Release build、`--string-value-regression`、`--clone-class-regression`、`--scene-hierarchy-grouping-regression`、変更対象の `git diff --check` は成功。エディター実画面での長文入力・複数選択・Undo は未確認。必要に応じて実画面で確認する。

## 2026-11-11 C++ 静的 SDK

- Windows / MSVC 用 `recubin.h` と `recubin::Engine` を追加し、シーン読み込み、Workspace 取得、step/run、終了とエラー取得を提供。`RuntimeFrame` にゲームランタイムと共有するシミュレーション処理を抽出した。
- `RecubinSdkArchive` は raw archive と依存静的ライブラリから単一 archive を生成する。SDK の install 先には `lib/Recubin.lib`、公開ヘッダー、標準フォント、シェーダー、CMake package、外部サンプルと利用文書が入る。コマンドは `doc/Core/Embedding.md` 参照。raw と配布用を分け、繰り返しビルドで再統合しない。
- Windows Release の Studio / Engine / Test build と SDK archive build が成功。SDK を `build/recubin-sdk` に install し、その中のサンプルを別 build でコンパイル・リンク・実行。シーン、Luau、Workspace、step/run、同時 Engine 拒否、ロード失敗時の保持、シーン切替と再初期化を確認。存在しないシーンのエラーは失敗検証として意図したもの。
- `--free-camera-stop-regression`、`--string-value-regression`、対象 `git diff --check` は成功。RecubinEngine の TestGame self-check は終了コード 0（同シーン既知の Gyro / スクリプト欠落警告あり）。Studio は起動後8秒間稼働することを確認した。
- 未検証: macOS の実ビルド、Studio の操作全般、SDK のネットワーク・拡張機能を含む全機能。SDK は Windows/MSVC、同一プロセスの Engine は1個、ウィンドウと OpenGL は初期化スレッドが所有する前提。既存ビルドの APIENTRY 再定義警告あり。

## 2026-11-11 Studio の起動とフレーム処理の整理

- `main()` は起動結果の判定と Studio の実行に絞った。起動準備を `StudioLaunch.cpp`、初期化・フレーム・終了を `StudioApplication.cpp` に移し、Studio ターゲット専用に登録した。フレームごとの依存参照の束は、アプリが持つ状態と値だけの `FrameState` に置き換えた。
- Play スナップショット、シーン Stage/Commit、LocalServer の起動と失敗時の復元を名前付きメソッドに分けた。終了時は子プロセスとコールバックを止め、Editor のシーン参照と Terrain を解放し、GLFW 終了前に Renderer を破棄する。
- Windows/MSVC Release の Studio / Engine / Test と対象 3 件の回帰テスト（起動引数、シーン読み込みトランザクション、GUI 自動化）が成功。非表示 Studio で起動・終了、Play と Play Here の停止、LocalServer の起動・停止と無効なクライアント実行ファイルからの復元を確認。ようこそ画面から新規シーンで旧 Cube が消えることと、不正 YAML の読み込み失敗で旧 Cube が残ることを確認した。検証用 GUI ターゲットは削除済み。
- macOS の実ビルドと、複数クライアントのうち一部だけが起動した場合の失敗は未検証。次に確認する場合は macOS で起動と終了を確認し、LocalServer で 2 台目のクライアント起動失敗を注入する。

## 2026-11-12 Luar の Recubin API 定義

- `scripts/Recubin.luard` を現行の Luau C++ バインディングに合わせて拡張。数学型、Instance 階層、プロパティ、イベント、メソッド、システム拡張の IO/IPC、task、Enum、グローバル関数を宣言した。
- Luar コンパイラで probe source の import/check が成功し、メインレビュー後に追加した数学演算子・IO 関数型・Instance.pick/throw も含めて構文を確認。対象ファイルの `git diff --check` も成功。
- enum や複合戻り値など、現状の Luar 宣言で厳密に表現できない箇所は `any` としている。`Signal.Until` は宣言済み。
- 次の一手: Studio で Luar 定義による補完・型チェックを確認する場合は、代表的な Instance/API を使う短い `.luar` を開いて確認する。

## 2026-11-12 Luar public 宣言修正

- `scripts/Recubin.luard` の非空 `declare class` 全てを `public is ... end` ブロックへ移動した。Luar のデフォルト private により公開 API が参照不能になる問題を解消。
- `luar check --stdin --source-path scripts/probe.luar` で `Vector3`、Instance、Sound、User、Terrain、TextLabel、Program、Workspace のプロパティとメソッド呼び出しを横断確認。全て成功。元の `Arithmetic` 型 alias も維持。`git diff --check` は成功。

## 2026-11-14 キャラクターの移動床と慣性

- 原因は `Humanoid::move()` による毎ステップの水平速度上書きと、床に反力を返さないホバー。`HipHeight` を使う支持力と摩擦上限付き接線力に変更し、Box3D の支持点速度で並進・回転を扱う。動的な床には支持点で反力を適用する。地上ジャンプの Y 初速に床の Y 速度を加え、水平速度は保持する。Free/Program への移行は歩行指令を解除する。
- Luau/Luar に `BaseCube:SetKinematicTarget(worldCFrame, durationSeconds?)` を追加。固定ステップで Anchored body を移動し、到達後に停止する。単独床と Weld member は native body の姿勢を読み戻す。
- Windows/MSVC Release の Studio、Engine、Test、移動床、ホバー、Free 停止、固定ステップ操作、入力平滑化、ラグドール、アバター通信、着席通信の回帰が成功。移動床回帰で Luau 呼び出し・複数ステップの目標到達と停止を確認。Luar の型チェックと `git diff --check` も成功。
- 次の確認は Studio の Play で回転台の外周や昇降床から歩いて降り、入力の感触を確認すること。GCC は実行環境にないため未実行。ランチャーは `cl.exe` が PATH にないため build.py がスキップした。

## 2026-11-22 xmake 移行作業途中

- ユーザーは Recubin 本体の xmake 化、build.py 廃止、external/modded と lib の分離、setup.lua による取得・構築を指示。外部ビルドには CMake/Cargo を許可。SDK は維持し外部向け CMake package は廃止。sokol-shdc はソースビルド。
- tools/package.lua に Studio パッケージングの移植を着手。xmake が環境にないため実行未検証であり、本体ビルドへの接続は未実装。既存 build.py は維持中。
- Luar サブモジュールに多数の未コミット変更が存在。ユーザーは Luar 側へのコミットを許可したが、まだコミット・移動していない。内容を保護し、クリーン clone 用のリモート取得可能性も確認する。
- xmake と deno は PATH にない。通常サンドボックスの GitHub 接続と Box3D の Git メタデータ読み取りは失敗したが、昇格した読み取りでは成功。sokol-tools 上流のビルドには Deno と再帰サブモジュールが必要。
- 未完了: 依存の版と独自差分の確定、Submodule 集約、setup.lua、キャッシュ、xmake 本体・SDK・補助処理、文書、既存構成廃止、クリーン clone からの実行検証。次は xmake の実行環境確保と依存版・改変の調査を進める。

## 2026-11-22 xmake 移行再開

- Windows PowerShell 5.1 で保存済み PATH を反映し xmake 3.1.2 と Lua 5.4.6 を確認。xmake.lua の暫定ターゲット定義を追加、xmake configure は成功。依存取得・構築・SDK 統合・実行は未実装。暫定定義は依存 include や shader 生成など要レビュー。
- tools/package.lua の構文を確認し ZIP のアセンブリ指定を修正。検証中に dist/RecubinStudio が想定外に更新され、dist/.RecubinStudio-archive が残った。autosave ディレクトリは存在し空。パッケージ処理は未検証。
- ENet ソースは app/src/Network/Vendor/enet に存在。GLFW ヘッダーは 3.3.8。Luar の未コミット変更を保護し、ユーザーは Luar 側のコミットを許可済み。
- 次: 依存の固定版と改変差分を確定し setup.lua と cache を構築、xmake 定義の不備を修正、クリーン clone でビルド・SDK・パッケージを検証。

## 2026-11-22 依存移行作業

- .gitignore で external を追跡対象、lib を除外。独自改変 ImGuizmo を external/modded に複製し xmake 参照を変更。旧 CMake が使うコピーは維持。
- xmake に Box3D include、MSVC /MD、Luau 定義を追加。configure 成功、コンパイル未実行。
- setup.lua は未完成の試作。取得した external 配下は独立 clone であり Git submodule 化されていない。Luar の未コミット変更も含まない。構築・キャッシュは未実装のため冒頭でエラー終了する。lib/manifest.txt は不完全な試作であり再利用禁止。
- 次: 固定版と submodule を整備し Luar の変更を保持、依存ソースビルドとキャッシュ検証を実装してから基本ビルドを実行する。

## 2026-11-22 依存ビルド継続

- setup.lua に Box3D と Recast/Detour の CMake ソースビルドを追加し Windows x64 Release の 3 ライブラリ生成を確認。GLFW、GLEW、Luau、yaml-cpp、キャッシュ判定は未実装のため最後に失敗を報告する。現在の manifest は完全なキャッシュ判定に使用不可。
- xmake.lua の shader compiler 不在・実行失敗を明示。xmake configure は成功、本体ビルド未実行。ユーザーが編集した .gitignore は変更していない。
- 次: 外部依存の固定・submodule 化、Luar 未コミット変更の保護、残る依存の構築と正しいキャッシュ判定、xmake との接続、clean clone 検証。

## 2026-11-22 Submodule 固定と Release セットアップ

- external/ に上流依存を Git Submodule として登録。Recast は同梱のビルド対象と一致する 9f4ce64、GLFW は 3.3.8、GLEW は同版公式配布の生成ソースと一致する glew-cmake 2.3.1。独自 ImGui GLFW バックエンドと ImGuizmo は external/modded/ に保全。
- Luar の既存変更をローカル cd1b894 に保全。親側の external/modded/Luar/recubin.patch を固定上流版に適用できることを確認。外部リモートへの push は未実施。
- Windows x64 / MSVC Release の setup.lua が完走。Box3D の /MD 上書き、パッチ適用後の Luar DLL、Deno 2.6.9 と fibs 1.1.5 による sokol-shdc のソースビルドを確認。サンドボックスの Git/MSYS がアクセス拒否になる場合は昇格が必要。
- xmake は生成済み依存だけを使い、キャッシュ欠落時に停止。新しい sokol-shdc で生成したヘッダーに対して RecubinCore のコンパイルを確認。最初の Engine リンクで不足した ole32 を追加。
- 未完了: 本体・Studio・Test のリンクと起動、隔離クリーン clone、Debug と macOS の確認、その後の SDK、配布、旧経路の削除。検証用スナップショットは temp_build/migration-clean-e182323b。

### Release 本体ビルドと起動確認

- Recubin / RecubinEngine / RecubinTest / Watcher を Windows x64 Release の xmake でビルド。既存の SDK 定数の誤記と ole32、user32 のリンク、yaml-cpp の静的定義を修正。
- Luar シーンで欠落していた table.deepcopy は同梱 Luau の独自差分。上流 0.731 に適用するパッチを保存し、Luau だけを再構築。他のキャッシュは成果物のハッシュを照合して再利用。修正後の Luar シーンは5項目すべて成功し、TestGame も描画・自己検査成功。
- xmake 出力先の初回起動に出た autosave エラーを修正。未作成の .autosave を復元候補なしとして処理。空の出力先からの Studio 非表示起動・状態取得・終了コード0と autosave 回帰を確認。YAML、Box3D、スクリプト拡張の対象回帰も成功。
- Release の再セットアップで全依存のキャッシュ再利用を確認。検証用 clone では上流取得、CMake 依存と Luar の構築まで確認。旧版の検証が sokol-shdc の MSBuild で止まっていたため、再構築を抑える方針に従い、その検証プロセスだけ停止。
- 未完了: 最終版のクリーン clone 完走、Debug / macOS の検証、SDK・配布・旧構成の廃止。Debug の初回は Box3D の出力名が box3dd.lib で中断。setup.lua の出力名を修正済み、再構築は未確認。

## 2026-11-22 SDL GPU 移植の第1段階

- master から codex/sdl-gpu を作成。tools/setup-gpu.lua で Windows x64 の SDL3 3.4.0 と DXC 1.8.2505.1 を公式アーカイブの SHA256 で固定。Windows SDK 同梱 DXC は SPIR-V を生成できない。準備済みの本体依存を再構築せずに検証できるよう GPU 用の設定は別タスクに分離。
- RecubinGpuSmoke で HLSL を SPIR-V と DXIL に生成し、テクスチャ付きメッシュ、深度テスト、後続パスでの深度サンプリング、フェンスを経た PNG 保存を実装。Vulkan と D3D12 のウィンドウ提示とオフスクリーンの両モードを検証。4 枚の PNG は同一 SHA256。ホイールイベントのウィンドウ振り分けと消費も確認。
- SDL3 入力バックエンドと User の相対入力経路を追加。PostEffectGlsl は GLSL 330 の公開宣言を Vulkan GLSL に変換し元の行番号を保存。Windows/MSVC の単体チェックと Khronos glslang による変換後 SPIR-V コンパイルが成功。SPIRV-Cross CLI で検証用の MSL と HLSL を生成し、DXC で後者を DXIL に変換できることを確認。入力バックエンドは描画検証用ウィンドウに接続済み。
- xmake に launcher を追加し、Studio 配布スクリプトは xmake 出力と出力先の指定に対応。隔離先に ZIP を生成できることを確認。
- 現行描画経路で Windows/MSVC Release の Studio・Engine・Test・Runtime ビルドに成功。入力・ビューポート・GUI 自動化・GUI 編集の対象回帰が成功。--package-integrity は RecubinTest と同じ出力先の Engine を使うよう変更し、ソースと配布済みゲームの自己検査、画面の完全一致まで確認。
- 未完了: Studio・Engine・SDK の SDL ウィンドウ／GPU 描画への切り替え、既存シーン描画パスの移植、実行時 GLSL コンパイル・SDL_shadercross・再読み込み、xmake の MSL 生成、移植後のゲーム配布・SDK 実機検証。次は共通の SDL GPU デバイスとフレーム処理を描画検証から抽出して Engine の経路に接続する。

## 2026-11-22 SDL GPU のウィンドウ管理と GLSL コンパイル

- 第1段階を `3dde8e5` にコミット。SDL video の参照、ウィンドウ、GPU デバイス、スワップチェーン、フレーム提出を `SdlGpuWindow` に移し、検証ターゲットから使用。取得済みスワップチェーンのキャンセルを拒否し、半端な初期化はロールバックする。
- glslang 15.4.0 を検証用セットアップに追加。エンジン内で呼べる `PostEffectSpirv::compile` が既存 GLSL 330 を変換し、SPIR-V と元ファイルの診断を返す。以前の試作は glslang のリンク完了前にソース情報を書き込む呼び出しでクラッシュしたため、診断はコンパイラのログから取得するよう修正。
- Windows/MSVC Release の検証ターゲットで、Vulkan と D3D12 の初期化失敗後の再試行、リサイズ後のピクセル寸法、ウィンドウとオフスクリーンでの PNG 一致を確認。GLSL の正常入力、元ファイル4行目のエラー、埋め込み NUL を検証。コンパイルした SPIR-V から実際に Vulkan の SDL GPU fragment shader を生成できることも確認。
- 未完了: Engine・Studio・SDK からの SDL GPU 描画、カスタム効果の描画パスとホットリロード、SDL_shadercross による DXIL/MSL 変換の組み込み、既存描画パスの撤去。次は Engine のウィンドウと最初のシーン描画をこの SDL GPU ホストに接続する。

## 2026-11-22 RecubinEngine の SDL GPU 基本描画

- SDL GPU ウィンドウ管理と GLSL コンパイルを `92458b6` にコミット。以降は `xmake f -m release --sdl-gpu-preview=y` で `RecubinEngine` に明示指定の SDL GPU プレビューを組み込める。起動は `--gpu-preview --gpu-driver=vulkan --scene <scene.yaml>`。ディレクトリを `--self-check` で指定すると画面を開かず `render.png` を保存する。
- `SdlScenePreview` が既存 SceneLoader のステージから最初の Workspace の不透明 Cube を集め、ワールド CFrame・サイズ・色を `SdlBasicRenderer` に渡す。HLSL を SPIR-V と DXIL に変換し、深度付きオフスクリーン描画、提示、PNG キャプチャを実装。リサイズ時は描画先と投影を作り直す。
- Windows/MSVC Release の Engine、Test、GpuSmoke をビルド。起動引数回帰が成功。Vulkan／D3D12 でウィンドウを開いて閉じ、近い Cube・遠い Cube・回転した Cube の PNG を比較。YAML 上の前後 Cube の順序を反転したケースも含め4枚が完全一致。透明 Cube のスキップを確認。既存 OpenGL 経路のゲーム配布整合性も成功。隔離先に作成した Studio 配布物に SDL3.dll が入り、その Engine から Vulkan プレビューを実行できることを確認。
- 次は MeshCube・Terrain を含む実描画データの経路を追加する。プレビューは固定カメラのシーン表示で、ゲームプレイ、テクスチャ、透明描画、Studio・SDK の切り替え、カスタム効果は未実装。Metal と macOS の実機テストは対象外。

## 2026-11-22 SDL GPU の MeshCube 基本描画

- MeshCube が保持する正規化済みの CPU 頂点・インデックスを読み取り専用で公開。SDL GPU プレビューが頂点位置とインデックスを一度転送し、Cube と同じ深度パスで Instance の色を使って描く。GLB の OpenGL アップロード条件は既存のまま。
- Windows/MSVC Release の Engine をビルド。GirlTorso.glb と Cube の混在シーンで Vulkan／D3D12 の PNG が全画素一致し、両形状の色を確認。Cube のみの既存プレビュー画像も従来と一致。D3D12 の初回パイプライン作成エラーは頂点セマンティクスを SDL GPU の TEXCOORD0 に揃えて解消。
- 次は UV・テクスチャ、GLB のマテリアル区間と透過情報を SDL GPU に渡す。モデル差し替え・シーン再読み込みの GPU リソース管理は未実装。

## 2026-11-22 SDL GPU の Studio・ImGui 接続

- `--sdl-gpu-preview=y` で Studio と Engine に共通のシーン描画を組み込んだ。Studio は `xmake run Recubin --gpu-preview --gpu-driver=vulkan --scene <scene.yaml>` で起動し、SDL3／SDL GPU の ImGui バックエンドで Scene パネルに Cube・MeshCube を表示する。両方のプレビューで左右キーがオービット、Home が視点リセット。既存 imgui.ini の読み書きはプレビューから行わない。
- Studio の `--self-check` は非表示ウィンドウとオフスクリーン合成を使う。最初のドッキングフレームは Scene 画像を含まないため、画像の描画コマンドが出たフレームをフェンス付きで PNG 保存。Studio と Engine の混在シーンを Vulkan／D3D12 で比較し、形状の色を確認。各実行ファイルで両バックエンドの PNG が全画素一致。
- Windows/MSVC Release で Studio、Engine、Test、Runtime をビルド。Vulkan／D3D12 の Studio プレビューをウィンドウで開いて正常終了を確認。起動引数、ビューポート、入力、現行 GUI 自動化の対象回帰が成功。通常起動・SDK の SDL GPU 切り替え、実際の Studio 編集 UI と分離ウィンドウ、テクスチャ・Terrain、ゲーム GUI、カスタム GLSL の描画、Metal 用シェーダー生成は未完了。

## 2026-11-22 SDL GPU の GLB マテリアル描画

- 既存の Engine・Studio プレビューを `6c9e3cb` にコミット。続く変更では MeshCube が GLB のプリミティブごとのインデックス区間とベースカラー、埋め込み画像を保持する。xatlas は出力のインデックスを元の面の位置に書き戻すため、UV 再生成後も区間を再利用できる。
- 共通レンダラーが UV と RGBA8 テクスチャを転送し、不透明な区間ごとにベースカラーを適用。GLB の UV と画像の行順を揃え、無地の区間には白テクスチャを使う。マスク・ブレンド区間の件数はログに出す。現段階のサンプリングは線形・リピート固定。
- Windows/MSVC Release の xmake で Studio・Engine・Test・Runtime をビルド。明示した Vulkan と D3D12 で、赤が上・青が下の埋め込み画像と緑の別マテリアルを同じ GLB で描画。両バックエンドの PNG は Studio・Engine それぞれで全画素一致。Cube 単体のシーンも前回の PNG と一致。`--meshcube-fallback-regression`、`--viewport-helper-regression`、`git diff --check --ignore-submodules=all` は成功。従来の `cmd.exe /d /c py build.py build` は py が起動せず未検証。
- 次は Terrain の CPU ジオメトリを共通経路へ渡し、モデル差し替えとシーン再読み込み時に新しい GPU リソースへ切り替える。透過、通常起動と SDK、分離ウィンドウ、ゲーム GUI、カスタム GLSL の描画も未完了。

## 2026-11-23 SDL GPU の Terrain 移植準備

- GLB の複数マテリアルと埋め込み画像の描画を `25e6c9c` にコミット。
- Terrain の描画頂点・インデックスと物理用データの生成を `buildTerrainChunkGeometry` に分離した。既存の `buildChunkMesh` はこの結果から引き続き OpenGL バッファと物理キャッシュを更新する。SDL GPU の共通頂点に正規化 RGBA8 を追加し、シェーダーで描画色と乗算する。
- Windows/MSVC Release の xmake で Studio・Engine・Test・Runtime をビルド。Vulkan と D3D12 の両方で既存の Cube と複数マテリアル GLB の PNG が変更前と一致。`--terrain-instance-regression` で OpenGL コンテキストを作らずに空チャンク、共有面の除去、頂点色、ランプと衝突形状を確認。従来の `build.py` は `py` が起動せず未検証。
- 次は TerrainStreamer がロード・再生成したチャンクを共通レンダラーへ渡し、差し替えとアンロードで古い GPU バッファを解放する。現時点では SDL GPU プレビューへの地形表示、地形編集後の更新、モデル差し替え・シーン再読み込みは未接続。

## 2026-11-23 Terrain の SDL GPU プレビュー接続

- CPU メッシュ生成と頂点色の変更を `1166869` にコミット。Engine と Studio の SDL GPU プレビューに TerrainStreamer の CPU 経路を接続。空チャンクに描画バッファを確保せず、再生成時は新しいバッファを確保してから参照を切り替える。アンロード時は SDL の遅延解放を使う。WASD でストリーミング中心を移動し、PNG キャプチャはチャンクの生成完了を待つ。
- 最初の検証で既存地形メッシュの頂点順により上面が除外された。地形の描画にカリング無効のパイプラインを使い、地下 Cube が隠れ、地上 Cube が表示されることを Windows の Vulkan／D3D12 で確認した。地形のみの PNG は両アプリで全画素一致。Cube と混在する PNG のバックエンド間で異なる画素は Engine で 23、Studio で 52。既存の GLB の PNG は変更前と一致。
- xmake の Windows Release で Studio・Engine・Test・Runtime をビルド。対象の `--terrain-instance-regression` で CPU チャンクの生成、更新、アンロード、再ロードを確認。ウィンドウ上の WASD 操作と長時間の GPU メモリ計測は未実施。
- 次は通常のシーン更新に接続し、地形のライブ編集、MeshCube の差し替え、シーン切り替え時のリソース更新を実際の Engine と Studio で検証する。切り替え時は TerrainStreamer のロード結果の世代も確認する。

## 2026-11-23 Terrain の非同期ロード切り替え

- Terrain の SDL GPU プレビュー接続を `5532c94` にコミット。
- TerrainStreamer の同じ座標がアンロード後に再登録されると、旧ロード結果が新しいチャンクに入る経路があった。メインスレッドでロード要求 ID を割り当て、ワーカーの結果と照合するよう変更。データパス切り替えや再生成でも現在の要求に対応する結果だけ採用する。
- `--terrain-instance-regression` で旧結果をキューに残したままデータパスを切り替え、新しい保存データの色を確認した。再生成では同じ座標に旧保存データが混入せず、生成し直した地表になることを確認した。
- Windows の xmake Release で Studio・Engine・Test・Runtime が成功。Engine と Studio の Terrain PNG は Vulkan と D3D12 のいずれも変更前と一致した。
- 次はロード済みシーンと GPU 描画リソースの切り替えを通常ループへ接続し、モデル差し替え、シーン再読み込み、ライブ地形編集を実際の Engine と Studio で検証する。

## 2026-11-23 Engine の通常ループを SDL GPU に接続

- xmake の `--sdl-gpu-preview=y` ビルドで、`RecubinEngine --gpu-driver=vulkan|direct3d12|auto` が SDL ウィンドウと入力を使用して通常のスタンドアロンゲームループを実行する。ゲームカメラと、Luau・物理・Workspace 更新後のシーンから不透明 Cube、GLB テクスチャ付き MeshCube、Terrain を描画する。GLB の変更は CPU メッシュの版で識別し、GPU リソースを差し替える。Terrain は同じストリーマーから描画用データと物理形状を作る。
- `--self-check` は固定フレームのシミュレーション後に未処理の Terrain を取り込み、オフスクリーンの合成結果をフェンス付きで PNG 保存する。新しい起動経路は GLSL ポスト効果やゲーム GUI をまだ描画しない。SDL ドライバーを明示したときはスタンドアロン対象とし、既存のネットワーク・Editor Test の起動は従来経路を使う。
- Windows の xmake Release で Studio・Engine・Test・Runtime をビルドし、起動引数・ビューポート・Terrain の対象回帰が成功。Vulkan／D3D12 の通常ウィンドウ起動と Luau からの終了、Cube の移動・色変更、GLB 差し替え、Workspace 切り替え後の描画を確認。後者二つの検証シーンはバックエンド間で PNG が全画素一致。GPU 指定なしの OpenGL 自己検査、`auto` のドライバー選択、Windows での `metal` 明示指定エラーも確認。
- 保存済み Terrain を通常ループから描画し、地上の Cube が表示されて地下の Cube が隠れることを確認。この PNG も Vulkan／D3D12 間で全画素一致した。手動での SDL 入力操作、DPI 変更、最小化復帰は未検証。
- Studio の通常編集画面と SDK の `step()`／`run()` への接続、ゲーム GUI、シーンファイル全体の再読込は未完了。次は Studio の通常ビューポートと ImGui フレームから共通シーン描画を呼ぶ。

## 2026-11-23 SDL GPU のカスタム GLSL と太陽の影

- Engine の通常ループを `59bafd4` にコミット。SDK は仕様変更予定のため以降の移行対象から外す。
- Engine の通常ループと Studio の SDL GPU プレビューにカスタム PostEffect を接続した。既存の GLSL 330 を実行時にコンパイルし、Vulkan は SPIR-V、D3D12 は同梱済みの SPIRV-Cross と DXC で DXIL を使う。連続するカスタム効果の前後で上下を変換し、`TexCoord` と `gl_FragCoord` の下原点を維持する。
- Sun の方向と Lighting の `ShadowDistance` を使う単一の深度シャドウマップを追加。不透明 Cube、MeshCube、Terrain の描画データを使い、`CastShadow` と `Unlit` を適用する。初回の深度専用パスのクラッシュはフラグメントシェーダーを明示して解消し、D3D12 のカスタムパイプライン作成失敗は SPIRV-Cross が出す入力シグネチャに頂点出力の順序を揃えて解消した。
- Windows の xmake Release で Engine・Studio と GLSL コンパイル検証をビルド。両 GPU で GLSL の上下、`ZIndex` 順、初回エラーの素通し、Engine の実行中の編集と直前の成功版維持を確認。隔離した Studio 配布物から Engine を起動してカスタム GLSL を描画した。
- Engine と Studio プレビューの比較シーンで `CastShadow` の切り替えに応じて影が現れ、各アプリで Vulkan／D3D12 の PNG が全画素一致した。Studio プレビューの影の範囲はオービットカメラではなくシーン中央を基準にする。
- Studio の通常編集画面は GLFW/OpenGL のまま。次はフレーム開始・提出を StudioApplication に分け、EditorManager の ImGui パネル描画と ViewportPanel の描画先を SDL3／SDL GPU に切り替える。旧カスケード影、組み込みポスト効果、ゲーム GUI、Metal は未移植。

## 2026-11-23 Studio のフレーム処理を分離

- カスタム GLSL と太陽の影を `343c08c` にコミット。
- EditorManager の ImGui フレーム開始、パネル描画、`ImDrawData` の確定を分離し、既存の OpenGL アダプターから呼び出す。ViewportPanel ではシーン描画と FBO をバックエンド側へ寄せ、レイアウトは返された ImGui テクスチャと UV を使う。選択表示、レターボックス、ギズモと入力座標の既存処理を維持した。
- Studio プレビューが使う SDL3 イベントと SDL GPU ImGui 描画を `SdlImGuiBackend` に抽出。呼び出し側がコンテキストとフレームを所有し、バックエンドは `PrepareDrawData` をパス開始前に記録する。
- Windows xmake Release で Studio・Test をビルド。ビューポート、GUI 編集、GUI 自動化の対象回帰が通過。通常 Studio で自動化からシーン表示・Explorer の選択・PNG を確認。SDL GPU プレビューのカスタム GLSL と影の PNG は、Vulkan／D3D12 それぞれで変更前とバイト単位で一致した。
- 通常 Studio のウィンドウ・イベント・GPU フレーム提出とビューポート画像の SDL GPU 接続は未完了。次は StudioApplication に SDL ホストと既存の EditorManager を接続し、各ビューポートで共通レンダラーを使う。GUI のキャプチャ、画像プレビュー、Terrain ブラシ等の直接 OpenGL 操作も移行対象。

## 2026-11-23 Studio の通常ループを SDL GPU に接続

- Studio のフレーム分離を `3a96aae` にコミット。SDL GPU を含むビルドの `Recubin --gpu-driver=vulkan|direct3d12|auto` から、通常の Studio 編集 UI を SDL3 と SDL GPU の ImGui バックエンドで起動する。各ビューポートは Engine と同じ `SdlLiveScene` を使い、カメラとオフスクリーン描画先を個別に持つ。Studio の地形ストリーミングも CPU メッシュ生成を選ぶ。
- Studio は ImGui を RGBA8 ターゲットに合成し、可視ウィンドウへ提示する。GUI 自動化では同じ画像をフェンス付きで PNG に保存する。非表示の通常フレームも提出し、ImGui のフォント転送を確定する。日本語とコード用フォント、Welcome の画像、メニューからの終了確定を SDL に接続した。
- Windows の隔離 MSVC ビルドで Vulkan／D3D12 の可視・非表示起動、Explorer のクリック、最終合成の PNG、Play・描画・Stop 復帰を確認。カスタム GLSL の上下判定と太陽の影の有無を比較し、シーンごとのバックエンド間 PNG は全画素一致。影の比較では地面が 255 から 115 に暗くなる箇所を確認。最小化後の復帰とリサイズでは両方の取得画像が 1600×900 から 1482×903 に変化した。ドライバー指定なしの OpenGL 起動と `metal` 明示時のエラーも確認した。
- SDL GPU 有効・無効の MSVC 構文検査に成功。隔離バイナリで `--gui-automation-regression`、`--gui-viewport-edit-regression`、`--viewport-helper-regression` が成功。`git diff --check --ignore-submodules=all` も成功した。
- 初回の隔離ビルドで影が黒つぶれした原因は、隔離ビルドの include 順で古い生成済みヘッダーを使ったこと。本来の xmake と同じく Studio 専用の `build/generated/studio` を先に指定して解消。Visual Studio が MSVC 14.51 から 14.52 に更新されたため、正式な xmake Release 用の依存を再構築した。`temp_build/deno-2.6.9/deno.exe` を `DENO` に設定し、古い sokol-shdc の `.fibs` ビルドキャッシュを退避した。Release の xmake 構成は成功し、本体ビルドは待機箇所を調査中。
- 次は xmake Release の対象ビルドと回帰を確認し、Studio の選択マスク、Terrain ブラシのガイド、画像プレビュー、Play 時のゲーム GUI、ImGui 分離ウィンドウを移植する。SDL GPU は明示指定時に選択する。SDK と macOS の実機検証は今回の対象外。

`5cb4528` にコミット。正式な xmake ビルドは MSVC の検出直後に待機し、キャッシュ無効・単一ジョブで試すと `cl` が `-e` を受け取り `D8003` を返した。MSVC の直接ビルドと SDL GPU の実行検証は成功。xmake は設定と成果物を隔離した再試行でも MSVC 検出までを確認した。

## 2026-11-23 SDL GPU の Studio 選択アウトライン

- `SdlStudioViewportRenderer` が既存のビューポート選択クエリで BaseCube を集め、`SdlLiveScene` が実際の描画メッシュとマテリアル区間を選択パスへ渡す。`SdlBasicRenderer` はシーン深度を `LOAD` し、深度を書き換えずに R8 マスクを描く。輪郭をシーンカラーへ合成してから既存のポスト処理を通す。
- xmake のシェーダー生成スクリプトで SPIR-V と DXIL を生成。Windows の隔離 MSVC ビルドでビューポートから Model を選択し、一部が覆われた Cube にだけ輪郭が出ること、完全に遮蔽された Cube と選択解除後に輪郭が出ないことを確認。3 状態すべての PNG が Vulkan と D3D12 の間で全画素一致した。
- Vulkan／D3D12 とも複数マテリアル付き GLB の輪郭が表示され、ビューポートのリサイズ後に位置と大きさが追従した。
- xmake の Windows Release を再試行し、SDL GPU 有効・無効の両構成で Studio・Engine・Test・Runtime のビルドが成功。有効構成の Studio で選択と遮蔽の画像比較を再実行し、上記と同じ結果を確認。Engine の太陽の影とカスタム GLSL は両バックエンドとも変更前の PNG と全画素一致した。GUI 自動化、ビューポート編集、ビューポート補助の回帰 3 件が成功。
- 次は SDL ビューポートのホバー・Weld の強調表示と Terrain ブラシのガイドを移す。その後、ゲーム GUI、ImGui の分離ウィンドウ、未移植のシーン描画パスを続ける。

## 2026-11-23 SDL GPU の Studio 編集ガイド

- ホバーと Weld 候補は既存のビューポートのヒット判定を使い、`SdlLiveScene` が候補に対応する実描画メッシュを渡す。アウトラインの色と幅を指定できる共通パスへ整理し、主選択はポスト処理前、ホバーと Weld はポスト処理後に重ねる。
- Terrain ブラシはレイキャストが返した面法線を使う。シェーダーが面に沿うリングを生成し、当該ビューポートの深度を読み込む。リング描画でシーン深度は更新しない。ブラシ用の頂点転送も不要。
- Windows xmake Release で Studio・Engine・Test をビルド。Vulkan と D3D12 でホバー、Weld、Terrain ブラシの色、カーソルを外した際の消去、Cube によるリングの遮蔽を PNG で確認。選択・遮蔽・選択解除の PNG は両 GPU で全画素一致し、カスタム GLSL の後にも Weld の輪郭が表示された。最初の地形検証はカメラが地表より下にあり、位置を変えて再検証した。
- GUI 自動化、ビューポート編集、ビューポート補助、Terrain、Weld アセンブリの対象回帰が成功。Engine の太陽の影とカスタム GLSL の PNG は両 GPU とも変更前と全画素一致。
- 次は ImGui の分離ウィンドウを SDL に接続する。固定版の SDL GPU バックエンドは分離先のスワップチェーンへ直接描画するため、Studio が使う RGBA8 テクスチャと異なる形式のスワップチェーンにはウィンドウ単位の描画先と提示処理が必要。分離先への入力・フォーカス・DPI と、ゲーム GUI の移植は未完了。

## 2026-11-24 ImGui の SDL GPU 分離ウィンドウ

- 可視の SDL Studio で ImGui の分離ウィンドウを有効化。各ウィンドウの RGBA 描画先から SDL のスワップチェーンに転送する。分離先を閉じると GPU の登録と描画先を解放し、Studio 本体は描画を続ける。
- パネルの描画サイズは所属ウィンドウの倍率から計算する。Studio の SDL 入力はフォーカス先のウィンドウ ID に登録し直し、移動量とホイール量を切り替え時に破棄する。相対マウスの要求と現在の捕捉状態を分け、捕捉はフォーカス先に適用する。
- GUI 自動化に `--ui-automation-layout` と `capture_window` を追加。検証はアプリ内からの GPU 読み戻しとウィンドウ状態の取得で行う。デスクトップ撮影は中止し、その検証スクリプトと生成画像を削除した。
- xmake Windows Release で Studio・Engine・Test・Runtime と GPU Smoke が成功。Vulkan／D3D12 とも、125% DPI の単一モニターで分離パネルの描画と ImGui フォーカス、540×408 から 582×403 に変わるリサイズ、最小化からの復帰、分離先の終了後に本体が描画を続けることを確認。SDL 入力の再登録・旧ウィンドウのホイール破棄・破棄済みウィンドウの解除も両 GPU の Smoke で成功。対象回帰 5 件と選択アウトラインの GPU 画像比較が成功。
- 異なる DPI のモニター間移動、手動ドラッグによる再ドック、物理マウスの相対入力、IME は未検証。次は Studio と Engine のゲーム GUI を同じ SDL GPU の描画経路につなぐ。まず ScreenGui と WorldGui のレイアウト・ヒット判定・最終合成を接続し、SurfaceGui の焼き込みを続ける。

## 2026-11-24 ScreenGui と WorldGui を SDL GPU に接続

- ゲーム GUI のレイアウト、テキストと画像、BillboardGui の投影、ボタン判定、ツールホットバーを共通化。フォントと画像をバックエンドから供給し、SDL 経路では旧 Renderer の初期化を必要としない。ProximityPrompt のキー判定は ImGui の入力を使う。
- Studio はビューポートのゲーム領域に描画し、Play 中のメインゲームビューポートから Luau のボタンイベントを送る。Engine は SDL3 のイベントを ImGui にも送り、カスタムポスト効果後の色を LOAD して GUI を合成してから提示・PNG 読み戻しを行う。GUI の論理寸法と GPU ターゲットのピクセル寸法は別に扱う。
- Windows xmake Release で Studio・Engine・Test・Runtime をビルド。GUI 自動化・表示状態・テキスト配置・ビューポート編集・ビューポート補助・入力・起動引数の対象回帰 7 件が成功。両アプリで日本語、上下で色が違う SVG、BillboardGui の画像をアプリ内で読み戻し、各アプリ内で Vulkan と D3D12 が全画素一致した。Unicode パスのカスタムフォントも Engine の両 GPU で確認した。
- Studio の Play モードでクリックして Luau の `Activated` が発火し、GUI の背景が赤からシアンへ変わった。Engine の影と GLSL の PNG は変更前と同一。GUI 画像の検証にはアプリ内の GPU 読み戻しを使用した。
- 次は SurfaceGui。ゲーム GUI の共通コンテンツ描画を使い、ImGui のテクスチャ転送とベイクパスをシーン描画より先に記録する。SurfaceGui の合成と面へのヒット判定、Engine の実ウィンドウでのボタン入力、ProximityPrompt のキー操作は検証が残る。

## 2026-11-24 SDL GPU の SurfaceGui

- ScreenGui と WorldGui の移植を `4fca5e3` にコミット。GUI を含む Engine の通常ウィンドウからの起動と Luau による終了を Vulkan と D3D12 で確認した。
- SDL の Studio と Engine は、SurfaceGui の子を ImGui の独立描画リストで組み立てる。リストの作成後に現在のフォントアトラスを含めて転送し、透明な RGBA8 テクスチャへの描画をシーンパスより先に記録する。サイズと内容署名が同じ場合はベイク結果を再利用する。
- 不透明 Cube の SurfaceGui を面 UV でサンプリングし、プリマルチプライドの色を Cube のベースカラーに合成する。通常の深度・影・選択表示を使う。クリックは描画に使う面の頂点から UV を求め、手前の不透明 Cube の面を優先する。
- Windows xmake Release で Studio・Engine・Test・Runtime・GPU Smoke のビルドが成功。GUI 自動化・表示・テキスト配置・ビューポート編集・補助の回帰 5 件が成功。両アプリの Vulkan／D3D12 で、日本語グリフ、透明な画像専用の子、SVG の上下、半透明色の合成、表示切り替え、手前の Cube による遮蔽をアプリ内 GPU 読み戻しで確認。各状態の PNG は同一アプリ内でバックエンド間一致。
- Studio の Play で SurfaceGui のクリックから Luau の `Activated` が発火し、同じテクスチャで色と日本語テキストの更新を確認。遮蔽中は発火しなかった。Engine の太陽の影とカスタム GLSL の画像は変更前と同一だった。
- 次は通常シーンの未対応プリミティブと透過を移す。不透明 Cube 以外を遮蔽物とする SurfaceGui のクリック、Engine 実ウィンドウのボタン操作、ProximityPrompt 実キー操作は未検証。

## 2026-11-24 SDL GPU の基本プリミティブ

- SurfaceGui を `0adba2e` にコミット。Cylinder、Sphere、Wedge、TriangularPrism の位置・法線・UV とインデックス生成を CPU 処理に切り出し、旧 OpenGL と SDL の通常シーンで使う。SDL 向けの頂点転送時に法線を基準に三角形の巻き順を揃え、形状の描画、深度、影、選択マスクに同じ GPU ジオメトリを渡す。
- 選択パスがシーンの描画リストのインデックスでメッシュを再取得していたため、SurfaceGui の面分割が先にあると別のメッシュを参照し得た。対象メッシュから変換済みの選択描画を組み立てるよう修正。
- Windows xmake Release で Studio・Engine・Test・Runtime が成功。両 GPU の両アプリで 4 形状の色と輪郭、Cube による Sphere の部分遮蔽の PNG を確認。アプリごと・状態ごとに両 GPU が全画素一致した。Engine では Sphere の影が `CastShadow` で切り替わり、両 GPU で一致した。Studio では SurfaceGui を含むシーンで Sphere の選択輪郭を両 GPU で確認。GUI 自動化・ビューポート編集・ビューポート補助の回帰 3 件が成功。
- 次は透過と GLB マテリアルのアルファモード。既定経路の切り替え、材質・デカール・空・組み込みポスト効果、クリーン配布物での通し検証が残る。

## 2026-11-24 SDL GPU の半透明と GLB アルファモード

- 基本形状を `40cd139` にコミット。SDL の通常シーンで、半透明をオブジェクトまたは GLB マテリアル区間の中心のビュー深度で奥から並べる。不透明と Terrain の後に既存深度をテストし、半透明は深度を書き換えない。
- GLB の `OPAQUE`、`MASK`、`BLEND`、`alphaCutoff`、`doubleSided` を保持する。`MASK` は色・影・選択描画で同じテクスチャと閾値を使う。初回テストで片面素材の裏面まで合成されていた原因は、ブレンド用パイプラインが両面設定をコピーしていたこと。片面を背面カリングに戻して修正した。
- Windows xmake Release で Studio・Engine・Test・Runtime・GPU Smoke をビルド。Studio と Engine の両 GPU で、2 層の 50% 透過を重ねた箇所が RGB `191,64,128`、手前の不透明 Cube が `0,255,0` になることを確認。GLB の同じ画像を 3 モードで描画して、画像アルファ無視、切り抜き、半透明を確認した。
- 半分が透明な GLB の影は不透明時の 5,329 ピクセルから 2,670 ピクセルへ減り、両 GPU の PNG は一致。Studio の選択輪郭も切り抜かれた側にだけ発生した。MeshCube フォールバック、GUI 自動化、ビューポート編集・補助の回帰 4 件が成功。既存の太陽の影とカスタム GLSL の PNG は従来と一致した。
- 次は Material の画像マップ、Decal／Texture の描画。交差する半透明メッシュをピクセルごとに整列する処理は未実装。

## 2026-11-24 SDL GPU の Material BaseColorMap

- 半透明と GLB アルファモードを `88f8c0e` にコミット。Material の `BaseColorMap` は既存の FileRef 解決を使い、ワールド座標と `TextureScale` を使ってトライプラナー投影する。BaseCube の色と GLB のベーステクスチャに乗算してから SurfaceGui を合成する。
- Material とゲーム GUI の PNG／SVG は共通の上原点 RGBA8 デコーダを使う。Material 用 GPU テクスチャはファイル更新時に差し替え、読み込みに失敗した場合は直前のテクスチャを使う。シーンから参照されなくなったテクスチャは SDL の遅延解放に渡す。
- Windows xmake Release で Studio・Engine・Test・Runtime が成功。Vulkan／D3D12 の両アプリで Unicode パスの画像、上下、色の乗算、2 stud と 4 stud のタイルを GPU 読み戻しで比較し、各アプリで PNG は全画素一致。Engine で Luau の `TextureScale` 更新を確認し、Studio では実行中の画像ファイル差し替えと不正ファイル時の成功版維持を確認した。ScreenGui、BillboardGui、SurfaceGui の再検証も成功した。
- 次は Decal／Texture の面投影と Material の残りの画像マップ・PBR。Studio の画像プレビュー、空、組み込みポスト効果、既定経路の切り替えとクリーン配布物の通し検証も残る。

## 2026-11-24 SDL GPU の Cube 面 Decal／Texture

- Material の BaseColorMap を `bda7aa8` にコミット。通常シーンの Cube に対し、Decal と Texture の画像・色・アルファ、Texture の `StudsPerTileU/V` を適用する。BaseColorMap と共通の GPU 画像キャッシュを使用し、追加の描画パスを開かずに面へ合成する。
- 同じ面は Cube 直下の Decal、SurfaceGui、Texture を先に扱い、空き面を Material の子で補う。同一ソースの同種要素が重複した場合は子の名前順で決める。Decal に覆われた SurfaceGui はクリック対象から外す。
- Windows xmake Release で Studio・Engine・Test・Runtime が成功。両アプリの Vulkan／D3D12 で Texture の繰り返しと上下、Decal の色とアルファ、面指定、Material の補完を確認し、アプリ単位で両 GPU の PNG が全画素一致。Studio Play で Decal に覆われたボタンは非発火、Decal を除いた対照では発火。GUI 自動化・表示・ビューポート編集・補助の回帰 4 件も成功。
- 次は他のプリミティブと MeshCube の Decal／Texture、Material の Roughness／Metallic／Normal と PBR、空と組み込みポスト効果。既定起動への切り替えはこれらに続く。

## 2026-11-24 SDL GPU のプリミティブ面 Decal／Texture

- Cylinder、Sphere、Wedge、TriangularPrism の CPU メッシュに既存の面順に対応するインデックス範囲を追加。共通 SDL レンダラーは直接の Decal／Texture と Material の補完を、画像があるプリミティブの各面へ適用する。Wedge の Front と TriangularPrism の Left は面を持たない。タイル間隔の基準は Face に対応するローカル `Size` の軸寸法。
- Seat、SpawnLocation、Truss を通常の Cube 形状で描画する。Skybox は空の工程で扱う。
- xmake Windows Release で Studio・Engine・Test・Runtime が成功。Vulkan と D3D12 の両アプリで Cylinder、Sphere の Material Decal、Wedge のタイル Texture、TriangularPrism、Seat の画像を GPU 読み戻しから確認。画像はアプリごとに全画素一致。Studio で面画像付き Sphere の選択輪郭、GUI 自動化・ビューポート編集・補助の回帰 3 件も確認。
- 次は MeshCube の UV 円形 Decal と Face 投影。既存は最大 8 枚を引数とする配列テクスチャ方式で、UV の下原点、ローカル法線による Face 投影の制限、マテリアル区間ごとの重ね順を維持する。

## 2026-11-24 SDL GPU の MeshCube Decal

- MeshCube 直下の Decal を子の名前順で最大 8 枚合成する。UV 円形モードの下原点、Face モードのローカル座標・法線、色とアルファの重ね順を引き継いだ。各マテリアル区間で同じ投影データを使い、元の GLB アルファモードを維持する。
- デカール画像は透明余白付きの RGBA8 アトラスに詰める。同じ画像列の MeshCube がアトラスを共有し、画像の更新時は差し替え、使用されなくなったアトラスは解放する。
- xmake Windows Release で Studio・Engine・Test・Runtime が成功。Vulkan／D3D12 の両アプリで、Face の上下と裏側への非投影、UV 円形の順序、GLB のマスクで穴が維持されることを PNG で確認。検証した PNG は各アプリ内で両 GPU が全画素一致。Engine で 8 枚目と二つのマテリアル区間への投影、Luau の UV 中心更新も確認。
- MeshCube フォールバック、GUI 自動化、ビューポート編集・補助の回帰 4 件が成功。既存の影とカスタム GLSL の画像は変更前と同一。次は残りの Material マップと PBR、空、組み込みポスト処理へ進む。

## 2026-11-24 SDL GPU の Material マップと PBR 直射

- Material の Roughness／Metallic／Normal マップを既存 FileRef 解決と画像キャッシュへ接続した。ワールド座標のトライプラナー投影で BaseColor、粗さ、金属度、法線の座標を揃え、法線マップは whiteout blend と `NormalStrength` を適用する。
- Material を持つ lit 描画に GGX／Smith／Schlick の直射計算と拡散環境光を追加。Sun の方向は影マップと同じ Sun から取得し、Lighting の色と強度を適用。PointLight と SpotLight は距離とコーンの減衰を使う。既存の影マップは PBR の太陽光だけを減衰させる。
- xmake Windows Release で Studio・Engine・Test・Runtime をビルド。Vulkan／D3D12 の両アプリで各マップの反映、NormalStrength=0、PointLight の減衰と SpotLight の向き・範囲を GPU 読み戻しで確認。パネル比較 20 組のうち 19 組は全画素一致、残る Engine の金属度対照は 2 ピクセルだけ RGB の最大差が 1。Engine で Lighting の色と PBR 面の影も確認し、既存の非 Material の影とカスタム GLSL は従来 PNG と一致した。
- Material Map、Material Service、ビューポート補助、GUI 自動化の回帰 4 件が成功。次は空と環境スペキュラ反射、非 Material の Lambert 照明、組み込みポスト処理。SDK と macOS 実機検証は別工程。

## 2026-11-24 SDL GPU の Skybox

- Studio と Engine の共通シーンで Skybox の 6 面を描画する。最後に登録された表示対象を選び、ルートの位置を変えずカメラに追従させる。回転と Size の比率、面の画像・Decal の合成、画像が無い面の Color を適用する。面画像は Material と共通の更新付き画像キャッシュを使う。
- 不透明物の描画後にシーン深度をテストし、深度を書き込まずに空を描く。半透明物はその後で空と合成する。Skybox は影と選択描画の対象外。
- xmake Windows Release で Studio・Engine・Test・Runtime が成功。Studio で全 6 面、カメラ移動、画像なしの面、上下と遮蔽・透過を確認。Engine で回転、色へのフォールバック、遮蔽と透過を確認した。両 GPU のアプリ内 PNG 13 組が一致し、既存の影とカスタム GLSL の PNG も変更前と一致。クローン、ビューポート補助、GUI 自動化の回帰 3 件が成功。
- 次は Sun／Moon の円盤・満ち欠け・光条と雲、Skybox を使う環境スペキュラ反射。組み込みポスト処理、Studio の画像プレビューと実機入力検証、配布物の確認、SDL GPU の既定化と旧描画経路の撤去も残る。

## 2026-11-25 SDL GPU 移行 1・2 作業途中

- 作業 worktree: `build/sdl-gpu-worktree`、基点 `8737cba`。元の master worktree と `.xmake` ローカル差分は保持。移行 worktree に固定サブモジュールと `external/sokol-tools/ext/SPIRV-Cross` を初期化し、xmake で元 worktree の `lib` を依存物として参照。
- 太陽・満月の共通 Sphere を描画リストへ接続し、半透明球を他の半透明メッシュと深度順に並べる変更を作業中。6 種の組み込み PostEffect と Custom の ZIndex 混在処理、および SPIR-V から MSL への変換 API は初版。いずれも実機検証前。
- Windows xmake Release の初回 Engine ビルドは、SPIRV-Cross 未展開で停止。固定版を展開済み。再ビルドと、天体・PostEffect の Vulkan/D3D12 両方のアプリ内 PNG 検証が次の手順。`build/sdl-gpu-validation` に既存天体素材と PostEffect 検証素材を準備した。
- 非 Material の Lambert 照明を実装中。雲、Skybox 環境反射、影の差異、SurfaceMark、パーティクル、LiquidCube、ゲーム内 Highlight、Metal 用組み込みシェーダー生成と実行時接続は未完了。SDK と macOS 実機は対象外。
- `shaders/sdl_gpu/post_effect.hlsl` の SPIR-V／DXIL 生成は成功。正式ビルド・回帰・GPU 出力はまだ合格していない。`.xmake` の差分はこの worktree での xmake 設定による生成物なので、ソース差分と区別する。
- 追記: xmake Release の `RecubinEngine` と `Recubin` はビルド成功（`-P . --depdir=C:/Users/Ryarta/Documents/Recubin/lib`）。Engine/Studio と Vulkan/D3D12 の天体素材 17 ケースを再取得し、アプリ別の各 GPU 出力は全ケース一致。太陽・満月の可視表示も確認したが遮蔽・深度順・地平線の期待値確認は継続中。
- PostEffect の 6 組み込み、カスタム混在、初回エラーの検証スクリプトは通過。CRT は 960×540 中 76 画素で GPU 間 RGB 最大差 1、VHS は時刻依存。混在チェーンの具体的な上下・色・順序の期待値検証と、成功版維持の再読み込みは未完了。Lambert のレビューで PBR マッピングの回帰を修正し、修正後の再ビルド・材質検証が必要。MSL 変換 API はコンパイル成功だが、Metal 実行経路と組み込み生成は未接続。
- 追記: 雲専用 SDL パスを追加し、Skybox/月相後・半透明物前に深度テスト付きで合成。Windows Release の Studio/Engine ビルド成功。Weather の高さ・密度・風と前景 Cube の遮蔽を両 GPU のアプリ内 PNG で確認し、主要プローブは一致。天体 17 ケースも雲追加後に再実行して両 GPU 画像が一致。
- Custom GLSL の赤→緑→構文エラーは PowerShell/.NET 版で両 GPU を実行し、最後の緑の全画素維持と警告 1 回を確認。Custom→組み込み→Custom の座標・ZIndex は 5 点の期待 RGB と比較。Lambert の材質マップ検証素材には FileRef 解決失敗があり修正中で、まだ合格ではない。
- Metal: SPIRV-Cross と変換ツールを xmake に接続し、Engine のビルド成功。SDL のシェーダー選択と PostEffect 実行時 MSL 経路を追加中。ただし生成 MSL の資源 binding が HLSL の slot と一致するかレビュー中であり、Metal 対応は未完了。macOS 実機試験は後続工程。
- 追記: Lambert の BaseColorMap なしで各 Roughness/Metallic/Normal マップを個別 on/off にした対照を用意し、Vulkan の該当画素差を確認。Sun と Point の Lambert 対照も確認したが、Spot のテストは同値となったため照射条件を調査中。D3D12 を含む最終完走は未了。
- Skybox 環境反射の shader と既定空 cubemap の基盤を追加。旧式の mip 平均化と cloud 解放後のポインタ初期化を修正したが、現時点では未統合・実機未検証。Skybox 入力6面、GGX prefilter と PBR shader への接続が残る。Metal 生成 MSL は全既存 shader の binding と entrypoint を照合済み。固定環境は Windows であり Metal 実機は未検証。
- 最後の Engine 再リンクは検証プロセスが実行ファイルを開いていたため LNK1104。プロセス終了後、作業中のソース変更が落ち着いてから Windows xmake で再ビルドする。生成 `.xmake` は作業用キャッシュ差分として残っている。
- 追記: Lambert の Sun／Point／Spot／Unlit 対照と、BaseColorMap 無しの Roughness／Metallic／Normal 各 on/off 対照が Vulkan／D3D12 で通過。公開 Custom GLSL を glslang→SPIR-V→MSL に変換する Windows の実ライブラリテストで `main0` と texture/sampler/buffer 0 を確認。Metal 実機未検証。
- Highlight 対象の BaseCube/Model 収集を旧 Renderer と SDL で共有するユーティリティに切り出した。SDL Highlight 本体は未実装。
- Skybox 6面 source cubemap の中間実装はレビューで各方向に対する描画行列の適用不足を発見し修正中。GGX prefilter の実行と PBR 接続、更新失敗時の動作、全 GPU 検証は未完了。現在変更途中のため再開時に `SdlBasicRenderer::draw` と `SdlSkyboxSource` を最初にレビューする。

## 2026-11-26 SDL GPU 移行 1・2 継続

- Skybox の回転を環境 source signature へ追加。旧 GGX BRDF・roughness mip の環境反射を PBR に接続し、画像なし／Skybox 不在は既定空を使用。Windows xmake Release の Studio・Engine が成功。6色・回転・既定空の Engine capture は Vulkan／D3D12 で各画像一致。Studio 同一プロセスで Skybox 画像を赤→緑へ差し替え、鏡面 Cube の領域の反射更新を両 GPU で確認。回転・削除の同一プロセス検証と6面の方向・上下の期待値は未了。
- 環境 cubemap 作成失敗の候補解放で旧テクスチャが破棄され得る問題、同一署名の source 再試行抑制漏れを修正。prefilter/source pass の failure はエラー記録して描画を中断、作成失敗は旧版または fallback を保持して継続。全 failure 経路の実機注入検証は未了。
- ParticleEmitter の既存粒子状態を読む SDL GPU billboard パスを追加。実カメラ上方向・roll、depth test、buffer cycle を使用しシミュレーションを描画から更新しない。Windows xmake Studio/Engine Release build 成功。Engine の表示・遮蔽と Studio Play の表示・遮蔽・roll を Vulkan／D3D12 の app内 capture で確認。複数 viewport は未検証。
- 引き続き未完: LiquidCube の波と各描画パスの同期、SurfaceMark、ゲーム内 Highlight、影の遠近・設定差、反射の方向・キャッシュ検証。SDL の環境更新まわりは大きな中間実装のため最終ソースレビューと regression が必要。Metal は生成・変換を Windows 上で検証済みだが macOS 実機は後続工程。
- 追記: Cube の標準 geometry が面法線ゼロで Lambert の ground が ambient のみとなり影も見えなかった原因を修正。既存 createCubeVertices を使う24頂点 Cube を default/面範囲で共用し、Vulkan/D3D12 とも影 ROI (550,350) が CastShadow on=(170,170,170)、off=(255,255,255)。正式な影距離・フェード・ShadowMode 対照と3カスケードは未完。
- LiquidCube は Cube geometry へ接続し、旧波式を通常・shadow・selection の共通頂点 shader へ追加。Studio で2時刻の上面変化、Engine の半透明表示、影 on/off の画面差を両 GPU で確認。選択輪郭と厳密な頂点同期は未検証。
- SurfaceMark の対象・画像 cache 収集と GPU shader/pipeline/depth resource は中間実装。現在 mark 毎の depth/composite pass と scene draw への接続を実装中で、機能検証前。旧 Renderer の cascade 数学を共通関数へ移す作業も進行中。
- 追記: 実行中 Skybox 画像の赤→緑差替えを Studio 同一プロセスで行い、Cube 正面 ROI の反射色変化を Vulkan/D3D12 で確認。影の有効シーンでは ShadowDistance、FadeDistance 単独対照、ShadowMode Never/Normal/Always、CastShadow の ROI を両 GPU で確認。GPU の3 cascade・PCF は未実装。
- `SdlMaterialLighting` に shadow 値を追加した際の GPU UBO offset 錯誤を発見し、GPU 専用 payload と offset/size static_assert で修正。その後 Engine/Studio の xmake Release が成功。

## 2026-11-26 夜 SDL GPU 1・2 継続

- 現在ブランチ先端は `113dbb2`。作業開始時はクリーン。今回の Engine ビルドによって `.xmake` cache が変更されている。
- 3 cascade GPU 実装が未完成なのに最初の cascade だけを単一 shadow map へ適用していたため、遠景を損なう中間接続を外して元の単一 shadowProjection に戻した。3 cascade の CPU 共通計算自体は残り、GPU array/pass/PCF と検証は未完。
- SurfaceMark の overlay pipeline に alpha blending を追加し、vertex shader が SDL 深度変換を通常 overlay にも二重適用していた問題を修正。Windows xmake Release `RecubinEngine` build 成功。`build/sdl-gpu-validation/smcheck-oblique-fixed-{vk,d3d}/render.png` の赤・青の投影が現れ、両 GPU の PNG は一致。投影深度・Exclude・画像上下・複数 Mark 順・Studio は未合格、対照検証が必要。
- 現在の未コミット変更は `SdlScenePreview.cpp`（影の中間配線除去）、`SdlBasicRenderer.cpp`（SurfaceMark blend）、`surface_mark.hlsl`（二重深度変換修正）と xmake のローカル cache。SurfaceMark の一時診断出力は削除中。次は前後遮蔽・Exclude の対照と Studio build/capture、次いで 3 cascade とゲーム内 Highlight を実装する。
- 続き: SurfaceMark の深度 pass に専用 fragment shader、対象 alpha と alpha blend を接続し、overlay の clip Z 二重変換を除去。一時診断ログを削除、Engine build 成功。`smcheck-oblique-fixed-vk/d3d` は赤青の投影が見え両 GPU PNG 一致。ただし2つの Mark が互いに対象を上書きし得るため Exclude の深度合格証拠にはできず、単一 Mark の対照を準備・位置調整中。空の Include／対象なしは正常 no-op とした。
- 追記: 単一 Mark の Include／Exclude／Back-only を Vulkan と D3D12 で再取得し、各 GPU 間 PNG が完全一致。Exclude と Back-only の背面青色領域は同一で、対象除外と背面投影を確認した。一方 Include の同領域はすべて赤く、投影方向の前面遮蔽を示す対照にはなっていないため別 fixture が必要。3 cascade は実 camera の FOV・aspect を呼び出し元から渡す方針で実装中。Highlight は対象収集後、共通 renderer に fill／outline を追加する方針。
- 追記: Highlight の収集、深度無効 fill と専用 wall-through outline を追加。既存 Studio 選択 mask は深度付きで維持。Engine および Studio の Vulkan/D3D12 capture で表示・Model 子・無効・遮蔽越しを確認。Highlight shader の SPIR-V/DXIL/MSL 出力と MSL buffer 0 を確認。Studio 選択自動操作は Welcome に戻り未合格。
- 3 cascade 初版は Engine xmake Release build 成功。view-space depth 選択、3層 shadow target、PCF、境界 blend、距離 fade と invalid 時の単一層選択を接続したが、修正前の画像で D3D12 と Vulkan の影に大きな差が見つかり原因調査中。修正後に再撮影が必要。Orbit preview は単一影の fallback。
- SurfaceMark 前後遮蔽は再現用 ROI を作成して診断中。current/nearest の直接出力で調べたところ、当初の背面 ROI は前面と同じ projector UV ではなく、遮蔽不良の証拠にはならなかった。投影 footprint が重なる ROI の検証が必要。
- 追記: D3D12 shadow で配列 layer 1/2 が clear depth 0 と読まれることを診断。3個の独立 depth texture（sampler 1/9/10）へ変更し、near/far/fade/CastShadow の両 GPU ROI が一致。slot 9/10 の SPIR-V combined sampler 注釈と MSL texture/sampler binding も確認。最終 shader build 成功。カスケード境界の画質・Studio シーンは未検証。
- SurfaceMark の小型前後 probe は同一 projector UV に対し Include で前面による背面遮蔽、Exclude で背面投影を両 GPU で確認。旧 OpenGL の画像読み込み反転と SDL の非反転の差を補正し、画像上下・半透明合成・名前順重ねを両 GPU で再検証。Studio での通しと対象差し替えは未検証。
- Highlight は旧式の形状別 edge ribbon を SDL GPU に追加し、Cube の共通 edge データを GL 初期化前にも利用できるようにした。ゼロ行列を渡して表示されなかった問題を修正し、Engine Vulkan/D3D12 の画像一致と Cube/Model の edge 表示を確認。完全透明 Cube の Highlight on/off も両 GPU で 4,406 pixel 差を確認。Studio の透明対象 on/off 両 GPU と既存 selection の比較は継続中。
- 最新 Studio Release で既存の Skybox 画像差し替えを同一プロセスで再検証し、鏡面 ROI が赤→緑へ変化、両 GPU 画像一致。回転・削除の同一プロセス fixture は作成済み、実行検証中。影は別 cascade の近遠で両 GPU 一致するが split 境界連続性は未検証。
- 追記: GLSL 構文エラーは元 `post-bad.glsl` の 3 行目として Vulkan/D3D12 ともログに出ることを確認。Studio の透明 Highlight は両 GPU on/off capture を取得したが、on 画像の GPU 間に差があり ROI の厳密比較が残る。
- Highlight の Sphere/Cylinder/Wedge/TriangularPrism の edge は旧 GL 初期化依存で SDL では空になることを発見。CPU geometry と edge 生成を共通化する実装を進行中。Studio の Skybox 回転・削除は編集モードで Lua が動かず未検証、Play の操作方法が必要。
- 追記: Cylinder/Sphere/Wedge/TriangularPrism の Highlight edge を旧 GL 初期化から共通 CPU geometry へ移行。Sphere の3大円と他の hard edge を保持し、4形状 fixture の Engine Vulkan/D3D12 on/off、両 GPU PNG 一致を確認。Engine と最新 Studio の xmake Release build 成功。Studio 4形状 capture は実行中。
- Studio 最新 Release の4形状 Highlight fixture も Vulkan/D3D12 で実シーンと edge を確認し、両 GPU PNG 一致。`git diff --check --ignore-submodules=all` は whitespace error なし（progress.md の CRLF 警告のみ）。

## 2026-11-27 作業中断時の引き継ぎ

- 移行 worktree は `build/sdl-gpu-worktree`、ブランチは `codex/sdl-gpu`。中断直前の基点は `113dbb2`。この項目を含むコミットへ、作業中のソースとこの記録を保存する。`.xmake/windows/x64/cache/` の差分は xmake によるローカル生成物としてコミット対象に含めない。元の master worktree とその未コミット変更は保持する。
- 目標全体は未完了。引き継ぎ 1・2 の機能と検証を進めたが、SDL GPU の既定化や旧描画の撤去は行っていない。直前の Windows xmake Release では Engine と Studio のビルドが成功。直近の両 GPU capture では SurfaceMark の前後遮蔽・上下・透明合成、Highlight の4形状、影の近遠・CastShadow・fade、Custom GLSL エラー時の元ファイル名と行番号を確認した。詳細と対象条件は直前の追記を参照。
- **最優先の未解決事項**: `shaders/sdl_gpu/basic.hlsl` の影は旧 `shaders/sokol/main.glsl` と異なる固定 bias `0.002`、split 手前のみの線形 blend、遮蔽値 `0.45` を使っている。旧式の法線依存 bias、split 前後の smoothstep、PCF の範囲外処理、Lambert/PBR への合成を照合して修正し、接触影・斜面・境界を Vulkan/D3D12 と Studio で検証する。境界付近の caster を含む capture は両 GPU で一致したが、境界を横切る同一 receiver の連続性を証明できていない。
- Skybox 環境反射は画像差し替えを同一 Studio プロセスで確認済み。回転・削除の同一プロセス検証、全6面の厳密な方向・上下、作成失敗時の動作は未了。ソース調査では Skybox 不在分岐で prefilter を解放しても source cubemap と depth が残る可能性、および署名値 0 を未設定 sentinel として使う問題を確認した。実コードを再確認してリソース寿命と署名状態を修正・検証する。
- Highlight の Studio 透明 on/off は両 GPU で画像取得済みだが on 画像が GPU 間で異なり、対象領域の厳密比較が未了。通常 Studio selection、LiquidCube の選択輪郭と波の同期、ParticleEmitter の複数 viewport、SurfaceMark の Studio 通しと対象更新も未検証。
- PostEffect の組み込み6種は旧 shader と式・ZIndex 順を照合済み。Custom GLSL は正常編集・エラー時の成功版維持・初回素通しを検証済みだが、空 `FragmentShaderFile` の無警告 skip は旧経路との違いとして要確認。timestamp が変化しない編集の再読み込み、最終配布物での一連の確認、生成 MSL の実機確認は未了。macOS のビルド・Metal 実機は後続工程。
- 以降の工程: Studio の画像プレビュー、異なる DPI・IME・相対マウス等の実機検証、Engine 起動モードと Studio Play、クリーン配布物、Windows xmake の Test/Runtime を含む最終回帰。合格後に SDL GPU 既定化と旧 OpenGL/Sokol 等の撤去を行う。SDK 新仕様と旧 Python ビルドは対象外。
- 検証素材・PNG は worktree の `build/sdl-gpu-validation` にあるローカル生成物であり、コミットに含まれない。別環境で再開する場合は必要なシーンとスクリプトを再作成する。デスクトップ撮影は使わずアプリ内 capture を使う。
- 2026-12-15 再開後: `basic.hlsl` の shadow receiver を旧 GLSL に寄せ、法線・光方向依存 bias、範囲外 PCF の除外、完全遮蔽、split 前後 smoothstep、view depth と light clip の範囲判定を追加。Skybox 不在時の source/depth cubemap 解放と signature の optional 状態も修正。Engine xmake Release build 成功。shadow near/far/fade/cast-off/split-near/split-far と environment six/rotated/fallback を Vulkan/D3D12 で再取得し、9組全て PNG SHA256 完全一致。split boundary の同一 receiver 連続性と Skybox 回転・削除同一 Studio process、環境生成 failure injection は依然未検証。
- 追記: Custom PostEffect の空 FragmentShaderFile を full path 付きで一度だけ warning し、効果を bypass するよう修正。Engine と Studio の xmake Release build 成功。空 path 専用 app capture / warning 回帰は未実施。
- 追記: 空 FragmentShaderFile fixture を Engine の Vulkan/D3D12 で実行。双方 exit 0、full path 含む warning は1回ずつ、効果 bypass の出力 PNG は両 GPU で SHA256 `3B5D5E1F10555B05...` と一致。
- 2026-12-15 継続: shadow split を同一画面で横切る receiver fixture を試作したが、現配置では受け面が capture に写らず、境界 blend の検証証拠にならなかった。近・遠 split の別 fixture は引き続き両 GPU 一致。その後、画面内 viewDepth が split を横切る配置を再設計した。
- 2026-12-15 継続: Engine self-check は Workspace Script を実行することを利用し、Skybox を同一プロセスで Quaternion.fromAxisAngle により回転してから Destroy する fixture を実行。Luau logs で rotated/deleted の両操作を確認。回転のみ capture は基準と画像差あり、Vulkan/D3D12 とも同一 SHA256。回転後削除までの最終 capture も両 GPU SHA256 一致。Studio edit-mode は Script を実行しないため、実行時 mutation の証拠は Engine 同一プロセス経路。
- 2026-12-15 継続: `shadow-split-receiver-z10-small.yaml` と `shadow-split-receiver-z20-small.yaml` で、同じ水平受影面上の影を split 2・split 1 の両方に跨がせて確認。60度投影と面上端 y=9 から、split 2 の ROI は約29.6〜23.9（split 2=27.01）、split 1 の ROI は約11.3〜10.2（split 1=10.72）。各 fixture の CastShadow on 画像は Vulkan/D3D12 間で一致し、off 画像も両 GPU 間で一致。境界を跨ぐ同一平面上のサンプルは on が影色76、off が255で連続し、split seam は見えなかった。split 2 の on/off SHA256 prefix は `27F637F1DD69A02D...` / `4C8D1F2FCFE7CBA9...`、split 1 は `005333A2BBCE6325...` / `A5BB38FA39EB568C...`。斜面/接触影は未検証。
- 2026-12-15 継続: 空の `FragmentShaderFile` の警告状態を full path ごとに分離し、複数の空 Custom PostEffect がそれぞれ警告されるように変更。また、Custom GLSL は毎回ファイル本文を読み、`last_write_time` が同じでも保存済み本文と異なれば再コンパイルするよう変更。理論上の hash collision を避けるためソース本文の完全比較にした。ソースレビューと `git diff --check --ignore-submodules=all` は通過。実行時再読み込みのファイル読み込み負荷は未計測。
- 2026-12-15 継続: PATH 外の `C:\Program Files\xmake\xmake.exe` を使い、`config -P . -p windows -a x64 -m release --depdir=... --sdl-gpu-preview=y` 後に Engine と Studio の Release build が成功。`SdlPostEffects.cpp` の正確な本文比較と空パス警告分離、`SdlBasicRenderer.cpp` の Skybox resource 解放と shadow bias を含む。
- Custom GLSL の同一タイムスタンプ試験を新しい Engine で Vulkan/D3D12 両方に実行。ファイルを red→green→構文エラーと書き換え、各回 mtime を初期時刻へ復元。両 GPU とも最終画像は green（構文エラー時に成功版維持）、警告は1回。複数空 FragmentShaderFile の fixture も両 GPU で実行し、個別 full path の warning が2件、bypass画像 SHA256 `3B5D5E1F10555B05...` で一致。
- 旧 GL shadow pass の `glPolygonOffset(1.0f,1.0f)` に対応する caster 側 rasterizer depth bias を SDL shadow pipeline に設定（constant/slope=1、clamp=0、enable）。受影面だけの斜面 CastShadow on/off を比較すると、変更前の波状セルフシャドウ差分 79,036 px が変更後 863 px まで減少。残りは投影面の最下端6行で、面内部の模様状 acne は見えない。接触影ありの斜面は on/off 差分 1,913 px で shadow が維持され、Engine の on/off capture は Vulkan/D3D12 ごとに SHA256 完全一致。split 1/2 fixture も新 bias で再撮影し両 GPU 間で一致、境界ROIの影色は継続。
- Studio UI automation で斜面接触の CastShadow on/off を Vulkan/D3D12 capture。UIAUTO の capture/quit 成功、on PNG hash `A647C75BDD59C25E...`、off `F27639313E386D4D...` でそれぞれ GPU 間一致。デスクトップ撮影は未使用。
- 2026-12-15 継続: Custom GLSL の同一タイムスタンプ編集は新 Engine で Vulkan/D3D12 両方、red→green→構文エラーの順に実行。mtime を毎回初期時刻へ戻しても green に更新し、最後の構文エラー時は成功版を保持、警告1回。空パス2 Instance は両 GPU で full path ごとに2警告、bypass画像 SHA256 `3B5D5E1F10555B05...` で一致。`RecubinPostEffectGlslCheck` と `RecubinPostEffectSpirvCheck --vulkan-device` が成功。Release build 時の生成 MSL は `PostEffectUniforms [[buffer(0)]]`、`screenTexture [[texture(0)]]`、`screenTextureSmplr [[sampler(0)]]` を確認。Metal hardware は未検証。
- 2026-12-15 継続: SDL caster depth bias を含む Engine/Studio Release 再 build 成功。受影斜面だけの CastShadow on/off 差分は変更前 79,036 px、変更後 863 pxで、残りは画像下端6行のみ。接触影の on/off は1,913 px差があり接触位置に影が連続。両 GPU の Engine PNG は on `B2B13FD362F98567...`、off `8B631739E04E7FEB...` で一致。
- 2026-12-15 継続: Celestial Studio の初回 capture は設定書換え対象の camera position が誤っており、証拠として不採用。`[0,3,8]` を `[0,14,34]` に直して UI automation capture を再取得。Studio Vulkan/D3D12 で太陽遮蔽・半透明越し・満月/三日月/回転月を確認し、各ケースの PNG が完全一致。Studio on/off 斜面も corrected camera で再撮影、on hash `2BE148A94EE7419E...`、off `3CEA2EA43D10AD79...` の GPU 間一致。Opaque Sun cover の central cube ROI は flares 無し対照と同色で円盤遮蔽を確認。地平線フェード on/off は Engine/Studio 両方で画像差があり、各 GPU 間 hash 一致。完全遮蔽時の画面隅ROIはベール無し対照と一致し、veil が全画面に残らないことを確認。
- 次の作業: caster bias 後の面端差分を接触影/端部のどちらか確定し、近接面を追加比較。PostEffect 本文の毎フレーム読み込み負荷を計測。環境 cubemap failure injection、SurfaceMark/Particle/LiquidCube の未検証事項、カスタム PostEffect の配布物検証を進める。macOS/Metal 実機、Studio画像プレビュー/DPI/IME、起動・配布と SDL 既定化/旧描画撤去は後続。

- 2026-12-15 継続: Studio 同一プロセスで Skybox 面画像を赤から緑へ差し替え、Vulkan/D3D12 で差し替え前後をアプリ内 capture。前画像は中央 RGB(208,48,48)、後画像は RGB(48,208,96)。両 GPU で前後それぞれ SHA256 が一致し、前後画像は異なることを確認。

- 2026-12-15 継続: SDL の環境 cubemap 生成を「Skybox があり6面が揃う」条件に変更し、画像がない面も Legacy と同じく Skybox.Color で焼く。Skybox 不在時の cubemap/depth 解放と signature reset は維持。Engine/Studio の xmake Windows Release build 成功。赤/緑の color-only Skybox と Metallic=1 の Cube を Engine で capture し、Vulkan/D3D12 それぞれで RGB が反映され、各ケースの PNG SHA256 は両 GPU 間で一致。Studio の UI automation capture も赤/緑ケースで両 GPU 間一致。Skybox 色変更による環境反射の差を Engine で確認。
- 2026-12-15 継続: color-only Skybox の修正後、`surfacemark-validation`、`surfacemark-oblique`、depth include/exclude、`liquid-validation`、`highlight-validation` を Engine self-check で両 GPU capture。各 fixture の Vulkan/D3D12 PNG は SHA256 完全一致。SurfaceMark の赤/青の投影と遮蔽、LiquidCube の透過表示を PNG で視認。これらは静的 self-check の確認であり、ParticleEmitter の Luau Play 状態更新、LiquidCube の時間変化/影、Studio での各 ROI・複数 viewport の確認は引き続き必要。
- 2026-12-15 継続: SurfaceMark の専用 SVG を Studio 同一 process で red→blue に差し替え、両 GPU の before/after PNG がそれぞれ完全一致。固定 ROI RGB は red `(224,32,48)`→blue `(32,96,224)`。ParticleEmitter は Luau `ParticleDriver` を Play で開始し `Emit(12)` ログを確認。240フレーム後の粒子赤画素 bbox は Vulkan 26x26→34x34、D3D12 26x26→36x36。遮蔽 fixture は両 GPU で前景 cube 後方の赤粒子 0 px。Engine static SurfaceMark include/exclude/depth、LiquidCube、Highlight fixture も両 GPU PNG 完全一致。Particle/Liquid の複数 viewport、色寿命全域、Liquid 時間変化と CastShadow の ROI、Studio Highlight の厳密 ROI は未確認。
- 2026-12-15 継続: LiquidCube の Studio Play fixture を 12→60 frames で両 GPU capture。viewport ROI の frame 差分は Vulkan 722 px、D3D12 755 px、上端プローブは画面上で1〜4 px移動し、波変形を確認。CastShadow on/off の元 fixture は Lighting がなく projection 無効だったため証拠に不採用。検証用コピーへ ShadowDistance=40 の Lighting を追加して Engine 再取得し、on/off で両 GPU 同一の 7,214 px差を確認。受影面プローブ `(500,330)` は on RGB `(61,11,4)`、off `(179,34,11)`、Liquid 外の隣接領域は同色。
- 2026-12-15 継続: Highlight の Studio UI automation capture を固定 `highlight-settings.yaml` で再取得。通常の Cube/Model/Sphere/Disabled/前景遮蔽 fixture と透明 BaseCube の on/off 全ケースで Vulkan/D3D12 PNG SHA256 完全一致。透明 highlight ROI は on でシアン 31,670 px、off 0 px、マゼンタ 0 px。以前の GPU 不一致は今回の条件で再現せず。分離 viewport の輪郭・複数 viewport は未確認。
- 2026-12-15 継続: 最終 Release `RecubinEngine` で `validate-post-effects.ps1` を再実行。組み込み6種、ZIndex 混在、TexCoord/gl_FragCoord 連続 Custom 方向、初回 compile error の行番号報告と素通しを Vulkan/D3D12 で通過。全体 `Post effect validation completed.`。MSL ソース生成・binding 監査は完了、Metal device 実機検証だけ後続工程。
- 現在の次の手: (1) `SdlBasicRenderer` の environment texture/prefilter allocation failure 経路を failure injection 可能な範囲で検証し、Studio/Engine で複数 viewport・DPI 差の残るシーン描画を継続。(2) Custom GLSL の毎フレーム readFile 負荷をアプリの FrameProfiler で計測し、必要性を実測で判断。MSL は Windows で生成/descriptor を検証済みだが Metal 実機は後続 macOS 工程。後続は画像プレビュー・入力、クリーン配布物、SDL GPU 既定化と旧描画経路撤去。
- 2026-12-15 継続: ソースレビューで shadow fade が cascadesValid 分岐内にあり、単一 shadow map 経路から漏れていたのを発見。旧 GLSL と同様に両経路へ fade を適用する共通位置に移動。Engine/Studio Release build 成功。Environment captures と shadow near/far/fade-zero/fade-wide/slope-self/slope-contact/split1/split2 の12ケースを Vulkan/D3D12 で再取得、全ケース PNG SHA256 完全一致。`git diff --check --ignore-submodules=all` 通過。
- 次のまとまった区切り: LiquidCube/Particle/SurfaceMark/Highlight の複数 viewport と時間・影・selection の Studio ROI、PostEffect shader I/O の実アプリ計測、Skybox allocation failure fallback。Windows で item1/2 の実装・検証を継続し、Metal hardware はmacOS工程で確認する。
## 2026-12-15 SDL GPU PostEffect poll interval / Skybox failure state

- FrameProfiler に一時 section を入れ、Studio の no-effect/Custom1/Custom2 を VSync off で各3回測定。毎フレーム stat+read の元実装は `refreshEffect` 平均が Custom1 0.252 ms/frame、Custom2 0.49 ms/frame。stat は1本あたり約0.12 ms/frame。計測用 FrameProfiler include/section は測定後に削除。
- `refreshEffect` の filesystem stat と本文比較を steady_clock の50 ms poll にまとめる。mtime の変更と本文差分の両方を各 poll で見るため、同じ timestamp の編集も最大50 ms遅延で検出できる。共有 file path の複数 PostEffect は EffectState を共有するため同じ poll を重ねない。VSync off 2400 frame の実アプリ profile では refresh CPU section が Custom1 約0.002 ms/frame、Custom2 約0.003 ms/frame。差は約100倍以上縮小した。最大値にはpoll/readの瞬間スパイクが含まれる。
- `validate-post-reload-same-stamp.ps1` を uninstrumented Engine で再実行し、Vulkan/D3D12 とも red→green→syntax error後に green成功版を保持、warning 1回。`validate-post-effects.ps1` も両 GPU で完走。Engine/Studio Windows Release build 成功。
- Skybox environment の失敗 signature が A で記録された後、別 signature B の更新が成功しても A の抑制が残り、後で A に戻ると再試行されない状態を source review で発見。成功した更新で古い failure signature を reset するよう変更。SDL GPU texture creation の deterministic failure injection は既存経路に無く、実際の allocation failure/fallback は未検証。memory exhaustion は用いない。
- 次: SDL allocation/prefilter failure を安全に検証する test seam の必要性と境界を設計し、複数 viewport の Particle/Liquid/SurfaceMark/Highlight を Studio で確認。item 1/2 の Windows 作業後、Studio preview/input、クリーン配布、SDL GPU 既定化/旧経路撤去へ移る。Metal hardware はmacOS工程。
## 2026-12-15 Studio 分離ビューポート

- `openSecondaryViewport` が `isOpen` を設定せず、生成直後の除去処理で分離パネルが破棄される問題を修正。保存レイアウトで使えるよう ImGui ID をポインタから単調増加 ID に変更し、Explorer の新規ビューポート操作を UI automation に登録。
- Windows xmake Release の Studio build 成功。アプリ内 UI automation の `capture` と `capture_window` で、Highlight、SurfaceMark、LiquidCube、ParticleEmitter のメインと分離 viewport を Vulkan/D3D12 で取得。Highlight の分離画像は両 GPU で SHA256 一致。SurfaceMark の分離画像で投影と遮蔽を確認。粒子と波は時間依存のため画像全体の一致は判定しない。
- 検証用レイアウトと画像は `build/sdl-gpu-validation/multi-*`。分離 window の capture にはメイン window の外へ配置したレイアウトを使用。異なる DPI・IME・相対マウス、画像プレビュー、起動と配布、既定化は未完。Skybox allocation failure は安全な注入点がなく実機失敗未検証。
- 次: Studio 画像プレビューの SDL texture 所有権と更新・解放を移行し、入力・配布工程へ進む。

## 2026-12-15 SDL GPU Studio プレビュー・起動・配布

- Content Browser と Properties の画像／Skybox 面を SDL GPU テクスチャで表示。更新・削除を検出し、使用終了フレームの送信後に解放する。
- Engine のネットワークと EditorTest を SDL GPU に接続し、Studio の LocalServer クライアントへ選択ドライバーを渡す。固定アスペクトの描画、GUI、入力座標を同じ矩形に合わせた。SDL の自己チェックは PNG と生 RGBA を保存する。
- Studio 配布とゲーム Packager は SDL3、glslang、DXC/DXIL、Luar と launcher を必須として検出。相対実行ファイルパスで DLL 探索が失敗する問題を修正。配布時の Custom GLSL 参照も検査する。
- Windows xmake Release の Recubin、RecubinEngine、RecubinTest、RecubinRuntime が成功。asset-path、runtime-launch-args、package-integrity の各回帰が成功。両 GPU で Studio 画像プレビューの差し替え／削除をアプリ内 capture で確認。クリーンな Studio 配布物を PATH 制限下で両 GPU 起動し capture。配布ゲームの GLSL 編集、構文エラー時の成功版維持、初回エラー時の素通しを両 GPU で確認。直接接続ホストと EditorTest クライアントも両 GPU で成功。
- 検証生成物は build/sdl-gpu-validation に保存。実際の Studio LocalServer 操作、異なる DPI、IME、相対マウス、ゲーム GUI と ProximityPrompt の実入力は未検証。単一モニターのため DPI 跨ぎは実機確認待ち。Skybox GPU allocation failure も未検証。
- 次: Studio／Engine の入力と表示範囲を確認し、残る SDL 経路の依存を整理する。SDL GPU の既定化、プレビュー引数・ビルドフラグ廃止、旧描画の撤去は未完。SDK は対象外、Metal 実機は macOS 後続工程。

## 2026-12-15 SDL GPU 既定化・旧描画撤去の中断点

- 作業ブランチは `codex/sdl-gpu`、worktree は `build/sdl-gpu-worktree`。元の master と生成 `.xmake` キャッシュは触らずに保管する。直前の検証済みコミットは `9e9d559`。
- SDL GPU を Windows の既定とする変更を進め、プレビュー用のビルドフラグと起動引数を廃止する変更、Runtime の SDL 描画・入力・GUI 経路、Studio の既定ドライバー選択を追加した。`RecubinRuntimeCheck` を追加したが、今回の差分全体のビルドと実行は未完了。
- 共通ゲーム GUI 描画を旧 Renderer から分離し、Studio viewport とロゴの旧 GL fallback、プリミティブの GL バッファ、Canvas の旧 GPU 所有を撤去した。SDL Canvas キャッシュに所有者確認を追加。SceneRuntime と呼び出し元の旧 GLFW 引数整理、旧 Renderer の撤去は未完了。
- SPIRV-Cross を独立サブモジュール `external/spirv-cross` に固定した。xmake の参照先を変更し、setup.lua の GLFW/GLEW/Sokol shader 準備削除を途中まで実施。setup.lua の変更により既存依存 manifest の SHA が一致しなくなるため、次回は正規の setup を実行して依存を再生成するか、検証中だけ setup.lua の変更を退避してから最後に再生成する。
- 現時点では旧 Renderer が削除済み primitive の GL symbol を参照しており、直近の統合ビルドは失敗。旧 Renderer、SceneRuntime、Studio/game_main、xmake の旧 GL リンクと submodule 整理が残る。中断時の変更を完成済みとして扱わない。
- 検証: 差分チェック `git diff --check --ignore-submodules=all` は通過。先行コミットまでの Windows Release、Vulkan/D3D12 capture、配布と PostEffect の結果は上記記録を参照。今回の SDL 既定化と撤去後のビルド・実機確認は未了。
- 再開手順: SceneRuntime の GLFW window 引数と呼び出し元を揃える。旧 Renderer 参照を取り除き、SDL のみの経路に統合する。xmake の GLFW/GLEW/Sokol 依存と対応サブモジュールを整理し、正規 setup 後に Windows xmake Release の Recubin、RecubinEngine、RecubinTest、RecubinRuntime と RuntimeCheck をビルド・確認する。その後 Vulkan/D3D12 の代表 capture、配布物の GLSL 再読み込みを再確認する。
- 残る実機事項: 異なる DPI のモニター間移動、IME、相対マウス、ゲーム GUI と ProximityPrompt の実入力、Skybox allocation failure。Metal 実機と macOS 起動は後続工程。SDK の仕様変更は対象外。

## 2026-12-15 SDL GPU シーン・ポスト処理・既定化の検証

- Studio と Engine の Windows 描画を SDL GPU に統一し、プレビュー用フラグ、旧 Renderer、GLFW、GLEW、Sokol と関連ビルド依存を撤去した。元の master と `.xmake` の生成差分は保持する。SDK は対象外。
- 太陽・月の深度付き描画、月相と光学効果、雲、Skybox 環境反射と既定空、照明、影、SurfaceMark、粒子、LiquidCube、Highlight を SDL 経路へ接続した。制約と物理デバッグ表示も共通描画へ移し、遮蔽にシーン深度を使用する。
- CRT、Posterization、Pixelize、Saturation、VHS、ChromaticAberration と Custom を ZIndex 順で合成する。GLSL の座標補正、同一タイムスタンプでの再読み込み、失敗時の成功版保持と初回素通しを維持する。組み込み MSL と実行時 SPIR-V からの MSL 変換を追加した。
- Windows xmake Release の Recubin、RecubinEngine、RecubinTest、RecubinRuntime、RecubinRuntimeCheck をビルド。Vulkan/D3D12 の Studio・Engine の代表シーン、天体、影、環境反射、SurfaceMark、Highlight、Liquid と制約のアプリ内 capture を確認した。静的な代表画像は GPU 間で一致し、時間依存の Liquid は画像全体が変化する。制約 fixture の両 GPU 出力も一致した。
- ポスト処理の全種類、混合順序と座標、同一時刻の再読み込み、エラー処理を両 GPU で検証した。クリーンな配布ゲームでも同梱 GLSL の更新と初回エラーを確認した。関連する targeted regression と RuntimeCheck は成功。検証ログと画像は `build/sdl-gpu-validation` および `build/sdl-gpu-build-final*.log` にある。
- 未検証事項は異なる DPI の実モニター間移動、IME、相対マウス、ゲーム GUI と ProximityPrompt の実入力、Skybox GPU allocation failure、Metal 実機と macOS 起動。入力の一部は自動化で確認済み。Metal の生成と binding は Windows 上で確認した。旧 Python ビルドは対象外。
- 次の作業は Studio の実入力と複数 DPI の確認、Skybox 失敗経路の安全な検証方法の検討、macOS/Metal 工程での実機確認。失敗時は対象 scene と GPU driver を記録する。

## 2026-12-15 項目3 Studio・入力の検証と ProximityPrompt フォント

- Content Browser と Properties の SDL GPU 画像プレビューは内容の SHA256 で更新を検出する。同一サイズ・更新時刻の差し替え、削除、復元を Vulkan/D3D12 の Studio capture で確認した。未使用テクスチャはフレーム送信後に解放する。
- Studio の起動時に Windows の per-monitor v2 DPI awareness を設定する。分離ウィンドウの単一 DPI と Studio Play の両 GPU capture を確認した。現在の端末はモニター1台のため異なる DPI 間の移動は未検証。
- 実入力用シーンと手順を tools/validation/sdl-input/ に追加した。床と SpawnLocation を設け、SurfaceGui と Prompt を配置する。ユーザーが Vulkan の実入力を確認し、Engine ログに ScreenGui と ProximityPrompt の発火を確認した。Studio の両 GPU では UI automation で ScreenGui と SurfaceGui の発火を確認した。自動化入力は SDL 実入力を保証しない。
- ProximityPrompt が既定の ImGui フォントを直接使用していた。GuiObject の共通フォント設定と SDL のフォント解決を使い、FontSize と選択フォントで文字幅を測るよう変更した。Studio の Default、DotGothic16、カスタム FontFile を両 GPU の capture で比較し、表示差分を確認した。GUI テキスト回帰で YAML、複製、旧 Font 参照も確認した。
- Windows xmake Release の Recubin、RecubinEngine、RecubinTest、RecubinRuntime、RecubinRuntimeCheck と --gui-text-layout-regression が成功。ログは build/sdl-gpu-item3-*、capture は build/sdl-gpu-validation/item3-* と preview-same-stamp-* に保存した。生成物はローカルに保持する。
- 残る実機確認は異なる DPI のモニター間移動、分離ウィンドウのリサイズ・最小化復帰・フォーカス、相対マウス、OS IME の変換と確定。実入力操作の自動実行許可が得られず、確認済みの範囲を上記に記録した。次回は複数 DPI の Windows 環境で README の手順を実施する。

## 2026-12-15 項目3 表示矩形と分離ウィンドウの追加検証

- レターボックスの黒帯から 3D 選択、Terrain、Weld、GUI 編集、ホバー、ピボットが開始される経路を修正した。描画と操作に共通の論理座標の矩形を使う。ドラッグ終了処理は矩形外でも継続する。
- Studio の Watcher 起動が作業ディレクトリや PATH の別バージョンを拾う問題を修正し、Studio 実行ファイルと同じ場所の Watcher を指定する。
- `--viewport-helper-regression` で矩形境界、負の画面原点、投影とピッキングの一致、2 倍の画素密度でのレイ一致を確認。Windows xmake Release の Studio、Engine、Test、Runtime、RuntimeCheck が成功。
- ユーザーの `imgui.ini` があるディレクトリを作業ディレクトリとして指定し、保存レイアウトのアプリ内 capture を両 GPU で確認した。`tools/validation/sdl-input/validate-studio.ps1` で分離ウィンドウを生成し、Vulkan/D3D12 の capture が成功。ログと画像は `build/sdl-gpu-validation/item3-studio` に保存される。
- 実モニター間の DPI 移動、OS IME の変換と確定、相対マウス、分離ウィンドウのリサイズ・最小化復帰・フォーカスは実機確認が残る。自動 capture と座標回帰はこれらの実操作を証明しない。次は複数 DPI の Windows 環境で README の手順を実施する。

## 2026-12-15 項目3 分離ウィンドウの SDL 操作検証

- Studio の UI automation に限定した SDL ライフサイクル検証を追加。分離ウィンドウのサイズ変更、最小化・復元と相対マウスモードの設定状態を確認し、元のサイズ・状態・モードへ戻す。通常起動では実行しない。
- Windows xmake Release の Studio ビルドと `tools/validation/sdl-input/validate-studio.ps1` が成功。Vulkan/D3D12 の両方で分離 capture と SDL 状態検証が通過した。ログは `build/sdl-gpu-validation/item3-studio` に保存。
- 両 GPU とも前面化後の SDL キーボードフォーカスは観測できなかった。相対マウスの設定状態は確認したが、実際のマウス移動、フォーカス移動、OS IME の変換・確定、異なる DPI の実モニター間移動は未確認。現在の端末はモニター1台。次は複数 DPI の Windows 環境で README の手順を実施する。

## 2026-12-15 項目3 分離画面の入力とシーン切り替え

- 分離カメラの右ドラッグ中に画面が折りたたまれた場合やフォーカスを失った場合に、マウス捕捉を解除する。破棄時も同じ終了処理を使う。
- シーン置換前に分離画面を閉じ、フォーカス管理の参照を解除する。分離画面が解放済み Workspace を参照する経路を除いた。
- Studio 検証でメニューの模擬クリックが時折失敗したため、検証時は通常の分離画面生成関数を直接呼ぶ。キャプチャ後に新規シーンを要求し、旧分離画面が消えることを両 GPU の UI 状態で確認する。
- Windows xmake Release の Studio/Test ビルド、`--user-input-controls-regression`、`--viewport-helper-regression`、`validate-studio.ps1` が成功。SDL フォーカス取得は両 GPU で観測できず、実際の相対マウス移動、OS IME 変換・確定、異なる DPI のモニター間移動は引き続き未確認。次は対応する実機操作で確認する。

## 2026-12-15 項目3 SDL 入力イベントの追加回帰

- `RecubinGpuSmoke` に反転ホイール、フォーカス喪失時の保留入力破棄、旧ウィンドウのイベント拒否を追加した。
- Windows xmake Release の `RecubinGpuSmoke` をビルドし、Vulkan/D3D12 の両方で通過。SDL イベントを直接渡す検査のため、OS フォーカス移動の実操作は未確認。残る実機確認は前項を参照。

## 2026-12-15 項目3 テキスト入力とショートカット

- テキスト編集中の Ctrl+N と Ctrl+O がシーン操作を起動する経路を抑止した。
- Studio UI automation で Console の入力欄を操作し、WantTextInput が有効な間は Ctrl+N で分離画面が閉じないことを両 GPU で確認。Release Studio ビルドと `validate-studio.ps1` が成功。
- ImGui 自動入力の検証であり、日本語 IME の OS 変換・確定は未確認。SDL のテキスト入力経路は ImGui SDL3 バックエンドを使用する。

## 2026-12-15 項目3 SDL テキスト入力の経路検証

- Studio の検証時に SDL_TEXT_INPUT をイベントキューへ渡し、SDL のイベント処理と ImGui を経て Console の入力欄に日本語 UTF-8 が届くことを確認した。通常起動では実行しない。
- Windows xmake Release の Studio、Engine、Test、Runtime ビルドが成功。`validate-studio.ps1` は Vulkan/D3D12 の両方で入力値とシーン操作の抑止を確認した。
- 合成イベントは OS IME の変換・候補表示・確定を検証しない。現端末はモニター1台。異なる DPI 間の移動、実フォーカス、相対マウス操作、OS IME は手動確認が必要。
## 2026-11-27 シーン単位アセット基準（未完了）

- Scene の `recubin.assetRoot`、シーン読み込み時の基準の適用、描画・スクリプト等の読み込み経路、AssetImporter/Exporter、Packager、Autosave/Play snapshot に対する途中実装を追加した。基準なしの旧シーンは従来の CWD 基準。
- 未完了: エディターの基準ディレクトリ指定と旧基準指定による修復は UI 非公開。名前を付けて保存時の確認付きアセットコピーは未実装。既存シーンの実修復は未実施。ユーザー指定の計画は未達。
- 既定 R6 Animation は新しい基準に標準ファイルがないと NotFound になり、組み込み歩行 Clip にフォールバックする。標準参照を文字列から推測せずに扱う設計が必要。アセット参照全種、Play snapshot の GUI 実動作、配布パッケージの新基準による実行も未検証。
- `xmake build RecubinTest`、`xmake build Recubin RecubinEngine` は途中段階で成功。`--asset-regression`、`--asset-path-regression`、`--scene-load-transaction-regression`、`--autosave-regression` は成功。ただし最後の変更を含む再ビルドと全対象テストの最終再確認が必要。
- `the_last.rcbn` の検証用コピーに assetRoot を設定して Engine self-check を実行し、草の画像4枚の読み込みを確認。元のシーンとアセットは変更していない。
- 次: 未公開の EditorManager 基準設定・修復コードを完全実装・検証し、別名保存のコピー／拒否／失敗時の参照と metadata の整合性を実装。標準 Animation の基準を設計し、全アセット種・UTF-8 パス・複数基準のキャッシュ・パッケージ・Play/Autosave を検証してから完了報告する。
- 最終再確認: Windows xmake で Recubin / RecubinEngine / RecubinTest をビルドし、asset、asset-path、scene-load-transaction、autosave の各回帰を再実行して成功。既知の APIENTRY 再定義警告あり。
- EditorManager File メニューへ `Set Asset Directory...` と `Repair Asset Paths...` を再接続。未保存シーンは先に保存し、同一ドライブ・相対化可能性・全依存の実在確認後にだけ基準と参照を更新する。既存の rebase は失敗時に全変更を適用しない。RecubinTest Release ビルド成功。
## 2026-11-27 シーン単位アセット基準の継続

- Scene の `recubin.assetRoot`、旧シーンの CWD 基準互換、読込・保存・自動保存・Play snapshot・Packager・`.rcaet`・画像/スクリプト等の参照解決を実装。Editor の File メニューに `Set Asset Directory...`、`Repair Asset Paths...`、`Save Scene As...` を追加。別名保存はコピー、元参照維持、キャンセルを選択できる。未解決参照は一覧表示し、コピー時の欠落や異内容の衝突は失敗を報告する。
- 組み込み R6 Walk は Source を明示して保存・再読込・clone する。旧移行で外部パスが明示される場合は維持。日本語パスの画像読み込み、Scene 名のタイトル、ようこそ画面の存在確認を修正。
- xmake で Recubin / RecubinEngine / RecubinTest をビルドし、asset、asset-path、scene-load-transaction、autosave、scene-asset-copy、animation-clip、gui-automation の各回帰が成功。`git diff --check` は CRLF 警告のみ。
- 非表示 Studio の検証用シーンでコピー・元参照維持・保存失敗時の復旧・異内容衝突を確認。コピー後に元画像を一時移動して再読込し、新しい画像から読み込むことを確認。日本語名保存後の終了と再起動、Play / Stop も成功。実際の `the_last.rcbn` は変更していない。
- 未検証: 基準設定／旧基準修復の OS フォルダ選択を含む実画面操作、macOS、実際の配布パッケージの起動。ランタイムの AssetGuard により、外部基準を使う場合は配布前のパッケージングが必要。GUI 操作の多様なシーンでの確認を継続する。
- 最終追加検証: 日本語フォルダへ Save As 後の画像読み込みと正常終了、日本語 Scene を最後に開いた状態での再起動、非表示 Studio の Play / Stop、保存失敗後の元参照での再保存を確認。Recubin / RecubinEngine / RecubinTest の最新 xmake ビルドと上記7回帰を再実行し成功。

## 2026-11-27 C++ Process SDK 再設計（未完了）

- Process Instance、DLL/Fiber 実行、基本 Instance API・Heartbeat、System 実行許可・同意、Play 前の dirty 保存確認、watchdog、配布依存収集、旧静的 SDK の archive/sdk-static 保存を途中実装した。
- 最重要の未完了: DLL が存在しない状態の自動ビルドは MSVC 環境抽出に失敗する。ProcessBuilder の cmd/vcvars 環境抽出と Unicode 環境を修正し、通常・日本語・%PATH%・& パスで DLL 不在から実ビルドし、Studio Play まで確認する。環境抽出は10秒タイムアウトで失敗する。
- --process-regression は既存 DLL fixture を用いており、自動ビルド成功の証拠にはならない。欠落 DLL の実ビルド検証へ修正する。Heartbeat と API の実運用、SDK の主要プロパティ・イベント全体、Play 前保存確認の GUI 分岐、実パッケージゲーム起動は未検証／一部未実装。spec.md・Process.md と実装の整合も最終確認が必要。
- Windows xmake で Recubin / RecubinEngine / RecubinTest ビルド成功。--process-regression と --process-packager-regression 成功、ただし前者の自動ビルド検証は上記の通り不十分。--system-extension-regression は watchdog 設定の対象項目が通ったが、default file system uses construction-time current directory が失敗。git diff --check --ignore-submodules は CRLF 警告のみ。
- 次: ProcessBuilder::msvcEnvironment で vcvars の stderr と exit code を正確に取得し引用・環境抽出を修正。新しい DLL 出力先でテストし、その後 Studio 配布 SDK と UI 操作・ゲーム配布を統合検証する。Process 実行基盤の未完成部分やユーザーの変更を削除しない。

## 2026-11-27 埋め込みLuau/Luarスクリプト対応

- `Script` / `LocalScript` / `ModuleScript` にScene内の`Embedded` / `EmbeddedSource`形式を追加。従来の外部`ContentPath`と旧`Properties.Source`のPath別名を維持し、埋め込みの作業パスはSceneへ出力しない。
- 新規スクリプトで埋め込み／外部参照を選択でき、既存Luau/Luarファイルを埋め込みとして取り込める。埋め込みScriptはストレージルートの`temp/embedded-scripts/`へ排他的な`__Recubin_<一意ID>.<拡張子>`作業ファイルを生成し、Code Editorから既定アプリで開ける。Code Editorの保存も競合確認後に同作業ファイルへ反映する。
- 手動Save / Save As / Autosave期限到来時 / 終了前に作業ファイルを同期。外部変更はEdit中に1秒間隔で検出してSceneをdirty化し、Autosave recovery/snapshotにも反映する。内部バッファとの外部編集競合、同期失敗、Scene保存失敗では保存／終了を止め、データと作業ファイルを保持する。Play開始前の同期は追加していない。「保存せず終了」は同期や一時ファイル削除を行わない。今回の作業ファイルはScene保存成功後の正常終了時のみ削除し、Sceneに保存されなかったファイルは残す。
- spec・Script / SceneLoader / CodeEditor / Autosave文書と`.gitignore`を更新。`--embedded-script-regression`で3クラスのScene round-trip、Temp名・上書き回避、外部同期、競合、欠落ファイル、Autosave前同期、保存後cleanupを確認。`--script-extension-regression`と`--autosave-regression`も成功。Windows xmake ReleaseのStudio / Test buildと`git diff --check`成功（既知のAPIENTRY・CRLF警告のみ）。
- 未検証: GUIでの新規作成・既存ファイル取り込み・既定エディター起動と終了分岐の実操作、macOS。次はStudioで一連のGUI操作と競合後の復旧を確認する。

## 2026-11-28 Process コンパイラ選択（未完了）

- サブエージェントの途中変更を引き継ぎ、Config::compilerPath の重複定義を修正。Process 入口ラッパーが通常の停止要求のみを捕捉し、他の例外を reportError に渡すよう変更。Play 前確認では Disabled Process をコンパイラ選択対象から除外し、prepare/start 失敗を手動ビルド案内付きポップアップへ表示する。
- Recubin / RecubinEngine / RecubinTest の Windows xmake ビルドは上記変更途中で成功。最終変更後の再検証が必要。
- DLL がない一時ディレクトリと実在の MSVC 14.52.37025 を指定した ProcessRuntimeProbe は失敗: vcvars の cmd 構文エラー、exitCode=1、INCLUDE/LIB 未取得。引数分割の試行後も失敗。自動ビルドは未完成。
- 未完了: Studio のコンパイラ再選択設定 UI、MSVC 環境の取得と初回ビルド、手動 DLL のビルド手順・ABI の実検証、例外境界とイベントの寿命レビュー、特殊パス、配布ゲーム、GUI 保存確認。生成ラッパーは stop/bindHost の存在をソース文字列検索で推測しており、誤検出するため正しい設計への変更が必要。
- 次: ProcessBuilder の cmd.exe 引数・引用を実プロセスで修正し、一時の新規 DLL をビルドするテストを追加。コンパイラ未選択・失敗の表示、手動ビルド後の再試行、DLL ABI を検証してから完成とする。

## 2026-11-28 型付き Process API（作業途中）

- ProcessInstanceBridge::setParent が拒否された親設定でも生成直後の所有を解除する不具合を修正。親設定後に実際の Parent を確認し、失敗時は所有を維持する。循環参照拒否後も有効で、正しい親へ追加できる回帰を追加。
- Windows xmake RecubinTest ビルド、--process-regression 成功。循環参照エラーログは意図した失敗検証。
- 未完了: InstanceRef<T>、Instance::New<T>()、Parent / Name プロパティ、Cube 値・イベント、DLL 境界と生存期間、自動ビルドと実 DLL 検証。次はホスト API の寿命を解決し型付き参照の設計と ABI を実装する。既存ユーザー変更は保持。

## 2026-11-28 C++ Process SDK 実装・検証

- 型付き `InstanceRef<T>`、`Instance::New<T>()`、`GetSelfProcess()` / `GetSystem()`、`Parent` / `Name` と各 Instance プロパティ、厳密クラス検索、Heartbeat / Touched / TouchEnded 接続を実装。C ABI の世代付き参照、プロパティ転送、イベント寿命管理、Process 停止時のコールバック解放を追加。
- `cl.exe` / `clang-cl.exe` / `g++.exe` / `gcc.exe` の選択と Settings からの変更、自動ビルド、失敗時の手動ビルド案内を実装。Process の実行拒否・SDK 欠落・パス不足・コンパイラ選択の案内を日英ローカライズ。C++ SDK、Process の説明、Scene 仕様も更新。
- Windows xmake Release の Recubin / RecubinEngine / RecubinTest / RecubinProcessWaitFixture / RecubinProcessRuntimeProbe ビルド成功。`RecubinTest.exe --process-regression` 成功。
- DLL がない新しい出力先から、MSVC 14.52.37025 で実ソースを自動ビルドし、SDK の Instance / event 処理と停止まで ProcessRuntimeProbe で確認。終了コード 0、生成 DLL 372224 bytes、`.exp` / `.lib` / `.pdb` sidecar なし。検証 DLL は削除済み。
- 確認中に古い Probe バイナリが廃止済み `task::StopRequested` を参照して失敗することを確認。ソース側には該当参照がなく、最新ソースから対象を再ビルド後に同じ自動ビルド検証が成功した。xmake は `C:\Program Files\xmake\xmake.exe` から実行。
- 未検証: clang-cl / GNU コンパイラの実環境ビルド、Studio GUI でのコンパイラ変更・dirty 保存確認・実画面エラー表示、配布ゲームの初回許可、macOS。次は GUI で Play 前保存・コンパイラ選択・エラー文言を確認し、必要なら各非 MSVC toolchain で DLL を手動検証する。
- 追加: 回帰 fixture を `scripts/ProcessWaitFixture.cpp` へ移動。`scripts/ProcessShowcase.cpp` に Workspace 上で12個のCubeを色変化・軌道移動させるデモを追加し、`RecubinProcessShowcase.dll` と回帰 fixture DLL を Windows xmake Release でビルド。

## 2026-11-28 Roblox スクリプトトランスパイラ実装

- `RobloxScriptTranspiler`（`app/include/Core/RobloxScriptTranspiler.hpp` / `app/src/Core/RobloxScriptTranspiler.cpp`）を新規実装。Luau の AST パーサー（`Luau::Parser::parse`）で構文解析し、`AstVisitor` で該当ノードの `Location` を収集、スパン置換する方式。コメント・文字列リテラル内を誤置換しない。
- 変換対象 API:
  - `Instance.new("Part")` → `Instance.new("Cube")` 等（`instanceClassMap` テーブル: Part/MeshPart/UnionOperation/IntersectOperation/CornerWedgePart→Cube、WedgePart→Wedge、TrussPart→Truss、VehicleSeat→Seat、RemoteEvent/BindableEvent→Event）
  - `:FindFirstChild(...)` → `:FindChild(...)`、`:WaitForChild(...)` → `:WaitChild(...)`
  - `Color3.new(...)` → `Color4.new(...)`、`Color3.fromRGB(...)` → `Color4.fromRGBA(...)`
  - `game.Workspace` → `workspace`、`game.Lighting` → `workspace:FindChild("Lighting")`
  - `game:GetService("Workspace")` → `workspace`、`"RunService"` → `System`、`"Lighting"` → `workspace:FindChild("Lighting")`、`"Chat"` → `ChatService`
  - 未対応 API はサイレントではなく `Result::warnings` に記録する
  - 引用符スタイル（`'` / `"`）はソース位置の先頭文字を参照して保持する
- `RbxlxConverter::mapScriptAs` を変更: `Script` / `LocalScript` / `ModuleScript` のソースをトランスパイルし、外部 `_scripts/*.luau` ファイルへの書き出しをやめて `Embedded: true` / `EmbeddedSource` として埋め込み出力するよう変更。`ctx.scriptDir` / `ctx.scriptIndex` フィールドは不要になり除去。
- `xmake.lua` の `include_dirs` に `external/luau/Ast/include` / `external/luau/Common/include` を追加。
- `--rbxlx-convert-regression` にトランスパイラ単体テスト（コメント・文字列非破壊、各変換、警告）と埋め込み変換の統合テスト（`HelloScript` が `Embedded=true`・`Path` 空・ソース変換済みでロードされる）を追加。
- Windows xmake Release RecubinCore / RecubinTest ビルド成功。`--rbxlx-convert-regression` 全 PASS（failures=0）。`--embedded-script-regression` も全 PASS。`git diff --check` 警告のみ（CRLF）。
- 未検証: LocalScript / ModuleScript の埋め込みが実 GUI で正常に動くか、変換後スクリプトの実行動作。
- 次: 実際の Roblox プロジェクトを変換してスクリプトの挙動を確認し、必要なら変換対象 API を追加する。

## 2026-11-28 RCBN シリアライズ順の決定性

- `codex/deterministic-rcbn-serialization` の変更を `e4d27c1` として確定し、`master` に `11b3c73` でマージ。
- `RbxlxConverter.cpp` の競合では既存の埋め込みスクリプト出力を保持し、ordered children の出力を統合。
- Windows xmake Release の `RecubinTest` ビルド成功。`--deterministic-rcbn-serialization-regression` 全 PASS（failures=0）。マージ差分の `git diff --check` 成功。
- 未完了: なし。既存の RobloxScriptTranspiler 変更を含む `750bc5a` は保持。

## 2026-11-28 欠落アセットの Explorer ハイライト

- `codex/missing-asset-highlights` の6ファイルを `959b0d1` として確定し、`master` にマージ。SceneLoader の deterministic ordering 変更とも競合なく統合。
- Instance ごとに明示修復ラベルと AssetDependencies の欠損／種別不一致状態を保持し、Explorer の該当行を黄色で表示する。
- Windows xmake Release `RecubinTest` build 成功。`--asset-repair-highlight-regression` 全 PASS（failures=0）。欠落・誤種別 fixture に伴う Script 読込警告あり。
- 未検証: Studio の Explorer 実画面でハイライト表示と、正常・空任意参照が非強調であること。次: ユーザーが Studio で表示を確認する。

## 2026-11-28 Explorer ハイライトの描画修正

- 原因: `SceneHierarchyPanel::drawNode` は Header 色を push していたが、通常の TreeNode は hover または Selected 時だけ背景を描画する。修復対象へ `ImGuiTreeNodeFlags_Framed` を付け、非 hover 時も黄色フレームを表示するよう修正。
- `doc/Editor/SceneHierarchyPanel.md` に常時背景表示を記録。`Recubin` / `RecubinTest` の Windows xmake Release ビルドと `--asset-repair-highlight-regression` 成功。`git diff --check` 成功。
- 未検証: Studio 実画面で黄色フレームが見えること。次: 修復対象、正常参照、空任意参照を Explorer で確認。

## 2026-11-28 Roblox インポート警告のハイライト

- `_rbxPlace1.rcbn` には `AssetRepairRequired` がなく、RBX asset URL を落とした後の `ContentPath` も空。SceneLoader の動的依存検査ではこの情報を復元できず、空パスを欠損扱いしない仕様のため警告・強調の対象にならなかった。提供シーンは変更していない。
- RBXLX 変換で Roblox アセット欠落・未対応 Script API・損失変換を行った出力 Instance に `AssetRepairRequired` を記録。完全に破棄した子がある場合は最寄りの残存親へ記録。SceneLoader は動的な欠落／種別不一致を Instance 名と参照パス付きで警告する。
- tie-break で `YAML::Node` の浅いコピーをソートしていたため元プロパティ値が壊れる問題も修正。プロパティキーだけをソートし値は元 map から読む。
- Windows xmake Release の `Recubin` / `RecubinTest` ビルド成功。`--rbxlx-convert-regression` と `--asset-repair-highlight-regression` が全 PASS。`git diff --check` 成功。
- 未検証: Studio での実表示。古い `.rcbn` に欠落情報は残っていないため、次は元 `.rbxlx` を再インポートして修復対象の黄色表示を確認する。

## 2026-11-28 Roblox 欠損理由の表示

- `AssetRepairWarnings` をScene nodeに保存し、Explorerの黄色行をhoverした際に警告詳細をtooltip表示するよう変更。SceneLoaderで検出する動的欠損参照もtooltipに表示するが、実行時のみ保持しScene YAMLには保存しない。
- Roblox `Texture` / `Decal` の空Textureを警告・修復対象とし、利用不能なRoblox asset、Script API変換警告、損失変換を理由付きで保持。変換時に子を破棄した場合はplaceholderを生成せず、最寄りの残存親の詳細へ元ClassNameとNameを記録する。
- `--rbxlx-convert-regression` と `--asset-repair-highlight-regression` 成功。Windows xmake Release `RecubinTest` build成功。
- 未検証: Studioで再インポート後のtooltipと黄色表示。次: 元RBXLXを再インポートし、黄色のTexture/Decalと親行をhoverして詳細を確認する。

## 2026-11-28 Explorer 警告の祖先伝搬

- Explorer描画前にInstance階層を走査し、修復対象を含む祖先行も警告表示するよう変更。直接対象より淡い背景にし、子孫に問題がある行はクラスアイコンより前に警告三角形を表示する。
- `SceneHierarchyPanel` と `IconsDef.hpp` を変更し、SceneHierarchyPanel文書とspecへ表示仕様を追記。
- 未検証: ビルドおよびStudio実画面の確認。次: Windows xmakeでStudioをビルドし、直接対象・親・祖先それぞれの表示濃度とマーカー位置を確認する。

## 2026-11-28 長い警告の閲覧ダイアログ

- 警告が3件超または本文が長い場合、Explorer tooltipを右クリックメニューへの案内に切り替える。警告行・警告子孫を含む祖先行のコンテキストメニューから詳細を開ける。
- 警告ごとに対象クラス・名前・パスを付けたスクロール可能なモーダルを追加し、OKで閉じる。日本語・英語のメニューとダイアログ文言をLocalizationへ追加。
- 未検証: ビルドおよびStudio実画面。次: 長文警告の行と祖先を右クリックし、案内、スクロール、OKでの終了を確認する。

## 2026-11-28 警告の確認解除と参照修復

- 右クリックメニューからノード以下の変換警告を確認済みにし、保存済みの修復ラベル／理由をクリア可能にした。動的な欠損ファイル参照はこの操作で消さず、無効な参照をプロパティから有効な参照へ変更するとPropertyRegistryがそのInstanceの依存を再検査して解除する。
- PropertyRegistryのEditor/Luau共通setter後にAssetDependenciesを再評価し、以前と同じ無効参照の警告を重複ログしない。日本語・英語のメニュー文言とspec/docを更新。
- 未検証: ビルド、回帰テスト、Studio上での確認。次: 変換警告を右クリックで確認解除し、別途欠落ファイルの参照を有効なファイルへ変更して対象行と祖先の表示が消えることを確認する。

## 2026-11-28 Recovery後のWelcomeパネル

- 原因: 起動時にWelcomeパネルを開き、Recovery要求をキューに入れる経路だけが通常のScene load requestと異なり、成功後にWelcomeを閉じていなかった。
- `StudioApplication::loadPendingScene` でSceneのinstall成功後にWelcomeパネルを閉じるよう修正。Recoveryが失敗した場合はパネル状態を変更しない。
- 未検証: ビルドと異常終了復旧の実画面確認。次: RecoveryダイアログからRecoverし、復旧Scene表示後にWelcomeパネルが閉じることを確認する。

## 2026-11-28 ネットワーク CI/CD 一時停止

- .github/workflows/network.yml を .github/workflows/network.yml.disabled へ変更し、GitHub Actions の自動検出対象から外した。必要なら拡張子を .yml に戻して再開できる。
- 停止対象は rendezvous server の unittest、Windows/macOS Network Probe のビルド・loopback テスト・artifact package、v* tag時の GitHub Release への ZIP upload。
- 未実施: 実行中 workflow のキャンセル確認（GitHub 接続なし）。

## 2026-11-28 xmake Studio Release リソース配置

- 原因: `Recubin` は Release 出力ディレクトリを作業ディレクトリとして起動するが、xmake のビルド後処理は `luar_compiler.dll` しか配置せず、Studioパッケージに含める `shaders/*.glsl`、`assets/fonts`、`assets/image/rcbnstudio.png` が欠けていた。
- `Recubin` ターゲットだけに必要なシェーダー、フォント階層、Studioロゴのコピーを追加。必須ファイルが見つからない場合はビルド後処理を失敗させ、欠落をログに明示する。
- 実機の `xmake run Recubin` でStudioリソース配置callback内の `os.mkdir` が nil として失敗した報告を受け、Studioリソース配置を `after_buildcmd` の `batchcmds:mkdir` / `batchcmds:cp` に移した。続いて `os.cp` も nil と報告されたため、xmakeのbatch command APIを使う専用ruleへ置換。既存の生成シェーダーとDLL配置処理は従来のscript APIのまま維持。run directoryの変数は `$(builddir)` に更新。
- `RecubinEngine` / `RecubinTest` の配置処理は変更していない。Release build と実機起動は未実施。
- 次: `xmake build Recubin` 後、Release出力に3種のリソースが存在し、`xmake run Recubin` でロゴと日本語フォントが読み込まれることを確認する。

## 2026-11-28 Repair Asset Paths の旧ルート解決

- 原因: 修復は選択フォルダを旧基準として参照文字列をそのまま解決していたため、プロジェクトルートを選んで `scripts/...` を直す場合と、`assets`ルートを選んで `assets/image/...` を直す場合を同時に扱えなかった。修復関数は未解決参照も表示していなかった。
- `AssetPath::resolveForRepair` を追加し、選択ルート直下、`assets/`を除いた配置、または`assets/`を補う配置を順に照合。未解決ファイルは保持して一覧表示する。
- スクリーンショットの保存ログはRelease CWDに`assets/scenes`がなく、Scene snapshotの一時ファイルを作れない状態を示す。xmake Studioリソースruleで同ディレクトリを生成する。
- 構文検査・回帰実行・実機表示は未実施。
- 次: Windows xmake Releaseで`Recubin`を再ビルドし、両方のフォルダ選択形態でテクスチャ／Script参照が修復され、欠損Scriptだけが未解決一覧へ出ること、およびPlay snapshot書込が成功することを確認する。

## 2026-11-28 AppImage IconPath の画像Picker

- 調査: ファイルを参照する編集可能な文字列プロパティの登録を確認。AppImage.IconPathだけ`.filePath()`がなく通常の文字列欄になっていた。Texture/Decal/SurfaceMark、GUI画像、Animation、Sound、Script、PostEffect、MeshCube、Process、WeatherおよびPhysicalFileInstance群にはPicker設定がある。FontFileやMaterialはInstance参照として別のPickerを使う。Skyboxの6面パスはYAML専用データで、編集可能なDecal.Texture側に画像Pickerがある。
- `AppImage.IconPath`へ画像ファイルPickerを設定し、`omitEmpty()`の保存動作を維持。AppImageの仕様文書にも反映。
- 未検証: Studioでボタン表示および選択後の保存・再読込。次: AppImageを選択し、IconPathの参照ボタンから画像を選んで保存・再読込する。

## 2026-11-28 Sceneアセット参照の絶対パス保存

- 原因調査: Scene YAMLは`ContentPath`、`Texture`、`SkyboxPaths`、`DataPath`等の参照をそのまま保存し、相対参照はasset base directoryに依存していた。`assetRoot`も相対形式のみを許可していた。
- `AssetPath.hpp`に`RCBN_STORE_ABSOLUTE_ASSET_PATHS`（既定1）を追加。Scene YAMLの出力後、AssetDependenciesの依存キー集合を使って既存の相対参照を現在のasset base directoryから解決し、絶対パスへ書き換える。`assetRoot`も絶対パスで出力し、読み込み時に許可する。
- 相対パスの既存シリアライズとassetRoot検証は条件付きで維持。マクロを0にすると従来形式へ戻る。spec、SceneLoader、EditorManager文書を更新。
- 未検証: 構文検査、回帰テスト、Studio実画面。次: Releaseで相対参照を含むSceneを保存し、依存参照とassetRootが絶対パスになり、再起動後も解決することを確認する。

## 2026-11-28 xmake Release のProcess SDK配置

- 原因: Studioは実行ファイル隣の`sdk/include`を優先し、ソース側は`current_path()/app/include`を探す。xmakeはReleaseディレクトリでStudioを起動するのにProcess SDKヘッダーを配置していなかったため、両方の探索先が不成立だった。
- `recubin.studio_runtime_assets`でProcess SDK公開ヘッダーと依存するMath/Color/Loggerヘッダーを`Release/sdk/include`へコピーし、ソースヘッダー欠落はビルド後処理で明示的に失敗させる。
- `C:\Program Files\xmake\xmake.exe build Recubin` 成功。Release出力の`sdk/include`に公開SDK 3ヘッダーとMath/Color/Loggerの依存6ヘッダーが配置されたことを確認。`git diff --check`成功。
- 未検証: Process付きSceneのTest Play。次: xmakeでStudioを起動し、該当SceneのPlayでProcess SDKヘッダー検出とDLLビルドへ進むことを確認する。

## 2026-11-28 絶対パス暫定モードのFileメニュー

- `RCBN_STORE_ABSOLUTE_ASSET_PATHS`有効時、Fileメニューの英語表記`Set Asset Directory...`と`Repair Asset Paths...`を非表示にする。マクロを0にした相対パスモードでは従来どおり表示する。
- specとEditorManager文書を更新。
- `C:\Program Files\xmake\xmake.exe build Recubin`成功。`git diff --check`成功。
- 未検証: Studio実画面でのメニュー表示。次: Releaseを起動し、2項目が消え、Restore Default R6 Animationsなど隣接項目の表示・有効状態が変わらないことを確認する。

## 2026-11-28 Save Scene As のローカライズ

- Fileメニューにハードコードされていた`Save Scene As...`をLocalizationへ移し、日本語を「シーンを別名で保存...」、英語を従来どおり`Save Scene As...`にした。
- `LocKey`とテーブルの宣言順を対応させ、EditorManagerから新しいキーを使う。
- `C:\Program Files\xmake\xmake.exe build Recubin`成功。`git diff --check`成功。
- 未検証: Studio実画面。次: 日本語／英語を切り替え、Fileメニューの表示を確認する。

## 2026-11-28 Roblox Script 変換範囲の整理

- Roblox runtime機能をLuauEngine / Instance / BaseCubeへ追加した差分を取り消し、変更範囲をRBXLX Luau AST変換器へ限定。
- 既存対応のない`Players`サービス、`FindFirstChildOfClass`、`FindFirstChildWhichIsA`、`GetDescendants`、`DescendantAdded`、Attributes、`tick()`は元ソースを保ち、変換警告を出す方針に変更。`Players`を偽のグローバルへ変換しない。
- `IsA("BasePart")`のみ、既存型に対応する`IsA("BaseCube")`へ変換。コメントや文字列を誤置換しないAST編集は維持。
- 変換回帰テストを未対応APIの保持と警告確認へ変更。`Players`、クラス検索、子孫API、Attributes、`TakeDamage`、`tick()`を確認。
- Windows `C:\Program Files\xmake\xmake.exe build RecubinTest`成功。`build/Release/RecubinTest.exe --rbxlx-convert-regression`成功。`git diff --check`成功。ビルドに既存の`APIENTRY`再定義warningあり。
- 対象差分を再読し、LuauEngine / Instance / Vector3 / BaseCubeのランタイム変更が残っていないことを確認。
- 未完了: この差分では未対応Roblox APIの実行機能は提供せず、変換警告に留めている。提示Obbyの全動作を実行するには、ランタイム互換レイヤーの追加設計と別範囲の実装が必要。次: ランタイム対応を独立した互換レイヤーとして切り出す設計を確定する。

## 2026-11-28 Crash RecoveryのDiscard後にWelcomeを維持

- 原因: Discardは通常のFormal/New pending loadを作り、`loadPendingScene`の成功後処理が全てのScene切替でWelcomeを閉じていた。
- `PendingSceneRequest::preserveWelcome`を追加し、Discard時にだけ有効化。Recovery復元と通常のScene読込は成功後にWelcomeを閉じ、Discardは元の正式Sceneまたは空の新規Sceneを開いたままWelcomeを維持する。
- specとEditorManager文書へ復元・破棄それぞれの状態を記録。
- `C:\Program Files\xmake\xmake.exe build Recubin`成功。`git diff --check`成功。
- 未検証: Studio実画面。次: RecoveryダイアログでRecover時にWelcomeが閉じ、Discard時には正式Scene／新規Scene表示後もWelcomeが残ることを確認する。
## 2026-11-28 Camera Instance 導入

- `Camera : Spatial`を追加。視点設定、Workspace参照、親階層非依存のワールドCFrameを実装し、User直下の既定Camera、Luau/Properties/SceneLoaderへ接続。
- User旧形式プロパティを旧Sceneロード時に既定Cameraへ移行。SceneRuntimeのStage/CommitでCameraを保持しWorkspace参照を再結合。
- Primary ViewportをCharacter/Program CameraとFreeCameraで切り替え、Ctrl+FのCamera選択で姿勢・WorkspaceをFreeCameraへコピー。参照欠落時は青背景の“No Signal”と状態変化時ログを表示し、編集入力を停止。
- spec、User、Spatial、Workspace文書を更新。
- Windows xmake Release `Recubin` build成功。最初のビルドでCameraのconst参照解決に失敗したため、読み取り専用のルート取得を修正後、再ビルド成功。`git diff --check`実行（SceneLoaderのCRLF警告のみ）。
- 未検証: Camera専用回帰なし。Studio実画面でCtrl+F、Free/Character切替、No Signal、複数Workspaceの描画を確認する。次: Studioでこれらの手動確認を行う。

## 2026-11-28 Camera追加後の起動クラッシュ修正

- 原因: `User`コンストラクタ中に`addChild(Camera)`を呼び、`Instance::setParent()`が未初期化の`shared_from_this()`を使っていた。Userを`make_shared`で構築中に例外が発生し、プロセスが`-1073740791` (0xC0000409)で終了していた。
- コンストラクタからCameraのツリー接続を外し、構築後の`initializeInventory()`で接続。SceneRuntime CommitではシーンにCamera子がない場合にlive既定CameraをUserへ接続する。
- Windows xmake Release `Recubin` build成功。`xmake run Recubin`でEditor初期化・終了まで進み、終了コード0。`git diff --check`は最終確認予定。
- 未確認: Studioの通常GUIをユーザー環境で表示し続けられること。次: ユーザーが再度`xmake run Recubin`を実行して確認。

- 追加調査: scene reload後にもViewportPanelが`m_freeWorkspace`とWorkspaceを生ポインタで保持し、SceneRuntimeが旧Workspaceを解放した後にPrimary/Secondary Viewportから参照し得る。SceneのWorkspace変更時に全Viewportの自由カメラ状態を破棄し、新Scene Workspaceへ付け替えるよう修正。
- Windows xmake Release `Recubin` build成功、`git diff --check`成功（CRLF警告のみ）。ユーザーの再現Scene `_rbxPlace1.rcbn` は作業環境にはなく同じscene reload経路の実画面再現は未確認。次: ユーザーが問題のSceneを再読込し、起動・scene replace後もViewportが動作するか確認。

## 2026-11-28 FreeCameraの右ドラッグ回転修正

- 原因: Studioの`User::processCameraRotation()`がViewportのFreeCamera入力より先に同じマウス捕捉カーソルを毎フレームアンカーへ戻し、Viewportが受け取る差分を0にしていた。
- `m_externalDragActive`中はUser側カメラ回転を抑制し、外部Viewportの捕捉状態を維持。ViewportのFreeCameraがカーソル差分を単独で処理する。
- Windows xmake Release `Recubin` build成功。`git diff --check`成功（CRLF警告のみ）。未確認: Studio実画面での右ドラッグ。

## 2026-11-28 Camera入力と描画の二重管理修正

- 原因: Userの旧姿勢からCameraへ書き戻す一方、Primary Viewportは別の位置・Yaw/PitchとWorkspaceキャッシュを使用していた。Characterの移動基底もCamera編集値を読んでいなかった。Camera.WorkspaceのLuau公開も文字列だった。
- Userに内部FreeCameraとgetActiveCameraを追加し、入力前にactive Cameraから姿勢・基底を取得、入力後も同じCameraだけ更新。Programは姿勢を上書きしない。Primary描画もactive CameraとそのWorkspaceを使用し、独立入力はSecondaryだけに限定。
- Free中は既定Cameraを更新しない。内部CameraはLuauのUser.FreeCameraで参照可能。Camera.WorkspaceはWorkspace/nilを受け、nilでweak参照と保存パスを両方クリア。Scene Commit後にFreeCameraを新Sceneへ同期。
- レビュー時に委譲差分がコンストラクタ内addChildを再導入していたため除去し、構築後の既存接続を維持。
- Windows xmake Release Recubin/RecubinTest build成功。--active-camera-regressionは7チェックPASS、--free-camera-stop-regressionもPASS。git diff --check成功（CRLF警告のみ）。
- 未検証: Studio実画面のマウス操作、No Signalの画面表示、Luau実スクリプトからのnil代入。次: 対象画面で操作確認し、問題が残る場合はNo Signalログのactive Camera名とWorkspacePathを確認する。
## 2026-11-28 Camera右クリック視点移動と錐台表示

- Cameraの視点コピーをExplorerのCamera専用右クリックメニュー「このカメラの視点へ移動」へ移動。Ctrl+Fは全InstanceでExplorer Revealに戻し、Ctrl押下中は通常FのSpatialフォーカスを実行しない。
- PrimaryはFreeへ切り替えてから選択Cameraをコピーし、Secondaryは独立視点へコピー。User.Camera参照は変更しない。日英ローカライズを追加。
- Rendering Debugにシーン全体のCamera錐台表示を追加。参照Workspaceと表示Workspaceが一致したCameraを、水色の短い錐台（near .25 / far 4）、光軸、上方向で表示。FOV45度とViewport aspectを使用。User配下や他Workspace階層下のCameraも参照先で判定する。
- Windows xmake Release Recubin build成功。レビューでWorkspaceポインタの誤ったaddress取得とラインシェーダー再設定漏れを修正。仕様/Explorer/Renderer文書を更新。
- 未検証: Studio実画面のメニュー・錐台表示。次: Rendering DebugをONにし、異なるWorkspace参照を持つCameraの描画先、回転、メニューによるPrimary/Secondary視点移動を確認。
## 2026-11-28 制約なしCubeのフリング調査

- test_scene.yamlのCharacterをspawnし、同Workspaceの隔離床上に制約なし1kg Cubeを置いて通常歩行させる`--character-cube-fling-probe`を追加。Studioと同じPhysics→User入力→Humanoid更新順で360tick実行。
- 再現: root最大16.0341 studs/s、Cube最大73.5628 studs/s、角速度48.5611 rad/s。tick142で速度が[0.813715,18.0492,17.5049]→[1.18611,16.1891,-71.7495]へ変化（dv89.2745）。記録された接触開始は床のみ。
- opt-in `RCBN_TRACE_FLING=1`でbefore-solver / after-solver / after-maintainの速度・位置急変と、動的足場へのpoint forceを記録。tick142でHumanoid hover反作用が1kg Cubeへ[-263.856,-7770.3,-8758.79] kg*stud/s^2、Cube端付近の一点へ適用され、そのステップのafter-solverで急変。Humanoid::updateGroundHoverの集約力反作用経路が修正候補。時間倍率だけの問題ではない。
- YawForceを試験内だけで除去してもCube最大47.2324 studs/s、root34.9867となったため、Yaw補正だけを原因と断定しない。
- 診断用コードのみ追加、物理パラメータ・計算挙動・Sceneデータは変更していない。Recubin/RecubinTestのWindows xmake Release build実施、probe実行成功。SoundはheadlessでAudioService未初期化のためskip警告あり。
- 未完了: 動的足場に対するhover反作用の安定な連成設計と修正。ユーザーの実画面ログとの照合。次: 同一probeで反作用と接触解決の整合を修正し、Cube速度とCharacter移動の回帰を比較する。診断ログは原因修正と検証完了後に削除する。
## 2026-11-28 動的足場hover反作用のフリング修正

- Humanoid::updateGroundHoverが固定床前提の全Character質量×加速度を軽い足場の端へ返していた問題を修正。支持点の並進・回転逆有効質量とCharacterの重複しないnative body質量を使い、連成有効質量で支持力・接線力を求める。反力自体は同じ支持点へ返し、速度clampや軽い物体の除外は追加していない。
- Physics/IPhysicsBackend/Box3DへgetPointInverseMassを追加。native COMと慣性、meter変換を使用。静的/kinematic支持は逆有効質量0で固定床応答を維持。無効な必須状態はログを出す。native接触でhover加速度0になる正常系はgroundedを維持する。
- 同一test_scene由来CharacterのCube接触probeで最大Cube速度73.5628→8.52525 studs/s、最大角速度48.5611→18.5628 rad/s。root最大24.4045 studs/s。probeに接触後速度、有限性、tick数、有効質量のCOM/端/Anchored検査を追加し全PASS。
- --moving-platform-regression、--character-hover-regressionとも全PASS。Windows xmake Release Recubin/RecubinTest build成功。git diff --check成功（CRLF警告のみ）。再現後の一時FlingTrace/FlingSupportログとRCBN_TRACE_FLING処理は削除済み。
- Humanoid文書とspec更新。ユーザーのSceneデータは変更していない。未検証: Studio実画面での接触・ロープの体感確認。次: ユーザーのtest_sceneテストプレイで改善を確認する。
## 2026-11-28 a10b9f2導入の相対歩行力と支持荷重の分離

- 指定コミットa10b9f2を確認。水平速度指定から支持点速度を含む力ベース歩行への切替、接線力と動的支持点への反力を導入した変更だった。現在ソースにもその経路が残る。
- 前回の補正は重力支持まで有効質量で縮小していた。追加検査で単独Cube時にRoot高さ1.17515・2秒の直進距離5.09886、隣接Cube時に高さ1.82869・直進5.08186と沈み込み/停滞を再現（速度上限だけの既存probeでは検出できなかった）。
- Humanoid::updateGroundHoverで重力支持を分離して維持し、有効質量は法線方向の高さPD補正と接線方向の相対速度補正に個別適用するよう修正。指定コミットの動く床・慣性機能は維持。速度clampや物体除外は追加しない。
- 修正後: 単独Cube最大15.3285 studs/s、Root最低高さ2.95971、直進29.3495。隣接Cube最大0.66955、Root最低2.97233、直進29.1875。両ケースTorso up.y最低1。両方で動的支持をshape castで確認し、支持高さ/姿勢/通過もassertする回帰へ拡張。
- --character-cube-fling-probe、--character-cube-gap-regression、--character-hover-regression、--moving-platform-regression全PASS。Windows xmake Release Recubin/RecubinTest build成功。spec/Humanoid文書を修正。headless probeのSound未初期化skipは既知。
- 未検証: ユーザー画像と完全に同じ位置・形状でのStudio GUI操作。次: test_sceneのテストプレイでCube間の歩行とフリングを実画面確認。
## 2026-11-28 Character慣性制御をベータ機能へ隔離

- ユーザー指示によりa10b9f2のCharacter相対慣性/反作用制御と、その後の有効質量補正を`RCBN_BETA_CHARACTER_INERTIA`で囲んだ。`app/include/Instances/Humanoid.hpp`で既定0、コンパイル時に上書き可能。ベータの再設計・リグ変更は行わず停止扱い。
- 通常側は導入前のRoot水平速度指定、world Y速度を使う鉛直hover、JumpPower、Free/Program・focus loss時の全身XZ/角速度停止（Y保持）を使用。動的支持点への反力、床速度由来の慣性/空中補正、有効質量補正は実行しない。既存の高速落下ragdoll判定は維持。
- ベータ側の元コードと一般のkinematic target/物理問い合わせAPIは保持。Camera、Sceneデータ、一般物理制約はこの切替の変更対象外。
- 回帰を通常/ベータの期待動作で分岐し、moving-platform回帰の登録はベータ時のみ。停止の瞬間の速度は物理step前に検査し、その後の接触による微小速度とは区別する。
- Windows xmake Release Recubin/RecubinTest build成功。既定OFFで--character-hover-regression、--free-camera-stop-regression、--character-cube-fling-probe、--character-cube-gap-regression全PASS。通常側のCube最大速度0.00784251 studs/s、Root最低高さ2.97538、2秒直進29.3964。停止後drift0.000778273。
- spec、Humanoid、Physics文書へ既定OFFと対象機能を記録。未検証: ベータONでの再ビルド/実行、ユーザー実画面。次: 通常ビルドで操作確認。ベータ機能を再開する場合のみ別途設計・検証する。

## 2026-11-28 編集開始時のFreeCamera選択

- 起動時に設定したFreeがSceneRuntimeの保存ControlMode復元で上書きされ、編集開始時にもCharacter/Programが残る経路を確認。StudioApplication::installSceneで編集用の読込完了時にFreeへ切り替える。毎フレームの強制設定はしない。Sceneデータは変更していない。
- active-camera回帰にCharacter未生成・編集入力での右ドラッグ回転、捕捉/解放、翌フレームの姿勢維持を追加し11チェックPASS。Windows xmake Release Recubin/RecubinTest build成功。MSVC/Windows依存のためGCC構文検査は省略。
- ソースレビュー済み。未検証: Studio実画面での右ドラッグとフォーカス。保存modeの上書きは確認したが、ユーザーの回転不能の全原因とは断定していない。次: 起動直後のPrimary Viewportで右ドラッグを確認し、残る場合は実入力・focus・active Camera姿勢を同フレームで観測する。

## 2026-12-15 SDL GPU と master の P0 統合（レビュー用）

- 作業先は codex/sdl-gpu-integration。9156e56 から P1 のみを 864fd9d に分離し、98384da を統合した。master の未保存ファイル、入力検証シーンのフォント変更、SDK は変更しない。master へのマージ・push は未実施。
- P1 は黒帯内の論理座標、領域外クリック抑止、Runtime の SurfaceGui 事前ベイクと描画失敗処理、FontFile の AssetGuard。P0 は SceneRuntime のトランザクションと決定的保存、コード未保存確認、Process と SDL の終了・権限確認、Camera と SDL GPU の描画接続を統合。物理・スクリプト・通信対象から描画 Workspace を分離。No Signal 時は描画先をクリアし、古いマウスレイ・GUI 操作を抑止する。独立 Viewport は Workspace を弱参照し姿勢コピー時のロールを維持。Camera の錐台と前・上方向は System 配下から集める。
- 保存先を基準に相対 assetRoot を絶対化。GUI、画像、フォント、GLSL は解決済みパスを使用。Packager は読み込み元と出力相対パスを区別し、出力ヘッダの assetRoot を削除。必須 DLL と参照 Process DLL を同梱し、ビルド先の無関係なテスト DLL はコピーしない。静的 Runtime はアーカイブ済みヘッダを明示参照し、新 Process API と分離した。
- Windows/MSVC xmake Release で Recubin、RecubinEngine、RecubinTest、RecubinRuntime、RecubinRuntimeCheck、RecubinGpuSmoke、Watcher、launcher と Process のテスト用バイナリをビルド。依存先は C:/Users/Ryarta/Documents/Recubin/build/sdl-gpu-worktree/lib。package-integrity 用の未追跡 GLB と音声は元の作業ツリーからコピー。MSVC と Win32 専用のため GCC の構文検査は省略。
- build/results5.txt で active-camera、free-camera-stop、default-camera-mode、scene-load-transaction、viewport-helper、gui-viewport-edit、system-extension、process、process-packager、user-input-controls、asset-path、asset-repair-highlight、scene-asset-copy、runtime-launch-args の各 regression と package-integrity がすべて成功。RuntimeCheck も成功。No Signal のクリア変更後も build/last-runtime.log、build/pkg6.log で成功、配布前後の画像差分 0%。全回帰は実行していない。
- 両 GPU で GPU smoke、Engine self-check の A/B と不正 Workspace、Luau で A → nil → B の復旧を確認。無効時は青い No Signal と警告 1 回、復旧後は B と同一の PNG。異なる assetRoot の同名 pass.glsl は別プロセスで出力が分かれ、各条件の両 GPU の PNG が一致。素材は build/sdl-gpu-validation/camera。Studio は build/studio-recheck で分離ウィンドウの capture、最小化・復帰、相対モードと日本語入力の自動検証に成功。D3D12 が一度 capture 前に終了、再試行で成功。両方で keyboard focus not observed の記録あり。
- Process の SDL ダイアログで Native C++ Process 表示と Quit 終了、Continue 継続と receipt 2 0 0 0 1 を確認。Watcher は Common Controls v6 未指定時に 0xC0000138 で起動失敗したためマニフェストを追加。修正後、単体で監視先の異常終了コード 3 と通知タイトルを確認。
- 明示的な --enable-crash-test=y の Studio は release/crash-test に分離。検証中だけ SDL_PushEvent でメイン窓に F12 を注入して abort を確認。注入コードを除去して両構成を再ビルド。通常版だけに異常終了ハンドラが含まれないことを確認し、設定は n に復帰。通常版への Windows メッセージでは生存したが、Toolbar が選択され得るため実キーの証拠にはしない。
- 残件は専用ビルドでの実 F12 → 自動起動 Watcher 通知の一連の確認、通常版での User.Input の F12、Studio のフォーカスと D3D12 再現性。次に分離 Viewport と錐台、親移動、固定比率での実クリックと GetMouseRay、同一プロセスでの別 assetRoot 再読込、Camera 切替時の影・空・GUI・ポスト処理の同時切替を確認する。self-check は固定姿勢のため動的な姿勢の証拠には使わない。これらはマージ前の未確認事項。

## 2026-12-23 Character慣性制御の再開と軽い・小さい動的Cubeでのフリング／沈み込み修正

- `RCBN_BETA_CHARACTER_INERTIA` を `app/include/Instances/Humanoid.hpp` で既定 `1` に変更し、床相対の慣性・動的支持反力制御を再開。
- テスト用シーン [inertia_test.rcbn](file:///c:/Users/Ryarta/Documents/Recubin/assets/scenes/inertia_test.rcbn) を作成し、軽いCube・小さいCube・軽い板・動く床・回転床・エレベーターを配置。`RecubinTest --inertia-scene-probe` で `VeryLightCube`（`MassDensity: 0.2`）が `149.331 stud/s` / `46.9285 rad/s` でフリングし、`TinyCube` でも `45〜58 rad/s` の異常回転、軽い板で歩行距離が大幅に低下する問題を再現。
- 原因: `Humanoid::updateGroundHover` が重力支持分 `gravityVertical` をスケーリングせずそのまま `applyForceAtPoint(*support, -force, groundHit.position)` で軽い動的足場の1点へ与えていたため、過大な並進力とトルクでめり込み・フリングが発生。また、床に支えられている動的足場に対しても自由空間の `getPointInverseMass` でホバー補正と接線歩行加速度を縮小していたため、沈み込み・歩行停滞が起きていた。
- 修正: `IPhysicsBackend` / `Physics` / `Box3DPhysicsBackend` に `isSupportedFromBelow()` を追加（`hasSupportContact` と接触判定ヘルパーを共有）。`support` が下方の静的/十分な質量の剛体に支えられている場合はキャラクター側の法線補正・歩行加速度の縮小を行わず、一方 `support` へ返す反力は常に `pointNormalScale` / `pointTangentScale` でスケーリングして軽量・小型物体への過大反力を防ぐ。
- 検証: Windows/MSVC xmake Release で `RecubinTest` をビルドし、`--inertia-scene-probe`、`--character-hover-regression`、`--moving-platform-regression`、`--character-cube-fling-probe`、`--character-cube-gap-regression`、`--free-camera-stop-regression` がすべて PASS（`VeryLightCube` 最大速度 `149.331 → 0.00942`、`CharacterCubeFlingProbe` `15.3285 → 0.0267`）。`git diff --check` 成功（CRLF 警告のみ）。
- 未検証: Studio (`Recubin.exe`) 実画面での `inertia_test.rcbn` の体感操作、および全回帰テスト。

## 2026-12-24 確定仕様に基づく Camera と SDL シーンテクスチャ修正

- 仕様正本は SDL GPU 既定化直前の OpenGL 4.1 / Camera 契約。Primary の F フォーカスは `User.cpos` だけを書いていたため、次の `processInput` で active Camera から戻っていた。`ViewportPanel::handleFocusShortcut` が active Camera の回転を保ったまま `User::setCameraCFrame` へ書くよう修正。User または Camera が無い場合は `RCBN_WARN` を出す。
- Engine / Runtime のシーン投影、描画、GUI、`GetMouseRay` 記録は `User::getCameraCFrame()` を使う。音声と Terrain streaming は対象外のまま。
- SDL GPU のシーン画像は mip が無く、sampler の `max_lod` も 0 だった。ファイル画像、GLB、Material マップ、Decal atlas、SurfaceMark 投影画像は 1x1 までの 2x2 平均 mip を持つ。奇数辺は端画素を繰り返す。シーン sampler は LINEAR / REPEAT / `max_lod=1000`。
- GUI / preview / logo / cloud、SurfaceGui bake、Canvas は mip なし。SurfaceGui は LINEAR+CLAMP、Canvas は NEAREST。SurfaceMark 画像は LINEAR+REPEAT。影と SurfaceMark 深度は NEAREST のまま。
- `--active-camera-regression` に、`setCameraCFrame` が次フレームも残ることと、`cpos` だけ書くと Camera から戻ることを追加。
- 検証: `python build.py build` は `src/` 監視のため変更を検出せずスキップ。Windows/MSVC xmake Release で Recubin / RecubinEngine / RecubinTest / RecubinRuntime をビルド成功。`--active-camera-regression` 15チェック PASS、`--free-camera-stop-regression` PASS。`git diff --check` 成功。GCC 構文検査は MSVC / SDL GPU 依存のため省略。
- 未検証: Studio 実画面での F フォーカス、遠くのタイル / Material の砂嵐解消、Canvas / SurfaceGui の見え方。全回帰は未実行。次: Primary Viewport で F を押し、タイル床を遠景で確認する。

## 2026-12-25 Studio の test_scene オープン時アクセス違反修正

- Redbird が Studio で `assets/scenes/test_scene.yaml` を開いたときの access violation を調査。xmake Release の `Recubin.pdb` は無く、`build/Release/Recubin.pdb` は 2026-11-14 の旧 CMake 成果物で現行バイナリに使えない。`%LOCALAPPDATA%\CrashDumps\Recubin.exe.22576.dmp`（2026-12-24 23:52）を解析した。
- クラッシュは `SDL3.dll` の memcpy。呼び出し元は D3D12 の `SDL_UploadToGPUTexture` で、row pitch を 256 バイトへ揃える一時コピー。Recubin 側は `uploadSdlRgbaTexture` の mip アップロードループ。転送バッファへ mip を密に詰めていたため、4x4 以下の mip で残バイトが 256 未満になり、SDL がバッファ末尾を越えて読んでいた。Grass_Texture.png は 512x512、hehe.png は 256x256。
- ヘッドレス `RecubinTest assets/scenes/test_scene.yaml` は access violation ではなく `Timeout waiting for scripts to finish`。GPU テクスチャアップロードを通らないため別件。
- 修正は `app/src/Core/SdlBasicRenderer.cpp` の `uploadSdlRgbaTexture` のみ。各 mip の row pitch を 256、offset を 512 に揃え、`pixels_per_row` も揃えた pitch に合わせた。
- 検証: Windows/MSVC xmake Release で Recubin を再ビルド。`--ui-automation --ui-automation-scene assets/scenes/test_scene.yaml` で Studio を開き、ウィンドウタイトル `Recubin Studio - test_scene.yaml` のまま 20 秒生存、access violation なし。`--active-camera-regression` 15チェック PASS、`--free-camera-stop-regression` PASS。`git diff --check -- app/src/Core/SdlBasicRenderer.cpp` 成功。GCC 構文検査は MSVC / SDL GPU 依存のため省略。
- 未検証: 修正前バイナリでの Studio 再クラッシュ（調査時の起動ではヒープ配置により AV にならないことがあった）。環境フォールバック cubemap の同様な密詰めアップロード。全回帰は未実行。

## 2026-12-25 カメラ回転中のマウスロックと仮想ポインタ復元

- SDL GPU 既定化 `c48538d` 以降、Studio / Engine / Runtime の ImGui フレーム末尾から `applyCursor` と `drawCameraRotationCursor` が呼ばれていなかった。仮想ポインタ描画を戻したあと、Redbird の手動確認で「描画はされるが、その場に固定されない」と報告された。
- OpenGL 時代の GLFW バックエンドは `usesRelativeMouseInput()` が既定 false のため、回転中は毎フレーム OS カーソルをアンカーへ warp していた。SDL 側は捕捉中に相対入力を使い、この warp を省略していた。加えて ImGui SDL NewFrame が毎フレーム `SDL_ShowCursor` するため、捕捉してもカーソルが画面上を動ける状態になっていた。
- 回転中と外部ドラッグ中は相対入力の有無にかかわらずアンカーへ warp する。warp 直後の motion は相対差分に入れない。ImGui NewFrame 直後とフレーム末尾で捕捉・非表示・仮想ポインタを再適用する。
- 変更: `User.cpp`、`SDLInputBackend.cpp/.hpp`、`CameraRotationCursor.cpp/.hpp`、`EditorManager.cpp`、`game_main.cpp`、`RecubinRuntime.cpp`。active Camera 視点修正は維持。未コミット。
- 検証: Windows/MSVC xmake Release で Recubin / RecubinEngine / RecubinRuntime / RecubinTest をビルド成功。`--active-camera-regression` 15チェック PASS、`--free-camera-stop-regression` PASS。対象ファイルの `git diff --check` 成功。GCC 構文検査は MSVC / SDL 依存のため省略。
- 未検証: Studio / Engine での右ドラッグ、F8 MouseLock、セカンダリ Viewport ドラッグ時に OS カーソルがアンカーへ固定されるかの手動確認。全回帰は未実行。

## 2026-12-25 カメラ回転中の高速スイングが UI に届く問題

- 回転中でも SDL の mouse motion / button / wheel は絶対座標のまま ImGui へ渡っていた。速い振りでは OS カーソルがアンカーを離れ、次フレームの warp より先に ImGui がその位置で hover やクリック判定をしていた。warp 自体の motion も UI 移動として届いていた。
- 回転中は ImGui へ渡すマウスイベントの座標を回転アンカーへ固定し、ImGui::NewFrame 直前にもアンカー位置を入れる。仮想ポインタとアンカーへの warp は維持。
- 変更: `SdlImGuiBackend.cpp/.hpp`、`CameraRotationCursor.cpp/.hpp`、`EditorManager.cpp`、`StudioApplication.cpp`、`game_main.cpp`、`RecubinRuntime.cpp`。未コミット。
- 検証: Windows/MSVC xmake Release で Recubin / RecubinEngine / RecubinRuntime / RecubinTest をビルド成功。`--active-camera-regression` 15チェック PASS、`--free-camera-stop-regression` PASS。対象ファイルの `git diff --check` 成功。GCC 構文検査は MSVC / SDL 依存のため省略。
- 未検証: Studio で Viewport 外へ速く振ったとき、パネルやボタンが hover / クリック反応しないことの手動確認。全回帰は未実行。

## 2026-12-25 SDL 転送バッファの debug assert と Camera 実装レビュー

- `uploadSdlRgbaTexture` と `createFallbackCubemap` の `SDL_UploadToGPUTexture` 直前に、D3D12 の row pitch 256 / offset 512 で読む範囲が転送バッファ内に収まるかを `assert` する検査を追加。memcpy サイズと転送バッファサイズの一致も検査する。バッファアップロードは対象外。
- `uploadSdlRgbaTexture` は既に pitch/offset を揃えている。`createFallbackCubemap` は密詰めのままで、debug 実行時は小さい mip で assert が落ち得る。cubemap の再整列は今回の範囲外。
- Debug の Recubin 本体ビルドは `lib/windows/x64/msvc/Debug` が無く不可。`SdlBasicRenderer.cpp` だけ NDEBUG なしでコンパイル成功。Release の Recubin を再ビルド。Camera ロジックは未変更のため、既存 Release `RecubinTest` で `--active-camera-regression` 15チェック PASS、`--free-camera-stop-regression` PASS。
- Camera コードは変更せず、固定仕様と現行ソースに基づく議論メモを coordinator store の `docs/camera-implementation-review.md` に書いた。未コミット。commit / push / PR なし。
- 未検証: debug Recubin 実起動での assert 発火、fallback cubemap の実アップロード。マウスロックの実画面確認は前回のまま残る。

## 2026-12-25 ゲームカメラとエディタカメラの比較メモ

- コードは変更していない。Studio 編集 / Play、RecubinEngine、RecubinRuntime について、視点オブジェクト、読み書き、マウスロック、F、ピッキング、GetMouseRay、`User.cpos` を現行ソースから比較した。
- メモ: coordinator store の `docs/game-vs-editor-camera.md`。Studio Play は ControlMode を変えず、開始直後の視点は編集と同じ `FreeCamera`。Engine / Runtime は `applyDefaultCameraMode` で始まる。Secondary Viewport だけ独立カメラ。
- 未検証: 実画面での Play 開始直後と Engine 起動直後の見え方差。commit / push / PR なし。

## 2026-12-25 Studio Play 後に Character カメラへ切り替えると視点が大きく飛ぶ問題

- Studio Play は ControlMode を変えず Free のまま始まる。L で Character へ入ると active Camera が `User.Camera` に切り替わるが、従来は FreeCamera の姿勢をコピーしていなかった。`test_scene.yaml` の保存 Camera は Position z≈966、CameraDistance 958。次の `processInput` がこの Camera を読み、Character 追従が `Root+(0,2,0) - forward*958` へ視点を飛ばしていた。YAML 読込は CameraDistance を UI 上限 50 へクランプしない。L はそのフレームの移動後に起きるため、切替フレームの書き戻しはスキップされる。
- 修正: `User::setControlMode` で Free から Character へ入るとき、FreeCamera の姿勢・設定・Workspace を `User.Camera` へ渡し、追従距離は Free 視点と Root+(0,2,0) の距離から取り直す。Character 追従自体は仕様どおり残す。マウスロック・UI・assert の未コミット変更は維持。
- 変更: `app/src/Core/User.cpp`、`app/src/test_main.cpp`。マウスロック、仮想ポインタ、高速スイング時の UI 無視、転送バッファ assert とあわせてコミットする。
- 検証: Windows/MSVC xmake Release で Recubin / RecubinTest をビルド。`--active-camera-regression` は Play 相当の切替と `test_scene.yaml` 読込を含め PASS。`--free-camera-stop-regression` PASS。対象ファイルの `git diff --check` 成功。Studio で `test_scene.yaml` を開き Play 後に L を送り、ログ `Control Mode: Character` を確認。L 後の Viewport はキャラクター付近の地面とオブジェクトを表示し、z=966 / 距離 958 への飛びは見えない。GCC 構文検査は MSVC / SDL 依存のため省略。
- Redbird が Studio の Play 後 L 切替で視点が飛ばないことを確認した。L 後は仕様どおり Root 追従位置へ寄るため、編集 Free 視点が追従線上に無い場合は追従位置へ移動する。Engine / Runtime は起動時から Character のため、この Free→Character コピー経路を通らない。`test_scene.yaml` の CameraDistance 958 は未変更。全回帰は未実行。push / PR は未実施。

## 2026-12-25 Camera 参照の No Signal 残留、新規 Viewport、空参照の保存読込

- 不正参照のあと有効な参照を入れても No Signal が残る原因は二つ。`getReferencedWorkspace` が `WorkspacePath` より古い runtime Workspace を優先していた。加えて `setFreeCameraFrom` が解決失敗時に `setRuntimeWorkspace(nullptr)` を呼び、FreeCamera のパスまで消していた。編集の Pick はパスだけ書くので、Free 表示は古いコピーのまま残る。
- 不正参照のまま新規 Viewport を開くと、2026-12-25 01:05 JST のダンプは `SDL3.dll` の 256 バイト memcpy 読み越しだった。Secondary Viewport は新しい `SdlLiveScene` を初期化し、`createFallbackCubemap` がまだ密詰めアップロードだった。Primary が No Signal だとこの初期化が新規 Viewport 側で初めて走ることがある。あわせて null / 親なし Workspace と null User を警告して開かないようにした。
- Clear して保存し、読み込むと参照が戻る原因は、`commitAndBind` が空の `WorkspacePath` を常に先頭 Workspace 名で埋めていたこと。明示的な空参照と、Workspace キーが無い旧シーンを区別していなかった。
- 修正: パスを正本にし、空パスは未設定とする。FreeCamera は解決失敗でもパスを残す。Free 中に FreeCamera が解決できず `User.Camera` が解決できるときは Workspace だけ戻す。YAML の Workspace 読込と明示 Clear は割当済みとして記録し、旧シーンだけ既定 Workspace を補う。cubemap アップロードは pitch 256 / offset 512 に揃えた。
- 変更: `Camera.hpp/.cpp`、`User.hpp/.cpp`、`SceneRuntime.cpp`、`ViewportPanel.cpp`、`EditorManager.cpp`、`SdlScenePreview.cpp`、`SdlBasicRenderer.cpp`、`test_main.cpp`。`.vscode/launch.json`、`test_scene.yaml`、`workspaceShift.yaml` は未変更。未コミット。commit / push / PR なし。
- 検証: Windows/MSVC xmake Release で Recubin / RecubinTest をビルド。`--active-camera-regression` は参照復旧、空参照の保存読込、旧シーン補完を含め PASS。`--free-camera-stop-regression` PASS。対象ファイルの `git diff --check` 成功。Studio で `Workspace: ""` のシーンを開き、保存結果が空のまま、警告 `FreeCamera Workspace ''` を確認。不正パスのシーンで新規 Viewport を開き、`SecVP_1` が開いて access violation なし。GCC 構文検査は MSVC / SDL 依存のため省略。
- 未検証: Properties で Clear した直後に Primary が No Signal になるか、Pick で有効参照に戻した直後に表示が戻るかの手動確認。旧シーンを Workspace キーなしで開いたときの既定参照。全回帰は未実行。

## 2026-12-25 Camera Workspace の live Clear が No Signal にならない問題

- Redbird の再確認どおり、Properties で Workspace を Clear しても Primary はシーンを描いたまま残り、保存して読み込むと No Signal になった。Studio 編集の Primary は FreeCamera を表示する。Clear は `instanceRefField` 経由で `User.Camera.WorkspacePath` だけを空にし、FreeCamera は以前コピーした有効パスを保持していた。`recoverFreeCameraWorkspace` は FreeCamera が解決できず `User.Camera` が解決できるときだけ戻すので、Clear は伝播しない。保存読込は `setFreeCameraFrom` で空パスを FreeCamera へコピーするため、その時点で No Signal になる。
- 修正: Camera の Workspace 書込を `setWorkspaceReference` に通し、パス更新・runtime 破棄・割当済み記録を行う。対象が `User.Camera` で、FreeCamera のパスが変更前の `User.Camera` パスと同じなら、FreeCamera にも同じ参照を渡す。「このカメラの視点へ移動」で別パスを持つ FreeCamera は追従しない。Luau の `Camera.Workspace` 代入と nil も同じ経路にした。以前のパス正本、不正参照からの復旧、空参照の保存読込、旧シーン補完は維持。
- 変更: `Camera.hpp/.cpp`、`User.hpp/.cpp`、`LuauEngine_Dispatch.cpp`、`test_main.cpp`。`.vscode/launch.json`、`test_scene.yaml`、`workspaceShift.yaml` は未変更。未コミット。commit / push / PR なし。
- 検証: Windows/MSVC xmake Release で Recubin / RecubinTest をビルド。`--active-camera-regression` は live Clear、Clear 後の参照復帰、move-view 後の非追従を含め PASS。`--free-camera-stop-regression` PASS。対象ファイルの `git diff --check` 成功。Studio で `test_scene.yaml` のコピーを開き、`User.Camera` の Workspace を Clear した直後に Primary が青の No Signal になり、警告 `FreeCamera Workspace ''` を確認。GCC 構文検査は MSVC / SDL 依存のため省略。
- 未検証: Clear の Undo、Clear 後の Pick で表示が戻るか、Character モード中の Clear。全回帰は未実行。

## 2026-12-25 Character モードの Camera Workspace 追従

- Play 中かつ Character モードでは `User.Camera.Workspace` を Character の最寄りの祖先 Workspace へエンジンが追従する。開始時 Character、Free/Program からの入場、親変更、再所属で張り替える。Workspace 外では直前の参照を維持する。Free / Program と Studio 編集中は明示参照のまま。Character モード中の Properties / Luau / Clear 書き込みは拒否して警告する。
- 変更: `spec.md`、`doc/Core/User.md`、`doc/Instances/Workspace.md`、`doc/Editor/EditorManager.md`、`Camera.hpp/.cpp`、`User.hpp/.cpp`、`LuauEngine_Dispatch.cpp`、`StudioApplication.cpp`、`game_main.cpp`、`test_main.cpp`。`.vscode/launch.json`、`test_scene.yaml`、`workspaceShift.yaml` は未変更。
- 検証: Windows/MSVC xmake Release で Recubin / RecubinEngine / RecubinTest をビルド。`--active-camera-regression` は開始時追従、書き込み拒否、親変更、Workspace 外維持、再所属、Free/Program 非追従、Character 入場、編集中の書き込み許可を含め PASS。`--free-camera-stop-regression` PASS。対象ファイルの `git diff --check` 成功。`python build.py build` は `app/` を入力に含めず up to date と判定したため、正式確認は xmake で行った。GCC 構文検査は MSVC / SDL 依存のため省略。
- 未検証: Studio Play 中の L 切替と Character 親変更の実画面、Luau からの Character モード中代入。全回帰は未実行。

## 2026-12-25 IntelliLune 定義を RCBN.luah に揃える

- Studio の `@recubin/api` は PropertyRegistry / DispatchTable からメソッド宣言を生成していたため、`User.CharacterAdded:Connect` が関数型エラーになっていた。`RCBN.luah` を実行時 API に合わせて更新し、Studio がその内容を読むようにした。シーンツリー `@engine/scene` は従来どおり。workspace があるときは luah の `declare workspace` を外す。
- 変更: `RCBN.luah`、`RecubinLuauDefinitions.cpp/.hpp`、`xmake.lua`（Studio 出力へコピー）、`Packager.cpp`（パッケージへコピー）、`doc/Editor/CodeEditorPanel.md`、`doc/Editor/EditorManager.md`。
- 検証: この Linux 環境では Windows/MSVC Studio を起動できない。固定した Luau submodule で `luau-analyze` 相当の Frontend を Old solver で動かし、`RCBN.luah` の定義読み込み、`User.CharacterAdded:Connect`、シーンツリーの `workspace.Cube`、削除した `CameraCFrame` と number 扱いの `ControlMode` がエラーになることを確認。`RecubinLuauDefinitions.cpp` の `g++ -std=c++23 -fsyntax-only` と `git diff --check` は成功。定義生成の既存回帰テストは無い。
- 未検証: Windows Studio での実画面診断、xmake による Studio 出力へのコピー、Packager 実行。全回帰は未実行。

## 2026-12-25 MeshCube の子 Texture 描画

- 読込済み MeshCube の直下 Texture を面ごとに集め、Face Decal と同じローカル AABB 投影で、GLB 色のあと Mesh Decal の前に合成する。画像はシーン画像の mip / REPEAT。繰り返し寸法は Size と AABB 辺長の積。同じ面の Face モード Decal は Texture を隠し、UV モード Decal は上に残る。Texture は Decal アトラスへ入れず、基本パイプラインの sampler を 11 から 17 へ増やした。
- フォールバック MeshCube は Cube と同じ 6 面 Texture 経路。Material の子 Texture は MeshCube へ投影しない。Cube 面、読込済み Mesh Decal アトラス、GLB 埋め込み画像は未変更。
- 変更: `shaders/sdl_gpu/basic.hlsl`、`SdlMeshTextureData.hpp`、`SdlBasicRenderer.hpp/.cpp`、`SdlScenePreview.cpp`、`spec.md`、`doc/Instances/Texture.md`。
- 検証: この Linux 環境では Windows x64 MSVC の公式ビルドと dxc が無い。`git diff --check` を実行する。
- 未検証: MSVC ビルド、Vulkan/D3D12 での Front Texture の向きと繰り返し、Face Decal 優先、UV Decal の上乗せ、フォールバックの Cube 面見た目、既存 Cube Texture と Mesh Decal の非回帰。

## 2026-12-25 Process と Roblox 変換の 1.0 マクロゲート

- `RCBN_ENABLE_PROCESS` と `RCBN_ENABLE_ROBLOX_CONVERSION` を `app/include/Core/FeatureGates.hpp` に追加し、既定を 0 にした。
- Process は登録、Studio 挿入カタログ、コンパイラ選択、Play / Engine 実行、Packager を閉じる。無効時の Scene 読込は Process を警告して除外する。Process を閉じると実験的 SDK も 1.0 必須から外す。
- Roblox 変換は `convertFile`、Studio Open、`--convert` を閉じる。
- RecubinRuntime の Character 自動生成は対象外。SDK ゲートにより 1.0 必須経路からは外れる。
- 仕様と Process / Embedding / System / Editor / Packager 文書を更新した。
- 回帰: カタログ、physical-file、`--process-regression`、`--process-packager-regression`、`--rbxlx-convert-regression`、`--deterministic-rcbn-serialization-regression` をゲート状態に合わせた。

## 2026-12-25 決定済み仕様・バグ修正

- 契約文書の入力・描画・物理を SDL / SDL GPU / Box3D へ更新。`doc/Core/GLFWInputBackend.md` を `SDLInputBackend.md` へ置き換えた。
- `User.FreeCamera` を Luau 公開から外した。内部 FreeCamera は残す。
- Play 中も Ctrl+F で選択 Instance を Explorer へ表示する。テキスト入力中は抑止する。
- Character の Root 追従をビューポート非フォーカスでも続ける。組み込み Character 移動はフォーカス時だけ残す。
- MeshCube Decal は SampleLevel LOD 0 ではなく、シーン sampler の mip 線形サンプルへ合わせた。
- 音声と天候は Camera があるとき `getCameraCFrame()` の位置を使う。Camera が無いときだけ従来どおり作業コピーへ落ちる。
- 旧シーンの User Position / Rotation / CFrame を既定 Camera へ移行する。YAML の Camera 子がある場合は Camera 値を優先する。
- spec.md に Free 加速、Alt トグル、旧姿勢移行、Play 中 Ctrl+F、Primary の「このカメラの視点へ移動」での Free 切替、描画デバッグ錐台が現在の表示カメラを除くことを書いた。視点へ移動と錐台のコードは変更していない。
- 変更: `spec.md`、契約文書、`User.hpp/.cpp`、`EditorManager.hpp/.cpp`、`LuauEngine_Dispatch.cpp`、`RCBN.luah`、`basic.hlsl`、Studio/Engine/Runtime の音声・天候、`test_main.cpp`。
- 検証: `git diff --check` 成功。User.cpp、RuntimeFrame.cpp、LuauEngine_Dispatch.cpp、EditorManager.cpp、test_main.cpp の `g++ -std=c++23 -fsyntax-only` 成功。RecubinRuntime.cpp / StudioApplication.cpp / game_main.cpp は SDL3 ヘッダが無くスキップ。この Linux 環境に Windows/MSVC、xmake、RecubinTest は無い。
- 未検証: 公式 Release ビルド、`--active-camera-regression` / `--user-input-controls-regression` / `--scene-load-transaction-regression`、Studio 実画面。

## 2026-12-25 PR 7 を master へ rebase

- `origin/master` `8f33ad27`（PR 6 の Process / Roblox ゲート）へ rebase した。衝突は `progress.md` 末尾だけだった。
- `progress.md` は master のゲート記録と、この PR の決定済み仕様修正記録を両方残した。
- 自動マージした `spec.md`、`EditorManager.cpp`、`StudioApplication.cpp`、`game_main.cpp`、`test_main.cpp`、`EditorManager.md`、`SceneHierarchyPanel.md` は、PR 6 のゲートとこの PR のカメラ・入力・契約更新を両方残している。
- merge はしていない。

## 2026-12-25 IntelliLune を Studio 1.0 向けに改良

- Studio の Luau Script 編集向けに、`script` / `script.Parent` / local 束縛のシーン解決、FindChild・WaitChild 子名補完、Luau autocomplete による型メンバー補完、型・関数・プロパティのハイライト、`{}` `()` `[]` 自動閉じ、ホバー型、引数ヒント、補完 UI、Ctrl+/、現在行、`require(` の ModuleScript パス補完を入れた。
- Old solver の autocomplete / hover / signature は `globalsForAutocomplete` と `moduleResolverForAutocomplete` を使う。定義もそちらへ読む。
- 変更: IntelliLune の LanguageService / TextField / Highlighter / EditorTheme / EditorConfig / IntelliLune と smoke test、`CodeEditorPanel.cpp`、`doc/engine/Editor/CodeEditorPanel.md`。
- 検証: Windows/MSVC xmake Release で Recubin / RecubinEngine / RecubinTest をビルド。IntelliLune smoke test はシーン補完、括弧、Ctrl+/、ホバー、引数ヒントを含め成功。`git diff --check` 成功。GCC 構文検査は Luau / ImGui / MSVC 依存のため省略。
- 未検証: Studio 実画面での Script 編集、ホバー、`require(`、Ctrl+/。対応する RecubinTest 回帰は無いため全回帰は未実行。commit / push / PR なし。

## 2026-12-25 IntelliLune 補完で workspace と Cube プロパティが消える問題

- 定義ファイルの型検査は常に `frontend.globals` を見る。補完用 Frontend では builtins と `RCBN.luah` を autocomplete 側だけへ載せていたため、`setmetatable` 不明で定義読み込みが失敗し、`workspace` と `Cube` のメンバーが消えていた。
- 修正: autocomplete 用でも `frontend.globals` と `globalsForAutocomplete` の両方へ builtins と定義を読む。型注釈の `:` のあとスペースがあっても型候補を出し、補完を閉じない。
- 変更: `LanguageService.cpp`、`TextField.cpp`、`smoke_test.cpp`。
- 検証: `RCBN.luah` 付きの補完ダンプで `wor` に `workspace`、`workspace.Cube.` に `Anchored`、`local c: ` に `Cube` が出ることを確認。IntelliLune smoke test 成功。Windows/MSVC xmake Release で Recubin / RecubinEngine / RecubinTest をビルド。`git diff --check` 成功。GCC 構文検査は Luau / ImGui / MSVC 依存のため省略。
- 未検証: Studio 実画面での再確認。全回帰は未実行。

## 2026-12-26 IntelliLune ツールチップの折り返しとコピー

- 引数ヒント、型ホバー、診断は約1秒カーソルを止めると出す。長い内容は複数行に折り返す。ツールチップ上にいる間とテキスト選択中は消えない。エラーと定義は選択してコピーできる。
- マウスが本文上にあっても、ホバー内容が空なら引数ヒントを出す。ツールチップ操作中はエディタ側の Ctrl+C を止めて、エラーと定義をコピーできるようにした。
- 変更: `TextField.hpp/.cpp`、`doc/engine/Editor/CodeEditorPanel.md`。
- 検証: Windows/MSVC xmake Release で Recubin をビルド。`git diff --check` 成功。GCC 構文検査は ImGui / MSVC 依存のため省略。
- 未検証: Studio 実画面での遅延表示、折り返し、選択コピー。全回帰は未実行。

## 2026-12-26 IntelliLune ツールチップの遅延・幅・消去

- 表示遅延を約0.5秒にした。最大幅を 960、最大高さを 320 にし、画面幅の 85% まで使えるようにした。
- 署名ヒントがキャレット位置だけで残り、クリック後も InputText が active のまま固定されていた。ツールチップ上と選択中以外は、十分離れたら閉じる。同じ内容はキャレット移動か再接近まで出し直さない。
- 変更: `TextField.hpp/.cpp`、`doc/engine/Editor/CodeEditorPanel.md`。
- 検証: Windows/MSVC xmake Release で Recubin をビルド。`git diff --check` 成功。GCC 構文検査は ImGui / MSVC 依存のため省略。
- 未検証: Studio 実画面での 0.5 秒表示、幅、離れたときの消去。全回帰は未実行。

## 2026-12-26 IntelliLune ツールチップの幅と消去

- 短い型名でも最小幅 520 を使い、最大幅 1100、最大高さ 420 にした。InputText の余白とスクロールバー分を幅に含め、`Vector3` が途中で切れないようにした。
- ホバーキーが文字位置ごとに変わると待ち時間がリセットされ、古いツールチップが残っていた。識別子単位のキーにし、対象から外れたら閉じる。引数ヒントはマウスが大きく離れたら閉じる。
- 変更: `TextField.hpp/.cpp`。
- 検証: Windows/MSVC xmake Release で Recubin をビルド。`git diff --check` 成功。GCC 構文検査は ImGui / MSVC 依存のため省略。
- 未検証: Studio 実画面での幅と消去。全回帰は未実行。

## 2026-12-26 IntelliLune ツールチップを入力優先で再設計

- 入力、キャレット移動、補完表示中は情報ポップアップを出さない。手を約0.5秒止めたときだけ出す。
- ホバーと診断はマウスを同じ対象の上で止めたとき、引数ヒントは呼び出し内でキャレットが止まりマウスが識別子を調べていないときに出す。
- 幅は内容に合わせ、キャレット行は覆わない。ツールチップ上と選択中は残し、文字入力で編集へ戻る。
- 変更: `TextField.hpp/.cpp`、`doc/engine/Editor/CodeEditorPanel.md`。
- 検証: Windows/MSVC xmake Release で Recubin / RecubinEngine / RecubinTest をビルド。`git diff --check` 成功。GCC 構文検査は ImGui / MSVC 依存のため省略。
- 未検証: Studio 実画面での入力中非表示、停止後表示、再開時消去、内容幅、コピー。全回帰は未実行。

## 2026-12-28 PR 8 の子 Instance 寿命修正

- PR #8 のブランチ `cursor/fix-luau-pool-lifetime-a613`（head 04de50a）で作業。親 Model を unparent して親 userdata を GC すると、子 userdata が残っていても子と孫が消える問題を修正した。
- Luau の userdata 作成時に参照先 Instance 自身を強保持し、最後の userdata の回収、Destroy、Pool 返却時に保持を外す。親解除フックと毎フレーム sweep を削除した。
- `--luau-child-lifetime-regression` を追加。親・子・孫、複数 userdata、最後の参照の解放、Destroy、Pool 返却と再利用を確認。`--tool-signal-isolation-regression`、`--scene-load-transaction-regression` も成功。
- Windows/MSVC Release の RecubinTest を xmake でビルド。`git diff --check` 成功。GCC は PATH に無いため未実施。Studio 実画面と全回帰は未実施。
- 未完了: 変更の commit / push / PR 更新は未実施。`repro-pr9/` は既存の未追跡ディレクトリとして保持。PR #8 は以前から実問題の確認までマージ保留という方針がある。
## 2026-12-27 IntelliLune 補完をエディタ内へ戻す

- 補完リストが親ビューポートからはみ出すと、装飾ありの別 Windows ウィンドウになっていた。同じビューポート内に収め、キャレット行の 12px 下へ出す。
- 変更: `TextField.cpp`、`doc/engine/Editor/CodeEditorPanel.md`。
- 検証: Windows/MSVC xmake Release で Recubin をビルド。`git diff --check` 成功。GCC 構文検査は ImGui / MSVC 依存のため省略。
- 未検証: Studio 実画面で補完が別ウィンドウにならないこと。全回帰は未実行。

## 2026-12-27 script.Parent 束縛の Cube メンバー補完

- `local cube = script.Parent` のあと `cube.` では、`Parent: any` のため Luau 補完が空になり、`WorldPosition` と `Color` が出なかった。開いている Script の親型を `@engine/script` に書き、汎用の `declare script: Script` を定義読み込み時だけ外す。
- 補完リストは Tooltip 扱いにせず、スクロールする本文の外で、同じビューポート内のキャレット行の下へ出す。
- 変更: `LanguageService.hpp/.cpp`、`TextField.hpp/.cpp`、`smoke_test.cpp`、`doc/engine/Editor/CodeEditorPanel.md`。
- 検証: `local cube = script.Parent` の `cube.` で `WorldPosition`、`Color`、親の子 `Cube2` が出ることを確認。`cube.WorldPosition` のホバーは `Vector3` を含む。Windows/MSVC xmake Release で Recubin / RecubinEngine / RecubinTest をビルド。`git diff --check` 成功。GCC 構文検査は Luau / ImGui / MSVC 依存のため省略。
- 未検証: Studio 実画面での `cube.` 補完表示。IntelliLune smoke 全体は、この環境でクリップボード貼り付けが安定せず、新しい補完確認の手前で止まった。全回帰は未実行。

## 2026-12-27 IntelliLune の Missing PopFont

- 補完リストを本文 Canvas の外へ出したとき、`##EditorCanvas` 内の `PushFont()` に対する `PopFont()` が `EndChild()` の後になっていた。Dear ImGui はウィンドウ終了時にフォントスタックを検査するため、`Missing PopFont()` が出ていた。
- Canvas を閉じる前に `PopFont()` し、補完リストを描くときだけ同じコードフォントを積み直す。
- 変更: `external/IntelliLune/src/TextField.cpp`。
- 検証: Windows/MSVC xmake Release で Recubin / RecubinEngine / RecubinTest をビルド。`git diff --check` 成功。GCC 構文検査は ImGui / MSVC 依存のため省略。
- 未検証: Studio 実画面でアサートが出ないこと、補完リストの表示。全回帰は未実行。

## 2026-12-27 IntelliLune 親型追跡の技術検証と代入左辺のホバー

- master 5604ad3 の既存未コミット変更を保持。external/IntelliLune は Projects/IntelliLune への junction。Luau 本体と RCBN.luah は今回変更していない。
- Phase 1 の採用条件は未達。build/il_dec27/hooks.cmd で旧ソルバーの通常・補完両方を実測。Parent: Instance? に prepareModuleScope で Cube? を付けると、直接・別名・分岐の代入後も古い型が残る。内部関数で読み取りを包むと同一フィールドの nil 絞り込みが失われる。fields.cmd の位置別フィールド実験では新旧の型を区別できたが、所有者が Instance? のとき mode 7 で nil 診断が消えた。対照 mode 8 では診断あり。TypeInfer.cpp の resolveLValue が stripFromNilAndReport より先に返る。いずれも製品に不採用。
- 独立して実施した Phase 3 の一部。LanguageService.cpp で検査済み AST の代入左辺の astTypes が空なら所有者の writeTy を解決する。union の型不一致、メンバー欠落は表示を保留。シーンの既存文字列キャッシュ経路は残る。
- tests/instance_analysis_test.cpp と単体 xmake.lua の recubin_root 指定時のテスト対象を追加。build/il_dec27/regression/final.cmd で MSVC /DNDEBUG 成功。実 NewScript と簡略シーン、シーンなしの通常テーブルと Cube 注釈の左辺、補完、誤代入を検証。シーンなしの既存 .luau 49件は前後とも17ファイル32診断で JSONL 一致。git diff --check 成功。xmake、Studio 実画面、全回帰は未実施。
- 次は型を絞る前の所有者の検査を保持できる方式の検証。nil 所有者、分岐、待機、補完途中、ソース位置を確認し、合格まで型定義切替と依存フェーズを保留する。既存スクリプトは変更しない。

## 2026-12-27 IntelliLune Parent の条件式と所有者の再検証

- 通常検査・補完用検査で、生成フィールドを元の Parent と同時に条件へ入れると真側の nil 絞り込み、nil 比較、否定早期 return は成立。build/il_dec27/conditions/test.cpp と out.txt。
- if owner then の内側では旧ソルバーのスコープ解決が所有者の絞り込みを先に見つけ、親スコープに登録した生成フィールドの型を使わない。型情報が欠落または Instance? に退化する。
- 仮変数で Parent 型を保持し元コードの所有者 nil 診断を統合する案は、元コード側の広い型によって誤診断が出る。ガード関数を読み取りごとに使う案も親の nil 絞り込みを失い誤警告が出る。build/il_dec27/solution/test.cpp。
- 製品コードと既存変更は今回変更なし。技術検証は未達。次は変換後の所有者 TypeId を検査済み AST から位置別に取得して nil の診断を保持する方式の成立性を、短絡評価・副作用・既存診断との重複を含め検証する。後続フェーズは保留。git diff --check 成功。

## 2026-12-27 Parent ガードと位置対応の追加検証

- Luau本体を変更せず MagicFunction::handleOldSolver で G(owner.Parent, P) を解析用入力に生成。元の owner.Parent を通常検査に通し、P の TypeId と TruthyPredicate を返すことで、owner nil、非Instance、if、not、while、別名からの付け替え後の親型を通常・補完用で検証した。nil 比較は P の比較を追加する変換で両分岐を検証。build/il_dec27/owner/test.cpp と out.txt。
- 同一変換を any や一般テーブルへ適用すると型を捏造する。シーン情報などで同一Instanceと親の状態を追跡できる箇所に限定し、不明な箇所はLuauへ委ねる必要がある。TypeIdはFrontend間で共有しない。
- ネストした G と複数行の owner の診断を、生成箇所は元Parent式全体、既存文字は文字位置に対応付ける試作を実行。未完成 Parent. と Parent.Co で補完候補を確認。ゼロ長診断と挿入直後のカーソル境界には別の優先規則が必要。生成識別子の診断は内部エラーとして扱う必要あり。build/il_dec27/mapping/test.cpp と out.txt。
- 製品コードは今回未変更。Parent フロー解析、変換の適用判定、生成名の衝突防止、ゼロ長位置対応、条件式変換と全要求経路の統合は未実装。次は最小のフロー状態と位置対応の統合プロトタイプを作成し、実NewScript・別名・再代入・nil分岐・通常テーブル・補完途中を同時検証する。

## 2026-12-28 Issue #12 WaitChild の task 待機

- Windows / Direct3D 12 の既存 Engine で再現。task.spawn / task.delay は生成前に nil を返し、Signal は未対応 yield を報告した。既存の子と Script 本体の待機は成功した。
- EngineTask に子待機状態を追加し、子の出現・タイムアウト・対象消滅で結果を渡して再開する。管理対象外のコルーチンでは未生成の子の待機を実行時エラーにする。Program 待機からの再開後も子待機を保持する。
- 変更は LuauEngine.hpp/.cpp、test_main.cpp、doc/engine/Core/LuauEngine.md。Windows/MSVC xmake Release で RecubinTest / RecubinEngine をビルドし、--wait-child-regression と git diff --check が成功。
- Studio 実画面と全回帰は未実施。必要に応じて実シーンで確認する。

## 2026-12-28 PR #9 Signal 寿命修正の dev 統合

- `942129f` の Signal / Connection userdata 解放と BaseCube の Touch コールバック解除を `dev` に適用。
- GC 修正後は保存したメソッドの lightuserdata が解放済みオブジェクトを指し得るため、メソッドクロージャが元の userdata を保持するよう修正。
- `--luau-signal-lifetime-regression` を追加。メソッド保持と GC、Cube 破棄後の Touch signal 接続・解除を確認。
- Windows/MSVC xmake Release の RecubinTest ビルド成功。新規テスト、`--tool-signal-isolation-regression`、`--luau-child-lifetime-regression` 成功。`git diff --check` 成功。
- GCC 構文検査は MSVC / Windows 依存のため省略。Studio 実画面と全回帰は未実施。commit / push は未実施。
## 2026-12-28 Issue #27 Studio のマウス回転

- Studio Free 中の回転感度は `User.Camera.MouseRotationSpeed` を参照し、Free から Character へ戻るとき古い内部 FreeCamera の感度で上書きしない。
- SDL3 の Windows 実験では相対モードのカーソルワープ後に motion イベントが発生せず、次の実移動が除外対象になる条件を確認。主・副ビューポートの相対入力ではドラッグ中のワープを行わない。絶対入力は従来どおり。
- 変更: `app/src/Core/User.cpp`、`app/src/test_main.cpp`、`spec.md`、`doc/engine/Core/User.md`、`doc/engine/Core/SDLInputBackend.md`。
- 検証: Windows/MSVC の xmake で RecubinTest をビルドし `--active-camera-regression` が成功。`git diff --check` 成功。GCC は PATH にない。
- 未検証: Studio 実画面で主・副ビューポートの右ドラッグ、Alt、感度変更、フォーカス喪失とカーソル復元。SDL 実験はワープイベントの有無の確認であり、実マウスの入力順を採取していない。全回帰は未実行。

## 2026-12-28 Issue #27 ドラッグ中のロック回帰調査

- ユーザー報告: 回転中にカーソルが動いてビューポート外へ出る。原因未確定、修正未完了。
- SDL3 Windows プローブでは相対モード中の `SDL_WarpMouseInWindow` は SDL 論理座標のみを変え、Win32 の OS カーソル位置を変えなかった。MouseRect の設定成功も OS の clip 矩形変化を確認できなかった。ワープ復元・MouseRect・MouseGrab の候補は実効を確認できず取り消した。
- 次は Studio 実画面のドラッグ中に SDL relative mode、ウィンドウのフォーカス、OS カーソル表示・位置、ImGui 入力位置を同時に観測し、ロックが失われる箇所を特定する。相対 delta を捨てる旧挙動は戻さない。
- `RecubinTest` ビルドと `--active-camera-regression`、`git diff --check` は成功したが、OS のロックは確認できない。`assets/scenes/test_scene.yaml` に作業中に現れた感度変更は保持。

## 2026-12-29 Studio 実画面のロック診断（作業中）

- 診断版 Studio を起動し、ユーザーの右ドラッグ再現時に、開始時はフォーカスあり・捕捉要求あり、終了時は SDL relative mode 有効・カーソル非表示であった。回転中の状態変化は未確定。
- `app/src/Core/SDLInputBackend.cpp` と `app/src/Editor/EditorManager.cpp` に一時診断ログが残る。原因特定後はこのログを削除する。既存の感度修正と `assets/scenes/test_scene.yaml` のユーザー変更は保持する。
- 追加診断のビルドは開いた Studio が `Recubin.exe` を使用中のため LNK1104 で停止。ユーザーへ Studio を閉じるよう依頼中。閉じた後 `xmake build Recubin`、再起動、右ドラッグ再現でログ採取し、原因を修正・検証する。

## 2026-12-29 GLFW 時代のマウス捕捉との照合

- `c48538d^` の GLFW 版はカーソル無効モードと raw mouse motion、擬似カーソルを使っていた。SDL 版は捕捉前の位置を記録し、相対入力中はワープせず、通常の解除直前に開始位置へ一度復元する。フォーカス喪失時は復元しない。
- 一時診断は削除済み。実 Studio のログでは relative mode と非表示化は確認できたが、ドラッグ中の OS 座標推移は未確認。今回の修正後の Studio 実画面も未確認。
- `RecubinTest` を Windows/MSVC xmake でビルドし `--active-camera-regression` が成功。開始位置、復元順序、連続入力、フォーカス喪失を検証。`git diff --check` 成功。全回帰は未実行。既存の `assets/scenes/test_scene.yaml` 変更を保持。

## 2026-12-29 Issue #14 実機検証

- app/src/test_main.cpp に --seat-destroy-regression を追加。Windows/MSVC Release、Box3D、Luau の Destroy() で Humanoid と Seat をそれぞれ破棄した。
- 両ケースで親解除は成功したが、SeatWeld、占有、着席状態は直後と次の物理更新後にも残り、回帰テストは失敗。検証中は状態を観測するため両オブジェクトの C++ 強参照を保持した。Seat 破棄後には Workspace 境界を跨ぐ Weld の警告も発生した。
- RecubinTest ビルド、既存 --seat-network-regression、git diff --check は成功。GCC 構文検査は Windows/MSVC 依存のため省略。製品コードは未変更。
- 次は親解除時の着席解除と Weld の寿命を設計し、追加したテストで修正を確認する。

## 2026-12-29 Issue #14 修正

- Humanoid と Seat の祖先変更時に Workspace 所属の不一致を検出し、standUp(nullptr) で SeatWeld と着席状態を解除する。Seat は BaseCube の body 登録解除前に処理する。
- Windows/MSVC Release の RecubinTest ビルド、--seat-destroy-regression（Destroy、Parent=nil、同一 Workspace 内の再親付け）、--seat-network-regression、git diff --check が成功。
- GCC 構文検査は Windows/MSVC 依存のため省略。Studio 実画面と全回帰は未実施。ユーザーの test_scene.yaml 変更を保持。
- 別調査で Tool の装備中 Destroy と User.Character の Destroy が類似候補として判明。実機再現は未実施。次は各候補の寿命と再現テストを確認する。

## 2026-12-29 Tool / User.Character Destroy 実機検証

- test_main.cpp に --script-owned-destroy-regression を追加。実際に Tool を装備し、Luau で Tool と Character を別々に Destroy した。
- Windows/MSVC Release ビルド成功。両方で親解除後も不整合が残り、次の Box3D 更新後も継続。Tool は currentTool、Equipped、スロット、ToolGrip が残り、境界を跨ぐ Constraint 警告が発生。Character は User の参照と Character モードが残った。
- テストでは状態観測用に強参照を保持。製品コードは未変更。次は所有参照の解除方針を決め、専用テストを用いて修正する。

## 2026-12-29 Tool / User.Character Destroy 修正

- Model が User を弱参照し、Character の Workspace 離脱時に User の参照と操作状態を解除する。Tool は Inventory / Character から離れた際に装備参照、スロット、Grip を解除する。
- 装備とリスポーンは直接再親付けする。通常 despawn は所有通知を解除して操作モードを維持し、装備失敗時は Tool を Inventory に戻す。
- Windows/MSVC Release RecubinTest ビルド成功。--script-owned-destroy-regression、--tool-respawn-regression、--tool-weld-reequip-regression、--seat-destroy-regression 成功。装備失敗・再装備・装備中 Character Destroy も確認。
- GCC 構文検査は Windows/MSVC 依存のため省略。Studio 実画面、ネットワーク実セッション、全回帰は未実施。

## 2026-12-29 Todo Issue の検証と修正計画

- dev `0940936` で #15、#16、#17、#19、#20、#22、#23、#24、#30、#31 を番号順に検証。#13・#18 はネットワーク保留、#28 は v1.1 対応予定のため除外。製品コードは未変更。
- #16 は startup.yaml の open 失敗でも成功、#17 は Cube / Destroy 済 Event の Until で誤接続、#22 は欠落 .frag を警告のみでパッケージ成功することを実行再現。既存バイナリを利用し、現ソースとの一致は未確認。
- #15、#19、#20、#24 はソース上で報告経路を確認。失敗注入手段または GUI 実行の制約で異常系の実行再現は未達。#19 の正常回帰では一時ファイル作成失敗ログも発生。#23 は Windows の xmake で os.execv が失敗を伝播することを確認し、報告の前提に疑義あり。macOS 実機は未検証。
- #30 は副ビューポートのフォーカス喪失で復元要求する経路を確認。OS カーソルの実測は未実施。--active-camera-regression は該当既存チェック通過後、Character mode の Camera Workspace clear 直後に 0xC0000005 で終了し、原因未確定（build/issue30-repeat.log）。
- #31 は現行 xmake の launcher target と必須パッケージ検査を確認。旧 tools/build.py は実在しない launcher パスを参照する。Python 手順の直接検証は自動承認レビューに拒否され未実施。macOS 出力先の整合も未確認。
- 次の手順: #30 のアクセス違反を調査し、#16・#17・#22 の実行再現を回帰テストに固定して修正する。#15・#19・#20 はネイティブ生成失敗の注入と回復・所有権の設計が必要。#24 は Windows GUI、#23 は macOS で確認。#30 の復元方針と #31 の旧ビルド手順の扱いは決定が必要。全回帰と正式ビルドは未実施。

## 2026-12-29 ActiveCamera 回帰のアクセス違反修正

- cdb と診断ログで Character の親解除中、祖先変更通知が User の最後の所有参照を解除し、setParent 実行中に対象が破棄される経路を確認。Instance::setParent が処理完了まで自身を強保持する。
- 回帰テストを Character 離脱時の参照解除・Free 遷移という現行契約に合わせ、最後の所有参照を通知中に失うケースも確認。
- Windows/MSVC xmake RecubinTest ビルド、--active-camera-regression、--script-owned-destroy-regression、git diff --check 成功。全回帰と Studio 実画面は未実施。#30 の副ビューポートのフォーカス喪失時の仕様判断と OS カーソル実測は引き続き未完了。

## 2026-12-29 Issue #16 Packager 出力失敗

- startup.yaml と README.txt を共通処理で出力し、open / write / flush / close の失敗を対象パス付きで報告して package を失敗させる。成功時のみ DONE を出す。
- --asset-path-regression で両ファイルの正常内容と、同名ディレクトリによる open 失敗・エラー・DONE 不在を検証。write / flush / close の失敗注入は未実施。
- Windows/MSVC xmake RecubinTest ビルドと対象回帰が成功。macOS 実機と全回帰は未実施。既存の #30 修正を保持。

## 2026-12-29 Issue #22 FragmentShaderFile のパッケージ処理

- YAML 収集時に FragmentShaderFile の依存種別を保持し、欠落・コピー失敗をエラーにする。絶対パスなどの再配置先は assets/effects とし、パッケージ内の相対パスは保持する。
- Packager.cpp、test_main.cpp、doc/engine/Core/Packager.md を更新。Windows/MSVC Release の RecubinTest ビルドと --asset-path-regression、git diff --check が成功。
- .frag / .fs / .glsl と任意拡張子の絶対パス、欠落、コピー失敗を確認。macOS 実機と全回帰は未実施。残る修正事項はない。
- 必須の .autosave 参照はエラーとし、同じ元パスを使うシェーダーと他の依存を個別に配置・書き換える。共有パス、スクリプトとの共有、autosave の回帰も Windows/MSVC Release で成功。

## 2026-12-29 Issue #15 / #19 / #20 並行検証・修正

- `codex/issue-15`、`codex/issue-19`、`codex/issue-20` の各 `.worktrees/issue-*` に未コミットの修正あり。互いに Physics / Box3D 等の共通ファイルを変更するため、統合時に競合・相互作用をレビューする。dev へ未統合。
- #15 は shape 失敗後に pending が消え、正常化しても再親付けまで body ができないことを実行再現。失敗を分類・診断し、登録の再試行と離脱・制約の回復を修正。専用 MSVC ビルド、`--physics-creation-failure-regression` と関連回帰が成功。独立レビューの Weld / BallSocket 離脱・再入場の指摘を検証・修正し、再レビューで確定欠陥なし。
- #19 は置換失敗注入で描画 revision のみ進み古い衝突が残ることを再現。失敗と空地形を区別し、表示・衝突の確定と Physics 初期化・所有者切替を修正。専用 MSVC ビルド、`--terrain-rebuild-regression` 等が成功し再レビュー Accept。Workspace に既存の外部 Physics 生ポインタを破棄後も残す場合の寿命契約は従来どおり未解決。
- #20 は Motor joint 生成失敗注入で 1170 回の無言再試行を再現。失敗診断と入力変更・backoff による抑制を実装。同一端点を繰り返し設定する際の抑制解除を独立レビューで発見・修正し再レビュー Accept。専用 MSVC ビルド、`--joint-creation-failure-regression` 等が成功。
- 手動確認用 `assets/scenes/native_physics_manual.yaml`、専用 terrain ディレクトリ、`doc/NativePhysicsManual.md` を追加。既存 Engine の self-check でロード・参照を確認。Studio 実画面と個別 Box3D 内部 allocation 失敗は未検証。通常シーンのみでは native 失敗は注入できず専用回帰を使用する。
- ユーザーが手動テストし、地形をすり抜けず、物理制約の更新も正常と報告。native 割当失敗の実機注入を確認したものではない。

## 2026-12-29 Issue #19 地形物理再生成

- Box3D の限定失敗注入で、描画 revision 更新後も衝突が旧高さに残り dirty が解除されることを確認した。手動再構築で衝突が更新された。
- 物理置換の失敗と空地形の成功を区別し、成功後に描画と物理キャッシュを確定する。失敗は旧状態を保持し、時間を空けて再試行する。編集時は即時再試行する。
- Windows/MSVC Release の RecubinTest ビルド、--terrain-rebuild-regression、--terrain-instance-regression、--physics-rollback-regression、--physics-migration-regression、git diff --check が成功。新規回帰は失敗注入、旧描画・衝突保持、再試行抑制と明示的回復を確認する。
- Box3D 内部の各生成段階の実際の割当失敗と Studio 実画面は未検証。次は統合レビューで API と再試行方針を確認する。
- 未初期化 Workspace の CPU 専用公開を維持し、Physics の設定・切替時に所有者を追跡して衝突を再構築する。旧 owner の生存中は旧世界で解放し、破棄後は古い handle を破棄する。新世界の衝突ができるまで描画を空 revision にする。
- 所有者の初期化・切替・破棄と新世界での失敗時非表示を --terrain-rebuild-regression に追加。最新の MSVC Release ビルドと上記 4 対象回帰が成功。

## 2026-12-29 Issue #15 / #19 / #20 dev 統合

- 3 ブランチと手動確認シーンを dev に統合。ユーザーが地形の衝突と物理制約の更新を手動確認した。
- 統合後 Windows/MSVC Release RecubinTest ビルド、--physics-creation-failure-regression、--terrain-rebuild-regression、--joint-creation-failure-regression、--physics-lifecycle-regression、--constraint-rebind-regression、--terrain-instance-regression、--motor-servo-regression が成功。
- 統合レビューで新規の確定回帰は見つからなかった。既存の Weld compound 再構築時に native body / shape 生成が失敗すると論理 handle が残り自動回復しない経路は今回の対象外として残る。Workspace に外部 Physics の dangling pointer が残る既存の寿命前提も未解決。

## 2027-01-01 Issue #32 ギズモの統一と ImGuizmo の廃止

- 移動・回転・リサイズを自前ギズモへ移し、ImGuizmo をソース、xmake、サブモジュールから外した。`temp_libs/ImGuizmo` は対象外のまま。
- 移動は円錐の矢印と平面ハンドル、回転は軸リングと画面回転リング、リサイズは半透明の球。ドラッグ中は実際の変化量を表示する。
- 回転は開始時の姿勢を固定中心まわりに回す。`GizmoOp` / `GizmoMode` の保存値は従来と同じ。
- `RecubinTest` がビルドできるよう、`NetworkManagerTestAccess` を匿名名前空間の外へ出した。これは NAT 回帰の既存不具合で、ギズモ本体の変更ではない。
- Windows/MSVC Release の Recubin / RecubinEngine / RecubinTest ビルド、`--gizmo-regression`、`--viewport-helper-regression`、`--gui-viewport-edit-regression`、`--studio-editor-camera-regression`、`git diff --check` が成功。
- Studio 実画面での見た目、複数選択、Model、Attachment、SurfaceMark、Undo、副ビューポートは未確認。全回帰は未実施。

## 2027-01-02 Localization YAML

- エディター UI 文字列を `assets/editor/localization.yaml` へ移し、`Loc::LocKey` は X-macro で列挙名と対応させた。欠落ファイル、壊れた YAML、欠落キー、空の `ja`/`en` はパスまたはキー名付きでログし、表示はキー名を返す。
- Windows/MSVC Release の `xmake build Recubin RecubinTest`、`--localization-regression`、`git diff --check` が成功。`build/windows/x64/release/assets/editor/localization.yaml` のコピーも確認した。
- GCC 構文検査は Windows/MSVC 依存のため省略。全回帰は未実施。

## 2027-01-02 Settings window, collision fit

- Settings はドロップダウンをやめ、General / Camera / Gizmo / Editor のフローティングウィンドウにした。VSync とカメラ速度コピーのラベルを短くし、長い説明はツールチップへ移した。
- 衝突フィットは現在位置から見た手前側に留め、押し込み量が `CollisionFitPassStuds`（既定 1 stud）を超えるか反対側の接触位置を過ぎたら反対側へ出す。
- コードエディタの文字サイズ、インデント幅、スペースインデントを EditorManager の共有設定にし、`editor_settings.yaml` へ保存する。
- Settings のギズモ、衝突フィット通過距離、文字サイズ、インデント幅をスライダーからテキストボックスへ変えた。通過距離の `studs` と文字サイズの `px` はボックスの外に出す。`GizmoSize` は画面比なので単位は付けない。
- Windows/MSVC Release の `xmake build Recubin RecubinTest`、`--viewport-helper-regression`、`git diff --check` が成功。
- レビューで、Model 衝突フィット試験が子の local 位置を確定していなかったことを直し、対象回帰を再実行して成功した。
- GCC 構文検査は Windows/MSVC 依存のため省略。Studio 実画面の Settings ウィンドウ、言語切替、衝突フィットの見た目、コードエディタの文字サイズは未確認。全回帰は未実施。ユーザーの `assets/scenes/test_scene.yaml` 変更は保持した。

## 2027-01-02 Rendering debug camera frustum

- 描画デバッグの Camera 錐台から、そのビューを現在動かしているカメラを除外する。Primary は `User::getActiveCamera()`、Secondary は独立カメラなのでシーン Camera を除外しない。内部 FreeCamera はシーン木に無いので収集されない。
- 変更: `ViewportPanel.cpp`、`ViewportSceneRenderer.hpp`、`SdlStudioViewportRenderer.cpp`、`SdlScenePreview.hpp/.cpp`、`doc/engine/Editor/ViewportPanel.md`。
- Windows/MSVC Release の `xmake build Recubin` と `git diff --check` が成功。GCC 構文検査は Windows/MSVC 依存のため省略。対応する回帰テストは無い。Studio 実画面は未確認。
- 次の確認は Studio で描画デバッグをオンにし、Free では `User.Camera` の錐台が出ること、Character では視点カメラの錐台が出ないこと。

## 2027-01-02 Viewport letterbox from singleton System

- ビューポートは Editor が渡したシングルトン `System` から `BaseResolution` と `UseFixedResolution` を読む。参照が無い場合は `assert(system != nullptr)` で止める。
- Studio 実画面での黒帯表示は未確認。
