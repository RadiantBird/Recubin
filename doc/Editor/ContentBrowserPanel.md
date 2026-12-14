# ContentBrowserPanel

`include/Editor/ContentBrowserPanel.hpp`

`assets/` ディレクトリをブラウズできるファイルブラウザパネル。
画像ファイルにポインターを重ねると、SDL GPU テクスチャを使ってプレビューを表示する。
画像の更新・削除を検出し、プレビューが閉じたフレームで不要なテクスチャを解放する。

## 継承

`EditorPanel` → `ContentBrowserPanel`

## メンバ変数

| 変数 | 型 | 説明 |
|---|---|---|
| `currentPath` | `filesystem::path` | 現在表示しているディレクトリパス |

## メソッド

| メソッド | 説明 |
|---|---|
| `onRender()` | フォルダ内容を ImGui でリスト表示し、クリックでナビゲート |
| `drawDirectory(path)` *(private)* | ディレクトリを再帰的に描画 |

## 依存関係

- `EditorPanel`, `<filesystem>`, ImGui
