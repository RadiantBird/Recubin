# IntelliLune

ImGui 上で動く Luau 向けコードエディタライブラリです。既存の ImGui アプリケーションにウィジェットとして埋め込み、シンタックスハイライト、補完、診断、ファイル入出力を使えます。

バージョン: `0.1.0`

## なぜ作るのか？

私が開発したゲームエンジン、Recubinでは、Luauをスクリプト言語として
使用しているものの、多くのLuau拡張機能はRoblox限定のような警告や
エラーが頻発し、それでいて精度があまりよくなく、
定義ファイルをかいたりする時間も惜しかった。
そこで、ImGuiのウィンドウとしてアプリを作成し、
ソースコードを書く機能、推測する機能、エラーを出す機能、
開発者による追加のAPIなどを追加でき、
簡単に既存のImGuiエディター環境に追加できるような
ライブラリを作ろうと考えました。

## ライブラリの機能

- シンタックスハイライト（Luau のキーワード、文字列、数値、コメント、グローバルなど）
- 入力補完（識別子、`.` / `:` のメンバ、`Ctrl+Space`）
- 構文エラー、型エラー、lint 警告の表示と、該当箇所へのホバーツールチップ
- 開発者が渡す `.d.luau` 定義ファイルによるカスタム API
- シーンツリーに基づく動的補完（例: `Instance:FindChild(` で `"Cube"` を提案）
- ブロック自動閉じ、自動インデント、引用符の自動閉じ
- ファイルのオープン / 保存、Undo / Redo、ズーム
- ホストが渡す `ImFont*` とテーマ色
- 検索 / 置換、キャレット追従、横スクロール
- UTF-8 入力（IME 経由の日本語を含む）
- 複数インスタンス（タブ）の同時利用
- JSON-RPC 2.0 の `ILanguageService` による言語バックエンドの差し替え

### 動的補完機能

開発者が組み込むことができる補完機能で、
たとえば文字列を要求するけど、その候補が動的に決まりうるときに使うことができます。
現在はシーンツリー構造などのために実装されています。

例: `Instance:FindChild(`と入力すると、文字列として`"Cube"`が提案される。

## 必要環境

| 項目 | 内容 |
| --- | --- |
| 言語 | C++23（`std::expected` を使用） |
| ビルド | [xmake](https://xmake.io/) |
| UI | Dear ImGui（ホスト側でコンテキストとバックエンドを初期化済みであること） |
| 解析 | Luau（Lexer / Parser / Frontend） |
| その他 | nlohmann/json、toml++ |

ライブラリ本体は SDL に依存しません。SDL3 はデモアプリ（`intellilune_demo`）だけが使います。

ホスト側で用意するもの:

- 動作中の `ImGuiContext`
- 毎フレームの `ImGui::NewFrame()` 〜 `ImGui::Render()` ループ
- キーボード / 文字入力が ImGui に届くバックエンド（`ImGui_Impl*_ProcessEvent` など）

## このリポジトリのビルド

```sh
git clone https://github.com/RadiantBird/IntelliLune.git
cd IntelliLune
xmake f -m release
xmake
xmake run intellilune_demo
```

ライブラリだけ欲しい場合はデモを無効にします。

```sh
xmake f --demo=n -m release
xmake build intellilune
```

テスト:

```sh
xmake test
```

生成物:

- 静的ライブラリ: ターゲット名 `intellilune`
- 公開ヘッダ: `include/intellilune/`
- デモ: `intellilune_demo`（`--demo=y`、既定）
- スモークテスト: `intellilune_smoke`

## 既存プロジェクトへの組み込み

### 1. xmake プロジェクトから使う

IntelliLune をサブモジュールや `vendor/` 配下に置き、親の `xmake.lua` から読み込みます。

```lua
set_languages("cxx23")
add_rules("mode.debug", "mode.release")

-- デモ（SDL3）を親プロジェクトに引き込まない
set_config("demo", false)

includes("vendor/IntelliLune")

target("my_editor_app")
    set_kind("binary")
    add_files("src/*.cpp")
    add_deps("intellilune")
    -- ホスト側の ImGui / ウィンドウバックエンドは従来どおり追加する
```

`add_deps("intellilune")` により、公開インクルードパス `include/` と、Luau / ImGui / nlohmann_json / toml++ が伝播します。ホストは自分の ImGui ターゲットとバージョンを揃えてください。

`includes()` すると IntelliLune 側の `xmake.lua` も評価されます。デモを切るには、上記のように `set_config("demo", false)` するか、設定時に `xmake f --demo=n` を渡します。

### 2. ソースを直接コンパイルする

CMake など xmake 以外から使う場合は、次のファイルをホストのターゲットに加えます。

公開インクルードディレクトリ:

```text
IntelliLune/include
```

コンパイルするソース（`src/main.cpp` はデモ専用なので含めない）:

```text
src/IntelliLune.cpp
src/TextField.cpp
src/LanguageService.cpp
src/Highlighter.cpp
src/Completion.cpp
src/Diagnostics.cpp
src/EditorConfig.cpp
src/FileManager.cpp
```

リンクするライブラリ:

- Dear ImGui
- Luau（少なくとも Ast / Parser / Analysis 相当）
- nlohmann/json
- toml++

インクルードは次のとおりです。

```cpp
#include "intellilune/IntelliLune.hpp"
```

### 3. 最小の組み込みコード

ホストは ImGui の初期化後、毎フレーム `render()` を呼びます。IntelliLune はウィンドウを自分では作りません。`ImGui::Begin()` したウィンドウの中で描画してください。

```cpp
#include "intellilune/IntelliLune.hpp"

#include <imgui.h>

// 初期化時（ImGui::CreateContext() のあと）
intellilune::IntelliLune editor("print(\"Hello, IntelliLune!\")\n");

// 毎フレーム
ImGui::Begin("Script");
editor.render("##LuauEditor"); // size が (0, 0) なら残り領域いっぱいに広がる
ImGui::End();
```

サイズを固定する場合:

```cpp
editor.render("##LuauEditor", ImVec2(800.0f, 480.0f));
```

同じプロセスで複数のエディタを持てます。インスタンスごとにバッファ、Undo 履歴、定義、ファイルパスが独立します。

```cpp
intellilune::IntelliLune tabA("local a = 1\n");
intellilune::IntelliLune tabB("local b = 2\n");
```

`IntelliLune` はコピー不可、ムーブ可です。ムーブ後は内部の言語サービス参照を付け直します。

### 4. エンジン API とシーンツリーを渡す

カスタムグローバルや型は、Luau の定義ファイル文字列として登録します。名前は任意で、`"@recubin/api"` のような識別子が使えます。

```cpp
editor.setDefinition(
    "@recubin/api-mini",
    "export type Instance = {\n"
    "    Name: string,\n"
    "    FindChild: <T>(Instance, string) -> T?,\n"
    "    WaitChild: <T>(Instance, string, number?) -> T?,\n"
    "}\n"
    "export type Cube = Instance & {\n"
    "    Anchored: boolean,\n"
    "}\n"
    "export type Workspace = Instance & {\n"
    "    PhysicsEnabled: boolean,\n"
    "}\n");

editor.setSceneTree(intellilune::SceneNode{
    .name = "workspace",
    .typeName = "Workspace",
    .children = {
        intellilune::SceneNode{
            .name = "Cube",
            .typeName = "Cube",
            .children = {
                intellilune::SceneNode{.name = "Cube2", .typeName = "Cube"},
            },
        },
    },
});
```

ディスク上の `.d.luau` を読む場合:

```cpp
if (auto result = editor.loadDefinitionFile("@game/api", "defs/api.d.luau"); !result) {
    // result.error() に失敗理由
}
```

補足:

- `SceneNode::typeName` に書いた型（`Workspace`、`Cube` など）は、先に定義ファイル側で宣言しておく
- `setSceneTree()` は仮想定義 `"@engine/scene"` を生成し、`workspace.Cube.Cube2` のようなネスト補完に使う
- `FindChild` / `WaitChild` の文字列補完は、シーンツリー上の子ノード名を候補にする
- Luau 標準グローバル（`print`、`math`、`string` など）は既定で有効。切るときは `editor.setBuiltinGlobalsEnabled(false)`
- 定義を外すときは `removeDefinition()` / `clearDefinitions()` / `clearSceneTree()`

シーンが実行中に変わるエンジンでは、ツリー更新のたびに `setSceneTree()` を呼び直してください。

### 5. ファイル入出力

```cpp
if (auto opened = editor.open("scripts/player.luau"); !opened) {
    // opened.error()
}

if (editor.isDirty()) {
    if (auto saved = editor.save(); !saved) {
        // パス未設定、または書き込み失敗。editor.lastSaveError() でも参照できる
    }
}

editor.saveAs("scripts/player_copy.luau");
```

- `Ctrl+S` は、パスが付いているとき `save()` を呼びます
- `open()` 成功時は dirty フラグを下ろします
- 閉じる確認はホストが行います。`setBeforeCloseCallback()` を登録し、閉じる操作のときに `requestClose()` を呼んでください。コールバックが `false` を返すと閉じる処理を止められます

```cpp
editor.setBeforeCloseCallback([](intellilune::IntelliLune& ed) {
    if (ed.isDirty()) {
        // ホスト側で保存確認ダイアログを出す
        return false;
    }
    return true;
});
```

複数ファイルを自前で管理する場合は `intellilune::FileManager` も使えます。

### 6. エディタ設定

```cpp
intellilune::EditorConfig config;
config.autoCloseBlocks = true;
config.autoIndent = true;
config.autoCloseQuotes = true;
config.enableCompletion = true;
config.useSpaces = true;
config.indentSize = 4;
config.fontScale = 1.0f;
editor.setConfig(config);

editor.loadConfig("intellilune.toml");
editor.saveConfig("intellilune.toml");
```

TOML の例:

```toml
[editor]
auto_close_blocks = true
auto_indent = true
auto_close_quotes = true
enable_completion = true
use_spaces = true
indent_size = 4
font_scale = 1.0
```

`indent_size` は 1〜16、`font_scale` は 0.5〜3.0 に収められます。

### 6.1 フォントとテーマ

フォントアトラスはホストが構築します。エディタには `ImFont*` を渡してください。`nullptr` のときは、その時点の ImGui フォントを使います。

```cpp
ImFont* codeFont = io.Fonts->AddFontFromFileTTF("CascadiaMono.ttf", 16.0f);
editor.setFont(codeFont);

intellilune::EditorTheme theme;
theme.background = IM_COL32(24, 26, 31, 255);
theme.keyword = IM_COL32(198, 120, 221, 255);
editor.setTheme(theme);
```

`setFont()` に渡したフォントは、エディタが描画しているあいだホストが保持します。日本語を表示する場合は、ホスト側で日本語グリフを含むフォントを用意してください。

高 DPI 環境では、ホストが `ImGui::GetStyle().FontScaleDpi` にディスプレイスケールを入れてください。エディタはフォントを整数ピクセルサイズで焼き、文字位置をピクセル境界に揃えます。デモは `SDL_GetWindowDisplayScale()` を使っています。

### 7. 言語サービスを差し替える

既定ではプロセス内の `LuauLanguageService` が、次の LSP メソッドを JSON-RPC 2.0 で処理します。

- `textDocument/semanticTokens/full`
- `textDocument/diagnostic`
- `textDocument/completion`

外部 LSP や独自解析器を使う場合は `ILanguageService` を実装し、ポインタを渡します。`nullptr` を渡すと内蔵サービスに戻ります。

```cpp
class MyLanguageService final : public intellilune::ILanguageService {
public:
    std::string handleJsonRpc(std::string_view requestJson) const override;
};

MyLanguageService custom;
editor.setLanguageService(&custom);
```

`handleJsonRpc` は、`id` のない通知に対して空文字列を返してください。サービスオブジェクトの寿命は、エディタが参照している間ホストが保持します。

低レベルにウィジェットだけ使う場合は `intellilune::TextField` を直接構築し、`setLanguageService()` と `setSaveCallback()` を自分で接続します。通常の組み込みは `IntelliLune` ファサードで足ります。

## ホスト側で守ること

- `render()` の前に ImGui コンテキストを作り、フレームを開始しておく
- エディタ用の ImGui ウィンドウ / 子領域はホストが用意する
- 文字入力は ImGui の `InputQueueCharacters` 経由で届く必要がある。UTF-8 としてバッファへ入る
- コード用フォントはホストが `AddFontFromFileTTF` などで読み込み、`setFont()` で渡す
- 診断結果は `editor.diagnostics()` から読める。表示自体は `render()` 内で行う
- ソースの取得は `editor.source()`。外部から差し替えるときは `setSource()`

## 公開ヘッダ

| ヘッダ | 役割 |
| --- | --- |
| `intellilune/IntelliLune.hpp` | 組み込み用ファサード。通常はこれだけで足りる |
| `intellilune/TextField.hpp` | 低レベルなテキストウィジェット |
| `intellilune/LanguageService.hpp` | `ILanguageService`、`LuauLanguageService`、`SceneNode` |
| `intellilune/EditorConfig.hpp` | 挙動設定と TOML 入出力 |
| `intellilune/EditorTheme.hpp` | エディタの配色 |
| `intellilune/FileManager.hpp` | テキストファイルの読み書きと複数ファイル管理 |
| `intellilune/Completion.hpp` | 補完候補の取得 |
| `intellilune/Diagnostics.hpp` | 診断一覧 |
| `intellilune/Highlighter.hpp` | セマンティックトークン |
| `intellilune/KeyMap.hpp` | ImGuiKey から ASCII への対応表 |

## 基本操作

Ctrlを`^`として表現します。

- ^A: 全選択
- ^C: コピー
- ^S: セーブ（ディスク書き込み。パスが設定されているとき）
- ^V: ペースト
- ^X: 切り取り
- ^Z: 取り消し
- ^Z+Shift: やり直し
- ^Space: 補完を開く
- ^F: 検索
- ^H: 置換
- F3: 次の一致
- F3+Shift: 前の一致
- Shift+ホイール / 横ホイール: 横スクロール
- 中ボタンドラッグ: 自由スクロール
- ^← / ^→: 単語単位でカーソル移動
- ↑/←/↓/→: カーソル移動
- ↑/←/↓/→+Shift: 移動しながら選択
- Home / End: 行頭 / 行末
- ドラッグ: 選択
- ^Home: ファイルの最初に移動
- ^End: 最後に移動
- ^Home+Shift / ^End+Shift: 先頭または末尾まで選択
- ^= / ^+ / ^ホイール上: 拡大
- ^- / ^ホイール下: 縮小
- ^0: ズームをリセット
- Tab: インデント挿入
- 補完表示中の ↑ / ↓: 候補選択
- 補完表示中の Enter / Tab: 候補確定
- 補完表示中の Esc: 補完を閉じる
- 検索表示中の Esc: 検索を閉じる

## ディレクトリ構成

```text
include/intellilune/   公開ヘッダ
src/                   ライブラリ実装とデモ（main.cpp）
tests/smoke_test.cpp   スモークテスト
xmake.lua              ビルド定義
```

動作確認用の一通りの組み込み例は `src/main.cpp` にあります。定義ファイル、シーンツリー、`render()` の呼び方をそこで確認できます。
