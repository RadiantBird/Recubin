# CodeEditorPanel

`CodeEditorPanel` は、Explorer から開いた `Script` / `TextFile` を中央 Dock のタブで編集する補助エディタです。

- `SceneHierarchyPanel::onOpenEditor` がダブルクリックを `EditorManager` へ通知する。
- `EditorManager` は対象 `Instance` ごとに一つのパネルを所有し、`MainDockSpace` へドッキングする。
- `Script` / `LocalScript` / `ModuleScript` の本文は IntelliLune で編集する。Luau Script では識別子入力、`.` / `:`、Ctrl+Space で補完を出す。補完リストはエディタと同じ画面内で、キャレット行の少し下に出す。Tab / Enter / 矢印 / Escape は IntelliLune の既存操作を使う。
- `TextFile` と `Process` は従来どおり `InputTextMultiline` と軽量 lexer を使う。本文と行番号は同じスクロール領域を使い、縦スクロールが同期する。横スクロールは本文だけが移動する。Process は `RCBN_ENABLE_PROCESS`（既定0）の実験的機能であり、1.0 の必須機能ではない。
- 本文と行番号には起動時に FontAtlas へ一度だけ追加した `assets/fonts/JetBrainsMono-Medium.ttf` を使う。通常の UI フォントは変更しない。
- 文字サイズ、インデント幅、スペースインデントは EditorManager の共有設定で、Settings の Editor タブから変える。開いているすべての CodeEditorPanel と、新しく開いたパネルへ同じ値を適用する。TextFile / Process の Ctrl+/- と IntelliLune のズームは、この共有文字サイズを更新する。Script エディタは `fontScale = codeFontSize / 17` と `EditorConfig.indentSize` / `useSpaces` を使う。
- TextFile 側の Script 以外のハイライトは Luau の軽量 lexer（キーワード、型、文字列、数値、コメント、演算子）で色分けする。`--[[...]]` と `[[...]]` は行をまたいで状態を保持する。
- Ctrl+S は外部Scriptの `Source` と元の `Path`、または TextFile の RuntimeFileSystem overlay (`StorageId`) へ反映する。埋め込みScriptは競合を確認して作業ファイルとScene内の`Source`を更新し、Sceneをdirtyにする。IntelliLune のディスク直書きは使わない。
- 埋め込みScriptには「外部エディターで開く」操作があり、`temp/embedded-scripts/`の排他的に作成した作業ファイルを既定アプリで開く。Scene保存、Autosave、終了前に外部編集を同期し、Play開始前には同期しない。未保存の内部バッファと外部変更が競合する場合は上書きせず、エラーとして保存・終了を止める。
- 外部参照ScriptとTextFileの保存では EditorManager の Scene dirty は変更しない。
- タブを閉じるときに dirty なら Save / Discard / Cancel を表示する。Recubin Studioの終了時にもコード用の未保存確認を表示し、Save / Quit Without Saving / Cancel を選択できる。対象 Instance が削除された場合は weak pointer を解放してタブを閉じる。
- Play終了時のSceneスナップショット復元では、開いているタブと編集バッファを保持し、同じパス・クラスのInstanceへ再接続する。通常のScene切替では従来どおりタブを閉じる。
- Script タブにフォーカスがある間はテキスト入力中として扱い、シーンの Ctrl+Z / Ctrl+F を抑止する。IME 入力のため `WantTextInput` を立てる。

補完と型検査の定義は `RCBN.luah` を読み、`@recubin/api` として IntelliLune へ渡す。ファイルはカレントディレクトリ、実行ファイルの隣、その親ディレクトリの順で探す。見つからない場合はエラーを出し、定義を空にする。workspace があるときはファイル内の `declare workspace: Workspace` を外し、シーンツリー定義 `@engine/scene` が現行の `workspace` を宣言する。workspace が無いときは `RCBN.luah` の `workspace` 宣言をそのまま使う。開いている Script の workspace 相対パスも IntelliLune へ渡し、`script` と `script.Parent` をシーン実体へ結び付ける。

シーンツリー補完は `workspace.既存の子.`、`script.`、`script.Parent.`、および `local c = workspace.Cube` / `local cube = script.Parent` / `local c: Cube = workspace.Cube` / `FindChild`・`WaitChild` で束縛したローカルの `.` に、子名と型メンバーを出す。開いている Script の `Parent` は `Parent: any` と交差せず、親 Instance の具体型になる。そのため注釈なしの `local cube = script.Parent` でも `cube.WorldPosition` は `Vector3`、`cube.Color` は `Color4` としてホバーできる。任意の Instance では `GetParent<T>()` が `FindChild` と同じ generic 読み取りで、注釈から親の型を推論する。`.Parent` の読み書きは従来どおり残る。`FindChild("` / `WaitChild("` の文字列補完も、同じ解決で得た Instance の子名を出す。Luau 識別子にできない子名は定義からは外し、FindChild 補完用の子リストには残す。`require(` ではシーン内の `ModuleScript` へのパス式を出す。型名、関数、メンバーはハイライトする。識別子ホバー、診断、引数ヒントは入力中と補完表示中は出さない。手を約0.5秒止めたときだけ出し、入力を再開するとすぐ消える。ホバーと診断はマウスを同じ対象の上で止めたとき、引数ヒントは呼び出し内でキャレットが止まりマウスが識別子を調べていないときに出す。幅は内容に合わせ、長い内容だけ複数行にする。キャレット行は覆わない。ツールチップ上にいる間と選択中は残り、エラーと定義は選択してコピーできる。`{}` `()` `[]` は自動で閉じ、Ctrl+/ で行コメントを切り替える。

Luar Script は言語サービスと補完を切って編集する。TextFile と Process には IntelliLune 補完を出さない。
